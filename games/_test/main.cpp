// Test-Plugin: schreibt beim Laden ins Log, in welchem Prozess es steckt.
// Dient zum Prüfen von Loader und Build auf usagi, patcht nichts.
#include "core/ini.h"
#include "core/log.h"
#include "core/module.h"
#include "core/version.h"

#include <windows.h>

namespace {

DWORD WINAPI md5Thread(LPVOID) {
    core::log::write("Exe-md5: %s", core::fileMd5(core::modulePath(nullptr)).c_str());
    return 0;
}

void report() {
    core::Ini ini;
    if (!ini.getBool("Test", "Enabled", true)) {
        return;
    }
    core::log::open();
    SYSTEMTIME t;
    GetLocalTime(&t);
    core::log::write("xp-gamefixes _test.asi, Commit %s, geladen am %04u-%02u-%02u", GAMEFIXES_COMMIT, t.wYear,
                     t.wMonth, t.wDay);

    std::string exe = core::modulePath(nullptr);
    core::Image image = core::imageOf(GetModuleHandleA(nullptr));
    core::log::write("Exe: %s", core::log::ansi(exe).c_str());
    core::log::write("Image-Basis %08X, Größe %X, Einstieg +%X, PE-Zeitstempel %08X",
                     static_cast<unsigned>(reinterpret_cast<uintptr_t>(image.base)), static_cast<unsigned>(image.size),
                     image.entryPoint, image.timeDateStamp);
    core::log::write("Plugin: %s, INI %s", core::log::ansi(core::modulePath(core::selfModule())).c_str(),
                     ini.exists() ? "gefunden" : "fehlt, Standardwerte");
    core::log::write("Prozess %u, Thread %u", static_cast<unsigned>(GetCurrentProcessId()),
                     static_cast<unsigned>(GetCurrentThreadId()));
    if (ini.getBool("Test", "Md5", true)) {
        // CryptoAPI lädt rsaenh.dll nach: nicht unter der Loader-Sperre in DllMain, sondern im eigenen Thread.
        HANDLE thread = CreateThread(nullptr, 0, md5Thread, nullptr, 0, nullptr);
        if (thread != nullptr) {
            CloseHandle(thread);
        }
    }
}

}  // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        report();
    } else if (reason == DLL_PROCESS_DETACH) {
        core::log::write("entladen");
        core::log::close();
    }
    return TRUE;
}
