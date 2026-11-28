// Test für den Kern: Muster-Suche (Schwerpunkt), dazu Hooks und INI-Leser.
// Läuft auf beast als 32-Bit-Konsolenprogramm, Exitcode 0 = alles grün.
#include "core/hook.h"
#include "core/ini.h"
#include "core/mem.h"
#include "core/pattern.h"
#include "core/unpack.h"

#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

int g_failed = 0;
int g_checks = 0;

void check(bool ok, const char* what, int line) {
    ++g_checks;
    if (!ok) {
        ++g_failed;
        std::printf("FEHLER Zeile %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

bool contains(const std::vector<uint8_t*>& v, const void* p) {
    return std::find(v.begin(), v.end(), static_cast<const uint8_t*>(p)) != v.end();
}

void testParse() {
    CHECK(core::Pattern("8B 0D ?? ?? 85 C9").valid());
    CHECK(core::Pattern("8B 0D ?? ?? 85 C9").size() == 6);
    CHECK(core::Pattern("8b 0d ? 85").valid());
    CHECK(core::Pattern("8b 0d ? 85").size() == 4);
    CHECK(core::Pattern("  E8 ?? ?? ?? ??  ").size() == 5);
    CHECK(!core::Pattern("").valid());
    CHECK(!core::Pattern("?? ??").valid());  // nur Platzhalter
    CHECK(!core::Pattern("8B0D").valid());   // fehlender Trenner
    CHECK(!core::Pattern("8G").valid());
    CHECK(!core::Pattern("8").valid());
    CHECK(!core::Pattern("8B ?8").valid());
}

void testFind() {
    const uint8_t data[] = {0x00, 0x8B, 0x0D, 0x11, 0x22, 0x85, 0xC9, 0x8B, 0x0D, 0x33, 0x44, 0x85, 0xC8, 0xAB, 0xCD};
    const size_t n = sizeof(data);

    core::Pattern p("8B 0D ?? ?? 85 C9");
    CHECK(p.find(data, n) == data + 1);
    CHECK(p.findAll(data, n).size() == 1);

    core::Pattern loose("8B 0D ?? ?? 85 ??");
    auto all = loose.findAll(data, n);
    CHECK(all.size() == 2);
    CHECK(all.size() == 2 && all[0] == data + 1 && all[1] == data + 7);
    CHECK(loose.findAll(data, n, 1).size() == 1);

    // Treffer ganz am Anfang und ganz am Ende
    CHECK(core::Pattern("00 8B").find(data, n) == data);
    CHECK(core::Pattern("AB CD").find(data, n) == data + n - 2);
    CHECK(core::Pattern("CD").find(data, n) == data + n - 1);

    // führender Platzhalter: Anker liegt hinter dem Start
    CHECK(core::Pattern("?? 8B 0D").find(data, n) == data);
    CHECK(core::Pattern("?? 00").find(data, n) == nullptr);  // 00 steht nur an Position 0
    CHECK(core::Pattern("?? ?? CD").find(data, n) == data + n - 3);

    // kein Treffer, Muster länger als Puffer, Muster ragt über das Ende
    CHECK(core::Pattern("8B 0D 99").find(data, n) == nullptr);
    CHECK(core::Pattern("00 8B").find(data, 1) == nullptr);
    CHECK(core::Pattern("CD ??").find(data, n) == nullptr);
    CHECK(core::Pattern("00").find(nullptr, 10) == nullptr);

    // überlappende Treffer
    const uint8_t same[] = {0xAA, 0xAA, 0xAA};
    CHECK(core::Pattern("AA AA").findAll(same, 3).size() == 2);
}

// Signatur, die genau einmal als Daten in der Exe steht (.rdata).
const uint8_t kSignature[16] = {0x5A, 0xC3, 0x91, 0x7E, 0x02, 0xF4, 0x66, 0xB8,
                                0x1D, 0xE0, 0x4F, 0x93, 0x27, 0xCA, 0x88, 0x3B};
const char kSignatureText[] = "5A C3 91 7E 02 F4 66 B8 1D E0 4F 93 27 CA 88 3B";

__declspec(align(4096)) uint8_t g_pages[3 * 4096];

void copySignature(uint8_t* to) {
    // über volatile kopieren, damit der Compiler die Bytes nicht als Konstanten in den Code legt
    const volatile uint8_t* from = kSignature;
    for (size_t i = 0; i < sizeof(kSignature); ++i) {
        to[i] = from[i];
    }
}

void testModuleScan() {
    HMODULE exe = GetModuleHandleA(nullptr);
    core::Pattern sig(kSignatureText);
    CHECK(sig.valid());

    auto hits = core::findInModule(exe, sig);
    CHECK(contains(hits, kSignature));

    // Seite 1 unlesbar machen: die Suche muss sie überspringen statt abzustürzen
    // und die Treffer davor und dahinter trotzdem finden.
    copySignature(g_pages + 100);
    copySignature(g_pages + 4096 + 100);
    copySignature(g_pages + 2 * 4096 + 100);
    DWORD old = 0;
    CHECK(VirtualProtect(g_pages + 4096, 4096, PAGE_NOACCESS, &old) != 0);
    hits = core::findInModule(exe, sig);
    VirtualProtect(g_pages + 4096, 4096, old, &old);
    CHECK(contains(hits, kSignature));
    CHECK(contains(hits, g_pages + 100));
    CHECK(!contains(hits, g_pages + 4096 + 100));
    CHECK(contains(hits, g_pages + 2 * 4096 + 100));

    // Muster über eine Seitengrenze
    copySignature(g_pages + 4096 - 8);
    hits = core::findInModule(exe, sig);
    CHECK(contains(hits, g_pages + 4096 - 8));

    // Limit
    CHECK(core::findInModule(exe, sig, 1).size() == 1);
    // Ungültiges Modul
    CHECK(core::findInModule(nullptr, sig).empty());
}

void testHooks() {
    auto* code = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    CHECK(code != nullptr);
    if (code == nullptr) {
        return;
    }
    std::memset(code, 0xCC, 4096);
    DWORD old = 0;
    VirtualProtect(code, 4096, PAGE_EXECUTE_READ, &old);  // wie Code in einer Exe: nicht beschreibbar

    CHECK(core::mem::branchTarget(code + 16) == nullptr);
    CHECK(core::mem::hookCall(code + 16, code + 100));
    CHECK(code[16] == 0xE8);
    int32_t rel = 0;
    std::memcpy(&rel, code + 17, 4);
    CHECK(rel == 100 - 16 - 5);
    CHECK(core::mem::branchTarget(code + 16) == code + 100);

    void* previous = nullptr;
    CHECK(core::mem::hookJump(code + 16, code + 2, &previous));  // rückwärts
    CHECK(previous == code + 100);
    CHECK(code[16] == 0xE9);
    CHECK(core::mem::branchTarget(code + 16) == code + 2);

    CHECK(core::mem::put<float>(reinterpret_cast<uintptr_t>(code + 200), 1.25f));
    CHECK(core::mem::get<float>(reinterpret_cast<uintptr_t>(code + 200)) == 1.25f);
    CHECK(core::mem::nop(code + 300, 3));
    CHECK(code[300] == 0x90 && code[302] == 0x90 && code[303] == 0xCC);

    MEMORY_BASIC_INFORMATION info;
    VirtualQuery(code, &info, sizeof(info));
    CHECK(info.Protect == PAGE_EXECUTE_READ);  // Schutz wiederhergestellt
    VirtualFree(code, 0, MEM_RELEASE);
}

void testIni() {
    char dir[MAX_PATH];
    GetTempPathA(MAX_PATH, dir);
    std::string path = std::string(dir) + "xp-gamefixes-core-tests.ini";
    FILE* f = std::fopen(path.c_str(), "wb");
    CHECK(f != nullptr);
    if (f == nullptr) {
        return;
    }
    std::fputs(
        "[Widescreen]\r\n"
        "Width = 1920 ; Breite\r\n"
        "Hex=0x10\r\n"
        "Negative=-5\r\n"
        "Fov=1.333 # Faktor\r\n"
        "Enabled=on\r\n"
        "Off=FALSE\r\n"
        "Text=  hallo welt  \r\n"
        "Junk=12abc\r\n"
        "Empty=\r\n",
        f);
    std::fclose(f);

    core::Ini ini(path);
    CHECK(ini.exists());
    CHECK(ini.getInt("Widescreen", "Width", 0) == 1920);
    CHECK(ini.getInt("Widescreen", "Hex", 0) == 16);
    CHECK(ini.getInt("Widescreen", "Negative", 0) == -5);
    CHECK(ini.getFloat("Widescreen", "Fov", 0.0f) > 1.332f && ini.getFloat("Widescreen", "Fov", 0.0f) < 1.334f);
    CHECK(ini.getBool("Widescreen", "Enabled", false));
    CHECK(!ini.getBool("Widescreen", "Off", true));
    CHECK(ini.getString("Widescreen", "Text") == "hallo welt");
    CHECK(ini.getInt("Widescreen", "Junk", 7) == 7);
    CHECK(ini.getInt("Widescreen", "Empty", 7) == 7);
    CHECK(ini.getInt("Widescreen", "Missing", 42) == 42);
    CHECK(ini.getString("Fehlt", "Missing", "x") == "x");
    CHECK(!core::Ini(path + ".fehlt").exists());
    DeleteFileA(path.c_str());
}

void testDecode() {
    struct Case {
        uint8_t bytes[8];
        size_t length;
        core::hook::Kind kind;
    };
    using K = core::hook::Kind;
    const Case cases[] = {
        {{0x8B, 0xFF}, 2, K::Plain},                                // mov edi, edi
        {{0x55}, 1, K::Plain},                                      // push ebp
        {{0x8B, 0xEC}, 2, K::Plain},                                // mov ebp, esp
        {{0x83, 0xEC, 0x10}, 3, K::Plain},                          // sub esp, 10h
        {{0x81, 0xEC, 0x00, 0x01, 0x00, 0x00}, 6, K::Plain},        // sub esp, 100h
        {{0x6A, 0x00}, 2, K::Plain},                                // push 0
        {{0x68, 1, 2, 3, 4}, 5, K::Plain},                          // push imm32
        {{0x8B, 0x44, 0x24, 0x04}, 4, K::Plain},                    // mov eax, [esp+4]
        {{0x8B, 0x45, 0x08}, 3, K::Plain},                          // mov eax, [ebp+8]
        {{0x8B, 0x0D, 1, 2, 3, 4}, 6, K::Plain},                    // mov ecx, [abs32]
        {{0x8B, 0x84, 0x24, 0x10, 0x01, 0x00, 0x00}, 7, K::Plain},  // mov eax, [esp+110h]
        {{0x64, 0xA1, 0, 0, 0, 0}, 6, K::Plain},                    // mov eax, fs:[0]
        {{0xC7, 0x45, 0xFC, 0, 0, 0, 0}, 7, K::Plain},              // mov dword [ebp-4], 0
        {{0xFF, 0x15, 1, 2, 3, 4}, 6, K::Plain},                    // call [abs32]
        {{0xFF, 0x25, 1, 2, 3, 4}, 6, K::IndirectJump},             // jmp [abs32]
        {{0xE8, 0, 0, 0, 0}, 5, K::Call32},
        {{0xE9, 0, 0, 0, 0}, 5, K::Jump32},
        {{0xEB, 0x05}, 0, K::Plain},  // kurzer Sprung: nicht verschiebbar, nicht unterstützt
        {{0xC3}, 0, K::Plain},        // ret: Funktion zu kurz
    };
    for (const Case& c : cases) {
        core::hook::Instruction in = core::hook::decode(c.bytes);
        CHECK(in.length == c.length);
        CHECK(c.length == 0 || in.kind == c.kind);
    }
}

using AddFn = int(WINAPI*)(int, int);
AddFn g_originalAdd = nullptr;

int WINAPI addDetour(int a, int b) {
    return g_originalAdd(a, b) + 100;
}

void testInlineHook() {
    auto* page = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    CHECK(page != nullptr);
    if (page == nullptr) {
        return;
    }
    std::memset(page, 0xCC, 4096);
    // int __stdcall add(int a, int b) mit Hotpatch-Prolog wie in den XP-System-DLLs
    const uint8_t add[] = {0x8B, 0xFF, 0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x08, 0x03, 0x45, 0x0C, 0x5D, 0xC2, 0x08, 0x00};
    std::memcpy(page, add, sizeof(add));
    std::memcpy(page + 64, add, sizeof(add));
    // Stub wie kernel32 unter neueren Windows: jmp [zeiger]
    *reinterpret_cast<uint8_t**>(page + 200) = page + 64;
    page[128] = 0xFF;
    page[129] = 0x25;
    uint8_t* slot = page + 200;
    std::memcpy(page + 130, &slot, 4);
    // Funktion, die mit jmp rel32 beginnt
    core::mem::hookJump(page + 160, page + 64);

    auto f = reinterpret_cast<AddFn>(page);
    CHECK(f(2, 3) == 5);
    const char* error = nullptr;
    CHECK(core::hook::install(page, reinterpret_cast<void*>(&addDetour), reinterpret_cast<void**>(&g_originalAdd), &error));
    CHECK(f(2, 3) == 105);
    CHECK(g_originalAdd != nullptr && g_originalAdd(2, 3) == 5);
    CHECK(core::hook::remove(page));
    CHECK(f(2, 3) == 5);

    auto stub = reinterpret_cast<AddFn>(page + 128);
    CHECK(core::hook::install(stub, reinterpret_cast<void*>(&addDetour), reinterpret_cast<void**>(&g_originalAdd)));
    CHECK(stub(4, 5) == 109);
    CHECK(core::hook::remove(stub));

    auto jumper = reinterpret_cast<AddFn>(page + 160);
    CHECK(core::hook::install(jumper, reinterpret_cast<void*>(&addDetour), reinterpret_cast<void**>(&g_originalAdd)));
    CHECK(jumper(1, 1) == 102);
    CHECK(core::hook::remove(jumper));
    CHECK(jumper(1, 1) == 2);

    page[300] = 0xEB;  // jmp short: muss abgelehnt werden
    page[301] = 0x00;
    void* unused = nullptr;
    CHECK(!core::hook::install(page + 300, reinterpret_cast<void*>(&addDetour), &unused, &error));
    CHECK(error != nullptr && unused == nullptr);
    CHECK(page[300] == 0xEB);  // unverändert
    VirtualFree(page, 0, MEM_RELEASE);
}

// Sind die Funktionsanfänge der XP-SP3-kernel32 für den Hook verständlich? Prüft die echte Datei aus
// .local\xpdlls (nicht im Repo; fehlt sie, wird der Teil übersprungen).
void testXpPrologues() {
    char self[MAX_PATH];
    GetModuleFileNameA(nullptr, self, MAX_PATH);
    std::string path = self;
    path.erase(path.find_last_of('\\'));
    path.erase(path.find_last_of('\\') + 1);
    path += ".local\\xpdlls\\kernel32.dll";
    if (GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        std::printf("XP-kernel32 fehlt (%s), Prolog-Prüfung übersprungen\n", path.c_str());
        return;
    }
    const DWORD kAsImageResource = 0x20;  // LOAD_LIBRARY_AS_IMAGE_RESOURCE: Abschnitte an ihren RVAs, nichts ausgeführt
    HMODULE mapped = LoadLibraryExA(path.c_str(), nullptr, kAsImageResource | LOAD_LIBRARY_AS_DATAFILE);
    CHECK(mapped != nullptr);
    if (mapped == nullptr) {
        return;
    }
    auto* base = reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(mapped) & ~static_cast<uintptr_t>(3));
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS32*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    auto* exports = reinterpret_cast<IMAGE_EXPORT_DIRECTORY*>(base + dir.VirtualAddress);
    auto* names = reinterpret_cast<DWORD*>(base + exports->AddressOfNames);
    auto* ordinals = reinterpret_cast<WORD*>(base + exports->AddressOfNameOrdinals);
    auto* functions = reinterpret_cast<DWORD*>(base + exports->AddressOfFunctions);

    for (const char* wanted : {"GetSystemTimeAsFileTime", "GetVersion", "GetVersionExA", "GetCommandLineA",
                               "GetStartupInfoA", "GetModuleHandleA", "GetTickCount"}) {
        const uint8_t* code = nullptr;
        for (DWORD i = 0; i < exports->NumberOfNames; ++i) {
            if (std::strcmp(reinterpret_cast<const char*>(base + names[i]), wanted) == 0) {
                code = base + functions[ordinals[i]];
            }
        }
        CHECK(code != nullptr);
        if (code == nullptr) {
            continue;
        }
        size_t covered = 0;
        bool ok = true;
        while (covered < 5) {
            core::hook::Instruction in = core::hook::decode(code + covered);
            if (in.length == 0) {
                ok = false;
                break;
            }
            covered += in.length;
            if (in.kind == core::hook::Kind::Jump32 || in.kind == core::hook::Kind::IndirectJump) {
                break;
            }
        }
        if (!ok) {
            std::printf("XP-kernel32 %s: Prolog nicht verstanden: %02X %02X %02X %02X %02X %02X\n", wanted, code[0],
                        code[1], code[2], code[3], code[4], code[5]);
        }
        CHECK(ok);
    }
    FreeLibrary(mapped);
}

const char* g_unpackTrigger = nullptr;

void onUnpacked(const char* trigger) {
    g_unpackTrigger = trigger;
}

void testUnpack() {
    // Im Testprozess ist .text nicht verschlüsselt: der erste Aufruf aus .text löst aus.
    CHECK(core::unpack::whenReady(onUnpacked));
    CHECK(!core::unpack::whenReady(onUnpacked));  // nur einmal pro Plugin
    // Aufrufe aus kernel32 selbst oder anderen DLLs lösen nicht aus; dieser hier kommt aus .text.
    volatile DWORD t = GetTickCount();
    (void)t;
    CHECK(core::unpack::done());
    CHECK(g_unpackTrigger != nullptr && std::strcmp(g_unpackTrigger, "GetTickCount") == 0);
    // Danach laufen die Hooks nur noch durch.
    CHECK(GetModuleHandleA(nullptr) != nullptr);
    CHECK(GetVersion() != 0);
}

}  // namespace

int main() {
    testParse();
    testFind();
    testModuleScan();
    testHooks();
    testIni();
    testDecode();
    testInlineHook();
    testXpPrologues();
    testUnpack();
    std::printf("%d Prüfungen, %d fehlgeschlagen\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
