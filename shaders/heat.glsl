// Summer heat (D-W38, engine/world/Heat.*). The dust devil belongs to the scene (composite.comp), the shimmer bends the
// finished picture (taa.comp).

// How far (0..1) the view ray along `rd` runs through the hot layer above the ground on its way to `dist` (m): long, flat
// rays shimmer, the ground at one's feet and the sky above do not.
float hotPath(vec3 rd, float dist) {
    float eye = clamp(A.heat.y, 0.0, 200.0);             // height of the eye above the ground
    float d = min(dist, 160.0);
    float mean = max(eye + rd.y * d * 0.6, 0.0);          // where the far part of the path lies
    return smoothstep(10.0, 70.0, d) * exp(-mean / 1.6);
}

#ifdef HEAT_SHIMMER
vec3 heatFetch(vec2 p, ivec2 size) {
    p = clamp(p - 0.5, vec2(0.0), vec2(size) - 1.001);
    ivec2 i = ivec2(p);
    vec2 f = p - vec2(i);
    return mix(mix(loadHistory(i, size), loadHistory(i + ivec2(1, 0), size), f.x),
               mix(loadHistory(i + ivec2(0, 1), size), loadHistory(i + ivec2(1, 1), size), f.x), f.y);
}
vec3 applyShimmer(vec3 ldr, ivec2 px, ivec2 size) {
    if (A.heat.x <= 1e-3 || U.flags.y != 0u || U.prevCamPos.w < 1.0) return ldr;
    float fd = imageLoad(gAlbedo, px).w;
    vec3 rd = cameraRayUnjittered(vec2(px), size);
    float path = hotPath(rd, fd >= 0.0 ? fd * U.camPos.w : 1e9) * A.heat.x;
    if (path <= 0.02) return ldr;
    // Schlieren rise through the picture: flat waves, finer and faster ones on top.
    float t = A.volume.w, scale = 2.0 * U.camForward.w / float(size.y); // rad per pixel
    vec2 q = vec2(atan(rd.x, rd.z), rd.y);
    float n1 = valueNoise3(vec3(q.x * 170.0, q.y * 420.0 - t * 2.6, t * 0.9));
    float n2 = valueNoise3(vec3(q.x * 420.0 + 7.0, q.y * 900.0 - t * 5.0, t * 1.7 + 3.0));
    float n3 = valueNoise3(vec3(q.x * 230.0 + 31.0, q.y * 380.0 - t * 2.2, t * 1.1 + 9.0));
    vec2 off = vec2(0.6 * n1 + 0.4 * n2, 0.8 * n3) * path * A.heat.z / scale; // pixels
    // The history is free of noise; what it shows is one frame old, so only the difference is taken from it.
    vec2 p = vec2(px) + 0.5;
    return clamp(ldr + heatFetch(p + off, size) - heatFetch(p, size), 0.0, 1.0);
}
#else
// Dust devil: a spinning tube of dust, narrow at the foot, swaying, with a skirt of coarse dust around it.
vec3 applyDustDevil(vec3 col, vec3 rd, float dist, ivec2 px) {
    float strength = A.devil.w;
    if (strength <= 0.01) return col;
    float radius = A.devilShape.x, height = A.devilShape.y, spin = A.devilShape.z, seed = A.devilShape.w;
    vec3 foot = A.devil.xyz; // from the camera
    float wide = radius * 3.2 + 0.1 * height;
    // The ray's part inside the upright cylinder around it.
    vec2 o = -foot.xz;
    float a = max(dot(rd.xz, rd.xz), 1e-6), b = dot(o, rd.xz), disc = b * b - a * (dot(o, o) - wide * wide);
    if (disc <= 0.0) return col;
    float s = sqrt(disc), t0 = max((-b - s) / a, 0.0), t1 = min((-b + s) / a, dist);
    float y0 = foot.y - 0.3, y1 = foot.y + height;
    if (abs(rd.y) > 1e-4) {
        float ta = y0 / rd.y, tb = y1 / rd.y;
        t0 = max(t0, min(ta, tb));
        t1 = min(t1, max(ta, tb));
    } else if (y0 > 0.0 || y1 < 0.0) return col;
    if (t1 <= t0) return col;
    const int N = 20;
    float dt = (t1 - t0) / float(N);
    float jitter = hashF(ivec3(px, int(uint(U.origin.w) & 63u) + 311));
    vec3 camW = cameraWorldMeters();
    float T = 1.0, lit = 0.0;
    for (int i = 0; i < N; ++i) {
        vec3 p = rd * (t0 + (float(i) + jitter) * dt) - foot;
        float h = clamp(p.y / height, 0.0, 1.0);
        vec2 sway = vec2(sin(h * 5.0 + spin * 0.13 + seed), cos(h * 4.0 + spin * 0.11 + seed * 1.7)) * h * radius * 1.3;
        vec2 q = p.xz - sway;
        float r = length(q), tube = radius * (0.35 + 1.1 * pow(h, 0.7));
        // Dust streaks wind up around the axis: noise in turning coordinates, the inside turns faster.
        float turn = spin * tube / max(r, 0.4 * tube) + h * 7.0;
        vec2 e = vec2(cos(turn) * q.x + sin(turn) * q.y, -sin(turn) * q.x + cos(turn) * q.y) / tube;
        float n = 0.65 * valueNoise3(vec3(e * 1.8, h * height * 0.55 - spin * 0.12 + seed)) + 0.35 * valueNoise3(vec3(e * 4.5, h * height * 1.6 + seed)) + 0.5;
        float wall = exp(-pow((r - 0.75 * tube) / (0.42 * tube), 2.0)) + 0.25 * step(r, 0.75 * tube);
        float shape = wall * smoothstep(1.0, 0.45, h) * (1.0 + 0.8 * exp(-h * 6.0));
        float low = max(p.y, 0.0) / (0.5 + 0.5 * radius);
        float skirt = exp(-low * low) * exp(-r * r / (2.2 * radius * radius)) * smoothstep(0.2, 0.8, n);
        float d = strength * (shape * mix(0.25, 1.0, smoothstep(0.38, 0.72, n)) * 2.3 + skirt * 1.8) / radius;
        float stepT = exp(-d * dt);
        // The side towards the sun is bright, the other one and the thick streaks are in their own shadow.
        float side = dot(q, U.sunDir.xz) / max(r, 0.3 * radius);
        lit += T * (1.0 - stepT) * (0.72 + 0.28 * side) * (1.15 - 0.5 * smoothstep(0.4, 0.8, n));
        T *= stepT;
        if (T < 0.03) break;
    }
    if (lit <= 1e-3) return col;
    float cosT = dot(rd, U.sunDir.xyz);
    float phase = 0.55 + 0.9 * pow(max(cosT, 0.0), 4.0); // dust scatters forward
    vec3 light = skyAmbient() + U.sunColor.rgb * U.sunDir.w * cloudShadow(camW + foot) * phase;
    return col * T + A.devilColor.rgb * light * lit;
}
#endif
