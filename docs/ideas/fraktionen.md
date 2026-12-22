# Fraktionen, Völker und Weltgeschehen

Stand: 2026-12-22, Grob-Spezifikation aus der Sitzung „Voxel: ideas“, mit dem Nutzer abgestimmt als **Ausgangspunkt**.
Die Sitzung **„Voxel: factions“** arbeitet das Konzept bereichsübergreifend mit dem Nutzer aus (auch die Vorgeschichte)
und stimmt sich mit den betroffenen Bereichen ab. Dieses Dokument ist kein Bauplan.

## Ziel

Fraktionen füllen die Welt mit Leben und geben ihr Simulationscharakter. Sie interagieren untereinander, mit anderen
Fraktionen, mit der Umwelt und mit dem Spieler: Sie bauen, gründen Siedlungen, erforschen Untergrund und Meer, wachsen,
entwickeln sich (Technik, Magie, Mentalität bis zur Verderbtheit) und können untergehen. Zwischen ihnen gibt es
Diplomatie, Krieg und Handel. Dazu kommen Naturkatastrophen, Seuchen, Epidemien und magische Epidemien – etwa
Kriegsschauplätze, die über Ratten Seuchen begünstigen.

## Verhalten (Stand des Brainstormings)

### Schichten (D10)

* **Makro**: Fraktionen und Siedlungen als Knoten auf der Planetenkarte, Takt ≈ 1 Spieltag, ganzer Planet. Bevölkerung,
  Ressourcen, Beziehungen, Seuchen, Entwicklung.
* **Meso**: Gruppen ohne Einzelentitäten – Karawanen, Heere, Siedlertrecks, Rattenpopulationen, Seuchenherde – entlang
  von Wegen.
* **Nah**: ECS-Entitäten (NPCs, Bauarbeiter, Soldaten) und Voxelbau; Makrozustände werden beim Annähern deterministisch
  nachgezogen. Die Makro-/Mesosimulation hat eigene Datenstrukturen, nicht das ECS (CLAUDE.md, ECS-Abschnitt).

### Volk und Fraktion

* **Volk**: feste Eigenschaften – Klimafenster, Lebensraum (Oberfläche/Untergrund/Meer), Bauweise, Ernährung,
  Lebensdauer, Neigung zu Magie oder Technik.
* **Fraktion**: politische Einheit eines Volkes; kann sich spalten, untergehen, verbünden, überlaufen.
* **Entwicklungsachsen**: Technik- und Magiestufen; Mentalität auf Achsen (Ordnung–Chaos, Offenheit–Abschottung,
  Reinheit–Verderbtheit). Verderbtheit ist ein **Zustand**, den jede Fraktion erreichen kann, kein eigenes Volk.
* **Entscheidungen** per Utility-AI auf Fraktionsebene (Bedürfnisse wie Nahrung, Sicherheit, Ausdehnung, Glaube),
  analog zu den Tieren.

### Völker

Vom Nutzer: Zwerge (Gebirge, Untergrund), Menschen (Dörfer, gemäßigt), Wüstenvolk, Eisvolk, Orks, Kobolde, Feen,
Wasserwesen/Naga. Vorschläge aus dem Brainstorming: Pilzvolk/Myzelwesen (Pilzhallen der Höhlen, Träger magischer
Epidemien), Echsenvolk (Moore, Monsunküsten), Waldhüter (Urwald, reagieren auf Rodung), Reiternomaden (Steppe/Heide,
Händler und Plünderer), Riesen/Trolle (Hochgebirge, sehr wenige), Vogelvolk (Klippen, Felsnadeln). Für den Anfang
5–6 Völker. Eigene Namen und Ausprägungen, keine Nachbildung bekannter Spielwelten.

### Start und Vorgeschichte

* Zu Beginn wenig Bebauung; je Region (Landschaftsraum, D-G23) ein vorherrschendes Volk, höchstens zwei.
* **Vorgeschichte (vom Nutzer gewünscht)**: Vor dem ersten Spielstart läuft die Makrosimulation einige hundert Jahre im
  Zeitraffer (ohne Voxel/NPCs). Daraus entstehen Ruinen mit Herkunft, Grenzen, Feindschaften, Handelswege, verderbte
  Landstriche, Orts- und Flurnamen, Chroniken – möglicherweise auch die Lore der Portalschreine
  (`portalschreine.md`). Deterministisch aus dem Seed, gespeichert, mit Leitplanken gegen leere oder chaotische Welten.
  **Die Einzelheiten arbeitet der Nutzer mit „Voxel: factions“ aus.**

### Wechselwirkungen

* **Umwelt → Fraktion**: Ressourcen aus Karte und Gelände (Erz, Holz, Fisch, fruchtbare Auen); Dürre, Kälte, Monsun aus
  der Wettersimulation → Hunger, Wanderung, Krieg.
* **Fraktion → Umwelt**: Rodung verändert Bestände (D-G31), Bergbau → Einstürze, Verderbtheit breitet sich sichtbar aus
  (Boden/Flora, z. B. über Bodenauflagen aus `jahreszeiten-flora.md`).
* **Bauen und Erkunden**: Behausungen, Siedlungsgründung, Wachstumsstufen, Aufgabe → Ruinen, die verfallen;
  Erkundung des Untergrunds (Zwerge, Pilzvolk) und des Meeres (Naga).
* **Katastrophen und Seuchen**: Seuchenmodell je Siedlung (gesund/krank/genesen); Übertragung über Handelsrouten,
  Heere, Flüsse abwärts, Portale und Ratten; Schlachtfelder → mehr Ratten → Seuchengefahr; magische Epidemien
  (z. B. Sporen); Naturkatastrophen (Erdrutsch, Hochwasser, Waldbrand, Dürre) als Ereignisse. Der Spieler kann selbst
  Überträger sein.
* **Diplomatie**: Beziehungsmatrix (Ansehen, Handel, Bündnis, Krieg), verschoben durch gemeinsame Feinde,
  Handelsabhängigkeit, Glauben, Vorgeschichte.
* **Spieler**: Ruf je Fraktion, Handel, Aufträge, Parteinahme in Kriegen, Handel mit Portalsteinen/Wissen.

## Betroffene Bereiche

| Bereich | Teil |
|---|---|
| factions (neu) | Konzept, Makro-/Mesosimulation, Vorgeschichte, Seuchen, Diplomatie; Abstimmung mit allen |
| worldgen | Siedlungen, Bauweisen, Ruinen aus der Vorgeschichte, Namen auf der Karte, Ressourcen |
| caves / underwater | Völker und Siedlungen im Untergrund und im Meer |
| creatures | NPCs im Nahbereich (ECS, Utility-AI), Ratten als Population, Tagesablauf |
| player | Ruf, Handel, Aufträge, Interaktion |
| weather | Klima/Dürre/Kälte als Eingabe, Katastrophen |
| rendering / sound | Verderbtheit sichtbar, Siedlungsleben hörbar (später) |
| tools | Kartenebenen (Fraktionen, Seuchen, Handel), Testmodus ohne GPU |

## Risiken

* **Umfang**: strenger Stufenplan – zuerst Makrosimulation ohne Voxel mit Karte und Testmodus (wie `--weather-test`),
  dann Siedlungen nachziehen, dann NPCs.
* **Persistenz fehlt**: Spielereinfluss bricht die reine Funktion aus Seed und Zeit → Ereignisprotokoll + Speicherstand.
* **Weglaufende Dynamik**: Dämpfer (Überdehnung, Aufstände, Seuchen in großen Reichen) gegen Welteroberung oder
  Aussterben.

## Offene Fragen

* Einzelheiten der Vorgeschichte (Dauer, Leitplanken, was gespeichert wird) – mit dem Nutzer in „Voxel: factions“.
* Erste Auswahl der Völker; Namen und Ausprägungen.
* Wie viele Fraktionen gleichzeitig; Takt und Kosten der Makrosimulation auf dem ganzen Planeten.
* Magiesystem und Technikstufen.
