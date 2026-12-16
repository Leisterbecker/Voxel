# Architekturentscheidungen

Kurz begründet, damit spätere Änderungen bewusst passieren. Neue Einträge unten anhängen.

## D1 – C++20, Vulkan 1.3, CMake + FetchContent
Maximale Performance und Kontrolle. Vulkan 1.3 mit dynamic rendering und synchronization2 hält den Code
schlank (keine Renderpässe/Framebuffer). Abhängigkeiten werden versioniert per Git geladen, kein Paketmanager nötig.

## D2 – Bibliotheken
volk (Loader), VMA (Speicher), SDL3 (Fenster/Eingabe), GLM (Mathe), FastNoise2 (SIMD-Noise),
nlohmann/json (Assets), EnTT (ECS), Dear ImGui (Debug-UI), ogt_vox (MagicaVoxel). Physik ist eigen,
weil sie direkt auf der Voxelstruktur arbeiten muss; Jolt kann später für Starrkörper dazukommen.

## D3 – Raymarching statt Meshing
Bei 10-cm-Voxeln wären Meshes riesig und ständig neu zu bauen. Ein hierarchischer Compute-Raymarcher
über die spärliche Brick-Struktur skaliert mit Bildpixeln statt mit Voxelzahl, Edits sind nur Buffer-Uploads,
und Schatten/AO/Spiegelungen sind weitere Strahlen auf derselben Struktur.

## D4 – Kubische Chunks 32³ mit 8³-Bricks
32³ (3,2 m) ist groß genug, dass Bewegung selten neue Chunks erfordert, und klein genug für schnelle
Generierung (~ms). Bricks erlauben, leere und uniforme Bereiche (Luft, Fels) ohne Speicher zu speichern
→ vertikal unbegrenzte Welt. 64-bit-Chunkkoordinaten, Render-Origin-Verschiebung → keine Präzisionsprobleme
weit vom Ursprung.

## D5 – Clipmap-LOD
Jede Ebene verdoppelt die Voxelgröße und deckt den doppelten Bereich ab. Speicher ist pro Ebene konstant,
die Sichtweite wächst exponentiell (6 Ebenen × 32 Chunks ≈ 3 km). ~~Ebenen werden atomar umgeschaltet,
sobald ihr Zielbereich fertig ist.~~ Ersetzt durch D20.

## D6 – Deterministischer Generator, Edits als Delta
Generator = reine Funktion. Gespeichert werden später nur geänderte Chunks → Speicherstände bleiben klein,
egal wie viel erkundet wurde.

## D7 – Hybrid-ECS
EnTT für Entitäten mit heterogenen Komponenten (Spieler, NPCs, Tiere). Voxel, Strukturen und die
Makro-Simulation nutzen eigene datenorientierte Strukturen (Gitter, Arrays), weil dort Zugriffsmuster
räumlich und nicht entitätsbasiert sind.

## D8 – Datengetrieben über JSON
Materialien, Biome, Generierung, Strukturen und Einstellungen liegen in `assets/*.json` (Kommentare erlaubt).
Neue Inhalte brauchen keinen Rebuild.

## D9 – Strukturen vorgebacken
Bäume, Häuser usw. entstehen beim Start als N Varianten (prozedural oder `.vox`) inkl. Mip-Kette je LOD-Ebene.
Platzierung ist ein deterministischer Stempel (Zellraster + Hash) mit 90°-Rotation – keine Generierungsroutine
pro Baum. Modellierung neuer Presets bevorzugt in MagicaVoxel (Voxel-nativ), nicht Blender.

## D10 – LOD-Simulation (Konzept, noch nicht umgesetzt)
Simulation in Detailstufen analog zur Grafik: fern nur Regionszustände und Ereignisse (billig, große Zeitschritte),
mittel Gruppen/Agenten, nah volle Entitäten. Beim Annähern werden Ereignisse deterministisch „nachgezogen“
(z. B. Generator + Ereignis-Delta → Voxeländerungen). Jeder Zustand ist aus (Seed, Zeit, Ereignisliste)
reproduzierbar.

## D11 – Robuster Zellübertritt im Raymarcher
Statt die Strahlposition per Epsilon über die Zellgrenze zu schieben, wird die Zellkoordinate der
überschrittenen Achse explizit gesetzt. Epsilons verschwinden bei streifenden Strahlen in der Float-Genauigkeit
und führten zu Endlosschleifen (sichtbar als Linien).

## D12 – Voxelgröße bleibt 10 cm
Referenz *Lay of the Land* nutzt laut Entwickler ebenfalls 10-cm-Voxel. Der Unterschied im Look liegt an Licht
(weiche Schatten, Bounce, Augenanpassung, Dunst) und an den Modellen (Kronen aus vielen Blattbüscheln, größere
Bäume, lockeres Gras), nicht am Raster. Kleinere Voxel würden Speicher und Sichtweite kosten, ohne das zu lösen.

## D13 – Stochastisches Licht mit temporaler Akkumulation (nur Licht, nicht Farbe)
Pro Pixel und Frame ein Sonnenstrahl mit Jitter im Sonnenkegel und ein kosinusgewichteter indirekter Strahl
(Himmel oder ein Abprall mit Sonne + Emission), R2-Folge je Pixel. Akkumuliert wird nur das Licht (demoduliert),
Albedo und Direktanteil bleiben pro Frame scharf. Reprojektion über die Trefferposition; History wird nur
übernommen, wenn Flächencode (Normale + LOD-Ebene) und Ebene übereinstimmen – keine Farb-Clamps, die das Rauschen
wieder einführen würden, und kein Ghosting an Kanten. Junge History wird im Composite kantenbewusst geglättet.
Ersetzt die zwei festen Himmelssicht-Strahlen pro Voxel (die als Salz-und-Pfeffer-Muster sichtbar waren).
Emissive Voxel beleuchten ihre Umgebung damit bereits über den Abprall (grob, rauscht bei kleinen Quellen).

## D14 – Augenanpassung
Geometrisches Mittel der Szenenhelligkeit (64×64 Stichproben) → Belichtung `(ref/lum)^strength`, begrenzt und
zeitlich geglättet. Teilanpassung (strength < 1): Wald wird lesbar, bleibt aber dunkler als die Wiese; Höhlen
bleiben dunkel (max. Belichtung).

## D15 – Fehlende Chunks: Rückfall auf gröbere Ebene statt Luft
Reicht der GPU-Speicher nicht, bekommt ein Chunk den Slot `SLOT_MISSING`; der Raymarcher setzt den Strahl dort in
der nächstgröberen Ebene fort (deren Box enthält die feinere). Fehlgeschlagene Uploads werden jedes Frame erneut
versucht (fein vor grob, direkt nach Commits, die Speicher freigeben). Früher war ein solcher Chunk Luft → Löcher
mit Blick auf Dahinterliegendes. Zusätzlich: Grid-Uploads tragen ihre Box, die Uniforms nutzen die Box, deren Grid
in diesem Frame auf der GPU liegt; überlappende Kopierziele werden in getrennte, per Barriere geordnete Gruppen
aufgeteilt (überlappende Regionen in einem `vkCmdCopyBuffer` sind undefiniert).

## D16 – Baumkronen aus Blattbüscheln, Gras in Büscheln
Kronen sind viele runde Büschel (0,5–1,2 m) mit Mindestabstand, verteilt in einer Hüllellipse (zur Oberfläche hin
gewichtet), jedes über einen Zweig mit dem Astskelett (Stamm → Gabel → 3–5 Hauptäste mit Seitenast) verbunden; jedes
Büschel wählt Haupt- oder Alternativfarbe. Das ergibt mit dem indirekten Licht hell/dunkel modellierte Büschel und
Lücken für Sonnenflecken. Bäume sind 13–27 m hoch, große Bäume liegen in 7-m-Zellen. Der Suchradius einer
Vegetationsebene wird beim Laden auf die größte Struktur angehoben (sonst Abschneiden an Chunkgrenzen).
Gras: Büschel auf einem verrauschten 0,5-m-Raster (Dichte = Anteil belegter Zellen), Mitte höher, Rand neigt sich
nach außen, dazwischen nur vereinzelte kurze Halme; Grashöhe in Metern. Strukturmaße der Generatoren bleiben in
Voxeln (bei 10 cm, siehe D12).

## D17 – LOD-Wechsel an Ellipsoiden um die Kamera statt an den Boxkanten
Ein Strahl verlässt Ebene *L* am Ellipsoid mit Radius `(min(grid.xz)/2 − hysteresis − 1)` Chunks (vertikal
entsprechend `grid.y`), der immer innerhalb der Box liegt. Vorher wechselte er an der Boxkante: gerade Nahtlinien,
deren Abstand von der Lage der Kamera in der Box abhing und die beim Nachrücken der Box (2 Chunks) sprangen, plus
senkrechte „Wände“ an der Boxfläche, wo grobes Gelände höher ist. Jetzt wandert die Naht stufenlos mit der Kamera.
Startet ein Strahl nach dem Wechsel in einem festen groben Voxel, bekommt er die dem Strahl zugewandte Fläche als
Normale. Umschaltbar (`renderer.lodRegions`).
**Nur für Primärstrahlen**: Schatten- und indirekte Strahlen wechseln weiter an den Boxflächen und nutzen so die
feinsten Daten. Grobe Ebenen sind nicht konservativ (Höhlenrauschen mit grober Schrittweite öffnet Tunnel zur
Oberfläche, die es in Ebene 0 nicht gibt) – Lichtstrahlen fanden dort den Himmel und erhellten Höhlen.

## D18 – TAA auf der tonegemappten Farbe, LOD-Band per Dithering
Primärstrahlen werden pro Frame subpixelweise verschoben (Halton 2,3, 16 Schritte). `taa.comp` reprojiziert über
die Trefferposition (Himmel über die Richtung), liest die History mit Catmull-Rom und begrenzt sie per
Varianz-Clipping (YCoCg, 3×3, γ = 1,25); neues Bild mit 10 % Gewicht. Der LOD-Ellipsoid bekommt pro Pixel und Frame
einen Radiusversatz im Band (25 % des Radius); TAA mittelt die beiden Ebenen dort zu einer Überblendung.
Die Lichtakkumulation erkennt dieselbe Fläche jetzt ohne LOD-Ebene (gleiche Normale, gleiche Ebene im groben
Maßstab), sonst würde das Licht im Band ständig neu beginnen.

## D19 – Nacht und Höhlen bleiben dunkel
Die Augenanpassung darf nachts und unter Tage nur bis 1,4× aufhellen (Tag: 3,5×), sonst wirkt die Nacht wie ein
grauer Tag. Laterne: Abfall `(r²/(r²+d²))²` – Lichtkegel nahe der Laterne, dunkel dahinter. Fehlt ein Chunk
auf der gröbsten Ebene (kein GPU-Speicher), gilt er für Schatten- und Lichtstrahlen als dunkler Verdecker.

## D20 – Ebenen wechseln sofort, Chunks kommen einzeln nach
Atomares Umschalten (D5) hielt beim Gehen nicht mit: Das Ziel rückte alle 2 Chunks weiter, bevor der ganze neue
Bereich fertig war; die Ebene hinkte hinterher, der sichtbare LOD-Bereich ragte aus den geladenen Daten
(`--stream-test`: Gehen 10 %, Rennen 43 % der Frames, bis 27 m). Jetzt übernimmt eine Ebene ihre neue Box sofort;
noch nicht generierte Chunks sind `SLOT_MISSING` und werden aus der gröberen Ebene gezeichnet, fertige Chunks
einzeln eingesetzt (nächste zuerst). Ergebnis: 0 % Lücken im Sichtbereich von Ebene 0/1, geringere Speicherspitze
(alter und neuer Bereich liegen nicht mehr gleichzeitig im Speicher).

## D21 – Brick-Pool auf mehrere Speicherpuffer verteilt
Ein Storage-Buffer ist je nach GPU begrenzt (lavapipe 128 MB, viele GPUs 2–4 GB). Der Brick-Pool besteht aus bis zu
16 Puffern mit je 2^n Bricks (höchstens 1 GiB); Brick *b* liegt in Puffer `b >> n` an Stelle `b & (2^n−1)`. Der
Shader wählt den Puffer per `switch`, damit kein „non-uniform descriptor indexing“ nötig ist. So läuft auch die
Standardwelt (~1,3 GB) auf lavapipe, und Tests in der Cloud bilden die echten Einstellungen ab.

## D22 – Strukturgeneratoren unabhängig von der Voxelgröße (Entwurfseinheit 0,1 m)
Generatoren zeichnen weiter in festen Entwurfseinheiten von 0,1 m; `ModelBuilder` bekommt den Maßstab
`0,1 m / voxelSize` und rastert Primitive (Box, Blob, Kapsel) pro echtem Voxel, `set/get` füllen bzw. lesen eine
ganze Entwurfszelle. Längen in `structures.json` (Höhe, Radien, Büschelgrößen, `sink`) stehen in Metern,
`.vox`-Modelle haben ein eigenes `voxelSize` (Standard 0,1 m) und werden nächstliegend umgerechnet. Bei 10 cm ist
das Ergebnis identisch zu vorher; mit `voxelSize` 0,05 stimmen Größen von Bäumen und Häusern, Kronen und Stämme
werden feiner, Häuser bleiben im 10-cm-Raster. Damit lässt sich der Maßstab ohne Umbau der Generatoren testen.
Messung (Dorf, Standardgitter): 5 cm braucht 360 MB gebackene Strukturen (10 cm: 67 MB), Backen 7 s statt 1 s, und
mit höchstens 6 Ebenen halbiert sich die Sichtweite. D12 (10 cm) bleibt bestehen – die *Lay of the Land*-Referenzen
zeigen ebenfalls etwa 10-cm-Voxel; der Unterschied liegt an den Modellen (viele kleine, klar getrennte Büschel).

## D23 – Kronen aus Laubballen, Gras aus Einzelhalmen (Referenz *Lay of the Land*)
Die Referenzbilder zeigen ebenfalls ~10-cm-Voxel; der Unterschied lag in den Modellen. Kronen bestehen jetzt aus
klar getrennten **Laubballen** (1,2–2 m, Eiche ~50, alte Eiche ~70) nahe der Kronenhülle, jeder ein Haufen aus 10–14
kleinen Büscheln (0,4–0,65 m) mit abgeflachter, verschatteter Unterseite und dunklem Kern; innen ein paar dunkle
Füllballen, damit man nicht durch die Krone in den Himmel sieht. Ein Ballen wählt einen von drei Blatttönen
(dunkel/mittel/hell, oben eher hell), einzelne Büschel weichen ab. Die Krone sitzt höher (Gabel bei 42–52 % der Höhe),
der Stamm bleibt sichtbar. Alles über `structures.json` steuerbar (`lobes`, `lobeMin/Max`, `puffMin/Max`,
`puffsPerLobe`, `crownBase`, `crownTall`, `leavesLight`); daraus neue Arten Buche, Ahorn (Herbstfarben als Akzent) und
alte Eiche. Kosten: Backen 1,8 s statt 1 s, 94 MB statt 67 MB; GPU-Bricks unverändert (~1,2 GB).
Gras: Büschel aus einzelnen Halmen mit Lücken (Boden sichtbar), jeder Halm eigene Länge, hohe Halme knicken ein- oder
zweimal nach außen, großflächige Höhenflecken, eine Farbe je Büschel mit Abweichlern.
Fehler dabei behoben: `hashToFloat` nutzt die oberen 24 Bit, `hashToFloat(h >> 30)` war daher immer ≈ 0 (Büschelmitten,
-größen und -höhen waren nie zufällig). Weitere Werte aus einem Hash nur per `hashCombine(h, k)`.

## D24 – Waldboden als eigene Vegetationsebene, Strukturkatalog
Kleinzeug (Farne, Zweige, Kiesel, Pilze, Blumenbüschel) liegt in einer dritten Vegetationsebene `floor` mit 1,1-m-Zellen,
nur auf Ebene 0–1 (darüber unsichtbar und reiner Speicher). Totholz und Stümpfe liegen in `small`. Alles sind
normale gebackene Strukturen (Generatoren in `Generators.cpp`, Varianten in `structures.json`), Dichten je Biom.
Pro Struktur begrenzt `maxSlope` (Anstieg pro Meter) die Hangneigung am Platz – liegende Stämme brauchen fast ebenen
Boden, sonst schweben die Enden. Nadelbäume: Fichte/Tanne aus Astquirlen mit hängenden, zur Spitze kleiner werdenden
Nadelpolstern; Waldkiefer mit langem Stamm (oben orange Rinde) und hoher, flacher Krone aus Laubballen.
Gras: Büscheltypen (25 % niedrig/dicht, 15 % hoch/licht), Hochgrasflächen per Rauschen (`tallShare`, `tallHeight`),
optionale Samenstände (`seed`). Kosten: GPU-Bricks ~1,30 GB statt 1,22 GB, Backen ~1,5 s.
`--catalog` rendert alle Varianten auf der CPU (orthografisch, Sonnenschatten, 1,8-m-Figur) in wenigen Sekunden –
Modelle werden damit verglichen, ohne die Welt zu laden.

## D25 – Knorrige Stämme als Feld, Pilzarten, Platzierung am Wasser
Stämme werden nicht mehr als glatte Kapselketten gezeichnet, sondern als Feld (`ModelBuilder::field`): Radius entlang
der Höhe verrauscht (Verdickungen), um den Umfang langsam gedrehte Rippen (Furchen, dunklere Rinde), am Fuß ein
gelappter Wurzelanlauf; dazu Maserknollen und bei alten Bäumen lange Oberflächenwurzeln. Stärke über `gnarl`, `flare`,
`burlChance`, `surfaceRootChance`, `deadLimbs` (Buche glatt, Eiche mittel, uralte Eiche und Weide stark).
Pilze sind eine Funktion mit Arten (`kind`), damit Gruppen, Hexenringe und Pilze an Totholz dieselben Modelle nutzen.
Felsen bekommen Schnittebenen (`facets`, `ModelBuilder::cutPlane`) statt nur runder Blobs.
`nearWater` an einer Struktur erlaubt sie nur an Flüssen (river > 0,04) oder bis 2,5 m über dem Meeresspiegel –
die Weide wächst damit nur an Ufern. Wird beim Wassersystem (Paket 3) auf echte Uferabstände umgestellt.

## D26 – Bodenmerkmale als Spaltenflags: Pfade, alte Wege, Schlamm
Trampelpfade und alte Wege sind Isolinien eigener verzerrter Rauschfelder (`trails`, `oldPaths`), nur wo eine
großflächige Maske (`groundMask`) sie erlaubt – so entsteht ein Netz mit Enden und Lücken, das auch in Dörfer läuft.
Die Breite wird über |n| / |∇n| in echte Meter umgerechnet (sonst verbreitern sich Pfade in flachen Rauschbereichen
zu Flächen). Alte Wege zeigen Pflaster in Flecken (3-m-Raster, einzelne Steine fehlen), dazwischen überwachsen.
Schlamm: Flecken eines mittelfrequenten Rauschens; der Kern sinkt um bis zu `mudDepth` ab (Suhle) und ist nass.
Alles wird pro Spalte als Flag (`COL_TRAIL`, `COL_OLDPATH`, `COL_COBBLE`, `COL_MUD`, `COL_WET`, `COL_BARE`) gesetzt und
steuert Oberflächenmaterial, Gras (Pfadrand spärlich, Mitte kahl) und Platzierungen (keine Bäume auf Wegen).
Stärke je Biom unter `ground` in `biomes.json`. Die Karte (`--map`) zeigt Pfade, Wege und Schlamm.
Mauerreste und kleine Ruinen sind Strukturen (`wall_ruin`, `ruin_small`) mit gemeinsamer Trockenmauer-Funktion.

## D27 – Hydrologie auf groben Regionskacheln
Flüsse aus Rauschen hatten kein Gefälle, keine Quelle und lagen immer auf Meereshöhe. Jetzt berechnet `Hydrology`
pro Kachel (2 km Kern + 0,8 km Rand, 8-m-Raster, ~0,35 s, gecacht, deterministisch):
1. Priority-Flood (Barnes): Empfänger je Zelle (Abflussbaum) und gefüllte Höhe. Die gefüllte Höhe ist Seespiegel und
   zugleich ein flussabwärts nie steigender Flusswasserspiegel – Wasser fließt dadurch immer bergab.
2. Abflussmenge mit Steigungsregen (mehr Regen in der Höhe → Quellen in den Bergen).
3. Stream-Power-Erosion (implizit, Braun & Willett), 8 Durchgänge: Täler vertiefen sich, Grate bleiben.
4. Senken: tief und groß → See; tief und klein → mit 25 % Teich; sonst verlandet (Gelände auf Überlaufhöhe) –
   größere verlandete Senken werden im Inneren zu Feuchtgebieten (Biom `wetland`, Moorpfützen).
5. Flüsse: Zellen über einer Einzugsfläche werden von der Quelle bis zum Meer/See/Zusammenfluss verkettet, versetzt
   (Mäander) und per Chaikin geglättet; Breite/Tiefe wachsen mit der Wurzel der Einzugsfläche.
Das Voxelgelände behält sein feines Rauschen; aufgeschlagen wird nur die grobe Erosionsdifferenz (bilinear), dazu
Flussbett und Ufer (Uferbreite wächst mit der Höhe über dem Wasser → höchstens ~45°, Schluchten nur wo das Tal enger
ist). Jede Spalte trägt ihren Wasserspiegel (`Column::water`, `waterKind`: Fluss/See). Uferbiom `shore` (bis 1 m über
Wasser) und `wetland` sind Sonderbiome, die nur auf den in `from` genannten Klimabiomen entstehen.
Wasserpflanzen: `inWater`/`onWater` mit `waterDepth` und `waterBody` (still/sea/river) in `structures.json`;
Pflanzen dürfen Wasser überschreiben. Meer: Tiefe unter 0 m mit `oceanDepthScale` (3) gestreckt, Küste unverändert.
Bekannt: an Kachelgrenzen können Flüsse versetzt sein (Einzugsgebiete über den Rand hinaus); Wasserfälle sind bisher
steile Stufen im Wasserspiegel, kein Wasservorhang.

## D-R1 – Performance: schnellere Traversierung, indirektes Licht in halber Auflösung
Messung (GTX 1660, 1600×900): 17–29 fps, GPU-gebunden. Aufschlüsselung des Raymarch-Passes (`--features-off`):
Primärstrahl ~36 %, indirekter Strahl samt Schatten am Abprallpunkt ~60 %, AO ~1 %; Nachpässe ~5 %.
1. **Traversierung** (bitgleiches Bild): Slot ohne Integer-Modulo (CPU liefert den Slot der Box-Ecke, Shader
   subtrahiert und klappt einmal um), Chunk-Slot und Brick-Eintrag werden nur beim Wechsel neu geladen, die
   Materialtabelle nur bei gesetzter Skip-Maske. Primärstrahl −27 %.
2. **Indirektes Licht in halber Auflösung** (`indirect.comp`): ein Strahl je 2×2-Block, der Startpixel rotiert pro
   Frame. Der Temporal-Pass mittelt für jeden Pixel die Samples der 3×3 Nachbarblöcke, die von derselben Fläche
   stammen (Gauß, σ = 2 px) – bis zu 9 unabhängige Strahlen pro Pixel und Frame, ruhiger als vorher ein Strahl in
   voller Auflösung, kein Licht über Kanten. Ohne passendes Sample behält der Pixel in diesem Frame seine History.
   Sonnenschatten und AO bleiben in voller Auflösung, Wassergrund rechnet weiter vollständig im Raymarch-Pass.
3. **Belegungsmaske je Brick** (bitgleiche Geometrie): 2 Wörter vor den Voxeln, ein Bit je 2³-Zelle; der Strahl
   überspringt leere Zellen in dichten Bricks in einem Schritt (Blattbüschel, Gras). Primärstrahl nochmals −20 %,
   Speicher +0,8 %.
4. **Inhaltsobergrenze je Ebene** (bitgleich): Beim Grid-Upload wird die höchste Chunk-Reihe mit Inhalt bestimmt
   (fehlende Chunks zählen als Inhalt); Strahlen nach oben verlassen die Ebene dort statt erst an der Box-Oberkante.
   Offenes Gelände −8 %, Wald kaum messbar (eine Bergspitze hebt die Grenze für die ganze Ebene).
5. **Direkter Folgeschritt** (bildgleich bis auf Rundung an 1 Pixel, gleiche Schrittzahl): Nach einem Luftvoxel
   in einem dichten Brick ist das nächste Voxel durch die Austrittsachse bekannt; Position, `floor` und
   Achsenkorrektur entfallen. **Brick-Pools als Spezialisierungskonstante**: Der Treiber faltet die Poolauswahl auf
   die tatsächliche Zahl (GTX 1660: 2 statt 16 Zweige). Abwechselnd gemessen: Raymarch −8,5 %, gesamt −6,5 %.
Messhinweis: lavapipe-Zeiten schwanken mit der Container-Last um ±10 %; Vergleiche nur abwechselnd mit zwei
Programmkopien (alt/neu) messen, nie gegen ältere Läufe.
Ergebnis auf lavapipe (Wald, 640×360): 400 → ~165 ms gesamt, mittlere Bildhelligkeit gleich. Verworfen: Nebelfarbe
ohne Wolken (kein messbarer Gewinn, minimal anderes Bild).
GPU-Zeit je Pass steht im F1-Fenster und im Log (`passTimings`).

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
