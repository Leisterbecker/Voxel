# Jahreszeiten in der Flora und Bodenauflagen

Stand: 2026-12-18, mit dem Nutzer in der Sitzung „Voxel: ideas“ abgestimmt. Spezifikation, kein Bauplan.
Teil 1 (Planet und Klima): `planet-klima.md`. Dieser Teil hängt **nicht** davon ab: Er funktioniert mit dem heutigen
globalen Jahreskalender (`WeatherSim::yearPhase`) und liest später das lokale Klima.

Umsetzung: Phänologie-Zustand und Laubstreu (Wetter-Teil) sind D-W17 (`engine/world/Phenology.*`, Leser
`phenologyAt` in `shaders/atmosphere.glsl`); vorerst je Höhe statt je Ort.

## Ziel

Die Jahreszeiten sollen an der Vegetation und am Boden sichtbar und spürbar werden: Austrieb, Herbstfärbung,
Laubfall, braunes Gras in Trockenzeiten, Laub auf dem Boden, das sich in Mulden sammelt, unter Schritten raschelt
und unter Schnee verschwindet.

## Verhalten

### Phänologie

* Je Spalte (oder grob je Zelle) ein Zustand als **reine Funktion** aus Klima, Jahresphase und Wettergedächtnis
  (Wärmesumme, Frost, Trockenheit): Austrieb, Sommergrün, Herbstfärbung, Laubfall, Blüte, Gras grün/braun.
* Materialien bekommen eine Farbkurve über das Jahr (Daten in `materials.json`), im Shader umgefärbt.
* Laubfall: Blattvoxel werden nach „Belaubungsgrad“ per Hash ausgeblendet; Nadelbäume behalten ihre Nadeln.
  Voraussetzung: Das Astskelett unter den Laubballen ist gezeichnet (D23), sonst wirken kahle Bäume leer.
* Später (mit Persistenz/D10): Spätfrost, Dürre, Waldbrand, Sukzession als dauerhafte Folgen.

### Bodenauflagen (Verallgemeinerung des Schnee-Höhenfelds, D-R6/D-W10)

* Das Höhenfeld je Ebene-0-Spalte trägt mehrere Schichten statt nur Schnee. Erste neue Schicht: **Laub**.
  Später mit derselben Mechanik: Asche nach Bränden, Schlamm nach Hochwasser, Flugsand, Blütenblätter.
* **Menge**: wächst mit dem Laubfall unter einer Pflanzendecke (die Niederschlagskarte kennt sie, D-W5) und baut sich
  über Monate ab. Unter Nadelbäumen ganzjährig dünne Nadelstreu.
* **Farbe**: aus dem Blattmaterial der Krone darüber (Ahorn rot, Birke gelb, Eiche braun), mit Rauschen gemischt,
  wird mit der Zeit dunkler; nass dunkler und glänzend.
* **Form**: 2–8 cm dick, also unter einem Voxel – gerade dafür ist das Höhenfeld nötig. Unruhige Oberfläche
  (Büschel aus Rauschen), nicht glatt wie Schnee.
* **Wind**: Laub sammelt sich in Mulden, an Wänden, Stämmen und in Wegrinnen (Umverteilung nach Windfeld D-W7 und
  Gelände).
* **Interaktion**: Schritte schieben das Laub beiseite (Interaktionskarte D-W8 wie Spuren im Schnee), Wildschweine
  wühlen, Regen drückt es flach. Schnee liegt obenauf und gibt es beim Tauen wieder frei.
* **Physik**: CPU-Zwilling wie `Sky::snowDepthAt`, falls die Auflage Bewegung oder Klang beeinflusst.
* **Klang**: Rascheln beim Gehen über die Akustikkategorie `leaves` (gibt es schon, `assets/sounds.json`),
  abhängig von Dicke und Nässe (nasses Laub raschelt kaum).
* **Fallende Blätter**: Partikel wie Schneeflocken am Ende von `taa.comp`, mit den Böen des Windfelds.

## Betroffene Bereiche

| Bereich | Teil |
|---|---|
| weather | Phänologie-Zustand (aus Kalender, später aus lokalem Klima), Menge und Alter der Auflagen über die Zeit, CPU-Zwilling |
| rendering | Farbkurven im Shader, Ausblenden der Blattvoxel, Höhenfeld mit mehreren Schichten (`snow_surface`/`snow_max` erweitern), fallende Blätter |
| worldgen | Blattmaterial der Krone für die Farbe der Auflage; prüfen, ob Astskelette unter den Laubballen vollständig sind |
| sound | Rascheln je Dicke/Nässe |
| creatures | später: Wühlen, Tiere reagieren auf Phänologie (Früchte, Deckung) |

## Offene Fragen

* GPU-Kosten: Die Schneedurchgänge laufen heute nur bei Schnee; Laub wäre im Wald fast immer aktiv.
* Auflösung von Phänologie und Laubmenge (je Spalte oder gröber) und wer sie hält (CPU-Karte oder GPU-Karte).
* Wie die Farbe der Krone in die Bodenkarte kommt (Material der Pflanzendecke mitschreiben?).
