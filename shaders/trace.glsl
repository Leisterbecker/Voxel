// Ray traversal, materials and light sampling shared by raymarch.comp and indirect.comp.
// Needs common.glsl. The including shader sets gPixel (random sequence per pixel) before sampling.

const int MAX_STEPS = 768;

ivec2 gPixel = ivec2(0);
float gLodJitter = 0.0;
bool gThinGrass = false; // light rays pass grass voxels at random (D-R17), set by the shading passes

// Light through foliage (D-R36): shadow and indirect rays pass a leaf voxel at random (gaps and translucent leaves) and take
// on its color. Set only while light is sampled that the light history averages. U.lights.w = strength (0 = off).
bool gLeafLight = false;
vec3 gLeafTint = vec3(1.0); // color the last ray took on its way through leaves

struct Hit {
    bool hit;
    float t;      // level-0 units along the ray
    int level;
    ivec3 voxel;  // level-relative voxel coords
    ivec3 normal;
    uint mat;
    int steps;
    ivec3 shift;  // plants bent by the wind (D-R4): hit voxel minus the voxel it comes from (level 0)
    float blade;  // thin grass blade (D-R17): height above its base (m), < 0 = ordinary voxel
    uint bladeId; // random bits of the blade
    vec2 bend;    // sideways offset of a sliding plant (D-R17, voxels): its light is taken at rest, where light rays see it
    vec2 motion;  // sideways motion of a bent plant since the last frame (voxels)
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
bool skipMaterial(uint m, uint skipMask) { return m == 0u || (skipMask != 0u && (opticalFlags(m) & skipMask) != 0u); }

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
// ---------------------------------------------------------------------------------------
// Plants in the wind (D-R4)
// ---------------------------------------------------------------------------------------
// Primary rays show plant voxels (materials with sway > 0) bent by the wind: every plant voxel moves sideways by a
// whole number of voxels that grows with the square of its height above the plant's base (the first non-plant
// voxel below) and with the local wind (windAt, weather.glsl), plus a slow flutter. A displayed voxel v shows the
// plant voxel q = v - shift whose own shift lands it on v; candidates are the voxels up to SWAY_MAX_SHIFT voxels
// upwind. Rigid voxels never move and hide plants bent into them. Only bricks flagged BRICK_SWAY pay for this.
const int SWAY_MAX_SHIFT = 2;
bool gSway = false;     // set by raymarch.comp around the primary ray
bool gSwayWindSet = false;
vec2 gSwayDir = vec2(1.0, 0.0);
float gSwaySpeed = 0.0; // m/s

float swayOf(uint m) { return m == 0u ? 0.0 : materials[m].params.w; }

// One wind sample per ray (the field varies over tens of meters), taken where the ray first meets swaying plants.
void swayWind(ivec3 v) {
    if (gSwayWindSet) return;
    vec3 w = windAt((vec3(v) + 0.5 + vec3(U.origin.xyz)) * U.camPos.w);
    gSwaySpeed = length(w.xz);
    gSwayDir = gSwaySpeed > 1e-3 ? w.xz / gSwaySpeed : vec2(1.0, 0.0);
    gSwayWindSet = true;
}

// Level-0 voxel, read directly from the current dense brick when it lies inside (most lookups), else via the grid.
ivec3 gSwayBrick;   // absolute brick coords (level 0) of gSwayBrickEntry
uint gSwayBrickEntry;
uvec2 swayLookup(ivec3 q) {
    if ((q >> 3) == gSwayBrick) {
        uint raw = brickVoxel((gSwayBrickEntry & BRICK_INDEX) - 1u, q & 7);
        return uvec2(raw & SWAY_MATERIAL, raw >> 12);
    }
    return voxelSwayAt(q);
}

// Occupancy of a brick's 4^3 cells (bit cx + 4 cy + 16 cz) moved by k cells along x or z, zero filled.
uvec2 cellShiftX(uvec2 m, int k) {
    if (k == 0) return m;
    if (abs(k) >= 4) return uvec2(0u);
    if (k > 0) return (m << uint(k)) & uvec2(((0xFu << uint(k)) & 0xFu) * 0x11111111u);
    return (m >> uint(-k)) & uvec2((0xFu >> uint(-k)) * 0x11111111u);
}
uvec2 cellShiftZ(uvec2 m, int k) {
    if (k == 0) return m;
    if (k == 1) return uvec2(m.x << 16, (m.y << 16) | (m.x >> 16));
    if (k == 2) return uvec2(0u, m.x);
    if (k == 3) return uvec2(0u, m.x << 16);
    if (k == -1) return uvec2((m.x >> 16) | (m.y << 16), m.y >> 16);
    if (k == -2) return uvec2(m.y, 0u);
    if (k == -3) return uvec2(m.y >> 16, 0u);
    return uvec2(0u);
}
// Occupancy of a level-0 brick if it holds swaying plants (other bricks do not move), else empty.
uvec2 swayBrickOcc(ivec3 bAbs) {
    ivec3 c = bAbs >> 2;
    if (!chunkInLevel(0, c)) return uvec2(0u);
    uint sv = slotValue(0, c);
    if (sv == 0u || sv == SLOT_MISSING || (sv & SLOT_UNIFORM) != 0u) return uvec2(0u);
    ivec3 b = bAbs & 3;
    uint be = records[(sv - 1u) * 64u + uint(b.x + b.y * 4 + b.z * 16)];
    if ((be & (SLOT_UNIFORM | BRICK_SWAY)) != BRICK_SWAY) return uvec2(0u);
    return brickSwayOcc[(be & BRICK_INDEX) - 1u];
}
// Cells of brick bAbs that may show something once plants bend: its own occupancy, plus the cells with voxels that
// can bend (GpuWorld: 2+ swaying voxels below them) of it and its neighbor bricks, moved by up to SWAY_MAX_SHIFT
// voxels: downwind only, or in every direction where bodies push plants aside (`anyDir`). Computed once per brick,
// so empty cells are skipped again.
uvec2 swayDilate(uvec2 occOwn, uint ownIndex, ivec3 bAbs, bool anyDir) {
    const int K = (SWAY_MAX_SHIFT + 1) / 2; // cells a voxel can move
    ivec2 sd = ivec2(sign(gSwayDir));
    ivec2 lo = anyDir ? ivec2(-1) : min(-sd, ivec2(0)), hi = anyDir ? ivec2(1) : max(-sd, ivec2(0));
    uvec2 res = occOwn; // what stays in place
    for (int ox = lo.x; ox <= hi.x; ++ox)
        for (int oz = lo.y; oz <= hi.y; ++oz) {
            uvec2 m = (ox == 0 && oz == 0) ? brickSwayOcc[ownIndex] : swayBrickOcc(bAbs + ivec3(ox, 0, oz));
            if (m == uvec2(0u)) continue;
            ivec2 kLo = anyDir ? ivec2(-K) : min(sd * K, ivec2(0)), kHi = anyDir ? ivec2(K) : max(sd * K, ivec2(0));
            for (int kx = kLo.x; kx <= kHi.x; ++kx)
                for (int kz = kLo.y; kz <= kHi.y; ++kz)
                    res |= cellShiftZ(cellShiftX(m, 4 * ox + kx), 4 * oz + kz);
        }
    return res;
}

// Bodies pushing plants aside (interaction map, D-W8). The map is read per voxel only in bricks where samples at
// the brick's corners and center show a push or trampling; elsewhere the wind alone bends the plants.
// A body pushes a plant's voxels aside by the map's push times (h / SWAY_PUSH_HEIGHT)^2, at most the full push: short
// grass gives way as much as tall grass, the base stays.
const float SWAY_PUSH_HEIGHT = 0.3; // m
bool gSwayPush = false;
vec3 swayWorldM(ivec3 v) { return (vec3(v) + 0.5 + vec3(U.origin.xyz)) * U.camPos.w; }
bool swayPushNear(ivec3 bAbs) {
    vec3 c = swayWorldM(bAbs * 8 + 3) + 0.05; // brick center (m)
    // Only near a body: its push reaches 1.6 x its radius, trampled trails spring back within seconds (10 m).
    bool near = false;
    for (int i = 0; i < int(A.interactionPrev.z) && !near; ++i) {
        vec2 d = c.xz - A.pushers[i].xz;
        near = dot(d, d) < 100.0;
    }
    if (!near) return false;
    float m = 0.0;
    for (int i = 0; i < 9; ++i) { // 3 x 3 samples reaching 0.2 m past the brick (pushes from next door)
        vec3 a = interactionAt(c + vec3(float(i % 3 - 1), 0.0, float(i / 3 - 1)) * 0.6);
        m = max(m, max(length(a.xy), a.z));
    }
    return m > 1e-3;
}

// Direction in which the plants at display voxel v bend (unit), and the push there (xy, m) and trampling (z).
struct SwayField {
    vec2 dir;
    vec3 push;
};
SwayField swayField(ivec3 v) {
    SwayField f;
    f.push = gSwayPush ? interactionAt(swayWorldM(v)) : vec3(0.0);
    vec2 d = gSwayDir * (gSwaySpeed * U.sway.x * U.sway.z * SWAY_PUSH_HEIGHT * SWAY_PUSH_HEIGHT) + f.push.xy;
    f.dir = dot(d, d) > 1e-8 ? normalize(d) : gSwayDir;
    return f;
}

// Whole-voxel shift of plant voxel q (material m, `below` swaying voxels under it) along f.dir, or (-99, -99) if the
// voxel is trampled flat (not shown).
ivec2 swayShiftOf(ivec3 q, uint m, uint below, SwayField f) {
    if (f.push.z > 0.0 && float(below) >= mix(16.0, 2.0, f.push.z)) return ivec2(-99); // trampled: only the base stays
    if (below < 2u) return ivec2(0); // the base stays (matches the mover cells of GpuWorld)
    float vs = U.camPos.w;
    float hm = (float(below) + 0.5) * vs; // height above the plant's base
    ivec3 a = q + U.origin.xyz;
    float phase = float(hash32(uint(a.x >> 2) * 73856093u ^ uint(a.z >> 2) * 19349663u) & 1023u) * 0.00614;
    float flutter = sin(U.swayTime.x * (1.7 + 0.08 * gSwaySpeed) + phase);
    float sw = swayOf(m);
    float wind = sw * U.sway.x * gSwaySpeed * max(U.sway.z + U.sway.w * flutter, 0.0) * dot(gSwayDir, f.dir) * hm * hm;
    float push = sw * dot(f.push.xy, f.dir) * min(hm * hm / (SWAY_PUSH_HEIGHT * SWAY_PUSH_HEIGHT), 1.0);
    float bend = wind + push; // meters along f.dir
    float cells = round(clamp(bend / vs, 0.0, float(SWAY_MAX_SHIFT)));
    return ivec2(round(f.dir * cells));
}

uint swayVoxel(ivec3 v, out ivec3 shift) {
    shift = ivec3(0);
    uvec2 w0 = swayLookup(v);
    float sw0 = swayOf(w0.x);
    if (w0.x != 0u && sw0 <= 0.0) return w0.x; // rigid content stays where it is
    swayWind(v);
    SwayField f = swayField(v);
    // Most plant voxels (the lower parts) stay in place: then this voxel shows itself.
    if (sw0 > 0.0 && swayShiftOf(v, w0.x, w0.y, f) == ivec2(0)) return w0.x;
    // Otherwise a plant voxel from upwind may have been bent onto this one (upper parts first).
    ivec2 prev = ivec2(0);
    for (int k = SWAY_MAX_SHIFT; k >= 1; --k) {
        ivec2 s2 = ivec2(round(f.dir * float(k)));
        if (s2 == prev || s2 == ivec2(0)) continue;
        prev = s2;
        ivec3 q = v - ivec3(s2.x, 0, s2.y);
        uvec2 wq = swayLookup(q);
        if (swayOf(wq.x) <= 0.0) continue;
        if (swayShiftOf(q, wq.x, wq.y, f) == s2) {
            shift = ivec3(s2.x, 0, s2.y);
            return wq.x;
        }
    }
    return 0u;
}

// ---------------------------------------------------------------------------------------
// Thin blades (D-R17)
// ---------------------------------------------------------------------------------------
// Near the camera (U.grass.x voxels) primary rays do not see grass voxels as 10-cm blocks: each voxel of a
// MAT_BLADES material holds BLADES thin square blades in slices of a quarter voxel. The slices of a blade slide
// sideways without steps, so it bends smoothly; tufts lean together because the bend comes from a pattern that travels
// with the wind. Other swaying plants (flowers, ferns) keep their voxel, but slide the same way.
const int BLADES = 5;
const int BLADE_SLICES = 4;
const float BLADE_PASS_FREE = 3.0;  // grass voxels a ray may pass between the blades before they close up ...
const float BLADE_PASS_WIDEN = 0.3; // ... by this much more width per voxel (deep in a meadow gaps are not seen)
float gBladePassed = 0.0;
const float BLADE_MAX_BEND = 1.95; // voxels; stays inside the cells swayDilate() marks

// Bend pattern at a plant (render-relative, m), about -1..1: broad waves carried by the wind, small ripples behind them.
// Plane waves whose wave vectors are multiples of 2 pi / 64 m (GRASS_WAVE_PERIOD in Renderer.cpp).
float grassWave(vec2 p, vec2 broad, vec2 small) {
    const float K = 0.0981747704;
    vec2 a = (p - broad) * K, b = (p - small) * K;
    return 0.42 * sin(dot(a, vec2(13.0, 5.0))) + 0.33 * sin(dot(a, vec2(-7.0, 17.0)) + 1.7) +
           0.17 * sin(dot(b, vec2(29.0, -11.0)) + 0.6) + 0.13 * sin(dot(b, vec2(19.0, 43.0)) + 4.1);
}

// Sideways offset (voxels) of a plant slice at height hm (m) over its base.
vec2 grassBend(float sw, float hm, float wave, vec3 push) {
    float vs = U.camPos.w;
    float x = sw * U.sway.x * gSwaySpeed * max(U.sway.z + 1.6 * U.sway.w * wave, 0.0) * hm * sqrt(hm) / vs;
    vec2 o = gSwayDir * x + sw * push.xy * min(hm * hm / (SWAY_PUSH_HEIGHT * SWAY_PUSH_HEIGHT), 1.0) / vs;
    float l = length(o);
    return l > 1e-4 ? o * (BLADE_MAX_BEND * (1.0 - exp(-l / BLADE_MAX_BEND)) / l) : vec2(0.0);
}

// First thin blade or sliding plant voxel in the displayed voxel v between tEnter and tExit.
bool bladeVoxel(ivec3 v, vec3 ro, vec3 rd, vec3 invDir, float tEnter, float tExit, ivec3 entryNormal, inout Hit h) {
    swayWind(v);
    float best = 1e30, vs = U.camPos.w;
    // Which columns can reach the ray's stretch inside v: measured along the wind (a) and across it (c), the ray covers an
    // interval, a column its own width plus, along the wind, its bend.
    float halfWidth = 0.5 * (abs(gSwayDir.x) + abs(gSwayDir.y));
    vec2 e0 = ro.xz + rd.xz * tEnter - vec2(v.xz) - 0.5, e1 = ro.xz + rd.xz * tExit - vec2(v.xz) - 0.5;
    vec2 a01 = vec2(dot(e0, gSwayDir), dot(e1, gSwayDir));
    vec2 c01 = vec2(e0.x * gSwayDir.y - e0.y * gSwayDir.x, e1.x * gSwayDir.y - e1.y * gSwayDir.x);
    float aMin = min(a01.x, a01.y) - halfWidth, aMax = max(a01.x, a01.y) + halfWidth;
    float cMin = min(c01.x, c01.y) - halfWidth, cMax = max(c01.x, c01.y) + halfWidth;
    float y0 = ro.y + rd.y * tEnter - float(v.y), y1 = ro.y + rd.y * tExit - float(v.y);
    int k0 = clamp(int(floor(min(y0, y1) * float(BLADE_SLICES))), 0, BLADE_SLICES - 1);
    int k1 = clamp(int(floor(max(y0, y1) * float(BLADE_SLICES))), 0, BLADE_SLICES - 1);
    // Far blades are thinner than a pixel: fewer, wider ones cover the same (dithered over a band).
    bool farBlades = tEnter > U.grass.x * (0.45 + 0.15 * gLodJitter);
    int count = farBlades ? BLADES - 2 : BLADES;
    float widen = (farBlades ? 1.5 : 1.0) * (1.0 + BLADE_PASS_WIDEN * max(gBladePassed - BLADE_PASS_FREE, 0.0));
    bool passed = false;
    float hitSway = 0.0, hitHeight = 0.0, hitWave = 0.0;
    vec3 hitPush = vec3(0.0);
    ivec3 hitPlant = v;
    // Collect them first (bit sx + 2 + 5 (sz + 2)) and then loop over the few that are left: rays run in groups, so a
    // skipped loop step still costs time while a neighbor needs it.
    uint todo = 0u;
    ivec2 sd = ivec2(sign(gSwayDir));
    if (gSwayPush) {
        todo = 0x1FFFFFFu; // pushed in any direction
    } else {
        for (int i = 0; i < 9; ++i) {
            ivec2 s = -sd * ivec2(i % 3, i / 3);
            float c = float(s.x) * gSwayDir.y - float(s.y) * gSwayDir.x, a = dot(vec2(s), gSwayDir);
            if (c >= cMin && c <= cMax && a <= aMax && aMin - a <= BLADE_MAX_BEND) todo |= 1u << uint(s.x + 2 + 5 * (s.y + 2));
        }
    }
    while (todo != 0u) {
            int bit = findLSB(todo);
            todo &= todo - 1u;
            int sx = bit % 5 - 2, sz = bit / 5 - 2;
            float need = gSwayPush ? 0.0 : aMin - (float(sx) * gSwayDir.x + float(sz) * gSwayDir.y); // bend it takes at least
            ivec3 q = v + ivec3(sx, 0, sz);
            uvec2 w = swayLookup(q);
            float sw = swayOf(w.x);
            if (sw <= 0.0 || (w.y < 2u && (sx != 0 || sz != 0))) continue;
            if (need > 0.0) { // largest bend the wind can give this height
                float hTop = (float(w.y) + 1.0) * vs;
                if (sw * U.sway.x * gSwaySpeed * (U.sway.z + 1.7 * U.sway.w) * hTop * sqrt(hTop) < need * vs) continue;
            }
            vec3 push = gSwayPush ? interactionAt(swayWorldM(q)) : vec3(0.0);
            if (push.z > 0.0 && float(w.y) >= mix(16.0, 2.0, push.z)) continue; // trampled
            float wave = grassWave((vec2(q.xz) + 0.5) * vs, U.grassDrift.xy, U.grassDrift.zw);
            bool thin = (materialFlags(w.x) & MAT_BLADES) != 0u, top = false, known = false;
            uint seed = 0u;
            for (int k = k0; k <= k1; ++k) {
                // Voxels over the base; plants that keep their voxel (flowers, ferns) slide as a whole.
                float hv = float(w.y) + (thin ? (float(k) + 0.5) / float(BLADE_SLICES) : 0.5);
                float yLo = float(v.y) + float(k) / float(BLADE_SLICES), yHi = yLo + 1.0 / float(BLADE_SLICES);
                vec2 base = vec2(q.xz) + grassBend(sw, hv * vs, wave, push);
                int ax, ex;
                vec2 t = rayBox(ro, invDir, vec3(base.x, yLo, base.y), vec3(base.x + 1.0, yHi, base.y + 1.0), ax, ex);
                if (t.x > t.y || t.y <= tEnter || t.x >= min(tExit, best)) continue; // the whole column slice
                if (!known) {
                    known = true;
                    passed = passed || thin;
                    top = thin && swayOf(swayLookup(q + ivec3(0, 1, 0)).x) <= 0.0;
                    ivec3 a = q + U.origin.xyz;
                    seed = hash32(uint(a.x) * 73856093u ^ hash32(uint(a.z) * 19349663u));
                }
                for (int i = 0; i < (thin ? count : 1); ++i) {
                    uint id = 0u;
                    if (thin) {
                        id = hash32(seed + uint(i) * 0x9E3779B9u);
                        vec4 u = vec4(uvec4(id, id >> 8, id >> 16, id >> 24) & 255u) / 255.0;
                        // Ragged tips: in its top voxel every blade ends at its own height and gets thinner.
                        float left = top ? 0.3 + 0.7 * fract(u.x * 7.13 + u.w * 3.7) - (float(k) + 0.5) / float(BLADE_SLICES) : 1.0;
                        // Some blades of a column stay shorter than the others.
                        if (i >= 2) left = min(left, 1.0 + 7.0 * fract(u.y * 5.31 + u.z * 2.9) - hv);
                        if (left <= 0.0) continue;
                        float r = (left < 0.35 ? 0.07 : (hv < 2.0 ? 0.13 : 0.105)) * widen;
                        // Root and tip lie anywhere in the column: every blade leans its own way, inside its cell.
                        vec2 p = base + mix(0.15 + 0.7 * u.xy, 0.12 + 0.76 * u.zw, clamp(hv / 6.0, 0.0, 1.0));
                        t = rayBox(ro, invDir, vec3(p.x - r, yLo, p.y - r), vec3(p.x + r, yHi, p.y + r), ax, ex);
                        if (t.x > t.y || t.y <= tEnter || t.x >= tExit) continue;
                    }
                    float tn = max(t.x, tEnter);
                    if (tn >= best) continue;
                    best = tn;
                    h.normal = ivec3(0);
                    if (t.x >= tEnter) h.normal[ax] = rd[ax] > 0.0 ? -1 : 1;
                    else h.normal = entryNormal == ivec3(0) ? startNormal(rd) : entryNormal;
                    h.mat = w.x;
                    h.shift = v - q;
                    h.blade = thin ? hv * vs : -1.0;
                    h.bladeId = id;
                    hitSway = sw; hitHeight = hv * vs; hitWave = wave; hitPush = push; hitPlant = q;
                }
            }
        }
    if (best >= 1e30) {
        if (passed) gBladePassed += 1.0;
        return false;
    }
    // Sideways motion since the last frame, for the reprojection (TAA, light history).
    vec2 p = (vec2(hitPlant.xz) + 0.5) * vs;
    float before = grassWave(p, U.grassDrift.xy - U.grass.zw, U.grassDrift.zw - 0.5 * U.grass.zw);
    h.bend = grassBend(hitSway, hitHeight, hitWave, hitPush);
    h.motion = h.bend - grassBend(hitSway, hitHeight, before, hitPush);
    h.hit = true;
    h.t = best;
    h.voxel = v;
    h.level = 0;
    return true;
}

// Shadow, bounce and AO rays still meet grass as whole voxels. Where it is drawn as thin blades it lets part of the
// light through: a ray passes a grass voxel at random, the light history averages this to half shade.
bool grassLetsThrough(uint m, ivec3 v) {
    if (!gThinGrass || U.grass.x <= 0.0 || (materialFlags(m) & MAT_BLADES) == 0u) return false;
    vec3 d = vec3(v) - U.camPos.xyz;
    if (dot(d, d) > U.grass.x * U.grass.x) return false;
    uint r = hash32(hash32(uint(v.x) * 73856093u ^ uint(v.y) * 19349663u ^ uint(v.z) * 83492791u) ^
                    (uint(gPixel.x) * 7919u + uint(gPixel.y) * 104729u + uint(U.origin.w) * 2654435761u));
    return float(r & 255u) < 255.0 * U.grass.y;
}

// Leaves (D-R36): share of rays a leaf voxel lets through, and the color it gives them.
vec3 seasonColor(uint m, vec3 base, float p);
const float LEAF_PASS = 0.4;
bool leafLetsThrough(uint m, ivec3 v, int L) {
    if (!gLeafLight || (materialFlags(m) & MAT_FOLIAGE) == 0u) return false;
    uint r = hash32(hash32(uint(v.x) * 19349663u ^ uint(v.y) * 83492791u ^ uint(v.z) * 73856093u) ^
                    (uint(gPixel.x) * 104729u + uint(gPixel.y) * 7919u + uint(U.origin.w) * 2654435761u));
    if (float(r & 1023u) >= 1023.0 * LEAF_PASS * U.lights.w) return false;
    float phase = (materialFlags(m) & MAT_DECIDUOUS) != 0u ? seasonPhaseAt((vec3(v << L) + vec3(U.origin.xyz)) * U.camPos.w) : U.season.x;
    vec3 c = seasonColor(m, materials[m].color.rgb, phase);
    gLeafTint *= mix(vec3(1.0), c / max(max(c.r, max(c.g, c.b)), 1e-3), 0.6); // part of it falls through gaps
    return true;
}

// ---------------------------------------------------------------------------------------
// Trees in the wind (D-R18)
// ---------------------------------------------------------------------------------------
// The voxels of a tree stay where they are; instead the ray is bent back by the sway of the tree at the point it has
// reached, so trunk, branches and crown move together without steps. TreeWind.cpp fills the map each frame: xy sway of
// the tree top, z ground at the tree (relative, level-0 units), w height in 1/8 units plus the share of flutter
// (0..1); a second map holds the change of the sway since the last frame.
layout(std430, set = 0, binding = 33) readonly buffer TreeMap { vec4 treeMap[]; };
const int TREE_MAP_SIZE = 256;
const float TREE_WARP_STEP = 4.0; // level-0 units between two looks at the map along a ray
bool gTreeWarp = false;           // set around the primary ray
float gTreeHeight = 0.0;          // m, of the plants at the last place treeAt looked at

// The trees at p (relative level-0 units): share h of their height, flutter of the foliage there. `change`: the sway
// since the last frame instead of the sway (second half of the map). False where nothing moves.
bool treeAt(vec3 p, bool change, out vec2 sway, out float h, out float flutter) {
    if (U.trees.z <= 0.0 || p.y > U.trees.w + 8.0) return false;
    vec2 g = (p.xz - U.trees.xy) / U.trees.z - 0.5;
    ivec2 i = ivec2(floor(g));
    if (any(lessThan(i, ivec2(0))) || any(greaterThanEqual(i, ivec2(TREE_MAP_SIZE - 1)))) return false;
    vec2 f = g - vec2(i);
    sway = vec2(0.0);
    float ground = 0.0, height = 0.0, known = 0.0;
    flutter = 0.0;
    for (int k = 0; k < 4; ++k) {
        ivec2 o = ivec2(k & 1, k >> 1);
        int at = (i.y + o.y) * TREE_MAP_SIZE + i.x + o.x;
        vec4 t = treeMap[at];
        if (t.w <= 0.0) continue;
        float w = (o.x == 1 ? f.x : 1.0 - f.x) * (o.y == 1 ? f.y : 1.0 - f.y);
        sway += (change ? treeMap[TREE_MAP_SIZE * TREE_MAP_SIZE + at].xy : t.xy) * w;
        ground += t.z * w;
        height += floor(t.w) * 0.125 * w;
        flutter += fract(t.w) * w;
        known += w;
    }
    if (known <= 1e-4) return false;
    gTreeHeight = height / known * U.camPos.w;
    h = clamp((p.y - ground / known) / (height / known), 0.0, 1.1);
    flutter *= U.treeFlutter.z * smoothstep(0.2, 0.55, h);
    return h > 0.0;
}

// Foliage flutters a little on its own: waves of 1-2 m running through the crown.
vec2 treeFlutter(vec3 p, float t) {
    vec3 q = vec3(p.x * U.camPos.w + U.treeFlutter.x, (p.y + float(U.origin.y)) * U.camPos.w, p.z * U.camPos.w + U.treeFlutter.y);
    vec2 e = q.xz * 0.0981747704; // 2 pi / 64 m
    return vec2(sin(dot(e, vec2(37.0, 19.0)) + 3.1 * q.y + 7.3 * t) + 0.6 * sin(dot(e, vec2(-23.0, 53.0)) - 4.3 * q.y + 11.9 * t),
                sin(dot(e, vec2(-41.0, 29.0)) + 2.7 * q.y + 6.1 * t + 1.3) + 0.6 * sin(dot(e, vec2(47.0, 31.0)) + 4.9 * q.y + 10.3 * t));
}

// Bodies walking through bushes part the leaves (D-R32): around the body a gap opens, the foliage beside it is pressed
// together. `gBrushBodies`: bit per body (A.pushers) whose surroundings matter here, set by brushAlong / brushAround.
const float BUSH_HEIGHT = 3.5;  // m, must match TreeWind::BUSH_HEIGHT; taller plants only lose the leaves in the gap
const float BRUSH_WIDTH = 0.9;  // m, the pressed foliage beside the gap
const float BRUSH_RANGE = 40.0; // m
const float BRUSH_PRESS = 0.45; // share of the gap that is pressed aside; more would stretch the leaves around the body to rings
const float LEAF_NEAR = 0.35;   // m, leaves closer to the camera are not drawn
uint gBrushBodies = 0u;

// From body i to p (relative level-0 units), in m; far from the world's origin the rounding is the same for all pixels.
vec3 brushOffset(int i, vec3 p) { return p * U.camPos.w - (A.pushers[i].xyz - vec3(U.origin.xyz) * U.camPos.w); }

void brushAround(vec3 p) {
    gBrushBodies = 0u;
    for (int i = 0; i < int(A.interactionPrev.z); ++i) {
        vec2 d = brushOffset(i, p).xz;
        float r = A.pushers[i].w + BRUSH_WIDTH;
        if (dot(d, d) < r * r) gBrushBodies |= 1u << i;
    }
}

void brushAlong(vec3 ro, vec3 rd) {
    gBrushBodies = 0u;
    float len = max(dot(rd.xz, rd.xz), 1e-6);
    for (int i = 0; i < int(A.interactionPrev.z); ++i) {
        vec2 d = brushOffset(i, ro).xz;
        float r = A.pushers[i].w + BRUSH_WIDTH + 0.2;
        vec2 c = d + rd.xz * clamp(-dot(d, rd.xz) / len, 0.0, BRUSH_RANGE);
        if (dot(c, c) < r * r) gBrushBodies |= 1u << i;
    }
}

// Offset (level-0 units) of the foliage at p; `past` (s): with the bodies where they were that long ago.
vec2 brushPush(vec3 p, float past) {
    vec2 sum = vec2(0.0);
    for (uint left = gBrushBodies; left != 0u; left &= left - 1u) {
        int i = findLSB(left);
        vec3 d = brushOffset(i, p);
        d.xz += A.pusherVel[i].xy * past;
        float r = A.pushers[i].w, len = length(d.xz);
        if (len >= r + BRUSH_WIDTH || len < 1e-3 || d.y < 0.0) continue;
        float top = 1.0 - smoothstep(A.pusherVel[i].z, A.pusherVel[i].z + 0.5, d.y);
        sum += d.xz / len * (BRUSH_PRESS * r * min((r + BRUSH_WIDTH - len) / BRUSH_WIDTH, 1.0) * smoothstep(0.0, 0.3, d.y) * top);
    }
    return sum / U.camPos.w;
}

// Inside the gap: no leaves are seen here, and light gets in.
bool brushGap(uint m, ivec3 v, int L, vec3 p) {
    if (gBrushBodies == 0u || (materialFlags(m) & MAT_FOLIAGE) == 0u) return false;
    // Every leaf reaches in a little less or more, so the gap has no smooth wall.
    float ragged = 0.7 + 0.6 * float(hash3i((v << L) + U.origin.xyz) & 255u) / 255.0;
    for (uint left = gBrushBodies; left != 0u; left &= left - 1u) {
        int i = findLSB(left);
        vec3 d = brushOffset(i, p);
        float r = A.pushers[i].w * ragged;
        if (d.y > -0.1 && d.y < A.pusherVel[i].z + 0.1 && dot(d.xz, d.xz) < r * r) return true;
    }
    return false;
}

// Sideways offset (level-0 units, x/z) of whatever is seen at p (relative level-0 units).
vec2 treeBend(vec3 p) {
    vec2 sway;
    float h, flutter;
    if (!treeAt(p, false, sway, h, flutter)) return vec2(0.0);
    sway *= h * sqrt(h);
    if (gBrushBodies != 0u && gTreeHeight < BUSH_HEIGHT) sway += brushPush(p, 0.0);
    if (flutter > 0.0) sway += flutter * treeFlutter(p, U.swayTime.x);
    return sway;
}

// How far that point has moved since the last frame, for the reprojection (light history, TAA).
vec2 treeMotion(vec3 p) {
    vec2 sway;
    float h, flutter;
    if (!treeAt(p, true, sway, h, flutter)) return vec2(0.0);
    sway *= h * sqrt(h);
    if (gBrushBodies != 0u && gTreeHeight < BUSH_HEIGHT) sway += brushPush(p, 0.0) - brushPush(p, U.swayTime.x - U.swayTime.y);
    if (flutter > 0.0 && U.swayTime.y != U.swayTime.x) sway += flutter * (treeFlutter(p, U.swayTime.x) - treeFlutter(p, U.swayTime.y));
    return sway;
}

// Where a point seen at p on a swaying tree (offset `bend`) sits without the wind: exactly on its voxel face again, as
// light rays starting a little inside the voxel would see nothing but its own dark interior. s: voxel size of the level.
vec3 treeRestPos(vec3 p, vec2 bend, vec3 n, float s) {
    p -= vec3(bend.x, 0.0, bend.y);
    vec3 k = abs(n);
    if (bend != vec2(0.0) && max(k.x, max(k.y, k.z)) > 0.99) p = mix(p, round(p / s) * s, step(0.5, k));
    return p;
}

#include "icicles.glsl"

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
    bool swayBrick = false;
    // After a single-voxel step the next voxel is known from the exit axis, so position, floor and the axis fix-up
    // are skipped (`next` valid). Larger skips (chunk, brick, 2^3 cell) recompute the voxel from the position.
    ivec3 next = ivec3(0);
    bool haveNext = false;
    ivec3 startVoxel = ivec3(floor(ro + rd * tStart));
    // Trees in the wind: from step to step the ray is moved back by the sway there (`straight`: the ray as seen).
    vec3 straight = ro;
    vec2 bend = vec2(0.0);
    float unit = 1.0 / float(1 << L);
    float nextWarp = gTreeWarp && U.trees.z > 0.0 ? tStart : 1e30;
    for (int i = 0; i < MAX_STEPS; ++i) {
        if (t >= tEnd) return false;
        h.steps++;
        ivec3 v;
        bool moved = false;
        if (t >= nextWarp) {
            vec3 seen = straight + rd * t;
            float above = seen.y - (U.trees.w + 8.0) * unit;
            if (above > 0.0) {
                bend = vec2(0.0);
                nextWarp = rd.y < 0.0 ? t + max(above / -rd.y, 0.5) : 1e30;
            } else {
                bend = treeBend(seen / unit);
                nextWarp = t + max(max((gBrushBodies != 0u ? 1.5 : TREE_WARP_STEP) * unit, 1.0), 0.02 * t); // coarser where a voxel covers less than a pixel
            }
            vec3 to = straight - vec3(bend.x, 0.0, bend.y) * unit;
            moved = to != ro;
            if (moved && i > 0) {
                // The sideways step may enter a voxel: it shows the face through which the step came in last.
                vec3 a = ro + rd * t, d = to - ro;
                float last = -1.0;
                for (int k = 0; k < 3; k += 2) {
                    float from = floor(a[k]), into = floor(a[k] + d[k]);
                    if (from == into) continue;
                    float at = ((d[k] > 0.0 ? into : into + 1.0) - a[k]) / d[k];
                    if (at > last) { last = at; normal = ivec3(0); normal[k] = d[k] > 0.0 ? -1 : 1; }
                }
            }
            ro = to;
            if (moved) haveNext = false;
        }
        if (haveNext) {
            v = next;
            haveNext = false;
        } else {
            vec3 p = ro + rd * t;
            v = ivec3(floor(p));
            if (axis >= 0 && !moved) {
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
        if ((sv & SLOT_UNIFORM) != 0u && leafBare(sv & 0xFFFFu, L, v)) {
            // A uniform chunk of deciduous leaves thinned out (D-R12): step voxel by voxel.
            float tExit = cellExit(ro, invDir, vec3(v), 1.0, axis);
            normal = ivec3(0); normal[axis] = -sgn[axis];
            if (tExit >= t) { t = tExit; next = v; next[axis] += sgn[axis]; haveNext = true; }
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
            if (be != 0u && (be & SLOT_UNIFORM) == 0u) occ = brickOccupancy((be & BRICK_INDEX) - 1u);
            // Plants in the wind (primary rays, level 0, near the camera): what a voxel shows depends on its
            // upwind neighbors; the occupancy is widened accordingly and the material comes from swayVoxel.
            swayBrick = gSway && L == 0 && (be & (SLOT_UNIFORM | BRICK_SWAY)) == BRICK_SWAY && t < U.sway.y;
            if (swayBrick) {
                gSwayBrick = bAbs;
                gSwayBrickEntry = be;
                swayWind(v);
                gSwayPush = swayPushNear(bAbs);
                occ = swayDilate(occ, (be & BRICK_INDEX) - 1u, bAbs, gSwayPush);
            }
        }
        if (be == 0u || ((be & SLOT_UNIFORM) != 0u && skipMaterial(be & 0xFFFFu, skipMask))) {
            t = max(t, cellExit(ro, invDir, vec3(c * 32 + b * 8), 8.0, axis));
            normal = ivec3(0); normal[axis] = -sgn[axis];
            continue;
        }
        bool sway = swayBrick;
        if ((be & SLOT_UNIFORM) == 0u && !cellOccupied(occ, local & 7)) {
            // Empty 2^3 cell inside a dense brick: skip it in one step.
            t = max(t, cellExit(ro, invDir, vec3(v & ~1), 2.0, axis));
            normal = ivec3(0); normal[axis] = -sgn[axis];
            continue;
        }
        if (sway && t < U.grass.x * (1.0 - 0.25 * gLodJitter)) {
            uvec2 own = swayLookup(v);
            if (own.x == 0u || swayOf(own.x) > 0.0) {
                int ax;
                float tExit = cellExit(ro, invDir, vec3(v), 1.0, ax);
                if (bladeVoxel(v, ro, rd, invDir, t, tExit, normal, h)) return true;
                axis = ax;
                normal = ivec3(0); normal[axis] = -sgn[axis];
                if (tExit >= t) { t = tExit; next = v; next[axis] += sgn[axis]; haveNext = true; }
                continue;
            }
        }
        ivec3 shift = ivec3(0);
        uint m = (be & SLOT_UNIFORM) != 0u ? (be & 0xFFFFu)
                 : (sway ? swayVoxel(v, shift)
                        : brickVoxel((be & BRICK_INDEX) - 1u, local & 7) & ((be & BRICK_SWAY) != 0u ? SWAY_MATERIAL : 0xFFFFu));
        if (gIcicles && L == 0 && m != 0u && (materialFlags(m) & MAT_ICICLE) != 0u) { // icicles (D-W26)
            int ax;
            if (icicleHit(v, m, ro, rd, invDir, t, cellExit(ro, invDir, vec3(v), 1.0, ax), normal, h)) return true;
        }
        if (skipMaterial(m, skipMask) || leafBare(m, L, v) || (L == 0 && !gSway && grassLetsThrough(m, v)) || leafLetsThrough(m, v, L) || brushGap(m, v, L, (straight + rd * t) / unit) ||
            (gTreeWarp && t < LEAF_NEAR * unit / U.camPos.w && (materialFlags(m) & MAT_FOLIAGE) != 0u)) { // bare deciduous leaves count as air (D-R12)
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
        if (!gSway && L == 0 && v == startVoxel && swayOf(m) > 0.0) {
            // A shadow, AO or bounce ray that starts inside a plant voxel: the primary ray saw this point bent away
            // from where the unbent voxels are, so the voxel it starts in does not occlude it (D-R4).
            float tExit = cellExit(ro, invDir, vec3(v), 1.0, axis);
            normal = ivec3(0); normal[axis] = -sgn[axis];
            if (tExit >= t) { t = tExit; next = v; next[axis] += sgn[axis]; haveNext = true; }
            continue;
        }
        h.hit = true; h.t = t; h.voxel = v; h.normal = normal; h.mat = m; h.level = L; h.shift = shift; h.blade = -1.0; h.bend = bend;
        h.motion = bend != vec2(0.0) ? treeMotion((straight + rd * t) / unit) : vec2(0.0);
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
// gLodJitter (declared at the top): per pixel and frame, 0..1: dithers the region border over a band (blended by TAA)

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
    h.shift = ivec3(0);
    h.blade = -1.0;
    h.bladeId = 0u;
    h.bend = vec2(0.0);
    h.motion = vec2(0.0);
    vec3 safeDir = rd;
    for (int a = 0; a < 3; ++a) if (abs(safeDir[a]) < 1e-7) safeDir[a] = 1e-7;
    vec3 invDir = 1.0 / safeDir;
    gLeafTint = vec3(1.0);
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
    return (m != 0u && (opticalFlags(m) & MAT_LIQUID) == 0u) ? 1.0 : 0.0;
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

#include "farfield.glsl"
#include "seasoncolor.glsl"
#include "lava.glsl"

vec3 materialAlbedo(uint m, ivec3 absVoxel, vec3 worldMeters) {
    Material mat = materials[m];
    if ((uint(mat.params.y) & MAT_MOLTEN) != 0u) return lavaColor(mat.color.rgb, uint(mat.params.y), absVoxel, worldMeters);
    // Deciduous leaves follow the phenology of their place (D-R13), everything else the global phase.
    bool deciduous = (uint(mat.params.y) & MAT_DECIDUOUS) != 0u;
    float phase = deciduous ? seasonPhaseAt(worldMeters) : U.season.x;
    vec3 c = seasonColor(m, mat.color.rgb, phase);
    // Grass after the phenology of its place (D-R14): the green comes from the curve at the state of the year (spring
    // flush 0.3 while the trees leaf out, then the summer color), the brown-grass share (winter rest, drought) mixes
    // it toward the dry color. Patches of ~6 m turn a few days apart.
    if (U.season.w > 0.0 && float(m) < U.season.y) {
        vec4 dry = seasonKeys[m * SEASON_STRIDE + 5u];
        if (dry.w > 0.0) {
            vec4 plants, ground;
            phenologyAt(worldMeters.y, valueNoise2(worldMeters.xz * (1.0 / 6.0) + 7.3) * 2.0 - 1.0, plants, ground);
            float green = U.season.x < 0.5 ? 0.3 + 0.14 * ground.z : 0.66;
            c = mix(seasonColor(m, mat.color.rgb, green), dry.rgb, clamp(plants.w, 0.0, 1.0));
        }
    }
    // Leaf fall (D-R12): the last leaves wither to the color of bare twigs, which coarse levels keep as a haze.
    if (U.season.z > 0.0 && deciduous)
        c = mix(vec3(0.085, 0.07, 0.058), c, smoothstep(0.0, 0.3, foliageAmount(m, phase)));
    if (deciduous) { // blossoms sit on single leaf voxels, denser towards the top of the bloom (D-W37)
        vec3 petals;
        float share = blossomAt(m, worldMeters, petals);
        if (share > 0.0 && hashF(absVoxel + 313) < share) {
            c = petals;
            mat.params.z = 0.0;
        }
    }
    if (A.signs.x > 0.0 && (uint(mat.params.y) & MAT_CLOSES) != 0u) { // closed blossoms (D-W53): the green outside of the petals shows, plant after plant
        float shut = smoothstep(0.0, 0.5, A.signs.x * 1.5 - valueNoise2(worldMeters.xz * 2.3 + 5.1));
        c = mix(c, mix(vec3(0.16, 0.24, 0.07), c, 0.06 + 0.16 * hashF(absVoxel + 71)), shut);
    }
    c *= 1.0 + mat.color.w * (hashF(absVoxel) - 0.5) * 2.0;
    float tint = mat.params.z;
    if (tint > 0.0) {
        float n1 = valueNoise3(worldMeters * 0.12);
        float n2 = valueNoise3(worldMeters * 0.035 + 17.0);
        c *= 1.0 + tint * n1;
        c = mix(c, c * vec3(1.15, 1.05, 0.7), clamp(n2 * tint * 2.0, 0.0, 1.0));
    }
    uint flags = uint(mat.params.y);
    if ((flags & (MAT_FALL | MAT_FOAM)) != 0u) {
        // Water in motion (D-R10), in whole voxels: falling water carries bright and dark segments of a hashed
        // length down each voxel column at the fall speed; foam flickers voxel by voxel.
        float t = U.swayTime.x;
        if (waterIce(worldMeters.y, flags) >= A.frostRange.z) { // frozen waterfall (D-W25): still, pale blue ice
            t = 0.0;
            c = mix(c, vec3(0.62, 0.76, 0.86), 0.65);
        }
        if ((flags & MAT_FALL) != 0u) {
            uint colHash = hash32(uint(absVoxel.x) * 73856093u ^ uint(absVoxel.z) * 19349663u);
            float speed = U.waterFx.x * (0.8 + 0.4 * float(colHash & 255u) / 255.0); // per column
            float seg = 0.25 + 0.35 * float((colHash >> 8) & 255u) / 255.0;          // segment length (m)
            float y = worldMeters.y + t * speed + float((colHash >> 16) & 1023u) * 0.01;
            float k = floor(y / seg);
            float h = float(hash32(colHash ^ uint(int(k)) * 2654435761u) & 1023u) / 1023.0;
            c *= h < 0.35 ? 0.72 : (h > 0.85 ? 1.18 : 1.0);
        } else {
            uint vh = hash32(uint(absVoxel.x) * 73856093u ^ uint(absVoxel.y) * 19349663u ^ uint(absVoxel.z) * 83492791u);
            float phase = float(vh & 1023u) / 1023.0;
            float k = floor(t * U.waterFx.y + phase * 8.0);
            float h = float(hash32(vh ^ uint(int(k)) * 2654435761u) & 1023u) / 1023.0;
            c *= 0.78 + 0.34 * h;
        }
    }
    return max(c, vec3(0.0));
}

// ---------------------------------------------------------------------------------------
// Sampling: every frame draws new random directions, temporal.comp averages them over frames.
// ---------------------------------------------------------------------------------------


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

// Shadow of the mountains beyond the voxels (far view D-R27, shadows D-R30): 1 = the main light reaches `pos` (relative voxels) along
// `dir` past the land that no level of the clipmap holds any more. Costs nothing as soon as the ray passes above all of it.
float landShadow(vec3 pos, vec3 dir) {
    if (U.farInfo.w < 0.5 || withinChasm()) return 1.0;
    int L = U.grid.w - 1;
    while (L > 0 && U.levels[L].gridMinRel.w == 0) --L;
    float vs = U.camPos.w, chunk = float(32 << L);
    vec3 lo = vec3(U.levels[L].gridMinRel.xyz) * chunk, hi = lo + vec3(U.grid.xyz) * chunk;
    vec3 leave = (mix(lo, hi, vec3(greaterThan(dir, vec3(0.0)))) - pos) / mix(dir, vec3(1e-7), lessThan(abs(dir), vec3(1e-7)));
    float from = max(min(leave.x, min(leave.y, leave.z)), 0.0) * vs;
    vec3 ro = vec3(pos.x, pos.y + float(U.origin.y), pos.z) * vs;
    if (dir.y > 0.0 && ro.y + dir.y * from > U.farInfo.y) return 1.0;
    return farTrace(ro, dir, from, 60000.0, 90).hit ? 0.0 : 1.0;
}

// Visibility of the main light: voxel shadow times the drifting cloud shadow (atmosphere.glsl).
// Direction to a point of the light's disc. In an eclipse (D-W57) only the part of the sun the moon leaves free shines: the spots of
// light under a tree become crescents.
vec3 lightRay(vec2 u) {
    vec3 d = coneDir(U.sunDir.xyz, u, U.lighting.x);
    if (A.eclipse.x >= 1.0 || A.eclipse.x <= 0.0) return d;
    for (int i = 0; i < 8; ++i) {
        vec3 at = A.sunDir.xyz + (d - A.sunDir.xyz) * (A.sunDir.w / max(U.lighting.x, 1e-4));
        if (length(at - A.moonDir.xyz) > A.moonIlluminance.w) break;
        u = fract(u + vec2(0.7548777, 0.5698403));
        d = coneDir(U.sunDir.xyz, u, U.lighting.x);
    }
    return d;
}
float sunShadow(vec3 pos, int level, vec2 u) {
    gLeafTint = vec3(1.0); // color of the light if it comes through leaves (D-R36)
    float clouds = cloudShadow((pos + vec3(U.origin.xyz)) * U.camPos.w);
    if (withinChasm() && U.chasm.y > 500.0) clouds *= chasmSun((pos - U.camPos.xyz) * U.camPos.w); // the voxels end below its rim (D-H11)
    if ((U.flags.x & FEATURE_SHADOWS) == 0u || clouds <= 0.0) return clouds;
    vec3 dir = lightRay(u);
    Hit sh = traceRay(pos, dir, 0.0, 1e6, level, MAT_LIQUID);
    return sh.hit ? 0.0 : clouds * landShadow(pos, dir);
}

// ---------------------------------------------------------------------------------------
// Emissive voxels near the camera (lamps, crystals, lava) as lights sampled directly (D-R2).
// The Renderer lists the nearest boxes of emissive voxels (one material each). A level-0 surface point picks one
// box by its rough contribution, a point on a box face turned towards it, and traces a shadow ray through that
// point; it counts the emission of the first voxel behind the face if that voxel belongs to the box. The box face
// works as a portal: boxes that also contain air or other voxels stay unbiased. Indirect rays from the same point skip
// the emission of exactly the voxels whose light is sampled there, so nothing is counted twice or lost.
// ---------------------------------------------------------------------------------------

// Light of the sun that falls on the far side of a leaf voxel and shines through it (D-R36), relative to the leaf's own
// color: p on the face of voxel v (level-relative) that is turned away from the light.
const float LEAF_GLOW = 0.55;
const vec3 LEAF_GLOW_TONE = vec3(1.15, 1.0, 0.5); // transmitted light is more yellow than reflected light
vec3 leafFarSide(vec3 p, ivec3 v, float s, vec3 dir) { // where the light along `dir` enters the voxel
    int axis;
    vec3 d = mix(dir, vec3(1e-6), lessThan(abs(dir), vec3(1e-6)));
    float t = cellExit(p / s, 1.0 / d, vec3(v), 1.0, axis);
    return p + dir * (max(t, 0.0) + 0.02) * s;
}
bool leafGlows(uint m) { return gLeafLight && (materialFlags(m) & MAT_FOLIAGE) != 0u; }
// Share of the sun a face takes (rgb) and where its shadow ray starts (`from`, comes in as the point off the face): one
// call of sunShadow() serves both sides, every further call makes the shader much larger.
vec3 sunOnFace(uint m, vec3 p, ivec3 v, vec3 n, int level, inout vec3 from) {
    float ndl = dot(n, U.sunDir.xyz);
    if (ndl > 0.0) return vec3(ndl);
    if (ndl == 0.0 || !leafGlows(m)) return vec3(0.0);
    from = leafFarSide(p, v, float(1 << level), U.sunDir.xyz);
    return LEAF_GLOW_TONE * (LEAF_GLOW * U.lights.w * -ndl);
}

struct EmissiveLight {
    vec4 bmin; // xyz: box min relative to the render origin (level-0 voxels), w: material id
    vec4 bmax; // xyz: box max (exclusive), w: luminance of the emission
};
layout(std430, set = 0, binding = 22) readonly buffer LightBuffer { EmissiveLight emissiveLights[]; };

// Rough contribution of a light at x (selection weight; zero only if the box lies completely behind the surface).
float lightWeight(EmissiveLight L, vec3 x, vec3 n) {
    vec3 c = 0.5 * (L.bmin.xyz + L.bmax.xyz), h = 0.5 * (L.bmax.xyz - L.bmin.xyz);
    float facing = dot(n, c - x);
    if (facing + dot(abs(n), h) <= 0.0) return 0.0;
    vec3 d = max(max(L.bmin.xyz - x, x - L.bmax.xyz), vec3(0.0));
    float d2 = max(dot(d, d), 1.0);
    float area = h.x * h.y + h.y * h.z + h.x * h.z; // a quarter of the surface: the faces seen from one side
    float cosApprox = clamp(facing * inversesqrt(max(dot(c - x, c - x), 1e-4)), 0.2, 1.0);
    return L.bmax.w * min(4.0 * area / d2, 6.2831853) * cosApprox;
}

// A light is sampled directly at x if its rough contribution reaches a small fraction of the scene brightness the
// eye adapted to (E.averageLum, exposure.comp): lamps in daylight cost no shadow ray and stay with the indirect ray,
// at night and underground nearly every light is sampled.
bool lightHandled(float w) { return w > 0.0 && w >= U.lights.y * max(E.averageLum, 0.0); }

// A light's box on the voxel grid of `level` (level-0 units), grown outwards to whole voxels of that level (D-R8):
// coarse voxels of a lamp (majority of 2^level fine voxels) lie inside it. Level 0: the box itself. The render origin
// is aligned to the coarsest chunk, so relative multiples of 2^level are voxel borders of that level.
void lightBoxAt(EmissiveLight L, int level, out vec3 bmin, out vec3 bmax) {
    float s = float(1 << level);
    bmin = floor(L.bmin.xyz / s) * s;
    bmax = ceil(L.bmax.xyz / s) * s;
}
// Does voxel v of `level` belong to light L (its material, inside its box on that level's grid)?
bool voxelOfLight(EmissiveLight L, uint mat, int level, ivec3 v) {
    if (uint(L.bmin.w + 0.5) != mat) return false;
    vec3 bmin, bmax;
    lightBoxAt(L, level, bmin, bmax);
    vec3 c = (vec3(v) + 0.5) * float(1 << level);
    return all(greaterThan(c, bmin)) && all(lessThan(c, bmax));
}

// True if the emission at an indirect hit from x (normal n) is already sampled directly by emissiveLight(x, n): a
// voxel (any level) of a listed box whose light is handled at x. Only called for emissive hits.
bool emissionSampledDirectly(Hit g, vec3 x, vec3 n) {
    int count = int(U.lights.x);
    for (int i = 0; i < count; ++i) {
        EmissiveLight L = emissiveLights[i];
        if (voxelOfLight(L, g.mat, g.level, g.voxel)) return lightHandled(lightWeight(L, x, n));
    }
    return false;
}

// Light from the listed emissive boxes arriving at the surface point x of `level` (offset along n), in the units of
// bounceRadiance (cosine-weighted average radiance). One light and one shadow ray per call. Coarser levels (D-R8)
// sample the boxes grown to their voxel grid and trace from their own level, like their indirect ray. `salt`: first of
// two random streams (the surface point uses 4/5, the bounce point 8/9).
vec3 emissiveLight(vec3 x, vec3 n, int level, uint salt) {
    int count = int(U.lights.x);
    if (count == 0) return vec3(0.0);
    vec2 u = sample2(salt), v = sample2(salt + 1u);
    // Pick light i with probability w_i / wsum in one pass (weighted reservoir with a single uniform number that is
    // rescaled after each decision).
    float wsum = 0.0, wi = 0.0, r = u.x;
    int li = -1;
    for (int i = 0; i < count; ++i) {
        float w = lightWeight(emissiveLights[i], x, n);
        if (!lightHandled(w)) continue;
        wsum += w;
        float p = w / wsum;
        if (r < p) {
            li = i;
            wi = w;
            r = r / p;
        } else {
            r = (r - p) / (1.0 - p);
        }
    }
    if (li < 0) return vec3(0.0);
    EmissiveLight L = emissiveLights[li];
    vec3 bmin, bmax;
    lightBoxAt(L, level, bmin, bmax);
    vec3 ext = bmax - bmin;
    vec3 area = vec3(ext.y * ext.z, ext.x * ext.z, ext.x * ext.y);
    // Faces turned towards x (x outside the slab of that axis), chosen by projected area (u.y).
    vec3 dc = normalize(0.5 * (bmin + bmax) - x);
    vec3 vis = vec3(lessThan(x, bmin)) + vec3(greaterThan(x, bmax));
    vec3 fw = abs(dc) * area * vis + vis * 1e-3 * area;
    float fs = fw.x + fw.y + fw.z;
    if (fs <= 0.0) return vec3(0.0); // inside the box
    float fpick = u.y * fs;
    int k = fpick < fw.x ? 0 : (fpick < fw.x + fw.y ? 1 : 2);
    if (fw[k] <= 0.0) k = fw.z > 0.0 ? 2 : (fw.y > 0.0 ? 1 : 0);
    // Uniform point on that face.
    int a1 = (k + 1) % 3, a2 = (k + 2) % 3;
    vec3 q;
    q[k] = x[k] < bmin[k] ? bmin[k] : bmax[k];
    q[a1] = bmin[a1] + v.x * ext[a1];
    q[a2] = bmin[a2] + v.y * ext[a2];
    vec3 to = q - x;
    float d2 = dot(to, to);
    float d = sqrt(d2);
    vec3 dir = to / d;
    float cosX = dot(n, dir);
    float cosL = abs(dir[k]);
    if (cosX <= 0.0 || cosL <= 0.0) return vec3(0.0);
    uint mat = uint(L.bmin.w + 0.5);
    Hit h = traceRay(x, dir, 0.0, d + ext.x + ext.y + ext.z + 2.0, level, MAT_LIQUID);
    if (!h.hit || !voxelOfLight(L, h.mat, h.level, h.voxel)) return vec3(0.0); // occluded, or another light's voxel
    vec3 p = x + dir * h.t;
    ivec3 absVoxel = h.voxel + U.origin.xyz / (1 << h.level);
    vec3 le = materialAlbedo(mat, absVoxel, (p + vec3(U.origin.xyz)) * U.camPos.w) * materials[mat].params.x;
    float pdfArea = (fw[k] / fs) / area[k];      // per unit area on the chosen face
    float pdfLight = wi / wsum;
    return le * gLeafTint * (cosX * cosL / (3.14159265 * d2 * pdfArea * pdfLight));
}

// Light of the latest lightning bolt at a surface point (D-W6): from a point halfway up the channel, with a voxel
// shadow ray. Only while it flashes; added as direct light (not accumulated).
vec3 lightningLight(vec3 pos, vec3 n, int level) {
    float flash = A.lightning.w;
    if (flash < 0.02 || (U.flags.x & FEATURE_WEATHER) == 0u) return vec3(0.0);
    float vs = U.camPos.w;
    float mid = mix(A.lightningShape.y, A.lightningShape.x, 0.4) - cameraWorldMeters().y;
    vec3 target = U.camPos.xyz + vec3(A.lightning.x, mid, A.lightning.z) / vs;
    vec3 toL = target - pos;
    float dist = length(toL);
    vec3 L = toL / dist;
    float ndl = max(dot(n, L), 0.0);
    if (ndl <= 0.0) return vec3(0.0);
    if ((U.flags.x & FEATURE_SHADOWS) != 0u) {
        Hit sh = traceRay(pos, L, 0.0, min(dist, 3000.0 / vs), level, MAT_LIQUID);
        if (sh.hit) return vec3(0.0);
    }
    return LIGHTNING_COLOR * A.lightningShape.w * flash * ndl;
}

#include "litter.glsl"

// Radiance arriving along an indirect ray from ro (surface normal n): sky, or the sunlit / emissive surface it hits
// (one bounce).
vec3 bounceRadiance(vec3 ro, vec3 n0, vec3 dir, int level) {
    const float maxT = 1200.0; // 120 m at 10 cm voxels; beyond that the ray counts as open sky
    Hit g = traceRay(ro, dir, 0.0, maxT, level, MAT_LIQUID);
    vec3 way = gLeafTint;
    if (!g.hit) return (skyColor(dir, 0.0) + starlight()) * way;
    if (g.mat == 0u) return vec3(0.0); // unknown content (no GPU memory): treat as dark occluder
    float s = float(1 << g.level);
    vec3 p = ro + dir * g.t;
    vec3 n = vec3(g.normal);
    ivec3 absVoxel = g.voxel + U.origin.xyz / (1 << g.level);
    vec3 worldM = (p + vec3(U.origin.xyz)) * U.camPos.w;
    vec3 albedo = materialAlbedo(g.mat, absVoxel, worldM);
    albedo = litterAlbedo(albedo, g.mat, worldM, n, 1e3); // leaf litter (D-R15), mean color only
    uint flags = materialFlags(g.mat);
    albedo = weatherAlbedo(albedo, surfaceWeather(worldM, n, flags, U.camPos.w * s), flags);
    albedo = hailGround(albedo, worldM, n, flags, 1e3, 0.0);
    vec3 off = p + n * (0.02 * s);
    vec3 sun = sunOnFace(g.mat, p, g.voxel, n, g.level, off);
    // Daylight from the sky at the bounce point (D-R36): without it everything two bounces away from the sun is black, such as
    // the ground of a dense forest. One ray serves both: it goes to the sun or to the sky.
    float toSky = U.lights.z > 1.5 ? (sun.g > 0.0 ? 0.3 : 1.0) : 0.0;
    vec3 day = vec3(0.0);
    vec2 pick = sample2(13u);
    bool sky = pick.x < toSky;
    if (sky || sun.g > 0.0) {
        vec3 far = sky ? cosineDir(n, sample2(3u)) : coneDir(U.sunDir.xyz, sample2(3u), U.lighting.x);
        vec3 from = sky ? p + n * (0.02 * s) : off;
        float clouds = 1.0;
        if (!sky) {
            clouds = cloudShadow((off + vec3(U.origin.xyz)) * U.camPos.w);
            if (withinChasm() && U.chasm.y > 500.0) clouds *= chasmSun((off - U.camPos.xyz) * U.camPos.w);
        }
        gLeafTint = vec3(1.0);
        bool open = clouds > 0.0 && ((U.flags.x & FEATURE_SHADOWS) == 0u || !traceRay(from, far, 0.0, sky ? maxT : 1e6, g.level, MAT_LIQUID).hit);
        if (open && sky) day = (skyColor(far, 0.0) + starlight()) / toSky;
        else if (open) day = sun * U.sunColor.rgb * (U.sunDir.w * clouds * landShadow(off, far) / (1.0 - toSky));
        day *= gLeafTint;
    }
    float emission = materials[g.mat].params.x;
    if (emission > 0.0 && emissionSampledDirectly(g, ro, n0)) emission = 0.0; // emissiveLight() covers it
    // Lamps lighting the bounce point (D-R9): sampled directly there as well, so lamp light reflected by the ground or a
    // wall reaches the first point (before, the bounce point only saw the sun). Same units as the sun term here, like
    // emissiveLight() next to the sun at the first point.
    vec3 lamps = (uint(U.lights.z) & 1u) != 0u && materials[g.mat].params.x <= 0.0 ? emissiveLight(p + n * (0.02 * s), n, g.level, 8u) : vec3(0.0);
    return albedo * (day + lamps + emission) * way;
}

