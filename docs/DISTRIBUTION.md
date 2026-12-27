# Verbreitung der Völker und passende Landschaften (Bereich factions)

> **Status (Nutzer 2026-12-27): Konzept, noch nicht zur Umsetzung freigegeben.** worldgen, caves und underwater fangen
> damit erst an, wenn die Planung von factions steht (Verbreitung, Vorgeschichte, Siedlungen im Detail).

Entwurf 2026-12-27, noch abzustimmen. Zugehörig zu `docs/FACTIONS.md` (Katalog) und `docs/SETTLEMENTS.md`
(Hauptstätten). **Keine festen Gebiete**, solange der Weltaufbau umgebaut wird: Verbreitung wird hier als Regel
beschrieben (wo ein Volk leben kann, wie dicht, in welchem Muster), aus der die Simulation später Gebiete macht.

## Grundsätze

* **Lebensraum** = Bedingungen aus der vorhandenen Welt: Klima der Planetenkarte (D-G20), Landschaftsraum (D-G23),
  Gestein (D-G32), Küste (D-G34), Gewässer (D-G27, D-G47), Untergrundbiom und Tiefe (D-H2, D-H8).
* **Kernraum und Rand**: Jedes Volk hat Räume, in denen es zu Hause ist, und Ränder, in die es ausgreift. Wo sich Ränder
  überlagern, entstehen Grenzmarken, Mischorte, Konflikte.
* **Spärliche Gegenwart**: Auch im Kernraum ist das meiste Land leer oder verfallen. Ruinen früherer Orte liegen weit
  über die heutige Verbreitung hinaus (D-G35) – die Völker waren früher größer.
* **Siedlungsstufen** je Volk: Hauptstätte (eine) → Städte → Dörfer → Weiler und Einzelhöfe → Lager und Posten.
  Nicht jedes Volk hat jede Stufe.
* **Kulturlandschaft**: Wo ein Volk lebt, verändert es das Land (Felder, Weiden, Rodungen, Terrassen, Wege). Das ist
  keine eigene Biomart, sondern eine Schicht über den Biomen, die mit dem Abstand zum Ort abnimmt.

### Dichtestufen

| Stufe | Bedeutung (Richtwert im Kernraum) |
|---|---|
| dicht | ein Dorf je 5–10 km, Weiler und Höfe dazwischen, Wege verbunden |
| mittel | ein Ort je 10–20 km, dazwischen Wildnis |
| dünn | ein Ort je 20–50 km, oft nur Lager oder Weiler |
| selten | einige Orte je Landschaftsraum, viele Räume ohne |
| einzeln | wenige Orte auf der ganzen Welt |

## Menschen

| Volk | Kernraum | Muster, Dichte | Orte neben der Hauptstätte | Kulturlandschaft |
|---|---|---|---|---|
| Seyrin | gemäßigte bis kühle Küsten, Inseln, Archipele | Perlenkette an Küsten, dünn; einige große Hafenstädte | Hafenstädte, Fischerdörfer, Leuchttürme, Werften, Handelsposten an fremden Küsten | Salzgärten, Seezeichen, Fischreusen |
| Haldinger | gemäßigtes Kernland: Feldflur, Laubwald, Flusstäler | zusammenhängend, dicht im Kern, mittel am Rand | Burgen, Städte, Dörfer, Mühlen, Tavernen, Klöster | Streifenfelder, Hecken, Mühlteiche, Hohlwege, Wegkreuze |
| Brennoren | Hügelland und Wälder des Kernlands | in Taschen zwischen den Haldingern, mittel | Ringwälle, Weiler, Einzelhöfe, Hügelgräber | Waldweiden, Lesesteinmauern, Steinkreise, heilige Haine |
| Ruvaner | Flusstäler und Ebenen an großen Strömen | linear entlang der Flüsse, dicht am Fluss | Brückenstädte, Märkte, Flusshäfen, Zollstellen | Uferwege, Treidelpfade, Schiffmühlen, Weidenkopfbäume |
| Teyren | Heide, offene Ebenen am Steppenrand | breites Grenzband, dünn | Grenzburgen, Gutshöfe, Gestüte, Wachtürme | Koppeln, Weidezäune, Heideflächen, Grenzsteine |
| Azhur | Wüste, Steppe | Netz aus Wegen zwischen Wasserstellen, dünn | Zeltlager (wandern), Wasserstellen, Karawansereien | Karawanenwege, Wegsteine, Brunnen |
| Tamareth | Oasen der Wüste | Punkte, selten | Oasenstädte, Zisternendörfer | Palmengärten, Qanate, Bewässerungsterrassen |
| Halyten | Badlands, Schluchten, Salzpfannen | Punkte, selten | Felsdörfer, Salzwerke, Minen | Salzgärten, Felstreppen, Zisternen |
| Kaerlen | Tundra und Taigarand | wandernd: Sommerweiden, Winterlager, dünn | Winterlager mit Höhlen, Sommerlager | Weidepfade, Totempfähle, Steinmänner |
| Nauri | Eisküsten | Küstenpunkte, dünn | Grassodendörfer, Jagdlager auf dem Eis | Trockengestelle, Steinmänner, Fleischkeller |
| Skarren | Fjorde, kalte Bergtäler | in Fjordenden, mittel | Langhausdörfer, Höfe, Thingplätze, Wachposten | Bergweiden, Grabhügel, Runensteine, Bootshäuser |
| Saruwen | Deltas, Savanne, Regenwaldrand der warmen Zone | an Wasserläufen, mittel | Pfahldörfer, schwimmende Dörfer, Tempel | Tempellandschaft (neu, siehe unten), Floßgärten |
| Aldren | Hochgebirge | an Pässen und in Hochtälern, dünn | Klöster, Hospize, Almdörfer, Passhütten | Terrassen, Almen, Saumpfade, Steinbrücken |
| Hollen | tiefes Pilzbiom unter Tage, Rand des Schlunds | Enklaven, selten | Myzelstadt, kleine Enklaven, Tavernen an Tiefenwegen | Pilzgärten, Laternenwege |

**Gruppen ohne Gebiet** (Piraten, Banditen, Händler …) entstehen in der Simulation an Seewegen, Handelswegen und in
zerfallenen Gebieten (`docs/FACTIONS.md`).

## Zwerge

| Volk | Kernraum | Muster, Dichte | Orte neben der Hauptstätte |
|---|---|---|---|
| Torvarn | Hochgebirge mit Erz | Bergstädte in Gebirgszügen, selten; Handelsorte am Bergfuß | Bergfesten, Minen, Grenzhallen, Rasthallen an Tiefenwegen |
| Orlen | Vorgebirge, Hügelland; bei Menschen | verstreut, dünn | Hügeldörfer, Viertel in Menschenstädten, Brauereien |
| Vaskar | Lavagürtel, Tiefe | in Tiefe, selten | Schmelzwerke, Kristallminen, Außenposten an kalten Fenstern |
| Aurdun | Innere Welt (`docs/ideas/unterwelt.md`) | einzeln (versiegelt) | Ruinen und Standbilder überall oben (früher weit verbreitet) |
| Morrdan | – (ausgelöscht) | Spuren weltweit, große Ruinen selten | Ruinenhallen, Maschinenreste |

## Große Völker

| Volk | Kernraum | Muster, Dichte | Orte neben der Hauptstätte |
|---|---|---|---|
| Vyrden | Urwälder, alte Laub- und Nadelwälder, Taiga | in den größten Wäldern, selten | Hainsiedlungen, Baumhallen, Wächterbäume |
| Nereth | warme Riffe, Küstenmeer, Tiefsee | weit verteilt unter Wasser, dünn | Riffdörfer, Grotten, Wachposten an Wracks |
| Kessari | Moore, Monsunküsten, Mangroven, Regenwald | regional, mittel | Hügeldörfer, Brutstätten, Fischwehre |
| Kyrrha | Klippen, Felsnadeln, Steilküsten, Hochgebirge | Punkte, selten | Horste |
| Thursen | Hochgebirge, Eis | einzeln | einzelne Steinhallen |
| Hurnen | Steppe, Heide | wandernd, dünn | Zeltlager, Steinkreise, Viehpferche |
| Ignarr | Lavagürtel | einzeln | Hallen an Lavaseen |

## Unter der Erde und im Wasser

| Volk | Kernraum | Muster, Dichte |
|---|---|---|
| Sirrith | Kristallhallen, Kristalldornen der Schlünde | selten |
| Olmar | Seegrotten, Untergrundseen und -flüsse | an Wasser unter Tage, dünn |
| Talpen | weicher Lehm unter Wiesen und Feldern | unter fruchtbarem Flachland, dünn; berühren Haldinger und Brennoren |
| Umbren | Grund der Schlünde, Rand des Abgrunds | einzeln |
| Vhoss | Tiefsee, Schlotfelder | einzeln |
| Nöcken | Flüsse, Mühlteiche, Wasserfälle | einzeln je Gewässer, weit verstreut |
| Karkinen | Watt, Gezeitenküsten, Wrackfelder | Küstenpunkte, dünn |
| Selkhar | kalte Küsten, Eisränder | selten, neben den Nauri |

## Übrige

| Volk | Kernraum | Muster, Dichte | Orte |
|---|---|---|---|
| Orks | raues Hügel- und Bergland, Wälder am Rand der Kernlande | regional stark, mittel | Ork-Stadt, Palisadendörfer, Kriegslager, Tempel |
| Goblins | Höhlen fast überall, vor allem Karst und Bergland | weit verbreitet, viele kleine Baue | Höhlenbaue, Lager, Viertel bei Orks |
| Kobolde | in Hinterlassenschaften anderer | einzeln, weit verbreitet | verlassene Häuser, Mühlen, Stollen |
| Rattenvolk | unter der Erde, unter Ruinen | verstreut | großes Nest, kleine Nester |
| Trolle | tiefe Wälder, Gebirge, Brücken | einzeln | Lieblingsorte |
| Pilzwesen | Pilzhallen | regional unter Tage | Myzelherz, Pilzhallen |

## Landschaften der Völker (Entwurf)

Drei Arten: **Kulturlandschaften** entstehen um Siedlungen (Schicht über den Biomen). **Fantasy-Biome** sind
magische oder fremde Natur, die zu einem Volk gehört. **Vorhandene Biome** genügen vielen Völkern. Neue Biome bekommen
von Anfang an Kleinstellen (D-G44). Bau nur mit worldgen, caves oder underwater.

### Kulturlandschaften (neu, Schicht um Orte)

| Name | Volk | Bild |
|---|---|---|
| Altes Kulturland | Haldinger, Ruvaner | Streifenfelder, Hecken, Obstwiesen, Mühlteiche, Kopfweiden; verwildert, wo Orte verlassen sind |
| Mark | Teyren | Koppeln und Heide, Grenzsteine, Wachtürme, Feldwege |
| Tempeldelta | Saruwen | Stufentempel auf Inseln, Statuen im Wasser, Dämme mit Prozessionswegen, Floßgärten |
| Bergterrassen | Aldren | Terrassen an steilen Hängen, Almen, Saumpfade, Gebetsfahnen an Pässen |
| Ödmark der Orks | Orks | gerodete, abgeweidete Hänge, Brandflächen, Pfahlreihen mit Trophäen, Steinsetzungen |
| Oasengärten | Tamareth | Palmenhaine, Kanäle, Gärten unter Schatten |

### Fantasy-Biome (neu)

| Name | Volk | Wo | Bild |
|---|---|---|---|
| Hainwald | Vyrden | Kern großer Urwälder | gepflegter Urwald: Lichtungen mit Ringen aus Pilzen, Baumgeister in Uraltbäumen, Leuchtblüten nachts, kaum Unterholz an den Wegen |
| Wispernebelwald | Moosleute, Vyrden-Rand | feuchte alte Wälder | dichte Bartflechten (D-H12), dauerhafter Bodennebel, winzige Lichter |
| Irrlichtmoor | Irrlichter, Unkenvolk | Moore (D-G48) | schwankender Boden, schwebende Lichter, versunkene Pfade aus Bohlen |
| Brutmoor | Kessari | warme Sümpfe | dampfende Tümpel an heißen Quellen, Bruthügel, Schilf |
| Trollwald | Trolle | Bergwälder | riesige Findlinge mit Moos, Riesenfarne, umgestürzte Stämme wie Brücken |
| Megalithfeld | Thursen | Hochgebirge, Gletschervorfeld | Reihen und Kreise riesiger Steine, Spuren von Riesen |
| Hornsteppe | Hurnen | Steppe | Steinkreise, Schädelsteine, Grabhügel, Wildpferde |
| Nebelaue | Nöcken | Flussauen, Mühlteiche | morgens dichter Nebel über dem Wasser, Weidenkopfbäume, Seerosen |
| Wrackwatt | Karkinen | Watt, Gezeitenküsten | Wrackteile im Schlick, Rippenfelder, Haufen von Fundstücken |
| Lichtriff | Nereth | warme Riffe | Riff mit leuchtenden Korallen und Kristallen, um die Riffstadt dichter |
| Pilzurwald | Hollen, Pilzwesen | tiefe Hallen | Riesenpilze wie Bäume, Sporenluft, warmes Licht |
| Kristallhallen | Sirrith | Tiefe, Schlünde | wachsende Kristalle in allen Farben, die klingen |
| Grabland | Talpen | unter fruchtbarer Ebene | oben Wiesen mit großen Erdhügeln, unten Tunnelnetz |
| Horstklippen | Kyrrha | Steilküsten, Felsnadeln | Nester, Federn, Kot, Windspiele |

### Zurückgestellt (mit den Verderbten und der Vorgeschichte)

Verderbte Landstriche um die Turmstädte, das Schlachtfeld der Entscheidungsschlacht (Echos, Wiedergänger, Fundorte des
Magieminerals), elementare Regionen (Feuer, Eis, Blitz), Seuchenland des Rattenvolks, Innere Welt
(`docs/ideas/unterwelt.md`).

## Stärke in der Gegenwart (abgestimmt 2026-12-27)

Leitgedanke: Der Krieg traf die Bündnisseite und die Nachbarn der Turmmagier am härtesten; wer abseits lebte, ist heute
vergleichsweise stark; in die Lücken drängen Orks, Goblins und Rattenvolk.

| Stufe | Völker | Trend |
|---|---|---|
| zahlreich | Seyrin, Orks, Goblins, Ruvaner, Torvarn | Orks, Goblins, Seyrin wachsen; Ruvaner bauen wieder auf; Torvarn erholen sich langsam |
| mittel | Haldinger (Hauptlast des Krieges), Brennoren, Azhur, Skarren, Saruwen, Kessari, Hurnen, Teyren, Hollen | Hurnen, Hollen wachsen; Haldinger, Teyren schrumpfen |
| klein | Tamareth, Halyten, Kaerlen, Nauri, Aldren, Orlen, Vaskar, Vyrden, Nereth, Kyrrha, Talpen, Olmar, Karkinen, Rattenvolk, kleine Pilzwesen | Rattenvolk wächst; Vyrden, Tamareth, Vaskar schrumpfen (Vaskar kippen zur Verderbnis) |
| sehr wenige | Thursen, Ignarr, Sirrith, Vhoss, Selkhar, Umbren, Aurdun, Trolle, Kobolde, große Pilzwesen | Thursen sterben aus |

## Nachbarschaften (abgestimmt 2026-12-27)

Beziehungen gelten je Fraktion; hier die Neigung des Volkes.

* **Pflichtnachbarn**: Kernlande Haldinger–Brennoren–Ruvaner–Orlen (Talpen darunter); Teyren zwischen Haldingern und der
  Steppe (Hurnen, Azhur); Torvarn neben Aldren, Skarren, Haldingern; Wüste Tamareth–Azhur–Halyten; Deltas Saruwen–Kessari;
  Eisküste Nauri–Selkhar; Tiefe Hollen–Torvarn (Tiefenwege), Vaskar–Ignarr; Seyrin-Häfen an fast allen Küsten; Orks am Rand
  der Kernlande mit Goblins ringsum; Vyrden-Wälder an Rodungsland von Haldingern oder Orks.
* **Bündnisse**: Haldinger–Torvarn–Aldren (alte Bündnisseite), Ruvaner–Orlen, Hollen–Torvarn, Saruwen–Kessari, Nauri–Selkhar,
  Orks–Teil der Goblins, Vyrden–Baumgeister–Moosleute.
* **Konflikte**: Teyren–Hurnen (Steppengrenze), Haldinger–Orks, Vyrden–Orks (Rodung), Torvarn–Goblins (Stollen),
  Nereth–Seyrin (Seewege, Wracks), Aldren–Kyrrha (Pässe), Talpen–Bauern und Zwerge, Vaskar–Ignarr, Tamareth (alter Verdacht).
* **Abstände**: Hauptstätten verschiedener Völker ≥ ≈ 150 km auseinander (Ausnahmen: Myzelherz bei der Myzelstadt,
  Goblinviertel in der Ork-Stadt); Ork-Stadt ≥ ≈ 300 km von Haldenburg (Grenzland dazwischen).
* **Startgegend**: gemäßigter Wald nahe dem Meer, im Grenzbereich von Haldingern, Brennoren und Seyrin.

## Offen

* Nachbarschaften: welche Völker aneinandergrenzen müssen oder nie dürfen.
* Rangfolge: Welche Völker sind heute zahlreich, welche geschrumpft (Folge des Krieges)?
* Wie viele Orte je Stufe auf dem Planeten (Speicher und Simulation).
