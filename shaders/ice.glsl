// Ice on open water (D-W25). The thickness follows the altitude (waterIce in atmosphere.glsl); the physics lets
// bodies stand on it from A.frostRange.z m on (World::isIce), where the sheet is closed everywhere.

// Whether the sheet is closed at a point of the water surface: thin ice starts in the shallows and in patches.
bool iceClosed(vec3 worldM, float ice, float depthM) {
    if (ice <= 0.0) return false;
    float carry = A.frostRange.z;
    if (ice >= 0.85 * carry) return true;
    if (interactionAt(worldM).z > 0.3) return false; // broken open by a body wading through
    float n = valueNoise2(worldM.xz * 0.45) * 0.6 + valueNoise2(worldM.xz * 2.1 + 9.0) * 0.4;
    float need = 0.85 * carry * (0.15 + 0.85 * smoothstep(0.0, 1.5, depthM)) * (0.3 + 1.4 * clamp(n - 0.2, 0.0, 0.5));
    return ice > need;
}

// Line of a crack network: contour of a noise field, `w` half width (m), 0..1.
float iceCrack(vec2 p, float freq, float w, float footprint) {
    vec2 q = p * freq;
    float n = valueNoise2(q) - 0.5;
    float e = 0.05;
    vec2 g = vec2(valueNoise2(q + vec2(e, 0.0)), valueNoise2(q + vec2(0.0, e))) - 0.5 - n;
    float d = abs(n) * e / max(length(g), 1e-3) / freq; // distance to the contour (m)
    float ww = max(w, footprint);
    return (1.0 - smoothstep(0.5 * ww, 1.5 * ww, d)) * (w / ww);
}

// Look of the sheet: rgb albedo, a: opacity (clear black ice shows the bottom, snow ice is white).
vec4 iceLook(vec2 xz, float ice, float footprint) {
    float white = smoothstep(0.35, 0.7, valueNoise2(xz * 0.17 + 5.0) * 0.6 + valueNoise2(xz * 0.9 + 21.0) * 0.4) *
                  smoothstep(0.04, 0.3, ice);
    vec4 c = vec4(mix(vec3(0.24, 0.38, 0.45), vec3(0.62, 0.73, 0.79), white), mix(0.3, 0.75, smoothstep(0.02, 0.3, ice)));
    c.a = mix(c.a, 0.92, white);
    // Cracks: long ones through the whole sheet, a finer net once it is thick; frozen-in bubbles in the clear parts.
    float crack = smoothstep(0.05, 0.1, ice) * iceCrack(xz + 3.0 * valueNoise2(xz * 0.3), 0.16, 0.025, footprint);
    crack = max(crack, 0.6 * smoothstep(0.1, 0.25, ice) * iceCrack(xz + 40.0, 0.7, 0.012, footprint));
    c = mix(c, vec4(0.8, 0.88, 0.92, 0.95), crack);
    if (footprint < 0.05) {
        ivec2 cell = ivec2(floor(xz * 8.0));
        uint h = hash3i(ivec3(cell, 77));
        vec2 at = vec2(h & 255u, (h >> 8) & 255u) / 255.0 * 0.6 + 0.2;
        float r = 0.06 + 0.2 * float((h >> 16) & 255u) / 255.0;
        if ((h >> 24) < 60u && distance(fract(xz * 8.0), at) < r) c = mix(c, vec4(0.75, 0.84, 0.9, 0.9), 0.5 * (1.0 - white));
    }
    return c;
}
