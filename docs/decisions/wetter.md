# Entscheidungen – Wetter & Atmosphäre (D-W)

Kurz begründet, damit spätere Änderungen bewusst passieren. Neue Einträge **unten anhängen**, fortlaufend nummeriert.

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

## D-W4 – Wetter für den Ton über den vorhandenen `EnvironmentProvider`
Die Sound-Seite hatte die Schnittstelle schon festgelegt (`audio::EnvironmentProvider::environmentAt`,
`EnvironmentState`, docs/SOUND.md). Statt einer zweiten Wetter-API übersetzt `game/WeatherEnvironment` den
`AtmosphereState` dorthin; `Game` meldet ihn in `initAudio` an, `--audio-test` mit `--weather`. Abbildung:
Wind (Richtung als Vektor, 0° = Norden/−z), Böen, Niederschlag = max(Regen, Schnee), `snow` wenn Schnee überwiegt,
Gewitter = `storm`, Nebel = Lichtverlust über 100 m auf Hörerhöhe (Bodennebel über dem Talboden + Dunst; klar ≈ 0,1,
Nebel ≈ 1). Der Wetterzustand hat noch keine Temperatur: neutraler Standard, bei Schnee unter 0 °C. Die Brücke liegt
in `game/`, damit `engine/world` und `engine/audio` nichts voneinander wissen. Offen: Blitz-Ereignisse mit Ort
(Donner mit Laufzeit), Temperatur/Luftfeuchte als Wetterfelder.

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

## D-W23 – Gelände und Wetter: Stau, Gipfelwolken, Föhn
Aus `docs/ideas/planet-klima.md` B („Wolken richten sich nach dem Gelände“). Bisher lag eine Wolkenschicht über allem,
und es regnete überall gleich.
- **Auftrieb** (`engine/world/Orography.*`): Geländehöhe minus mittlere Höhe des Geländes, über das die Luft gekommen
  ist (windaufwärts, exponentiell gewichtet, `upwindKm` 8). Geschlossene Formel: positiv an Luvhängen und auf Gipfeln,
  negativ im Lee; unabhängig vom Kartenrand und vom Standort. 64 × 64 Zellen zu 1 km um den Spieler, Zellen auf ganzen
  Kilometern, neu nach 6 km Weg (Hintergrundjob, ≈ 30 ms) oder bei 3° Winddrehung (< 1 ms).
- **Gelände** aus `WorldGenerator::broadHeights` – das Grobgelände der regionalen Wasserkarte (D-G25), ohne Hügel und
  Hydrologie, über ≈ 2 km geglättet.
- **Wirkung** (`weather.json` → `orography`), erst ab `threshold` 100 m: Aufsteigen schließt in feuchter Luft die Decke
  (`cloudUp`), macht sie schichtiger und bis doppelt so nass (`rainUp`); Absinken löst Wolken auf (`cloudDown`),
  trocknet den Regen aus (`rainDown`) und erwärmt um 3,5 °C je km (`foehnWarming`, trocken- minus feuchtadiabatisch).
- **Eine Stelle im Shader**: `orographicLift` in `frontCloudsAt`/`frontMoreAt`; Wolken, Schatten, Regenschleier und
  Himmel passen damit zusammen. Die Karte liegt gepackt (8 Bit je Zelle, 4 KB) am Ende des Atmosphären-Blocks – keine
  neue Textur, kein neues Binding. Ist die ganze Umgebung unter der Schwelle, ist der Zweig aus.
- **Am Ort**: `WeatherController::state()` ist das Wetter am Spieler (Regen, Bedeckung, Temperatur; auch für Ton und
  Boden in der Simulation), `base()` das der Region; das Frontprofil rechnet mit `base()`, sonst zählte das Gelände
  doppelt. Manuelles Wetter bleibt unverändert.
- **Windgürtel**: Der Wind der Voreinstellungen (nach Ostnordost) dreht im Passat und in den polaren Ostwinden um, wie
  die Fronten (D-W19) und der Regenschatten der Planetenkarte.
- **Kosten**: Wolken-Pass auf lavapipe ≈ +8 % mit Gelände (114 → 123 ms). `frontCloudsAt` wird dafür je Probe nur noch
  einmal gefragt (vorher zweimal), netto bleiben ≈ +4 %. RTX nicht gemessen.
- **Geprüft** mit und ohne (`orography.enabled`) im selben Lauf, Hochgebirge bei x = 259 km, z = 276 km: Wolken steigen
  am Luvhang auf, Gipfel ragen heraus, die Decke schwappt über den Grat und reißt im Lee auf (Bedeckung 0,95 → 0,57,
  Regen 0,80 → 0,36, +1,2 °C bei 430 m Absinken; im Luv Regen 0,80 → 1,00). Übersichtsszene am Start ohne sichtbaren
  Unterschied, `--weather-test` 40 Tage gleich.
- Offen: Fahnenwolken, Wolkenbänder an Flanken; Wolkenbasis bleibt für alle gleich; der Wind selbst folgt dem Gelände
  noch nicht (Düsen in Tälern, Bergwind).

## D-W24 – Talnebel; Dunst ab der Höhe der Region
Der Bodennebel war eine waagerechte Schicht auf der Höhe des Talbodens beim Spieler: Von einem Berg aus lag sie als
glatte Platte über Tälern und Hängen, tiefere Täler versanken, höhere blieben leer.
- **Nebelsee je Tal** (`engine/world/ValleyFog.*`): 64 × 64 Zellen zu 64 m um den Spieler mit der Höhe der
  Nebeloberfläche = örtlicher Talboden (tiefste Boden- oder Wasserhöhe im Umkreis von ≈ 580 m, geglättet) + `fogTop` +
  `fogValley` × 40 % des Reliefs (höchstens 90 m). Unter 15 m Relief gilt die alte Schicht, bis 50 m wird überblendet.
  Höhen aus dem fertigen Gelände (`WorldGenerator::surfaceHeights`, mit Seen), im Hintergrundjob, neu nach 512 m Weg.
- **Shader**: `fogTopAt(xz)` ersetzt die feste Höhe; nah in den Volumenproben, fern `fogDepth` in 10 Stücken, die mit
  der Entfernung wachsen (in der Höhe je Stück exakt). Karte gepackt (4 KB) am Ende des Atmosphären-Blocks, der damit
  ≈ 12 von 16 KB belegt (`static_assert`). Ohne Nebel ist der Zweig aus.
- **Neues Feld** `fogValley` (0…1) im `AtmosphereState`; Regler „Talnebel“, `fog.valleys 0` = alte Schicht.
- **Entstehung** (Wettersimulation): Strahlungsnebel in klaren, ruhigen, feuchten Nächten. Er wächst ab zwei Stunden
  nach Sonnenuntergang bis Sonnenaufgang und löst sich 1–3,5 h danach auf; Auf- und Untergang nach Breite und
  Jahreszeit. Lange Nächte fördern, trockenes Klima dämpft. Der alte Morgennebel (feste Uhrzeit, Feuchte > 0,8) kam in
  40 Testtagen nie zustande. `--weather-test` zeigt die Stunden: Start 12 von 40 Tagen, Küste 10, Wüste 0.
- **Dunst** (`hazeDensity`) nahm ab Meereshöhe 0 ab. Seit die Welt auf der Planetenkarte steht (D-G19, Start 319 m),
  blieben dort nur ≈ 2 % übrig. Er zählt jetzt ab der Bezugshöhe der Region (`climateDatum`), auch für den Ton.
  Mit den alten Dichten wirkte klares Wetter dadurch diesig (Bilder), deshalb sind alle Dichten und der Bezugswert
  des Himmels (`hazeReference`) × 0,3; die Himmelsfarben bleiben gleich. „Klar“ heißt damit ≈ 12 km Sichtweite.
- **Geprüft** (lavapipe, volle Welt): Bergland morgens 6:24 und 8:30 mit `fog.valleys` 0/1 (Kuppen ragen heraus statt
  zu versinken); Mühlbach mit Bodennebel unverändert; Dunst klar/abends/diesig/Regen gegen die alte Fassung. Offen:
  Kosten auf echter GPU, Nebel endet am Rand der geladenen Welt, Oberfläche ohne Schwaden.

## D-W25 – Eis auf Gewässern und Raureif
Der Winter kannte nur Schnee; Seen und Bäche blieben bei −14 °C offen.
- **Zustand** (`engine/world/Frost.hpp`): Eisdicke und Raureif in den acht Höhenstufen der Phänologie. Die
  Simulation rechnet sie mit (`weather.json` → `simulation.ice`): Das Wasser kühlt mit einem Tag Verzögerung ab, dann
  wächst das Eis mit der Wurzel der Kältesumme und taut linear. Ein Spieltag zählt für das Eis vier Tage, weil der
  Winter nur zehn Spieltage hat. Ohne Simulation gelten `weather.ice`/`weather.frost` überall (Voreinstellung „Frost“).
- **Drei Wasser** (`materials.json` → `"freeze"`): `water` (stehend), `water_flow` (Flüsse, Meer; Dicke × 0,6 − 8 cm),
  `water_warm` (Quelltöpfe, Höhlen; nie Eis). Der Generator wählt nach Gewässerart. Prüfungen auf Wasser im Code
  gehen deshalb über `isLiquid`, nicht über ein einzelnes Material.
- **Kein Voxelwechsel**: Eis ist ein Zustand der Wasseroberfläche. Beim Zufrieren ändern sich weder Chunks noch Uploads,
  und das Tauwetter stellt das Wasser von selbst wieder her.
- **Bild** (`shaders/ice.glsl`, Wasserzweig in `raymarch.comp`): Dünnes Eis beginnt im Flachen und in Flecken; klares Eis
  lässt den Grund durchscheinen, dickes wird stellenweise weiß, dazu Risse und Luftblasen. Beleuchtet wie der Boden,
  der Grund liefert nur seine Farbe (kein zweites Lichtsignal). Auf tragendem Eis liegt Schnee als Höhenfeld (D-R6).
  Wasserfälle erstarren, ihr Gischtnebel fehlt dann.
- **Physik** (`World::blocks`, `isIce`): Ab 6 cm trägt das Eis Spieler und Tiere. Wer im Flachen steht, steigt auf den
  Rand; wer schwimmt, wird nicht unter dem Eis festgehalten. Blankes Eis ist glatt (`Locomotion::iceGrip`), Schnee gibt
  Halt. Schritte klingen nach Eis.
- **Raureif**: In klaren, ruhigen, feuchten Frostnächten strahlt der Boden Wärme ab und wird kälter als die Luft;
  gefrierender Nebel macht am meisten. Sonne, Tauwetter und Wind nehmen ihn weg. Er liegt vor allem auf Pflanzen, weniger
  auf Oberseiten, kaum unter Dächern und Kronen.
- **Geprüft** (lavapipe, `headless.json`): See mit dünnem, dickem und verschneitem Eis, Kaskade mit Wasserfall, simulierter
  Winter (Tag 33/38/49). `scenes/overview.json` ohne Frost: 0 Bilder mit Unterschieden zur Fassung davor. Gehen mit echter
  Physik (`--audio-test --weather frost`): vom Ufer auf das Eis und zurück; ohne Frost watet die Figur in den See.
  `--weather-test 40 --weather-day 25`: See trägt ab Tag 33, Fluss ab Tag 36, eisfrei ab Tag 51.
- **Grenzen**: Zu Fuß bricht dünnes Eis nur optisch, ohne Klang. Tiere meiden zugefrorenes Wasser weiter wie offenes. Fluss-
  und Wasserfallgeräusche laufen unter dem Eis weiter (Sound), Enten schwimmen im Eis (creatures). Eiszapfen fehlen. Kosten auf echter GPU offen.

## D-W26 – Eiszapfen
- **Plätze statt Geometrie zur Laufzeit**: Beim Backen der Strukturen hängt `VoxelModel::withIcicles` unter Unterseiten,
  die nach einer Seite zum Himmel offen sind (Traufen, Giebel, Felsüberhänge), Spalten des Materials `icicle` (bis
  0,95 m, nur feinste Ebene). `structures.json` → `"icicles"` = Anteil der Spalten; gesetzt für Häuser, Ruinen,
  handgemachte Orte und Felsen.
- **Zeichnen** (`shaders/icicles.glsl`): Für alle Strahlen sind diese Voxel Luft (`leafBare`). Nur der Primärstrahl sucht
  bei Frost bis 45 m Entfernung ein bis zwei dünne, spitze Zapfen je Spalte (drei Scheiben je Voxel, Länge aus Hash,
  Gruppe und Wetter). Sie werfen keinen Schatten und haben keine Kollision. Wird die Traufe abgebaut, verschwinden sie.
- **Wachstum** (Simulation, `ice.icicleHours`): Schmelzwasser vom Schnee auf Dach und Fels, am meisten bei Sonne und
  leichtem Frost, oder gefrierender Regen. Über 0,5 °C fallen sie in Stunden ab. Zustand `weather.icicles` (0…1), je
  Höhenstufe im vierten Kanal der Froststufen.
- **Schneestreifen behoben**: Der Schneerand an Seitenflächen lag auf jedem Voxel einer Wand, wo die Niederschlagskarte
  (0,25 m) über die Dachkante reicht. Er liegt jetzt nur auf Voxeln ohne festen Voxel darüber.

## D-W27 – Polarlicht
- **Ort und Häufigkeit** (`engine/world/Aurora.*`, `atmosphere.json` → `aurora`): Ein Ring um den Pol bei 69–74° Breite, den
  Sonnenstürme bis 54° zum Äquator verbreitern (der polare Rand bleibt). Die Aktivität ist eine reine Funktion der Spielzeit: gewöhnliche Nächte,
  im Mittel alle neun Tage ein Sturm mit unruhiger Folgenacht, in der Nacht Schübe von ein bis zwei Stunden, am stärksten
  um Mitternacht. Bei 60–70° Breite ist jede Nacht etwas zu sehen, am Start (50°) an 10 von 80 Nächten.
- **Zeichnen** (`shaders/aurora.glsl`, in `skyColor`): Der Sichtstrahl läuft auf der gekrümmten Erde durch 95–350 km
  Höhe. Das Muster hängt nur vom Ort am Boden ab (Feldlinien fast senkrecht): gefaltete, dünne Bahnen entlang des Rings,
  senkrechte Strahlen entstehen von selbst. Farbe nach Höhe: grün ab 100 km, rot über 200 km, violetter Unterrand im
  Sturm. Deshalb zeigt sich am Start nur ein niedriger Schein im Norden, im hohen Norden stehen die Bahnen über einem.
- Sichtbarer Himmel 18 Schritte (je Pixel versetzt, das TAA glättet), Spiegelungen und Streulicht 5. Wolken liegen davor,
  das Licht fällt über die Himmelsstrahlen auf Schnee und Wasser. Ohne Polarlicht (Tag, falsche Breite) kostenlos.
- Kein Wetterzustand: Sonnenwind hat mit dem Wetter nichts zu tun. Regler „Polarlicht“ (F1), `sky.aurora` (−1 = nach der
  Zeit), `aurora.brightness`; `sky.latitude` setzt für Tests den Breitengrad des Himmels.
- **Geprüft** (lavapipe): Breiten 50/63/66/68 bei schwacher und starker Aktivität, über verschneitem Dorf;
  `overview.json` und eine Nacht ohne Polarlicht gegen `main`: 0 Bilder mit Unterschieden. Kosten bei vollem Himmel
  640 × 360: Raymarching 32 → 109 ms, indirektes Licht 3 → 23 ms (CPU-Rasterizer, leere Welt; eine normale Szene
  braucht dort ≈ 250 ms). Auf echter GPU offen.

## D-W28 – Regenbogen, Lichtringe, Nebensonnen
- **Regenbogen** (`shaders/optics.glsl`, `applyRainbow` im Composite nach den Regenschleiern): Haupt- (42°) und Nebenbogen
  (51°) als Funktion des Winkels zum Gegenpunkt der Sonne. Die Stärke ist das Licht, das besonnter Regen auf dem
  Sichtstrahl zurückwirft (7 Proben bis 9 km: Regen der Fronten, Vorhänge, Wolkenschatten). Er steht deshalb vor
  Bäumen und Bergen, wo dahinter Regen fällt, fehlt unter geschlossener Decke und bei hoher Sonne, wird bei
  Sonnenuntergang rot und nachts zum schwachen Mondbogen.
- **Lichtringe**: 22°-Ring mit rotem Innenrand, heller am Scheitel, Nebensonnen auf Sonnenhöhe. In gleichmäßigen
  Schleierwolken (`cloudCirrus` > 0,35), die Warmfronten vorausziehen (D-W18): Der Ring kündigt also Regen an. Gilt auch
  für den Mond. Bei hartem Frost (< −8 °C, feucht, windstill) dasselbe durch schwebende Eiskristalle in klarer Luft, dazu
  eine Lichtsäule über tiefer Sonne.
- **Schauerwetter reißt auf**: Die Wetterlage hatte die Voreinstellung „Regen“ mit geschlossener Decke, Sonne und Regen
  gab es nie zugleich. Neue Voreinstellung „Schauer“ (Quellwolken); in der Simulation türmen sich die Wolken im Schauer
  und brechen dahinter auf. Regen- und Schneestunden im Jahr bleiben gleich (94 statt 96 h, 78 h).
- **Schleierwolken**: Viel Zirrus (> 0,35) schließt sich zu einer gleichmäßigen Schicht; vorher blieben auch bei
  `cloudCirrus 1` nur Streifen. Das ändert den Himmel bei „Dunst“ leicht.
- Parameter `atmosphere.json` → `optics`, live `sky.rainbow`, `sky.halo`.
- **Geprüft** (lavapipe): Bögen am Nachmittag und bei Sonnenuntergang, Ringe um Sonne und Mond, Frostluft über Mühlbach.
  `overview.json` und eine Nacht gegen `main`: 9 von 10 Bildern gleich, die Kristallhöhle rauscht an Kanten leuchtender
  Kristalle auch ohne Änderung (die alte Fassung weicht dort zu 1,9 % von sich selbst ab, die neue zu 1,3 %). Kosten auf
  echter GPU offen.

## D-W29 – Geräusche auf und unter Eis
- **Unter Eis wird Wasser still**: `WaterFlowSounds` fragt die Eisdicke am Wasserspiegel ab (`World::iceThickness`). Bis
  zur tragenden Dicke blenden Uferwellen ganz aus, fließendes Wasser behält ein gedämpftes Gluckern (`underIce` 0,12).
- **Der See singt**: Bei Frost unter −4 °C und ab 8 cm Eis laufen Risse durch die Decke, zu hören als fallende Töne von
  einer zufälligen Stelle der Eisfläche (`ice.boom`, alle 18–80 s, weit tragend).
- **Dünnes Eis warnt**: Schritte auf Eis knapp über der Tragfähigkeit (bis zum 2,2-Fachen) lassen es knacken, je
  dünner, desto öfter (`ice.crack`). Trägt es nicht, splittert es beim Hineinwaten und Eintauchen (`ice.break`).
- Alles hängt an der Eisdicke der Simulation, keine Ambient-Schleife (Grundregel von `docs/SOUND.md`). Klänge
  synthetisch (`Synth.cpp`), Parameter `sounds.json` → `water`.
- **Geprüft** (`--audio-test`, echte Physik, Offline-Mix): See mit 25, 7,5 und 3 cm Eis und offen; Fluss bei Mühlbach mit
  und ohne Eis (Mix −30 → −47 dB). Ob die Klänge gefallen, muss auf echten Lautsprechern entschieden werden.

## D-W30 – Monsun, Regenzeiten und Tagesgang
- **Regenzeit**: In den Tropen fällt der Regen in einem Fenster des Jahres (Einsetzen rasch, Ende langsam; `rainSeason`)
  statt in einer sanften Welle. Die Jahressumme der Karte bleibt, die Trockenzeit gibt ab, was die Regenzeit bekommt.
  Am Äquator (unter 4–10°) gibt es keine Trockenzeit.
- **Monsun aus der Geografie** (`engine/world/Monsoon.*`): warme Breite, Meer Richtung Äquator, große Landmasse Richtung
  Pol (Stichproben der Planetenkarte über 14 Breitengrade). Etwa 4 % der Landfläche. Der Sommerwind dreht dort und weht
  vom Meer ins Land (Berghänge stauen ihn, D-W23), vorher staut sich Hitze, dann kommt die Wetterlage „Monsunregen“
  (eigene Voreinstellung). Sie hat außerhalb kein Gewicht, die Abfolge der Wetterlagen am Start bleibt deshalb gleich.
- **Tag und Nacht nach Ort** (`dailyRange`): größere Spanne bei Trockenheit und tief im Land, kleine an der See, kaum eine
  in der Polarnacht (Mittagshöhe der Sonne). Kälteste Stunde ist der Sonnenaufgang statt fest 3 Uhr.
- **Schauer folgen der Sonne** (`convection`): In warmer Jahreszeit sind Vormittage klar, Güsse fallen nachmittags und
  abends. In kühler Luft kommen sie wie bisher zu jeder Stunde.
- **Geprüft** (`--weather-test 40`, ein Spieljahr, alt → neu):
  | Ort | Ergebnis |
  |---|---|
  | Monsunküste (15° N, 1001 mm) | Anteil des Regens in Tag 16–31: 70 % → 98 %; Tmax vor der Regenzeit 33 → 37 °C, darin 28 °C |
  | Wüste (30° N, 79 mm) | Tag/Nacht im Sommer 9 → 16 °C |
  | Küste (50° N) | Tag/Nacht 7 → 5 °C, Regen gleich |
  | Äquator (2237 mm) | keine Trockenzeit mehr (0 h Regen in den letzten fünf Tagen → 37 h) |
  | Start | Wetterlagen gleich, Regen 94 → 88 h; Sommertage höchstens 1,1 °C wärmer, Winternächte 1 °C milder |
- `weather` druckt Regenzeit, Monsun und Tagesspanne am Ort.

## D-W31 – Fahnenwolken und Wolkenbänder an einzelnen Bergen
- **Was**: Hinter steilen Gipfeln zieht bei Wind und feuchter Luft eine zerfranste Wolkenfahne ins Lee. Nach Regen und an
  feuchten, ruhigen Tagen hängen Schwaden in zwei Höhen an den Hängen (ein und zwei Drittel des Höhenunterschieds).
- **Eigener kleiner Marsch statt Wolkenkarte** (`shaders/mountainclouds.glsl`, `applyMountainClouds` im Composite nach
  den Schichtwolken): Die Richtungskarte der Wolken (D-W12) kennt keine Entfernung; diese Wolken sind 0,2–1,6 km entfernt
  und liegen vor und hinter Hängen. Je Pixel höchstens zwei Bänder (18 Proben) und die Fahnen, deren Kugel der Strahl trifft
  (22 Proben), bis zur Oberfläche. Ohne feuchtes Wetter oder ohne Berge entfällt der Pass-Anteil ganz.
- **Gelände** (`engine/world/MountainClouds.*`): Grobgelände auf 48 × 48 Zellen zu 80 m (3 ms, Hintergrundjob, neu nach
  400 m Weg); die Hydrologie-Höhen kosteten 20 s bei 50 m mittlerer Abweichung. Nur die höchstens 6 Gipfel werden genau
  nachgemessen, weil die Fahne an der Spitze ansetzen muss. Gipfel = höchste Zelle im Umkreis von 320 m, mindestens
  110–260 m über einem Ring in 560 m Entfernung. Karte gepackt im Atmosphären-Block (jetzt 14,5 von 16 KB).
- **Wetter**: Stärke aus dem vorhandenen Zustand (Wind, Feuchte, Bedeckung, Nässe, Talnebel), keine neuen Felder. Parameter
  `weather.json` → `mountainClouds`, live `clouds.banners`, `clouds.bands`; `lift` listet Gipfel und Stärken,
  `--orography` ebenso ohne GPU.
- **Dunklerer Himmel in dünner Luft** war schon richtig: Die Himmels-LUT rechnet mit der Kamerahöhe (D-W2).
- Nicht in Spiegelungen und indirektem Licht, kein Schatten auf den Boden.
- **Geprüft** (lavapipe): Gipfel 1180 m bei x = −6219, z = 16023 (17 km südlich des Starts) mit und ohne, vormittags und
  abends; Hochgebirge bei x = 278300, z = 269000, dort quillt die Fahne eines Nachbargipfels über den Grat. `dorf`, `turm`,
  `abend` aus `overview.json` gegen `main`: gleich. Composite 13 ms ohne, 23 ms mit Fahne, 33 ms mit Bändern (von ≈ 400 ms je
  Bild, 640 × 360). Auf echter GPU offen.

## D-W32 – Stimmung je Ort: Nebelschleier, Waldlicht, Tau, Glühwürmchen
Roadmap „Welt mit Charakter“, Punkt 9. Das Wetter kannte bisher nur Region, Höhe und Relief, nicht den Boden.
- **Grundsatz** (`engine/world/PlaceMood.*`): Die Stärke folgt aus dem Ort (Feuchte, Kronen, Wasser aus `siteAt` und den
  Biomen), der Sonnenhöhe (steigend oder sinkend, gilt damit für jede Breite) und dem Wetterzustand. Keine neuen Felder
  im `AtmosphereState`, gilt auch für feste Voreinstellungen. Gelesen wird in Hintergrundjobs.
- **Nebelschleier** über Seen, Bächen, Mooren und nassen Wiesen, von Sonnenuntergang bis in den Morgen: eigene Karte (2 km,
  32-m-Zellen) im Platz der Talnebelkarte (`FogSurface`). Ist er dichter als der Nebel der Region, gibt er Dichte und
  Abfall vor, und deren Oberfläche sinkt um die Höhe, über die sie sich auf ihre eigene Dichte verdünnt (keine zweite
  Nebelart im Shader). Erster Versuch in der 64-m-Karte: schmale Flüsse versanken zwischen zwei Zellen.
- **Waldlicht**: Unter geschlossenen Kronen kommt bei tiefer Sonne feuchter Dunst dazu (`A.volume.z`, nur in der Reichweite
  der Volumetrik); die Strahlen zeichnet das vorhandene volumetrische Licht (D-W3).
- **Tau** auf Pflanzen nach klaren Nächten: silbriger Belag und einzelne Tropfen, die in der tiefen Sonne aufblitzen (`shadeHit`).
- **Glühwürmchen** in feuchten Wäldern und am Wasser, in Sommernächten über 10–15 °C ohne Wind und Regen, am meisten in den
  ersten Nachtstunden. Feste Plätze im Weltgitter, Bewegung und Blinken als Funktion der Zeit; die 40 nächsten gehen als
  Uniforms an den Shader (`placemood.glsl`, nach dem TAA wie der Regen).
- Parameter `weather.json` → `placeMood`, live `mood.*` (0 = aus), Befehl `mood`. Der Atmosphären-Block ist mit 15,2 von
  16 KB voll: Weitere Karten brauchen einen eigenen Puffer.
- Falle beim Prüfen: In Szenen vergehen zwischen zwei Aufnahmen am selben Ort nur ein, zwei Bilder. Nach dem Umschalten
  `waitframes 40`, sonst zeigen Volumetrik und TAA noch den alten Zustand.
- **Geprüft** (lavapipe): Flussaue bei x = −300, z = −1330, Wald am `erlenbach`, Wiese bei x = 44, z = −1836, jeweils mit und
  ohne; `dorf`, `turm`, `abend` aus `overview.json` mit und ohne gleich (dort zu hell, zu windig oder trocken). Kosten bei
  Nebel und 40 Glühwürmchen im Messrauschen (Bild ≈ 1,1–1,2 s auf der CPU). Auf echter GPU offen.

## D-W33 – Leuchtpilze bei Nacht
Rest von Punkt 9 der Roadmap „Welt mit Charakter“ (D-W32), abgestimmt über das Status-Issue mit worldgen und rendering.
- **Materialfeld `nightGlow`**: Emission in dunkler, feuchter Nacht, tagsüber ein gewöhnliches Material (ohne `MAT_EMISSIVE`, wird
  nass und verschneit). `PlaceMood::mushrooms` gibt die Stärke (Sonnenhöhe, Luftfeuchte oder Nässe, kein Frost), `GpuWorld::setGlow`
  schreibt die Emission einzelner Materialien in die Materialtabelle, wenn sie sich um mehr als 1 % ändert. Alle Shader und die
  Auswahl der Leuchtkästen (D-R2) lesen sie wie bisher: Die Pilze beleuchten Boden und Holz ohne neuen Lichtweg. In der Tabelle
  steht tagsüber eine Spur (1e-5), damit die Kästen schon gesammelt sind; unter 1e-4 kommen sie nicht in die Lichtliste.
- **Pilzart** `mushrooms_foxfire` (Generator `mushrooms`, `kind: foxfire`): dichte Gruppen blasser Hüte, darunter grüne Lamellen, die
  den Boden anleuchten. Nur die Hüte leuchten zu lassen wirkte weiß und ließ den Boden dunkel.
- **Vorkommen** als Begleiter (D-G6) an liegenden Stämmen, Stümpfen, Baumleichen und umgestürzten Riesen, feucht und in alten
  Beständen; Urwälder haben die meisten. Am Ende der Begleiterlisten angehängt, die übrigen Begleiter bleiben an ihrem Platz.
- Regler `mood.mushrooms` (0 = aus), `mood` zeigt die Stärke.
- **Geprüft** (lavapipe): Nadelurwald (−16, −1150) und Buchen-Urwald nachts mit und ohne Laterne und am Tag; Validierung ohne
  Meldungen zur neuen Übertragung; Kosten im Messrauschen. Auf echter GPU offen.

## D-W34 – Wind im Gelände und Schneetreiben
Der Wind war überall gleich stark und wehte überall in dieselbe Richtung. Jetzt formt ihn das Gelände.
- **Modell** (`engine/world/TerrainWind.*`): 12 × 12 Punkte zu 40 m um den Spieler, je Punkt der mittlere Wind am Ort.
  Grate und Gipfel beschleunigen (Höhe über dem Gelände vor und hinter ihnen, vier Maßstäbe von 80 bis 640 m, höchstens gut
  doppelt), Mulden bremsen, im Lee fehlt nach der Steigung zum Horizont gegen den Wind bis zu 75 %. Täler (Krümmung des
  Geländes in 160 und 320 m) behalten nur den Anteil längs ihrer Achse, enge und tiefe werden dabei schneller.
- **Eine Quelle**: `WindField::at` und `windAt` (Shader) lesen dieselben gepackten Punkte; Gras, Bäume, Regen, Schnee und
  Windgeräusche folgen ohne eigenen Code. Am Rand der Karte geht der Wind in den der Region über. Regen und Schnee
  treiben mit dem Wind am Spieler. Wolken, Fronten, Dunst und Nebel bleiben beim Wind der Region (`mean()`).
- **Grobes Gelände** (`broadHeights`, im Hintergrund, alle 200 m neu): 3–5 ms je Karte, die Antwort auf den Wind 0,06 ms je Bild.
  Von der Hydrologie eingeschnittene Klammen und einzelne Felsen kennt es nicht. Genaue Höhen brauchen im Hochgebirge
  Sekunden (Hydrologie-Kacheln).
- **Uniforms**: 624 Byte im Atmosphären-Block; mehr passt dort kaum noch hinein.
- **Schneetreiben** (`shaders/snowdrift.glsl`, im Composite vor dem TAA): Bei Frost und lockerem Schnee ziehen ab 8 m/s (mit Böen,
  voll ab 15) Streifen knapp über dem Boden, nur über Schnee, Eis und Stein. Entlang des Windes gemitteltes Rauschen statt
  gedrehter Koordinaten, sonst springt das Muster weit vom Ursprung, wenn der Wind dreht. Erster Versuch nach dem TAA:
  rauschte an Kanten und überzog Baumkronen.
- Regler `wind.terrain`, `wind.snowDrift` (0 = aus), Befehl `wind [x z]` nennt den Geländefaktor; Parameter `atmosphere.json` →
  `wind.terrain`, `snowDrift`.
- **Geprüft** (lavapipe): Windkarten des Berglands bei x = −5950, z = 16480 und des Hochgebirges bei x = 236000, z = 270000 in zwei
  Richtungen; am Start Faktor 0,95–1,1. Debug-Ansicht 8 über dem Gipfel (−6219, 16025) zeigt die Werte von `wind`. Ton bei Sturm:
  24,0 m/s am Grat, 4,6 im Lee, 8 dB Unterschied. Schneetreiben am `waldsee` morgens, abends und bei bedecktem Himmel. `dorf`,
  `turm`, `abend` gegen `main` gleich, Validierung ohne Meldungen. Composite 14 → 24 ms mit Schneetreiben (Bild ≈ 360 ms,
  640 × 360), sonst im Messrauschen. Auf echter GPU offen.

## D-W35 – Gewitter: Einschläge in hohe Punkte und Hagel
Blitze endeten bisher irgendwo auf Talbodenhöhe, oft im Berg, und ihr Kanal lief durch das Rauschen bis zu 130 m am Fußpunkt vorbei.
- **Einschlagpunkt** (`engine/world/StrikeSite.*`): Um den Ort des Leitblitzes zählt der höchste Punkt im Umkreis von 200 m
  (seitlicher Weg kostet Höhe), näher als 1,5 km der höchste Baum oder Turm darauf (`swayField`). `Sky` sucht den nächsten
  Blitz gleich nach dem letzten in einem Hintergrundjob; ist er nicht fertig, wartet der Blitz. 5 % schlagen 70–300 m
  neben dem Spieler ein.
- **Kanal**: endet genau am Fußpunkt, ist aus der Nähe dünner und auch vor Gelände dahinter sichtbar (Composite). Getroffene
  Bäume und Bauwerke sprühen zwei Sekunden Funken (`strikeSparks`). Die Voxel bleiben unverändert. Der Donner naher
  Einschläge kommt vom Fußpunkt, nicht aus 300 m Höhe.
- **Hagel**: Felder `hail` (Luft) und `hailCover` (Boden) im `AtmosphereState`. Kurze Schübe auf dem Höhepunkt eines Gewitters ab
  11–15 °C Jahreszeitmittel, in den Tropen selten. Körner fallen als kurze Striche, hüpfen am Boden und bleiben liegen: nah
  einzelne Körner, fern ihre mittlere Farbe; unter Dächern und Kronen keine, auf Pflanzen weniger. Sie schmelzen in ein,
  zwei Spielstunden. Keine Schäden an Pflanzen oder Tieren.
- `particleField` nimmt jetzt eine Beschreibung (`Falling`) statt „Regen oder Schnee“; ein weiteres Teilchen ist eine Funktion.
- **Klang** `rain.hail` (Synthese: Klick, dumpfer Schlag, kleine Hüpfer), unter Dach gedämpft.
- Nebenbei: Der Mondbogen (D-W28) ist nachts fast farblos, das Auge sieht bei so wenig Licht keine Farben.
- Voreinstellung `hail`, Regler im F1-Fenster, `strike last`; Parameter `atmosphere.json` → `precipitation.hail`, `weather.json` → `ground`.
- **Geprüft** (lavapipe): Einschläge 120 und 400 m nördlich von x = −389, z = −1870 treffen Baumspitzen; Hagel auf Wiese und unter
  Bäumen; 200 Tage Wettertest: am Start 12 Hageltage bei 32 Gewittertagen, an der Monsunküste 15 bei 49. `dorf`, `turm`, `abend`
  gegen `main` gleich, Validierung ohne Meldungen, Kosten im Messrauschen. Auf echter GPU offen.

## D-W36 – Fallende Blätter im Wind
Punkt 5 des Rendering-Plans (Roadmap). Laubfärbung, Laubfall und Laub am Boden gab es schon, nur keine Bewegung dazwischen.
- **In der Luft** (`shaders/leaves.glsl`, nach dem TAA wie der Regen): ein Gitter aus 1,1-m-Zellen, das sinkt und mit dem Wind am
  Spieler treibt, höchstens ein Blatt je Zelle. Blätter pendeln, manche überschlagen sich; gezeichnet als gekippte Ellipse,
  im Gegenlicht scheint die Sonne hindurch.
- **Nur, wo ein Baum steht**: Gegen den Wind zurückverfolgt muss eine Laubkrone passender Höhe stehen. Dafür trägt die Kronenkarte
  (D-R15) in ihren freien Bits die Höhe der Krone. Die Niederschlagskarte taugt dafür nicht: Kronen sind dort Hindernisse wie Dächer.
  Farbe wie das Laub am Boden, also je Baumart.
- **Menge** aus der Phänologie der Höhe: am meisten, während die Kronen kahl werden (am Start etwa zwei Spieltage), einzelne schon mit
  der Färbung; Böen lösen Schübe aus. Bei Sturm reißen auch im Sommer ein paar Blätter ab.
- **Am Boden** hüpft trockenes, frisches Laub ab 4 m/s mit den Böen, nur auf waagerechten Flächen bis 20 m; an Stufen kann ein
  Blatt abgeschnitten wirken. Nass oder unter Schnee bleibt es liegen.
- Unter Tage aus (`Sky::underground`), unter Dächern keine. Ohne Phänologie (Skripte ohne `renderer.phenology 2`) aus.
- `seasonColor` liegt jetzt in `seasoncolor.glsl`, damit `taa.comp` die Farben ohne den Raymarcher lesen kann.
- **Geprüft** (lavapipe): Waldrand bei x = −389, z = −1862 am Tag 32 bei Sturm und schwachem Wind, am Tag 36 nur Laub am Boden;
  `dorf`, `turm`, `abend` gegen `main` gleich; Validierung ohne Meldungen. Kosten im dichtesten Laubfall etwa 5 % der Bildzeit (875 →
  920 ms, 960 × 540, auf der CPU; Streuung ähnlich groß). Auf echter GPU offen.

## D-W37 – Frühling: Blüte, Blütenblätter, Schirmchen, Pollen
Gegenstück zum Laubfall (D-W36). Die Phänologie kannte die Blütezeit seit D-W17, aber keine Pflanze zeigte sie.
- **Blüte als Farbe des Laubs**: Materialfeld `blossom` (Farbe, `share` = Anteil der Blattvoxel, `plants` = Anteil der Pflanzen, die
  blühen; siebter Eintrag je Material im Jahreszeitenpuffer). Einzelne Blattvoxel wechseln mit der Blüte der Phänologie die Farbe, in
  allen Ebenen. Büsche (`bush_leaves`): 40 % blühen cremeweiß.
- **Vogelkirsche** (`cherry`, Generator `tree_broadleaf`): an Waldrändern und einzeln auf Wiesen, treibt früh aus und blüht weiß. Die
  Einträge stehen am Ende der `vegetation`-Listen: Sie füllen nur Zellen, die leer geblieben wären, alle anderen Pflanzen bleiben.
- **Blütenblätter** fallen im Gitter der Herbstblätter (`leaves.glsl`, kleinere Zellen), nur aus blühenden Kronen; darunter liegt ein
  dünner Teppich (`petalCarpet` in `litter.glsl`). Solange es irgendwo blüht, fallen keine Sturmblätter: ein Gitter, eine Art Teilchen.
- **Schirmchen** (`springair.glsl`) segeln nach der Blüte an trockenen Tagen über offene Wiesen (`PlaceMood::meadow`), im Gegenlicht
  leuchten die Haare. **Pollen** glitzern nur gegen die Sonne und nur, wo sie hinscheint. Zeiten als Wärmesumme (`seedSeason`,
  `pollenSeason`), gelten damit für jedes Klima. Regen, Nässe und Nacht beenden beides.
- **Kosten**: Erster Entwurf rechnete den Wind je Blatt, das kostete auf der CPU ein Viertel des Bildes. Zwei Proben je Bildpunkt
  reichen, Böen sind Dutzende Meter breit; das macht auch den Herbst billiger.
- Ohne Phänologie (Skripte ohne `renderer.phenology 2`) unverändert Sommer.
- **Geprüft** (lavapipe): Kirsche bei x = −420, z = −1880 am Tag 14, Wiese am Tag 17, Waldrand am Bookmark `waldmantel`, Herbst wie D-W36;
  `dorf`, `turm`, `abend` gegen `main` gleich; Validierung ohne Meldungen. In voller Blüte 514 → 560 ms je
  Bild (800 × 450, auf der CPU, Streuung ähnlich groß). Auf echter GPU offen.

## D-W38 – Sommerhitze: Luftflimmern, Hitzedunst, Staubwirbel
Kälte hatte Reif, Eis und Schnee, Hitze war nur eine Zahl.
- **Eine Größe** (`engine/world/Heat.*`): Temperatur (27–35 °C im Schatten), Sonnenhöhe, Wolken, Nässe, Wind und Kronen über dem Spieler
  ergeben 0–1. Sie steigt und fällt träge. Im Startgebiet kommen 8 von 10 Sommertagen über 30 °C; volle Hitze ist daher erst bei 35 °C.
- **Flimmern** (`shaders/heat.glsl`, in `taa.comp`): Nur lange, flache Sehstrahlen dicht über dem Boden schlagen Schlieren, der Boden vor
  den Füßen und der Himmel nicht. Addiert wird der Unterschied der History an zwei Stellen: Das Bild bleibt scharf, die History selbst
  bleibt unberührt, es kann nichts verschmieren.
- **Dunst**: bis 2,2-fache Dichte in voller Hitze, die Ferne wird blass.
- **Staubwirbel**: höchstens einer zugleich, im Mittel einer in 40 s bei voller Hitze, 20–55 s lang, 5–14 m hoch. Er zieht mit dem Wind und
  entsteht nur über losem Boden (Sand, kahle Biome, verdorrte Wiesen; nicht auf Wasser oder unter Bäumen). Farbe aus dem Boden dort.
  Gezeichnet im Composite mit 20 Schritten durch einen Zylinder, mit Eigenschatten. Er bewegt keine Pflanzen und bremst niemanden.
- Unter Tage und unter Wasser aus. Befehl `heat [devil [m] [grad] [hold]]`, Variablen `heat.shimmer|haze|devils`.
- **Geprüft** (lavapipe): Badlands bei x = 475, z = −2743 mittags und abends, mit und ohne Flimmern, gehaltener und frei ziehender Wirbel;
  Wiese am Start; `dorf`, `turm`, `abend` gegen `main` gleich; Validierung ohne Meldungen. 524 → 542 ms je Bild (640 × 360, auf der CPU,
  Streuung ähnlich groß). Auf echter GPU offen.

## D-W39 – Nach dem Regen: Nachtropfen, Dampf, Trocknen
Ein Schauer hörte einfach auf: Der Boden wurde überall gleichmäßig heller, unter Bäumen war er immer trocken.
- **Ein kleiner Speicher** (`engine/world/AfterRain.*`): Wasser in Kronen und auf Dächern, feuchter Waldboden, Dampf. Rechnet in Spielstunden;
  springt das Wetter (Start, anderer Tag, Regler), stellt er sich sofort passend ein.
- **Niederschlagskarte trägt mehr**: Der bisher freie Wert `w` hält jetzt Höhe und Art der obersten Fläche (Boden, Krone, Wasser; `precipPack`).
  Kronen erkennt sie am Materialflag `MAT_FOLIAGE` (aus `"acoustic": "foliage"`), damit auch Nadelbäume zählen. Leser prüfen weiter `w > 0.5`.
- **Tropfen** (`shaders/afterrain.glsl`, nach dem TAA): Jedes Texel der Karte ist eine fallende Säule mit eigener Periode. Unter Kronen
  tropft es überall, unter Dächern und Überhängen nur an der Kante; auf dem Boden kleine Spritzer. Die Menge entscheidet nur, welche
  Zyklen einen Tropfen bringen, deshalb springt nichts, während der Speicher leerläuft. Auch bei Regen und wenn Schnee taut.
- **Trocknen**: fleckweise, Kuppen zuerst, Schatten später, Pfützenmulden zuletzt; unter Kronen etwa fünf Spielstunden feucht. Pfützen gibt
  es weiter nur unter freiem Himmel: Unter Bäumen spiegelten sie einen Himmel, den man dort nicht sieht.
- **Dampf** (Composite, 12 Schritte): über nassem Boden in der Sonne, bis Kniehöhe, hell gegen das Licht. Nicht bei Wind, Kälte oder Regen.
- `afterrain [wasser] [waldboden]`, Variablen `afterrain.drops|steam|drying`, Parameter `weather.json` → `afterRain`.
- **Offen**: Klang der Tropfen unter Bäumen (Sound). Waldboden unter Kronen wird jetzt auch bei Regen nass.
- **Geprüft** (lavapipe): Dorf am Morgen im Gegenlicht, Waldrand, Zeitverlauf eines Schauers; `dorf`, `turm`, `abend` gegen `main` gleich;
  Validierung ohne Meldungen. GPU-Zeit 482 → 513 ms, solange es tropft und dampft (640 × 360, auf der CPU). Auf echter GPU offen.

## D-W40 – Seegang: Wellen, Böenflecken, Schaumkronen
Von oben war jedes Wasser ein glatter Spiegel, bei Flaute wie im Sturm. Kleine Wellen gab es nur von unten gesehen (D-R19).
- **Die Fläche bleibt eben**: Normale, Rauheit und Schaum ändern sich, nicht die Geometrie. Schwimmen, Ufer und Tiere bleiben unberührt; echte
  Wellenberge bräuchten ein Höhenfeld wie beim Schnee.
- **Windweg** (`engine/world/Waves.*`): Wie weit das Wasser gegen den Wind frei ist, entscheidet über Höhe und Länge der Wellen (JONSWAP-Formeln).
  64 × 64 Punkte zu 32 m um den Spieler, aus derselben Karte wie die Nebelschleier (D-W32), also ohne neue Abfragen. Außerhalb zählt ein großer
  See, auf dem Meer 40 km. So bleibt der Teich ruhig, wenn der See schon bricht, und das Ufer im Lee liegt glatt.
- **Wellen** (`shaders/waves.glsl`): sechs Längen (16 cm bis 10 m) mit je acht festen Richtungen, der Wind gewichtet sie nur. Dreht er, springt
  nichts. Das Muster wiederholt sich alle 64 m wie die Wellen in `water.glsl`; Rauschen in Phase und Stärke verdeckt das.
- **Was feiner ist als ein Bildpunkt**, zählt als Rauheit (Summe nach Cox und Munk): Spiegelrichtung höher am Himmel, weniger Spiegelanteil am
  flachen Blick, breite Glitzerbahn statt Sonnenscheibe. Böen ziehen dadurch als dunkle Flecken übers Wasser (`windAt`).
- **Schaumkronen** ab 6,5 m/s auf den Kämmen, in Voxelgröße aufgelöst, bei Sturm Schaumstreifen längs zum Wind; in der Ferne ihr Mittelwert.
- Kein Wind in Höhlen, im Schlund, auf Kaskadenstufen und wo sich Eis bildet. Von unten gesehen bleibt es wie bisher.
- **Eine Funktion für alle** (`waterFace`, `waterMirror`, `waterFresnel`, `waterGlint`): Wer etwas im Wasser spiegelt, muss sie nehmen, sonst
  passen Himmel und Spiegelbild nicht zusammen. Das gespiegelte Ufer (D-R28) nutzt sie und verwischt mit der Rauheit.
- Befehl `waves [x z]`, Variablen `waves.strength|foam`, Parameter `weather.json` → `waves`.
- Nebenbei: Dampf (D-W39) fragt die Schattenkarte höher über dem Boden ab, sie ist zu grob für die Fläche selbst.
- **Geprüft** (lavapipe): Meer bei x = 14900, z = 9000 mit 0,2 bis 19 m/s und im Gewitter, Riesensee, Trogsee, klarer See, Altwasser; `dorf`, `turm`,
  `abend` und das Meer mit `waves.strength 0` gegen `main` gleich; Validierung ohne Meldungen. Kosten: Sturm auf dem Meer nicht messbar
  (473 zu 472 ms je Bild, 640 × 360), Trogsee mit gespiegeltem Ufer 1060 → 1105 ms (960 × 540), beides auf der CPU. Auf echter GPU offen.

## D-W41 – Nachthimmel: Milchstraße, Mondphasen, Sternschnuppen
Die Sterne waren gleichmäßig verstreut, der Mond jede Nacht fast voll, und durch seine dunkle Seite schienen Sterne.
- **Sterne** (`shaders/nightsky.glsl`): drei Lagen (viele schwache, mittlere, gut zweihundert helle am ganzen Himmel, die man wiederfindet), Farben nach Hitze, Flackern
  stärker am Horizont. Nie feiner als ein Bildpunkt, sonst flimmern sie. Sie drehen sich auch einmal im Jahr: Jede Jahreszeit hat eigene Sterne.
- **Milchstraße**: Band um eine Ebene, 63° gegen den Himmelsäquator geneigt, mit hellem Zentrum, dunklen Staubbahnen und dichteren Sternen.
- **Mond nach dem Kalender** (`engine/world/NightSky.*`): 8 Tage von Neumond zu Neumond, fünf Umläufe im Spieljahr, am Starttag fast voll. In
  Skripten bleibt die feste Phase wie bei den Jahreszeiten. Vollmond überstrahlt schwache Sterne; die dunkle Seite der Sichel zeigt Erdschein.
- **Neumond ist dunkel, aber nicht schwarz**: `starlight` hebt nur das Licht am Boden an, nicht den Himmel; Wolken nehmen es. Wer hellere Nächte
  will, setzt `sky.starlight` höher.
- **Sternschnuppen**: je Nacht (acht Minuten) etwa sechs, dazu drei Ströme im Jahr mit bis zu gut achtzig in der besten Nacht. Ihre Bahnen
  zeigen von einem Punkt am Sternhimmel weg, der sich mitdreht. Höchstens eine zugleich, sie wirft kein Licht.
- **Ruhiges Wasser** spiegelt Sterne und Milchstraße (`waterStars` in `waves.glsl`, für `raymarch.comp` und `farfield.comp`).
- Befehl `night [meteor [hold]]`, Variablen `sky.moonPhase|milkyWay|starlight|meteors`, Parameter `atmosphere.json` → `nightSky`.
- **Geprüft** (lavapipe): Meer und Turmwiese um Mitternacht bei Neumond, Sichel und Vollmond; Mondkalender und Sternschnuppen über 200 Nächte
  gerechnet; `dorf`, `turm`, `abend`, Meer am Tag gegen `main` gleich; Validierung ohne Meldungen. Kosten bei Nacht 500 → 518 ms je Bild (640 × 360,
  halbes Bild Wasser, auf der CPU). Auf echter GPU offen.

## D-W42 – Sandstürme in trockenen Gegenden
Die Badlands hatten Hitze und Staubwirbel, aber keinen eigenen Sturm.
- **Ablauf** (`engine/world/SandStorm.*`): Die Wand entsteht 4,5 km windaufwärts und kommt mit 18 m/s, man sieht sie also gut vier Minuten. Rund
  zweieinhalb Minuten steht man im dichten Staub, danach sinkt der Rest in einigen Minuten ab. Alles in echter Zeit, auch wenn die Spielzeit schneller läuft.
- **Wo**: Niederschlag geteilt durch die Trockengrenze (20 T + 200 mm, wie bei den Klimazonen D-G42) unter 0,85, voll ab 0,4; dazu Wärme, trockener und
  loser Boden (`Game::dustSoil`, zwölf Stellen im Umkreis). Im Startgebiet liegt der Wert bei 2,6, dort kommt nie einer. In den Badlands im Sommer etwa alle vier
  Tage, bei windigem Wetter alle zwei bis drei, meist nachmittags. Nur mit laufender Wettersimulation, nicht in Skripten.
- **Der Sturm bringt seinen Wind mit** (`WeatherController::setSandStorm`): Böen schon kurz vor der Wand, 17 m/s darin. Ton, Pflanzen und Teilchen folgen von selbst.
- **Die Wand** (`shaders/sandwall.glsl`): 32 Schritte durch eine Schicht von 750 m Höhe mit rollenden Quellen, die an der Front hängen. Vorn ist
  der Staub am dichtesten, am Boden am undurchsichtigsten. Dicker Staub wird dunkler und röter, weil jede Streuung Blau und Grün schluckt.
- **Licht** (`shaders/sandstorm.glsl`): `cloudShadow` enthält den Schatten des Staubs, `skyColor` für alle Nebenstrahlen den trüben Himmel. Wer Sonnenlicht
  mit `cloudShadow` malt, bekommt beides ohne Zutun. Unter Dächern und in Höhlen bleibt die Luft klarer (Niederschlagskarte).
- **Dunst zählt nur bis zum Staub**: sonst läge der blaue Dunst der ganzen Strecke auf der nahen Wand.
- **Sandschlieren** laufen bei starkem Wind auch ohne Sturm über trockenen Boden (`groundDriftCover`, gemeinsam mit dem Schneetreiben D-W34).
- Befehl `sandstorm [entfernung_m [hold]] | end`, Variablen `sandstorm.strength|perDay|drift`, Parameter `weather.json` → `sandstorm`.
- **Geprüft** (lavapipe): Badlands bei x = 44000, z = 418000: Wand von fern bis nah, in Bewegung über den Spieler hinweg, mittendrin, unter einem Felsdach, danach,
  Schlieren; Häufigkeit über 400 Tage gerechnet (Start, Savanne und Winter: keiner). `dorf`, `turm`, `abend`, Meer gegen `main` gleich, Validierung ohne Meldungen.
  Kosten nur während eines Sturms: Wand im Bild 782 → 908 ms, mittendrin 994 ms je Bild (800 × 450, auf der CPU). Auf echter GPU offen.

## D-W43 – Wirbelstürme und Wasserhosen
Gewitter hatten Blitze, Hagel und Sturmböen, aber nichts, was man von Weitem kommen sieht.
- **Selten** (`engine/world/Tornado.*`): nur bei schweren Gewittern in warmer Luft, in offenem Land eher als im Wald; im Startgebiet nicht ganz einer je
  Spieljahr. Wasserhosen hängen öfter unter Schauern, nur über Meer und Seen mit mindestens 180 m offenem Wasser ringsum. Nur mit laufender Wettersimulation.
- **Ablauf in echter Zeit**: Der Trichter kommt 1–2 km windaufwärts in 35 s herab, zieht schlingernd mit dem Wind in 130–700 m Abstand vorbei
  und wird nach gut vier Minuten dünn. Wasserhosen vergehen am Ufer.
- **Er zerstört nichts** und schleudert niemanden weg. Bäume, Gras, Blätter, Wellen und Ton folgen dem Wind, der sich um ihn dreht: `WindField::Vortex`
  auf der CPU, `twisterWind` im Shader, beide Teil des mittleren Winds am Ort. Südlich des Äquators dreht er andersherum.
- **Bild** (`shaders/tornado.glsl`): Strahlen springen im Abstand zur Trichterwand voran, erst darin wird fein gerechnet; außerhalb eines Zylinders um
  den Trichter kostet er nichts. Über Land Staub in der Farbe des Bodens und fliegende Trümmer, über Wasser ein durchscheinendes Rohr mit Gischt.
- **Oben** geht er in die Wolke über, die darum herum dunkler wird; `cloudCoverage` sorgt dafür, dass dort immer eine ist. Ein eigener Wolkenkegel
  sah von Weitem wie ein Pilz aus.
- **Regenschleier und Regenbogen** zählen vor Trichter und Staubwand nur bis dorthin, stufenlos nach ihrer Deckung, sonst verschluckt der ferne Regen den Fuß.
- Befehl `tornado [m [richtung]] [hold] | end`, Variablen `tornado.strength|perStormHour|spoutsPerHour`, Parameter `weather.json` → `tornado`.
- **Grenzen**: spiegelt sich nicht im Wasser und wirft keinen eigenen Schatten; ein eigenes Tosen fehlt (Sound).
- **Geprüft** (lavapipe): Wiese beim Turm aus 120 bis 900 m, Herabwachsen, Aufsetzen und Weiterziehen in Bewegung; Wasserhose am Meer morgens und abends;
  Häufigkeit über 200 Jahre gerechnet. `dorf`, `turm`, `abend`, Meer gegen `main` gleich, Validierung ohne Meldungen. Kosten nur, solange einer da ist: 934 → 1042 ms
  je Bild aus 200 m (640 × 360, auf der CPU). Auf echter GPU offen.

## D-W44 – Wetter am Körper: die Grundlage für echtes Überleben
Auftrag des Nutzers: Wetter soll den Spieler wirklich gefährden. Plan und Aufteilung: `docs/ideas/ueberleben.md`.
- **Getrennt**: Das Wetter sagt, was am Körper ankommt und wie warm und nass er ist. Was daraus folgt (Lebenspunkte, Tempo, Hunger, Kleidung), gehört zum
  Spieler-Bereich. Bis der das nutzt, wird **nur gemessen**, am Spiel ändert sich nichts.
- **Körper** (`engine/world/BodyClimate.*`): eine Wärmebilanz statt Punkten je Wetterart. Arbeit und Zittern wärmen; Luft, Wind, nasse Kleidung und Wasser kühlen;
  Sonne, Feuer und Lava heizen; Schwitzen kühlt, bei feuchter Luft schlechter. So ergibt sich von selbst, dass Wind bei Nässe schlimmer ist, Bewegung hilft
  und ein Mantel im Wasser wenig nützt. Zittern braucht Nahrung, Schwitzen Wasser. Der Körper rechnet zwölfmal so schnell wie ein echter.
- **Am Ort** (`game/BodyWeather.cpp`): Strahlen nach oben, gegen den Wind und zur Sonne finden Dach, Wand und Schatten; Laub hält je Voxel ein Fünftel
  ab, die dichteste Krone lässt gut ein Zehntel durch. Unter Tage gilt das Jahresmittel, zur Tiefe hin wärmer, am Lavagürtel heiß (D-H9). Wasser folgt der Jahreszeit, unter Eis 0,5 °C.
- Nur im Modus Überleben. Befehl `body [reset | wet <0..1>]`, Variablen `body.climate|speed`, Parameter `weather.json` → `body`.
- **Grenzen**: Feuerstellen wärmen noch nicht (es gibt keine brennenden), Kleidung ist immer dieselbe, Höhlen im Frostklima sind nicht kälter als das Jahresmittel.
- **Geprüft**: 26 Lagen gerechnet (Tabelle im Plan); im Spiel (lavapipe, `player.mode survival`) Dorf bei Sonne, Regen und Frost, Fichtenwald, Mooshöhle, Lavagürtel,
  Bachschwinde, Meer, Lava in der Nähe. Kosten 0,1 ms je Bild auf der CPU, höchstens 0,5 ms (Strahlen alle zwölf Bilder). Kein Bildvergleich nötig, das Bild ändert sich nicht.

## D-W45 – Meereis: das Meer friert zu und bricht wieder auf
Auftrag des Nutzers, Wunsch von underwater (D-U12). Bisher galt das Meer als Fluss und fror mit ihm.
- **Eigener Zustand** (`engine/world/SeaIce.*`, `weather.json` → `seaIce`): Salzwasser gefriert bei −1,8 °C, und das Meer gibt seine Sommerwärme nur
  langsam ab. Es friert deshalb Wochen nach den Seen und nur bei langem, kaltem Winter. Das Jahr zählt wie ein echtes (365 Tage), nach einem Zeitsprung
  rechnet das Modell erst drei Jahre Jahreszeiten, dann die letzten Tage mit ihrem Wetter. Die Küste am Start bleibt offen; 40 km nördlich gibt es Ende
  des Winters bis 45 cm, 200 km nördlich fast 1 m und zwei eisfreie Monate, ab ≈ 235 km bleibt es das ganze Jahr.
- **Eisrand**: Aus dem Klima 15 km in jeder Richtung folgt, wie sich Dicke und Öffnung über die Karte ändern. So liegt der Rand an einem Ort, statt mit
  dem Spieler zu wandern, und nichts springt, wenn das Klima neu gelesen wird.
- **Ablauf**: Ein Film beruhigt die Wellen, dann Pfannkucheneis, ab 10 cm eine geschlossene Decke mit Pressrücken und zugefrorenen Rinnen. Im Frühjahr öffnen
  sich die Nähte, Schollen bleiben übrig und schwinden; Schmelzwasser steht auf ihnen. Sturm reißt Rinnen auf.
- **Schollen sind eine reine Funktion der Voxelspalte**, auf CPU (`SeaIceField::floe`) und GPU (`shaders/seaice.glsl`) gleich: Man steht genau auf dem, was
  man sieht. Sie treiben nicht. Meer ist fließendes Wasser auf Meereshöhe, Flussmündungen gehören dazu.
- **Aufs Eis**: Wer zwischen den Schollen schwimmt, zieht sich mit der Sprungtaste hoch (`CharacterController`); das gilt auch für Löcher im See.
- **Bild**: Schnee liegt als Höhenfeld auf den Schollen, Wellen und Schaum enden am Eis, von unten Tageslicht durch die Rinnen und Eisalgen. In der Fernsicht
  sind Meer und zugefrorene Seen jetzt ebenfalls weiß. Der Shader liest das Muster nur einmal je Bildpunkt (`readSea`).
- `weather.seaIce` (m) und `weather.seaIceOpen` (0–1) stellen es von Hand, `--weather-test` druckt Wassertemperatur und Eis.
- **Grenzen**: Schollen liegen still und schaukeln nicht, das Eis hat keine eigene Höhe über dem Wasser. Robben oder Eisbären gibt es nicht (creatures), eigene
  Klänge wie Knirschen zwischen Schollen auch nicht (Sound). Im Fernbild jenseits der Voxel sieht man die Bedeckung, keine einzelnen Schollen.
- **Nebenbei behoben**: Auf völlig ebenem Schnee hielt `snowTrace` die Oberseite für eine Seitenfläche (dunkel, körnig), und über offenem Meer begann die Suche
  nach dem Boden unter dem Schnee im Wasser. Die Spiegelung im Meer rechnete bei beginnendem Frost ohne Wellen und wurde zu grell.
- **Geprüft** (lavapipe): 200 km nördlich alle Stufen von Hand, dazu ein simulierter Frühlingstag 60 km nördlich von Nahem, von oben, am Eisrand und unter dem Eis;
  auf einer Scholle stehen, in eine Rinne fallen und sich hochziehen; drei Jahre gerechnet für drei Küsten. `dorf`, `abend`, `turm`, Meer am Start und das
  verschneite Dorf gegen `main` gleich (Rauschen und Flocken), Validierung ohne Meldungen. Kosten je Bild (640 × 360, auf der CPU): Schollen 634 ms,
  dieselbe Stelle offen 782 ms. Auf echter GPU offen.

## D-W46 – Schollen in natürlichen Formen und Größen
Rückmeldung des Nutzers zu D-W45: Die Schollen seien unnatürlich geformt, oft zu klein und zu gleich groß (ein gleichmäßiges Vieleck-Netz mit 9,6 m).
- **Zerbrechen in Stufen**: Platten bis 150 m (`floeSize`) teilen sich beim Aufgehen in Stücke von etwa 55, 20 und 8 m. Jede hat ihre eigene Schwelle, manche
  hält bis zuletzt. So liegen sehr große neben kleinen, wie bei echtem Treibeis. Auch jede Naht hat ihre Schwelle: Bis dahin sind beide Seiten eine Scholle, was
  Formen mit Buchten und Ecken ergibt.
- **Ränder**: Der Ort wird vor der Suche durch Rauschen in vier Größen verschoben (47 bis 1,3 m), Risse laufen dadurch krumm und ausgebrochen; Ecken an offenem
  Wasser runden sich ab.
- **Zwischen den Platten** treiben lose Schollen und Trümmer, nie größer als die Rinne, und schmelzen einzeln weg.
- CPU und GPU rechnen weiter dasselbe (`SeaIceField::floe` = `seaFloe`); die Kollision merkt sich die zuletzt gefragten Spalten.
- **Geprüft** (lavapipe): simulierter Frühlingstag 60 km nördlich und Öffnungen von 0,2 bis 0,5 an der Testküste, von Nahem, von oben, von unten; Hochziehen aus einer
  Rinne. `dorf`, `abend`, `turm`, Meer am Start gegen `main` gleich, Validierung ohne Meldungen. Auf echter GPU offen.

## D-W47 – Eisbrocken statt fester Schollen
Auftrag des Nutzers, Folge aus D-W45/46, underwater (D-U13) ist informiert: Seit das Meer selbst zufriert, lagen die festen Schollen doppelt da, und aus der Ferne wurden sie zu
groben blauen Klötzen (beim Vergröbern gewinnt das Eis gegen den dünnen Schnee).
- **`uw_bergy_bits`** ersetzt `uw_ice_floes`: Brocken von Gletschern und Eisbergen, 1 bis 7 m groß, je 2 bis 6 beieinander, gut ein Viertel über Wasser, mit
  Bruchflächen, ausgewaschener Wasserlinie und altem Schnee. Im Sommer treiben sie im offenen Meer, im Winter sind sie eingefroren. Seltener als die Schollen davor.
- **Farbe**: Brocken und Eisberge bestehen aus Gletschereis (`glacier_ice`, blau nur `glacier_blue` in Tiefen und Rissen) und passen so zu Gletschern und Meereis.
- Flaches Eis kommt nur noch aus `SeaIce`; es folgt der Jahreszeit und lässt sich begehen.
- **Geprüft** (lavapipe): Modellkatalog, Eismeer 235 km nördlich im Sommer, im Aufbruch und von oben. Im Startgebiet ändert sich nichts (`temperatureMax` −1 °C).

## D-W48 – Schneeverwehungen
Auftrag des Nutzers („Winter ausbauen“), erster Teil. Der Schnee lag überall gleich hoch, egal wie der Wind wehte.
- **Gedächtnis statt Karte**: Die Simulation merkt sich nur einen Vektor, den Wind, der den lockeren Schnee zuletzt geformt hat (`driftX`/`driftZ`, Länge 0–1).
  Starker Wind dreht ihn in etwa fünf Stunden um, ruhiger Neuschnee deckt die Formen zu, Tauwetter ebnet sie ein. Deshalb stimmt das Bild auch nach einem
  Zeitsprung, und es muss nichts gespeichert werden.
- **Form aus den Höhen ringsum** (`shaders/snow_drift.comp`): Je 0,3-m-Texel der Niederschlagskarte werden die Höhen bis 9 m vor und hinter dem Wind lückenlos gelesen (sonst werden dünne Mauern übersehen). Hinter
  einem Hindernis: Lücke am Fuß, Wehe bis zur halben Höhe des Hindernisses, langer Auslauf; davor ein Graben und ein niedriger Wall. Kanten und Kuppen (bis
  30 m Umkreis) werden blank, Mulden voller. Ein gleichmäßiger Hang zählt nicht als Hindernis. Baumkronen zählen nicht, darunter ist der Boden unbekannt.
- **Grenzen der Menge**: höchstens das Sechsfache der Schneehöhe und 1,2 m; keine Wehe ist steiler, als Schnee liegen bleibt (die Karte gleicht das über einige
  Bilder aus).
- **Offene Flächen**: Rippeln längs und flache Wellen quer zum Wind, als entlang der Richtung gemitteltes Rauschen (springt nicht, wenn der Wind dreht).
- **Bild**: Flache Schrägen im Schnee-Höhenfeld gelten als eine Fläche, ihre Neigung schattiert sie (`snowSlope`); vorher rauschten die Stufen.
- **Physik**: `snowDriftAt` (CPU) rechnet dieselbe Formel für den Spieler; tiefe Wehen bremsen ihn. Tiere sehen die mittlere Schneehöhe.
- **Schneesäulen**: Neben einem Absturz (Mauerkrone, Schornstein, Ast) kann keine Wehe stehen; Äste kahler Bäume zählen wie ihre Krone (`crownOver`).
- **Geprüft** (lavapipe): Dorf bei Sonne und an einem simulierten Wintertag mit und ohne Verwehungen, Grenzwall, Steinkreis; ein Winter am Start gerechnet (verweht und
  zugeschneit wechseln sich ab). `dorf`, `abend`, Meer ohne Schnee gegen `main` gleich, Validierung ohne Meldungen. Kosten nur bei Schnee: 673 → 694 ms je Bild
  (640 × 360, auf der CPU). Auf echter GPU offen.

## D-W49 – Schnee auf Ästen
Auftrag des Nutzers („Winter ausbauen“), zweiter Teil. Bisher lag Schnee am Boden und auf Dächern, Bäume blieben von unten gesehen dunkel und kahl.
- **Eigene Größe `treeSnow`** (0–1) in der Wettersimulation: 6 cm Neuschnee beladen die Bäume, Wind ab 6 m/s schüttelt sie in Stunden leer, Tauwetter und Regen
  schneller, die Sonne langsam auch im Frost (`simulation.ground.tree…`). Über der Schneegrenze tragen die Bäume immer etwas.
- **Bild** (`shaders/treesnow.glsl`): Der Schnee ist dünner als ein Voxel, also wird er auf die Flächen des Astvoxels gezeichnet: oben weiß, an den Seiten ein weißer Rand
  mit unregelmäßiger Unterkante, unten dunkel. Nur wo über dem Voxel Luft ist; Äste darüber fangen einen Teil ab. Der Rand wächst mit der Voxelgröße, deshalb sehen ferne
  Bäume gleich aus. Beim Leerwerden verliert Ast um Ast seinen Schnee (`treeSnowAt`). Treibschnee klebt an der Windseite der Stämme (Wind aus D-W48).
- **Material `"bark": true`** (`MAT_BARK`) kennzeichnet Rinden; zusammen mit `MAT_FOLIAGE` weiß der Shader, was Baum ist. Im Schnee-Höhenfeld bekommen Äste nur ein Polster von
  12 cm statt der vollen Schneehöhe.
- **Herabrutschender Schnee** (`shaders/snowslide.glsl`, nach dem TAA): Ab und zu gibt ein Ast nach, Klumpen fallen voraus, eine Pulverwolke sinkt hinterher und zieht mit
  dem Wind. Selten bei Ruhe, öfter bei Tauwetter und in Böen. Reine Funktion der Zeit auf einem Raster von 6 m, kein Zustand.
- **Fernsicht**: Wälder werden mit ihrer Last heller oder dunkler (`farfield.comp`).
- `snow.trees` und `snow.slides` (0 = aus). Test: `weather.treeSnow 1`, dazu `weather.snowDepth 0.3`, `weather.snowCover 1`, `weather.temperature -6`.
- **Schneetreiben (D-W34)** lief auch über senkrechte Steinflächen und Äste und übermalte sie weiß; jetzt nur noch über Flächen, die unter freiem Himmel liegen und nicht
  nach beiden Seiten abfallen.
- **Geprüft** (lavapipe): Dorf am simulierten Wintertag, Steinkreis von Nahem mit voller und halber Last, Tauwetter mit rutschendem Schnee, starker Wind; Winter am Start
  gerechnet (verschneite und leergewehte Tage wechseln). Szenen ohne Schnee gegen den Stand davor, Validierung ohne Meldungen. Kosten bei einem Bild voller verschneiter
  Bäume: 1137 → 1201 ms (960 × 540, auf der CPU). Auf echter GPU offen.

## D-W50 – Lawinen
Auftrag des Nutzers („Winter ausbauen“), dritter Teil. Seine Entscheidung: Im Überleben dürfen sie verletzen.
- **Wann**: Die Wettersimulation merkt sich nichts Neues; `Avalanche` führt den lockeren Neuschnee der letzten zwei Tage mit. Viel Neuschnee, Wind und Tauwetter ergeben
  die Gefahr (0–1), bei voller Gefahr kommen 0,06 je Spielstunde (`weather.json` → `avalanche`). Immer nur eine zugleich, nur wo ein passender Hang in der Nähe ist.
- **Wo** (`Avalanche::find`, Job „Lawinenhang“, ≈ 60 ms): Grobgelände ringsum (`farGrid`, 5,5 km, 34 m), Anriss bei 31–48° ohne Wald und mit Schnee. Von dort folgt die Bahn dem
  Hang, aber mit Schwung; Tempo nach Voellmy (Reibung und Turbulenz). Verworfen werden Felswände, bewaldete und zu kurze Bahnen. Höhen der Knoten sind genau.
- **Alles ist eine Funktion aus Bahn und Alter** (höchstens 32 Knoten mit Ankunftszeit als Uniforms), CPU (`nearest`) und GPU (`avalancheNear`) rechnen dasselbe.
- **Ablauf**: Riss quer über den Hang mit dumpfem „Wumm“, 4,5 s später rutscht die Tafel. Schneewolke mit Schatten der Berge (`shaders/avalanche.glsl` im Composite, wie der
  Wirbelsturm), danach setzt sich der Staub. Es bleiben die Bahn (abgeschürft, Furchen), der Anrisskante und ein Haufen aus Schollen am Ende, auch in der Fernsicht; nach
  60 Spielstunden oder schneller durch Neuschnee ist alles verschwunden. Bäume und Gebäude bleiben stehen, Voxel ändern sich nicht.
- **Spieler**: Nur im Überleben und zu Fuß reißt der fließende Schnee mit (`gripAt`, bis 8 m/s) und kostet Leben (`survival.json` → `avalanche` 14 LP/s, höchstens
  `avalancheMost` 85 je Lawine): Unverletzt übersteht man eine, geschwächt nicht. Wer in der Bahn steht, wird beim Riss gewarnt. Im Haufen kommt man nur langsam voran.
- **Klang**: `avalanche.crack` (mit Schallweg) und `avalanche.roar` an der Front, Platzhalter aus `Synth.cpp`.
- Befehl `avalanche [now | hold <s> | end]`, `avalanche.strength|perHour`. Kameraplätze mit freier Sicht: `docs/history/weather/tools/avalanches.cpp`.
- **Geprüft** (lavapipe): fünf Hänge aus der Ferne, von der Seite, in der Wolke und im Trümmerfeld; im Überleben in der Bahn stehend (Warnung, nach 12 s erfasst, 68 LP);
  Validierung ohne Meldungen; ein Jahr gerechnet (`--weather-test` druckt Gefahr und Abgänge: in schneereichen Wochen etwa einer je zwei Tage neben einem steilen Hang).
  Dorf und Meer ohne Lawine unverändert. Kosten: Suche ≈ 60 ms im Job, Bild mit Wolke 706 → 803 ms (960 × 540, auf der CPU). Auf echter GPU offen.
- **Offen**: Druckwelle in Bäumen, Tiere fliehen nicht.

## D-W51 – Hochwasser und Niedrigwasser
Auftrag des Nutzers („Soll ich stattdessen Hochwasser und Dürre bauen?“ – „Ja“).
- **Eine Zahl für alle Gewässer**: Der Pegel (m über dem gewöhnlichen Stand, −0,9 … +2) steht am Generator wie die Drift der Dünen (D-G51). Boden, Biome und Pflanzen bleiben,
  nur die Wasseroberfläche wird beim Füllen der Chunks anders gesetzt. Chunks, in denen sich Wasser bewegen kann, merken sich das (`Result::waterMoves`) und entstehen bei jedem
  Schritt von 10 cm im Hintergrund neu, gröbere Ebenen seltener. Verworfen: Wasser als eigene Fläche im Shader (Schwimmen, Klang, Tiere und Graben lesen Voxel).
- **Was der Pegel an einem Ort bedeutet** (`HydrologyStage.cpp`): Jede Kachel weiß für jede Zelle, zu welchem Gewässer sie gehört (Suche von Flüssen und Seen nach außen, 24–194 m
  je nach Einzugsgebiet) und wie viel des Anstiegs dort ankommt: breite Flüsse voll, steile Bäche kaum, Seen ein Drittel, Meer nichts. An Fällen und Stufen steht der Pegel still.
  Neben dem Bett hält das Ufer bis etwa einen halben Meter, dann läuft das Wasser darüber; am Rand der Flut taucht der Spiegel in den Boden, so entsteht nirgends eine Wasserwand.
- **Wann** (`WeatherSim::stepRivers`, `simulation.rivers`): Regen und Schmelzwasser füllen zwei Speicher (Stunden, Tage), dazu Quellen, die in Dürren versiegen. Maß ist der übliche
  Niederschlag des Klimas am Ort. Am Start: ein großes Hochwasser zur Schneeschmelze alle ein bis zwei Jahre, kleine jedes Jahr, Niedrigwasser im trockenen Hochsommer. Monsun: die
  halbe Zeit Flut, die halbe Zeit trockene Betten; Wüste: seltene Sturzfluten.
- **Bild**: Flutwasser ist braun und trüb (Medium `flood`). Danach liegt Schlamm (`flood_silt`), so hoch die Flut stand, und verschwindet in einigen Tagen. Trockengefallene Betten
  zeigen ihren Kies, auf flachen Stellen getrockneten Schlamm mit Rissen (`mud_dry`). Seerosen schwimmen mit. Einstufige Absätze der Wasserfläche werden wie die Fläche selbst
  gezeichnet (`raymarch.comp`), sonst zog jede Stufe eine Linie über den Fluss.
- **Spieler**: Gebautes und Gegrabenes bleibt (`keepEdits`); in Gruben läuft die Flut hinein und bleibt dort stehen. Klang folgt von selbst (Wassertiefe und Gefälle je Zelle).
- Felder `weather.waterStage`, `weather.waterMark`; `weather` nennt den Pegel, `--weather-test` druckt ihn je Tag. Skripte und Szenen: 0, wenn nicht gesetzt.
- **Bekannt**: An manchen Kachelgrenzen der Hydrologie liegt derselbe Bach auf zwei Höhen (schon vorher, z. B. bei −2013, −51: 304,0 und 306,5 m). Dort steht der Pegel still,
  die alte Wand bleibt; Sache der Weltgenerierung.
- **Geprüft**: Bei Pegel 0 sind je 1521 Chunks an 12 Orten auf 4 Ebenen Voxel für Voxel gleich wie `main`. Zwölf Täler bei −0,8 bis +1,8 m ohne neue Wasserwände außer an der genannten
  Naht (`stagetest check`; wo zwei Gewässer verschiedener Höhe in einer Flut zusammentreffen, bleiben einzelne kleine Stufen). Nachgeführte Welt gleich frisch erzeugter, Grube und Mauer
  des Spielers bleiben (`stagetest follow`): je Schritt ≈ 1000 Chunks in 0,1–0,4 s auf 4 Kernen. Simulierter Frühling im Spiel, vier Zustände an zwei Bächen, Validierung ohne Meldungen;
  das Meer vor und nach der Änderung am Shader gleich. Auf echter GPU offen.
- **Offen**: Strömung (kam mit D-W52); Karte zeigt den gewöhnlichen Stand; Fernsicht ebenso.

## D-W52 – Strömung in Bächen und Flüssen
Auftrag des Nutzers („Ja, Strömung bauen“).
- **Eine Abfrage** (`WorldGenerator::currentAt`, 1–3 µs): Jedes Flusssegment der Hydrologie kennt sein Tempo aus dem Gefälle über ± 15 m, der Tiefe und der Breite (0,2–3 m/s); am schnellsten in der
  Mitte, langsam am Ufer. Bei Hochwasser schneller und auch über den Auen, in Dürren nur ein Rinnsal. Große Ströme liefern ihres aus dem Abfluss, zur Mündung hin gebremst. Seen, Altarme und Meer
  stehen. Reine Funktion aus Ort und Pegel, keine Simulation.
- **Spieler**: Wer schwimmt, treibt mit. Wer steht, wird erst geschoben, wenn Tiefe × Tempo groß genug ist (0,8–1,9 m²/s): Im gewöhnlichen Bach steht man bis gut hüfttief sicher und wird erst schultertief langsam geschoben, eine Flut reißt mit. Nur ein Feld
  in `Locomotion` (Standard 0); Tiere bekommen es nicht, ihre Wege kennen keine Strömung. Nicht in Höhlen unter dem Fluss, nicht beim Fliegen.
- **Treibgut** (`RiverDrift`): Blätter (viele im Herbst), Zweige und Schilf; bei Hochwasser belaubte Äste, Grassoden und Stämme; Eisschollen, wenn das Eis taut. Kleine Voxelmodelle, höchstens rund 70 im Umkreis
  von 58 m, sie weichen Ufern aus, tauchen auf und gehen unter, wenn sie lange festliegen. Ohne Kollision. Skripte und Szenen haben keins, außer nach `drift now`.
- **Fläche** (`riverflow.glsl`): Eine Karte der Strömung (128² × 1,5 m, im Job) steuert Wellen und Schaumfäden, die mit dem Wasser ziehen, in schnellem Wasser Schaum in ganzen Voxeln. Sitzt in `waterFace`, also
  gleich in Bild und Spiegelung.
- **Nebenbei behoben**: Die Spiegelung (`farfield.comp`) hielt fließendes Wasser schon für gefroren, sobald stehendes Eis hatte. Mit Wellen darauf wären schwarze Flecken entstanden.
- `current [x z]`, `drift now|end`, `current.pull|look|drift` (0 = aus). Szene `scenes/current.json`, Werkzeug `docs/history/weather/tools/currents.cpp`.
- **Geprüft**: Vier Bäche und ein großer Strom bei drei Pegeln (`currents`: je 200 Schwimmkörper zwei Minuten verfolgt; bei gewöhnlichem Pegel treibt keiner bergauf, bei Flut geraten höchstens
  8 % von einem Gewässer in ein höheres daneben). Spieler im Bach (1 m/s): bei gewöhnlichem Pegel aus 1,6 m Tiefe langsam ins 1,1 m tiefe Wasser geschoben und dort fest, treibt bei + 1,6 m mit rund 2 m/s ab, mit `current.pull 0` gar nicht. Bilder im Sommer,
  Herbst, bei Flut, mit Eisschollen und aus Schwimmerhöhe; Validierung ohne Meldungen; Dorf und Meer unverändert. Kosten in einem Bild voller Hochwasser (640 × 360, auf der CPU): 610 → 670 ms, mit
  Treibgut 685 ms. Auf echter GPU offen.
- **Offen**: Tiere, Boote, Strömung in Höhlenflüssen, Klang des Treibguts, Wirbel hinter Steinen.

## D-W53 – Wetter vorhersehen: Vorzeichen, Luftdruck, Wetterglas
Auftrag des Nutzers („Ja“ zu „Wetter vorhersehen“: erkennen, was kommt, an Zeichen in der Natur und an einem Barometer zum Bauen). Hochwasser, Lawinen und Stürme sind gefährlich, also muss man sie ahnen können.
- **Vorhersage** (`WeatherOutlook`, `engine/world/WeatherForecast.*`): Die Wetterlagen sind eine reine Funktion der Zeit. Die Simulation sieht darum einfach 24 Stunden voraus (in Schritten von 15 Minuten,
  neu je Viertelstunde Spielzeit) und rät nicht: Regen, Schnee, Gewitter, Sturm, Frost, Nebel, Hochwasser (mit den Speichern der Flüsse, D-W51). `WeatherSim::outlook()` steht allen offen (Tiere, Klang, Fraktionen).
- **Luftdruck**: Feld `pressure` je Voreinstellung (Hochdruck 1029, Regen 998 hPa), in der Simulation über die Lagen von 5 Stunden vorher bis 10 Stunden danach gemittelt. So fällt er Stunden vor der Front und
  steigt dahinter. `pressureTrend` = Änderung in drei Stunden. In den Tropen schwankt er wenig.
- **Vorzeichen in der Natur** (`simulation.signs`): Vor Regen wird die Luft klar, ferne Berge rücken näher. Vor Gewittern und Kaltfronten lässt der Wind nach (Ruhe vor dem Sturm, ab 1,4 h vorher). Blumen auf den
  Wiesen schließen sich ab 3 h vor Regen und nachts (Material `"closes": true`, `flowersShut`). Schleierwolken vor Warmfronten gab es schon (D-W18), Ringe um Sonne und Mond darin ebenso (D-W28).
- **Wetterleuchten** (`shaders/farstorm.glsl`): Gewitter, die noch 15–130 km entfernt sind, flackern nachts stumm am Horizont, vorher auf der Seite, aus der die Fronten kommen, danach auf der anderen. Die Entfernung folgt aus
  der Zeit bis zum Gewitter und dem Tempo der Fronten. Ein Wolkenturm mit Amboss wird von innen erleuchtet, durch die Erdkrümmung abgesenkt, und spiegelt sich im Wasser. Nur im Bild, nicht im gemittelten Licht.
- **Wetterglas** (`game/BarometerGame.cpp`, `survival.json` → `barometer`): Glaskolben mit Rohr auf einem Holzständer, aus 20 Holz und 30 Sand (Inventar → Herstellen). Das Wasser im Rohr steigt, wenn der Druck
  fällt, in fünf Stufen. Taste E zeigt Druck, Richtung und in Worten, was der Tag bringt („Gewitter in der Nacht“), bewusst ohne Uhrzeiten; abbauen gibt das Material zurück.
- `forecast [flash <km> [richtung] [hold]]`, `barometer [build | read]`, `sky.sheetLightning` (0 = aus). Szene `scenes/forecast.json`. Skripte ohne Simulation: nichts davon ist zu sehen.
- **Geprüft**: 100 von 100 Regenfällen aus fünf Spieljahren 3 bis 6 Stunden vorher richtig angesagt (`--weather-test 200`); Vorzeichen Stunde für Stunde (`docs/history/weather/tools/forecast.cpp`): vor einem Gewitter fällt der
  Druck in neun Stunden um 20 hPa, der Dunst halbiert sich, der Wind geht in der letzten Stunde von 4 auf 1,4 m/s zurück. Bilder von Wetterglas, Blumen und Wetterleuchten über Land und Meer; ablesen im
  Überleben; Validierung ohne Meldungen; das Dorf gleich wie zuvor bis auf 1,3 % der Pixel (dazwischen lagen auch andere Änderungen aus `main`). Die Vorhersage kostet 0,1 ms je Viertelstunde Spielzeit. Auf echter GPU offen.
- **Offen**: Tief fliegende Schwalben und unruhige Tiere (creatures), Klang der Stille vor dem Sturm, Bauernregeln von Bewohnern; das Wetterglas wird wie das Lagerfeuer noch nicht gespeichert.

## D-W54 – Hurrikane
Auftrag des Nutzers („Ja, Hurrikane bauen“).
- **Zugbahnen** (`engine/world/Hurricane.*`): Jeder Hurrikan ist eine reine Funktion aus Startwert, Planetenkarte und Zeit. Er entsteht im Spätsommer über warmem Meer (6–27° Breite), zieht mit dem Passat nach
  Westen, biegt zum Pol ab und kehrt mit den Westwinden zurück. Über warmem Wasser wächst er, über Land und kaltem Meer stirbt er. Rund 12–20 im Jahr auf dem ganzen Planeten, jeder mit Namen. Auf der
  Südhalbkugel ein halbes Jahr versetzt und andersherum drehend. Ein Jahr zu berechnen kostet unter 1 ms.
- **Durchzug** (etwa anderthalb Spieltage): Dünung und Schleierwolken laufen voraus, dann Regenbänder, die spiralig hereinziehen, Sturm bis 40 m/s um das Auge, das stille Auge (rund eine Stunde), danach der Sturm
  aus der anderen Richtung. Der Wind dreht sich um die Mitte, der Luftdruck fällt um bis zu 85 hPa. Weil die Simulation den Sturm in die Luft am Ort einrechnet, folgen Vorhersage und Wetterglas (D-W53, „Hurrikan
  Konrad am Abend“), Hochwasser (D-W51) und Körper (D-W44) von selbst.
- **Bild**: Schirm, Regenbänder und Auge verändern die Wolken je Ort (`hurricane.glsl`, Zwilling von `Hurricanes::shape`). Im Auge steht ringsum die Wolkenwand, 11 km hoch (`eyewall.glsl`): Kegel um die Mitte,
  Kumulusköpfe aus 3D-Rauschen, Licht aus dem Gefälle der Köpfe zur Sonne, Schatten des gegenüberliegenden Rands auf Wand und Boden. In der Augenwand treiben Regen und Gischt in Schleiern vorbei. Ohne
  Hurrikan kostet es nichts.
- **Umgebung**: Die Brandung (D-R33) bekommt die Dünung des Sturms, Bäume biegen sich ab 20 m/s weiter als bisher (`TreeWind`), Kokospalmen besonders. Im Überleben schiebt der Sturm Menschen im Freien vor sich her,
  im Windschatten nicht (`hurricane.push`).
- `hurricane [<km> [richtung] [staerke] [hold] | end | list]` (`list`: wann und wo die nächsten an Land gehen), `hurricane.strength` (0 = keine), `weather.json` → `hurricanes`. Szene `scenes/hurricane.json`, Werkzeug
  `docs/history/weather/tools/hurricanes.cpp` (Karte der Zugbahnen, Durchzug Stunde für Stunde).
- **Geprüft**: Zugbahnen über drei Jahre (Karte, 12–20 Stürme je Jahr, sterben über Land); ein Durchzug Stunde für Stunde ohne Bild; „Quirin“ (Tag 33, `hurricane list`) in der laufenden Simulation im Spiel mit
  Vorhersage, Druck 961 hPa und Auge. Am Strand schiebt der Sturm den Spieler, bei `hurricane.push 0` bleibt er stehen, im Windschatten kaum. Bilderserie vom selben Strand, Auge über dem Riff; Validierung in Augenwand und Auge ohne Meldungen; das Dorf gleich wie zuvor bis auf 1,6 % der Pixel (Rauschen, dazwischen andere Änderungen aus `main`).
  Auf echter GPU offen.
- **Offen**: Sturmflut (das Meer kennt nur eine Höhe), Schäden an Bäumen und Hütten, Sturmzeichen auf der Karte.

## D-W55 – Sturmflut: das Meer steigt an die Küste
- **Anlass**: Ein Hurrikan (D-W54) brachte Wind, Regen und Hochwasser der Flüsse, aber das Meer stand überall und immer gleich hoch.
- **Ein Pegel für das Meer**, wie der Pegel der Flüsse (D-W51): `setSeaRise(m, Marke)` am Generator, 0 bis 4,5 m in Schritten von 10 cm. Bei 0 bleibt jeder Voxel, wie er war. Nur höheres Wasser; Ebbe müsste auch die
  Flussmündungen neu rechnen.
- **Wie weit kommt es?** Je Hydrologie-Kachel sucht `buildSurge` von der Küste aus den niedrigsten Weg ins Land und merkt je 8-m-Zelle, ab welchem Meeresstand das Wasser dort ankommt und wie viel Höhe es unterwegs verliert
  (höchstens rund 650 m weit ins flache Land). So hält eine Dünenkette das Land dahinter trocken, bis sie überläuft. Wo die Voxel feiner sind als die Zellen (Mulden im Strand, Fuß von Steilküsten), gilt das Meer davor. Seegrotten,
  Klippenhöhlen und Schmugglerhöhlen laufen mit voll, Luftglocken unter Wasser bleiben.
- **Kosten**: zwei Bytes je Zelle, nur in Kacheln mit Meer. Neu gemacht werden nur Chunks, deren Wasser sich ändert (offenes Meer: nur die an der Oberfläche); ein Schritt an einem Strand rund 1000 kleine Chunks, unter einer Sekunde.
- **Wann?** `Hurricanes::surge`: niedriger Luftdruck hebt das Meer, Wind auf die Küste zu staut es, ablandiger zieht es ab. Das gilt für jeden Sturm, gewöhnlicher Wind bleibt unter der Schwelle (`calm`). Im Hurrikan 1 bis 3 m,
  am höchsten dort, wo der Wind auf die Küste drückt. Die Simulation lässt das Meer mit gut einer Stunde Verzug folgen; die Vorhersage (D-W53) meldet „Sturmflut an der Küste in der Nacht, bis 3 m“.
- **Danach** liegt für etwa drei Tage angespülter Sand in Flecken auf dem Land (`weather.seaMark`).
- Brandung, Eisschollen, Geräusche und Unterwasseransicht richten sich nach dem Spiegel von jetzt. Die Fernsicht jenseits der Voxel und die Karte zeigen den normalen.
- **Geprüft** (`stagetest seacheck|seafollow`): keine Wände aus Wasser bei 0,5 bis 4,5 m an neun Küsten (Palmenstrand, Salzwiese, Steilküste, Flussmündung, Hafenstadt, Riff, zwei Schmugglerhöhlen); eine geladene Welt folgt
  dem Meer hinauf und hinunter und gleicht der frisch erzeugten, eine Grube und ein Bau des Spielers überstehen es. Bei normalem Meer sind 97 000 Chunks an 16 Orten in vier Ebenen gleich wie in `main`. „Quirin“ (Tag 33) hebt das
  Meer in der laufenden Simulation im Spiel um 2,8 m. Vulkan-Validierung ohne Meldungen (keine neuen Shader). Auf echter GPU offen.
- **Offen**: Ebbe und Flut, Schäden an Bäumen und Hütten, Auf- und Ablaufen einzelner Wellen über das überspülte Land.

## D-W56 – Ebbe und Flut: das Meer folgt dem Mond
- **Anlass**: Seit der Sturmflut (D-W55) kann das Meer steigen. Ohne Sturm stand es trotzdem immer gleich.
- **Zeit**: `Tides::at(Ort, Stunde, Mond)` ist eine reine Funktion. Zwei Flutberge laufen mit dem Mond, den man am Himmel sieht (D-W41): Hochwasser alle rund 13,7 Spielstunden (seit D-W57 13,5), bei Voll- und Neumond am stärksten (Springflut), bei
  Halbmond halb so stark. Tidenhub 0,9 bis 2,2 m und Verzug hinter dem Mond wechseln weich von Küste zu Küste, ab 12 km im Land klingen sie aus.
- **Lage**: Hochwasser liegt nur 0,3 bis 0,7 m über dem normalen Stand, Niedrigwasser bis 1,5 m darunter. So bleiben Landpflanzen trocken, und Riffe, Watt, Hafenstädte und Seegrotten fallen trocken.
- **Wasser unter dem normalen Stand** (`WaterStage::ebb`): Das Meer sinkt überall gleich, Flüsse und Seen knapp darüber umso weniger, je höher sie liegen (bis zum Doppelten der Ebbe). Der neue Spiegel hängt nur vom alten ab, darum treffen sich
  benachbarte Gewässer weiter ohne Stufe: Ein Strom sinkt in seine Rinne, ein Bach versickert im Strand. Verworfen: Flüsse stehen lassen (Wasserwand an der Mündung) und Gezeitentümpel mit eigenem Rand (die 8-m-Zellen kennen den
  Rand nicht genau genug; Pfützen in Mulden malt der Shader).
- **Pflanzen und Korallen**: Wasserpflanzen über dem Spiegel liegen 25 cm hoch auf dem Grund, Korallen und Muscheln ragen heraus.
- **Nass**: Der freigelegte Grund glänzt dunkel mit Pfützen und trocknet von oben her fleckig ab (`A.tide`, `surfaceWeather`), solange das Wasser wegbleibt.
- **Kosten**: Das Meer bewegt sich in Schritten von 10 cm, an der Küste im Mittel alle 20 Sekunden einer; neu gemacht werden nur Chunks an der Wasseroberfläche (rund 1 bis 3 ms je Chunk im Hintergrund). Auf der GPU zwei Vergleiche je Treffer.
- `tide [<m> | auto | off]` nennt Stand und nächstes Hoch- und Niedrigwasser; `tide.strength 0` schaltet ab, `weather.json` → `tides`. In Skripten und Bildern steht das Meer normal, außer mit `tide`. Szene `scenes/tides.json`.
- **Geprüft**: keine Wände aus Wasser an acht Küsten bei −0,5, −1,2 und −1,8 m (Palmenstrand, zwei Meereshöhlen, Flussmündung, Mangroven, Salzwiese, Hafenstadt, Riff); eine geladene Welt folgt dem Meer hinunter und zurück und gleicht der
  frisch erzeugten. Bei normalem Stand sind 97 000 Chunks an 16 Orten in vier Ebenen gleich wie vor D-W55. Gezeitentafel über neun Tage, 29 000 Küstenstellen. Im Spiel folgt das Meer der Uhr (15 bis 20 Uhr: +0,3 auf −1,1 m) in kleinen Schritten.
  Bilder in voller Weltgröße, Vulkan-Validierung ohne Meldungen. Auf echter GPU offen.
- **Offen**: Gezeitenströmung in Buchten und Mündungen, Tiere am Watt (Vögel, Krabben), Karte und Fernsicht jenseits der Voxel (normaler Stand).

## D-W57 – Sonnen- und Mondfinsternisse
- **Anlass**: Der Mond zog bei jedem Neumond genau durch die Sonne, ohne dass etwas geschah, und bei Vollmond durch die Stelle, an der der Erdschatten steht.
- **Kalender**: Die Mondbahn ist jetzt geneigt. In der Regel zieht der Mond 8° an Sonne und Schatten vorbei; bei gut jedem fünften Neu- und Vollmond geht er mittendurch (total), bei etwa jedem fünften streift er (teilweise). Welche das sind,
  steht für immer fest (`eclipseAt`, Goldener Schnitt: gleichmäßig verteilt, nie lange keine): Mondfinsternis an Tag 22, Sonnenfinsternis an Tag 26, danach etwa eine totale von jeder Sorte je Spieljahr.
- **Ein Mondumlauf dauert 9 statt 8 Tage.** Mit 8 Tagen fielen Neu- und Vollmond auf dieselbe Uhrzeit, eine der beiden Finsternisse wäre nie zu sehen gewesen. Jetzt liegt Neumond um 13 Uhr und Vollmond um 1 Uhr, jede Finsternis um bis zu 2,5
  Stunden verschoben. Die Gezeiten (D-W56) folgen: Hochwasser alle 13,5 Stunden.
- **Ablauf**: Der Mond verweilt, sonst wäre die totale Phase nach Sekunden vorbei: teilweise Phase rund 5 Spielstunden, total gut eine (eine Minute in echter Zeit).
- **Sonne**: Das Licht sinkt mit der freien Fläche der Sonnenscheibe, die Schatten werden schärfer (`lightRay` tastet nur den freien Teil ab). Total: schwarze Scheibe, Strahlenkranz mit langen Strahlen am Sonnenäquator, roter Rand mit Flammen, davor und danach
  der Diamantring, helle Sterne, Abendrot rundum am Horizont, weil dort die Sonne scheint. Die Augen gewöhnen sich nur halb an das Dunkel.
- **Mond**: Der runde Erdschatten wandert über die Scheibe, darin glimmt sie kupferrot; das Mondlicht am Boden verschwindet, Sterne und Milchstraße treten hervor.
- **Umgebung**: Tiere halten die Finsternis für den Abend, die Sonne wärmt den Körper im Überleben weniger. Laterne bleibt aus.
- **Kosten**: ohne Finsternis ein Vergleich je Himmelsstrahl.
- `eclipse` nennt die nächsten, `eclipse solar|lunar [stunden] [hold] | end` zeigt eine; `atmosphere.json` → `nightSky.eclipses` (`on: false` = keine). In Skripten steht der Mond fest und zieht vorbei. Szene `scenes/eclipse.json`.
- **Geprüft**: Kalender über 22 Spieljahre (21 totale Sonnen-, 24 totale Mondfinsternisse); im Spiel am Tag 22, 26 und 53 zur vorhergesagten Stunde. Bilderserie, Vulkan-Validierung ohne Meldungen. Auf echter GPU offen.
- **Offen**: Abkühlung und Wind während der totalen Phase, Reaktion der Klangkulisse, Lichtsicheln unter Bäumen (die Lücken im Voxellaub sind zu groß, man erkennt sie nicht).

## D-W58 – Sturmschäden: gestürzte Bäume, abgerissene Äste, Treibholz
- **Anlass**: Im Sturm biegen sich die Bäume (D-R18), danach sah der Wald aus wie vorher.
- **Zustand am Generator, wie der Pegel der Flüsse** (D-W51): `setStorm(StormDamage)` trägt die Schläge der letzten Stürme (Ort, Kraft, Windrichtung, Alter). Ohne Schläge bleibt jeder Voxel, wie er war. Welcher Baum fällt, ist eine reine
  Funktion von Baum und Sturm; ein späterer, stärkerer Schlag desselben Sturms fällt weitere, nie andere.
- **Wer fällt?** (`windthrow` in `worldgen.json`) Anfällig sind Fichten, alte Bestände, Kuppen, nasser und torfiger Boden, flacher Boden über Fels und die erste Reihe hinter freiem Land auf der Windseite. Auf weichem Boden kippt der Baum mit
  Wurzelteller und hinterlässt eine Grube, sonst bricht der Stamm (Stumpf, manchmal hängt der Stamm noch daran). Rund ebenso viele Bäume verlieren nur einen Ast; das Loch in der Krone und der Ast daneben sind dasselbe Stück, mit Holz und Zweigen dazu.
- **Kein eigenes Modell**: Der liegende Baum ist derselbe Baum, beliebig gedreht aus seinem Modell abgetastet und an den Boden gelegt. Er liegt nie auf Häusern, Ruinen, Mauern oder Bauten des Spielers und nicht über Steilkanten.
- **Danach**: Nach 3 Tagen ist das Laub braun, nach 12 Tagen kahl (wechselt nachts), nach 40 Tagen ist der Wald erholt (seit D-W62 wächst er sichtbar nach); das passiert nur nach einem Zeitsprung oder wenn der Spieler weit weg ist.
- **Treibholz** liegt nach dem Sturm am Strand auf der Höhe, bis zu der die Wellen liefen, nach einer Sturmflut (D-W55) entsprechend höher.
- **Wann?** `StormWatch` hört auf die Böen am Ort: ab 26 m/s fallen die ersten Bäume, bei 56 m/s (Hurrikan) wirkt die volle Kraft. In der Startregion ein bis zwei schwere Stürme je Spieljahr. Im Umkreis von 45 m und im Blick bis 170 m fällt
  nichts plötzlich um; wer weitergeht, findet es hinter sich. Wer den Sturm verschläft, findet am Morgen alles.
- **Reichweite**: Ebenen 0 bis 3 (rund 400 m); weiter weg stehen die Bäume noch.
- **Kosten**: Ein Job sucht die betroffenen Chunks, nur sie entstehen neu. Ohne Schäden ein Vergleich je Chunk.
- `stormdamage [<staerke> [windrichtung] [alter] | clear]`, `stormdamage.strength` (0 = keine neuen), `weather.json` → `stormDamage`. In Skripten nur mit dem Befehl. Szene `scenes/storm_damage.json`; Werkzeuge
  `docs/history/weather/tools/stormview.cpp` (Bilder, Listen, Prüfung ohne GPU), `stormdays.cpp` (Stürme je Jahr), `stormfollow.cpp` (geladene Welt).
- **Geprüft**: Ohne Sturm sind 97 000 Chunks an 16 Orten in vier Ebenen gleich wie in `main`. Alle Chunks, die ein Sturm ändert, stehen auf der Liste des Jobs (`stormview check`, vier Ebenen, 0 vergessen). Eine geladene Welt folgt Sturm, Welken, zweitem
  Sturm und Aufräumen und gleicht der frisch erzeugten; Bauten des Spielers bleiben (`stormfollow`, Nadel- und Eichenwald). Drei Spieljahre Wetter in der Startregion und an der Hurrikanküste (`stormdays`). Bilderserie im Spiel, Vulkan-Validierung ohne Meldungen (keine neuen Shader). Bei Böen von 54 m/s fallen im Spiel ohne Befehl im Umkreis von 150 m 52 Bäume, 61 verlieren einen Ast.
  Auf echter GPU offen.
- **Offen**: Schäden an Hütten, Totholz als Fundort für Tiere und Werkstoffe.

## D-W59 – Bäume stürzen vor den Augen um
- **Anlass**: Nach D-W58 fallen Bäume nur dort, wo niemand hinsieht. Im schweren Sturm soll man es auch erleben.
- **Welcher Baum?** Einer von denen, die der Sturm ohnehin geworfen hätte, die er aber wegen der Nähe des Spielers verschont hat (`StormBlow::spares`). `WorldGenerator::nextTreeFall` sucht ihn im Job: bis 110 m entfernt, bevorzugt im Blick, nie so, dass
  seine Bahn näher als 6 m am Spieler vorbeiführt, nie auf Bauten. Seltener ist es nur ein Ast.
- **Drei Zustände je Baum** (`StormBlow::loose`): verschont, im Fallen, gefallen. Beim Wechsel erzeugt `World::remake` die betroffenen Chunks neu: erst zeigt die Welt die Lücke mit Stumpf oder Grube, dann bewegt sich das Stück als Voxel-Instanzen (D-R3), am Ende
  übernimmt die Welt den liegenden Baum. Das Stück kommt aus demselben Modell und endet genau in der Lage, die `Windthrow.cpp` zeichnet.
- **Bewegung** (`engine/world/TreeFall.*`) ist eine reine Funktion der Zeit: Der Baum knarrt und neigt sich aus seiner Auslenkung im Wind (D-R18), dann kippt er wie ein Stab um den Fuß, vom Laub gebremst, und federt einmal nach. 20 m brauchen rund 7 s.
  Ein gebrochener Stamm rutscht vom Stumpf, ein Ast fällt und dreht sich. Blätter und Splitter fliegen mit dem Wind.
- **Platz für wechselnde Modelle** (`Renderer::reserveVoxelModels`, `setReservedModels`): 12 MB im Modellpuffer, neu gefüllt im normalen Bildablauf, ohne auf die GPU zu warten. Ein Baum besteht aus Blöcken bis 64³; zu große werden gröber geschnitten.
- **Klänge** (`tree.creak|crack|roots|crash|limb|rustle`): Knarren, Brechen oder reißende Wurzeln, Aufschlag; sie kommen mit der Schallgeschwindigkeit an.
- **Im Überleben** verletzt ein stürzender Stamm (bis 60 LP) oder Ast (bis 14 LP). Das Knarren warnt vorher. Steht jemand im Holz, wird der Baum erst fest, wenn er wieder heraus ist.
- **Wie oft?** Einer nach dem anderen, je nach Sturm alle 14 bis 45 s; `weather.json` → `stormDamage.topple`, `stormdamage.topple` (0 = nie). Befehl `stormdamage topple [hold <s>]`, `stormdamage fall`; in Skripten nur damit.

## D-W60 – Wirbelstürme reißen Schneisen in den Wald
- **Anlass**: Seit D-W43 zogen Tornados spurlos durch den Wald. Jetzt bleibt hinter ihnen eine Schneise liegender Bäume.
- **Die Bahn ist ein Schlag wie jeder andere** (`StormBlow::track`, D-W58): Knoten alle paar Meter mit Ort, Radius und Kraft. `pullAt` macht daraus Kraft und Windrichtung an jedem Ort. Innerhalb des Trichters fällt fast alles, auch starke Bäume,
  bis zum 2,2-fachen Radius immer weniger (Breite rund 60 bis 200 m).
- **Fallrichtung** aus dem Wind kurz bevor der Trichter am nächsten ist: Drehung, Einströmen, Zug. Auf der einen Seite liegen die Bäume in Zugrichtung, auf der anderen dagegen, beide schräg nach innen; daran erkennt man einen Wirbelsturm.
- **Sie wächst mit** (`StormWatch::whirl`): Alle 2,5 s erfährt die Welt vom neuen Stück, die Staubwolke am Fuß verdeckt den Wechsel. 22 m um den Spieler bleiben die Bäume stehen, Bauten und Orte ebenso wie bei D-W58. Wasserhosen richten nichts an.
- **Nur das Neue wird gerechnet** (`StormDamage::sameNear`): Kacheln, an denen sich nichts geändert hat, behalten ihre Antwort. Das macht auch D-W58 und D-W59 billiger.
- **Danach** welkt sie. Nach 40 Spieltagen (ein Spieljahr; seit D-W62 90 Tage mit sichtbarem Nachwachsen) steht der Wald wieder, sobald der Spieler 1,5 km weg ist oder Zeit übersprungen wurde; so leeren Wirbelstürme die Wälder nicht auf Dauer. Ein sichtbares Nachwachsen gibt es nicht. Es kracht im Wald, solange der Trichter darin steht (Klänge aus D-W59).
- **Dabei gefunden** (Fehler aus D-W58): Stangenholz, Bäume der Waldbestände und hohe Bäume der Unterschicht (ab 7 m) blieben in jedem Sturm stehen, weil `loadWindthrow` vor den Beständen lief. Jetzt fallen auch sie.
- **Bedienung**: `tornado.lane 0` = aus, `weather.json` → `stormDamage.lane*`; Befehl `stormdamage lane [entfernung_m [richtung_grad]]` zieht eine fertige Schneise (auch in Skripten). Szene `scenes/tornado_lane.json`, Prüfung `docs/history/weather/tools/lanefollow.cpp`.
- **Offen**: aufgerissener Boden und Trümmer in der Luft, Schäden an Hütten.

## D-W61 – Am Wirbelsturm kippen Bäume sichtbar um
- **Anlass**: In D-W60 wechselte die Schneise stückweise von stehend zu liegend, nur der Staub verdeckte es. Wer zusieht, soll die Bäume fallen sehen.
- **Welche Bäume?** Je Schritt der Schneise (alle 2,5 s) sucht `WorldGenerator::laneTreeFalls` im Job bis zu 10 neu getroffene Bäume bis 160 m Entfernung, große, nahe und solche im Blick zuerst, auch die in der Nähe des Spielers verschonten. Die Bahn bleibt 6 m vom Spieler weg, Bauten bleiben verschont.
  Erst danach erfährt die Welt vom neuen Stück; diese Bäume gelten dann als „im Fallen“ (`StormBlow::loose`, D-W59). Alle übrigen liegen sofort, wie bisher.
- **Wann?** Ein Baum fällt erst, wenn der Trichter neben ihm ist (`StormBlow::growing`). Vorher fielen sie schon vor ihm, und ihre Richtung konnte sich mit dem nächsten Stück noch ändern.
- **Wie?** Der Wirbel wirft sie schneller um als ein Sturm (`TreeFall::prepare(…, push)`), jeden zu seiner Zeit. Danach zeigt die Welt sie genau dort liegend.
- **Platz**: vier getrennte Bereiche für wechselnde Modelle (`Renderer::reserveVoxelModels` mehrfach, `setReservedModels(bank, …)`): einer mit 12 MB für den Sturm, drei mit je 8 MB, die sich an der Schneise abwechseln. Sind alle belegt, wechselt ein Stück ohne Schau. Ferne Bäume werden gröber geschnitten,
  aber höchstens eine Stufe gröber, als die Welt dort gezeichnet wird; keiner nimmt mehr als ein Drittel des Platzes. Was nicht passt, liegt sofort.
- **Rechenzeit**: `StormBlow::sameNear` vergleicht die fallenden Bäume nach ihrem Ort, sonst würde jeder Wechsel die ganze Schneise neu rechnen. `World::stormSettled(kasten)` sagt, ob die Welt an einer Stelle nachgekommen ist.
- **Bedienung**: `weather.json` → `stormDamage.topple.lane` (Zahl je Schritt, 0 = aus) und `laneFar`; `stormdamage.topple 0` schaltet alles sichtbare Kippen ab. Prüfung `docs/history/weather/tools/lanefollow.cpp` (jeder gekippte Baum liegt, wo sein Fall endete).
- **Dabei gefunden** (Fehler aus D-W59): Bei fest eingestelltem Wetter fielen kahle Laubbäume mit vollem Laub. Jetzt gilt für sie derselbe Kalender wie für die Bäume der Welt.
- **Nässe**: Stehende Bäume sind im Regen dunkel, die kippenden Voxel-Instanzen sprangen auf ihre trockene Farbe. `VoxelInstance::weathered` kennzeichnet bewegte Stücke der Welt: Sie werden nass und bereift wie sie und folgen der Jahreszeit ihrer Höhe. Tiere und Figuren bleiben, wie sie waren.
- **Offen**: Bäume und Äste, die der Wirbel mitreißt.

## D-W62 – Der Wald wächst nach Stürmen sichtbar nach
- **Anlass**: Nach 40 Tagen stand der alte Wald auf einen Schlag wieder da (D-W58, D-W60). Dazwischen war er nur kahl. Gewünscht war, dass Bäume nachwachsen und Stürme die Wälder nicht auf Dauer leeren.
- **Stufen**: `StormBlow::age` geht jetzt bis 8. 0 bis 2 wie bisher (frisch, welk, kahl), ab Tag 14, 22, 32, 44, 58 und 74 (`weather.json` → `stormDamage.grow`) je eine Stufe weiter; nach 90 Tagen (gut zwei Spieljahre) steht der alte Wald wieder.
  Die Stufen wechseln nachts, der alte Wald kehrt wie bisher nur ungesehen zurück. Dann fehlt den Nachfolgern nur noch eine Verdopplung ihrer Höhe.
- **Was vergeht**: Erst brechen die Zweige ab, dann bekommen Stämme Moos (an feuchten Orten, auf der Oberseite) und Löcher, ab Stufe 7 sind sie weg. Stümpfe werden kürzer, Wurzelgruben füllen sich. Abgerissene Äste und Treibholz verschwinden zuerst.
- **Was kommt** (`WorldGenerator::regrow`): je gefallenem Baum einige Kräuter, ein Nachfolger derselben Art neben dem alten Stamm und weitere Sämlinge, von denen die meisten später weichen. Kräuter und schnelle Pioniere (Birke) nach Jahresmittel und Feuchte stehen in
  `worldgen.json` → `windthrow.regrowth`. Alles folgt allein aus dem gefallenen Baum und dem Alter: nichts wird gespeichert, jeder Ort wächst auf jedem Rechner gleich.
- **Kleine Bäume ohne neue Modelle**: Ein junger Baum ist das gröbere Modell des großen (1/8, 1/4, 1/2), in echten Voxeln gezeichnet. Das kostet keinen Speicher und gilt für jede Baumart. Zu dick geratene Äste der groben Modelle fallen weg, ein zu dünner Stamm wird ergänzt.
- **Nichts wächst** in Gebäuden, auf Plätzen von Orten, im Wasser oder wo der Spieler etwas verändert hat (`StormBlow::built`, Stand beim letzten Wechsel der Stufe).
- **Bedienung**: `stormdamage <staerke> <richtung> <alter 0..8>`, `stormdamage lane <entfernung> <richtung> <alter>`. Szene `scenes/regrowth.json`. Prüfung `stormview` (`check`) und `stormfollow` mit den neuen Stufen.
- **Offen**: Junge Bäume wiegen sich noch nicht im Wind. Vom Spieler gefällte Bäume wachsen nicht nach.
