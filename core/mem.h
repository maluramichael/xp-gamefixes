// Speicher im laufenden Prozess ändern: Bytes schreiben, NOPs, Call/Jump umbiegen.
// Alles nur im Speicher, die Datei auf der Platte bleibt unverändert.
#pragma once

#include <cstddef>
#include <cstdint>

namespace core::mem {

// Schreibt size Bytes nach address (Schutz kurz auf RWX, danach zurück, Befehlscache leeren).
bool write(void* address, const void* data, size_t size);

template <class T>
bool put(uintptr_t address, const T& value) {
    return write(reinterpret_cast<void*>(address), &value, sizeof(T));
}

template <class T>
T get(uintptr_t address) {
    return *reinterpret_cast<const T*>(address);
}

bool fill(void* address, uint8_t value, size_t count);

inline bool nop(void* address, size_t count) {
    return fill(address, 0x90, count);
}

// Ziel eines E8 (call rel32) oder E9 (jmp rel32) an address, nullptr bei anderem Opcode.
void* branchTarget(const void* address);

// Schreibt "call target" (5 Bytes) bzw. "jmp target" nach address.
// previous (optional) bekommt das alte Ziel, falls dort schon ein E8/E9 stand, sonst nullptr.
bool hookCall(void* address, const void* target, void** previous = nullptr);
bool hookJump(void* address, const void* target, void** previous = nullptr);

}  // namespace core::mem
