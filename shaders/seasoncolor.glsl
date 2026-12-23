// Colors over the year (D-R11): up to 4 keys per material (rgb, phase; phase < 0 = unused), cyclic, smooth between
// neighboring keys. Materials without keys keep their color.
// The buffer (binding 31) is declared in common.glsl, together with the foliage window (D-R12).
vec3 seasonColor(uint m, vec3 base, float p) {
    if (float(m) >= U.season.y) return base;
    uint o = m * SEASON_STRIDE;
    vec4 k[4] = vec4[](seasonKeys[o], seasonKeys[o + 1u], seasonKeys[o + 2u], seasonKeys[o + 3u]);
    if (k[0].w < 0.0) return base;
    int n = 1;
    for (int i = 1; i < 4; ++i) if (k[i].w >= 0.0) n = i + 1;
    // The last key at or before p (cyclic) and the one after it.
    int a = n - 1;
    for (int i = 0; i < n; ++i) if (k[i].w <= p) a = i;
    int b = (a + 1) % n;
    float span = k[b].w - k[a].w;
    if (span <= 0.0) span += 1.0;
    float x = p - k[a].w;
    if (x < 0.0) x += 1.0;
    return mix(k[a].rgb, k[b].rgb, smoothstep(0.0, 1.0, clamp(x / max(span, 1e-4), 0.0, 1.0)));
}

// Blossom of a leaf material at a place (D-W37): color and share of its leaf voxels that show it (0 = none). Only some
// plants of a kind bloom (whole bushes: smooth noise over a few meters). Follows the phenology, so only with U.season.w.
float blossomAt(uint m, vec3 worldM, out vec3 color) {
    color = vec3(0.0);
    if (U.season.w <= 0.0 || U.season.x >= 0.5 || float(m) >= U.season.y) return 0.0;
    vec4 b = seasonKeys[m * SEASON_STRIDE + 6u];
    if (b.w <= 0.0) return 0.0;
    float plants = floor(b.w) / 100.0;
    if (plants < 1.0 && valueNoise2(worldM.xz * (1.0 / 3.5) + 57.3) > 0.5 + (plants - 0.5) * 0.7) return 0.0;
    vec4 state, ground;
    phenologyAt(worldM.y, valueNoise2(worldM.xz * (1.0 / 9.0) + 31.7), state, ground);
    color = b.rgb;
    return fract(b.w) * smoothstep(0.0, 0.7, state.z);
}
