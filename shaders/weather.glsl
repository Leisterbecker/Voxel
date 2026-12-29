// Weather on surfaces and in the air (D-W5): precipitation map, wet and snow-covered surfaces, rain and snow
// particles. All values come from the Atmosphere block (atmosphere.glsl, filled by render/Sky from the
// AtmosphereState and assets/atmosphere.json "precipitation"). Included by common.glsl.

// Precipitation map (precip_map.comp): texels on a horizontal grid around the camera, anchored in world space
// (toroidal addressing). x: top (m) of plant cover when a plant is the first thing below the sky, else -1e30;
// y: underside (m) of the first solid occluder, -1e30 for ground (thicker than a few meters); z: the texel's cell
// (packed, validity check), w: > 0.5 = traced, holds the top of that occluder and what it is (precipPack, D-W39).
layout(set = 0, binding = 21, rgba32f) uniform image2D precipMap;
const ivec2 PRECIP_MAP_SIZE = ivec2(512, 512);
const int PRECIP_PERIOD = 1024; // hash period of the particle cells; render/Sky.cpp wraps the field offsets with it

const int PRECIP_GROUND = 0, PRECIP_CROWN = 1, PRECIP_WATER = 2; // ground, rock and buildings; leaves; open water
float precipPack(float topM, int kind) { return clamp(topM, -19000.0, 19000.0) + 20000.0 + 40000.0 * float(kind); }
int precipKind(float w) { return int(w / 40000.0); }
float precipTop(float w) { return w - 40000.0 * floor(w / 40000.0) - 20000.0; } // m
float precipCellCode(ivec2 cell) { return float((cell.x & 0xFFF) | ((cell.y & 0xFFF) << 12)); }
ivec2 precipMapAddr(ivec2 cell) { return (cell % PRECIP_MAP_SIZE + PRECIP_MAP_SIZE) % PRECIP_MAP_SIZE; }
ivec2 precipMapCell(vec2 worldXZ) { return ivec2(floor(worldXZ / A.precipMap.x)); }

// How much rain and snow reaches a point at altitude y in texel `cell` (0..1): nothing below the underside of a
// solid occluder (soft over the solid tolerance), and nothing below plant cover reaching more than the plant
// tolerance above the point (grass counts as ground cover, bushes shelter).
float precipTexelExposure(ivec2 cell, float y) {
    vec4 t = imageLoad(precipMap, precipMapAddr(cell));
    if (t.w < 0.5 || t.z != precipCellCode(cell)) return 1.0; // not traced yet: open sky
    float solid = 1.0 - smoothstep(0.0, A.precipMap.y, t.y - y);
    float plants = 1.0 - smoothstep(0.7 * A.precipMap.z, A.precipMap.z, t.x - y);
    return solid * plants;
}
// Bilinear exposure at a world point (meters). Outside the map and while it is off: open sky.
float precipExposure(vec3 w) {
    if (A.precipMap.w < 0.5) return 1.0;
    vec2 p = w.xz / A.precipMap.x - 0.5;
    ivec2 i = ivec2(floor(p));
    vec2 f = p - vec2(i);
    return mix(mix(precipTexelExposure(i, w.y), precipTexelExposure(i + ivec2(1, 0), w.y), f.x),
               mix(precipTexelExposure(i + ivec2(0, 1), w.y), precipTexelExposure(i + ivec2(1, 1), w.y), f.x), f.y);
}
// Is a point in the air below a solid occluder (roof, overhang, cave)? Rain particles are hidden there.
bool precipSheltered(vec3 w) {
    if (A.precipMap.w < 0.5) return false;
    ivec2 cell = precipMapCell(w.xz);
    vec4 t = imageLoad(precipMap, precipMapAddr(cell));
    return t.w > 0.5 && t.z == precipCellCode(cell) && t.y > w.y;
}

// ---------------------------------------------------------------------------------------
// Wind field (D-W7): same function as WindField::at (engine/world/Wind.cpp)
// ---------------------------------------------------------------------------------------

const float WIND_GUST_PERIOD = 4096.0; // gust cells, as GUST_PERIOD in Wind.cpp

// Mean wind (m/s, xz) at a place, bent by the terrain (D-W34): same function as TerrainWind::at. The region's wind
// outside the grid around the camera.
vec2 windPoint(ivec2 i) {
    int k = i.x + i.y * 12;
    return unpackHalf2x16(A.windPoints[k >> 2][k & 3]);
}
// Wind turning around a tornado or waterspout (D-W43): same function as WindField::Vortex::at.
vec2 twisterWind(vec2 xz) {
    vec2 d = xz - (cameraWorldMeters().xz + A.twister.xz);
    float r = max(length(d), 1e-3), reach = A.twisterWind.z;
    if (r >= reach) return vec2(0.0);
    float x = r / A.twisterWind.y, v = (x < 1.0 ? x : pow(x, -0.6)) * (1.0 - smoothstep(0.4 * reach, reach, r));
    return (vec2(d.y, -d.x) * A.twisterWind.x - d * (0.35 * abs(A.twisterWind.x))) * (v / r);
}
vec2 windTerrainAt(vec2 xz) {
    vec2 region = A.windMean.xy;
    if (A.windGrid.z <= 0.0) return region;
    vec2 p = (xz - A.windGrid.xy) * A.windGrid.z;
    vec2 edge = min(p, 11.0 - p);
    float w = clamp(min(edge.x, edge.y), 0.0, 1.0);
    if (w <= 0.0) return region;
    ivec2 i = min(ivec2(p), ivec2(10));
    vec2 f = p - vec2(i);
    return mix(region, mix(mix(windPoint(i), windPoint(i + ivec2(1, 0)), f.x),
                           mix(windPoint(i + ivec2(0, 1)), windPoint(i + ivec2(1, 1)), f.x), f.y), w);
}

vec2 windMeanAt(vec2 xz) {
    vec2 w = windTerrainAt(xz);
    return A.twisterWind.x != 0.0 ? w + twisterWind(xz) : w;
}

// Wind velocity (m/s, horizontal) at a world point (m): the mean wind, gusts travelling with it, veering inside them.
vec3 windAt(vec3 worldM) {
    vec2 mean = windMeanAt(worldM.xz);
    float gustiness = A.windMean.z, scale = A.windMean.w;
    vec2 q2 = mod(worldM.xz - A.windGusts.xy, vec2(WIND_GUST_PERIOD * scale)) / scale;
    vec3 q = vec3(q2, A.windGusts.z);
    float n1 = valueNoise3(q);
    float n2 = valueNoise3(vec3(q.x * 2.7 + 13.1, q.y * 2.7 + 5.3, q.z * 1.7));
    float g = max(1.0 + gustiness * (0.8 * n1 + 0.4 * n2) * (n1 > 0.0 ? 1.3 : 0.8), 0.1);
    float veer = A.windGusts.w * gustiness * valueNoise3(vec3(q.x * 0.6 + 7.7, q.y * 0.6 + 2.1, q.z * 0.8));
    float c = cos(veer), s = sin(veer);
    vec2 v = vec2(mean.x * c - mean.y * s, mean.x * s + mean.y * c) * g;
    return vec3(v.x, 0.0, v.y);
}

// ---------------------------------------------------------------------------------------
// Interaction map (D-W8): bodies push plants aside (interaction.comp)
// ---------------------------------------------------------------------------------------

// 256 x 256 texels around the camera, anchored in world space (toroidal addressing). xy: sideways displacement of a
// full-height plant tip (m, x/z), z: trampled 0..1 (plant lies flat), w: unused.
layout(set = 0, binding = 26, rgba16f) uniform image2D interactionMap;
const ivec2 INTERACTION_SIZE = ivec2(256, 256);

ivec2 interactionAddr(ivec2 cell) { return (cell % INTERACTION_SIZE + INTERACTION_SIZE) % INTERACTION_SIZE; }
// Snow track at a world point (D-W10): pressed depth (m), negative on raised rims. Nearest texel (sharp edges).
float snowTrackAt(vec3 worldM) {
    ivec2 cell = ivec2(floor(worldM.xz / A.interaction.z));
    ivec2 rel = cell - ivec2(A.interaction.xy);
    if (any(lessThan(rel, ivec2(0))) || any(greaterThanEqual(rel, INTERACTION_SIZE))) return 0.0;
    return imageLoad(interactionMap, interactionAddr(cell)).w;
}
// Snow depth (m) at a world point: the weather's depth where snow reaches the ground, minus tracks. For a snow
// height field in the ray march (Rendering) and anything else that needs the surface.
float snowDepthAt(vec3 worldM) {
    float base = A.snow.x * precipExposure(worldM + vec3(0.0, 0.02, 0.0));
    return max(base - snowTrackAt(worldM), 0.0);
}

vec3 interactionTexel(ivec2 cell) {
    ivec2 rel = cell - ivec2(A.interaction.xy);
    if (any(lessThan(rel, ivec2(0))) || any(greaterThanEqual(rel, INTERACTION_SIZE))) return vec3(0.0);
    return imageLoad(interactionMap, interactionAddr(cell)).xyz;
}
// Displacement of plants at a world point (m): xy sideways push of the tip (x/z), z trampled 0..1. Scale the push
// with the height above the plant's base like the wind bend. Zero outside the map.
vec3 interactionAt(vec3 worldM) {
    if ((U.flags.x & FEATURE_WEATHER) == 0u) return vec3(0.0);
    vec2 p = worldM.xz / A.interaction.z - 0.5;
    ivec2 i = ivec2(floor(p));
    vec2 f = p - vec2(i);
    return mix(mix(interactionTexel(i), interactionTexel(i + ivec2(1, 0)), f.x),
               mix(interactionTexel(i + ivec2(0, 1)), interactionTexel(i + ivec2(1, 1)), f.x), f.y);
}

// ---------------------------------------------------------------------------------------
// Surfaces
// ---------------------------------------------------------------------------------------

// Snow cover 0..1 of an upward face at world xz: patchy while the cover is thin, closed when it is complete.
float snowPattern(vec2 xz, float cover) {
    float k = A.snowSurface.w;
    float n = valueNoise2(xz * k) * 0.65 + valueNoise2(xz * k * 4.3 + 31.7) * 0.35;
    return smoothstep(-0.08, 0.08, cover * 1.2 - 1.0 + n);
}

// Cold air out of a portal (D-R25): 0..1 at a world point, strongest at the rim of the opening, with a ragged border.
float portalFrostAt(vec3 worldM) {
    if (U.portalPos.w <= 0.0) return 0.0;
    vec3 p = worldM - (U.portalPos.xyz + vec3(U.origin.xyz)) * U.camPos.w;
    if (dot(p, p) > 40.0) return 0.0;
    vec2 hs = U.portalAxis.zw * U.camPos.w;
    float side = dot(p.xz, vec2(-U.portalAxis.y, U.portalAxis.x)), ahead = dot(p.xz, U.portalAxis.xy);
    float d = length(vec3(max(abs(side) - hs.x, 0.0), max(abs(p.y) - hs.y, 0.0), 0.34 * ahead));
    float n = valueNoise3(p * 3.1) * 0.6 + valueNoise3(p * 9.0) * 0.4; // -1..1
    return U.portalPos.w * (1.0 - smoothstep(0.02, 0.85, d + 0.3 * n));
}

// Which places dry first (0 = last, puddles; 1 = first), world xz (m). Shares the noise of the puddles (D-W39).
float puddleNoise(vec2 xz) {
    float k = A.surfaceWet.w;
    return valueNoise2(xz * k + 7.3) * 0.7 + valueNoise2(xz * k * 3.1 + 2.9) * 0.3;
}
float dryingOrder(vec2 xz) { return 1.0 - smoothstep(0.22, 0.75, puddleNoise(xz)); }
// Share of crown over a point: it keeps the rain off but drips.
float crownShare(vec3 w) {
    if (A.precipMap.w < 0.5) return 0.0;
    vec2 p = w.xz / A.precipMap.x - 0.5;
    ivec2 i = ivec2(floor(p));
    vec2 f = p - vec2(i);
    float sum = 0.0;
    for (int k = 0; k < 4; ++k) {
        ivec2 c = i + ivec2(k & 1, k >> 1);
        vec4 t = imageLoad(precipMap, precipMapAddr(c));
        if (t.w > 0.5 && t.z == precipCellCode(c) && precipKind(t.w) == PRECIP_CROWN && t.y > w.y)
            sum += ((k & 1) != 0 ? f.x : 1.0 - f.x) * ((k >> 1) != 0 ? f.y : 1.0 - f.y);
    }
    return sum;
}

// Snow on branches (D-W49): the load of the trees at an altitude, 0..1, and what a place of a crown still carries of it.
// Bough by bough lets go, not all at once.
float treeSnowLoad(float altitude) {
    return max(U.treeSnow.x, U.treeSnow.y * smoothstep(A.climate.x, A.climate.x + A.climate.y, altitude) * A.climate.z);
}
float treeSnowAt(vec3 worldM) {
    float load = treeSnowLoad(worldM.y);
    if (load <= 0.01) return 0.0;
    float order = 0.6 * (0.5 + 0.5 * valueNoise3(worldM * 0.8 + 41.0)) + 0.4 * hashF(ivec3(floor(worldM / 0.4)) + ivec3(0, 907, 0));
    return smoothstep(0.9 * order - 0.1, 0.9 * order + 0.1, load) * min(8.0 * load, 1.0);
}

struct SurfaceWeather {
    float wet;    // 0..1
    float snow;   // 0..1
    float puddle; // 0..1 (upward faces of solid ground)
    float track;  // snow track: share of the depth pressed down (> 0) or raised rim (< 0), D-W10
    float frost;  // 0..1 hoarfrost (D-W25)
};

// Wetness, snow and puddles of a surface point. `worldM`: hit position (m), `n`: face normal, `voxelM`: voxel size
// of the hit level (m). Snow lies on upward faces and as a thin rim on the side faces just below a snowy top.
SurfaceWeather surfaceWeather(vec3 worldM, vec3 n, uint flags, float voxelM) {
    SurfaceWeather s = SurfaceWeather(0.0, 0.0, 0.0, 0.0, 0.0);
    float wetness = A.weather.z;
    // Snow cover: the weather's, and above the snow line of the last days the ground keeps snow (D-W9).
    float cover = max(A.weather.w, smoothstep(A.climate.x, A.climate.x + A.climate.y, worldM.y) * A.climate.z);
    float frost = frostAt(worldM.y).z;
    if ((U.flags.x & FEATURE_WEATHER) == 0u || wetness + cover + U.treeSnow.x + frost + U.portalPos.w + A.after.z + A.tide.z < 1e-3) return s;
    if ((flags & (MAT_LIQUID | MAT_EMISSIVE)) != 0u || n.y < -0.5) return s;
    bool up = n.y > 0.5;
    // Side faces sample the map just in front of the face (the column above them is their own voxel).
    vec3 probe = up ? worldM : worldM + n * (0.75 * A.precipMap.x);
    float e = precipExposure(probe + vec3(0.0, 0.02, 0.0));
    if ((flags & (MAT_FOLIAGE | MAT_BARK)) != 0u) {
        // On branches (D-W49): the mean of what treesnow.glsl shows to the eye.
        s.snow = treeSnowAt(worldM - n * (0.25 * voxelM)) * (up ? mix(0.4, 0.9, e) : 0.35);
    } else if (cover > 1e-3) {
        if (up) {
            s.snow = snowPattern(worldM.xz, cover) * e;
            // Tracks (D-W10): shaded until the renderer draws the snow as a height field; thin snow shows the ground
            // in a track.
            if (A.snow.x > 1e-3 && s.snow > 0.0) {
                s.track = clamp(snowTrackAt(worldM) / A.snow.x, -1.0, 1.0);
                s.snow *= 1.0 - max(s.track, 0.0) * (1.0 - smoothstep(0.02, 0.1, A.snow.x));
            }
        } else {
            // Rim: the top part of the voxel's side, if the voxel's own top carries snow.
            float rim = min(0.03, 0.3 * voxelM);
            float top = (floor(worldM.y / voxelM + 1e-3) + 1.0) * voxelM;
            vec3 inside = worldM - n * (0.25 * voxelM);
            if (top - worldM.y < rim) s.snow = snowPattern(inside.xz, cover) * precipExposure(vec3(inside.x, top + 0.02, inside.z));
        }
    }
    if (frost > 0.0) {
        // Hoarfrost (D-W25): most on thin plants, then on tops; less under a roof or crown, where the ground keeps its
        // warmth. Every voxel catches a little more or less.
        float h = hashF(ivec3(floor((worldM - n * (0.5 * voxelM)) / voxelM)));
        bool ice = (flags & (MAT_FREEZES | MAT_FLOWS)) != 0u; // little on a smooth sheet
        float share = (flags & MAT_PLANT) != 0u ? 0.8 : ice ? 0.2 : up ? 0.45 : 0.2;
        s.frost = clamp(frost * share * mix(0.2, 1.0, e) * (0.6 + 0.6 * h), 0.0, 1.0) * (1.0 - s.snow);
    }
    float draught = (flags & (MAT_LIQUID | MAT_EMISSIVE)) == 0u ? portalFrostAt(worldM) : 0.0;
    if (draught > 0.0) { // beside an open portal into the cold (D-R25): rime, and a dusting of the snow blown through
        float h = hashF(ivec3(floor((worldM - n * (0.5 * voxelM)) / voxelM)) + ivec3(17, 0, 0));
        if (up && (flags & MAT_PLANT) == 0u) s.snow = max(s.snow, snowPattern(worldM.xz, 0.9 * draught));
        s.frost = max(s.frost, clamp(draught * (0.55 + 0.6 * h), 0.0, 0.95) * (1.0 - s.snow));
    }
    float amount = wetness;
    if (A.after.y > 0.0 && wetness > 0.0 && wetness < 1.0) {
        // Drying (D-W39): patch by patch and voxel by voxel, in the shade later, hollows last.
        float order = dryingOrder(worldM.xz) + 0.3 * (hashF(ivec3(floor((worldM - n * (0.5 * voxelM)) / voxelM)) + ivec3(0, 311, 0)) - 0.5);
        if (A.volume.x > 0.5 && (U.flags.x & FEATURE_SHADOWS) != 0u) order -= 0.3 * (1.0 - sunShadowMapVisibility(worldM + n * 0.1));
        amount = mix(wetness, clamp((wetness - 0.8 * clamp(order, 0.0, 1.0)) * 5.0, 0.0, 1.0), A.after.y);
    }
    s.wet = amount * e * (up ? 1.0 : 0.75);
    if (A.after.z > 0.0 && e < 1.0) s.wet = max(s.wet, 0.75 * A.after.z * crownShare(probe + vec3(0.0, 0.02, 0.0)) * (up ? 1.0 : 0.5));
    // The ebb has left it (D-W56): wet sand and rock, dry again from the top in uneven patches, water in the hollows.
    float ebb = 0.0;
    if (A.tide.z > 0.0 && worldM.y < A.tide.y + 0.15 && worldM.y > A.tide.x - 0.3) {
        ebb = A.tide.z * smoothstep(0.12, -0.12, worldM.y - A.tide.y + 0.25 * (puddleNoise(worldM.xz * 0.6 + 31.0) - 0.5));
        s.wet = max(s.wet, ebb);
    }
    s.wet *= (1.0 - s.snow) * (1.0 - s.frost);
    if (up && (flags & MAT_PLANT) == 0u && A.surfaceWet.y > 0.0) {
        float n1 = puddleNoise(worldM.xz);
        s.puddle = smoothstep(0.62, 0.72, n1 + 0.25 * (wetness - 1.0)) * A.surfaceWet.y * amount * e * (1.0 - s.snow) * (1.0 - s.frost); // not under crowns: no sky to mirror there
        if (ebb > 0.0) s.puddle = max(s.puddle, 0.8 * smoothstep(0.5, 0.62, n1) * ebb * e * (1.0 - s.snow) * (1.0 - s.frost));
    }
    return s;
}

// Wet surfaces are darker (water fills the pores), snow replaces the albedo.
vec3 weatherAlbedo(vec3 albedo, SurfaceWeather s, uint flags) {
    float dark = A.surfaceWet.x * ((flags & MAT_PLANT) != 0u ? 0.5 : 1.0);
    albedo *= 1.0 - dark * s.wet - 0.25 * s.puddle;
    // Pressed snow is denser and lies in the shadow of the track walls: darker and bluer; rims catch more light.
    vec3 snowCol = A.snowSurface.rgb * mix(vec3(1.0), vec3(0.62, 0.68, 0.8), clamp(s.track, 0.0, 1.0)) *
                   (1.0 + 0.08 * clamp(-s.track * 4.0, 0.0, 1.0));
    albedo = mix(albedo, vec3(0.78, 0.84, 0.9), s.frost);
    return mix(albedo, snowCol, s.snow);
}

// Ring flanks catch the light from the whole sky, not only along the mirrored ray: without this the rings vanish
// under an even overcast sky, where the mirrored ray sees the same gray everywhere. `n`: a normal from
// rainRippleNormal (upward faces only).
float rainRippleSheen(vec3 n) { return n.y > 0.5 ? (1.0 - n.y) * 1.5 : 0.0; }

// Specular reflection of wet surfaces and puddles (not accumulated, like the water surface): the sky in the
// mirrored direction with Fresnel, plus the main light's glint where it is not shadowed (`lightVis`).
vec3 weatherReflection(SurfaceWeather s, vec3 n, vec3 rd, float lightVis) {
    float gloss = max(s.wet, s.puddle);
    if (gloss <= 1e-3 || A.surfaceWet.z <= 0.0) return vec3(0.0);
    vec3 r = reflect(rd, n);
    float cosTheta = clamp(dot(-rd, n), 0.0, 1.0);
    // Schlick with roughness: a wet rough surface never reaches mirror reflectance at grazing angles, a puddle does.
    float smoothness = mix(0.1, 1.0, s.puddle / gloss);
    float fresnel = 0.02 + (smoothness - 0.02) * pow(1.0 - cosTheta, 5.0);
    vec3 col = skyColor(r, 0.0) * (fresnel + rainRippleSheen(n) * s.puddle / gloss);
    // Rough wet surface: broad, weak highlight; puddle: sharp glint.
    float rough = pow(max(dot(r, U.sunDir.xyz), 0.0), 40.0) * 0.4;
    float sharp = pow(max(dot(r, U.sunDir.xyz), 0.0), 600.0) * 6.0;
    col += U.sunColor.rgb * U.sunDir.w * lightVis * fresnel * mix(rough, sharp, s.puddle / max(gloss, 1e-3));
    return col * mix(0.5, 1.0, s.puddle / gloss) * gloss * A.surfaceWet.z;
}

// ---------------------------------------------------------------------------------------
// Rain rings and splashes (D-W11)
// ---------------------------------------------------------------------------------------

// Uniform 0..1 from a hash and a key.
float hashUnit(uint h, uint k) { return float(hash32(h ^ (k * 0x9E3779B9u)) & 0xFFFFFFu) / 16777216.0; }

// Drops hit the ground on a grid of cells (A.ripples.x m), two independent drops per cell. Each drop repeats with
// its own period; heavier rain shortens the pause between drops. Every cycle puts the drop somewhere else.
// Returns false while the drop is pausing; `pos` (world xz, m) and `age` (s) since impact otherwise.
bool rainDrop(ivec2 cell, uint layer, out vec2 pos, out float age) {
    float life = A.ripples.z;
    uint h = hash3i(ivec3(cell, int(layer) * 7919 + 17));
    float rain = clamp(A.weather.x, 0.0, 1.0);
    float period = life * (0.85 + 0.3 * hashUnit(h, 1u)) * (1.0 + 5.0 * (1.0 - rain));
    float cycleF = A.volume.w / period + hashUnit(h, 2u);
    float cycle = floor(cycleF);
    age = (cycleF - cycle) * period;
    uint hc = hash32(h ^ uint(int(cycle)) * 0x85EBCA6Bu);
    pos = (vec2(cell) + 0.1 + 0.8 * vec2(hashUnit(hc, 3u), hashUnit(hc, 4u))) * A.ripples.x;
    return age < life && hashUnit(hc, 5u) < 0.35 + 0.65 * rain;
}

// Hailstones on the ground (D-W35): single white grains near the camera, their mean color further away. They gather in
// small drifts, less on plants (they fall through), none under roofs and crowns.
vec3 hailGround(vec3 albedo, vec3 worldM, vec3 n, uint flags, float footprint, float snow) {
    float cover = A.hail.y;
    if (cover <= 1e-3 || n.y < 0.5 || (U.flags.x & FEATURE_WEATHER) == 0u || (flags & (MAT_LIQUID | MAT_EMISSIVE)) != 0u) return albedo;
    cover *= precipExposure(worldM + vec3(0.0, 0.02, 0.0)) * ((flags & MAT_PLANT) != 0u ? 0.35 : 1.0) * (1.0 - snow);
    if (cover <= 1e-3) return albedo;
    cover *= 0.45 + 0.8 * valueNoise2(worldM.xz * 1.7);
    const vec3 ICE = vec3(0.82, 0.86, 0.9);
    const float CELL = 0.03;
    float fine = 1.0 - smoothstep(0.35 * CELL, 0.9 * CELL, footprint);
    float mean = 0.62 * (1.0 - exp(-1.3 * cover));
    vec3 far = mix(albedo, ICE * 0.9, mean);
    if (fine <= 0.0) return far;
    vec3 near = albedo;
    for (int layer = 0; layer < 3; ++layer) {
        vec2 q = worldM.xz / CELL + float(layer) * vec2(0.37, 0.71);
        ivec2 c = ivec2(floor(q));
        uint h = hash3i(ivec3(c, 917 + layer));
        if (hashUnit(h, 0u) > cover) continue;
        float r = mix(0.22, 0.42, hashUnit(h, 1u)); // in cells
        vec2 at = r + (1.0 - 2.0 * r) * vec2(hashUnit(h, 2u), hashUnit(h, 3u));
        float d = length(q - vec2(c) - at) / r;
        if (d < 1.0) near = ICE * mix(1.0, 0.62, d * d); // round: darker towards the rim
        else if (d < 1.35) near *= 0.8;                  // its contact shadow
    }
    return mix(far, near, fine);
}

// Ring flanks catch the light from the whole sky: rain intensity times exposure to the sky.
float rainOnSurface(vec3 worldM) {
    if ((U.flags.x & FEATURE_WEATHER) == 0u || A.weather.x < 1e-3 || A.ripples.w <= 0.0) return 0.0;
    return precipExposure(worldM + vec3(0.0, 0.02, 0.0));
}

// Slope (dh/dx, dh/dz) of a water surface disturbed by expanding rain rings. Each ring is a short wave packet that
// travels outwards at A.ripples.y m/s and fades over its life. `footprint`: pixel size at the point (m) - rings
// finer than a pixel fade out instead of flickering.
vec2 rainRippleSlope(vec2 xz, float footprint) {
    const float lambda = 0.05;  // wavelength of the ring (m)
    float fade = 1.0 - smoothstep(0.4 * lambda, 1.2 * lambda, footprint);
    if (fade <= 0.0) return vec2(0.0);
    float life = A.ripples.z, speed = A.ripples.y;
    ivec2 base = ivec2(floor(xz / A.ripples.x));
    vec2 slope = vec2(0.0);
    for (int dz = -1; dz <= 1; ++dz)
        for (int dx = -1; dx <= 1; ++dx)
            for (uint layer = 0u; layer < 2u; ++layer) {
                vec2 p;
                float age;
                if (!rainDrop(base + ivec2(dx, dz), layer, p, age)) continue;
                vec2 off = xz - p;
                float dist = length(off);
                float d = dist - speed * age; // distance behind (< 0) or ahead (> 0) of the wave front
                float u = d / lambda;
                if (abs(u) > 2.5 || dist < 1e-4) continue;
                float env = exp(-u * u) * (1.0 - age / life) * (1.0 - age / life);
                // Derivative of sin(2 pi u) exp(-u^2) along the radius, scaled so the steepest slope is 1.
                float dh = (cos(6.2831853 * u) - u / 3.1415927 * sin(6.2831853 * u)) * env;
                slope += off / dist * dh;
            }
    return slope * A.ripples.w * fade;
}

// Normal of an upward water or puddle surface with rain rings; other faces keep `n`. `amount`: 0..1 how much of
// the surface is open water (1 for lakes, the puddle share for puddles).
vec3 rainRippleNormal(vec3 worldM, vec3 n, float footprint, float amount) {
    if (n.y < 0.5 || amount <= 1e-3) return n;
    float r = rainOnSurface(worldM) * amount;
    if (r <= 1e-3) return n;
    vec2 s = rainRippleSlope(worldM.xz, footprint) * r;
    return normalize(vec3(-s.x, 1.0, -s.y));
}

// Splashes (0..1 coverage) on an upward surface where drops just hit: a small crown that widens and vanishes within
// A.splash.x seconds. Drawn after TAA like the rain particles (too short-lived for the temporal filter).
float rainSplash(vec2 xz, float footprint) {
    float dur = A.splash.x, radius = A.splash.y;
    ivec2 base = ivec2(floor(xz / A.ripples.x));
    float cov = 0.0;
    for (int dz = -1; dz <= 1; ++dz)
        for (int dx = -1; dx <= 1; ++dx)
            for (uint layer = 0u; layer < 2u; ++layer) {
                vec2 p;
                float age;
                if (!rainDrop(base + ivec2(dx, dz), layer, p, age) || age > dur) continue;
                float k = age / dur;
                float dist = length(xz - p);
                // Crown: a ring of droplets around the impact, the size of at least a pixel so distant splashes
                // flicker as dots instead of disappearing.
                float ringR = radius * (0.3 + 0.7 * k);
                float width = max(0.35 * radius, 0.7 * footprint);
                float ring = 1.0 - smoothstep(0.5 * width, width, abs(dist - ringR));
                float core = 1.0 - smoothstep(0.0, max(0.4 * radius, 0.7 * footprint), dist);
                float c = max(ring, core * (1.0 - k)) * (1.0 - k * k);
                cov = max(cov, c * min(1.0, radius / max(footprint, 1e-4)));
            }
    return cov;
}

// ---------------------------------------------------------------------------------------
// Particles
// ---------------------------------------------------------------------------------------

// Camera ray through the pixel center without the TAA jitter (the particles are composited after TAA).
vec3 cameraRayUnjittered(vec2 px, ivec2 size) {
    vec2 uv = (px + 0.5) / vec2(size) * 2.0 - 1.0;
    uv.y = -uv.y;
    float tanHalf = U.camForward.w;
    return normalize(U.camForward.xyz + uv.x * tanHalf * U.camRight.w * U.camRight.xyz + uv.y * tanHalf * U.camUp.xyz);
}

uint precipHash(ivec3 c, uint salt) {
    ivec3 w = ((c % PRECIP_PERIOD) + PRECIP_PERIOD) % PRECIP_PERIOD;
    return hash3i(w + ivec3(int(salt) * 1031, 0, 0));
}

// What falls: rain and hail are streaks along their velocity, snow round flakes with a slow wobble.
struct Falling {
    vec3 cell;      // m, at most one particle in each
    float density;  // share of the cells that hold one
    vec3 offset;    // of the moving grid (cells)
    float range;    // m
    vec3 velocity;  // m/s
    float halfLen, radius, opacity; // of a streak (m), of the particle (m)
    bool streak;
    uint salt;
};
Falling fallingRain() {
    return Falling(A.rainCell.xyz, A.rainCell.w, A.rainOffset.xyz, A.rainOffset.w, A.rainShape.xyz,
                   min(A.rainShape.w * 0.5, A.rainCell.y * 0.3), A.precipLook.z, A.precipLook.w, true, 1u);
}
Falling fallingSnow() {
    return Falling(A.snowCell.xyz, A.snowCell.w, A.snowOffset.xyz, A.snowOffset.w, vec3(0.0), 0.0, A.precipLook.x, 0.9, false, 2u);
}
Falling fallingHail() { // the eye smears a stone over about 1/150 s
    return Falling(vec3(A.struck.z), A.hail.x, A.hailOffset.xyz, A.hailOffset.w, vec3(A.windHere.x * A.struck.w, -A.hail.w, A.windHere.y * A.struck.w),
                   A.hail.w / 300.0, A.hail.z, 0.95, true, 3u);
}

// One particle per occupied cell of a grid that moves with the fall velocity. The ray walks the cells front to
// back (3D DDA) up to the range or the scene, and composites the particles it passes close to (premultiplied).
vec4 particleField(vec3 rd, float sceneT, float pixelAngle, Falling what, vec3 color) {
    bool rain = what.streak;
    vec3 cellM = what.cell;
    float density = what.density;
    float range = min(what.range, sceneT);
    vec3 camW = cameraWorldMeters();
    // Camera in the moving field's cell coordinates (wrapped to the hash period for float precision).
    vec3 oc = mod(camW / cellM, float(PRECIP_PERIOD)) - what.offset;
    vec3 rdc = rd / cellM;
    vec3 safe = vec3(abs(rdc.x) < 1e-6 ? 1e-6 : rdc.x, abs(rdc.y) < 1e-6 ? 1e-6 : rdc.y, abs(rdc.z) < 1e-6 ? 1e-6 : rdc.z);
    ivec3 c = ivec3(floor(oc));
    ivec3 stepI = ivec3(sign(safe));
    vec3 tDelta = abs(1.0 / safe);
    vec3 tNext = (vec3(c) + max(vec3(stepI), vec3(0.0)) - oc) / safe;
    vec3 dir = normalize(what.velocity + vec3(0.0, -1e-4, 0.0));
    float halfLen = what.halfLen;
    float radius = what.radius;
    float opacity = what.opacity;
    float time = A.volume.w;
    vec4 acc = vec4(0.0);
    float tCell = 0.0;
    for (int i = 0; i < 96; ++i) {
        if (tCell > range || acc.a > 0.97) break;
        uint h = precipHash(c, what.salt);
        if (hashUnit(h, 0u) < density) {
            // Particle position inside its cell (kept away from the faces so streaks stay inside).
            vec3 j = vec3(hashUnit(h, 1u), hashUnit(h, 2u), hashUnit(h, 3u));
            vec3 pc = vec3(c) + 0.15 + 0.7 * j;
            vec3 P = (pc - oc) * cellM; // relative to the camera (m)
            // Local gusts (D-W7): rain streaks tilt with the local wind, flakes are pushed aside by it.
            vec3 gust = windAt(camW + P) - vec3(A.windHere.x, 0.0, A.windHere.y);
            float tc = 0.0, sc, dist;
            if (rain) {
                float k = length(what.velocity.xz) / max(length(A.windHere.xy), 1e-3); // share of the wind drops take up
                dir = normalize(what.velocity + gust * k + vec3(0.0, -1e-4, 0.0));
                // Closest approach between the view ray and the streak segment P + dir * [-halfLen, halfLen].
                float b = dot(rd, dir), d = dot(rd, -P), e = dot(dir, -P);
                float denom = max(1.0 - b * b, 1e-5);
                tc = clamp((e - b * d) / denom, -halfLen, halfLen);
                vec3 q = P + dir * tc;
                sc = dot(q, rd);
                dist = length(q - rd * sc);
            } else {
                float ph = hashUnit(h, 4u) * 6.2831853;
                P += A.precipLook.y * vec3(sin(time * 1.3 + ph), 0.0, cos(time * 1.1 + ph * 1.7));
                P += gust * 0.35;
                sc = dot(P, rd);
                dist = length(P - rd * sc);
            }
            if (sc > 0.05 && sc < range) {
                float w = sc * pixelAngle;            // pixel footprint at that distance (m)
                float rr = max(radius, 0.6 * w);
                float cov = 1.0 - smoothstep(0.5 * rr, rr, dist);
                if (cov > 0.0) {
                    cov *= rain ? radius / rr : (radius / rr) * (radius / rr);
                    if (rain) cov *= 1.0 - smoothstep(0.55, 1.0, abs(tc) / max(halfLen, 1e-4)); // soft streak ends
                    cov *= smoothstep(0.1, 0.5, sc) * (1.0 - smoothstep(0.6 * range, range, sc));
                    cov *= opacity * (0.6 + 0.4 * hashUnit(h, 5u));
                    if (cov > 1e-3 && !precipSheltered(camW + rd * sc)) {
                        acc.rgb += (1.0 - acc.a) * cov * color;
                        acc.a += (1.0 - acc.a) * cov;
                    }
                }
            }
        }
        // Next cell.
        if (tNext.x < tNext.y && tNext.x < tNext.z) { tCell = tNext.x; tNext.x += tDelta.x; c.x += stepI.x; }
        else if (tNext.y < tNext.z) { tCell = tNext.y; tNext.y += tDelta.y; c.y += stepI.y; }
        else { tCell = tNext.z; tNext.z += tDelta.z; c.z += stepI.z; }
    }
    return acc;
}

// Rain and snow in front of the scene, composited into the tone-mapped image `ldr` (called after TAA: the
// particles move too fast for its reprojection and should stay crisp). Lit by the sky and the main light.
vec3 applyPrecipitation(vec3 ldr, ivec2 px, ivec2 size) {
    if ((U.flags.x & FEATURE_WEATHER) == 0u || U.flags.y != 0u) return ldr;
    bool rain = A.rainCell.w > 1e-3, snow = A.snowCell.w > 1e-3;
    if (!rain && !snow) return ldr;
    float fd = imageLoad(gAlbedo, px).w; // fog distance (level-0 voxels), -2 sky
    float sceneT = fd >= 0.0 ? fd * U.camPos.w : 1e9;
    vec3 rd = cameraRayUnjittered(vec2(px), size);
    float pixelAngle = 2.0 * U.camForward.w / float(size.y);
    vec3 camW = cameraWorldMeters();
    vec3 sky = skyAmbient();
    vec3 sun = U.sunColor.rgb * U.sunDir.w * cloudShadow(camW);
    vec4 acc = vec4(0.0);
    if (snow) {
        acc = particleField(rd, sceneT, pixelAngle, fallingSnow(), A.snowSurface.rgb * (sky + 0.5 * sun));
    }
    if (rain) {
        // Drops refract and reflect their surroundings: mostly sky light, a glint towards the light.
        float glint = 0.15 + 0.6 * pow(max(dot(rd, U.sunDir.xyz), 0.0), 8.0);
        vec4 r = particleField(rd, sceneT, pixelAngle, fallingRain(), sky * 0.9 + sun * glint);
        acc.rgb = r.rgb + (1.0 - r.a) * acc.rgb;
        acc.a = r.a + (1.0 - r.a) * acc.a;
    }
    // Splashes where drops hit an upward surface in the open (D-W11), up to the rain particles' range.
    if (rain && A.splash.z > 0.0 && fd >= 0.0 && sceneT < A.splash.w) {
        vec4 pos = imageLoad(gPos[curBuf()], px);
        if (pos.w >= 0.0 && normalIndexFromCode(pos.w) == 2) {
            vec3 w = camW + rd * sceneT;
            float r = rainOnSurface(w);
            if (r > 1e-3) {
                float c = rainSplash(w.xz, sceneT * pixelAngle) * r * A.splash.z;
                c *= 1.0 - smoothstep(0.6 * A.splash.w, A.splash.w, sceneT);
                vec3 col = sky * 0.9 + sun * 0.35;
                acc.rgb += (1.0 - acc.a) * c * col;
                acc.a += (1.0 - acc.a) * c;
            }
        }
    }
    if (acc.a <= 1e-4) return ldr;
    vec3 particle = aces(acc.rgb / acc.a * U.skyHorizon.w * E.exposure);
    return mix(ldr, particle, acc.a);
}
