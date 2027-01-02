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

## D-C14 – Schwimmvögel: Vogel mit Wasserverhalten statt eigener Fortbewegungsart
Die Stockente (Phase 2) bleibt ein Vogel (kinematisch); der Block `swim` schaltet das Wasserverhalten dazu
(`actWaterBird`): Futtersuche und Umherziehen finden auf dem Wasser statt, Ruhe auch am Ufer, Flucht ist Auffliegen mit
Landung auf dem Wasser, flugunfähige Küken paddeln weg. Schwimmziele werden auf den freien Wasserweg gekürzt
(Voxelsäulen mit Mindesttiefe), sonst schwimmen Enten in die Böschung; liegt das Wasser mehr als 3 m entfernt,
fliegen sie hin statt über Steilufer zu watscheln. Eine Familie teilt sich die Wassersuche ihrer Gruppe. Schwimmvögel haben eine
eigene Besiedlungsebene bis `spawnRadius`, weil man sie über offenes Wasser weit sieht; `siteChance` hält sie selten
(ohne sie 25 Enten in einer Bucht, mit 0,2 eine Familie). Dabei fiel ein alter Fehler auf: Die Ufersuche begann auf Höhe 0
und fand seit der Planetenkarte (Gelände um 315 m) nichts mehr, es gab keine Frösche; sie beginnt jetzt am Wasserspiegel.

## D-C15 – Drei Altersstufen für jede Art
Vorgabe des Nutzers: alle Tiere, auch künftige, haben eine Baby- und eine Jungversion. Statt des bisherigen Schalters
„Jungtier ja/nein“ mit artspezifischen Feldern gibt es `Age { Baby, Juvenile, Adult }` und einen Pflichtblock `ages` je Art –
das Laden scheitert ohne ihn, damit keine Art unvollständig dazukommt. Eine Gruppe hat höchstens einen Wurf: Babys und
Jungtiere stammen aus verschiedenen Jahren, gemischt sähe es nach Zufall aus. `group` zählt nur Erwachsene; die Dichte
rechnet den erwarteten Wurf mit, sonst gäbe es mehr Tiere als vorher. Die Modelle bekommen die Stufe als Parameter und
ändern Proportionen und Kleid, nicht nur den Maßstab. Bei kleinen Tieren hält eine Mindestdicke der Teile (0,85 Voxel) dünne
Beine zusammen. Je Stufe und Geschlecht mindestens zwei Varianten; die Zahl der gebackenen Modelle steigt damit, passt aber in
`MAX_INSTANCE_MODELS` (1024), weil nur gezeichnete Varianten registriert werden. Verhalten nach Alter läuft über `from` je Aktion und die
Eingabe `young`. Das Alter ist fest; Wachsen über das Jahr kommt mit dem Kalender (Phase 3).

## D-C16 – Watvögel: Lauern statt Hetzen, Horst als Teil des Nestlings
Der Graureiher (Phase 2) ist wie die Ente ein Vogel mit Zusatzblock (`wade` → `actWader`), weil Fliegen, Warten und Schlafplatz
schon da sind und nur das Gehen am Gewässergrund neu ist. Er geht in langen Einzelschritten (Segmente wie beim Hüpfen) und
prüft je Schritt Tiefe, Stufe und Körperhöhe. Als Ansitzjäger hetzt er nicht: Annäherung mit Pausen, dann ein Stoß mit
Trefferchance; `diet.stealth` senkt, wie stark ihn Beute wahrnimmt, sonst tauchen Frösche ab, bevor er in Reichweite ist. Fischplätze werden
nach Tiefe und Schilffreiheit bewertet: Im ersten Versuch stand er unsichtbar mitten in den Rohrkolben und so tief,
dass die Beine fehlten (Instanzen enden im Bild an der Wasseroberfläche), daher höchstens 0,22 m. Flugwege prüft er 2,2 m über dem Boden,
sonst kommt er nicht aus dem Schilf. Das Modell hat Hals, Beine und Flügel in je zwei Teilen (S-Kurve, Knie, gefaltete Hand).
Der Horst ist ein Modellteil des Nestlings statt Weltgeometrie: Er braucht weder Worldgen noch Edits, steht immer dort, wo Junge
sind, und überlappende Horste von Geschwistern wirken wie ein großer. Leere Horste gibt es dadurch nicht.

## D-C17 – Schwimmer als eigene Fortbewegung, Burg als gezeichnetes Modell am Heim-Ort
Der Biber (Phase 2) teilt mit der Ente nur zwei Handgriffe (ein Bild schwimmen, ein Schritt watscheln, `swimStep`/`waddleStep`), sonst nichts:
kein Flug, dafür Tauchen, Nagen und ein Eingang unter Wasser. Deshalb gibt es `Locomotor::Swimmer`, den der Fischotter mitnutzt, statt
weiterer Sonderfälle im Vogelcode. Der Kellenschlag nutzt die Warnrufe (D-C12), so reagieren auch Enten und Reiher darauf.
Die Burg ist ein Modell am Heim-Ort (D-C10), wie der Horst (D-C16) ohne Weltgeometrie: Edits werden noch nicht gespeichert und eine
Worldgen-Struktur müsste vorab wissen, wo Biber leben. Preis: Man läuft hindurch und kann sie nicht abbauen; als Worldgen-Struktur mit
Damm ist sie auf der Roadmap. Anders als der Horst hängt sie nicht am Modell eines Tiers, weil sie auch sichtbar sein muss, wenn alle
darin schlafen. Eine Burg zählt nur bei gleichem Wasserspiegel wie das Wohngewässer, sonst wäre sie vom Wasser aus nicht erreichbar.
Flüchtende Biber hingen anfangs unter Wasser fest: Ein Schilfhalm ersetzt die Wasservoxel seiner Säule, die Bodensuche (`groundBelow`) sah
dort trockenen Seegrund oder einen zu tiefen Spiegel. Pflanzenvoxel mit Wasser daneben zählen jetzt als Wasser, für alle Tiere.

## D-C18 – Fischotter: Fischfang ohne Fische, Rutschen als eigenes Verhalten
Der Otter (Phase 2) nutzt den Schwimmer des Bibers (D-C17). Neu sind drei Dinge: Fischen, Rutschen, Jagd im Wasser. Fische gibt es noch
nicht, weil Instanzen unter der Wasseroberfläche unsichtbar sind; der Otter taucht deshalb auf Zeit ab und kommt mit fester Chance
mit einem Fisch hoch, der ein Teil seines eigenen Modells ist (sonst auf Größe 0). Sobald es Fische gibt, ersetzt die echte Jagd den Zufall.
Rutschen ist reines Spiel ohne Nutzen für die Bedürfnisse, macht Ufer aber lebendig und zeigt Familien beisammen; geeignete
Böschungen (kein Gegenanstieg, keine Klippe) werden aus den Voxeln gesucht, gibt es keine, endet die Aktion. Tauchende Tiere wählen auf der
Flucht jetzt ein freies Ziel im Wasser: Vorher hoben sich Abdrehen am Ufer und Zurückdrehen zum Ziel auf, und sie standen
unter Wasser still. Weil Schilf seit D-C17 als Wasser zählt, suchen alle Schwimmer (auch die
Ente) ihre Ziele zuerst in schilffreiem Wasser; hindurch schwimmen dürfen sie.

## D-C19 – Jahreszeit für Tiere: Winterfell als zweites Kleid, Rudel und Brunft aus Daten
Der Rothirsch (Phase 3) lebt vom Jahreslauf. Die Tiere lesen dieselbe Jahresphase wie die Pflanzen (`Renderer::yearPhase`), damit Bild
und Verhalten zusammenpassen; sie ist eine normale Eingabe der Bewertungskurven. Das Winterfell ist ein zweiter Satz
gebackener Modelle mit gleichem Seed und anderen Farben: Dasselbe Tier behält Körper und Geweih, Überblenden oder Tönen je
Instanz kann der Renderer nicht. Es kostet nur Speicher beim Backen, registriert wird, was gezeichnet wird. Rudel nach
Geschlecht stehen als Zusammensetzungen mit Jahreskurve in den Daten statt als Sonderfall im Code. Der Kampf ist ein Aktionstyp für zwei:
Ein Tier startet ihn, zieht das andere hinein, und genau eines (kleinerer Seed) entscheidet den Ausgang; sonst entscheiden beide
verschieden. Geweihe werden noch nicht abgeworfen.
Suhlen werden jetzt in Zeitscheiben gesucht: Mehrere Hirsche suchten im selben Bild und kosteten zusammen 55 ms.

## D-C20 – Lebensräume über Verwandtschaft der Biome
Die Arten nannten nur sechs Biome beim Namen. Mit dem neuen Start (D-G29) lag das Dorf auf Trockenrasen, einem Mikrobiom, das keine Art
kannte, und die Umgebung war leer. Statt jede neue Landschaft in jede Art einzutragen, sagt eine Tabelle, welchem bekannten
Biom ein anderes gleicht; ohne Eintrag zählt das Elternbiom. So kann die Weltgenerierung Biome ergänzen, ohne dass Tiere
verschwinden. Dafür ist das Elternbiom über `WorldGenerator::parentBiome` lesbar. `habitat.edge` stand seit dem Reh in den Daten, war aber nie
ausgewertet; jetzt hebt es die Eignung, wo Wald binnen 14 m an offenes Land grenzt.

## D-C21 – Hassen, Reste und Einrollen: Beziehungen über den Räuber hinaus
Mit Krähe und Igel (Phase 3) bekommt die Räuber-Beute-Beziehung (D-C9) Gegenspieler. Hassen dreht sie um: Das bedrängte Tier
bekommt keine neue Verhaltensregel, sondern einen Wert (`harass`), der bei jedem Anflug steigt und als Gefahr gilt; flüchten kann
es schon. Er wird erst nach der Gewöhnung (D-C12) eingerechnet, sonst gewöhnte sich ein ruhender Kauz an die Krähen. Ohne Pause danach
verbrachten die Krähen fast ihre ganze Zeit damit, darum haben sie nach jedem Mal eine Weile genug.
Reste sind bloße Orte mit Restzeit, keine Entitäten: Nur Aasfresser fragen danach, und gezeichnet werden sie als kleines Modell der Krähe,
bewusst nur Federn und Knochen. Einrollen ist ein Schalter am Sichern; Jäger übersehen eingerollte Tiere, damit
Fuchs und Dachs ohne eigene Regel aufgeben. Winterschlaf ist eine gewöhnliche Ruheaktion mit Jahreskurve im Nest.

## D-C22 – Eis ist Boden: eine Abfrage statt eines Winterverhaltens je Art
Das Eis (D-W25) ist ein Zustand ohne Voxeländerung; nur `World::isIce` kennt es. Statt jeder Art Winterregeln zu geben, sieht die eine
Bodenabfrage der Tiere (`groundBelow`) tragendes Eis als festen Boden, ebenso die Navigationskacheln. Daraus folgt fast alles von selbst:
Schwimmer finden dort kein Wasser mehr, Laufende gehen darüber, Reiher finden keine Watstellen. Zwei Dinge brauchten eigenen Code: Wer
beim Zufrieren im Wasser liegt, wird auf die Oberfläche gehoben (sonst steckt er im Eis), und der gemerkte Wasserort von Enten, Bibern,
Ottern und Fröschen wird bei jedem Sinnestakt geprüft, weil er sonst als Ziel stehen bliebe und die Tiere auf dem Eis gründelten.
Wasser-Aktionen sind ohne offenes Wasser nicht wählbar, wie bisher schon beim Frosch. Biber unter dem Eis, Eislöcher und Frösche im
Schlamm am Grund wären natürlicher, brauchen aber Sicht unter Eis und Wasser; das kommt mit den Fischen.

## D-C23 – Geweih im Jahreslauf: gebackene Stufen statt verformbarer Teile
Abwurf, Bast und Fegen sind wie das Winterfell (D-C19) zusätzliche gebackene Modelle desselben Tiers: Das Modell bekommt die Stufe in
`appearance.antlerStage`, die Bastfarben kommen aus einem eigenen Zufallsstrom, damit Körper, Fell und Geweihform in jeder Stufe gleich
bleiben. Ein Geweih als eigener, skalierbarer Teil hätte weniger Speicher gekostet, aber Bast ist nicht nur kürzer: dicker, ohne helle
Enden, mit späten Enden. Gebacken werden nur männliche Tiere ab Jungtier, je Fell drei Stufen; das kostet beim Reh und Hirsch je etwa
6–7 MB Modelle, registriert beim Renderer wird nur, was gezeichnet wird. Die Zeiten stehen als vier Jahresphasen in `antlerCycle`; jedes
Tier liegt nach seinem Seed etwas früher oder später. Die Brunft braucht dafür keine Regel: Zur Brunft sind die Geweihe gefegt.

## D-C24 – Zugvögel: Anwesenheit je Gruppe aus einer Jahreskurve
Ob ein Zugvogel da ist, entscheidet keine Simulation der Reise, sondern eine Kurve `presence` über die Jahresphase und ein fester
Schwellwert je Gruppe (aus dem Gruppenschlüssel). Damit bleibt die Besiedlung deterministisch: Dieselbe Zelle zur selben Jahreszeit hat
dieselben Vögel, im Herbst ziehen die Gruppen nacheinander ab und kommen im Frühling in derselben Reihenfolge zurück. Abziehende Vögel
fliegen sichtbar nach Süden davon und werden dann wie ein Fang entfernt; das Abheben ist der einzige Moment, den der Spieler sehen kann.
Ankunft braucht keinen eigenen Flug: Zellen werden ohnehin neu besiedelt, wenn der Spieler wiederkommt. Der Kuckuck ist der erste Zugvogel,
weil er mit dem vorhandenen Vogelverhalten auskommt und man ihn hört, bevor man ihn sieht; deshalb wird er wie der Bussard von weit her
besiedelt (`farSeen`). Brutparasitismus (Eier in fremden Nestern) fehlt, weil es noch keine Nester der Singvögel gibt.

## D-C25 – Fische: ein Schwarm ist ein Tier, die Fische sind leichte Mitglieder
Jeder Fisch als eigene Entität hätte Wahrnehmung, Entscheidungen und Wegsuche je Fisch gekostet und die Tierzahl gesprengt. Stattdessen ist
der Schwarm das Tier: Er nimmt wahr, entscheidet und bewegt seinen Mittelpunkt; die Fische halten nur einen Platz in seiner Form, mit eigenem
Wackeln, und weichen Ufer und Grund aus (ein Voxeltest je Fisch und Bild). Gezeichnet wird jeder Fisch als Instanz, sodass die Zahl der Instanzen,
nicht die der Tiere, die Grenze ist. Einzelfische wie die Forelle sind Schwärme der Größe eins. Gefangen wird ein Fisch, nicht der Schwarm; so
bleibt der Schwarm als Beute bestehen und schrumpft sichtbar. Statt die Jagd der Reiher neu zu schreiben, nutzt sie die vorhandene Lauer:
Fische kommen vorbei, der Reiher stößt zu. Der Zufallsfang des Otters (D-C18) hängt jetzt an einem Schwarm in der Nähe. Fische sehen das Eis
als Decke, nicht als Boden; auf zugefrorenen Gewässern entstehen aber keine neuen Schwärme (die Besiedlung sucht offenes Wasser).

## D-C26 – Luftschwärme und leuchtende Tiere ohne Renderer-Änderung
Fledermäuse und Glühwürmchen nutzen den Schwarm der Fische (D-C25) mit Höhe über dem Boden statt Tiefe unter dem Spiegel; die Ruhe versteckt
den Schwarm, statt ihn hinzusetzen, weil Quartier und Gras ihn ohnehin verbergen. Das Leuchten braucht keinen neuen Instanzpfad: Die
Instanzen geben schon die Eigenhelligkeit ihres Materials aus, also wird eine leuchtende Palettenfarbe als Farbvariante eines vorhandenen
leuchtenden Materials (`lantern_glow`) angelegt. Sie beleuchtet die Umgebung nicht (Instanzen sind keine Lichtkästen von D-R2), was zu
Glühwürmchen passt. Modelle unter etwa 4 mm Voxelgröße sind im Renderer offenbar nicht zu sehen; Fledermaus (4 mm) und Glühwürmchen
(2,5 mm) liegen deshalb an der Grenze und sind noch nicht im Renderer bestätigt.

## D-C27 – Blütenbesucher: jedes Mitglied fliegt allein, Blüten sind Voxel
Bienen und Hummeln sind Luftschwärme (D-C26), aber ein Schwarm, der als Wolke um seinen Mittelpunkt kreist, sieht nicht nach Bienen aus. Deshalb
bekommt jedes Mitglied einen kleinen eigenen Ablauf (frei, zur Blüte, auf der Blüte, heim, im Nest), während Wahrnehmung und Entscheidung beim
Schwarm bleiben: Er wählt „fressen“ oder „ruhen“, die Mitglieder füllen das aus. Blüten werden nicht als eigene Orte gespeichert, sondern in den
Voxeln gesucht (oberster Voxel einer Spalte aus der Materialgruppe `flowers`, zwei Spalten je Schwarm und Bild); so passen die Besuche immer zu
dem, was dort wächst, auch zu Mohnfeldern, Heide und späteren Gartenblumen, und es braucht nichts aus worldgen. Das Nest ist ein Ort (Loch im
Stamm oder im Boden), kein Modell: Die Tiere verschwinden darin. Die Blühzeit kommt vorerst aus der Jahresphase der Arten, nicht aus der
Blüte der Phänologie (D-W17), weil die Blumenvoxel das ganze Jahr stehen; wenn Blumen einmal jahreszeitlich verschwinden, finden die Bienen
dann von selbst keine mehr. Die Honigbiene ist mit 1,5 mm Voxeln gebaut, die Hummel mit 2 mm, also unter der in D-C26 vermuteten
Sichtbarkeitsgrenze; das klärt dieselbe Sichtprüfung auf der RTX.

## D-C28 – Falter auf dem Blütenbesuch, Raupen ohne Flug
Falter brauchen keine eigene Technik: Sie sind Blütenbesucher (D-C27) ohne Nest. Was sie von Bienen unterscheidet, sind Daten: weites
Zittern auf dem Weg zur Blüte (dieselbe Größe `jitter`, die bei Fledermäusen das Zickzack macht, bestimmt jetzt auch den Umweg zum Ziel),
langsamer Flügelschlag, lange Sitzzeiten und eine Pose, in der die Flügel beim Sitzen langsam auf- und zugehen. Die Raupe als Babystufe
fliegt nicht; statt einer neuen Fortbewegung sitzt jedes Mitglied fest auf dem obersten Pflanzenvoxel in seiner Nähe (`babyCrawls`). Das ist
genug, weil Raupen sich im Spielmaßstab kaum sichtbar bewegen; Futterpflanzen (Brennnessel, Faulbaum) gibt es noch nicht, deshalb taugt jede
Pflanze. Das Flügelmuster ist eine Funktion je Art (`appearance.pattern`), nicht ein Bild, damit es bei jeder Modellvoxelgröße gleich bleibt.

## D-C29 – Rudeljagd als geteilte Beute mit zwei Rollen, Ansitz als Ruheort
Eine Gruppenjagd mit Koordinator, Plan und Positionen je Tier wäre viel Code für wenige, seltene Tiere. Stattdessen teilt das Rudel nur
eine Sache, die Beute (eine kleine Tabelle je Gruppe), und jedes Tier entscheidet weiter selbst: Die Hälfte flankiert auf die abgewandte
Seite, die andere wartet am Rand der Sprintweite, und sobald irgendwer angreift oder die Beute flieht, greifen alle an. Das ergibt Treiben
und Umstellen, ohne dass ein Wolf den anderen steuert, und die Utility-AI wägt die Jagd weiter gegen Flucht und Ruhe ab. Der Riss ist
ebenfalls ein Gruppenwert, so frisst das Rudel gemeinsam, und die Reste ziehen wie bisher Krähen an. Große Beute bekommt eine Chance, sich
loszureißen (`overpower`), damit Wölfe nicht jeden Hirsch reißen. Der Luchs braucht keine neue Aktion: Seine Lauer ist eine Ruhe mit
`lookout`, die die höchste Stelle der Umgebung sucht; von dort sieht er weit, und Tarnung (`stealth`) und Sprint tun den Rest. Die weiten
Wanderungen der Wölfe gehören zur mittleren Simulationsstufe (D10) und bleiben offen; bis dahin sind Wölfe selten und besiedeln wie alle
Tiere ihre Zellen in Spielernähe.

## D-C30 – Meeressäuger als Schwärme mit Atembögen, große Körper aus Teilen
Wale und Delfine bewegen sich wie Fischschwärme (D-C25), nur im Meer statt in Teichen, deshalb keine neue Fortbewegung: Das Meer ist
ein Lebensraum (`sea`) mit Mindesttiefe, und ein Mitglied unterscheidet sich vom Fisch nur dadurch, dass es atmen muss. Das Auftauchen ist
ein Bogen je Mitglied mit eigener Uhr, zurück in die Ausgangstiefe; so tauchen Gruppen nacheinander auf, und der Spieler sieht Rücken,
Finnen, Sprünge und den Blas, ohne dass jemand die Oberfläche planen muss. Der Blas ist kein Partikeleffekt, sondern ein Körperteil aus
weißen Voxeln, das beim Auftauchen wächst; das braucht nichts vom Renderer. Große Körper bestehen aus mehreren Teilen, weil ein
Instanzmodell höchstens 64 Voxel je Achse hat; die Teile geben zugleich die Biegung beim Schwimmen. Die Instanz-Ids der Mitglieder haben
deshalb Platz für acht Teile, und das Laden prüft die Teilgröße, statt einen zu großen Teil stillschweigend nicht zu zeichnen. Größen
sind echt (Schweinswal 1,6 m, Tümmler 2,8 m, Buckelwal 13,5 m).

## D-C31 – Ein Körperbaukasten für Wale und Haie, Rumpf als Gliederkette
Sieben neue große Meerestiere sollten nicht sieben Modellfunktionen werden. Wale und Haie teilen deshalb einen Bauplan: ein Rumpfprofil
(Radius über die Länge, je Art anders: Kastenkopf des Pottwals, spitze Schnauze der Haie, schlanker Blauwal), Rückenflosse, Brustflossen,
Schwanz und Blas, dazu Farben als Funktion der Lage am Körper. Der Rumpf ist eine Kette aus so vielen Gliedern, wie die 64-Voxel-Grenze bei
der Modellvoxelgröße der Art verlangt (der 27-m-Blauwal hat drei, bei 20 cm Voxeln); dieselbe Kette gibt die Schwimmwelle, bei Walen auf und ab,
bei Haien seitlich. Das hält Größen echt, ohne Renderer-Grenzen anzuheben. Haie bewegen sich wie Fische, nur größer; Jagd auf Robben und
Gefahr für den Spieler kommen erst mit Robben und Tauchen.

## D-C32 – Grundbewohner, Kopffüßer und Fabelwesen im selben Schwarmrahmen
Krake, Riesenkalmar, Urhai und Seeschlange brauchen keine neue Fortbewegung: Alle sind Schwärme der Größe eins (D-C25). Für den Kraken
genügt ein Bezug der Tiefe auf den Meeresgrund statt auf den Spiegel (`school.bottom`) und eine Ruhe, die ihn in einer Spalte verschwinden
lässt. Weichtiere bekommen eigene Modelle, weil ihre Gestalt nicht in den Bauplan von Walen und Haien (D-C31) passt; die acht Arme des
Kraken sind vier Teile zu je zwei, damit die Teilzahl je Mitglied unter acht bleibt. Die Seeschlange ist eine Kette aus acht Gliedern, die
größte Länge, die die Teilgrenze bei 0,1-m-Voxeln erlaubt (36 m); ihre Buckel entstehen nur aus der Pose (vertikale Welle während des
Auftauchens), die Bahn bleibt die eines Atembogens (D-C30). Urhai und Seeschlange sind bewusst Fabelwesen und äußerst selten.

## D-C33 – Meerestemperatur als Lebensraum, Quallen als treibende Schwärme
Mantas und manche Quallen leben nur in warmem Wasser. Statt neuer Biome für das Meer genügt die mittlere Meerestemperatur, die die Welt
schon liefert (`seaTemperature`, D-U7): Eine Art nennt ihr Fenster (`habitat.seaTemp`), die Besiedlung prüft es am Ort. So erscheinen
Mantas am warmen Saumriff und Haarquallen im kühlen Küstenmeer, ohne dass die Unterwasserkarte Tiere kennen muss. Quallen sind Schwärme
mit sehr langsamem Tempo und ohne Flucht; ihr Schirm pulsiert in der Pose und bleibt aufrecht, weil die Pose die Neigung aus der
Bewegung nicht übernimmt. Echtes Durchscheinen bräuchte den Renderer; blasse Farben und bei der Leuchtqualle Eigenlicht (D-C26) reichen
vorerst. Der Manta springt über den Atembogen (D-C30), obwohl er nicht atmen muss: der Bogen ist hier nur der Weg zur Oberfläche.

## D-C34 – Robben als Schwimmer ohne Bau, der Ansiedlungsort ist der Liegeplatz
Robben leben halb im Wasser, halb an Land, genau wie der Fischotter (D-C18); sie bekommen deshalb dieselbe Fortbewegung und dieselbe
Aufteilung der Aktionen (mit `water` im Meer, ohne an Land). Einen Bau brauchen sie nicht: Der Punkt am Ufer, an dem die Gruppe angesiedelt
wird, ist ihr Liegeplatz auf Sandbank oder Fels, und Ruhen führt dorthin zurück. So entstehen Liegeplätze aus der Küste selbst, ohne Strukturen
oder Kartenwissen. Ob es dort kühl genug ist, entscheidet die Meerestemperatur (D-C33). Fänge im Meer gibt es noch nicht, weil Seefische fehlen;
das Tauchen bleibt Verhalten ohne Beute.

## D-C35 – Tintenfische aus vorhandenen Bausteinen, Modellmaße nur relativ
Der Gemeine Tintenfisch ist ein Grundbewohner wie der Krake (D-C32, `school.bottom`), nur mit eigenem Modell (flacher Mantel mit
Flossensaum, dessen Welle die Pose trägt); der Kalmar ist der Riesenkalmar im Kleinen. Dabei zeigte die Größenprüfung beim Laden (D-C30),
dass das Kalmarmodell feste Meterangaben enthielt, die nur zum 12-m-Tier passten. Regel für alle Modellfunktionen, die mehrere Arten
bauen: Maße nur relativ zu den Größen aus `appearance` (Länge, Mantel, Spannweite) und zur Modellvoxelgröße, nie absolut.

## D-C36 – Storch und Lerche: Horst auf dem höchsten Punkt, Singflug als eigene Flugbahn
Der Storch braucht kein neues Fortbewegungsmodell: Er ist ein Watvogel wie der Reiher, nur dass seine Suchtiefe bei null beginnt, sodass Wiese
und Graben gleich gut sind. Sein Horst steht nicht in einer worldgen-Struktur, sondern auf dem höchsten Punkt im Umkreis, gesucht von oben
herab in den geladenen Voxeln. So findet er im Dorf von selbst Dächer und Türme, sonst Wipfel, und die Welt braucht dafür keine Änderung. Der
Horst ist eine Requisite der Art wie die Biberburg, keine Voxel: Er stört weder Raycasts noch Navigation, und er verschwindet, wenn das Paar
abzieht. Zum Horst fliegt der Storch erst senkrecht über die Kronen, weil der flache Anflug aus der Wiese fast immer durch Nachbarkronen
führt. Die Thermik des Bussards wurde zu einer gemeinsamen Funktion, statt sie für Watvögel zu kopieren. Der Singflug der Lerche ist keine Folge
von Flugsegmenten, sondern eine Bahn über der Zeit (Steigen, Schweben, gestufter Abstieg), weil Höhe und Dauer des Gesangs das Wesentliche sind;
sein Ende richtet sich nach der Restdauer der Aktion, und andere Aktionen außer der Flucht warten, bis die Lerche unten ist.

## D-C37 – Wandernde Rudel als Punkte auf einem groben Raster (mittlere Stufe von D10)
Wölfe ziehen in Wirklichkeit Dutzende Kilometer, die Nahstufe kennt aber nur 24-m-Zellen um den Spieler. Statt jede Zelle einen Wolf würfeln
zu lassen, gibt es Rudel auf einem 18-km-Raster, jedes ein leichter Datensatz: Revier, Punkt, nächster Wegpunkt. Fern rechnet ein Rudel nur
eine Strecke je Bild; Wegpunkte entstehen aus dem Rudelschlüssel, darum braucht es keine gespeicherte Route, und dieselbe Familie erscheint
bei jeder Begegnung. Nah wird der Punkt zu Tieren, und umgekehrt folgt der Punkt dann der Leitwölfin: Die vorhandene Utility-AI jagt, ruht und
heult weiter, nur ihr Heim wird zum Wegpunkt und die Streif-Aktion zieht dorthin (`travel`). Ein Rudel braucht keine Voxel, so kann es auch
hinter dem geladenen Bereich ziehen und heulen; das Gelände dafür kommt aus der Fernfeld-Abfrage, weil die volle Klimaabfrage für jede neue
2-km-Kachel die Hydrologie rechnet (277 s im ersten Versuch). Weitere Arten bekommen dasselbe mit einem `pack`-Block (Hirschrudel, Zugvögel
auf dem Zug), die ferne Stufe je Region (D10) bleibt offen.


## D-C38 – Ameisenvolk als Schwarm am Boden, Haufen als Requisite, Straßen als feste Punktketten
Die Rote Waldameise braucht keine neue Fortbewegung: Ein Volk ist ein Schwarm (D-C26), dessen Mitglieder nicht fliegen, sondern auf einer
bekannten Fläche laufen. Die Welt hat schon Ameisenhaufen aus Voxeln (worldgen, D25); ein Volk zieht deshalb zuerst in einen solchen Haufen im
Umkreis von 14 m, damit es keine leeren Haufen neben Ameisen ohne Haufen gibt (ein Volk je Haufen). Nur wo keiner liegt, bringt die Art ihren
Haufen als Requisite mit (`prop` „anthill“, wie Biberburg und Storchenhorst), auf einem sonnigen, ebenen Platz mit Bäumen in der Nähe; dessen
Oberfläche ist eine Formel (`anthillHeight`), aus der auch das Modell gebaut wird. In beiden Fällen wird die Kuppel beim Ansiedeln einmal als
Höhenraster (eine Zelle je Voxel) abgelegt, auf dem die Ameisen laufen – so stimmen Bild und Bewegung ohne Abfragen je Tier und Bild. Die Ameisenstraßen werden einmal
beim Ansiedeln als Punktketten aus den geladenen Voxeln gelegt (unter Pflanzen hindurch, über Totholz und Stufen, an einem Stamm hinauf; die erste
führt zum nächsten Baum); danach kostet jede Ameise nur eine Interpolation. Hin- und Rückweg liegen auf zwei Spuren, Heimkehrer tragen oft eine
Last (eigener Modellteil, im Ruhezustand auf Größe null). Babys und Jungtiere sind kleine Arbeiterinnen und frisch geschlüpfte, helle Tiere,
die auf dem Haufen bleiben. Ameisen spüren den Spieler durch den Boden (kein Sichtstrahl), Alarm lässt alle herausströmen und schneller laufen.
Gezeichnet werden die winzigen Tiere nur bis `school.drawDistance`, der Haufen weiter.

## D-C39 – Turmfalke: Rüttelflug als eigene Flugbahn, Jagd wie beim Bussard
Der Turmfalke ist ein Vogel wie der Bussard; neu ist nur, wie er sucht. Statt in der Thermik zu kreisen, steht er im Rüttelflug an einer Stelle
über offenem Boden: Eine Flug-Wanderung mit `hover` (Höhenfenster in m) wählt Platz um Platz im Heimrevier, über dem bis über die Schwebehöhe
nichts Festes steht, fliegt hin und hängt dort einige Sekunden still in der Luft (schnelle flache Flügelschläge, Körper aufgerichtet, wenige
Zentimeter Drift). Danach geht er mit einiger Wahrscheinlichkeit ein paar Meter tiefer und rüttelt erneut, sonst zieht er zum nächsten Platz,
meist in der Nähe. Beute entdeckt er mit der vorhandenen Wahrnehmung aus der Luft; die Jagdaktion stößt wie beim Bussard aus dem Flug herab. Die
Schwebe-Plätze brauchen keine geladenen Voxel unter der Schwebehöhe (Boden aus dem Generator), und laufende Flugabschnitte gehen auch über der
geladenen Box weiter – vorher blieben Vögel dort in der Luft stehen. Steckt er beim Abflug in einer Krone, steigt er senkrecht über sie (wie
der Storch, D-C36).

## D-C40 – Maulwurf: Gänge ohne Voxel, Hügel als wachsende Requisiten
Der Maulwurf lebt unter der Erde; gezeigt wird nur, was man von ihm sieht. Seine Gänge sind keine Voxel, sondern ein Punkt, der als Zufallsweg
durch das Revier (12 m) läuft und nur grabbaren Boden betritt (Materialgruppe `moleSoil` unter Gras und Streu, nicht unter Wasser, Holz, Fels,
Sand). Alle 1–2,6 m wirft er einen Hügel auf. Weil Edits noch nicht gespeichert werden (Plan: „erst nach Persistenz“), sind die Hügel Requisiten
wie Biberburg und Ameisenhaufen, gehören dem Tier und wachsen in Schüben über die Größe der Instanz; frische und alte (gesetzt, begrünt) sind
eigene Modelle. Beim Ansiedeln liegen schon ältere Hügel entlang einiger Gänge, damit ein Revier nicht leer beginnt; über 18 verschwindet der
älteste außer Sicht. In einem Teil der Schübe schaut das Tier aufgerichtet mit Rüssel und Händen aus der Spitze – nur dann ist es Beute. Schritte
in der Nähe lassen es still halten, wer stillsteht, wird nach wenigen Sekunden vergessen, damit man es beobachten kann. Er ist ein Läufer: Für
das Abwandern der Jungtiere im Frühsommer (oberirdisch, Beute für Fuchs, Bussard, Kauz, Storch) dient der vorhandene Läufercode; eine neue
Aktionsart `dig` und das Feld `"to"` (ältestes Alter einer Aktion) kommen hinzu. Hügel gefangener Tiere bleiben stehen; beim Entfernen eines Tiers
mit der Population gehen sie mit (neu gesät, wenn es wiederkommt). Die worldgen-Maulwurfshügel bleiben unabhängig davon Deko.

## D-C41 – Gämse: Hochgebirgstier aus vorhandenen Bausteinen, Flucht bergauf
Das Hochgebirge hatte keine Tiere. Die Gämse braucht kaum Neues: Sie ist ein Läufer mit eigenem Körper (Huftier wie das Reh, gleiche Posen), lebt
in Rudeln nach Geschlecht und Jahreszeit wie der Rothirsch (D-C21), warnt mit einem Pfiff wie die Warnrufer (D-C12) und ruht auf erhöhten Plätzen
wie der Luchs (D-C29). Neu ist nur, wohin sie flieht: Mit `uphill` sucht die Flucht unter mehreren Richtungen weg von der Gefahr die, deren Gelände
am höchsten liegt – ins steile Gelände, wohin ihr Räuber schlecht folgen. Das Ziel wird nur aus der Geländehöhe gewählt (eine Abfrage je Richtung
beim Fluchtbeginn), der Weg selbst bleibt Sache der Navigation und der großen Sprunghöhe (2 m). Sie läuft nie auf die Gefahr zu; kommt diese von
oben, weicht sie seitlich oder talwärts aus. Beute für Wolf und Luchs.

## D-C42 – Murmeltier: Familie am Bau, Pfiff nur auf eigene Gefahr
Das Murmeltier ist ein Läufer mit Bau (Heim-Ort `sett` zwischen Steinen) und braucht keine neue Fortbewegung; sein Körper hat die Teile der Maus,
damit es mit deren Posen läuft und beim Sichern Männchen macht. Wie die Gämse warnt es mit einem Pfiff, den alle Arten in Hörweite hören (D-C12).
Zwei laute Rufer nebeneinander schaukelten sich dabei auf: Jeder Pfiff hob den Alarm der anderen, die selbst wieder pfiffen. Deshalb pfeifen
Murmeltier und Gämse nur auf eigene Gefahr (Eingabe `threat`, die gehörte Rufe nicht enthält); ein gehörter Pfiff hebt den Alarm und lässt das
Tier aufrecht sichern, bis es die Gefahr selbst sieht. Sonnenbaden ist Ruhe auf einem Ausguck wie beim Luchs; Ausguckplätze liegen jetzt nur auf
Fels und Boden, nicht auf Büschen und Laub (vorher standen Tiere auf Kronen). Winterschlaf wie beim Igel als Ruhe im Bau nach Jahreszeit.


## D-C43 – Gämse mit Halsgelenk, Murmeltier ganz aufrecht
Die Gämse erreichte beim Äsen den Boden nicht: Hals und Kopf waren ein Teil mit einem Gelenk vorn an der Brust, und der kurze Hals reichte auch
ganz nach unten gedreht nicht bis ins Gras (Maul ≈ 0,2 m darüber). Statt den Rumpf zu verbiegen, hat sie jetzt ein eigenes Teil `neck`, tief in der
Brust angelenkt, und den Kopf am Genick daran. Beim Äsen schwingt der Hals weit hinunter, der Kopf hebt sich am Genick wieder, die Vorderläufe
stehen etwas breiter; in allen anderen Posen dreht `poseDeer` Hals und Kopf weiter gemeinsam (die Kopfdrehung geht auf den Hals), so bleiben
Reh und die übrigen Körper unberührt. Das Murmeltier macht beim Sichern und Pfeifen jetzt ganz Männchen: Der Rumpf kippt um den Punkt, auf dem
das Hinterteil sitzt (statt um seine Mitte), Kopf waagerecht, Vorderpfoten hängen vor der Brust, der Schwanz liegt hinten am Boden. Die Maus behält
ihr halbes Männchen (Schalter `upright` in `poseMouse`).

## D-C44 – Turmfalke an Türmen und Ruinen
Turmfalken brüten an Gebäuden und Felsen, nicht im Wald. Ein Falke, in dessen Umkreis (200 m) ein Ort einer seiner Arten liegt (Turm, Ruinen, Hof,
Burg-, Kapellen-, Mühlenruine, Wüstung, Kloster, Aquädukt, Brücke, Tor und Wachturm im Grenzwall, das Dorf; `ledges.places`), lebt dort: Sein Heimort
wird die Mitte des Orts, er sitzt meist (75 %) und schläft fast immer auf dessen Mauerkronen, Simsen und Dächern statt in Kronen. Gesucht wird
über die Orte der Weltgenerierung (`pointsOfInterest`), nicht über die Platzierungen: Diese bauen dafür Hunderte Spalten (über 2 s). Auch die Orte
kosten beim ersten Mal in einer Gegend bis 8 s, weil sie dann erst erzeugt werden; deshalb läuft die Abfrage als Job (`CreatureContext::jobs`),
eine je Art und 100-m-Zelle, und der Falke zieht um, sobald sie fertig ist. Bis dahin lebt er wie bisher. Die Simsplätze sucht `findLedge` erst, wenn
die Voxel am Ort geladen sind (von oben, erster fester Voxel ohne Pflanzen, Laub, Holz der Bäume und Wasser, mindestens 3,5 m über dem Boden).

## D-C45 – Fische des Tangwalds: Lebensraum nach Meeres-Charakter
Bisher wählten Meerestiere ihren Ort nur nach Tiefe und Wassertemperatur. Für Fische, die an eine Unterwasserlandschaft gebunden sind, gibt es
jetzt `habitat.seaCharacters`: Ids der Meeres-Charaktere aus `underwater.json` (Tangwald `tangwald`, Felsriff `riff` …). Ein Schwarm entsteht nur,
wo `WorldGenerator::seaCharacter` einen davon meldet; dafür gibt der Generator den Namen eines Charakters heraus (`seaCharacterName`, eine Zeile
neben `seaCharacterLabel`). Die ersten Arten sind Pollack (Schwarm im freien Wasser zwischen den Stängeln) und Gefleckter Lippfisch (einzeln am
Grund, `bottom`). Beide sind neue Formen des vorhandenen Fischmodells statt eigener Körper: Sie schwimmen und schlagen mit dem Schwanz wie
Rotauge und Forelle. Robben, Delfine und Schweinswal jagen sie noch nicht; die Meeresjäger haben noch keine Beutelisten.

## D-C46 – Hering und Makrele: Schwärme des offenen Meers
Damit das Meer überall belebt ist, nicht nur an Tangwald und Riff, schwimmen Hering (kühles Wasser bis 16 °C, ab 8 m Tiefe) und Makrele (8–20 °C,
ab 6 m) in großen Schwärmen im freien Wasser; ihr Ort hängt nur an Tiefe und Wassertemperatur, nicht am Meeres-Charakter. Ein Schwarm ist wie
bisher eine Kreatur mit bis zu 40 Mitgliedern (Obergrenze der Schwärme); wirklich große Heringsschwärme bräuchten eine höhere Grenze oder mehrere
Schwärme dicht beieinander (offen).
Beide sind weitere Formen des Fischmodells (`herring`, `mackerel`). Als Beute der Meeresjäger kommen sie in einem eigenen Schritt dazu.

## D-C47 – Meeresjagd: Robben, Wale und Haie jagen die Schwärme
Die Meeresjäger bekommen Beutelisten (`diet`) und eine Aktion `hunt`: Schweinswal (Hering, Pollack, Kalmar), Großer Tümmler (Makrele, Hering,
Pollack, Kalmar, Tintenfisch), Orca (Robben, Makrele, Hering, Schweinswal), Seehund und Kegelrobbe (Hering, Pollack, Lippfisch, Makrele, Kalmar),
Weißer Hai (Robben, Schweinswal, Makrele) und Blauhai (Makrele, Hering, Kalmar). Die Fluchtregeln der Beute ergeben sich wie bisher aus `diet`.
Ein Jäger, der selbst ein Schwarm ist (`locomotion: fish`, alle Wale und Haie), jagt als Gruppe: Der Mittelpunkt zieht mit 1,6-fachem Tempo zur
Beute, ab `pounce` m mit 2,4-fachem, und das Mitglied, das ihr am nächsten ist, stößt allein auf den nächsten Fisch (oder die Robbe) zu; erreicht
es ihn auf `catch` m, ist er gefangen (`catchPrey` mit dem Ort des Stoßes). Danach schluckt die Gruppe `eat` s und zieht langsam weiter. Schwarm-
jäger sehen nur Beute im Wasser (`Motion::Mode::Water`): Robben auf der Sandbank oder abgetaucht (`Hidden`) sind sicher. Robben jagen wie der
Otter an der Oberfläche, fangen aber Fische bis `diet.dive` m unter sich (Seehund 20 m, Kegelrobbe 25 m).
Die Beute wehrt sich als Schwarm: Fische nahe dem Jäger schießen von ihm weg (Blitzflucht, alle Schwärme); Hering und Makrele (`school.ball`)
drängen sich dabei zu einem engen, kreisenden Köderball zusammen und steigen nach oben, statt wie die anderen auseinanderzustieben und
abzutauchen. `--creature-test` meldet „Meeresjagd: n Angriffe, m× Köderball“ und die Fänge je Paar.
Offen: Robben fliehen vor dem Orca noch ins Wasser statt an Land, Robben tauchen beim Jagen nicht sichtbar ab, Schwärme höchstens 40 Fische.

## D-C48 – Fische des kühlen Meers und des Brackwassers
Neue Arten: Kabeljau (Grundtrupps an Fels, Tang, Muschelbänken und im Eismeer), Scholle (Sand, Seegras, Maërl) und Flunder (Brackwasser,
Mündung, Sand) als Plattfische, Meeräsche (Schwärme im Brackwasser, in Mündungen, Lagunen und auf Seegraswiesen) und Roter Thun (seltene, schnelle
Trupps im offenen Meer ab 15 m, jagt Hering, Makrele und Kalmar mit der Meeresjagd aus D-C47). Alle sind Formen des Fischmodells (`cod`, `flat`,
`mullet`, `tuna`). Plattfische liegen auf der Seite: Das Modell ist flach und breit, beide Augen liegen oben, ein Flossensaum läuft rundum, und der
Schwanz ist ein eigenes Teil `tail_flat`, das auf und ab schlägt statt seitlich. Sie leben am Grund (`school.bottom`) wenige Zentimeter darüber und
liegen lange still. Robben fressen Kabeljau und Plattfische, Schweinswal und Tümmler Kabeljau, der Tümmler Meeräschen; der Orca jagt den Thun.
Der Thun ist 2,2 m lang; damit kein Teil länger als 64 Voxel wird, hat er Voxel zu 4 cm.

## D-C49 – Warme Riffe: Papageifisch, Doktorfisch, Barrakuda, Meeresschildkröte
Für Saumriff, Korallengarten und Lagune: Signal-Papageifisch (kleine Gruppen am Grund, große Schuppen, Schnabel; Endphasen-Männchen grün mit rosa
Rändern über `appearance.maleBack`/`maleFlank`/`maleNet`/`maleFins`, Weibchen rotbraun-grau), Paletten-Doktorfisch (lose Schwärme über den Korallen,
hoher flacher Körper, blau mit schwarzem Band, gelber Schwanz) und Großer Barrakuda (Lauerjäger: ruht reglos im freien Wasser und jagt mit der
Meeresjagd aus D-C47 Rifffische, Meeräschen, Makrelen). Alle drei sind Formen des Fischmodells (`parrot`, `tang`, `barracuda`).
Die Grüne Meeresschildkröte hat einen eigenen Körper `turtle`: flacher Panzer mit Schildern und strahligem Muster, heller Bauchpanzer, Kopf mit
Schnabel, lange Vorderflossen (`flipper_fl/fr`, schlagen langsam auf und ab wie Flügel), kleine Hinterflossen. Sie ist ein Schwarm aus einem Tier
und atmet wie die Wale über `school.breathe` (alle 1–3 Minuten an die Oberfläche). Sie weidet auf Seegraswiesen, in Lagunen und am Riff; der Weiße
Hai jagt sie selten.

## D-C50 – Walross, Taschenkrebs und Hummer
Das Walross ist eine dritte Robbenform (`appearance.kind: "walrus"` im Körper `seal`): 3 m, dicke, faltige rosabraune Haut, breites Borstenpolster an
der Schnauze und Stoßzähne (Bullen länger, Kälber ohne). Es lebt in Gruppen von 3–8 an kalten Küsten (Meer bis 6 °C), liegt an Land und taucht
nach Muscheln (die `fish`-Aktion der Robben, ohne Fischfang aus Schwärmen und ohne `diet`).
Taschenkrebs und Europäischer Hummer haben einen gemeinsamen Körper `crab` (`kind`: `crab` oder `lobster`): Beine je Seite als ein Teil
(`legs_l`, `legs_r`, schwingen beim Laufen gegeneinander), Scheren `claw_l`, `claw_r` (zwicken ab und zu, erhoben bei Alarm). Der Krebs ist seitlich
gebaut (Gesicht nach +x), damit er seitwärts läuft, wenn das Tier geradeaus zieht. Beide sind Bodenschwärme (`school.bottom`) wenige Zentimeter über
dem Grund, nachts unterwegs, tagsüber in Spalten versteckt (Ruhe); Felsgrund, Muschelbänke, Tang, Sand. Die Kegelrobbe frisst selten Taschenkrebse.

## D-C51 – Basstölpel: Stoßtauchen aus der Luft
Der Basstölpel ist ein schwimmender Vogel (`swim`, Verhalten `actWaterBird`) mit einem neuen Teil `seaBird`, der vor der Schwimmlogik läuft,
sobald die Art `diet.plunge` hat:
- **Streifen** (`wander` mit `seaFlight: [min, max]`): Flugstrecken 10–35 m über offenem Meer (Meer laut `climateAt`, mind. 2 m tief), erst nahe der
  letzten, immer im `homeRadius` um die Kolonie.
- **Stoß** (`hunt`): Beute sind Schwärme im Wasser, deren Tiefe höchstens `diet.dive` m beträgt (Wahrnehmung wie bei den Meerjägern, D-C47). Der Vogel
  steigt auf `diet.plunge` m über den Schwarm (Zustand `Motion::plunge` 1), legt darüber die Flügel an und stößt mit 22 m/s senkrecht auf den
  nächsten Fisch (2, Pose `Stand` = Flügel angelegt, Neigung aus der Flugrichtung), bleibt 2–5 s unter Wasser (3; mit `diet.plungeCatch` ein Fisch
  über `takeFish`, der Schwarm stiebt auseinander), steigt auf (4) und schluckt schwimmend (`eat`). Höchstens vier Versuche je Jagd, dann Pause.
- Andere Aktionen, die in der Luft beginnen, gleiten aufs Meer hinunter (Ruhe an Land: zurück zur Kolonie).
- Flug, Stoß und Schlucken brauchen keine geladenen Voxel; die Vögel fliegen weit hinaus und verschwinden wie alle Tiere jenseits von 95 m.
- **Kolonie**: `habitat.cliff` (m) – Meeresvögel siedeln nur auf trockenem Boden, der so hoch über dem Meer liegt (innerhalb `waterDistance`).
  Dunenjunge (`ages.baby.nest`) bleiben dort sitzen und betteln, statt wie Entenküken mitzuschwimmen.
Modell `gannet` über `buildBirdShape` (zigarrenförmig, lange schmale Flügel, spitzer Schwanz, Dolchschnabel ohne Haken). Die Klänge sind Platzhalter
(Reiher, Robbe), eigene Rufe und ein Aufschlag sind ein Wunsch an sound.


## D-C52 – Robben fliehen vor Orca und Hai an Land
Bisher tauchten Robben vor jeder Gefahr ab, auch vor Jägern des Wassers. Jetzt gilt: Ist die Gefahr eine Art mit Fortbewegung `fish` (Orca, Weißer Hai),
merkt sich die Robbe das 30 s lang (`Motion::seaFear`, auch wenn der Jäger abtaucht oder kurz außer Sicht ist). Bei Flucht oder Sichern in dieser Zeit
- taucht sie nicht ab (ist sie schon unter Wasser, kommt sie hoch), sondern schwimmt zum nächsten flachen Ufer, 0,3–2 m über dem Wasser (keine Klippen):
  erst ihr Liegeplatz (`home`), wenn er höchstens 60 m entfernt ist, sonst der nächste solche Punkt im Umkreis von 40 m, Punkte vom Jäger weg zählen näher;
- an Land kriecht sie ein Stück vom Wasser weg und schaut zum Wasser; andere Aktionen, die ins Wasser führen, wartet sie ab.
An Land wirkt ein Jäger des Wassers nur mit 35 % (`senseCreatures`). Der Test zählt „Robbenflucht“.

## D-C53 – Meerestiere nach Wassertemperatur
Tümmler, Schweinswal, Riesenhai, Weißer Hai, Blauhai und Krake hatten keine `habitat.seaTemp` und erschienen deshalb auch im Eismeer bzw. in
den Tropen. Jetzt (Jahresmittel des Meeres, °C): Schweinswal −1–18, Großer Tümmler 10–32, Riesenhai 6–20, Weißer Hai 12–26, Blauhai 12–28,
Gemeiner Krake 10–30. Weltweit bleiben Orca, Buckel-, Blau-, Finn- und Pottwal (wandern zwischen Polar- und Warmwasser) sowie Riesenkalmar und
die Fabelwesen.

## D-C54 – Robben tauchen sichtbar nach Fischen
Robben fingen Fische eines Schwarms bisher an der Oberfläche, bis `diet.dive` m tief unter sich. Jetzt tauchen sie sichtbar: Ist der Schwarm
höchstens 10 m entfernt, sinkt die Robbe auf die Tiefe des nächsten Fisches (höchstens `diet.dive`, 0,6 m über dem Grund; 1,2 m/s hinab, 1,6 m/s hinauf),
Kopf beim Abtauchen nach unten, beim Auftauchen nach oben (`Motion::diveDepth`). Gefangen wird, wenn sie bis auf `catch` und 1 m Höhe am Fisch ist.
Mit dem Fang steigt sie auf und frisst erst an der Oberfläche; nach 40 s unter Wasser holt sie Luft; jede andere Aktion bringt sie langsam nach oben.
Sie bleibt dabei sichtbar (anders als das Abtauchen auf der Flucht, `Hidden`). Der Test zählt „Robbenjagd“.

## D-C55 – Wildkaninchen
Das Wildkaninchen nutzt den Körper `hare` mit neuen `appearance`-Werten: `earLength` und `legLength` (Faktoren; kürzere Läufe setzen den Rumpf tiefer),
`earTips: false` (keine schwarzen Ohrspitzen) und `tailTop: "fur"` (Blume oben fellfarben statt schwarz); Größe 0,66–0,74 des Hasen, ≈ 40 cm.
Es lebt in Kolonien von 3–7 Tieren um einen Bau (`home.type: "sett"`, bevorzugt sandig und trocken), äst in der Dämmerung höchstens 25 m vom Bau,
sonnt sich tags und flieht nicht weit wie der Hase, sondern in den Bau (`flee` mit `home`), wo es eine Weile bleibt. Beute von Rotfuchs (0,8),
Luchs (0,6), Mäusebussard (0,3) und Wolf (0,2). Klänge (Klopfen mit den Hinterläufen) fehlen noch – Wunsch an sound.

## D-C56 – Tiere der Mangroven
Wunsch von underwater, vom Nutzer gewählt: Mangroven-Jungfische (Schwarm, Fischform `herring` mit 7 cm), Schlammspringer (neuer Körper `mudskipper`
mit den Teilnamen des Froschs, damit er wie ein Frosch hüpft: Brustflossen = `leg_fl/fr`, Bauchflossen = `leg_hl/hr`; Fortbewegung `hopper`, flieht ins Wasser),
Winkerkrabbe (Körper `crab` mit `kind: "fiddler"`: Stielaugen, Männchen mit einer riesigen Schere in `appearance.claw`, die bei `call` auf und ab winkt;
Fortbewegung `hopper` mit Loch als Heim) und Seegurke (neuer Körper `seacucumber`, Bodenschwarm, kaum Bewegung).
Ansiedlung: Meerestiere mit `habitat.biomes` siedeln nur dort, wo das Biom am Ort in der Liste steht; dafür nehmen sie auch Flusswasser (die Mangroven liegen an
Mündungen der großen Ströme, ihr Wasser gilt als Fluss). Alle vier mit `seaTemp` ab 18–20 °C. Bemerkt dabei: in der Testmangrove leben Bachforelle und Rotauge
(Süßwasserfische ohne Temperaturgrenze) – bei Gelegenheit begrenzen.

## D-C57 – Klima für Süßwassertiere
Bachforelle und Rotauge lebten in der tropischen Mangrove, weil Teich- und Flussarten keine Temperaturgrenze hatten. `habitat.tempMean` [min, max] °C gilt für alle
Arten an Teich, See und Fluss (nicht Meer): die Meerestemperatur der Planetenkarte (`seaTemperature`, Jahresmittel auf Meereshöhe), um 6,5 °C je km Höhe des Ufers gekühlt –
dieselbe Größe wie bei `seaTemp` (D-C33), nur auf der Höhe des Ufers. Kein eigenes Biom- oder Gewässermerkmal: Wärme ist der Grund, warum die Arten fehlen.
Fenster: Bachforelle −4–15 (kaltes, sauerstoffreiches Wasser), Rotauge −2–21, Teichfrosch 2–22, Biber −6–15, Fischotter −4–22, Stockente −4–24, Graureiher 0–26.
Tropische Süßwassertiere fehlen damit vorerst ganz.

## D-C58 – Tropische Süßwasserfische
Seit D-C57 lebten in tropischen Flüssen und Seen keine Fische mehr. Vom Nutzer gewählt: Buntbarsch (Nil-Tilapia), Piranha (Roter Sägesalmler), Raubwels
(Rotflossen-Antennenwels, 1,3 m) und Schützenfisch. Alle vier sind Formen des Fischkörpers (`appearance.form`: `cichlid`, `piranha`, `catfish`, `archer`), kein
neuer Körper: Unterschiede liegen in Umriss, Kopf (Unterkiefer mit Zähnen, Barteln, Maul nach oben), Flossen und Zeichnung. Der Wels braucht wegen seiner Länge
2,5-cm-Modellvoxel (`modelVoxel` 0,025), der Buntbarsch 7 mm (Teilgrenze 64 Voxel). Buntbarsch, Piranha und Wels siedeln wie Rotauge an Süßwasser mit
`habitat.tempMean` (D-C57), der Wels erst ab 1,2 m Tiefe und mit Nachtjagd; der Schützenfisch lebt wie die Mangroven-Jungfische (D-C56) im Wasser der
Mangroven (`biomes`, `seaTemp`). Sein Wasserstrahl auf Insekten fehlt noch: Er bräuchte Tropfen als Voxel-Instanzen und ein Ziel an den Wurzeln.

## D-C59 – Wasserschwein und Schmuckschildkröte
Vom Nutzer gewählt (große und kleine Tiere an tropischen Gewässern, „weniger fischmäßig“). Beide sind Schwimmer wie der Biber (D-C17): An Land gehen und liegen sie,
im Wasser schwimmen sie an der Oberfläche, bei Gefahr fliehen sie ins Wasser und tauchen ab. Neue Körper, weil Bau und Haltung zu keinem vorhandenen passen:
`capybara` (Rumpf, Kopf, vier Beine, kein Schwanz; Vorderbeine kürzer, Rumpf hinten hoch; Männchen mit Duftdrüse) und `slider` (Panzer, Kopf am Hals, der bei Gefahr
in den Panzer gleitet, vier Schwimmfüße mit Krallen, Schwanz; die Süßwasserschildkröte geht an Land, die Meeresschildkröte `turtle` nicht). Ohne Heim: Der Ruheplatz ist
das Ufer am Ansiedlungsort. Das Wasserschwein liegt mittags im Wasser (`rest` mit `water`), weidet in der Dämmerung; die Schildkröte sonnt sich tags an Land (`rest`
ohne `water`) und schläft nachts im Wasser. Klima über `habitat.tempMean` (D-C57): Wasserschwein 19–30 °C, Schmuckschildkröte 16–30 °C. Klänge (Bellen und
Pfeifen des Wasserschweins, Plumpsen der Schildkröte) fehlen noch, ebenso Jäger (Krokodil folgt).

## D-C60 – Flusspferd und Nilkrokodil
Vom Nutzer gewählt, große Tiere an tropischen Gewässern. Beide sind Schwimmer wie Biber und Wasserschwein (D-C17, D-C59), jeweils mit eigenem Körper:
`hippo` (Rumpf, riesiger Kopf, Unterkiefer `jaw` mit Hauern als eigener Teil, vier Säulenbeine, Schwanz) und `crocodile` (flacher Rumpf mit Hornschilden, Kopf mit
beweglichem Unterkiefer `jaw`, Schwanz in zwei Teilen `tail`/`tail2` für die Schwimmwelle, gespreizte Beine). Modellvoxel 5,5 cm bzw. 3,5 cm (Teilgrenze 64 Voxel);
Schlüpflinge des Krokodils sind damit nur grobe Klötzchen.
Rufen im Wasser zeigt jetzt die Ruf-Pose statt der Schwimm-Pose (Gähnen des Flusspferds, auch Wimmern des Bibers und Pfeifen des Otters).
Flusspferd: tags im Wasser (`rest` mit `water`), nachts weit an Land weiden, gähnen (`call` mit `water`). Krokodil: sonnt sich tags an Land mit offenem Maul (`rest`),
lauert im Wasser, jagt als Schwimmer (`diet`: Wasserschwein, Schmuckschildkröte, Buntbarsch, Piranha; `stealth` 0,3). Klima über `habitat.tempMean` (D-C57):
Flusspferd 20–30 °C, Krokodil 21–32 °C. Offen: Angriffe des Flusspferds auf den Spieler und andere Tiere, Krokodile an Kadavern, Klänge.

## D-C61 – Warmes Meer: Riffhai, Muräne, Rotfeuerfisch, Igelfisch
Vom Nutzer gewählt (erster Teil von „Warmes Meer“; Anemone mit Clownfisch, Seepferdchen, Würfelqualle und Galeere folgen). Keine neuen Körper:
- **Schwarzspitzen-Riffhai**: Haiform `kind: "blacktip"` im Baukasten D-C31 (grau, heller Flankenkeil, schwarze Spitzen an Rücken-, Brust- und Schwanzflosse),
  Schwarm von 1–3 über Riff, Lagune und Seegras, jagt mit der Meeresjagd (D-C47) Doktor- und Papageifisch, Meeräschen, selten den Igelfisch.
- **Grüne Muräne**: Form `moray` des Fischkörpers, aber mit eigenem Aufbau (`buildMoray`): drei Teile `body`, `mid`, `tail`, über die in `poseFish` eine Welle
  läuft. Bodenfisch; `rest` macht Bodenschwärme unsichtbar (in der Spalte, wie beim Kraken), tags liegt sie so. Sie jagt in der Dämmerung, weil die Rifffische
  nachts ebenfalls unsichtbar schlafen und nicht zu fangen sind. Offen: Kopf aus der Spalte schauen lassen, Beute aus dem Schlaf holen.
- **Rotfeuerfisch**: Form `lion`; Brustflossen als gespreizte, gebänderte Strahlenfächer, 13 freie Rückenstacheln. Sein Schweben ist `wander` mit 1,5 m Radius,
  nicht `rest`, damit er tags sichtbar bleibt.
- **Igelfisch**: Form `puffer` mit einem Teil `spines` (90 Stacheln). Schwärme zeigen auf der Flucht jetzt die Pose `Alert` auch für Fische (bisher nur Ameisen);
  `poseFish` bläst dann den Körper auf das 1,5-Fache auf und richtet die Stacheln auf (Teilskalierung, gleichmäßig). Das Aufblasen geschieht sofort, ohne Übergang.
Klänge fehlen (für Fische ohnehin kaum nötig).

