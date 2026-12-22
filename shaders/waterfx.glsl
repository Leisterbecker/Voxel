// Water in motion (D-R10): mist and spray at the foot of waterfalls, churning water in the plunge pool. The streaks
// running down the curtain and the flickering foam are in materialAlbedo (trace.glsl, MAT_FALL / MAT_FOAM).
// The Renderer lists the nearest waterfalls (U.falls, U.fallDirs, count U.waterFx.w) from WorldGenerator::waterfallsNear.

// Foot of waterfall i (relative level-0 units): where the curtain meets the pool, a little downstream of the lip.
vec3 fallFoot(int i) {
    vec4 f = U.falls[i];
    return vec3(f.x, f.y - f.w, f.z) + vec3(U.fallDirs[i].x, 0.0, U.fallDirs[i].y) * (0.4 / U.camPos.w);
}

// Water surface normal stirred up near the foot of a waterfall (upward faces of water, relative level-0 position).
vec3 fallChurnNormal(vec3 p, vec3 n) {
    int count = int(U.waterFx.w);
    if (count == 0 || n.y < 0.5) return n;
    float vs = U.camPos.w;
    vec2 tilt = vec2(0.0);
    for (int i = 0; i < count; ++i) {
        vec3 foot = fallFoot(i);
        float drop = U.falls[i].w * vs, width = U.fallDirs[i].z * vs;
        float reach = 0.6 * width + 0.5 * drop + 1.0; // m
        vec3 d = (p - foot) * vs;
        if (abs(d.y) > 2.0) continue;
        float k = 1.0 - smoothstep(0.0, reach, length(d.xz));
        if (k <= 0.0) continue;
        // Boiling water: two octaves of noise drifting outward from the foot, stronger close to it.
        vec3 w = (p + vec3(U.origin.xyz)) * vs;
        float t = U.swayTime.x;
        vec2 out2 = normalize(d.xz + vec2(1e-3));
        vec3 q = vec3(w.xz * 2.2 - out2 * t * 1.4, t * 1.3).xzy;
        float e = 0.15;
        float n0 = valueNoise3(q);
        vec2 g = vec2(valueNoise3(q + vec3(e, 0.0, 0.0)) - n0, valueNoise3(q + vec3(0.0, 0.0, e)) - n0) / e;
        vec3 q2 = q * 2.7 + 11.0;
        float m0 = valueNoise3(q2);
        g += 0.5 * vec2(valueNoise3(q2 + vec3(e, 0.0, 0.0)) - m0, valueNoise3(q2 + vec3(0.0, 0.0, e)) - m0) / e;
        tilt += g * (0.12 * k * k);
    }
    return normalize(n + vec3(tilt.x, 0.0, tilt.y));
}

// Opacity of the mist of waterfall i along a view ray (relative to the camera, m), up to the scene at sceneT.
float fallMistAlpha(int i, vec3 rd, float sceneT) {
    float vs = U.camPos.w;
    float t = U.swayTime.x;
    float drop = U.falls[i].w * vs, width = U.fallDirs[i].z * vs;
    vec3 foot = (fallFoot(i) - U.camPos.xyz) * vs;
    // Cloud of mist: wide and low at the foot, reaching up the curtain on bigger falls.
    float rh = 0.35 * width + 0.35 * drop + 1.0, rv = 0.55 * drop + 1.0;
    vec3 c = foot + vec3(0.0, 0.25 * rv, 0.0);
    vec3 scale = vec3(1.0 / rh, 1.0 / rv, 1.0 / rh);
    // Ray against the bounding ellipsoid (unit sphere in scaled space, radius 1.6).
    vec3 o = -c * scale, dd = rd * scale;
    float a = dot(dd, dd), b = dot(o, dd), cc = dot(o, o) - 2.56;
    float disc = b * b - a * cc;
    if (disc <= 0.0) return 0.0;
    float sq = sqrt(disc);
    float t0 = max((-b - sq) / a, 0.0), t1 = min((-b + sq) / a, sceneT);
    if (t1 <= t0) return 0.0;
    vec3 camW = cameraWorldMeters();
    const int STEPS = 8;
    float dt = (t1 - t0) / float(STEPS);
    float tau = 0.0;
    for (int s = 0; s < STEPS; ++s) {
        vec3 p = rd * (t0 + (float(s) + 0.5) * dt);
        vec3 e = (p - c) * scale;
        float shape = exp(-2.2 * dot(e, e));
        float rel = (p.y - foot.y) / rv; // height above the foot (fraction of the cloud)
        shape *= exp(-1.5 * max(rel, 0.0)) * smoothstep(-0.3, 0.05, rel);
        if (shape < 1e-3) continue;
        // Billows rising and drifting, finer spray close to the foot.
        vec3 w = p + camW;
        float nBig = valueNoise3(w * 0.45 - vec3(0.0, t * 0.9, 0.0));
        float nFine = valueNoise3(w * 2.3 - vec3(0.0, t * 2.4, t * 0.7));
        tau += U.waterFx.z * shape * max(0.35 + 0.8 * nBig + 0.45 * nFine, 0.0) * dt;
    }
    return 1.0 - exp(-tau);
}

// Pixel of a point relative to the camera (m); false if behind the camera or outside the image.
bool fallProject(vec3 p, ivec2 size, out ivec2 px) {
    float z = dot(p, U.camForward.xyz);
    if (z <= 0.1) return false;
    float tanHalf = U.camForward.w;
    vec2 uv = vec2(dot(p, U.camRight.xyz) / (z * tanHalf * U.camRight.w), dot(p, U.camUp.xyz) / (z * tanHalf));
    px = ivec2(floor((vec2(uv.x, -uv.y) * 0.5 + 0.5) * vec2(size)));
    return all(greaterThanEqual(px, ivec2(0))) && all(lessThan(px, size));
}

// Color of the mist of waterfall i (tone-mapped like the image): lit like its surroundings, so it is bright in the
// sun and dim in a shaded gorge. Average of the image (before TAA) around the foot and up the curtain, a little
// brighter (droplets scatter); the sky's light where none of it is in view.
vec3 fallMistColor(int i, ivec2 size) {
    float vs = U.camPos.w;
    float drop = U.falls[i].w * vs, width = U.fallDirs[i].z * vs;
    vec3 foot = (fallFoot(i) - U.camPos.xyz) * vs;
    vec3 side = normalize(cross(vec3(0.0, 1.0, 0.0), vec3(U.fallDirs[i].x, 0.0, U.fallDirs[i].y) + vec3(1e-4)));
    vec3 pts[5] = vec3[](foot + vec3(0.0, 0.5, 0.0), foot + vec3(0.0, 0.3 * drop, 0.0), foot + vec3(0.0, 0.6 * drop, 0.0),
                         foot + side * (0.5 * width + 1.0), foot - side * (0.5 * width + 1.0));
    vec3 sum = vec3(0.0);
    float n = 0.0;
    for (int k = 0; k < 5; ++k) {
        ivec2 q;
        if (!fallProject(pts[k], size, q)) continue;
        sum += imageLoad(gColor, q).rgb;
        n += 1.0;
    }
    vec3 fallback = aces(skyAmbient() * U.skyHorizon.w * E.exposure);
    vec3 local = n > 0.0 ? sum / n : fallback;
    return min(local * 1.25 + 0.02, vec3(1.0));
}

// Mist composited into the tone-mapped image (after TAA like the rain particles, so it does not trail).
vec3 applyFallMist(vec3 ldr, ivec2 px, ivec2 size) {
    int count = int(U.waterFx.w);
    if (U.flags.y != 0u || count == 0 || U.waterFx.z <= 0.0) return ldr;
    float fd = imageLoad(gAlbedo, px).w; // fog distance (level-0 voxels), -2 sky
    float sceneT = fd >= 0.0 ? fd * U.camPos.w : 1e9;
    vec3 rd = cameraRayUnjittered(vec2(px), size);
    for (int i = 0; i < count; ++i) {
        if (waterIce(U.falls[i].y * U.camPos.w + float(U.origin.y) * U.camPos.w, MAT_FLOWS) >= A.frostRange.z) continue; // frozen
        float a = fallMistAlpha(i, rd, sceneT);
        if (a > 1e-4) ldr = mix(ldr, fallMistColor(i, size), a);
    }
    return ldr;
}
