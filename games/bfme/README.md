# Die Schlacht um Mittelerde: Auflösung

Plugin `bfme.asi` mit `bfme.ini`, geladen von `dinput8.dll` (Loader aus `loader/`). Stand 28.11.2026, getestet auf usagi (XP SP3, 1920x1080): Auflösungsliste fertig, Kamera Hor+ im Gefecht sichtbar richtig (Auswahl am Bildrand noch zu prüfen), Oberfläche (HUD, Menüs) und Videos noch gestreckt.

## Ziel-Exe

| | |
|---|---|
| Datei | `game.dat` (das eigentliche Spiel, `lotrbfme.exe` ist nur der Starter), 17.945.597 Bytes |
| md5 | `20fd2630f5fc89dd91b621575a2dff38` |
| Version | 1.03 deutsch (offizieller Patch, Optionsmenü zeigt "Version 1.03") |
| PE-Zeitstempel | `0x438BABC8` |
| Schutz | SafeDisc 2 (Sektionen `stxt774`, `stxt371`), `.text` bis zum Start verschlüsselt |

`game.dat` importiert `DINPUT8.DLL`, darum passt der vorhandene Loader. Der Starter importiert es nicht, das Plugin läuft also nur im Spielprozess.

Die Muster stammen aus zwei Speicherabbildern nach dem Entpacken (`tools/dumper`, nicht im Repo) und treffen in beiden genau so oft wie unten angegeben. Die Engine ist SAGE, also dieselbe wie Command & Conquer Generals. Der von EA veröffentlichte Quellcode von Generals diente als Wegweiser (Namen wie `W3DDisplay::getDisplayModeCount` und `CameraClass::Set_View_Plane` stammen daher). Die Stellen selbst sind in `game.dat` gesucht und geprüft.

## Wann gepatcht wird

Wie bei NFSU: kein Hook in System-DLLs (SafeDisc 2 beendet das Spiel sonst), stattdessen sucht `core::unpack::whenFound` jede Millisekunde das Muster der 4:3-Prüfung. Auf usagi stand es 1,3 s nach dem Laden im Code. Zwischen dem Abbild nach 30 s und dem nach 90 s ändert sich im Code nichts mehr.

## Was gepatcht wird

### Auflösungsliste (`ResolutionList`)

Das Optionsmenü holt die Liste über das Display-Objekt (`0x12f1270`, virtuelle Methoden `+0x48` Anzahl und `+0x4c` Beschreibung). Beide Methoden (`0xaeb1xx`, Schleife fünffach ausgerollt, und `0xaeb3e0`) lassen einen Modus nur durch, wenn

- Farbtiefe mindestens 24 Bit,
- Breite mindestens 800,
- `|Breite / Höhe − 1,3333| < 0,01`.

Die letzte Prüfung sieht an allen sechs Stellen gleich aus:

```
D8 25 ?? ?? ?? ??   fsub  [1.3333]
D9 E1               fabs
D8 1D ?? ?? ?? ??   fcomp [0.01]
DF E0               fnstsw ax
F6 C4 05            test  ah, 5
7A xx               jp    <Modus überspringen>
```

Die Konstanten 1,3333 und 0,01 nutzt die Exe auch anderswo, darum ersetzt das Plugin nur das `jp` durch zwei `nop`. Gepatcht wird nur, wenn das Muster genau sechsmal vorkommt: Anzahl und Beschreibung müssen dieselben Modi zählen, sonst zeigt die Liste falsche Einträge.

Ergebnis auf usagi: 800x600 bis 1600x1200 wie vorher, dazu 1280x720, 1280x800, 1600x900, 1680x1050 und 1920x1080. Nach "Änderungen übernehmen" fragt das Spiel, ob die neue Auflösung bleiben soll. Ohne Bestätigung springt es zurück. Gespeichert wird in `Options.ini` (`Resolution = 1920 1080`).

### Kamera, Hor+ (`HorPlus`)

`CameraClass::Set_View_Plane(float hfov, float vfov)` bei `0xd31780` (thiscall, `ret 8`), Muster:

```
D9 44 24 04 DC 0D ?? ?? ?? ?? D9 F2 DD D8 D9 05 ?? ?? ?? ?? D9 44 24 08 DA E9 DF E0 F6 C4 44 7A 10
D9 05 ?? ?? ?? ?? D8 B1 EC 00 00 00
```

Die Spielansicht ruft sie mit 50° horizontal und `vfov = -1` auf. Dann rechnet sie `halbeBreite = tan(hfov/2)`, `halbeHöhe = halbeBreite / Seitenverhältnis` (Seitenverhältnis bei `this+0xEC`) und schreibt die Bildebene nach `this+0xDC` (min x, y) und `this+0xE4` (max x, y). Bei 16:9 wird die Höhe damit kleiner als bei 4:3, das Bild wirkt herangezoomt (Vert-).

Das Plugin ersetzt die Funktion ganz (`jmp` am Anfang auf eine eigene Funktion mit derselben Rechnung). Einziger Unterschied: Ist das Seitenverhältnis größer als 4:3, wird `halbeBreite` mit Seitenverhältnis/(4/3) multipliziert. Die Höhe ist dann wieder die von 4:3, links und rechts kommt Bild dazu (Hor+). Bei 4:3 und schmaler bleibt alles wie im Original, ebenso bei Aufrufen mit festem `vfov`.

## Noch offen

- **Oberfläche:** HUD (Palantir), Spezialfähigkeiten, Menüs sind APT-Filme (Flash) und werden auf die volle Breite gestreckt, Kreise werden zu Ellipsen. Gefunden, noch nicht gepatcht:
  - Die APT-Bühne ist 1024x768 (Getter `0xb833a0`/`0xb833b0` für ActionScript `Stage.width/height`, eingetragen in der Callback-Tabelle des Spiels für APT bei `0x13378xx`).
  - Callback `0xb833e0` (Eintrag `0x13378a0`) setzt die Wurzel-Matrix der Oberfläche (`a, b, c, d, tx, ty` bei `0x130692c` bis `0x1306940`) und multipliziert sie mit `scaleX = Bildbreite / Bühnenbreite` (`0x12bb86c`) und `scaleY = Bildhöhe / Bühnenhöhe` (`0x12bb870`). Die Bildgröße kommt aus `0x12d6db4`/`0x12d6db8` (über `0xd02170`), die Bühne über `0xc92a00`. Kehrwerte für die Maus: `0x12bb874`/`0x12bb878`.
  - Umgesetzt hinter `HUD=1` (Standard aus): Der Callback wird umgeleitet, nach dem Original werden `scaleX = scaleY` gesetzt, `a`, `c`, `tx` der Matrix neu gerechnet und `tx` um `(Bildbreite − 1024 × scaleY) / 2` verschoben. Auf usagi (28.11.2026) steht das Hauptmenü damit unverzerrt als 4:3 in der Mitte, Text inklusive.
  - **Offen ist die Maus:** Klicks rechnen mit der neuen Skala, aber ohne den Rand (gemessen: Maus-x 848 trifft Bühnen-x ≈ 603 = 848 / 1,406, also "Kampfschule" statt "Optionen"). Nicht der Mausweg sind `0x8b0f64` (rechnet mit den Kehrwerten, ausprobiert, keine Wirkung auf die Menü-Klicks), `0x91b1be`/`0x9649a0` (formatieren Werte für Skripte), `0x870428`/`0x989109` (Bühne → Bildschirm für eingebettete Fenster) und `0xb877c2` (Textfelder). Nächster Ansatz: den Weg der Mausposition vom Eingabesystem bis in die APT-Bibliothek verfolgen (Callback-Tabelle `0x13378xx`, Einträge `0xb83f90`, `0xb892f0`, `0xb889d0`, `0xb88a00`).
- **Videos:** Intro- und Zwischensequenzen laufen gestreckt.

## Grenzen

- Nur für `game.dat` 1.03 deutsch geprüft. Bei anderer Version schreibt das Plugin ins Log, welche Muster es gefunden hat, und patcht nur, was eindeutig passt.
- Hor+ gilt für alle Kameras, die mit `vfov = -1` arbeiten. Kameras mit festem Höhenwinkel bleiben unverändert.
