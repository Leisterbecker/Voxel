// Blowing snow (D-W34) and sand (D-W42) over the ground, for composite.comp. The wind that carries them: windAt (weather.glsl).

// In strong wind loose snow or sand runs over the ground in low streaks. Coverage (0..1) in front of a surface point at
// distance t: a few steps back along the ray through a layer `high` m high. `speeds`: wind of the first and of full streaks.
float groundDriftCover(vec3 rd, float t, float strength, vec2 speeds, float high) {
    vec3 end = cameraWorldMeters() + rd * t;
    vec3 wind = windAt(end); // incl. gusts: the streaks come and go with them
    float force = smoothstep(speeds.x, speeds.y, length(wind.xz)) * strength;
    if (force <= 1e-3) return 0.0;
    float path = min(min(high / max(-rd.y, 0.05), 6.0), t); // through the layer (m)
    vec2 dir = normalize(wind.xz + vec2(1e-4, 0.0));
    float lit = precipExposure(end + vec3(0.0, 0.05, 0.0));
    // Only over what lies open to the sky: not on walls, the sides of stones or branches below others (D-W49).
    ivec2 cell = precipMapCell(end.xz);
    vec4 m = imageLoad(precipMap, precipMapAddr(cell));
    if (m.w > 0.5 && m.z == precipCellCode(cell)) lit *= precipKind(m.w) == PRECIP_CROWN ? 0.0 : 1.0 - smoothstep(0.15, 0.4, precipTop(m.w) - end.y);
    int drops = 0; // a branch or a lone stone ends on both sides: nothing runs along there
    for (int i = 0; i < 4; ++i) {
        ivec2 q = cell + 3 * ivec2((i & 1) * (i - 2), ((i + 1) & 1) * (i - 1));
        vec4 b = imageLoad(precipMap, precipMapAddr(q));
        if (b.w > 0.5 && b.z == precipCellCode(q) && precipTop(b.w) < end.y - 0.6) ++drops;
    }
    if (drops >= 2) return 0.0;
    if (lit <= 1e-3) return 0.0;
    float tau = 0.0;
    for (int i = 0; i < 4; ++i) {
        float s = path * (float(i) + 0.5) / 4.0;
        vec3 p = end - rd * s;
        float up = clamp(s * max(-rd.y, 0.02) / high, 0.0, 1.0);
        vec2 q = p.xz - A.snowDrift.xy;
        // Noise averaged along the wind: long, thin streaks that need no rotated coordinates.
        float n = 0.0;
        for (int k = 0; k < 5; ++k) n += valueNoise3(vec3((q + dir * (float(k) - 2.0) * 0.4) / 0.4, A.volume.w * 0.7));
        n = n / 3.0 + 0.6 * valueNoise3(vec3(q / 4.0, A.volume.w * 0.15)); // and patches of some meters
        tau += smoothstep(0.0, 0.8, n) * (1.0 - up) * (1.0 - up);
    }
    return (1.0 - exp(-tau * path * 0.8 * force)) * lit * (1.0 - smoothstep(40.0, 90.0, t));
}

// The scene with blowing snow in front of it (composite.comp). Over snow, ice and stone (gray `albedo`),
// not over plants and tree crowns. Sunlit where the layer is, a little darker than the snow below, whose light it takes.
vec3 applySnowDrift(vec3 col, vec3 rd, float t, vec3 albedo) {
    if (A.snowDrift.z <= 1e-3 || (U.flags.x & FEATURE_WEATHER) == 0u || t > 90.0) return col;
    float hi = max(albedo.r, max(albedo.g, albedo.b)), lo = min(albedo.r, min(albedo.g, albedo.b));
    float bare = 1.0 - smoothstep(0.2, 0.4, (hi - lo) / max(hi, 1e-3));
    if (bare <= 0.0) return col;
    float c = 0.8 * groundDriftCover(rd, t, A.snowDrift.z, A.windHere.zw, A.snowDrift.w) * bare;
    if (c <= 1e-3) return col;
    vec3 p = cameraWorldMeters() + rd * max(t - 0.5, 0.0) + vec3(0.0, 0.15, 0.0);
    float lit = A.volume.x > 0.5 && (U.flags.x & FEATURE_SHADOWS) != 0u ? sunShadowMapVisibility(p) : 1.0;
    float glow = 0.4 + 0.8 * pow(max(dot(rd, U.sunDir.xyz), 0.0), 4.0); // brighter against the light
    vec3 light = skyAmbient() + U.sunColor.rgb * U.sunDir.w * cloudShadow(p) * lit * glow;
    return mix(col, A.snowSurface.rgb * light, c);
}

// Sand on the run (D-W42) over dry, open ground, not over plants.
vec3 applySandDrift(vec3 col, vec3 rd, float t, vec3 albedo) {
    if (A.dustColor.w <= 1e-3 || (U.flags.x & FEATURE_WEATHER) == 0u || t > 90.0) return col;
    float open = 1.0 - smoothstep(0.0, 0.05, albedo.g - albedo.r); // red, brown and gray ground
    float c = open > 0.0 ? 0.9 * open * groundDriftCover(rd, t, A.dustColor.w, vec2(6.0, 12.0), 0.4) : 0.0;
    if (c <= 1e-3) return col;
    vec3 p = cameraWorldMeters() + rd * max(t - 0.5, 0.0) + vec3(0.0, 0.15, 0.0);
    float lit = A.volume.x > 0.5 && (U.flags.x & FEATURE_SHADOWS) != 0u ? sunShadowMapVisibility(p) : 1.0;
    float glow = 0.3 + 0.8 * pow(max(dot(rd, U.sunDir.xyz), 0.0), 4.0);
    vec3 light = dustGlow(A.dustHere.x, skyAmbient()) + A.dustColor.rgb * U.sunColor.rgb * U.sunDir.w * cloudShadow(p) * lit * glow;
    return mix(col, 1.2 * light * sqrt(A.dustColor.rgb), c);
}
