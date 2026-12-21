# Entscheidungen – Höhlen & Untergrund (D-H)

Kurz begründet, damit spätere Änderungen bewusst passieren. Neue Einträge **unten anhängen**, fortlaufend nummeriert.

## D-H1 – Höhlen als eigener Bereich: `Caves.cpp` und `assets/caves.json`
Höhlen und Untergrund sind ein eigener Bereich (Sitzung „Voxel: caves“, Branch `caves`, Kürzel `D-H`). Der Höhlencode
steht in `engine/world/Caves.cpp` (Member von `WorldGenerator` wie `CaveEntrances.cpp`): Laden (`loadCaves`),
Untergrundbiom (`undergroundBiome`, `undergroundBiomeAt`), Höhlenraum (`caveCarved`, `sampleCaves`) und für die
Chunk-Erzeugung `sampleCaveNoise` (Rauschgitter je Chunk), `carveCave` (je Felsvoxel) und `decorateCaves` (Wände,
Böden, Decken, Deko). `generate()` ruft diese drei nur auf; der Ablauf der Chunk-Erzeugung und `WorldGenerator.hpp`
bleiben gemeinsam mit dem Bereich Welt. Daten in `assets/caves.json`: Parameter der Höhlenschicht (`minDepth`,
`maxLevel`, `cheeseThreshold`, `tunnelWidth`), `entrances` (D-G1), `noise` (die fünf Höhlen-Rauschfelder) und
`underground` (Untergrundbiome) – vorher in `worldgen.json → caves/noise` und `biomes.json → underground`. Der
Konstruktor bekommt `caves.json` als dritten Parameter; Konsole `set caves.<pfad>`. Der Umbau ist bitgleich (Chunks auf
Ebene 0–3 an 8 Orten bis 120 m Tiefe, Punktabfragen, `--find-caves`, Karten `underground`/`caves`; Prüfprogramm
`docs/history/caves/tools/chunkhash.cpp`).
