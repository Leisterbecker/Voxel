// Icicles (D-W26). The generator leaves places for them under eaves and rock overhangs (columns of the material
// `icicle`, StructureLibrary); every ray treats these voxels as air (leafBare in common.glsl). In frost the primary
// ray finds thin tapered spikes in them, whose length follows the weather. Included by trace.glsl.
bool gIcicles = false; // set by raymarch.comp around the primary ray
const float ICICLE_RANGE = 45.0; // m, thinner than a pixel beyond
const int ICICLE_MAX = 10;       // voxels a place reaches down at most (ICICLE_LENGTH in Structures.cpp)

// Nearest icicle in voxel v between tEnter and tExit (level 0).
bool icicleHit(ivec3 v, uint m, vec3 ro, vec3 rd, vec3 invDir, float tEnter, float tExit, ivec3 entryNormal, inout Hit h) {
    float vs = U.camPos.w;
    if (tEnter * vs > ICICLE_RANGE) return false;
    ivec3 a = v + U.origin.xyz;
    float grown = icicleAt(float(a.y) * vs);
    if (grown <= 0.0) return false;
    // Depth below the eave; the eave may have been dug away.
    int k = 0;
    uint above = m;
    for (; k < ICICLE_MAX; ++k) {
        above = voxelAtRaw(0, v + ivec3(0, k + 1, 0));
        if (above != m) break;
    }
    if (above == 0u || (materialFlags(above) & MAT_SOLID) == 0u) return false;
    uint seed = hash32(uint(a.x) * 73856093u ^ hash32(uint(a.z) * 19349663u));
    // Groups of long and short ones along the eave.
    float group = 0.45 + 0.55 * valueNoise2(vec2(a.xz) * vs * 1.6 + 13.0);
    const int SLICES = 3;
    float best = 1e30;
    for (int i = 0; i < 2; ++i) {
        uint id = hash32(seed + uint(i) * 0x9E3779B9u);
        vec4 u = vec4(uvec4(id, id >> 8, id >> 16, id >> 24) & 255u) / 255.0;
        float len = grown * group * (0.2 + 0.8 * u.z * u.z) * (i == 0 ? 1.0 : 0.6) / vs * 0.95; // voxels
        if (len <= float(k)) continue;
        float thick = (0.10 + 0.012 / vs * u.w) * (0.6 + 0.4 * grown);
        vec2 p = vec2(v.xz) + 0.25 + 0.5 * u.xy;
        for (int j = 0; j < SLICES; ++j) { // j = 0: top slice of the voxel
            float d = float(k) + float(j) / float(SLICES);
            if (d >= len) break;
            float r = clamp(thick * pow(1.0 - (d + 0.17) / (len + 0.34), 0.7), 0.025, 0.25);
            float yHi = float(v.y + 1) - float(j) / float(SLICES), yLo = yHi - min(1.0 / float(SLICES), len - d);
            int ax, ex;
            vec2 t = rayBox(ro, invDir, vec3(p.x - r, yLo, p.y - r), vec3(p.x + r, yHi, p.y + r), ax, ex);
            if (t.x > t.y || t.y <= tEnter || t.x >= tExit) continue;
            float tn = max(t.x, tEnter);
            if (tn >= best) continue;
            best = tn;
            h.normal = ivec3(0);
            if (t.x >= tEnter) h.normal[ax] = rd[ax] > 0.0 ? -1 : 1;
            else h.normal = entryNormal == ivec3(0) ? startNormal(rd) : entryNormal;
        }
    }
    if (best > 1e29) return false;
    h.hit = true; h.t = best; h.voxel = v; h.mat = m; h.level = 0; h.shift = ivec3(0);
    h.blade = -1.0; h.bend = vec2(0.0); h.motion = vec2(0.0);
    return true;
}
