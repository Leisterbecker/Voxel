# Echtes Überleben: Wetter, Körper, Versorgung

Stand: 2026-12-26, Auftrag des Nutzers im Wetter-Chat: „Wetter spüren“ als **echtes Überleben mit Gefahr**, „bitte vorbereiten“.
Plan und Aufteilung; die Punkte unter „Entscheidungen des Nutzers“ sind Vorschläge und noch nicht bestätigt.

## Ziel

Das Wetter ist nicht mehr nur Kulisse. Kälte, Nässe, Hitze und Sturm können den Spieler umbringen, und er kann sich mit Können dagegen
schützen: Himmel beobachten, Kleidung wählen, Unterstand suchen, Feuer machen, essen und trinken. Eine Reise in den Norden, auf einen Gipfel oder
durch die Wüste wird zu etwas, das man vorbereitet.

**Leitlinien**
- Gefahr kündigt sich an (Atem, Zittern, Reif am Bildrand, Klang), bevor sie schadet. Kein Tod aus dem Nichts, außer im Eiswasser.
- Im Startgebiet kommt man im Sommer ohne Ausrüstung zurecht. Der erste Winter ist die erste Prüfung.
- Wenige, verständliche Anzeigen; Zahlen nur in der Konsole.
- Gilt nur im Modus Überleben (`player.mode`, D-P6) und ist abschaltbar. Kreativ, Skripte und Szenen bleiben unverändert.

## Was es schon gibt

- **Wetter am Körper** (D-W44, `engine/world/BodyClimate.*`, `game/BodyWeather.cpp`): Lufttemperatur am Ort (Höhe, Höhle, Lavagürtel), Wind und Regen, die
  wirklich ankommen (Dach, Wand, Krone), Sonne oder Schatten, Wassertiefe und -temperatur, Glut in der Nähe. Daraus Körpertemperatur und Nässe
  der Kleidung. **Misst nur**, ändert am Spieler nichts. Konsole: `body`.
- **Spieler**: Modi, Inventar, Schnellleiste, Abbauen, Fähigkeiten durch Tun, Ausdauer beim Klettern.
- **Welt**: Häuser, Höhlen, Ruinen als Unterstand; Tiere, Beeren und Pilze als mögliche Nahrung.

## Was fehlt

| Teil | Bereich | Inhalt |
|---|---|---|
| Lebenspunkte, Tod, Aufwachen | player | Schaden aus vielen Quellen: Kälte, Hitze, Ertrinken, Sturz, Lava, später Tiere |
| Hunger und Durst | player | Zittern kostet Nahrung, Schwitzen Wasser (`shivering()`, `sweating()`) |
| Kleidung | player | Plätze für Kopf, Körper, Füße; Wärme (clo) und Regenschutz je Teil; sichtbar an der Figur |
| Feuer | player + rendering + sound | Lagerfeuer aus Holz: Licht, Rauch, Knistern, Wärme; Regen löscht es |
| Essen finden | player + worldgen + creatures | Beeren, Pilze, Fisch, Wild; Wasser aus Bach und See |
| Folgen im Bild | rendering + weather | Atem, Reif oder Flimmern am Bildrand, Zittern der Hände |
| Folgen im Ton | sound | Zähneklappern, Herzschlag, Keuchen, dumpfes Hören bei Erschöpfung |
| Wind schiebt | weather + player | Gegenwind bremst, Rückenwind hilft, Tornado und Sandsturm werden gefährlich |
| Speichern | main | Ohne Speichern ist ein Tod nach langer Reise bitter; spätestens vor Stufe 3 nötig |

## Schnittstelle

`Game::bodyClimate_` wird je Bild vor den Folgen gerechnet. Der Spieler-Bereich

- **liest** `core()` (°C), `cold()` und `hot()` (0 = wohl, 1 = tödlich), `wetness()`, `shivering()`, `sweating()`, `felt()`, `label()`;
- **gibt hinein** (`BodyClimate::Surroundings`): `clothing` (clo zusätzlich), `waterproof`, `fed`, `watered`;
- **meldet Feuer** über `radiant` (°C): etwa 25 °C in 1,5 m Abstand, 5 °C in 4 m.

Vorschlag für die Folgen, bewusst einfach: Tempo × (1 − 0,45 · max(cold, hot)); Ausdauer × (1 − 0,6 · max(cold, hot)); Schaden erst ab 0,5, dann steigend, sodass
bei 1 nach etwa einer Minute Schluss ist; ab `shivering()` > 0,3 zittern die Hände (Abbauen langsamer).

## Wie es sich spielt (gerechnet, Startkleidung 1 clo, satt)

| Lage | gefühlt | Folge |
|---|---|---|
| Frühling 15 °C, gehen | 20 °C | wohl |
| Regen 10 °C, windig, stehen | 8 °C | nach 2 min unterkühlt, unter einem Dach nicht |
| Winter −8 °C, gehen | −11 °C | friert nicht, solange man satt ist und sich bewegt |
| Winter −8 °C, stehen, hungrig | −14 °C | nach 1 min unterkühlt, nach 6 min tot |
| Gipfel −20 °C im Sturm | −37 °C | nach 1 min unterkühlt, nach 7 min tot; mit Wintermantel (+3 clo) wohl |
| See mit 4 °C, schwimmen | 1 °C | nach 30 s unterkühlt, nach 3 min tot |
| Badlands 38 °C, gehen | 46 °C | wohl, solange es Wasser gibt; ohne nach 1 min überhitzt, nach 4 min Hitzschlag |

Die Zeiten sind echte Minuten; der Körper rechnet zwölfmal so schnell wie in echt (`body.speed`).

## Reihenfolge

1. **Fundament** (player): Lebenspunkte, Tod und Aufwachen, Anzeige. Kälte, Hitze, Ertrinken, Sturz und Lava schaden. *Danach ist das Wetter gefährlich.*
2. **Schutz** (player, rendering, sound): Lagerfeuer, Kleidung mit drei bis vier Teilen. *Danach kann man sich wehren.*
3. **Versorgung** (player, worldgen, creatures): Hunger und Durst, Beeren, Wasser, Fisch und Wild. Speichern spätestens hier.
4. **Gefühl** (rendering, sound, weather): Atem, Bildrand, Klänge, Wind schiebt, Vorzeichen am Himmel.

Stufe 1 und 2 gehören zusammen veröffentlicht: Gefahr ohne Gegenmittel macht keinen Spaß. Bis dahin bleibt Stufe 1 hinter einem Schalter.

**Zu bedenken**: Das Urpaar der Portalschreine führt sofort in den eisigen Norden (`portalschreine.md`). Mit echtem Überleben braucht es dort warme Kleidung am
Startschrein oder einen geschützten, warmen Austritt.

## Entscheidungen des Nutzers (offen, mit Vorschlag)

1. **Tod**: Aufwachen am letzten Feuer oder Bett, die Sachen liegen am Unglücksort und lassen sich holen. *(Vorschlag)* – Andere: alles behalten; oder Spielstand endgültig weg.
2. **Hunger und Durst**: beide, aber langsam (Essen etwa einmal, Trinken zweimal je Spieltag). *(Vorschlag)* – Andere: nur Hunger; oder keins von beiden.
3. **Strenge**: fordernd, aber fair, wie in der Tabelle oben. *(Vorschlag)* – Andere: milder (halbes Tempo); oder hart.
