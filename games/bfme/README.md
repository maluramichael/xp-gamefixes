# Die Schlacht um Mittelerde: Auflösung

Plugin `bfme.asi` mit `bfme.ini`, geladen von `dinput8.dll` (Loader aus `loader/`). Stand 28.11.2026, getestet auf usagi (XP SP3, 1920x1080): Breitbild-Auflösungen in den Optionen, Kamera Hor+, Oberfläche und Menüs unverzerrt als 4:3 in der Mitte mit passender Maus, Palantir im Spiel am linken Bildrand, Videos, Titel- und Ladebilder unverzerrt, Intros übersprungen. Jeder Teil lässt sich in `bfme.ini` abschalten.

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

### Oberfläche 4:3 mittig (`HUD`)

HUD (Palantir), Spezialfähigkeiten und alle Menüs sind APT-Filme (Flash) auf einer Bühne von 1024x768. Das Spiel stellt APT eine Callback-Tabelle bereit (`0x1337828`). Der Eintrag `0xb833e0` wird bei jeder Änderung des APT-Matrixstapels mit der vollen, verketteten Matrix gerufen (aus `0xcd2e00` und `0xcd2cc0`), legt sie ab (`a, b, c, d, tx, ty` bei `0x130692c`) und multipliziert sie mit `scaleX = Bildbreite / 1024` (`0x12bb86c`) und `scaleY = Bildhöhe / 768` (`0x12bb870`), getrennt je Achse. Bei 16:9 wird alles in die Breite gezogen, der Palantir wird zur Ellipse.

Das Plugin leitet den Callback um, ruft das Original und setzt danach `scaleX = scaleY`, rechnet `a`, `c` und `tx` neu und verschiebt `tx` um den Rand `(Bildbreite − 1024 × scaleY) / 2` (bei 1920x1080: 240 Pixel). Muster: Funktionsanfang `8B 44 24 04 8B 08 89 0D ?? ?? ?? ?? 8B 50 04 89 15 …`, die Skalen und der Cache-Schlüssel aus dem Vergleich mit der gemerkten Bildgröße (`A1 ?? ?? ?? ?? 8B 74 24 28 …`, Skala bei +66), die Bildgröße aus `0xd02170`.

Damit stimmt das Bild, aber alles, was Bildschirm- und Bühnenkoordinaten umrechnet, rechnet noch ohne den Rand. Fünf Stellen sind nachgezogen, jeweils ein `call` auf einen kleinen Stub statt der ursprünglichen Befehle:

| Stelle | Adresse | Problem | Stub |
|---|---|---|---|
| Maus | `TheAptPlayer::setMousePosition` `0x865d50`, +0x6E | x = Maus × 1/scaleX, Klicks landen 240 Pixel daneben | zieht vorher den Rand ab |
| Schriftgröße | `adjustFontSize` `0x839000`, +6 | `floor(pt × Bildbreite / 1024)`: Schrift 1,875-fach, Oberfläche nur 1,406-fach, Text in Listen abgeschnitten | rechnet mit der Breite des 4:3-Bereichs |
| Tooltips | `MoveToolTip` `0x910c70`, +0x1C | Bildschirm → Bühne ohne Rand | zieht den Rand ab |
| Region-Hinweise | `MoveRegionPopup` `0x91b1a0`, `MoveRegionConqueredNotice` `0x91b3d0` | dasselbe | dasselbe (genau 2 Treffer) |
| Fenster der APT-Ebene | `0x8703f0`, +0x0E | Breite = Bühne × Skala = 1440, die verschobene Bühne reicht aber bis 1680 | addiert zweimal den Rand |

Die Maus zu finden hat am längsten gedauert. Nicht der Mausweg sind `0x8b0f64` (Platzierung von Sprites, ausprobiert), `0x91b1be`/`0x9649a0` (formatieren Werte für Skripte) und `0xb877c2` (Textfelder). Der richtige Weg geht über `TheAptPlayer` (`0x12f19e8`, vtable `0x1126d18`) in die Eingabe-Warteschlange von APT (`0xc92080`).

Bewusst nicht gepatcht ist `MoveRadarPing`, weil unklar ist, ob dort der Rand schon über einen anderen Weg abgezogen wird. Ob die Radar-Markierung richtig sitzt, ist auf usagi noch nicht geprüft.

### Oberfläche beschneiden (`ClipUI`)

Mit gleicher Skala bleiben links und rechts 240 Pixel frei. APT parkt dort Teile, die bei 4:3 außerhalb des Bildes liegen (zum Beispiel grüne Platzhalter im Optionsmenü). Alle APT-Zeichnungen laufen durch `0xb8ac20` (vtable `+0x1C` von `TheAptPlayer`): Rahmen-Anfang bei +0x11, Zeichnen, Rahmen-Ende bei +0x1D, beide `cdecl` ohne Argumente. Das Plugin hängt sich an beide Aufrufe und setzt dazwischen ein D3D9-Scissor-Rechteck auf den 4:3-Bereich (`SetScissorRect`, `D3DRS_SCISSORTESTENABLE`). Das Device holt es aus der Hülle um `SetViewport` (`0xd043b0`, globaler Zeiger `0x1340534`). Die Spielwelt ist zu diesem Zeitpunkt schon gezeichnet und bleibt in voller Breite.

### Befehlsring (`HUD`)

Der Ring aus runden Knöpfen um ein gewähltes Gebäude (Bauplätze, Helden in der Zitadelle) ist weder APT noch ein eigenes Bild, sondern besteht aus den Befehlsknöpfen der ControlBar (`ControlBar.wnd:ButtonCommand%02d`). Ein Layout-Objekt (`ControlBar+0x2F0`) setzt sie jeden Frame um das Objekt. `0x8b1c80` rechnet beim Öffnen Knopfbreite `W × 0,046875` und Knopfhöhe `H × 0,0625`, bei 1920x1080 also 90x67: oval. Der Radius hängt nur an der Breite, der Kreis selbst bleibt rund.

Das Plugin lässt die Breite aus der Höhe rechnen: im Muster `8B 0D ?? ?? ?? ?? 8B 11 FF 52 2C …` wird `call [edx+2Ch]` (Breite) zu `call [edx+30h]` (Höhe), und der Faktor zeigt auf die 0,0625 der Höhe. Die Knöpfe werden 67x67 wie bei 1440x1080. Die Klickfläche ist das Fensterrechteck des Knopfs und wird gleich mit kleiner.

### Palantir und Banner am linken Rand (`EdgeLeft`)

Im Spiel sitzt der Palantir bei Breitbild ganz links am Bildrand statt am Rand des 4:3-Bereichs, der Rest (Spezialfähigkeiten, Dialoge) bleibt in der Mitte. `Palantir.apt` enthält außer Kugel, Minikarte und Befehlsring auch Heldenleiste, Kräfte-Spalte und Hilfebox. Die wandern mit, ihre Lage zum Palantir bleibt also wie im Original.

APT legt jeden Film in eine von 12 Ebenen (`_level0` bis `_level11`). Die Ebenen-Wurzel ist ein Objekt ohne Eltern (`[obj+0x4C] == 0`, Ebene bei `[obj+8]`) mit eigener Matrix ab `[obj+0x10]`, `tx` bei `[obj+0x20]` in Bühnenpunkten. APT rechnet diese Matrix beim Zeichnen (`0xcbda00`), in die Knopfliste für den Treffertest, in die Bounds und in `_xmouse` ein. Auch die Minikarte folgt ihr: Radar, Kugelvideo und Porträt sind Extern-Objekte, deren Bildschirmrechteck aus derselben Matrix kommt.

- Die Zeichenliste `0xcbdbb0` lädt die Zeichenfunktion mit `mov ebp, <adresse>` (Muster `F6 05 ?? ?? ?? ?? 04 BD ?? ?? ?? ?? 75 05 BD`, Operanden bei +0x08 und +0x0F). Das Plugin trägt dort eigene Funktionen ein. Ist das Objekt die Wurzel einer Ebene, deren Slot in `TheAptPlayer` (`player + 0xA8 + Ebene × 0x14`, Name als AsciiString) `Palantir.apt` oder `BannerUI.apt` heißt, wird `tx` um `−Rand / scaleY` verschoben (−170,67 bei 1920x1080) und bleibt so stehen.
- Die Maus kommt bei APT als `(x << 15 | y) << 2` an und wird mit `shr eax,11h` zerlegt (Muster `8B C7 C1 EF 02 8B CF 81 E1 FF 7F 00 00 C1 E8 11`). Ein Klick links der Bühne würde zu x ≈ 32600. Solange eine Rand-Ebene zu sehen ist, macht das Plugin daraus `sar` (ein Byte, `E8` → `F8`). Im Hauptmenü bleibt es beim Original, damit dort links geparkte, unsichtbare Knöpfe nicht erreichbar werden.
- `ClipUI` öffnet den Scissor nur für diese Ebenen bis zum linken Rand. APT sammelt Dreiecke und zeichnet erst beim Zustandswechsel, darum leert das Plugin vorher und nachher den Puffer (`0xb8bd40`, thiscall auf dem Renderer `[0x1306954]`).

Auf usagi geprüft: Palantir bündig links, Klick in die Minikarte setzt den Sichtrahmen an die Stelle, der Kräfte-Knopf (jetzt bei Bildschirm-x 184, früher außerhalb der Bühne) öffnet die Spezialfähigkeiten, Tooltips im Befehlsring erscheinen.

### Videos (`Videos`)

BFME spielt Filme als VP6 (nicht Bink). Das Filmrechteck steht als `x0, y0, x1, y1` (Floats) bei `[display+0xF8]` und wird von zwei Funktionen gesetzt:

- `0x80dc50` passt den Film an die Bildbreite an (Intros, Display-Update). Bei 16:9 wird ein 4:3-Film oben und unten abgeschnitten. Ersatz: Film im eigenen Seitenverhältnis ganz zeigen, bei breitem Bild mit Rändern links und rechts.
- `0x6ed2e0` `setMovieRect(nx0, ny0, nx1, ny1)` mit normierten Werten (Kartenrolle, Skriptfilme mit `0, 0, 1, 1`, kleiner Ring auf dem Ladebildschirm). Ersatz: x auf den 4:3-Bereich beziehen, y unverändert.

### Titel- und Ladebilder (`Videos`)

Titelbild (`TitleScreenLogo`), Karten-Ladebild mit Rahmen und das Standbild hinter dem Hauptmenü (`ShellMapLowLOD`) sind Bildebenen des Displays (3 Ebenen zu `0x18` Byte ab `[display+0x64]`, Blendebene bei `+0x120`). Alle füllt `Layer::set` bei `0x80d820` (thiscall auf der Ebene, `ret 0x1C`, Argumente Display, Image, `nx0, ny0, nx1, ny1`, Modus). Sie rechnet `x = Bildbreite × nx` und `y = Bildhöhe × ny`, also gestreckt. Das Plugin ersetzt sie und bezieht x auf den 4:3-Bereich wie `setMovieRect`. Muster `8B 44 24 08 56 8B 74 24 08 57 8B F9 89 07 8B 16 8B CE FF 52 2C …`, ein Treffer.

Die Ladebildschirme vor einem Gefecht sind APT und schon durch `HUD` mittig.

### Intro überspringen (`SkipIntro`)

`GlobalData` (`0x12ed5c8`) hat bei `+0xBB6` das INI-Feld `PlayIntro`. Zwei Stellen prüfen es mit `mov al,[ecx+0BB6h]; test al,al; jz …`: `0x82ed69` vor dem EA-Logo (`jz short`), `0x832816` vor New Line, Intel, THX und dem Eröffnungsfilm (`jz near`). Beide Sprünge werden unbedingt, das Titelbild erscheint nach etwa 15 Sekunden.

## Bilder

Gefecht in Moria bei 1920x1080, Palantir unverzerrt in der Mitte, Spielwelt in voller Breite:

![Moria, 1920x1080](bilder/kampagne-moria.jpg)

Hauptmenü:

![Hauptmenü, 1920x1080](bilder/hauptmenue.jpg)

## Ungeprüft

- Kampagnen-Ladebild (Karte im Rahmen): läuft über dieselbe Funktion wie das Titelbild, auf usagi noch nicht angesehen.
- Ladebildschirme für LAN und Online (`MultiplayerLoadScreen`, `GameSpyLoadScreen`, `MapTransferScreen`) sind klassische WND-Fenster und bleiben gestreckt. Ein allgemeiner WND-Patch (`parseScreenRect` `0x8854f0`) würde auch die Fenster verschieben, in denen die APT-Menüs liegen, darum nicht gemacht.

## Grenzen

- Nur für `game.dat` 1.03 deutsch geprüft. Bei anderer Version schreibt das Plugin ins Log, welche Muster es gefunden hat, und patcht nur, was eindeutig passt.
- Hor+ gilt für alle Kameras, die mit `vfov = -1` arbeiten. Kameras mit festem Höhenwinkel bleiben unverändert.
