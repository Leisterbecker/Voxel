// Spray over the breakers (D-R33, surf.glsl), for composite.comp: thrown up where a crest topples, torn off by the wind.
#include "surf.glsl"

// Water thrown up where a crest hits a wall or a cliff (D-G57): it shoots up in jets, opens into a veil and falls back.
float surfPlume(SurfPoint s, vec2 w, float over) {
    vec4 c = surfCrest(s, w);
    float reach = surfHead[2].x * s.high * c.z * (0.45 + 0.9 * valueNoise2(w / 3.1 + vec2(c.w * 5.1, c.w * 2.3))) * smoothstep(0.05, 0.6, s.burst); // m, higher here and lower there
    if (reach < 0.4 || c.y < 0.0) return 0.0;
    float v = sqrt(19.6 * reach), rise = v * c.y - 4.9 * c.y * c.y; // thrown as a whole
    float top = c.y < v / 9.8 ? rise : mix(reach, max(rise, 0.0), 0.75); // the finest of it hangs longer
    if (over > top || top < 0.1) return 0.0;
    vec3 q = vec3(w.x, over - rise, w.y);
    float n = valueNoise3(q * vec3(1.3, 0.5, 1.3) + c.w * 3.7) * 0.55 + valueNoise3(q * vec3(4.7, 2.6, 4.7)) * 0.45;
    float edge = 1.0 - smoothstep(0.35, 1.0, over / top);
    return smoothstep(0.62 - 0.5 * edge, 0.85 - 0.5 * edge, n) * exp(-c.y * 0.6);
}

vec3 applySurfSpray(vec3 col, vec3 rd, float dist, float grain) {
    if (surfHead[0].w <= 0.0) return col;
    float vs = U.camPos.w, level = U.seaIceLook.x - cameraWorldMeters().y; // m, relative to the camera
    float top = level + max(2.6 * surfHead[1].y + 1.0, surfHead[2].y), t0 = 0.3, t1 = min(dist, 500.0);
    if (abs(rd.y) > 1e-4) {
        float a = level / rd.y, b = top / rd.y;
        t0 = max(t0, min(a, b)), t1 = min(t1, max(a, b));
    } else if (level > 0.0 || top < 0.0) return col;
    // Inside the map.
    vec2 cam = U.camPos.xz * vs, lo = surfHead[0].xy - cam, hi = lo + float(SURF_SIZE - 1) * SURF_CELL;
    vec2 h = mix(rd.xz, vec2(1e-5), lessThan(abs(rd.xz), vec2(1e-5))), a = lo / h, b = hi / h;
    t0 = max(t0, max(min(a.x, b.x), min(a.y, b.y))), t1 = min(t1, min(max(a.x, b.x), max(a.y, b.y)));
    if (t1 <= t0) return col;
    vec2 wind = windMeanAt((U.camPos.xz + vec2(U.origin.xz)) * vs);
    float gust = smoothstep(4.0, 16.0, length(wind)), time = U.swayTime.x;
    float tau = 0.0, first = 0.0, t = t0 + grain * (0.3 + 0.03 * t0);
    for (int i = 0; i < 90 && t < t1 && tau < 3.0; ++i) {
        float dt = 0.3 + 0.03 * t;
        vec3 p = rd * t;
        float over = p.y - level;
        vec2 m = cam + p.xz;
        float plume = 0.0;
        if (surfHead[2].y > 0.0) {
            vec2 at = m - wind * 0.03 * over;
            SurfPoint b = surfAt(at);
            if (b.burst > 0.04 && over < 1.9 * surfHead[2].x * b.high) plume = 2.5 * surfPlume(b, at + vec2(U.origin.xz) * vs, over) * dt * (1.0 - smoothstep(300.0, 500.0, t)), tau += plume, first += plume * t;
        }
        if (over > 2.6 * surfHead[1].y + 1.0) { // only thrown up water reaches so high
            t += plume > 0.0 ? dt : max(dt, 4.0);
            continue;
        }
        // The wind bends the veil over: what hangs higher left its crest earlier.
        SurfPoint s = surfAt(m - wind * 0.12 * over);
        if (s.breaks < 0.03 || s.high < 0.15) {
            t += plume > 0.0 ? dt : max(dt, 4.0);
            continue;
        }
        vec2 w = m + vec2(U.origin.xz) * vs;
        vec4 c = surfCrest(s, w);
        float reach = s.high * c.z * mix(0.8, 1.4, gust) + 0.35; // m over the crest
        float up = exp(-max(over - 0.8 * c.x, 0.0) / (0.55 * reach)) * smoothstep(-0.25, 0.05, c.y) * exp(-max(c.y, 0.0) / mix(0.5, 1.1, gust));
        if (up > 0.01) {
            vec3 q = vec3(w.x - wind.x * time * 0.5, over - 0.9 * time, w.y - wind.y * time * 0.5);
            float n = valueNoise3(q * vec3(1.9, 2.4, 1.9)) * 0.5 + valueNoise3(q * vec3(6.1, 7.0, 6.1) + 7.0) * 0.5;
            float d = 1.1 * s.breaks * c.z * up * smoothstep(0.3, 0.65, n) * dt * (1.0 - smoothstep(300.0, 500.0, t));
            tau += d, first += d * t;
        }
        t += dt;
    }
    if (tau < 2e-3) return col;
    vec3 at = cameraWorldMeters() + rd * (first / tau);
    float c = max(dot(rd, U.sunDir.xyz), 0.0);
    vec3 sun = U.sunColor.rgb * U.sunDir.w * cloudShadow(at);
    vec3 light = 0.7 * skyAmbient() + sun * (0.3 + 0.9 * pow(c, 5.0));
    return mix(light, col, exp(-tau));
}
