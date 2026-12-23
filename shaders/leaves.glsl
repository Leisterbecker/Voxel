// Falling leaves (D-W36), after TAA like rain and snow. In the air: a grid of cells that sinks and drifts with the wind,
// at most one leaf in each. A leaf shows only where the wind can have carried it from a deciduous crown: the canopy map
// (litter.glsl) says where crowns stand, how high they are and what color their leaves have.
// On the ground: dry leaves skitter along with the gusts.
#include "seasoncolor.glsl"
#include "litter.glsl"

// Leaves on their way down per second and area, 0..1: most while the crowns thin out, the first ones when they turn; at
// other times a storm tears off a few. `gust`: wind there (m/s).
float leafFallRate(float altitude, float gust) {
    vec4 plants, ground;
    phenologyAt(altitude, 0.0, plants, ground);
    float c = plants.x;
    float autumn = smoothstep(0.3, 0.9, plants.y) * smoothstep(0.0, 0.08, c) * (0.25 + 3.0 * c * (1.0 - c));
    float torn = 0.12 * c * smoothstep(9.0, 16.0, gust);
    return max(autumn * (0.3 + 0.7 * smoothstep(1.0, 9.0, gust)), torn);
}

// Petals on their way down 0..1 (D-W37): most past the height of the bloom, more in gusts.
float petalFallRate(float altitude, float gust) {
    vec4 plants, ground;
    phenologyAt(altitude, 0.0, plants, ground);
    return plants.z * mix(0.35, 1.0, smoothstep(0.5, 1.0, ground.z)) * (0.35 + 0.65 * smoothstep(1.0, 8.0, gust));
}

// Coverage of a leaf at `p` (from the camera, m) with normal `n` and long axis `u`: an ellipse seen at any angle.
float leafCoverage(vec3 rd, vec3 p, vec3 n, vec3 u, float size, float pixelAngle, out float t) {
    t = dot(p, rd);
    if (t < 0.3) return 0.0;
    float px = t * pixelAngle;
    float facing = max(abs(dot(rd, n)), 0.12); // a curled leaf never vanishes edge-on
    if (length(p - rd * t) > size + px) return 0.0;
    vec3 off = rd * t - p;
    vec3 v = cross(n, u);
    // Offset within the leaf's plane, stretched where the leaf is seen at an angle.
    vec3 side = normalize(cross(rd, n) + 1e-4), slope = cross(rd, side);
    vec3 q = side * dot(off, side) + slope * (dot(off, slope) / facing);
    float e = length(vec2(dot(q, u), dot(q, v) / 0.62 + 0.0) / size);
    float aa = clamp(0.7 * px / (size * facing), 0.02, 1.5);
    float cov = 1.0 - smoothstep(1.0 - 0.5 * aa, 1.0 + 0.5 * aa, e);
    return cov * min(1.0, 2.0 * size * size * facing / (px * px)); // smaller than a pixel
}

vec3 leafLight(vec3 worldM, vec3 n) {
    float lit = A.volume.x > 0.5 && (U.flags.x & FEATURE_SHADOWS) != 0u ? sunShadowMapVisibility(worldM) : 1.0;
    // Thin: lit from behind it glows nearly as bright as from the front.
    float d = dot(n, U.sunDir.xyz);
    return skyAmbient() + U.sunColor.rgb * U.sunDir.w * cloudShadow(worldM) * lit * (0.15 + 0.85 * abs(d)) * (d > 0.0 ? 1.0 : 0.8);
}

// The crown a leaf at `w` came from: looks against the wind at the height it has fallen. Returns its material (0 = none).
uint leafOrigin(vec3 w, vec2 drift, out vec2 at) {
    at = w.xz;
    for (int i = 0; i < 4; ++i) {
        float fallen = float(i) * 3.0 + 0.5, top; // m below its twig
        at = w.xz - drift * fallen;
        uint mat = crownOver(at, top);
        if (mat != 0u && top > w.y + fallen && top < w.y + fallen + 25.0) return mat;
    }
    return 0u;
}
// Under a roof, not under a crown (the precipitation map takes both for shelter).
bool leafSheltered(vec3 w) {
    float top;
    return precipSheltered(w) && crownOver(w.xz, top) == 0u;
}

vec4 leavesInAir(vec3 rd, float sceneT, float pixelAngle) {
    float cell = A.leafLook.x, size = A.leafLook.y, range = min(A.leafLook.z, sceneT);
    vec3 camW = cameraWorldMeters();
    vec3 oc = mod(camW / cell, float(PRECIP_PERIOD)) - A.leafOffset.xyz;
    vec3 safe = mix(vec3(1e-6), rd, greaterThan(abs(rd), vec3(1e-6))) / cell;
    ivec3 c = ivec3(floor(oc)), stepI = ivec3(sign(safe));
    vec3 tDelta = abs(1.0 / safe), tNext = (vec3(c) + max(vec3(stepI), vec3(0.0)) - oc) / safe;
    vec2 drift = A.windHere.xy * A.leafSpeed.y / A.leafSpeed.x; // m sideways per m of fall
    float time = A.volume.w, tCell = 0.0;
    // Gusts are tens of meters wide: two samples along the ray do for all leaves on it.
    vec3 here = vec3(A.windHere.x, 0.0, A.windHere.y);
    vec3 gustNear = windAt(camW + rd * 0.1 * A.leafLook.z), gustFar = windAt(camW + rd * 0.7 * A.leafLook.z);
    vec4 acc = vec4(0.0);
    for (int i = 0; i < 80; ++i) {
        if (tCell > range || acc.a > 0.97) break;
        uint h = precipHash(c, 4u);
        // The rate at the camera sorts most cells out before anything is read from the maps.
        if (hashUnit(h, 0u) < A.leafOffset.w) {
            float ph = 6.2831853 * hashUnit(h, 4u), w = 1.6 + 1.4 * hashUnit(h, 5u);
            vec3 P = (vec3(c) + 0.25 + 0.5 * vec3(hashUnit(h, 1u), hashUnit(h, 2u), hashUnit(h, 3u)) - oc) * cell;
            // It swings from side to side like a pendulum, sinking fastest in the middle of the swing.
            float swing = sin(time * w + ph);
            vec2 across = vec2(cos(ph * 3.0), sin(ph * 3.0));
            P.xz += across * swing * 0.2;
            P.y += 0.07 * cos(2.0 * (time * w + ph));
            vec3 gust = mix(gustNear, gustFar, clamp((dot(P, rd) / A.leafLook.z - 0.1) / 0.6, 0.0, 1.0));
            P += (gust - here) * 0.25;
            float size1 = size * (0.7 + 0.6 * hashUnit(h, 6u));
            if (length(P - rd * dot(P, rd)) < size1 + max(dot(P, rd), 0.0) * pixelAngle) {
                // Tilted against the swing, some tumble over and over.
                float roll = hashUnit(h, 7u) < 0.35 ? time * w * 2.5 + ph : 0.9 * cos(time * w + ph);
                vec3 u = normalize(vec3(across.x * cos(roll), -sin(roll), across.y * cos(roll)));
                vec3 v = normalize(vec3(-across.y, 0.35 * swing, across.x));
                vec3 n = normalize(cross(u, v));
                float t;
                float cov = leafCoverage(rd, P, n, u, size1, pixelAngle, t);
                if (cov > 1e-3 && t < range) {
                    vec3 W = camW + P;
                    bool petal = A.leafRun.z > 0.5;
                    float rate = petal ? petalFallRate(W.y, length(gust.xz)) : leafFallRate(W.y, length(gust.xz));
                    vec2 from;
                    uint mat = hashUnit(h, 0u) < rate * A.leafLook.w && !leafSheltered(W) ? leafOrigin(W, drift, from) : 0u;
                    vec3 petals;
                    if (petal && mat != 0u && blossomAt(mat, vec3(from.x, W.y, from.y), petals) <= 0.0) mat = 0u; // this one does not bloom
                    if (mat != 0u) {
                        cov *= 1.0 - smoothstep(0.7 * range, range, t);
                        vec3 col = mix(litterFreshColor(mat), vec3(0.16, 0.09, 0.04), 0.35 * hashUnit(h, 8u)) * (0.6 + 0.4 * hashUnit(h, 9u));
                        if (petal) col = petals * (0.85 + 0.15 * hashUnit(h, 9u));
                        acc += (1.0 - acc.a) * vec4(col * leafLight(W, n), 1.0) * cov;
                    }
                }
            }
        }
        if (tNext.x < tNext.y && tNext.x < tNext.z) { tCell = tNext.x; tNext.x += tDelta.x; c.x += stepI.x; }
        else if (tNext.y < tNext.z) { tCell = tNext.y; tNext.y += tDelta.y; c.y += stepI.y; }
        else { tCell = tNext.z; tNext.z += tDelta.z; c.z += stepI.z; }
    }
    return acc;
}

// Dry leaves blown along the ground in gusts: hops in a flat grid that moves with the wind. `w`: ground point of the pixel.
vec4 leavesOnGround(vec3 rd, vec3 w, float t, float pixelAngle) {
    const float CELL = 0.8;
    vec3 wind = windAt(w);
    float gust = smoothstep(4.0, 11.0, length(wind.xz)) * A.leafSpeed.z;
    if (gust <= 0.0) return vec4(0.0);
    uint mat;
    float under = canopyAt(w.xz, mat); // leaves lie under the crowns and a little downwind of them
    if (mat == 0u) under = 0.7 * canopyAt(w.xz - normalize(wind.xz + 1e-4) * 4.0, mat);
    vec4 plants, ground;
    phenologyAt(w.y, 0.0, plants, ground);
    float amount = 0.8 * gust * under * clamp(ground.x / U.litter.w, 0.0, 1.0) * clamp(1.6 - 2.5 * ground.y, 0.0, 1.0);
    if (amount <= 0.01 || mat == 0u || leafSheltered(w + vec3(0.0, 0.3, 0.0))) return vec4(0.0);
    vec2 q = (w.xz - A.leafRun.xy) / CELL;
    ivec2 base = ivec2(floor(q));
    vec4 acc = vec4(0.0);
    for (int dz = -1; dz <= 1; ++dz)
        for (int dx = -1; dx <= 1; ++dx) {
            ivec2 c = base + ivec2(dx, dz);
            uint h = hash3i(ivec3(c, 4243));
            if (hashUnit(h, 0u) > amount) continue;
            float beat = A.volume.w * (0.7 + 0.8 * hashUnit(h, 1u)) + hashUnit(h, 2u);
            float x = fract(beat), hop = 4.0 * x * (1.0 - x) * (0.05 + 0.3 * hashUnit(hash32(h + uint(int(floor(beat)))), 3u)) * gust;
            vec2 at = (vec2(c) + 0.2 + 0.6 * vec2(hashUnit(h, 4u), hashUnit(h, 5u))) * CELL + A.leafRun.xy;
            vec3 P = vec3(at.x, w.y + 0.02 + hop, at.y) - w + rd * t;
            float roll = beat * 12.0 + 6.28 * hashUnit(h, 6u);
            vec2 dir = normalize(wind.xz + 1e-4);
            vec3 u = vec3(dir.x * cos(roll), sin(roll), dir.y * cos(roll)), n = normalize(vec3(-dir.x * sin(roll), cos(roll), -dir.y * sin(roll)) + 0.2 * vec3(-dir.y, 0.0, dir.x));
            float s;
            float cov = leafCoverage(rd, P, n, normalize(u - n * dot(u, n)), A.leafLook.y * (0.7 + 0.5 * hashUnit(h, 7u)), pixelAngle, s);
            if (cov <= 1e-3) continue;
            vec3 col = mix(litterFreshColor(mat), vec3(0.09, 0.055, 0.03), 0.5 * hashUnit(h, 8u));
            acc += (1.0 - acc.a) * vec4(col * leafLight(w + vec3(0.0, hop + 0.05, 0.0), n), 1.0) * cov;
        }
    return acc * (1.0 - smoothstep(14.0, 20.0, t));
}

vec3 applyLeaves(vec3 ldr, ivec2 px, ivec2 size) {
    if (A.leafLook.w <= 0.0 || !litterOn() || (U.flags.x & FEATURE_WEATHER) == 0u || U.flags.y != 0u) return ldr;
    float fd = imageLoad(gAlbedo, px).w;
    float sceneT = fd >= 0.0 ? fd * U.camPos.w : 1e9;
    vec3 rd = cameraRayUnjittered(vec2(px), size);
    float pixelAngle = 2.0 * U.camForward.w / float(size.y);
    vec4 acc = A.leafOffset.w > 0.0 ? leavesInAir(rd, sceneT, pixelAngle) : vec4(0.0);
    if (fd >= 0.0 && sceneT < 20.0 && A.leafSpeed.z > 0.0 && rd.y < -0.05) {
        vec4 pos = imageLoad(gPos[curBuf()], px);
        if (pos.w >= 0.0 && normalIndexFromCode(pos.w) == 2) acc += (1.0 - acc.a) * leavesOnGround(rd, cameraWorldMeters() + rd * sceneT, sceneT, pixelAngle);
    }
    if (acc.a <= 1e-3) return ldr;
    return mix(ldr, aces(acc.rgb / acc.a * U.skyHorizon.w * E.exposure), acc.a);
}
