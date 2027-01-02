// Shared declarations for the voxel ray marcher. Must match render/Renderer.hpp and render/GpuWorld.hpp.

struct LevelUniform {
    ivec4 gridMinRel; // xyz: min chunk relative to render origin (level chunks), w: committed (0/1)
    ivec4 slotOffset; // xyz: toroidal slot of the box's min chunk (gridMin mod grid), w: top of content (chunk y,
                      //    relative to the render origin; only air at and above it)
};

const int FAR_RINGS = 5; // must match FarField::RINGS

layout(std140, set = 0, binding = 1) uniform Frame {
    vec4 camPos;     // xyz relative to render origin (level-0 voxels), w: voxel size (m)
    vec4 camForward; // w: tan(fovY/2)
    vec4 camRight;   // w: aspect
    vec4 camUp;      // w: time
    vec4 sunDir;     // xyz: main light (sun, or the moon at night), w: intensity
    vec4 sunColor;   // rgb: main light color (after the atmosphere), w: ambient strength
    vec4 lensWater;  // water on the lens after surfacing (wetlens.glsl, D-R38): x: s since the eye came out (< 0: dry), y: how much 0..1, z: seed, w: wet from rain and spray 0..1 (D-R39)
    vec4 skyHorizon; // rgb: unused, w: exposure
    ivec4 grid;      // xyz: chunks per level, w: levels
    ivec4 origin;    // xyz: render origin (level-0 voxels, low 32 bits), w: frame
    uvec4 flags;     // x: features, y: debug view, zw: size
    vec4 cursor;     // xyz: brush center (relative), w: radius
    vec4 lantern;    // rgb, w: range (voxels)
    vec4 prevCamPos;  // xyz: previous frame's camera relative to the current render origin, w: 0 = no history, else
                      // how many frames of light may be averaged at most (1 = the old light is worthless, D-R22)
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
    vec4 lights;         // x: emissive lights in the light buffer (trace.glsl, D-R2), y: weight threshold (x E.averageLum),
                         //    z: 1 = also sampled at the bounce point (D-R9), w: unused
    vec4 instances;      // x: dynamic voxel instances in the instance buffer (instances.glsl, D-R3), y: groups
    vec4 sway;           // plants in the wind (trace.glsl, D-R4): x: strength (0 = off), y: range (level-0 voxels),
                         //    z: lean, w: flutter (m of bend per m/s of wind and m^2 of height above the plant's base)
    vec4 swayTime;       // x: animation time of the plants (s), y: in the last frame
    vec4 snowRelief;     // snow height field (snow.glsl, D-R6): x: snow material, y: 1 = on, z: fade width (columns),
                         //    w: shadow range of the relief (level-0 units, D-R7)
    vec4 waterFx;        // water in motion (waterfx.glsl, D-R10): x: fall speed (m/s), y: foam rate (1/s), z: mist
                         //    density (1/m), w: waterfalls listed
    vec4 falls[8];       // xyz: lip (relative level-0 units), w: drop (level-0 units)
    vec4 fallDirs[8];    // xy: flow direction, z: width (level-0 units)
    vec4 season;         // x: year phase (0 = midwinter), y: materials in the season buffer (D-R11),
                         //    z: 1 = deciduous leaves are thinned out (D-R12), w: 1 = deciduous materials take their
                         //    phase from the phenology per altitude (D-R13)
    vec4 litter;         // leaf litter (D-R15): x: strength (0 = off), y: canopy map texel (m), z: leaf size (m),
                         //    w: litter depth (m) for full cover
    vec4 grass;          // thin blades (D-R17): x: range (level-0 units, 0 = off), y: share of light rays a grass voxel
                         //    lets through, zw: drift of the wave pattern since the last frame (m)
    vec4 grassDrift;     // drift of its broad (xy) and small (zw) waves relative to the render origin (m, wrapped)
    vec4 trees;          // swaying trees (D-R18): xy: corner of the tree map (level-0 units, x/z), z: its texel (level-0
                         //    units, 0 = off), w: highest tree top (relative)
    vec4 treeFlutter;    // xy: render origin mod 64 m (m), z: flutter of the foliage (level-0 units)
    vec4 water;          // water as a medium (D-R19): x: surface above the camera (relative), y: 1 = camera under water, 0.5 = close to
                         // the surface: per pixel (divingAt),
                         //    z: daylight reaching the water here (0 in caves), w: shafts of light (0 = off)
    vec4 waterAbsorb;    // light absorbed per meter; w: strength of the caustics (D-R20)
    vec4 waterScatter;   // light scattered per meter; w: share of cells with a drifting speck (D-R20)
    vec4 bubbleInfo;     // D-R23: x: columns of bubbles listed, y: MAT_FREEZES / MAT_FLOWS flags of the water above the
                         //    camera, z: share of the daylight that comes through its ice and snow (1 = open water),
                         //    w: glimmer of the water in caves (D-H14)
    vec4 bubbles[48];    // 3 per column (bubbles.glsl): xyz foot (relative), w height to the surface (m) | first and last
                         //    emission (s), bubbles per second and lane, spread (m) | radius (m), rise (m/s), seed, kind (0 steady, 1 chains, 2 white water, 3 gas + share of its white skin)
    vec4 portalInfo;     // active portal (D-R24): x: 0 = none, 1 = only a veil of light, 2 = view of its target, 3 = the same in a cave, y: how far it is
                         //    open 0..1, z: 1 = round arch on top, w: strength of the warp while travelling 0..1
    vec4 portalPos;      // xyz: middle of the opening (relative), w: cold air coming through 0..1 (D-R25)
    vec4 portalAxis;     // xy: horizontal direction (x/z) its front faces, zw: half width and height (level-0 units)
    vec4 portalMap;      // xy: cos, sin of the turn into the target's directions, z: middle of the opening above the ground
                         //    there (m), w: snow line above that ground (m)
    vec4 portalGrid;     // corners of the fine (xy) and coarse (zw) height field relative to the target (m)
    ivec4 portalOrigin;  // place behind the portal as voxels (PortalScene, D-R26): xyz: its origin (low 32 bits, level-0
                         // voxels), w: its first slot in the grid buffer (0 = none)
    ivec4 portalBox[6];  // xyz: min chunk of its box per level, relative to that origin
    vec4 portalPlace;    // xyz: ground at the target portal relative to that origin (level-0 voxels)
    vec4 chasm;          // chasm near the camera (chasm.glsl, D-H11): xyz: centre of its rim relative to the camera (m),
                         // w: radius (m, 0 = none)
    vec4 chasmAir;       // x: density of the wisps in it (1/m), y: its depth (m)
    vec4 farInfo;        // land beyond the voxels (farfield.glsl, D-R27): x: 1 = drawn, y: its highest point (m above world zero),
                         // z: strength of the land's mirror image in open water (D-R28, 0 = only the sky), w: 1 = its mountains shade the voxels (D-R30)
    vec4 farRings[FAR_RINGS]; // xy: corner of the ring relative to the render origin (m), z: spacing of its samples (m), w: 1 = there
    vec4 waveInfo;       // wind on open water (D-W40, waves.glsl): xy: point (0, 0) of the fetch map relative to the render origin (m), z: points per m, w: strength (0 = calm)
    vec4 waveLook;       // x: strength of the foam, yz: wind of the first and of the most whitecaps (m/s)
    uvec4 waveFetch[256]; // 64 x 64 points, one byte each (Waves::packed)
    vec4 seaIce;         // ice on the sea (D-W45, seaice.glsl): x: thickness (m) at the render origin (< 0: none yet), yz: change per m, w: carries from (m)
    vec4 seaIceOpen;     // x: open water between the floes 0..1 there, yz: change per m, w: size of the largest floes (voxels)
    vec4 seaIceLook;     // x: sea level (m), y: 1 = any ice in sight, z: melt ponds 0..1, w: slack (m), far voxels are coarse and the tide is not
    vec4 avalancheInfo;     // avalanche (D-W50, avalanche.glsl): x: nodes of its path (0 = none), y: s since the slide began (< 0: only cracked), z: how much of its track is left 0..1, w: m the front has come
    vec4 avalancheLook;     // x: s in which the powder thins out, y: density of the cloud (0 = none), z: length of the path (m), w: s from the crack to the slide
    vec4 avalancheMarkBox;  // xz corners around the track (m from the render origin)
    vec4 avalancheBoxMin;   // xyz: corner around the cloud (m from the render origin), w: first node with a cloud
    vec4 avalancheBoxMax;   // likewise, w: last node
    vec4 avalancheNodes[32];  // xyz: ground (m from the render origin), w: half the width (m)
    vec4 avalancheRun[32];    // x: m from the start, y: s after the slide began, z: m/s, w of the first: m of snow heaped up at the end
    vec4 treeSnow;       // snow on branches (D-W49, treesnow.glsl): x: load 0..1, y: load above the snow line, z: share of the places that let go of some in calm air, w: more in gusts
    vec4 snowDrifts;     // snowdrifts (D-W48, snowdrifts.glsl): xy: wind that carried the snow (x, z), length 0..1, z: 1 = the map is in use
    vec4 shaft;          // blue hole near the camera (water.glsl, D-R34): xz: its middle, y: its rim (relative level-0 units), w: radius (m, 0 = none)
    vec4 shaftLook;      // x: how much its walls take of the daylight 0..1, yzw: glow around bright spots (bloom.comp, D-R37): strength, threshold, share handed on to the next wider level
    ivec4 glowMin;       // light in the air of caves (D-H39, caveair.glsl): xyz: lowest cell of its window (absolute)
    ivec4 glowPrev;      // the same in the last frame, w: 1 = there was one
    vec4 glowInfo;     // x: edge of a cell (voxels, 0 = off), y: share walls throw back, z: loss per cell, w: strength
    vec4 caveAir;      // rgb: tint of the haze in the cave, w: its density (1/m)
    vec4 caveAirLook;  // x: share in banks, y: their drift (m), z: their size (m), w: limit of the light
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
layout(std430, set = 0, binding = 20) readonly buffer OccupancyBuffer { uvec2 brickOcc[]; };
// Per BRICK_SWAY brick: cells with plant voxels that can bend in the wind (D-R4, same bit layout).
layout(std430, set = 0, binding = 25) readonly buffer SwayOccupancyBuffer { uvec2 brickSwayOcc[]; };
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
// Dense brick entries in the record buffer: brick index + 1 in the low 30 bits, BRICK_SWAY if the brick holds plants
// that bend in the wind (D-R4).
const uint BRICK_SWAY = 0x40000000u;
const uint BRICK_INDEX = 0x3FFFFFFFu;
// In BRICK_SWAY bricks a voxel word is material (low 12 bits) | swaying voxels directly below it (top 4 bits).
const uint SWAY_MATERIAL = 0xFFFu;
const uint SLOT_MISSING = 0x7FFFFFFFu; // content without GPU memory yet: use the next coarser level there
const uint MAT_SOLID = 1u;
const uint MAT_LIQUID = 2u;
const uint MAT_PLANT = 4u;
const uint MAT_EMISSIVE = 8u;
const uint MAT_FALL = 16u; // falling water, streaks run down (D-R10)
const uint MAT_FOAM = 32u; // churning foam, flickers (D-R10)
const uint MAT_BLADES = 128u;   // plant voxels drawn as thin blades near the camera (D-R17)
const uint MAT_DECIDUOUS = 64u; // leaves that drop in autumn (D-R12)
const uint MAT_FREEZES = 256u; // still water: a sheet of ice in frost (D-W25)
const uint MAT_FLOWS = 512u; // flowing water: freezes later and thinner (D-W25)
const uint MAT_ICICLE = 1024u; // place where an icicle hangs in frost, otherwise air (icicles.glsl, D-W26)
const uint MAT_FOLIAGE = 4096u; // leaves and needles of crowns: water drips through them (D-W39)
const uint MAT_BARK = 8192u;    // trunks and branches: snow stays on them (D-W49)
const uint MAT_CLOSES = 16384u; // blossoms that close at night and before rain (D-W53)
const uint MAT_CLEAR = 32768u;  // clear ice: solid, but rays pass like through water (D-H34)
const uint MAT_MOLTEN = 2048u; // lava: drifting crust over a glowing melt, with MAT_FALL a lava fall (lava.glsl, D-H10)

const float GPOS_INSTANCE = -3.0;

const uint FEATURE_SHADOWS = 1u;
const uint FEATURE_AO = 2u;
const uint FEATURE_SKY_OCCLUSION = 4u;
const uint FEATURE_LANTERN = 8u;
const uint FEATURE_WATER = 16u;
const uint FEATURE_TEMPORAL = 32u;
const uint FEATURE_AUTO_EXPOSURE = 64u;
const uint FEATURE_WEATHER = 128u; // wet / snowy surfaces and precipitation particles (weather.glsl)

// Lighting G-buffer shared by raymarch.comp (writes), temporal.comp and composite.comp.
// gPos: xyz hit position relative to the render origin (level-0 voxels), w: surface code (normal index + 6 * level)
//       or -1 when the pixel has no accumulated lighting (sky, debug views), or GPOS_INSTANCE for dynamic voxel
//       instances: then xyz is the point's position in the previous frame (TAA reprojection), no light history.
// gAlbedo: rgb factor applied to the accumulated light, w: fog distance (level-0 voxels) or -1 for no fog.
// gDirect: radiance that is not accumulated (sky, emission, lantern, water reflection); a: caustics (packCaustics).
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
    float litShare;   // share of the view lit by light other than the lantern (sun, sky, glowing voxels), smoothed;
                      // read back by the game to let the eye adapt further in lit caves (D-R16)
    float pad1;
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
// Thin grass blades (D-R17) carry the code of an upward level-0 face plus 0.5. Their light is averaged over the tuft
// (within SURFACE_GRASS_REACH voxels) instead of one plane: blades are pixels wide and move.
const float SURFACE_GRASS = 2.5;
const float SURFACE_GRASS_REACH = 2.5;
bool isGrassSurface(vec4 p) { return p.w == SURFACE_GRASS; }
bool sameSurface(vec4 a, vec4 b) {
    if (isGrassSurface(a) != isGrassSurface(b)) return false;
    if (isGrassSurface(a)) {
        vec3 d = a.xyz - b.xyz;
        return dot(d, d) <= SURFACE_GRASS_REACH * SURFACE_GRASS_REACH;
    }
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
// Glowing liquids (lava) are opaque for rendering: rays stop at them like at a solid, and they shade and light like
// one (emission, light sampling). Only clear liquids (water) are seen through, mirror the sky and are skipped by
// shadow and bounce rays.
uint opticalFlags(uint m) {
    uint f = materialFlags(m);
    return (f & MAT_EMISSIVE) != 0u ? f & ~MAT_LIQUID : f;
}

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

// Season data per material (D-R11, D-R12): 4 color keys (rgb, phase; phase < 0 = unused) and the foliage window
// (leaf-out start/end, leaf fall start/end as year phases; x < 0 = keeps its leaves), then the dry color of grass
// (rgb, w > 0 = follows the brown grass of the phenology, D-R14), then the blossom (D-W37, seasoncolor.glsl). Layout: GpuSeason in engine/world/Materials.hpp.
const uint SEASON_STRIDE = 7u;
layout(std430, set = 0, binding = 31) readonly buffer SeasonBuffer { vec4 seasonKeys[]; };

uint hash3i(ivec3 p);
uint voxelAtRaw(int level, ivec3 v);
float valueNoise2(vec2 p);
void phenologyAt(float altitudeM, float spread, out vec4 plants, out vec4 ground);

// Year phase a deciduous material sees at a place (D-R13). With U.season.w the state of the vegetation comes from
// the phenology per altitude (D-W17): leaf-out, autumn color and leaf fall are mapped onto the phase scale of the
// curves (leaf-out 0.27..0.42, color 0.64..0.80, leaf fall 0.80..0.93), so the per-species curves and foliage
// windows keep their meaning (birch leafs out before oak) while place and weather set the timing. The spread per tree
// is smooth noise over ~9 m, so a crown turns as a whole and neighbors on different days. Without U.season.w (fixed
// phase in scripts, renderer.season) the global phase U.season.x applies.
float seasonPhaseAt(vec3 worldM) {
    if (U.season.w <= 0.0) return U.season.x;
    float spread = valueNoise2(worldM.xz * (1.0 / 9.0) + 31.7);
    vec4 plants, ground;
    phenologyAt(worldM.y, spread, plants, ground);
    if (U.season.x < 0.5) return 0.27 + 0.15 * ground.z; // first half: leaf-out (before it: bare, curves' spring)
    float fall = clamp(1.0 - plants.x / max(ground.z, 1e-3), 0.0, 1.0);
    return min(0.64 + 0.16 * plants.y + 0.13 * fall, 0.93);
}

// Share of a deciduous material's leaves present at year phase p (D-R12).
float foliageAmount(uint m, float p) {
    if (float(m) >= U.season.y) return 1.0;
    vec4 w = seasonKeys[m * SEASON_STRIDE + 4u];
    if (w.x < 0.0) return 1.0;
    float grow = w.y > w.x ? clamp((p - w.x) / (w.y - w.x), 0.0, 1.0) : step(w.x, p);
    float fall = w.w > w.z ? clamp((p - w.z) / (w.w - w.z), 0.0, 1.0) : step(w.z, p);
    return grow * (1.0 - fall);
}

// Leaf fall (D-R12): a deciduous leaf voxel counts as air when its hash lies above the foliage share. The hash mixes
// 0.4-m blocks (twigs lose their leaves together) with single voxels and uses world-sized cells, so all levels thin
// out alike. Only ever removes voxels: occupancy masks and uniform cells stay conservative.
// Coarse levels keep a share of the crown as a twig haze: their mip voxels mostly took the leaves' material where thin
// branches ran through the crown, so without it bare trees in the distance would fall apart into floating bark
// cubes. The kept voxels turn twig-colored (materialAlbedo).
float twigShare(int level) { return level < 2 ? 0.0 : min(0.05 * float(level - 1), 0.15); }
bool leafBare(uint m, int level, ivec3 v) {
    if (m != 0u && (uint(materials[m].params.y) & MAT_ICICLE) != 0u) return true; // drawn by icicleHit (D-W26)
#ifdef LEAVES_ALWAYS
    return false; // canopy map (D-R15): the crowns as stored, also while bare
#endif
    if (U.season.z <= 0.0 || m == 0u || (uint(materials[m].params.y) & MAT_DECIDUOUS) == 0u) return false;
    ivec3 a = v + U.origin.xyz / (1 << level);  // absolute voxel of this level
    ivec3 blk = (a << level) >> 2;              // its 0.4-m block (level-0 units)
    float hb = float(hash3i(blk ^ ivec3(0x5bd1e995)) & 0xFFFFu) / 65536.0;
    float hv = float(hash3i(a * 3 + level) & 0xFFFFu) / 65536.0;
    vec3 worldM = (vec3(a << level) + 0.5 * float(1 << level)) * U.camPos.w;
    return mix(hb, hv, 0.3) >= max(foliageAmount(m, seasonPhaseAt(worldM)), twigShare(level));
}

// Material at a level-relative voxel coordinate (0 if outside or empty; bare deciduous leaves count as empty).
uint voxelAt(int level, ivec3 v) {
    uint m = voxelAtRaw(level, v);
    return leafBare(m, level, v) ? 0u : m;
}

// Material at a level-relative voxel coordinate as stored (0 if outside or empty).
uint voxelAtRaw(int level, ivec3 v) {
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
    uint raw = brickVoxel((be & BRICK_INDEX) - 1u, local & 7);
    return (be & BRICK_SWAY) != 0u ? raw & SWAY_MATERIAL : raw;
}
// Raw voxel word at level 0 for the wind sway (D-R4): x material, y swaying voxels below it (0 outside sway bricks).
uvec2 voxelSwayAt(ivec3 v) {
    ivec3 c = v >> 5;
    if (!chunkInLevel(0, c)) return uvec2(0u);
    uint sv = slotValue(0, c);
    if (sv == 0u || sv == SLOT_MISSING) return uvec2(0u);
    if ((sv & SLOT_UNIFORM) != 0u) return uvec2(sv & 0xFFFFu, 0u);
    ivec3 local = v & 31;
    ivec3 b = local >> 3;
    uint be = records[(sv - 1u) * 64u + uint(b.x + b.y * 4 + b.z * 16)];
    if (be == 0u) return uvec2(0u);
    if ((be & SLOT_UNIFORM) != 0u) return uvec2(be & 0xFFFFu, 0u);
    uint raw = brickVoxel((be & BRICK_INDEX) - 1u, local & 7);
    return (be & BRICK_SWAY) != 0u ? uvec2(raw & SWAY_MATERIAL, raw >> 12) : uvec2(raw, 0u);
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

#include "atmosphere.glsl"

vec3 aces(vec3 x) {
    const float a = 2.51, b = 0.03, c = 2.43, d = 0.59, e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

#include "weather.glsl"

