// Lava (D-H10): color of a molten voxel. Emission is color * emissive (params.x), so the dark crust hardly glows and the
// seams between its plates light the cave. Works in whole voxels (level 0) like everything else.
// Included by trace.glsl before materialAlbedo.

const float LAVA_SEEN = 0.35; // share of its emission in the image, see shadeHit

// Crust plates: x = distance to the nearest seam (0 at the seam), y = random number of the plate.
vec2 lavaPlates(vec2 p, float t) {
    vec2 c = floor(p);
    float d1 = 9.0, d2 = 9.0, id = 0.0;
    for (int j = -1; j <= 1; ++j)
        for (int i = -1; i <= 1; ++i) {
            vec2 g = c + vec2(i, j);
            uint h = hash32(uint(int(g.x)) * 73856093u ^ uint(int(g.y)) * 19349663u);
            float a = float(h & 1023u) / 1023.0, b = float((h >> 10) & 1023u) / 1023.0;
            // Plates jostle: their centres circle slowly.
            vec2 o = g + 0.5 + 0.38 * vec2(sin(6.28 * a + t * (0.10 + 0.12 * b)), cos(6.28 * b + t * (0.13 + 0.10 * a)));
            float d = length(p - o);
            if (d < d1) d2 = d1, d1 = d, id = a;
            else d2 = min(d2, d);
        }
    return vec2(d2 - d1, id);
}

vec3 lavaColor(vec3 base, uint flags, ivec3 absVoxel, vec3 worldMeters) {
    float vs = U.camPos.w, t = U.swayTime.x;
    vec3 w = (floor(worldMeters / vs) + 0.5) * vs;
    vec3 deep = base * vec3(0.42, 0.25, 0.3), hot = base * vec3(1.0, 3.4, 3.0);
    vec3 crust = vec3(0.011, 0.0042, 0.0034);
    if ((flags & MAT_FALL) != 0u) { // falling lava: slow, thick strands with darker clots
        uint colHash = hash32(uint(absVoxel.x) * 73856093u ^ uint(absVoxel.z) * 19349663u);
        float y = worldMeters.y + t * (0.9 + 0.5 * float(colHash & 255u) / 255.0) + float((colHash >> 16) & 1023u) * 0.02;
        float h = float(hash32(colHash ^ uint(int(floor(y / (0.35 + 0.5 * float((colHash >> 8) & 255u) / 255.0)))) * 2654435761u) & 1023u) / 1023.0;
        return h < 0.16 ? mix(crust, deep, 0.55) : mix(base, hot, h * h);
    }
    // The whole sheet drifts and is stretched by slow eddies.
    vec2 p = w.xz + vec2(0.045, 0.028) * t;
    p += 0.8 * vec2(valueNoise2(w.xz * 0.23 + 0.013 * t), valueNoise2(w.xz * 0.23 + 31.7 - 0.011 * t));
    vec2 plate = lavaPlates(p * 0.62, t);
    float open = valueNoise2(w.xz * 0.16 + vec2(0.02 * t, 5.0)); // 0..1: closed crust .. open melt
    float width = mix(0.05, 0.34, smoothstep(0.35, 0.85, open));
    float heat = 1.0 - smoothstep(width * 0.35, width, plate.x);
    heat = max(heat, smoothstep(0.80, 0.93, open) * 0.8);
    float grain = hashF(ivec3(floor(w / vs)) + ivec3(0, 0, int(floor(t * 1.5))));
    // Bubbles: a dome that swells, bursts and leaves a bright ring; one place per 0.9 m, most of them quiet.
    vec2 cell = floor(w.xz / 0.9);
    uint bh = hash32(uint(int(cell.x)) * 83492791u ^ uint(int(cell.y)) * 73856093u);
    if ((bh & 7u) < 2u) {
        float phase = fract(t * (0.12 + 0.10 * float((bh >> 3) & 255u) / 255.0) + float((bh >> 11) & 255u) / 255.0);
        vec2 mid = (cell + 0.32 + 0.36 * vec2(float((bh >> 19) & 63u), float((bh >> 25) & 63u)) / 63.0) * 0.9;
        float r = length(w.xz - mid), size = 0.30 * smoothstep(0.0, 0.7, phase);
        if (phase < 0.7) heat = r < size ? max(heat, 0.35 + 0.65 * smoothstep(0.4, 1.0, r / max(size, 1e-3)) * phase) : heat;
        else heat = max(heat, (1.0 - (phase - 0.7) / 0.3) * (1.0 - smoothstep(0.25, 0.42, r)));
    }
    vec3 rock = crust * (0.7 + 0.7 * plate.y + 0.5 * (grain - 0.5));
    vec3 melt = heat < 0.5 ? mix(deep, base, heat * 2.0) : mix(base, hot, heat * 2.0 - 1.0);
    return mix(rock, melt * (0.9 + 0.2 * grain), smoothstep(0.02, 0.35, heat));
}
