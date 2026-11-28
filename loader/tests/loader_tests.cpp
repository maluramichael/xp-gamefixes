// Test für den Loader: legt in %TEMP% einen Spielordner nach, lädt die Proxys wie ein Spiel und prüft,
// dass sie an die echten System-DLLs weiterleiten (auch per Ordinal) und scripts\_test.asi laden.
// Läuft auf beast als 32-Bit-Konsolenprogramm, Exitcode 0 = alles grün.
#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <mmsystem.h>  // WAVEFORMATEX für dsound.h (WIN32_LEAN_AND_MEAN lässt es weg)
#include <initguid.h>
#include <d3d9.h>
#include <dinput.h>
#include <dsound.h>

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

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

std::string g_bin;   // Ordner mit den gebauten Dateien
std::string g_game;  // nachgestellter Spielordner

std::string readFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

bool contains(const std::string& text, const char* needle) {
    return text.find(needle) != std::string::npos;
}

HMODULE moduleOf(const void* address) {
    HMODULE module = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       static_cast<LPCSTR>(address), &module);
    return module;
}

HMODULE systemModule(const char* name) {
    char system[MAX_PATH];
    GetSystemDirectoryA(system, MAX_PATH);
    return GetModuleHandleA((std::string(system) + "\\" + name).c_str());
}

void setUp() {
    char self[MAX_PATH];
    GetModuleFileNameA(nullptr, self, MAX_PATH);
    g_bin = self;
    g_bin.erase(g_bin.find_last_of('\\') + 1);

    char temp[MAX_PATH];
    GetTempPathA(MAX_PATH, temp);
    g_game = std::string(temp) + "xp-gamefixes-loader-test\\";
    // Reste eines früheren Laufs entfernen (dann nicht mehr geladen).
    for (const char* f : {"scripts\\_test.asi", "scripts\\_test.ini", "scripts\\_test.log", "scripts\\kaputt.asi",
                          "scripts\\aus.asi_aus", "dinput8.dll", "dsound.dll", "d3d9.dll", "xp-gamefixes-dinput8.log",
                          "xp-gamefixes-dsound.log", "xp-gamefixes-d3d9.log"}) {
        DeleteFileA((g_game + f).c_str());
    }
    CreateDirectoryA(g_game.c_str(), nullptr);
    CreateDirectoryA((g_game + "scripts").c_str(), nullptr);

    for (const char* f : {"dinput8.dll", "dsound.dll", "d3d9.dll"}) {
        CHECK(CopyFileA((g_bin + f).c_str(), (g_game + f).c_str(), FALSE) != 0);
    }
    CHECK(CopyFileA((g_bin + "_test.asi").c_str(), (g_game + "scripts\\_test.asi").c_str(), FALSE) != 0);
    // Md5=0: kein Hintergrund-Thread im Plugin, der Test entlädt es am Ende wieder.
    std::ofstream((g_game + "scripts\\_test.ini").c_str()) << "[Test]\nEnabled=1\nMd5=0\n";
    // Kein gültiges Modul: muss mit Fehlercode im Log landen, ohne den Prozess zu stören.
    std::ofstream((g_game + "scripts\\kaputt.asi").c_str()) << "kein PE";
    // Abgeschaltetes Plugin: darf nicht geladen werden (passt über den 8.3-Namen auf *.asi).
    CHECK(CopyFileA((g_bin + "_test.asi").c_str(), (g_game + "scripts\\aus.asi_aus").c_str(), FALSE) != 0);
}

void testDinput8() {
    HMODULE proxy = LoadLibraryA((g_game + "dinput8.dll").c_str());
    CHECK(proxy != nullptr);
    if (proxy == nullptr) {
        return;
    }
    HMODULE real = systemModule("dinput8.dll");
    CHECK(real != nullptr && real != proxy);
    CHECK(GetModuleHandleA("_test.asi") != nullptr);

    FARPROC byName = GetProcAddress(proxy, "DirectInput8Create");
    CHECK(byName != nullptr);
    CHECK(byName == GetProcAddress(proxy, MAKEINTRESOURCEA(1)));
    CHECK(moduleOf(byName) == proxy);

    using Create = HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
    IDirectInput8A* input = nullptr;
    HRESULT hr = reinterpret_cast<Create>(byName)(GetModuleHandleA(nullptr), DIRECTINPUT_VERSION, IID_IDirectInput8A,
                                                  reinterpret_cast<void**>(&input), nullptr);
    CHECK(hr == DI_OK && input != nullptr);
    if (input != nullptr) {
        input->Release();
    }

    std::string log = readFile(g_game + "xp-gamefixes-dinput8.log");
    CHECK(contains(log, "Loader als dinput8.dll"));
    CHECK(contains(log, "5 Exporte weitergeleitet, 0 fehlen"));
    CHECK(contains(log, "Plugin geladen: scripts\\_test.asi"));
    CHECK(contains(log, "Plugin NICHT geladen: scripts\\kaputt.asi, Fehler 193"));
    CHECK(!contains(log, "asi_aus"));
    CHECK(contains(log, "1 von 2 Plugins geladen"));

    std::string pluginLog = readFile(g_game + "scripts\\_test.log");
    CHECK(contains(pluginLog, "Exe: "));
    CHECK(contains(pluginLog, "loader_tests.exe"));
    CHECK(contains(pluginLog, "INI gefunden"));

    FreeLibrary(proxy);
    // Die echte dinput8 hält sich nach DirectInput8Create selbst geladen, darum hier nur den Proxy prüfen.
    CHECK(GetModuleHandleA((g_game + "dinput8.dll").c_str()) == nullptr);
    CHECK(contains(readFile(g_game + "xp-gamefixes-dinput8.log"), "Loader entladen"));
}

BOOL CALLBACK countDevice(LPGUID, LPCSTR, LPCSTR, LPVOID context) {
    ++*static_cast<int*>(context);
    return TRUE;
}

void testDsound() {
    HMODULE proxy = LoadLibraryA((g_game + "dsound.dll").c_str());
    CHECK(proxy != nullptr);
    if (proxy == nullptr) {
        return;
    }
    CHECK(systemModule("dsound.dll") != nullptr);
    // NFSU importiert DirectSoundCreate per Ordinal 1.
    CHECK(GetProcAddress(proxy, MAKEINTRESOURCEA(1)) == GetProcAddress(proxy, "DirectSoundCreate"));
    CHECK(GetProcAddress(proxy, MAKEINTRESOURCEA(11)) == GetProcAddress(proxy, "DirectSoundCreate8"));

    using Enumerate = HRESULT(WINAPI*)(LPDSENUMCALLBACKA, LPVOID);
    auto enumerate = reinterpret_cast<Enumerate>(GetProcAddress(proxy, MAKEINTRESOURCEA(2)));
    CHECK(enumerate != nullptr);
    int devices = 0;
    if (enumerate != nullptr) {
        CHECK(enumerate(countDevice, &devices) == DS_OK);
    }
    std::printf("dsound: %d Geräte über den Proxy aufgezählt\n", devices);

    std::string log = readFile(g_game + "xp-gamefixes-dsound.log");
    CHECK(contains(log, "12 Exporte weitergeleitet, 0 fehlen"));
    CHECK(contains(log, "Plugin geladen: scripts\\_test.asi"));
    FreeLibrary(proxy);
}

void testD3d9() {
    HMODULE proxy = LoadLibraryA((g_game + "d3d9.dll").c_str());
    CHECK(proxy != nullptr);
    if (proxy == nullptr) {
        return;
    }
    CHECK(GetProcAddress(proxy, MAKEINTRESOURCEA(14)) == GetProcAddress(proxy, "Direct3DCreate9"));
    using Create = IDirect3D9*(WINAPI*)(UINT);
    auto create = reinterpret_cast<Create>(GetProcAddress(proxy, "Direct3DCreate9"));
    IDirect3D9* d3d = create ? create(D3D_SDK_VERSION) : nullptr;
    CHECK(d3d != nullptr);
    if (d3d != nullptr) {
        CHECK(d3d->GetAdapterCount() >= 1);
        d3d->Release();
    }
    std::string log = readFile(g_game + "xp-gamefixes-d3d9.log");
    CHECK(contains(log, "Loader als d3d9.dll"));
    CHECK(contains(log, "Plugin geladen: scripts\\_test.asi"));
    std::printf("d3d9-Log: %s\n", contains(log, "0 fehlen") ? "alle Exporte vorhanden" : "Exporte fehlen (siehe Log)");
    FreeLibrary(proxy);
}

}  // namespace

int main() {
    setUp();
    testDinput8();
    testDsound();
    testD3d9();
    // Plugin wurde dreimal geladen (je Proxy einmal), jetzt ganz entladen und aufräumen.
    while (HMODULE plugin = GetModuleHandleA("_test.asi")) {
        FreeLibrary(plugin);
    }
    std::printf("%d Prüfungen, %d fehlgeschlagen (Testordner %s)\n", g_checks, g_failed, g_game.c_str());
    return g_failed == 0 ? 0 : 1;
}
