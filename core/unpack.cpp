#include "core/unpack.h"

#include "core/hook.h"
#include "core/log.h"
#include "core/module.h"
#include "core/pattern.h"

#include <windows.h>
#include <intrin.h>
#include <cstring>

#pragma intrinsic(_ReturnAddress)

namespace core::unpack {

namespace {

Callback g_callback = nullptr;
Pattern* g_probe = nullptr;
uintptr_t g_codeBegin = 0;
uintptr_t g_codeEnd = 0;
DWORD g_startTick = 0;
volatile LONG g_done = 0;
DWORD g_pollMs = 20;

bool codeReadable() {
    uintptr_t cursor = g_codeBegin;
    while (cursor < g_codeEnd) {
        MEMORY_BASIC_INFORMATION info;
        if (VirtualQuery(reinterpret_cast<void*>(cursor), &info, sizeof(info)) == 0 || info.State != MEM_COMMIT ||
            (info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) || (info.Protect & 0xFF) == PAGE_EXECUTE) {
            return false;
        }
        cursor = reinterpret_cast<uintptr_t>(info.BaseAddress) + info.RegionSize;
    }
    return true;
}

// Prüfsumme der ersten Codeseite beim Laden. Solange sie gleich bleibt, ist nichts entschlüsselt und die
// teure Suche über den ganzen Abschnitt wird gespart (wichtig auf alten Einkern-Rechnern).
uint32_t g_firstPageSum = 0;
bool g_firstPageChanged = false;

uint32_t firstPageSum() {
    const uint8_t* p = reinterpret_cast<const uint8_t*>(g_codeBegin);
    size_t n = g_codeEnd - g_codeBegin < 4096 ? g_codeEnd - g_codeBegin : 4096;
    uint32_t sum = 2166136261u;
    for (size_t i = 0; i < n; ++i) {
        sum = (sum ^ p[i]) * 16777619u;
    }
    return sum;
}

bool probeFound() {
    if (g_probe == nullptr) {
        return true;
    }
    if (!codeReadable()) {
        return false;
    }
    if (!g_firstPageChanged) {
        if (firstPageSum() == g_firstPageSum) {
            // Trotzdem jede 100. Runde voll suchen: unverschlüsselte Exe (Probe steht schon da) oder ein
            // Schutz, der die erste Seite nicht anfasst.
            static unsigned rounds = 0;
            if (rounds++ % 100 != 0) {
                return false;
            }
        } else {
            g_firstPageChanged = true;
        }
    }
    return g_probe->find(reinterpret_cast<const uint8_t*>(g_codeBegin), g_codeEnd - g_codeBegin) != nullptr;
}

void fire(const char* trigger, const void* from) {
    if (InterlockedCompareExchange(&g_done, 1, 0) != 0) {
        return;
    }
    log::write("Entpackt erkannt: %s, aufgerufen von %08X, %u ms nach dem Laden", trigger,
               static_cast<unsigned>(reinterpret_cast<uintptr_t>(from)), GetTickCount() - g_startTick);
    g_callback(trigger);
}

void check(const void* returnAddress, const char* api) {
    if (g_done) {
        return;
    }
    auto ra = reinterpret_cast<uintptr_t>(returnAddress);
    if (ra < g_codeBegin || ra >= g_codeEnd) {
        return;  // Aufruf aus dem Kopierschutz-Stub, einer DLL oder dem Plugin selbst
    }
    if (!probeFound()) {
        return;
    }
    fire(api, returnAddress);
}

// Je Funktion: Zeiger aufs Trampolin und eine Umleitung, die prüft und dann das Original ruft.
#define UNPACK_DETOURS(X)                                                   \
    X(VOID, GetSystemTimeAsFileTime, (LPFILETIME a), (a))                   \
    X(DWORD, GetVersion, (), ())                                            \
    X(BOOL, GetVersionExA, (LPOSVERSIONINFOA a), (a))                       \
    X(LPSTR, GetCommandLineA, (), ())                                       \
    X(VOID, GetStartupInfoA, (LPSTARTUPINFOA a), (a))                       \
    X(HMODULE, GetModuleHandleA, (LPCSTR a), (a))                           \
    X(DWORD, GetTickCount, (), ())

#define UNPACK_DEFINE(ret, name, params, args)            \
    using name##Fn = ret(WINAPI*) params;                 \
    name##Fn o_##name = nullptr;                          \
    ret WINAPI d_##name params {                          \
        check(_ReturnAddress(), #name);                   \
        return o_##name args;                             \
    }
UNPACK_DETOURS(UNPACK_DEFINE)
#undef UNPACK_DEFINE

DWORD WINAPI probeThread(LPVOID) {
    while (!g_done) {
        if (probeFound()) {
            fire("Thread", nullptr);
            break;
        }
        Sleep(g_pollMs);
    }
    return 0;
}

}  // namespace

bool done() {
    return g_done != 0;
}

// Gemeinsamer Teil: Callback merken, Code-Abschnitt der Exe bestimmen, Probe-Muster anlegen.
static bool prepare(Callback callback, const char* probe) {
    if (callback == nullptr || g_callback != nullptr) {
        return false;
    }
    g_callback = callback;
    g_startTick = GetTickCount();

    // Erster Code-Abschnitt der Exe: dort liegt der Spielcode, der Kopierschutz hat eigene Abschnitte.
    core::Image image = core::imageOf(GetModuleHandleA(nullptr));
    if (image.valid()) {
        auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(image.base);
        auto* nt = reinterpret_cast<IMAGE_NT_HEADERS32*>(image.base + dos->e_lfanew);
        IMAGE_SECTION_HEADER* s = IMAGE_FIRST_SECTION(nt);
        for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
            if (s[i].Characteristics & IMAGE_SCN_CNT_CODE) {
                g_codeBegin = reinterpret_cast<uintptr_t>(image.base) + s[i].VirtualAddress;
                g_codeEnd = g_codeBegin + (s[i].Misc.VirtualSize ? s[i].Misc.VirtualSize : s[i].SizeOfRawData);
                char name[9] = {};
                std::memcpy(name, s[i].Name, 8);
                log::write("Warte auf Entpacken: Code-Abschnitt %s %08X-%08X", name, static_cast<unsigned>(g_codeBegin),
                           static_cast<unsigned>(g_codeEnd));
                break;
            }
        }
    }
    if (g_codeBegin == 0) {
        log::write("Warte auf Entpacken: kein Code-Abschnitt in der Exe gefunden");
        return false;
    }
    if (probe != nullptr) {
        g_probe = new Pattern(probe);
        if (!g_probe->valid()) {
            log::write("Warte auf Entpacken: Probe-Muster ungültig (\"%s\")", probe);
            return false;
        }
        log::write("Probe-Muster: %s", probe);
        if (codeReadable()) {
            g_firstPageSum = firstPageSum();
        }
    }
    return true;
}

bool whenFound(Callback callback, const char* probe) {
    if (probe == nullptr || !prepare(callback, probe)) {
        return false;
    }
    g_pollMs = 1;
    HANDLE thread = CreateThread(nullptr, 0, probeThread, nullptr, CREATE_SUSPENDED, nullptr);
    if (thread == nullptr) {
        log::write("Warte auf Entpacken: Thread nicht gestartet");
        return false;
    }
    // Etwas höher als das Spiel, damit der Patch möglichst kurz nach dem Entpacken sitzt.
    SetThreadPriority(thread, THREAD_PRIORITY_ABOVE_NORMAL);
    ResumeThread(thread);
    CloseHandle(thread);
    log::write("Warte auf Entpacken ohne Hooks (Thread, alle %u ms)", static_cast<unsigned>(g_pollMs));
    return true;
}

bool whenReady(Callback callback, const char* probe) {
    if (!prepare(callback, probe)) {
        return false;
    }

    HMODULE kernel32 = GetModuleHandleA("kernel32.dll");
    unsigned hooked = 0;
#define UNPACK_INSTALL(ret, name, params, args)                                                       \
    {                                                                                                 \
        const char* error = nullptr;                                                                  \
        void* target = reinterpret_cast<void*>(GetProcAddress(kernel32, #name));                      \
        void** original = reinterpret_cast<void**>(&o_##name);                                        \
        if (hook::install(target, reinterpret_cast<void*>(&d_##name), original, &error)) {             \
            ++hooked;                                                                                 \
        } else {                                                                                      \
            log::write("Hook %s nicht gesetzt: %s", #name, error ? error : "?");                      \
        }                                                                                             \
    }
    UNPACK_DETOURS(UNPACK_INSTALL)
#undef UNPACK_INSTALL
    log::write("%u Kernel32-Hooks gesetzt", hooked);

    if (g_probe != nullptr) {
        HANDLE thread = CreateThread(nullptr, 0, probeThread, nullptr, 0, nullptr);
        if (thread != nullptr) {
            CloseHandle(thread);
        }
    }
    return hooked > 0 || g_probe != nullptr;
}

}  // namespace core::unpack
