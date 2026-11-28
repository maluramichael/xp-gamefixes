// Log-Datei neben dem Plugin (<plugin>.log), wird bei jedem Start neu angelegt.
// Jede Zeile wird sofort geschrieben, damit nach einem Absturz nichts fehlt.
#pragma once

#include <string>

namespace core::log {

// Öffnet <eigenes Modul>.log, mit fileName stattdessen diese Datei im Ordner des Moduls.
// Mehrfacher Aufruf ist harmlos (die erste Datei bleibt).
bool open(const char* fileName = nullptr);

// printf-Format, Zeitstempel und Zeilenende hängt write selbst an.
void write(const char* format, ...);

void close();

// Das Log ist UTF-8. Texte vom System im ANSI-Zeichensatz (Pfade aus GetModuleFileNameA usw.)
// vor dem Schreiben hiermit umwandeln, sonst stehen Umlaute falsch im Log.
std::string ansi(const std::string& text);

// Fehlertext des Systems zu einem Fehlercode, UTF-8, ohne Zeilenende.
std::string errorText(unsigned long error);

}  // namespace core::log
