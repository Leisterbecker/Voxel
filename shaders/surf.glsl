// Surf (D-R33, engine/world/Surf.*): crests of the swell run over the shallows, break on the edge of the reef and roll on as
// walls of foam. The map says when a crest arrives at a place and what is left of it there; everything else follows
// from the time. Crests stand above the flat water as a height field for the primary ray, the foam is part of waterFace.
layout(std430, set = 0, binding = 38) readonly buffer SurfBuffer {
    vec4 surfHead[3];  // xy corner relative to the render origin (m), z crests since then (modulo 1024), w strength (0 = off)
                       // x s between two crests, y m of the highest, z material of the sea
                       // x m of water thrown up at walls and cliffs per m of the wave, y m of the highest (0 = nowhere here)
    uint surfWords[];  // Surf::Map
};
const int SURF_SIZE = 256;
const float SURF_CELL = 8.0;

struct SurfPoint {
    float time;   // s until a crest arrives, plus whole periods
    float high;   // m, of the crests here
    float breaks; // 0..1
    float foam;   // 0..1, drifting behind the breakers
    float depth;  // m
    float burst;  // 0..1, how hard a crest hits a wall or a cliff here
};
SurfPoint surfAt(vec2 relM) {
    vec2 c = (relM - surfHead[0].xy) / SURF_CELL;
    SurfPoint s = SurfPoint(0.0, 0.0, 0.0, 0.0, 99.0, 0.0);
    if (any(lessThan(c, vec2(0.0))) || any(greaterThanEqual(c, vec2(float(SURF_SIZE - 1))))) return s;
    ivec2 i = ivec2(c);
    vec2 f = c - vec2(i);
    vec4 sum = vec4(0.0);
    for (int k = 0; k < 4; ++k) {
        ivec2 o = ivec2(k & 1, k >> 1);
        int q = 2 * (i.x + o.x + (i.y + o.y) * SURF_SIZE);
        vec2 m = mix(1.0 - f, f, vec2(o));
        s.time += uintBitsToFloat(surfWords[q] & ~15u) * m.x * m.y;
        s.burst += float(surfWords[q] & 15u) / 15.0 * m.x * m.y;
        sum += unpackUnorm4x8(surfWords[q + 1]) * (m.x * m.y);
    }
    s.high = sum.x * 5.0 * surfHead[0].w, s.breaks = sum.y, s.foam = sum.z, s.depth = sum.w * 12.75;
    if (U.seaIceLook.y > 0.5) { // ice on the sea takes the swell away (D-W45)
        float ice = U.seaIce.x + dot(U.seaIce.yz, relM), open = clamp(U.seaIceOpen.x + dot(U.seaIceOpen.yz, relM), 0.0, 1.0);
        float free = mix(1.0, open * open, smoothstep(0.0, 0.05, ice));
        s.high *= free, s.breaks *= free, s.foam *= free, s.burst *= free;
    }
    return s;
}

// 0..1: how close the crests here are to toppling over, or far too high for the water already.
float surfStands(SurfPoint s) { return smoothstep(0.4, 0.8, s.high / max(s.depth, 0.3)); }

// Crest at a place: x height above the flat water (m), y s since it passed (just before it: < 0), z its own strength, w its number.
vec4 surfCrest(SurfPoint s, vec2 worldM) {
    float P = surfHead[1].x;
    // Along the reef a crest comes a little earlier here and later there.
    float phase = -(s.time / P + surfHead[0].z) + 0.22 * (valueNoise2(worldM / 47.0) - 0.5) + 0.05 * (valueNoise2(worldM / 9.0) - 0.5);
    float n = floor(phase + 0.18), age = (phase - n) * P;
    // Swell comes in sets, and no crest is equally high all along.
    float own = (0.6 + 0.4 * hashF(ivec3(int(n) & 1023, 7, 3))) * (0.65 + 0.7 * valueNoise2(worldM / 28.0 + vec2(n * 7.3, n * 3.1)));
    // s: smooth swell, a steep wall where it is about to break and after.
    float steep = max(s.breaks, surfStands(s)), front = mix(0.8, 0.2, steep), back = mix(1.0, 0.85, steep);
    float x = age < 0.0 ? age / front : age / back;
    float h = s.high * own * (age < 0.0 ? exp(-x * x) : 1.0 / (1.0 + x * x * (1.0 + 0.4 * x)));
    return vec4(h, age, own, n);
}
float surfHeightOf(SurfPoint s, vec2 relM) {
    if (s.high < 0.04) return 0.0;
    vec2 w = relM + vec2(U.origin.xz) * U.camPos.w;
    float h = surfCrest(s, w).x;
    if (s.breaks < 0.02 || h < 0.03) return h;
    return h * (1.0 + s.breaks * 0.5 * (valueNoise2(w * 1.7) - 0.5) + s.breaks * 0.4 * (valueNoise2(w * 4.9) - 0.5)); // the tumbling edge
}
float surfHeight(vec2 relM) { return surfHeightOf(surfAt(relM), relM); }

// Light of the sun that passes over the crests to a point `over` m above the flat water (0..1).
float surfShadow(vec2 relM, float over) {
    vec2 toSun = U.sunDir.xz / max(length(U.sunDir.xz), 1e-3);
    float rise = max(U.sunDir.y, 0.06) / max(length(U.sunDir.xz), 1e-3), lit = 1.0;
    float reach = min(1.1 * surfHead[1].y / rise, 12.0);
    for (int i = 1; i <= 6; ++i) {
        float d = reach * (float(i) - 0.5) / 6.0, y = over + 0.12 + d * rise;
        if (y > surfHead[1].y) break;
        lit = min(lit, 1.0 - smoothstep(0.0, 0.25, surfHeight(relM + toSun * d) - y));
    }
    return lit;
}

// First crest in front of tMax along a ray (relative level-0 units); < 0: none.
float surfTrace(vec3 ro, vec3 rd, float tMax) {
    if (surfHead[0].w <= 0.0) return -1.0;
    float vs = U.camPos.w, level = U.seaIceLook.x / vs - float(U.origin.y), top = level + surfHead[1].y / vs;
    if (ro.y < level) return -1.0;
    float t0 = 0.0, t1 = min(tMax, 900.0 / vs);
    if (rd.y < 0.0) t1 = min(t1, (level - ro.y) / rd.y), t0 = max((top - ro.y) / rd.y, 0.0);
    else if (ro.y >= top) return -1.0;
    else if (rd.y > 1e-5) t1 = min(t1, (top - ro.y) / rd.y);
    // Only inside the map.
    vec2 lo = surfHead[0].xy / vs, hi = lo + float(SURF_SIZE - 1) * SURF_CELL / vs, inv = 1.0 / (rd.xz + vec2(equal(rd.xz, vec2(0.0))) * 1e-6);
    vec2 a = (lo - ro.xz) * inv, b = (hi - ro.xz) * inv;
    t0 = max(t0, max(min(a.x, b.x), min(a.y, b.y))), t1 = min(t1, min(max(a.x, b.x), max(a.y, b.y)));
    float t = t0, before = t0;
    bool inside = t0 <= 0.0; // a crest rolling over the camera hides nothing
    for (int i = 0; i < 160 && t < t1; ++i) {
        vec3 p = ro + rd * t;
        vec2 m = p.xz * vs;
        float over = (p.y - level) * vs, step;
        if (t * vs < 45.0) m = (floor(p.xz) + 0.5) * vs; // close by in whole voxels
        SurfPoint s = surfAt(m);
        if (s.high < 0.05) step = 3.0, inside = false;
        else {
            float h = surfHeightOf(s, m);
            if (t * vs < 45.0) h = floor(h / vs + 0.5) * vs;
            if (over >= h) inside = false;
            if (!inside && over < h - 0.01) {
                float near = before, far = t;
                for (int k = 0; k < 5; ++k) {
                    float mid = 0.5 * (near + far);
                    vec3 o = ro + rd * mid;
                    vec2 g = mid * vs < 45.0 ? (floor(o.xz) + 0.5) * vs : o.xz * vs;
                    float z = surfHeight(g);
                    if (mid * vs < 45.0) z = floor(z / vs + 0.5) * vs;
                    if ((o.y - level) * vs < z) far = mid;
                    else near = mid;
                }
                return far;
            }
            step = max(max(0.09, 0.004 * t * vs), 0.5 * abs(over - h));
        }
        before = t;
        t += step / vs;
    }
    return -1.0;
}
