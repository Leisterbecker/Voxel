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
