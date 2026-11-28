// Warten, bis ein Kopierschutz (SafeDisc, SecuROM) den Code der Exe entschlüsselt hat.
//
// Prinzip: Einige Kernel32-Funktionen, die der Startcode eines Spiels früh aufruft (GetVersion,
// GetCommandLineA, GetSystemTimeAsFileTime, ...), bekommen einen Inline-Hook. Kommt ein Aufruf aus dem
// ersten Code-Abschnitt der Exe, läuft dort entschlüsselter Code: Der Callback wird genau einmal
// aufgerufen, noch bevor das Spiel sich initialisiert. Mit probe muss zusätzlich dieses Muster im
// Code-Abschnitt stehen; dann sucht außerdem ein Thread alle 20 ms danach, falls die Hooks nicht greifen.
// Aufruf aus DllMain des Plugins. Alles landet im Log.
#pragma once

namespace core::unpack {

using Callback = void (*)(const char* trigger);

// trigger im Callback: Name der Funktion, deren Aufruf ausgelöst hat, oder "Thread".
bool whenReady(Callback callback, const char* probe = nullptr);

// Ohne jeden Hook: ein Thread sucht jede Millisekunde nach probe im Code-Abschnitt und ruft den
// Callback (im eigenen Thread), sobald es auftaucht. Für Kopierschutz, der Hooks in System-DLLs
// bemerkt (NFSU/SafeDisc 2 beendet sich dann). Pro Plugin nur whenReady oder whenFound.
bool whenFound(Callback callback, const char* probe);

// Für Tests: ist der Callback schon gelaufen?
bool done();

}  // namespace core::unpack
