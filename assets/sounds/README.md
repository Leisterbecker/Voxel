# Sounds

Alle Klänge werden über `assets/sounds.json` angesprochen (Ereignisse, Varianten, Busse, Akustik-Kategorien).
Dateien ersetzen = nur JSON bzw. Dateien tauschen, kein Code.

## Quellen und Lizenzen

| Ordner | Herkunft | Lizenz |
|---|---|---|
| `synth/` | Prozedural erzeugte **Platzhalter** aus `engine/audio/Synth.cpp` (`voxelgame --synth-sounds assets/sounds/synth`) | Teil dieses Projekts, keine fremden Rechte |
| `hrtf/sadie_ku100.hrtf` | SADIE II Database, Subjekt D1 (Neumann KU100), HRIR 48 kHz, University of York (AudioLab, Gavin Kearney), Zenodo-Eintrag 10886409 (https://zenodo.org/records/10886409, `D1_HRIR_SOFA.zip`); aufbereitet mit `scripts/bake_hrtf.py` (Raster, minimalphasig, Diffusfeld-Entzerrung, symmetrisiert) | Apache License 2.0, Copyright 2018 University of York |

Neue Aufnahmen bitte mit Quelle (URL), Urheber und Lizenz hier eintragen. Bevorzugt CC0; CC-BY nur mit
Namensnennung in dieser Tabelle; keine Dateien mit unklarer Lizenz.

## Formate

WAV, FLAC, MP3 oder Ogg Vorbis (miniaudio). Kurze Klänge werden beim Start dekodiert und auf die Ausgaberate
umgerechnet (mono), lange Dateien (Musik) mit `"stream": true` gestreamt.
