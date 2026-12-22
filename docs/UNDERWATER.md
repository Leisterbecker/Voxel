# Unterwasser

Bereich der Sitzung „Voxel: underwater“ (Branch `underwater`). Stand: Vorschlag zur Abgrenzung, noch nicht vereinbart.

## Abgrenzung (Vorschlag)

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

**Grenze zu caves:** Hohlräume im Gestein gehören caves – auch geflutete Höhlen, Seegrotten, Unterwasserhöhlen mit
Luftkammer (D-H3) und deren Dekoration. underwater formt nur den offenen Grund. Gemeinsam abzustimmen: Öffnungen im
Meeresgrund (Blaue Löcher, Höhlen in Unterwasserklippen) – caves liefert den Hohlraum, underwater die Lage/Einbettung
in Riff oder Klippe; und ob die Höhlenschicht unter dem Meer bis an den Grund reichen darf (`minDepth`).
