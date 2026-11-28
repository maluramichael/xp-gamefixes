# ASI-Loader für Windows XP

Eine Proxy-DLL, die das Spiel statt einer System-DLL lädt. Sie reicht jeden Export an die echte DLL aus dem Systemordner weiter und lädt danach alle `scripts\*.asi` neben sich.

Derselbe Code (`loader.cpp`) wird unter drei Namen gebaut, je mit den Exporten und Ordinalen der DLL von XP SP3:

| Datei | Exporte | Wofür |
|---|---|---|
| `dinput8.dll` | 5 | Spiele mit DirectInput 8 (NFSU) |
| `dsound.dll` | 12 | Spiele mit DirectSound, auch per Ordinal importiert |
| `d3d9.dll` | 14 | Direct3D-9-Spiele |

Welcher Name passt, zeigt die Importtabelle der Exe (`dumpbin /imports`): Die DLL muss dort stehen, darf nicht zu den KnownDLLs gehören und sollte möglichst wenige Exporte haben. Ein neuer Name ist ein neuer Ordner mit `proxy_exports.h`, `.def` (Ordinale aus `dumpbin /exports` der XP-DLL) und einer Kopie der `.vcxproj` mit neuer GUID.

## Installation

```
<Spielordner>\dinput8.dll        Loader
<Spielordner>\scripts\<spiel>.asi
<Spielordner>\scripts\<spiel>.ini
```

Entfernen: `dinput8.dll` löschen, das Spiel läuft wie vorher.

## Log

`xp-gamefixes-<name>.log` neben dem Loader, bei jedem Start neu: Exe und Sektion des Einstiegspunkts, geladene System-DLL, Zahl der weitergeleiteten Exporte, jedes Plugin mit Ladeadresse oder Fehlercode und Text (z. B. 126 = fehlende Abhängigkeit, 193 = keine gültige DLL). XP zeigt dabei keine Fehlerfenster, alles steht im Log.

## Wann die Plugins laden

Der Loader lädt die Plugins sofort, noch in seinem `DllMain`. Weil das Spiel ihn über die Importtabelle lädt, passiert das vor dem Einstiegspunkt der Exe.

Viele Ziel-Exes sind mit SafeDisc oder SecuROM verschlüsselt: Zu diesem Zeitpunkt ist ihr Code noch nicht entpackt, Muster lassen sich darin nicht finden. Der Loader versucht nicht, das Entpacken selbst zu erkennen. Jedes Plugin wartet selbst darauf, weil nur das Plugin weiß, welche Stelle es braucht. Dafür setzt es in seinem `DllMain` nur einen Haken (zum Beispiel auf eine Funktion, die das Spiel nach dem Entpacken früh aufruft) und patcht erst, wenn sein Muster im Speicher auftaucht. So früh geladen, verpasst ein Plugin keine Initialisierung des Spiels. Ein Laden aus einem eigenen Thread wäre dagegen ein Wettlauf mit dem Kopierschutz.

Folge für Plugins: Im `DllMain` nur Leichtes tun (Log, INI, Haken setzen), keine weiteren DLLs laden, nicht warten.

## Test

`loader_tests.exe` (läuft in `tools\build-xp.ps1`) baut in `%TEMP%` einen Spielordner nach, lädt alle drei Proxys, ruft über sie `DirectInput8Create`, `DirectSoundEnumerateA` (per Ordinal) und `Direct3DCreate9` auf und prüft die Logs: `_test.asi` geladen, kaputte `.asi` mit Fehler 193, `aus.asi_aus` nicht angefasst.

Unter Windows 11 fehlt der d3d9-Export `CheckFullscreen` (gibt es nur bis XP), das Log meldet ihn. Auf XP sind alle Exporte vorhanden.
