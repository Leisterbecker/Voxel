# Fraktionen, Völker und Weltgeschehen (Bereich factions)

Lebendes Konzept der Sitzung „Voxel: factions“, Stand der Abstimmung mit dem Nutzer. Ausgangspunkt:
`docs/ideas/fraktionen.md`. Feste Entscheidungen kommen später nach `docs/decisions/fraktionen.md` (`D-F`).
Alle Namen sind Platzhalter.

## Abgestimmt

### Vorgeschichte

* **Epochenbogen über Jahrtausende**, kein freier Lauf: fester Rahmen je Epoche, die Simulation füllt aus, wer wo was
  erlebt hat. Jeder Seed erzählt eine andere Geschichte, endet aber in einer spärlich besiedelten Gegenwart (D-G35).
* **Epochen** (Arbeitsstand):
  1. **Urzeit – die Schreinbauer**: eine uralte Hochkultur, von der Portalschreine, Relikte und Stätten stammen.
     Verschwunden, nur Ruinen und Lore.
  2. **Landnahme**: Völker breiten sich aus, erste Grenzen und Handelswege.
  3. **Blütezeit und Aufstieg der Turmmagier**: eine aufstrebende Kultur, die die Relikte der Schreinbauer ausbeutet,
     Magie, Alchemie und dunkle Magie treibt, in Turmstädten, Akademien und unterirdischen Versuchsanlagen lebt.
     Gegenüber eine bodenständige, gläubige, feudale Kultur (Burgen, Dörfer, kleine Städte, Schwert/Schild/Bogen,
     Handel mit den Zwergen).
  4. **Der große Krieg und der Niedergang**: Bündnis gegen die Turmmagier (und ihre Verbündeten). Eine unfassbar
     zerstörerische Magie in der Entscheidungsschlacht vernichtet beide Seiten fast ganz. Der Niedergang trifft nicht
     alle gleich, mischt aber die Karten neu.
  5. **Gegenwart**: ländliche Reste, heruntergekommene Siedlungen, eine intakte Burg, eine kleine wieder aufgebaute Stadt;
     die Turmstädte stehen noch in einer magiegetränkten Region, heimgesucht von Ergebnissen der Experimente, mit
     Abenteurern, wahnsinnigen Magiern und einem kleinen Zirkel. Elementare Regionen (Feuer, Eis, Blitz …) brennen noch.
* **Magie hat einen Preis**: Der Wirker zieht Kraft aus der Umgebung, die verdorrt, verfällt, krank wird (körperlich
  und geistig). Übermaß verdirbt auch den Geist des Wirkers; später dienen Lebewesen als Quelle (sterben, erkranken,
  mutieren, werden zu Elementarwesen). Überlebende tragen die Verderbnis weiter.
* **Magie heute**: verpönt, nicht verboten, maßvoll. Die in der Schlacht freigesetzte Energie hat sich an bestimmten
  Orten verdichtet (z. B. in einem Mineral) → ein knapper Rohstoff, mit dem Magie die Umwelt kaum schädigt.

### Völker (fest)

* **Menschen** (mehrere Völker): eine **verderbte Fraktion**; Menschenvölker im **Eis**, in der **Wüste**, in der
  **gemäßigten Zone**, ein **seefahrendes/piratisches** Volk, eines **unter Tage**, eines **an einem der Schlünde**.
* **Zwerge**: zwei lebende Fraktionen, zwei ausgelöschte.
* **Pilzwesen**: viele kleine, nur noch ganz wenige große.
* Weitere Völker folgen.

### Simulation

* Ganze Welt, aber gestuft: räumlich Gebiete (~80) → Landschaftsräume (D-G23) → Siedlungsplätze; zeitlich grob für alte
  Epochen, fein zur Gegenwart hin. Details werden deterministisch **nachsimuliert** (Startkontinent beim Erstellen der
  Welt, sonst beim Annähern). Regel: Nachsimulieren fügt nur Einzelheiten hinzu und widerspricht nie der groben Rechnung.

## Gebiete der Oberfläche

Werkzeug `tools/factions/regions.cpp` (nur Planetenkarte, ≈ 9 s; Schlünde aus `tools/factions/chasms.cpp`), Bauen mit
`docs/history/worldgen/tools/build.sh`. Ergebnis: `docs/img/factions/oberflaeche.png` (Klima, Relief, Seen,
Salzpfannen, Flüsse), `gebiete.png` (79 Gebiete: 63 Land, 16 Meer), Tabelle `gebiete.md`. Seen und Flüsse sind auf
2-km-Zellen geschätzt (große Becken und Ströme), nicht die Hydrologie des Spiels.

Start (Mühlbach) in Gebiet 6. Schlünde: „Der Schlund“ in Gebiet 57 (46° S, gemäßigt), „Der Ohnegrund“ in Gebiet 35
(1° S, Hochland).

## Offen

* Zuordnung der Völker zu Gebieten (Entwurf im Chat, 2026-12-23).
* Woher die Schlünde kommen (Vorschlag: Wunden der Entscheidungsschlacht).
* Wodurch die zwei Zwergenfraktionen ausgelöscht wurden.
* Lage der Turmstädte und des Schlachtfelds; erste elementare Region.
* Namen, Magiesystem im Spiel, Technikstufen.
