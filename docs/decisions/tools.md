# Entscheidungen – Tools & Debugging (D-T)

Kurz begründet, damit spätere Änderungen bewusst passieren. Neue Einträge **unten anhängen**, fortlaufend nummeriert.

## D-T1 – Karte aus Kacheln, ein Renderer für Spiel und Kommandozeile
Die Karte wird nicht aus geladenen Chunks gebaut, sondern direkt aus dem Generator abgefragt
(`WorldGenerator::sampleSurfaceGrid`/`sampleCaves`, Noise per Raster bzw. Positionsarray). Dadurch zeigt sie
beliebig große, ungeladene Gebiete und Höhlen in jeder Tiefe. `world/WorldMap` rendert 128-px-Kacheln
(Zoomstufe z = 2^z Voxel pro Pixel) rein auf der CPU; dieselbe Funktion nutzen `--map` und die Ingame-Karte.
Ingame entstehen Kacheln in Jobs (höchstens halb so viele gleichzeitig wie Worker, damit das Welt-Streaming
weiterläuft) und liegen in einem einzigen 4096²-Atlas (eine ImGui-Textur, LRU-Verdrängung); fehlende Kacheln
werden aus einer gröberen Kachel vergrößert. Die Entscheidung „Höhle oder Fels“ teilen sich Chunk-Generator
und Karte (`caveCarved`), damit sie nicht auseinanderlaufen; `--map-verify` misst die Abweichung.
Seit der Hydrologie (D27) übernimmt `sampleSurfaceGrid` die Regeln von `surfaceAt` (Wasserspiegel je Spalte,
Sonderbiome `wetland`/`shore`) und die Bodenmerkmale aus `buildColumn` (D26); die Karte färbt Wasser nach dem
eigenen Spiegel und zeigt Pfade, alte Wege und Schlamm wie zuvor `--map`.

## D-T2 – Hot-Reload durch Neuaufbau, Konsole mit Laufzeit-Patches
Statt einzelne Systeme inkrementell nachzuführen, lädt ein Reload alle Assets vollständig neu (Materialien,
Strukturen backen, Generator) und tauscht dann aus: Haben sich nur Materialwerte bei gleichen Namen/IDs
geändert, wird nur die GPU-Materialtabelle ersetzt; Spieler- und Grafikwerte werden live gesetzt; sonst wird die
Welt (inkl. GPU-Welt) neu aufgebaut. Spielerposition und – bei gleichen Material-IDs und Voxelgröße – die
eigenen Bauten (geänderte Level-0-Chunks) bleiben erhalten. Geladen wird zuerst in neue Objekte; schlägt das
fehl, läuft die alte Welt unverändert weiter. Das hält den Code einfach, weil der Generator rein und
unveränderlich bleibt; ein Neuaufbau kostet nur das Backen der Strukturen (~0,4 s) plus Neugenerierung.
Die Konsole setzt registrierte Variablen live (`set renderer.fov 90`) und alles andere als Laufzeit-Patch
auf eine Asset-Datei (`set worldgen.caves.cheeseThreshold 0.45` = JSON-Pointer `/caves/cheeseThreshold`
in `worldgen.json`), angewendet nach dem Laden der Dateien und bei jedem Reload erneut. Patches werden bewusst
nicht gespeichert; `patches` gibt sie als JSON aus, damit man sie in die Datei übernehmen kann.

## D-T3 – Szenen als Konsolenskripte, gemeinsame Orte im Repo
Reproduzierbare Läufe bauen auf der Konsole auf: Befehle laufen aus einer Warteschlange und können warten
(`wait`, `waitload`, `screenshot`, `path play`). Eine Szenendatei (`--scene`) wird nur in ein solches Skript
übersetzt (Kamera setzen, Standardwerte zurücksetzen, Befehle, `waitload`, Screenshot) – es gibt also genau
einen Ablaufmechanismus, und alles, was eine Szene kann, geht auch interaktiv oder per `--exec`/`--script`.
„Geladen“ heißt: alle LOD-Ebenen auf dem Zielbereich der aktuellen Kamera, keine offenen Jobs und Uploads,
keine fehlenden Kartenkacheln, mehrere Frames in Folge. Bookmarks und Kamerapfade liegen als JSON in
`scenes/` im Repo, damit Entwickler und Claude dieselben Stellen prüfen. Kamerapfade sind Catmull-Rom-Splines
mit konstanter Geschwindigkeit; Benchmarks starten erst, wenn der Startpunkt geladen ist, und speichern
Kontext (Gerät, Auflösung, Einstellungen, Patches) mit, damit Vergleiche nachvollziehbar bleiben.

## D-T4 – Reproduzierbare Bilder für Vorher-Nachher-Vergleiche
Damit Vergleiche nur echte Änderungen zeigen, sollen zwei Läufe gleiche Bilder liefern. Die Shader-Zeit (Wolken) ist
in Skripten, Szenen und `--screenshot` fest (`render.animTime`, nur Himmel/Wolken: Der Renderer leitet aus der
echten Zeit die Framezeit für die Augenanpassung ab – eine feste Zeit fror sonst die Belichtung ein). `waitload` wartet wie `--screenshot`, bis die Welt
geladen ist (alle Ebenen auf dem Zielbereich, keine Jobs/Uploads, keine fehlenden Kartenkacheln, keine Chunks ohne
GPU-Speicher außer bei vollem Budget) und danach `renderer.screenshotAccumulateFrames` Frames, damit die
temporale Beleuchtung (D13, D18) eingeschwungen ist. Durch deren stochastische Strahlen bleiben zwischen zwei
gleichen Läufen kleine Restunterschiede (< 1 % der Pixel, PSNR > 40 dB, vor allem in dunklen Höhlen); `--compare`
wertet erst mehr als 1 % geänderte Pixel als Unterschied. Fehlende Chunks nach Kamerasprüngen behandelt die
Welt selbst (D15, D20); ein früherer eigener Wiederholungsmechanismus wurde dafür beim Rebase verworfen.

## D-T5 – Eigener Profiler zuerst, Tracy optional
Ein eingebauter Profiler (`engine/core/Profiler`) läuft immer mit: `VOX_PROFILE_SCOPE` misst Bereiche (zwei
Zeitstempel; Summen je Frame nur auf dem Hauptthread), GPU-Durchgänge kommen aus den Timestamp-Queries des Renderers (D-R1), Zähler und
Job-Kategorien (`JobSystem::submit(…, "Chunk L2")`) liefern Warteschlange, Durchsatz und Laufzeiten. So sind die
Zahlen im Spiel (F5), in Skripten (`profile`) und in Benchmark-JSONs verfügbar – auch headless, wo Claude sie
auswerten kann. Für Zeitachsen aller Threads gibt es einen Chrome-Trace-Export (Perfetto) statt eines eigenen
Viewers. Tracy (Option `VOX_TRACY`, „on demand“) nutzt dieselben Makros für tiefere Analysen auf dem
Entwicklungsrechner, ist aber keine Pflichtabhängigkeit.

## D-T6 – Tracy-GPU-Zonen aus den vorhandenen Zeitstempeln
Statt `TracyVkZone` um jeden Durchgang (eigener Query-Pool, Makros in der Befehlsaufzeichnung, Abhängigkeit des
Renderers von Tracy-Headern) gibt der Profiler die Timestamp-Queries, die der Renderer ohnehin je Durchgang liest
(D-T5), über Tracys manuelle GPU-API weiter (`prof::gpuTimeline`, C-API `___tracy_emit_gpu_*_serial`). Der Renderer
braucht dafür nur zwei Zeilen: einen Kalibrier-Zeitstempel beim Start (`prof::gpuTimelineStart`, gleicht GPU- und
CPU-Uhr ab, nur mit `VOX_TRACY`) und den Aufruf nach dem Auslesen. Der Kontext ist an den Render-Thread gebunden
(Zonenenden der C-API tragen keine Thread-ID); im „on demand“-Modus wird ein Bild ganz oder gar nicht gesendet.
Grenzen: nur die Durchgangsgrenzen, die der Renderer misst (feinere Zonen brauchen dort weitere Zeitstempel); keine
Nachkalibrierung, über sehr lange Sitzungen können GPU- und CPU-Uhr leicht auseinanderlaufen.

## D-T7 – Suche nach dem nächsten Biom, Mikrobiom oder Ort
Kartenpanel, Konsole (`find`, `goto`, `map.find`) und `--find` (ohne GPU) nutzen dieselbe Suche (`game/WorldSearch`):
quadratische Ringe aus 512-m-Kacheln um den Spieler, je Kachel ein Job. Biome tasten die Kachel auf einem 8-m-Raster mit
`sampleSurfaceGrid` ab (Mikrobiom-Flecken sind 50–100 m groß), Orte fragen `pointsOfInterest` um die Kachel und behalten
nur, was in ihr liegt. Nach jedem Ring endet die Suche, sobald der beste Fund näher liegt als alles Ungesuchte (Ring r+1
ist mindestens r Kacheln entfernt). Ein Biom umfasst seine Mikrobiome; Funde an Land haben Vorrang vor solchen unter
Wasser; Orte werden wie bei `tp <ort>` 6 m daneben angesteuert. Die Liste der Ortsarten liefert
`WorldGenerator::pointOfInterestKinds()` (einzige Änderung am Generator, nur lesend).
Kosten: In bekannten Gegenden antwortet die Suche in Millisekunden. Neue Gebiete kosten je 2-km-Hydrologie-Kachel etwa
1,5 s auf einem Kern; die Jobs laufen parallel, die Karte zeigt den Fortschritt und kann abbrechen. Ohne GPU auf 4 Kernen
dauert eine erfolglose Biomsuche über 3 km etwa 8 s. Standard-Umkreis deshalb 5 km (Regler bis 20 km). Einige Ortsarten
haben in `worldgen.json` noch keine deutsche Bezeichnung (`tower`, `ruins` …) und erscheinen mit ihrer ID.

## D-T8 – Persönliche Einstellungen in `user/settings.json`, nur interaktiv
Was der Entwickler im Spiel einstellt (zuerst die Karte: Ebene, Schnitt, Overlays, Minimap, Zoom, Suchziel), steht in
`user/settings.json` neben `assets/` – nicht in `assets/` (gehört allen, der Dateiwächter würde neu laden) und nicht in
Git (`.gitignore`). Ein JSON-Objekt je Bereich (`"map"`); jeder Bereich liefert und übernimmt seine Werte selbst
(`MapView::settings`/`applySettings`), fehlende oder unbekannte Schlüssel behalten die Standardwerte. Geschrieben wird
nur bei Änderung (Prüfung einmal je Sekunde und beim Beenden), über eine temporäre Datei mit Umbenennen.
Automatisierte Läufe (`--screenshot`, `--exec`, `--script`, `--scene`) lesen und schreiben die Datei nie, damit Bilder
und Benchmarks auf jedem Rechner gleich bleiben; ausdrückliche Startoptionen (`--map-layer` …) gehen vor. Weitere
Abschnitte: `"ui"` (Debug-Oberfläche, Profiler, Inspektor – nicht die Konsole selbst, sie finge sonst beim Start die
Eingabe ab) und `"console"` (die letzten 100 eingetippten Befehle; `--exec` und Skripte zählen nicht dazu).

## D-T9 – Patches formatgetreu in die Asset-Dateien schreiben
`patches write` übernimmt Laufzeit-Patches (D-T2) in die Dateien. Die Datei wird dafür nicht neu ausgegeben
(nlohmann würde Kommentare, `"//"`-Felder, Reihenfolge und die von Hand gesetzten Zeilenumbrüche verlieren), sondern
`game/JsonTextEdit` sucht im Originaltext die Zeichen des Werts (Kommentare `//` und `/* */` wie beim Laden, bei
doppelten Schlüsseln der letzte) und ersetzt nur diese; entspricht der neue Wert dem alten (`0.40` = `0.4`), bleibt
die Schreibweise. Fehlt der Schlüssel (nur `worldgen.seed`), wird er im Stil des Objekts angehängt. Mehrzeilige Werte
werden mit `", "`/`": "` und der Einrückung der Zeile geschrieben. Vor dem Schreiben zeigt `patches write` den Diff
(Zeile, alt/neu); erst `patches write ja` schreibt, und nur wenn Patches und Dateien seitdem gleich sind (Fingerabdruck
des Ergebnisses). Geschrieben wird über eine temporäre Datei mit Umbenennen; danach sind die Werte keine Patches mehr,
der Dateiwächter lädt ohne Änderung neu. `--json-edit-test` prüft ohne GPU alle Werte aller Asset-Dateien: auf sich
selbst gesetzt muss der Text byteweise gleich bleiben, geänderte Werte (Stichprobe) und ein angehängter Schlüssel
müssen genau das erwartete Dokument ergeben.

## D-T10 – Strukturzugehörigkeit und Strukturbrowser
Welche Struktur einen Voxel erzeugt hat, steht nicht in der Welt (Chunks speichern nur Materialien). Der Generator
beantwortet es nachträglich: `WorldGenerator::structuresAt(voxel)` nimmt die gecachte Ebene-0-Spalte des Voxels, rechnet
den Voxel für jede ihrer Platzierungen mit der Umkehrung von `stamp` (Anker, 90°-Drehung, Modellanker) ins Modell und
meldet, wo das Modell dort nicht Luft ist. Pflanzen füllen nur Luft und Bearbeitungen ändern die Welt; weicht das
Weltmaterial ab, nennt der Inspektor das Modellmaterial. Der Umriss ist der gedrehte Modellrahmen wie in `stamp`.
`placementsNear(center, r, level)` liefert Platzierungen nach Anker; Spalten außerhalb des Caches werden gebaut, aber
nicht eingetragen, damit eine Suche dem Streaming nichts verdrängt. Beides sind reine Leseabfragen im Generator
(Worldgen-Bereich, im PR genannt).
Die Suche nach dem nächsten Vorkommen ist eine vierte Zielart der Suche D-T7 (`SearchTarget::Kind::Structure`) statt
eines eigenen Verfahrens: dieselben Ringe, Jobs, Abbruchregel und Teleportziele, dazu `find`/`goto`/`--find` und die
Kartensuche. Strukturen brauchen Generator-Spalten statt Kartenproben (viel teurer je Fläche): Kacheln 64 m (Modelle
unter 1,5 m Höhe 32 m in Ebene-0-Spalten, wo die Bodenpflanzen stehen), höchstens 400 m. Die Vorschau im Browser zeichnet
Vorder- und Seitenansicht des feinsten Modells als ImGui-Rechtecke (gleichfarbige Läufe je Zeile zusammengefasst, nach
Tiefe abgedunkelt) statt einer eigenen Textur; das reicht für Form, Größe und Farben und braucht keinen GPU-Pfad.

## D-T11 – Streaming: Chunk-Warteliste in der Welt, Nebenjobs begrenzt, Trace im Hintergrund
Beim schnellen Fliegen reichte `World::setTarget` jeden noch fehlenden Chunk einer neuen Box sofort an das JobSystem
weiter, mit der Entfernung zur damaligen Kamera als fester Priorität. Die Warteschlange wuchs ohne Grenze (Messung
40 m/s: 60 000 Aufträge nach 30 s mit dem Testgitter, 340 000 mit dem Standardgitter), die meisten für Boxen, die die
Kamera längst verlassen hatte; ihre nicht fertigen Einträge blieben in `Level::chunks`, und `commit` lief bei jedem
Boxwechsel über alle (Hauptthread-Spitzen, die mit der Flugzeit wachsen).
Jetzt hält jede Ebene eine eigene Warteliste (`Level::queue`), die `setTarget` für die neue Box und die aktuelle Kamera
neu aufbaut und sortiert. `World::dispatch` gibt je Update nur so viele Chunks (nächste zuerst, über alle Ebenen mit
derselben Gewichtung wie bisher) an das JobSystem, wie die Worker in etwa zwei Updates schaffen
(`8 × Threads + 2 × im letzten Update fertig`). Chunks, die die Box verlassen, bevor sie dran sind, werden nie erzeugt und
von `commit` entfernt; nur die wenigen laufenden Aufträge werden nach dem Ende verworfen. Ergebnis mit
`--stream-test 30 --pos 0,400,0 --fly --move 0,0,-40` (Testgitter, 3 Worker): Warteschlange ≈ 4 500 statt 53 000 und
konstant, `World::update` im Mittel 0,06 statt 0,31 ms, Spitze 0,6 statt 5,4 ms (wachsend). Der Durchsatz ist gleich;
mit 3 Workern kommt keine Variante bei 40 m/s nach. `Stats::pendingJobs` zählt die Warteliste mit (`waitload` und
Tests warten weiter auf alles); `queuedChunks`/`chunkJobs` getrennt, `--stream-test` zeigt sie mit erzeugten Chunks je
Sekunde und der längsten Update-Zeit.
Lange Nebenjobs (Talnebel, Stimmung, Bäume im Wind, Orographie, Wind im Gelände, Bergwolken, Fernfeld) markiert `Game`
als Hintergrund (`JobSystem::setBackground`); höchstens `max(1, Threads / 3)` davon laufen gleichzeitig, die übrigen
warten in einer eigenen Schlange (in Prioritätsreihenfolge) und kommen nach, sobald einer fertig ist. Vorher konnten
sie alle Worker sekundenlang belegen, während Chunks warteten.
`profile trace` formatierte die Datei am Ende auf dem Hauptthread (Sekunden ohne Bild bei vielen Ereignissen). Jetzt
nimmt `endFrame` die Ereignisse nur aus den Puffern (`takeTrace`), geschrieben wird auf einem eigenen Thread;
`prof::tracing()` bleibt wahr, bis die Datei fertig ist.
Offen (Worldgen-Bereich): Hydrologie-Kacheln (≈ 1 s) blockieren alle Worker, deren Chunks auf dieselbe Kachel warten;
Abhilfe wäre, Kacheln in Flugrichtung vorab als Hintergrundjob zu bauen.
