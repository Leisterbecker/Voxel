# Entscheidungen – Spieler (D-P)

Kurz begründet, damit spätere Änderungen bewusst passieren. Neue Einträge **unten anhängen**, fortlaufend nummeriert.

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

## D-P2 – Gegenstände in der Hand: Werkzeug rechts, Baumaterial links
Der Spieler hält rechts ein Werkzeug (Spitzhacke) und links einen kleinen Block des gewählten Baumaterials (Tasten 1–9),
beide als Voxel-Instanzen an den Händen der Figur (D-P1, D-R3). So sieht man in der Ego-Sicht, womit man abbaut und was
man baut, und die Figur trägt in der dritten Person dasselbe.
* **Gegenstände als Daten** (`assets/items.json`, `game/player/Items.*`): je Gegenstand Formen in Metern relativ zum
  Griffpunkt (`box` oder `rod` mit Radius bzw. Verjüngung), benannte Farben, eigene Voxelgröße (Spitzhacke und Axt
  12,5 mm, Schaufel 15 mm; je Achse ≤ 64 Voxel), Haltung in der Hand (`hold`), `digSpeed` für später. Stiel entlang +y,
  Arbeitsende nach −z. Die Farben werden wie beim Körper vor dem Upload zu Materialien. Das ist die Grundlage für das
  Inventar (Gegenstand = Eintrag in `items.json`).
* **Block links**: 7³ Voxel zu 12,5 mm aus dem echten Weltmaterial (keine Palette), je Material beim ersten Gebrauch als
  Modell angemeldet.
* **Haltepose**: Mit etwas in der Hand kommt der Arm vor den Körper (`BodyAnim::hold`, weich überblendet) und folgt dem
  Blick (nach oben voll, nach unten zu 55 %), damit Werkzeug und Block in der Ego-Sicht unten rechts/links bleiben.
  Abbauen: Ausholen nach hinten-außen (der Arm darf nicht vors Gesicht), dann Schlag nach unten; Bauen: die linke Hand
  stößt den Block vor. Ohne Werkzeug bleibt der alte Armschwung.
* **Prüfen ohne GPU**: `--player-catalog` schreibt `item_<id>.bmp`, `player_tools.bmp` (Posen mit Werkzeug) und
  `player_ego.bmp` (CPU-Strahlen aus dem Auge, 75° Sichtfeld wie im Spiel); der Augenabstand wird jetzt auch gegen die
  Gegenstände geprüft. Die Ego-Bilder haben die Haltung festgelegt: zuerst saßen die Hände unter dem Bildrand, die
  Hacke zeigte mit der Kante zum Auge und beim Ausholen kreuzte der Arm das Gesicht.
* Einstellungen: `settings.json` → `player.rightHand` (id, leer = nichts), `player.leftHandBlock`; live als cvars.
* Offen: Werkzeug wählen bzw. wechseln über das Inventar, Abbautempo nach Werkzeug und Material, Klänge je Werkzeug
  (Sound), Gegenstände ablegen.

## D-P3 – Benutzbare Objekte und Tastenbelegung nach Aktionen
Die Portalschreine (`docs/ideas/portalschreine.md`) brauchen eine Interaktionstaste. Die Spezifikation verlangt dafür
eine allgemeine Schnittstelle, die später auch für Türen, Truhen und NPCs gilt.
* **Zwei Quellen, ein System** (`game/player/Interaction.*`): ECS-Entitäten mit der Komponente `Usable` (Name, Verb,
  Reichweite, Kasten um die Position, `onUse`) – für Tiere, NPCs, Requisiten – und **Anbieter** (`addProvider(name, fn)`)
  für Dinge ohne Entität, z. B. Schreine aus dem Generator oder Türen aus Voxeln: eine Funktion, die je Bild die
  Kandidaten um das Auge liefert (`InteractTarget` mit Kasten, Reichweite, stabilem Schlüssel und Aktion).
* **Auswahl je Bild**: nur Kandidaten in Reichweite (Abstand Auge–Kasten, Standard 3 m) mit Sichtlinie (Weltstrahl
  zum angepeilten Punkt endet nicht vor dem Kasten); gewählt wird der nächste Kasten, den der Blickstrahl trifft, sonst
  der nächste in einem Kegel von 9°. Gemessen wird vom Kopf aus (`CameraView::head`), auch in der dritten Person.
* **Anzeige**: Eckklammern um den Kasten und der Hinweis „[E] Truhe öffnen“ (Name + Verb, die Taste aus der Belegung),
  kurze Meldungen der Aktionen (`UseContext::notify`) unten in der Mitte. ImGui über dem Bild, kein Eingriff in den
  Renderer; ein Leuchten am Objekt selbst bräuchte Rendering.
* **Tastenbelegung** (`game/player/InputMap.*`, `assets/input.json`): Aktionen → SDL-Tastennamen, mehrere Tasten je
  Aktion; zuerst `interact` (E) und `toggleView` (V), die übrigen Tasten ziehen nach und nach um. Konsole: `bind`.
* **Testen**: `usable test [abstand]` stellt eine Testtruhe (Modelle `chest`/`chest_open` in `items.json`, Formen mit
  `"color": "none"` höhlen aus) in den Blick, `interact` benutzt das Ziel wie die Taste, `interact list` zeigt alle
  Kandidaten. In Skripten zwischen Aufstellen und Benutzen `waitframes` (die Auswahl läuft einmal je Bild).
* Offen: Schreine als Anbieter (worldgen platziert sie), Auswahlmenü und Inventar für die Steine, Teleport.

## D-P4 – Inventar und Auswahlmenü
Für die Portalschreine braucht der Spieler ein Inventar (Steine einsetzen/entnehmen) und ein Auswahlmenü (Ziele mit
Zustand). Beides ist allgemein gehalten.
* **Inventar** (`game/player/Inventory.*`): ECS-Komponente mit 24 Plätzen; ein Stapel = Gegenstand (`items.json`) +
  Anzahl + Zusatz (`tag`, z. B. das Ziel eines Portalsteins). Nur gleiche Gegenstände mit gleichem Zusatz stapeln;
  Stapelgröße `"stack"` je Gegenstand (Standard 1 für Werkzeuge/Requisiten, sonst 64). Der Spieler startet mit
  Spitzhacke, Axt und Schaufel. Dieselbe Komponente dient als Inhalt von Behältern (Testtruhe), später NPCs/Händler.
* **Inventarfenster** (Taste Tab, Aktion `inventory` in `input.json`): Raster der Plätze; ein Klick auf ein Werkzeug
  nimmt es in die rechte Hand (D-P2), noch einmal legt es weg. Noch ohne Ziehen/Ablegen und ohne Schnellleiste.
* **Auswahlmenü** (`game/player/ChoiceMenu.*`): Fenster mit Titel und Einträgen (Text, Zustand grau, Aktion); die
  Einträge kommen je Bild aus einer Funktion und zeigen so immer den aktuellen Stand; ein Menü ohne Einträge schließt
  sich. Für den Schrein: Ziele mit „offen / Stein fehlt / nicht besucht“, Steine einsetzen/entnehmen.
* Solange Menü oder Inventar offen sind, ist die Maus frei; Esc schließt (`Game::playerUiOpen`, `closePlayerUi`).
* **Testen**: Die Testtruhe enthält zwei Portalsteine (`portal_stone` mit Zusatz „Norden“/„Küste“); Öffnen zeigt den
  Inhalt im Menü. Konsole: `give <id> [n] [zusatz]`, `inventory [open|close]`, `menu [n|close]`.
* Offen: Persistenz (Speicherstände fehlen noch), Schnellleiste, Abbauen gibt Material, Gegenstände ablegen.

## D-P5 – Portalschreine: Netz, Menü, Reise (Teil player)
Spezifikation `docs/ideas/portalschreine.md`. player hält den Zustand des Netzes und die Reise; wo Schreine und Steine
liegen, bestimmen worldgen/caves/underwater, das Bild beim Reisen rendering.
* **Netz** (`game/player/Shrines.*`, rein logisch): bekannte Schreine (`ShrineSite`: id, eindeutiger Name, Position,
  Ausrichtung, Austrittspunkt, 1–3 Sockel, feste Verbindung `link`, `primal` fürs Urpaar, `reachable`) mit Zustand
  „erweckt“ und den Steinen in den Sockeln (`Inventory`). Ein Portalstein ist `portal_stone` mit dem **Namen des
  Zielschreins als Zusatz** – Namen müssen deshalb weltweit eindeutig sein.
* **Regeln**: Erweckt wird ein Schrein, wenn der Spieler ihm zu Fuß (nicht im Flugmodus) auf `awakenRadius` (6 m) nahe
  kommt; `reachable = false` (Unterwasser bis zur Tauchfähigkeit) wird nie erweckt. Eine Verbindung ist offen, wenn das
  Ziel erweckt ist (Urpaar: sofort); feste Verbindungen und Steine wirken in beide Richtungen (Stein für B in A öffnet
  A ↔ B). Erweckte Schreine ohne Verbindung erscheinen als „Stein fehlt“. Keine Kosten, keine Abklingzeit.
* **Quellen** (`ShrineSource`, `addSource`): `near(center, radius)` liefert Schreine um den Spieler (alle 2 s bzw. nach
  75 m Weg, Radius 300 m), `byName(name)` ferne Schreine für Reise und Kompass, `stones(center, radius)` lose Steine
  (`StoneSite`: id, Ort, Ziel). Aufgehobene Steine merkt sich das Netz nach id. Schreine werden über den Anbieter
  „shrines“ der Interaktion benutzbar (Portal als Kasten, 4,5 m Reichweite), lose Steine „aufheben“.
* **Menü**: Reisen nach … mit Zustand (offen zuerst), Steine entnehmen (je Sockel), Steine aus dem Inventar einsetzen.
  Kompass: Der Hinweis eines Portalsteins im Inventar nennt Himmelsrichtung und Entfernung seines Schreins.
* **Reise** (`Game::travelTo`, `ShrineGame.cpp`): Blende 0,45 s → Spieler an den Austritt des Ziels (Blick vom Schrein
  weg, Flugmodus aus; die Physik wartet, bis der Boden geladen ist) → Ereignis `ShrineNetwork::onTravel` (`PortalTravel`:
  von, nach, Orte) → warten, bis die Welt um den Spieler geladen ist (höchstens 30 s) → Blende auf (0,7 s). Die Blende
  (heller blauer Schleier, ImGui) ist ein Platzhalter für den Warp von rendering; `transitVeil()` gibt ihren Stand.
  Andocken: rendering (Warp, Verlauf zurücksetzen), sound (Übergang), creatures (Mitreisende in Reichweite),
  weather (Wetter am Ziel folgt schon dem Ort).
* **Platzhalter** bis zur Platzierung: `shrine test` stellt „Start“ 4,5 m vor den Spieler (Urpaar mit „Norden“, an
  Land mit Jahresmittel unter −4 °C, gesucht auf der Planetenkarte nahe 400 km nach −z) und „Küste“ (flaches Land
  3–30 km entfernt, 1 Sockel). Beim Nordschrein liegt der Stein zur Küste. Modell `shrine` in `items.json`
  (Voxel-Instanz, ohne Kollision). Konsole: `shrine test|list|wake|go|goto|stone|clear`, `player.shrine.awakenRadius`.
* Offen: echte Schreine (Modelle, Schutzzone am Austritt) und Steinfundorte durch worldgen/caves/underwater;
  Speichern des Netzes (Persistenz fehlt); Leuchten/Summen der Steine (rendering/sound).

## D-P6 – Spielmodi, Schnellleiste, Abbauen gibt Material, Bauen verbraucht es
Mit dem Nutzer abgestimmt (2026-12-22): zwei Modi, Materialgruppen, Tempo nach Werkzeug und Härte.
* **Modi** (`player.mode`): `auto` (Standard) = **Überleben** zu Fuß im interaktiven Spiel, **Kreativ** im Flugmodus, in
  Skripten, Szenen und `--screenshot`; `survival`/`creative` erzwingen. Kreativ ist der bisherige freie Pinsel
  (Radius 1–40 Voxel, Mausrad, Tasten 1–9 für `buildMaterials`, kein Verbrauch) – Tests und Werkzeuge der anderen
  Bereiche bleiben unverändert.
* **Materialgruppen** (`assets/mining.json`, `game/player/Mining.*`): Materialien fallen nach ihrer Klangkategorie
  (`acoustic` in `materials.json`) in 11 Gruppen (Erde, Sand, Kies, Schnee, Stein, Eis, Kristall, Metall, Holz, Stroh,
  Pflanzen); Pflanzen immer → Pflanzen, feste ohne Kategorie → Stein; Flüssigkeiten gar nicht. Je Gruppe ein Gegenstand
  `block_<id>` (Art `block`, Stapel 999), **1 Einheit = 1 Voxel**. Gebaut wird mit dem Grundmaterial der Gruppe
  (`material`, Pflanzen nicht baubar). Keine Änderung an `materials.json`.
* **Abbauen**: fester Pinsel (`digRadius` 0,16 m), Taste gedrückt halten füllt einen Fortschritt (Balken unter dem
  Fadenkreuz); ein Biss dauert `hardness` Sekunden mit dem passenden Werkzeug (`tool`) bei `digSpeed` 1, mit einem
  anderen Werkzeug × 1/`wrongTool`, mit der Hand × 1/`hand`. Ein neues Ziel-Voxel beginnt von vorn. Der Biss zählt die
  Voxel der Kugel genau wie `World::editSphere` (Voxelmitte im Radius, nur geladene Chunks) und legt sie ins Inventar –
  ganz oder gar nicht („Das Inventar ist voll“).
* **Bauen**: rechte Maustaste setzt eine Kugel des Materials der linken Hand; Kosten = Voxel, die dabei Luft, Pflanze
  oder Flüssigkeit waren; zu wenig → Hinweis „Zu wenig Stein (n von m)“.
* **Schnellleiste**: die ersten 9 Inventarplätze, Tasten 1–9 und Mausrad. Ein Werkzeug geht in die rechte Hand, ein
  Material in die linke (D-P2 bleibt: Werkzeug baut ab, Block baut). Anzeige unten (Rahmen gold = rechte Hand,
  blau = linke Hand); Klick im Inventar wählt ebenso. Das erste gesammelte Material landet von selbst in der linken Hand.
* **Testen**: `set player.mode survival`, `look 0 -70`, `mine <sekunden>` (hält die Abbautaste), `place [n]`,
  `hotbar [n]`, `inventory`.
* Offen: Speichern; Härte je einzelnem Material statt je Gruppe, falls nötig; Fähigkeiten (Tempo durch Übung).

## D-P7 – Alle Spielertasten als Aktionen, Gamepad (D28 Punkt 2)
* **Aktionen je Spieler** (`game/player/Actions.hpp`): `PlayerActions` ist eine ECS-Komponente an der Spielerentität mit
  Bewegung (analog, |move| ≤ 1), Blick (Radiant je Bild), Mausrad und je Aktion gehalten/gedrückt (`moveForward` …
  `hotbar9`, 27 Aktionen). Spielerlogik (`PlayerSystem::control`, Interaktion, Inventar, Karte, Schnellleiste, Abbauen und
  Bauen in beiden Modi, Ansicht V) liest nur noch Aktionen, keine SDL-Tasten. Ein zweiter Spieler bekommt später seine
  eigene Komponente aus seinem eigenen Gerät (D28).
* **Belegung** (`assets/input.json`, `InputMap`): alle Aktionen mit Standardtasten im Code (fehlende Einträge behalten
  sie), Maustasten als `"Mouse Left"`/`"Mouse Right"`/`"Mouse Middle"` (wirken nur bei gefangener Maus), Abschnitt
  `gamepad` mit SDL-Knopfnamen, Triggern als Knöpfe, `lookSpeed`, `deadzone`, `invertY`. `bind` listet alle Aktionen.
  Fest bleiben die Entwicklertasten (F1–F6, Konsole, Esc).
* **Gamepad** (`game/player/Gamepad.*`): erstes angeschlossenes Gerät über SDL3 (Abfrage je Bild, An- und Abstecken
  im Sekundentakt), linker Stick bewegt (stufenlos: halber Ausschlag = halbes Tempo), rechter Stick schaut (quadratische
  Kennlinie), Standard: A springen, B ducken/im Flug sinken, X benutzen, Y Inventar, RT abbauen, LT bauen, LB/RB
  Schnellleiste, linker Stick drücken rennen, rechter Stick drücken Ansicht, Back Karte, Steuerkreuz hoch Fliegen.
  Menüs und Inventar per ImGui-Gamepad-Navigation. Hinweise („[X] Truhe öffnen“) zeigen den Knopf des zuletzt
  benutzten Geräts.
* Bei offenem Menü, Inventar, Karte oder Konsole bleiben nur die Aktionen, die sie schließen (Inventar, Karte).
* Kopflose Tests (`--audio-test`, `--creature-test`) gehen über `PlayerSystem::update(Input)` mit der Standardbelegung.
* Offen: im Container ohne Gerät nicht getestet (nur gebaut); Rumpeln, Zielhilfe; Belegung im Spiel ändern.

## D-P8 – Fähigkeiten durch Tun
* **Daten** (`assets/skills.json`, `game/player/Skills.*`): 7 Fähigkeiten (Bergbau, Holzfällen, Graben, Sammeln, Bauen,
  Laufen, Schwimmen). Erfahrung (EP) je abgebautem Voxel einer Materialgruppe (`mine`, Gruppen aus `mining.json`), je
  gesetztem Voxel (`build`), je Meter zu Fuß am Boden (`walk`) und im Wasser (`swim`). Ränge 0–10, Rang r braucht
  insgesamt `base · (growthʳ − 1)/(growth − 1)` EP (150, × 1,55 je Rang); Rangnamen Anfänger … Legende.
* **Boni je Rang**: `digSpeed` (Abbautempo der Gruppen, aus denen die Fähigkeit EP bekommt, +8 % je Rang),
  `buildSaving` (Bauen spart Material, 3 % je Rang, höchstens 90 %), `walkSpeed` (+1,5 %), `swimSpeed` (+4 %).
* **Nur im Überleben** gibt es EP und Boni (Skripte und Flugmodus bleiben unverändert). Die EP sind die ECS-Komponente
  `Skills` an der Spielerentität (D28); Boni wirken nach `PlayerSystem::control` auf `Locomotion` (Wunschgeschwindigkeit,
  `liquidSpeed`), Strecke nach dem Physikschritt (Sprünge über 5 m je Bild = Teleport, zählen nicht).
* **Anzeige**: Abschnitt „Fähigkeiten“ im Inventarfenster (Rang, Name, Balken mit EP), Meldung beim Aufstieg
  („Bergbau steigt auf Rang 2 (Geübt).“). Die Schnellleiste verschwindet, solange das Inventar offen ist.
* **Testen**: `skills`, `skills give <id> <ep>`, `skills reset`; mit `set player.mode survival` und `mine`/`place`.
  Gemessen: Höchstrang Laufen → 18,8 m statt 16,4 m im selben Gehtest (+15 %); Bauen Rang 4 → 16 statt 18 Erde.
* Offen: Speichern; weitere Fähigkeiten (Klettern, Jagen …), Boni über Tempo hinaus (Ertrag, Reichweite).

## D-P9 – Klettern an Wänden und Leitern
* **Ablauf** (`game/player/Climbing.*`, `assets/climbing.json`): Steht vor dem Körper eine Wand (Fühler knapp vor der
  Brust in Knie-, Brust- und Kopfhöhe), startet Sprung + vorwärts das Klettern; vorwärts oder Sprung steigt, zurück/Ducken
  steigt ab, seitlich mit dem Stick/A–D. Endet die Wand auf Kniehöhe, zieht sich der Körper über die Kante (bis er oben steht, höchstens 2 s).
  Ohne Wand, unten am Boden beim Absteigen oder ohne Ausdauer lässt er los.
* **Ausdauer**: an Wänden 7 s, wächst am Boden nach (`regen`), Start ab `minStart`; Balken unter dem Fadenkreuz.
  **Leitern** (Material `ladder`, neu am Ende von `materials.json`, Klang Holz) kosten keine Ausdauer, steigen schneller
  (2,2 statt 1,1 m/s) und starten schon mit vorwärts allein.
* **Physik unverändert**: Klettern nutzt den Flugschritt von `Locomotion` (Kollision, keine Schwerkraft); die Wunsch-
  geschwindigkeit drückt leicht in die Wand, unter Überhängen lehnt sich der Körper zurück. Läuft nach `PlayerSystem::control`
  (`Game::updateClimbing`), Zustand `ClimbState` an der Spielerentität (D28).
* **Fähigkeit** `klettern` (skills.json): EP je Meter nach oben, je Rang +5 % Tempo und +12 % Ausdauer.
* **Testen**: Skriptbefehl `hold <aktion> <s>` hält beliebige Aktionen (z. B. `hold jump 5`, `hold moveForward 5`);
  `climb` zeigt Zustand, Fühler, Wunsch- und Ist-Geschwindigkeit. Achtung: `look`/`tp` schalten das Fliegen ein → danach
  `set player.flying 0`. Unter lavapipe (≈ 3 Bilder/s, Physikschritt höchstens 0,05 s) steigt man scheinbar langsam.
* Offen: Leitern bauen (Gegenstand im Inventar), Kletteranimation der Figur, Klang; worldgen kann `ladder` für Leitern an
  Hochsitz und Köhlerplatz nehmen.

## D-P10 – Echtes Überleben: Leben, Tod, Kleidung, Lagerfeuer
Stufe 1 und 2 aus `docs/ideas/ueberleben.md` (Plan und Entscheidungen des Nutzers vom 2026-12-26, Wetter am Körper D-W44).
* **Leben** (`game/player/Survival.*`, `assets/survival.json`): Komponente `Vitals` an der Spielerentität (D28). 100 LP; Kälte
  und Hitze (`BodyClimate::cold()/hot()`) schaden ab 0,5, bei 1 mit 1,7 LP/s (≈ 1 min); 40 s Atem unter Wasser, dann 10 LP/s;
  Sturz ab 9 m/s Aufprall (≈ 4 m), tödlich ab ≈ 18 m; Lava 50 LP/s. Erholung 0,3 LP/s, solange Kälte und Hitze unter 0,25 bleiben.
  Warnungen vorher („Dir wird kalt.“, „Du frierst …“, „Dir geht die Luft aus!“), roter Bildrand bei Schaden.
* **Folgen**: Gehtempo × (1 − 0,45 · max(kalt, heiß)), Kletterausdauer × (1 − 0,6 · …), ab 30 % Zittern zittern die Hände
  (Abbauen bis 50 % langsamer). Nach `applySkillBonuses` (`applySurvivalEffects`), Schaden nach dem Physikschritt (`updateSurvival`).
* **Tod und Aufwachen** (Entscheidung 1): Blende mit Ursache („Du bist erfroren.“), Aufwachen mit 60 LP am letzten Feuer (gebaut
  oder Holz nachgelegt), sonst am Startpunkt; Körperwärme und Nässe zurückgesetzt. Das ganze Inventar bleibt als `Container`
  „Deine Sachen“ (Modell `bundle`) am Unglücksort liegen, im Wasser am Grund; [E] hebt alles auf, jedes Stück zurück in seinen
  Platz. Getragene Kleidung bleibt am Körper (sonst erfriert man am Feuer gleich wieder). Richtung und Abstand im Inventarfenster.
* **Kleidung** (`Clothing`, Plätze Kopf, Körper, Hände, Füße): Gegenstände mit `"wear"` in `items.json` (`slot`, `clo`,
  `waterproof`, `look` = Körperfarben aus `player.json`, die das Stück ersetzt). Grundkleidung 1 clo zählt immer (BodyClimate);
  Summe der clo und Regenschutz (1 − Π(1 − w)) gehen über `addSurvivalSurroundings` in `BodyClimate::Surroundings`.
  Anziehen per Klick im Inventar oder `wear`, Ausziehen in der Zeile „Kleidung“. Sichtbar an der Figur: `PlayerAvatar::setOutfit`
  färbt die Teile um (je Kombination einmal registriert, höchstens 24); die Hände haben dafür eine eigene Palettenfarbe.
  Startausstattung Wollmütze und Regenumhang; Wintermantel, Fellmütze, Fäustlinge, Fellstiefel (zusammen +3,55 clo) liegen in
  der „Kleiderkiste“ 2 m neben dem Startpunkt (bis worldgen den echten Startschrein setzt, dann dorthin).
* **Lagerfeuer** (`Campfire` an eigener Entität): „Herstellen“ im Inventarfenster oder `campfire build`, 40 Holz (`block_holz`),
  1,6 m vor dem Spieler auf festem Boden, nicht im Wasser. Glut sind Weltvoxel (`magma_rock`, leuchtet über die Emissionskästen
  D-R2), erloschen `charcoal`; Steinring und Scheite als Voxelinstanz `campfire`, Flammen als drei wechselnde Modelle mit
  leuchtender Palette (`"glow"` in `items.json`). 15 s Brenndauer je Holz (40 Holz = 10 min), [E] legt 10 Holz nach (bis 30 min)
  und macht das Feuer zum Aufwachpunkt. Wärme über `radiant`: 25 °C in 1,5 m, 5 °C in 4 m, aus ab 6 m. Regen löscht es unter
  freiem Himmel in 40 s (Schnee 30 %), unter Dach nie; nasse Feuerstellen brennen erst nach dem Trocknen wieder.
* **Nur im Überleben** (`player.mode`, auto = zu Fuß im interaktiven Spiel), abschaltbar mit `survival.harm 0`; Fliegen, Skripte
  und Kreativ bleiben unverändert. Weltänderung der Glut noch direkt über `World::editSphere` (Weltbefehle D28 Punkt 3 offen).
* **Testen**: `health [lp|hurt n|kill|full]`, `wear [id|off slot]`, `campfire [build|list|out|wood s]`, `body`; Skripte brauchen
  `set player.mode survival` und am Ende `quit`.
* Offen: Hunger und Durst (Stufe 3, `fed`/`watered`), Speichern, Bett als Aufwachpunkt, Kleidung herstellen; rendering: Licht und
  Rauch des Feuers, Atem, Reif am Bildrand; sound: Knistern, Schmerz, Zähneklappern, Herzschlag (Zustand in `Vitals`, Feuer in `Campfire`).
