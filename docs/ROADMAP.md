# Roadmap

## Meilenstein 1 – Erster Playtest ✅ (Grundgerüst)

- [x] Build (CMake, FetchContent: volk, VMA, SDL3, GLM, FastNoise2, nlohmann/json, EnTT, ImGui)
- [x] Vulkan-Compute-Raymarcher mit Clipmap-LOD (6 Ebenen), Schatten, AO, Himmelssicht, Wasser, Wolken
- [x] Kubische Chunks 32³ mit Bricks, vertikal unbegrenzt, Streaming mit Hysterese
- [x] Prozedurale Welt: Wiesen, Hügel, Berge, Flüsse, Seen, Strände, Wälder, Taiga, Badlands, Mesa, Schnee
- [x] Höhlen (Kavernen + Tunnel) mit 6 Untergrundbiomen, abhängig vom Oberflächenbiom
- [x] Gebackene Strukturen: Bäume (4 Arten), Büsche, Felsen, Fachwerkhäuser, Brunnen, Laternen, Türme,
      Steinkreise, Ruinen; MagicaVoxel `.vox`-Import
- [x] Dörfer mit Wegen, POIs
- [x] Ego-Charakter: Laufen, Rennen, Schleichen, Springen, Schwimmen, Fliegen, Noclip
- [x] Welt bearbeiten (Kugel-Pinsel, Abbauen/Bauen)
- [x] Weltkarte (`--map`), automatische Screenshots für Tests

## Entwickler-Tools & Debugging

- [x] Ingame-Karte: Minimap und Vollbildkarte (M) mit Spieler, Biomen, POIs, Zoom/Verschieben, Klick-Teleport
- [x] Suche nach dem nächsten Biom, Mikrobiom oder Ort (Kartenpanel, `find`/`goto`, `--find`) mit Teleport (D-T7)
- [x] Kartenebenen: Biome, Höhe, Temperatur, Feuchte, Untergrundbiome, Höhlen-Querschnitt (Tiefe oder absolute Höhe)
- [x] `--map` mit denselben Ebenen, `--map-verify`; Screenshots mit UI (`--ui`, `--show-map`)
- [x] Debug-Konsole (`tp`, `time`, `seed`, `give`, `set`/`get`/`cvars`, `--exec`) mit Tab-Ergänzung und Verlauf
- [x] Hot-Reload der JSON-Assets und `.vox`-Modelle (Dateiwächter), Laufzeit-Patches per `set <datei>.<pfad>`
- [x] Konsole: Skripte mit Wartebefehlen (`wait`, `waitframes`, `waitload`), `--script`
- [x] Konsole: Laufzeit-Patches in die Asset-Dateien schreiben (`patches write`, Diff vorher, formatgetreu, D-T9)
- [x] Inspektor (F6, `inspect`): Voxel unter dem Fadenkreuz mit Material, Biom/Klima/Wasser/Boden/Untergrund
      (`WorldGenerator::probe`), Chunk/Brick und Zustand je LOD-Ebene; Umrisse von Voxel, Brick, Chunk im Bild
- [x] Inspektor: Zugehörigkeit zu Strukturen (Art, Variante, Drehung, Anker, Umriss), Strukturbrowser mit Vorschau und Suche (D-T10)
- [x] Karte: Höhleneingänge (`pointsOfInterest` „cave“) als eigene Markierung, Tooltip und Klick-Teleport für Orte
- [x] Profiling: Frame-/CPU-/GPU-Zeiten als Graph (F5), Job-Queue je Kategorie, Generierungszeiten je LOD-Ebene,
      Speicher, Trace-Export (Perfetto), `profile`, Tracy optional (`VOX_TRACY`)
- [x] Szenen (JSON) für Screenshot-Serien (`--scene`), Kamerapfade, Benchmarks mit JSON-Ergebnis
- [x] Vorher-Nachher-Vergleich von Bildern, Ordnern und Benchmarks (`--compare`)
- [x] Bookmarks (`scenes/bookmarks.json`, Konsole `bm`, auf der Karte)
- [x] Karteneinstellungen speichern (Ebene, Schnitt, Overlays, Minimap, Zoom, Suchziel) in `user/settings.json` (D-T8)
- [x] Offene Fenster (F1, F5, F6) und Konsolenverlauf (100 Befehle) speichern (D-T8)
- [x] Streaming beim schnellen Fliegen: Chunk-Warteliste je Ebene statt unbegrenzter Jobs, lange Nebenjobs begrenzt,
      Trace im Hintergrund schreiben (D-T11)
- [ ] Hydrologie-Kacheln in Flugrichtung vorab bauen (Worldgen), damit Worker nicht auf eine Kachel warten

## Nächste Schritte (Vorschlag, Reihenfolge offen)

### Optik & Maßstab
- [x] Voxelgröße mit Referenzbildern abgestimmt: bleibt 10 cm (D12)
- [x] Modelle nach Referenz: Baumkronen aus Blattbüscheln, größere Bäume, Grasbüschel, gedämpftes Farbrauschen (D16)
- [x] Generator-Maße unabhängig von der Voxelgröße: Entwurfseinheit 0,1 m, JSON in Metern (D22)
- [ ] Strukturen mit Einzelvoxel-Schleifen (Häuser, Nadelbaum-Etagen, Turm) für feinere Voxel auf Primitive umstellen
- [x] Temporale Akkumulation des Lichts: weiche Schatten, 1 Abprall indirektes Licht (D13)
- [x] Augenanpassung (D14), Höhennebel mit Sonnenstreuung
- [x] Anti-Aliasing: Jitter + TAA auf Farbe (D18)
- [x] Bloom: Lichtschein um sehr helle Stellen (D-R37)
- [ ] Leichtes Nachschärfen nach TAA
- [x] Abendlicht: goldene Färbung bei tiefer Sonne, Himmelsfarben aus Rayleigh/Mie-Streuung (D-W2)
- [x] Lichtdurchlässige Blätter: Kronen leuchten im Gegenlicht (D-R36); der dunkle Waldboden bleibt so, Wunsch des Nutzers
- [x] Licht von emissiven Voxeln (Laternen, Kristalle, Lava): direkt abgetastet über eine Liste leuchtender Kästen,
      ein Schattenstrahl je Pixel (D-R2); nur Ebene 0 (bis ~41 m), dahinter weiter über den Abprall
- [x] Leuchtende Voxel auch für gröbere Ebenen direkt abtasten (D-R8)
- [x] Leuchtende Voxel am Abprallpunkt (zweiter Abprall) direkt abtasten (D-R9)
- [x] Dynamische Voxel-Instanzen für Tiere/NPCs (D-R3): Modelle + Instanzen je Bild, Licht ohne History, Schatten
- [ ] Instanzen: LOD-Stufen der Modelle, im Abprall/Spiegelungen sichtbar, weiche Schatten
- [x] Windfeld mit ziehenden Böen, gleich auf CPU und GPU (`WindField`, `windAt`, Debug-Ansicht 8, Befehl `wind`; D-W7)
- [x] Gras im Wind: Biegung im Raymarcher, Ebene 0, bis 40 m (D-R4)
- [x] Feine Voxelhalme: Gras, Schilf, Seggen bis 18 m als dünne, stufenlos wehende Halme (D-R17)
- [x] Bäume und Büsche im Wind: wiegende Stämme, Äste und Kronen, flirrendes Laub (D-R18); offen: Schatten am Boden
      schwingen mit
- [x] Unterwassersicht Stufe 1: Wasser als Medium je Gewässer, Licht nach Tiefe, Kamera im Wasser mit Himmelsfenster (D-R19)
- [x] Lichtnetze am Grund und Schwebeteilchen unter Wasser (D-R20)
- [x] Wasserlinie beim Ein- und Auftauchen, Lichtstrahlen im Wasser (D-R21)
- [x] Altes Licht und graue Wolken nach einem Uhrzeitsprung behoben (D-R22)
- [x] Luftblasen unter Wasser und Eis von unten (D-R23)
- [x] Portalschreine: Blick auf das Gelände am Ziel, Warp der Reise (D-R24)
- [x] Portalschreine: Reif, Schneeflocken und Bodennebel an Portalen in die Kälte (D-R25)
- [x] Portalschreine: Live-Ansicht des Ziels als Voxel, auch in Höhlen (D-R26)
- [ ] Portalschreine: Ziele unter Wasser, Umbauten des Spielers und Tiere in der Live-Ansicht
- [x] Wasser auf der Linse nach dem Auftauchen: ablaufender Film, stehende und laufende Tropfen (D-R38)
- [x] Regen und Gischt (Wasserfall, Brandung) auf der Linse (D-R39)
- [ ] Unterwassersicht weiter: Tiefe und Biolumineszenz (`docs/UNDERWATER.md`)
- [x] Licht im Schacht blauer Löcher nach dem Öffnungswinkel der Mündung (D-R34)
- [x] Gasblasen über Methanquellen, dunkle Tiefsee mit Laterne (D-R35)
- [x] Brandung an Riffen und Stränden: Dünung biegt sich zum Flachen, bricht, rollt als Walze weiter; Gischt, Sturm (D-R33)
- [ ] Brandung: Klang (sound), Wellen heben und schieben Schwimmer (player)
- [x] Büsche: durchlaufen, Blätter weichen aus und federn nach; Wind auch für Brombeere, Ginster, Palmen, Bambus … (D-R32)
- [x] Atmosphärische Streuung (Transmittance-/Sky-View-LUT), Wolkenschicht mit Typen und Schatten, Sterne/Mond (D-W2)
- [x] `AtmosphereState` als einzige Quelle für Dunst, Nebel, Wolken, Wind, Niederschlag; Voreinstellungen und
      Tagesablauf in `weather.json`, weiche Übergänge, F1-Regler (D-W1)
- [x] Volumetrisches Licht: Lichtschächte in Dunst/Nebel, raygetracte Sonnen-Schattenkarte, halbe Auflösung (D-W3)
- [x] Volumetrische Wolken (D-W12): Richtungskarte um die Kamera, Kumulus-Kuppeln und Stratus-Decken aus der Bedeckung
- [x] Wolkenkarte je Bild mit der Drift verschieben (D-W12, `clouds_advect.comp`)
- [x] Wolken von oben/innen (D-W21): Karte über die ganze Kugel, Wolkenmeer, Gipfel in Wolken, Gelände in der Wolke
- [x] Wolken heller und plastischer: diffuses Mehrfachstreulicht, helle Kuppen von oben, sonnige Ränder von unten (D-W22)
- [ ] Wolkenschatten auch im indirekten Licht des Himmels
- [ ] Farbtreues Tonemapping für helle, gesättigte Töne (Sonnennähe wird unter ACES weißlich)
- [x] LOD-Wechsel an Ellipsoiden um die Kamera: Naht wandert stufenlos, keine Boxkanten-Wände (D17)
- [x] LOD-Übergangsband überblenden (Dithering + Farb-TAA, D18)
- [ ] Grasfarbe jenseits von Ebene 1 angleichen

### Rendering-Plan (Sitzung rendering, 2026-12-19; Spezifikationen `docs/ideas/`)
Rendering-Teile aus `jahreszeiten-flora.md` und `planet-klima.md` (B), Reihenfolge = Vorschlag:
1. - [x] **Farbkurven über das Jahr** (D-R11): `materials.json` → `"season": [[Phase, "#hex"], …]` (bis 4 Stützstellen), eigener
      Puffer neben den Materialien (GpuMaterial ist voll); im Shader nach `Sky::yearPhase` umgefärbt, später nach dem
      Phänologie-Zustand je Ort (Karte von weather). Kosten ≈ 0. Unabhängig, kann sofort starten.
2. - [x] **Laubfall** (D-R12): `"foliage"`-Fenster an den Jahreskurven → `MAT_DECIDUOUS`; Blattvoxel gelten beim
      Strahlschnitt als Luft, wenn ihr Hash über dem Belaubungsgrad liegt (alle Strahlen und Ebenen). Nadeln bleiben.
      Astskelette sind vollständig; grobe Ebenen behalten einen Zweigschleier.
3. - [x] **Fernfeld für Gebirge** (D-R27): fünf Ringe Höhenfeld bis 65 km hinter der Clipmap, eigener Pass, Wald, Fels, Schnee, Dunst.
   - [x] Wasser spiegelt Ufer und Berge (D-R28).
   - [x] Ferne Berge werfen Schatten auf die Voxelwelt (D-R30).
   - [x] Tiere und Figuren im Spiegelbild (D-R31).
   - [ ] Offen: Messung auf echter GPU.
   - [x] Schwarzer See kurz nach Sonnenuntergang: es war der Talnebel, in der Dämmerung doppelt abgedunkelt (D-R29).
4. - [x] **Laub am Boden** (D-R15): Farbschicht aus Einzelblättern auf den Oberseiten unter Laubkronen (Kronenkarte),
      Menge/Alter aus der Phänologie, Farbe aus der Herbstfarbe der Krone. Statt Höhenfeld, weil die Streu (1–5 cm)
      dünner als ein Voxel ist. Offen: Laub als Relief bei feineren Voxeln, vom Wind verwehte Haufen.
   - [ ] **Bodenauflagen mit mehreren Schichten** (ursprünglicher Plan, nur noch für dicke Auflagen nötig): Schnee-Durchgang (D-R6) zu Schichten verallgemeinern,
      Schnee liegt oben. Antworten auf die offenen Fragen der Spezifikation: (a) Kosten – Laub nur in einem kleineren
      Fenster (≈ ±25 m, 512² Spalten) und nur unter Pflanzendecke, ein gemeinsamer Durchgang für alle Schichten;
      (b) Auflösung – Höhe je 0,1-m-Spalte auf der GPU, Phänologie und Laubmenge grob (je 8-m-Zelle, Karte von weather);
      (c) Kronenfarbe – die Niederschlagskarte (D-W5) schreibt beim Abwärtsstrahl das Material der ersten Pflanzendecke
      mit. Braucht von weather: Laubmenge/-alter je Zelle.
5. - [x] **Fallende Blätter**: Partikel nach dem TAA wie Schneeflocken, Dichte aus Laubfallrate und Kronenkarte, Farbe
      aus dem Kronenmaterial, Drift mit dem Windfeld; Laub am Boden fliegt in Böen mit (D-W36).
      Frühling: blühende Kirschen und Büsche, Blütenblätter, Pusteblumen-Schirmchen, Pollen (D-W37).
      Sommerhitze: Luftflimmern, Hitzedunst, Staubwirbel (D-W38).
      Nach dem Regen: Nachtropfen, Dampf, fleckweises Trocknen (D-W39).
      Seegang: Wellen nach Wind und freier Wasserstrecke, Böenflecken, Schaumkronen (D-W40).
      Nachthimmel: Milchstraße, Mondphasen nach dem Kalender, Sternschnuppen (D-W41).
      Sandstürme in trockenen Gegenden: Staubwand, Sturm, gelber Himmel danach (D-W42).
      Wirbelstürme bei schweren Gewittern, Wasserhosen über Meer und Seen (D-W43).
      Meereis: Zufrieren, Pfannkucheneis, Schollen im Frühjahr, begehbar (D-W45), in natürlichen Formen und Größen (D-W46), Eisbrocken statt fester Schollen (D-W47).
      Schneeverwehungen hinter Hindernissen, Windrippeln, blanke Kuppen (D-W48).
      Schnee auf Ästen, herabrutschende Schneewolken (D-W49).
      Lawinen an steilen Hängen nach viel Neuschnee, im Überleben gefährlich (D-W50). Hochwasser nach Regen und Schneeschmelze, Niedrigwasser in Dürren (D-W51). Strömung in Bächen und Flüssen mit Treibgut (D-W52). Wetter vorhersehen: Luftdruck, Vorzeichen, Wetterleuchten, Wetterglas zum Bauen (D-W53). Hurrikane mit Zugbahn und Auge (D-W54). Sturmflut an den Küsten (D-W55). Ebbe und Flut mit dem Mond (D-W56). Sonnen- und Mondfinsternisse (D-W57). Sturmschäden: gestürzte Bäume, Äste, Treibholz (D-W58). Bäume stürzen im Sturm sichtbar um (D-W59). Wirbelstürme reißen Schneisen in den Wald (D-W60), an ihrem Rand kippen Bäume sichtbar um (D-W61). Der Wald wächst danach sichtbar nach (D-W62).
- [ ] **Echtes Überleben** (Plan `docs/ideas/ueberleben.md`): Wetter am Körper wird gemessen (D-W44); Lebenspunkte, Feuer, Kleidung, Hunger und Durst fehlen.
- [x] Laub und Laubfarben nach der Phänologie je Höhe statt einer Jahresphase (D-R13, nach D-W17).
- [x] Gras nach der Phänologie: Frühjahrsgrün mit dem Austrieb, braun in Winterruhe und Trockenheit (D-R14).
Weiter offen: feinere Schneespuren (mit weather), fließendes Wasser in Flüssen, Messung auf der RTX.

### Welt & Inhalte
- [x] Kronen nach Referenz: Laubballen aus kleinen Büscheln, drei Blatttöne, neue Arten Buche, Ahorn, alte Eiche (D23)
- [x] Gras aus einzelnen Halmen mit Lücken, unterschiedlich lang, geneigt (D23)
- [x] Nadelbäume (Fichte, junge Fichte, Tanne mit Schnee, Waldkiefer), Büsche (klein, groß, Wacholder) (D24)
- [x] Waldboden: Farne, Totholz, Baumstümpfe, Zweige mit Laub, Kiesel, Pilze; Blumenbüschel (Mohn, Gänseblümchen) (D24)
- [x] Gras: Büscheltypen (niedrig, normal, hoch), Hochgrasflächen, Samenstände (D24)
- [x] Strukturkatalog `--catalog` (CPU-Rendering aller Varianten)
- [x] Knorrige Stämme (Verdickungen, Furchen, Wurzelanläufe, Maserknollen, Oberflächenwurzeln), uralte Eiche, Trauerweide am Wasser (D25)
- [x] Farne länger, teils eingerollt, junge Farnschnecken; Pilzarten (Fliegenpilz mit Ring und Punkten, Steinpilz,
      Pfifferling, Totentrompete, Hexenring, Krause Glucke an Totholz); Ameisen- und Maulwurfshügel (D25)
- [x] Felsen kantig (Schnittflächen), auch ohne Moos; Moos ohne Ringmuster (D25)
- [x] Spuren im Gelände: Trampelpfade, alte Wege mit Pflasterresten, Schlammstellen und Suhlen (Senken),
      Mauerreste, kleine überwucherte Ruinen (D26)
- [ ] Efeu an Stämmen
- [x] Wassersystem: Erosion, Abfluss, Flüsse aus den Bergen mit fallendem Wasserspiegel, Bergseen und Teiche mit
      eigenem Wasserspiegel, verlandete Senken als Moor/Sumpf, Uferbiom, tieferes Meer (D27)
- [x] Wasser- und Uferpflanzen: Schilf, Rohrkolben, Seggen, Seerosen, Laichkraut, Seegras; Treibholz, Muscheln, tote
      Bäume im Moor (D27)
- [x] Echte Wasserfälle: Vorhang, Tosbecken und Abfrage `waterfallsNear` (D-G13); Schlieren laufen, Schaum flackert, Gischt am
      Fuß, aufgewühltes Becken (D-R10)
- [ ] Fließendes Wasser in Flüssen und Stromschnellen (Fließrichtung je Spalte auf der GPU)
- [x] Hydrologie-Kacheln: Übergänge an Kachelgrenzen überblenden; wasserdichte Ufer ohne Wasserwände (D-G3)
- [ ] Hydrologie-Kacheln: Laden der ersten Kacheln (16 × ~0,35 s) im Hintergrund
- [x] Landschaftsvielfalt: Vegetation in Gruppen, Lichtungen, Bodenflecken, Karrenwege mit Pfützen, Kleinrelief, Mikrobiome (D-G4)
- [ ] Weitere Mikrobiome (Lichtung mit Fingerhut, Quellmulde, Birkenhain, Wacholderheide …); echte Blütenähren für Fingerhut/Lupine
- [ ] Seltene Bauwerke als Würze: verlassenes Haus, Köhlerplatz, Wegkreuz, Hochsitz
- [ ] Mehr Biome (Wüste, Vulkan, Pilzwald)
- [ ] Größere Bauwerke (Burgen, Brücken), Innenräume, Dorfvarianten nach Biom
- [x] Erzadern (D-H15, D-H25), Untergrundseen, unterirdische Flüsse (D-H14)
- [ ] Strukturen in MagicaVoxel modellieren (`assets/models/`)

### Persistenz
- [ ] Geänderte Chunks speichern/laden (Regionsdateien, komprimiert, nur Deltas zum Generator)
- [ ] Speicherstände mit Seed und Spielerzustand

### Physik
- [ ] Fallender Sand/Kies, Einsturz nicht gestützter Bereiche (Konnektivitätsanalyse)
- [ ] Fluidsimulation (zelluläre Automaten für Wasser/Lava, nur in aktiven Regionen)
- [ ] Starrkörper für abgelöste Voxelinseln (Trümmer)

### Simulation in Stufen (LOD-Simulation)
- [ ] Makrowelt: grobes Regionsgitter (z. B. 256 m Zellen) mit Siedlungen, Fraktionen, Ressourcen, Wetter
- [ ] Ereignisse (Katastrophen, Stadtgründung, Kriege, Seuchen, Händler) als Daten mit Zustand + Zeitstempel
- [ ] Mesoebene: Agentengruppen, Wege, Handelsrouten
- [ ] „Nachziehen“: Beim Annähern werden Makrozustände deterministisch in Voxeländerungen und NPCs
      konkretisiert (z. B. Erdrutsch → Geländedelta; abgebranntes Dorf → Ruinen-Stempel)
- [ ] Nahbereich: volle Simulation von NPCs (EnTT) mit Verhalten, Tagesablauf

### NPCs & Gameplay
- [ ] Charaktermodelle (Voxel), Animation, Pfadfindung auf Voxeln
- [ ] Inventar, Abbau mit Werkzeugen, Handwerk
- [x] Wetter mit Auswirkungen: Regen-/Schneepartikel, nasse Oberflächen (Glanz, dunkler, Pfützen), Schneedecke auf
      Oberseiten mit Kanten, überdachte Stellen bleiben trocken (Niederschlagskarte, D-W5)
- [x] Blitze mit Ort: Kanal mit Verzweigung am Himmel, Wolken leuchten über dem Einschlag, Blitzlicht mit Schatten in
      der Szene, Donner mit echter Entfernung und Richtung (D-W6)
- [x] Regenringe auf Wasser und Pfützen, Spritzer (D-W11); Schnee, der sich aufbaut bzw. taut (D-W9/D-W10)
- [x] Einschläge in hohe Punkte (Bäume, Türme, Gipfel), Funken; Hagel in der Luft, am Boden und als Klang (D-W35)
- [x] Wettersimulation: Jahreszeiten, Wetterlagen nach Jahreszeit mit Frontübergängen, Temperatur/Feuchte,
      Regen oder Schnee nach Temperatur, Morgennebel, Nässe und Schneedecke über die Zeit, Schneegrenze (D-W9)
- [x] Schneehöhe in m (wächst bei Dauerschnee, setzt sich, taut), Spuren mit Rand, Bremsen im tiefen Schnee (D-W10)
- [x] Schnee als Höhenfeld im Raymarcher (liest `snowDepthAt`): echte Rinnen, Beine stecken im Schnee, Schnee auf
      Dächern und Kronen (D-R6)
- [x] Schatten und Verdeckung des Schnee-Höhenfelds (Spurwände, Kanten, D-R7)
- [ ] Einzelne Fußabdrücke aus dem Schrittzyklus (D-C7); feinere Spurkarte
- [x] Fronten, die über die Karte ziehen (D-W13): Wetterlagen verschoben nach Ort, Wolkenbank am Horizont
- [x] Kaltfronten mit Wolkenwand und Böenlinie, Warmfronten mit aufziehenden Zirren (D-W18)
- [x] Sonnenbahn nach Breitengrad und Jahreszeit (D-W14)
- [x] Regenschleier unter entfernten Schauern und Fronten (D-W15)
- [x] Regenschleier im Regen am Spieler neutral grau, Stärke nach Regenrate (D-W16)
- [x] Phänologie je Höhe: Austrieb, Färbung, Laubfall, Blüte, braunes Gras, Laubstreu; Uniforms + Leser `phenologyAt`
      (D-W17). Sichtbar wird es mit dem Rendering-Plan 1, 2, 4.
- [ ] Klima je Biom/Höhe;
      Makrosimulation (D10) setzt die Wetterlage
- [x] Wetter für den Ton: `EnvironmentProvider` aus dem `AtmosphereState` (Wind, Böen, Niederschlag, Gewitter, Nebel; D-W4)
- [ ] Wetter für den Ton: Blitz-Ereignisse mit Ort (Donner mit Laufzeit), Temperatur und Luftfeuchte im Wetterzustand

### Technik
- [x] Löcher beim Bewegen behoben: Rückfall auf gröbere Ebene, Upload-Wiederholung, Grid/Box-Synchronität (D15)
- [x] Nachladen beim Gehen: Ebenen wechseln sofort, Chunks kommen einzeln nach (D20), Messwerkzeug `--stream-test`
- [ ] Schatten/indirektes Licht wechseln an den springenden Boxgrenzen auf grobe Daten (evtl. sichtbar in 35–50 m)
- [ ] Generator beschleunigen (Erstladen ~16 s mit 3 Threads)
   - [x] Pflanzenzellen merken: feinste Ebene etwa dreimal so schnell (D-G59)
   - [x] Hydrologie-Kacheln parallel und voraus bauen: kein Stocken in neuen Gegenden (D-G60)
   - [x] Teleport ohne Standbild: das Bild läuft weiter, bis das Ziel bekannt ist (D-G61)
- [ ] Brick-Kompression (Palette 4/8 bit) – Bedarf mit Standardeinstellungen ≈ 1,2 GB
- [x] GPU-Zeiten pro Pass (F1, Log), `--features-off` zum Aufschlüsseln
- [x] Traversierung beschleunigt, indirektes Licht in halber Auflösung (D-R1)
- [x] Brick-Belegungsbits: leere 2³-Zellen überspringen (D-R1)
- [x] Direkter Folgeschritt im Brick, Inhaltsobergrenze je Ebene, Pool-Anzahl als Spezialisierungskonstante (D-R1)
- [ ] Weitere Performance (siehe `docs/history/rendering/handoff-2026-12-17.md`): Höhenkarte je Chunk-Spalte für Strahlen nach oben,
      Schattenstrahl am Abprallpunkt aus dem Bild wiederverwenden, Render-Skalierung mit TAA-Hochskalierung als
      Qualitätsstufe – zuerst auf der GTX 1660 messen
- [ ] Abdeckung statt Mehrheit in den Mip-Stufen für Laub (ferne Kronen bleiben dicht, TAA mittelt), angelehnt an
      Nanite Foliage
- [ ] Vegetation instanzieren (Modell einmal im Speicher, Chunks halten Verweise; Strahl springt ins Modell):
      weniger Speicher, schnelleres Streaming, Wind durch Biegen im Modellraum – gemeinsam mit Welt und Wetter
- [x] Tracy-Profiler einbinden (optional, CPU-Seite), Profiler-Fenster F5 mit GPU-Zeiten pro Pass
- [x] Tracy-GPU-Zonen für die Vulkan-Durchgänge (aus den vorhandenen Timestamp-Queries, D-T6)
- [ ] Chunk-Kompression im Speicher (Palette/RLE) für größere Sichtweite
- [ ] Streaming-Priorität nach Blickrichtung

### Sound (Sitzung Sound, siehe `docs/SOUND.md`)
- [x] Audio-Grundlage: miniaudio, Busse, Stimmenpool mit Virtualisierung, Lautstärken in `settings.json`, Offline-Mix (D-S1)
- [x] Schnittstellen für Verursacher: `SoundEmitter` (ECS), `SoundCauseProvider`, `EnvironmentProvider` (D-S2)
- [x] Spielergeräusche: Schritte je Untergrund und Gangart, Rascheln, Sprung, Landung, Waten, Schwimmen, Platschen,
      Abbauen/Bauen (D-S3)
- [x] Umgebungsakustik aus Voxelstrahlen: Hall/Raumklasse, Verdeckung, Unterwasser (D-S1)
- [x] Fließendes Wasser (Hydrologie, Gefälle), Höhlentropfen (Untergrundbiom, Nässe)
- [x] Test ohne Audiogerät `--audio-test`, prozedurale Platzhalter `--synth-sounds` (D-S4)
- [ ] Echte Aufnahmen (CC0) statt Platzhalter
- [x] Wind (Ausgesetztheit, Böen, Laub/Nadeln/Gras), Regen je Oberfläche, Wellen mit Anlauflänge, Donner nach Blitzen,
      Wetterdämpfung (D-S5)
- [x] Windfeld (wandernde Böen), Schritte auf nassem/verschneitem Boden, Donner aus der Richtung des Blitzes (D-S6)
- [x] Schnee als Klang: gedämpfte Schneewelt, Schneetreiben nach Wind im Gelände, Schritte nach Tiefe/Kälte (D-S8)
- [x] Hagel je Oberfläche aus dem Hagel des Wetters (D-W35), Schritte auf liegendem Hagel (D-S8)
- [ ] Tropfen nach dem Regen
- [x] Tierklänge (Reh, Rotkehlchen, Frosch, Eichhörnchen) als Platzhalter für die Tier-Entitäten (PR #19)
- [x] Waldkauz und Feldgrille (PR #25)
- [ ] Echte Aufnahmen für die Tierklänge
- [ ] Beugung über Wegsuche (Portale/Öffnungen) statt fester Obergrenze der Verdeckung
- [x] HRTF für Kopfhörer: SADIE II KU100, FFT-Faltung je Stimme, `audio.hrtf` auto/on/off, `--hrtf-test` (D-S7)
- [ ] Doppler für schnelle Quellen
- [ ] HRTF: Nahfeld (< 1 m stärkere Pegeldifferenz), Raumreflexionen aus der Richtung der Wände statt Stereo-Hall

### Welt (Sitzung Weltgenerierung, ab D-G1)
- [x] Höhleneingänge: Höhlenmund am Hang, Doline, Wurzelhöhle unter uralter Eiche, alter Stollen mit Holzrahmen,
      Meereshöhle; Gang 15–35 m hinab bis zu einer Kammer (D-G1)
- [ ] Höhleneingänge: Bachschwinde (Bach verschwindet im Berg), Höhle hinter Wasserfall, Lichtschacht-Effekt
- [x] Inspektor-Abfrage für Tools: `WorldGenerator::probe` (D-G2)

### Planet und Klima (Spezifikation `docs/ideas/planet-klima.md`, vom Nutzer vor Punkt 6–9 gezogen)
- [x] A1 Planetenkarte: Torus, Plattentektonik, Kruste, Grundhöhe, Breite, Startregion, `--planet-map` (D-G17)
- [x] A2 Klima je Zelle: Temperatur, Niederschlag, Jahresgang, Windgürtel, Kontinentalität, Regenschatten (D-G18;
      Meeresströmungen offen; Monsun im Wetter: D-W30)
- [x] A3 Umstellung: Grundhöhe und Biomwahl aus der Karte, Höhenabkühlung, Startregion; Biome, Szenen, Bookmarks neu
  - [x] A3a Grundhöhe aus der Karte, Startregion, Senken durchbrechen, Höhenbezug für Wetter (D-G19)
  - [x] A3b Biomwahl aus dem Klima (`climateAt`, Temperatur auf echte Höhe), Baum-/Schneegrenze (D-G20)
  - [x] A3c Bookmarks, Szenen, `overview.json` neu, Höhenfenster der Orte (D-G21)
- [ ] Landschaftscharakter (Spezifikation `docs/ideas/landschaftscharakter.md`, Vorrang): Landschaftsräume, Geologie,
  Catena, Mikrobiome mit Seltenheit/Größe, Bestände, Gewässerstil, Naturmonumente und Ruinen, Meer und Küste
  - [x] Landschaftsräume mit Charakter: Provinzen, Biomtausch, Artenmischung, Mikrobiome und Orte je Raum (D-G23)
  - [x] Bergland: Mittel- und Hochgebirge mit langen Hängen statt Zackenfelder (D-G24)
  - [x] Geologie-Provinzen (D-G32: Gesteinskarte, Schichten, Reliefstil)
  - [x] Einzelformen je Gestein (D-G33: Dolinen, Felsburgen, Blockmeere, Basaltsäulen, Vulkankegel, Maare, Felsenstädte, Drumlins)
  - [x] Catena: Lage am Hang wählt Mikrobiome (D-G50)
  - [ ] Mikrobiome mit Seltenheit und Größe
  - [x] Bestände: Mosaik mit vorherrschenden Arten, Urwald als Mikrobiom, uralte Bäume (D-G31)
  - [x] Gewässer: Seen aller Größen, Moore/Auen, Gewässerstil je Raum
    - [x] Regionale Wasserkarte: große Seen ohne Kachelkanten, Durchbruch/Verlandung großer Becken, Seeabfluss (D-G25)
    - [x] Gewässerstil je Landschaftsraum: Seenplatte, Moor- und Bruchland, Karst-Hochfläche (D-G26)
    - [x] Auen mit Altarmen, Auwald und Auenwiesen (D-G28)
    - [x] Trogtalseen und Karseen im Hochgebirge (D-G27)
    - [x] Verlandungszonen mit Schilfgürtel, Moore als Landschaft (D-G28)
    - [x] Verzweigte Täler statt gerader Diagonalrinnen an Hängen (D-G30)
    - [x] Große Ströme aus dem Flussnetz der Planetenkarte (D-G47)
  - [ ] Naturmonumente und Ruinen je Biom/Raum
    - [x] Ruinen: Burgen, Kapellen, Mühlen, Wüstungen, Gräber, Menhire, Stollen, Hirtenhütten, Lager, Wegzeichen (D-G35)
    - [x] Orte eingebettet: Böschungen, Bewuchs bis an die Mauer, Schutt, Zuwege, Wüstungen an einer Gasse (D-G36)
    - [x] Naturmonumente und märchenhafte Orte: heiße Quellen, versteinerter Wald, Blitzeiche, Riese, Thron, Hexenhaus, Drache (D-G37)
    - [x] Große Ruinen: Kloster mit Kreuzgang, Aquädukte, zerbrochene Brücken (D-G40)
    - [x] Grenzwall mit Graben, Wehrgang, Wachtürmen und Toren (D-G41)
    - [x] Kastelle und Kleinkastelle am Grenzwall (D-G55)
    - [x] Versunkene Hafenstädte mit Stadtmauer (D-G56); Brandung prallt an Mauern und Klippen auf (D-G57)
    - [x] Niedermoore als eigene Landschaft, 0,3 ha bis 100 km², sieben neue Biome (D-G58)
    - [x] Inselberge: Granitkuppeln, Sandsteinmonolithe, Blockburgen, Walrücken in den Ebenen warmer Länder (D-G54)
    - [ ] Dampf und Ausbrüche der Geysire (Rendering)
  - [ ] Meer und Küste
    - [x] Schelf, Steilküsten, Dünen, Watt, Schären, Strand je Gestein (D-G34)
    - [x] Neue Planetenkarte: mehr Land, Binnengebirge mit Vorland, Archipele, Karibik, Fjorde, hohe Klippen, neues Klima (D-G38, Wunsch des Nutzers)
    - [x] Portalschreine an Land: Verteilung, Urpaar, Partner, Kette der Steine, sechs Bauarten nach Klima (D-G39)
    - [x] Große Ströme, Flussdeltas und Trichtermündungen (D-G47)
    - [x] Start an der Küste: 13 km bis zum Meer (seit D-G38), Mittelgebirge und Seen in der Nähe (D-G29)
- [ ] Klimabiome mit eigener Vegetation (Wunsch des Nutzers)
  - [x] Krummholz, Tundra, Firn (D-G22)
  - [x] Steppe, Stein- und Salzwüste, Dünenmeere mit Verwehungen (D-G43)
  - [x] Lebendige Wüste (Wunsch des Nutzers): Wanderdünen (D-G51), Sandfahnen an den Kämmen (D-G52); Sandstürme und Bodentreiben: D-W42
  - [x] Savanne, Mittelmeer, Palmenküsten und Oasen (D-G42)
  - [x] Regenwald in Stockwerken, Nebelwald, Bambus (D-G43)
  - [ ] Eigene Tiere der warmen Klimate
  - **Feste Vorgabe des Nutzers: in jedem Biom mehr Abwechslung** – mehr Details, Variationen und Abweichungen, viele kleine Stellen mit eigenem Charakter in
    jedem Biom, nicht nur neue große Biome. Gilt auch für alle künftigen Biome.
    - [x] Kleinstellen: 166 Arten kleiner Flecken für alle Biome (D-G44)
    - [x] Norden und Hochgebirge: Talgletscher, Almen, Bergwald, Nordische Taiga, Frostmuster, eigene Kleinstellen (D-G45)
    - [x] Feuchte Subtropen (Lorbeerwald, Hochgrasland, Zypressensumpf) und Küstenregenwald mit eigenen Kleinstellen (D-G46)
    - [x] Ströme, Deltas, Mangroven, Salzwiesen, Weichholzauen, Galeriewälder mit eigenen Kleinstellen (D-G47)
    - [x] Moortypen: Hochmoor, Niedermoor, Erlenbruch, Strangmoor, Palsamoor, Deckenmoor, Quellmoorkuppen (D-G48)
    - [x] Badlands je Gestein, Kältewüste, Hochwüste, Vulkanland mit großen Vulkanen (D-G49)
    - [ ] Glühende Lava an der Oberfläche, Dampf über Fumarolen und Geysiren (Rendering)
    - [x] Hanglagen (Catena) und seltene Mikrobiome (D-G50)
    - [x] Seltene Mikrobiome auch für Wüsten, Lava, Moore; mehr als 255 Biome (D-G53)
- [ ] B Flussnetz über den Planeten, Fernfeld (Rendering)
  - [x] Wolken in der Höhe: von oben und innen (D-W21), Stau, Gipfelwolken und Föhn nach dem Gelände (D-W23)
  - [x] Talnebel: Nebelseen je Tal, Strahlungsnebel in der Simulation (D-W24)
  - [x] Eis und Frost: zufrierende, begehbare Gewässer, Raureif, erstarrte Wasserfälle (D-W25)
  - [x] Eiszapfen an Dachkanten und Felsüberhängen (D-W26)
  - [x] Polarlicht nach Breite und Sonnenstürmen (D-W27)
  - [x] Regenbogen, Lichtringe und Nebensonnen (D-W28)
  - [x] Geräusche auf und unter Eis: Knacken, Einbrechen, singende Seen (D-W29)
  - [x] Fahnenwolken im Lee, Wolkenbänder an Flanken, dunklerer Himmel in dünner Luft (D-W31)
  - [x] Wind im Gelände: Grate, Windschatten, Täler; Schneetreiben am Boden (D-W34)
- [x] C Jahreszeiten je Ort (Wetter)
  - [x] C1 Wettersimulation nach dem Klima am Spieler: Temperatur, Jahresgang, Niederschlag, Breite für die Sonne,
        Südhalbkugel, Tropen mit Regen-/Trockenzeit, Fronten nach Windgürtel, echter Temperaturgradient (D-W19)
  - [x] C2 Phänologie und Laubfarben je Ort (`climateAt` statt globalem Klima, Südhalbkugel, immergrün ohne Winter) (D-W20)
  - [x] Monsun aus der Geografie, Regenzeiten, Tagesgang nach Trockenheit, Meer und Sonnenstand, Nachmittagsschauer (D-W30)

### Welt mit Charakter (vom Nutzer gewünscht, 2026-12-17; Reihenfolge = Vorschlag)
Ziel: Jeder Ort soll besonders wirken, nicht wie ein Generat. Grundlage: D-G4 (Gruppen, Lichtungen, Mikrobiome).
1. - [x] **Natürliche Zusammenhänge**: Pflanzen folgen Ursachen – Erlen/Weiden an Bächen, Kiefern auf Sand, Moos auf
      der Nordseite (Stämme, Felsen), Pilze am Totholz, Wildwechsel zwischen Wasser und Wald, Trampelpfade dorthin, wo
      Tiere hingehen (Felder „Feuchte“, „Boden“, „Exposition“ je Spalte als Grundlage).
      - [x] Standortfelder Feuchte/Boden/Exposition, Arten und Bodenflecken nach Standort, Erle (D-G5)
      - [x] Moos an der Nordseite von Stämmen und Felsen, Pilze am Totholz (D-G6)
      - [x] Wildwechsel und Trampelpfade zum Wasser entlang des Abflussbaums (D-G7)
2. - [x] **Kanten und Übergänge** (D-G8; Höhengrenzen/Baumgrenze noch offen): Biomgrenzen als eigene Zonen – Waldmantel (Büsche, Jungbäume), Schilfgürtel,
      Geröllfelder am Hangfuß – statt harter Wechsel.
3. - [x] **Alter und Zerfall** (D-G9; Spuren früherer Edits warten auf Persistenz): Bäume in Altersstufen, umgestürzte Riesen mit Jungwuchs, Efeu an Ruinen, eingesunkene
      Wege, Spuren früherer Edits.
4. - [x] **Großformen** (D-G10–D-G14; Bewegung/Gischt/Klang der Wasserfälle bei Rendering/Sound): Klammen, Felsbögen, Tafelberge, Wasserfälle (mit Rendering), Karstquellen, Findlingsfelder –
      Orientierungspunkte, die man von Weitem sieht.
      - [x] Findlingsfelder, Riesenfindlinge, Felsbögen, Felsnadeln, Hoodoos als Felder von POIs (D-G10)
      - [x] Tafelberge als Geländeform vor der Hydrologie (D-G11)
      - [x] Klammen: schmale, tiefe Felsspalten, wo ein Bach einen Rücken quert (D-G12)
      - [x] Wasserfälle: Stufen in steilen Flussabschnitten, Tosbecken, Vorhang und Schaum, `waterfallsNear` (D-G13)
      - [x] Wasserfälle: Bewegung/Gischt (Rendering, D-R10)
      - [ ] Wasserfälle: Rauschen (Sound) über `waterfallsNear`
      - [x] Karstquellen: Quelltöpfe am Hangfuß, `springsNear` für Punkt 7 (D-G14)
5. - [x] **Handgemachte Bausteine**: kuratierte Vorlagen (`.vox` oder Generator-Szenen) – Einsiedlerhaus, verlassener
      Hof, Hochsitz, Köhlerplatz – passend platziert und ans Gelände angepasst.
      - [x] Eingeebnete Plätze und Ausrichtung für POIs, Hochsitz an der Waldkante, Köhlerplatz im Altbestand (D-G15)
      - [x] Einsiedlerklause am Wasser mit Kräutergarten, Bienenkörben, Bildstock (D-G16)
      - [x] Verlassener Hof mit Obstgarten, Trockenmauern, Vogelscheuche (D-G16)
      - [ ] Klang (Bienen, Köhlerfeuer) und Rauch bei Sound/Rendering
6. - [ ] **Einzigartigkeit über Seltenheit**: Seltenheitsskala; Riesenbaum, versteinerter Wald, Kristallgrotte an der
      Oberfläche, verwunschener See – nur einmal in vielen Kilometern.
7. - [ ] **Orte mit Bedeutung**: wenige gestaltete Orte (Quelltopf unter uralter Linde, Felsnadel mit Adlerhorst, Moor
      mit einzelnem toten Baum, Steinkreis im Nebel), je mit Name, eigenen Klängen (Sound) und Licht (Rendering/Wetter).
8. - [ ] **Namen und Karte**: Flur- und Ortsnamen aus Geländemerkmalen („Rabenmoor“, „Am Hohlen Stein“), auf der
      Ingame-Karte und beim Betreten als Einblendung auf dem Bildschirm (Welt liefert Namen + Gebiet per Abfrage,
      Anzeige mit Tools/UI).
9. - [x] **Licht und Atmosphäre je Ort** (mit Wetter/Rendering): Bodennebel in Senken und Mooren, Lichtschächte in
      Buchenhallen, Glühwürmchen/Leuchtpilze in feuchten Wäldern bei Nacht, Tau am Morgen – Welt liefert die Orte
      (Feuchte, Senke, Mikrobiom) als Abfrage. (D-W32, Leuchtpilze D-W33)

### Tiere und NPCs (Sitzung creatures, siehe `docs/CREATURES.md`)
- [x] Gemeinsame Bewegungsphysik für Spieler und Tiere (`Locomotion`, `updateMovement`, D-C1)
- [x] Arten aus `assets/creatures.json`: Reh, Rotkehlchen, Teichfrosch, Eichhörnchen mit Varianten (D-C2)
- [x] Utility-AI mit Bewertungskurven, Wahrnehmung mit Lärm/Licht/Deckung, Gruppenalarm (D-C3, D-C4)
- [x] Fortbewegung: Läufer, Kletterer, Vogel, Hüpfer; Spawnen nach Biom, Bäumen und Teichen
- [x] Werkzeuge: `--creature-catalog`, `--creature-test`, Konsole `creature …`, ImGui-Platzhalter
- [x] Rendering: Tiere als Voxel-Instanzen des Raymarchers (D-R3), Palettenfarben als Materialien
- [x] Mehr Platz für Instanzen (`MAX_INSTANCES` und `MAX_INSTANCE_MODELS` je 1024 statt 256)
- [ ] Klänge der Tiere in `sounds.json` (Bereich Sound): Ereignisnamen in `docs/CREATURES.md`
- [x] Schritte der Tiere aus dem Gangzyklus und dem Boden, wie bei `PlayerAudio` (D-C7)
- [x] Pfadfindung: Nav-Kacheln (0,5-m-Zellen, Bodenhöhe, freie Höhe, Wasser) + A* je Tier, Glättung (D-C5)
- [ ] Pfadfindung: Kacheln im Job statt im Hauptthread (braucht threadsichere Chunk-Kopien), Kletterer/Hüpfer, feste
      Ziele (Tränke, Schlafplatz), Fluchtziel unter mehreren Richtungen nach Erreichbarkeit wählen
- [ ] Mittlere Stufe (D10): Gruppen ohne Entitäten bis ~250 m, Wanderungen (erster Teil: Wolfsrudel, D-C37); ferne Populationen je Region
- [x] Waldkauz (nachts rufen, tagsüber in der Krone) und Feldgrille (zirpt abends/nachts bei Wärme, eigene Nahzone)
- [x] Wildschwein (Rotte mit Frischlingen) und Rotfuchs (D-C7)
- [x] Wildschweine suhlen im Schlamm der Worldgen-Suhlen (D-C8)
- [ ] Schlammiges Fell nach dem Suhlen (Variante mit dunkleren Beinen/Flanken oder Tönung je Instanz), Malbäume
- [x] Phase 1 aus `docs/CREATURES_PLAN.md`: Wald- und Rötelmaus, Feldhase, Dachs, Eichelhäher, Buntspecht, Mäusebussard;
  Heim-Orte (Mauseloch, Dachsbau, Sasse), Mäusesprung, artübergreifende Warnrufe, Gewöhnung, Klettern/Segeln (D-C10 … D-C13)
- [x] Schwimmvögel und Stockente (Phase 2, D-C14); Ufertiere suchen das Ufer wieder auf der echten Höhe
- [x] Watvögel und Graureiher mit Horst und Nestlingen (Phase 2, D-C16)
- [x] Schwimmer und Biber mit Burg und Fraßspuren (Phase 2, D-C17)
- [x] Fischotter: Tauchen nach Fisch, Rutschen, Jagd im Wasser (Phase 2, D-C18)
- [ ] Biberburg, Fraßspuren und Damm als Worldgen-Strukturen (echte Voxel, Stau)
- [x] Jahreszeit für Tiere, Winterfell (Reh, Rothirsch), Rothirsch mit Rudeln und Brunft (Phase 3, D-C19)
- [x] Rabenkrähe (Hassen, Reste von Fängen, Schlafbaum) und Igel (Einrollen, Winterschlaf) (Phase 3, D-C21)
- [x] Tiere in allen Biomen: verwandte Biome, Waldrand (D-C20)
- [x] Baby und Jungtier für alle Arten, Pflicht auch für künftige (D-C15)
- [x] Fische als Schwarm: Rotauge und Bachforelle, echte Fänge für Otter und Reiher (D-C25)
- [x] Nachtschwärmer: Zwergfledermaus und Glühwürmchen als Luftschwärme (D-C26)
- [x] Blütenbesucher: Honigbiene und Erdhummel fliegen Blüten an und kehren ins Nest zurück (D-C27)
- [x] Falter: Zitronenfalter und Tagpfauenauge, Raupen auf Pflanzen (D-C28)
- [x] Große Räuber: Wolf mit Rudeljagd (Treiber, Flankierer, Riss), Luchs mit Ansitz (D-C29)
- [x] Meeressäuger: Schweinswal, Großer Tümmler, Buckelwal mit Atembögen, Sprüngen und Blas (D-C30)
- [x] Große Wale und Haie: Blauwal, Finnwal, Pottwal, Orca, Riesenhai, Weißer Hai, Blauhai (D-C31)
- [x] Krake am Grund, Riesenkalmar, Urhai, Seeschlange (D-C32)
- [x] Mantarochen und Quallen (Ohren-, Haar-, Leuchtqualle), Meerestemperatur als Lebensraum (D-C33)
- [x] Seehund und Kegelrobbe mit Liegeplätzen an der Küste (D-C34)
- [x] Tintenfische: Gemeiner Tintenfisch am Grund, Kalmar-Schwärme (D-C35)
- [x] Rote Waldameise: Völker in den Ameisenhaufen der Welt (sonst Haufen als Requisite), Ameisenstraßen über Totholz und Stämme hinauf, Alarm (D-C38)
- [x] Turmfalke mit Rüttelflug und stufenweisem Abstieg, Jagd aus der Luft (D-C39)
- [ ] Weitere Arten nach `docs/CREATURES_PLAN.md` (Maulwurf)
- [x] Wanderungen der Wölfe: Rudel als Punkte mit Revier und Route, nah als Tiere, fern heulend (D-C37)
- [x] Tiere auf Eis: Enten, Biber, Otter und Ufertiere bei zugefrorenem Wasser (`World::isIce`, D-W25, D-C22)
- [ ] Sichtbare Baue (Erdhaufen am Dachsbau, Mauselöcher) und Spechthöhlen als Worldgen-Strukturen, die `Home` füllen
- [x] Räuber und Beute: Fuchs schleicht an und sprintet, Waldkauz stößt herab, Beute flieht vor Räubern (D-C9)
- [x] Mäusesprung des Fuchses, Warnrufe (Häher, Rotkehlchen, Eichhörnchen, Specht) beim Räuber (D-C10, D-C12)
- [ ] Mehr Jagd: Frösche schnappen Grillen (Hüpfer), Eltern verteidigen Junge (Bache greift an)
- [x] Geweihabwurf und Bast bei Reh und Rothirsch (D-C23)
- [x] Zugvögel: Anwesenheit über das Jahr, Abzug nach Süden, Kuckuck als erster Zugvogel (D-C24)
- [x] Weißstorch mit Horst auf dem höchsten Punkt und Thermik, Feldlerche mit Singflug und Bodennest (D-C36)
- [ ] Weitere Jahreszeiten: Rehbrunft, Gesang im Frühjahr, Jungtiere nur im Frühling und Sommer
- [ ] NPCs: Dorfbewohner mit Tagesablauf (Wege, Arbeit, Schlafen), Gespräche
- [x] Interaktionskarte: Körper drücken Pflanzen weg und treten sie nieder, Zurückfedern (`interactionAt`, D-W8)

### Spielfigur (Sitzung player)
- [x] Eigener Körper als Voxelfigur, sichtbar in der Ego-Sicht, mit Schatten; dritte Person (V) (D-P1)
- [x] Kamera im Kopf: Wippen nach Gangphase, Seitenneigung, Landestoß, Ducken mit niedriger Kollision, Sprint-Sichtfeld,
      Schaukeln im Wasser, Flugneigung (D-P1)
- [x] Werkzeug in der rechten Hand, Baumaterial als Block in der linken, Ausholen und Schlag beim Abbauen, Stoß beim
      Bauen; Gegenstände als Daten (`assets/items.json`) (D-P2)
- [x] Interaktionstaste E und Schnittstelle für benutzbare Objekte (ECS `Usable` + Anbieter), Hervorhebung und Hinweis;
      Tastenbelegung nach Aktionen in `assets/input.json` (D-P3)
- [x] Alle Spielertasten als Aktionen je Spielerentität nach `input.json`, Gamepad (SDL3) (D-P7, D28)
- [x] Portalschreine, Teil player (D-P5): Netz (Erwecken zu Fuß, Urpaar, Sockel, beidseitige Verbindungen), Menü mit
      Zielen und Steinen, lose Steine aufheben, Kompass im Inventar, Reise mit Blende und Nachladen; Platzhalter `shrine test`
- [x] Portalschreine: echte Schreine und Steinfundorte an Land (D-G39) und unter Wasser (D-U9) über `ShrineSource`
- [x] Portalschreine: Hallen mit Schrein im Gangnetz, Steinfundorte in Höhlen (D-H32)
- [x] Zwergenschmiede am Lavasee: fünftes Wunder, im Lavagürtel (D-H33)
- [x] Schatzkammer, Pilzgarten und Eisgrab: mittlere Orte neben den Gängen (D-H34)
- [x] Einsiedelei mit Fenster in eine Kristallhalle, versteinerter Wald (D-H35)
- [x] Eigene Klänge der Kammern: Ofen, klingende Kristalle, knarrende Steinstämme, Fälle, Eis (D-H36)
- [x] Entstehung der Höhlen: Wasser, Riss, Einsturz oder Lava formen die Gänge, gemeinsame Etagen, Bach auf der untersten (D-H37)
- [x] Rhythmus der Höhlen: Engstellen vor Hallen, Räume auf dem Weg, Ausblicke in Hallen, überall ein freier Durchgang (D-H38)
- [x] Licht und Dunst in den Höhlen: Schein von Pilzen, Kristallen und Lava in der Luft, eigene Luft je Untergrundbiom (D-H39)
- [x] Höhlenbäche und -flüsse fließen: Richtung und Tempo, Schaum und Glitzern, Sog beim Schwimmen, Plätschern (D-H40)
- [ ] Portalschreine: Klang (sound), Mitreisende (creatures), Karte (tools); Speichern
- [x] Klettern an Wänden (Ausdauer) und Leitern (Material `ladder`), Fähigkeit Klettern (D-P9)
- [ ] Leitern bauen, Kletteranimation
- [ ] Aussehen anpassen (Farben, Haare, Kleidung), Varianten für NPCs
- [x] Inventar (Stapel mit Zusatz, 24 Plätze, Fenster mit Tab, Werkzeug in die Hand) und Auswahlmenü (D-P4)
- [x] Schnellleiste; Abbauen gibt Material (Gruppen, `assets/mining.json`), Bauen verbraucht es; Werkzeug und Härte
      bestimmen das Abbautempo; Modi Überleben/Kreativ (D-P6)
- [ ] Speichern (Inventar, Schreine) – wartet auf die Persistenz
- [x] Fähigkeiten durch Tun (`assets/skills.json`): Bergbau, Holzfällen, Graben, Sammeln, Bauen, Laufen, Schwimmen;
      Ränge mit Boni auf Abbautempo, Materialverbrauch, Geh- und Schwimmtempo (D-P8)
- [ ] Weitere Fähigkeiten (Klettern, Jagen …)

## Höhlen und Untergrund (Bereich caves, Zielbild `docs/ideas/hoehlen.md`)
- [x] Höhlencode und Untergrunddaten in eigene Dateien (`Caves.cpp`, `assets/caves.json`, D-H1)
- [x] Tiefenschichten (Wurzelzone bis Glutkern) und 3D-Großregionen, 10 Untergrundbiome, Leuchtmoos/-wurzeln (D-H2)
- [x] Formenbaukasten: 15 Raumformen (Schlucht mit Felsbrücken, Lavaröhre, Schacht, Riesenkaverne, Labyrinth, Kathedrale,
      Felsnadelwald …) mit Verbindungsgängen und Wendelrampen (D-H6)
- [x] Leuchtender Himmel aus Kristallen an der Decke mancher großen Hallen, fünf Varianten (D-H7, Wunsch des Nutzers)
- [x] Untergrundbiome streng nach Klima: Sandhöhlen, Gipshöhlen, Insektenbau, Dschungelkarst (D-H8, Wunsch des Nutzers)
- [x] Unebener Lavagürtel als Barriere mit kalten Fenstern, Schwefel-, Asche- und Obsidianhöhlen (D-H9, Wunsch des Nutzers)
- [ ] Unterreiche unter dem Lavagürtel (Abschnitt 11)
- [ ] Riesenkavernen auch in groben LOD-Ebenen
- [x] Ausgestaltung: 13 Formen über Chunkgrenzen (Tropfsteine, Säulen, Vorhänge, Kristalle, Basaltsäulen, Riesenpilze,
      Wurzeln, Farne), Gesteinsbänder, Adern und Flecken je Biom (D-H4)
- [x] Kammern mit eigenem Charakter (74 in 10 Biomen), Herzstücke, Bewuchs an Wänden, neue Gesteinsmuster, mehr
      Leuchtendes (D-H5, Wunsch des Nutzers)
- [ ] Bewuchs in Wasserhöhlen; Namen besonderer Kammern auf der Karte
- [x] Echte Lava: Flüssigkeit mit bewegter Kruste, Seen mit Ufern, Ströme, Fälle, Obsidianränder (D-H10, Wunsch des Nutzers)
- [x] Der Schlund: zwei gigantische Löcher mit sieben Zonen, Wendelpfad und eigener Luft (D-H11, Wunsch des Nutzers)
- [x] Hängender Bewuchs in Höhlen und an Bäumen (D-H12, Wunsch des Nutzers)
- [ ] Schlund: Tiere und Klänge je Zone, Gefahren nach Tiefe
- [ ] Lava trifft Wasser; Hitze und Schaden (braucht Lebenspunkte)
- [x] Eingänge über Wasser: Bachschwinden und Schlucklöcher mit Höhlenbach, Wasserfällen und Höhlensee, Seegrotten,
      Unterwasserhöhlen mit Luftkammer (D-H3, Wunsch des Nutzers)
- [x] Spuren und kleine Orte: Lager, letzte Rast, Höhlenmalerei, Fossilien, Wegzeichen … (D-H13, Wunsch des Nutzers)
- [x] Untergrundseen und Höhlenflüsse mit Inseln, Wasserfällen, Eisseen und Spiegelung (D-H14, Wunsch des Nutzers)
- [x] Bergwerke hinter den alten Stollen: Sohlen, Schacht, Erzadern, drei Zustände (D-H15, Wunsch des Nutzers)
- [x] Erstes Wunder: Zwergenbrücke über eine Schlucht mit Tor, Wächtern und Pfeilerhalle (D-H17, Wunsch des Nutzers)
- [x] Zweites Wunder: Wurzelherz, Wurzelstock mit Leuchtsaft und Herzkammer in einer Kuppelhalle (D-H18, Wunsch des Nutzers)
- [x] Drittes Wunder: Spiegelsee, stiller See unter leuchtendem Himmel mit weißem Baum auf einer Insel (D-H19, Wunsch des Nutzers)
- [x] Viertes Wunder: Titanenhand, versteinerte Hand von 40 m mit einem Garten in der Handfläche (D-H20, Wunsch des Nutzers)
- [x] Katakomben unter den Kapellenruinen: Grabgänge, Beinhaus, Krypta, Stiftergruft, Durchbruch in die Höhlen (D-H21, Wunsch des Nutzers)
- [x] Schwefel, Asche, Obsidian, Frostbasalt und Gips ausgebaut: 25 neue Kammern, sieben neue Formen (D-H22, Wunsch des Nutzers)
- [x] Unterwasserhöhlen: hinter blauen Löchern und Karstlöchern, in Klippen, unter dem Meeresgrund; 13 eigene Biome, Luftglocken, versunkener Schrein (D-H23, Wunsch des Nutzers)
- [x] Schmugglerhöhle an Meeresgrotten: Steg, Boot, Waren, verborgener Gang mit Leiter zu einem Ausgang zwischen Felsen an Land (D-H24, Wunsch des Nutzers)
- [x] Erze I: gemeinsames System mit eigener 3D-Form je Sorte; Kohle, Kupfer, Zinn in Höhlen und an Felswänden (D-H25, Wunsch des Nutzers)
- [x] Erze II: Eisen, Blei, Schwefel (nahe der Lava) mit eigenen Formen (D-H26, Wunsch des Nutzers)
- [x] Erze III: Silber, Gold, Wolfram mit leuchtenden Kristallen (D-H27, Wunsch des Nutzers)
- [x] Erze IV: Obsidian am Lavagürtel, Mithril im Unterreich (D-H28, Wunsch des Nutzers)
- [x] Orte im Wandel: kleine Höhlenorte frisch verlassen, überwachsen, verschüttet, überflutet oder eingefroren (D-H29, Wunsch des Nutzers)
- [x] Vorzeichen und Spurenketten: Zeichen in den Gängen führen zu jedem Wunder (D-H30, Wunsch des Nutzers)
- [x] Spuren auch zu Bergwerken und Katakomben, Zeichen der Schmuggler an Land (D-H31, Wunsch des Nutzers)
- [ ] Orte und Bauwerke unter der Erde: Orte, weitere Wunder (Ideen: `docs/ideas/untergrund-orte.md`), später Zwergenstädte

## Unterwasser (Bereich underwater, `docs/UNDERWATER.md`)
- [x] E0: Unterwassercode und -daten in eigene Dateien (`Underwater.cpp`, `assets/underwater.json`, D-U1), bitgleich
- [x] E1: Seen und Flüsse unter Wasser: Schaar/Halde, Kolke, vier Seecharaktere, 20 Pflanzen und Funde (D-U2–D-U4)
- [x] E2: kühles Küstenmeer: Fels-, Sand-, Mischgrund mit Tang, Seegras, Muschelbänken, Riffen, Rippeln (D-U5); Schelf: D-G34
- [x] E3: Wracks und versunkene Ruinen: Kogge, Langschiff, Kahn, Turm, Säulenhalle, Kirchturm, Treibgut, Schatztruhe; `underwaterFindsNear` (D-U6)
- [x] E4: warmes Meer nach Wassertemperatur: Saumriff, Lagune, Korallengarten, Korallen (D-U7), Farbinseln (D-U8)
- [x] Versunkene Portalschreine auf dem Schelf (D-U9)
- [x] E5: Tiefsee nach Grundtiefe: Hang, Kaltwasserkorallen, Tiefseeebene, Schlotfelder, Leuchtwesen (D-U10, D-U11)
- [x] E6: Eismeer mit Eisbergfurchen, gestrandeten Eisbergen (D-U12), Treibeis (D-U13)
- [x] Canyons im Kontinentalhang (D-U14), Feinform der Seeberge (D-U15), Seeberggipfel und Schuttzungen (D-U17)
- [x] Barriereriffe und Atolle (D-U16), blaue Löcher (D-U18), Kleinrelief gegen Voxelstufen auf Lagunenböden (D-U19)
- [x] Blaue Löcher an Karstküsten der gemäßigten Zone (Gesteinskarte von worldgen, D-U20)
- [x] Schuttfächer an Canyonmündungen (D-U21)
- [x] Kaltwasserkorallen bevorzugt an Canyonwänden (D-U24), lebende Korallen direkt an der Wand (D-U26)
- [x] Tangwälder als eigener Charakter, Flora-Masken auf 64 Bit (D-U22)
- [x] Brackwasser vor kleineren Flussmündungen (D-U23; große Ströme: D-G47), Muschelbänke bis 20 m (D-U25)
- [x] Seegraswiesen als eigener Charakter auf Sand- und Mischgrund, Zostera und Neptungras (D-U27)
- [x] Maërl-Grund (Rotalgenkies) als zweite Auflage auf Sand- und Mischgrund (D-U28)
- [x] Schwammgärten am Kontinentalhang (D-U29)
- [x] Methanquellen mit Bakterienmatten, Röhrenwürmern und Muscheln (D-U30); Gasaustritte `seepVentsNear` für die Blasen (D-U31), Blasen selbst: D-R35
- [x] Vulkangrund an Basaltküsten: schwarzer Sand, Kissenlava, Lavabrocken, Säulenstümpfe (D-U32)
- [x] Lavafinger: Rücken hangabwärts im Vulkangrund (D-U33)
- [x] Strömungsrinnen mit Schillbänken, Sandwellen und Strömungsrippeln auf dem Schelf; Rippeln ohne Spaltenrauschen (D-U34)
- [x] Lavafinger nur vor junger Lava (D-U35)
- [x] Strömungsrinnen vor Flussmündungen verstärkt (D-U36)
- [x] Farbiger Schill: Schillstreu mit Herzmuscheln, Wellhorn, Schwertmuscheln (D-U37)
- [x] Strömungsrinnen in Meerengen: stärkerer Strom im schmalen Wasser (D-U38)
- [x] Schillstreu auf Muschelbänken, am Spülsaum und im Watt (D-U39)
- [ ] Ideen: Fische und Jungtiere zwischen den Mangrovenwurzeln (Mangroven: D-G47)
- [ ] Andere Bereiche: Sandinseln
      auf Atollen (worldgen), Tiefseetiere und Rifffische (creatures), Packeis (weather, D-W45)
