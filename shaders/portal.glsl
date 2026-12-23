#ifndef PORTAL_GLSL
#define PORTAL_GLSL
// Portals (D-R24): the opening of an active portal shrine is a window onto its target. Rays that meet it go on at the
// target, turned as the two shrines face, through a height field of the land there (engine/world/FarView). Ripples and a
// glowing seam hide how coarse it is. U.portal*: see common.glsl.

const int FAR_NEAR_N = 160, FAR_FAR_N = 128; // must match FarView
const float FAR_NEAR_CELL = 4.0, FAR_FAR_CELL = 96.0;
layout(std430, set = 0, binding = 34) readonly buffer PortalLand { uvec2 portalLand[]; };

#include "portalscene.glsl"

struct PortalHit {
    bool hit;
    float t;
    vec2 at;  // m from the middle of the opening: to the right, up
    float rim; // m to its edge
    vec3 right;
};

PortalHit portalHit(vec3 ro, vec3 rd) {
    PortalHit h;
    h.hit = false;
    h.t = 1e30;
    if (U.portalInfo.x < 0.5) return h;
    vec3 n = vec3(U.portalAxis.x, 0.0, U.portalAxis.y), c = U.portalPos.xyz;
    float side = dot(ro - c, n) < 0.0 ? -1.0 : 1.0, dn = dot(rd, n);
    if (dn * side >= -1e-5) return h;
    c += n * (side * 0.12 / U.camPos.w);
    float t = dot(c - ro, n) / dn;
    if (t <= 0.0) return h;
    h.right = vec3(-n.z, 0.0, n.x); // of someone who steps out of the portal: left of the one who looks in
    vec3 p = ro + rd * t - c;
    vec2 q = vec2(dot(p, h.right), p.y), hs = U.portalAxis.zw;
    if (any(greaterThan(abs(q), hs))) return h;
    float rim = min(hs.x - abs(q.x), hs.y - abs(q.y));
    if (U.portalInfo.z > 0.5) { // round arch on top
        float spring = hs.y - hs.x;
        rim = q.y > spring ? hs.x - length(vec2(q.x, q.y - spring)) : min(hs.x - abs(q.x), q.y + hs.y);
        if (rim < 0.0) return h;
    }
    h.hit = true;
    h.t = t;
    h.at = q * U.camPos.w;
    h.rim = rim * U.camPos.w;
    return h;
}

vec4 landColor(uint c) {
    vec4 v = unpackUnorm4x8(c);
    return vec4(v.rgb * v.rgb, v.a * 255.0);
}
// Height (m) and color of the land at xz (m) from the target. color.a: height of the woods (dm), 255 = water.
void landCell(int first, int n, vec2 g, out float height, out vec4 color) {
    g = clamp(g, vec2(0.0), vec2(float(n) - 1.001));
    ivec2 i = ivec2(g);
    vec2 f = g - vec2(i);
    uvec2 a = portalLand[first + i.x + i.y * n], b = portalLand[first + i.x + 1 + i.y * n];
    uvec2 c = portalLand[first + i.x + (i.y + 1) * n], d = portalLand[first + i.x + 1 + (i.y + 1) * n];
    height = mix(mix(uintBitsToFloat(a.x), uintBitsToFloat(b.x), f.x), mix(uintBitsToFloat(c.x), uintBitsToFloat(d.x), f.x), f.y);
    vec4 ca = landColor(a.y), cb = landColor(b.y), cc = landColor(c.y), cd = landColor(d.y);
    color = mix(mix(ca, cb, f.x), mix(cc, cd, f.x), f.y);
    uint near = f.y < 0.5 ? (f.x < 0.5 ? a.y : b.y) : (f.x < 0.5 ? c.y : d.y);
    color.a = (near >> 24) == 255u ? 255.0 : min(color.a, 200.0);
}
float portalLandAt(vec2 xz, out vec4 color) {
    float h;
    vec2 g = (xz - U.portalGrid.xy) / FAR_NEAR_CELL;
    vec2 e = min(g, vec2(float(FAR_NEAR_N) - 1.0) - g);
    float far = 1.0 - smoothstep(2.0, 24.0, min(e.x, e.y)); // the last 100 m of the fine grid turn into the coarse one
    if (far < 1.0) landCell(0, FAR_NEAR_N, g, h, color);
    if (far > 0.0) {
        float h2;
        vec4 c2;
        landCell(FAR_NEAR_N * FAR_NEAR_N, FAR_FAR_N, (xz - U.portalGrid.zw) / FAR_FAR_CELL, h2, c2);
        if (far >= 1.0) h = h2, color = c2;
        else {
            h = mix(h, h2, far);
            color = vec4(mix(color.rgb, c2.rgb, far), far > 0.5 ? c2.a : color.a);
        }
    }
    // The shrine stands on even ground.
    float r = length(xz);
    h *= smoothstep(4.0, 16.0, r);
    // Woods as rounded crowns.
    if (color.a > 1.0 && color.a < 254.0 && r > 14.0 && r < 900.0) {
        float crown = smoothstep(0.32, 0.7, valueNoise2(xz * 0.16)) * (0.75 + 0.5 * valueNoise2(xz * 0.7 + 9.0));
        h += 0.1 * color.a * crown * smoothstep(14.0, 40.0, r);
        color.rgb *= mix(1.0, 0.55, crown);
    } else if (color.a < 254.0) h += 0.25 * valueNoise2(xz * 0.8) * smoothstep(3.0, 12.0, r);
    return h;
}

float gPortalDepth = 0.0; // level-0 units from the opening to what is seen through it

// Radiance of the land seen from `p` (m, relative to the target) along `rd`, beyond the distance `from`.
vec3 portalLandView(vec3 p, vec3 rd, float from) {
    vec3 sky = skyColor(rd, 1.0);
    vec3 haze = skyViewRadiance(normalize(vec3(rd.x, max(rd.y, 0.03), rd.z)));
    float t = from, last = from;
    vec4 c;
    bool hit = false;
    for (int i = 0; i < 110 && t < 7000.0; ++i) {
        vec3 q = p + rd * t;
        if (rd.y > 0.0 && q.y > 2500.0) break;
        float gap = q.y - portalLandAt(q.xz, c);
        if (gap < 0.0015 * t) {
            hit = true;
            break;
        }
        last = t;
        t += clamp(gap * 0.5, 0.12 + 0.006 * t, 250.0);
    }
    if (!hit) return mix(sky, haze, 0.35 * exp(-8.0 * max(rd.y, 0.0)));
    for (int i = 0; i < 5; ++i) { // narrow the crossing down
        float m = 0.5 * (last + t);
        vec3 q = p + rd * m;
        if (q.y < portalLandAt(q.xz, c)) t = m;
        else last = m;
    }
    vec3 q = p + rd * t;
    float h = portalLandAt(q.xz, c), e = clamp(0.012 * t, 0.25, 40.0);
    vec4 unused;
    float hx = portalLandAt(q.xz + vec2(e, 0.0), unused), hz = portalLandAt(q.xz + vec2(0.0, e), unused);
    vec3 n = normalize(vec3(h - hx, e, h - hz));
    vec3 col;
    if (c.a > 254.0) { // water
        n = normalize(vec3(0.03 * (valueNoise2(q.xz * 1.3 + U.swayTime.x) - 0.5), 1.0, 0.03 * (valueNoise2(q.xz * 1.3 - U.swayTime.x) - 0.5)));
        float fr = 0.02 + 0.98 * pow(1.0 - clamp(-rd.y, 0.0, 1.0), 5.0);
        col = c.rgb * skyAmbient() + skyViewRadiance(reflect(rd, n)) * fr;
    } else {
        // Drawn as the world is: steps of voxels, coarser with the distance. On a slope the risers show, facing down it.
        float s = 0.2 * exp2(clamp(floor(log2(max(t, 1.0) / 14.0)) + 1.0, 0.0, 7.0));
        vec2 down = n.xz / max(length(n.xz), 1e-4);
        float steep = length(n.xz) / max(n.y, 0.05);
        ivec2 axis = abs(down.x) > abs(down.y) ? ivec2(sign(down.x), 0) : ivec2(0, sign(down.y));
        vec2 g = q.xz / s;
        ivec2 cell2 = ivec2(floor(g));
        float here = portalLandAt((vec2(cell2) + 0.5) * s, unused), above = portalLandAt((vec2(cell2 - axis) + 0.5) * s, unused);
        ivec3 cell = ivec3(cell2.x, int(floor(here / s)), cell2.y);
        // The step up to the next cell covers the uphill part of this one, more of it on steep ground.
        float in01 = dot(fract(g) - 0.5, vec2(axis)) + 0.5;
        bool riser = floor(above / s) > floor(here / s) && in01 < clamp(0.25 + 0.6 * steep, 0.0, 0.85);
        float snow = smoothstep(-60.0, 120.0, h - U.portalMap.w) * smoothstep(0.45, 0.75, n.y);
        vec3 albedo = c.rgb * (0.8 + 0.4 * valueNoise2(q.xz * 0.21));
        if (c.a > 1.0 && steep > 0.7) { // crowns: clusters of leaves, each turned its own way
            ivec3 leaf = ivec3(floor(vec3(q.x, h, q.z) / (1.5 * s)));
            n = normalize(n + 1.1 * (vec3(hashF(leaf), hashF(leaf + ivec3(71, 0, 0)), hashF(leaf + ivec3(0, 0, 71))) - vec3(0.5, 0.35, 0.5)));
            albedo *= 0.9 + 0.8 * hashF(leaf + ivec3(0, 71, 0));
        } else {
            n = riser ? vec3(float(axis.x), 0.0, float(axis.y)) : vec3(0.0, 1.0, 0.0);
            albedo *= 0.82 + 0.36 * hashF(cell);
        }
        albedo = mix(albedo, vec3(0.75, 0.79, 0.85), snow);
        vec3 sun = U.sunColor.rgb * U.sunDir.w * max(dot(n, U.sunDir.xyz), 0.0) * (1.0 - 0.7 * A.clouds.x * A.clouds.y);
        col = albedo * (sun + skyAmbient() * (0.6 + 0.4 * n.y) * U.sunColor.w * U.lighting.y);
    }
    return mix(haze, col, exp(-t * vec3(1.6e-4, 2.0e-4, 2.8e-4)));
}

// What lies behind the portal: voxels near it (D-R26), then the land; in a cave darkness.
vec3 portalView(vec3 p, vec3 rd) {
    bool cave = U.portalInfo.x > 2.5;
    vec3 col, through = vec3(1.0), add = vec3(0.0);
    float vs = U.camPos.w;
    vec3 ro = p / vs + U.portalPlace.xyz;
    SceneHit h;
    h.hit = false;
    h.t = 0.3 / vs;
    if (U.portalOrigin.w > 0) {
        // Right in front of the opening plants would stand as blocks: the first meters stay clear of them.
        const float CLEAR = 2.5;
        h = sceneTrace(ro, rd, 0.02 / vs, CLEAR / vs, 0, MAT_PLANT, 96);
        if (!h.hit) h = sceneTrace(ro, rd, CLEAR / vs, 1e6, 0, 0u, 384);
        if (h.hit && (opticalFlags(h.mat) & MAT_LIQUID) != 0u) { // the surface of water mirrors the sky, below it light fades
            float at = h.t;
            vec3 q = (ro + rd * at + vec3(U.portalOrigin.xyz)) * vs, sky = vec3(0.0);
            if (h.normal.y > 0) {
                vec3 n = normalize(vec3(0.05 * (valueNoise2(q.xz * 1.3 + U.swayTime.x) - 0.5), 1.0, 0.05 * (valueNoise2(q.xz * 1.3 - U.swayTime.x) - 0.5)));
                float fr = 0.02 + 0.98 * pow(1.0 - clamp(-rd.y, 0.0, 1.0), 5.0);
                if (!cave) add = skyViewRadiance(reflect(rd, n)) * fr;
                through *= 1.0 - fr;
            }
            h = sceneTrace(ro, rd, at, 1e6, h.box, MAT_LIQUID, 192);
            vec3 fade = exp(-(h.t - at) * vs * vec3(0.45, 0.16, 0.12));
            if (!cave) add += through * (1.0 - fade) * vec3(0.012, 0.045, 0.06) * skyAmbient();
            through *= fade;
        }
    }
    if (h.hit) {
        col = sceneShade(h, ro, rd, cave);
        if (!cave) col = mix(skyViewRadiance(normalize(vec3(rd.x, max(rd.y, 0.03), rd.z))), col, exp(-h.t * vs * vec3(1.6e-4, 2.0e-4, 2.8e-4)));
    } else col = cave ? vec3(0.0) : portalLandView(p, rd, max(h.t * vs, 0.3));
    gPortalDepth = h.t;
    col = col * through + add;
    // The eye is adapted to this side: only what would glare there (snow fields) is held back.
    float e = max(E.exposure * U.skyHorizon.w, 1.0), x = max(max(col.r, col.g), col.b) * e;
    return x > 0.4 ? col * (0.4 + (x - 0.4) / (1.0 + (x - 0.4) / 0.8)) / x : col;
}

// The glow of a portal's seam at `p` (m in the opening).
float portalSeam(vec2 p, float rim) {
    float t = U.swayTime.x;
    float n = valueNoise3(vec3(p * 2.6, 0.5 * t)) * 0.6 + valueNoise3(vec3(p * 6.5 + 7.0, 1.1 * t)) * 0.4; // -1..1
    float w = max(rim + 0.09 * n, 0.0);
    return exp(-w * 13.0) + 0.35 * exp(-w * 4.0) * (0.6 + 0.4 * n);
}

vec3 portalShade(PortalHit h, vec3 rd) {
    float t = U.swayTime.x, open = U.portalInfo.y;
    vec2 p = h.at;
    // Slow ripples in the veil, stronger towards the seam.
    vec2 bend = vec2(valueNoise3(vec3(p * 2.2, 0.45 * t)), valueNoise3(vec3(p * 2.2 + 31.0, 0.45 * t)));
    float amount = U.portalOrigin.w > 0 ? 0.008 + 0.25 * exp(-14.0 * h.rim) : 0.035 + 0.3 * exp(-6.0 * h.rim); // less over voxels (D-R26)
    float seam = portalSeam(p, U.portalOrigin.w > 0 ? 2.2 * h.rim : h.rim);
    const vec3 GLOW = vec3(0.30, 0.72, 1.0);
    // The veil where there is no view: a slow swirl of light.
    float a = atan(p.y, p.x), r = length(p);
    float swirl = valueNoise3(vec3(cos(a + 1.6 * r - 0.3 * t), sin(a + 1.6 * r - 0.3 * t), 1.4 * r + 0.25 * t) * 1.7) * 0.5 + 0.5;
    vec3 veil = GLOW * (0.10 + 0.28 * swirl * swirl) * vec3(0.55, 0.85, 1.0);
    float light = 0.35 + 0.65 * clamp(dot(skyAmbient(), vec3(0.4)), 0.0, 1.0); // visible by day, no glare at night
    vec3 col = veil * light;
    // It clears from the middle.
    float clear = U.portalInfo.x > 1.5 ? smoothstep(0.0, 0.35, open * 1.7 - 0.74 * r / (U.portalAxis.w * U.camPos.w) * 0.85 - 0.12 * swirl) : 0.0;
    if (clear > 0.0) {
        vec3 dir = normalize(rd + (h.right * bend.x + vec3(0.0, bend.y, 0.0)) * amount);
        vec2 cs = U.portalMap.xy;
        vec3 from = h.right * p.x;
        vec3 o = vec3(cs.x * from.x - cs.y * from.z, U.portalMap.z + p.y, cs.y * from.x + cs.x * from.z);
        dir = vec3(cs.x * dir.x - cs.y * dir.z, dir.y, cs.y * dir.x + cs.x * dir.z);
        col = mix(col, portalView(o, dir), clear * 0.94);
    }
    return mix(col, GLOW * light * 1.3, clamp(0.85 * seam, 0.0, 0.9)) + GLOW * seam * light * (0.3 + 0.5 * open);
}
#endif
