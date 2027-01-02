#include "Game.hpp"
#include "world/SnowDrift.hpp"
#include "world/Monsoon.hpp"
#include "Movement.hpp"

#include "audio/WorldSounds.hpp"
#include "core/Log.hpp"
#include "core/Paths.hpp"
#include "core/Profiler.hpp"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_vulkan.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <numbers>
#include <sstream>

namespace game {

namespace {

nlohmann::json loadJson(const std::string& relative) {
    return nlohmann::json::parse(paths::readText(paths::asset(relative)), nullptr, true, /*ignore_comments=*/true);
}

std::vector<double> parseNumbers(const std::string& s) {
    std::vector<double> out;
    std::stringstream ss(s);
    std::string item;
    while (std::getline(ss, item, ',')) out.push_back(std::stod(item));
    return out;
}

} // namespace

LaunchOptions LaunchOptions::parse(int argc, char** argv) {
    LaunchOptions o;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) throw std::runtime_error("Missing value for " + a);
            return argv[++i];
        };
        if (a == "--screenshot") o.screenshot = next();
        else if (a == "--pos") {
            const auto v = parseNumbers(next());
            if (v.size() == 3) o.position = dvec3(v[0], v[1], v[2]);
        } else if (a == "--look") {
            const auto v = parseNumbers(next());
            if (v.size() == 2) o.look = vec2(static_cast<float>(v[0]), static_cast<float>(v[1]));
        } else if (a == "--hour") o.hour = std::stof(next());
        else if (a == "--weather") o.weather = next();
        else if (a == "--volumetric") o.volumetricQuality = std::stoi(next());
        else if (a == "--fly") o.fly = true;
        else if (a == "--validation") o.validation = true;
        else if (a == "--hidden") o.hidden = true;
        else if (a == "--size") {
            const auto v = parseNumbers(next());
            if (v.size() == 2) {
                o.width = static_cast<int>(v[0]);
                o.height = static_cast<int>(v[1]);
            }
        } else if (a == "--debug-view") o.debugView = std::stoi(next());
        else if (a == "--settings") o.settingsOverride = next();
        else if (a == "--map") o.map = next();
        else if (a == "--map-radius") {
            o.mapRadius = std::stod(next());
            o.mapRadiusSet = true;
        } else if (a == "--map-size") o.mapSize = std::clamp(std::stoi(next()), 64, 8192);
        else if (a == "--map-layer") {
            const std::string id = next();
            const auto layer = parseMapLayer(id);
            if (!layer) throw std::runtime_error("Unknown map layer: " + id +
                                                 " (biomes, height, temperature, humidity, underground, caves)");
            o.mapParams.layer = *layer;
            o.mapParamsSet = true;
        } else if (a == "--map-depth") {
            o.mapParams.depth = std::stof(next());
            o.mapParams.absolute = false;
            o.mapParamsSet = true;
        } else if (a == "--map-y") {
            o.mapParams.y = std::stof(next());
            o.mapParams.absolute = true;
            o.mapParamsSet = true;
        } else if (a == "--show-map") o.showMap = true;
        else if (a == "--ui") o.screenshotUi = true;
        else if (a == "--exec") o.exec.push_back(next());
        else if (a == "--script") o.script = next();
        else if (a == "--scene") o.scene = next();
        else if (a == "--out") o.out = next();
        else if (a == "--bookmark") o.bookmark = next();
        else if (a == "--compare") {
            o.compare.push_back(next());
            o.compare.push_back(next());
        }
        else if (a == "--find-caves") o.findCaves = true;
        else if (a == "--find") o.find = next();
        else if (a == "--find-radius") o.findRadius = std::stod(next());
        else if (a == "--catalog") o.catalog = next();
        else if (a == "--catalog-filter") o.catalogFilter = next();
        else if (a == "--orography") o.orographyMap = next();
        else if (a == "--planet-map") o.planetMap = next();
        else if (a == "--planet-layer") o.planetLayer = next();
        else if (a == "--move") {
            const auto v = parseNumbers(next());
            if (v.size() == 3) o.move = dvec3(v[0], v[1], v[2]);
        } else if (a == "--move-frames") o.moveFrames = std::stoi(next());
        else if (a == "--stream-test") o.streamTest = std::stod(next());
        else if (a == "--walk") o.walk = true;
        else if (a == "--features-off") {
            std::stringstream list(next());
            for (std::string f; std::getline(list, f, ',');) {
                if (f == "shadows") o.featuresOff |= FEATURE_SHADOWS;
                else if (f == "ao") o.featuresOff |= FEATURE_AO;
                else if (f == "indirect") o.featuresOff |= FEATURE_SKY_OCCLUSION;
                else if (f == "water") o.featuresOff |= FEATURE_WATER;
                else if (f == "temporal") o.featuresOff |= FEATURE_TEMPORAL;
                else if (f == "exposure") o.featuresOff |= FEATURE_AUTO_EXPOSURE;
                else if (f == "volumetric") o.volumetricQuality = 0;
                else if (f == "weather") o.featuresOff |= FEATURE_WEATHER;
                else throw std::runtime_error("Unknown feature: " + f);
            }
        }
        else if (a == "--move-realtime") o.moveRealtime = true;
        else if (a == "--capture-every") o.captureEvery = std::stoi(next());
        else if (a == "--map-verify") o.mapVerify = true;
        else if (a == "--audio-test") o.audioTest = std::stod(next());
        else if (a == "--weather-test") o.weatherTest = std::stod(next());
        else if (a == "--weather-day") o.weatherTestDay = std::stoi(next());
        else if (a == "--audio-out") o.audioOut = next();
        else if (a == "--audio-log") o.audioLog = next();
        else if (a == "--synth-sounds") o.synthSounds = next();
        else if (a == "--gait") o.gait = next();
        else if (a == "--jump-every") o.jumpEvery = std::stod(next());
        else if (a == "--audio-device") o.audioDevice = true;
        else if (a == "--hrtf") o.hrtf = next();
        else if (a == "--hrtf-test") o.hrtfTest = true;
        else if (a == "--json-edit-test") o.jsonEditTest = true;
        else if (a == "--creature-catalog") o.creatureCatalog = next();
        else if (a == "--player-catalog") o.playerCatalog = next();
        else if (a == "--camera-log") o.cameraLog = next();
        else if (a == "--third-person") o.thirdPerson = true;
        else if (a == "--creature-test") o.creatureTest = std::stod(next());
        else if (a == "--creatures") o.creatureSpawn = next();
        else if (a == "--approach") o.creatureApproach = next();
        else if (a == "--help") {
            std::printf("voxelgame [--pos x,y,z] [--look yaw,pitch] [--hour h] [--weather preset] [--volumetric 0-3]\n"
                        "          [--fly] [--size w,h]\n"
                        "          [--screenshot file.bmp [--ui]] [--validation] [--debug-view 0-8]\n"
                        "          [--move vx,vy,vz] [--move-frames n] [--walk] [--move-realtime]\n"
                        "          [--capture-every n] [--stream-test seconds]\n"
                        "          [--features-off shadows,ao,indirect,water,temporal,exposure,volumetric]\n"
                        "          [--settings override.json] [--show-map] [--catalog dir [--catalog-filter id,id]]\n"
                        "          [--creature-catalog dir [--catalog-filter robin,roe_deer]]\n"
                        "          [--creature-test seconds [--creatures roe_deer:3,robin] [--approach roe_deer] [--gait sneak|walk|run]]\n"
                        "          [--map file.bmp [--map-radius m] [--map-size px] [--find-caves] [--map-verify]]\n"
                        "          [--find biome|patch|poi [--pos x,y,z] [--find-radius m]]\n"
                        "          [--orography file.bmp [--pos x,y,z] [--weather name]]\n"
                        "          [--planet-map file.bmp [--planet-layer height|plates|crust|temperature|precipitation|climate|snow] [--map-size px]]\n"
                        "          [--map-layer biomes|height|temperature|humidity|underground|caves|moisture|soil|aspect|region|stands|rock|position]\n"
                        "          [--map-depth m | --map-y m] [--exec \"befehl; befehl\"] [--script datei]\n"
                        "          [--scene szene.json [--out ordner]] [--bookmark name] [--compare a b [--out ordner]]\n"
                        "          [--audio-test seconds [--gait sneak|walk|run] [--jump-every s] [--audio-device]] [--audio-out mix.wav]\n"
                        "          [--hrtf auto|on|off] [--hrtf-test] [--json-edit-test]\n"
                        "          [--audio-log events.csv] [--synth-sounds dir]\n");
            std::exit(0);
        }
    }
    return o;
}

Game::Game(const LaunchOptions& options) : options_(options) {
    console_ = std::make_unique<Console>(); // first, so it shows the startup log
    prepareScene();                         // scene settings, patches and window size go into the first load
    scripted_ = scripted_ || !options_.script.empty();
    LoadedAssets assets = loadAssets();
    assetJson_ = std::move(assets.json);
    voxelSize_ = assets.voxelSize;
    worldSettings_ = assets.world;
    materials_ = std::move(assets.materials);
    renderer_.snowMaterial = materials_->find("snow"); // snow height field (D-R6)
    renderer_.setMaterialSeasons(materials_->seasonData()); // colors over the year (D-R11)
    structures_ = std::move(assets.structures);
    generator_ = std::move(assets.generator);
    const nlohmann::json& settings = assetJson_.settings;
    const auto& rs = settings.at("renderer");
    RenderSettings renderSettings;
    renderSettings.renderScale = rs.value("renderScale", 1.0f);
    renderSettings.vsync = rs.value("vsync", true);
    renderSettings.validation = options.validation || rs.value("validation", false);
    fovDeg_ = rs.value("fov", 75.0f);
    sunSoftnessDeg_ = rs.value("sunSoftnessDeg", sunSoftnessDeg_);
    indirectStrength_ = rs.value("indirectStrength", indirectStrength_);
    historyFrames_ = rs.value("historyFrames", historyFrames_);
    if (const auto air = rs.find("caveAir"); air != rs.end()) { // D-H39
        caveHaze_ = air->value("haze", caveHaze_);
        renderer_.caveGlow = air->value("glow", renderer_.caveGlow);
        renderer_.caveGlowLimit = air->value("limit", renderer_.caveGlowLimit);
        renderer_.caveGlowSteps = air->value("steps", renderer_.caveGlowSteps);
    }
    accumulateFrames_ = rs.value("screenshotAccumulateFrames", accumulateFrames_);
    lodRegions_ = rs.value("lodRegions", lodRegions_);
    renderer_.lightSampling = rs.value("lightSampling", renderer_.lightSampling);
    renderer_.lightBounce = rs.value("lightBounce", renderer_.lightBounce);
    renderer_.leafLight = std::clamp(rs.value("leafLight", renderer_.leafLight), 0.0f, 2.0f);
    if (rs.contains("bloom")) {
        const auto& b = rs["bloom"];
        renderer_.bloom = std::clamp(b.value("strength", renderer_.bloom), 0.0f, 2.0f);
        renderer_.bloomThreshold = std::clamp(b.value("threshold", renderer_.bloomThreshold), 0.0f, 7.0f);
        renderer_.bloomSpread = std::clamp(b.value("spread", renderer_.bloomSpread), 0.1f, 1.5f);
    }
    renderer_.leafFall = rs.value("leafFall", renderer_.leafFall);
    if (const auto ll = rs.find("leafLitter"); ll != rs.end() && ll->is_object()) {
        renderer_.leafLitter = ll->value("strength", renderer_.leafLitter);
        renderer_.leafLitterSize = ll->value("leafSize", renderer_.leafLitterSize);
        renderer_.leafLitterDepth = ll->value("fullDepth", renderer_.leafLitterDepth);
    }
    renderer_.lightThreshold = rs.value("lightThreshold", renderer_.lightThreshold);
    if (const auto ts = rs.find("treeSway"); ts != rs.end() && ts->is_object()) {
        treeWind_.strength = ts->value("strength", treeWind_.strength);
        treeWind_.flutter = ts->value("flutter", treeWind_.flutter);
    }
    if (const auto gb = rs.find("grassBlades"); gb != rs.end() && gb->is_object()) {
        renderer_.grassBlades = gb->value("range", renderer_.grassBlades);
        renderer_.grassLight = gb->value("light", renderer_.grassLight);
    }
    if (const auto ws = rs.find("windSway"); ws != rs.end() && ws->is_object()) {
        renderer_.windSway = ws->value("strength", renderer_.windSway);
        renderer_.windSwayRange = ws->value("range", renderer_.windSwayRange);
        renderer_.windSwayLean = ws->value("lean", renderer_.windSwayLean);
        renderer_.windSwayFlutter = ws->value("flutter", renderer_.windSwayFlutter);
    }
    renderer_.farShadows = rs.value("farShadows", renderer_.farShadows);
    if (const auto wf = rs.find("waterFx"); wf != rs.end() && wf->is_object()) {
        renderer_.fallSpeed = wf->value("fallSpeed", renderer_.fallSpeed);
        renderer_.foamRate = wf->value("foamRate", renderer_.foamRate);
        renderer_.mistDensity = wf->value("mist", renderer_.mistDensity);
        renderer_.caustics = wf->value("caustics", renderer_.caustics);
        renderer_.waterMirror = wf->value("mirror", renderer_.waterMirror);
        waterSpecks_ = wf->value("specks", waterSpecks_);
        lens_.strength = std::clamp(wf->value("lens", lens_.strength), 0.0f, 1.0f);
        lens_.rainStrength = std::clamp(wf->value("rainLens", lens_.rainStrength), 0.0f, 1.0f);
        waterShafts_ = wf->value("shafts", waterShafts_);
        bubbles_.density = wf->value("bubbles", bubbles_.density);
        caveGlimmer_ = wf->value("glimmer", caveGlimmer_);
        shaftShade_ = wf->value("shaftShade", shaftShade_);
        trueDepth_ = wf->value("trueDepth", trueDepth_);
    }
    if (const auto sr = rs.find("snowRelief"); sr != rs.end() && sr->is_object()) {
        renderer_.snowRelief = sr->value("strength", renderer_.snowRelief);
        renderer_.snowReliefFade = sr->value("fade", renderer_.snowReliefFade);
        renderer_.snowShadowRange = sr->value("shadowRange", renderer_.snowShadowRange);
    }
    taa_ = rs.value("taa", taa_);
    lodBand_ = rs.value("lodBand", lodBand_);
    if (rs.contains("autoExposure")) {
        const auto& ae = rs["autoExposure"];
        exposureParams_ = vec4(ae.value("referenceLuminance", exposureParams_.x), ae.value("strength", exposureParams_.y),
                               ae.value("min", exposureParams_.z), ae.value("max", exposureParams_.w));
        darkExposureMax_ = ae.value("darkMax", darkExposureMax_);
        if (const auto ls = ae.find("litShare"); ls != ae.end() && ls->is_array() && ls->size() == 2)
            litShareRange_ = vec2(ls->at(0).get<float>(), ls->at(1).get<float>());
    }
    hour_ = options.hour.value_or(settings.value("startHour", 9.5f));
    if (rs.contains("volumetric")) {
        const auto& v = rs["volumetric"];
        volumetricQuality_ = v.value("quality", volumetricQuality_);
        volumetricRange_ = v.value("range", volumetricRange_);
    }
    if (options.volumetricQuality >= 0) volumetricQuality_ = options.volumetricQuality;
    {
        const nlohmann::json wj = loadJson("weather.json");
        weather_.load(wj);
        if (wj.contains("orography")) orography_.params.load(wj.at("orography"));
        if (wj.contains("placeMood")) placeMood_.params.load(wj.at("placeMood"));
        if (wj.contains("waves")) waves_.params.load(wj.at("waves"));
        if (wj.contains("afterRain")) afterRain_.params.load(wj.at("afterRain"));
        if (wj.contains("heat")) heat_.params.load(wj.at("heat"));
        if (wj.contains("sandstorm")) sandStorm_.params.load(wj.at("sandstorm"));
        if (wj.contains("tornado")) tornado_.params.load(wj.at("tornado"));
        sky_.tornado = &tornado_;
        if (wj.contains("avalanche")) avalanche_.params.load(wj.at("avalanche"));
        if (wj.contains("body")) bodyClimate_.params.load(wj.at("body"));
        weather_.setSandStorm(&sandStorm_);
        if (const auto& d = assetJson_.worldgen; d.contains("dunes") && d["dunes"].contains("motion")) duneMotion_.load(d["dunes"]["motion"]); // D-G51
        if (wj.contains("sandPlumes")) sandPlumes_.params.load(wj.at("sandPlumes"));
        renderer_.sandPlumes = &sandPlumes_;
        if (wj.contains("currents")) riverFlow_.params.load(wj.at("currents")); // D-W52
        if (wj.contains("surf")) surf_.params.load(wj.at("surf"));
        renderer_.surf = &surf_;
        sky_.sandStorm = &sandStorm_;
        if (wj.contains("hurricanes")) hurricanes_.params.load(wj.at("hurricanes")); // D-W54
        if (wj.contains("tides")) tides_.params.load(wj.at("tides")); // D-W56
        if (wj.contains("stormDamage")) {
            stormWatch_.params.load(wj.at("stormDamage")); // D-W58
            if (const auto& s = wj.at("stormDamage"); s.contains("topple")) treeFalls_.params.load(s.at("topple"));
        }
        if (wj.contains("mountainClouds")) mountainClouds_.params.load(wj.at("mountainClouds"));
        // Weather simulation (D-W9): the game's default source; scripts and screenshots keep the day schedule
        // (stable regression images) unless --weather sim asks for it.
        if (wj.contains("simulation")) {
            weatherSim_.load(wj.at("simulation"), weather_.presets());
            weather_.setSimulation(&weatherSim_);
            // --weather-day also sets the game's first day (screenshots start in that season without blending).
            weather_.setDay(options.weatherTestDay >= 0 ? options.weatherTestDay : wj.at("simulation").value("startDay", 0));
        }
        const bool scripted = !options.screenshot.empty() || !options.exec.empty() ||
                              !options.script.empty() || !options.scene.empty();
        if (options.weather == "sim") weather_.useSimulation();
        else if (!options.weather.empty()) weather_.usePreset(weather_.presetIndex(options.weather));
        else if (!scripted && wj.value("defaultSource", "") == "simulation") weather_.useSimulation();
    }
    sky_.load(loadJson("atmosphere.json"));
    weather_.snap(hour_);
    debugView_ = options.debugView;
    features_ &= ~options.featuresOff;

    resolveBuildMaterials(settings);

    jobs_ = std::make_unique<JobSystem>(settings.value("workerThreads", 0));
    // Long side jobs share a part of the workers so chunks keep streaming (D-T11).
    for (const char* c : {"Talnebel", "Stimmung", "Baeume im Wind", "Orographie", "Wind im Gelaende", "Bergwolken", "Fernfeld"})
        jobs_->setBackground(c);
    log::info("Job system: {} worker threads ({} for side jobs)", jobs_->threadCount(), jobs_->backgroundLimit());

    const auto& win = settings.at("window");
    window_ = std::make_unique<Window>("Voxel", options_.width ? options_.width : win.value("width", 1600),
                                       options_.height ? options_.height : win.value("height", 900), options.hidden);
    vk_.init(window_->handle(), renderSettings.validation);
    initGpuWorld(settings);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::StyleColorsDark();
    ImGui::GetStyle().WindowRounding = 4.0f;
    ImGui_ImplSDL3_InitForVulkan(window_->handle());
    renderer_.init(vk_, window_->handle(), gpuWorld_, renderSettings);

    world_ = std::make_unique<World>(worldSettings_, *generator_, *materials_, *jobs_, gpuWorld_);
    map_ = std::make_unique<MapView>(vk_, renderer_, *jobs_, *generator_);
    structureBrowser_ = std::make_unique<StructureBrowser>(*jobs_);
    // Personal settings only in interactive runs: scripts, scenes and screenshots stay reproducible (D-T8).
    userSettings_ = std::make_unique<UserSettings>(options.screenshot.empty() && options.exec.empty() &&
                                                   options.script.empty() && options.scene.empty());
    if (const nlohmann::json* j = userSettings_->section("map")) map_->applySettings(*j);
    if (const nlohmann::json* j = userSettings_->section("ui")) {
        showUi_ = j->value("debugWindow", showUi_);
        profiler_.open = j->value("profiler", profiler_.open);
        structureBrowser_->open = j->value("structures", structureBrowser_->open);
        inspector_.open = j->value("inspector", inspector_.open);
    }
    if (const nlohmann::json* j = userSettings_->section("console"); j && j->contains("history") && (*j)["history"].is_array())
        console_->setHistory((*j)["history"].get<std::vector<std::string>>());
    if (!userSettings_->enabled() || options.mapParamsSet) map_->params() = options.mapParams;
    if (options.mapRadiusSet) map_->setViewRadius(options.mapRadius);
    players_ = std::make_unique<PlayerSystem>(PlayerSettings::fromJson(settings.at("player")), voxelSize_);

    // Player entity.
    player_ = registry_.create();
    auto& tr = registry_.emplace<Transform>(player_);
    auto& body = registry_.emplace<CharacterBody>(player_);
    auto& pc = registry_.emplace<PlayerControl>(player_);
    registry_.emplace<Locomotion>(player_);
    registry_.emplace<player::CameraRig>(player_).thirdPerson = options.thirdPerson;
    players_->configureBody(body);
    if (options.position) tr.position = *options.position / static_cast<double>(voxelSize_);
    else tr.position = generator_->findSpawn();
    if (options.look) {
        tr.yaw = glm::radians(options.look->x);
        tr.pitch = glm::radians(options.look->y);
    }
    pc.flying = options.fly;
    body.position = tr.position;
    if (!options.bookmark.empty()) {
        const Bookmark* b = dev_->findBookmark(options.bookmark);
        if (!b) throw std::runtime_error("Unbekannter Bookmark: " + options.bookmark);
        setCamera(b->camera);
        if (b->hour && !options.hour) hour_ = *b->hour;
    }
    world_->prepareGround(tr.position);
    ground_ = std::make_unique<GroundJobs>(*jobs_);
    if (options.showMap) map_->setFullscreen(true, tr.position);
    initAudio();
    log::info("Spawn at ({:.1f}, {:.1f}, {:.1f}) m", tr.position.x * voxelSize_, tr.position.y * voxelSize_,
              tr.position.z * voxelSize_);

    std::vector<std::filesystem::path> extra;
    if (!options.settingsOverride.empty()) extra.push_back(std::filesystem::absolute(options.settingsOverride));
    watcher_ = std::make_unique<AssetWatcher>(paths::assetRoot(), std::move(extra));
    registerCommands();
    registerToolCommands();
    initCreatures();
    initPlayerBody(settings);
    registerCreatureCommands();
}

void Game::storeUserSettings() {
    userSettings_->store("map", map_->settings());
    userSettings_->store("ui", {{"debugWindow", showUi_}, {"profiler", profiler_.open}, {"inspector", inspector_.open},
                                {"structures", structureBrowser_->open}});
    const auto& h = console_->history();
    const size_t keep = std::min<size_t>(h.size(), 100);
    userSettings_->store("console", {{"history", std::vector<std::string>(h.end() - static_cast<std::ptrdiff_t>(keep), h.end())}});
}

Game::~Game() {
    if (userSettings_ && map_) storeUserSettings();
    if (vk_.device) vkDeviceWaitIdle(vk_.device);
    playerAudio_.reset();
    audio_.reset();
    map_.reset();
    ground_.reset();
    world_.reset();
    farField_.reset(); // likewise
    sandPlumes_.reset();
    surf_.reset();
    portalView_.scene.reset(); // waits for its jobs
    console_.reset();
    jobs_.reset();
    renderer_.shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    gpuWorld_.shutdown();
    vk_.shutdown();
}

void Game::teleport(dvec3 voxelPos, double liftMeters, std::function<void()> then) {
    jump(toPoint(voxelPos, liftMeters), std::move(then));
}

void Game::setMapOpen(bool open) {
    map_->setFullscreen(open, registry_.get<Transform>(player_).position);
    updateMouseCapture();
}

// Camera as the renderer sees it (the player camera of this frame, like buildUniforms), for the inspector's raycast and outlines.
InspectorContext Game::inspectorContext() const {
    InspectorContext c;
    c.world = world_.get();
    c.generator = generator_.get();
    c.materials = materials_.get();
    c.voxelSize = voxelSize_;
    c.eye = view_.eye;
    c.forward = view_.forward;
    c.right = view_.right;
    c.up = view_.up;
    c.fovDeg = view_.fovDeg;
    return c;
}

void Game::setConsoleOpen(bool open) {
    console_->setOpen(open);
    updateMouseCapture();
}

// Overlays that need the mouse (map, console) release it; closing the last one captures it again.
void Game::updateMouseCapture() {
    if (!options_.screenshot.empty() || options_.hidden || scripted_) return;
    window_->setMouseCaptured(!map_->fullscreen() && !console_->isOpen() && !playerUiOpen());
}

void Game::updateEditing(const Input& in, const dvec3& eye, const vec3& fwd) {
    target_ = world_->raycast(eye, dvec3(fwd), 12.0 / voxelSize_);
    if (survivalMode()) { // collect and consume material, hotbar (D-P6, game/player/MiningGame.cpp)
        updateSurvivalEditing();
        return;
    }
    // Creative: the free brush, driven by the player's actions (D-P7, D28).
    using player::Action;
    const auto& act = registry_.get<player::PlayerActions>(player_);
    if (act.wheel != 0) brushRadius_ = std::clamp(brushRadius_ + act.wheel, 1.0f, 40.0f);
    for (int i = 0; i < 9 && i < static_cast<int>(buildMaterials_.size()); ++i)
        if (act.hit(static_cast<Action>(static_cast<int>(Action::Hotbar1) + i))) buildIndex_ = i;
    if (!target_) return;
    const double now = SDL_GetTicks() / 1000.0;
    const bool dig = act.held(Action::Dig), build = act.held(Action::Place);
    if (!(dig || build) || (now < editCooldown_ && !(act.hit(Action::Dig) || act.hit(Action::Place)))) return;
    editCooldown_ = now + 0.12;
    if (avatar_) { // arm swing (D-P1): the right hand digs, the left hand places (D-P2)
        avatar_->anim().action = 1.0f;
        avatar_->anim().actionArm = dig ? 1 : 0;
    }
    const dvec3 center = dvec3(target_->voxel) + 0.5;
    if (dig) {
        if (playerAudio_) playerAudio_->onDig(target_->material, center);
        world_->editSphere(center, brushRadius_, AIR);
    } else {
        const dvec3 at = center + dvec3(target_->normal) * static_cast<double>(brushRadius_);
        if (playerAudio_) playerAudio_->onPlace(buildMaterials_[buildIndex_], at);
        world_->editSphere(at, brushRadius_, buildMaterials_[buildIndex_]);
    }
}

// Within this distance (m) of the surface the picture may show both sides of it: lens (WATER_LENS in water.glsl) + waves.
static constexpr float WATERLINE_REACH = 0.25f;

void Game::updateWaterView(const dvec3& eye, float dt) {
    WaterView& w = waterView_;
    if (!generator_ || !world_) return;
    const double moved = glm::length(dvec2(eye.x - w.at.x, eye.z - w.at.z)) * voxelSize_;
    if (moved > 0.5 || std::abs(eye.y - w.at.y) * voxelSize_ > 2.0) { // the deep sea darkens with the eye's depth (D-U16)
        const bool jump = moved > 100.0;
        w.at = eye;
        w.column = generator_->waterAt(eye.x, eye.z, eye.y);
        // Color of the water in sight: here, else the nearest one on growing rings.
        bool found = w.column.water > w.column.height;
        if (found) w.target = w.column.medium;
        for (double r = 6.0; r < 130.0 && !found; r *= 1.7)
            for (int i = 0; i < 8 && !found; ++i) {
                const double a = i * 0.785398;
                const auto c = generator_->waterAt(eye.x + std::cos(a) * r / voxelSize_, eye.z + std::sin(a) * r / voxelSize_);
                if (c.water <= c.height) continue;
                w.target = c.medium;
                found = true;
            }
        if (jump || !w.known) w.medium = w.target;
        w.known = true;
    }
    const float k = 1.0f - std::exp(-dt / 1.5f);
    w.medium.absorb = glm::mix(w.medium.absorb, w.target.absorb, k);
    w.medium.scatter = glm::mix(w.medium.scatter, w.target.scatter, k);

    const auto wet = [&](i64vec3 p) { // water or a plant standing in it
        const MaterialId m = world_->voxel(p);
        return m != AIR && (materials_->isLiquid(m) || materials_->isPlant(m));
    };
    const i64vec3 v = floorToVoxel(eye);
    const bool cave = eye.y < static_cast<double>(w.column.height) - 2.0 / voxelSize_;
    w.light = cave ? 0.0f : 1.0f;
    const bool open = !cave && eye.y < static_cast<double>(w.column.water);
    w.mode = 0.0f;
    if (open ? world_->voxel(v) != AIR : materials_->isWater(world_->voxel(v))) { // in lava one sees nothing but lava (D-H10)
        if (open) {
            // Topmost voxel of the water in this column (the level is a fraction of a voxel).
            i64vec3 p(v.x, static_cast<i64>(std::floor(w.column.water)) + 2, v.z);
            // Foam and plants take the place of water voxels: up to the level they count as water, too.
            const auto filled = [&](i64vec3 q) {
                const MaterialId m = world_->voxel(q);
                return materials_->isLiquid(m) || (materials_->isPlant(m) && static_cast<float>(q.y) + 0.5f < w.column.water);
            };
            while (p.y > v.y && !filled(p)) --p.y;
            w.top = static_cast<double>(p.y + 1);
            // In the deep the surface lies above the loaded chunks: their upper edge is not where the light comes in.
            bool loaded = true;
            world_->voxel(p + i64vec3(0, 1, 0), &loaded);
            // Fades in from 150 m on: the water nearer to the surface is tuned to look bright, blue holes with it.
            if (!loaded && trueDepth_ && w.column.water > w.top) {
                const double deep = (w.column.water - eye.y) * voxelSize_;
                w.top = glm::mix(w.top, static_cast<double>(w.column.water), glm::smoothstep(150.0, 400.0, deep));
            }
            if (p.y == v.y) w.top = std::max(w.top, static_cast<double>(w.column.water)); // not loaded or plants up to the top
        } else {
            i64vec3 p = v;
            while (p.y < v.y + 512 && wet(p)) ++p.y;
            w.top = static_cast<double>(world_->voxel(p) == AIR ? p.y : v.y + 512); // full up to the rock: no surface (D-H23)
        }
        w.mode = 1.0f;
    } else {
        // Just above the surface? Then the waterline may cross the picture (D-R21).
        const i64 reach = static_cast<i64>(std::ceil(WATERLINE_REACH / voxelSize_));
        for (i64 d = 1; d <= reach && w.mode == 0.0f; ++d)
            if (materials_->isWater(world_->voxel(v - i64vec3(0, d, 0)))) {
                w.top = static_cast<double>(v.y - d + 1);
                w.mode = 0.5f;
            }
    }
    const double above = (eye.y - w.top) * voxelSize_;
    if (w.mode > 0.0f && std::abs(above) < WATERLINE_REACH) w.mode = 0.5f;
    else if (above > 0.0) w.mode = 0.0f;
    updateWetLens(eye, w.mode > 0.0f && above < -0.05, w.mode == 0.0f || above > 0.03, dt);
    // Ice and snow on the water over the camera let less light in (D-R23).
    float through = 1.0f;
    if (w.mode > 0.0f) {
        const MaterialId m = world_->voxel(i64vec3(v.x, static_cast<i64>(std::ceil(w.top)) - 1, v.z));
        if (materials_->isLiquid(m)) w.flags = materials_->flags(m) & (MAT_FREEZES | MAT_FLOWS);
        const float ice = world_->frost().iceOn(w.flags, static_cast<float>(w.top * voxelSize_));
        const float snow = ice >= world_->frost().carry ? weather_.state().snowDepth : 0.0f;
        through = 1.0f - 0.2f * glm::smoothstep(0.0f, 0.06f, ice);
        through *= std::exp(-1.2f * ice - 7.0f * std::min(snow, 0.4f));
    }
    w.iceLight = moved > 100.0 || dt <= 0.0f ? through : glm::mix(w.iceLight, through, 1.0f - std::exp(-dt / 0.5f));
}

// Coming out of the water leaves some of it on the lens (D-R38). A short dip only refills the drops that are still there,
// a touch of the surface leaves none.
void Game::updateWetLens(const dvec3& eye, bool under, bool out, float dt) {
    LensWater& l = lens_;
    const bool jump = glm::length(eye - l.eye) * voxelSize_ > 3.0 + 40.0 * dt; // teleported
    l.eye = eye;
    if (jump) {
        l.dived = 0.0f;
        if (!l.hold) l.age = -1.0f;
        return;
    }
    if (under) l.dived += dt;
    else if (out && l.dived > 0.0f) {
        if (l.dived > 0.15f) {
            const bool again = l.age >= 0.0f && l.dived < 0.7f;
            const float much = glm::clamp(l.dived / 0.7f, 0.3f, 1.0f);
            l.much = again ? std::max(l.much, much) : much;
            if (!again) l.seed = (l.seed + 1) % 64;
            l.age = 0.0f;
            l.hold = false;
            ++l.times;
            l.last = l.dived;
        }
        l.dived = 0.0f;
        return;
    }
    if (l.age >= 0.0f && !l.hold && (l.age += dt) > LENS_DRY) l.age = -1.0f;
}

// Rain hits the lens when the camera looks up, into the wind or runs into it; waterfalls and the surf throw spray at whoever stands close
// (D-R39). `wet` follows slowly: under a roof the drops dry one by one.
void Game::updateRainLens(const dvec3& eye, vec3 forward, float dt) {
    LensWater& l = lens_;
    const vec3 wind = sky_.wind().at(eye * static_cast<double>(voxelSize_));
    const vec3 moving = vec3(registry_.get<CharacterBody>(player_).velocity) * voxelSize_;
    const float rain = weather_.state().rain;
    l.rain = 0.0f;
    if (rain > 0.01f) {
        const vec3 fall = vec3(wind.x, -8.0f, wind.z) - moving;
        if (++l.probe >= 6) {
            l.probe = 0;
            const auto hit = world_->raycast(eye, glm::normalize(dvec3(-wind.x, 8.0, -wind.z)), 35.0 / voxelSize_);
            l.open = !hit ? 1.0f : materials_->get(hit->material).acoustic == "foliage" ? 0.25f : 0.0f;
        }
        const float into = std::max(-glm::dot(fall, forward), 0.0f) / 8.0f;
        l.rain = std::sqrt(rain) * l.open * std::min(0.12f + 1.5f * into, 1.0f);
    }
    l.spray = 0.0f;
    l.fall = 1e9f;
    for (const auto& f : renderer_.waterfalls()) {
        const dvec3 d = (f.lip - dvec3(0.0, f.drop, 0.0) - eye) * static_cast<double>(voxelSize_);
        const float drop = f.drop * voxelSize_, reach = std::min(4.0f + 0.5f * f.width * voxelSize_ + 0.9f * drop, 22.0f);
        const float away = static_cast<float>(glm::length(dvec3(d.x, std::max(std::abs(d.y) - 0.3 * drop, 0.0), d.z)));
        l.fall = std::min(l.fall, away);
        const float facing = 0.55f + 0.45f * glm::dot(vec3(glm::normalize(d + dvec3(0.0, 1e-3, 0.0))), forward);
        l.spray = std::max(l.spray, glm::smoothstep(reach, 0.35f * reach, away) * facing * glm::smoothstep(1.0f, 4.0f, drop));
    }
    l.surf = surf_.sprayAt(dvec2(eye.x, eye.z) * static_cast<double>(voxelSize_), static_cast<float>(eye.y - generator_->seaNow()) * voxelSize_,
                           renderer_.swayClock(static_cast<float>(ImGui::GetTime())));
    const float target = l.forced >= 0.0f ? l.forced : std::min(l.rain + l.spray + l.surf, 1.0f);
    l.wet = l.forced >= 0.0f ? target : glm::mix(l.wet, target, 1.0f - std::exp(-dt / (target > l.wet ? 1.2f : 2.5f)));
    if (l.wet < 0.005f) l.wet = target < 0.005f ? 0.0f : l.wet;
}

// The nearest blue hole (D-R34): the water in its shaft gets less light the deeper it lies below the rim. Fades in with the
// distance, for whoever comes along above the sea.
void Game::writeShaft(FrameUniforms& u, i64vec3 origin, const dvec3& eye) {
    if (!generator_) return;
    constexpr double REACH = 700.0;
    if (glm::length(dvec2(eye.x - shaft_.at.x, eye.z - shaft_.at.z)) * voxelSize_ > 25.0) {
        shaft_.at = eye;
        shaft_.near.clear();
        generator_->blueHolesNear(dvec2(eye.x, eye.z), REACH / voxelSize_, shaft_.near);
    }
    const WorldGenerator::BlueHole* best = nullptr;
    double least = REACH;
    for (const auto& h : shaft_.near) {
        const double d = (glm::length(dvec2(eye.x - h.center.x, eye.z - h.center.z)) - h.radius) * voxelSize_;
        if (d < least) best = &h, least = d;
    }
    if (!best) return;
    u.shaft = vec4(vec3(best->center - dvec3(origin)), best->radius * voxelSize_);
    u.shaftLook.x = shaftShade_ * (1.0f - glm::smoothstep(450.0f, 650.0f, static_cast<float>(least)));
}

// What the bubbles need to know of the player and the water (D-R23).
Bubbles::Frame Game::bubbleFrame(const dvec3& eye, float time) const {
    Bubbles::Frame f;
    const auto& tr = registry_.get<Transform>(player_);
    const auto& body = registry_.get<CharacterBody>(player_);
    f.eye = eye;
    f.mouth = players_->eyePosition(tr, body);
    const double fromHead = glm::length(eye - f.mouth) * voxelSize_;
    if (fromHead < 0.6) f.mouth = eye; // first person: the camera moves with the head
    f.forward = view_.forward;
    f.surface = waterView_.top;
    // In the deep the surface lies above the loaded chunks, and `top` is only their upper edge.
    if (const double level = waterView_.column.water; waterView_.light > 0.0f && level > f.surface + 2.0 / voxelSize_) f.surface = level;
    f.diving = waterView_.mode > 0.0f;
    f.breathing = f.diving && f.mouth.y < waterView_.top - 0.1 / voxelSize_ &&
                  (fromHead < 0.6 || materials_->isLiquid(world_->voxel(floorToVoxel(f.mouth))));
    f.sinking = static_cast<float>(-body.velocity.y * voxelSize_);
    f.time = renderer_.swayClock(time);
    f.generator = generator_.get();
    f.falls = renderer_.waterfalls();
    return f;
}

// Air of the cave around the camera (D-H39): that of the biome there, blended over a few seconds.
void Game::updateCaveAir(const dvec3& eye, float time) {
    vec4 want(1.0f, 1.0f, 1.0f, 0.0f);
    if (glm::length(eye - caveAir_.at) * voxelSize_ > 2.0) {
        caveAir_.jump = glm::length(eye - caveAir_.at) * voxelSize_ > 40.0;
        caveAir_.at = eye;
        caveAir_.biome = generator_ ? generator_->undergroundBiomeAt(eye) : -1;
        caveAir_.below = generator_ && generator_->climateAt(eye.x, eye.z).height - static_cast<float>(eye.y) > 2.0f / voxelSize_; // plain caves have no biome
    }
    const float dt = caveAir_.jump ? 1e3f : ImGui::GetIO().DeltaTime, k = 1.0f - std::exp(-dt / 2.5f);
    caveAir_.jump = false;
    vec3 look = caveAir_.look;
    float drift = 0.0f;
    if (caveAir_.biome >= 0) {
        const UndergroundBiome::Air& a = generator_->undergroundBiomeDef(caveAir_.biome).air;
        want = vec4(a.tint * a.glow, a.density * caveHaze_);
        look = vec3(a.banks, a.size, 0.0f);
        drift = a.drift;
    }
    caveAir_.air = glm::mix(caveAir_.air, want, k);
    if (caveAir_.air.w < 1e-5f) caveAir_.air.w = 0.0f;
    if (caveAir_.look.y <= 0.0f || k > 0.99f) caveAir_.look = look; // banks of another size would slide: only with new air
    else caveAir_.look.x = glm::mix(caveAir_.look.x, look.x, k);
    caveAir_.drift = std::fmod(caveAir_.drift + drift * std::clamp(time - caveAir_.time, 0.0f, 0.1f), 4096.0f);
    caveAir_.time = time;
    renderer_.caveAir = waterView_.mode > 0.9f ? vec4(0.0f) : caveAir_.air;
    renderer_.caveAirLook = vec4(caveAir_.look.x, caveAir_.drift, std::max(caveAir_.look.y, 1.0f), 0.0f);
}

FrameUniforms Game::buildUniforms(const dvec3& eye, const vec3& fwd, float time, float skyTime) {
    const WorldSettings& ws = world_->settings();
    FrameUniforms u{};
    // Render origin aligned to the coarsest chunk size so every level's chunk grid is integral.
    const i64 align = static_cast<i64>(CHUNK_SIZE) << (ws.levels - 1);
    const i64vec3 origin = floorDiv(floorToVoxel(eye), align) * align;
    const dvec3 rel = eye - dvec3(origin);
    // Basis from the player camera (roll, D-P1) when it belongs to this direction, else level.
    vec3 right = glm::normalize(glm::cross(fwd, vec3(0, 1, 0)));
    vec3 up = glm::cross(right, fwd);
    float fov = fovDeg_;
    if (glm::dot(view_.forward, fwd) > 0.9999f) {
        right = view_.right;
        up = view_.up;
        fov = view_.fovDeg;
    }
    const VkExtent2D ext = renderer_.swapchainExtent();
    u.camPos = vec4(vec3(rel), voxelSize_);
    if (generator_) { // air of the chasm (D-H11)
        if (const Chasms::Site* s = generator_->chasms().near(eye.x, eye.z, 20000.0)) {
            u.chasm = vec4(vec3((s->center - eye) * static_cast<double>(voxelSize_)), s->radius * voxelSize_);
            const bool beside = glm::length(vec2(u.chasm.x, u.chasm.z)) < (u.chasm.y > 300.0f ? 2.5f : 1.7f) * u.chasm.w; // deep down it is wider
            u.chasmAir = vec4(generator_->chasms().mist(), s->depth * voxelSize_, beside ? 1.0f : 0.0f, 0.0f);
        }
    }
    if (waves_.active()) { // D-W40
        const dvec2 corner = waves_.corner() - dvec2(static_cast<double>(origin.x), static_cast<double>(origin.z)) * static_cast<double>(voxelSize_);
        u.waveInfo = vec4(vec2(corner), 1.0f / waves_.cell(), waves_.params.strength);
        u.waveLook = vec4(waves_.params.foam, waves_.params.whitecaps, 0.0f);
        static_assert(sizeof(u.waveFetch) == sizeof(waves_.packed()));
        std::memcpy(u.waveFetch, waves_.packed().data(), sizeof(u.waveFetch));
    }
    { // ice on the sea (D-W45)
        const SeaIceField& f = world_->frost().sea;
        const vec2 at(dvec2(static_cast<double>(origin.x), static_cast<double>(origin.z)) * static_cast<double>(voxelSize_) - f.ref);
        u.seaIce = vec4(f.level + glm::dot(f.levelAcross, at), f.levelAcross, f.carry);
        u.seaIceOpen = vec4(f.open + glm::dot(f.openAcross, at), f.openAcross, std::max(std::round(f.floeSize / voxelSize_), 1.0f));
        const float thaw = weather_.state().temperature; // melt ponds
        const AtmosphereState& w = weather_.state(); // snowdrifts (D-W48)
        avalancheUniforms(u, origin);
        renderer_.snowDrift = vec4(vec2(w.driftX, w.driftZ) * snowDrifts_, w.snowDepth > 0.004f && snowDrifts_ * glm::length(vec2(w.driftX, w.driftZ)) > 0.02f ? 1.0f : 0.0f, 0.0f);
        const float load = std::clamp(w.treeSnow, 0.0f, 1.0f) * treeSnowShown_; // snow on branches (D-W49)
        u.treeSnow = vec4(load, 0.6f * treeSnowShown_, snowSlides_ * load * (0.012f + 0.25f * glm::smoothstep(-0.5f, 3.0f, placeAir_.temperature)), snowSlides_ * load * 0.35f);
        u.seaIceLook = vec4(f.seaLevel, f.any(65000.0) ? 1.0f : 0.0f, glm::smoothstep(0.0f, 4.0f, thaw) * glm::smoothstep(0.02f, 0.3f, f.open), std::min(0.9f * std::abs(generator_->seaRise()), 1.7f));
    }
    u.camForward = vec4(fwd, std::tan(glm::radians(fov) * 0.5f));
    u.camRight = vec4(right, static_cast<float>(ext.width) / static_cast<float>(std::max(1u, ext.height)));
    u.camUp = vec4(up, time);

    // Sun / moon and sky from the time of day and the weather (render/Sky, shaders/atmosphere.glsl).
    const AtmosphereState& weather = weather_.state();
    const float altitude = static_cast<float>(eye.y) * voxelSize_;
    const SkyLight light = sky_.light(hour_, altitude, weather);
    const float day = light.day;
    // The main light as direction + intensity and a normalized color (shaders multiply the two).
    const float intensity = std::max({light.lightColor.r, light.lightColor.g, light.lightColor.b, 1e-4f});
    u.sunDir = vec4(light.lightDir, intensity);
    u.sunColor = vec4(light.lightColor / intensity, 0.55f + 0.25f * (1.0f - day));
    u.skyHorizon = vec4(0.0f, 0.0f, 0.0f, 1.0f); // w: exposure
    // Fireflies around the eye (D-W32).
    const dvec3 eyeM = eye * static_cast<double>(voxelSize_);
    placeMood_.flies(eyeM, skyTime, placeMood_.fireflies(weather, placeAir_), flies_);
    std::vector<vec4> lights;
    for (const PlaceMood::Fly& f : flies_) lights.emplace_back(vec3(f.pos - eyeM), f.light);
    sky_.setFireflies(std::move(lights));
    renderer_.setAtmosphere(sky_.uniforms(hour_, altitude, fogBase_, skyTime, weather, volumetricSettings()));

    u.grid = ivec4(ws.grid, ws.levels);
    u.origin = ivec4(static_cast<int>(origin.x), static_cast<int>(origin.y), static_cast<int>(origin.z), 0);
    u32 features = features_;
    const auto& playerTr = registry_.get<Transform>(player_);
    const bool underground = playerTr.position.y < generator_->surfaceAt(playerTr.position.x, playerTr.position.z).height -
                                                       3.0f / voxelSize_;
    // Lantern switches on at night, when the sky is far away (caves) and where hardly any daylight gets in (adits and
    // cave mouths with little ground above them, D-H16).
    // In the deep sea, where next to nothing of the day arrives.
    updateWaterView(eye, ImGui::GetIO().DeltaTime);
    updateRainLens(eye, fwd, ImGui::GetIO().DeltaTime);
    const vec3 fade = 1.15f * (waterView_.medium.absorb + 0.25f * waterView_.medium.scatter); // waterDownK in water.glsl
    const float deep = static_cast<float>(waterView_.top - eye.y) * voxelSize_;
    const bool blackWater = trueDepth_ && waterView_.mode > 0.0f && deep > 100.0f && std::exp(-std::min({fade.r, fade.g, fade.b}) * deep) < 0.02f;
    if (lanternAuto_ && (day < 0.5f || underground || blackWater || daylight_.dark(*world_, *materials_, eye, voxelSize_, lanternDaylight_)))
        features |= FEATURE_LANTERN;
    sky_.underground = underground;
    u.flags = uvec4(features, static_cast<u32>(debugView_), 0, 0);
    if (target_) {
        const dvec3 c = dvec3(target_->voxel) + 0.5 - dvec3(origin);
        u.cursor = vec4(vec3(c), editCursorRadius());
    }
    u.lantern = vec4(vec3(1.0f, 0.72f, 0.42f) * 1.9f, 3.0f); // color * intensity, falloff radius in meters
    u.lighting = vec4(glm::radians(sunSoftnessDeg_), indirectStrength_, historyFrames_, 0.0f);
    // Eye adaptation may lift dark scenes only partly at night and underground: night should read as night and
    // caves as dark places lit by the lantern, not as a grey day.
    u.exposureParams = exposureParams_;
    // Underground the limit follows the light in view (D-R16): caves lit by lava, glowing fungi or crystals let the
    // eye adapt like by day, unlit ones stay dark apart from the lantern (D19). Measured by the exposure pass, one
    // frame late.
    const float lit = underground ? glm::smoothstep(litShareRange_.x, litShareRange_.y, renderer_.litShare()) : day * light.seen;
    u.exposureParams.w = glm::mix(std::min(darkExposureMax_, exposureParams_.w), exposureParams_.w, lit);
    {
        // LOD regions: the largest ellipsoid around the camera that stays inside every level's box, given that a
        // box re-centers only after the camera drifted `hysteresis` chunks (plus one chunk for the camera's
        // position inside its chunk).
        const float marginChunks = static_cast<float>(ws.hysteresis + 1);
        const float rxz = (static_cast<float>(std::min(ws.grid.x, ws.grid.z)) * 0.5f - marginChunks) * CHUNK_SIZE;
        const float ry = std::max(static_cast<float>(ws.grid.y) * 0.5f - marginChunks, 1.0f) * CHUNK_SIZE;
        u.lod = vec4(rxz, rxz / ry, lodRegions_ ? 1.0f : 0.0f, taa_ ? lodBand_ : 0.0f);
    }
    u.water = vec4(static_cast<float>(waterView_.top - static_cast<double>(origin.y)),
                   (features & FEATURE_WATER) ? waterView_.mode : 0.0f, waterView_.light, waterShafts_);
    u.lensWater = vec4((features & FEATURE_WATER) ? lens_.age : -1.0f, lens_.much * lens_.strength, static_cast<float>(lens_.seed),
                       (features & FEATURE_WATER) ? lens_.wet * lens_.rainStrength : 0.0f);
    u.waterAbsorb = vec4(waterView_.medium.absorb, renderer_.caustics);
    u.waterScatter = vec4(waterView_.medium.scatter, waterSpecks_ * std::clamp(waterView_.medium.scatter.g / 0.18f, 0.5f, 1.6f));
    if (generator_) {
        bubbles_.update(bubbleFrame(eye, time));
        bubbles_.write(u, origin);
    }
    writeShaft(u, origin, eye); // D-R34
    updateCaveAir(eye, time);
    writePortal(u, origin); // D-R24
    u.bubbleInfo.y = static_cast<float>(waterView_.flags);
    u.bubbleInfo.w = caveGlimmer_;
    u.bubbleInfo.z = waterView_.mode > 0.0f ? waterView_.iceLight : 1.0f;
    u.taa = vec4(0.0f, 0.0f, taa_ ? 1.0f : 0.0f, 0.1f);
    for (int l = 0; l < ws.levels; ++l) {
        // Box of the grid the GPU actually holds this frame (World's committed box can be ahead of it).
        const GpuWorld::GridBox lv = gpuWorld_.gridBox(l);
        const i64 chunkVoxels = static_cast<i64>(CHUNK_SIZE) << l;
        const i64vec3 originChunk = origin / chunkVoxels; // exact, origin is aligned
        const i64vec3 rel = lv.min - originChunk;
        const i64vec3 mod(floorMod(lv.min.x, static_cast<i64>(ws.grid.x)), floorMod(lv.min.y, static_cast<i64>(ws.grid.y)),
                          floorMod(lv.min.z, static_cast<i64>(ws.grid.z)));
        u.levels[l].gridMinRel = ivec4(ivec3(rel), lv.valid ? 1 : 0);
        u.levels[l].slotOffset = ivec4(ivec3(mod), static_cast<int>(lv.topChunkY - originChunk.y));
    }
    return u;
}

VolumetricSettings Game::volumetricSettings() const {
    static constexpr int STEPS[4] = {0, 4, 8, 16};
    VolumetricSettings v;
    v.steps = STEPS[std::clamp(volumetricQuality_, 0, 3)];
    v.range = volumetricRange_;
    return v;
}

// Ground fog lies on the valley floor around the camera: a mix of the lowest and the average terrain height within
// ~150 m, smoothed over time (no pops when walking over a hill).
void Game::updateFogBase(const dvec3& eye, float dt) {
    fogBaseTimer_ -= dt;
    if (fogBaseTimer_ <= 0.0f || !fogBaseValid_) {
        fogBaseTimer_ = 0.5f;
        const double r = 150.0 / voxelSize_;
        float lo = 1e9f, sum = 0.0f;
        int n = 0;
        for (int i = -1; i <= 1; ++i)
            for (int k = -1; k <= 1; ++k) {
                const float h = generator_->surfaceAt(eye.x + i * r, eye.z + k * r).height * voxelSize_;
                lo = std::min(lo, std::max(h, 0.0f)); // water surfaces: sea level
                sum += std::max(h, 0.0f);
                ++n;
            }
        fogBaseTarget_ = 0.6f * lo + 0.4f * sum / static_cast<float>(n);
    }
    if (!fogBaseValid_) fogBase_ = fogBaseTarget_;
    fogBase_ += (fogBaseTarget_ - fogBase_) * (1.0f - std::exp(-dt / 4.0f));
    fogBaseValid_ = true;
}

void Game::drawWeatherUi() {
    if (!ImGui::CollapsingHeader("Wetter & Atmosphaere", ImGuiTreeNodeFlags_DefaultOpen)) return;
    const auto& presets = weather_.presets();
    const bool schedule = weather_.source() == WeatherController::Source::Schedule;
    if (weather_.simulation()) {
        const bool sim = weather_.source() == WeatherController::Source::Simulation;
        if (ImGui::RadioButton("Simulation", sim)) weather_.useSimulation();
        if (sim) {
            const WeatherSim::Info in = weather_.simulation()->info();
            const AtmosphereState& w = weather_.state();
            ImGui::SameLine();
            ImGui::TextDisabled("(Tag %d/%d, %s, %s -> %s)", in.dayOfYear + 1, in.daysPerYear, in.season.c_str(),
                                in.regime.c_str(), in.nextRegime.c_str());
            ImGui::Text("%.1f C, Feuchte %.0f %%, Naesse %.2f, Schnee %.2f, Schneegrenze %.0f m", in.temperature,
                        w.humidity * 100.0f, w.wetness, w.snowCover, w.snowLine);
        }
        ImGui::SameLine();
    }
    if (ImGui::RadioButton("Tagesablauf", schedule)) weather_.useSchedule();
    if (schedule) {
        ImGui::SameLine();
        ImGui::TextDisabled("(%s)", weather_.scheduleLabel(hour_).c_str());
    }
    for (size_t i = 0; i < presets.size(); ++i) {
        if (i % 4 != 0) ImGui::SameLine();
        const bool active = weather_.source() == WeatherController::Source::Preset && weather_.activePreset() == static_cast<int>(i);
        if (ImGui::RadioButton((presets[i].label + "##w" + std::to_string(i)).c_str(), active))
            weather_.usePreset(static_cast<int>(i));
    }
    if (weather_.source() == WeatherController::Source::Manual) ImGui::TextColored(ImVec4(1, 0.8f, 0.4f, 1), "Manuell (Regler)");
    if (ImGui::TreeNode("Regler")) {
        // Editing a slider switches to a manual state that starts from the current one.
        AtmosphereState s = weather_.state();
        bool changed = false;
        changed |= ImGui::SliderFloat("Dunst", &s.hazeDensity, 0.0f, 0.01f, "%.4f /m", ImGuiSliderFlags_Logarithmic);
        changed |= ImGui::SliderFloat("Dunst-Hoehenabfall", &s.hazeFalloff, 0.001f, 0.05f, "%.3f /m");
        changed |= ImGui::ColorEdit3("Dunstfarbe", &s.hazeTint.x, ImGuiColorEditFlags_NoInputs);
        changed |= ImGui::SliderFloat("Nebel", &s.fogDensity, 0.0f, 0.1f, "%.4f /m", ImGuiSliderFlags_Logarithmic);
        changed |= ImGui::SliderFloat("Nebelhoehe", &s.fogTop, 0.0f, 80.0f, "%.0f m");
        changed |= ImGui::SliderFloat("Nebel-Abfall", &s.fogFalloff, 0.01f, 1.0f, "%.2f /m");
        changed |= ImGui::SliderFloat("Nebelflecken", &s.fogNoise, 0.0f, 1.0f, "%.2f");
        changed |= ImGui::SliderFloat("Talnebel", &s.fogValley, 0.0f, 1.0f, "%.2f");
        changed |= ImGui::ColorEdit3("Nebelfarbe", &s.fogTint.x, ImGuiColorEditFlags_NoInputs);
        changed |= ImGui::SliderFloat("Bedeckung", &s.cloudCover, 0.0f, 1.0f, "%.2f");
        changed |= ImGui::SliderFloat("Wolkendichte", &s.cloudDensity, 0.0f, 1.0f, "%.2f");
        changed |= ImGui::SliderFloat("Wolkenhoehe", &s.cloudBase, 300.0f, 4000.0f, "%.0f m");
        changed |= ImGui::SliderFloat("Wolkendicke", &s.cloudThickness, 100.0f, 3000.0f, "%.0f m");
        changed |= ImGui::SliderFloat("Haufenwolken", &s.cloudCumulus, 0.0f, 1.0f, "%.2f");
        changed |= ImGui::SliderFloat("Schichtwolken", &s.cloudStratus, 0.0f, 1.0f, "%.2f");
        changed |= ImGui::SliderFloat("Federwolken", &s.cloudCirrus, 0.0f, 1.0f, "%.2f");
        changed |= ImGui::SliderFloat("Windrichtung", &s.windDir, 0.0f, 360.0f, "%.0f Grad");
        changed |= ImGui::SliderFloat("Windstaerke", &s.windSpeed, 0.0f, 30.0f, "%.1f m/s");
        changed |= ImGui::SliderFloat("Boeen", &s.windGust, 0.0f, 1.0f, "%.2f");
        changed |= ImGui::SliderFloat("Regen", &s.rain, 0.0f, 1.0f, "%.2f");
        changed |= ImGui::SliderFloat("Schneefall", &s.snow, 0.0f, 1.0f, "%.2f");
        changed |= ImGui::SliderFloat("Naesse", &s.wetness, 0.0f, 1.0f, "%.2f");
        changed |= ImGui::SliderFloat("Schneedecke", &s.snowCover, 0.0f, 1.0f, "%.2f");
        changed |= ImGui::SliderFloat("Gewitter", &s.storm, 0.0f, 1.0f, "%.2f");
        changed |= ImGui::SliderFloat("Hagel", &s.hail, 0.0f, 1.0f, "%.2f");
        changed |= ImGui::SliderFloat("Hagelkoerner am Boden", &s.hailCover, 0.0f, 1.0f, "%.2f");
        if (changed) weather_.manual() = s;
        ImGui::TreePop();
    }
    // Season (D-W9 calendar): jumps to a day of the current year. Weather, sun path, vegetation and colors follow;
    // the simulation spins its ground state up for the new day and the weather blends over.
    if (const WeatherSim* sim = weather_.simulation(); sim && sim->loaded()) {
        const int daysPerYear = std::max(sim->daysPerYear(), 1);
        const int year = weather_.day() / daysPerYear;
        int dayOfYear = weather_.day() % daysPerYear + 1;
        if (ImGui::SliderInt("Jahrestag", &dayOfYear, 1, daysPerYear, "Tag %d")) weather_.setDay(year * daysPerYear + dayOfYear - 1);
        ImGui::SameLine();
        static const char* names[4] = {"Winter", "Fruehling", "Sommer", "Herbst"}; // local season (south: shifted)
        const float phase = sim->seasonPhase(weather_.gameTime(hour_));
        ImGui::TextDisabled("(%s)", names[static_cast<int>(std::floor(phase * 4.0f + 0.5f)) % 4]);
    }
    bool moonAuto = sky_.moonOverride < 0.0f;
    float moonNow = sky_.moonPhase;
    if (ImGui::SliderFloat("Mondphase", &moonNow, 0.0f, 1.0f, "%.2f")) sky_.moonOverride = moonNow, moonAuto = false;
    ImGui::SameLine();
    if (ImGui::Checkbox("Auto##moon", &moonAuto)) sky_.moonOverride = moonAuto ? -1.0f : moonNow;
    bool auroraAuto = sky_.auroraOverride < 0.0f;
    float auroraNow = sky_.aurora().activity;
    if (ImGui::SliderFloat("Polarlicht", &auroraNow, 0.0f, 1.0f, "%.2f")) sky_.auroraOverride = auroraNow, auroraAuto = false;
    ImGui::SameLine();
    if (ImGui::Checkbox("Auto##aurora", &auroraAuto)) sky_.auroraOverride = auroraAuto ? -1.0f : auroraNow;
    const char* quality[] = {"Aus", "Niedrig (4)", "Mittel (8)", "Hoch (16)"};
    ImGui::Combo("Volumetrisches Licht", &volumetricQuality_, quality, 4);
    ImGui::SliderFloat("Volumetrik-Reichweite", &volumetricRange_, 16.0f, 256.0f, "%.0f m");
    ImGui::Text("Talboden fuer Bodennebel: %.1f m", fogBase_);
}

void Game::drawUi(double fps, const dvec3& eye) {
    const auto& tr = registry_.get<Transform>(player_);
    const auto& pc = registry_.get<PlayerControl>(player_);
    const auto& body = registry_.get<CharacterBody>(player_);
    ImGuiIO& io = ImGui::GetIO();

    // Map (minimap, or the full-screen map that replaces the rest of the UI).
    const MapView::Frame mapFrame{tr.position, players_->forward(tr), &pois_, &dev_->bookmarks()};
    if (auto a = map_->draw(mapFrame, showUi_)) {
        if (a->bookmark) {
            goToBookmark(*a->bookmark);
        } else {
            jump(a->to);
        }
    }
    drawJump();
    if (map_->fullscreen()) return;

    // Crosshair.
    ImDrawList* fg = ImGui::GetForegroundDrawList();
    const ImVec2 c(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f);
    fg->AddLine(ImVec2(c.x - 8, c.y), ImVec2(c.x + 8, c.y), IM_COL32(255, 255, 255, 200), 1.5f);
    fg->AddLine(ImVec2(c.x, c.y - 8), ImVec2(c.x, c.y + 8), IM_COL32(255, 255, 255, 200), 1.5f);

    const World::Stats st = world_->stats();
    if (st.committedLevels < world_->settings().levels || !world_->isLoadedAround(tr.position)) {
        const char* msg = "Welt wird generiert ...";
        const ImVec2 ts = ImGui::CalcTextSize(msg);
        fg->AddText(ImVec2(c.x - ts.x * 0.5f, c.y + 40), IM_COL32(255, 255, 255, 230), msg);
    }
    if (!showUi_) return;

    ImGui::SetNextWindowPos(ImVec2(10, 10), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.75f);
    ImGui::Begin("Debug (F1)", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::Text("%.0f FPS  (%.2f ms)  GPU %.2f ms", fps, 1000.0 / std::max(fps, 1.0), renderer_.gpuFrameMs());
    {
        std::string passes = "GPU ms:";
        for (int i = 0; i < Renderer::PASS_COUNT; ++i)
            passes += std::format("{} {} {:.2f}", i == 4 ? "\n       " : " ", Renderer::PASS_NAMES[i], renderer_.passMs(i));
        ImGui::TextUnformatted(passes.c_str());
    }
    const VkExtent2D re = renderer_.renderExtent();
    ImGui::Text("Aufloesung: %ux%u", re.width, re.height);
    const dvec3 m = tr.position * static_cast<double>(voxelSize_);
    ImGui::Text("Position: %.1f / %.1f / %.1f m", m.x, m.y, m.z);
    const auto surf = generator_->surfaceAt(tr.position.x, tr.position.z);
    ImGui::Text("Biom: %s%s", generator_->surfaceBiome(surf.biome).label.c_str(), surf.inVillage ? " (Dorf)" : "");
    ImGui::Text("Modus: %s%s%s", pc.flying ? "Fliegen" : "Laufen", pc.noclip ? " + Noclip" : "",
                pc.sprinting ? " (Sprint)" : "");
    ImGui::Text("Boden: %s  Wasser: %s", body.onGround ? "ja" : "nein", body.inLiquid ? "ja" : "nein");
    if (ImGui::CollapsingHeader("Welt", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::Text("LOD-Ebenen bereit: %d/%d", st.committedLevels, world_->settings().levels);
        ImGui::Text("Jobs offen: %zu  Chunks GPU: %zu", st.pendingJobs, st.gpuChunks);
        const auto gs = gpuWorld_.stats();
        ImGui::Text("Bricks: %u / %u (%.0f%%)", gs.bricksUsed, gs.bricksCapacity, 100.0 * gs.bricksUsed / gs.bricksCapacity);
        if (st.waitingForGpu > 0)
            ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.3f, 1.0f), "%zu Chunks ohne GPU-Speicher (grob dargestellt)", st.waitingForGpu);
        ImGui::Text("Upload offen: %.1f MB", gs.pendingBytes / 1048576.0);
        if (gs.outOfMemory) ImGui::TextColored(ImVec4(1, 0.4f, 0.3f, 1), "GPU-Speicher voll!");
        ImGui::Text("Bearbeitete Chunks: %zu", st.modifiedChunks);
        std::string per;
        for (int l = 0; l < world_->settings().levels; ++l) per += std::to_string(st.chunks[l]) + " ";
        ImGui::Text("Chunks je Ebene: %s", per.c_str());
    }
    if (ImGui::CollapsingHeader("Grafik", ImGuiTreeNodeFlags_DefaultOpen)) {
        float scale = renderer_.renderScale();
        if (ImGui::SliderFloat("Render-Skalierung", &scale, 0.25f, 1.5f, "%.2f")) renderer_.setRenderScale(scale);
        ImGui::SliderFloat("Sichtfeld", &fovDeg_, 50.0f, 110.0f, "%.0f");
        ImGui::SliderFloat("Uhrzeit", &hour_, 0.0f, 24.0f, "%.1f h");
        ImGui::Checkbox("Zeit laeuft", &timeRuns_);
        auto flag = [&](const char* label, u32 bit) {
            bool v = (features_ & bit) != 0;
            if (ImGui::Checkbox(label, &v)) features_ = v ? (features_ | bit) : (features_ & ~bit);
        };
        flag("Schatten", FEATURE_SHADOWS);
        ImGui::SameLine();
        flag("AO", FEATURE_AO);
        ImGui::SameLine();
        flag("Indirektes Licht", FEATURE_SKY_OCCLUSION);
        ImGui::SameLine();
        flag("Akkumulation", FEATURE_TEMPORAL);
        ImGui::SameLine();
        flag("Auto-Belichtung", FEATURE_AUTO_EXPOSURE);
        flag("Wasser", FEATURE_WATER);
        ImGui::SameLine();
        flag("Laterne", FEATURE_LANTERN);
        ImGui::SameLine();
        flag("Niederschlag", FEATURE_WEATHER);
        ImGui::SameLine();
        ImGui::Checkbox("Laterne auto", &lanternAuto_);
        ImGui::SameLine();
        ImGui::Checkbox("LOD-Ellipsoide", &lodRegions_);
        ImGui::SameLine();
        ImGui::Checkbox("TAA", &taa_);
        ImGui::SliderFloat("LOD-Ueberblendung", &lodBand_, 0.0f, 0.5f, "%.2f");
        ImGui::SliderFloat("Sonnenweichheit", &sunSoftnessDeg_, 0.0f, 5.0f, "%.1f Grad");
        ImGui::SliderFloat("Indirektes Licht", &indirectStrength_, 0.0f, 4.0f, "%.2f");
        ImGui::SliderFloat("Verlauf (Frames)", &historyFrames_, 1.0f, 128.0f, "%.0f");
        ImGui::SliderFloat("Anpassungsstaerke", &exposureParams_.y, 0.0f, 1.0f, "%.2f");
        ImGui::Text("Belichtung %.2f  (Szenenhelligkeit %.3f)", renderer_.exposure(), renderer_.averageLuminance());
        const char* views[] = {"Normal", "Normalen", "LOD-Ebenen", "Schritte", "Sonne+Schatten", "Licht (akkumuliert)", "Umgebungsverdeckung", "Laterne", "Wind"};
        ImGui::Combo("Ansicht", &debugView_, views, 9);
    }
    drawWeatherUi();
    drawAudioUi();
    if (ImGui::CollapsingHeader("Bauen")) {
        ImGui::SliderFloat("Pinselradius", &brushRadius_, 1.0f, 40.0f, "%.0f Voxel");
        for (int i = 0; i < static_cast<int>(buildMaterials_.size()); ++i) {
            const std::string label = std::to_string(i + 1) + ": " + materials_->get(buildMaterials_[i]).name;
            if (ImGui::RadioButton(label.c_str(), buildIndex_ == i)) buildIndex_ = i;
        }
    }
    if (ImGui::CollapsingHeader("Orte in der Naehe")) {
        for (size_t i = 0; i < pois_.size() && i < 12; ++i) {
            const auto& p = pois_[i];
            const double dist = glm::length(dvec2(p.position.x - tr.position.x, p.position.z - tr.position.z)) * voxelSize_;
            const std::string label = p.name + " (" + std::to_string(static_cast<int>(dist)) + " m)##" + std::to_string(i);
            if (ImGui::Button(label.c_str())) teleport(p.position);
        }
    }
    ImGui::End();

    ImGui::SetNextWindowPos(ImVec2(10, io.DisplaySize.y - 10), ImGuiCond_Always, ImVec2(0, 1));
    ImGui::SetNextWindowBgAlpha(0.45f);
    ImGui::Begin("Hilfe", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs);
    ImGui::TextUnformatted(window_->mouseCaptured()
                               ? "WASD laufen | Shift rennen | Leertaste springen | F / 2x Leertaste fliegen | N Noclip\n"
                                 "Fliegen: Leertaste hoch, C runter, Strg Turbo | Linksklick graben, Rechtsklick bauen\n"
                                 "Mausrad Pinselgroesse | 1-9 Material | M Karte | ^ Konsole | F1 Debug | F2 Screenshot | F5 Profiler | F6 Inspektor | Esc Maus freigeben"
                               : "Klicke ins Fenster, um die Maus zu fangen.");
    ImGui::End();
    (void)eye;
}

// Audio: a device in the game; offline into a WAV with --audio-out (automated tests). Called again after a world
// rebuild (hot reload), because the audio system keeps references to the material table.
void Game::initAudio() {
    playerAudio_.reset();
    audio_.reset();
    try {
        audio::AudioSettings as = audio::AudioSettings::fromJson(assetJson_.settings.value("audio", nlohmann::json::object()));
        if (!options_.hrtf.empty()) as.hrtf = options_.hrtf;
        const audio::OfflineOutput out{options_.audioOut, options_.audioLog};
        audio_ = std::make_unique<audio::AudioSystem>(as, loadJson("sounds.json"), *materials_, voxelSize_,
                                                      !options_.audioOut.empty(), out);
        audio::addWorldSoundCauses(*audio_);
        weatherEnvironment_.setSky(&sky_);
        audio_->setEnvironmentProvider(&weatherEnvironment_);
        playerAudio_ = std::make_unique<PlayerAudio>(*audio_, *materials_, voxelSize_);
        if (creatures_) creatures_->setSoundLookup([this](const std::string& n) { return audio_ ? audio_->bank().find(n) : audio::NO_EVENT; });
    } catch (const std::exception& e) {
        log::error("Audio aus: {}", e.what());
        playerAudio_.reset();
        audio_.reset();
    }
}

void Game::drawAudioUi() {
    if (!audio_ || !ImGui::CollapsingHeader("Audio")) return;
    audio::AudioSettings& as = audio_->settings();
    bool changed = ImGui::SliderFloat("Gesamt", &as.master, 0.0f, 1.0f, "%.2f");
    const char* busLabels[audio::BUS_COUNT] = {"Effekte", "Umgebung", "Musik", "Oberflaeche"};
    for (int b = 0; b < audio::BUS_COUNT; ++b) changed |= ImGui::SliderFloat(busLabels[b], &as.bus[b], 0.0f, 1.0f, "%.2f");
    if (changed) audio_->applyVolumes();
    if (!audio_->active()) ImGui::TextColored(ImVec4(1, 0.6f, 0.3f, 1), "Kein Audiogeraet - Ton aus");
    else ImGui::Text("Geraet: %s", audio_->deviceDescription().empty() ? "offline" : audio_->deviceDescription().c_str());
    const float peakDb = 20.0f * std::log10(std::max(audio_->outputPeak(), 1e-5f));
    ImGui::ProgressBar(std::clamp((peakDb + 60.0f) / 60.0f, 0.0f, 1.0f), ImVec2(160, 0), std::format("{:.0f} dB", peakDb).c_str());
    ImGui::SameLine();
    ImGui::TextUnformatted("Ausgangspegel");
    if (ImGui::Button("Testton")) audio_->playTestTone();
    // Binaural rendering for headphones (D-S7): auto / on / off.
    {
        audio::AudioSettings& s = audio_->settings();
        int mode = s.hrtf == "on" ? 1 : s.hrtf == "off" ? 2 : 0;
        const char* modes[] = {"automatisch", "an", "aus"};
        ImGui::SetNextItemWidth(120);
        if (ImGui::Combo("Kopfhoerer-Raumklang (HRTF)", &mode, modes, 3)) {
            s.hrtf = mode == 1 ? "on" : mode == 2 ? "off" : "auto";
            options_.hrtf = s.hrtf;
            audio_->applyHrtf();
        }
        ImGui::Text("HRTF %s: %s", audio_->hrtfOn() ? "an" : "aus", audio_->hrtfDescription().c_str());
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Mit Kopfhoerern: Richtung auch vorne/hinten und oben/unten hoerbar.\n"
                              "Mit Lautsprechern ausschalten (normales Stereo-Panning).");
    }
    const auto& a = audio_->acousticState();
    ImGui::Text("Raum: %s  Einschluss %.2f  Himmel %.2f", a.label, a.enclosure, a.skyOpen);
    ImGui::Text("Abstand %.1f m  Absorption %.2f  Nachhall %.2f s  Hallanteil %.2f", a.meanDistance, a.absorption,
                a.reverbTime, a.reverbWet);
    const auto st = audio_->stats();
    ImGui::Text("Stimmen %d/%d  Quellen %d (virtuell %d)", st.voices, st.voiceCapacity, st.sources, st.virtualSources);
    if (playerAudio_) ImGui::Text("Gangart: %s  Untergrund: %s", playerAudio_->gaitName(), playerAudio_->surfaceName().c_str());
    for (const auto& line : audio_->providerStatus()) ImGui::TextUnformatted(line.c_str());
}

int Game::run() {
    using clock = std::chrono::steady_clock;
    auto last = clock::now();
    const auto start = last;
    double fpsAccum = 0;
    int fpsFrames = 0;
    double fps = 0;
    Input input;
    bool screenshotRequested = false;
    int movedFrames = -1; // automated --move: frames moved so far, -1 = not started
    const bool automated = !options_.screenshot.empty();
    interactive_ = !automated && !scripted_;
    if (interactive_ && !options_.hidden) window_->setMouseCaptured(true);
    for (const std::string& line : options_.exec) console_->execute(line); // --exec
    options_.exec.clear();
    if (!options_.script.empty()) console_->execute("exec " + options_.script.generic_string());
    if (!scene_.is_null())
        for (const std::string& line : compileScene()) console_->execute(line);
    if (automated || scripted_) {
        animTime_ = 0.0f; // identical images in repeated runs
        if (renderer_.windSwayTime < 0.0f) renderer_.windSwayTime = 0.0f; // plants in the wind as well
    }
    const double scriptTimeout = scene_.is_object() ? scene_.value("timeout", 3600.0) : 3600.0;

    // Main loop phases for the profiler (stacked in the frame graph, see ProfilerView).
    static const int PH_INPUT = prof::registerScope("Eingabe + Konsole");
    static const int PH_SIM = prof::registerScope("Simulation");
    static const int PH_UI = prof::registerScope("UI");
    static const int PH_RENDER = prof::registerScope("Render");
    static const int PH_POST = prof::registerScope("Nach Frame");
    static const int C_JOBS = prof::registerCounter("Jobs offen");
    static const int C_BRICKS = prof::registerCounter("Bricks %");
    static const int C_UPLOAD = prof::registerCounter("Upload KB");
    static const int C_GPUCHUNKS = prof::registerCounter("GPU-Chunks");
    static const int C_TILES = prof::registerCounter("Kartenkacheln fehlend");

    for (;;) {
        prof::beginFrame();
        std::optional<prof::Scope> phase(std::in_place, PH_INPUT);
        const auto now = clock::now();
        const float dt = std::chrono::duration<float>(now - last).count();
        lastFrameMs_ = dt * 1000.0;
        last = now;
        const double time = std::chrono::duration<double>(now - start).count();
        fpsAccum += dt;
        fpsFrames++;
        if (fpsAccum > 0.5) {
            fps = fpsFrames / fpsAccum;
            fpsAccum = 0;
            fpsFrames = 0;
        }

        const ImGuiIO& io = ImGui::GetIO();
        if (!window_->poll(input, io.WantCaptureMouse, io.WantCaptureKeyboard)) break;
        if (window_->consumeResized()) renderer_.requestResize();
        if (input.keyPressedRaw(SDL_SCANCODE_GRAVE) || input.keyPressedRaw(SDL_SCANCODE_F4)) setConsoleOpen(!console_->isOpen());
        if (input.keyPressedRaw(SDL_SCANCODE_ESCAPE)) {
            if (console_->isOpen()) setConsoleOpen(false);
            else if (playerUiOpen()) closePlayerUi(); // menu / inventory (D-P4)
            else if (map_->fullscreen()) setMapOpen(false);
            else window_->setMouseCaptured(false);
        }
        if (!window_->mouseCaptured() && input.mousePressed[0] && !io.WantCaptureMouse && !automated && !map_->fullscreen() &&
            !playerUiOpen() &&
            !console_->isOpen()) {
            window_->setMouseCaptured(true);
            input.mousePressed[0] = false;
            input.mouseDown[0] = false;
        }
        if (input.keyPressed(SDL_SCANCODE_F1)) showUi_ = !showUi_;
        if (input.keyPressed(SDL_SCANCODE_F2)) {
            const auto stamp = std::chrono::system_clock::now().time_since_epoch().count();
            renderer_.requestScreenshot("screenshot_" + std::to_string(stamp) + ".bmp");
        }
        if (input.keyPressed(SDL_SCANCODE_F3)) debugView_ = (debugView_ + 1) % 9;
        if (input.keyPressed(SDL_SCANCODE_F6)) inspector_.open = !inspector_.open;
        if (input.keyPressed(SDL_SCANCODE_F5)) {
            profiler_.open = !profiler_.open;
            if (profiler_.open) window_->setMouseCaptured(false); // the window needs the mouse
        }
        if (const auto trace = prof::pollTraceFinished(); !trace.empty()) log::info("Trace fertig: {}", trace.string());
        if (timeRuns_) hour_ = std::fmod(hour_ + dt / 60.0f * timeSpeed_, 24.0f); // time.speed hours per minute
        // Climate at the player (D-W19, planet-klima.md C): the planet map's climate drives the simulation. Heights of
        // the simulation (ground, snow line, phenology bands, cloud base) count from the datum, the elevation the
        // map's temperature refers to there; sampled again after climateUpdateMeters of travel.
        updateLocalClimate();
        weather_.setGroundAltitude(fogBase_ - climateDatum_);
        sky_.setAltitudeDatum(climateDatum_);
        weatherEnvironment_.setAltitudeDatum(climateDatum_);
        {
            const dvec3 p = registry_.get<Transform>(player_).position * static_cast<double>(voxelSize_);
            weather_.setObserver(dvec2(p.x, p.z)); // fronts reach places downstream later (D-W13)
            // Mountains shape clouds and rain (D-W23): lift of the air around the player in the current wind.
            orography_.update(dvec2(p.x, p.z), weather_.base().windDir,
                              [gen = generator_.get()](float* out, dvec2 c, int n, float spacing) {
                                  VOX_PROFILE_SCOPE("Orographie");
                                  gen->broadHeights(out, c, n, spacing);
                              },
                              [this](std::function<void()> job) { jobs_->submit(1000.0f, std::move(job), "Orographie"); });
            weather_.setOrography(&orography_);
            sky_.setOrography(weather_.orography(), weather_.base().humidity);
            bindHurricanes(); // D-W54
            weather_.update(dt, hour_);
            updateHurricane();
            sky_.setFrontProfile(weather_.frontProfile(hour_), dvec2(p.x, p.z));
            // Fog gathers in the valleys (D-W24), mist over wet ground (D-W32).
            updatePlaceMood(dvec2(p.x, p.z), dt);
            // Ridges, lee and valleys bend the wind (D-W34).
            sky_.wind().terrain.update(dvec2(p.x, p.z),
                                       [gen = generator_.get()](float* out, dvec2 c, int n, float spacing) {
                                           VOX_PROFILE_SCOPE("Wind im Gelaende");
                                           gen->broadHeights(out, c, n, spacing);
                                       },
                                       [this](std::function<void()> job) { jobs_->submit(1000.0f, std::move(job), "Wind im Gelaende"); });
            // Banner clouds on summits, bands along the slopes (D-W31).
            mountainClouds_.update(dvec2(p.x, p.z), dt,
                                   [gen = generator_.get()](float* out, dvec2 c, int n, float spacing) {
                                       VOX_PROFILE_SCOPE("Bergwolken");
                                       gen->broadHeights(out, c, n, spacing);
                                   },
                                   [gen = generator_.get(), vs = static_cast<double>(voxelSize_)](double x, double z) {
                                       return static_cast<float>(gen->climateAt(x / vs, z / vs).height * vs);
                                   },
                                   [this](std::function<void()> job) { jobs_->submit(1000.0f, std::move(job), "Bergwolken"); });
            const WorldSettings& ws = world_->settings();
            sky_.setMountainClouds(&mountainClouds_, dvec2(p.x, p.z),
                                   0.5f * voxelSize_ * static_cast<float>(ws.grid.x * CHUNK_SIZE) * static_cast<float>(1 << (ws.levels - 1)));
            // Sun path by season (D-W14): the simulation's calendar, also when it does not drive the weather.
            if (const WeatherSim* sim = weather_.simulation(); sim && sim->loaded()) {
                const double t = weather_.gameTime(hour_);
                sky_.setYearPhase(sim->yearPhase(t));
                // Thunderstorms beyond the horizon (D-W53) while the simulation makes the weather.
                Sky::FarStorm storms[2];
                if (weather_.source() == WeatherController::Source::Simulation) {
                    const WeatherOutlook o = sim->outlook();
                    const float mps = sim->frontSpeed() * 3600.0f;
                    if (o.stormIn > 0.0f) storms[0] = {-sim->frontAxis(), o.stormIn * mps};
                    if (o.stormGone > 0.0f) storms[1] = {sim->frontAxis(), o.stormGone * mps};
                }
                sky_.setFarStorms(storms[0], storms[1]);
                sky_.setAuroraTime(t);
                sky_.setMoonTime(t, animTime_ < 0.0f || phenologyMode_ >= 2.0f); // D-W41
                localSeasonPhase_ = sim->seasonPhase(t); // colors and leaves: season of the place (D-W20)
                sky_.setPhenology(sim->phenologyProfile(t), sim->phenologyParams(), sim->drought()); // D-W17
            }
        }
        // Ice and hoarfrost (D-W25): per altitude from the simulation, otherwise the state's values everywhere.
        FrostProfile frost;
        if (const WeatherSim* sim = weather_.simulation(); sim && sim->loaded()) {
            frost = sim->frostProfile();
            frost.base += climateDatum_;
        }
        if (weather_.source() != WeatherController::Source::Simulation) {
            const AtmosphereState& s = weather_.state();
            frost.fill(s.ice, s.frost, s.icicles);
            frost.sea.level = s.seaIce > 0.0f ? s.seaIce : -1.0f; // D-W45
            frost.sea.open = s.seaIceOpen;
            frost.sea.levelAcross = frost.sea.openAcross = vec2(0.0f);
        }
        {
            const dvec3 p = registry_.get<Transform>(player_).position * static_cast<double>(voxelSize_);
            frost.sea.seaLevel = generator_->seaNow() * voxelSize_; // with the storm surge (D-W55)
            frost.seaHere = frost.sea.thickness(dvec2(p.x, p.z)) * (1.0f - glm::smoothstep(0.05f, 0.8f, frost.sea.openAt(dvec2(p.x, p.z))));
        }
        sky_.setFrost(frost);
        world_->setFrost(frost);
        // Colors over the year (D-R11): the calendar's season; fixed in scripts and screenshots (like the cloud
        // animation) at midsummer, where the curves give the materials' own colors. renderer.season overrides.
        // Deciduous trees follow the phenology of their altitude (D-R13) whenever the phase comes from the calendar;
        // renderer.phenology 2 forces the calendar also in scripts and screenshots (tests with `weather day <n>`).
        const bool calendar = seasonOverride_ < 0.0f && (animTime_ < 0.0f || phenologyMode_ >= 2.0f);
        renderer_.yearPhase = seasonOverride_ >= 0.0f ? seasonOverride_ : (calendar ? localSeasonPhase_ : 0.5f);
        renderer_.phenologyPhase = calendar && phenologyMode_ >= 1.0f;
        // Lightning strikes around the player (D-W6).
        sky_.setObserver(registry_.get<Transform>(player_).position * static_cast<double>(voxelSize_), fogBase_);
        if (!sky_.hasStrikeFinder()) {
            // Bolts end at the highest summit, tree or tower around (D-W35).
            StrikeTerrain terrain;
            const WorldGenerator* gen = generator_.get();
            const double vs = voxelSize_;
            terrain.heights = [gen](float* out, dvec2 c, int n, float spacing) { gen->broadHeights(out, c, n, spacing); };
            terrain.exact = [gen, vs](double x, double z) {
                const WorldGenerator::ClimateInfo c = gen->climateAt(x / vs, z / vs);
                return static_cast<float>(std::max(c.height, c.water) * vs);
            };
            terrain.objects = [gen, vs](dvec2 corner, float size) {
                std::vector<StrikeTerrain::Object> out;
                for (const auto& p : gen->swayField(i64vec2(glm::floor(corner / vs)), 1, size / vs).plants)
                    out.push_back({dvec3(p.base) * vs, p.height * static_cast<float>(vs)});
                return out;
            };
            sky_.setStrikeFinder([this, terrain](dvec2 leader, float distance) {
                auto task = std::make_shared<std::packaged_task<StrikeSite()>>([=] {
                    VOX_PROFILE_SCOPE("Blitzeinschlag");
                    return findStrikeSite(leader, distance < 1500.0f, terrain);
                });
                auto result = task->get_future();
                jobs_->submit(200.0f, [task] { (*task)(); }, "Blitzeinschlag");
                return result;
            });
        }
        std::vector<TreeWind::Body> bushBodies;
        {
            // Bodies on the ground push plants aside (D-W8): player and animals. Jumping ones still part bushes (D-R32).
            std::vector<PlantPusher> pushers;
            const double vs = voxelSize_;
            for (auto [entity, body] : registry_.view<CharacterBody>().each()) {
                if (!body.onGround && entity == player_ && registry_.get<PlayerControl>(player_).flying) continue;
                pushers.push_back({body.position * vs, static_cast<float>(body.halfWidth * vs * 1.2),
                                   vec2(static_cast<float>(body.velocity.x * vs), static_cast<float>(body.velocity.z * vs)),
                                   static_cast<float>(body.height * vs), body.onGround});
                bushBodies.push_back({pushers.back().position, pushers.back().radius, pushers.back().velocity});
            }
            sky_.setPushers(pushers);
        }
        {
            // Waterfalls near the camera for mist and churning water (D-R10); the list changes slowly.
            if (--fallCountdown_ <= 0 && generator_) {
                fallCountdown_ = 30;
                const dvec3 cam = registry_.get<Transform>(player_).position;
                const double radius = 150.0 / voxelSize_;
                std::vector<Renderer::Waterfall> falls;
                for (const auto& f : generator_->waterfallsNear(cam, radius))
                    falls.push_back({f.lip, f.drop, f.width, f.dir});
                std::sort(falls.begin(), falls.end(), [&](const auto& a, const auto& b) {
                    return glm::length(a.lip - cam) < glm::length(b.lip - cam);
                });
                if (falls.size() > static_cast<size_t>(Renderer::MAX_FALLS)) falls.resize(Renderer::MAX_FALLS);
                renderer_.setWaterfalls(std::move(falls));
            }
        }
        sky_.freezeDrift = animTime_ >= 0.0f; // like the cloud animation: fixed in scripts (identical images)
        sky_.update(dt, hour_, weather_.state());
        {
            VOX_PROFILE_SCOPE("Baumschwingung");
            // Trees in the wind (D-R18): collected around the camera in a job, each an oscillator driven by the gusts.
            // Scripts hold them still in their lean; recordings advance by a fixed step (renderer.windSway.timeStep) and
            // let the frozen gust pattern travel with the mean wind.
            const dvec3 cam = registry_.get<Transform>(player_).position;
            treeWind_.follow(
                cam, voxelSize_,
                [gen = generator_.get()](i64vec2 min, int size, double cell) {
                    VOX_PROFILE_SCOPE("Baeume im Wind");
                    WorldGenerator::SwayField f = gen->swayField(min, size, cell);
                    TreeWind::Field out;
                    out.ground = std::move(f.ground);
                    out.trees.reserve(f.plants.size());
                    for (const auto& p : f.plants)
                        out.trees.push_back({dvec3(p.base) + dvec3(0.5, 0.0, 0.5), p.height, p.radius, p.flex, p.trunk,
                                             hashCombine(static_cast<u64>(p.base.x), static_cast<u64>(p.base.z))});
                    return out;
                },
                [this](std::function<void()> job) { jobs_->submit(500.0f, std::move(job), "Baeume im Wind"); },
                [this](i64vec3 p) {
                    bool loaded = false;
                    const MaterialId m = world_->voxel(p, &loaded);
                    return !loaded || m != AIR;
                });
            const bool fixed = renderer_.windSwayTime >= 0.0f;
            const vec4 mean = sky_.wind().uniformMean();
            const dvec3 drift = fixed ? dvec3(mean.x, 0.0, mean.y) * static_cast<double>(renderer_.windSwayTime) : dvec3(0.0);
            treeWind_.update(fixed ? renderer_.windSwayStep : dt, fixed ? renderer_.windSwayTime : static_cast<float>(time),
                             [&](dvec3 m) { return sky_.wind().at(m, -drift); }, bushBodies);
            renderer_.treeWind = &treeWind_;
            renderer_.windSpeed = glm::length(sky_.wind().localMean(registry_.get<Transform>(player_).position * static_cast<double>(voxelSize_)));
        }
        if (const auto changed = watcher_->poll(); !changed.empty() && autoReload_) {
            std::string list;
            for (const auto& f : changed) list += (list.empty() ? "" : ", ") + f;
            log::info("Geaendert: {} -> neu laden", list);
            reloadAssets(false);
        }
        console_->update(); // queued and waiting script commands
        if (quit_) break;
        if (scripted_ && time > scriptTimeout) {
            log::error("Skript/Szene nach {:.0f} s abgebrochen (Zeitlimit)", scriptTimeout);
            return 1;
        }

        phase.emplace(PH_SIM);
        updateJump(dt);
        auto& tr = registry_.get<Transform>(player_);
        auto& body = registry_.get<CharacterBody>(player_);
        auto& pc = registry_.get<PlayerControl>(player_);
        if (automated && options_.move && options_.walk && movedFrames >= 0) {
            // Walking test: hold W (and Shift above walking speed) towards the --move direction, so the player
            // moves with real physics, collisions and step-ups at the real frame rate.
            const dvec3 v = *options_.move;
            tr.yaw = static_cast<float>(std::atan2(v.x, -v.z));
            input.down[SDL_SCANCODE_W] = true;
            input.down[SDL_SCANCODE_LSHIFT] = glm::length(dvec2(v.x, v.z)) > 5.0;
            pc.flying = false;
        }
        updatePlayerActions(input, dt); // keys, mouse, gamepad -> actions of the player (D-P7, D28)
        const auto& act = registry_.get<player::PlayerActions>(player_);
        players_->control(tr, pc, registry_.get<Locomotion>(player_), act, time);
        applySkillBonuses(); // practice: faster walking and swimming (D-P8)
        applySurvivalEffects(); // freezing or overheated: slower; dying: still (D-P10)
        applyAvalanche();       // carried along by flowing snow (D-W50)
        updateClimbing(dt);  // walls and ladders (D-P9)
        auto& rig = registry_.get<player::CameraRig>(player_);
        if (act.hit(player::Action::ToggleView)) rig.thirdPerson = !rig.thirdPerson;
        if (forceCrouch_) pc.sneaking = true;
        players_->updateStance(body, pc, *world_, *materials_, camera_->settings().crouchHeight);
        camera_->beforeStep(rig, body);
        if (creatures_) creatures_->update(registry_, creatureContext(dt, time));
        {
            // Deep snow slows bodies down (D-W10): untrodden snow up to the knee halves the speed, in a track it is
            // easier (the track is pressed down). Smaller bodies are slowed more.
            const double vs = voxelSize_;
            for (auto [entity, body, loco] : registry_.view<CharacterBody, Locomotion>().each()) {
                float depth = sky_.snowDepthAt(body.position * vs);
                if (entity == player_ && depth > 0.0f) depth *= playerSnowDrift(body.position);
                const Avalanche::Snow left = avalanche_.snowAt(dvec2(body.position.x, body.position.z) * vs); // D-W50
                depth = depth * left.share + left.heap;
                const float knee = static_cast<float>(body.height * vs) * 0.3f;
                loco.groundSpeed = 1.0f - 0.55f * (entity == player_ ? 1.0f - avalancheGrip_ : 1.0f) * glm::smoothstep(0.0f, std::max(knee, 0.05f), depth);
                // Pushing through bushes is slower too (D-R32).
                const dvec3 side(body.halfWidth, 0.0, body.halfWidth);
                loco.groundSpeed *= 1.0f - 0.5f * (entity == player_ ? 1.0f - avalancheGrip_ : 1.0f) * world_->brushShare(body.position - side, body.position + side + dvec3(0.0, body.height, 0.0));
                loco.iceGrip = glm::mix(0.12f, 0.8f, glm::smoothstep(0.005f, 0.04f, depth)); // bare ice is slippery (D-W25)
            }
        }
        updateCurrent(); // rivers take the player along (D-W52)
        updateStormPush(); // and the gale of a hurricane (D-W54)
        updateMovement(registry_, *world_, *materials_, voxelSize_, dt); // player and creatures
        if (automated && options_.move && !options_.walk && movedFrames >= 0) {
            // Fly-through streaming tests: fixed 1/30 s steps (deterministic) or the real frame time
            // (--move-realtime, so world generation competes for time as in the game).
            const double step = options_.moveRealtime ? std::min(static_cast<double>(dt), 0.25) : 1.0 / 30.0;
            tr.position += *options_.move * step / static_cast<double>(voxelSize_);
            body.position = tr.position;
            body.velocity = dvec3(0);
            pc.flying = true;
        }
        updateSurvival(dt); // harm, death and waking up, campfires (D-P10)
        updatePlayback(dt);
        {
            player::PlayerCamera::Frame cf;
            cf.walkSpeed = players_->settings().walkSpeed;
            cf.eyeHeight = players_->settings().eyeHeight;
            cf.baseFovDeg = fovDeg_;
            cf.interactive = !automated && !scripted_;
            cf.dt = dt;
            view_ = camera_->update(rig, *avatar_, tr, body, pc, *world_, cf);
        }
        updateInteraction(dt); // usable objects (D-P3), portal shrines (D-P5)
        const dvec3 eye = view_.eye;
        const vec3 fwd = view_.forward;
        updatePortalView(eye, dt); // D-R24
        farField_.update(dvec2(eye.x, eye.z), *generator_, [this](std::function<void()> job) { jobs_->submit(800.0f, std::move(job), "Fernfeld"); }); // D-R27
        renderer_.setFarField(farField_.rings());
        updateFogBase(eye, dt);
        updateDunes(dt);
        updateTide(timeRuns_ ? dt / 60.0f * timeSpeed_ : 0.0f);
        updateWaterStage();
        updateStormDamage(dt); // D-W58
        updateTreeFall(dt);    // D-W59
        updateRiver(eye, dt);
        world_->update(eye);
        updateEditing(input, eye, fwd);
        if (inspector_.open) inspector_.update(inspectorContext());
        if (audio_) {
            playerAudio_->update(tr, body, pc, *world_, time, dt);
            weatherEnvironment_.onLightning(sky_.strike());
            audio::AudioSystem::Frame af;
            af.world = world_.get();
            af.generator = generator_.get();
            af.jobs = jobs_.get();
            af.registry = &registry_;
            af.listener = eye;
            af.forward = fwd;
            af.time = time;
            af.dt = std::min(dt, 0.1f);
            af.hour = hour_;
            audio_->update(af);
        }

        updatePois(tr.position, dt);
        // Personal settings (D-T8): written when they changed, checked once a second.
        userSettingsTimer_ -= dt;
        if (userSettingsTimer_ <= 0) {
            storeUserSettings();
            userSettingsTimer_ = 1.0;
        }
        // The map's search (D-T7) also runs while no UI is drawn (scripts, screenshots).
        if (auto a = map_->updateSearch()) jump(a->to);

        phase.emplace(PH_UI);
        ImGui_ImplVulkan_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        if ((creatureOverlay_ || (creatures_ && creatures_->debug)) && (!automated || options_.screenshotUi)) drawCreatures(eye, fwd);
        if (!automated || options_.screenshotUi || options_.showMap || scripted_) {
            drawUi(fps, eye);
            if (!map_->fullscreen()) {
                profiler_.draw(profilerContext());
                inspector_.draw(inspectorContext());
                if (inspector_.browseRequested) {
                    inspector_.browseRequested = false;
                    structureBrowser_->select(inspector_.targetStructure(), inspector_.targetVariant());
                }
                const StructureBrowserContext sbc{generator_.get(), materials_.get(), voxelSize_,
                                                  registry_.get<Transform>(player_).position};
                if (auto t = structureBrowser_->draw(sbc)) teleport(*t);
            }
            if (!map_->fullscreen()) drawInteractionUi(dt);
            console_->draw(); // last: on top of all other windows
        }
        ImGui::Render();
        creatureInstances_.clear();
        if (creatures_ && creatures_->rendererBound()) creatures_->renderInstances(registry_, eye, 60.0, creatureInstances_);
        riverDrift_.append(creatureInstances_, voxelSize_); // D-W52
        appendTreeFall(creatureInstances_); // D-W59
        appendPlayerInstances(creatureInstances_); // body, held items, props (D-P1–D-P3)
        renderer_.setInstances(creatureInstances_); // creatures + player body (an instance provider, e.g. the demo, wins)
        phase.emplace(PH_RENDER);
        renderer_.render([&] {
            return buildUniforms(eye, fwd, static_cast<float>(time), animTime_ >= 0.0f ? animTime_ : static_cast<float>(time));
        });

        phase.emplace(PH_POST);
        updateSettled();
        if (automated) {
            // Wait for the world, then let the temporal accumulation converge before capturing. With --move,
            // fly for the given number of frames first and capture right away (streaming artifacts stay visible).
            bool capture = settleFrames_ > 3 + accumulateFrames_; // updateSettled() above
            if (options_.move) {
                if (movedFrames < 0 && capture) movedFrames = 0;
                capture = movedFrames >= 0 && ++movedFrames > options_.moveFrames;
                if (!capture && movedFrames > 0 && options_.captureEvery > 0 && movedFrames % options_.captureEvery == 0 &&
                    !renderer_.screenshotPending()) {
                    // Frame series for spotting pops: <name>_NNNN.bmp, numbered by moved frames.
                    std::filesystem::path p = options_.screenshot;
                    p.replace_filename(p.stem().string() + std::format("_{:04}", movedFrames) + p.extension().string());
                    const dvec3 m = tr.position * static_cast<double>(voxelSize_);
                    log::info("Series frame {} at ({:.1f}, {:.1f}, {:.1f}) m, t={:.2f} s, exposure {:.2f}, luminance {:.4f}, "
                              "GPU {}",
                              movedFrames, m.x, m.y, m.z, time, renderer_.exposure(), renderer_.averageLuminance(),
                              renderer_.passTimings());
                    renderer_.requestScreenshot(p);
                }
            }
            if (!screenshotRequested && capture) {
                const dvec3 m = tr.position * static_cast<double>(voxelSize_);
                log::info("Capturing at ({:.1f}, {:.1f}, {:.1f}) m, GPU {}", m.x, m.y, m.z, renderer_.passTimings());
                for (int l = 0; l < world_->settings().levels; ++l) {
                    const GpuWorld::GridBox b = gpuWorld_.gridBox(l);
                    const double cm = static_cast<double>(CHUNK_SIZE << l) * voxelSize_;
                    log::info("  level {} box y {:.0f}..{:.0f} m, content top {:.0f} m", l, b.min.y * cm,
                              (b.min.y + world_->settings().grid.y) * cm, b.topChunkY * cm);
                }
                const World::Demand d = world_->gpuDemand();
                size_t records = 0, bricks = 0;
                for (int l = 0; l < world_->settings().levels; ++l) {
                    log::info("  level {}: {} chunk records, {} dense bricks ({:.0f} MB)", l, d.records[l], d.bricks[l],
                              d.bricks[l] / 1024.0);
                    records += d.records[l];
                    bricks += d.bricks[l];
                }
                log::info("  total: {} records, {} bricks ({:.0f} MB), {} chunks waiting for GPU memory", records, bricks,
                          bricks / 1024.0, d.missing);
                renderer_.requestScreenshot(options_.screenshot, options_.screenshotUi || options_.showMap);
                screenshotRequested = true;
            } else if (screenshotRequested && !renderer_.screenshotPending()) {
                break;
            }
            if (time > 600) {
                log::error("Timed out waiting for the world to load");
                return 1;
            }
        }
        phase.reset();
        const auto gs = gpuWorld_.stats();
        prof::counter(C_JOBS, static_cast<double>(jobs_->pending()));
        prof::counter(C_BRICKS, 100.0 * gs.bricksUsed / std::max(1u, gs.bricksCapacity));
        prof::counter(C_UPLOAD, gs.uploadedLastFrame / 1024.0);
        prof::counter(C_GPUCHUNKS, static_cast<double>(gs.recordsUsed));
        prof::counter(C_TILES, map_->missingTiles());
        prof::endFrame();
    }
    return console_->timeouts() > 0 ? 1 : 0;
}

// Wandering dunes (D-G51): the wind of the game moves them, in scripts they stand where they began.
void Game::updateDunes(float dt) {
    if (!generator_->movesDunes()) return;
    const double now = weather_.day() + hour_ / 24.0;
    const bool simulated = weather_.source() == WeatherController::Source::Simulation;
    if (simulated && duneClock_ >= 0.0 && std::abs(now - duneClock_) > 0.2) duneMotion_.skip(static_cast<float>(now - duneClock_)); // the day was set
    if (simulated && timeRuns_) {
        // Sand only flies where it is dry; elsewhere the dunes far away have their ordinary wind.
        const float hours = dt / 60.0f * timeSpeed_;
        duneMotion_.advance(hours, sandStorm_.dryness() > 0.3f ? weather_.state().windSpeed : duneMotion_.usual);
    }
    duneClock_ = now;
    const float shift = duneMotion_.shift();
    if (std::abs(shift - generator_->sandShift()) < 0.5f * duneMotion_.step || !world_->sandSettled()) return; // one step at a time
    generator_->setSandShift(shift);
    world_->sandMoved();
}

// High and low water (D-W51): one step after the other, so that the rivers rise and fall smoothly.
void Game::updateWaterStage() {
    if (!world_->sandSettled()) return;
    const AtmosphereState& a = weather_.state();
    const float now = generator_->waterStage(), mark = generator_->waterMark();
    float stage = std::round(a.waterStage * 10.0f) * 0.1f;
    if (std::abs(a.waterStage - now) < 0.08f) stage = now;
    else if (waterStageKnown_ && weather_.source() == WeatherController::Source::Simulation && std::abs(stage - now) < 0.45f) stage = now + (stage > now ? 0.1f : -0.1f);
    float silt = std::ceil(a.waterMark * 5.0f - 0.25f) * 0.2f; // in steps of 20 cm
    if (silt <= stage + 0.05f) silt = 0.0f;
    // The sea in a storm surge (D-W55) and with the tide (D-W56): the same way.
    const float sea = generator_->seaRise(), sand = generator_->seaMark();
    const float to = std::clamp(a.seaRise + tideNow_, WaterStage::EBB, WaterStage::SURGE);
    float rise = std::round(to * 10.0f) * 0.1f;
    if (std::abs(to - sea) < 0.08f && (to != 0.0f || sea == 0.0f)) rise = sea;
    else if (waterStageKnown_ && (weather_.source() == WeatherController::Source::Simulation || tideFixed_ < -100.0f) && std::abs(rise - sea) < 0.75f) rise = sea + (rise > sea ? 0.1f : -0.1f);
    if (std::abs(rise) < 0.05f) rise = 0.0f;
    float line = std::ceil(a.seaMark * 4.0f - 0.25f) * 0.25f;
    if (line <= rise + 0.05f) line = 0.0f;
    waterStageKnown_ = true; // at the start, and after a jump in time or place, at once
    const bool seaMoved = std::abs(rise - sea) >= 0.01f || std::abs(line - sand) >= 0.01f;
    if (std::abs(stage - now) < 0.01f && std::abs(silt - mark) < 0.01f && !seaMoved) return;
    generator_->setWaterStage(stage, silt);
    generator_->setSeaRise(rise, line);
    if (std::abs(rise - surfRise_) >= 0.4f || (rise == 0.0f && surfRise_ > 0.0f && tideNow_ == 0.0f)) surfRise_ = rise, surf_.refresh(); // new breakers
    waterView_.at.x += 1.0 / voxelSize_; // its colour changes, too
    world_->waterMoved();
}

void Game::updatePlaceMood(dvec2 p, float dt) {
    const WorldGenerator* gen = generator_.get();
    const double vs = voxelSize_;
    valleyFog_.update(p,
                      [gen](float* out, dvec2 c, int n, float spacing) {
                          VOX_PROFILE_SCOPE("Talnebel");
                          gen->surfaceHeights(out, c, n, spacing);
                      },
                      [this](std::function<void()> job) { jobs_->submit(-0.5f, std::move(job), "Talnebel"); });
    placeMood_.update(p, dt,
                      [gen, vs](double xm, double zm) {
                          const double x = xm / vs, z = zm / vs;
                          const WorldGenerator::ClimateInfo k = gen->climateAt(x, z);
                          const SiteInfo s = gen->siteAt(x, z);
                          PlaceMood::Place r;
                          r.ground = k.height * static_cast<float>(vs);
                          r.moisture = s.moisture;
                          r.canopy = gen->surfaceBiome(gen->parentBiome(k.surfaceBiome)).canopy ? 1.0f : 0.0f;
                          const bool wet = k.waterKind != 0 && k.water > k.height;
                          r.meadow = wet ? 0.0f : (1.0f - r.canopy) * std::min(gen->surfaceBiome(k.surfaceBiome).grassDensity / 0.6f, 1.0f);
                          // Damp woods, and grass along the water; not over open water, on rock or in the dry.
                          const float bank = s.waterDist < 30.0f && s.waterDist > 0.5f ? 0.8f * (1.0f - s.waterDist / 30.0f) + 0.2f : 0.0f;
                          const float wood = r.canopy * std::clamp((s.moisture - 0.45f) / 0.2f, 0.0f, 1.0f);
                          r.habitat = wet ? 0.0f : std::max(wood, bank) * (1.0f - s.rock);
                          return r;
                      },
                      [gen, vs](double xm, double zm) {
                          const double x = xm / vs, z = zm / vs;
                          const WorldGenerator::ClimateInfo k = gen->climateAt(x, z);
                          const SiteInfo s = gen->siteAt(x, z);
                          const std::string& b = gen->biomeName(k.surfaceBiome);
                          // Lakes, streams, bogs and wet meadows; the sea makes its own fog (weather).
                          PlaceMood::Wet r;
                          r.wet = k.waterKind == 2 ? 0.9f : k.waterKind == 1 ? 0.8f : 0.0f;
                          if (k.water > k.height && k.waterKind != 1) r.water = k.waterKind == 2 ? Waves::INLAND : Waves::OCEAN; // on rivers no waves grow
                          if (b == "wetland") r.wet = 1.0f;
                          else if (b == "floodplain" || b == "shore") r.wet = std::max(r.wet, 0.7f);
                          r.wet = std::max(r.wet, 0.9f * s.peat);
                          // Banks: narrow streams fall between the places of the map.
                          if (s.waterDist < 40.0f && s.aboveWater < 4.0f) r.wet = std::max(r.wet, 0.7f * (1.0f - s.waterDist / 60.0f));
                          if (s.moisture > 0.75f && s.slope < 0.1f) r.wet = std::max(r.wet, 0.6f * std::min((s.moisture - 0.75f) / 0.15f, 1.0f));
                          r.ground = std::max(k.height, k.waterKind != 0 ? k.water : 0.0f) * static_cast<float>(vs);
                          return r;
                      },
                      [this](std::function<void()> job) { jobs_->submit(0.0f, std::move(job), "Stimmung"); });

    const AtmosphereState& w = weather_.state();
    // The sun's height and whether it rises tell the time of day everywhere on the planet.
    const float up = sky_.sunDirection(hour_).y;
    placeAir_.sunElevation = glm::degrees(std::asin(std::clamp(up, -1.0f, 1.0f)));
    placeAir_.morning = sky_.sunDirection(hour_ + 0.05f).y > up;
    placeAir_.temperature = w.temperature - w.lapseRate * (fogBase_ - climateDatum_);
    // Fireflies fly in early summer; without seasons all year.
    placeAir_.summer = 1.0f;
    if (const WeatherSim* sim = weather_.simulation(); sim && sim->loaded() && weather_.source() == WeatherController::Source::Simulation &&
                                                       sim->climate().seasonAmp > 5.0f)
        placeAir_.summer = glm::smoothstep(0.34f, 0.42f, localSeasonPhase_) * (1.0f - glm::smoothstep(0.6f, 0.7f, localSeasonPhase_));

    const float mushrooms = placeMood_.mushrooms(w, placeAir_);
    for (u32 m = 0; m < materials_->count(); ++m)
        if (const float glow = materials_->get(static_cast<MaterialId>(m)).nightGlow; glow > 0.0f) gpuWorld_.setGlow(m, glow * mushrooms);

    Sky::PlaceLook look;
    look.haze = placeMood_.haze(w, placeAir_);
    sky_.meadow = placeMood_.meadow();
    look.dew = placeMood_.dew(w, placeAir_);
    const float mist = placeMood_.mist(w, placeAir_);
    const PlaceMood::Params& mp = placeMood_.params;
    fogTopHere_ = fogBase_ + w.fogTop;
    const float flatTop = fogTopHere_;
    const bool pools = w.fogDensity > 0.0f && fogValleys_ && valleyFog_.surface(flatTop, w.fogTop, w.fogValley);
    if (pools) fogTopHere_ = valleyFog_.topAt(p, flatTop);
    const FogSurface* surface = pools ? &valleyFog_.map() : nullptr;
    // Where the region's fog is thinner than the mist, the mist sets density and falloff and the region's fog sinks by
    // the height over which it thins out to its own density.
    const float density = mp.mistDensity * std::min(4.0f * mist, 1.0f);
    if (mist > 0.02f && density > w.fogDensity) {
        const float sink = w.fogDensity > 1e-5f ? std::log(density / w.fogDensity) / mp.mistFalloff : 1000.0f;
        if (placeMood_.mistSurface(mist, [&](dvec2 xz) { return pools ? valleyFog_.topAt(xz, flatTop) : flatTop; }, sink)) {
            surface = &placeMood_.mistMap();
            fogTopHere_ = placeMood_.mistTopAt(p);
            look.mistDensity = density;
        }
    }
    sky_.setFogSurface(surface);
    look.mistFalloff = mp.mistFalloff;
    sky_.setPlaceLook(look);

    // After the rain (D-W39). Time that stands still in the game lets the ground dry at the usual speed.
    afterRain_.update(dt, dt / 60.0f * (timeRuns_ ? timeSpeed_ : 1.0f), w, placeAir_.sunElevation, placeAir_.temperature,
                      glm::length(sky_.wind().localMean(registry_.get<Transform>(player_).position * vs)));
    sky_.after = vec4(afterRain_.dripping(), afterRain_.drying(), afterRain_.damp(), afterRain_.steam());

    // Waves (D-W40).
    if (placeMood_.waterMap(wavesCorner_, wavesWater_)) waves_.setWater(wavesCorner_, PlaceMood::MIST_CELL, wavesWater_);
    waves_.update(sky_.wind().mean());
    renderer_.surfWater = materials_->id("water_flow"); // the sea
    surf_.update(p, std::max(glm::length(sky_.wind().mean()), hurricaneShape_.swell), // the swell runs ahead of a hurricane (D-W54)
                 [gen, vs](float* out, dvec2 corner, int n, float spacing) {
                     gen->seaDepths(out, std::llround(corner.x / vs), std::llround(corner.y / vs), n, static_cast<int>(std::lround(spacing / vs)));
                     if (const float rise = gen->seaRise(); rise != 0.0f) // the breakers run up with the surge (D-W55)
                         for (int k = 0; k < n * n; ++k) out[k] += rise;
                 },
                 [gen, vs](u8* out, dvec2 corner, int n, float spacing) {
                     gen->seaWalls(out, std::llround(corner.x / vs), std::llround(corner.y / vs), n, static_cast<int>(std::lround(spacing / vs)));
                 },
                 [this](std::function<void()> job) { jobs_->submit(0.0f, std::move(job), "Brandung"); });

    // Hot days (D-W38).
    Heat::Place hot;
    hot.sunElevation = placeAir_.sunElevation;
    hot.temperature = placeAir_.temperature;
    hot.moisture = placeMood_.moisture();
    hot.canopy = placeMood_.canopy();
    const dvec3 eye = registry_.get<Transform>(player_).position * vs;
    heat_.update(dt, w, hot, p, sky_.wind().localMean(eye), [this](dvec2 xz) { return dustSoil(xz); });
    sky_.heat.shimmer = heat_.shimmer();
    sky_.heat.haze = heat_.haze();
    sky_.heat.devil = heat_.devil();
    if (heat_.shimmer() > 0.0f) sky_.heat.eyeHeight = static_cast<float>(eye.y) + 1.6f - gen->climateAt(p.x / vs, p.y / vs).height * voxelSize_;

    // Sandstorms (D-W42).
    SandStorm::Place desert;
    desert.hour = hour_;
    desert.temperature = placeAir_.temperature;
    if (const WeatherSim* sim = weather_.simulation(); sim && sim->loaded()) {
        desert.meanTemperature = sim->climate().meanTemp;
        desert.precipitation = sim->climate().precipitation;
    }
    desert.simulated = weather_.source() == WeatherController::Source::Simulation;
    sandStorm_.update(dt, dt / 60.0f * (timeRuns_ ? timeSpeed_ : 1.0f), w, desert, p, [this](dvec2 xz) { return dustSoil(xz); });

    // Sand blowing off the crests of dunes (D-G52): dry sand only.
    if (gen->movesDunes()) {
        const vec2 blow = sky_.wind().localMean(eye);
        sandPlumes_.update(p, w.wetness > 0.3f || w.snowCover > 0.3f ? vec2(0.0f) : blow, gen->sandShift(),
                           [gen](float* out, dvec2 corner, int n, float spacing) { gen->surfaceHeights(out, corner, n, spacing); },
                           [gen, vs](double x, double z) { return gen->movingSand(x / vs, z / vs); },
                           [this](std::function<void()> job) { jobs_->submit(900.0f, std::move(job), "Sandfahnen"); });
        renderer_.sandPlumesHidden = eye.y / vs < gen->surfaceAt(eye.x / vs, eye.z / vs).height - 3.0 / vs;
    }

    // Tornadoes and waterspouts (D-W43).
    tornado_.update(dt, dt / 60.0f * (timeRuns_ ? timeSpeed_ : 1.0f), w, tornadoPlace(), p, sky_.wind().mean(), [this](dvec2 xz) { return tornadoGround(xz); });
    sky_.wind().vortex = tornado_.vortex();
    updateAvalanche(dt, dt / 60.0f * (timeRuns_ ? timeSpeed_ : 1.0f));
    updateBodyClimate(dt);
}

Tornado::Place Game::tornadoPlace() const {
    Tornado::Place r;
    r.temperature = placeAir_.temperature;
    r.cloudBase = weather_.state().cloudBase + climateDatum_;
    r.latitude = sky_.latitudeDegrees();
    r.simulated = weather_.source() == WeatherController::Source::Simulation;
    return r;
}

Tornado::Ground Game::tornadoGround(dvec2 xz) const {
    const double x = xz.x / voxelSize_, z = xz.y / voxelSize_;
    const WorldGenerator::ClimateInfo k = generator_->climateAt(x, z);
    Tornado::Ground g;
    g.height = std::max(k.height, k.water > k.height ? k.water : k.height) * voxelSize_;
    g.water = k.water > k.height && k.waterKind != 1; // no rivers
    const Heat::Soil s = dustSoil(xz);
    g.dust = s.dust;
    g.color = s.color;
    g.open = generator_->surfaceBiome(generator_->parentBiome(k.surfaceBiome)).canopy ? 0.0f : 1.0f;
    return g;
}

// Loose soil a dust devil can pick up: sand and bare, stony ground always, meadows once a drought has parched them.
Heat::Soil Game::dustSoil(dvec2 xz) const {
    const double x = xz.x / voxelSize_, z = xz.y / voxelSize_;
    const WorldGenerator::ClimateInfo k = generator_->climateAt(x, z);
    Heat::Soil s;
    s.height = k.height * voxelSize_;
    if (k.waterKind != 0 && k.water > k.height) return s;
    const SurfaceBiome& b = generator_->surfaceBiome(k.surfaceBiome);
    if (generator_->surfaceBiome(generator_->parentBiome(k.surfaceBiome)).canopy) return s;
    const SiteInfo site = generator_->siteAt(x, z);
    const WeatherSim* sim = weather_.simulation();
    const float bare = 1.0f - std::min(b.grassDensity / 0.6f, 1.0f);
    const float parched = std::max(sim && sim->loaded() ? sim->drought() : 0.0f, glm::smoothstep(0.45f, 0.2f, site.moisture));
    s.dust = std::clamp(std::max({bare, site.sand, 0.8f * parched}), 0.0f, 1.0f);
    // The color of the ground, of the earth below where grass grows; the finest dust is a little paler.
    s.color = glm::mix(materials_->get(b.grassDensity > 0.3f ? b.subsurface : b.surface).color, vec3(0.40f, 0.33f, 0.22f), 0.4f) * 0.8f;
    return s;
}

// How much deeper than the weather's snow it lies under the player after the wind (D-W48).
float Game::playerSnowDrift(const dvec3& position) {
    const AtmosphereState& w = weather_.state();
    const vec2 drift = vec2(w.driftX, w.driftZ) * snowDrifts_;
    if (w.snowDepth < 0.004f || glm::length(drift) < 0.02f) return 1.0f;
    if (glm::length(position - snowDriftAsked_) * static_cast<double>(voxelSize_) < 0.15) return snowDriftHere_;
    snowDriftAsked_ = position;
    const double vs = voxelSize_;
    const auto top = [&](dvec2 xz) {
        const i64 x = static_cast<i64>(std::floor(xz.x / vs)), z = static_cast<i64>(std::floor(xz.y / vs));
        const i64 from = static_cast<i64>(position.y + 9.0 / vs), to = static_cast<i64>(position.y - 12.0 / vs);
        for (i64 y = from; y >= to; y -= 2) { // thinner layers than two voxels do not hold back snow
            const MaterialId m = world_->voxel({x, y, z});
            if (m == AIR || !(materials_->isSolid(m) || materials_->isWater(m))) continue;
            if ((materials_->flags(m) & MAT_FOLIAGE) != 0) return -1e7f;
            return static_cast<float>(static_cast<double>(world_->voxel({x, y + 1, z}) != AIR ? y + 2 : y + 1) * vs);
        }
        return -1e7f;
    };
    return snowDriftHere_ = snowDriftAt(top, dvec2(position.x, position.z) * vs, drift, w.snowDepth).depth(w.snowDepth) / w.snowDepth;
}

void Game::updateLocalClimate() {
    WeatherSim* sim = weather_.simulation();
    const PlanetMap* planet = generator_ ? generator_->planet() : nullptr;
    if (!sim || !sim->loaded() || !planet || !planet->enabled()) {
        climateDatum_ = generator_ ? generator_->climateDatum() : 0.0f;
        return;
    }
    const dvec3 p = registry_.get<Transform>(player_).position;
    const dvec2 xz = dvec2(p.x, p.z) * static_cast<double>(voxelSize_);
    if (climateSampled_ && glm::length(xz - climatePos_) < sim->climateUpdateMeters()) return;
    climateSampled_ = true;
    climatePos_ = xz;
    const dvec2 pp = generator_->planetPosition(p.x, p.z);
    const PlanetMap::ClimateSample c = planet->climateAt(pp.x, pp.y);
    climateDatum_ = c.elevation;
    WeatherSim::LocalClimate lc;
    lc.meanTemp = c.tempMean;
    lc.seasonAmp = c.tempAmp;
    lc.precipitation = c.precip;
    lc.latitude = c.latitude;
    lc.continentality = c.continentality;
    lc.monsoon = monsoonAt(*planet, pp.x, pp.y);
    lc.elevation = c.elevation;
    sim->setClimate(lc);
    // How the winter changes across the sea: where its ice ends (D-W45).
    constexpr double AROUND = 15000.0;
    std::array<WeatherSim::LocalClimate, 4> around;
    for (int i = 0; i < 4; ++i) {
        const double d = (i & 1) != 0 ? AROUND : -AROUND;
        const dvec2 q = generator_->planetPosition(p.x + (i < 2 ? d / voxelSize_ : 0.0), p.z + (i < 2 ? 0.0 : d / voxelSize_));
        const PlanetMap::ClimateSample a = planet->climateAt(q.x, q.y);
        around[i] = lc;
        around[i].meanTemp = a.tempMean, around[i].seasonAmp = a.tempAmp, around[i].elevation = a.elevation;
    }
    sim->setSeaAround(xz, around, static_cast<float>(AROUND));
    sky_.setLatitude(static_cast<float>(c.latitude));
    log::info("Klima am Ort: {:.1f} C (+-{:.1f} C), {:.0f} mm, {:.1f} Grad {}, Bezugshoehe {:.0f} m", c.tempMean, c.tempAmp,
              c.precip, std::abs(c.latitude), c.latitude >= 0.0 ? "N" : "S", c.elevation);
}

} // namespace game
