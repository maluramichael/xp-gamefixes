#include "core/mem.h"

#include <windows.h>
#include <cstring>

namespace core::mem {

namespace {

bool writeBranch(uint8_t opcode, void* address, const void* target, void** previous) {
    if (previous != nullptr) {
        *previous = branchTarget(address);
    }
    uint8_t code[5];
    code[0] = opcode;
    // rel32 zählt ab dem Ende des 5-Byte-Befehls.
    int32_t rel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(target) -
                                       (reinterpret_cast<uintptr_t>(address) + 5));
    std::memcpy(code + 1, &rel, sizeof(rel));
    return write(address, code, sizeof(code));
}

}  // namespace

bool write(void* address, const void* data, size_t size) {
    DWORD old = 0;
    if (!VirtualProtect(address, size, PAGE_EXECUTE_READWRITE, &old)) {
        return false;
    }
    std::memcpy(address, data, size);
    DWORD ignored = 0;
    VirtualProtect(address, size, old, &ignored);
    FlushInstructionCache(GetCurrentProcess(), address, size);
    return true;
}

bool fill(void* address, uint8_t value, size_t count) {
    DWORD old = 0;
    if (!VirtualProtect(address, count, PAGE_EXECUTE_READWRITE, &old)) {
        return false;
    }
    std::memset(address, value, count);
    DWORD ignored = 0;
    VirtualProtect(address, count, old, &ignored);
    FlushInstructionCache(GetCurrentProcess(), address, count);
    return true;
}

void* branchTarget(const void* address) {
    auto* p = static_cast<const uint8_t*>(address);
    if (p[0] != 0xE8 && p[0] != 0xE9) {
        return nullptr;
    }
    int32_t rel = 0;
    std::memcpy(&rel, p + 1, sizeof(rel));
    return reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(p) + 5 + rel);
}

bool hookCall(void* address, const void* target, void** previous) {
    return writeBranch(0xE8, address, target, previous);
}

bool hookJump(void* address, const void* target, void** previous) {
    return writeBranch(0xE9, address, target, previous);
}

}  // namespace core::mem
