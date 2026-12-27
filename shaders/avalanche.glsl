// Snow avalanches (D-W50, engine/world/Avalanche.*). The path is a line of nodes down the slope; everything else follows from
// the time each place was reached: the cloud of powder over the flowing snow (composite.comp), the scoured track and the heaped
// snow at its end (raymarch.comp, farfield.comp, snow_surface.comp). Positions: m from the render origin.

struct AvalancheNear {
    float side;    // m from the middle of the path
    float across;  // the same, signed
    float half_;   // m, half the width there
    float along;   // m from the start (< 0 above it)
    float arrival; // s after the slide began
    float speed;   // m/s when the front passed
    float ground;  // m
};
AvalancheNear avalancheNear(vec2 xz, int first, int last) {
    AvalancheNear r;
    float best = 1e30;
    for (int k = first; k < last; ++k) {
        vec4 a = U.avalancheNodes[k], b = U.avalancheNodes[k + 1];
        vec2 e = b.xz - a.xz, q = xz - a.xz;
        float len2 = max(dot(e, e), 1e-3), raw = dot(q, e) / len2, f = clamp(raw, 0.0, 1.0);
        vec2 off = q - e * f;
        float d = dot(off, off);
        if (d >= best) continue;
        best = d;
        vec4 ta = U.avalancheRun[k], tb = U.avalancheRun[k + 1];
        r.side = sqrt(d);
        r.across = (e.x * q.y - e.y * q.x) / sqrt(len2);
        r.half_ = mix(a.w, b.w, f);
        r.along = k == 0 && raw < 0.0 ? raw * sqrt(len2) : mix(ta.x, tb.x, f);
        r.arrival = mix(ta.y, tb.y, f);
        r.speed = mix(ta.z, tb.z, f);
        r.ground = mix(a.y, b.y, f);
    }
    return r;
}

// Height (m) of the powder over a front: fast and wide ones raise the most.
float avalancheHigh(float half_, float speed) { return 4.0 + speed * (0.35 + 0.018 * half_); }

// What it has left on the ground. x: scoured 0..1, y: heaped snow 0..1, z: the crack where the slab broke 0..1.
vec3 avalancheMarks(vec2 xz, float footprint) {
    if (U.avalancheInfo.x < 1.5 || U.avalancheInfo.z <= 0.0) return vec3(0.0);
    vec4 box = U.avalancheMarkBox;
    if (any(lessThan(xz, box.xy)) || any(greaterThan(xz, box.zw))) return vec3(0.0);
    float T = U.avalancheInfo.y, crackTime = U.avalancheLook.w, left = U.avalancheInfo.z;
    AvalancheNear n = avalancheNear(xz, 0, int(U.avalancheInfo.x) - 1);
    // The edge of the slab: a crack that runs across the slope in the last seconds before, a step afterwards.
    vec3 m = vec3(0.0);
    float ragged = 1.6 * valueNoise2(vec2(n.across * 0.22, 3.0)) + 0.5 * valueNoise2(vec2(n.across * 1.1, 9.0));
    float open = smoothstep(-crackTime, -0.3 * crackTime, T), wide = max(0.45, 0.6 * footprint);
    if (n.along < 12.0) m.z = (1.0 - smoothstep(wide, 2.0 * wide, abs(n.along + ragged))) * (1.0 - smoothstep(0.9, 1.0, abs(n.across) / (n.half_ * max(open, 1e-3)))) *
                              min(0.45 / wide, 1.0) * step(1e-3, open) * min(2.0 * left, 1.0);
    if (T <= 0.0 || n.along + ragged < 0.0) return m;
    float edge = n.side / n.half_ + 0.16 * valueNoise2(xz / 11.0) + 0.07 * valueNoise2(xz / 3.1);
    float in_ = (1.0 - smoothstep(0.86, 0.97, edge)) * smoothstep(0.0, 2.0, T - n.arrival) * min(3.0 * left, 1.0);
    float pile = smoothstep(0.72, 0.88, n.along / U.avalancheLook.z + 0.04 * valueNoise2(xz / 14.0));
    // Streaks along the way: clods of harder snow plough furrows.
    float furrow = 0.5 + 0.5 * valueNoise2(vec2(n.across / 2.3, n.along / 60.0));
    m.x = in_ * (1.0 - pile) * (0.45 + 0.55 * furrow);
    m.y = in_ * pile * min(2.0 * left, 1.0);
    return m;
}
// Clods in the heaped snow, 0..1 (1 = top of a block).
float avalancheClods(vec2 worldXZ) {
    // Broken slabs and blocks, large ones among small ones, each with a flat top of its own.
    vec2 warp = 0.35 * vec2(valueNoise2(worldXZ / 0.9), valueNoise2(worldXZ / 0.9 + 17.0));
    float a = hashF(ivec3(ivec2(floor(worldXZ / 1.9 + warp)), 611)), b = hashF(ivec3(ivec2(floor(worldXZ / 0.7 + 1.5 * warp)), 733));
    return clamp(max(a * a, 0.75 * b * b) + 0.12 * valueNoise2(worldXZ / 0.4), 0.0, 1.0);
}
// Shadow of the cloud on the snow beside it, 0..1.
float avalancheShade(vec2 xz) {
    if (U.avalancheLook.y <= 0.0 || U.sunDir.y < 0.05) return 0.0;
    AvalancheNear n = avalancheNear(xz, int(U.avalancheBoxMin.w), int(U.avalancheBoxMax.w));
    float high = 0.45 * avalancheHigh(n.half_, n.speed), since = max(U.avalancheInfo.y - n.arrival, 0.0);
    n = avalancheNear(xz + U.sunDir.xz / max(U.sunDir.y, 0.25) * high, int(U.avalancheBoxMin.w), int(U.avalancheBoxMax.w));
    since = U.avalancheInfo.y - n.arrival;
    if (n.along > U.avalancheInfo.w) return 0.0;
    return (1.0 - smoothstep(0.7, 1.7, n.side / n.half_)) * smoothstep(-0.5, 1.0, since) * exp(-max(since, 0.0) / (1.3 * U.avalancheLook.x)) * step(0.0, n.along + 5.0);
}
// Albedo of the ground after it. `snow`: how much snow the surface shows, 0..1.
vec3 avalancheAlbedo(vec3 albedo, vec3 bare, vec2 worldXZ, vec2 xz, float footprint, float snow) {
    if (U.avalancheInfo.x < 1.5 || any(lessThan(xz, U.avalancheMarkBox.xy)) || any(greaterThan(xz, U.avalancheMarkBox.zw))) return albedo;
    float shade = avalancheShade(xz);
    if (U.sunDir.w > 0.0) albedo *= mix(vec3(1.0), vec3(0.55, 0.62, 0.74), shade); // its shadow takes the sun, not the sky
    vec3 m = avalancheMarks(xz, footprint);
    if (m.x + m.y + m.z <= 0.0) return albedo;
    float patches = smoothstep(0.1, 0.55, m.x * (0.75 + 0.5 * valueNoise2(worldXZ / 5.0))); // down to the ground in places
    albedo = mix(albedo, mix(A.snowSurface.rgb * vec3(0.55, 0.62, 0.73), bare, 0.6 * patches), m.x * snow);
    float clod = mix(avalancheClods(worldXZ), 0.5, smoothstep(0.3, 1.5, footprint)), big = 0.5 + 0.5 * valueNoise2(worldXZ / 6.0);
    albedo = mix(albedo, A.snowSurface.rgb * mix(0.62, 1.0, 0.6 * clod + 0.4 * big), m.y);
    return mix(albedo, vec3(0.14, 0.2, 0.3), 0.85 * m.z);
}

// ---- The cloud ----


// Density (1/m) at p; `d`: a safe step (m) while outside, `up`: share of its height, `lee`: which side faces the sun.
float avalancheCloud(vec3 p, int first, int last, out float d, out float up, out vec3 n) {
    AvalancheNear a = avalancheNear(p.xz, first, last);
    float T = U.avalancheInfo.y, front = U.avalancheInfo.w;
    float ahead = max(a.along - front, 0.0), since = max(T - a.arrival, 0.0), h = p.y - a.ground;
    float grown = 1.0 - exp(-since / 5.0), v = min(a.speed, 40.0);
    float W = a.half_ * (0.85 + 0.75 * grown), H = avalancheHigh(a.half_, v) * (0.55 + 0.95 * grown);
    vec3 q = vec3(a.across / W, max(h, -0.6 * H) / H, max(ahead, max(-a.along, 0.0)) / (0.9 * H));
    float x = length(q);
    up = clamp(h / H, 0.0, 1.0);
    n = q / max(x, 1e-3);
    d = (x - 1.35) * min(W, H);
    if (d > 0.0) return 0.0;
    // Billows roll over the head and lag behind; they grow with the cloud.
    vec3 c = vec3(a.across, h - 1.3 * since, a.along - 0.62 * front - 2.0 * since) / (0.42 * H);
    float n1 = valueNoise3(c), n2 = valueNoise3(c * 2.3 + 7.0), n3 = valueNoise3(c * 5.1 + 19.0);
    float puff = 0.75 * (1.0 - 2.0 * abs(n1)) * 0.5 + 0.3 * n2 + 0.16 * n3;
    float body = smoothstep(1.08, 0.72, x - 0.42 * puff);
    up = clamp(0.8 * up + 0.75 * puff + 0.1, 0.0, 1.0); // the clefts between the billows are dark
    return body * (0.16 * exp(-since / U.avalancheLook.x) + 0.05 * exp(-since / (2.6 * U.avalancheLook.x))) * smoothstep(0.0, 1.5, T);
}

// `covered`: how much of the scene it hides, `at`: distance (m) of what one sees of it.
vec3 applyAvalanche(vec3 col, vec3 rd, float dist, float jitter, out float covered, out float at) {
    covered = 0.0;
    at = dist;
    if (U.avalancheLook.y <= 0.0 || (U.flags.x & FEATURE_WEATHER) == 0u) return col;
    vec3 ro = U.camPos.xyz * U.camPos.w;
    vec3 inv = 1.0 / mix(rd, vec3(1e-6), lessThan(abs(rd), vec3(1e-6)));
    vec3 ta = (U.avalancheBoxMin.xyz - ro) * inv, tb = (U.avalancheBoxMax.xyz - ro) * inv;
    vec3 lo = min(ta, tb), hi = max(ta, tb);
    float t0 = max(max(lo.x, lo.y), max(lo.z, 0.0)), t1 = min(min(hi.x, hi.y), min(hi.z, dist));
    if (t1 <= t0) return col;
    int first = int(U.avalancheBoxMin.w), last = int(U.avalancheBoxMax.w);
    vec3 L = U.sunDir.xyz, sky = skyAmbient();
    float T = 1.0, sum = 0.0, t = t0 + jitter * 2.0, sunlit = -1.0;
    vec3 lit = vec3(0.0);
    float ahead = max(dot(rd, L), 0.0), phase = 0.75 + 0.6 * ahead * ahead * ahead;
    for (int i = 0; i < 90 && t < t1; ++i) {
        vec3 p = ro + rd * t, n;
        float d, up, dens = avalancheCloud(p, first, last, d, up, n);
        if (d > 0.0) {
            t += max(0.7 * d, 1.0 + 0.004 * t);
            continue;
        }
        float dt = min(1.4 + 0.004 * t + 0.6 * jitter, t1 - t);
        dens *= U.avalancheLook.y;
        if (dens > 1e-4) {
            // In the shadow of a mountain? Once per ray, a little above the cloud.
            if (sunlit < 0.0) sunlit = U.sunDir.w <= 0.0 ? 0.0 : U.farInfo.x > 0.5 && farTrace(vec3(p.x, p.y + float(U.origin.y) * U.camPos.w, p.z), L, 60.0, 30000.0, 60).hit ? 0.0 : 1.0;
            float stepT = exp(-dens * dt), side = clamp(0.25 + 1.1 * up + 0.3 * n.y * L.y, 0.0, 1.0);
            vec3 light = sky * (0.4 + 0.8 * up) + U.sunColor.rgb * U.sunDir.w * sunlit * phase * mix(0.08, 0.72, side * side);
            lit += T * (1.0 - stepT) * light * 0.93;
            sum += T * (1.0 - stepT) * t;
            T *= stepT;
            if (T < 0.015) break;
        }
        t += dt;
    }
    covered = 1.0 - T;
    if (covered < 1e-3) return col;
    at = sum / covered;
    float shade = cloudShadow(ro + rd * at + vec3(U.origin.xyz) * U.camPos.w);
    return col * T + mix(lit * 0.55, lit, shade);
}
