// Ray traversal, materials and light sampling shared by raymarch.comp and indirect.comp.
// Needs common.glsl. The including shader sets gPixel (random sequence per pixel) before sampling.

const int MAX_STEPS = 768;

struct Hit {
    bool hit;
    float t;      // level-0 units along the ray
    int level;
    ivec3 voxel;  // level-relative voxel coords
    ivec3 normal;
    uint mat;
    int steps;
};

// Ray vs axis aligned box. Returns (tNear, tFar); entry and exit axes in `axisIn`/`axisOut`.
vec2 rayBox(vec3 ro, vec3 invDir, vec3 lo, vec3 hi, out int axisIn, out int axisOut) {
    vec3 t0 = (lo - ro) * invDir;
    vec3 t1 = (hi - ro) * invDir;
    vec3 tmin = min(t0, t1), tmax = max(t0, t1);
    float tn = max(max(tmin.x, tmin.y), tmin.z);
    float tf = min(min(tmax.x, tmax.y), tmax.z);
    axisIn = tmin.x >= tmin.y && tmin.x >= tmin.z ? 0 : (tmin.y >= tmin.z ? 1 : 2);
    axisOut = tmax.x <= tmax.y && tmax.x <= tmax.z ? 0 : (tmax.y <= tmax.z ? 1 : 2);
    return vec2(tn, tf);
}

// Face normal for a ray that starts inside a solid voxel: the face most directly facing the ray.
ivec3 startNormal(vec3 rd) {
    vec3 a = abs(rd);
    ivec3 n = ivec3(0);
    int k = a.x > a.y ? (a.x > a.z ? 0 : 2) : (a.y > a.z ? 1 : 2);
    n[k] = rd[k] > 0.0 ? -1 : 1;
    return n;
}

// Air is always skipped; the material table is only read when a skip mask is set.
bool skipMaterial(uint m, uint skipMask) { return m == 0u || (skipMask != 0u && (materialFlags(m) & skipMask) != 0u); }

// Distance along the ray to leave the axis-aligned cell [cellMin, cellMin + size).
float cellExit(vec3 ro, vec3 invDir, vec3 cellMin, float size, out int axis) {
    vec3 bound = cellMin + step(0.0, invDir) * size;
    vec3 t = (bound - ro) * invDir;
    axis = t.x < t.y ? (t.x < t.z ? 0 : 2) : (t.y < t.z ? 1 : 2);
    return min(min(t.x, t.y), t.z);
}

// March one level. ro/t in level units.
// `crossAxis` is the axis whose cell boundary the ray sits on at tStart (-1 if none). Instead of nudging t
// by an epsilon (which is lost in float precision for grazing rays and stalls the march), the cell index on
// that axis is set explicitly to the cell beyond the boundary.
// Returns false with `tMissing` >= 0 when the ray enters a chunk without GPU data (SLOT_MISSING): the caller
// continues from there in the next coarser level, whose box contains this one.
bool marchLevel(int L, vec3 ro, vec3 rd, vec3 invDir, float tStart, float tEnd, int crossAxis, uint skipMask,
                inout Hit h, out float tMissing, out int missingAxis) {
    tMissing = -1.0;
    missingAxis = -1;
    float t = tStart;
    ivec3 sgn = ivec3(sign(rd));
    ivec3 normal = ivec3(0);
    if (crossAxis >= 0) normal[crossAxis] = -sgn[crossAxis];
    int axis = crossAxis;
    // Chunk slot and brick entry are reloaded only when the ray enters another chunk or brick; inside a dense brick a
    // step then costs one brick word (plus the material flags when a skip mask is set).
    ivec3 curChunk = ivec3(-2147483647);
    ivec3 curBrick = ivec3(-2147483647);
    uint sv = 0u, be = 0u;
    uvec2 occ = uvec2(0u);
    // After a single-voxel step the next voxel is known from the exit axis, so position, floor and the axis fix-up
    // are skipped (`next` valid). Larger skips (chunk, brick, 2^3 cell) recompute the voxel from the position.
    ivec3 next = ivec3(0);
    bool haveNext = false;
    for (int i = 0; i < MAX_STEPS; ++i) {
        if (t >= tEnd) return false;
        h.steps++;
        ivec3 v;
        if (haveNext) {
            v = next;
            haveNext = false;
        } else {
            vec3 p = ro + rd * t;
            v = ivec3(floor(p));
            if (axis >= 0) {
                int bnd = int(round(p[axis]));
                v[axis] = sgn[axis] > 0 ? bnd : bnd - 1;
            }
        }
        ivec3 c = v >> 5;
        if (c != curChunk) {
            if (!chunkInLevel(L, c)) return false;
            curChunk = c;
            curBrick = ivec3(-2147483647);
            sv = slotValue(L, c);
        }
        if (sv == SLOT_MISSING) {
            tMissing = t;
            missingAxis = axis;
            return false;
        }
        if (sv == 0u || ((sv & SLOT_UNIFORM) != 0u && skipMaterial(sv & 0xFFFFu, skipMask))) {
            t = max(t, cellExit(ro, invDir, vec3(c * 32), 32.0, axis));
            normal = ivec3(0); normal[axis] = -sgn[axis];
            continue;
        }
        if ((sv & SLOT_UNIFORM) != 0u) {
            h.hit = true; h.t = t; h.voxel = v; h.normal = normal; h.mat = sv & 0xFFFFu; h.level = L;
            if (normal == ivec3(0)) h.normal = startNormal(rd);
            return true;
        }
        ivec3 local = v & 31;
        ivec3 b = local >> 3;
        ivec3 bAbs = c * 4 + b;
        if (bAbs != curBrick) {
            curBrick = bAbs;
            be = records[(sv - 1u) * 64u + uint(b.x + b.y * 4 + b.z * 16)];
            if (be != 0u && (be & SLOT_UNIFORM) == 0u) occ = brickOccupancy(be - 1u);
        }
        if (be == 0u || ((be & SLOT_UNIFORM) != 0u && skipMaterial(be & 0xFFFFu, skipMask))) {
            t = max(t, cellExit(ro, invDir, vec3(c * 32 + b * 8), 8.0, axis));
            normal = ivec3(0); normal[axis] = -sgn[axis];
            continue;
        }
        if ((be & SLOT_UNIFORM) == 0u && !cellOccupied(occ, local & 7)) {
            // Empty 2^3 cell inside a dense brick: skip it in one step.
            t = max(t, cellExit(ro, invDir, vec3(v & ~1), 2.0, axis));
            normal = ivec3(0); normal[axis] = -sgn[axis];
            continue;
        }
        uint m = (be & SLOT_UNIFORM) != 0u ? (be & 0xFFFFu) : brickVoxel(be - 1u, local & 7);
        if (skipMaterial(m, skipMask)) {
            float tExit = cellExit(ro, invDir, vec3(v), 1.0, axis);
            normal = ivec3(0); normal[axis] = -sgn[axis];
            if (tExit >= t) {
                t = tExit;
                next = v;
                next[axis] += sgn[axis];
                haveNext = true;
            }
            continue;
        }
        h.hit = true; h.t = t; h.voxel = v; h.normal = normal; h.mat = m; h.level = L;
        if (normal == ivec3(0)) h.normal = startNormal(rd); // ray started inside solid (level switch)
        return true;
    }
    return false;
}

// Trace through all levels starting at `startLevel`. ro, t in level-0 units.
// Distance along the ray (level-0 units) at which it leaves level L's region: an ellipsoid around the camera
// that always lies inside the level's box. Switching levels there instead of at the box faces keeps the seam at a
// constant distance that moves smoothly with the camera (the boxes re-center in 2-chunk jumps) and avoids box-face
// "walls" where coarse terrain is higher than fine terrain. Returns 1e30 when there is no limit.
// LOD regions apply to what is seen (primary rays) only. Shadow and indirect rays keep switching at the box
// faces and so use the finest data available: coarse levels are not conservative (cave noise sampled at a coarse
// step can open tunnels to the surface that do not exist in level 0), and light rays through them leaked sky
// light into caves.
bool gUseLodRegions = false;
float gLodJitter = 0.0; // per pixel and frame, 0..1: dithers the region border over a band (blended by TAA)

float lodRegionExit(vec3 ro, vec3 rd, int L) {
    if (!gUseLodRegions || U.lod.z < 0.5 || L >= U.grid.w - 1) return 1e30;
    float radius = U.lod.x * float(1 << L) * (1.0 - U.lod.w * gLodJitter);
    vec3 k = vec3(1.0, U.lod.y, 1.0);
    vec3 oc = (ro - U.camPos.xyz) * k;
    vec3 dc = rd * k;
    float a = dot(dc, dc), b = dot(oc, dc), c = dot(oc, oc) - radius * radius;
    float disc = b * b - a * c;
    if (disc < 0.0) return -1.0;
    return (-b + sqrt(disc)) / a;
}

Hit traceRay(vec3 ro, vec3 rd, float tMin, float tMax, int startLevel, uint skipMask) {
    Hit h;
    h.hit = false; h.t = tMax; h.level = 0; h.steps = 0; h.mat = 0u; h.voxel = ivec3(0); h.normal = ivec3(0, 1, 0);
    vec3 safeDir = rd;
    for (int a = 0; a < 3; ++a) if (abs(safeDir[a]) < 1e-7) safeDir[a] = 1e-7;
    vec3 invDir = 1.0 / safeDir;
    float t = tMin;
    int carryAxis = -1; // boundary axis of the finer level's box the ray left through
    for (int L = startLevel; L < U.grid.w; ++L) {
        if (U.levels[L].gridMinRel.w == 0) continue;
        float s = float(1 << L);
        vec3 roL = ro / s;
        vec3 lo = vec3(U.levels[L].gridMinRel.xyz * 32);
        vec3 hi = lo + vec3(U.grid.xyz * 32);
        int axisIn, axisOut;
        vec2 tb = rayBox(roL, invDir, lo, hi, axisIn, axisOut);
        float t0 = t / s;
        int cross = carryAxis;
        if (tb.x > t0) { t0 = tb.x; cross = axisIn; }
        float tRegion = lodRegionExit(ro, rd, L);
        float t1 = min(min(tb.y, tMax / s), tRegion / s);
        // Above the level's highest content row there is only air: an upward ray cannot hit anything there, so
        // marching stops at that height and the ray continues where it would have anyway (region or box exit).
        if (safeDir.y > 0.0) t1 = min(t1, (float(U.levels[L].slotOffset.w * 32) - roL.y) * invDir.y);
        if (t0 < t1) {
            float tMissing;
            int missingAxis;
            if (marchLevel(L, roL, safeDir, invDir, t0, t1, cross, skipMask, h, tMissing, missingAxis)) {
                h.t *= s;
                return h;
            }
            if (tMissing >= 0.0) {
                if (L == U.grid.w - 1) {
                    // No coarser level left: the content is unknown. Report an occluder without material
                    // (mat 0) so shadow and indirect rays do not leak sky light into caves; primary rays
                    // show the sky there.
                    h.hit = true; h.t = tMissing * s; h.mat = 0u; h.level = L;
                    h.voxel = ivec3(floor(roL + safeDir * tMissing)); h.normal = startNormal(safeDir);
                    return h;
                }
                // Chunk boundaries of this level are voxel boundaries of the coarser one, so the crossed axis
                // carries over exactly.
                t = tMissing * s;
                carryAxis = missingAxis;
                continue;
            }
        }
        if (tRegion < tb.y * s) {
            // Left the region inside the box: continue in the coarser level at the same point (not on a cell face).
            if (tRegion > t) { t = tRegion; carryAxis = -1; }
        } else if (tb.y * s > t) { t = tb.y * s; carryAxis = axisOut; }
        if (t >= tMax) break;
    }
    return h;
}

// ---------------------------------------------------------------------------------------
// Shading
// ---------------------------------------------------------------------------------------

float solidForAO(int L, ivec3 v) {
    uint m = voxelAt(L, v);
    return (m != 0u && (materialFlags(m) & MAT_LIQUID) == 0u) ? 1.0 : 0.0;
}

// Classic per-vertex voxel AO, bilinearly interpolated across the face.
float voxelAO(int L, ivec3 v, ivec3 n, vec3 hitPosL) {
    int a = n.x != 0 ? 0 : (n.y != 0 ? 1 : 2);
    ivec3 u = ivec3(0), w = ivec3(0);
    u[(a + 1) % 3] = 1;
    w[(a + 2) % 3] = 1;
    ivec3 f = v + n;
    float s1 = solidForAO(L, f + u), s2 = solidForAO(L, f - u), s3 = solidForAO(L, f + w), s4 = solidForAO(L, f - w);
    float c1 = solidForAO(L, f + u + w), c2 = solidForAO(L, f + u - w), c3 = solidForAO(L, f - u + w), c4 = solidForAO(L, f - u - w);
    // Corner occlusion (0..3).
    float o_pp = s1 + s3 + ((s1 * s3) > 0.5 ? 1.0 : c1);
    float o_pm = s1 + s4 + ((s1 * s4) > 0.5 ? 1.0 : c2);
    float o_mp = s2 + s3 + ((s2 * s3) > 0.5 ? 1.0 : c3);
    float o_mm = s2 + s4 + ((s2 * s4) > 0.5 ? 1.0 : c4);
    vec3 local = hitPosL - vec3(v);
    float fu = clamp(local[(a + 1) % 3], 0.0, 1.0);
    float fw = clamp(local[(a + 2) % 3], 0.0, 1.0);
    float occ = mix(mix(o_mm, o_pm, fu), mix(o_mp, o_pp, fu), fw);
    return 1.0 - occ * 0.2;
}

vec3 materialAlbedo(uint m, ivec3 absVoxel, vec3 worldMeters) {
    Material mat = materials[m];
    vec3 c = mat.color.rgb;
    c *= 1.0 + mat.color.w * (hashF(absVoxel) - 0.5) * 2.0;
    float tint = mat.params.z;
    if (tint > 0.0) {
        float n1 = valueNoise3(worldMeters * 0.12);
        float n2 = valueNoise3(worldMeters * 0.035 + 17.0);
        c *= 1.0 + tint * n1;
        c = mix(c, c * vec3(1.15, 1.05, 0.7), clamp(n2 * tint * 2.0, 0.0, 1.0));
    }
    return max(c, vec3(0.0));
}

// ---------------------------------------------------------------------------------------
// Sampling: every frame draws new random directions, temporal.comp averages them over frames.
// ---------------------------------------------------------------------------------------

ivec2 gPixel;

// Per-pixel random offset plus the R2 low-discrepancy sequence over frames: each pixel walks a
// well-spread set of 2D samples, so the temporal average converges faster than with white noise.
vec2 sample2(uint salt) {
    uint h = hash32(uint(gPixel.x) * 1973u ^ hash32(uint(gPixel.y) * 9277u ^ salt * 26699u));
    vec2 offset = vec2(float(h & 0xFFFFu), float(h >> 16)) / 65536.0;
    float frame = float(uint(U.origin.w) % 1024u);
    return fract(offset + frame * vec2(0.7548776662, 0.5698402910));
}

void basis(vec3 n, out vec3 t, out vec3 b) {
    t = normalize(abs(n.y) < 0.99 ? cross(n, vec3(0, 1, 0)) : cross(n, vec3(1, 0, 0)));
    b = cross(n, t);
}

// Cosine-weighted hemisphere direction around n (pdf = cos/pi, cancels against the Lambert BRDF).
vec3 cosineDir(vec3 n, vec2 u) {
    vec3 t, b;
    basis(n, t, b);
    float r = sqrt(u.x), phi = 6.2831853 * u.y;
    return normalize(t * (r * cos(phi)) + b * (r * sin(phi)) + n * sqrt(max(0.0, 1.0 - u.x)));
}

// Direction inside a cone of `radius` radians around d (soft sun shadows).
vec3 coneDir(vec3 d, vec2 u, float radius) {
    vec3 t, b;
    basis(d, t, b);
    float r = radius * sqrt(u.x), phi = 6.2831853 * u.y;
    return normalize(d + t * (r * cos(phi)) + b * (r * sin(phi)));
}

// Visibility of the main light: voxel shadow times the drifting cloud shadow (atmosphere.glsl).
float sunShadow(vec3 pos, int level, vec2 u) {
    float clouds = cloudShadow((pos + vec3(U.origin.xyz)) * U.camPos.w);
    if ((U.flags.x & FEATURE_SHADOWS) == 0u) return clouds;
    Hit sh = traceRay(pos, coneDir(U.sunDir.xyz, u, U.lighting.x), 0.0, 1e6, level, MAT_LIQUID);
    return sh.hit ? 0.0 : clouds;
}

// Radiance arriving along an indirect ray: sky, or the sunlit / emissive surface it hits (one bounce).
vec3 bounceRadiance(vec3 ro, vec3 dir, int level) {
    const float maxT = 1200.0; // 120 m at 10 cm voxels; beyond that the ray counts as open sky
    Hit g = traceRay(ro, dir, 0.0, maxT, level, MAT_LIQUID);
    if (!g.hit) return skyColor(dir, 0.0);
    if (g.mat == 0u) return vec3(0.0); // unknown content (no GPU memory): treat as dark occluder
    float s = float(1 << g.level);
    vec3 p = ro + dir * g.t;
    vec3 n = vec3(g.normal);
    ivec3 absVoxel = g.voxel + U.origin.xyz / (1 << g.level);
    vec3 worldM = (p + vec3(U.origin.xyz)) * U.camPos.w;
    vec3 albedo = materialAlbedo(g.mat, absVoxel, worldM);
    uint flags = materialFlags(g.mat);
    albedo = weatherAlbedo(albedo, surfaceWeather(worldM, n, flags, U.camPos.w * s), flags);
    float ndl = max(dot(n, U.sunDir.xyz), 0.0);
    vec3 sun = vec3(0.0);
    if (ndl > 0.0) sun = U.sunColor.rgb * U.sunDir.w * ndl * sunShadow(p + n * (0.02 * s), g.level, sample2(3u));
    return albedo * (sun + materials[g.mat].params.x);
}

