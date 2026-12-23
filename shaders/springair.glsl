// Spring air (D-W37), after TAA: dandelion seeds drifting over meadows and pollen glittering against the sun. Petals share
// the grid of the falling leaves (leaves.glsl).

// A seed with its white parachute: a fluffy disc of fine hairs over a stalk with a dark grain, swaying as it sails.
vec4 seedAt(vec3 rd, vec3 p, float phase, float pixelAngle, float sceneT) {
    float t = dot(p, rd);
    if (t < 0.4 || t > sceneT) return vec4(0.0);
    const float R = 0.017;
    float px = t * pixelAngle;
    vec3 off = rd * t - p;
    float d2 = dot(off, off);
    if (d2 > 4.0 * (R + px) * (R + px) + R * R) return vec4(0.0);
    vec3 up = normalize(vec3(0.35 * sin(A.volume.w * 1.3 + phase), 1.0, 0.35 * cos(A.volume.w * 1.1 + phase * 1.7)));
    vec3 side = normalize(cross(rd, up) + 1e-4);
    vec2 q = vec2(dot(off, side), dot(off, cross(side, rd))) / R; // in the image, y along the stalk
    float aa = px / R;
    // Parachute: seen from the side a flat bowl, from below a disc.
    float flat_ = max(abs(dot(rd, up)), 0.35);
    vec2 c = vec2(q.x, (q.y - 0.55) / flat_);
    float r = length(c);
    float hairs = mix(0.45 + 0.55 * abs(sin(atan(c.y, c.x) * 9.0)), 0.7, clamp(aa * 2.5, 0.0, 1.0));
    float bowl = (1.0 - smoothstep(1.0 - 0.6 * aa - 0.15, 1.0 + 0.6 * aa, r)) * hairs * mix(0.35, 0.8, smoothstep(0.0, 0.9, r));
    float stalk = (1.0 - smoothstep(0.03 + 0.3 * aa, 0.05 + 0.8 * aa, abs(q.x))) * step(-0.9, q.y) * step(q.y, 0.5) * min(1.0, 0.08 / max(aa, 0.08));
    float grain = 1.0 - smoothstep(0.1, 0.16 + 0.5 * aa, length(q - vec2(0.0, -0.95)));
    float a = clamp(max(bowl, 0.6 * stalk), 0.0, 1.0) * min(1.0, 1.0 / max(aa * aa * 0.6, 1.0));
    vec3 col = vec3(0.93, 0.92, 0.88);
    if (aa < 0.4 && grain > a) { col = vec3(0.12, 0.08, 0.05); a = grain; }
    return vec4(col, 1.0) * a;
}

vec4 seedsInAir(vec3 rd, float sceneT, float pixelAngle) {
    const float RANGE = 26.0;
    float cell = A.seedOffset.w, range = min(RANGE, sceneT), time = A.volume.w, tCell = 0.0;
    vec3 camW = cameraWorldMeters();
    vec3 oc = mod(camW / cell, float(PRECIP_PERIOD)) - A.seedOffset.xyz;
    vec3 safe = mix(vec3(1e-6), rd, greaterThan(abs(rd), vec3(1e-6))) / cell;
    ivec3 c = ivec3(floor(oc)), stepI = ivec3(sign(safe));
    vec3 tDelta = abs(1.0 / safe), tNext = (vec3(c) + max(vec3(stepI), vec3(0.0)) - oc) / safe;
    vec4 acc = vec4(0.0);
    for (int i = 0; i < 48; ++i) {
        if (tCell > range || acc.a > 0.97) break;
        uint h = precipHash(c, 5u);
        if (hashUnit(h, 0u) < 0.5 * A.springAir.x) {
            vec3 P = (vec3(c) + 0.2 + 0.6 * vec3(hashUnit(h, 1u), hashUnit(h, 2u), hashUnit(h, 3u)) - oc) * cell;
            float ph = 6.2831853 * hashUnit(h, 4u);
            P += 0.22 * vec3(sin(time * 0.7 + ph), 0.8 * sin(time * 0.43 + ph * 2.0), cos(time * 0.6 + ph)); // eddies lift and sink it
            vec4 s = seedAt(rd, P, ph, pixelAngle, range);
            // Few get high above the grass; the camera stands in for the ground.
            s *= (1.0 - smoothstep(0.75 * RANGE, RANGE, tCell)) * (1.0 - smoothstep(3.0, 9.0, P.y));
            if (s.a > 1e-3 && !precipSheltered(camW + P)) {
                float lit = A.volume.x > 0.5 && (U.flags.x & FEATURE_SHADOWS) != 0u ? sunShadowMapVisibility(camW + P) : 1.0;
                float glow = 0.55 + 1.6 * pow(max(dot(rd, U.sunDir.xyz), 0.0), 6.0); // hairs light up against the sun
                s.rgb *= skyAmbient() + U.sunColor.rgb * U.sunDir.w * cloudShadow(camW + P) * lit * glow;
                acc += (1.0 - acc.a) * s;
            }
        }
        if (tNext.x < tNext.y && tNext.x < tNext.z) { tCell = tNext.x; tNext.x += tDelta.x; c.x += stepI.x; }
        else if (tNext.y < tNext.z) { tCell = tNext.y; tNext.y += tDelta.y; c.y += stepI.y; }
        else { tCell = tNext.z; tNext.z += tDelta.z; c.z += stepI.z; }
    }
    return acc;
}

// Pollen: grains far smaller than a pixel, seen only because they scatter the sun forward. Layers of cells across the view.
float pollenGlitter(vec3 rd, float sceneT, float pixelAngle) {
    float forward = pow(max(dot(rd, U.sunDir.xyz), 0.0), 10.0);
    if (forward < 0.02) return 0.0;
    vec3 camW = cameraWorldMeters();
    float time = A.volume.w, sum = 0.0;
    for (int i = 0; i < 9; ++i) {
        float t = 0.9 + 0.75 * float(i);
        if (t > sceneT) break;
        const float CELL = 0.22;
        vec3 w = camW + rd * t;
        vec3 q = mod(camW / CELL, float(PRECIP_PERIOD)) + (rd * t - vec3(A.seedOffset.x, 0.15 * A.seedOffset.y, A.seedOffset.z) * A.seedOffset.w) / CELL;
        ivec3 c = ivec3(floor(q));
        uint h = hash3i(c + ivec3(0, 0, i * 977));
        if (hashUnit(h, 0u) > 0.55 * min(A.springAir.y, 1.8)) continue;
        vec3 at = (vec3(c) + 0.2 + 0.6 * vec3(hashUnit(h, 1u), hashUnit(h, 2u), hashUnit(h, 3u)) - q) * CELL;
        float d = length(at - rd * dot(at, rd)), r = max(0.0011, 0.6 * t * pixelAngle);
        if (d > 2.5 * r) continue;
        float flicker = 0.6 + 0.4 * sin(time * (2.0 + 4.0 * hashUnit(h, 4u)) + 6.28 * hashUnit(h, 5u));
        float lit = A.volume.x > 0.5 && (U.flags.x & FEATURE_SHADOWS) != 0u ? sunShadowMapVisibility(w) : 1.0;
        sum += exp(-(d / r) * (d / r)) * flicker * lit * min(1.0, 0.0022 / r);
    }
    return sum * forward;
}

vec3 applySpringAir(vec3 ldr, ivec2 px, ivec2 size) {
    if (U.season.w <= 0.0 || A.springAir.x + A.springAir.y <= 1e-3 || (U.flags.x & FEATURE_WEATHER) == 0u || U.flags.y != 0u) return ldr;
    float fd = imageLoad(gAlbedo, px).w;
    float sceneT = fd >= 0.0 ? fd * U.camPos.w : 1e9;
    vec3 rd = cameraRayUnjittered(vec2(px), size);
    float pixelAngle = 2.0 * U.camForward.w / float(size.y);
    if (A.springAir.y > 1e-3 && U.sunDir.y > 0.0 && U.sunDir.w > 0.0) {
        float g = pollenGlitter(rd, sceneT, pixelAngle) * cloudShadow(cameraWorldMeters());
        if (g > 1e-3) ldr += (1.0 - ldr) * (1.0 - exp(-vec3(1.0, 0.92, 0.66) * g * 1.6));
    }
    if (A.springAir.x > 1e-3) {
        vec4 acc = seedsInAir(rd, sceneT, pixelAngle);
        if (acc.a > 1e-3) ldr = mix(ldr, aces(acc.rgb / acc.a * U.skyHorizon.w * E.exposure), acc.a);
    }
    return ldr;
}
