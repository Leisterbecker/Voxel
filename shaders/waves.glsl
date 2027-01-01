// Wind on open water seen from above (D-W40): waves, gust patches, whitecaps. The surface stays flat, only its normal, the
// spread of what is finer than a pixel and the foam change. Everything follows from the local wind (windAt) and the
// fetch (engine/world/Waves.*, U.waveFetch). Any pass that mirrors something in water calls waterFace with the same
// arguments and gets the same surface. Needs water.glsl (waterPlane).

#include "seaice.glsl"

struct WaterFace {
    vec3 n;      // normal of the waves a pixel resolves
    float rough; // variance of the slopes finer than that
    float foam;  // 0..1 white water
    vec3 side;   // normal of the breaker alone (D-R33), up on flat water
    float high;  // m, height of the breaker here
};

// Stretch of open water upwind (m) at a place relative to the render origin (m). Far beyond the map: a large lake.
float waveFetch(vec2 relM) {
    vec2 p = (relM - U.waveInfo.xy) * U.waveInfo.z;
    vec2 q = clamp(p, vec2(0.0), vec2(62.999));
    ivec2 i = ivec2(q);
    vec2 f = q - vec2(i);
    float s = 0.0;
    for (int k = 0; k < 4; ++k) {
        int c = i.x + (k & 1) + (i.y + (k >> 1)) * 64;
        s += float((U.waveFetch[c >> 4][(c >> 2) & 3] >> uint(8 * (c & 3))) & 255u) * ((k & 1) != 0 ? f.x : 1.0 - f.x) * ((k >> 1) != 0 ? f.y : 1.0 - f.y);
    }
    float x = mix(s / 255.0, 0.70, smoothstep(8.0, 48.0, length(p - q)));
    return 8.0 * (exp2(x * 12.3) - 1.0);
}

// Noise on the 64-m tile of the waves, `n` cells along its edge: exact and seamless anywhere in the world.
float waveNoise(vec2 p, int n, int salt) {
    p *= float(n) / WATER_PERIOD;
    ivec2 i = ivec2(floor(p));
    vec2 f = p - vec2(i);
    f = f * f * (3.0 - 2.0 * f);
    ivec2 a = ((i % n) + n) % n, b = (a + 1) % n;
    return mix(mix(hashF(ivec3(a, salt)), hashF(ivec3(b.x, a.y, salt)), f.x), mix(hashF(ivec3(a.x, b.y, salt)), hashF(ivec3(b, salt)), f.x), f.y);
}

#include "surf.glsl"

// White water at a place (0..1) and the slope of the crests, seen with a footprint (m).
float surfFoam(SurfPoint s, vec2 relM, vec2 q, float seen, out vec2 slope, out float high) {
    slope = vec2(0.0), high = 0.0;
    if (surfHead[0].w <= 0.0) return 0.0;
    if (s.high < 0.04 && s.foam < 0.02) return 0.0;
    vec2 w = relM + vec2(U.origin.xz) * U.camPos.w;
    vec4 c = surfCrest(s, w);
    float e = max(0.25, seen);
    slope = vec2(surfHeight(relM + vec2(e, 0.0)) - surfHeight(relM - vec2(e, 0.0)), surfHeight(relM + vec2(0.0, e)) - surfHeight(relM - vec2(0.0, e))) / (2.0 * e);
    float fine = 1.0 - smoothstep(0.25, 0.9, seen);
    vec2 v = (floor(q / 0.1) + 0.5) * 0.1; // whole voxels, as the other foam
    // The roller: dense from its toe to well behind the crest. Then lace that tears open until the next one comes.
    // While it still stands, only its lip is white and throws fingers down the wall of water; later the whole front tumbles.
    high = c.x;
    float stands = surfStands(s) * (1.0 - smoothstep(0.55, 0.95, s.breaks) * 0.6);
    float part = clamp(c.x / max(s.high * c.z, 0.05), 0.0, 1.0); // 1 at the crest
    float lip = smoothstep(0.76, 0.98, part + 0.35 * (waveNoise(v, 260, 45) - 0.5) + 0.35 * (waveNoise(v, 53, 46) - 0.5));
    float toe = c.y < 0.0 ? mix(smoothstep(0.1, 0.4, part), lip, stands) : 1.0;
    float roll = clamp(3.4 * max(s.breaks, 0.3 * surfStands(s) * exp(-max(c.y, 0.0) / 0.3)) * (0.4 + 0.6 * c.z), 0.0, 1.15) * toe * exp(-max(c.y - 0.7, 0.0) / 0.8);
    float left = s.foam * (0.35 + 0.65 * c.z) * exp(-max(c.y < 0.0 ? c.y + surfHead[1].x : c.y, 0.0) / 3.6);
    float t = U.swayTime.x;
    vec2 drift = vec2(sin(t * 0.21), cos(t * 0.17)) * 0.4;
    float web = mix(0.5, 1.0 - abs(2.0 * waveNoise(v + drift, 61, 41) - 1.0), 1.0) * 0.6 + 0.4 * (1.0 - abs(2.0 * waveNoise(v + drift * 1.6, 151, 42) - 1.0)); // threads
    float grain = waveNoise(v, 400, 43);
    float lace = smoothstep(1.02 - 0.75 * left, 1.2 - 0.75 * left, web + 0.1 * grain + 0.25 * (waveNoise(v + drift, 37, 48) - 0.5));
    float dense = smoothstep(0.75 - roll, 1.0 - roll, 0.2 * grain + 0.45 * waveNoise(v, 130, 44) + 0.35 * waveNoise(v, 37, 47));
    return clamp(mix(0.85 * roll + 0.35 * left, max(0.95 * dense, 0.8 * lace), fine), 0.0, 1.0);
}

// Wave vectors in whole waves per tile: six lengths (10, 4.6, 2, 0.85, 0.36, 0.16 m), eight directions each.
// Their amplitude follows the wind, the vectors never change: so nothing jumps when the wind turns.
const int WAVE_BANDS = 6;
const float WAVE_COUNT[WAVE_BANDS] = float[](6.4, 14.0, 32.0, 75.0, 178.0, 400.0);

// `p`: point of the surface (relative level-0 units), `rd`: view ray, `n`: normal so far (rain, waterfalls), `footprint`: m.
WaterFace windFace(vec3 p, vec3 rd, vec3 n, float footprint) {
    WaterFace w = WaterFace(n, 0.0, 0.0, vec3(0.0, 1.0, 0.0), 0.0);
    if (U.waveInfo.w <= 0.0 || (U.flags.x & FEATURE_WEATHER) == 0u) return w;
    vec2 relM = p.xz * U.camPos.w;
    vec2 wind = windAt((p + vec3(U.origin.xyz)) * U.camPos.w).xz;
    float speed = length(wind);
    if (speed < 0.3) return w;
    vec2 dir = wind / speed;
    float fetch = max(waveFetch(relM), 22.0); // ponds and rivers are too small for the map
    // Longest waves this wind raises over that stretch (JONSWAP).
    float f = max(3.5 * 9.81 / speed * pow(max(9.81 * fetch / (speed * speed), 1.0), -0.33), 1.275 / speed);
    float longest = 1.56 / (f * f);
    // Variance of the slope of all waves together (Cox and Munk), less where the water is sheltered.
    float shelter = 1.0 - exp(-fetch / 45.0);
    float variance = 0.0045 * speed * smoothstep(0.6, 3.5, speed) * mix(0.1, 1.0, shelter) * U.waveInfo.w * U.waveInfo.w;
    float free = 1.0; // ice on the sea damps them, a film of it already (D-W45)
    if (seaIceNear() && isSea((p.y + float(U.origin.y)) * U.camPos.w)) {
        float o = seaOpenAt(relM);
        free = mix(1.0, 0.7 * o * o, smoothstep(0.0, 0.02, seaIceAt(relM)));
        variance *= free * free;
    }
    float seen = footprint / sqrt(max(-rd.y, 0.03)); // a pixel covers more of the surface at a flat angle
    vec2 q = waterPlane(p.xz);
    float t = U.swayTime.x;
    // Waves come in groups, and the noise in their phase hides the tile.
    float group = waveNoise(q + dir * t * -1.3, 5, 11), bend = 3.0 * waveNoise(q, 7, 12) + 1.5 * waveNoise(q, 19, 16);
    vec2 slope = vec2(0.0);
    float crest = 0.0, power = 0.0, bandShare = variance / 7.0; // one more band is always finer than what is drawn
    float rest = bandShare;
    for (int b = 0; b < WAVE_BANDS; ++b) {
        float len = WATER_PERIOD / WAVE_COUNT[b];
        float grown = 1.0 - smoothstep(0.75 * longest, 1.7 * longest, len);
        if (grown <= 0.0) continue;
        float drawn = 1.0 - smoothstep(0.22 * len, 0.6 * len, seen);
        rest += bandShare * grown * (1.0 - drawn * drawn);
        if (drawn <= 0.0) continue;
        float amp = sqrt(bandShare * 2.0 / 2.0) * drawn * grown * (0.55 + 0.9 * group);
        for (int k = 0; k < 8; ++k) {
            float a = 0.7854 * float(k) + 0.37 * float(b) + 0.2; // no two of them alike, or they would weave a grid
            vec2 v = round(vec2(cos(a), sin(a)) * WAVE_COUNT[b] * (0.74 + 0.52 * fract(0.618 * float(k * 3 + b) + 0.1)));
            float along = dot(v, dir) / length(v);
            if (along <= 0.05) continue;
            float phase = WATER_K * dot(v, q) - sqrt(9.81 * WATER_K * length(v)) * t + bend * (1.0 + 0.6 * float(b)) + 2.4 * float(k + b);
            slope += v / length(v) * (amp * along * cos(phase));
            if (b < 3) crest += along * grown * sin(phase), power += 0.5 * along * along * grown * grown;
        }
    }
    w.rough = rest;
    // Whitecaps break on the crests of waves with enough room, in strong wind foam lies in streaks along it.
    float storm = smoothstep(U.waveLook.y, U.waveLook.z, speed) * smoothstep(1.0, 3.5, longest) * U.waveLook.x * smoothstep(0.3, 1.0, free);
    if (storm > 0.0) {
        float mean = 0.055 * storm * storm + 0.003 * storm;
        float fine = 1.0 - smoothstep(0.25, 0.8, seen);
        w.foam = mean;
        if (fine > 0.0) {
            vec2 s = (floor(q / 0.1) + 0.5) * 0.1; // in whole voxels, like the foam of streams
            float lumps = waveNoise(s - dir * t * 0.5, 71, 13);
            float froth = 0.5 * waveNoise(s - dir * t * 0.4, 183, 14) + 0.3 * waveNoise(s - dir * t * 0.3, 427, 17) + 0.2 * hashF(ivec3(floor((s - dir * t * 0.3) / 0.1), 19));
            float high = crest / sqrt(max(power, 1e-3)) + 1.1 * (group - 0.5);
            float body = clamp((high - mix(2.2, 0.75, sqrt(storm)) + 1.3 * (lumps - 0.5)) / 1.3, 0.0, 1.0); // dense on the crest, lace around it
            float cap = smoothstep(0.92 - body, 1.22 - body, froth);
            vec2 across = vec2(-dir.y, dir.x);
            float lane = 0.0; // noise averaged along the wind
            for (int k = 0; k < 4; ++k) lane += 0.25 * waveNoise(s + dir * (1.1 * float(k) - t * 0.9), 58, 15);
            float streak = smoothstep(0.62, 0.72, lane) * smoothstep(0.45, 1.0, storm) * 0.55 * smoothstep(0.35, 0.65, froth);
            w.foam = mix(mean, max(cap * 0.9, streak), fine);
        }
    }
    w.n = normalize(vec3(n.x / max(n.y, 0.2) - slope.x, 1.0, n.z / max(n.y, 0.2) - slope.y));
    return w;
}

#include "riverflow.glsl"

WaterFace waterFace(vec3 p, vec3 rd, vec3 n, float footprint) {
    WaterFace w = windFace(p, rd, n, footprint);
    riverFace(w, p.xz * U.camPos.w, waterPlane(p.xz), footprint / sqrt(max(-rd.y, 0.03)), 0.0); // D-W52
    // Facets turned away from the eye hide behind the others.
    float away = dot(-rd, w.n);
    if (away < 0.03 && any(notEqual(w.n, n))) w.n = normalize(w.n - rd * (0.03 - away));
    float alt = (p.y + float(U.origin.y)) * U.camPos.w - U.seaIceLook.x;
    if (surfHead[0].w <= 0.0 || alt < -0.35 || alt > surfHead[1].y + 0.2) return w;
    vec2 slope; // D-R33
    SurfPoint there = surfAt(p.xz * U.camPos.w);
    float foam = surfFoam(there, p.xz * U.camPos.w, waterPlane(p.xz), footprint / sqrt(max(-rd.y, 0.03)), slope, w.high);
    if (foam <= 0.0 && slope == vec2(0.0)) return w;
    // The wind has no room for whitecaps of its own on a breaker and over the shallows.
    w.foam = max(w.foam * (1.0 - smoothstep(0.05, 0.3, w.high)) * mix(0.3, 1.0, smoothstep(2.0, 7.0, there.depth)), foam);
    w.n = normalize(w.n - vec3(slope.x, 0.0, slope.y) * w.n.y);
    w.side = normalize(vec3(-slope.x, 1.0, -slope.y));
    if (w.high > 0.08 && length(p - U.camPos.xyz) * U.camPos.w < 45.0) { // close by its voxels show: tops and sides
        float y = alt / U.camPos.w;
        vec2 a = abs(slope);
        vec3 face = abs(y - round(y)) < 0.04 ? vec3(0.0, 1.0, 0.0) : a.x > a.y ? vec3(-sign(slope.x), 0.0, 0.0) : vec3(0.0, 0.0, -sign(slope.y));
        w.side = normalize(w.side + 0.22 * face);
    }
    float facing = dot(-rd, w.n);
    if (facing < 0.03) w.n = normalize(w.n - rd * (0.03 - facing));
    return w;
}

// Mirrored direction: the visible facets of a rough surface lean towards the eye, so it shows a higher part of the sky.
vec3 waterMirror(vec3 rd, WaterFace w) {
    vec3 r = reflect(rd, w.n);
    if (w.rough <= 0.0 && w.n.y > 0.9999) return r;
    r.y = abs(r.y) + 1.1 * sqrt(w.rough) * (1.0 - abs(rd.y));
    r.y = max(r.y, 0.015);
    return normalize(r);
}
// Share of the light that is mirrored.
float waterFresnel(vec3 rd, WaterFace w) {
    float c = clamp(dot(-rd, w.n), 0.0, 1.0);
    return 0.02 + 0.98 * pow(1.0 - min(sqrt(c * c + 1.6 * w.rough), 1.0), 5.0);
}
// The sun in it: a sharp disc on calm water, a broad glittering path on rough water.
float waterGlint(vec3 rd, WaterFace w) {
    if (w.rough <= 0.0) return pow(max(dot(reflect(rd, w.n), U.sunDir.xyz), 0.0), 400.0) * 4.0;
    vec3 h = normalize(U.sunDir.xyz - rd);
    vec3 o = h - w.n * dot(h, w.n);
    float tan2 = dot(o, o) / max(dot(h, w.n) * dot(h, w.n), 1e-3), s2 = w.rough + 0.00125;
    return 4.0 * pow(0.00125 / s2, 0.75) * exp(-tan2 / s2) * waterFresnel(rd, w) / 0.1;
}
// Stars in it, only while it lies nearly calm (D-W41), and the flicker of storms beyond the horizon (D-W53).
vec3 waterStars(vec3 rd, WaterFace w) {
    float still = 1.0 - smoothstep(0.0005, 0.004, w.rough);
    vec3 col = A.storm.w > 0.0 && still > 0.0 ? mirroredStars(reflect(rd, w.n)) * (still * waterFresnel(rd, w)) : vec3(0.0);
    if (A.farStorm.w > 0.003) col += farStormLight(waterMirror(rd, w), cameraWorldMeters()) * waterFresnel(rd, w);
    return col;
}
// Light of the foam lying on the water, in the sun of a place (0..1).
vec3 waterFoamLight(float sun) { return vec3(0.86, 0.9, 0.92) * (0.75 * skyAmbient() + 0.8 * U.sunColor.rgb * U.sunDir.w * max(U.sunDir.y, 0.05) * sun); }
// The same on a breaker (D-R33): a sunny and a dark side, less sky at its foot.
vec3 surfFoamLight(float sun, WaterFace w) {
    if (w.high <= 0.02) return waterFoamLight(sun);
    float lee = clamp(1.0 - w.side.y, 0.0, 1.0);
    vec3 sky = 0.75 * skyAmbient() * mix(1.0, 0.45 + 0.35 * smoothstep(0.0, 0.8, w.high), lee);
    return vec3(0.8, 0.85, 0.88) * (sky + 0.8 * U.sunColor.rgb * U.sunDir.w * max(dot(w.side, U.sunDir.xyz), 0.0) * sun);
}
// Its wall of water: x share that hides what lies behind, rgb the light in it. Dark at the foot, turquoise where the thin crest lets the sun through.
vec4 surfWall(vec2 q, vec3 rd, float sun, WaterFace w, float crest) {
    float steep = smoothstep(0.1, 0.45, length(w.side.xz)), body = smoothstep(0.03, 0.3, w.high) * steep;
    if (body <= 0.0) return vec4(0.0);
    float thin = clamp(w.high / max(crest, 0.1), 0.0, 1.0);
    float through = 0.35 + 0.65 * pow(max(dot(rd, normalize(vec3(U.sunDir.x, 0.15, U.sunDir.z))), 0.0), 2.0); // the sun behind the wave
    vec3 light = 0.55 * skyAmbient() + 0.55 * U.sunColor.rgb * U.sunDir.w * sun * through;
    // Water drawn up the wall in strands: the noise of the ground plan stretches along it.
    light *= 0.72 + 0.35 * waveNoise(q, 71, 49) + 0.3 * waveNoise(q, 230, 50);
    return vec4(mix(vec3(0.02, 0.11, 0.15), vec3(0.2, 0.78, 0.7), thin * thin) * light, 0.97 * body);
}
