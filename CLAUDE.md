# XP Gamefixes

Eigenes Fix-Pack für Spiele auf Windows XP SP3 (usagi): ein `.asi`-Plugin pro Spiel, jeder Fix per INI schaltbar, eigener XP-tauglicher ASI-Loader. Vorbild ist ThirteenAGs WidescreenFixesPack, aber kein Fork und kein übernommener Code. Design: `docs/specs/2026-11-28-design.md` (zuerst lesen). Ablauf für jedes neue Spiel (Recherche, Reverse Engineering, Plugin, Test auf usagi, Auslieferung): Skill `xp-gamefix` (`.claude/skills/xp-gamefix/SKILL.md`). Alles bisher Gelernte und die Fallen: `docs/wissen.md`, neue Erkenntnisse dort eintragen.

## Harte Regeln

- **Nur Windows XP SP3 x86.** Toolset `v141_xp` (MSVC 14.16), C++17, statische Runtime, `/Zc:threadSafeInit-`, `/SUBSYSTEM:WINDOWS,5.01`, `_USING_V110_SDK71_`, Windows SDK 7.1A. Kein anderes Toolset, auch wenn upstream-Code C++20 will: Ersatz schreiben.
- **Jede gebaute DLL/ASI besteht die Importprüfung** gegen die echten XP-SP3-DLLs (`tools/check-xp-imports.ps1`), bevor sie irgendwohin kopiert wird. Header-Checks reichen nicht (FlsAlloc, InitializeSRWLock, InitializeCriticalSectionEx rutschen durch).
- **Eigene Patches: keine Cracks, kein NoCD, keine geänderten Exes auf der Platte, kein Umgehen von Kopierschutz.** Patches nur im Speicher zur Laufzeit. Viele Ziel-Exes sind mit SafeDisc/SecuROM verschlüsselt: erst patchen, wenn der Schutz entpackt hat. Fremde Community-Patches dürfen auf usagi, auch wenn sie die Disc-Prüfung ändern, aber nur mit offenem Quellcode, damit klar ist, was sie tun (Michael 28.11.2026).
- **Jedes Plugin loggt** in eine Datei neben sich, welche Muster gefunden wurden und welche Fixes aktiv sind. Ohne Log ist ein Fehlschlag auf usagi nicht zu unterscheiden von "Muster nicht gefunden".
- **Kein fremder Code** (Michael 28.11.2026: "selber bauen in sauber"). Nichts aus WFP, injector, Ultimate ASI Loader oder anderen Projekten kopieren, auch nicht "leicht angepasst". Kern, Hooks, INI, Loader sind eigen. WFP nur lesen, um zu verstehen, was ein Spiel braucht. Muster und Adressen selbst an der Ziel-Exe ermitteln (Ghidra/x32dbg) und in der README des Spiels erklären.
- Das Repo ist **öffentlich**: keine Zugangsdaten, Keys oder CD-Keys, keine Spieldateien oder Exes einchecken.

## Rechner

- **Gebaut wird auf beast** (pc-michael, 192.168.2.10, Repo unter `D:\development\projects\games\xp-gamefixes`). VS 2022 Community mit MSVC 14.16 und MSBuild-Toolset `v141_xp`, SDK 7.1A. `pwsh -File tools\build-xp.ps1` baut alles, lässt die Tests laufen und ruft `tools\check-xp-imports.ps1` auf. Projektdateien sind handgeschriebene `.vcxproj` mit den gemeinsamen Einstellungen aus `msvc/xp.before.props` und `msvc/xp.after.props`; ein neues Projekt kopiert `games/_test/_test.vcxproj` (neue GUID). XP-DLLs für die Prüfung: `.local\xpdlls` (nicht im Repo, Quelle siehe Kopf von `check-xp-imports.ps1`).
- **Getestet wird auf usagi** (XP, 192.168.2.20) mit xpctl: von beast `pwsh -File tools\usagi.ps1 <befehl>` (seit 28.11.2026), vom Mac `~/development/projects/xpctl/client/xpctl.py`. Karten tragen den Tag des Rechners, der sie macht (`windows` = beast, auch für usagi-Tests).
- WFP-Referenz (nur lesen): `D:\development\projects\_extern\WidescreenFixesPack` (blobless Klon). Letzter Stand der alten Widescreen-Fixes vor der FusionFix-Umstellung: Historie von `source/<Spiel>.WidescreenFix/` bis 02.11.2026.
- System-Git auf beast hat `core.autocrlf=true`, `.gitattributes` regelt die Zeilenenden.

## Auslieferung

Push ist nicht Auslieferung. Ein Spiel gilt als ausgeliefert, wenn das ZIP (Loader + Plugin + INI + `LIESMICH.txt` mit Commit, Ziel-Exe-md5, Datum) unter `vault:/tank/games/pc/<Spiel-Ordner>/Gamefixes/` liegt (`ssh root@vault` geht von beast, Eigentümer `root:data`, Ordner `2775`, Dateien `664`). Installiert und getestet wird danach auf usagi per xpctl; Michael schaut selbst und gibt frei.

## Git

Basisbranch `master`, direkt darauf arbeiten, nur eigene Dateien per Pfad committen, nie force-push. Remote: GitHub `maluramichael/xp-gamefixes` (öffentlich), auf beast per SSH (`git@github.com:maluramichael/xp-gamefixes.git`).
