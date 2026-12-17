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
| `engine/audio/AudioEngine.*` | miniaudio: Gerät oder Offline-Mix, Busse, Stimmenpool, `VoiceNode` (Verdeckung: Pegel + Tiefpass, Hall-Send), `ReverbNode` (8-Linien-FDN) |
| `engine/audio/SoundBank.*` | `assets/sounds.json`: Ereignisse mit Varianten, Akustik-Kategorien, Zuordnung Material → Kategorie |
| `engine/audio/Acoustics.*` | Voxel-Strahlen (überspringen leere Chunks und Bricks), Raumsonde, Verdeckung, Unterwasser |
| `engine/audio/AudioSystem.*` | Quellen (One-Shots, Loops), Hörbarkeit, Stimmenvergabe, ECS-Emitter, Provider, Log/WAV |
| `engine/audio/SoundCauses.hpp` | Schnittstellen für Verursacher: `SoundEmitter`, `SoundCauseProvider`, `CauseContext` |
| `engine/audio/AudioTypes.hpp` | Busse, `EnvironmentState` + `EnvironmentProvider` (Wetter), `AcousticState` |
| `engine/audio/WorldSounds.*` | Verursacher der unbelebten Welt: fließendes Wasser, Höhlentropfen |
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
* **Abbauen und Bauen**: `dig`/`place` der Kategorie des abgebauten bzw. gesetzten Materials, am Pinsel.

### Unbelebte Umwelt (Verursacher existieren)

* **Fließendes Wasser** (`WaterFlowSounds`): Ein Job tastet im 3-m-Raster bis 50 m um den Hörer den Generator ab
  (`climateAt`: Wasserspiegel und Art aus der Hydrologie, D27). Nur Flüsse fließen; Seen, Teiche und das Meer
  bleiben still, denn Wellen brauchen Wind. Die Fließstärke ergibt sich aus der Lage im Flussbett und dem
  **Gefälle des Wasserspiegels** zwischen Nachbarzellen; steile Stufen (Kaskaden, > 0,15 m/m) zählen extra.
  Zellen werden in 9-m-Feldern gebündelt, die stärksten 6 werden Loop-Quellen auf der Wasseroberfläche: tief und
  ruhig als Fluss (rauschen), flach oder steil als Bach (plätschern). Fehlt das Wasser-Voxel (abgegraben),
  verstummt die Quelle.
* **Höhlentropfen** (`CaveDripSounds`): nur unter Tage (≥ 4 m unter der Oberfläche, kaum Himmel). Die Nässe kommt
  aus `seepage` des Untergrundbioms (`biomes.json`) × Feuchte der Oberfläche und sinkt bei Frost. Strahlen suchen
  Deckenvoxel über Luft; ob eine Stelle tropft, hängt von ihrem Hash ab, also tropfen bei jedem Besuch dieselben
  Stellen. Jede Stelle tropft fast periodisch, unten in eine Pfütze (Plätschern) oder auf Stein (Tick).

## Schnittstellen für künftige Verursacher

* **Tiere, NPCs, Geschosse**: `SoundEmitter` an die Entität hängen. One-Shots über `trigger = true` (z. B. Ruf der
  Eule aus ihrem Verhalten), Dauerklänge über `loop = true` / `active` (z. B. Flügelschlag, Summen).
  `position` hält das eigene System aktuell. Wird die Entität gelöscht, verstummt ihr Loop.
* **Wetter**: Ein Wettersystem implementiert `EnvironmentProvider::environmentAt(pos, time)` und meldet sich mit
  `AudioSystem::setEnvironmentProvider`. Wind, Böen, Niederschlag, Gewitter und Nebel stehen dann allen Providern
  zur Verfügung (`CauseContext::environment`), und die Luftdämpfung nutzt Nebel und Niederschlag.
  **Umgesetzt** (D-W4): `game/WeatherEnvironment` liefert die Werte aus dem `AtmosphereState`, `Game` meldet ihn an.
  Im Offline-Test mit `--audio-test … --weather storm|rain|snow|fog` (das Sekundenlog nennt die Werte).
* **Weitere Weltgeräusche**: neue Klasse `SoundCauseProvider` (siehe `WorldSounds.*`), registriert in
  `addWorldSoundCauses`. Sie darf Strahlen (`CauseContext::rays`), den Generator (auch im `JobSystem`) und den
  Umweltzustand lesen.

## Nachzuziehen (Verursacher, die es noch nicht gibt)

| Geräusch | Verursacher (fehlt) | Bedingungen / Wechselwirkung | Andockpunkt |
|---|---|---|---|
| Wind (Rauschen, Pfeifen an Kanten) | Wettersystem mit Wind | Stärke aus `windSpeed`, Böen; lauter auf Höhen und offen (Raumsonde: Himmel, Einschluss), Pfeifen an Felskanten | Provider `WindSounds` |
| Wind in Blättern / Gras | Wind + Vegetation | Laubrauschen nur, wo Laub-Voxel in der Nähe sind (Strahlen/Scan), Gras bei Wind auf Wiesen; Nadelbäume anders als Laub | Provider, später gekoppelt an Wind-Animation |
| Wellen am Ufer | Wind (+ Wassersimulation) | nur an Seen/Meer mit Wind, Stärke aus Wind und Anlauflänge über offenes Wasser | Provider `ShoreSounds` |
| Regen, Schnee, Hagel | Niederschlag | Aufprallgeräusch je Material (Blätter, Stein, Wasser, Dach); unter Dach/in Höhlen nur gedämpft; Tropfen von Blättern nach dem Regen | Provider `RainSounds`, Akustik-Kategorien |
| Donner | Gewitter mit Blitzen | Verzögerung aus Entfernung (343 m/s), Grollen durch Hall/Gelände | Ereignis aus dem Wettersystem |
| Wetterdämpfung | Nebel, Regen | Luftdämpfung über Abstand (Schnittstelle vorhanden: `EnvironmentState::fog`, `precipitation`) | `AudioSystem::voiceParams` |
| Wasserfall (fallender Vorhang) | Wasserfälle als Geometrie (D27: bisher nur Stufen) | eigenes lautes Rauschen aus Fallhöhe und Abflussmenge | `WaterFlowSounds` erweitern |
| Fließgeräusch aus echter Strömung | Fluidsimulation (Roadmap Physik) | Strömungsgeschwindigkeit statt Gefälle des Wasserspiegels | `WaterFlowSounds` |
| Vögel (Gesang, Flattern) | Fauna: Vogel-Entitäten | Art, Tageszeit (Morgenchor), Biom, Wetter (bei Regen still) – entschieden vom Verhalten der Vögel | `SoundEmitter` |
| Eule | Eulen-Entität | ruft nachts, wenn eine in der Nähe ist | `SoundEmitter` |
| Grillen, Zikaden, Insekten | Insektenpopulation (Region/Spalte) | Zeit (Dämmerung/Nacht), Temperatur (`EnvironmentState::temperature`), Biom; verstummen bei Annäherung | Provider über Populationsdaten |
| Frösche | Amphibien an Gewässern | Uferabstand, Nacht, Jahreszeit | `SoundEmitter` oder Populations-Provider |
| Tiere am Boden (Rehe, Wildschweine) | Fauna | Tritte je Untergrund wie beim Spieler, Rufe | `SoundEmitter` + Schritte aus `PlayerAudio` verallgemeinern |
| NPCs, Dorfleben | NPC-Simulation | Stimmen, Arbeit (Schmiede, Holzhacken) aus deren Tätigkeit | `SoundEmitter` |
| Feuer, Fackeln | Feuer-Simulation / Fackel-Entitäten | Knistern an der Flamme | `SoundEmitter` |
| Lava blubbern | Lava-Voxel (existieren) + Fluidsim | als Provider analog Wasser möglich; zurückgestellt, bis Lava fließt | Provider |
| Fallender Sand/Kies, Einsturz | Physik (Roadmap) | Rieseln/Poltern aus den bewegten Voxeln | Ereignis aus der Physik |
| Musik | Spielzustand | über Bus `music` gestreamt | Ereignis mit `"stream": true` |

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
# Im Spiel offline mitschneiden (z. B. mit --screenshot unter Xvfb)
./build/voxelgame --audio-out game.wav --audio-log game.csv ...
```

`--audio-test` gibt je Sekunde Position, Gangart, Untergrund, Raumklasse (Einschluss, Himmel, Abstand, RT60,
Hallanteil), Stimmen, Spitzen- und RMS-Pegel und den Zustand der Provider aus, am Ende die Kosten je Phase. Das CSV
enthält jedes gestartete, virtuelle oder verworfene Geräusch mit Position relativ zum Hörer, Abstand, Pegel (dB)
und Verdeckung (dB) sowie sekündlich den Akustikzustand. Höhlenorte liefert `--map map.bmp --find-caves`.

Im Spiel zeigt das Debug-Fenster (F1) unter „Audio“ Lautstärken, Raumklasse, Stimmen und die Provider.
