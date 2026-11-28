// ASI-Loader als Proxy-DLL. Derselbe Code wird unter mehreren Namen gebaut (dinput8.dll, dsound.dll, ...).
// Jedes Proxy-Projekt liefert proxy_exports.h (Name der System-DLL, Liste der Exporte) und eine .def mit
// den Ordinalen der XP-DLL. Ablauf beim Laden:
//   1. echte System-DLL aus dem Systemordner laden, jeden Export auflösen,
//   2. alle scripts\*.asi neben dem Proxy laden (alphabetisch), Ergebnis und Fehlercodes ins Log.
// Die Plugins werden sofort geladen, noch im DllMain des Proxys und damit vor dem Einstiegspunkt der Exe.
// So kann jedes Plugin rechtzeitig selbst einen Haken setzen, um auf das Entpacken durch den Kopierschutz
// zu warten. Plugins dürfen in ihrem DllMain deshalb nur Leichtes tun (Log, INI, Hook setzen).
#include "proxy_exports.h"

#include "core/log.h"
#include "core/module.h"
#include "core/version.h"

#include <windows.h>
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#ifndef PROXY_DLL
#error "proxy_exports.h muss PROXY_DLL definieren"
#endif

// Je Export: Zeiger auf die echte Funktion und ein nackter Sprung dorthin.
// Der Sprung lässt Stack und Register unverändert, Aufrufkonvention und Argumente spielen keine Rolle.
#define PROXY_STUB(name)                                \
    static FARPROC g_##name = nullptr;                  \
    extern "C" __declspec(naked) void proxy_##name() {  \
        __asm jmp dword ptr [g_##name]                  \
    }
PROXY_EXPORTS(PROXY_STUB)
#undef PROXY_STUB

namespace {

struct Export {
    const char* name;
    FARPROC* slot;
};

#define PROXY_ENTRY(name) {#name, &g_##name},
const Export kExports[] = {PROXY_EXPORTS(PROXY_ENTRY)};
#undef PROXY_ENTRY

HMODULE g_real = nullptr;

// Ziel für Exporte, die der echten DLL fehlen. Argumente sind unbekannt, also kein Rückweg möglich.
void missingExport() {
    core::log::write("Aufruf eines Exports, den die System-DLL nicht hat: Prozess wird beendet");
    core::log::close();
    ExitProcess(0xC0000139);  // STATUS_ENTRYPOINT_NOT_FOUND
}

std::string directoryOf(const std::string& path) {
    return path.substr(0, path.find_last_of("\\/") + 1);
}

bool endsWithAsi(const char* name) {
    size_t n = std::strlen(name);
    return n > 4 && _stricmp(name + n - 4, ".asi") == 0;
}

// In welcher Sektion liegt der Einstiegspunkt der Exe? Nicht in der ersten: meist ein Kopierschutz-Stub.
void describeExe() {
    HMODULE exe = GetModuleHandleA(nullptr);
    core::Image image = core::imageOf(exe);
    core::log::write("Exe: %s, Basis %08X, Einstieg +%X", core::log::ansi(core::modulePath(nullptr)).c_str(),
                     static_cast<unsigned>(reinterpret_cast<uintptr_t>(image.base)), image.entryPoint);
    if (!image.valid()) {
        return;
    }
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(image.base);
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS32*>(image.base + dos->e_lfanew);
    IMAGE_SECTION_HEADER* sections = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        const IMAGE_SECTION_HEADER& s = sections[i];
        DWORD size = s.Misc.VirtualSize > s.SizeOfRawData ? s.Misc.VirtualSize : s.SizeOfRawData;
        if (image.entryPoint >= s.VirtualAddress && image.entryPoint < s.VirtualAddress + size) {
            char name[9] = {};
            std::memcpy(name, s.Name, 8);
            core::log::write("Einstieg in Sektion %s (%u von %u)%s", name, i + 1, nt->FileHeader.NumberOfSections,
                             i == 0 ? "" : ", vermutlich Kopierschutz: Plugins warten selbst auf das Entpacken");
        }
    }
}

bool loadReal() {
    char system[MAX_PATH];
    UINT n = GetSystemDirectoryA(system, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        core::log::write("Systemordner nicht lesbar: %u", static_cast<unsigned>(GetLastError()));
        return false;
    }
    std::string path = std::string(system) + "\\" + PROXY_DLL;
    g_real = LoadLibraryA(path.c_str());
    if (g_real == nullptr) {
        DWORD error = GetLastError();
        core::log::write("System-DLL %s nicht geladen: Fehler %u %s", core::log::ansi(path).c_str(), static_cast<unsigned>(error),
                         core::log::errorText(error).c_str());
        return false;
    }
    if (g_real == core::selfModule()) {
        core::log::write("%s ist der Proxy selbst (liegt im Systemordner?), keine Weiterleitung möglich", core::log::ansi(path).c_str());
        g_real = nullptr;
        return false;
    }
    core::log::write("System-DLL: %s bei %08X", core::log::ansi(path).c_str(), static_cast<unsigned>(reinterpret_cast<uintptr_t>(g_real)));
    return true;
}

void resolveExports() {
    unsigned missing = 0;
    for (const Export& e : kExports) {
        FARPROC proc = g_real ? GetProcAddress(g_real, e.name) : nullptr;
        if (proc == nullptr) {
            ++missing;
            core::log::write("Export %s fehlt in der System-DLL", e.name);
            proc = reinterpret_cast<FARPROC>(&missingExport);
        }
        *e.slot = proc;
    }
    core::log::write("%u Exporte weitergeleitet, %u fehlen",
                     static_cast<unsigned>(sizeof(kExports) / sizeof(kExports[0])) - missing, missing);
}

void loadPlugins() {
    std::string dir = directoryOf(core::modulePath(core::selfModule())) + "scripts\\";
    std::vector<std::string> names;
    WIN32_FIND_DATAA found;
    HANDLE search = FindFirstFileA((dir + "*.asi").c_str(), &found);
    if (search != INVALID_HANDLE_VALUE) {
        do {
            // "*.asi" passt über den kurzen 8.3-Namen auch auf "x.asi_aus": nur echte .asi nehmen.
            if (!(found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && endsWithAsi(found.cFileName)) {
                names.push_back(found.cFileName);
            }
        } while (FindNextFileA(search, &found));
        FindClose(search);
    }
    if (names.empty()) {
        core::log::write("Keine Plugins in %s", core::log::ansi(dir).c_str());
        return;
    }
    std::sort(names.begin(), names.end(),
              [](const std::string& a, const std::string& b) { return _stricmp(a.c_str(), b.c_str()) < 0; });

    // Fehlende Abhängigkeiten sollen im Log landen, nicht als Fehlerfenster von XP während des Starts.
    UINT oldMode = SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    unsigned loaded = 0;
    for (const std::string& name : names) {
        std::string path = dir + name;
        HMODULE plugin = LoadLibraryA(path.c_str());
        if (plugin != nullptr) {
            ++loaded;
            core::log::write("Plugin geladen: scripts\\%s bei %08X", core::log::ansi(name).c_str(),
                             static_cast<unsigned>(reinterpret_cast<uintptr_t>(plugin)));
        } else {
            DWORD error = GetLastError();
            core::log::write("Plugin NICHT geladen: scripts\\%s, Fehler %u %s", core::log::ansi(name).c_str(),
                             static_cast<unsigned>(error), core::log::errorText(error).c_str());
        }
    }
    SetErrorMode(oldMode);
    core::log::write("%u von %u Plugins geladen", loaded, static_cast<unsigned>(names.size()));
}

}  // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        core::log::open("xp-gamefixes-" PROXY_NAME ".log");
        core::log::write("xp-gamefixes Loader als %s, Commit %s", PROXY_DLL, GAMEFIXES_COMMIT);
        describeExe();
        loadReal();
        resolveExports();
        loadPlugins();
    } else if (reason == DLL_PROCESS_DETACH) {
        core::log::write(reserved ? "Prozess endet" : "Loader entladen");
        core::log::close();
        if (reserved == nullptr && g_real != nullptr) {
            FreeLibrary(g_real);
        }
    }
    return TRUE;
}
