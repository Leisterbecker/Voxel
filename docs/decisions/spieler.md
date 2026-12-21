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
