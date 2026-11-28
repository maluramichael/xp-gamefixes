// Analyse-Plugin: schreibt das Speicherabbild der Exe in eine Datei, nachdem der Kopierschutz den Code
// entschlüsselt hat. Nur für die statische Analyse auf dem Entwicklungsrechner (Muster und Adressen finden).
// Das Abbild ist keine lauffähige Exe: keine Importtabelle, kein Einstiegspunkt, nichts wird repariert.
// Nie ausführen, nie verteilen, nie einchecken.
//
// Ablauf (eigener Thread, der Code des Spiels wird nicht verändert; nur mit ProbeUnpack=1 kommen
// Hooks auf einige Kernel32-Funktionen dazu, die protokollieren, wann der Code entpackt ist):
//   1. Hash des ersten Code-Abschnitts beim Laden merken (noch verschlüsselt),
//   2. warten, bis der Prozess ein sichtbares Fenster hat (oder FallbackSeconds um sind),
//   3. DelaySeconds warten, dann Count Abbilder im Abstand IntervalSeconds schreiben,
//      je nach gamefixes-dump\<n>\ neben der Exe: image.bin, sections.txt, modules.txt.
// sections.txt nennt den Hash beim Start und beim Abbild: verschieden heißt entschlüsselt.
#include "core/ini.h"
#include "core/log.h"
#include "core/module.h"
#include "core/unpack.h"
#include "core/version.h"

#include <windows.h>
#include <tlhelp32.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

struct Settings {
    int delaySeconds = 15;
    int count = 2;
    int intervalSeconds = 60;
    int fallbackSeconds = 180;
    bool probeUnpack = true;
    std::string folder;  // leer = gamefixes-dump\ neben der Exe
};

Settings g_settings;
DWORD g_startTick = 0;
uint32_t g_codeHashAtStart = 0;
uint32_t g_codeHashAtUnpack = 0;  // 0 = Entpacken (noch) nicht erkannt
std::string g_unpackTrigger;
volatile LONG g_written = 0;

struct Section {
    char name[9] = {};
    uint32_t rva = 0;
    uint32_t virtualSize = 0;
    uint32_t rawPointer = 0;
    uint32_t rawSize = 0;
    uint32_t characteristics = 0;
};

std::vector<Section> sectionsOf(const core::Image& image) {
    std::vector<Section> result;
    if (!image.valid()) {
        return result;
    }
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(image.base);
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS32*>(image.base + dos->e_lfanew);
    IMAGE_SECTION_HEADER* s = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        Section out;
        std::memcpy(out.name, s[i].Name, 8);
        out.rva = s[i].VirtualAddress;
        out.virtualSize = s[i].Misc.VirtualSize;
        out.rawPointer = s[i].PointerToRawData;
        out.rawSize = s[i].SizeOfRawData;
        out.characteristics = s[i].Characteristics;
        result.push_back(out);
    }
    return result;
}

bool readable(const MEMORY_BASIC_INFORMATION& info) {
    if (info.State != MEM_COMMIT || (info.Protect & (PAGE_GUARD | PAGE_NOACCESS))) {
        return false;
    }
    return (info.Protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ |
                            PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
}

// Ruft fn(adresse, größe, info) für jeden Speicherbereich in [begin, end) auf.
template <class Fn>
void forEachRegion(uint8_t* begin, uint8_t* end, Fn fn) {
    uint8_t* cursor = begin;
    while (cursor < end) {
        MEMORY_BASIC_INFORMATION info;
        if (VirtualQuery(cursor, &info, sizeof(info)) == 0) {
            fn(cursor, static_cast<size_t>(end - cursor), nullptr);
            return;
        }
        uint8_t* regionEnd = static_cast<uint8_t*>(info.BaseAddress) + info.RegionSize;
        if (regionEnd > end) {
            regionEnd = end;
        }
        fn(cursor, static_cast<size_t>(regionEnd - cursor), &info);
        cursor = regionEnd;
    }
}

// FNV-1a über die lesbaren Seiten eines Bereichs, unlesbare zählen als Nullen.
uint32_t hashRange(uint8_t* begin, size_t size) {
    uint32_t hash = 2166136261u;
    forEachRegion(begin, begin + size, [&](uint8_t* p, size_t n, const MEMORY_BASIC_INFORMATION* info) {
        bool ok = info != nullptr && readable(*info);
        for (size_t i = 0; i < n; ++i) {
            hash = (hash ^ (ok ? p[i] : 0u)) * 16777619u;
        }
    });
    return hash;
}

// Erster Abschnitt mit Code (bei SafeDisc-Exes .text, verschlüsselt bis zum Entpacken).
bool codeSection(const core::Image& image, Section& out) {
    for (const Section& s : sectionsOf(image)) {
        if (s.characteristics & IMAGE_SCN_CNT_CODE) {
            out = s;
            return true;
        }
    }
    return false;
}

uint32_t codeHash() {
    core::Image image = core::imageOf(GetModuleHandleA(nullptr));
    Section text;
    if (!codeSection(image, text)) {
        return 0;
    }
    size_t size = text.virtualSize ? text.virtualSize : text.rawSize;
    return hashRange(image.base + text.rva, size);
}

BOOL CALLBACK findOwnWindow(HWND window, LPARAM found) {
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (pid == GetCurrentProcessId() && IsWindowVisible(window)) {
        *reinterpret_cast<bool*>(found) = true;
        return FALSE;
    }
    return TRUE;
}

bool hasVisibleWindow() {
    bool found = false;
    EnumWindows(findOwnWindow, reinterpret_cast<LPARAM>(&found));
    return found;
}

std::string exeDirectory() {
    std::string exe = core::modulePath(nullptr);
    return exe.substr(0, exe.find_last_of('\\') + 1);
}

class TextFile {
public:
    explicit TextFile(const std::string& path)
        : file_(CreateFileA(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                            nullptr)) {
        if (file_ != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(file_, "\xEF\xBB\xBF", 3, &written, nullptr);  // UTF-8 mit BOM, wie das Log
        }
    }
    ~TextFile() {
        if (file_ != INVALID_HANDLE_VALUE) {
            CloseHandle(file_);
        }
    }
    bool ok() const { return file_ != INVALID_HANDLE_VALUE; }
    void line(const char* format, ...) {
        char buffer[1024];
        va_list args;
        va_start(args, format);
        int n = _vsnprintf(buffer, sizeof(buffer) - 2, format, args);
        va_end(args);
        if (n < 0) {
            n = static_cast<int>(sizeof(buffer)) - 2;
        }
        buffer[n++] = '\r';
        buffer[n++] = '\n';
        DWORD written = 0;
        WriteFile(file_, buffer, static_cast<DWORD>(n), &written, nullptr);
    }

private:
    HANDLE file_;
};

const char* protectName(DWORD protect) {
    switch (protect & 0xFF) {
        case PAGE_NOACCESS: return "---";
        case PAGE_READONLY: return "R--";
        case PAGE_READWRITE: return "RW-";
        case PAGE_WRITECOPY: return "RC-";
        case PAGE_EXECUTE: return "--X";
        case PAGE_EXECUTE_READ: return "R-X";
        case PAGE_EXECUTE_READWRITE: return "RWX";
        case PAGE_EXECUTE_WRITECOPY: return "RCX";
        default: return "?";
    }
}

bool writeImage(const std::string& path, const core::Image& image, unsigned& unreadablePages) {
    HANDLE file = CreateFileA(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    bool ok = true;
    unreadablePages = 0;
    static uint8_t zeros[4096];
    forEachRegion(image.base, image.base + image.size, [&](uint8_t* p, size_t n, const MEMORY_BASIC_INFORMATION* info) {
        DWORD written = 0;
        if (info != nullptr && readable(*info)) {
            ok = ok && WriteFile(file, p, static_cast<DWORD>(n), &written, nullptr) && written == n;
        } else {
            // Unlesbares als Nullen, damit Datei-Offset = RVA bleibt.
            unreadablePages += static_cast<unsigned>(n / 4096);
            for (size_t done = 0; done < n; done += sizeof(zeros)) {
                DWORD chunk = static_cast<DWORD>(n - done < sizeof(zeros) ? n - done : sizeof(zeros));
                ok = ok && WriteFile(file, zeros, chunk, &written, nullptr) && written == chunk;
            }
        }
    });
    CloseHandle(file);
    return ok;
}

void writeModules(const std::string& path) {
    TextFile out(path);
    if (!out.ok()) {
        return;
    }
    out.line("# Geladene Module: Basis Größe Name Pfad");
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (snapshot == INVALID_HANDLE_VALUE) {
        out.line("# Toolhelp nicht verfügbar: %u", static_cast<unsigned>(GetLastError()));
        return;
    }
    MODULEENTRY32 entry;
    entry.dwSize = sizeof(entry);
    for (BOOL more = Module32First(snapshot, &entry); more; more = Module32Next(snapshot, &entry)) {
        out.line("%08X %08X %s %s", static_cast<unsigned>(reinterpret_cast<uintptr_t>(entry.modBaseAddr)),
                 static_cast<unsigned>(entry.modBaseSize), core::log::ansi(entry.szModule).c_str(),
                 core::log::ansi(entry.szExePath).c_str());
    }
    CloseHandle(snapshot);
}

void dump(int number, const std::string& exeMd5) {
    std::string root = g_settings.folder.empty() ? exeDirectory() + "gamefixes-dump\\" : g_settings.folder;
    if (root.back() != '\\') {
        root += '\\';
    }
    std::string dir = root + std::to_string(number) + "\\";
    CreateDirectoryA(root.c_str(), nullptr);
    CreateDirectoryA(dir.c_str(), nullptr);

    HMODULE exe = GetModuleHandleA(nullptr);
    core::Image image = core::imageOf(exe);
    uint32_t hashNow = codeHash();
    unsigned seconds = (GetTickCount() - g_startTick) / 1000;

    DWORD attributes = GetFileAttributesA(dir.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY)) {
        core::log::write("Abbild %d: Ordner %s nicht anlegbar: %s", number, core::log::ansi(dir).c_str(),
                         core::log::errorText(GetLastError()).c_str());
        return;
    }

    unsigned unreadable = 0;
    bool ok = writeImage(dir + "image.bin", image, unreadable);
    if (!ok) {
        core::log::write("image.bin: %s", core::log::errorText(GetLastError()).c_str());
    }
    writeModules(dir + "modules.txt");

    TextFile out(dir + "sections.txt");
    SYSTEMTIME t;
    GetLocalTime(&t);
    out.line("# xp-gamefixes dumper, Commit %s", GAMEFIXES_COMMIT);
    out.line("# Nur zur Analyse. Keine lauffähige Exe, nicht ausführen, nicht weitergeben.");
    out.line("exe=%s", core::log::ansi(core::modulePath(nullptr)).c_str());
    out.line("exe_md5=%s", exeMd5.c_str());
    out.line("abbild=%d", number);
    out.line("zeit=%04u-%02u-%02u %02u:%02u:%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    out.line("sekunden_seit_start=%u", seconds);
    out.line("image_base=%08X", static_cast<unsigned>(reinterpret_cast<uintptr_t>(image.base)));
    out.line("size_of_image=%08X", static_cast<unsigned>(image.size));
    out.line("entry_rva=%08X", image.entryPoint);
    out.line("pe_timestamp=%08X", image.timeDateStamp);
    out.line("code_hash_start=%08X", g_codeHashAtStart);
    out.line("code_hash_abbild=%08X", hashNow);
    // Hash im Moment, in dem core::unpack das Entpacken erkannt hat. Gleich code_hash_abbild: Code war da
    // schon vollständig entschlüsselt, ein Fix kann zu diesem Zeitpunkt patchen.
    out.line("code_hash_entpackt=%08X", g_codeHashAtUnpack);
    out.line("entpackt_durch=%s", g_unpackTrigger.empty() ? "-" : g_unpackTrigger.c_str());
    out.line("code_anders=%s", hashNow != g_codeHashAtStart ? "ja" : "nein");
    out.line("unlesbare_seiten=%u", unreadable);
    out.line("# image.bin: Datei-Offset = RVA, Ladeadresse = image_base");
    out.line("# Sektionen: Name RVA VirtualSize RawPointer RawSize Characteristics Hash");
    for (const Section& s : sectionsOf(image)) {
        size_t size = s.virtualSize ? s.virtualSize : s.rawSize;
        out.line("section %-8s %08X %08X %08X %08X %08X %08X", s.name, s.rva, s.virtualSize, s.rawPointer,
                 s.rawSize, s.characteristics, hashRange(image.base + s.rva, size));
    }
    out.line("# Speicherbereiche: Adresse Größe Zustand Schutz");
    forEachRegion(image.base, image.base + image.size, [&](uint8_t* p, size_t n, const MEMORY_BASIC_INFORMATION* info) {
        out.line("region %08X %08X %s %s", static_cast<unsigned>(reinterpret_cast<uintptr_t>(p)),
                 static_cast<unsigned>(n),
                 info == nullptr ? "?" : info->State == MEM_COMMIT ? "commit" : info->State == MEM_RESERVE ? "reserve" : "free",
                 info == nullptr ? "?" : protectName(info->Protect));
    });

    InterlockedIncrement(&g_written);
    core::log::write("Abbild %d nach %u s: %s, %u unlesbare Seiten, Code %s (Hash %08X -> %08X)", number, seconds,
                     ok ? "geschrieben" : "FEHLER beim Schreiben", unreadable,
                     hashNow != g_codeHashAtStart ? "verändert, also entschlüsselt" : "UNVERÄNDERT, noch verschlüsselt?",
                     g_codeHashAtStart, hashNow);
    core::log::write("Ordner: %s", core::log::ansi(dir).c_str());
}

DWORD WINAPI worker(LPVOID) {
    std::string exeMd5 = core::fileMd5(core::modulePath(nullptr));
    core::log::write("Exe-md5: %s", exeMd5.c_str());

    bool window = false;
    for (;;) {
        if (hasVisibleWindow()) {
            window = true;
            break;
        }
        unsigned elapsed = (GetTickCount() - g_startTick) / 1000;
        if (g_settings.fallbackSeconds > 0 && elapsed >= static_cast<unsigned>(g_settings.fallbackSeconds)) {
            break;
        }
        Sleep(250);
    }
    unsigned elapsed = (GetTickCount() - g_startTick) / 1000;
    core::log::write(window ? "Erstes Fenster nach %u s" : "Kein Fenster nach %u s, Abbild trotzdem", elapsed);

    Sleep(static_cast<DWORD>(g_settings.delaySeconds) * 1000);
    for (int i = 1; i <= g_settings.count; ++i) {
        dump(i, exeMd5);
        if (i < g_settings.count) {
            Sleep(static_cast<DWORD>(g_settings.intervalSeconds) * 1000);
        }
    }
    core::log::write("Fertig, %d Abbilder", g_settings.count);
    return 0;
}

void onUnpacked(const char* trigger) {
    g_unpackTrigger = trigger;
    g_codeHashAtUnpack = codeHash();
    core::log::write("Code-Hash beim Erkennen des Entpackens: %08X (beim Laden %08X)", g_codeHashAtUnpack,
                     g_codeHashAtStart);
}

void start() {
    core::Ini ini;
    if (!ini.getBool("Dumper", "Enabled", true)) {
        return;
    }
    g_settings.delaySeconds = ini.getInt("Dumper", "DelaySeconds", g_settings.delaySeconds);
    g_settings.count = ini.getInt("Dumper", "Count", g_settings.count);
    g_settings.intervalSeconds = ini.getInt("Dumper", "IntervalSeconds", g_settings.intervalSeconds);
    g_settings.fallbackSeconds = ini.getInt("Dumper", "FallbackSeconds", g_settings.fallbackSeconds);
    g_settings.folder = ini.getString("Dumper", "Folder");
    g_settings.probeUnpack = ini.getBool("Dumper", "ProbeUnpack", g_settings.probeUnpack);
    if (g_settings.count < 1) g_settings.count = 1;
    if (g_settings.count > 9) g_settings.count = 9;
    if (g_settings.delaySeconds < 0) g_settings.delaySeconds = 0;
    if (g_settings.intervalSeconds < 1) g_settings.intervalSeconds = 1;

    core::log::open();
    g_startTick = GetTickCount();
    core::log::write("xp-gamefixes dumper.asi, Commit %s", GAMEFIXES_COMMIT);
    core::log::write("Exe: %s", core::log::ansi(core::modulePath(nullptr)).c_str());
    core::log::write(
        "Einstellungen: DelaySeconds=%d Count=%d IntervalSeconds=%d FallbackSeconds=%d Folder=%s ProbeUnpack=%d (INI %s)",
        g_settings.delaySeconds, g_settings.count, g_settings.intervalSeconds, g_settings.fallbackSeconds,
        core::log::ansi(g_settings.folder).c_str(), g_settings.probeUnpack ? 1 : 0, ini.exists() ? "gefunden" : "fehlt");

    core::Image image = core::imageOf(GetModuleHandleA(nullptr));
    Section text;
    if (codeSection(image, text)) {
        g_codeHashAtStart = codeHash();
        core::log::write("Code-Abschnitt %s, RVA %08X, Größe %08X, Hash beim Laden %08X", text.name, text.rva,
                         text.virtualSize, g_codeHashAtStart);
    } else {
        core::log::write("Kein Code-Abschnitt gefunden");
    }

    // Probe für die Fixes: erkennt core::unpack das Entpacken, und ist der Code dann schon vollständig?
    // Setzt Kernel32-Hooks; reagiert der Kopierschutz darauf, ProbeUnpack=0 setzen.
    if (g_settings.probeUnpack) {
        core::unpack::whenReady(onUnpacked);
    }

    HANDLE thread = CreateThread(nullptr, 0, worker, nullptr, 0, nullptr);
    if (thread == nullptr) {
        core::log::write("Thread nicht gestartet: %s", core::log::errorText(GetLastError()).c_str());
        return;
    }
    CloseHandle(thread);
}

}  // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        start();
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_written < g_settings.count) {
            core::log::write("Prozess endet nach %u s, %ld von %d Abbildern geschrieben",
                             (GetTickCount() - g_startTick) / 1000, g_written, g_settings.count);
        }
        core::log::close();
    }
    return TRUE;
}
