// Snow as a height field over the voxel tops (D-R6). The weather gives the depth (snowDepthAt, D-W10); here it
// becomes geometry: columns of one level-0 voxel footprint whose top lies `depth` above the first solid surface
// seen from the sky. Tracks are real grooves, bodies stand on the voxel ground and sink in.
//
// Maps (all SNOW_MAP_SIZE^2 texels = level-0 voxel columns around the camera):
//   ground  (binding 28, toroidal, persistent): x top of the first solid non-plant surface from above (absolute
//           level-0 units), y validity code; a few rows refreshed per frame by snow_surface.comp;
//   surface (binding 29, window-local, per frame): x ground, y snow top (relative level-0 units), snow_surface.comp;
//   maxima  (binding 30, window-local, per frame): highest snow top per 8^2 texels (columns 0..127), per 64^2
//           texels (columns 128..143, rows 0..15) and over the window (texel 128, 16), snow_max.comp.
// The window is aligned to 8 texels and follows the camera; Uniform `snowRelief`: x snow material, y 1 = on,
// z fade-out width at the window border (texels).

layout(set = 0, binding = 28, rg32f) uniform image2D snowGround;
layout(set = 0, binding = 29, rg32f) uniform image2D snowSurface;
layout(set = 0, binding = 30, r32f) uniform image2D snowMax;
const int SNOW_MAP_SIZE = 1024;           // must match Renderer.cpp
const int SNOW_BLOCK = 8, SNOW_SUPER = 64; // texels per cell of the two maxima levels
const float SNOW_NONE = -1e30;

bool snowReliefOn() { return U.snowRelief.y > 0.5 && (U.flags.x & FEATURE_WEATHER) != 0u; }

// Absolute level-0 column (x, z) of the window's min corner.
ivec2 snowWindowMin() {
    ivec2 cam = ivec2(floor(U.camPos.xz)) + U.origin.xz;
    return ((cam >> 3) - SNOW_MAP_SIZE / 16) * SNOW_BLOCK;
}
ivec2 snowGroundAddr(ivec2 cell) { return (cell % SNOW_MAP_SIZE + SNOW_MAP_SIZE) % SNOW_MAP_SIZE; }
// Validity code of a ground texel: its cell (12 bits per axis) + 1, so the cleared map (0) is never valid.
float snowCellCode(ivec2 cell) { return float(((cell.x & 0xFFF) | ((cell.y & 0xFFF) << 12)) + 1); }

struct SnowHit {
    bool hit;
    float t;      // level-0 units along the ray
    ivec3 normal;
};

// First intersection of a ray (relative level-0 units) with the snow columns before tMax. Hierarchical: cells of
// 64^2 and 8^2 texels are skipped while the ray stays above their highest snow top, then single columns.
SnowHit snowTrace(vec3 ro, vec3 rd, float tMax) {
    SnowHit r = SnowHit(false, tMax, ivec3(0, 1, 0));
    if (!snowReliefOn()) return r;
    vec2 base = vec2(snowWindowMin() - U.origin.xz);
    vec2 o = ro.xz - base; // ray origin in window texels
    vec2 d = rd.xz;
    for (int a = 0; a < 2; ++a) if (abs(d[a]) < 1e-7) d[a] = 1e-7;
    vec2 inv = 1.0 / d;
    // Clip to the window.
    vec2 ta = (vec2(0.0) - o) * inv, tb = (vec2(float(SNOW_MAP_SIZE)) - o) * inv;
    float t = max(max(min(ta.x, tb.x), min(ta.y, tb.y)), 0.0);
    float tEnd = min(min(max(ta.x, tb.x), max(ta.y, tb.y)), tMax);
    // Only where the ray is below the highest snow top of the window (sky rays leave at once).
    float gmax = imageLoad(snowMax, ivec2(128, 16)).x;
    if (rd.y > 1e-7) tEnd = min(tEnd, (gmax - ro.y) / rd.y);
    else if (rd.y < -1e-7) t = max(t, (gmax + 0.01 - ro.y) / rd.y); // just above it: level snow (sea ice) would look like a side face
    else if (ro.y >= gmax) return r;
    int k = 2; // 2: 64^2 cells, 1: 8^2 cells, 0: columns
    float exit1 = 0.0, exit2 = 0.0; // where the ray leaves the cell it descended from (levels 1, 2)
    for (int i = 0; i < 384 && t < tEnd; ++i) {
        float size = k == 2 ? float(SNOW_SUPER) : (k == 1 ? float(SNOW_BLOCK) : 1.0);
        vec2 q = o + d * (t + 1e-4);
        ivec2 c = ivec2(floor(q / size));
        if (any(lessThan(c, ivec2(0))) || any(greaterThanEqual(c * int(size), ivec2(SNOW_MAP_SIZE)))) break;
        vec2 lo = vec2(c) * size;
        vec2 e = (lo + step(0.0, d) * size - o) * inv; // exit distances per axis
        float tExit = min(e.x, e.y);
        float y0 = ro.y + rd.y * t, y1 = ro.y + rd.y * min(tExit, tEnd);
        float ylo = min(y0, y1);
        if (k > 0) {
            float top = imageLoad(snowMax, k == 2 ? ivec2(128 + c.x, c.y) : c).x;
            if (ylo < top) { // the ray may enter snow here: look closer
                if (k == 2) exit2 = tExit;
                else exit1 = tExit;
                k--;
                continue;
            }
        } else {
            vec2 gt = imageLoad(snowSurface, c).xy; // ground, top
            if (gt.y > gt.x && ylo < gt.y && max(y0, y1) > gt.x) {
                if (y0 >= gt.x && y0 <= gt.y) {
                    // Entering the column through its side (or starting inside it).
                    r.hit = true;
                    r.t = t;
                    vec2 ent = (lo + step(d, vec2(0.0)) * size - o) * inv; // entry distances per axis
                    r.normal = ent.x > ent.y ? ivec3(-int(sign(d.x)), 0, 0) : ivec3(0, 0, -int(sign(d.y)));
                    if (t <= 0.0 || gt.y - y0 < 0.7) r.normal = ivec3(0, 1, 0); // steps of a gentle slope are one surface (D-W48)
                    return r;
                }
                if (rd.y < 0.0 && y0 > gt.y) {
                    float tc = (gt.y - ro.y) / rd.y; // through the top inside this column
                    if (tc <= tExit && tc < tEnd) {
                        r.hit = true;
                        r.t = tc;
                        r.normal = ivec3(0, 1, 0);
                        return r;
                    }
                }
            }
        }
        t = max(tExit, t + 1e-4);
        // Back up only when the ray has left the coarser cell.
        if (k == 0 && t >= exit1) k = 1;
        if (k == 1 && t >= exit2) k = 2;
    }
    return r;
}

// Lie of the snow at p (D-W48): x/z slope over a few columns, so drifts and waves are shaded as round shapes.
vec2 snowSlope(vec3 p) {
    ivec2 c = ivec2(floor(p.xz)) + U.origin.xz - snowWindowMin();
    if (any(lessThan(c, ivec2(3))) || any(greaterThanEqual(c, ivec2(SNOW_MAP_SIZE - 3)))) return vec2(0.0);
    vec4 h;
    for (int k = 0; k < 4; ++k) {
        vec2 gt = imageLoad(snowSurface, c + ivec2(k == 0 ? 2 : k == 1 ? -2 : 0, k == 2 ? 2 : k == 3 ? -2 : 0)).xy;
        h[k] = gt.y > gt.x && abs(gt.y - p.y) < 4.0 ? gt.y : p.y;
    }
    return clamp(vec2(h.x - h.y, h.z - h.w) * 0.25, vec2(-1.2), vec2(1.2));
}

// Sun shadow of the snow relief at p (relative level-0 units) towards the light: track walls, rims and snow edges
// shade what lies behind them (D-R7). Short range (U.snowRelief.w, level-0 units); 1 = lit.
float snowShadow(vec3 p, vec3 dir) {
    if (!snowReliefOn() || U.snowRelief.w <= 0.0 || (U.flags.x & FEATURE_SHADOWS) == 0u) return 1.0;
    return snowTrace(p, dir, U.snowRelief.w).hit ? 0.0 : 1.0;
}

// Sky occlusion of a point on the snow from the surrounding snow tops (D-R7): per direction the steepest rise to a
// neighbor column within 4 columns, as the sine of the horizon angle, averaged over 8 directions. Track bottoms and
// the foot of walls get darker; open snow stays at 1.
float snowAO(vec3 p) {
    if (!snowReliefOn()) return 1.0;
    ivec2 c = ivec2(floor(p.xz)) + U.origin.xz - snowWindowMin();
    if (any(lessThan(c, ivec2(4))) || any(greaterThanEqual(c, ivec2(SNOW_MAP_SIZE - 4)))) return 1.0;
    const ivec2 DIRS[8] = ivec2[](ivec2(1, 0), ivec2(-1, 0), ivec2(0, 1), ivec2(0, -1), ivec2(1, 1), ivec2(-1, 1),
                                  ivec2(1, -1), ivec2(-1, -1));
    float occ = 0.0;
    for (int i = 0; i < 8; ++i) {
        float len = i < 4 ? 1.0 : 1.41421;
        float slope = 0.0;
        for (int r = 1; r <= 4; r *= 2) {
            vec2 gt = imageLoad(snowSurface, c + DIRS[i] * r).xy;
            float h = gt.y > gt.x ? gt.y : gt.x; // snow top, or bare ground
            slope = max(slope, (h - p.y) / (float(r) * len));
        }
        occ += slope * inversesqrt(1.0 + slope * slope); // sine of the horizon angle
    }
    return 1.0 - occ / 8.0;
}
