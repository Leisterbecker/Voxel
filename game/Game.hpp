#pragma once
#include "Journey.hpp"
#include "Barometer.hpp"
#include "Bubbles.hpp"
#include "AssetWatcher.hpp"
#include "Console.hpp"
#include "Daylight.hpp"
#include "DevData.hpp"
#include "MapView.hpp"
#include "StructureBrowser.hpp"
#include "UserSettings.hpp"
#include "Player.hpp"
#include "player/PlayerCamera.hpp"
#include "player/Items.hpp"
#include "player/Interaction.hpp"
#include "player/InputMap.hpp"
#include "player/Inventory.hpp"
#include "player/ChoiceMenu.hpp"
#include "player/Shrines.hpp"
#include "player/Mining.hpp"
#include "player/Gamepad.hpp"
#include "player/Skills.hpp"
#include "player/Climbing.hpp"
#include "player/Survival.hpp"
#include "WeatherEnvironment.hpp"
#include "Inspector.hpp"
#include "creatures/CreatureSystem.hpp"
#include "ProfilerView.hpp"
#include "PlayerAudio.hpp"
#include "audio/AudioSystem.hpp"
#include "core/JobSystem.hpp"
#include "platform/Window.hpp"
#include "render/GpuWorld.hpp"
#include "render/Sky.hpp"
#include "render/Renderer.hpp"
#include "render/VulkanContext.hpp"
#include "world/Hurricane.hpp"
#include "world/StormWatch.hpp"
#include "world/Tide.hpp"
#include "world/BodyClimate.hpp"
#include "world/AfterRain.hpp"
#include "world/Avalanche.hpp"
#include "world/Waves.hpp"
#include "world/PortalScene.hpp"
#include "world/Atmosphere.hpp"
#include "world/MountainClouds.hpp"
#include "world/Orography.hpp"
#include "world/PlaceMood.hpp"
#include "world/ValleyFog.hpp"
#include "world/WeatherSim.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "RiverDrift.hpp"
#include "TreeFalls.hpp"
#include "world/DuneMotion.hpp"
#include "world/RiverFlow.hpp"
#include "world/SandPlumes.hpp"
#include "world/Surf.hpp"
#include "world/World.hpp"
#include "world/WorldGenerator.hpp"
#include "world/WorldMap.hpp"

#include <future>
#include <entt/entt.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <unordered_map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace game {

struct LaunchOptions {
    std::filesystem::path screenshot; // automated capture: render once the world is loaded, save, quit
    std::optional<dvec3> position;    // meters
    std::optional<vec2> look;         // yaw, pitch in degrees
    std::optional<float> hour;
    std::string weather;              // --weather <preset>: fixed weather instead of the time-of-day schedule
    int volumetricQuality = -1;       // --volumetric 0-3 (-1: from settings)
    bool fly = false;
    bool validation = false;
    bool hidden = false;
    int width = 0, height = 0;
    int debugView = 0;
    bool screenshotUi = false;           // --ui: screenshot includes the ImGui overlay (debug window, map)
    std::filesystem::path map;           // write a top-down world map and exit
    double mapRadius = 1500.0;           // meters
    bool mapRadiusSet = false;
    int mapSize = 768;                   // pixels (--map)
    MapLayerParams mapParams;            // --map-layer, --map-depth, --map-y (also the in-game map's start layer)
    bool mapParamsSet = false;           // one of them was given: it wins over the saved map settings (D-T8)
    bool showMap = false;                // open the in-game map at start
    bool findCaves = false;              // with --map: also list cave spots
    std::string find;                    // --find <biome|patch|poi>: nearest place from --pos, then exit (D-T7)
    double findRadius = 5000.0;          // --find-radius m
    std::filesystem::path catalog;       // render every structure variant to <dir>/<id>.bmp and exit
    std::string catalogFilter;           // with --catalog: comma-separated structure ids (empty = all)
    std::string orographyMap;            // --orography file.bmp: lift of the air over the terrain at --pos (D-W23)
    std::string planetMap;               // --planet-map file.bmp: whole planet map (D-G17)
    std::string planetLayer = "height"; // --planet-layer height|plates|crust|temperature|precipitation|climate
    std::optional<dvec3> move;           // automated: after loading, fly with this velocity (m/s) ...
    int moveFrames = 90;                 // ... for this many frames of 1/30 s, then capture without waiting
    bool walk = false;                   // --move by holding W (Shift above 5 m/s) with real player physics
    bool moveRealtime = false;           // --move by the real frame time instead of fixed 1/30 s steps
    int captureEvery = 0;                // with --move: also save a frame every n frames (<screenshot>_NNNN.bmp)
    u32 featuresOff = 0;                 // --features-off shadows,ao,indirect,water,temporal,exposure (profiling)
    double streamTest = 0.0;             // > 0: headless streaming test for this many seconds (see StreamTest.hpp)
    bool mapVerify = false;              // with --map: compare the cave section with generated chunks
    std::filesystem::path settingsOverride; // JSON merge-patch applied on top of assets/settings.json
    std::vector<std::string> exec;          // console commands to run at start (--exec, repeatable)
    std::filesystem::path script;           // --script: console script to run at start
    std::filesystem::path scene;            // --scene: screenshot series / benchmarks from a JSON scene
    std::filesystem::path out;              // --out: output directory of a scene
    std::string bookmark;                   // --bookmark: start at a bookmark
    std::vector<std::filesystem::path> compare; // --compare a b: image/benchmark comparison, no GPU
    // Audio (see docs/SOUND.md)
    double weatherTest = 0.0;            // > 0: weather simulation for this many game days (no GPU, D-W9)
    int weatherTestDay = -1;             // first day of --weather-test (default: startDay)
    double audioTest = 0.0;              // > 0: headless audio test for this many seconds (no GPU, no audio device)
    std::filesystem::path audioOut;      // render the mix offline into this WAV (game or --audio-test)
    std::filesystem::path audioLog;      // CSV log of every sound event and the acoustic state
    std::filesystem::path synthSounds;   // write the procedural placeholder sounds into this folder and exit
    std::string gait = "walk";           // --audio-test: sneak | walk | run
    double jumpEvery = 0.0;              // --audio-test: jump every n seconds
    bool audioDevice = false;            // --audio-test: play on the real output device instead of mixing offline
    std::string hrtf;                    // --hrtf auto|on|off: overrides settings.json audio.hrtf (D-S7)
    bool hrtfTest = false;               // --hrtf-test: binaural check (static directions + orbits), exit code = result
    bool jsonEditTest = false;            // --json-edit-test: check JsonTextEdit on all asset files (D-T9)
    // Creatures (docs/CREATURES.md)
    std::filesystem::path creatureCatalog; // render all creature variants and poses into this folder and exit
    double creatureTest = 0.0;             // > 0: headless creature test for this many seconds (no GPU)
    std::string creatureSpawn;             // --creatures id[:n],...: spawn these species near the start (test and game)
    std::string creatureApproach;          // --approach id: the test player walks towards the nearest such creature
    // Player (game/player)
    std::filesystem::path playerCatalog;   // render the player's body in all poses into this folder and exit
    std::filesystem::path cameraLog;       // CSV of the first-person camera per frame (bounce, roll, fov, landing)
    bool thirdPerson = false;              // start in the third-person view
    static LaunchOptions parse(int argc, char** argv);
};

class Game {
public:
    explicit Game(const LaunchOptions& options);
    ~Game();
    int run();

private:
    void updateEditing(const Input& in, const dvec3& eye, const vec3& fwd);
    void drawUi(double fps, const dvec3& eye);
    // `time`: real seconds (the renderer derives the frame time from it, e.g. for eye adaptation);
    // `skyTime`: animation time of sky and clouds (fixed in automated runs for reproducible images).
    FrameUniforms buildUniforms(const dvec3& eye, const vec3& fwd, float time, float skyTime);
    void teleport(dvec3 voxelPos, double liftMeters = 2.0, std::function<void()> then = {});
    void jump(Destination to, std::function<void()> then = {}); // `then` runs after arriving
    void cancelJump(); // the player is somewhere else by other means now
    void arrive(const Landing& l);
    bool jumpsWait() const;
    void updateJump(float dt);
    void drawJump() const;
    void updatePois(dvec3 at, float dt);
    void setMapOpen(bool open);
    void drawWeatherUi();
    void updateFogBase(const dvec3& eye, float dt);
    VolumetricSettings volumetricSettings() const;
    void setConsoleOpen(bool open);
    void updateMouseCapture();

public:
    // --- Assets and hot reload (GameAssets.cpp) ---
    // The JSON files after the --settings override and console patches.
    struct AssetJson {
        nlohmann::json settings, materials, structures, worldgen, biomes, caves, underwater;
        bool operator==(const AssetJson&) const = default;
    };
    struct LoadedAssets {
        AssetJson json;
        WorldSettings world;
        float voxelSize = 0.1f;
        std::unique_ptr<MaterialRegistry> materials; // declared before what references it
        std::unique_ptr<StructureLibrary> structures;
        std::unique_ptr<WorldGenerator> generator;
    };

private:
    LoadedAssets loadAssets() const; // throws with the offending file in the message
    // Reloads all assets. Material colors only: updates the GPU table. Otherwise rebuilds the world,
    // keeping the player position and (with unchanged material ids) the player's edits. Keeps the old
    // world if loading fails.
    bool reloadAssets(bool forceRebuild);
    void applyLiveSettings(const nlohmann::json& settings);
    void initGpuWorld(const nlohmann::json& settings);
    void resolveBuildMaterials(const nlohmann::json& settings);
    // Console patch "file.a.b.0" -> sets /a/b/0 in assets/<file>.json at runtime and reloads.
    bool setAssetPatch(const std::string& path, const std::string& value);
    // Writing patches back into the asset files (D-T9): the new file texts (formatting and comments kept) and a
    // readable diff; `file` empty = all files with patches.
    struct PatchWrite {
        std::string file;               // "worldgen"
        std::string text;               // new file content
        std::string diff;               // "- " / "+ " lines per change
        std::vector<std::string> keys;  // patches it contains ("worldgen:/caves/x")
    };
    std::vector<PatchWrite> planPatchWrite(const std::string& file) const;
    size_t shownPatchWrite_ = 0; // fingerprint of the last diff shown by `patches write`

    // --- Console commands and variables (GameCommands.cpp) ---
    void registerCommands();

    // --- Tools for reproducible runs: bookmarks, camera paths, benchmarks, scenes (GameTools.cpp) ---
    void registerToolCommands();
    CameraKey camera() const;
    void setCamera(const CameraKey& k);
    void goToBookmark(const Bookmark& b);
    void updateSettled();   // after rendering: counts frames in which nothing is left to load
    void updatePlayback(float dt);
    void prepareScene();    // before loading assets: scene settings, patches, window size
    std::vector<std::string> compileScene() const;

    LaunchOptions options_;
    float voxelSize_ = 0.1f;
    float fovDeg_ = 75.0f;
    float hour_ = 9.5f;
    bool timeRuns_ = false;
    bool showUi_ = true;
    u32 features_ = FEATURE_SHADOWS | FEATURE_AO | FEATURE_SKY_OCCLUSION | FEATURE_WATER | FEATURE_TEMPORAL | FEATURE_AUTO_EXPOSURE |
                    FEATURE_WEATHER;
    float sunSoftnessDeg_ = 1.5f;   // angular radius used for soft sun shadows
    float indirectStrength_ = 1.6f; // scales the indirect (sky + bounce) light
    float historyFrames_ = 32.0f;   // max frames averaged by the temporal accumulation
    int accumulateFrames_ = 48;
    vec4 exposureParams_{0.3f, 0.65f, 0.5f, 3.5f}; // reference luminance, adaptation strength, min, max
    // Darkness (D19, D-R16): max eye adaptation at night and in unlit caves; underground the limit rises to `max` with
    // the share of the view lit by more than the lantern (litShare from..to).
    float darkExposureMax_ = 1.4f;
    vec2 litShareRange_{0.02f, 0.2f};     // automated screenshots: frames to accumulate before capture
    int debugView_ = 0;
    bool lanternAuto_ = true;
    float lanternDaylight_ = 0.08f; // by day the lantern is lit below this share of open directions (D-H16)
    Daylight daylight_;
    bool taa_ = true;        // temporal anti-aliasing (also cross-fades the LOD band)
    float lodBand_ = 0.25f;  // dithered LOD transition band, fraction of the region radius
    bool lodRegions_ = true; // switch LOD levels at ellipsoids around the camera instead of at the box faces

    // Weather and sky (assets/weather.json, assets/atmosphere.json).
    WeatherController weather_;
    WeatherSim weatherSim_; // D-W9, drives weather_ when its source is the simulation
    ValleyFog valleyFog_; // surface of the fog in the valleys around the player (D-W24)
    bool fogValleys_ = true;
    float fogTopHere_ = 0.0f; // m: altitude of the fog's surface at the player
    Waves waves_; // wind on open water (D-W40)
    dvec2 wavesCorner_{0.0};
    std::vector<u8> wavesWater_;
    AfterRain afterRain_; // dripping crowns, drying ground, steam (D-W39)
    Heat heat_; // shimmer, haze and dust devils on hot days (D-W38)
    Heat::Soil dustSoil(dvec2 xz) const;
    SandStorm sandStorm_; // in dry country (D-W42)
    DuneMotion duneMotion_; // wandering dunes (D-G51)
    Surf surf_; // breakers on reefs and beaches (D-R33)
    SandPlumes sandPlumes_; // sand blowing off their crests (D-G52)
    double duneClock_ = -1.0; // game days at the last update
    void updateDunes(float dt);
    void updateWaterStage(); // D-W51
    bool waterStageKnown_ = false;
    float surfRise_ = 0.0f; // m the surge had when the breakers were made (D-W55)
    // Current of the rivers (D-W52, RiverGame.cpp).
    RiverFlow riverFlow_;
    RiverDrift riverDrift_;
    struct {
        vec2 flow{0.0f}; // m/s
        float depth = 0.0f, grip = 0.0f;
    } riverHere_; // at the player's feet
    bool driftForced_ = false;
    void initRiver();
    void updateCurrent();
    void updateRiver(const dvec3& eye, float dt);
    void registerRiverCommands();
    // Hurricanes (D-W54), HurricaneGame.cpp
    Hurricanes hurricanes_;
    Tides tides_; // D-W56
    float tideNow_ = 0.0f, tideFixed_ = -1e9f, wetLine_ = -1e9f; // m; fixed by command, so high the ground is wet
    bool tideAuto_ = false;
    Hurricanes::Here hurricaneHere_;
    Hurricanes::Shape hurricaneShape_;
    const PlanetMap* hurricanePlanet_ = nullptr;
    float stormPush_ = 1.0f;
    void bindHurricanes();
    // TideGame.cpp (D-W56)
    float tideAt(double hoursAhead) const; // m, where the player is
    void updateTide(float hours);
    void registerTideCommands();
    // Storm damage (D-W58), StormGame.cpp
    StormWatch stormWatch_;
    std::shared_ptr<const StormDamage> stormComing_; // the generator takes it over once the job has found the chunks
    std::future<std::array<std::vector<i64vec3>, WorldGenerator::STORM_LEVELS>> stormPending_;
    dvec2 stormAt_{0.0}; // the player when that job started (voxels)
    StormWatch::Now stormNow();
    std::shared_ptr<const std::unordered_set<u64>> stormGuards() const;
    void updateStormDamage(float dt);
    void registerStormCommands();
    TreeFalls treeFalls_; // before the eyes of the player (D-W59), TreeFallGame.cpp
    void initTreeFalls();
    void updateTreeFall(float dt);
    void appendTreeFall(std::vector<VoxelInstance>& out) const;
    void treeNoise(const char* event, const dvec3& at, float gain, float pitch);
    void updateTreeAct(size_t index, float dt);
    void stepTreeFall(size_t act, TreeFalls::Item& item, float dt);
    WorldGenerator::TreeFallAsk treeFallAsk(const TreeFalls::Act& act, float far);
    bool seekLaneFalls(const std::shared_ptr<const StormDamage>& have, const std::shared_ptr<const StormDamage>& want);
    void scatterChips(size_t act, const dvec3& at, vec3 spread, int leaves, int splinters, float force);
    bool inFallenWood(const TreeFall& tree, float t, const CharacterBody& body) const;
    void updateHurricane();
    void updateStormPush();
    void registerHurricaneCommands();
    Tornado tornado_;     // in severe thunderstorms, waterspouts over the sea (D-W43)
    Tornado::Ground tornadoGround(dvec2 xz) const;
    Tornado::Place tornadoPlace() const;
    Avalanche avalanche_; // on steep snowy mountainsides (D-W50, game/AvalancheGame.cpp)
    float avalancheGrip_ = 0.0f, carriedHarm_ = 0.0f; // how much it holds the player, harm done by this one
    void updateAvalanche(float dt, float gameHours);
    void applyAvalanche(); // before the movement: carries the player along
    void avalancheUniforms(FrameUniforms& u, const i64vec3& origin) const;
    void registerAvalancheCommands();
    // Weather at the player's body (D-W44, game/BodyWeather.cpp): only measured, the player's side draws the consequences.
    BodyClimate bodyClimate_;
    bool bodyClimateOn_ = true;
    struct BodyShelter {
        float open = 1.0f, windward = 1.0f, sun = 1.0f; // share of rain, wind and sun that gets through
        float lava = 0.0f;                              // share of the surroundings that glows
    } bodyShelter_;
    int bodyShelterAge_ = 1000;
    BodyClimate::Surroundings bodySurroundings();
    float playerSnowDrift(const dvec3& position); // D-W48
    float treeSnowShown_ = 1.0f, snowSlides_ = 1.0f; // snow on branches and what falls off them (D-W49), 0 = none
    float snowDrifts_ = 1.0f, snowDriftHere_ = 1.0f;
    dvec3 snowDriftAsked_{1e18};
    void updateBodyClimate(float dt);
    void registerBodyCommands();
    PlaceMood placeMood_; // mist, haze, dew and fireflies by the place (D-W32)
    PlaceMood::Air placeAir_;
    std::vector<PlaceMood::Fly> flies_;
    void updatePlaceMood(dvec2 position, float dt); // position: world xz (m)
    MountainClouds mountainClouds_; // banner clouds and bands on the slopes (D-W31)
    FarField farField_; // land beyond the voxels (D-R27)
    Orography orography_; // terrain effects on the weather around the player (D-W23)
    // Climate at the player (D-W19): sampled from the planet map, again after climateUpdateMeters of travel.
    void updateLocalClimate();
    bool climateSampled_ = false;
    dvec2 climatePos_{0.0};
    float climateDatum_ = 0.0f; // m: altitude the simulation's heights count from
    float localSeasonPhase_ = 0.5f; // season at the player (south of the equator half a year after the calendar)
    Sky sky_;
    int volumetricQuality_ = 2;         // 0 off, 1-3: 4 / 8 / 16 samples per view ray
    float volumetricRange_ = 96.0f;     // meters covered by the volumetric samples
    float fogBase_ = 0.0f;              // valley floor around the camera (world m), ground fog sits on it
    float fogBaseTarget_ = 0.0f;
    float fogBaseTimer_ = 0.0f;
    bool fogBaseValid_ = false;
    // Weather for the audio system (wind, rain, thunder, fog); registered in initAudio().
    WeatherEnvironment weatherEnvironment_{weather_, hour_, fogTopHere_, voxelSize_};

    AssetJson assetJson_;
    WorldSettings worldSettings_;
    std::vector<std::pair<std::string, nlohmann::json>> patches_; // "file:/json/pointer" -> value
    std::unique_ptr<MaterialRegistry> materials_;
    std::unique_ptr<StructureLibrary> structures_;
    std::unique_ptr<audio::AudioSystem> audio_;
    std::unique_ptr<PlayerAudio> playerAudio_;
    void drawAudioUi();
    void initAudio();

    std::unique_ptr<WorldGenerator> generator_;
    // Water around the camera as a medium (D-R19): the nearest water, looked up when the camera has moved.
    void updateWaterView(const dvec3& eye, float dt);
    void updateWetLens(const dvec3& eye, bool under, bool out, float dt); // D-R38
    void updateRainLens(const dvec3& eye, vec3 forward, float dt); // D-R39
    struct WaterView {
        WorldGenerator::WaterMedium medium, target;
        dvec3 at{1e18};
        WorldGenerator::WaterColumn column; // at the camera
        bool known = false;
        float mode = 0.0f; // 0 = in the air, 1 = under water, 0.5 = close to the surface (U.water.y)
        double top = 0; // surface above the camera (voxels)
        float light = 1.0f;
        u32 flags = 0;          // of the water at the surface (MAT_FREEZES / MAT_FLOWS)
        float iceLight = 1.0f;  // share of the daylight coming through its ice and snow (D-R23)
    } waterView_;
    struct {
        dvec3 at{1e18};
        std::vector<WorldGenerator::BlueHole> near;
    } shaft_;
    bool trueDepth_ = true; // deep sea (D-R35): daylight by the real depth, lantern in the dark
    float shaftShade_ = 1.0f; // how much the walls of a blue hole darken the water in it (D-R34), 0 = off
    void writeShaft(FrameUniforms& u, i64vec3 origin, const dvec3& eye);
    Bubbles bubbles_; // air bubbles under water (D-R23)
    Bubbles::Frame bubbleFrame(const dvec3& eye, float time) const;
    float waterShafts_ = 1.0f; // shafts of light under water (D-R21), 0 = off
    void updateCaveAir(const dvec3& eye, float time);
    struct { dvec3 at{1e18}; int biome = -1; bool jump = true, below = false; vec4 air{1.0f, 1.0f, 1.0f, 0.0f}; vec3 look{0.0f}; float drift = 0.0f, time = 0.0f; } caveAir_; // D-H39
    float caveHaze_ = 1.0f;    // strength of the haze in caves (D-H39), 0 = off
    float caveGlimmer_ = 1.0f; // faint light of the water in caves (D-H14), 0 = off
    static constexpr float LENS_DRY = 9.0f; // s after surfacing until the last drop is gone
    struct LensWater { // drops on the lens after surfacing (D-R38)
        float age = -1.0f, much = 1.0f, dived = 0.0f, strength = 1.0f, last = 0.0f; // last: how long the last dive was (s)
        dvec3 eye{1e18};
        int seed = 0, times = 0;
        bool hold = false;
        // Rain and spray (D-R39)
        float wet = 0.0f, rainStrength = 1.0f, open = 0.0f, rain = 0.0f, spray = 0.0f, surf = 0.0f, fall = 1e9f, forced = -1.0f;
        int probe = 1000; // frames since the last look for a roof
    } lens_;
    float waterSpecks_ = 0.35f; // drifting specks under water (D-R20): share of 0.5 m cells, in clear lakes less
    TreeWind treeWind_; // after generator_: its job reads it (D-R18)
    std::unique_ptr<JobSystem> jobs_;
    std::unique_ptr<Window> window_;
    VulkanContext vk_;
    GpuWorld gpuWorld_;
    Renderer renderer_;
    std::unique_ptr<World> world_;
    std::unique_ptr<PlayerSystem> players_;
    // Player body and camera (D-P1, game/player)
    std::unique_ptr<player::PlayerAvatar> avatar_;
    std::unique_ptr<player::PlayerCamera> camera_;
    player::CameraView view_; // camera of the current frame (uniforms, inspector)
    void initPlayerBody(const nlohmann::json& settings);
    bool forceCrouch_ = false; // player.crouch (scripts)
    // Held items (D-P2, game/player/PlayerGame.cpp)
    player::ItemLibrary items_;
    std::unordered_map<std::string, int> itemModels_;      // item id -> renderer model
    std::unordered_map<MaterialId, int> blockModels_;      // build material -> small block model for the left hand
    std::string rightHandItem_ = "pickaxe";                // player.rightHand ("" = empty)
    bool leftHandBlock_ = true;                            // player.leftHandBlock: the build material in the left hand
    void updateHeldItems();
    // Usable objects and key bindings (D-P3, game/player/PlayerGame.cpp)
    player::InteractionSystem interaction_;
    player::InputMap inputMap_;
    // Keys, mouse and gamepad -> actions of the player entity (D-P7, D28): every player system reads those
    std::unique_ptr<player::Gamepad> gamepad_;
    bool usingGamepad_ = false; // prompts show gamepad buttons
    std::array<float, player::ACTION_COUNT> heldByScript_{}; // scripts: `hold <action> <s>` (seconds left)
    void updatePlayerActions(const Input& in, float dt);
    std::string promptKey(const std::string& action) const;
    void updateInteraction(float dt);
    void drawInteractionUi(float dt);
    void appendPlayerInstances(std::vector<VoxelInstance>& out); // body, held items, test props
    // Inventory and choice menu (D-P4)
    player::ChoiceMenu menu_;
    bool inventoryOpen_ = false;
    bool playerUiOpen() const { return menu_.isOpen() || inventoryOpen_; }
    void closePlayerUi();
    void drawInventory();
    // Portal shrines (D-P5, game/player/ShrineGame.cpp)
    player::ShrineNetwork shrines_;
    struct PortalTransit {
        int phase = 0; // 0 none, 1 fade out, 2 moved: wait for the target, 3 fade in
        float t = 0.0f;
        std::string from, to;
        GroundJobs::Ref<Landing> landing; // the land at the target being worked out (D-G61)
    } transit_;
    // Places of far shrines on land (D-G39) are worked out in jobs: the first look at a place takes seconds.
    std::unordered_map<std::string, std::shared_future<std::optional<player::ShrineSite>>> shrineLookups_;
    std::optional<player::ShrineSite> lookUpShrine(const std::string& name); // nullopt while the job runs
    void initShrines();
    void placeTestShrines();
    void updateShrines(float dt);
    void openShrineMenu(const std::string& name);
    bool travelTo(const std::string& from, const std::string& to);
    float transitVeil() const; // 0..1, covers the picture while travelling
    void drawShrineUi();
    void appendShrineInstances(std::vector<VoxelInstance>& out);
    const player::ShrineNetwork::Shrine* nearestShrine(dvec3 p, double radius) const;
    // View through the nearest open portal and the warp of the journey (D-R24, game/PortalView.cpp)
    struct PortalView {
        std::string from, to;                  // shrine whose opening shows its target
        player::ShrineSite target;             // of `to`
        std::optional<player::ShrineSite> test; // any place instead (console: portal x y z)
        std::shared_ptr<const FarView> land;   // of `to`
        std::unique_ptr<PortalScene> scene;    // the place as voxels (D-R26)
        std::shared_ptr<const FarView> shown;  // the land `scene` was made for
        bool voxels = true;                    // off: only the height field
        std::future<std::shared_ptr<const FarView>> pending;
        std::string pendingFor;
        std::unordered_map<std::string, std::string> choice; // last journey from each shrine
        float open = 0.0f;                     // 0 closed .. 1 clear view
        bool enabled = true;
        bool sunken = false;                   // `from` stands under water: no draught there
        float cold = 1.0f;                     // rime and flakes at portals into the frost (D-R25), 0 = off
        float warpTest = -1.0f;                // >= 0: warp of the journey held at this strength (tests)
    } portalView_;
    void updatePortalView(const dvec3& eye, float dt);
    void writePortal(FrameUniforms& u, i64vec3 origin) const;
    // Mining and building in survival mode, hotbar (D-P6, game/player/MiningGame.cpp)
    player::MiningRules mining_;
    std::string playerMode_ = "auto"; // player.mode: auto | survival | creative
    int hotbar_ = 0;                  // selected hotbar slot (inventory slots 0–8)
    std::string survivalBlock_;       // item id of the material in the left hand ("block_<group>")
    float digProgress_ = 0.0f;        // 0..1 of the current bite
    i64vec3 digVoxel_{0};
    double lastMineTime_ = 0.0;
    float simDig_ = 0.0f;             // scripts: seconds the dig button stays held (mine)
    int simPlace_ = 0;                // scripts: pending builds (place)
    void initMining();
    bool survivalMode() const;
    void selectHotbar(int index);
    MaterialId heldBuildMaterial() const; // AIR = nothing in the left hand
    float editCursorRadius() const;       // voxels
    void updateSurvivalEditing();
    void drawHotbar();
    // Skills by doing (D-P8, game/player/SkillsGame.cpp)
    player::SkillBook skills_;
    dvec3 lastSkillPos_{0};
    void initSkills();
    void awardSkill(int skill, float amount);
    void gainMiningXp(const std::vector<int>& yield);
    void gainBuildXp(int voxels);
    void applySkillBonuses(); // after PlayerSystem::control
    void trackMovementXp();   // after the physics step
    void drawSkills();        // in the inventory window
    // Climbing walls and ladders (D-P9, game/player/ClimbGame.cpp)
    player::ClimbRules climbRules_;
    void initClimbing();
    void updateClimbing(float dt); // after control, before the physics step
    void drawClimbing();           // stamina bar
    // Real survival: health, death and waking up, clothing, campfires (D-P10, game/player/SurvivalGame.cpp)
    player::SurvivalRules survival_;
    bool survivalHarm_ = true;     // survival.harm: weather, water, falls and lava harm (only in survival)
    dvec3 spawnPos_{0};            // waking up without a fire
    bool suppliesPlaced_ = false;  // the chest with warm clothes at the start
    MaterialId emberMat_ = AIR, ashMat_ = AIR;
    double survivalClock_ = 0.0;
    u32 nextFireId_ = 1;
    BarometerRules barometerRules_; // D-W53
    u32 nextBarometerId_ = 1;
    void initSurvival();
    void applySurvivalEffects();   // after the skill bonuses: slower when freezing or overheated
    void updateSurvival(float dt); // after the physics step: harm, death, fires
    void addSurvivalSurroundings(BodyClimate::Surroundings& s) const; // clothing and fires for the body climate
    float survivalStaminaFactor() const;
    float survivalHandFactor() const;
    bool survivalDying() const;
    void dieNow(player::Harm cause);
    void updateDying(float dt);
    void updateFires(float dt);
    std::optional<dvec3> groundAhead(double meters) const; // where something is built: solid ground before the player (voxels)
    void clearPlants(dvec3 base, double radius, double height); // m; grass and flowers there go
    // Weather glass (D-W53), BarometerGame.cpp
    void initBarometer();
    bool canBuildBarometer() const;
    std::string barometerCost(bool have) const;
    bool buildBarometer();
    void readBarometer(entt::entity self);
    void removeBarometer(entt::entity self);
    void drawBarometerCrafting();
    void appendBarometers(std::vector<VoxelInstance>& out);
    bool buildCampfire();
    void useCampfire(entt::entity fire);
    void setFireEmbers(const player::Campfire& f, bool lit);
    void placeSupplies();
    bool wearItem(int inventorySlot);
    bool takeOff(int slot);
    void updateOutfit();
    void drawSurvival();           // health, breath, how the body feels, red edge, veil when dying
    void drawClothing();           // in the inventory window
    void appendSurvivalInstances(std::vector<VoxelInstance>& out);
    player::Usable containerUsable(const player::Container& box); // chests and belongings (PlayerGame.cpp)
    void openContainer(entt::entity self);
    std::unique_ptr<MapView> map_;
    std::unique_ptr<UserSettings> userSettings_; // personal settings, interactive runs only (D-T8)
    double userSettingsTimer_ = 0.0;
    void storeUserSettings();
    std::unique_ptr<Console> console_;
    ProfilerView profiler_;
    Inspector inspector_;
    std::unique_ptr<StructureBrowser> structureBrowser_; // D-T10
    InspectorContext inspectorContext() const;
    ProfilerContext profilerContext() const { return {jobs_.get(), world_.get(), &gpuWorld_, &renderer_}; }
    std::unique_ptr<AssetWatcher> watcher_;
    bool autoReload_ = true;
    float timeSpeed_ = 1.0f; // in-game hours per real minute while time runs
    float seasonOverride_ = -1.0f; // renderer.season: fixed year phase for the colors (D-R11), < 0 = calendar
    float phenologyMode_ = 1.0f; // renderer.phenology (D-R13): 0 off, 1 with the calendar, 2 also in scripts/screenshots
    int fallCountdown_ = 0;  // frames until the waterfalls near the camera are listed again (D-R10)
    float animTime_ = -1.0f; // shader animation time (clouds); < 0: real time. Fixed in automated runs
    bool quit_ = false;

    std::unique_ptr<DevStore> dev_;
    nlohmann::json scene_;          // loaded --scene file
    nlohmann::json sceneSettings_;  // scene "settings": merge patch over settings.json
    std::filesystem::path sceneOut_;
    bool scripted_ = false;         // --script / --scene: no mouse capture, quit at the end
    int settleFrames_ = 0;
    double lastFrameMs_ = 0;
    struct Playback {
        std::string name;
        CameraPath path;
        double seconds = 10;
        double elapsed = 0;
        bool loading = true;
        std::filesystem::path benchOut; // empty: no benchmark
        BenchRecorder bench;
        std::vector<JobSystem::CategoryStats> jobsAtStart;
        u64 chunksAtStart = 0;
    };
    std::optional<Playback> playback_;

    entt::registry registry_;
    entt::entity player_ = entt::null;

    // --- Creatures (game/creatures, docs/CREATURES.md) ---
    std::unique_ptr<creatures::CreatureSystem> creatures_;
    bool creatureOverlay_ = false; // ImGui voxel splats (fallback/debug; the renderer draws creatures as instances)
    std::vector<VoxelInstance> creatureInstances_;
    void initCreatures();                                 // CreatureCommands.cpp
    void registerCreatureCommands();                      // CreatureCommands.cpp
    creatures::CreatureContext creatureContext(float dt, double time) const; // CreatureCommands.cpp
    void drawCreatures(const dvec3& eye, const vec3& fwd); // CreatureOverlay.cpp

    // Editing
    float brushRadius_ = 4.0f; // voxels
    std::vector<MaterialId> buildMaterials_;
    int buildIndex_ = 0;
    std::optional<RayHit> target_;
    double editCooldown_ = 0.0;

    std::vector<PointOfInterest> pois_;
    double poiRefresh_ = 0.0;
    dvec3 poiAt_{1e30};
    bool poisWide_ = false; // the full circle around the present place is known
    bool poiFresh_ = false; // the query under way is the small first one
    GroundJobs::Ref<std::vector<PointOfInterest>> poiQuery_;

    // Jumps (Journey.cpp, D-G61).
    std::unique_ptr<GroundJobs> ground_;
    struct Jump {
        GroundJobs::Ref<Landing> landing; // null = none under way
        std::function<void()> then;       // after arriving
        float waited = 0.0f;
    } jump_;
    int jumpMode_ = -1;        // teleport.background: 1 = go on until the place is known, 0 = wait, -1 = by the kind of session
    bool interactive_ = false; // a person plays: no script, no automated pictures
};

} // namespace game
