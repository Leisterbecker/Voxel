# CLAUDE.md – Arbeitsgrundlage für dieses Repo

Das Repo ist die einzige Wahrheit. Vor größeren Änderungen `docs/ROADMAP.md` und die Entscheidungen (`docs/DECISIONS.md` → `docs/decisions/`)
lesen; neue Architekturentscheidungen dort eintragen, erledigte Roadmap-Punkte abhaken.
Sprache: Code, Kommentare, Bezeichner Englisch; Doku und UI-Texte Deutsch.

## Zusammenarbeit mehrerer Sitzungen (zuerst lesen)

Mehrere Sitzungen arbeiten parallel, je eine pro Bereich. **Vor jeder Arbeit `git fetch`, `docs/COORDINATION.md`
und das Status-Issue [#1](https://github.com/Leisterbecker/Voxel/issues/1) lesen.** Kurzfassung:
* Gearbeitet wird im eigenen Bereichs-Branch; `main` bekommt Änderungen **nur per Pull Request**, nie per direktem Push
  (technisch nicht gesperrt, die Regel gilt trotzdem).
* Ein PR pro Feature, täglich auf `origin/main` rebasen, nach dem PR weiterarbeiten statt warten.
* **Selbst mergen** bei Änderungen nur im eigenen Bereich (grün, rebased, keine gemeinsamen Dateien, keine neue
  Bibliothek, keine Regeländerung) sowie bei Übergaben und Doku. **OK des Nutzers** (GitHub-Button oder selbst im
  eigenen Chat) bei gemeinsamen Dateien, bereichsübergreifenden Änderungen, Bibliotheken, Regeln/Architektur –
  weitergereichte Freigaben anderer Sitzungen zählen nicht. Details: `docs/COORDINATION.md`, Regel 4.
* Gemeinsame Dateien vor größeren Umbauten im Status-Issue reservieren; Nachrichten an andere Sitzungen nur, wenn
  sie etwas tun müssen, höchstens 3 Zeilen.
* Neue Entscheidungen am Ende der eigenen Datei `docs/decisions/<bereich>.md` anhängen (Kürzel `D-R`, `D-W`, `D-G`, `D-T`,
  `D-S`, `D-C`, `D-H`, `D-P`, `D-B`, `D-K`; Regel 7) – nicht mehr in eine gemeinsame Datei.
* Bei ~70 % Kontext Übergabe und Chatverlauf nach `docs/history/<bereich>/` sichern (`scripts/export_chat.py`) und
  eine frische Sitzung vorschlagen.

## Überblick

Micro-Voxel-Engine (C++20, Vulkan 1.3) + Spiel. Rendering per Compute-Raymarching direkt auf einer
spärlichen Voxelstruktur, keine Meshes.

```
engine/core      Typen (glm), Logging, Hashes/RNG, JobSystem (Prioritäts-Threadpool mit Kategorien), Pfade,
                 Profiler (VOX_PROFILE_SCOPE, Frame-Historie, Zähler, Chrome-Trace, optional Tracy)
engine/world     Chunk (32³, 4³ Bricks à 8³), Materials, VoxelModel/ModelBuilder, Structures (+Generators),
                 Noise (FastNoise2-Wrapper), WorldGenerator, World (Clipmap-Streaming, Edits, Raycast),
                 Atmosphere (AtmosphereState = Wetter, WeatherController: Voreinstellungen, Tagesablauf, Überblendung),
                 WorldMap (Kartenkacheln je Ebene, rein CPU, für Ingame-Karte und --map),
                 Landscape (Landschaftsräume mit Charakter, D-G23), Stands (Waldbestände, Urwald, D-G31),
                 Geology (Gesteinsprovinzen, D-G32), Landforms (Einzelformen, D-G33), Coast (Schelf und Küsten, D-G34),
                 Caves (Höhlenschicht, Untergrundbiome, Höhlendeko; Eingänge in CaveEntrances, D-H1, `assets/caves.json`;
                 Tiefenschichten und 3D-Großregionen D-H2, Testszene `scenes/caves.json`), CaveFeatures (Tropfsteine, Kristalle,
                 Pilze … an weltweiten Ankern, D-H4; Kammern mit eigenem Charakter und Herzstück, Wandbewuchs, `rooms`, D-H5, Testszene der Gürtel-, Frost- und Gipskammern `scenes/cave_belt_rooms.json`, D-H22,
                 Testszene `scenes/cave_rooms.json`), CaveForms (15 platzierte Raumformen und Verbindungsgänge, `forms`, D-H6; leuchtender Himmel in manchen Hallen, `forms.skies`, D-H7,
                 Testszene `scenes/cave_forms.json`), Chasm (Der Schlund: zwei gigantische Löcher, Zonen, Wendelpfad, `chasm`, Luft in `chasm.glsl`, D-H11,
                 Testszene `scenes/chasm.json`), CavePlaces (Spuren und kleine Orte: Lager, Malerei, Fossilien …, `places`, Modelle in CaveModels, D-H13; Zustände je Ort in
                 `CavePlaceStates.cpp`, `places.states|growth`, D-H29, Testszene `scenes/cave_states.json`,
                 Testszene `scenes/cave_places.json`), CaveWater (Untergrundseen, Höhlenflüsse, Eisseen, `water`, Grund `lakeGround`, trockene Gänge `lakePassage`, D-H14,
                 Testszene `scenes/cave_lakes.json`), Mines (Bergwerke hinter den alten Stollen `mine_adit`, `mines`, `minesNear`, zuletzt gezeichnet, D-H15,
                 Testszene `scenes/mines.json` mit `scenes/headless_mines.json`), Wonders (Wunder: Zwergenbrücke mit eigener Schlucht, `wonders`, `wondersNear`, `find dwarf_bridge`, D-H17,
                 Testszene `scenes/wonders.json` mit `scenes/headless_caves.json`; Wurzelherz `RootHeart.cpp`, `wonders.rootHeart`, `find root_heart`, D-H18,
                 Testszene `scenes/root_heart.json`; Spiegelsee `MirrorLake.cpp`, `wonders.mirrorLake`, `find mirror_lake`, D-H19, Testszene `scenes/mirror_lake.json`; Titanenhand `TitanHand.cpp`,
                 `wonders.titanHand`, `find titan_hand`, D-H20, Testszene `scenes/titan_hand.json`; Spurenketten durch das Gangnetz zu jedem Wunder
                 `CaveTrails.cpp`, Modelle `TrailModels.cpp`, `trails`, D-H30, auch zu Bergwerken, Katakomben und an Land zu Schmugglern D-H31, Werkzeug `docs/history/caves/tools/trailcheck.cpp`, Testszenen `scenes/trails.json`, `scenes/trails_places.json`;
                 Zwergenschmiede am Lavasee `DwarfForge.cpp`, `wonders.forge`, `find dwarf_forge`, Werkzeuge `docs/history/caves/tools/forgeview.cpp`, `forgecheck.cpp`, D-H33, Testszene `scenes/dwarf_forge.json` mit `scenes/headless_caves.json`;
                 Kammern neben den Gängen `CaveChambers.cpp`, Modelle `ChamberModels.cpp`, `caves.json` → `chambers`: Schatzkammer, Pilzgarten, Eisgrab (klares Eis = Materialtyp `clear`: fest, Strahlen gehen durch), `chambersNear`,
                 `find treasury|mushroom_garden|ice_tomb`, zuletzt gezeichnet (`sampleBuiltCaves` = ohne sie), Werkzeuge `docs/history/caves/tools/chamberview.cpp` (Modell allein, Sekunden), `chambercheck.cpp`, D-H34, Testszene `scenes/cave_chambers.json` mit `scenes/headless_caves.json`;
                 Einsiedelei `ChamberHermitage.cpp` und versteinerter Wald `ChamberForest.cpp`, Helfer aller Kammern `ChamberKit.hpp`, `find cave_hermitage|buried_forest`, neue Arten verdrängen keine alten (`insist`, Gewichte je Biom zusammen ≤ 1), D-H35, Testszene `scenes/cave_chambers2.json`;
                 Klänge der Kammern: `chamberVoices` nennt Ort und verursachenden Voxel, `engine/audio/ChamberSounds.*` spielt sie, `sounds.json` → `chambers`, geprüft von `chambercheck` („sounds:“), D-H36;
                 Entstehung der Höhlen `CaveGenesis.*`, `caves.json` → `genesis`: Ursache je System (Wasser, Riss, Einsturz, Lava) bestimmt Gangform, Boden und Wände, Gänge laufen auf Etagen, unten der Bach; `area` (Radius > 0) begrenzt es auf ein Gebiet,
                 Gänge auswerten mit `gallerySpot`/`genesisProfile`, Werkzeug `docs/history/caves/tools/genesischeck.cpp`, D-H37, Testszene `scenes/cave_genesis.json` mit `scenes/headless_mines.json`;
                 Rhythmus der Gänge `CaveRhythm.cpp`, `caves.json` → `rhythm`: Engstellen, Räume (`CaveForm::beats`), Ausblicke in Hallen (`Lookout`); Bewuchs meidet sie (`inNarrows`), Werkzeug `docs/history/caves/tools/rhythmcheck.cpp`, D-H38, Testszene `scenes/cave_rhythm.json`;
                 Portalschreine in Höhlen `CaveShrines.cpp`, `caves.json` → `shrines`, `caveShrinesNear`, `find cave_shrine`, Werkzeug `docs/history/caves/tools/shrinecheck.cpp`, D-H32, Testszene `scenes/cave_shrines.json` mit `scenes/headless_mines.json`), Catacombs (Katakomben unter den Kapellenruinen, `catacombs`, `catacombsNear`, D-H21,
                 Testszene `scenes/catacombs.json` mit `scenes/headless_mines.json`), SeaCaves (Höhlen des Meeres: hinter blauen Löchern, in Klippen, unter dem Meeresgrund, `seaCaves`,
                 `seaCavesNear`, `find sea_cave_…`, Werkzeug `docs/history/caves/tools/seacaves.cpp`, D-H23, Testszene `scenes/sea_caves.json` mit `scenes/headless_mines.json`; Schmugglerhöhle in Meeresgrotten `SeaHideout.cpp`, `seaCaves.hideout`, `find smuggler_cave`, D-H24, Testszene `scenes/smugglers.json`), Ores (Erzvorkommen: Gänge und Flöze, an Höhlen- und Felswänden mit eigener 3D-Form je Sorte, `ores`, `oresNear`, `find ore_coal|ore_copper|ore_tin|ore_iron|ore_lead|ore_sulfur|ore_silver|ore_gold|ore_tungsten|ore_obsidian|ore_mithril`, Werkzeug `docs/history/caves/tools/orefind.cpp`,
                 D-H25 bis D-H28, Testszene `scenes/ores.json`), LavaBelt (Untergrundbiome streng nach Klima, `climates`, D-H8; Lavagürtel je Ort verschieden tief mit dichter Kruste und
                 kalten Fenstern, `belt`, `beltAt`/`layerDepth`, D-H9, Testszene `scenes/cave_climates.json`; flüssige Lava mit Seen, Strömen, Fällen, `belt.lava`, D-H10), WaterCaves (Bachschwinden, Seegrotten, Unterwasserhöhlen, D-H3)
                 Underwater (alles unter dem Wasserspiegel: Grund, Unterwasserbiome, Flora, Fundorte; D-U1,
                 `assets/underwater.json`, Abgrenzung `docs/UNDERWATER.md`; Schaar/Halde D-U2, Seecharaktere D-U3,
                 Unterwasserflora `UnderwaterFlora.cpp` D-U4, Testszene `scenes/underwater.json`; Küstenmeer mit
                 Fels-, Sand- und Mischgrund D-U5, Testszene `scenes/sea.json`; Wracks und Ruinen `UnderwaterWrecks.cpp`,
                 Fundorte `underwaterFindsNear` D-U6, Testszene `scenes/wrecks.json`; warmes Meer nach Wassertemperatur:
                 Saumriff, Lagune, Korallengarten, Korallen `UnderwaterReef.cpp` D-U7, Testszene `scenes/reef.json`;
                 versunkene Portalschreine `UnderwaterShrines.cpp` D-U9; Tiefsee nach Grundtiefe: Hang, Kaltwasserkorallen,
                 Tiefseeebene, Schlotfelder, Leuchtwesen `UnderwaterDeep.cpp` D-U10, Testszene `scenes/deep.json`; Eismeer unter ≈ 2 °C
                 mit Eisbergfurchen und gestrandeten Eisbergen D-U12, Testszene `scenes/polar.json`; blaue Löcher `UnderwaterHoles.cpp`,
                 `blueHolesNear`, Höhlen dahinter D-H23, D-U18, Testszene `scenes/blue_holes.json`; Tangwald D-U22, Testszene
                 `scenes/kelp.json`; Brackwasser vor Flussmündungen `estuaryAt`, `Hydrology::mouthsNear`, D-U23, Testszene `scenes/estuary.json`; Flora-Masken 64 Bit, bis 46 Meeres-Charaktere (Bit 62 = große Ströme, D-G47); neue Strukturen ans Ende von `structures.json`)
engine/render    VulkanContext (volk+VMA), GpuWorld (Grid/Records/Brick-Pool + Uploads), Renderer,
                 Sky (Sonne/Mond, Licht nach Transmission, Wolkendrift, Blitze, Atmosphären-Uniforms)
engine/platform  SDL3-Fenster und Eingabe
engine/physics   CharacterController (AABB gegen Level-0-Voxel, Step-up), Locomotion (Bewegungsschritt für Spieler und Tiere)
engine/ai        NavGrid (Nav-Kacheln aus Voxeln, A* je Tier, D-C5)
engine/audio     miniaudio-Anbindung, SoundBank, Akustik (Voxelstrahlen), AudioSystem, Verursacher (docs/SOUND.md)
game/            Game (Hauptschleife, UI, Editieren), Player (EnTT-Komponenten + System), PlayerAudio, MapTool (--map),
                 StreamTest, AudioTest,
                 MapView (Minimap + Vollbildkarte: Kachelcache im GPU-Atlas, Jobs, Teleport),
                 WorldSearch (nächstes Biom/Mikrobiom/Ort: Karte, `find`/`goto`, `--find`),
                 UserSettings (persönliche Einstellungen in `user/settings.json`, nur interaktiv, D-T8),
                 JsonTextEdit (Patches formatgetreu in Asset-Dateien: `patches write`, `--json-edit-test`, D-T9),
                 Console (Befehle, cvars, Log-Ansicht), GameCommands (alle Befehle/Variablen),
                 GameAssets (Laden + Hot-Reload), AssetWatcher (Dateiänderungen in assets/),
                 GameTools + DevData (Bookmarks, Kamerapfade, Benchmarks, Szenen), CompareTool (--compare),
                 ProfilerView (F5), Inspector (F6, `inspect`, Strukturzugehörigkeit), StructureBrowser (D-T10),
                 InstanceDemo (Test-Tiere für D-R3),
                 Movement (Physik aller Körper),
                 creatures/ (Tiere: Arten, Modelle, Utility-AI, Fortbewegung, Katalog, Test; docs/CREATURES.md)
                 player/ (Spielerkörper als Voxelfigur, Ego-Kamera im Kopf, dritte Person mit V, D-P1; Gegenstände in der
                 Hand aus `assets/items.json`, D-P2; benutzbare Objekte mit Taste E, `Usable`/Anbieter, Tasten in
                 `assets/input.json`, D-P3; Inventar (Tab) und Auswahlmenü, D-P4; Portalschreine: Netz, Menü, Reise,
                 Quellen `ShrineSource` für worldgen/caves, Platzhalter `shrine test`, D-P5; Modi Überleben/Kreativ
                 (`player.mode`), Schnellleiste, Abbauen sammelt Materialgruppen aus `assets/mining.json`, D-P6; alle Tasten
                 als Aktionen je Spieler `PlayerActions` aus `assets/input.json`, Gamepad, D-P7; Fähigkeiten durch Tun aus
                 `assets/skills.json`, Befehl `skills`, D-P8; Klettern an Wänden und Leitern `assets/climbing.json`, D-P9;
                 echtes Überleben: Leben, Tod und Aufwachen am Feuer, Kleidung, Lagerfeuer `assets/survival.json`, `Survival.*`,
                 Befehle `health`/`wear`/`campfire`, D-P10)
scenes/          bookmarks.json, paths.json, Szenen für Screenshot-Serien (overview.json = Standard-Regressionsszene)
shaders/         sky_transmittance, sky_view, precip_map, interaction, snow_surface, snow_max, clouds_advect, clouds,
                 raymarch, farfield, indirect, temporal, sun_shadow, volumetric, exposure, composite, taa, bloom, glow, canopy_map (.comp) + common.glsl,
                 trace.glsl, atmosphere.glsl, weather.glsl, caveair.glsl, instances.glsl, snow.glsl, waterfx.glsl, water.glsl, bubbles.glsl, ice.glsl, portal.glsl, portalwarp.glsl, wetlens.glsl, portalcold.glsl, portalscene.glsl, lava.glsl, litter.glsl, chasm.glsl, snowdrift.glsl, hail.glsl, farfield.glsl,
                 seasoncolor.glsl, leaves.glsl, springair.glsl, heat.glsl, afterrain.glsl, waves.glsl, surf.glsl, surfspray.glsl, nightsky.glsl,
                 sandstorm.glsl, sandwall.glsl, tornado.glsl, sandplume.glsl, avalanche.glsl, riverflow.glsl, farstorm.glsl, hurricane.glsl, eyewall.glsl
assets/          JSON-Daten (siehe README)
```

### Weltmodell

* Voxelgröße `settings.voxelSize` (Standard 0,1 m). Weltkoordinaten = Level-0-Voxel als `i64`/`double`.
* **Clipmap**: `levels` Ebenen, Ebene *l* hat Voxel der Größe 2^l. Jede Ebene ist ein toroidales Gitter
  aus `grid` Chunks um die Kamera. Nach `hysteresis` Chunks Bewegung wechselt eine Ebene sofort in die neue Box;
  noch fehlende Chunks sind `SLOT_MISSING` (gröbere Ebene sichtbar) und kommen einzeln nach (D20).
* **Chunks**: 32³, 4³ Bricks; Brick ist uniform (ein Material) oder dicht (512 × u16).
  Uniforme Chunks (Luft, Stein) kosten fast nichts → vertikal unbegrenzt.
* **Generator** ist eine reine Funktion `(seed, level, chunk) → Chunk` → threadsicher, deterministisch,
  beliebig weit erkundbar. Spalten-Cache (Höhe, Biom, Strata, Strukturen) pro Spalte.
* **Edits**: `World::editSphere` ändert Level-0-Chunks, gibt sie per Mehrheits-Downsampling an gröbere
  Ebenen weiter. Geänderte Chunks bleiben in `modified_` (noch keine Persistenz auf Platte).
* **Strukturen**: werden beim Start gebacken (Generator + Varianten oder `.vox`), mit Mip-Kette pro
  LOD-Ebene. Platzierung = Stempeln mit 90°-Rotationen, keine Generierung pro Baum. Generatoren zeichnen in Entwurfseinheiten
  zu 0,1 m, `ModelBuilder` rastert bei der echten `voxelSize` (D22); Längen in `structures.json` in Metern.
  Baumkronen = Laubballen (Lobes) aus kleinen Büscheln an einem Astskelett, drei Blatttöne (`drawLobes` in
  `Generators.cpp`, D23). Arten: Eiche, alte Eiche, Buche, Ahorn, Birke, Fichte, Tanne, Waldkiefer, Akazie;
  Waldboden (Ebene `floor`, 1,1-m-Zellen): Farne, Totholz, Stümpfe, Zweige, Kiesel, Pilze, Blumenbüschel (D24).
* **Wasser** (D27): `Hydrology` rechnet pro 2-km-Kachel Erosion, Abfluss, Seen und Flüsse auf einem 8-m-Raster;
  jede Spalte hat einen eigenen Wasserspiegel (`Column::water`). Sonderbiome `shore`/`wetland` kommen aus der Hydrologie.
  `--map … --pos x,0,z` loggt Boden- und Wasserhöhe an der Position.
  Eine Kachel kostet rund 1 s; `World::prepareGround(ort)` baut sie parallel und voraus (D-G60). Vor Fragen des Haupt-Threads nach einem fernen Ort aufrufen.
  Teleport (D-G61, `game/Journey.*`): `Game::jump(ziel)`/`teleport` rechnen das Ziel im Hintergrund aus und versetzen erst dann; was danach zu tun ist, gehört in `then`, nicht hinter den Aufruf. In Skripten sofort (`teleport.background 1` erzwingt den Weg des Spiels).
  Große Seen (D-G25, `RegionalWater`, `hydrology.regional`): grobe Karte (32-km-Kacheln, 128 m) flutet Becken, behält
  einen Teil als See (ganz, ohne Kachelkanten), entwässert den Rest (Kerbe, Verlandung); für die feine Hydrologie sind
  diese Seen Auslässe, der Abfluss wird eingespeist. Nur mit Planetenkarte.
  Gewässerstil je Landschaftsraum (D-G26, `landscapes.types[].effects.water`): Faktoren auf Seen, Durchbruch, Weiher,
  Bäche, Quellen, Nässe, Verlandung, Niedermoor; Toteis-Mulden (`kettles`, `worldgen.json` → `kettles`) senken das
  Grundgelände. Typen Seenplatte, Moor- und Bruchland, Karst-Hochfläche.
  Hochgebirge (D-G27): Trogseen in übertieften Talböden (`planet.relief.troughs`), Gewässerstil nach Rauheit
  (`hydrology.alpine`, Schmelzwasser). Von der Hydrologie aufgefüllter Boden zählt für die Biomwahl nicht als Berg.
  Ufer, Moore, Auen (D-G28, `hydrology.shores|bogs|floodplain`): Hügel an Seeufern gedämpft (keine Inselchen), eingeebnete
  Moore (`water.bog`), ebene Flussauen mit Sonderbiom `floodplain` (`Sample::flood`, `water.flood`) und Altarmen
  (Flusssegmente mit `still`). Nur mit Planetenkarte; Bookmarks `altarm`, `moor`, `schilfufer`.
  Talformen (D-G30, `hydrology.valleys`): Abfluss mit zufälliger Vorliebe je Zelle (sonst parallele Diagonalrinnen), Einschnitt
  erst ab `rillArea`, Talflanken bis `talus`. Geländefehler sieht man am besten im Relief (`--map-layer height`).
  Ufer sind wasserdicht (D-G3): Wasser nur in der Zone eines Gewässers und dort, wo der Boden unter dem Spiegel liegt;
  außerhalb hebt ein Uferwall den Boden über den Spiegel. Kachelgrenzen werden in einem 64-m-Band überblendet.
* **Gras**: Büschel auf 0,5-m-Raster aus einzelnen Halmen mit Lücken, `biomes.json` → `grass.density` (Anteil Zellen),
  `maxHeight` in Metern. Mehrere Zufallswerte aus einem Hash nur per `hashCombine(h, k)`, nie `h >> k` (D23).
* **Vielfalt** (D-G4): Vegetation in Gruppen (`cluster`/`clump`), Lichtungen, `groundPatches`, Karrenwege mit Pfützen,
  Kleinrelief (`worldgen.json` → `relief`), Mikrobiome als `patches` eines Bioms (eigene Biome mit `parent`, `rootBiome()`).
* **Standort** (D-G5): `siteAt(x, z)` → Feuchte, Boden (Lehm/Sand/Fels/Torf), Exposition, Abfluss, Wasserabstand
  (grobes Gelände aus der Hydrologie-Kachel); Arten und `groundPatches` wählen per `"site"`-Fenstern
  (`structures.json`/`biomes.json`). Kartenebenen `moisture|soil|aspect`, Testszene `scenes/site.json`.
  Moos an der Nordseite beim Stempeln (`worldgen.json` → `moss`), Begleiter (`"companions"`, Pilze am Totholz, D-G6).
  Wildwechsel zum Wasser aus dem Abflussbaum (`hydrology.gameTrails`, `gameTrailsNear()` für Tierwege, D-G7).
  Hängender Bewuchs an Bäumen (D-H12, `worldgen.json` → `hanging`, Menge je Art `structures.json` → `"hanging"`): Bartflechten, Moos, Lianen nach Feuchte
  und Jahresmittel; in Höhlen die Deko-Arten `beard` und `lianas` (`caves.json`).
  Kanten (D-G8): `edge` (Waldmantel/Saum, Biome mit `"canopy"`), `scree` (Geröll am Hangfuß), Schilfgürtel `reed_belt`;
  Regeln auch je Vegetationseintrag (`vegetation[].site`).
  Alter (D-G9): Bestandsalter `age`, `fallen_giant` mit Wurzelteller und Jungwuchs, Efeu `"cover"`, Hohlwege
  (`ground.hollowWay*`).
  Großformen (D-G10): Findlinge, Felsbögen, Felsnadeln/Hoodoos als POI-Felder (`pointsOfInterest` mit `structures`,
  `count`, `spread`, `footprint`), Testszene `scenes/landmarks.json`; `pois` listet sie. Tafelberge (D-G11, `Mesas.cpp`,
  `worldgen.json` → `mesas`) sind Grundgelände vor der Hydrologie; Biome sehen die Höhe ohne sie (`Composed::lift`).
  Klammen (D-G12, `hydrology.gorges`): Bäche, die einen Rücken queren, bekommen Spalten mit senkrechten Wänden.
  Wasserfälle (D-G13, `hydrology.waterfalls`): Stromschnellen werden zu Fallstufen mit Tosbecken, Vorhang `waterfall`,
  Schaum `water_foam`; `waterfallsNear()` für Rendering/Sound, Testszene `scenes/waterfalls.json`.
  Karstquellen (D-G14, `hydrology.springs`): Quelltöpfe an Bachquellen am Hangfuß, `springsNear()`, `scenes/springs.json`.
  Handgemachte Orte (D-G15, D-G16): ein komponiertes Modell je Ort (Hochsitz, Köhlerplatz, Einsiedlerklause, verlassener Hof) als POI mit eingeebnetem Platz
  (`pad`, `padBlend`, `padGrass`) und Ausrichtung (`face`: `downhill`/`open`); Testszene `scenes/homesteads.json`.
* **Planetenkarte** (D-G17, `engine/world/Planet.*`, `worldgen.json` → `planet`): Torus 5000 km, 2-km-Zellen, Plattentektonik
  → Grundhöhe, Breite, Startregion. Seit D-G19 steht die Welt darauf: Grundhöhe aus `elevationAt`, Welt (0, 0) = Mitte
  der Startzelle (≈ 320 m, 50° N, 13 km westlich der Küste, D-G29: `startCoastKm`, −z = Norden), Biome sehen die Höhe über der Umgebung (`biomeLift`), Senken werden
  durchbrochen (`hydrology.breachDepth`); Wetter liest das Klima der Karte am Spieler (D-W19). `enabled: false` = alte Welt.
  Biome aus dem Klima der Karte (D-G20, `planet.biomes`): Achsen Temperatur/Feuchte = Klima relativ zur Startregion +
  Rauschen, Baum-/Schneegrenze nach wärmstem Monat auf echter Höhe (`climateBiome`), Abfluss nach Niederschlag. Klimastufen (D-G22,
  Biome mit `"special": "climate"`): Krummholz (Latschen, Generator `krummholz`), Tundra, Firn. `--planet-map p.bmp
  [--planet-layer height|plates|crust|temperature|precipitation|climate|snow]`; Klima je Zelle (D-G18, `climateAt`).
  Nahtloses Rauschen über `NoiseField::torus2D` (braucht `"base": "simplex"`).
  Neue Karte (D-G38): Meeresarme (`seaways`), Hochgebirge im Binnenland (`inlandBelts`), Vorland (`foreland`), Archipele und tropische Gruppen
  (`islands`, Feld `islesAt`), Fjordküsten (`fjords`, Feld `fjordAt`). Werkzeuge ohne lange Hydrologie: `planetmap` (Statistik, Karten), `coastsites`
  (ferne Orte je Klima), `baseshade` (Schummerbild 30 km in Sekunden), `outview` (Kameravorschau über Land und unter Wasser, CPU, Sekunden je Bild).
* **Landschaftsräume** (D-G23, `engine/world/Landscape.*`, `biomes.json` → `landscapes`): Die Welt zerfällt in
  unregelmäßige Räume (≈ 3–100 km, Provinzen gleichen Charakters), jeder mit einem Typ aus dem Klima (Buchen-Hügelland,
  Feldflur, Heide, Kiefern-Sandplatte …). Der Typ tauscht Biome fleckweise (`biomes`), verschiebt die Artenmischung
  (`vegetation`, `cover`, `add`), Mikrobiome (`patches`), Orte (`places`), Sand und Bestandsalter; Grenzen sind breite
  Übergänge. Karte `--map-layer region`, `inspect` zeigt den Raum. Nur mit Planetenkarte.
  Nur ein Dorf (Mühlbach, `villages.single` + `singleName`), sonst Zivilisation nur als Ruinen.
* **Waldbestände** (D-G31, `engine/world/Stands.cpp`, `biomes.json` → `stands`): Mosaik aus Beständen (60–400 m) mit vorherrschender
  Baumart, Alter, Dichte und Bodenstreu nach Standort und Landschaftsraum; Ebenen `pole` und `giant` in `vegetationLayers`.
  Urwald (`primeval_forest`, `primeval_taiga`) als Mikrobiom, häufiger an Steilhängen; uralte Bäume (`*_veteran`, Generatoren
  `tree_veteran`, `tree_conifer_veteran`) auch einzeln in Wäldern und Wiesen. Karte `--map-layer stands`, `inspect`, Szene
  `scenes/stands.json`. Nur mit Planetenkarte.
* **Gesteinsprovinzen** (D-G32, `engine/world/Geology.cpp`, `worldgen.json` → `geology`): zweite Regionenkarte (`LandscapeMap` mit `salt`) mit 13
  Gesteinen nach Tektonik, Höhe, Klima. Je Gestein Schichten (`strata`, `fold`; Steilwände zeigen sie), Reliefstil (`relief`: `rugged`,
  `dome`, `wall`, `bench`, `towers` …), Gewässer-/Erosionsfaktoren, Boden, Tafelberge (`mesas`), lose Steine (`localRock`). Landschaften
  verlangen ein Gestein mit `effects.rock`, Biome mit `ownRock` behalten ihres. Karte `--map-layer rock`, Szene `scenes/geology.json`; Formen
  prüft man im Schummerbild: `docs/history/worldgen/tools/hillshade.cpp`. Schichten liegen ab 4 m unter jeder sichtbaren Wand flach und
  dick (Speicher). Nur mit Planetenkarte.
* **Einzelformen** (D-G33, `engine/world/Landforms.cpp`, `worldgen.json` → `landforms`, Menge je Gestein `geology.types[].forms`): Vulkankegel, Maare,
  Drumlins im Grundgelände; Dolinen und Felsenstädte nach der Hydrologie auf trockenem Boden (`Composed::crag`); Felsburgen,
  Blockmeere, Basaltsäulen als POI mit `rocks`. Szene `scenes/landforms.json`.
* **Küste** (D-G34, `engine/world/Coast.cpp`, `worldgen.json` → `coast`, je Gestein `geology.types[].coast`): Schelf nach Küstenabstand
  (`PlanetMap::coastDistanceKm`), Steilküsten mit Felstürmen, Strand und Dünen (Biom `dunes`), Watt, Schären, Strandmaterial je Gestein.
  Szene `scenes/coast.json`. Tiefen unter dem Spiegel formt danach `shapeSea` (D-U5).
  Seit D-G38: Buchten durch verschobene Kartenabfrage (`shoreWarp` – wer die Karte an einem Ort der Welt abfragt, nimmt dieselbe Verschiebung), Fjorde
  (`drownValleys`, Wände in `coastHeight`), Klippenhöhe je Abschnitt (`cliffRange`, bis 260 m), Inselchen (`islets`).
* **Ruinen** (D-G35, `engine/world/RuinModels.cpp`, Helfer in `GeneratorKit.hpp`): Burgen auf Kuppen, Mühlen am Bach, Kapellen, Wüstungen, Gräber,
  Stollen … als POI mit `seek` (`summit`/`stream`/`track`), `face: "sought"`, `elevation`, `apart`, `planetOnly`; Mauern aus dem Gestein der Gegend
  (`localRock`, Platzhalter `stone`/`stone_dark`/`stone_light`), Turf aus dem Biom (`localGround`). Szene `scenes/ruins.json`, Werkzeug `tools/ruins.cpp`.
  Einbettung aller Orte (D-G36, nur Planetenwelt): `clear` (Abstand der Pflanzen vom Grundriss), `padRelief`, `apron` (Steine, Schutt), `path` (Zuweg), `lane`
  (Häuser an einer Gasse), `planetChance`; neue Orte immer damit anlegen. Kameraplätze mit freier Sicht: `docs/history/worldgen/tools/views.cpp`.
  Große Ruinen (D-G40, `LargeRuins.cpp`, `LargeRuinModels.cpp`, Mauerhelfer `RuinKit.hpp`): Kloster; Aquädukte und Brücken als Reihen von Jochen
  (`span`, Ursprung auf der Fahrbahn, `over`: `valley`/`river`). Szene `scenes/large_ruins.json`.
  Grenzwall (D-G41, `BorderWall.cpp`, `worldgen.json` → `borderWall`): Nulllinie eines weiten Rauschens, im Spaltendurchlauf gezeichnet (`WallColumn`),
  Türme und Tore als POI mit `seek` `wall`. Verlauf: `tools/borderwall.cpp`, Szene `scenes/border_wall.json`.
  Kastelle (D-G55, `FortModels.cpp`, `seekFort`): `joint` = halbe Modellgröße, dort endet der Wall. Neue Orte mitten in `pointsOfInterest` brauchen `salt`, sonst würfeln alle dahinter neu. Szene `scenes/forts.json`.
* **Versunkene Hafenstädte** (D-G56, `engine/world/SunkenTown.cpp`, `worldgen.json` → `sunkenTowns`): Plan je Spalte (`townPlan`, `TownColumn`), kein Modell; `sunkenTownsNear`, `find sunken_town`,
  Werkzeug `docs/history/worldgen/tools/sunkentowns.cpp` (Liste, Stadtpläne), Szene `scenes/sunken_towns.json`.
* **Naturmonumente und Märchenorte** (D-G37, `engine/world/MonumentModels.cpp`): heiße Quellen, versteinerter Wald, Blitzeiche, schlafender Riese,
  Riesenthron, Hexenhaus, Drachengerippe; `center` = Struktur in der Feldmitte. Szene `scenes/monuments.json`.
* **Portalschreine an Land** (D-G39, `engine/world/PortalShrines.cpp`, `ShrineModels.cpp`, `worldgen.json` → `shrines`): Plan aus der Planetenkarte (Zellen 200 km,
  Urpaar, Partner, Kette der Steine, Bauart nach Klima), Ort als POI mit `"shrine"`; `portalShrinesNear`/`portalShrineByName` (ferne Namen nur im Job abfragen).
  Konsole `shrine plan`, `find portal_shrine`, Werkzeug `tools/shrines.cpp`, Szene `scenes/shrines.json`.
* **Warme Klimate** (D-G42, `engine/world/ClimateZones.cpp`, `worldgen.json` → `planet.biomes.zones`): weiche Klimafenster tauschen Biome (Savanne, Trockenwald,
  Felsheide, Hartlaubwald, Palmenstrand, Oase …; Biome mit `"special": "climate"`), `akin` = zählt für Orte/Ufer/Höhlen wie dieses Biom, `notIn` an Orten;
  Pflanzen in `WarmPlants.cpp`. Orte je Landschaft: `docs/history/worldgen/tools/warmsites.cpp`, Szene `scenes/warm.json`.
  Wüste, Steppe, Tropenwald (D-G43): Dünenmeere `Dunes.cpp` (`worldgen.json` → `dunes`; `duneSea`/`dunesAt`, auch in der Fernsicht), Verwehungen an Orten
  (`Pad::drift`, `sandPad`), Regenwald aus `stands` (`jungle_*`), Pflanzen in `JunglePlants.cpp`, `rootTree` je Biom. Szene `scenes/tropics.json`.
  Lebendige Wüste (D-G51, D-G52): Dünen wandern mit dem Wind (`WorldGenerator::setSandShift`, `DuneMotion`, `World::sandMoved` erzeugt betroffene Chunks neu; um Orte ruhen sie, `sandFree`). Wer etwas je Zelle
  aus Geländehöhen merkt, setzt davor `SandScope still(0)`, Höhlentiefe zählt ab `caveGround`. Sandfahnen an den Kämmen: `SandPlumes`, `sandplume.glsl` (Bindung 37), `weather.json` → `sandPlumes`. Befehl `dunes [m | +m]`,
  `dunes.perDay|plumes` (0 = aus); Prüfung `tools/dunetest.cpp`, Kämme `tools/plumeview.cpp`, Szene `scenes/dunes.json`. Test: `weather.windDir 115`, `weather.windSpeed 13`.
* **Norden und Hochgebirge** (D-G45, `engine/world/ColdLand.cpp`, `worldgen.json` → `coldLand`): Talgletscher (`valleyIce`, Funktion der Geländeabfrage, auch in der
  Fernsicht) mit Moränen und Spalten, Frostmuster (`patterns`); Zonen `cold_taiga`, `mountain_forest`, `alpine_meadow`, `alpine_scree`; `standMean`/`standAbove` je
  Biom. Szene `scenes/north.json`.
* **Feuchte Subtropen, Küstenregenwald** (D-G46, `engine/world/SubtropicPlants.cpp`): Zonen `humid_subtropics` und `temperate_rainforest`; Biome `laurel_forest`,
  `subtropic_meadow`, `cypress_swamp`, `subtropic_shore`, `rainy_forest`; Bestände `laurel_*`, `rainy_*` (auch für Mikrobiome). Szene `scenes/subtropics.json`.
* **Große Ströme** (D-G47): Flussnetz des Planeten `PlanetRivers.cpp` (`planet.rivers`), Gelände `GreatRivers.cpp` (`worldgen.json` → `greatRivers`: Aue, Mäander, Inseln,
  Delta, Trichter; wird je Strom beim ersten Zugriff ausgearbeitet, steckt in `landforms()`), Biome am Ufer `RiverLand.cpp` (`special`: `tidal_marsh`, `delta`, `river_bank`,
  `river_bar`; Klimavarianten über `planet.biomes.zones`), Pflanzen `RiverPlants.cpp`. Karte und Liste aller Ströme in Sekunden: `docs/history/worldgen/tools/rivermap.cpp`. Szene `scenes/rivers.json`.
* **Moore** (D-G48, `engine/world/Bogs.cpp`, `worldgen.json` → `bogs`): Hochmoor, Strangmoor, Palsamoor, Niedermoor, Erlenbruch als Mikrobiome von `wetland` (Art nach Klima und
  Gegend, Form nach `Sample::ground`/`wetInside`), Deckenmoor als Klimabiom `blanket_bog` mit Torfrinnen. Fundorte: `docs/history/worldgen/tools/bogsites.cpp`, Szene `scenes/bogs.json`.
* **Niedermoore** (D-G58, `engine/world/Fens.cpp`, `worldgen.json` → `fens`): Becken in drei Größen (0,3 ha–100 km²) am Ende von `landforms()` (`fenGround`), Nässe über `MarshFn` an die Hydrologie, Mosaik `fenBiome` aus Schilfmeer,
  Seggen-, Schneid-, Braunmoosried, Pfeifengraswiese, Weiden, Sandinseln. Dichte Bestände auf allen Ebenen: `"thicket"` je Biom (`growThickets`). Karte `docs/history/worldgen/tools/fenmap.cpp`, Wasserdichtheit `tools/watertight.cpp`,
  Rechenzeit je Ort `tools/quickbench.cpp`, Szene `scenes/fens.json`.
* **Badlands, Kältewüste** (D-G49, `engine/world/DryLand.cpp`, `worldgen.json` → `dryLand`): Badlands je Gestein (`geology.types[].badlands`: Biom, Menge je Form), Rinnen nach dem
  Gefälle (`rainGullies`, reine Funktion, für jeden Hang brauchbar), eigene Schichten je Biom (`"beds"`), ebene Becken `dryBasin`, Mikrobiome nur auf ebenem Boden (`"flat"`).
  Pflanzen in `DryPlants.cpp`. Formen allein in Sekunden: `docs/history/worldgen/tools/formview.cpp`, Fundorte `tools/drysites.cpp`, Szene `scenes/dryland.json`.
* **Vulkanland** (D-G49, `engine/world/Volcanic.cpp`, `worldgen.json` → `volcanic`): junge Lava und Asche in Basaltprovinzen (`volcanicYouth`, `lavaAt`), Klimavarianten über
  `planet.biomes.zones`, große Vulkane des Planeten (`greatVolcano`, ohne Sperren, Teil von `landforms()`).
* **Hanglagen, seltene Mikrobiome** (D-G50): `Sample::position`/`SiteInfo::position` (1 Kuppe … −1 Hangfuß), Mikrobiome mit `"place"` (Fenster `position`, `north`, `slope`) und `"rare"`
  (`scale`, `share` der Gegenden); auch `site.position` für Pflanzen. Bäume in `HillPlants.cpp`. Karte `--map-layer position`, Werkzeuge `tools/slopeview.cpp`, `tools/patchsites.cpp`,
  Szene `scenes/slopes.json`.
* **Seltene Orte in Wüste, Lava, Mooren** (D-G53): 33 Mikrobiome mit `"rare"`, auch Mikrobiome von Mikrobiomen (Moortypen; `variantOf`), Modelle `RarePlants.cpp`. Biom-Nummern sind `BiomeId` (16 Bit), nie `u8`.
  Fundorte auf dem ganzen Planeten: `docs/history/worldgen/tools/raresites.cpp`, Szene `scenes/rare.json`.
* **Inselberge** (D-G54, `engine/world/Inselbergs.cpp`, `worldgen.json` → `inselbergs`, Menge je Gestein `geology.types[].forms`): Kuppeln, Sandsteinmonolithe, Blockburgen, Walrücken in den Ebenen
  warmer Länder; Teil von `singleForms`. Nackter Fels je Spalte `Composed::face`; was Abstand halten soll, nimmt `awayFromInselberg`. Fundorte: `docs/history/worldgen/tools/inselbergs.cpp`, Szene
  `scenes/inselbergs.json`.
* **Kleinstellen** (D-G44, `engine/world/Spots.cpp`, `biomes.json` → `spots`): kleine Flecken (Radius 1–30 m) in jedem Biom mit eigenem Boden, Pflanzen, Mulde/
  Kuppe/Tümpel, Einzelstücken; eine je Zelle dreier Raster, Art nach Biom und Standort der Mitte. Liegen über `compose()` (`applySpots`), Orte und Höhlen sehen
  sie nicht. Pflanzen in `WildPlants.cpp`; `inspect` nennt die Stelle, `tools/outview.cpp` sucht (`k`) und zählt (`c`). Szene `scenes/spots.json`. Neue Biome
  bekommen von Anfang an eigene Kleinstellen.
* **Bergland** (D-G24, `massifHeight`, `planet.relief`): Täler/Rücken 3–10 km, 25 m (Ebene) bis 1800 m (Hochgebirge) nach
  Planetenhöhe und Hochlandzonen; Talnetz auf der Nulllinie des Rauschens, Grate nur oben. Altes Gebirgsrauschen × 0,2;
  Fels/Schnee aus Klima und Steilheit (`cliffSlope` je Biom). Testbilder hoher Berge mit Standardeinstellungen, nicht
  `headless.json` (vertikal zu klein).

### GPU

* Buffer: Grid (Slot pro Chunk und Ebene), Chunk-Records (64 u32 Brick-Einträge), Brick-Pool (bis 16 Puffer à 2^n
  Bricks zu 1 KiB, D21), Belegungsmasken (2 u32 je Brick, eigener Puffer, D-R1), Materialien.
  Slotkodierung: 0 = leer, `0x80000000|mat` = uniform, `0x7FFFFFFF` = fehlt (kein GPU-Speicher → Strahl läuft
  in der gröberen Ebene weiter, Upload wird jedes Frame neu versucht), sonst Record+1.
* Grid-Uploads tragen ihre Box mit; `GpuWorld::gridBox()` liefert die Box, deren Grid in diesem Frame wirklich auf
  der GPU liegt (Uniforms nie aus `World::levelView`, sonst liest der Shader eine neue Box aus einem alten Grid).
* Bedarf mit Standardeinstellungen ≈ 1,2 GB Bricks (Log nach `--screenshot`), Budget 2048 MB.
* Raymarching hierarchisch (Chunk 32 → Brick 8 → Voxel), Ebene für Ebene von fein nach grob. Grenzübertritte
  setzen die Zellachse explizit (kein Epsilon-Nudge; sonst hängen streifende Strahlen fest). Ebenenwechsel am
  LOD-Ellipsoid um die Kamera (`U.lod`, `lodRegionExit`), das stets in der Box liegt – nur für Primärstrahlen
  (D17, D18).
* Render-Origin ist auf die gröbste Chunkgröße ausgerichtet → alle Shaderwerte sind kamerarelative Floats.
* Pässe pro Frame: `sky` (Transmittance- + Sky-View-LUT für Wetter und Sonnenstand, D-W2) → `clouds`
  (alte Wolken-Richtungskarte mit der Drift verschieben, dann 1/16 neu marschieren, D-W12) → `raymarch` (Primärstrahl + Sonnen-Lichtsample in einen G-Buffer) → `indirect` (1 indirekter
  Strahl je 2×2-Block, D-R1) → `temporal` (indirekte Samples gleicher Fläche aus 3×3 Blöcken mitteln, Reprojektion,
  Mittelung nur des Lichts) → `volumetric` (¼ der raygetracten Sonnen-Schattenkarte auffrischen, dann Dunst/Nebel
  mit Lichtschächten in halber Auflösung, zeitlich gemittelt, D-W3) → `exposure`
  (Augenanpassung) → `composite` (Licht × Albedo + Direktanteil, kurzer Kantenfilter bei junger History,
  analytischer Dunst jenseits der Volumetrik-Reichweite + hochskaliertes volumetrisches Licht, ACES) → `taa` (Jitter, Reprojektion, Varianz-Clipping; blendet auch das LOD-Band). Licht pro Pixel und Frame: Sonnenstrahl mit Kegel-Jitter (weiche Schatten) + 1 indirekter
  Strahl (Himmel oder 1 Abprall inkl. Emission) + Voxel-AO + 1 Schattenstrahl zu einem leuchtenden Kasten (D-R2:
  `GpuWorld` sammelt Kästen emissiver Voxel je Ebene (gröbere nur außerhalb der feineren Box, D-R8), der Renderer lädt
  die 32 mit dem größten Beitrag nach Binding 22,
  der Abprall zählt deren Emission nicht noch einmal, am Abprallpunkt werden sie ebenfalls abgetastet (D-R9,
  `renderer.lightBounce`); `renderer.lightSampling`, `stats` zeigt die Anzahl). Laterne,
  Emission, Himmel, Wasserspiegelung sind Direktanteil (nicht akkumuliert).
* Dynamische Voxel-Instanzen (D-R3, `render/VoxelInstances.hpp`, `shaders/instances.glsl`): Tiere/Figuren als
  kleine Modelle über der Welt, `Renderer::registerVoxelModel` + `setInstances` je Bild (Bindings 23/24), je Bild
  beleuchtet ohne Licht-History, Schatten auf die Welt je Bild; Test mit `instances demo 6`.
* Gras im Wind (D-R4): Primärstrahlen in Ebene 0 zeigen biegsame Pflanzenvoxel (`materials.json` → `sway`) um ganze
  Voxel windabwärts verschoben (`swayVoxel` in trace.glsl, Windfeld D-W7); Bricks mit `BRICK_SWAY`-Bit tragen im
  Voxelwort die Höhe über dem Pflanzenfuß, Binding 25 die beweglichen Zellen; `settings.json` → `renderer.windSway`.
  Körper drücken Pflanzen weg und treten sie nieder (D-R5, Interaktionskarte D-W8 `interactionAt`).
* Feine Voxelhalme (D-R17, `bladeVoxel` in trace.glsl): bis `renderer.grassBlades.range` (18 m) erscheinen Materialien mit
  `"blades": true` als dünne Halme je Voxelspalte, stufenlos gebogen von einem Wellenmuster, das mit den Böen zieht;
  Lichtstrahlen gehen anteilig durch (`grassBlades.light`). Range 0 = ganze Voxel (D-R4). `worldgen.ground.grassKinks` aus.
* Bäume im Wind (D-R18, `engine/render/TreeWind.*`, `treeBend` in trace.glsl): Der Primärstrahl wird um die Auslenkung des
  Baums zurückgebogen (Voxel bleiben stehen); je Baum ein gedämpfter Schwinger am Windfeld, Karte 256² × 0,75 m
  (Binding 33) aus `WorldGenerator::swayField`; beleuchtet wird die Ruhelage (`treeRestPos`). `structures.json` →
  `"sway"` (< 0 = starr, hält Kronen daneben fest); `renderer.treeSway.strength 0` = aus.
* Büsche weichen Körpern aus (D-R32): Laub höchstens 2 m über Boden ist durchlässig (`World::isBrush`, bremst und raschelt; `blocks` statt `isSolid`
  für Kollision nehmen), `brushPush`/`brushGap` in trace.glsl öffnen eine Lücke um die Körper (`A.pushers`, `pusherVel.z` = Höhe, `.w` = am Boden). Szene `scenes/bushes.json`.
* Brandung (D-R33, `engine/world/Surf.*`, `shaders/surf.glsl`, `surfspray.glsl`, `weather.json` → `surf`): Karte (Binding 38) mit Ankunftszeit, Höhe und Schaum der Kämme aus der
  Meerestiefe (`seaDepths`); Kämme als Höhenfeld im Primärstrahl, Schaum in `waterFace`. Mauern im Meer (`seaWalls`, `surf.walls`, D-G56) halten sie auf, an Klippen prallen sie auf (`surf.cliffs`, `surf.splash`, D-G57), `waves.walls|splash` (0 = aus); `waves.surf` (0 = aus), `waves.swell`, Befehl `waves`, Szene `scenes/surf.json`.
* Schnee als Höhenfeld (D-R6, `shaders/snow.glsl`): Säulen je Ebene-0-Spalte über dem ersten festen Nicht-Pflanzen-
  Voxel, Höhe aus `snowDepthAt` (Spuren sind Rinnen); Bodenkarte, Oberfläche, Maxima in Bindings 28–30, nur bei
  Schnee aktiv (`snow_surface.comp`, `snow_max.comp` im Slot „sky“), Schnitt im Primärstrahl vor dem Voxeltreffer;
  `renderer.snowRelief.strength 0` schaltet ab. Sonnenstrahlen prüfen den Schnee auf 4 m (`shadowRange`), Schneetreffer
  bekommen Verdeckung aus den Nachbarspalten (`snowAO`, D-R7).
* Wasser in Bewegung (D-R10, `shaders/waterfx.glsl`): Materialien mit `"animate": "fall"|"foam"` (Schlieren laufen nach
  unten, Schaum flackert, in `materialAlbedo`); die 8 nächsten Wasserfälle (`waterfallsNear`) als Uniforms → Gischtnebel
  am Fuß nach dem TAA (Farbe aus der Bildumgebung), aufgewühlte Normale im Becken; `settings.json` → `renderer.waterFx`.
* Wasser als Medium (D-R19, `shaders/water.glsl`, `underwater.json` → `media`): Absorption/Streuung je Gewässer, ein Medium
  je Bild (`Game::updateWaterView`, `WorldGenerator::waterAt`, `U.water*`); Kamera im Wasser: `U.water.y`, Brechung und
  Totalreflexion am Spiegel, Wassernebel im Composite. `shadeHit` in `raymarch.comp` nur einmal aufrufen (Shadergröße).
  Lichtnetze und Schwebeteilchen (D-R20, `waterCaustics`, `waterSpecks`): Netz verpackt in `gDirect.a`, im Composite auf den
  Sonnenanteil des gemittelten Lichts; `renderer.waterFx.caustics`/`specks`.
  Wasserlinie und Lichtstrahlen (D-R21): Ob ein Pixel durch Wasser sieht, sagt `divingAt(px, size)`, nicht `U.water.y`;
  Sonnenlicht im Wasser mit Schatten in `volumetric.comp` (`sunInWater`), `renderer.waterFx.shafts`.
  Blasen und Eis von unten (D-R23, `game/Bubbles.*`, `shaders/bubbles.glsl`, `iceFromBelow`): Säulen als Uniforms, jede Blase eine
  Funktion der Zeit; `U.bubbleInfo.z` = Tageslicht durch das Eis über der Kamera; Befehl `bubbles`, `renderer.waterFx.bubbles`, Szene `scenes/diving.json`.
  Blaue Löcher (D-R34, `Game::writeShaft`, `shaftDaylight`): Das Streulicht im Schacht sinkt mit dem Öffnungswinkel; wer `waterInscatter`/`waterFog` nicht ab der Kamera
  rechnet, setzt vorher `gWaterFrom`. `renderer.waterFx.shaftShade 0` = aus, Szene `scenes/blue_holes.json`.
  Gasblasen und dunkle Tiefsee (D-R35): Blasenart `Gas` aus `seepVentsNear`, weiße Hydrathaut in kalter Tiefe. Ab 150 m Tiefe zählt für das Tageslicht der wahre Wasserspiegel
  (`WaterView::top` ist sonst nur der obere Rand der geladenen Chunks), Laterne geht im Dunkeln an; `renderer.waterFx.trueDepth 0` = aus, Szene `scenes/seeps.json`.
* Portalblick (D-R24, `engine/world/FarView.*`, `shaders/portal.glsl`, `game/PortalView.cpp`): Gelände am Ziel des nächsten Schreins als
  Höhenfeld (Binding 34), Fenster im Primärstrahl, Warp der Reise in `taa.comp` (`portalwarp.glsl`); Befehl `portal x y z [richtung]`,
  `renderer.portalView`/`portalWarp`, Szene `scenes/portal.json`. Ziel im Frost: Reif am Rahmen (`portalFrostAt`), Flocken und
  Bodennebel (`portalcold.glsl`), `renderer.portalCold` (D-R25). Live-Ansicht (D-R26, `engine/world/PortalScene.*`, `portalscene.glsl`): fester
  Ausschnitt des Ziels in 6 Ebenen in den Puffern der Welt, dahinter das Höhenfeld; Befehl `portal` zeigt den Speicher, `renderer.portalVoxels`.
* Fernsicht (D-R27, `engine/world/FarField.*`, `farfield.comp`/`farfield.glsl`, Binding 35): Himmelspixel laufen jenseits der gröbsten Ebene
  durch fünf Höhenringe bis 65 km (`WorldGenerator::farGrid`, ohne feine Hydrologie). Ab 6,5 km gilt der Abstand aus `gPos`, nicht `gAlbedo.w`.
  Neue Biome/Bäume erscheinen von selbst; Bedeckung prüfen mit `docs/history/rendering/tools/farcover.cpp`. `renderer.farField 0` = aus, Szene
  `scenes/farfield.json`.
* Bergschatten (D-R30): `landShadow` (trace.glsl) führt Sonnenstrahlen jenseits der Voxel im Fernfeld weiter; `renderer.farShadows 0` = aus. Vergleichsbilder:
  zwischen den Varianten die Uhrzeit wechseln, sonst bleibt das gemittelte Licht der vorigen stehen.
* Spiegelung (D-R28): Offenes Wasser (`gLight.a == -2`) spiegelt Ufer und Berge, gerechnet in `farfield.comp`; wer die Wasseroberfläche in
  `raymarch.comp` ändert (Normale, Fresnel, Himmelsanteil), ändert sie dort mit. `renderer.waterFx.mirror 0` = nur der Himmel.
  Tiere und Figuren spiegeln sich mit (D-R31). Test: `instances demo 6 <höhe in m>`.
* Uhrzeitsprung (D-R22): `U.prevCamPos.w` = Höchstzahl gemittelter Lichtbilder (0 = keine History), sinkt mit der Bewegung der
  Sonne je Bild; bei großem Sprung zeichnet `Sky::update` die Wolkenkarte neu, `waitload` wartet darauf.
* Farben über das Jahr (D-R11): `materials.json` → `"seasons"` (Kurven, bis 4 Stützstellen, `ref` für Varianten) und
  `"season"` je Material; Puffer Binding 31, `seasonColor` in `materialAlbedo`; Phase aus dem Kalender, in Skripten
  0,5 (Hochsommer = eigene Farben), `renderer.season` setzt sie fest.
* Laubfall (D-R12): Kurven mit `"foliage"`-Fenster machen ihre Materialien laubwerfend (`MAT_DECIDUOUS`); `leafBare`
  (common.glsl) lässt Blattvoxel über dem Belaubungsgrad in allen Strahlen als Luft gelten, grobe Ebenen behalten
  einen Zweigschleier; `renderer.leafFall`, Test mit `renderer.season 0.05`. Im Spiel folgen Laub und Laubfarben der
  Phänologie je Höhe (D-R13, `seasonPhaseAt`); `renderer.phenology 2` erzwingt das in Skripten (`weather day <n>`). Gras mischt nach dem braunen Gras der Phänologie (Winterruhe,
  Dürre) zur Trockenfarbe der Kurve (`seasons.grass.dry`, D-R14).
* Laub am Boden (D-R15, `shaders/litter.glsl`): Kronenkarte (`canopy_map.comp`, Binding 32, 512² × 0,5 m, liest Kronen
  auch kahl) → Oberseiten unter Laubkronen zeigen Einzelblätter (Farbschicht, kein Höhenfeld), Menge und Alter aus der
  Phänologie, Farbe aus der Herbstfarbe der Krone; nur mit Phänologie, `renderer.leafLitter.*`.
* Licht durch Blätter (D-R36): Laub (`MAT_FOLIAGE`) lässt Lichtstrahlen zufällig durch (`leafLetsThrough`, Farbe danach in `gLeafTint`) und leuchtet im Gegenlicht (`sunOnFace`); nur wo `gLeafLight`
  gesetzt ist, weil es rauscht und die Licht-History braucht. `renderer.leafLight 0` = aus, Szene `scenes/leaflight.json`. Neue Strahlaufrufe in `trace.glsl` vermeiden, sie stecken in jedem Shader mehrfach.
* Lichtschein (D-R37, `shaders/bloom.comp`, letzter Pass, auf dem fertigen Bild nach dem TAA): alles, was heller als `renderer.bloom.threshold` ins Bild kommt, strahlt aus; neue helle Dinge
  brauchen nichts weiter. Kein eigenes HDR-Bild, `unAces` kehrt die Tonkurve um – wer `aces()` ändert, ändert sie mit. `renderer.bloom.strength 0` = aus, Szene `scenes/bloom.json`.
* Wasser auf der Linse (D-R38, `shaders/wetlens.glsl` in `taa.comp`, `Game::updateWetLens`): nach dem Auftauchen läuft ein Film ab, Tropfen bleiben stehen oder laufen herunter; alles folgt aus den Sekunden seit
  dem Auftauchen (`U.lensWater`), gezeigt wird das vorige Bild. `wetlens [<s> [hold] | off]`, `renderer.waterFx.lens 0` = aus, Szene `scenes/wetlens.json`.
  Regen und Gischt (D-R39, `rainLens`, `Game::updateRainLens`, `U.lensWater.w`): Menge aus Regenrichtung gegen Blick, Wind und Tempo, nahen Wasserfällen und Brandung (`Surf::sprayAt`); Zeit aus `U.swayTime`.
  `wetlens rain <0..1>|auto`, `wetlens` nennt die Anteile, `renderer.waterFx.rainLens 0` = aus, Szene `scenes/rainlens.json`.
* Luft der Höhlen (D-H39, `engine/render/CaveGlow.*`, `glow.comp`, `caveair.glsl`, Bindungen 41/42): Lichtgitter 80 × 40 × 80 Zellen zu 1,6 m, darin breitet sich das Licht aller leuchtenden Kästen durch
  offene Luft aus; `volumetric.comp` zeigt es im Dunst. Dichte und Farbe je Untergrundbiom in `caves.json` → `air`. `renderer.caveAir.haze` (0 = aus), `glow`, `limit`; Szene `scenes/cave_air.json` mit `scenes/headless_mines.json`.
* Höhlenbäche (D-H40, `engine/world/CaveBrooks.cpp`, `caves.json` → `genesis.flow`): `caveCurrentAt(p)` in m/s für Bäche der Gänge und Flüsse der Schluchten (`caveBrooksNear`, `caveFlow`). Unter Tage
  füllt sie die Karte der Strömung (D-W52, `RiverFlow`, `riverFace`), zieht den Spieler und plätschert (`WaterFlowSounds`, `sounds.json` → `water.caveReach|caveGain`). `current.look|pull` (0 = aus),
  Werkzeug `docs/history/caves/tools/brookcheck.cpp`, Szene `scenes/cave_brooks.json` mit `scenes/headless_mines.json`.
* Höhlenlicht (D-R16): Unter Tage steigt die Grenze der Augenanpassung mit dem Bildanteil, den mehr als die Laterne
  beleuchtet (`E.litShare` aus `exposure.comp`, `renderer.autoExposure.litShare`/`darkMax`); leuchtende Flüssigkeiten (Lava) sind
  optisch fest (`opticalFlags`). `stats` zeigt die Werte, `fill x y z r material` setzt Testlicht.
  Laterne am Tag: unter 3 m Tiefe oder wo kaum eine Richtung ins Freie führt (`game/Daylight.*`, `render.lanternDaylight`, D-H16).
* Debug-Ansichten (F3 / `--debug-view`): 1 Normalen, 2 LOD, 3 Schritte, 4 Sonne, 5 Licht (akkumuliert, ohne
  Albedo), 6 AO, 7 Laterne, 8 Wind.

### Atmosphäre & Wetter (D-W1–D-W3)

* `AtmosphereState` (engine/world/Atmosphere.hpp) ist die **einzige Quelle** für Dunst, Bodennebel, Wolken, Wind,
  Niederschlag, Nässe, Schneedecke, Gewitter. Nur Floats/Farben → lineare Überblendung. Voreinstellungen und
  Tagesablauf in `assets/weather.json`; Quelle nach Vorrang: Regler (F1) → feste Voreinstellung (F1, `--weather`) →
  Tagesablauf; später setzt ein Wettersystem/die Makrosimulation `WeatherController::setTarget`.
  Jedes Feld ist auch Konsolenvariable `weather.<feld>` (setzen = manuelles Wetter, ohne Überblendung), z. B.
  `--exec "set weather.cloudCover 0.6"`.
* Licht und Himmelsfarben werden **nicht** im Zustand gespeichert, sondern aus Tageszeit + Atmosphäre berechnet
  (render/Sky, `assets/atmosphere.json`): Sonnen-/Mondlicht = Beleuchtungsstärke × Transmission (CPU, gleiche
  Formel wie die LUT), Himmel aus Transmittance- und Sky-View-LUT (Hillaire 2020). Keine festen Himmels- oder
  Nebelfarben im Renderer; `Frame.skyHorizon.rgb` ist unbenutzt (Layout bleibt).
* Sonnenbahn (D-W14): Sonne/Mond nach Breitengrad (`atmosphere.json` → `sunPath`), Jahresphase aus dem Kalender der
  Wettersimulation und Uhrzeit (`Sky::sunDirection`); `weather` druckt Auf-/Untergang und Mittagshöhe.
* `U.sunDir`/`U.sunColor` = Hauptlicht (Sonne, nachts der Mond), inklusive Transmission, ohne Wolken. Wolkenschatten
  multipliziert `sunShadow()` (trace.glsl) pro Punkt.
* Volumetrische Wolken (D-W12, `shaders/clouds.comp`, Binding 27): Richtungskarte der ganzen Kugel um die Kamera
  (1536 × 768, Ping-Pong; untere Hälfte unter der Basis leer, D-W21), je Bild mit Drift und Kamera verschoben (`clouds_advect.comp`), 1/16 der Texel neu
  marschiert und überblendet; `skyColor` liest sie für alle Himmelsstrahlen.
  Dichte = Bedeckungskarte (`cloudCoverage`) × Höhenprofil (Kumulus/Stratus) − 3D-Rauschen; Licht mit Strahl zur
  Sonne, Mehrfachstreu-Oktaven und diffusem Streulicht (`clouds.diffuse`, 0 = aus, D-W22). Parameter `atmosphere.json` → `cloudVolume`, live `clouds.*`; `clouds.steps 0`
  = alte flache Schicht. Von unten, aus der Schicht und von oben (Wolkenmeer, D-W21, `cloudSegment`); Wolken vor
  Bodentreffern im Composite (`applyCloudsToSurface`: Gipfel in Wolken, Täler unter der Decke), Dunst der Himmelspixel
  unter dem Horizont bis zur Schicht (`skyHazeDistance`).
* `gAlbedo.w`: Abstand in Ebene-0-Voxeln, −2 = Himmel (wird bis `A.hazeTint.w` Meter vernebelt), −1 = kein Nebel.
* Niederschlag (D-W5, `shaders/weather.glsl`): Niederschlagskarte von oben (Binding 21, Unterseite des ersten festen
  Hindernisses + Pflanzendecke) → nasse/verschneite Oberflächen in `shadeHit` und im Abprall, Regen-/Schneepartikel
  am Ende von `taa.comp` (nicht in der History). Regenringe auf Wasser/Pfützen (Normale) und Spritzer (nach dem TAA)
  aus einem gemeinsamen Tropfenraster, `precipitation.ripples`/`splash` (D-W11). Parameter `assets/atmosphere.json` → `precipitation`;
  `--features-off weather` schaltet alles ab.
* Blitze (D-W6): `Sky` legt Einschläge um den Spieler (`Sky::strike()`), Kanal in `skyColor`, Blitzlicht in
  `shadeHit`, Donner mit Entfernung/Richtung über `WeatherEnvironment`. Test: `--exec "strike 800 0 hold"`.
  Einschlagpunkt (D-W35, `engine/world/StrikeSite.*`): höchster Gipfel, Baum oder Turm, vorab per Job gesucht; `strike last` nennt ihn.
* Hagel (D-W35, `shaders/hail.glsl`, `hailGround` in weather.glsl): Felder `hail` (Luft) und `hailCover` (Körner am Boden), kurze Schübe in
  Gewittern der warmen Jahreszeit (`WeatherSim`), Klang `rain.hail`. Test: `--weather hail`; `--weather-test` druckt Hageltage. Neue
  Niederschlagsteilchen: `Falling` + `particleField` (weather.glsl).
* Wind (D-W7): `WindField::at` (CPU, `engine/world/Wind.*`, über `Sky::wind()`) und `windAt` (weather.glsl) liefern
  dasselbe Windfeld mit ziehenden Böen; Debug-Ansicht 8, Befehl `wind [x z]`, Parameter `atmosphere.json` → `wind`.
  Gelände (D-W34, `engine/world/TerrainWind.*`): Grate schneller, Lee ruhig, Täler lenken; `mean()` = Region, `localMean(p)` =
  am Ort (`windMeanAt` im Shader), `wind.terrain 0` = aus. Schneetreiben am Boden `shaders/snowdrift.glsl`, `wind.snowDrift`; Test:
  `--pos -1060,504.9,1060 --look -70,-7 --hour 17.5`, `weather.snowDepth 0.2`, `weather.windSpeed 15`, `weather.temperature -5`.
* Fallende Blätter (D-W36, `shaders/leaves.glsl`, `atmosphere.json` → `leafFall`): im Herbst (Phänologie) und bei Sturm, nur unter und hinter
  Laubkronen; die Kronenkarte (D-R15) trägt dafür auch die Höhe der Krone (`crownOver`). `wind.leaves`, `wind.leavesGround` (0 = aus).
  Test: `renderer.phenology 2`, `weather day 32`, `--pos -211,320.5,-80 --look 0,-24`, `weather.windSpeed 13`.
* Frühling (D-W37): Materialfeld `blossom` (Farbe, Anteil Blattvoxel, Anteil Pflanzen) färbt Laub in der Blüte (`blossomAt` in
  `seasoncolor.glsl`), Baumart `cherry` an Waldrändern und auf Wiesen; Blütenblätter im Gitter der Blätter, Schirmchen und Pollen in
  `shaders/springair.glsl`, `atmosphere.json` → `spring`, `spring.petals|seeds|pollen` (0 = aus). Test: `renderer.phenology 2`, `weather day 14`
  (Schirmchen Tag 17), `--pos -399,353.8,-1324 --look 0,12`.
* Sommerhitze (D-W38, `engine/world/Heat.*`, `shaders/heat.glsl`, `weather.json` → `heat`): ab 27 °C bei Sonne und wenig Wind Luftflimmern
  (`taa.comp`, versetzte History), Hitzedunst, Staubwirbel über losem Boden (`Game::dustSoil`, Composite); `heat.shimmer|haze|devils` (0 = aus).
  Test: `--pos 44000,311.6,418000 --look 160,-3 --hour 13`, `weather.temperature 36`, `weather.windSpeed 1.5`, `heat devil 20 157 hold`.
* Nach dem Regen (D-W39, `engine/world/AfterRain.*`, `shaders/afterrain.glsl`, `weather.json` → `afterRain`): Tropfen aus Kronen und von
  Dachkanten, Dampf in der Sonne, fleckweises Trocknen (`dryingOrder`), feuchter Waldboden. Die Niederschlagskarte trägt in `w` Höhe und Art
  der obersten Fläche (`precipTop`, `precipKind`). `afterrain.drops|steam|drying` (0 = aus). Test: `--pos -636,350.9,-1360 --look 60,-4 --hour 7.5`,
  `weather clear`, `weather.wetness 1`, `weather.windSpeed 1`, `afterrain 1 1`.
* Seegang (D-W40, `engine/world/Waves.*`, `shaders/waves.glsl`, `weather.json` → `waves`): Wellen, Rauheit und Schaumkronen auf offenem Wasser aus
  örtlichem Wind und freier Wasserstrecke (`U.waveFetch`); nur Normale und Farbe, die Fläche bleibt eben. Wer Wasser spiegeln lässt, nimmt `waterFace`
  + `waterMirror`/`waterFresnel`. `waves [x z]`, `waves.strength|foam` (0 = aus). Test: `--pos 14900,5,9000 --look 90,-8 --hour 8.5 --fly`,
  `weather.windDir 60`, `weather.windSpeed 3|10|19`.
* Nachthimmel (D-W41, `engine/world/NightSky.*`, `shaders/nightsky.glsl`, `atmosphere.json` → `nightSky`): Sterne, Milchstraße, Mondphase nach dem
  Kalender (9 Tage; in Skripten fest), Sternschnuppen und Ströme, Sternenlicht am Boden. `night [meteor [hold]]`, `sky.moonPhase` (−1 = Kalender),
  `sky.milkyWay|starlight|meteors`. Test: `--pos 14900,5,9000 --look 180,14 --hour 23.5 --fly`, `sky.moonPhase 0`, `weather.windSpeed 0.1`,
  `render.lanternAuto 0`.
* Sandstürme (D-W42, `engine/world/SandStorm.*`, `shaders/sandstorm.glsl` = Medium, `sandwall.glsl` = Bild, `weather.json` → `sandstorm`): nur in
  trockenen, warmen Gegenden (Niederschlag / Trockengrenze < 0,85) mit losem Boden; Staubwand zieht mit dem Wind heran, `cloudShadow` und `skyColor`
  enthalten ihren Schatten und ihr Licht, `WeatherController::setSandStorm` den Sturmwind. `sandstorm [m [hold]] | end`, `sandstorm.strength|perDay|drift`.
  Test: `--pos 44000,311.6,418000 --look 160,8 --hour 10`, `set weather.windDir 340`, `sandstorm 1800 hold` (Wand), `-900 hold` (mittendrin), `-5000 hold` (danach).
* Wirbelstürme und Wasserhosen (D-W43, `engine/world/Tornado.*`, `shaders/tornado.glsl`, `weather.json` → `tornado`): sehr selten in schweren Gewittern über
  Land, öfter als Wasserhose unter Schauern über Meer und großen Seen; der Wind dreht sich darum (`WindField::Vortex` = `twisterWind` in weather.glsl); Schneisen im Wald: D-W60.
  `tornado [m [richtung]] [hold] | end`, `tornado.strength|perStormHour|spoutsPerHour`. Test: `--weather storm --pos 650,362,-315 --look 100,6 --hour 15`,
  `tornado 300 100 hold`; am Meer `--pos 14900,6,9000 --look 90,8`, `weather showers`, `tornado 600 90 hold`.
* Wetter am Körper (D-W44, `engine/world/BodyClimate.*`, `game/BodyWeather.cpp`, `weather.json` → `body`): Wärmebilanz und Nässe des Spielers aus Luft, Wind, Regen,
  Sonne, Wasser, Lava und Schutz am Ort; misst nur im Überleben, die Folgen baut player (Plan `docs/ideas/ueberleben.md`). `body [reset | wet <0..1>]`,
  `body.climate|speed`. Test: `set player.mode survival`, `weather rain`, `waitframes 60`, `body`.
* Meereis (D-W45, `engine/world/SeaIce.*`, `shaders/seaice.glsl`, `weather.json` → `seaIce`): eigener Zustand neben dem Eis der Seen, Eisrand aus dem Klima
  ringsum; Schollen sind eine Funktion der Voxelspalte, gleich auf CPU und GPU (`SeaIceField::floe` = `seaFloe`). Meer = `water_flow` auf Meereshöhe
  (`isSea`). Muster (D-W46): Platten bis 150 m zerbrechen stufenweise, dazwischen lose Schollen und Trümmer. Shader lesen es einmal je Bildpunkt mit `readSea`. Test: `--pos 25850,8,-198570 --look 300,-12`, `weather.seaIce 0.6`,
  `weather.seaIceOpen 0.35`, `weather.temperature -8`; Szene `scenes/sea_ice.json`.
* Interaktion (D-W8): Körper am Boden (`CharacterBody`) drücken Pflanzen weg; Karte `interaction.comp` (Binding 26),
  Leser `interactionAt(worldM)` → xy Auslenkung (m), z niedergetreten; in Debug-Ansicht 8 grün/weiß.
* Wettersimulation (D-W9, `engine/world/WeatherSim.*`, `weather.json` → `simulation`): Jahreszeiten, Wetterlagen,
  Temperatur/Feuchte, Nässe/Schnee über die Zeit, Schneegrenze. Im Spiel Standard, in Skripten/Screenshots der
  Tagesablauf (außer `--weather sim`). Test ohne GPU: `--weather-test 40 --weather-day 0`; Befehl `weather`;
  Regler „Jahrestag“ im F1-Fenster (Wetter, Sonne, Vegetation, Farben springen auf den Tag).
  Klima am Ort (D-W19): Mittel, Jahresgang, Niederschlag und Breite aus `climateAt` der Planetenkarte am Spieler (neu
  nach `climate.updateKm`), Höhen ab der Bezugshöhe der Klimazelle, 6,5 °C je km; Wetterlagen nach Niederschlag (`wet`),
  Tropen mit Regen-/Trockenzeit, Südhalbkugel um ein halbes Jahr versetzt, Sonne nach Breite, Fronten nach Windgürtel.
  `--weather-test … --pos x,y,z` testet einen Ort der Karte, `--weather-day n` setzt auch im Spiel den ersten Tag.
  Regenzeiten, Monsun (`engine/world/Monsoon.*`, aus Meer/Land der Planetenkarte), Tagesgang nach Trockenheit, Meer und
  Sonnenstand, Nachmittagsschauer (D-W30, `simulation.climate`); Monsunküste zum Testen: `--pos 316000,25,588000`.
* Fronten (D-W13): Wetterlagen ziehen mit `simulation.fronts` über die Karte (Zeitachse je Ort verschoben);
  `frontProfile` (64 × 1 km um den Spieler) → Atmosphären-Block → Wolken nehmen Bedeckung/Typ vom Ort
  (`frontCloudsAt`); Kaltfronten mit Wolkenwand, Warmfronten mit Zirren voraus (`"front"` je Wetterlage, D-W18).
  Test: `front test <km>`, `weather` druckt das Profil. Regenschleier unter Schauern
  (`applyRainShafts` im Composite, `precipitation.shafts`, D-W15; neutral und nach Regenstärke D-W16).
* Gelände und Wetter (D-W23, `engine/world/Orography.*`, `weather.json` → `orography`): Auftrieb = Geländehöhe minus
  mittlere Höhe windaufwärts (64 × 64 km um den Spieler, 1-km-Zellen, Grobgelände `WorldGenerator::broadHeights`) →
  Stau- und Gipfelwolken, mehr Regen im Luv, Aufheiterung und Wärme im Lee. GPU: `orographicLift` in
  `frontCloudsAt`/`frontMoreAt` (aus, wenn die Umgebung flach ist); CPU: `WeatherController::state()` gilt am Ort,
  `base()` für die Region. Bei manuellem Wetter aus. Test ohne GPU: `--orography karte.bmp --pos x,0,z [--weather name]`;
  Befehl `lift [x z]`, Variablen `orography.*`.
* Bergwolken (D-W31, `engine/world/MountainClouds.*`, `shaders/mountainclouds.glsl`, `weather.json` → `mountainClouds`): Fahnenwolken
  im Lee steiler Gipfel (Wind, feuchte Luft), Wolkenbänder an Hängen (nass, ruhig), im Composite bis zur Oberfläche marschiert.
  Test: `--pos -356082,3140,264192 --look 16,40 --fly --weather sim`, `lift` listet Gipfel, `clouds.banners`/`clouds.bands` (0 = aus).
* Talnebel (D-W24, `engine/world/ValleyFog.*`): Höhe der Nebeloberfläche je Tal (64 × 64 × 64 m um den Spieler, Talboden +
  Tiefe nach Relief und `fogValley`), Leser `fogTopAt(xz)` (atmosphere.glsl); entsteht in klaren, ruhigen Nächten und
  löst sich nach Sonnenaufgang auf. `fog.valleys 0` = alte waagerechte Schicht. Dunst zählt ab `hazeBase()` (Region).
* Stimmung je Ort (D-W32, `engine/world/PlaceMood.*`, `shaders/placemood.glsl`, `weather.json` → `placeMood`): Nebelschleier über nassem
  Boden (`FogSurface`, 32 m, im Platz der Talnebelkarte), Dunst unter Kronen (Lichtstrahlen), Tau, Glühwürmchen; Befehl `mood`,
  Variablen `mood.mist|shafts|dew|fireflies`. Test: Bookmark `erlenbach`, 6:30 oder 22:30 Uhr, wenig Wind; nach `set` `waitframes 40`.
  Leuchtpilze (D-W33): `materials.json` → `nightGlow` (Emission nur nachts, `GpuWorld::setGlow`), Struktur `mushrooms_foxfire` als
  Begleiter an Totholz, `mood.mushrooms`. Test: `--pos -147.5,319.7,-225.5 --look 45,-20 --hour 23` (Bookmark `leuchtpilze`), Laterne aus: `render.lanternAuto 0`.
* Eis und Raureif (D-W25, `engine/world/Frost.hpp`, `shaders/ice.glsl`, `weather.json` → `simulation.ice`): Eisdicke je
  Höhenstufe auf der Wasseroberfläche (Zustand, keine Voxeländerung), trägt ab 6 cm (`World::blocks`/`isIce`). Wasser hat
  drei Materialien (`water` stehend, `water_flow`, `water_warm`; Feld `"freeze"`) → auf Wasser mit `isWater` prüfen (`isLiquid` gilt auch für Lava, D-H10).
  Test: `--weather frost`, `set weather.ice 0.2`, `set weather.frost 1`; `--weather-test` druckt Eis und Reif je Tag.
  Eiszapfen (D-W26, `shaders/icicles.glsl`): `structures.json` → `"icicles"` legt Plätze unter Traufen und Überhänge
  (Material `icicle`, sonst Luft); sichtbar nur in Ebene 0, Länge `weather.icicles`.
* Polarlicht (D-W27, `engine/world/Aurora.*`, `shaders/aurora.glsl`, `atmosphere.json` → `aurora`): Ring um den Pol, Stärke
  aus der Spielzeit. Test: `set sky.latitude 68`, `set sky.aurora 0.6`, nachts nach Norden (−z) sehen.
* Regenbogen und Lichtringe (D-W28, `shaders/optics.glsl`, `atmosphere.json` → `optics`): `applyRainbow` im Composite (besonnter
  Regen gegenüber der Sonne, `--weather showers`, nachmittags nach Osten), Halo in `cirrusLayer` (`weather.cloudCirrus 1`).
* Geräusche und Eis (D-W29): `World::iceThickness(material, y)` dämpft Wellen und Fließgeräusche; `ice.crack`/`ice.break` am
  Spieler (`PlayerAudio::iceStep`), `ice.boom` vom See (`WaterFlowSounds::updateIce`). Test: `--audio-test … --weather frost`.
* Phänologie (D-W17, `engine/world/Phenology.*`, `weather.json` → `simulation.phenology`): Laub, Herbstfärbung, Blüte,
  braunes Gras, Laubstreu als reine Funktion aus Jahreskurve der Temperatur, Höhe und Trockenheit (Gradtage);
  8 Höhenstufen im Atmosphären-Block, Leser `phenologyAt(höhe, streuung, …)` (atmosphere.glsl), CPU `WeatherSim::phenology`.
  Klima und Jahreszeit vom Ort (D-W20): Mittel/Jahresgang aus `setClimate`, Südhalbkugel versetzt, ohne Winter immergrün.
  Befehl `phenology [höhe]`, Zeitpunkt mit `weather day <n>`; `--weather-test` druckt die Werte.
* Schnee (D-W10): `snowDepth` (m) aus der Simulation, Spuren im Kanal w der Interaktionskarte (+ CPU-Zwilling
  `Sky::snowDepthAt` für die Physik), Leser `snowDepthAt(worldM)`; tiefer Schnee bremst (`Locomotion::groundSpeed`).
* Schneeverwehungen (D-W48, `engine/world/SnowDrift.*` = `shaders/snow_drift.comp`, Karte Binding 36, Leser `driftedDepth` in `snowdrifts.glsl`): `driftX`/`driftZ` =
  Wind, der den Schnee der letzten Tage formte (Länge 0–1, `WeatherSim`), daraus Wehen hinter Hindernissen, Mulden am Fuß, blanke Kuppen, Rippeln; nur im
  Schnee-Höhenfeld. `wind.snowDrifts 0` = aus. Test: `--pos -636,350.9,-1360 --look 20,-6 --hour 15.5`, `weather.snowDepth 0.3`, `weather.snowCover 1`,
  `weather.temperature -6`, `weather.driftX 0.9`, `waitframes 120`.
* Schnee auf Ästen (D-W49, `shaders/treesnow.glsl`, `snowslide.glsl`): Feld `treeSnow` (0–1, `WeatherSim`), Leser `treeSnowAt` (weather.glsl); Rinden brauchen in `materials.json`
  `"bark": true`. Schneewolken aus den Kronen nach dem TAA. `snow.trees|slides` (0 = aus). Test: `--pos -703.7,366.1,-3559.1 --look 126,-2`, `renderer.phenology 2`,
  `weather day 38`, `weather clear`, `weather.snowDepth 0.3`, `weather.snowCover 1`, `weather.treeSnow 1`, `weather.temperature -6`, `waitframes 140`.
* Lawinen (D-W50, `engine/world/Avalanche.*`, `game/AvalancheGame.cpp`, `shaders/avalanche.glsl`, `weather.json` → `avalanche`): Job sucht einen steilen, waldfreien Hang, Bahn = 32 Knoten mit
  Ankunftszeit, alles andere folgt aus dem Alter (Wolke im Composite, Spuren `avalancheAlbedo`, Schneehaufen im Schnee-Höhenfeld). Im Überleben reißt sie mit (`gripAt`) und verletzt
  (`survival.json`). `avalanche [now | hold <s> | end]`, `avalanche.strength|perHour`. Test: `--pos -69558.1,2874.8,-319626.1 --look -119,3 --hour 10`, `weather clear`,
  `weather.snowDepth 0.4`, `weather.snowCover 1`, `weather.temperature -6`, `avalanche hold 25`, `waitframes 60`; Szene `scenes/avalanche.json`, weitere Plätze `docs/history/weather/tools/avalanches.cpp`.
* Hochwasser und Niedrigwasser (D-W51, `engine/world/WaterStage.hpp`, `HydrologyStage.cpp`, `weather.json` → `simulation.rivers`): Pegel als eine Zahl am Generator
  (`setWaterStage(stage, mark)`, `World::waterMoved` erzeugt betroffene Chunks neu), Felder `weather.waterStage` (m, −0,9 … 2) und `weather.waterMark` (Schlamm der letzten Flut).
  `climateAt`/`waterAt` nennen den Wasserspiegel von jetzt, `surfaceAt` und die Karte den gewöhnlichen. In Skripten 0. Prüfung `docs/history/weather/tools/stagetest.cpp`, Szene `scenes/flood.json`.
* Strömung (D-W52, `engine/world/RiverCurrent.cpp`, `RiverFlow.*`, `game/RiverGame.cpp`, `RiverDrift.*`, `shaders/riverflow.glsl`, `weather.json` → `currents`): `WorldGenerator::currentAt(x, z)` in m/s mit dem
  Pegel von jetzt; zieht den Spieler (`Locomotion::current`), trägt Treibgut (Voxel-Instanzen) und zeigt sich auf der Fläche (Karte Bindung 39, `waterFace`). `current [x z]`, `drift now|end` (Skripte haben sonst
  kein Treibgut), `current.pull|look|drift` (0 = aus). Prüfung `docs/history/weather/tools/currents.cpp`, Szene `scenes/current.json`.
* Vorhersage (D-W53, `engine/world/WeatherForecast.*`, `shaders/farstorm.glsl`, `game/BarometerGame.cpp`, `weather.json` → `simulation.signs`): `WeatherSim::outlook()` = was in 24 h kommt (exakt, für Tiere, Klang, Fraktionen),
  Felder `weather.pressure|pressureTrend|flowersShut`, Material `"closes": true` = Blüte schließt sich; Wetterleuchten ferner Gewitter (`sky.sheetLightning`), Wetterglas zum Bauen (`survival.json` → `barometer`).
  `forecast [flash <km> [richtung] [hold]]`, `barometer [build | read]`. Neue Voreinstellungen brauchen ein `pressure`. Szene `scenes/forecast.json`; `--weather-test` druckt Druck und Aussicht je Tag.
* Hurrikane (D-W54, `engine/world/Hurricane.*`, `game/HurricaneGame.cpp`, `shaders/hurricane.glsl` = Wolken je Ort, `eyewall.glsl` = Wand um das Auge, `weather.json` → `hurricanes`): Zugbahnen als reine Funktion der Zeit über
  der Planetenkarte; `Hurricanes::shape` und `hurricaneShape` im Shader gemeinsam ändern. In der Simulation wirkt er über `WeatherSim::airHere`, bei anderem Wetter nur ein gesetzter. `hurricane [<km> [richtung] [staerke] [hold] | end | list]`,
  `hurricane.strength|push`. Test: `--pos 94000,11,496720 --look 42,3 --hour 15`, `weather clear`, `hurricane 23 90 1 hold` (Augenwand), `3 90 1 hold` (Auge); Szene `scenes/hurricane.json`, Bahnen `docs/history/weather/tools/hurricanes.cpp`.
* Sturmflut (D-W55, `WaterStage.hpp` → `WaterState`, `Hydrology::buildSurge`, `Hurricanes::surge`, `weather.json` → `hurricanes.surge`): Das Meer steht um `WorldGenerator::seaRise()` höher (bis 4,5 m, `seaNow()` = Spiegel
  von jetzt in Voxeln; `seaLevelVoxels()` bleibt der normale). Je Zelle steht in der Hydrologie, ab welcher Höhe das Meer sie über den niedrigsten Weg erreicht (Dünen halten es auf). Felder `weather.seaRise|seaMark` (m,
  Sand der letzten Flut), in Skripten 0; `World::waterMoved` erzeugt nur betroffene Chunks neu. Wer in Meereshöhlen Luft über dem Spiegel zeichnet, nimmt `seaNow()`. Prüfung `stagetest seacheck|seafollow`, Szene `scenes/surge.json`.
* Ebbe und Flut (D-W56, `engine/world/Tide.*`, `game/TideGame.cpp`, `WaterStage::ebb`, `weather.json` → `tides`): `Tides::at(ort, stunde, mond)` in m, zweimal je Mondtag, Springflut bei Voll- und Neumond; addiert sich zur Sturmflut in
  `seaRise()` (−1,8 … 4,5 m). Gewässer knapp über dem Meer sinken nach ihrer Höhe mit. Wer den Wasserspiegel einer Spalte braucht, nimmt `waterNow(col, ci)`. Freigelegter Grund ist nass (`A.tide`, `surfaceWeather`). In Skripten aus:
  `tide [<m> | auto | off]`, `tide.strength 0` = keine. Prüfung `stagetest seacheck … -0.5 -1.8`, Gezeitentafel `docs/history/weather/tools/tides.cpp`, Szene `scenes/tides.json`.
* Finsternisse (D-W57, `NightSkyParams::moon|eclipseAt`, `Sky::eclipse`, `nightsky.glsl` → `corona`, `eclipseDusk`, `atmosphere.json` → `nightSky.eclipses`): fester Kalender, etwa eine totale Sonnen- und Mondfinsternis je Spieljahr. `A.sunIlluminance` ist
  dann schon abgedunkelt, `A.eclipse` trägt freien Anteil, Totalität, Erdschatten. Wer Tageslicht für Augen oder Tiere braucht, nimmt `SkyLight::day * seen`. `eclipse` listet die nächsten, `eclipse solar|lunar [stunden] [hold] | end` zeigt eine;
  im Kalender prüfen: `renderer.phenology 2`, `weather day 26`, `time 12.5`. Szene `scenes/eclipse.json`.
* Sturmschäden (D-W58, `engine/world/Windthrow.*`, `StormWatch.*`, `game/StormGame.cpp`, `worldgen.json` → `windthrow`, `weather.json` → `stormDamage`): `WorldGenerator::setStorm` trägt die Schläge der letzten Stürme, daraus folgt je Baum, ob er
  liegt, gebrochen ist oder einen Ast verlor (Ebenen 0–3); `World::remake` erzeugt die Chunks aus `stormChanges` neu. Wer Bäume je Spalte liest (`collectPlants`), bekommt sie ohne Sturm; `stormWrecksNear` listet die Schäden. In Skripten nur mit
  `stormdamage [<staerke> [windrichtung] [alter] | clear]`. Prüfung `docs/history/weather/tools/stormview.cpp` (`check`: 0 MISSED), `stormdays.cpp`, Szene `scenes/storm_damage.json`.
* Bäume stürzen sichtbar um (D-W59, `engine/world/TreeFall.*`, `WorldGenerator::nextTreeFall`, `game/TreeFalls.hpp`, `TreeFallGame.cpp`, `weather.json` → `stormDamage.topple`): im schweren Sturm fällt ab und zu ein verschonter Baum in der Nähe als Voxel-Instanz,
  `StormBlow::loose` merkt „im Fallen“ und „gefallen“. Wechselnde Modelle: `Renderer::setReservedModels`. `stormdamage topple [hold <s>]`, `stormdamage fall`, `stormdamage.topple` (0 = nie). Prüfung `docs/history/weather/tools/treefall.cpp`, Szene `scenes/tree_fall.json`.
* Schneisen der Wirbelstürme (D-W60, `StormBlow::track`, `StormWatch::whirl`, `weather.json` → `stormDamage.lane*`): Die Bahn wächst mit dem Tornado, `pullAt` gibt Kraft und Windrichtung je Baum; `StormDamage::sameNear` lässt unveränderte Kacheln in Ruhe. Der neueste Schlag
  eines gewöhnlichen Sturms ist `StormDamage::gale()`, nicht `blows.back()`. `stormdamage lane [entfernung_m [richtung_grad]]`, `tornado.lane 0` = aus. Prüfung `docs/history/weather/tools/lanefollow.cpp`, Szene `scenes/tornado_lane.json`.
* Bäume kippen am Wirbelsturm sichtbar um (D-W61, `WorldGenerator::laneTreeFalls`, `Game::seekLaneFalls`, `weather.json` → `stormDamage.topple.lane`, 0 = aus): bis zu 10 je Schritt der Schneise, der Rest liegt sofort. `StormBlow::growing` = vor dem Trichter steht noch alles; wechselnde Modelle je
  Bereich: `Renderer::reserveVoxelModels` gibt ihn zurück, `setReservedModels(bereich, …)` füllt ihn; `World::stormSettled(kasten)` = Welt zeigt dort den neuen Stand.
* Der Wald wächst nach (D-W62, `WorldGenerator::regrow`, `worldgen.json` → `windthrow.regrowth`, `weather.json` → `stormDamage.grow`): `StormBlow::age` 3–8 = Holz vermodert, Kräuter, Sämlinge, junge Bäume (gröbere Modellstufen der alten, `Windfall::Grown`). Neue Baumarten brauchen nichts weiter.
  `stormdamage <staerke> <richtung> <alter>`, `stormdamage lane 100 90 <alter>`. Szene `scenes/regrowth.json`.

### ECS

EnTT für Entitäten (Spieler, Tiere; später NPCs, Projektile). Der Spieler schreibt `Locomotion`, Tiere ebenso über
ihre Utility-AI (`assets/creatures.json`); `updateMovement` bewegt alle Körper (D-C1). Tiermodelle haben eigene
Voxelgröße und Palette (D-C2); die Palettenfarben werden beim Laden zu Materialien, gezeichnet als Voxel-Instanzen (D-R3). Voxel und die spätere Makro-Simulation
haben eigene, spezialisierte Datenstrukturen – nicht ins ECS zwängen.

## Bauen & Testen

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

Neue `.cpp`/`.comp`-Dateien werden per Glob gefunden → nach dem Anlegen neu konfigurieren.

Headless-Test ohne GPU (Linux, Mesa lavapipe + Xvfb; Pakete: `mesa-vulkan-drivers glslc xvfb imagemagick`):

```bash
xvfb-run -a ./build/voxelgame --settings scenes/headless.json --size 640,360 --screenshot shot.bmp --bookmark dorf
```

`small.json` z. B. `{"world":{"levels":4,"grid":[16,8,16]},"renderer":{"brickBudgetMB":256,"vsync":false}}`.
lavapipe begrenzt einen Speicherpuffer auf 128 MB; der Brick-Pool wird deshalb auf mehrere Puffer verteilt, die
Standardwelt (`{"renderer":{"vsync":false}}`) läuft damit auch auf lavapipe (16 GB RAM im Container).
**Vor jeder Erfolgsmeldung im echten Renderer prüfen**, nicht nur mit Messwerkzeugen: Bildserie beim Gehen
(`--walk --move-realtime --move 4.3,0,0 --move-frames 120 --capture-every 2`, Log nennt Position und Belichtung
je Bild), LOD-Ansicht `--debug-view 2` mit `renderer.taa=false` für deterministische Geometrievergleiche.
Für reproduzierbare Szenen und Vergleiche `scenes/headless.json` (kleineres Gitter, schneller). In Skripten/Szenen/
`--screenshot` ist die Wolkenanimation fest (`render.animTime 0`); `waitload` wartet wie `--screenshot` auf die
Lichtakkumulation. `stats` zeigt Welt- und GPU-Speicher.
`./build/voxelgame --map map.bmp --find-caves` prüft die Weltgenerierung in < 2 s ohne GPU.
`./build/voxelgame --creature-catalog dir` rendert alle Tiervarianten und Posen (CPU, ≈ 2 s);
`--creature-test 30 [--approach roe_deer --gait sneak]` prüft das Verhalten ohne GPU (sucht Wald am Teich, loggt je Sekunde).
`./build/voxelgame --player-catalog dir` rendert den Spielerkörper in allen Posen, die Gegenstände und Ego-Ansichten
(CPU) und prüft, dass das Ego-Auge nicht in Körper oder Werkzeug steckt; `--camera-log cam.csv` schreibt die Kamera je Bild (Wippen, Neigung, Sichtfeld, Landestoß),
`python3 scripts/plot_camera.py cam.csv kurven.ppm` zeichnet die Kurven; `--third-person` zeigt die Figur.
Benutzbare Objekte: `usable test` stellt eine Testtruhe hin, `interact [list]` benutzt bzw. listet (mit `--ui` im Bild);
`menu [n]` wählt im offenen Menü, `give`/`inventory` für das Inventar; Abbauen im Überleben: `set player.mode survival`,
`mine <s>`, `place [n]`, `hotbar [n]`; Aktionen halten: `hold <aktion> <s>` (`look`/`tp` schalten Fliegen ein → `set player.flying 0`). Bilder nach Aktionen per `--script` mit `screenshot … ui`.
`./build/voxelgame --catalog dir [--catalog-filter oak,fern]` rendert alle Strukturvarianten (CPU, < 5 s) nach
`dir/<id>.bmp`, mit 1,8-m-Figur als Maßstab – für Modellarbeit statt Screenshots im Spiel.
Streaming-Test: `--fly --move 0,0,40 --move-frames 60` fliegt nach dem Laden und nimmt sofort auf.
Audio ohne Gerät: `--audio-test 10 --pos x,y,z --move 1,0,0 [--gait run] --audio-out mix.wav --audio-log events.csv`
(echte Physik, Offline-Mix, Pegel und Akustik je Sekunde, `--weather` wie im Spiel; siehe `docs/SOUND.md`). Platzhalter-Klänge neu erzeugen:
`--synth-sounds assets/sounds/synth`. Neue Materialien bekommen in `materials.json` ein `"acoustic"`.
Kopfhörer-Raumklang (HRTF, D-S7): `--hrtf-test [--audio-out orbit.wav]` misst Ohrdifferenzen und Klangfarbe je Richtung
(< 2 s, Exit-Code), `--hrtf on|off|auto` bzw. `audio.hrtf` schaltet um.
Ohne GPU: `--stream-test 20 --pos x,0,z --move 4.3,0,0` geht in Echtzeit über den Boden und misst je Ebene
Umschaltungen, Lücken im Sichtbereich und GPU-Speicher (Budget nur verbucht).
Screenshots warten auf die Lichtakkumulation (`renderer.screenshotAccumulateFrames`, für schnelle Tests klein setzen).
Profiling: GPU-ms je Pass im F1-Fenster und in den Log-Zeilen von `--screenshot`/`--capture-every`;
`--features-off shadows,ao,indirect,water,temporal,exposure,volumetric,weather` schaltet Teile ab, um Kosten aufzuschlüsseln.
Wetter und Tageszeit für Testbilder: `--weather clear|hazy|morningMist|fog|overcast|rain|showers|storm|hail|snow|frost`, `--hour h`;
volumetrisches Licht `--volumetric 0-3` (aus / 4 / 8 / 16 Proben).
Mit `--validation` `renderer.stagingMB` klein setzen (z. B. 2): Die Validierung prüft Kopierregionen quadratisch
und hängt sonst beim Laden minutenlang.
Weitere Ebenen: `--map-layer height|temperature|humidity|underground|caves`, Schnitt mit `--map-depth m` oder
`--map-y m`; `--map-verify` meldet, wie gut der Höhlen-Querschnitt der Karte mit echten Chunks übereinstimmt
(Soll: > 95 % der Höhlenzellen; Rest = Deko und Rausch-Interpolation).
Konsolenbefehle beim Start: `--exec "set time.hour 18; tp Mühlbach; set caves.cheeseThreshold 0.45"`
(Ausgabe landet im Log; `pos` druckt die Startoptionen zum Wiederholen, `ui.console 1` zeigt die Konsole im
`--ui`-Screenshot). Generator-Parameter lassen sich so ohne Dateiänderung durchprobieren (`set <datei>.<pfad>`).
**Vorher-Nachher bei Änderungen am Aussehen oder an der Generierung:** vor der Änderung
`xvfb-run -a ./build/voxelgame --settings scenes/headless.json --scene scenes/overview.json --out /tmp/vorher`, danach mit
`--out /tmp/nachher`, dann `./build/voxelgame --compare /tmp/vorher /tmp/nachher --out /tmp/vergleich` und die
`*_vergleich.bmp` ansehen (eine aufgehobene Binary lädt sonst die neuen Shader: `build/shaders/` daneben kopieren; mit lavapipe ca. 6 Minuten je Lauf; zwei Läufe ohne Änderung sind nahezu gleich, < 1 % Pixel Restrauschen der temporalen Beleuchtung). Neue interessante Orte als Bookmark in
`scenes/bookmarks.json` aufnehmen (`bm add`), damit beide Seiten dieselben Stellen prüfen.
Benchmarks unter lavapipe sind nur relativ zueinander aussagekräftig; echte Zahlen liefert die RTX des Nutzers.
**Was liegt an einer Stelle?** `--exec "waitload; inspect; inspect x y z"` (Material, Biom, Wasser, Untergrundbiom,
Chunk/Brick, Zustand je LOD-Ebene) statt aus Screenshots zu raten.
**Performance untersuchen:** `--exec "waitload; profile 300"` (Text) oder `profile trace 4 t.json` und die
Trace-JSON auswerten (Ereignisse `ph:X` je Thread). Unter lavapipe steckt die GPU-Arbeit in „Render: Submit +
Present“ (CPU-Rasterizer), auf echter GPU in „Render: Warten auf GPU“. Neue teure Stellen mit
`VOX_PROFILE_SCOPE("Name")` markieren, Jobs beim `submit` mit einer Kategorie versehen.
UI im Screenshot: `--ui` (Debug-Fenster + Minimap) bzw. `--show-map` (Vollbildkarte); die Aufnahme wartet,
bis alle sichtbaren Kartenkacheln da sind. Mit lavapipe dauert ein Screenshot ca. 1–2 Minuten.

## Konventionen

* Performance zuerst: keine Allokation pro Voxel, Arbeit in Jobs, Daten zusammenhängend.
* Alles Inhaltliche gehört nach `assets/*.json`, nicht in den Code.
* Generator-Funktionen bleiben rein (keine globale Zustandsänderung), damit Chunks parallel entstehen.
* Fehlende Material- oder Strukturnamen werfen beim Laden eine Exception mit dem Namen.
* Neue Einstellungen, die man live tunen will, als Konsolenvariable in `GameCommands.cpp` registrieren
  (Namen wie in `settings.json`, z. B. `renderer.fov`).
