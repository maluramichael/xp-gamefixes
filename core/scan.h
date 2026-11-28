// Muster in einem Modul suchen und das Ergebnis ins Log schreiben.
// Jede Fix-Stelle eines Spiels geht hier durch, damit das Log zeigt, was gefunden wurde.
#pragma once

#include <windows.h>
#include <cstddef>
#include <cstdint>

namespace core {

// Sucht pattern in module (nullptr = Exe) und loggt Name, Trefferzahl und Adresse.
// Gibt den Treffer Nummer index zurück (0 = erster), nullptr wenn es ihn nicht gibt.
// expected > 0: weicht die Trefferzahl ab, wird nullptr geliefert (Exe passt nicht).
uint8_t* scan(const char* name, const char* pattern, HMODULE module = nullptr, size_t index = 0,
              size_t expected = 0);

}  // namespace core
