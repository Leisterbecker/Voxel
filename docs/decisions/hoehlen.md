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

## D-H3 – Eingänge über Wasser
Wunsch des Nutzers: Bäche, die in Höhlen fließen, und Eingänge an und unter Seen. `engine/world/WaterCaves.cpp`, höchstens
ein Eingang je 320-m-Zelle (`caves.json → entrances.water`), Art nach Gelände:
- **Bachschwinde** (`ponor`): Ein Seitenarm fließt durch ein Felstor in den Hang. **Schluckloch** (`swallet`): auf ebenem
  Boden endet er in einem Trichter und fällt 8–14 m. Dahinter läuft der Höhlenbach über 2–7 waagrechte Becken mit
  Wasserfällen bis in einen Höhlensee 18–45 m tiefer.
- **Seegrotte** (`lakeGrotto`): halb geflutetes Felstor am steilen Ufer. **Unterwasserhöhle** (`siphon`): Öffnung im
  Seegrund, der geflutete Gang steigt in eine verborgene Luftkammer auf Höhe des Seespiegels.
- Jede Höhle hat einen trockenen Gang, der weiter hinab in die Höhlenschicht führt.
- **Teilversickerung:** Der Bach draußen fließt weiter. So muss die Hydrologie nichts von den Höhlen wissen (keine
  Kopplung an den Bereich Welt), und Teilversickerungen sind in der Natur häufig.
- **Dicht** (wie D-G3 draußen): Ein Becken ist eine Menge von Kapseln mit einem Wasserspiegel. Wasser steht nur bis zu
  diesem Spiegel und nur bis zur Überlaufkante; ein Felsbett von 0,8 m schließt angeschnittene Höhlen. Becken werden in
  Fließrichtung geprüft, das Bett oben wird also nie vom Schacht darunter angeschnitten. Prüfung: `watercaves.cpp`.
- `waterfallsNear` liefert auch die Fälle in Höhlen (`underground`), damit Gischt und bewegtes Wasser (D-R10) wirken;
  als Orte auf der Karte zählen sie nicht. `caveEntrancesNear` gibt alle Eingänge aus.
- Offen: Stufen sind zu Fuß nur abwärts passierbar (hinauf durch den trockenen Gang, Graben oder später Seile und Leitern);
  Wasserrauschen in Höhlen (Sound).

## D-H4 – Ausgestaltung der Höhlen: Formen, Gestein, Bewuchs
Die alte Deko (vier Formen, je Voxel gewürfelt) wurde an Chunkgrenzen abgeschnitten und blieb deshalb klein und
einförmig. Neu in `engine/world/CaveFeatures.cpp`:
- **Anker in einem weltweiten Raster** (klein 1,3 m, groß 3,6 m) statt je Voxel: Jeder Chunk wertet alle Ankersäulen in
  Reichweite mit dem genauen Höhlenrauschen aus, findet Böden und Decken und zeichnet den Teil jeder Form, der in ihm
  liegt. Formen gehen nahtlos über Chunkgrenzen und werden bis 4,8 m groß. Sie füllen nur Luft; Chunks ohne
  Höhlenluft überspringen das. Gezeichnet auf Ebene 0–2 (kleines Raster 0–1) mit derselben Abstandsfunktion.
- **13 Formen** (`features` je Biom): Stalaktiten und Stalagmiten (schlank bis gedrungen, glatt, geringelt oder gestapelt,
  geneigt, in Gruppen, gebändert), Säulen, Sintervorhänge, Strohhalme, Sinterterrassen, Blockwerk, sechseckige Kristalle an Boden und Decke,
  Basaltsäulen, Pilze (vier Hutformen, 0,2–3,2 m), verzweigte Wurzeln und Ranken, Farne. Kleine Größen sind häufig, große selten.
- **Gestein** (`rock` je Biom): verwellte Bänder an Wand und Decke, Flecken und abreißende Adern; zwölf neue Materialien.
- Sichtbare Voxel an Chunkgrenzen bekommen jetzt ebenfalls ihr Wandmaterial (`openChunkFaces`); vorher zogen sich dort
  dünne Linien aus Rohgestein durch die Höhlen.
- Kosten: Höhlen-Chunks ≈ 1290 ms im `cavebench` (vor D-H1 1384 ms, D-H2 ≈ 1010 ms).
- Werkzeug `cavepreview.cpp`: hell ausgeleuchtete CPU-Vorschau einer Szene (≈ 3 s je Bild) für die Gestaltung.
- Offen: Formen an Wänden (Konsolenpilze, Sinterfahnen), Mikrobiome, Bewuchs in den Wasserhöhlen (D-H3).

## D-H5 – Kammern mit eigenem Charakter
Wunsch des Nutzers: Jedes Höhlenbiom für sich hatte zu wenig Charakter – überall dieselben Häufigkeiten, Gesteine und
Formen auf 220 m Breite. Neu ist eine dritte Ebene zwischen Region und Voxel:
- **Kammer** (`rooms` in `caves.json`): verbogene Zellen innerhalb der Regionen in zwei Rastern, 24 × 13 m für enge
  Höhlen nahe der Oberfläche, 46 × 24 m für tiefe Hallen (`largeRooms`). Mit einem einzigen kleinen Raster sah man in
  großen Hallen fünf Kammern auf einmal – ein Flickenteppich. Jede Kammer würfelt einen der 6–9 **Charaktere** ihres
  Bioms (zusammen 74, seltene mit kleinem `weight`), dazu eine eigene Dichte und Größenverteilung.
- Ein Charakter erbt vom Biom und ändert nur, was er nennt: Materialien und Bänder ersetzen, `rock.add` ergänzt
  Muster, eigene `features` kommen zuerst, die des Bioms bleiben mit dem Faktor `keep`.
- **Herzstück** (`centre`): höchstens eine große Form in der Raummitte (Riesensäule, Sinterbecken, Riesenkristall,
  Geode, Riesenpilz, Skelett …, Reichweite 11 m). Sie steht im höchsten freien Raum der Kammer; Ergebnis je Kammer
  gemerkt, `caveSightsNear` listet sie.
- **Wände bewachsen**: Von den Ankersäulen aus wird in einer zufälligen Höhe rundum nach Fels gesucht; die Neigung der Wand
  kommt aus dem Gradienten des Höhlenrauschens. Darauf wachsen Konsolenpilze, Sinterfahnen, Ranken mit Blüten,
  Polster, Netze, Kristalle und Geoden.
- **13 neue Formen** (jetzt 25): dazu Glühwürmchenfäden, Knochen, Skelette, Halmbüschel, Laternenpflanzen, Schlote und Becken mit
  Wasser oder Lava. Becken sind unten massiv, das Wasser kann also nirgends auslaufen. Breite Formen prüfen ihren
  Untergrund und schrumpfen an Kanten (`supportedSize`), sonst hingen Basaltgruppen in der Luft.
- **Gesteinsmuster**: neben Flecken und Adern auch Schlieren die Wand hinab, Punkte, Risse, eingebackene Steine und alte Wasserlinien.
  20 neue Materialien, sieben davon leuchten (zwei nur schwach).
- **Licht**: Unbeleuchtete Höhlen bleiben laut D-R16 dunkel. Deshalb wächst in jedem Biom vereinzelt etwas Leuchtendes
  (`everywhere`, unabhängig von `keep`): Leuchtflechten, Laternenpflanzen, Glühwürmchen, Blaueis- und Glutkristalle.
- Grenzen von Kammern und Biomen greifen mit Zungen und Körnern ineinander statt als gerader Schnitt.
- Becken entstehen nicht im Umkreis von Höhleneingängen: Die werden danach gegraben und könnten einen Rand öffnen.
- Kosten: Höhlen-Chunks ≈ 1380 ms im `cavebench` (D-H4 ≈ 1300 ms); Kammergrenzen und Herzstücke je Chunk einmal.
- `inspect` nennt die Kammer. Testszene `scenes/cave_rooms.json`; Werkzeuge `roomfind.cpp` (Kameraplatz je Charakter)
  und `seamcheck.cpp` (Formen an Chunkgrenzen abgeschnitten? Chunks reproduzierbar?).
- Offen: eigene Raumformen (Schluchten, Röhren, Schächte), Bewuchs in den Wasserhöhlen (D-H3), Namen der Kammern auf der Karte.

## D-H6 – Raumformen: platzierte Höhlen mit eigener Gestalt
Kammern (D-H5) unterschieden sich in Gestein und Bewuchs, der Hohlraum selbst kam aber immer aus demselben Rauschen
(Blasen und Schläuche). Wunsch des Nutzers: neue Formen, gern viele. `engine/world/CaveForms.cpp`, `caves.json → forms`:
- **15 Formen**: Schlucht mit Felsbrücken, Lavaröhre mit Seitenast, Schacht mit Wendelsims, Riesenkaverne (bis 78 m Radius,
  mit Pfeilern und hängenden Felskegeln), Labyrinth in 2–3 Stockwerken, Schichtfugenhalle, Stufenhalle, Wendelgang,
  Schlüssellochgang, Kathedrale mit Rippen und Säulenreihen, Blasenhöhle, Felsnadelwald, Einsturzkessel mit
  Schuttkegel, Kluftnetz und die ringsum verschlossene verborgene Kammer (Belohnung fürs Graben).
- **Platzierung**: höchstens eine je Zelle (150 × 80 m), Art nach Tiefenschicht und Untergrundbiom gewichtet (Lavaröhren im Basalt,
  Labyrinthe im Karst), große selten. Wie Oberflächen-POIs, nicht je Voxel gesucht.
- **Gangnetz** (Wunsch des Nutzers: alles vernetzt, Formen gehen fließend ineinander über): Gänge zwischen benachbarten Formen
  und darunter ein feines Netz (`net`, Zellen 62 × 36 m). Jede Zelle hat einen Knoten am Boden einer Höhle – Ende eines
  Eingangs, Raumform oder Rauschhöhle – und Gänge zu den Nachbarn: mäandrierende Stollen, deren Querschnitt unterwegs zwischen Spalt,
  Röhre und flachem Gang wechselt, oder Wendelrampen, wenn es steiler als 1:2 wäre. Gänge laufen erst über den Hallenboden bis
  zur Wand und beginnen dort (`walkToWall`), statt durch die Luft zu führen. Man kann überall aufrecht gehen.
- **Weiche Übergänge**: Formen, Gänge und Rauschhöhlen verschmelzen, wo sie sich nahekommen (weiche Vereinigung der Abstände,
  das Rauschen wird dafür in einen Abstand umgerechnet), Gänge öffnen sich zu Trichtern.
- **Gemessen** mit `cavenet.cpp` (Blöcke von 128 m, 0,5-m-Zellen, Stufen bis 1 m): Anteil der Standflächen im größten zu Fuß
  zusammenhängenden Teil am Start 71 % (ohne Formen und Netz 38 %), an drei früheren Orten 65–77 % (23–47 %). Der Rest sind
  meist Simse und kleine Hohlräume.
- **Zwei Abstandsfelder je Form**: `air` öffnet, was das Rauschen geschlossen lässt, `solid` schließt, was es öffnet (Pfeiler,
  Brücken, Böden). `caveCarved` verrechnet beide mit dem Rauschen. Alle Abfragen (Chunks, Karte, Bewuchs, Herzstücke, Wandsuche)
  gehen dort hindurch, deshalb gelten Biome, Kammern, Gestein und Bewuchs ohne Sonderfälle auch in den Formen.
- Chunks werten die Felder auf dem Halbraster der Höhle aus. Rauheit wird nur nahe der Wand berechnet; das spart den
  größten Teil der Kosten. `cavebench`: Formen und Netz kosten zusammen rund 8 %.
- Unter der Oberfläche bleiben mindestens 8 m Fels. Wasserbecken (D-H3) werden danach gegraben und bringen ihr Felsbett mit.
- Nebenbei behoben: `NoiseField::positions3D` las bis zu 15 Werte hinter dem Ende der Punktliste (FastNoise2 lädt ganze
  SIMD-Vektoren) und konnte selten abstürzen; gefunden mit ThreadSanitizer.
- `inspect` nennt die Raumform. Testszene `scenes/cave_forms.json`; Werkzeuge `formfind.cpp` (Kameraplätze) und
  `formsection.cpp` (Längsschnitt und Grundriss je Form).
- Offen: Formen nur bis Ebene 2 (≈ 200 m Sicht); eigene Fundorte und Bewohner je Form; Seen und Flüsse in Formen.

## D-H7 – Leuchtender Himmel in einem Teil der großen Hallen
Große Hallen waren unter Tage kaum als groß zu erkennen: Licht wuchs nur am Boden und an den Wänden. Wunsch des Nutzers:
Leuchtkristalle an der Decke, „aber nicht überall“. `caves.json → forms.skies`:
- **Nur manche Hallen**: Jede Raumform hat eine Chance (`sky`: Riesenkaverne 0,5, Kathedrale 0,35, Felsnadelwald 0,3, Stufenhalle
  0,25, Schlucht 0,15). Am Start haben 41 von 146 dieser Hallen einen Himmel, die anderen bleiben dunkel.
- **Fünf Himmel**, nach Untergrundbiom gewichtet: Kristall (blau/weiß), Amethyst (violett/rosa), Bernstein (Basalt, Magma),
  Sterne (kleine weiße Punkte, locker verteilt) und Schleier (grüne und violette Glühwürmchen- und Flechtenbänder).
- **Auch in der Halle nicht überall**: ein gewundenes Band quer durch die Halle und Haufen, dazwischen Dunkelheit
  (`band`, `bandWidth`, `scatter`, `density`); Farben wandern über die Decke (`hue`).
- Die Kristalle stehen auf denselben Ankern wie der übrige Bewuchs (`skyGrowth` vor dem Bewuchs der Kammer), also ohne
  Schnitte an Chunkgrenzen. Zufallszahlen des Himmels sind eigene: Lage und Form der Hallen bleiben unverändert.
- Fünf Leuchtmaterialien `sky_crystal_*`. `inspect` nennt den Himmel. Werkzeug `skymap.cpp` (Decke von unten, Leuchtanteil je Ebene).
- **Falle beim Testen**: Höhlen gibt es nur bis Ebene 2. Mit `scenes/headless.json` endet Ebene 2 schon nach ≈ 40 m, dahinter steht
  massiver, schwarzer Fels. Große Hallen mit `scenes/headless_caves.json` prüfen; Testszene `scenes/cave_skies.json`.

## D-H8 – Untergrundbiome streng nach Klima
Entscheidung des Nutzers (2026-12-22): „Klima streng“ – Eis nur in der Kälte, eigene Höhlen für Wüsten. Ersetzt für die
Schichten über dem Lavagürtel den Grundsatz „unabhängig von oben“ (D-H2).
- Jede Säule von Regionszellen (220 m) hat eine **Klimaklasse** (`PlanetMap::climateClass`) aus der Planetenkarte, Temperatur auf der
  echten Geländehöhe (hohe Berge sind also kalt). `regionClimate`, einmal je Säule berechnet und gemerkt.
- `caves.json → climates` je Untergrundbiom: Faktor je Klima, nicht genannte `other` (sonst 0); ohne Angabe überall 1. Gilt für ganze
  Regionen, nicht je Voxel; Grenzen verlaufen wie Regionsgrenzen. Ab dem Lavagürtel zählt das Klima nicht mehr.
- **Neue Biome**: Sandhöhlen (Wüste, etwas Steppe/Savanne), Gipshöhlen, Insektenbau (Savanne, Wüste, etwas Steppe und Regenwald),
  Dschungelkarst (Regenwald). Eishöhlen nur bei Eis und Tundra, dort bis in die Tiefen Hallen. 23 neue Kammern.
- **Drei Formen**: Düne (`dune`), Gelege (`eggs`), Wabe (`comb`). 12 neue Materialien.
- Gemessen (`beltcheck climates`, zwei Orte je Klima): Eis 89 % Eishöhlen nahe der Oberfläche, Tundra 84 %, sonst nirgends; Wüste
  51 % Sand, 14 % Insektenbau, 7 % Gips.

## D-H9 – Lavagürtel als Barriere, kalte Fenster
Entscheidung des Nutzers: der Lavagürtel liegt nicht überall gleich tief und ist eine echte Barriere. `caves.json → belt`,
Code `engine/world/LavaBelt.cpp`:
- **Tiefe je Ort** (`beltAt`): Oberkante 200–600 m, Dicke 90–220 m in Wellen von einigen Kilometern, bis zu 40 % höher an
  Plattengrenzen, an seltenen Glutstellen (`hotSpots`) nur 75 m tief.
- Die Schichten (`layers`) behalten ihre Zahlen; `layerDepth` streckt die echte Tiefe auf ihre Skala. Alles über 60 m bleibt,
  wo es war. Alle Abfragen gehen über `cavePick`/`carveCave`, Karte, Bewuchs und Chunks sehen dieselbe Lage.
- **Barriere**: Unter dem Gürtel liegt die Schicht `crust` ohne Höhlen (30 m, Grenzen verwellt). Raumformen und Gänge, die sie
  berühren würden, entstehen nicht (`beltSide`). Gemessen an drei Orten: überall mindestens 23 m geschlossener Fels. Graben geht weiterhin.
- **Kalte Fenster**: höchstens eins je 2,2 × 2,2 km (`windows`). Ein Schacht (Radius 9–14 m) mit breitem Wendelsims führt vom Abgrund
  durch Gürtel und Kruste; die Regionen ringsum haben keine Lava (`window` je Biom). Beide Enden sind Knoten des Gangnetzes.
  Ringsum liegt **Frostbasalt** (`windowOnly`: Eisbasalt, Reif, blaue Kristalle) – unten heißt Blau „sicherer Weg“.
  Im Schacht gilt nur dessen eigene Form, sonst schnitten Gänge den Sims durch. Drei Fenster zu Fuß geprüft (`cavenet`).
- **Neue Biome im Gürtel**: Schwefelhöhlen, Aschehöhlen, Obsidianfelder, dazu Basalthallen und Magmatiefen. Schicht `under` darunter ist
  Platzhalter (Kristall, Pilze, Leuchtgrotten), bis die Unterreiche kommen (`docs/ideas/hoehlen.md`, Abschnitt 11).
- Offen: Der Schlund als zweiter Durchgang; einzelne Bachschwinden haben 1–7 offene Voxel im Felsbett (gemeldet von underwater).

## D-H10 – Echte Lava: Flüssigkeit, Seen mit Ufern, Ströme und Fälle
Wunsch des Nutzers (2026-12-22): „richtige Lava“. Bisher war `lava` ein festes, leuchtendes Material; der Spiegel hing an der
Mittelhöhe jeder Region, Seen endeten an Biomgrenzen als senkrechte Wand.
- **Material**: `lava` ist `liquid` mit `"animate": "lava"` (`MAT_MOLTEN`), dazu `lava_fall` (`"lavafall"`) und das feste `magma_rock` für
  glühende Risse und Ufer. Code unterscheidet `isLava` und `isWater`; nur Wasser gluckert, dämpft den Klang unter dem Spiegel und zählt
  als Tiertränke. Lava ist für Tiere kein Boden.
- **Oberfläche** (`shaders/lava.glsl`, aufgerufen in `materialAlbedo`): treibende Krustenplatten mit glühenden Fugen, offene Schmelze,
  Blasen, die anschwellen und platzen; Fälle mit zähen Strähnen. Die Farbe steuert die Emission, deshalb leuchtet auch im Licht der Höhle nur,
  was offen glüht. In Skripten steht die Zeit still.
- **Aussehen und Licht getrennt** (`LAVA_SEEN`): Im Bild erscheint nur ein gutes Drittel der Emission, sonst wird die Lava durch die
  Augenanpassung in Höhlen gelblich weiß. Ihr Licht auf die Höhle bleibt voll. Testszene `scenes/lava.json`, Bookmarks `lavafall`, `lavastrom`.
- **Körper**: In Lava kommt man nur mit einem Fünftel der Geschwindigkeit voran, sinkt langsam bis zur Hüfte ein und wird dann getragen
  (`Locomotion::lavaSpeed`). Schaden gibt es erst mit Lebenspunkten.
- **Seen**: Alle lavahaltigen Regionen eines Blocks (4 × 4 Regionen, 880 m) und einer Höhenlage teilen einen Spiegel. Etwas mehr als die Hälfte
  der Blöcke ist lavareich, dort laufen Seen durch viele Regionen. Lava nur tief genug im Gürtel, damit keine Schichtgrenze sie abschneidet.
- **Ufer** (`lavaBank`): Wo ein See an eine trockene Region oder einen anderen Spiegel grenzt, hält eine rund 1,6 m dicke Felsbank ihn.
  Am Rand glüht das Gestein, darüber liegt Obsidian.
- **Ströme**: Ein Teil der Lavaröhren im Gürtel führt einen Lavastrom in einem eigenen Felsbett. Er folgt dem Gefälle der Röhre in Stufen.
- **Fälle** (`lavaFallsNear`): höchstens einer je 34-m-Zelle über einem See, aus einem Loch in der Decke, 5 bis 42 m hoch.
- Werkzeug `lavacheck.cpp`: Lavaanteil im Gürtel, Dichtigkeit, Kameraplätze.
- Offen: echtes Fließen (Simulation), Schaden und Hitze, Hitzeflimmern, Klang (Blubbern, Fälle), Lava trifft Wasser.

## D-H11 – Der Schlund: zwei gigantische Löcher auf dem Planeten
Wunsch des Nutzers (2026-12-22): ein sehr seltenes Oberflächenbiom, ein gewaltiges Loch bis unter die Lava, mit sichtbaren Eingängen in Höhlen,
Nebelschwaden, Wurzeln und Riesenpilzen, in der Größenordnung und Vielfalt von „Made in Abyss“ (eigene Gestaltung, nichts übernommen).
„Es gibt nur 2“, zufällig verteilt.
- **Ort** (`Chasms::place`, `placeChasms`): `count` Stellen aus dem Seed, nur nach der Planetenkarte (180–900 m hoch, ruhiges Umland, Klima mit
  Pflanzenwuchs, mindestens 300 km vom Start, weit auseinander). Arbeit am Gelände verschiebt sie nicht. Ein sanfter Wall lenkt Flüsse um das Loch herum.
- **Form** (`engine/world/Chasm.*`): rund 1 km breit, 4 km tief. Die Wand ist ein Abstandsfeld mit Ausbuchtungen, Pfeilern und Simsen; anders als
  Höhlen gibt es das Loch in **allen** Ebenen, man sieht es also von weitem. Chunks nur aus Luft kosten nichts.
- **Zonen** (`caves.json` → `chasm.zones`): Rand mit Wasserfällen, Hängewald auf Terrassen, Glutring (Lavagürtel im Anschnitt), Pilzterrassen,
  Kahle Wand, Kristalldornen, Lichtloses Meer mit Titanengerippen. Jede hat Gestein, Simse, Bewuchs, Hängendes und eigene Inhalte (`pieces`).
- **Öffnungen** (`mouth`): rund 150 große Seitenöffnungen mit Halle und Leuchtendem darin, von der anderen Seite aus sichtbar. Echte Höhlen
  schneidet die Wand an, wo sie liegen. In der Nähe hat der Lavagürtel eine feste Tiefe und keine Lavaseen, damit nichts offen ausläuft.
- **Wendelpfad**: ein Pfad vom Rand bis zum Meer, 35 km lang. Er folgt der geglätteten Wand, Höhlen und Bewuchs lassen ihn frei.
  `chasmpath.cpp` geht ihn Meter für Meter ab.
- **Luft** (`shaders/chasm.glsl`): Das Tageslicht nimmt mit dem sichtbaren Himmelsausschnitt ab, die Sonne fällt nur durch die Öffnung ein, Nebelbänke
  ziehen hindurch (`mist`). Strahlen, die das Ende der Voxel erreichen, sehen den Himmel nur durch die Öffnung. Ganz unten schimmert das Meer schwach.
- Testszene `scenes/chasm.json` mit `scenes/headless_chasm.json`, Bookmarks `schlund`, `ohnegrund`, `haengewald`, `glutring`, `pilzterrassen`,
  `kristalldornen`, `lichtloses_meer`. Werkzeug `chasmview.cpp` (CPU-Ansicht in Sekunden).
- Offen: Tiere und Klänge je Zone, größere Gefahr mit der Tiefe, die Unterreiche daneben, fallendes Wasser als Gischt.

## D-H12 – Hängender Bewuchs: Moos, Bartflechten und Lianen in Höhlen und an Bäumen
Wunsch des Nutzers (2026-12-22): hängendes Moos, Lianen und hängende Vegetation, wo es Sinn ergibt. (D-H11 ist der Schlund.)
- **Höhlen**: zwei neue Deko-Arten für die Decke in `caves.json`: `beard` (ausgefranster Vorhang aus einzelnen Strähnen) und `lianas`
  (lange beblätterte Stränge, manche von Halt zu Halt gespannt). Jedes belebte Untergrundbiom hat eigene Farben und Mengen: Mooshöhlen
  und Regenwaldhöhlen viel, Wurzelhöhlen Haarwurzeln, Leuchtgrotte mit leuchtenden Spitzen, Insektenbau Seide. Eis, Lava und Kristall bleiben kahl.
- **Bäume** (`worldgen.json` → `hanging`): Beim Backen merkt sich jede Baumvariante Haltepunkte unter Ästen und Laub. Beim Stempeln
  entscheidet der Standort, was daran hängt: Bartflechten im Kühlen und Feuchten, Moosbehang in feuchten milden Lagen, Lianen im Warmen.
  Maßstab sind Bodenfeuchte, Jahresniederschlag und Jahresmittel. Im Regenwald reicht die nasse Luft. `structures.json` → `"hanging"` ist die Menge je Baumart
  (uralte Bäume mehr, junge weniger).
- Büschelweise statt gleichmäßig: Manche Äste hängen voll, andere bleiben frei.
- Alle neuen Materialien sind Pflanzen, man läuft hindurch. Gezeichnet in den Ebenen 0 und 1, weiter weg wären die Strähnen zu dick.
- Testszene `scenes/hanging.json`.
- Offen: Schwingen im Wind; `sway` rechnet mit der Höhe über dem Pflanzenfuß und passt nicht für Hängendes.

## D-H13 – Spuren und kleine Orte in Höhlen
Wunsch des Nutzers (2026-12-22): mehr Abwechslung unter der Erde, Orte und Strukturen ausdenken; zuerst die Spuren. Ideensammlung
`docs/ideas/untergrund-orte.md`, Daten `caves.json` → `places`, Code `CavePlaces.cpp`, Modelle `CaveModels.cpp`.
- **Zehn Arten**: verlassenes Lager, letzte Rast (Skelett, Laterne, Kreidestriche für die Tage), Höhlenmalerei, Opferstelle, Bau eines Raubtiers,
  Fossilienwand, Schürfstelle, Beute einer Spinne, Korb eines Pilzsammlers, Wegzeichen. Jede hat Tiefe, Biome und Häufigkeit.
- **Platzsuche**: höchstens ein Ort je Zelle (24 × 14 × 24 m). Gesucht wird mit dem exakten Höhlenfeld (`sampleCaves`): ebener Boden, genug Höhe,
  für manche Arten eine Wand, für Bilder eine glatte. Ergebnis je Zelle gemerkt, unabhängig von der Reihenfolge der Chunks.
- **Teile statt fertiger Szenen**: Ein Ort besteht aus einzelnen Gegenständen, die je ihren eigenen Boden finden und sich nicht überlappen. Unter jedem
  Gegenstand wird der Boden eingeebnet. So passt ein Lager auch auf unruhigen Grund und sieht jedes Mal anders aus.
- **Bilder** sind Rasterbilder in `patterns` und färben die sichtbare Felsoberfläche selbst: Malerei, Kreidestriche, Kratzspuren, Fossilien, Pfeile am Boden.
- **Wegzeichen** stehen auf einem zweiten Raster und zeigen immer auf einen echten Ort im Umkreis von 70 m; gibt es keinen, entfällt das Zeichen.
- Höhlendeko (Tropfsteine, Pilze, Geröll) hält Abstand. `inspect` nennt den Ort. Auf der Karte erscheinen Spuren nicht, man soll sie finden.
- Werkzeug `placefind.cpp` (Anzahl je Art, Kameraplätze), Testszene `scenes/cave_places.json`.
- Offen: Beute (braucht Gegenstände in der Welt), Zustände wie überwachsen oder geflutet, Pfeile nur bis zum nächsten Ort statt als Kette.

## D-H14 – Untergrundseen und Höhlenflüsse
Der zweite Punkt der Ideensammlung (`docs/ideas/untergrund-orte.md`). Daten `caves.json` → `water`, Code `CaveWater.cpp`.
- **Seen** nutzen die Technik der Lavaseen (D-H10): Ein Block aus 3 × 3 Regionen teilt einen Spiegel, zu trockenen Regionen hin halten Felsufer das Wasser.
  Seen liegen mindestens 58 m unter dem tiefsten Gelände der Umgebung und 95 m über dem Lavagürtel. Wie viele es gibt, folgt dem Klima darüber:
  Regenwald viel, Wüste fast keine.
- **Grund mit Relief** (`deep`, `vary`, `islands`): Das Wasser ist meist 1–9 m tief, dazu kommen Untiefen und flache Inseln. Der erste Versuch ohne eigenen Grund
  ergab bis zu 40 m tiefe, schwarze, leere Becken, und alle Höhlen darunter liefen voll.
- **Gänge bleiben trocken** (`lakePassage`): Wo ein Verbindungsgang oder Wendelgang einen See kreuzt, führt er in einem Felsmantel hindurch. Endet er oben
  im See, steht dort eine Insel mit einer Treppe hinab. Ohne das zerfiel das Wegenetz in Seegebieten in zwei Teile (größter Teil 78–82 statt 97–99 %).
- **Charakter je See** (`looks`): klarer Kiessee, Leuchtgrund, Tropfsteinsee mit Säulen aus dem Wasser, Kristallsee, Algensee.
- **Flüsse** laufen in 65 % der Schluchten (seltener in trockenem Klima), ein bis vier Meter breit, mit begehbarem Ufer und Felsbrücken darüber.
- **Wasserfälle** aus der Decke in einen See, mit Schaum und Gischt; `waterfallsNear` meldet sie, der Klang kommt damit von selbst.
- **Eis**: In Eishöhlen und Frostbasalt (`frozen`) liegen Seen unter einer festen Eisdecke, dort ohne Fluss und Wasserfall.
- **Spiegelung** (`raymarch.comp`, `mirrorLight`): Wasser unter Tage spiegelt, was selbst leuchtet, und das Licht der Laterne. Ein zusätzlicher Strahl je
  Pixel, nur für Wasser unter Fels.
- **Schimmer** (`waterGlimmer`, `renderer.waterFx.glimmer`): Höhlenwasser leuchtet ganz schwach blaugrün, zum Ufer hin etwas heller. Ohne ihn war jede
  Wasserfläche außerhalb des Laternenscheins ein schwarzes Loch, Flüsse waren nicht zu erkennen.
- Nebenbei behoben: Tropfsteinsäulen über 5,6 m Höhe brachen an der Chunkgrenze ab.
- Werkzeug `lakecheck.cpp` (Anteil, größte Seen, undichte Stellen, Kameraplätze), Testszene `scenes/cave_lakes.json`, Bookmarks `untergrundsee`,
  `hoehlenfluss`, `eissee`. In älteren Szenen sind Kameraplätze verschoben, die sonst unter Wasser oder im Fels lägen.
- Offen: Strömung in Flüssen, Tiere im Höhlenwasser, Boote. Selten stehen am Mantel eines Ganges einzelne Wasservoxel offen (6 in elf geprüften Orten).

## D-H15 – Bergwerke
Der dritte Punkt der Ideensammlung (`docs/ideas/untergrund-orte.md`, B1). Daten `caves.json` → `mines`, Code `engine/world/Mines.*`.
- **Einstieg** sind die alten Stollen, die es an der Oberfläche schon gibt (`mine_adit`, D-G35): Hinter dem Mundloch geht der Gang jetzt weiter. Lässt das
  Gelände kein Bergwerk zu (zu dünne Decke, zu viele Hohlräume), bleibt es beim alten Stollen mit Versturz.
- **Ein Bergwerk ist geplant, nicht gewürfelt**: Hauptstollen, Haspelkammer mit Schacht, zwei bis vier Sohlen, verbunden durch Treppengänge. Die Strecken folgen
  einer gebogenen Erzader. Darüber liegen Abbaue, wo die Ader herausgeholt wurde, abseits Steigerstube, Pulverkammer, Barbaranische und Versuchsstollen.
  Der Plan entsteht einmal je Bergwerk und wird gemerkt; die Chunks lesen ihn nur.
- **Anschluss an die Höhlen**: Strecken brechen von selbst in Naturhöhlen durch. Geschieht das nirgends, wird ein Stollen zur nächsten Höhle getrieben, wenn eine erreichbar ist.
- **Drei Zustände** (`states`): verlassen; eingestürzt (Versturz hinter dem Mundloch mit schmaler Umgehung, Brüche in den Strecken); abgesoffen (unterste
  Sohle knietief oder ganz unter Wasser, der Spiegel steht im Treppengang). Der Fels um das Wasser ist dicht.
- **Erz nach Gestein** (`ores`): Eisen, Kupfer, Silber, Goldquarz, Kohle. Die Ader ist in Strecken und Abbauen zu sehen.
- **Reihenfolge**: Bergwerke werden zuletzt gezeichnet, nach Höhlen und Strukturen. Naturhöhlen fragen nie nach Bergwerken (`sampleRockCaves`), sonst drehte sich
  die Planung im Kreis. Spuren (D-H13) entstehen in Bergwerken nicht.
- **Wege frei**: Hunte und Vorräte stehen nur in Ecken, durch die kein Weg führt. Im ersten Entwurf versperrten sie ganze Sohlen; gefunden hat das `minecheck.cpp`,
  das jedes Bergwerk mit dem Körper des Spielers abläuft.
- **Felsmantel**: Der eingeebnete Vorplatz senkt das Gelände bis etwa 9 m hinter dem Stollen ab, Hauptstollen und Umgehung ragten dort aus dem Hang. Wo
  Gelände fehlt, bekommen sie Fels darum (`Part::walled`). Eine Umgehung gibt es nur bei genug Deckung, sonst ist das Bergwerk verlassen statt eingestürzt.
- Werkzeug `minecheck.cpp` (Liste, Begehbarkeit, undichte Stellen, Löcher ins Freie, Kameraplätze), Testszene `scenes/mines.json` mit `scenes/headless_mines.json`.
- Schachtleitern sind kletterbar (Material `ladder`, D-P9).
- Offen: Fahrende Hunte und bewegliche Haspel, Beute, eigene Geräusche.

## D-H16 – Laterne nach Tageslicht
Tagsüber ging die Laterne erst 3 m unter dem Gelände an. In Stollen mit wenig Fels darüber (Umgehung eingestürzter Bergwerke) war es deshalb stockdunkel.
- Sie geht jetzt zusätzlich an, wenn vom Auge aus kaum eine Richtung ins Freie führt: 128 Strahlen über die ganze Kugel, bis 24 m; Laub, Pflanzen und
  Glas lassen Licht durch, sonst ginge sie im dichten Wald an (`game/Daylight.*`).
- Schwelle `render.lanternDaylight` 0,08: 3,5 m hinter einem Mundloch sind rund 5 % offen, im dichten Wald 37 %. Aus geht sie erst beim 1,6-Fachen,
  damit sie nicht flackert.
- Gerechnet wird nach 0,3 m Bewegung oder alle 20 Bilder. Im Freien endet die Prüfung nach wenigen Strahlen.
- Gilt überall, auch in Häusern fast ohne Öffnung. Die Augenanpassung (D-R16) und das Wetter unter Tage hängen weiter an der Tiefe.

## D-H17 – Wunder: die Zwergenbrücke
Das erste der großen, seltenen Bauwerke mit eigenem Namen (`docs/ideas/untergrund-orte.md`, C1). Daten `caves.json` → `wonders`, Code `engine/world/Wonders.*`.
- **Ort**: eine 24–32 m breite, 34–46 m tiefe Schlucht 85–170 m unter der Oberfläche, darüber ein gemauerter Bogen mit Brüstung, Laternen und kleinen
  Bögen über dem großen. An beiden Enden liegt ein Vorplatz im Fels mit zwei Wächtern (Zwerge in Rüstung, 7 m hoch) und Glutschalen. Auf der einen Seite
  steht das Tor mit Runen, ein Flügel offen, dahinter eine 20 m lange Pfeilerhalle; auf der anderen ein Straßentunnel. Beide zerfallen am Ende in eine Höhle.
- **Selten**: höchstens eines je Zelle von 1,5 km, im Schnitt eines auf rund 5 km². Name aus zwei Silben („Zwergenbrücke Narruk“), `inspect` nennt ihn,
  `find`/`goto dwarf_bridge` und die Kartensuche finden die nächste.
- **Höhle und Bauwerk getrennt**: Die Schlucht ist eine Raumform (`CaveForm` mit `deck` > 0), damit Rauschhöhlen, Flüsse, Bewuchs und Gangnetz sie kennen.
  Das Mauerwerk wird wie die Bergwerke zuletzt in den fertigen Chunk gezeichnet, eine reine Funktion des Ortes. Andere Raumformen machen Platz.
- **Anschluss**: Die Höhlen an beiden Enden sind Knoten des Gangnetzes. Waagerechte Gänge entstehen dort immer und breit, sonst nur mit Glück; ein Gang vom
  einen Ende zum anderen entfällt. In der Schlucht legen Gänge keinen Boden: Im ersten Entwurf hing neben der Brücke eine Felsplatte mit Sinterbecken in der Luft.
- **Licht**: 90 % der Schluchten haben einen leuchtenden Himmel (D-H7). Laternen, Glutschalen und Lichter an den Pfeilern sind `lantern_glow`; die schwächeren
  Leuchtkristalle beleuchteten im echten Bild nur sich selbst.
- **Zustände**: heil oder beschädigt (Stück aus der Fahrbahn gebrochen, ein Wächter ohne Kopf); es bleibt immer Platz zum Vorbeigehen. Drei Baustile.
- Werkzeug `wondercheck.cpp` (Liste, Weg über die Brücke, führen beide Enden weiter, undichte Stellen, Kameraplätze), Testszene `scenes/wonders.json`,
  Bookmarks `zwergenbruecke`, `zwergentor`.
- Offen: Vorzeichen auf dem Weg dorthin, Name auf der Karte, wenn man dort war, Zwergenstraße zwischen Brücken, Beute, Klänge.

## D-H18 – Wunder: das Wurzelherz
Der Wurzelstock eines uralten Baums füllt eine Kuppelhalle (`docs/ideas/untergrund-orte.md`, C6). Daten `caves.json` → `wonders.rootHeart`, Code `engine/world/RootHeart.cpp`.
- **Ort**: Halle von 76–88 m Durchmesser und rund 40 m Höhe, Boden 105–150 m unter der Oberfläche, bevorzugt unter Wald. Zwei Gänge führen an das Gangnetz,
  mit denselben breiten Anschlüssen wie bei der Brücke (`CaveForm::wonder`). In jeden kriecht eine Wurzel mit leuchtender Ader hinaus: Wer ihr folgt, findet die Halle.
- **Selten**: nur in Zellen ohne Zwergenbrücke (`share` 0,35 davon, im Schnitt eines auf rund 16 km²). Vorhandene Brücken bleiben, wo sie sind, und der Rest
  der freien Zellen bleibt für weitere Wunder. `find`/`goto root_heart`, Kartensuche und `inspect` kennen es; Name aus zwei Silben („Wurzelherz Urholz“).
- **Aufbau**: Der Stock steht auf zwölf Stelzwurzeln wie eine Mangrove, weitere Wurzeln laufen in die Wände und am Gewölbe entlang, dünne hängen herab. Eine breite Wurzel
  mit erhöhtem Rand windet sich als Weg zur Kammer im Stock; darin hängt das leuchtende Herz. Darunter sammelt sich Leuchtsaft in einem Becken.
- **Technik**: Die Wurzeln werden je Herz einmal als Kette von Kegelstücken ausgelegt (≈ 850), gezeichnet wird ein Abstandsfeld je Voxel, Stücke werden je Chunk und je
  Brick aussortiert. Furchen, Moos und Saftadern hängen am Winkel um die Wurzel, deshalb folgen sie ihr. In groben Ebenen werden Adern und dünne Wurzeln so breit wie ein Voxel.
- **Licht**: drei neue Materialien `sap_gold`, `sap_teal`, `sap_rose` (Leuchtkraft 2–3, Schlieren laufen abwärts). Der Saft beleuchtet die Halle allein, ohne Kristallhimmel.
- Werkzeug `rootcheck.cpp` (Liste, Weg von der Kammer bis in beide Gänge, Anschluss, Kameraplätze), Testszene `scenes/root_heart.json`, Bookmarks `wurzelherz`, `herzkammer`.
- Offen: Zeichen an der Oberfläche über der Halle, Klang (Herzschlag, Tropfen), Beute, Bewohner.

## D-H19 – Wunder: der Spiegelsee
Ein vollkommen stiller See unter einem leuchtenden Himmel, auf seiner Insel ein einziger weißer Baum (`docs/ideas/untergrund-orte.md`, C10).
Daten `caves.json` → `wonders.mirrorLake`, Code `engine/world/MirrorLake.cpp`.
- **Ort**: weite, flache Halle (112–132 m Durchmesser, 36–42 m hoch), Ufer 115–170 m unter der Oberfläche, nicht in Eishöhlen. Zwei Gänge wie beim Wurzelherz.
- **Häufigkeit**: `share` 0,55 der Zellen, die weder Brücke noch Wurzelherz haben: 15 Seen auf 169 km² um den Start. Brücken und Wurzelherzen bleiben, wo sie sind; der
  Rest bleibt frei für weitere Wunder. `find`/`goto mirror_lake`, Kartensuche und `inspect` kennen ihn.
- **Spiegelung**: ohne Änderung am Renderer. Wasser unter Tage hat keine Wellen und spiegelt, was selbst leuchtet, und das Laternenlicht (D-H14). Deshalb ist der Himmel
  (D-H7) hier immer an, und Laub und Rinde leuchten schwach. Mit mehr Leuchtkraft (Laub 1,0) wurde der Baum zu einer weißen Fläche ohne Form.
- **Dichtes Becken** (`CaveForm::Type::LakeHall`, `mirrorLakeFloor`): Grund und Rand zählen als `bank`, kein Gang schneidet sie an. Das Höhlenraster ist gröber als die
  Uferlinie; beim Zeichnen werden die Lücken geschlossen. Der Spiegel liegt auf einem Vielfachen von vier Voxeln und ist so in allen Ebenen gleich hoch.
- **Ufer**: ein heller Sintersaum ohne Tropfsteine und Pflanzen, sonst verstellen sie den Blick aufs Wasser. Trittsteine führen im Bogen vom Eingang (−x) zur Insel.
- **Baum**: 16–18 m hoch, Stamm, acht Äste, 41 Laubballen und hängende Blattschnüre; Wurzeln laufen über die Insel ins Wasser, einzelne Blätter treiben darauf.
  Gleiche Technik wie die Wurzeln in D-H18. Neue Materialien `moon_bark`, `moon_leaf`, `moon_leaf_dim`, `moon_petal`.
- Werkzeug `lakewonder.cpp` (Liste, Dichtheit, Weg von der Insel in beide Gänge, Kameraplätze), Testszene `scenes/mirror_lake.json`, Bookmarks `spiegelsee`, `weisser_baum`.
- Offen: Klang, Boot, Tiere im Wasser; dunkler Fels spiegelt sich nicht. Auf echter GPU nicht gemessen.

## D-H20 – Wunder: die Titanenhand
Eine versteinerte Hand ragt aus dem Hallenboden, die Finger halb geschlossen, in der Handfläche wächst ein Garten (`docs/ideas/untergrund-orte.md`, C5).
Daten `caves.json` → `wonders.titanHand`, Code `engine/world/TitanHand.cpp`.
- **Ort**: Kuppelhalle wie beim Wurzelherz (`CaveForm::Type::RootHall`), 88–100 m Durchmesser, 52–56 m hoch, Boden 130–185 m unter der Oberfläche, nicht in Eishöhlen.
- **Licht**: Der leuchtende Himmel (D-H7) ist immer an, reicht in einer so hohen Halle aber nicht: Im echten Bild war die Hand eine schwarze Silhouette. Deshalb hängt über der
  Handfläche ein Sonnenkristall an der Decke, und Splitter davon stehen am Boden, sechs um den Arm und zwei große vor den Fingern. Neue Materialien `sun_crystal` (warm) und
  `day_crystal` (kühl) mit Leuchtkraft 50 und 44; mit 16 blieb die Rückseite der Finger dunkel. Andere Lichtquellen unter Tage liegen bei 1–4: nur für große Räume verwenden.
- **Häufigkeit**: alle Zellen, die keines der drei anderen Wunder haben und genug Fels bieten (`share` 1,0): 7 Hände auf 169 km² um den Start. Die anderen Wunder bleiben,
  wo sie sind. Weitere Wunder brauchen künftig einen kleineren Anteil hier oder ein engeres Zellenraster. `find`/`goto titan_hand`, Kartensuche und `inspect` kennen sie.
- **Hand**: Unterarm, Handwurzel, vier Mittelhandknochen und fünf Finger aus Kegelstücken (`RootPiece`, D-H18), weich verschmolzen; Gelenke, Beugefalten, Nägel, Risse, Adern,
  Moos auf flachen Stellen. Jede fällt anders aus: links oder rechts, Krümmung der Finger, drei Gesteine; bei rund zwei Dritteln ist ein Finger abgebrochen und seine Spitze liegt in der
  Halle. Am Ringfinger steckt ein Ring mit leuchtenden Runen.
- **Weg**: eine 2,6 m breite Treppe mit Brüstung windet sich um den Arm und endet am Handballen. Sie bleibt unter einer Umdrehung, damit sie nicht in die Handfläche stößt.
- **Garten**: Farne, Blumen, ein kleiner Teich, ein Baum mit leuchtenden Früchten, Ranken über den Rand. Nur Pflanzen ohne Jahreszeit, sonst wäre der Baum im Winter kahl.
  Halme und Blumen gibt es nur in Ebene 0.
- **Geprüft** in echten Chunks: Teich dicht, vom Garten in beide Gänge zu Fuß, bei allen sieben Händen. An jeder führt mindestens ein Gang 70 m weiter; drei der 14 Enden münden in
  natürliche Gänge, die nach 13–28 m zu eng oder zu steil werden.
- Werkzeuge `handview.cpp` (Hand ohne Welt), `handcheck.cpp`; Testszene `scenes/titan_hand.json`, Bookmarks `titanenhand`, `titanengarten`.
- Offen: Klang, Beute, Bewohner, Spuren der Erbauer der Treppe. Auf echter GPU nicht gemessen.

## D-H21 – Katakomben unter den Kapellenruinen
Eine Treppe im Kirchenschiff führt in Grabgänge hinab (`docs/ideas/untergrund-orte.md`, B2). Daten `caves.json` → `catacombs`, Code `engine/world/Catacombs.*`, gebaut wie die
Bergwerke (D-H15): einmal je Kapelle ein Plan aus Teilen, jeder Voxel eine reine Funktion davon, zuletzt in den fertigen Chunk gezeichnet.
- **Ort**: jede Kapellenruine (`chapel_ruin`), unter der genug gesunder Fels liegt: 8 von 9 im 12-km-Quadrat um den Start. Der Eingang ist im Schiff zu sehen, deshalb kein eigenes
  Suchziel: `find chapel_ruin`. `inspect` nennt den Teil der Katakomben.
- **Plan**: Treppe quer durchs Schiff, Absatz, zweite Treppe, Gittertor, dann ein Netz aus 13–20 Knoten im Raster von 9,2 m, 14–23 m unter dem Kirchenboden, 130–230 m Gänge.
  An den Enden Krypta, Beinhaus, Stiftergruft (die am weitesten entfernten) und Grabkammern; ein Teil der Nachbarn ist zu Ringen verbunden.
- **Grabgänge**: drei Reihen Nischen, mit Platte verschlossen (Kreuz, Schrift, Ring), aufgebrochen, mit Skelett, Leichentuch oder leer.
- **Räume**: Krypta mit Kreuzgewölbe auf vier Säulen, Bänken, Altar, Engel und brennender Lampe; Beinhaus aus Langknochen und Schädelreihen; Stiftergruft mit liegender Figur und
  Kerzen; Grabkammern mit bemaltem Putz und Steinsarg, Paar oder Holzsärgen. Mauerwerk aus dem Gestein der Gegend, keine neuen Materialien.
- **Durchbruch**: Eine Wand ist zur nächsten natürlichen Höhle hin durchbrochen (höchstens 45 m), der Gang endet auf dem Höhlenboden. Ohne passende Höhle entfällt er.
- **Portal**: Der Weg durchs Kirchenportal wird von Efeu und Steinen frei gehalten, sonst käme man bei manchen Kapellen nicht hinein.
- **Geprüft** mit `docs/history/caves/tools/catacheck.cpp` in echten Chunks, zu Fuß vom Platz vor dem Portal: alle 8 Katakomben im Umkreis
  vollständig erreichbar, kein auslaufendes Wasser. 7 haben einen Durchbruch; bei einem davon ist die Höhle dahinter nach 4 m zu eng. Kosten je Höhlenchunk unverändert (3873 gegen 3841 ms).
- Testszene `scenes/catacombs.json` mit `scenes/headless_mines.json`, Bookmarks `katakomben`, `beinhaus`, `krypta`.
- Offen: Hügelgräber und Klosterruine als weitere Eingänge, Klang, Beute, Bewohner. Auf echter GPU nicht gemessen.

## D-H22 – Mehr Eigenleben in den dünnen Höhlenbiomen
Schwefel-, Asche- und Obsidianhöhlen, Frostbasalt und Gipshöhlen hatten nur 3–5 Kammern und 6–9 Formen, die anderen Biome 6–9 und 8–14. Jetzt 8–10 Kammern und
10–12 Formen je Biom, zusammen 25 neue Kammern (Muster von D-H4 und D-H5, Daten in `caves.json`).
- **Neue Kammern**: Schwefel: Blaues Feuer, Schlammtöpfe, Säurefäden, Schwefelrosen, Regenbogensalze. Asche: Aschepyramiden, Schlackenkegel, Aschefälle, Lapillikammer.
  Obsidian: Glasblasen, Stricklava, Regenbogenglas, Schneeflockenglas, Glastränen. Frostbasalt: Reifgarten, Erstarrte Fälle, Eisblasen, Blauer Kessel, Eislocken, Erfrorener Hain.
  Gips: Widderhörner, Wüstenrosen, Gipsdünen, Honigschwerter, Nadelteppich. Der verkohlte Wald hat jetzt echte Baumgerippe.
- **Sieben neue Formen** in `CaveFeatures.cpp`: `rose` (Scheiben durch eine Mitte), `curl` (eingerollte Fasern), `bubble` (geplatzte Blasen), `ropes` (Stricklava),
  `snag` (Baumgerippe), `feather` (Reiffedern), `hoodoo` (Erdpyramiden mit Deckstein). Alle Biome können sie benutzen.
- **Kontrast**: Weiße Formen auf weißer Wand sah man nicht. Kammern mit hellen Formen bekommen deshalb dunkle oder farbige Gesteinsbänder. Keine neuen Materialien.
- **Geprüft**: Jede der 45 Kammern der fünf Biome kommt in der Welt vor (`roomfind.cpp`), Chunks sind reproduzierbar, Formen an Chunkgrenzen nicht häufiger abgeschnitten als vorher
  (`seamcheck.cpp`). Kosten im Rauschen der Messung: 230–390 m tief 5500–5800 gegen
  vorher 5560–5620 ms (`cavebench deep`), flache Höhlen 4070–4360 gegen 3970–4450 ms. `featurereach.py` prüft die Größen gegen die Reichweite der Raster ohne Spielstart.
- Testszene `scenes/cave_belt_rooms.json` mit `scenes/headless_caves.json`, Bookmarks `blaues_feuer`, `regenbogensalze`, `wuestenrose`, `reifgarten`.
- Offen: Klang und Dampf an den Schloten, Gefahr durch Gase. Auf echter GPU nicht gemessen.

## D-H23 – Höhlen des Meeres
Geflutete Höhlen mit eigenen Biomen, auf Wunsch des Nutzers. Daten `caves.json` → `seaCaves`, Code `engine/world/SeaCaves.*`, gebaut wie die Bergwerke (D-H15): je Zelle von 2 km einmal
ein Plan aus Teilen (Röhre, Halle, Nische), jeder Voxel eine reine Funktion davon, zuletzt in den fertigen Chunk gezeichnet.
- **Vier Arten**: hinter der Wand jedes blauen Lochs und Karstlochs (`blueHolesNear`, D-U18/D-U20) mit Galerien in mehreren Tiefen; Meeresgrotten in Steilküsten mit halb
  gefluteter Halle; Höhlen in Hängen unter Wasser; Einstürze im offenen Meeresgrund. Suche: `find sea_cave_hole|grotto|cliff|pit`, `inspect` nennt Höhle und Biom.
- **13 Unterwasser-Höhlenbiome** (`looks`) nach Tiefe, Wassertemperatur, Art und Hitze: Brandungsgrotte, Algentor, Korallengewölbe, Versunkene Tropfsteine, Gipsschwerter, Leuchtgarten,
  Schwefelschleier, Glutspalten, Schwarzer Grund, Eisdom, Perlengrund, Kreidelabyrinth, Knochengrund. Jede Höhle mischt höchstens drei; nahe am Lavagürtel kommen heiße dazu.
- **Orte darin**: Luftglocken mit Ufer, manche mit Lager; versunkener Schrein mit Perle; Boote, Treibgut.
- **Wasserdicht**: Um jeden Hohlraum und um den Schacht der blauen Löcher schließt ein Mantel aus Fels die Naturhöhlen ab (der Schacht von 516 km O / 912 km S grenzte vorher an trockene Höhlen), darüber bleiben 4,2 m Fels bis zum Grund. Alles unter dem Meeresspiegel ist Wasser außer in den Luftglocken.
- **Bewuchs** wird mit dem Plan ausgerechnet (Strahlen von den Achsen an die Wand), nicht über die weltweiten Anker: Die kennen diese Hohlräume nicht.
- **Geänderte Nachbarn**: `Game::updateWaterView` sucht den Wasserspiegel nicht mehr in der Felsdecke eines gefluteten Gangs. `blueHoleCell` merkt sich die letzte Zelle je Thread, vorher
  warteten die Generator-Threads am blauen Loch aufeinander.
- **Geprüft** mit `docs/history/caves/tools/seacaves.cpp` in echten Chunks, schwimmend von den Eingängen: blaues Loch (25 Hallen), Karstloch (28), Einsturz an der Küste (11) und in 940 m Tiefe (22), Klippe (11),
  Grotte (8) und Eisgrotte (4) vollständig erreichbar, nirgends Wasser neben Luft. In drei Meeresgebieten 11–13 Höhlen je 100 km². Ein Chunk mit Meereshöhle kostet
  7–11 statt 3–6 ms; die Planung einer Zelle einmalig 1–3 s Rechenzeit samt neuer Hydrologie-Kacheln (im Job), weiter als 9 km im Land entfällt sie.
- Testszene `scenes/sea_caves.json` mit `scenes/headless_mines.json`, Bookmarks `meeresgrotte`, `leuchtgarten`, `glutspalten`, `eisdom`, `meeresschrein`.
- Offen: Tiere, Strömung, Klang, Beute. Auf echter GPU nicht gemessen.

## D-H24 – Schmugglerhöhle
Ausgebaute Halle hinter einer Meeresgrotte (D-H23), auf Wunsch des Nutzers. Daten `caves.json` → `seaCaves.hideout`, Code `engine/world/SeaHideout.*`; Plan und Gang legt der
Erbauer der Meereshöhlen in `SeaCaves.cpp` (`hideout`) an.
- **Was da ist**: Steg auf Pfählen, vertäutes Boot, Kran mit Kiste darüber, am Ufer Fässer, Kisten, Säcke, Tisch mit Karte und Münzen, Hängematte, Truhe mit Gold, Laternen. Wo etwas steht,
  würfelt jede Höhle neu; der Weg vom Steg zum Gang bleibt frei.
- **Verborgener zweiter Ausgang**: Hinter einem halb zugezogenen Segeltuch steigt ein gehauener Gang mit Holzrahmen landeinwärts, zuletzt führt eine Leiter (Material `ladder`, D-P9) in einen Hohlraum
  zwischen drei bemoosten Felsen. Er liegt nie an Wasser, an Orten oder am Steilhang; findet sich keine Stelle, bleibt die Grotte unbewohnt.
- **Häufigkeit**: 80 % der Grotten, in die ein Boot passt und deren Meer im Mittel wärmer als 3 °C ist. In Fjorden mit hohen Steilwänden findet der Gang meist keinen Ausgang.
- **Neu an den Meereshöhlen**: `Part::cut` = von Menschen gehauen (glatte Wände, Gestein der Gegend, kein Bewuchs). Behoben: Felsblöcke in engen Gängen konnten den Weg versperren (Fjordgrotte
  25,3 km O / 29,6 km N, zwei Hallen unerreichbar) und sind dort jetzt kleiner; Fundstücke liegen nicht mehr vor Gangöffnungen.
- **Leitern** (`game/player/Climbing.cpp`): Die Klettererkennung tastete nur 25 cm vor dem Körper und griff an einer 10 cm dicken Leiter vorbei, auch in den Bergwerken; sie prüft jetzt jeden Voxel
  bis dahin und die Lücken zwischen den Sprossen.
- Suche `find smuggler_cave`, `inspect` nennt den Ort „Schmugglerhöhle“.
- **Geprüft** mit `seacaves.cpp` (Art 4 = nur Schmuggler) in echten Chunks: in zwei Höhlen Ufer, Ausgang und alle Hallen vom Meer aus erreichbar, nirgends Wasser neben Luft.
- Testszene `scenes/smugglers.json` mit `scenes/headless_mines.json`, Bookmarks `schmuggler`, `schmuggler_ausgang`.
- Offen: Truhe und Kisten öffnen (Beute, Schnittstelle `Usable` von player), Schmugglerhöhlen an Seen, Klang. Auf echter GPU nicht gemessen.

## D-H25 – Erzvorkommen
Gemeinsames System für alle abbaubaren Vorkommen, auf Wunsch des Nutzers plastisch: Jede Sorte hat eine eigene Form, die aus dem Fels ragt. Gebaut ist Stufe 1 aus `docs/ideas/erze.md`:
**Kohle** (Flöze, die als gebrochene Kanten vorstehen), **Kupfer** (verästelte Bäumchen mit grüner Kruste), **Zinn** (kurze dunkle Kristalle auf Quarz). Daten `caves.json` → `ores`, Code `engine/world/Ores.*`.
- **Vorkommen = dünne, gebogene Lage** von 4–9 m Radius im Fels (Gang oder zwei bis drei Flöze) um einen Punkt im Freien. Im Fels ist sie Erz und taubes Gestein und lässt sich weitergraben; Strahlen in der
  Lage finden, wo sie die Wand trifft, dort wachsen die Stücke senkrecht zum Fels. Daneben ist der Fels verfärbt.
- **Wo**: je Zelle (40 × 40 × 26 m) höchstens eines, am geräumigsten von bis zu fünf zufälligen Höhlenpunkten; dazu an Wänden unter freiem Himmel (steilste Stelle je 170-m-Zelle, nicht bei Orten). Die Sorte
  folgt Gestein und Tiefe: `rocks` volle Häufigkeit, sonst `elsewhere`. Zinn liegt fast nur im Granit, Kupfer im Schiefer, Gneis, Dolomit, Basalt, Buntsandstein, Kohle in Schichtgesteinen.
- **Reihenfolge**: nach der Höhlenwand, vor Bewuchs, Bauten, Bergwerken und Wundern; diese dürfen ein Vorkommen anschneiden. Nur Ebenen 0–2.
- **Bergwerke** nutzen dieselben Materialien, neu mit Zinn im Granit. **Abbauen** (`mining.json`, Bereich player): Gruppen dürfen mit `materials` einzelne Materialien nennen; Kohle, Kupfererz und Zinnerz
  sind eigene Gegenstände und geben Bergbau-Erfahrung (`skills.json`).
- `probeRock` kann den Boden auf einem Raster abfragen (`raster`): tief unter der Oberfläche zählt die genaue Höhe nicht. Planung rund 4 ms je Zelle, einmalig.
- **Geprüft**: in Kalk, Schiefer und Granit je rund 40 Vorkommen auf 180 × 180 × 260 m; im Spiel Kupfer abgebaut (Gegenstand und Erfahrung kommen an), Suche, Inspektor, Bilder im echten Renderer. Höhlenchunks
  kosten 6 % mehr Rechenzeit (`cavebench.cpp`), doppelt erzeugte Chunks sind gleich (`seamcheck.cpp`).
- Suche `find ore_coal|ore_copper|ore_tin` (bis 150 m über und unter der eigenen Höhe), `inspect` nennt das Vorkommen. Testszene `scenes/ores.json`, Bookmarks `kohlefloez`, `kupfergang`, `zinngang`.
- Offen: höhere Stufen, Verwendung (Herstellen), metallischer Glanz (Wunsch an Rendering), Spuren an flacher Oberfläche. Auf echter GPU nicht gemessen.

## D-H26 – Eisen, Blei, Schwefel
Zweite Stufe der Erzvorkommen (D-H25), auf Wunsch des Nutzers, wieder jede Sorte mit eigener Form:
- **Eisen** (`knob`): rostrote runde Knollen, die übereinander aus dem Fels quellen, manche aufgeplatzt und innen dunkel; der Fels daneben ist rostig. In allen Gesteinen, doppelt so oft in Buntsandstein,
  Mergel, Basalt, Gneis und Kreide.
- **Blei** (`cube`): graue, ineinander gewachsene Würfel, manche mit Stufen in der Ecke, auf einem hellen Band. In Kalk, Dolomit und Mergel, anderswo selten. Die Würfel stehen gerade im Voxelraster,
  gedrehte sehen aus wie Klumpen.
- **Schwefel** (`needle`): Büschel dünner gelber Nadeln mit hellen Spitzen. Im Basalt bis zur Oberfläche, sonst nur nahe der Lava: `heat` = Meter über dem Lavagürtel (D-H9), bis 25 m volle Häufigkeit, ab
  90 m keine, in jedem Gestein, unter dem Gürtel nicht mehr. Wo der Gürtel hoch liegt (Plattengrenzen, Hotspots), zeigt sich Schwefel also früher.
- **Bergwerke**: Eisen nutzt die neuen Materialien, neu ist Blei in Kalk und Dolomit. **Abbauen**: Eisenerz, Bleierz und Schwefel sind eigene Gegenstände mit Bergbau-Erfahrung; auch der Schwefel der heißen
  Höhlen (`sulfur`) zählt jetzt als Schwefel statt als Stein.
- **Anteile**: Die Gewichte teilen sich eine Zelle, neue Sorten verschieben deshalb die alten. Nach jeder neuen Stufe `scenes/ores.json` und die Bookmarks prüfen (`orefind.cpp`); drei Orte aus D-H25
  zeigen jetzt auf neue Stellen.
- **Geprüft**: Zählung in Kalk, Basalt, Granit, Schiefer; Eisen im Spiel abgebaut, Suche und Inspektor; Bilder im echten Renderer. Alle Erze zusammen kosten gut 5 % Rechenzeit je Höhlenchunk, keine Nähte.
- Suche `find ore_iron|ore_lead|ore_sulfur`, Testszene `scenes/ores.json`, Bookmarks `eisenknollen`, `bleiwuerfel`, `schwefelnadeln`.
- Offen: Silber, Gold, Wolfram, Obsidian, Mithril; Verwendung; metallischer Glanz. Auf echter GPU nicht gemessen.

## D-H27 – Silber, Gold, Wolfram
Dritte Stufe der Erzvorkommen (D-H25), auf Wunsch des Nutzers: seltener, tiefer und mit wenigen, dafür auffälligen Stücken.
- **Silber** (`wire`): Drähte, die sich aus dem Fels kringeln, am Fuß schwarz angelaufen. Granit, Gneis, Schiefer, Kalk, volle Häufigkeit zwischen 70 und 320 m Tiefe.
- **Gold** (`flake`): Körner und dünne Blättchen auf Buckeln aus Quarz, das Band daneben ist Quarz mit Goldspuren. Granit, Gneis, Schiefer, 110 bis 420 m.
- **Wolfram** (`blade`): schwere dunkle Klingen, dazwischen kleine bläuliche Kristalle, die von selbst schwach leuchten (`second` mit Emission), weil der Nutzer Wolfram für Leuchtdinge vorsieht.
  Granit und Gneis, 180 bis 520 m.
- Jede Tiefe läuft über ein Viertel ihrer Spanne aus. In anderen Gesteinen kommen alle drei selten vor (`elsewhere` 0,15–0,2), an Felswänden fast nie.
- **Bergwerke**: Silber und Gold nutzen die neuen Materialien; Wolfram gibt es dort nicht. **Abbauen**: Silbererz, Golderz, Wolframerz mit mehr Bergbau-Erfahrung; Wolfram ist das härteste Erz.
- **Geprüft**: Zählung in Kalk und Granit (dort je 180 × 180 × 500 m rund 11 Silber, 13 Gold, 10 Wolfram), Suche und Inspektor im Spiel, Wolfram und Gold im Überleben abgebaut (Silber nicht einzeln), Bilder im echten Renderer, keine Schnitte an Chunkgrenzen
  (`seamcheck` nimmt jetzt Höhen an, sonst prüft es an den Vorkommen vorbei). Vorkommen dürfen je nach Stückgröße weiter über ihren Radius ragen (`OreKind::margin`). Alle neun Erze zusammen
  kosten rund 7 % Rechenzeit je Höhlenchunk. Bookmark `kupfergang` und `kohle_moos` in der Testszene zeigen auf neue Stellen (Anteile, D-H26).
- Suche `find ore_silver|ore_gold|ore_tungsten`, Testszene `scenes/ores.json`, Bookmarks `silberdraht`, `goldquarz`, `wolframklingen`.
- Offen: Obsidian, Mithril und die übrigen Sorten aus `docs/ideas/erze.md`; Verwendung; metallischer Glanz. Auf echter GPU nicht gemessen.

## D-H28 – Obsidian und Mithril
Vierte Stufe der Erzvorkommen (D-H25), auf Wunsch des Nutzers: zwei Sorten, die am Lavagürtel hängen statt am Gestein.
- **Obsidian** (`shard`): Fächer aus scharfen schwarzen Glasplatten mit einer helleren Schneide, in blasser Kruste, damit man es auch in dunklem Fels sieht. Bis 12 m über dem Lavagürtel und im Gürtel
  voll, ab 50 m darüber keines; in Basalt auch bis an die Oberfläche. Der Obsidian der Höhlenwände (`obsidian`) ergibt beim Abbauen denselben Gegenstand.
- **Mithril** (`spire`): hohe schlanke Spitzen (bis 4,6 m), um die sich ein leuchtender Faden windet. Nur im Unterreich: ab 35 m unter dem Lavagürtel, voll ab 110 m (`under`), in jedem Gestein. Wer es
  will, muss durch ein kaltes Fenster (D-H9). Es braucht Platz (`room` = mittlerer freier Abstand), sonst stecken die Spitzen in der Wand gegenüber.
- **Suche**: `find` sah nur 150 m um die eigene Tiefe; für Sorten am Gürtel sieht es jetzt auch dort nach (`oreHeight`).
- **Geprüft**: Zählung unter dem Start (160 × 160 × 170 m am Gürtel 10 Obsidian; 200 × 200 × 330 m im Unterreich 8 Mithril), alle 25 Orte der Testszene, Bilder im echten Renderer, beide Erze im
  Überleben abgebaut und von der Oberfläche aus gefunden, keine Schnitte an Chunkgrenzen. Alle elf Erze zusammen kosten rund 6 % Rechenzeit je Höhlenchunk.
- Suche `find ore_obsidian|ore_mithril`, Testszene `scenes/ores.json`, Bookmarks `obsidianplatten`, `mithrilspitzen`.
- Offen: die übrigen Sorten aus `docs/ideas/erze.md`; Verwendung; metallischer Glanz. Auf echter GPU nicht gemessen.

## D-H29 – Orte im Wandel
Wunsch des Nutzers (2026-12-27): Derselbe Ort soll benutzt, eingestürzt, überwachsen oder überflutet sein können. Daten `caves.json` → `places.states` und
`places.growth`, Code `CavePlaceStates.cpp`.
- **Fünf Zustände** für alle Spuren und kleinen Orte aus D-H13: unverändert, **gerade erst verlassen** (Glut in der Feuerstelle, brennende Laterne oder Kerzen),
  **überwachsen**, **halb verschüttet**, **überflutet**. Knapp die Hälfte der Orte ist verändert. Je Art lässt sich das Gewicht überschreiben (`states`).
- **Überwachsen heißt in jeder Höhle etwas anderes** (`growth` je Untergrundbiom): versintert, bereift, vom Pilzgeflecht überzogen, von Kristallen durchwachsen,
  halb verweht, eingesponnen … Ein fleckiger Belag legt sich auf alles, was offen liegt, auch auf die Gegenstände; dazwischen wachsen kleine Formen des
  Bioms (`drawCaveFeature`), in Sand und Asche kommt eine Verwehung dazu.
- **Verschüttet**: ein Haufen aus ganzen Blöcken des Gesteins ringsum, 0,8–1,4 m hoch, nur mit genug Luft darüber, damit kein Gang zufällt.
- **Überflutet**: ein eigenes flaches Becken mit festem Grund und Rand, der Ort steht 30–50 cm tief darin. So kann nichts auslaufen, egal was darunter liegt.
  In Eishöhlen und Frostbasalt ist er eingefroren. Nicht an Höhleneingängen, die sonst den Rand anschneiden könnten.
- **Kein Ort ist umgezogen**: Der Zustand wird erst nach der Platzsuche aus dem eigenen Samen des Ortes gewürfelt.
- `inspect` nennt den Zustand („Opferstelle (versintert)“). Werkzeug `placefind.cpp` zählt je Art und Zustand, Testszene `scenes/cave_states.json`.
- **Geprüft**: Unter dem Start (200 × 200 × 500 m) 250 Orte, 124 davon unverändert, in der Kälte 211 und 106. Alle zwölf Orte der Testszene im echten Renderer
  gerendert, keine Schnitte an Chunkgrenzen, das Wasser von acht Becken grenzt nirgends an Luft (`poolcheck.cpp`), keine messbare Rechenzeit (`cavebench states`).
  Dabei nachgeholt: Silbererz im Überleben abgebaut (D-H27).
- Offen: Zustände für Katakomben, Schmugglerhöhlen und Wunder; Orte verändern sich nicht, während man spielt. Auf echter GPU nicht gemessen.

## D-H30 – Vorzeichen und Spurenketten zu den Wundern
Wunsch des Nutzers (2026-12-27): Zu Wundern soll etwas hinführen, statt dass man zufällig darauf stößt. Daten `caves.json` → `trails`, Code `CaveTrails.cpp`, Modelle
`TrailModels.cpp`.
- **Die Spur folgt dem Gangnetz** (D-H6): Von beiden Enden des Wunders aus die kürzesten Wege über die Knoten des Netzes, bis 420 m. Drei Arme: zuerst zu den
  Enden von Höhleneingängen, sonst zu den Enden des Netzes, die der Oberfläche am nächsten liegen: Man kommt meist von oben. Kein Gang entsteht oder ändert sich dafür.
- **Jedes Wunder hat eigene Zeichen**, in den Baustoffen seines Stils: Laternenpfosten, Wegsteine und Pflasterreste (Zwergenbrücke), Wurzeln und Triebe mit Leuchtsaft
  (Wurzelherz), weiße Blüten, Wasserschalen und Schößlinge (Spiegelsee), steinerne Finger und Abdrücke riesiger Fingerkuppen (Titanenhand).
- **Je näher, desto dichter** (alle 38 m am fernen Ende, alle 13 m am Wunder), und die auffälligen Zeichen werden häufiger (`near`).
- **Kreidepfeile** an jedem Knoten, an dem man in den nächsten Gang abbiegen muss. Finger und Wurzeln weisen in dieselbe Richtung.
- Einmal je Wunder angelegt und gemerkt; Zeichen sind gewöhnliche Orte (`CavePlace`) und halten Abstand von den Spuren aus D-H13. `inspect` nennt sie („Spur zum Spiegelsee“).
- **Geprüft** an fünf Wundern: 44 bis 57 Zeichen, davon 11 bis 16 Pfeile; die Spuren reichen bis 17–49 m unter die Oberfläche (ohne den Vorzug nach oben waren es 41–113 m). Bis zu einem
  Eingang kam keine davon. Die zwölf Plätze von `scenes/trails.json` im echten Renderer gerendert, keine Schnitte an Chunkgrenzen, keine messbare Rechenzeit je Chunk (`cavebench bridge` gegen
  `bridge,trails`); das Anlegen einer Spur dauert einmalig rund 0,5 s. Werkzeug `trailcheck.cpp`.
- Offen: Klänge als Vorzeichen (Bereich Sound). Spuren zu Katakomben, Bergwerken und Schmugglerhöhlen: D-H31. Auf echter GPU nicht gemessen.

## D-H31 – Spuren zu Bergwerken, Katakomben und Schmugglern
Auf Wunsch des Nutzers (2026-12-27) die Spurenketten (D-H30) auch für diese Orte. Daten `caves.json` → `trails.signs.mine|catacomb|smugglers`, Code `CaveTrails.cpp`.
- **Ein Ziel ohne Anschluss ans Gangnetz**: Bergwerke und Katakomben öffnen sich mit einem Durchbruch in irgendeine Naturhöhle. Von dort wird zu Fuß der nächste Gang des Netzes gesucht
  (`wayToNet`: Flut über begehbare Böden, Stufen bis 1,2 m, 54 m weit), ab da gilt dasselbe wie bei den Wundern. Zwei Arme, 260 m.
- **Zeichen**: Reste von Grubengleisen, Abraum mit dem Erz genau dieses Bergwerks, Grubenstempel mit Lampe und Spitzhacke; Grabkerzen, aufgeschichtete Schädel, die einem entgegenblicken,
  kleine Grabplatten.
- **Schmuggler** haben keinen Weg in die Höhlen (die Meereshöhlen sind dicht). Ihre Zeichen stehen an Land auf drei Wegen bis 160 m um den verborgenen Ausgang: Steinhaufen, deren oberster Stein
  hinzeigt, Laternen mit Blende, die nur vom Versteck weg leuchten, verlorene Fässer und Kisten. Die Wege meiden Wasser, Dörfer und Steilhänge, die Zeichen Stämme und Felsen.
- **Durchbruch der Katakomben (ändert D-H21)**: Er nahm die nächste Höhle, oft eine abgeschlossene Tasche. Jetzt zählt zuerst, ob man von dort ins Gangnetz kommt; sonst wird bis zu einem Gang durchgegraben,
  erst danach gilt die alte Regel. Gänge und Kammern bleiben, wo sie waren.
- Wo zwei Spuren denselben Gang nehmen, steht an einer Stelle nur ein Zeichen.
- Geprüft: 11 von 12 Katakomben mit Durchbruch im Umkreis von 6 km finden Anschluss (die bei −470, −1766 nicht, sie bleibt ohne Spur); `catacheck` begeht vier Katakomben wie zuvor, ohne
  Lecks. Bergwerke bei 3001, 717 und 1861, 945 mit 25 und 15 Zeichen bis rund 200 m. Wunder-Spuren unverändert (48/49/44/57 Zeichen). Chunks doppelt erzeugt sind gleich, an den Chunkgrenzen kein Bruch.
  Höhlenchunks neben Bergwerk und Katakomben kosten rund 10 % mehr als ohne Spuren (`cavebench goals`), an Land kein messbarer Unterschied. Testszene `scenes/trails_places.json`.
- Offen: Klänge, Beute; Schmugglerzeichen an Seen. Auf echter GPU nicht gemessen.

## D-H32 – Portalschreine und Portalsteine in Höhlen
Auf Wunsch des Nutzers (2026-12-27); schließt die Lücke aus D-P5 und D-G39. Daten `caves.json` → `shrines`, Code `CaveShrines.cpp`, Modell `deep` in `ShrineModels.cpp`.
- **Ein Schrein ist ein Wunder** (`Wonder::Kind::Shrine`): Er belegt eine Wunderzelle und bekommt damit eine eigene Halle, zwei Anschlüsse ans Gangnetz, Spuren im Netz (Runensteine, kleine Torbögen,
  schwebende Bruchstücke), `find cave_shrine` und den Namen in `inspect` geschenkt. Das natürliche Wunder dieser einen Zelle entfällt.
- **Verteilung**: einer je Zelle von 250 km mit Land darüber, 352 auf dem Planeten, der erste 3,2–6,5 km vom Start. Bis zu drei Plätze je Zelle werden der Reihe nach versucht. Welche Zellen in Frage kommen,
  sagt allein die Planetenkarte (`caveShrineSpots`); das Gelände dort wird erst angesehen, wenn der Spieler in die Nähe kommt oder jemand den Namen verlangt (Sekunden, deshalb im Job).
- **Name und Partner** stehen damit ohne Geländeabfrage fest: „Schrein im …“ (an Land „am“, unter Wasser „der“), je zwei Zellen sind fest verbunden.
- **Halle**: 40–50 m weit, 17–20 m hoch, Runenkreis im Boden, gepflasterte Wege zu beiden Gängen, fünf Steine, die sich zum Tor neigen, vier Lichtstelen, darüber ein zerbrochener schwebender Ring um
  einen leuchtenden Kern. Der Austritt ist frei, nichts aus der Höhle wächst in die Halle. Fünf Bauweisen nach Untergrundbiom: Schiefer, Kristall, Wurzel, Basalt, Eis.
- **Steine**: Auf dem Tisch jeder Halle liegt einer zum nächsten Schrein an Land. An den vier Wundern (D-H17 bis D-H20) und an jeder zweiten unberührten Opferstelle (D-H13) liegen Steine zum
  Höhlenschrein der Gegend, an Opferstellen auch zu 40 % zu einem an Land. Opferstellen zählen erst, wenn ihre Höhle erzeugt ist: Danach zu fragen würde Hunderte Orte auf einmal anlegen.
- **Geprüft** (`shrinecheck.cpp`): 60 von 352 Schreinen planetenweit gesucht, alle haben einen Platz. In je einer Halle der fünf Bauweisen
  ist der Austritt frei, man kommt zu Fuß in beide Gänge und an den Tisch, alle Steine und Sockel liegen richtig, auch die an den vier Wundern und an einer Opferstelle. Im Spiel: Stein aufgehoben, durchs Tor
  1605 km zum Partner gereist, Portalblick offen. Keine Schnitte an Chunkgrenzen; die Spuren zu Zwergenbrücke, Titanenhand und Bergwerk sind unverändert. Testszene `scenes/cave_shrines.json`.
- **Rechenzeit** (`cavebench`): gewöhnliche Höhlenchunks unverändert, die Chunks der Halle rund 40 % teurer als die Höhle, die sonst dort wäre (`hall` gegen `hall,shrines`).
- Offen: Klang, Karte; Schutz des Austritts gegen Umbauten des Spielers. Auf echter GPU nicht gemessen.

## D-H33 – Zwergenschmiede am Lavasee
Auf Wunsch des Nutzers (2026-12-28), fünftes Wunder. Daten `caves.json` → `wonders.forge`, Code `DwarfForge.cpp`, Halle `CaveForm::Type::ForgeHall`.
- **Eine eigene Ebene im Wunderraster**: Die Schmiede liegt im Lavagürtel (D-H9), unabhängig vom Wunder der Zelle darüber (`forgeOf` neben `wonderOf`). So verdrängt sie nichts, und kein bestehendes Wunder
  ist umgezogen. In gut einem Drittel der Zellen, im Umkreis von 6 km um den Start 23 Stück, 250–570 m tief.
- **Die Halle** (rund 100 m weit, 40 m hoch): In die Rückwand ist ein 25 m hohes Zwergengesicht gehauen, aus dem Mund stürzt Lava in ein Becken. Von dort läuft sie in Rinnen unter sechs Essen hindurch und um den
  großen Amboss herum in den Lavasee. Auf dem Amboss liegt ein halbfertiges Schwert für einen Riesen, die Spitze glüht noch; darüber hängt der Hammer an Ketten.
- **Verlassen, nicht zerstört**: Je Schmiede sind einige Essen erkaltet, und meist fehlt einem der beiden Krane am Kai der Gießlöffel. Ambosse, Werkzeug, Barren, Gussformen, Schlackenhalden, vier Wächter der
  Zwergenbrücke am Weg. Drei Baustile.
- **Die Lava ist die eigene der Halle**: Natürliche Lavaseen reichen nie hinein, der Seegrund ist dicht. Über alle Rinnen führen Platten, man erreicht jeden Platz ohne einen Schritt in die Lava.
- Mauerwerk, Runen, Wächter und Lampen teilen sich Brücke und Schmiede (`namespace dwarf`).
- **Drumherum**: Spuren im Gangnetz (warme Schlacke, Feldambosse, Laternenpfosten), Portalstein auf dem Podest des Ambosses, `find dwarf_forge`, Name in `inspect`.
- **Geprüft** (`forgecheck`): kein Leck am Lavasee, vom großen Amboss aus sind Essen, Krane, Gesicht und beide Gänge erreichbar, die Gänge führen weiter. Erzeugung in der Halle 25 % teurer als ohne sie, abseits davon
  unverändert (`cavebench smith` / `deep`).

## D-H34 – Schatzkammer, Pilzgarten, Eisgrab: Kammern neben den Gängen
Auf Wunsch des Nutzers (2026-12-28), die ersten Orte mittlerer Größe (20–33 m). Daten `caves.json` → `chambers`, Code `CaveChambers.*` (Lage, Abfragen) und `ChamberModels.cpp` (was darin steht).
- **Lage**: höchstens eine Kammer je Raumzelle (rund 310 × 310 × 144 m), seitlich an einem Gang des Gangnetzes, in gesundem, trockenem Fels. Sie werden nach allen anderen Höhlen ausgelegt und zuletzt in den fertigen
  Chunk gezeichnet: Nichts Bestehendes zieht dafür um. `sampleBuiltCaves` kennt alles außer ihnen, `sampleCaves` auch sie. Angeschnittene Rauschhöhlen bekommen eine Felsschale. Welche Art, sagt das
  Untergrundbiom; Gewichte unter 1 lassen Zellen leer.
- **Schatzkammer** (zwei Zustände, drei Baustile): Gewölbehalle hinter einer unberührten Felswand. Nur ein Riss, zwei bis drei Voxel breit, verrät sie; Licht fällt durch. Wer 1 m Fels und Mauer abbaut, steht im Gang
  dahinter, wo einer der Maurer sitzen geblieben ist. Münzhaufen, Truhen, zwei Wächter, am Ende ein König auf seinem Thron oder ein großer Edelstein.
- **Pilzgarten** (gepflegt oder verwildert, zwei Stile): drei Terrassen, eine Quelle speist Rinnen und kleine Fälle, Beete mit je einer Pilzart, Trockengestelle, ein Haus in einem Riesenpilz, das Grab von jemandem, den der
  Gärtner überlebt hat. Der Gärtner selbst fehlt.
- **Eisgrab** (Mammut, Lindwurm oder Riese; nur `frozen_caves` und `frost_basalt`): Halle mit einem Block aus klarem Eis, um den man herumgehen kann. Jemand hat angefangen zu graben und ist erfroren.
- **Klares Eis**: Materialtyp `clear` (`MAT_CLEAR`): für Physik, Abbau und Klang fest, für Licht- und Schattenstrahlen durchlässig wie Wasser. Der Primärstrahl geht gerade hindurch und misst rückwärts, wie viel des Weges Eis war;
  davon hängen Färbung und Trübung ab. Die Seiten spiegeln die Halle an einer geglätteten Normale (die der einzelnen Voxelstufen würde nur flimmern); Wellen gibt es keine.
- **Abstand**: Eine Kammer mit ihrem Zugang liegt ganz in ihrer Zelle, sonst fällt sie weg; so berühren sich nie zwei. Vor dem Eingang räumt sie den Gang frei und legt eine Rampe, wo dessen Boden tiefer liegt.
- **Geprüft** mit `docs/history/caves/tools/chambercheck.cpp` an 38 Kammern (Startgebiet, Wüste, kaltes Hochland): Halle vom Gang aus begehbar, Schale dicht, Schatzkammern verschlossen und durch den Riss einsehbar.
  Ohne den Abschnitt `chambers` ist die Welt voxelgleich mit der davor (`chunkhash.cpp`). Rechenzeit: an gewöhnlichen Orten kein Unterschied, mitten in einem Pilzgarten knapp die Hälfte mehr je Chunk.
- **Dichte** über alle Tiefen: 12–18 Schatzkammern und 8–10 Pilzgärten je km², im kalten Hochland 6–14 und 6–8, dazu 8–9 Eisgräber.
- **Offen**: Beute hat noch keinen Nutzen; kein eigener Klang; Tiere und der Gärtner fehlen.

## D-H35 – Einsiedelei und versteinerter Wald: zwei weitere Kammern
Auf Wunsch des Nutzers (2026-12-28), auf der Technik von D-H34. Code `ChamberHermitage.cpp`, `ChamberForest.cpp`, gemeinsame Helfer in `ChamberKit.hpp`, Daten wie dort in `caves.json` → `chambers`.
- **Einsiedelei** (bewohnt oder verlassen, zwei Baustile): ein in den Fels gehauenes Zimmer mit Bett, Bücherwand, Schreibtisch, Ofen und gezählten Tagen an der Wand. Ein rundes Fenster aus klarem Glas (`glass_clear`,
  Materialtyp `clear` aus D-H34) blickt in eine Halle voller Kristallbalken. Daneben führt eine Tür auf einen Balkon und eine Treppe hinunter zu einem stillen Teich. Bewohnt heißt: Lampe und Ofen brennen, niemand ist da;
  verlassen: Er sitzt noch im Sessel vor dem Fenster. Die Halle liegt 2,8 m unter dem Zimmer (`depth` je Art).
- **Versteinerter Wald**, im Spiel „Begrabener Wald“ (Hochwald oder Windwurf; roter Achat oder blauer Opal): Asche hat einen Wald begraben. Stämme bis zur Decke, gebrochene Stümpfe, liegende Stämme in Trommeln zerbrochen, an deren Enden man Ringe und Drusen
  sieht; Bernstein an der Rinde, Farnabdrücke im alten Boden, eine Fährte quer durch die Halle, ein Nest mit Eiern, ein Gerippe. In den Wänden liegen Boden, Kohleflöz und Ascheschichten übereinander.
  Licht kommt aus dem Ort selbst (die Laterne reicht nur ein paar Meter): Bernsteinband in der Wand, Leuchtpilze an den Stämmen, Drusen in der Decke.
- **Suche**: `find cave_hermitage` und `find buried_forest`; `hermitage` und `petrified_forest` heißen schon die Einsiedlerklause und der versteinerte Wald an der Oberfläche.
- **Nichts zieht um**: Neue Arten stehen hinten in der Liste und nehmen nur Zellen, die bisher leer blieben. Dafür müssen die Gewichte je Biom zusammen höchstens 1 sein, und eine Zelle, die sich für sie entschieden hat, versucht keine
  andere Art mehr (`insist`). Verglichen: alle 248 Kammern in zwei Gebieten von 2 × 2 km stehen unverändert.
- **Geprüft** mit `chambercheck.cpp` (`ONLY=Einsiedelei` wählt eine Art): 9 Einsiedeleien und 9 Wälder (Startgebiet, Wüste, kaltes Hochland), alle vom Gang aus bis hinten begehbar, Schale dicht.
  Die Voxel der älteren Kammern sind dieselben wie zuvor (11 Kammern samt Umgebung verglichen), ebenso die Welt ohne die beiden neuen Arten (`chunkhash.cpp`).
- **Dichte** über alle Tiefen: 4–6 Einsiedeleien und rund 4 versteinerte Wälder je km².
- **Beobachtet**: Steht die Kamera genau auf einer Voxelkante, zeigt der Renderer eine haarfeine Linie, durch die man durch alles hindurchsieht (auch ohne diese Kammern möglich, nicht untersucht). Testkameras stehen deshalb daneben.
- **Offen**: kein eigener Klang, Bücher lassen sich nicht lesen.

## D-H36 – Klänge der Kammern
Auf Wunsch des Nutzers (2026-12-28). Es gilt der Grundsatz aus `docs/SOUND.md`: Ein Geräusch erklingt nur, wenn sein Verursacher da ist.
- **Die Kammer nennt ihre Klänge selbst** (`chamberVoices`, neben den Modellen, denn dort ist bekannt, was wo steht): Ort in der Luft, Voxel dahinter, Größe. `WorldGenerator::chamberVoicesNear` fragt sie ab,
  `engine/audio/ChamberSounds.*` spielt sie. Ist der Voxel weg (abgebaut, geflutet), verstummt der Klang.
- **Was klingt**: in der bewohnten Einsiedelei Ofenfeuer und Wasserkessel, in der verlassenen nichts davon. In beiden fallen Tropfen auf die Kristallbalken und bringen sie zum Klingen, dicke tiefer als dünne, und in den Teich.
  Im begrabenen Wald knarren Stämme unter der Last, Asche rieselt von der Decke, Tropfen fallen auf liegende Stämme. Im Pilzgarten plätschern die vier kleinen Fälle, im Eisgrab arbeitet der Block.
  Die Schatzkammer ist seit Ewigkeiten verschlossen und bleibt still.
- **Selten statt dauernd**: Einzelklänge kommen je Stelle nur alle 20 s bis 3 min (`sounds.json` → `chambers`, `period`), damit die Stille der Höhlen bleibt.
- Alle Klänge sind Platzhalter aus `Synth.cpp` (`fire_loop`, `kettle_loop`, `crystal_ring`, `stone_creak`, `ash_fall`); Aufnahmen ersetzen sie in `sounds.json`. Feuer und Kessel taugen auch für andere Feuerstellen.
- **Geprüft** (`chambercheck`, Zeile „sounds:“): Bei allen 33 geprüften Kammern liegt jede Quelle in der Luft und ihr Voxel ist da. Im Spiel gemessen (`--audio-test`): Ofen −17 dB in 5 m Abstand, Kessel −32 dB, Kristalle −15 bis −38 dB in der Halle und ab −27 dB vom Zimmer aus,
  Stämme −22 bis −40 dB, die Fälle −27 bis −32 dB, der Eisblock −17 bis −40 dB. Alle Verursacher zusammen kosten 0,09 ms je Bild, vorher 0,08.
- **Angehört hat sie noch niemand**: Pegel, Abstände und Tonhöhen sind gemessen, der Klang selbst ist nach Rezept gebaut.
- **Offen**: Zwergenschmiede und Lavaseen sind noch stumm (Lava steht in SOUND.md als eigener Punkt), ebenso Fackeln in Bergwerken und Katakomben.

## D-H37 – Entstehung der Höhlen: Ursache und Etagen
Wunsch des Nutzers: Höhlen sollen allgemein glaubwürdiger wirken, nicht nur je Biom. Bisher wurden Gangform, Wände und Boden unabhängig voneinander gewürfelt. `engine/world/CaveGenesis.*`, `caves.json → genesis`:
- **Ein System, eine Ursache**: Zellen von rund 320 m (`cell`) haben je eine Ursache, gewichtet nach Untergrundbiom (`biomes`). Sie bestimmt Verlauf, Querschnitt, Boden und Bemalung der Gänge:
  *Wasser* (runde Röhre, darunter eine eingeschnittene, pendelnde Schlucht; Kies in der Mitte, Sand und Lehm am Rand), *Riss* (gerade Spalte mit Knicken, ebene Wände, verkeilte Blöcke über dem
  Kopf, blinde Querspalten, Kalzitnaht), *Einsturz* (breite, kantige Hallen, Decke steigt in Schichtstufen zu Domen, darunter Schuttkegel und Blöcke), *Lava* (Röhre mit Bänken, waagerechten
  Fließrillen und Wulstlava). Ohne Gewicht (Insektenbau) bleibt der alte Gang.
- **Etagen**: Jedes System hat feste Höhen (`storeys`, 17–28 m Abstand). Gänge führen über eine Rampe dorthin und laufen dann waagerecht; Knoten des Gangnetzes werden bevorzugt nahe einer Etage gesetzt.
- **Alte Wasserstände**: Der Wasserspiegel liegt heute auf einer Etage in 38–75 m Tiefe (`waterTable`). Auf ihr und darunter fließt in den Wassergängen ein flacher Bach (`brook`), darüber ist es trocken; dort
  bleiben waagerechte Wasserlinien, Lehm und angeschwemmtes Holz (Ort `driftwood`, `"flood": true`). Abwärts geht es also zum Wasser. Keine Bäche in trockenen, gefrorenen und lavanahen Gebieten.
- **Raumformen passen dazu** (`forms`): Schluchten und Schlüssellochgänge eher bei Wasser, Kluftnetze bei Rissen, Einsturzkessel bei Einsturz, Lavaröhren bei Lava.
- **Gilt überall** (Entscheidung des Nutzers nach Bildern aus einem Probegebiet von 700 m um den Start; `area` mit Radius > 0 begrenzt es wieder). Bekannte Höhlenorte verschieben sich dadurch.
- Wer Gänge auswertet, nimmt `gallerySpot` und `genesisProfile` statt eigener Formeln; `galleryFloor` gilt weiter für alle Gänge. Je Chunk merkt sich die Erzeugung bis zu 12 Wasserläufe und 24 Gänge
  (vorher 4 und 12; zu wenige hinterließen Löcher im Bach).
- **Gemessen** (500 × 500 m um den Start, `genesischeck`): 824 Gänge, 46–52 % ihrer Länge waagerecht auf einer Etage, Gefälle höchstens 1:2, höchstens 1 % der Prüfpunkte auf dem Weg versperrt.
  48 Bäche: 0,01 % der Wasservoxel mit Luft daneben, keiner mit Luft darunter. Begehbarkeit (`cavenet`) und Chunknähte (`seamcheck`) wie vorher.
  Rechenzeit (`cavebench`, dreimal abwechselnd): 6,5–7,8 s mit, 7,9–8,8 s ohne, also nicht langsamer.
- **Weltweit geprüft** (neu gegen alt): Wunder, Bergwerke, Katakomben, Kammern, Schreine und Spurenketten bleiben erreichbar und dicht; Gangnetz zu Fuß in Normalland, Wüste und Tropen gleich gut
  (größter Teil 76/72/80 %), im Frost 52 statt 58 %. Bäche in Tropen und Wüste 0,01 % offene Voxel. Rund 2 von 30 Wendelrampen werden von einem Quergang angeschnitten. Bäche enden vor Wunderhallen und an Flüssen und Lava.
- **Offen**: Treibholz ist selten (12 Stellen auf 320 × 320 m); Bäche stehen still und klingen noch nicht; Wendelgänge und Rauschhöhlen haben noch keine eigene Ursache.

## D-H38: Rhythmus der Gänge – Enge, Weite, Ausblicke

**Ziel:** Ein Weg durch die Höhlen soll sich wie eine Reise anfühlen. Gleichmäßig breite Gänge tun das nicht, auch wenn sie seit D-H37
eine Entstehung haben.

**Lösung** (`engine/world/CaveRhythm.cpp`, `caves.json` → `rhythm`): Nur Gänge des feinen Netzes mit Entstehung; Wege zu Wundern bleiben.
* **Engstellen** (`CaveBeat` mit `size` < 0): Spalt von 1,4–1,8 m Breite und gut 2,5 m Höhe, 2–8 m lang, mit ausgeschliffenen Rändern. Vor
  einer großen Halle fast immer (`gate`), sonst selten (`narrows`, `middle`). Man zwängt sich durch, dann geht die Halle auf.
* **Räume** (`size` > 0): Der Gang wächst auf halbem Weg um 1,6–4 m im Radius, die Form macht weiter die Entstehung (Kluft wird hoch,
  Einsturz bekommt eine Kuppel). Hat der Gang sonst keine Engstelle, kommt eine daneben, damit der Raum wirkt.
* **Ausblicke** (`CaveForm::Type::Lookout`): Läuft ein Gang höchstens `reach` m neben einer Halle und mindestens `drop` m über ihrem Boden,
  führt ein kurzer Stollen zu einem Fenster in ihrer Wand, mit Brüstung aus Fels. Gebaut nur, wenn der Blick 9 m weit frei ist.
* **Man passt durch:** Jeder Gang hält einen Kern von 1,4 m Breite und 2,4 m Höhe frei (`genesisProfile`). In Engstellen und Ausblicken wächst
  nichts, große Tropfsteine und Pilze meiden die Mitte der Gänge (`inNarrows`). Vorher standen Säulen im Weg.
* `area` begrenzt den Rhythmus wie bei `genesis` auf ein Gebiet; Radius 0 = überall. Der freie Kern gilt immer.

**Prüfung:** `docs/history/caves/tools/rhythmcheck.cpp` geht mit einem Körper von 0,6 × 1,8 m durch die fertigen Voxel und misst die Sicht der
Fenster (bis 24 Stellen je Art). Am Start (440 × 440 m: 521 Engstellen, 149 Räume, 12 Ausblicke): 0 Engstellen, 1 Raum und 1 Ausblick mit
Hindernis; Frost 0/0/1, Wüste 2/0/0 (dort keine Ausblicke), Tropen (170/47/4, geprüft 16/16/4) 1/4/1.
In den Räumen der Tropen steht Bewuchs im Weg, ohne ihn (`bare`) sind alle 16 frei; Engstellen und Ausblick bleiben auch dann versperrt.
`cavenet` am Start (Probegebiet): größtes Stück zu Fuß 73,5 statt 67,5 %; `cavebench` unverändert. Von 613 Kameraplätzen der Szenen und Bookmarks
lagen 8 danach im Fels (Einsiedelei, Windwurf, Eisenbergwerk werden neu geplant, wenn sich die Gänge ändern) und sind ersetzt.

## D-H39: Licht und Dunst in den Höhlen – Luft je Untergrundbiom

**Ziel:** Von den Ausblicken (D-H38) sahen viele Hallen wie schwarze Flächen mit leuchtenden Punkten aus. Dunst, der das Licht von Pilzen,
Kristallen und Lava aufnimmt, macht Tiefe sichtbar, und jedes Untergrundbiom bekommt seine eigene Luft.

**Lösung:**
* **Lichtgitter** (`engine/render/CaveGlow.*`, `shaders/glow.comp`): 80 × 40 × 80 Zellen zu 1,6 m um die Kamera, Index umlaufend über die absolute Zelle.
  Die CPU gießt alle leuchtenden Kästen (`GpuWorld::lights`, nicht nur die 32 der direkten Abtastung) in die Zellen, aber nur wenn sich Lichter oder
  Fenster ändern. Je Bild gleicht der Shader viermal jede offene Zelle an ihre sechs Nachbarn an. Geschlossene Zellen geben nichts weiter, deshalb
  hält Fels das Licht auf. Wie offen eine Zelle ist, sagen acht Proben in den Voxeln, je Bild für 1/16 der Zellen neu.
* **Dunst** (`shaders/caveair.glsl`, gelesen in `volumetric.comp`): Dichte und Farbe vom Biom am Auge (`Game::updateCaveAir`, in gut 2 s überblendet), dazu
  langsam ziehende Schwaden. Schwaches Licht wird angehoben, starkes flacht bei `limit` ab, sonst sieht man entweder die Pilze nicht oder die Lava füllt das Bild.
* **Dunkel bleibt dunkel** (D-R16): Der Dunst zeigt nur Licht, das unten entsteht. Die Laterne beleuchtet ihn nicht.
* **Werte:** `caves.json` → `air`: Vorgabe und je Biom `density`, `tint`, `glow`, `banks`, `size`, `drift`. Neue Untergrundbiome bekommen hier ihre Luft.
  Live: `renderer.caveAir.haze|glow|limit` (`haze 0` = aus, dann läuft auch das Gitter nicht), `settings.json` → `renderer.caveAir`.

**Prüfung:** 16 Orte aller Tiefen mit und ohne Dunst im echten Renderer (`scenes/cave_air.json`). Bachschwinde bei Tag ohne sichtbaren Unterschied. Eine 8-m-Kammer im Fels neben der
Leuchtgrotte bleibt schwarz (mittlere Helligkeit 0,42 mit, 0,43 ohne von 255), das Licht dringt nicht durch den Fels. Kamerafahrt durch die Kristallhalle: Helligkeit nach dem Einschwingen
75,7–77,2, kein Flackern. Kosten auf lavapipe (640 × 360): `volumetric` 53 statt 8 ms von rund 500 ms je Bild; auf echter GPU noch zu messen.
Magma, Insektenbau und Leuchtgrotte bekamen nach den ersten Bildern halb so dichte Luft, weil der Schleier den Kontrast nahm.
**Offen:** Dünne Wände unter etwa einer Zelle (1,6 m) können Licht durchlassen. Der Dunst ist über das ganze Bild der des Bioms am Auge.

## D-H40: Höhlenbäche und -flüsse fließen und plätschern

**Ziel:** Die Bäche der Gänge (D-H37) und die Flüsse der Schluchten (D-H14) standen still und waren stumm.

**Lösung:**
* **Strömung** (`engine/world/CaveBrooks.cpp`): Die Mittellinie des Betts gibt die Richtung, die Breite das Tempo (eng = schnell), dazu Stellen, an denen das Wasser über Steine läuft.
  Alles Wasser einer Gegend entwässert in dieselbe Richtung. Der Spiegel bleibt eben auf seiner Etage. Werte: `caves.json` → `genesis.flow`.
* **Bild:** Unter Tage füllt ein Job die Karte der Strömung (D-W52, `RiverFlow`) mit den Gewässern der nächsten Etage statt mit den Flüssen darüber. Der Shader bewegt Spiegelung und Grund, zeigt
  Schaum und lässt Wellen im Licht der Laterne glitzern (kein Himmelslicht). „Unter Tage“ heißt mehr als 2 m unter dem Gelände am Ort.
* **Sog:** `Game::updateCurrent` nimmt den Spieler im Höhlenwasser mit, mit denselben Schwellen wie an Land (`current.pull`). Treibgut gibt es unter Tage nicht.
* **Klang:** `WaterFlowSounds` bekommt Quellen entlang der Betten, lauter über Steinen; Fels dämpft sie. `sounds.json` → `water.caveReach|caveGain`.
* Bilder und Szenen warten jetzt auf die Karte der Strömung, auch an Land.

**Prüfung** (`docs/history/caves/tools/brookcheck.cpp`, Start und Tropen): 157 Bäche, 2 Flüsse; an 1223 von 1228 Bachproben und 130 von 140 Flussproben liegt Wasser, 5 von 4577 Proben strömen quer zum
Bett. Bäche 0,45–2,0 m/s, im Mittel 1,1. Im echten Renderer sieben Plätze mit und ohne (`scenes/cave_brooks.json`), Wechsel zu einem Bach im Freien in Ordnung. Schwimmprobe im Fluss: 1,6 m in Fließrichtung bis ans
Ufer, ohne Sog 0 m. Tontest: am Bach Spitze −17 dB, Quellen hinter Fels 30 dB und mehr leiser. Kosten auf lavapipe nicht messbar (Raymarching 98 ms mit, 102 ms ohne), die Karte rund 55 ms in einem Job.
**Offen:** Das Wasser fällt zwischen Etagen nicht herab; an den Gangenden versickert es im Kies.
