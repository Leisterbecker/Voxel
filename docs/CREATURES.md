# Tiere und NPCs (Bereich creatures)

Stand: Phase 1 des Artenplans (Mäuse, Feldhase, Dachs, Eichelhäher, Buntspecht, Mäusebussard) sowie Stockente, Graureiher, Biber und Fischotter aus Phase 2 sowie Rothirsch, Rabenkrähe und Igel aus Phase 3
im Nahbereich, jede Art mit Baby und Jungtier. Code in `game/creatures/`, Daten in `assets/creatures.json`, gemeinsame
Bewegung in `engine/physics/Locomotion.*` und `game/Movement.*`. Entscheidungen: D-C1 ff. in
`docs/decisions/kreaturen.md`.

## Arten

| Art | Fortbewegung | Lebensraum | Varianten | Verhalten (Aktionen) | Klänge |
|---|---|---|---|---|---|
| Reh | Läufer (Physik) | Wald, Birkenwald, Wiese, Taiga | Bock (Spießer, Gabler, Sechser), Ricke, Kitz mit Flecken; Größe, Statur, Fellfarbe rot- bis graubraun | äsen, umherziehen, sichern (mit Hufstampfen), fliehen (Galopp), sich niederlegen, der Ricke folgen (Kitz) | `alarm` (Schrecken), `step` |
| Rotkehlchen | Vogel (kinematisch) | Wald, Birkenwald, Dorfgärten, braucht Bäume | Männchen, Weibchen (Brust etwas blasser), Jungvogel (braun, gefleckt); Größe, Brust- und Rückenfarbe | am Boden hüpfen und picken, auf einen Ast fliegen, singen von der Warte (Morgen- und Abendgesang, bei Regen still), warnen (Schwanzzucken), wegfliegen, schlafen im Laub | `song`, `alarm`, `flap` |
| Teichfrosch | Hüpfer (kinematisch) | Ufer von Teichen und Seen | Männchen (mit Schallblasen), Weibchen; Grün bis olivbraun, Rückenstreifen, Flecken, Größe | sitzen, Insekten schnappen, quaken (nachts und abends, warm), schwimmen, ins Wasser springen und abtauchen | `croak`, `splash` |
| Wildschwein | Läufer (Physik) | Wald, Feuchtgebiet, Birkenwald, Taiga | Keiler (Hauer), Bache, gestreifte Frischlinge; Größe, Statur, Fell schwarzgrau bis braun | wühlen (grunzen), umherziehen, sichern, quiekend fliehen, tagsüber ruhen, suhlen im Schlamm, Frischlinge folgen der Bache (Rotte) | `grunt`, `squeal` |
| Rotfuchs | Läufer (Physik) | Wiese, Waldrand, Wald, Dorf | Rüde, Fähe, graubraune Welpen; Fell gelblich bis ziegelrot, weiße Brust und Schwanzspitze, schwarze „Strümpfe“ | jagen (Mäuse), umherstreifen, nachts bellen, sichern, fliehen, eingerollt ruhen, Welpen folgen | `bark`, `scream` |
| Waldkauz | Vogel (kinematisch, Sitzplätze 4–9 m hoch) | Wald, Birkenwald, Taiga, braucht Bäume | Männchen, Weibchen, Ästling (flaumig); rotbraune und graue Farbform, Größe | tagsüber in der Krone ruhen, nachts rufen (Männchen „huu-hu-huhuhu“ `hoot`, Weibchen „kuwitt“ `kewick`), Ansitz, kurz auf den Boden stoßen (jagen), lautlos wegfliegen | `hoot`, `kewick` |
| Feldgrille | Hüpfer (kinematisch), nur bis 22 m um den Spieler (`spawnRadius`) | Wiese, Ufer, Dorfgärten | Männchen, Weibchen (Legebohrer); Größe | Männchen zirpen abends und nachts bei Wärme, nicht bei Regen; bei Annäherung verstummen (Alarm), wegspringen | `chirp` |
| Waldmaus | Hüpfer (kinematisch, flaches Huschen), nur bis 28 m um den Spieler | Wald, Birkenwald, Taiga, Wiese, Dorfgärten | Männchen, Weibchen, graue Jungmaus; große Ohren und Augen, spitze Schnauze, Schwanz körperlang; Rücken gelblich- bis graubraun | nachts Futter suchen (huschen, schnüffeln, aufrecht knabbern), erstarren, ins Mauseloch flüchten (fiept), tagsüber im Loch schlafen | `squeak` |
| Rötelmaus | wie Waldmaus | Wald, Taiga, Feuchtgebiet, Ufer | rundlich, stumpfe Schnauze, kleine Ohren, kurzer Schwanz; Rücken rotbraun | Tag und Nacht aktiv (Dämmerungsspitzen), sonst wie Waldmaus | `squeak` |
| Feldhase | Läufer (Physik), Galopp bis 15 m/s | Wiese, Ufer, Waldrand (`edge`) | Rammler, Häsin, Junghase; graubraun bis rostbraun meliert, schwarze Ohrspitzen und Blume | äsen (Dämmerung), umherhoppeln, in der Sasse liegen (Mulde im offenen Gelände, sichtbar), sich bei Gefahr drücken, spät im Zickzack flüchten (Haken) | – |
| Wildkaninchen | Läufer (D-C55) | Wiese, Dünen, Heide, Mohnfeld, Ufer, Waldrand; sandiger, trockener Boden | Rammler, Häsin; ≈ 40 cm, kurze Ohren ohne schwarze Spitzen, kurze Läufe, graubraun mit weißem Bauch, Blume oben braun; Halbwüchsiges, Jungkaninchen | Kolonien von 3–7 um einen Bau, äsen in der Dämmerung nahe am Bau, sonnen sich, flüchten in den Bau; Beute von Fuchs, Luchs, Bussard, Wolf | – |
| Mangroven-Jungfische | Fisch-Schwarm (D-C56) | Mangroven, Wasser zwischen den Stelzwurzeln 20–34 °C ab 0,4 m | 4–8 cm, silbrig, Rücken oliv, Schwanz gelblich; Brut | dichte Schwärme im flachen Wasser, stieben bei Gefahr auseinander | – |
| Schlammspringer | Hüpfer, Körper `mudskipper` (D-C56) | Mangroven: Schlick am Wasser 20–34 °C | Männchen, Weibchen; 12–15 cm, Augen oben auf dem Kopf, Brustflossen als Krücken, hohe Rückenflosse mit blauem Saum, olivbraun mit hellblauen Tupfen; Halbwüchsiger, Jungfisch | hüpft über den Schlick, Männchen stellen sich zur Schau, springt bei Gefahr ins Wasser | `splash` |
| Winkerkrabbe | Hüpfer, Körper `crab` mit `kind: fiddler` (D-C56) | Mangroven: Schlick 18–34 °C | Männchen mit einer riesigen orangen oder gelblichen Schere, Weibchen mit zwei kleinen; Panzer 3 cm, blaugrau, Stielaugen; Jungkrabben | Gruppen von 5–10, laufen seitwärts, fressen Schlick, Männchen winken, flüchten ins Loch | – |
| Seegurke | Bodenschwarm, Körper `seacucumber` (D-C56) | Mangroven, Schlick unter Wasser 20–34 °C ab 0,5 m | 25 cm, warzige dunkle Walze mit gelblichen Fangtentakeln; Jungtiere | liegt auf dem Grund und kriecht kaum merklich | – |
| Buntbarsch (Tilapia) | Fisch-Schwarm, Form `cichlid` (D-C58) | warme Seen, Teiche, langsame Flüsse und Mangroven, Jahresmittel 20–34 °C | Männchen, Weibchen; 35 cm, hochrückig, grauoliv mit dunklen Querbinden, lange stachlige Rückenflosse, rötliche Flossenränder; Brut, Jungfisch | Gruppen von 3–8 am Ufer, Brut bleibt bei der Mutter | – |
| Piranha | Fisch-Schwarm, Form `piranha` (D-C58) | warme Flüsse und Seen 22–34 °C | Männchen, Weibchen; 28 cm, hohe Scheibe, silbern glitzernd, rote Kehle, vorspringender Unterkiefer mit Zähnen; Brut, Jungfisch | Schwärme von 8–20, tags aktiv, scheu | – |
| Raubwels | Fisch, Form `catfish` (D-C58) | tiefe warme Flüsse und Seen 22–34 °C ab 1,2 m | Männchen, Weibchen; 1,3 m, Rotflossen-Antennenwels: breiter flacher Kopf, drei Paar Barteln, dunkelgrau mit weißem Flankenband, roter Schwanz; Jungwels, Halbstarker | ruht tags am Grund, jagt nachts | – |
| Schützenfisch | Fisch-Schwarm, Form `archer` (D-C58) | Mangroven, Brackwasser dicht unter der Oberfläche 22–34 °C | Männchen, Weibchen; 20 cm, gerader Rücken, große Augen, Maul nach oben, silberweiß mit schwarzen Keilen; Brut, Jungfisch | kleine Gruppen an der Oberfläche (Wasserstrahl folgt) | – |
| Dachs | Läufer (Physik), kurzbeinig | Wald, Birkenwald, Waldrand | Rüde, Fähe, Jungdachs; Kopfstreifen breit/schmal, Rücken silbergrau meliert | nachts graben (schnüffelt), umherziehen, Mäuse/Frösche erbeuten, tagsüber im Bau (Böschung, trocken, nicht Sand/Torf), bei Gefahr in den Bau | `snuffle` |
| Eichelhäher | Vogel (kinematisch, Warten 3–8 m hoch) | Wald, Birkenwald, Taiga, braucht Bäume | rosabraun, blaue gebänderte Flügeldecken (breit/schmal), weißer Bürzel, schwarzer Schwanz, Bartstreif | am Boden suchen, auf Warten sitzen, bei Spieler oder Räuber von einer Warte aus warnen (Warnruf, den alle Arten hören), auffliegen, im Laub schlafen | `screech` |
| Buntspecht | Vogel (kinematisch), klettert am Stamm | Wald, Birkenwald, Taiga, braucht Bäume | Männchen (roter Nackenfleck), Weibchen, Jungvogel (rote Kappe) | am Stamm ruckweise hinaufklettern und hacken, morgens trommeln (Revier), von der Warte warnen (`kick`, Warnruf 20 m), auffliegen, schlafen | `drum`, `kick` |
| Mäusebussard | Vogel (kinematisch), segelt | Wiese, Waldrand, lichter Wald, braucht Bäume (Warten 4–12 m) | Terzel (kleiner), Weibchen, Jungvogel; Farbformen von dunkelbraun bis fast weiß, helles Brustband | mittags in der Thermik kreisen (ruft `mew`), Ansitz auf Bäumen, aus Kreis oder Ansitz auf Mäuse, Frösche, junge Hasen stoßen, nachts schlafen | `mew` |
| Turmfalke | Vogel, Rüttelflug (D-C39), Brutplatz an Bauwerken (D-C44) | Wiese, Mohnfeld, Heide, Auen, Ufer, Dünen; Waldrand, Dorf | Männchen mit blaugrauem Kopf und Schwanz (schwarze Endbinde), rotbraunem, schwarz getupftem Rücken; Weibchen rotbraun gebändert; Bartstreif, gelbe Wachshaut und Fänge; Jungfalke wie das Weibchen, Dunenjunges weiß | rüttelt 8–18 m über offenem Boden, Platz um Platz, geht stufenweise tiefer, stößt auf Mäuse und Grillen; sitzt am Waldrand, wird von Krähen gehasst | `creature.kestrel.call` |
| Stockente | Vogel (kinematisch), schwimmt (`swim`) | Teiche, Seen, Flüsse und ihr Ufer | Erpel im Prachtkleid (grüner Kopf, weißer Halsring), Weibchen braun gestrichelt, Jungente ohne Prachtkleid, gelb-braune Küken; Größe | schwimmen, gründeln (Kopf unter Wasser, Schwanz hoch), am Ufer watscheln und ruhen, bei Gefahr laut auffliegen und auf dem Wasser landen; Küken schwimmen der Ente nach und paddeln davon | `quack`, `flap`, `splash` |
| Graureiher | Vogel (kinematisch), watet (`wade`) | flache Ufer von Teichen, Seen, Flüssen; Schlafplatz und Horst in Bäumen (6–15 m) | Männchen, Weibchen (kleiner), Jungreiher (grau, ohne Schopf), Nestling (graue Dunen, im Reisighorst); Größe, Grauton | im Flachwasser schreiten und regungslos lauern, auf Frösche und Mäuse zuschleichen und zustoßen, Uferstelle wechseln, auf einem Bein dösen, nachts im Baum schlafen, früh und mit Krächzen auffliegen; Nestlinge betteln | `croak`, `flap`, `splash`, `beg` |
| Biber | Schwimmer (kinematisch) | bewaldete Ufer von Teichen, Seen, Flüssen; Burg am Wasser | Männchen, Weibchen, Jungbiber, Biberkind (rund, großer Kopf, kurze Kelle); Fell dunkel- bis rotbraun, Größe | abends und nachts schwimmen, an Land watscheln und aufrecht an Stämmen nagen, sich putzen, tagsüber in der Burg schlafen; bei Gefahr mit der Kelle aufs Wasser schlagen (Warnruf 35 m) und abtauchen, Junge folgen | `gnaw`, `slap`, `splash`, `whine` |
| Fischotter | Schwimmer (kinematisch) | Ufer von Teichen, Seen, Flüssen; Bau in der Böschung | Rüde (größer), Fähe, Jungotter, graubrauner Welpe; Fell und Kehle hell bis dunkel, Größe | nach Fischen tauchen und sie aufrecht im Wasser oder am Ufer fressen, Frösche, Küken und Mäuse jagen, Uferböschungen auf dem Bauch hinunterrutschen, pfeifen, tagsüber oft im Bau; flieht tauchend, Junge folgen der Mutter | `whistle`, `splash`, `slide` |
| Wasserschwein (Capybara) | Schwimmer, Körper `capybara` (D-C59) | Ufer warmer Teiche, Seen und Flüsse, Jahresmittel 19–30 °C | Männchen (dunkle Duftdrüse auf der Schnauze), Weibchen; 1,1–1,3 m, schwerer Rumpf ohne Schwanz, eckiger Kopf, grobes rot- bis graubraunes Fell; Jungtier (klein), Jungtier | Gruppen von 3–8, weiden morgens und abends, liegen mittags im Wasser oder im Gras, fliehen ins Wasser und tauchen ab, Junge folgen | – |
| Schmuckschildkröte | Schwimmer, Körper `slider` (D-C59) | warme Teiche und Flüsse 16–30 °C | Männchen (kleiner, lange Vorderkrallen), Weibchen; Panzer 20–28 cm, oliv mit gelben Wirbeln, gelber Bauchpanzer, Haut gestreift, roter Fleck hinter dem Auge; Schlüpfling (hellgrün), Jungtier | sonnen sich tags in Gruppen am Ufer, fressen im Wasser und tauchen dabei, ziehen bei Gefahr den Kopf ein und plumpsen ins Wasser | – |
| Flusspferd | Schwimmer, Körper `hippo` (D-C60) | warme Seen und Flüsse ab 1,4 m Tiefe, Jahresmittel 20–30 °C | Bulle (größer), Kuh; 3,5–4,5 m, Fass auf Säulenbeinen, grau-violette Haut, rosa um Augen, Ohren, Maul; riesiger Kopf, Unterkiefer mit Hauern; Kalb, Jungtier | Gruppen von 3–8, liegen tags im Wasser und gähnen, weiden nachts weit an Land, fliehen ins Wasser, Kälber folgen | – |
| Nilkrokodil | Schwimmer, Körper `crocodile`, Jäger (D-C60) | warme Seen und Flüsse 21–32 °C | Männchen (größer), Weibchen; 3,5–5 m, Hornschilde in Reihen, Schwanz mit Kamm (zwei Teile), lange flache Schnauze, Unterkiefer beweglich; oliv mit dunklen Bändern; Schlüpfling (gelblich gebändert), Jungtier | sonnt sich tags mit offenem Maul, lauert im Wasser, jagt Wasserschwein, Schmuckschildkröte und Fische, taucht bei Gefahr ab | – |
| Rotauge | Fisch, Schwarm (D-C25) | Seen, Weiher, Altarme, langsame Flüsse | Milchner, Rogner; hochrückig, Rücken blaugrün bis oliv, Flanken silbern, rote Iris und rote Bauchflossen; Jungfisch, Brut (Schwarm mit 2,5-mal so vielen winzigen, blassen Fischen) | Schwarm von 8–18 Fischen zieht 0,3–2 m tief umher, frisst im Flachwasser am Ufer, ruht nachts tiefer, stiebt bei Gefahr auseinander und taucht ab; Beute von Otter und Reiher | – |
| Bachforelle | Fisch, einzeln (D-C25) | Bäche und Flüsse, nicht in Seen | schlank, Rücken olivbraun, Flanken goldgelb mit schwarzen und hell umrandeten roten Punkten, Fettflosse; Jungforelle mit dunklen Querflecken, Brütlinge in kleinen Gruppen | steht meist am Grund (`hold`), frisst morgens und abends, flieht in die Tiefe | – |
| Zwergfledermaus | Luftschwarm (D-C26) | Waldrand, Ufer, Auen, Moor, Dorf | Männchen, Weibchen; braunes Fell, schwarzbraune Flughaut; Jungtier, Jungfledermaus blasser | Gruppen von 2–6 jagen ab der Dämmerung im Zickzack 2–7 m hoch, tagsüber im Quartier (nicht gezeichnet); Winterschlaf November bis März (`presence`) | – |
| Glühwürmchen | Luftschwarm (D-C26) | Waldrand, Wiese, Auen, lichter Wald | Männchen mit gelbgrün leuchtendem Hinterleib (Leuchtfarbe `Palette::glow`); Larve schwarz, leuchtet schwach am Boden; Jungkäfer | Ende Juni bis Mitte Juli: 10–28 schweben nachts 0,2–1,8 m hoch, das Licht schwillt langsam an und ab; tagsüber im Gras | – |
| Honigbiene | Luftschwarm, Blütenbesucher (D-C27) | Wiese, Mohnfeld, Heide, Auen, Waldrand, Dorf | Arbeiterin mit bernsteinfarben und dunkel geringeltem Hinterleib, Pollen an den Hinterbeinen; Drohne größer mit großen Augen; Jungbiene grauer; junge Sammlerin | 4–9 Sammlerinnen fliegen einzeln von Blüte zu Blüte (2–6 s je Blüte), nach 3–8 Blüten zurück zum Nest in einem Baumloch und wieder hinaus; Jungbienen machen Orientierungsflüge vor dem Nest; abends, bei Regen und im Winter im Nest (nicht gezeichnet) | `buzz` |
| Erdhummel | Luftschwarm, Blütenbesucher (D-C27) | Wiese, Heide, Auen, Waldrand, lichter Wald, Dorf | Königin groß, schwarz mit gelbem Kragen, gelber Binde und weißem Hinterende, rauchige Flügel; Drohne mit gelbem Gesichtsbart; kleine Arbeiterin, Arbeiterin | 2–5 Hummeln besuchen tief über dem Boden Blüten (1,5–4 s), nach 5–12 Blüten zurück ins Erdnest; früher im Jahr und am Tag unterwegs als Bienen und auch bei leichtem Regen | `buzz` |
| Zitronenfalter | Luftschwarm, Blütenbesucher (D-C28) | Waldrand, lichter Wald, Wiese, Auen, Heide, Dorf | Männchen schwefelgelb, Weibchen grünlich weiß, blattförmige Flügel mit Spitze und orangem Punkt; Raupe grün mit heller Seitenlinie, einzeln; frisch geschlüpfter Falter | taumelt 0,4–2,2 m hoch von Blüte zu Blüte, sitzt 4–14 s und öffnet und schließt dabei langsam die Flügel; fliegt als überwinterter Falter schon an den ersten warmen Frühlingstagen, dann wieder im Sommer; nur bei Sonne, nachts und bei Regen versteckt | – |
| Tagpfauenauge | Luftschwarm, Blütenbesucher (D-C28) | Wiese, Mohnfeld, Auen, Ufer, Heide, Dorf | rotbraun mit vier blau-gelb-schwarzen Augenflecken und dunklem Rand; Raupe schwarz mit weißen Punkten und Dornen, in Gruppen; frisch geschlüpfter Falter | wie der Zitronenfalter, sonnt sich länger (5–18 s); im Frühling wenige, im Hochsommer viele | – |
| Rote Waldameise | Schwarm am Boden, Ameisenvolk (D-C38) | Taiga, Wald, Birkenwald, Heide, Urwald; Waldrand, Lichtung | Arbeiterin 4–9 mm, Kopf und Bruststück rostrot mit dunklen Flecken, Hinterleib schwarzbraun; kleine Arbeiterinnen (Baby), frisch geschlüpfte helle Tiere (Jung); Haufen 0,4–1,1 m hoch, 1,1–1,8 m breit | laufen auf dem Haufen und auf 2–4 Ameisenstraßen (bis 12 m, über Totholz, die erste zum nächsten Baum und den Stamm hinauf), heim oft mit Nadel, Zweig oder Raupe; März bis Oktober bei Tag und trocken, sonst im Haufen; Alarm bei nahem Spieler: alle heraus, schneller, Hinterleib nach vorn | – |
| Wolf | Läufer (Physik), Rudel (D-C29), wandert (D-C37) | Taiga, Wald, Heide, selten Wiese; sehr selten | Rüde, Fähe; grau meliert bis gelblich mit dunklerem Sattel, helle Wangen, Bauch und Läufe, hängende Rute mit dunkler Spitze; Jährling hochbeinig, Welpe dunkel graubraun | Rudel aus 2–4 Alttieren mit Jährlingen und Welpen, weite Streifzüge im Trab, heult abends und nachts; jagt Rehe, Hirsche, Wildschweine gemeinsam: Flankierer umgehen die Beute, Treiber warten, dann greifen alle an; große Tiere reißen sich oft los; das Rudel frisst gemeinsam am Riss; Fuchs meidet ihn | `howl`, `bark`, `step` |
| Luchs | Läufer (Physik), Einzelgänger (D-C29) | Wald, Taiga, Bergland, Krummholz; sehr selten | Kuder, Katze; rötlich bis graubraun mit schwachen bis starken Flecken, Pinselohren, Backenbart, Stummelschwanz mit schwarzer Spitze, große helle Pfoten; Jungluchs, Kätzchen schlicht und flauschig | liegt morgens und abends auf der höchsten Stelle in der Nähe auf der Lauer (`lookout`), schleicht Rehe und Hasen lautlos an (Tarnung 0,5) und packt nach kurzem Sprint, frisst lange am Riss; ruft im Spätwinter | `call`, `step` |
| Schweinswal | Fisch-Schwarm, Meeressäuger (D-C30) | kühles Küstenmeer ab 4 m Tiefe | Bulle, Kuh, Kalb an der Seite der Mutter, Jungtier; 1,6 m, dunkelgrauer Rücken, kleine dreieckige Finne, stumpfer Kopf | zu zweit oder dritt 1–6 m tief, alle 5–14 s im flachen Bogen an der Oberfläche (Rücken und Finne), springt nicht, scheu; jagt Hering und Pollack (D-C47) | – |
| Großer Tümmler | Fisch-Schwarm, Meeressäuger (D-C30) | Küstenmeer ab 6 m Tiefe | Bulle, Kuh, Kalb, Jungtier; 2,8 m, grau mit hellerer Flanke, kurzer Schnabel, hohe gebogene Finne | Gruppen von 3–8, tauchen im Bogen auf, springen oft ganz heraus (18 %), neugierig; jagt Makrele, Hering, Pollack, Kalmar in der Gruppe (D-C47) | – |
| Buckelwal | Fisch-Schwarm, Meeressäuger (D-C30) | tiefes Meer ab 18 m, selten | Bulle, Kuh, Kalb an der Seite der Mutter, Jungtier; 13,5 m, schwarz mit weißer Kehle (Furchen), Knoten am Kopf, kleine Finne auf einem Buckel, sehr lange weiße Flipper, breite Fluke mit gezacktem Rand | taucht alle 20–50 s auf, zeigt den Rücken und bläst eine buschige Fontäne, springt selten halb heraus (4 %) | – |
| Blauwal | Fisch-Schwarm, Meeressäuger (D-C31) | tiefes Meer ab 30 m, sehr selten | Bulle, Kuh, Kalb, Jungtier; 27 m, schlank, blaugrau gesprenkelt, winzige Finne weit hinten | allein, taucht alle 30–70 s lang auf, bläst eine bis 9 m hohe schmale Fontäne | – |
| Finnwal | Fisch-Schwarm, Meeressäuger (D-C31) | offenes Meer ab 25 m, selten | 20 m, grau mit hellem Bauch, weißer rechter Unterkiefer, kleine gebogene Finne weit hinten | einzeln oder zu zweit, schnell, hoher schmaler Blas | – |
| Pottwal | Fisch-Schwarm, Meeressäuger (D-C31) | tiefes Meer ab 30 m, selten | Bullen größer als Kühe; 16 m, kastenförmiger Kopf, faltige dunkle Haut, weiße Lippen, niedriger Buckel | 1–3, langsam, Blas schräg nach vorn links | – |
| Schwertwal (Orca) | Fisch-Schwarm, Meeressäuger (D-C31) | Meer ab 10 m | Bullen mit bis 1,8 m hoher gerader Finne, Kühe mit gebogener; 7 m, schwarz-weiß, Augenfleck, grauer Sattel | Familien von 3–7, schnell, tauchen oft auf, springen manchmal; jagt Robben, Schweinswale und Fischschwärme (D-C47) | – |
| Riesenhai | Fisch-Schwarm, Hai (D-C31) | Küstenmeer ab 6 m | 9 m, graubraun gesprenkelt, weit offenes Maul, helle Kiemenspalten rund um den Kopf | gleitet langsam knapp unter der Oberfläche, Rückenflosse und Schwanzspitze ragen heraus; harmlos | – |
| Weißer Hai | Fisch-Schwarm, Hai (D-C31) | Meer ab 10 m | 5,5 m, grau über weiß mit scharfer Grenze, schwarze Flossenspitzen, sichelförmige Schwanzflosse | einzeln, patrouilliert in 1,5–18 m Tiefe; jagt Robben und Schweinswale (D-C47) | – |
| Blauhai | Fisch-Schwarm, Hai (D-C31) | offenes Meer ab 15 m | 3 m, tiefblau und leuchtend blau, lange Brustflossen, langer oberer Schwanzlappen | einzeln oder zu mehreren; jagt Makrele, Hering, Kalmar (D-C47) | – |
| Gemeiner Krake | Fisch-Schwarm am Grund (D-C32) | felsiger Meeresgrund 2–30 m | Männchen, Weibchen, Jungtier, Jungkrake; 1 m Spannweite, gefleckt rotbraun, grau oder sandfarben, helle Saugnäpfe | kriecht in der Dämmerung und nachts 5–35 cm über dem Grund, die Arme rollen nacheinander; tagsüber in einer Felsspalte (nicht gezeichnet) | – |
| Riesenkalmar | Fisch-Schwarm (D-C32) | tiefes Meer ab 30 m, sehr selten | 12 m mit Fangarmen, tiefroter Mantel mit Flossen, riesige Augen mit silbernem Ring | schwimmt 10–30 m tief mit dem Mantel voran, Arme und Fangarme schleppen wellend nach | – |
| Urhai (Megalodon) | Fisch-Schwarm, Hai (D-C32) | tiefes Meer ab 25 m, äußerst selten | 16 m, massig, dunkelgrau über hellem Bauch, sichelförmige Schwanzflosse | patrouilliert 3–25 m tief | – |
| Seeschlange | Fisch-Schwarm, Fabelwesen (D-C32) | tiefes Meer ab 20 m, äußerst selten | 36 m, dunkel blaugrün geschuppt, heller Bauch mit Platten, roter Stachelkamm, Hörner, Kragen, glühende Augen, Schwanzflosse | schlängelt sich 3–20 m tief, taucht alle 20–50 s auf und wirft dabei Buckel aus dem Wasser | – |
| Mantarochen | Fisch-Schwarm (D-C33) | warme Meere ab 20 °C, ab 8 m | Männchen, Weibchen, Jungtier; 6 m Spannweite, schwarz mit weißen Schulterflecken, Bauch weiß mit dunklen Flecken, eingerollte Kopflappen | 1–3 gleiten mit langsamen Flügelschlägen 2–15 m tief, kommen alle 40–120 s an die Oberfläche, springen dabei oft (25 %) ganz heraus | – |
| Ohrenqualle | Fisch-Schwarm (D-C33) | Küstenmeer bis 28 °C | 30 cm, blass mit vier lila Ringen, Fransensaum; Ephyra, junge Qualle | Schwärme von 8–25, treiben langsam 0,3–4 m tief, der Schirm pulsiert | – |
| Gelbe Haarqualle | Fisch-Schwarm (D-C33) | kühles Meer bis 18 °C | Schirm 1 m, rotbraun bis gelb, Vorhang aus langen Fäden | einzeln oder zu zweit | – |
| Leuchtqualle | Fisch-Schwarm (D-C33) | warmes Meer ab 12 °C | kleiner rosa Schirm mit leuchtenden Warzen, acht lange Fäden | Schwärme, leuchten (Biolumineszenz, `Palette::glow`) | – |
| Seehund | Schwimmer (kinematisch), Robbe (D-C34) | kühle Meeresküsten bis 17 °C | Bulle, Kuh, Jungtier, Heuler; 1,6 m, runder Kopf mit kurzer Schnauze, graubraun mit feinen dunklen Flecken | Gruppen von 2–6 liegen auf Sandbänken und Felsen am Ufer (Bananenhaltung, Kopf hebt und senkt sich), tauchen zum Fischen, ziehen im Meer umher, rufen im Wasser; fliehen bei Störung ins Wasser; Junge folgen der Mutter; jagt Fische bis 20 m tief (D-C47) | `call`, `splash` |
| Kegelrobbe | Schwimmer (kinematisch), Robbe (D-C34) | kühle Meeresküsten bis 15 °C | Bullen bis 2,3 m, dunkel mit hellen Flecken und langer gerader Schnauze, Kühe hell mit dunklen Flecken, Welpen weiß | wie der Seehund, Gruppen von 1–4; jagt Fische bis 25 m tief (D-C47) | `call`, `splash` |
| Gemeiner Tintenfisch | Fisch-Schwarm am Grund (D-C35) | Küstenmeer 6–30 °C ab 2 m | Männchen mit Zebramuster, Weibchen gefleckt, heller Bauch, Flossensaum; Jungtier | schwebt 0,15–1 m über Sand und Fels, der Flossensaum wellt, jagt am Tag, ruht eingegraben (nicht gezeichnet) | – |
| Weißstorch | Vogel (kinematisch), schreitet (`wade` ab 0 m Tiefe), Zugvogel (D-C36) | feuchte Wiesen, Auen, Moor, Ufer; im Dorf am häufigsten (`village` 3) | Männchen, Weibchen; 1 m hoch, 2 m Spannweite, weiß mit schwarzen Schwungfedern, roter Schnabel und rote Beine, schwarze Haut ums Auge; Jungstorch mit braunrotem Schnabel mit dunkler Spitze; Nestling grauweiß mit schwarzem Schnabel im Horst | Ende März bis Mitte August da; schreitet über die Wiese und sucht mit gesenktem Kopf, pirscht Frösche, Mäuse und Grillen an und stößt zu; kreist mittags in der Thermik; klappert morgens und abends auf dem Horst (Kopf in den Nacken gelegt), schläft dort; Nestlinge betteln im Horst | `clatter`, `beg`, `flap` |
| Feldlerche | Vogel (kinematisch), Bodenvogel, Teilzieher (D-C36) | offene Wiesen, Felder, Heide, Dünen, Tundra; meidet Waldränder | Männchen, Weibchen; 18 cm, sandbraun dunkel gestreift, gestreifte Brust, kurze Haube, weiße äußere Schwanzfedern; Jungvogel schuppig; Nestling gelbbraun im Grasnapf am Boden | Februar bis Oktober da (wenige bleiben); läuft am Boden und pickt, drückt sich bei Gefahr; Männchen steigen singend 25–55 m hoch, schweben minutenlang singend und lassen sich in Stufen fallen, die letzten Meter im Sturz; schläft am Boden | `song`, `call` |
| Kalmar | Fisch-Schwarm (D-C35) | Meer 6–28 °C ab 8 m | Mantel 45 cm, rötlich mit braunen Flecken auf blassem Grund, rautenförmige Flossen | Schwärme von 6–18, schwimmen mit dem Mantel voran 2–15 m tief | – |
| Pollack | Fisch-Schwarm (D-C45) | Tangwald und Felsriff im Küstenmeer 4–18 °C ab 4 m (`seaCharacters`) | 60 cm, schlank, Rücken bronze-oliv, Flanken goldbraun, dunkle Seitenlinie im Bogen, vorstehender Unterkiefer, drei Rückenflossen; Jungfisch, Brut | lose Schwärme von 6–18 zwischen den Tangstängeln 1,5–9 m über dem Grund, jagt am Tag, stiebt bei Gefahr auseinander | – |
| Gefleckter Lippfisch | Fisch am Grund (D-C45) | Tangwald und Felsriff 6–18 °C ab 3 m | 40 cm, gedrungen, dicke helle Lippen, lange stachelige Rückenflosse, runder Schwanz; grün, oliv oder rotbraun mit einem Netz heller Flecken; Junge leuchtend grün | einzeln oder zu zweit dicht am Grund, pickt am Tag zwischen Haftkrallen und Steinen, ruht nachts | – |
| Hering | Fisch-Schwarm (D-C46) | offenes Küstenmeer −1–16 °C ab 8 m | 30 cm, schlank, silbern mit blaugrünem Rücken, gegabelter Schwanz; Jungfisch, Brut | große dichte Schwärme von 25–40 im freien Wasser 2–18 m tief, weiter Umkreis (80 m); bildet bei Angriff einen Köderball (D-C47) | – |
| Makrele | Fisch-Schwarm (D-C46) | Küstenmeer 8–20 °C ab 6 m | 35 cm, spindelförmig, Rücken blaugrün mit schwarzen Wellenbändern, Bauch silbrig weiß, zwei Rückenflossen, Flösschen, tief gegabelter Schwanz | schnelle Schwärme von 15–35 dicht unter der Oberfläche, jagen am Tag; bildet bei Angriff einen Köderball (D-C47) | – |
| Kabeljau | Fisch-Schwarm am Grund (D-C48) | Fels, Tang, Muschelbänke, Kaltwasserkorallen, Eismeer −1–14 °C ab 6 m | Milchner, Rogner; 80 cm, oliv bis braun dicht gesprenkelt, helle Seitenlinie im Bogen, Bartfaden, drei Rückenflossen; Dorsch (Jungfisch), Brut | lose Trupps von 3–9 knapp über dem Grund; Beute von Robben, Schweinswal, Tümmler | – |
| Scholle | Plattfisch am Grund (D-C48) | Sand, Seegras, Maërl 2–18 °C ab 2 m | Männchen, Weibchen; 40 cm, liegt auf der Seite, beide Augen oben, braun mit orangen Flecken, Höcker hinter den Augen, unten weiß; Jungfisch, Brut | liegt lange still, gleitet wellend dicht über den Grund, frisst nachts; Beute der Robben | – |
| Flunder | Plattfisch am Grund (D-C48) | Brackwasser, Mündung, Sand 0–22 °C ab 0,8 m | wie die Scholle, olivbraun matt gefleckt, ohne orange Flecken | wie die Scholle | – |
| Meeräsche | Fisch-Schwarm (D-C48) | Brackwasser, Mündung, Lagune, Seegras 6–26 °C ab 1 m | Milchner, Rogner; 50 cm, walzenförmig, breiter Kopf, graugrüner Rücken, silberne Flanken mit dunklen Längsstreifen; Jungfisch, Brut | Schwärme von 8–24 dicht unter der Oberfläche, weiden am Tag; Beute des Tümmlers | – |
| Roter Thun | Fisch-Schwarm, Jäger (D-C48) | offenes Meer 10–26 °C ab 15 m, selten | Männchen, Weibchen; 2,2 m, Rücken blauschwarz, Flanken silbern mit Punktreihen, gelbe Flösschen, Sichelschwanz; Jungthun, Brut | schnelle Trupps von 4–10 2–25 m tief, jagt Makrele, Hering, Kalmar (D-C47); Beute des Orcas | – |
| Signal-Papageifisch | Fisch-Schwarm am Grund (D-C49) | Saumriff, Korallengarten, Lagune 21–32 °C ab 2 m | Weibchen rotbraun-grau mit hellen Schuppenrändern und rotem Bauch, Endphasen-Männchen grün mit rosa Rändern; 45 cm, große Schuppen, Schnabel; Jungfisch, Brut | Gruppen von 2–6 weiden am Tag Algen, schlafen nachts; Beute des Barrakudas | – |
| Paletten-Doktorfisch | Fisch-Schwarm (D-C49) | Saumriff, Korallengarten 22–32 °C ab 2 m | 25 cm, hoch und flach, königsblau mit schwarzem Palettenband, gelber Schwanz; Jungfisch, Brut | lose Schwärme von 6–20 über den Korallen; Beute des Barrakudas | – |
| Großer Barrakuda | Fisch-Schwarm, Jäger (D-C49) | Riff, Lagune, Seegras 20–32 °C ab 4 m | 1,4 m, lang, silbern mit schrägen dunklen Balken, vorstehender Unterkiefer; Jungfisch, Brut | steht einzeln reglos im freien Wasser und schießt auf Rifffische und Meeräschen (D-C47) | – |
| Schwarzspitzen-Riffhai | Hai-Schwarm, Jäger, Körper `shark` mit `kind: "blacktip"` (D-C61) | Saumriff, Korallengarten, Lagune, Seegras 22–32 °C ab 1,2 m | 1,5 m, grau-braun, weißer Bauch mit hellem Keil an der Flanke, alle Flossenspitzen schwarz; Jungtier, Neugeborenes | streift zu 1–3 flach über Riff und Lagune, jagt Doktor- und Papageifisch, Meeräschen (D-C47) | – |
| Grüne Muräne | Fisch am Grund, Jäger, Fischkörper `moray` aus drei Teilen (D-C61) | Saumriff, Korallengarten, Lagune 21–32 °C ab 2 m | 1,6 m, aalförmig, grün, stumpfer Kopf mit langem Maul, Röhrennasen, Flossensaum; Jungfisch, Brut (dunkler) | liegt tags unsichtbar in Spalten, jagt in der Dämmerung Rifffische und Kraken; der Körper schlängelt | – |
| Rotfeuerfisch | Fisch am Grund (D-C61) | Saumriff, Korallengarten 22–32 °C ab 2 m | 35 cm, rotbraun-cremeweiße Querbinden, fächerartige gebänderte Brustflossen, Krone langer Stacheln, Fühler über den Augen; Jungfisch, Brut | steht langsam und furchtlos über dem Riff, pirscht in der Dämmerung | – |
| Igelfisch | Fisch am Grund (D-C61) | Riff, Lagune, Seegras 21–32 °C ab 1,5 m | 45 cm, rundlich, große Augen, Schnabel, sandbraun mit dunklen Flecken, anliegende Stacheln (Teil `spines`); Jungfisch, Brut | nachts auf Nahrungssuche, tags in Spalten; bläst sich auf der Flucht zur Stachelkugel auf | – |
| Grüne Meeresschildkröte | Schwimmer mit eigenem Körper (D-C49) | Seegras, Lagune, Riff 20–32 °C ab 2 m | Männchen, Weibchen; 1 m Panzer mit strahligen Schildern, heller Bauchpanzer, lange Vorderflossen; Jungtier, dunkler Schlüpfling | weidet einzeln, gleitet mit langsamen Flossenschlägen, atmet alle 1–3 Minuten an der Oberfläche; selten Beute des Weißen Hais | – |
| Walross | Robbe (D-C50) | kalte Küsten, Meer bis 6 °C | Bulle, Kuh; 3 m, faltige rosabraune Haut, Borstenpolster, Stoßzähne; Jungtier, Kalb ohne Stoßzähne | Gruppen von 3–8 liegen dicht an Land, tauchen nach Muscheln, fliehen ins Wasser | `call`, `splash` |
| Taschenkrebs | Bodenschwarm (D-C50) | Fels, Muschelbänke, Tang, Sand, Maërl 2–18 °C ab 1,5 m | Männchen, Weibchen; Panzer 20 cm, oval mit gewelltem Vorderrand, rotbraun, Scheren mit schwarzen Spitzen; Jungkrebs, kleiner Jungkrebs | läuft seitwärts über den Grund, nachts unterwegs, tagsüber in Spalten | – |
| Europäischer Hummer | Bodenschwarm (D-C50) | Fels, Muschelbänke, Tang 4–18 °C ab 3 m | Männchen, Weibchen; 45 cm, blauschwarz, große Scheren, Schwanzfächer, rote Fühler; Junghummer, kleiner Jungkrebs | einzeln, nachts auf Futtersuche, tagsüber in einer Höhle | – |
| Basstölpel | Wasservogel, Stoßtaucher (D-C51) | Kolonien auf Steilküsten ≥ 15 m über dem Meer 2–18 °C | Männchen, Weibchen; 95 cm, 1,75 m Spannweite, weiß, gelblicher Kopf, schwarze Flügelspitzen, Dolchschnabel; Jungvogel graubraun weiß getupft, Dunenjunges weiß | streift 10–35 m hoch über See, steigt über einen Hering-/Makrelenschwarm, stößt senkrecht hinein, taucht 2–5 s, schluckt schwimmend; ruht auf dem Wasser und in der Kolonie | `call`, `beg`, `flap`, `splash`, `plunge` (Platzhalter) |
| Rothirsch | Läufer (Physik) | Wald, Taiga, Waldrand, Auen | Hirsch mit Geweih vom Sechser bis zum Zwölfender (auch ungerade) und dunkler Mähne, Alttier, Schmaltier/Spießer, geflecktes Kalb; Sommerfell rotbraun, Winterfell graubraun | Rudel nach Geschlecht (Kahlwild, Hirschrudel), äsen in der Dämmerung, suhlen, weit fliehen; im Herbst Brunft: röhren, um das Kahlwild kämpfen | `roar`, `clash`, `alarm`, `step` |
| Rabenkrähe | Vogel (kinematisch, Warten 4–11 m hoch) | Wiese, Dorf, Waldrand, Ufer | schwarz mit bläulichem bis grünlichem Glanz, Jungkrähe matt braunschwarz, grauer Ästling mit rosa Rachen; Größe | am Boden suchen, krächzen, im Sommer Paare, im Winter Trupps mit gemeinsamem Schlafbaum; bedrängt Bussard, Kauz und Fuchs (Hassen), frisst Reste von Fängen, misstrauisch gegen den Spieler (Warnruf 40 m) | `caw`, `scold`, `flap` |
| Kuckuck | Vogel (kinematisch, Warten 3–10 m hoch), Zugvogel | Auen, Ufer, Moor, Wiese mit Bäumen, Waldrand, lichter Wald; von weit her besiedelt | Männchen aschgrau mit fein gebänderter weißer Unterseite, gelbem Augenring und gelben Füßen; Weibchen mit bräunlicher Brust, manche rotbraun (hepatisch); Jungvogel graubraun gebändert mit weißem Nackenfleck, Nestling mit orangem Rachen | Mitte April bis August da (`presence`), Männchen rufen von Warten (morgens am meisten), am Boden und in Büschen nach Raupen suchen, auffliegen, nachts auf Warten schlafen; zieht nach Süden ab | `call`, `flap` |
| Igel | Läufer (Physik) | Dorfgärten, Waldrand, Wiese, lichter Wald | Stacheln hell bis dunkel gebändert, Gesicht hell bis graubraun, Jungigel, Igelbaby mit wenigen weißen Stacheln; Größe | nachts schnüffelnd suchen, sich bei Gefahr einrollen (Räuber geben auf), tagsüber im Nest, Winterschlaf von November bis März, Junge folgen der Mutter | `snuffle`, `huff` |
| Maulwurf | Läufer, gräbt unter der Erde (D-C40) | Wiese, Auen, Dorfgärten, Waldrand, lichter Wald | Männchen, Weibchen; samtig schwarzgrau, rosa Rüssel, riesige rosa Grabhände mit hellen Krallen, Stummelschwanz; Jungmaulwurf graubraun, Nestjunges nackt und rosa (bleibt im Nest); Hügel frisch dunkel und krümelig, alt grau, gesetzt und begrünt | meist unsichtbar: treibt Gänge durchs Revier (12 m) und wirft alle 1–2,6 m einen Hügel auf, der in Schüben wächst; bei 40 % der Schübe schauen Rüssel und Hände oben heraus; Schritte in 6 m Nähe lassen ihn still halten; Graben und Ruhen im Nest rund um die Uhr; Jungtiere wandern im Frühsommer oberirdisch ab (Beute für Fuchs, Bussard, Kauz, Storch, Reiher, Dachs) | – |
| Gämse | Läufer (Physik), Rudel (D-C41) | Hochgebirge, Krummholz, Tundra, Firn, oberer Bergwald | Bock, Geiß; Sommerfell rot- bis gelbbraun mit dunklem Aalstrich und dunklen Läufen, Winterfell lang und schwarzbraun; Kopf weiß mit schwarzem Zügel, schwarze Krucken (Bock stärker gehakt); Jährling mit Spießen, Kitz hell graubraun ohne Hörner | Geißenrudel mit Kitzen und Jährlingen, Böcke allein, zur Brunft im November beim Rudel; äsen auf Rasenbändern, ruhen auf Felskanzeln (`lookout`); bei Gefahr scharfer Pfiff (Warnruf 150 m), dann Flucht bergauf ins steile Gelände (`uphill`); Beute für Wolf und Luchs | `whistle`, `step` |
| Murmeltier | Läufer (Physik), Familie mit Bau (D-C42) | Tundra, Hochgebirge, Krummholz | Bär, Katze; grau- bis gelbbraun meliert, Bauch rostgelb, dunkler Scheitel, helle Schnauze, buschiger Schwanz mit dunkler Spitze; Jährling, Junges dunkelgrau | Familien an einem Bau zwischen Steinen; äsen morgens und abends, sonnen sich auf Steinen (`lookout`), einer macht oft Männchen; wer die Gefahr selbst bemerkt, pfeift gellend (200 m), die anderen sichern, dann alle in den Bau; nachts und von Oktober bis April (Winterschlaf) im Bau; Beute für Fuchs, Wolf, Luchs, Bussard | `whistle` |
| Eichhörnchen | Kletterer (Physik + Stamm) | Wald, Taiga, Birkenwald, braucht Bäume | Männchen, Weibchen; Fell fuchsrot bis fast schwarz, Ohrpinsel von keinen bis lang, Größe | am Boden suchen und sitzend fressen, umherspringen, Stamm hinauf und hinab (kopfüber), schimpfen mit Schwanzzucken, in den Baum flüchten, im Kobel schlafen | `scold`, `scratch` |

### Altersstufen (D-C15)

**Jede Art hat drei Altersstufen: Baby, Jungtier, erwachsen** – auch jede künftige. Der Block `"ages"` ist Pflicht; fehlt
`baby` oder `juvenile`, bricht das Laden mit dem Namen der Art ab.

```json
"ages": { "baby":     { "label": "Kitz", "scale": 0.5, "chance": 0.3, "count": [1, 2], "follows": true },
          "juvenile": { "label": "Jaehrling", "scale": 0.8, "chance": 0.2, "count": [1, 1], "follows": true } }
```

`scale` = Körpergröße gegenüber Erwachsenen (auch für Tempo und Sprungweite), `chance` = Anteil der Gruppen mit einem Wurf dieser Stufe,
`count` = Größe des Wurfs, `follows` = läuft der Mutter nach. Eine Gruppe hat höchstens einen Wurf (Babys **oder**
Jungtiere); `group` zählt nur die Erwachsenen, das Weibchen kommt zuerst und führt. Die Modelle (`CreatureModels.cpp`,
Parameter `Age`) sind nicht nur kleiner: Babys haben großen Kopf, kurze Schnauze und kurze Beine, dazu das Jugendkleid
der Art (geflecktes Kitz, gestreifter Frischling, graubrauner Welpe, weißes Dunenjunges, gelbes Küken, Hüpferling mit
Schwanzrest, flügellose Grillennymphe); Jungtiere liegen dazwischen (Spießer, rotbrauner Überläufer, Jungspecht mit roter Kappe).
Babys jagen nicht und gelten nicht als Räuber, ihre Laute sind höher und leiser. Aktionen mit `"from": "juvenile"` oder `"adult"` gibt es erst
ab dieser Stufe (Singen, Quaken, Trommeln: erwachsen).

Die Varianten werden beim Start gebacken (Seed der Welt): `--creature-catalog dir` schreibt alle Varianten je Art
(`<art>.bmp`) und einen Posenbogen (`<art>_poses.bmp`) mit Maßstab (Balken 10 cm bzw. 1 cm). Dauer ≈ 2 s, ohne GPU.

## Aufbau

```
CreatureSystem::update (einmal je Frame, vor updateMovement)
  Population   Zellen (24 m) im Spawn-Radius deterministisch aus (Seed, Zelle, Art) besetzen, weit entfernte Tiere entfernen
  je Tier:     Wahrnehmung (5 Hz, gestaffelt) → Bedürfnisse → Entscheidung (3 Hz, Gefahr sofort)
               → Bewegung je Fortbewegungsart → Animationszustand → Position des SoundEmitters
updateMovement Physik für alle Entitäten mit Transform + CharacterBody + Locomotion (Spieler und Tiere)
```

**Komponenten** (`game/creatures/Creature.hpp`): `Creature` (Art, Modell, Geschlecht, Jungtier, Seed, Gruppe,
Heimatpunkt), `Brain` (Aktion, Ziel, Abklingzeiten, Anführer), `Needs` (Hunger, Müdigkeit, Suhlbedarf), `Perception`
(Gefahr, Alarm, Temperatur, Wassernähe, Schlammnähe, Laune), `Motion` (Boden, Luft, Klettern, Sitzplatz, Wasser, abgetaucht;
Sprung- und Flugsegmente), `CreatureAnim`, dazu `Transform`, `audio::SoundEmitter` und für Läufer und Kletterer
`CharacterBody` + `Locomotion`.

**Verhalten** = Utility-AI (D-C3). Jede Aktion in `creatures.json` hat einen Typ (`idle`, `wander`, `forage`,
`alert`, `flee`, `rest`, `call`, `follow`, `climb`, `perch`, `wallow`, `hunt`, `spar`, `mob`), ein Gewicht und Bewertungskurven über Eingaben
(`threat`, `alarm`, `hunger`, `fatigue`, `daylight`, `rain`, `temperature`, `season`, `rival`, `raptor`, `carrion`, `inWater`, `nearWater`, `onTree`,
`onGround`, `groupDistance`, `young`, `male`, `random`, `hour`, `nearMud`, `wallowNeed`, `prey`, `predator`, `heardAlarm`). Punkte = Gewicht × Π Kurve(Eingabe). Die laufende
Aktion bekommt ×1,3, bis ihre Dauer um ist; beendete Aktionen ×0,25 für 6 s (außer Flucht und Sichern). Was eine
Aktion konkret tut, hängt von der Fortbewegungsart ab (`game/creatures/CreatureMotion.cpp`).

**Gefahr**: der Spieler und Räuber (D-C9, siehe unten). Abstand gegen `senses.alert`/`flee`, skaliert mit Lärm (Schleichen 0,45,
Stehen 0,6, Gehen 1, Rennen 1,35, × √`hearing`) und Licht (`nightVision` nachts). Ein Strahl von den Augen zum Kopf
des Spielers prüft Deckung (verdeckt: nur gehört, × 0,55). Alarm klingt in ~7 s ab; die Gruppe steckt sich an
(`groupAlarm`): Flieht ein Tier, das die Gefahr selbst wahrnimmt, steigt die Gefahr der anderen auf diesen Wert
(nur Selbst-Wahrgenommenes steckt an, sonst hält sich eine Rotte gegenseitig auf der Flucht).

**Fortbewegung**
* Läufer (Reh): im Physikradius (42 m, geladene Chunks) über `Locomotion` mit Stufen und Sprüngen; Vorausprobe
  erkennt Klippen, Wasser, Stämme und Mauern und biegt ab; festgefahren → neues Ziel. Weiter weg kinematisch auf der
  Generatorhöhe ohne Kollision.
* Kletterer (Eichhörnchen): am Boden wie ein Läufer; zum Stamm (Material `trunk` in `creatures.json`), Achse und
  Höhe des Stamms bestimmen, kinematisch hinauf und kopfüber hinunter, leicht spiralig.
* Vogel (Rotkehlchen): Hüpfer am Boden (0,08–0,16 m), Flüge als Bögen zwischen Boden und Sitzplätzen auf Laub oder
  Rinde (Suche von oben nach unten), nur bei freiem Weg (Strahl).
* Schwimmvogel (Stockente, D-C14; Vogel mit `"swim": { "draft", "depth" }`): schwimmt auf dem Wasserspiegel (`draft` = Eintauchtiefe), Ziele
  nur auf freiem Wasserweg; watschelt am Ufer und fliegt zurück aufs Wasser, wenn es weiter als 3 m weg ist. Gründeln ist
  eine Futtersuche im Wasser (Pose `Dabble`).
* Watvogel (Graureiher, D-C16; Vogel mit `"wade": { "depth": [min, max] }`): schreitet am Grund durch Wasser bis `max` m, sucht offene
  Stellen ohne Schilf und steht dort 6–20 s still. Jagd: Schritt für Schritt heran, unter `catch` m ein Schnabelstoß (0,5 s,
  60 % Treffer), auch auf schwimmende Beute. Nestlinge bleiben im Horst (Teil „nest“ des Modells) auf einem Baum im Umkreis von 25 m, ohne Baum am Ufer.
* Schwimmer (Biber, D-C17; `"locomotion": "swimmer"` mit `swim`): schwimmt an der Oberfläche, watschelt an Land, taucht ab. Unter Wasser
  (unsichtbar, 2,4-faches Tempo) geht es zur Burg, wenn sie näher als 25 m und erreichbar ist, sonst von der Gefahr weg; nach
  spätestens 14 s taucht er auf. `tree` bei `forage`: an einen Stamm in der Nähe gehen und nagen.
  Fischotter (D-C18): `dive` bei `forage` = 4–9 s tauchen, zu 45 % mit einem Fisch auftauchen (`Motion::chew`, Modellteil „fish“; noch
  ohne echte Fische), `slide` bei `wander` = Böschung ohne Stufe suchen, hinaufgehen, auf dem Bauch ins Wasser rutschen. `hunt` geht
  im Wasser wie an Land. Sein Bau (`holt`) liegt in der Böschung und wird vom Ufer aus betreten.
* Hüpfer (Frosch): Sprünge, landet im Wasser oder am Ufer, schwimmt an der Oberfläche, taucht bei Gefahr ab.

**Pfadfindung** (D-C5, `engine/ai/NavGrid.*`): Läufer (Reh, Eichhörnchen am Boden) planen Ziele ab 2,5 m über ein
Gitter aus 0,5-m-Zellen (Bodenhöhe, freie Höhe, Wasser), das in 16-m-Kacheln aus den Voxeln entsteht; A* mit den
Grenzen der Art (`agentFor`: Körperhöhe, Stufe bis Sprunghöhe, Fallhöhe, Wasser meiden), danach geglättet. Die
Wegpunkte ersetzen das Ziel beim Steuern; die Vorausprobe bleibt als Sicherung. Unerreichbare Ziele (im Teich,
hinter Felsen) enden am nächsten erreichbaren Punkt. Konsole: `nav <x> <z> [art]` (Pfad vom Spieler),
`set creatures.labels 1` zeichnet die Pfade (blau vollständig, orange teilweise).

**Räuber und Beute** (D-C9): `diet` einer Art nennt ihre Beute mit Vorliebe (`prey`: Art → 0..1) und die Jagdwerte
(`huntRange`, `pounce`, `catch`, `stalk`, `rushTime`, `eat`, `satiety`); die Räuber jeder Beuteart ergeben sich daraus.
Je Frame entsteht eine Momentaufnahme aller Tiere (Art, Ort, Modus, Tempo); daraus
* nehmen Beutetiere Räuber wie den Spieler wahr – Lärm aus dem Tempo (Anschleichen leise, Sprint laut, Eulen fliegen
  lautlos × 0,6; `diet.stealth` je Jäger, Reiher 0,4), Deckung per Strahl, Licht; auf Baum oder Warte zählt ein Bodenjäger nur × 0,4. Die größte Gefahr
  bestimmt `threatPos` (Flucht, Sichern), `predator` ist der Anteil der Räuber (z. B. für Warnrufe);
* wählt ein Jäger die beste Beute am Boden (Vorliebe × Nähe, bisheriges Ziel × 1,5) → Eingabe `prey`; gesehen per
  Strahl oder bis 40 % der Reichweite gehört (kleine Beute verschwindet sonst unter den Grashalmen).
Aktion `hunt`: Läufer (Fuchs) schleichen mit `stalk` × Gehtempo an, sprinten ab `pounce` m (Sprungpose kurz vor dem Ziel)
und fangen unter `catch` m; ein Sprint länger als `rushTime` oder eine verlorene Beute (auf den Baum, ins Wasser,
weggeflogen) beendet die Jagd mit Pause. Vögel (Waldkauz) warten kurz auf der Warte und stoßen im Flug auf die Beute
herab. Nach dem Fang frisst der Jäger `eat` s (Fresspose), Hunger sinkt um `satiety`; die Beute verschwindet am
Ende des Frames, ihre Gruppe bekommt vollen Alarm. `onCatch` meldet jeden Fang (Spiel: frei für Klang, Statistik,
später Reste). Jungtiere jagen nicht und gelten nicht als Jäger. Fuchs: Eichhörnchen, Rotkehlchen, Frosch, Grille;
Waldkauz nachts: Grille, Frosch. `--creature-test` meldet „Fang: Jäger -> Beute n×“; `creature do stalk red_fox`
lässt den Fuchs auch ohne Beute in Sicht pirschen, bis er welche findet.

**Heim-Orte** (D-C10): Arten mit `home` (bisher `hole`: Mauseloch) suchen beim ersten Wahrnehmen einen Eingang in den
geladenen Voxeln um den Heimatpunkt des Gruppenanführers (Gruppen-Seed → alle Mitglieder dasselbe Loch): 160
Bodenproben im `radius`, bevorzugt neben einem Material aus `near` (Stämme, Totholz, Steine, Farne …), sonst im
offenen Boden (`open`). Aktionen mit `"home": true` (Flucht, Schlaf) führen dorthin; unter `hideDistance` schlüpft das
Tier hinein (Modus „abgetaucht“, unsichtbar, nicht jagbar, Gefahr × 0,3). Drinnen bleibt es bei Flucht, Sichern und
Ruhe; erst Futtersuche o. Ä. holt es heraus. Futtersuche kreist um das Loch. `--creature-test` meldet
„Heim-Orte: … Suchen, … gefunden (… unter Wurzeln/Totholz/Steinen), …x hineingeschlüpft“ und zählt „(im Bau)“.
`hop` stellt die Sprünge von Hüpfern ein (Länge und Pause für Suche und Flucht, Bogenhöhe, Stufe) – Mäuse huschen
flach, Frösche springen wie bisher.

Läufer nutzen dasselbe Heim (D-C11): Der Dachsbau verlangt eine Böschung (`bank`: Anstieg ≥ 0,5 m innerhalb 1,5 m) und einen
Standort (`site`: Fenster wie in `structures.json`, hier trocken, kein Sand, kein Torf), Rangfolge: alles erfüllt →
Böschung + Standort → offen. Die Sasse des Hasen ist ein Heim mit `"hide": false`: Er liegt darin sichtbar.
Flucht mit `zigzag` (rad) schlägt Haken zu wechselnden Seiten, `crouch` bei Sichern drückt das Tier flach (Pose Ruhe).
Endet ein Fluchtpfad dicht vor dem Tier (Wasser, Felsen), bricht es seitlich oder zurück aus.

**Biberburg** (D-C17): Heim vom Typ `lodge` – flaches, stammfreies Ufer neben tiefem Wasser mit demselben Spiegel wie das
Wohngewässer. Der Eingang liegt unter Wasser (`Home::water`). Burg (3 m) und bis zu drei angenagte Stümpfe sind Modelle der Art
(`CreatureModel::prop`, Katalog `beaver_lodge.bmp`, `beaver_stump.bmp`), einmal je Familie gezeichnet, solange ein Tier der Familie da ist
(auch wenn alle darin schlafen). Sie sind keine Voxel: kein Zusammenstoß, nicht abbaubar.

**Warnrufe** (D-C12): Eine Aktion mit `warn` (Reichweite in m) ist ein Warnruf, solange ihr Tier die Gefahr **selbst**
wahrnimmt (sonst hielten sich Rufer gegenseitig am Rufen): Eichelhäher (45 m), Rotkehlchen (15 m), Eichhörnchen (20 m).
Jedes Tier hört den lautesten Ruf in Reichweite (Eingabe `heardAlarm`, 1 am Rufer … 0 am Rand); Arten mit
`senses.heardAlarm` heben damit ihren Alarm (Reh sichert, Hase drückt sich, Rotkehlchen warnt) und schauen dorthin, wohin
der Rufer schaut – fliehen aber nur vor dem, was sie selbst wahrnehmen. Der Häher ruft von einer Warte aus (`perch` auch
bei Sichern). `--creature-test` meldet „Warnrufe: n Frames mit Rufer, m× Alarm bei Zuhörern ausgelöst“.

**Gewöhnung** (D-C12, `senses.habituate` in s): Bleibt die größte Gefahrenquelle (stehender Spieler, ruhender Fuchs)
still und kommt nicht näher, sinkt ihre Gefahr über diese Zeit auf 20 %; bewegt sie sich oder kommt sie näher, ist die
Gefahr in einer halben Sekunde zurück. Ohne Eintrag (Frosch, Kauz, Grille, Mäuse, Dachs, Fuchs) wie bisher.

**Klettern und Segeln bei Vögeln** (D-C13): Vogel-Aktionen mit `tree` (Specht: hacken, trommeln) werden am Stamm
ausgeführt: Der Vogel fliegt einen Stamm im Umkreis von 18 m an (Oberfläche auf seiner Seite, 1–5 m hoch), sitzt aufrecht
(Pose Klettern: Körper senkrecht, Schwanz als Stütze, Hackserien mit dem Kopf) und rückt in Sprüngen von 6–14 cm hinauf,
bis der Stamm endet oder er 5–9 m erreicht; dann nimmt er den nächsten Stamm. Eine Aktion vom Typ `wander` mit Gangart
`fly` ist Segeln (Bussard): auf freiem Weg (sonst erst senkrecht über die Wipfel) hinauf in einen Kreis (14–28 m Radius, 22–38 m über dem Boden)
um den Heimatpunkt, der langsam mit der Thermik wandert; die Flügel stehen still (`wingBeat` legt sonst den
Flügelschlag fest). Aus dem Kreis heraus stößt er mit `hunt` auf Beute; Rufe der Segelaktion sind im Flug erlaubt.
Flugwege aller Vögel werden an Bodenpunkten 0,9 m über Start und Ziel geprüft (Gras blockiert sonst jeden Strahl).

**Mäusesprung** (D-C10): `diet.leap` nennt Beute, die nicht gehetzt, sondern angesprungen wird (Fuchs: Mäuse, Grillen).
Der Jäger schleicht bis `distance`, steht `listen` s still (lauscht, Kopf zur Beute), springt dann im hohen Bogen
(`height`) auf die Stelle und fängt, was dort noch sitzt; sonst Pause. `describe` zeigt „lauscht“/„springt“,
`--creature-test` „Mäusesprünge: n, davon m Fänge“. Mäuse sind auch Beute des Waldkauzes.

**Fische und Schwärme** (D-C25): Ein Tier mit `"locomotion": "fish"` ist ein ganzer Schwarm (`School`): Die Entität ist der
Mittelpunkt, die Fische sind leichte Mitglieder mit Platz in der Schwarmform (`school.radius`), eigener Geschwindigkeit, Wackeln und
Schwanzschlag. Der Mittelpunkt zieht zwischen Zielen im freien Wasser (`fishWater`: Wasser, Pflanzen im Wasser, nicht das Eis), in
`school.depth` unter dem Spiegel und über dem Grund; Fressen sucht Flachwasser bis 0,9 m am Ufer, Ruhen geht tiefer, Flucht weitet den
Schwarm und schickt ihn hinab. Jeder Fisch wird als eigene Instanz gezeichnet (Rumpf und Schwanz). `habitat.lake`/`river` legen das
Gewässer fest; besiedelt wird beim Wasser (wie Teichtiere), dann in offenem Wasser. Fang: Otter und Reiher haben die Fische in `diet`; ein
Fang nimmt den nächsten Fisch aus dem Schwarm (`takeFish`), erst der letzte beendet ihn. Der Reiher steht beim Fischen still und stößt zu,
wenn ein Fisch eines flachen Schwarms (bis 0,5 m) in Schnabelreichweite kommt, und sucht seine Stelle nahe einem Schwarm; der Otter
fängt beim Auftauchen einen Fisch aus einem Schwarm im Umkreis von 4 m (ohne Schwarm selten etwas Kleines). `--creature-test` meldet
„Fische gefangen“, `describe` Schwarmgröße und Tiefe.

**Meeresjagd** (D-C47): Wale, Delfine und Haie sind Schwärme und jagen als Gruppe mit `hunt` und `diet`: Der Mittelpunkt zieht zur Beute (nur
Tiere im Wasser), ab `pounce` m schneller, und das nächste Mitglied stößt allein auf den nächsten Fisch oder die Robbe zu (Fang auf `catch` m).
Robben jagen an der Oberfläche und fangen Fische bis `diet.dive` m unter sich. Gejagte Schwärme: Fische nahe dem Jäger schießen weg; mit
`school.ball` (Hering, Makrele) wird der Schwarm zum engen, kreisenden Köderball und steigt, sonst stiebt er auseinander und taucht ab.
`--creature-test` meldet Angriffe und Köderbälle.

**Luftschwärme** (D-C26): `"locomotion": "swarm"` nutzt den Schwarm der Fische in der Luft: Mittelpunkt in `school.height` über dem
Boden (Babys `babyHeight`), Mitglieder zickzacken um ihre Plätze (`school.jitter`), meiden Boden und Stämme; die Ruheaktion versteckt den
Schwarm (Quartier, Gras). Leuchtende Palettenfarben (`Palette::add(…, true)`) werden zu Farbvarianten von `lantern_glow` und tragen dessen
Eigenlicht. `set creatures.timeScale 0` hält alle Tiere an (Nahaufnahmen).

**Blütenbesucher** (D-C27): `school.flowers` lässt die Mitglieder beim Fressen (`forage`) einzeln Blüten anfliegen: Blüten sind die
Materialgruppe `materials.flowers` (`flower_*`, Heidekraut), gesucht wird der oberste Voxel einer Spalte, der nicht Luft ist (Blumen sind
Pflanzen, nicht fest). Auf der Blüte sitzt das Tier `school.visit` Sekunden mit angelegten Flügeln. Der Mittelpunkt bleibt 4–15 s über einer
blühenden Stelle. `school.nest` (`tree`: Loch in einem Stamm bis 25 m entfernt, sonst wie `ground`: Erdloch am Ort) ist das Nest: nach
`school.trips` Blüten fliegt ein Mitglied heim, bleibt `school.inNest` Sekunden drin (nicht gezeichnet) und kommt wieder heraus. Die Ruheaktion
schickt alle heim; erst wenn alle drin sind, ist der Schwarm versteckt. Babys nistender Arten fliegen nur vor dem Nest. `school.beat` ist
der Flügelschlag (rad/s). `--creature-test` meldet „Bluetenbesuche“ und „zurueck im Nest“; Testort Mohnfeld `-56,248,-16`, 11 Uhr.

**Falter** (D-C28): Blütenbesucher ohne Nest (`school.nest` leer: die Ruheaktion versteckt sie), mit weitem Zittern auf dem Weg zur Blüte
(`school.jitter`: der Umweg wächst mit ihm, so taumeln Falter, wo Bienen geradeaus schießen) und langsamem Flügelschlag. Sitzend öffnen und
schließen sie die Flügel langsam (`poseButterfly`). `school.babyCrawls`: Babys sind Raupen, jede sitzt auf dem obersten Pflanzenvoxel in ihrer
Nähe und frisst (wiegt den Kopf), ohne zu fliegen. Flügelmuster über `appearance.pattern` (`brimstone`, `peacock`). Im Tiertest setzt
`--creatures brimstone:3:baby` Tiere einer Altersstufe.

**Rudeljagd und Ansitz** (D-C29): `diet.pack` teilt die Beute in der Gruppe (`packs_` je Gruppe): Ein jagender Wolf gibt seine Beute an
alle weiter, die sie bis zur dreifachen Jagdweite übernehmen. Die Hälfte des Rudels (aus dem Tier-Seed) flankiert im Trab auf die Seite
hinter der Beute (`diet.flank` m), die anderen warten am Rand der Sprintweite. Alle sprinten, sobald die Beute flieht, einer ganz nah ist,
die Flanke steht oder 15 s vergangen sind. Nach dem Riss laufen die Hungrigen zum Kadaver und fressen mit. `diet.overpower` gibt je Art
die Chance, ein ausgewachsenes Tier bei Kontakt niederzuringen, sonst reißt es sich los. Ruhe oder Leerlauf mit `"lookout": true` führt
auf die höchste Stelle im Umkreis (`radius`) und wartet dort (Luchs). `describe` zeigt „Rudel: Flanke/Treiber“ und „Rudel greift an“, der
Tiertest „Rudeljagd: n Risse, m losgerissen“; `--creatures grey_wolf:4:adult,roe_deer:6:adult` und `creature do hunt grey_wolf 150`.

**Wandernde Rudel** (D-C37, mittlere Stufe von D10): Wölfe entstehen nicht in den 24-m-Zellen, sondern als Rudel auf einem groben Raster
(`pack.cell`, 18 km): je Zelle mit `pack.chance` eines, wenn das Revier bewaldet genug ist (`pack.woods`, aus der Fernfeld-Abfrage `farGrid`
ohne feine Hydrologie, sonst kostet jede neue 2-km-Kachel Sekunden). Ein Rudel ist fern nur ein Punkt mit Revier (`territory`, 5–9 km
Radius), der von Wegpunkt zu Wegpunkt zieht (`speed` m/s × Kurve `active` über die Uhrzeit: abends, nachts, morgens unterwegs, mittags
fast still); in der Welpenzeit ist jeder zweite Wegpunkt die Höhle nahe der Reviermitte. Nachts heult es (`howl`, alle `howlEvery` s) als
bloßer Klang am Punkt, hörbar bis `howlRange` (3 km). Kommt der Punkt näher als `near` (80 m), erscheint die Familie (immer dieselbe aus
dem Rudelschlüssel, Welpen nur April bis Oktober) als echte Tiere; ihr Heim ist dann der Wegpunkt, die Streif-Aktion mit `"travel": true`
zieht sie dorthin, die anderen folgen der Fähe. Ist die Leitwölfin weiter als `far` (110 m), wird das Rudel wieder zum Punkt an ihrer
Stelle. Die Zellen der Umgebung werden nach 1 km Weg neu durchgesehen, eine je Bild. Fern vom Spieler weichen Läufer Wasser jetzt seitlich aus
(vorher blieben sie davor stehen). Befehle: `creature packs` (bekannte Rudel mit Abstand und Richtung), `creature pack [art] [meter]` (das
nächste Rudel so weit östlich setzen, es kommt her). Tiertest: `--creature-test 240 --hour 22 --exec "set creatures.ignorePlayer 1; creature
pack grey_wolf 70"` meldet alle 10 s „Rudel: …“ und am Ende „Rudel (D-C37): n bekannt, km gezogen, erschienen, fern geheult“.

**Meeressäuger** (D-C30): Wale und Delfine sind Schwärme (D-C25) mit `"sea": true` im Lebensraum: Sie siedeln nur, wo das Meer
`school.minDepth` m tief ist (`waterKind` 0 unter dem Wasserspiegel). Jedes Mitglied taucht alle `school.breathe` Sekunden im Bogen auf
(`arcTime`, Mitte `crest` m über dem Spiegel) und kehrt in seine Tiefe zurück, manchmal springt es heraus (`leap`, `leapHeight`). Das Modell
`cetacean` (`appearance.kind`: `porpoise`, `dolphin`, `humpback`, `length` in m) besteht aus Vorderkörper, Schwanzstiel, Fluke, Flippern und beim
Buckelwal dem Blas, der beim Auftauchen wächst (`AnimState::time`); die Fluke schlägt auf und ab. Jedes Teil darf höchstens 64 Voxel je Achse
haben (`Renderer::MAX_MODEL_SIZE`); das Laden bricht sonst mit dem Teilnamen ab. Kälber (`follows`) schwimmen neben der Mutter.
Tiertest: `--creature-test 90 --pos 17000,1,9000 --fly --creatures harbour_porpoise:2,bottlenose_dolphin:2,humpback_whale:2` meldet
„Meeressaeuger: n aufgetaucht, m Spruenge“.
Große Wale und Haie (D-C31): Das Modell (`cetacean` für Wale, `shark` für Haie, `appearance.kind`: `blue`, `fin`, `sperm`, `orca`, `basking`,
`white`, `blueshark`; `girth` = Radius/Länge) baut den Rumpf als Kette (`body`, `rear`, `rear2`, `rear3`), so viele Glieder, wie die 64-Voxel-Grenze
bei der gewählten `modelVoxel` verlangt; eine Welle läuft zum Schwanz (Wale auf und ab, Haie seitlich mit aufrechter Schwanzflosse `caudal`).
Haie atmen nicht (`breathe` fehlt); der Riesenhai schwimmt 0,5–0,9 m tief, sodass die Rückenflosse herausragt. Testort im tiefen Meer:
`--pos 19000,1,8000` (38 m).
Grund, Tiefe, Fabelwesen (D-C32): `school.bottom` misst `depth` vom Meeresgrund aus; die Ruhe versteckt Grundbewohner in einer Spalte (Krake).
Eigene Modelle `octopus` (acht Arme in vier Teilen), `squid` (Mantel voran, Arme, zwei Fangarme in je zwei Teilen), `serpent` (Kopf und sieben
Glieder; seitliche Welle, beim Auftauchen Buckel aus `AnimState::time`). Der Urhai ist ein Hai mit `kind` `megalodon`. Im Tiertest im tiefen Meer
sinkt der Spieler auf den Grund: mit kleinem Gitter liegt die Oberfläche dann außerhalb der geladenen Box, also ein hohes Gitter nehmen
(`{"world":{"levels":3,"grid":[16,20,16]}}`).
Warmes und kaltes Wasser (D-C33): `habitat.seaTemp` [min, max] °C begrenzt Meeresarten auf die mittlere Meerestemperatur
(`WorldGenerator::seaTemperature`); Teich-, See- und Flussarten begrenzt `habitat.tempMean` (dieselbe Temperatur auf der Höhe des Ufers, D-C57). Mantas und Leuchtquallen leben im warmen Meer (Saumriff `--pos 316500,1,592500`), die Haarqualle im kühlen.
Modelle `manta` (Rumpfscheibe, zwei Flügel, Schwanz) und `jelly` (`kind`: `moon`, `lionsmane`, `mauve`; `bellSize`, `tentacles` in m; Schirm
pulsiert, bleibt aufrecht).
Robben (D-C34) sind Schwimmer wie der Fischotter (`"swim"`, `"locomotion": "swimmer"`), aber ohne Bau: Ihr Liegeplatz ist der Ansiedlungspunkt am
Ufer (`Creature::home`), Ruhen und Leerlauf finden dort statt, Aktionen mit `"water": true` im Meer. Modell `seal` (`kind` `harbour`/`grey`) mit Posen
für Schwimmen (Hinterflossen seitlich), Robben an Land, Sichern und Bananenhaltung. Test: `--creature-test 150 --pos 14600,12,8950 --creatures
harbour_seal:4,grey_seal:3`.
Fische des Tangwalds (D-C45): Formen `pollack` und `wrasse` im Fischmodell (`buildFish`: Seitenlinie, Unterkiefer, drei Rückenflossen bzw.
Lippen, Flossensaum mit Stacheln, Fleckennetz, eine Grundfarbe je Tier). Neues Feld `habitat.seaCharacters`: Ids aus `underwater.json` →
`sea.characters` (über `WorldGenerator::seaCharacter`/`seaCharacterName`); Schwärme entstehen nur dort. Szene `scenes/kelp.json`.
Fische des offenen Meers (D-C46): Formen `herring` und `mackerel` (Wellenbänder, zwei Rückenflossen, Flösschen); ohne `seaCharacters`, nur nach Tiefe und
Wassertemperatur. Test: `--creature-test 60 --pos 14900,-6,9000 --creatures atlantic_herring:2,atlantic_mackerel:2`.

Tintenfische (D-C35): Modell `cuttle` (Mantel, Flossensäume `fin_l`/`fin_r` mit Wellenbewegung, Arme), Kalmar mit dem Modell `squid` des
Riesenkalmars, dessen Maße jetzt alle relativ zur Mantellänge sind (`mantle`, `arms`, `tentacles`).

**Turmfalke** (D-C39): Eine Flug-Wanderung mit `"hover": [min, max]` ist Rüttelflug (`hoverFlight`) statt Thermikkreisen: Platz über offenem
Boden im Heimrevier (meist bis 30 m vom letzten), anfliegen, 4–12 s still stehen (`Motion::hovering`, schnelle Schläge, Körper 0,55 rad
aufgerichtet), dann zu 35 % 2,5–5 m tiefer und erneut, sonst weiter. Jagd aus der Luft wie beim Bussard. Der Tiertest zählt Plätze und Stufen.
Brutplatz an Bauwerken (D-C44): `"ledges": {"places": [Ortsarten], "radius": m, "share": Anteil}` – liegt ein Turm, eine Ruine, ein Hof oder das Dorf
im Umkreis, zieht der Falke dorthin (`Creature::home`) und sitzt (Anteil `share`) und schläft (90 %) auf Mauerkronen, Simsen und Dächern
(`findLedge`: erster fester Nicht-Pflanzen-Voxel von oben, ≥ 3,5 m über dem Boden, 14 m um die Mitte des Orts). Die Ortsabfrage läuft als Job je
Art und 100-m-Zelle (die erste in einer Gegend dauert Sekunden). `creature look` nennt den Bau; der Tiertest zählt Suchen, Funde und Landungen.

**Ameisen** (D-C38): `school.nest: "mound"` macht einen Schwarm zum Ameisenvolk (`actAnts`). Beim Ansiedeln sucht `findMound` im Umkreis von 14 m
zuerst einen Ameisenhaufen der Welt (Voxel der Materialgruppe `materials.anthill`, worldgen-Struktur `anthill`), der noch kein Volk hat; sonst einen
sonnigen (nichts Festes bis 15 m darüber), ebenen Platz, lieber mit Stamm oder Krone in 2–9 m, für die Requisite (`prop` „anthill“, drei Varianten,
`propSize` = Radius, Höhe; gezeichnet wie der Storchenhorst über `Motion::nest`). Ohne beides kein Volk; Babys und Jungtiere der Gruppe nehmen
denselben Haufen. Die Kuppel liegt als Höhenraster je Voxel in `School::dome` (`moundSurface`). `buildTrails` legt `school.trails` Straßen von `school.trailLength` m als Punkte alle 0,25 m: Boden unter
Pflanzen, Stufen bis 1,2 m senkrecht (Totholz), an einem Stamm 2–5 m hinauf (`Trail::climb`, Bauch zum Stamm). Mitglieder: im Haufen
(`InNest`), auf der Kuppel (`Free`, Polarkoordinaten auf `anthillHeight`) oder auf einer Straße (`OnTrail`, hinaus rechts, heim links, am Ende
2–10 s Suche, 65 % mit Last). Modell `ant`: Teile `body`, `head`, `gaster`, `legs_l`, `legs_r`, `load`; Pose Alarm = Hinterleib nach vorn.
`school.drawDistance` begrenzt, wie weit die Tiere gezeichnet werden. `creature look wood_ant 0.4` zeigt eine Ameise, `… 2.5 home` den Haufen;
der Tiertest nennt je Volk Haufen (Voxel- oder Requisite), Straßen (B = mit Stamm) und Verteilung, am Ende die heimgetragenen Lasten.

**Maulwurf** (D-C40): Läufer mit dem Block `mole` und der Aktionsart `dig`; `actMole` übernimmt vor dem Läufercode alles unter der Erde
(Komponente `Mole`). Die Hügel sind Requisiten (`prop` „molehill“, vier frische, drei alte mit `propOld`; `propSize` = Radius, Höhe) in
`Mole::hills`, gezeichnet mit `moleHillScale(grown)`; Hügel gefangener Maulwürfe bleiben (`leftHills_`). Beim Ansiedeln legt `seedMoleHills`
`mole.start` ältere Hügel entlang einiger Gänge vom Nest. `dig`: Gang mit `mole.dig` m/s auf grabbarem Boden (`moleSoil`: Materialgruppe
`materials.moleSoil` unter Gras und Streu, nicht unter Wasser, Holz, Fels, Sand), am Rand des Reviers zurück; nach `mole.spacing` m ein neuer Hügel,
der in Schüben (`burst`, Pause `pause`) um `growth` wächst; zeigt er sich (`show`), steht er aufgerichtet (`bodyPitch` 1) mit Rüssel und Händen
über der Spitze, Pose `Dig` (`Motion::digging`). Schritte des Spielers näher als `mole.sense` m: still und unten, Stehenbleiben wird nach 5 s
vergessen. Ruhen: durch alte Gänge (`mole.tunnel` m/s) ins Nest am Heimpunkt; Alarm unter der Erde: still. `wander` (für Jungtiere: `"to":
"juvenile"`, neues Feld `maxAge`) bringt ihn hoch, danach läuft der normale Läufercode; jede andere Aktion gräbt ihn wieder ein (bei Flucht
schnell). Babys bleiben im Nest. `creature look european_mole 3 hill` zeigt den Hügel, der gerade wächst (sonst den neuesten); der Tiertest zählt
Schübe, sichtbare Schübe, fertige Hügel und Auftauchen.

**Gämse** (D-C41): Läufer mit eigenem Körper `chamois` (Posen wie Reh, `poseDeer`; eigenes Halsteil `neck` zum Äsen, D-C43), Rudel über `herds` (Geißen, Bock, Brunft), Winterfell über
`appearance.winter`. Neu ist nur die Flucht bergauf: `"uphill": true` an einer Flucht-Aktion wählt von sieben Richtungen bis 1,5 rad neben „weg von der
Gefahr“ die, deren Gelände in halber Fluchtweite am höchsten liegt (`terrainHeight`). Kommt die Gefahr von oben, weichen sie seitlich oder talwärts aus.
Pfiff = Alarm-Aktion mit `warn` (D-C12), Ruhe auf Felskanzeln = `lookout` (D-C29). `jumpHeight` 2 m für Felsstufen.

**Murmeltier** (D-C42): Läufer mit Körper `marmot` aus den Teilen der Maus (Posen `poseMouse`: beim Sichern ganz aufrecht, D-C43), Bau als Heim-Ort
`sett` zwischen Steinen. Warnrufe nach Art der Gämse und des Murmeltiers: Gepfiffen wird nur auf eigene Gefahr (`threat`), ein gehörter Pfiff
hebt nur den Alarm und führt zum Sichern (`listen`/`watch`) – sonst schaukeln sich Rufer gegenseitig auf. Ausguckplätze (`findLookout`, auch
Luchs) liegen auf Fels oder Boden, nicht mehr auf Büschen und Laub.

**Storch und Lerche** (D-C36): Der Weißstorch ist ein Watvogel (`wade`), dessen Suchtiefe bei 0 m beginnt: Er sucht auf trockener Wiese wie im
flachen Graben. `wade.nest: "top"` legt je Paar einen Horst auf den höchsten Punkt im Umkreis `nestRadius` (Wipfel, Dach, Turm; mindestens 6 m über
dem Gelände, von oben gesucht, `findNestTop`); Nestlinge sitzen darin, der Horst selbst ist eine Requisite (`prop` „nest“) und wird einmal je Paar
gezeichnet. Aktionen mit `"nest": true` (Klappern, Schlafen) führen auf den Horst; liegt eine Krone im Weg, fliegt er zuerst senkrecht über die
Kronen, dann über den Horst und hinein; unter einer Krone geht er vorher ins Freie. `"soar": true` auf einer Flug-Wanderung lässt Watvögel wie den
Bussard in der Thermik kreisen (gemeinsamer Code `soar`, große Vögel kreisen weiter und höher). Die Feldlerche ist ein Bodenvogel: Ruhen ohne
`perch` findet am Boden statt, `"gait": "walk"` beim Suchen läuft statt zu hüpfen, Nestlinge mit `ages.baby.nest` bleiben im Nest. Ein Ruf mit
`"ascend": [min, max]` ist ein Singflug (`songFlight`): weite Spirale aufwärts (1,6 m/s), Schweben mit Gesang, Abstieg in Stufen und Sturz; wählt
die Lerche mittendrin etwas anderes, kommt sie zuerst auf dieselbe Weise herunter (nur Flucht bricht sofort ab). Der Tiertest meldet „Singfluege:
n begonnen, m gelandet, hoechstens h m“ und „Auf dem Horst: n“. Test: `--creature-test 300 --pos -56,248,-16 --hour 6.5 --settings tall.json
--creatures white_stork:2,white_stork:3:baby,skylark:3` (Horste liegen oft 15–20 m hoch: mit flachem Gitter außerhalb der geladenen Box).

**Jahreszeit** (D-C19): Eingabe `season` = Jahresphase am Ort (0 Mittwinter, 0,25 Frühling, 0,5 Hochsommer, 0,75 Herbst), dieselbe wie bei den
Pflanzen (im Spiel der Kalender, in Skripten Hochsommer; `set creatures.season 0.78` setzt sie fest, auch im `--creature-test`).
* Winterfell: `appearance.winter` nennt nur die abweichenden Farben. Jede Variante wird damit ein zweites Mal gebacken
  (`CreatureModel::twin`); das Tier wechselt je nach Seed zwischen Herbst und Frühjahr früher oder später (Reh, Rothirsch).
* Geweih (D-C23): `antlerCycle` (Jahresphasen `cast`, `grow`, `full`, `clean`, je Tier bis `spread` früher oder später) legt fest,
  wann das Geweih abgeworfen ist, im Bast wächst, voll im Bast steht und gefegt ist. Männliche Modelle werden dafür je Fell noch
  dreimal gebacken (`CreatureModel::antlers`, `appearance.antlerStage`; Farben `velvet`, `pedicle`); `sense` wählt Fell und Stufe.
  Rothirsch: Abwurf Ende Februar, Bast bis Juli, Fegen Anfang August. Reh: Abwurf Oktober/November, Bast im Winter, Fegen März/April.
  Katalogbild `<art>_antlers.bmp` zeigt je Zeile einen Hirsch oder Bock in allen vier Stufen.
* Zugvögel (D-C24): `presence` ist eine Kurve über die Jahresphase, der Anteil der Gruppen, die gerade da sind. Jede Gruppe hat einen
  festen Schwellwert aus ihrem Schlüssel: Liegt die Kurve darunter, entsteht sie nicht; wird sie es während des Spiels, zieht sie ab
  (`Motion::departing`): Vögel fliegen nach Süden davon (180 m, 35 m hoch) und verschwinden, andere erst über 40 m vom Spieler.
  Im Frühling kommen die Gruppen in derselben Reihenfolge zurück, sichtbar erst beim Neubesiedeln einer Zelle. `--creature-test`
  meldet „Zugvoegel: n abgezogen“; `--exec "set creatures.season 0.8 12"` stellt die Jahresphase ab Sekunde 12 um.
* Rudel: `herds` nennt Zusammensetzungen nach Geschlecht mit Gewicht über das Jahr (Kahlwild, Hirschrudel, Brunftrudel);
  ausgewählt wird beim Besiedeln einer Zelle.

**Brunftkampf** (D-C19): Aktion `spar` (nur Läufer, erwachsene Männchen) mit der Eingabe `rival` (Nähe des nächsten ausgewachsenen Männchens, bis 35 m).
Der Herausforderer zieht den Rivalen in dieselbe Aktion, beide gehen aufeinander zu, verkeilen die Geweihe (Pose `Spar`) und
schieben sich 8–16 s hin und her. Der schwächere (Größe, dazu etwas Zufall) flieht, der Sieger röhrt; danach Pause (60 bzw. 150 s). Gefahr bricht ab.

**Hassen** (D-C21): `mobs` nennt Arten, die eine Art bedrängt (Krähe: Bussard, Kauz, Fuchs; Eichelhäher: Kauz), Eingabe `raptor` = Nähe der nächsten.
Aktion `mob`: Anflug auf Anflug dicht über das Ziel hinweg, schimpfend. Jeder Anflug erhöht dessen `harass`, das wie eine
Gefahr wirkt, bis es wegfliegt; danach haben die Angreifer 35–70 s genug.

**Reste** (D-C21): Ein Fang hinterlässt nach dem Fressen des Jägers für bis zu 4 min Federn und Knochen (nicht bei Grillen). Arten mit `scavenges`
finden sie bis 80 m weit (Eingabe `carrion`) und fressen sie schneller weg.

**Einrollen** (D-C21): Sichern mit `curl` macht den Igel zur Kugel (Modellteil „ball“ statt des ganzen Tiers). Eingerollte Tiere sind keine
Beute, der Jäger verliert sie und wendet sich ab.

**Suhlen** (D-C8): Arten mit `habitat.mudDistance` (Wildschwein, 70 m) suchen beim ersten Wahrnehmen die nächste
Suhle um den Heimatpunkt des Anführers – Ringe aus 2-m-Proben von `WorldGenerator::surfaceAt` (Bodenflags Schlamm
64 / nasser Kern 128, nicht unter Wasser), nasser Kern bevorzugt, dessen Mitte aus einem 0,5-m-Raster gemittelt;
Ergebnis je 16-m-Zelle zwischengespeichert (≈ 10–25 ms je Suche, in Scheiben von 1,5 ms über mehrere Bilder verteilt). `needs.wallowPerMinute` lässt den
Suhlbedarf steigen; die Aktion `wallow` läuft (mit Pfad) zu einem eigenen Platz am Kern, legt sich hin und wälzt sich
von Flanke zu Flanke (Pose `Wallow`, grunzt), senkt dabei Suhlbedarf und Müdigkeit. Unerreichbare Suhle: am Ende
eines Teilpfads unter 4 m gilt der Rand, sonst wird sie vergessen. `--creature-test` zeigt „Suhle … m (suhlt)“ und
zählt die Sekunden „(im Schlamm)“.

**Kleine Tiere** (`spawnRadius` > 0, Feldgrille): eigene Spawn-Ebene, nur in Zellen bis zu diesem Abstand und
verschwinden ab dem 1,4-Fachen wieder – so gibt es viele Grillen um den Spieler, aber keine hundert Entitäten.
Vögel mit `perchHeight` [min, max] suchen ihre Sitzplätze in dieser Höhe über dem Boden (Waldkauz 4–9 m); Laub kurz
vor dem Ziel blockiert den Anflug nicht. Findet ein Rufer keinen Sitzplatz, ruft er nach 8 s von dort, wo er ist.

**Population** (Nahstufe von D10): Zellen 24 m. Ebene 0 (Läufer, Generatorhöhe genügt) bis `spawnRadius` 70 m,
Ebene 1 (Arten, die Bäume oder Teiche in den Voxeln brauchen) bis 80 % des Physikradius und nur mit geladenen Chunks.
Anzahl je Zelle = `density` (Tiere je ha bei Eignung 1, Spieldichte) × Fläche / mittlere Gruppengröße; Eignung aus
dem Oberflächenbiom (`habitat.biomes`), im Dorf `habitat.village`; am Waldrand × `habitat.edge`. Biome, die eine Art nicht
nennt, zählen nach `creatures.json` → `biomes.like` wie verwandte (Trockenrasen wie Wiese), sonst wie ihr Elternbiom × 0,9. Teichfrösche suchen Ufer stehender Gewässer
(`climateAt.waterKind == 2`), mit `habitat.river` auch Flüsse; `spawnSites` = Plätze je Uferzelle, `siteChance` = Anteil der
besiedelten Uferzellen. Schwimm- und Watvögel sowie Arten mit
`habitat.farSeen` (Krähe, Bussard) haben eine eigene Ebene bis `spawnRadius`, soweit die Chunks geladen sind. Jenseits von `despawnRadius` (95 m) verschwinden Tiere; die Zelle wird bei Rückkehr
gleich wieder besetzt (gleiche Tiere, gleicher Heimatpunkt). Obergrenze `maxCreatures`.

## Schnittstellen

**Sound** (D-S2): Jedes Tier hat einen `audio::SoundEmitter`; Rufe sind One-Shots aus dem Verhalten (Aktion mit
`sound` + `soundChance` beim Start bzw. `interval` wiederholt; Vögel singen nur auf der Warte, Kletterer kratzen nur am
Stamm, im Flug und abgetaucht still). Ereignisnamen stehen in `creatures.json` → `sounds`; fehlt ein Ereignis in
`assets/sounds.json`, loggt das Spiel das einmal und das Tier bleibt stumm. Bisher genutzt:
`creature.deer.bark`, `creature.deer.step`, `creature.robin.song`, `creature.robin.alarm`, `creature.robin.flap`,
`creature.frog.croak`, `creature.frog.splash`, `creature.squirrel.scold`, `creature.squirrel.scratch`,
`creature.owl.hoot`, `creature.owl.kewick`, `creature.cricket.chirp`, `creature.boar.grunt`, `creature.boar.squeal`,
`creature.fox.bark`, `creature.fox.scream`, `creature.mouse.squeak`, `creature.badger.snuffle`, `creature.jay.screech`, `creature.woodpecker.drum`, `creature.woodpecker.kick`, `creature.buzzard.mew`, `creature.duck.quack`, `creature.duck.flap`, `creature.duck.splash`, `creature.heron.croak`, `creature.heron.flap`, `creature.heron.splash`, `creature.heron.beg`, `creature.beaver.gnaw`, `creature.beaver.slap`, `creature.beaver.splash`, `creature.beaver.whine`, `creature.otter.whistle`, `creature.otter.splash`, `creature.otter.slide`, `creature.red_deer.roar`, `creature.red_deer.clash`, `creature.red_deer.bark`, `creature.red_deer.step`, `creature.crow.caw`, `creature.crow.scold`, `creature.crow.flap`, `creature.hedgehog.snuffle`, `creature.hedgehog.huff`, `creature.cuckoo.call`, `creature.cuckoo.flap`, `creature.bee.buzz`, `creature.bumblebee.buzz`, `creature.wolf.howl`, `creature.wolf.bark`, `creature.lynx.call`, `creature.seal.call`, `creature.seal.splash`, `creature.stork.clatter`, `creature.stork.beg`, `creature.lark.song`, `creature.lark.call` (Grillen rufen alle 0,35–0,8 s je Männchen; der
Sound-Bereich kann daraus auch einen Chor-Loop machen).

**Schritte** (D-C7): Läufer mit `steps` in `creatures.json` (Reh, Wildschwein, Fuchs, Eichhörnchen) lösen je
Fußaufsatz im Gangzyklus (`perCycle`, Vierbeiner 4) den Schrittklang der Akustik-Kategorie des Bodens aus, wie beim
Spieler (`PlayerAudio`), dazu das Rascheln von Pflanzen an den Beinen. Lautstärke steigt mit der Gangart
(Galopp lauter), Jungtiere leiser und höher. `--creature-test` zählt sie als `<art>.step`.

**Eis** (D-W25, D-C22): Tragendes Eis ist für Tiere Boden, kein Wasser (`groundBelow`, Navigationskacheln). Wer beim Zufrieren
im Wasser ist, steht danach auf dem Eis (`liftOntoIce`). Schwimmvögel, Schwimmer und Frösche prüfen bei jedem Sinnestakt, ob ihr
Wasser noch offen ist (`checkIce`); sonst suchen sie offenes Wasser im Umkreis von 60 m (Altvögel fliegen hin) und versuchen es
alle 15 s wieder, bis es taut. Ohne offenes Wasser wählen sie keine Wasser-Aktionen; auf zugefrorenen Gewässern entstehen keine
neuen Wassertiere. Fließendes Wasser friert später und dünner (`FrostProfile::flowing`) und bleibt oft offen.

**Rendering** (D-C2, D-R3): Die Tiere sind Voxel-Instanzen des Raymarchers. Beim Laden der Assets fügt
`CreatureSystem::addMaterials` jede Palettenfarbe aller gebackenen Modelle als Material hinzu (`vox_default` +
Farbe, ≈ 550 Materialien, immer in derselben Reihenfolge, damit die GPU-Tabelle beim Neuladen gleich bleibt). Beim
ersten Zeichnen einer Variante werden ihre Teile mit Material-IDs registriert (`Renderer::registerVoxelModel`);
ist der Modellspeicher des Renderers voll (`MAX_INSTANCE_MODELS`), nimmt das Tier eine schon geladene Variante
gleichen Geschlechts und Alters. Je Frame liefert `renderInstances` eine Instanz je Teil (Position, Drehung,
gleichmäßige Skalierung = Modellvoxel / Weltvoxel; nicht-gleichmäßige Posen-Skalierungen werden genähert) bis 60 m,
nächste Tiere zuerst. `CreatureSystem::instances` liefert dieselben Daten als Matrizen (Werkzeuge, Platzhalter).
`set creatures.overlay 1` zeichnet zusätzlich die alte ImGui-Punktdarstellung (Fehlersuche).

## Werkzeuge

* `--creature-catalog dir [--catalog-filter robin,roe_deer]`: Modelle und Posen als Bilder.
* `--creature-test sekunden [--pos x,y,z] [--hour h] [--weather w] [--creatures roe_deer:3,robin,brimstone:2:baby] [--approach roe_deer]
  [--gait sneak|walk|run] [--move vx,vy,vz]`: ohne GPU, Echtzeit. Ohne `--pos` sucht der Test Wald an einem Teich
  nahe dem Spawn. Loggt je Sekunde die nächsten drei Tiere jeder Art (Abstand, Höhe, Aktion, Modus, Gefahr,
  Bedürfnisse, Tempo) und am Ende die Sekunden je Aktion, die ausgelösten Klänge, Schlammsuchen samt gefundener
  Suhlen und die Navigationsstatistik. Bilder über 5 ms nennt er einzeln (Zeitpunkt, neue Tiere, Heim-Suchen).
  `--exec "set weather.ice 0.3 10"` legt ab Sekunde 10 Eis von 0,3 m auf alles Wasser (fließendes: 0,1 m), wie es im Spiel das Wetter tut.
* Im Spiel: `creature spawn <art> [n] [abstand] [baby|juvenile|adult]` (mit Abstand: so viele Meter vor der Kamera, für Nahaufnahmen), `creature look [art] [abstand] [home|hill]` (mit `home` auf Bau, Burg, Storchenhorst oder Ameisenhaufen, mit `hill` auf einen Maulwurfshügel; `creature packs` / `creature pack [art] [meter]` für wandernde Rudel; Kamera auf
  das nächste Tier; mit Abstand schwebt sie daneben, z. B. für Bilder kreisender Bussarde), `creature do <aktion> [art] [sekunden]` (Aktion erzwingen, Gefahr bricht ab;
  `wallow` setzt den Suhlbedarf auf 1), `set creatures.ignorePlayer 1` (Tiere übersehen den Spieler – für Bilder aus
  der Nähe), `creature clear`, `creature reload` (creatures.json neu), `creatures [filter]`
  (Liste mit Zustand), `set creatures.labels 1` (Beschriftung über den Tieren), `creatures.enabled`,
  `creatures.density`, `creatures.overlay`. Startoption `--creatures roe_deer:3,robin` setzt Tiere nach dem Laden.

## Offen

Siehe `docs/ROADMAP.md`, Abschnitt Tiere und NPCs. Geplante Arten und gemeinsame Fähigkeiten: `docs/CREATURES_PLAN.md`.
