# Testlauf 2026-12-16 18:46 – Windows-PC, GTX 1660

Stand: `claude/micro-voxel-engine` @ 85c582e („Merge claude/micro-voxel-engine (Windows build fixes, rebuild.bat, CI)“).
Gebaut mit `rebuild.bat nopull nostart` (Pull vorher manuell; `git pull` im Skript scheitert hier an einem
SSL-Zertifikatsfehler, mit `-c http.sslBackend=schannel` geht es). Build: „ninja: no work to do“, Exe war aktuell.

## System

| | |
|---|---|
| GPU (Logzeile `GPU:`) | NVIDIA GeForce GTX 1660 (Vulkan 1.4.341) |
| Treiber (nvidia-smi) | 610.88 |
| Worker-Threads | 15 (Job-System und Stream-Test) |
| GPU-Welt | 2 097 152 Brick-Slots (2048 MB in 2 Pools), 65 536 Chunk-Records |

## a) Streaming ohne GPU (20 s, je 1200 Frames)

| | Gehen 4.3 m/s | Rennen 7.5 m/s |
|---|---|---|
| Initial load | 3.69 s, 1286 MB | gleich |
| Peak Bricks | 1395 MB | 1456 MB |
| Chunks wartend auf GPU-Speicher (max) | 0 | 0 |
| Upload-Fehler | 0 | 0 |
| Commits L0/L1/L2/L3/L4/L5 | 13/7/3/2/1/0 | 23/12/6/3/1/1 |
| Region außerhalb Box | 0 % auf allen Stufen | 0 % auf allen Stufen |
| Chunks gröber angezeigt | avg 0 / max 0 auf allen Stufen | avg 0 / max 0 auf allen Stufen |

Keine Warnungen oder Fehler. Logs: `a_stream_walk.log`, `a_stream_run.log`.

## Bildrate (b und c, 600 Frames Echtzeit, alle 20 Frames ein Bild)

Bildrate = 20 Frames / Abstand der `t=`-Werte aufeinanderfolgender „Series frame“-Zeilen.

| Serie | 20/Δt Mittel (min–max) | ohne Screenshot-Speichern* |
|---|---|---|
| b) Gehen, normal | **18.1 fps** (17.5–19.4) | ~32 fps (30.5–38.7) |
| c) LOD-Ansicht, ohne TAA | **29.6 fps** (27.8–30.8) | ~75 fps (68–86) |

\* `t` läuft in Echtzeit weiter, während das BMP gespeichert wird (ca. 0.4–0.5 s je Bild, siehe Abstand
„Series frame“ → „Screenshot saved“). Die zweite Spalte rechnet 20 Frames / (nächstes „Series frame“ −
vorheriges „Screenshot saved“) und ist nur eine Schätzung der Bildrate ohne Aufnahme.
Durch die geringere Bildrate kommt b) in 600 Frames weiter (x 693 → 811) als c) (x ~692 → 760);
die Bilder beider Serien mit gleicher Nummer zeigen also nicht dieselbe Stelle.

## Bilder

* `spawn.png`: Dorf, Fachwerkhäuser, Berge im Hintergrund – sauber, keine Löcher, Schatten plausibel.
* `forest.png`: Wald bei (690,19,840) – sauber, Nahbereich scharf.
* `walk/w_0020 … w_0580.png`, `walk/w.png` (= Frame 600): Gehserie.
* `lod/…`: dieselbe Serie in der LOD-Ansicht (`--debug-view 2`, TAA aus).

### Auffälligkeiten

1. **Frame 280 der Gehserie (`walk/w_0280.png`) ist kaputt.** Das ganze Bild ist grau/entsättigt und
   körnig verrauscht, links sind verschmierte Streifen (wie Reste des Birkenstamms aus Frame 260, an dem
   die Kamera gerade vorbeigeht). Die Logzeile zeigt dazu einen Helligkeitssprung: Szenen-Luminanz
   0.0353 statt sonst 0.004–0.014 (Faktor ~4–5). Frame 260 und 300 sind wieder normal. Sieht nach einem
   einzelnen Frame mit zurückgesetzter/ungültiger Licht- bzw. TAA-Historie aus (Position 745.2 / 11.0 / 840.0,
   direkt neben einer Birke). In der LOD-Serie ohne TAA gibt es nichts Vergleichbares (dort wird diese
   Stelle aber nicht im selben Frame erreicht).
2. **Belichtung im Wald am Anschlag.** In der Gehserie und in `forest.png` steht die Belichtung durchgehend
   auf 3.50 = `autoExposure.max`, die Szenen-Luminanz liegt mit 0.004–0.014 weit unter der Referenz 0.3.
   Die Bilder wirken trotzdem nicht zu dunkel; gegen Ende (Frame 540–600, Luminanz 0.004) wird es sichtbar
   dunkler. In der LOD-Ansicht liegt die Belichtung bei 0.91–0.95 (andere Bildinhalte).
3. **Keine groben Bereiche nahe der Kamera.** In allen 30 LOD-Bildern ist der Nahbereich vollständig rot
   (feinste Stufe); grün/blau/gelb erscheint nur in der Ferne. Passt zu a): 0 gröber angezeigte Chunks.
4. **Keine Sprünge.** Die Kamera bewegt sich gleichmäßig (~3.8–4.1 m je 20 Frames in x, Höhe folgt dem
   Gelände 5.8–17.3 m), keine Bildsprünge oder plötzlichen Geometriewechsel zwischen den Bildern.
5. **Löcher:** keine Löcher in Gelände oder Bäumen gefunden. Runde Himmelslücken im Blätterdach (z. B.
   w_0260, w_0280, lod/w_0440–w_0580) sehen nach natürlichen Lücken zwischen Baumkronen aus.

## Dateien

`a_stream_walk.log`, `a_stream_run.log`, `b_walk.log`, `c_lod.log`, `d_spawn.log`, `d_forest.log`,
`notaa.json`, `spawn.png`, `forest.png`, `walk/*.png`, `lod/*.png`.
