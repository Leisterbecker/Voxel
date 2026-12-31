# Verlauf: underwater

Bereich Unterwasser (Sitzung „Voxel: underwater“, Branch `underwater`): alles unter der Wasseroberfläche von Meeren,
Seen und Flüssen – Ausformung des Grundes, Unterwasserbiome, Flora, Riffe, Fundorte (Wracks, versunkene Ruinen).
Abgrenzung zu worldgen und caves: `docs/UNDERWATER.md`.

Übergaben (`handoff-<datum>.md`) und gesicherte Chatverläufe der Sitzungen dieses Bereichs, älteste zuerst.

## Werkzeuge (`tools/`)
Bauen wie die worldgen-Werkzeuge: `TOOLS=/tmp/tools docs/history/worldgen/tools/build.sh $PWD/docs/history/underwater/tools/<quelle>.cpp /tmp/tools/<ziel>`.
- `uwhash.cpp`: Hash über Chunks (Ebene 0–3, über dem Spiegel bis 40 m unter dem Grund) und `surfaceAt` an Bach, Seen,
  Riesensee, Trogsee und einer Meeresbucht (226 km SO) – Nachweis für bitgleiche Umbauten, ≈ 40 s.

Das nächste Meer liegt ≈ 320 km vom Start (Richtung SO, Badlands-Küste, flach); tiefe kühle Meere ≈ 480–700 km NW/N.
- `startfind.cpp`: Startkandidaten nach den Regeln von `Planet.cpp`, aber mit Küste in 6–14 km. `cellmap.cpp name i j …`:
  Höhenkarte 120 km um Planetenzellen (PPM).

**Startplatz (Wunsch des Nutzers, 22.12.):** Zelle 1186,771 (+768 km O, 50,0° N, 244 m, kontinental, Küste 9 km östlich,
Becken bis −600 m). Umsetzung bei worldgen.
- `seafind.cpp`, `seaprof.cpp`: Meeresorte je Grund-Charakter, Tiefenprofil vor dem Start. `uwfinds.cpp x z r`: Fundorte.
  `matcount.cpp x y z r`: Wrack-/Ruinenmaterialien um einen Punkt.
- Warmes Meer (D-U7): `warmfind.cpp T [n]` warme Flachküsten (Wassertemperatur ≥ T °C) nach Entfernung vom Start;
  `seanear.cpp x z r dMin dMax [step]` Meeresorte je Charakter um einen Punkt; `sealine.cpp x0 z0 x1 z1 step`
  Tiefenprofil mit Charakter; `seahash.cpp` Hash über den E2-Streifen vor dem Start (Nachweis: kühles Meer unverändert);
  `reefcount.cpp x y z R` Riffmaterialien um einen Punkt.
- `seapoints.cpp punkte.txt`: Tiefe und Charakter je Kameraort (Zeilen „name x y z“), nach Geländeänderungen.
- `ridgefind.cpp [n]`: mittelozeanische Rücken (auseinanderdriftende Plattengrenzen in der Tiefsee) nahe dem Start (D-U10).
- `uwshrines.cpp x z Rkm`: versunkene Portalschreine und ihre Steine (D-U9), prüft die Namenssuche.

Übergaben: `handoff-2026-12-22.md` (erste Sitzung, E0–E3), `handoff-2026-12-23.md` (zweite Sitzung, E4–E6, D-U7–D-U13).
- `mouthfind.cpp x z sizeKm stepM`: Flussmündungen (D-U23) mit Flussbreite und Stärke der Brackwasserfahne, Karte um die erste.
- `estuarytime.cpp x z sizeM`: Kosten von `seaCharacter` mit und ohne Mündungen, Anzahl Brackwasserspalten.
- `wallfind.cpp x z sizeKm stepM`: steiler Grund in 200–1200 m Tiefe je Charakter, Korallenwände mit Blickrichtung zur Wand (D-U24).
- `mouthmap.cpp x z sizeM cellM`: Charakterkarte um eine Flussmündung mit und ohne Mündungsstrom (D-U36), Anteil des Rinnenfelds.
- `handoff-2026-12-31.md`: neunte Sitzung (D-U36, D-U37).
