// Tornadoes and waterspouts (D-W43, engine/world/Tornado.*) in front of the scene, for composite.comp. The turning wind
// around them is part of windMeanAt (weather.glsl).

// Middle of the funnel at share h of its height (m from the foot).
vec2 twisterAxis(float h, float high) {
    float t = A.twisterShape.w * 0.11, swing = A.twisterLean.w * 4.0 * h * (1.0 - h);
    return A.twisterLean.xy * high * h * sqrt(h) + swing * vec2(sin(h * 7.0 + t), cos(h * 5.3 + 1.3 * t));
}
// Its radius (m): slim below, a flare that becomes the cloud's lowered base on top.
float twisterRadius(float h) {
    float r0 = A.twisterShape.x, r1 = A.twisterShape.y, up = smoothstep(0.66, 1.0, h);
    return mix(r0, r1, h * h * (0.4 + 0.6 * h)) * (0.85 + 0.15 * smoothstep(0.0, 0.1, h)) + 1.5 * r1 * up * up;
}

// `covered`: 0..1 how much of the scene it hides, `at`: distance (m) of what one sees of it.
vec3 applyTornado(vec3 col, vec3 rd, float dist, float jitter, out float covered, out float at) {
    covered = 0.0;
    at = dist;
    float strength = A.twister.w;
    if (strength <= 0.01 || (U.flags.x & FEATURE_WEATHER) == 0u) return col;
    vec3 camW = cameraWorldMeters(), foot = A.twister.xyz;
    float high = A.clouds.z + 0.06 * A.clouds.w - camW.y - foot.y, water = A.twisterLook.w;
    if (high < 60.0) return col;
    // The cloud it hangs from is lower and darker around it.
    if (dist > 1e8 && rd.y > 0.01) {
        vec2 d = rd.xz * ((foot.y + high) / rd.y) - (A.twisterTop.xy - camW.xz);
        float r = length(d) / mix(650.0, 420.0, water);
        col *= 1.0 - mix(0.55, 0.35, water) * strength * exp(-r * r) * (0.85 + 0.3 * valueNoise2(d / 170.0));
    }
    float r0 = A.twisterShape.x, r1 = A.twisterShape.y, spin = A.twisterShape.w;
    // Dust, or spray over water, around the foot.
    float skirtR = mix(4.6, 5.0, water) * r0 + 6.0, skirtH = mix(3.4, 3.8, water) * r0 + 4.0;
    // The ray's part inside an upright cylinder around everything.
    vec2 top = twisterAxis(1.0, high);
    float wide = 0.5 * length(top) + max(3.4 * r1, skirtR) + A.twisterLean.w * 1.5;
    vec2 o = -(foot.xz + 0.5 * top);
    float a = max(dot(rd.xz, rd.xz), 1e-6), b = dot(o, rd.xz), disc = b * b - a * (dot(o, o) - wide * wide);
    if (disc <= 0.0) return col;
    float s = sqrt(disc), t0 = max((-b - s) / a, 0.0), t1 = min((-b + s) / a, dist), y0 = foot.y - 2.0, y1 = foot.y + high;
    if (abs(rd.y) > 1e-4) {
        float ta = y0 / rd.y, tb = y1 / rd.y;
        t0 = max(t0, min(ta, tb));
        t1 = min(t1, max(ta, tb));
    } else if (y0 > 0.0 || y1 < 0.0) return col;
    if (t1 <= t0) return col;
    float reach = A.twisterShape.z, tip = mix(1.0, -0.3, reach); // share of the height the funnel has come down to
    float dusty = A.twisterLean.z * smoothstep(0.35, 0.95, reach);
    vec3 L = U.sunDir.xyz, sky = skyAmbient(), sun = U.sunColor.rgb * U.sunDir.w * cloudShadow(camW + foot + vec3(0.0, 0.2 * high, 0.0));
    float ahead = max(dot(rd, L), 0.0), phase = 0.35 + 0.8 * ahead * ahead * ahead * ahead;
    vec3 cloud = mix(vec3(0.33, 0.36, 0.41), vec3(0.42, 0.48, 0.56), water), dirt = mix(A.twisterLook.rgb, vec3(0.9, 0.95, 1.0), water);
    float T = 1.0, sum = 0.0, t = t0 + jitter * 2.0;
    vec3 lit = vec3(0.0);
    for (int i = 0; i < 110 && t < t1; ++i) {
        vec3 p = rd * t - foot;
        float h = clamp(p.y / high, 0.0, 1.0);
        vec2 q = p.xz - twisterAxis(h, high);
        float r = length(q), shape = smoothstep(tip, tip + 0.22, h), R = twisterRadius(h) * (0.15 + 0.85 * shape);
        float dTube = max(r - 1.3 * R, (tip - h) * high);
        float dSkirt = dusty > 0.0 ? 0.6 * (length(vec3(q.x, max(p.y, 0.0) * skirtR / skirtH, q.y)) - skirtR) : 1e9;
        float d = min(dTube, dSkirt);
        if (d > 0.0) { // nothing here: on to the next surface
            t += max(0.65 * d, 0.06 * R + 0.3 + 0.002 * t);
            continue;
        }
        float dt = dTube <= 0.0 ? max(0.1 * R, 0.5) : max(0.09 * skirtR, 0.6);
        dt = min(dt * (0.85 + 0.3 * jitter), t1 - t);
        // Streaks wound around the axis: noise in turning coordinates, the inside turns faster.
        float turn = spin * R / max(r, 0.5 * R) + p.y / (2.2 * R + 6.0);
        vec2 e = vec2(cos(turn) * q.x + sin(turn) * q.y, -sin(turn) * q.x + cos(turn) * q.y);
        float n = 0.0, dens = 0.0, dirtShare = 0.0;
        if (dTube <= 0.0) {
            vec2 u = e / R;
            n = 0.6 * valueNoise3(vec3(u * 1.7, p.y / (1.9 * R) + 4.0)) + 0.4 * valueNoise3(vec3(u * 4.2, p.y / (0.8 * R) + 9.0));
            float x = r / R + 0.45 * n, soft = mix(0.3, 0.95, smoothstep(0.7, 1.0, h));
            float body = 1.0 - smoothstep(1.0 - soft, 1.0 + 0.1 * soft, x);
            // A waterspout is a thin tube of droplets one can look through.
            body *= mix(1.0, 0.3 + 0.7 * smoothstep(0.35, 0.8, x), water * (1.0 - smoothstep(0.6, 0.85, h)));
            dens = body * shape * mix(3.6, 2.8, water) / R * (1.0 - 0.45 * smoothstep(0.9, 1.0, h));
            dirtShare = (1.0 - water) * dusty * exp(-9.0 * h);
        }
        if (dSkirt <= 0.0) {
            vec2 u = e / skirtR;
            float m = 0.6 * valueNoise3(vec3(u * 3.0, p.y / (0.5 * skirtH) - 0.05 * abs(spin))) + 0.4 * valueNoise3(vec3(u * 8.0, p.y / (0.2 * skirtH) + 3.0));
            float x = length(vec3(q.x, max(p.y, 0.0) * skirtR / skirtH, q.y)) / skirtR;
            float ring = mix(1.0, smoothstep(0.1, 0.45, r / skirtR), 0.6);
            float add = dusty * ring * (1.0 - smoothstep(0.25, 1.0, x + 0.3 * m)) * smoothstep(-0.5, 0.5, m) * mix(3.6, 4.5, water) / skirtR;
            // Leaves, twigs and clods flying around in it.
            if (water < 0.5 && T > 0.3) add += dusty * 0.9 * smoothstep(0.62, 0.72, valueNoise3(vec3(e.x, p.y - 0.4 * abs(spin), e.y) / 1.3)) * (1.0 - smoothstep(0.5, 1.0, x));
            if (add > 0.0) {
                dirtShare = mix(dirtShare, 1.0, add / (add + dens));
                dens += add;
                n = mix(n, m, add / dens);
            }
        }
        dens *= strength;
        if (dens > 1e-5) {
            float stepT = exp(-dens * dt), side = dot(q, L.xz) / max(r, 0.4 * R);
            // Below a dark cloud most light comes from the sides; streaks and the lee of the sun are darker.
            vec3 light = sky * max(0.66 + 1.25 * n, 0.12) * mix(1.0, 0.72, smoothstep(0.6, 0.95, h)) + sun * phase * (0.6 + 0.4 * side);
            // On top it dissolves into the cloud behind it.
            lit += T * (1.0 - stepT) * mix(light * mix(cloud, dirt, dirtShare), 0.9 * col, smoothstep(0.62, 0.92, h));
            sum += T * (1.0 - stepT) * t;
            T *= stepT;
            if (T < 0.01) break;
        }
        t += dt;
    }
    covered = 1.0 - T;
    if (covered < 1e-3) return col;
    at = sum / covered;
    return col * T + lit;
}
