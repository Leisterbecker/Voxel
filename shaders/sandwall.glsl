// The dust of a sandstorm (D-W42) in front of the scene, for composite.comp. The medium: sandstorm.glsl.

// Billows of the front: rounded lumps that hang on it and roll upwards, 0..1. `q`: across, up, behind the front (m).
float dustBillow(vec3 q, float detail) {
    float t = A.dustHere.y;
    vec3 roll = vec3(0.0, -t * 5.0, 0.0);
    float n = 0.55 * (1.0 - abs(valueNoise3((q + roll * 0.6) / 330.0))) + 0.28 * (1.0 - abs(valueNoise3((q + roll) / 125.0 + 17.0)));
    if (detail > 0.0) n += detail * (0.12 * (1.0 - abs(valueNoise3((q + roll * 1.4) / 47.0 + 5.0))) + 0.05 * (1.0 - abs(valueNoise3((q + roll * 2.0) / 17.0 + 9.0))) - 0.085);
    return n + 0.085;
}

// Extinction (1/m) at a point relative to the camera, at distance t along the ray; far away without the small lumps.
float dustDensity(vec3 rel, float t) {
    float beside, s = dustDepth(rel.xz, beside);
    if (beside <= 0.0 || s < -350.0) return 0.0;
    vec3 w = rel + cameraWorldMeters();
    float y = w.y - A.dustShape.w, side = A.dustBody.z + dot(rel.xz, vec2(-A.dust.z, A.dust.y));
    float high = A.dustShape.x * (0.86 + 0.22 * valueNoise2(vec2(side / 900.0, 3.0))), h = max(y, 0.0) / high;
    if (h > 1.3) return 0.0;
    float edge = 1.0, skin = 1.0, top = 1.0 - smoothstep(0.75, 1.0, h);
    if (s < 900.0 || h > 0.5) {
        // The foot runs ahead a little, the crest leans back; lumps push both out and in.
        float b = dustBillow(vec3(side, y, s), 1.0 - smoothstep(2500.0, 7000.0, t));
        float front = s - high * 0.8 * h * h + 30.0 * exp(-40.0 * (h - 0.12) * (h - 0.12)) + 750.0 * (b - 0.72);
        edge = smoothstep(0.0, 45.0, front);
        skin = mix(4.0, 1.0, smoothstep(50.0, 700.0, front)); // the freshly raised dust is the thickest
        top = 1.0 - smoothstep(-0.05, 0.08, h - 0.88 - 1.6 * (b - 0.72));
    }
    if (edge <= 0.0 || top <= 0.0) return 0.0;
    float body = dustBody(s), low = max(body - A.dustBody.y, 0.0) * exp(-max(y, 0.0) / A.dustHere.w);
    if (low > 0.01 && t < 400.0) {
        // Veils that fly past with the wind: the sight opens and closes.
        vec2 q = vec2(side, s); // moves with the storm
        low *= 0.55 + 0.9 * smoothstep(-0.5, 0.6, valueNoise3(vec3(q / vec2(9.0, 26.0), y / 5.0 + A.dustHere.y * 0.25)) + 0.6 * valueNoise3(vec3(q / vec2(35.0, 90.0), A.dustHere.y * 0.05)));
    }
    return A.dust.w * beside * edge * (A.dustShape.z * skin * top * body + A.dustShape.y * low);
}

// `covered`: 0..1 how much of the scene the dust hides, `at`: distance (m) of the dust one sees.
vec3 applySandStorm(vec3 col, vec3 rd, float dist, float jitter, out float covered, out float at) {
    covered = 0.0;
    at = dist;
    if (A.dust.w <= 0.0 || (U.flags.x & FEATURE_WEATHER) == 0u) return col;
    // The part of the ray that can meet dust: below the crest, behind the foremost lumps.
    float top = 1.35 * A.dustShape.x + A.dustShape.w - cameraWorldMeters().y, t0 = 0.0, t1 = min(dist, 16000.0);
    if (rd.y > 1e-4) t1 = min(t1, top / rd.y);
    else if (top < 0.0) t0 = rd.y < -1e-4 ? top / rd.y : 1e9;
    float s0 = A.dust.x + 350.0, k = -dot(rd.xz, A.dust.yz); // depth of the camera, its change along the ray
    if (s0 < 0.0) {
        if (k <= 1e-4) return col;
        t0 = max(t0, -s0 / k);
    } else if (k < -1e-4) t1 = min(t1, s0 / -k + 0.02 * A.dustBody.w); // looking out ahead of the front
    if (t1 <= t0) return col;
    bool within = A.dust.x > -60.0 && t0 <= 0.0;
    t1 = min(t1, t0 + (within ? 3500.0 : 2600.0));
    vec3 L = U.sunDir.xyz, sky = skyAmbient(), sun = U.sunColor.rgb * U.sunDir.w;
    float c = dot(rd, L), phase = 0.75 * phaseHG(c, 0.65) + 0.035;
    // Inside the storm the steps grow from the eye on. From outside, wide steps look for the first lump, then narrow ones
    // go through it: its outline stays free of grain.
    const int N = 48;
    float T = 1.0, sum = 0.0, wide = 75.0, narrow = 16.0, t = t0 + jitter * wide;
    bool found = false;
    vec3 lit = vec3(0.0);
    for (int i = 0; i < N; ++i) {
        float dt = found ? narrow : wide;
        if (within) {
            if (i >= 32) break;
            float u0 = float(i) / 32.0, u1 = float(i + 1) / 32.0;
            t = t0 + (t1 - t0) * pow(mix(u0, u1, jitter), 3.2);
            dt = (t1 - t0) * (pow(u1, 3.2) - pow(u0, 3.2));
        } else if (t >= t1) break;
        vec3 p = rd * t;
        float d = dustDensity(p, t);
        if (!within) {
            if (!found && d > 1e-6) {
                found = true;
                t = max(t - wide, t0) + jitter * narrow;
                continue;
            }
            t += dt;
            if (found) narrow *= 1.09;
        }
        if (d <= 1e-6) continue;
        if (t < 60.0) d *= mix(1.0, 0.06 + 0.94 * precipExposure(p + cameraWorldMeters()), 1.0 - smoothstep(35.0, 60.0, length(p))); // under a roof, in a cave
        float stepT = exp(-d * dt);
        // Light: through the whole slab towards the sun, and past the lumps next to the point.
        float tau = dustTau(p, L), near = 0.0;
        if (A.dust.x < 700.0 || !within) near = dustDensity(p + L * 50.0, 1e4) * 70.0 + dustDensity(p + vec3(0.0, 70.0, 0.0), 1e4) * 50.0;
        vec3 src = A.dustColor.rgb * (sun * exp(-min(tau, 6.0) - near) * phase * 1.6) + dustGlow(tau * max(L.y, 0.06) + 1.5 * near, sky);
        lit += T * (1.0 - stepT) * src;
        sum += T * (1.0 - stepT) * t;
        T *= stepT;
        if (T < 0.004) break; // less than that still shows the horizon and leaves the sun pale
    }
    covered = 1.0 - T;
    if (covered < 1e-3) return col;
    at = sum / covered;
    // What still comes through turns red: the dust takes blue first.
    vec3 through = pow(vec3(T), vec3(0.85, 1.3, 2.0));
    return col * through + lit;
}
