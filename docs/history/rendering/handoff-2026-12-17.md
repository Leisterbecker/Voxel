# Übergabe Rendering (Stand 2026-12-17, `main` @ f04cc76; Nachtrag D-R2 von der zweiten Sitzung)

Geschrieben von der ersten Rendering-Sitzung („Voxel: rendering“, `session_013DcUwNygpxmHaugo6nqNCm`) vor dem Wechsel
auf eine frische Sitzung. Branch: `rendering` (gleich `main`). Entscheidungen: D12–D21, D-R1.

## Stand

* **Pipeline pro Frame** (GPU-ms je Pass im F1-Fenster und in den Log-Zeilen):
  `sky` (Wetter, D-W2) → `raymarch` (Primärstrahl, Sonnenschatten mit Kegel-Jitter, Voxel-AO, Wasser) →
  `indirect` (1 Strahl je 2×2-Block, Abprall mit Sonne + Emission) → `temporal` (indirekte Samples gleicher
  Fläche aus 3×3 Blöcken, Reprojektion, Mittelung nur des Lichts) → `volumetric` (Wetter, D-W3) → `exposure` →
  `composite` → `taa`. Bindings 0–14 Rendering, 15–19 Wetter, 20 Brick-Belegung, 21 Niederschlagskarte (Wetter), 22 Lichtliste (D-R2).
* **Streaming**: Ebenen wechseln sofort in die neue Box, fehlende Chunks = `SLOT_MISSING` → gröbere Ebene (D15,
  D20). Auf der gröbsten Ebene zählt „fehlt“ für Schatten-/Lichtstrahlen als dunkler Verdecker (D19).
* **LOD**: Wechsel an Ellipsoiden um die Kamera nur für Primärstrahlen, Band per Dithering + TAA (D17, D18).
  Schatten-/Lichtstrahlen wechseln an den Boxflächen (grobe Höhlen sind nicht konservativ → Lichtlecks).
* **Speicher**: Brick-Pool bis 16 Puffer à 2^n Bricks zu 1 KiB (D21), Belegungsmasken separat (D-R1, Binding 20).
  Standardwelt ≈ 1,25 GB, Budget 2048 MB; läuft so auch auf lavapipe.
* **Performance** (D-R1): Wald 640×360 auf lavapipe ~400 → ~165 ms vor dem Wetter-Merge. GTX 1660 (1600×900)
  vorher 17–29 fps; **nach den Optimierungen noch nicht gemessen**.

## Testen (wichtig, der Nutzer erwartet Nachweise im echten Renderer)

* Standardwelt: `{"renderer":{"vsync":false}}` als `--settings`; Log-Zeile `total … chunks waiting for GPU memory`
  muss 0 sein, sonst sind Bilder und Zeiten verfälscht (fehlende Chunks werden grob gezeichnet und fallen im Bild
  kaum auf!).
* Geometrie-Vergleiche deterministisch: `renderer.taa=false`, `screenshotAccumulateFrames` 4, `--debug-view 1/2/3`
  (Normalen, LOD, Schritte), pixelweise vergleichen; Himmelspixel weichen wegen ziehender Wolken leicht ab.
* Zeiten auf lavapipe schwanken mit der Container-Last um ±10 %: **nur abwechselnd A/B mit zwei Programmkopien**
  messen (Binary + `shaders/` in je einen Ordner kopieren; `shaderDir` sucht neben der Exe).
* Gehtest mit Physik: `--walk --move 4.3,0,0 --move-frames 120 --capture-every 12` (W gedrückt, ab 5 m/s Shift).
  `--features-off …` schlüsselt Kosten auf. `--stream-test` prüft Streaming ohne GPU.
* Validierung: `--validation` nur mit `renderer.stagingMB` 2, sonst hängt die Validierung minutenlang.
* PC-Tests (GTX 1660) macht die lokale Sitzung „voxel-engine tester“ auf Auftrag, Ergebnisse auf `test-results/pc`.

## Offene Punkte (Vorschlag, Reihenfolge mit dem Nutzer abstimmen)

1. **Messung auf der GTX 1660** mit dem aktuellen `main` (FPS, GPU-ms je Pass, Wald/Spawn/Gehserie), bevor weiter
   optimiert wird – lavapipe gewichtet anders als eine echte GPU.
2. **Performance ohne Bildänderung**: Höhenkarte je Chunk-Spalte (Strahlen nach oben früher beenden; die
   Inhaltsobergrenze je Ebene bringt im Wald kaum etwas), Arbeitsgruppen-Form/Speicherlayout auf der echten GPU.
3. **Performance mit minimaler Änderung**: Sonnenlicht am Abprallpunkt aus dem Bild wiederverwenden (spart den
   zweiten Schattenstrahl des indirekten Lichts), Render-Skalierung + TAA-Hochskalierung als Qualitätsstufe
   (sinnvoll, weil Wetter `volumetric` ~15 % kostet).
4. **Ferne Kronen**: Abdeckung statt Mehrheitsentscheid in den Mip-Stufen (Laub verschwindet sonst in der Ferne).
5. **Vegetation instanzieren** (größeres Vorhaben mit Welt und Wetter): Speicher, Streaming, echter Wind.
6. ~~Licht von emissiven Voxeln~~: erledigt für Ebene 0 (D-R2, Lichtliste + Schattenstrahl im indirekten Pass).
   Offen: gröbere Ebenen (Häuser > 41 m rauschen nachts weiter leicht), zweiter Abprall, Kosten auf echter GPU messen.
7. **Waldboden zu dunkel** (seit dem Wetter-Licht noch dunkler): Lichtdurchlässigkeit von Blättern, Mehrfach-
   Abprall; mit der Wetter-Sitzung abstimmen (Belichtung/Atmosphäre liegt dort).
8. Bloom, Nachschärfen nach TAA; Grasfarbe jenseits von Ebene 1.

## Fallstricke

* Uniform-Layout `FrameUniforms` (C++) und `Frame` (GLSL) müssen exakt gleich sein; Wetter hängt eigene Uniforms an
  (Binding 15). Neue Felder am Ende einfügen und beide Seiten ändern.
* `LevelUniform.slotOffset` = Slot der Box-Ecke (xyz) und Inhaltsobergrenze (w) – nicht mehr „origin mod grid“.
* Fehlende Chunks täuschen gute Bilder vor (Rückfall auf gröbere Ebene). Immer die `waiting`-Zahl prüfen.
* Ein Brick muss genau 1 KiB bleiben (Pool-Größe ist eine Zweierpotenz an Bricks pro Puffer).
* Die Kamera im Test nicht durch Geometrie schieben (alte `--walk`-Variante): Austritt aus einem Busch verwirft die
  ganze Licht-/TAA-History und sieht wie ein Fehler aus.
* Spielfehler aus dem PC-Bericht gehören nicht zum Rendering (Tools/Spiel): kurze Tastendrücke gehen bei niedriger
  Bildrate verloren, Teleport landet im Turm, F2 speichert in den Repo-Ordner.
