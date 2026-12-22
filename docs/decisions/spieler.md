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
