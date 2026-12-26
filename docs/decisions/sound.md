# Entscheidungen – Sound (D-S)

Kurz begründet, damit spätere Änderungen bewusst passieren. Neue Einträge **unten anhängen**, fortlaufend nummeriert.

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

## D-S5 – Wetterklänge aus dem Wetterzustand und der Voxelwelt
Wind, Regen, Wellen und Donner hängen am Wetterzustand (D-W1, über `game/WeatherEnvironment`, D-W4; Blitze als Zähler aus `Sky::lightning()`) **und** an der Welt um den
Hörer: Windrauschen nach Ausgesetztheit aus der Raumsonde, Laubrauschen an per Strahl gefundenen Blatt-Voxeln, Regen je
getroffener Oberfläche (Strahlen von oberhalb des Geländes), Wellen nur an Ufern mit Anlauflänge gegen den Wind,
Donner je Blitz um die Schalllaufzeit verzögert. Dächer, Höhlen und Wald wirken dadurch ohne Sonderfälle (Verdeckung,
Raumsonde). Die Klänge sind lange, rauschartige Loops; als WAV wären es mehrere MB im Repo. Sie werden deshalb beim
Laden prozedural in der Ausgaberate erzeugt (`synth:`-Clips, parallel, ~0,3 s) und bleiben über `sounds.json`
durch Aufnahmen ersetzbar. Blitze haben noch keinen Ort; die Entfernung ist bis dahin ein Zufallswert.

## D-S6 – Ton folgt dem Windfeld, nassem Boden und dem Blitzort
Statt eigener Böen nutzt der Ton das Windfeld der Wetter-Sitzung (D-W7): `game/WeatherEnvironment` meldet den Wind am
abgefragten Ort (`localWind`), `CauseContext::environmentAt` erlaubt Abfragen an anderen Orten. So hört man eine Bö
im Takt des sichtbaren Grases und läuft sie durch den Wald (jede Laubquelle fragt den Wind an ihrem Ort ab). Nässe und
Schneedecke (D-W5) gelten für Schritte nur, wo der Boden frei unter dem Himmel liegt: ein Strahl nach oben je Frame
beim Gehen, dieselbe Regel wie die Niederschlagskarte des Bildes (Laub und Dächer schützen). Der Donner kommt aus der
Richtung des Einschlags (D-W6) und wird vom Gelände dazwischen verdeckt.

## D-S7 – Kopfhörer-Raumklang: eigener HRTF-Knoten mit SADIE II statt Steam Audio
Ohne HRTF sind mit Kopfhörern nur links/rechts zu unterscheiden. Steam Audio (Apache 2.0) hätte HRTF fertig mitgebracht,
kommt aber als vorgebaute Binärbibliothek je Plattform und bringt eine zweite Akustik-Pipeline neben unserer
Voxel-Akustik mit; Verdeckung und Hall bräuchten wir trotzdem selbst. Stattdessen sitzt die HRTF im bestehenden
`VoiceNode` jeder Stimme (`engine/audio/Hrtf.*`): Bei HRTF schaltet die Stimme miniaudios Panning ab
(Abstandsdämpfung gleiche Formel, selbst gerechnet). Das Signal wird mono gefiltert (Verdeckung) und mit den Ohr-Antworten
für die Richtung im Kopfsystem gefaltet; der Hall-Send bleibt ungefiltert.

* **Datensatz** SADIE II, KU100 (Apache 2.0, Zenodo), weil frei lizenziert, dicht gemessen (8802 Richtungen, auch steil
  oben/unten) und ein neutraler Kunstkopf. MIT KEMAR ist älter und hat eine unklarere Lizenz. Aufbereitung offline
  (`scripts/bake_hrtf.py`): 5°-Azimutraster auf den 24 gemessenen Höhenringen, Laufzeitdifferenz je Ohr getrennt (Einsatz der
  tiefpassgefilterten Antwort), links/rechts symmetrisiert (die Messung weicht vorne ≈ 1 dB ab), Diffusfeld-Entzerrung
  (Klangfarbe bleibt, nur die Richtung färbt), minimalphasig auf 128 Taps (Rest < −35 dB). Minimalphasige Antworten
  lassen sich zwischen Richtungen linear mischen, ohne Kammfilter. Normiert auf die Lautheit von miniaudios Panning.
* **Laufzeit**: bilineare Mischung der vier Nachbarrichtungen, gleichmäßig zerlegte FFT-Faltung (Block 128, FFT 256,
  pffft), bei Richtungswechsel laufen alter und neuer Filter einen Block parallel und werden überblendet; die
  Laufzeitdifferenz ist eine Bruchteil-Verzögerung je Ohr, je Sample gerampt. Zuerst ausprobiert: eigene Radix-2-FFT
  (≈ 20 % eines Kerns für 48 Stimmen) und direkter 128-Tap-FIR (≈ 60 %, ohne AVX); mit pffft ≈ 3,4 %. Kosten:
  2,7 ms Latenz für räumliche Stimmen.
* **Einstellung** `audio.hrtf` = `auto` (an bei Gerätenamen wie Kopfhörer/Headphones/Headset; es gibt keine portable
  Abfrage, ob Kopfhörer stecken), `on`, `off`; Konsole, F1, `--hrtf`. Ohne Datei: Kugelkopf-Modell (Brown & Duda).
* **Grenzen**: keine individuelle HRTF, kein Nahfeld, der Hall kommt nicht aus der Richtung der Wände; Klänge am
  eigenen Kopf (< 0,25 m) bleiben mittig.
* **Test** `--hrtf-test` misst ILD, ITD und Klangfarbe aus festen Richtungen mit/ohne HRTF und prüft Grenzwerte; Kreisfahrten
  als WAV mit `--audio-out`.

## D-S8 – Schnee und Hagel: gedämpfte Schneewelt, Schneetreiben, Hagel als Schnittstelle

**Kontext:** Schnee fiel bisher lautlos und änderte nur die Schritte (D-S6). D-W34 brachte Wind im Gelände und
Schneetreiben im Bild; parallel kam Hagel ins Wetter (D-W35: `hail`, `hailCover`, ein einzelner, nicht räumlicher Loop).

**Entscheidung:**
* **Umweltzustand** (`EnvironmentState`): neu `snowDepth`, `snowLoose` (lockerer, trockener Schnee 0..1 wie das
  Schneetreiben im Bild: Tiefe 2–8 cm, Temperatur am Hörer unter 0,5 bis −2 °C, × `wind.snowDrift`), `snowDriftWind`
  (Schwellen aus `atmosphere.json` → `snowDrift.wind` über `Sky::snowDriftWind()`), `hailCover` (D-W35). `WeatherEnvironment::setSky`
  ersetzt im Spiel `setWindField`.
* **Gedämpfte Schneewelt:** Die Raumsonde merkt sich je Strahl, ob er eine Oberseite unter freiem Himmel traf (ein
  Strahl nach oben, 40 m, wie bei Schritten und Niederschlagskarte). Mit Schneedecke schluckt diese wie die Kategorie
  `snow` (0,75), der Hall wird kürzer und dumpfer. Räumliche Quellen verlieren über Schnee 8 dB je 100 m ab 5 m
  (`sounds.json` → `snow.groundDbPer100m`, × Decke, in geschlossenen Räumen weniger) und Höhen; fallender Schnee dämpft
  die Höhen 4-mal so stark wie Regen (`fallingAir`). Nur als Pegel und Tiefpass, keine Frequenzbänder.
* **Schneetreiben** (`SnowDriftSounds`, Verursacher: lockerer Schnee und Wind am Ort, D-W34): ein Zischen am Hörer,
  zwei Streifen windaufwärts mit dem Wind an ihrem Ort (Böen ziehen vorbei), Körnchen auf der Kleidung bei starken
  Böen; fallender Schnee ab 6 m/s als Schneesturm, auch ohne liegenden Schnee. Unter Kronen, Dächern, in Höhlen nach
  Ausgesetztheit leiser.
* **Hagel** in `RainSounds`: dieselben Strahlen wie der Regen, eigene Loops je Oberfläche (`rain.hail`, ersetzt den
  einzelnen Loop aus D-W35). Liegende Körner (`hailCover ≥ 0,35`) unter freiem Himmel: Schritte wie Kies. Liegt Schnee
  (`snowCover ≥ 0,35`), treffen Tropfen und Körner auf freien Stellen Schnee: Regen ×0,6, Hagel mit eigener
  Schnee-Oberfläche, die Ferne leiser (`onSnow`). Test: `--audio-test … --weather hail`.
* **Schritte im Schnee:** dünne Schicht hell, tiefer Pulver bis −3,5 dB und tiefer, Frost unter −4 °C höher und etwas
  lauter (Quietschen).
* Nebenbei behoben: Die Regen-Loops lagen am Schwerpunkt der Auftreffpunkte, auf Graten und Hängen also im Boden
  (Verdeckung bis 120 dB). Jetzt am echten Auftreffpunkt nächst dem Schwerpunkt, 0,5 m darüber.

**Messung** (`--audio-test`, Grat x −5950, z 16480, Schnee, 15 m/s): Westwind auf dem Grat 22 m/s, Treiben voll,
8 kHz +4 dB gegenüber ohne Treiben; derselbe Wind aus 70° liegt im Lee (5 m/s), kein Treiben. Hagel auf freiem Boden
+2 dB (Spitzen +3 dB) über Regen gleicher Stärke, auf Schnee 7 dB leiser; Bach in 38 m Entfernung über Schnee −2,6 dB.
Kosten im Mittel (Hauptthread): Sonde 0,06 ms, alle Verursacher 0,08 ms je Frame (der zusätzliche Strahl nach oben
läuft nur für Sondenstrahlen, die eine Oberseite treffen).

**Folgen:** Die Werte sind Schätzungen; echte
Aufnahmen ersetzen die Platzhalter `synth:snow_*`, `synth:hail_*`.
