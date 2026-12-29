#include "WeatherTest.hpp"

#include "core/Log.hpp"
#include "core/Paths.hpp"
#include "world/Avalanche.hpp"
#include "world/Atmosphere.hpp"
#include "world/DuneMotion.hpp"
#include "world/Hurricane.hpp"
#include "world/Materials.hpp"
#include "world/Monsoon.hpp"
#include "world/MountainClouds.hpp"
#include "world/Orography.hpp"
#include "world/Planet.hpp"
#include "world/Structures.hpp"
#include "world/WeatherSim.hpp"
#include "world/WorldGenerator.hpp"

#include <SDL3/SDL.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <format>
#include <map>
#include <memory>
#include <string>

namespace game {

using namespace vox;

int runWeatherTest(const LaunchOptions& options) {
    const nlohmann::json wj = nlohmann::json::parse(paths::readText(paths::asset("weather.json")), nullptr, true, true);
    WeatherController weather;
    weather.load(wj);
    WeatherSim sim;
    if (!wj.contains("simulation")) {
        log::error("weather.json hat keinen Abschnitt 'simulation'");
        return 1;
    }
    sim.load(wj.at("simulation"), weather.presets());
    const int startDay = options.weatherTestDay >= 0 ? options.weatherTestDay : wj.at("simulation").value("startDay", 0);
    float ground = options.position ? static_cast<float>(options.position->y) : 10.0f; // valley floor (m)
    // Climate of the planet map at --pos x,_,z (world meters, like the game's climate at the player, D-W19); the
    // ground altitude then counts from the climate's datum (y <= 0: 10 m above it).
    const nlohmann::json wg = nlohmann::json::parse(paths::readText(paths::asset("worldgen.json")), nullptr, true, true);
    std::unique_ptr<PlanetMap> planetMap; // outlives the simulation's look at the hurricanes
    Hurricanes hurricanes;                // D-W54
    dvec2 here(0.0);
    if (wg.contains("planet") && wg.at("planet").value("enabled", false)) {
        planetMap = std::make_unique<PlanetMap>(wg.at("planet"), wg.value("seed", 1337));
        const PlanetMap& planet = *planetMap;
        const ivec2 sc = planet.startCell();
        const double cm = planet.cellMeters();
        const double north = planet.latitudeOfRow(sc.y + 1.0) > planet.latitudeOfRow(sc.y) ? -1.0 : 1.0;
        const dvec3 pos = options.position.value_or(dvec3(0.0));
        const PlanetMap::ClimateSample c = planet.climateAt((sc.x + 0.5) * cm + pos.x, (sc.y + 0.5) * cm + north * pos.z);
        const dvec2 pp((sc.x + 0.5) * cm + pos.x, (sc.y + 0.5) * cm + north * pos.z);
        const float monsoon = monsoonAt(planet, pp.x, pp.y);
        sim.setClimate({c.tempMean, c.tempAmp, c.precip, c.latitude, c.continentality, monsoon, c.elevation});
        if (wj.contains("hurricanes")) hurricanes.params.load(wj.at("hurricanes"));
        hurricanes.setPlanet(&planet, dvec2((sc.x + 0.5) * cm, (sc.y + 0.5) * cm), north, wg.value("seed", 1337));
        hurricanes.setCalendar(static_cast<float>(sim.daysPerYear()));
        sim.setHurricanes(&hurricanes);
        here = dvec2(pos.x, pos.z);
        sim.setObserver(here);
        ground = pos.y > 0.0 ? static_cast<float>(pos.y) - c.elevation : 10.0f;
        log::info("Klima am Ort ({:.0f}, {:.0f}): {:.1f} C (+-{:.1f} C), {:.0f} mm, {:.1f} Grad, Monsun {:.2f}, Bezugshoehe {:.0f} m, Klasse {}",
                  pos.x, pos.z, c.tempMean, c.tempAmp, c.precip, c.latitude, monsoon, c.elevation,
                  PlanetMap::climateClassName(PlanetMap::climateClass(c.tempMean, c.tempAmp, c.precip)));
    }
    const int days = static_cast<int>(options.weatherTest);
    log::info("Wettertest: {} Tage ab Tag {}, Talboden {:.0f} m ueber dem Bezug", days, startDay, ground);
    std::map<std::string, float> regimeHours;
    Avalanche avalanche; // as if there were a steep slope at hand (D-W50)
    if (wj.contains("avalanche")) avalanche.params.load(wj.at("avalanche"));
    const Avalanche::SearchFn slope = [](dvec2, Avalanche::CoverFn, u64) {
        Avalanche::Path p;
        for (int k = 0; k < 8; ++k) p.nodes.push_back({dvec3(k * 80.0, k * -60.0, 0.0), 30.0f, k * 80.0f, 25.0f, k * 4.0f});
        std::promise<std::optional<Avalanche::Path>> r;
        r.set_value(p);
        return r.get_future();
    };
    DuneMotion dunes; // as far as the dunes of a desert would wander here (D-G51)
    if (wg.contains("dunes") && wg["dunes"].contains("motion")) dunes.load(wg["dunes"]["motion"]);
    std::array<int, 6> windHours{}; // quarters of an hour by wind: steps of 2 m/s from 4 m/s
    int rainChecks = 0, rainHits = 0; // D-W53
    double promised = -1.0;
    bool wasWet = false;
    float totalRain = 0.0f, totalSnow = 0.0f, maxDepth = 0.0f, snowDays = 0.0f;
    for (int d = startDay; d < startDay + days; ++d) {
        float tMin = 1e9f, tMax = -1e9f, frostMax = 0.0f, rainH = 0.0f, snowH = 0.0f, fogH = 0.0f, valleyH = 0.0f, stormH = 0.0f, hailH = 0.0f, hailMax = 0.0f;
        std::string regimes;
        // Fronts (D-W13): first precipitation of the day 30 km upstream, here and 30 km downstream.
        const double along = 30000.0 / (static_cast<double>(sim.frontSpeed()) * 3600.0);
        float firstRain[3] = {-1.0f, -1.0f, -1.0f};
        float frontGap = 0.0f, frontHour = 0.0f, coverHere = 0.0f, coverUp = 0.0f; // largest cloud difference upstream
        float danger = 0.0f;
        std::string pressures, outlook;
        WeatherOutlook morning;
        const u32 slides = avalanche.count();
        for (int q = 0; q < 96; ++q) { // every 15 minutes
            const double t = d * 24.0 + q * 0.25;
            sim.advance(t, ground);
            const AtmosphereState& s = sim.state();
            dunes.advance(0.25f, s.windSpeed);
            ++windHours[static_cast<size_t>(std::clamp((s.windSpeed - 2.0f) * 0.5f, 0.0f, 5.0f))];
            for (int k = 0; k < 3; ++k) {
                const AtmosphereState a = sim.airAt(t, sim.frontShiftHours(here) + (k - 1) * along);
                if (firstRain[k] < 0.0f && std::max(a.rain, a.snow) > 0.1f) firstRain[k] = q * 0.25f;
                if (k == 0) {
                    const AtmosphereState h = sim.airAt(t, sim.frontShiftHours(here));
                    if (std::abs(a.cloudCover - h.cloudCover) > frontGap) {
                        frontGap = std::abs(a.cloudCover - h.cloudCover);
                        frontHour = q * 0.25f;
                        coverHere = h.cloudCover;
                        coverUp = a.cloudCover;
                    }
                }
            }
            if (q % 24 == 0) pressures += std::format("{}{:.0f}", q ? " " : "", s.pressure); // D-W53
            if (q == 28) { // the forecast at 7 h
                morning = sim.outlook();
                for (const std::string& line : outlookText(morning, 7.0f)) outlook += (outlook.empty() ? "" : "; ") + line;
            }
            // Does the forecast hold? The rain it promises against the rain that comes.
            const bool wet = s.rain > 0.12f;
            if (wet && !wasWet && promised >= 0.0) {
                ++rainChecks;
                rainHits += std::abs(promised - t) < 0.6 ? 1 : 0;
            }
            if (wet) promised = -1.0;
            else if (const WeatherOutlook o = sim.outlook(); o.rainIn >= 3.0f && o.rainIn < 6.0f) promised = t + o.rainIn;
            wasWet = wet;
            const float temp = s.temperature - s.lapseRate * ground;
            avalanche.update(15.0f, 0.25f, {s.snowCover, s.snowLine, 150.0f, s.snowLineCover, std::max(s.rain, s.snow), s.windSpeed, temp, true}, dvec3(0.0), slope);
            danger = std::max(danger, avalanche.danger());
            tMin = std::min(tMin, temp);
            tMax = std::max(tMax, temp);
            frostMax = std::max(frostMax, s.frost); // hoarfrost (D-W25)
            rainH += s.rain > 0.1f ? 0.25f : 0.0f;
            snowH += s.snow > 0.1f ? 0.25f : 0.0f;
            fogH += s.fogDensity > 0.008f ? 0.25f : 0.0f;
            valleyH += s.fogDensity > 0.003f && s.fogValley > 0.5f ? 0.25f : 0.0f; // fog in valleys (D-W24)
            stormH += s.storm > 0.3f ? 0.25f : 0.0f;
            hailH += s.hail > 0.1f ? 0.25f : 0.0f; // D-W35
            hailMax = std::max(hailMax, s.hailCover);
            const std::string r = sim.info().regime;
            regimeHours[r] += 0.25f;
            if (regimes.find(r) == std::string::npos) regimes += (regimes.empty() ? "" : ", ") + r;
        }
        const WeatherSim::Info in = sim.info();
        const AtmosphereState& s = sim.state();
        totalRain += rainH;
        totalSnow += snowH;
        maxDepth = std::max(maxDepth, s.snowDepth);
        snowDays += s.snowCover > 0.5f ? 1.0f : 0.0f;
        log::info("Tag {:3} {:9} {:5.1f}..{:5.1f} C  Regen {:4.1f} h  Schnee {:4.1f} h  Nebel {:4.1f} h  Talnebel {:4.1f} h  Gewitter {:3.1f} h | "
                  "Naesse {:.2f} Schneedecke {:.2f} Schneegrenze {:6.0f} m ({:.2f}) | Eis {:4.1f} cm (+600 m {:4.1f}, Fluss {:4.1f}) Reif {:.2f} Zapfen {:.2f} | {}",
                  d, in.season, tMin, tMax, rainH, snowH, fogH, valleyH, stormH, s.wetness, s.snowCover, s.snowLine, s.snowLineCover,
                  s.ice * 100.0f, sim.frostProfile().at(sim.frostProfile().ice, ground + 600.0f) * 100.0f, sim.frostProfile().flowing(s.ice) * 100.0f,
                  frostMax, s.icicles, regimes);
        if (s.snowDepth > 0.01f)
            log::info("        Schnee {:.0f} cm, auf Aesten {:.2f}, verweht nach ({:.2f}, {:.2f})", s.snowDepth * 100.0f, s.treeSnow, s.driftX, s.driftZ); // D-W48, D-W49
        if (std::abs(s.waterStage) > 0.05f || s.waterMark > 0.05f)
            log::info("        Pegel {:+.2f} m (Abfluss {:.2f} des ueblichen), Schlamm bis {:.2f} m", s.waterStage, sim.riverFlow(), s.waterMark); // D-W51
        if (s.seaRise > 0.05f || s.seaMark > 0.05f) log::info("        Sturmflut {:.2f} m, Sand bis {:.2f} m", s.seaRise, s.seaMark); // D-W55
        log::info("        Luftdruck {} hPa | um 7 Uhr: {}; {}", pressures, pressureText(morning), outlook); // D-W53
        if (danger > 0.1f) log::info("        Lawinengefahr bis {:.2f}, Abgaenge an einem steilen Hang: {}", danger, avalanche.count() - slides); // D-W50
        if (s.seaIce > 0.0f || sim.seaIce().water < 0.5f)
            log::info("        Meer {:.1f} C, Eis {:.0f} cm, offen {:.2f}", sim.seaIce().water, s.seaIce * 100.0f, s.seaIceOpen); // D-W45
        if (hailH > 0.0f) log::info("        Hagel {:.2f} h, Koerner am Boden bis {:.2f}", hailH, hailMax);
        // Vegetation (D-W17, D-W20) at noon on the valley floor and 600 m higher (heights above the climate datum).
        for (float alt : {ground, ground + 600.0f}) {
            const Phenology ph = sim.phenology(d * 24.0 + 12.0, alt);
            log::info("        Vegetation {:4.0f} m: Laub {:.2f} (Austrieb {:.2f}, Faerbung {:.2f}) Bluete {:.2f} Gras braun {:.2f} "
                      "Streu {:.2f} ({:.0f} cm, Alter {:.2f} J) | GDD {:4.0f} CDD {:4.0f} Trockenheit {:.2f}",
                      alt, ph.leafCover, ph.leafOut, ph.autumn, ph.bloom, ph.grassDry, ph.litter,
                      ph.litterDepth(sim.phenologyParams()) * 100.0f, ph.litterAge, ph.gdd, ph.cdd, sim.drought());
        }
        auto hm = [](float h) { return h < 0.0f ? std::string("  -  ") : std::format("{:02}:{:02}", static_cast<int>(h), static_cast<int>(h * 60.0f) % 60); };
        if (frontGap > 0.2f)
            log::info("        Front sichtbar: {} Wolken hier {:.2f}, 30 km stromauf {:.2f}", hm(frontHour), coverHere, coverUp);
        if (firstRain[0] >= 0.0f || firstRain[1] >= 0.0f || firstRain[2] >= 0.0f)
            log::info("        erster Niederschlag: 30 km stromauf {}, hier {}, 30 km stromab {}", hm(firstRain[0]), hm(firstRain[1]),
                      hm(firstRain[2]));
    }
    std::string share;
    const float quarters = static_cast<float>(std::max(days * 96, 1)) / 100.0f;
    if (rainChecks) log::info("Vorhersage: {} von {} Regen 3 bis 6 Stunden vorher richtig angesagt", rainHits, rainChecks); // D-W53
    log::info("Wind: unter 4 m/s {:.0f} %, 4-6 {:.0f} %, 6-8 {:.0f} %, 8-10 {:.0f} %, 10-12 {:.0f} %, darueber {:.0f} % | Duenen wanderten hier {:.1f} m, {:.2f} m je Tag",
              windHours[0] / quarters, windHours[1] / quarters, windHours[2] / quarters, windHours[3] / quarters, windHours[4] / quarters, windHours[5] / quarters,
              dunes.distance, dunes.distance / std::max(days, 1));
    for (const auto& [name, hours] : regimeHours)
        share += std::format("{}{} {:.0f} %", share.empty() ? "" : ", ", name, 100.0f * hours / (24.0f * std::max(days, 1)));
    log::info("Summe: Regen {:.0f} h, Schnee {:.0f} h, {} Tage mit Schneedecke, groesste Schneehoehe {:.0f} cm | {}", totalRain,
              totalSnow, snowDays, maxDepth * 100.0f, share);
    return 0;
}

int runOrographyMap(const LaunchOptions& options) {
    auto json = [](const char* name) { return nlohmann::json::parse(paths::readText(paths::asset(name)), nullptr, true, true); };
    const nlohmann::json settings = json("settings.json"), wj = json("weather.json");
    const float voxelSize = settings.value("voxelSize", 0.1f);
    MaterialRegistry materials;
    materials.loadFromJson(json("materials.json"));
    StructureLibrary structures;
    structures.load(json("structures.json"), materials, 1, voxelSize);
    const WorldGenerator gen(json("worldgen.json"), json("biomes.json"), json("caves.json"), json("underwater.json"), materials, structures, voxelSize, 1);
    WeatherController weather;
    weather.load(wj);
    const AtmosphereState base = weather.presets()[weather.presetIndex(options.weather.empty() ? "clear" : options.weather)].state;
    Orography oro;
    if (wj.contains("orography")) oro.params.load(wj.at("orography"));
    const dvec3 pos = options.position.value_or(dvec3(0.0));
    using Clock = std::chrono::steady_clock;
    const auto ms = [](Clock::time_point a) { return std::chrono::duration<double, std::milli>(Clock::now() - a).count(); };
    const auto heights = [&](float* out, dvec2 c, int n, float spacing) { gen.broadHeights(out, c, n, spacing); };
    auto t = Clock::now();
    oro.update(dvec2(pos.x, pos.z), base.windDir, heights);
    const double first = ms(t);
    t = Clock::now();
    oro.update(dvec2(pos.x, pos.z), base.windDir + 90.0f, heights);
    const double turn = ms(t);
    oro.update(dvec2(pos.x, pos.z), base.windDir, heights);

    constexpr int S = Orography::SIZE, Z = 8;
    float lo = 1e9f, hi = -1e9f;
    for (int j = 0; j < S; ++j)
        for (int i = 0; i < S; ++i) lo = std::min(lo, oro.heightAt(i, j)), hi = std::max(hi, oro.heightAt(i, j));
    SDL_Surface* img = SDL_CreateSurface(3 * S * Z, S * Z, SDL_PIXELFORMAT_RGB24);
    auto put = [&](int panel, int i, int j, vec3 c) {
        for (int y = 0; y < Z; ++y)
            for (int x = 0; x < Z; ++x) {
                u8* p = static_cast<u8*>(img->pixels) + (j * Z + y) * img->pitch + ((panel * S + i) * Z + x) * 3;
                for (int k = 0; k < 3; ++k) p[k] = static_cast<u8>(std::clamp(c[k], 0.0f, 1.0f) * 255.0f);
            }
    };
    float cover[3] = {0.0f, 0.0f, 0.0f}; // windward, flat, lee
    int count[3] = {0, 0, 0};
    float minLift = 0.0f, maxLift = 0.0f;
    for (int j = 0; j < S; ++j)
        for (int i = 0; i < S; ++i) {
            const float lift = oro.liftAt(oro.corner() + dvec2(i, j) * static_cast<double>(Orography::CELL) + dvec2(0.01));
            AtmosphereState s = base;
            Orography::apply(s, lift, oro.params);
            put(0, i, j, vec3((oro.heightAt(i, j) - lo) / std::max(hi - lo, 1.0f)));
            const float r = std::clamp(lift / 1000.0f, -1.0f, 1.0f);
            put(1, i, j, r > 0.0f ? vec3(1.0f, 1.0f - r, 1.0f - r) : vec3(1.0f + r, 1.0f + r, 1.0f));
            put(2, i, j, glm::mix(vec3(0.25f, 0.45f, 0.8f), vec3(1.0f), s.cloudCover));
            const int k = lift > oro.params.threshold ? 0 : lift < -oro.params.threshold ? 2 : 1;
            cover[k] += s.cloudCover;
            ++count[k];
            minLift = std::min(minLift, lift), maxLift = std::max(maxLift, lift);
        }
    const bool ok = SDL_SaveBMP(img, options.orographyMap.c_str());
    SDL_DestroySurface(img);
    if (!ok) {
        log::error("Konnte {} nicht schreiben", options.orographyMap);
        return 1;
    }
    // Places for pictures: the highest broad summit on the windward side and in the lee within 26 km.
    for (const bool lee : {false, true}) {
        dvec2 best{0.0};
        float bestH = -1.0f, bestL = 0.0f;
        for (int j = 6; j < S - 6; ++j)
            for (int i = 6; i < S - 6; ++i) {
                const dvec2 c = oro.corner() + dvec2(i, j) * static_cast<double>(Orography::CELL);
                const float l = oro.liftAt(c);
                if ((lee ? l < -400.0f : l > 400.0f) && oro.heightAt(i, j) > bestH) best = c, bestH = oro.heightAt(i, j), bestL = l;
            }
        if (bestH >= 0.0f)
            log::info("  {}: {:.0f} {:.0f}, Hoehe {:.0f} m, Boden {:.0f} m, Auftrieb {:.0f} m", lee ? "Lee" : "Luv", best.x, best.y, bestH,
                      gen.climateAt(best.x / voxelSize, best.y / voxelSize).height * voxelSize, bestL);
    }
    // Summits with banner clouds around the place (D-W31).
    {
        MountainClouds m;
        if (wj.contains("mountainClouds")) m.params.load(wj.at("mountainClouds"));
        const auto sync = [](std::function<void()> job) { job(); };
        t = Clock::now();
        const auto exact = [&](double x, double z) { return gen.climateAt(x / voxelSize, z / voxelSize).height * voxelSize; };
        for (int k = 0; k < 2; ++k) m.update(dvec2(pos.x, pos.z), 0.0f, heights, exact, sync);
        log::info("Bergwolken: Tal {:.0f} m, Hoehenunterschied {:.0f} m, {} Gipfel ({:.0f} ms)", m.valley(), m.relief(), m.peaks().size(), ms(t));
        for (const auto& q : m.peaks()) log::info("  Gipfel {:.0f} {:.0f}, {:.0f} m, Fahne {:.2f}", q.xz.x, q.xz.y, q.y, q.strength);
    }
    auto mean = [&](int k) { return count[k] ? cover[k] / static_cast<float>(count[k]) : 0.0f; };
    log::info("Orographie um {:.0f} {:.0f}: Gelaende {:.0f}..{:.0f} m, Auftrieb {:.0f}..{:.0f} m, Wind nach {:.0f} Grad", pos.x, pos.z, lo,
              hi, minLift, maxLift, base.windDir);
    log::info("  Bedeckung {:.2f}: Luv {:.2f} ({} Zellen), flach {:.2f} ({}), Lee {:.2f} ({})", base.cloudCover, mean(0), count[0],
              mean(1), count[1], mean(2), count[2]);
    log::info("  Rechenzeit: Karte neu {:.1f} ms, Wind gedreht {:.1f} ms | {}", first, turn, options.orographyMap);
    return 0;
}

} // namespace game
