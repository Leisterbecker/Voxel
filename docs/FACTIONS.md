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

### Völker und Fraktionen

Qualitativer Katalog in eigenem Abschnitt unten. **Keine Zuordnung zu Gebieten**, solange der Weltaufbau umgebaut wird.

### Simulation

* Ganze Welt, aber gestuft: räumlich Gebiete (~80) → Landschaftsräume (D-G23) → Siedlungsplätze; zeitlich grob für alte
  Epochen, fein zur Gegenwart hin. Details werden deterministisch **nachsimuliert** (Startkontinent beim Erstellen der
  Welt, sonst beim Annähern). Regel: Nachsimulieren fügt nur Einzelheiten hinzu und widerspricht nie der groben Rechnung.

### Verteilung und Siedlungen (Abstimmung ab 2026-12-27, Sitzung 2)

* **Start** (Nutzer): nicht mehr Mühlbach, sondern in gemäßigter Zone an einem Lagerfeuer am oder im Wald. Mühlbach ist
  nur ein Platzhalterdorf und spielt keine Rolle. Entfernungen vom Start zu Siedlungen sind egal; nur das **Meer** soll
  vom Start gut erreichbar sein. Startwahl ist Sache von worldgen (D-G29) – Abstimmung nötig.
* Die bisherigen Annahmen (nur ein Dorf, eine intakte Burg, eine wieder aufgebaute Stadt, Lage der Turmstädte) sind
  vorerst zurückgestellt.

#### Hauptstätten je Volk (Vorschlag 2026-12-27, noch nicht abgestimmt)

Je Volk ein fester Ort, der in jeder Welt existiert (Namen Platzhalter). Lage = Bedingung, die die Platzierung sucht;
Verweise auf vorhandene Weltgenerierung. Nomaden haben einen Versammlungsort statt einer Stadt; manche Völker haben keine.

| Volk | Hauptstätte | Form | Lage (Bedingung) | Heute |
|---|---|---|---|---|
| Seyrin | Serhaven | größte Hafenstadt, Werften, Leuchtturm, Flotte | geschützte Bucht oder Landzunge, gemäßigt bis kühl, tiefes Wasser vor der Küste (D-G34) | bewohnt, größte Stadt der Gegenwart |
| Haldinger | Haldenburg | Burgstadt auf einer Kuppe, Ahnendom, Mauerring | Kernlande, Feldflur/Laubwald, Kuppe über einem Flusstal | bewohnt, geschrumpft, Unterstadt halb verlassen |
| Brennoren | Dun Corrach | großer Ringwall mit Thingplatz und Steinkreis, Weiler ringsum | Buchen-Hügelland, bewaldete Kuppe (D-G23) | Versammlungsort, zu Festen voll |
| Ruvaner | Ruvenbrück | Brückenstadt mit Markt, Zunfthäusern, Flusshafen | großer Strom (D-G47), ebene Aue | teils wieder aufgebaut, alte Brücke halb eingestürzt |
| Teyren | Hohenmark | Grenzburg mit Gestüt, Turnierplatz, Wachtürme | Heide am Übergang zur Steppe | bewohnt, Grenzposten |
| Azhur | Brunnen der Sieben Wege | Wasserstelle mit Zeltmarkt, Gräber der Ahnen | Steppe/Wüste, Kreuzung von Karawanenwegen | zu bestimmten Jahreszeiten Versammlung |
| Tamareth | Tamar | Oasenstadt, Zisternen, Bibliothek der Schriftenhüter, Gärten | größte Oase (D-G42) | bewohnt, abgeschottet |
| Halyten | Halyt-Ksar | Felsenstadt in einer Schluchtwand über einer Salzpfanne | Badlands/Felsschlucht an Salzpfanne (D-G49) | bewohnt |
| Kaerlen | Winterlager am Weißen Tal | Jurtenstadt, Totempfähle, Pferche | geschütztes Tal am Taigarand (D-G45) | im Winter voll, im Sommer fast leer |
| Nauri | Walknochenhalle | größtes Grassodendorf, Versammlungshaus aus Walknochen | Eisküste, Meereis im Winter (D-W45) | bewohnt |
| Skarren | Skarnfjord | Langhausstadt am Fjordende, Thingplatz, Bootshäuser, Schmieden | Fjordküste (D-G38) | bewohnt |
| Saruwen | Pfahlstadt im Delta | Pfahlhäuser und Stege zwischen Tempelruinen der Schreinbauer | Flussdelta der warmen Zone (D-G47) | bewohnt |
| Aldren | Passkloster | Bergkloster mit Hospiz und Terrassen | höchster begangener Pass im Hochgebirge | bewohnt |
| Hollen | Myzelstadt | Höhlenstadt in einer großen Halle, Pilzterrassen | große Raumform in mittlerer Tiefe (D-H6); zweite Enklave am Schlund (D-H11) | bewohnt, verschlossen |
| Torvarn | Torvarnheim | große Halle im Berg, Tor am Bergfuß mit Handelsort | Hochgebirge mit reichen Erzen (D-H25) | bewohnt, Teile nach dem Krieg verlassen |
| Orlen | Kesselhügel | Hügelstadt, Häuser in den Hang, Brauereien, Werkstätten | Vorgebirge, Hügelland | bewohnt; dazu Viertel in Ruvenbrück |
| Vaskar | Tiefenfeste | Festung am Lavagürtel, Kristallminen des Magieminerals | Lavagürtel (D-H9) | bewohnt, abgeschottet |
| Aurdun | Versiegelte Feste | Halle hinter einem Schreinbauer-Siegel, Standbilder am Eingang | tief unter einem großen Berg | verborgen, Fund |
| Morrdan | Große Werkhalle | Ruinenhalle mit Werkstätten | Gebirge, unter Tage | Ruine mit laufenden Konstrukten |
| Vyrden | Baumhalle | Halle in und unter einem Uraltbaum, Hainsiedlung | größter Urwald (D-G31) | bewohnt, verborgen |
| Nereth | Riffstadt | Stadt im Riff um einen versunkenen Schrein | Barriereriff im warmen Meer (D-U16, D-U9) | bewohnt |
| Kessari | Brutstätte | Hügeldorf um warme Brutteiche | Mangroven, Monsunsumpf (D-G47, D-W30) | bewohnt |
| Kyrrha | Horststadt | Horste und Felsräume in der Senkrechten | Felsnadeln an einer Steilküste (D-G34) | bewohnt |
| Thursen | Riesenhalle | Halle aus Megalithen | Hochgebirge am Gletscher (D-G45) | wenige Bewohner |
| Hurnen | Hornkreis | Steinkreis mit Viehpferchen, großes Zeltlager zur Versammlung | weite Steppe | Versammlungsort |
| Ignarr | Glutsee-Halle | Hallen am Ufer eines Lavasees | Lavagürtel mit flüssiger Lava (D-H10) | bewohnt |
| Sirrith | Singende Halle | Kristalldom | größte Kristallkammer (D-H5) | bewohnt |
| Olmar | Seestadt der Tiefe | Stege und Grotten | größter Untergrundsee (D-H14) | bewohnt |
| Talpen | Großbau | zentrale Kammer eines Tunnelnetzes | weicher Lehm unter fruchtbarer Ebene | bewohnt |
| Umbren | – (Gerücht) | unbekannt | am Grund des Schlunds bei den Titanengerippen | Rätsel |
| Vhoss | Leuchtgarten | Siedlung um Schlote | Schlotfeld der Tiefsee (D-U10) | bewohnt |
| Karkinen | Wrackstadt | Bauten aus gestrandeten Schiffen | Watt oder Wrackfeld (D-G34, D-U6) | bewohnt |
| Selkhar | Robbengrotte | Seegrotte mit Liegeplätzen | kalte Küste nahe den Nauri (D-H23) | bewohnt |
| Nöcken | – | keine; ortsgebunden | – | – |
| Orks | Tempelstadt | Palisadenstadt mit Tempel auf Ruinen | altes Schlachtfeld | bewohnt, größte Ork-Siedlung |
| Goblins | Gewimmel | großer Höhlenbau | Karst (D-G32) | bewohnt; dazu ein Viertel der Tempelstadt |
| Kobolde | – | keine | – | – |
| Rattenvolk | Rattennest | übernommenes großes Bergwerk | Bergwerk (D-H15) oder Katakomben (D-H21) | bewohnt |
| Trolle | – | keine | – | – |
| Pilzwesen | Myzelherz | Pilzhalle mit dem ältesten großen Pilzwesen | große Pilzhalle, nahe der Myzelstadt der Hollen | bewohnt |
| Schreinbauer | Urschrein | Ruinenstätte am Urpaar der Schreine | Urpaar (D-G39) | Ruine |
| Turmmagier | Turmstädte | – | zurückgestellt | – |

## Katalog der Völker und Fraktionen (qualitativ)

Fest vom Nutzer: welche Völker es gibt. Beschreibung und Lebensraum sind **Entwurf** (mit „Vorschlag“ markiert, was nicht
vom Nutzer stammt) und werden gemeinsam ausgearbeitet. Lebensraum = Klima und Lage (Oberfläche, Untergrund, Meer),
keine konkreten Orte.

### Vergangene Kulturen (nur Ruinen und Lore)

| Kultur | Beschreibung | Lebensraum |
|---|---|---|
| Schreinbauer | Uralte Hochkultur; Portalschreine, Relikte, Stätten. Verschwunden. | überall, auch in Höhlen und unter Wasser (Schreine) |
| Turmmagier | Ausbeuter der Schreinbauer-Relikte; Magie, Alchemie, dunkle Magie, wollen das Göttliche an sich reißen; Turmstädte, Akademien, unterirdische Versuchsanlagen. Im großen Krieg fast ausgelöscht. | Turmstädte in heute magiegetränkter Region |

### Gliederung

* **Volk**: Kultur (Aussehen, Bauweise, Sprache und Namen, Glaube, Lebensweise).
* **Fraktion**: politische Einheit mit Gebiet und Diplomatie; ein Volk hat eine oder mehrere. Bündnisse gelten je Fraktion.
* **Gruppe**: ohne eigenes Gebiet, entsteht und vergeht in der Simulation (Meso-Schicht): Piraten, Banditen,
  Wegelagerer, fahrende Händler … Mitglieder stammen aus verschiedenen Völkern.
* **Splittergruppe / Stamm**: kleine Volksgruppe ohne richtige Fraktion (z. B. Insektenstämme), später.

### Menschen (Nutzer 2026-12-26; Namen sind Vorschläge)

Gründeten Tavernen, Höfe, Siedlungen, Burgen, Städte, Häfen, Mühlen. Nicht mehr alle sind so stark und zahlreich wie
früher. Verteilung folgt später. Die Abtrünnigen (Verderbten) zählen bewusst nicht dazu und kommen später.

| Volk | Lebensraum | Beschreibung (Entwurf) |
|---|---|---|
| **Seyrin** | Küsten, Inseln, Meer | Seefahrervolk, weit verteilt, wenige Siedlungen, aber einige große Küstenstädte und die größte Schiffsmacht. Handel, Fischfang, Werften. |
| **Haldinger** | Kernlande | Altes Kernvolk, Erben der bodenständigen Seite im großen Krieg: feudal, gläubig (Erde, Ahnen), Burgen, Dörfer, Mühlen, Tavernen. Mühlbach gehört zu ihnen. |
| **Brennoren** | Kernlande: Hügel, Wälder | Sippen in Weilern und Ringwällen, Holz- und Steinbau, Viehzucht, alte Naturbräuche; eigensinnig, selten Städte. |
| **Ruvaner** | Kernlande: Flusstäler, Ebenen | Händler- und Handwerkervolk an Flüssen; Märkte, Zünfte, die wenigen großen Städte der Kernlande, Brücken, Flusshäfen. |
| **Teyren** | Kernlande: Heide, offene Ebenen, Grenze zur Steppe | Pferdezüchter und Reiter, Gestüte und Gutshöfe, berittene Ritterschaft der Grenzmarken; halten die Grenze gegen Steppe und Plünderer. |
| **Azhur** | Wüste, Steppe | Nomaden mit Zelten und Karawanen, ziehen zwischen Wasserstellen; Reiter, Führer durch die Wüste. |
| **Tamareth** | Wüste: Oasen | Sesshaft in Oasenstädten, Herren über Wasser und Zisternen, Gelehrte und Schriftenhüter; standen im Verdacht, mit den Turmmagiern gehandelt zu haben. |
| **Halyten** | Wüste: Salzpfannen, Felsschluchten | Bauen Häuser in den Fels, gewinnen Salz und Erz; zäh, verschlossen, Salzhandel. |
| **Kaerlen** | Tundra | Hirtennomaden mit großen Herden, Zelte aus Fell, ziehen mit den Jahreszeiten. |
| **Nauri** | Eisküsten | Jäger auf dem Eis und im Meer, Boote aus Haut, Grassoden- und Walknochenhäuser; Kinntätowierung (Figur „Eisvolk“). |
| **Skarren** | Fjorde, kalte Bergtäler | Sippen mit Langhäusern, Schmiede, Seefahrer und Plünderer; Handel mit Zwergen. |
| **Saruwen** | Warme Zonen: Flussdeltas, Savanne, Regenwaldrand | Pfahldörfer, Boote, Kräuter- und Giftkunde; leben zwischen Tempelruinen der Schreinbauer. |
| **Aldren** | Hochgebirge | Hirten, Hüter der Pässe, Bergklöster; Nachbarn und Handelspartner der Zwerge. |
| **Hollen** | Unter der Erde, vereinzelte Enklaven | Nachfahren derer, die beim Niedergang in die Tiefe flohen; blass, große Augen, Pilzzucht, verschlossen (Figur „Volk unter Tage“). Eine Enklave lebt **am Schlund** (Terrassen am Rand, Wendelpfad, Bergung aus der Tiefe; Figur „Volk am Schlund“). |

### Gruppen ohne eigenes Gebiet (Menschen, gemischt)

| Gruppe | Entsteht wo (Vorschlag für die Simulation) |
|---|---|
| Piraten | an Seewegen bei Armut und Krieg, oft Seyrin und Skarren |
| Banditen, Wegelagerer | in zerfallenen oder ausgezehrten Gebieten, aus Deserteuren, Vertriebenen, Hungernden |
| Fahrende Händler | an Handelswegen, oft Ruvaner, Tamareth, Azhur |
| Weitere (Vorschlag) | Söldnerkompanien, Schmuggler, Pilger, Gaukler, Schatzsucher, Flüchtlingszüge |

### Zwerge (Nutzer 2026-12-27; Namen sind Vorschläge)

Bild: `docs/img/factions/zwerge.png`.

| Volk | Lebensraum | Beschreibung (Entwurf) | Aussehen |
|---|---|---|---|
| **Torvarn** (vorherrschend) | Gebirge: Hallen im Berg, Handelsorte am Bergfuß | Zahlreichstes Zwergenvolk; Bergbau, Schmiede, Handel mit Haldingern, Skarren, Aldren. Im großen Krieg Verbündete des Bündnisses, schwere Verluste. Sippenräte und Zünfte; geordnet, mäßig offen, rein; Glaube an Ahnen und Stein. | rot, langer Bart mit zwei Zöpfen und Messingringen, Kettenhemd, Lederschürze |
| **Orlen** (klein) | Vorgebirge, Hügelland, oft bei Menschen | Klein an Zahl und Wuchs (≈ 1,2 m); Handwerker, Tüftler, Brauer, leichte Mechanik; leben teils in Menschenstädten; offen, wenig kriegerisch; von den Torvarn als „weich“ belächelt. | gestutzter Gabelbart, Lederkappe mit Messingbrille, Senfweste, Werkzeugschürze, Ringelstrümpfe |
| **Vaskar** (Tiefe) | tiefe Regionen bis an den Lavagürtel (D-H9) | Abgeschottet, kühl, misstrauisch; Kristallkunde, dunkles Eisen; kaum Kontakt nach oben. Vorschlag: bauen das Magiemineral ab und hüten es – Gefahr, in Richtung Verderbtheit abzudriften. | dunkle Platte, geschlossene Maske mit Sehschlitz, Kristallbesatz, heller Bart unter der Maske |
| **Aurdun** (verloren geglaubt) | eine versiegelte Feste (Lage offen) | Galten seit dem großen Krieg als ausgelöscht; ihre Ruinen und Standbilder findet man überall. Vorschlag: Sie versiegelten sich mit Relikten der Schreinbauer, als der Krieg begann; Reste leben noch – Entdeckung als großer Fund. | altertümliche Bronzerüstung mit Grünspan, leuchtende Runen, goldene Halbmaske, hoher Kammhelm, sehr langer weißer Bart mit Goldringen |
| **Morrdan** (ausgelöscht) | einst große Hallen mit unterirdischen Werkstätten, heute nur Ruinen | Sehr technisch und magisch: Runenschmiede, Maschinen und Runenkerne; Ursache des Untergangs und Rolle im großen Krieg bewusst **offen** (Nutzer 2026-12-27). In ihren Ruinen: Standbilder, Maschinenreste, womöglich noch laufende Konstrukte. | Rekonstruktion: Stahl und Messing mit Nieten, leuchtender Runenkern auf der Brust, mechanischer Arm mit Kolben und Klaue, Maschine mit Runenspulen und Rohren auf dem Rücken, Messing-Monokel, Bart in Metallmanschetten; als Standbild verwittert mit Moos |

### Pilzwesen

| Form | Beschreibung | Lebensraum |
|---|---|---|
| Kleine Pilzwesen | Viele. Vorschlag: gesellig, träge, Träger von Sporen (magische Epidemien möglich). | feuchte Höhlen, Pilzhallen |
| Große Pilzwesen | Nur noch ganz wenige. Vorschlag: uralt, ortsfest oder sehr langsam, Gedächtnis der Tiefe. | große Pilzhallen, Pilzterrassen der Schlünde |

### Weitere Völker (Entwurf Aussehen, 2026-12-26)

| Volk | Aussehen | Anmerkung |
|---|---|---|
| Orks | ≈ 2,3 m, stark gebückt (Oberkörper nach vorn, Hände vor dem Körper), deutlich größer und bulliger als Menschen (Schultern ≈ 0,9 m, Arme wie Keulen), Kopf tief zwischen den Schultern; ascholiv, große Hauer, wilde Mähne mit Zöpfen und Strähnen, rote Kriegsbemalung, Narben; Flickrüstung aus Schrott der alten Schlachtfelder, riesiger Schulterpanzer mit Dornen, zerrissenes Fell, Trophäen aus Zähnen und Knochen | Wunsch des Nutzers: groß, bullig, wild; Plünderer der Schlachtfelder |
| Orks, klein und verformt | ≈ 1,55 m, stark gebückt, schief: Buckel auf einer Schulter, ein keulenartiger Arm, Wucherungen, ein großer Hauer und ein abgebrochener, ein vorquellendes und ein zugekniffenes Auge, schüttere Strähnen; Lumpen, Strick, umwickelte Füße | Variante der Orks (Wunsch des Nutzers) |
| Trolle | 4–5 m, märchenhaft (nordische Sagen): steingraue Haut mit Flechten, riesige Nase, kleine Augen, Moos, Farne und ein Bäumchen auf dem Rücken, lange Arme, kurze Beine, Schwanz mit Quaste, Sackleinen | im Spiel eher gröbere Voxel (z. B. 5 cm) |
| Goblins | Eigenes Volk, mit den Orks **nur teilweise verbündet** (manche Sippen ziehen mit Ork-Banden, andere bleiben für sich oder sind verfeindet; Bild `orks_goblins_lager.png`); ≈ 1,1 m, sehnig, dünne Glieder, lange spitze Nase und Kinn, nach oben gerichtete Ohren, gelbe Augen; zerlumpter Kapuzenumhang | klar vom Kobold getrennt (Hausgeist, rund, rote Mütze) |
| Rattenvolk (Arbeitsname) | ≈ 1,5 m, gebeugt; Rattenkopf mit langer Schnauze, runden Ohren, Schnurrhaaren, nacktem Schwanz; Lumpenmantel, Binden, Fläschchen mit fahlem Leuchten | eigene Gestaltung (nicht die geschützten „Skaven“); Vorschlag: aus Schlachtfeld-Ratten durch Magie entstanden, Träger der Seuchen |

Beziehungen gelten je **Fraktion**, nicht je Volk: Ein Volk kann Fraktionen mit ganz verschiedenen Bündnissen haben
(Beispiel Goblin-Sippen und Ork-Banden).

### Weitere große Völker (Nutzer 2026-12-27; Namen sind Vorschläge)

| Volk | Lebensraum | Verbreitung | Siedlungsform | Kurz |
|---|---|---|---|---|
| **Vyrden** (Waldhüter) | Urwälder, alte Laub- und Nadelwälder (D-G31), auch Taiga | regional | verborgene Hainsiedlungen, Baumhallen | langlebig, Magie nur so viel, wie der Wald trägt; Gegenstimme zu den Turmmagiern; gegen Rodung |
| **Nereth** (Meervolk) | Riffe, Küstenmeer, Tiefsee | regional, weit verteilt | Riffstädte, Grotten, versunkene Ruinen | Hüter der versunkenen Schreine; Streit mit Seyrin und Piraten um Seewege und Wracks |
| **Kessari** (Echsenvolk) | Moore, Monsunküsten, Mangroven, Regenwald | regional | Pfahl- und Hügeldörfer im Sumpf, Brutplätze | wechselwarm: im Winter und in der Trockenzeit träge; teilen Deltas mit den Saruwen |
| **Kyrrha** (Vogelvolk) | Klippen, Felsnadeln, Steilküsten, Hochgebirge | selten | Horste und Felsenstädte in der Senkrechten | Boten, Späher, Gleiter; Streit mit Aldren um Pässe |
| **Thursen** (Riesen) | Hochgebirge, Eis | sehr selten | einzelne Steinhallen, wenige Sippen | uralt; Vorschlag: einst Baumeister im Dienst der Schreinbauer; Kultur, anders als Trolle |
| **Hurnen** (Hornvolk) | Steppe, Heide | regional | Zeltlager, Viehpferche, Steinkreise | gehörnte Hirten- und Kriegerstämme; Gegenüber von Teyren und Azhur |
| **Ignarr** (Glutvolk, Vorschlag) | Lavagürtel und heiße Tiefe (D-H9, D-H10) | sehr selten | Hallen an Lavaseen | hitzefeste Steinhäute, Schmiede der Tiefe; Handel und Streit mit den Vaskar |

### Völker unter der Erde und im Wasser (Nutzer 2026-12-27; Namen sind Vorschläge)

| Volk | Lebensraum | Verbreitung | Kurz |
|---|---|---|---|
| **Sirrith** (Kristallgeborene) | Kristallhallen, Kristalldornen der Schlünde | selten | lebendige Kristallwesen, wachsen statt geboren zu werden, Verständigung über Klang; Vorschlag: aus der verdichteten Energie der großen Schlacht entstanden (gleicher Stoff wie das Magiemineral) |
| **Olmar** (Grottenvolk) | Seegrotten, unterirdische Seen und Flüsse (D-H3) | regional | blasse, blinde Amphibienwesen, fühlen Erschütterungen; Fischer der dunklen Seen |
| **Talpen** (Grabvolk) | weiches Gestein, Lehm, unter Wiesen und Feldern | regional | maulwurfartige Gräber, Tunnelnetze schneiden Keller und Stollen an; Streit mit Zwergen und Bauern |
| **Umbren** (Schattenvolk) | lichtloses Meer am Grund der Schlünde, tiefste Hallen | sehr selten | kaum gesehen, leben bei den Titanengerippen; bewusst ein Rätsel |
| **Chitinstamm** | tiefe Hallen | Splittergruppe | Insektenstamm mit Bau und Königin |
| **Vhoss** (Tiefseevolk) | Tiefsee, Gräben | sehr selten | biolumineszent, Leuchtorgane, fremdartig |
| **Nöcken** (Wassergeister) | Flüsse, Mühlteiche, Wasserfälle (D-G13) | selten, verstreut | nach den Sagen (Nix, Nöck): ortsgebunden, locken, warnen, verhandeln |
| **Karkinen** (Panzervolk) | Watt, Gezeitenküsten, Wrackfelder (D-G34, D-U6) | regional | krabbenartig mit Panzer, plündern Wracks, handeln mit Fundstücken |
| **Selkhar** (Robbenvolk) | kalte Küsten, Eisränder | selten | nach den Selkie-Sagen: wechseln zwischen Robben- und Menschengestalt (zwei Modelle); Nachbarn der Nauri |

Aufwand: Völker ganz unter Wasser (Nereth, Vhoss) brauchen eigene Fortbewegung, Siedlungen und KI; Ufer-, Watt- und
Grottenvölker sind günstiger. Gestaltwandel (Selkhar) ist ein Sonderfall.

### Kleinere Völker, Wesen, Konstrukte (Nutzer 2026-12-27; Namen sind Vorschläge)

**Splittergruppen** (Stämme ohne richtige Fraktion):

| Name | Lebensraum | Kurz |
|---|---|---|
| Skorpionstamm | Wüste, Felsschluchten | nachtaktive Jäger, giftig; Gefahr für Karawanen |
| Spinnenstamm | Höhlen, dunkle Wälder | Netze über Schluchten und Gängen |
| Mottenstamm | Wälder, nachts | von Licht und Feuer angezogen, Seide und Staub (Falter D-C28) |
| Bienenstamm | hohle Uraltbäume, Wildwiesen | winziges geflügeltes Honigvolk (Bienen D-C27), wehrhaft |
| Krähenvolk | Schlachtfelder, Ruinen, Galgenhügel | Aasfresser, Sammler von Glänzendem, Unheilsboten; Gegenstück zum Rattenvolk |
| Unkenvolk | Teiche, Weiher, Moore | kleine Froschwesen, wetterkundig |

**Wesen** (aus Sagen, ortsgebunden, einzeln oder in kleinen Grüppchen):

| Name | Lebensraum | Kurz |
|---|---|---|
| Moosleute | alte Wälder, Bartflechten und Moos (D-H12) | winzig, scheu; ihr Wohl hängt am Wald |
| Irrlichter | Moore, Sümpfe (D-G28) | schwebende Lichter, locken Wanderer ins Moor |
| Geröllwichte | Schutthalden, Blockmeere (D-G8, D-G33) | steinfarben, kaum von Felsen zu unterscheiden |
| Frostwichte | Gletscher, Firn, Eiszapfen (D-W25) | nur bei Frost zu sehen |
| Salzgeister | Salzpfannen | flimmernde Gestalten in der Hitze |
| Glimmer | Hallen mit leuchtendem Himmel (D-H7) | winzige Lichtwesen |
| Hausgeister | Höfe, Mühlen | helfen oder schaden, je nach Behandlung (neben den Kobolden) |
| Wiedergänger | alte Schlachtfelder, Gräberfelder (D-G35) | Tote, die die freigesetzte Magie nicht ruhen lässt; verbreiten Verderbnis wie eine Seuche |
| Echos der Schlacht | Ort der Entscheidungsschlacht | geisterhafte Wiederholungen des Kampfes zu bestimmten Zeiten; Fenster in die Vorgeschichte |
| Ertrunkene | Wracks, versunkene Ruinen (D-U6) | Mannschaften versunkener Schiffe |
| Baumgeister | Uraltbäume (D-G31) | an einzelne uralte Bäume gebunden, Verbündete der Vyrden (keine wandelnden Bäume) |
| Drachen | Hochgebirge, Vulkane (D-G33), Lavagürtel | sehr selten, älter als der Krieg; Vorschlag: Zeugen der Schreinbauer-Zeit, horten Relikte |
| Gestaltwandler (Mondverfluchte) | abgelegene Wälder | Fluch durch Magie; evtl. zu den Abtrünnigen |

Tiere und Ungeheuer ohne Kultur (Greife, Lindwürmer, Kraken, Seeschlangen …) gehören zu creatures, nicht hierher.

**Konstrukte und Elementare** (keine Völker):

| Name | Ort | Kurz |
|---|---|---|
| Konstrukte der Morrdan | Ruinen der Morrdan | laufende, halb kaputte Maschinenwesen mit Runenkern |
| Golems der Schreinbauer | alte Schreine und Stätten | steinerne Wächter, meist ruhend |
| Elementare | Feuer-, Eis-, Blitzregionen | Ergebnisse der Magierexperimente; mit den Abtrünnigen später |

### Verbreitung und Siedlungsform der übrigen Völker (Nutzer 2026-12-27)

| Volk | Verbreitung | Siedlungsform |
|---|---|---|
| **Orks** | regional, stark | größere Siedlungen an der Oberfläche: Kriegslager, Palisadenstädte, bis hin zu **Tempeln** (Vorschlag: auf Ruinen der alten Schlachtfelder) |
| **Goblins** | weit verbreitet, zahlreich, klein | Lager, Höhlenbaue, Viertel in Ork-Siedlungen (nur teilweise verbündet) |
| **Kobolde** | weit verbreitet, aber wenige | verborgen: in Häusern, Mühlen, Stollen der Menschen und Zwerge |
| **Rattenvolk** | verstreut, hauptsächlich unter der Erde | nur **primitive kleine Siedlungen**, übernommene Mineneingänge und Stollen, Abwasserkanäle, Schlachtfelder |
| **Trolle** | sehr selten | einzeln: Höhlen, Brücken, tiefe Wälder |
| **Pilzwesen** | regional unter Tage | Pilzhallen; die großen sind nur noch ganz wenige |

### Noch offen

Weitere Völker; Unterschiede der beiden lebenden Zwergenfraktionen; Ursache der ausgelöschten; Namen.

## Aussehen der Figuren (abgestimmt 2026-12-26)

Konzeptfiguren: `tools/factions/figures.cpp` (CPU, ≈ 8 s, nur glm) → `docs/img/factions/figuren.png`, `gesichter.png`,
`groessen.png`, `varianten.png`. Raster wie der Spielerkörper (2,5-cm-Voxel, D-P1). Gefällt dem Nutzer; Regeln:

* **Proportionen** tragen den Unterschied der Völker (Größe, Kopf-zu-Körper, Gliederstärke, Bauch); Menschen im Standard
  kräftig, nicht schlank. Zwerge bullig (Beine ≈ 35 % der Höhe, sehr breite Schultern, Bauch), sehr viel Bart.
* **Individuelle Körpermaße** je Person in Grenzen: Größe ±5,5 %, Schultern ±9 %, Hüfte ±8 %, Tiefe ±10 %, Glieder ±12 %,
  Bauch ±0,45, Kopfanteil ±0,25 (aus dem Seed, wie die Tiervarianten D-C2).
* **Gesichter** stilisiert (≈ 8 × 10 Voxel): Auge 1 Voxel, Braue, Nase, Mund; Charakter über Nase, Kiefer, Brauen, Bart
  und Bemalung (Tätowierung, Kohl, Adern). **Köpfe feiner** (Wunsch des Nutzers): Kopfteil mit 1,25-cm-Voxeln, Körper 2,5 cm
  (`figuren_fein.png`, `koepfe_vergleich.png`): Augenweiß und Iris, Lider, geformte Brauen, Nasenlöcher, zwei Lippen;
  feine Ohren (Ratte, Goblin) und Muster (Turban) lösen erst so auf. Braucht im Spiel eine Voxelgröße je Teil
  (creatures D-C2, player D-P1) – Anfrage an beide.
* **Haare** als Volumen, Kopfbedeckungen ersetzen sie. **Kleidung** in Schichten (Körper → Unter- → Obergewand →
  Rüstung → Zubehör), je 1–2 Voxel dicker; Muster nur als Farbe. Röcke, Mäntel, Roben brauchen im Spiel eigene starre
  Teile (offen, creatures/player).
* **Alle Menschenvölker** als Figur: `docs/img/factions/menschen.png` (2026-12-26). Leitbilder: Seyrin Seemantel mit
  Messingknöpfen und Strickmütze; Brennoren rote Zöpfe, Schnurrbart, karierter Umhang, Torques; Ruvaner Wams mit
  Puffärmeln, zweifarbige Beinlinge, Sendelbinde; Teyren Reitmantel mit Seitenschlitz, hohe Stiefel mit Sporen,
  breiter Hut; Azhur erdfarbene Wickel, Kopftuch mit Schwanz, Punkttätowierung; Tamareth Indigo-Schleier; Halyten
  helles Tuch, Schlitzblende gegen Salzglanz; Kaerlen blauer Filzmantel mit bunten Webbändern, hohe Mütze; Nauri
  Pelzparka; Skarren blonde Zöpfe, Pelzmantel mit Fibel, Wickelgamaschen; Saruwen Perlenzöpfe, Punktbemalung,
  gemusterter Wickelrock; Aldren gestreifter Poncho, Filzhut mit Ohrenklappen, Stab; Hollen Kapuze, große Augen.
* **Neue große Völker, unter der Erde und im Wasser** als Figur: `docs/img/factions/voelker_neu.png` (2026-12-27);
  Größenvergleich aller Figuren `groessen.png`. Thursen werden im Spiel eher mit gröberen Voxeln gebaut (wie Trolle).
* **Leitfarben** je Volk (Landvolk Leinen/Grün, Eisvolk Fellweiß, Wüste Indigo/Sand, Seevolk Rot-Weiß-Blau, unter Tage
  Pilzbraun, Schlund Moos/Kristallblau, Verderbte Violett/Gold).

## Gebiete der Oberfläche

Werkzeug `tools/factions/regions.cpp` (nur Planetenkarte, ≈ 9 s; Schlünde aus `tools/factions/chasms.cpp`), Bauen mit
`docs/history/worldgen/tools/build.sh`. Ergebnis: `docs/img/factions/oberflaeche.png` (Klima, Relief, Seen,
Salzpfannen, Flüsse), `gebiete.png` (79 Gebiete: 63 Land, 16 Meer), Tabelle `gebiete.md`. Seen und Flüsse sind auf
2-km-Zellen geschätzt (große Becken und Ströme), nicht die Hydrologie des Spiels.

**Vorläufig**: Der Weltaufbau wird gerade umstrukturiert; Karte und Gebiete dienen nur der Orientierung, Völker werden
ihnen noch nicht zugeordnet. Start (Mühlbach) in Gebiet 6. Schlünde: „Der Schlund“ in Gebiet 57 (46° S, gemäßigt), „Der Ohnegrund“ in Gebiet 35
(1° S, Hochland).

## Offen

* Zuordnung der Völker zu Orten – erst nach dem Umbau des Weltaufbaus.
* Woher die Schlünde kommen (Vorschlag: Wunden der Entscheidungsschlacht).
* Wodurch die zwei Zwergenfraktionen ausgelöscht wurden.
* Lage der Turmstädte und des Schlachtfelds; erste elementare Region.
* Namen, Magiesystem im Spiel, Technikstufen.
