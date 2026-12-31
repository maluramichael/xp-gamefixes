# Need for Speed Underground: Widescreen

Plugin `nfsu.asi` mit `nfsu.ini`, geladen von `dinput8.dll` (Loader aus `loader/`). Getestet am 28.11.2026 auf usagi (XP SP3, 1920x1080): Menü, Titel, Ladebild, Intro-Video und Rennen unverzerrt.

## Ziel-Exe

| | |
|---|---|
| Datei | `Speed.exe`, 4.057.802 Bytes |
| md5 | `95a0cba2466306469a33171e34995d05` |
| Version | 1.4.0 (steht im Titelbild) |
| PE-Zeitstempel | `0x40072965` |
| Schutz | SafeDisc 2 (Sektionen `stxt774`, `stxt371`), `.text` bis zum Start verschlüsselt |

Die Muster wurden in einem Speicherabbild nach dem Entpacken gesucht (`tools/dumper`, Abbild nur zur Analyse, nicht im Repo). Adressen unten gelten für diese Exe; das Plugin sucht über Muster und schreibt ins Log, was es gefunden hat.

## Wann gepatcht wird

SafeDisc 2 beendet `Speed.exe` ohne Meldung, sobald Funktionen in `kernel32.dll` umgeleitet sind (auf usagi ausprobiert). Das Plugin setzt deshalb keinen einzigen Hook in System-DLLs. `core::unpack::whenFound` startet einen Thread, der jede Millisekunde prüft, ob der Anfang der Projektionsberechnung (Muster unten) im Code steht. Das ist etwa 1,2 s nach dem Laden der Fall, lange bevor das Spiel sein Fenster in der richtigen Größe anlegt.

SafeDisc entschlüsselt in Etappen. Was beim ersten Versuch fehlt, wird alle 5 ms erneut gesucht, höchstens 30 s lang. Auf usagi saßen Auflösung und Sichtfeld nach 1,1 s, das HUD nach rund 4 s.

Patches in `.text` (Konstanten, Sprung in einen Stub) duldet SafeDisc.

## Was gepatcht wird

### Auflösung

`0x4086b0` setzt die Bildgröße: Breite als Argument auf dem Stack, Höhe in `esi`, beides landet in den Present-Parametern von Direct3D (`0x71a96c`/`0x71a970`) und in den globalen Bildschirmmaßen (`0x701034`/`0x701038`, in Mod-Projekten `ResX`/`ResY` genannt). Die Aufrufer übergeben Konstanten:

- **Frontend:** Zwei feste Aufrufe mit 800x600 (`0x408a24`, `0x4494c4`, Muster `68 20 03 00 00 BE 58 02 00 00`). Menüs laufen im Original immer in 800x600.
- **Rennen:** Die Liste in Optionen/Grafik. `0x408760` wählt per Index (`0x700e70`) aus fünf Auflösungen, 640x480 bis 1280x1024. Die Liste gilt nur fürs Rennen.

Das Plugin setzt das Frontend auf die Wunschgröße (Standard: Desktop beim Start). Den fünften Listenpunkt (1280x1024, Muster `BE 00 04 00 00 B8 00 05 00 00 50 E8`) macht es zur Wunschgröße. Die anderen vier bleiben original.

Den Text der Listenpunkte liefert nicht die Exe, sondern das Frontend-Paket: fünf Textobjekte, von denen `0x4151c0` das gewählte einblendet. Bei `0x4f27bf` übergibt das Spiel jeden Menütext an die Schriftfunktion `0x4f48b0` (Muster `52 8B C3 8D 4C 24 ? E8 ? ? ? ? 5F 5E 8B E5 5D C2 04 00`). Der Aufruf geht über eine Hülle, die den Text "1280 x 1024" gegen die neue Größe tauscht, also etwa "1920 x 1080".

Ein Thread liest alle 50 ms die Present-Parameter. Ändert sich die Bildgröße, stellt er Sichtfeld, HUD, Maus und Menürand neu ein. Bei 4:3 oder schmaler setzt er die Originalwerte, ein 4:3-Rennen sieht also aus wie ohne Plugin.

**Mode table (2026-12-30):** `0x410c50` enumerates the display modes and marks in `0x71b7b0` which of the five list entries exist (widths at `0x70100c`, heights at `0x701020`). Loading a profile looks its entry up there (`0x410e12`). If the mode is missing, the search loop runs past the end of the table and the game exits without a message. The plugin therefore writes the wanted size into the fifth entry (pattern `3B 90 ? ? ? ? 75 0E 3B 88 ? ? ? ? 75 06 89 98`). Before that, a profile with the fifth entry only loaded on displays that also offer 1280x1024.

**Missing mode (2026-12-31):** entries 2 to 4 can be missing as well (1280x960 often is). The plugin replaces the endless search loop behind `0x410e22` with a fallback to the fifth entry, or to the first one (640x480) if that is missing too (pattern `A1 ? ? ? ? 8B 0C 85 ? ? ? ? 85 C9 75 21 85 C0 7C 1D EB 08`). A profile with a mode the display does not offer then falls back to the wanted size, and the game saves that. Tested on usagi with 1280x960 in the profile.

The wanted size itself is checked at start with `EnumDisplaySettings` (32 bit modes): INI, then desktop, then 640x480. The menus use it too, so without this check a size the display lacks kept the game from starting.

### Sichtfeld (Hor+)

Die Projektion (Muster `8B 45 58 DB 40 18 C7 44 24 20 00 00 80 3F DA 70 14 8B 45 04 83 F8 01`, Stelle `0x40ddd2`) rechnet so:

- horizontaler Halbwinkel = FOV / 2
- vertikaler Halbwinkel = horizontaler × Höhe / Breite des Viewports (`fild [eax+18h]`, `fidiv [eax+14h]`)
- Matrix: `m00 = 1 / tan(h)` (bei `0x40debb`: `fdivr` mit der Konstante 1.0), `m11 = 1 / tan(v)`

Bei 16:9 wird damit das Bild oben und unten kleiner (Vert-). Ein Stub ersetzt die drei Befehle an `0x40ddd2`. Für die Ansichten 1 und 4 (die Spieleransichten) multipliziert er das Verhältnis mit 0,75 × Seitenverhältnis, also auf den Wert von 4:3. Den Zähler vor `1/tan(h)` setzt er auf (4/3) / Seitenverhältnis. Vertikal sieht man damit genau so viel wie bei 4:3, horizontal mehr. Andere Ansichten (Rückspiegel, Reflexionen, Umgebungskarten) bekommen 1.0 und bleiben wie im Original. Der `fdivr` bei `0x40debb` (Muster `D8 3D ? ? ? ? D9 1F E8`) liest dafür statt der Konstante 1.0 eine Variable des Plugins.

### HUD, Menüs, Ladebilder, Videos

Menü und HUD sind auf eine Leinwand von 640x480 gezeichnet. `0x40bef1` rechnet `x × 0,003125 − 1` (also 2/640) in den Bildschirmraum, die Konstante steht bei `0x6cc914` (Muster `D9 40 10 8A B0 83 00 00 00 D8 0D`). Die Leinwandmitte 320.0 steht global bei `0x6cc910` (Muster `D9 45 FC D8 1D ? ? ? ? DF E0 F6 C4 41 75 0F`) und als Konstante an sechs Stellen im Frontend-Renderer um `0x4f2000`.

Mit Skalierung 1 / Mitte und Mitte = 240 × Seitenverhältnis (426,67 bei 16:9) steht die Leinwand unverzerrt in der Mitte, links und rechts bleibt Rand. Vollbild-Videos sind Objekte dieser Leinwand und laufen dadurch ebenfalls 4:3 mit Rand.

Mitgezogen werden:

- **Rückspiegel:** das Viereck bei `0x409f26` (x 200 bis 440) wird um (Mitte − 320) verschoben.
- **Maus im Menü:** 30 Stellen ziehen die Leinwandmitte (−320) von der Maus-X-Position (`0x70649c`) ab. Das Plugin ändert nur `add`/`lea` mit −320, vor denen in den 24 Bytes davor diese Adresse gelesen wird. Die Begrenzung der Mausposition (`0x4131a0`) fragt sonst `GetClientRect` ab; der Aufruf geht stattdessen an eine Funktion des Plugins, die 480 × Seitenverhältnis mal 480 liefert.

### Menürand

Das Frontend parkt manche Teile links und rechts außerhalb der Leinwand, etwa hereingleitende Texte und rote Marken. Bei 4:3 endet dort der Bildschirm, mit der mittigen Leinwand würden sie im Rand sichtbar. Bei `0x409ea5` ruft das Spiel den Frontend-Renderer (`call 0x4f0390`, Argument in `eax`, Muster `C6 06 01 E8 ? ? ? ? C6 06 00 A1`). Dieser Aufruf geht über eine Hülle, die vorher ein Scissor-Rechteck auf den 4:3-Bereich setzt und es danach wieder zurücksetzt. Das Direct3D-Device steht bei `0x736364` (Muster `A1 ? ? ? ? 8B 08 83 C4 04 57 6A 0E 50 FF 91 E4 00 00 00`). Der 3D-Hintergrund an den Seiten bleibt sichtbar, abgeschnitten wird nur, was das Frontend zeichnet.

### HUD an die Bildränder (`HUDEdges`)

Das HUD im Rennen sind Frontend-Pakete (`HUD_SingleRace.fng`, `HUD_Drift.fng`, `drag_HUD_test.fng`, `2PHudTop.fng`, `2PHudBot.fng`), gezeichnet auf dieselbe mittige Leinwand wie die Menüs. Die Position eines Objekts ist ein Abstand zur Leinwandmitte (`pData+1Ch`, x < 0 links). Jedes Objekt und jede Gruppe holt ihre Matrix aus `0x4f1810`; dort liest `mov eax,[edi+1Ch]; mov ecx,[edi+20h]` die Position (Stelle `0x4f18cb`, Muster `8B 47 1C 8B 4F 20 89 84 24 10 01 00 00`). Ein Stub ersetzt die zwei Befehle und schiebt in HUD-Paketen alles, was mehr als `HUDEdgeDeadZone` links oder rechts der Mitte liegt, um den Rand (Mitte − 320, bei 16:9 106,67) nach außen. Kinder einer Gruppe, die selbst schon verschoben ist, fahren mit ihr (absolute x der Elterngruppe bei Kontext + Slot × D0h + 60h, Slot in `[ebp+10h]`). Eine Liste mit Positionen einzelner Objekte gibt es nicht, die Seite ergibt sich aus der Position.

Welches Paket gerade gezeichnet wird, meldet ein Haken am Anfang von BeginPackage (`0x4f56a0`, Renderer-Vtable `0x6c1b18` +20h, Muster `A1 ? ? ? ? 53 56 33 DB 3B C3 8B F1 57 8B 7C 24 10 C6 46 06 01`). Er vergleicht den Namens-Hash `[Paket+10h]` (Hash: Start `FFFFFFFFh`, je Zeichen `h × 33 + Großbuchstabe`) mit den fünf HUD-Paketen. Bei HUD-Paketen schaltet er den Scissor des Menürands ab, bei allen anderen wieder an. Pause, Optionen und Dialoge im Rennen sind eigene Pakete und bleiben mittig.

Die Streckenkarte zeichnet nicht der Frontend-Renderer. Ihr Konstruktor `0x58e540` setzt den Mittelpunkt einmal je Rennen aus dem Platzhalter `track_map_placeholder` (`[Karte+68h]`). Ein Stub nach dem Speichern (`0x58e5cc`, Muster `D9 5B 6C D9 40 3C D8 0D ? ? ? ? D9 40 38`) verschiebt ihn nach derselben Regel.

Ergebnis auf usagi (Rundkurs, 1920x1080, `HUDEdgeProbe=1`): Runde und Zeit (x −221 bis −296) links oben, Position und Fahrerliste (x 134 bis 284) rechts oben, Tacho (Gruppe bei x 249) rechts unten, Karte (x −234) links, alle am echten Bildrand. Objekte, die das Spiel außerhalb der Leinwand parkt (x −389), wandern um denselben Rand mit und bleiben unsichtbar.

### Startvideos überspringen (`SkipIntro`)

Beim ersten Frontend-Start baut der BootFlowManager (Zeiger bei `0x735df8`, Konstruktor `0x4de1e0`) aus einer Tabelle von Paketnamen eine Liste. In der hier aktiven Tabelle (`0x6fa1bc`) stehen DiscErrorPC, LS_EAlogo, LS_THXMovie, LS_Disclaimer_PC, LS_IntroFMV, LS_Splash_PC (Titelbild) und MU_UG_NEwOrLoad_PC2 (Profil). Die Tabelle für Region 0/5 (`0x6fa1a4`) hat LS_PSAMovie statt THX und Disclaimer. EA-Logo und THX lassen sich mit keiner Taste abbrechen.

Das Plugin kürzt beide Tabellen auf DiscErrorPC, Titelbild und Profil und setzt das Schleifenende (`cmp edi, imm32`, Muster `83 C7 04 81 FF ?? ?? ?? ?? 89 46 04 …`) passend. DiscErrorPC bleibt Eintrag 0: Nur dann führt der Konstruktor die Disc-Prüfung aus, sie läuft also wie im Original. `.data` ist bis zum Entpacken ebenfalls verschlüsselt. Geschrieben wird erst, wenn die Namen in der Tabelle stimmen, und nur, solange der Manager noch nicht gebaut ist.

Titelbild (`0x4df482`) und Hauptmenü (`0x4b36a4`) springen nach 30 s Leerlauf ins Intro. Ohne Intro in der Liste würde der Sprung vom Titelbild ins Leere laufen und am Filmende abstürzen. Beide `jnz` werden darum `jmp`, das Leerlauf-Intro entfällt.

Verworfen: das Intro in der Liste lassen und es beim ersten Takt (`0xc98356ba`) weiterschalten lassen. Auf usagi landete NFSU dann nach dem Profil nicht im Hauptmenü, sondern wieder im Profil.

Ergebnis auf usagi: Titelbild nach etwa 15 s (mit Einhängen der Disc), Hauptmenü nach zwei Enter. Auf dem Titelbild fehlt die Einblendung des Musiktitels, die im Original nach dem Intro kommt. Ob es dort still ist, ist nicht angehört.

## Bilder

Rundkurs bei 1920x1080: Runde und Zeit links oben, Position und Fahrerliste rechts oben, Tacho rechts unten, Streckenkarte links, Sicht in voller Breite (Hor+):

![Rennen, 1920x1080](bilder/rennen-1.jpg)

![Rennen, 1920x1080](bilder/rennen-2.jpg)

Menü unverzerrt im 4:3-Bereich, daneben läuft der 3D-Hintergrund weiter:

![Quickrace-Menü, 1920x1080](bilder/menue-quickrace.jpg)

## Grenzen

- Die Liste hat weiter fünf Punkte. Der fünfte wird zur Wunschgröße, 1280x1024 gibt es dann nicht mehr.
- HUD an den Rändern ist im Rundkurs getestet. Drift, Drag und Zwei-Spieler laufen über dieselbe Regel, sind aber noch nicht angesehen.
- Der Mittelpunkt der Streckenkarte wird nur beim Rennstart gesetzt. Wer die Auflösung mitten im Rennen ändert, hat die Karte an der alten Stelle.
- Mit `ClipMenu=1` endet auch das Abdunkeln hinter Dialogen an der 4:3-Kante. Mit `ClipMenu=0` sieht man stattdessen, was das Spiel neben der Leinwand parkt.
- Bei 4:3 oder schmaler bleiben Sichtfeld, HUD und Menürand wie im Original.
- Die Maus im Menü ist umgestellt, aber noch nicht von Hand ausprobiert.

## Einstellungen (`nfsu.ini`)

| Schlüssel | Standard | |
|---|---|---|
| `Enabled` | 1 | 0 = Plugin tut nichts |
| `Width`, `Height` | 0 | Größe fürs Frontend und für den fünften Listenpunkt, 0 = Desktop beim Start. Bietet der Bildschirm die Größe nicht an, gilt der Desktop |
| `FOV` | 1 | Hor+ |
| `HUD` | 1 | Leinwand unverzerrt in der Mitte |
| `ClipMenu` | 1 | Frontend auf den 4:3-Bereich begrenzen (nur mit `HUD=1`) |
| `SkipIntro` | 1 | EA-Logo, THX, Hinweis und Intro-Film beim Start auslassen |
| `HUDEdges` | 1 | HUD im Rennen links und rechts an die Bildkanten (nur mit `HUD=1`) |
| `HUDEdgeDeadZone` | 32 | Leinwand-Punkte um die Mitte, die mittig bleiben |
| `HUDEdgeProbe` | 0 | 1 = jede HUD-Position einmal ins Log |

## Anregung

Welche Werte ein Widescreen-Fix für NFSU anfassen muss, habe ich aus ThirteenAGs WidescreenFixesPack (alter NFSU-Fix vor dem 02.11.2026) gelernt. Muster, Stub, Maus-Regel und Code sind eigen und an der Exe oben ermittelt.
