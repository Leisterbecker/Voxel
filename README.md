# Voxel – Micro-Voxel-Engine & Spiel

Eine Micro-Voxel-Engine (Standard: 10 cm Voxel) in C++20 mit Vulkan-Raymarching, prozeduraler
Welt aus kubischen Chunks, Level-of-Detail-Clipmap, bearbeitbarer Welt und Ego-Charakter.
Ziel: eine immersive, detailreiche Fantasywelt im Stil von *Lay of the Land*.

| | |
|---|---|
| ![Dorf](docs/img/village.jpg) | ![Luftbild](docs/img/aerial.jpg) |
| ![Turm](docs/img/tower.jpg) | ![Kristallhöhle](docs/img/cave.jpg) |

*(Bilder aus dem Software-Renderer im Headless-Test, reduzierte Sichtweite.)*

## Bauen (Windows 11)

### Voraussetzungen (einmalig)

1. **Visual Studio 2026** (oder 2022) mit der Arbeitsauslastung „Desktopentwicklung mit C++“.
   Sie enthält die „C++-CMake-Tools für Windows“ und damit auch CMake und Ninja.
2. **CMake ≥ 4.2** für das Preset `windows-release` mit Visual Studio 2026. Ältere CMake-Versionen
   kennen VS 2026 nicht. Version prüfen mit `cmake --version`, aktualisieren mit
   `winget install Kitware.CMake` und danach ein neues Terminal öffnen.
   Das Preset `windows-ninja` reicht schon ab CMake 3.25.
3. **Vulkan SDK** von https://vulkan.lunarg.com. Es liefert `glslc` (Shader-Compiler) und die
   Validation-Layer und setzt `VULKAN_SDK`. Danach ein neues Terminal öffnen.
4. **Git**. Die Bibliotheken werden beim ersten Konfigurieren automatisch geladen, das dauert ein paar Minuten.

Pfade mit Leerzeichen (z. B. unter „Eigene Dateien“) sind kein Problem, beim `cd` nur Anführungszeichen setzen.

### Holen bzw. aktualisieren

Beim ersten Mal:

```bash
git clone -b claude/micro-voxel-engine https://github.com/Leisterbecker/Voxel.git
```

Später im Projektordner:

```bash
git pull
```

### Schnellweg: `rebuild.bat`

Holt den neuesten Stand (`git pull`), baut und startet das Spiel. Die Visual-Studio-x64-Umgebung richtet das
Skript selbst ein, es geht also per Doppelklick oder aus jeder Eingabeaufforderung oder PowerShell:

```bash
.\rebuild.bat
```

**Desktop-Icon:** `desktop-verknuepfung.bat` einmal per Doppelklick ausführen. Es legt auf dem Desktop die
Verknüpfung „Voxel“ mit eigenem Icon an, die `rebuild.bat` startet.

Optionen: `clean` (Build-Ordner vorher löschen), `vs` (Visual-Studio-Projekt statt Ninja), `nopull`, `nostart`.
Alles andere geht ans Spiel, z. B. `.\rebuild.bat --fly --hour 18`. Werte mit Komma in Anführungszeichen:
`--pos "619,16,700"`.

### Weg A: Visual-Studio-Projekt (empfohlen)

In einer Eingabeaufforderung oder PowerShell, in der `cmake --version` mindestens 4.2 zeigt:

```bash
cmake --preset windows-release
```

```bash
cmake --build --preset windows-release
```

```bash
.\build\vs\Release\voxelgame.exe
```

Das Preset nimmt automatisch das neueste installierte Visual Studio. Alternativ den Ordner in Visual Studio
öffnen („Ordner öffnen“) und das Preset *Windows (neuestes Visual Studio, Release)* wählen. Das Startprojekt ist `voxelgame`.

### Weg B: Ninja (falls Weg A scheitert)

Im Startmenü die **„x64 Native Tools-Eingabeaufforderung für VS 2026“** öffnen. Die normale
„Developer PowerShell“ richtet 32 Bit ein und bricht mit einer Fehlermeldung ab. Dann in den Projektordner wechseln:

```bash
cmake --preset windows-ninja
```

```bash
cmake --build --preset windows-ninja
```

```bash
.\build\ninja-win\voxelgame.exe
```

### Wenn das Konfigurieren scheitert

Meldungen wie „could not find any instance of Visual Studio“ kommen fast immer von einem alten Build-Ordner
oder einem zu alten CMake. Dann den Build-Ordner löschen und neu konfigurieren.

In der Eingabeaufforderung:

```bash
rmdir /s /q build
```

In PowerShell:

```bash
Remove-Item -Recurse -Force build
```

Linux: `cmake --preset ninja-release && cmake --build --preset ninja-release`, Start mit
`./build/ninja-release/voxelgame` (Pakete siehe `.github/workflows/build.yml`).

## Steuerung

| Taste | Aktion |
|---|---|
| WASD / Maus | Laufen / Umsehen |
| Shift | Rennen (im Flug: schnell) |
| Strg | Schleichen (im Flug: Turbo) |
| Leertaste | Springen, 2× schnell: Fliegen an/aus |
| F | Fliegen an/aus |
| N | Noclip an/aus (durch Wände) |
| Leertaste / C oder Q (Flug) | Hoch / Runter |
| Linke Maustaste | Abbauen (Kugel) |
| Rechte Maustaste | Bauen (Kugel) |
| Mausrad | Pinselgröße |
| 1–9 | Baumaterial |
| F1 | Oberfläche ein/aus |
| F2 | Screenshot |
| F3 | Debug-Ansicht durchschalten |
| Esc | Maus freigeben (Klick ins Fenster fängt sie wieder) |

Im Debug-Fenster: Tageszeit, Grafikoptionen, Wetter (Voreinstellungen, Regler für jeden Wert, Mondphase,
Qualität des volumetrischen Lichts), LOD-Statistik, nahe Orte mit Teleport.

## Kommandozeile

```
voxelgame [--pos x,y,z] [--look yaw,pitch] [--hour h] [--weather name] [--volumetric 0-3]
          [--fly] [--size w,h] [--screenshot datei.bmp] [--validation] [--debug-view 0-7]
          [--move vx,vy,vz] [--move-frames n] [--walk] [--move-realtime]
          [--capture-every n] [--stream-test sekunden]
          [--features-off shadows,ao,indirect,water,temporal,exposure,volumetric]
          [--settings override.json] [--map karte.bmp [--map-radius m] [--find-caves]]
```

* `--map` rendert eine Draufsicht der Welt (Biome, Relief, Wasser, Dörfer, POIs) ohne GPU und beendet sich.
  Mit `--find-caves` werden zusätzlich Höhlen mit Startpositionen aufgelistet.
* `--screenshot` wartet, bis die Welt vollständig geladen ist, lässt die Lichtakkumulation einschwingen
  (`renderer.screenshotAccumulateFrames`, Standard 48), speichert ein Bild und beendet sich. Das Log nennt
  danach den GPU-Speicherbedarf je LOD-Ebene.
* `--move` (mit `--screenshot`): fliegt nach dem Laden mit dieser Geschwindigkeit (m/s) für `--move-frames`
  Schritte à 1/30 s und nimmt das Bild sofort auf – Test für Streaming-Artefakte.
* `--walk` läuft bei `--move` wie ein Spieler (W gedrückt, ab 5 m/s mit Shift; Richtung aus `--move`, echte Physik), `--move-realtime` bewegt nach echter Frame-Zeit,
  `--capture-every n` speichert zusätzlich jedes n-te Bild als `<name>_NNNN.bmp` (Bildserie).
* `--weather` wählt eine Wetter-Voreinstellung aus `assets/weather.json` (`clear`, `hazy`, `morningMist`, `fog`,
  `overcast`, `rain`, `storm`, `snow`) statt des Tagesablaufs; `--volumetric` setzt die Qualität des volumetrischen
  Lichts (0 aus, 1–3 = 4/8/16 Proben je Sichtstrahl).
* `--features-off` schaltet Lichtanteile ab (Profiling); die GPU-Zeit je Pass steht im Log und im F1-Fenster.
* `--stream-test` (ohne GPU): bewegt die Kamera in Echtzeit mit `--move` (Standard Gehtempo) über den Boden und
  meldet je LOD-Ebene Umschaltungen, Lücken im Sichtbereich und den GPU-Speicherbedarf.
* `--settings` legt eine JSON-Datei als Merge-Patch über `assets/settings.json`.

## Anpassen

Fast alles ist datengetrieben in `assets/`:

* `settings.json` – Voxelgröße, LOD-Ebenen, Sichtweite, GPU-Budget, Spielerwerte
* `materials.json` – Farben, Variation, Leuchtkraft, Typ (fest / flüssig / Pflanze)
* `biomes.json` – Ober- und Untergrundbiome
* `worldgen.json` – Gelände, Flüsse, Höhlen, Noise, Dörfer, POIs
* `structures.json` – Bäume, Häuser, Türme … (prozedurale Generatoren oder MagicaVoxel `.vox`)
* `weather.json` – Wetter-Voreinstellungen (Dunst, Nebel, Wolken, Wind, Niederschlag, Nässe, Schnee, Gewitter)
  und der Tagesablauf (z. B. Morgendunst)
* `atmosphere.json` – physikalische Himmelskonstanten (Rayleigh/Mie/Ozon), Sonne, Mond, Sterne

Weitere Doku: [`CLAUDE.md`](CLAUDE.md) (Architektur), [`docs/ROADMAP.md`](docs/ROADMAP.md),
[`docs/DECISIONS.md`](docs/DECISIONS.md).
