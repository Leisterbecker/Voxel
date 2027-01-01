#pragma once
// Frame loop: uploads world changes, then compute passes (optionally at reduced resolution):
//   sky_*.comp     - atmosphere LUTs (transmittance, sky view) for the current weather and sun
//   raymarch.comp  - primary rays + sun light sample per pixel into a lighting G-buffer
//   indirect.comp  - one indirect ray per 2x2 block (half resolution)
//   temporal.comp  - reprojects and accumulates the light over frames (ping-pong history)
//   volumetric.comp - shadowed haze / fog in-scattering near the camera (half resolution, accumulated)
//   exposure.comp  - eye adaptation
//   composite.comp - light * albedo + direct radiance, fog, tone mapping
//   taa.comp       - temporal anti-aliasing (jittered primary rays) into the output image
// The result is blitted to the swapchain and the Dear ImGui overlay is drawn on top.
#include "render/TreeWind.hpp"
#include "render/GpuWorld.hpp"
#include "render/Sky.hpp"
#include "render/VoxelInstances.hpp"
#include "render/VulkanContext.hpp"
#include "world/FarField.hpp"
#include "world/FarView.hpp"
#include "world/RiverFlow.hpp"
#include "world/SandPlumes.hpp"
#include "world/Surf.hpp"

#include <array>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

struct SDL_Window;

namespace vox {

class VoxelModel;

inline constexpr int MAX_BUBBLE_COLUMNS = 16; // must match common.glsl (D-R23)

// Must match `Frame` in shaders/common.glsl (std140).
struct LevelUniform {
    ivec4 gridMinRel; // xyz: min chunk relative to the render origin (this level's chunks), w: committed
    ivec4 slotOffset; // xyz: toroidal slot of the box's min chunk (gridMin mod grid), w: top of content (chunk y,
                      //    relative to the render origin; only air at and above it)
};
struct FrameUniforms {
    vec4 camPos;     // xyz: camera relative to render origin (level-0 voxels), w: voxel size (m)
    vec4 camForward; // w: tan(fovY / 2)
    vec4 camRight;   // w: aspect ratio
    vec4 camUp;      // w: time (s)
    vec4 sunDir;     // xyz: direction towards the main light (sun, or the moon at night), w: its intensity
    vec4 sunColor;   // rgb: its color after the atmosphere, w: ambient strength
    vec4 skyZenith;  // unused (sky and fog come from AtmosphereUniforms)
    vec4 skyHorizon; // rgb: unused, w: exposure
    ivec4 grid;      // xyz: chunks per level, w: level count
    ivec4 origin;    // xyz: render origin (low 32 bits, level-0 voxels), w: frame index
    uvec4 flags;     // x: feature bits, y: debug view, z/w: render size
    vec4 cursor;     // xyz: brush center (relative, level-0 voxels), w: brush radius (0 = off)
    vec4 lantern;    // rgb: color * intensity, w: range (voxels)
    // Filled by the Renderer: previous frame's camera for reprojection.
    vec4 prevCamPos;  // xyz: relative to the current render origin, w: 0 = no history, else how many frames of
                      // light may be averaged at most (1 = the old light is worthless, D-R22)
    vec4 prevForward; // w: tan(fovY / 2)
    vec4 prevRight;   // w: aspect ratio
    vec4 prevUp;
    vec4 lighting;    // x: sun angular radius (rad), y: indirect light strength, z: max history frames,
                      // w: frame time in s (filled by the Renderer)
    ivec4 temporal;   // xyz: previous render origin minus current (filled by the Renderer), w: buffer index
    vec4 exposureParams; // x: reference luminance, y: adaptation strength (0..1), z/w: min/max exposure
    vec4 lod;            // x: level-0 region radius around the camera (voxels, doubles per level),
                         // y: horizontal / vertical radius, z: 1 = switch levels at these regions (else at boxes),
                         // w: dithered transition band (fraction of the radius)
    vec4 taa;            // xy: sub-pixel jitter (filled by the Renderer), z: 1 = TAA on, w: weight of the new frame
    ivec4 misc;          // x: brick pool shift (filled by the Renderer)
    LevelUniform levels[MAX_LEVELS];
    vec4 lights;         // emissive lights sampled directly (filled by the Renderer, D-R2): x: count, y: weight
                         // threshold relative to the adapted scene luminance (lower: indirect ray only), z: 1 = also at
                         // the bounce point (D-R9), w: unused
    vec4 instances;      // dynamic voxel instances (filled by the Renderer, D-R3): x: count, y: groups, zw: unused
    vec4 sway;           // plants in the wind (filled by the Renderer, D-R4): x: strength (0 = off), y: range
                         // (level-0 voxels), z: lean per m/s, w: flutter per m/s
    vec4 swayTime;       // x: animation time of the plants (s)
    vec4 snowRelief;     // snow as a height field (filled by the Renderer, D-R6): x: snow material, y: 1 = on,
                         // z: fade-out width at the window border (level-0 columns), w: shadow range
                         // of the snow relief (level-0 units, 0 = off, D-R7)
    vec4 waterFx;        // water in motion (filled by the Renderer, D-R10): x: fall speed of the curtain streaks (m/s),
                         // y: foam flicker rate (1/s), z: mist density at a fall's foot (1/m), w: waterfalls listed
    vec4 falls[8];       // nearest waterfalls: xyz lip (relative level-0 units, top of the falling water), w: drop
    vec4 fallDirs[8];    // xy: flow direction, z: width (level-0 units), w: unused
    vec4 season;         // colors over the year (filled by the Renderer, D-R11): x: year phase (0 = midwinter),
                         // y: materials with keys in the season buffer (binding 31), z: 1 = some deciduous leaves are
                         // thinned out at this phase (leaf fall, D-R12), w: 1 = deciduous materials take their phase
                         // from the phenology per altitude in the atmosphere block (D-R13)
    vec4 litter;         // leaf litter (filled by the Renderer, D-R15): x: strength (0 = off), y: canopy map texel (m),
                         // z: leaf size (m), w: litter depth (m) for full cover
    vec4 grass;          // thin blades (filled by the Renderer, D-R17): x: range (level-0 units, 0 = off), y: share of
                         // light rays a grass voxel lets through, zw: drift of the wave pattern since the last frame (m)
    vec4 grassDrift;     // drift of its broad (xy) and small (zw) waves relative to the render origin (m, wrapped)
    vec4 trees;          // swaying trees (filled by the Renderer, D-R18): xy: corner of the tree map (level-0 units, x/z),
                         // z: its texel (level-0 units, 0 = off), w: highest tree top (relative)
    vec4 treeFlutter;    // xy: render origin mod 64 m (m), z: flutter of the foliage (level-0 units)
    vec4 water;          // water as a medium (D-R19): x: surface above the camera (relative), y: 1 = camera under water, 0.5 = close to
                         // the surface: per pixel (divingAt),
                         // z: daylight reaching the water here (0 in caves), w: shafts of light (0 = off)
    vec4 waterAbsorb;    // light absorbed per meter; w: strength of the caustics (D-R20)
    vec4 waterScatter;   // light scattered per meter; w: share of cells with a drifting speck (D-R20)
    vec4 bubbleInfo;     // D-R23: x: columns of bubbles listed, y: MAT_FREEZES / MAT_FLOWS flags of the water above the
                         // camera, z: share of the daylight that comes through its ice and snow (1 = open water)
    vec4 bubbles[3 * MAX_BUBBLE_COLUMNS]; // per column: xyz foot (relative), w height to the surface (m) | first and last
                         // emission (s), bubbles per second and lane, spread (m) | radius (m), rise (m/s), seed, kind (0 steady, 1 chains, 2 white water, 3 gas + share of its white skin)
    vec4 portalInfo;     // active portal (D-R24): x: 0 = none, 1 = only a veil of light, 2 = view of its target, 3 = the same in a cave, y: how far it is
                         // open 0..1, z: 1 = round arch on top, w: strength of the warp while travelling 0..1
    vec4 portalPos;      // xyz: middle of the opening (relative), w: cold air coming through 0..1 (D-R25)
    vec4 portalAxis;     // xy: horizontal direction (x/z) its front faces, zw: half width and height (level-0 units)
    vec4 portalMap;      // xy: cos, sin of the turn into the target's directions, z: middle of the opening above the ground
                         // there (m), w: snow line above that ground (m)
    vec4 portalGrid;     // corners of the fine (xy) and coarse (zw) height field relative to the target (m)
    ivec4 portalOrigin;  // place behind the portal as voxels (PortalScene, D-R26): xyz: its origin (low 32 bits, level-0
                         // voxels), w: its first slot in the grid buffer (0 = none)
    ivec4 portalBox[6];  // xyz: min chunk of its box per level, relative to that origin
    vec4 portalPlace;    // xyz: ground at the target portal relative to that origin (level-0 voxels)
    vec4 chasm;          // chasm near the camera (chasm.glsl, D-H11): xyz: centre of its rim relative to the camera (m),
                         // w: radius (m, 0 = none)
    vec4 chasmAir;       // x: density of the wisps in it (1/m), y: its depth (m)
    vec4 farInfo{0.0f};  // land beyond the voxels (D-R27): x: 1 = drawn, y: its highest point (m above world zero), z: mirror image in water (D-R28), w: 1 = it shades the voxels (D-R30)
    vec4 farRings[FarField::RINGS]; // xy: corner relative to the render origin (m), z: spacing (m), w: 1 = there
    vec4 waveInfo{0.0f};       // wind on open water (D-W40, waves.glsl): xy: point (0, 0) of the fetch map relative to the render origin (m), z: points per m, w: strength (0 = calm)
    vec4 waveLook{0.0f};       // x: strength of the foam, yz: wind of the first and of the most whitecaps (m/s)
    uvec4 waveFetch[256];     // 64 x 64 points, one byte each (Waves::packed)
    vec4 seaIce{-1.0f, 0.0f, 0.0f, 0.1f};     // ice on the sea (D-W45, seaice.glsl): x: thickness (m) at the render origin (< 0: none yet), yz: change per m, w: carries from (m)
    vec4 seaIceOpen{0.0f, 0.0f, 0.0f, 1500.0f}; // x: open water between the floes 0..1 there, yz: change per m, w: size of the largest floes (voxels)
    vec4 seaIceLook{0.0f};                    // x: sea level (m), y: 1 = any ice in sight, z: melt ponds 0..1, w: slack (m), far voxels are coarse and the tide is not
    vec4 avalancheInfo{0.0f};     // avalanche (D-W50, avalanche.glsl): x: nodes of its path (0 = none), y: s since the slide began (< 0: only cracked), z: how much of its track is left 0..1, w: m the front has come
    vec4 avalancheLook{0.0f};     // x: s in which the powder thins out, y: density of the cloud (0 = none), z: length of the path (m), w: s from the crack to the slide
    vec4 avalancheMarkBox{0.0f};  // xz corners around the track (m from the render origin)
    vec4 avalancheBoxMin{0.0f};   // xyz: corner around the cloud (m from the render origin), w: first node with a cloud
    vec4 avalancheBoxMax{0.0f};   // likewise, w: last node
    vec4 avalancheNodes[32]{};  // xyz: ground (m from the render origin), w: half the width (m)
    vec4 avalancheRun[32]{};    // x: m from the start, y: s after the slide began, z: m/s, w of the first: m of snow heaped up at the end
    vec4 treeSnow{0.0f};   // snow on branches (D-W49, treesnow.glsl): x: load 0..1, y: load above the snow line, z: share of the places that let go of some in calm air, w: more in gusts
    vec4 snowDrifts{0.0f}; // snowdrifts (D-W48, snowdrifts.glsl): xy: wind that carried the snow (x, z), length 0..1, z: 1 = the map is in use
    vec4 shaft{0.0f};          // blue hole near the camera (water.glsl, D-R34): xz: its middle, y: its rim (relative level-0 units), w: radius (m, 0 = none)
    vec4 shaftLook{0.0f};      // x: how much its walls take of the daylight 0..1, yzw: glow around bright spots (bloom.comp, D-R37): strength, threshold, share handed on to the next wider level
    ivec4 glowMin{0};       // light in the air of caves (D-H39, caveair.glsl): xyz: lowest cell of its window (absolute)
    ivec4 glowPrev{0};      // the same in the last frame, w: 1 = there was one
    vec4 glowInfo{0.0f};     // x: edge of a cell (voxels, 0 = off), y: share walls throw back, z: loss per cell, w: strength
    vec4 caveAir{0.0f};      // rgb: tint of the haze in the cave, w: its density (1/m)
    vec4 caveAirLook{0.0f};  // x: share in banks, y: their drift (m), z: their size (m), w: limit of the light
};

// One emissive box for direct light sampling (binding 22). Must match `EmissiveLight` in shaders/trace.glsl.
struct GpuLight {
    vec4 min; // xyz: box min relative to the render origin (level-0 voxels), w: material id
    vec4 max; // xyz: box max (exclusive), w: luminance of the emission (selection weight)
};

enum RenderFeatures : u32 {
    FEATURE_SHADOWS = 1u << 0,
    FEATURE_AO = 1u << 1,
    FEATURE_SKY_OCCLUSION = 1u << 2,
    FEATURE_LANTERN = 1u << 3,
    FEATURE_WATER = 1u << 4,
    FEATURE_TEMPORAL = 1u << 5,
    FEATURE_AUTO_EXPOSURE = 1u << 6,
    FEATURE_WEATHER = 1u << 7, // wet / snowy surfaces, rain and snow particles (shaders/weather.glsl)
};

struct RenderSettings {
    float renderScale = 1.0f;
    bool vsync = true;
    bool validation = false;
};

class Renderer {
public:
    void init(VulkanContext& vk, SDL_Window* window, GpuWorld& world, const RenderSettings& settings);
    void shutdown();

    // Renders and presents one frame. ImGui::Render() must have been called before. `makeUniforms` runs after
    // this frame's world uploads were staged, so it can use GpuWorld::gridBox() for the level boxes.
    void render(const std::function<FrameUniforms()>& makeUniforms);
    // Weather and sky for the next rendered frame (see render/Sky.hpp).
    void setAtmosphere(const AtmosphereUniforms& a) { atmosphere_ = a; }
    void requestResize() { resizeRequested_ = true; }
    void setRenderScale(float scale);
    float renderScale() const { return settings_.renderScale; }
    void setVsync(bool vsync);
    bool vsync() const { return settings_.vsync; }
    // Direct sampling of emissive voxels (lamps, crystals, lava) near the camera (D-R2). Off: their light only
    // arrives through the indirect ray, as before (noisy for small sources).
    static constexpr int MAX_LIGHTS = 32; // emissive boxes per frame (largest contribution at the camera)
    bool lightSampling = true;
    bool lightBounce = true; // also sample the lights at the indirect ray's hit (second bounce, D-R9)
    // A light whose selection weight at a point (about 7x its contribution) is below this times the adapted scene
    // luminance is left to the indirect ray there (no shadow ray; lamps in daylight).
    float lightThreshold = 0.1f;
    int lightCount() const { return lightCount_; }

    // Dynamic voxel instances (render/VoxelInstances.hpp, D-R3). Models stay registered for the Renderer's life;
    // registering after init re-uploads the model buffer at the next frame (waits for the GPU once).
    static constexpr int MAX_INSTANCES = 1024;      // must match shaders/instances.glsl
    static constexpr int MAX_INSTANCE_MODELS = 1024; // must match shaders/instances.glsl
    static constexpr int MAX_MODEL_SIZE = 64; // voxels per axis
    u32 registerVoxelModel(const VoxelModel& model);
    // Room for models that change during the game (D-W59), without waiting for the GPU: `slots` ids from the returned one on.
    // setReservedModels fills them from the first; false: no room, or the last ones are still on their way (try again). Several
    // such banks change independently; `bank` is the id reserveVoxelModels returned.
    u32 reserveVoxelModels(u32 slots, size_t words);
    bool setReservedModels(u32 bank, std::span<const PackedModel> models);
    // Instances drawn from the next frame on (kept until replaced). At most MAX_INSTANCES, nearest first.
    void setInstances(std::span<const VoxelInstance> instances) { instances_.assign(instances.begin(), instances.end()); }
    // Optional: called at the start of every frame with the frame time (s) to fill the instance list (demo/tests).
    std::function<void(double time, std::vector<VoxelInstance>& out)> instanceProvider;
    int instanceCount() const { return instanceCount_; }

    // Plants bending in the wind (D-R4): strength (0 = off), range in meters, lean and flutter (bend per m/s of
    // wind and m^2 of height above the plant's base, in meters).
    float windSway = 1.0f, windSwayRange = 40.0f, windSwayLean = 0.05f, windSwayFlutter = 0.03f;
    // Thin grass blades (D-R17): m around the camera (0 = whole voxels everywhere), share of the light a grass voxel
    // lets through there.
    float grassBlades = 18.0f, grassLight = 0.65f;
    float windSwayStep = 0.0f; // s added to a fixed windSwayTime every frame (recordings of the motion)
    float windSwayTime = -1.0f; // >= 0: fixed animation time (scripts, recordings), else the frame time
    // Snow as a height field over the voxel tops (D-R6, shaders/snow.glsl): 0 = off (snow only shaded).
    float snowRelief = 1.0f, snowReliefFade = 64.0f;
    vec4 snowDrift{0.0f};       // snowdrifts (D-W48): xy: wind that carried the snow, z: 1 = on
    float snowShadowRange = 4.0f; // m the sun shadow rays test against the snow relief (D-R7), 0 = off
    // Water in motion (D-R10, shaders/waterfx.glsl): curtain streaks, foam, mist at the foot of waterfalls.
    float fallSpeed = 4.0f, foamRate = 3.0f, mistDensity = 0.35f;
    bool farShadows = true;   // mountains beyond the voxels shade the land around the observer (D-R30)
    float waterMirror = 1.0f; // open water mirrors the land, not only the sky (D-R28), 0 = off
    float caustics = 1.0f; // sunlight focused by the waves on what lies under water (D-R20), 0 = off
    struct Waterfall {
        dvec3 lip;   // absolute level-0 voxels (top of the falling water)
        float drop;  // level-0 voxels
        float width; // level-0 voxels
        vec2 dir;    // flow direction
    };
    // Animation time of plants and water the next frame uses (fixed in scripts and recordings), given the frame time.
    float swayClock(float time) const { return windSwayTime >= 0.0f ? windSwayTime + windSwayStep : time; }
    std::span<const Waterfall> waterfalls() const { return waterfalls_; }
    // The land seen through the active portal (D-R24); null = none. The uniforms U.portal* come with the frame.
    // Land beyond the voxels (D-R27); a new ring is copied to the GPU within the next frames, one per frame.
    void setFarField(const std::array<std::shared_ptr<const FarRing>, FarField::RINGS>& rings) { farWanted_ = rings; }
    bool farFieldUploaded() const { return farShown_ == farWanted_; }
    void setPortalView(std::shared_ptr<const FarView> view);
    static constexpr int MAX_FALLS = 8; // must match FrameUniforms.falls
    void setWaterfalls(std::vector<Waterfall> falls) { waterfalls_ = std::move(falls); }
    // Colors over the year (D-R11): year phase 0..1 (0 = midwinter), set by the game each frame.
    float yearPhase = 0.5f;
    float leafLight = 1.0f; // light through foliage (D-R36), 0 = leaves are opaque
    // Glow around very bright spots (D-R37, shaders/bloom.comp): strength (0 = off), the light from which on a pixel glows
    // (1 = about white paper in the sun), share of the light each wider ring gets compared with the next narrower one.
    float bloom = 0.4f, bloomThreshold = 1.3f, bloomSpread = 0.8f;
    bool leafFall = true; // deciduous leaves thin out outside their foliage window (D-R12)
    bool phenologyPhase = false; // deciduous materials take their phase from the phenology per altitude (D-R13)
    // Leaf litter under deciduous crowns (D-R15, shaders/litter.glsl): strength (0 = off), size of a leaf (m), depth
    // (m) of a full cover. Only with the phenology per place (phenologyPhase), which says how much lies.
    float leafLitter = 1.0f, leafLitterSize = 0.05f, leafLitterDepth = 0.015f;
    static constexpr size_t MAX_SEASON_MATERIALS = 16384;
    void setMaterialSeasons(std::vector<GpuSeason> seasons) {
        seasons_ = std::move(seasons);
        seasonsDirty_ = true;
    }
    uint32_t snowMaterial = 0; // material id of "snow" (set by the game after loading the materials)
    int voxelModelCount() const { return static_cast<int>(modelInfos_.size()); }
    ivec3 voxelModelSize(u32 model) const { return ivec3(modelInfos_.at(model).info); }
    // The world's GPU buffers were recreated (asset reload): rebind them. The GPU must be idle.
    void rebindWorld() { writeDescriptors(); }
    VkExtent2D renderExtent() const { return target_.extent; }
    VkExtent2D swapchainExtent() const { return swapExtent_; }
    u32 frameIndex() const { return frameCounter_; }
    // Saves the next rendered frame as BMP (used for automated screenshots). With `withUi` the final
    // swapchain image including the ImGui overlay is saved instead of the HDR scene.
    void requestScreenshot(const std::filesystem::path& path, bool withUi = false) {
        screenshotPath_ = path;
        screenshotUi_ = withUi && swapchainReadable_;
    }
    VkFormat swapchainFormat() const { return swapFormat_; }
    // Called each frame while recording, after the world uploads and before the overlay is drawn.
    // `frameSlot` (0..FRAMES-1) identifies resources the GPU may still use from FRAMES frames ago.
    using UploadHook = std::function<void(VkCommandBuffer cmd, int frameSlot)>;
    int addUploadHook(UploadHook hook) {
        uploadHooks_.emplace_back(++hookCounter_, std::move(hook));
        return hookCounter_;
    }
    void removeUploadHook(int id) {
        std::erase_if(uploadHooks_, [id](const auto& h) { return h.first == id; });
    }
    bool screenshotPending() const { return !screenshotPath_.empty(); }
    double gpuFrameMs() const { return gpuMs_; }
    // Smoothed GPU time per pass (see PASS_NAMES).
    static constexpr int PASS_COUNT = 11;
    static constexpr const char* PASS_NAMES[PASS_COUNT] = {"sky",      "clouds",   "raymarch", "farfield", "indirect",  "temporal",
                                                          "volumetric", "exposure", "composite", "taa", "bloom"};
    static constexpr const char* PASS_LABELS[PASS_COUNT] = {"Himmel",      "Wolken",      "Raymarching", "Fernfeld", "Indirektes Licht",
                                                            "Licht (temporal)", "Volumetrik", "Belichtung",
                                                            "Composite",   "TAA", "Lichtschein"}; // profiler (German UI)
    double passMs(int pass) const { return passMs_[pass]; }
    std::string passTimings() const;
    // Eye adaptation state from the GPU (one frame or so behind).
    float exposure() const;
    float averageLuminance() const;
    TreeWind* treeWind = nullptr; // trees in the wind (D-R18), owned by the game
    const Surf* surf = nullptr;             // breakers (D-R33), owned by the game
    u32 surfWater = 0;                      // material of the sea
    const SandPlumes* sandPlumes = nullptr; // sand on the crests of dunes (D-G52), owned by the game
    const RiverFlow* riverFlow = nullptr;   // current of the rivers (D-W52), owned by the game
    vec4 caveAir{0.0f}, caveAirLook{0.0f}; // haze in caves (D-H39, see FrameUniforms), w of the first 0 = none
    float caveGlow = 24.0f;                 // strength of the light in it
    float caveGlowLimit = 0.3f;             // where it levels off
    int caveGlowSteps = 4;                  // rounds per frame
    bool sandPlumesHidden = false;          // the camera is under ground
    float windSpeed = 0.0f;       // mean wind (m/s), for the flutter of the foliage
    float litShare() const; // share of the view lit by more than the lantern (D-R16), smoothed
    double gpuLastFrameMs() const { return gpuLastMs_; } // all passes of the last measured frame (benchmarks)
    const std::vector<std::pair<const char*, float>>& gpuPasses() const { return gpuPasses_; } // last frame, raw
    const char* deviceName() const { return vk_->properties.deviceName; }

private:
    void createSwapchain();
    void destroySwapchain();
    void createTarget();
    void createLuts();
    void createPipelines();
    void destroyTargets();
    void initImGui();
    void writeDescriptors();
    void saveScreenshot();
    void saveUiScreenshot();

    static constexpr int FRAMES = GpuWorld::FRAMES;
    struct Frame {
        VkCommandPool pool = VK_NULL_HANDLE;
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
        VkSemaphore imageAvailable = VK_NULL_HANDLE;
        Buffer uniforms;
        Buffer atmosphere;
        Buffer trees;  // TreeWind map (D-R18, binding 33)
        Buffer portal; // FarView cells (D-R24, binding 34)
        u32 portalVersion = 0;
        Buffer plumes; // SandPlumes map (D-G52, binding 37)
        std::shared_ptr<const SandPlumes::Map> plumesShown;
        Buffer surf; // Surf map (D-R33, binding 38)
        std::shared_ptr<const Surf::Map> surfShown;
        Buffer rivers; // RiverFlow map (D-W52, binding 39)
        Buffer glow;   // light sources of the cave air (D-H39, binding 42)
        u64 glowVersion = 0;
        i64vec3 glowMin{0};
        std::shared_ptr<const RiverFlow::Map> riversShown;
        Buffer farStaging; // one ring on its way to farBuffer_ (D-R27)
        Buffer lights; // MAX_LIGHTS GpuLight
        Buffer instances; // MAX_INSTANCES VoxelInstanceGpu
        VkDescriptorSet set = VK_NULL_HANDLE;
        VkQueryPool timestamps = VK_NULL_HANDLE;
        bool timestampsValid = false;
    };

    VulkanContext* vk_ = nullptr;
    SDL_Window* window_ = nullptr;
    GpuWorld* world_ = nullptr;
    RenderSettings settings_;

    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    VkFormat swapFormat_ = VK_FORMAT_UNDEFINED;
    VkExtent2D swapExtent_{};
    std::vector<VkImage> swapImages_;
    std::vector<VkImageView> swapViews_;
    std::vector<VkSemaphore> renderFinished_;
    bool resizeRequested_ = false;

    Image target_;
    // Lighting G-buffer (see shaders/common.glsl). gPos_ and history_ are ping-ponged between frames.
    std::array<Image, 2> gPos_{};
    Image gAlbedo_, gDirect_, gLight_;
    std::array<Image, 2> history_{};
    Image gColor_;                        // tone-mapped color before TAA
    Image bloomLevels_;                   // glow (D-R37): half resolution and smaller, side by side
    Image gIndirect_;                     // indirect light, half resolution
    std::array<Image, 2> colorHistory_{}; // TAA history (ping-pong)
    std::array<Image, 2> volume_{};       // volumetric light, half resolution (ping-pong)
    Image transmittanceLut_, skyViewLut_; // atmosphere LUTs (fixed size)
    Image sunShadowMap_;                  // ray-traced shadow map for the volumetric light (persistent)
    Image precipMap_;                     // occluders seen from above: dry / snow-free spots, sheltered rain (D-W5)
    Image interactionMap_;                // plants pushed aside by bodies (D-W8, persistent)
    Image cloudMap_[2];                   // volumetric clouds per direction around the camera (D-W12, ping-pong)
    std::vector<Waterfall> waterfalls_; // nearest first (D-R10)
    Buffer seasonBuffer_;               // GpuSeason per material (D-R11, binding 31)
    std::vector<GpuSeason> seasons_;
    bool seasonsDirty_ = false;
    u32 seasonCount_ = 0;
    std::vector<vec4> foliageWindows_; // distinct foliage windows of the deciduous materials (D-R12)
    Image snowGround_, snowSurface_, snowMax_; // snow height field (D-R6, shaders/snow.glsl)
    float lastSwayTime_ = 0.0f;
    dvec2 grassDrift_{0.0};                    // drift of the grass waves in the last frame (m, D-R17)
    Image snowDriftMap_;                       // share and extra depth of the snow after the wind (D-W48)
    Image canopyMap_;                          // deciduous crowns seen from above, for the leaf litter (D-R15)
    AtmosphereUniforms atmosphere_{};
    bool historyValid_ = false;
    u32 historyIndex_ = 0;
    FrameUniforms prev_{};
    std::shared_ptr<const FarView> portalView_;
    u32 portalVersion_ = 0;
    std::array<std::shared_ptr<const FarRing>, FarField::RINGS> farWanted_, farShown_; // farShown_: in farBuffer_
    Buffer farBuffer_; // binding 35
    Buffer glowBuffer_; // CaveGlow cells (D-H39, binding 41)
    VkPipeline glowPipeline_ = VK_NULL_HANDLE;
    VkPipeline farPipeline_ = VK_NULL_HANDLE;
    vec3 prevSunDir_{0.0f};
    Buffer screenshotBuffer_;
    std::filesystem::path screenshotPath_;
    bool screenshotCopied_ = false;
    bool screenshotUi_ = false;
    bool swapchainReadable_ = false;
    std::vector<std::pair<int, UploadHook>> uploadHooks_;
    int hookCounter_ = 0;
    int screenshotFrame_ = -1;

    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool_ = VK_NULL_HANDLE;
    VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline raymarchPipeline_ = VK_NULL_HANDLE;
    VkPipeline temporalPipeline_ = VK_NULL_HANDLE;
    VkPipeline compositePipeline_ = VK_NULL_HANDLE;
    VkPipeline exposurePipeline_ = VK_NULL_HANDLE;
    VkPipeline taaPipeline_ = VK_NULL_HANDLE;
    VkPipeline bloomPipeline_ = VK_NULL_HANDLE;
    VkPipeline indirectPipeline_ = VK_NULL_HANDLE;
    VkPipeline skyTransmittancePipeline_ = VK_NULL_HANDLE;
    VkPipeline skyViewPipeline_ = VK_NULL_HANDLE;
    VkPipeline volumetricPipeline_ = VK_NULL_HANDLE;
    VkPipeline sunShadowPipeline_ = VK_NULL_HANDLE;
    VkPipeline precipMapPipeline_ = VK_NULL_HANDLE;
    VkPipeline interactionPipeline_ = VK_NULL_HANDLE;
    VkPipeline cloudsPipeline_ = VK_NULL_HANDLE;       // volumetric clouds (D-W12)
    VkPipeline cloudsAdvectPipeline_ = VK_NULL_HANDLE; // moves last frame's cloud map with the drift (D-W12)
    VkPipeline snowSurfacePipeline_ = VK_NULL_HANDLE, snowMaxPipeline_ = VK_NULL_HANDLE;
    VkPipeline canopyMapPipeline_ = VK_NULL_HANDLE;
    VkPipeline snowDriftPipeline_ = VK_NULL_HANDLE; // D-W48
    Buffer exposureBuffer_; // persistent eye adaptation state (host visible for the debug UI)

    std::array<Frame, FRAMES> frames_;
    int current_ = 0;
    u32 frameCounter_ = 0;
    double gpuMs_ = 0.0;
    std::array<double, PASS_COUNT> passMs_{};
    double gpuLastMs_ = 0.0;
    std::vector<std::pair<const char*, float>> gpuPasses_;
    float timestampPeriod_ = 1.0f;
    int lightCount_ = 0;
    void selectLights(FrameUniforms& u, Frame& f);
    void prepareInstances(FrameUniforms& u, Frame& f);
    void uploadVoxelModels();
    void recordReservedModels(VkCommandBuffer cmd);
    std::vector<VoxelInstance> instances_;
    std::vector<VoxelModelInfoGpu> modelInfos_;
    std::vector<ivec3> modelAnchors_;
    std::vector<u32> modelWords_;
    Buffer modelBuffer_;
    struct ModelBank {
        u32 first = 0, slots = 0, offset = 0;
        size_t words = 0, used = 0;
        Buffer staging;
        bool dirty = false;
        u64 free = 0; // frame from which on the staging buffer may be written again
    };
    std::vector<ModelBank> modelBanks_;
    bool modelsDirty_ = true;
    struct PrevInstance {
        dvec3 pos;
        glm::quat rot;
        float scale;
        u32 model;
        u32 frame;
    };
    std::unordered_map<u32, PrevInstance> prevInstances_;
    int instanceCount_ = 0;
};

} // namespace vox
