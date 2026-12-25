#ifndef FARFIELD_GLSL
#define FARFIELD_GLSL
// The land beyond the voxels (D-R27, engine/world/FarField): nested rings of terrain heights around the observer. Positions
// here are meters: x/z relative to the render origin, y above world zero.

const int FAR_N = 256, FAR_MIPS = 7, FAR_WORDS = 2 * FAR_N * FAR_N + 21844; // must match FarRing
const int FAR_MIP_AT[8] = int[](0, 131072, 147456, 151552, 152576, 152832, 152896, 152912);
layout(std430, set = 0, binding = 35) readonly buffer FarFieldBuffer { uint farWords[]; };

float farHeight(int ring, ivec2 i) { return uintBitsToFloat(farWords[ring * FAR_WORDS + 2 * (i.x + i.y * FAR_N)]); }
uint farMaterials(int ring, ivec2 i) { return farWords[ring * FAR_WORDS + 2 * (i.x + i.y * FAR_N) + 1]; }
float farMax(int ring, int level, ivec2 i) { return uintBitsToFloat(farWords[ring * FAR_WORDS + FAR_MIP_AT[level] + i.x + i.y * (FAR_N >> level)]); }

struct FarHit {
    bool hit;
    float t;  // m
    int ring;
    vec2 g;   // position in the ring's cells
};

// First crossing of the height field from `t` on. The ring that covers a place most finely counts.
FarHit farTrace(vec3 ro, vec3 rd, float t, float tMax, int budget) {
    FarHit h;
    h.hit = false;
    h.t = tMax;
    h.ring = 0;
    h.g = vec2(0.0);
    vec2 inv = 1.0 / vec2(abs(rd.x) < 1e-7 ? 1e-7 : rd.x, abs(rd.z) < 1e-7 ? 1e-7 : rd.z);
    for (int r = 0; r < FAR_RINGS; ++r) {
        if (U.farRings[r].w < 0.5) continue;
        float s = U.farRings[r].z;
        // Part of the ray inside this ring (one cell short of its edge).
        vec2 lo = (U.farRings[r].xy + s - ro.xz) * inv, hi = (U.farRings[r].xy + s * float(FAR_N - 2) - ro.xz) * inv;
        vec2 a = min(lo, hi), b = max(lo, hi);
        if (max(a.x, a.y) > t) continue; // starts outside: a coarser ring covers it
        float end = min(min(b.x, b.y), tMax);
        vec2 g0 = (ro.xz - U.farRings[r].xy) / s, gd = rd.xz / s;
        int level = 3;
        float nudge = 0.002 * s;
        while (t < end && budget-- > 0) {
            vec2 g = g0 + gd * (t + nudge);
            ivec2 cell = ivec2(floor(g)) >> level;
            float size = float(1 << level);
            vec2 edge = (vec2(cell) + vec2(greaterThan(rd.xz, vec2(0.0)))) * size;
            vec2 te = (edge - g0) * s * inv;
            float out1 = max(min(min(te.x, te.y), end), t + nudge);
            float y0 = ro.y + rd.y * t, y1 = ro.y + rd.y * out1;
            if (level > 0) {
                if (min(y0, y1) > farMax(r, level, cell)) {
                    t = out1;
                    level = min(level + 1, FAR_MIPS);
                } else --level;
                continue;
            }
            vec4 c = vec4(farHeight(r, cell), farHeight(r, cell + ivec2(1, 0)), farHeight(r, cell + ivec2(0, 1)), farHeight(r, cell + 1));
            if (min(y0, y1) <= max(max(c.x, c.y), max(c.z, c.w))) {
                // Height over the bilinear patch along the ray: a parabola through its start, middle and end.
                vec3 gap;
                for (int k = 0; k < 3; ++k) {
                    float at = mix(t, out1, 0.5 * float(k));
                    vec2 f = clamp(g0 + gd * at - vec2(cell), 0.0, 1.0);
                    gap[k] = ro.y + rd.y * at - mix(mix(c.x, c.y, f.x), mix(c.z, c.w, f.x), f.y);
                }
                float u = -1.0;
                if (gap.x <= 0.0) u = 0.0;
                else {
                    float A2 = 2.0 * (gap.x + gap.z) - 4.0 * gap.y, B = 4.0 * gap.y - 3.0 * gap.x - gap.z, D = B * B - 4.0 * A2 * gap.x;
                    if (D >= 0.0) {
                        float q = -0.5 * (B + (B < 0.0 ? -sqrt(D) : sqrt(D)));
                        float u0 = abs(A2) > 1e-6 ? q / A2 : -1.0, u1 = abs(q) > 1e-6 ? gap.x / q : -1.0;
                        if (u0 >= 0.0 && u0 <= 1.0) u = u0;
                        if (u1 >= 0.0 && u1 <= 1.0 && (u < 0.0 || u1 < u)) u = u1;
                    }
                }
                if (u >= 0.0) {
                    h.hit = true;
                    h.t = mix(t, out1, u);
                    h.ring = r;
                    h.g = g0 + gd * h.t;
                    return h;
                }
            }
            t = out1;
            level = 1;
        }
        t = max(t, end);
        if (t >= tMax || (rd.y > 0.0 && ro.y + rd.y * t > U.farInfo.y)) break;
    }
    return h;
}

// Upward normal of the land, smooth between the samples.
vec3 farNormal(int r, vec2 g) {
    ivec2 i = clamp(ivec2(floor(g)), ivec2(1), ivec2(FAR_N - 3));
    vec2 f = clamp(g - vec2(i), 0.0, 1.0), d = vec2(0.0);
    for (int k = 0; k < 4; ++k) {
        ivec2 o = ivec2(k & 1, k >> 1), q = i + o;
        float w = (o.x == 1 ? f.x : 1.0 - f.x) * (o.y == 1 ? f.y : 1.0 - f.y);
        d += w * vec2(farHeight(r, q + ivec2(1, 0)) - farHeight(r, q - ivec2(1, 0)), farHeight(r, q + ivec2(0, 1)) - farHeight(r, q - ivec2(0, 1)));
    }
    return normalize(vec3(-d.x, 2.0 * U.farRings[r].z, -d.y));
}

// Crowns of a wood that covers `cover` of the ground, seen from above at q (m): xy: tilt of the crown's surface,
// z: brightness of this tree, w: 1 inside a crown.
vec4 farCrown(vec2 q, float cover) {
    const float CELL = 7.0;
    vec2 p = q / CELL;
    ivec2 i = ivec2(floor(p));
    vec4 best = vec4(0.0);
    float top = 0.0;
    for (int k = 0; k < 9; ++k) {
        ivec2 c = i + ivec2(k % 3 - 1, k / 3 - 1);
        vec4 h = vec4(hashF(ivec3(c, 11)), hashF(ivec3(c, 23)), hashF(ivec3(c, 37)), hashF(ivec3(c, 51)));
        if (h.w > cover * 1.25) continue;
        vec2 d = (p - vec2(c) - 0.15 - 0.7 * h.xy) / (0.5 + 0.35 * h.z);
        float dome = (1.0 - dot(d, d)) * (0.6 + 0.4 * h.w); // the highest crown shows
        if (dome > top) top = dome, best = vec4(d, 0.7 + 0.6 * h.z, 1.0);
    }
    return best;
}
#endif
