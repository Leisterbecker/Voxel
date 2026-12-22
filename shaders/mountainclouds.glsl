// Clouds of single mountains (D-W31, engine/world/MountainClouds.*): banner clouds in the lee of steep summits and
// bands clinging to the flanks. A few hundred meters to two kilometers away and in front of the terrain, so they are
// marched per pixel up to the surface (composite.comp) instead of going through the direction map of the cloud layer.

float mountainCell(ivec2 c) {
    int i = c.x + c.y * 48; // MountainClouds::SIZE
    return float((A.mountainHeight[i >> 4][(i >> 2) & 3] >> uint(8 * (i & 3))) & 0xFFu);
}
// Coarse altitude (m) of the ground at world xz; `inside` fades to 0 at the rim of the map.
float mountainGround(vec2 xz, out float inside) {
    vec2 p = (xz - A.mountainGrid.xy) * A.mountainGrid.z;
    vec2 rim = min(p, 47.0 - p);
    inside = clamp(min(rim.x, rim.y) * 0.25, 0.0, 1.0);
    p = clamp(p, vec2(0.0), vec2(46.999));
    ivec2 i = ivec2(p);
    vec2 f = p - vec2(i);
    float v = mix(mix(mountainCell(i), mountainCell(i + ivec2(1, 0)), f.x),
                  mix(mountainCell(i + ivec2(0, 1)), mountainCell(i + ivec2(1, 1)), f.x), f.y);
    return A.mountainRange.x + v * A.mountainRange.y;
}

// Billows 0..1 with more contrast than the plain noise, which clusters around the middle.
float billows(vec3 p, int octaves) { return clamp(0.5 + 0.9 * fbm3(p, octaves), 0.0, 1.0); }

// Middle altitude (m) of band k at world xz: it undulates along the slopes.
const float BAND_SWING = 45.0, BAND_HALF = 34.0;
float bandAltitude(int k) { return A.mountainRange.z + A.mountainRange.w * (k == 0 ? 0.34 : 0.62); }
float bandDensity(vec3 p, int k) {
    vec3 q = p + vec3(A.wind.x, 0.0, A.wind.y);
    float mid = bandAltitude(k) + BAND_SWING * (valueNoise2(q.xz / 700.0 + float(k) * 17.3) * 2.0 - 1.0);
    float v = (p.y - mid) / BAND_HALF;
    v = 1.0 - (v < 0.0 ? v * v * 1.8 : v * v); // flatter below, frayed above
    if (v <= 0.0) return 0.0;
    float inside;
    float gap = p.y - mountainGround(p.xz, inside);
    // Only near the slope; the open air over the valley stays clear.
    float near = inside * (1.0 - smoothstep(20.0, 120.0, gap));
    if (near <= 0.0) return 0.0;
    float strength = A.mountainGrid.w;
    float patches = smoothstep(0.6 - 0.45 * strength, 0.95 - 0.45 * strength, valueNoise2(q.xz / 330.0 + float(k) * 5.1 + 40.0));
    if (patches <= 0.0) return 0.0;
    float n = billows(q / vec3(75.0, 26.0, 75.0), 4);
    // Wisps rather than a deck: soft edges, thin enough to see the slope through.
    return 0.4 * smoothstep(0.0, 0.5, v * near * patches - 0.8 * (1.0 - n));
}

// Banner of summit k: starts just behind the summit, widens and frays downwind.
float bannerDensity(vec3 p, vec4 peak, vec2 dir) {
    vec2 h = p.xz - peak.xz;
    float len = A.mountainWind.x * (0.55 + 0.45 * peak.w * A.mountainWind.y);
    float along = dot(h, dir), s = along / len;
    if (s < -0.04 || s > 1.0) return 0.0;
    vec3 flow = vec3(along + dot(A.wind.xy, dir), p.y, dot(h, vec2(-dir.y, dir.x)));
    float r = mix(38.0, 125.0, sqrt(max(s, 0.0)));
    float wave = (valueNoise2(vec2(flow.x / 240.0, peak.x * 0.01)) * 2.0 - 1.0) * 45.0 * s;
    vec2 c = vec2(flow.z + wave, (p.y - (peak.y - 0.35 * r + 30.0 * s)) * 1.25);
    float body = 1.0 - length(c) / r;
    if (body <= 0.0) return 0.0;
    // Torn into streaks along the wind, more of them towards the end.
    float n = billows(flow / vec3(130.0, 34.0, 42.0), 4);
    float d = min(body * 1.6, 1.0) * (1.0 - 0.7 * s * s) - (0.5 + 0.75 * s) * (1.0 - n);
    return smoothstep(0.0, 0.4, d) * smoothstep(-0.04, 0.02, s) * mix(1.0, 0.4, s) * A.mountainWind.y;
}

// Share of the direct light at p that passes the mountains (soft: the ground is coarse) and the cloud layer.
float mountainSun(vec3 p, vec3 L) {
    float lit = cloudShadow(p);
    for (int i = 1; i <= 5; ++i) {
        float t = 70.0 * float(i * i), inside;
        float g = p.y + L.y * t - mountainGround(p.xz + L.xz * t, inside);
        lit *= mix(1.0, smoothstep(-90.0, 30.0 + 0.05 * t, g), inside);
    }
    return lit;
}

// One stretch of the ray through a band (k = 0, 1) or a banner (peak k - 2) in front of what `acc` holds so far.
void marchMountainCloud(inout vec3 col, vec3 rd, vec3 camW, float t0, float t1, int k, float jitter, vec3 amb) {
    int N = k < 2 ? 18 : 22; // banners are fine streaks
    vec2 dir = normalize(A.windMean.xy + vec2(1e-4, 0.0));
    vec3 Ld = U.sunDir.xyz;
    float T = 1.0, sigmaMax = A.cloudMapParams.z, tauL = 0.0, wSum = 0.0, tMean = 0.0;
    for (int i = 0; i < N; ++i) {
        // Even steps in sqrt(t): dense near the camera.
        float a = (float(i) + jitter) / float(N), s0 = sqrt(t0), s1 = sqrt(t1);
        float u = mix(s0, s1, a), t = u * u, dt = 2.0 * u * (s1 - s0) / float(N);
        vec3 p = camW + rd * t;
        float d = k < 2 ? bandDensity(p, k) : bannerDensity(p, A.mountainPeaks[k - 2], dir);
        d *= 1.0 - smoothstep(0.7, 0.95, length(rd.xz) * t / A.mountainWind.z);
        if (d <= 0.0) continue;
        float sT = exp(-d * sigmaMax * dt), w = T * (1.0 - sT);
        // Density a little towards the light: bright side, grey side.
        vec3 pl = p + Ld * 35.0;
        tauL += w * sigmaMax * (k < 2 ? 90.0 : 70.0) * (d + (k < 2 ? bandDensity(pl, k) : bannerDensity(pl, A.mountainPeaks[k - 2], dir)));
        wSum += w;
        tMean += w * t;
        T *= sT;
        if (T < 0.02) break;
    }
    if (wSum <= 0.001) return;
    float tau = tauL / wSum, c = dot(rd, Ld);
    vec3 light = U.sunColor.rgb * U.sunDir.w * mountainSun(camW + rd * (tMean / wSum), Ld);
    // Like the cloud layer (marchClouds): scattering octaves plus the diffuse rest.
    vec3 lit = vec3(0.0);
    float aK = 1.0, bK = 1.0, g = 0.75;
    for (int j = 0; j < 3; ++j) {
        lit += light * (aK * mix(phaseHG(c, -0.2 * bK), phaseHG(c, g), 0.7) * exp(-bK * tau));
        aK *= 0.55, bK *= 0.3, g *= 0.5;
    }
    lit += light * (A.cloudLight.x / (4.0 * PI)) * exp(-A.cloudLight.y * tau);
    col = col * T + (lit + amb) * (1.0 - T);
}

vec3 applyMountainClouds(vec3 col, vec3 rd, float dist, ivec2 px) {
    if ((U.flags.x & FEATURE_WEATHER) == 0u || max(A.mountainGrid.w, A.mountainWind.y) <= 0.01) return col;
    vec3 camW = cameraWorldMeters();
    // Interleaved gradient noise, shifted by the golden ratio every frame: neighbours and frames sample evenly spread
    // offsets, so the temporal anti-aliasing averages the steps away.
    float jitter = fract(52.9829189 * fract(dot(vec2(px), vec2(0.06711056, 0.00583715))) + float(uint(U.origin.w) & 63u) * 0.6180340);
    vec3 amb = mix(skyViewRadiance(vec3(0.0, 1.0, 0.0)), skyViewRadiance(normalize(vec3(rd.x, 0.05, rd.z) + vec3(1e-4, 0.0, 0.0))), 0.4);
    amb = mix(amb * 0.95, cloudAmbient(), A.clouds.x * A.clouds.y);
    float reach = min(dist, A.mountainWind.z); // no clouds beyond the visible terrain
    if (A.mountainWind.y > 0.01) {
        vec2 dir = normalize(A.windMean.xy + vec2(1e-4, 0.0));
        float len = A.mountainWind.x;
        for (int k = 0; k < 6; ++k) { // farthest first
            vec4 peak = A.mountainPeaks[k];
            if (peak.w <= 0.0) break;
            vec3 m = vec3(peak.x + dir.x * len * 0.48, peak.y - 30.0, peak.z + dir.y * len * 0.48) - camW;
            float R = 0.5 * len + 60.0, b = dot(m, rd), disc = b * b - dot(m, m) + R * R;
            if (disc <= 0.0) continue;
            float t0 = max(b - sqrt(disc), 0.0), t1 = min(b + sqrt(disc), reach);
            if (t1 > t0) marchMountainCloud(col, rd, camW, t0, t1, k + 2, jitter, amb);
        }
    }
    if (A.mountainGrid.w > 0.01) {
        // The farther band first: the lower one, seen from above both.
        bool above = camW.y > 0.5 * (bandAltitude(0) + bandAltitude(1));
        for (int o = 0; o < 2; ++o) {
            int k = (o == 0) == above ? 0 : 1;
            float lo = bandAltitude(k) - BAND_SWING - BAND_HALF, hi = bandAltitude(k) + BAND_SWING + BAND_HALF;
            float t0 = 0.0, t1 = reach;
            if (abs(rd.y) > 1e-4) {
                float ta = (lo - camW.y) / rd.y, tb = (hi - camW.y) / rd.y;
                t0 = max(min(ta, tb), 0.0);
                t1 = min(max(ta, tb), reach);
            } else if (camW.y < lo || camW.y > hi) continue;
            if (t1 > t0) marchMountainCloud(col, rd, camW, t0, t1, k, jitter, amb);
        }
    }
    return col;
}
