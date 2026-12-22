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
