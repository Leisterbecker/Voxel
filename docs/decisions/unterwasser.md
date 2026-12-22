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

## D-U2 – Form des Grundes: Schaar und Halde, Kolke
Der Grund unter Wasser wird in `compose()` nach der Hydrologie umgeformt (`shapeBed`, nur wo das Wasser tiefer als
`shape.keepTop` = 1 m ist; die obersten 1 m mit Schilfgürtel und Untiefen bleiben wie bei worldgen, nicht in Quelltöpfen
und Tosbecken). **Seen**: eine flache Uferbank (Schaar, Breite 0,8–2,4 m Tiefe nach Rauschen, 0,3 × so steil wie das Profil
der Hydrologie), dann eine steile Halde (1,9 ×), bis die ursprüngliche Tiefe wieder erreicht ist – die Abbildung ist stetig,
tiefe Seen behalten ihre Tiefe. Auf dem tiefen Grund flache Hügel (`moundHeight`). **Flüsse**: Kolke als Rauschflecken,
bis 0,9 m tiefer. Weil alles in `compose()` passiert, sehen Chunks, `surfaceAt`, Vegetation und Karten denselben Grund.
Kosten: ein bis zwei Rauschwerte je Wasserspalte (Chunk-Erzeugung an Seen ≈ +1 %).

## D-U3 – Seecharaktere und Bodenmaterial
Ein großes Rauschfeld (`lakes.characterScale` 700 m, zwei Oktaven) wählt je See einen Charakter; Gewichte je Charakter,
hohe Lagen bevorzugen den klaren See (`altitude`), Wasser in bestimmten Biomen hat immer einen (Moortümpel im `wetland` →
Moorsee). Charaktere: **Klarer See** (Kies, Sand, Seekreide `lake_marl`, Armleuchteralgenflecken), **Sandsee** (Sand,
in der Tiefe Schlamm), **Waldsee** (Schlamm mit nassem Laub), **Moorsee** (Torf, Torfschlamm). Jeder Charakter hat Bänder
nach Tiefe (oberes Material, Sprenkel `alt`/`mix`, darunter `sub`, Grenzen mit Rauschen), Flecken (`patches`, Anteil über
`shareThreshold`) und ein Material für steile Halden. Flüsse haben eigene Bänder (Kiesel, Flusskies, in der Tiefe Sand,
Schlamm in ruhigen Kolken). Das Meer behält das Material je Biom (`bed.biomes`, D-U1). `lakeCharacter()` ist öffentlich
(Werkzeuge, später Inspektor und Rendering: Farbe und Sichtweite je Gewässer).

## D-U4 – Unterwasserflora und kleine Funde
Die Wasserpflanzen stehen nicht mehr in den Biomen, sondern in `underwater.json → flora`: Kandidaten der
Vegetationsebenen (`floor`, `small`), die im Wasser liegen und vom Biom (Schilf, Rohrkolben bleiben bei worldgen) nicht
belegt werden, losen aus diesen Einträgen – je Eintrag Gewässer (Seecharaktere, `river`, `sea`), Tiefenfenster mit
weichen Rändern, Dichte, Gruppen (`cluster`/`clump` wie die Vegetation). Neue Modelle in `UnderwaterFlora.cpp`
(Generatoren `uw_*`, über `generators::generate` erreichbar): Armleuchteralgen, Tausendblatt, Wasserpest, Hornkraut,
Durchwachsenes und Glänzendes Laichkraut, Brachsenkraut, flutender Hahnenfuß (liegt flussabwärts, `alongFlow` aus dem
Gefälle des Wasserspiegels), Krebsschere (treibend), Seerose und Teichrose (`uw_water_lily`: Blätter mit Kerbe, Kelch- bzw. Kugelblüten, Stiele bis zum Grund), Muscheln, versunkene
Stämme, Astverhau, Bachsteine mit Quellmoos, Findlinge; selten Nixenhaar (schwach leuchtende Fäden in tiefen klaren Seen)
und Funde im Schlamm (rostiges Schwert, Helm, Krug). Untergetauchte Pflanzen werden beim Stempeln am Spiegel
abgeschnitten (ersetzen nur Wasser, `emerge` erlaubt Steinen und Stämmen herauszuragen). Testszene `scenes/underwater.json`,
Bookmarks `klarer_see`, `sandsee`, `waldsee`, `moorsee`, `flussgrund`, `unter_wasser`; Werkzeug `docs/history/underwater/tools/uwfind.cpp`.
Dünne Pflanzen (Armleuchteralgen, Brachsenkraut, Hahnenfuß, Hornkraut, Tausendblatt) haben wie das Gras `"blades": true`
(D-R17) und ein leichtes `sway`: Unter Wasser zeigt der Primärstrahl sie als feine Halme; durch die Oberfläche hindurch und
das Wiegen nach dem Wind statt nach der Strömung sind Sache von rendering (Wunsch in `docs/UNDERWATER.md`).
Höhleneingänge (D-H3, D-G1) machen Pflanzen im Rand zwischen Grund und Spiegel zu Wasser statt zu Luft (Vorschlag von
caves) – sonst entstünden Luftlöcher in Seegrotten, sobald dort Unterwasserflora wächst (je eine Zeile in
`WaterCaves.cpp`, `CaveEntrances.cpp`; Prüfung mit `docs/history/caves/tools/watercaves.cpp`).

## D-U5 – Kühles Küstenmeer: Felsgrund, Sandgrund, Mischgrund
Der Meeresgrund bekommt wie die Seen Charaktere (`underwater.json → sea`), gewählt von einem Rauschfeld
(`characterScale` 1200 m); steile Hänge sind immer Felsgrund (`sea.steep`). **Felsgrund mit Tang**: Riffrücken aus
gratigem Rauschen (`reef` 3,5 m, `reefScale` 35 m), Fels mit rosa Kalkrotalgen-Kruste, Schill; Flora Fingertang,
Riesentang als Tangwald (bis 14 m, Ebene `small`), Blasentang im Flachen, Rotalgen, Seenelken, Schwämme, Seeigel und
Seesterne, Felsblöcke. **Sandgrund**: Wellenrippel (`ripple` 0,15 m, 1,1 m Wellenlänge, bis 25 m Tiefe, Richtung dreht
langsam) und flache Dünen; Seegraswiesen (dünne Halme, D-R17), Kamm- und Herzmuscheln, in der Tiefe Seefedern im Schlick.
**Mischgrund mit Muschelbänken**: Schill und Sand, flache Buckel; Miesmuschelbänke, etwas Seegras und Tang. Selten eine
Riesenauster mit leuchtender Perle (Fantasie). Riffe, Rippel und Dünen werden an der Grenze zu anderen Charakteren
ausgeblendet (`seaCharacter(..., inside)`), die obersten `keepTop` bleiben unverformt, Strand und der flachste halbe Meter
behalten das Bodenmaterial des Bioms. `seaCharacter()` ist öffentlich. Testszene `scenes/sea.json`, Bookmarks `felsriff`,
`seegraswiese`, `muschelbank`.
Offen bei worldgen: Vor dem Start fehlt ein Schelf (der Grund fällt nach ≈ 1 km unter 100 m, `oceanDepthScale` wirkt auch
auf den Schelf der Planetenkarte); die Zonen dieses Eintrags liegen deshalb vorerst in einem schmalen Streifen.

## D-U6 – Wracks und versunkene Ruinen
Fundorte unter Wasser sind Strukturen wie die Flora (`underwater.json → flora`, meist Ebene `large` mit 7-m-Zellen und
sehr kleiner Dichte, ≈ 0,2–2 je km² passenden Grundes), mit Modellen in `engine/world/UnderwaterWrecks.cpp`:
**Kogge** (bauchiger Rumpf aus Klinkerplanken über Spanten, auf der Seite liegend und zu einem Drittel im Sand, eine
Bordwand aufgerissen, halb eingestürztes Achterkastell, abgebrochener Mast mit Segelfetzen daneben, verstreute Fässer,
Kisten, Anker), **Langschiff** (schlank, hoher Steven, nur Kiel, Spanten und untere Planken, Rundschilde, der
Drachenkopf abgebrochen daneben), **Kahn** (aufrecht oder kieloben, Ruder daneben; Seen und Flüsse), **Turmstumpf**
(Quadermauerwerk mit Fugen, Tür, stufig abgebrochene Krone, Blöcke ringsum), **Säulenhalle** mit Statue einer
Meeresgöttin (Säulen teils umgestürzt in Trommeln, Bodenplatten), **Kirchturm eines ertrunkenen Dorfs** (ragt aus
Seen, Glocke im Glockenstuhl), **Treibgut** und selten eine **Schatztruhe** mit leuchtendem Gold. Ein gemeinsamer
Rumpfgenerator (`hull`: Wasserlinie, Sprung, Krängung, Einsinken, Planken-/Spantenraster, Loch) trägt alle Schiffe.
Algen auf den Oberseiten (`coatTops`). Teile unter dem Grund werden beim Stempeln nicht gesetzt (liegen „im Sand“),
Wracks werden am Spiegel abgeschnitten, Türme dürfen herausragen (`emerge`).
Einträge mit `"find"` sind Fundorte: `WorldGenerator::underwaterFindsNear(center, radius)` liefert Name, Struktur und
Ort (Spalten der Ebene 3; für Karte, Inspektor, Sound, Kreaturen), Werkzeug `docs/history/underwater/tools/uwfinds.cpp`.
Die Flora hebt jetzt wie die Biom-Vegetation den Suchradius ihrer Ebene an (`maxRadius`), sonst würden große Modelle an
Chunkgrenzen abgeschnitten.
Das Meer war mit dem Medium aus D-R19 (`media.types.sea`, Streuung 0,14/0,25/0,36 je m) in 15–20 m Tiefe auf ≈ 10 m
Sicht so trüb, dass Wracks nicht zu sehen waren; jetzt Streuung 0,05/0,08/0,11 und etwas weniger Absorption
(≈ 25 m Sicht im Blau), der blaue Ton bleibt. Testszene `scenes/wrecks.json`, Bookmarks `kogge`, `turm_im_meer`.
