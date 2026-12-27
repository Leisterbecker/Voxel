// Banners of sand on the crests of dunes (D-G52, engine/world/SandPlumes.*), for composite.comp. The CPU has carried the
// sand of every crest downwind into a map; here the view ray walks through it, first by blocks of 32 m, then cell
// by cell. The veil is thin (a meter at the edge), so its part of the ray is integrated instead of sampled.
layout(std430, set = 0, binding = 37) readonly buffer SandPlumeBuffer {
    vec4 plumeHead[3]; // xy corner relative to the camera (m), z height 0 relative to the camera, w amount 0..1 (0 = off)
                       // xy corner in the world modulo 4096 m (for the noise), zw direction of the wind
                       // x density per m at the edge, y m the veil reaches from the camera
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
    if (body <= 2e-3) return 0.0;
    // Streaks along the wind that run with it, and gusts that let whole stretches of the edge smoke or rest.
    vec2 dir = plumeHead[1].zw, q = p.xz - corner + plumeHead[1].xy - A.snowDrift.xy;
    vec2 f = vec2(dot(q, dir), dot(q, vec2(-dir.y, dir.x)));
    float streak = 0.6 * valueNoise3(vec3(f / vec2(9.0, 1.8), (rd.y * t - v.x) / 0.8 + A.volume.w * 0.5)) + 0.4 * valueNoise3(vec3(f / vec2(3.0, 0.7), (rd.y * t - v.x) / 0.4 + A.volume.w * 1.3));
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
    if (end <= t) return col;
    float tau = 0.0, first = 0.0;
    const float block = float(PLUME_BLOCK) * PLUME_CELL;
    for (int i = 0; i < 40 && t < end && tau < 4.0; ++i) {
        vec2 c = (rd.xz * (t + 0.01) - corner) / block;
        ivec2 q = clamp(ivec2(floor(c)), ivec2(0), ivec2(PLUME_BLOCKS - 1));
        vec2 next = (corner + (vec2(q) + step(0.0, h)) * block) * inv;
        float t1 = min(max(min(next.x, next.y), t + 0.02), end);
        uint w = plumeWords[PLUME_SIZE * PLUME_SIZE + q.x + q.y * PLUME_BLOCKS];
        if ((w & 0xFFFFu) != 0xFFFFu) {
            float y0 = min(rd.y * t, rd.y * t1), y1 = max(rd.y * t, rd.y * t1);
            float low = float(w & 0xFFFFu) * 0.05 + plumeHead[0].z - 8.0, high = float(w >> 16) * 0.05 + plumeHead[0].z + 8.0;
            if (y1 > low && y0 < high) {
                // Steps of about a cell; the grain hides where they end.
                int n = clamp(int(ceil((t1 - t) * length(rd.xz) / 3.0)), 1, 16);
                float dt = (t1 - t) / float(n);
                for (int k = 0; k < n; ++k) {
                    float s = t + dt * float(k), d = plumeTau(rd, s, s + dt, corner);
                    d *= amount * plumeHead[2].x * (1.0 - smoothstep(0.6, 1.0, (s + dt * grain) / plumeHead[2].y)) * smoothstep(0.4, 3.0, s + dt);
                    first += d * (s + 0.5 * dt);
                    tau += d;
                }
            }
        }
        t = t1;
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
