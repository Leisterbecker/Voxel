#ifndef PORTALSCENE_GLSL
#define PORTALSCENE_GLSL
// The place behind a portal as voxels (D-R26, engine/world/PortalScene): nested boxes of chunks in the buffers of the
// world, marched from fine to coarse like there, but without plants in the wind, thin blades and the like. Positions are
// relative to U.portalOrigin.

const int SCENE_FIRST = 0, SCENE_LEVELS = 6; // must match PortalScene
const ivec3 SCENE_GRID = ivec3(12, 8, 12);

struct SceneHit {
    bool hit;
    float t;      // level-0 units
    int box;      // 0 .. SCENE_LEVELS - 1
    ivec3 voxel;  // of that level
    ivec3 normal;
    uint mat;
};

uint sceneSlot(int box, ivec3 chunk) {
    ivec3 c = chunk - U.portalBox[box].xyz;
    if (any(lessThan(c, ivec3(0))) || any(greaterThanEqual(c, SCENE_GRID))) return SLOT_MISSING;
    return gridSlots[U.portalOrigin.w + box * SCENE_GRID.x * SCENE_GRID.y * SCENE_GRID.z + c.x + SCENE_GRID.x * (c.y + SCENE_GRID.y * c.z)];
}
uint sceneVoxel(int box, ivec3 v) {
    uint sv = sceneSlot(box, v >> 5);
    if (sv == 0u || sv == SLOT_MISSING) return 0u;
    if ((sv & SLOT_UNIFORM) != 0u) return sv & 0xFFFFu;
    ivec3 b = (v & 31) >> 3;
    uint be = records[(sv - 1u) * 64u + uint(b.x + b.y * 4 + b.z * 16)];
    if (be == 0u || (be & SLOT_UNIFORM) != 0u) return be & 0xFFFFu;
    return brickVoxel((be & BRICK_INDEX) - 1u, v & 7) & ((be & BRICK_SWAY) != 0u ? SWAY_MATERIAL : 0xFFFFu);
}

// Goes on in the next coarser box where a chunk is missing or the box ends. Without a hit t is where the voxels end.
SceneHit sceneTrace(vec3 ro, vec3 rd, float tMin, float tMax, int firstBox, uint skipMask, int steps) {
    SceneHit h;
    h.hit = false;
    h.t = tMin;
    h.box = firstBox;
    rd = mix(rd, vec3(1e-7), lessThan(abs(rd), vec3(1e-7)));
    vec3 inv = 1.0 / rd;
    ivec3 sgn = ivec3(sign(rd));
    int axis = -1; // whose cell face the ray sits on
    for (int box = firstBox; box < SCENE_LEVELS; ++box) {
        float s = float(1 << (SCENE_FIRST + box));
        vec3 o = ro / s;
        vec3 lo = vec3(U.portalBox[box].xyz * 32);
        int axIn, axOut;
        vec2 tb = rayBox(o, inv, lo, lo + vec3(SCENE_GRID * 32), axIn, axOut);
        float t = h.t / s, tEnd = min(tb.y, tMax / s);
        if (tb.x > t || t >= tEnd) continue; // starts outside of this box
        ivec3 normal = ivec3(0);
        if (axis >= 0) normal[axis] = -sgn[axis];
        for (; steps > 0 && t < tEnd; --steps) {
            vec3 p = o + rd * t;
            ivec3 v = ivec3(floor(p));
            if (axis >= 0) {
                int face = int(round(p[axis]));
                v[axis] = sgn[axis] > 0 ? face : face - 1;
            }
            uint sv = sceneSlot(box, v >> 5), m = sv;
            if (sv == SLOT_MISSING) break;
            float size = 32.0;
            if (sv != 0u && (sv & SLOT_UNIFORM) == 0u) {
                ivec3 b = (v & 31) >> 3;
                uint be = records[(sv - 1u) * 64u + uint(b.x + b.y * 4 + b.z * 16)];
                m = be;
                size = 8.0;
                if (be != 0u && (be & SLOT_UNIFORM) == 0u) {
                    uint brick = (be & BRICK_INDEX) - 1u;
                    m = 0u;
                    size = 2.0;
                    if (cellOccupied(brickOccupancy(brick), v & 7)) {
                        m = brickVoxel(brick, v & 7) & ((be & BRICK_SWAY) != 0u ? SWAY_MATERIAL : 0xFFFFu);
                        size = 1.0;
                    }
                }
            }
            m &= 0xFFFFu;
            if (!skipMaterial(m, skipMask)) {
                h.hit = true;
                h.t = t * s;
                h.box = box;
                h.voxel = v;
                h.normal = normal == ivec3(0) ? startNormal(rd) : normal;
                h.mat = m;
                return h;
            }
            vec3 cell = size == 1.0 ? vec3(v) : vec3(v & ~(int(size) - 1));
            t = max(t, cellExit(o, inv, cell, size, axis));
            normal = ivec3(0);
            normal[axis] = -sgn[axis];
        }
        h.t = max(h.t, t * s);
        if (h.t >= tMax || steps <= 0) break;
    }
    return h;
}

float sceneSolid(int box, ivec3 v) {
    uint m = sceneVoxel(box, v);
    return m != 0u && (opticalFlags(m) & MAT_LIQUID) == 0u ? 1.0 : 0.0;
}
// Ambient occlusion in the corners of a face, as voxelAO() in trace.glsl.
float sceneAO(SceneHit h, vec3 at) {
    int a = h.normal.x != 0 ? 0 : (h.normal.y != 0 ? 1 : 2), i = (a + 1) % 3, j = (a + 2) % 3;
    ivec3 u = ivec3(0), w = ivec3(0), f = h.voxel + h.normal;
    u[i] = 1;
    w[j] = 1;
    float s1 = sceneSolid(h.box, f + u), s2 = sceneSolid(h.box, f - u), s3 = sceneSolid(h.box, f + w), s4 = sceneSolid(h.box, f - w);
    float pp = s1 + s3 + (s1 * s3 > 0.5 ? 1.0 : sceneSolid(h.box, f + u + w)), pm = s1 + s4 + (s1 * s4 > 0.5 ? 1.0 : sceneSolid(h.box, f + u - w));
    float mp = s2 + s3 + (s2 * s3 > 0.5 ? 1.0 : sceneSolid(h.box, f - u + w)), mm = s2 + s4 + (s2 * s4 > 0.5 ? 1.0 : sceneSolid(h.box, f - u - w));
    vec2 q = clamp(vec2(at[i], at[j]) - vec2(h.voxel[i], h.voxel[j]), 0.0, 1.0);
    return 1.0 - 0.2 * mix(mix(mm, pm, q.x), mix(mp, pp, q.x), q.y);
}

// Light from a hit. `place`: ground at the portal, `cave`: no sky there.
vec3 sceneShade(SceneHit h, vec3 ro, vec3 rd, bool cave) {
    float s = float(1 << (SCENE_FIRST + h.box)), vs = U.camPos.w;
    vec3 p = ro + rd * h.t, n = vec3(h.normal);
    vec3 worldM = (p + vec3(U.portalOrigin.xyz)) * vs, rel = (p - U.portalPlace.xyz) * vs;
    vec3 albedo = materialAlbedo(h.mat, h.voxel + U.portalOrigin.xyz / (1 << (SCENE_FIRST + h.box)), worldM);
    if (!cave && n.y > 0.5) albedo = mix(albedo, vec3(0.75, 0.79, 0.85), smoothstep(-60.0, 120.0, rel.y - U.portalMap.w));
    float ao = sceneAO(h, p / s);
    vec3 light = vec3(0.0);
    vec3 from = p + n * (0.02 * s);
    if (!cave) {
        float ndl = max(dot(n, U.sunDir.xyz), 0.0) * (1.0 - 0.7 * A.clouds.x * A.clouds.y);
        if (ndl > 0.0 && !sceneTrace(from, U.sunDir.xyz, 0.0, 1e6, h.box, MAT_LIQUID, 96).hit) light += U.sunColor.rgb * U.sunDir.w * ndl;
        light += skyAmbient() * (0.6 + 0.4 * n.y) * ao * U.sunColor.w * U.lighting.y;
        light += U.sunColor.rgb * U.sunDir.w * max(U.sunDir.y, 0.0) * 0.12 * (1.0 - 0.5 * n.y) * ao; // light from the ground around
    } else light += vec3(0.006, 0.008, 0.012) * ao;
    // The portal itself shines out into the dark.
    vec3 to = vec3(0.0, U.portalMap.z, 0.0) - rel;
    float d2 = dot(to, to);
    light += vec3(0.30, 0.72, 1.0) * (cave ? 1.6 : 0.12) * (0.25 + 0.75 * max(dot(n, to) / sqrt(max(d2, 1e-3)), 0.0)) * ao / (1.0 + 0.35 * d2);
    return albedo * (light + materials[h.mat].params.x);
}
#endif
