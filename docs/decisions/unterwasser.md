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

## D-U7 – Warmes Meer: Saumriff, Lagune, Korallengarten
Die Meeres-Charaktere bekommen ein **Fenster der Wassertemperatur** (`sea.characters[].temperature`, weicher Rand
`temperatureFade` 1,5 °C). Die Temperatur ist das Jahresmittel der Planetenkarte, zurückgerechnet auf Meereshöhe
(`seaTemperature`, ohne Planetenkarte `temperatureWithoutPlanet` = 10 °C). Außerhalb seines Fensters hat ein Charakter
das Gewicht 0 und keinen Anteil am Rauschfeld. Die kühlen Charaktere aus D-U5 reichen bis 20 °C, die warmen beginnen
dort; zwischen ≈ 18,5 und 21,5 °C mischen sich beide. Steile Hänge nehmen den Charakter mit `onSteep` und dem größten
Gewicht (kühl: Felsgrund, warm: Saumriff). Vor dem Start (≈ 7 °C) ändert sich nichts: Chunk-Hash (`uwhash`) und ein Hash
über Höhe, Charakter und `inside` des E2-Streifens (`docs/history/underwater/tools/seahash.cpp`) sind bitgleich.
Warme Küsten mit Schelf liegen ≈ 600–850 km südöstlich des Starts (`warmfind.cpp`), Testorte an der Monsunküste
(≈ 337 km O, 630 km S, 26 °C).
**Saumriff** (`fringe`): Wo der Grund flacher als die Riffkante `edge` (7 m ± 2,5 m Rauschen) war, wird er zu einem
Riffdach in `crest` (1,4 m, nie über `keepTop`) aufgebaut, mit einer flachen Rinne dahinter (`moat`) und rauer
Oberfläche; seewärts fällt die Riffwand `wall`-mal so steil wie der Hang zurück auf den alten Grund. Gratiges Rauschen
schneidet Sandrinnen in die Kante (`groove*`, Sporn-und-Rinne). Die Entfernung zur Küste kommt aus der Tiefe – keine
Schnittstelle zu worldgen nötig. Riffkalk, Korallenbruch, Flecken in Korallenfarben (aus der Ferne, wenn die Modelle
der Bodenebene schon fehlen). **Lagune**: heller Korallensand mit Rippeln und Dünen, Seegraswiesen, wenige Fleckenriffe,
große Korallenköpfe (Bommies, Ebene `large`), Seegurken, Riesenmuscheln. **Korallengarten**: dichte Fleckenriffe
(`patchReefs`: Hügel mit flachem Dach, Anteil `share`, Höhe `height`, Dachmaterial `top`/`alt`) im Sand.
Flora-Einträge können mit `"reef": "on"|"off"` auf die Fleckenriffe oder den Sand daneben beschränkt werden.
Modelle in `engine/world/UnderwaterReef.cpp`, aufgebaut aus Zeichenfunktionen je Wuchsform: Geweihkorallen (Äste mit
Spitzen in Kontrastfarbe), Elchgeweihkoralle (breite, flache Schaufeln, im Flachen), Tischkoralle (Stiel, schüsselförmige
Platte mit hellem Rand, manchmal zwei Etagen), Salatkoralle (gewellte Blattwirbel), Hirnkoralle (Kuppel mit Rinnen-
Labyrinth), Säulenkoralle, Porenkoralle, Fächerkoralle (Spitzennetz in einer Ebene), Peitschenkorallen, Weichkorallen,
bunte Anemonen, Röhren- und Fassschwämme, Riesenmuschel (gewellte Lippe, farbiger Mantel; selten mit leuchtender Perle,
Fundort „Riesenmuschel mit Perle“), Seegurken, abgestorbene Korallen. **Korallenstock** (`uw_coral_mound`, 1–2 m) und
**Korallenkopf** (`uw_bommie` = derselbe Generator mit `bommie`, 4–10 m): ein Felskern mit farbiger Kruste, besetzt mit
10–45 Kolonien verschiedener Wuchsformen – so entsteht die Dichte und Vielfalt eines echten Riffs. Farben aus Paletten
je Wuchsform (`colors`, `tips`, `rims` … in `params` überschreibbar), damit eine Art in mehreren Farbformen vorkommt;
kräftige, gesättigte Töne, weil das Wasser Rot schluckt. Rückmeldung des Nutzers (22.12.): erste Fassung zu farblos,
zu klein, zu gleichförmig → Paletten, größere Modelle, Stöcke und Köpfe, neue Wuchsformen.
**Riffbogen, Überhang, Riffgrotte** (Wunsch des Nutzers): `uw_reef_arch` (zwei Pfeiler aus Riffkalk mit Bogen, 2,5–5 m
Spannweite, ein Durchgang), `uw_reef_overhang` (Hügel mit vorspringendem Sims über einer Nische), `uw_reef_grotto`
(großer Korallenkopf mit gebogener Durchschwimmhöhle, Kammer in der Mitte, manchmal ein Lichtloch). Oben besiedelt wie
die Köpfe, an Decken und Wänden hängen Schwämme, Weichkorallen, Anemonen und Peitschen (`underside`). Das sind Modelle
auf dem Grund, gewachsen aus Riffkalk und Korallen – Hohlräume im anstehenden Gestein bleiben bei caves (D-U1).
Ebene `large`, selten (≈ 0,002–0,006 je 7-m-Zelle); Bögen und Grotten sind Fundorte („Riffbogen“, „Riffgrotte“).
≈ 40 neue Materialien am Ende von `materials.json` (harte Korallen `stone`, Weichkorallen, Fächer, Anemonen und
Peitschen `plant`/`foliage`). Wasser über den warmen Charakteren: Medium `tropical` (`media.seaCharacters`, sehr klar,
türkis), gewählt in `waterAt` nach dem Meeres-Charakter.
Testszene `scenes/reef.json`, Bookmarks `saumriff`, `lagune`, `korallengarten`, `riffgrotte`; Werkzeuge `warmfind.cpp`, `seanear.cpp`,
`sealine.cpp` (Tiefenprofil mit Charakter), `reefcount.cpp` (Riffmaterialien um einen Punkt).
Später: Atolle und Barriereriffe mit echter Lagune dahinter brauchen Seeberge bzw. Inseln aus der Planetenkarte (E5).

## D-U8 – Farbinseln in den Nordseeriffen
Wunsch des Nutzers (22.12.): Die kühlen Felsriffe (D-U5) bleiben meist gedämpft – Tang, Rotalgen, graue Felsen –, aber
nicht überall. Stellenweise stehen Farbinseln: **Juwelenanemonen** (Pink, Grün, Violett, Orange), **Tote Mannshand**
(Weichkoralle, Orange und Weiß) und **bunte Schwämme** (Orange, Gelb, Rot). Es sind die Generatoren des warmen Meeres
(D-U7) mit eigenen Paletten und kleineren Maßen (`uw_jewel_anemones`, `uw_dead_mans_fingers`, `uw_cold_sponges`).
Sehr starkes Gruppieren (`clump` 0,95–0,97, Gruppen 16–22 m) lässt sie fast nur in Flecken wachsen; dort stehen sie
in der Liste vor dem Tang und verdrängen ihn, außerhalb bleibt ihr Gewicht bei ≈ 3–5 %. Die Platzierung der übrigen
Riff-Flora verschiebt sich dadurch leicht (gewollt); Grundform und Material sind unverändert.

## D-U9 – Versunkene Portalschreine
Für die Portalschreine von player (D-P5, `game/player/Shrines.hpp`) liefert underwater die Schreine unter Wasser.
**Lage**: Die Planetenkarte wird in Zellen von `shrines.cellKm` (250 km, so dass sie den Torus genau kacheln: 20 × 20)
geteilt; je Zelle höchstens ein Schrein: der erste von `candidates` gehashten Punkten, an dem die Planetenkarte flaches
Meer zeigt (`planetDepth`), und nur, wenn der echte Grund dort in `depth` (5–90 m) liegt. Die Auswahl braucht nur die
Planetenkarte, damit eine Zelle nie die Hydrologie einer anderen baut; geprüft wird nur der eine Punkt. Ergebnis: ≈ 11
Schreine in 1300 km um den Start, als seltene Taucher-Belohnung (`docs/history/underwater/tools/uwshrines.cpp`).
**Name**: „Schrein der“ + Wort aus `first` + Wort aus `second` (20 × 20 Wörter, nur weibliche Endungen), über eine
Permutation der 400 Zellen eindeutig; `underwaterShrineByName` rechnet den Namen in die Zelle zurück (nächster Vertreter
um den Ursprung). **Modell** (`uw_portal_shrine` in `UnderwaterReef.cpp`): Plattform aus Quadern mit Fundament im Grund,
Stufe mit 1–3 Sockeln, Torbogen mit Runen (`portal_rune`) und leuchtendem Ring (`portal_glow`), umgestürzte Blöcke; kühl
mit Algenkruste, Tang und Seenelken, warm (ab `warmFrom` 20 °C Wassertemperatur) mit Korallenkolonien und Schwämmen unter
dem Bogen. Sechs Strukturen (kühl/warm × 1–3 Sockel), Vorderseite in Richtung `yaw`, Austrittspunkt 4,5 m davor.
**Steine**: Der Stein zu einem Schrein liegt neben einer versunkenen Truhe in einer Nachbarzelle mit Schelf (erste von
acht in gehashter Reihenfolge) – wer eine Meeresregion abtaucht, findet den Weg zur nächsten (Wunsch des Nutzers).
**Schnittstelle**: `underwaterShrinesNear`, `underwaterShrineByName`, `underwaterStonesNear` (rein, je Zelle im Speicher,
Kandidaten je Zelle ebenfalls, weil jede Spalte jeder Ebene fragt); Schrein und Truhe werden in `collectPlacements`
gestempelt (`addUnderwaterShrines`, bis Ebene 5). In `Game::initShrines` als Quelle „underwater“ mit `reachable = false`
und `model = ""` – sichtbar, erweckbar erst mit der späteren Tauchfähigkeit. Chunks außerhalb der Schrein- und
Truhenplätze bleiben bitgleich (`uwhash`, `seahash`). Testszene `scenes/shrines_underwater.json`, Bookmark `tangfurt` (seit D-G38 Schrein der Gezeitenbank, Bookmark `gezeitenbank`).

## D-U10 – Tiefsee: Hang, Kaltwasserkorallen, Tiefseeebene, Schlotfelder, Biolumineszenz
Hinter dem Schelf (D-G34, ≈ 45 km vor der Küste, 130 m) fällt der Kontinentalhang auf ≈ 2400 m, dahinter liegt die
Tiefseeebene; an auseinanderdriftenden Plattengrenzen der Planetenkarte liegen mittelozeanische Rücken (≈ 4500 m).
Die Meeres-Charaktere bekommen dafür ein **Tiefenfenster** (`depth`, weicher Rand `depthFade`, wie das Temperaturfenster
aus D-U7): `seaCharacter` nimmt jetzt die Grundtiefe mit. Die kühlen Charaktere reichen bis 260 m, die warmen bis
160 m; dort übernehmen **Kontinentalhang** (200–2300 m: Schlick, Wellen im Hang, Felsflecken; Glasschwämme, Seelilien,
leuchtende Seefedern und Anemonen, Seegurken), **Kaltwasserkorallenriff** (220–1100 m: Hügel aus weißen und rosa
Korallen, `uw_cold_coral`, `uw_cold_coral_mound` – die Generatoren aus D-U7 mit kalten Paletten), **Tiefseeebene**
(ab 2000 m: Schlick mit Manganknollen) und **Schlotfeld** (`ridgeOnly`: nur wo `ridgeAt` > 0, d. h. nahe einer
auseinanderdriftenden Plattengrenze, `sea.ridgeKm` 40 km; Schwarze Raucher mit glühender Mündung, Schwefelkrusten,
Röhrenwürmer, Bakterienmatten). Steile Hänge in der Tiefe nehmen den Kontinentalhang (`onSteep`).
**Biolumineszenz**: Leuchtquallen schweben 1–6 m über dem Grund (`uw_glow_jellies`), leuchtende Seefedern und
Anemonen, Glasschwämme mit leuchtendem Rand, die Mündungen der Raucher – emittierende Materialien `glow_blue`,
`glow_green`, `jelly_bell`, `smoker_glow`. Selten ein **Walskelett** (Fundort „Walskelett“). Modelle in
`engine/world/UnderwaterDeep.cpp`. Im flachen Meer ändert sich nichts (`seahash`, `uwhash` bitgleich).
Testszene `scenes/deep.json`; Werkzeuge `ridgefind.cpp` (Rücken nahe dem Start), `sealine.cpp`/`seanear.cpp` mit Tiefe.
Offen: Augenanpassung unter Wasser nach Lichtquellen (rendering, Stufe 8 in `docs/UNDERWATER.md`); Atolle und
Barriereriffe brauchen Inseln bzw. Seeberge bis an den Spiegel (worldgen); Canyons im Hang (Absenken unter den Grund).

## D-U11 – Die Tiefe wird schwarz: Abyss-Medium, spärliches Leuchten, unheimliche Bodenfauna
Wunsch des Nutzers (23.12.): Die tiefsten Tiefen sollen nahezu schwarz sein und beklemmend wirken, mit vereinzelten
Leuchtwesen und Pflanzen und gruseliger Fauna. Umsetzung bei underwater:
**Abyss-Medium**: `waterAt` blendet das Medium des Meeres mit der Grundtiefe in ein fast schwarzes Medium über
(`media.abyss`: `medium` `abyss`, von `from` 150 m bis `to` 900 m) – hohe Absorption, fast keine Streuung: kein
Wassernebel, der die Szene aufhellt, Leuchtendes verschwindet nach wenigen Metern. Der Übergang folgt der Tiefe, nicht der
Charaktergrenze, damit beim Abtauchen nichts springt. **Spärlich**: Auf der Tiefseeebene stehen Leuchtwesen, Glasschwämme
und Seelilien nur noch vereinzelt (Dichten 0,008–0,012 je 1,1-m-Zelle, in Gruppen). **Bodenfauna als Modelle** (Tiere, die
von Natur aus stillhalten; `UnderwaterDeep.cpp`): Riesenasseln mit schwach rot glimmenden Augen (`eye_glow`), Asselspinnen
auf langen Beinen, Dreifußfische auf ihren Flossenstrahlen. Bewegte Tiefseetiere (Anglerfisch mit Leuchtköder, Viperfisch,
Riesenkalmar) sind Sache von creatures – Wunsch im Status-Issue. Ob die Augenanpassung die Dunkelheit wieder aufhellt
(Belichtung am Anschlag 3,5), entscheidet rendering; mit dem Abyss-Medium bleibt das Bild trotzdem fast schwarz.

## D-U12 – Eismeer: polarer Felsgrund und Schlick, Eisbergfurchen, gestrandete Eisberge
Zwei polare Meeres-Charaktere unter ≈ 2 °C Wassertemperatur (`temperature` [−99, 2], die kühlen aus D-U5 jetzt
[1,5, 20]; dazwischen mischen sie sich, am Start ändert sich nichts – `seahash` bitgleich). **Polarer Felsgrund**
(`eisfels`): Fels mit Kalkrotalgen-Kruste, Kies, flache Riffrücken; weiße und orange Seeanemonen, rosa Weichkorallen
(Paletten-Varianten der Generatoren aus D-U7), Glasschwämme schon im Flachen, Seesterne, Asselspinnen, Findlinge aus
dem Eis (`uw_dropstones`, Granit, ragen auch heraus). **Polarer Schlick** (`eisschlick`): Kies und Schlick, Teppiche aus
Schlangensternen (`uw_brittle_stars`), Seescheiden, Seefedern; **Eisbergfurchen** (`scour`: Rinnen bis 1,6 m tief aus
gratigem, längs gestrecktem Rauschen, deren Richtung sich langsam dreht – nur nach unten, nicht im flachsten Streifen).
Selten ein **gestrandeter Eisberg** in 6–15 m Wasser (`uw_grounded_iceberg`, 15–20 m hoch, ragt mit Tafel und Zinnen aus
dem Wasser, `emerge`; Fundort „Gestrandeter Eisberg“) und ein **Wrack mit Reifkruste** (Fundort „Wrack im Eismeer“).
Wasser `polar` (klar, blaugrün). Modelle in `UnderwaterDeep.cpp`; Testszene `scenes/polar.json` (≈ 235 km N, umgezogen
mit dem Planetenumbau D-G38); `warmfind.cpp T n cold` sucht kalte Küsten.
Nicht bei underwater: Packeis und Eisschollen an der Oberfläche (Meereis im Wetter, D-W25 kennt bisher Seen),
Eisalgen an der Unterseite des Eises (rendering, D-R23 „Eis von unten“) – Wunsch im Status-Issue.

## D-U13 – Treibeis: Eisschollen und treibende Eisberge
*(Die festen Schollen sind seit D-W47 durch Eisbrocken `uw_bergy_bits` ersetzt, flaches Eis kommt aus dem Meereis des Wetters.)*
Wunsch des Nutzers (23.12.): Eisberge und Schollen auf dem Eismeer. Feste Modelle auf der Wasseroberfläche (`onWater`,
y = 0 ist die Oberfläche): **Eisschollen** (`uw_ice_floes`: ein Feld aus 3–7 eckigen, flachen Schollen, 0,2–0,4 m dick,
verschneit, manchmal mit Presseisrücken) in der Ebene `large` (sichtbar bis Ebene 5), in großen Feldern (`cluster` 120 m,
`clump` 0,92); **treibende Eisberge** (`uw_drift_iceberg`: etwa ein Viertel über dem Wasser mit Tafel und Zinnen, darunter
ein breiter Kiel bis 17 m tief, die breiteste Stelle an der Wasserlinie; nur über ≥ 25 m Wasser; Fundort „Treibender
Eisberg“). Neu je Flora-Eintrag: `temperatureMax` (°C) – Treibeis nur, wo das Meer höchstens −1 °C hat, auch über
Hang und Tiefsee. Jahreszeitliches Meereis (Zufrieren, Tauen, Tragfähigkeit) bleibt bei weather (D-W25); diese Stücke
sind immer da. Testszene `scenes/polar.json` (`treibeis`, `treibeis_unter`).

## D-U14 – Unterseeische Canyons im Kontinentalhang
Offener Punkt aus D-U10. Der Hang (D-G34: ab ≈ 150 m, 35–120 m je km bis zur tektonischen Tiefe) war bisher glatt.
Jetzt schneiden **Canyons** hinein: Täler mit flachem Boden und steilen Wänden, die hangabwärts laufen, vom Schelfrand
(Köpfe ab 140 m Grundtiefe) bis auf den Fuß des Hangs (ausgeblendet bis 2600 m). **Richtung**: Gefälle des
Küstenabstands der Planetenkarte (`coastDistanceKm`, über 8 km gemessen, damit die 2-km-Zellen keine Knicke machen).
**Verlauf**: Nulllinien eines Rauschfelds, das hangabwärts 8-mal länger gestreckt ist; das Feld liegt in einem gedrehten
Rahmen, deshalb ist die Richtung auf 8 Orientierungen gerastert und zwischen zwei benachbarten überblendet; eine
gemeinsame Verwerfung (`meander`) lässt den Lauf schwingen. **Breite** aus dem Abstand zur Nulllinie (Wert / Gradient),
nicht aus dem Rauschwert, sonst werden Canyons an flachen Stellen des Rauschens fleckig breit. Wo der Lauf quer zum Hang
abbiegt (Boden einer Haarnadel), blendet der Canyon aus. **Tiefe** bis 800 m × Stärke (0,7–1 nach Rauschen); in der
Praxis 150–400 m tief, ≈ 1,4 km breit. Am oberen Hang zusätzlich feine **Rinnen** (`gullies`, 50 m, bis 900 m Grundtiefe).
Nur ein Teil der Hänge hat Canyons (`share` 0,65 in Flecken von 120 km), nicht näher als 8 km an der Küste (Fjorde,
Meeresstraßen). Steile Wände nehmen wie jeder steile Hang den Charakter mit `onSteep` (Fels). Alles in `shapeSea`
(`Underwater.cpp`), Parameter `underwater.json` → `sea.canyons`; im flachen Meer bitgleich (`uwhash`, `seahash`).
Verworfen: Ausblenden nach der Richtung der Nulllinie an der Flanke oder mit Vorzeichenprüfung – beides zieht an flachen
Stellen des Wertrauschens dünne Nähte bzw. schneidet Köpfe hart ab. Bleibt: selten kleine Gruben (≈ 1 km) in der Tiefe,
wo das Rauschen eine kleine geschlossene Nulllinie hat – wirken wie Pockennarben im Tiefseeboden.
Werkzeug `docs/history/underwater/tools/canyonmap.cpp` (Schummerbild und Einschnitt gegen eine Welt ohne Canyons, `FULL=1`
= Canyons an jedem Hang); Testszene `scenes/deep.json` (`canyon` als Normalenansicht, `canyon_licht`).
Offen: Feinform der Seeberge, Schuttfächer an den Mündungen, Kaltwasserkorallen bevorzugt an Canyonwänden.

## D-U15 – Feinform der Seeberge; Canyons nur am Küstenhang
Die Planetenkarte (D-G38) hat einzelne untermeerische Gipfel: alte Teile der Vulkanketten und Ränder der Inselbänke,
auf dem ganzen Planeten ≈ 500 Stellen (4-km-Raster), die mehr als 300 m über einem Ring von 25 km liegen
(`smscan.cpp`). Auf dem 2-km-Raster sind sie glatte Kuppen. **Erkennen**: Ein Gipfel liegt über *jedem* Punkt des
Rings (`ringKm`), ein Hang nicht – auf der Schelfseite ist es höher; Maske 0..1 über `rise` 100–500 m, ab 250 m Grundtiefe,
nicht näher als 12 km an einer Küste (Inseln). **Feinform** (`shapeSea`, `underwater.json` → `sea.seamounts`):
**Guyots** – auf 40 % der Seeberge (Flecken von 60 km) ist der Gipfel in 400–1400 m Tiefe flach abgetragen, mit gerundeter
Kante; **Rinnen** die Flanken hinab (dieselben Kanäle wie die Canyons, Richtung = Gefälle der Planetenhöhe, 70 m tief,
nicht auf dem flachen Gipfel); **Nebenkegel** (Zellen von 2,5 km, 35 %, 200–600 m Radius, 50–180 m hoch, 40 % mit Krater);
**raue Lava** (3 m). Die Kanäle der Canyons sind dafür in gemeinsame Teile (`orient`, `channel`) zerlegt – Canyons bitgleich.
**Canyons nur am Küstenhang** (Korrektur zu D-U14): Sie schnitten auch weit draußen auf Seebergen 500 m tiefe Gräben über
den Gipfel. Jetzt höchstens 120 km vor der Küste (`maxCoastKm`, ab 90 km ausgeblendet) und nie auf Seebergen.
Im flachen Meer bitgleich (`uwhash`, `seahash`). Testszene `scenes/deep.json` (`seeberg`, `guyot`, Normalenansicht – in
940 m ist es sonst fast schwarz); Schummerbild mit `canyonmap.cpp` (schaltet jetzt Canyons und Seeberge ab).
Gefunden, nicht unser Bereich: Inselchen der Küste (D-G38, `coast.islets`) stehen auch auf Seebergen in 1000 m Tiefe als
1 km hohe Nadeln (Archipel-Zone) – worldgen.
Offen: eigener Meeres-Charakter für Seeberggipfel (Kaltwasserkorallen, Schwämme), Schuttfächer am Fuß.

## D-U16 – Riffsysteme warmer Meere: Barriereriffe und Atolle
Offener Punkt aus D-U7/D-U10. Beide entstehen in `reefSite` (`Underwater.cpp`, neue private Methode in `WorldGenerator.hpp`),
`shapeSea` baut den Grund bis zum Ziel des Riffs auf (höchstes Angebot gewinnt, nie über `keepTop`), `seaCharacter` nimmt auf
Krone und Wand den Riff-Charakter (`saumriff`), in der Lagune `lagune` – so stimmen Material, Flora und Fleckenriffe. Nur ab
21–23 °C Wassertemperatur. Parameter `underwater.json` → `sea.reefs`.
**Barriereriffe**: Rifflinie 2,5–9 km vor der Küste nach dem Küstenabstand der Planetenkarte, über 2,5 km gemittelt (die Linie
läuft ruhiger als Küste und Buchten; ohne Mittelung zeichnet sie jeden Knick der 2-km-Zellen nach); Schwingen (0,6 km),
wechselnde Breite der Krone (≈ 300–700 m), Krone 1,5 m unter dem Spiegel, Außenwand steil (1,2), Rückseite flach in die
Lagune; Durchlässe, wo ein Rauschfeld hoch ist; kein Riff, wo der Grund tiefer als 35–70 m liegt; 60 % der warmen Küsten.
Weil der Küstenabstand auch zu Inseln zählt, liegen Barriereriffe auch um tropische Inseln.
**Atolle**: auf warmen Seebergen (D-U15). Der Ring liegt auf der Linie, wo der Seeberg 800 m über dem *Mittel* eines 25-km-Rings
steht (der Abstand zur Linie aus der Steigung der Planetenhöhe geschätzt), mit Schwingen, wechselnder Breite und Durchlässen;
innen Lagune 25–50 m, außen eine Wand von 45° bis zum alten Grund (über der Tiefsee bis 4 km hoch). Ob es ein Seeberg ist, sagt eine
weiche Zählung der höheren Ringpunkte (± 600 m; Gipfel 0, Hang ≈ 6, ausgeblendet von 3 bis 5). Dünen, Rippel und Fleckenriffe
der Lagune liegen auf dem aufgebauten Grund wieder obenauf.
Verworfen: Ring und Grenze nach dem *Maximum* des Rings – das ergibt Vielecke, und wo die Grenze den Ring schneidet, Bögen; eine
schmale Zählung (± 150 m) kippt auf der flachen Tiefsee-Ebene auf einmal um und schneidet die Wand als 2-km-Kliff ab.
**Dunkelheit nach der Tiefe des Auges**: Über einem Atoll schwimmt man nahe der Oberfläche über 3–4 km Tiefe; das Abyss-Medium
(D-U11) richtete sich nach der Grundtiefe und machte dort alles schwarz. Jetzt zählt die Tiefe des Auges, höchstens die des Grundes:
`waterAt(x, z, eyeY)` (ohne Augenhöhe wie bisher), `Game::updateWaterView` gibt die Augenhöhe mit und fragt auch nach 2 m senkrechter
Bewegung neu. In der Tiefsee unverändert (Augen- ≈ Grundtiefe).
Kosten: am Gipfel eines warmen Seebergs mit Riffen überall 9,9 statt 6,6 µs je Spalte, sonst kaum (`reeftime.cpp`).
Inselchen der Küste (worldgen) stehen als Motus in manchen Lagunen. Werkzeuge: `canyonmap.cpp` (Aufbau blau, `FULL=1` = Riffe
überall), `smscan.cpp` (`WARM=1`: warme Seeberge), `atline.cpp` (Profil über einen Seeberg), `barrierfind.cpp` (Barriereriffe
suchen). Testszene `scenes/reef.json` (`barriereriff`, `atoll`, `atoll_krone`, `atoll_wand`, `atoll_lagune`). Der Seeberg der Bilder
`seeberg`/`guyot` (D-U15) trägt jetzt ein Atoll; die Bilder liegen an einem kalten Seeberg 3650 km O / 420 km N.
Offen: Riffinseln und Sandbänke über dem Spiegel (Land, worldgen), Brandung an der Riffkante (rendering).

## D-U17 – Seeberggipfel: eigener Charakter, Tiefsee-Gorgonien, Schuttzungen
Offener Punkt aus D-U15. Neuer Meeres-Charakter **Seeberggipfel** (`seeberg`, `weight 0`: nie per Zufall, nur zugewiesen): Der obere
Teil eines Seebergs (250–600 m über dem höchsten Ringpunkt, Grundtiefe 150–3000 m, mit fransigem Rand) nimmt ihn an – Zuweisung in
`reefSite` vor den warmen Riffen, die ihn auf Atollen überschreiben; `seaCharacter` fragt `reefSite` jetzt auch in diesem
Tiefenfenster. Grund: dunkler Fels mit Korallenschutt, Flecken von hellem Schlick, Kaltwasserkorallen-Hügel (Fleckenriffe 5 m);
Flora: Kaltwasserkorallen und -hügel, Glasschwämme, Seelilien, Leuchtanemonen und -quallen, neu **Tiefsee-Gorgonien**
(`uw_deep_sea_fan`: der Fächer-Generator aus D-U7 in Rot, Orange und Weiß, 2–3,6 m hoch; auch im Kaltwasserkorallenriff).
**Schuttzungen** am unteren Hang (`seamounts.aprons`: bis 25 m hohe Lappen, wo die Seeberg-Maske noch gering ist).
Charakter, Flora-Eintrag und Struktur stehen am Ende ihrer Listen – die übrigen behalten ihre Zufallswerte; flaches Meer bitgleich.
Die Bilder `seeberg`/`guyot` (`scenes/deep.json`) liegen jetzt an einem Seeberg 3320 km O / 645 km N weit vor jeder Küste (der
vorige lag tiefer am Hang und nicht im Gipfelbereich), dazu `seeberggipfel` mit Licht. `smscan.cpp COLD=1` sucht solche Seeberge,
`charfind.cpp Seeberggipfel …` den Charakter.

## D-U18 – Blaue Löcher
Offener Punkt aus der Übergabe vom 25.12., Aufteilung mit caves wie in `docs/UNDERWATER.md` vereinbart (angemeldet im Status-Issue
#1). Runde Schächte im flachen Grund warmer Meere, `engine/world/UnderwaterHoles.cpp`, `underwater.json` → `sea.blueHoles`:
- **Lage**: je 4-km-Zelle höchstens ein Loch (Anteil 0,3), 6 gehashte Versuchspunkte; der erste gilt, dessen geformter Grund (ohne
  Löcher) 2–25 m tief liegt, in Wasser ab 22–24 °C, mit Meer von höchstens 40 m Tiefe ringsum (8 Punkte auf 1,5 Radien: keine Löcher
  an einer Riffwand oder neben einer Insel). Das trifft Lagunen hinter Barriereriffen und in Atollen, Riffdächer und flache Bänke.
  Eine Zelle wird nur geprüft (`compose` an bis zu 9 Punkten), wenn eine Spalte in Reichweite eines Versuchspunkts fragt, und das
  Ergebnis wird je Zelle gemerkt; die Versuchspunkte liegen so weit innen, dass ein Loch nie in die Nachbarzelle reicht. Während der
  Prüfung sind die Löcher auf diesem Thread aus (`compose` fragt sonst nach dem eigenen Loch).
- **Form** als Teil des Meeresbodens (Höhenfeld, am Ende von `shapeSea`): Radius 15–150 m (kleine häufiger), Umriss mit Lappen
  (Rauschen auf dem Umrisskreis, also geschlossen), niedriger Wulst außen, kurzer Trichter, dann **senkrechte Wand** bis zum Boden
  60–200 m unter dem Spiegel (mindestens 0,6 × Durchmesser tief), Schutthügel in der Mitte. Die Wand zeigt die Gesteinsschichten
  der Spalten davor, wie jede Steilwand.
- **Charakter Blaues Loch** (`blaues_loch`, `weight 0`, 14. und letzter Meeres-Charakter, Bit 29): im Schacht dunkler Schlamm, oben
  Riffschutt, kein Leben in der Tiefe. `seaCharacter` gibt ihn im Schacht zurück, `shapeSea` fragt den Charakter des umgebenden
  Grundes (der Grund behält seine Kleinformen bis an die Kante).
- **Für caves**: `blueHolesNear(center, radius)` liefert Mittelpunkt (Mündung auf Randhöhe), Radius, Rand- und Bodentiefe. Was kein
  Höhenfeld kann – Glocke unter der Kante, Seitengänge, Hallen, Tropfsteine aus der trockenen Eiszeit – baut caves darunter.
- Bitgleich außerhalb der Löcher: Chunk-Prüfsumme (`chunkhash.cpp`) und alle Meeresszenen (`scenecheck.cpp`) wie vorher.
  Kosten kaum messbar: in der Lagune 8,6–8,7 µs je Spalte mit Löchern in jeder Zelle wie ohne (`holetime.cpp`, nach dem Aufwärmen).
Werkzeuge `holefind.cpp x z sizeKm [profile]` (Liste, Schnitt durch das erste Loch), Testszene `scenes/blue_holes.json` (Lagune hinter
dem Barriereriff 516 km O / 912 km S). Offen: Karstküsten der gemäßigten Zone (Löcher in Kalkgebieten, Geologie von worldgen),
Halokline und Schwefelwasserstoff-Schicht als Wassermedium (rendering), Haie und Fische am Rand (creatures).

## D-U19 – Kleinrelief gegen Voxelstufen auf Lagunenböden
Offener Punkt aus der Übergabe vom 25.12. Breite Lagunenböden (Barriereriffe, Atolle, D-U16) fallen kaum merklich ab, etwa 1 %. Die
0,1-m-Voxelstufen lagen deshalb alle paar Meter als lange, fast gerade Linien entlang der Höhenlinien; von oben sah man sie als dunkle
Striche (Verdeckung an jeder Stufe). Neu je Meeres-Charakter `mottle` (m) und `mottleScale` (m): Buckel aus zwei Rauschoktaven, die
die Stufen in geschlossene, unregelmäßige Flecken zerlegen. Sie wirken im normalen Grund und auf dem Grund, den die Riffe anheben.
Lagune und Korallengarten haben 0,5 m auf 6 m; 0,3 m auf 4 m zerlegte die Linien nur in Striche, die noch eine Richtung zeigten.
Bitgleich außerhalb dieser beiden Charaktere (Chunk-Prüfsumme und die Szenen `sea`, `deep`, `wrecks`, `polar`); in `reef` ändern
sich nur deren Böden um wenige Dezimeter, alle Kameras bleiben über dem Grund.

## D-U20 – Karstlöcher an kühleren Kalkküsten
Offener Punkt aus D-U18. Blaue Löcher gab es nur in warmem Wasser (Lagunen, Riffdächer). Neu: **Karstlöcher** im kühleren Küstenmeer
auf Karstgestein der Gesteinskarte (D-G32), `underwater.json` → `sea.blueHoles.karst`:
- **Lage**: Wasser kühler als die warmen Löcher (`blueHoles.temperature`), Gestein am Ort `limestone`, `chalk` oder `dolomite`
  (`rockTypeAt`, die Gesteinskarte reicht auch unter das Meer), höchstens 10 km von der Küste (Planetenkarte), Grund 3–40 m tief,
  ringsum Meer bis 60 m. Auf der ganzen Karte liegen gut 1600 Küstenfelder zu 6 km auf Kalk, dazu Kreide und Dolomit
  (`karstscan.cpp`, ohne Hydrologie in Sekunden); die meisten Küsten sind Mergel und bleiben ohne Löcher.
- **Gleiche Zellen wie die warmen Löcher** (D-U18): Eine Zelle prüft erst alle warmen Versuchspunkte wie bisher und nur ohne
  Treffer die Karst-Variante (eigener Anteil 0,4, eigene Zufallswerte). Die Versuchspunkte hängen an der Reichweite der warmen
  Löcher; Karstlöcher dürfen nicht weiter reichen (prüft das Laden). So bleiben die warmen Löcher bitgleich.
- **Form**: kleiner (Radius 10–80 m, Boden 30–120 m), Rand aus nacktem Fels (Wulst 0,3 m), weiterer Trichter (15 % des Radius,
  3 m), stärker gelappter Umriss, größerer Schutthügel.
- **Charakter Karstloch** (`karstloch`, `weight 0`): nackter Kalk an der Kante, darunter dunkler Schlamm. Er ist der 15. Meeres-
  Charakter; das Bit 30 der Flora-Masken war frei (31 = Flüsse), die Grenze steigt von 14 auf 15 – mehr passen nicht.
- `BlueHole::karst` sagt caves, welche Art ein Loch ist (Hohlräume darunter, später).
Bitgleich: warme Löcher (`holefind.cpp`, dieselben 9 im Barriereriff), Chunk-Prüfsumme, Szenen `sea`, `deep`, `wrecks`, `polar`,
`reef`. Beispiel: drei Karstlöcher an der Kreideküste 763–767 km W / 2389–2401 km N (14 °C), Bilder `karstloch` und
`karstloch_innen` in `scenes/blue_holes.json`.

## D-U21 – Schuttfächer unter den Canyonmündungen
Offener Punkt aus D-U14/D-U15. Unter der Mündung eines Canyons (D-U14, Schnitt endet bei 2600 m) lagert sich sein Schutt ab:
`underwater.json` → `sea.canyons.fans` (`height` 60 m, `depth` 1500 m, `spread` 4). Der Fächer folgt der Linie des Canyons im selben
Rauschen (`channel` ohne flachen Boden, also gerundet), beginnt dort, wo der Schnitt ausläuft (füllt das letzte Stück auf), und
verbreitert sich hangabwärts bis auf das Fünffache der Canyonbreite; der Rand ist gelappt. Kein Fächer, wo die Küstenentfernung
der Planetenkarte in Hangrichtung nicht gleichmäßig steigt (Grat zwischen zwei Küsten: die Linien liefen dort entlang).
Mit 900 m Tiefe und 3-facher Breite blieben am steilen Hang nur kurze Zipfel. Flache Rinnen im Grund, die eine Canyonlinie kreuzt,
werden 15–20 m aufgefüllt – gewollt, Schutt läuft in Senken. Werkzeug: `canyonmap.cpp` (blau = aufgeschüttet).
Bitgleich oberhalb von 2000 m Tiefe und außerhalb der Canyonlinien (Chunk-Prüfsumme mit und ohne Fächer gleich; Szenen `sea`,
`deep`, `wrecks`, `polar`, `reef` wie vorher).

## D-U22 – Tangwälder als eigener Meeres-Charakter, Flora-Masken auf 64 Bit
Idee aus der Übergabe vom 26.12., vom Nutzer gewählt mitsamt der Erweiterung der Masken. Bisher gab es Riesentang nur einzeln
im Felsgrund (`riff`), und alle 15 Plätze für Meeres-Charaktere waren belegt (Bits 16–30 der Flora-Masken, 31 = Flüsse).
- **Masken auf 64 Bit** (`UnderwaterDef::Flora::where` ist `u64`): Bits 0–15 Seen, 16–62 Meer (`MAX_SEA` = 47), 63 Flüsse. Der
  Gewichtspuffer in `seaCharacter` wächst mit. Bitgleich: mit dem neuen Charakter auf `weight 0` gleiche Chunk-Prüfsumme wie `main`
  (`uwhash.cpp`, altes und neues Binary).
- **Neue Strukturen immer ans Ende von `structures.json`**: Ein Eintrag mitten in der Liste verschiebt die Nummern aller folgenden
  Strukturen und ändert damit Chunks weit weg (gemessen: zwei von drei Prüfstellen in `uwhash.cpp` anders).
- **Charakter `tangwald`** (16. Meeres-Charakter, Bit 31): kühles Küstenmeer 5–17 °C, Grund bis ≈ 30 m (`depthFade` 6), Gewicht 0,7
  neben Fels-, Sand- und Mischgrund. Felsgrund mit Riffbuckeln (3 m auf 25 m) und Kleinrelief, Flecken aus Kalkrotalgen-Kruste
  (Seeigelwüsten) und Muschelschill. Steile Hänge bleiben Felsgrund (`onSteep` nur dort).
- **Riesentang bis an die Oberfläche** (Generator `uw_kelp_forest`, Strukturen `uw_kelp_forest_low|mid|tall`, 5–9, 9–15, 15–23 m):
  8–16 Stängel aus einem Haftorgan, Blätter mit Schwimmblasen; oben neigen sie sich mit der Strömung um und treiben als Blätterdach
  flach weiter (länger, je höher die Pflanze). Die Flora wählt die Höhe nach der Tiefe (3–9, 9–16, 16–32 m); zu hoher Tang wird wie
  alle untergetauchte Flora am Spiegel abgeschnitten, zu niedriger hat sein Dach etwas tiefer. Dicht auf der Ebene `large` (7-m-Zellen),
  Umriss höchstens 8 m, damit die Suchweite dieser Ebene (9 m) nicht wächst. Darunter Fingertang, Rotalgen, Seeigel, Blasentang,
  Juwelanemonen, Felsblöcke.
- Ein Stängel ist ein Voxel dünn: In gröberen Ebenen verschwinden einzelne Stängel, erst die Bündel bleiben sichtbar.
Testszene `scenes/kelp.json` (≈ 17 km O / 4,4 km S des Starts, Grund 12–17 m); die Orte in `scenes/sea.json` behalten ihre Charaktere.

## D-U23 – Brackwasser vor Flussmündungen
Idee aus der Übergabe vom 26.12., vom Nutzer gewählt. Flüsse endeten bisher einfach im Meer; ihr Wasser zählt ab dem Meeresspiegel
als Meer (`waterKind` 0), der Grund davor war Fels-, Sand- oder Mischgrund wie überall.
- **Mündungen aus der Hydrologie** (kleine Schnittstelle in `Hydrology`, Bereich worldgen): Wo eine Flusskette in einer Meereszelle
  endet (nicht in einem großen See, D-G25), merkt sich die Kachel die Mündung (Punkt, Fließrichtung, halbe Flussbreite), nur im Kern
  der Kachel, damit jede einmal vorkommt. `Hydrology::mouthsNear` liefert sie wie `fallsNear`; sonst ändert sich an der Hydrologie nichts.
- **Fahne** (`WorldGenerator::estuaryAt`, `underwater.json` → `sea.estuaries`): Stärke 0..1 um jede Mündung, Reichweite 150 m + 60 m je
  Meter halber Flussbreite (höchstens 1,5 km), in Fließrichtung 1,8-mal so weit hinaus wie quer dazu, zum Land hin halb so weit. Bäche
  unter 6 m Breite machen kein Brackwasser. Nur bis 22 m Grundtiefe (weicher Rand 5 m); der Rand ist mit Rauschen ausgefranst.
  `estuaryAt` nennt auf Wunsch die Breite des Flusses, aus dem die Fahne kommt (für Klang oder Licht später).
- **Charakter `brackwasser`** (18. Meeres-Charakter, `weight 0`, nur in der Fahne, nach den blauen Löchern vor allen anderen; steile
  Hänge bleiben Fels): Schlick, den der Fluss bringt, dunkler Sand, Flecken aus Muschelschill und nassem Schlamm, flache Rippeln.
  Muschelbänke, Seegras, Blasentang, Laichkraut, Flussmuscheln, Treibholz, selten ein versunkener Kahn. Eigenes Wasser `brackish`
  (trüb, bräunlich-grün, zwischen Fluss und Meer).
- Mündungen liegen auf dem 8-m-Raster der Hydrologie vor der Küstenformung (D-G34); an Steilküsten liegt der Punkt deshalb manchmal
  an Land über der Klippe, die Fahne reicht trotzdem ins Wasser davor.
- **Große Ströme** (D-G47, worldgen, parallel entstanden): Vor ihren Mündungen setzt `muddyAt` der Strom-Karte den Charakter `muendung`;
  das hat Vorrang. Das Brackwasser hier gilt für die übrigen Flüsse der feinen Hydrologie.
- **Kosten**: Die Mündungen im Umkreis einer 256-m-Zelle hält jeder Thread fest (Schlüssel: Zelle und eine Nummer je Laden der
  Assets); `seaCharacter` kostet so 0,41 statt 0,31 µs (`estuarytime.cpp`, 46 000 Meeresspalten), ohne den Zwischenspeicher waren es
  3 µs. Die Suche reicht 1,5 km × 1,8 über die Zelle hinaus und kann am Rand der geladenen Welt Hydrologie-Kacheln anstoßen.
- Bitgleich mit `estuaries.enabled: false` (Chunk-Prüfsumme `uwhash.cpp`, altes und neues Binary).
Werkzeug `mouthfind.cpp x z sizeKm stepM` (Mündungen mit Flussbreite, Karte der Fahne). Testszene `scenes/estuary.json` (11 m breiter
Fluss ≈ 27 km O / 12 km N des Starts). Mangroven in warmen Mündungen später zusammen mit worldgen.

## D-U24 – Kaltwasserkorallen an Canyonwänden
Offener Punkt aus D-U14. Steiler Meeresgrund nahm bisher immer den Felscharakter mit `onSteep` (meist `hang`): die Wände der Canyons
waren nackter dunkler Fels. Jetzt nimmt steiler Grund im Tiefen- und Temperaturfenster der Kaltwasserkorallen (220–1100 m) fleckweise den
Charakter `kaltkorallen` (`underwater.json` → `sea.coralWalls`: `share` 0,55, Flecken von 300 m; dünnt am Rand des Fensters aus).
Im Hang sind die steilen Stellen vor allem Canyonwände und Rinnen; die Form des Grundes ändert sich nicht (beim Formen fragt `shapeSea`
ohne Steilheit).
- Wirkung (Werkzeug `wallfind.cpp`, Canyon der Szene `deep.json`): 302 von 557 steilen Stellen tragen Korallen; an einer Wand in 1000 m
  Tiefe ist dunkler Fels von 40 000 auf 12 000 Voxel zurückgegangen, Korallenschutt von 82 000 auf 116 000.
- **Offen**: lebende Korallen direkt an der Wand. Die Flora wählt nach der Steilheit des groben Geländes der Hydrologie (`Composed::gradient`),
  das die Canyons nicht kennt; ein Flora-Eintrag mit Mindeststeilheit wirkte deshalb kaum (+1 600 Korallenvoxel) und ist wieder entfernt.
  Dafür bräuchte die Flora-Wahl die echte Steilheit des fertigen Grundes (`WorldGenerator.cpp`, gemeinsame Datei).
- In 1000 m Tiefe sind die Bilder fast schwarz (D-U11); Aufnahmen `canyonwand`, `canyonwand_weit` in `scenes/deep.json` nur mit Laterne.

## D-U25 – Brackwasser in der Tiefe
Offener Punkt aus D-U23: Muschelbänke und Seegras fehlten in den Testbildern. Die Fahne liegt an steilen Küsten fast ganz auf 8–22 m Grund
(Werkzeug `plume.cpp`: unter 5 m kaum Fläche), Seegras war aber nur bis 5 m, Muschelbänke bis 12 m erlaubt – der tiefe Teil der Fahne war
nackter Schlick. Jetzt Muschelbänke und Muscheln bis 20 m (wie in der Ostsee), Seegras bis 7 m (trübes Wasser), neu Rotalgen 4–18 m.
- Wirkung (Zählung über 40 × 40 m): tiefer Teil der Fahne vorher keine Muschelvoxel, jetzt ≈ 100 000; an der flacheren Stelle
  `brackwasser_grund` erscheint Seegras (≈ 20 000 Voxel).
- Szene `estuary.json`: `brackwasser_unter` näher am Grund und steiler geneigt, neu `brackwasser_tief` (19 m Grund). Bei 15–19 m ist das
  trübe Wasser dunkel; die Muschelbänke sieht man am besten in `brackwasser_grund`.

## D-U26 – Meeresflora nach der Steilheit des fertigen Grundes
Offener Punkt aus D-U24 (lebende Korallen direkt an der Wand).
- Die Meeresflora wählte Charakter und Steilheitsgrenzen nach dem groben Gelände der Hydrologie (`Composed::gradient`), das Canyons und
  steile Küsten nicht kennt. Jetzt misst `collectPlacements` (`WorldGenerator.cpp`) bei Kandidaten im Meer die Höhe 1,2 m daneben schon vor
  der Wahl (dieselben Proben wie der Hangtest danach, nur früher) und gibt die Steilheit an `chooseAquatic` (`bedSlope`). Flora und
  Bodenmaterial (`bedMaterials`, Spaltensteilheit) wählen damit nach demselben Grund. Seen und Flüsse behalten das grobe Gelände.
  `underwater.json` → `sea.bedSlopeFlora` (false = altes Verhalten).
- Flora-Einträge können eine Mindeststeilheit verlangen (`steepMin`); neu: Kaltwasserkorallen und Tiefsee-Gorgonien direkt an Wänden
  (`kaltkorallen`, 200–1100 m, `steepMin` 0,9).
- Befund: Im Korallenfenster ist schon der grobe Charakter meist `kaltkorallen`; es fehlte Flora, die gezielt steile Stellen besetzt – mit der
  groben Steilheit konnte so ein Eintrag nie greifen. An der Wand der Szene `deep.json` (`canyonwand`, 13 × 13 × 9 Chunks) jetzt +135 000
  Korallenvoxel (+28 %). Kosten im Rauschen (drei Gegenden, je 88–105 s mit und ohne). `uwhash.cpp`: alle Orte bitgleich mit und ohne.
- Bilder in 1000 m Tiefe bleiben fast schwarz (D-U11); Prüfung über Zählungen.
- Vorsicht beim Vergleich: Eine alte Binary kennt `steepMin` nicht und setzt die Wandeinträge überall.

## D-U27 – Seegraswiesen
Idee aus der Übergabe vom 27.12., vom Nutzer gewählt.
- **Charakter `seegraswiese`** (Gewicht 0): flacher Sandgrund, unter dem Seegras Bodenmaterial `seagrass` gemischt mit Sand, flache Buckel
  der Wurzelmatte (`reef` 0,5 m auf 14 m), Lücken aus blankem Sand und Schill.
- **Als Auflage, nicht im gemeinsamen Rauschen**: Ein Charakter mit Gewicht verschiebt die Anteile aller anderen im selben Temperatur- und
  Tiefenfenster. Im ersten Versuch (Gewicht 0,45) wurden so die Aufnahmen `tangwald` zur Seegraswiese, `meer_misch` zum Tangwald und
  `saumriff_wand` zur Lagune (`scenecheck.cpp`). Deshalb ersetzt die Wiese wie die Korallenwände (D-U24) fleckweise nur Sand- und Mischgrund
  (`underwater.json` → `sea.meadows`: `replace`, `share` 0,45, Flecken von 700 m, bis 12 m Grund, im Temperaturfenster 3–26 °C). Danach
  ändern sich in allen Meeresszenen nur Aufnahmen auf Sand- oder Mischgrund: `wrack_kogge` liegt jetzt in einer Wiese, `karstloch` (Blick von oben) auch.
- **Arten nach Wassertemperatur**: bis 15 °C Zostera (`uw_seagrass`), darüber (weich von 14 bis 16 °C) Neptungras `uw_posidonia` (gleicher Generator,
  länger und dunkler, ein Teil der Blätter mit brauner Spitze: neue Parameter `tip`, `tipShare`, `tipLength`). Neues Flora-Feld `temperatureMin`.
  Dazwischen Kammmuscheln, Seesterne, ab 15 °C Seegurken. Wiesen liegen dicht auf der Ebene `floor` mit Lücken (`cluster`/`clump`).
- Zählung je 35 × 35 m: kühle Wiese (10,6 °C) ≈ 150 000 Seegrasvoxel, dazu Seesterne, Seeigel, Muscheln; warme Wiese an der
  Mittelmeerküste (16 °C) ≈ 175 000 Neptungrasvoxel, davon ≈ 37 000 braune Spitzen, kein Zostera mehr. Neue Struktur `uw_posidonia` am Ende von `structures.json`.
Testszene `scenes/seagrass.json` (kühl und warm).
- Werkzeuge gegen die Bibliothek neu bauen, wenn sich der Code ändert: ein altes `matall` zählte nach dem Umbau auf die Auflage gar keine Wiese.

## D-U28 – Maërl-Grund (Rotalgenkies)
Idee aus der Übergabe vom 27.12., vom Nutzer gewählt.
- **Auflagen als Liste** (`underwater.json` → `sea.overlays`, vorher `sea.meadows`): Jede Auflage ersetzt fleckweise die Charaktere aus `replace`
  zwischen `minDepth` und `maxDepth` (neu: Untergrenze) im Temperaturfenster ihres Charakters; die erste, die eine Stelle nimmt, gilt. Die
  Seegraswiese bleibt die erste und behält ihr Rauschen (Startwert `0x5E61` + 0x100 je Platz).
- **Charakter `maerl`** (Gewicht 0, 7–21 °C): Sand- und Mischgrund 8–30 m wird zu 30 % (Flecken von 500 m) Rotalgenkies, rosa Kruste gemischt
  mit Schill, grobe Rippeln (2,2 m), Flecken dunklen Sands und blasser toter Knollen. Im Flachen gehen Seegraswiesen vor.
- **Knollen** `uw_maerl` (Generator in `UnderwaterFlora.cpp`, Struktur am Ende von `structures.json`): flache Haufen loser, teils verzweigter
  Knollen, lebend rosa bis purpur, tot blass, in der Mitte bis 3 Voxel hoch. Dazu Kammmuscheln (Maërl ist ihre Kinderstube), Seeigel,
  Seesterne, Rotalgen.
Testszene `scenes/maerl.json`.

## D-U29 – Schwammgärten
Idee aus der Übergabe vom 27.12., vom Nutzer gewählt.
- **Dritte Auflage** (`sea.overlays`): flacher Kontinentalhang (`hang`) wird zwischen 220 und 1300 m (weicher Rand 60 m) zu 35 % (Flecken von 3 km)
  zum Charakter `schwammgarten` (Gewicht 0, −10 bis 22 °C Oberflächentemperatur; auch arktische Hänge): heller Schlick mit Steinen und Schill. Steile Stellen bleiben Fels bzw. Korallenwand.
- **Kugelschwämme** (Geodia, neuer Generator `uw_ball_sponge` in `UnderwaterFlora.cpp`): Gruppen knolliger, halb eingesunkener Kugeln, cremefarben
  bis grau (neue Materialien `sponge_pale`, `sponge_grey`), oben eine dunkle Öffnung. Strukturen `uw_ball_sponge` (0,12–0,28 m, bis 4 je Gruppe,
  dicht auf `floor`) und `uw_ball_sponge_large` (0,3–0,45 m, auf `small`), am Ende von `structures.json`. Dazu Glasschwämme, leuchtende
  Seefedern, Asselspinnen, Dreifußfische.
- Bilder in diesen Tiefen sind ohne Laterne fast schwarz (D-U11).
Testszene `scenes/sponges.json`.

## D-U30 – Methanquellen
Idee aus der Übergabe vom 27.12., vom Nutzer gewählt.
- **Vierte Auflage** (`sea.overlays`): flacher Hang und Tiefseeboden (`hang`, `tiefsee`) werden zwischen 400 und 3000 m (weicher Rand 80 m)
  zu 7 % in Flecken von 900 m zum Charakter `methanquelle` (Gewicht 0, jede Temperatur): Schlick mit weißen und orangen Bakterienmatten,
  graue Karbonatkrusten (neue Materialien `seep_carbonate`, `bacteria_mat_orange`), flache Buckel (`reef` 0,8 m auf 10 m).
- **Röhrenwurm-Büsche** (Lamellibrachia, neuer Generator `uw_seep_tubeworms`): Karbonatbuckel mit Matte am Fuß, 14–34 dünne, helle Röhren,
  ein Teil mit roter Kieme. **Muschelbänke** (`uw_seep_mussels`, Generator `uw_mussel_bed` mit hellen Farben) und **Muschelfelder**
  (`uw_seep_clams`, Generator `uw_scallops`). Dazu Seegurken, Riesenasseln, Asselspinnen. Neue Strukturen am Ende von `structures.json`.
- Aufsteigende Gasblasen wären Sache von rendering (wie die Blasensäulen D-R23).
Testszene `scenes/seeps.json`.

## D-U31 – Gasaustritte der Methanquellen
Vom Nutzer gewählt (Wünsche an rendering): Damit rendering Gasblasen über den Methanquellen (D-U30) aufsteigen lassen kann, sagt underwater,
wo Gas austritt.
- `WorldGenerator::seepVentsNear(center, radius, out)` (`UnderwaterSeeps.cpp`) liefert Punkte auf dem Grund (`SeepVent`: `at` in Voxeln,
  Blasen je Sekunde `rate`, `seed`). Je Zelle von `cell` m ein Kandidat; ein Austritt, wo die Zelle gezogen wird (`share`) und der Grund
  der Charakter `methanquelle` ist, mindestens `inside` tief in ihm. Reine Funktion des Seeds.
- Daten `underwater.json` → `sea.seepVents` (6-m-Zellen, 35 %, Stärke 1–5 Blasen/s, kräftige selten).
- An der Testszene `scenes/seeps.json`: 9 Austritte im Umkreis von 16 m, 38 in 40 m; eine Abfrage 0,1 ms (die erste baut die
  Hydrologie-Kacheln). Werkzeug `docs/history/underwater/tools/ventfind.cpp`.
- Die Blasen selbst zeichnet rendering (`game/Bubbles`, D-R23); gemeinsame Datei: nur die Deklaration in `WorldGenerator.hpp`.

## D-U32 – Vulkangrund
Letzte Idee aus der alten Liste (Gründe um Vulkaninseln), vom Nutzer gewählt.
- **Fünfte Auflage** (`sea.overlays`) mit neuem Feld `rocks`: Sie gilt nur über diesen Gesteinen der Gesteinskarte (D-G32), mit weichem Rand,
  wo die Provinzen ineinander übergehen (Anteil der Gesteine aus `rockMix`). Über Basalt werden Fels-, Sand- und Mischgrund, Lagune und
  Korallengarten bis 220 m (weicher Rand 40 m) zu 90 % zum Charakter `vulkangrund` (Gewicht 0). Saumriffe und Barriereriffe (D-U16) und das
  Eismeer bleiben: In der Polarszene hätte der Vulkangrund sonst den gestrandeten Eisberg und ein Wrack verdrängt.
- **Grund**: schwarzer Sand (`sand_black`, wie die Strände der Basaltküsten), Lava- und Basaltflecken, unruhige Buckel (`reef` 1,2 m auf 8 m).
  Keine neuen Materialien.
- **Neue Strukturen** am Ende von `structures.json`: Kissenlava `uw_pillow_lava` (neuer Generator: gehäufte Lavasäcke mit schwarzer
  Kruste, grau verwittert, mit Querrissen), Lavabrocken `uw_lava_blocks` (Generator `rock`), Säulenstümpfe `uw_basalt_columns` (Generator
  `basalt_columns`, 1,2–3,5 m, Kalkrotalgen und Tang statt Moos).
- **Bewuchs**: Seeigel und Anemonen überall, Tang und Rotalgen im kühlen Wasser, Korallen auf der Lava im warmen (Flora-Felder
  `temperatureMin`/`temperatureMax`). Wracks, Treibgut und versunkene Säulenhallen kommen auch hier vor.
- Prüfung: `scenecheck` über 13 Meeresszenen: Nur die Polarszene lag über Basalt; nach dem Ausnehmen des Eismeers ändert sich keine
  Aufnahme. Werkzeug `docs/history/underwater/tools/volcfind.cpp` sucht Basaltschelfe; die nächsten liegen ≈ 146 km vom Start entfernt.
Testszene `scenes/volcanic_sea.json`.

## D-U33 – Lavafinger
Vom Nutzer gewählt. Wo Lava ins Meer lief, hinterlässt sie Rücken, die vom Ufer den Hang hinab laufen.
- Neues Feld `fingers` je Meeres-Charakter (`height`, `spacing`, `width`, `share`, `scale`; Längen in m), im Vulkangrund: 2,5 m hoch, alle 35 m,
  in der Hälfte der Gegend (Flecken von 500 m). Die Richtung ist das Gefälle der Planetenkarte.
- **Fallstrick:** Eine Richtung, die sich von Spalte zu Spalte auch nur leicht dreht, verschiebt die Rücken mal den großen Weltkoordinaten um
  Meter: Es entstanden einzelne Spitzen alle 4 m statt Rücken. Darum hat jede Ecke eines 400-m-Rasters eine feste Richtung und einen eigenen
  Ursprung, die Rücken der vier Ecken um eine Spalte werden überblendet. Wer Muster nach einer Richtung ausrichtet, macht es ebenso.
- Geprüft mit einem Höhenschnitt quer zum Hang (`charline`-Werkzeug im Chat): breite Rücken bis ≈ 2,5 m, keine Spitzen mehr.


## D-U34 – Strömungsrinnen mit Schillbänken, Rippeln ohne Spaltenrauschen
Idee aus der Übergabe vom 28.12., vom Nutzer gewählt.
- **Sechste Auflage** (`sea.overlays`, am Ende, damit alle älteren Auflagen ihre Stellen behalten): Sand- und Mischgrund 12–45 m wird zu 35 %
  (Flecken von 2,5 km) zum Charakter `stroemungsrinne` (Gewicht 0, 2–24 °C). Flacher gehen Seegraswiese und Maërl vor.
- **Neues Charakter-Feld `channels`** (Längen in m): Gezeitenströme laufen längs der Küste (quer zum Gefälle des Küstenabstands der Planetenkarte,
  über 8 km gemittelt, leicht schwingend). Rinnen = Nulllinien eines in Strömungsrichtung 8-fach gestreckten Rauschens, 3 m tief, flacher Boden aus
  Schill und Kies (`floor`); an den Rändern **Schillbänke** als lange flache Linsen (0,8 m, 50 m lang, Hälfte der Ränder, `bank`: Schill mit weißen
  Schalen); dazwischen **Sandwellen** (0,6 m, 14 m, steile Seite stromab) und überall **Strömungsrippeln** (0,12 m, 0,9 m, schief), im Rinnenboden schwächer.
  Rinnenboden und Bänke wählen ihr Material in `bedMaterials` aus derselben Funktion `seaChannels`. Dazu Kammmuscheln, Seesterne, Miesmuscheln, Steine;
  Koggen und Langschiffe liegen auch hier.
- **Richtung ohne Spaltenrauschen:** Die Richtung springt auf 32 feste Ausrichtungen (je eine ebene Welle in Weltkoordinaten), die beiden nächsten werden
  überblendet – wie bei den Canyons (D-U14). So dreht sich nichts von Spalte zu Spalte.
- **Fehler der alten Rippeln (D-U5) behoben:** Sie drehten ihre Richtung mit einem Rauschen über 300 m je Spalte; mal den Weltkoordinaten (≈ 10⁵ Voxel)
  sprang die Phase von Spalte zu Spalte: Höhensprünge bis 0,15 m alle 0,1 m statt Rippeln von 1,1 m (Sandgrund, Lagune, Korallengarten, Maërl,
  Seegraswiese, Mündung, Brackwasser). Jetzt dieselben 32 Ausrichtungen (`seaRipple`): glatte Kämme. Gemeinsame Datei: zwei Deklarationen in `WorldGenerator.hpp`.
- `scenecheck` über 14 Meeres- und Seeszenen gegen `main`: Sonst ändert sich nur die Grundhöhe um ≤ 0,1 m (Rippeln); die Aufnahmen `meer_sand` und
  `meer_sand_unter` (`scenes/sea.json`, 14 m) liegen jetzt in einem Feld der Strömungsrinnen.
- Prüfung mit Höhenschnitten: `docs/history/underwater/tools/bedline.cpp` (Grund je 0,1 m), `chanmap.cpp` (Textkarte der Rinnen gegen einen Generator ohne
  `channels`, dazu ein 0,1-m-Schnitt).
Testszene `scenes/channels.json`.

## D-U35 – Lavafinger nur vor junger Lava
Idee aus der Übergabe vom 28.12., vom Nutzer gewählt. Bisher hatte jeder Vulkangrund (D-U32) Lavafinger (D-U33), auch vor altem, grünem
Basaltland, aus dem längst keine Lava mehr ins Meer läuft.
- Neues Feld `fingers.youth`: Die Finger erscheinen nur, wo die Jugend des Vulkanlands (`volcanicYouth`, D-G49) über diesem Wert liegt (weicher
  Rand ab 60 % davon). Sie ist ein Feld aus km-großem Rauschen über den Basaltprovinzen und braucht nur das Gestein der Spalte (`rockMix`); ihr Wert
  auf dem Schelf ist der der nahen Küste. Wert 0,45. Keine Änderung an gemeinsamen Dateien.
- Prüfung mit `docs/history/underwater/tools/fingercheck.cpp` (Anteil der Finger je km² Vulkangrund gegen den Anteil junger Lava an Land ringsum,
  vorher/nachher) und `lavacoast.cpp` (Basaltküsten mit junger Lava, nächste zuerst):
  - Küste der Testszene (−125 km, 95 km), kein junges Land: Finger 0 % statt 16 %.
  - Küste bei (−212 km, −136 km), 33–81 % junge Lava an Land: Finger bleiben (13–40 %), wo das Land alt ist (0–7 %), fallen sie weg.
  - Küste bei (26 km, −10 km) mit Aschenebenen (`ash_plain`, junges Land ohne offene Ströme): ein Teil bleibt (134 statt 511 Spalten).
- Unter Wasser sieht man die Rücken am steilen Inselhang kaum (trüb, steil); geprüft mit Höhenkarte (Rücken ≈ 1 m, alle ≈ 35 m hangab) statt Bild.
Testszene `scenes/volcanic_sea.json` (neue Aufnahme `lavafinger` an der Lavaküste ≈ 250 km NW).

## D-U36 – Strömungsrinnen vor Flussmündungen
Idee aus der Übergabe vom 29.12., vom Nutzer gewählt. Vor der Mündung eines größeren Flusses läuft der Gezeitenstrom stärker; dort sollen die
Strömungsrinnen (D-U34) häufiger, tiefer und auf die Mündung ausgerichtet sein.
- **Mündungsstrom** `WorldGenerator::mouthCurrent(c, x, z, &richtung)`: 0–1 aus denselben Mündungen wie die Brackwasserfahne (D-U23,
  `Hydrology::mouthsNear`), nur `reach`-mal so weit (2,5 × Fahne, höchstens 2,2 km) und runder (1,2 statt 1,8 hinaus). Nur Flüsse ab `minRiver` m Breite
  (10 m, voll ab 14 m): Die Bäche und kleinen Flüsse münden so dicht, dass sonst die ganze Küste Rinnenfeld würde. Mehrere Mündungen addieren sich, die
  Richtungen werden nach Stärke gemittelt.
- Wirkung (`channels.mouths` in `underwater.json`): Das Rinnenfeld nimmt bis `share` (0,55) mehr vom Sand- und Mischgrund und reicht bis `minDepth` (5 m) hinauf
  statt ab 12 m; die Rinnen sind bis `depth` (+80 %) tiefer und `width` (+50 %) breiter und drehen sich zu `turn` (70 %) in die Fließrichtung des Flusses.
  Die Drehung geschieht vor dem Einrasten auf die 32 Ausrichtungen (D-U34), es springt also nichts von Spalte zu Spalte (geprüft mit `chanmap`).
- **Rechenzeit:** Der Suchkasten ist nie größer als der der Fahnen. Ein größerer hätte Hydrologie-Kacheln weit draußen gebaut und den Kachel-Cache
  (48 Kacheln) ständig neu gefüllt: Der erste Versuch mit 4,5 km brauchte für eine 9-km-Karte über 25 Minuten. Weit draußen (Küstenabstand der
  Planetenkarte) wird gar nicht gesucht.
- Gemeinsame Datei: eine Deklaration in `WorldGenerator.hpp`.
- Prüfung: `docs/history/underwater/tools/mouthmap.cpp` (Charakterkarte um eine Mündung mit und ohne `mouths`). Vor dem 12 m breiten Fluss bei (12,2 km, 3,2 km)
  wächst das Rinnenfeld von 9 auf 16 % der Meereszellen, vor einer Mündung bei (27 km, −12 km) von 0 auf 9 %. Die Brackwasserszene (11-m-Fluss) bleibt gleich.
- Die Aufnahmen `meer_sand`/`meer_sand_unter` (`scenes/sea.json`) lagen wieder im Rinnenfeld und liegen jetzt bei (13,84 km, 3,4 km), 10 m tief.
  Neue Aufnahmen in `scenes/channels.json`: `rinne_muendung_*`.

## D-U37 – Schillstreu: farbiger Schill in den Strömungsrinnen
Idee aus der Übergabe vom 28.12. („Schill farbiger, Herzmuscheln, Wellhorn als Struktur“), vom Nutzer gewählt. Der Schill der Strömungsrinnen
(D-U34) war nur Material (`shell_gravel`, `shell_white`): aus der Nähe eine graubeige Fläche.
- **Neue Struktur `uw_shell_drift`** (Generator in `UnderwaterFlora.cpp`): ein Fleck von 0,8–2,2 m, den der Strom zusammengetragen hat. Weiße und graue
  Bruchstücke in Streifen, dazwischen die Farben: Herzmuschel-Klappen (creme, ocker, braun), Wellhornschnecken (ocker mit lachsfarbenem Mund, die Spitze steht
  auf), Schwertmuscheln (olivbraune Striche), rosa Plattmuscheln, blauschwarze Miesmuschelhälften, in jedem dritten Fleck ein blassgelber Wellhorn-Laichballen.
  Sieben neue Materialien am Ende von `materials.json` (`cockle`, `cockle_ochre`, `cockle_brown`, `whelk`, `whelk_mouth`, `razor_shell`, `whelk_eggs`).
- **Flora nach Zone der Rinnen:** Neues Feld `zones` (`sand`, `floor`, `bank`) je Flora-Eintrag, nur für Strömungsrinnen; die Zone kommt aus derselben Funktion wie
  Relief und Material (`seaChannels`). Schillstreu dicht auf den Schillbänken (0,35), locker im Rinnenboden (0,12), selten auf dem Sand dazwischen und im Mischgrund.
- Gemeinsame Dateien: `structures.json` (neue Struktur am Ende), `materials.json` (Materialien am Ende).
Testszene `scenes/channels.json` (`rinne_schill` schaut auf eine Schillbank).

## D-U38 – Strömungsrinnen in Meerengen
Offener Punkt aus der Übergabe vom 31.12., vom Nutzer gewählt. In schmalem Wasser zwischen zwei Küsten wird der Gezeitenstrom zusammengedrängt; dort
sollen die Strömungsrinnen (D-U34) häufiger, tiefer und längs der Enge liegen.
- **Erkennung** `WorldGenerator::straitCurrent(c, x, z, &achse)`: 0–1 aus Knoten je km (pro Thread zwischengespeichert, bilinear). Je Knoten die Breite in
  12 Richtungen (Strahlen über den Küstenabstand der Planetenkarte mit Küstenverschiebung `shoreWarp`, also die Küste, wie die Welt sie zeigt); die schmalste
  ist die Breite der Enge. Enge nur, wenn das Wasser längs der Achse an beiden Enden mindestens `open` × die Breite weiterläuft – sonst Bucht oder Fjordende.
  Stärke fällt von `fullWidthKm` (5) bis `maxWidthKm` (16).
- **Richtung ohne Sprung:** Auf der Mittellinie einer Enge ist das Gefälle des Küstenabstands null, die Richtung der Rinnen (D-U34) sprang dort um 180°. Die
  Achse wird als verdoppelter Winkel gemittelt und zur Seite +x gewählt; nahe Nord–Süd, wo diese Wahl kippt, wird sie nach Norden gewählt und die beiden
  Muster blenden über ein Band ineinander (kein harter Saum).
- Wirkung (`channels.straits` in `underwater.json`): bis `share` (0,5) mehr Rinnenfeld auf Sand- und Mischgrund, von `minDepth` (6 m) bis `maxDepth` (120 m:
  die Sunde zwischen Fjordinseln sind 100–140 m tief), Rinnen `depth` (+60 %) tiefer, `width` (+40 %) breiter, zu `turn` (85 %) auf die Achse gedreht.
- Prüfung: `docs/history/underwater/tools/straitfind.cpp` (Karte der Stärke, stärkste Orte mit Tiefe und Charakter), `mouthmap.cpp x z size cell straits`
  (mit/ohne). In 240 km um den Start 2,1 % der Meereszellen in Engen; im Sund bei (146 km, −50 km) wächst das Rinnenfeld von 2 auf 13 %. Rechenzeit je
  Chunkspalte (`quickbench`) an drei Engen unverändert (Unterschiede im Rauschen).
- Gemeinsame Datei: eine Deklaration in `WorldGenerator.hpp`. Aufnahme `rinne_meerenge` in `scenes/channels.json` (das Wasser dort ist trüb).

## D-U39 – Schillstreu auf Muschelbänken, am Spülsaum und im Watt
Offener Punkt aus der Übergabe vom 31.12., vom Nutzer gewählt. Die Schillstreu (D-U37) lag fast nur in den Strömungsrinnen.
- **Muschelbänke des Mischgrunds** (1–15 m): Schillstreu gruppiert sich dort, wo die Muschelbänke liegen. Neues Flora-Feld `clusterWith`: nimmt das
  Gruppenrauschen einer anderen Struktur (hier `uw_mussel_bed`, gleiche `cluster`). Unter 15 m bleibt die alte, lockere Streu.
- **Spülsaum** (Sand- und Mischgrund 0,05–0,9 m, bei Ebbe frei) und **Watt** (Sand- und Schlickgrund 0,3–2,5 m): nur in kühlem Wasser (`temperatureMax`
  22 bzw. 20 °C), warme Strände haben Korallensand und eigene Flora. Das Watt ist fast ganz knietief, es bekommt beide Einträge.
- Zählung (`docs/history/underwater/tools/shellcount.cpp`): Mischgrund bei (13,35 km, 4 km) 365 Flecken auf 60 m Radius; Watt bei (107,3 km, −36,8 km)
  rund 920 auf 150 m Radius (vorher keine), Schlickgrund vor einer Mündung bei (5,46 km, 22,66 km) 104 auf 100 m.
- Bilder: Watt bei Ebbe (`tide -1.2`) zeigt einzelne Flecken auf dem trockenen Sand, auf dem Mischgrund liegen sie zwischen den Muschelbänken.
- **Nebenbefund Ringe** (Übergabe 31.12., Bild `rinne_muendung_oben`): Die konzentrischen Ringe mit Schaum verschwinden nur mit `waves.surf 0`, nicht mit
  `current.look 0` oder `waves.strength 0`: Sie gehören zur Brandung (D-R33, rendering), nicht zur Flussströmung. An rendering gemeldet.
