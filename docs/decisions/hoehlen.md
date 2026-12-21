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

## D-H2 – Tiefenschichten und Großregionen im Untergrund
Der Untergrund ist nicht mehr ein Abbild der Oberfläche (zwei Rauschachsen plus Oberflächenbiom), sondern eine eigene
Welt in zwei Ebenen (Zielbild `docs/ideas/hoehlen.md`):
- **Tiefenschichten** (`caves.json → layers`): Wurzelzone (0 m), Obere Höhlen (15 m), Tiefe Hallen (60 m), Abgrund
  (150 m), Glutkern (300 m, nach unten unbegrenzt). Maßgeblich ist die Tiefe unter der Oberfläche, die Grenzen sind
  um ±12 m verwellt (Rauschen `undergroundC`). Jede Schicht verschiebt die Höhlenform (`threshold` auf
  `cheeseThreshold`, `tunnel` auf `tunnelWidth`, `large` = Anteil eines großräumigen Kavernenrauschens
  `caveCheeseLarge`, auf gleiche Streuung normiert), über 10 m weich überblendet. Ergebnis: tiefer = offener
  (Luftanteil ≈ 2 % in 8 m, 6 % in 40 m, 11 % in 100 m, 14 % in 200 m).
- **Großregionen** (`regions`): 3D-Zellen von 220 × 70 m mit je einem verschobenen Kernpunkt; der nächste Kern
  (Position um ±30 m verbogen, `undergroundA/B/C`) besitzt den Voxel. Der Hash der Region wählt das Biom nach den
  Gewichten der Schicht (`layers` je Biom); innerhalb einer Region wechselt das Biom also an Schichtgrenzen. Die
  Oberfläche wirkt nur noch nahe oben (`surfaceAffinity` als Gewichtsfaktor, abnehmend bis `affinityDepth`).
- Je Chunk werden die Regionen vorab bestimmt, die ihn besitzen können (zwei Zellringe, dann Abstandsschranke), je
  Voxel bleiben wenige Abstandsrechnungen; Punktabfragen (`sampleCaves`, Karten, Inspektor, Sound) nutzen dieselbe
  Regel und sehen dieselben Regionen. Das große Kavernenrauschen wird nur für Chunks berechnet, die tief genug reichen.
- Flüssigkeit je Biom relativ zur Mittelhöhe der Region (`liquidLevel`) statt absolut: Lavaseen in jeder Tiefe des
  Glutkerns.
- Zehn Biome: Steinhöhlen, Wurzelreich, Mooshöhlen, Eishöhlen (fast nur unter Schnee/Firn/Tundra), Tropfsteinkarst,
  Kristallgrotten, Pilzwald, Leuchtgrotten, Basalthallen, Magmatiefen; neue Materialien `root`, `glowroot`,
  `mycelium`, `glowmoss`, `flowstone`, `obsidian`, `ember_crystal` (Leuchtwurzeln/-moos und Glutkristalle emissiv – in
  Basalthallen und Magmatiefen die einzigen Lichtquellen neben der Lava).
- `inspect` zeigt die Schicht (`Probe::caveLayer`, `WorldGenerator::caveLayerAt`). Testszene `scenes/caves.json`,
  Bookmarks `kristallhoehle`, `tropfsteinhoehle`, `mooshoehle` neu gesetzt, neu `pilzwald`, `leuchtgrotte`,
  `basalthalle`, `magmatiefe`. Werkzeuge `docs/history/caves/tools/cavestats.cpp` (Anteile je Tiefe) und `cavefind.cpp`
  (Standplatz und offenste Blickrichtung je Schicht und Biom).
- Offen: Höhlen entstehen nur bis Ebene 2 (`maxLevel`), Riesenkavernen aus der Ferne brauchen gröbere Ebenen
  (Etappe 3, Formenbaukasten); Mikrobiome; Deko über Chunkgrenzen hinweg (große Pilze, Kristalle).
