#ifndef PORTALWARP_GLSL
#define PORTALWARP_GLSL
// Travelling through a portal (D-R24): the picture is drawn into the middle in a swirl and gives way to a tunnel of light;
// on arrival the same backwards. Drawn over the finished image, U.portalInfo.w = 0..1.
vec3 warpFetch(vec2 p, ivec2 size) {
    p = clamp(p, vec2(0.5), vec2(size) - 1.5);
    ivec2 i = ivec2(floor(p));
    vec2 f = p - vec2(i);
    return mix(mix(imageLoad(gColor, i).rgb, imageLoad(gColor, i + ivec2(1, 0)).rgb, f.x),
               mix(imageLoad(gColor, i + ivec2(0, 1)).rgb, imageLoad(gColor, i + ivec2(1, 1)).rgb, f.x), f.y);
}
vec3 portalWarp(vec3 ldr, ivec2 px, ivec2 size) {
    float w = U.portalInfo.w;
    if (w <= 0.0) return ldr;
    float t = U.swayTime.x;
    vec2 d = (vec2(px) + 0.5 - 0.5 * vec2(size)) / float(size.y);
    float r = length(d) + 1e-4;
    float turn = 2.2 * w * w * exp(-2.5 * r), pull = 1.0 + 0.9 * w * w * exp(-1.5 * r);
    float c = cos(turn), s = sin(turn);
    vec2 q = vec2(c * d.x - s * d.y, s * d.x + c * d.y) * pull;
    vec3 col = vec3(0.0); // a short blur along the way inwards
    for (int i = 0; i < 4; ++i) col += warpFetch((q * (1.0 - 0.07 * w * float(i)) * float(size.y) + 0.5 * vec2(size)), size) * 0.25;
    // The tunnel: streaks of light running outwards.
    vec2 dir = d / r;
    float along = 1.6 * log(r) - 2.4 * t;
    float a = valueNoise3(vec3(dir * 3.2, along)) * 0.5 + 0.5, b = valueNoise3(vec3(dir * 9.0, 1.7 * along + 5.0)) * 0.5 + 0.5;
    vec3 tunnel = mix(vec3(0.05, 0.16, 0.33), vec3(0.55, 0.85, 1.0), a * a * 0.8 + 0.5 * b * b * b);
    tunnel = mix(tunnel, vec3(0.93, 0.98, 1.0), exp(-5.0 * r));
    float share = smoothstep(0.25, 0.95, w + 0.25 * w * (a - 0.5) + 0.18 * w * exp(-3.0 * r));
    return mix(col, tunnel, share);
}
#endif
