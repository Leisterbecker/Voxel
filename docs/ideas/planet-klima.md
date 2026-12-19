# Planet, Relief und Klimazonen

Stand: 2026-12-18, mit dem Nutzer in der Sitzung „Voxel: ideas“ abgestimmt. Spezifikation, kein Bauplan: Planung und
Umsetzung machen die Bereichs-Sitzungen. Teil 2 der Jahreszeiten-Idee: `jahreszeiten-flora.md`.

## Ziel

Die Welt wird ein endlicher, toroidaler Planet mit erdähnlichen Klimazonen und einem glaubwürdigen Relief:
Kontinente mit unsauberen Übergängen, Inseln und Archipele, ins Landesinnere ansteigende Hochländer und wenige sehr
hohe Gebirge. Heute ist das Gelände ein flaches Tiefland (Grundhöhe ≈ 7 m ± ≈ 23 m) mit plötzlichen steilen Ketten
(`mountains` bis 165 m); gewünscht ist ein Mittelding mit Zwischenstufen. Das Klima soll vom Ort abhängen (heute ist
es überall gleich, D-W9). Chunks bleiben kubisch, vertikal unbegrenzt.

## Verhalten

### A. Planet und Relief (Fundament, zuerst)

1. **Größe und Form**: Torus mit etwa 1/8 Erdumfang (≈ 5.000 km, als Parameter). x = Länge, umlaufend.
   z = ein voller Meridian: Äquator → Nordpol → Äquator (Rückseite) → Südpol → Äquator. Zwei Hemisphären mit
   umgekehrten Jahreszeiten, keine Naht.
2. **Flächentreue Breite**: `sin(Breite)` läuft linear mit z (Dreiecksverlauf), sonst wären ≈ 26 % statt ≈ 8 %
   der Fläche polar.
3. **Planetenkarte**: grobes Gitter (Zellen ≈ 1 km), beim Erstellen der Welt einmal aus dem Seed berechnet, danach
   nur gelesen (gern auf Platte zwischengespeichert). Generator-Funktionen bleiben rein; die Karte ist eine Eingabe
   wie die Strukturbibliothek. Inhalt mindestens: Grundhöhe, Land/Meer bzw. Kruste, Breite, Klimawerte (siehe 6).
4. **Entstehung (Vorschlag)**: vereinfachte Plattentektonik – etwa 10–20 Platten (Voronoi auf dem Torus) mit
   Bewegungsrichtung, Kontinental- oder Ozeankruste.
   * Kollision Kontinent/Kontinent oder Ozean/Kontinent → Gebirgsgürtel; dahinter ein **weiter Anstieg**
     Vorland → Hügelland → Hochplateau → Hauptkamm.
   * Ozean/Ozean → Inselbögen; Hotspots → Inselketten; auseinanderdriftende Platten → Gräben, Rücken.
   * Alte Gebirge abgetragen (rund, mittelhoch), junge schroff.
   * Kontinentalkruste als weiches Feld (verzerrte Küsten, Schelfe, Binnenmeere, Halbinseln) – Übergänge statt
     sauber getrennter Kontinente.
5. **Höhen**: wenige junge Hauptketten mit Gipfeln von **4–6 km**; typische Hochländer 1–3 km. Gebirge brauchen
   mit Vorland 150–300 km Breite, damit die Hänge nicht zu steil werden. Hügel-, Berg- und Detailrauschen bleiben
   obendrauf (keine sichtbaren 1-km-Facetten; bikubisch interpolieren).
6. **Klima je Zelle**: Jahresgang von Temperatur und Niederschlag aus Breite, Windgürteln (Passat, Westwinde, polare
   Ostwinde), Meeresnähe/Kontinentalität, Feuchtetransport vom Meer und Regenschatten hinter Gebirgen.
   Abkühlung mit der Höhe realistisch (≈ 0,65 °C pro 100 m statt heute 3 °C, D-W9) → Höhenstufen bis zu Gletschern,
   Baumgrenze abhängig von der Breite (Tropen ≈ 3,5 km, 60° ≈ 1 km).
7. **Biome aus stetigen Klimawerten** (Temperatur, Niederschlag, Ausprägung der Jahreszeiten, Höhe) mit weichen
   Übergangszonen; das heutige Temperatur-/Feuchte-Rauschen bleibt nur als lokale Variation. Köppen-artige Klassen
   höchstens als Beschriftung der Karte.
8. **Startregion**: liegt bewusst auf ≈ 50° in gemäßigtem Hügelland, damit Bookmarks, Szenen und die bisherige
   Abstimmung möglichst weiter passen (Bookmarks werden sich trotzdem verschieben).
9. **Werkzeuge**: Planetenkarte als Kartenebenen (`--map-layer` Höhe/Kruste/Klima/Breite), Weltkarte im Spiel
   über den ganzen Planeten.

### B. Spätere eigene Blöcke

* **Globales Flussnetz**: Abfluss auf der Planetenkarte (Priority-Flood + Akkumulation); jede Hydrologie-Kachel
  bekommt Eintrittspunkte, Zuflussmenge und feste, monoton fallende Wasserspiegel; Flusstal entlang der Route in
  der Grundhöhe vorgeben statt erodieren. Laut worldgen 2–3 PRs.
* **Fernfeld für Gebirge**: Die Clipmap reicht heute ≈ ±1,6 km und ist ≈ 1,6 km hoch – Gipfel 4 km über dem Tal
  wären unsichtbar. Ein Fernfeld hinter der Clipmap (z. B. Höhenfeld aus der Planetenkarte) ist Voraussetzung dafür,
  dass das hohe Relief wirkt (Sichtweite 30–80 km).
  Einschätzung rendering (2026-12-19): Mehr Ebenen (6 → 12 für ≈ 80 km) wären einfach, kosten aber Generierung
  grober Chunks und ≈ +30–50 % Primärstrahl am Horizont. Empfohlen: 2D-Höhenfeld (≈ 1024² Zellen à 50–100 m, aus dem
  Generator, ringweise nachgeladen), das der Strahl nach der gröbsten Ebene schneidet – ≈ 2 PRs, kaum Laufzeitkosten.
* **Wolken und Atmosphäre in der Höhe**: Wolken richten sich nach dem Gelände (Stau, Föhn), Gipfel ragen aus der
  Wolkendecke, Wolkenmeer von oben, dunklerer Himmel in dünner Luft (heute eine Wolkenbasis für alle).
  Gipfel können je nach Höhe und Wetter in Wolken stecken: Kappenwolken, Fahnenwolken auf der Leeseite,
  Wolkenbänder an den Flanken, wenn die Feuchte passt (Höhe des Gipfels relativ zu Wolkenbasis und -obergrenze).

### C. Jahreszeiten je Ort

* `WeatherSim` liest das lokale Klima der Planetenkarte statt eines globalen Klimas: Wetterlagen werden nach lokaler
  Temperatur und Feuchte gewichtet statt nach einer Jahreszeit-Nummer; Regen-/Trockenzeit in den Tropen, Monsun,
  Polarnacht und Mitternachtssonne.
* Sonnenbahn (D-W14) nimmt die Breite vom Ort des Spielers.
* Fronten (D-W13) ziehen in der Richtung des Windgürtels am Ort.
* Das Jahr bleibt bei 40 Spieltagen.

## Betroffene Bereiche

| Bereich | Teil |
|---|---|
| worldgen | A komplett (Karte, Tektonik, Grundhöhe, Klima, Biomwahl, Startregion, Kartenebenen); B Flussnetz |
| weather | C; Klimawerte aus der Karte lesen; Höhenabkühlung; Teile von B (Wolken in der Höhe) |
| rendering | B Fernfeld; B Wolken/Himmel in der Höhe (mit weather) |
| tools | Kartenebenen und Weltkarte des Planeten |

Reihenfolge-Vorschlag: A (Karte + Grundhöhe + Klima) → C → Fernfeld → Flussnetz → Wolken in der Höhe.

## Offene Fragen

* Kartenauflösung (1 km?) und Rechenzeit beim Erstellen einer Welt; Zwischenspeichern auf Platte?
* Wie viel der heutigen Abstimmung (Schneegrenze, Höhengrenzen der Biome, Tafelberge, Szenen) nach der Umstellung
  neu eingestellt werden muss; Regressionsszene `overview.json` neu festlegen.
* Meeresanteil, Zahl der Kontinente: als Parameter, Startwerte offen.
* Fantasybiome bewusst ausgeklammert (siehe `parkplatz.md`); die Biomwahl soll später Ausreißer und Biome mit eigenem
  Klimafenster zulassen.
