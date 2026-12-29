#pragma once
// Sky and celestial lighting derived from the time of day and the weather (AtmosphereState):
// sun and moon positions, the light that reaches the ground (atmospheric transmittance, so low sun turns golden
// and red), wind-driven cloud motion, lightning, and the uniform block for shaders/atmosphere.glsl.
// Physical constants come from assets/atmosphere.json.
#include "core/Types.hpp"
#include "world/Hurricane.hpp"
#include "world/Atmosphere.hpp"
#include "world/MountainClouds.hpp"
#include "world/StrikeSite.hpp"
#include "world/Orography.hpp"
#include "world/ValleyFog.hpp"
#include "world/Phenology.hpp"
#include "world/Wind.hpp"
#include "world/Heat.hpp"
#include "world/SandStorm.hpp"
#include "world/Tornado.hpp"
#include "world/NightSky.hpp"
#include "world/Aurora.hpp"
#include "world/Frost.hpp"

#include <nlohmann/json_fwd.hpp>

#include <functional>
#include <future>

#include <vector>

namespace vox {

// Must match `Atmosphere` in shaders/atmosphere.glsl (std140).
struct AtmosphereUniforms {
    vec4 sunDir;          // xyz: direction towards the sun, w: sun disc angular radius (rad)
    vec4 sunIlluminance;  // rgb: above the atmosphere (scene units), w: sky radiance scale
    vec4 moonDir;         // xyz: direction towards the moon, w: illuminated fraction 0..1
    vec4 moonIlluminance; // rgb: full-moon illuminance, w: moon disc angular radius (rad)
    vec4 rayleigh;        // rgb: scattering (1/m), w: scale height (m)
    vec4 mie;             // x: scattering, y: absorption (1/m, incl. haze turbidity), z: scale height (m), w: g
    vec4 ozone;           // rgb: absorption (1/m), w: layer center altitude (m)
    vec4 planet;          // x: ground radius, y: top radius (m), z: camera altitude (m, >= 1), w: ozone half width
    vec4 haze;            // x: extinction (1/m) at sea level, y: falloff (1/m), z: multiple scattering, w: phase g
    vec4 hazeTint;        // rgb, w: distance (m) up to which the sky is fogged
    vec4 fog;             // x: extinction (1/m), y: top altitude (world m), z: falloff above the top (1/m), w: noise
    vec4 fogTint;         // rgb, w: phase g
    vec4 clouds;          // x: cover, y: density, z: base altitude (m), w: thickness (m)
    vec4 cloudType;       // x: cumulus, y: stratus, z: cirrus, w: time (s)
    vec4 wind;            // xy: accumulated cloud drift (m), z: speed (m/s), w: gustiness
    vec4 weather;         // x: rain, y: snow, z: wetness, w: snow cover
    vec4 storm;           // x: storm, y: lightning flash (0..1), z: star brightness, w: night factor (0 day .. 1 night)
    vec4 airglow;         // rgb: night sky radiance, w: unused
    vec4 starAxis;        // xyz: celestial pole, w: rotation angle (rad)
    vec4 volume;          // x: march steps (0 = off), y: range (m), z: unused, w: time (s)
    vec4 fogBase;         // xy: wind drift of the fog noise (m), z: sun shadow map texel size (m), w: unused
    // Precipitation (shaders/weather.glsl). Particles live in cells that move with the fall velocity; the offsets
    // are integrated on the CPU (cells, wrapped), so changes of wind or intensity never make the field jump.
    vec4 rainCell;        // xyz: cell size (m), w: probability of a drop per cell (already times the intensity)
    vec4 rainOffset;      // xyz: offset of the particle field (cells), w: range (m)
    vec4 rainShape;       // xyz: fall velocity (m/s), w: streak length (m)
    vec4 snowCell;        // xyz: cell size (m), w: probability of a flake per cell (times the intensity)
    vec4 snowOffset;      // xyz: offset of the particle field (cells), w: range (m)
    vec4 precipLook;      // x: snow flake radius (m), y: flake wobble (m), z: rain drop radius (m), w: rain opacity
    vec4 precipMap;       // x: texel size of the precipitation map (m), y: tolerance for solid occluders (m),
                          // z: tolerance for plants (m; lower plants count as ground cover), w: map on (0/1)
    vec4 surfaceWet;      // x: darkening of wet surfaces, y: puddles, z: reflection strength, w: puddle noise scale (1/m)
    vec4 snowSurface;     // rgb: snow albedo, w: patchiness noise scale (1/m)
    // Latest lightning strike (D-W6): bolt from the cloud base to the ground at a world position.
    vec4 lightning;       // xyz: foot of the bolt relative to the camera (m), w: brightness of the bolt (flash, 0..1)
    vec4 lightningShape;  // x: top altitude (m), y: foot altitude (m), z: shape seed, w: illuminance at the camera
    // Wind field (D-W7, world/Wind.hpp, `windAt` in weather.glsl).
    vec4 windMean;        // xy: mean wind (m/s, x/z), z: gustiness 0..1, w: gust size (m)
    vec4 windGusts;       // xy: drift of the gust pattern (m), z: gust phase, w: veer (rad)
    // Interaction map (D-W8, interaction.comp, `interactionAt` in weather.glsl): bodies pushing plants aside.
    vec4 interaction;     // xy: world cell of the map's min corner, z: texel size (m), w: frame time (s)
    vec4 interactionPrev; // xy: the same in the previous frame, z: pusher count, w: 1 = previous frame valid
    vec4 interactionLook; // x: push (m), y: lean per m/s of motion (m·s), z: spring-back time (s), w: flatten recovery (s)
    vec4 interactionRate; // x: flatten rate (1/s), yzw: unused
    vec4 pushers[16];     // x, z: feet (world m), y: their height, w: radius (m)
    vec4 pusherVel[16];   // xy: horizontal velocity (m/s, x/z), z: height of the body (m), w: 1 = on the ground
    vec4 climate;         // x: snow line (m), y: its transition width (m), z: snow cover above it, w: humidity
    vec4 snow;            // D-W10: x: snow depth on open ground (m), y: fresh snow this frame (m), z: share of the depth
                          // left under a foot (compacted), w: rim raised beside tracks (share of the depth)
    vec4 ripples;         // D-W11: x: drop cell (m), y: ring speed (m/s), z: ring life (s), w: ring slope (0 = off)
    vec4 splash;          // D-W11: x: duration (s), y: crown radius (m), z: opacity (0 = off), w: range (m)
    vec4 cloudMapParams;  // D-W12: x: view ray steps (0 = flat layer), y: weight of a new sample (1 = replace),
                          //        z: extinction at full density (1/m), w: light ray steps
    vec4 cloudShape;      // D-W12: x: billow size (m), y: detail size (m), z: erosion, w: light ray length (share of
                          //        the layer thickness)
    vec4 cloudMotion;     // D-W12: xyz: offset of this frame's cloud points to where they were last frame, relative
                          //        to the cameras (m): cloud drift plus camera motion
    // Fronts (D-W13): clouds along the axis the weather travels on, FrontProfile::SIZE samples around frontOrigin.
    vec4 frontAxis;       // xy: unit axis (x, z), z: sample spacing (m), w: largest cover in the profile
    vec4 frontOrigin;     // xy: world xz (m) of the profile's center
    vec4 frontClouds[FrontProfile::SIZE]; // cover, density, cumulus weight, stratus weight
    vec4 frontMore[FrontProfile::SIZE];   // x: cirrus, y: rain or snow 0..1
    vec4 rainShafts;      // D-W15: x: extinction at full rain (1/m), y: start distance (m), z: range (m), w: largest
                          //        precipitation in the front profile
    // Phenology (D-W17): vegetation over the year in altitude bands phenoBands.x + i * phenoBands.y (m).
    vec4 phenoBands;      // x: base altitude (m), y: band step (m), z: per-tree spread in altitude (m), w: band count
    vec4 phenoPlants[PhenologyProfile::SIZE]; // x: deciduous leaf cover, y: autumn color, z: blossom, w: brown grass
    vec4 phenoGround[PhenologyProfile::SIZE]; // x: leaf litter depth (m) under deciduous canopy, y: litter age
                                              //    (years), z: leaf-out, w: drought
    vec4 cloudLight; // D-W22: x: diffuse multiple scattering in clouds, y: its fade with the depth towards the light
    // Terrain and clouds (D-W23): lift of the air over the ground, Orography::packed (four 8-bit cells per word).
    vec4 oroGrid;   // xy: world xz (m) of cell (0, 0), z: cells per m, w: 1 = the map has an effect
    vec4 oroEffect; // x: lift without effect (m), y: lift that closes the clouds, z: sinking that dissolves them,
                    // w: moisture of the air 0..1 (dry air gives no clouds)
    vec4 oroRain;   // x: lift (m) that doubles the rain, y: sinking that dries it up
    uvec4 oroLift[Orography::SIZE * Orography::SIZE / 16];
    // Fog in valleys (D-W24): altitude of the fog's surface, ValleyFog::packed (four 8-bit cells per word).
    vec4 fogPool;      // xy: world xz (m) of cell (0, 0), z: cells per m, w: 1 = map on
    vec4 fogPoolRange; // x: altitude (m) of value 0, y: m per step, z: altitude (m) the haze thins out above
    uvec4 fogPoolTop[ValleyFog::SIZE * ValleyFog::SIZE / 16];
    // Ice and hoarfrost (D-W25) in altitude bands: x: ice on still water (m), y: on flowing water (m), z: frost 0..1, w: icicles 0..1.
    vec4 frostRange; // x: altitude (m) of band 0, y: band step (m), z: ice that carries (m), w: 1 = any ice or frost
    vec4 frostBands[FrostProfile::SIZE];
    // Northern lights (D-W27, shaders/aurora.glsl): x: middle of the oval towards the pole (km), y: intensity, z: half
    // width (km), w: time (s); axis: xy direction to the pole (world xz), z: activity, w: radiance scale.
    vec4 aurora;
    vec4 auroraAxis;
    // Rainbows and halos (D-W28, shaders/optics.glsl): x: rainbow, y: halo strength, z: diamond dust 0..1, w: dew 0..1
    // (D-W32).
    vec4 optics;
    // Clouds of single mountains (D-W31, shaders/mountainclouds.glsl).
    vec4 mountainGrid;  // xy: world xz (m) of cell (0, 0), z: cells per m, w: strength of the bands
    vec4 mountainRange; // x: altitude (m) of value 0, y: m per step, z: altitude of the valleys, w: relief (m)
    vec4 mountainWind;  // x: banner length (m), y: strength of the banners, z: visible terrain (m)
    vec4 mountainPeaks[MountainClouds::PEAKS]; // xyz: summit (world m), w: strength; farthest first
    uvec4 mountainHeight[MountainClouds::SIZE * MountainClouds::SIZE / 16];
    // Fireflies (D-W32, shaders/placemood.glsl): xyz relative to the camera (m), w: light 0..1; w = 0 ends the list.
    vec4 fireflies[40];
    // Wind and terrain (D-W34, windMeanAt in shaders/weather.glsl).
    vec4 windGrid;  // xy: world xz (m) of point (0, 0), z: points per m (0 = the region's wind everywhere)
    vec4 windHere;  // xy: mean wind at the camera (m/s, x/z), zw: wind of the first and of full blowing snow
    vec4 snowDrift; // blowing snow: xy: distance it has run (m, x/z), z: strength, w: height of the layer (m)
    uvec4 windPoints[TerrainWind::SIZE * TerrainWind::SIZE / 4];
    // Hail and struck trees (D-W35, shaders/hail.glsl).
    vec4 hailOffset; // xyz: offset of the particle field (cells), w: range (m)
    vec4 hail;       // x: stones per cell 0..1, y: cover of open ground 0..1, z: radius (m), w: fall speed (m/s)
    vec4 struck;     // x: seconds since the bolt, y: sparks 0..1, z: size of a cell of the hail field (m), w: share of the wind the stones take up
    // Falling leaves (D-W36, shaders/leaves.glsl).
    vec4 leafOffset; // xyz: offset of the moving grid (cells), w: share of its cells that can hold a leaf (0 = none)
    vec4 leafLook;   // x: cell (m), y: leaf size (m), z: range (m), w: strength (0 = off)
    vec4 leafSpeed;  // x: fall speed (m/s), y: share of the wind they take up, z: leaves on the ground can fly 0..1
    vec4 leafRun;    // xy: distance (m) the leaves on the ground have run, z: 1 = petals instead of leaves (D-W37)
    // Spring air (D-W37, shaders/springair.glsl).
    vec4 seedOffset; // xyz: offset of the seeds' grid (cells), w: cell (m)
    vec4 springAir;  // x: seeds 0..1, y: pollen 0..1
    // Summer heat (D-W38), shaders/heat.glsl.
    vec4 heat;       // x: shimmer 0.., y: height of the eye above the ground (m), z: deflection at full strength (rad)
    vec4 devil;      // dust devil: xyz: foot from the camera (m), w: strength 0..1
    vec4 devilShape; // x: radius (m), y: height (m), z: turn (rad), w: seed
    vec4 devilColor; // rgb: dust (linear)
    // After the rain (D-W39), shaders/afterrain.glsl.
    vec4 after;      // x: water dripping from crowns and eaves 0.., y: 1 = the ground dries in patches, z: damp ground under crowns 0..1, w: steam 0..
    // Night sky (D-W41), shaders/nightsky.glsl.
    vec4 nightLook;  // x: brightness of the Milky Way, y: starlight on the ground, z: what the moonlight leaves of faint stars 0..1
    vec4 meteorFrom; // shooting star: xyz: direction where it lights up, w: way of its head 0..1, up to 2: its train fades
    vec4 meteorTo;   // xyz: direction where it ends, w: brightness (0 = none)
    // Sandstorms (D-W42), shaders/sandstorm.glsl.
    vec4 dust;       // x: m the front is past the camera (< 0: still ahead), yz: direction it moves in (x/z), w: strength (0 = none)
    vec4 dustShape;  // x: height (m), y: extinction at the ground (1/m), z: extinction above, w: altitude of the ground (m)
    vec4 dustBody;   // x: length (m), y: share of the dust behind the storm, z: m the camera is beside its middle, w: width (m)
    vec4 dustColor;  // rgb: single scattering color, w: loose sand for the streaks on the ground 0..
    vec4 dustHere;   // x: optical depth straight up from the camera, y: time (s), z: speed (m/s), w: scale height at the ground (m)
    // Tornadoes and waterspouts (D-W43), shaders/tornado.glsl.
    vec4 twister;      // xyz: foot from the camera (m), w: strength (0 = none)
    vec4 twisterShape; // x: radius at the ground (m), y: below the cloud, z: how far it has come down 0..1, w: spin (rad)
    vec4 twisterLook;  // rgb: color of the dust, w: 0 over land, 1 over water
    vec4 twisterLean;  // xy: the top is ahead of the foot (per m of height), z: dust 0..1, w: swing of the funnel (m)
    vec4 twisterWind;  // x: m/s at its edge (> 0: counterclockwise from above), y: radius (m), z: reach of the wind (m)
    vec4 twisterTop;   // xy: where it meets the cloud (world xz, m)
    // Sheet lightning on the horizon (D-W53), shaders/farstorm.glsl.
    vec4 farStorm; // xy: direction towards it (x/z), z: distance (m), w: brightness of the flash (0 = none)
    vec4 farFlash; // x: seed, yz: place of the flash in the cloud (m across, m above the sea), w: haze 0..1
    vec4 signs;    // x: blossoms closed 0..1 (at night, before rain)
    // Hurricane (D-W54), shaders/hurricane.glsl.
    vec4 hurricane;     // xy: its middle (world xz, m), z: m from there to the strongest wind, w: strength (0 = none)
    vec4 hurricaneLook; // x: 1 counterclockwise, -1 clockwise, y: turn of the rain bands (rad), z: reach of the clouds (m), w: how clear the eye is
    vec4 tide;          // x: sea level now, y: so high the ebb has left it wet (m), z: 0..1 how wet (D-W56), w: unused
    vec4 eclipse;       // x: share of the sun left free, y: 0..1 total (dusk, corona), z: share of the moon in the shadow (D-W57), w: disc of the sun over its dimmed light
};

// A body that pushes plants aside (D-W8): player, animals, NPCs on the ground. World meters.
struct PlantPusher {
    dvec3 position{0.0}; // feet
    float radius = 0.3f;
    vec2 velocity{0.0f}; // m/s, x/z
    float height = 0.0f;  // m, how far up it parts the leaves of bushes (D-R32)
    bool grounded = true; // in the air a body only parts bushes, it leaves no track
};

// Look of the interaction map (assets/atmosphere.json "interaction").
// Snow tracks (D-W10): bodies press the snow down to a compacted rest and push up a rim beside the track; fresh
// snow fills tracks again. Stored in the interaction map (w) on the GPU and mirrored on the CPU for physics.
struct SnowTrackSettings {
    float compaction = 0.25f; // share of the depth left under a foot
    float rim = 0.12f;        // rim height beside a track (share of the depth)
};

struct InteractionSettings {
    float texel = 0.25f;          // m (256 x 256 texels around the camera)
    float push = 0.3f;            // m, sideways push at the edge of a body
    float lean = 0.06f;           // m per m/s, plants lean in the direction of motion
    float recover = 0.8f;         // s, time constant of springing back
    float flattenRate = 1.5f;     // 1/s while a body stands on the plants
    float flattenRecover = 5.0f;  // s, trampled plants stand up again
};

// A lightning strike placed in the world (D-W6). The thunder (audio) and the bolt (shaders) use the same place.
struct LightningStrike {
    u32 count = 0;          // strikes so far; a new value is a new strike (return strokes keep the count)
    dvec3 position{0.0};    // foot of the bolt, world meters
    float distance = 0.0f;  // horizontal distance from the camera when it struck (m)
    float strength = 0.0f;  // flash brightness factor at the camera (nearer = brighter)
    u32 seed = 0;           // shape of the bolt
    bool object = false;    // struck a tree or tower (sparks), D-W35
};

// Falling leaves (D-W36), assets/atmosphere.json "leafFall".
struct LeafFall {
    float strength = 1.0f;   // 0 = off
    float cell = 1.1f;       // m, at most one leaf in each
    float size = 0.045f;     // m, half length of a leaf
    float fallSpeed = 1.1f;  // m/s
    float windFactor = 0.6f; // share of the wind they drift with
    float range = 28.0f;     // m
    float ground = 1.0f;     // leaves blown along the ground, 0 = off
};

// Spring (D-W37), assets/atmosphere.json "spring": petals falling from blossoming crowns, dandelion seeds over meadows,
// pollen in the sun. Seasons in degree-days since midwinter (Phenology::gdd): start, full, waning, over.
struct SpringAir {
    float petals = 1.0f, seeds = 1.0f, pollen = 1.0f; // strength, 0 = off
    float petalCell = 0.6f, petalSize = 0.016f, petalFall = 0.8f, petalRange = 20.0f; // m, m, m/s, m
    float seedCell = 1.7f;                                                            // m, at most one seed in each
    vec4 seedSeason{430.0f, 620.0f, 1000.0f, 1300.0f};
    vec4 pollenSeason{110.0f, 260.0f, 900.0f, 1500.0f};
};

struct SkyLight {
    vec3 sunDir{0, 1, 0}, moonDir{0, -1, 0};
    vec3 lightDir{0, 1, 0}; // the light that casts shadows: the sun, or the moon at night
    vec3 lightColor{1.0f};  // its color times intensity at the camera (after the atmosphere, before clouds)
    float day = 1.0f;       // 0 night .. 1 day (lantern, exposure limits)
    bool moonIsLight = false;
    float seen = 1.0f; // how bright an eclipse leaves the day (D-W57)
};

// Look of precipitation and weathered surfaces (assets/atmosphere.json, "precipitation").
struct PrecipitationLook {
    vec3 rainCell{0.45f, 1.4f, 0.45f};
    float rainDensity = 0.85f, rainSpeed = 7.5f, rainWind = 0.7f, rainLength = 0.3f, rainRadius = 0.0025f;
    float rainRange = 16.0f, rainOpacity = 0.45f;
    vec3 snowCell{0.5f, 0.5f, 0.5f};
    float snowDensity = 0.85f, snowSpeed = 1.1f, snowWind = 0.9f, snowRadius = 0.012f, snowWobble = 0.12f;
    float snowRange = 14.0f;
    float mapTexel = 0.3f, solidTolerance = 0.15f, plantTolerance = 1.4f;
    float wetDarkening = 0.45f, puddles = 0.7f, wetReflection = 1.0f, puddleScale = 0.35f;
    vec3 snowAlbedo{0.86f, 0.89f, 0.93f};
    float snowPatchScale = 0.6f;
    float snowLineWidth = 150.0f; // m over which snow cover sets in above the snow line (D-W9)
    // Rain rings on water and puddles, splashes on the ground (D-W11).
    float rippleCell = 0.3f, rippleSpeed = 0.32f, rippleLife = 0.7f, rippleSlope = 0.6f;
    float shaftExtinction = 1.2e-3f, shaftStart = 600.0f, shaftRange = 30000.0f; // rain shafts (D-W15)
    // Hail (D-W35): cell (m) with one stone, share of filled cells, m/s, share of the wind, radius (m), range (m).
    float hailCell = 0.8f, hailDensity = 0.8f, hailSpeed = 15.0f, hailWind = 0.5f, hailRadius = 0.007f, hailRange = 14.0f;
    float splashDuration = 0.09f, splashRadius = 0.035f, splashOpacity = 0.7f, splashRange = 12.0f;
};

// Volumetric clouds (assets/atmosphere.json, "cloudVolume", D-W12).
struct CloudVolumeSettings {
    int steps = 40;            // samples along a view ray (0 = flat cloud layer as before)
    int lightSteps = 4;        // samples towards the sun
    float blend = 0.25f;       // weight of a new sample in the map (averages the jitter over frames)
    float extinction = 0.03f;  // 1/m at full density
    float billowSize = 380.0f, detailSize = 90.0f, erosion = 0.6f;
    float lightLength = 0.6f;  // light ray length as a share of the layer thickness
    float diffuse = 1.5f;      // light of the many further scatterings (isotropic, D-W22; 0 = off)
    float diffuseFade = 0.25f; // how fast it fades with the optical depth towards the light
};

struct VolumetricSettings {
    int steps = 8;          // samples along the view ray (0 = off, analytic fog only)
    float range = 96.0f;    // meters of the view ray covered by the samples (shadowed); beyond analytic fog
};

class Sky {
public:
    void load(const nlohmann::json& atmosphereJson);
    // Camera (or listener) position and the ground altitude around it, before update(): lightning strikes are placed
    // around it, the bolt's foot at that altitude.
    void setObserver(dvec3 worldMeters, float groundAltitude) {
        observer_ = worldMeters;
        ground_ = groundAltitude;
    }
    // Altitude (m) the weather's climate refers to (D-G19, WorldGenerator::climateDatum): snow line, phenology bands and
    // cloud base of the weather state are heights above it. 0 without the planet map.
    void setAltitudeDatum(float meters) { datum_ = meters; }
    float altitudeDatum() const { return datum_; }
    // Advances cloud drift and lightning.
    void update(float dt, float hour, const AtmosphereState& weather);
    SkyLight light(float hour, float cameraAltitude, const AtmosphereState& weather) const;
    AtmosphereUniforms uniforms(float hour, float cameraAltitude, float fogBaseAltitude, float time,
                                const AtmosphereState& weather, const VolumetricSettings& volumetric) const;

    // Redraw the cloud map from scratch over the next frames (after a jump of the camera or the weather).
    void refreshClouds() { cloudRefresh_ = 17; }
    bool cloudsRefreshing() const { return cloudRefresh_ > 0; }
    // Clouds along the front axis around `origin` (world xz, m), from the weather controller (D-W13).
    // Surface of the fog in valleys (D-W24) or of the mist (D-W32), null = the flat layer.
    void setFogSurface(const FogSurface* f) { fogSurface_ = f; }
    // Mood of the place (D-W32): mist over wet ground (its density and falloff replace thinner fog of the region; needs
    // the fog map), extra haze under the crowns (1/m), dew 0..1.
    struct PlaceLook {
        float mistDensity = 0.0f, mistFalloff = 0.5f, haze = 0.0f, dew = 0.0f;
    };
    void setPlaceLook(const PlaceLook& l) { place_ = l; }
    // Fireflies of this frame: xyz relative to the camera (m), w: light 0..1 (at most FIREFLIES).
    static constexpr int FIREFLIES = 40;
    void setFireflies(std::vector<vec4> f) { fireflies_ = std::move(f); }
    // Banner clouds and bands on the slopes around `observer` (world xz, m; D-W31), null = none; `range`: distance (m) up
    // to which there is terrain.
    void setMountainClouds(const MountainClouds* m, dvec2 observer, float range) {
        mountains_ = m;
        mountainRange_ = range;
        mountainObserver_ = observer;
    }
    // Terrain effects on clouds and rain (D-W23), null = none; `humidity` of the region's air (0..1).
    void setOrography(const Orography* o, float humidity) {
        oro_ = o;
        oroHumidity_ = humidity;
    }
    void setFrontProfile(const FrontProfile& p, dvec2 origin) {
        front_ = p;
        frontOrigin_ = origin;
        frontSet_ = true;
    }
    const FrontProfile& frontProfile() const { return front_; }
    CloudVolumeSettings& cloudVolume() { return cloudVolume_; } // console tuning; call refreshClouds() after a change

    bool freezeDrift = false; // clouds and fog noise stay in place (fixed animation time: scripts, screenshots)
    // Season for the sun path (D-W14): 0 = midwinter, 0.25 spring equinox, 0.5 midsummer (WeatherSim::yearPhase).
    void setYearPhase(float phase) { yearPhase_ = phase; }
    // Latitude of the sun path (D-W19: the player's place on the planet map; default atmosphere.json sunPath).
    void setLatitude(float degrees) {
        if (latitudeOverride >= -90.0f) degrees = latitudeOverride;
        latitude_ = glm::radians(glm::clamp(degrees, -89.0f, 89.0f));
        poleElevation_ = latitude_;
    }
    float latitudeDegrees() const { return glm::degrees(latitude_); }
    // Vegetation over the year (D-W17), from the weather simulation.
    void setPhenology(const PhenologyProfile& p, const PhenologyParams& params, float drought) {
        pheno_ = p;
        phenoParams_ = params;
        drought_ = drought;
    }
    // Ice on open water and hoarfrost per altitude band (D-W25), altitudes above sea level.
    void setFrost(const FrostProfile& f) { frost_ = f; }
    const FrostProfile& frost() const { return frost_; }
    // Northern lights (D-W27): activity from the game time, or fixed by hand (>= 0).
    void setAuroraTime(double hours) { auroraHours_ = hours; }
    AuroraState aurora() const;
    AuroraSettings auroraSettings;
    float auroraOverride = -1.0f;
    // Rainbows and halos (D-W28): strengths, 0 = off; diamond dust appears by itself in hard, humid, calm frost.
    float rainbowStrength = 0.3f, haloStrength = 1.0f, diamondDust = 1.0f;
    float latitudeOverride = -100.0f; // degrees, for tests (< -90 = from the place)
    float yearPhase() const { return yearPhase_; }
    // Sun and moon direction at `hour` (x east, y up, -z north).
    vec3 sunDirection(float hour) const;
    vec3 moonDirection(float hour) const;
    float moonPhase = 0.42f; // 0 new moon, 0.5 full moon (setMoonTime)
    // Hurricane around the observer (D-W54); an empty `h`: none. `reach` in m.
    void setHurricane(const Hurricanes::Here& h, float reach);
    // Thunderstorms beyond the horizon (D-W53): direction towards them (unit x/z) and distance (m, <= 0: none), the one that
    // comes and the one that has passed. They flicker silently at night.
    struct FarStorm {
        vec2 dir{0.0f, -1.0f};
        float distance = 0.0f;
    };
    void setFarStorms(const FarStorm& coming, const FarStorm& gone) { farStorms_[0] = coming, farStorms_[1] = gone; }
    void forceFarFlash(const FarStorm& s, bool hold) { farForced_ = s, farHold_ = hold; } // tests
    float sheetLightning = 1.0f; // strength, 0 = off
    float lightning() const { return flash_; }
    const LightningStrike& strike() const { return strike_; }
    const WindField& wind() const { return wind_; }
    WindField& wind() { return wind_; }
    LeafFall leafFall;
    SpringAir spring;
    // Summer heat (D-W38), filled by the game from world/Heat: shimmer 0.., factor on the haze, the dust devil.
    struct HeatLook {
        float shimmer = 0.0f, haze = 1.0f, eyeHeight = 1.7f, deflection = 0.0016f;
        Heat::Devil devil;
    } heat;
    const SandStorm* sandStorm = nullptr; // D-W42, set by the game
    const Tornado* tornado = nullptr;     // D-W43, likewise
    vec4 after{0.0f}; // after the rain (D-W39), filled by the game from world/AfterRain: drops, drying, damp under crowns, steam
    NightSkyParams nightSky; // D-W41
    float moonOverride = -1.0f; // fixed phase of the moon, < 0 = by the calendar
    // Game time (hours) for the moon; `calendar` false (scripts, screenshots): it keeps the phase of the config.
    // Ground the ebb has left (D-W56): sea level and the line up to which it is still wet (m).
    void setTide(float level, float line) { tide_ = vec4(level, line, line > level + 0.02f ? 1.0f : 0.0f, 0.0f); }
    void setMoonTime(double hours, bool calendar) {
        const NightSkyParams::Moon m = eclipseTest_ ? NightSkyParams::Moon{eclipseTest_ == 1 ? 0.0f : 0.5f, 0.0f}
                                       : moonOverride >= 0.0f || !calendar ? nightSky.aside(moonOverride >= 0.0f ? moonOverride : moonStart_) : nightSky.moon(moonStart_, hours);
        moonPhase = m.phase, moonLatitude_ = glm::radians(m.latitude);
        if (eclipseTest_) { // around the middle, as if it were at the hour asked for
            if (!eclipseHold_) eclipseHours_ += static_cast<float>(std::clamp(hours - moonTime_, 0.0, 1.0));
            moonPhase += NightSkyParams::eclipseWay(eclipseHours_) / 360.0f;
            moonPhase -= std::floor(moonPhase);
            if (eclipseHours_ > 4.0f) eclipseTest_ = 0;
        }
        moonTime_ = hours;
    }
    float moonStart() const { return moonStart_; }
    // Eclipse now (D-W57): share of the sun the moon leaves free, 0..1 total (dusk, corona), share of the moon in the planet's shadow.
    struct EclipseLight {
        float sun = 1.0f, total = 0.0f, moon = 0.0f;
        // Daylight as eyes and animals take it.
        float day() const { return sun >= 1.0f ? 1.0f : std::min(0.25f + 1.6f * sun, 1.0f); }
    };
    EclipseLight eclipse(float hour) const;
    // Tests: 1 = of the sun, 2 = of the moon, 0 = none; `hours` from its middle.
    void testEclipse(int kind, float hours, bool hold) { eclipseTest_ = kind, eclipseHours_ = hours, eclipseHold_ = hold; }
    Meteors& meteors() { return meteors_; }
    float nightDarkness(float hour) const; // 0..1
    float meadow = 0.0f; // 0..1 open grassland around the observer
    bool underground = false; // the observer is in a cave: no leaves (D-W36)
    float snowDriftStrength = 1.0f; // blowing snow in strong wind (D-W34), 0 = off
    vec2 snowDriftWind() const { return snowDriftWind_; } // m/s incl. gusts: first streaks, full (sound of the drift, D-S8)
    // Bodies on the ground near the observer this frame; the 16 nearest are kept.
    void setPushers(const std::vector<PlantPusher>& pushers);
    const InteractionSettings& interaction() const { return interaction_; }
    size_t pusherCount() const { return pushers_.size(); }
    // Snow depth (m) at a world point after tracks, for physics (D-W10; no roofs: the GPU also applies shelter).
    float snowDepthAt(dvec3 worldMeters) const;
    float snowTrackAt(dvec3 worldMeters) const; // pressed depth (m), negative on rims
    // A strike at `distance` m in compass direction `bearingDeg` (0 = north/-z, 90 = east/+x) from the observer.
    // `hold` keeps the bolt lit until the next strike (screenshots, tuning). Placed in the next update().
    void forceStrike(float distance, float bearingDeg, bool hold);
    // Finds the point a bolt attaches to (D-W35): called with the place the leader comes down at and its distance from
    // the observer, answers in the background. Without a finder bolts end on the valley floor.
    using StrikeFinder = std::function<std::future<StrikeSite>(dvec2 leader, float distance)>;
    void setStrikeFinder(StrikeFinder finder);
    bool hasStrikeFinder() const { return strikeFinder_ != nullptr; }
    const PrecipitationLook& precipitation() const { return precip_; }

private:
    // Transmittance from altitude `h` (m) along direction with cosine `mu` to the zenith, through the whole
    // atmosphere (0 if the ray hits the ground).
    vec3 transmittance(float h, float mu, float turbidity) const;
    float turbidity(const AtmosphereState& w) const;
    void aimStrike(float distance, float bearingDeg);
    bool placeStrike(); // false while the finder still searches
    StrikeFinder strikeFinder_;
    std::future<StrikeSite> aimed_;
    StrikeSite aimedSite_;
    bool aiming_ = false;
    float strikeAge_ = 1e6f; // s
    vec3 hailOffset_{0.0f};
    vec3 leafOffset_{0.0f}, seedOffset_{0.0f};
    bool petalTime() const; // the crowns are in bloom at some altitude
    float springSeason(vec4 season) const; // 0..1 at the observer
    vec2 leafRun_{0.0f};

    float groundRadius_ = 6360000.0f, topRadius_ = 6460000.0f;
    vec3 rayleigh_{5.802e-6f, 13.558e-6f, 33.1e-6f};
    float rayleighH_ = 8000.0f;
    float mieScattering_ = 3.996e-6f, mieAbsorption_ = 0.444e-6f, mieH_ = 1200.0f, mieG_ = 0.8f;
    vec3 ozone_{0.65e-6f, 1.881e-6f, 0.085e-6f};
    float ozoneCenter_ = 25000.0f, ozoneWidth_ = 15000.0f;
    float hazeReference_ = 0.00033f;
    vec3 sunIlluminance_{3.5f};
    float sunRadius_ = 0.02f;
    float skyScale_ = 3.0f, multipleScattering_ = 0.6f;
    vec3 moonIlluminance_{0.16f};
    float moonRadius_ = 0.017f;
    float starBrightness_ = 1.0f;
    vec3 airglow_{0.0016f, 0.0022f, 0.0045f};
    float poleElevation_ = 0.87f;
    // Sun path (D-W14): latitude and axial tilt; the season comes from setYearPhase (0 = midwinter).
    bool seasonalSun_ = true;
    float latitude_ = 0.87f, axialTilt_ = 0.409f; // rad
    float yearPhase_ = 0.25f;
    PhenologyProfile pheno_;
    FrostProfile frost_;
    double auroraHours_ = 0.0;
    float moonStart_ = 0.42f; // phase at the start of the game
    Meteors meteors_;
    vec3 starPole() const;
    float starTurn(float hour) const; // rad
    float auroraLatitude_ = 1e9f; // degrees; follows the place smoothly (the climate is sampled every 20 km)
    PhenologyParams phenoParams_;
    float drought_ = 0.0f;

    PrecipitationLook precip_;
    WindField wind_;
    vec2 snowDriftWind_{8.0f, 15.0f}; // m/s incl. gusts: first streaks, full
    float snowDriftHeight_ = 0.45f;   // m
    vec2 snowRun_{0.0f};
    InteractionSettings interaction_;
    SnowTrackSettings snowTracks_;
    std::vector<float> track_;        // CPU twin of the interaction map's w (256 x 256, toroidal)
    std::vector<ivec2> trackCell_;    // world cell each texel holds
    float snowDepth_ = 0.0f, lastSnowDepth_ = 0.0f, freshSnow_ = 0.0f;
    void updateSnowTracks();
    std::vector<PlantPusher> pushers_;
    ivec2 interactionBase_{0}, interactionPrevBase_{0};
    bool interactionValid_ = false;   // the map holds data from the previous frame
    bool interactionHasBase_ = false;
    float frameDt_ = 0.0f;
    vec3 rainOffset_{0.0f}, snowOffset_{0.0f}; // particle field offsets (cells)
    vec3 rainVelocity_{0.0f, -7.5f, 0.0f};

    vec2 cloudDrift_{0.0f};
    CloudVolumeSettings cloudVolume_;
    int cloudRefresh_ = 17;     // frames in which the cloud map replaces its texels instead of blending (first frames,
                                // teleports): every texel once in 16 frames, one more because a camera
                                // jump in the second frame moves old texels over those of the first (D-W22)
    dvec3 lastObserver_{0.0};
    vec3 mapSun_{0.0f}; // direction of the sun the cloud map is lit by, about (D-R22)
    const Orography* oro_ = nullptr;
    const FogSurface* fogSurface_ = nullptr;
    PlaceLook place_;
    std::vector<vec4> fireflies_;
    const MountainClouds* mountains_ = nullptr;
    dvec2 mountainObserver_{0.0};
    float mountainRange_ = 1500.0f;
    float oroHumidity_ = 0.6f;
    vec3 cloudMotion_{0.0f}; // see AtmosphereUniforms::cloudMotion
    FrontProfile front_;
    dvec2 frontOrigin_{0.0};
    bool frontSet_ = false; // without a profile every sample is the weather state passed to uniforms()
    vec2 fogDrift_{0.0f};
    vec4 hurricane_{0.0f}, hurricaneLook_{1.0f, 0.0f, 400000.0f, 0.0f};
    vec4 tide_{0.0f};
    float moonLatitude_ = 0.0f; // rad above the path of the sun (D-W57)
    int eclipseTest_ = 0;
    float eclipseHours_ = 0.0f;
    bool eclipseHold_ = false;
    double moonTime_ = 0.0;
    FarStorm farStorms_[2], farForced_, farNow_;
    bool farHold_ = false;
    float farLight_ = 0.0f, farTimer_ = 0.0f, farSeed_ = 0.0f;
    vec2 farPlace_{0.0f, 5000.0f};
    u32 farRng_ = 0x5EEDu;
    int farPulses_ = 0;
    void updateFarStorm(float dt, const AtmosphereState& w);
    float flash_ = 0.0f, flashTimer_ = 0.0f;
    bool restrike_ = false; // the next flash is a return stroke of the same bolt
    bool hold_ = false;     // forced strike stays lit
    struct Forced {
        bool pending = false, hold = false, aimed = false;
        float distance = 0.0f, bearing = 0.0f;
    } forced_;              // placed in the next update(), around the observer of that frame
    LightningStrike strike_;
    dvec3 observer_{0.0};
    float ground_ = 0.0f;
    float datum_ = 0.0f;
    u32 rng_ = 0x9E3779B9u;
};

} // namespace vox
