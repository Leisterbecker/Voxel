#ifndef PORTALCOLD_GLSL
#define PORTALCOLD_GLSL
// Cold air through a portal whose target lies in frost (D-R25): flakes blow out of the opening and melt after a few
// meters, a shallow mist creeps over the ground. Drawn over the finished image on the side of the viewer. The hoarfrost on
// the frame and around it: portalFrostAt (weather.glsl). U.portalPos.w = strength.

vec3 portalCold(vec3 ldr, ivec2 px, ivec2 size) {
    float strength = U.portalPos.w;
    if (strength <= 0.01 || U.flags.y != 0u) return ldr;
    float vs = U.camPos.w, t = U.swayTime.x;
    vec3 n = vec3(U.portalAxis.x, 0.0, U.portalAxis.y);
    if (dot(U.camPos.xyz - U.portalPos.xyz, n) < 0.0) n = -n;
    vec3 right = vec3(-n.z, 0.0, n.x);
    vec2 hs = U.portalAxis.zw * vs;
    vec3 rw = cameraRayUnjittered(vec2(px), size), ow = (U.camPos.xyz - U.portalPos.xyz) * vs;
    // In the portal's frame (m): x along the opening, y up, z out of it.
    vec3 rd = vec3(dot(rw, right), rw.y, dot(rw, n)), ro = vec3(dot(ow, right), ow.y, dot(ow, n));
    rd = mix(rd, vec3(1e-5), lessThan(abs(rd), vec3(1e-5)));
    const float REACH = 3.4;
    vec3 lo = vec3(-hs.x - 1.0, -hs.y - 0.6, 0.02), hi = vec3(hs.x + 1.0, hs.y, REACH);
    vec3 a = (lo - ro) / rd, b = (hi - ro) / rd, near = min(a, b), far = max(a, b);
    float fd = imageLoad(gAlbedo, px).w;
    float t0 = max(max(max(near.x, near.y), near.z), 0.05), t1 = min(min(min(far.x, far.y), far.z), fd >= 0.0 ? fd * vs : 1e9);
    if (t0 >= t1) return ldr;
    vec3 day = skyAmbient() + 0.5 * U.sunColor.rgb * U.sunDir.w * cloudShadow(cameraWorldMeters());
    const vec3 GLOW = vec3(0.30, 0.72, 1.0);

    // Mist along the ground, thinner outwards.
    float sum = 0.0;
    for (int i = 0; i < 6; ++i) {
        vec3 p = ro + rd * mix(t0, t1, (float(i) + 0.5) / 6.0);
        float h = (p.y + hs.y + 0.3) / 0.6;
        if (h > 1.0) continue;
        float w = valueNoise3(vec3(p.x * 1.7, p.y * 3.0, p.z * 1.7 - 0.45 * t)) * 0.65 + valueNoise3(vec3(p.x * 4.3, p.y * 6.0, p.z * 4.3 - 0.8 * t)) * 0.35;
        sum += smoothstep(-0.25, 0.6, w) * (1.0 - max(h, 0.0)) * (1.0 - smoothstep(0.5, 2.6, p.z)) * (1.0 - smoothstep(hs.x, hs.x + 0.9, abs(p.x)));
    }
    float mist = (1.0 - exp(-1.3 * sum / 6.0 * (t1 - t0))) * strength;
    vec3 col = day * 0.8 + GLOW * 0.05;

    // Flakes: one in some cells of a grid that travels with the draught.
    const float CELL = 0.2;
    const vec3 DRAUGHT = vec3(0.0, -0.45, 1.05); // m/s
    vec3 oc = (ro + rd * t0 - DRAUGHT * t) / CELL, dir = rd / CELL;
    ivec3 c = ivec3(floor(oc)), stepI = ivec3(sign(dir));
    vec3 tDelta = abs(1.0 / dir), tNext = (vec3(c) + max(vec3(stepI), vec3(0.0)) - oc) / dir;
    float pixel = 2.0 * U.camForward.w / float(size.y), tCell = 0.0, cover = 0.0;
    for (int i = 0; i < 48 && t0 + tCell < t1 && cover < 0.95; ++i) {
        uint h = hash3i(c + ivec3(913, 77, 5));
        vec3 q = vec3(h & 255u, (h >> 8) & 255u, (h >> 16) & 255u) / 255.0;
        float ph = float(h >> 24) * 0.0246;
        q = (vec3(c) + 0.2 + 0.6 * q) * CELL + 0.035 * vec3(sin(2.1 * t + ph), 0.5 * sin(1.7 * t + 2.0 * ph), cos(1.9 * t + ph));
        vec3 p = q + DRAUGHT * t; // where it is now
        // It left the opening at this height and has spread since.
        float from = p.y - DRAUGHT.y / DRAUGHT.z * p.z, spread = 0.28 * p.z;
        float share = smoothstep(0.0, 0.15, p.z) * (1.0 - smoothstep(1.2, REACH, p.z)) * (1.0 - smoothstep(hs.x - 0.2, hs.x + 0.1 + spread, abs(p.x))) *
                      (1.0 - smoothstep(hs.y - 0.3, hs.y + spread, abs(from)));
        if (float((h >> 3) & 1023u) < 1023.0 * 0.75 * share * strength) {
            float s = dot(p - ro, rd);
            if (s > 0.1 && s < t1) {
                float r = mix(0.004, 0.009, float((h >> 13) & 255u) / 255.0), rr = max(r, 0.7 * s * pixel);
                float al = 1.0 - smoothstep(0.5 * rr, 1.2 * rr, length(p - ro - rd * s));
                cover += (1.0 - cover) * al * min(r / rr, 1.0) * 0.9 * smoothstep(0.1, 0.4, s);
            }
        }
        int ax = tNext.x < tNext.y ? (tNext.x < tNext.z ? 0 : 2) : (tNext.y < tNext.z ? 1 : 2);
        tCell = tNext[ax];
        tNext[ax] += tDelta[ax];
        c[ax] += stepI[ax];
    }
    ldr = mix(ldr, aces(col * U.skyHorizon.w * E.exposure), 0.7 * mist);
    return mix(ldr, aces((day * 1.15 + GLOW * 0.25) * U.skyHorizon.w * E.exposure), cover);
}
#endif
