// Hurricane (D-W54): how its clouds change across the sky, mirrors Hurricanes::shape (engine/world/Hurricane.cpp). A closed
// shield with spiral rain bands, open in the eye; the wall around the eye is drawn by eyewall.glsl.

struct StormShape {
    float shield, eye, wall, band, cirrus;
};
StormShape hurricaneShape(vec2 xz) {
    vec2 d = xz - A.hurricane.xy;
    float r = length(d), x = r / A.hurricane.z, I = A.hurricane.w, reach = A.hurricaneLook.z;
    StormShape o;
    o.eye = (1.0 - smoothstep(0.6, 0.82, x)) * A.hurricaneLook.w;
    o.shield = 1.0 - smoothstep(0.55, 1.0, r / (reach * (0.6 + 0.4 * I)));
    o.cirrus = 1.0 - smoothstep(1.1, 2.1, r / reach);
    float angle = atan(d.y, d.x) * A.hurricaneLook.x + A.hurricaneLook.y;
    float arm = 0.5 + 0.5 * sin(3.0 * angle + 9.0 * log(max(x, 0.5)));
    o.band = smoothstep(0.45, 0.85, arm) * (1.0 - smoothstep(0.6, 0.95, r / reach)) * (1.0 - o.eye);
    o.wall = smoothstep(0.72, 0.92, x) * (1.0 - smoothstep(1.5, 3.2, x)) * smoothstep(0.15, 0.5, I);
    return o;
}
// Cover, density, cumulus, stratus.
vec4 hurricaneClouds(vec2 xz, vec4 fc) {
    StormShape o = hurricaneShape(xz);
    float m = max(o.wall, o.band);
    fc = mix(fc, vec4(0.9 + 0.1 * m, 0.78 + 0.22 * m, 0.7, 1.0), o.shield * (1.0 - o.eye));
    return mix(fc, vec4(0.28, 0.7, 1.0, 0.0), o.eye);
}
// Cirrus, rain.
vec2 hurricaneMore(vec2 xz, vec2 m) {
    StormShape o = hurricaneShape(xz);
    float core = 1.0 - smoothstep(3.5, 8.0, length(xz - A.hurricane.xy) / A.hurricane.z);
    float rain = max(max(0.85 * o.band, o.wall), 0.45 * core) * (0.5 + 0.5 * smoothstep(0.1, 0.5, A.hurricane.w));
    return vec2(max(m.x, 0.95 * o.cirrus) * (1.0 - 0.7 * o.eye),
                max(m.y * (1.0 - max(o.shield, o.eye)), min(0.12 * o.shield + rain, 1.0) * o.shield) * (1.0 - o.eye));
}
