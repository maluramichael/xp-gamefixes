// Log-Datei neben dem Plugin (<plugin>.log), wird bei jedem Start neu angelegt.
// Jede Zeile wird sofort geschrieben, damit nach einem Absturz nichts fehlt.
#pragma once

namespace core::log {

// Öffnet <eigenes Modul>.log. Mehrfacher Aufruf ist harmlos.
bool open();

// printf-Format, Zeitstempel und Zeilenende hängt write selbst an.
void write(const char* format, ...);

void close();

}  // namespace core::log
