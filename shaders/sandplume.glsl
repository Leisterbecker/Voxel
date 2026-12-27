// Banners of sand on the crests of dunes (D-G52, engine/world/SandPlumes.*), for composite.comp. The CPU has carried the
// sand of every crest downwind into a map; here the view ray walks through it, first by blocks of 32 m, then cell
// by cell. The veil is thin (a meter at the edge), so its part of the ray is integrated instead of sampled.
layout(std430, set = 0, binding = 37) readonly buffer SandPlumeBuffer {
    vec4 plumeHead[3]; // xy corner relative to the camera (m), z height 0 relative to the camera, w amount 0..1 (0 = off)
                       // xy corner in the world modulo 4096 m (for the noise), zw direction of the wind
                       // x density per m at the edge, y m the veil reaches from the camera, zw lowest and highest veil (m, rel.)
    uint plumeWords[]; // SandPlumes::Map
};
const int PLUME_SIZE = 256, PLUME_BLOCK = 8, PLUME_BLOCKS = 32;
const float PLUME_CELL = 4.0;

float plumeErf(float x) { return tanh(x * (1.1283 + 0.1 * x * x)); }

// Veil at a point of the map (cells): x height (m, relative to the camera), y density 0..1, z way from the crest (m).
vec3 plumeAt(vec2 c) {
    c = clamp(c, vec2(0.0), vec2(float(PLUME_SIZE) - 1.001));
    ivec2 i = ivec2(c);
    vec2 f = c - vec2(i);
    vec3 sum = vec3(0.0);
    for (int k = 0; k < 4; ++k) {
        ivec2 o = ivec2(k & 1, k >> 1), q = i + o;
        uint w = plumeWords[q.x + q.y * PLUME_SIZE];
        vec2 m = mix(1.0 - f, f, vec2(o));
        float a = float((w >> 16) & 255u) / 255.0 * m.x * m.y;
        sum += vec3(float(w & 0xFFFFu) * 0.05, 1.0, float(w >> 24) * 0.25) * a;
    }
    return sum.y > 1e-4 ? vec3(sum.x / sum.y + plumeHead[0].z, sum.y, sum.z / sum.y) : vec3(0.0);
}

// Sand between t0 and t1 of the ray (optical depth).
float plumeTau(vec3 rd, float t0, float t1, vec2 corner) {
    float t = 0.5 * (t0 + t1);
    vec3 p = rd * t;
    vec3 v = plumeAt((p.xz - corner) / PLUME_CELL);
    if (v.y <= 0.0) return 0.0;
    float thick = 0.5 + 0.12 * v.z; // spreads on its way
    float a = (rd.y * t0 - v.x) / thick, b = (rd.y * t1 - v.x) / thick;
    float body = abs(b - a) < 0.05 ? exp(-0.25 * (a + b) * (a + b)) : 0.8862 * abs(plumeErf(b) - plumeErf(a)) / abs(b - a);
    if (v.y * body * (0.5 / thick) <= 4e-3) return 0.0;
    // Streaks along the wind that run with it, and gusts that let whole stretches of the edge smoke or rest.
    vec2 dir = plumeHead[1].zw, q = p.xz - corner + plumeHead[1].xy - A.snowDrift.xy;
    vec2 f = vec2(dot(q, dir), dot(q, vec2(-dir.y, dir.x)));
    float up = rd.y * t - v.x;
    float streak = valueNoise3(vec3(f / vec2(9.0, 1.8), up / 0.8 + A.volume.w * 0.5));
    if (t < 90.0) streak = mix(0.6 * streak + 0.4 * valueNoise3(vec3(f / vec2(3.0, 0.7), up / 0.4 + A.volume.w * 1.3)), streak, smoothstep(50.0, 90.0, t));
    float gust = valueNoise2(f / vec2(55.0, 24.0));
    float n = smoothstep(-0.45, 0.65, streak) * mix(0.25, 1.35, smoothstep(0.2, 0.75, gust));
    return v.y * body * n * (0.5 / thick) * (t1 - t0);
}

vec3 applySandPlumes(vec3 col, vec3 rd, float dist, float grain) {
    float amount = plumeHead[0].w;
    if (amount <= 1e-3 || (U.flags.x & FEATURE_WEATHER) == 0u) return col;
    vec2 corner = plumeHead[0].xy, h = rd.xz;
    h = mix(h, vec2(1e-5), lessThan(abs(h), vec2(1e-5)));
    vec2 inv = 1.0 / h, a = corner * inv, b = (corner + float(PLUME_SIZE) * PLUME_CELL) * inv;
    vec2 lo = min(a, b), hi = max(a, b);
    float t = max(max(lo.x, lo.y), 0.4), end = min(min(hi.x, hi.y), min(dist, plumeHead[2].y));
    // Only where the ray is as high as any veil of the map.
    if (abs(rd.y) > 1e-4) {
        float ya = plumeHead[2].z / rd.y, yb = plumeHead[2].w / rd.y;
        t = max(t, min(ya, yb)), end = min(end, max(ya, yb));
    }
    if (end <= t) return col;
    float tau = 0.0, first = 0.0;
    const float block = float(PLUME_BLOCK) * PLUME_CELL;
    // Steps that grow with the distance (2 m .. 16 m) and lie at the same distances for every ray, so the blocks that
    // are left out leave no edges in the picture. t(k) = A (e^(B k) - 1).
    const float SA = 60.0, SB = 0.032;
    const float GROW = exp(SB);
    float s1 = SA * exp(SB * (floor(log(1.0 + t / SA) / SB) + grain)) - SA;
    for (int i = 0; i < 100 && tau < 4.0; ++i) {
        float s0 = s1;
        s1 = (s0 + SA) * GROW - SA;
        float s = 0.5 * (s0 + s1);
        if (s0 >= end) break;
        vec2 q = floor((rd.xz * s - corner) / block);
        if (any(lessThan(q, vec2(0.0))) || any(greaterThanEqual(q, vec2(PLUME_BLOCKS)))) continue;
        vec2 next = (corner + (q + step(0.0, h)) * block) * inv;
        float leave = min(next.x, next.y); // of this block
        uint w = plumeWords[PLUME_SIZE * PLUME_SIZE + int(q.x) + int(q.y) * PLUME_BLOCKS];
        float y0 = min(rd.y * s0, rd.y * leave), y1 = max(rd.y * s0, rd.y * leave);
        if ((w & 0xFFFFu) == 0xFFFFu || y1 < float(w & 0xFFFFu) * 0.05 + plumeHead[0].z - 10.0 || y0 > float(w >> 16) * 0.05 + plumeHead[0].z + 10.0) {
            // Nothing here: on to the next block, in whole steps.
            float skip = floor(log((leave + SA) / (s1 + SA)) / SB + 0.5);
            if (skip > 0.0) s1 = (s1 + SA) * exp(SB * skip) - SA;
            continue;
        }
        float d = plumeTau(rd, s0, min(s1, end), corner) * amount * plumeHead[2].x * (1.0 - smoothstep(0.6, 1.0, s / plumeHead[2].y)) * smoothstep(0.4, 3.0, s1);
        first += d * s;
        tau += d;
    }
    if (tau <= 2e-3) return col;
    // Dust in the sun (as in the storm, D-W42): glowing against the light, pale with it.
    vec3 p = cameraWorldMeters() + rd * (first / tau);
    float lit = A.volume.x > 0.5 && (U.flags.x & FEATURE_SHADOWS) != 0u ? sunShadowMapVisibility(p) : 1.0;
    float c = dot(rd, U.sunDir.xyz);
    vec3 sun = U.sunColor.rgb * U.sunDir.w * cloudShadow(p) * lit;
    vec3 src = A.dustColor.rgb * sun * (0.16 + 0.75 * pow(max(c, 0.0), 6.0)) + dustGlow(A.dustHere.x, skyAmbient());
    return mix(src, col, exp(-tau));
}
