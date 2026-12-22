// Rainbows and halos (D-W28), included by atmosphere.glsl. Both are pure functions of the angle to the main light
// (sun, at night the moon); how strong they are comes from the rain and the ice crystals along the view ray.

// Rainbow: light sent back by sunlit drops around the point opposite the sun. `rd` view, `L` towards the light.
// Primary bow at 42 deg (red outside), secondary at 51 deg (red inside, a third as bright), between them the dark
// band, inside the primary a faint glow.
vec3 rainbowPhase(vec3 rd, vec3 L) {
    float a = degrees(acos(clamp(-dot(rd, L), -1.0, 1.0)));
    if (a > 57.0) return vec3(0.0);
    vec3 x = (a - vec3(42.1, 41.2, 40.3)) / 0.62;
    // Sharp towards the outside, a soft pastel tail towards the inside.
    vec3 bow = mix(exp(-x * x), exp(x * 0.55), lessThan(x, vec3(-0.35))) ;
    bow = min(bow, exp(-max(x, vec3(0.0)) * max(x, vec3(0.0))));
    vec3 y = (a - vec3(50.8, 51.8, 53.0)) / 0.95;
    vec3 outer = exp(-y * y) * 0.3;
    float inside = 0.07 * smoothstep(42.5, 39.0, a);
    return bow + outer + vec3(inside);
}

// Halo of ice crystals around the light: the 22 deg ring (red and sharp inside), brighter at its top, sun dogs beside
// a low sun, a light pillar above and below it (`pillar` 0..1).
vec3 haloPhase(vec3 rd, vec3 L, float pillar) {
    float c = dot(rd, L);
    if (c < 0.80) return vec3(0.0); // beyond 37 deg
    float a = degrees(acos(clamp(c, -1.0, 1.0)));
    vec3 x = a - vec3(21.7, 22.0, 22.4);
    vec3 ring = mix(exp(-x / 1.7), exp(-x * x / 0.12), lessThan(x, vec3(0.0)));
    float elev = degrees(asin(clamp(L.y, -1.0, 1.0))), dy = degrees(asin(clamp(rd.y, -1.0, 1.0))) - elev;
    vec3 col = ring * 0.4 * (1.0 + 1.8 * smoothstep(17.0, 22.0, dy) * smoothstep(60.0, 25.0, elev));
    // Sun dogs: plates floating level, at the sun's height just outside the ring (further out the higher the sun).
    if (elev < 58.0) {
        vec2 h = normalize(rd.xz + vec2(1e-6)), hl = normalize(L.xz + vec2(1e-6));
        float daz = degrees(acos(clamp(dot(h, hl), -1.0, 1.0)));
        float dist = 22.0 / max(cos(radians(elev)), 0.4) + 0.012 * elev * elev * 0.3;
        vec3 z = (daz * cos(radians(elev + dy)) / cos(radians(elev)) - dist) * cos(radians(elev)) - vec3(0.0, 0.45, 0.9);
        vec3 dog = mix(exp(-z / 2.2), exp(-z * z / 0.25), lessThan(z, vec3(0.0)));
        col += dog * exp(-dy * dy / 0.9) * 2.2 * smoothstep(58.0, 40.0, elev);
    }
    if (pillar > 0.0) {
        vec2 h = normalize(rd.xz + vec2(1e-6)), hl = normalize(L.xz + vec2(1e-6));
        float side = degrees(acos(clamp(dot(h, hl), -1.0, 1.0)));
        col += vec3(1.0, 0.95, 0.88) * pillar * 1.6 * exp(-side * side / 0.8) * exp(-abs(dy) / 6.0) * smoothstep(20.0, 6.0, elev);
    }
    return col;
}
