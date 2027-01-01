// Console commands and variables of the game.
#include "Game.hpp"
#include "InstanceDemo.hpp"
#include "WorldSearch.hpp"

#include "core/Log.hpp"
#include "core/Paths.hpp"
#include "core/Profiler.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>

namespace game {

namespace {

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

// Parses a coordinate in meters; "~" or "~5" is relative to `current`.
double coord(const std::string& s, double current) {
    if (!s.empty() && s[0] == '~') return current + (s.size() > 1 ? std::stod(s.substr(1)) : 0.0);
    return std::stod(s);
}

} // namespace

void Game::registerCommands() {
    Console& c = *console_;
    using Args = Console::Args;
    // Components are looked up on use: EnTT may move them when other entities are added.
    // --- Commands ---
    c.addCommand(
        "tp", "tp <x> <y> <z> | tp <x> <z> | tp <ort> | tp spawn",
        "Teleport (Meter, ~ = relativ; ohne y auf die Oberflaeche; Ort = Dorf/POI-Name)",
        [this](const Args& a) {
            auto& tr = registry_.get<Transform>(player_);
            const double vs = voxelSize_;
            const dvec3 m = tr.position * vs;
            if (a.size() == 4) {
                teleport(dvec3(coord(a[1], m.x), coord(a[2], m.y), coord(a[3], m.z)) / vs, 0.0);
            } else if (a.size() == 3) {
                const dvec2 p(coord(a[1], m.x) / vs, coord(a[2], m.z) / vs);
                jump(toGround(p));
            } else if (a.size() == 2 && a[1] == "spawn") {
                jump({[](const WorldGenerator& g, const std::atomic<bool>&) { return Landing{g.findSpawn(), 0.0}; }});
            } else if (a.size() == 2) {
                jump(toPlace(a[1], tr.position));
            } else {
                throw std::runtime_error("tp <x> <y> <z> | tp <x> <z> | tp <ort> | tp spawn");
            }
        },
        [this] {
            std::vector<std::string> v{"spawn"};
            for (const auto& p : pois_) v.push_back(p.name);
            return v;
        });
    c.addCommand("pos", "pos", "Position, Blickrichtung, Biom und Startoptionen zum Wiederholen", [this](const Args&) {
            auto& tr = registry_.get<Transform>(player_);
        const double vs = voxelSize_;
        const dvec3 m = tr.position * vs;
        const auto s = generator_->surfaceAt(tr.position.x, tr.position.z);
        const i64vec3 chunk = floorDiv(floorToVoxel(tr.position), static_cast<i64>(CHUNK_SIZE));
        log::info("Position {:.1f} {:.1f} {:.1f} m, Blick {:.0f}/{:.0f} Grad, Biom {}, Chunk {} {} {}, Oberflaeche {:.1f} m", m.x,
                  m.y, m.z, glm::degrees(tr.yaw), glm::degrees(tr.pitch), generator_->surfaceBiome(s.biome).label, chunk.x,
                  chunk.y, chunk.z, s.height * vs);
        log::info("Startoptionen: --pos {:.1f},{:.1f},{:.1f} --look {:.0f},{:.0f} --hour {:.1f}", m.x, m.y, m.z,
                  glm::degrees(tr.yaw), glm::degrees(tr.pitch), hour_);
    });
    c.addCommand("pois", "pois [filter]", "Die 25 naechsten Orte im Umkreis von 3 km", [this](const Args& a) {
        const auto& tr = registry_.get<Transform>(player_);
        int shown = 0;
        for (const auto& p : generator_->pointsOfInterest(tr.position, 3000.0 / voxelSize_)) {
            if (a.size() > 1 && lower(p.name + " " + p.kind).find(lower(a[1])) == std::string::npos) continue;
            const double d = glm::length(dvec2(p.position.x - tr.position.x, p.position.z - tr.position.z)) * voxelSize_;
            if (d > 3000.0 || ++shown > 25) break;
            log::info("{:24} {:14} {:6.0f} m   tp {:.0f} {:.0f} {:.0f}", p.name, p.kind, d, p.position.x * voxelSize_,
                      p.position.y * voxelSize_ + 2, p.position.z * voxelSize_);
        }
    });
    // Nearest biome, micro-biome or place (D-T7); blocking, the map's search panel runs the same search in the background.
    const auto searchQuery = [this](const Args& a, const char* usage) {
        const auto targets = searchTargets(*generator_);
        if (a.size() < 2) {
            log::info("{}", usage);
            for (const SearchTarget& t : targets)
                log::info("  {:22} {}{}", t.name, t.label, t.parent.empty() ? "" : " (in " + t.parent + ")");
            return std::optional<WorldSearch::Result>();
        }
        const SearchTarget* t = findSearchTarget(targets, a[1]);
        if (!t) throw std::runtime_error("Unbekanntes Ziel '" + a[1] + "' (ohne Argument: Liste)");
        const double radiusM = a.size() > 2 ? std::stod(a[2]) * 1000.0 : 5000.0;
        WorldSearch search(*jobs_);
        const WorldSearch::Result r = search.run(*generator_, *t, registry_.get<Transform>(player_).position, radiusM);
        if (!r.found) {
            log::info("{}: kein Vorkommen im Umkreis von {:.1f} km", t->label, radiusM / 1000.0);
            return std::optional<WorldSearch::Result>();
        }
        const dvec3 m = r.position * static_cast<double>(voxelSize_);
        log::info("{}: {} in {:.0f} m bei {:.1f} {:.1f} {:.1f}", t->label, r.name, r.distanceM, m.x, m.y, m.z);
        return std::optional<WorldSearch::Result>(r);
    };
    const auto searchCompletion = [this] {
        std::vector<std::string> v;
        for (const SearchTarget& t : searchTargets(*generator_)) v.push_back(t.name);
        return v;
    };
    c.addCommand(
        "find", "find [ziel] [km]",
        "Naechstes Vorkommen eines Bioms, Mikrobioms oder Orts (Name oder Bezeichnung; ohne Ziel: Liste; Umkreis 5 km)",
        [searchQuery](const Args& a) { searchQuery(a, "find <ziel> [km], Ziele:"); }, searchCompletion);
    c.addCommand(
        "goto", "goto <ziel> [km]", "Zum naechsten Vorkommen eines Bioms, Mikrobioms oder Orts teleportieren (wie find)",
        [this, searchQuery](const Args& a) {
            if (a.size() > 1 && !jumpsWait()) { // the map's search, in the background (D-G61)
                if (!map_->startSearch(a[1], registry_.get<Transform>(player_).position, a.size() > 2 ? std::stof(a[2]) : 5.0f, true))
                    throw std::runtime_error("Unbekanntes Ziel '" + a[1] + "' (ohne Argument: Liste)");
                return;
            }
            if (const auto r = searchQuery(a, "goto <ziel> [km], Ziele:")) teleport(r->position);
        },
        searchCompletion);
    c.addCommand(
        "structures", "structures [filter] | structures show <id> [variante]",
        "Strukturen aus structures.json auflisten (Varianten, Größe) bzw. im Strukturbrowser zeigen (D-T10)",
        [this](const Args& a) {
            if (a.size() > 2 && a[1] == "show") {
                const int i = generator_->structureLibrary().index(a[2]);
                if (i < 0) throw std::runtime_error("Keine Struktur '" + a[2] + "'");
                structureBrowser_->select(i, a.size() > 3 ? std::stoi(a[3]) - 1 : 0);
                return;
            }
            const auto lines = StructureBrowser::list(*generator_, a.size() > 1 ? a[1] : "");
            for (const auto& l : lines) log::info("{}", l);
            log::info("{} Strukturen", lines.size());
        },
        [this] {
            std::vector<std::string> v{"show"};
            const StructureLibrary& lib = generator_->structureLibrary();
            for (size_t i = 0; i < lib.count(); ++i) v.push_back(lib.get(static_cast<int>(i)).id);
            return v;
        });
    c.addCommand("time", "time [stunde]", "Uhrzeit anzeigen oder setzen (0-24)", [this](const Args& a) {
        if (a.size() > 1) hour_ = std::fmod(std::fmod(std::stof(a[1]), 24.0f) + 24.0f, 24.0f);
        log::info("Uhrzeit {:.2f} h{}", hour_, timeRuns_ ? " (laeuft)" : "");
    });
    c.addCommand("strike", "strike [entfernung_m] [richtung_grad] [hold] | strike last",
                 "Blitzeinschlag ausloesen (Richtung 0 = Norden, 90 = Osten); hold haelt den Blitz fuer Bilder an; last nennt den letzten",
                 [this](const Args& a) {
                     if (a.size() > 1 && a[1] == "last") {
                         const LightningStrike& s = sky_.strike();
                         return log::info("Letzter Blitz (Nr. {}): {:.1f} {:.1f} {:.1f}, {:.0f} m entfernt, {}", s.count, s.position.x, s.position.y,
                                          s.position.z, s.distance, s.object ? "in einen Baum oder ein Bauwerk" : "in den Boden");
                     }
                     const float dist = a.size() > 1 ? std::stof(a[1]) : 1500.0f;
                     const float bearing = a.size() > 2 ? std::stof(a[2]) : 0.0f;
                     sky_.forceStrike(dist, bearing, a.size() > 3 && a[3] == "hold");
                     log::info("Blitz in {:.0f} m, Richtung {:.0f} Grad (sobald der Einschlagpunkt gefunden ist)", dist, bearing);
                 });
    c.addCommand("portal", "portal [x y z [richtung] | off]", "Portalblick: Zustand; mit Ort (m) zeigt der naechste Schrein diesen statt seines Ziels (Tests)",
                 [this](const Args& a) {
                     PortalView& v = portalView_;
                     if (a.size() > 3) {
                         player::ShrineSite s;
                         s.name = std::format("Test {} {} {} {}", a[1], a[2], a[3], a.size() > 4 ? a[4] : "0");
                         s.pos = dvec3(std::stod(a[1]), std::stod(a[2]), std::stod(a[3])) / static_cast<double>(voxelSize_);
                         s.yaw = a.size() > 4 ? glm::radians(std::stof(a[4])) : 0.0f;
                         v.test = s;
                     } else if (a.size() > 1) {
                         v.test.reset();
                     }
                     log::info("Portal: {} -> {}, offen {:.0f} %{}", v.from.empty() ? "-" : v.from, v.to.empty() ? "-" : v.to, 100.0f * v.open,
                               v.pending.valid() ? ", Gelaende wird gelesen" : "");
                     if (v.scene && v.scene->shown()) {
                         const auto s = v.scene->stats();
                         log::info("Portalszene: {} Chunks, {} offen, {} ohne GPU-Speicher, {:.1f} MB Bricks", s.chunks, s.open, s.refused,
                                   static_cast<double>(s.bricks) * sizeof(Brick) / 1048576.0);
                     }
                 });
    c.addCommand("bubbles", "bubbles [breath|plunge] [alter_s]", "Blasenquellen auflisten; breath/plunge: Atemzug oder Eintauchen vor der Kamera, so alt wie angegeben",
                 [this](const Args& a) {
                     if (a.size() < 2) return log::info("{}", bubbles_.describe());
                     const float age = a.size() > 2 ? std::stof(a[2]) : 1.0f;
                     bubbles_.test(bubbleFrame(view_.eye, static_cast<float>(ImGui::GetTime())), age, a.size() > 1 && a[1] == "plunge");
                 });
    c.addCommand("wetlens", "wetlens [<alter_s> [hold] | off | rain <0..1>|auto]", "Wasser auf der Linse wie nach dem Auftauchen (D-R38); hold: Zeit anhalten; rain: Regen und Gischt auf der Linse (D-R39); ohne Angabe: Zustand",
                 [this](const Args& a) {
                     if (a.size() > 2 && a[1] == "rain") {
                         lens_.forced = a[2] == "auto" ? -1.0f : std::clamp(std::stof(a[2]), 0.0f, 1.0f);
                         return;
                     }
                     if (a.size() < 2)
                         log::info("Linse: Regen {:.2f} (freier Himmel {:.2f}), Gischt {:.2f} (Wasserfall {:.1f} m), Brandung {:.2f}, nass {:.2f}", lens_.rain, lens_.open, lens_.spray, std::min(lens_.fall, 999.0f), lens_.surf, lens_.wet);
                     if (a.size() < 2)
                         return log::info("Linse: {}, Menge {:.2f}, {}-mal aufgetaucht, zuletzt nach {:.2f} s unter Wasser",
                                          lens_.age < 0.0f ? std::string("trocken") : std::format("seit {:.2f} s nass", lens_.age), lens_.much, lens_.times, lens_.last);
                     lens_.hold = a.size() > 2 && a[2] == "hold";
                     lens_.much = 1.0f;
                     lens_.age = a[1] == "off" ? -1.0f : std::stof(a[1]);
                 });
    c.addCommand("lift", "lift [x z]", "Auftrieb der Luft ueber dem Gelaende (D-W23): > 0 Stau, < 0 Foehn, und seine Wirkung am Ort",
                 [this](const Args& a) {
                     dvec3 p = registry_.get<Transform>(player_).position * static_cast<double>(voxelSize_);
                     if (a.size() > 2) p.x = std::stod(a[1]), p.z = std::stod(a[2]);
                     const float l = orography_.liftAt(dvec2(p.x, p.z));
                     const AtmosphereState& r = weather_.base();
                     AtmosphereState s = r;
                     if (weather_.orography()) Orography::apply(s, l, orography_.params);
                     log::info("Auftrieb bei {:.0f} {:.0f}: {:.0f} m (Karte bis {:.0f} m{}) | Bedeckung {:.2f} -> {:.2f}, Regen {:.2f} -> "
                               "{:.2f}, Temperatur {:+.1f} C, Feuchte {:.0f} -> {:.0f} %",
                               p.x, p.z, l, orography_.strongest(), weather_.orography() ? "" : ", aus: manuelles Wetter",
                               r.cloudCover, s.cloudCover, std::max(r.rain, r.snow), std::max(s.rain, s.snow),
                               s.temperature - r.temperature, r.humidity * 100.0f, s.humidity * 100.0f);
                     // Clouds of single mountains (D-W31).
                     const MountainClouds& m = mountainClouds_;
                     log::info("Bergwolken: Fahnen {:.2f}, Baender {:.2f} | Tal {:.0f} m, Hoehenunterschied {:.0f} m, {} Gipfel",
                               m.bannerStrength(weather_.state()), m.bandStrength(weather_.state()), m.valley(), m.relief(), m.peaks().size());
                     for (const auto& q : m.peaks())
                         log::info("  Gipfel {:.0f} {:.0f}, {:.0f} m, Fahne {:.2f}", q.xz.x, q.xz.y, q.y, q.strength);
                 });
    c.addCommand("mood", "mood", "Stimmung am Ort (D-W32): Nebelschleier, Dunst im Wald, Tau, Gluehwuermchen",
                 [this](const Args&) {
                     const AtmosphereState& s = weather_.state();
                     const dvec3 p = registry_.get<Transform>(player_).position * static_cast<double>(voxelSize_);
                     log::info("Stimmung: Feuchte {:.2f}, Kronen {:.2f}, nasser Boden {:.2f} (Karte {:.0f} %) | Sonne {:.1f} Grad {}, {:.1f} C, Sommer {:.2f}",
                               placeMood_.moisture(), placeMood_.canopy(), placeMood_.wetAt(dvec2(p.x, p.z)), placeMood_.wetShare() * 100.0f,
                               placeAir_.sunElevation, placeAir_.morning ? "steigend" : "sinkend", placeAir_.temperature, placeAir_.summer);
                     log::info("  Nebelschleier {:.2f}, Dunst {:.4f} 1/m, Tau {:.2f}, Gluehwuermchen {:.2f} ({} Plaetze, {} leuchten), Leuchtpilze {:.2f}",
                               placeMood_.mist(s, placeAir_), placeMood_.haze(s, placeAir_), placeMood_.dew(s, placeAir_),
                               placeMood_.fireflies(s, placeAir_), placeMood_.homes(), flies_.size(),
                               placeMood_.mushrooms(s, placeAir_));
                 });
    c.addCommand("waves", "waves [x z]", "Wellen auf offenem Wasser (D-W40): Streichlaenge und Wellenhoehe am Spieler oder bei x z (m)",
                 [this](const Args& a) {
                     const dvec3 p = registry_.get<Transform>(player_).position * static_cast<double>(voxelSize_);
                     const dvec2 at = a.size() > 2 ? dvec2(std::stod(a[1]), std::stod(a[2])) : dvec2(p.x, p.z);
                     const float wind = glm::length(sky_.wind().localMean(dvec3(at.x, p.y, at.y))), fetch = waves_.fetchAt(at);
                     size_t cells = 0;
                     for (const u8 w : wavesWater_) cells += w != 0;
                     log::info("Wellen: Wind {:.1f} m/s, freies Wasser windaufwaerts {:.0f} m, Wellen {:.2f} m hoch und {:.1f} m lang | Wasser auf {:.0f} % der Karte",
                               wind, fetch, Waves::height(wind, fetch), Waves::length(wind, fetch),
                               100.0 * static_cast<double>(cells) / static_cast<double>(std::max<size_t>(wavesWater_.size(), 1)));
                     if (const auto m = surf_.map()) log::info("Brandung (D-R33): Duenung des offenen Meeres {:.1f} m, hoechste Welle ringsum {:.1f} m", m->swell, m->highest);
                     else log::info("Brandung (D-R33): keine in der Naehe");
                 });
    c.addCommand("night", "night [meteor [hold]]", "Nachthimmel (D-W41): Mondphase, naechster Voll- und Neumond, Sternschnuppen; meteor laesst eine in Blickrichtung fallen",
                 [this](const Args& a) {
                     if (a.size() > 1 && a[1] == "meteor") sky_.meteors().spawn(view_.forward, a.size() > 2 && a[2] == "hold");
                     const double t = weather_.gameTime(hour_);
                     const NightSkyParams& n = sky_.nightSky;
                     const float p = sky_.moonPhase;
                     auto nights = [&](float phase) { return (phase - p + (phase <= p ? 1.0f : 0.0f)) * n.moonDays; };
                     log::info("Nachthimmel: Tag {}, {} (Phase {:.2f}), Mond {:.0f} Grad hoch | Vollmond in {:.1f} Tagen, Neumond in {:.1f} Tagen",
                               static_cast<int>(t / 24.0), NightSkyParams::moonName(p), p, glm::degrees(std::asin(sky_.moonDirection(hour_).y)), nights(0.5f), nights(1.0f));
                     float rate = 0.0f;
                     const NightSkyParams::Stream* s = n.stream(sky_.yearPhase(), &rate);
                     log::info("  Sternschnuppen: {:.1f} je Minute, Strom: {}", n.meteors * (n.sporadic + rate), s ? std::format("{} ({:.1f} je Minute)", s->name, rate) : std::string("keiner"));
                 });
    c.addCommand("eclipse", "eclipse [solar | lunar] [stunden von der mitte] [hold] | end",
                 "Finsternisse (D-W57): die naechsten; solar/lunar zeigt jetzt eine (-3 .. 3 Stunden von ihrer Mitte), hold haelt sie an",
                 [this](const Args& a) {
                     const double t = weather_.gameTime(hour_);
                     const NightSkyParams& n = sky_.nightSky;
                     if (a.size() > 1) {
                         const int kind = a[1] == "solar" ? 1 : a[1] == "lunar" ? 2 : 0;
                         if (!kind && a[1] != "end") return log::warn("eclipse: solar, lunar oder end");
                         sky_.testEclipse(kind, a.size() > 2 && a[2] != "hold" ? std::stof(a[2]) : 0.0f, a.back() == "hold");
                         sky_.setMoonTime(t, animTime_ < 0.0f || phenologyMode_ >= 2.0f);
                     }
                     const Sky::EclipseLight e = sky_.eclipse(hour_);
                     log::info("Finsternis: Sonne {:.1f} % frei, Mond zu {:.0f} % im Erdschatten", 100.0f * e.sun, 100.0f * e.moon);
                     const int from = n.halfMoon(sky_.moonStart(), t);
                     for (int k = from, found = 0; k < from + 120 && found < 6; ++k) {
                         const NightSkyParams::Eclipse kind = n.eclipseAt(k);
                         const double at = n.eclipseTime(sky_.moonStart(), k);
                         if (kind == NightSkyParams::Eclipse::None || at < t - 3.0) continue;
                         ++found;
                         log::info("  {} {}finsternis: Tag {}, {:02}:{:02} Uhr (in {:.1f} Tagen)", kind == NightSkyParams::Eclipse::Total ? "totale" : "teilweise", k & 1 ? "Mond" : "Sonnen",
                                   static_cast<int>(at / 24.0), static_cast<int>(std::fmod(at, 24.0)), static_cast<int>(at * 60.0) % 60, (at - t) / 24.0);
                     }
                 });
    c.addCommand("afterrain", "afterrain [wasser 0..1] [feuchter waldboden 0..1]", "Nach dem Regen (D-W39): Tropfen aus Kronen und Traufen, Trocknen, Dampf; Zahlen setzen den Zustand",
                 [this](const Args& a) {
                     if (a.size() > 1) afterRain_.set(std::stof(a[1]), a.size() > 2 ? std::stof(a[2]) : 1.0f);
                     log::info("Nach dem Regen: Tropfen {:.2f}, Waldboden feucht {:.2f}, Dampf {:.2f} | Naesse {:.2f}, Regen {:.2f}, Sonne {:.1f} Grad, {:.1f} C",
                               afterRain_.dripping(), afterRain_.damp(), afterRain_.steam(), weather_.state().wetness, weather_.state().rain,
                               placeAir_.sunElevation, placeAir_.temperature);
                 });
    c.addCommand("heat", "heat [devil [entfernung_m] [richtung_grad] [hold]]", "Hitze am Ort (D-W38); devil setzt einen Staubwirbel, hold haelt ihn fuer Bilder fest",
                 [this](const Args& a) {
                     const dvec3 p = registry_.get<Transform>(player_).position * static_cast<double>(voxelSize_);
                     if (a.size() > 1 && a[1] == "devil") {
                         const double dist = a.size() > 2 ? std::stod(a[2]) : 25.0, dir = glm::radians(a.size() > 3 ? std::stod(a[3]) : 0.0);
                         heat_.spawn(dvec2(p.x + std::sin(dir) * dist, p.z - std::cos(dir) * dist), a.size() > 4 && a[4] == "hold",
                                     [this](dvec2 xz) { return dustSoil(xz); });
                     }
                     const Heat::Soil s = dustSoil(dvec2(p.x, p.z));
                     const Heat::Devil& d = heat_.devil();
                     log::info("Hitze {:.2f}, Flimmern {:.2f}, Dunst x{:.2f} | {:.1f} C, Sonne {:.1f} Grad, loser Boden {:.2f} | Staubwirbel: {}",
                               heat_.strength(), heat_.shimmer(), heat_.haze(), placeAir_.temperature, placeAir_.sunElevation, s.dust,
                               d.alive ? std::format("{:.0f} {:.0f} {:.0f}, {:.1f} m breit, {:.0f} m hoch, Staerke {:.2f}", d.foot.x, d.foot.y, d.foot.z,
                                                     2.0f * d.radius, d.height, d.strength)
                                       : std::string("keiner"));
                 });
    c.addCommand("sandstorm", "sandstorm [entfernung_m [hold]] | end", "Sandsturm (D-W42): Lage am Ort; eine Zahl laesst einen in dieser Entfernung heranziehen (negativ: schon da), hold haelt ihn fest",
                 [this](const Args& a) {
                     const dvec3 p = registry_.get<Transform>(player_).position * static_cast<double>(voxelSize_);
                     if (a.size() > 1 && a[1] == "end") sandStorm_.end();
                     else if (a.size() > 1) sandStorm_.spawn(dvec2(p.x, p.z), weather_.base().windDir, std::stof(a[1]), a.size() > 2 && a[2] == "hold");
                     log::info("Sandsturm: {} | trockene Gegend {:.2f}, loser Boden {:.2f}, {:.2f} Stuerme je Tag, {:.1f} C",
                               !sandStorm_.alive() ? std::string("keiner")
                               : sandStorm_.past() < 0.0f ? std::format("Wand noch {:.0f} m entfernt", -sandStorm_.past())
                                                          : std::format("Wand vor {:.0f} m vorbeigezogen, Dichte hier {:.2f}", sandStorm_.past(), sandStorm_.inside()),
                               sandStorm_.dryness(), sandStorm_.loose(), sandStorm_.perDay(), placeAir_.temperature);
                 });
    c.addCommand("dunes", "dunes [m | +m]", "Wanderduenen (D-G51): wie weit sie gewandert sind; eine Zahl setzt es (Meter in Windrichtung)", [this](const Args& a) {
        if (a.size() > 1) duneMotion_.distance = (a[1][0] == '+' || a[1][0] == '-' ? duneMotion_.distance : 0.0) + std::stod(a[1]);
        const dvec3 p = registry_.get<Transform>(player_).position;
        const float wind = weather_.state().windSpeed;
        log::info("Duenen: {:.1f} m gewandert, {:.2f} m je Tag bei {:.1f} m/s | hier beweglich {:.2f} | Chunks im Rueckstand: {}", duneMotion_.distance,
                  duneMotion_.perDay * duneMotion_.rate(wind), wind, generator_->movingSand(p.x, p.z), world_->stats().staleChunks);
    });
    registerBodyCommands();
    registerHurricaneCommands();
    registerTideCommands();
    registerStormCommands();
    registerAvalancheCommands();
    registerRiverCommands();
    c.addCommand("tornado", "tornado [entfernung_m [richtung_grad]] [hold] | end", "Wirbelsturm, ueber Wasser eine Wasserhose (D-W43): Zahlen setzen einen, hold haelt ihn dort fest",
                 [this](const Args& a) {
                     const dvec3 p = registry_.get<Transform>(player_).position * static_cast<double>(voxelSize_);
                     const auto ground = [this](dvec2 xz) { return tornadoGround(xz); };
                     if (a.size() > 1 && a[1] == "end") tornado_.end();
                     else if (a.size() > 1) {
                         const bool hold = a.back() == "hold";
                         const double dist = std::stod(a[1]), dir = glm::radians(a.size() > (hold ? 3u : 2u) ? std::stod(a[2]) : 0.0);
                         const vec2 wind = sky_.wind().mean();
                         const float speed = glm::length(wind);
                         tornado_.spawn(dvec2(p.x + std::sin(dir) * dist, p.z - std::cos(dir) * dist),
                                        speed > 0.5f ? wind * (std::clamp(0.7f * speed, 4.0f, 13.0f) / speed) : vec2(4.0f, 0.0f), hold, tornadoPlace(), ground);
                     }
                     const Tornado::Look& l = tornado_.look();
                     const vec2 v = tornado_.vortex().at(dvec2(p.x, p.z));
                     if (!tornado_.alive()) log::info("Wirbelsturm: keiner");
                     else log::info("Wirbelsturm: {} bei {:.0f} {:.0f} {:.0f}, {:.0f} m entfernt, {:.0f} m breit am Boden, {:.0f} % herabgewachsen, Wind davon hier {:.1f} m/s",
                                    l.water > 0.5f ? "Wasserhose" : "Tornado", l.foot.x, l.foot.y, l.foot.z, glm::length(dvec2(l.foot.x - p.x, l.foot.z - p.z)),
                                    2.0f * l.radius, 100.0f * l.reach, glm::length(v));
                 });
    c.addCommand("wind", "wind [x z]", "Wind (Mittel und Boeen) an der Position des Spielers oder bei x z (m)",
                 [this](const Args& a) {
                     const Transform& tr = registry_.get<Transform>(player_);
                     dvec3 p = tr.position * static_cast<double>(voxelSize_);
                     if (a.size() > 2) p = dvec3(std::stod(a[1]), p.y, std::stod(a[2]));
                     const WindField& w = sky_.wind();
                     const vec3 v = w.at(p);
                     const float speed = glm::length(v), mean = glm::length(w.localMean(p)), region = glm::length(w.mean());
                     // Compass direction the wind blows to (0 = north/-z, 90 = east/+x), as in weather.json.
                     const float dir = std::fmod(glm::degrees(std::atan2(v.x, -v.z)) + 360.0f, 360.0f);
                     log::info("Wind bei {:.0f} {:.0f}: {:.1f} m/s nach {:.0f} Grad (Mittel {:.1f} m/s, Gelaende x{:.2f}, Boe x{:.2f}, "
                               "Boeigkeit {:.2f}), {} Koerper druecken Pflanzen weg",
                               p.x, p.z, speed, dir, mean, mean / std::max(region, 1e-3f), speed / std::max(mean, 1e-3f), w.gustiness(), sky_.pusherCount());
                 });
    c.addCommand("phenology", "phenology [hoehe_m]",
                 "Jahreszeit der Vegetation (D-W17) am Spieler oder in einer Hoehe: Laub, Faerbung, Bluete, Gras, Laubstreu",
                 [this](const Args& a) {
                     const WeatherSim* sim = weather_.simulation();
                     if (!sim || !sim->loaded()) {
                         log::warn("phenology: keine Wettersimulation geladen");
                         return;
                     }
                     const double t = weather_.gameTime(hour_);
                     // Heights in world meters; the simulation counts them from the climate datum (D-W19).
                     const float playerAlt = static_cast<float>(registry_.get<Transform>(player_).position.y * voxelSize_);
                     const float alt = a.size() > 1 ? std::stof(a[1]) : playerAlt;
                     const WeatherSim::Info in = sim->info();
                     log::info("Vegetation: Tag {}/{} ({}), Jahresphase {:.2f}, Trockenheit {:.2f}", in.dayOfYear + 1,
                               in.daysPerYear, in.season, sim->yearPhase(t), sim->drought());
                     const PhenologyParams& pp = sim->phenologyParams();
                     auto line = [&](float h) {
                         const Phenology p = sim->phenology(t, h - climateDatum_);
                         log::info("  {:5.0f} m: Laub {:.2f} (Austrieb {:.2f}, Faerbung {:.2f}), Bluete {:.2f}, Gras braun {:.2f}, "
                                   "Streu {:.1f} cm (Alter {:.2f} J) | GDD {:.0f} CDD {:.0f}",
                                   h, p.leafCover, p.leafOut, p.autumn, p.bloom, p.grassDry, p.litterDepth(pp) * 100.0f,
                                   p.litterAge, p.gdd, p.cdd);
                     };
                     line(alt);
                     if (a.size() <= 1)
                         for (int i = 0; i < PhenologyProfile::SIZE; ++i)
                             line(climateDatum_ + pp.bandBase + pp.bandStep * static_cast<float>(i));
                 });
    c.addCommand("forecast", "forecast [flash <km> [richtung_grad] [hold]]",
                 "Wetter vorhersehen (D-W53): Luftdruck und Aussicht auf den kommenden Tag; flash zeigt das Wetterleuchten eines fernen Gewitters (Tests)",
                 [this](const Args& a) {
                     if (a.size() > 2 && a[1] == "flash") {
                         const float dir = glm::radians(a.size() > 3 ? std::stof(a[3]) : 270.0f);
                         sky_.forceFarFlash({vec2(std::sin(dir), -std::cos(dir)), std::stof(a[2]) * 1000.0f}, a.size() > 4 && a[4] == "hold");
                         return;
                     }
                     const WeatherSim* sim = weather_.simulation();
                     if (!sim || !sim->loaded()) return log::info("Keine Wettersimulation");
                     const WeatherOutlook o = sim->outlook();
                     log::info("{}{}", pressureText(o), weather_.source() == WeatherController::Source::Simulation ? "" : " (die Simulation bestimmt das Wetter gerade nicht)");
                     for (const std::string& line : outlookText(o, hour_)) log::info("  {}", line);
                 });
    c.addCommand("weather", "weather [sim|schedule|<voreinstellung>|day <n>]",
                 "Wetterquelle waehlen oder Zustand der Simulation anzeigen (Tag, Jahreszeit, Lage, Temperatur, Boden)",
                 [this](const Args& a) {
                     if (a.size() > 2 && a[1] == "day") weather_.setDay(std::stoi(a[2]));
                     else if (a.size() > 1 && a[1] == "sim") weather_.useSimulation();
                     else if (a.size() > 1 && a[1] == "schedule") weather_.useSchedule();
                     else if (a.size() > 1) weather_.usePreset(weather_.presetIndex(a[1]));
                     const AtmosphereState& w = weather_.state();
                     const char* sources[] = {"Tagesablauf", "Voreinstellung", "Manuell", "Simulation"};
                     log::info("Wetter: Quelle {}, Tag {} {:.2f} h", sources[static_cast<int>(weather_.source())],
                               weather_.day(), hour_);
                     if (const WeatherSim* sim = weather_.simulation(); sim && sim->loaded()) {
                         const WeatherSim::Info in = sim->info();
                         log::info("  Simulation: Tag {}/{} ({}), Lage {} bis {:.1f} h, danach {}, {:.1f} C am Talboden",
                                   in.dayOfYear + 1, in.daysPerYear, in.season, in.regime, in.regimeEnds, in.nextRegime,
                                   in.temperature);
                         const WeatherSim::LocalClimate& c = sim->climate();
                         log::info("  Klima am Ort (D-W19): {:.1f} C +-{:.1f} C, {:.0f} mm, Breite {:.1f}, Jahreszeit-Phase {:.2f}",
                                   c.meanTemp, c.seasonAmp, c.precipitation, c.latitude, sim->seasonPhase(weather_.gameTime(hour_)));
                         const double now = weather_.gameTime(hour_);
                         log::info("  Regenzeit (D-W30): Regen der Jahreszeit x{:.2f}, Monsun {:.2f} (Ort {:.2f}), Tag/Nacht +-{:.1f} C bei klarem Himmel",
                                   sim->rainSeason(now), sim->monsoonAt(now), c.monsoon, sim->dailyAmplitude(now));
                     }
                     log::info("  Zustand: Regen {:.2f}, Schnee {:.2f}, Naesse {:.2f}, Schneedecke {:.2f}, Schneegrenze {:.0f} m, "
                               "Feuchte {:.0f} %, Wind {:.1f} m/s, Wolken {:.2f}, Nebel {:.4f}",
                               w.rain, w.snow, w.wetness, w.snowCover, w.snowLine, w.humidity * 100.0f, w.windSpeed,
                               w.cloudCover, w.fogDensity);
                     log::info("  Pegel (D-W51): {:+.2f} m, letzte Flut bis {:.2f} m; die Fluesse hier stehen bei {:+.1f} m, Chunks im Rueckstand {}", w.waterStage, w.waterMark,
                               generator_->waterStage(), world_->stats().staleChunks);
                     log::info("  Sturmflut (D-W55): {:.2f} m, letzte bis {:.2f} m; das Meer hier steht {:.1f} m ueber normal", w.seaRise, w.seaMark, generator_->seaRise());
                     // Sun path (D-W14): sunrise, sunset and noon elevation of this day.
                     float rise = -1.0f, set = -1.0f;
                     for (float h = 0.0f; h < 24.0f; h += 1.0f / 60.0f) {
                         const bool up = sky_.sunDirection(h).y > 0.0f, upNext = sky_.sunDirection(h + 1.0f / 60.0f).y > 0.0f;
                         if (!up && upNext) rise = h;
                         if (up && !upNext) set = h;
                     }
                     auto hm = [](float h) {
                         return h < 0.0f ? std::string("--:--") : std::format("{:02}:{:02}", static_cast<int>(h), static_cast<int>(h * 60.0f) % 60);
                     };
                     log::info("  Sonne: Jahresphase {:.2f}, Aufgang {}, Untergang {}, mittags {:.0f} Grad hoch, jetzt {:.0f} Grad",
                               sky_.yearPhase(), hm(rise), hm(set), glm::degrees(std::asin(sky_.sunDirection(12.0f).y)),
                               glm::degrees(std::asin(sky_.sunDirection(hour_).y)));
                     // Fronts (D-W13): what is coming from upstream (negative km) and what has passed.
                     const FrontProfile fp = weather_.frontProfile(hour_);
                     std::string line;
                     for (int km : {-30, -20, -10, -5, 0, 5, 10, 20, 30}) {
                         const int i = std::clamp(static_cast<int>(std::lround(km * 1000.0f / fp.step + (FrontProfile::SIZE - 1) * 0.5f)),
                                                  0, FrontProfile::SIZE - 1);
                         line += std::format(" {:+d} km: Wolken {:.2f} Regen {:.2f} |", km, fp.samples[i].cover, fp.samples[i].rain);
                     }
                     log::info("  Front (stromauf -, Zug nach ({:.2f}, {:.2f})):{}", fp.axis.x, fp.axis.y, line);
                 });
    // Weather fields as console variables: setting one switches to the manual weather (as the F1 sliders) and jumps
    // there without blending, so scripts and screenshots see it at once.
    for (const std::string& name : atmosphereFieldNames()) {
        c.addVar(
            "weather." + name, "Wetterfeld " + name + " (setzen = manuelles Wetter, sofort)",
            [this, name] {
                AtmosphereState s = weather_.state();
                return std::format("{:.4g}", *atmosphereField(s, name));
            },
            [this, name](const std::string& v) {
                *atmosphereField(weather_.manual(), name) = std::stof(v);
                weather_.snap(hour_);
                return true;
            });
    }
    c.addCommand("front", "front test <km> | front off",
                 "Fronten (D-W13): Testfront mit Regenwolken <km> stromauf (unabhaengig von der Wetterquelle) bzw. aus",
                 [this](const Args& a) {
                     if (a.size() > 2 && a[1] == "test") weather_.setFrontTest(std::stof(a[2]));
                     else weather_.setFrontTest(0.0f);
                 });
    c.addCommand("seed", "seed [zahl]", "Seed anzeigen oder setzen (baut die Welt neu)", [this](const Args& a) {
        if (a.size() > 1) setAssetPatch("worldgen.seed", std::to_string(std::stoll(a[1])));
        log::info("Seed {}", generator_->seed());
    });
    auto materialNames = [this] {
        std::vector<std::string> v;
        for (size_t i = 1; i < materials_->count(); ++i) v.push_back(materials_->get(static_cast<MaterialId>(i)).name);
        return v;
    };
    c.addCommand(
        "give", "give <material> [platz 1-9]", "Baumaterial auf einen Platz legen (Standard: aktueller Platz)",
        [this](const Args& a) {
            if (a.size() < 2) throw std::runtime_error("give <material> [platz]");
            const MaterialId m = materials_->find(a[1]);
            if (m == AIR) throw std::runtime_error("Unbekanntes Material " + a[1] + " (materials listet alle)");
            const int slot = a.size() > 2 ? std::clamp(std::stoi(a[2]), 1, 9) - 1 : buildIndex_;
            if (slot >= static_cast<int>(buildMaterials_.size())) buildMaterials_.resize(slot + 1, m);
            buildMaterials_[slot] = m;
            buildIndex_ = slot;
            log::info("Platz {}: {}", slot + 1, a[1]);
        },
        materialNames);
    c.addCommand("materials", "materials [filter]", "Materialien auflisten", [this](const Args& a) {
        std::string line;
        for (size_t i = 1; i < materials_->count(); ++i) {
            const auto& m = materials_->get(static_cast<MaterialId>(i));
            if (a.size() > 1 && m.name.find(a[1]) == std::string::npos) continue;
            line += m.name + "  ";
            if (line.size() > 100) {
                log::info("{}", line);
                line.clear();
            }
        }
        if (!line.empty()) log::info("{}", line);
    });
    c.addCommand("reload", "reload", "Assets neu laden (nur Farben: ohne Neugenerierung, sonst Welt neu aufbauen)",
                 [this](const Args&) { reloadAssets(false); });
    c.addCommand("regen", "regen", "Welt neu generieren (Bearbeitungen bleiben)", [this](const Args&) { reloadAssets(true); });
    c.addCommand(
        "patches", "patches [diff|write] [datei] [ja]",
        "Laufzeit-Patches (set datei.pfad wert) anzeigen; diff = Änderung an den Asset-Dateien zeigen; write = Diff "
        "zeigen, 'write ... ja' schreibt ihn in die Dateien (Formatierung und Kommentare bleiben)",
        [this](const Args& a) {
            const std::string mode = a.size() > 1 ? a[1] : "";
            if (mode.empty()) {
                if (patches_.empty()) log::info("Keine Patches");
                for (const auto& [key, value] : patches_) log::info("{} = {}", key, value.dump());
                return;
            }
            if (mode != "diff" && mode != "write") throw std::runtime_error("patches [diff|write] [datei] [ja]");
            const bool confirm = a.size() > 2 && a.back() == "ja";
            const std::string file = a.size() > 2 && a[2] != "ja" ? a[2] : "";
            const auto plan = planPatchWrite(file);
            if (plan.empty()) {
                log::info("Keine Patches{}", file.empty() ? "" : " für " + file + ".json");
                return;
            }
            std::string all;
            for (const auto& w : plan) all += w.file + "\n" + w.text;
            const size_t fingerprint = std::hash<std::string>{}(all);
            if (mode == "diff" || !confirm) {
                for (const auto& w : plan) {
                    if (w.diff.empty()) log::info("{}.json: {} Patch(es) entsprechen schon der Datei", w.file, w.keys.size());
                    else
                        for (size_t pos = 0, nl; pos < w.diff.size(); pos = nl + 1) {
                            nl = w.diff.find('\n', pos);
                            if (nl == std::string::npos) nl = w.diff.size();
                            log::info("{}", w.diff.substr(pos, nl - pos));
                        }
                }
                if (mode == "write") {
                    shownPatchWrite_ = fingerprint;
                    log::info("Schreiben mit: patches write {}{}ja", file, file.empty() ? "" : " ");
                }
                return;
            }
            if (shownPatchWrite_ != fingerprint)
                throw std::runtime_error("Erst 'patches write" + (file.empty() ? "" : " " + file) +
                                         "' ausführen und den Diff ansehen (Patches oder Dateien haben sich geändert)");
            for (const auto& w : plan) {
                const std::filesystem::path path = paths::asset(w.file + ".json");
                if (!w.diff.empty()) {
                    const std::filesystem::path tmp = path.string() + ".tmp";
                    {
                        std::ofstream o(tmp, std::ios::binary | std::ios::trunc);
                        o << w.text;
                        if (!o) throw std::runtime_error("Schreiben fehlgeschlagen: " + tmp.string());
                    }
                    std::filesystem::rename(tmp, path);
                    log::info("{} geschrieben ({} Patch(es))", path.string(), w.keys.size());
                }
                // Now part of the file: no longer a patch (the file watcher reloads with the same values).
                std::erase_if(patches_, [&](const auto& p) {
                    return std::find(w.keys.begin(), w.keys.end(), p.first) != w.keys.end();
                });
            }
            shownPatchWrite_ = 0;
        },
        [] { return std::vector<std::string>{"diff", "write"}; });
    c.addCommand("unset", "unset <datei.pfad|all>", "Laufzeit-Patch entfernen und neu laden", [this](const Args& a) {
        if (a.size() < 2) throw std::runtime_error("unset <datei.pfad|all>");
        if (a[1] == "all") patches_.clear();
        else {
            const auto dot = a[1].find('.');
            std::string key = a[1].substr(0, dot) + ":/" + (dot == std::string::npos ? "" : a[1].substr(dot + 1));
            std::replace(key.begin() + static_cast<long>(key.find(':')), key.end(), '.', '/');
            const auto n = patches_.size();
            std::erase_if(patches_, [&](const auto& p) { return p.first == key; });
            if (patches_.size() == n) throw std::runtime_error("Kein Patch " + a[1]);
        }
        reloadAssets(false);
    });
    c.addCommand("fly", "fly", "Fliegen an/aus", [this](const Args&) {
        auto& pc = registry_.get<PlayerControl>(player_);
        pc.flying = !pc.flying;
        log::info("Fliegen {}", pc.flying ? "an" : "aus");
    });
    c.addCommand("noclip", "noclip", "Noclip an/aus", [this](const Args&) {
        auto& pc = registry_.get<PlayerControl>(player_);
        pc.noclip = !pc.noclip;
        if (pc.noclip) pc.flying = true;
        log::info("Noclip {}", pc.noclip ? "an" : "aus");
    });
    c.addCommand("screenshot", "screenshot [datei.bmp] [ui]", "Screenshot (mit 'ui' inklusive Oberflaeche)", [this](const Args& a) {
        const auto stamp = std::chrono::system_clock::now().time_since_epoch().count();
        const std::string file = a.size() > 1 && a[1] != "ui" ? a[1] : "screenshot_" + std::to_string(stamp) + ".bmp";
        const bool ui = std::find(a.begin() + 1, a.end(), "ui") != a.end();
        std::error_code ec;
        if (std::filesystem::path(file).has_parent_path())
            std::filesystem::create_directories(std::filesystem::path(file).parent_path(), ec);
        renderer_.requestScreenshot(file, ui);
        console_->waitFor([this] { return !renderer_.screenshotPending(); }, "screenshot", 60.0);
    });
    c.addCommand(
        "map", "map [ebene]", "Karte oeffnen/schliessen, optional mit Ebene",
        [this](const Args& a) {
            if (a.size() > 1) {
                const auto layer = parseMapLayer(a[1]);
                if (!layer) throw std::runtime_error("Unbekannte Ebene " + a[1]);
                map_->params().layer = *layer;
                setMapOpen(true);
            } else {
                setMapOpen(!map_->fullscreen());
            }
        },
        [] {
            std::vector<std::string> v;
            for (int i = 0; i < static_cast<int>(MapLayer::Count); ++i) v.push_back(mapLayerId(static_cast<MapLayer>(i)));
            return v;
        });
    c.addCommand("quit", "quit", "Spiel beenden", [this](const Args&) { quit_ = true; });
    c.addCommand("stats", "stats", "Welt- und GPU-Statistik", [this](const Args&) {
        const World::Stats st = world_->stats();
        const auto gs = gpuWorld_.stats();
        std::string per;
        for (int l = 0; l < world_->settings().levels; ++l) per += std::to_string(st.chunks[l]) + " ";
        log::info("Ebenen fertig {}/{} (auf Ziel {}), Jobs {}, Chunks je Ebene {}, GPU-Chunks {}, erzeugt {}", st.committedLevels,
                  world_->settings().levels, st.syncedLevels, st.pendingJobs, per, st.gpuChunks, st.chunksGenerated);
        log::info("Bricks {}/{} ({:.0f}%), Records {}/{}, Upload offen {:.1f} MB, ohne GPU-Speicher {}{}", gs.bricksUsed,
                  gs.bricksCapacity, 100.0 * gs.bricksUsed / std::max(1u, gs.bricksCapacity), gs.recordsUsed,
                  gs.recordsCapacity, gs.pendingBytes / 1048576.0, st.waitingForGpu, gs.outOfMemory ? ", GPU-SPEICHER VOLL" : "");
        log::info("{:.0f} FPS, GPU {:.2f} ms, Aufloesung {}x{}, Bearbeitete Chunks {}", 1000.0 / std::max(1e-3, lastFrameMs_),
                  renderer_.gpuFrameMs(), renderer_.renderExtent().width, renderer_.renderExtent().height, st.modifiedChunks);
        std::map<std::string, int> perMat;
        std::map<int, int> perLevel;
        const auto lights = gpuWorld_.lights();
        for (const auto& l : lights) {
            perMat[materials_->get(l.material).name]++;
            perLevel[l.level]++;
        }
        std::string mats, levels;
        for (const auto& [name, n] : perMat) mats += std::format(" {} {}", name, n);
        for (const auto& [level, n] : perLevel) levels += std::format(" E{} {}", level, n);
        std::string passes; // of the last frame (the F1 window smooths over many frames)
        for (const auto& [name, ms] : renderer_.gpuPasses()) passes += std::format("{} {:.1f}  ", name, ms);
        log::info("GPU letztes Bild (ms): {}", passes);
        log::info("Belichtung {:.3f}, Szenenhelligkeit {:.4f}, beleuchteter Bildanteil {:.3f}", renderer_.exposure(),
                  renderer_.averageLuminance(), renderer_.litShare());
        log::info("Leuchtende Voxel: {} Kaesten ({} ;{} ), {} direkt abgetastet", lights.size(), mats, levels,
                  renderer_.lightCount());
    });

    // Dynamic voxel instances (D-R3): test animals for the renderer.
    auto demo = std::make_shared<std::unique_ptr<InstanceDemo>>();
    c.addCommand("instances", "instances [demo n [hoehe] | off]", "Dynamische Voxel-Instanzen: Test-Tiere vor der Kamera (auf der Welthoehe in m statt am Boden, z. B. ueber Wasser)",
                 [this, demo](const Args& a) {
                     if (a.size() > 1 && a[1] == "demo") {
                         if (!*demo) *demo = std::make_unique<InstanceDemo>(renderer_, *materials_, *world_, voxelSize_);
                         const auto& tr = registry_.get<Transform>(player_);
                         std::optional<double> floor;
                         if (a.size() > 3) floor = std::stod(a[3]) / voxelSize_;
                         (*demo)->start(tr.position, tr.yaw, a.size() > 2 ? std::stoi(a[2]) : 6, floor);
                     } else if (a.size() > 1 && a[1] == "off") {
                         if (*demo) (*demo)->stop();
                     }
                     log::info("Instanzen: {} gezeichnet, {} Modelle", renderer_.instanceCount(), renderer_.voxelModelCount());
                 });

    // --- Variables ---
    c.bindFloat("time.hour", "Uhrzeit", hour_, 0.0f, 24.0f);
    c.bindBool("time.run", "Zeit laeuft", timeRuns_);
    c.bindFloat("time.speed", "Spielstunden pro echte Minute", timeSpeed_, 0.0f, 600.0f);
    c.bindFloat("renderer.fov", "Sichtfeld (Grad)", fovDeg_, 30.0f, 120.0f);
    c.addVar(
        "teleport.background", "Teleport: 1 = das Bild laeuft weiter, bis das Ziel bekannt ist, 0 = warten, -1 = nur in Skripten warten", [this] { return std::to_string(jumpMode_); },
        [this](const std::string& s) {
            jumpMode_ = std::stoi(s);
            return true;
        });
    c.addVar(
        "renderer.renderScale", "Render-Skalierung (0.25 .. 2)", [this] { return std::format("{:g}", renderer_.renderScale()); },
        [this](const std::string& s) {
            renderer_.setRenderScale(std::stof(s));
            return true;
        });
    c.addVar(
        "renderer.vsync", "VSync (0/1)", [this] { return std::string(renderer_.vsync() ? "1" : "0"); },
        [this](const std::string& s) {
            renderer_.setVsync(s == "1" || s == "true" || s == "on");
            return true;
        });
    auto feature = [this, &c](const std::string& name, const std::string& help, u32 bit) {
        c.addVar(
            name, help + " (0/1)", [this, bit] { return std::string(features_ & bit ? "1" : "0"); },
            [this, bit](const std::string& s) {
                const bool on = s == "1" || s == "true" || s == "on";
                features_ = on ? (features_ | bit) : (features_ & ~bit);
                return true;
            });
    };
    feature("render.shadows", "Sonnenschatten", FEATURE_SHADOWS);
    feature("render.ao", "Umgebungsverdeckung", FEATURE_AO);
    feature("render.skyOcclusion", "Himmelsverdeckung", FEATURE_SKY_OCCLUSION);
    feature("render.water", "Wasser", FEATURE_WATER);
    feature("render.lantern", "Laterne", FEATURE_LANTERN);
    c.bindBool("renderer.lightSampling", "Leuchtende Voxel direkt abtasten (Lampen, Kristalle, Lava; aus = nur ueber den Abprall)",
               renderer_.lightSampling);
    c.bindBool("renderer.lightBounce", "Leuchtende Voxel auch am Abprallpunkt abtasten (Lampenlicht ueber Boden und Waende)",
               renderer_.lightBounce);
    c.bindFloat("renderer.windSway.strength", "Pflanzen im Wind: Staerke (0 = aus)", renderer_.windSway, 0.0f, 5.0f);
    c.bindFloat("renderer.grassBlades.range", "Gras als feine Halme bis zu dieser Entfernung in m (0 = ganze Voxel)",
                renderer_.grassBlades, 0.0f, 60.0f);
    c.bindFloat("renderer.grassBlades.light", "Feine Halme: Anteil des Lichts, den ein Grasvoxel durchlaesst", renderer_.grassLight, 0.0f, 1.0f);
    c.bindFloat("renderer.treeSway.strength", "Baeume im Wind: Staerke (0 = aus)", treeWind_.strength, 0.0f, 5.0f);
    c.bindFloat("renderer.treeSway.flutter", "Baeume im Wind: Flirren des Laubs", treeWind_.flutter, 0.0f, 5.0f);
    c.bindFloat("renderer.windSway.range", "Pflanzen im Wind: Reichweite (m)", renderer_.windSwayRange, 0.0f, 200.0f);
    c.bindFloat("renderer.windSway.lean", "Pflanzen im Wind: Neigung je m/s", renderer_.windSwayLean, 0.0f, 1.0f);
    c.bindFloat("renderer.windSway.time", "Pflanzen im Wind: feste Animationszeit in s (-1 = Echtzeit; fuer Aufnahmen)",
                renderer_.windSwayTime, -1.0f, 1e6f);
    c.bindFloat("renderer.windSway.timeStep", "Pflanzen im Wind: feste Zeit laeuft je Bild um so viele s weiter (Aufnahmen)",
                renderer_.windSwayStep, 0.0f, 1.0f);
    c.bindFloat("renderer.windSway.flutter", "Pflanzen im Wind: Wogen je m/s", renderer_.windSwayFlutter, 0.0f, 1.0f);
    c.bindFloat("renderer.snowRelief.strength", "Schnee als Hoehenfeld (1 = an, 0 = nur schattiert)", renderer_.snowRelief,
                0.0f, 1.0f);
    c.bindFloat("renderer.snowRelief.fade", "Schnee-Hoehenfeld: Ausblenden am Kartenrand (Voxelspalten)",
                renderer_.snowReliefFade, 1.0f, 512.0f);
    c.bindFloat("renderer.season", "Jahreszeit der Farben (0 Mittwinter, 0.25 Fruehling, 0.5 Sommer, 0.75 Herbst; -1 = Kalender)",
                seasonOverride_, -1.0f, 1.0f);
    c.bindFloat("renderer.leafLight", "Licht durch Blaetter (0 = aus, D-R36)", renderer_.leafLight, 0.0f, 2.0f);
    c.bindFloat("renderer.bloom.strength", "Lichtschein um sehr helle Stellen (0 = aus, D-R37)", renderer_.bloom, 0.0f, 2.0f);
    c.bindFloat("renderer.bloom.threshold", "Lichtschein: Helligkeit, ab der eine Stelle strahlt", renderer_.bloomThreshold, 0.0f, 7.0f);
    c.bindFloat("renderer.bloom.spread", "Lichtschein: Anteil der weiten Ringe", renderer_.bloomSpread, 0.1f, 1.5f);
    c.bindBool("renderer.leafFall", "Laubfall: Laubbaeume verlieren ausserhalb ihrer Belaubungszeit die Blaetter",
               renderer_.leafFall);
    c.bindFloat("renderer.leafLitter.strength", "Laub am Boden unter Laubbaeumen (0 = aus; nur mit renderer.phenology)",
                renderer_.leafLitter, 0.0f, 1.0f);
    c.bindFloat("renderer.leafLitter.leafSize", "Laub am Boden: Groesse eines Blatts in m", renderer_.leafLitterSize, 0.005f, 0.3f);
    c.bindFloat("renderer.leafLitter.fullDepth", "Laub am Boden: Streutiefe in m fuer volle Bedeckung",
                renderer_.leafLitterDepth, 0.001f, 0.2f);
    c.bindFloat("renderer.phenology", "Laubbaeume folgen der Phaenologie ihrer Hoehe: 0 aus (Jahresphase), 1 mit Kalender, "
                "2 auch in Skripten/Screenshots", phenologyMode_, 0.0f, 2.0f);
    c.bindFloat("renderer.waterFx.fallSpeed", "Wasserfall: Fallgeschwindigkeit der Schlieren in m/s", renderer_.fallSpeed, 0.0f, 30.0f);
    c.bindFloat("renderer.waterFx.foamRate", "Schaum: Flackern je Sekunde", renderer_.foamRate, 0.0f, 30.0f);
    c.bindFloat("renderer.waterFx.caustics", "Lichtnetze unter Wasser: Staerke (0 = aus)", renderer_.caustics, 0.0f, 1.0f);
    c.bindFloat("renderer.waterFx.mirror", "Ufer und Berge spiegeln sich im Wasser: Staerke (0 = nur der Himmel)", renderer_.waterMirror, 0.0f, 1.0f);
    c.bindFloat("renderer.waterFx.shafts", "Lichtstrahlen und Schatten im Wasser: Staerke (0 = aus)", waterShafts_, 0.0f, 1.0f);
    c.bindBool("renderer.farShadows", "Berge jenseits der Voxel werfen Schatten auf die Umgebung (D-R30)", renderer_.farShadows);
    c.bindBool("renderer.farField", "Gelaende jenseits der Voxel als Hoehenfeld (D-R27)", farField_.enabled);
    c.bindBool("renderer.portalView", "Blick durch offene Portalschreine (D-R24)", portalView_.enabled);
    c.bindBool("renderer.portalVoxels", "Portalblick mit Voxeln am Ziel, sonst nur das Gelaende (D-R26)", portalView_.voxels);
    c.bindFloat("renderer.portalCold", "Reif und Schneetreiben an Portalen in die Kaelte (0 = aus)", portalView_.cold, 0.0f, 1.0f);
    c.bindFloat("renderer.portalWarp", "Verzerrung der Portalreise festhalten (Tests; -1 = nach der Reise)", portalView_.warpTest, -1.0f, 1.0f);
    c.bindFloat("renderer.waterFx.bubbles", "Luftblasen unter Wasser: Haeufigkeit der Ketten vom Grund (0 = keine Blasen)", bubbles_.density, 0.0f, 3.0f);
    c.bindFloat("renderer.caveAir.haze", "Dunst in Hoehlen (0 = aus)", caveHaze_, 0.0f, 10.0f);
    c.bindFloat("renderer.caveAir.glow", "Licht im Dunst der Hoehlen (0 = aus)", renderer_.caveGlow, 0.0f, 200.0f);
    c.bindFloat("renderer.caveAir.limit", "Hoechste Helligkeit des Lichts im Dunst der Hoehlen", renderer_.caveGlowLimit, 0.01f, 5.0f);
    c.bindFloat("renderer.waterFx.glimmer", "Schimmer des Wassers in Hoehlen (0 = aus)", caveGlimmer_, 0.0f, 5.0f);
    c.bindBool("renderer.waterFx.trueDepth", "Tiefsee (ab 150 m allmaehlich): Tageslicht nach der wahren Tiefe, Laterne im Dunkeln", trueDepth_);
    c.bindFloat("renderer.waterFx.shaftShade", "Blaue Loecher: Verdunkelung des Wassers im Schacht (0 = aus)", shaftShade_, 0.0f, 1.0f);
    c.bindFloat("renderer.waterFx.specks", "Schwebeteilchen unter Wasser: Anteil der 0,5-m-Zellen (0 = aus)", waterSpecks_, 0.0f, 1.0f);
    c.bindFloat("renderer.waterFx.lens", "Wassertropfen auf der Linse nach dem Auftauchen (0 = aus, D-R38)", lens_.strength, 0.0f, 1.0f);
    c.bindFloat("renderer.waterFx.rainLens", "Regen und Gischt auf der Linse (0 = aus, D-R39)", lens_.rainStrength, 0.0f, 1.0f);
    c.bindFloat("renderer.waterFx.mist", "Wasserfall: Dichte des Gischtnebels am Fuss je m (0 = aus)", renderer_.mistDensity,
                0.0f, 5.0f);
    c.bindFloat("renderer.snowRelief.shadowRange", "Schnee-Hoehenfeld: Reichweite seiner Schatten in m (0 = aus)",
                renderer_.snowShadowRange, 0.0f, 50.0f);
    c.bindFloat("renderer.lightThreshold",
                "Schwelle fuer direkt abgetastete Lichter relativ zur Szenenhelligkeit (darunter nur ueber den Abprall)",
                renderer_.lightThreshold, 0.0f, 10.0f);
    {
        // Volumetric clouds (D-W12), as in atmosphere.json "cloudVolume".
        CloudVolumeSettings& cv = sky_.cloudVolume();
        auto refresh = [this] { sky_.refreshClouds(); };
        c.bindInt("clouds.steps", "Wolken: Proben je Sichtstrahl (0 = flache Schicht)", cv.steps, 0, 256, refresh);
        c.bindInt("clouds.lightSteps", "Wolken: Proben zur Sonne", cv.lightSteps, 1, 16, refresh);
        c.bindFloat("clouds.blend", "Wolken: Gewicht einer neuen Probe", cv.blend, 0.02f, 1.0f);
        c.bindFloat("clouds.extinction", "Wolken: Ausloeschung bei voller Dichte (1/m)", cv.extinction, 0.0f, 1.0f, refresh);
        c.bindFloat("clouds.billowSize", "Wolken: Groesse der Ballen (m)", cv.billowSize, 10.0f, 10000.0f, refresh);
        c.bindFloat("clouds.detailSize", "Wolken: Groesse der Ausfransung (m)", cv.detailSize, 5.0f, 5000.0f, refresh);
        c.bindFloat("clouds.erosion", "Wolken: Erosion durch Rauschen", cv.erosion, 0.0f, 2.0f, refresh);
        c.bindFloat("clouds.lightLength", "Wolken: Lichtweg als Anteil der Schichtdicke", cv.lightLength, 0.05f, 3.0f, refresh);
        c.bindFloat("clouds.diffuse", "Wolken: diffuses Mehrfachstreulicht (0 = aus)", cv.diffuse, 0.0f, 5.0f, refresh);
        c.bindFloat("clouds.diffuseFade", "Wolken: Abklingen des Streulichts mit der Tiefe", cv.diffuseFade, 0.0f, 2.0f, refresh);
        c.bindBool("fog.valleys", "Nebel sammelt sich in Taelern (D-W24; aus = eine Schicht)", fogValleys_);
        c.bindFloat("mood.mist", "Nebelschleier ueber Mooren und Ufern: Staerke (0 = aus, D-W32)", placeMood_.params.mist, 0.0f, 5.0f);
        c.bindFloat("mood.shafts", "Dunst unter Baumkronen fuer Lichtstrahlen: Staerke (0 = aus, D-W32)", placeMood_.params.shafts, 0.0f, 5.0f);
        c.bindFloat("mood.dew", "Morgentau auf Gras und Laub: Staerke (0 = aus, D-W32)", placeMood_.params.dew, 0.0f, 5.0f);
        c.bindFloat("mood.fireflies", "Gluehwuermchen: Staerke (0 = aus, D-W32)", placeMood_.params.fireflies, 0.0f, 5.0f);
        c.bindFloat("mood.mushrooms", "Leuchtpilze bei Nacht: Staerke (0 = aus, D-W33)", placeMood_.params.mushrooms, 0.0f, 20.0f);
        c.bindFloat("wind.terrain", "Wind im Gelaende: Grate, Windschatten, Taeler (0 = ueberall gleich, D-W34)", sky_.wind().terrain.params.strength, 0.0f, 1.0f);
        c.bindFloat("wind.leaves", "Fallende Blaetter: Menge (0 = aus, D-W36)", sky_.leafFall.strength, 0.0f, 5.0f);
        c.bindFloat("wind.leavesGround", "Laub, das in Boeen ueber den Boden fliegt (0 = aus, D-W36)", sky_.leafFall.ground, 0.0f, 5.0f);
        c.bindFloat("spring.petals", "Bluetenblaetter aus bluehenden Kronen (0 = aus, D-W37)", sky_.spring.petals, 0.0f, 5.0f);
        c.bindFloat("spring.seeds", "Schirmchen der Pusteblumen ueber Wiesen (0 = aus, D-W37)", sky_.spring.seeds, 0.0f, 5.0f);
        c.bindFloat("spring.pollen", "Pollen im Gegenlicht (0 = aus, D-W37)", sky_.spring.pollen, 0.0f, 5.0f);
        c.bindFloat("waves.strength", "Wellen auf offenem Wasser (0 = glatt, D-W40)", waves_.params.strength, 0.0f, 2.0f);
        c.bindFloat("waves.foam", "Schaumkronen bei starkem Wind (0 = aus, D-W40)", waves_.params.foam, 0.0f, 3.0f);
        c.bindFloat("afterrain.drops", "Tropfen aus Kronen und von Dachkanten (0 = aus, D-W39)", afterRain_.params.drops, 0.0f, 3.0f);
        c.bindFloat("afterrain.steam", "Dampf ueber nassem Boden in der Sonne (0 = aus, D-W39)", afterRain_.params.steam, 0.0f, 5.0f);
        c.bindFloat("afterrain.drying", "Boden trocknet fleckweise, Waldboden bleibt feucht (0 = aus, D-W39)", afterRain_.params.drying, 0.0f, 1.0f);
        c.bindFloat("heat.shimmer", "Luftflimmern ueber heissem Boden (0 = aus, D-W38)", heat_.params.shimmer, 0.0f, 5.0f);
        c.bindFloat("heat.haze", "Hitzedunst (0 = aus, D-W38)", heat_.params.haze, 0.0f, 5.0f);
        c.bindFloat("heat.devils", "Staubwirbel in der Mittagshitze (0 = aus, D-W38)", heat_.params.devils, 0.0f, 10.0f);
        c.bindFloat("sandstorm.strength", "Dichte der Sandstuerme (0 = keine, D-W42)", sandStorm_.params.strength, 0.0f, 5.0f);
        c.bindFloat("sandstorm.perDay", "Sandstuerme je Tag, wo es am trockensten ist (D-W42)", sandStorm_.params.perDay, 0.0f, 20.0f);
        c.bindFloat("waves.surf", "Brandung an Riffen und Straenden (0 = aus, D-R33)", surf_.params.strength, 0.0f, 3.0f);
        c.bindFloat("waves.walls", "Aufprall der Brandung an Mauern und Klippen (0 = aus, gilt ab der naechsten Karte, D-G57)", surf_.params.walls, 0.0f, 1.0f);
        c.bindFloat("waves.splash", "Hoehe der Gischt an Mauern und Klippen je m Welle (0 = aus, D-G57)", surf_.params.splash, 0.0f, 8.0f);
        c.bindFloat("waves.swell", "Hoehe der Duenung bei Windstille (m, D-R33)", surf_.params.swell, 0.0f, 5.0f);
        c.bindFloat("dunes.plumes", "Sandfahnen an den Kaemmen der Duenen (0 = aus, D-G52)", sandPlumes_.params.strength, 0.0f, 5.0f);
        c.bindFloat("dunes.perDay", "Weg der Wanderduenen je Tag bei gewoehnlichem Wind in m (0 = sie stehen, D-G51)", duneMotion_.perDay, 0.0f, 200.0f);
        c.bindFloat("sandstorm.drift", "Sandschlieren am Boden bei starkem Wind (0 = aus, D-W42)", sandStorm_.params.drift, 0.0f, 5.0f);
        c.bindFloat("tornado.strength", "Wirbelstuerme und Wasserhosen (0 = keine, D-W43)", tornado_.params.strength, 0.0f, 3.0f);
        c.bindFloat("tornado.perStormHour", "Wirbelstuerme je Spielstunde schweren Gewitters (D-W43)", tornado_.params.perStormHour, 0.0f, 20.0f);
        c.bindFloat("tornado.spoutsPerHour", "Wasserhosen je Spielstunde Schauer ueber warmem Wasser (D-W43)", tornado_.params.spoutsPerHour, 0.0f, 20.0f);
    c.bindFloat("snow.trees", "Schnee auf Aesten und Zweigen (0 = aus, D-W49)", treeSnowShown_, 0.0f, 1.0f);
    c.bindFloat("snow.slides", "Schnee rutscht in kleinen Wolken von den Baeumen: Haeufigkeit (0 = aus, D-W49)", snowSlides_, 0.0f, 5.0f);
    c.bindFloat("wind.snowDrifts", "Schneeverwehungen: Staerke der Formen (0 = Schnee liegt ueberall gleich hoch, D-W48)", snowDrifts_, 0.0f, 1.0f);
        c.bindFloat("wind.snowDrift", "Schneetreiben am Boden bei starkem Wind (0 = aus, D-W34)", sky_.snowDriftStrength, 0.0f, 5.0f);
        c.bindFloat("clouds.banners", "Fahnenwolken hinter steilen Gipfeln: Staerke (0 = aus, D-W31)", mountainClouds_.params.banners, 0.0f, 5.0f);
        c.bindFloat("clouds.bands", "Wolkenbaender an Berghaengen: Staerke (0 = aus, D-W31)", mountainClouds_.params.bands, 0.0f, 5.0f);
        OrographyParams& op = orography_.params;
        c.bindBool("orography.enabled", "Gelaende wirkt auf Wolken und Regen (Stau, Foehn, D-W23)", op.enabled, refresh);
        c.bindFloat("orography.threshold", "Auftrieb ohne Wirkung (m)", op.threshold, 0.0f, 2000.0f, refresh);
        c.bindFloat("orography.cloudUp", "Auftrieb, der die Wolkendecke schliesst (m)", op.cloudUp, 1.0f, 5000.0f, refresh);
        c.bindFloat("orography.cloudDown", "Absinken, das die Wolken aufloest (m)", op.cloudDown, 1.0f, 5000.0f, refresh);
        c.bindFloat("orography.rainUp", "Auftrieb, der den Regen verdoppelt (m)", op.rainUp, 1.0f, 5000.0f, refresh);
        c.bindFloat("orography.rainDown", "Absinken, das den Regen austrocknet (m)", op.rainDown, 1.0f, 5000.0f, refresh);
    }
    c.bindFloat("sky.moonPhase", "Mondphase: 0 Neumond, 0.5 Vollmond (-1 = nach dem Kalender, D-W41)", sky_.moonOverride, -1.0f, 1.0f);
    c.bindFloat("sky.sheetLightning", "Wetterleuchten ferner Gewitter: Helligkeit (0 = aus, D-W53)", sky_.sheetLightning, 0.0f, 5.0f);
    c.bindFloat("sky.milkyWay", "Milchstrasse: Helligkeit (0 = aus, D-W41)", sky_.nightSky.milkyWay, 0.0f, 5.0f);
    c.bindFloat("sky.starlight", "Sternenlicht am Boden in mondlosen Naechten (hoeher = hellere Naechte, D-W41)", sky_.nightSky.starlight, 0.0f, 0.2f);
    c.bindFloat("sky.meteors", "Sternschnuppen: Faktor auf die Haeufigkeit (0 = aus, D-W41)", sky_.nightSky.meteors, 0.0f, 20.0f);
    c.bindFloat("sky.aurora", "Polarlicht: Staerke des Sonnensturms 0..1 (-1 = nach der Zeit)", sky_.auroraOverride, -1.0f, 1.0f);
    c.bindFloat("sky.latitude", "Breitengrad des Himmels (-100 = vom Ort): Sonne, Sterne, Polarlicht", sky_.latitudeOverride, -100.0f, 89.0f,
                [this] { climateSampled_ = false; });
    c.bindFloat("sky.rainbow", "Regenbogen: Staerke (0 = aus)", sky_.rainbowStrength, 0.0f, 5.0f);
    c.bindFloat("sky.halo", "Lichtringe und Nebensonnen: Staerke (0 = aus)", sky_.haloStrength, 0.0f, 10.0f);
    c.bindFloat("aurora.brightness", "Polarlicht: Helligkeit", sky_.auroraSettings.brightness, 0.0f, 1.0f);
    c.bindFloat("render.animTime", "Animationszeit von Himmel und Wolken in s (-1 = echte Zeit; Skripte: 0)", animTime_, -1.0f, 1e6f);
    c.bindBool("render.lanternAuto", "Laterne automatisch (Nacht, Hoehlen)", lanternAuto_);
    c.bindFloat("render.lanternDaylight", "Laterne am Tag: an, wenn weniger als dieser Anteil der Richtungen ins Freie fuehrt (0 = nur nach Tiefe)",
                lanternDaylight_, 0.0f, 0.5f);
    c.bindInt("debug.view", "Debug-Ansicht (0 normal, 1 Normalen, 2 LOD, 3 Schritte, 4 Sonne, 5 Himmel, 6 AO, 7 Laterne, 8 Wind)",
              debugView_, 0, 8);
    c.bindBool("ui.show", "Oberflaeche (F1)", showUi_);
    c.bindBool("ui.profiler", "Profiler-Fenster (F5)", profiler_.open);
    c.bindBool("ui.inspector", "Inspektor (F6)", inspector_.open);
    c.bindBool("ui.structures", "Strukturbrowser", structureBrowser_->open);
    c.bindBool("inspector.pin", "Inspektor: Ziel festhalten", inspector_.pinned);
    c.bindFloat("inspector.range", "Inspektor: Reichweite (m)", inspector_.maxDistance, 5.0f, 400.0f);
    c.bindBool("inspector.neighbors", "Inspektor: Nachbar-Chunks einblenden", inspector_.showNeighbors);
    c.addCommand("fill", "fill <x> <y> <z> <radius m> <material|air>",
                 "Kugel aus einem Material setzen (x y z in m, ~ = relativ zum Spieler), z. B. Lava fuer Lichttests",
                 [this](const Args& a) {
                     if (a.size() != 6) throw std::runtime_error("fill x y z radius material");
                     // The player, not view_.eye: in scripts the view still belongs to the last frame.
                     const dvec3 m = registry_.get<Transform>(player_).position * static_cast<double>(voxelSize_);
                     auto coord = [](const std::string& s, double cur) {
                         return !s.empty() && s[0] == '~' ? cur + (s.size() > 1 ? std::stod(s.substr(1)) : 0.0) : std::stod(s);
                     };
                     const dvec3 p(coord(a[1], m.x), coord(a[2], m.y), coord(a[3], m.z));
                     const MaterialId mat = a[5] == "air" ? AIR : materials_->find(a[5]);
                     if (mat == AIR && a[5] != "air") throw std::runtime_error("Unbekanntes Material: " + a[5]);
                     world_->editSphere(p / static_cast<double>(voxelSize_), std::stof(a[4]) / voxelSize_, mat);
                     log::info("fill: {} r={} m bei ({:.1f}, {:.1f}, {:.1f})", a[5], a[4], p.x, p.y, p.z);
                 });
    c.addCommand("inspect", "inspect [x y z]",
                 "Voxel unter dem Fadenkreuz (oder an x y z in m, ~ = relativ) beschreiben: Material, Biom, Wasser, Chunk, LOD",
                 [this](const Args& a) {
                     const InspectorContext ctx = inspectorContext();
                     std::vector<std::string> lines;
                     if (a.size() == 4) {
                         const dvec3 m = ctx.eye * static_cast<double>(voxelSize_);
                         auto coord = [](const std::string& s, double cur) {
                             return !s.empty() && s[0] == '~' ? cur + (s.size() > 1 ? std::stod(s.substr(1)) : 0.0) : std::stod(s);
                         };
                         const dvec3 p(coord(a[1], m.x), coord(a[2], m.y), coord(a[3], m.z));
                         // Bias of 1/1000 voxel: 620.7 m / 0.1f m (float, slightly above 0.1) must give voxel 6207.
                         lines = inspector_.reportAt(ctx, floorToVoxel(p / static_cast<double>(voxelSize_) + 1e-3));
                     } else {
                         if (!inspector_.pinned) inspector_.update(ctx);
                         lines = inspector_.report(ctx);
                     }
                     for (const auto& l : lines) log::info("{}", l);
                 });
    c.addCommand(
        "profile", "profile [frames] | trace <sekunden> [datei.json] | pause | resume",
        "Profil der letzten Frames als Text; trace = Chrome/Perfetto-Trace aller Threads (wartet bis fertig)",
        [this](const Args& a) {
            const std::string sub = a.size() > 1 ? a[1] : "";
            if (sub == "trace") {
                const double seconds = a.size() > 2 ? std::stod(a[2]) : 5.0;
                const auto stamp = std::chrono::system_clock::now().time_since_epoch().count() / 1000000;
                const std::filesystem::path file = a.size() > 3 ? a[3] : "trace_" + std::to_string(stamp) + ".json";
                if (!prof::startTrace(seconds, file)) throw std::runtime_error("Es laeuft schon ein Trace");
                log::info("Trace {:.1f} s -> {}", seconds, file.string());
                console_->waitFor([] { return !prof::tracing(); }, "profile trace", seconds + 60.0);
            } else if (sub == "pause" || sub == "resume") {
                prof::setPaused(sub == "pause");
            } else {
                ProfilerView::logSummary(profilerContext(), sub.empty() ? 120 : std::stoi(sub));
            }
        },
        [] { return std::vector<std::string>{"trace", "pause", "resume"}; });
    c.addVar(
        "ui.console", "Konsole offen (0/1)", [this] { return std::string(console_->isOpen() ? "1" : "0"); },
        [this](const std::string& s) {
            setConsoleOpen(s == "1" || s == "true" || s == "on");
            return true;
        });
    c.bindFloat("edit.brush", "Pinselradius (Voxel)", brushRadius_, 1.0f, 40.0f);
    c.bindBool("assets.autoReload", "Geaenderte Dateien in assets/ automatisch neu laden", autoReload_);
    c.addVar(
        "player.flying", "Fliegen (0/1)", [this] { return std::string(registry_.get<PlayerControl>(player_).flying ? "1" : "0"); },
        [this](const std::string& s) {
            registry_.get<PlayerControl>(player_).flying = s == "1" || s == "true" || s == "on";
            return true;
        });
    c.addVar(
        "player.noclip", "Noclip (0/1)", [this] { return std::string(registry_.get<PlayerControl>(player_).noclip ? "1" : "0"); },
        [this](const std::string& s) {
            registry_.get<PlayerControl>(player_).noclip = s == "1" || s == "true" || s == "on";
            return true;
        });
    struct PlayerVar {
        const char* name;
        float PlayerSettings::*field;
        float max;
        const char* help;
    };
    for (const PlayerVar& v : std::initializer_list<PlayerVar>{
             {"walkSpeed", &PlayerSettings::walkSpeed, 50, "Gehen (m/s)"},
             {"sprintSpeed", &PlayerSettings::sprintSpeed, 100, "Rennen (m/s)"},
             {"crouchSpeed", &PlayerSettings::crouchSpeed, 50, "Schleichen (m/s)"},
             {"flySpeed", &PlayerSettings::flySpeed, 500, "Fliegen (m/s)"},
             {"flySprintSpeed", &PlayerSettings::flySprintSpeed, 1000, "Fliegen schnell (m/s)"},
             {"flyTurboSpeed", &PlayerSettings::flyTurboSpeed, 5000, "Fliegen Turbo (m/s)"},
             {"jumpHeight", &PlayerSettings::jumpHeight, 20, "Sprunghoehe (m)"},
             {"gravity", &PlayerSettings::gravity, 200, "Schwerkraft (m/s2)"},
             {"stepHeight", &PlayerSettings::stepHeight, 3, "Stufenhoehe (m)"},
             {"mouseSensitivity", &PlayerSettings::mouseSensitivity, 0.05f, "Mausempfindlichkeit"},
         }) {
        c.addVar(
            std::string("player.") + v.name, std::format("{} (0 .. {:g})", v.help, v.max),
            [this, f = v.field] { return std::format("{:g}", players_->settings().*f); },
            [this, f = v.field, max = v.max](const std::string& s) {
                players_->settings().*f = std::clamp(std::stof(s), 0.0f, max);
                players_->configureBody(registry_.get<CharacterBody>(player_));
                return true;
            });
    }
    c.addVar(
        "map.layer", "Kartenebene (biomes, height, temperature, humidity, underground, caves)",
        [this] { return std::string(mapLayerId(map_->params().layer)); },
        [this](const std::string& s) {
            const auto l = parseMapLayer(s);
            if (l) map_->params().layer = *l;
            return l.has_value();
        });
    c.bindFloat("map.depth", "Schnitttiefe unter der Oberflaeche (m)", map_->params().depth, 0.0f, 1000.0f);
    c.bindFloat("map.y", "Schnitthoehe absolut (m)", map_->params().y, -5000.0f, 5000.0f);
    c.bindBool("map.absolute", "Schnitt in absoluter Hoehe statt Tiefe", map_->params().absolute);
    c.bindBool("map.contours", "Hoehenlinien", map_->params().contours);
    c.addVar(
        "map.open", "Vollbildkarte offen (0/1)", [this] { return std::string(map_->fullscreen() ? "1" : "0"); },
        [this](const std::string& s) {
            setMapOpen(s == "1" || s == "true" || s == "on");
            return true;
        });
    c.addCommand(
        "map.find", "map.find <ziel> [km] [go]",
        "Suche der Karte starten (Hintergrund, markiert den Fund und zentriert die Karte; go = danach teleportieren)",
        [this](const Args& a) {
            if (a.size() < 2) throw std::runtime_error("map.find <ziel> [km] [go]");
            const float km = a.size() > 2 && a[2] != "go" ? std::stof(a[2]) : 5.0f;
            const bool go = a.back() == "go" && a.size() > 2;
            if (!map_->startSearch(a[1], registry_.get<Transform>(player_).position, km, go))
                throw std::runtime_error("Unbekanntes Ziel '" + a[1] + "' (Liste: find)");
        });
    c.addVar(
        "audio.hrtf", "Kopfhoerer-Raumklang (HRTF): auto | on | off (auto = an, wenn das Geraet nach Kopfhoerer heisst)",
        [this] { return audio_ ? std::format("{} ({})", audio_->settings().hrtf, audio_->hrtfOn() ? "an" : "aus") : std::string("-"); },
        [this](const std::string& v) {
            if (v != "auto" && v != "on" && v != "off") return false;
            options_.hrtf = v; // survives a rebuild of the audio system (asset reload)
            if (audio_) {
                audio_->settings().hrtf = v;
                audio_->applyHrtf();
            }
            return true;
        });
    c.addVar("world.seed", "Seed (aendern mit 'seed <zahl>')", [this] { return std::to_string(generator_->seed()); });
    c.addVar("world.voxelSize", "Voxelgroesse in m ('set settings.voxelSize x' baut neu)",
             [this] { return std::format("{:g}", voxelSize_); });

    c.fallbackSet = [this](const std::string& name, const std::string& value) { return setAssetPatch(name, value); };
}

} // namespace game
