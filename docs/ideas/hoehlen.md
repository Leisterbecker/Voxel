# Höhlen und Untergrund – Zielbild

Vorgabe des Nutzers (2026-12-19), ausgearbeitet von „Voxel: main“, umzusetzen von **„Voxel: caves“**.
Stil: Mittelalter/Fantasy. Leitgedanke: **enorme Vielfalt** – der Untergrund ist eine eigene Welt, kein Spiegel
der Oberfläche. Die Bereichs-Sitzung plant Reihenfolge und Technik selbst und stimmt Größeres mit dem Nutzer ab;
dieses Dokument ist die Richtung, kein fester Bauplan.

## 1. Grundsätze

- **Unabhängig von oben.** Untergrundbiome werden nicht von den Oberflächenbiomen bestimmt. Die Oberfläche wirkt
  nur in der obersten Schicht nach (Feuchte, Wurzeln, Kalk unter Badlands, Kälte unter Schnee) und ab dort immer
  schwächer. Darunter gelten eigene Großregionen.
- **Tiefe verändert alles.** Je tiefer, desto größer, wärmer, fremder und seltener. Schichtgrenzen sind durch Rauschen
  verwellt, nie flach; die Welt ist nach unten unbegrenzt, also gehen tiefe Schichten in Variationen weiter.
- **Vielfalt durch Kombination:** Höhlenform × Makrobiom × Tiefe × Mikrobiom × Fundort. Wenige Bausteine, die sich
  frei kombinieren, ergeben mehr Vielfalt als viele starre Sonderfälle.
- **Seltenheit erzeugt Entdeckung.** Kleines ist häufig (Nischen, Kammern), Großes selten (Riesenkavernen,
  Lavaseen, Zwergenstädte). Manches liegt bewusst versteckt und unverbunden.
- **Erreichbarkeit.** Hauptsysteme sind miteinander verbunden (Gänge, Schächte, Schluchten zwischen den Schichten);
  versteckte Hohlräume sind es absichtlich nicht.
- **Konsistent über die Detailstufen.** Große Formen müssen auch in groben LOD-Ebenen existieren (eine Riesenkaverne
  ist schon von Weitem da), feine Details nur nah. Grobe Ebenen dürfen keine Tunnel zur Oberfläche öffnen, die es
  in Ebene 0 nicht gibt (siehe D17).
- **Deterministisch und billig je Chunk** (Generator bleibt reine Funktion); Großes wird wie Oberflächen-POIs über
  Zellen platziert, nicht pro Voxel gesucht.

## 2. Tiefenschichten (Richtwerte, verwellt)

| Schicht | Tiefe | Charakter |
|---|---|---|
| **Wurzelzone** | 0–15 m | Erdspalten, Dachs- und Wurzelhöhlen, Dolinen, Quellen; herabhängende Baumwurzeln, Lehm, Erde. Hier wirkt die Oberfläche noch nach. |
| **Obere Höhlen** | 15–60 m | Kalkkarst, Tropfsteine, Bäche, Sinterterrassen; Moos und Farne nahe Eingängen; Fledermäuse; Schmugglerhöhlen, erste Stollen. |
| **Tiefe Hallen** | 60–150 m | Große Kavernen, Kristallgrotten, unterirdische Seen, Pilzwälder, Biolumineszenz; Zwergenstollen, Ruinen. |
| **Abgrund** | 150–300 m | Riesige Hohlräume mit eigenem „Himmel“ aus Leuchtkristallen, Schluchten mit Brücken, Basalt, Lavaströme, Obsidian. |
| **Glutkern** | > 300 m | Lavaseen, Basaltsäulen, Magmakammern, Dampf; gefährlich, episch, selten betreten. |

## 3. Makrobiome (Regionen von einigen hundert Metern, 3D-Zellen)

Tropfsteinkarst · Pilzwald (Riesenpilze, Sporenluft) · Kristallgrotten · Eisgrotten · Lavafelder/Basalt ·
Moosige Feuchthöhlen · Wurzelreich (Glühwurzeln) · Salz- und Gipshöhlen (weiße Kristalle) · Versunkene Höhlen
(überflutet) · Knochenhöhlen (Fossilien, Riesengerippe) · Erzreich (glitzernde Adern) · Schwefelhöhlen (gelb, Dampf).

Jedes Makrobiom bevorzugt bestimmte Tiefen, Höhlenformen, Materialien, Flora und Fundorte (alles in
`assets/caves.json`).

## 4. Mikrobiome (einzelne Kammer, 5–30 m)

Glühwürmchendecke · Pilzlichtung · Kristallnest/Geode · Sinterbecken · Fledermauskolonie (Guano) · Spinnennest
(Netze) · Tropfwasserteich · Moorloch · Wurzelkammer · Gas- bzw. Dampfkammer. Sie geben einer Höhle innerhalb
eines Makrobioms ihre eigene kleine Geschichte.

## 5. Höhlenformen (Baukasten)

- **Gänge und Röhren:** gewundene Tunnel, glatte runde Lavaröhren, enge Kriechgänge.
- **Geflechte:** Labyrinthe vieler verbundener Gänge (Karst), auf mehreren Ebenen.
- **Kammern und Hallen:** kathedralenartig, hohe Decken, natürliche Säulen.
- **Riesige Kavernen:** Großräume von hunderten Metern, selten, schon aus grober LOD sichtbar.
- **Abfallende Terrassen:** gestufte Böden, Sinterstufen, Galerien an Wänden.
- **Schluchten und Klüfte:** tiefe, schmale Spalten, die Schichten verbinden.
- **Schächte und Dolinen:** senkrechte Verbindungen, teils von oben einsehbar.
- **Überhänge, Felsbrücken, Säulen, Felsnadeln.**
- **Versteckte Hohlräume und Geoden:** klein, unverbunden, Belohnung fürs Graben.

Technik-Idee: Grundform aus Rauschen plus **platzierte Höhlensysteme als Graph** (Knoten = Kammern/Hallen,
Kanten = Gänge/Schächte), damit Verbindungen sinnvoll sind und große Räume gezielt gesetzt werden.

## 6. Wasser und Lava

- Unterirdische **Flüsse, Bäche, Teiche, Seen**, Sinterbecken, **Wasserfälle**. Anbindung an die Hydrologie der
  Oberfläche (worldgen): Versickerung oben speist Flüsse unten, Ponore und Quellen verbinden beides.
- **Eingänge über Wasser** (Wunsch des Nutzers, 2026-12-19): Bäche und Flüsse, die in eine Höhle hineinfließen
  (Bachschwinde/Ponor, der Bach läuft unten als Höhlenfluss weiter), und Eingänge an oder unter Seen (Seehöhle,
  überfluteter Gang vom Seeufer, Abfluss eines Sees in den Untergrund).
- **Lavaseen, Lavafälle, Lavaröhren**; **Basaltsäulen** (sechseckig) in erstarrten Lavaseen; **Obsidian** dort, wo
  Wasser auf Lava trifft; Dampf.

## 7. Leben und Licht

- **Biolumineszenz:** Pilze, Moos, Glühwürmer, Leuchtkristalle, Glühwurzeln – zugleich Lichtquelle (siehe Rendering).
- **Vegetation:** Pilzwälder mit Riesenpilzen mehrerer Arten, Wurzelwälder, Höhlenmoos, Flechten, Farne an Eingängen.
- **Fauna** (Bereich creatures): Fledermäuse, Höhlenkrebse, blinde Fische, Spinnen, später Monster.

## 8. Menschen- und Zwergenwerk, Fundorte (Mittelalter/Fantasy)

- **Stollen und Minen:** Holzverbau, Lorenschienen, Leitern, Schächte mit Seilwinde, verlassene Werkzeuge.
- **Verlassene Lager:** Feuerstelle, Bettrollen, Kisten; **Schmugglerhöhlen**, **Einsiedlerklausen**.
- **Schatzräume** (versiegelt, später mit Fallen), **Grabkammern und Katakomben**, **Schreine und Kultstätten**.
- **Zwergenstraßen, Brücken über Schluchten, Zwergentore.**
- **Später:** einzelne Behausungen, Siedlungen, Stätten und **epische Zwergenstädte** (in Fels gehauene Hallen,
  Säulen, Schmieden an der Lava) – zusammen mit creatures (Bewohner) und der Makrosimulation (D10).

## 9. Abhängigkeiten zu anderen Bereichen

| Bereich | Wofür |
|---|---|
| rendering | Licht von emissiven Voxeln (Biolumineszenz, Lava), Wasser- und Lavafälle, Dampf/Nebel in Höhlen, Belichtung unter Tage |
| sound | Hall ist vorhanden; dazu Wasserfälle, Lava, Tropfen, Fledermäuse, Wind in Schächten |
| creatures | Höhlenfauna, später Bewohner von Siedlungen |
| worldgen | Hydrologie (Versickerung, Quellen), Höhleneingänge an der Oberfläche, Materialien |
| tools | Kartenebene „Querschnitt in Tiefe x“, Inspektor zeigt Makro-/Mikrobiom |

## 10. Mögliche Etappen

1. Höhlencode auslagern (erledigt, D-H1).
2. Tiefenschichten und unabhängige Makrobiome (3D-Regionen), neue Materialien (erledigt, D-H2: 5 Schichten, 10 Biome).
3. Formenbaukasten: Hallen, Geflechte, Terrassen, Schluchten, Schächte, Geoden, versteckte Kammern.
4. Wasser und Lava: Seen, Flüsse, Fälle, Basaltsäulen, Obsidian.
5. Vegetation und Biolumineszenz, Pilzwälder.
6. Fundorte: Minen, Lager, Schatzräume, Katakomben, Schreine.
7. Später: Behausungen, Siedlungen, Zwergenstädte.

## 11. Klima, Lavagürtel, Unterreiche (Wunsch des Nutzers, 2026-12-22)

Ändert Grundsatz 1 („unabhängig von oben“) für die oberen ≈ 150 m:
- **Klima streng** (entschieden): Oben bestimmt das Klima der Planetenkarte die Untergrundbiome. Eis nur in kaltem Klima;
  Wüste: Sandhöhlen, Gipshöhlen, Insektenbau; Tropen: überwucherte Einsturzbecken; gemäßigt: Wurzeln, Moos, Tropfstein.
- **Lavagürtel** (entschieden: echte Barriere): Tiefe wogt etwa zwischen 200 und 600 m, höher an Plattengrenzen und
  Vulkanen; darunter eine dichte Kruste. Durchgänge nur in seltenen „kalten Fenstern“ und im Schlund. Nach unten gefährlicher.
- **Unterreiche** unter dem Gürtel (Auswahl offen): Lichtloses Meer, Titanengrab, Pilzurwald, Kaltes Feuer, Geodenwelt,
  Schattenreich, Versunkene Stadt, Die Leere.

## 12. Der Schlund: gigantisches Loch an der Oberfläche (Wunsch des Nutzers, 2026-12-22)

**Entschieden: genau zwei auf dem ganzen Planeten, zufällig platziert.** Biom der Oberfläche, Größenordnung und Vielfalt wie das Loch in „Made in Abyss“ (eigene Gestaltung und Namen, nichts
nachbauen): etwa 1 km Durchmesser, mindestens bis unter den Lavagürtel, später deutlich tiefer. Es ist zugleich ein Durchgang durch
die Barriere. In den Wänden öffnen sich sichtbar Hallen und Höhlensysteme; Nebelschwaden ziehen im Loch. Mehrere Zonen
übereinander mit eigener Flora, eigenen Formen und Fundorten, dazu hereinragende Wurzeln und Riesenpilze.
Betrifft auch worldgen (Rand, Wasserfälle, Hydrologie), rendering/weather (Nebel, Licht in der Tiefe) und die groben LOD-Ebenen
(Sicht mit Standardeinstellungen: 1,6 km waagrecht, 0,8 km nach unten; Höhlen gibt es bisher nur bis Ebene 2).
