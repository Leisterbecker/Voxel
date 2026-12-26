# Plan: weitere Tiere der gemäßigten Zone

Stand 2026-12-19. Ergänzt `docs/CREATURES.md` (was es gibt) um das, was kommen soll. Vorhanden: Reh, Rotkehlchen,
Teichfrosch, Eichhörnchen, Waldkauz, Feldgrille, Wildschwein, Rotfuchs (D-C1 … D-C9).

Leitlinien:
* **Jede Art braucht einen Grund im Spiel:** Sie zeigt etwas über den Ort (Wasser, Alter des Waldes, Jahreszeit,
  Nähe des Menschen) oder reagiert auf andere Tiere. Keine reine Kulisse.
* **Ort zuerst:** Wo ein Tier lebt, schläft und brütet, kommt aus der Welt (Worldgen-Flags, POIs, Strukturen,
  Phänologie). Das Tier sucht sich das, es wird nicht nur nach Biom gestreut.
* **Daten statt Code:** Neue Arten sind Einträge in `creatures.json`. Code nur für neue Fähigkeiten, die mehrere
  Arten nutzen (Bau, Schwarm, Schwimmen, Revier).
* **Varianten** wie bisher: Geschlecht, Alter, Größe/Statur, Fellfarbe, Besonderheiten; dazu Jahreszeit
  (Winterfell, Brutkleid), sobald D-W9 die Jahreszeit liefert.

## Neue gemeinsame Fähigkeiten (Reihenfolge = Bedarf)

| Fähigkeit | Wofür | Umfang |
|---|---|---|
| **Heim-Orte** (`Home`-Komponente: Bau, Nest, Höhle, Schlafbaum, Burg, Quartier) | fast alle neuen Arten | Typ, Position, Eingang, Besitzergruppe; Aktionen `toHome`/`inHome` (Tier verschwindet im Bau wie der abgetauchte Frosch). Gefunden über Worldgen (Böschung, Totholz, alte Bäume) oder als eigene kleine Strukturen. |
| **Artübergreifende Warnrufe** (Eingabe `heardAlarm`) | Eichelhäher, Amsel, Krähe, Reh | Ruf mit `alarm`-Stärke und Reichweite; alle Arten mit `listens` hören ihn. Baut auf der Momentaufnahme `neighbors_` (D-C9). |
| **Hassen** (Mobbing) | Krähen, Singvögel gegen Greife/Eulen | Kleine Tiere nähern sich einem ruhenden Räuber und rufen; Räuber weicht aus. Umkehrung von `predator`. |
| **Reviere** | Rothirsch (Brunft), Specht, Rotkehlchen, Dachs | Kreis um das Heim, Eindringlinge gleicher Art werden vertrieben (Drohen, Verfolgen). |
| **Nahrungsorte aus der Welt** | Eichelhäher (Eichen), Bienen (Blüten), Specht (Totholz), Reh (Waldrand) | Abfrage nach Strukturtyp/Material in der Nähe; Phänologie (D-W17) für Blüte, Früchte, Laub. |
| **Schwärme** (Boids, viele Tiere = eine Entität) | Fische, Stare, Fledermäuse, Mücken | Eine Entität hält N leichte Mitglieder; nur sie werden instanziert. Wichtig wegen `MAX_INSTANCES`. |
| **Schwimmer** (neue Fortbewegung) | Fische, Biber, Otter, Ente | Bewegung im Wasserkörper, Tauchen, Auftauchen; Wasserspiegel je Spalte (D27). |
| **Weltveränderung durch Tiere** | Biber (Damm, gefällte Bäume), Maulwurf (Hügel), Wildschwein (Wühlstellen) | Über `World::editSphere`/kleine Stempel; erst nach Persistenz der Edits sinnvoll dauerhaft. |
| **Jahreszeit** | Zugvögel, Brunft, Winterruhe, Fellwechsel | Kalender aus D-W9; Arten haben `season`-Fenster (anwesend, aktiv, brütet). |
| **Reste/Kadaver** (`onCatch`) | Krähen, Fuchs, Bussard | Kleiner Rest am Fangort, zieht Aasfresser an, verschwindet nach Zeit. |

## Arten

Spalten: **Verhalten** · **Ort/Bau** · **Interaktion** · **Varianten** · **Technik** (neu nötig).

### Wald

**Rothirsch** – Rudel (Kahlwildrudel mit Kälbern, Hirsche getrennt), äst in der Dämmerung auf Lichtungen, Brunft im
Herbst: Röhren, Hirsche kämpfen (Geweih), Platzhirsch hält Rudel. *Ort:* Einstand im dichten Wald, Suhlen (wie
Wildschwein), Wechsel zum Wasser (D-G7). *Interaktion:* Wolf und Luchs (Kälber), weicht dem Reh nicht aus, Reh weicht
ihm. *Varianten:* Geweih nach Alter (Spießer, Gabler, Sechser … Zwölfender, ungerade), Rotbraun im Sommer, graubraun
im Winter, Hirschkälber gefleckt. *Technik:* Körperbau „deer“ skaliert, Revier/Brunft, Kampfpose.

**Dachs** – nachtaktiv, gräbt nach Würmern, sehr ortstreu, Familie im Bau, trägt Nestmaterial ein, Latrinen am
Revierrand. *Ort:* **Bau** an Waldhängen/Böschungen (Lehm, Hang, nicht nass – `siteAt`), mehrere Eingänge mit Erdhaufen.
*Interaktion:* Fuchs nutzt verlassene Dachsbaue mit; flieht vor Wolf; ignoriert Rehe. *Varianten:* Größe, Gesichtsstreifen
kräftig/blass, Jungtiere. *Technik:* Heim-Orte (Bau mit Eingängen), neuer Körperbau „badger“ (kurzbeinig, breit).

**Baummarder** – nachtaktiv, klettert gewandt, jagt Eichhörnchen in den Kronen. *Ort:* Baumhöhle, Kobel.
*Interaktion:* **einziger Räuber, der Eichhörnchen auf den Baum folgt** – Kletterer-Jagd (D-C9 erweitert).
*Varianten:* Kehlfleck gelb bis orange, Größe. *Technik:* Jagd für Kletterer, Körperbau „mustelid“.

**Buntspecht** – trommelt im Frühjahr (Revierklang), hackt nach Larven an Totholz, Spechtschmiede (Zapfen in Spalten).
*Ort:* Bruthöhle im Stamm (alter/kranker Baum, Totholz D-G9). *Interaktion:* verlassene Höhlen nutzen Meisen/Kauz;
warnt bei Greifen. *Varianten:* Männchen mit rotem Nackenfleck, Jungvögel rote Kappe. *Technik:* Klettern am Stamm
(Kletterer-Logik ohne Krone), Pose „hacken“, Trommelklang (Bereich Sound).

**Eichelhäher** – „Polizist des Waldes“: lauter Warnruf bei jedem Räuber und beim Spieler, versteckt im Herbst Eicheln
im Boden, holt sie im Winter. *Ort:* Nest in Kronen, Revier um Eichen. *Interaktion:* **Warnruf hören alle Arten**
(Reh sichert, Rotkehlchen flieht); hasst Kauz und Fuchs. *Varianten:* blaue Flügelbinde breit/schmal, Größe.
*Technik:* artübergreifende Warnrufe, Hassen, Nahrungsorte (Eiche).

**Waldmaus / Rötelmaus** – klein, viele, huschen von Deckung zu Deckung, nachts aktiv. *Ort:* Erdlöcher unter
Wurzeln und Totholz. *Interaktion:* **Hauptbeute** für Fuchs (Mäusesprung), Waldkauz, Dachs, Bussard, Marder.
*Varianten:* Rücken rötlich (Rötelmaus) bzw. graubraun, große Ohren/Augen (Waldmaus). *Technik:* kleine Spawn-Ebene wie
Grille, Heim = Loch (verschwinden), Fuchs-`mouse` als Sprung aus dem Stand.

**Wolf** (später, selten) – Rudel mit Rangfolge, weite Wanderungen, heult abends, jagt Rehe/Hirsche gemeinsam
(Treiben, Umstellen). *Ort:* Höhle/Bau in abgelegenem Wald, Rendezvousplätze. *Interaktion:* oberster Räuber; Rehe und
Hirsche fliehen weit; Fuchs meidet ihn; Krähen folgen. *Varianten:* grau bis gelblich, Größe, Welpen. *Technik:*
Gruppenjagd (Rollen), mittlere Simulationsstufe (D10) für Wanderungen.

**Luchs** (später, selten) – Einzelgänger, Ansitzjäger auf Felsen (Großformen D-G10) und Totholz, schleicht Rehe an.
*Varianten:* Fleckung stark/schwach, Pinselohren. *Technik:* Ansitz (Hochpunkt suchen) + Sprint (D-C9).

### Wasser und Ufer

**Biber** – baut Damm und Burg, fällt Weichhölzer am Ufer (Sanduhr-Stümpfe), schwimmt mit Kopf über Wasser, klatscht
bei Gefahr mit der Kelle. *Ort:* langsame Bäche/Teiche (Hydrologie), Burg am Ufer, Damm staut. *Interaktion:* gefällte
Bäume und Stau verändern den Ort, Frösche/Enten profitieren. *Varianten:* Größe, Fell dunkel/rotbraun, Jungtiere.
*Technik:* **Schwimmer**, Weltveränderung (zunächst als vorab generierte Biberspuren über Worldgen, später echte Edits).

**Fischotter** – spielerisch, schnell im Wasser, rutscht Uferböschungen hinab, jagt Fische und Frösche. *Ort:* Bau in
Uferböschung. *Interaktion:* Fische fliehen, Frösche tauchen. *Varianten:* Größe, Kehle hell/dunkel. *Technik:*
Schwimmer + Jagd im Wasser.

**Graureiher** – steht regungslos im Flachwasser, stößt blitzschnell zu, fliegt mit eingezogenem Hals. *Ort:* Ufer,
Kolonie auf hohen Bäumen. *Interaktion:* jagt Frösche/Fische (Ansitz statt Anschleichen). *Varianten:* Jung grau ohne
Schopf, Größe. *Technik:* Ansitz-Jagd, Watvogel (Gehen im Flachwasser), großer Flug.

**Stockente** – Paare und Gruppen, gründelt, schwimmt, fliegt laut auf. *Ort:* Teiche, Seen, Flüsse; Nest im Ufer.
*Interaktion:* Beute für Fuchs/Otter, Küken folgen der Mutter (wie Frischlinge). *Varianten:* Erpel Prachtkleid / im
Sommer schlicht, Weibchen braun, Küken. *Technik:* Schwimmer an der Oberfläche, Wasserstart.

**Fische** (Bachforelle, Rotauge) – Schwärme bzw. Standfische in Strömung, springen nach Insekten. *Ort:* Flüsse (Forelle,
kühl/schnell), Seen (Rotauge). *Interaktion:* Beute für Reiher, Otter; fliehen vor Schatten. *Varianten:* Größe, Tupfen.
*Technik:* **Schwarm** + Schwimmer, Sichtbarkeit unter Wasser (Bereich Rendering prüfen).

**Libellen** – patrouillieren Uferstrecken, sitzen auf Schilf (D-G8 Schilfgürtel). *Technik:* Schwarm/kleine Ebene.

### Offenland und Waldrand

**Feldhase** – Einzelgänger, ruht in der Sasse (flache Mulde im Feld), flüchtet spät und im Zickzack, Hakenschlagen,
„Boxkämpfe“ im Frühjahr. *Ort:* Wiesen, Felder, Waldrand (`edge`, D-G8). *Interaktion:* Beute für Fuchs, Bussard (Junge);
duckt sich statt zu fliehen, bis der Räuber nah ist. *Varianten:* Größe, Fell grau-/rotbraun, Junghasen. *Technik:*
Flucht im Zickzack, „Drücken“ als Alarmreaktion.

**Maulwurf** ✅ (D-C40, Hügel als Requisiten bis zur Persistenz der Edits) – meist unsichtbar, nur **Maulwurfshügel** zeigen ihn, sie wachsen. *Ort:* feuchte Wiesen. *Interaktion:*
selten Beute. *Technik:* Weltveränderung (Hügel), Tier nur beim Aufwerfen kurz sichtbar.

**Mäusebussard** – kreist über offenem Land (Thermik am Tag), sitzt auf Pfählen und Einzelbäumen, stößt auf Mäuse.
*Ort:* Horst am Waldrand. *Interaktion:* wird von Krähen gehasst; Beute: Mäuse, junge Hasen; Rest am Fangort.
*Varianten:* **stark variabel** (fast weiß bis dunkelbraun) – ideal für Varianten. *Technik:* Kreisflug (neuer Flugmodus),
Ansitz auf Hochpunkten, Sturzflug wie Kauz.

**Turmfalke** ✅ (D-C39) – Rüttelflug über Wiesen, nistet an Kirchtürmen/Ruinen (POI). *Varianten:* Männchen grauer Kopf.
*Technik:* Rüttelflug (Schweben auf der Stelle).

**Rabenkrähe** – Gruppen auf Feldern, schlau, misstrauisch gegenüber dem Spieler (merkt sich Nähe), hasst Greife, frisst
Aas und Reste. *Ort:* Schlafplätze in Baumgruppen (abends gemeinsame Flüge). *Interaktion:* Hassen, Aas (`onCatch`-Reste),
folgt Wölfen. *Varianten:* Größe, Glanz. *Technik:* Hassen, Reste, Gruppenschlafplatz.

**Feldlerche** – Singflug hoch über der Wiese, Nest am Boden. *Technik:* senkrechter Steigflug mit Dauergesang.

**Weißstorch** (Dorf) – Nest auf Dächern/Masten im Dorf, schreitet über feuchte Wiesen, klappert. *Interaktion:* Frösche,
Mäuse. *Technik:* Nest auf Gebäuden (Dorf-POI, Bereich worldgen), Zugvogel (Jahreszeit).

### Hochgebirge

**Gämse** ✅ (D-C41) – Rudel an Steilhängen und Felsbändern über der Waldgrenze, Pfiff als Warnruf, Flucht bergauf, ruht auf Felskanzeln.
*Interaktion:* Beute für Wolf und Luchs. *Varianten:* Sommer- und Winterfell, Böcke mit stärker gehakten Krucken. Später: Steinbock.

**Murmeltier** ✅ (D-C42) – Familien am Bau auf Almwiesen, Wache sitzt aufrecht, Warnpfiff, Flucht in den Bau, Winterschlaf.
*Interaktion:* Beute für Fuchs, Wolf, Luchs, Bussard; pfeift auch, wenn Gämsen in der Nähe sind.

### Nacht

**Zwergfledermaus** – ab Dämmerung, Jagdflug um Baumkronen, Laternen (D-R2 Lichtkästen) und über Wasser, Quartier in
Spalten/Dachböden. *Interaktion:* jagt Insektenschwärme. *Technik:* **Schwarm** mit unruhiger Flugbahn, Quartier.

**Igel** – nachtaktiv, schnauft laut, rollt sich bei Gefahr ein, Winterschlaf in Laubhaufen. *Ort:* Gärten, Hecken,
Waldrand, Dorf. *Interaktion:* rollt sich vor Fuchs/Dachs ein (Räuber geben auf). *Varianten:* Größe, Stachelton.
*Technik:* Verteidigungsaktion „einrollen“ statt Flucht, Winterruhe.

**Glühwürmchen** – Juni-Nächte, leuchtende Schwärme an Waldrändern. *Technik:* emissive Instanzen (Bereich Rendering:
zählen sie als Lichtquelle?), Schwarm, Jahreszeit.

### Insekten am Tag

**Honigbiene / Hummel** – fliegen Blüten an (Blumenbüschel D-G4, Phänologie-Blüte D-W17), summen, kehren zum Stock/Nest
zurück. **Zitronenfalter / Tagpfauenauge** – taumelnder Flug, sonnen sich. **Rote Waldameise** – Ameisenhaufen als
Struktur, Straßen. *Technik:* Schwarm/kleine Ebene, Blüten als Nahrungsorte, Ameisenhaufen als Worldgen-Struktur.

### Meer (Wunsch des Nutzers, 22.12.)

Große Tiere des Meeres in realistischen Größen: ✅ Schweinswal (1,6 m), Großer Tümmler (2,8 m), Buckelwal (13,5 m), D-C30; ✅ Blauwal (27 m),
Finnwal (20 m), Pottwal (16 m), Orca (7 m), Riesenhai (9 m), Weißer Hai (5,5 m), Blauhai (3 m), D-C31; ✅ Gemeiner Krake, Riesenkalmar (12 m),
Urhai (16 m), Seeschlange (36 m), D-C32; ✅ Mantarochen (6 m Spannweite, warme Meere), Ohrenqualle, Gelbe Haarqualle, Leuchtqualle, D-C33; ✅ Seehund und Kegelrobbe, D-C34; ✅ Gemeiner Tintenfisch und Kalmar, D-C35. Damit ist die Liste des Nutzers abgearbeitet; als Nächstes (treibende Schwärme), Tintenfische, Kraken am Grund, Riesenkalmar in der Tiefe, dazu Urhaie (Megalodon) und eine riesige
Seeschlange als seltene Fabelwesen der Tiefsee. Seehund und Kegelrobbe an der Küste.

## Leitlinie: jede Art mit Baby und Jungtier

Vorgabe des Nutzers (22.12.): Zu **jedem** Tier gehören eine Baby- und eine Jungversion, mit eigenem Aussehen und passendem
Verhalten (D-C15, `"ages"` in `creatures.json`). Eine neue Art ist erst fertig, wenn alle drei Stufen im Katalog
(`--creature-catalog`) erkennbar sind und im Test bei der Mutter auftauchen.

## Reihenfolge (Vorschlag)

1. ✅ **Phase 1 – mit vorhandener Technik, plus Heim-Orte und Warnrufe** (erledigt 2026-12-19, D-C10 … D-C13; Biber-, Fuchs-
   und Dachsbaue als sichtbare Worldgen-Strukturen und Spechthöhlen stehen noch aus): Feldhase, Waldmaus/Rötelmaus (+ Mäusesprung des
   Fuchses), Dachs mit Bau, Eichelhäher (Warnrufe für alle), Buntspecht, Mäusebussard (Ansitz + Sturzflug).
   Liefert: Heim-Orte, artübergreifende Warnrufe, mehr Beute für D-C9.
2. **Phase 2 – Wasser** (in Arbeit; ✅ Schwimmvögel und Stockente, D-C14; ✅ Graureiher, D-C16;
   ✅ Biber mit Burg und Fraßspuren, D-C17, Damm später; ✅ Fischotter, D-C18): ✅ Fische als Schwarm, Rotauge und Bachforelle, echte Fänge für Otter und Reiher, D-C25.
3. **Phase 3 – soziale Großtiere und Jahreszeit** (✅ Jahreszeit, Winterfell, Rothirsch mit Brunft, D-C19; ✅ Rabenkrähe mit
   Hassen und Resten, Igel mit Einrollen und Winterschlaf, D-C21). ✅ Geweihabwurf und Bast, D-C23; ✅ Zugvögel aus dem Kalender, Kuckuck, D-C24). ✅ Weißstorch (Horst auf dem höchsten Punkt, Thermik, Klappern) und Feldlerche (Singflug, Bodennest), D-C36.
4. **Phase 4 – Nacht und Insekten** (in Arbeit; ✅ Zwergfledermaus und Glühwürmchen als Luftschwärme, D-C26; ✅ Honigbiene und Erdhummel als Blütenbesucher mit Nest, D-C27; ✅ Zitronenfalter und Tagpfauenauge mit Raupen, D-C28; ✅ Rote Waldameise mit Haufen und Straßen, D-C38).
5. **Phase 5 – seltene Großräuber** (✅ Wolf mit Rudeljagd und Luchs mit Ansitz, D-C29): ✅ weite Wanderungen des Wolfs als Rudel-Punkte der mittleren Stufe (D-C37).

## Abhängigkeiten zu anderen Bereichen

* **Rendering:** `MAX_INSTANCES` / `MAX_INSTANCE_MODELS` (seit Dezember je 1024) reichen evtl. nicht für Schwärme
  (Schwarm-Instanzen oder höhere Grenzen); Tönung je Instanz (nasses/schlammiges Fell, Winterfell ohne neue Modelle);
  leuchtende Instanzen (Glühwürmchen); Sichtbarkeit unter Wasser (Fische).
* **Worldgen:** Dachsbaue/Fuchsbaue an Böschungen, Biberburgen und Fraßspuren an Bächen, Spechthöhlen an Totholz,
  Ameisenhaufen, Storchennester im Dorf, Maulwurfshügel – als Flags/POIs, die Tiere finden (wie die Suhlen, D-C8).
* **Sound:** je Art Rufe und Bewegungsklänge (Trommeln, Röhren, Kellenschlag, Schnaufen, Summen). Ereignisnamen kommen
  mit den Arten in `docs/CREATURES.md`.
* **Weather:** Jahreszeit/Kalender (D-W9) und Phänologie (D-W17) als Eingaben `season`, `bloom`, `leaves`.
* **Persistenz der Edits:** dauerhafte Biberdämme/Maulwurfshügel erst danach; bis dahin generierte Spuren.
