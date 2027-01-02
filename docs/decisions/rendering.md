# Entscheidungen – Rendering (D-R)

Kurz begründet, damit spätere Änderungen bewusst passieren. Neue Einträge **unten anhängen**, fortlaufend nummeriert.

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

## D-R16 – Höhlenlicht: Augenanpassung nach Lichtquellen, Lava undurchsichtig
Wunsch der Höhlen-Sitzung (große Höhlen wirken schwarz), Entscheidung des Nutzers: unbeleuchtete Höhlen bleiben dunkel
(D19), beleuchtete dürfen heller werden.
* **Lichtanteil**: `exposure.comp` misst neben der mittleren Helligkeit, welcher Anteil des Bildes von mehr als der
  Laterne beleuchtet ist (`E.litShare`). Grundlage ist das akkumulierte Licht (Sonne, Himmel, Abprall, leuchtende Voxel);
  die Laterne ist Direktanteil und zählt nicht. So ist die Messung verdeckungsrichtig: Lava hinter einer Wand hellt
  nichts auf. Sie hängt nicht von der Belichtung ab, es gibt also keine Rückkopplung.
* **Grenze unter Tage**: `darkMax` (1,4) steigt mit dem Lichtanteil bis `max` (`settings.json` → `renderer.autoExposure`,
  `litShare` von..bis). Der Wert kommt ein Bild später zurück. Nachts über Tage gilt weiter nur `darkMax`.
* **Lava**: leuchtende Flüssigkeiten gelten optisch als fest (`opticalFlags`): Primär-, Schatten- und Abprallstrahlen
  enden dort, sie leuchten statt den Himmel zu spiegeln. Physik und Akustik bleiben bei `materialFlags`.
  Vorsorge: In `materials.json` ist Lava bisher `solid` und leuchtete schon; der Weg gilt, sobald sie `liquid` wird.
* Messung (`scenes/caves.json` aus dem Branch `caves`): Tropfstein ohne Lichtquelle 1,40 (unverändert), Kristall 1,53,
  Magmatiefe 2,20, Leuchtgrotte 3,50, Basalthalle 1,40.
* Grenzen: Angehoben wird das ganze Bild, auch laternenbeleuchtetes Gestein im Vordergrund. **Basalthalle und Magmatiefe
  bleiben fast schwarz**: Basalt wirft nur 2,5 % des Lichts zurück (Stein 20 %), Lava hat Leuchtdichte 0,95 (Laterne 2,7).
  Das ist eine Frage von Materialfarben und Leuchtstärken, nicht der Belichtung.
* Test: `stats` nennt Belichtung und Lichtanteil, `fill <x y z> <r> <material>` setzt eine Materialkugel (z. B. Lava).

## D-R17 – Feine Voxelhalme
Rückmeldung des Nutzers: Das Gras im Wind (D-R4) wirkt wie Rauschen. Drei Ursachen: Halme springen in ganzen Voxeln
(höchstens 2), jede 0,4-m-Spalte schwingt in eigenem Zufallstakt, und über einem Knick im Halm beginnt die
Höhenzählung neu (der obere Teil blieb stehen).
* **Form**: Bis `renderer.grassBlades.range` (18 m) sehen Primärstrahlen in Ebene 0 Grasvoxel (`materials.json` →
  `"blades": true`: Gras, Samenstände, Seggen, Schilf) als bis zu 5 dünne Halme je Voxelspalte (`bladeVoxel`,
  trace.glsl), 1,4–2,6 cm breit, in Scheiben von einem Viertelvoxel. Wurzel, Spitze und Länge je Halm aus einem Hash.
  Die Voxeldaten bleiben unverändert; dahinter und in groben Ebenen gelten weiter ganze Voxel (über ¼ der Reichweite
  gestreut übergeblendet). Andere Pflanzen (Blumen, Farn) behalten ihr Voxel, gleiten aber mit.
* **Bewegung**: Jede Scheibe verschiebt sich stufenlos (∝ Höhe^1,5, sanft auf 1,95 Voxel begrenzt). Der Takt kommt aus
  einem Wellenmuster, das mit den Böen zieht (`grassWave`: 4 ebene Wellen, 1,4–4,6 m lang, Periode 64 m, dadurch
  überall auf der Welt genau) – Büschel neigen sich gemeinsam. Wegdrücken und Niedertreten wie in D-R5.
* **Gerade Halme**: `worldgen.json` → `ground.grassKinks` ist jetzt aus; die Halme neigen sich selbst.
* **Licht**: Halme nehmen das Licht der Wiese (Normale nach oben, zum Boden hin dunkler) und mitteln es über das
  Büschel (`SURFACE_GRASS` in `sameSurface`) statt je Fläche. Licht-, Schatten- und Abprallstrahlen sehen weiter ganze
  Voxel, ein Grasvoxel lässt sie aber mit `grassBlades.light` (65 %) zufällig durch, gemittelt ergibt das Halbschatten.
  Gebogene Pflanzen werden in ihrer Ruhelage beleuchtet (`Hit.bend`), sonst verschatten sich verschobene Blumen am
  unverschobenen Voxel selbst. Schnee liegt auf Halmen nur als leichte Schicht.
* **Kantenglättung**: Bewegte Halme melden ihre Lage im letzten Bild (wie Instanzen); schärfer wurde das Bild dadurch
  nicht messbar.
* **Skripte**: Böen und Pflanzenzeit stehen dort still (`Sky::update`, `windSwayTime` 0), sonst wären Vergleichsbilder nie
  gleich.
* **Kosten** (lavapipe, 640×360, Wiese füllt mehr als das halbe Bild, Werte des letzten Bildes, abwechselnd): Raymarch
  131 → 285 ms (Wiederholung 184 → 356 ms), also gut das Doppelte, übrige Pässe gleich. Zerlegung: Nachbarhalme suchen kostete fast die Hälfte des Aufschlags (jetzt
  werden erst die möglichen Spalten gesammelt), der Rest sind Strahlen, die zwischen den Halmen weiterlaufen (Halme
  schließen sich deshalb nach 3 durchquerten Grasvoxeln). **Auf echter GPU noch nicht gemessen.**
* Test: `renderer.windSway.time` mit `renderer.windSway.timeStep` (feste Zeit je Bild) für Bewegungsaufnahmen, `stats`
  nennt die Zeiten je Pass des letzten Bildes; `renderer.grassBlades.range 0` = altes Blockgras.
* Grenzen: Schatten am Boden folgen der Bewegung nicht; Bäume und Büsche bewegen sich noch nicht.

## D-R18 – Bäume im Wind
Bäume und Büsche standen bisher still. Verschobene Blattvoxel (wie beim Gras, D-R4/D-R17) hätten Krone, Äste und Stamm
auseinandergerissen und in Voxelstufen gewackelt.
* **Prinzip**: Die Voxel bleiben, wo sie sind; stattdessen wird der **Primärstrahl zurückgebogen**. Alle 4 Voxel (ferner
  seltener) liest `marchLevel` an der erreichten Stelle, wie weit der Baum dort ausgelenkt ist (`treeBend`,
  trace.glsl), und läuft um diesen Betrag versetzt weiter. Stamm, Äste und Krone bewegen sich so gemeinsam und
  stufenlos, in allen Ebenen, ohne Kopie der Baumdaten.
* **Schwingung** (`engine/render/TreeWind.*`): Jeder Baum ist ein gedämpfter Schwinger, angetrieben vom Windfeld (D-W7) an
  seiner Spitze: Eigenfrequenz ≈ 1,8/√Höhe Hz, Neigung ∝ Wind² und nach oben begrenzt, Auslenkung ∝ Höhe^1,5. Dazu
  Laubflirren (Wellen von 1–2 m, höchstens wenige cm), nicht am Stamm.
* **Karte**: 256² × 0,75 m um die Kamera (Binding 33, je Bild in Flight ein Puffer à 2 MB): Auslenkung der Spitze, Boden,
  Höhe, Flirranteil; dahinter die Änderung seit dem letzten Bild. Wo sich Kronen treffen, werden die zwei stärksten
  Bäume gemischt. Ein Job sammelt die Bäume nach je 8 m Weg aus den Spalten der Welt (`WorldGenerator::swayField`);
  die Schwingung läuft über den Wechsel weiter. Bis 65 m volle Bewegung, bis 88 m ausgeblendet.
* **Was stillsteht**: Häuser, Ruinen und Felsen halten die Krone neben sich fest (sonst schwanken Wände mit), der Hang
  oberhalb eines Baums zählt als Boden, und ein gefällter Baum (Voxel im Stamm fehlt) verbiegt nichts mehr.
  `structures.json` → `"sway"` je Struktur: 1 Laubbaum, 0,7 Nadelbaum, 2 Busch, 0 egal, < 0 starr; Vorgabe nach Generator.
* **Licht**: Beleuchtet wird die Ruhelage (`treeRestPos`), genau auf der Voxelfläche; ein Startpunkt knapp im Blatt
  machte die Kronen dunkler. Die Bewegung seit dem letzten Bild geht als Verschiebung in Lichtverlauf und
  Kantenglättung ein, dadurch rauscht bewegtes Laub nicht stärker als ruhendes.
* **Schnee**: Die Schneeschicht (D-R6) schwingt nicht mit; solange sie aktiv ist, bewegen sich Bäume nur mit 12 %.
* **Skripte**: Bäume stehen in ihrer mittleren Neigung still; `renderer.windSway.timeStep` bewegt sie für Aufnahmen.
* **Kosten**: Raymarch im nahen Wald (lavapipe, 640×360, abwechselnd je 4 Läufe, Zeiten schwanken stark) im Median 251 →
  364 ms; Schwingung aller Bäume 0,3 ms je Bild auf der CPU; Sammeljob ≈ 0,2–0,4 s alle 8 m
  im Hintergrund. **Auf echter GPU noch nicht gemessen.**
* Schalter: `renderer.treeSway.strength` (0 = aus, dann bildgleich mit vorher), `renderer.treeSway.flutter`.
* Grenzen: Schatten am Boden schwingen nicht mit; vom Spieler unter eine Krone gebaute Wände schwanken in Kronenhöhe
  mit; Kollision und Raycast (Editieren) sehen die Ruhelage.

## D-R19 – Wasser als Medium, Kamera unter Wasser (Stufe 1)
Wunsch des Nutzers (Vorschläge aus `docs/UNDERWATER.md`). Bisher: feste Dämpfung des Sichtstrahls von oben, der Grund war
gleich hell in jeder Tiefe, und eine Kamera im Wasser sah den Himmel statt der Oberfläche.
* **Medium je Gewässer** (`assets/underwater.json` → `media`): `absorb` und `scatter` je m (rot, grün, blau) für `alpine`,
  `lake`, `river`, `bog`, `sea`; Wahl nach Seecharakter (D-U3, `media.characters`: klar → `alpine`, Moorsee → `bog`), sonst Biom der
  Wasserspalte, sonst Gewässerart (`WorldGenerator::waterAt`).
  See und Meer auf Wunsch des Nutzers eher blau. Es gilt **ein** Medium je Bild: das Wasser an der Kamera, sonst das
  nächste im Umkreis von 130 m, in 1,5 s überblendet (`Game::updateWaterView`).
* **Licht** (`shaders/water.glsl`): Sonne und Himmelslicht nehmen mit der Tiefe ab, die Sonne auf ihrem gebrochenen Weg
  (`waterSunLight`, `waterSkyLight`); am Grund liegt weder Schnee noch Nässe. Dazwischen streut das Wasser Tageslicht
  zum Auge (`waterFog`, analytisch über den Strahl, zur Sonne hin heller). In Höhlen ist das Tageslicht 0: Wasser dort
  ist dunkel und spiegelt keinen Himmel mehr (ein Strahl nach oben, nur wenn die Kamera unter Tage ist).
* **Kamera im Wasser** (`U.water.y`): Der Primärstrahl läuft bis zum Spiegel. Dort wird er gebrochen (runder Ausschnitt mit
  der Welt darüber, 97°) oder total gespiegelt (Grund von oben), mit kleinen Wellen. Im Composite ersetzt das Wasser
  Dunst, Wolken und Regen.
* **Tiere** (D-R3) sind durch die Oberfläche zu sehen, tauchende von oben und die am Ufer von unten.
* **Umbau `raymarch.comp`**: `shadeHit` wird nur noch einmal am Ende aufgerufen (vorher in jedem Zweig eingesetzt; mit zwei
  weiteren stürzte `glslc` ab). Zweige wählen Ziel, Strahl, Durchlass und Zusatzlicht.
* **Kosten** (lavapipe, 640×360, schwankend): Raymarch beim Blick auf einen See rund +30 %, unter Wasser rund +40 %.
  **Auf echter GPU noch nicht gemessen.**
* Grenzen: ein Medium je Bild (Moorloch neben klarem See hat dessen Farbe), Spiegel als Ebene in Kamerahöhe (Stufen von
  Kaskaden ungenau), kein Übergang quer durchs Bild beim Auftauchen, zugefrorene Flächen von unten wie offene. Offen
  aus `docs/UNDERWATER.md`: Kaustiken, Lichtstrahlen, Schwebeteilchen, Blasen, Auftauchen, Tiefsee.

## D-R20 – Lichtnetze und Schwebeteilchen unter Wasser
Nächste Stufe der Unterwassersicht (`docs/UNDERWATER.md`, Punkte 3 und 5), vom Nutzer als Vorschau abgenommen.
* **Lichtnetze** (`waterCaustics` in `shaders/water.glsl`): Sieben Wellen lenken das Sonnenlicht ab; an einem Punkt landet das
  Licht der Stelle s, und seine Dichte ist 1 / |det(1 + f · Hesse-Matrix(s))|. Ein Schritt zurück von Punkt zu s reicht für
  dünne, geschlossene Linien; ohne ihn entstehen Kleckse. f wächst mit der Tiefe und sättigt bei etwa 2 m. Der Mittelwert
  bleibt etwa 1, das Wasser wird im Ganzen weder heller noch dunkler.
* **Schwächer** mit Tiefe und Trübung, bei tiefer Sonne, unter dichten Wolken und wo die Linien feiner als ein Pixel wären; keine unter Eis.
* **Nicht in den Lichtverlauf**: Das Netz bewegt sich, das Licht wird über viele Bilder gemittelt. Das Netz liegt deshalb
  verpackt in `gDirect.a` (`packCaustics`: Netz und volles Sonnenlicht des Punkts), und `composite.comp` wendet es auf das
  gemittelte Licht an (`causticsFactor`), nur auf dessen Sonnenanteil. Ein erster Versuch mit dem Schattenstrahl des
  Bildes rauschte in Halbschatten und zog dunkle Ränder um Blöcke.
* **Schwebeteilchen** (`waterSpecks`, in `taa.comp` an der Stelle des Regens): je 0,5-m-Zelle höchstens eines, bis 7 m,
  2,5–8,5 mm groß, langsam treibend; beleuchtet von Tageslicht nach Tiefe und Laterne. In trübem Wasser mehr.
* **Wellen exakt überall**: Alle Wellen im Wasser wiederholen sich nach 64 m (`waterPlane`, wie D-R17), auch die der
  Oberfläche von unten; vorher wären sie weit vom Ursprung ungenau geworden.
* **Kosten** (lavapipe, 640×360, abwechselnd je 4 Läufe): Lichtnetze innerhalb der Messschwankung, Teilchen rund 10 ms im
  TAA-Pass bei 400–550 ms Raymarching. **Auf echter GPU noch nicht gemessen.**
* Schalter: `renderer.waterFx.caustics` (0–1), `renderer.waterFx.specks` (Anteil der Zellen); 0 = aus.
* Grenzen: Die Netze hängen nicht vom Wind ab und passen nicht genau zu den Wellen der Oberfläche; der Anteil des Himmels am
  Licht ist fest mit 0,3 angenommen; keine Netze auf Wänden und Ästen über dem Wasser. Offen: Lichtstrahlen, Blasen,
  Wasserlinie beim Auftauchen.

## D-R21 – Wasserlinie beim Ein- und Auftauchen, Lichtstrahlen im Wasser
Bisher sprang das Bild beim Durchqueren der Oberfläche um, und das Wasser streute das Sonnenlicht überall gleich.
* **Wasserlinie** (`waterLine`, `divingAt` in `shaders/water.glsl`): Ist das Auge näher als 25 cm an der Oberfläche
  (`U.water.y` = 0,5, `Game::updateWaterView`), entscheidet jeder Pixel selbst, ob er durch Wasser sieht. Maßgeblich ist ein
  gedachter Punkt auf der „Linse“ 13 cm vor dem Auge gegen die Oberfläche mit ihren Wellen und kleinen Kräuseln. Der
  Strahl beginnt dort, auf seiner Seite der Oberfläche. Alle Pässe fragen `divingAt` statt `U.water.y` direkt. Der dunkle
  Rand mit hellem Saum kommt nach dem TAA und verdeckt die Pixeltreppe.
* **Lichtstrahlen** (`sunInWater` in `volumetric.comp`): Unter Wasser ersetzt der Sonnenanteil des Wassers den Luftdunst: mindestens
  12 Proben bis 24 m, mit den Schatten der Sonnen-Schattenkarte (D-W3) und wandernden Bahnen entlang des gebrochenen
  Lichts (`waterBeams`, Mittelwert 1). Himmelsanteil und alles jenseits von 24 m bleiben analytisch im Composite.
* **Spiegelung**: Außerhalb des Himmelsfensters läuft der Strahl nach der Oberfläche gespiegelt weiter, sonst brächen die
  Bahnen dort ab. Er braucht keinen Treffertest: Unter dem Grund liegt alles im Schatten. `raymarch.comp` lässt den
  Sonnenanteil dort weg (`gSunInVolume`).
* **Rauschen**: Gemittelt wird wie beim Dunst über etwa 8 Bilder; wo noch nichts zu mitteln ist (Bildrand bei Bewegung),
  werden dreimal so viele Proben genommen.
* **Kosten** (lavapipe, 640×360, abwechselnd je 4 Läufe): Volumetrik-Pass 15 → 22 ms, übrige Pässe innerhalb der
  Messschwankung. **Auf echter GPU noch nicht gemessen.**
* Schalter: `renderer.waterFx.shafts` (0 = aus, dann alles analytisch); auch aus bei `--volumetric 0`.
* Grenzen: Die Bahnen passen nicht genau zu den Lichtnetzen am Grund (beide aus eigenen Wellen); Schatten im Wasser fallen in
  gerader Sonnenrichtung wie am Grund, die Bahnen gebrochen; keine Tropfen auf der Linse nach dem Auftauchen. Offen: Blasen,
  Eis von unten.

## D-R22 – Gemitteltes Licht verfällt, wenn die Sonne springt
Nach einem Uhrzeitsprung (`time`, Regler, Szenen) blieb das alte Licht noch viele Bilder im Bild: mit einer Kante, wo der vorige
Bildausschnitt endete, und mit nachtgrauen Wolken am Mittagshimmel. Die Mittelung prüfte nur, ob es dieselbe Fläche ist.
* **Licht**: `U.prevCamPos.w` ist nicht mehr nur 0/1, sondern die Höchstzahl gemittelter Bilder: 3° geteilt durch die Bewegung der
  Sonne in diesem Bild. Ein Sprung ergibt 1 (nur neues Licht), Ziehen am Regler wenige Bilder, der normale Tageslauf mehrere
  hundert, also keine Änderung. Gelesen in `temporal.comp` und `volumetric.comp`; das TAA bleibt, es begrenzt die alte Farbe selbst.
* **Wolken**: `Sky::update` bekommt die Uhrzeit; weicht die Sonne um mehr als etwa 9° von der ab, mit der die Wolkenkarte gemalt ist,
  wird diese wie nach einem Kamerasprung in 17 Bildern neu gezeichnet.
* **Skripte** (Bilder nach Teleport oder Sprung entstehen dadurch 17 Bilder später, mit anderem Restrauschen): `waitload`, `--screenshot` und Szenen warten ab dem Ende dieser Neuzeichnung. Vorher zählten sie die Bilder ab dem
  Laden der Welt und nahmen nach einem Uhrzeitsprung zu früh auf.
* Verworfen: die Lichtstärke vergleichen – der Wechsel von Sonne zu Mond hätte in jeder Dämmerung sichtbar umgeschaltet.
* Grenze: Wettersprünge (`weather …` ohne Überblendung) mitteln weiter wie bisher.

## D-R23 – Luftblasen und Eis von unten
Unter Wasser fehlte Bewegung am Ort des Tauchers, und unter einer Eisdecke sah man weiter offene Wellen.
* **Blasen ohne Partikelspeicher** (`game/Bubbles.*`, `shaders/bubbles.glsl`): Das Spiel listet bis zu 16 Säulen (`U.bubbles`: Fuß, Höhe bis zum
  Spiegel, erste und letzte Abgabe, Rate, Streuung, Größe, Tempo). Jede einzelne Blase ist eine reine Funktion aus Säule, Bahn und
  Nummer; der Shader rechnet aus, welche Nummern auf dem Stück des Sichtstrahls in der Säule gerade unterwegs sind. Gezeichnet
  nach dem TAA wie die Schwebeteilchen. Kein Puffer, keine Simulation, in Aufnahmen deterministisch.
* **Quellen**: Atem (alle etwa 4 s, zwei Schübe neben dem Gesicht), mitgerissene Luft beim Sprung ins Wasser (ab 1 m/s, solange der Körper schnell sinkt), Ketten aus dem Grund (3,5-m-Raster,
  häufiger in braunem Wasser: `absorb.b`), Quelltöpfe (`springsNear`), Weißwasser unter den gelisteten Wasserfällen (dazu eine Wolke
  aus Luft, die zu fein für einzelne Blasen ist).
* **Eis von unten** (`iceFromBelow` in `ice.glsl`): gleiche Decke wie von oben (`iceClosed`, bei dünnem Eis mit der Wassertiefe aus einem
  Strahl nach unten), ohne Wellen. Das Tageslicht scheint durch, gedämpft durch Dicke und Schnee; Risse, Reif und Lufttaschen. Durch
  klares Eis bleibt das Himmelsfenster schwach sichtbar, die Sonnenscheibe wird gestreut.
* **Licht unter dem Eis**: `U.bubbleInfo.z` = Anteil des Tageslichts, der durch Eis und Schnee über der Kamera kommt; `waterSunLight`,
  `waterSkyLight` und `waterInscatter` rechnen damit, Lichtstrahlen bündeln sich darunter nicht.
* **Behoben**: Schaum und Pflanzen im obersten Wasservoxel zählen jetzt zum Wasser. Vorher lag der Spiegel unter ihnen 10 cm tiefer, und die
  Decke eines Wasserfallbeckens sprang beim Tauchen.
* **Kosten** (lavapipe, 640×360, abwechselnd je 4 × 6 Bilder): Blasen im TAA-Pass 15 → 25 ms (mehrere Atemzüge im Bild), 10 → 37 ms vor einem
  Wasserfall; das ganze Bild braucht dort 300–700 ms. Eis von unten ist nicht teurer als offene Wellen. **Auf echter GPU noch nicht gemessen.**
* Test: Szene `scenes/diving.json`; `bubbles` listet die Quellen, `bubbles breath|plunge [alter]` setzt einen Schub; `renderer.waterFx.bubbles` (Häufigkeit der
  Ketten, 0 = keine Blasen); Eis mit `--weather frost`, `set weather.ice 0.2`.
* Grenzen: Der Lichtanteil gilt für das Eis über der Kamera, nicht je Punkt. Blasen sind von oben nicht zu sehen, zeichnen keine Ringe an der
  Oberfläche und sammeln sich nicht unter dem Eis (die Lufttaschen dort sind fest). Tiere atmen keine Blasen aus.

## D-R24 – Blick durch die Portalschreine (Fernfeld-Vorstufe) und Warp der Reise
Entscheidung des Nutzers (`docs/ideas/portalschreine.md`): zuerst nur das Gelände des Ziels, die Live-Ansicht aus groben Ebenen später.
* **Gelände am Ziel** (`engine/world/FarView.*`): reine CPU-Funktion des Generators im Hintergrundjob. Feines Gitter 160² × 4 m aus dem fertigen
  Gelände (Höhe, Wasser, Bodenfarbe, Wald), dahinter 128² × 96 m aus dem Grobgelände (`broadHeights`), am Rand über etwa 100 m
  überblendet. Zwei Wörter je Zelle, 336 KB, Binding 34. Schneegrenze aus Klima und Jahreszeit des Ziels.
* **Fenster** (`shaders/portal.glsl`, in `raymarch.comp`): Trifft ein Primärstrahl die Öffnung, läuft er am Ziel weiter, gedreht wie die beiden
  Schreine zueinander stehen (hinein gegen die eine Front, hinaus entlang der anderen). Gelände als Stufen aus Voxeln gezeichnet,
  nach Entfernung gröber. Das Bild leuchtet selbst (keine Licht-History, `GPOS_INSTANCE`), gedämpft, damit Schneefelder nicht blenden.
  Wellen und ein leuchtender Saum verdecken die grobe Darstellung.
* **Welches Ziel** (`game/PortalView.cpp`): der nächste Schrein (80 m), Ziel der letzten Reise, sonst die erste offene Verbindung. Ab 30 m klärt sich das
  Bild von der Mitte her. Ohne offene Verbindung bleibt das Modell, wie es ist. Nur ein Portal ist aktiv.
* **Höhlen und Unterwasser**: nur wirbelndes Licht (`FarView::Kind::Veiled`: Ort mehr als 4 m unter dem Gelände oder unter Wasser).
* **Warp der Reise** (`shaders/portalwarp.glsl`, am Ende von `taa.comp`): ersetzt die Blende aus D-P5, gleiche Zeiten (`transitVeil()`); die UI
  schreibt nur noch das Ziel.
* Test: Szene `scenes/portal.json`; `shrine test`, `portal x y z [richtung]` zeigt einen beliebigen Ort, `renderer.portalView`,
  `renderer.portalWarp 0..1` hält den Warp fest.
* **Kosten** (lavapipe, 640×360, Schrein aus 2 m, abwechselnd je 4 × 5 Bilder): Raymarching 302 ms mit geschlossenem, 250 ms mit offenem Portal
  (die Welt hinter der Öffnung wird nicht durchsucht); Warp im TAA-Pass 7 → 12 ms. **Auf echter GPU noch nicht gemessen.**
* Verworfen: Bild des Ziels als Momentaufnahme (falsche Tageszeit, veraltet); eigenes kleines Bild in ¼ Auflösung (unnötig, siehe Kosten).
* Grenzen: Sonne, Himmel und Wetter sind die des Betrachters. Keine Häuser und einzelnen Bäume, Wald nur als Kronenhügel. Das Portal beleuchtet
  seine Umgebung nicht und spiegelt sich nicht im Wasser. Die Maße der Öffnungen stehen im Code
  (`openingOf`: Platzhalter eckig, versunkene Schreine D-U9 mit Rundbogen); ein neues Schreinmodell braucht dort eine Zeile.

## D-R25 – Reif, Schneeflocken und Bodennebel an Portalen in die Kälte
* **Wann**: nur an offenen Portalen, deren Ziel im Frost liegt: volle Stärke unter −3 °C, nichts über +1 °C (`FarView::temperature` = Klima des Ziels
  zur Jahreszeit, nicht das Wetter des Tages). Schleier-Ziele (Höhle, Unterwasser) und Schreine, die selbst unter Wasser stehen
  (`PortalView::sunken`), bleiben frei. Stärke in `U.portalPos.w`, sie wächst mit dem Öffnen des Portals.
* **Reif** (`portalFrostAt` in `weather.glsl`): fleckiger Belag am Rahmen und am Boden davor, auf Oberseiten etwas Schnee; hängt nur vom Abstand
  zur Öffnung ab, kein Zustand, keine Voxeländerung. Gilt auch für das Instanz-Modell des Platzhalters (`shadeInstance`).
* **Flocken und Nebel** (`shaders/portalcold.glsl`, in `taa.comp` nach dem TAA): Raster aus 20-cm-Zellen zieht mit dem Luftzug aus der Öffnung,
  Flocken schmelzen nach gut 3 m; flacher Nebel kriecht über den Boden. Immer auf der Seite des Betrachters.
* **Kosten** (lavapipe, 640×360, Schrein aus 2,4 m, abwechselnd je 4 × 6 Bilder): TAA-Pass 7 → 23 ms, Raymarching (≈ 240 ms) ohne messbaren
  Unterschied. Ohne kaltes Portal in der Nähe nichts. **Auf echter GPU noch nicht gemessen.**
* Test: Szene `scenes/portal.json` (`schnee`, `nacht`; `wald` = warmes Ziel ohne Reif), `renderer.portalCold 0..1` (0 = aus).
* Grenzen: Nur Optik. Es bleibt kein Schnee liegen, die Luft am Schrein wird nicht kälter (Atem, Eis, Klang), und der Luftzug bewegt kein Gras.

## D-R26 – Live-Ansicht der Portale: das Ziel als Voxel
Zweiter Schritt aus `docs/ideas/portalschreine.md` (Variante C). Statt einer zweiten Welt mit eigenem Streaming ein fester kleiner Ausschnitt:
* **Ausschnitt** (`engine/world/PortalScene.*`): sechs verschachtelte Kästen aus 12 × 8 × 12 Chunks (Ebenen 0–5, 38 m bis 1,2 km), vor den Zielschrein
  geschoben, weil man nur dorthin sieht. Der Ort bewegt sich nicht, also wird jeder Chunk einmal erzeugt (Jobs „Portalszene“, nach
  der Welt um den Spieler) und bleibt bis zum Wechsel des Ziels oder bis der Schrein weiter als 80 m weg ist. Dahinter folgt das Höhenfeld aus D-R24.
* **GPU**: dieselben Record- und Brickpuffer wie die Welt, eigener Bereich am Ende des Gridpuffers (`GpuWorld::uploadPortalGrid`), kein zweiter
  Descriptor-Set. 48–78 MB je Ziel. Das letzte Zehntel des Budgets bleibt der Welt (`canSpare`); Chunks ohne Platz erscheinen gröber. Hochladen
  mit Zeitbudget (1,5 ms bzw. 5 % der Bildzeit).
* **Shader** (`shaders/portalscene.glsl`): eigener schlanker Strahlenlauf ohne Wind, Halme, Eiszapfen. Sonne mit Schattenstrahl im Ausschnitt,
  Himmelslicht mit Voxel-AO, Emission, Schein des Portals; Wasser spiegelt den Himmel und lässt den Grund sehen. Pflanzen auf den ersten 2,5 m
  entfallen (stünden als Klötze vor der Öffnung).
* **Höhlen** sind jetzt sichtbar (`FarView::Kind::Cave`), öffnen sich aber erst, wenn alle Voxel da sind. Ziele unter Wasser bleiben verschleiert.
* **Richtung**: Auch von der Rückseite zeigt das Portal die Gegend vor dem Zielschrein, denn dort kommt man immer an.
* **Reprojektion**: Portalpixel tragen die wahre Tiefe des Ziels, das TAA verwischt beim Gehen nicht.
* **Kosten** (lavapipe, 640×360, Schrein aus 1,4 m, abwechselnd je 4 × 5 Bilder): Raymarching 316 → 322 ms, TAA 7 → 8 ms gegenüber dem
  Höhenfeld allein. Laden im Hintergrund rund 25–40 s mit 3 Threads. **Auf echter GPU noch nicht gemessen.**
* Test: Szene `scenes/portal.json`; `portal` zeigt Chunks und Speicher, `renderer.portalVoxels 0` = nur Höhenfeld.
* Verworfen: zweite `World`/`GpuWorld` ab Ebene 3 mit eigenem Durchgang (mehr Speicher und Umbau, gröberes Bild).
* Grenzen: Sonne, Himmel, Wetter, Laub- und Jahreszeitenfarben sind die des Betrachters. Keine Tiere, keine Umbauten des Spielers am Ziel. Lampen
  leuchten, beleuchten dort aber nichts. Nur ein Portal ist aktiv; bei zwei Spielern (D28) bräuchte jede Ansicht ihren Ausschnitt.

## D-R27 Fernsicht: Gelände jenseits der Voxelwelt

Hinter der gröbsten Clipmap-Ebene (± 1,6 km) kam bisher Himmel, auf Bergen sah man eine blaue Leere. Jetzt geht das Land bis 65 km weiter.

* **Daten** (`engine/world/FarField.*`): fünf ineinanderliegende Ringe zu 256² Proben (32 … 512 m Abstand, 4 … 65 km Radius), je Ring Höhe, zwei
  Materialien mit Anteil und Max-Mips. Ein Ring entsteht als Job (0,1–0,3 s, einmal je Regionalwasser-Kachel mehr) und wird neu gelesen, wenn der
  Betrachter 24 Zellen aus der Mitte ist. Ein Ring je Bild geht in einen Gerätepuffer (Binding 35, 4,4 MB).
* **`WorldGenerator::farGrid`**: dieselben Regeln wie `compose()`, aber ohne feine Hydrologie (die 2-km-Kacheln wären viel zu langsam). Abweichung
  vom fertigen Gelände im Mittel 1 m am Start, etwa 10 m im Bergland. Große Seen nur bis 128 m Probenabstand (16 km), sonst verdrängen die Ringe
  die Kacheln der Weltgenerierung aus dem Cache.
* **Bild** (`farfield.comp` nach dem Raymarching, `farfield.glsl`): nur Himmelspixel, Start am Austritt aus der gröbsten Ebene, hierarchischer Lauf
  über die Max-Mips. Eigener Pass, weil `raymarch.comp` an der Größengrenze liegt. Ergebnis ist eine Oberfläche ohne Licht-History; Dunst, Wolken,
  Regen legt der Composite darüber. Sonne mit Schattenstrahl im Höhenfeld, Wolkenschatten, Schneedecke und Schneegrenze, Jahreszeitenfarben.
* **Wald**: Die Bedeckung je Biom und Landschaftstyp folgt aus den Vegetationseinträgen (`farLooks`), geeicht an echten Chunks
  (`docs/history/rendering/tools/farcover.cpp`): Wald bedeckt von oben nur 20–45 %. Dicht wirkt er durch den schrägen Blick und die Schatten, beides
  rechnet der Shader aus dem Winkel. Einzelne Kronen, solange ein Pixel unter 7 m groß ist.
* **Entfernung**: `gAlbedo.w` (Half Float) endet bei 6,5 km; ab 5,9e4 nimmt der Composite den Abstand aus `gPos`.
* **Kosten** (lavapipe, 640×360, Riesenthron, abwechselnd 4 × 5 Bilder): Pass 23 ms bei rund 500 ms Bildzeit. **Auf echter GPU noch nicht gemessen.**
* Test: Szene `scenes/farfield.json`, `renderer.farField 0` = aus.
* Verworfen: `sampleSurfaceGrid` als Quelle (Hydrologie, Minuten je Ring); Blatt- und Grasanteile aus Dichten ohne Messung (viel zu dunkel bzw. grell).
* Grenzen: Wasser spiegelte hier nur den Himmel (seit D-R28 auch das Land); keine Flüsse, kleinen Seen, Orte. Ferne Berge warfen hier keine Schatten in die
  Voxelwelt (seit D-R30 doch). Höhen springen am Übergang im Bergland um einige Meter. Bei zwei Spielern (D28) bräuchte jede Ansicht ihre Ringe.

## D-R28 Wasser spiegelt Ufer und Berge

Offenes Wasser zeigte bisher nur den gespiegelten Himmel, am Bergsee fehlten Ufer und Hänge.

* **Ort**: `farfield.comp`, denn `raymarch.comp` liegt an der Größengrenze. Das Raymarching markiert offenes Wasser mit `gLight.a = -2` (sonst
  wie -1: Licht vollständig). Der Pass rechnet dieselbe Normale (Regenringe, Tosbecken) und denselben Fresnel-Anteil, verfolgt den Spiegelstrahl
  durch die Voxelwelt und danach durch das Fernfeld. Trifft er Land, ersetzt dessen Licht das des Himmels in `gDirect`.
* **Licht der gespiegelten Voxel**: Sonne und Himmel ohne eigenen Schattenstrahl (Wolkenschatten, seit D-R30 auch Schatten ferner Berge), Schneedecke, Emission. Dunst auf dem Weg.
* **Ferne Seen** im Fernfeld spiegeln das Land über einen zweiten, kürzeren Lauf und haben die Farbe des Wassers in der Umgebung des Betrachters.
* **Kosten** (lavapipe, 640×360, Trogsee, etwa ein Drittel Wasser, je ein Lauf): Pass 34 → 46 ms bei rund 450 ms Bildzeit. **Auf echter GPU nicht gemessen.**
* Test: `trogsee` in `scenes/farfield.json`, `renderer.waterFx.mirror 0` = nur der Himmel.
* Grenzen: Tiere und Figuren spiegelten sich hier noch nicht (seit D-R31 doch); Schatten fehlen im Spiegelbild. Eis und Wasser in Höhlen bleiben wie bisher (D-W25, D-H14).

## D-R29 Nebel leuchtet in der Dämmerung mit

Kurz nach Sonnenuntergang lag über Seen und Tälern eine schwarze Fläche: der Talnebel (D-W24), nicht das Wasser.

* **Ursache**: `ambientShade()` dimmt das Himmelslicht im Nebel nach der Bildhelligkeit, damit unter Kronen und in Höhlen kein grauer Schleier
  entsteht. Der Vergleichswert war fest (0,22, Tageslicht). In der Dämmerung ist jedes Bild dunkler, der Nebel bekam deshalb nur 8 % des Himmelslichts.
* **Jetzt** gilt als Maß, was eine offene Landschaft bei diesem Licht zeigt (0,4 × Himmelslicht + 0,2 × Sonne auf der Ebene), höchstens 0,22. Am Tag bleibt alles gleich.
  In Höhlen (`U.water.z` = 0) bleibt der feste Wert, sonst zeigt Laternenlicht dort abends einen violetten Schleier.
* Test: `trogsee` in `scenes/farfield.json` mit `hour` 19 und 5.5.

## D-R30 Ferne Berge werfen Schatten auf die Voxelwelt

Sonnenstrahlen endeten an der gröbsten Voxelebene (Standard rund 1,6 km). Bei tiefer Sonne leuchtete deshalb der Talboden, obwohl die Berge dahinter ihn verdeckten.

* **Umsetzung**: `landShadow` (trace.glsl) setzt einen Sonnenstrahl, der die Voxelwelt verlässt, im Fernfeld (D-R27) fort. `sunShadow` ruft es
  auf, es gilt also für alles, was dort Sonnenlicht abfragt (Primärtreffer, Abprall, Tiere), dazu für die Schattenkarte (`sun_shadow.comp`:
  Lichtschächte, Dunst), gespiegelte Voxel und Schaumkronen. Die Kante ist weich, weil der Strahl im Sonnenkegel streut.
* **Kosten**: Der Strahl entfällt, sobald er über dem höchsten Punkt des Fernfelds austritt. Gemessen (lavapipe, 640×360, 6 Ebenen à 16×8×16 Chunks, 18 Uhr,
  abwechselnd 4 × 4 Bilder): 406 ms ohne, 401 ms mit, also im Rauschen (± 20 ms); Shader `raymarch` + 1,4 %. **Auf echter GPU nicht gemessen.**
* **Schalter**: `renderer.farShadows` (`settings.json` und Konsole). Zum Vergleichen vorher die Uhrzeit wechseln: Das gemittelte Licht zeigt sonst
  noch die alte Einstellung.
* Test: `bergschatten` und `bergschatten_wand` in `scenes/farfield.json`.
* Grenzen: Höhen ferner Berge im Raster von 32 m und gröber. Dunst jenseits der Volumetrik kennt keine Bergschatten. Im Schlund (D-H11) aus.

## D-R31 Tiere und Figuren im Spiegelbild

* **Umsetzung**: `farfield.comp` prüft den Spiegelstrahl (D-R28) auch gegen die Voxel-Instanzen (`traceInstances`, D-R3) bis zum ersten
  Voxeltreffer. Beleuchtet wird wie im Hauptbild (`mirrorInstance`), ohne Laterne und eigene Verdeckung; ein Schattenstrahl nur für getroffene Pixel.
* **Eigener Körper**: In dritter Person spiegelt sich die ganze Figur. In der Ich-Ansicht fehlt der Kopf auch im Wasser; das Spiegelbild liegt
  dort genau unter dem Betrachter und ist kaum zu sehen.
* **Kosten** (lavapipe, 640×360, Trogsee, 12 Test-Tiere, abwechselnd 4 × 4 Bilder): Pass 82 ms ohne und mit Tieren (± 10 ms). **Auf echter GPU
  nicht gemessen.**
* Test: `instances demo 6 <höhe>` stellt Test-Tiere auf eine Welthöhe in m statt auf den Boden, z. B. auf den Trogsee (542,5 m bei `--pos -42500,543,-32500`).
* Grenzen: Tiere werden nur bis 60 m gezeichnet, also auch nur so weit gespiegelt. Wasser in Höhlen spiegelt sie nicht (eigener Weg, D-H14).

## D-R32 Büsche weichen Körpern aus

Büsche waren für Körper fest wie eine Mauer, ihre Blätter bewegten sich nur im Wind (D-R18).

* **Durchlaufen** (`World::isBrush`): Laub (`MAT_FOLIAGE`) hält Körper nicht auf, wenn höchstens 2 m darunter Boden liegt. Das trifft Büsche und
  tief hängende Zweige; höhere Kronen, Stämme und Stängel aus Holz bleiben fest. Kein neues Material, keine Änderung an den Voxeln.
  Je nach Anteil Laub im Körper bis 50 % langsamer (`brushShare`), Schritte rascheln. Der Pfadsucher der Tiere umgeht Büsche weiter.
* **Lücke** (`brushPush`, `brushGap` in `trace.glsl`): Um jeden Körper (`A.pushers`) öffnet sich das Laub, die Blätter daneben rücken auf 0,9 m
  halb so weit zur Seite, der Rest in der Lücke fällt weg (ganz verschoben verzogen sie sich zu Ringen). Gerechnet wie der Wind: Der Primärstrahl wird zurückgebogen, die Voxel bleiben stehen. Blätter ragen verschieden weit in
  die Lücke (Hash je Voxel). Lichtstrahlen gehen durch die Lücke, sonst wäre sie schwarz. Nur Pflanzen unter 3,5 m verbiegen sich.
  Je Strahl wird vorab geprüft, welche Körper in 40 m überhaupt nah genug sind (`brushAlong`), je Bildpunkt danach `brushAround`.
* **Nachfedern**: Körper ziehen den Schwinger des Buschs in Laufrichtung mit (`TreeWind::update`), dahinter schwingt er aus.
* **Kamera**: Laub näher als 0,35 m wird nicht gezeichnet; die dritte Person bleibt nicht mehr an Blättern hängen.
* **Wind für mehr Pflanzen**: Brombeere, Himbeere, Ginster, Lavendel, Heidekraut, Palmen, Bambus, Zypresse, Olive, Pinie u. a. galten als starr und
  hielten sogar Büsche daneben fest; sie haben jetzt Vorgaben je Generator (`Structures.cpp`).
* Springende Körper öffnen Büsche auch, hinterlassen aber keine Spur im Gras (`pusherVel.w`).
* Schnee (D-W49): Das Polster auf den Blättern ist ein eigenes Höhenfeld und schloss die Lücke wieder; Körper schütteln es jetzt ab (`snow_surface.comp`).
* Tiere: `CreatureSystem::groundBelow` überspringt `isBrush`, sonst lagen sie oben auf den Blättern.
* Grenzen: Der Schatten am Boden zeigt den ungestörten Busch (wie D-R18). Höchstens 16 Körper (D-W8).
* Gemessen (lavapipe, 640 × 360, Körper im Busch gegen keinen Körper): Bildzeit 625 gegen 662 ms bei ± 45 ms Streuung, also keine messbaren Mehrkosten.
  Schwinger ohne Wind: bis 10 cm mitgezogen, nach etwa 1 s ruhig. Echte GPU noch nicht gemessen.
* Test: Szene `scenes/bushes.json`; Rascheln `--audio-test 6 --pos 15.1,316.2,-51 --move 0,0,1`.
* Vergleiche mit `--compare`: Hängt die Bildzahl beim Laden anders, weichen Kanten auch ohne Änderung um 2–7 % ab. Zur Kontrolle alt gegen alt messen.

## D-R33 Brandung an Riffen und Stränden

Wunsch von underwater (D-U7, D-U16) und vom Nutzer beauftragt. Das Meer war über dem Riff glatt, Wellen kannte nur der Wind (D-W40).

* **Karte** (`engine/world/Surf.*`, `weather.json` → `surf`): 256 × 256 Zellen zu 8 m um den Spieler, im Job gerechnet, neu nach 300 m Weg oder wenn die
  Dünung um 15 cm steigt oder fällt. Tiefe aus `WorldGenerator::seaDepths` (wie das Fernfeld ohne feine Hydrologie, dazu ohne Flussmündungen und blaue Löcher: deren
  Suche baute sonst Hydrologie-Kacheln und kostete über eine Minute; jetzt 0,15–0,4 s je Karte).
* **Ankunftszeit**: Ab 10 m Tiefe läuft eine ebene Dünung, davor gilt die Eikonalgleichung mit der Wellengeschwindigkeit √(g·Tiefe) (Fast Sweeping). Die Kämme biegen
  sich von selbst zum Riff und laufen um Inseln. Tiefe Löcher im Riff ohne Verbindung nach außen senden keine Wellen.
* **Höhe**: In der Reihenfolge der Ankunft weitergegeben; Wellen steigen im Flachen, brechen ab Höhe/Tiefe `breaks`, verlieren dabei Höhe und rollen als weiße
  Walze weiter. Bei Sturm staut sich Wasser auf dem Riff (`setup`), die Walzen werden höher.
* **Offenes Meer**: 17 × 17 Punkte sehen in 32 Richtungen bis 16 km weit; Riffe und Land dämpfen, und der Blick zählt nur, wenn er tiefes Wasser erreicht (sonst
  gälte eine weite Atoll-Lagune als Meer). Lagunen bleiben ruhig, zwischen Inseln ist die Brandung klein.
* **Bild** (`shaders/surf.glsl`): Kämme stehen als Höhenfeld über dem flachen Wasser, nur für den Primärstrahl (`surfTrace`, bis 45 m in ganzen Voxeln). Schaum und
  Neigung stecken in `waterFace`, gelten also auch für die Spiegelung. Von unten verdecken Schaumflecken das Licht. Gischt in `surfspray.glsl` (Composite). Rollt ein
  Kamm über die Kamera, wird er übersprungen.
* **Plastisch** (Wunsch des Nutzers): Wo die Höhe an die Tiefe heranreicht (`surfStands`), stellt sich die Front steil auf. `surfWall` zeichnet sie als dichte Wand aus Wasser,
  dunkel am Fuß, türkis unter der dünnen Lippe, mit Strähnen; weiß sind nur Lippe und Walze. Schaum hat eine Licht- und eine Schattenseite (`surfFoamLight`), am Fuß liegt
  ein Schatten (`surfShadow`). Schaumkronen des Winds entfallen auf der Welle und werden über flachem Grund schwächer.
* Falle: `isSea` gilt nur bis 15 cm über dem Meeresspiegel; Treffer auf Kämmen meldet `raymarch.comp` deshalb selbst als Meer (`breaker`).
* Meereis (D-W45) nimmt die Dünung weg.
* Grenzen: Die Wellen sind nur sichtbar, sie heben und schieben keine Körper. Ohne Klang. Ihr Schatten fällt nur auf Wasser und Grund davor, nicht auf Land; in der Spiegelung fehlen sie als Form.
  Ein Überschlag mit Hohlraum geht nicht, je Ort gibt es nur eine Höhe.
  1 km um den Spieler, weiter draußen glattes Meer. Ein Barriereriff im Windschatten von Inseln hat bei ruhigem Wetter kaum Brandung.
* Gemessen (lavapipe, 640 × 360, am Riff, abwechselnd aus/an, je 3 × 12 Bilder nach dem Einschwingen): Bildzeit 501–537 gegen 494–528 ms, also keine messbaren
  Mehrkosten; die dichte Wand spart den Strahl zum Grund. Echte GPU noch nicht gemessen.
* Befehl `waves` nennt Dünung und höchste Welle; `waves.surf` (0 = aus), `waves.swell`. Szene `scenes/surf.json`. Karte allein in Sekunden:
  `docs/history/rendering/tools/surfmap.cpp`. Zeit in Aufnahmen: `renderer.windSway.time`.

## D-R34 Licht im Schacht blauer Löcher

Wunsch von underwater (D-U18). Das Licht im Wasser hing nur von der Tiefe ab, als läge überall offenes Meer darüber: Im Schacht war es genauso hell wie daneben,
und auch das Wasser in den Höhlen dahinter (D-H23) schimmerte vom Schacht aus blau.

* **Nur das Streulicht des Wassers** (`shaftDaylight` in `water.glsl`): Flächen finden die Wände mit ihren Strahlen selbst. Himmelslicht nach dem Öffnungswinkel der Mündung
  über dem Punkt, an der Wand knapp die Hälfte; Sonne nur, wo ihr Strahl durch die Mündung kommt, sonst ein Rest aus dem gestreuten Licht. Hinter der Wand (ab 1,2 Radien)
  fällt beides auf 6 m auf ein Drittel ab. Der Schacht gilt als Kreis, die Lappen des Umrisses sind weggelassen.
* **Entlang des Blicks** (`shaftAlong`): gewichtetes Mittel aus 10 Proben als Faktor auf die geschlossene Formel `waterInscatter`. Wer sie aufruft und nicht an der Kamera beginnt,
  setzt vorher `gWaterFrom`. Endet der Blick über dem Rand, kostet es nichts.
* **Daten**: `Game::writeShaft` fragt alle 25 m Weg `blueHolesNear`; das nächste Loch steht in `U.shaft`/`U.shaftLook` und blendet zwischen 650 und 450 m ein. Gilt auch für Karstlöcher (D-U20).
* `renderer.waterFx.shaftShade` (0 = aus).
* Grenzen: nur ein Loch zugleich. Schwefelwasserstoff-Schicht und Halokline (D-U18) fehlen noch.
* Gemessen (lavapipe, 640 × 360, im Schacht, abwechselnd aus/an, je 5 × 12 Bilder): Bildzeit im Median 427–453 ms (ohne die erste, noch ladende Messung) gegen
  433–452 ms, also keine messbaren Mehrkosten. Echte GPU noch nicht gemessen.
* Test: Szene `scenes/blue_holes.json`.

## D-R35 Gasblasen über Methanquellen, dunkle Tiefsee

Wunsch von underwater (D-U31), vom Nutzer gewählt.

* **Blasen** (`game/Bubbles`, Art `Gas`): eine Säule je Austritt aus `seepVentsNear` im Umkreis von 16 m. Stärke des Austritts → Dichte und Breite der Säule (bei `rate` 1–5 doppelt so viele
  Blasen je Sekunde, sonst liest man die Kette nicht). Die Kette schwillt an und ebbt ab; das Gas löst sich auf 20–52 m Höhe auf und erreicht aus der Tiefe nie die Oberfläche.
  In Kälte und Druck (ab 250 m, voll ab 400 m) bekommt die Blase eine weiße Haut aus Gashydrat: milchig statt klar, im Laternenlicht gut zu sehen.
  Unter 100 m Wassertiefe keine Faulgasketten mehr, sonst wären Methanquellen nicht zu erkennen.
* **Wahre Tiefe**: `WaterView::top` sucht die Wasseroberfläche in den geladenen Chunks. In der Tiefsee fand sie nur deren oberen Rand, das Wasser war so hell, als läge er im Tageslicht, und die Blasen
  verwarfen alle Austritte. Die Blasen nehmen jetzt den Wasserspiegel des Generators. Für das Licht wird zwischen 150 und 400 m Tiefe auf ihn übergeblendet. Darüber bleibt es beim alten Wert: Mit der
  wahren Tiefe waren blaue Löcher schon bei 45 m fast schwarz, die Medien sind auf das helle Bild abgestimmt.
* **Laterne**: geht unter 100 m an, wo weniger als 2 % des Tageslichts ankommen.
* Kamera unter Wasser in einem festen Block: zählt als im Wasser, vorher erschien eine Wasserlinie mitten in der Tiefe.
* `renderer.waterFx.trueDepth` (0 = altes Licht, Laterne nur wie an Land), Menge der Blasen weiter `renderer.waterFx.bubbles`.
* Geprüft: Vulkan-Validierung an der Methanquelle ohne Meldung; blaue Löcher an Kante und Grund unverändert; Kaltwasserkorallen, Hang und Schlotfeld alt gegen neu, Leuchtwesen und Glut bleiben sichtbar.
* Gemessen (lavapipe, 640 × 360, an der Methanquelle, Blasen abwechselnd aus/an, je 5 × 12 Bilder): Bildzeit 417–491 gegen 429–464 ms, also keine messbaren Mehrkosten. Echte GPU noch nicht gemessen.

## D-R36 Licht durch Blätter

Laub war für Licht undurchlässig: Kronen gegen die Sonne waren fast schwarz.

* **Gegenlicht**: Liegt die Sonne hinter einem Laubvoxel, scheint sie durch ihn hindurch, gelblicher als das reflektierte Licht (`LEAF_GLOW`, `LEAF_GLOW_TONE`). Der Schattenstrahl der Fläche
  startet dann auf der Rückseite des Voxels (`sunOnFace`); ein Aufruf bedient beide Seiten, denn jeder weitere vergrößert die Shader stark. Gilt auch am Abprallpunkt. Ein Drittel der indirekten
  Strahlen einer Laubfläche startet ebenfalls auf der Rückseite.
* **Durch die Krone**: Schatten- und Abprallstrahlen gehen mit 40 % durch einen Laubvoxel (Lücken und Blätter) und nehmen dabei seine Farbe an, je nach Jahreszeit (`leafLetsThrough`, `gLeafTint`).
* Beides ist Zufall je Bild und gilt nur für Licht, das die History mittelt (`gLeafLight`), nicht für Spiegelungen, Wasser und Fernfeld.
* `renderer.leafLight` (0 = aus). Szene `scenes/leaflight.json`.
* Verworfen: Himmelslicht auch am Abprallpunkt. Es hellte den Waldboden kaum auf (18 → 20 von 255), hätte aber überall gewirkt. Der Nutzer will den Waldboden nicht heller.
* Gemessen (lavapipe, 960 × 540, Schluchtwald, abwechselnd aus/an, je 4 × 12 Bilder): GPU 1087–1132 gegen 1085–1119 ms, also keine messbaren Mehrkosten. Echte GPU noch nicht gemessen.
* Geprüft: Schluchtwald, Buchenwald, Nadelbäume gegen die Sonne und Herbstlaub (Laub golden im Gegenlicht); nachts unverändert dunkel; Vulkan-Validierung im Wald ohne Meldung.

## D-R37 Lichtschein um sehr helle Stellen

Lava, Laternen, Kristalle und die Sonne endeten hart an der Pixelkante.

* **Letzter Pass** `bloom.comp`, auf dem fertigen Bild nach dem TAA: Dort ist alles schon geglättet (kein Flackern durch den Jitter) und auch Glühwürmchen und Funken sind drin. Ein eigenes HDR-Bild gibt
  es nicht; `unAces` kehrt die Tonkurve je Kanal um (bis etwa zum 7-Fachen von Weiß, reicht für die Farbe der Lava und begrenzt die Sonne). Wer `aces()` ändert, ändert `unAces` mit.
* **Ablauf**: Licht über der Schwelle (`threshold`, weicher Übergang) → halbe Auflösung → immer kleiner bis etwa 8 Zeilen (Gewichte 1 3 3 1) → wieder hinauf, jede Stufe nimmt die breiteren mit
  `spread` gewichtet dazu → vor der Tonkurve auf das Bild addiert, mit Dithering gegen Streifen im Dunkeln. Alle Stufen liegen in einem Bild (Bindung 40), der Schritt kommt als Push-Konstante.
* **Gleich stark bei jeder Auflösung**: Größere Bilder haben mehr schmale Stufen, die breiten behalten ihr Gewicht (Full HD gegen 540 Zeilen: höchstens 7 % Unterschied).
* **Hand und Werkzeug** direkt an der Laterne sind überstrahlt, leuchten aber nicht: `gLight.a = -3` nimmt sie aus. Leuchtende Dinge in der Hand strahlen.
* `renderer.bloom.strength` (0 = aus, Standard 0,4), `.threshold`, `.spread`. Szene `scenes/bloom.json`.
* Dabei behoben: `renderer.leafLight` (D-R36) war aus, wenn nirgends in der geladenen Welt etwas leuchtete.
* Gemessen (lavapipe, am Lavafall): 11 von 814 ms bei 960 × 540, 34 von 2441 ms bei 1920 × 1080, also rund 1,4 % des Bildes. Echte GPU noch nicht gemessen.
* Geprüft: Bildserien am Meer im Gegenlicht und beim Gehen im Wald – das Hin und Her der Helligkeit (16-Pixel-Blöcke) ist mit und ohne Schein gleich; der Schein ist dafür aus der Serie ohne Schein
  nachgerechnet, die Rechnung stimmt mit dem Shader überein. Lava, Laterne, Kristalle, Pilze, Laternengarten, Leuchtgarten unter Wasser, Abend am Meer, Schnee; Vulkan-Validierung ohne Meldung.

## D-R38 Wasser auf der Linse nach dem Auftauchen

Nach dem Auftauchen war das Bild sofort trocken.

* **Ablauf** (`wetlens.glsl`, am Ende von `taa.comp`, außerhalb der History): Ein Film läuft in einer knappen Sekunde nach unten ab, darunter bleiben kleine und große Tropfen stehen. Einige laufen ruckweise
  herunter, ziehen eine nasse Spur mit Perlen und nehmen Tropfen auf ihrem Weg mit. Nach 9 s ist alles trocken. Alles folgt aus den Sekunden seit dem Auftauchen und einem Startwert (`U.lensWater`),
  nichts wird gespeichert.
* **Was ein Tropfen zeigt**: das Bild von eben (`colorHistory`) auf dem Kopf, vier Abtastungen je Pixel, am Rand gespiegelt. Ein Bild Verzug fällt in so kleinen Flächen nicht auf.
* **Wann** (`Game::updateWetLens`): sobald die Kamera mindestens 0,15 s mehr als 5 cm unter Wasser war und wieder heraus ist. Ab 0,7 s Tauchzeit volle Menge; wer nur kurz wieder eintaucht, frischt die
  vorhandenen Tropfen auf. Ortssprünge (Portal, Teleport) trocknen ab.
* `renderer.waterFx.lens` (Menge, 0 = aus), Befehl `wetlens [<s> [hold] | off]`. Szene `scenes/wetlens.json`.
* Grenzen: in der Dunkelheit kaum zu sehen.
* Geprüft: See, Dorf bei Nacht, Höhlensee, Meer am Abend; Bildserie über 7 s; echtes Auftauchen; Schwimmen an der Oberfläche bleibt trocken; Vulkan-Validierung ohne Meldung.
* Gemessen (lavapipe, 960 × 540, abwechselnd aus/an, je 4 Einzelwerte): TAA-Pass 8,5–19,2 gegen 18,8–22,2 ms von rund 1100 ms. Echte GPU noch nicht gemessen.

## D-R39 Regen und Gischt auf der Linse

Nach D-R38 wurde die Linse nur beim Auftauchen nass; im Regen blieb sie trocken.

* **Tropfen** (`rainLens` in `wetlens.glsl`): drei Raster, jede Zelle mit eigenem Takt (3,5–8,5 s): Ein Tropfen schlägt auf, breitet sich aus, bleibt stehen, trocknet; in der nächsten Runde sitzt er woanders.
  Bei weniger Regen nehmen weniger Zellen teil, ihre Tropfen schrumpfen. Ab und zu läuft einer herunter (gleiche Läufer wie D-R38). Alles folgt aus der Zeit der Pflanzen (`U.swayTime`, in Skripten fest).
* **Wie nass** (`Game::updateRainLens` → `U.lensWater.w`, 0–1, träge: 1,2 s nass, 2,5 s trocken): Regenmenge × freier Himmel in Regenrichtung × wie sehr der Regen auf die Linse trifft
  (Fallgeschwindigkeit + Wind − eigene Bewegung gegen die Blickrichtung). Mit dem Wind im Rücken fast nichts, gegen den Wind, beim Hochschauen und Rennen viel; unter einem Dach trocken, unter Laub wenig.
* **Gischt**: nahe am Fuß von Wasserfällen (Reichweite nach Höhe und Breite, höchstens 22 m) und in der Brandung (`Surf::sprayAt`: Brecher und Aufprall an Klippen im Takt der Kämme, bis 14 m weit).
  Die CPU kennt die Kämme nur ungefähr (ohne das Rauschen entlang des Riffs).
* `renderer.waterFx.rainLens` (0 = aus), Befehl `wetlens rain <0..1>|auto`, `wetlens` nennt die Anteile. Szene `scenes/rainlens.json`.
* Gemessen (lavapipe, 960 × 540, abwechselnd aus/an, je 12 Werte): TAA-Pass im Median 277 gegen 289 ms von rund 1760 ms, weniger als die Streuung (45 ms). Echte GPU noch nicht gemessen.
* Geprüft: See mit Wind im Rücken und von vorn, Dorf bei Nacht, Wasserfall (11 m nass, 17,5 m trocken), Brandung an der Klippe (im Takt der Kämme, 14 m darüber und 25 m davor trocken), unter einem Dach trocken, Bildserie über 7 s; Vulkan-Validierung ohne Meldung.
* Grenzen: kein Schnee und kein Hagel auf der Linse.
