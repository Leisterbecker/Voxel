#include "AudioTest.hpp"

#include "PlayerAudio.hpp"
#include "WeatherEnvironment.hpp"
#include "audio/WorldSounds.hpp"
#include "render/Sky.hpp"
#include "core/JobSystem.hpp"
#include "core/Log.hpp"
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/World.hpp"
#include "world/WorldGenerator.hpp"

#include <entt/entt.hpp>
#include <nlohmann/json.hpp>

#include <chrono>
#include <sstream>
#include <cmath>
#include <format>
#include <thread>

namespace game {

using namespace vox;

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

int runAudioTest(const LaunchOptions& options) {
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
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), materials, structures, voxelSize, worldSettings.levels);
    JobSystem jobs(settings.value("workerThreads", 0));
    NullSink sink;
    World world(worldSettings, gen, materials, jobs, sink);

    audio::OfflineOutput out{options.audioOut, options.audioLog};
    audio::AudioSettings as = audio::AudioSettings::fromJson(settings.value("audio", nlohmann::json::object()));
    as.enabled = true;
    if (!options.hrtf.empty()) as.hrtf = options.hrtf;
    audio::AudioSystem audio(as, loadAsset("sounds.json"), materials, voxelSize, /*offline=*/!options.audioDevice, out);
    audio::addWorldSoundCauses(audio);
    // Weather as in the game: schedule or --weather preset; the sky's lightning for thunder.
    WeatherController weather;
    weather.load(loadAsset("weather.json"));
    Sky sky;
    sky.load(loadAsset("atmosphere.json"));
    if (!options.weather.empty()) weather.usePreset(weather.presetIndex(options.weather));
    const float hour = options.hour.value_or(settings.value("startHour", 9.5f));
    weather.snap(hour);
    const float fogBase = 0.0f; // sea level; the game uses the valley floor around the camera
    WeatherEnvironment weatherEnv(weather, hour, fogBase, voxelSize);
    weatherEnv.setSky(&sky);
    audio.setEnvironmentProvider(&weatherEnv);
    // --exec with `set` lines as in the game, for the weather of the test: weather.<field> (manual weather, at once),
    // and wind.snowDrift. Other commands are ignored.
    for (const std::string& line : options.exec) {
        std::istringstream all(line);
        for (std::string cmd; std::getline(all, cmd, ';');) {
            std::istringstream in(cmd);
            std::string verb, name;
            float value = 0.0f;
            if (!(in >> verb >> name >> value) || verb != "set") {
                if (!verb.empty()) log::warn("Audio test: ignored '{}'", cmd);
                continue;
            }
            if (name.starts_with("weather.")) {
                if (float* f = atmosphereField(weather.manual(), name.substr(8))) {
                    *f = value;
                    weather.snap(hour);
                } else log::warn("Audio test: unknown weather field {}", name);
            } else if (name == "wind.snowDrift") sky.snowDriftStrength = value;
            else log::warn("Audio test: ignored '{}'", cmd);
        }
    }

    PlayerSystem players(PlayerSettings::fromJson(settings.at("player")), voxelSize);
    entt::registry registry;
    const entt::entity player = registry.create();
    auto& tr = registry.emplace<Transform>(player);
    auto& body = registry.emplace<CharacterBody>(player);
    auto& pc = registry.emplace<PlayerControl>(player);
    players.configureBody(body);
    tr.position = options.position ? *options.position / static_cast<double>(voxelSize) : gen.findSpawn();
    // Above the terrain: start on the ground. Below it (caves from --find-caves): keep the given height.
    const double ground = std::ceil(gen.surfaceAt(tr.position.x, tr.position.z).height);
    if (!options.position || (!options.fly && tr.position.y > ground)) tr.position.y = ground;
    body.position = tr.position;
    pc.flying = options.fly;
    PlayerAudio playerAudio(audio, materials, voxelSize);

    // Walking direction and gait.
    const dvec3 move = options.move ? *options.move : dvec3(0);
    if (glm::length(dvec2(move.x, move.z)) > 1e-6) tr.yaw = static_cast<float>(std::atan2(move.x, -move.z));

    using clock = std::chrono::steady_clock;
    const auto t0 = clock::now();
    for (;;) {
        world.update(players.eyePosition(tr, body));
        const World::Stats st = world.stats();
        if (st.committedLevels == worldSettings.levels && st.pendingJobs == 0) break;
        if (std::chrono::duration<double>(clock::now() - t0).count() > 300) {
            log::error("Audio test: world did not load");
            return 1;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    log::info("Audio test: world loaded in {:.1f} s at ({:.1f}, {:.1f}, {:.1f}) m, gait {}",
              std::chrono::duration<double>(clock::now() - t0).count(), tr.position.x * voxelSize, tr.position.y * voxelSize,
              tr.position.z * voxelSize, options.gait);

    const double dt = 1.0 / 60.0;
    double nextReport = 0.0, nextJump = options.jumpEvery > 0 ? options.jumpEvery : 1e30;
    double audioMsSum = 0.0, audioMsMax = 0.0;
    int frames = 0;
    const auto start = clock::now();
    for (double t = 0.0; t < options.audioTest; t += dt) {
        Input in;
        if (options.move) in.down[SDL_SCANCODE_W] = true;
        if (options.gait == "run") in.down[SDL_SCANCODE_LSHIFT] = true;
        if (options.gait == "sneak") in.down[SDL_SCANCODE_LCTRL] = true;
        if (t >= nextJump) {
            in.down[SDL_SCANCODE_SPACE] = in.pressed[SDL_SCANCODE_SPACE] = true;
            nextJump += options.jumpEvery;
        }
        const bool ready = world.isLoadedAround(tr.position);
        players.update(tr, body, pc, in, false, world, materials, ready, t, static_cast<float>(dt));
        const dvec3 eye = players.eyePosition(tr, body);
        world.update(eye);

        weather.update(static_cast<float>(dt), hour);
        FrostProfile frost; // frozen water carries (D-W25)
        frost.fill(weather.state().ice, weather.state().frost, 0.0f);
        if (weather.state().seaIce > 0.0f) frost.sea.level = frost.seaHere = weather.state().seaIce; // D-W45
        frost.sea.open = weather.state().seaIceOpen;
        world.setFrost(frost);
        sky.setObserver(eye * static_cast<double>(voxelSize), fogBase);
        sky.wind().terrain.update(dvec2(eye.x, eye.z) * static_cast<double>(voxelSize),
                                  [&gen](float* out, dvec2 c, int n, float spacing) { gen.broadHeights(out, c, n, spacing); },
                                  [](std::function<void()> job) { job(); });
        sky.update(static_cast<float>(dt), hour, weather.state());
        weatherEnv.onLightning(sky.strike());
        const auto a0 = clock::now();
        playerAudio.update(tr, body, pc, world, t, static_cast<float>(dt));
        audio::AudioSystem::Frame f;
        f.world = &world;
        f.generator = &gen;
        f.jobs = &jobs;
        f.registry = &registry;
        f.listener = eye;
        f.forward = players.forward(tr);
        f.time = t;
        f.dt = static_cast<float>(dt);
        f.hour = hour;
        audio.update(f);
        const double ms = std::chrono::duration<double, std::milli>(clock::now() - a0).count();
        audioMsSum += ms;
        audioMsMax = std::max(audioMsMax, ms);
        frames++;

        if (t >= nextReport) {
            nextReport += 1.0;
            const auto& a = audio.acousticState();
            const auto s = audio.stats();
            std::string prov;
            for (const auto& p : audio.providerStatus()) prov += " | " + p;
            const auto& env = audio.environment();
            prov += std::format(" | env wind {:.1f} m/s (hier {:.1f}) gust {:.2f} precip {:.2f}{} thunder {:.2f} fog {:.2f} snow cover {:.2f} "
                                "depth {:.2f} m loose {:.2f} hail {:.2f} T {:.1f} C | Schnee in der Sonde {:.2f}",
                                env.windSpeed, glm::length(env.localWind), env.gustiness, env.precipitation, env.snow ? " (Schnee)" : "",
                                env.thunder, env.fog, env.snowCover, env.snowDepth, env.snowLoose, env.hail, env.temperature, a.snow);
            log::info("t={:4.1f}s pos=({:.1f},{:.1f},{:.1f}) {} {} ground={} water={} | {} encl={:.2f} sky={:.2f} d={:.1f}m "
                      "rt60={:.2f}s wet={:.2f} | voices {}/{} sources {} | peak {:.1f} dB rms {:.1f} dB{}",
                      t, tr.position.x * voxelSize, tr.position.y * voxelSize, tr.position.z * voxelSize, playerAudio.gaitName(),
                      playerAudio.surfaceName(), body.onGround ? 1 : 0, body.inLiquid ? 1 : 0, a.label, a.enclosure, a.skyOpen,
                      a.meanDistance, a.reverbTime, a.reverbWet, s.voices, s.voiceCapacity, s.sources,
                      20.0f * std::log10(std::max(options.audioDevice ? audio.outputPeak() : s.peak, 1e-6f)), 20.0f * std::log10(std::max(s.rms, 1e-6f)), prov);
        }
        // Real time, so world streaming keeps up as in the game.
        std::this_thread::sleep_until(start + std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(t + dt)));
    }
    const auto s = audio.stats();
    log::info("Audio test done: {} frames, audio update avg {:.3f} ms, max {:.3f} ms, {} sounds started, {} dropped", frames,
              audioMsSum / std::max(frames, 1), audioMsMax, s.started, s.dropped);
    log::info("  per phase avg/max ms: probe {:.3f}/{:.2f}, causes {:.3f}/{:.2f}, occlusion {:.3f}/{:.2f}, voices {:.3f}/{:.2f}",
              s.avgMs[0], s.maxMs[0], s.avgMs[1], s.maxMs[1], s.avgMs[2], s.maxMs[2], s.avgMs[3], s.maxMs[3]);
    return 0;
}

} // namespace game
