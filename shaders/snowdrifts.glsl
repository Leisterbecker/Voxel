// Map of the snowdrifts (D-W48, snow_drift.comp): x: share of the weather's snow depth, y: m piled up on top. Addressed like
// the precipitation map.
layout(set = 0, binding = 36, rg16f) uniform image2D snowDriftMap;

// Snow depth (m) at a world place where `base` m would lie without wind.
float driftedDepth(vec2 xz, float base) {
    if (U.snowDrifts.z < 0.5) return base;
    vec2 p = xz / A.precipMap.x - 0.5;
    ivec2 i = ivec2(floor(p));
    vec2 f = p - vec2(i);
    vec2 d = mix(mix(imageLoad(snowDriftMap, precipMapAddr(i)).xy, imageLoad(snowDriftMap, precipMapAddr(i + ivec2(1, 0))).xy, f.x),
                 mix(imageLoad(snowDriftMap, precipMapAddr(i + ivec2(0, 1))).xy, imageLoad(snowDriftMap, precipMapAddr(i + ivec2(1, 1))).xy, f.x), f.y);
    return base * d.x + d.y;
}
