// Need for Speed Underground (Speed.exe 1.4 mit SafeDisc 2): Widescreen-Fix.
// Speed.exe ist bis zum Start verschlüsselt. Ein Thread wartet ohne Hooks, bis der Code entpackt ist
// (SafeDisc beendet das Spiel, wenn Kernel32 gehookt wird), und patcht dann im Speicher.
#include "widescreen.h"

#include "core/ini.h"
#include "core/log.h"
#include "core/module.h"
#include "core/unpack.h"
#include "core/version.h"

#include <windows.h>

namespace {

const char kExpectedMd5[] = "95a0cba2466306469a33171e34995d05";
// Steht erst nach dem Entpacken im Code: Start der Projektionsberechnung (siehe widescreen.cpp).
const char kProbe[] = "8B 45 58 DB 40 18 C7 44 24 20 00 00 80 3F DA 70 14 8B 45 04 83 F8 01";

nfsu::WidescreenSettings g_widescreen;

void onUnpacked(const char*) {
    DWORD start = GetTickCount();
    int open = nfsu::applyWidescreen(g_widescreen);
    // Teile des Codes repariert SafeDisc erst später: offene Stellen bis zu 30 s weiter versuchen.
    while (open > 0 && GetTickCount() - start < 30000) {
        Sleep(5);
        open = nfsu::applyWidescreen(g_widescreen);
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

void start() {
    core::log::open();
    core::log::write("xp-gamefixes nfsu.asi, Commit %s", GAMEFIXES_COMMIT);
    core::log::write("Exe: %s", core::log::ansi(core::modulePath(nullptr)).c_str());

    core::Ini ini;
    if (!ini.getBool("Widescreen", "Enabled", true)) {
        core::log::write("Widescreen: per INI aus (INI %s)", ini.exists() ? "gefunden" : "fehlt");
        return;
    }
    g_widescreen.width = ini.getInt("Widescreen", "Width", 0);
    g_widescreen.height = ini.getInt("Widescreen", "Height", 0);
    if (g_widescreen.width <= 0 || g_widescreen.height <= 0) {
        // Beim Laden des Plugins hat das Spiel die Anzeige noch nicht umgestellt: das ist der Desktop.
        g_widescreen.width = GetSystemMetrics(SM_CXSCREEN);
        g_widescreen.height = GetSystemMetrics(SM_CYSCREEN);
    }
    g_widescreen.fov = ini.getBool("Widescreen", "FOV", true);
    g_widescreen.hud = ini.getBool("Widescreen", "HUD", true);
    g_widescreen.clipMenu = ini.getBool("Widescreen", "ClipMenu", true);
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
