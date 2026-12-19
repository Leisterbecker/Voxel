# Landschaftscharakter: Vielfalt statt Flickenteppich

Stand: 2026-12-19, Wunsch des Nutzers in der Sitzung „Voxel: worldgen“ (nach A3 und D-G22). Spezifikation und Plan für
den Bereich Welt; Vorrang vor weiteren Klimabiomen (Steppe, Wüste, Mittelmeer, Savanne, Tropen bauen darauf auf).

## Ziel (Worte des Nutzers, zusammengefasst)

Jedes Biom abwechslungsreich, nicht monoton: kein Flickenteppich aus zufällig, aber großräumig gleichmäßig gesetzten
Elementen. Vegetation, Gestein, Mikrobiome, geographische Besonderheiten und Gewässerverteilung so anlegen, dass jede
Landschaft eine eigene Individualität hat. Größe, Anzahl und Seltenheit der Biome und Mikrobiome höchst vielfältig –
orientiert an realer Geographie.

## Was heute monoton wirkt

- Biome und Mikrobiome entstehen aus Rauschen mit festen Schwellen → überall ähnliche Fleckgrößen, gleich häufig.
- Arten in einem Biom sind über die ganze Fläche gleich gemischt (nur `cluster`/`clump` variiert die Dichte).
- Gestein, Boden, Gewässerdichte und Besonderheiten (Findlinge, Quellen, Fälle) folgen überall denselben Regeln und
  Häufigkeiten; nichts ist an einem Ort besonders häufig oder fehlt ganz.

## Vorbild: reale Landschaften sind hierarchisch

| Ebene | Größe | bestimmt | Beispiel |
|---|---|---|---|
| Großlandschaft | 50–500 km | Klima, Relief, Geologie der Planetenkarte | Mittelgebirgsschwelle, Tiefebene, Alpen |
| Landschaftsraum | 3–40 km (stark streuend) | Gesteinsprovinz, Formenschatz, Gewässerstil, Nutzung | Schwäbische Alb (Karst), Lüneburger Heide (Sand, Heide), Mecklenburger Seenplatte |
| Landschaftseinheit | 0,2–3 km | Lage im Gelände (Catena) | Kuppe, Oberhang, Unterhang, Hangfuß, Talaue, Senke |
| Bestand | 20–300 m | eine dominante Art mit Begleitern | Buchenhallenwald, Kiefernforst, Erlenbruch, Trockenrasen |
| Einzelheit | m | Strukturen, Kleinrelief | Findling, Quelle, Ameisenhaufen |

## Verhalten

1. **Landschaftsräume**: Die Welt zerfällt in unregelmäßige Räume (verzerrte Zellen, Größen log-normal: viele mittlere,
   wenige sehr große, einige kleine). Jeder Raum würfelt aus Klima und Geologie einen **Charakter**: Gestein, Bodenart,
   Reliefstil, Gewässerstil, bevorzugte Arten und Mikrobiome, typische Besonderheiten. Grenzen sind breite Übergänge.
2. **Geologie** (neu auf der Planetenkarte): Gesteinsprovinzen – Granit/Gneis (Wollsäcke, Blockmeere), Kalk (Karst:
   Dolinen, Trockentäler, Quelltöpfe, Höhlen, Trockenrasen), Sandstein (Tafelberge, Felsenstädte, Hoodoos), Schiefer
   (steile Kerbtäler), Moräne/Glazial in einst vergletscherten Breiten (Findlinge, Toteisseen, Drumlins, Seenplatten),
   Vulkanisch (Basaltkuppen, Maare, Säulen), Löss (Hohlwege, fruchtbare Ebenen), Schwemmland (Auen, Altarme).
3. **Catena**: Aus der Hydrologie (relative Höhe, Hangneigung, Abfluss, Feuchte) die Lage im Gelände; Mikrobiome und
   Arten wählen danach (Moor nur in nassen Senken, Trockenrasen auf Südhängen über Kalk, Auwald in Talauen,
   Blockhalden unter Felswänden, Heide auf armen Sanden).
4. **Mikrobiome mit Seltenheit und Größe**: Stufen *häufig / gelegentlich / selten / sehr selten*; Größe je Vorkommen
   aus einer breiten Verteilung (ein Moor kann 30 m oder 3 km groß sein); Vorkommen als Punkte mit Form statt
   Schwellen im Rauschen; manche Räume haben ein Mikrobiom gehäuft, andere gar nicht.
5. **Bestände**: Wald besteht aus Beständen mit einer dominanten Art (60–90 %) und Begleitern; Nachbarbestände
   unterscheiden sich (Buche hier, Eiche-Hainbuche dort, Fichtenforst mit scharfer Kante, Birken-Vorwald auf Lichtung).
6. **Gewässerstil je Raum**: Seenplatte, Karst (kaum Oberflächenwasser, Quellen), Flussaue mit Altarmen,
   Moorlandschaft, trockene Hochfläche, Wasserfall-Schluchten. Große Seen und Ströme kommen mit dem globalen
   Flussnetz (Spezifikation `planet-klima.md` B).
7. **Seltene Einzelstücke**: Landmarken mit Seltenheitsstufen; manche Räume haben ihr „Wahrzeichen“.

## Naturmonumente und Spuren vergangener Besiedlung (Wunsch des Nutzers)

Auch karge, realistisch öde Landschaften brauchen Blickfänge. Viele davon, **an Biom und Landschaftsraum angepasst**,
mit Seltenheitsstufen; Zivilisation nur als verlassene, zerfallene Überreste (keine Bewohner), mittelalterlich-märchenhaft.
- **Natur**: einzelner Inselberg/Härtling in der Ebene, Geysire und heiße Quellen mit Sinterterrassen (vulkanisch),
  uralte verwinkelte Solitärbäume (Baumriesen, Kopfweiden, Wetterbuchen, Krüppelkiefern auf Felsen), Felsentore,
  Blockmeere, Toteislöcher, Basaltsäulen, Wasserfälle, Höhlenportale, versteinerte Bäume, Salzpfannen.
- **Bauten**: Turmruinen, Mauerreste, alte Wege und Hohlwege, Brückenreste, Wegkreuze, Bildstöcke, Steinkreise und
  Menhire, Hügelgräber, alte Friedhöfe mit Kapellenruine, eine Gruppe verfallener Mühlen mit Gehöft am Bach,
  Hochsitze im Wald, Holzfällerlager (Axtblock, Zelt, alte Feuerstelle, Holzstöße), Köhlerplätze, Minenschächte
  und Stollenmundlöcher mit Abraumhalden, Grenzsteine, Burgställe, Wüstungen, Zisternen in Trockengebieten.
- **Zuordnung**: Mühlen an Bächen im Hügelland, Minen im Gebirge/Karst, Zisternen und Karawanenreste in Wüsten,
  Hirtenunterstände in Steppe/Tundra, Hügelgräber auf Heiden, Wegkreuze an alten Wegen; Häufung je Raumcharakter.

## Meer und Küste (Vorbereitung, später stark ausbauen)

- **Tiefe**: echte Meerestiefen aus der Planetenkarte (Schelf ≈ 100–200 m, Tiefsee 4–6 km, Gräben bis ≈ 11 km wie
  der Marianengraben, Tiefseeplateaus, Seeberge, mittelozeanische Rücken). Chunks bleiben kubisch; uniforme
  Wasser-/Gesteinschunks kosten fast nichts.
- **Meeresbiome (erste wenige)**: Schelf mit Seegraswiesen, Seetangwälder an kühlen felsigen Küsten, Korallenriffe in
  warmen flachen Gewässern, Tiefseeboden (Schlamm, Knollen), Hydrothermalfelder mit rauchenden Schloten an Rücken.
- **Küste**: Strände mit Treibgut und Muscheln, Felsküsten, Watt, Schiffswracks (Strand und Meeresgrund).
- Rendering/Wasser (Lichtabsorption in der Tiefe, Unterwassernebel) mit Rendering abstimmen.

## Relief und Gebirge (Rückmeldung des Nutzers, 19.12.)

Heute kommen die Gipfel um den Start aus dem alten lokalen Gebirgsrauschen (`noise.mountains`: Grate ≈ 300 m auseinander,
bis 165 m hoch, 6 Oktaven, fleckige Maske von wenigen km) auf der glatten Planetenkarte (2-km-Raster) – viele kurze,
steile Zacken mit engen Kerben, die mittlere Größenordnung fehlt. Gewünscht ist Monumentales mit langen Anstiegen,
Vorbild reale Fotos (Schwarzwald, Wetterstein/Eibsee, Zillertal, Dolomiten) und ArdaCraft (Maßstab, nur als Beschreibung):
- **Waldmeere** über viele Kilometer; Gebirge als geschlossene Kette am Horizont, Gipfelgruppen über 10–20 km.
- **Mittelgebirge**: runde, bewaldete Kuppen und Rücken, 100–400 m Relief, Abstände 2–5 km, breite Wiesentäler.
- **Hochgebirge**: Höhe/Ausdehnung aus der Planetenkarte; Hauptgrate 3–8 km auseinander, Flanken über km mit
  Rinnen und Rippen, Trogtäler mit Seen, Kare, Wände; Bergwald an den Hängen, Schnee oben.
- **Schroffe Zacken/Türme** (Dolomiten) nur als seltene Gesteinsprovinz (Kalk/Dolomit), Wände aus Säulen.
- Vorland: weiche Hügel, Übergang zum Gebirge über lange Rampen statt plötzlicher Spitzen.
Umsetzung mit Schritt 2 (Geologie): Reliefstil je Raum/Provinz statt globalem Gebirgsrauschen.

## Gewässer und Wälder (Rückmeldung des Nutzers, 19.12.)

- **Seen in allen Größen**: kleine Weiher bis Riesenseen, Seenplatten. Heute begrenzt die 2-km-Kachel der Hydrologie
  Seen auf ≈ 1–2 km (größere werden an der Kachelgrenze abgeschnitten), Senken werden meist durchbrochen. Lösung:
  großräumige Hydrologie auf grobem Raster (Ströme, große Seen in Becken, Gräben, Vorlandseen) + Gewässerstil je Raum
  (Seenplatte mit Toteis- und Rinnenseen, Trogtalseen im Hochgebirge).
- **Sümpfe und Moore** als Landschaft (Moor-/Bruchland, Auen mit Altarmen, Überschwemmungswiesen), nicht nur
  einzelne verlandete Senken.
- **Wälder**: große, dichte Wälder, manche urwaldig mit hohem, geschlossenem Kronendach – Baumriesen (30–45 m),
  mehrstufige Bestände (Kronendach, Unterwuchs, Totholz), Waldprovinzen über viele Kilometer (Schritt 5, Bestände).

## Umsetzung (Vorschlag, eigene PRs)

1. ~~Landschaftsräume + Charakter (Datenstruktur, Karte `--map-layer region`, Charakter im `inspect`).~~ Erledigt: D-G23.
2. Geologie-Provinzen auf der Planetenkarte → Gestein/Boden/Strata je Raum, Karst- und Glazialmerkmale gesteuert.
3. Catena aus der Hydrologie → Auswahl von Mikrobiomen/Arten (`site` um `position` erweitern).
4. Mikrobiome neu: Seltenheitsstufen, Größenverteilung, Bedingungen (Raum, Catena, Klima) statt Rauschschwellen.
5. Bestände mit Dominanz im Wald (und Gras-/Krautfluren im Offenland).
6. Gewässerstil je Raum (Seen-, Quell-, Moor-Dichte), danach globales Flussnetz.
7. Naturmonumente und Ruinen je Biom/Raum (viele neue komponierte Modelle, Seltenheitsstufen).
8. Meer: Tiefen, Gräben, Meeresbiome (Seegras, Tang, Riff, Tiefsee, Schlote), Küste, Wracks, Treibgut.
9. Weitere Klimabiome (Steppe, Halbwüste, Wüste, Mittelmeer, Savanne, Tropen) mit diesen Bausteinen.

Prüfen: große Karten (10–30 km) auf Abwechslung, Statistik je Raum (Anteile, Fleckgrößen), Bildserien.
