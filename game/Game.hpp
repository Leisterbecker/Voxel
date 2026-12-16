#pragma once
#include "MapView.hpp"
#include "Player.hpp"
#include "core/JobSystem.hpp"
#include "platform/Window.hpp"
#include "render/GpuWorld.hpp"
#include "render/Sky.hpp"
#include "render/Renderer.hpp"
#include "render/VulkanContext.hpp"
#include "world/Atmosphere.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/World.hpp"
#include "world/WorldGenerator.hpp"
#include "world/WorldMap.hpp"

#include <entt/entt.hpp>

#include <filesystem>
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
    bool showMap = false;                // open the in-game map at start
    bool findCaves = false;              // with --map: also list cave spots
    std::filesystem::path catalog;       // render every structure variant to <dir>/<id>.bmp and exit
    std::string catalogFilter;           // with --catalog: comma-separated structure ids (empty = all)
    std::optional<dvec3> move;           // automated: after loading, fly with this velocity (m/s) ...
    int moveFrames = 90;                 // ... for this many frames of 1/30 s, then capture without waiting
    bool walk = false;                   // --move by holding W (Shift above 5 m/s) with real player physics
    bool moveRealtime = false;           // --move by the real frame time instead of fixed 1/30 s steps
    int captureEvery = 0;                // with --move: also save a frame every n frames (<screenshot>_NNNN.bmp)
    u32 featuresOff = 0;                 // --features-off shadows,ao,indirect,water,temporal,exposure (profiling)
    double streamTest = 0.0;             // > 0: headless streaming test for this many seconds (see StreamTest.hpp)
    bool mapVerify = false;              // with --map: compare the cave section with generated chunks
    std::filesystem::path settingsOverride; // JSON merge-patch applied on top of assets/settings.json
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
    FrameUniforms buildUniforms(const dvec3& eye, const vec3& fwd, float time);
    void teleport(dvec3 voxelPos, double liftMeters = 2.0);
    void setMapOpen(bool open);
    void drawWeatherUi();
    void updateFogBase(const dvec3& eye, float dt);
    VolumetricSettings volumetricSettings() const;

    LaunchOptions options_;
    float voxelSize_ = 0.1f;
    float fovDeg_ = 75.0f;
    float hour_ = 9.5f;
    bool timeRuns_ = false;
    bool showUi_ = true;
    u32 features_ = FEATURE_SHADOWS | FEATURE_AO | FEATURE_SKY_OCCLUSION | FEATURE_WATER | FEATURE_TEMPORAL | FEATURE_AUTO_EXPOSURE;
    float sunSoftnessDeg_ = 1.5f;   // angular radius used for soft sun shadows
    float indirectStrength_ = 1.6f; // scales the indirect (sky + bounce) light
    float historyFrames_ = 32.0f;   // max frames averaged by the temporal accumulation
    int accumulateFrames_ = 48;
    vec4 exposureParams_{0.3f, 0.65f, 0.5f, 3.5f}; // reference luminance, adaptation strength, min, max     // automated screenshots: frames to accumulate before capture
    int debugView_ = 0;
    bool lanternAuto_ = true;
    bool taa_ = true;        // temporal anti-aliasing (also cross-fades the LOD band)
    float lodBand_ = 0.25f;  // dithered LOD transition band, fraction of the region radius
    bool lodRegions_ = true; // switch LOD levels at ellipsoids around the camera instead of at the box faces

    // Weather and sky (assets/weather.json, assets/atmosphere.json).
    WeatherController weather_;
    Sky sky_;
    int volumetricQuality_ = 2;         // 0 off, 1-3: 4 / 8 / 16 samples per view ray
    float volumetricRange_ = 96.0f;     // meters covered by the volumetric samples
    float fogBase_ = 0.0f;              // valley floor around the camera (world m), ground fog sits on it
    float fogBaseTarget_ = 0.0f;
    float fogBaseTimer_ = 0.0f;
    bool fogBaseValid_ = false;

    MaterialRegistry materials_;
    StructureLibrary structures_;
    std::unique_ptr<WorldGenerator> generator_;
    std::unique_ptr<JobSystem> jobs_;
    std::unique_ptr<Window> window_;
    VulkanContext vk_;
    GpuWorld gpuWorld_;
    Renderer renderer_;
    std::unique_ptr<World> world_;
    std::unique_ptr<PlayerSystem> players_;
    std::unique_ptr<MapView> map_;

    entt::registry registry_;
    entt::entity player_ = entt::null;

    // Editing
    float brushRadius_ = 4.0f; // voxels
    std::vector<MaterialId> buildMaterials_;
    int buildIndex_ = 0;
    std::optional<RayHit> target_;
    double editCooldown_ = 0.0;

    std::vector<PointOfInterest> pois_;
    double poiRefresh_ = 0.0;
};

} // namespace game
