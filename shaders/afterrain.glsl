// After the rain (D-W39): drops from crowns and eaves (after TAA, taa.comp) and steam over wet ground in the sun
// (composite.comp). Both read the precipitation map: the underside water falls from and the height of the surface below
// the sky. State: A.after (engine/world/AfterRain.*).

// A drop falling from the texel's underside. It repeats with a period of its own, so the amount of water only decides
// which cycles bring a drop and nothing jumps while the crown runs dry. `at`: world xz (m), `age`: s since it let go.
bool dripDrop(ivec2 cell, float share, int layer, out vec2 at, out float age) {
    uint h = hash3i(ivec3(cell, 6151 + layer));
    float period = 2.4 + 1.6 * hashUnit(h, 1u);
    float cycleF = A.volume.w / period + hashUnit(h, 2u), cycle = floor(cycleF);
    age = (cycleF - cycle) * period;
    // Drops hang at the tip of a twig or the edge of a tile: the same spot every time.
    at = (vec2(cell) + 0.2 + 0.6 * vec2(hashUnit(h, 3u), hashUnit(h, 4u))) * A.precipMap.x;
    return hashUnit(hash32(h ^ uint(int(cycle)) * 0x85EBCA6Bu), 5u) < share;
}

// How many of a texel's cycles bring a drop (0 = none falls here) and the height (m) it falls from: anywhere under a
// crown, under a roof or an overhang only along the edge.
float dripShare(ivec2 cell, out float from) {
    vec4 t = imageLoad(precipMap, precipMapAddr(cell));
    from = t.y;
    if (t.w < 0.5 || t.z != precipCellCode(cell) || t.y < -1e29) return 0.0;
    int kind = precipKind(t.w);
    if (kind == PRECIP_WATER) return 0.0;
    uint h = hash3i(ivec3(cell, 6133));
    if (kind == PRECIP_CROWN) return hashUnit(h, 1u) < 0.3 ? A.after.x : 0.0;
    for (int i = 0; i < 4; ++i) {
        ivec2 q = cell + ivec2((i & 1) * (i - 2), ((i + 1) & 1) * (i - 1));
        vec4 n = imageLoad(precipMap, precipMapAddr(q));
        if (n.w >= 0.5 && n.z == precipCellCode(q) && n.y < t.y - 0.5 && precipTop(n.w) < t.y - 0.5) return hashUnit(h, 1u) < 0.85 ? min(3.0 * A.after.x, 2.1) : 0.0;
    }
    return 0.0;
}

vec3 applyDrips(vec3 ldr, ivec2 px, ivec2 size) {
    if (A.after.x <= 0.01 || A.precipMap.w < 0.5 || U.flags.y != 0u) return ldr;
    const float RANGE = 16.0, RADIUS = 0.0035;
    float fd = imageLoad(gAlbedo, px).w;
    float sceneT = fd >= 0.0 ? fd * U.camPos.w : 1e9, range = min(sceneT, RANGE);
    vec3 rd = cameraRayUnjittered(vec2(px), size), camW = cameraWorldMeters();
    float pixelAngle = 2.0 * U.camForward.w / float(size.y);
    float flat2 = max(dot(rd.xz, rd.xz), 1e-5), acc = 0.0;
    // Walk the texels below the ray, like the cells of the rain, but in the plane: every texel is one falling column.
    vec2 safe = mix(vec2(1e-5), rd.xz, greaterThan(abs(rd.xz), vec2(1e-5))) / A.precipMap.x, oc = camW.xz / A.precipMap.x;
    ivec2 c = ivec2(floor(oc)), stepI = ivec2(sign(safe));
    vec2 tDelta = abs(1.0 / safe), tNext = (vec2(c) + max(vec2(stepI), vec2(0.0)) - oc) / safe;
    float tCell = 0.0;
    for (int i = 0; i < 80 && tCell < range && acc < 0.95; ++i) {
        float from, share = dripShare(c, from);
        for (int layer = 0; layer < 3 && share > float(layer) * 0.7; ++layer) {
            vec2 at;
            float age;
            if (!dripDrop(c, share - float(layer) * 0.7, layer, at, age)) continue;
            float speed = min(9.81 * age, 9.0);
            float y = from - camW.y - (age < 0.917 ? 4.905 * age * age : 4.13 + 9.0 * (age - 0.917)); // falls, then at its final speed
            float halfLen = 0.004 + speed / 240.0;
            vec2 p = at - camW.xz;
            float s = dot(p, rd.xz) / flat2;
            if (s < 0.3 || s > range) continue;
            float w = s * pixelAngle, r = max(RADIUS, 0.55 * w);
            float side = 1.0 - smoothstep(0.5 * r, r, length(p - rd.xz * s) * sqrt(flat2 / (flat2 + rd.y * rd.y)) );
            float along = 1.0 - smoothstep(halfLen, halfLen + r, abs(rd.y * s - y));
            float cov = side * along * min(RADIUS / r * 1.6, 1.0) * (1.0 - smoothstep(0.6 * RANGE, RANGE, s));
            acc += (1.0 - acc) * cov * 0.85;
        }
        if (tNext.x < tNext.y) { tCell = tNext.x; tNext.x += tDelta.x; c.x += stepI.x; }
        else { tCell = tNext.y; tNext.y += tDelta.y; c.y += stepI.y; }
    }
    // Where a drop of this texel has just hit the surface the pixel shows: a small splash.
    if (fd >= 0.0 && sceneT < 10.0) {
        vec4 pos = imageLoad(gPos[curBuf()], px);
        vec3 w = camW + rd * sceneT;
        float from, age;
        vec2 at;
        ivec2 cell = precipMapCell(w.xz);
        if (pos.w >= 0.0 && normalIndexFromCode(pos.w) == 2) {
            float share = dripShare(cell, from), fall = from - w.y;
            if (share > 0.0 && fall > 0.15 && dripDrop(cell, share, 0, at, age)) {
                age -= fall < 4.13 ? sqrt(fall / 4.905) : 0.917 + (fall - 4.13) / 9.0;
                float k = age / 0.2;
                if (k > 0.0 && k < 1.0) {
                    float foot = sceneT * pixelAngle, ring = abs(length(w.xz - at) - 0.05 * (0.25 + 0.75 * k));
                    acc += (1.0 - acc) * (1.0 - smoothstep(0.5 * max(0.014, 0.8 * foot), max(0.014, 0.8 * foot), ring)) * (1.0 - k * k) * 0.55 * min(1.0, 0.03 / max(foot, 1e-4));
                }
            }
        }
    }
    if (acc <= 1e-3) return ldr;
    // A drop shows the sky and flashes against the sun.
    float glint = 0.2 + 1.2 * pow(max(dot(rd, U.sunDir.xyz), 0.0), 8.0);
    vec3 light = skyAmbient() * 0.6 + U.sunColor.rgb * U.sunDir.w * cloudShadow(camW) * glint;
    return mix(ldr, aces(light * U.skyHorizon.w * E.exposure), acc);
}

// Steam over wet ground in the sun: thin wisps that rise from the patches that are still wet and dissolve at knee height.
vec3 applySteam(vec3 col, vec3 rd, float t, ivec2 px) {
    if (A.after.w <= 0.01 || A.precipMap.w < 0.5 || rd.y > 0.1) return col;
    const float RANGE = 45.0;
    const int N = 12;
    float end = min(t, RANGE), jitter = hashF(ivec3(px, int(uint(U.origin.w) & 63u) + 733));
    vec3 camW = cameraWorldMeters();
    bool shadows = A.volume.x > 0.5 && (U.flags.x & FEATURE_SHADOWS) != 0u;
    float T = 1.0, lit = 0.0;
    for (int i = 0; i < N; ++i) { // from the eye to the surface, close steps near the surface: there the ray is low
        float x = 1.0 - (float(i) + jitter) / float(N), s = end * (1.0 - x * x), ds = end * 2.0 * x / float(N);
        vec3 p = camW + rd * s;
        ivec2 cell = precipMapCell(p.xz);
        vec4 m = imageLoad(precipMap, precipMapAddr(cell));
        if (m.w < 0.5 || m.z != precipCellCode(cell) || precipKind(m.w) != PRECIP_GROUND) continue;
        float h = p.y - precipTop(m.w);
        if (h < -0.1 || h > 2.2) continue;
        float sun = shadows ? sunShadowMapVisibility(vec3(p.x, precipTop(m.w) + 0.1, p.z)) : 1.0;
        if (sun <= 0.0) continue;
        float wet = clamp((A.weather.z - 0.8 * dryingOrder(p.xz)) * 5.0, 0.0, 1.0);
        vec2 q = p.xz - A.windHere.xy * 0.4 * h; // leaning with the wind
        // Banks of several meters, in them wisps that rise and curl.
        float bank = smoothstep(-0.25, 0.5, valueNoise3(vec3(q * 0.17, A.volume.w * 0.03)));
        vec2 curl = 0.35 * vec2(valueNoise3(vec3(q * 0.9, h * 1.1 - A.volume.w * 0.3)), valueNoise3(vec3(q * 0.9 + 31.0, h * 1.1 - A.volume.w * 0.3)));
        q += curl;
        float n = 0.6 * valueNoise3(vec3(q.x * 0.9, h * 1.3 - A.volume.w * 0.4, q.y * 0.9)) +
                  0.4 * valueNoise3(vec3(q.x * 2.3, h * 2.6 - A.volume.w * 0.8, q.y * 2.3 + 17.0));
        float d = wet * sun * bank * smoothstep(-0.1, 0.6, n) * exp(-max(h, 0.0) / 0.5) * (1.0 - smoothstep(0.6 * RANGE, RANGE, s)) * smoothstep(1.0, 4.0, s);
        float stepT = exp(-d * A.after.w * ds * 0.4);
        lit += T * (1.0 - stepT);
        T *= stepT;
    }
    if (lit <= 1e-3) return col;
    float phase = 0.35 + 1.1 * pow(max(dot(rd, U.sunDir.xyz), 0.0), 5.0); // bright against the sun
    return col * T + (skyAmbient() * 0.8 + U.sunColor.rgb * U.sunDir.w * cloudShadow(camW + rd * end) * phase) * lit;
}
