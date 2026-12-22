#ifndef WATER_GLSL
#define WATER_GLSL
// Clear water as a medium (D-R19): absorption and scattering per meter (U.waterAbsorb / U.waterScatter, from
// underwater.json by place). Daylight fades with depth, sight fades with distance, red goes first.

const float WATER_IOR = 1.33;
float gWaterDay = -1.0;  // daylight on the water being looked through, < 0: as at the camera (U.water.z)
float gWaterTop = -1e30; // height (relative level-0 units) of the water surface above the points being shaded

// Attenuation of daylight per meter of depth: light scattered forward still arrives.
vec3 waterDownK() { return 1.15 * (U.waterAbsorb.rgb + 0.25 * U.waterScatter.rgb); }

// Share of the sky light that reaches a depth (m).
vec3 waterSkyLight(float depth) { return depth > 0.0 ? 0.93 * exp(-waterDownK() * depth) : vec3(1.0); }

// Share of the sun light that reaches a depth (m): the refracted sun crosses the water at a steeper angle.
vec3 waterSunLight(float depth) {
    if (depth <= 0.0) return vec3(1.0);
    float up = max(U.sunDir.y, 0.0);
    float slant = sqrt(1.0 - (1.0 - up * up) / (WATER_IOR * WATER_IOR));
    return (0.98 - 0.98 * pow(1.0 - up, 5.0)) * exp(-(U.waterAbsorb.rgb + 0.25 * U.waterScatter.rgb) * depth / slant);
}

// Depth (m) of a point (relative) below the surface set in gWaterTop, <= 0 above it.
float waterDepth(vec3 p) { return (gWaterTop - p.y) * U.camPos.w; }

// Looking through `dist` meters of water from depth `depth0` along rd at something of radiance `col`.
vec3 waterFog(vec3 col, float depth0, vec3 rd, float dist) {
    vec3 c = U.waterAbsorb.rgb + U.waterScatter.rgb, k = waterDownK();
    // Daylight on the surface; water scatters mostly forward, so it is brighter towards the sun.
    vec3 camW = (U.camPos.xyz + vec3(U.origin.xyz)) * U.camPos.w;
    vec3 day = U.sunColor.rgb * U.sunDir.w * max(U.sunDir.y, 0.0) * cloudShadow(camW) *
                   (0.8 + 1.2 * pow(max(dot(rd, U.sunDir.xyz), 0.0), 6.0)) + skyAmbient() * U.sunColor.w * U.lighting.y;
    vec3 q = c - k * rd.y; // looking up, the water ahead is brighter
    q = mix(q, vec3(1e-3), lessThan(abs(q), vec3(1e-3)));
    vec3 inScatter = U.waterScatter.rgb * 0.1 * day * (gWaterDay < 0.0 ? U.water.z : gWaterDay) * exp(-k * max(depth0, 0.0)) * (1.0 - exp(-q * dist)) / q;
    return col * exp(-c * dist) + inScatter;
}

// The surface from below: downward normal of small waves (m, world position).
vec3 waterWaveNormal(vec2 p) {
    float t = U.swayTime.x;
    vec2 g = vec2(0.0);
    const vec4 W[5] = vec4[](vec4(0.7, 0.4, 1.1, 0.045), vec4(-0.9, 1.3, 1.9, 0.04), vec4(2.3, -1.1, 2.6, 0.03),
                             vec4(1.7, 3.1, 3.4, 0.025), vec4(-4.6, 2.2, 4.4, 0.02));
    for (int i = 0; i < 5; ++i) g += normalize(W[i].xy) * W[i].w * cos(dot(W[i].xy, p) + W[i].z * t + float(i) * 1.7);
    return normalize(vec3(g.x, -1.0, g.y));
}
#endif
