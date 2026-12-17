# Übergabe: Welt, Biome, Strukturen (Branch `worldgen`)

Stand 2026-12-17, alles in `main` (bis `d8d843f`). Zuerst `CLAUDE.md`, `docs/COORDINATION.md`, Status-Issue #1 lesen.
Entscheidungen dieses Bereichs: D22–D27 (vor den Bereichskürzeln), danach D-G1, D-G2.

## Was es gibt

| Thema | Wo | Entscheidung |
|---|---|---|
| Generatoren in 0,1-m-Entwurfseinheiten, `ModelBuilder` mit Maßstab, JSON-Längen in Metern | `VoxelModel.*`, `Generators.cpp`, `structures.json` | D22 |
| Kronen aus Laubballen (3 Blatttöne), Gras aus Einzelhalmen | `Generators.cpp` (`drawLobes`), `WorldGenerator.cpp` (Gras) | D23 |
| Nadelbäume, Waldboden-Ebene `floor`, `maxSlope`, Strukturkatalog `--catalog` | `Generators.cpp`, `game/CatalogTool.cpp` | D24 |
| Knorrige Stämme als Feld (`gnarledTrunk`), Pilzarten, `nearWater` | `Generators.cpp` | D25 |
| Bodenmerkmale: Trampelpfade, alte Wege, Schlamm/Suhlen (Spaltenflags `COL_*`) | `WorldGenerator.cpp` (`groundAt`) | D26 |
| Hydrologie-Kacheln: Erosion, Seen, Flüsse, Moore, Ufer, tieferes Meer | `Hydrology.*`, `worldgen.json` → `hydrology` | D27 |
| Wasser-/Uferpflanzen (`inWater`/`onWater`, `waterDepth`, `waterBody`) | `structures.json`, `collectPlacements` | D27 |
| Höhleneingänge (Höhlenmund, Doline, Wurzelhöhle, Stollen, Meereshöhle) | `CaveEntrances.cpp`, `worldgen.json` → `caves.entrances` | D-G1 |
| Inspektor-Abfrage `probe` (auf `climateAt`/`undergroundBiomeAt` der Sound-Sitzung) | `CaveEntrances.cpp`, `WorldGenerator.hpp` | D-G2 |
| Wasserdichte Ufer (Zonen + Uferwall), Kachel-Überblendung, Moorpfützen nur auf flachem Boden | `Hydrology.cpp` (`sample`, `sampleRivers`), `compose` | D-G3 |

## Werkzeuge, die sich bewährt haben

- `--catalog <dir> [--catalog-filter a,b]`: alle Varianten auf der CPU, < 5 s, mit 1,8-m-Figur. Für Modellarbeit
  zuerst hier prüfen, dann im Spiel.
- `--map m.bmp --map-radius r --pos x,y,z`: Karte mit Pfaden/Wasser/Mooren, loggt Höhe, Wasser und die `probe`-Zeile
  an der Position. Höhleneingänge stehen als POI `cave` im Log (mit Koordinaten) – gut, um Kamerapositionen zu finden.
- Kamera für Screenshots: erst Bodenhöhe per `--map … --pos x,0,z` holen, dann `--fly --pos x,boden+1.7,z`.
  `--walk` mit hohem y landet oft auf Baumkronen.

## Fallstricke

- `hashToFloat` nutzt die **oberen 24 Bit**: mehrere Zufallswerte nur per `hashCombine(h, k)`, nie `h >> k` (D23).
- Platzierungssuchradius einer Vegetationsebene wird auf die größte Struktur angehoben (Log „maxRadius raised“).
  Große Strukturen nie in die feine Ebene `floor` (Hexenring wurde deshalb nach `small` verschoben) – sonst
  vervielfacht sich die Generierzeit.
- Pflanzen stempeln nur in Luft/Pflanzen/Flüssigkeit; Wasserpflanzen dürfen Wasser überschreiben.
- `compose()` liefert Sonderbiome (`shore`, `wetland`); `selectBiome()` nur das Klimabiom. Für Untergrund, Gras
  und Vegetation zählt das Oberflächenbiom aus `compose`.
- Hydrologie: Kachelränder werden überblendet (D-G3); ein Fluss, den nur eine Kachel kennt, läuft im Band schmal aus.
  Erste 16 Kacheln kosten beim Start ~0,35 s je Kachel.
- Wasser nie spaltenweise ohne Zone setzen (D-G3): jede neue Wasserquelle braucht einen stetigen Spiegel und einen
  Uferwall bzw. darf nur dort entstehen, wo kein Nachbar tiefer liegt – sonst sieht man unter die Wasserfläche.
- Die Tools-Sitzung spiegelt `surfaceAt`/`buildColumn` in `sampleSurfaceGrid`/`sampleCaves` (Karte). Bei Änderungen
  an Oberflächenregeln oder Höhlen dort Bescheid geben.
- Materialien nur **am Ende** von `materials.json` anhängen und ein `"acoustic"` setzen (Sound).

## Offene Punkte (Vorschläge, Reihenfolge mit dem Nutzer klären)

1. Echte Wasserfälle (Wasservorhang statt Stufen) – braucht wohl Rendering für Bewegung/Gischt.
2. Hydrologie-Kacheln im Hintergrund vorbauen (Überblendung erledigt, D-G3).
3. Höhleneingänge: Bachschwinde, Höhle hinter Wasserfall; Meereshöhle im Bild noch nicht geprüft.
4. Mikrobiome innerhalb von Biomen (Farnsenke, Buchenhalle, Mohnfeld, Lichtung …) per `patches` in `biomes.json`.
5. Weitere Biome, größere Bauwerke (Burgen, Brücken, Mühlen), Dorfvarianten je Biom, Felder und Zäune.
6. Efeu an Stämmen; Felsformationen (Felsnadeln, Überhänge, Bögen), Klammen.
7. Rückmeldungen des Nutzers: Maßstab bleibt 10 cm (D12), Referenzbilder *Lay of the Land* liegen in der
   Rendering-Sitzung (Bild 7 = Wald auf Augenhöhe ist die beste Maßstabsreferenz).
