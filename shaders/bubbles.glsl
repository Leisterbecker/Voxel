#ifndef BUBBLES_GLSL
#define BUBBLES_GLSL
// Air bubbles under water (D-R23), drawn over the finished image like the specks. The game lists columns of rising
// bubbles (game/Bubbles.hpp); every single bubble is a pure function of its column, lane and number, nothing is stored.
#include "water.glsl"

// Look of one bubble: `q` position on its disc (up = y, 1 = rim), `light` the daylight around it, `lamp` the lantern, of
// which only a glint and a thin rim come back. a: opacity.
vec4 bubbleLook(vec2 q, vec3 light, vec3 deep, vec3 lamp) {
    float d = length(q);
    float rim = smoothstep(0.5, 1.0, d);
    // Air mirrors at grazing angles: the bright surface in the upper rim, the deep water in the lower one.
    vec3 col = mix(deep, light * 1.15, smoothstep(-0.55, 0.45, q.y));
    float a = mix(0.10, 0.8, rim * mix(0.55, 1.0, smoothstep(-0.9, 0.6, q.y)));
    float spot = 1.0 - smoothstep(0.10, 0.24, length(q - vec2(-0.28, 0.42)));
    float cap = smoothstep(0.25, 0.75, q.y) * (1.0 - rim) * 0.35;
    col = mix(col, light * 1.9, max(spot, cap));
    a = max(a, max(0.9 * spot, cap));
    col += lamp * (1.6 * spot + 0.35 * pow(rim, 5.0));
    // In the dark the rim mirrors next to nothing: mostly clear.
    float dark = 1.0 - smoothstep(0.0, 0.6, dot(light, vec3(1.0)) / max(dot(lamp, vec3(1.0)), 1e-5));
    a *= 1.0 - 0.55 * dark * (1.0 - spot);
    return vec4(col, a * (1.0 - smoothstep(0.92, 1.0, d)));
}

// Light that falls on the water over `p` (m from the camera), for things drawn over the finished image.
vec3 bubbleDay(vec3 p) {
    float lit = A.volume.x > 0.5 && (U.flags.x & FEATURE_SHADOWS) != 0u ? sunShadowMapVisibility(cameraWorldMeters() + p) : 1.0;
    vec3 sun = lit * U.sunColor.rgb * U.sunDir.w * max(U.sunDir.y, 0.0) * cloudShadow((U.camPos.xyz + vec3(U.origin.xyz)) * U.camPos.w);
    return (skyAmbient() * U.sunColor.w * U.lighting.y + 0.6 * sun) * U.water.z;
}

vec3 waterBubbles(vec3 ldr, ivec2 px, ivec2 size) {
    int count = int(U.bubbleInfo.x);
    if (count == 0 || U.flags.y != 0u) return ldr;
    const float RANGE = 18.0;
    float vs = U.camPos.w, t = U.swayTime.x;
    float fd = imageLoad(gAlbedo, px).w;
    float range = min(fd >= 0.0 ? fd * vs : RANGE, RANGE);
    vec3 rd = cameraRayUnjittered(vec2(px), size);
    float pixel = 2.0 * U.camForward.w / float(size.y);
    float a = dot(rd.xz, rd.xz), eyeDepth = (U.water.x - U.camPos.y) * vs;
    vec3 k = U.waterAbsorb.rgb + U.waterScatter.rgb;
    float skin = 0.8 * smoothstep(250.0, 400.0, eyeDepth); // cold and pressure coat gas in white hydrate
    for (int e = 0; e < count; ++e) {
        vec4 A0 = U.bubbles[3 * e], A1 = U.bubbles[3 * e + 1], A2 = U.bubbles[3 * e + 2];
        vec3 o = (A0.xyz - U.camPos.xyz) * vs;
        // The part of the ray inside the column.
        float R = A1.w + 0.08, b = dot(rd.xz, o.xz), c = dot(o.xz, o.xz) - R * R;
        float disc = b * b - a * c;
        if (disc <= 0.0) continue;
        disc = sqrt(disc);
        float s0 = max((b - disc) / max(a, 1e-6), 0.12), s1 = min((b + disc) / max(a, 1e-6), range);
        if (s0 >= s1) continue;
        float y0 = clamp(s0 * rd.y - o.y, -0.05, A0.w + 0.05), y1 = clamp(s1 * rd.y - o.y, -0.05, A0.w + 0.05);
        if (y0 == y1) continue; // passes above or below it
        if (A2.w == 2.0) {
            // White water: air too fine to see as bubbles, a billowing cloud that thins out downwards.
            float sum = 0.0;
            const int N = 5;
            for (int i = 0; i < N; ++i) {
                float s = mix(s0, s1, (float(i) + 0.5) / float(N));
                vec3 p = rd * s - o;
                float r = length(p.xz) / R, h = p.y / A0.w;
                if (h < 0.0 || h > 1.0) continue;
                float n = 0.5 + 0.5 * valueNoise3(vec3(p.x * 3.0, p.y * 3.0 - 1.2 * t, p.z * 3.0) + A2.z);
                sum += smoothstep(1.0, 0.1, r + 0.5 * (1.0 - h)) * smoothstep(0.0, 0.8, h) * smoothstep(0.2, 0.8, n);
            }
            float mid = 0.5 * (s0 + s1), d = max(eyeDepth - mid * rd.y, 0.01);
            float cloud = (1.0 - exp(-3.5 * sum / float(N) * (s1 - s0))) * exp(-0.6 * k.g * mid);
            vec3 white = bubbleDay(rd * mid) * waterSkyLight(d) * 0.7; // tinted by the water in between
            white = white * exp(-k * mid) + waterInscatter(waterDaySky() * shaftAlong(rd, mid, vec2(1.0, 0.0)), eyeDepth, rd, mid);
            ldr = mix(ldr, max(aces(white * U.skyHorizon.w * E.exposure), ldr), 0.85 * cloud);
        }
        vec3 day = vec3(-1.0);
        bool gas = A2.w == 3.0;
        for (int lane = 0; lane < 4; ++lane) {
            float v = A2.y * (0.82 + 0.13 * float(lane)), rate = A1.z, phase = 0.25 * float(lane) + 0.1;
            // Number of the bubble at height y now: it left at (n + phase) / rate. A little more on both sides for its size.
            float more = rd.y > 0.0 ? 0.03 : -0.03;
            float n0 = (t - (y0 - more) / v) * rate - phase, n1 = (t - (y1 + more) / v) * rate - phase;
            float lo = max(min(n0, n1), A1.x * rate - phase), hi = min(max(n0, n1), min(A1.y, t) * rate - phase);
            int first = int(ceil(lo)), last = int(floor(hi)), steps = min(last - first + 1, 24);
            bool up = n1 < n0; // nearest first
            for (int i = 0; i < steps; ++i) {
                int n = up ? last - i : first + i;
                uint h = hash32(uint(n) * 4u + uint(lane) + uint(A2.z) * 7919u);
                float left = (float(n) + phase) / rate;
                float age = t - left, y = v * age;
                if (age < 0.0 || y > A0.w) continue;
                float u = float(h & 1023u) / 1023.0;
                float r = A2.x * (0.45 + 1.5 * u * u) * (gas ? sqrt(max(1.0 - y / A0.w, 0.0)) : 1.0 + 0.04 * y), wob = min(0.006 + 1.6 * r, 0.03);
                vec2 away = (vec2((h >> 10) & 1023u, (h >> 20) & 1023u) / 511.5 - 1.0) * (0.75 * A1.w * (0.45 + 0.55 * smoothstep(0.0, 1.2, age)));
                // Most bubbles are nowhere near this pixel: out before anything expensive.
                vec3 p = o + vec3(away.x, y, away.y);
                float s = dot(p, rd), reach = max(r, 0.75 * s * pixel) + wob * 1.42;
                if (s < 0.1 || dot(p, p) - s * s > reach * reach) continue;
                if (A2.w == 1.0 && sin(1.1 * left + A2.z) + 0.6 * sin(0.37 * left + 2.0 * A2.z) < 0.25) continue; // chains with pauses
                if (gas && sin(0.7 * left + A2.z) + 0.5 * sin(0.23 * left + 3.0 * A2.z) < 2.6 * float(hash32(h ^ 0x9e37u) & 255u) / 255.0 - 1.9) continue; // swells and ebbs
                float wt = 7.0 * age + float(hash32(h) & 1023u);
                wob *= smoothstep(0.0, 0.4, age);
                p.xz += wob * vec2(sin(wt), cos(0.9 * wt));
                s = dot(p, rd);
                if (s < 0.12 || s > range) continue;
                vec3 off = rd * s - p; // from the bubble's center to the ray
                float flat1 = mix(1.0, 0.62, smoothstep(0.004, 0.014, r)); // large bubbles are flat caps
                vec2 q = vec2(dot(off, U.camRight.xyz), dot(off, U.camUp.xyz));
                float rr = max(r, 0.75 * s * pixel);
                q /= rr * vec2(1.0, mix(1.0, flat1 + 0.12 * sin(1.7 * wt), a));
                if (dot(q, q) >= 1.0) continue;
                if (day.x < 0.0) day = bubbleDay(p);
                float depth = max(eyeDepth - s * rd.y, 0.0);
                vec3 light = day * waterSkyLight(max(depth, 0.01)) * 0.8;
                vec3 lamp = vec3(0.0);
                if ((U.flags.x & FEATURE_LANTERN) != 0u) {
                    float r2 = U.lantern.w * U.lantern.w, atten = r2 / (r2 + s * s);
                    lamp = U.lantern.rgb * atten * atten * 0.12;
                }
                vec4 look = bubbleLook(q, light, light * 0.12 + U.waterScatter.rgb * light * 0.3, lamp);
                if (gas) {
                    float ball = sqrt(max(1.0 - dot(q, q), 0.0));
                    look = mix(look, vec4((light + 1.5 * lamp) * (0.35 + 0.65 * ball), 0.9 * smoothstep(0.0, 0.35, ball)), skin);
                }
                // Too small for its rim: a bright dot. Far away the water in between swallows it.
                float tiny = smoothstep(2.5, 1.0, r / max(s * pixel, 1e-5));
                look = mix(look, vec4(light * 1.5 + (gas ? 0.4 + skin : 0.4) * lamp, 0.7 * (1.0 - smoothstep(0.4, 1.0, length(q)))), tiny);
                look.a *= pow(min(r / rr, 1.0), 1.4) * smoothstep(0.12, 0.3, s) * exp(-k.g * s) * (1.0 - smoothstep(0.7 * RANGE, RANGE, s));
                ldr = mix(ldr, aces(look.rgb * U.skyHorizon.w * E.exposure), look.a);
            }
        }
    }
    return ldr;
}
#endif
