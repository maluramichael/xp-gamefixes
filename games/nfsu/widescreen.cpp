#include "widescreen.h"

#include "core/log.h"
#include "core/mem.h"
#include "core/module.h"
#include "core/pattern.h"

#include <windows.h>
#include <d3d9.h>
#include <cmath>
#include <cstring>
#include <vector>

namespace nfsu {

namespace {

// Ein eindeutiger Treffer im Code-Abschnitt der Exe, sonst nullptr (kein Treffer oder mehrdeutig).
uint8_t* findUnique(const char* text) {
    core::Pattern pattern(text);
    auto hits = core::findInModule(GetModuleHandleA(nullptr), pattern, 2);
    return hits.size() == 1 ? hits[0] : nullptr;
}

std::vector<uint8_t*> findAll(const char* text, size_t limit = 64) {
    return core::findInModule(GetModuleHandleA(nullptr), core::Pattern(text), limit);
}

template <class T>
T read(const uint8_t* p) {
    T value;
    std::memcpy(&value, p, sizeof(T));
    return value;
}

unsigned addr(const void* p) {
    return static_cast<unsigned>(reinterpret_cast<uintptr_t>(p));
}

struct Step {
    const char* name;
    bool (*apply)(const WidescreenSettings&);
    bool done;
};

// Werte, auf die der umgebaute Code zeigt (müssen leben, solange das Spiel läuft).
float g_one = 1.0f;
float g_projectionVertical = 1.0f;    // Höhe/Breite des Bildes mal diesem Wert ergibt das 4:3-Verhältnis 0,75
float g_projectionHorizontal = 1.0f;  // (4/3) / Seitenverhältnis
float g_projectionM00 = 1.0f;         // je Ansicht vom Stub gesetzt, ersetzt die 1.0 vor 1/tan(h)
float g_canvasCenter = 320.0f;        // Mitte der 640x480-Leinwand in Leinwand-Einheiten
bool g_lastTry = false;               // letzter Versuch: auch mit unvollständigen Treffern patchen

float aspect(const WidescreenSettings& s) {
    return static_cast<float>(s.width) / static_cast<float>(s.height);
}

// --- Auflösung -------------------------------------------------------------------------------------
// 0x4086b0 (1.4) setzt die Bildgröße: Breite als Argument, Höhe in esi. Alle Aufrufer übergeben Konstanten
// (die fünf Menüauflösungen und zweimal 800x600). Jede dieser Konstanten wird auf die Wunschgröße gesetzt.
bool applyResolution(const WidescreenSettings& s) {
    uint8_t* setRes = findUnique("53 8B 5C 24 08 57 33 C0 B9 0E 00 00 00 BF");
    uint8_t* fallback = findUnique("83 F9 04 56 B8 ? ? ? ? BE ? ? ? ? 77");
    if (setRes == nullptr || fallback == nullptr) {
        return false;
    }
    core::Range code = core::codeSection(GetModuleHandleA(nullptr));

    struct Pair {
        uint8_t* width;
        uint8_t* height;
    };
    std::vector<Pair> pairs;
    pairs.push_back({fallback + 5, fallback + 10});  // Vorgabe 800x600 bei ungültigem Index

    // Aufrufe von setRes: davor (höchstens 24 Bytes) stehen mov esi, Höhe und mov eax/push, Breite.
    for (uint8_t* p = code.begin + 24; p + 5 <= code.begin + code.size; ++p) {
        if (p[0] != 0xE8 || core::mem::branchTarget(p) != setRes) {
            continue;
        }
        Pair pair = {nullptr, nullptr};
        for (uint8_t* q = p - 5; q >= p - 24; --q) {
            int32_t value = read<int32_t>(q + 1);
            bool plausible = value >= 320 && value <= 4096;
            if (pair.height == nullptr && q[0] == 0xBE && plausible) {
                pair.height = q + 1;
            } else if (pair.width == nullptr && (q[0] == 0xB8 || q[0] == 0x68) && plausible) {
                pair.width = q + 1;
            }
        }
        if (pair.width == nullptr || pair.height == nullptr) {
            core::log::write("Auflösung: Aufruf bei %08X ohne erkennbare Konstanten, übersprungen", addr(p));
            continue;
        }
        pairs.push_back(pair);
    }
    // Nur die Auflösungen, die das Spiel kennt: sonst wurde etwas anderes als Konstante gelesen.
    auto known = [](int32_t w, int32_t h) {
        return (w == 640 && h == 480) || (w == 800 && h == 600) || (w == 1024 && h == 768) ||
               (w == 1280 && h == 960) || (w == 1280 && h == 1024);
    };
    bool allKnown = true;
    for (const Pair& pair : pairs) {
        allKnown = allKnown && known(read<int32_t>(pair.width), read<int32_t>(pair.height));
    }
    if (!allKnown || pairs.size() > 8) {
        core::log::write("Auflösung: unbekannte Werte oder %u Stellen, Exe passt nicht, nichts geändert",
                         static_cast<unsigned>(pairs.size()));
        return true;  // nicht erneut versuchen
    }
    if (pairs.size() < 8 && !g_lastTry) {
        return false;  // Teile des Codes sind noch verschlüsselt: später noch einmal
    }
    char before[256] = {};
    size_t used = 0;
    for (const Pair& pair : pairs) {
        used += _snprintf(before + used, sizeof(before) - used, "%s%dx%d", used ? " " : "", read<int32_t>(pair.width),
                          read<int32_t>(pair.height));
        core::mem::put<int32_t>(reinterpret_cast<uintptr_t>(pair.width), s.width);
        core::mem::put<int32_t>(reinterpret_cast<uintptr_t>(pair.height), s.height);
    }
    core::log::write("Auflösung: %u von 8 Stellen auf %dx%d gesetzt (vorher %s), Funktion bei %08X",
                     static_cast<unsigned>(pairs.size()), s.width, s.height, before, addr(setRes));
    return true;
}

// --- Sichtfeld (Hor+) -----------------------------------------------------------------------------
// Die Projektion (0x40ddd2) rechnet den vertikalen Halbwinkel als horizontalen mal Höhe/Breite des
// Viewports: bei 16:9 schrumpft das Bild oben und unten (Vert-). Ein Stub ersetzt die drei Befehle dort:
// Für die Ansichten 1 und 4 (die Spieleransichten auf dem Bildschirm) wird das Verhältnis auf das von 4:3
// gebracht und der Zähler vor 1/tan(horizontal) auf (4/3)/Seitenverhältnis gesetzt. Andere Ansichten
// (Spiegel, Reflexionen) bleiben unverändert.
bool applyFov(const WidescreenSettings& s) {
    uint8_t* site = findUnique("8B 45 58 DB 40 18 C7 44 24 20 00 00 80 3F DA 70 14 8B 45 04 83 F8 01");
    uint8_t* m00 = findUnique("D8 3D ? ? ? ? D9 1F E8");
    if (site == nullptr || m00 == nullptr) {
        return false;
    }
    site += 3;  // fild dword [eax+18h]
    auto* constant = reinterpret_cast<const float*>(static_cast<uintptr_t>(read<uint32_t>(m00 + 2)));
    if (*constant != 1.0f) {
        core::log::write("Sichtfeld: Konstante bei %08X ist %f statt 1.0, nichts geändert", addr(constant), *constant);
        return true;
    }

    g_projectionVertical = 0.75f * aspect(s);
    g_projectionHorizontal = (4.0f / 3.0f) / aspect(s);

    auto* stub = static_cast<uint8_t*>(VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (stub == nullptr) {
        core::log::write("Sichtfeld: kein Speicher für den Stub");
        return true;
    }
    uint8_t code[58] = {
        0xDB, 0x40, 0x18,                                // fild  dword [eax+18h]      (Original)
        0xC7, 0x44, 0x24, 0x20, 0x00, 0x00, 0x80, 0x3F,  // mov   dword [esp+20h], 1.0 (Original)
        0xDA, 0x70, 0x14,                                // fidiv dword [eax+14h]      (Original)
        0x8B, 0x45, 0x04,                                // mov   eax, [ebp+4]         Ansicht
        0x83, 0xF8, 0x01,                                // cmp   eax, 1
        0x74, 0x0D,                                      // je    spieler
        0x83, 0xF8, 0x04,                                // cmp   eax, 4
        0x74, 0x08,                                      // je    spieler
        0xD9, 0x05, 0, 0, 0, 0,                          // fld   [g_one]
        0xEB, 0x0C,                                      // jmp   speichern
        0xD8, 0x0D, 0, 0, 0, 0,                          // spieler: fmul [g_projectionVertical]
        0xD9, 0x05, 0, 0, 0, 0,                          // fld   [g_projectionHorizontal]
        0xD9, 0x1D, 0, 0, 0, 0,                          // speichern: fstp [g_projectionM00]
        0xE9, 0, 0, 0, 0,                                // jmp   zurück hinter die drei Befehle
    };
    auto put32 = [&](size_t offset, const void* value) {
        uint32_t v = addr(value);
        std::memcpy(code + offset, &v, 4);
    };
    put32(29, &g_one);
    put32(37, &g_projectionVertical);
    put32(43, &g_projectionHorizontal);
    put32(49, &g_projectionM00);
    int32_t back = static_cast<int32_t>(reinterpret_cast<uintptr_t>(site + 14) - (reinterpret_cast<uintptr_t>(stub) + 58));
    std::memcpy(code + 54, &back, 4);
    std::memcpy(stub, code, sizeof(code));
    FlushInstructionCache(GetCurrentProcess(), stub, sizeof(code));

    // Erst den Zeiger (g_projectionM00 ist 1.0, ändert also noch nichts), dann den Sprung in den Stub.
    core::mem::put<uint32_t>(reinterpret_cast<uintptr_t>(m00 + 2), addr(&g_projectionM00));
    uint8_t jump[14];
    std::memset(jump, 0x90, sizeof(jump));
    jump[0] = 0xE9;
    int32_t rel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(stub) - (reinterpret_cast<uintptr_t>(site) + 5));
    std::memcpy(jump + 1, &rel, 4);
    core::mem::write(site, jump, sizeof(jump));
    core::log::write("Sichtfeld: Hor+ bei %08X (Stub %08X), m00 bei %08X, vertikal x%.4f, horizontal x%.4f", addr(site),
                     addr(stub), addr(m00), g_projectionVertical, g_projectionHorizontal);
    return true;
}

// --- HUD, Menüs, Videos ---------------------------------------------------------------------------
// Menü und HUD sind auf eine 640x480-Leinwand gezeichnet, 0x40bef1 rechnet x * (2/640) - 1 in den
// Bildschirmraum. Mit Skalierung 1/Mitte und Mitte 240 * Seitenverhältnis steht die Leinwand unverzerrt in
// der Mitte, links und rechts bleibt Rand. Vollbild-Videos sind Objekte dieser Leinwand und laufen so 4:3.
BOOL WINAPI canvasClientRect(HWND, LPRECT rect) {
    // Begrenzung der Mausposition: in Leinwand-Einheiten statt Fensterpixeln, passend zur neuen Mitte
    rect->left = 0;
    rect->top = 0;
    rect->right = static_cast<LONG>(std::lround(2.0f * g_canvasCenter));
    rect->bottom = 480;
    return TRUE;
}

bool applyHud(const WidescreenSettings& s) {
    uint8_t* scaleSite = findUnique("D9 40 10 8A B0 83 00 00 00 D8 0D");
    uint8_t* centerSite = findUnique("D9 45 FC D8 1D ? ? ? ? DF E0 F6 C4 41 75 0F");
    uint8_t* mirror = findUnique("C7 44 24 ? 00 00 DC 43 C7 44 24 ? 00 00 70 41 C7 44 24 ? 00 00 48 43");
    uint8_t* mouseSite = findUnique("A1 ? ? ? ? 8D 88 C0 FE FF FF 8B 44 24 04 66 89 08");
    uint8_t* clampSite = findUnique("8D 44 24 00 50 51 FF 15 ? ? ? ? 8B 06 8B 4C 24 08 3B C1");
    auto feCenter4 = findAll("C7 84 24 ? ? ? ? 00 00 A0 43 C7 84 24 ? ? ? ? 00 00 70 43");
    auto feCenter2 = findAll("C7 44 24 ? 00 00 A0 43 C7 44 24 ? 00 00 70 43");
    if (scaleSite == nullptr || centerSite == nullptr || mirror == nullptr || mouseSite == nullptr ||
        clampSite == nullptr || feCenter4.size() != 4 || feCenter2.size() != 2) {
        return false;
    }
    auto* scale = reinterpret_cast<float*>(static_cast<uintptr_t>(read<uint32_t>(scaleSite + 11)));
    auto* center = reinterpret_cast<float*>(static_cast<uintptr_t>(read<uint32_t>(centerSite + 5)));
    if (*scale != 0.003125f || *center != 320.0f) {
        core::log::write("HUD: Konstanten unerwartet (Skalierung %f, Mitte %f), nichts geändert", *scale, *center);
        return true;
    }

    g_canvasCenter = 240.0f * aspect(s);
    float shift = g_canvasCenter - 320.0f;

    core::mem::put<float>(reinterpret_cast<uintptr_t>(scale), 1.0f / g_canvasCenter);
    core::mem::put<float>(reinterpret_cast<uintptr_t>(center), g_canvasCenter);
    unsigned fe = 0;
    for (uint8_t* p : feCenter4) {
        fe += core::mem::put<float>(reinterpret_cast<uintptr_t>(p + 7), g_canvasCenter) ? 1 : 0;
    }
    for (uint8_t* p : feCenter2) {
        fe += core::mem::put<float>(reinterpret_cast<uintptr_t>(p + 4), g_canvasCenter) ? 1 : 0;
    }

    // Rückspiegel: Viereck x 200..440, mitverschieben
    const size_t mirrorX[] = {4, 20, 42, 64};
    unsigned mirrors = 0;
    for (size_t offset : mirrorX) {
        float x = read<float>(mirror + offset);
        if (x == 200.0f || x == 440.0f) {
            mirrors += core::mem::put<float>(reinterpret_cast<uintptr_t>(mirror + offset), x + shift) ? 1 : 0;
        }
    }

    // Maus: überall, wo kurz nach dem Lesen der Maus-X-Position 320 abgezogen wird, die neue Mitte abziehen.
    uint32_t mouseX = read<uint32_t>(mouseSite + 1);
    int32_t minusCenter = -static_cast<int32_t>(std::lround(g_canvasCenter));
    core::Range code = core::codeSection(GetModuleHandleA(nullptr));
    unsigned cursor = 0;
    for (uint8_t* p = code.begin + 24; p + 6 <= code.begin + code.size; ++p) {
        size_t immediate = 0;
        if (p[0] == 0x81 && p[1] == 0xC2 && read<int32_t>(p + 2) == -320) {  // add edx, -320
            immediate = 2;
        } else if (p[0] == 0x05 && read<int32_t>(p + 1) == -320) {  // add eax, -320
            immediate = 1;
        } else if (p[0] == 0x8D && p[1] == 0x88 && read<int32_t>(p + 2) == -320) {  // lea ecx, [eax-320]
            immediate = 2;
        }
        if (immediate == 0) {
            continue;
        }
        bool afterMouse = false;
        for (uint8_t* q = p - 24; q + 4 <= p; ++q) {
            if (read<uint32_t>(q) == mouseX) {
                afterMouse = true;
                break;
            }
        }
        if (afterMouse) {
            cursor += core::mem::put<int32_t>(reinterpret_cast<uintptr_t>(p + immediate), minusCenter) ? 1 : 0;
        }
    }

    // GetClientRect in der Mausbegrenzung durch canvasClientRect ersetzen (call [imm] -> call rel32 + nop)
    uint8_t* call = clampSite + 6;
    uint8_t patch[6] = {0xE8, 0, 0, 0, 0, 0x90};
    int32_t rel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(&canvasClientRect) - (reinterpret_cast<uintptr_t>(call) + 5));
    std::memcpy(patch + 1, &rel, 4);
    core::mem::write(call, patch, sizeof(patch));

    core::log::write("HUD: Leinwand-Mitte %.2f, Skalierung %f (bei %08X/%08X), %u Frontend-Mitten, %u Spiegel-X, "
                     "%u Maus-Stellen (Maus-X bei %08X, erwartet 30), Mausbegrenzung bei %08X",
                     g_canvasCenter, 1.0f / g_canvasCenter, addr(scale), addr(center), fe, mirrors, cursor, mouseX,
                     addr(call));
    return true;
}

// --- Menürand ------------------------------------------------------------------------------------
// Das Frontend parkt manche Teile links und rechts außerhalb der Leinwand (hereingleitende Texte, Marken).
// Bei 4:3 endet dort der Bildschirm, mit der mittigen Leinwand werden sie im Rand sichtbar. Der Aufruf des
// Frontend-Renderers (0x409ea5, call 0x4f0390, Argument in eax) geht deshalb über eine Hülle, die vorher ein
// Scissor-Rechteck auf den 4:3-Bereich setzt. Der 3D-Hintergrund an den Seiten bleibt.
IDirect3DDevice9** g_device = nullptr;
void* g_feRender = nullptr;
RECT g_clipRect = {};
RECT g_savedRect = {};
DWORD g_savedScissor = FALSE;

void __stdcall clipOn() {
    IDirect3DDevice9* device = *g_device;
    if (device == nullptr) {
        return;
    }
    device->GetRenderState(D3DRS_SCISSORTESTENABLE, &g_savedScissor);
    device->GetScissorRect(&g_savedRect);
    device->SetScissorRect(&g_clipRect);
    device->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE);
}

void __stdcall clipOff() {
    IDirect3DDevice9* device = *g_device;
    if (device == nullptr) {
        return;
    }
    device->SetScissorRect(&g_savedRect);
    device->SetRenderState(D3DRS_SCISSORTESTENABLE, g_savedScissor);
}

// Register und Flags wie beim Original-Aufruf, eax trägt das Argument des Renderers.
__declspec(naked) void feRenderClipped() {
    __asm {
        pushad
        call clipOn
        popad
        call dword ptr [g_feRender]
        pushad
        call clipOff
        popad
        ret
    }
}

bool applyClip(const WidescreenSettings& s) {
    uint8_t* callSite = findUnique("C6 06 01 E8 ? ? ? ? C6 06 00 A1");
    uint8_t* deviceSite = findUnique("A1 ? ? ? ? 8B 08 83 C4 04 57 6A 0E 50 FF 91 E4 00 00 00");
    if (callSite == nullptr || deviceSite == nullptr) {
        return false;
    }
    callSite += 3;
    g_device = reinterpret_cast<IDirect3DDevice9**>(static_cast<uintptr_t>(read<uint32_t>(deviceSite + 1)));
    g_feRender = core::mem::branchTarget(callSite);
    LONG margin = static_cast<LONG>(std::lround((s.width - s.height * 4.0f / 3.0f) / 2.0f));
    g_clipRect = {margin, 0, s.width - margin, s.height};
    core::mem::hookCall(callSite, reinterpret_cast<void*>(&feRenderClipped));
    core::log::write("Menürand: Frontend-Renderer %08X über Hülle bei %08X, sichtbar x %ld bis %ld, Device-Zeiger %08X",
                     addr(g_feRender), addr(callSite), g_clipRect.left, g_clipRect.right, addr(g_device));
    return true;
}

Step g_steps[] = {
    {"Auflösung", applyResolution, false},
    {"Sichtfeld", applyFov, false},
    {"HUD", applyHud, false},
    {"Menürand", applyClip, false},
};

}  // namespace

int applyWidescreen(const WidescreenSettings& s, bool lastTry) {
    g_lastTry = lastTry;
    int open = 0;
    for (Step& step : g_steps) {
        if (step.done) {
            continue;
        }
        if ((step.apply == applyFov && !s.fov) || (step.apply == applyHud && !s.hud) ||
            (step.apply == applyClip && (!s.hud || !s.clipMenu))) {
            step.done = true;
            core::log::write("%s: per INI aus", step.name);
            continue;
        }
        step.done = step.apply(s);
        open += step.done ? 0 : 1;
    }
    return open;
}

void logMissing() {
    for (const Step& step : g_steps) {
        if (!step.done) {
            core::log::write("%s: Muster nicht gefunden, Stelle NICHT gepatcht", step.name);
        }
    }
}

}  // namespace nfsu
