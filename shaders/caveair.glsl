// Air of the caves (D-H39): light of everything that glows, spread through the open air on a coarse grid around the camera
// (glow.comp), and the haze that makes it visible (volumetric.comp). Walls stop it: a dark cave stays dark.
// U.glowInfo.x: edge of a cell (level-0 voxels, 0 = off), y: share a wall throws back, z: share lost per cell of air,
// w: strength. U.glowMin.xyz / U.glowPrev.xyz: lowest cell of the window (absolute) now and in the last frame,
// U.glowPrev.w: 1 = there was one. U.caveAir: rgb: tint, w: density (1/m). U.caveAirLook: x: share of the density in drifting
// banks, y: time of the drift (m), z: size of the banks (m), w: brightness where strong light levels off.
const ivec3 GLOW_SIZE = ivec3(80, 40, 80); // must match CaveGlow

layout(std430, set = 0, binding = 41) buffer GlowBuffer { uvec2 glowCells[]; }; // half floats: light rg | b, open air 0..1
layout(std430, set = 0, binding = 42) readonly buffer GlowSourceBuffer { uint glowSources[]; }; // RGB9E5

int glowIndex(ivec3 cell) { // absolute cell
    ivec3 c = ((cell % GLOW_SIZE) + GLOW_SIZE) % GLOW_SIZE;
    return c.x + GLOW_SIZE.x * (c.y + GLOW_SIZE.y * c.z);
}
vec4 glowCell(ivec3 cell) {
    uvec2 w = glowCells[glowIndex(cell)];
    return vec4(unpackHalf2x16(w.x), unpackHalf2x16(w.y));
}
vec3 glowSource(int i) {
    uint w = glowSources[i];
    return vec3(w & 511u, (w >> 9) & 511u, (w >> 18) & 511u) * exp2(float(w >> 27) - 24.0);
}

#ifdef CAVE_AIR_READ
// Mean light at p (level-0 voxels from the render origin); closed cells do not count.
vec3 airGlow(vec3 p) {
    vec3 g = p / U.glowInfo.x - 0.5;
    ivec3 base = ivec3(floor(g)), first = U.origin.xyz / int(U.glowInfo.x);
    vec3 f = g - vec3(base);
    ivec3 at = base + first - U.glowMin.xyz;
    if (any(lessThan(at, ivec3(0))) || any(greaterThanEqual(at + 1, GLOW_SIZE))) return vec3(0.0);
    vec3 sum = vec3(0.0);
    float ws = 1e-4;
    for (int i = 0; i < 8; ++i) {
        ivec3 o = ivec3(i & 1, (i >> 1) & 1, i >> 2);
        vec3 t = mix(1.0 - f, f, vec3(o));
        vec4 c = glowCell(base + first + o);
        float w = t.x * t.y * t.z * c.w;
        sum += c.rgb * w;
        ws += w;
    }
    vec3 rim = min(vec3(at), vec3(GLOW_SIZE - 2 - at)); // the grid ends softly
    // Faint light is raised for the eye, strong light levels off (U.caveAirLook.w): both a few fungi and a lake of lava show.
    vec3 l = sum / ws * U.glowInfo.w;
    l /= 1.0 + max(l.r, max(l.g, l.b)) / U.caveAirLook.w;
    return l * smoothstep(0.0, 6.0, min(rim.x, min(rim.y, rim.z)));
}
// Density of the haze at p (m, relative to the camera), thicker in slow banks.
float caveHaze(vec3 p) {
    vec3 w = p + mod(cameraWorldMeters(), 4096.0), s = vec3(1.0, 2.2, 1.0) / U.caveAirLook.z;
    float t = U.caveAirLook.y;
    float n = 0.65 * valueNoise3((w + vec3(t, 0.0, 0.4 * t)) * s) + 0.35 * valueNoise3((w - vec3(0.6 * t, 0.0, t)) * s * 2.7 + 13.0);
    return U.caveAir.w * mix(1.0, 2.6 * smoothstep(0.3, 0.75, n), U.caveAirLook.x);
}
#endif
