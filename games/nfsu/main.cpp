// Need for Speed Underground (Speed.exe 1.4 mit SafeDisc 2): Widescreen-Fix.
// Speed.exe ist bis zum Start verschlüsselt. Ein Thread wartet ohne Hooks, bis der Code entpackt ist
// (SafeDisc beendet das Spiel, wenn Kernel32 gehookt wird), und patcht dann im Speicher.
#include "widescreen.h"

#include "core/ini.h"
#include "core/log.h"
#include "core/mem.h"
#include "core/pattern.h"
#include "core/scan.h"
#include "core/module.h"
#include "core/unpack.h"
#include "core/version.h"

#include <windows.h>

#include <cstring>
#include <vector>

namespace {

const char kExpectedMd5[] = "95a0cba2466306469a33171e34995d05";
// Steht erst nach dem Entpacken im Code: Start der Projektionsberechnung (siehe widescreen.cpp).
const char kProbe[] = "8B 45 58 DB 40 18 C7 44 24 20 00 00 80 3F DA 70 14 8B 45 04 83 F8 01";

nfsu::WidescreenSettings g_widescreen;

// Startvideos überspringen (SkipIntro). Der BootFlowManager (Zeiger [kBootManager+2]) baut beim ersten
// Frontend-Start aus einer Tabelle von Paketnamen eine Liste: DiscErrorPC, LS_EAlogo, LS_THXMovie,
// LS_Disclaimer_PC, LS_IntroFMV, LS_Splash_PC, MU_UG_NEwOrLoad_PC2 (Region 0/5: PSA statt THX und
// Disclaimer). Die Tabelle wird gekürzt auf DiscErrorPC, Splash, NEwOrLoad, und das Schleifenende
// (cmp edi, imm32) angepasst. Ohne Intro in der Liste dürfen Titelbild und Hauptmenü nach 30 s Leerlauf
// nicht mehr ins Intro springen (Titelbild: Liste fände den Knoten nicht, Absturz am Filmende). DiscErrorPC bleibt Eintrag 0: nur dann läuft die Disc-Prüfung wie bisher.
// .data ist bis zum Entpacken ebenfalls verschlüsselt, darum erst schreiben, wenn die Namen stimmen, und
// nur, solange der Manager noch nicht gebaut ist.
const char kBootStartB[] = "74 45 BF ?? ?? ?? ?? 8D 9B 00 00 00 00 6A 10 E8";            // +3: Tabelle
const char kBootEndB[] = "83 C7 04 81 FF ?? ?? ?? ?? 89 46 04 89 48 04 89 30 7C C8 EB 46";  // +5: Ende
const char kBootStartA[] = "84 C0 74 3D BF ?? ?? ?? ?? 6A 10 E8";                         // +5: Tabelle
const char kBootEndA[] = "83 C7 04 81 FF ?? ?? ?? ?? 89 46 04 89 48 04 89 30 7C C8 8B 36";  // +5: Ende
const char kBootManager[] = "8B 0D ?? ?? ?? ?? 85 C9 74 6C 8B 41 0C 8B 40 04";             // +2: &Manager
// Nach 30 s Leerlauf springen Titelbild und Hauptmenü ins Intro: jnz -> jmp.
const char kSplashAttract[] = "D8 1D ?? ?? ?? ?? DF E0 F6 C4 41 75 11 8B 46 0C 50 B8";  // +11
const char kMenuAttract[] = "DF E0 F6 C4 41 75 23 8B 55 0C 52 BF";                       // +5

struct SkipIntro {
    bool enabled = true;
    bool tableA = false, tableB = false, splash = false, menu = false;
    bool tooLate = false;
};
SkipIntro g_skip;

uint8_t* findOne(const char* text) {
    std::vector<uint8_t*> hits = core::findInModule(GetModuleHandleA(nullptr), core::Pattern(text), 2);
    return hits.size() == 1 ? hits[0] : nullptr;
}

template <class T>
T readAt(const uint8_t* p) {
    T value;
    std::memcpy(&value, p, sizeof(T));
    return value;
}

// Zeiger auf einen Paketnamen im Image, Vergleich ohne Groß/klein (die Tabelle schreibt "NEwOrLoad").
bool isName(uint32_t pointer, const char* name) {
    core::Image image = core::imageOf(GetModuleHandleA(nullptr));
    const uint8_t* p = reinterpret_cast<const uint8_t*>(pointer);
    size_t length = std::strlen(name) + 1;
    if (p < image.base || p + length > image.base + image.size) {
        return false;
    }
    return _strnicmp(reinterpret_cast<const char*>(p), name, length) == 0;
}

// Kürzt eine Tabelle. true, wenn sie fertig ist (jetzt oder schon vorher gekürzt).
bool shortenTable(const char* name, const char* startPattern, size_t startAt, const char* endPattern) {
    uint8_t* start = findOne(startPattern);
    uint8_t* end = findOne(endPattern);
    if (start == nullptr || end == nullptr) {
        return false;
    }
    uint32_t* table = reinterpret_cast<uint32_t*>(readAt<uint32_t>(start + startAt));
    uint32_t tableEnd = readAt<uint32_t>(end + 5);
    size_t count = (tableEnd - reinterpret_cast<uint32_t>(table)) / 4;
    if (count < 4 || count > 16 || !isName(table[0], "DiscErrorPC.fng")) {
        return false;
    }
    size_t intro = 0;
    for (size_t i = 1; i < count; ++i) {
        if (isName(table[i], "LS_IntroFMV.fng")) {
            intro = i;
        }
    }
    if (count == 3 && isName(table[1], "LS_Splash_PC.fng")) {
        return true;  // schon gekürzt
    }
    if (intro == 0 || count - intro != 3 || !isName(table[intro + 1], "LS_Splash_PC.fng") ||
        !isName(table[intro + 2], "MU_UG_NEwOrLoad_PC2.fng")) {
        return false;
    }
    uint32_t shortened[2] = {table[intro + 1], table[intro + 2]};
    core::mem::write(table + 1, shortened, sizeof(shortened));
    uint32_t newEnd = reinterpret_cast<uint32_t>(table + 3);
    core::mem::write(end + 5, &newEnd, sizeof(newEnd));
    core::log::write("Intro: Bootliste %s bei %p von %u auf 3 Einträge gekürzt (DiscErrorPC, Titel, Profil)",
                     name, table, static_cast<unsigned>(count));
    return true;
}

bool patchBytes(bool& done, const char* name, const char* pattern, size_t offset, const uint8_t* bytes, size_t n) {
    if (done) {
        return true;
    }
    uint8_t* hit = findOne(pattern);
    if (hit == nullptr) {
        return false;
    }
    core::mem::write(hit + offset, bytes, n);
    core::log::write("Intro: %s bei %p", name, hit + offset);
    done = true;
    return true;
}

// Rückgabe: Zahl der offenen Stellen.
int applySkipIntro() {
    if (!g_skip.enabled) {
        return 0;
    }
    int open = 0;
    if (!g_skip.tooLate && !(g_skip.tableA && g_skip.tableB)) {
        uint8_t* manager = findOne(kBootManager);
        uint32_t built = manager ? *reinterpret_cast<uint32_t*>(readAt<uint32_t>(manager + 2)) : 0;
        if (manager != nullptr && built != 0) {
            g_skip.tooLate = true;
            core::log::write("Intro: zu spät, Bootliste schon gebaut (Manager %08X), Logos laufen diesmal", built);
        } else {
            g_skip.tableA = g_skip.tableA || shortenTable("Region 0/5", kBootStartA, 5, kBootEndA);
            g_skip.tableB = g_skip.tableB || shortenTable("Region sonst", kBootStartB, 3, kBootEndB);
            open += (g_skip.tableA ? 0 : 1) + (g_skip.tableB ? 0 : 1);
        }
    }
    static const uint8_t kJmp[] = {0xEB};
    open += patchBytes(g_skip.splash, "Titelbild ohne Leerlauf-Intro", kSplashAttract, 11, kJmp, 1) ? 0 : 1;
    open += patchBytes(g_skip.menu, "Hauptmenü ohne Leerlauf-Intro", kMenuAttract, 5, kJmp, 1) ? 0 : 1;
    return open;
}


void onUnpacked(const char*) {
    DWORD start = GetTickCount();
    int open = nfsu::applyWidescreen(g_widescreen);
    int introOpen = applySkipIntro();
    // Teile des Codes repariert SafeDisc erst später: offene Stellen bis zu 30 s weiter versuchen.
    while ((open > 0 || introOpen > 0) && GetTickCount() - start < 30000) {
        Sleep(5);
        if (open > 0) {
            open = nfsu::applyWidescreen(g_widescreen);
        }
        if (introOpen > 0) {
            introOpen = applySkipIntro();
        }
    }
    if (introOpen > 0) {
        core::log::write("Intro: %d Stellen offen (Tabellen A %d, B %d, Titel %d, Menü %d, zu spät %d)",
                         introOpen, g_skip.tableA ? 1 : 0, g_skip.tableB ? 1 : 0,
                         g_skip.splash ? 1 : 0, g_skip.menu ? 1 : 0, g_skip.tooLate ? 1 : 0);
    }
    if (open > 0) {
        open = nfsu::applyWidescreen(g_widescreen, true);
    }
    if (open > 0) {
        nfsu::logMissing();
    }
    core::log::write("Patchen fertig nach %u ms, %d Stellen offen", GetTickCount() - start, open);

    std::string md5 = core::fileMd5(core::modulePath(nullptr));
    core::log::write("Exe-md5 %s%s", md5.c_str(),
                     md5 == kExpectedMd5 ? " (die Version, für die der Fix gebaut ist)"
                                         : ", ANDERE Version: das Log oben zeigt, welche Stellen gefunden wurden");

    // Bildgröße beobachten: beim Start und bei jedem Wechsel im Videomenü passend einstellen.
    int lastWidth = 0;
    int lastHeight = 0;
    for (;;) {
        int width = 0;
        int height = 0;
        if (nfsu::currentSize(width, height) && (width != lastWidth || height != lastHeight)) {
            nfsu::setAspect(width, height);
            lastWidth = width;
            lastHeight = height;
        }
        Sleep(50);
    }
}

// The game enumerates modes as X8R8G8B8, so only 32 bit modes count.
bool modeOffered(int width, int height) {
    DEVMODEA mode = {};
    mode.dmSize = sizeof(mode);
    for (DWORD i = 0; EnumDisplaySettingsA(nullptr, i, &mode); ++i) {
        if (static_cast<int>(mode.dmPelsWidth) == width && static_cast<int>(mode.dmPelsHeight) == height &&
            mode.dmBitsPerPel == 32) {
            return true;
        }
    }
    return false;
}

// Menus and the fifth list entry both use this size, a mode the display lacks would keep the game from
// starting. Order: INI, desktop, 640x480.
void chooseSize(int width, int height) {
    if (width > 0 && height > 0) {
        if (modeOffered(width, height)) {
            g_widescreen.width = width;
            g_widescreen.height = height;
            return;
        }
        core::log::write("Size %dx%d from the INI is not offered by the display, using the desktop size", width, height);
    }
    // Beim Laden des Plugins hat das Spiel die Anzeige noch nicht umgestellt: das ist der Desktop.
    g_widescreen.width = GetSystemMetrics(SM_CXSCREEN);
    g_widescreen.height = GetSystemMetrics(SM_CYSCREEN);
    if (!modeOffered(g_widescreen.width, g_widescreen.height)) {
        core::log::write("Desktop size %dx%d is not offered in 32 bit, using 640x480", g_widescreen.width,
                         g_widescreen.height);
        g_widescreen.width = 640;
        g_widescreen.height = 480;
    }
}

void start() {
    core::log::open();
    core::log::write("xp-gamefixes nfsu.asi, Commit %s", GAMEFIXES_COMMIT);
    core::log::write("Exe: %s", core::log::ansi(core::modulePath(nullptr)).c_str());

    core::Ini ini;
    if (!ini.getBool("Widescreen", "Enabled", true)) {
        core::log::write("Widescreen: per INI aus (INI %s)", ini.exists() ? "gefunden" : "fehlt");
        return;
    }
    chooseSize(ini.getInt("Widescreen", "Width", 0), ini.getInt("Widescreen", "Height", 0));
    g_widescreen.fov = ini.getBool("Widescreen", "FOV", true);
    g_widescreen.hud = ini.getBool("Widescreen", "HUD", true);
    g_widescreen.clipMenu = ini.getBool("Widescreen", "ClipMenu", true);
    g_widescreen.hudEdges = ini.getBool("Widescreen", "HUDEdges", true);
    g_widescreen.edgeDeadZone = static_cast<float>(ini.getInt("Widescreen", "HUDEdgeDeadZone", 32));
    g_widescreen.edgeProbe = ini.getBool("Widescreen", "HUDEdgeProbe", false);
    core::log::write("HUDEdges=%d, Totzone %.0f, Probe %d", g_widescreen.hudEdges ? 1 : 0,
                     g_widescreen.edgeDeadZone, g_widescreen.edgeProbe ? 1 : 0);
    g_skip.enabled = ini.getBool("Widescreen", "SkipIntro", true);
    core::log::write("SkipIntro=%d", g_skip.enabled ? 1 : 0);
    core::log::write("Widescreen: %dx%d, FOV(Hor+)=%d, HUD=%d, ClipMenu=%d (INI %s)", g_widescreen.width,
                     g_widescreen.height, g_widescreen.fov ? 1 : 0, g_widescreen.hud ? 1 : 0,
                     g_widescreen.clipMenu ? 1 : 0, ini.exists() ? "gefunden" : "fehlt");

    if (!core::unpack::whenFound(onUnpacked, kProbe)) {
        core::log::write("Warten auf das Entpacken nicht möglich, nichts gepatcht");
    }
}

}  // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        start();
    } else if (reason == DLL_PROCESS_DETACH) {
        core::log::close();
    }
    return TRUE;
}
