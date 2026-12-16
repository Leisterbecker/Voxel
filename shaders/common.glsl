// Shared declarations for the voxel ray marcher. Must match render/Renderer.hpp and render/GpuWorld.hpp.

struct LevelUniform {
    ivec4 gridMinRel; // xyz: min chunk relative to render origin (level chunks), w: committed (0/1)
    ivec4 slotOffset; // xyz: render origin chunk mod grid
};

layout(std140, set = 0, binding = 1) uniform Frame {
    vec4 camPos;     // xyz relative to render origin (level-0 voxels), w: voxel size (m)
    vec4 camForward; // w: tan(fovY/2)
    vec4 camRight;   // w: aspect
    vec4 camUp;      // w: time
    vec4 sunDir;     // w: intensity
    vec4 sunColor;   // w: ambient strength
    vec4 skyZenith;  // w: fog density (1/m)
    vec4 skyHorizon; // w: exposure
    ivec4 grid;      // xyz: chunks per level, w: levels
    ivec4 origin;    // xyz: render origin (level-0 voxels, low 32 bits), w: frame
    uvec4 flags;     // x: features, y: debug view, zw: size
    vec4 cursor;     // xyz: brush center (relative), w: radius
    vec4 lantern;    // rgb, w: range (voxels)
    LevelUniform levels[8];
} U;

layout(std430, set = 0, binding = 2) readonly buffer GridBuffer { uint gridSlots[]; };
layout(std430, set = 0, binding = 3) readonly buffer RecordBuffer { uint records[]; };
layout(std430, set = 0, binding = 4) readonly buffer BrickBuffer { uint bricks[]; };

struct Material {
    vec4 color;  // rgb, variation
    vec4 params; // emissive, flags, tint, unused
};
layout(std430, set = 0, binding = 5) readonly buffer MaterialBuffer { Material materials[]; };

const uint SLOT_UNIFORM = 0x80000000u;
const uint MAT_SOLID = 1u;
const uint MAT_LIQUID = 2u;
const uint MAT_PLANT = 4u;
const uint MAT_EMISSIVE = 8u;

const uint FEATURE_SHADOWS = 1u;
const uint FEATURE_AO = 2u;
const uint FEATURE_SKY_OCCLUSION = 4u;
const uint FEATURE_LANTERN = 8u;
const uint FEATURE_WATER = 16u;

uint materialFlags(uint m) { return uint(materials[m].params.y); }

// ---------------------------------------------------------------------------------------
// World lookup
// ---------------------------------------------------------------------------------------

uint slotValue(int level, ivec3 chunkRel) {
    ivec3 g = U.grid.xyz;
    ivec3 s = (chunkRel + U.levels[level].slotOffset.xyz + g * 4096) % g;
    return gridSlots[level * g.x * g.y * g.z + s.x + g.x * (s.y + g.y * s.z)];
}

bool chunkInLevel(int level, ivec3 chunkRel) {
    ivec3 lo = U.levels[level].gridMinRel.xyz;
    return all(greaterThanEqual(chunkRel, lo)) && all(lessThan(chunkRel, lo + U.grid.xyz));
}

uint brickVoxel(uint brick, ivec3 local) {
    uint vi = uint(local.x + local.y * 8 + local.z * 64);
    uint word = bricks[brick * 256u + (vi >> 1)];
    return (word >> ((vi & 1u) * 16u)) & 0xFFFFu;
}

// Material at a level-relative voxel coordinate (0 if outside or empty).
uint voxelAt(int level, ivec3 v) {
    ivec3 c = v >> 5;
    if (!chunkInLevel(level, c)) return 0u;
    uint sv = slotValue(level, c);
    if (sv == 0u) return 0u;
    if ((sv & SLOT_UNIFORM) != 0u) return sv & 0xFFFFu;
    ivec3 local = v & 31;
    ivec3 b = local >> 3;
    uint be = records[(sv - 1u) * 64u + uint(b.x + b.y * 4 + b.z * 16)];
    if (be == 0u) return 0u;
    if ((be & SLOT_UNIFORM) != 0u) return be & 0xFFFFu;
    return brickVoxel(be - 1u, local & 7);
}

// ---------------------------------------------------------------------------------------
// Hashing / noise
// ---------------------------------------------------------------------------------------

uint hash32(uint x) {
    x ^= x >> 16; x *= 0x7feb352du;
    x ^= x >> 15; x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}
uint hash3i(ivec3 p) { return hash32(uint(p.x) * 73856093u ^ hash32(uint(p.y) * 19349663u ^ hash32(uint(p.z) * 83492791u))); }
float hashF(ivec3 p) { return float(hash3i(p) & 0xFFFFFFu) / 16777216.0; }

float valueNoise3(vec3 p) {
    ivec3 i = ivec3(floor(p));
    vec3 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = mix(hashF(i), hashF(i + ivec3(1, 0, 0)), f.x);
    float b = mix(hashF(i + ivec3(0, 1, 0)), hashF(i + ivec3(1, 1, 0)), f.x);
    float c = mix(hashF(i + ivec3(0, 0, 1)), hashF(i + ivec3(1, 0, 1)), f.x);
    float d = mix(hashF(i + ivec3(0, 1, 1)), hashF(i + ivec3(1, 1, 1)), f.x);
    return mix(mix(a, b, f.y), mix(c, d, f.y), f.z) * 2.0 - 1.0;
}

float valueNoise2(vec2 p) {
    ivec2 i = ivec2(floor(p));
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hashF(ivec3(i, 0)), b = hashF(ivec3(i + ivec2(1, 0), 0));
    float c = hashF(ivec3(i + ivec2(0, 1), 0)), d = hashF(ivec3(i + ivec2(1, 1), 0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}
