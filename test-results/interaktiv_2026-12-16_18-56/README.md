# Interaktiver Test 2026-12-16 18:56 – Windows-PC, GTX 1660

Stand `claude/micro-voxel-engine` @ 85c582e, `build\ninja-win\voxelgame.exe` ohne Optionen (Fenster 1600×900,
Standardeinstellungen). Bedient per Bildschirmsteuerung (simulierte Tastatur/Maus). Log: `spiel.log`.

## Ergebnis je Funktion

| Funktion | Ergebnis |
|---|---|
| Start, Laden | ok, Spawn im Dorf (619.2 / 15.3 / 696.2), alle 6 LOD-Ebenen bereit |
| Bildrate | 17–29 FPS (GPU 37–58 ms) bei 1600×900, Render-Skalierung 1.0 – GPU-gebunden |
| Laufen (W) | ok, 12.7 m in 3 s ≈ 4.2 m/s (Soll 4.3) |
| Rennen (Shift+W) | ok, 20.4 m in 3 s inkl. Anlauf (Soll 7.5 m/s) |
| Springen | ok bei gehaltener Taste: +1.3 m (Soll 1.25 m); **kurzer Tastendruck geht verloren**, siehe Befund 1 |
| Abbauen (linke Maustaste) | ok bei gehaltener Taste, Erdloch sauber, „Bearbeitete Chunks: 2“; **kurzer Klick geht verloren** |
| Bauen (rechte Maustaste) | kurzer Klick ohne Wirkung (gleiche Ursache); gehalten nicht testbar (Werkzeug kann rechte Taste nicht halten) |
| Fliegen (F) | ok, 20 m in 2 s hoch, ~11 m/s vorwärts (Soll 12) |
| Debug-Ansichten F3 1–7 | alle schalten durch und zurück auf Normal; AO-Ansicht fast einheitlich weiß, Laterne tagsüber schwarz (plausibel) |
| F1 Oberfläche | ein/aus ok |
| F2 Screenshot | ok, aber Datei landet im Arbeitsordner (Repo-Wurzel), siehe Befund 4 |
| Esc / Maus fangen | ok |
| Orte in der Nähe → Teleport | ok (Turm in Taiga), landet aber im hohlen Turm, siehe Befund 3 |
| Uhrzeit-Regler (21.6 h) | ok, Nacht; Licht braucht 3–5 s zum Anpassen (Verlauf 32 Frames bei ~18 FPS) |
| Beenden | Klick aufs Fenster-X zweimal ohne Wirkung, WM_CLOSE beendet sauber, siehe Befund 5 |
| Umsehen mit Maus | nicht testbar: simulierte Mausbewegungen drehen die Kamera nicht (Werkzeug sendet absolute Positionen, das Spiel liest relative Bewegung) |

## Befunde

1. **Kurze Eingaben gehen bei niedriger Bildrate verloren (Bug).** Springen (`Player.cpp:107`, `in.key(SPACE)`)
   und Abbauen/Bauen (`Game.cpp:195-196`, `in.mouseDown[...]`) fragen nur den Zustand *zum Frame* ab. Wird die
   Taste innerhalb eines Frames gedrückt und wieder losgelassen (hier 35–55 ms pro Frame), passiert nichts,
   obwohl `keyPressed`/`mousePressed` das Ereignis gesehen haben. In `updateEditing` springt die Funktion bei
   `!(dig || build)` heraus, bevor `mousePressed` ausgewertet wird. Reproduziert mit einzelnem Tastendruck bzw. Klick.
2. **Bildrate 17–29 FPS bei 1600×900** auf der GTX 1660 mit Standardeinstellungen; im Wald und beim Flug über
   den Wald eher 18 FPS, im Dorf bis 29 FPS. Passt zu den Serien (18 FPS bei 1280×720 inkl. Screenshot-Speichern).
   Einordnung: Engpass ist die GPU (CPU-seitig keine offenen Jobs, kein Upload-Stau). Die LOD-Ansicht ohne TAA
   schafft im selben Wald geschätzt ~75 FPS, die normale Ansicht ~32 FPS (beide 1280×720, Serien b/c) – der
   Großteil der Zeit steckt also in Licht (Sonnenschatten, indirekter Strahl, AO) und den Nachpässen, nicht im
   Primär-Raymarching. Direkt vor einer Wand (Teleport in den Turm) stieg die Rate auf 42 FPS (GPU 24 ms):
   kurze Strahlen sind billig, weite Blicke durch Baumkronen teuer. Speicher: ~1,9 GB Arbeitsspeicher,
   1,3–1,45 GB Bricks von 2048 MB Budget.
3. **Teleport landet im Bauwerk.** „tower (192 m)“ setzt die Kamera 2 m über den Ortspunkt, also in den hohlen Turm;
   man sieht nur Steinflächen aus nächster Nähe. Besser neben/über dem Bauwerk landen.
4. **F2 speichert `screenshot_<zahl>.bmp` in den Arbeitsordner** (bei Start aus dem Repo also in die Repo-Wurzel).
   Wird von `.gitignore` (`*.bmp`) ignoriert, sammelt sich aber an; eigener Ordner (z. B. `screenshots/`) wäre besser.
5. **Fenster-X reagierte nicht** auf zwei simulierte Klicks, `CloseMainWindow` (WM_CLOSE) beendete sauber
   (`Window.cpp:45-46` behandelt CLOSE_REQUESTED). Möglicherweise nur ein Problem der simulierten Eingabe –
   bitte einmal von Hand prüfen.
6. Am Horizont ein rotes Hangstück an einem grauen Berg (`f2_screenshot.png`, Mitte links) – vermutlich
   Mesa/Badlands-Biom mit rotem Sandstein, harte Kante zum grauen Fels.

## Dateien

`spiel.log` (stdout), `spiel.err.log` (leer), `f2_screenshot.png` (mit F2 aus 37 m Höhe über dem Wald).
