# Was wir gelernt haben

Belegte Erkenntnisse aus der Arbeit an diesem Repo. Neues hier eintragen, sobald es belegt ist (mit Datum und wie belegt). Vermutungen nur mit "nicht belegt" kennzeichnen.

## usagi (XP-Testrechner) steuern

- Von beast aus geht alles über xpctl: `pwsh -File tools\usagi.ps1 <befehl>` (Hülle, setzt `XPCTL_HOST=192.168.2.20`). Auf dem Mac `~/development/projects/xpctl/client/xpctl.py`.
- Wichtige Befehle: `ps`, `ui` (Fenster als Text, billig), `shot --out <png>` (Standard halbe Größe; `--full --region l,t,r,b` für Ausschnitte), `put <lokal> <remote>`, `get`, `copy --verify` (von Freigaben), `cat`, `ls`, `hash`, `ver`, `kill <exe>`, `rm --force [-r]`, `ini -s <Abschnitt> --value <w> <Schlüssel> <datei>` (legt `.xpctl-bak` an, danach löschen), `key`, `click`, `lnk show`, `saves backup <spiel> --no-dialog`.
- Spiele immer über ihren Desktop-Starter starten (Verknüpfung unter `C:\Documents and Settings\All Users\Desktop\<Gruppe>\`), der hängt das Image ein: `tools\usagi.ps1 start "<pfad>.lnk"`. Das Image darf danach eingehängt bleiben (Michael 28.11.2026).
- Tasten per `key` erreichen DirectInput-Spiele nur teilweise: in NFSU kamen Enter und Pfeile an, Escape und Backspace nicht. Nach ein paar Menüs kommt auch Enter erst wieder an, wenn ein `click` ins Spielfenster vorausgeht (30.11.2026). Mausklicks setzen nur den Windows-Cursor, Spiele mit relativer Maus reagieren darauf nicht. Für Menüs, die so nicht erreichbar sind: Michael bitten.
- Vor Tests: `ps` prüfen (Michael oder andere Sessions spielen evtl.), Spielstände sichern (`saves backup`), betroffene Dateien im Spielordner sichern. Laufende fremde Spiele nicht beenden.
- Geladene DLLs lassen sich nicht überschreiben: Spiel vorher beenden.
- Die gelbe FPS-Zahl mit Frametime-Balken oben links ist der Zähler von xpserver, nicht Fraps (Michael 30.11.2026). F12 schaltet die Ecke weiter bis aus, F10 speichert das Bild ohne Zähler als JPEG nach `C:\xpctl-net\fps\shots` (`<exe>_<datum>.jpg`, Ordner steht in `HKCU\Software\xpctl\xpserver`, Wert `shot_dir`). Bilder fürs Repo oder malura.de so machen. F10 und F12 per `key` kommen nicht an: Michael drücken lassen.
- `shot` liefert in NFSU im laufenden Rennen oft nur Schwarz, in Menüs und Pause klappt es. Belege aus dem Rennen dann über F10.
- beast kommt per SMB nicht auf `\\192.168.2.5\public` (Permission denied). Dateien per `scp root@vault:...`. Pfade mit Leerzeichen: erst per `ssh root@vault` nach `/tmp` kopieren, dann `scp`. usagi kommt auf die Freigaben; Unterordner, die usagi über Samba anlegt, bekommen 2775 und sind danach für weitere Dateien von usagi nicht beschreibbar: vorher per `ssh root@vault chmod 2777`.

## Kopierschutz

- **SafeDisc 2** (Sektionen `stxt774`/`stxt371`, Einstieg im letzten Abschnitt): `.text` ist bis zum Start verschlüsselt, Muster findet man nur im Speicher. Entpackt ist nach rund 1 s, manche Stellen erst nach 3 bis 5 s (Etappen).
- SafeDisc 2 beendet das Spiel **lautlos** (kein Fenster, kein Dr.-Watson-Eintrag, kein `DLL_PROCESS_DETACH`), sobald Funktionen in `kernel32.dll` per Inline-Hook umgeleitet sind. Patches in `.text` der Exe (Konstanten, `E9` in einen Stub, Call umbiegen) duldet es.
- Darum warten Plugins für SafeDisc-Spiele mit `core::unpack::whenFound` (Thread sucht jede Millisekunde ein Probe-Muster, keine Hooks) und versuchen fehlende Stellen bis 30 s weiter.
- Zwischen zwei Abbildern ändern sich nur wenige Bytes (SafeDisc-Stellen, die erst zur Laufzeit repariert werden, z. B. `0F 01 C9`, `0F 0B`). Solche Stellen nicht patchen; `retool.py diff` zeigt sie.
- Michael (28.11.2026): Community-Patches, die auch die Disc-Prüfung ändern, sind ok, wenn ihr Quellcode offen ist. Eigene Patches bleiben im Speicher, die Exe auf der Platte bleibt unverändert.

## Reverse Engineering

- Abbild ziehen: `tools/dumper` (Paket per `tools\package.ps1 -Plugins dumper`), auf usagi mit dem Loader starten, `gamefixes-dump\1` und `\2` einsammeln. `sections.txt` belegt per Code-Hash, dass entschlüsselt ist.
- Analyse auf beast: `uv run --no-project python -I tools/analysis/retool.py` mit `find`, `calls`, `xrefs`, `strings`, `dis`, `read`, `diff`, `sections`, `big`. `dis` nutzt `objdump` aus WinLibs (liegt im PATH).
- Ghidra headless liegt unter `C:\tools\ghidra_12.1.4_PUBLIC` (für größere Analysen), REA-Skill ebenfalls verfügbar.
- Vorgehen, das bei NFSU funktioniert hat: WFP-Muster (oder andere Quellen) nur als Suchhilfe im Abbild suchen, Stelle disassemblieren, Konstanten lesen, verstehen, dann eigene, längere Muster schreiben und in beiden Abbildern auf Eindeutigkeit prüfen. Regeln statt pauschaler Muster (Beispiel: nur die −320, vor denen die Maus-X-Adresse gelesen wird).
- Jede gefundene Adresse kommt mit Namen nach `games/<spiel>/symbols.txt` (Format `Name 0xADRESSE f|l`, für Ghidras ImportSymbolsScript gedacht), Sackgassen in die README des Spiels. Michael will das Wissen sammeln, um später vielleicht ein Spiel komplett zu reverse-engineeren (28.11.2026).
- Größere Suchen parallel mit mehreren Agenten, je ein Ansatz pro Agent (z. B. von der Skript-Seite und von der Eingabe-Seite her), alle nur lesend auf den Abbildern, usagi steuert nur die Hauptsitzung.
- Texte in Menüs stehen oft nicht in der Exe, sondern in Datenpaketen; tauschen lassen sie sich beim Zeichnen (Aufruf der Schriftfunktion über eine Hülle).
- Windows 10/11 trägt beim Laden die echte Basis ins `ImageBase`-Feld des Speicherkopfs ein; XP nicht. Abbilder von beast-Tests weichen dort von der Datei ab.

## Bauen und Ausliefern

- `pwsh -File tools\build-xp.ps1`, dann `tools\package.ps1` (verlangt sauberen Arbeitsbaum und Build aus HEAD). Ausgeliefert ist erst das ZIP unter `vault:/tank/games/pc/<Spiel>/Gamefixes/`.
- INI-Dateien liest das Spiel per `GetPrivateProfileStringA` als ANSI, Notepad auf XP ebenso: INI-Kommentare ohne Umlaute formulieren (nicht ae/oe/ue schreiben, sondern umformulieren). Logs und `LIESMICH.txt` sind UTF-8 mit BOM, das zeigt XP-Notepad richtig; ANSI-Pfade und Fehlertexte vorher mit `core::log::ansi`/`errorText` wandeln.
- Das Edit-Werkzeug schreibt in CRLF-Dateien LF-Zeilen. Vor dem Paketbau betroffene `.ini`/`.txt` löschen und per `git checkout --` neu holen, sonst zeigt XP-Notepad eine einzige Zeile.
- Proxy-DLLs brauchen exakt die Exportnummern der XP-DLL (Spiele importieren per Ordinal, z. B. NFSU `DSOUND` Nr. 1); deshalb eine DLL pro Name. XP-SP3-DLLs für die Prüfung: `.local\xpdlls` (d3d9.dll von der XP-CD, `I386\D3D9.DL_`).

## Quellen und Inspiration

- **Immer zuerst recherchieren, mit mehreren Agenten parallel** (je einer pro Richtung), bevor eigene Analyse beginnt: bestehende Fixes, Community-Patches, Decompilations, Symbol-Dateien, Mod-Wikis, Engine-Quellcode. Ergebnisse mit URL, getrennt nach belegt/vermutet. Fremder Code wird nur gelesen.
- Gute Quellen bisher: ThirteenAGs WidescreenFixesPack (`D:\development\projects\_extern\WidescreenFixesPack`, alter Stand vor 02.11.2026 `git show aef0731a:...`), Ultimate ASI Loader (`_extern\Ultimate-ASI-Loader`), Decompilations von dbalatoni13 (NFSU GameCube `nfsug` mit Symbolen, NFS MW), NFSU-XtendedInput und NFSUExOpts (Adressen für NFSU-PC), C&C-Generals-Quellcode von EA (SAGE-Engine, lokal in `D:\development\projects\generals-netfix`, nützlich für BFME/BFME II).

## Spiele

### Need for Speed Underground (1.4, SafeDisc 2)

Siehe `games/nfsu/README.md`. Kurz: Frontend läuft im Original fest 800x600, die Liste in Optionen/Grafik gilt nur fürs Rennen. Listentexte kommen aus dem Frontend-Paket. Bildgröße in den Present-Parametern `0x71a96c/0x71a970` (Mods nennen `0x701034/0x701038` `ResX/ResY`). Abgenommen von Michael am 28.11.2026, HUD an den Rändern am 30.11.2026. HUD-Positionen sind Abstände zur Leinwandmitte, daraus ergibt sich die Seite ohne Tabelle (README, Abschnitt HUDEdges).

### Die Schlacht um Mittelerde (BFME 1)

Deutsche Retail 1.00 auf usagi (`game.dat` md5 `ac060179d58166169524ba965e421ce1`, 2004-11-14), Liste endet bei 1600x1200, alles gestreckt. Sichtung #3069 (28.11.2026):

- `lotrbfme.exe` ist nur der Starter, das Spiel ist `game.dat`. Sie trägt `stxt774`/`stxt371`, also **SafeDisc 2** wie NFSU (nicht SecuROM): `whenFound`, keine kernel32-Hooks. Sie importiert `DINPUT8.DLL`, unser `dinput8`-Loader passt.
- Offizieller Patch 1.03 deutsch (`patch103.exe` = `LotrBfMe-65539-german.exe`) ist ein RTPatch-Paket, das `game.dat` binär ändert. Letzter offizieller Stand, Basis aller Community-Patches.
- Community: T3A 1.05/1.06, T3AOnline-AIO, BFME1-HD-Edition sind Inno-Setup-Installer ohne offenen Quellcode (1.05 entfernt laut Changelog die Disc-Prüfung). `_aptpatch.big` (Kwen 2015, nur `Palantir.apt`/`SpellStore.apt`) und `_WSMaps.big` (363 Kartendateien mit 1.06-Balance in den `map.ini`) sind Daten ohne Quelle. bfme-resfix (github.com/jcoester/bfme-resfix, Java, ohne Lizenz) hat offenen Quellcode, liefert aber eine fremde noDVD-`game.dat` als Binärdatei und läuft nicht auf XP.
- Engine laut Generals-Quelle (an `game.dat` noch nicht geprüft): Moduslisten lassen nur 4:3 durch (Verhältnis 1,332 bis 1,334, `W3DDisplay::getDisplayModeCount/Description`), `Resolution = B H` in `Options.ini` wird ungeprüft übernommen; Kamera hält 50° horizontal (Vert-); WND-Oberfläche wird je Achse gestreckt; Vollbildvideos ebenso. Optionsmenü setzt unbekannte Werte beim Bestätigen auf 800x600 zurück.
- `Options.ini`: `%APPDATA%\Meine Die Schlacht um Mittelerde-Dateien\` (usagi: `C:\Documents and Settings\Michael\Application Data\...`).
- Seit 28.11.2026 auf usagi **1.03 deutsch**: `game.dat` 17.945.597 B, 2005-11-28, md5 `20fd2630f5fc89dd91b621575a2dff38`, weiter SafeDisc 2. Der Patch ändert u. a. `game.dat`, `INI.big`, `Maps.big`, `Bases.big`, `asset.dat` und legt `_patch10x.big`/`_germanpatch10x.big` an; `lotrbfme.exe` bleibt. Sicherung von 1.00 und Profil: `C:\Games\_backup\bfme-1.00-vor-patch103`.
- Bedienung per xpctl: Mausklicks wirken im Menü (Windows-Cursor), Escape überspringt die Logo-Videos (zu viele Escape öffnen den Beenden-Dialog). Gefecht verlangt beim ersten Mal ein Spielerprofil (`type` tippt den Namen); auf usagi gibt es seit 28.11.2026 das Profil "Michael".
- Nach "Änderungen übernehmen" mit neuer Auflösung fragt das Spiel, ob sie bleiben soll. Ohne Klick springt es nach einigen Sekunden zurück und `Options.ini` bleibt unverändert (28.11.2026, Michael hat es bemerkt).
- Hauptmenü: Die Menüleiste erscheint erst nach Enter (vorher läuft die Hintergrund-Animation ohne Leiste).
- Klickketten ohne Screenshot dazwischen gehen schief, weil Menüs unterschiedlich lange laden (ein Klick landete im Optionsmenü). Nach jedem Klick `ping` oder kurz warten und Bild prüfen.
- Plugin `games/bfme`: Auflösungsliste und Hor+ (siehe `games/bfme/README.md`, dort auch der Befund zur APT-Oberfläche).

### Falle im Bash-Werkzeug auf beast

Der rtk-Hook schreibt Bash-Kommandos um und wertet dabei Backslash-Folgen in Heredocs und Strings aus: aus `\b` wurde ein Rückschritt-Zeichen (in `docs/usagi-spiele.md`, einem Kanboard-Kommentar und einer LIESMICH), aus `\\` + Zeilenende fiel der Umbruch weg. Texte mit Windows-Pfaden mit dem Write-Werkzeug schreiben oder in Python `chr(92)` benutzen, danach auf Steuerzeichen prüfen (`grep -c $'\b'`).
