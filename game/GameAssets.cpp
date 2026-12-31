// Asset loading and hot reload for Game.
#include "Game.hpp"

#include "JsonTextEdit.hpp"
#include "core/Log.hpp"
#include "core/Paths.hpp"

#include <imgui.h>

#include <chrono>

namespace game {

namespace {

const char* const ASSET_FILES[] = {"settings", "materials", "structures", "worldgen", "biomes", "caves", "underwater"};

nlohmann::json* assetByName(Game::AssetJson& a, const std::string& file);

// Settings that require rebuilding the world (and the GPU world) when they change.
nlohmann::json worldPart(const nlohmann::json& s) {
    nlohmann::json w;
    w["voxelSize"] = s.value("voxelSize", 0.1f);
    w["world"] = s.at("world");
    const auto& r = s.at("renderer");
    for (const char* key : {"brickBudgetMB", "chunkRecords", "stagingMB"}) w[key] = r.contains(key) ? r[key] : nlohmann::json();
    return w;
}

std::vector<std::string> materialNames(const MaterialRegistry& m) {
    std::vector<std::string> v;
    for (size_t i = 0; i < m.count(); ++i) v.push_back(m.get(static_cast<MaterialId>(i)).name);
    return v;
}

} // namespace

Game::LoadedAssets Game::loadAssets() const {
    LoadedAssets a;
    auto read = [](const std::string& file) {
        try {
            return nlohmann::json::parse(paths::readText(paths::asset(file)), nullptr, true, true);
        } catch (const std::exception& e) {
            throw std::runtime_error(file + ": " + e.what());
        }
    };
    a.json.settings = read("settings.json");
    if (!options_.settingsOverride.empty()) {
        try {
            a.json.settings.merge_patch(nlohmann::json::parse(paths::readText(options_.settingsOverride), nullptr, true, true));
        } catch (const std::exception& e) {
            throw std::runtime_error(options_.settingsOverride.string() + ": " + e.what());
        }
    }
    if (!sceneSettings_.is_null() && !sceneSettings_.empty()) a.json.settings.merge_patch(sceneSettings_);
    a.json.materials = read("materials.json");
    a.json.structures = read("structures.json");
    a.json.worldgen = read("worldgen.json");
    a.json.biomes = read("biomes.json");
    a.json.caves = read("caves.json");
    a.json.underwater = read("underwater.json");
    for (const auto& [key, value] : patches_) {
        const auto colon = key.find(':');
        AssetJson& target = a.json;
        nlohmann::json* j = nullptr;
        const std::string file = key.substr(0, colon);
        if (file == "settings") j = &target.settings;
        else if (file == "materials") j = &target.materials;
        else if (file == "structures") j = &target.structures;
        else if (file == "worldgen") j = &target.worldgen;
        else if (file == "biomes") j = &target.biomes;
        else if (file == "caves") j = &target.caves;
        else if (file == "underwater") j = &target.underwater;
        if (j) (*j)[nlohmann::json::json_pointer(key.substr(colon + 1))] = value;
    }

    try {
        const auto& s = a.json.settings;
        a.voxelSize = s.value("voxelSize", 0.1f);
        const auto& ws = s.at("world");
        a.world.levels = ws.value("levels", 6);
        a.world.grid = ivec3(ws.at("grid")[0].get<int>(), ws.at("grid")[1].get<int>(), ws.at("grid")[2].get<int>());
        a.world.hysteresis = ws.value("hysteresis", 2);
        if (a.world.levels < 1 || a.world.levels > MAX_LEVELS) throw std::runtime_error("world.levels must be 1..6");
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string("settings.json: ") + e.what());
    }
    try {
        a.materials = std::make_unique<MaterialRegistry>();
        a.materials->loadFromJson(a.json.materials);
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string("materials.json: ") + e.what());
    }
    try {
        a.structures = std::make_unique<StructureLibrary>();
        a.structures->load(a.json.structures, *a.materials, a.world.levels, a.voxelSize);
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string("structures.json: ") + e.what());
    }
    try {
        a.generator = std::make_unique<WorldGenerator>(a.json.worldgen, a.json.biomes, a.json.caves, a.json.underwater, *a.materials, *a.structures,
                                                       a.voxelSize, a.world.levels);
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string("worldgen.json/biomes.json/caves.json/underwater.json: ") + e.what());
    }
    try {
        // Creature colors as extra materials (D-C2/D-R3): before the table goes to the GPU, same order every load.
        creatures::CreatureSystem::addMaterials(
            *a.materials, nlohmann::json::parse(paths::readText(paths::asset("creatures.json")), nullptr, true, true),
            static_cast<u64>(a.generator->seed()));
    } catch (const std::exception& e) {
        log::error("creatures.json: {} (Tiere ohne Farben)", e.what());
    }
    try {
        // Colors of the player's body (D-P1), likewise before the upload.
        player::PlayerAvatar::addMaterials(
            *a.materials, nlohmann::json::parse(paths::readText(paths::asset("player.json")), nullptr, true, true));
    } catch (const std::exception& e) {
        log::error("player.json: {} (Spielerkoerper ohne Farben)", e.what());
    }
    try {
        // Colors of the items the player can hold (D-P2).
        player::ItemLibrary::addMaterials(
            *a.materials, nlohmann::json::parse(paths::readText(paths::asset("items.json")), nullptr, true, true));
    } catch (const std::exception& e) {
        log::error("items.json: {} (Gegenstaende ohne Farben)", e.what());
    }
    return a;
}

void Game::initGpuWorld(const nlohmann::json& settings) {
    const auto& rs = settings.at("renderer");
    gpuWorld_.init(vk_, worldSettings_, rs.value("brickBudgetMB", 2048), rs.value("chunkRecords", 65536u),
                   rs.value("stagingMB", 64), materials_->gpuData());
}

void Game::resolveBuildMaterials(const nlohmann::json& settings) {
    std::vector<MaterialId> mats;
    for (const auto& name : settings.value("buildMaterials", std::vector<std::string>{"stone_brick"})) {
        const MaterialId m = materials_->find(name);
        if (m == AIR) log::warn("buildMaterials: unbekanntes Material {}", name);
        else mats.push_back(m);
    }
    if (mats.empty()) mats.push_back(materials_->find("stone") != AIR ? materials_->find("stone") : MaterialId(1));
    buildMaterials_ = std::move(mats);
    buildIndex_ = std::min(buildIndex_, static_cast<int>(buildMaterials_.size()) - 1);
}

void Game::applyLiveSettings(const nlohmann::json& settings) {
    const auto& rs = settings.at("renderer");
    fovDeg_ = rs.value("fov", fovDeg_);
    renderer_.setRenderScale(rs.value("renderScale", renderer_.renderScale()));
    renderer_.setVsync(rs.value("vsync", renderer_.vsync()));
    players_->settings() = PlayerSettings::fromJson(settings.at("player"));
    players_->configureBody(registry_.get<CharacterBody>(player_));
    if (camera_) camera_->settings() = player::PlayerCamera::settingsFrom(settings.at("player"));
    resolveBuildMaterials(settings);
}

bool Game::reloadAssets(bool forceRebuild) {
    using clock = std::chrono::steady_clock;
    const auto t0 = clock::now();
    LoadedAssets a;
    try {
        a = loadAssets();
    } catch (const std::exception& e) {
        log::error("Neu laden fehlgeschlagen, die bisherige Welt bleibt: {}", e.what());
        return false;
    }
    const bool sameIds = materialNames(*a.materials) == materialNames(*materials_);
    const bool settingsChanged = a.json.settings != assetJson_.settings;
    const bool materialsChanged = a.json.materials != assetJson_.materials;
    const bool rebuild = forceRebuild || !sameIds || a.json.structures != assetJson_.structures ||
                         a.json.worldgen != assetJson_.worldgen || a.json.biomes != assetJson_.biomes ||
                         a.json.caves != assetJson_.caves || a.json.underwater != assetJson_.underwater ||
                         worldPart(a.json.settings) != worldPart(assetJson_.settings);
    if (!rebuild && !settingsChanged && !materialsChanged) {
        log::info("Assets unveraendert");
        return true;
    }

    if (!rebuild) {
        if (materialsChanged) {
            // Same material ids: swap the table in place and upload it, no regeneration needed.
            world_->waitIdle();
            map_->setGenerator(*generator_); // stops map jobs, drops tiles (liquid colors)
            structureBrowser_->reset();      // preview colors
            vkDeviceWaitIdle(vk_.device);
            *materials_ = std::move(*a.materials);
            gpuWorld_.updateMaterials(materials_->gpuData());
            renderer_.snowMaterial = materials_->find("snow"); // snow height field (D-R6)
            renderer_.setMaterialSeasons(materials_->seasonData());
            if (audio_) audio_->bank().bindMaterials(*materials_); // acoustic categories may have changed
        }
        if (settingsChanged) applyLiveSettings(a.json.settings);
        assetJson_ = std::move(a.json);
        log::info("Neu geladen ({}{}) in {} ms", materialsChanged ? "Materialfarben" : "",
                  settingsChanged ? (materialsChanged ? ", Einstellungen" : "Einstellungen") : "",
                  std::chrono::duration_cast<std::chrono::milliseconds>(clock::now() - t0).count());
        return true;
    }

    auto& tr = registry_.get<Transform>(player_);
    auto& body = registry_.get<CharacterBody>(player_);
    World::ModifiedChunks edits;
    if (sameIds && a.voxelSize == voxelSize_) edits = world_->modifiedChunks();
    else if (!world_->modifiedChunks().empty())
        log::warn("Bearbeitungen verworfen: Material-IDs oder Voxelgroesse haben sich geaendert");

    vkDeviceWaitIdle(vk_.device);
    playerAudio_.reset(); // the audio system references the material table and the world
    audio_.reset();
    map_->setGenerator(*a.generator); // stops jobs that use the old generator
    structureBrowser_->reset();       // its search uses the old generator
    ground_->stop();                  // likewise; a jump under way is given up
    jump_ = {}, poiQuery_ = {}, poiAt_ = dvec3(1e30);
    world_.reset();                   // waits for its generation jobs
    valleyFog_.reset();
    mountainClouds_.reset();
    if (portalView_.pending.valid()) portalView_.pending.wait(); // reads the old generator
    portalView_.pending = {}, portalView_.land = nullptr;
    for (auto& [name, site] : shrineLookups_) site.wait(); // likewise
    shrineLookups_.clear();
    portalView_.scene.reset();
    placeMood_.reset();
    waves_.reset();
    wavesWater_.clear();
    heat_.reset();
    sandStorm_.reset();
    tornado_.reset();
    hurricanePlanet_ = nullptr; // bound anew before the weather goes on
    avalanche_.reset();               // waits for its job that reads the old generator
    sky_.wind().vortex = {};
    sky_.wind().terrain.reset();
    sky_.setStrikeFinder({});
    farField_.reset();                // likewise
    sandPlumes_.reset();
    riverFlow_.reset(), riverDrift_.clear();
    surf_.reset();
    orography_.reset();               // waits for its job that reads the old generator
    treeWind_.reset(); // like the orography: waits for its job
    if (stormPending_.valid()) stormPending_.wait(); // likewise
    stormPending_ = {}, stormComing_ = nullptr;
    for (TreeFalls::Act& act : treeFalls_.acts) { // D-W59: a tree on its way down lies in the new world
        if (act.seeking.valid()) act.seeking.wait();
        if (act.phase > TreeFalls::Phase::Seeking)
            for (const TreeFalls::Item& i : act.items) stormWatch_.loosen(i.tree->storm, i.tree->tree, StormBlow::Fallen);
        act.seeking = {}, act.phase = TreeFalls::Phase::Idle, act.items.clear(), act.models.clear();
    }
    treeFalls_.chips.clear();
    const WaterState water = generator_->waterState();
    generator_ = std::move(a.generator);
    shaft_ = {}; // its blue holes (D-R34)
    structures_ = std::move(a.structures);
    materials_ = std::move(a.materials);
    renderer_.snowMaterial = materials_->find("snow"); // snow height field (D-R6)
    renderer_.setMaterialSeasons(materials_->seasonData());

    if (a.voxelSize != voxelSize_) {
        const double scale = static_cast<double>(voxelSize_) / a.voxelSize;
        tr.position *= scale;
        brushRadius_ = std::clamp(static_cast<float>(brushRadius_ * scale), 1.0f, 40.0f);
        voxelSize_ = a.voxelSize;
        players_ = std::make_unique<PlayerSystem>(players_->settings(), voxelSize_);
    }
    body.position = tr.position;
    body.velocity = dvec3(0);
    worldSettings_ = a.world;
    if (const auto& d = a.json.worldgen; d.contains("dunes") && d["dunes"].contains("motion")) duneMotion_.load(d["dunes"]["motion"]);
    generator_->setSandShift(duneMotion_.shift()); // D-G51
    generator_->setWaterStage(water.stage, water.mark); // D-W51
    generator_->setSeaRise(water.sea, water.seaMark);  // D-W55
    if (stormWatch_.state()) generator_->setStorm(stormWatch_.state()); // D-W58
    gpuWorld_.shutdown();
    initGpuWorld(a.json.settings);
    renderer_.rebindWorld();
    world_ = std::make_unique<World>(worldSettings_, *generator_, *materials_, *jobs_, gpuWorld_);
    world_->restoreModified(std::move(edits));
    if (settingsChanged) applyLiveSettings(a.json.settings);
    else resolveBuildMaterials(a.json.settings);
    players_->configureBody(body);
    assetJson_ = std::move(a.json);
    initAudio();
    target_.reset();
    poiRefresh_ = 0.0;
    log::info("Welt neu aufgebaut in {} ms (Generierung laeuft)",
              std::chrono::duration_cast<std::chrono::milliseconds>(clock::now() - t0).count());
    return true;
}

std::vector<Game::PatchWrite> Game::planPatchWrite(const std::string& only) const {
    std::vector<PatchWrite> out;
    for (const char* file : ASSET_FILES) {
        if (!only.empty() && only != file) continue;
        PatchWrite w{file, {}, {}, {}};
        for (const auto& [key, value] : patches_)
            if (key.substr(0, key.find(':')) == file) w.keys.push_back(key);
        if (w.keys.empty()) continue;
        const std::string name = std::string(file) + ".json";
        w.text = paths::readText(paths::asset(name));
        // One patch after the other on the updated text, so nested patches (/a and /a/b) also work.
        for (const std::string& key : w.keys) {
            const auto it = std::find_if(patches_.begin(), patches_.end(), [&](const auto& p) { return p.first == key; });
            const JsonTextEdit e = jsonEditFor(w.text, nlohmann::json::json_pointer(key.substr(key.find(':') + 1)), it->second);
            w.diff += describeJsonEdits(w.text, {e}, name);
            w.text = applyJsonEdits(w.text, {e});
        }
        out.push_back(std::move(w));
    }
    return out;
}

bool Game::setAssetPatch(const std::string& path, const std::string& value) {
    const auto dot = path.find('.');
    if (dot == std::string::npos) return false;
    const std::string file = path.substr(0, dot);
    if (std::find(std::begin(ASSET_FILES), std::end(ASSET_FILES), file) == std::end(ASSET_FILES)) return false;
    std::string ptr = "/" + path.substr(dot + 1);
    std::replace(ptr.begin(), ptr.end(), '.', '/');
    nlohmann::json::json_pointer jp(ptr);
    const nlohmann::json* current = assetByName(assetJson_, file);
    if (!current->contains(jp) && !(file == "worldgen" && ptr == "/seed")) {
        log::error("{} gibt es nicht in {}.json", ptr, file);
        return true;
    }
    nlohmann::json v;
    try {
        v = nlohmann::json::parse(value);
    } catch (...) {
        v = value; // plain string, e.g. a material name
    }
    const auto before = patches_;
    const std::string key = file + ":" + ptr;
    auto it = std::find_if(patches_.begin(), patches_.end(), [&](const auto& p) { return p.first == key; });
    if (it != patches_.end()) it->second = v;
    else patches_.emplace_back(key, v);
    if (!reloadAssets(false)) patches_ = before;
    else log::info("{} = {} (Laufzeit-Patch, nicht gespeichert; 'patches' listet alle)", path, v.dump());
    return true;
}

namespace {
nlohmann::json* assetByName(Game::AssetJson& a, const std::string& file) {
    if (file == "settings") return &a.settings;
    if (file == "materials") return &a.materials;
    if (file == "structures") return &a.structures;
    if (file == "worldgen") return &a.worldgen;
    if (file == "caves") return &a.caves;
    if (file == "underwater") return &a.underwater;
    return &a.biomes;
}
} // namespace

} // namespace game
