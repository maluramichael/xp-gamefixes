// Test für den Kern: Muster-Suche (Schwerpunkt), dazu Hooks und INI-Leser.
// Läuft auf beast als 32-Bit-Konsolenprogramm, Exitcode 0 = alles grün.
#include "core/ini.h"
#include "core/mem.h"
#include "core/pattern.h"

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

}  // namespace

int main() {
    testParse();
    testFind();
    testModuleScan();
    testHooks();
    testIni();
    std::printf("%d Prüfungen, %d fehlgeschlagen\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
