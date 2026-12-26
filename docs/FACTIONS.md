# Fraktionen, Völker und Weltgeschehen (Bereich factions)

Lebendes Konzept der Sitzung „Voxel: factions“, Stand der Abstimmung mit dem Nutzer. Ausgangspunkt:
`docs/ideas/fraktionen.md`. Feste Entscheidungen kommen später nach `docs/decisions/fraktionen.md` (`D-F`).
Alle Namen sind Platzhalter.

## Abgestimmt

### Vorgeschichte

* **Epochenbogen über Jahrtausende**, kein freier Lauf: fester Rahmen je Epoche, die Simulation füllt aus, wer wo was
  erlebt hat. Jeder Seed erzählt eine andere Geschichte, endet aber in einer spärlich besiedelten Gegenwart (D-G35).
* **Epochen** (Arbeitsstand):
  1. **Urzeit – die Schreinbauer**: eine uralte Hochkultur, von der Portalschreine, Relikte und Stätten stammen.
     Verschwunden, nur Ruinen und Lore.
  2. **Landnahme**: Völker breiten sich aus, erste Grenzen und Handelswege.
  3. **Blütezeit und Aufstieg der Turmmagier**: eine aufstrebende Kultur, die die Relikte der Schreinbauer ausbeutet,
     Magie, Alchemie und dunkle Magie treibt, in Turmstädten, Akademien und unterirdischen Versuchsanlagen lebt.
     Gegenüber eine bodenständige, gläubige, feudale Kultur (Burgen, Dörfer, kleine Städte, Schwert/Schild/Bogen,
     Handel mit den Zwergen).
  4. **Der große Krieg und der Niedergang**: Bündnis gegen die Turmmagier (und ihre Verbündeten). Eine unfassbar
     zerstörerische Magie in der Entscheidungsschlacht vernichtet beide Seiten fast ganz. Der Niedergang trifft nicht
     alle gleich, mischt aber die Karten neu.
  5. **Gegenwart**: ländliche Reste, heruntergekommene Siedlungen, eine intakte Burg, eine kleine wieder aufgebaute Stadt;
     die Turmstädte stehen noch in einer magiegetränkten Region, heimgesucht von Ergebnissen der Experimente, mit
     Abenteurern, wahnsinnigen Magiern und einem kleinen Zirkel. Elementare Regionen (Feuer, Eis, Blitz …) brennen noch.
* **Magie hat einen Preis**: Der Wirker zieht Kraft aus der Umgebung, die verdorrt, verfällt, krank wird (körperlich
  und geistig). Übermaß verdirbt auch den Geist des Wirkers; später dienen Lebewesen als Quelle (sterben, erkranken,
  mutieren, werden zu Elementarwesen). Überlebende tragen die Verderbnis weiter.
* **Magie heute**: verpönt, nicht verboten, maßvoll. Die in der Schlacht freigesetzte Energie hat sich an bestimmten
  Orten verdichtet (z. B. in einem Mineral) → ein knapper Rohstoff, mit dem Magie die Umwelt kaum schädigt.

### Völker und Fraktionen

Qualitativer Katalog in eigenem Abschnitt unten. **Keine Zuordnung zu Gebieten**, solange der Weltaufbau umgebaut wird.

### Simulation

* Ganze Welt, aber gestuft: räumlich Gebiete (~80) → Landschaftsräume (D-G23) → Siedlungsplätze; zeitlich grob für alte
  Epochen, fein zur Gegenwart hin. Details werden deterministisch **nachsimuliert** (Startkontinent beim Erstellen der
  Welt, sonst beim Annähern). Regel: Nachsimulieren fügt nur Einzelheiten hinzu und widerspricht nie der groben Rechnung.

## Katalog der Völker und Fraktionen (qualitativ)

Fest vom Nutzer: welche Völker es gibt. Beschreibung und Lebensraum sind **Entwurf** (mit „Vorschlag“ markiert, was nicht
vom Nutzer stammt) und werden gemeinsam ausgearbeitet. Lebensraum = Klima und Lage (Oberfläche, Untergrund, Meer),
keine konkreten Orte.

### Vergangene Kulturen (nur Ruinen und Lore)

| Kultur | Beschreibung | Lebensraum |
|---|---|---|
| Schreinbauer | Uralte Hochkultur; Portalschreine, Relikte, Stätten. Verschwunden. | überall, auch in Höhlen und unter Wasser (Schreine) |
| Turmmagier | Ausbeuter der Schreinbauer-Relikte; Magie, Alchemie, dunkle Magie, wollen das Göttliche an sich reißen; Turmstädte, Akademien, unterirdische Versuchsanlagen. Im großen Krieg fast ausgelöscht. | Turmstädte in heute magiegetränkter Region |

### Menschen

| Volk / Fraktion | Beschreibung | Lebensraum |
|---|---|---|
| Die Verderbten | Reste und Erben der Turmmagier: kleiner Zirkel, wahnsinnige Magier, Mutierte. Magie hoch, Mentalität Chaos und Verderbtheit. | magiegetränkte Region um die alten Turmstädte |
| Gemäßigtes Volk | Erben der bodenständigen Seite: gläubig, praktisch, leicht mechanisiert, feudal; Burgen, Dörfer, kleine Städte; Ackerbau, Handel mit Zwergen. Magie verpönt. Mühlbach gehört dazu. | gemäßigte Zone, Oberfläche |
| Eisvolk | Vorschlag: wenige, zäh; Jagd, Fischfang, Tran; Wissen über alte Wege nach Norden. | Eis und Tundra, Küsten |
| Wüstenvolk | Vorschlag: Oasen, Karawanen, Salz; Händler zwischen den Zonen. | Wüste und Steppe |
| Seevolk / Piraten | Seefahrend, dem Meer zugewandt; Handel und Raub, Inseln und Häfen. | Küsten, Inseln, Meer |
| Volk unter Tage | Vorschlag: Nachfahren derer, die beim Niedergang in den Untergrund flohen; Pilzanbau, Nachbarn von Zwergen und Pilzwesen. | Höhlen, Untergrund |
| Volk am Schlund | Lebt an einem der Schlünde. Vorschlag: Terrassen am Rand und am Wendelpfad, Abstieg als Kult oder Gewerbe. | Rand und obere Zonen eines Schlunds |

### Zwerge

| Fraktion | Beschreibung | Lebensraum |
|---|---|---|
| Zwerge A (lebend) | Vorschlag: Bergbau und Handel, traditioneller Partner des gemäßigten Volks. | Gebirge, Untergrund |
| Zwerge B (lebend) | Vorschlag: abgeschottet, tiefer, eigensinniger. | tiefer Untergrund |
| Zwerge C, D (ausgelöscht) | Ursache offen. Hinterlassen Hallen, Stollen, Ruinen. | Gebirge, Untergrund |

### Pilzwesen

| Form | Beschreibung | Lebensraum |
|---|---|---|
| Kleine Pilzwesen | Viele. Vorschlag: gesellig, träge, Träger von Sporen (magische Epidemien möglich). | feuchte Höhlen, Pilzhallen |
| Große Pilzwesen | Nur noch ganz wenige. Vorschlag: uralt, ortsfest oder sehr langsam, Gedächtnis der Tiefe. | große Pilzhallen, Pilzterrassen der Schlünde |

### Weitere Völker (Entwurf Aussehen, 2026-12-26)

| Volk | Aussehen | Anmerkung |
|---|---|---|
| Orks | ≈ 2,3 m, stark gebückt (Oberkörper nach vorn, Hände vor dem Körper), deutlich größer und bulliger als Menschen (Schultern ≈ 0,9 m, Arme wie Keulen), Kopf tief zwischen den Schultern; ascholiv, große Hauer, wilde Mähne mit Zöpfen und Strähnen, rote Kriegsbemalung, Narben; Flickrüstung aus Schrott der alten Schlachtfelder, riesiger Schulterpanzer mit Dornen, zerrissenes Fell, Trophäen aus Zähnen und Knochen | Wunsch des Nutzers: groß, bullig, wild; Plünderer der Schlachtfelder |
| Orks, klein und verformt | ≈ 1,55 m, stark gebückt, schief: Buckel auf einer Schulter, ein keulenartiger Arm, Wucherungen, ein großer Hauer und ein abgebrochener, ein vorquellendes und ein zugekniffenes Auge, schüttere Strähnen; Lumpen, Strick, umwickelte Füße | Variante der Orks (Wunsch des Nutzers) |
| Trolle | 4–5 m, märchenhaft (nordische Sagen): steingraue Haut mit Flechten, riesige Nase, kleine Augen, Moos, Farne und ein Bäumchen auf dem Rücken, lange Arme, kurze Beine, Schwanz mit Quaste, Sackleinen | im Spiel eher gröbere Voxel (z. B. 5 cm) |
| Goblins | Eigenes Volk, mit den Orks **nur teilweise verbündet** (manche Sippen ziehen mit Ork-Banden, andere bleiben für sich oder sind verfeindet; Bild `orks_goblins_lager.png`); ≈ 1,1 m, sehnig, dünne Glieder, lange spitze Nase und Kinn, nach oben gerichtete Ohren, gelbe Augen; zerlumpter Kapuzenumhang | klar vom Kobold getrennt (Hausgeist, rund, rote Mütze) |
| Rattenvolk (Arbeitsname) | ≈ 1,5 m, gebeugt; Rattenkopf mit langer Schnauze, runden Ohren, Schnurrhaaren, nacktem Schwanz; Lumpenmantel, Binden, Fläschchen mit fahlem Leuchten | eigene Gestaltung (nicht die geschützten „Skaven“); Vorschlag: aus Schlachtfeld-Ratten durch Magie entstanden, Träger der Seuchen |

Beziehungen gelten je **Fraktion**, nicht je Volk: Ein Volk kann Fraktionen mit ganz verschiedenen Bündnissen haben
(Beispiel Goblin-Sippen und Ork-Banden).

### Noch offen

Weitere Völker; Unterschiede der beiden lebenden Zwergenfraktionen; Ursache der ausgelöschten; Namen.

## Aussehen der Figuren (abgestimmt 2026-12-26)

Konzeptfiguren: `tools/factions/figures.cpp` (CPU, ≈ 8 s, nur glm) → `docs/img/factions/figuren.png`, `gesichter.png`,
`groessen.png`, `varianten.png`. Raster wie der Spielerkörper (2,5-cm-Voxel, D-P1). Gefällt dem Nutzer; Regeln:

* **Proportionen** tragen den Unterschied der Völker (Größe, Kopf-zu-Körper, Gliederstärke, Bauch); Menschen im Standard
  kräftig, nicht schlank. Zwerge bullig (Beine ≈ 35 % der Höhe, sehr breite Schultern, Bauch), sehr viel Bart.
* **Individuelle Körpermaße** je Person in Grenzen: Größe ±5,5 %, Schultern ±9 %, Hüfte ±8 %, Tiefe ±10 %, Glieder ±12 %,
  Bauch ±0,45, Kopfanteil ±0,25 (aus dem Seed, wie die Tiervarianten D-C2).
* **Gesichter** stilisiert (≈ 8 × 10 Voxel): Auge 1 Voxel, Braue, Nase, Mund; Charakter über Nase, Kiefer, Brauen, Bart
  und Bemalung (Tätowierung, Kohl, Adern). **Köpfe feiner** (Wunsch des Nutzers): Kopfteil mit 1,25-cm-Voxeln, Körper 2,5 cm
  (`figuren_fein.png`, `koepfe_vergleich.png`): Augenweiß und Iris, Lider, geformte Brauen, Nasenlöcher, zwei Lippen;
  feine Ohren (Ratte, Goblin) und Muster (Turban) lösen erst so auf. Braucht im Spiel eine Voxelgröße je Teil
  (creatures D-C2, player D-P1) – Anfrage an beide.
* **Haare** als Volumen, Kopfbedeckungen ersetzen sie. **Kleidung** in Schichten (Körper → Unter- → Obergewand →
  Rüstung → Zubehör), je 1–2 Voxel dicker; Muster nur als Farbe. Röcke, Mäntel, Roben brauchen im Spiel eigene starre
  Teile (offen, creatures/player).
* **Leitfarben** je Volk (Landvolk Leinen/Grün, Eisvolk Fellweiß, Wüste Indigo/Sand, Seevolk Rot-Weiß-Blau, unter Tage
  Pilzbraun, Schlund Moos/Kristallblau, Verderbte Violett/Gold).

## Gebiete der Oberfläche

Werkzeug `tools/factions/regions.cpp` (nur Planetenkarte, ≈ 9 s; Schlünde aus `tools/factions/chasms.cpp`), Bauen mit
`docs/history/worldgen/tools/build.sh`. Ergebnis: `docs/img/factions/oberflaeche.png` (Klima, Relief, Seen,
Salzpfannen, Flüsse), `gebiete.png` (79 Gebiete: 63 Land, 16 Meer), Tabelle `gebiete.md`. Seen und Flüsse sind auf
2-km-Zellen geschätzt (große Becken und Ströme), nicht die Hydrologie des Spiels.

**Vorläufig**: Der Weltaufbau wird gerade umstrukturiert; Karte und Gebiete dienen nur der Orientierung, Völker werden
ihnen noch nicht zugeordnet. Start (Mühlbach) in Gebiet 6. Schlünde: „Der Schlund“ in Gebiet 57 (46° S, gemäßigt), „Der Ohnegrund“ in Gebiet 35
(1° S, Hochland).

## Offen

* Zuordnung der Völker zu Orten – erst nach dem Umbau des Weltaufbaus.
* Woher die Schlünde kommen (Vorschlag: Wunden der Entscheidungsschlacht).
* Wodurch die zwei Zwergenfraktionen ausgelöscht wurden.
* Lage der Turmstädte und des Schlachtfelds; erste elementare Region.
* Namen, Magiesystem im Spiel, Technikstufen.
