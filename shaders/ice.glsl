// Ice on open water (D-W25). The thickness follows the altitude (waterIce in atmosphere.glsl); the physics lets
// bodies stand on it from A.frostRange.z m on (World::isIce), where the sheet is closed everywhere. The sea freezes on
// its own terms (D-W45, seaice.glsl).
#include "seaice.glsl"

// Is the water at this altitude, of a material with these flags, the sea?
bool seaWater(float altitudeM, uint flags) { return (flags & MAT_FLOWS) != 0u && isSea(altitudeM); }

// Whether the sheet is closed at a point of the water surface: thin ice starts in the shallows and in patches.
bool iceClosed(vec3 worldM, float ice, float depthM) {
    if (ice <= 0.0) return false;
    float carry = A.frostRange.z;
    if (ice >= 0.85 * carry) return true;
    if (interactionAt(worldM).z > 0.3) return false; // broken open by a body wading through
    float n = valueNoise2(worldM.xz * 0.45) * 0.6 + valueNoise2(worldM.xz * 2.1 + 9.0) * 0.4;
    float need = 0.85 * carry * (0.15 + 0.85 * smoothstep(0.0, 1.5, depthM)) * (0.3 + 1.4 * clamp(n - 0.2, 0.0, 0.5));
    return ice > need;
}

// Crack network: straight edges between the cells of a Voronoi pattern of `size` m, only some of them (long broken
// lines instead of a closed net). `w` half width (m), 0..1.
float iceCrack(vec2 p, float size, float w, float share, float footprint) {
    vec2 q = p / size;
    ivec2 c = ivec2(floor(q));
    vec2 a = vec2(0.0), b = vec2(0.0);
    float da = 1e9, db = 1e9;
    uint ha = 0u, hb = 0u;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) {
            uint h = hash3i(ivec3(c + ivec2(x, y), 4711));
            vec2 s = vec2(c + ivec2(x, y)) + 0.1 + 0.8 * vec2(h & 1023u, (h >> 10) & 1023u) / 1023.0;
            float d = dot(q - s, q - s);
            if (d < da) {
                db = da; b = a; hb = ha;
                da = d; a = s; ha = h;
            } else if (d < db) {
                db = d; b = s; hb = h;
            }
        }
    if (float(hash32(ha ^ hb) & 1023u) > share * 1023.0) return 0.0; // same for both sides of the edge
    float d = dot(0.5 * (a + b) - q, normalize(b - a)) * size; // distance to the edge (m)
    float ww = max(w, footprint);
    return (1.0 - smoothstep(0.4 * ww, 1.4 * ww, d)) * (w / ww);
}

// Look of the sheet: rgb albedo, a: opacity (clear black ice shows the bottom, snow ice is white).
vec4 iceLook(vec2 xz, float ice, float footprint) {
    float white = smoothstep(0.35, 0.7, valueNoise2(xz * 0.17 + 5.0) * 0.6 + valueNoise2(xz * 0.9 + 21.0) * 0.4) *
                  smoothstep(0.04, 0.3, ice);
    vec4 c = vec4(mix(vec3(0.18, 0.31, 0.38), vec3(0.42, 0.53, 0.6), white), mix(0.3, 0.75, smoothstep(0.02, 0.3, ice)));
    c.a = mix(c.a, 0.92, white);
    // Cracks: long ones through the whole sheet, a finer net once it is thick; frozen-in bubbles in the clear parts.
    vec2 bent = xz + 0.25 * vec2(valueNoise2(xz * 1.1), valueNoise2(xz * 1.1 + 50.0)); // slightly jagged
    float crack = smoothstep(0.05, 0.1, ice) * iceCrack(bent, 5.0, 0.02, 0.45, footprint);
    crack = max(crack, 0.5 * smoothstep(0.1, 0.25, ice) * iceCrack(bent + 40.0, 1.3, 0.008, 0.3, footprint));
    c = mix(c, vec4(0.8, 0.88, 0.92, 0.95), crack);
    if (footprint < 0.05) {
        ivec2 cell = ivec2(floor(xz * 8.0));
        uint h = hash3i(ivec3(cell, 77));
        vec2 at = vec2(h & 255u, (h >> 8) & 255u) / 255.0 * 0.6 + 0.2;
        float r = 0.06 + 0.2 * float((h >> 16) & 255u) / 255.0;
        if (float(h >> 24) < 70.0 * smoothstep(0.55, 0.8, valueNoise2(xz * 0.8 + 70.0)) && distance(fract(xz * 8.0), at) < r) c = mix(c, vec4(0.75, 0.84, 0.9, 0.9), 0.5 * (1.0 - white));
    }
    return c;
}

// The sheet from below (D-R23): daylight glows through it, dimmed by thickness and snow, cracks and white ice scatter
// it; clear ice shows what lies above. rgb: its glow in daylight `day`, a: opacity. `deep`: the water it mirrors in air
// pockets, bubbles flattened against its underside.
vec4 iceFromBelow(vec3 worldM, float ice, bool sea, float footprint, vec3 day, vec3 deep) {
    vec2 xz = worldM.xz;
    float snow = snowDepthAt(worldM);
    vec4 look;
    if (sea) {
        look = seaIceLook(max(footprint, 0.3));
        // Algae grow on the underside when the light comes back: brown and green in patches.
        float algae = smoothstep(0.45, 0.75, valueNoise2(xz * 0.21 + 3.0) * 0.6 + valueNoise2(xz * 1.7 + 13.0) * 0.4) * smoothstep(0.2, 0.7, ice) * smoothstep(0.05, 0.35, U.sunDir.y);
        look.rgb = mix(look.rgb, vec3(0.42, 0.4, 0.14), 0.6 * algae);
    } else look = iceLook(xz, ice, 1.0); // without its fine cracks and frozen-in bubbles
    // Cracks seen against the light: a thin bright line of uneven strength in a faint, wide band of healed ice.
    vec2 bent = xz + 0.25 * vec2(valueNoise2(xz * 1.1), valueNoise2(xz * 1.1 + 50.0)) + 0.03 * vec2(valueNoise2(xz * 9.0), valueNoise2(xz * 9.0 + 20.0));
    float uneven = smoothstep(0.15, 0.75, valueNoise2(xz * 2.3 + 9.0));
    float crack = iceCrack(bent, 5.0, 0.006, 0.45, footprint) * (0.25 + 0.75 * uneven) + 0.28 * iceCrack(bent, 5.0, 0.07, 0.45, footprint);
    crack = max(crack, 0.45 * uneven * iceCrack(bent + 40.0, 1.3, 0.004, 0.3, footprint)) * smoothstep(0.05, 0.1, ice);
    look = mix(look, vec4(0.85, 0.92, 0.95, 0.95), min(crack, 1.0));
    // Frost grows on the underside: a fine grain, gone where it would be finer than a pixel.
    float grain = (valueNoise2(xz * 14.0) * 0.6 + valueNoise2(xz * 37.0 + 5.0) * 0.4 - 0.5) * (1.0 - smoothstep(0.02, 0.07, footprint));
    // Most of the light goes back up; the rest would dazzle an eye adapted to the water if it were brighter than land in the sun.
    vec3 trans = 0.4 * exp(-ice * vec3(2.6, 0.9, 0.6) - snow * vec3(9.0, 7.5, 7.0));
    float patches = valueNoise2(worldM.xz * 0.6 + 31.0) * 0.6 + valueNoise2(worldM.xz * 2.7 + 3.0) * 0.4;
    vec3 col = day * trans * (0.12 + 0.75 * look.rgb) * (0.7 + 0.6 * patches) * (1.0 + 0.7 * grain);
    float a = mix(clamp(look.a + 0.25 * grain, 0.0, 1.0), 1.0, 1.0 - exp(-40.0 * snow));
    float n = valueNoise2(worldM.xz * 2.3 + 60.0) * 0.55 + valueNoise2(worldM.xz * 6.1 + 7.0) * 0.45;
    // Flat bubbles mirror the water below; only their rounded rims catch the light, more on one side.
    float pocket = smoothstep(0.74, 0.755, n), edge = pocket * (1.0 - smoothstep(0.755, 0.785, n));
    vec3 air = deep + day * trans * (0.16 + 0.25 * smoothstep(0.78, 0.95, n));
    col = mix(mix(col, air, 0.7 * pocket), day * trans * 0.8, 0.55 * edge * (0.3 + 0.7 * valueNoise2(xz * 5.0 + 40.0)));
    return vec4(col, max(a, 0.8 * pocket));
}
