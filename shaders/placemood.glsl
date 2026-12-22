// Fireflies and dew (D-W32, engine/world/PlaceMood.*).

// Fireflies in front of the tone-mapped image (called after TAA, like the rain): a small bright body with a soft glow,
// and a faint pool of light on what is right beside them.
vec3 applyFireflies(vec3 ldr, ivec2 px, ivec2 size) {
    if (A.fireflies[0].w <= 0.0 || U.flags.y != 0u) return ldr;
    float fd = imageLoad(gAlbedo, px).w;
    float sceneT = fd >= 0.0 ? fd * U.camPos.w : 1e9;
    vec3 rd = cameraRayUnjittered(vec2(px), size);
    float pixel = 2.0 * U.camForward.w / float(size.y);
    const vec3 COLOR = vec3(0.75, 1.0, 0.22);
    float body = 0.0, glow = 0.0;
    for (int i = 0; i < 40; ++i) {
        vec4 f = A.fireflies[i];
        if (f.w <= 0.0) break;
        float s = dot(f.xyz, rd);
        if (sceneT < 60.0) {
            vec3 d = rd * sceneT - f.xyz;
            glow += f.w * 0.0012 / (dot(d, d) + 0.03);
        }
        if (s < 0.2 || s > sceneT) continue;
        float dist = length(f.xyz - rd * s), r = max(0.008, 0.75 * s * pixel);
        float x = dist / r;
        if (x > 14.0) continue;
        body += f.w * (exp(-x * x) * 1.6 + 0.10 / (1.0 + x * x) * (1.0 - smoothstep(8.0, 14.0, x)));
    }
    if (body + glow <= 1e-4) return ldr;
    return ldr + (1.0 - ldr) * (1.0 - exp(-COLOR * (body * 1.8 + glow)));
}
