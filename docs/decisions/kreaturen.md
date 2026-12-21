# Entscheidungen – Kreaturen (D-C)

Kurz begründet, damit spätere Änderungen bewusst passieren. Neue Einträge **unten anhängen**, fortlaufend nummeriert.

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

## D-C6 – Kleine Tiere in eigener Nahzone, Sitzplatzhöhe je Vogelart
Grillen sind zu zahlreich für die normale Spawn-Ebene (70 m Radius). Arten mit `spawnRadius` (m) bilden eine eigene
Ebene: Zellen werden nur bis zu diesem Abstand besetzt und ab dem 1,4-Fachen geräumt; so entsteht der Chor um den
Spieler aus echten Verursachern (D-S2), ohne die Obergrenze zu sprengen. Grillen nutzen Körperbau und Posen der Frösche
(Hüpfer), der Waldkauz die des Vogels mit eigener Gestalt (Gesichtsschleier, Farbformen) und angepassten Posen
(Flügel am aufrechten Körper nach unten). `perchHeight` legt fest, in welcher Höhe ein Vogel Sitzplätze sucht.

## D-C7 – Schritte aus dem Gangzyklus; Vierbeiner teilen Teile und Posen
Tierschritte entstehen dort, wo die Animation einen Fuß aufsetzt: Die Gangphase (`AnimState::phase`) wird in
`steps.perCycle` Fußaufsätze geteilt; jeder neue Aufsatz spielt den Schrittklang der Akustik-Kategorie des Bodens
(`materials.json` → `acoustic`, wie `PlayerAudio`) und das Rascheln von Pflanzen an den Beinen, lauter im Galopp,
leiser und höher bei Jungtieren. Abgespielt direkt über das Audiosystem (wie die Spielerschritte), nicht über den
`SoundEmitter`, damit Rufe und Schritte sich nicht gegenseitig verdrängen. Wildschwein und Fuchs nutzen die Teile
(Rumpf, Kopf, vier Beine) und Posen des Rehs; Höhen in den Posen skalieren mit der Rumpfhöhe des Modells, so passen
Liegen und Galopp auch für kurzbeinige Tiere. Eigene Gestalt je Art im Generator (Keiler mit Hauern, gestreifte
Frischlinge, Fuchs mit Schwanz als eigenem Teil, schwarzen Strümpfen, weißer Schwanzspitze).

## D-C8 – Suhlen: Schlamm aus den Bodenflags des Generators, Bedarf als eigenes Bedürfnis
Wildschweine finden Suhlen über `WorldGenerator::surfaceAt().ground` (Schlamm 64, nasser Kern 128, D-G-Bodenflags)
statt über Voxel: rein, threadsicher, ohne geladene Chunks und gleich für alle Rotten. Gesucht wird einmal je Rotte
(Heimatpunkt des Anführers, Ergebnis je 16-m-Zelle im Speicher), damit Bache und Frischlinge dieselbe Suhle nutzen.
Das Suhlen ist eine eigene Aktion `wallow` mit eigenem Bedürfnis `wallowNeed` (steigt langsam, fällt beim Liegen im
Schlamm schnell) und der Eingabe `nearMud`; Temperatur und Regen gewichten über Kurven in `creatures.json`. Ohne
erreichbare Suhle (Teilpfad endet weiter als 4 m entfernt) vergisst das Tier sie, statt am Hindernis zu hängen.
Gruppenansteckung der Flucht nur noch von Tieren, die die Gefahr selbst wahrnehmen (`Perception::sensed`) – vorher
hielt sich eine Rotte mit `groupAlarm` 0,9 gegenseitig dauerhaft auf der Flucht.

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
