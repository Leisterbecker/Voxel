# Portalschreine

Stand: 2026-12-22, mit dem Nutzer in der Sitzung „Voxel: ideas“ abgestimmt (Anstoß über „Voxel: main“).
Spezifikation, kein Bauplan: Planung und Umsetzung machen die Bereichs-Sitzungen.

## Ziel

Wenige, alte Portalschreine verbinden ferne Orte des Planeten (`planet-klima.md`: ≈ 5.000 km Umfang, Äquator → Pol
zu Fuß ≈ 40 h). Sie machen die Klimazonen erreichbar, ohne die Größe der Welt zu entwerten: Die erste Reise in eine
Region bleibt eine Reise über Land, danach wird sie zur Abkürzung.

## Verhalten

### Netz

* **Dichte**: ein Schrein je 100–300 km, plus feste Schlüsselorte. Deterministisch aus dem Seed platziert, auch in
  Höhlen und unter Wasser.
* **Urpaar Start ↔ Norden**: garantiert ein Schrein nahe dem Start. Dort (am oder nahe beim Schrein) liegt der Stein,
  der in den eisigen Norden führt. Das Urpaar funktioniert **sofort**.
* **Kette**: Im Norden liegt nahe dem Schrein der Stein für den Süden; allgemein findet man in einer Region die Steine,
  die in andere Regionen führen. Der Fundort darf mit Bauweise/Material andeuten, wohin der Stein führt.
* **Sockel**: Jeder Schrein hat eine feste Verbindung (Urpaar oder eigene) und 1–3 Sockel für weitere Ziele. Die
  Sockel sind knapp → der Spieler entscheidet, welche Ziele er einsetzt.
* **Portalsteine**: Jeder Stein gehört zu genau einem Zielschrein. Einsetzen und Entnehmen jederzeit (Inventar).
  Ein Stein zeigt (Leuchten/Summen) stärker in Richtung seines Schreins → Kompass für die erste Reise.
* **Erst besuchen**: Außer dem Urpaar funktioniert eine Verbindung erst, wenn der Zielschrein einmal zu Fuß erreicht
  („erweckt“) wurde. Stein im Sockel + Ziel besucht = Verbindung offen.
* **Beidseitig**: Eine offene Verbindung trägt in beide Richtungen (kein Stranden).
* **Keine Kosten, keine Abklingzeit.** Die Grenze setzen Sockel und Besuchspflicht.
* **Mitreisende**: Tiere und später NPCs in Reichweite reisen mit (z. B. folgende Tiere).

### Woher die Steine kommen

* **Fundorte**: Ruinen, Höhlen, Schatzräume, Findlinge – in der Region, die zur Kette passt (siehe oben).
* **Später Händler** (Tausch; Makrowelt/NPCs).
* **Keine Herstellung.**

### Schreine unter Wasser und in Höhlen

* Unter Wasser: sichtbar, aber erst mit einer späteren Fähigkeit erreichbar (Tauchen, Wasseratmung) – bewusst eine
  spätere Belohnung.
* Austritt immer frei: Schutzzone um den Schrein oder garantierter Austrittspunkt, auch wenn Edits oder Einstürze
  den Weg verschütten.

### Interaktion und Oberfläche

* Allgemeine Schnittstelle für **benutzbare Objekte** (Reichweite, Hervorhebung beim Anschauen, Aktion beim Benutzen,
  Taste `interact`) – nicht nur für Portale, später Türen, Truhen, NPCs. Der Schrein ist der erste Anwendungsfall.
* Schrein benutzen → Auswahl der Ziele (Rad oder Liste) mit Namen und Zustand (offen / Stein fehlt / nicht besucht);
  Steine einsetzen und entnehmen (Inventar); hindurchgehen.

### Portalblick und Übergang

* **Variante C** (vorgeschlagen): Durch die Portalfläche sieht man das Ziel **live**, aber nur aus den groben
  Ebenen (z. B. ≥ 0,8 m) in kleinem Budget und geringer Auflösung; ein Warp-/Verschwimm-Effekt verdeckt die grobe
  Detailstufe. Beim Durchschreiten ist das Ziel grob geladen und schärft sich nach (wie beim Streaming, D20).
  Verworfen: Momentaufnahme (am Ziel andere Tageszeit/Wetter, veraltet sofort); volle zweite Clipmap (≈ 1,2 GB).
* Einschätzung rendering (2026-12-22, aus dem Code, nicht gemessen): machbar, mittlerer bis großer Umbau in 2 PRs –
  (1) zweite kleine World/GpuWorld ab Ebene 3 mit eigenem Descriptor-Set und kleinem Portal-Durchgang (¼ Auflösung,
  Himmel/Sonne/Nebel des Zielorts, ohne indirektes Licht), (2) Warp, Übergang, Reif/Partikel. Speicher 64–128 MB, zu
  messen. Knackpunkte: World, Streaming und Wetter-Uniforms kennen heute nur einen Ort; Laden am Ziel konkurriert mit
  dem normalen Streaming → **nur ein aktives Portal gleichzeitig**. Rückfall/Vorstufe: Fernfeld-Höhenfeld des Ziels
  (viel kleiner, zeigt aber nur Gelände, keine Bäume/Orte, nichts unter Tage).
* **Reihenfolge (Entscheidung des Nutzers)**: zuerst die **Fernfeld-Vorstufe** (Gelände des Ziels aus dem Fernfeld-
  Höhenfeld hinter dem Warp-Effekt); in Höhlen und unter Wasser bis dahin nur Warp mit Lichtschimmer. Danach die
  Live-Ansicht (Variante C), wenn Interaktion und Teleport stehen. Stand: Fernfeld-Vorstufe und Warp sind umgesetzt (D-R24), Reif und Schneetreiben an kalten Zielen auch (D-R25),
  ebenso die Live-Ansicht als fester Ausschnitt aus Voxeln statt einer zweiten Welt (D-R26).
* **Übergang**: kurzer Warp-Blitz verdeckt das Neuaufsetzen (Render-Ursprung, TAA-Verlauf, Lichtakkumulation,
  Wetter am Ort).
* **Durchlässig**: Ein offenes Portal tauscht etwas Luft und Klang aus – Schnee und Kälte wehen aus dem Norden durch,
  Reif am Rahmen, Geräusche des Ziels.

## Betroffene Bereiche

| Bereich | Teil |
|---|---|
| worldgen | Platzierung (Dichte, Urpaar nahe Start, Schlüsselorte), Schreinmodelle, Fundorte der Steine an der Oberfläche |
| caves | Schreine und Fundorte im Untergrund |
| player | Schnittstelle benutzbare Objekte, Taste `interact`, Inventar (Steine), Auswahlmenü, Teleport des Spielers |
| rendering | Portalblick (Variante C), Warp-Effekt, Übergang, Reif/Partikel am Rahmen |
| weather | Wetter am Zielort nach dem Sprung; Luft/Schnee durch das Portal |
| sound | Summen des Schreins und der Steine, Übergang, Klang des Ziels durch das Portal |
| creatures | Mitreisen von Tieren in Reichweite |
| tools | bekannte/erweckte Schreine auf der Karte, Debug-Befehle (Schrein suchen, Verbindung öffnen) |

Abhängigkeit: Lage von „Start“ und „Norden“ folgt aus der Planetenkarte (`planet-klima.md`); bis dahin ein Platzhalter.

## Offene Fragen

* Lore: Wer hat die Schreine gebaut, warum sind sie verlassen?
* Persistenz: Erweckte Schreine, eingesetzte Steine und Inventar müssen gespeichert werden (Speicherstände fehlen noch).
* Händler und Makrowelt: wie das Netz in Handelsrouten und Siedlungen eingeht.
