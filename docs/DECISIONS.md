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
3. **Belegungsmaske je Brick** (bitgleiche Geometrie): 2 Wörter in einem eigenen Puffer (Binding 20), ein Bit je
   2³-Zelle – so bleibt ein Brick genau 1 KiB und die Pools füllen das Puffer-Limit (zuerst lagen die Wörter vor den
   Voxeln: 1032 B je Brick, auf lavapipe nur noch 64-MB-Pools, 1 GB statt 2 GB, ~4800 fehlende Chunks); der Strahl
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

## D-W1 – Wetter als einzige Quelle der Atmosphäre (`AtmosphereState`)
Nebeldichte, Himmels- und Sonnenfarben waren fest in `Game::buildUniforms` und `skyColor`/`applyFog` verdrahtet.
Jetzt beschreibt `AtmosphereState` (engine/world/Atmosphere.hpp) alles, was in der Luft ist: Dunst (Dichte,
Höhenabfall, Farbe), Bodennebel (Dichte, Höhe über dem Talboden, Abfall, Flecken, Farbe), Wolken (Bedeckung,
Dichte, Höhe, Dicke, Gewichte für Haufen-, Schicht- und Federwolken), Wind (Richtung, Stärke, Böen), Regen und
Schneefall getrennt (Regen → Schnee blendet weich), Nässe, Schneedecke, Gewitter. Alle Felder sind Floats/Farben,
Zustände werden linear überblendet (Windrichtung über den kürzeren Bogen). Voreinstellungen mit Vererbung (`base`)
und ein Tagesablauf (z. B. Morgendunst 6:30, Dunst am Abend) stehen in `assets/weather.json`; der
`WeatherController` nähert den aktuellen Zustand exponentiell dem Ziel (≈ 95 % nach `transitionSeconds`), egal ob
das Ziel aus dem Tagesablauf, einer festen Voreinstellung (F1, `--weather`) oder den Reglern kommt. Später setzt
ein Wettersystem bzw. die Makrosimulation (D10) das Ziel per `setTarget`.
Nicht im Zustand: Licht- und Himmelsfarben. Sie folgen aus Tageszeit + Zustand + physikalischen Konstanten
(`assets/atmosphere.json`, D-W2). Bodennebel liegt auf dem „Talboden“ um die Kamera (Mischung aus tiefster und
mittlerer Geländehöhe im Umkreis von 150 m, zeitlich geglättet), sammelt sich also in Senken.
Regen-/Schneepartikel, nasse und verschneite Oberflächen und Wind in Gras/Blättern sind als Zustand vorhanden,
aber noch nicht dargestellt; Regen und Schnee wirken bisher über Wolken, Dunst und Licht.

## D-W2 – Physikalischer Himmel mit LUTs, Sonne/Mond aus der Atmosphäre
Himmel nach Hillaire (2020): Transmittance-LUT (256×64, Bruneton-Parametrisierung) und Sky-View-LUT (192×108,
Einfachstreuung Rayleigh + Mie + Ozonabsorption plus isotroper Mehrfachstreu-Näherung), beide jedes Frame neu
(Pass `sky`, < 2 % der Framezeit), weil der Dunst die Mie-Trübung ändert (`hazeDensity / hazeReference`).
Sonnen- und Mondlicht am Boden = Beleuchtungsstärke × Transmission zur Kamerahöhe (CPU, gleiche Integration),
deshalb wird tiefe Sonne von selbst golden und rot, ohne Farbtabellen. Der Spiel-Himmel ist heller als reine
Einfachstreuung (`skyScale` 3), damit Schatten wie bisher aufgehellt bleiben. Nachts wird der Mond zum Hauptlicht
(Phase als beleuchteter Anteil, bläulich), sobald er heller als die Sonne ist. Sterne (Hash-Zellen, drehen um den
Himmelspol), Mondscheibe mit Phase und Halo, Nachthimmel-Leuchten (`airglow`).
Wolken: eine Schicht (Höhe und Dicke aus dem Zustand) mit Haufen-/Schichtwolken als Mischung zweier fbm-Formen,
Selbstverschattung durch eine zweite Probe zur Sonne, Licht in Wolkenhöhe aus der Transmittance-LUT (Wolken
glühen nach Sonnenuntergang noch rot), Federwolken als dünne Streifen entlang des Windes. Wolken ziehen mit dem
Wind; ihr Schatten am Boden wird in `sunShadow()` pro Punkt ausgewertet (wandernde Wolkenschatten, Bedeckung
dunkelt das direkte Licht ab). Unter einer Wolkendecke wird das Umgebungslicht nach Dichte × Dicke gedämpft.
Ferner Dunst nimmt die Horizontfarbe der Sky-View-LUT an (ein langer Weg durch Luft konvergiert gegen sie): ferne
Berge verschwimmen farbrichtig mit dem Himmel, golden zur Sonne hin, blau gegenüber. Erster Versuch mit
„Sonnenlicht × Phase + Himmelsmittel“ als Dunstfarbe ergab einen weißlichen Schleier über dem Abendhimmel.

## D-W3 – Volumetrisches Licht: raygetracte Sonnen-Schattenkarte + halbe Auflösung
Lichtschächte durch Baumkronen und im Nebel: Der Pass `volumetric` tastet je 2×2-Block den Sichtstrahl bis zur
Oberfläche (höchstens `range`, Standard 96 m) mit 4/8/16 Proben ab (quadratische Abstände, Jitter je Pixel und
Frame über die Goldener-Schnitt-Folge), summiert Dunst- und Nebel-Einstreuung (Henyey-Greenstein, Sonne/Mond
verschattet + Himmelslicht) und mittelt das Ergebnis (Einstreuung, Transmission) über ~10 Frames. Reprojektion über
den Endpunkt des Strahlabschnitts, History nur bei gleicher Abschnittslänge (keine Schlieren an Tiefenkanten).
`composite` skaliert tiefenbewusst hoch (4 Nachbarn, Gewicht nach Tiefenähnlichkeit) und legt den analytischen
Dunst/Nebel (Höhenprofil geschlossen integriert) für den Rest bis zur Oberfläche dahinter. Der Höhennebel ist damit
Teil dieses Modells; ohne Volumetrik (Qualität 0) gilt die analytische Lösung über die ganze Strecke.
Verschattung der Proben: Ein Schattenstrahl je Probe kostete auf lavapipe am Abend mehr als der ganze
Raymarch-Pass (284 vs. 237 ms). Stattdessen eine **raygetracte Schattenkarte** (512² Texel in der Ebene senkrecht
zum Licht, Texel `2,2 · range / 512` ≈ 0,4 m, in Weltkoordinaten verankert und toroidal adressiert, jedes Frame
ein Viertel der Zeilen neu). Je Texel ein Strahl ab der sonnenseitigen Kante der Ebene-1-Box (20-cm-Daten) durch
die Kamera-Ebene hindurch; der erste Treffer ergibt die Lichttiefe. Ein zusätzlicher grober Strahl von dort zur
Sonne (ab Ebene 2) erfasst ferne Verdecker (Berge bei Sonnenuntergang) und verschattet die ganze Spalte. Die
Proben vergleichen nur noch Tiefen (bilinear über 4 Texel). Ergebnis Abend: 284 → 43 ms, Lichtschächte gleich.
(`traceRay` wechselt Ebenen nur von fein nach grob, deshalb starten die Strahlen innerhalb der Ebene-1-Box.)
Kosten (lavapipe, Standardwelt, 960×540, Qualität 2 = 8 Proben): `sky` 4–7 ms, `volumetric` 29–49 ms
(12–20 % des Raymarch-Passes); Frame gesamt gegenüber vorher etwa +10 %. Auf der GTX 1660 noch nicht gemessen –
F1 und die Log-Zeilen zeigen beide Pässe; Qualität 1 (4 Proben) oder 0 (aus) über F1 / `--volumetric`.

## D-T1 – Karte aus Kacheln, ein Renderer für Spiel und Kommandozeile
Die Karte wird nicht aus geladenen Chunks gebaut, sondern direkt aus dem Generator abgefragt
(`WorldGenerator::sampleSurfaceGrid`/`sampleCaves`, Noise per Raster bzw. Positionsarray). Dadurch zeigt sie
beliebig große, ungeladene Gebiete und Höhlen in jeder Tiefe. `world/WorldMap` rendert 128-px-Kacheln
(Zoomstufe z = 2^z Voxel pro Pixel) rein auf der CPU; dieselbe Funktion nutzen `--map` und die Ingame-Karte.
Ingame entstehen Kacheln in Jobs (höchstens halb so viele gleichzeitig wie Worker, damit das Welt-Streaming
weiterläuft) und liegen in einem einzigen 4096²-Atlas (eine ImGui-Textur, LRU-Verdrängung); fehlende Kacheln
werden aus einer gröberen Kachel vergrößert. Die Entscheidung „Höhle oder Fels“ teilen sich Chunk-Generator
und Karte (`caveCarved`), damit sie nicht auseinanderlaufen; `--map-verify` misst die Abweichung.
Seit der Hydrologie (D27) übernimmt `sampleSurfaceGrid` die Regeln von `surfaceAt` (Wasserspiegel je Spalte,
Sonderbiome `wetland`/`shore`) und die Bodenmerkmale aus `buildColumn` (D26); die Karte färbt Wasser nach dem
eigenen Spiegel und zeigt Pfade, alte Wege und Schlamm wie zuvor `--map`.

## D-T2 – Hot-Reload durch Neuaufbau, Konsole mit Laufzeit-Patches
Statt einzelne Systeme inkrementell nachzuführen, lädt ein Reload alle Assets vollständig neu (Materialien,
Strukturen backen, Generator) und tauscht dann aus: Haben sich nur Materialwerte bei gleichen Namen/IDs
geändert, wird nur die GPU-Materialtabelle ersetzt; Spieler- und Grafikwerte werden live gesetzt; sonst wird die
Welt (inkl. GPU-Welt) neu aufgebaut. Spielerposition und – bei gleichen Material-IDs und Voxelgröße – die
eigenen Bauten (geänderte Level-0-Chunks) bleiben erhalten. Geladen wird zuerst in neue Objekte; schlägt das
fehl, läuft die alte Welt unverändert weiter. Das hält den Code einfach, weil der Generator rein und
unveränderlich bleibt; ein Neuaufbau kostet nur das Backen der Strukturen (~0,4 s) plus Neugenerierung.
Die Konsole setzt registrierte Variablen live (`set renderer.fov 90`) und alles andere als Laufzeit-Patch
auf eine Asset-Datei (`set worldgen.caves.cheeseThreshold 0.45` = JSON-Pointer `/caves/cheeseThreshold`
in `worldgen.json`), angewendet nach dem Laden der Dateien und bei jedem Reload erneut. Patches werden bewusst
nicht gespeichert; `patches` gibt sie als JSON aus, damit man sie in die Datei übernehmen kann.

## D-T3 – Szenen als Konsolenskripte, gemeinsame Orte im Repo
Reproduzierbare Läufe bauen auf der Konsole auf: Befehle laufen aus einer Warteschlange und können warten
(`wait`, `waitload`, `screenshot`, `path play`). Eine Szenendatei (`--scene`) wird nur in ein solches Skript
übersetzt (Kamera setzen, Standardwerte zurücksetzen, Befehle, `waitload`, Screenshot) – es gibt also genau
einen Ablaufmechanismus, und alles, was eine Szene kann, geht auch interaktiv oder per `--exec`/`--script`.
„Geladen“ heißt: alle LOD-Ebenen auf dem Zielbereich der aktuellen Kamera, keine offenen Jobs und Uploads,
keine fehlenden Kartenkacheln, mehrere Frames in Folge. Bookmarks und Kamerapfade liegen als JSON in
`scenes/` im Repo, damit Entwickler und Claude dieselben Stellen prüfen. Kamerapfade sind Catmull-Rom-Splines
mit konstanter Geschwindigkeit; Benchmarks starten erst, wenn der Startpunkt geladen ist, und speichern
Kontext (Gerät, Auflösung, Einstellungen, Patches) mit, damit Vergleiche nachvollziehbar bleiben.

## D-T4 – Reproduzierbare Bilder für Vorher-Nachher-Vergleiche
Damit Vergleiche nur echte Änderungen zeigen, sollen zwei Läufe gleiche Bilder liefern. Die Shader-Zeit (Wolken) ist
in Skripten, Szenen und `--screenshot` fest (`render.animTime`, nur Himmel/Wolken: Der Renderer leitet aus der
echten Zeit die Framezeit für die Augenanpassung ab – eine feste Zeit fror sonst die Belichtung ein). `waitload` wartet wie `--screenshot`, bis die Welt
geladen ist (alle Ebenen auf dem Zielbereich, keine Jobs/Uploads, keine fehlenden Kartenkacheln, keine Chunks ohne
GPU-Speicher außer bei vollem Budget) und danach `renderer.screenshotAccumulateFrames` Frames, damit die
temporale Beleuchtung (D13, D18) eingeschwungen ist. Durch deren stochastische Strahlen bleiben zwischen zwei
gleichen Läufen kleine Restunterschiede (< 1 % der Pixel, PSNR > 40 dB, vor allem in dunklen Höhlen); `--compare`
wertet erst mehr als 1 % geänderte Pixel als Unterschied. Fehlende Chunks nach Kamerasprüngen behandelt die
Welt selbst (D15, D20); ein früherer eigener Wiederholungsmechanismus wurde dafür beim Rebase verworfen.

## D-T5 – Eigener Profiler zuerst, Tracy optional
Ein eingebauter Profiler (`engine/core/Profiler`) läuft immer mit: `VOX_PROFILE_SCOPE` misst Bereiche (zwei
Zeitstempel; Summen je Frame nur auf dem Hauptthread), GPU-Durchgänge kommen aus den Timestamp-Queries des Renderers (D-R1), Zähler und
Job-Kategorien (`JobSystem::submit(…, "Chunk L2")`) liefern Warteschlange, Durchsatz und Laufzeiten. So sind die
Zahlen im Spiel (F5), in Skripten (`profile`) und in Benchmark-JSONs verfügbar – auch headless, wo Claude sie
auswerten kann. Für Zeitachsen aller Threads gibt es einen Chrome-Trace-Export (Perfetto) statt eines eigenen
Viewers. Tracy (Option `VOX_TRACY`, „on demand“) nutzt dieselben Makros für tiefere Analysen auf dem
Entwicklungsrechner, ist aber keine Pflichtabhängigkeit.

## D-S1 – Audio mit miniaudio, eigene Akustik aus Voxelstrahlen
miniaudio (Public Domain/MIT-0, eine Datei, per FetchContent) statt SDL3-Audio (nur Ausgabestrom, kein Mixer/3D),
Steam Audio (Hall/Verdeckung brauchen Dreiecksnetze, die es bei Raymarching nicht gibt; Binärbibliotheken) oder
FMOD/Wwise (Lizenz, Logik im Editor statt JSON). Genutzt werden Gerät bzw. Offline-Mix, Knotengraph, 3D-Panning
mit Abstandsmodell, Decoder, Resampling und Streaming. Eigene Knoten: `VoiceNode` je Stimme (Verdeckung als Pegel +
Tiefpass, Hall-Send als zweiter Ausgang) und ein gemeinsamer FDN-Hall (8 Leitungen, Householder, Dämpfung im Loop).
Akustik kommt aus Strahlen durch die Voxelwelt: Raumsonde um den Hörer (48 Richtungen über mehrere Frames) →
Nachhallzeit, Hallanteil, Raumgröße, Dämpfung; Verdeckung als Materialdicke × Transmission (dB/m) je Kategorie, mit
Obergrenze als grobe Beugung. Strahlen laufen im Hauptthread (Chunk-Tabelle nicht threadsicher), überspringen
leere Chunks und Bricks und sind auf Frames verteilt (Mittel < 0,1 ms). Generator-Analysen laufen im JobSystem.
Kurze Klänge werden beim Start dekodiert; Streaming nur für lange Dateien, weil miniaudio beim Start eines Streams auf
die erste Seite wartet (gemessen: 6 ms Hänger bei 6 gleichzeitig startenden Fluss-Loops).

## D-S2 – Geräusche nur aus existierenden Verursachern
Keine Ambient-Schleifen je Biom. Ein Klang braucht einen Verursacher in der Simulation: Entitäten tragen eine
`SoundEmitter`-Komponente (Tiere, NPCs später), Weltzustände ohne Entität sind `SoundCauseProvider` (jetzt: Fließwasser
aus der Hydrologie mit Gefälle des Wasserspiegels; Höhlentropfen aus Deckenvoxeln, `seepage` des Untergrundbioms und
Feuchte). Wetter liefert später einen `EnvironmentProvider`; bis dahin ist der Umweltzustand neutral (kein Wind →
kein Wind, keine Wellen; Seen und Meer still). Liste der fehlenden Verursacher: `docs/SOUND.md`.

## D-S3 – Akustik-Kategorie je Material, Schritte nach Kadenz
`materials.json` → `acoustic` verweist auf eine Kategorie in `sounds.json` (Absorption, Transmission, Ereignisse für
Schritt, Landung, Abbauen, Bauen, Rascheln). Fehlt der Eintrag, gilt der Typ (fest → stone, Pflanze → foliage,
Flüssigkeit → water); unbekannte Namen werfen. Schritte folgen einer Kadenz je Gangart (Schritte/s bei
Referenztempo), nicht einer festen Schrittlänge: Das Spiel nutzt 4,3 m/s als Gehtempo, mit realer Schrittlänge
ergäbe das 5,5 Schritte/s. Untergrund = häufigstes festes Material unter der Fußfläche, Laub und Wasser an den Füßen
haben Vorrang, Pflanzen im Beinbereich rascheln zusätzlich.

## D-S4 – Testen ohne Audiogerät, Platzhalter per Synthese
`--audio-test` lädt die Welt ohne GPU, lässt den Spieler mit der echten Physik laufen und rendert den Mix offline
(WAV) mit Ereignisprotokoll (CSV: jedes Geräusch mit Abstand, Pegel, Verdeckung; sekündlich der Akustikzustand) und
Kosten je Phase. Platzhalter-Klänge entstehen deterministisch in `engine/audio/Synth.cpp` (`--synth-sounds`) und
liegen als WAV in `assets/sounds/synth/`; echte Aufnahmen ersetzen sie nur über `sounds.json` (Quellen und Lizenzen
in `assets/sounds/README.md`).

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

## D-W4 – Wetter für den Ton über den vorhandenen `EnvironmentProvider`
Die Sound-Seite hatte die Schnittstelle schon festgelegt (`audio::EnvironmentProvider::environmentAt`,
`EnvironmentState`, docs/SOUND.md). Statt einer zweiten Wetter-API übersetzt `game/WeatherEnvironment` den
`AtmosphereState` dorthin; `Game` meldet ihn in `initAudio` an, `--audio-test` mit `--weather`. Abbildung:
Wind (Richtung als Vektor, 0° = Norden/−z), Böen, Niederschlag = max(Regen, Schnee), `snow` wenn Schnee überwiegt,
Gewitter = `storm`, Nebel = Lichtverlust über 100 m auf Hörerhöhe (Bodennebel über dem Talboden + Dunst; klar ≈ 0,1,
Nebel ≈ 1). Der Wetterzustand hat noch keine Temperatur: neutraler Standard, bei Schnee unter 0 °C. Die Brücke liegt
in `game/`, damit `engine/world` und `engine/audio` nichts voneinander wissen. Offen: Blitz-Ereignisse mit Ort
(Donner mit Laufzeit), Temperatur/Luftfeuchte als Wetterfelder.

## D-S5 – Wetterklänge aus dem Wetterzustand und der Voxelwelt
Wind, Regen, Wellen und Donner hängen am Wetterzustand (D-W1, über `game/WeatherEnvironment`, D-W4; Blitze als Zähler aus `Sky::lightning()`) **und** an der Welt um den
Hörer: Windrauschen nach Ausgesetztheit aus der Raumsonde, Laubrauschen an per Strahl gefundenen Blatt-Voxeln, Regen je
getroffener Oberfläche (Strahlen von oberhalb des Geländes), Wellen nur an Ufern mit Anlauflänge gegen den Wind,
Donner je Blitz um die Schalllaufzeit verzögert. Dächer, Höhlen und Wald wirken dadurch ohne Sonderfälle (Verdeckung,
Raumsonde). Die Klänge sind lange, rauschartige Loops; als WAV wären es mehrere MB im Repo. Sie werden deshalb beim
Laden prozedural in der Ausgaberate erzeugt (`synth:`-Clips, parallel, ~0,3 s) und bleiben über `sounds.json`
durch Aufnahmen ersetzbar. Blitze haben noch keinen Ort; die Entfernung ist bis dahin ein Zufallswert.

## D-W5 – Niederschlag: Niederschlagskarte, Oberflächen im Raymarch, Partikel nach dem TAA
Regen, Schnee, `wetness` und `snowCover` (D-W1) werden sichtbar, ohne Geometrie zu ändern:
* **Niederschlagskarte** (`precip_map.comp`, Binding 21): 512 × 512 Texel à 0,3 m um die Kamera, in Weltkoordinaten
  verankert und toroidal adressiert wie die Sonnen-Schattenkarte, ein Viertel der Zeilen pro Frame (Zeitslot „sky“).
  Je Texel ein Strahl senkrecht nach unten (Ebene 1 bis zur Box von Ebene 0, dann Ebene 0). Gespeichert wird die
  **Unterseite** des ersten festen Hindernisses (erste Luft darunter, Suche in wachsenden Schritten bis 128 Voxel und
  Halbierung; dicker = Gelände) und die Oberkante von Pflanzenbewuchs (`plant`). Die Unterseite statt der Oberkante,
  weil sonst Stufen eines Dachs oder Hangs im selben Texel einander überdachen. Pflanzen bis `plantTolerance` (1,4 m)
  über einer Fläche gelten als Bodenbewuchs (Gras), höhere als Dach; Laub ist ein festes Material und überdacht.
  Außerhalb der Karte und vor dem ersten Durchlauf gilt freier Himmel.
* **Oberflächen** (`surfaceWeather`/`weatherAlbedo`/`weatherReflection` in `weather.glsl`, aufgerufen in `shadeHit`
  und im indirekten Abprall): nasse Flächen dunkler, Pfützen auf ebenen Oberseiten (Rauschmaske, nur fester Boden),
  Spiegelung des Himmels mit Fresnel nach Rauheit plus Glanzpunkt der Sonne als Direktanteil (nicht akkumuliert, wie
  Wasser). Schnee ersetzt die Albedo auf Oberseiten, bei dünner Decke fleckig, und als schmale Kante oben an den
  Seitenflächen eines verschneiten Voxels. Kein Wetter auf Wasser, Leuchtmaterial und Unterseiten.
* **Partikel** (`applyPrecipitation`, am Ende von `taa.comp`, nicht in der History): Je Zelle eines Gitters, das sich
  mit der Fallgeschwindigkeit bewegt, höchstens ein Tropfen bzw. eine Flocke; der Sichtstrahl läuft die Zellen per
  3D-DDA bis zur Reichweite oder zur Szene ab (Abstand aus `gAlbedo.w`). Regen als Schlieren entlang der Geschwindigkeit
  (Bewegungsunschärfe), Schnee als runde Flocken mit leichtem Taumeln. Unter Pixelgröße wird die Deckung nach
  Fläche verringert statt zu flimmern. Partikel unter einer Unterseite der Karte entfallen (Dach, Krone, Höhle). Die
  Verschiebung des Teilchenfelds integriert `Sky::update` auf der CPU (in Zellen, Periode 1024), damit Wind- und
  Wetterwechsel das Feld nicht springen lassen. Nach dem TAA, weil die Reprojektion schnelle Teilchen verschmiert.
* Parameter in `assets/atmosphere.json` → `precipitation`, Intensität aus `weather.json`. Abschaltbar mit
  `--features-off weather` bzw. „Niederschlag“ im F1-Fenster (`FEATURE_WEATHER`). Neue Uniforms nur im
  Atmosphären-Block (`AtmosphereUniforms`), `FrameUniforms` unverändert.
Grenzen: Wände werden nur auf der Seite nass, vor der die Karte frei ist (keine Schlagregenrichtung); keine Regenringe
auf Wasser, keine Spritzer; Schnee liegt sofort in voller Höhe der Decke (kein Aufbau über die Zeit).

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

## D-R2 – Leuchtende Voxel direkt abtasten (Next Event Estimation)
Spieltest (RTX, nachts): Licht auf Hauswänden krisselig und in Bewegung. Ursache: Laternen (`lantern_glow`, ein
0,5-m-Würfel) erhellten Wände nur über den zufälligen indirekten Strahl (D13, D-R1). Aus 3 m Abstand trifft ihn ein
kosinusverteilter Strahl mit ~1 % Wahrscheinlichkeit; mit 32 Bildern Verlauf bleibt das Licht fleckig und wandert.
Gemessen (8 Bilder, stehende Kamera, Standardwelt): zeitliche Standardabweichung an der Laternenwand 1,70 Grauwerte.
Lösung:
1. **Lichtliste**: `GpuWorld` sammelt beim Chunk-Upload je Brick einen Kasten je emissivem Material, fasst sich
   berührende Kästen eines Materials im Chunk zusammen (eine Laterne über mehrere Bricks = ein Licht) und baut beim
   Grid-Upload der Ebene 0 die Liste aller Kästen (auch uniforme leuchtende Chunks). Der Renderer lädt pro Bild die
   32 mit dem größten Beitrag an der Kamera (Helligkeit × Fläche / Abstand²) in einen Puffer (Binding 22). Nach
   Beitrag statt nach Abstand, weil unter Steinbrunn hunderte Amethyst-Kästen liegen (481 Kästen in Ebene 0: 439
   Amethyst, 33 Leuchtpilze, 9 Laternen).
2. **Abtastung im indirekten Pass** (halbe Auflösung, wie D-R1): je 2×2-Block ein Licht per gewichtetem Reservoir
   (eine Schleife, eine Zufallszahl), ein Punkt auf einer zugewandten Kastenfläche, ein Schattenstrahl. Die Fläche
   wirkt als Portal: gezählt wird die Emission des ersten Voxels dahinter, wenn es zum Kasten und seinem Material
   gehört – Kästen mit Luft oder anderen Voxeln bleiben so unverzerrt. Der Temporal-Pass verteilt das Sample wie das
   indirekte Licht auf gleiche Flächen der Nachbarblöcke.
3. **Kein Doppelzählen**: Der indirekte Strahl vom selben Punkt lässt die Emission genau der Voxel weg, deren Licht
   dort direkt abgetastet wird (gleiche Gewichtsfunktion). Lichter mit kleinem Beitrag (unter
   `renderer.lightThreshold` × angepasster Szenenhelligkeit `E.averageLum`, z. B. Laternen am Tag in einigen Metern)
   bleiben beim Abprall und kosten keinen Schattenstrahl; nachts und unter Tage werden fast alle abgetastet.
Nur Ebene 0 (bis ~41 m mit Standardeinstellungen); gröbere Ebenen und der Abprallpunkt (zweiter Abprall) bekommen
das Licht weiter nur über den indirekten Strahl.
Ergebnis: Laternenwand 1,70 → 0,81 (Rest vor allem TAA-Kanten), Helligkeit gleich (40,2 / 40,7); beim Gehen ist die
Wand glatt statt fleckig. Tagesszenen (`overview`) unverändert (Unterschiede nur in den Wolken). Kosten (lavapipe,
abwechselnd gemessen, ungünstigster Ort direkt an der Laternenwand): indirekter Pass nachts +40–50 %, tags +18 %,
gesamt ≈ +8 % bzw. +4 %; die Auswahl-Schleife selbst ist nicht messbar, es zählen die Schattenstrahlen.
Umschaltbar: `renderer.lightSampling` (aus = bisheriger Pfad), `stats` nennt Kästen und abgetastete Lichter.
Regressionsszene `scenes/night.json` (Bookmark `laterne`).

## D-R3 – Dynamische Voxel-Instanzen (Tiere, NPCs)
Tiere und Figuren bewegen sich frei und drehen sich beliebig; sie in die Chunk-Daten zu stempeln hieße, jedes Bild
Chunks neu zu bauen und hochzuladen. Stattdessen zeichnet der Renderer kleine, beim Start gebackene Voxelmodelle als
Instanzen über der Welt:
* **Schnittstelle** (`engine/render/VoxelInstances.hpp`): `Renderer::registerVoxelModel(VoxelModel)` → Modell-ID
  (bis 1024 Modelle, je Achse ≤ 64 Voxel, Drehpunkt = `anchor()`), je Bild `setInstances({model, pos, rot, scale,
  id})` oder ein `instanceProvider`. Jedes starre Teil (Rumpf, Kopf, Bein) ist ein eigenes Modell; die Hierarchie
  rechnet der Aufrufer. `id` ist über Bilder stabil. Höchstens 1024 Teile je Bild (die nächsten); Prüfung in drei Stufen (Übergruppen zu 64, Gruppen zu 8, Teile).
* **GPU**: Modellpuffer (Binding 23: Kopfdaten + u16-Voxel, 2 je Wort), Instanzpuffer je Bild (Binding 24: affine
  Abbildungen Welt↔Modell relativ zum Render-Origin, Vorbild-Abbildung derselben `id`, Hüllquader). Die CPU sortiert
  die Instanzen räumlich (Morton-Code, 2-m-Zellen) und fasst je 8 zu einer Gruppe mit gemeinsamem Hüllquader zusammen;
  Strahlen prüfen erst die Gruppen, dann die Quader, dann eine DDA im Modellraster (Parameter t ist in beiden Räumen
  gleich, Treffer vergleichen sich direkt mit der Welt). Ohne Gruppen kostete die Schleife +45 % Raymarching
  (36 Teile, lavapipe), mit Gruppen ≈ +7 % (gesamt ≈ +4 %).
* **Licht ohne History**: Instanzen werden je Bild deterministisch beleuchtet – Sonne/Mond mit hartem Schatten (Welt
  und Instanzen), Himmel und Bodenabstrahlung mit zwei kurzen Verdeckungsstrahlen (6 m), Lampen aus der Lichtliste
  (D-R2, ohne Schatten), Handlaterne, Emission. Kein Rauschen, keine Schlieren bei Bewegung. `gPos.w = GPOS_INSTANCE`
  (−3): keine Lichtakkumulation, aber `gPos.xyz` = Lage des Punkts im Vorbild, damit TAA bewegte Teile richtig
  reprojiziert.
* **Schatten auf die Welt je Bild**: Würde der Instanzschatten in die akkumulierte Sonne eingehen, zöge ein laufendes
  Tier ~0,5 s Schatten hinter sich her. Stattdessen prüft der Raymarch-Pass für Weltpixel mit Sonnenseite einen
  Strahl zur Sonnenmitte gegen die Instanzen und zieht bei Treffer das Sonnenlicht dieses Bildes vom Direktanteil ab
  (`composite` begrenzt auf ≥ 0). Indirektes Licht und Volumetrik sehen die Instanzen nicht.
* Test: Konsole `instances demo [n]` (n laufende Test-Tiere aus 6 Teilen vor der Kamera), `instances off`,
  `instances` (Anzahl). Echte Tiere liefert der Bereich creatures.
Grenzen: keine Instanzen in Spiegelungen/Abprall, keine LOD-Stufen der Modelle (über ~40 m besser nicht zeichnen),
Schatten der Instanzen hart.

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

## D-W6 – Blitze mit Ort
`Sky` legt jeden Einschlag an einen Weltort um den Beobachter (`setObserver`, je Bild die Spielerposition und der
Talboden): 300 m bis 8 km, nahe seltener (Verteilung wie vorher beim Ton), Richtung gleichverteilt. Ein Drittel
der Blitze schlägt kurz danach noch einmal durch denselben Kanal (Folgeentladung, gleicher Ort, kein neuer Donner).
`Sky::strike()` liefert Zähler, Ort, Entfernung, Helligkeitsfaktor und Form-Seed; Bild und Ton nutzen denselben Ort.
* **Himmel** (`lightningBolt` in `atmosphere.glsl`, nur Primärstrahlen in den Himmel): senkrechter Kanal von der
  Wolkenbasis bis unter den Talboden, horizontal versetzt durch drei Rauschoktaven (Knicke bis ±130 m, feine Zacken),
  eine Verzweigung, die in der Luft endet. Gemessen wird der seitliche Abstand des Kanals zur Sichtlinie. Unter
  Pixelbreite wird der Kanal pixelbreit und entsprechend dunkler (kein Flimmern). Sehr hohe Leuchtdichte, damit er
  auch durch Regendunst sichtbar bleibt; Gelände davor verdeckt ihn.
* **Wolken** leuchten über dem Einschlag stärker auf (Abfall über ~1,8 km), der globale Anteil (Himmel, Umgebung)
  sinkt mit der Entfernung (`strength`).
* **Szene**: Blitzlicht als Direktanteil in `shadeHit` (`lightningLight` in `trace.glsl`) aus einem Punkt auf
  halber Kanalhöhe mit Schattenstrahl, Beleuchtungsstärke 1,2 × (800 m / d)²; nur während des Blitzes, nicht
  akkumuliert. Abschaltbar mit dem Wetter (`FEATURE_WEATHER`).
* **Ton**: `WeatherEnvironment` übergibt Zähler, Entfernung (vom Hörer zum unteren Kanal, 300 m über dem Fuß) und die
  neue horizontale Richtung `EnvironmentState::lightningDirection`; die Laufzeit ergibt sich wie bisher aus der
  Entfernung.
* Testbefehl `strike [entfernung] [richtung_grad] [hold]` (Konsole, `--exec`); `hold` hält den Blitz für Bilder an.
Grenzen: Der Fuß liegt auf dem Talboden um den Spieler, nicht auf dem echten Gelände am Einschlagsort (die
Höhe dort kann Hydrologie-Kacheln kosten); keine bevorzugten Einschläge in hohe Punkte; Blitzlicht nicht in
Wasserspiegelungen.

## D-W7 – Windfeld als gemeinsame Funktion auf CPU und GPU
Damit Gras, Laub, Partikel und Ton derselben Bö folgen, gibt es eine Windfunktion statt eines einzelnen Wertes:
`WindField::at(Weltposition)` (`engine/world/Wind.*`, ohne Abhängigkeit vom Renderer) und `windAt` in
`shaders/weather.glsl` rechnen dasselbe: Mittelwind aus dem `AtmosphereState` (`windDir`, `windSpeed`) mal Böenfaktor
aus zwei Oktaven Wertrauschen (gleicher Hash wie `valueNoise3` in `common.glsl`, auf der CPU bitgleich nachgebaut),
schief verteilt (kurze starke Böen, längere Flauten), dazu eine Drehung der Richtung in Böen. Das Böenmuster zieht mit
dem Wind (`gustAdvect`) und verändert sich langsam (`gustEvolve`). Drift und Phase werden auf der CPU integriert und
als Uniforms übergeben (`A.windMean`, `A.windGusts`), damit Wetterwechsel das Muster nicht springen lassen.
Der Wert gilt für freie Luft in ~10 m Höhe; Nutzer skalieren nach Höhe und Schutz (Gras am Boden weniger, Waldboden
fast nichts – dafür bietet sich die Niederschlagskarte an, D-W5). `Sky` besitzt das Feld (`Sky::wind()`).
Erste Nutzer: Regenschlieren kippen mit der örtlichen Bö, Flocken werden von ihr seitlich versetzt.
Prüfen: Debug-Ansicht 8 (Farbton = Drehung gegen den Mittelwind, Helligkeit = Stärke), Befehl `wind [x z]`.
Parameter: `assets/atmosphere.json` → `wind`.
Nächste Schritte (vereinbart, Status-Issue #1): Wetter baut eine Interaktionskarte (Spieler/NPCs drücken Pflanzen
weg), Rendering biegt Pflanzen-Voxel (Raymarcher bzw. Vegetations-Instanzen) nach Wind + Interaktion.

## D-C1 – Kreaturen: Hybrid-ECS, eine Bewegungsphysik für Spieler und Tiere
Tiere sind EnTT-Entitäten (D7) mit eigenen Komponenten (`game/creatures/Creature.hpp`). Die Bewegungsphysik ist von
der Spielersteuerung getrennt: `Locomotion` (Wunschgeschwindigkeit, Sprung, Modus Gehen/Fliegen/Noclip/Kinematisch,
`engine/physics/Locomotion.*`) wird vom Spieler (`PlayerSystem::control`) oder vom Tierverhalten geschrieben;
`updateMovement` (`game/Movement.*`) führt für alle Entitäten mit `Transform` + `CharacterBody` + `Locomotion` denselben
Schritt aus (Schwerkraft, Schwimmen, Stufen, `CharacterController`). `PlayerSystem::update` bleibt als Kurzform
(Steuerung + Schritt) für die Headless-Tests. Was die Physik schlecht kann (Flug, kleine Sprünge auf 10-cm-Stufen,
Klettern am Stamm, ferne Tiere ohne geladene Chunks), bewegen die Kreatursysteme kinematisch (`Locomotion::Kinematic`).
Nur der Nahbereich von D10 existiert (volle Entitäten); Zellen werden deterministisch aus (Seed, Zelle, Art) besetzt,
damit Gruppen- und Populationsstufen später dieselben Tiere „nachziehen“ können.

## D-C2 – Kreaturmodelle: gebackene Varianten aus Teilen, eigene Voxelgröße und Palette
Analog zu D9 werden je Art beim Start Varianten gebacken (Geschlecht, Alter, Einzelmerkmale wie Größe, Statur,
Fellfarbe, Geweihstufe, Flecken, Ohrpinsel, Schallblasen), deterministisch aus dem Welt-Seed (FNV-Hash der Art-ID,
nicht `std::hash`, damit alle Compiler dieselben Tiere bauen). Ein Modell besteht aus starren Teilen (Rumpf, Kopf,
Beine, Flügel, Schwanz …) mit Drehpunkt und Elternteil; Posen sind Funktionen des Animationszustands je Körperbau
(`computePose`). Tiere sind viel kleiner als das 10-cm-Weltgitter (Frosch 7 cm), daher hat jede Art eine eigene
Modell-Voxelgröße (Reh 2,5 cm, Eichhörnchen 8 mm, Rotkehlchen 6 mm, Frosch 5 mm) und eine eigene Farbpalette
(Voxelwert = Palettenindex) statt Einträgen in `materials.json`. Dünne Teile werden mindestens einen Voxel dick
gerastert. Gezeichnet werden die Teile als Voxel-Instanzen (D-R3): Die Palettenfarben werden beim Laden der Assets
als Materialien angehängt (deterministisch, vor dem GPU-Upload der Materialtabelle), Teile beim ersten Gebrauch
registriert; ein ImGui-Platzhalter bleibt zur Fehlersuche. Formen in Metern im Code
(`CreatureModels.cpp`), Farben und Größenbereiche in `creatures.json` → `appearance`.

## D-C3 – Verhalten als datengetriebene Utility-AI
Je Art eine Liste von Aktionen mit Typ, Gewicht, Dauer und Bewertungskurven (stückweise linear) über normierte
Eingaben (Gefahr, Alarm, Bedürfnisse, Tageslicht, Regen, Temperatur, Wasser, Baum, Gruppe, Geschlecht, Laune,
Uhrzeit) in `assets/creatures.json`. Punkte = Gewicht × Produkt der Kurven; die laufende Aktion wird bevorzugt,
bis ihre Dauer abläuft, beendete Aktionen haben kurz eine Abklingzeit (Flucht und Sichern nie), Gefahr unterbricht
sofort. Begründung: wenige Aktionstypen in C++ (je Fortbewegungsart umgesetzt), viele Arten, die sich nur in Zahlen
und Kurven unterscheiden – live einstellbar über `creature reload`, ohne Rebuild. Zustandsautomaten stecken nur innerhalb
einer Aktion (z. B. Kletterer: zum Stamm → hinauf → festhalten → hinab).

## D-C4 – Wahrnehmung und Gefahr
Gefahr = Abstand zum Spieler gegen Warn- und Fluchtdistanz der Art, skaliert mit Lärm (Gangart), Licht
(`nightVision`) und Deckung (Sichtstrahl; verdeckt nur gehört). Alarm ist eine abklingende Erinnerung und steckt die
Gruppe an; fliehende Tiere ziehen ihre Gruppe mit (`groupAlarm`). Wahrnehmung 5 Hz, Entscheidungen 3 Hz, beide je Tier
zeitlich gestreut; Kosten mit ~40 Tieren im Wald ≈ 0,2 ms je Frame (Headless-Test).

## D-S6 – Ton folgt dem Windfeld, nassem Boden und dem Blitzort
Statt eigener Böen nutzt der Ton das Windfeld der Wetter-Sitzung (D-W7): `game/WeatherEnvironment` meldet den Wind am
abgefragten Ort (`localWind`), `CauseContext::environmentAt` erlaubt Abfragen an anderen Orten. So hört man eine Bö
im Takt des sichtbaren Grases und läuft sie durch den Wald (jede Laubquelle fragt den Wind an ihrem Ort ab). Nässe und
Schneedecke (D-W5) gelten für Schritte nur, wo der Boden frei unter dem Himmel liegt: ein Strahl nach oben je Frame
beim Gehen, dieselbe Regel wie die Niederschlagskarte des Bildes (Laub und Dächer schützen). Der Donner kommt aus der
Richtung des Einschlags (D-W6) und wird vom Gelände dazwischen verdeckt.

## D-C5 – Pfadfindung: Nav-Kacheln aus den Voxeln, A* je Tier
Das 10-cm-Gitter ist für A* zu fein. `engine/ai/NavGrid` legt ein 2,5D-Gitter aus 0,5-m-Zellen in 16-m-Kacheln an,
gebaut bei Bedarf aus den geladenen Ebene-0-Voxeln (nur Hauptthread, `World` ist dort nicht threadsicher; Budget 3 ms je
Frame, eine Kachel ≈ 2 ms durch Lesen über den zuletzt benutzten Chunk statt `World::voxel` je Voxel). Je Zelle:
Bodenhöhe unter der Mitte (erster fester Voxel von oben; Laub und Stämme – Materialgruppen `trunk`/`foliage` aus
`creatures.json` – sind nie Boden, sondern Hindernis, damit Baumkronen keine Böden werden), freie Höhe darüber (Mitte und
vier Seitenproben ab 0,3 m, so zählen Stämme und Mauern, Hänge nicht) und Wasser. Kacheln merken ihre Bezugshöhe
(Anfrage > 6 m daneben baut neu) und verfallen nach 45 s (Bearbeitungen, Streaming).
A* (8 Nachbarn, keine abgeschnittenen Ecken, Kosten = Weg + Steigung × `stepCost` + Wasserzuschlag) mit Grenzen je Tier
(`NavAgent`: Höhe, Stufe/Sprung, Fallhöhe, Wasser meiden), Suchfenster höchstens 64 m um den Start, Knotenlimit 8000.
Unerreichbare Ziele liefern den Weg zur nächstgelegenen erreichbaren Zelle („teilweise“). Danach Glättung durch
Sichtlinien über das Gitter. Läufer planen ab 2,5 m Zielabstand, höchstens 3 Anfragen je Frame (sonst direkt steuern
wie zuvor); neu geplant wird, wenn das Ziel um > 1,5 m wandert, nach 6 s oder wenn die Vorausprobe ein Hindernis findet,
das das Gitter nicht kennt. Gemessen (Headless-Test, Wald am Teich, Spieler läuft auf Rehe zu): Suche ≈ 1,3 ms im Mittel.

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

## D-C6 – Kleine Tiere in eigener Nahzone, Sitzplatzhöhe je Vogelart
Grillen sind zu zahlreich für die normale Spawn-Ebene (70 m Radius). Arten mit `spawnRadius` (m) bilden eine eigene
Ebene: Zellen werden nur bis zu diesem Abstand besetzt und ab dem 1,4-Fachen geräumt; so entsteht der Chor um den
Spieler aus echten Verursachern (D-S2), ohne die Obergrenze zu sprengen. Grillen nutzen Körperbau und Posen der Frösche
(Hüpfer), der Waldkauz die des Vogels mit eigener Gestalt (Gesichtsschleier, Farbformen) und angepassten Posen
(Flügel am aufrechten Körper nach unten). `perchHeight` legt fest, in welcher Höhe ein Vogel Sitzplätze sucht.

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

## D-R4 – Gras im Wind: Biegung im Raymarcher
Wind kommt aus dem gemeinsamen Windfeld (D-W7, `windAt`). Erster Schritt der vereinbarten Aufteilung (Status-Issue #1):
niedrige Pflanzen biegen sich direkt beim Raymarching, ohne Instanzierung.
* **Modell**: Pflanzenvoxel (Materialien mit `sway` > 0 in `materials.json`; Gras, Blumen, Farn, Schilf, Seggen)
  werden waagerecht um ganze Voxel verschoben. Die Biegung wächst mit dem Quadrat der Höhe über dem Pflanzenfuß
  (Zahl der biegsamen Voxel darunter) und der örtlichen Windgeschwindigkeit, dazu ein Wogen je 0,4-m-Spalte:
  `bend = sway · Stärke · h² · |Wind| · (lean + flutter · sin(…))`, auf höchstens `SWAY_MAX_SHIFT` = 2 Voxel gerundet.
  Ganze Voxel halten den Voxel-Stil (die Halme scheren stufig). Unterste zwei Voxel bleiben fest.
* **Nur Primärstrahlen in Ebene 0, bis `renderer.windSway.range` (40 m)**: Ein angezeigtes Voxel v zeigt sich selbst,
  wenn es nicht wandert, sonst das Pflanzenvoxel q = v − s aus Gegenwindrichtung, dessen eigene Verschiebung s auf v
  führt. Starre Voxel wandern nie und verdecken hineingebogene. Farbe/Muster bleiben am Ursprungsvoxel (`Hit.shift`).
  Schatten-, AO- und Abprallstrahlen sehen das ungebogene Feld; sie ignorieren das Pflanzenvoxel, in dem sie starten
  (sonst stecken Strahlen gebogener Halme in ungebogenen und werden schwarz).
* **Daten (GpuWorld)**: Bricks mit biegsamen Pflanzen tragen `BRICK_SWAY` (Bit 30 des Brick-Eintrags); in ihnen
  enthält jedes Voxelwort Material (12 Bit) | Zahl der biegsamen Voxel darunter (4 Bit), beim Hochladen aus der
  Chunk-Spalte gezählt – der Shader braucht dafür keine Suche. Bricks mit Material-IDs ≥ 4096 werden nicht markiert
  (biegen sich dann nicht). Eine zweite Belegungsmaske je Brick (Binding 25) enthält die Zellen mit Voxeln, die sich
  bewegen können (≥ 2 biegsame Voxel darunter).
* **Kosten**: Beim Betreten eines Gras-Bricks wird die Belegung einmal pro Brick erweitert – eigene Belegung plus die
  beweglichen Zellen des Bricks und seiner Gegenwind-Nachbarn, um 0–1 Zellen windabwärts verschoben (Bitschiebungen) –,
  so bleiben leere Zellen übersprungen. Messung (lavapipe, Dorf bei Sturm, Gras füllt das halbe Bild, abwechselnd):
  erste Fassung ohne Überspringen +65–75 % Raymarching; Zerlegung zeigte, dass fast alles aus den nicht mehr
  übersprungenen Zellen kam, nicht aus der Voxellogik oder der Windabfrage. Mit Höhe im Voxelwort, beweglichen Zellen
  und 2 statt 3 Voxeln Höchstausschlag ≈ +7–10 % Raymarching. Geometrie mit erweiterter Maske = ohne Überspringen
  (Normalenansicht, abgesehen von Wolkenpixeln).
* Einstellungen `settings.json` → `renderer.windSway` (`strength` 0 = aus, `range`, `lean`, `flutter`), Konsole
  `renderer.windSway.*`; `renderer.windSway.time` setzt eine feste Animationszeit für Aufnahmen.
Grenzen: Schatten folgen den Halmen nicht; Halmspitzen, die in einen Brick ohne biegsame Pflanzen gebogen würden
(Wiesenrand), werden abgeschnitten; Licht-History wird an wandernden Voxeln verworfen (leichtes Rauschen an
Halmspitzen bei Böen). Sträucher, Laub und Wegdrücken (Interaktionskarte, Wetter) folgen mit Vegetations-Instanzen.

## D-W8 – Interaktionskarte: Körper drücken Pflanzen weg
Damit Gras und Sträucher beim Durchlaufen ausweichen, führt der Wetterbereich eine kleine Karte um die Kamera
(`shaders/interaction.comp`, Binding 26, `rgba16f`, 256 × 256 Texel à 0,25 m = 64 m), in Weltkoordinaten verankert und
toroidal adressiert wie die Niederschlagskarte. Ein Compute-Durchgang je Bild (Zeitslot „sky“) für alle Texel:
neu ins Fenster gekommene werden gelöscht, alles federt zurück (`recover` 0,8 s, Niedertreten `flattenRecover` 5 s),
dann ziehen bis zu 16 Körper die Texel in Reichweite (bis 1,6 × Radius) zu „nach außen gedrückt, in Laufrichtung
geneigt“ (`push`, `lean`) und treten sie nieder (`flattenRate`, beim Durchgehen schneller).
Inhalt: xy = seitliche Auslenkung der Spitze einer voll hohen Pflanze (m, x/z), z = niedergetreten 0..1.
Lesen mit `interactionAt(worldM)` (`weather.glsl`, bilinear, außerhalb 0). Rendering addiert xy zur Windbiegung
(D-R4) und legt Pflanzen nach z flach; die Biegung selbst ist Rendering-Sache.
Körper: `Game` meldet je Bild alle `CharacterBody` am Boden (Spieler, Tiere) mit 1,2 × halber Breite als Radius
(`Sky::setPushers`, die 16 nächsten); fliegende Körper drücken nichts. Parameter `assets/atmosphere.json` →
`interaction`. Prüfen: Debug-Ansicht 8 (grün = weggedrückt, weiß = niedergetreten), `wind` nennt die Zahl der Körper.
Unterschied zur Schneedecke: Niedertreten verändert keine Voxel; Spuren im Schnee wären ein eigener Schritt.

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


## D-R5 – Pflanzen weichen Körpern aus (Interaktionskarte in der Grasbiegung)
Die Interaktionskarte der Wetter-Sitzung (D-W8, `interactionAt`: xy Auslenkung, z niedergetreten) geht in die
Biegung aus D-R4 ein:
* **Wegdrücken**: Verschiebung = Wind (∝ h²) + Karte × min((h / 0,3 m)², 1) – kurzes Gras weicht so weit wie hohes
  (zuerst ∝ (h / 0,6 m)²: Gras von 0,2–0,4 m bewegte sich wegen der Rundung auf ganze Voxel gar nicht). Die Richtung
  ist je angezeigtem Voxel die der Summe aus Wind und Karte; Kandidaten und eigene Verschiebung werden auf diese
  Richtung projiziert, damit Suche und Verschiebung zusammenpassen. Höchstens 2 Voxel wie beim Wind.
* **Niedertreten**: Von einer niedergetretenen Pflanze bleiben nur die untersten `mix(16, 2, z)` Voxel sichtbar
  (Voxel liegen nicht um, der Halm wirkt platt).
* **Kosten**: Die Karte wird nur gelesen, wo beim Betreten eines Gras-Bricks einer der höchstens 16 drückenden
  Körper ≤ 10 m entfernt ist und 9 Stichproben um den Brick einen Ausschlag zeigen; dort wird die Belegung in alle
  Richtungen erweitert (Wegdrücken geht in jede Richtung). Messung Dorf bei Sturm (Spieler als Körper): kein
  messbarer Unterschied zu ohne Wegdrücken.
Prüfen: Debug-Ansicht 8 zeigt die Karte; in der Ich-Perspektive liegt der eigene Druckbereich (≈ 0,6 m um die Füße)
fast ganz unter dem Bildrand – sichtbar wird es vor allem bei Tieren (`creature spawn roe_deer 6`). Mechanik mit
erzwungener Karte (0,3 m bzw. voll niedergetreten) im Bild geprüft.

## D-C7 – Schritte aus dem Gangzyklus; Vierbeiner teilen Teile und Posen
Tierschritte entstehen dort, wo die Animation einen Fuß aufsetzt: Die Gangphase (`AnimState::phase`) wird in
`steps.perCycle` Fußaufsätze geteilt; jeder neue Aufsatz spielt den Schrittklang der Akustik-Kategorie des Bodens
(`materials.json` → `acoustic`, wie `PlayerAudio`) und das Rascheln von Pflanzen an den Beinen, lauter im Galopp,
leiser und höher bei Jungtieren. Abgespielt direkt über das Audiosystem (wie die Spielerschritte), nicht über den
`SoundEmitter`, damit Rufe und Schritte sich nicht gegenseitig verdrängen. Wildschwein und Fuchs nutzen die Teile
(Rumpf, Kopf, vier Beine) und Posen des Rehs; Höhen in den Posen skalieren mit der Rumpfhöhe des Modells, so passen
Liegen und Galopp auch für kurzbeinige Tiere. Eigene Gestalt je Art im Generator (Keiler mit Hauern, gestreifte
Frischlinge, Fuchs mit Schwanz als eigenem Teil, schwarzen Strümpfen, weißer Schwanzspitze).

## D-W9 – Wettersimulation: Jahreszeiten, Wetterlagen, Boden mit Gedächtnis
`WeatherSim` (`engine/world/WeatherSim.*`) erzeugt den `AtmosphereState`, dem `WeatherController` folgt, wenn seine
Quelle `Simulation` ist (im Spiel Standard; Skripte, Szenen und Screenshots nutzen weiter den Tagesablauf, damit
Vergleichsbilder stabil bleiben, außer `--weather sim`).
* **Zeit** = Spielzeit in Stunden (`Tag × 24 + Stunde`); der Controller zählt die Tage (Stundenumbruch).
  Das Jahr hat `daysPerYear` Tage (40), Phase 0 = Mittwinter.
* **Wetterlagen** (`weather.json` → `simulation.regimes`): je Lage eine Voreinstellung, Gewichte je Jahreszeit,
  Dauer, Temperatur- und Feuchteverschiebung, Schauerneigung, erlaubte Jahreszeit-Temperatur. Die Folge ist eine reine
  Funktion von Seed und Zeit (ab Tag 0 erzeugt), dieselbe Stunde hat also immer dasselbe Wetter. Übergang über
  `transitionHours` (Frontdurchgang).
* **Klima**: Temperatur = Jahresmittel + Jahresgang + Tagesgang (unter Wolken gedämpft) + Lage; Abkühlung mit der
  Höhe spielerisch verstärkt (0,03 °C/m statt 0,0065), damit die Hügel sie zeigen. Feuchte = Lage + Tagesgang.
  Niederschlag fällt unter ~0,5 °C als Schnee, darüber als Regen (Gewitter nur bei Regen). Morgennebel bei hoher
  Feuchte und Windstille.
* **Boden mit Gedächtnis** (integriert): Nässe steigt mit Regen und Schmelzwasser, trocknet nach Temperatur, Wind,
  Feuchte und Bewölkung; Schneedecke wächst mit Schneefall und taut über 0 °C (schneller im Regen). Die Frostgrenze
  der letzten Tage (`memoryHours`) ist die **Schneegrenze**; darüber fällt jeder Niederschlag als Schnee
  (`snowLineCover`, schwindet langsam). Der Shader deckt Oberflächen über der Schneegrenze entsprechend ein
  (`A.climate`). Nach Zeitsprüngen wird der Boden über die vorangehenden Tage neu eingeschwungen.
* Neue Felder im `AtmosphereState`: `temperature` (Meereshöhe), `lapseRate`, `humidity`, `snowLine`,
  `snowLineCover`; Voreinstellungen haben passende Temperaturen. Der Ton bekommt die Temperatur am Hörer.
* Werkzeuge: `--weather-test <tage> [--weather-day n] [--pos x,alt,z]` (ohne GPU, eine Zeile je Tag), Befehl
  `weather [sim|schedule|<voreinstellung>|day n]`, F1 „Simulation“ mit Tag, Jahreszeit, Lage, Temperatur, Boden.
Grenzen: Das Wetter ist überall gleich (keine Fronten, die über die Karte ziehen), die Sonnenbahn hängt nicht von der
Jahreszeit ab, Biome haben kein eigenes Klima.

## D-C8 – Suhlen: Schlamm aus den Bodenflags des Generators, Bedarf als eigenes Bedürfnis
Wildschweine finden Suhlen über `WorldGenerator::surfaceAt().ground` (Schlamm 64, nasser Kern 128, D-G-Bodenflags)
statt über Voxel: rein, threadsicher, ohne geladene Chunks und gleich für alle Rotten. Gesucht wird einmal je Rotte
(Heimatpunkt des Anführers, Ergebnis je 16-m-Zelle im Speicher), damit Bache und Frischlinge dieselbe Suhle nutzen.
Das Suhlen ist eine eigene Aktion `wallow` mit eigenem Bedürfnis `wallowNeed` (steigt langsam, fällt beim Liegen im
Schlamm schnell) und der Eingabe `nearMud`; Temperatur und Regen gewichten über Kurven in `creatures.json`. Ohne
erreichbare Suhle (Teilpfad endet weiter als 4 m entfernt) vergisst das Tier sie, statt am Hindernis zu hängen.
Gruppenansteckung der Flucht nur noch von Tieren, die die Gefahr selbst wahrnehmen (`Perception::sensed`) – vorher
hielt sich eine Rotte mit `groupAlarm` 0,9 gegenseitig dauerhaft auf der Flucht.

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

## D-W10 – Schneehöhe und Spuren im Schnee
Die Simulation (D-W9) führt eine **Schneehöhe in Metern** (`AtmosphereState::snowDepth`): Neuschnee mit
`snowDepthRate` (3 cm/h bei vollem Schneefall), Setzen über `settleHours`, Tauen je Grad und Stunde; die
Bedeckung `snowCover` folgt der Höhe (wenige Zentimeter schließen sie). Dauerschnee wird so dick.
**Spuren**: Körper am Boden drücken den Schnee bis auf einen verdichteten Rest (`compaction` 25 %) zusammen und werfen
daneben einen Rand auf (`rim`), Neuschnee füllt die Spuren wieder, Tauen senkt sie mit. Gespeichert im freien Kanal w
der Interaktionskarte (D-W8, gleiche Texel, gleiches Fenster, kein neues Binding), dieselbe Regel läuft als
CPU-Zwilling in `Sky` (`snowDepthAt`, `snowTrackAt`) für die Physik. Leser im Shader: `snowDepthAt(worldM)` (Höhe
nach Spuren, mit Überdachung aus der Niederschlagskarte) und `snowTrackAt`.
**Einsinken**: Der Schnee liegt *über* dem Voxelboden, Körper stehen auf dem Boden – sobald der Renderer den Schnee
als Höhenfeld zeichnet (Rendering, nächster Schritt), stecken Beine so tief im Schnee, wie er hoch ist, und Spuren
sind echte Rinnen. Bis dahin schattiert `weatherAlbedo` Spuren dunkler/bläulicher, Ränder heller; bei dünnem Schnee
scheint der Boden durch. Tiefer, unberührter Schnee bremst (`Locomotion::groundSpeed`, bis 0,45 bei Kniehöhe,
kleinere Körper stärker), in der eigenen Spur geht es leichter.
Grenzen: Spuren verschwinden, wenn sie das 64-m-Fenster verlassen; die Physik kennt keine Dächer (Schnee unter
Dächern bremst, wird aber nicht gezeichnet); einzelne Fußabdrücke statt einer Rinne bräuchten den Schrittzyklus (D-C7).

## D-W11 – Regenringe und Spritzer aus einem gemeinsamen Tropfenraster
Tropfen treffen auf einem Weltraster (`precipitation.ripples.cell`, 0,3 m) auf, zwei unabhängige je Zelle; jeder
wiederholt sich mit eigener Periode an einer neuen Stelle, stärkerer Regen verkürzt die Pause (`rainDrop` in
`weather.glsl`). Daraus entstehen beide Effekte, ohne Zustand und ohne neues Binding:
**Ringe**: Wellenpaket, das mit `speed` nach außen läuft und in `life` vergeht; der Pixel prüft die 3 × 3 Nachbarzellen
(der Radius am Lebensende bleibt deshalb unter einer Zelle, `Sky` begrenzt `speed`). Ergebnis ist eine geneigte
Normale (`rainRippleNormal`) für Spiegelung, Fresnel und Glanzpunkt von Wasserflächen (Wasserzweig in `raymarch.comp`)
und Pfützen (`weatherReflection`, gewichtet mit dem Pfützenanteil). Ringe feiner als ein Pixel blenden aus statt zu
flimmern. Unter gleichmäßig grauem Himmel sieht der gespiegelte Strahl überall dasselbe – die Ringflanken bekommen
daher einen schwachen Glanz aus dem ganzen Himmel (`rainRippleSheen`). Alles Direktanteil (nicht akkumuliert).
**Spritzer**: kleine Krone am Auftreffpunkt für `splash.duration` s, auf allen nach oben offenen Flächen bis
`splash.range` m, gezeichnet nach dem TAA zusammen mit den Regenpartikeln (zu kurzlebig für den zeitlichen Filter);
Ort aus G-Buffer-Position und Normale. Beides nur, wo Regen hinkommt (`precipExposure`), skaliert mit der Intensität.
Uniforms: `Atmosphere.ripples`, `Atmosphere.splash` (am Ende angehängt). In Skripten/Screenshots ist die Zeit fest
(`render.animTime 0`), die Ringe stehen dann still.

## D-W12 – Volumetrische Wolken in einer Richtungskarte um die Kamera
Statt der flachen Wolkenschicht marschiert `clouds.comp` die Wolkenschicht (Kugelschalen Basis/Oberkante, also
richtige Entfernung am Horizont) für jede Richtung der oberen Halbkugel in eine **Richtungskarte** (`cloudMap`,
Binding 27, 1536 × 384 rgba16f: Licht vormultipliziert + Deckung; u = Azimut, v = √Höhe für mehr Texel am Horizont).
Wolken sind Kilometer entfernt, eine Karte je Richtung gilt deshalb für das ganze Bild und für **alle** Strahlen, die
den Himmel sehen (Primärstrahl, Wasser- und Pfützenspiegelung, indirekte Strahlen) – ein bildschirmbezogener Pass
hätte Spiegelungen und Abprall nicht bedient. Je Bild wird 1/16 der Texel neu berechnet (je 4×4-Block einer, verstreute
Reihenfolge), mit Zufallsversatz der Proben (Goldener-Schnitt-Folge je Texel) und Überblendung (`blend`); nach einem
Sprung der Kamera (> 300 m) ersetzen 16 Bilder die Karte. Gelesen wird mit vier bilinearen Abgriffen (Zelt über zwei
Texel), das verdeckt das Restrauschen.
**Dichte**: die bisherige Bedeckungskarte (`cloudCoverage`, gleiche Wetterfelder) mit breiterem Kumulus-Rand, darüber
ein Höhenprofil – Kumulus wachsen dort höher, wo die Bedeckung groß ist (flache Basis, gerundete Kuppeln), Stratus
bilden eine Decke im unteren Teil, deren Dicke großflächig schwankt –, 3D-Rauschen (`billowSize`) frisst Ballen hinein,
eine Detail-Oktave franst die Ränder aus; eine kurze Rampe gibt klare Kanten. **Licht**: wenige Proben zur Sonne (bzw.
zum Mond), drei Mehrfachstreu-Oktaven mit abnehmender Auslöschung und breiterer Phase (Wrenninge/Hillaire), Himmel von
oben, etwas Bodenlicht von unten; Entfernungsdunst wie zuvor. Schritte höchstens 90 m (streifende Strahlen nehmen mehr),
leere Strecken mit doppelten Schritten. Blitze leuchten beim Lesen der Karte (sie ändern sich schneller als die Karte).
Wolkenschatten am Boden nutzen dieselbe verbreiterte Bedeckung. Kosten: eigener Zeitschlitz „Wolken“.
In Skripten/Screenshots stehen Wolken- und Nebeldrift still (wie `render.animTime 0`), sonst zeigen Texel
unterschiedlichen Alters versetzte Wolken. Grenzen: über der Wolkenbasis gilt die flache Schicht (keine Wolken von
oben). **Nachtrag**: Die Karte liegt doppelt vor (Ping-Pong, Binding 27 als Feld aus 2 Bildern); `clouds_advect.comp`
trägt jedes Bild die ganze alte Karte in die neue und verschiebt sie dabei um Drift und Kamerabewegung
(`Atmosphere.cloudMotion`, Tiefe auf Höhe `cloudPlane`, Catmull-Rom auf die 2×2-Nachbarn begrenzt, damit das
wiederholte Umtasten nicht verwischt). Texel unterschiedlichen Alters zeigen ziehende Wolken so am selben Ort; vorher
entstand bei niedriger Bildrate ein Punktmuster. Rest: Wolken weit über oder unter `cloudPlane` wandern zwischen zwei
Auffrischungen leicht falsch (bei 60 Bildern/s weit unter einem Texel).
`clouds.steps 0` bzw. `cloudVolume.steps 0` schaltet zurück auf die flache Schicht.
Dazu: jedes Wetterfeld ist Konsolenvariable `weather.<feld>` (manuelles Wetter, sofort, ohne Überblendung).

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

## D-R6 – Schnee als Höhenfeld über den Voxel-Oberseiten
Wunsch des Nutzers und der Wetter-Sitzung (D-W10): Spuren sollen echte Rinnen sein, Beine im Schnee stecken. Bisher
färbte `weatherAlbedo` die Oberseiten nur weiß. Jetzt liegt der Schnee als eigene Geometrie über dem Boden, ohne die
Voxeldaten zu ändern (der Schnee wächst, taut und wird jedes Bild von Körpern verformt):
* **Säulen statt Voxel**: je Ebene-0-Spalte (0,1 m) eine Schneesäule vom Boden bis Boden + Schneehöhe, Oberseite
  stufenlos. Seiten- und Oberflächen haben Achsennormalen, ein Treffer wird zu einem gewöhnlichen `Hit` (Ebene 0,
  Material `snow`) – G-Buffer, indirekter Pass, Temporal-Pass und TAA brauchen nichts Neues.
* **Boden** (Binding 28, 1024² Spalten um die Kamera, toroidal, bleibt erhalten): Oberseite des ersten festen
  Nicht-Pflanzen-Voxels von oben (Dach, Krone, Fels, Boden); Gras und Laubstreu werden übersprungen (der Schnee
  begräbt sie, Halmspitzen schauen heraus), Wasser trägt keinen Schnee. Neue Spalten in 4 Bildern, bekannte alle 64
  Bilder neu (Edits, nachgeladene Chunks). Nur eine Schicht je Spalte: unter Kronen und Dächern bleibt der Schnee
  schattiert wie bisher (dort fällt ohnehin wenig).
* **Oberfläche** je Bild (`snow_surface.comp`, Binding 29): Boden + `A.snow.x` × `precipExposure` − Spur (bilinear
  zwischen den 0,25-m-Texeln der Interaktionskarte, Rampen statt Blöcke) × `snowPattern` (fleckig bei dünner Decke),
  am Kartenrand über `renderer.snowRelief.fade` Spalten ausgeblendet; dahinter bleibt der schattierte Schnee.
* **Schnitt im Primärstrahl** (`snowTrace`, snow.glsl): Maxima je 8² und 64² Spalten und über die ganze Karte
  (Binding 30, `snow_max.comp`); Strahlen über dem höchsten Schnee steigen sofort aus, sonst hierarchisch Zellen
  überspringen, solange der Strahl über ihrem höchsten Schnee bleibt, und erst nach Verlassen der gröberen Zelle
  wieder aufsteigen. Liegt der Schneetreffer vor dem Voxeltreffer, gewinnt er; Instanzen werden nur bis dorthin
  gesucht (Beine verschwinden im Schnee). Schnee-Schattierung: Albedo `snowAlbedo`, eingedrückter Schnee bläulich
  wie bisher (`snowTrackAt`).
* **Kosten** nur bei Schnee (`A.snow.x` > 4 mm), sonst laufen die Pässe nicht. lavapipe, Dorf bei `snow` (0,25 m),
  640×360, abwechselnd: Zeitslot „sky“ 16,8 → 35,6 ms (Oberflächenpass über 1 Mio. Spalten; Bodenstrahlen alle 16
  statt 64 Bilder kosteten weitere 3 ms), Raymarch 86,7 → 96,6 ms, gesamt +15 %. Auf echter GPU noch zu messen.
Umschaltbar: `renderer.snowRelief.strength` (0 = nur schattiert), Debug-Ansicht 8 zeigt Spuren blau, Ränder gelb.
Grenzen: Schatten- und Abprallstrahlen sehen den Schnee nicht (Spurwände werfen keinen Schatten, ihre Seiten sind
nur über die Normale dunkler); Spuren so grob wie die Interaktionskarte (0,25 m) – schmale Rehspuren werden
lückenhaft; Fernbereich ohne Relief (Kartenrand ~51 m bei 0,1-m-Voxeln).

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

## D-W13 – Fronten ziehen über die Karte
Die Wettersimulation (D-W9) hat eine einzige Zeitachse der Wetterlagen. Damit Wetter einen Ort hat, wird diese Achse
**verschoben**: An der Stelle x gilt die Wetterlage zur Zeit t − (x · u)/v (u Zugrichtung, v Zuggeschwindigkeit,
`weather.json` → `simulation.fronts`). Eine Front erreicht Orte stromab also später, ganz ohne zusätzlichen Zustand –
das Wetter bleibt eine reine Funktion von Ort und Zeit. Tages- und Jahresgang (Temperatur, Feuchte, Sonnenstand)
bleiben ortsfest. Der Bodenzustand (Nässe, Schnee) wird am Spieler integriert, mit dessen Verschiebung.
Damit man eine Front **kommen sieht**, berechnet `WeatherController::frontProfile` je Bild 64 Proben im Abstand 1 km
entlang der Zugrichtung um den Spieler (Bedeckung, Dichte, Kumulus/Stratus, Zirren, Niederschlag): die Simulation an
der jeweiligen Stelle, relativ zum Spieler (am Spieler gilt exakt der überblendete Zustand). `Sky` lädt das Profil in
den Atmosphären-Block (`frontAxis`, `frontOrigin`, `frontClouds[64]`, `frontMore[64]`), und alle Wolkenleser
(`cloudCoverage`, Volumenwolken, flache Schicht, Zirren, Wolkenschatten) nehmen Bedeckung, Dichte und Wolkentyp vom
Ort statt aus dem globalen Zustand. Außerhalb der Simulation (Voreinstellung, Tagesablauf, Regler – also Skripte und
Regressionsbilder) ist das Profil überall der lokale Zustand, nichts ändert sich.
Prüfen: `--weather-test` nennt je Tag den ersten Niederschlag 30 km stromauf/hier/stromab und den größten
Bedeckungsunterschied; `weather` druckt das Profil; `front test <km>` legt eine Regenfront mit scharfer Kante in
<km> stromauf (unabhängig von der Wetterquelle). Grenzen: Niederschlag selbst (Partikel, Nässe) ist lokal – entfernte
Regenschleier unter der Front fehlen noch; ein Wetterlagen-Übergang ist transitionHours × speedKmh breit (Standard
90 km, eher Warm- als Kaltfront).

## D-W14 – Sonnenbahn nach Breitengrad und Jahreszeit
Sonne und Mond laufen nicht mehr auf einer festen Bahn (Aufgang 6 Uhr, Untergang 18 Uhr), sondern nach der
Himmelsmechanik: Deklination aus der Jahresphase (Achsneigung 23,44°, tiefste Sonne zur Wintermitte), Stundenwinkel aus
der Uhrzeit, Breitengrad aus `atmosphere.json` → `sunPath` (Standard 50°; setzt auch die Höhe des Himmelspols für die
Sterne). Mittags steht die Sonne im Süden (+z). Bei 50° ergibt das im Winter 8–16 Uhr Tag und 17° Mittagshöhe, im
Sommer 4–20 Uhr und 63°. Der Mond hängt um seine Phase hinterher und steht auf der Ekliptik eine halbe Phase weiter:
Vollmond im Winter hoch, im Sommer tief.
Die Jahreszeit kommt aus dem Kalender der Wettersimulation (`WeatherSim::yearPhase`, 40 Tage je Jahr), auch wenn die
Simulation das Wetter gerade nicht steuert; Sonne, Temperatur und Schnee passen so zusammen. Alles, was Tag und Nacht
aus der Sonnenhöhe ableitet (Licht, Himmel, Sterne, Tiere über `SkyLight::day`), folgt von selbst. Feste Uhrzeiten
bleiben: Tagesablauf in `weather.json`, Morgennebel der Simulation (4–10 Uhr). `sunPath.seasons false` = alte Bahn.
Test: `weather` druckt Aufgang, Untergang und Mittagshöhe des Tages (`weather day <n>` wechselt den Tag).

## D-R7 – Schatten und Verdeckung des Schnee-Höhenfelds
D-R6 zeichnete den Schnee nur für Primärstrahlen; Spurwände und Schneekanten warfen keinen Schatten, Spuren wirkten
bei Sonne flach. Jetzt:
* **Sonnenschatten**: Der Sonnenstrahl jedes Treffers (Welt und Instanzen, auch der Abzug der Instanzschatten) prüft
  nach dem Voxelschatten zusätzlich `snowTrace` in derselben gejitterten Richtung, nur auf kurzer Strecke
  (`renderer.snowRelief.shadowRange`, 4 m): Schneekanten, Spurwände und Ränder werfen weiche Schatten auf Schnee,
  Halmspitzen, Steine und Tierbeine. Längere Schatten des Schnees gibt es nicht (der Schnee ist höchstens Kniehoch).
* **Verdeckung** (`snowAO`, nur für Schneetreffer): je 8 Richtungen der steilste Anstieg zu den Nachbarspalten in 1, 2
  und 4 Spalten Abstand als Sinus des Horizontwinkels, gemittelt; multipliziert die Voxel-AO (wirkt so auf das
  indirekte Licht). Spursohlen und der Fuß von Kanten werden dunkler, offener Schnee bleibt 1. 24 Lesezugriffe auf die
  Oberflächenkarte, keine Strahlen.
* Abprallstrahlen sehen den Schnee weiterhin nicht.
Kosten (lavapipe, Dorf bei 25 cm Schnee, klar, 16 Uhr, abwechselnd): Raymarch 153 → 164 ms (+7 %, große Streuung),
gesamt +3 %. Ohne Schnee unverändert (der Test steigt sofort aus). `shadowRange 0` schaltet die Schatten ab.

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

## D-R8 – Leuchtende Voxel auch in gröberen Ebenen direkt abtasten
D-R2 tastete Lampen nur für Treffer in Ebene 0 ab, und die Lichtliste enthielt nur Kästen aus Ebene-0-Chunks. Bei
kleinem Gitter (`headless.json`: Ebene 0 reicht ±19 m, das LOD-Ellipsoid noch weniger) liegen beleuchtete Wände schon
in Ebene 1 oder 2 und bekamen Lampenlicht nur über den zufälligen indirekten Strahl.
* **Liste aus allen Ebenen**: `GpuWorld` baut beim Grid-Upload jeder Ebene deren Kästen (die Records führen sie ohnehin
  je Chunk), in Ebene-0-Voxeln. `lights()` liefert Ebene 0 und je gröbere Ebene die Kästen, die die Box der nächst-
  feineren Ebene nicht berühren (dort zeigt die feinere Ebene dieselbe Lampe; teilweise überlappende Kästen am Rand
  fallen weg und bleiben beim Abprall). Der Renderer wählt wie bisher die 32 mit dem größten Beitrag an der Kamera.
* **Abtastung auf jeder Ebene**: Ein Treffer der Ebene L tastet die Kästen auf das Voxelraster von L vergrößert ab
  (`lightBoxAt`; grobe Lampenvoxel entstehen per Mehrheit aus 2^L feinen und liegen darin) und schickt den
  Schattenstrahl ab Ebene L, wie seinen indirekten Strahl. Ein Voxel der Ebene l gehört zu einem Licht, wenn Material
  und Mittelpunkt im auf l vergrößerten Kasten passen (`voxelOfLight`) – dieselbe Regel nutzen Schattenstrahl und
  Abprall-Ausschluss (`emissionSampledDirectly`), so wird nichts doppelt oder gar nicht gezählt. Ebene 0 unverändert.
Messung (lavapipe, Nacht, 30 m vor der Laterne in Steinbrunn, Wand in Ebene 1/2, 8 Bilder bei stehender Kamera):
zeitliche Standardabweichung Fassade mit Lampen 0,87 → 0,63, Boden an der Laterne 1,39 → 1,32, Wand daneben gleich;
mittlere Helligkeit gleich (13,2/13,1, 26,7/26,8, 22,9/23,0). Kosten: indirekter Pass +18 %, gesamt ≈ +7 % (nachts,
große Streuung); tags fallen die meisten Lichter unter `renderer.lightThreshold` und kosten nichts. `stats` nennt die
Kästen je Ebene.

## D-W15 – Regenschleier unter entfernten Schauern
Regen ist nicht mehr nur lokal (Partikel, Nässe): `applyRainShafts` (atmosphere.glsl, aufgerufen in `composite.comp`
nach dem Dunst) legt zwischen Wolkenbasis und Boden ein Medium, wo das Frontprofil (D-W13) Niederschlag meldet. Regen
fällt dort, wo die Wolken darüber dicht sind (Bedeckung am Punkt, an dem der Tropfen die Wolke verließ – entlang der
Fallrichtung zurück, also mit dem Wind geneigt), in Vorhängen von 1–2 km (Rauschen, zieht mit der Wolkendrift) mit
streifiger Feinstruktur. 8 Proben mit quadratischem Abstand von `precipitation.shafts.start` (600 m, davor zeigen die
Partikel den Regen) bis 30 km bzw. bis zur Szene; Licht = dunkelgraues Deckenlicht (`cloudAmbient`). Ohne Regen im
Profil kostet es nichts (`rainShafts.w`). Kosten unter lavapipe: Composite etwa +25 ms bei Regen im Bild (relativ).
Grenzen: der Schleier liegt vor dem analytischen Dunst statt in ihm; bei Regen am Spieler wird die Ferne ab 600 m
dunkel (starke Sichtminderung, eher Platzregen).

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

## D-R9 – Leuchtende Voxel auch am Abprallpunkt abtasten
Bis D-R8 bekam der Punkt, den der indirekte Strahl trifft, nur Sonne und Eigenleuchten. Lampenlicht, das vom Boden
oder einer Wand zurückgeworfen wird (Unterseite von Dachüberständen, Boden um die Laterne, Hauswand gegenüber),
fehlte ganz – nachts war die Umgebung von Lampen zu dunkel und das Licht dort rein zufällig.
* `bounceRadiance` ruft am Abprallpunkt `emissiveLight` auf (eigener Zufallsstrom, Salz 8/9 statt 4/5; abgetastet
  werden wie am ersten Punkt nur Lichter über der Schwelle `lightHandled`). Der Abprallpunkt hat keinen weiteren
  indirekten Strahl, dieses Licht kam also bisher gar nicht an – es wird nichts doppelt gezählt. Leuchtende
  Abprallpunkte selbst tasten nicht ab. Einheiten wie am ersten Punkt (neben dem Sonnenterm).
* Umschaltbar: `renderer.lightBounce` (`settings.json` → `renderer.lightBounce`), Uniform `U.lights.z`.
Messung (lavapipe, `laterne` um 23 Uhr, 8 Bilder bei stehender Kamera): zeitliche Standardabweichung Haus mit Lampe
0,98 → 0,74, Boden vor dem Haus 1,01 → 0,81, Wand 0,35 → 0,23; Helligkeit dort +3 bis +17 % (das fehlende
zurückgeworfene Lampenlicht). Kosten nachts: indirekter Pass +17 bis +42 % (große Streuung), gesamt +3 bis +17 %; am
Tag fallen die Lichter unter die Schwelle, nur die Auswahl-Schleife läuft.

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

## D-R10 – Wasser in Bewegung: Wasserfälle, Schaum, Gischt
Wunsch der Welt-Sitzung zu D-G13: Der Vorhang (`waterfall`/`waterfall_dark`) und der Schaum (`water_foam`) standen still,
am Fuß fehlte die Gischt.
* **Materialeigenschaft `animate`** (`materials.json`: `fall` | `foam`, Flags `MAT_FALL`/`MAT_FOAM`): `materialAlbedo`
  (trace.glsl, für alle Strahlen) verschiebt bei `fall` helle und dunkle Abschnitte gehashter Länge (0,25–0,6 m) je
  Voxelspalte mit der Fallgeschwindigkeit (`renderer.waterFx.fallSpeed`, 4 m/s, je Spalte ±20 %) nach unten, in ganzen
  Voxeln; die dunklen Strähnen der Welt bleiben als ruhige Struktur. `foam` flackert Voxel für Voxel
  (`foamRate`, 3/s). Zeit wie das Gras (`U.swayTime`, in Skripten fest).
* **Nahe Wasserfälle**: `Game` fragt alle 30 Bilder `WorldGenerator::waterfallsNear` (150 m) ab, der Renderer gibt die 8
  nächsten als Uniforms weiter (`falls`, `fallDirs`, Anzahl in `waterFx.w`; `shaders/waterfx.glsl`).
* **Gischt am Fuß** (`applyFallMist`, nach dem TAA wie die Regenpartikel, ohne Schlieren beim Bewegen): je Fall ein
  Nebelkörper (breit am Fuß, bei hohen Fällen den Vorhang hinauf) mit zwei steigenden Rauschoktaven, 8 Proben auf dem
  Stück des Sichtstrahls im Körper bis zur Szene. **Farbe aus der Umgebung**: Mittel des Bildes vor dem TAA an fünf
  Punkten um Fuß und Vorhang, etwas aufgehellt – so ist die Gischt in der Sonne hell und in einer schattigen Klamm
  dunkel (die erste Fassung mit Sonne + Himmel leuchtete in der Klamm). Dichte `renderer.waterFx.mist` (0 = aus).
* **Aufgewühltes Becken**: Wasseroberflächen bis 0,6 × Breite + 0,5 × Fallhöhe um den Fuß bekommen eine Normale aus zwei
  nach außen treibenden Rauschoktaven (`fallChurnNormal`, raymarch.comp), stärker nah am Fall.
Kosten (lavapipe, 640×360): ohne Wasserfall im Bild nichts; vom Tosbecken aus mit Nebel über dem halben Bild TAA-Pass
5 → 19 ms (gesamt ≈ +5 %). Bewegung geprüft mit zwei Zeitpunkten (`render.animTime 0` / `0.3`), Testszene
`scenes/waterfalls.json`. Grenzen: kein Tröpfchenflug als Partikel; Flüsse und Stromschnellen fließen noch nicht
(dafür bräuchte die GPU die Fließrichtung je Spalte).


## D-W16 – Regenschleier im Regen: neutral und nach Regenstärke
Nachtrag zu D-W15. Regnete es am Spieler, wurde die Ferne ab 600 m dunkel und bräunlich: Das Streulicht des Schleiers
war `cloudAmbient() × 0,3` (mit der Färbung der tiefen Sonne), und Strahlen ohne Treffer laufen 30 km durch den
Schleier, die Ferne nahm also ganz diese Farbe an. Jetzt:
- **Licht** ist neutrales Grau aus der Leuchtdichte von `cloudAmbient()`. Helligkeit zwischen 0,35 (Schauer von einem
  sonnigen Ort aus: dunkle Säule unter einer dicken Zelle) und 0,9 (im Regen unter geschlossener Decke: der Schleier
  geht in den gleich grauen Himmel über). Gewichtet wird mit Bedeckung × Regen am Ort der Kamera.
- **Stärke** wächst mit `rain^1,6` (Sichtweite fällt mit der Regenrate steil: leichter Regen Kilometer, Platzregen
  wenige hundert Meter) und blendet zwischen `shafts.start` und dem Doppelten ein statt hart bei 600 m zu beginnen.
Geprüft mit Vorher/Nachher aus 60 m Höhe (Regen 14 Uhr, 18:20 Uhr, Gewitter) und `front test 3` von einem sonnigen
Ort aus. Keine neuen Parameter oder Bindings; Kosten unverändert (eine Bedeckungsabfrage je Pixel mehr).

## D-R11 – Farbkurven über das Jahr
Rendering-Plan Punkt 1 (`docs/ideas/jahreszeiten-flora.md`): Vegetation färbt sich mit der Jahreszeit.
* **Daten** (`materials.json`): benannte Kurven unter `"seasons"` mit bis zu 4 Stützstellen `[Phase, "#hex" | "base"]`
  (Phase 0 = Mittwinter, 0,5 = Hochsommer, zyklisch, weich überblendet) und optionaler Bezugsfarbe `ref`: Stützfarben
  werden dann mit der Helligkeit des Materials relativ zu `ref` skaliert, helle und dunkle Varianten einer Art bleiben
  getrennt. Materialien verweisen mit `"season": "name"` oder tragen eigene Stützstellen. Erste Kurven: Gras, Eiche,
  Buche, Birke, Ahorn, Strauch (Weide wie Birke, Erle wie Eiche); Nadeln und trockenes Gras ohne Kurve.
* **GPU**: `GpuMaterial` ist voll, deshalb ein eigener Puffer (Binding 31, 4 × vec4 je Material, host-sichtbar, bis
  16384 Materialien), `materialAlbedo` liest die Grundfarbe über `seasonColor` – gilt für alle Strahlen.
  `FrameUniforms.season`: x Jahresphase, y Zahl der Materialien im Puffer.
* **Phase**: aus dem Kalender der Wettersimulation (`Sky::yearPhase`, D-W14); in Skripten und Screenshots fest auf
  0,5 (wie die Wolkenanimation). Im Hochsommer liegen alle Kurven zwischen zwei `base`-Stützstellen, die Vergleichs-
  bilder bleiben also gleich. `renderer.season` setzt die Phase fest (−1 = Kalender).
* Später: Phase je Ort aus dem Phänologie-Zustand von weather (Karte statt einer Zahl); Laubfall (Punkt 2) blendet
  im Winter die Blätter aus – bis dahin stehen im Winter fahle Kronen. Kosten: ein Pufferzugriff je Albedo.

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

## D-W17 – Phänologie: Vegetation über das Jahr je Höhe
Stufe 1 aus `docs/ideas/jahreszeiten-flora.md` (Wetter-Teil). `engine/world/Phenology.*` berechnet den Zustand der
Vegetation als **reine Funktion** aus Klima, Jahresphase und Höhe:
- **Klima** ist die Jahreskurve der Wettersimulation (`meanTemperature − seasonAmplitude · cos(2π·Phase)`, minus
  `lapseRate · Höhe`). Gradtage werden in „Klimatagen“ gezählt (ein Spieljahr = `climateDays` = 365 echte Tage), damit
  die Schwellen die üblichen der Phänologie sind. Beide Summen sind geschlossen integriert (keine Schleife über Tage):
  Wärmesumme über 5 °C seit Mittwinter → Austrieb (150–400), Ergrünen des Grases, Blüte; Kältesumme unter 13 °C seit
  Mittsommer → Herbstfärbung, Laubfall, Winterruhe des Grases.
- **Wettergedächtnis** nur dort, wo es die Jahreszeit nicht hin- und herkippen kann: Trockenheit (trockener Boden an
  warmen Tagen, `droughtHours` Gedächtnis, Regen setzt sie schneller zurück) bräunt grünes Gras. Ein warmer Frühling
  verschiebt den Austrieb noch nicht (sonst würden Blätter bei einem Kälteeinbruch „zurückwachsen“); Frostschäden
  kommen mit der Persistenz (D10).
- **Laubstreu** ist ebenfalls rein: Jeder Herbst wirft die Blätter nach seiner Laubfallkurve ab, jede Lage baut sich
  mit `litter.decayYears` ab; da sich das Klima jährlich wiederholt, summieren sich ältere Jahre als geometrische Reihe.
  Ergebnis: Menge (1 = ein voller frischer Laubfall = `litter.depth` m unter Laubbäumen) und mittleres Alter (dunkelt nach).
- **Ort = Höhe**, bis die Planetenkarte ein lokales Klima liefert (planet-klima.md C). An die GPU gehen 8 Höhenstufen
  (`bands`: ab 0 m alle 40 m) im Atmosphären-Block (`phenoBands`, `phenoPlants[8]`, `phenoGround[8]`); Leser
  `phenologyAt(höhe, streuung, out plants, out ground)` in atmosphere.glsl. `streuung` −1..1 (Hash je Baum) verschiebt
  die Höhe um bis zu `bands.jitter` m, damit Nachbarn nicht am selben Tag umfärben. Eine spätere Karte je Zelle (Laub
  verweht in Mulden, nur unter Kronen) kann hinter demselben Leser liegen.
- Werte bei Standardklima (Talboden): Austrieb Tag 12–15, Blüte Tag 13–16, Färbung Tag 29–33, kahl ab Tag 35; 200 m
  höher Austrieb Tag 17–20 und Laubfall schon Tag 28–30. Gras im Winter braun (`winterBrown`), im trockenen Sommer bis 0,4.
- CPU-Zwilling für Ton und Physik: `WeatherSim::phenology(t, höhe)`. Prüfen ohne GPU: `--weather-test 40 --weather-day 0`
  (Zeilen „Vegetation“), im Spiel `phenology [höhe]`, Zeitpunkt mit `weather day <n>`. Die Uniforms wurden mit einem
  temporären Graustreifen im Composite gegen die CPU-Werte geprüft. Noch nichts im Bild: Färbung, Laubfall und Streu
  baut Rendering (ROADMAP „Rendering-Plan“ 1, 2, 4) gegen diesen Leser.

## D-R12 – Laubfall
Rendering-Plan Punkt 2 (`docs/ideas/jahreszeiten-flora.md`): Laubbäume und Sträucher verlieren im Herbst ihre Blätter
und treiben im Frühjahr neu aus; Nadelbäume bleiben grün.
* **Daten** (`materials.json`): Jahreskurven (D-R11) tragen optional `"foliage": [Austrieb Beginn, Austrieb Ende,
  Laubfall Beginn, Laubfall Ende]` als Jahresphasen; Materialien mit so einer Kurve bekommen das Flag `MAT_DECIDUOUS`
  (inline auch je Material neben eigenen Stützstellen). Werte: Birke/Weide 0,29–0,36 / 0,78–0,87, Buche 0,31–0,38 /
  0,81–0,90, Ahorn 0,31–0,38 / 0,79–0,88, Eiche/Erle 0,33–0,40 / 0,82–0,93, Strauch 0,30–0,37 / 0,80–0,90. Die hellen
  und dunklen Varianten von Weide und Erle hatten noch keine Kurve und haben jetzt die ihrer Art.
* **Belaubungsgrad** 0…1 aus der Phase (linear zwischen den Stützstellen). Der Season-Puffer (Binding 31) hat je
  Material jetzt 5 statt 4 vec4 (`SEASON_STRIDE`), der fünfte ist das Fenster (x < 0 = immergrün); der Puffer ist
  von `trace.glsl` nach `common.glsl` gewandert. `U.season.z` = 1, solange irgendein Laub ausgedünnt ist (CPU prüft
  die Fenster je Bild); sonst kostet der Laubfall nichts, im Hochsommer und in Skripten (Phase 0,5) ist alles wie vorher.
* **Strahlschnitt**: Ein Blattvoxel gilt als Luft, wenn ein Hash über dem Belaubungsgrad liegt (`leafBare`, in
  `marchLevel` und `voxelAt`, also für alle Strahlen und Ebenen: Primär-, Schatten-, AO-, Abprall-, Niederschlags-
  und Schneestrahlen). Der Hash mischt 0,4-m-Blöcke (ganze Zweige werden gemeinsam kahl) mit Einzelvoxeln und rechnet
  in Weltgröße, damit alle Ebenen gleich ausdünnen. Es wird nur entfernt, Belegungsmasken und uniforme Zellen bleiben
  gültig; uniforme Laub-Chunks werden dann Voxel für Voxel durchlaufen.
* **Grobe Ebenen**: Die Mip-Kette der Strukturen gibt Kronenvoxeln mit dünnen Ästen meist das Blattmaterial. Ganz kahl
  zerfielen entfernte Bäume in schwebende Rindenklötze. Ab Ebene 2 bleibt deshalb ein Anteil der Kronenvoxel als
  Zweigschleier stehen (`twigShare`: 5 % je Ebene ab Ebene 2, höchstens 15 %), gefärbt wie kahle Zweige. Dieselbe Farbe
  nehmen die letzten Blätter an (unter 30 % Belaubung).
* **Astskelette** (Rückfrage an worldgen nicht nötig): In Ebene 0 sind Stamm, Äste und die Zweige zu jedem Laubballen
  vollständig (`drawLobes` zeichnet die Zweige zuerst, die Blätter füllen nur Luft).
* Schalter `renderer.leafFall` (settings.json `renderer.leafFall`), Test mit `renderer.season 0.05` (Winter),
  `0.35` (Austrieb), `0.86` (Laubfall).
* Grenzen: Die Physik (CPU) sieht die Blätter weiter als fest – in kahlen Kronen kann man nicht klettern, darunter
  merkt man nichts. Laub am Boden (Punkt 4) und fallende Blätter (Punkt 5) folgen.
* Nächster Schritt: Farben (D-R11) und Belaubung gemeinsam auf die Phänologie je Höhe (D-W17, `phenologyAt`)
  umstellen. Solange beide an der Jahresphase hängen, passen Färbung und Laubfall zueinander; einzeln umgestellt
  würden in der Höhe grüne Blätter fallen.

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

## D-W18 – Kalt- und Warmfronten
Bisher zog jeder Wechsel der Wetterlage in `transitionHours` (3 h × 30 km/h = 90 km) durch und sah immer wie eine
Warmfront aus. Wetterlagen tragen jetzt optional `"front": "cold" | "warm"` (`weather.json`):
- **Kaltfront** (Schauerwetter, Gewitter): Übergang in `fronts.coldHours` (0,8 h ≈ 24 km). Vorne liegt eine Wolkenwand
  (`wallHours`, 0,7 h ≈ 20 km): Bedeckung, Dichte und Kumulus gehen auf 1, die Wolken werden 1200 m höher, Wind und
  Böen legen zu, eine Böenlinie bringt kräftigen Niederschlag (im Sommer mit Gewitter).
- **Warmfront** (Regenfront, Schneefall): `warmLeadHours` (10 h ≈ 300 km) vorher ziehen Zirren auf, in der zweiten
  Hälfte senkt und verdichtet sich eine Schichtwolke, dann folgt der gewohnte lange Übergang.
Alles bleibt eine reine Funktion der Zeit (`air()` erzeugt die Folgelage vorab; Referenzen auf Segmente erst danach,
da `segmentAt` den Vektor wachsen lässt). Über das Frontprofil (D-W13) erscheint die Wand als scharfe Wolkenbank mit
Regenschleier (D-W15) am Horizont. Geprüft mit `--weather sim` an Tag 17 um 13:45 und 14:30 von 140 m Höhe nach
Westen: vorher keine erkennbare Front, nachher eine dunkle Wand mit Schleier und hohen Quellwolken davor.

## D-R13 – Laub und Laubfarben nach der Phänologie je Höhe
Anschluss von D-R11/D-R12 an die Phänologie der Wetter-Sitzung (D-W17, `phenologyAt` in atmosphere.glsl).
* **Wirksame Phase je Ort**: Laubwerfende Materialien (`MAT_DECIDUOUS`) rechnen ihre Jahresphase aus dem Zustand der
  Vegetation an ihrer Höhe (`seasonPhaseAt` in common.glsl): erste Jahreshälfte Austrieb 0…1 → Phase 0,27…0,42, zweite
  Hälfte Färbung 0…1 → 0,64…0,80 plus Laubfall 0…1 → +0,13 (höchstens 0,93). So behalten die Farbkurven (D-R11) und
  die Belaubungsfenster je Art (D-R12) ihre Bedeutung – die Birke treibt vor der Eiche aus und wirft vor ihr ab –,
  während Ort und Klima den Zeitpunkt setzen: in der Höhe später grün und früher kahl.
* **Streuung je Baum**: glattes Rauschen über ≈ 9 m (`valueNoise2`) als `streuung`, damit eine Krone als Ganzes umfärbt
  und Nachbarn an verschiedenen Tagen; die Höhe des Voxels selbst geht ein (Kronen 20 m hoch färben oben etwas früher).
* Farben und Laubfall nutzen dieselbe Phase, Färbung und Laubfall passen also auch in der Höhe zusammen. Gras und
  andere Materialien mit Kurve bleiben bei der Jahresphase (Gras nach `grassDry` wäre der nächste Schritt).
* **Schalter** `renderer.phenology`: 0 = aus (Jahresphase), 1 = mit dem Kalender (Standard, im Spiel), 2 = auch in
  Skripten und Screenshots; `renderer.season` (fest) geht vor. `U.season.w` = 1 schaltet den Shader um. In Skripten
  bleibt standardmäßig der Hochsommer (Phase 0,5), die Vergleichsbilder ändern sich nicht.
* Test: `--exec "set renderer.phenology 2; weather day 14"` (Austrieb im Tal), `day 31` (Färbung), `day 33` (Laubfall),
  Werte je Höhe mit `phenology` oder `--weather-test 40 --weather-day 0`.
* Kosten: ein Rauschwert und eine Interpolation der Höhenstufen je Treffer auf Laub (Farbe und Laubtest); Laub ohne
  Treffer kostet nichts.

## D-C9 – Räuber und Beute: Beziehungen aus `diet`, Momentaufnahme aller Tiere je Frame
Arten stehen über `diet.prey` in Beziehung; die Räuber einer Art werden beim Laden abgeleitet, nicht doppelt gepflegt.
Statt einer Raumstruktur genügt eine Momentaufnahme aller Tiere je Frame (≤ 80, Wahrnehmung mit 5 Hz → einige Tausend
Abstandstests je Sekunde); sie ist die Grundlage für weitere Beziehungen (Revier, Paarung, Herden). Räuber werden
wie der Spieler bewertet (Abstand gegen `alert`/`flee`, Lärm aus Tempo, Deckung, Licht); die stärkste Quelle wird zur
Gefahr, `predator` hält den Räuberanteil getrennt. Die Jagd ist eine eigene Aktion `hunt` mit Phasen im Gehirn
(`rushTime`, `eatIn`, `huntPause`) statt mehrerer Aktionen, damit die Utility-AI sie als Ganzes gegen Flucht und
Ruhe abwägt; Fressen wird nur von Gefahr unterbrochen. Gefangene Beute wird markiert (`Creature::caught`) und erst am
Ende des Frames entfernt, damit kein anderes Tier in derselben Schleife eine gelöschte Entität liest. Ihre Zelle
füllt sich erst nach Verlassen und Wiederkehr neu (die Population merkt sich keine Verluste – Teil der späteren
Makrosimulation). Ereignis `onCatch` für Klang/Statistik/Reste.
### D-G19 Welt auf der Planetenkarte I: Grundhöhe, Startregion, Senken (A3a)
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

### D-G20 Welt auf der Planetenkarte II: Biome aus dem Klima (A3b)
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

## D-W19 – Wetter nach dem Klima am Ort
Abschnitt C1 aus `docs/ideas/planet-klima.md`. Bisher rechnete die Wettersimulation mit einem festen Klima aus
`weather.json` (9 °C ± 10 °C) und einem für die Hügel übertriebenen Temperaturgradienten (3 °C je 100 m); seit D-G19
lagen ihre Höhen auf `climateDatum()`.
- **Klima am Spieler**: `Game::updateLocalClimate` liest `PlanetMap::climateAt` am Spieler (Mittel, halber Jahresgang,
  Niederschlag, Breite) und gibt es mit `WeatherSim::setClimate` weiter; neu gelesen erst nach `climate.updateKm`
  (20 km) Weg, damit das Wetter beim Gehen nicht springt. Ohne Planetenkarte gelten `meanTemperature`,
  `seasonAmplitude`, `precipitation`, `latitude` aus `weather.json`.
- **Bezugshöhe** = Höhe der Klimazelle (`ClimateSample::elevation`), auf die sich die Temperatur der Karte bezieht.
  Talboden, Schneegrenze, Phänologie-Bänder und Wolkenbasis zählen ab ihr (`Sky::setAltitudeDatum`, auch die
  Temperatur für den Ton, `WeatherEnvironment::setAltitudeDatum` – vorher zog der Ton die volle Meereshöhe mit dem
  übertriebenen Gradienten ab).
- **Echter Temperaturgradient** 6,5 °C je km wie die Planetenkarte (Entscheidung des Nutzers): Mit echten Bergen bis
  4000 m wäre der alte Wert 30 °C je 1000 m. Kleine Hügel werden im Winter nicht mehr eigens weiß, Höhenzüge schon.
  Übergang der Schneegrenze 150 m statt 30 m, Phänologie-Bänder alle 150 m (Streuung 60 m).
- **Wetterlagen nach Klima**: Die Temperaturfenster (`min/maxSeasonTemperature`) sehen die Jahreszeit am Ort. Neuer
  Faktor je Lage `(Niederschlag / referencePrecipitation)^wet` (0,05–4): Regenfront 1,5, Schauer 1,2, Schneefall 0,8,
  Gewitter 0,6, Wolkig/Nebel 0,3, Sommerdunst −0,5, Hochdruck −0,8. In den **Tropen** (`tropics` 30°→18°) zählt jede
  Jahreszeit wie Sommer, und der Niederschlag schwankt um ± `tropicalRainSeason` (0,8) mit dem Sonnenstand → Regen-
  und Trockenzeit. Der Ablauf der Wetterlagen hängt damit vom Klima ab: `setClimate` baut ihn neu (rein aus Seed,
  Zeit und Klima) und lässt den Boden wie nach einem Zeitsprung neu einschwingen; der Wetterregler blendet über.
- **Südhalbkugel**: `seasonPhase` = Kalender + ½ Jahr für Temperatur, Wetterlagen und Jahreszeitnamen; die Sonne
  bleibt beim Kalender (`yearPhase`, Deklination global), die Breite kommt vom Ort (`Sky::setLatitude`).
- **Fronten** ziehen nach dem Windgürtel (`PlanetMap::windFromWest`): in den Westwinden nach `fronts.direction`, im
  Passat und in den polaren Ostwinden entgegengesetzt.
- Ergebnisse (`--weather-test 40 --weather-day 0 --pos x,y,z`): Start (kontinental, 8 °C ± 19 °C, 814 mm) 16 Tage
  Schneedecke bis 48 cm, Sommer bis 34 °C mit Gewittern; Wüste (25,7° N, 150 mm) 73 % Hochdruck; ozeanisch (50°,
  9 °C ± 3 °C) kein Schnee, viel Nebel und Wolken; Savanne am Äquator (1641 mm) Regenfronten und Schauer in der
  Regenzeit. Im Renderer: `--weather sim --weather-day 2` am Start → geschlossene Schneedecke, Sonne mittags 18° hoch.
- Offen: Phänologie und Laubfarben je Ort und für die Südhalbkugel (C2, nutzen noch das Klima aus `weather.json` und den
  Kalender); Monsun; Tagesgang nach Kontinentalität. Der Jahresgang der Startregion (± 19 °C, Sommer um 30 °C, Winter
  um −12 °C) ist sehr kontinental – Sache der Planetenkarte (D-G18), falls der Start milder sein soll.
### D-G21 Welt auf der Planetenkarte III: Orte, Bookmarks, Szenen (A3c)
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


## D-W20 – Phänologie je Ort
Abschnitt C2 aus `docs/ideas/planet-klima.md`, Fortsetzung von D-W19.
- **Klima**: `WeatherSim::setClimate` setzt auch `PhenologyParams.meanTemp`/`seasonAmp`; Austrieb, Färbung, Laubfall,
  Blüte, Gras und Streu folgen damit dem Klima am Spieler (Höhen ab der Bezugshöhe, 6,5 °C je km, Bänder alle 150 m).
- **Jahreszeit**: Phänologie und Farben der Materialien (D-R11/D-R13, `renderer_.yearPhase`) nehmen die Jahreszeit
  am Ort (`seasonPhase`), auf der Südhalbkugel also ein halbes Jahr nach dem Kalender. Die Sonne bleibt beim Kalender.
- **Ohne Winter immergrün**: Die Wärmesumme beginnt zu Mittwinter bei null; in den Tropen standen die Bäume deshalb
  einige Tage kahl. Was am Jahresende noch belaubt bzw. grün ist (keine ausreichende Kältesumme für Laubfall oder
  Winterruhe), gilt in der ersten Jahreshälfte weiter (`carryLeaf`, `carryGreen` in `phenologyAt`, rein wie bisher).
- **Befehl `phenology`** rechnet die Höhe des Spielers und die Bänder in Weltmetern (vorher wurde die volle Meereshöhe
  als Höhe über dem Bezug gelesen); `--weather-test` druckt Talboden und 600 m darüber.
- Ergebnisse (`--weather-test 40 --weather-day 0 --pos …`): Start (kontinental) Austrieb Tag 12–14, Färbung Tag 30,
  kahl ab Tag 33 – kurzer Sommer; Savanne am Äquator ganzjährig belaubt, Gras in der Trockenzeit braun (bis 0,8);
  50° S Austrieb und Laubfall um ein halbes Jahr versetzt.
- Offen: Laubmenge je Zelle (verweht, nur unter Kronen) mit der Bodenschicht von Rendering.
### D-G22 Klimabiome I: Krummholz, Tundra, Firn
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

## D-T6 – Tracy-GPU-Zonen aus den vorhandenen Zeitstempeln
Statt `TracyVkZone` um jeden Durchgang (eigener Query-Pool, Makros in der Befehlsaufzeichnung, Abhängigkeit des
Renderers von Tracy-Headern) gibt der Profiler die Timestamp-Queries, die der Renderer ohnehin je Durchgang liest
(D-T5), über Tracys manuelle GPU-API weiter (`prof::gpuTimeline`, C-API `___tracy_emit_gpu_*_serial`). Der Renderer
braucht dafür nur zwei Zeilen: einen Kalibrier-Zeitstempel beim Start (`prof::gpuTimelineStart`, gleicht GPU- und
CPU-Uhr ab, nur mit `VOX_TRACY`) und den Aufruf nach dem Auslesen. Der Kontext ist an den Render-Thread gebunden
(Zonenenden der C-API tragen keine Thread-ID); im „on demand“-Modus wird ein Bild ganz oder gar nicht gesendet.
Grenzen: nur die Durchgangsgrenzen, die der Renderer misst (feinere Zonen brauchen dort weitere Zeitstempel); keine
Nachkalibrierung, über sehr lange Sitzungen können GPU- und CPU-Uhr leicht auseinanderlaufen.

## D-T7 – Suche nach dem nächsten Biom, Mikrobiom oder Ort
Kartenpanel, Konsole (`find`, `goto`, `map.find`) und `--find` (ohne GPU) nutzen dieselbe Suche (`game/WorldSearch`):
quadratische Ringe aus 512-m-Kacheln um den Spieler, je Kachel ein Job. Biome tasten die Kachel auf einem 8-m-Raster mit
`sampleSurfaceGrid` ab (Mikrobiom-Flecken sind 50–100 m groß), Orte fragen `pointsOfInterest` um die Kachel und behalten
nur, was in ihr liegt. Nach jedem Ring endet die Suche, sobald der beste Fund näher liegt als alles Ungesuchte (Ring r+1
ist mindestens r Kacheln entfernt). Ein Biom umfasst seine Mikrobiome; Funde an Land haben Vorrang vor solchen unter
Wasser; Orte werden wie bei `tp <ort>` 6 m daneben angesteuert. Die Liste der Ortsarten liefert
`WorldGenerator::pointOfInterestKinds()` (einzige Änderung am Generator, nur lesend).
Kosten: In bekannten Gegenden antwortet die Suche in Millisekunden. Neue Gebiete kosten je 2-km-Hydrologie-Kachel etwa
1,5 s auf einem Kern; die Jobs laufen parallel, die Karte zeigt den Fortschritt und kann abbrechen. Ohne GPU auf 4 Kernen
dauert eine erfolglose Biomsuche über 3 km etwa 8 s. Standard-Umkreis deshalb 5 km (Regler bis 20 km). Einige Ortsarten
haben in `worldgen.json` noch keine deutsche Bezeichnung (`tower`, `ruins` …) und erscheinen mit ihrer ID.

### D-G23 Landschaftsräume mit Charakter (Landschaftscharakter 1)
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
### D-G24 Bergland: Mittel- und Hochgebirge mit langen Hängen (Relief I)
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

## D-R14 – Gras nach der Phänologie
Anschluss von D-R11 an das braune Gras der Phänologie (D-W17, `phenoPlants.w` = `grassDry`: Winterruhe und Trockenheit).
* **Trockenfarbe statt Phase**: Die Grasfarbe ist ein Gemisch, kein Punkt auf der Jahreskurve – `grassDry` sagt, *wie
  viel* braun ist (Winter 0,6 = `winterBrown`, Dürre bis 1). Deshalb bekommt die Kurve eine Farbe für trockenes,
  ruhendes Gras (`seasons.grass.dry`, mit `ref` wie die Stützstellen skaliert), und der Shader mischt
  `mix(Grün, dry, grassDry)`. Ein Abbilden auf die Phasenachse wie beim Laub (D-R13) hätte die Dürre im Sommer nicht
  darstellen können.
* **Grün aus der Kurve**: erste Jahreshälfte Phase 0,3 + 0,14 × Austrieb der Bäume (frisches Frühjahrsgrün, solange die
  Bäume austreiben, danach die eigene Farbe), zweite Hälfte 0,66 (eigene Farbe). Das Ergrünen selbst kommt über das
  Abnehmen von `grassDry`. Streuung: Rauschen über ≈ 6 m als Höhenversatz, Flecken werden an verschiedenen Tagen grün
  oder braun.
* Puffer Binding 31: 6 vec4 je Material (`SEASON_STRIDE`, `GpuSeason::dry`, w > 0 = Gras). `grass_cold` und
  `mountain_grass` hängen jetzt ebenfalls an der Kurve „grass“ (Sommerfarbe unverändert).
* Nur mit `renderer.phenology` (Spiel, oder 2 in Skripten); ohne Phänologie gilt die alte Kurve mit Winterstützstelle.
  Skripte und Vergleichsbilder bleiben im Hochsommer unverändert.
* Test: `--exec "set renderer.phenology 2; weather day 3"` (Winter), `day 12` (Ergrünen), `day 22` (Sommer, ggf. Dürre).
* Kosten: eine Phänologie-Abfrage und eine zweite Kurvenauswertung je Treffer auf Gras, nur mit Phänologie.

### D-G25 Regionale Wasserkarte: große Seen (Gewässer I)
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

## D-P1 – Eigener Körper in der Ego-Perspektive, Kamera sitzt im Kopf
Der Nutzer wünscht sich, den eigenen Körper aus der Ego-Perspektive zu sehen. Der Spieler bekommt deshalb einen
Voxelkörper wie die Tiere (D-C2) und wird als Voxel-Instanzen gezeichnet (D-R3). Dadurch wirft er Schatten, ist in
Spiegelungen zu sehen und lässt sich aus der dritten Person zeigen.
* **Modell** (`game/player/PlayerBody.*`, `assets/player.json`): 13 starre Teile (Becken, Rumpf, Kopf, Ober-/Unterarme
  mit Händen, Ober-/Unterschenkel, Füße) zu 2,5 cm, Proportionen in Metern, eigene Palette (Farben werden wie bei
  den Tieren beim Laden zu Materialien). Die Füße sind eigene Teile und bleiben beim Beugen flach. Datenstrukturen
  `CreatureModel`/`ModelPart`/`composePose` aus creatures werden mitbenutzt; der CPU-Katalog der Tiere
  (`creatures::renderSheet`) ist dafür öffentlich.
* **Pose** (`poseBody`) aus einem kleinen Animationszustand (`BodyAnim`): Gangphase nach zurückgelegtem Weg
  (Schrittlänge wächst mit dem Tempo), Ducken, Landestoß, Sprung, Schwimmen, Armschwung beim Abbauen/Bauen, Kopf und
  Rumpf drehen zur Blickrichtung, die Füße folgen erst ab 49° Verdrehung. Die Hüfthöhe ergibt sich aus der Beugung,
  sodass die Füße unter der Hüfte bleiben.
* **Kamera im Kopf** (`game/player/PlayerCamera.*`, Komponente `CameraRig`): Das Auge sitzt am Halsgelenk der
  gestellten Figur plus Kopfversatz in Blickrichtung (`eyeInBody`). Wippen beim Gehen, Ducken und Landestoß bewegen
  Körper und Kamera deshalb gleich, nichts wird doppelt modelliert. Dazu kommen: leichte Seitenneigung je Schritt,
  Sichtfeld beim Rennen (+7°), langsames Schaukeln im Wasser, Neigung in Flugkurven (nur interaktiv).
  Landestoß = gedämpfte Feder in Teilschritten ≤ 1/240 s (bei lavapipe-Bildraten schwang ein einfacher Euler-Schritt
  ungedämpft). Der Kopf ist in der Ego-Sicht ausgeblendet. Beim Blick nach unten neigt sich der Nacken vor
  (`eyeForwardDown`), damit das Auge vor der Brust bleibt; `--player-catalog` prüft für alle Posen × Blickrichtungen,
  dass das Auge ≥ 1 Modellvoxel vom Körper entfernt ist (aktuell ≥ 4,9 cm).
* **Flugmodus = Zuschauer**: Fliegend (Bookmarks, Szenen, Kamerapfade, `--fly`) liegt das Auge wie bisher genau
  `eyeHeight` über den Füßen und der Körper ist ausgeblendet, damit Regressionsbilder und Bookmarks unverändert
  bleiben. Bild und Uniforms nehmen Rechts-/Oben-Vektor und Sichtfeld aus `CameraView` (Neigung).
* **Ducken** ändert die Kollisionshöhe (`player.camera.crouchHeight`, 1,25 m); Aufstehen nur, wenn über dem Kopf Platz
  ist (`PlayerSystem::updateStance`, `CharacterController::overlaps`), sonst bleibt man geduckt.
* **Dritte Person** mit Taste V (`--third-person`, `player.camera.thirdPerson`): 3 m hinter dem Kopf, vor Wänden
  eingezogen. Prüfen: `--camera-log cam.csv` (eine Zeile je Bild) und `scripts/plot_camera.py cam.csv kurven.ppm`.
* Offen: Werkzeug in der Hand, Haltung beim Klettern und Leitern, der Kopfschatten fehlt in der Ego-Sicht (der Kopf
  ist dort ganz ausgeblendet, eine Instanz „nur Schatten“ bräuchte Rendering), Anpassung des Aussehens.

## D-W21 – Wolken von oben und von innen
Bisher deckte die Wolkenkarte (D-W12) nur die obere Halbkugel; über der Wolkenbasis galt die alte flache Schicht,
Wolken lagen nie vor Gelände.
- **Karte über die ganze Kugel**: 1536 × 768 statt 1536 × 384, `v = 0,5 + 0,5 · sign(y) · √|y|` (die obere Hälfte so
  fein wie bisher). `cloudSegment` liefert das Stück eines Strahls in der Schicht von unten, aus der Schicht heraus
  (nach unten bis zur Basis) und von oben (in die Oberseite hinein); `marchClouds` marschiert es. Unter der Basis bleibt
  die untere Hälfte leer: `clouds_advect.comp` löscht sie nur, `clouds.comp` überspringt sie (Kosten wie vorher, auf
  lavapipe Wolken-Pass +9 % im Rauschen der Messung).
- **Himmel**: `cloudsAlong` nimmt die Karte auch über der Basis (die flache Schicht nur noch mit `clouds.steps 0`); unter
  dem Horizont erscheint so das Wolkenmeer. Himmelspixel unter dem Horizont werden nur bis zur Schicht vernebelt
  (`skyHazeDistance`), sonst lagen die Wolken unter der Kamera im Dunst von 30 km.
- **Wolken vor Gelände** (`applyCloudsToSurface` im Composite, vor dem Dunst): Ein Bodentreffer hinter dem Eintritt in
  die Schicht bekommt den Anteil der Wolken des Strahls, der vor ihm liegt – als ob sie gleichmäßig über das
  Schichtstück verteilt wären (Durchlass T^f, Streulicht anteilig). Gipfel verschwinden in Wolken, Täler unter einer
  Decke, Gelände aus einer Wolke heraus ist vernebelt. Ohne zusätzliche Karte; bei einzelnen Haufenwolken weit hinter
  dem Treffer ist die Gleichverteilung grob.
- Geprüft: `overview.json` vorher/nachher ohne Bildunterschiede; über Haufenwolken (3200 m) erstmals Wolken unter der
  Kamera; Schichtwolken (1700 m, Decke darunter) als geschlossenes Wolkenmeer; tief gelegte Decke (Basis 25 m über dem
  Bezug) – ferne Hügel versinken in der Wolke. (Das „Vorher“-Bild dazu war ungültig: alte Binary mit neuen Shadern;
  für Vergleiche Binary **und** `shaders/` zusammen kopieren, D-W22.)
- Offen: Kumulus von oben wirken flach und gleichmäßig hell (gleich hohe Oberseiten, Licht ohne Kuppenschattierung) –
  eigenes Abstimmungsstück; Gelände jenseits der Clipmap fehlt aus großer Höhe (Fernfeld, Rendering); Wolkenschatten
  im Himmelslicht.

## D-R15 – Laub am Boden als Farbschicht
Rendering-Plan Punkt 4 („Bodenauflagen“, Laub zuerst), Daten aus der Phänologie (D-W17: `ground.x` Streutiefe unter
Laubkronen, `ground.y` mittleres Alter).
* **Farbschicht statt Höhenfeld**: Die Streu ist 1–5 cm tief, ein Voxel 10 cm. Säulen wie beim Schnee (D-R6) hätten
  kaum sichtbares Relief gebracht, aber einen eigenen Pass und Schnitttests gekostet. Stattdessen zeigen die nach oben
  zeigenden Flächen fester Böden (kein Pflanzen-, Wasser-, Laub-, Leucht- oder Schneematerial) ein Muster aus
  Einzelblättern feiner als ein Voxel (`litterAlbedo`, `shaders/litter.glsl`): zwei versetzte Zelllagen von
  `leafSize`, je Zelle eine Ellipse mit Zufallsgröße, -versatz und -drehung, vorhanden mit der Wahrscheinlichkeit der
  Bedeckung. Ist ein Pixel größer als ein Blatt, gilt die Mittelfarbe (kein Flimmern im TAA).
* **Wo**: Kronenkarte (`canopy_map.comp`, Binding 32, 512² Texel à 0,5 m = 256 m um die Kamera, weltfest toroidal wie
  die Niederschlagskarte, je Bild 1/16 der Zeilen): Strahl von oben bis zum ersten festen Voxel (Pflanzen übersprungen);
  ist es ein laubwerfendes Material (`MAT_DECIDUOUS`), merkt sich der Texel dieses Material. Der Pass liest die Kronen
  **wie gespeichert** (`LEAVES_ALWAYS` schaltet `leafBare` ab): Kahl im Winter markieren sie weiter, wo ihr Laub liegt.
  Eigene Karte statt eines Kanals in der Niederschlagskarte, weil diese die kahlen Kronen als durchlässig sehen muss
  (Regen fällt hindurch) und zum Bereich Wetter gehört. Gelesen bilinear an einem um bis zu 0,8 m verrauschten Punkt →
  ausgefranste Ränder; Verwehungen über ein Rauschen von ≈ 2 m.
* **Menge, Farbe, Alter**: Bedeckung = Kronenanteil × Verwehung × Streutiefe / `fullDepth` (höchstens 0,92, etwas Boden
  bleibt sichtbar). Frische Blätter = Herbststützstelle (Phase 0,8) der Kronenkurve, 30 % zu Braun gedämpft – Eiche braun,
  Ahorn rot, Birke gelb, Buche orange; das Alter mischt zu Dunkel-Graubraun, je Blatt gestreut (frisches und altes Laub
  gemischt).
* Vor dem Wetter angewandt: Schnee deckt das Laub, Regen dunkelt es. Im Abprall nur die Mittelfarbe.
* **Nur mit Phänologie** (`renderer.phenology`, Spiel; in Skripten 2): ohne sie läuft auch der Kartenpass nicht,
  Vergleichsbilder bleiben gleich. `settings.json` → `renderer.leafLitter` (`strength`, `leafSize` 0,05 m,
  `fullDepth` 0,015 m), live `renderer.leafLitter.*`. `U.litter` am Ende von `FrameUniforms`.
* Test: `--exec "set renderer.phenology 2; weather day 33"` (frisches Laub), `day 5` (altes Laub im Winter), mit
  `set renderer.leafLitter.strength 0` als Gegenprobe; Ort z. B. `--pos 474.7,327.2,-21.3` (Jungwald) mit Blick nach unten.
* Grenzen: kein Relief, keine Haufen; Kronen außerhalb der Karte (> 128 m) legen kein Laub; Laub fällt auch auf
  Felsen und Dächer unter Kronen (gewollt); Nadelbäume legen keine Streu.

### D-G26 Gewässerstil je Landschaftsraum (Gewässer II)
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


## D-W22 – Diffuses Mehrfachstreulicht in den Wolken
Von oben wirkten Haufenwolken aus jeder Richtung gleich grau. Die drei Streuoktaven (D-W12) geben an einer dichten
Oberseite überschlagen nur ≈ 0,075 der Sonnenstrahlung als Leuchtdichte zurück; eine Wolke mit Albedo 0,8 läge bei
≈ 0,16. Das Licht der vielen weiteren Streuungen fehlte.
- **Zusätzlicher Anteil** in `marchClouds`: isotrop, `diffuse / 4π · exp(−diffuseFade · τ)` mit der optischen Tiefe τ
  zur Sonne, die ohnehin berechnet wird (je Probe eine Exponentialfunktion mehr). Oberseiten und sonnige Ränder werden
  hell, abgewandte Flanken und Mulden bleiben dunkler (Plastik), dicke Unterseiten liegen zu tief und ändern sich kaum.
- **Parameter** `atmosphere.json` → `cloudVolume.diffuse` (1,5) und `diffuseFade` (0,25), live `clouds.diffuse`,
  `clouds.diffuseFade`; `clouds.diffuse 0` ist das alte Bild. Uniform `cloudLight` am Ende des Atmosphären-Blocks.
- Geprüft mit `clouds.diffuse` 0 und 1,5 im selben Lauf: Haufenwolken von oben, aus der Nähe und von unten, Abend,
  geschlossene Decke von oben und unten, Gewitter, `overview.json`. Mittags heller und plastischer, Decke und Gewitter
  leicht heller, Abendstimmung bleibt, Höhlen unverändert.
- **Punktraster behoben** (Fehler seit D-W12): Sprang die Kamera (< 300 m) zusammen mit Uhrzeit oder Wolkenparametern,
  behielt ein Sechzehntel der Texel das alte Licht. Das Auffrischen beginnt ein Bild vor der Kamerabewegung; im zweiten
  Bild schob `clouds_advect` alte Texel über die eben erneuerten. `refreshClouds` läuft jetzt 17 statt 16 Bilder.
- Offen: Die Oberseiten sind weiter eher eben; die Kosten auf der RTX sind nicht gemessen (eine Exponentialfunktion je
  Probe).
- Verworfen: wechselnde Kuppenhöhe über 2D-Rauschen (kein sichtbarer Unterschied – es fehlte Licht, nicht Form).

## D-C10 – Heim-Orte aus den Voxeln, Mäusesprung als eigene Jagdart
Erste gemeinsame Fähigkeit aus `docs/CREATURES_PLAN.md` (Phase 1). Ein Heim (Komponente `Home`, Definition `home` je Art)
ist ein Eingang am Boden, den die Gruppe einmal sucht – in den geladenen Voxeln um den Heimatpunkt des Anführers, mit dem
Gruppen-Seed, damit alle Mitglieder unabhängig voneinander dasselbe Ergebnis finden (≈ 0,5 ms je Suche). Bevorzugt wird ein
Platz neben Materialien aus `near` (Mauseloch unter Wurzeln, Totholz, Steinen, Farn); ohne solchen Platz liegt der Eingang im
offenen Boden. Kein eigener Worldgen-Inhalt nötig; Baue mit sichtbaren Erdhaufen (Dachs) können später als Struktur oder
Bodenflag dazukommen und dieselbe Komponente füllen. Im Heim ist das Tier im Modus `Hidden` (wie der abgetauchte Frosch):
nicht gezeichnet, keine Beute, Gefahr × 0,3. Welche Aktion ins Heim führt, steht in den Daten (`"home": true`); drinnen
bleibt es bei Flucht, Sichern und Ruhe, sonst pendelt ein alarmiertes Tier zwischen Eingang und Gefahr (gemessen: 83 statt
12 Einschlüpfe in 50 s). Der Mäusesprung (`diet.leap`) ist eine Phase der Aktion `hunt` (anschleichen → lauschen → hoher
Bogen als kinematisches Segment, Fang nur, wenn die Beute bei der Landung noch dort ist) statt einer neuen Aktion, damit die
Utility-AI die Jagd weiter als Ganzes abwägt. Mäuse (`body: mouse`, Hüpfer mit flachen, schnellen Sprüngen über `hop`) sind
die Hauptbeute für Fuchs und Waldkauz; ihre Gruppenansteckung ist schwach (0,3), sonst halten sie sich gegenseitig im Erstarren.

## D-C11 – Bau am Hang, Sasse, Haken: Heim und Flucht aus Daten
Fortsetzung von D-C10 für Läufer (Phase 1). Ein Heim kann zusätzlich eine Böschung (`bank`, aus den Voxeln: Anstieg
innerhalb 1,5 m) und einen Standort verlangen; für den Standort wird die vorhandene `SiteRule` der Weltgenerierung
benutzt (`siteAt`, dieselben Fenster wie in `structures.json`), damit Tiere und Pflanzen dieselben Ursachen sehen
(trockener Lehm am Hang für den Dachsbau). Die Suche nimmt den besten erfüllten Rang, nicht ein festes Muss, damit jede
Gruppe ein Heim hat (≈ 1–3 ms einmal je Gruppe). Ein Heim muss nicht verstecken (`hide: false`): Der Hase liegt in der
Sasse sichtbar und drückt sich bei Gefahr (`crouch`), statt wegzulaufen; die Flucht kommt spät (steile Kurve über
`threat`) und schlägt Haken (`zigzag`). Alles über Felder an Aktion bzw. Heim – kein neuer Aktionstyp. Eine Flucht,
deren Pfad dicht vor dem Tier endet, wählt eine Ausweichrichtung, statt vor dem Hindernis zu verharren.

## D-C12 – Artübergreifende Warnrufe und Gewöhnung
Warnrufe (Phase 1, Eichelhäher) bauen auf der Momentaufnahme aller Tiere (D-C9) auf: Je Frame sammelt das System die Tiere
in einer Aktion mit `warn` (Reichweite), die die Gefahr selbst wahrnehmen (`Perception::sensed`); wer nur über einen Ruf
alarmiert ist, ruft nicht weiter – dieselbe Regel wie bei der Gruppenansteckung (D-C8), sonst hält sich ein Wald voller
Rufer dauerhaft im Alarm. Hören heißt Alarm, nicht Flucht: `senses.heardAlarm` hebt den Alarm (Sichern, Drücken, Warnen),
die Flucht bleibt an der eigenen Wahrnehmung. Damit der Wald sich wieder beruhigt, gibt es Gewöhnung je Art
(`senses.habituate`): Eine Gefahrenquelle, die still bleibt und nicht näher kommt, verliert bis 80 % ihrer Wirkung; Bewegung
oder Annäherung setzt das schnell zurück, ein Wechsel der Quelle (Spieler ↔ Fuchs) zählt nicht als Annäherung. Gemessen
(Spieler steht, Häher, Rehe, Fuchs 3–10 m entfernt): ohne Gewöhnung rufen die Häher die ganzen 60 s, mit Gewöhnung
≈ 45 s, danach singen Rotkehlchen wieder und Rehe äsen. Die Warnaktion des Hähers hängt an `threat` (eigene Gefahr), nicht
an `alarm`, sonst schreit er auf die Rufe anderer hin. Vögel, die keinen Fluchtweg finden, versuchen es nach 0,8 s neu
(vorher blieben sie bis zum Ende der Aktion am Boden).

## D-C13 – Vögel am Stamm und in der Thermik: Fortbewegung aus vorhandenen Feldern
Specht und Bussard (Phase 1) brauchen keine neuen Aktionstypen: Das Feld `tree` (bisher Kletterer) bedeutet für Vögel
„am Stamm“ – Stamm suchen wie das Eichhörnchen (`findTree`), an der Rindenoberfläche auf der eigenen Seite landen
(Modus `Climb`), ruckweise hinauf, Pose Klettern mit aufgerichtetem Körper (Wurzeldrehung wie beim Eichhörnchen);
`wander` mit Gangart `fly` bedeutet Segeln. Das Segeln ist keine Folge von Flugsegmenten, sondern eine Kreisbahn um einen
Thermikpunkt, die je Bild fortgeschrieben wird (Höhe über der Generatoroberfläche, damit auch über ungeladenem Gelände),
mit stehenden Flügeln (`wingBeat` je Art statt fester 13 Hz). Jagd und Ansitz starten aus dem Kreis wie von einer Warte;
weil der Bussard aus der Luft sieht, gilt dort keine Sichtprüfung (wie schon beim Kauz im Flug). Flugwege
aller Vögel werden an Bodenpunkten 0,9 m über Start und Ziel geprüft, sonst blockiert das Gras jeden Strahl und der Greif bleibt am
Boden. Das Vogelmodell ist eine gemeinsame Funktion `buildBirdShape` (Rotkehlchen-Aufbau, Maßstab und Färbefunktionen
je Art), damit alle Vogelposen ohne Anpassung passen.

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
