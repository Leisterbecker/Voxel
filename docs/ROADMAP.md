# Roadmap

## Meilenstein 1 – Erster Playtest ✅ (Grundgerüst)

- [x] Build (CMake, FetchContent: volk, VMA, SDL3, GLM, FastNoise2, nlohmann/json, EnTT, ImGui)
- [x] Vulkan-Compute-Raymarcher mit Clipmap-LOD (6 Ebenen), Schatten, AO, Himmelssicht, Wasser, Wolken
- [x] Kubische Chunks 32³ mit Bricks, vertikal unbegrenzt, Streaming mit Hysterese
- [x] Prozedurale Welt: Wiesen, Hügel, Berge, Flüsse, Seen, Strände, Wälder, Taiga, Badlands, Mesa, Schnee
- [x] Höhlen (Kavernen + Tunnel) mit 6 Untergrundbiomen, abhängig vom Oberflächenbiom
- [x] Gebackene Strukturen: Bäume (4 Arten), Büsche, Felsen, Fachwerkhäuser, Brunnen, Laternen, Türme,
      Steinkreise, Ruinen; MagicaVoxel `.vox`-Import
- [x] Dörfer mit Wegen, POIs
- [x] Ego-Charakter: Laufen, Rennen, Schleichen, Springen, Schwimmen, Fliegen, Noclip
- [x] Welt bearbeiten (Kugel-Pinsel, Abbauen/Bauen)
- [x] Weltkarte (`--map`), automatische Screenshots für Tests

## Nächste Schritte (Vorschlag, Reihenfolge offen)

### Optik & Maßstab
- [ ] Voxelgröße und Modellmaßstab mit Referenzbildern abstimmen (z. B. 5 cm Voxel, feinere Bäume)
- [ ] Temporale Akkumulation (TAA / Reprojektion) für weiche Schatten und GI-Annäherung
- [ ] Licht von emissiven Voxeln (Fackeln, Kristalle, Lava) – Light-Propagation oder Probe-Gitter
- [ ] Wind in Gras/Blättern, animiertes Wasser, Wasserfälle
- [ ] Atmosphärische Streuung, bessere Wolken, Sterne/Mond
- [ ] Übergänge zwischen LOD-Ebenen glätten (Dithering)

### Welt & Inhalte
- [ ] Mehr Biome (Sumpf, Wüste, Vulkan, Pilzwald), Vulkane, Wasserfälle
- [ ] Größere Bauwerke (Burgen, Brücken), Innenräume, Dorfvarianten nach Biom
- [ ] Erzadern, Untergrundseen, unterirdische Flüsse
- [ ] Strukturen in MagicaVoxel modellieren (`assets/models/`)

### Persistenz
- [ ] Geänderte Chunks speichern/laden (Regionsdateien, komprimiert, nur Deltas zum Generator)
- [ ] Speicherstände mit Seed und Spielerzustand

### Physik
- [ ] Fallender Sand/Kies, Einsturz nicht gestützter Bereiche (Konnektivitätsanalyse)
- [ ] Fluidsimulation (zelluläre Automaten für Wasser/Lava, nur in aktiven Regionen)
- [ ] Starrkörper für abgelöste Voxelinseln (Trümmer)

### Simulation in Stufen (LOD-Simulation)
- [ ] Makrowelt: grobes Regionsgitter (z. B. 256 m Zellen) mit Siedlungen, Fraktionen, Ressourcen, Wetter
- [ ] Ereignisse (Katastrophen, Stadtgründung, Kriege, Seuchen, Händler) als Daten mit Zustand + Zeitstempel
- [ ] Mesoebene: Agentengruppen, Wege, Handelsrouten
- [ ] „Nachziehen“: Beim Annähern werden Makrozustände deterministisch in Voxeländerungen und NPCs
      konkretisiert (z. B. Erdrutsch → Geländedelta; abgebranntes Dorf → Ruinen-Stempel)
- [ ] Nahbereich: volle Simulation von NPCs (EnTT) mit Verhalten, Tagesablauf

### NPCs & Gameplay
- [ ] Charaktermodelle (Voxel), Animation, Pfadfindung auf Voxeln
- [ ] Inventar, Abbau mit Werkzeugen, Handwerk
- [ ] Wetter mit Auswirkungen (Regen, Schnee, Gewitter)

### Technik
- [ ] Tracy-Profiler einbinden, GPU-Zeiten pro Pass
- [ ] Chunk-Kompression im Speicher (Palette/RLE) für größere Sichtweite
- [ ] Streaming-Priorität nach Blickrichtung
