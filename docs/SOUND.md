# Sound

## Grundprinzip

**Ein Geräusch erklingt nur, wenn sein Verursacher in der Simulation existiert.** Es gibt keine Ambient-Schleifen
je Biom. Wind rauscht erst, wenn ein Wettersystem Wind erzeugt. Eine Eule ist zu hören, wenn eine Eulen-Entität in
der Nähe ruft. Ein Fluss rauscht, weil dort fließendes Wasser ist.

Daraus folgt: Wo ein Verursacher fehlt, gibt es nur eine **Schnittstelle** und einen Eintrag in der Liste
[Nachzuziehen](#nachzuziehen-verursacher-die-es-noch-nicht-gibt) unten.

## Aufbau

```
Simulation (Hauptthread)                         Audio (miniaudio)
────────────────────────                         ─────────────────
PlayerAudio (Schritte, Sprung, Landung, Wasser) ─┐
SoundEmitter-Komponenten (EnTT)                 ─┼─► AudioSystem ─► Stimmen ─► VoiceNode ─► Bus ─► Master
SoundCauseProvider (Wasser, Tropfen, später …)  ─┘   │  Quellen, Virtualisierung, Verdeckung     └► Hall (FDN) ─┘
EnvironmentProvider (Wetter, noch neutral)      ───► │  Akustik-Sonde (Strahlen) ─► Hallparameter
```

| Datei | Aufgabe |
|---|---|
| `engine/audio/AudioEngine.*` | miniaudio: Gerät oder Offline-Mix, Busse, Stimmenpool, `VoiceNode` (Verdeckung: Pegel + Tiefpass, Hall-Send, HRTF), `ReverbNode` (8-Linien-FDN) |
| `engine/audio/Hrtf.*` | Kopfhörer-Raumklang (D-S7): HRTF-Satz (SADIE II KU100 oder Kugelkopf-Modell), Faltung je Stimme |
| `engine/audio/SoundBank.*` | `assets/sounds.json`: Ereignisse mit Varianten, Akustik-Kategorien, Zuordnung Material → Kategorie |
| `engine/audio/Acoustics.*` | Voxel-Strahlen (überspringen leere Chunks und Bricks), Raumsonde, Verdeckung, Unterwasser |
| `engine/audio/AudioSystem.*` | Quellen (One-Shots, Loops), Hörbarkeit, Stimmenvergabe, ECS-Emitter, Provider, Log/WAV |
| `engine/audio/SoundCauses.hpp` | Schnittstellen für Verursacher: `SoundEmitter`, `SoundCauseProvider`, `CauseContext` |
| `engine/audio/AudioTypes.hpp` | Busse, `EnvironmentState` + `EnvironmentProvider` (Wetter), `AcousticState` |
| `engine/audio/WorldSounds.*` | Verursacher der unbelebten Welt: fließendes Wasser, Höhlentropfen |
| `engine/audio/ChamberSounds.*` | Verursacher in den Höhlenkammern: Ofen, Kristalle, Steinstämme, Fälle, Eis (D-H36) |
| `engine/audio/Synth.*` | prozedurale Platzhalter-Klänge (`--synth-sounds`) |
| `game/PlayerAudio.*` | Geräusche des Spielerkörpers |
| `game/AudioTest.*` | Test ohne GPU und Audiogerät (`--audio-test`) |

### Datenfluss pro Frame

1. `PlayerAudio::update` leitet aus `CharacterBody`/`PlayerControl` und den Voxeln unter den Füßen Ereignisse ab.
2. `AudioSystem::update`:
   1. Umweltzustand vom `EnvironmentProvider` holen (ohne Wettersystem: neutral, also kein Wind und kein Regen);
   2. Raumsonde: 8 von 48 Strahlen je Frame, Ergebnis geglättet, Hallparameter an den FDN-Hall;
   3. Provider aktualisieren ihre Quellen, ECS-Emitter werden abgeglichen;
   4. Verdeckung: 6 Strahlen je Frame reihum für die Quellen;
   5. Hörbarkeit = Ereignispegel × Abstand × Verdeckung; die hörbarsten Loops bekommen Stimmen, der Rest bleibt
      virtuell (Phase läuft weiter) und kommt zurück, wenn er hörbar wird;
   6. Stimmenparameter setzen; offline den Mix für `dt` rendern.

Alle miniaudio-Aufrufe laufen im Hauptthread (der Knotengraph ist gegen den Audio-Thread abgesichert). Der Mix
selbst läuft im Audio-Thread von miniaudio, das Streamen langer Dateien in dessen Ressourcen-Thread. Analysen,
die nur den (reinen, threadsicheren) Generator brauchen, laufen im `JobSystem` (Wasser-Scan). Strahlen in die
Voxelwelt laufen im Hauptthread, weil die Chunk-Tabelle von `World` nicht threadsicher ist; sie überspringen leere
Chunks und Bricks und sind über Frames verteilt.

Kosten (Messung `--audio-test`, Hauptthread): im Mittel 0,05–0,1 ms je Frame, Spitzen unter 2 ms (Sonde im
dichten Wald). Mix im Audio-Thread: ~0,3 ms je 1/60 s bei 8–10 Stimmen plus Hall.

### Geometrie und Akustik

* **Akustik-Kategorie je Material**: `materials.json` → `"acoustic": "gravel"`. Die Kategorie in `sounds.json`
  hat `absorption` (0 = reflektiert, 1 = schluckt), `transmission` (dB Verlust je Meter Material) und Ereignisse
  für `step`, `land`, `dig`, `place`, `rustle`. Pflanzen-Voxel (Grashalme usw.) dämpfen mit `plantTransmission`.
* **Raumsonde**: 48 Richtungen (Fibonacci-Kugel, je Zyklus leicht gedreht), Reichweite 60 m. Daraus folgen:
  Einschluss (Treffer der horizontalen und aufwärts gerichteten Strahlen), Himmelsöffnung, mittlerer Abstand und
  mittlere Absorption. Nachhallzeit nach Sabine für eine Kugel mit dem mittleren Abstand, offene Richtungen
  schlucken alles, begrenzt nach Raumgröße (~1 s für einen 3-m-Gang). Hallanteil wächst mit dem Einschluss.
  Bezeichnung für Debug und Log: offen, Wald, dichter Wald, Schlucht, überdacht, Innenraum/Gang, Höhle/Halle,
  unter Wasser.
* **Verdeckung**: Strahl Hörer → Quelle, Summe aus Materialdicke × Transmission. Begrenzung auf `maxOcclusionDb`
  (30 dB) als grobe Beugung (Schall läuft um Kanten). Daraus folgen Pegel (−0,7 dB je dB) und Tiefpass. Verdeckte
  Quellen bekommen relativ mehr Hall.
* **Luftdämpfung**: Tiefpass über den Abstand; Nebel und Niederschlag aus `EnvironmentState` verstärken ihn
  (Wetterdämpfung, derzeit neutral).
* **Unter Wasser**: Steckt der Kopf in Flüssigkeit, wird alles stark tiefpassgefiltert und leiser, der Hall kurz
  und dunkel.

### Spielergeräusche

* **Schritte**: Kadenz je Gangart (Schleichen 1,5 / Gehen 2,1 / Rennen 2,9 Schritte/s bei der Referenzgeschwindigkeit
  in `sounds.json` → `player.gaits`). Die Schrittlänge ergibt sich daraus, langsameres Gehen heißt weniger Schritte.
  Pegel und Tonhöhe hängen von der Gangart ab, der Pegel zusätzlich vom Tempo.
* **Untergrund**: häufigstes festes Material unter 5 Punkten der Fußfläche. Laub am Boden ersetzt es,
  Wasser an den Füßen ergibt Waten. Pflanzen im Beinbereich (0–0,6 m) erzeugen ein zusätzliches Rascheln
  (Gras oder Laub).
* **Sprung**: Abdruck auf dem Untergrund plus Kleidungsrascheln. **Landung**: Fallgeschwindigkeit des letzten
  Frames; ab 3 m/s ein Landegeräusch des Untergrunds, ab ≈ 5 m/s zusätzlich ein Körper-Aufprall.
* **Wasser**: Eintauchen mit Tempo spritzt, Bewegung im Wasser erzeugt Schwimmzüge (Takt nach Tempo).
* **Nasser und verschneiter Boden** (D-W5): Liegt der Boden frei unter dem Himmel (Strahl nach oben findet weder
  Dach noch Krone – dieselbe Regel wie die Niederschlagskarte des Bildes), kommt bei `wetness` ≥ 0,15 eine nasse
  Schicht (`step.wet`, Pegel nach Nässe) dazu, bei `snowCover` ≥ 0,35 knirscht der Schritt im Schnee: hell bei dünner
  Schicht, in tiefem Pulver leiser und tiefer, bei strengem Frost (unter −4 °C) höher (D-S8). Unter Bäumen
  und Dächern bleibt es trocken. F1 zeigt den Untergrund mit „(nass)“.
* **Abbauen und Bauen**: `dig`/`place` der Kategorie des abgebauten bzw. gesetzten Materials, am Pinsel.

### Unbelebte Umwelt (Verursacher existieren)

* **Fließendes Wasser** (`WaterFlowSounds`): Ein Job tastet im 3-m-Raster bis 50 m um den Hörer den Generator ab
  (`climateAt`: Wasserspiegel und Art aus der Hydrologie, D27). Nur Flüsse fließen; Seen, Teiche und das Meer
  bleiben still, denn Wellen brauchen Wind. Die Fließstärke ergibt sich aus der Lage im Flussbett und dem
  **Gefälle des Wasserspiegels** zwischen Nachbarzellen; steile Stufen (Kaskaden, > 0,15 m/m) zählen extra.
  Zellen werden in 9-m-Feldern gebündelt, die stärksten 6 werden Loop-Quellen auf der Wasseroberfläche: tief und
  ruhig als Fluss (rauschen), flach oder steil als Bach (plätschern). Der Bach-Platzhalter ist bewusst rauschbasiert
  (Gluckern über wandernde, breite Bandpässe); lange, aufwärts gleitende Blasentöne klangen wie Vogelzwitschern. Fehlt das Wasser-Voxel (abgegraben),
  verstummt die Quelle. In Höhlen (D-H40) liefert `WorldGenerator::caveBrooksNear` die Bäche und Flüsse bis `water.caveReach` m über und unter dem
  Hörer; laut sind sie nach Tempo und Steinen im Bett, `water.caveGain` stellt sie lauter oder leiser. Fels dämpft sie wie alles andere.
* **Höhlentropfen** (`CaveDripSounds`): nur unter Tage (≥ 4 m unter der Oberfläche, kaum Himmel). Die Nässe kommt
  aus `seepage` des Untergrundbioms (`biomes.json`) × Feuchte der Oberfläche und sinkt bei Frost. Strahlen suchen
  Deckenvoxel über Luft; ob eine Stelle tropft, hängt von ihrem Hash ab, also tropfen bei jedem Besuch dieselben
  Stellen. Jede Stelle tropft fast periodisch, unten in eine Pfütze (Plätschern) oder auf Stein (Tick).

* **Kammern in den Höhlen** (`ChamberSounds`, D-H36): Ofenfeuer und Kessel der bewohnten Einsiedelei, Kristallbalken, die unter
  Tropfen klingen, knarrende Stämme und rieselnde Asche im begrabenen Wald, kleine Fälle im Pilzgarten, arbeitendes Eis im
  Eisgrab. Ein Job fragt `WorldGenerator::chamberVoicesNear` (45 m, alle 8 m Weg); jede Quelle nennt den Voxel, der sie
  verursacht, und verstummt, wenn er fehlt. Ereignisse, Abstände und Tonhöhen: `sounds.json` → `chambers`.

### Wetter (Verursacher: Wetterzustand, D-W1)

Der Wetterzustand (`AtmosphereState`) kommt über `game/WeatherEnvironment` (D-W4) als
`EnvironmentState` ins Audiosystem: Wind (Stärke, Richtung, Böigkeit), Regen/Schnee, Gewitter, Nebel, Nässe,
Schneedecke. Jeder neue Blitz des Himmels (`Sky::lightning()`, steigende Flanke) zählt `lightningCount` hoch.

* **Wind** (`WindSounds`): Wind am Ort aus dem **Windfeld** der Wetter-Sitzung (D-W7, `EnvironmentState::localWind`):
  dieselben wandernden Böen wie bei Gras, Laub und Partikeln im Bild. Das Rauschen folgt der Bö am Hörer, jede
  Laubquelle der Bö an ihrem Ort, eine Bö läuft also hörbar durch den Wald. Ohne Windfeld: eigene Böen als glattes
  Rauschen × `gustiness`.
  * *Rauschen* (nicht positioniert) nach **Ausgesetztheit** des Hörers: Himmelsöffnung und Einschluss aus der
    Raumsonde, auf Höhen etwas mehr. In Höhlen und unter Wasser verschwindet es, im Wald wird es leiser.
  * Ab 9 m/s kommt *Heulen* dazu.
  * *Laub- und Nadelrauschen*: Strahlen um den Hörer finden echte Blatt- und Nadel-Voxel (Kategorie `foliage`,
    Nadeln am Materialnamen erkannt). Je Art und Sektor entsteht eine Quelle am Schwerpunkt der Treffer. Laub
    rauscht schon bei leichtem Wind; die Quellen sind positioniert und werden verdeckt.
  * *Gras*: Grasmenge aus den Pflanzenmetern der abwärts gerichteten Strahlen.
* **Regen** (`RainSounds`): Strahlen fallen von oberhalb des Geländes (bzw. des Hörers) auf zufällige Punkte im
  Umkreis von 18 m. Getroffen wird, was der Regen wirklich trifft: Blätter, Wasser, Stein/Dach (`hard`), Holz,
  sonst Boden. Je Oberflächenart läuft ein Loop am Treffer nächst dem Schwerpunkt (0,5 m darüber, der Schwerpunkt selbst
  läge auf Graten im Boden), Pegel nach Anteil × Regenstärke. Ein
  Dach über dem Hörer ist eine nahe, unverdeckte Quelle (Trommeln), Regen über einer Höhle liegt hinter Fels
  (verdeckt, außer Reichweite). Dazu fernes Rauschen nach Himmelsöffnung. Schnee fällt lautlos.
* **Donner** (`ThunderSounds`): je Blitz um Entfernung / 343 m/s verzögert, aus der **Richtung** des Einschlags
  (D-W6: Blitze haben einen Ort). Die Quelle liegt 80 m in dieser Richtung; Gelände dazwischen dämpft und filtert. Unter 1,5 km mit Krachen, sonst
  Grollen. Unter Dach gedämpft, tief in Höhlen fast weg.
* **Wellen** (Teil von `WaterFlowSounds`): Der Wasser-Scan findet auch stehendes Wasser (Seen, Teiche, Meer) und
  dessen **Uferzellen**. Für jede Uferzelle wird gegen den Wind über das Wasser gelaufen (**Anlauflänge**):
  Wellen kommen nur an Ufern an, über die der Wind vorher über offenes Wasser streicht. Energie aus
  (Wind − 1,5 m/s) und √Anlauflänge. Kleine Seen plätschern, bei großer Anlauflänge und ≥ 6 m/s gibt es Brandung.
  Ohne Wind bleibt stehendes Wasser still.
* **Eis** (D-W29): Unter einer Eisdecke verstummen Wellen, Fließgeräusche werden zu gedämpftem Gluckern. Bei Frost
  unter −4 °C laufen Risse durch die Decke (`ice.boom`, fallende Töne von der Eisfläche). Unter den Füßen knackt dünnes
  Eis (`ice.crack`); trägt es nicht, splittert es beim Einbrechen und Waten (`ice.break`).
* **Wetterdämpfung**: Nebel und Niederschlag verstärken die Luftdämpfung (Tiefpass über die Entfernung).
* **Gedämpfte Schneewelt** (D-S8): Mit Schneedecke schlucken Oberseiten unter freiem Himmel in der Raumsonde wie
  Schnee (Kategorie `snow`), der Hall wird kürzer und dumpfer (F1/Log: „Schnee in der Sonde“). Räumliche Quellen
  verlieren über Schnee Pegel und Höhen mit der Entfernung (`sounds.json` → `snow`: 8 dB je 100 m ab 5 m), fallender
  Schnee dämpft die Höhen stärker als Regen. Regen auf Schnee klingt leiser (`rain.onSnow`).
* **Schneetreiben** (`SnowDriftSounds`, D-S8, Verursacher D-W34): Lockerer, trockener Schnee (`snowLoose`: einige cm
  tief, unter 0 °C) zischt bei Wind ab der Schwelle des Bildes (`atmosphere.json` → `snowDrift.wind`, 8/15 m/s mit Böen)
  knapp über dem Boden: ein Rauschen am Hörer, zwei Streifen windaufwärts mit den Böen an ihrem Ort, bei starken Böen
  Körnchen auf der Kleidung. Fallender Schnee ab 6 m/s wird zum Schneesturm. Der Wind am Ort kommt aus dem Windfeld mit
  Geländefaktor: Am Grat treibt es, im Lee bleibt es still. Unter Bäumen und Dächern leiser, in Höhlen nichts.
* **Hagel** (D-S8): wie Regen, eigene Loops je Oberfläche (`rain.hail`): hart auf Stein/Blech/Eis, Klopfen auf Holz,
  Klatschen im Laub, Plopp im Wasser, dumpf auf Boden und gedämpft auf Schnee. Verursacher: Hagel im Wetter (D-W35,
  `AtmosphereState::hail`); liegen Körner (`hailCover`), knirschen Schritte unter freiem Himmel (Kategorie `gravel`).
  Test: `--audio-test … --weather hail`.

Die Wetterklänge (Wind, Regen je Oberfläche, Wellen, Donner) sind **prozedurale Platzhalter**, die beim Laden in
der Ausgaberate erzeugt werden (`"clips": "synth:wind_bed"`, parallel, ~0,3 s). Sie liegen nicht als Dateien vor;
echte Aufnahmen ersetzen sie über `sounds.json`.

### Tiere (Verursacher: Tier-Entitäten, `docs/CREATURES.md`)

Jedes Tier trägt einen `SoundEmitter`; sein Verhalten löst Rufe als One-Shots aus (`trigger`), die Position folgt dem
Tier. Ereignisse (Platzhalter per Laufzeit-Synthese, `synth:`): `creature.deer.bark` (heiseres Bellen, weit
hörbar), `creature.deer.step` (Huf), `creature.robin.song` (Folge hoher Pfeiftöne und Triller), `creature.robin.alarm`
(„tick“-Reihe), `creature.robin.flap` (Flügelschlag), `creature.frog.croak` (pulsierendes Quaken),
`creature.frog.splash`, `creature.squirrel.scold` (schnelles Schimpfen), `creature.squirrel.scratch` (Krallen an Rinde),
`creature.owl.hoot` (Waldkauz-Männchen „huu … hu-huhuhuu“, weit hörbar), `creature.owl.kewick` (Weibchen „kuwitt“),
`creature.cricket.chirp` (Feldgrille: 3–4 Pulse bei ~4,5 kHz), `creature.boar.grunt`/`squeal` (Wildschwein),
`creature.fox.bark`/`scream` (Fuchs: Bellreihe, Schrei der Füchsin). Tierschritte nutzen die Akustik-Kategorien (`step`/`rustle`).
Rufe laufen über den Bus `ambience`, Körpergeräusche über `sfx`; Verdeckung, Hall und Entfernung wirken wie bei
allen Quellen. Wann und wie oft ein Tier ruft, entscheidet allein sein Verhalten (Bereich Tiere).

## Schnittstellen für künftige Verursacher

* **Tiere, NPCs, Geschosse**: `SoundEmitter` an die Entität hängen. One-Shots über `trigger = true` (z. B. Ruf der
  Eule aus ihrem Verhalten), Dauerklänge über `loop = true` / `active` (z. B. Flügelschlag, Summen).
  `position` hält das eigene System aktuell. Wird die Entität gelöscht, verstummt ihr Loop.
* **Wetter**: angebunden über `game/WeatherEnvironment` (D-W4, Wetter-Sitzung): `AtmosphereState` → `EnvironmentState`,
  dazu der Blitz-Zähler aus `Sky::lightning()`. Ein späteres Wettersystem mit örtlichem Wetter implementiert
  `EnvironmentProvider::environmentAt(pos, time)` selbst.
* **Weitere Weltgeräusche**: neue Klasse `SoundCauseProvider` (siehe `WorldSounds.*`), registriert in
  `addWorldSoundCauses`. Sie darf Strahlen (`CauseContext::rays`), den Generator (auch im `JobSystem`) und den
  Umweltzustand lesen.

## Nachzuziehen (Verursacher, die es noch nicht gibt)

| Geräusch | Verursacher (fehlt) | Bedingungen / Wechselwirkung | Andockpunkt |
|---|---|---|---|
| Tropfen von Blättern nach dem Regen | Nässe (`wetness`) | nach dem Regen noch Tropfen unter Bäumen | Provider |
| Wind in Höhleneingängen | Höhleneingänge (Welt, `worldgen`) | Pfeifen/Rauschen an engen Öffnungen zum Himmel | `WindSounds` |
| Wasserfall (fallender Vorhang) | Wasserfälle als Geometrie (D27: bisher nur Stufen) | eigenes lautes Rauschen aus Fallhöhe und Abflussmenge | `WaterFlowSounds` erweitern |
| Fließgeräusch aus echter Strömung | Fluidsimulation (Roadmap Physik) | Strömungsgeschwindigkeit statt Gefälle des Wasserspiegels | `WaterFlowSounds` |
| Tiere am Boden (Rehe, Wildschweine) | Fauna | Tritte je Untergrund wie beim Spieler, Rufe | `SoundEmitter` + Schritte aus `PlayerAudio` verallgemeinern |
| NPCs, Dorfleben | NPC-Simulation | Stimmen, Arbeit (Schmiede, Holzhacken) aus deren Tätigkeit | `SoundEmitter` |
| Feuer, Fackeln | Feuer-Simulation / Fackel-Entitäten (der Ofen der Einsiedelei knistert schon, D-H36) | Knistern an der Flamme, Klang `synth:fire_loop` | `SoundEmitter` |
| Lava blubbern | Lava-Voxel (existieren) + Fluidsim | als Provider analog Wasser möglich; zurückgestellt, bis Lava fließt | Provider |
| Fallender Sand/Kies, Einsturz | Physik (Roadmap) | Rieseln/Poltern aus den bewegten Voxeln | Ereignis aus der Physik |
| Musik | Spielzustand | über Bus `music` gestreamt | Ereignis mit `"stream": true` |

### Kopfhörer-Raumklang (HRTF, D-S7)

Mit Kopfhörern reicht Stereo-Panning nicht, um vorne/hinten und oben/unten zu unterscheiden. Ist HRTF an, filtert jede
räumliche Stimme ihr Signal mit den gemessenen Ohr-Antworten eines Kunstkopfs (SADIE II, Neumann KU100) für die
Richtung relativ zum Kopf. Das bedeutet Laufzeit- und Pegelunterschied zwischen den Ohren plus die Klangfärbung durch
Ohrmuschel und Kopf. Hall, Regen, Wind und andere nicht-räumliche Klänge bleiben Stereo. Klänge näher als 0,25 m (der
eigene Körper) bleiben mittig; Schritte an den Füßen kommen damit von unten.

* Einstellung `settings.json` → `audio.hrtf`: `auto` (an, wenn der Gerätename nach Kopfhörer klingt: „Headphones“,
  „Kopfhörer“, „Headset“, „AirPods“ …), `on`, `off`. Lautsprecher: `off` (sonst klingt es dumpf und seitlich verfärbt).
  Live: F1 → Audio → „Kopfhoerer-Raumklang (HRTF)“ oder Konsole `set audio.hrtf on`; Start: `--hrtf on|off|auto`.
* Daten: `assets/sounds/hrtf/sadie_ku100.hrtf` (≈ 0,9 MB), erzeugt mit `scripts/bake_hrtf.py` aus der SOFA-Datei
  (`D1_48K_24bit_256tap_FIR_SOFA.sofa`, Zenodo-Eintrag 10886409). Raster 5° × 24 gemessene Höhenringe, Ohr-Antworten
  minimalphasig auf 128 Taps, Laufzeitdifferenz getrennt, Diffusfeld-entzerrt, links/rechts symmetrisiert. Fehlt die
  Datei, rechnet ein Kugelkopf-Modell (nur links/rechts).
* Kosten: 128-Sample-Blöcke, FFT-Faltung (pffft), 2,7 ms Latenz; im Container ≈ 0,7 ms je Stimme und Sekunde Audio
  (48 Stimmen ≈ 3,4 % eines Kerns), unabhängig davon, ob sich der Hörer dreht.

## Testen ohne Audiogerät

```bash
# Platzhalter erzeugen (deterministisch)
./build/voxelgame --synth-sounds assets/sounds/synth
# Headless: Welt laden, Spieler mit echter Physik laufen lassen, Mix als WAV, Ereignisse als CSV
./build/voxelgame --settings small.json --audio-test 10 --pos 842,80,335 \
    --audio-out river.wav --audio-log river.csv          # an einem Tieflandfluss
./build/voxelgame --settings small.json --audio-test 10 --pos 608,80,277 --move 1,0,0   # Gebirgsbach
./build/voxelgame --settings small.json --audio-test 12 --pos 59.5,-118.3,1.7 --gait sneak \
    --audio-out cave.wav --audio-log cave.csv            # Tropfsteinhöhle
./build/voxelgame --settings small.json --audio-test 10 --pos 640,40,720 --move 0,0,1 --gait run --jump-every 2.5
# Wetter: --weather clear|rain|storm|snow|… wie im Spiel; --exec "set weather.<feld> <wert>" setzt Felder
# Schneetreiben am Grat (Westwind) bzw. im Lee (ohne windDir):
./build/voxelgame --settings small.json --audio-test 12 --pos -5950,3000,16480 --weather snow \
    --exec "set weather.windSpeed 15; set weather.windDir 270" --audio-out drift.wav
./build/voxelgame --settings small.json --audio-test 25 --pos 842,80,335 --weather storm --audio-out storm.wav
./build/voxelgame --settings small.json --audio-test 6 --pos 283,80,-316 --weather storm   # Seeufer: Brandung
# HRTF: feste Richtungen mit/ohne HRTF messen und prüfen (Exit-Code), Kreisfahrten als WAV zum Anhören
./build/voxelgame --hrtf-test --audio-out orbit.wav --audio-log hrtf.csv
./build/voxelgame --settings small.json --audio-test 10 --pos 842,80,335 --hrtf on --audio-out river_hrtf.wav
# Im Spiel offline mitschneiden (z. B. mit --screenshot unter Xvfb)
./build/voxelgame --audio-out game.wav --audio-log game.csv ...
```

`--audio-test` gibt je Sekunde Position, Gangart, Untergrund, Raumklasse (Einschluss, Himmel, Abstand, RT60,
Hallanteil), Stimmen, Spitzen- und RMS-Pegel und den Zustand der Provider aus, am Ende die Kosten je Phase. Das CSV
enthält jedes gestartete, virtuelle oder verworfene Geräusch mit Position relativ zum Hörer, Abstand, Pegel (dB)
und Verdeckung (dB) sowie sekündlich den Akustikzustand. Höhlenorte liefert `--map map.bmp --find-caves`.

`--hrtf-test` (ohne Welt, < 2 s) spielt weißes Rauschen aus acht Richtungen (vorne, links, hinten, rechts, vorne-links,
oben, unten, Zenit), mit und ohne HRTF. Es misst die Pegeldifferenz (ILD) und die Laufzeitdifferenz (ITD,
Kreuzkorrelation) zwischen den Ohren und die Oktavbänder. Geprüft wird: vorne mittig; links/rechts ILD > 6 dB und
ITD 0,4–1 ms mit dem richtigen Ohr zuerst; vorne/hinten und oben/unten unterscheiden sich in der Klangfarbe um mehr
als 3 dB (ohne HRTF < 0,5 dB); die Lautheit liegt nahe am Panning; Panning funktioniert weiter; das Kugelkopf-Modell
trennt links/rechts. Am Ende stehen die Kosten für 48 Stimmen (ruhend und mit drehendem Hörer). `--audio-out`
schreibt 16 s Kreisfahrten (waagerecht vorne → links → hinten → rechts, dann senkrecht vorne → oben → hinten → unten).

Im Spiel zeigt das Debug-Fenster (F1) unter „Audio“ das Ausgabegerät (Backend und Name), einen Ausgangspegel,
einen Knopf **Testton**, Lautstärken, Raumklasse, Stimmen und die Provider. Das Log nennt beim Start
`Audio: device mode, <Hz>, <Stimmen>, <Backend>: <Gerät>` und `Sound bank: …`; schlägt etwas fehl, steht dort
`Audio aus: <Grund>` bzw. `no output device available`.

**Kein Ton – Checkliste:** (1) Log-Zeilen `Audio:`/`Sound bank:` vorhanden? (2) F1 → Audio: richtiges Gerät?
(3) Testton drücken: Bewegt sich der Ausgangspegel? Pegel ja, aber nichts zu hören → Windows leitet auf ein anderes
Gerät oder der App-Pegel im Lautstärkemixer ist stumm. Kein Pegel → Lautstärken in F1/`settings.json` → `audio`
prüfen. `--audio-test … --audio-device` spielt den Headless-Test über das echte Gerät.
