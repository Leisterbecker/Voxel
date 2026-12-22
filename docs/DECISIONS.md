# Architekturentscheidungen

Die Entscheidungen stehen je Bereich in einer eigenen Datei unter `docs/decisions/`. So hängen parallele PRs nicht
mehr alle an dieselbe Datei an (früher die häufigste Konfliktquelle). Nummern und Kürzel bleiben unverändert;
`D-G7` steht also in `docs/decisions/welt.md`. Suchen über alle: `grep -rn "D-G7" docs/decisions/`.

- [Grundgerüst (D1–D27, vor der Aufteilung in Bereiche)](decisions/allgemein.md) – 27 Einträge
- [Rendering (D-R)](decisions/rendering.md) – 15 Einträge
- [Wetter & Atmosphäre (D-W)](decisions/wetter.md) – 26 Einträge
- [Welt, Biome, Strukturen (D-G)](decisions/welt.md) – 26 Einträge
- [Tools & Debugging (D-T)](decisions/tools.md) – 7 Einträge
- [Sound (D-S)](decisions/sound.md) – 7 Einträge
- [Kreaturen (D-C)](decisions/kreaturen.md) – 13 Einträge
- [Höhlen & Untergrund (D-H)](decisions/hoehlen.md) – 2 Einträge
- [Unterwasser (D-U)](decisions/unterwasser.md) – 4 Einträge
- [Spieler (D-P)](decisions/spieler.md) – 1 Einträge
- [Build (D-B)](decisions/build.md) – 0 Einträge
- [Koordination (D-K)](decisions/koordination.md) – 0 Einträge

Neue Entscheidungen: in der Datei des eigenen Bereichs **am Ende anhängen** (Regel 7 in `docs/COORDINATION.md`).
