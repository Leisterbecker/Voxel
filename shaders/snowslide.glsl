// Snow sliding off the trees (D-W49), after TAA like the drops. Now and then a branch lets go of its load: lumps fall ahead, a
// cloud of powder sinks after them and drifts with the wind. Gusts and thaw bring down more (U.treeSnow.zw).
// A grid of cells; a few of them hold a falling load at any time, everything about it is a function of the time.

// Where in a cell a load comes down: only if a crown stands there. Returns the height (m) it falls from.
bool slideSource(vec2 at, out float top) {
    uint m = crownOver(at, top);
    if (m != 0u) { // deciduous, also when bare: from the upper branches
        top -= 0.8;
        return true;
    }
    ivec2 cell = precipMapCell(at);
    vec4 t = imageLoad(precipMap, precipMapAddr(cell));
    top = precipTop(t.w);
    return t.w > 0.5 && t.z == precipCellCode(cell) && precipKind(t.w) == PRECIP_CROWN;
}

vec3 applySnowSlides(vec3 ldr, ivec2 px, ivec2 size) {
    float most = U.treeSnow.z + U.treeSnow.w;
    if (most <= 1e-4 || A.precipMap.w < 0.5 || U.flags.y != 0u || (U.flags.x & FEATURE_WEATHER) == 0u) return ldr;
    const float RANGE = 55.0, CELL = 6.0;
    const int LAYERS = 3;
    float fd = imageLoad(gAlbedo, px).w;
    float sceneT = fd >= 0.0 ? fd * U.camPos.w : 1e9, range = min(sceneT, RANGE);
    vec3 rd = cameraRayUnjittered(vec2(px), size), camW = cameraWorldMeters();
    float flat2 = max(dot(rd.xz, rd.xz), 1e-4);
    vec2 wind = A.windHere.xy;
    float speed = length(wind), carry = min(0.45 * speed, 4.0); // m/s the powder drifts
    vec2 dir = speed > 0.1 ? wind / speed : vec2(1.0, 0.0), side = vec2(-dir.y, dir.x);
    float life = min(4.0, 4.6 / max(carry, 0.1)); // it dissolves before it leaves its cell
    // Cells lie along the wind: a load starts at their windward end.
    vec2 o = vec2(dot(camW.xz, dir), dot(camW.xz, side)) / CELL, r = vec2(dot(rd.xz, dir), dot(rd.xz, side)) / CELL;
    r = mix(vec2(1e-6), r, greaterThan(abs(r), vec2(1e-6)));
    ivec2 c = ivec2(floor(o)), stepI = ivec2(sign(r));
    vec2 tDelta = abs(1.0 / r), tNext = (vec2(c) + max(vec2(stepI), vec2(0.0)) - o) / r;
    float tCell = 0.0, acc = 0.0;
    vec3 sum = vec3(0.0);
    for (int i = 0; i < 24 && tCell < range && acc < 0.95; ++i) {
        for (int layer = 0; layer < LAYERS; ++layer) {
            uint h0 = hash3i(ivec3(c, 7411 + layer));
            float period = 6.0 + 5.0 * hashUnit(h0, 0u), cycleF = A.volume.w / period + hashUnit(h0, 1u), age = fract(cycleF) * period;
            if (age > life) continue;
            uint h = hash32(h0 ^ uint(int(floor(cycleF))) * 0x85EBCA6Bu);
            float dice = hashUnit(h, 2u);
            if (dice > most) continue;
            vec2 q = (vec2(c) + vec2(0.1 + 0.06 * hashUnit(h, 3u), 0.18 + 0.64 * hashUnit(h, 4u))) * CELL;
            vec2 at = dir * q.x + side * q.y;
            float top;
            if (!slideSource(at, top)) continue;
            if (dice > U.treeSnow.z + U.treeSnow.w * smoothstep(5.0, 12.0, length(windAt(vec3(at.x, top, at.y)).xz))) continue;
            top -= 1.5 * hashUnit(h, 5u);
            // Lumps at 5 m/s ahead (0), the last powder sinks slowly (1).
            float yHead = top - (age < 0.5 ? 4.9 * age * age : 1.225 + 4.9 * (age - 0.5)), yTail = top - 0.8 * age;
            vec2 rel = at - camW.xz, axis = rel + dir * (0.6 * carry * age);
            float s = 0.0, y = 0.0, k = 0.0;
            for (int j = 0; j < 2; ++j) { // closest to the leaning axis
                s = dot(axis, rd.xz) / flat2;
                y = camW.y + rd.y * s;
                k = clamp((y - yHead) / max(yTail - yHead, 0.05), 0.0, 1.0);
                axis = rel + dir * (carry * age * mix(0.3, 1.0, sqrt(k)));
            }
            if (s < 0.6 || s > range + 1.0) continue;
            // Billows: the cloud is torn by eddies as wide as itself, they sink and drift with it.
            vec3 p = vec3(rd.xz * s - rel - dir * (carry * age), y - top + 0.8 * age).xzy + float(h & 255u);
            vec2 off = rd.xz * s - axis + (0.25 + 0.2 * age) * vec2(valueNoise3(p * 1.3), valueNoise3(p * 1.3 + 19.0));
            float big = 0.6 + 0.7 * hashUnit(h, 6u), wide = big * mix(0.3, 0.45 + 0.6 * (1.0 - exp(-0.7 * age)), k);
            float dens = exp(-dot(off, off) / (wide * wide)) * smoothstep(yHead - 0.25, yHead + 0.1, y) * (1.0 - smoothstep(yTail - 0.1, yTail + 0.4 * big, y));
            if (dens < 0.01) continue;
            float soft = 0.5 + 0.5 * valueNoise3(p * 2.6), grain = 0.5 + 0.5 * valueNoise3(p * 16.0);
            float lumps = smoothstep(0.62, 0.8, grain) * (1.0 - 0.7 * k) * (1.0 - smoothstep(15.0, 40.0, s));
            float a = clamp(dens * (0.12 + 1.5 * soft * soft + lumps) / (1.0 + 0.5 * age), 0.0, 1.0) * (1.0 - smoothstep(0.55 * life, life, age));
            a *= smoothstep(0.6, 1.8, s) * (1.0 - smoothstep(0.7 * RANGE, RANGE, s)) * smoothstep(-0.7 * wide, 0.7 * wide, sceneT - s);
            vec3 w = camW + rd * s;
            float lit = A.volume.x > 0.5 && (U.flags.x & FEATURE_SHADOWS) != 0u ? sunShadowMapVisibility(w) : 1.0;
            float phase = 0.5 + 0.9 * pow(max(dot(rd, U.sunDir.xyz), 0.0), 6.0); // sparkles against the sun
            sum += (1.0 - acc) * a * U.sunColor.rgb * U.sunDir.w * cloudShadow(w) * lit * phase;
            acc += (1.0 - acc) * a;
        }
        if (tNext.x < tNext.y) { tCell = tNext.x; tNext.x += tDelta.x; c.x += stepI.x; }
        else { tCell = tNext.y; tNext.y += tDelta.y; c.y += stepI.y; }
    }
    if (acc <= 2e-3) return ldr;
    // The sky lights it like the snow on the ground.
    vec3 sky = skyColor(vec3(0.0, 1.0, 0.0), 0.0);
    for (int i = 0; i < 3; ++i) sky += skyColor(vec3(0.8 * cos(2.0944 * float(i)), 0.6, 0.8 * sin(2.0944 * float(i))), 0.0);
    sum = A.snowSurface.rgb * (sum / acc + 0.25 * sky * U.sunColor.w * U.lighting.y);
    return mix(ldr, aces(sum * U.skyHorizon.w * E.exposure), acc);
}
