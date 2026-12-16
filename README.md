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

Voraussetzungen:

1. **Visual Studio 2022 oder 2026** mit „Desktopentwicklung mit C++“
2. **CMake ≥ 3.25** (in VS enthalten; nur in der *Developer PowerShell* im PATH,
   sonst `winget install Kitware.CMake`)
3. **Vulkan SDK** (https://vulkan.lunarg.com) – wird für `glslc` (Shader-Compiler) und optional für
   die Validation-Layer gebraucht. Nach der Installation ist `VULKAN_SDK` gesetzt.
4. Git (die Abhängigkeiten werden beim ersten Konfigurieren automatisch geladen, das dauert einige Minuten)

```bash
cmake --preset windows-release
```

```bash
cmake --build --preset windows-release
```

```bash
build\vs\Release\voxelgame.exe
```

Das Preset nimmt automatisch die neueste installierte Visual-Studio-Version. Alternativ den Ordner in
Visual Studio öffnen („Ordner öffnen“) und das Preset *Windows (neuestes Visual Studio, Release)* wählen. Startprojekt ist `voxelgame`.

Linux: `cmake --preset ninja-release && cmake --build --preset ninja-release`.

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

Im Debug-Fenster: Tageszeit, Grafikoptionen, LOD-Statistik, nahe Orte mit Teleport.

## Kommandozeile

```
voxelgame [--pos x,y,z] [--look yaw,pitch] [--hour h] [--fly] [--size w,h]
          [--screenshot datei.bmp] [--validation] [--debug-view 0-7]
          [--move vx,vy,vz] [--move-frames n] [--walk] [--move-realtime]
          [--capture-every n] [--stream-test sekunden]
          [--settings override.json] [--map karte.bmp [--map-radius m] [--find-caves]]
```

* `--map` rendert eine Draufsicht der Welt (Biome, Relief, Wasser, Dörfer, POIs) ohne GPU und beendet sich.
  Mit `--find-caves` werden zusätzlich Höhlen mit Startpositionen aufgelistet.
* `--screenshot` wartet, bis die Welt vollständig geladen ist, lässt die Lichtakkumulation einschwingen
  (`renderer.screenshotAccumulateFrames`, Standard 48), speichert ein Bild und beendet sich. Das Log nennt
  danach den GPU-Speicherbedarf je LOD-Ebene.
* `--move` (mit `--screenshot`): fliegt nach dem Laden mit dieser Geschwindigkeit (m/s) für `--move-frames`
  Schritte à 1/30 s und nimmt das Bild sofort auf – Test für Streaming-Artefakte.
* `--walk` hält die Füße bei `--move` auf dem Gelände, `--move-realtime` bewegt nach echter Frame-Zeit,
  `--capture-every n` speichert zusätzlich jedes n-te Bild als `<name>_NNNN.bmp` (Bildserie).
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

Weitere Doku: [`CLAUDE.md`](CLAUDE.md) (Architektur), [`docs/ROADMAP.md`](docs/ROADMAP.md),
[`docs/DECISIONS.md`](docs/DECISIONS.md).
