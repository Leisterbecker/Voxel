// Atmosphere: physically based sky (Rayleigh, Mie, ozone; after Hillaire 2020), clouds, sun, moon and stars,
// and the haze / ground fog of the current weather. All weather values come from the `Atmosphere` block
// (render/Sky.hpp, filled from the AtmosphereState); nothing here is fixed per time of day.
//
// LUTs (recomputed every frame, they are tiny): transmittance to the top of the atmosphere (sky_transmittance.comp)
// and the sky radiance around the camera (sky_view.comp). Lengths in meters, world altitude 0 = sea level.

layout(std140, set = 0, binding = 15) uniform Atmosphere {
    vec4 sunDir;          // xyz: towards the sun, w: sun disc angular radius (rad)
    vec4 sunIlluminance;  // rgb: above the atmosphere, w: sky radiance scale
    vec4 moonDir;         // xyz, w: illuminated fraction
    vec4 moonIlluminance; // rgb: full moon, w: disc angular radius (rad)
    vec4 rayleigh;        // rgb: scattering (1/m), w: scale height
    vec4 mie;             // x: scattering, y: absorption, z: scale height, w: g
    vec4 ozone;           // rgb: absorption, w: layer center altitude
    vec4 planet;          // x: ground radius, y: top radius, z: camera altitude, w: ozone half width
    vec4 haze;            // x: extinction at sea level (1/m), y: falloff (1/m), z: multiple scattering, w: phase g
    vec4 hazeTint;        // rgb, w: distance up to which the sky is fogged (m)
    vec4 fog;             // x: extinction (1/m), y: top altitude (m), z: falloff above (1/m), w: noise
    vec4 fogTint;         // rgb, w: phase g
    vec4 clouds;          // x: cover, y: density, z: base altitude (m), w: thickness (m)
    vec4 cloudType;       // x: cumulus, y: stratus, z: cirrus, w: time (s)
    vec4 wind;            // xy: cloud drift (m), z: speed (m/s), w: gustiness
    vec4 weather;         // x: rain, y: snow, z: wetness, w: snow cover
    vec4 storm;           // x: storm, y: lightning flash, z: star brightness, w: night factor
    vec4 airglow;         // rgb: night sky radiance
    vec4 starAxis;        // xyz: celestial pole, w: rotation (rad)
    vec4 volume;          // x: steps (0 = off), y: range (m), z: extra haze in a humid forest (1/m, D-W32), w: time (s)
    vec4 fogBase;         // xy: fog noise drift (m), z: sun shadow map texel size (m)
    // Precipitation and weathered surfaces (weather.glsl, render/Sky.hpp)
    vec4 rainCell;        // xyz: cell size (m), w: drop probability per cell
    vec4 rainOffset;      // xyz: particle field offset (cells), w: range (m)
    vec4 rainShape;       // xyz: fall velocity (m/s), w: streak length (m)
    vec4 snowCell;        // xyz: cell size (m), w: flake probability per cell
    vec4 snowOffset;      // xyz: particle field offset (cells), w: range (m)
    vec4 precipLook;      // x: flake radius (m), y: flake wobble (m), z: drop radius (m), w: rain opacity
    vec4 precipMap;       // x: map texel (m), y: solid tolerance (m), z: plant tolerance (m), w: map on
    vec4 surfaceWet;      // x: wet darkening, y: puddles, z: reflection, w: puddle noise scale (1/m)
    vec4 snowSurface;     // rgb: snow albedo, w: patchiness noise scale (1/m)
    vec4 lightning;       // xyz: foot of the latest bolt relative to the camera (m), w: bolt brightness (0..1)
    vec4 lightningShape;  // x: top altitude (m), y: foot altitude (m), z: shape seed, w: illuminance at the camera
    vec4 windMean;        // xy: mean wind (m/s, x/z), z: gustiness, w: gust size (m)
    vec4 windGusts;       // xy: gust pattern drift (m), z: gust phase, w: veer (rad)
    vec4 interaction;     // xy: world cell of the interaction map's min corner, z: texel (m), w: frame time (s)
    vec4 interactionPrev; // xy: the same last frame, z: pusher count, w: 1 = last frame valid
    vec4 interactionLook; // x: push (m), y: lean (m per m/s), z: spring-back time (s), w: flatten recovery (s)
    vec4 interactionRate; // x: flatten rate (1/s)
    vec4 pushers[16];     // xyz: feet (world m), w: radius (m)
    vec4 pusherVel[16];   // xy: velocity (m/s, x/z), z: height (m), w: 1 = on the ground
    vec4 climate;         // x: snow line (m), y: transition width (m), z: snow cover above it, w: humidity
    vec4 snow;            // x: snow depth (m), y: fresh snow this frame (m), z: compacted share, w: rim share
    vec4 ripples;         // D-W11: x: drop cell (m), y: ring speed (m/s), z: ring life (s), w: ring slope (0 = off)
    vec4 splash;          // x: duration (s), y: crown radius (m), z: opacity, w: range (m)
    vec4 cloudMapParams;  // D-W12: x: view ray steps (0 = flat layer), y: weight of a new sample, z: extinction (1/m),
                          //        w: light ray steps
    vec4 cloudShape;      // x: billow size (m), y: detail size (m), z: erosion, w: light ray length (share of thickness)
    vec4 cloudMotion;     // xyz: where this frame's cloud points were last frame, relative to them (m): drift + camera
    // Fronts (D-W13): clouds along the axis the weather travels on, FRONT_SIZE samples around frontOrigin.
    vec4 frontAxis;       // xy: unit axis (x, z), z: sample spacing (m), w: largest cover x density in the profile
    vec4 frontOrigin;     // xy: world xz (m) of the profile's center
    vec4 frontClouds[64]; // cover, density, cumulus weight, stratus weight
    vec4 frontMore[64];   // x: cirrus, y: rain or snow 0..1
    vec4 rainShafts;      // D-W15: x: extinction at full rain (1/m), y: start distance (m), z: range (m), w: largest
                          //        precipitation in the front profile
    // Phenology (D-W17): vegetation over the year in altitude bands phenoBands.x + i * phenoBands.y (m).
    vec4 phenoBands;      // x: base altitude (m), y: band step (m), z: per-tree spread in altitude (m), w: band count
    vec4 phenoPlants[8];  // x: deciduous leaf cover, y: autumn color, z: blossom, w: brown grass
    vec4 phenoGround[8];  // x: leaf litter depth (m) under deciduous canopy, y: litter age (years), z: leaf-out,
                          // w: drought
    vec4 cloudLight;      // D-W22: x: diffuse multiple scattering in clouds, y: its fade with the depth towards the light
    // Terrain and clouds (D-W23): lift of the air over the ground, 64 x 64 cells of 8 bits (Orography::packed).
    vec4 oroGrid;         // xy: world xz (m) of cell (0, 0), z: cells per m, w: 1 = the map has an effect
    vec4 oroEffect;       // x: lift without effect (m), y: lift that closes the clouds, z: sinking that dissolves
                          // them, w: moisture of the air 0..1
    vec4 oroRain;         // x: lift (m) that doubles the rain, y: sinking that dries it up
    uvec4 oroLift[256];
    // Fog in valleys (D-W24): altitude of the fog's surface, 64 x 64 cells of 8 bits (ValleyFog::packed).
    vec4 fogPool;         // xy: world xz (m) of cell (0, 0), z: cells per m, w: 1 = map on
    vec4 fogPoolRange;    // x: altitude (m) of value 0, y: m per step, z: altitude (m) the haze thins out above
    uvec4 fogPoolTop[256];
    // Ice and hoarfrost (D-W25) in altitude bands: x: ice on still water (m), y: on flowing water (m), z: frost 0..1, w: icicles 0..1.
    vec4 frostRange; // x: altitude (m) of band 0, y: band step (m), z: ice that carries (m), w: 1 = any ice or frost
    vec4 frostBands[8];
    vec4 aurora;     // northern lights (D-W27), see aurora.glsl
    vec4 auroraAxis;
    vec4 optics;     // rainbows and halos (D-W28): x: rainbow, y: halo strength, z: diamond dust 0..1, w: dew 0..1 (D-W32)
    // Clouds of single mountains (D-W31), see mountainclouds.glsl.
    vec4 mountainGrid;     // xy: world xz (m) of cell (0, 0), z: cells per m, w: strength of the bands
    vec4 mountainRange;    // x: altitude (m) of value 0, y: m per step, z: altitude of the valleys, w: relief (m)
    vec4 mountainWind;     // x: banner length (m), y: strength of the banners, z: visible terrain (m)
    vec4 mountainPeaks[6]; // xyz: summit (world m), w: strength; farthest first, w = 0 ends the list
    uvec4 mountainHeight[144]; // ground, 48 x 48 cells of 8 bits (MountainClouds::packed)
    vec4 fireflies[40];    // D-W32: xyz relative to the camera (m), w: light 0..1; w = 0 ends the list (placemood.glsl)
    // Wind and terrain (D-W34), see windMeanAt in weather.glsl.
    vec4 windGrid;         // xy: world xz (m) of point (0, 0), z: points per m (0 = the region's wind everywhere)
    vec4 windHere;         // xy: mean wind at the camera (m/s, x/z), zw: wind of the first and of full blowing snow
    vec4 snowDrift;        // blowing snow: xy: distance it has run (m, x/z), z: strength, w: height of the layer (m)
    uvec4 windPoints[36];  // 12 x 12 local mean winds, two half floats each (TerrainWind::packed)
    // Hail and struck trees (D-W35), see hail.glsl.
    vec4 hailOffset;       // xyz: offset of the particle field (cells), w: range (m)
    vec4 hail;             // x: stones per cell 0..1, y: cover of open ground 0..1, z: radius (m), w: fall speed (m/s)
    vec4 struck;           // x: seconds since the bolt, y: sparks 0..1, z: cell of the hail field (m), w: share of the wind
    // Falling leaves (D-W36), see leaves.glsl.
    vec4 leafOffset;       // xyz: offset of the moving grid (cells), w: share of its cells that can hold a leaf (0 = none)
    vec4 leafLook;         // x: cell (m), y: leaf size (m), z: range (m), w: strength (0 = off)
    vec4 leafSpeed;        // x: fall speed (m/s), y: share of the wind they take up, z: leaves on the ground can fly 0..1
    vec4 leafRun;          // xy: distance (m) the leaves on the ground have run, z: 1 = petals instead of leaves (D-W37)
    // Spring air (D-W37), see springair.glsl.
    vec4 seedOffset;       // xyz: offset of the seeds' grid (cells), w: cell (m)
    vec4 springAir;        // x: seeds 0..1, y: pollen 0..1
    // Summer heat (D-W38), see heat.glsl.
    vec4 heat;       // x: shimmer 0.., y: height of the eye above the ground (m), z: deflection at full strength (rad)
    vec4 devil;      // dust devil: xyz: foot from the camera (m), w: strength 0..1
    vec4 devilShape; // x: radius (m), y: height (m), z: turn (rad), w: seed
    vec4 devilColor; // rgb: dust (linear)
    // After the rain (D-W39), see afterrain.glsl.
    vec4 after;      // x: water dripping from crowns and eaves 0.., y: 1 = the ground dries in patches, z: damp ground under crowns 0..1, w: steam 0..
    // Night sky (D-W41), see nightsky.glsl.
    vec4 nightLook;  // x: brightness of the Milky Way, y: starlight on the ground, z: what the moonlight leaves of faint stars 0..1
    vec4 meteorFrom; // shooting star: xyz: direction where it lights up, w: way of its head 0..1, up to 2: its train fades
    vec4 meteorTo;   // xyz: direction where it ends, w: brightness (0 = none)
    // Sandstorms (D-W42), see sandstorm.glsl.
    vec4 dust;       // x: m the front is past the camera (< 0: still ahead), yz: direction it moves in (x/z), w: strength (0 = none)
    vec4 dustShape;  // x: height (m), y: extinction at the ground (1/m), z: extinction above, w: altitude of the ground (m)
    vec4 dustBody;   // x: length (m), y: share of the dust behind the storm, z: m the camera is beside its middle, w: width (m)
    vec4 dustColor;  // rgb: single scattering color, w: loose sand for the streaks on the ground 0..
    vec4 dustHere;   // x: optical depth straight up from the camera, y: time (s), z: speed (m/s), w: scale height at the ground (m)
    // Tornadoes and waterspouts (D-W43), see tornado.glsl.
    vec4 twister;      // xyz: foot from the camera (m), w: strength (0 = none)
    vec4 twisterShape; // x: radius at the ground (m), y: below the cloud, z: how far it has come down 0..1, w: spin (rad)
    vec4 twisterLook;  // rgb: color of the dust, w: 0 over land, 1 over water
    vec4 twisterLean;  // xy: the top is ahead of the foot (per m of height), z: dust 0..1, w: swing of the funnel (m)
    vec4 twisterWind;  // x: m/s at its edge (> 0: counterclockwise from above), y: radius (m), z: reach of the wind (m)
    vec4 twisterTop;   // xy: where it meets the cloud (world xz, m)
    // Sheet lightning on the horizon (D-W53), see farstorm.glsl.
    vec4 farStorm; // xy: direction towards it (x/z), z: distance (m), w: brightness of the flash (0 = none)
    vec4 farFlash; // x: seed, yz: place of the flash in the cloud (m across, m above the sea), w: haze 0..1
    vec4 signs;    // x: blossoms closed 0..1 (at night, before rain)
    // Hurricane (D-W54), see hurricane.glsl.
    vec4 hurricane;     // xy: its middle (world xz, m), z: m from there to the strongest wind, w: strength (0 = none)
    vec4 hurricaneLook; // x: 1 counterclockwise, -1 clockwise, y: turn of the rain bands (rad), z: reach of the clouds (m), w: how clear the eye is
    vec4 tide;          // x: sea level now, y: so high the ebb has left it wet (m), z: 0..1 how wet (D-W56), w: unused
    vec4 eclipse;       // x: share of the sun left free, y: 0..1 total (dusk, corona), z: share of the moon in the shadow (D-W57), w: disc of the sun over its dimmed light
} A;
const int FRONT_SIZE = 64; // FrontProfile::SIZE
const int PHENO_BANDS = 8; // PhenologyProfile::SIZE

// Phenology at an altitude (m), interpolated between the bands (D-W17). `spread` in -1..1 (e.g. a hash per tree)
// shifts the altitude by up to phenoBands.z meters, so neighbors do not turn on the same day.
// plants: x leaf cover of deciduous trees, y autumn color, z blossom, w brown grass;
// ground: x leaf litter depth (m) under deciduous canopy, y litter age (years), z leaf-out, w drought.
void phenologyAt(float altitudeM, float spread, out vec4 plants, out vec4 ground) {
    float c = clamp((altitudeM + spread * A.phenoBands.z - A.phenoBands.x) / A.phenoBands.y, 0.0, float(PHENO_BANDS - 1));
    int i = min(int(c), PHENO_BANDS - 2);
    float f = c - float(i);
    plants = mix(A.phenoPlants[i], A.phenoPlants[i + 1], f);
    ground = mix(A.phenoGround[i], A.phenoGround[i + 1], f);
}

// Ice and hoarfrost at an altitude (m), see A.frostBands (D-W25).
vec3 frostAt(float altitudeM) {
    if (A.frostRange.w == 0.0) return vec3(0.0);
    float c = clamp((altitudeM - A.frostRange.x) / A.frostRange.y, 0.0, float(PHENO_BANDS - 1));
    int i = min(int(c), PHENO_BANDS - 2);
    return mix(A.frostBands[i], A.frostBands[i + 1], c - float(i)).xyz;
}
// Icicles 0..1 (D-W26).
float icicleAt(float altitudeM) {
    if (A.frostRange.w == 0.0) return 0.0;
    float c = clamp((altitudeM - A.frostRange.x) / A.frostRange.y, 0.0, float(PHENO_BANDS - 1));
    int i = min(int(c), PHENO_BANDS - 2);
    return mix(A.frostBands[i].w, A.frostBands[i + 1].w, c - float(i));
}
// Ice (m) on water with the given material flags.
float waterIce(float altitudeM, uint flags) {
    if ((flags & (MAT_FREEZES | MAT_FLOWS)) == 0u) return 0.0;
    vec3 f = frostAt(altitudeM);
    return (flags & MAT_FLOWS) != 0u ? f.y : f.x;
}

layout(set = 0, binding = 16, rgba16f) uniform image2D transmittanceLut;
layout(set = 0, binding = 17, rgba16f) uniform image2D skyViewLut;
// Volumetric light at half resolution (volumetric.comp): rgb in-scattered light, a: transmittance (ping-pong).
layout(set = 0, binding = 18, rgba16f) uniform image2D volumeLight[2];
// Ray-traced shadow map of the main light for the volumetric samples (sun_shadow.comp): x: light-space depth of the
// first occluder (-1e30 none, 1e30 fully shadowed), yz: world cell the texel holds (toroidal addressing).
layout(set = 0, binding = 19, rgba32f) uniform image2D sunShadowMap;
const ivec2 SUN_SHADOW_SIZE = ivec2(512, 512);

const ivec2 TRANSMITTANCE_SIZE = ivec2(256, 64);
const ivec2 SKY_VIEW_SIZE = ivec2(192, 108);
const float PI = 3.14159265359;

// ---------------------------------------------------------------------------------------
// Geometry and media
// ---------------------------------------------------------------------------------------

float groundRadius() { return A.planet.x; }
float topRadius() { return A.planet.y; }
float cameraRadius() { return A.planet.x + A.planet.z; }

bool rayHitsGround(float r, float mu) {
    return mu < 0.0 && r * r * (mu * mu - 1.0) + groundRadius() * groundRadius() >= 0.0;
}
float distanceToTop(float r, float mu) {
    return max(-r * mu + sqrt(max(r * r * (mu * mu - 1.0) + topRadius() * topRadius(), 0.0)), 0.0);
}
float distanceToGround(float r, float mu) {
    return max(-r * mu - sqrt(max(r * r * (mu * mu - 1.0) + groundRadius() * groundRadius(), 0.0)), 0.0);
}

struct AirSample {
    vec3 scatterR; // Rayleigh scattering
    float scatterM; // Mie scattering
    vec3 extinction;
};
AirSample airAt(float altitude) {
    float h = max(altitude, 0.0);
    float dR = exp(-h / A.rayleigh.w);
    float dM = exp(-h / A.mie.z);
    float dO = max(0.0, 1.0 - abs(h - A.ozone.w) / A.planet.w);
    AirSample s;
    s.scatterR = A.rayleigh.rgb * dR;
    s.scatterM = A.mie.x * dM;
    s.extinction = s.scatterR + (A.mie.x + A.mie.y) * dM + A.ozone.rgb * dO;
    return s;
}

float phaseRayleigh(float c) { return 3.0 / (16.0 * PI) * (1.0 + c * c); }
float phaseMie(float c, float g) { // Cornette-Shanks
    float g2 = g * g;
    return 3.0 / (8.0 * PI) * (1.0 - g2) * (1.0 + c * c) / ((2.0 + g2) * pow(max(1.0 + g2 - 2.0 * g * c, 1e-4), 1.5));
}
float phaseHG(float c, float g) {
    float g2 = g * g;
    return (1.0 - g2) / (4.0 * PI * pow(max(1.0 + g2 - 2.0 * g * c, 1e-4), 1.5));
}

void atmoBasis(vec3 n, out vec3 t, out vec3 b) {
    t = normalize(abs(n.y) < 0.99 ? cross(n, vec3(0, 1, 0)) : cross(n, vec3(1, 0, 0)));
    b = cross(n, t);
}

// ---------------------------------------------------------------------------------------
// LUT parametrizations (Bruneton for the transmittance, Hillaire for the sky view)
// ---------------------------------------------------------------------------------------

vec2 transmittanceUv(float r, float mu) {
    float H = sqrt(topRadius() * topRadius() - groundRadius() * groundRadius());
    float rho = sqrt(max(r * r - groundRadius() * groundRadius(), 0.0));
    float d = distanceToTop(r, mu);
    float dMin = topRadius() - r, dMax = rho + H;
    return vec2((d - dMin) / max(dMax - dMin, 1e-3), rho / H);
}
void transmittanceParams(vec2 uv, out float r, out float mu) {
    float H = sqrt(topRadius() * topRadius() - groundRadius() * groundRadius());
    float rho = H * uv.y;
    r = sqrt(rho * rho + groundRadius() * groundRadius());
    float dMin = topRadius() - r, dMax = rho + H;
    float d = dMin + uv.x * (dMax - dMin);
    mu = d <= 0.0 ? 1.0 : clamp((H * H - rho * rho - d * d) / (2.0 * r * d), -1.0, 1.0);
}

vec3 loadTransmittance(ivec2 p) { return imageLoad(transmittanceLut, clamp(p, ivec2(0), TRANSMITTANCE_SIZE - 1)).rgb; }
// Transmittance from radius r along mu to the top of the atmosphere (0 when the ray hits the ground).
vec3 transmittanceToTop(float r, float mu) {
    if (rayHitsGround(r, mu)) return vec3(0.0);
    vec2 p = transmittanceUv(r, mu) * vec2(TRANSMITTANCE_SIZE) - 0.5;
    ivec2 i = ivec2(floor(p));
    vec2 f = p - vec2(i);
    return mix(mix(loadTransmittance(i), loadTransmittance(i + ivec2(1, 0)), f.x),
               mix(loadTransmittance(i + ivec2(0, 1)), loadTransmittance(i + ivec2(1, 1)), f.x), f.y);
}

// Sky view LUT: x = azimuth relative to the sun (squared towards the sun side), y = zenith angle, compressed
// towards the horizon (where the sky changes fastest).
void skyViewParams(vec2 uv, float r, out float viewMu, out float lightViewCos) {
    float vHorizon = sqrt(max(r * r - groundRadius() * groundRadius(), 0.0));
    float beta = acos(clamp(vHorizon / r, -1.0, 1.0));
    float zenithHorizon = PI - beta;
    if (uv.y < 0.5) {
        float c = 1.0 - 2.0 * uv.y;
        c = 1.0 - c * c;
        viewMu = cos(zenithHorizon * c);
    } else {
        float c = uv.y * 2.0 - 1.0;
        viewMu = cos(zenithHorizon + beta * c * c);
    }
    float x = uv.x * uv.x;
    lightViewCos = -(x * 2.0 - 1.0);
}
vec2 skyViewUv(float r, float viewMu, float lightViewCos) {
    float vHorizon = sqrt(max(r * r - groundRadius() * groundRadius(), 0.0));
    float beta = acos(clamp(vHorizon / r, -1.0, 1.0));
    float zenithHorizon = PI - beta;
    float angle = acos(clamp(viewMu, -1.0, 1.0));
    vec2 uv;
    if (angle <= zenithHorizon) {
        float c = 1.0 - angle / zenithHorizon;
        uv.y = (1.0 - sqrt(max(c, 0.0))) * 0.5;
    } else {
        float c = (angle - zenithHorizon) / max(beta, 1e-5);
        uv.y = sqrt(clamp(c, 0.0, 1.0)) * 0.5 + 0.5;
    }
    uv.x = sqrt(clamp(-lightViewCos * 0.5 + 0.5, 0.0, 1.0));
    return uv;
}

vec3 loadSkyView(ivec2 p) {
    p.x = clamp(p.x, 0, SKY_VIEW_SIZE.x - 1);
    p.y = clamp(p.y, 0, SKY_VIEW_SIZE.y - 1);
    return imageLoad(skyViewLut, p).rgb;
}
// Sky radiance (atmosphere only, no sun disc, clouds or stars) towards `rd` seen from the camera.
vec3 skyViewRadiance(vec3 rd) {
    vec2 h = rd.xz, s = A.sunDir.xz;
    float lh = length(h), ls = length(s);
    float lightViewCos = (lh > 1e-4 && ls > 1e-4) ? dot(h, s) / (lh * ls) : 1.0;
    vec2 p = skyViewUv(cameraRadius(), rd.y, lightViewCos) * vec2(SKY_VIEW_SIZE) - 0.5;
    ivec2 i = ivec2(floor(p));
    vec2 f = p - vec2(i);
    return mix(mix(loadSkyView(i), loadSkyView(i + ivec2(1, 0)), f.x),
               mix(loadSkyView(i + ivec2(0, 1)), loadSkyView(i + ivec2(1, 1)), f.x), f.y);
}

// ---------------------------------------------------------------------------------------
// Clouds: one layer at A.clouds.z, cumulus / stratus blended by type, plus thin cirrus high above.
// ---------------------------------------------------------------------------------------

float fbm2(vec2 p, int octaves) {
    float sum = 0.0, amp = 0.5, norm = 0.0;
    for (int i = 0; i < octaves; ++i) {
        sum += valueNoise2(p) * amp;
        norm += amp;
        p = p * 2.03 + vec2(17.3, -9.1);
        amp *= 0.5;
    }
    return sum / norm;
}

// Weather along the front axis at world xz (m, D-W13), interpolated between the profile's samples; beyond its ends
// the last sample holds.
float frontCoord(vec2 xz) {
    float c = dot(xz - A.frontOrigin.xy, A.frontAxis.xy) / A.frontAxis.z + 0.5 * float(FRONT_SIZE - 1);
    return clamp(c, 0.0, float(FRONT_SIZE - 1) - 1e-3);
}

// Lift of the air (m) at world xz over the terrain (D-W23): > 0 windward and over summits, < 0 in the lee; fades out at
// the rim of the map. Only the part beyond the threshold counts (hills have no effect).
float orographicCell(ivec2 c) {
    int i = c.x + c.y * 64;
    return float((A.oroLift[i >> 4][(i >> 2) & 3] >> uint(8 * (i & 3))) & 0xFFu);
}
float orographicLift(vec2 xz) {
    vec2 p = (xz - A.oroGrid.xy) * A.oroGrid.z;
    vec2 rim = min(p, 63.0 - p);
    float fade = clamp(min(rim.x, rim.y) * 0.25, 0.0, 1.0);
    if (fade <= 0.0) return 0.0;
    ivec2 i = ivec2(p);
    vec2 f = p - vec2(i);
    float l = mix(mix(orographicCell(i), orographicCell(i + ivec2(1, 0)), f.x),
                  mix(orographicCell(i + ivec2(0, 1)), orographicCell(i + ivec2(1, 1)), f.x), f.y);
    l = (l - 128.0) * 10.0 * fade; // Orography::LIFT_STEP
    return sign(l) * max(abs(l) - A.oroEffect.x, 0.0);
}

#include "hurricane.glsl"

// Cover, density, cumulus, stratus at world xz: the fronts' profile, shaped by the terrain (Orography::apply).
vec4 frontCloudsAt(vec2 xz) {
    float c = frontCoord(xz);
    int i = int(c);
    vec4 fc = mix(A.frontClouds[i], A.frontClouds[i + 1], c - float(i));
    if (A.oroGrid.w > 0.5) {
        float l = orographicLift(xz);
        if (l > 0.0) {
            float rise = min(l / A.oroEffect.y, 1.0) * A.oroEffect.w * min(fc.x * 5.0, 1.0);
            fc.xy += (1.0 - fc.xy) * vec2(rise, 0.5 * rise);
            fc.w += 0.6 * rise;
        } else if (l < 0.0) {
            float sink = min(-l / A.oroEffect.z, 1.0);
            fc.xy *= vec2(1.0 - 0.85 * sink, 1.0 - 0.5 * sink);
        }
    }
    if (A.hurricane.w > 0.0) fc = hurricaneClouds(xz, fc);
    return fc;
}
vec4 frontMoreAt(vec2 xz) {
    float c = frontCoord(xz);
    int i = int(c);
    vec4 m = mix(A.frontMore[i], A.frontMore[i + 1], c - float(i));
    if (A.oroGrid.w > 0.5 && m.y > 0.0) {
        float l = orographicLift(xz);
        m.y = min(m.y * (l > 0.0 ? 1.0 + min(l / A.oroRain.x, 1.0) : 1.0 - min(-l / A.oroRain.y, 0.95)), 1.0);
    }
    if (A.hurricane.w > 0.0) m.xy = hurricaneMore(xz, m.xy);
    return m;
}

// Share of the sky covered by clouds 0..1 at world xz (meters): the weather map of the cloud layer.
// `soft` widens the cumulus edge band (the volume grows domes from it: tall in the middle, low at the rim).
// `fc` = frontCloudsAt(xz): cover, density, cumulus, stratus here (fronts D-W13, terrain D-W23).
float cloudCoverage(vec2 xz, vec4 fc, int octaves, float soft) {
    float cover = fc.x, funnel = 0.0;
    if (A.twister.w > 0.0) { // a funnel always hangs from a cloud (D-W43)
        vec2 d = xz - A.twisterTop.xy;
        funnel = A.twister.w * exp(-dot(d, d) / (700.0 * 700.0));
    }
    if (cover <= 0.001) return funnel;
    vec2 p = xz + A.wind.xy;
    float wCu = fc.z, wSt = fc.w;
    float d = 0.0;
    if (wCu > 0.001) {
        // Puffy heaps: a broad shape modulated by finer billows (slowly evolving).
        float n = fbm2(p / 2200.0 + vec2(A.cloudType.w * 0.0004, 0.0), octaves);
        float lo = 0.82 - cover * 0.62, hi = 0.9 - cover * 0.5;
        d += wCu * smoothstep(lo - (hi - lo) * soft, hi + (hi - lo) * soft, n);
    }
    if (wSt > 0.001) {
        // Flat sheets: low frequency, soft threshold, mostly closed at high cover.
        float n = fbm2(p / vec2(9000.0, 5000.0), max(octaves - 2, 2));
        d += wSt * smoothstep(0.9 - cover * 0.95, 1.2 - cover * 0.9, n);
    }
    return max(clamp(d / max(wCu + wSt, 1e-3), 0.0, 1.0), funnel);
}
// Cloud optical density 0..1 at a point of the cloud layer (world xz in meters).
float cloudCoverage(vec2 xz, int octaves, float soft) { return cloudCoverage(xz, frontCloudsAt(xz), octaves, soft); }
float cloudDensity(vec2 xz, int octaves, float soft) {
    vec4 fc = frontCloudsAt(xz);
    return cloudCoverage(xz, fc, octaves, soft) * fc.y;
}
float cloudDensity(vec2 xz, int octaves) { return cloudDensity(xz, octaves, 0.0); }

// Altitude of the cloud layer's mid plane (rendering and shadows).
float cloudPlane() { return A.clouds.z + A.clouds.w * 0.3; }

// Sun and moon light arriving at altitude `alt`, colored by the atmosphere (clouds stay lit red after the sun
// has set for the viewer on the ground).
vec3 sunAtAltitude(float alt) {
    return A.sunIlluminance.rgb * transmittanceToTop(groundRadius() + max(alt, 1.0), A.sunDir.y);
}
vec3 moonAtAltitude(float alt) {
    return A.moonIlluminance.rgb * A.moonDir.w * transmittanceToTop(groundRadius() + max(alt, 1.0), A.moonDir.y);
}
vec3 lightAtAltitude(float alt) { return sunAtAltitude(alt) + moonAtAltitude(alt); }

// Diffuse light under / inside a cloud deck (overcast skies).
vec3 cloudAmbient() {
    float alt = cloudPlane();
    vec3 zenith = skyViewRadiance(vec3(0.0, 1.0, 0.0));
    vec3 lit = sunAtAltitude(alt) * max(A.sunDir.y + 0.05, 0.0) + moonAtAltitude(alt) * max(A.moonDir.y, 0.0);
    // Diffuse transmission through the deck: thick, dense clouds (rain, storm) let little light through.
    float deck = mix(1.0, 1.0 / (1.0 + A.clouds.y * A.clouds.w / 400.0), A.clouds.x);
    return (lit * 0.35 + zenith * 0.5) * deck + A.airglow.rgb * 4.0;
}

const vec3 LIGHTNING_COLOR = vec3(0.85, 0.88, 1.0);

// rgb radiance, a coverage of the cloud layer seen along `rd` from the camera.
vec4 cloudLayer(vec3 rd, vec3 camWorld, int octaves) {
    float cloudAlt = cloudPlane();
    float h = cloudAlt - camWorld.y;
    if (rd.y < 0.01 || h <= 0.0 || A.frontAxis.w <= 0.001) return vec4(0.0);
    float t = h / rd.y;
    vec2 xz = camWorld.xz + rd.xz * t;
    float d = cloudDensity(xz, octaves);
    float fade = exp(-t * 2.5e-5); // distant clouds fade into the sky
    float alpha = clamp(d * 1.4, 0.0, 1.0) * fade;
    if (alpha <= 0.001) return vec4(0.0);
    vec3 sunAtCloud = sunAtAltitude(cloudAlt), moonAtCloud = moonAtAltitude(cloudAlt);
    bool sunLit = luminance(sunAtCloud) >= luminance(moonAtCloud);
    vec3 L = sunLit ? A.sunDir.xyz : A.moonDir.xyz;
    // Self-shadowing: density a bit towards the light.
    vec2 toLight = L.xz / max(L.y, 0.15) * A.clouds.w * 0.35;
    float dl = cloudDensity(xz + toLight, max(octaves - 2, 2));
    float thick = A.clouds.w / 300.0;
    float lightT = exp(-(dl * 1.2 + d * 0.8) * thick);
    float c = dot(rd, L);
    vec3 lit = (sunLit ? sunAtCloud : moonAtCloud) * lightT * (0.3 + 0.8 * phaseHG(c, 0.6));
    vec3 col = lit + cloudAmbient() * (1.0 - 0.45 * d);
    // Lightning lights the clouds from inside, strongest above the strike (D-W6).
    float nearBolt = exp(-length(xz - (camWorld.xz + A.lightning.xz)) / 1800.0);
    col += LIGHTNING_COLOR * A.storm.y * (1.0 + 6.0 * nearBolt) * d;
    return vec4(col, alpha);
}

#include "optics.glsl"

vec4 cirrusLayer(vec3 rd, vec3 camWorld) {
    if (rd.y < 0.01) return vec4(0.0);
    float alt = 8500.0;
    float t = (alt - camWorld.y) / rd.y;
    float w = frontMoreAt(camWorld.xz + rd.xz * t).x; // cirrus run ahead of a warm front (D-W13)
    if (w <= 0.001) return vec4(0.0);
    vec2 p = camWorld.xz + rd.xz * t + A.wind.xy * 1.5;
    // Streaks along the wind.
    vec2 dir = normalize(A.wind.xy + vec2(1e-3, 0.0));
    vec2 q = vec2(dot(p, dir), dot(p, vec2(-dir.y, dir.x)));
    float n = fbm2(q / vec2(7000.0, 2200.0), 4) * 0.7 + fbm2(p / 2500.0, 2) * 0.3;
    // Much cirrus closes to an even veil (cirrostratus ahead of a warm front, D-W28).
    float veil = smoothstep(0.35, 0.85, w);
    float alpha = w * 0.3 * smoothstep(mix(0.5, 0.05, veil), 0.8, n) * exp(-t * 2.0e-5);
    if (alpha <= 0.001) return vec4(0.0);
    vec3 col = lightAtAltitude(alt) * (0.2 + 0.5 * phaseHG(dot(rd, U.sunDir.xyz), 0.7)) + cloudAmbient() * 0.5;
    // Halo (D-W28): in an even veil of ice crystals, as it runs ahead of a warm front; heaped clouds hide the light.
    if (veil > 0.0) col += lightAtAltitude(alt) * haloPhase(rd, U.sunDir.xyz, 0.0) * (veil * A.optics.y);
    return vec4(col, alpha);
}

// Transmittance of the main light through the cloud layer at a world point (moving cloud shadows).
float dustShadow(vec3 worldMeters);
float eyeWallShadow(vec3 worldMeters, vec3 L);
float cloudShadow(vec3 worldMeters) {
    vec3 L = U.sunDir.xyz;
    float cloudAlt = cloudPlane(), dust = dustShadow(worldMeters); // sandstorm (D-W42)
    if (worldMeters.y >= cloudAlt || A.frontAxis.w <= 0.001) return dust;
    vec2 xz = worldMeters.xz + L.xz / max(L.y, 0.08) * (cloudAlt - worldMeters.y);
    // Same coverage as the volumetric clouds (D-W12), so shadows match the clouds in the sky.
    float d = cloudDensity(xz, 3, A.cloudMapParams.x > 0.5 ? 1.5 : 0.0);
    return exp(-d * A.clouds.w / 300.0) * dust * (A.hurricaneLook.w > 0.0 ? eyeWallShadow(worldMeters, L) : 1.0);
}

// ---------------------------------------------------------------------------------------
// Volumetric clouds (D-W12)
// ---------------------------------------------------------------------------------------
// clouds.comp marches the cloud layer for every direction around the camera into a map (a sixteenth of the texels per
// frame, blended over frames). Clouds are kilometers away, so a direction map is valid for the whole frame and every
// ray that looks at the sky: primary rays, reflections, indirect rays. The map covers the whole sphere (D-W21): from
// inside or above the layer the clouds lie below the horizon too; below the layer that half stays empty (and cheap).

// rgb: in-scattered light (premultiplied, faded with distance), a: coverage (1 - transmittance, faded).
// Two maps (ping-pong with the frame's buffer index): clouds_advect.comp carries last frame's map into this
// frame's one, moved with the drift and the camera, then clouds.comp marches a sixteenth of it anew.
layout(set = 0, binding = 27, rgba16f) uniform image2D cloudMap[2];
const ivec2 CLOUD_MAP_SIZE = ivec2(1536, 768);

// Direction <-> map: u = azimuth, v = 0.5 + 0.5 * sign(y) * sqrt(|y|) (more texels near the horizon; the upper half
// has the resolution of the former upper-hemisphere map).
vec2 cloudMapCoord(vec3 rd) {
    float y = clamp(rd.y, -1.0, 1.0);
    return vec2(atan(rd.z, rd.x) * (0.5 / PI) + 0.5, 0.5 + 0.5 * sign(y) * sqrt(abs(y)));
}
vec3 cloudMapDir(vec2 uv) {
    float s = uv.y * 2.0 - 1.0;
    float y = s * abs(s), h = sqrt(max(1.0 - y * y, 0.0));
    float a = (uv.x - 0.5) * 2.0 * PI;
    return vec3(cos(a) * h, y, sin(a) * h);
}
ivec2 cloudMapWrap(ivec2 p) {
    return ivec2((p.x % CLOUD_MAP_SIZE.x + CLOUD_MAP_SIZE.x) % CLOUD_MAP_SIZE.x, clamp(p.y, 0, CLOUD_MAP_SIZE.y - 1));
}
vec4 cloudMapTexel(ivec2 p) { return imageLoad(cloudMap[curBuf()], cloudMapWrap(p)); }
vec4 cloudMapBilinear(vec2 p) {
    ivec2 i = ivec2(floor(p));
    vec2 f = p - vec2(i);
    return mix(mix(cloudMapTexel(i), cloudMapTexel(i + ivec2(1, 0)), f.x),
               mix(cloudMapTexel(i + ivec2(0, 1)), cloudMapTexel(i + ivec2(1, 1)), f.x), f.y);
}
// Last frame's map, Catmull-Rom (clouds_advect.comp): resampling every frame with bilinear weights would blur the
// clouds more the further they drift; the cubic keeps them sharp, clamped to the 2 x 2 neighbours against ringing.
vec4 cloudMapPrevTexel(ivec2 p) { return imageLoad(cloudMap[prevBuf()], cloudMapWrap(p)); }
vec4 cloudMapPrevCubic(vec2 p) {
    ivec2 i = ivec2(floor(p));
    vec2 f = p - vec2(i);
    vec2 f2 = f * f, f3 = f2 * f;
    vec2 w0 = -0.5 * f3 + f2 - 0.5 * f, w1 = 1.5 * f3 - 2.5 * f2 + 1.0;
    vec2 w2 = -1.5 * f3 + 2.0 * f2 + 0.5 * f, w3 = 0.5 * f3 - 0.5 * f2;
    float wx[4] = float[](w0.x, w1.x, w2.x, w3.x), wy[4] = float[](w0.y, w1.y, w2.y, w3.y);
    vec4 sum = vec4(0.0), lo = vec4(1e30), hi = vec4(-1e30);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) {
            vec4 t = cloudMapPrevTexel(i + ivec2(x - 1, y - 1));
            sum += t * (wx[x] * wy[y]);
            if (x >= 1 && x <= 2 && y >= 1 && y <= 2) {
                lo = min(lo, t);
                hi = max(hi, t);
            }
        }
    return clamp(sum, lo, hi);
}
// Four bilinear taps half a texel apart (a tent two texels wide): hides the remaining per-texel noise of the march.
vec4 sampleCloudMap(vec3 rd) {
    vec2 p = cloudMapCoord(rd) * vec2(CLOUD_MAP_SIZE) - 0.5;
    return 0.25 * (cloudMapBilinear(p + vec2(-0.5, -0.5)) + cloudMapBilinear(p + vec2(0.5, -0.5)) +
                   cloudMapBilinear(p + vec2(-0.5, 0.5)) + cloudMapBilinear(p + vec2(0.5, 0.5)));
}

float fbm3(vec3 p, int octaves) {
    float sum = 0.0, amp = 0.5, norm = 0.0;
    for (int i = 0; i < octaves; ++i) {
        sum += valueNoise3(p) * amp;
        norm += amp;
        p = p * 2.07 + vec3(11.7, -5.3, 7.9);
        amp *= 0.5;
    }
    return sum / norm;
}

// Cloud density 0..1 at a world point (m). `hf`: height in the layer 0..1. The coverage map sets where clouds are;
// cumulus grow taller where the coverage is high (flat base, rounded tops), stratus form a deck in the lower part;
// 3D noise erodes billows into the shape, the detail octave frays the edges.
float cloudVolumeDensity(vec3 p, float hf, bool detail) {
    vec4 fc = frontCloudsAt(p.xz);
    float cov = cloudCoverage(p.xz, fc, detail ? 5 : 3, 1.5);
    if (cov <= 0.0) return 0.0;
    float wCu = fc.z, wSt = fc.w;
    float base = smoothstep(0.0, 0.07, hf);
    vec3 q = vec3(p.x + A.wind.x, p.y, p.z + A.wind.y);
    float erosion = A.cloudShape.z;
    float n = fbm3(q / A.cloudShape.x + vec3(0.0, A.cloudType.w * 0.002, 0.0), 3);
    float cu = cov - hf * hf * 1.1;
    // Decks are thicker and thinner in broad patches: thin spots let more light through from above.
    float nDeck = valueNoise2(q.xz / (4.0 * A.cloudShape.x)) * 2.0 - 1.0;
    float st = cov - smoothstep(0.1, 0.3 + 0.18 * nDeck + 0.08 * n, hf);
    float d = (wCu * cu + wSt * st) / max(wCu + wSt, 1e-3) * base;
    if (d <= 0.0) return 0.0;
    d -= erosion * (0.5 - 0.5 * n) * (1.0 - 0.5 * d);
    if (detail && d > 0.0 && d < 0.4) {
        float nd = valueNoise3(q / A.cloudShape.y + vec3(A.cloudType.w * 0.01, 0.0, 0.0));
        d -= 0.35 * erosion * (0.5 - 0.5 * nd) * (1.0 - d);
    }
    // Real clouds have a crisp edge: the density rises within a short distance of the boundary.
    return smoothstep(0.0, 0.1, d) * fc.y; // times the local cloud density (thin veils to dense storm clouds)
}

// Distances along `rd` from radius `r` (planet center) to the sphere of radius `R`: x near, y far (-1 none).
vec2 sphereHits(float r, float mu, float R) {
    float disc = r * r * (mu * mu - 1.0) + R * R;
    if (disc < 0.0) return vec2(-1.0);
    float s = sqrt(disc);
    return vec2(-r * mu - s, -r * mu + s);
}

// The part [x, y] of the ray from the camera along `rd` that runs through the cloud layer (spherical shells, so clouds
// near the horizon sit at their real distance), from below, inside or above the layer (D-W21). False if none.
bool cloudSegment(vec3 rd, vec3 camW, out float t0, out float t1) {
    float R = groundRadius(), r = R + max(camW.y, 1.0), mu = rd.y;
    float base = A.clouds.z, top = A.clouds.z + A.clouds.w;
    vec2 hb = sphereHits(r, mu, R + base), ht = sphereHits(r, mu, R + top);
    t0 = -1.0;
    t1 = -1.0;
    if (camW.y < base) {
        // Below: rays that rise into the base (looking down, the ground comes first).
        if (mu < 0.0 || hb.y < 0.0) return false;
        t0 = hb.y;
        t1 = ht.y;
    } else if (camW.y < top) {
        // Inside: up to where the ray leaves through the top, or through the base when it looks down.
        t0 = 0.0;
        t1 = hb.x > 0.0 ? hb.x : ht.y;
    } else {
        // Above: rays that sink into the top (a sea of clouds below), out through the base or back through the top.
        if (ht.x <= 0.0) return false;
        t0 = ht.x;
        t1 = hb.x > 0.0 ? hb.x : ht.y;
    }
    t1 = min(t1, t0 + 20000.0); // grazing rays: the far part is lost in the haze anyway
    return t1 > t0;
}

// Marches the cloud layer along `rd` from the camera (world altitude `camY`). `jitter` 0..1 offsets the samples
// (blended over frames).
vec4 marchClouds(vec3 rd, vec3 camW, float jitter) {
    if (A.frontAxis.w <= 0.001) return vec4(0.0);
    float R = groundRadius(), r = R + max(camW.y, 1.0);
    float base = A.clouds.z;
    float t0, t1;
    if (!cloudSegment(rd, camW, t0, t1)) return vec4(0.0);
    // Distant clouds fade into the sky like the flat layer did.
    if (exp(-t0 * 2.5e-5) < 0.02) return vec4(0.0);

    // Steps no longer than a cloud edge is soft, so grazing rays through kilometers of layer take more of them;
    // empty stretches are crossed with double steps.
    int steps = int(A.cloudMapParams.x);
    float dt = clamp((t1 - t0) / float(steps), 15.0, 90.0);
    int maxSteps = steps * 4;
    float sigmaMax = A.cloudMapParams.z; // the density already carries the local cloud density
    vec3 sunAt = sunAtAltitude(base + 0.5 * A.clouds.w), moonAt = moonAtAltitude(base + 0.5 * A.clouds.w);
    bool sunLit = luminance(sunAt) >= luminance(moonAt);
    vec3 Ld = sunLit ? A.sunDir.xyz : A.moonDir.xyz;
    vec3 lightCol = sunLit ? sunAt : moonAt;
    float c = dot(rd, Ld);
    // Two-lobe phase function: strong forward peak (silver lining) and some back scattering.
    float phases[3] = float[](mix(phaseHG(c, -0.25), phaseHG(c, 0.8), 0.7), mix(phaseHG(c, -0.12), phaseHG(c, 0.4), 0.7),
                              mix(phaseHG(c, -0.06), phaseHG(c, 0.2), 0.7));
    vec3 zenith = skyViewRadiance(vec3(0.0, 1.0, 0.0));
    vec3 horizonSky = skyViewRadiance(normalize(vec3(rd.x, 0.05, rd.z) + vec3(1e-4, 0.0, 0.0)));
    int lightSteps = int(A.cloudMapParams.w);
    float lightLen = A.cloudShape.w * A.clouds.w;

    vec3 L = vec3(0.0);
    float T = 1.0, tWeighted = 0.0, wSum = 0.0;
    float t = t0 + jitter * dt;
    for (int i = 0; i < maxSteps && t < t1; ++i) {
        vec3 p = camW + rd * t;
        // Height above the curved ground.
        float alt = length(vec3(0.0, r, 0.0) + rd * t) - R;
        float hf = (alt - base) / A.clouds.w;
        float dens = cloudVolumeDensity(p, hf, true);
        if (dens <= 0.0) {
            t += 2.0 * dt;
            continue;
        }
        float sigma = dens * sigmaMax;
        // Optical depth towards the light (a few samples, growing steps, coarse density).
        float tau = 0.0;
        for (int j = 0; j < lightSteps; ++j) {
            float a = float(j) / float(lightSteps), b = float(j + 1) / float(lightSteps);
            float tl = lightLen * 0.5 * (a * a + b * b);
            float dl = lightLen * (b * b - a * a);
            vec3 pl = p + Ld * tl;
            float hfl = hf + Ld.y * tl / A.clouds.w;
            if (hfl > 1.0) break;
            tau += cloudVolumeDensity(pl, hfl, false) * sigmaMax * dl;
        }
        // Multiple scattering as octaves with less extinction and a wider phase (Wrenninge, Hillaire 2016).
        vec3 sun = vec3(0.0);
        float aK = 1.0, bK = 1.0;
        for (int k = 0; k < 3; ++k) {
            sun += lightCol * (aK * phases[k] * exp(-bK * tau));
            aK *= 0.55;
            bK *= 0.3;
        }
        // Diffuse light of the many further scatterings: isotropic, fades with the depth towards the light (D-W22).
        sun += lightCol * (A.cloudLight.x / (4.0 * PI)) * exp(-A.cloudLight.y * tau);
        // Sky light: from above near the top, darker towards the base; a little ground bounce from below.
        float h01 = clamp(hf, 0.0, 1.0);
        vec3 amb = mix(horizonSky * 0.6, zenith * 1.1, h01) * mix(0.4, 1.0, h01) +
                   lightCol * max(Ld.y, 0.0) * 0.012 * (1.0 - h01);
        vec3 S = sigma * (sun + amb);
        float stepT = exp(-sigma * dt);
        vec3 Sint = S * (1.0 - stepT) / max(sigma, 1e-7);
        L += T * Sint;
        float w = T * (1.0 - stepT);
        tWeighted += w * t;
        wSum += w;
        T *= stepT;
        if (T < 0.01) break;
        t += dt;
    }
    if (wSum <= 0.0) return vec4(0.0);
    float fade = exp(-(tWeighted / wSum) * 2.5e-5);
    return vec4(L * fade, (1.0 - T) * fade);
}

// Clouds seen along `rd` (rgb premultiplied, a coverage): the volumetric map where it applies, else the flat layer.
// Below the layer the map's lower half is empty: fade at the horizon instead of blending with it.
vec4 cloudsAlong(vec3 rd, vec3 camWorld, int octaves) {
    if (A.cloudMapParams.x < 0.5) {
        vec4 cl = cloudLayer(rd, camWorld, octaves);
        return vec4(cl.rgb * cl.a, cl.a);
    }
    vec4 cl = sampleCloudMap(rd) * (camWorld.y < A.clouds.z ? smoothstep(-0.03, 0.0, rd.y) : 1.0);
    if (cl.a > 0.0) {
        // Lightning lights the clouds from inside (per frame, the map is refreshed only every few frames).
        float t = (A.clouds.z + 0.3 * A.clouds.w - camWorld.y) / max(rd.y, 0.02);
        float nearBolt = exp(-length(rd.xz * t - A.lightning.xz) / 1800.0);
        cl.rgb += LIGHTNING_COLOR * A.storm.y * (1.0 + 6.0 * nearBolt) * cl.a * 0.6;
    }
    return cl;
}

// ---------------------------------------------------------------------------------------
// Sun, moon, stars
// ---------------------------------------------------------------------------------------

#include "nightsky.glsl"
#include "aurora.glsl"

// ---------------------------------------------------------------------------------------
// Sky radiance
// ---------------------------------------------------------------------------------------

vec3 cameraWorldMeters() { return (U.camPos.xyz + vec3(U.origin.xyz)) * U.camPos.w; }

// Horizontal offset (m) of the bolt's channel at height `s` above its foot: large kinks plus fine zigzag.
vec2 boltOffset(float s, float seed) {
    vec2 a = vec2(valueNoise2(vec2(s / 220.0, seed)), valueNoise2(vec2(s / 220.0, seed + 41.0))) - 0.5;
    vec2 b = vec2(valueNoise2(vec2(s / 35.0, seed + 7.0)), valueNoise2(vec2(s / 35.0, seed + 19.0))) - 0.5;
    vec2 c = vec2(valueNoise2(vec2(s / 6.0, seed + 3.0)), valueNoise2(vec2(s / 6.0, seed + 29.0))) - 0.5;
    return a * 260.0 + b * 40.0 + c * 6.0;
}
// Distance (m) along `rd` to the bolt's vertical axis; negative behind the camera.
float boltDistance(vec3 rd) {
    return dot(A.lightning.xz, rd.xz) / max(dot(rd.xz, rd.xz), 1e-6);
}

// Radiance of the latest lightning bolt along `rd` (sky pixels; terrain in front hides it). The channel runs from
// the cloud base down to its foot with one branch; it is a few meters wide, so far away it is thinner than a pixel:
// then its width grows to the pixel and its brightness drops by the same factor (no flicker under motion).
vec3 lightningBolt(vec3 rd, vec3 camW) {
    float flash = A.lightning.w;
    if (flash < 0.01) return vec3(0.0);
    vec2 foot = A.lightning.xz;
    float hl2 = dot(rd.xz, rd.xz);
    if (hl2 < 1e-6) return vec3(0.0);
    float t = dot(foot, rd.xz) / hl2; // along the ray to the point nearest to the bolt's vertical axis
    if (t <= 0.0) return vec3(0.0);
    float y = camW.y + rd.y * t;
    float top = A.lightningShape.x, bottom = A.lightningShape.y;
    float s = y - bottom, len = top - bottom;
    if (s < -1.0 || s > len + 50.0) return vec3(0.0);
    float seed = A.lightningShape.z;
    vec2 u = rd.xz / sqrt(hl2); // horizontal view direction
    float pixel = t * 2.0 * U.camForward.w / float(max(U.flags.w, 1u));
    // Far away the channel stands for the light it spreads in the rain around it; close by it is a thin, sharp line.
    float core = clamp(t / 400.0, 0.1, 1.0) * 2.5;
    float width = max(core, pixel);
    // Main channel.
    // Sideways distance of the channel from the view line (its offset along the view does not matter).
    vec2 root = boltOffset(0.0, seed); // the channel ends exactly at the foot (D-W35)
    vec2 c = foot + boltOffset(s, seed) - root;
    float dist = abs(c.x * u.y - c.y * u.x);
    float along = smoothstep(-1.0, 0.5, s) * (1.0 - smoothstep(len, len + 50.0, s));
    float k = exp(-(dist / width) * (dist / width)) * core / width;
    // One branch: leaves the channel at 55-75 % of its height and ends in the air.
    float b0 = len * (0.55 + 0.2 * valueNoise2(vec2(seed, 5.0)));
    if (s < b0 && s > b0 - len * 0.35) {
        float down = b0 - s;
        vec2 dir = normalize(vec2(valueNoise2(vec2(seed, 9.0)), valueNoise2(vec2(seed, 13.0))) - 0.5 + 1e-3);
        vec2 branch = foot + boltOffset(b0, seed) - root + dir * down * 0.7 + (boltOffset(s, seed + 77.0) - boltOffset(b0, seed + 77.0)) * 0.3;
        float db = abs(branch.x * u.y - branch.y * u.x);
        float fadeB = 1.0 - down / (len * 0.35);
        k += exp(-(db / width) * (db / width)) * core / width * 0.5 * fadeB;
    }
    // Glow of the air around the channel: a narrow halo and a faint wide one.
    float glow = exp(-dist / (4.0 * core)) * 3.0 + exp(-dist / 120.0) * 0.2;
    return LIGHTNING_COLOR * flash * along * (k * 40000.0 + glow);
}

// Clouds between the camera and a surface `dist` meters along `rd` (D-W21): peaks reaching into the layer vanish in it,
// valleys below a sea of clouds lie under it, terrain seen from inside a cloud is fogged. The map holds the clouds of
// the whole ray; the part in front of the surface counts as if they were spread evenly over the ray's path through
// the layer (transmittance T^f, in-scattering in proportion).
vec3 applyCloudsToSurface(vec3 col, vec3 rd, float dist) {
    if (A.cloudMapParams.x < 0.5 || A.frontAxis.w <= 0.001) return col;
    float t0, t1;
    if (!cloudSegment(rd, cameraWorldMeters(), t0, t1) || dist <= t0) return col;
    vec4 cl = sampleCloudMap(rd);
    if (cl.a <= 0.002) return col;
    float f = clamp((dist - t0) / max(t1 - t0, 1.0), 0.0, 1.0);
    float T = max(1.0 - cl.a, 1e-4);
    float Tp = pow(T, f);
    return col * Tp + cl.rgb * ((1.0 - Tp) / max(1.0 - T, 1e-4));
}

// Haze distance of a sky pixel (m): the end of the haze range, but clouds below the horizon (seen from inside or above
// the layer, D-W21) are only as far away as the layer.
float skyHazeDistance(vec3 rd) {
    float d = A.hazeTint.w;
    if (A.cloudMapParams.x < 0.5 || rd.y >= 0.0) return d;
    float t0, t1;
    if (!cloudSegment(rd, cameraWorldMeters(), t0, t1)) return d;
    return mix(d, min(d, t0 + 0.25 * (t1 - t0)), sampleCloudMap(rd).a);
}

float skyJitter = 0.5; // per pixel and frame, set by raymarch.comp (dithers the steps of the northern lights)

// Down in the chasm (D-H11) the voxels end long before its rim: rays that miss the opening far above see no sky.
// Rays start near the camera compared to the depth; higher up the wall itself hides the sky from secondary rays.
// At the bottom the sea itself gleams a little, the only light besides what grows there.
vec3 chasmGlow() { return U.chasmAir.z < 0.5 ? vec3(0.0) : vec3(0.006, 0.026, 0.030) * smoothstep(0.6, 0.95, U.chasm.y / max(U.chasmAir.y, 1.0)); }
// Horizontal reach of the hole and the halls beside it (radii): deep down it is far wider than at the rim.
float chasmReach() { return mix(1.3, 2.4, smoothstep(150.0, 400.0, U.chasm.y)); }
bool chasmSeesSky(vec3 rd, bool secondary) {
    if (U.chasmAir.z < 0.5) return true;
    if (secondary && rd.y < 0.0) return false; // no light from below, in or beside it
    if (U.chasm.y < (secondary ? 500.0 : 20.0) || length(U.chasm.xz) > U.chasm.w * max(chasmReach(), 1.5)) return true;
    if (rd.y <= 0.0) return false;
    return length(rd.xz * (U.chasm.y / rd.y) - U.chasm.xz) < U.chasm.w * mix(1.35, 1.0, clamp(U.chasm.y / 1200.0, 0.0, 1.0));
}

#include "farstorm.glsl"
#include "eyewall.glsl"

// Sky radiance. `sunDisk` = 0 leaves out the sun disc, moon and stars (indirect rays sample the sun separately)
// and uses cheaper clouds.
vec3 dustSky(vec3 sky, vec3 rd);
vec3 skyColor(vec3 rd, float sunDisk) {
    if (!chasmSeesSky(rd, sunDisk == 0.0)) return chasmGlow() * (sunDisk == 0.0 ? 1.0 : 0.25);
    vec3 col = skyViewRadiance(rd) + A.airglow.rgb;
    vec3 camW = cameraWorldMeters();
    float night = A.storm.w;
    // Moonlit sky: a faint blue glow around and above the moon.
    vec3 moonL = A.moonIlluminance.rgb * A.moonDir.w * max(A.moonDir.y + 0.1, 0.0);
    col += moonL * (0.012 * vec3(0.5, 0.7, 1.0) + 0.06 * phaseHG(dot(rd, A.moonDir.xyz), 0.75));
    if (sunDisk > 0.0) {
        vec3 tv = transmittanceToTop(cameraRadius(), rd.y);
        float sd = dot(rd, A.sunDir.xyz);
        float rad = A.sunDir.w;
        float disc = smoothstep(cos(rad), cos(rad * 0.8), sd);
        if (A.eclipse.x < 1.0) disc *= A.eclipse.w * (1.0 - moonCovers(rd)); // D-W57
        col += A.sunIlluminance.rgb * tv * disc * 25.0;
        if (A.eclipse.y > 0.0) col += corona(rd) * tv;
        if (night > 0.0) col += (starField(rd) * (A.storm.z * night * (1.0 - moonCovers(rd))) + moonDisc(rd) + shootingStar(rd) * night) * tv;
        else col += moonDisc(rd) * tv;
    } else if (night > 0.0 && rd.y > 0.0) {
        col += starGlow(rd) * (A.storm.z * night) * transmittanceToTop(cameraRadius(), rd.y);
    }
    if (night > 0.0 && A.aurora.y > 0.0)
        col += auroraLight(rd, sunDisk > 0.0 ? 18 : 5, sunDisk > 0.0 ? skyJitter : 0.5) * night * transmittanceToTop(cameraRadius(), max(rd.y, 0.0));
    if (sunDisk > 0.0) col += farStormLight(rd, camW);
    if (A.eclipse.y > 0.0) col += eclipseDusk(rd);
    vec4 ci = cirrusLayer(rd, camW);
    col = mix(col, ci.rgb, ci.a);
    if (A.hurricaneLook.w > 0.0) { // inside the eye of a hurricane (D-W54)
        vec4 wall = eyeWall(rd, camW, sunDisk > 0.0);
        col = mix(col, wall.rgb, wall.a);
    }
    vec4 cl = cloudsAlong(rd, camW, sunDisk > 0.0 ? 5 : 3);
    col = col * (1.0 - cl.a) + cl.rgb;
    // Diamond dust (D-W28): ice crystals floating in the clear air of a hard frost, below the clouds.
    if (A.optics.z > 0.0 && rd.y > -0.02) col += U.sunColor.rgb * haloPhase(rd, U.sunDir.xyz, 1.0) * (A.optics.z * 0.2 * cloudShadow(camW));
    // The bolt is below the cloud base: in front of the clouds.
    if (sunDisk > 0.0) col += lightningBolt(rd, camW);
    else if (A.dustHere.x > 1e-3) col = dustSky(col, rd); // the composite does it for the picture itself
    return col;
}

// Average sky radiance (ambient light of the air itself, water tint, fallback when indirect light is off).
vec3 skyAmbient() {
    vec3 s = A.sunDir.xyz;
    vec2 sh = normalize(s.xz + vec2(1e-4, 0.0));
    vec3 toward = normalize(vec3(sh.x, 0.15, sh.y)), away = normalize(vec3(-sh.x, 0.15, -sh.y));
    vec3 clear = skyViewRadiance(vec3(0.0, 1.0, 0.0)) * 0.5 + (skyViewRadiance(toward) + skyViewRadiance(away)) * 0.25;
    clear += starlight() + A.airglow.rgb + A.moonIlluminance.rgb * A.moonDir.w * max(A.moonDir.y, 0.0) * 0.02;
    if (A.eclipse.y > 0.0) clear += 0.3 * eclipseDusk(toward);
    float overcast = A.clouds.x * A.clouds.y;
    return mix(clear, cloudAmbient(), overcast * overcast) + LIGHTNING_COLOR * A.storm.y * 0.35;
}

// ---------------------------------------------------------------------------------------
// Sun shadow map (volumetric light)
// ---------------------------------------------------------------------------------------

// Axes of the plane perpendicular to the light (continuous in the light direction).
void sunShadowBasis(vec3 L, out vec3 bu, out vec3 bv) {
    bu = normalize(abs(L.y) < 0.999 ? cross(vec3(0.0, 1.0, 0.0), L) : vec3(1.0, 0.0, 0.0));
    bv = cross(L, bu);
}
float sunShadowTexel(ivec2 cell, float s) {
    vec4 t = imageLoad(sunShadowMap, (cell % SUN_SHADOW_SIZE + SUN_SHADOW_SIZE) % SUN_SHADOW_SIZE);
    if (t.w < 0.5 || t.y != float(cell.x) || t.z != float(cell.y)) return 1.0; // not traced yet: assume lit
    return s >= t.x - 0.15 ? 1.0 : 0.0;
}
// Visibility of the main light at a world point (meters), bilinearly filtered.
float sunShadowMapVisibility(vec3 w) {
    vec3 bu, bv;
    sunShadowBasis(U.sunDir.xyz, bu, bv);
    float texel = A.fogBase.z;
    vec2 p = vec2(dot(w, bu), dot(w, bv)) / texel - 0.5;
    ivec2 i = ivec2(floor(p));
    vec2 f = p - vec2(i);
    float s = dot(w, U.sunDir.xyz);
    return mix(mix(sunShadowTexel(i, s), sunShadowTexel(i + ivec2(1, 0), s), f.x),
               mix(sunShadowTexel(i + ivec2(0, 1), s), sunShadowTexel(i + ivec2(1, 1), s), f.x), f.y);
}

// ---------------------------------------------------------------------------------------
// Haze and ground fog (the weather's participating media near the ground)
// ---------------------------------------------------------------------------------------

// Height profile min(1, exp(-k (y - top))) integrated along y = y0 + dy * t from t0 to t1 (meters).
float profileG(float y, float top, float k) { return y <= top ? (y - top) - 1.0 / k : -exp(-k * (y - top)) / k; }
float profileIntegral(float y0, float dy, float t0, float t1, float top, float k) {
    k = max(k, 1e-5);
    if (abs(dy) < 1e-4) return (t1 - t0) * min(1.0, exp(-k * (y0 - top)));
    return (profileG(y0 + dy * t1, top, k) - profileG(y0 + dy * t0, top, k)) / dy;
}

// Altitude (m) of the ground fog's surface at world xz: one level in flat country, a lake of fog in every valley
// where the map is on (D-W24).
float fogPoolCell(ivec2 c) {
    int i = c.x + c.y * 64;
    return float((A.fogPoolTop[i >> 4][(i >> 2) & 3] >> uint(8 * (i & 3))) & 0xFFu);
}
float fogTopAt(vec2 xz) {
    if (A.fogPool.w < 0.5) return A.fog.y;
    vec2 p = clamp((xz - A.fogPool.xy) * A.fogPool.z, vec2(0.0), vec2(62.999));
    ivec2 i = ivec2(p);
    vec2 f = p - vec2(i);
    float v = mix(mix(fogPoolCell(i), fogPoolCell(i + ivec2(1, 0)), f.x),
                  mix(fogPoolCell(i + ivec2(0, 1)), fogPoolCell(i + ivec2(1, 1)), f.x), f.y);
    return A.fogPoolRange.x + v * A.fogPoolRange.y;
}
// Optical depth of the ground fog between t0 and t1 along rd (no patches): exact in height, the surface of valley fog
// in pieces that grow with the distance.
float fogDepth(vec3 camW, vec3 rd, float t0, float t1) {
    if (A.fog.x <= 0.0) return 0.0;
    if (A.fogPool.w < 0.5) return A.fog.x * profileIntegral(camW.y, rd.y, t0, t1, A.fog.y, A.fog.z);
    const int N = 10;
    float sum = 0.0, a = t0;
    for (int i = 1; i <= N; ++i) {
        float u = float(i) / float(N), b = t0 + (t1 - t0) * u * u;
        sum += profileIntegral(camW.y, rd.y, a, b, fogTopAt(camW.xz + rd.xz * (0.5 * (a + b))), A.fog.z);
        a = b;
    }
    return A.fog.x * sum;
}

// Haze thins out above the region's ground (hazeBase), not above the sea: highlands are as hazy as lowlands (D-W24).
float hazeBase() { return A.fogPoolRange.z; }
float hazeAt(float y) { return A.haze.x * min(1.0, exp(-A.haze.y * (y - hazeBase()))); }
// Ground fog with drifting patches (only the volumetric pass uses the noise; the analytic far part the mean).
float fogAt(vec3 worldMeters) {
    if (A.fog.x <= 0.0) return 0.0;
    float profile = min(1.0, exp(-A.fog.z * (worldMeters.y - fogTopAt(worldMeters.xz))));
    if (profile < 1e-3) return 0.0;
    vec3 p = worldMeters + vec3(A.fogBase.x, 0.0, A.fogBase.y);
    float n = 0.65 * valueNoise3(p * 0.025) + 0.35 * valueNoise3(p * 0.09 + 31.0);
    return A.fog.x * profile * max(1.0 + A.fog.w * 1.6 * n, 0.0);
}

// The air around the viewer is shaded too (forest, canyon, cave): scale the ambient in-scattering with the
// measured scene brightness, otherwise eye adaptation turns the haze into a grey veil under a canopy.
// Measured against what an open landscape shows in this light: at dusk everything is dark, that is no shade.
float ambientShade() {
    vec3 open = skyAmbient() * 0.4 + U.sunColor.rgb * (U.sunDir.w * max(U.sunDir.y, 0.0) * 0.2);
    float expected = clamp(dot(open, vec3(0.2126, 0.7152, 0.0722)), 1e-4, 0.22);
    return clamp(E.averageLum / mix(0.22, expected, U.water.z), 0.08, 1.0); // U.water.z = 0 in caves: lamps are no daylight
}

// In-scattered light sources of haze and fog for a view direction (without the medium density).
void mediaSources(vec3 rd, float lightVisibility, out vec3 hazeSrc, out vec3 fogSrc) {
    vec3 light = U.sunColor.rgb * U.sunDir.w * lightVisibility;
    float c = dot(rd, U.sunDir.xyz);
    vec3 amb = skyAmbient() * ambientShade();
    hazeSrc = (light * phaseHG(c, A.haze.w) + amb) * A.hazeTint.rgb;
    fogSrc = (light * phaseHG(c, A.fogTint.w) + amb) * A.fogTint.rgb;
}

// Radiance of a very long horizontal path through the air towards rd: the sky at the horizon (with its sun glow,
// golden at sunset, blue opposite), grey under a cloud deck. Distant haze converges to it, so far terrain fades
// into the sky in the right color.
vec3 horizonRadiance(vec3 rd) {
    vec3 clear = skyViewRadiance(normalize(vec3(rd.x, max(rd.y, 0.02), rd.z))) + A.airglow.rgb;
    float overcast = A.clouds.x * A.clouds.y;
    return mix(clear, cloudAmbient(), overcast * overcast) + LIGHTNING_COLOR * A.storm.y * 0.35;
}

// Rain shafts (D-W15): precipitation below the cloud base, seen from afar. Rain falls where the clouds above are
// dense (single curtains under showers, an even veil under a closed deck), leans with the fall velocity and moves
// with the clouds. Marched with a few samples from A.rainShafts.y (the particles cover the near field) to `t1`.
vec3 applyRainShafts(vec3 col, vec3 rd, float t1, ivec2 px) {
    if ((U.flags.x & FEATURE_WEATHER) == 0u || A.rainShafts.w < 0.02 || A.rainShafts.x <= 0.0) return col;
    vec3 camW = cameraWorldMeters();
    float base = A.clouds.z;
    // Only below the cloud base: where the ray leaves that height.
    float tTop = rd.y > 1e-4 ? (base - camW.y) / rd.y : 1e9;
    float tEnd = min(min(t1, tTop), A.rainShafts.y + A.rainShafts.z);
    float t0 = A.rainShafts.y;
    if (tEnd <= t0 || camW.y >= base) return col;
    vec2 slope = A.rainShape.xz / max(-A.rainShape.y, 0.5); // horizontal drift per meter of fall
    const int N = 8;
    vec3 L = vec3(0.0);
    float T = 1.0;
    // Light of the rain: neutral grey from the diffuse light under the deck (no sunset tint, rain is lit from above).
    // A shower seen from a sunny spot is a dark column under a thick cell; standing in the rain under a closed deck,
    // the veil fades into the equally grey sky behind it, so it must not be darker than the deck itself.
    vec3 amb = cloudAmbient();
    float ambLum = dot(amb, vec3(0.2126, 0.7152, 0.0722));
    float overcastHere = smoothstep(0.4, 0.9, cloudCoverage(camW.xz, 2, 1.5)) * frontMoreAt(camW.xz).y;
    vec3 src = vec3(ambLum) * vec3(0.96, 0.98, 1.03) * mix(0.35, 0.9, clamp(overcastHere * 1.5, 0.0, 1.0));
    float jitter = hashF(ivec3(px, int(uint(U.origin.w) & 63u))) - 0.5;
    for (int i = 0; i < N; ++i) {
        // Denser samples near the start: t grows quadratically.
        float a = (float(i) + 0.5 + 0.8 * jitter) / float(N);
        float t = t0 + (tEnd - t0) * a * a;
        float dt = (tEnd - t0) * 2.0 * a / float(N);
        vec3 p = camW + rd * t;
        float rain = frontMoreAt(p.xz).y;
        if (rain <= 0.01) continue;
        // Where this rain left the cloud: back along the fall direction.
        vec2 origin = p.xz - slope * (base - p.y);
        // Curtains a kilometer or two wide under dense clouds, a few hundred meters of streaky texture inside.
        vec2 q = origin + A.wind.xy;
        float curtain = smoothstep(0.42, 0.68, valueNoise2(q / 1800.0) * 0.75 + valueNoise2(q / 600.0) * 0.25);
        if (curtain <= 0.0) continue;
        float cov = cloudCoverage(origin, 2, 1.5);
        float streak = 0.55 + 0.45 * valueNoise2(vec2(dot(q, vec2(0.8, 0.6)) / 140.0, dot(q, vec2(-0.6, 0.8)) / 900.0));
        // Visibility falls steeply with the rain rate (light rain: kilometers, downpour: a few hundred meters);
        // the veil fades in behind the particles instead of starting at a hard distance.
        float sigma = A.rainShafts.x * pow(rain, 1.6) * curtain * smoothstep(0.35, 0.85, cov) * streak
                    * smoothstep(t0, 2.0 * t0, t);
        float stepT = exp(-sigma * dt);
        L += T * src * (1.0 - stepT);
        T *= stepT;
    }
    return col * T + L;
}

// Rainbow (D-W28) in the rain between the camera and the scene at t1: sunlit drops only, so it stands out where the
// sun shines on a shower in front of dark clouds.
vec3 applyRainbow(vec3 col, vec3 rd, float t1, ivec2 px) {
    if ((U.flags.x & FEATURE_WEATHER) == 0u || A.optics.x <= 0.0 || A.rainShafts.w < 0.02 || U.sunDir.y < -0.01) return col;
    vec3 bow = rainbowPhase(rd, U.sunDir.xyz);
    if (max(bow.r, max(bow.g, bow.b)) < 0.004) return col;
    vec3 camW = cameraWorldMeters();
    float base = A.clouds.z;
    float tTop = rd.y > 1e-4 ? (base - camW.y) / rd.y : 1e9;
    float tEnd = min(min(t1, tTop), 9000.0);
    if (tEnd <= 0.0 || camW.y >= base) return col;
    vec2 slope = A.rainShape.xz / max(-A.rainShape.y, 0.5);
    float jitter = hashF(ivec3(px, int(uint(U.origin.w) & 63u) + 91)) - 0.5;
    const int N = 7;
    float T = 1.0, lit = 0.0;
    for (int i = 0; i < N; ++i) {
        float a = (float(i) + 0.5 + 0.8 * jitter) / float(N);
        float t = tEnd * a * a, dt = tEnd * 2.0 * a / float(N);
        vec3 p = camW + rd * t;
        float rain = frontMoreAt(p.xz).y * (1.0 - A.weather.y / max(A.weather.x + A.weather.y, 1e-3)); // snow makes none
        if (rain <= 0.01) continue;
        // Far showers fall in curtains like the shafts, around the camera the rain is everywhere.
        vec2 q = p.xz - slope * (base - p.y) + A.wind.xy;
        float curtain = smoothstep(0.36, 0.62, valueNoise2(q / 1800.0) * 0.75 + valueNoise2(q / 600.0) * 0.25);
        curtain = mix(1.0, curtain, smoothstep(300.0, 1200.0, t));
        float sigma = A.rainShafts.x * sqrt(rain) * curtain;
        float stepT = exp(-sigma * dt);
        lit += T * (1.0 - stepT) * cloudShadow(p);
        T *= stepT;
    }
    // Moonbow: the eye sees no colors in such weak light.
    bow = mix(bow, vec3(dot(bow, vec3(0.2126, 0.7152, 0.0722))), 0.85 * A.storm.w) * (1.0 - 0.4 * A.storm.w);
    return col + U.sunColor.rgb * bow * (lit * A.optics.x);
}

#include "sandstorm.glsl"
#include "chasm.glsl"

// Analytic haze + fog between distances t0 and t1 (meters) along rd: color behind * transmittance + in-scatter.
// Haze takes the horizon color of the sky; ground fog is lit by the sun (not shadowed here, except by clouds) and
// the sky. volumetric.comp handles the shadowed part near the camera.
vec3 openAerial(vec3 col, vec3 rd, float t0, float t1) {
    if (t1 <= t0) return col;
    vec3 camW = cameraWorldMeters();
    float tauH = A.haze.x * profileIntegral(camW.y, rd.y, t0, t1, hazeBase(), A.haze.y);
    float tauF = fogDepth(camW, rd, t0, t1);
    float tau = tauH + tauF;
    if (tau <= 1e-6) return col;
    vec3 hazeSrc = horizonRadiance(rd) * A.hazeTint.rgb, fogSrc = vec3(0.0);
    if (tauF > 0.0) {
        vec3 unused;
        mediaSources(rd, cloudShadow(camW), unused, fogSrc);
    }
    float T = exp(-tau);
    return col * T + (1.0 - T) * (hazeSrc * tauH + fogSrc * tauF) / tau;
}
vec3 applyAerial(vec3 col, vec3 rd, float t0, float t1, float jitter) {
    float a, b;
    if (!chasmSegment(rd, t1, a, b) || b <= t0) return openAerial(col, rd, t0, t1);
    a = max(a, t0);
    col = openAerial(col, rd, b, t1);
    col = chasmAerial(col, rd, a, b, jitter);
    return openAerial(col, rd, t0, a);
}
