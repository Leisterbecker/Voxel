# Unterwasser

Bereich der Sitzung „Voxel: underwater“ (Branch `underwater`). Abgrenzung mit worldgen und caves vereinbart (22.12.).

## Abgrenzung

worldgen (22.12.): einverstanden; Seerosen gehen an underwater, Schilf bleibt bei worldgen. **Die obersten ≈ 1 m unter dem
Spiegel werden nicht umgeformt** (Schilfgürtel, Untiefen aus D-G28). E0 setzt auf worldgen-PR #109 auf (Auen, Altarme).


**worldgen behält** – alles, was *wo* Wasser ist und wie hoch es steht:
- Planetenkarte: Küstenlinie, grobe Meerestiefe aus der Tektonik (Schelf, Tiefsee, Gräben, Rücken, Inselbögen; 2-km-Raster).
- Hydrologie und regionale Wasserkarte: Wasserspiegel je Spalte (`Column::water`, `waterKind`), Lage und Ausdehnung von
  Seen und Flüssen, grobe Flussbetten, wasserdichte Ufer (D-G3), Uferwall, `shore`/`wetland`.
- Alles über dem Wasserspiegel: Strand, Ufervegetation, Schilf/Röhricht (`reeds`, `cattails`, `reed_belt` – sie stehen
  im Flachwasser, prägen aber das Ufer), Küstenformen an Land.

**underwater übernimmt** – alles unterhalb des Spiegels, als Feinform auf der von worldgen gelieferten Grundhöhe:
- Ausformung des Meeres-, See- und Flussbodens unter dem Spiegel (Rippel, Rinnen, Unterwasserklippen, Seeberg-Feinform
  unter 2 km, Riffe) – nur nach unten bzw. bis knapp unter den Spiegel, damit die Ufer wasserdicht bleiben.
- Bodenmaterial unter Wasser (heute `biome.underwater`, `riverbedMaterial`, `lakebedMaterial`).
- Unterwasserbiome nach Tiefe, Klima, Substrat und Gewässerart, mit eigenen Mikrobiomen.
- Wurzelnde und treibende Unterwasserflora (heute `pondweed`, `seagrass`; Seerosen `lily_pads` als Grenzfall – Vorschlag:
  underwater, weil sie im Seegrund wurzeln), Riffe, Muschelbänke.
- Fundorte unter Wasser: Wracks, versunkene Ruinen, Treibgut am Grund (Wracks am Strand bleiben bei worldgen, gleiches Modell).

**Umsetzung wie bei den Höhlen (D-H1):** neue Datei `engine/world/Underwater.cpp` (Teil von `WorldGenerator`), Daten in
`assets/underwater.json`. Erster PR = reine Auslagerung, bitgleich (Karte `cmp`, Chunk-Hash wie `docs/history/caves/tools/chunkhash.cpp`):
Auswahl des Bodenmaterials unter Wasser und die Wasserpflanzen-Einträge wandern nach `underwater.json`, Hooks in
`WorldGenerator::generate()` (Materialzweig `h < water`) und im Spaltenpass (Feinform des Grundes nach der Hydrologie).

**Schnittstellen, die underwater von worldgen liest:** Grundhöhe vor der Feinform, Wasserspiegel und `waterKind`,
Planetenklima (Temperatur, Breite), Tiefe des Meeres aus der Planetenkarte, Abstand zur Küste (für Schelf/Brandung,
falls vorhanden), Fließrichtung/Stärke der Flüsse (für Kolke und Kiesbänke).

caves (22.12.): einverstanden. Unter dem Meer bleiben ≥ 3 m Fels unter dem Grund (`minDepth`). Blaue Löcher und
Klippenhöhlen später als Eingangstyp wie Siphon (D-H3): underwater liefert Lage und Richtung (Abfrage je Zelle), caves
den gefluteten Hohlraum – eigenes Thema nach E2, vorher im Status-Issue melden. Ursprünglicher Vorschlag:

**Grenze zu caves:** Hohlräume im Gestein gehören caves – auch geflutete Höhlen, Seegrotten, Unterwasserhöhlen mit
Luftkammer (D-H3) und deren Dekoration. underwater formt nur den offenen Grund. Gemeinsam abzustimmen: Öffnungen im
Meeresgrund (Blaue Löcher, Höhlen in Unterwasserklippen) – caves liefert den Hohlraum, underwater die Lage/Einbettung
in Riff oder Klippe; und ob die Höhlenschicht unter dem Meer bis an den Grund reichen darf (`minDepth`).

## Stand

- **E0** (D-U1): eigene Dateien `Underwater.cpp`, `assets/underwater.json`.
- **E1** (D-U2–D-U4): Seen mit Schaar und Halde, Kolke in Flüssen; vier Seecharaktere (klar, Sand, Wald, Moor) mit
  Bodenbändern; Unterwasserflora (Armleuchteralgen, Tausendblatt, Wasserpest, Hornkraut, Laichkräuter, Brachsenkraut,
  Hahnenfuß, Krebsschere, Teichrose, Muscheln, Stämme, Steine, Nixenhaar, Funde). Testszene `scenes/underwater.json`.

- **E2** (D-U5): Küstenmeer mit Fels-, Sand- und Mischgrund, Tang und Riesentang, Seegras, Muschelbänken, Riffen und
  Rippeln. Testszene `scenes/sea.json`. Offen: Schelf vor dem Start (worldgen).

- **E3** (D-U6): Wracks (Kogge, Langschiff, Kahn), Ruinen (Turm, Säulenhalle, Kirchturm), Treibgut, Schatztruhe;
  `underwaterFindsNear`. Testszene `scenes/wrecks.json`.

- **E4** (D-U7): warmes Meer nach Wassertemperatur der Planetenkarte: Saumriff (Riffdach, Riffwand, Sandrinnen), Lagune
  (Korallensand, Seegras, Korallenköpfe), Korallengarten (Fleckenriffe); Geweih-, Tisch-, Hirn-, Poren-, Fächer- und
  Weichkorallen, Elchgeweih-, Säulen-, Salat- und Peitschenkorallen, Anemonen, Schwämme, Riesenmuscheln (selten mit
  Perle), Seegurken; Korallenstöcke und -köpfe, Riffbögen, Überhänge, Riffgrotten; türkises Wasser `tropical`. Testszene
  `scenes/reef.json` (≈ 670 km SO vom Start). Atolle und Barriereriffe seit D-U16.
- D-U8: Farbinseln in den Nordseeriffen (Juwelenanemonen, Tote Mannshand, bunte Schwämme), sonst gedämpft.
- D-U9: versunkene Portalschreine (je 250-km-Zelle höchstens einer, auf dem Schelf), Steine an Truhen in der Nachbarregion;
  für die Schreine von player (D-P5), erweckbar erst mit späterer Tauchfähigkeit.
- **E5** (D-U10): Tiefsee nach Grundtiefe: Kontinentalhang, Kaltwasserkorallenriff, Tiefseeebene, Schlotfelder an
  mittelozeanischen Rücken; Glasschwämme, Seelilien, Schwarze Raucher, Walskelett, Leuchtquallen (Biolumineszenz).
  Testszene `scenes/deep.json`.
- D-U11: Die Tiefe wird ab 150 m dunkler, ab 900 m fast schwarz (Abyss-Medium); spärliche Leuchtwesen, Riesenasseln,
  Asselspinnen, Dreifußfische. Bewegte Tiefseetiere: Wunsch an creatures.
- **E6** (D-U12): Eismeer unter ≈ 2 °C: polarer Felsgrund (Anemonen, Weichkorallen, Glasschwämme, Findlinge) und
  Schlick (Schlangensterne, Seescheiden, Eisbergfurchen); gestrandete Eisberge, Wracks mit Reif. Testszene `scenes/polar.json`.
- D-U13: Treibeis auf polaren Meeren: Eisbrocken (D-W47, vorher Eisschollen-Felder) und treibende Eisberge mit Kiel.
- D-U14: Unterseeische Canyons im Kontinentalhang (hangabwärts vom Schelfrand bis ≈ 2600 m, 150–400 m tief), feine Rinnen
  am oberen Hang. Werkzeug `canyonmap.cpp`, Testszene `scenes/deep.json` (`canyon`).
- D-U15: Feinform der Seeberge (Guyots, Rinnen, Nebenkegel mit Kratern, raue Lava); Canyons nur am Küstenhang. Werkzeug
  `smscan.cpp`, Testszene `scenes/deep.json` (`seeberg`, `guyot`).
- D-U16: Riffsysteme warmer Meere: Barriereriffe 2,5–9 km vor der Küste (mit Lagune und Durchlässen), Atolle auf warmen
  Seebergen. Dunkelheit der Tiefsee nach der Tiefe des Auges. Testszene `scenes/reef.json` (`barriereriff`, `atoll`).
- D-U18: Blaue Löcher in Lagunen und auf flachen Bänken warmer Meere (Rand, Trichter, senkrechter Schacht 60–200 m, Schutthügel);
  Hohlräume dahinter von caves über `blueHolesNear` (gebaut, D-H23; ebenso Höhlen in Klippen und im offenen Grund). Werkzeug `holefind.cpp`, Testszene `scenes/blue_holes.json`.
- D-U19: Kleinrelief (`mottle`) auf Lagune und Korallengarten gegen gerade Voxelstufen auf fast ebenen Böden.
- D-U20: Karstlöcher an kühleren Kalk-, Kreide- und Dolomitküsten (Gesteinskarte), Werkzeug `karstscan.cpp`.
- D-U21: Schuttfächer unter den Canyonmündungen (`canyons.fans`).
- D-U22: Tangwälder als eigener Meeres-Charakter (`tangwald`, Riesentang bis an die Oberfläche); Flora-Masken auf 64 Bit
  (bis 46 Meeres-Charaktere; Bit 62 nahm D-G47 für die großen Ströme). Testszene `scenes/kelp.json`.
- D-U23: Brackwasser vor Flussmündungen (`sea.estuaries`, `estuaryAt`, Mündungen aus `Hydrology::mouthsNear`). Testszene
  `scenes/estuary.json`, Werkzeug `mouthfind.cpp`.
- D-U24: Kaltwasserkorallen-Charakter an steilen Canyonwänden (`sea.coralWalls`), Werkzeug `wallfind.cpp`.
- D-U25: Brackwasser mit Muschelbänken bis 20 m, Seegras bis 7 m, Rotalgen. Werkzeug `plume.cpp` (Tiefenkarte einer Fahne).
- D-U26: Meeresflora wählt nach der Steilheit des fertigen Grundes (`sea.bedSlopeFlora`, Flora-Feld `steepMin`): Korallen und
  Gorgonien direkt an Canyonwänden.
- D-U27: Seegraswiesen als Auflage auf Sand- und Mischgrund (`sea.meadows`, Charakter `seegraswiese`): kühl Zostera, warm Neptungras
  (`uw_posidonia`); Flora-Feld `temperatureMin`. Testszene `scenes/seagrass.json`.
- D-U28: Maërl-Grund (Rotalgenkies) als zweite Auflage auf Sand- und Mischgrund 8–30 m (`sea.overlays`, Charakter `maerl`,
  Knollen `uw_maerl`). Testszene `scenes/maerl.json`.
- D-U29: Schwammgärten als dritte Auflage auf dem Kontinentalhang 220–1300 m (Charakter `schwammgarten`, Kugelschwämme
  `uw_ball_sponge|_large`, Glasschwämme). Testszene `scenes/sponges.json`.
- D-U30: Methanquellen als vierte Auflage auf Hang und Tiefsee 400–3000 m (Charakter `methanquelle`, Röhrenwurm-Büsche
  `uw_seep_tubeworms`, Muschelbänke und -felder `uw_seep_mussels|clams`, Bakterienmatten, Karbonatkrusten). Testszene `scenes/seeps.json`.
- D-U31: Gasaustritte der Methanquellen `seepVentsNear` (`UnderwaterSeeps.cpp`, `sea.seepVents`) für die Blasen von rendering.
- D-U32: Vulkangrund als fünfte Auflage nur über Basalt (Overlay-Feld `rocks`): schwarzer Sand, Kissenlava `uw_pillow_lava`, Lavabrocken,
  Säulenstümpfe; Korallen im warmen, Tang im kühlen Wasser. Testszene `scenes/volcanic_sea.json`.
- D-U33: Lavafinger im Vulkangrund (Charakter-Feld `fingers`): Rücken hangabwärts, Richtung je 400-m-Zelle fest.
- D-U39: Schillstreu auch auf den Muschelbänken des Mischgrunds (Flora-Feld `clusterWith`), am Spülsaum und im Watt (kühles Wasser).
- D-U38: Strömungsrinnen in Meerengen (bis 16 km breit, Wasser läuft an beiden Enden weiter): mehr Rinnenfeld, 6–120 m tief, tiefer, breiter, auf die Achse
  der Enge gedreht (`channels.straits`, `straitCurrent`). Werkzeuge `straitfind.cpp`, `mouthmap.cpp … straits`.
- D-U37: Schillstreu (`uw_shell_drift`): Herzmuscheln, Wellhorn mit Laich, Schwertmuscheln auf Schillbänken und im Rinnenboden; Flora-Feld `zones`.
- D-U36: Strömungsrinnen vor Mündungen größerer Flüsse (ab 10 m) häufiger, ab 5 m Tiefe, tiefer, breiter und zur Mündung gedreht (`channels.mouths`, `mouthCurrent`).
- D-U35: Lavafinger nur vor junger Lava (Feld `fingers.youth`, Jugend des Vulkanlands D-G49).
- D-U34: Strömungsrinnen als sechste Auflage auf Sand- und Mischgrund 12–45 m (Charakter `stroemungsrinne`, Feld `channels`): Rinnen längs der Küste mit
  Schill und Kies, Schillbänke an den Rändern, Sandwellen und Strömungsrippeln. Rippeln aller Charaktere ohne Spaltenrauschen. Testszene `scenes/channels.json`.
- D-U17: Seeberggipfel als eigener Charakter (Fels, Kaltwasserkorallen, Glasschwämme, Seelilien, Tiefsee-Gorgonien), Schuttzungen
  am unteren Hang. Testszene `scenes/deep.json` (`seeberggipfel`).

## Etappen (vom Nutzer gewählt, 22.12.)

E0 Auslagerung (bitgleich) + Testwerkzeuge → E1 Seen und Flüsse unter Wasser → E2 kühles Küstenmeer (Seegras, Tang,
Felsriff, Muschelbank, Rippel) → E3 Wracks und versunkene Ruinen → E4 warmes Meer (Korallenriffe) → E5 Tiefsee → E6 Eismeer.

## Unterwassersicht (rendering)

**Stand: Stufe 1, das Fenster aus Stufe 2 (D-R19), Kaustiken und Schwebeteilchen (Stufen 3 und 5, D-R20),
Lichtstrahlen und Wasserlinie (Stufen 4 und 7, D-R21), Blasen (Stufe 6) und Eis von unten (D-R23) sind umgesetzt.** Farbe und Trübung je Gewässer stehen in
`assets/underwater.json` → `media` (Wahl nach Biom, sonst Gewässerart) und dürfen von underwater geändert und ergänzt werden.

Ausgangslage vor D-R19 (`raymarch.comp`): Von oben sieht man durch die Oberfläche den Grund, gedämpft mit festen
Koeffizienten (0,55/0,14/0,09 je m) entlang des Sichtstrahls. Es fehlt: Licht, das den Grund erreicht, wird nicht nach
Wassertiefe gedämpft (Sonnenstrahl überspringt Flüssigkeiten); eine Kamera *im* Wasser hat keine eigene Behandlung
(kein Wassernebel, Himmel statt Wasseroberfläche von unten).

Vorschlag in Stufen, jeweils mit Werten je Gewässer (Farbe/Trübung aus `underwater.json`, nach Biom und Ort):
1. **Wasser als Medium** – Kamera unter dem Spiegel: Absorption und Streuung (Wassernebel) statt Luftdunst, Farbe und
   Sichtweite je Gewässer (klarer Bergsee 20–30 m, Moorsee 1–2 m braun, Nordsee 5–10 m grün, Riff 30–40 m blau).
   Licht am Grund und an Schwebeteilchen nach Tiefe gedämpft (rot verschwindet zuerst), Tiefe = Spiegel − Punkt.
2. **Oberfläche von unten** – Snelliusfenster (Himmel nur in einem Kegel von ≈ 97°, außerhalb Totalreflexion des
   Grundes), bewegte Wellennormalen, Sonnenscheibe verzerrt.
3. **Kaustiken** – Lichtnetz auf Grund und Körpern im Flachen, aus der Wellennormale projiziert, nimmt mit der Tiefe ab.
4. **Lichtstrahlen (God Rays)** – volumetrisches Sonnenlicht im Wasser, wie D-W3 aber mit Wasser-Phasenfunktion,
   Schatten von Tang/Wracks.
5. **Schwebeteilchen** – Plankton, Meeresschnee in der Tiefe, aufgewirbelter Sand; als Bildschirmpartikel wie Regen
   (nach dem TAA), Dichte je Biom.
6. **Blasen** – Atemblasen des Spielers, aufsteigende Ketten aus Schloten/Faulschlamm/Quelltöpfen, Wirbel unter
   Wasserfällen, Blasen beim Eintauchen. Erst als Partikel nach dem TAA, später ggf. als kleine Instanzen.
7. **Übergang** – Wasserlinie quer durchs Bild beim Auftauchen, Tropfen/Verzerrung kurz nach dem Auftauchen.
8. **Tiefe und Biolumineszenz** (E5) – ab ≈ 200 m Dunkelheit, leuchtende Materialien (`emissive`) tragen das Bild; die
   Augenanpassung (D-R16) muss dafür unter Wasser ebenso nach Lichtquellen gehen.

**Wünsche aus E1:** dünne Unterwasserpflanzen (`"blades": true`) auch hinter der Wasseroberfläche als Halme zeigen (heute
nur für Primärstrahlen); Wiegen unter Wasser nach einer langsamen Strömung (in Flüssen flussabwärts) statt nach dem Wind.

Dazu Sound (gedämpfter Mix, Blasen, Brandung von unten; `Acoustics` kennt „Unterwasser“ schon), player (Tauchen, Luft,
Auftrieb, Schwimmen) und creatures (Fische, Schwärme). Reihenfolge mit rendering absprechen, sobald E1 sichtbare Seen
liefert; 1 und 5/6 sind für E1/E2 am wichtigsten.
