#include "core/hook.h"

#include "core/mem.h"

#include <windows.h>
#include <cstring>

namespace core::hook {

namespace {

// Länge eines ModRM-Operanden (ModRM-Byte, ggf. SIB und Displacement), p zeigt auf das ModRM-Byte.
size_t modrmLength(const uint8_t* p) {
    uint8_t mod = p[0] >> 6;
    uint8_t rm = p[0] & 7;
    size_t length = 1;
    if (mod == 3) {
        return length;
    }
    if (rm == 4) {
        length += 1;  // SIB
        if (mod == 0 && (p[1] & 7) == 5) {
            length += 4;
        }
    } else if (mod == 0 && rm == 5) {
        length += 4;  // absolute Adresse, auf x86-32 verschiebbar
    }
    if (mod == 1) {
        length += 1;
    } else if (mod == 2) {
        length += 4;
    }
    return length;
}

struct Record {
    uint8_t* target;
    uint8_t original[16];
    size_t length;
};

Record g_records[32];
size_t g_recordCount = 0;

uint8_t* g_pool = nullptr;
size_t g_poolUsed = 0;
const size_t kPoolSize = 4096;
const size_t kTrampolineSize = 32;

uint8_t* allocateTrampoline() {
    if (g_pool == nullptr || g_poolUsed + kTrampolineSize > kPoolSize) {
        g_pool = static_cast<uint8_t*>(
            VirtualAlloc(nullptr, kPoolSize, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        g_poolUsed = 0;
        if (g_pool == nullptr) {
            return nullptr;
        }
    }
    uint8_t* p = g_pool + g_poolUsed;
    g_poolUsed += kTrampolineSize;
    std::memset(p, 0xCC, kTrampolineSize);
    return p;
}

void writeRel32(uint8_t* at, uint8_t opcode, const void* destination) {
    at[0] = opcode;
    int32_t rel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(destination) - (reinterpret_cast<uintptr_t>(at) + 5));
    std::memcpy(at + 1, &rel, 4);
}

}  // namespace

Instruction decode(const uint8_t* p) {
    Instruction in;
    uint8_t op = p[0];
    switch (op) {
        case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: case 0x56: case 0x57:  // push r32
        case 0x58: case 0x59: case 0x5A: case 0x5B: case 0x5C: case 0x5D: case 0x5E: case 0x5F:  // pop r32
        case 0x90:                                                                                // nop
            in.length = 1;
            break;
        case 0x6A:  // push imm8
            in.length = 2;
            break;
        case 0x68:  // push imm32
        case 0xA1:  // mov eax, [abs32]
        case 0xA3:  // mov [abs32], eax
        case 0xB8: case 0xB9: case 0xBA: case 0xBB: case 0xBC: case 0xBD: case 0xBE: case 0xBF:  // mov r32, imm32
            in.length = 5;
            break;
        case 0x01: case 0x03: case 0x09: case 0x0B: case 0x21: case 0x23: case 0x29: case 0x2B:
        case 0x31: case 0x33: case 0x39: case 0x3B: case 0x85: case 0x89: case 0x8B: case 0x8D:
            in.length = 1 + modrmLength(p + 1);
            break;
        case 0x83:  // Gruppe 1, imm8
            in.length = 1 + modrmLength(p + 1) + 1;
            break;
        case 0x81:  // Gruppe 1, imm32
            in.length = 1 + modrmLength(p + 1) + 4;
            break;
        case 0xC7:  // mov r/m32, imm32
            if (((p[1] >> 3) & 7) == 0) {
                in.length = 1 + modrmLength(p + 1) + 4;
            }
            break;
        case 0xE8:
            in.length = 5;
            in.kind = Kind::Call32;
            break;
        case 0xE9:
            in.length = 5;
            in.kind = Kind::Jump32;
            break;
        case 0xFF: {
            uint8_t reg = (p[1] >> 3) & 7;
            if (reg == 0 || reg == 1 || reg == 2 || reg == 6) {  // inc, dec, call, push
                in.length = 1 + modrmLength(p + 1);
            } else if (reg == 4) {  // jmp r/m32, z. B. FF 25 in den Kernel32-Stubs neuer Windows-Versionen
                in.length = 1 + modrmLength(p + 1);
                in.kind = Kind::IndirectJump;
            }
            break;
        }
        case 0x64:  // fs:
            if (p[1] == 0xA1) {
                in.length = 6;
            } else if (p[1] == 0x8B) {
                in.length = 2 + modrmLength(p + 2);
            }
            break;
        default:
            break;
    }
    return in;
}

bool install(void* target, const void* detour, void** original, const char** error) {
    const char* dummy = nullptr;
    const char*& why = error ? *error : dummy;
    why = nullptr;
    if (target == nullptr || detour == nullptr || original == nullptr) {
        why = "Ziel oder Umleitung fehlt";
        return false;
    }
    if (g_recordCount >= sizeof(g_records) / sizeof(g_records[0])) {
        why = "zu viele Hooks";
        return false;
    }
    auto* code = static_cast<uint8_t*>(target);
    uint8_t* trampoline = allocateTrampoline();
    if (trampoline == nullptr) {
        why = "kein Speicher für das Trampolin";
        return false;
    }

    // Ganze Befehle kopieren, bis mindestens 5 Bytes (Platz für den Sprung) frei sind.
    size_t copied = 0;
    uint8_t* out = trampoline;
    bool ended = false;  // Sprung kopiert: dahinter gehört nichts mehr zur Funktion
    while (copied < 5) {
        Instruction in = decode(code + copied);
        if (in.length == 0) {
            why = "unbekannter Befehl am Funktionsanfang";
            return false;
        }
        if (in.kind == Kind::Call32 || in.kind == Kind::Jump32) {
            const void* destination = mem::branchTarget(code + copied);
            writeRel32(out, code[copied], destination);
        } else {
            std::memcpy(out, code + copied, in.length);
        }
        out += in.length;
        copied += in.length;
        if (in.kind == Kind::Jump32 || in.kind == Kind::IndirectJump) {
            ended = true;
            break;
        }
    }
    if (copied > sizeof(g_records[0].original) || out + 5 > trampoline + kTrampolineSize) {
        why = "Prolog zu lang";
        return false;
    }
    if (!ended) {
        writeRel32(out, 0xE9, code + copied);
    }

    Record& r = g_records[g_recordCount];
    r.target = code;
    r.length = copied;
    std::memcpy(r.original, code, copied);

    uint8_t patch[16];
    std::memset(patch, 0x90, sizeof(patch));  // Reste des letzten kopierten Befehls werden NOPs
    patch[0] = 0xE9;
    int32_t rel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(detour) - (reinterpret_cast<uintptr_t>(code) + 5));
    std::memcpy(patch + 1, &rel, 4);
    FlushInstructionCache(GetCurrentProcess(), trampoline, kTrampolineSize);
    *original = trampoline;
    if (!mem::write(code, patch, copied)) {
        why = "Speicher nicht beschreibbar";
        *original = nullptr;
        return false;
    }
    ++g_recordCount;
    return true;
}

bool remove(void* target) {
    for (size_t i = 0; i < g_recordCount; ++i) {
        Record& r = g_records[i];
        if (r.target == target && r.length != 0) {
            bool ok = mem::write(r.target, r.original, r.length);
            r.length = 0;
            return ok;
        }
    }
    return false;
}

}  // namespace core::hook
