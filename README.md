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
git clone -b main https://github.com/Leisterbecker/Voxel.git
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
| M | Karte (Vollbild) ein/aus |
| ^ (bzw. \`) oder F4 | Konsole ein/aus |
| F1 | Oberfläche ein/aus |
| F2 | Screenshot |
| F3 | Debug-Ansicht durchschalten |
| F5 | Profiler |
| F6 | Inspektor (Voxel unter dem Fadenkreuz) |
| Esc | Maus freigeben (Klick ins Fenster fängt sie wieder) |

Im Debug-Fenster: Tageszeit, Grafikoptionen, Wetter (Voreinstellungen, Regler für jeden Wert, Mondphase,
Qualität des volumetrischen Lichts), LOD-Statistik, nahe Orte mit Teleport.

**Karte:** Oben rechts läuft eine Minimap mit. `M` öffnet die Vollbildkarte: Ziehen verschiebt, das Mausrad zoomt,
ein Klick teleportiert (auf der Höhlen-Ebene in die Höhle, sonst auf die Oberfläche). Ebenen (Tasten 1–6): Biome,
Höhe, Temperatur, Feuchte, Untergrundbiome und Höhlen-Querschnitt in wählbarer Tiefe oder absoluter Höhe.
Der Tooltip zeigt Höhe, Biom, Klima, Chunk und am Schnitt Fels/Höhle samt Untergrundbiom.
Orte sind gelbe Rauten, Dörfer rote Quadrate, Höhleneingänge graue Scheiben mit dunklem Bogen (eigener Schalter
„Hoehleneingaenge“; auf den Höhlen-Ebenen größer und ab 2 m/px beschriftet, sonst ab 1 m/px). Über einer Markierung
nennt der Tooltip Name und Art, ein Klick bringt einen neben diesen Ort (wie `tp <ort>`).
Die Karteneinstellungen (Ebene, Tiefe/Höhe, Höhenlinien, Orte, Höhleneingänge, Gitter, Minimap mit Maßstab und Größe,
Zoom der Vollbildkarte, Suchziel und Umkreis) bleiben über einen Neustart erhalten, ebenso welche Fenster offen sind
(Debug-Oberfläche F1, Profiler F5, Inspektor F6) und die letzten 100 Konsolenbefehle: Alles steht in `user/settings.json`
neben `assets/` (nicht im Git; löschen = Standardwerte). Nur normale Spielstarts lesen und schreiben die Datei;
`--screenshot`, `--exec`, `--script` und `--scene` arbeiten immer mit den Standardwerten, `--map-layer`/`--map-depth`/
`--map-y` gehen dem Gespeicherten vor.
Oben im Kartenpanel sucht „Nächstes Vorkommen suchen“ das nächste Biom, Mikrobiom (z. B. Heide, Mohnfeld) oder den
nächsten Ort einer Art (Dorf, Felsbogen, Höhleneingang …) im gewählten Umkreis: „Zeigen“ markiert den Fund auf der Karte
und zentriert sie, „Hinbringen“ teleportiert danach direkt, „Teleport“ springt zum letzten Fund. Die Suche läuft im
Hintergrund (Fortschritt, „Abbrechen“); in noch nie besuchten Gegenden dauert sie länger, weil der Generator dort erst
die Hydrologie rechnet.

**Konsole** (`^` oder F4): Befehle mit Tab-Ergänzung und Verlauf (Pfeiltasten), mehrere Befehle mit `;` trennen.

| Befehl | Wirkung |
|---|---|
| `help [befehl]`, `cvars [filter]` | Befehle bzw. Variablen mit Wert auflisten |
| `set <var> <wert>`, `get`, `toggle` | Variable ändern, z. B. `set renderer.fov 90`, `set player.walkSpeed 8`, `set time.hour 18` |
| `set <datei>.<pfad> <wert>` | Laufzeit-Patch einer Asset-Datei, z. B. `set caves.cheeseThreshold 0.45` oder `set biomes.surface.0.mapColor "#ff0000"`; die Welt wird neu aufgebaut. `patches` zeigt, `unset` entfernt Patches (nicht gespeichert). |
| `patches diff [datei]`, `patches write [datei] [ja]` | Patches in die Asset-Dateien übernehmen: `diff` zeigt die Änderung (Zeile, alt/neu), `write` zeigt sie ebenfalls, erst `patches write ja` schreibt – nur wenn sich seit dem gezeigten Diff nichts geändert hat. Nur die geänderten Werte werden ersetzt, Formatierung, Kommentare und `"//"`-Felder bleiben; geschriebene Patches sind danach keine Patches mehr. Prüfung ohne GPU: `--json-edit-test`. |
| `tp x y z`, `tp x z`, `tp <ort>`, `tp spawn` | Teleport (Meter, `~` relativ); im Spiel läuft das Bild weiter, bis das Ziel bekannt ist |
| `find [ziel] [km]`, `goto <ziel> [km]` | Nächstes Vorkommen eines Bioms, Mikrobioms oder einer Ortsart (Name oder Bezeichnung, z. B. `heath`, `Mohnfeld`, `village`) suchen bzw. hinteleportieren; ohne Ziel die Liste; Umkreis 5 km |
| `map.find <ziel> [km] [go]` | Dieselbe Suche im Kartenpanel starten (Markierung, `go` teleportiert danach) |
| `pos`, `pois [filter]` | Position mit Startoptionen zum Wiederholen; Orte in der Nähe |
| `time [h]`, `seed [zahl]` | Uhrzeit; Seed anzeigen bzw. setzen (neue Welt) |
| `give <material> [platz]`, `materials` | Baumaterial auf Platz 1–9 legen; Materialien auflisten |
| `reload`, `regen` | Assets neu laden; Welt neu generieren |
| `bm …`, `path …`, `cam`, `look` | Bookmarks, Kamerapfade, Kamera exakt setzen (siehe *Reproduzierbare Läufe*) |
| `wait <s>`, `waitframes <n>`, `waitload`, `stop` | Skripte: warten bzw. Warteschlange leeren |
| `stats` | Welt-, Job- und GPU-Speicherstatistik |
| `inspect [x y z]` | Voxel unter dem Fadenkreuz bzw. an x y z (m, `~` relativ): Material, Biom, Klima, Wasser, Boden, Tiefe, Untergrundbiom, Chunk/Brick und Zustand je LOD-Ebene |
| `profile [frames]`, `profile trace <s> [datei]` | Profil als Text; Trace aller Threads für ui.perfetto.dev |
| `fly`, `noclip`, `map [ebene]`, `screenshot [datei] [ui]`, `exec <datei>`, `quit` | |

**Hot-Reload:** Änderungen an `assets/*.json` und `.vox`-Modellen werden automatisch übernommen
(`assets.autoReload`). Nur Materialfarben → ohne Neugenerierung; Spieler- und Grafikwerte → sofort;
alles andere baut die Welt neu auf (Position und, bei unveränderten Materialien, die eigenen Bauten bleiben).
Fehlerhafte Dateien werden mit Zeile/Spalte gemeldet, die bisherige Welt läuft weiter.

## Kommandozeile

```
voxelgame [--pos x,y,z] [--look yaw,pitch] [--hour h] [--weather name] [--volumetric 0-3]
          [--fly] [--size w,h] [--screenshot datei.bmp [--ui]] [--validation] [--debug-view 0-7]
          [--move vx,vy,vz] [--move-frames n] [--walk] [--move-realtime]
          [--capture-every n] [--stream-test sekunden]
          [--features-off shadows,ao,indirect,water,temporal,exposure,volumetric]
          [--settings override.json] [--show-map]
          [--map karte.bmp [--map-radius m] [--map-size px] [--find-caves] [--map-verify]]
          [--map-layer biomes|height|temperature|humidity|underground|caves|moisture|soil|aspect|region|stands|rock|position] [--map-depth m | --map-y m]
          [--exec "befehl; befehl"] [--script datei] [--bookmark name]
          [--scene szene.json [--out ordner]] [--compare a b [--out ordner]]
```

* `--map` rendert eine Draufsicht der Welt ohne GPU und beendet sich (derselbe Kachel-Renderer wie die Ingame-Karte:
  Biome, Relief, Wasser mit eigenem Spiegel, Pfade, Dörfer, POIs). `--map-layer` wählt die Ebene, `--map-depth`
  (Meter unter der Oberfläche) bzw. `--map-y` (absolute Höhe) den Schnitt der Untergrund-Ebenen. Mit `--find-caves`
  werden zusätzlich Höhlen mit Startpositionen aufgelistet, `--map-verify` vergleicht die Karte mit echt
  generierten Chunks.
* `--find <ziel> [--pos x,y,z] [--find-radius m]` sucht ohne GPU das nächste Vorkommen eines Bioms, Mikrobioms oder
  einer Ortsart und loggt Entfernung, `--pos` zum Hinspringen und das Biom dort (unbekanntes Ziel: Liste aller Ziele).
* `--screenshot` wartet, bis die Welt vollständig geladen ist, lässt die Lichtakkumulation einschwingen
  (`renderer.screenshotAccumulateFrames`, Standard 48), speichert ein Bild und beendet sich. Das Log nennt
  danach den GPU-Speicherbedarf je LOD-Ebene. Mit `--ui` enthält das Bild die Oberfläche (Debug-Fenster, Minimap);
  `--show-map` öffnet die Vollbildkarte (Ebene und Ausschnitt über `--map-layer`, `--map-depth`/`--map-y`,
  `--map-radius`).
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
* `--scene` erzeugt eine Screenshot-Serie und Benchmarks aus einer Szenendatei und beendet sich
  (siehe *Reproduzierbare Läufe*). `--script` führt eine Befehlsdatei aus, `--bookmark` startet an einem Bookmark.
* `--compare a b` vergleicht zwei Screenshots, zwei Ordner oder zwei Benchmark-JSONs (ohne GPU).
* `--exec` führt Konsolenbefehle beim Start aus (mehrfach möglich), z. B.
  `--exec "set time.hour 19; tp Steinbrunn; set worldgen.terrain.hillAmplitude 20" --screenshot test.bmp`.
* `--settings` legt eine JSON-Datei als Merge-Patch über `assets/settings.json`.

## Inspektor

**F6** zeigt für den Voxel unter dem Fadenkreuz (Reichweite einstellbar, Standard 150 m; „Festhalten“ behält das
Ziel beim Weitergehen): Material, Biom (tatsächlich und nach Klima), Temperatur, Feuchte, Oberflächen- und
Wasserhöhe mit Wasserart, Bodenmerkmal (Pfad, alter Weg, Schlamm, Dorf), Tiefe unter der Oberfläche mit
Untergrundbiom und Höhleneingang (aus `WorldGenerator::probe`), Chunk-, Brick- und Voxelkoordinaten sowie je
LOD-Ebene, ob der Chunk geladen, uniform, auf der GPU oder fehlend ist. Im Bild werden Voxel (weiß), Brick (gelb,
0,8 m) und Chunk (blau, 3,2 m) umrandet, optional die Nachbar-Chunks. `inspect` schreibt dasselbe ins Log.
Gehört der Voxel zu einer platzierten Struktur (Baum, Fels, Haus, Ruine …), nennt der Inspektor Art, Variante, Drehung,
Anker und den Modellvoxel und umrandet das Modell magenta; „Im Strukturbrowser“ öffnet es dort.

**Strukturbrowser** (aus dem Inspektor, `ui.structures 1` oder `structures show <id> [variante]`): alle Strukturen
aus `structures.json` mit Filter, je Variante Größe, Anker, Einsinken, Wind, Besonderheiten, Materialanteile und eine
Ansicht von vorne und von der Seite (Strich = 1,8 m). „Nächstes Vorkommen“ sucht die Struktur im Hintergrund in bis zu
400 m um den Spieler, „Teleport“ springt davor (südlich, Blick nach Norden). `structures [filter]` listet Strukturen
mit Varianten und Größe im Log; `find`/`goto <id>` und `--find <id>` suchen Strukturen ebenso (kleine Bodenpflanzen in
32-m-, sonst 64-m-Kacheln; in noch nicht berechneten Gegenden dauert das, weil der Generator Spalten bauen muss).

## Profiling

* **F5** öffnet den Profiler: Frame-Graph (gestapelte CPU-Phasen *Eingabe, Simulation, UI, Render, Nach Frame*,
  GPU-Zeit als weiße Linie, Ziel-Framezeit; Maus darüber zeigt den einzelnen Frame), CPU-Bereiche mit Mittel und
  Maximum, GPU-Zeit je Durchgang (Raymarching, indirektes Licht, Licht temporal, Belichtung, Composite, TAA – dieselbe
  Messung wie im F1-Fenster), Job-Warteschlange je Kategorie
  (Chunk-Generierung je LOD-Ebene, Kartenkacheln) mit Durchsatz und Worker-Auslastung, Speicher (Bricks, Records,
  Upload je Frame, CPU-Chunks je Ebene).
* **Trace:** Knopf „Trace 5 s“ oder `profile trace 5 datei.json` zeichnet alle Threads auf (Hauptthread-Phasen,
  jeder Job als Balken auf seinem Worker, Zähler als Kurven). Die Datei in https://ui.perfetto.dev hineinziehen.
* `profile [frames]` schreibt dieselben Zahlen ins Log; Benchmarks (`path play … bench`) speichern zusätzlich
  CPU-Bereiche, GPU-Durchgänge und Job-Zeiten, `--compare` vergleicht auch diese.
* Eigene Messpunkte: `VOX_PROFILE_SCOPE("Name");` (`engine/core/Profiler.hpp`), Zähler mit `prof::registerCounter`.
* **Tracy** (optional): Preset `windows-tracy` bzw. `-DVOX_TRACY=ON` baut den Tracy-Client ein (alle Bereiche, Jobs,
  Frames, Zähler). Dazu den Tracy-Profiler **v0.15.0** von https://github.com/wolfpld/tracy/releases starten und
  verbinden; ohne verbundene GUI wird nichts aufgezeichnet. Die GPU-Durchgänge erscheinen als eigene Zeitleiste
  „GPU (Renderer)“: je Bild eine Zone „GPU-Bild“ mit den Durchgängen (Himmel, Wolken, Raymarching …) darin, auf der
  gemeinsamen Zeitachse mit den CPU-Bereichen. Sie stammen aus denselben Zeitstempeln wie das F5-Fenster und kommen
  deshalb etwa zwei Bilder verspätet an.

## Reproduzierbare Läufe (Bookmarks, Kamerapfade, Szenen, Benchmarks)

Gemeinsame Orte und Pfade liegen im Repo, damit Entwickler und Claude dieselben Stellen ansehen:

* `scenes/bookmarks.json` – Bookmarks: `bm add <name> [notiz]` speichert Position, Blick und Uhrzeit,
  `bm <name>` springt hin, auf der Karte erscheinen sie als blaue Punkte (Liste im Kartenpanel).
* `scenes/paths.json` – Kamerapfade: an mehreren Stellen `path key <name>`, dann `path save`.
  `path play <name> <sekunden>` fliegt ihn ab (wartet vorher, bis der Start geladen ist),
  mit `bench <datei.json>` als Benchmark (Frame- und GPU-Zeiten mit Perzentilen, erzeugte Chunks, Speicher).
  `path shots <name> <anzahl> <praefix>` erzeugt eine Bildserie entlang des Pfads.
* Skripte: Konsolenbefehle warten mit `wait <s>`, `waitframes <n>` und `waitload` (Welt, Uploads und
  Kartenkacheln fertig); `screenshot` wartet auf das Bild. `exec datei` bzw. `--script datei` führt sie aus.
* Szenen (`scenes/overview.json` als Vorlage): Liste von Aufnahmen (`bookmark` oder `pos`/`look`,
  `hour`, `debugView`, `fov`, `ui`, `commands`, Pfad-Bildserien mit `path`/`frames`), Benchmarks entlang
  von Pfaden sowie optional `settings` (Merge-Patch auf settings.json), `patches` (wie `set datei.pfad`),
  `size` und `timeout`. Ergebnis: ein Ordner mit BMPs und Benchmark-JSONs.

Vorher-Nachher-Vergleich:

```bash
voxelgame --scene scenes/overview.json --out vorher
```

```bash
voxelgame --scene scenes/overview.json --out nachher
```

```bash
voxelgame --compare vorher nachher --out vergleich
```

`vergleich/` enthält je Bild eine Gegenüberstellung *vorher | nachher | Differenz* und `compare.json`;
Benchmarks werden mit Abweichung in Prozent ausgegeben. In Szenen ist die Wolkenanimation fest und `waitload` wartet die
Lichtakkumulation ab; zwei Läufe mit gleichem Stand unterscheiden sich daher nur in < 1 % der Pixel (Restrauschen
der temporalen Beleuchtung), was `--compare` nicht als Unterschied wertet (ohne GPU: `--settings scenes/headless.json`).
Für Generator-Experimente reicht ein Lauf mit
`--exec "set caves.cheeseThreshold 0.45"` bzw. `patches` in der Szene.

## Anpassen

Fast alles ist datengetrieben in `assets/`:

* `settings.json` – Voxelgröße, LOD-Ebenen, Sichtweite, GPU-Budget, Spielerwerte
* `materials.json` – Farben, Variation, Leuchtkraft, Typ (fest / flüssig / Pflanze)
* `biomes.json` – Oberflächenbiome (inkl. Anzeigename `label` und Kartenfarbe `mapColor`), Landschaftsräume
* `caves.json` – Höhlen: Parameter der Höhlenschicht, Eingänge, Höhlen-Rauschfelder, Tiefenschichten, Großregionen, Untergrundbiome mit Gestein (`rock`), Formen (`features`) und Kammer-Charakteren (`rooms`), platzierte Raumformen (`forms`)
* `underwater.json` – Unterwasser: Bodenmaterial unter dem Meer je Biom (`bed`), Form des Grundes (`shape`), Seecharaktere und Flüsse mit Bändern nach Tiefe (`lakes`, `rivers`), Meeresgrund mit Riffen und Rippeln (`sea`), Unterwasserflora und Fundorte wie Wracks (`flora`, `find`), Wassermedien für rendering (`media`) (D-U1–D-U6)
* `worldgen.json` – Gelände, Flüsse, Noise, Dörfer, POIs
* `structures.json` – Bäume, Häuser, Türme … (prozedurale Generatoren oder MagicaVoxel `.vox`)
* `weather.json` – Wetter-Voreinstellungen (Dunst, Nebel, Wolken, Wind, Niederschlag, Nässe, Schnee, Gewitter)
  und der Tagesablauf (z. B. Morgendunst)
* `atmosphere.json` – physikalische Himmelskonstanten (Rayleigh/Mie/Ozon), Sonne, Mond, Sterne

Weitere Doku: [`CLAUDE.md`](CLAUDE.md) (Architektur), [`docs/ROADMAP.md`](docs/ROADMAP.md),
[`docs/DECISIONS.md`](docs/DECISIONS.md).
