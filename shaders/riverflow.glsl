// The current of brooks and rivers on their surface (D-W52): ripples and lanes that run with the water, foam where it is fast.
// The map comes from engine/world/RiverFlow.hpp. The surface stays flat. Needs waves.glsl (WaterFace, waveNoise).

layout(std430, set = 0, binding = 39) readonly buffer RiverFlowBuffer {
    vec4 riverInfo;    // xy: middle of cell (0, 0) (m, relative to the render origin), z: 1 / cell, w: strength (0 = none here)
    uint riverCells[]; // current: x and z as signed 16 bits of 8 m/s
};
const int RIVER_CELLS = 128;

// m/s towards x/z at a place relative to the render origin (m).
vec2 riverFlowAt(vec2 relM) {
    if (riverInfo.w <= 0.0) return vec2(0.0);
    vec2 p = (relM - riverInfo.xy) * riverInfo.z;
    if (any(lessThan(p, vec2(0.0))) || any(greaterThanEqual(p, vec2(float(RIVER_CELLS - 1))))) return vec2(0.0);
    ivec2 i = ivec2(p);
    vec2 f = p - vec2(i);
    int k = i.x + i.y * RIVER_CELLS;
    vec2 v = mix(mix(unpackSnorm2x16(riverCells[k]), unpackSnorm2x16(riverCells[k + 1]), f.x),
                 mix(unpackSnorm2x16(riverCells[k + RIVER_CELLS]), unpackSnorm2x16(riverCells[k + RIVER_CELLS + 1]), f.x), f.y);
    vec2 edge = min(p, vec2(float(RIVER_CELLS - 1)) - p); // the map ends softly
    return v * 8.0 * smoothstep(0.0, 6.0, min(edge.x, edge.y));
}

// Adds the current to a surface. `q`: place on the 64-m tile of the waves, `seen`: size of a pixel on the surface (m),
// `cave`: 1 for the narrow, stony beds under ground (D-H40), which break up more.
void riverFace(inout WaterFace w, vec2 relM, vec2 q, float seen, float cave) {
    vec2 v = riverFlowAt(relM);
    float speed = length(v);
    if (speed < 0.06) return;
    vec2 dir = v / speed, across = vec2(-dir.y, dir.x);
    float swift = smoothstep(0.1, 2.2, speed) * riverInfo.w, wild = smoothstep(1.0, 2.8, speed) * riverInfo.w;
    float drawn = 1.0 - smoothstep(0.08, 0.4, seen);
    float amp = (0.065 + 0.03 * cave) * swift + 0.06 * wild;
    w.rough += amp * amp * (1.0 - drawn * drawn) * 0.6;
    float fine = 1.0 - smoothstep(0.25, 0.9, seen);
    if (fine <= 0.0) return;
    // The pattern runs with the water for a while and starts again; two of them take turns, so nobody sees it.
    float t = U.swayTime.x / 2.2 + waveNoise(q, 9, 31);
    vec2 slope = vec2(0.0);
    float foam = 0.0;
    for (int k = 0; k < 2; ++k) {
        float phase = fract(t + 0.5 * float(k)), share = 1.0 - abs(2.0 * phase - 1.0);
        vec2 o = q - v * ((phase - 0.5) * 2.2) + vec2(17.3, 5.1) * float(k);
        if (drawn > 0.0) {
            // Ripples, longer along the current than across it.
            float a = 0.0, b = 0.0, c = 0.0;
            for (int s = 0; s < 3; ++s) {
                vec2 at = o + dir * (0.16 * float(s - 1));
                a += waveNoise(at, 197, 32 + k), b += waveNoise(at + across * 0.1, 197, 32 + k), c += waveNoise(at + dir * 0.18, 197, 32 + k);
            }
            float d0 = waveNoise(o, 71, 36), d1 = waveNoise(o + across * 0.25, 71, 36), d2 = waveNoise(o + dir * 0.25, 71, 36);
            slope += share * (across * ((b - a) * 0.75 + (d1 - d0) * 1.1) + dir * ((c - a) * 0.45 + (d2 - d0) * 0.8));
        }
        // Lanes of foam in whole voxels: thin threads on a brisk brook, broken white water in rapids.
        vec2 g = (floor(o / 0.1) + 0.5) * 0.1;
        float lane = 0.0;
        for (int s = 0; s < 4; ++s) lane += 0.25 * waveNoise(g + dir * (0.32 * float(s)), 256, 34);
        float froth = 0.65 * hashF(ivec3(floor(g / 0.1), 35 + k)) + 0.35 * waveNoise(g, 151, 37);
        float level = mix(0.70, 0.56, wild) - 0.09 * cave + 0.12 * (waveNoise(g, 23, 38) - 0.5); // in patches
        foam += share * smoothstep(level, level + 0.08, lane) * smoothstep(0.3, 0.65, froth + 0.2 * wild);
    }
    slope *= amp * 14.0 * drawn;
    w.n = normalize(vec3(w.n.x / max(w.n.y, 0.2) - slope.x, 1.0, w.n.z / max(w.n.y, 0.2) - slope.y));
    w.foam = max(w.foam, foam * fine * smoothstep(0.25, 1.1, speed) * mix(0.5, 0.75, wild) * min(riverInfo.w, 1.0));
}
