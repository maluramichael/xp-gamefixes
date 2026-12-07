# XP Gamefixes

<!-- links:start -->
[![Support me on Ko-fi](https://malura.de/assets/badge/kofi.svg)](https://malura.de/go/kofi?ref=xp-gamefixes)
[![Check out my page](https://malura.de/assets/badge/malura.svg)](https://malura.de/go/site?ref=xp-gamefixes)
[![Join the Discord](https://malura.de/assets/badge/discord.svg)](https://malura.de/go/discord?ref=xp-gamefixes)
<!-- links:end -->

Fixes für alte PC-Spiele unter Windows XP SP3: Widescreen, Bugs, FPS-Grenzen und was sonst stört. Pro Spiel ein `.asi`-Plugin, das zur Laufzeit im Speicher patcht, jeder Fix per INI schaltbar. Dazu ein ASI-Loader, der auf XP läuft.

Eigener Code. Idee nach ThirteenAGs [WidescreenFixesPack](https://github.com/ThirteenAG/WidescreenFixesPack), dessen aktuelle Builds XP nicht mehr unterstützen.

| Spiel | Fixes | Stand |
|---|---|---|
| Need for Speed Underground (1.4) | Widescreen: Desktop-Auflösung im Menü und als Listenpunkt fürs Rennen, Hor+, Menü/Videos unverzerrt 4:3, HUD im Rennen an den Bildrändern, Startvideos übersprungen | läuft (auf XP getestet), siehe `games/nfsu/README.md` |
| Die Schlacht um Mittelerde (1.03 deutsch) | Widescreen: Breitbild-Auflösungen in den Optionen, Hor+, Palantir/Menüs/Videos unverzerrt 4:3, Intro übersprungen | läuft (auf XP getestet), siehe `games/bfme/README.md` |

## Bilder

Need for Speed Underground bei 1920x1080, HUD an den Bildrändern:

![Need for Speed Underground, 1920x1080](games/nfsu/bilder/rennen-1.jpg)

Die Schlacht um Mittelerde bei 1920x1080, Palantir unverzerrt:

![Die Schlacht um Mittelerde, 1920x1080](games/bfme/bilder/kampagne-moria.jpg)

## Bauen

Windows mit Visual Studio 2022 und den Komponenten "MSVC v141 x86/x64 (14.16)" und "C++ Windows XP Support for VS 2017 (v141)" (bringt das Windows SDK 7.1A mit).

```
pwsh -File tools\build-xp.ps1
```

Das baut alle Projekte (Release, Win32, Toolset `v141_xp`), lässt die Tests (`bin\*_tests.exe`) laufen und prüft jede Datei in `bin\` mit `tools\check-xp-imports.ps1` gegen die Systemdateien von XP SP3. Die XP-DLLs gehören nicht ins Repo: Wie man sie von der XP-CD holt, steht oben in `check-xp-imports.ps1`, erwartet werden sie unter `.local\xpdlls`.

## Aufbau

- `core/`: statische Lib, die jedes Plugin nutzt. Log-Datei neben dem Plugin, INI-Leser, Speicher schreiben, Call/Jump-Hooks, Byte-Muster-Suche mit Platzhaltern (`8B 0D ?? ?? 85 C9`), md5 der Exe.
- `core/tests/`: Test für den Kern.
- `loader/`: ASI-Loader als Proxy-DLL (`dinput8.dll`, `dsound.dll`, `d3d9.dll`), lädt `scripts\*.asi`. Siehe `loader/README.md`.
- `games/<Spiel>/`: ein Plugin (`.asi`) pro Spiel mit INI und README. `games/_test/` patcht nichts und schreibt nur ins Log, in welchem Prozess es geladen wurde.
- `msvc/`: gemeinsame MSBuild-Einstellungen (statische Runtime, C++17, `/Zc:threadSafeInit-`, Subsystem 5.01).
- `tools/`: Build, XP-Prüfung, `package.ps1` (Loader + Plugins + `LIESMICH.txt` als Ordner und ZIP).
- `tools/dumper/`: Analyse-Plugin, schreibt das Speicherabbild einer kopiergeschützten Exe, nachdem sie sich entpackt hat (für Ghidra, nie zum Starten). Anleitung in `tools/dumper/ANLEITUNG.txt`.

Bugs, questions, ideas: come to the [Discord](https://malura.de/go/discord?ref=xp-gamefixes).
