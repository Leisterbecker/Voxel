# Verlauf: caves

Bereich Höhlen und Untergrund (Sitzung „Voxel: caves“, Branch `caves`): Höhlenformen und -systeme, Untergrundbiome,
Höhleneingänge, Dekorationen, später Erzadern, Untergrundseen und unterirdische Flüsse. Code in
`engine/world/Caves.cpp` und `engine/world/CaveEntrances.cpp`, Daten in `assets/caves.json` (D-H1).

Übergaben (`handoff-<datum>.md`) und gesicherte Chatverläufe der Sitzungen dieses Bereichs, älteste zuerst.

## Werkzeuge (`tools/`)
Bauen wie die worldgen-Werkzeuge gegen `build/libengine.a`:
`TOOLS=/tmp/tools docs/history/worldgen/tools/build.sh $PWD/docs/history/caves/tools/<quelle>.cpp /tmp/tools/<ziel>`.
- `chunkhash.cpp`: Hash über Chunks (Ebene 0–3, Start + Höhleneingänge, Oberfläche bis 120 m Tiefe) und Punktabfragen
  (`sampleCaves`, `undergroundBiomeAt`) – Nachweis für bitgleiche Umbauten. Für Stände vor D-H1 (ohne `caves.json`) mit
  `-DOLD_CTOR` übersetzen. Vom Repo-Wurzelverzeichnis aus starten.
- `cavebench.cpp`: Rechenzeit für Höhlen-Chunks. `cavestats.cpp`: Luft- und Biomanteile je Tiefe.
- `cavefind.cpp`: je Schicht und Biom ein Standplatz mit offener Blickrichtung (`--pos … --look …`).
- `spotcheck.cpp scenes/caves.json`: sind die Kameraplätze einer Szene noch begehbar?
- `cavepreview.cpp szene.json ordner`: helle CPU-Vorschau (ohne GPU, ≈ 3 s je Bild) für Formen und Materialien.
- `watercaves.cpp x z radius [n] [Art]`: Wassereingänge auflisten und auf Lecks prüfen; mit Art (z. B. `Bachschwinde`)
  Kameraplätze ausgeben.
- `roomfind.cpp ziel.json [x z] [halbe Seite m] [Tiefe m] [Biom]`: Kameraplatz je Kammer-Charakter (D-H5) als Szene, mit
  Blick auf das Herzstück (≈ 80 s für 700 × 700 m).
- `seamcheck.cpp [x z]`: sind Formen an Chunkgrenzen abgeschnitten, entsteht jeder Chunk zweimal gleich? (≈ 15 s)
- `placefind.cpp ziel.json [x z] [halbe Seite m] [Tiefe m] [je Art]`: Spuren und kleine Orte zählen, Kameraplätze davor (D-H13).
- `lakecheck.cpp ziel.json [x z] [halbe Seite m] [Seen]`: Wasseranteil, größte Untergrundseen, Flüsse, Fälle, undichte Stellen, Kameraplätze (D-H14).
- `wondercheck.cpp x z Umkreis_m [ablaufen] [szene.json]`: Wunder (D-H17) auflisten, über die Brücken gehen, Anschluss beider Enden, undichte Stellen, Kameraplätze.
- `rootcheck.cpp x z Umkreis_m [ablaufen] [szene.json]`: Wurzelherzen (D-H18) auflisten, Weg von der Herzkammer in beide Gänge, Kameraplätze.
- `lakewonder.cpp x z Umkreis_m [ablaufen] [szene.json]`: Spiegelseen (D-H19) auflisten, Dichtheit, Weg von der Insel in beide Gänge, Kameraplätze (ein See ≈ 1,5 Minuten; Umkreis klein halten).
- `handview.cpp Ausgabeordner [seed] [stil] [ebene]`: die Titanenhand (D-H20) allein, ohne Welt, sechs Ansichten in ≈ 10 s – für Arbeit an Form und Material.
- `handcheck.cpp x z Umkreis_m [ablaufen] [szene.json]`: Titanenhände auflisten, Teich dicht, Weg vom Garten in beide Gänge, Kameraplätze (eine Hand ≈ 1,5 Minuten; Umkreis klein
  halten, sonst rechnet er lange an der Hydrologie).
- `minecheck.cpp ziel.json [x z] [Umkreis m] [ablaufen] [Kameraplätze] [nur diese]`: Bergwerke auflisten, mit dem Körper des Spielers ablaufen (nennt die Sperre
  mit Grundriss), undichte Stellen, Kameraplätze (D-H15, ≈ 1 min). Stollen gibt es nur in passendem Gestein, z. B. `23700 -26900 1900`.
- `chasmview.cpp ordner ebene name dx,dy,dz yaw,pitch ...`: CPU-Ansicht des Schlunds, Kameraplätze auf dem Pfad mit `PATH_AT=60,320` (D-H11).
- `chasmpath.cpp [ort] [von] [bis]`: ist der Wendelpfad lückenlos begehbar? (D-H11)
- `lavacheck.cpp ziel.json [x z] [halbe Seite m]`: Lavaanteil im Gürtel, undichte Stellen, Fälle und Ströme mit Kameraplätzen (D-H10).
- `beltcheck.cpp climates | belt [x z km] | crust [x z m]`: Untergrundbiome je Klima, Lage des Lavagürtels, Dicke der Kruste neben den Fenstern (D-H8, D-H9).
- `skymap.cpp ordner [x z] [halbe Seite m] [Hallen] [Ebene]`: leuchtende Decken (D-H7) von unten, Leuchtanteil je Halle.
- `formfind.cpp ziel.json [x z] [halbe Seite m] [Tiefe m] [Name]`: Raumformen (D-H6) zählen und je Art Kameraplätze finden.
- `formsection.cpp ordner [x z] [halbe Seite m] [Name] [je Art]`: Längsschnitt und Grundriss je Raumform als Bild (≈ 20 s).
- `cavebench.cpp [forms|growth]` misst ohne Raumformen bzw. Bewuchs; `cavepreview.cpp … "" 1 1` = weite Sicht, ohne Bewuchs.
- `cavenet.cpp [x z] [Größe m] [oben unten m] [forms|net]`: Wie gut sind die Höhlen vernetzt? Anteile der zusammenhängenden
  Teile (beliebig und zu Fuß) und ob jeder Gang begehbar ist; mit `forms` oder `net` zum Vergleich ohne diese.
