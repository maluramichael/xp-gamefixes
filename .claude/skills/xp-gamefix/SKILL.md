---
name: xp-gamefix
description: Ablauf für einen neuen Fix in xp-gamefixes (Widescreen, Auflösung, Bugs) an einem Spiel auf usagi (Windows XP). Nutzen, sobald ein Spiel untersucht, recherchiert, reverse-engineert, als .asi-Plugin gebaut, auf usagi getestet oder ausgeliefert werden soll, oder wenn usagi gesteuert werden muss.
---

# Neuer Fix für ein XP-Spiel

Vorher lesen: `CLAUDE.md` (harte Regeln), `docs/wissen.md` (alles bisher Gelernte, Fallen). Vorlage für ein Plugin ist `games/nfsu/` mit `games/nfsu/README.md`.

## 1. Zustand auf usagi erfassen

usagi wird von beast gesteuert: `pwsh -File tools\usagi.ps1 <xpctl-befehl>` (Mac: xpctl direkt).

- `ps` und `ui`: läuft schon ein Spiel (Michael, andere Session)? Dann nicht stören.
- Exe bestimmen und festhalten: `ver "<exe>"` (Größe, Datum, md5), Kopierschutz mit `pesec "<exe>"` (stxt774/stxt371 = SafeDisc 2+, `.securom` = SecuROM).
- Version im Spiel ablesen (oft im Optionsmenü oder Titel), Auflösungsliste, was gestreckt ist. Screenshots nach `~/.claude/screenshots/xp-gamefixes/<spiel>/` (`shot --out`). Michael testet gern selbst und beschreibt, was stört.
- Exe nach beast holen (nur nach `.local/<spiel>/`, nie ins Repo): von vault per `scp`, von usagi per `get`.

## 2. Recherche, immer zuerst und mit mehreren Agenten parallel

Je eine Richtung pro Agent, alle im Hintergrund, Ergebnis mit URLs, belegt und vermutet getrennt, höchstens ~500 Wörter:

1. **Bestehende Fixes und Patches:** offizielle Patches (Changelog, ersetzt es die Exe, ändert es den Kopierschutz?), Community-Patches (Quellcode offen? Lizenz? XP?), Widescreen-Fixes (WFP, PCGamingWiki, Widescreen Gaming Forum).
2. **Interna:** Decompilations, Symbol-Dateien (Konsolen-/Prototyp-Builds), Mod-Werkzeuge und Wikis mit Adressen für genau diese Exe-Version.
3. **Engine-Quellcode**, wenn verfügbar (z. B. SAGE: C&C-Generals-Quelle lokal in `D:\development\projects\generals-netfix`), als lokaler Explore-Agent.
4. Lokal: WFP-Fix des Spiels lesen (`D:\development\projects\_extern\WidescreenFixesPack`, alter Stand `git show aef0731a:source/<Spiel>.WidescreenFix/...`), um zu verstehen, welche Werte nötig sind.

Fremden Code nur lesen, nie übernehmen. Community-Patches dürfen auf usagi, wenn ihr Quellcode offen ist (Michael 28.11.2026).

## 3. Exe untersuchen

- Importe: `dumpbin /imports` (aus VS 14.16, `...\MSVC\14.16.27023\bin\HostX64\x86\dumpbin.exe`, aus PowerShell aufrufen: Git-Bash macht aus `/imports` einen Pfad). Daraus den Loader-Namen wählen (DLL, die die Exe statisch importiert, wenige Exporte, keine KnownDLL; bisher `dinput8`, `dsound`, `d3d9` in `loader/`). Neuer Name: Ordner in `loader/` mit `proxy_exports.h`, `.def` mit den Ordinalen der XP-DLL aus `.local\xpdlls`.
- Ist `.text` verschlüsselt (WFP-Muster oder generische Muster finden nichts in der Datei: `retool.py find`)? Dann Abbild mit `tools/dumper` ziehen (Paket bauen, auf usagi neben die Exe, Spiel bis ins Menü, `gamefixes-dump` einsammeln, `ProbeUnpack=0` bei SafeDisc).

## 4. Reverse Engineering

`uv run --no-project python -I tools/analysis/retool.py <befehl>`:

| Befehl | Wozu |
|---|---|
| `sections IMAGE` | Abschnitte, Basis, Einstieg |
| `find IMAGE "MUSTER"...` | Trefferzahl und Adressen (`?`/`??` beliebig), Standard nur Code-Abschnitt |
| `dis IMAGE START [+LEN]` | Disassembly (objdump) |
| `calls IMAGE ADR` / `xrefs IMAGE ADR` | Aufrufer / alle Verweise auf eine Adresse |
| `read IMAGE ADR f32 [N]` | Konstanten lesen |
| `strings IMAGE TEXT` | ASCII/UTF-16 suchen |
| `diff IMAGE1 IMAGE2` | was sich zwischen zwei Abbildern noch ändert (nicht patchen) |
| `big DATEI.big` | Inhalt von SAGE-Archiven |

**Alles Gefundene festhalten** (Michael 28.11.2026: Ziel ist, irgendwann ein Spiel komplett reverse-engineeren zu können):
- `games/<spiel>/symbols.txt`: jede benannte Adresse, eine Zeile `Name 0xADRESSE f|l` (f = Funktion, l = Stelle/Variable). Das ist das Format von Ghidras `ImportSymbolsScript.py` (Annahme, beim ersten Import prüfen). Nur belegte Adressen, Funktionsanfänge an der `cc`-Füllung prüfen.
- `games/<spiel>/README.md`: was die Stellen tun, Muster, und auch Sackgassen (was untersucht wurde und nicht passt), damit niemand sie zweimal sucht.
- Notizen von Agenten liegen in `.local/<spiel>/notes-*.md` (nicht im Repo, weil sie Abbild-Details enthalten). Belegtes daraus in `symbols.txt` und README übernehmen.

Vorgehen: Fremde Muster nur als Suchhilfe nutzen, Stelle disassemblieren, Konstanten und Aufrufer verstehen. Dann eigene Muster schreiben und in beiden Abbildern auf genau die erwartete Trefferzahl prüfen. Lieber Regeln als pauschale Muster (Beispiel NFSU-Maus: nur `-320`, vor dem die Maus-X-Adresse gelesen wird). Größere Analysen: Ghidra headless (`C:\tools\ghidra_12.1.4_PUBLIC`) oder REA-Skill.

## 5. Plugin bauen

- `games/<spiel>/` aus `games/nfsu/` ableiten: `.vcxproj` mit neuer GUID, `main.cpp` (Log, INI, Warten aufs Entpacken), Fix-Dateien, `<spiel>.ini`, `README.md` (Exe-Fakten, jede Stelle mit Muster und Grund, Grenzen, Anregung), `LIESMICH.txt` fürs Paket.
- Warten aufs Entpacken: SafeDisc → `core::unpack::whenFound(callback, probe)` (ohne Hooks!). Ungeschützt oder ohne Hook-Prüfung → `whenReady` möglich. Stellen, die noch fehlen, bis 30 s weiter versuchen.
- Werte, die vom Seitenverhältnis abhängen, nicht fest setzen, sondern bei Wechsel der Bildgröße neu einstellen (NFSU: Thread liest die Present-Parameter); bei 4:3 Originalwerte.
- Jede Stelle loggt gefunden/nicht gefunden. INI-Kommentare ohne Umlaut-Wörter (ANSI).
- `pwsh -File tools\build-xp.ps1` (Build, Tests, XP-Importprüfung). Muss grün sein.

## 6. Auf usagi testen

```
pwsh -File tools\usagi.ps1 saves backup <spiel> --no-dialog     # falls das Spiel Profile schreibt
pwsh -File tools\usagi.ps1 put bin\dinput8.dll "<spielordner>\dinput8.dll"
pwsh -File tools\usagi.ps1 put bin\<spiel>.asi "<spielordner>\scripts\<spiel>.asi"
pwsh -File tools\usagi.ps1 put bin\<spiel>.ini "<spielordner>\scripts\<spiel>.ini"
pwsh -File tools\usagi.ps1 start "C:\Documents and Settings\All Users\Desktop\<Gruppe>\<Spiel>.lnk"
pwsh -File tools\usagi.ps1 cat "<spielordner>\scripts\<spiel>.log"
pwsh -File tools\usagi.ps1 shot --out ~\.claude\screenshots\xp-gamefixes\<karte>\<name>.png
pwsh -File tools\usagi.ps1 kill <exe>
```

Screenshots ansehen (Read), Belege: Video, Menü, Optionen, Spiel mit HUD. Gegenprobe mit abgeschaltetem Teil (INI) bei Zweifeln, was Original ist. Spiel vor jedem Neu-Hochladen beenden.

## 7. Ausliefern und festhalten

- Committen (nur eigene Dateien per Pfad), dann `.ini`/`.txt` per `git checkout --` auf CRLF bringen, `build-xp.ps1`, `tools\package.ps1 -Name <paket> -Plugins <spiel> -Readme games\<spiel>\LIESMICH.txt -ExeMd5 <md5>`.
- ZIP nach `vault:/tank/games/pc/<Spiel-Ordner>/Gamefixes/<paket>-<commit>.zip` (über `/tmp`, `root:data`, 664), alte ZIPs entfernen. usagi auf genau die Paketdateien bringen (md5 prüfen).
- Michael schaut selbst: Karte mit Tag `michael` in Work in progress, bis er "passt" sagt.
- Danach: `docs/wissen.md` ergänzen (neue Fallen, Spiel-Abschnitt), README-Tabelle, `docs/usagi-spiele.md` im homelab-Repo (Version, Plugin), Vault-Memory `homelab/retro-gaming/`.

## Kanboard

Board "XP Gamefixes" (Projekt 61), Karten mit Tag `windows` laufen auf beast (auch für usagi-Arbeit). Michael testet und sagt, was stört; neue Karten erst nach seinem OK anlegen. Pro Spiel typisch: Sichtung/Recherche → Patchstand auf usagi → eigener Fix → Test und Abnahme.
