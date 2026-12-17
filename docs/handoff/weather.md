# Übergabe: Wetter & Atmosphäre

Stand 2026-12-17, Branch `weather`. Zuerst lesen: `CLAUDE.md` (Abschnitt „Atmosphäre & Wetter“),
`docs/COORDINATION.md`, Status-Issue #1, Entscheidungen **D-W1–D-W4** am Ende von `docs/DECISIONS.md`.

## Stand

| Teil | Wo | Entscheidung |
|---|---|---|
| Wetterzustand `AtmosphereState` + `WeatherController` (Voreinstellungen, Tagesablauf, Überblendung, F1-Regler, `--weather`) | `engine/world/Atmosphere.*`, `assets/weather.json` | D-W1 |
| Himmel: Transmittance- + Sky-View-LUT, Sonne/Mond/Sterne, Wolkenschicht mit Schatten, Licht aus Transmission | `engine/render/Sky.*`, `assets/atmosphere.json`, `shaders/atmosphere.glsl`, `sky_*.comp` | D-W2 |
| Volumetrisches Licht (halbe Auflösung, zeitlich gemittelt) mit raygetracter Sonnen-Schattenkarte | `shaders/volumetric.comp`, `sun_shadow.comp`, Upsampling in `composite.comp` | D-W3 |
| Wetter für den Ton (`EnvironmentProvider`) | `game/WeatherEnvironment.*`, Hook in `Game::initAudio`, `--audio-test --weather` | D-W4 (PR #5) |
| Regen/Schnee sichtbar: Niederschlagskarte, nasse/verschneite Oberflächen, Partikel nach dem TAA | `shaders/weather.glsl`, `precip_map.comp`, `atmosphere.json` → `precipitation` | D-W5 |

Einbindung in `Game`: `weather_.update` → `sky_.update` je Frame; `buildUniforms` holt Licht aus `sky_.light()` und
setzt `renderer_.setAtmosphere(sky_.uniforms(...))`; `updateFogBase` bestimmt den Talboden für den Bodennebel.
Renderer: Bindings 15–19 (Atmosphären-UBO, 2 LUTs, Volumen-Ping-Pong, Schattenkarte), Pässe `sky` und
`volumetric` mit eigener GPU-Zeit.

Kosten (lavapipe, 960×540, Qualität 2): `sky` 4–8 ms, `volumetric` 24–49 ms ≈ 12–20 % des Raymarch-Passes.
**Auf der GPU des Nutzers noch nicht gemessen.**

## Offene Punkte (Roadmap, Abschnitte „Optik“ und „NPCs & Gameplay“)

- Niederschlag (D-W5) offen: Regenringe auf Wasser/Pfützen, Spritzer, Schlagregen an Wänden, Schnee baut sich über
  die Zeit auf/taut, Partikel im Laternenlicht. Kosten (lavapipe, Regen): Karte ~+20 ms im Slot „sky“, Partikel
  ~+40 ms in „taa“, Oberflächen ~+20 % im Raymarch; auf echter GPU noch nicht gemessen.
- Blitze: `Sky` erzeugt einen globalen Lichtblitz (`A.storm.y`, nur Himmel/Wolken/Umgebung). Fehlt: Ort des Einschlags,
  Ereignis für den Donner (Laufzeit 343 m/s, docs/SOUND.md), Blitz als Licht in der Szene.
- Temperatur und Luftfeuchte als Wetterfelder (Ton nutzt bei Schnee pauschal −2 °C).
- Volumetrische Wolken (bisher 2D-Schicht + Federwolken), Wolkenschatten auch im indirekten Himmelslicht.
- Farbtreues Tonemapping: Sonnennähe wird unter ACES weißlich (betrifft `composite.comp`, mit Rendering abstimmen).
- Wind in Gras/Blättern (Animation), Wettersystem mit Fronten bzw. Makrosimulation (D10) über `setTarget`.
- Lichtschächte bei klarem Wetter sind physikalisch dezent; deutlich bei Morgendunst (Tagesablauf 6:30–9:30) und Nebel.
- Konsolenvariablen (`GameCommands.cpp`) für Wetterfelder fehlen noch; bisher F1-Regler und `--weather`.

## Fallstricke

- `traceRay` wechselt Ebenen **nur von fein nach grob**. Strahlen, die außerhalb einer Box starten, überspringen
  den Weg bis zum Eintritt in diese Box. Deshalb starten die Schattenkarten-Strahlen in der Ebene-1-Box (D-W3).
- Die Schattenkarte ist toroidal in Weltkoordinaten verankert; Texel tragen ihre Zellkoordinate (yz) zur
  Gültigkeitsprüfung. Beim Ändern der Größe `SUN_SHADOW_SIZE` in `atmosphere.glsl` **und** `Renderer.cpp` anpassen,
  ebenso die LUT-Größen.
- `gAlbedo.w`: −2 = Himmel (wird bis `A.hazeTint.w` m vernebelt), −1 = kein Nebel (Debug-Ansichten).
- Ferner Dunst nimmt die Horizontfarbe der Sky-View-LUT an (sonst weißlicher Schleier über dem Abendhimmel).
- Strahlen in der Federwolken-Schicht laufen perspektivisch auf einen Fluchtpunkt in Windrichtung zu und sehen
  wie Lichtstrahlen aus – nicht mit Volumetrik verwechseln.
- `U.sunDir`/`U.sunColor` sind das **Hauptlicht** (nachts der Mond); Sonnenrichtung für den Himmel steht in
  `A.sunDir`. Intensität = größte Farbkomponente (`sunDir.w`), Farbe normiert.
- Vulkan-Validierung nur mit `renderer.stagingMB` 2, sonst hängt das Laden minutenlang.
- `re.sub` in Python-Hilfsskripten wertet `\n` im Ersatztext aus (hat einmal C++-Strings zerbrochen).

## Testen

- Bildreihe: `--hour 12 | 17.6 | 17.95 | 23`, Wald mit `--hour 8` (Morgendunst), `--weather fog|overcast|rain|snow|storm`;
  `--volumetric 0–3`, `--features-off volumetric` für Kosten. Für Vorher/Nachher `--scene scenes/overview.json` und
  `--compare` (CLAUDE.md).
- Gehserie (`--walk --move-realtime --capture-every`) auf Schlieren der volumetrischen History prüfen.
- Ton: `--audio-test 3 --pos 619,16,700 --weather storm` (Sekundenlog nennt Wind, Niederschlag, Gewitter, Nebel).

## Nächste Schritte (Vorschlag)

1. Nach Merge von PR #5: Sound-Sitzung kurz informieren, dass `EnvironmentState` jetzt Wetterwerte liefert.
2. Messung auf der GPU des Nutzers (F1: `sky`, `volumetric`), ggf. Standardqualität anpassen.
3. Regen/Schnee sichtbar machen (Partikel in halber Auflösung, Nässe über Albedo/Glanz) und Blitz-Ereignisse.
