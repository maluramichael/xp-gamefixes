// Inline-Hook: der Anfang einer Funktion springt auf eine eigene Funktion, das Original bleibt über
// ein Trampolin aufrufbar. Gedacht für Funktionsanfänge mit üblichen Prologen (System-DLLs, Spielcode).
// Unbekannte Befehle im umzubauenden Bereich: kein Hook, Grund im Fehlertext.
#pragma once

#include <cstddef>
#include <cstdint>

namespace core::hook {

enum class Kind { Plain, Call32, Jump32, IndirectJump };

struct Instruction {
    size_t length = 0;  // 0 = nicht unterstützt
    Kind kind = Kind::Plain;
};

// Länge und Art des x86-Befehls an code (nur die Befehle, die in Prologen vorkommen).
Instruction decode(const uint8_t* code);

// Leitet target auf detour um. original bekommt das Trampolin (ruft das Original auf), und zwar bevor der
// Sprung geschrieben wird: andere Threads, die target schon aufrufen, finden den Zeiger gesetzt.
// false bei Fehler, error (optional) bekommt den Grund.
bool install(void* target, const void* detour, void** original, const char** error = nullptr);

// Stellt die Originalbytes wieder her. Das Trampolin bleibt gültig.
bool remove(void* target);

}  // namespace core::hook
