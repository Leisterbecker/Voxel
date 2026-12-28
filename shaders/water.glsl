#ifndef WATER_GLSL
#define WATER_GLSL
// Clear water as a medium (D-R19): absorption and scattering per meter (U.waterAbsorb / U.waterScatter, from
// underwater.json by place). Daylight fades with depth, sight fades with distance, red goes first.

#include "seaice.glsl"

const float WATER_IOR = 1.33;
const float WATER_SHAFT_RANGE = 24.0; // m, sunlight in the water with shadows (volumetric.comp)
float gWaterDay = -1.0;  // daylight on the water being looked through, < 0: as at the camera (U.water.z)
bool gSunInVolume = false; // the sun light in the water comes from volumetric.comp (D-R21): waterFog leaves it out
float gWaterTop = -1e30; // height (relative level-0 units) of the water surface above the points being shaded

// Attenuation of daylight per meter of depth: light scattered forward still arrives.
vec3 waterDownK() { return 1.15 * (U.waterAbsorb.rgb + 0.25 * U.waterScatter.rgb); }

// Share of the sky light that reaches a depth (m).
// Ice over the camera (D-R23) dims both.
vec3 waterSkyLight(float depth) { return depth > 0.0 ? 0.93 * U.bubbleInfo.z * exp(-waterDownK() * depth) : vec3(1.0); }

// Share of the sun light that reaches a depth (m): the refracted sun crosses the water at a steeper angle.
vec3 waterSunLight(float depth) {
    if (depth <= 0.0) return vec3(1.0);
    float up = max(U.sunDir.y, 0.0);
    float slant = sqrt(1.0 - (1.0 - up * up) / (WATER_IOR * WATER_IOR));
    return U.bubbleInfo.z * (0.98 - 0.98 * pow(1.0 - up, 5.0)) * exp(-(U.waterAbsorb.rgb + 0.25 * U.waterScatter.rgb) * depth / slant);
}

// Depth (m) of a point (relative) below the surface set in gWaterTop, <= 0 above it.
float waterDepth(vec3 p) { return (gWaterTop - p.y) * U.camPos.w; }

// Daylight on the surface as seen along rd: water scatters mostly forward, so it is brighter towards the sun.
vec3 waterDaySun(vec3 rd) {
    vec3 camW = (U.camPos.xyz + vec3(U.origin.xyz)) * U.camPos.w;
    return U.sunColor.rgb * U.sunDir.w * max(U.sunDir.y, 0.0) * cloudShadow(camW) * (0.8 + 1.2 * pow(max(dot(rd, U.sunDir.xyz), 0.0), 6.0));
}
vec3 waterDaySky() { return skyAmbient() * U.sunColor.w * U.lighting.y; }

// The shaft of a blue hole (D-R34): its walls hide most of the sky and the sun from the water in it. Share of the daylight that
// scatters at a point, compared to open water; x: light of the sky, y: of the sun. Surfaces need none of this, their rays find the walls.
vec3 gWaterFrom = U.camPos.xyz; // where the way through the water begins that waterInscatter looks along (relative)
vec2 shaftDaylight(vec3 p) {
    float below = (U.shaft.y - p.y) * U.camPos.w;
    if (below <= 0.0) return vec2(1.0);
    vec2 r = (p.xz - U.shaft.xz) * U.camPos.w / U.shaft.w;
    float r2 = min(dot(r, r), 1.4), q = below / U.shaft.w;
    float open = 1.0 / (1.0 + q * q * (1.0 + r2));       // of the sky, seen through the mouth
    open *= 1.4 / (1.0 + 0.4 * open);                     // light from the surface comes steeply down
    open *= 1.0 - 0.45 * r2 * smoothstep(0.0, 0.3, q);  // the wall close by takes nearly half of it
    float beyond = max(length(r) - 1.2, 0.0) * U.shaft.w;   // caves behind the wall
    open *= exp(-beyond / 6.0);
    vec2 up = r + U.sunDir.xz / max(U.sunDir.y, 0.05) * q; // where the sunbeam crosses the mouth, as for the shadows of the voxels
    float lit = (1.0 - smoothstep(0.85, 1.15, length(up))) * exp(-beyond / 6.0);
    return mix(vec2(1.0), vec2(open, mix(0.4 * open, 1.0, lit)), U.shaftLook.x);
}
// The same as a mean over what one sees along rd, `share`: (1, 0) for light of the sky, (0, 1) for the sun.
float shaftAlong(vec3 rd, float dist, vec2 share) {
    if (U.shaft.w <= 0.0 || U.shaftLook.x <= 0.0) return 1.0;
    vec3 end = gWaterFrom + rd * (dist / U.camPos.w);
    if (min(end.y, gWaterFrom.y) >= U.shaft.y) return 1.0;
    float c = U.waterAbsorb.b + U.waterScatter.b, k = 1.15 * (U.waterAbsorb.b + 0.25 * U.waterScatter.b); // blue reaches furthest
    float sum = 0.0, all = 0.0;
    for (int i = 0; i < 10; ++i) {
        float u = (float(i) + 0.5) / 10.0, t = dist * u * u;
        float w = u * exp(-c * t + k * rd.y * t);
        sum += w * dot(shaftDaylight(gWaterFrom + rd * (t / U.camPos.w)), share);
        all += w;
    }
    return sum / max(all, 1e-12);
}

// Light `day` (on the surface) scattered towards the eye along `dist` meters of water from depth `depth0`.
vec3 waterInscatter(vec3 day, float depth0, vec3 rd, float dist) {
    vec3 k = waterDownK();
    vec3 q = U.waterAbsorb.rgb + U.waterScatter.rgb - k * rd.y; // looking up, the water ahead is brighter
    q = mix(q, vec3(1e-3), lessThan(abs(q), vec3(1e-3)));
    return U.waterScatter.rgb * 0.1 * U.bubbleInfo.z * day * (gWaterDay < 0.0 ? U.water.z : gWaterDay) * exp(-k * max(depth0, 0.0)) * (1.0 - exp(-q * dist)) / q;
}

// Water in caves glimmers faintly by itself (tiny algae, D-H14), more so along the shore: else it would be a black hole.
vec3 waterGlimmer(vec2 xz, float depth) {
    float t = U.swayTime.x;
    float drift = valueNoise2(xz * 0.21 + vec2(0.05, 0.03) * t), fine = valueNoise2(xz * 0.9 + vec2(-0.07, 0.06) * t);
    vec3 open = vec3(0.0030, 0.0105, 0.0135) * (0.35 + 1.1 * drift), shore = vec3(0.007, 0.030, 0.028) * exp(-max(depth, 0.0) / 0.45) * (0.3 + fine);
    return (open + shore) * U.bubbleInfo.w;
}

// Looking through `dist` meters of water from depth `depth0` along rd at something of radiance `col`.
vec3 waterFog(vec3 col, float depth0, vec3 rd, float dist) {
    vec3 day = waterDaySky() * shaftAlong(rd, dist, vec2(1.0, 0.0));
    if (!gSunInVolume) day += waterDaySun(rd) * shaftAlong(rd, dist, vec2(0.0, 1.0));
    return col * exp(-(U.waterAbsorb.rgb + U.waterScatter.rgb) * dist) + waterInscatter(day, depth0, rd, dist);
}

// Waves repeat every 64 m, so they stay exact anywhere in the world: wave vectors are whole multiples of WATER_K.
const float WATER_PERIOD = 64.0, WATER_K = 0.0981747704; // m, 2 pi / 64 m
vec2 waterPlane(vec2 p) { // world x/z (m) within the period, from relative level-0 units
    int n = int(WATER_PERIOD / U.camPos.w + 0.5);
    return (vec2(((U.origin.xz % n) + n) % n) + p) * U.camPos.w;
}

const vec4 WATER_WAVES[5] = vec4[](vec4(7.0, 4.0, 1.1, 0.045), vec4(-9.0, 13.0, 1.9, 0.04), vec4(23.0, -11.0, 2.6, 0.03),
                                      vec4(17.0, 32.0, 3.4, 0.025), vec4(-47.0, 22.0, 4.4, 0.02));

// The surface from below: downward normal of small waves at p (waterPlane).
vec3 waterWaveNormal(vec2 p) {
    float t = U.swayTime.x;
    vec2 g = vec2(0.0);
    for (int i = 0; i < 5; ++i) g += normalize(WATER_WAVES[i].xy) * WATER_WAVES[i].w * cos(WATER_K * dot(WATER_WAVES[i].xy, p) + WATER_WAVES[i].z * t + float(i) * 1.7);
    return normalize(vec3(g.x, -1.0, g.y));
}

// The waterline (D-R21): while the eye is close to the surface, the picture is split where the front of the lens,
// WATER_LENS in front of the eye, dips in. Height (m) of this pixel's point of the lens above the surface.
const float WATER_LENS = 0.13;
float waterLine(ivec2 px, ivec2 size) {
    vec3 rd = cameraRayUnjittered(vec2(px), size);
    vec3 p = U.camPos.xyz + rd * (WATER_LENS / (U.camPos.w * max(dot(rd, U.camForward.xyz), 0.2)));
    vec2 w = waterPlane(p.xz);
    float wave = 0.0;
    for (int i = 0; i < 5; ++i)
        wave += WATER_WAVES[i].w / (WATER_K * length(WATER_WAVES[i].xy)) *
                sin(WATER_K * dot(WATER_WAVES[i].xy, w) + WATER_WAVES[i].z * U.swayTime.x + float(i) * 1.7);
    // Ripples as small as the lens itself, or the line would be straight.
    float t = U.swayTime.x;
    float ripple = 0.0055 * sin(WATER_K * dot(vec2(170.0, 130.0), w) + 5.0 * t) + 0.004 * sin(WATER_K * dot(vec2(-240.0, 310.0), w) + 6.7 * t) +
                   0.0022 * sin(WATER_K * dot(vec2(610.0, -420.0), w) - 9.0 * t);
    return (p.y - U.water.x) * U.camPos.w - 0.3 * wave - ripple;
}
// Does this pixel look through water? U.water.y: 0 = no, 1 = yes, 0.5 = the surface may cross the picture.
bool divingAt(ivec2 px, ivec2 size) { return U.water.y > 0.75 || (U.water.y > 0.25 && waterLine(px, size) < 0.0); }

// Shafts of light under water (D-R21): waves focus the sun into beams that follow the refracted light. Mean 1.
float waterBeams(vec2 p, float depth) {
    vec3 sun = refract(-U.sunDir.xyz, vec3(0.0, 1.0, 0.0), 1.0 / WATER_IOR);
    p += sun.xz / sun.y * depth;
    float t = U.swayTime.x;
    float b = sin(WATER_K * dot(p, vec2(31.0, 12.0)) + 0.8 * t) + sin(WATER_K * dot(p, vec2(-19.0, 43.0)) - 1.0 * t + 1.3) +
              0.8 * sin(WATER_K * dot(p, vec2(59.0, -37.0)) + 1.3 * t + 4.1) + 0.7 * sin(WATER_K * dot(p, vec2(50.0, 74.0)) - 1.6 * t + 2.2);
    return exp(1.15 * b) / 2.75;
}

// Sunlight focused by the waves on a point `depth` m below the surface (D-R20): 1 on average, bright net, dark cells.
// Light entering at s lands at s + f * gradient(s); the density there is 1 / |det(1 + f * Hessian(s))|. One step finds
// s from the point. `footprint`: size of a pixel there (m), the net fades out before it is finer than that.
float waterCaustics(vec3 pos, float depth, float footprint) {
    float strength = U.waterAbsorb.w * exp(-0.35 * U.waterScatter.g * depth) * (1.0 - smoothstep(0.05, 0.22, footprint)) *
                     smoothstep(0.02, 0.35, depth) * smoothstep(0.05, 0.3, U.sunDir.y);
    float surface = (pos.y + float(U.origin.y)) * U.camPos.w + depth;
    if (isSea(surface)) strength *= 1.0 - seaCover(pos.xz * U.camPos.w);
    else if (waterIce(surface, MAT_FREEZES) > 0.0) return 1.0;
    if (strength <= 0.01) return 1.0;
    vec3 sun = refract(-U.sunDir.xyz, vec3(0.0, 1.0, 0.0), 1.0 / WATER_IOR);
    float t = U.swayTime.x;
    vec2 p = waterPlane(pos.xz) + sun.xz / sun.y * depth; // where the light came in
    p += 0.12 * vec2(sin(WATER_K * dot(p, vec2(13.0, 9.0)) + 0.8 * t), sin(WATER_K * dot(p, vec2(-11.0, 15.0)) + 0.9 * t + 2.0)) +
         0.07 * vec2(sin(WATER_K * dot(p, vec2(-21.0, 17.0)) - 1.1 * t), sin(WATER_K * dot(p, vec2(19.0, 23.0)) + 1.2 * t));
    const vec4 W[7] = vec4[](vec4(45.0, 10.0, 2.0, 0.5), vec4(26.0, 49.0, 2.3, 0.5), vec4(-20.0, 62.0, 2.5, 0.45), vec4(-68.0, 32.0, 2.7, 0.45),
                             vec4(75.0, 53.0, 3.0, 0.4), vec4(8.0, 95.0, 3.1, 0.4), vec4(-62.0, 74.0, 3.2, 0.35));
    float f = 1.0 - exp(-depth / 0.9);
    vec2 g = vec2(0.0);
    for (int i = 0; i < 7; ++i)
        g -= WATER_WAVES[i].xy * (W[i].w / (WATER_K * dot(W[i].xy, W[i].xy)) * cos(WATER_K * dot(W[i].xy, p) + W[i].z * t + 1.7 * float(i)));
    p -= f * g;
    vec3 H = vec3(0.0); // xx, xz, zz
    for (int i = 0; i < 7; ++i) {
        vec2 n = normalize(W[i].xy);
        H += vec3(n.x * n.x, n.x * n.y, n.y * n.y) * (W[i].w * sin(WATER_K * dot(W[i].xy, p) + W[i].z * t + 1.7 * float(i)));
    }
    float det = (1.0 + f * H.x) * (1.0 + f * H.z) - f * f * H.y * H.y;
    float net = 1.0 / (sqrt(det * det + 0.0144) * (1.0 + 0.265 * f * f * f * f));
    return mix(1.0, min(net, 4.0), strength);
}

// The net moves, the light is averaged over frames: composite.comp applies it to the averaged light (gDirect.a). Packed as
// the bits of a half float: net 0..4 (6 bits) and the full sun light at the point as a luminance (8 bits, logarithmic).
// 0 = none. `dither` 0..1 hides the steps.
float packCaustics(float net, float sun, float dither) {
    uint a = uint(clamp(sqrt(net * 0.25) * 63.0 + dither, 0.0, 63.0));
    uint b = uint(clamp((log2(max(sun, 1e-4)) + 8.0) * 16.0, 0.0, 255.0));
    return unpackHalf2x16(1024u + a * 256u + b).x;
}
// Factor for the averaged light: only what the sun adds to it shimmers, shadows stay as they are (sky light is about 0.3 of it).
float causticsFactor(float packed, vec3 light) {
    if (packed <= 0.0) return 1.0;
    uint bits = packHalf2x16(vec2(packed, 0.0)) - 1024u;
    float net = float(bits >> 8) / 63.0, sun = exp2(float(bits & 255u) / 16.0 - 8.0);
    net = 4.0 * net * net;
    float lum = dot(light, vec3(0.2126, 0.7152, 0.0722));
    float share = sun * clamp((lum / sun - 0.3) / 0.95, 0.0, 1.0) / max(lum, 1e-5);
    return 1.0 + (net - 1.0) * min(share, 1.0);
}

// Drifting specks in the water around a diving camera (D-R20), drawn over the finished image like rain. One speck in
// some of the cells of a grid that repeats with the waves' period.
vec3 waterSpecks(vec3 ldr, ivec2 px, ivec2 size) {
    float density = U.waterScatter.w;
    if (density <= 0.0 || U.flags.y != 0u) return ldr;
    const float CELL = 0.5, RANGE = 7.0;
    const int CELLS = int(WATER_PERIOD / CELL);
    float fd = imageLoad(gAlbedo, px).w;
    float range = min(fd >= 0.0 ? fd * U.camPos.w : RANGE, RANGE);
    vec3 rd = cameraRayUnjittered(vec2(px), size);
    float pixel = 2.0 * U.camForward.w / float(size.y);
    float t = U.swayTime.x, depth = (U.water.x - U.camPos.y) * U.camPos.w;
    int n = int(WATER_PERIOD / U.camPos.w + 0.5);
    float camY = (float(((U.origin.y % n) + n) % n) + U.camPos.y) * U.camPos.w;
    vec2 camP = waterPlane(U.camPos.xz);
    // The whole cloud drifts and sinks slowly.
    vec3 oc = (vec3(camP.x, camY, camP.y) - vec3(0.035, -0.012, 0.02) * t) / CELL;
    vec3 dir = mix(rd, vec3(1e-6), lessThan(abs(rd), vec3(1e-6))) / CELL;
    ivec3 c = ivec3(floor(oc)), stepI = ivec3(sign(dir));
    vec3 tDelta = abs(1.0 / dir), tNext = (vec3(c) + max(vec3(stepI), vec3(0.0)) - oc) / dir;
    vec3 sky = skyAmbient() * U.sunColor.w * U.lighting.y;
    vec3 sun = U.sunColor.rgb * U.sunDir.w * max(U.sunDir.y, 0.0) * cloudShadow((U.camPos.xyz + vec3(U.origin.xyz)) * U.camPos.w) *
               (0.35 + 1.4 * pow(max(dot(rd, U.sunDir.xyz), 0.0), 4.0));
    vec3 k = U.waterAbsorb.rgb + U.waterScatter.rgb;
    vec3 sum = vec3(0.0);
    float cover = 0.0, tCell = 0.0;
    for (int i = 0; i < 40 && tCell < range && cover < 0.95; ++i) {
        ivec3 w = ((c % CELLS) + CELLS) % CELLS;
        uint h = hash32(uint(w.x) + uint(CELLS) * (uint(w.y) + uint(CELLS) * uint(w.z)));
        if (float(h & 1023u) < 1024.0 * density) {
            uint h2 = hash32(h), h3 = hash32(h2);
            vec3 j = vec3(h2 & 1023u, (h2 >> 10) & 1023u, (h2 >> 20) & 1023u) / 1023.0;
            float ph = float(h3 & 1023u) * 0.0061359;
            vec3 q = (vec3(c) + 0.2 + 0.6 * j - oc) * CELL + 0.05 * vec3(sin(0.5 * t + ph), sin(0.37 * t + 2.0 * ph), cos(0.43 * t + ph));
            float s = dot(q, rd);
            float dSurface = depth - q.y;
            if (s > 0.15 && s < range && dSurface > 0.0) {
                float size1 = mix(0.0025, 0.0085, pow(float((h3 >> 10) & 1023u) / 1023.0, 3.0)); // radius (m), few large ones
                float r = max(size1, 0.6 * s * pixel);
                float a = 1.0 - smoothstep(0.5 * r, 1.25 * r, length(q - rd * s));
                a *= min(size1 * size1 / (r * r), 1.0) * smoothstep(0.2, 0.7, s) * (1.0 - smoothstep(0.6 * RANGE, RANGE, s));
                if (a > 0.0) {
                    vec2 shade = U.shaft.w > 0.0 ? shaftDaylight(U.camPos.xyz + q / U.camPos.w) : vec2(1.0);
                    vec3 light = (sun * shade.y + sky * shade.x) * U.water.z * waterSkyLight(dSurface);
                    if ((U.flags.x & FEATURE_LANTERN) != 0u) {
                        float r2 = U.lantern.w * U.lantern.w, atten = r2 / (r2 + s * s);
                        light += U.lantern.rgb * atten * atten * 0.06; // faint: a cloud of dust, not stars
                    }
                    a *= 0.85 * (1.0 - cover);
                    sum += a * light * vec3(0.75, 0.72, 0.62) * exp(-k * s);
                    cover += a;
                }
            }
        }
        int ax = tNext.x < tNext.y ? (tNext.x < tNext.z ? 0 : 2) : (tNext.y < tNext.z ? 1 : 2);
        tCell = tNext[ax];
        tNext[ax] += tDelta[ax];
        c[ax] += stepI[ax];
    }
    if (cover <= 1e-4) return ldr;
    // Specks scatter light on top of the water's own glow behind them: never darker than what is there.
    vec3 speck = aces(sum / cover * U.skyHorizon.w * E.exposure);
    return mix(ldr, max(speck, ldr), cover);
}
#endif
