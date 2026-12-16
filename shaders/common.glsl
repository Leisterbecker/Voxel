// Shared declarations for the voxel ray marcher. Must match render/Renderer.hpp and render/GpuWorld.hpp.

struct LevelUniform {
    ivec4 gridMinRel; // xyz: min chunk relative to render origin (level chunks), w: committed (0/1)
    ivec4 slotOffset; // xyz: toroidal slot of the box's min chunk (gridMin mod grid), w: top of content (chunk y,
                      //    relative to the render origin; only air at and above it)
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
    vec4 prevCamPos;  // xyz: previous frame's camera relative to the current render origin, w: history valid (0/1)
    vec4 prevForward; // w: previous tan(fovY/2)
    vec4 prevRight;   // w: previous aspect
    vec4 prevUp;      // w: unused
    vec4 lighting;    // x: sun angular radius (rad), y: indirect light strength, z: max history frames, w: frame time (s)
    ivec4 temporal;   // xyz: previous render origin minus current (level-0 voxels), w: index of the current buffers (0/1)
    vec4 exposureParams; // x: reference luminance, y: adaptation strength (0..1), z: min exposure, w: max exposure
    vec4 lod;            // x: horizontal radius of level 0's region around the camera (level-0 voxels; doubles per
                         //    level), y: vertical stretch (horizontal / vertical radius), z: 1 = use the regions,
                         //    w: width of the dithered transition band (fraction of the radius)
    vec4 taa;            // xy: subpixel jitter of this frame (pixels), z: 1 = TAA on, w: weight of the new frame
    ivec4 misc;          // x: brick pool shift (bricks per pool = 1 << x)
    LevelUniform levels[8];
} U;

layout(std430, set = 0, binding = 2) readonly buffer GridBuffer { uint gridSlots[]; };
layout(std430, set = 0, binding = 3) readonly buffer RecordBuffer { uint records[]; };
// Brick pools: brick b lives in pool b >> U.misc.x at index b & mask (see GpuWorld). Selected with a chain of
// branches (no non-uniform descriptor indexing needed); the specialization constant removes the unused ones.
const int MAX_BRICK_POOLS = 16;
// Pools actually in use (set at pipeline creation): the pool selection below folds to that many branches.
layout(constant_id = 0) const int BRICK_POOL_COUNT = MAX_BRICK_POOLS;
// Dense brick: 512 u16 materials (256 words). Its occupancy (bit cx + 4 cy + 16 cz set if the 2^3 cell holds a
// voxel) lives in a separate buffer, so a brick stays 1 KiB and the pools fill the per-buffer size limit.
const uint BRICK_WORDS = 256u;
layout(std430, set = 0, binding = 15) readonly buffer OccupancyBuffer { uvec2 brickOcc[]; };
layout(std430, set = 0, binding = 4) readonly buffer BrickBuffer { uint words[]; } brickPools[MAX_BRICK_POOLS];

uint brickWord(uint brick, uint word) {
    uint pool = brick >> uint(U.misc.x);
    uint i = (brick & ((1u << uint(U.misc.x)) - 1u)) * BRICK_WORDS + word;
    if (BRICK_POOL_COUNT <= 1 || pool == 0u) return brickPools[0].words[i];
    if (BRICK_POOL_COUNT <= 2 || pool == 1u) return brickPools[1].words[i];
    if (BRICK_POOL_COUNT <= 3 || pool == 2u) return brickPools[2].words[i];
    if (BRICK_POOL_COUNT <= 4 || pool == 3u) return brickPools[3].words[i];
    if (BRICK_POOL_COUNT <= 5 || pool == 4u) return brickPools[4].words[i];
    if (BRICK_POOL_COUNT <= 6 || pool == 5u) return brickPools[5].words[i];
    if (BRICK_POOL_COUNT <= 7 || pool == 6u) return brickPools[6].words[i];
    if (BRICK_POOL_COUNT <= 8 || pool == 7u) return brickPools[7].words[i];
    if (BRICK_POOL_COUNT <= 9 || pool == 8u) return brickPools[8].words[i];
    if (BRICK_POOL_COUNT <= 10 || pool == 9u) return brickPools[9].words[i];
    if (BRICK_POOL_COUNT <= 11 || pool == 10u) return brickPools[10].words[i];
    if (BRICK_POOL_COUNT <= 12 || pool == 11u) return brickPools[11].words[i];
    if (BRICK_POOL_COUNT <= 13 || pool == 12u) return brickPools[12].words[i];
    if (BRICK_POOL_COUNT <= 14 || pool == 13u) return brickPools[13].words[i];
    if (BRICK_POOL_COUNT <= 15 || pool == 14u) return brickPools[14].words[i];
    return brickPools[15].words[i];
}

struct Material {
    vec4 color;  // rgb, variation
    vec4 params; // emissive, flags, tint, unused
};
layout(std430, set = 0, binding = 5) readonly buffer MaterialBuffer { Material materials[]; };

const uint SLOT_UNIFORM = 0x80000000u;
const uint SLOT_MISSING = 0x7FFFFFFFu; // content without GPU memory yet: use the next coarser level there
const uint MAT_SOLID = 1u;
const uint MAT_LIQUID = 2u;
const uint MAT_PLANT = 4u;
const uint MAT_EMISSIVE = 8u;

const uint FEATURE_SHADOWS = 1u;
const uint FEATURE_AO = 2u;
const uint FEATURE_SKY_OCCLUSION = 4u;
const uint FEATURE_LANTERN = 8u;
const uint FEATURE_WATER = 16u;
const uint FEATURE_TEMPORAL = 32u;
const uint FEATURE_AUTO_EXPOSURE = 64u;

// Lighting G-buffer shared by raymarch.comp (writes), temporal.comp and composite.comp.
// gPos: xyz hit position relative to the render origin (level-0 voxels), w: surface code (normal index + 6 * level)
//       or -1 when the pixel has no accumulated lighting (sky, debug views).
// gAlbedo: rgb factor applied to the accumulated light, w: fog distance (level-0 voxels) or -1 for no fog.
// gDirect: radiance that is not accumulated (sky, emission, lantern, water reflection).
// gLight: this frame's noisy light sample (sun + indirect), history: accumulated light, w: frame count.
layout(set = 0, binding = 6, rgba32f) uniform image2D gPos[2];
layout(set = 0, binding = 7, rgba16f) uniform image2D gAlbedo;
layout(set = 0, binding = 8, rgba16f) uniform image2D gDirect;
layout(set = 0, binding = 9, rgba16f) uniform image2D gLight;
layout(set = 0, binding = 10, rgba16f) uniform image2D history[2];
// Tone-mapped color before anti-aliasing (composite.comp) and the TAA history (taa.comp).
layout(set = 0, binding = 12, rgba16f) uniform image2D gColor;
layout(set = 0, binding = 13, rgba16f) uniform image2D colorHistory[2];
// Indirect light at half resolution (indirect.comp): one sample per 2x2 block, rgb radiance, a = index (0..3) of
// the pixel in the block it was traced from, or -1 for none.
layout(set = 0, binding = 14, rgba16f) uniform image2D gIndirect;

// Eye adaptation state, written by exposure.comp, persistent across frames.
layout(std430, set = 0, binding = 11) buffer ExposureBuffer {
    float exposure;   // multiplier applied before tone mapping
    float averageLum; // geometric mean scene luminance (before exposure)
    float pad0, pad1;
} E;

float luminance(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }

int curBuf() { return U.temporal.w; }
int prevBuf() { return 1 - U.temporal.w; }

vec3 normalFromCode(float code) {
    int k = int(code) % 6;
    vec3 n = vec3(0.0);
    n[k >> 1] = (k & 1) == 0 ? 1.0 : -1.0;
    return n;
}
float levelScaleFromCode(float code) { return float(1 << (int(code) / 6)); }
int normalIndexFromCode(float code) { return int(code) % 6; }
// Same surface for light reuse: same face orientation and the same plane within the coarser of the two voxel
// sizes. The LOD level may differ (pixels in the dithered transition band alternate between levels).
bool sameSurface(vec4 a, vec4 b) {
    if (a.w < 0.0 || b.w < 0.0 || normalIndexFromCode(a.w) != normalIndexFromCode(b.w)) return false;
    float s = max(levelScaleFromCode(a.w), levelScaleFromCode(b.w));
    return abs(dot(a.xyz - b.xyz, normalFromCode(a.w))) <= 0.6 * s;
}
float surfaceCode(ivec3 n, int level) {
    int k = n.x != 0 ? (n.x > 0 ? 0 : 1) : (n.y != 0 ? (n.y > 0 ? 2 : 3) : (n.z > 0 ? 4 : 5));
    return float(k + 6 * level);
}

// Camera ray through pixel `px` (current frame), including this frame's TAA jitter.
vec3 cameraRay(vec2 px, ivec2 size) {
    vec2 uv = (px + 0.5 + U.taa.xy) / vec2(size) * 2.0 - 1.0;
    uv.y = -uv.y;
    float tanHalf = U.camForward.w;
    return normalize(U.camForward.xyz + uv.x * tanHalf * U.camRight.w * U.camRight.xyz + uv.y * tanHalf * U.camUp.xyz);
}

uint materialFlags(uint m) { return uint(materials[m].params.y); }

// ---------------------------------------------------------------------------------------
// World lookup
// ---------------------------------------------------------------------------------------

// Slot of a chunk inside the level's box (callers check chunkInLevel first). The grid is toroidal; slotOffset holds
// the slot of the box's min corner, so a subtraction and one conditional wrap replace an integer modulo per step.
uint slotValue(int level, ivec3 chunkRel) {
    ivec3 g = U.grid.xyz;
    ivec3 s = chunkRel - U.levels[level].gridMinRel.xyz + U.levels[level].slotOffset.xyz;
    s -= g * ivec3(greaterThanEqual(s, g));
    return gridSlots[level * g.x * g.y * g.z + s.x + g.x * (s.y + g.y * s.z)];
}

bool chunkInLevel(int level, ivec3 chunkRel) {
    ivec3 lo = U.levels[level].gridMinRel.xyz;
    return all(greaterThanEqual(chunkRel, lo)) && all(lessThan(chunkRel, lo + U.grid.xyz));
}

uvec2 brickOccupancy(uint brick) { return brickOcc[brick]; }
bool cellOccupied(uvec2 occ, ivec3 local) {
    uint bit = uint((local.x >> 1) + 4 * (local.y >> 1) + 16 * (local.z >> 1));
    return ((bit < 32u ? occ.x >> bit : occ.y >> (bit - 32u)) & 1u) != 0u;
}

uint brickVoxel(uint brick, ivec3 local) {
    uint vi = uint(local.x + local.y * 8 + local.z * 64);
    uint word = brickWord(brick, vi >> 1);
    return (word >> ((vi & 1u) * 16u)) & 0xFFFFu;
}

// Material at a level-relative voxel coordinate (0 if outside or empty).
uint voxelAt(int level, ivec3 v) {
    ivec3 c = v >> 5;
    if (!chunkInLevel(level, c)) return 0u;
    uint sv = slotValue(level, c);
    if (sv == 0u || sv == SLOT_MISSING) return 0u;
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

// ---------------------------------------------------------------------------------------
// Sky, fog, tone mapping
// ---------------------------------------------------------------------------------------

// Sky radiance. `sunDisk` = 0 leaves out the sun disc (indirect rays sample the sun separately).
vec3 skyColor(vec3 rd, float sunDisk) {
    vec3 sun = U.sunDir.xyz;
    float y = rd.y;
    vec3 col = mix(U.skyHorizon.rgb, U.skyZenith.rgb, pow(clamp(y, 0.0, 1.0), 0.45));
    col = mix(col, U.skyHorizon.rgb * 0.6, clamp(-y * 3.0, 0.0, 1.0));
    float sd = max(dot(rd, sun), 0.0);
    col += U.sunColor.rgb * (pow(sd, 8.0) * 0.12 + pow(sd, 128.0) * 0.6);
    col += U.sunColor.rgb * smoothstep(0.99955, 0.99975, sd) * 30.0 * U.sunDir.w * sunDisk;
    // Simple cloud layer.
    if (y > 0.01) {
        vec2 uv = rd.xz / y * 0.6 + vec2(U.camUp.w * 0.004, 0.0);
        float n = 0.0, amp = 0.55, freq = 1.0;
        for (int i = 0; i < 4; ++i) { n += valueNoise2(uv * freq) * amp; freq *= 2.1; amp *= 0.5; }
        float cover = smoothstep(0.48, 0.78, n) * smoothstep(0.01, 0.2, y);
        vec3 cloud = mix(vec3(0.75, 0.78, 0.85), vec3(1.0), clamp(dot(sun, vec3(0, 1, 0)) * 0.5 + 0.5, 0.0, 1.0));
        cloud *= U.sunColor.rgb * 0.35 * U.sunDir.w + U.skyZenith.rgb * 0.6;
        col = mix(col, cloud, cover * 0.85);
    }
    return col;
}

// Aerial perspective: exponential height fog (dense in valleys, thin on peaks) integrated along the view ray,
// tinted towards the sun color when looking into the sun. Density U.skyZenith.w is per meter at sea level.
vec3 applyFog(vec3 col, vec3 rd, float distVoxels) {
    const float falloff = 0.012; // 1/m: density halves about every 58 m of altitude
    float meters = distVoxels * U.camPos.w;
    float camHeight = (U.camPos.y + float(U.origin.y)) * U.camPos.w;
    float density = U.skyZenith.w * exp(-falloff * max(camHeight, 0.0));
    float k = falloff * rd.y * meters;
    float heightTerm = abs(k) > 1e-3 ? (1.0 - exp(-k)) / k : 1.0 - 0.5 * k;
    float f = 1.0 - exp(-density * meters * heightTerm);
    vec3 fogCol = mix(U.skyHorizon.rgb, skyColor(normalize(vec3(rd.x, max(rd.y, 0.02), rd.z)), 0.0), 0.4);
    float sunAmount = pow(max(dot(rd, U.sunDir.xyz), 0.0), 6.0);
    fogCol = mix(fogCol, U.sunColor.rgb * U.sunDir.w * 0.45, sunAmount * 0.5);
    // The air around the viewer is shaded too (forest, canyon, cave): scale the in-scattered light with the
    // measured scene brightness, otherwise eye adaptation turns the haze into a grey veil under a canopy.
    fogCol *= clamp(E.averageLum / 0.22, 0.08, 1.0);
    return mix(col, fogCol, clamp(f, 0.0, 1.0));
}

vec3 aces(vec3 x) {
    const float a = 2.51, b = 0.03, c = 2.43, d = 0.59, e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

