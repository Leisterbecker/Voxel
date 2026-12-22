# Entscheidungen – Unterwasser (D-U)

Kurz begründet, damit spätere Änderungen bewusst passieren. Neue Einträge **unten anhängen**, fortlaufend nummeriert.

## D-U1 – Unterwasser als eigener Bereich: `Underwater.cpp` und `assets/underwater.json`
Alles unter der Wasseroberfläche von Meer, Seen und Flüssen ist ein eigener Bereich (Sitzung „Voxel: underwater“,
Branch `underwater`, Kürzel `D-U`). Abgrenzung (mit worldgen und caves vereinbart, Details `docs/UNDERWATER.md`):
worldgen bestimmt, *wo* Wasser ist und wie hoch es steht (Planetenkarte mit Küste und grober Meerestiefe, Hydrologie,
Ufer, Schilf), die obersten ≈ 1 m unter dem Spiegel bleiben unverformt (Schilfgürtel, Untiefen D-G28); caves behält alle
Hohlräume im Gestein, auch geflutete. underwater formt und gestaltet den offenen Grund: Form, Material, Biome, Flora,
Fundorte. Der Code steht in `engine/world/Underwater.cpp` (Member von `WorldGenerator` wie `Caves.cpp`), Daten in
`assets/underwater.json`; der Konstruktor bekommt sie als vierten Parameter, Konsole `set underwater.<pfad>`, Hot-Reload.
Erster Schritt (bitgleich): das Bodenmaterial unter Wasser – `bed.river`/`bed.lake` (vorher `worldgen.json →
hydrology.riverbedMaterial/lakebedMaterial`) und je Oberflächenbiom `bed.biomes` mit `bed.default` (vorher `"underwater"`
je Biom in `biomes.json`; Mikrobiome erben vom Biom). Nachweis: Chunks Ebene 0–3 und `surfaceAt` an Bach, Seen, großen
Seen, Trogsee und Meeresbucht (`docs/history/underwater/tools/uwhash.cpp`), Höhlen-Chunkhash, `--map`-Bilder mit `cmp`.
Wasserpflanzen (Seerosen, Laichkraut, Seegras) bleiben vorerst in `biomes.json`/`structures.json`; sie wandern mit der
eigenen Unterwasserflora (E1), weil eine eigene Platzierung die Reihenfolge der Vegetation ändert.
