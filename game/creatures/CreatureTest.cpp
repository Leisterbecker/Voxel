// Headless creature test: world without GPU, creatures as in the game, player standing, walking (--move) or
// approaching a species (--approach id, --gait sneak|walk|run). Logs every creature once per second and a summary
// (actions per species, flights, sounds). Real-time pacing so world streaming behaves as in the game.
#include "CreatureTest.hpp"

#include "../Game.hpp"
#include "../Movement.hpp"
#include "../Player.hpp"
#include "CreatureSystem.hpp"
#include "core/JobSystem.hpp"
#include "core/Log.hpp"
#include "core/Paths.hpp"
#include "render/Sky.hpp"
#include "world/Atmosphere.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/World.hpp"
#include "world/WorldGenerator.hpp"

#include <entt/entt.hpp>
#include <nlohmann/json.hpp>

#include <chrono>
#include <cmath>
#include <algorithm>
#include <map>
#include <sstream>
#include <thread>

namespace game::creatures {

namespace {

nlohmann::json loadAsset(const std::string& name) {
    return nlohmann::json::parse(paths::readText(paths::asset(name)), nullptr, true, true);
}

class NullSink : public ChunkGpuSink {
public:
    u32 uploadChunk(const Chunk&) override { return next_++; }
    void freeChunk(u32) override {}
    void uploadGrid(int, const std::vector<u32>&, i64vec3) override {}

private:
    u32 next_ = 0;
};

} // namespace

int runCreatureTest(const LaunchOptions& options) {
    nlohmann::json settings = loadAsset("settings.json");
    if (!options.settingsOverride.empty())
        settings.merge_patch(nlohmann::json::parse(paths::readText(options.settingsOverride), nullptr, true, true));
    const float voxelSize = settings.value("voxelSize", 0.1f);
    const auto& ws = settings.at("world");
    WorldSettings worldSettings;
    worldSettings.levels = ws.value("levels", 6);
    worldSettings.grid = ivec3(ws.at("grid")[0].get<int>(), ws.at("grid")[1].get<int>(), ws.at("grid")[2].get<int>());
    worldSettings.hysteresis = ws.value("hysteresis", 2);

    MaterialRegistry materials;
    materials.loadFromJson(loadAsset("materials.json"));
    StructureLibrary structures;
    structures.load(loadAsset("structures.json"), materials, worldSettings.levels, voxelSize);
    const nlohmann::json worldgen = loadAsset("worldgen.json");
    WorldGenerator gen(worldgen, loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), materials, structures, voxelSize, worldSettings.levels);
    JobSystem jobs(settings.value("workerThreads", 0));
    NullSink sink;
    World world(worldSettings, gen, materials, jobs, sink);

    WeatherController weather;
    weather.load(loadAsset("weather.json"));
    Sky sky;
    sky.load(loadAsset("atmosphere.json"));
    if (!options.weather.empty()) weather.usePreset(weather.presetIndex(options.weather));
    const float hour = options.hour.value_or(settings.value("startHour", 9.5f));
    weather.snap(hour);

    CreatureSystem creatures(loadAsset("creatures.json"), materials, static_cast<u64>(worldgen.value("seed", 1337)), voxelSize);

    PlayerSystem players(PlayerSettings::fromJson(settings.at("player")), voxelSize);
    entt::registry registry;
    const entt::entity player = registry.create();
    auto& tr = registry.emplace<Transform>(player);
    auto& body = registry.emplace<CharacterBody>(player);
    auto& pc = registry.emplace<PlayerControl>(player);
    players.configureBody(body);
    tr.position = options.position ? *options.position / static_cast<double>(voxelSize) : gen.findSpawn();
    if (!options.position) {
        // No --pos: look for forest at a pond near the spawn (all four species have a home there).
        const dvec3 s0 = tr.position;
        const double step = 12.0 / voxelSize;
        bool found = false;
        for (int r = 0; r < 160 && !found; ++r)
            for (int i = -r; i <= r && !found; ++i)
                for (int k = 0; k < 4 && !found; ++k) {
                    const int x = k == 0 ? i : (k == 1 ? r : (k == 2 ? -i : -r));
                    const int z = k == 0 ? -r : (k == 1 ? i : (k == 2 ? r : -i));
                    const dvec3 p = s0 + dvec3(x * step, 0, z * step);
                    const auto cl = gen.climateAt(p.x, p.z);
                    if (cl.waterKind != 2 || cl.water < cl.height + 0.5f / voxelSize) continue;
                    // A pond: is there forest within 25 m?
                    for (int a = 0; a < 8; ++a) {
                        const dvec3 q = p + dvec3(std::cos(a * 0.785) * 25.0 / voxelSize, 0, std::sin(a * 0.785) * 25.0 / voxelSize);
                        const auto c2 = gen.climateAt(q.x, q.z);
                        const std::string& b = gen.biomeName(c2.surfaceBiome);
                        if ((b == "forest" || b == "birch_forest") && c2.water < c2.height) {
                            tr.position = q;
                            found = true;
                            break;
                        }
                    }
                }
        log::info("Creature test: {} ({:.0f}, {:.0f}) m", found ? "Wald am Teich bei" : "kein Wald am Teich gefunden, Start bei",
                  tr.position.x * voxelSize, tr.position.z * voxelSize);
    }
    tr.position.y = std::ceil(gen.surfaceAt(tr.position.x, tr.position.z).height) + 2;
    body.position = tr.position;

    using clock = std::chrono::steady_clock;
    const auto t0 = clock::now();
    for (;;) {
        world.update(players.eyePosition(tr, body));
        const World::Stats st = world.stats();
        if (st.committedLevels == worldSettings.levels && st.pendingJobs == 0) break;
        if (std::chrono::duration<double>(clock::now() - t0).count() > 300) {
            log::error("Creature test: world did not load");
            return 1;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    const auto probe = gen.probe(tr.position);
    log::info("Creature test: Welt geladen in {:.1f} s bei ({:.1f}, {:.1f}, {:.1f}) m, Biom {}, {:.1f} Uhr, Wetter {}",
              std::chrono::duration<double>(clock::now() - t0).count(), tr.position.x * voxelSize, tr.position.y * voxelSize,
              tr.position.z * voxelSize, probe.surfaceBiome, hour, options.weather.empty() ? "Tagesablauf" : options.weather);

    CreatureContext ctx;
    ctx.world = &world;
    ctx.materials = &materials;
    ctx.generator = &gen;
    ctx.jobs = &jobs;
    ctx.voxelSize = voxelSize;
    ctx.playerEntity = player;
    auto fillContext = [&](double t, float dt) {
        ctx.time = t;
        ctx.dt = dt;
        ctx.hour = hour;
        const AtmosphereState& atm = weather.state();
        ctx.daylight = sky.light(hour, static_cast<float>(tr.position.y * voxelSize), atm).day;
        ctx.rain = std::clamp(atm.rain + atm.snow, 0.0f, 1.0f);
        ctx.player = tr.position;
        ctx.playerVelocity = body.velocity;
        ctx.playerSneaking = pc.sneaking;
        ctx.playerFlying = pc.flying;
    };
    fillContext(0.0, 0.0f);
    // Extra creatures near the start: --creatures roe_deer:3,robin
    {
        std::stringstream ss(options.creatureSpawn);
        for (std::string item; std::getline(ss, item, ',');) {
            if (item.empty()) continue;
            const auto colon = item.find(':');
            const std::string id = item.substr(0, colon);
            // roe_deer:3 or brimstone:2:baby (age baby|juvenile|adult)
            const auto colon2 = colon == std::string::npos ? std::string::npos : item.find(':', colon + 1);
            const int n = colon == std::string::npos ? 1 : std::stoi(item.substr(colon + 1, colon2 == std::string::npos ? std::string::npos : colon2 - colon - 1));
            int age = -1;
            if (colon2 != std::string::npos)
                for (int k = 0; k < 3; ++k)
                    if (item.substr(colon2 + 1) == ageName(static_cast<Age>(k))) age = k;
            const int placed = creatures.spawnNear(registry, ctx, id, n, tr.position, 0.0, 0.0f, age);
            log::info("Creature test: {} x {} gesetzt", placed, id);
        }
    }
    // The creature console commands of --exec (no console here): "set creatures.ignorePlayer 1",
    // "creature do <action> [species] [seconds]", "set weather.ice <m> [from second]" (ice on all water, D-W25).
    float iceMeters = -1.0f, iceFrom = 0.0f;
    std::vector<std::pair<float, float>> seasonLater; // "set creatures.season <phase> <from second>"
    std::string callSpecies;                          // "creature pack <species> <m>": the nearest pack this far east (D-C37)
    float callMeters = 0.0f;
    for (const std::string& script : options.exec) {
        std::stringstream ss(script);
        for (std::string cmd; std::getline(ss, cmd, ';');) {
            std::stringstream ws(cmd);
            std::vector<std::string> w;
            for (std::string x; ws >> x;) w.push_back(x);
            if (w.size() >= 3 && w[0] == "set" && w[1] == "creatures.ignorePlayer") creatures.ignorePlayer = w[2] == "1";
            else if (w.size() >= 4 && w[0] == "set" && w[1] == "creatures.season") seasonLater.emplace_back(std::stof(w[3]), std::stof(w[2])); // from second
            else if (w.size() >= 3 && w[0] == "set" && w[1] == "creatures.season") creatures.seasonOverride = std::stof(w[2]);
            else if (w.size() >= 3 && w[0] == "set" && w[1] == "weather.ice") {
                iceMeters = std::stof(w[2]);
                iceFrom = w.size() >= 4 ? std::stof(w[3]) : 0.0f;
            } else if (w.size() >= 4 && w[0] == "creature" && w[1] == "pack") {
                callSpecies = w[2];
                callMeters = std::stof(w[3]);
            } else if (w.size() >= 3 && w[0] == "creature" && w[1] == "do")
                log::info("Creature test: {} Tiere {}", creatures.forceAction(registry, ctx, w[2], w.size() >= 4 ? w[3] : "", w.size() >= 5 ? std::stof(w[4]) : 60.0f), w[2]);
            else if (!w.empty()) log::info("Creature test: --exec '{}' ignoriert", cmd);
        }
    }

    const double dt = 1.0 / 30.0;
    const dvec3 move = options.move ? *options.move : dvec3(0);
    std::map<std::string, std::map<std::string, int>> actionSeconds; // species -> action -> seconds
    double nextReport = 0.0, simMsMax = 0.0, simMsSum = 0.0;
    int frames = 0;
    const auto start = clock::now();
    for (double t = 0.0; t < options.creatureTest; t += dt) {
        fillContext(t, static_cast<float>(dt));
        for (auto& [from, phase] : seasonLater)
            if (from >= 0.0f && t >= from) {
                creatures.seasonOverride = phase;
                log::info("Creature test: Jahresphase {:.2f} ab t={:.1f}s", phase, t);
                from = -1.0f;
            }
        if (iceMeters >= 0.0f && t >= iceFrom) { // the game sets this from the weather each frame (Game.cpp)
            FrostProfile frost;
            frost.fill(iceMeters, 0.0f, 0.0f);
            world.setFrost(frost);
            log::info("Creature test: Eis {:.2f} m auf allem Wasser ab t={:.1f}s ({})", iceMeters, t, world.hasIce() ? "traegt" : "traegt nicht");
            iceMeters = -1.0f;
        }
        vox::Input in;
        bool walking = glm::length(dvec2(move.x, move.z)) > 1e-6;
        if (walking) tr.yaw = static_cast<float>(std::atan2(move.x, -move.z));
        if (!options.creatureApproach.empty()) {
            // Walk towards the nearest creature of that species (stop at 2 m).
            double best = 1e30;
            dvec3 target{0};
            for (auto [e, c, ct] : registry.view<Creature, Transform>().each()) {
                if (creatures.species(c.species).id != options.creatureApproach) continue;
                const double d = glm::length(ct.position - tr.position);
                if (d < best) {
                    best = d;
                    target = ct.position;
                }
            }
            walking = best * voxelSize > 2.0 && best < 1e29;
            if (walking) tr.yaw = static_cast<float>(std::atan2(target.x - tr.position.x, -(target.z - tr.position.z)));
        }
        if (walking) in.down[SDL_SCANCODE_W] = true;
        if (options.gait == "run") in.down[SDL_SCANCODE_LSHIFT] = true;
        if (options.gait == "sneak") in.down[SDL_SCANCODE_LCTRL] = true;
        const bool ready = world.isLoadedAround(tr.position);
        players.update(tr, body, pc, in, false, world, materials, ready, t, static_cast<float>(dt));
        world.update(players.eyePosition(tr, body));
        weather.update(static_cast<float>(dt), hour);

        const auto s0 = clock::now();
        const size_t before = creatures.count();
        const int homesBefore = creatures.homeStats().searches;
        creatures.update(registry, ctx);
        const double creatureMs = std::chrono::duration<double, std::milli>(clock::now() - s0).count();
        updateMovement(registry, world, materials, voxelSize, static_cast<float>(dt));
        const double ms = std::chrono::duration<double, std::milli>(clock::now() - s0).count();
        simMsSum += ms;
        simMsMax = std::max(simMsMax, ms);
        if (ms > 5.0) // name the cause of slow frames: population, home search or physics
            log::info("  Langsames Bild bei t={:.2f}s: {:.1f} ms (Tiere {:.1f} ms), {} -> {} Tiere, {} Heim-Suchen", t, ms, creatureMs, before,
                      creatures.count(), creatures.homeStats().searches - homesBefore);
        ++frames;

        for (auto [e, c, b] : registry.view<Creature, Brain>().each())
            if (b.action >= 0 && std::fmod(t, 1.0) < dt) {
                ++actionSeconds[creatures.species(c.species).label][creatures.species(c.species).actions[b.action].id];
                if (registry.get<Motion>(e).wallowing) ++actionSeconds[creatures.species(c.species).label]["(im Schlamm)"];
                if (registry.get<Motion>(e).inHome) ++actionSeconds[creatures.species(c.species).label]["(im Bau)"];
            }

        if (!callSpecies.empty() && t >= 1.0) {
            const bool ok = creatures.callPack(callSpecies, tr.position + dvec3(callMeters / voxelSize, 0, 0), tr.position);
            log::info("Creature test: naechstes Rudel ({}) {} m oestlich gesetzt: {}", callSpecies, callMeters, ok ? "ja" : "keins bekannt");
            callSpecies.clear();
        }
        if (t >= nextReport && static_cast<int>(t) % 10 == 0 && !creatures.packs().empty()) {
            const CreatureSystem::Pack* best = nullptr;
            auto far = [&](const CreatureSystem::Pack& p) { return std::hypot(p.pos.x - tr.position.x, p.pos.z - tr.position.z) * voxelSize; };
            for (const auto& p : creatures.packs())
                if (!best || far(p) < far(*best)) best = &p;
            log::info("  Rudel: {} bekannt, naechstes {:.0f} m ({}), Wegpunkt {:.0f} m entfernt, {:.1f} km gezogen, {}x erschienen", creatures.packs().size(),
                      far(*best), best->present ? "Tiere" : "Punkt", std::hypot(best->goal.x - best->pos.x, best->goal.z - best->pos.z) * voxelSize,
                      best->travelled / 1000.0, best->visits);
        }
        if (t >= nextReport) {
            nextReport += 1.0;
            std::map<std::string, int> perSpecies;
            for (auto [e, c] : registry.view<Creature>().each()) ++perSpecies[creatures.species(c.species).label];
            std::string counts;
            for (const auto& [k, n] : perSpecies) counts += std::format(" {} {}", k, n);
            log::info("t={:5.1f}s Spieler ({:.1f}, {:.1f}, {:.1f}) {} | {} Tiere:{} | Simulation {:.3f} ms", t, tr.position.x * voxelSize,
                      tr.position.y * voxelSize, tr.position.z * voxelSize, pc.sneaking ? "schleicht" : (walking ? "geht" : "steht"),
                      creatures.count(), counts, ms);
            // The nearest creatures of every species (at most 3 each).
            std::vector<std::pair<double, entt::entity>> near;
            for (auto [e, c, ct] : registry.view<Creature, Transform>().each())
                near.emplace_back(glm::length(ct.position - tr.position) * voxelSize, e);
            std::sort(near.begin(), near.end());
            std::map<u16, int> shown;
            for (const auto& [d, e] : near) {
                if (d > 45.0 || shown[registry.get<Creature>(e).species]++ >= 3) continue;
                log::info("    {:5.1f} m  y {:6.1f}  {}", d, registry.get<Transform>(e).position.y * voxelSize, creatures.describe(registry, e));
            }
        }
        std::this_thread::sleep_until(start + std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(t + dt)));
    }
    log::info("Creature test fertig: {} Frames, Simulation im Mittel {:.3f} ms, max {:.3f} ms", frames, simMsSum / std::max(frames, 1), simMsMax);
    for (const auto& [sp, acts] : actionSeconds) {
        std::string line;
        for (const auto& [a, n] : acts) line += std::format(" {} {}s", a, n);
        log::info("  {}:{}", sp, line);
    }
    for (const auto& s : creatures.soundCounts()) log::info("  Klang {}.{}: {}x", s.species, s.sound, s.count);
    if (creatures.remainsSeen() > 0) log::info("  Reste von Faengen: bis zu {} zugleich, {:.0f} s von Aasfressern befressen", creatures.remainsSeen(), creatures.remainsEaten());
    if (creatures.mobbings() > 0) log::info("  Greife und Eulen vertrieben (Hassen): {}", creatures.mobbings());
    if (creatures.sparFights() > 0) log::info("  Kaempfe unter Rivalen: {}", creatures.sparFights());
    for (const auto& cc : creatures.catchCounts()) log::info("  Fang: {} -> {} {}x", cc.hunter, cc.prey, cc.count);
    if (const auto& hs = creatures.homeStats(); hs.searches > 0)
        log::info("  Heim-Orte: {} Suchen ({:.2f} ms im Mittel, max {:.2f}), {} gefunden ({} unter Wurzeln/Totholz/Steinen), {}x hineingeschlüpft",
                  hs.searches, hs.ms / hs.searches, hs.maxMs, hs.found, hs.covered, hs.entered);
    if (creatures.fishTaken() > 0) log::info("  Fische gefangen: {}", creatures.fishTaken());
    if (creatures.antLoads() > 0) log::info("  Ameisen: {} Lasten in den Haufen getragen", creatures.antLoads());
    if (creatures.molePushes() > 0 || creatures.moleWalks() > 0)
        log::info("  Maulwurf: {} Schuebe, davon {} sichtbar, {} Huegel fertig, {}x oberirdisch", creatures.molePushes(), creatures.moleShows(), creatures.moleHills(), creatures.moleWalks());
    if (creatures.flowerVisits() > 0 || creatures.nestReturns() > 0)
        log::info("  Bluetenbesuche: {}, zurueck im Nest: {}", creatures.flowerVisits(), creatures.nestReturns());
    if (creatures.packKills() > 0 || creatures.brokeFree() > 0)
        log::info("  Rudeljagd: {} Risse, {} grosse Tiere losgerissen", creatures.packKills(), creatures.brokeFree());
    if (creatures.songFlights() > 0) log::info("  Singfluege: {} begonnen, {} gelandet, hoechstens {:.0f} m", creatures.songFlights(), creatures.songLandings(), creatures.songTop());
    if (creatures.hoverSpots() > 0) log::info("  Ruettelflug: {} Plaetze, {}x tiefer gegangen", creatures.hoverSpots(), creatures.hoverDrops());
    if (creatures.nestVisits() > 0) log::info("  Auf dem Horst: {}x", creatures.nestVisits());
    if (creatures.buildingSearches() > 0)
        log::info("  Gebaeude (D-C44): {} Suchen (max {:.2f} ms), {} gefunden, {}x auf Mauer/Turm gesetzt", creatures.buildingSearches(),
                  creatures.buildingMaxMs(), creatures.buildingsFound(), creatures.ledgeFlights());
    if (creatures.seaFlights() > 0 || creatures.plunges() > 0)
        log::info("  Stosstauchen: {} Flugstrecken ueber See, {} Stoesse, {} mit Fisch", creatures.seaFlights(), creatures.plunges(), creatures.plungeCatches());
    if (creatures.seaDives() > 0) log::info("  Robbenjagd: {} Fische unter Wasser gefangen", creatures.seaDives());
    if (creatures.hauledOut() > 0) log::info("  Robbenflucht: {}x an Land vor Orca oder Hai", creatures.hauledOut());
    if (creatures.seaRushes() > 0 || creatures.baitBalls() > 0) log::info("  Meeresjagd: {} Angriffe, {}x Koederball", creatures.seaRushes(), creatures.baitBalls());
    if (creatures.breaths() > 0) log::info("  Meeressaeuger: {}x aufgetaucht, {} Spruenge", creatures.breaths(), creatures.seaLeaps());
    if (!creatures.packs().empty()) {
        int visits = 0;
        double km = 0;
        for (const auto& p : creatures.packs()) visits += p.visits, km += p.travelled / 1000.0;
        log::info("  Rudel (D-C37): {} bekannt, zusammen {:.1f} km als Punkt gezogen, {}x als Tiere erschienen, {}x fern geheult", creatures.packs().size(), km, visits, creatures.farHowls());
    }
    if (creatures.departures() > 0) log::info("  Zugvoegel: {} abgezogen", creatures.departures());
    if (creatures.warnCalls() > 0)
        log::info("  Warnrufe: {} Frames mit Rufer, {}x Alarm bei Zuhörern ausgelöst", creatures.warnCalls(), creatures.warnHeard());
    if (creatures.leaps() > 0) log::info("  Mäusesprünge: {}, davon {} Fänge", creatures.leaps(), creatures.leapCatches());
    if (const auto ms = creatures.mudStats(); ms.searches > 0)
    {
        log::info("  Suhlen: {} Schlammsuchen ({:.1f} ms im Mittel), {} mit Suhle", ms.searches, ms.ms / ms.searches, ms.found);
        for (const dvec3& p : ms.spots) log::info("    Suhle bei ({:.1f}, {:.1f}, {:.1f})", p.x * voxelSize, p.y * voxelSize, p.z * voxelSize);
    }
    if (auto* nav = creatures.nav()) {
        const auto& ns = nav->stats();
        log::info("  Navigation: {} Kacheln gebaut ({:.1f} ms je Kachel), {} Anfragen: {} gefunden, {} teilweise, {} wartend, {} "
                  "gescheitert, Suche {:.2f} ms im Mittel",
                  ns.tilesBuilt, ns.buildMs / std::max<u64>(ns.tilesBuilt, 1), ns.requests, ns.found, ns.partial, ns.pending, ns.failed,
                  ns.searchMs / std::max<u64>(ns.found + ns.partial, 1));
    }
    return 0;
}

} // namespace game::creatures
