# Entscheidungen – Welt, Biome, Strukturen (D-G)

Kurz begründet, damit spätere Änderungen bewusst passieren. Neue Einträge **unten anhängen**, fortlaufend nummeriert.

## D-G1 – Höhleneingänge als explizite Gänge
Das Höhlenrauschen bleibt nahe der Oberfläche geschlossen (Überblendung, D17-Lichtproblem). Eingänge werden deshalb
gezielt gegraben: ein Kandidat je 160-m-Zelle (`caves.entrances` in `worldgen.json`), Typ nach Gelände – steiler Hang
am Meer → Meereshöhle (Gang auf Meereshöhe, teils geflutet), steiler Hang → Höhlenmund oder alter Stollen
(Rechteckprofil, Holzrahmen alle 3 m), flach → Doline (Trichter + Schacht) oder Wurzelhöhle (schräges Loch, darüber
eine uralte Eiche). Jeder Eingang ist eine Knotenkette (Position + Radius) bis 15–35 m Tiefe mit Kammer am Ende, so
trifft er meist das Höhlensystem. Gegraben wird nach Gelände, Gras und Strukturen; eine 1,2-m-Schale um die Öffnung
wird Fels (nahe der Oberfläche teils Moos), Pflanzen darin verschwinden; unter dem Wasserspiegel wird Wasser gesetzt.
Keine Vegetation auf der Öffnung, nicht in Dörfern. Eingänge erscheinen als POI `cave` in `--map`.
Code: `engine/world/CaveEntrances.cpp` (Teil von `WorldGenerator`), Liste je Spalte (`Column::entrances`).

## D-G2 – Inspektor-Abfrage `WorldGenerator::probe`
Für Debug-Werkzeuge (Inspektor unter dem Fadenkreuz) liefert `probe(dvec3 posVoxels)` alles, was der Generator über
eine Stelle weiß, ohne Chunks zu erzeugen: Oberflächenbiom (inkl. `shore`/`wetland`) und reines Klimabiom,
Temperatur/Feuchte, Wasserspiegel und -art (Meer/Fluss/See), Bodenmerkmal (Pfad, alter Weg, Pflaster, Schlamm, Suhle),
Dorf, Tiefe unter der Oberfläche, Untergrundbiom (ab `caves.minDepth`) und einen Höhleneingang, falls der Punkt in
dessen Volumen liegt. Rein und threadsicher; `--map … --pos x,y,z` gibt die Abfrage zum Testen aus.

## D-G3 – Wasserdichte Ufer: Wasserzonen, Uferwall, Überblendung der Hydrologie-Kacheln
Spieltest: Wasser endete an geraden, rechteckigen Kanten, das Ufer dahinter blieb trocken, und man sah unter die
Wasserfläche. Ursache war jede Stelle, an der eine Spalte Wasser hat und die Nachbarspalte trocken ist und tiefer liegt
als der Wasserspiegel (senkrechte Wasserwand). Messung mit Voxel-Nachbarn auf 4 × 4 km um den Ursprung: 1559 Stellen.
1. **Seen** (häufigste Ursache): Seewasser gab es nur, wenn eine der vier Ecken der 8-m-Rasterzelle Seezelle war. Das feine
   Gelände liegt aber auch daneben oft unter dem Seespiegel → Wasser endet an Zellkanten (treppig, rechteckig).
2. **Flüsse**: Wasser nur bis `r + 0,35 · Uferbreite`; lag das Ufer dahinter unter dem Flussspiegel, entstand eine Wand.
3. **Moorpfützen**: Spiegel 5 cm unter dem eigenen Boden; auf Hängen (das 8-m-Raster hält auch steiles Gelände für ein
   verlandetes Becken) war die Fläche schräg und endete in Stufen.
4. **Kachelgrenzen**: ohne Überblendung gerade Kanten (kleinster Anteil, ~1 %).

Lösung (`Hydrology::sample`, `WorldGenerator::compose`):
- Jede Wasserfläche hat eine **stetige Zone**: Seen über ein Abstandsfeld (Chamfer, in Zellen) zur nächsten Seezelle samt
  deren Spiegel, bilinear interpoliert; Zonenrand `lakeReach` (16 m) mit Werterauschen ±6 m, damit kein gerader Damm
  entsteht. Flüsse wie bisher über den Abstand zum Segment.
- In der Zone ist eine Spalte Wasser, wo ihr Boden unter dem Spiegel liegt – das Ufer folgt dem feinen Gelände.
- Außerhalb jeder Zone wird der Boden auf einen **Uferwall** angehoben, falls er darunter läge: Spiegel + `bankHeight`
  am Zonenrand, Abfall `shoreSlope` (0,6) nach außen. Nasse Spalten werden nie angehoben. Damit liegt neben Wasser nie
  trockener Boden unter dem Spiegel.
- **Kachelgrenzen**: in einem Band von ±`seamBlend` (64 m) werden die angrenzenden Kacheln gewichtet gemischt (Erosion,
  Nässe, Seeabstand und -spiegel); Flüsse beider Kacheln zählen, ein Fluss, den nur eine Kachel kennt, läuft in der
  äußeren Bandhälfte schmal aus.
- **Moorpfützen** nur, wo kein Nachbar im Abstand 1 m tiefer liegt als `bogPoolSlope` · 1 m, und nicht in Fluss- oder
  Seezonen.

Ergebnis (4 × 4 km bzw. 3 × 3 km): Wände zu trockenem Boden 1491 → 0 bzw. 978 → 0. Übrig sind nur Stufen zwischen zwei
Wasserspiegeln in Flüssen (40 bzw. 42 Stellen, Kaskaden) – die gehören zu „echte Wasserfälle“ (Roadmap). Kartenaufbau
gleich schnell (5,4 s für 5,2 km). Neue Parameter in `worldgen.json` → `hydrology`: `lakeReach`, `shoreSlope`,
`seamBlend`, `bogPoolSlope`.

## D-G4 – Landschaftsvielfalt: Gruppen, Lichtungen, Bodenflecken, Wege, Kleinrelief, Mikrobiome
Spieltest: Die Landschaft wirkte gleichförmig – jede Art war je Biom mit fester Dichte gleichmäßig gestreut, Gras überall
gleich dicht, Gelände unterhalb der Hügel nur mit ±0,45 m Rauschen. Alles bleibt eine reine Funktion der Position
(kein Zustand, parallel erzeugbar); Parameter in `worldgen.json` und `biomes.json`.
- **Gruppen statt Streuung**: Jeder Vegetationseintrag hat ein eigenes Rauschfeld (`cluster` in m, `clump` 0..1,
  Standard je Ebene in `vegetationLayers`). Die Dichte wird mit einem kontrastreichen, auf Mittelwert 1 normierten
  Faktor multipliziert → Baumgruppen, Lücken, Pilz- und Blumennester bei gleicher mittlerer Dichte.
- **Lichtungen** (`clearings` je Biom): Ebenen mit `role: canopy` dünnen in Lichtungen aus, `role: understory` wird an
  ihrem Rand dichter (`edgeBoost`), unter geschlossenem Dach wächst weniger Gras (`canopyGrass`). Ruinen und Felsen in
  der Baumebene tragen `"clearing": false`.
- **Bodenbewuchs**: Grasdichte schwankt (`grass.variation`, Standard 0,4), `groundPatches` legen Moos, lose Erde, Laub
  oder Kies in Flecken mit weniger Gras; Blumen wachsen in Gruppen (`flowers.clump`, Standard 0,7) mit einer
  vorherrschenden Farbe je 2,5-m-Zelle.
- **Wege**: Trampelpfade sind eingetreten (`trailDepth`, ungleichmäßig), alte Wege sind Karrenwege mit zwei Spuren
  (`rutDepth`), Grasstreifen in der Mitte, Kopfsteinresten nur außerhalb des Streifens; lose Steine (`stoneChance`),
  hohes Gras und mehr Blumen am Rand (`vergeWidth`). Pfützen (`puddleShare`, `puddleDepth`) nur auf flachen Wegstellen;
  ihr Spiegel liegt knapp unter dem umgebenden Weg, damit sie dicht sind (D-G3).
- **Kleinrelief** (`relief`): Mulden und Kuppen (~26 m, bis 0,7 m tief / 0,55 m hoch) aus zwei Oktaven, nur in den
  Ausläufern der Verteilung (`share`), vor der Hydrologie addiert – Ufer bleiben dadurch wasserdicht; zum Meer hin aus.
- **Mikrobiome** (`patches` je Biom): Varianten des Bioms (dessen JSON mit den Schlüsseln des Patches überschrieben,
  `vegetationExtra` ergänzt), gewählt über ein eigenes Rauschfeld mit ausgefranstem Rand; `share` wird über gemessene
  Quantile des Rauschens in eine Schwelle umgerechnet. Sie sind normale Biome (Index in `Column::biome`, Karte, Inspektor),
  `rootBiome()` führt sie für Dörfer, POIs und Untergrund-Affinität auf ihr Biom zurück. Bisher: Mohnfeld, Magerrasen,
  Hutewiese (Wiese); Farnsenke, Buchenhalle, Windwurf (Wald); Heidelbeerteppich (Birkenwald); Moosblöcke, Heide (Taiga).
- **Würze**: seltene Einzelstücke über `pointsOfInterest` (Solitäreiche auf Wiesen, Hexenringe im Wald); neue
  Pflanzen Heidekraut, Heidelbeere, Fingerhut, Lupinen (Materialien am Ende von `materials.json`).
Kosten: Rauschen als schlankes 2D-Wertrauschen (4 Hashes), zweite Oktaven nur nahe der Schwelle; Chunk-Generierung
+13–24 % gegenüber vor D-G3, überwiegend durch mehr Inhalt (Pflanzen, Strukturen).

## D-G5 – Standortfelder: Feuchte, Boden, Exposition je Spalte
Grundlage für „Natürliche Zusammenhänge“ (Roadmap „Welt mit Charakter“, Punkt 1): Pflanzen sollen Ursachen folgen statt
fester Dichten je Biom. `WorldGenerator::siteAt(x, z)` liefert als reine Funktion ein `SiteInfo` (`engine/world/Site.hpp`):
- **Grobes Gelände aus der Hydrologie-Kachel** (8-m-Raster, beim Kachelbau mitgerechnet, +7 % Bauzeit): Abflussindex
  `flow` (Logarithmus der Einzugsfläche zwischen Grat und Bachschwelle), Gefälle über ±1 Zelle (Exposition und Hangneigung
  ohne Rauschen des Feinreliefs) und Chamfer-Abstand zum nächsten Bach-/Fluss- oder Seefeld (bis ~100 m). `Hydrology::sample`
  liefert sie mit, `compose` reicht sie durch – keine zusätzlichen Rauschabfragen.
- **Exposition** `north` (−1 Süd … +1 Nord, Norden = −z wie Himmel und Wind), erst ab merklichem Gefälle.
- **Boden**: Sandebenen (großes Wertrauschen, Flächenanteil `sandShare`, ausgefranster Rand) und niedrige Flussterrassen →
  Sand; steile Hänge → flachgründig/Fels (`rockSlope`); verlandete Senken (Hydrologie `wet`) → Torf; sonst Lehm.
- **Feuchte** = Grundwert + Klimafeuchte + Wassernähe (nur, wenn nicht weit darüber) + Abfluss + Nordlage − Sand/Fels;
  Torf zieht gegen 1. Gewichte in `worldgen.json` → `site`.

Verwendung:
- `structures.json` → `"site"` je Art: weiche Fenster auf `moisture`, `sand`, `rock`, `peat`, `north`, `waterDist`
  (`[lo, hi(, Randbreite)]`), Dichtefaktor `mix(outside, inside, Zugehörigkeit)`. Weil die Arten einer Zelle per Würfelwurf
  nacheinander gewählt werden, verschiebt das die Mischung ohne neue Platzierungslogik: Erle (neu, `tree_broadleaf` mit
  eigener Rinde/Laub) nur bei Feuchte ≥ 0,7 (Bäche, Ufer, Bruchwald), Kiefer ×3 auf Sand, Eiche/Buche/Ahorn meiden Sand,
  Fichte bevorzugt Nordhänge, Farne/Pilze feuchte Stellen, Heide/Heidelbeere Sand, Blumen/Wacholder trockene Südlagen,
  Felsen flachgründige Hänge. `nearWater` zählt jetzt auch den Abstand zu Bächen und Seen (< 14 m, nicht steil).
- `groundPatches` → `"site"`: Fleck nur auf passendem Standort (Waldsand `sand_forest` auf Sand, Moos an Nordhängen und
  auf nassem Boden).
- Spalten speichern `moisture`/`soil` (für Moos an Stämmen, Nebel in Senken, Tiere); Inspektor und `--map … --pos` zeigen
  die Werte, Kartenebenen `moisture`, `soil`, `aspect` (`--map-layer`, Ingame-Karte).

Kosten: Chunk-Generierung +5–10 % (mehr Inhalt, Standort nur je Kandidat mit Regel und je Spalte), Hydrologie-Kachel +7 %.
Testszene `scenes/site.json` (Bach in der Taiga, Sandwald, Nordhang).

## D-G6 – Moos an der Nordseite, Begleiter (Pilze am Totholz)
Roadmap „Welt mit Charakter“, Punkt 1, zweiter Teil; baut auf den Standortfeldern (D-G5) auf.
- **Moos beim Stempeln**: Jede Vegetationsplatzierung trägt eine Moosstärke (`Placement::moss`, aus der Standortfeuchte
  im Bereich `moss.moisture`, an Nordhängen etwas mehr). Beim Stempeln wird ein Voxel aus einem der Materialien in
  `worldgen.json` → `moss.on` (Rinden, Totholz, Steine, Mauersteine) zu Moos, wenn seine Nordseite (−z) **im Modell selbst**
  frei ist – so hängt das Ergebnis nicht von Chunkgrenzen oder Nachbarstrukturen ab und ist auf allen LOD-Ebenen gleich.
  Oberseiten (liegende Stämme, Felsen) mit Gewicht `top`; an Stämmen nimmt es bis `height` (1,8 m) ab; Flecken über ein
  Wertrauschen (`patchSize`) plus etwas Körnung. Kein Umbau der Modelle, keine Varianten je Himmelsrichtung nötig.
- **Begleiter** (`structures.json` → `"companions"`): kleine Strukturen um eine platzierte Struktur, deterministisch aus deren
  Anker. Jede Spalte, die den Wirt sammelt, sammelt dieselben Begleiter; der Suchradius der Ebene wird dafür um
  Abstand + Radius des Begleiters angehoben. Chance × Standortfaktor des Begleiters (feucht → mehr Pilze), nur auf Ebene
  ≤ `maxLevel` (1), nicht im Wasser und nicht auf Wegen. Bisher: Pilze an liegenden Stämmen, Stümpfen und Baumleichen.
Kosten: Chunk-Generierung unverändert (innerhalb der Messstreuung). Testszene `scenes/moss.json`.

## D-G7 – Wildwechsel zum Wasser entlang des Abflussbaums
Roadmap „Welt mit Charakter“, Punkt 1, dritter Teil. Tiere laufen zum Wasser bergab und nehmen dabei den bequemsten Weg,
den auch das Wasser nimmt; Pfade verschiedener Herkunft laufen zur Tränke zusammen. Genau das liefert der Abflussbaum der
Hydrologie-Kachel (D27), deshalb entstehen die Wildwechsel beim Kachelbau:
- Ein Startpunkt je `spacing` (56 m) mit `chance` im Kachelkern; von dort den Empfängern (8-m-Raster) folgen, bis die
  nächste Zelle Bach, Fluss, See oder Meer ist (höchstens `maxLength`, nie steiler als `maxSlope` zwischen zwei Zellen –
  sonst kein Pfad). Wie bei Flüssen endet jeder Pfad an der ersten schon gezeichneten Zelle (Einmündung); die Breite
  wächst mit der Zahl der Pfade, die eine Zelle nutzen. Seitlicher Versatz je Zelle (gehasht, für zusammenlaufende Pfade
  gleich) und Chaikin-Glättung gegen das D8-Zickzack.
- Der Generator fragt je Spalte `Hydrology::gameTrail` (Abstand zur Mittellinie, Halbbreite) und behandelt das Ergebnis wie
  einen Trampelpfad (`COL_TRAIL`, Mitte kahl, eingetreten, Pfützen) – nur auf Ebene ≤ 2 und nur, wenn ein Pfad den
  Spaltenblock überhaupt berührt (`gameTrailsInBox`). Je Biom `ground.gameTrails` (Breitenfaktor, Standard 1, wo es
  Trampelpfade gibt); am Strand, im Moor usw. keine.
- Eigenes 16-m-Bucket-Raster für die vielen kurzen Segmente und ein kleiner Kachel-Cache je Thread: mit 64-m-Buckets kostete
  die Abfrage +6–9 % Chunk-Generierung, jetzt ≈ 1 % (Messstreuung). Ein Pfad reicht höchstens `trailReach` über seinen
  Kachelkern hinaus, deshalb fragt eine Stelle nahe einer Kachelgrenze auch die Nachbarkachel ab.
- `WorldGenerator::gameTrailsNear(center, radius)` liefert die Pfade als Polylinien – für Tierwege zur Tränke (creatures)
  und spätere Kartenanzeige.
Testszene `scenes/trails.json`.

## D-G8 – Kanten und Übergänge: Waldmantel, Schilfgürtel, Geröll am Hangfuß
Roadmap „Welt mit Charakter“, Punkt 2. Biomgrenzen sollen eigene Zonen bilden statt harter Wechsel.
- **Kantenstärke `edge`** (`SiteInfo::edge`, `WorldGenerator::edgeAt`): Biome tragen `"canopy": true` (Wald, Birkenwald,
  Taiga). Für eine Stelle wird der Abstand im Klimaraum (Temperatur/Feuchte wie `selectBiome` sie sieht) zur nächsten
  Klimabox eines Bioms der anderen Art bestimmt und über den örtlichen Gradienten der Klimarauschfelder (4 Punktabfragen) in
  Meter umgerechnet; ein `selectBiome` am nächsten Punkt prüft, ob dort wirklich die andere Art gewinnt. Bis `edgeReach`
  (18 m) fällt der Wert von 1 auf 0. Kein Abtasten von Nachbarspalten, daher billig; berechnet nur, wenn eine Regel ein
  `edge`-Fenster hat. Höhengrenzen (Baumgrenze) zählen noch nicht.
- **Regeln je Vegetationseintrag** (`biomes.json` → `vegetation[].site`, zusätzlich zur Regel der Struktur): so wachsen am
  Waldrand Büsche, große Büsche und Jungbäume (Waldmantel, `clearing: false`), auf der Wiesenseite Büsche, einzelne Birken,
  Fingerhut und Farn (Saum) – mit `"outside": 0` nur dort.
- **Schilfgürtel**: neue Struktur `reed_belt` (Schilf im Stillwasser 0,05–0,9 m tief), dicht und in Gruppen in den
  Klimabiomen; deren Spalten liegen im flachen Wasser (das Uferbiom beginnt erst 0,1 m unter dem Spiegel).
- **Geröll am Hangfuß** (`SiteInfo::scree`, Hydrologie-Kachel): eine Zelle ist Hangfuß, wenn sie selbst flach ist und eine
  höhere Nachbarzelle (bis 2 Zellen) steil. Dort Kies als `groundPatch` (`"site": {"scree": …}`), kleine Steine und Felsen.
- **Würfelwurf nur über passende Einträge**: Bisher nahmen Wasserpflanzen (Seerosen, Laichkraut …) auch an Land am Wurf
  teil und wurden danach verworfen – in Wald und Wiese gingen so ~12 % der Würfe der Bodenebene verloren, ein dichter
  Schilfgürtel hätte 75 % gekostet. Jetzt zählen Wasserpflanzen nur bei passender Wassertiefe, Landpflanzen nur an Land.
  Dadurch etwas mehr Kleinpflanzen an Land.
- Neue Bodenflecken werden **hinten** an `groundPatches` angehängt: Das Rauschfeld eines Flecks hängt von seinem Index ab,
  vorn eingefügte Einträge verschieben sonst alle vorhandenen Flecken.
Kosten: Chunk-Generierung unverändert (Messstreuung). Testszene `scenes/edges.json`.


## D-G9 – Alter und Zerfall: Bestandsalter, umgestürzte Riesen, Efeu, Hohlwege
Roadmap „Welt mit Charakter“, Punkt 3.
- **Bestandsalter** `SiteInfo::age` (0 junger Aufwuchs … 1 Altbestand): großflächiges Wertrauschen (`site.ageScale`,
  260 m), zu beiden Enden gestreckt. Regelfenster `age` in `"site"`. Junge Eichen/Buchen (`oak_young`, `beech_young`,
  kleine Varianten von `tree_broadleaf`) und `spruce_small` wachsen in jungen Beständen, alte Eichen, Totholz und
  Baumleichen in alten; normale Eichen werden im jungen Bestand seltener.
- **Umgestürzte Riesen** (`fallen_giant`): liegender Großstamm (`fallen_log` mit `rootPlate`: aufgestellter Wurzelteller
  aus Erde mit Wurzelsträngen am Stammfuß) in Altbeständen. Über Begleiter (D-G6) wachsen daneben Jungbäume (Birke,
  junge Fichte; `maxLevel` 7, damit sie auch von weitem stehen), Büsche, Farne und Pilze.
- **Efeu** (`"cover"` je Struktur): beim Stempeln wachsen auf im Modell freien Seitenflächen von unten nach oben
  senkrechte Stränge (Rauschen entlang der Wand gestaucht in der Höhe), Anteil `amount`, Ausdünnen bis `height`.
  Die Menge skaliert mit der Standortfeuchte am Anker (`moisture`-Bereich, einmal je Stempelaufruf) – keine Ranken in den
  Badlands. Bisher an Mauerresten und Ruinen; neue Materialien `ivy`, `ivy_light`.
- **Hohlwege**: alte Wege an Hängen (grobes Gefälle `hollowWaySlope`) schneiden sich bis `hollowWayDepth` (1,3 m) mit
  steilen Böschungen ins Gelände (Breite `hollowWayWidth` × Wegbreite). Platzierungen meiden die Böschungen
  (`onGroundFeature` prüft die Absenkung).
- Offen: „Spuren früherer Edits“ brauchen gespeicherte Edits (Persistenz), daher noch nicht.
Kosten: Chunk-Generierung +2–6 % (mehr Inhalt: Riesen mit Begleitern, Jungbäume). Testszene `scenes/age.json`.

## D-G10 – Großformen I: Findlingsfelder, Felsbögen, Felsnadeln als Felder von Sehenswürdigkeiten
Roadmap „Welt mit Charakter“, Punkt 4, erster Teil (Klammen, Tafelberge, Wasserfälle, Karstquellen folgen als Gelände).
Orientierungspunkte, die man von Weitem sieht, als große gestempelte Strukturen; POIs stehen auf allen LOD-Ebenen.
- **Neue Generatoren** (`Generators.cpp`, Abschnitt „landforms“): `erratic` (Findling: gerundeter Granitblock mit
  wenigen Schliffflächen, manchmal durch Frost gespalten), `rock_arch` (Felsrippe aus Schichtgestein mit
  ausgewittertem Fenster, Sohle als flache Mulde), `rock_needle` (schlanke, sich verjüngende Felsnadel mit Simsen an
  harten Schichten, optional mit Deckstein = Hoodoo). Formen sind Felder (`ModelBuilder::field`) mit billigen
  Ausschlussprüfungen vor dem Rauschen; Schichten über `Strata` (wellige Bänder), Krusten über `weatherSurface`
  (Flechten an allen freien Flächen, Moos oben). Bögen und Nadeln reichen 6–10 m unter den Anker (Sockel) und stehen
  deshalb auch an Hängen, ohne zu schweben.
- **Strukturen** (`structures.json`): `erratic`, `erratic_giant`, `rock_arch` (Sandstein), `rock_arch_stone` (Gebirge),
  `rock_needle` (18–34 m, über den Baumkronen), `hoodoo` (Sandstein mit Deckstein). Neue Materialien `granite`,
  `granite_dark`, `lichen`, `lichen_yellow` (am Ende von `materials.json`, Akustik „stone“).
- **POIs als Felder** (`worldgen.json` → `pointsOfInterest`): `structures` (Liste, je Mitglied gewürfelt; Wiederholung =
  Gewicht), `count` (Mitglieder), `spread` (Radius, höchstens halbe Zellgröße), `groups` (lose Gruppen, 0 = count/6+1),
  `slope` (Fenster für das grobe Gefälle), `site` (Standortregel D-G5 als Chancenfaktor), `footprint` (Anker = mittlerer
  Boden unter dem Modell statt Mitte), `kind` (Art für Abfragen), `label` (Anzeigename auf der Karte und für `tp`,
  bis Punkt 8 eigene Namen liefert). Jedes Mitglied reserviert nur seinen
  eigenen Kreis (`reserved`), ein Findlingsfeld rodet also nicht den Wald, in dem es liegt. Mitglieder meiden Wasser,
  Wege, Dörfer und einander. `pointsOfInterest` meldet ein Feld einmal (Mitte, `kind`). Neue POI-Arten werden **hinten**
  angehängt (der Zufallssamen hängt am Index); Einzel-POIs ziehen ihre Zufallszahlen wie bisher, Türme, Steinkreise usw.
  bleiben gleich. Sie tragen jetzt Moos an der Nordseite (D-G6) wie Vegetation.
  Bisher: Findlingsfelder (12–24 Blöcke, Wiese/Wald/Taiga), einzelne Riesenfindlinge, Felsbögen (Badlands, Tafelspitzen,
  Gebirge), Felsnadeln (1–4, Gebirge/Taiga/Schnee, mäßige Hänge), Hoodoo-Gruppen (Badlands).
- **Backen parallel über alle Strukturen** (`StructureLibrary::load`): bisher nacheinander je Struktur (nur Varianten
  parallel); jetzt verteilt ein kleiner Pool alle Varianten aller Strukturen auf die Kerne, Ergebnis in festen Plätzen
  (unabhängig von der Reihenfolge). Log nennt die teuerste Struktur.
- **Reservierungen je Spalte**: `reservedCircles` sammelt die Kreise der Dörfer und POI-Mitglieder einmal je
  Spaltenblock; vorher fragte jeder Vegetationskandidat alle POI-Arten × 9 Zellen ab (je hinter dem Mutex) – mit den
  neuen Arten kostete das ≈ +10–14 % Chunk-Generierung, jetzt nichts mehr.
Kosten: Backen beim Start 3,6 → 4,0 s (4 Kerne, 4 LOD-Ebenen; nacheinander wären es ≈ 6 s), Strukturspeicher
166 → 215 MB (Bögen und Nadeln sind groß; je 2 bzw. 4 Varianten). Chunk-Generierung unverändert (Messstreuung), auch an Orten mit Landmarken. Testszene
`scenes/landmarks.json`, Bookmarks `findlingsfeld`, `felsbogen`, `hoodoos`, `felsnadel`.

## D-G11 – Großformen II: Tafelberge als Teil des Grundgeländes
Roadmap „Welt mit Charakter“, Punkt 4. Tafelberge (Plateau, Steilwand mit Simsen, Schutthalde) sind Orientierungspunkte
über Kilometer. Sie sind **Gelände**, keine Struktur: `mesaHeight` (`engine/world/Mesas.cpp`) wirkt direkt nach
`baseHeight` – im Hydrologie-Raster (BaseFn), in `terrainAt` und in `compose` –, also vor Relief, Erosion und Flüssen.
Folgen: Flüsse fließen um den Berg, die Erosion kerbt seine Kanten, Bäche entspringen am Fuß, die Geröllregel (D-G8)
findet den Hangfuß, Dörfer stehen nur auf dem Plateau (ihre Höhenprüfung schließt die Wand aus).
- **Form**: eine Chance je Zelle (`mesas.cellSize`, 1,5 km). Mitte und Radius kommen nur aus dem Zellen-Hash, deshalb
  verwirft eine Spalte ferne Zellen ohne Rauschabfrage; nur Zellen in Reichweite bauen (und cachen) die volle
  Beschreibung (Grundhöhe und Klima an der Mitte). Umriss: Ellipse (Streckung bis `stretch`, Richtung zufällig) mit
  Buchten und Spornen aus drei Rauschoktaven (`ragged`). Plateau fast flach (leichte Wölbung, sanftes Wellen), Kante bei
  Grundhöhe der Mitte + `rise`. Steilwand: `cliffShare` des Anstiegs mit `cliffSlope`, in Simsen von `ledge` m
  (wie die Terrassen der Badlands). Darunter eine konkave Schutthalde mit `apronSlope` bis ins Umland. Ergebnis =
  max(Umland, Profil): höheres Gelände ragt durch.
- **Klima**: Fenster für Temperatur/Feuchte an der Mitte, nicht im Gebirge (`maxMountain`), nicht am Meer (`minHeight`).
- **Biome sehen die Höhe ohne Tafelberg** (`Composed::lift`): Sonst würde fast jedes Plateau zum grauen Gebirgsbiom.
  So trägt es Wald, Wiese oder Badlands der Umgebung wie echte Tafelberge; die Wände zeigen Fels über die Hangregel
  (`cliffSlope` der Biome). Gilt für `compose`, `surfaceAt`, `climateAt`, `sampleSurfaceGrid` und die Waldkanten (D-G8).
- **Abfrage**: `mesasNear(box)` (Mitte, Plateauhöhe); `pointsOfInterest` meldet sie als `mesa` / „Tafelberg“ (`pois`,
  `tp tafelberg`, Karte).

## D-G12 – Großformen III: Klammen
Roadmap „Welt mit Charakter“, Punkt 4. Eine Klamm ist eine schmale, tiefe Felsspalte, durch die ein Bach läuft. Die
Erosion der Hydrologie (8-m-Raster, Stream Power) gräbt dagegen immer V-Täler, und die Uferböschung (`bankSlope`) legt
jede Rinne flach. Klammen entstehen deshalb gezielt in der Hydrologie-Kachel (`hydrology.gorges`):
- **Erkennung beim Kachelbau**, je Knoten eines Flusslaufs: das erodierte Grobgelände in `band` (40 m) quer zum Fluss
  auf beiden Seiten. Der niedrigere Rand liegt `depth` (10–20 m) über dem Wasser, und auf halbem Weg ist das Gelände
  schon deutlich höher (kein einseitiger Hang): Der Bach schneidet durch einen Rücken. Breite Flüsse (> `maxWidth`) nie;
  an der Quelle nie (Anstieg über die ersten Knoten). Die Stärke wird entlang des Laufs geglättet und je Segment
  gespeichert (`ga/gb`, Randhöhe `rimA/rimB`).
- **Form beim Abtasten** (`sampleRivers`): erst wird im Band das grobe Gelände bis zur Randhöhe angehoben (das Feinrelief
  bleibt obenauf, die Kachel speichert dafür das erodierte Grobgelände `coarse`), dann schneidet die normale Rinne mit
  fast senkrechten Wänden (`wall`) statt einer breiten Böschung ein. Ergebnis: 3–6 m breite, 20–40 m tiefe Spalten; das
  Wasser fällt darin in Stufen (Wasserfälle folgen).
- Klammen sind selten: Die meisten Bäche fließen um die Gebirgsstöcke herum oder in breiten Tälern. Gefunden werden sie
  über die Kartendifferenz (`--map-layer height` alt/neu) oder die Testszene `scenes/gorges.json`.
Kosten: Hydrologie-Kachel ≈ +5 % (290 → 310 ms, Speicher +0,5 MB je Kachel), Chunk-Generierung unverändert.

## D-G13 – Großformen IV: Wasserfälle
Roadmap „Welt mit Charakter“, Punkt 4. Bisher fiel das Wasser in steilen Abschnitten als gleichmäßige Stromschnelle (der
Spiegel wird zwischen den Knoten linear überblendet). Wasserfälle entstehen jetzt in der Hydrologie-Kachel
(`hydrology.waterfalls`):
- **Stufen statt Rampen**: Je Flusslauf werden Abschnitte mit Wassergefälle ≥ `slope` (8 %) zu einer Treppe aus Fällen
  von `height` (3–12 m, gehasht) zusammengefasst: An der Stufe fällt der Spiegel senkrecht (Segment `step`, Wechsel in
  der Segmentmitte = Abrisskante), dazwischen ist er flach; die Rinne schneidet dafür unterhalb tiefer ein. Zu kleine Reste
  bleiben Stromschnelle. Unter jedem Fall ein Tosbecken (`plungeDepth` tiefer, `plungeWiden` breiter über
  `plungeLength`) und Felswände (wie bei Klammen, D-G12) um Kante und Becken.
- **Wasserdicht** (D-G3): Ufer nehmen je Spalte den höchsten Spiegel naher Abschnitte. Abschnitte kurz vor einer Kante
  (`beforeFall`) zählen deshalb unterhalb der Kante weder für Wasser noch für Uferwall, sonst trügen sie das obere Wasser
  über die Kante ins Becken.
- **Sichtbar ohne Shader-Änderung**: Spalten bis `curtain` (0,6 m, mindestens ein Voxel der Ebene) unterhalb der Kante
  bekommen vom Becken bis zur Kante einen Vorhang aus `waterfall` mit senkrechten Schlieren aus `waterfall_dark`;
  das Becken trägt im Umkreis `foam` Schaum (`water_foam`). Alle drei sind Pflanzen-Materialien (sichtbar, ohne
  Kollision, Akustik „water“). Bewegung und Gischt sind Sache des Renderings.
- **Abfrage** `WorldGenerator::waterfallsNear(center, radius)` → Kante (x, Spiegel oben, z), Fallhöhe, Breite,
  Fließrichtung; für Rendering (Bewegung, Gischt), Sound (Rauschen) und Karte. Fälle ab `poiDrop` (6 m) sind POIs
  („Wasserfall“, `pois`, `tp wasserfall`). Jede Kachel meldet nur Kanten in ihrem Kern (keine Doppelten).
Häufigkeit: ≈ 1 Fall je 1,3 km² (2–12 m); in Klammen stufen sich die Bäche ebenfalls. Kosten: Hydrologie-Kachel
zusammen mit den Klammen ≈ +8 %, Chunk-Generierung unverändert. Testszene `scenes/waterfalls.json`.

## D-G14 – Großformen V: Karstquellen (Quelltöpfe)
Roadmap „Welt mit Charakter“, Punkt 4, letzter Teil; Grundlage für Punkt 7 („Quelltopf unter uralter Linde“).
Ein Quelltopf ist eine runde, tiefe Quelle, aus der ein Bach abfließt. Er entsteht in der Hydrologie-Kachel
(`hydrology.springs`) an der Quelle eines Bachlaufs:
- **Ort**: Quellzelle eines Laufs (Kopf ohne Zuflüsse), nicht in einem See, über dem Meer, und am Fuß eines Hangs:
  In `probe` (24 m) Abstand liegt das Gelände rundum höchstens `rise` (4 m) höher, in mindestens drei von acht
  Richtungen halb so hoch. Der Bach muss mindestens 8 Zellen (64 m) frei abfließen, sonst wäre es nur ein Zulauf zum
  See. Dann mit `chance` (gehasht je Quelle) ein Topf.
- **Form**: runder Topf mit `radius` (2,5–6,5 m, leicht ausgefranst) und `depth` (2,5–6 m), steile Wände
  (Profil 1 − q⁴); Wasser auf dem Quellspiegel; außen der übliche Uferwall (D-G3). Die Kachel speichert die Töpfe in
  einem eigenen Bucket-Raster.
- **Material**: unter Wasser dunkler Fels (`bedMaterial`, das Wasser wirkt tiefer), am Rand aufgebrochener Kalk
  (`material`, Rauschen über 1,2 m).
- **Abfrage** `WorldGenerator::springsNear(center, radius)` → Mitte (x, Spiegel, z), Radius, Tiefe; Töpfe ab
  `poiRadius` (4 m) sind POIs („Quelltopf“).
Häufigkeit ≈ 1 je 2–3 km². Kosten: Hydrologie-Kachel und Chunk-Generierung unverändert (Messstreuung). Testszene
`scenes/springs.json`.

## D-G15 – Handgemachte Bausteine I: Plätze, Hochsitz, Köhlerplatz
Roadmap „Welt mit Charakter“, Punkt 5, erster Teil. Wunsch des Nutzers: Orte von Menschen im Wald, mittelalterlich,
märchenhaft, detailreich und mit ihrer nahen Umgebung. Jeder Ort ist **ein** komponiertes Modell (Bauwerk + Boden +
Kleinkram + Pflanzen), Vorderseite −Z, Anker = Mitte des Platzes; Bodenfarbe liegt im Modell bei y = −1
(`replaceSolid`). So bleibt die Anordnung gestaltet statt zufällig gestreut, und alles kommt mit der Mip-Kette in die
LOD-Ebenen.
- **Plätze** (`pointsOfInterest` → `pad`, `padBlend`, `padGrass`): Das Gelände wird im Radius `pad` (m) auf die
  mittlere Höhe unter dem Ort gezogen (Mittel aus Mitte + Ring bei 0,6 × `pad`) und über `padBlend` weich ausgeblendet;
  auf dem Platz wächst Gras mit Faktor `padGrass`. `settle()` = Dörfer + Plätze; `buildPoi` benutzt
  `settleVillages()` (sonst würde ein Platz beim Bau sich selbst abfragen). Spalten und Kartenkacheln sammeln die
  Plätze einmal je Block (`padsNear`, wie die Dörfer); nur POI-Arten mit `pad` werden abgefragt (`padPoiTypes_`).
  Ein Platz gehört zu einer Einzel-POI (`count` 1).
- **Ausrichtung** (`face`): `downhill` dreht die Vorderseite hangabwärts (grobes Gefälle), `open` zum offenen Land
  (acht Richtungen in 25 m: Kronendach-Biome, durch Lichtungen ausgedünnt, zählen als Wald). Die Zufallsdrehung wird
  weiter gezogen, damit die Zufallsfolge der POI gleich bleibt. `site`-Regeln mit `edge` rechnen bei POIs jetzt die
  Waldkante (`edgeAt`) wirklich aus.
- **Hochsitz** (`hunting_stand`, „Hochsitz“): vier gespreizte Rundholzbeine bis 1 m unter den Anker (Hänge),
  Kanzel aus verwitterten Brettern (`planks_old`) mit Fugen, Sehschlitz nach vorn, Tür und Leiter hinten, Streben,
  Pultdach aus Schindeln (`shingles`) mit Moos, Nistkasten am Bein, Salzlecke auf einem Stumpf 5–7 m davor. Alte
  Stände (Zufall je Variante) neigen sich, verlieren Bretter, Sprossen und Schindeln; Efeu (`cover`) an den Beinen.
  Platz: Waldkante (`site.edge` ≥ 0,3) in Wiese/Wald/Taiga, flach (`slope` ≤ 0,2), Vorderseite `open`, `footprint`.
- **Köhlerplatz** (`charcoal_site`, „Köhlerplatz“): runder Platz aus Kohleerde (`charcoal_soil`, ausgefranster Rand),
  Meiler als Erdkuppel mit rußiger Decke und Sodenresten, eine Flanke aufgebrochen bis auf die verkohlten Scheite
  (`charcoal`), Leiter am Meiler; Köhlerhütte als Stangenkegel mit Rinde und Soden, Rauchloch und Strohlager;
  Feuerstelle mit Steinkranz, Dreibein und Kessel, Bank aus einem Stamm; Holzstöße (Meterholz) am Rand;
  Weidenröschen (`fireweed`) wächst in Trupps am Brandrand, ein Hexenring aus Fliegenpilzen etwas abseits. Platz:
  Altbestand (`site.age` ≥ 0,55) in Wald/Taiga/Buchenhalle, flach, `pad` 9 m, Hütte hangabwärts.
- Neue Materialien am Ende von `materials.json`: `planks_old`, `shingles`, `charcoal_soil`, `charcoal`, `fireweed`.
Häufigkeit (4 km um den Ursprung): Hochsitze ≈ 1 je 2,6 km² (nur an Waldkanten), Köhlerplätze ≈ 1 je 4,5 km². Kosten: Chunk-Generierung unverändert
(3 × 3 Läufe abwechselnd: alt 671–805 ms, neu 682–857 ms, reine Streuung). Testszene
`scenes/homesteads.json`. Offen: Pfade zu den Orten (folgt mit dem Einsiedler), Rauch über Meilern (Rendering).

## D-G16 – Handgemachte Bausteine II: Einsiedlerklause und verlassener Hof
Roadmap „Welt mit Charakter“, Punkt 5, zweiter Teil; Bauweise wie D-G15 (ein komponiertes Modell je Ort, Platz `pad`,
Ausrichtung `face`).
- **Einsiedlerklause** (`hermitage`, „Einsiedlerklause“): kleine Fachwerkhütte auf einem Feldsteinsockel, Gefache aus
  Lehm (`daub`), wo er abgefallen ist, sieht man das Flechtwerk (`wattle`); steiles Reetdach mit Moos und bemoostem
  First, schiefer Feldsteinkamin; drei runde Butzenfenster mit Bleikreuz, die warm leuchten (`window_warm`,
  Eigenleuchten 1,4 – nachts ein Licht im Wald), Laterne neben der angelehnten Tür, Kräuterbündel unter dem Vordach,
  Bank. Kräutergarten hinter einem geflochtenen Zaun (Lavendel, Ringelblumen, Kamille, Kohl in Reihen, Fingerhut und
  Stockrosen am Zaun), Strohbienenkörbe auf einem Bänkchen, Holzstoß an der Wand, Regenfass mit Eisenreifen,
  Trittsteine hinunter zu einem Bildstock mit Kerze. Efeu an Sockel und Wänden (`cover`). Platz: Wald, Wiese,
  Waldweide in Wassernähe (`site.waterDist` 0–70 m, weich 25 m), flach, `pad` 8 m, Vorderseite hangabwärts (meist
  zum Wasser).
- **Verlassener Hof** (`farmstead`, „Verlassener Hof“, eine mittelalterliche Wüstung): Erdgeschoss eines Wohnstallhauses
  aus Feldstein (Trockenmauer-Helfer `stoneWall`) mit Haus- und Stalltür, Fensterlücken und einer eingestürzten Ecke
  samt Schutt; nacktes Sparrengerippe mit Firstbalken, an einem Giebel hängt noch das alte Reet durch; eine Birke
  wächst in der Stube. Scheune als Ständerwerk mit lückenhaften Brettern, das Dach ist zu einer Seite abgerutscht, darunter
  fault Heu. Brunnen mit zerbrochener Winde und Eimer, Reste von Hofpflaster, ein Karren auf einem Klotz mit dem
  abgefallenen Rad im Gras. Trockenmauern mit Lücken um Hof und Acker, Obstgarten mit knorrigen Apfelbäumen in alten
  Reihen (rote Äpfel `apple_red`, Fallobst), eine Vogelscheuche (`cloth_faded`, Strohhut) im alten Acker, Mohn,
  Kornblumen und Kamille in Trupps. Viel Efeu (`cover`). Platz: Wiese und Waldweide, flach (`slope` ≤ 0,1), mäßig
  feucht, `pad` 15 m mit 10 m Rand, Gras darauf etwas dichter (`padGrass` 1,2 – zugewachsen).
- Neue Materialien am Ende: `daub`, `wattle`, `window_warm`, `apple_red`, `cloth_faded`.
Häufigkeit (5 km um den Ursprung): Klausen ≈ 1 je 4 km², Höfe ≈ 1 je 15 km². Testszene `scenes/homesteads.json`
(Klause bei Tag, am Abend und von oben, Hof von der Seite und von oben).
Offen: Trampelpfad von der Klause zum Wasser (Wege sind bisher Rauschen bzw. Wildwechsel, D-G7), Klang (Bienen,
Glocke am Bildstock) und Rauch aus dem Kamin bei Sound/Rendering.

## D-G17 – Planetenkarte I: Plattentektonik und Grundhöhe (noch nicht angeschlossen)
Spezifikation `docs/ideas/planet-klima.md`, Abschnitt A; mit dem Nutzer vereinbarte Reihenfolge: A1 Karte (dieser
Eintrag) → A2 Klima je Zelle → A3 Umstellung der Welt (Grundhöhe und Biomwahl aus der Karte). Bis A3 bleibt die Welt
unverändert (`planet.enabled` = false); die Karte ist nur über `--planet-map` zu sehen.
- **Modul** `engine/world/Planet.*` (`PlanetMap`): Gitter über den ganzen Planeten (`sizeKm` 5000, `cellKm` 2 → 2500²
  Zellen, ≈ 1,7 s auf 4 Kernen; Höhe, Kruste, Grenzen ≈ 100 MB, beim Bau zusätzlich ≈ 200 MB Zwischenfelder). Rein aus dem
  Seed; der Generator bekommt die Karte später wie die Strukturbibliothek als Eingabe.
- **Torus**: x = Länge (umlaufend), z = ein voller Meridian (Äquator → Nordpol → Äquator → Südpol → Äquator).
  sin(Breite) läuft als Dreieckswelle linear mit z (`latitudeOfRow`), damit die Fläche je Breitenband zur Kugel passt
  (Polarkappen ≈ 8 %).
- **Nahtloses Rauschen** `NoiseField::torus2D`: die Ebene wird auf zwei Kreise in 4D abgebildet. OpenSimplex2 ignoriert
  in dieser FastNoise2-Version die vierte Achse (gemessen), daher Rauschen mit `"base": "simplex"` (neue Option in
  `Noise.cpp`; Standard bleibt OpenSimplex2, bestehende Felder unverändert).
- **Platten**: gewichtetes Voronoi (`plates` 16, wenige große, viele kleine) mit zweistufig verwirbelten Grenzen
  (`plateWarpKm` 260 grob, `plateWarpFineKm` 80 fein: sonst sind Platten und Gebirgsgürtel Vielecke), zufällige
  Bewegung; kontinental in zufälliger Reihenfolge bis `continentalShare` der Fläche.
- **Kruste**: Kontinente sind nicht ganze Platten (erster Versuch: weichgezeichnete Platten – die Kontinente sahen wie
  Voronoi-Zellen aus, Rückmeldung des Nutzers). Jetzt formt ein verwirbeltes Rauschen mit 7 Oktaven (`crustNoise`,
  `crustWarp`) die Kontinente; die kontinentalen Platten geben nur eine stark weichgezeichnete Tendenz dazu
  (`crustPlates` × Weichzeichner `crustBlurKm` 300). Land über dem Quantil für `landShare` (32 %) → verzweigte Küsten,
  Schelfe (`shelfDepth`), Binnenmeere, Halbinseln, vorgelagerte Inseln; Küsten laufen quer über Plattengrenzen.
- **Grenzen**: Abstand zur nächsten Plattengrenze per Chamfer-Transformation auf dem Torus, mit der Platte jenseits;
  Konvergenz = Relativbewegung entlang der Verbindung der Plattenzentren. Alter je Plattenpaar (gehasht): alte
  Gebirge sind niedriger und breiter.
  - Zusammenstoß auf Kontinentkruste: Hauptkamm (`mountains.ridgeKm`) mit Grat-Rauschen, dahinter Hochebene
    (`plateau`) und Vorland (`foothills`) über `upliftKm` (300 km) – der weite Anstieg der Spezifikation.
  - Ozean unter Kontinent: Tiefseegraben; Ozean gegen Ozean: Inselbogen auf der überfahrenden Platte.
  - Auseinander: Grabenbruch auf Land (`riftDepth`), mittelozeanischer Rücken im Meer.
  - Die Stärke schwankt entlang der Grenze (Rauschen `segments`): Gürtel zerfallen in Abschnitte mit Sätteln statt
    als gerade Wand der Grenze zu folgen. Der Tektonik-Anteil wird weichgezeichnet (`tectonicBlurKm` 20), sonst bleiben
    Nähte, wo die nächste Grenze wechselt.
- **Hochländer** (`highland` 1300 m ab `highlandFrom`): breite Hebungen und abgetragene Rücken im Inneren der
  Kontinente, unabhängig von den Platten. **Hotspots**: Ketten von Vulkaninseln entlang der Plattenbewegung, flussab
  niedriger. Detailrauschen wächst mit der Höhe.
- **Startregion**: Zelle bei `startLatitude` ± 3° in Hügelland (80–700 m, in 40 km kein Gebirge über 1400 m und keine
  Küste, etwas Relief); die Welt (0, 0) liegt in A3 dort.
- **Abfrage** `elevationAt(x, z)` bikubisch (Catmull-Rom), damit das 2-km-Gitter keine Facetten zeigt.
- **Werkzeug** `--planet-map file.bmp [--planet-layer height|plates|crust] [--map-size px]`: ganzer Planet,
  Breitenlinien alle 30°, Startregion magenta, Statistik im Log.
Stand mit Seed 1337: Land 34 %, 1,0 % über 2000 m, 0,3 % über 4000 m, −6,1 bis +5,5 km. Gebirge und Hochländer
werden mit A3 an der Welt feinjustiert.

## D-G18 – Planetenkarte II: Klima je Zelle (noch nicht angeschlossen)
Spezifikation `docs/ideas/planet-klima.md` A6; zweiter Teil nach D-G17. Weiterhin nur über `--planet-map` sichtbar,
die Welt ist unverändert. Parameter `worldgen.json` → `planet.climate`.
- **Temperatur** (Jahresmittel, °C, auf Zellhöhe): Meeresniveau nach Breite (`equatorTemp` 27 → `poleTemp` −18,
  cos(Breite)^1,1), Abkühlung **6,5 °C je km** (`lapseRate`; heute D-W9 3 °C je 100 m), tiefes Inland in hohen
  Breiten etwas kälter. **Jahresgang** (halbe Spanne) = |sin Breite| × (4 °C am Meer … 26 °C tief im Inland).
- **Windgürtel** (`windFromWest`): Passat (Ostwind) bis 30°, Westwinde 30–60°, polare Ostwinde darüber.
- **Niederschlag**: je Breitenzeile zwei Runden entlang des Windes. Über dem Meer nimmt die Luft Feuchte bis zur
  Sättigung auf (wärmer = mehr, `oceanRecoverKm`), über Land regnet sie langsam ab (`landDecayKm`) und an Anstiegen
  stark (`orographicM`: 2600 m Anstieg regnen alles ab) → nasse Luvseiten, trockener Regenschatten. Rückverdunstung
  über Land hält einen Grundbestand (`recycling`). Breitengang: feuchte Tropen (ITCZ), trockene Subtropen um 26°,
  feuchte mittlere Breiten, trockene Polarluft. Großräumiges Rauschen (`precipWobble`, `tempWobble`) lässt die Zonen
  ineinander ausfransen; Weichzeichnen über die Zeilen (`precipBlurKm`).
- **Kontinentalität** = Landstrecke gegen den Wind seit dem letzten Meer (`inlandKm` 1500) → Jahresgang.
- **Abfrage** `climateAt(x, z)` (bilinear: Mittel, Jahresgang, Niederschlag, Kontinentalität, Breite); A3 rechnet die
  Temperatur auf die echte Geländehöhe um, WeatherSim (Abschnitt C, Wetter) kann sie lesen.
- **Klimaklassen** (Köppen-ähnlich, nur Beschriftung/Karte, `climateClass`): Eis, Tundra, Borealer Wald, Kontinental,
  Gemäßigt ozeanisch, Feuchte Subtropen, Steppe, Wüste, Savanne, Regenwald. Kartenebenen `temperature`,
  `precipitation`, `climate`.
- **Startregion** jetzt zusätzlich gemäßigt (Klasse kontinental oder ozeanisch) und feucht genug für Wald
  (`startMinPrecip` 550 mm). Seed 1337: 7,5 °C, ±17,8 °C, 921 mm, kontinental, 315 m, 49,9°.
Anteile auf Land (Seed 1337): Wüste 21 %, Savanne 20 %, Steppe 18 %, Tundra 8 %, gemäßigt ozeanisch 8 %, kontinental
7 %, Regenwald 7 %, Eis 4 %, feuchte Subtropen 4 %, borealer Wald 2 %. Offen: Monsun und Meeresströmungen (feuchte
Ostküsten, kühle Westküsten der Subtropen) – die Zonen sind noch recht gürtelförmig; Feinabstimmung mit A3.

## D-G19 Welt auf der Planetenkarte I: Grundhöhe, Startregion, Senken (A3a)
Spezifikation `docs/ideas/planet-klima.md` A3. `worldgen.json` → `planet.enabled` ist jetzt **true**: Die Welt steht
auf der Planetenkarte (D-G17). `enabled: false` gibt die alte Welt bitgleich zurück (geprüft mit `--map`).
- **Lage**: Welt (0, 0) liegt in der Mitte der Startzelle (Seed 1337: Zelle 756,772, 49,8° N, 315 m). Welt −z ist
  Norden (`planetNorth_` dreht z je nach Viertel des Meridians). `WorldGenerator::planetPosition` rechnet Weltvoxel in
  Planetenmeter um. Die Karte wird einmal je (Parameter, Seed) gebaut und geteilt (`sharedPlanet`), damit `set
  worldgen.*` und Hot-Reload sie nicht neu rechnen (≈ 3–5 s beim ersten Start).
- **Grundhöhe** = `elevationAt` (bikubisch, je Spalte auf einem 64-m-Gitter bilinear, `planetGrid`) statt
  `baseHeight + Kontinentalrauschen`. Hügel-, Berg- und Detailrauschen bleiben obendrauf. Das Kontinentalrauschen
  franst die Karte nur noch aus (`planet.continentalScale` 0,6); seine Mulden waren im alten Tiefland Meer und würden
  im Hochland zu geschlossenen Becken – unter `continentalFloor` (−0,1) werden sie auf ein Viertel gestaucht
  (breite, leicht gewellte Talböden; ganz flach gab es schnurgerade Abflussrinnen).
- **Senken durchbrechen** (`hydrology.breachDepth` 30 m, `breachLength` 1200 m, nur mit Planetenkarte): Ohne Meer in
  der Nähe hielt fast jede Rauschmulde einen See (≈ 30 % Wasser). Jetzt schneidet von jedem Tiefpunkt (tiefste zuerst)
  entlang des Abflusswegs eine Kerbe durch den Rand, bis das Gelände außerhalb jeder Senke unter die leicht fallende
  Sohle sinkt oder der Kachelrand erreicht ist; Nachbarn kommen halb mit herunter. Drei Durchgänge mit neuer Flutung
  (was ein Durchgang entwässert, ist im nächsten Ausgang). Endet eine Kerbe dagegen in einem tieferen Becken, das
  Wasser behält, füllt dessen See die Kerbe → schnurgerade „Kanäle“ (erste Fassung, verworfen). Nur Becken, deren Kerbe tiefer oder länger wäre,
  behalten Wasser (Bergseen, einzelne Seen) oder verlanden wie bisher. Ergebnis um den Start: Flussnetze, wenige Seen.
- **Biome sehen die Höhe über der Umgebung**: Der regionale Anstieg `max(Karte − 7 m, 0)` zählt wie die
  Tafelberg-Anhebung zu `Composed::lift` (`biomeLift`); die alten Höhenfenster (`mountains` 46–92 m, `snow` ab 92 m)
  gelten damit über dem Talgrund wie bisher. Untergrenze: nie tiefer als die Höhe über dem Meer bis 7 m, sonst
  läge in jeder Hügelmulde Strand. Auch der Regen der Hydrologie (`rainHeight`) zählt ab diesem Bezug.
  Klimagerechte Biome (Schneegrenze, Baumgrenze nach Breite) folgen mit A3b aus `climateAt`.
- **Höhenbezug für Wetter** (`climateDatum`, Seed 1337: 308 m): Wettersimulation, Schneegrenze, Phänologie-Bänder und
  Wolkenbasis (D-W9, D-W17, D-W12) rechnen mit Meereshöhen des alten Tieflands. Bis Wetter das Klima der Karte liest
  (Abschnitt C) bekommt die Simulation die Bodenhöhe minus Bezug, `Sky::setAltitudeDatum` legt den Bezug auf
  Schneegrenze, Bänder und Wolkenbasis wieder drauf – am Start sieht das Wetter aus wie vorher.
- Kartenebene `height` färbt jetzt Planetenhöhen (0–4000 m). Szenen und Bookmarks liegen noch auf alten Höhen
  (PR c). Fernsicht auf hohe Gebirge braucht das Fernfeld (Rendering, B).

## D-G20 Welt auf der Planetenkarte II: Biome aus dem Klima (A3b)
Fortsetzung von D-G19, Spezifikation `docs/ideas/planet-klima.md` A7. Parameter `worldgen.json` → `planet.biomes`.
- **Klima je Spalte**: `planetSample` liest `climateAt` (bilinear) und rechnet die Zelltemperatur auf Meereshöhe
  (`tSea = tempMean + lapseRate × Zellhöhe`, 6,5 °C je km); `planetGrid` tastet Höhe und Klima auf dem 64-m-Gitter ab.
- **Biomachsen**: `applyPlanet` ersetzt die Temperatur-/Feuchte-Achse (bisher reines Rauschen −1..1) durch das Klima
  auf der regionalen Höhe: `(T − Tstart) / 18 °C` bzw. `log(P / Pstart) / log 4`, plus 0,8 × altes Rauschen als lokale
  Abwandlung, begrenzt auf ±0,9 (Abstand zur Fenstergrenze wegen des Biomversatzes). Bezug ist die Startregion
  (7,5 °C, 921 mm) → dort bleibt die abgestimmte Mischung; nach Norden Taiga, nach Süden Badlands/Tafelberge, in der
  Wüste nur noch Badlands (eigene Wüsten-/Steppenbiome fehlen noch). Alle Nutzer der Achsen (Biomwahl, Tafelberge,
  Badlands-Terrassen, Standort) sehen damit das Klima.
- **Baum- und Schneegrenze aus der echten Temperatur** (`climateBiome`, auf der echten Höhe): wärmster Monat
  (Mittel + Jahresgang) unter `treelineWarmest` 10 °C → `alpine` (`mountains`), unter `snowWarmest` 1 °C → `nival`
  (`snow`); Ränder mit dem Biomversatz ausgefranst (`border`). Start: Baumgrenze ≈ 2670 m, Schneegrenze ≈ 4060 m
  (stark kontinental, ±17,8 °C; nach der Reliefänderung 2930 / 4320 m). Die relativen Höhenfenster (D-G19) bleiben für die lokalen Rauschgipfel.
  Jahresmittel als Schneekriterium verworfen: bei großem Jahresgang läge der Schnee unter der Baumgrenze.
  Übergang (`snowPatches` 4 °C): bis 4 °C über der Schneegrenze halten Mulden (Hügelrauschen, ≈ 170 m) Schneefelder,
  Kuppen apern aus – nach Norden aus Tundra-Fels über fleckige Schneefelder in geschlossenen Firn. Saisonaler Schnee
  (Winterdecke je Region) ist Sache der Wettersimulation (Abschnitt C, liest dann `climateAt`).
- **Hydrologie nach Niederschlag**: Der Regen der Abflussberechnung wird mit `P / Pstart` gewichtet (0,1–3) → in
  trockenen Gegenden weniger Bäche; Becken mit weniger als `lakeMinRain` (0,45) des Start-Niederschlags trocknen aus
  statt See oder Moor zu werden.
- **Größere Biome und Bergzüge** (Rückmeldung des Nutzers: Flickenteppich): `planet.localNoise` verlängert auf der
  Planetenkarte die Wellenlänge des Temperatur-/Feuchterauschens (× 4) und der Bergmaske (× 2,5), Rauschanteil 0,6 →
  Wälder, Wiesenlandschaften und Bergstöcke über mehrere Kilometer; die Klimazonen kommen aus der Karte.
- **Relief der Planetenkarte erdähnlicher** (Rückmeldung: viel Flachland, wenige hohe Berge): innere Mittelgebirge
  (`planet.interiorRanges`: langwelliges Gratrauschen ≈ 350 km in Zonen von 700 km, bis 1800 m), seltenere, höhere
  Hochländer (`highland` 1900, `highlandFrom` 0,6), breitere Gebirgsgürtel (`mountains.ridgeKm` 90, `upliftKm` 420,
  `plateau` 0,45). Land (Seed 1337): Mittel 893 m, 30 % über 1000 m, 7,5 % über 2000 m (Erde ≈ 800 m, 28 %, 11 %); das
  Log `Planet land` nennt die Werte. Hotspot-Ketten unregelmäßig: gebogene Spur, Abstände 35–120 km, ältere Vulkane
  niedriger und breiter, ein bis drei Kegel je Insel, Schwelle dazwischen (vorher Perlenschnur gleicher Kegel).
  Die Startzelle liegt dadurch woanders (Seed 1337: Zelle 802,771, 50,0° N, 319 m, 8 °C, 814 mm).
- Offen: Tundra-, Steppen-, Wüsten- und Tropenbiome (heute fällt Tundra auf Fels, Wüste auf Badlands); im Hochgebirge
  (3000 m) wird fast jeder Bach zur Kaskade (sehr viele Wasserfälle, langsame Karten) – Fallstufen nach Gefälle der
  Umgebung staffeln. `Nearest range above 3000 m` im Log nennt das nächste Hochgebirge (Seed 1337: 790 km nördlich).

## D-G21 Welt auf der Planetenkarte III: Orte, Bookmarks, Szenen (A3c)
- **Fehler aus D-G19 behoben**: `pointsOfInterest` → `minHeight`/`maxHeight` (Turm, Steinkreis, Ruinen, alte Eiche,
  Hexenring, Findlinge, Hochsitz, Köhlerplatz, Klause, Hof) waren absolute Höhen (bis 60–90 m) – auf 300 m wurde kein
  einziger dieser Orte mehr gesetzt. Sie gelten jetzt über dem regionalen Anstieg (`Composed::regional`, ohne
  Tafelberg-Anhebung, damit die alte Welt bitgleich bleibt). Um den Start (4 km) wieder 115 Hochsitze, 94 Hexenringe,
  86 Türme, 58 Ruinen, 11 Riesenfindlinge, 10 Köhlerplätze, 9 Klausen, 3 Höfe …
- **Bookmarks, Szenen, Kamerapfad umgezogen** (Startdorf jetzt **Mühlbach**, 215/327/−668): Aufnahmen gleicher Stelle
  zu Orten gebündelt; Orte mit Ziel (Dorf, Turm, Ruine, Köhlerplatz, Hochsitz, Klause, Hof, Findlinge, Felsbogen,
  Hoodoos, Felsnadel, Tafelberg, Quelltopf, Wasserfall) zum nächsten freien Ort gleicher Art um den Start verschoben,
  Kamera mit demselben Versatz zum Ziel; Orte ohne Ziel (Jungwald, Waldmantel, Moos, Sandwald, Nordhang, Wildwechsel,
  Hohlweg, Geröll) an die nächste Stelle gleichen Bioms, Höhe über Boden wie vorher; Höhlen neu mit `--find-caves`
  (Amethyst, Kalkstein, Moos unter Mühlbach); `paths.json` → `rundflug` um den Dorfversatz verschoben. Kamera stets
  ≥ 1,7 m über Boden/Wasser. `overview.json` ist damit die neue Regressionsreferenz (Vorher-Bilder vor A3 sind nicht
  vergleichbar). Werkzeug: `docs/history/worldgen/tools/query.cpp` (Boden/Biom/POIs/Biomsuche im Stapel).
- Themen-Szenen ohne eindeutiges Ziel (Kanten, Moos, Standorte, Alter, Wildwechsel, Klammen) zeigen jetzt eine
  passende, aber nicht unbedingt die schönste Stelle – bei Arbeit am jeweiligen Thema nachjustieren.
  Von Hand nachgestellt (lavapipe-Proben): Hof von Süden erhöht, `hof_nah` = derselbe Hof von Westen (die anderen
  Höfe stehen im Wald), Felsbogen erhöht, `fall_becken` = Klamm-Wasserfall von unten, Tropfsteinhöhle mit Blick in den
  Gang. Die Ruinen sind von außen kaum zu erkennen (`ruinen`, `ruine_efeu`) – offen.


## D-G22 Klimabiome I: Krummholz, Tundra, Firn
Erster Block „Klimabiome mit eigener Vegetation“ nach A3. Höhen- und Breitenstufen aus dem wärmsten Monat
(`climateBiome`, `planet.biomes`), in Biomen mit `"special": "climate"` (nur vom Klima vergeben, nie von der normalen
Auswahl; Ufer/Moor dürfen auf ihnen entstehen):
- **Krummholz** (`subalpine`, wärmster Monat 10–12,5 °C, `subalpineBand`): Bergwiese mit Latschen in Dickichten,
  einzelnen Kümmerfichten, Wacholder, Heidelbeere. Am Start ≈ 2560–2950 m, nach Norden ≈ 126–134 km (≈ 59–60° N).
- **Tundra** (`alpine`, < 10 °C): Boden `tundra_ground`, kurzes Gras, Flechten (`lichen`, `lichen_yellow`), Moos,
  Zwergbirke, Zwergweide, Heidelbeere, Heide, Flechtenfels, Steine; keine Bäume. Lokale Felsgipfel (`mountains`,
  `snow` aus den relativen Fenstern, `keepAlpine`) bleiben Fels.
- **Firn/Eis** (`nival`, < 0 °C wie Köppen EF, vorher 1 °C): Oberfläche `firn` über `ice`, keine Pflanzen; Übergang mit
  Schneefeldern in Mulden (`snowPatches`). Das Biom `snow` behält seine Schneetannen für lokale Gipfel.
- **Neue Arten** (`structures.json`): `mountain_pine` (Generator `krummholz`: 4–8 Stämme kriechen vom Fuß aus, biegen
  an den Spitzen auf, flache Nadelpolster; 1–2,2 m hoch, 3–7 m breit), `spruce_stunted` (2,5–5,5 m), `dwarf_birch`,
  `dwarf_willow`, `lichen_rock`. Neue Materialien `tundra_ground`, `firn` (am Ende von `materials.json`).
- **Klima**: Jahresgang am Meer ±6 °C statt ±4 °C (`seasonalitySea`; Reykjavík ≈ ±6 °C) – vorher lagen schon bei 66° N
  im Hügelland Firnfelder. Nord-Schnitt Seed 1337: Wald bis ≈ 58° N, Krummholz ≈ 59–60°, Tundra ≈ 60–69°, Firn ab ≈ 70°.
- Latschen in zwei Größen: `mountain_pine` (Ebene `large`, 7-m-Zellen) und `mountain_pine_low` (Ebene `small`, gebündelt) – nur so
  entstehen Dickichte, die Ebene `large` setzt höchstens einen Strauch je 7-m-Zelle.
- Offen: Polarnacht-/Permafrostdetails,
  eigene Steppe/Wüste/Mittelmeer/Savanne/Tropen (nächste Blöcke).

## D-G23 Landschaftsräume mit Charakter (Landschaftscharakter 1)
Erster Schritt aus `docs/ideas/landschaftscharakter.md`. Neues Modul `engine/world/Landscape.*`, Parameter und Typen in
`biomes.json` → `landscapes`. Nur mit Planetenkarte; ohne sie bleibt `--map` bitgleich zu `main` (geprüft für `biomes`,
`soil`, `moisture`).
- **Räume**: multiplikativ gewichtete Voronoi-Zellen auf einem gejitterten 7-km-Gitter in Planetenmetern (wickelt mit
  dem Torus), Grenzen per Rauschen verbogen (`warp`). Saatgewichte log-normal (`sizeSpread`, `sizeRange`) → große Räume
  umschließen kleine Enklaven. Die Saattabelle (≈ 510 000 Saaten) wird einmal gebaut und geteilt (`sharedLandscapes`,
  < 0,1 s); `LandscapeMap::at` liest 5 × 5 Saaten, nimmt die vier nächsten.
- **Charakter**: Jede Saat würfelt einen Typ aus ihrem Klima (`temperature` Jahresmittel, `precipitation`, `elevation`
  als weiche Fenster) mit Seltenheitsgewicht (`weight`). **Provinzen** (`provinceKm` 90, `provinceContrast` 3,5): jeder
  Typ hat ein großräumiges Vorliebe-Feld, sonst wäre es ein gleichmäßiger Flickenteppich (erste Fassung, verworfen).
  **Zusammenhalt** (`cohesion` 0,6): Eine Saat übernimmt mit dieser Wahrscheinlichkeit den Typ ihres stärksten
  Nachbarn, wenn er zu ihrem Klima passt; Saaten gleichen Typs verschmelzen ohne Grenze. Ergebnis (Seed 1337, Land mit
  Typfenstern): Räume p10 7 km, Median 7 km, p90 19 km, p99 56 km, einzelne Landschaften über 100 km; das Log
  `Landscapes:` nennt Größen und Anteile, `Landscape at the start` den Raum am Start (Mühlbach: gemischtes Hügelland).
- **Übergänge**: Jeder Raum blendet über seine eigene Breite (`border` 250–1500 m, einseitig) in die Nachbarn; bis zu
  drei Typen mischen sich (`LandMix`, Gewichte). Alle Wirkungen werden mit den Gewichten überblendet.
- **Wirkungen** (`types[].effects`):
  - `biomes`: **Biomtausch** – in Flecken von `scale` m auf `share` der Fläche (mal Gewicht des Typs) wird ein
    Klimabiom aus `from` zu `to` (Feldflur: Wald → Wiese 75 %, Buchen-Hügelland: Taiga/Wiese → Laubwald, Heide:
    Taiga → Heide, Wiese → Magerrasen, Hutewald-Land: → Hutewiese). In `climateBiome` (`landSwap`), damit alle Nutzer
    der Biomwahl ihn sehen. Tauschgrenzen zwischen Wald und Offenland bekommen einen Waldmantel (`edgeAt`).
    Verworfen: Verschieben der Biomachsen (Feuchte/Temperatur) – wirkte kaum und machte trockene Räume zu Badlands.
  - `vegetation`: Artenfaktoren bei gleicher Gesamtdeckung je Ebene (Dominanz: Buche × 5 im Buchen-Hügelland,
    Kiefer × 8 auf der Sandplatte), `cover`: Deckung je Ebene, `add`: zusätzliche Arten je Biom (Heidekraut, Wacholder,
    Kiefer auf der Wiese der Heide). Die Rollen der Vegetation werden dann in zwei Durchgängen gerechnet (nur dort).
  - `patches`: Flächenfaktor der Mikrobiome (Buchenhallen × 3, Hutewiesen × 7), `places`: Wahrscheinlichkeit der Orte
    (Steinkreise × 2,5 in der Heide, Höfe × 2 im Gäu; derselbe Würfelwurf wie vorher, nur der Vergleich hängt vom Ort ab).
  - `sandShare`: Anteil der Sandflächen (Standort D-G5), `age`: Bestandsalter (D-G9, Urwaldrest + 0,35).
- **Erste Typen** (gemäßigt bis boreal): Gemischtes Hügelland (neutral, Rückfall), Buchen-Hügelland,
  Eichen-Hainbuchen-Gäu, Offene Feldflur, Kiefern-Sandplatte, Heide, Fichten-Bergland, Birkenland,
  Kiefern-Flechtentaiga, selten Urwaldrest und Hutewald-Land. Heiße und trockene Klimate fallen noch auf das neutrale
  Hügelland (eigene Typen mit den Klimabiomen, Schritt 9).
- **Werkzeuge**: Kartenebene `--map-layer region` (Typfarben, in Übergängen gemischt, dunkle Linie an Grenzen zweier
  Charaktere), `inspect` zeigt „Landschaft: Typ Anteil … (Raum n)“, `WorldGenerator::landscapeAt` für andere Systeme.
- Kosten: eine Raumabfrage je Spalten-Stichprobe (nicht in der Hydrologie); Chunk-Benchmark im Rauschen (≈ +5 %).
- **Nur ein Dorf** (Wunsch des Nutzers: das Dorf ist ein Platzhalter, Zivilisation sonst nur als verlassene Reste):
  `worldgen.json` → `villages.single` = [215, −668] behält nur das gültige Dorf nächst dieser Stelle (Mühlbach), alle
  anderen Zellen bleiben leer. Nur mit Planetenkarte (die alte Welt bleibt bitgleich). Spawn liegt damit in Mühlbach.
- Regression `overview.json`: Dorf, Abend, Höhlen, LOD gleich; Mühlbach liegt jetzt im Buchen-Hügelland, Turm und Ruinen
  stehen im Buchenwald. Bookmark `turm` näher an den Turm gerückt (vorher verdeckte das Laub ihn).
- Offen: Gestein und Relief je Raum (Schritt 2, Geologie), Gewässerstil, eigene Typen für Steppe/Wüste/Mittelmeer/Tropen,
  Raumnamen (z. B. „Mühlbacher Hügelland“) für Karte und UI.
## D-G24 Bergland: Mittel- und Hochgebirge mit langen Hängen (Relief I)
Rückmeldung des Nutzers: Gebirge waren fleckige Felder kurzer, steiler Zacken mit vielen engen Tälern, nicht
monumental (Vorbilder: Schwarzwald, Wetterstein/Eibsee, Zillertal, Dolomiten, ArdaCraft). Ursache: Die Planetenkarte ist
um den Start fast flach (Median 57 m Höhenunterschied je 10 km), die mittlere Größenordnung fehlte; die Zacken kamen vom
alten lokalen Gebirgsrauschen (Grate ≈ 300 m auseinander, bis 165 m, 6 Oktaven, fleckige Maske).
- **Bergland** (`massifHeight`, `worldgen.json` → `planet.relief`, Rauschfelder `massif` ≈ 10 km, `massifRidge`
  ≈ 3,6 km, `upland` ≈ 60 km): Rauheit aus der Planetenhöhe (150 → 2600 m) und Hochlandzonen → Amplitude
  25 m (Ebene) … ≈ 300 m (Mittelgebirge) … 1800 m (Hochgebirge, `amplitude`, `power`).
  Täler liegen auf der Nulllinie des Massiv-Rauschens (zusammenhängendes Netz, entwässert), mit flachem Talboden
  (`valleyFloor`); Kuppen im Mittelgebirge rund (S-Kurve), im Hochgebirge unten sanft, oben steil (`pow 1,35`), scharfe
  Grate nur oben an den Flanken (gratiges Rauschen × Höhe am Hang, `ridgeShare`). Talböden liegen auf der Höhe der
  Planetenkarte, die Berge wachsen darüber (`mean` 0). Verworfen: Mittelwert abziehen – Talböden in Hochlandzonen
  100 m unter der Ebene → abflusslose Becken, eckige Riesenseen an den Hydrologie-Kacheln.
- **Altes Gebirgsrauschen** auf der Planetenkarte × 0,2 (`oldMountains`). Das Bergland zählt für die Biomfenster
  zur regionalen Höhe (`biomeLift`): Fels und Schnee kommen aus Baum-/Schneegrenze und Steilheit, nicht mehr aus
  „60 m über der Umgebung“. `seenHeight`: auch nach Erosion nie unter die Tieflandgrenze (sonst Strand in Tälern auf 600 m).
- **Fels an Steilhängen** über der Baumgrenze: Biome mit eigenem `cliffSlope` (Tundra 0,75, Firn 0,9, Krummholz 1,0).
- **Wasserfälle** auf der Planetenkarte (`hydrology.waterfalls.planet`): Schwelle 20 % Gefälle, nur 15 % der steilen
  Strecken werden Fälle (`chance`, sonst Kaskaden). Vorher wurde im neuen Bergland fast jeder Bach zur Treppe
  (669 statt 35 Fälle auf 5 × 5 km), jetzt 121; am Start 21 (vorher 30).
- Ohne Planetenkarte bitgleich (`--map` biomes/height). Bookmarks, Szenen und Rundflug behalten ihre Höhe über dem
  Boden (79 Positionen verschoben, Höhlen-Bookmarks nicht – Höhlen liegen absolut); `turm` zeigt jetzt den Turm bei Mühlbach (der alte Platz liegt im Wasser). Themen-Szenen (Klause, Hof, Wasserfälle, Klammen) zeigen teils andere Stellen. Chunk-Benchmark ≈ +4 % (Massiv-Rauschen ohne Verzerrung, 3 Oktaven).
- Grenzen: Die geladene Welt reicht ≈ 1,6 km weit und ±800 m hoch; ganze Bergketten am Horizont brauchen das Fernfeld
  (Rendering, Roadmap B). `scenes/headless.json` (4 Ebenen) sieht Gelände > 100 m unter der Kamera nicht.
- Offen: Reliefstil je Geologie-Provinz (Kalk-Zacken, Granit-Kuppen, Trogtäler mit Seen), große Seen und Sümpfe
  (globale Hydrologie, Gewässerstil), Kare und Gletscher.

## D-G25 Regionale Wasserkarte: große Seen (Gewässer I)
Wunsch des Nutzers: Seen in allen Größen bis zu Riesenseen. Die Hydrologie (D27) rechnet je 2-km-Kachel mit 0,8 km Rand;
jedes Becken, das größer ist, läuft über den Kachelrand ab: Große Seen wurden an Kachelgrenzen eckig abgeschnitten oder
mit geraden Kerben durchbrochen. Neues Modul `engine/world/RegionalWater.*`, Parameter `worldgen.json` →
`hydrology.regional`. Nur mit Planetenkarte; ohne sie ist `--map` bitgleich zu `main` (geprüft für `biomes`, `height`).
- **Grobe Karte**: Kacheln von 32 km mit 12 km Rand auf 128 m (`cellSize`, `tileSize`, `margin`), bei Bedarf gebaut und
  zwischengespeichert (≈ 200 ms je Kachel). Gelände ohne Hügel, alte Bergkämme und Detail (`baseFn(coarse)`), die ein
  128-m-Raster nur zu Rauschen verfälschen würde. Priority-Flood → Spiegel jedes geschlossenen Beckens, Abflussbaum,
  Einzugsgebiete (nach Niederschlag gewichtet).
- **Eindeutig**: Ein See gehört der Kachel, in deren Kern sein tiefster Punkt liegt; Becken, die den Rand ihres
  Kachelrasters berühren, werden verworfen (ihr Spiegel wäre ein Randeffekt). Jede Kachel, die einen See sieht, sieht
  also denselben ganzen See. Seen > ≈ 12 km über den Kern hinaus fehlen deshalb (selten).
- **Welche Becken Wasser behalten** (ab `minArea` 0,5 km²; kleinere bleiben der feinen Hydrologie): Zufall mit
  `keep` [0,15 flach, 0,35 tief ab `deepDepth` 25 m], nur ab `minDepth` 5 m, ausreichend Niederschlag (`minRain`) und
  kompakt (`minCompact` 0,15: Fläche / Kreis um die fernste Zelle) – lange, dünne Becken sind geflutete Talböden, die ein
  Fluss entwässert. Tiefe Becken stauen höchstens `maxDepth` 80 m (dann ohne Überlauf).
  Verworfen: alle tiefen Becken behalten (16 % der Fläche Wasser), alle behalten (9 %, dazu Schlangenseen in Talböden).
- **Nicht behaltene Becken** werden entwässert: Kerbe durch den Rand bis `carveMax` 20 m tief (fällt außerhalb mit
  `carveSlope`), was tiefer liegt, verlandet (flacher Beckenboden knapp unter dem neuen Überlauf; die feine Hydrologie
  macht daraus nasse Senken). Ergebnis Seed 1337, 100 × 100 km um den Start: 40 Seen, 3,1 % der Fläche, größter 205 km²
  (29 × 23 km), dazu wie bisher die kleinen Seen, Weiher und Moore der feinen Hydrologie.
- **Einbindung in die feine Hydrologie**: Sie holt je Kachel Seespiegel (`lakeGrid`, Seezellen + `reach` 96 m) und
  Geländeänderung (`carveGrid`) der regionalen Karte. Seezellen unter dem Spiegel sind Auslässe wie das Meer
  (`priorityFlood` mit Auslasshöhe je Zelle): Flüsse enden im See, keine Erosion oder Kerbe darin, das Ufer folgt dem
  feinen Gelände mit den wasserdichten Zonen (D-G3), flache Ränder werden zu Inseln und Buchten. Der **Abfluss** wird
  am Überlauf (zwei grobe Zellen unterhalb) mit dem ganzen Einzugsgebiet des Sees eingespeist und vom Ufer bis dorthin
  als Flussstrecke gezeichnet (der See ist Auslass, kein feiner Fluss verlässt ihn).
- Kosten: feine Hydrologie-Kachel ≈ +8 % (499 statt 461 ms), Spaltenabfrage unverändert.
- Werkzeug `docs/history/worldgen/tools/lakes.cpp` (Seen, Kerben, Verlandung als Bild, Liste mit Größe, Tiefe,
  Einzugsgebiet); `WorldGenerator::regionalWater()` für andere Systeme (`lakesNear`, `lakeLevel`).
- Offen: Gewässerstil je Landschaftsraum (Seenplatte, Moor, Aue, Karst), Trogtalseen, große Ströme aus der regionalen
  Abflusskarte (heute reicht ein Fluss nur so weit, wie die feine Kachel sein Einzugsgebiet sieht).

## D-G26 Gewässerstil je Landschaftsraum (Gewässer II)
Wunsch des Nutzers: jede Landschaft mit eigener Individualität, Seenplatten, Moore als Landschaft, Seltenheit und
Dichte wie in realer Geographie. Bis D-G25 galten überall dieselben Gewässerregeln.
- **Gewässerstil** (`biomes.json` → `landscapes.types[].effects.water`, `WaterStyle` in `RegionalWater.hpp`): Faktoren
  auf die Regeln beider Hydrologien, mit den Gewichten der Landschaftsräume überblendet (`WorldGenerator` gibt eine
  reine Funktion `waterStyle(x, z)` an die Hydrologie): `lakes` (Anteil der regionalen Becken mit See, feine Becken
  See statt Moor), `compact` (Mindest-Kompaktheit, klein = lange Rinnenseen), `breach` (Durchbruchtiefe der feinen
  Senken), `ponds`, `streams` (nötiges Einzugsgebiet eines Bachs, groß = Trockentäler), `springs`, `wet` (Nässe
  verlandeter Senken), `silt` (große Becken verlanden statt Kerbe), `fen` (flache Talniederungen mit viel Abfluss
  werden Niedermoor: Nässe aus Neigung und Abflussindex), `kettles` (siehe unten). Regional am tiefsten Punkt des
  Beckens, fein auf einem weltfesten Raster alle 8 Zellen (bilinear; gleiche Ecken ergeben exakt den Wert).
- **Toteis-Relief** (`worldgen.json` → `kettles`, `WorldGenerator::kettles`): Mulden aus zwei Oktaven Wertrauschen
  (1,4 km und 450 m, untere 8 % der Verteilung) senken das Grundgelände um bis zu `kettles` Meter. Ohne das hat eine
  Seenplatte keine Becken zum Füllen (erster Versuch nur mit `lakes` × 6: kaum Unterschied). Teil der Grundhöhe vor
  beiden Hydrologien; die Landschaft wird nur im Rauschtail gefragt (sonst ein Rauschwert je Spalte).
  Die Landschaftstypen ändern damit zum ersten Mal die Höhe – nur dort, wo `kettles` gesetzt ist.
- **Neue Typen**: Seenplatte (`lake_district`, gemäßigt, unter 500 m: Seen × 6, Rinnenseen, Durchbruch × 0,08,
  Weiher × 3, Mulden 24 m, Kiefer/Buche/Erle), Moor- und Bruchland (`fen_land`, feucht: Seen × 0,35, große Becken
  verlanden, Niedermoor in Talniederungen, Erle/Birke/Weide, Totholz), Karst-Hochfläche (`karst_plateau`, ab 380 m:
  kaum Seen und Weiher, Bäche erst ab fünffachem Einzugsgebiet, Quelltöpfe × 4, Trockenrasen und Wacholder, Felsnadeln
  und -bögen). Bestehende Typen: Kiefern-Flechtentaiga (Seen × 3, Rinnenseen, Mulden 10 m), Birkenland (Seen × 2),
  Kiefern-Sandplatte (Seen × 1,6, Mulden 6 m), Heide (Heideweiher), Fichten-Bergland (Seen × 0,7), Feldflur (× 0,6).
- Anteile auf 300 × 300 km um den Start: Seenplatte 3,4 %, Moorland 5,6 %, Karst 4,9 %. Im Kern des Moorraums
  ≈ 10 % Feuchtgebiet (vorher 2 %).
- Ohne Planetenkarte bitgleich (`--map` biomes/height). Bookmarks/Szenen: 21 Kamerahöhen nachgeführt, darunter
  `felsbogen` (−15 m) und eine Moos-Szene (−24 m), die jetzt in Mulden der Seenplatte bei Mühlbach liegen.
- Offen: Auen mit Altarmen, Verlandungszonen (Schilfgürtel als Band, weniger Inselchen an flachen Ufern), Trogtalseen.

## D-G27 Trogtalseen und Karseen im Hochgebirge (Gewässer III)
Wunsch des Nutzers: lange, schmale Bergseen in Gebirgstälern (Vorbilder Eibsee, Königssee). Befund: Im Hochgebirge gab es
genug lange Becken in den Tälern, aber keines hielt Wasser – das nächste Gebirge (258, 258) km ist trocken, alle großen
Becken fielen unter `minRain`, dazu schloss `minCompact` lange Seen aus.
- **Alpiner Gewässerstil** (`worldgen.json` → `hydrology.alpine`): Faktoren auf den Stil des Landschaftsraums (D-G26)
  nach der Rauheit des Berglands (`ruggedness` 0,5–0,8, also nur echtes Hochgebirge): Seen × 2,5, Kompaktheit × 0,3 (Trogseen),
  Durchbruch × 0,5 und Weiher × 2 (Karseen), nötiger Niederschlag × 0,15 (Schmelzwasser; neues Feld `minRain`).
  Verworfen: Rauheit ab 0,35 – traf auch die Hochlandzonen um Mühlbach.
- **Übertiefte Talböden** (`planet.relief.troughs`, in `massifHeight`): Gletscher haben Abschnitte (≈ 3,5 km) des
  Talbodens bis 45 m ausgeschürft, dazwischen bleiben Riegel. Eine Rauschabfrage nur auf Talböden im Hochgebirge.
- `hydrology.regional.maxDepth` 80 → 160 m: tiefe Seen laufen häufiger über und bekommen einen Abfluss.
- **Fehler aus D-G25 behoben**: Tief verlandete Becken (Auffüllung über 100 m) zählten für die Biomwahl als Berg und wurden
  zu Schnee- und Felsflächen zwischen grünen Hängen. Von der Hydrologie gehobener Boden geht jetzt in `Composed::lift` ein.
- Ergebnis Seed 1337, 50 × 50 km um (258, 258) km: 43 Seen auf 2,5 % der Fläche statt einem, bis 6 km lang und 160 m tief.
- Start: keine Kamerahöhe ändert sich. Dort stehen 6,6 % der Fläche (100 × 100 km) unter großen Seen, davon ein See mit
  289 km²: schon seit D-G26, weil die Toteis-Mulden den tiefsten Punkt dieses Beckens und damit seinen Würfelwurf verschoben.
- Ohne Planetenkarte bitgleich (`--map` biomes/height).
- Offen: Kare als eigene Geländeform, Gletscherzungen, Seen mit `maxDepth` ohne Abfluss.

## D-G28 Verlandungszonen, Moore als Landschaft, Flussauen mit Altarmen (Gewässer IV)
Letzter Teil des Gewässerschritts. Offen waren zerfranste flache Seeufer (viele Inselchen), nur punktuelle Moore und Flüsse
ohne Aue. Alles in der feinen Hydrologie, Parameter `worldgen.json` → `hydrology`, nur mit Planetenkarte (sonst
entfernt der `WorldGenerator` die drei Blöcke; `--map` biomes/height bitgleich).
- **Seeufer** (`shores`): Die Hügel (Wellenlänge ≈ 170 m) schnitten den Spiegel flacher Seen in Flecken. Wo das über 100 m
  gemittelte Gelände höchstens `band` 9 m vom Spiegel eines regionalen Sees abweicht, werden sie um `damp` 85 % gedämpft;
  übrige Inselchen unter `minIsland` werden Untiefen, Restpfützen unter `minPond` Sumpf. Verworfen: nur Inselchen
  entfernen – sie sind meist ≈ 80 m groß, es blieb fast alles stehen.
- **Schilfgürtel**: `reed_belt` ist jetzt 1,7–2,9 m hoch und dicht (vorher 0,8–1,8 m wie einzelnes Schilf) und wächst von
  knapp über dem Wasser bis 1 m Tiefe in stehenden Gewässern, auch in den Biomen `shore` und `floodplain`. Gilt überall.
- **Moore** (`bogs`): In Landschaften mit `water.bog` (Moorland 0,42, Taiga, Birkenland und Heide 0,1–0,15) werden Flecken
  von ≈ 1,4 km auf sanftem Gelände auf ihr Mittel eingeebnet und nass; kleine Bäche versickern darin. Niedermoor
  (`fen`, D-G26) nur noch bei deutlichem Abfluss: Schmale Streifen zeichneten das Rechenraster nach.
- **Flussauen** (`floodplain`): Ab 1,5 km² Einzugsgebiet und höchstens 1,2 % Wassergefälle wird der Boden 35–160 m beiderseits
  des Flusses knapp über dem Wasser eingeebnet (nächste Flusszelle per Dijkstra, Höhen über 9 m bleiben). `Sample::flood` →
  Sonderbiom `floodplain` („Flussaue“): Weiden- und Erlengruppen, hohe Wiesen. Breite je Landschaftsraum (`water.flood`).
- **Altarme**: Hufeisen aus Flusssegmenten mit festem Spiegel (`Segment::still`, stehendes Wasser), gewählt über die
  Weltposition der Flusszelle; bis sechs Versuche (Seite, Radius), nötig sind 7 von 13 Bogenpunkten frei auf der Aue.
- Vier Kamerahöhen nachgeführt (höchstens 0,8 m); Bookmarks `altarm`, `moor`, `schilfufer`.
- Offen: große Ströme aus der regionalen Abflusskarte, Auwald als eigener Bestand (Schritt „Bestände“), Kreaturen und Klang
  für das neue Biom.

## D-G29 Der Start zieht ans Meer
Wunsch des Nutzers: Beginn in gemäßigtem, kontinentalem Klima, das Meer ≈ 10 km entfernt (bisher tief im Binnenland).
- **Regel** (`worldgen.json` → `planet`): Mit `startCoastKm` [6, 14] sucht die Startregion alle Zellen der gemäßigten
  Klassen ab `startMinPrecip`, mit Jahresgang ab `startMinSeasons` (12 °C, sonst wäre jede Küste ozeanisch mild) und Meer in
  diesem Abstand. Unter ihnen gewinnt die Nähe zu `startLatitude`, dann rund 250 m Höhe, tiefes Meer und rund 800 mm Regen; kein Gebirge
  über 1400 m im Umkreis von 15 km. Findet ein Seed keinen solchen Ort oder fehlt der Schlüssel, gilt die alte Regel (die
  alte Startwelt bleibt also herstellbar).
- **Ergebnis Seed 1337**: Zelle 1186,771, 768 km östlich der alten; 50,0° N, 244 m, 7,2 °C, ±19,9 °C, 685 mm, kontinental.
  Küste mit Schären ≈ 9 km östlich, Bergland bis über 850 m 6–7 km südwestlich, See mit Tafelberg am Ufer 11 km
  westlich, sieben Landschaftstypen im Umkreis von 30 km.
- **Alles örtliche Gelände ist neu**: Das feine Rauschen hängt an den Weltkoordinaten, nicht an der Planetenkarte. Die alte
  Umgebung (Seen, Hügel, Orte) liegt deshalb nicht 768 km weiter westlich, es gibt sie nicht mehr; nur die Großform
  der Karte (Kontinente, Gebirge, Klima) bleibt.
- **Verworfen**: Ursprung lassen und nur Dorf und Spawn um 768 km verschieben. Dort rechnen die Shader mit Weltmetern in
  einfacher Genauigkeit (Schritte von 6 cm): Schnee wird streifig, Laub am Boden gemustert. Das gilt für jeden so fernen Ort
  und ist Sache von Rendering, bevor weite Reisen dazugehören.
- **Mühlbach** heißt jetzt fest so (`villages.singleName`), Namen kamen bisher aus dem Seed.
- **Bookmarks, Szenen, Rundflug** neu gesucht mit `docs/history/worldgen/tools/scout.cpp` (Orte je Thema um einen Punkt),
  Höhlenkammern mit `roomfind.cpp`; neue Bookmarks `kueste` und `tafelbergsee`. `caves.json` und die fünf Bookmarks der
  Wasserhöhlen setzt der Bereich Höhlen neu.
- **Kachelspeicher der Hydrologie**: Er verdrängte nach Alter statt nach Nutzung und war mit 24 Kacheln kleiner als eine
  Weltansicht; Kacheln wurden beim Laden bis zu dreimal gerechnet. Jetzt 48 Kacheln (≈ 200 MB), zuletzt genutzte bleiben.
- Ohne Planetenkarte bitgleich (`--map` biomes/height).

## D-G30 Verzweigte Täler statt Diagonalrinnen
Befund des Nutzers auf einer Reliefkarte: schnurgerade, parallele Diagonalen an Berghängen. Es waren echte Rinnen, eine
Zelle breit und bis 12 m tief. Ursache: Die Flutung gibt jede Zelle an ihren tiefsten Nachbarn ab, an einem gleichmäßigen
Hang ist das immer der diagonale; die Erosion schnitt diese Linien ein. Flach fiel es kaum auf, im Bergland (D-G24) sehr.
- **Abfluss** (`hydrology.valleys.jitter`): Wo Wasser frei läuft, folgt es dem steilsten Weg (Gefälle je Strecke) mit einer
  festen zufälligen Vorliebe je Zelle und Richtung. Rinnen laufen zusammen und bilden verzweigte Täler. Die Vorliebe hängt an
  der Weltposition, Kachelnachbarn rechnen gleich.
- **Einschnitt erst ab 1 ha** Einzugsgebiet (`rillArea`), **Talflanken** höchstens 0,8 Höhe je Strecke (`talus`), sofern der Hang
  vorher nicht steiler war. Dadurch gibt es im Bergland weniger tiefe Klammen (tiefste bei Mühlbach 37 statt 48 m).
- **Glatte Platten an steilen Bächen behoben**: Der Uferwall (D-G3) fiel flacher ab als der Hang, hing deshalb über ihm und brach an
  der Grenze des 64-m-Rasters der Flusssegmente ab. Er fällt jetzt mit der Hangneigung steiler ab. Ufer bleiben dicht
  (Stichprobe von 5700 und 7200 Wasserspalten alt/neu: 11 und 6 Stellen über 0,15 m, vermutlich an Wasserfällen).
- Nur mit Planetenkarte, sonst bitgleich. Boden am Start 0,3–0,5 m höher (feine Rinnen fehlen); Klamm, Wasserfall und
  zwei Quelltöpfe der Testszenen neu gesucht.

## D-G31 Waldbestände, Urwald und uralte Bäume
Wünsche des Nutzers: große, dichte Wälder, stellenweise urwaldig mit hohem Kronendach; uralte Bäume vor allem mit Volumen –
dicker und knorriger, stärker verästelt, mit Wurzeln, Bewuchs, Baumhöhlen und breiten Kronen, dazu hoch; einzeln auch in
normalen Wäldern und im Offenland; Urwald eher als Mikrobiom in vorhandenen Wäldern oder an besonderen Orten; alles
nach Regeln, kein Sonderplatz am Dorf.
- **Bestandsmosaik** (`Stands.cpp`, `biomes.json` → `stands`): Wald, Birkenwald und Taiga zerfallen in Bestände von rund 60–400 m
  (gewichtete Zellen mit welligen Grenzen). Jeder hat eine vorherrschende Baumart, Begleiter, ein Alter, eigene Dichte, Unterwuchs
  und Bodenstreu: Buchenwald, Eichenwald, Ahorn-Schluchtwald, Fichtenforst, Kiefernwald auf Sand, Birken-Vorwald, Jungwuchs,
  Stangenholz … Welcher Bestand wo steht, folgt aus dem Standort an seiner Mitte (Boden, Feuchte, Lage, Alter) und aus den
  Artenfaktoren des Landschaftsraums. Ufer- und Randbäume bleiben. Karte `--map-layer stands`, `inspect` nennt den Bestand.
- **Zwei neue Vegetationsebenen**: `pole` (4 m) für Stangenholz und Unterstand, `giant` (16 m) für uralte Bäume, die 5 m um den
  Stamm frei halten. Kandidaten werden vor der Geländerechnung verworfen, wenn ihr Wurf dort nie reicht.
- **Uralte Bäume** (Generatoren `tree_veteran`, `tree_conifer_veteran`): Eiche, Buche, Linde 26–40 m hoch mit 2,4–4,6 m Stamm-
  durchmesser und 20–29 m Kronenbreite; gefurchter Stamm, Brettwurzeln, dreifach verzweigte Äste, Baumhöhlen (die größte zwischen den
  Wurzeln), Maserknollen, tote Äste, Moos, Efeu, Baumpilze, Farne in den Gabeln, Bartflechten. Fichte und Tanne als Kandelaber
  mit mehreren Wipfeln, 34–44 m. Sie setzen sich am Hang auf den tiefsten Boden um den Stamm (`settle`).
- **Urwald** als Mikrobiome `primeval_forest` und `primeval_taiga`: Flecken von einigen 100 m auf rund 5 % der Waldfläche, häufiger an
  steilen Hängen und Schluchten (`steep`, dort wurde nie Holz geschlagen), in der Landschaft „Urwaldrest“ fast überall. Mit
  Totholz, Baumleichen, Moos, Farn und Lichtungen, wo Bäume fielen; keine Wege.
- **Einzelne Uralte** mit kleiner Chance in gewöhnlichen Beständen, auf Wiesen, in Auen und öfter im Hutewald.
- **Wind**: Uralte Bäume schwingen nur ein Drittel so stark wie junge (`sway` 0,35, D-R18).
- **Mikrobiome für Tiere und Klang**: `climateAt().surfaceBiome` nennt jetzt das Hauptbiom. Vorher kannten Kreaturen und Klang weder
  Buchenhalle noch Heide oder Mohnfeld, dort lebte nichts.
- Kosten im Urwald bei Standardeinstellungen: Erstladen 53 statt 44 s (4 Kerne), Bricks höchstens 1398 statt 1350 MB, keine Lücken beim
  Gehen; Chunks entstehen 5–25 % langsamer. Die gebackenen Modelle brauchen rund 150 MB mehr Arbeitsspeicher.
- Nur mit Planetenkarte (`planetOnly`), sonst sind die erzeugten Chunks bitgleich.
- **Verworfen**: Urwald als große Gebiete (1,5 km) und schlanke, nur hohe Riesen (Wunsch des Nutzers).
- Offen: Unter dichtem Kronendach ist es im Renderer zu dunkel, weil Blätter kein Licht durchlassen (Wunsch an Rendering).

## D-G32 Gesteinsprovinzen: Fels, Schichten und Reliefstil
Ziel: Landschaften unterscheiden sich vom Untergrund her, wie in der Natur: Kalk mit Felsstufen, runde Granitdome, enge Kerbtäler
im Schiefer. Vorher bestand die Welt fast überall aus denselben zwei Grautönen, und alle Berge hatten dieselbe Form.
- **Gesteinskarte** (`Geology.cpp`, `worldgen.json` → `geology`): zweite Regionenkarte mit eigenem Startwert (`LandscapeMap` wie D-G23,
  Zellen 15 km, 15–70 km große Provinzen). 13 Gesteine nach Planetenhöhe, Klima auf Meereshöhe und Nähe zu Plattengrenzen:
  Mergel, Moräne, Sander, Löss, Buntsandstein, Quadersandstein, Kalk, Kreide, Granit, Gneis, Schiefer, Basalt, Dolomit.
  Die Landschaftsräume bleiben, wo sie sind; einige verlangen ein Gestein (`effects.rock`: Karst-Hochfläche → Kalk, Seenplatte und
  Moorland → Moräne, Heide und Kiefern-Sandplatte → Sander).
- **Schichten**: eigene Gesteinsfarben, Schichtdicke, Wellen und Falten je Gestein. Steile Wände zeigen die Schichten statt eines
  einzigen Felsmaterials. Lose Steine, Blöcke und Felsnadeln bestehen aus dem Gestein der Umgebung (`structures.json` → `localRock`).
  Badlands behalten ihre eigenen Schichten (`ownRock`) und stehen nur auf weichem Schichtgestein (`badlands`), sonst wächst dort Wiese. An der Grenze zweier Gesteine verzahnen sich die Farben.
- **Reliefstil** (`relief`, über die breiten Grenzen weich überblendet): `rugged` (hartes Gestein bildet Mittelgebirge, weiches bleibt
  flach), `dome` (runde Kuppen, Kerbtäler), `wall` (ein Teil der Höhe wird in einer Wand gewonnen: Schichtstufe, Felswand), `bench` (harte
  Schichten als Stufen, seitlich auslaufend), `towers` (Dolomittürme über den Wänden), Breite der Talböden, Schärfe der Grate.
- **Wasser und Boden**: Kalk hat wenige Bäche und viele Karstquellen, Moräne viele Seen und Weiher. Hartes Gestein bremst die
  Erosion und hält steilere Talflanken (`erosion`, `talus`), die Flanken bekommen Rippen und Rinnen. Bodenart und Feuchte
  verschieben sich leicht (`soil`), Pflanzen folgen über die Standortregeln (D-G5).
- **Tafelberge** (D-G11) stehen nur noch auf Sandstein, Basalt, selten Kalk und in Badlands, vorher auf jedem Untergrund.
- **Gerade Gräben behoben**: In aufgefüllten Becken liefen Bäche schnurgerade und parallel, weil die Flutung ebene Flächen in
  Ringen abarbeitet. Wasser quert Ebenes jetzt auf zufällig gewundenen Wegen, die sich vereinigen.
- **Krater und Nähte behoben**: Seeabflüsse schnitten steile Hänge bis 150 m tief ein; kannte die Nachbarkachel den See nicht, passten
  die Höhen an der Kachelgrenze nicht zusammen. Bäche schneiden jetzt höchstens 45 m tief (`hydrology.valleys.maxCut`, mal `erosion`), hohe
  Seitentäler enden als Hängetäler mit Sturzbächen. Der Uferwall fällt mit dem Abstand steiler ab und häuft keinen Schutt
  mehr am Fuß von Felswänden auf. Messung: `docs/history/worldgen/tools/seam.cpp`.
- **Startregion**: Der Startwert `salt` ist so gewählt, dass am Start das neutrale Mergelland liegt (Suche: `rocksalt.cpp` bei den
  Werkzeugen). Kalk liegt 7 km, Quadersandstein 10 km, Löss 15 km, Gneis 16 km, Buntsandstein 18 km und Granit 23 km entfernt.
  Mühlbach steht 370 m weiter nördlich, weil durch den alten Platz jetzt ein Bach fließt. Bookmarks und Szenen sind nachgezogen.
- Karte `--map-layer rock`, `inspect` nennt das Gestein, Szene `scenes/geology.json`.
- **Speicher**: Schichten und Falten nur so tief, wie man sie an Wänden sehen kann (ab 4 m), darunter liegen sie flach und dick.
  Bricks beim Erstladen am Start 700 statt 1262 MB, im Hochgebirge 695 statt 1511 MB. Ohne diese Grenze füllten Falten das Budget.
- Kosten: Chunks gleich schnell (Messrauschen ±8 %), Hydrologie-Kacheln rund 13 % langsamer. Ohne Planetenkarte sind die
  erzeugten Chunks bitgleich.
- **Verworfen**: Türme aus Gitterrauschen (sichtbares Raster, abflusslose Löcher), Stufen in jeder Schicht (sah nach Höhenlinien aus).
- Offen, nächster Schritt: Einzelformen je Gestein (Dolinen, Wollsäcke und Blockmeere, Basaltsäulen, Kegel und Maare, Felsenstädte,
  Drumlins).

## D-G33 Einzelformen je Gestein
Die Gesteinsprovinzen (D-G32) geben Farbe und Bergform vor, D-G33 setzt die Formen hinein, an denen man ein Gestein erkennt.
- **Im Grundgelände** (`Landforms.cpp`, `worldgen.json` → `landforms`), die Hydrologie sieht sie: **Vulkankegel** mit oder ohne Krater und
  **Maare** mit rundem See auf Basalt, gehäuft in Vulkanfeldern; **Drumlins** in der Moräne, Schwärme gestreckter Hügel, alle in
  Richtung des alten Eisflusses, der sich über einige 10 km langsam dreht.
- **Nach der Hydrologie, nur auf trockenem Boden**: **Dolinen** in Feldern auf Kalk und Kreide, meist flache Schüsseln, einzelne
  Einsturzschächte; **Felsenstädte** auf Quadersandstein: ein von Klüften zerschnittenes Plateau mit 14–38 m hohen Blöcken und engen
  Gassen, am Rand in einzelne Türme aufgelöst. Beide halten Abstand zu Gewässern, damit nichts staut oder ausläuft.
- **Strukturen** (`pointsOfInterest` mit `rocks`): **Felsburgen** aus Wollsackblöcken auf Granit, **Blockmeere** auf Granit, Gneis und Basalt,
  **Basaltsäulen** aus sechsseitigen Säulen (Generatoren `tor`, `basalt_columns`).
- Menge je Gestein: `geology.types[].forms`. Einzelformen zählen nicht als Berg (`Composed::lift`), auf ihnen wächst, was ringsum wächst.
  Auf den Blöcken der Felsenstadt liegt nackter Fels, nur ein Viertel der Bäume hält sich dort.
- `pois`, `find` und die Karte kennen Vulkankegel, Maar, Felsburg, Blockmeer und Basaltsäulen. Szene `scenes/landforms.json`,
  Werkzeug `docs/history/worldgen/tools/landforms.cpp` (listet Vulkane, Felsenstädte und Drumlinschwärme ohne Hydrologie).
- Kosten: Chunks rund 5 % langsamer, Speicher gleich. Ohne Planetenkarte sind die erzeugten Chunks bitgleich.
- Offen: Kegelkarst der Tropen (mit den Klimabiomen), Schluchten und Gänge als Höhle unter der Felsenstadt.

## D-G34 Meer und Küste: Schelf, Steilküsten, Dünen, Watt, Schären
Vorher fiel der Meeresgrund ohne Schelf ab (−100 m nach 1 km), Flachwasser gab es nur in einem schmalen Streifen, und alle Küsten
sahen gleich aus. `Coast.cpp`, Zahlen in `worldgen.json` → `coast`, Küstenform je Gestein unter `geology.types[].coast`.
- **Schelf**: Die Planetenkarte kennt jetzt den Abstand zur Küste (`PlanetMap::coastDistanceKm`, Meer positiv). Daraus folgt die Tiefe:
  26 m nach 3,5 km, 150 m an der Kante nach 32 km (Breite je Küste × 0,5–1,7), dann Kontinentalhang bis zur tektonischen Tiefe.
  Vor dem Start: 13 m bei 1 km, 21 m bei 4 km, 30 m bei 8 km, rund 105 m bei 30 km.
- **Ruhigere Küstenlinie**: Die lokalen Hügel zerfransten flache Küsten in Tausende Flecken; nahe am Meer sind sie jetzt gedämpft.
- **Steilküsten** nach Gestein (Kreide 85 m, Dolomit 90 m, Kalk 60 m, Basalt 45 m … Mergel 9 m), Landspitzen wechseln mit Buchten
  (`headlandScale`), davor freistehende Felstürme.
- **Flachküsten** (Sander, Moräne, Löss): breiter Strand, dahinter Dünen als eigenes Biom `dunes` mit Strandhafer, Heide, Kriechweiden und
  Wacholder. **Watt** mit Sandbänken und Prielen vor Sander und Moräne. **Schären** vor Granit und Gneis.
- **Strandmaterial je Gestein** (`beach`): Sand, Kies, schwarzer Sand vor Basalt.
- Die Klippenhöhe zählt nicht als Berg, ein abgeflachter Strand bleibt Strand (`Composed::lift`). `shapeSea` (D-U5) läuft danach auf
  der neuen Tiefe; Bewuchs, Riffe und Wracks verteilen sich dadurch über mehrere Kilometer.
- Werkzeug `docs/history/worldgen/tools/coasts.cpp` (nächste Küste je Gestein, Tiefenprofile), Szene `scenes/coast.json`.
- **Klippen und Höhlen**: Die Wandbemalung der Höhlen färbte auch die Außenseite hoher Klippen bunt; offene Außenwände bleiben jetzt Fels.
- **Schichten unregelmäßiger** (Wunsch des Nutzers: „etwas zu gleichmäßig“; `bedAt` in `Geology.cpp`): Schichten liegen in Formationen von
  rund sechs Schichtdicken, jede fünfte massig, die meisten mit wenigen Bänken, manche fein gebankt. Dicken sind ungleich,
  Formationen schwellen seitlich an und keilen aus, Verwerfungen (`fault`) versetzen sie um einige Meter.
- Kosten: Chunks rund 5 % langsamer, Speicher gleich. Ohne Planetenkarte sind die erzeugten Chunks bitgleich.
- Offen: Fjorde (das Bergland läuft zur Küste hin aus), Flussdeltas und Trichtermündungen, Gezeiten.

## D-G35 Ruinen und Spuren vergangener Zeiten
Wunsch des Nutzers: mittelalterlich und märchenhaft, ein einziges Dorf, sonst nur verlassene Überreste, alles nach Regeln verteilt und zur
Landschaft passend. Zehn neue Orte, Modelle in `RuinModels.cpp`, Verteilung in `worldgen.json` → `pointsOfInterest`:

| Ort | Wo | Häufigkeit am Start |
|---|---|---|
| Burgruine (Ringmauer mit Bresche, Torhaus, Bergfried, Palas) | sucht im Umkreis von 700 m die höchste Kuppe (mindestens 16 m über dem Umland) | alle ≈ 7 km |
| Kapellenruine mit Friedhof und Eibe | sanfte Hänge | ≈ 9 km |
| Verfallene Mühle (Rad, trockener Mühlgraben, Gerinne) | sucht einen Bach, steht 14 m vom Ufer | ≈ 3,5 km |
| Wüstung (Gasse, Grundmauern, Kamine, Dorfbrunnen) | flache Wiesen und Birkenwald | ≈ 7,5 km |
| Hügelgräber und Großsteingräber, Menhire | Wiese, Heide, Tundra; häufig in Heide und altem Wald | ≈ 3–4 km |
| Alter Stollen mit Halde | Hänge aus Fels (nicht Mergel, Löss, Sander) | ≈ 2,5 km im Schieferland |
| Hirtenhütte mit Pferch | Hochweiden ab 850 m, Krummholz, Tundra | nur Gebirge |
| Holzfällerlager, Wegzeichen (Bildstock, Kreuze, Meilenstein, Wegweiser) | Wald; am Rand von Wegen | ≈ 2–3 km; ≈ 600 m |

- **Mauern aus dem Gestein der Gegend**: `localRock` gilt auch für Bauwerke; auf Buntsandstein ist die Burg rot, im Schieferland grau.
  Grabhügel tragen den Boden ihres Bioms (`localGround`).
- **Neue Regeln für Orte**: `seek` (`summit`, `stream`, `track`: Umkreis, Abstand, Mindesthöhe über dem Umland), `face: "sought"` (Front zum
  Gefundenen), `elevation` (m über dem Meer), `apart` (Abstand zum Rand der Orte, die in der Liste davor stehen), `planetOnly`.
- **Je Landschaftsraum andere Mengen** (`landscapes.types[].effects.places`): Gräber und Menhire in der Heide, Mühlen und Kapellen im
  Bauernland, Stollen und Holzfäller im Fichtenbergland, kaum Bauten in Moor und Urwald.
- **Zellen, die nicht hinreichen, kosten nichts mehr** (`poiReaches`): Der Zufallspunkt einer Zelle steht ohne Gelände fest. Vorher fragte
  jede Spalte neun Zellen je Ort ab; bei 5-km-Zellen hätte das ferne Hydrologie-Kacheln gebaut. Chunks sind dadurch rund 10 % schneller.
- Die Zeichenhelfer der Generatoren stehen in `GeneratorKit.hpp`.
- Kosten: rund 90 MB mehr Arbeitsspeicher für die Modelle, 1–2 s längeres Backen beim Start; Grafikspeicher gleich. Ohne Planetenkarte
  sind die erzeugten Chunks bitgleich.
- Werkzeug `docs/history/worldgen/tools/ruins.cpp` (Orte im Umkreis, Ablehnungsgründe), Szene `scenes/ruins.json`.
- Offen: Naturmonumente (Geysire, Sinterterrassen, Inselberge, versteinerte Bäume), Brückenreste, Zisternen und Karawanenreste der Trockengebiete.

## D-G36 Orte in ihre Umgebung einbetten
Rückmeldung des Nutzers: Orte sollen nicht „wie hingesetzt“ wirken, sondern mit Bewuchs, kleinen Höhenversätzen und Blöcken in die Landschaft
übergehen. Gilt in der Planetenwelt für **alle** Orte, auch die älteren (Hof, Klause, Köhlerplatz, Turm …).
- **Bauplatz statt Scheibe** (`applyPads`, `Pad::natural`): unregelmäßiger Umriss; außerhalb darf das Gelände mit wachsendem Abstand immer
  steiler vom Niveau des Ortes abweichen, Einschnitt und Aufschüttung enden in einer Böschung. Kleine Erdhügel (`padRelief`) begraben Mauerfüße.
- **Bewuchs bis an die Mauer**: Pflanzen halten Abstand vom Grundriss des Modells (`buildFootprints`, 0,4-m-Raster), nicht mehr von
  seinem Umkreis; `clear` = Abstand für Bäume, Sträucher, Bodenpflanzen. Der Wald wird zum Ort hin allmählich lichter.
  Pflanzen stehen jetzt auf der Höhe des Bauplatzes (vorher auf dem Gelände darunter).
- **Kranz aus Steinen und Schutt** (`apron`): Struktur, Anzahl, Abstand vom Grundriss; dichter an der Mauer, auf echtem Boden. Neues Modell
  `rubble_heap` (überwachsener Mauerschutt), sonst vorhandene Steine, Stümpfe, Stämme.
- **Zuwege** (`path`): ein alter Karrenweg von der Vorderseite zum nächsten Weg im Umkreis, sonst verliert er sich nach einem Stück.
- **Wüstungen an einer Gasse** (`lane`): statt eines großen Modells einzelne Häuser (`village_house`), jedes auf eigener Höhe, Brunnen in der
  Mitte. `seek: "flat"` sucht trockenes, sanftes Gelände (auch für Kapellen).
- **Türme, Steinkreise und alte Ruinen seltener** (`planetChance`): Bisher stand alle 800 m ein Turm, jetzt rund einer je 7 km².
- Werkzeug `docs/history/worldgen/tools/views.cpp` findet Kamerapositionen mit freier Sicht auf Orte.
- Kosten: Chunks und Grafikspeicher gleich. Ohne Planetenkarte sind die erzeugten Chunks bitgleich.

## D-G37 Naturmonumente und märchenhafte Orte
Seltene Blickfänge, nach Regeln verteilt und wie alle Orte eingebettet (D-G36). Modelle in `MonumentModels.cpp`, Verteilung in
`worldgen.json` → `pointsOfInterest`:
- **Heiße Quellen** (nur Basalt): Sinterterrassen mit blauem Becken und Algenringen, ringsum Geysirkegel (`center` = Struktur in der Feldmitte).
- **Versteinerter Wald** (Badlands, Buntsandstein, Quadersandstein): zerbrochene Stämme und Stümpfe mit Achat-Ringen.
- **Blitzeiche** auf Kuppen in Wiesen: gespalten, verkohlt, eine Hälfte lebt (≈ 3–4 km auseinander).
- **Schlafender Steinriese** unter Gras und Birke (≈ 9 km), **Riesenthron** auf Gipfeln (≈ 12 km).
- **Hexenhaus** auf Wurzeln in Moor und Urwald (≈ 7 km), **Drachengerippe** (≈ 20 km und mehr, Badlands, Hochland, Taiga, Wiese).
- Gemeinsame Zeichenhelfer (`Masonry`, `debris`, `slab`, `selfSownTree` …) stehen in `GeneratorKit.hpp`.
- Ohne Planetenkarte sind die erzeugten Chunks bitgleich. Szene `scenes/monuments.json`, Kameraplätze aus `tools/views.cpp`.
- Offen: Dampf über Quellen und Geysirausbrüche (Rendering), Klang (Blubbern, Kessel), Inselberge, große Ruinen (Kloster, Aquädukt).

## D-G38 Neue Planetenkarte: Kontinente, Fjorde, Archipele, Klima
Wunsch des Nutzers: weniger Meer, weniger Steppe, Gebirge auch abseits der Plattengrenzen, natürliche Inseln, Fjorde, verschieden hohe
Klippen, weite Wüsten und Eisflächen. Der Start und fast alle Orte sind dadurch gewandert.

| | vorher | jetzt |
|---|---|---|
| Meer | 65 % | 52 % |
| Eis / Tundra / borealer Wald | 6 / 8 / 2 % | 7 / 9 / 7 % |
| kontinental / gemäßigt / feuchte Subtropen | 7 / 13 / 6 % | 8 / 17 / 11 % |
| Steppe / Wüste / Savanne / Regenwald | 18 / 20 / 15 / 5 % | 10 / 12 / 10 / 8 % |
| Fjordküsten (Anteil der Küstenzellen) | 0 | 22 % |

- **Karte** (`Planet.cpp`): Meeresarme entlang breiter Nulllinien trennen Kontinente (`seaways`); gewundene junge Hochgebirge im Binnenland
  (`inlandBelts`); Splitterplatten heben schwächer (`smallPlateShare`); das Land steigt über 100 km zu jedem Hochgebirge an (`foreland`).
- **Inseln** (`raiseIslands`): flache Bänke, aus denen verzerrtes Rauschen Inseln hebt, Vulkanketten als gewundene Bänder statt runder Kegel,
  tropische Gruppen auf seichten Bänken (`islands.tropical`, dort mindestens 1000 mm Regen). Kleinste Inselchen setzt `coastHeight` (`coast.islets`):
  im warmen Meer flache Sandinseln, sonst mit Klippen und Stränden. Zum Rand des Archipels hin kehrt der Meeresboden zu seiner Tiefe zurück.
- **Fjorde** (`carveFjords`, `drownValleys`): kalte Küsten mit hohem Hinterland; lange Arme auf der Karte, Seitenarme aus dem vorhandenen Talnetz
  bis 26 km landeinwärts, Wände mit Pfeilern, Terrassen, Uferstreifen; flache Abschnitte dazwischen tragen Wald.
- **Klippen**: Höhe je Gestein × 0,3–2,6 entlang der Küste (höchstens 260 m), manche in zwei Stufen.
- **Buchten überall** (`shoreWarp`): Bis 30 km um die Küste wird die Karte um bis zu 2 km verschoben abgefragt, sonst zeichnen die Ufer die
  2-km-Zellen glatt nach. Gesteinswahl und Rauheit nutzen dieselbe Verschiebung, sonst entstehen Stufen.
- **Klima**: Innertropen breiter, Trockengürtel nur dort, wo keine Seeluft hinkommt, wandernde Gürtel, kalte Polkappen (`polarCold`),
  boreale Klasse nach Köppen. Kartenebene `snow` (Frostanteil des Jahres, Meereis).
- **Start**: Die Karte hält jede Breite zweimal, gespiegelt. Der Start liegt jetzt immer dort, wo −z Norden ist.
- **Behoben**: Der Schlund durfte am Steilhang liegen (Rand muss jetzt eben sein), Schären hoben den Meeresboden auch ohne Schwarm auf 6 m,
  Eichen über Höhleneingängen standen auf Firn und in Badlands.
- Ohne Planetenkarte sind die erzeugten Chunks bitgleich (`tools/chunkhash.cpp`). Erzeugung auf der alten Karte 5–12 % langsamer gemessen,
  danach die Fjordwände noch beschleunigt.
- Kameraplätze aller Bereiche neu gesucht (Werkzeuge der Bereiche, `tools/views.cpp`, `tools/outview.cpp`).
- Offen: Klimabiome mit eigener Vegetation (Palmen, Savanne sieht noch wie Wiese aus), Atolle, Packeis, große Ströme und Deltas.

## D-G39 – Portalschreine an Land und Fundorte der Portalsteine
Teil worldgen der Spezifikation `docs/ideas/portalschreine.md`; Netz, Menü und Reise liegen bei player (D-P5), versunkene Schreine bei
underwater (D-U9), das Bild im Tor bei rendering (D-R24 bis D-R26). Zwei Schritte, beide reine Funktionen des Seeds (`engine/world/PortalShrines.cpp`,
Daten in `worldgen.json` → `shrines`):
- **Plan** beim Start, nur aus der Planetenkarte (Sekundenbruchteil): je Zelle von 200 km höchstens ein Schrein, mindestens 130 km auseinander.
  Ergebnis: 452 Schreine, nächster Nachbar im Mittel 152 km. Zuerst das **Urpaar** (450–900 m vom Start; nächstes Land unter −5 °C Jahresmittel
  im Norden, 232 km), dann die **Enden der Welt** (kältestes, höchstes, trockenstes, feuchtheißestes Land, tropische Inseln), dann alle übrigen
  Zellen in gehashter Reihenfolge.
- **Bauart nach Klima** (`styles`, die erste passende gilt): Norden, Hochland, Wüste, Regenwald, Süden, gemäßigt. Namen „Schrein am …“ aus Wörtern
  der Bauart, weltweit eindeutig (Portalsteine tragen den Namen ihres Ziels).
- **Feste Partner**: jeder Schrein genau einen, 300–1400 km entfernt, möglichst in anderem Klima. Offen ab dem ersten Besuch, das Urpaar sofort.
- **Kette der Steine**: In der Nähe jedes Schreins (350–1500 m) liegt der Stein für genau einen anderen, meist einen Nachbarn (im Mittel 179 km,
  höchstens 643 km), im Norden der für den nächsten warmen Süden. Der Fundort ist in Bauweise und Gestein des **Ziels** gebaut und blickt in
  seine Richtung: roter Obelisk im Schnee = der Stein führt in die Wüste.
- **Ort** beim Näherkommen: ein Ort wie jeder andere (D-G36: eingeebnet, Schutt, Weg, Bewuchs) mit dem Schalter `"shrine": "gate"|"stone"` in
  `pointsOfInterest`. Er sucht Kuppe oder ebenes Gelände um den geplanten Punkt, bis zu 18 Versuche bis 3 km weit mit sinkenden Ansprüchen (der Punkt kann in
  einem See liegen), damit jeder geplante Schrein auch steht. Fundorte liegen höchstens 160 m höher oder tiefer als ihr Schrein, wo es geht;
  Austritt und Steintisch bleiben frei von Schutt.
- **Modelle** (`ShrineModels.cpp`): gemeinsames Tor (Öffnung wie D-U9, der Portalblick passt) und Sockelpfosten neben den Stufen; dazu Steinkreis,
  Säulenstümpfe, Monolithen mit Windmauer, Obelisken mit Sandwehe oder Stufenpyramide mit Steinköpfen. Mauern aus dem Gestein der Gegend.
- **Schnittstelle**: `portalShrinesNear`, `portalShrineByName`, `portalStonesNear`, `portalShrinePlan`. Der erste Blick auf einen fernen Ort rechnet
  dessen Hydrologie (Sekunden); `Game::lookUpShrine` macht das im Job, der Partner des nächsten Schreins wird vorab geholt. Wer durch ein Tor
  ankommt, erweckt den Zielschrein und steht auf dem, was dort liegt.
- **Nebenbei**: Hohlwege graben sich nicht mehr in eingeebnete Plätze (`padShare`), vorher lag vor manchen Stufen ein 1,2 m tiefes Loch.
- Ohne Planetenkarte sind die Chunks bitgleich. Werkzeug `tools/shrines.cpp` (Plan, Prüfung aller Orte, Kameraplätze), Szene `scenes/shrines.json`,
  Konsole `shrine plan`, `find portal_shrine`, `find portal_stone_place`.
- Schreine und Fundorte in Höhlen: D-H32. Offen: Leuchten und Summen der Steine, Schutz des Austritts gegen Umbauten des Spielers, Speichern.

## D-G40 – Große Ruinen: Kloster, Aquädukte, zerbrochene Brücken
- **Kloster** (`monastery`, 46 × 47 m, ein Modell): Kirche mit Seitenschiffen, Rosenfenster und drei Lanzettfenstern im Ostgiebel, Kreuzgang mit
  Brunnen und Kräutergarten, Kapitelsaal, Refektorium mit Torweg, Keller. Je Variante ist eine Seite des Schiffs eingestürzt. Ort wie alle anderen (D-G36).
- **Joche statt Riesenmodell** (`span` in `pointsOfInterest`, `LargeRuins.cpp`): Aquädukte und Brücken sind Reihen gleicher Joche mit ebener Fahrbahn.
  Der Ursprung eines Jochs liegt auf der Fahrbahn; der Pfeiler reicht so tief wie das Modell, was zu lang ist, verschwindet im Boden. So genügen vier
  Pfeilerlängen (9, 15, 23, 34 m), und die Länge der Reihe ist frei. Hohe Joche haben Stockwerke in festem Abstand, deshalb passen verschieden
  hohe nahtlos aneinander.
- **Aquädukt** (`over: valley`): beginnt an einem Bach, prüft beide Achsen und nimmt die, auf der die höchste Fahrbahn (11–31 m) an beiden Hängen
  ausläuft; 9–50 Pfeiler, bis 440 m lang. Kein passendes Tal = kein Aquädukt. Etwa eines je 240 km².
- **Brücke** (`over: river`): von Ufer zu Ufer über 4–34 m Wasser, Rampen bis zum Boden, dahinter ein Stück Weg; quert der Fluss zu schräg, entfällt sie.
- **Verfall**: einzelne Pfeiler sind Stümpfe (`stump`), die Nachbarn enden in halben Bögen, darunter liegen Trümmer.
- Grundriss für den Bewuchs (D-G36) sind bei Jochen nur die Pfeiler, unter den Bögen wächst es weiter.
- Helfer für Mauern (`wallRun`, `pointedArch`, `broken` …) liegen jetzt in `RuinKit.hpp`.
- Speicher der Strukturen: rund 60 MB mehr. Ohne Planetenkarte sind die Chunks bitgleich. Szene `scenes/large_ruins.json`, Werkzeug `tools/ruins.cpp`.
- Offen: Grenzwall mit Wachtürmen, versunkene Stadtmauer, Wasser im Aquädukt, Brücken an echten Wegen.

## D-G41 – Grenzwall: ein Bauwerk, das sich über viele Kilometer zieht
- **Linie** (`engine/world/BorderWall.cpp`, `worldgen.json` → `borderWall`): der Wall ist die Nulllinie eines sehr weiten Rauschens (90 km, doppelte
  Genauigkeit). Jeder Ort weiß dadurch allein, wie weit der Wall entfernt ist und wohin er läuft; niemand muss ihn von einem Ende her bauen. Eine
  Linie geht durch einen festen Punkt bei (−1500, 1500) m, damit in Startnähe einer steht.
- **Erhalten** ist er nur in Abschnitten (`wallStretch`: Gegenden, darin Strecken), dort mit Lücken und verschieden hohen Resten. Keine Mauer in
  Gewässern, an Steilwänden, im Hochgebirge, im Eis und auf älteren Orten.
- **Kein Modell, sondern gezeichnet**: Der Spaltendurchlauf merkt sich die gefüllten Zellen (`WallColumn`), `generate` füllt sie mit Mauerwerk aus dem
  Gestein der Gegend. Die Krone ist je 4 m eben (`WallSegment`, zwischengespeichert) und steigt in Stufen mit dem Gelände. Dazu Zinnen zur Außenseite,
  Graben, Patrouillenweg dahinter, Schutt, Moos, Efeu, ein Streifen mit wenig Bäumen.
- **Türme und Tore** sind Orte mit `seek: {"what": "wall"}` (Wachtürme alle paar hundert Meter, rund, weil der Wall jeden Winkel haben kann; Tore nur,
  wo er fast achsenparallel läuft). Die Mauer endet an ihrer Außenwand.
- **Kosten**: abseits nicht messbar (Türme fragen erst, ob der Wall in der Nähe ist), am Wall 5,6 statt 4,8 ms je Spalte aus vier Chunks. Ohne
  Planetenkarte bitgleich. Rund ein Zehntel des Landes hat einen Wall in 10 km Umkreis. Werkzeug `tools/borderwall.cpp`, Szene `scenes/border_wall.json`.
- Offen: Kastelle, versunkene Stadtmauer, Wall auf der Karte.

## D-G42 – Warme Klimate: Savanne, Mittelmeer, Palmenküsten
- **Klimazonen** (`engine/world/ClimateZones.cpp`, `worldgen.json` → `planet.biomes.zones`): Die Biomfenster sind auf das gemäßigte Klima der
  Startregion abgestimmt; warme Gegenden bekamen deshalb Wiese und Laubwald. Eine Zone ist ein weiches Fenster auf das echte Klima am Ort
  (Jahresmittel, kältester und wärmster Monat, Niederschlag, Verhältnis zur Trockengrenze 20 T + 200, Höhe über dem Meer, Küstenabstand) und nennt,
  welches Biom zu welchem wird. Am Rand der Fenster entsteht ein Mosaik aus Flecken. Ufer, Auen, Moore und Dünen werden ebenso getauscht. Danach
  gelten die Landschaftsräume wie bisher.
- **Neue Biome** (`"special": "climate"`): Savanne (Mikrobiome Termitensavanne, Felskuppe, Kurzgras), Trockenwald, Felsheide (Olivenhain,
  Lavendelheide), Hartlaubwald (Pinienhain, Macchia), Palmenstrand, Palmenhain, Galerieufer, Oase, Mittelmeerufer.
- **`akin`**: Ein neues Biom zählt für Orte, Dörfer, Ufer und Höhlen wie ein verwandtes (Savanne wie Wiese), damit nicht jede Liste alle Biome nennen
  muss. `notIn` an einem Ort nimmt Biome aus (keine Blitzeiche, kein Köhler in der Savanne).
- **Zwölf Landschaftsräume** für warme Klimate, u. a. weite Grasebene, Affenbrotbaumland, Dornbusch, Olivenhügel, Zypressenhügel, Pinienland,
  Korkeichenweide, Lavendelhochland.
- **Pflanzen** (`engine/world/WarmPlants.cpp`): Kokos-, Dattel- und Zwergpalme mit gefiederten Wedeln, Schirmakazie, Affenbrotbaum (große oft hohl,
  begehbar durch einen Spalt), Pinie, Zypresse, Ölbaum aus verdrehten Strängen, Stein- und Korkeiche, Kandelaber-Euphorbie, Termitenhügel, Macchia,
  Lavendel, Zistrose, Ginster. Gras ohne Winterruhe (Jahreskurve `savanna`).
- **Badlands** nur noch, wo es trocken ist; in Savanne und Mittelmeerklima überzog der rote Fels vorher ganze Gegenden mit weichem Gestein.
- Die Welt um den Start und die Welt ohne Planetenkarte sind bitgleich. Strukturen: rund 48 MB mehr. Szene `scenes/warm.json`, Ortssuche
  `tools/warmsites.cpp`, `tools/coastsites.cpp`.
- Tiere: die neuen Biome zählen für die bekannten Arten schwach wie Wiese, Wald oder Ufer (`creatures.json` → `biomes.like`).
- Offen: Wüste und Steppe (bisher Wiese oder Badlands), Tropenwald, eigene Tiere der warmen Klimate.

## D-G43 – Wüste, Steppe und Tropenwald
- **Dünenmeere** (`engine/world/Dunes.cpp`, `worldgen.json` → `dunes`): In heißen, trockenen Tiefländern liegt Sand in Feldern von einigen Dutzend
  Kilometern. Große runde Rücken (34 m) tragen kleinere Dünen (17 m) quer zum Wind: lange Luvseite, scharfer Kamm, steile Leeseite. Wo eine Düne
  niedrig ist, läuft sie voraus, deshalb biegen sich die Kämme zu Sicheln und enden. Dazu Windrippel. Das Grundgelände darunter ist abgeflacht, zu
  Wasserläufen hin läuft der Sand aus. Die Höhe kommt nach der Hydrologie dazu (wie die Felsenstädte), die Fernsicht rechnet dieselben Dünen.
- **Verwehungen** (Wunsch des Nutzers): Orte in der Wüste sind halb zugeweht (`Pad::drift`, Sandzunge im Windschatten; `sandPad` für Orte ohne Platz)
  und tragen kein Grün (`Placement::dry`).
- **Steinwüste** mit Wüstenlack, Flugsand, Akazien an Trockentälern; Mikrobiome Salzpfanne und Felswüste. **Steppe** ohne Bäume: Federgras, Wermut,
  Tulpen. Beide über Klimazonen wie D-G42.
- **Regenwald in Stockwerken**: Riesen auf Brettwurzeln über dem Kronendach, darunter junge Bäume, Baumfarne, Bananen, große Blätter am Boden. Die
  Bäume kommen aus Waldbeständen (`stands`: Riesenwald, dichter Wald, Banyanhain, Bambuswald, Palmenwald); dadurch wechselt der Wald alle paar hundert
  Meter. **Nebelwald** an tropischen Bergen (Mooswald, Baumfarnwald). Pflanzen in `JunglePlants.cpp`.
- Bestände warmer Biome zählen nur, wo es warm ist, sonst müsste auch der Wald am Start nach Urwaldriesen fragen.
- **Höhleneingänge** unter Baumwurzeln tragen den Baum des Bioms (`rootTree`: Affenbrotbaum, Ölbaum, Banyan); im Dünenmeer gibt es keine Eingänge.
- Elf Landschaftsräume, u. a. Salzebene, Felswüste, Federgrasebene, Bambusland, Farnhochland. Szene `scenes/tropics.json`.
- Sandstürme und Sandschlieren am Boden bringt das Wetter (D-W42); offen (Wunsch des Nutzers): Sandfahnen an den Kämmen, Wanderdünen (Dünenphase rückt mit der Spielzeit in
  Schritten unter einem Voxel in Windrichtung, Kacheln werden im Hintergrund nachgezogen).

## D-G44 – Kleinstellen: viele kleine Flecken in jedem Biom
- **Anlass** (Wunsch des Nutzers): mehr Abwechslung in jedem Biom durch Details und kleine Stellen mit eigenem Charakter, nicht durch noch mehr große
  Biome. Die Mikrobiome (`patches`) sind Schwellen in einem Rauschen: 60 bis 300 m groß, alle ähnlich geformt, ohne Mitte.
- **Einzelne Formen statt Schwellen** (`engine/world/Spots.cpp`, `biomes.json` → `spots`): drei Raster (14, 38, 90 m) mit höchstens einer Stelle je
  Zelle, Radius etwa 1 bis 30 m, viele kleine und wenige große, unregelmäßig ausgefranst, oft länglich. Die Stelle liegt ganz in ihrer Zelle, deshalb
  sieht jeder Punkt nur drei Zellen nach. Was dort wächst, entscheidet die Mitte: Biom, Standort (Feuchte, Boden, Nordhang …), Gefälle. Jede Art hat
  ihre Gegenden (`groups`): im einen Tal häufig, im nächsten gar nicht.
- **Eine Stelle bringt mit**: eigenen Boden (auch nackten Fels der Gegend), Dichte und Höhe des Grases, Blumen einer Farbe, eigene Pflanzen nach Abstand von
  der Mitte, den Anteil der sonstigen Pflanzen, der bleibt, eine Mulde oder Kuppe, einen Tümpel, Einzelstücke in der Mitte oder rundherum.
- **166 Arten** für alle Biome: Moosmulde, Waldtümpel, Windwurf, Bärlauch, Dachsbau, Mohninsel, Hochstauden, Lesesteinhaufen, Moorauge, Kiesbank,
  Biberplatz, Schneefleck, Frostbeule, Schmelztümpel, Gezeitentümpel, Windanriss, Karrenfeld, Wasserloch, Termitenstadt, Brandfläche, Lehmpfanne,
  blühende Wüste, Lichtinsel, Bambusdickicht … Rund 10 bis 30 je Hektar, 5 bis 20 % des Bodens. Die überall gleichmäßig verstreuten Blumen sind auf
  40 % zurückgenommen (`flowersAround`), sonst gehen die Inseln darin unter.
- **Tümpel sind dicht** (wie D-G3): Der Spiegel steht unter dem tiefsten Punkt des Randes, ein Ring hält den Boden darüber; auf zu geneigtem Boden
  entsteht keiner.
- **Über `compose()`, nicht darin**: Orte, Höhlen und Hydrologie sehen das Land ohne Kleinstellen, die Stellen halten Abstand zu Orten, Zuwegen,
  Höhleneingängen und Grenzwall. So gibt es keinen Kreis in den Abfragen. `surfaceAt`/`climateAt` enthalten sie; Aufrufer im Generator, die selbst
  darüber entscheiden, wo Stellen liegen dürfen (Höhleneingänge, Untergrundbiome), fragen mit `withSpots = false`.
- **Fernwirkung**: Blumeninseln stehen auch in Ebene 1 als Halme, ab Ebene 2 färben sie den Boden; ein Teppich endet nicht 25 m vor der Kamera.
- Neue Pflanzen (`engine/world/WildPlants.cpp`): Stauden (Brennnessel, Mädesüß, Weidenröschen, Disteln, Schachtelhalm …), Brombeere und Himbeere,
  Schwertlilien, Bauten von Dachs, Kaninchen und Murmeltier, vom Biber gefällte Bäume.
- Kosten: Generierung + 4 % am Start, + 2 % in der Savanne. Ohne Planetenkarte und ohne den Block `spots` bitgleich zu vorher.
- `inspect` nennt die Kleinstelle; Suche und Zählung mit `tools/outview.cpp` (Befehle `k`, `c`), Szene `scenes/spots.json`.
- Neue Biome bekommen von Anfang an eigene Kleinstellen (mindestens fünf Arten, darunter eine seltene).

## D-G45 – Norden und Hochgebirge
- **Anlass** (Auswahl des Nutzers): Taiga, Tundra und Gebirge waren dünn ausgebaut; über der Baumgrenze folgte überall dieselbe Tundra, darüber Firn.
- **Kalte Zonen** (`planet.biomes.zones`, wie D-G42): Nordische Taiga (Jahresmittel um 0 °C und darunter), Bergwald und Alm in hohen Gebirgen, Fels- und
  Schuttflur über den Almen und im kargen hohen Norden. Die Tundra bleibt für das kalte Flachland.
- **Talgletscher** (`engine/world/ColdLand.cpp`, `worldgen.json` → `coldLand.glaciers`): In rauen Hochgebirgen füllt Eis die Täler, solange der wärmste
  Monat im Talboden kühl genug ist. Eine Funktion der Geländeabfrage allein (`valleyIce`), deshalb stimmen Gelände, Biom und Fernsicht überein. Gewölbter
  Rücken, steile Zunge, Seitenmoränen, Schuttbänder, wo zwei Ströme zusammengeflossen sind. Spalten quer zum Fluss in Feldern, 4 bis 17 m tief.
- **Frostmuster** (`coldLand.patterns`): Eiskeilpolygone mit nassen Rinnen, Steinringe; nur auf ebenem Boden, als eigene Randbiome.
- **Neue Biome**: Nordische Taiga (Brandfläche, Muskeg, Flechtenheide), Bergwald (Lawinenbahn, Lärchenwiese), Alm (Alpenrosenheide, Blockhalde, Quellflur,
  Blumenalm), Fels- und Schuttflur (Polsterflur, Blockmeer), Gletscherzunge, Moräne; dazu Mikrobiome für Tundra, Firn und Berge.
- **Bestände** `north_*` und `alpine_*` aus Lärche, Zirbe, Fichte, Kiefer, Moorbirke. `standMean` und `standAbove` am Biom sagen, in welchem Klima und ab
  welcher Höhe seine Bestände zählen. Lärchen werden im Herbst golden und stehen im Winter kahl.
- **Neun Landschaftsräume**, u. a. Eisschild, Nunatakland, Tümpeltundra, Fjell, Rote Tundra, Lärchenland, Brandland, Muskegland.
- **26 eigene Kleinstellen** (D-G44): Rentierflechten, Moltebeeren, betrunkener Wald, Tautümpel, Zirben- und Lärchengruppen, Enzianwiese, Lägerflur,
  Edelweiß, Schmelzrand, Lawinenrest, Kristallkluft (selten), Gletschertisch, Gletschermühle, Schuttkegel, erste Pioniere, Pingo, Vogelhügel …; viele
  vorhandene Arten gelten auch hier. In Eis- und Felstümpeln wächst keine Wasserflora (`flora: false`).
- Über Höhleneingängen in Tundra, Firn und Krummholz steht keine alte Eiche mehr (`rootTree`).
- Welt um den Start (ohne Kleinstellen) und Welt ohne Planetenkarte bitgleich. Szene `scenes/north.json`.
- Offen: Tiere des Nordens (Kreaturen), Gletscherbäche mit eigener Farbe, Kalben ins Meer.

## D-G46 – Feuchte Subtropen und Küstenregenwald
- **Klima** (`planet.biomes.zones`): `humid_subtropics` (warme Sommer, milde Winter, Niederschlag deutlich über dem Mittelmeerklima; gut 2 % des Landes) und
  `temperate_rainforest` (kühl, nass, bis rund 110 km von der Küste, unter 900 m; gut 3 %). Vorher standen dort Buchen und Birken wie am Start.
- **Neue Biome**: Lorbeerwald (Bambushain, Moosschlucht, Azaleenhang), Hochgrasland (Pampasfeld, Rotes Grasland, Azaleenheide), Zypressensumpf an Auen und
  Mooren, subtropisches Ufer, Küstenregenwald (Mooshalle, Farnmeer, Sumpflichtung).
- **Pflanzen** (`engine/world/SubtropicPlants.cpp`): Sumpfzypresse mit gefaltetem, breitem Fuß und Atemknien, auch im Wasser stehend; Pampasgras, Lotos. Aus
  vorhandenen Generatoren: Mammutbaum (44–60 m), Kampferbaum, Lorbeer, Magnolie (blüht im Frühling), Fächerahorn, Moosahorn, Kamelie, Azalee, Hortensie, Ammenstamm …
  Sumpfzypressen werden im Herbst rostrot und kahl, der Rest ist immergrün.
- **Bestände** `laurel_*` und `rainy_*`. Mikrobiome können Bestände ihres Bioms mitbenutzen; ihr Klimafenster (`standMean`) kommt vom Hauptbiom. Bis zu 24 Biome
  dürfen Bestände haben (vorher 12).
- **Neun Landschaftsräume**: Lorbeerhügel, Bambushügel, Azaleenhügel, Zypressenniederung, Pampasland, Kegelkarst, Mammutbaumküste, Moosland, Farnküste.
- **25 eigene Kleinstellen** (D-G44): Moosgarten, Lotosteich, Zypressentümpel, Kniegarten, Mammutbaumring, Ammenstamm, Sauerkleeteppich …; viele vorhandene gelten auch hier.
- Die Lage der Eiskeilpolygone und Steinringe (D-G45) hängt jetzt am Namen statt an der Nummer des Bioms, damit weitere Biome sie nicht verschieben (einmalige Änderung).
- Welt um den Start und Welt ohne Planetenkarte bitgleich. Szene `scenes/subtropics.json`.
- Offen: eigene Tiere (Kreaturen), Fluss- und Mündungslandschaften der Subtropen, Mangroven.

## D-G47 – Große Ströme, Deltas, Mangroven, Salzwiesen
- **Flussnetz** (`engine/world/PlanetRivers.cpp`, `planet.rivers.minDischarge`): Der ganze Planet wird einmal entwässert (2-km-Zellen, Abfluss aus Niederschlag
  minus Verdunstung). Ströme ab 100 m³/s, der größte rund 4900 m³/s und gut 970 km lang. Bäche und kleine Flüsse macht weiter `Hydrology`.
- **Gelände** (`engine/world/GreatRivers.cpp`, `worldgen.json` → `greatRivers`): Ein Strom wird erst ausgearbeitet, wenn jemand in seine Nähe kommt, und danach nur
  gelesen; das Ergebnis hängt nicht davon ab, wer zuerst fragt. Der Wasserspiegel fällt immer nur. Die Aue ist breit im Tiefland, eng als Durchbruchstal im
  Bergland, mit Prallhängen, Terrassen und Uferwällen. Das Bett mäandriert (Sinus-erzeugte Kurve), hat Sandbänke innen, Steilufer außen, Inseln, Altarme,
  bei starkem Gefälle viele Rinnen zwischen Kiesbänken. Breite 50 bis über 1000 m.
- **Mündungen**: rund zwei Drittel an seichten Küsten als Delta (Arme, Priele, Lagunen, Strandwälle), die anderen als Trichter, der sich zum Meer weitet.
- **Ein Weg für alle Abfragen**: Das Tal steckt in `landforms()`, also in Chunks, Karte, Fernsicht und Regionalkarte gleich. Für beide Hydrologien sind die
  Rinnen Auslässe wie große Seen (`RiverLevelFn`), Seitenbäche münden darin.
- **Lebensräume** (`RiverLand.cpp`, `riverLand`): Flussbank, Weichholzaue, Schilfdelta, Salzwiese; die Klimazonen tauschen sie gegen Mangrove, Papyrussumpf,
  Galeriewald und Überschwemmungswald (`varzea`). Salzwiesen und Mangroven auch ohne Strom an geschützten Küsten mit Watt (`marshShare`).
- **Pflanzen** (`RiverPlants.cpp`): Mangrove auf Stelzwurzeln, Atemwurzeln, Nipapalme, Papyrus, Riesenseerose; dazu Schwarzpappel, alte Weide, Tamariske,
  Maulbeerfeige, Strandflieder, Strandaster, Schlickgras, angeschwemmte Bäume.
- **36 eigene Kleinstellen** (D-G44), jedes neue Biom hat mindestens fünf eigene und viele vorhandene.
- **Unter Wasser**: Sand- und Schluffbett statt Bachkies (`sandyRiver`, `greatRivers` in `underwater.json`), trübes Wasser, vor Mündungen Schlick und keine
  Korallen (`sea.riverMouth`). Die Flora-Masken (D-U22) haben dafür ein eigenes Bit.
- Durchbrüche der Entwässerung enden am Meeresspiegel statt darunter; Toteislöcher liegen nicht in den Auen der Ströme.
- Welt um den Start (ohne Kleinstellen) und Welt ohne Planetenkarte bitgleich. Nächste Mündung: ein Delta 24 km südlich vom Start. Szene `scenes/rivers.json`.
- Offen: Moortypen, Gezeiten, Schiffe und Fähren, Tiere der Flüsse (Kreaturen), Strömung zieht den Spieler (player).

## D-G48 – Moortypen
- **Aufteilung**: Wo es nass ist, sagt weiter die Hydrologie (Verlandung, `hydrology.bogs`, `fen`). Welche Art Moor dort wächst, entscheiden Jahresmittel, Niederschlag und
  die Gegend (`engine/world/Bogs.cpp`, `worldgen.json` → `bogs`). Nasse Flecken unter etwa 15 m Breite bleiben das alte Feuchtgebiet.
- **Hochmoor** (genug Regen): gewölbte Kuppel, Bulten, Kolke in Ringen, am Fuß ein nasser Rand mit Erlen. **Strangmoor** (Norden): Rücken quer zum Gefälle, dahinter
  Wasserstreifen. **Palsamoor** (Dauerfrost): Torfhügel und Tautümpel. **Niedermoor** und **Erlenbruch** (Grundwasser): Seggen, Schilf, Bruchwald.
- **Deckenmoor** (`blanket_bog`, Klimazone): Torfdecke über ganzen Hügeln kühler, nasser Küstenländer mit Torfrinnen, Heidemoor und Wollgrasmeer.
- **Wasser bleibt dicht** (D-G3) ohne Nachbarabfragen: Der Boden ist entlang der Höhenlinien einer glatten Höhe gestuft. Jedes Becken liegt auf seiner Stufe hinter
  einem Rücken, der höher ist als sein Wasser; die nächste Stufe beginnt darüber. Die Hydrologie liefert dafür die glatte Höhe und den Abstand zum Moorrand
  (`Sample::ground`, `Sample::wetInside`).
- Die Moore des Feuchtgebiets sind seine Mikrobiome (`share` 0, der Code wählt sie). Tiere, Moorwasser und Kleinstellen des Feuchtgebiets gelten dort weiter.
- **Pflanzen**: Moorkiefer, Moorbirke, Moosbeere, Sonnentau, Moorlilie, Rosmarinheide, Fieberklee, Seggenhorst, Mooreiche. **20 eigene Kleinstellen**, u. a. alter
  Torfstich, Quellmoorkuppe, Schwarzer Bruchtümpel, Torfinsel. Es dürfen jetzt mehr als 254 Kleinstellen-Arten sein.
- **Drei Landschaftsräume**: Hochmoorland, Strangmoorland, Palsaland. Ihre Klimafenster sind so gewählt, dass sich um den Start keine Landschaft verschiebt.
- Außerhalb der Moore ist die Welt um den Start (ohne Kleinstellen) unverändert, ebenso die Welt ohne Planetenkarte. Nächstes Hochmoor: 7,8 km westlich vom Start.
  Szene `scenes/bogs.json`, Fundorte mit `docs/history/worldgen/tools/bogsites.cpp`.
- Offen: Einsinken im Moor (player), Irrlichter (Fantasy, später mit dem Nutzer), Torfstecher-Spuren.

## D-G49 – Badlands je Gestein, Kältewüste, Vulkanland
- **Badlands** (`engine/world/DryLand.cpp`, `worldgen.json` → `dryLand`): Jedes weiche Schichtgestein hat eigene Badlands mit eigenen Farbbändern
  (`geology.types[].badlands`: Biom und Menge jeder Form). Buntsandstein: rote Tafelfelsen und Felsnadeln. Mergel: graue Grate und bunte Tonhügel. Löss: Hochflächen mit
  senkrechten Schluchten. Quadersandstein: Zinnen am Plateaurand.
- **Regenrinnen** (`rainGullies`): Erst eine glatte Grundform, dann Rinnen, die ihrem Gefälle folgen. Jede feinere Stufe folgt dem Hang, den die gröbere geschaffen hat,
  daher verzweigen sie sich wie echte Erosion. Kein Simulationsschritt, eine reine Funktion des Orts. Die großen Vulkane benutzen dieselbe Funktion.
- **Nur aufsetzen, nie eingraben**: Alle Formen stehen auf dem Boden der Hydrologie und enden vor Wasser, fremdem Gestein und der Klimagrenze in eigenen Wänden.
  So staut nichts einen Bach, und kein See hängt über einer Schlucht.
- Badlands sind zusammenhängende Gegenden statt vieler Flecken (`patchy` = Rest des örtlichen Klimarauschens). Biome mit `"beds"` bringen eigene Schichten mit.
- **Kältewüste und Hochwüste** (Klimazonen): dunkles Steinpflaster, Saxaul, Salzmelde; oben Ichu-Gras, uralte Yareta-Polster, buntes Gestein, Büßerschnee. In weiten
  ebenen **Becken** (`dryBasin`) liegen Salzflächen und Tonpfannen mit Vielecken und Windhöcker aus Seeton. Mikrobiome können ebenen Boden verlangen (`"flat"`).
- **Vulkanland** (`engine/world/Volcanic.cpp`, `worldgen.json` → `volcanic`): Ein Teil der Basaltprovinzen ist jung. Zwei Generationen Lavaströme mit steilen Stirnen (Blocklava,
  Fladenlava mit Beulen, Rissen und Einbrüchen), dazwischen grüne Inseln, schwarze Sandebenen, Schlackenkegel, Fumarolen. Das Klima entscheidet über den Bewuchs:
  Moosteppich, Farne und Lavabäume, Heide und Birken oder Kakteen.
- **Rund hundert große Vulkane** auf dem ganzen Planeten, 750 bis 2500 m hoch, mit Krater oder Caldera, auch in der Fernsicht. Sie begraben die Hügel unter sich. Der Plan steht nach dem Laden fest;
  Abfragen brauchen keine Sperre. Rund die Hälfte ist jung, mit Lava an den Flanken, die anderen sind tief zerfurcht und bewachsen.
- **Pflanzen und Felsen** (`DryPlants.cpp`): Säulen-, Feigen- und Tonnenkaktus, Yucca, Saxaul, Yareta, Silberschwert, Grannenkiefer, Schlackenkamin, Pilzfels, Büßerschnee.
  **60 eigene Kleinstellen**, vier Landschaftsräume (Kieswüste des Nordens, Land der Windhöcker, Salzbecken, Saxaulland).
- Welt um den Start (ohne Kleinstellen) und Welt ohne Planetenkarte bitgleich. Nächstes junges Vulkanland: 29 km nordöstlich vom Start. Szene `scenes/dryland.json`, Fundorte mit
  `docs/history/worldgen/tools/drysites.cpp`, Formen allein in Sekunden mit `tools/formview.cpp`.
- Offen: glühende Lava an der Oberfläche, Dampf über Fumarolen und Geysiren (Rendering), eigene Tiere (Kreaturen).

## D-G50 – Hanglagen (Catena) und seltene Mikrobiome
- **Lage am Hang** (`Hydrology::Sample::position`, `SiteInfo::position`): 1 = Kuppe oder Grat, etwa 0 = Hang und Ebene, −1 = Hangfuß und Senke. Sie kommt aus der Höhe über
  dem Mittel der Umgebung, gemessen an deren Rauheit, einmal für den einzelnen Hügel (60 m) und einmal für den Bergrücken (190 m). Ebenes Land hat keine Lage.
- **Mikrobiome mit Ort** (`patches[].place`: `position`, `north`, `slope` als weiche Fenster): `share` gilt dann innerhalb des Fensters. Auf Kuppen ist der Boden flach und
  trocken, am Hangfuß tief und feucht. 36 Paare und Einzelne, z. B. Kuppenwald mit Krüppeleichen und Schluchtwald mit Bärlauch, Magerrasen und Fettwiese, rote Kuppe und
  Schwarzerde der Savanne, Elfenwald und Baumfarnschlucht im Nebelwald, Windheide und Schneetälchen der Tundra.
- **Seltene Mikrobiome** (`patches[].rare`): Ein zweites, viel weiteres Rauschen gibt Gegenden vor. Dort liegen mehrere Flecken beisammen, danach kilometerweit keiner. 13 Arten:
  Hasenglöckchenwald, Eibenhain, Zitterpappelhain, Silberwald, Orchideenhang, Krokuswiese, Märzenbecherwald, Pfingstrosensteppe u. a.
- `"position"` gibt es auch in den `site`-Fenstern von Pflanzen, Bodenflecken, Beständen und Kleinstellen. Neue Mikrobiome stehen hinter den alten, deren Anteile bleiben.
- **Umrisse**: Das Rauschen der Mikrobiome liegt auf einem Quadratraster und machte manche Flecken eckig. `patchWarp` verschiebt die Abfrage um bis zu gut 20 m. Dadurch
  verschieben sich alte Flecken leicht (nur Planetenwelt).
- **Bäume** (`HillPlants.cpp`): krumme Bäume mit offener Krone (Krüppeleiche, Elfenbaum, Eibe), Gerippe toter Nadelbäume mit Bartflechten.
- Karte `--map-layer position`, `inspect` nennt die Lage. Werkzeuge: `tools/slopeview.cpp` (Lage und Mikrobiome im Schummerbild), `tools/patchsites.cpp` (beste Stelle je Mikrobiom
  um einen Ort). Szene `scenes/slopes.json`.
- Welt ohne Planetenkarte bitgleich; die Welt um den Start ändert sich, das ist gewollt.
- Grenze: höchstens 255 Oberflächenbiome samt Mikrobiomen, 225 sind vergeben. Die Fernsicht kennt die Lage nicht und zeigt das Hauptbiom.

## D-G51 – Wanderdünen
Wunsch des Nutzers: Die Wüste soll leben. Bisher lagen die Dünen fest.
- **Eine Zahl statt gespeicherter Welt**: `WorldGenerator::setSandShift` sagt, wie viele Meter die Dünen gewandert sind. Der Boden bleibt eine reine Funktion aus Seed, Ort und
  dieser Zahl; nichts muss gespeichert werden. Es wandern die Dünen und ihre Rippeln, die großen Rücken sind zu schwer.
- **Der Wind bestimmt das Tempo** (`engine/world/DuneMotion.hpp`, `worldgen.json` → `dunes.motion`): Sand fliegt erst ab 3,5 m/s und dann mit der dritten Potenz. Bei gewöhnlichem Wind
  sind es 0,6 m je Spieltag, im Sandsturm so viel wie sonst in Tagen. Die Richtung ist immer die des vorherrschenden Windes, der die Dünen geformt hat. In Skripten stehen sie.
- **Nachziehen im Hintergrund** (`World::sandMoved`): Jeder Chunk weiß, wie weit er von der Dünenoberfläche entfernt liegt und bei welchem Stand er entstand. Nach je 0,3 m werden nur
  die betroffenen neu erzeugt, nahe zuerst und nach allen fehlenden; der alte bleibt bis dahin sichtbar. Grobe Ebenen folgen erst, wenn sich bei ihnen ein Voxel ändert.
  Die beiden feinen Ringe der Fernsicht folgen nach 6 m.
- **Orte bleiben stehen**: Um Ruinen, Schreine, Höhleneingänge und den Grenzwall ruhen die Dünen, 70 m weit geht das über. Sonst hinge mancher Fels in der Luft.
  Alles, was sich der Generator je Zelle merkt (Orte, Kleinstellen, Eingänge), rechnet mit den Dünen von Anfang an (`SandScope`), sonst hinge die Welt davon ab, wann man fragt.
  Kleinstellen verschwinden unter einer Düne, die über sie zieht. Höhlen kennen nur den alten Boden, sie atmen nicht mit.
- **Arbeit des Spielers bleibt**: Zu bearbeiteten Chunks wird der unberührte Zustand behalten. Was davon abweicht, ist vom Spieler und bleibt, der Rest folgt dem Sand. Bauten werden
  verschüttet und wieder frei. Eine Grube ist weg, wenn die Düne ganz über sie hinweggezogen ist.
- Wer von Sand überrascht wird, steht wieder oben (`CharacterController`).
- **Geprüft** (`docs/history/worldgen/tools/dunetest.cpp`): Nach jedem Schritt sind alle geladenen Chunks voxelgleich mit denen eines zweiten, frischen Generators, auch nach großen Sprüngen und dem Weg
  zurück. Ohne Wanderung ist die Welt bitgleich mit vorher.
- Befehl `dunes [m | +m]`, Variable `dunes.perDay` (0 = sie stehen).

## D-G52 – Sandfahnen an den Dünenkämmen
- Bei starkem Wind schießt der Sand über die scharfe Kante und hängt als dünner Schleier über dem Lee (`engine/world/SandPlumes.*`, `shaders/sandplume.glsl`, `weather.json` → `sandPlumes`).
- **Karte statt Suche im Bild**: Ein Hintergrundjob liest den fertigen Boden im Umkreis von 512 m (4-m-Zellen), findet für den Wind am Ort die Kämme (Anstieg davor, Abfall dahinter) und trägt
  ihren Sand windabwärts in eine Karte (Höhe, Dichte, Weg). Dreht der Wind, wird nur dieser zweite Schritt wiederholt.
- **Bild**: Der Sehstrahl läuft in Schritten von 2 bis 16 m durch die Karte und überspringt leere Blöcke von 32 m. Die Schritte liegen für alle Strahlen gleich, sonst sähe man die Blockkanten. Weil die Fahne an der Kante kaum einen halben Meter dick ist, wird ihr
  Anteil am Strahl ausgerechnet statt abgetastet. Schlieren ziehen mit dem Wind, Böen lassen ganze Strecken aufrauchen oder ruhen. Gegen die Sonne leuchten sie.
- Eigener Speicherpuffer (Bindung 37), weil der Atmosphären-Block voll ist. Ohne Dünen in der Nähe, bei Flaute, nassem Sand und unter Tage kostet es nichts.
- Sandstürme, Staubwand und Schlieren am Boden (D-W42) sind unverändert; der Staub hat dieselbe Farbe und dasselbe Licht.
- Variable `dunes.plumes` (0 = aus). Kammstellen findet `docs/history/worldgen/tools/plumeview.cpp`.

## D-G53 – Seltene Mikrobiome für Wüste, Lava und Moore, mehr als 255 Biome
- **16 Bit je Biom** (`BiomeId`): Die Grenze von 255 Biomen samt Mikrobiomen ist weg (jetzt 65535, 258 vergeben). Eine Spalte kostet dadurch 1 KB mehr. Wer Biome der Karte oder der Spalten in
  Feldern hält, nimmt `BiomeId` statt `u8` (`sampleCaves`, `MapSample`). Untergrundbiome bleiben bei 8 Bit.
- **Mikrobiome von Mikrobiomen**: Die Moortypen sind selbst Mikrobiome des Feuchtgebiets. Auch sie dürfen jetzt `patches` haben. `rootBiome()` nennt weiter das Hauptbiom, `variantOf` das, von
  dem eines abgeleitet ist; Kleinstellen gelten für beide.
- **33 seltene Mikrobiome nach echten Vorbildern**, alle mit `rare` (eine Gegend alle paar Kilometer, dazwischen nichts):
  - Wüste: Weiße Gipsdünen, Blühende Wüste, Feenkreise, Tal der Wale, Weiße Wüste mit Kreidepilzen, Köcherbaumhain, Welwitschiaebene, Drachenbaumhain, Blühende Gobi, Salzgarten, Puyahang, Kakteenwald.
  - Lava: Obsidianstrom, Wald der Lavabäume (Hohlformen verbrannter Stämme), Schlackenkamine, Zwergbirkenlava, Flechtenlava, Kakteenlava, Lavabaumblüte, Lupinenmeer, Olivinebene, Regenbogenhang,
    Schwefelhang, Silberschwertgarten.
  - Moore: Schlauchpflanzenmoor, Wollgrasmeer, Moltebeerenmoor, Rotes Palsamoor, Schwertlilienmeer, Orchideenried, Königsfarnbruch, Feld der Mooreichen, Ährenlilienmoor.
- **Feenkreise** sind Kleinstellen: Höchstens eine je Rasterzelle ergibt von selbst den gleichmäßigen Abstand der Vorbilder.
- **Modelle** (`RarePlants.cpp`): gegabelte Bäume (Köcherbaum, Drachenbaum), Riesenbromelie, Welwitschia, Schlauchpflanzen, Walskelette, Hohlformen in Lava, Salztürme.
- **Suche** (`docs/history/worldgen/tools/raresites.cpp`): nächste Stelle jedes seltenen Mikrobioms auf dem Planeten; erst Klima und Rauschen, dann echtes Gelände. Moore findet `tools/bogsites.cpp`.
- Szene `scenes/rare.json`.

## D-G54 – Inselberge
- **Vorbilder**: Bornhardts in Namibia und Mosambik, der Zuckerhut, der Uluru, die Kopjes der Serengeti. Wo warmes Klima das Land tief verwittert und abträgt, bleibt der harte, kluftarme Fels stehen.
- **Regeln** (`engine/world/Inselbergs.cpp`, `worldgen.json` → `inselbergs`): Gestein (`geology.types[].forms`: `inselbergs` für Granit und Gneis, `monoliths` für Bunt- und Quadersandstein), Jahresmittel
  auf Meereshöhe ab etwa 14 °C, Land bis etwa 1000–1700 m. Ein weites Rauschen (26 km) macht daraus Landschaften; dort ist das übrige Relief zur Ebene abgetragen, damit die Felsen allein stehen.
- **Vier Formen**: Kuppeln (bis vier zusammengewachsen, abgeplatzte Schalen, Klüfte mit Bäumen, Rinnen), Monolithe (gerippte Wände, gefurchter Rücken), Blockburgen aus runden Blöcken, flache
  Walrücken. Die meisten sind klein; große bis rund 340 m sind selten.
- **Teil des Grundgeländes** wie Vulkane (D-G33): Flüsse weichen aus, die Fernsicht zeigt sie, sie stehen auch am Meer. Dünen, Badlands, Dolinen und Felsenstädte halten Abstand (`awayFromInselberg`).
- **Nackter Fels** (`Composed::face`): Dunkle Streifen, wo das Wasser herabläuft, helle Narben abgeplatzter Schalen, Erde nur in Klüften und Mulden. Farben aus den `stones` des Gesteins. Gesteuert über die
  Nummern 13 bis 15 der Bodenflecken je Spalte; ein Biom darf deshalb höchstens 12 `groundPatches` haben.
- **Biome**: Inselberg, Urwaldkuppe (Klimazonen des Regen- und Lorbeerwalds), Kuppenfuß und Fuß des Wüstenfelsens: Regen, der vom Fels läuft, nährt einen Gürtel aus Bäumen zwischen gestürzten Blöcken. 12 eigene
  Kleinstellen (Felsbecken, Wackelstein, Feigenhain …), neue Pflanzen Felsenfeige, Bromelien, Wiederauferstehungsstrauch.
- Suche: `docs/history/worldgen/tools/inselbergs.cpp`, Formen allein: `tools/formview.cpp` mit `insel`. Szene `scenes/inselbergs.json`.

## D-G55 – Kastelle am Grenzwall
- **Zwei Größen** (`engine/world/FortModels.cpp`), beide seit Langem verlassen und ohne Bezug zu einem Volk: Das **Kastell** (48 × 42 m) hat eine Mauer mit runden Ecken und Erdwall, vier Tore mit
  Türmen, Straßen, Stabsgebäude mit Säulenhof, Speicher auf Pfeilern, Kommandantenhaus und Baracken. Das **Kleinkastell** (17 × 19 m) ist ein Torturm im Wall mit Hof und zwei Raumreihen.
- **Jedes anders**: Erhaltungsgrad vom fast ganzen Bau bis zu Grundmauern. Beim Kastell steht in einem Viertel, was spätere Jahrhunderte daraus machten: Baracke, Wohnturm, Schafpferch oder Kapelle.
- **Platzsuche** (`seekFort`): Entlang der Walllinie gewinnt die ebenste Stelle, an der der Wall fast achsenparallel läuft und noch steht. Verglichen wird das Gelände vor der Hydrologie, erst die besten
  Stellen werden mit Wasser geprüft. Gesucht wird nur, wenn der Wall in der Nähe ist.
- **Anschluss** (`joint`): Der Wall endet genau an der Flanke des Modells (Rechteck statt Kreis). Im Kastell gibt es weder Wall noch Graben oder Schutt des Walls.
- **`salt` an Orten**: Der Zufall eines Ortstyps hing bisher an seinem Platz in der Liste. Neue Orte mitten in der Liste bringen jetzt eigenen Zufall mit, die übrigen bleiben, wo sie sind.
- In der Wüste wachsen in Ruinen keine Eichen, Birken und Büsche mehr (`withers`).
- Häufigkeit in einer Stichprobe von 80 Stellen am erhaltenen Wall: ein Kastell in jeder vierten Zelle von 4,6 km. Suche: `docs/history/worldgen/tools/borderwall.cpp` mit drittem Argument. Szene `scenes/forts.json`.

## D-G56 – Versunkene Hafenstädte
- **Idee**: Das Land ist gesunken und mit ihm eine ummauerte Stadt. Der Mauerring beginnt am Strand, läuft durch die Brandung und schließt sich auf dem Meeresgrund. Türme, Kirche und einzelne Giebel
  ragen aus dem Wasser. Verlassen, ohne Bezug zu einem Volk.
- **Plan statt Modell** (`engine/world/SunkenTown.cpp`, `worldgen.json` → `sunkenTowns`): Jede Spalte rechnet aus, was auf ihr steht (`townPlan`): Mauer mit Türmen und eingestürzten Strecken, Landtor und
  Hafentor, Mole, Kirche am Markt, gewundene Gassen, Häuser vom Fundament bis zum Giebel. So folgt die Stadt ihrer Bucht in jeder Größe (190–300 m breit) und kostet keinen Speicher für Modelle.
- **Verfall nach Lage**: In der Brandung steht am wenigsten, an Land wurden Steine geholt, im ruhigen tieferen Wasser blieb am meisten.
- **Lage nach Regeln**: höchstens eine je 36-km-Zelle, in der flachsten Bucht ihrer Küste, mit 1,8 bis 9,5 m Wassertiefe in 130 m Abstand vom Ufer, nicht an großen Strömen und nicht im Eis. Die Suche fragt nur das Gelände vor der
  Hydrologie (Millisekunden je Zelle) und wird abseits der Küsten nie gestellt.
- **Bewuchs**: Moos an Land, Muscheln in Höhe der Gezeiten, Algen und Rotalgen darunter, im warmen Meer Korallen. Meeresgrund, Flora und Funde kommen unverändert von underwater; durch Mauern wächst
  nichts, Straßen bleiben halb frei. Dazu Truhe in der Kirche, Ladung und manchmal eine Kogge an der Mole.
- **Brandung an den Mauern** (Wunsch des Nutzers): `WorldGenerator::seaWalls` meldet, wo zwischen zwei Zellen der Brandungskarte (8 m) Mauerwerk aus dem Meer ragt; so hält auch eine 2,3 m dicke Mauer.
  `Surf` lässt dort keine Welle durch. Wer dagegen läuft, steigt um bis zu ein Drittel, zerplatzt zu weißem Wasser mit Gischt und lässt Schaum davor zurück (`weather.json` → `surf.walls`). Über eingestürzte
  Strecken und durch die offenen Tore laufen die Wellen hinein, im Schutz der Mauer bleibt das Wasser ruhig. Kosten: 11–16 ms je Karte, im Job. Grenzen: keine zurücklaufenden Wellen,
  die Karte ist 8 m grob (dicht hinter der Mauer bleibt ein Rest der Welle).
- Bis 200 km um den Start liegen 10 Städte, die nächste 66 km entfernt. Suche: `find sunken_town` oder `docs/history/worldgen/tools/sunkentowns.cpp` (zeichnet auch Stadtpläne). Szene `scenes/sunken_towns.json`.

## D-G57 – Brandung prallt an Klippen auf
- **Anlass**: Die Wellen brachen seit D-G56 an den Mauern der versunkenen Städte, an steilen Naturküsten liefen sie weiter sanft aus. Der Nutzer wollte beides gleich.
- **Steilheit statt Biom** (`Surf::run`): Zwischen einer Wasserzelle und der Landzelle daneben (8 m) zählt nur das Gefälle, Wassertiefe plus Höhe des Ufers. Ab 0,45 beginnt der Aufprall, ab 0,9 ist er so stark wie an
  einer Mauer (`weather.json` → `surf.cliffs`). So gilt es für jede Klippe, Schäre und breite Felstürme von selbst (schmaler als 8 m fallen durchs Raster), und Strände laufen weiter aus.
- **Bis an den Fels**: Die erste Landzelle übernimmt Kamm, Schaum und Ankunftszeit der Zelle davor, sonst verschwände die Welle schon vor der Wand. Über tiefem Wasser taucht die Dünung kurz vor der Klippe auf.
- **Hochschießendes Wasser** (`surfPlume` in `surfspray.glsl`, `surf.splash` = 5 m je m Wellenhöhe): Der Schaum allein war an Klippen kaum zu sehen, weil die Wellen schon auf der flachen Stufe davor brechen. Beim Aufprall
  steigt das Wasser jetzt wie geworfen in Fontänen auf, reißt zu einem Schleier auf und fällt zurück, auch an den Mauern. Wie hart es trifft, steht in den vier untersten Bits der Ankunftszeit; kein weiterer Puffer.
- Geschützte Fjorde und Lagunen bleiben ruhig, dort kommt keine Dünung an. `waves.walls` (0 = aus) schaltet Mauern und Klippen zusammen, `waves.splash` (0 = aus) nur das hochschießende Wasser. Grenze wie bisher: keine zurücklaufenden Wellen.
- Gemessen (lavapipe, 640 × 360, bildfüllend vor der Klippe bei 14 m/s Wind, 5 × 15 Bilder abwechselnd aus/an): 803 gegen 828 ms je Bild, etwa 3 % mehr. Echte GPU noch nicht gemessen. Szene `brandung_klippe` in
  `scenes/surf.json`, Bookmark `klippenbrandung`.

## D-G58 – Niedermoore als eigene Landschaft
- **Anlass** (Wunsch des Nutzers): Niedermoore sollen in sehr verschiedenen Größen vorkommen wie in der echten Geografie und im Kleinen abwechslungsreich sein. Gemessen vorher: Nennenswerte Niedermoore gab es nur im
  Landschaftsraum Moor- und Bruchland, die größten 230–245 ha, der Median 0,05 ha, anderswo höchstens 0,7 ha. Grund: Nässe entstand nur als schmaler Saum an Gewässern, und das Land war dafür zu hügelig.
- **Becken im Grundgelände** (`engine/world/Fens.cpp`, `worldgen.json` → `fens`): Drei Raster, höchstens ein Moor je Zelle. 1,6 km: Kesselmoore und Quellmoore am Hangfuß (0,3–20 ha), 9 km: verlandete Seen und Talmoore
  (20–700 ha), 40 km: Niederungen (1000–10 000 ha). Je Zelle werden mehrere Stellen verglichen, die ebenste und tiefste gewinnt; ist es überall zu bewegt, zu trocken oder zu kalt, bleibt die Zelle leer. Das Becken folgt der
  Neigung des Tals, sein Umriss ist ausgefranst, kleine Moore weichen größeren.
- **Reihenfolge**: `fenGround` kommt in `landforms()` zuletzt, nach den großen Strömen. Die Hydrologie bekommt die Nässe über einen Rückruf (`MarshFn`) und misst sie am unveränderten Grundgelände, weil die regionale
  Wasserkarte ganze Becken anhebt; im Moor trägt sie kaum ab.
- **Mosaik** (`fenBiome`): am trockeneren Rand Pfeifengraswiese und Weidengebüsch, innen Schilfmeer, Großseggenried, offenes Niedermoor, Erlenbruch, bei kalkreichem Gestein (`geology.types[].lime`) Schneidried und
  Braunmoosried. Die Flecken wachsen mit dem Moor. Hochmoor nur im Herzen großer Moore. Schwertlilienmeer und Orchideenried (D-G53) sind hier fester Teil des Mosaiks. Trockene Sandinseln mit Eichen und Birken.
- **Sieben neue Biome mit je 6 bis 7 eigenen Kleinstellen** (46 zusammen), 13 neue Pflanzen, 10 Materialien.
- **Dickicht** (`"thicket"` je Biom, `growThickets`): Pflanzen der Bodenschicht gibt es nur in den zwei feinsten Ebenen, ein Schilfmeer endete deshalb nach gut 100 m. Ein Dickicht setzt Halme je Voxelspalte aus demselben Rauschen auf
  allen Ebenen, so bleibt der Umriss bis zum Horizont. Brauchbar für jeden dichten Bestand (`height`, `density`, `share`, `scale`, `wade`, `fromLevel`).
- **Blänken**: Kein Biom darf entscheiden, wo Wasser endet, sonst schneidet seine Grenze den Tümpel auf (D-G3); die Ufer bekommen Schilf oder Seggen.
- **Gemessen** (600 × 600 km um den Start): 19 große Moore mit 459 km² und 475 mittlere mit 540 km², zusammen rund 1 % des dafür geeigneten Landes. Ohne Planetenkarte bitgleich; mit Karte ändern sich nur Chunks, die ein neues
  Moor berühren (näher als 6 km am Start nichts, `startFree`).
- **Kosten**: Chunks im Moor entstehen langsamer als in Wald und Wiese (ein Thread, `quickbench`, Median: Seggenried 39, Weidengebüsch 45, Startgebiet 23 ms je Spalte; mit D-G59 11, 12 und 8 ms. Früher hier genannte 87 und 96 ms enthielten den einmaligen Aufbau der Höhlenspuren der Gegend). Beim Gehen durchs Schilfmeer
  (`--stream-test`) keine Lücken nahe am Spieler, höchstens 508 MB Bricks. Echte GPU noch nicht gemessen.
- Werkzeuge: `docs/history/worldgen/tools/fensites.cpp` (Größen), `fenmap.cpp` (Karte, Anteile, breiteste Stelle je Biom), `watertight.cpp` (Wasser neben tieferem trockenem Boden), `quickbench.cpp`. Szene `scenes/fens.json`.

## D-G59 – Pflanzenzellen merken
- **Anlass**: Beim Nachmessen der Moore (D-G58) zeigte ein Stichprobenprofil, dass überall die Platzierung der Pflanzen am meisten kostet (`collectPlacements`, 71 % der Zeit im Startgebiet), nicht das Gelände. Jede Zelle einer
  Pflanzenebene wurde für jeden Chunk neu gerechnet, den ihre Pflanze erreichen könnte, und das auf jeder Detailebene.
- **Entscheidung**: `growPlant(ebene, zelle)` rechnet, was in einer Zelle wächst, als reine Funktion der Zelle. Was von der Umgebung des Chunks abhängt (Orte, Wege, Höhleneingänge, Grenzwall, Baumriesen, eingeebneter Boden),
  prüft `collectPlacements` danach wie bisher. `plantCell` merkt sich das Ergebnis in einer festen Tabelle (65 536 Plätze, je Gruppe eine Sperre): kein Wachsen, keine Verwaltung, bei gleichem Platz ersetzt die neue Zelle die alte.
- **Wandernde Dünen** (D-G51): Zellen im Sandmeer (`sandy`) gelten nur für den Stand der Dünen, für den sie gerechnet wurden.
- **Wer Pflanzenregeln ändert**: In `growPlant` darf nichts stehen, was vom Chunk, von der Ebene oder von der Zeit abhängt.
- **Gemessen** (`quickbench`, ein Thread, Median je Spalte): Startgebiet 23,2 → 7,5 ms, Seggenried 38,9 → 11,2 ms, Weidengebüsch 45,5 → 11,5 ms. Erstes Laden
  aller sechs Ebenen (16 × 16 Spalten je Ebene, 3 Threads): 25,3 → 20,1 s am Start, 24,7 → 17,9 s im Seggenried; dort überwiegt, was je Gegend nur einmal anfällt (Hydrologie-Kacheln, Höhlenspuren).
- **Geprüft**: Chunks auf allen Ebenen bitgleich an 13 Orten (Start, Moore, Wüste, Küsten, Hochgebirge), auch ohne Planetenkarte; `dunetest` im Dünenmeer ohne Abweichung.

## D-G60 – Hydrologie-Kacheln parallel und voraus bauen
- **Anlass**: Beim Betreten neuer Gegenden warteten Chunks mehrere Sekunden. Das Profil zeigte den Aufbau der Höhlenspuren (D-H30), aber die Spuren selbst kosten nur rund 0,3 s. Den Rest machten Hydrologie-Kacheln (2 km, je
  1,0–1,3 s), die sie als Erste anfragten: Wunder, Orte und Gangnetz suchen bis zu 4 km weit. Alle Threads warteten auf dieselbe Kachel und danach auf die nächste, so entstanden beim Laden 8 bis 13 Kacheln nacheinander.
- **Entscheidung**: `World::prepareGround(ort)` gibt jeder Kachel einen eigenen Job (Kategorie „Hydrologie“). Kacheln bis 700 m jenseits der gröbsten Box kommen vor allen Chunks an die Reihe, die nächsten 800 m reihen sich unter die
  Chunks der gröbsten Ebene ein. Verlassene Kacheln verfallen. `World::update` ruft das alle 100 m auf; wer den Haupt-Thread nach einem fernen Ort fragen lässt (Teleport, Start), ruft es vorher auf.
- **Regionalwasser** (32-km-Kacheln): `tilesFor` baut zuerst, was noch niemand begonnen hat. Mehrere Threads teilen sich die Arbeit so, ohne voneinander zu wissen.
- **Nicht geändert**: Was gebaut wird. Die Kacheln sind reine Funktionen ihres Ortes; nur Zeitpunkt und Thread sind andere.
- **Verworfen**: `priorityFlood` mit einem 4-fach verzweigten Heap (gleiche Reihenfolge, 32 → 28 ms je Aufruf, rund 5 % je Kachel).
- **Orte**: `pointsOfInterest` arbeitete jeden Ort aller berührten Zellen (bis 10 km groß) aus, samt Suche nach Bach oder Kuppe, und warf ferne danach weg. Jetzt fragt es vorher `poiReaches` wie die Spalten: Kein Ort liegt weiter
  als `reach` von seinem Startpunkt. Erzgänge fragen so nach Orten im Umkreis von 25 m und bauten dafür Kacheln in 4 km Entfernung. Das war auch das Stocken unterwegs.
- **Gemessen** (3 Threads; Sprung in eine unbekannte Gegend, bis die Umgebung in feinster Stufe steht, alle sechs Ebenen): Moor (−12509, −11319) 10,9 → 6,0 s, Wüste (44000, 418000) 17,2 → 6,3 s. Davon hält der
  Haupt-Thread 3,6 → 1,3 s und 7,0 → 3,4 s an, bis er die Bodenhöhe kennt. Flug mit 30 m/s über neues Land (`scenes/headless.json`): langsamster Chunk 2,5 → 0,5 s, Laden 18,5 → 11,7 s. Auf echter Hardware nicht gemessen.
- **Geprüft**: Prüfsummen von Chunks an 7 Orten auf 6 Ebenen gleich, auch wenn alle Kacheln vorher parallel und in umgekehrter Reihenfolge entstehen, mit gewanderten Dünen und ohne Planetenkarte; 6112 Orte an 28 Stellen gleich.
  Werkzeuge: `docs/history/worldgen/tools/chunkhash.cpp` (mit `PREP=1`), `poilist.cpp`.

## D-G61 – Teleport ohne Standbild
- **Anlass**: Auch nach D-G60 stand das Bild beim Sprung in eine unbekannte Gegend. Der Haupt-Thread fragt dort nicht nur nach der Bodenhöhe, sondern im ersten Bild auch nach Wasser in Sicht, Nebelbasis, Wasserfällen und Orten; das sind
  rund 12 Hydrologie-Kacheln (2,5 km im Umkreis), jede etwa eine Sekunde.
- **Entscheidung**: `Game::jump(ziel, danach)` rechnet das Ziel im Hintergrund aus, das Spiel läuft am alten Ort weiter (Hinweis „Reiseziel wird vorbereitet ...“). Versetzt wird erst, wenn bekannt ist, was die ersten Bilder dort fragen.
  Ein neuer Sprung, ein Bookmark, eine Portalreise oder das Aufwachen verwirft den alten.
- **Eigener Thread fürs Ziel**, dazu Jobs für die Kacheln: Die Arbeiter können in langen Jobs des alten Ortes stecken; so kommt der Sprung trotzdem voran.
- **Wer springt**, gibt an, was danach zu tun ist (`then`), statt es hinter den Aufruf zu schreiben. Die Portalreise wartet ebenso hinter ihrem Schleier.
- **Skripte, Szenen, Bildserien** springen weiter sofort. `teleport.background 1|0|-1` erzwingt den einen oder anderen Weg.
- **Mit in den Hintergrund**: Orte um den Spieler (alle 2 s), Orte und Zeigerinfo der Vollbildkarte, `goto` (Suche der Karte), das Grobgelände für das Wetter (`Orography::offer`). `tp <ort>` sucht in Kreisen von innen nach außen und
  lässt sich abbrechen. `find` in der Konsole hält das Spiel weiterhin an.
- **Prüfung**: `teleport.background 1`, `tp …`, `profile trace 10 t.json`: kein Abschnitt des Haupt-Threads darf deutlich länger sein als ein gewöhnliches Bild.
- **Kachelspeicher** 48 → 80 (rund 320 MB): Alter Ort und Ziel zusammen brauchen mehr als 48 Kacheln und verdrängten sich sonst gegenseitig; ein Sprung zurück ins bekannte Dorf dauerte dadurch über 5 s, jetzt 0,3 s.
- **Gemessen** (lavapipe, 4 Kerne, `scenes/headless.json`, 160 × 90; Grafik und Weltaufbau teilen sich die Kerne): Wer sofort springt, hält das Bild bis zu 10,7 s an (Moor); im Hintergrund dauert das längste Bild 0,3–0,5 s wie sonst auch, die
  Ankunft in der Wüste 7–9 s, an der fernen Küste 16 s, auf bekanntem Land 0,2–0,4 s. Auf echter Hardware nicht gemessen.
