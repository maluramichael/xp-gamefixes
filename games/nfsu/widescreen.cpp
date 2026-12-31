#include "widescreen.h"

#include "core/log.h"
#include "core/mem.h"
#include "core/module.h"
#include "core/pattern.h"

#include <windows.h>
#include <d3d9.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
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

template <class T>
T* pointerAt(const uint8_t* p) {
    return reinterpret_cast<T*>(static_cast<uintptr_t>(read<uint32_t>(p)));
}

unsigned addr(const void* p) {
    return static_cast<unsigned>(reinterpret_cast<uintptr_t>(p));
}

struct Step {
    const char* name;
    bool (*apply)(const WidescreenSettings&);
    bool done;
};

// --- Zustand, den setAspect bei jedem Wechsel der Bildgröße neu setzt ---------------------------------
float g_one = 1.0f;
float g_projectionVertical = 1.0f;    // Höhe/Breite des Bildes mal diesem Wert ergibt das 4:3-Verhältnis 0,75
float g_projectionHorizontal = 1.0f;  // (4/3) / Seitenverhältnis
float g_projectionM00 = 1.0f;         // je Ansicht vom Stub gesetzt, ersetzt die 1.0 vor 1/tan(h)
float g_canvasCenter = 320.0f;        // Mitte der 640x480-Leinwand in Leinwand-Einheiten

int* g_presentWidth = nullptr;  // Present-Parameter des Spiels: die echte Bildgröße
int* g_presentHeight = nullptr;

bool g_hudInstalled = false;
float* g_hudScale = nullptr;
float* g_hudCenter = nullptr;
std::vector<float*> g_feCenters;
float* g_mirrorX[4] = {};
float g_mirrorOriginal[4] = {};
std::vector<int32_t*> g_mouseOffsets;

bool g_clipWanted = false;
bool g_clipActive = false;  // nur bei breitem Bild
IDirect3DDevice9** g_device = nullptr;
void* g_feRender = nullptr;
RECT g_clipRect = {};
RECT g_savedRect = {};
DWORD g_savedScissor = FALSE;

void* g_fontRender = nullptr;
wchar_t g_label[32] = L"";
const wchar_t kReplacedLabel[] = L"1280 x 1024";

float g_hudMargin = 0.0f;  // Rand in Leinwand-Einheiten (Mitte - 320), 0 bei 4:3
bool g_inFeClip = false;    // Menürand-Hülle läuft gerade (Scissor gesetzt)
bool g_lastTry = false;  // letzter Versuch: auch mit unvollständigen Treffern patchen

// --- Auflösung -------------------------------------------------------------------------------------
// 0x408760 wählt per Index eine von fünf Auflösungen und ruft damit 0x4086b0 auf, das die
// Present-Parameter setzt. Der fünfte Eintrag (1280x1024, auf einem Breitbild-Monitor nutzlos) bekommt die
// Wunschgröße (Standard: Desktop). Die anderen vier bleiben wie im Original.
// Der Menütext der Einträge kommt aus den Frontend-Paketen, nicht aus der Exe. Bei 0x4f27bf übergibt das
// Spiel jeden Text an die Schriftfunktion 0x4f48b0; der Aufruf geht über fontRenderLabel, die
// "1280 x 1024" gegen die neue Größe tauscht.
void __stdcall swapLabel(const wchar_t** text) {
    if (*text != nullptr && std::wcscmp(*text, kReplacedLabel) == 0) {
        *text = g_label;
    }
}

__declspec(naked) void fontRenderLabel() {
    __asm {
        pushad
        lea eax, [esp + 40]  // 32 Bytes pushad, Rücksprung, erstes Argument: dahinter der Text
        push eax
        call swapLabel
        popad
        jmp dword ptr [g_fontRender]
    }
}

bool applyResolution(const WidescreenSettings& s) {
    uint8_t* slot = findUnique("BE 00 04 00 00 B8 00 05 00 00 50 E8");
    uint8_t* stores = findUnique("89 1D ? ? ? ? 89 1D ? ? ? ? 89 35 ? ? ? ? 89 0D");
    uint8_t* textCall = findUnique("52 8B C3 8D 4C 24 ? E8 ? ? ? ? 5F 5E 8B E5 5D C2 04 00");
    // Frontend: zwei feste Aufrufe mit 800x600 (push 800, mov esi 600), die Liste gilt nur fürs Rennen.
    auto frontend = findAll("68 20 03 00 00 BE 58 02 00 00");
    if (slot == nullptr || stores == nullptr || textCall == nullptr || frontend.size() != 2) {
        return false;
    }
    for (uint8_t* p : frontend) {
        core::mem::put<int32_t>(reinterpret_cast<uintptr_t>(p + 1), s.width);
        core::mem::put<int32_t>(reinterpret_cast<uintptr_t>(p + 6), s.height);
    }
    g_presentWidth = pointerAt<int>(stores + 2);
    g_presentHeight = pointerAt<int>(stores + 14);

    core::mem::put<int32_t>(reinterpret_cast<uintptr_t>(slot + 1), s.height);
    core::mem::put<int32_t>(reinterpret_cast<uintptr_t>(slot + 6), s.width);

    _snwprintf(g_label, sizeof(g_label) / sizeof(g_label[0]) - 1, L"%d x %d", s.width, s.height);
    textCall += 7;
    g_fontRender = core::mem::branchTarget(textCall);
    core::mem::hookCall(textCall, reinterpret_cast<void*>(&fontRenderLabel));

    core::log::write("Auflösung: Frontend (%08X, %08X) und fünfter Listenpunkt fürs Rennen (1280x1024, bei %08X) "
                     "werden %dx%d, Text \"%ls\" über Hülle bei %08X; Bildgröße wird an %08X/%08X beobachtet",
                     addr(frontend[0]), addr(frontend[1]), addr(slot), s.width, s.height, g_label, addr(textCall),
                     addr(g_presentWidth), addr(g_presentHeight));
    return true;
}

// --- Mode table ------------------------------------------------------------------------------------
// 0x410c50 enumerates the display modes and marks which of the five list entries exist, comparing them with
// the widths at 0x70100c and the heights at 0x701020. When a profile is loaded, 0x410e12 looks its entry up
// there. If the mode is missing, the search loop runs past the end of the table and the game dies. The fifth
// entry still says 1280x1024 here, which many widescreen monitors and capture cards do not offer, so it has
// to become the wanted size as well.
bool applyModeTable(const WidescreenSettings& s) {
    uint8_t* site = findUnique("3B 90 ? ? ? ? 75 0E 3B 88 ? ? ? ? 75 06 89 98");
    if (site == nullptr) {
        return false;
    }
    int32_t* width = pointerAt<int32_t>(site + 2) + 4;
    int32_t* height = pointerAt<int32_t>(site + 10) + 4;
    if (*width != 1280 || *height != 1024) {
        return false;  // .data not decrypted yet, try again
    }
    core::mem::put<int32_t>(reinterpret_cast<uintptr_t>(width), s.width);
    core::mem::put<int32_t>(reinterpret_cast<uintptr_t>(height), s.height);
    core::log::write("Mode table: fifth entry (%08X, %08X) changed from 1280x1024 to %dx%d", addr(width), addr(height),
                     s.width, s.height);
    return true;
}

// --- Missing mode ----------------------------------------------------------------------------------
// 0x410e12 checks the resolution index of the loaded profile against the mode table. If the mode is missing,
// the original loop at 0x410e30 has no upper limit and runs past the table until the game dies. Its place is
// taken by a fallback to the fifth entry, which has the wanted size, or to the first one (640x480) if the
// game does not list the wanted size either.
bool applyMissingMode(const WidescreenSettings&) {
    uint8_t* site = findUnique("A1 ? ? ? ? 8B 0C 85 ? ? ? ? 85 C9 75 21 85 C0 7C 1D EB 08");
    if (site == nullptr) {
        return false;
    }
    uint8_t patch[18] = {
        0x33, 0xC0,              // xor eax, eax
        0x39, 0x05, 0, 0, 0, 0,  // cmp [table + 4 * 4], eax
        0x74, 0x02,              // je  store
        0xB0, 0x04,              // mov al, 4
        0xA3, 0, 0, 0, 0,        // store: mov [index], eax
        0xC3,                    // ret
    };
    uint32_t fifth = read<uint32_t>(site + 8) + 16;
    std::memcpy(patch + 4, &fifth, 4);
    std::memcpy(patch + 13, site + 1, 4);
    core::mem::write(site + 16, patch, sizeof(patch));
    core::log::write("Missing mode: fallback to the fifth entry, then to 640x480, at %08X", addr(site + 16));
    return true;
}

// --- Sichtfeld (Hor+) -----------------------------------------------------------------------------
// Die Projektion (0x40ddd2) rechnet den vertikalen Halbwinkel als horizontalen mal Höhe/Breite des
// Viewports: bei 16:9 schrumpft das Bild oben und unten (Vert-). Ein Stub ersetzt die drei Befehle dort:
// Für die Ansichten 1 und 4 (die Spieleransichten auf dem Bildschirm) multipliziert er das Verhältnis mit
// g_projectionVertical und setzt den Zähler vor 1/tan(horizontal) auf g_projectionHorizontal. Bei 4:3 sind
// beide 1.0, dann rechnet das Spiel wie im Original. Andere Ansichten (Spiegel, Reflexionen) bleiben bei 1.0.
bool applyFov(const WidescreenSettings&) {
    uint8_t* site = findUnique("8B 45 58 DB 40 18 C7 44 24 20 00 00 80 3F DA 70 14 8B 45 04 83 F8 01");
    uint8_t* m00 = findUnique("D8 3D ? ? ? ? D9 1F E8");
    if (site == nullptr || m00 == nullptr) {
        return false;
    }
    site += 3;  // fild dword [eax+18h]
    const float* constant = pointerAt<float>(m00 + 2);
    if (*constant != 1.0f) {
        core::log::write("Sichtfeld: Konstante bei %08X ist %f statt 1.0, nichts geändert", addr(constant), *constant);
        return true;
    }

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
    core::log::write("Sichtfeld: Hor+-Stub %08X an %08X, m00 bei %08X", addr(stub), addr(site), addr(m00));
    return true;
}

// --- HUD, Menüs, Videos ---------------------------------------------------------------------------
// Menü und HUD sind auf eine 640x480-Leinwand gezeichnet, 0x40bef1 rechnet x * (2/640) - 1 in den
// Bildschirmraum. Mit Skalierung 1/Mitte und Mitte 240 * Seitenverhältnis steht die Leinwand unverzerrt in
// der Mitte, links und rechts bleibt Rand. Vollbild-Videos sind Objekte dieser Leinwand und laufen so 4:3.
// Hier werden nur die Stellen gesucht; die Werte setzt setAspect.
BOOL WINAPI canvasClientRect(HWND, LPRECT rect) {
    // Begrenzung der Mausposition: in Leinwand-Einheiten statt Fensterpixeln, passend zur Mitte
    rect->left = 0;
    rect->top = 0;
    rect->right = static_cast<LONG>(std::lround(2.0f * g_canvasCenter));
    rect->bottom = 480;
    return TRUE;
}

bool applyHud(const WidescreenSettings&) {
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
    float* scale = pointerAt<float>(scaleSite + 11);
    float* center = pointerAt<float>(centerSite + 5);
    if (*scale != 0.003125f || *center != 320.0f) {
        core::log::write("HUD: Konstanten unerwartet (Skalierung %f, Mitte %f), nichts geändert", *scale, *center);
        return true;
    }
    g_hudScale = scale;
    g_hudCenter = center;
    for (uint8_t* p : feCenter4) {
        g_feCenters.push_back(reinterpret_cast<float*>(p + 7));
    }
    for (uint8_t* p : feCenter2) {
        g_feCenters.push_back(reinterpret_cast<float*>(p + 4));
    }

    // Rückspiegel: Viereck x 200..440, wird um (Mitte - 320) verschoben
    const size_t mirrorX[] = {4, 20, 42, 64};
    for (size_t i = 0; i < 4; ++i) {
        g_mirrorX[i] = reinterpret_cast<float*>(mirror + mirrorX[i]);
        g_mirrorOriginal[i] = *g_mirrorX[i];
    }

    // Maus: überall, wo kurz nach dem Lesen der Maus-X-Position 320 abgezogen wird.
    uint32_t mouseX = read<uint32_t>(mouseSite + 1);
    core::Range code = core::codeSection(GetModuleHandleA(nullptr));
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
        for (uint8_t* q = p - 24; q + 4 <= p; ++q) {
            if (read<uint32_t>(q) == mouseX) {
                g_mouseOffsets.push_back(reinterpret_cast<int32_t*>(p + immediate));
                break;
            }
        }
    }

    // GetClientRect in der Mausbegrenzung durch canvasClientRect ersetzen (call [imm] -> call rel32 + nop)
    uint8_t* call = clampSite + 6;
    uint8_t patch[6] = {0xE8, 0, 0, 0, 0, 0x90};
    int32_t rel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(&canvasClientRect) - (reinterpret_cast<uintptr_t>(call) + 5));
    std::memcpy(patch + 1, &rel, 4);
    core::mem::write(call, patch, sizeof(patch));

    g_hudInstalled = true;
    core::log::write("HUD: Skalierung %08X, Mitte %08X, %u Frontend-Mitten, Spiegel %08X, %u Maus-Stellen (Maus-X "
                     "%08X, erwartet 30), Mausbegrenzung %08X",
                     addr(scale), addr(center), static_cast<unsigned>(g_feCenters.size()), addr(mirror),
                     static_cast<unsigned>(g_mouseOffsets.size()), mouseX, addr(call));
    return true;
}

// --- Menürand ------------------------------------------------------------------------------------
// Das Frontend parkt manche Teile links und rechts außerhalb der Leinwand (hereingleitende Texte, Marken).
// Bei 4:3 endet dort der Bildschirm, mit der mittigen Leinwand werden sie im Rand sichtbar. Der Aufruf des
// Frontend-Renderers (0x409ea5, call 0x4f0390, Argument in eax) geht deshalb über eine Hülle, die bei
// breitem Bild vorher ein Scissor-Rechteck auf den 4:3-Bereich setzt. Der 3D-Hintergrund bleibt.
void __stdcall clipOn() {
    IDirect3DDevice9* device = *g_device;
    if (device == nullptr || !g_clipActive) {
        return;
    }
    device->GetRenderState(D3DRS_SCISSORTESTENABLE, &g_savedScissor);
    device->GetScissorRect(&g_savedRect);
    device->SetScissorRect(&g_clipRect);
    device->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE);
    g_inFeClip = true;
}

void __stdcall clipOff() {
    IDirect3DDevice9* device = *g_device;
    if (device == nullptr || !g_clipActive) {
        return;
    }
    g_inFeClip = false;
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

bool applyClip(const WidescreenSettings&) {
    uint8_t* callSite = findUnique("C6 06 01 E8 ? ? ? ? C6 06 00 A1");
    uint8_t* deviceSite = findUnique("A1 ? ? ? ? 8B 08 83 C4 04 57 6A 0E 50 FF 91 E4 00 00 00");
    if (callSite == nullptr || deviceSite == nullptr) {
        return false;
    }
    callSite += 3;
    g_device = pointerAt<IDirect3DDevice9*>(deviceSite + 1);
    g_feRender = core::mem::branchTarget(callSite);
    core::mem::hookCall(callSite, reinterpret_cast<void*>(&feRenderClipped));
    g_clipWanted = true;
    core::log::write("Menürand: Frontend-Renderer %08X über Hülle bei %08X, Device-Zeiger %08X", addr(g_feRender),
                     addr(callSite), addr(g_device));
    return true;
}

// --- HUD an die Bildränder -------------------------------------------------------------------------
// Im Rennen zeichnet das Frontend die HUD-Pakete (HUD_SingleRace, HUD_Drift, drag_HUD_test, 2PHudTop,
// 2PHudBot) wie Menüs auf die mittige Leinwand. Positionen der Objekte sind Abstände zur Leinwandmitte
// (pData+1Ch, x < 0 links). Jedes Objekt und jede Gruppe holt ihre Matrix aus 0x4f1810; dort liest
// "mov eax,[edi+1Ch]; mov ecx,[edi+20h]" die Position. Der Haken schiebt in HUD-Paketen alles, was mehr
// als die Totzone links oder rechts der Mitte liegt, um den Rand nach außen. Kinder einer Gruppe, die
// selbst schon verschoben ist, fahren mit ihr mit (absolute x der Elterngruppe bei ctx + Slot*D0h + 60h).
// Welches Paket gezeichnet wird, merkt sich ein Haken am Anfang von BeginPackage (0x4f56a0).
// Die Streckenkarte hat einen eigenen Pfad: Mittelpunkt [map+68h] wird einmal je Rennen gesetzt (0x58e5b2).
const char* const kHudPackages[] = {"HUD_SingleRace.fng", "HUD_Drift.fng", "drag_HUD_test.fng", "2PHudTop.fng",
                                     "2PHudBot.fng"};
uint32_t g_hudHashes[5] = {};
bool g_edgePackage = false;      // gerade wird ein HUD-Paket gezeichnet
const char* g_packageName = "";  // für die Probe
float g_deadZone = 32.0f;
bool g_probe = false;
void* g_objXReturn = nullptr;
void* g_beginReturn = nullptr;
uint32_t* g_beginOperand = nullptr;  // Adresse aus "mov eax,[imm32]" am Anfang von BeginPackage
void* g_mapReturn = nullptr;
float* g_mapMultiplier = nullptr;   // Operand von "fmul [imm32]" in der Kartenanlage
const void* g_probeSeen[512] = {};
size_t g_probeCount = 0;

uint32_t packageHash(const char* name) {
    uint32_t h = 0xFFFFFFFFu;
    for (; *name != 0; ++name) {
        unsigned char c = static_cast<unsigned char>(*name);
        if (c >= 'a' && c <= 'z') {
            c = static_cast<unsigned char>(c - 'a' + 'A');
        }
        h = h * 33u + c;
    }
    return h;
}

float edgeShift(float absolute) {
    if (absolute > g_deadZone) {
        return g_hudMargin;
    }
    if (absolute < -g_deadZone) {
        return -g_hudMargin;
    }
    return 0.0f;
}

void probe(const void* data, int slot, float x, float y, float parent, float absolute, float shift) {
    if (!g_probe || g_probeCount >= 512) {
        return;
    }
    for (size_t i = 0; i < g_probeCount; ++i) {
        if (g_probeSeen[i] == data) {
            return;
        }
    }
    g_probeSeen[g_probeCount++] = data;
    core::log::write("Probe %s: pData %08X Slot %d x %.1f y %.1f Eltern %.1f absolut %.1f -> %+.1f", g_packageName,
                     addr(data), slot, x, y, parent, absolute, shift);
}

uint32_t __stdcall edgeX(const uint8_t* data, const uint8_t* ctx, int slot) {
    float x = read<float>(data + 0x1C);
    if (!g_edgePackage || g_hudMargin <= 0.0f) {
        return read<uint32_t>(data + 0x1C);
    }
    float parent = 0.0f;
    float absolute = x;
    float shift = 0.0f;
    slot &= 0xFFFF;
    if (slot > 0 && slot < 0x40) {
        parent = read<float>(ctx + slot * 0xD0 + 0x60);
        absolute = x + parent;
        if (std::fabs(parent) <= g_deadZone) {
            shift = edgeShift(absolute);
        }
    } else {
        shift = edgeShift(absolute);
    }
    probe(data, slot, x, read<float>(data + 0x20), parent, absolute, shift);
    x += shift;
    uint32_t bits;
    std::memcpy(&bits, &x, sizeof(bits));
    return bits;
}

// Ersetzt "mov eax,[edi+1Ch]; mov ecx,[edi+20h]" (6 Bytes). edx (1.0) lebt, esp ist ausgerichtet:
// Argumente der Funktion über ebp (ctx [ebp+8], Slot der Elterngruppe [ebp+10h]).
__declspec(naked) void objXStub() {
    __asm {
        push edx
        push dword ptr [ebp + 0x10]
        push dword ptr [ebp + 0x08]
        push edi
        call edgeX
        pop edx
        mov ecx, [edi + 0x20]
        jmp dword ptr [g_objXReturn]
    }
}

void __stdcall onBeginPackage(const uint8_t* package) {
    uint32_t hash = read<uint32_t>(package + 0x10);
    bool hud = false;
    for (uint32_t h : g_hudHashes) {
        hud = hud || h == hash;
    }
    g_edgePackage = hud && g_hudMargin > 0.0f;
    g_packageName = pointerAt<const char>(package + 0x0C);
    // HUD-Pakete dürfen in den Rand, alle anderen bleiben im 4:3-Bereich (nur innerhalb der Menürand-Hülle).
    if (g_inFeClip && g_device != nullptr && *g_device != nullptr) {
        (*g_device)->SetRenderState(D3DRS_SCISSORTESTENABLE, g_edgePackage ? FALSE : TRUE);
    }
}

// Ersetzt "mov eax,[imm32]" (5 Bytes) am Anfang von BeginPackage (thiscall, [esp+4] = Paket).
__declspec(naked) void beginPackageStub() {
    __asm {
        pushad
        push dword ptr [esp + 36]
        call onBeginPackage
        popad
        mov eax, [g_beginOperand]
        mov eax, [eax]
        jmp dword ptr [g_beginReturn]
    }
}

void __stdcall onMapCreated(const uint8_t* data, uint8_t* map) {
    if (g_hudMargin <= 0.0f) {
        return;
    }
    float x = read<float>(data + 0x1C);
    float shift = edgeShift(x);
    float* center = reinterpret_cast<float*>(map + 0x68);
    *center += shift;
    core::log::write("HUD-Ränder: Streckenkarte x %.1f -> Mitte %.1f (%+.1f)", x, *center, shift);
}

// Ersetzt "fld [eax+3Ch]; fmul [imm32]" (9 Bytes) nach dem Speichern des Kartenmittelpunkts.
// eax = pData des Platzhalters, ebx = Karte, x87-Stapel leer.
__declspec(naked) void mapStub() {
    __asm {
        pushad
        push ebx
        push eax
        call onMapCreated
        popad
        fld dword ptr [eax + 0x3C]
        push ecx
        mov ecx, [g_mapMultiplier]
        fmul dword ptr [ecx]
        pop ecx
        jmp dword ptr [g_mapReturn]
    }
}

bool applyEdges(const WidescreenSettings& s) {
    uint8_t* objX = findUnique("8B 47 1C 8B 4F 20 89 84 24 10 01 00 00");
    uint8_t* begin = findUnique("A1 ? ? ? ? 53 56 33 DB 3B C3 8B F1 57 8B 7C 24 10 C6 46 06 01");
    uint8_t* map = findUnique("D9 5B 6C D9 40 3C D8 0D ? ? ? ? D9 40 38");
    if (objX == nullptr || begin == nullptr) {
        return false;
    }
    for (size_t i = 0; i < 5; ++i) {
        g_hudHashes[i] = packageHash(kHudPackages[i]);
    }
    g_deadZone = s.edgeDeadZone;
    g_probe = s.edgeProbe;
    g_beginOperand = pointerAt<uint32_t>(begin + 1);
    g_beginReturn = begin + 5;
    g_objXReturn = objX + 6;
    core::mem::hookJump(begin, reinterpret_cast<void*>(&beginPackageStub));
    core::mem::hookJump(objX, reinterpret_cast<void*>(&objXStub));
    core::mem::nop(objX + 5, 1);
    if (map != nullptr) {
        g_mapMultiplier = pointerAt<float>(map + 8);
        g_mapReturn = map + 12;
        core::mem::hookJump(map + 3, reinterpret_cast<void*>(&mapStub));
        core::mem::nop(map + 8, 4);
    }
    core::log::write("HUD-Ränder: Objektposition %08X, BeginPackage %08X, Streckenkarte %08X, Totzone %.0f, Probe %d",
                     addr(objX), addr(begin), addr(map), g_deadZone, g_probe ? 1 : 0);
    return true;
}

Step g_steps[] = {
    {"Auflösung", applyResolution, false},
    {"Mode table", applyModeTable, false},
    {"Missing mode", applyMissingMode, false},
    {"Sichtfeld", applyFov, false},
    {"HUD", applyHud, false},
    {"Menürand", applyClip, false},
    {"HUD-Ränder", applyEdges, false},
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
            (step.apply == applyClip && (!s.hud || !s.clipMenu)) ||
            (step.apply == applyEdges && (!s.hud || !s.hudEdges))) {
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

bool currentSize(int& width, int& height) {
    if (g_presentWidth == nullptr || g_presentHeight == nullptr) {
        return false;
    }
    width = *g_presentWidth;
    height = *g_presentHeight;
    return width > 0 && height > 0;
}

void setAspect(int width, int height) {
    float r = static_cast<float>(width) / static_cast<float>(height);
    bool wide = r > 4.0f / 3.0f + 0.01f;

    // Sichtfeld: bei 4:3 oder schmaler 1.0, dann rechnet das Spiel wie im Original
    g_projectionVertical = wide ? 0.75f * r : 1.0f;
    g_projectionHorizontal = wide ? (4.0f / 3.0f) / r : 1.0f;

    if (g_hudInstalled) {
        g_canvasCenter = wide ? 240.0f * r : 320.0f;
        float shift = g_canvasCenter - 320.0f;
        g_hudMargin = shift;
        core::mem::put<float>(reinterpret_cast<uintptr_t>(g_hudScale), 1.0f / g_canvasCenter);
        core::mem::put<float>(reinterpret_cast<uintptr_t>(g_hudCenter), g_canvasCenter);
        for (float* p : g_feCenters) {
            core::mem::put<float>(reinterpret_cast<uintptr_t>(p), g_canvasCenter);
        }
        for (size_t i = 0; i < 4; ++i) {
            core::mem::put<float>(reinterpret_cast<uintptr_t>(g_mirrorX[i]), g_mirrorOriginal[i] + shift);
        }
        int32_t minusCenter = -static_cast<int32_t>(std::lround(g_canvasCenter));
        for (int32_t* p : g_mouseOffsets) {
            core::mem::put<int32_t>(reinterpret_cast<uintptr_t>(p), minusCenter);
        }
    }

    LONG margin = wide ? static_cast<LONG>(std::lround((width - height * 4.0f / 3.0f) / 2.0f)) : 0;
    g_clipRect = {margin, 0, width - margin, height};
    g_clipActive = g_clipWanted && wide;

    core::log::write("Bildgröße %dx%d (%.3f): %s, Leinwand-Mitte %.2f, Sichtfeld vertikal x%.4f horizontal x%.4f, "
                     "Menürand %s",
                     width, height, r, wide ? "breit" : "4:3 oder schmaler, wie Original", g_canvasCenter,
                     g_projectionVertical, g_projectionHorizontal, g_clipActive ? "begrenzt" : "aus");
}

}  // namespace nfsu
