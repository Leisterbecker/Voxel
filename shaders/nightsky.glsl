// Stars, Milky Way, moon and shooting stars (D-W41, engine/world/NightSky.*). Included by atmosphere.glsl.

vec3 rotateAxis(vec3 v, vec3 axis, float angle) {
    float c = cos(angle), s = sin(angle);
    return v * c + cross(axis, v) * s + axis * dot(axis, v) * (1.0 - c);
}
// Direction among the stars: they turn once a day around the pole and once a year against the sun.
vec3 starDir(vec3 rd) { return rotateAxis(rd, A.starAxis.xyz, A.starAxis.w); }

// The disc of our galaxy in the star sky: its pole, tilted 63 degrees to the pole of the sky, and its bright middle.
void galaxyAxes(out vec3 pole, out vec3 middle) {
    vec3 up = A.starAxis.xyz, u = normalize(cross(up, vec3(1.0, 0.0, 0.0)));
    pole = 0.454 * up + 0.891 * u;
    vec3 v = cross(pole, up);
    middle = normalize(v * 0.88 - cross(v, pole) * 0.47);
}

float galaxyNoise(vec3 p, int octaves) {
    float s = 0.0, a = 0.5;
    for (int i = 0; i < octaves; ++i) { s += a * valueNoise3(p); p = p * 2.13 + 17.3; a *= 0.55; }
    return s; // about -1..1
}

// Light of the Milky Way towards `d` (starDir), and how dense the stars stand there (0 far from it, 1 in it).
vec3 milkyWay(vec3 d, int octaves, out float dense) {
    dense = 0.0;
    vec3 pole, middle;
    galaxyAxes(pole, middle);
    float b = dot(d, pole);
    if (abs(b) > 0.62 || A.nightLook.x <= 0.0) return vec3(0.0);
    float toMiddle = 0.5 + 0.5 * dot(normalize(d - pole * b), middle); // 0 opposite, 1 at the middle
    float bulge = pow(toMiddle, 14.0);
    float cloudy = galaxyNoise(d * 5.0, octaves);
    float w = mix(0.13, 0.25, bulge) * (1.0 + 0.35 * cloudy);
    float band = exp(-b * b / (w * w));
    dense = band;
    float light = band * mix(0.35, 1.0, toMiddle * toMiddle) * (0.75 + 0.75 * cloudy) + 0.9 * bulge * exp(-b * b / 0.03);
    // Dust in front of it: dark lanes along the middle line, torn at the edges, a long rift from the middle on.
    float torn = galaxyNoise(d * 9.0 + 41.0, octaves);
    float lane = exp(-pow((b - 0.03 * sin(5.0 * dot(d, middle)) - 0.06 * torn) / 0.055, 2.0));
    light *= 1.0 - 0.82 * lane * smoothstep(-0.35, 0.3, torn + 0.5 * toMiddle - 0.2);
    vec3 tint = mix(vec3(0.72, 0.84, 1.0), vec3(1.0, 0.86, 0.68), clamp(bulge * 1.3 + 0.25 * lane, 0.0, 1.0));
    // Glowing gas clouds, here and there a reddish spot.
    float gas = smoothstep(0.42, 0.75, galaxyNoise(d * 13.0 + 90.0, min(octaves, 3))) * band;
    return A.nightLook.x * A.nightLook.z * (tint * max(light, 0.0) * 0.021 + vec3(0.014, 0.0035, 0.0055) * gas);
}

// Light of all stars together on the ground, more than the picture of the sky shows: the eye gets used to the dark.
vec3 starlight() { return vec3(0.62, 0.78, 1.0) * A.nightLook.y; }

// Color of a star by its heat: red giants, sun-like, blue ones. Few are strongly colored.
vec3 starTint(float r) {
    return r < 0.18 ? mix(vec3(1.0, 0.55, 0.3), vec3(1.0, 0.8, 0.58), r / 0.18)
                    : mix(vec3(1.0, 0.9, 0.78), vec3(0.68, 0.8, 1.0), smoothstep(0.18, 1.0, r));
}

// One layer of stars: cells of a grid on the unit sphere, a share of them holds a star. `steep`: how much rarer bright ones are.
vec3 starLayer(vec3 d, float cells, float share, float steep, float faint, float bright, float size, float high, int salt) {
    ivec3 cell = ivec3(floor(d * cells));
    uint h = hash3i(cell + ivec3(4099 + salt));
    if (float(h & 0xFFFu) > share * 4096.0) return vec3(0.0);
    vec3 jitter = vec3(float((h >> 12) & 0x3FFu), float((h >> 22) & 0x3FFu), float(hash32(h) & 0x3FFu)) / 1023.0;
    vec3 off = d - normalize(vec3(cell) + 0.15 + 0.7 * jitter);
    float ang2 = dot(off, off);
    float drawn = max(size, 1.1 * U.camForward.w / float(U.flags.w)); // at least about a pixel, or it would flicker
    float weaker = size / drawn;
    size = drawn;
    if (ang2 > 60.0 * size * size) return vec3(0.0);
    float r = hashF(cell + ivec3(7 + salt, 1, 3));
    float magnitude = faint + bright * pow(r, steep);
    // Air makes them twinkle, more so close to the horizon.
    float t = A.cloudType.w * (3.0 + 5.0 * r) + r * 40.0;
    float twinkle = 1.0 + mix(0.45, 0.12, high) * sin(t) * sin(t * 0.63 + 2.0);
    float glow = exp(-ang2 / (size * size)) + 0.02 * smoothstep(1.0, 6.0, magnitude) * exp(-ang2 / (14.0 * size * size));
    return starTint(hashF(cell + ivec3(3, 9 + salt, 2))) * (magnitude * twinkle * glow * weaker);
}

vec3 starField(vec3 rd) {
    vec3 d = starDir(rd);
    float dense, high = clamp(rd.y * 2.0, 0.0, 1.0);
    vec3 col = milkyWay(d, 5, dense);
    col += starLayer(d, 150.0, 0.035 + 0.07 * dense, 6.0, 0.07 * A.nightLook.z, 2.4, 0.0011, high, 0);
    if (A.nightLook.z > 0.3) col += A.nightLook.z * starLayer(d, 260.0, 0.02 + 0.20 * dense, 3.0, 0.03, 0.2, 0.0009, high, 500); // the faint ones make up the band
    col += starLayer(d, 19.0, 0.035, 2.5, 1.8, 7.0, 0.0014, high, 900);                  // the brightest: figures one can find again
    return col;
}
// The same without single stars, for what the sky lights and what dull surfaces mirror.
vec3 starGlow(vec3 rd) {
    float dense;
    return milkyWay(starDir(rd), 2, dense);
}

// Share of the starlight the moon's disc lets pass (0 behind it, also behind its dark part).
float moonCovers(vec3 rd) {
    float rad = A.moonIlluminance.w;
    return smoothstep(cos(rad), cos(rad * 0.95), dot(rd, A.moonDir.xyz));
}
// Moon disc with phase (lit from the sun direction), dark seas and bright craters.
vec3 moonDisc(vec3 rd) {
    vec3 m = A.moonDir.xyz;
    float rad = A.moonIlluminance.w;
    float c = dot(rd, m);
    if (c < cos(rad * 1.02)) return vec3(0.0);
    vec3 t, b;
    atmoBasis(m, t, b);
    vec2 q = vec2(dot(rd, t), dot(rd, b)) / rad;
    float q2 = dot(q, q);
    float edge = 1.0 - smoothstep(0.92, 1.0, q2);
    if (edge <= 0.0) return vec3(0.0);
    vec3 n = q.x * t + q.y * b - sqrt(max(1.0 - q2, 0.0)) * m; // sphere normal facing the viewer
    float lit = smoothstep(-0.05, 0.15, dot(n, A.sunDir.xyz));
    float maria = 0.62 + 0.38 * smoothstep(0.35, 0.65, fbm2(q * 2.2 + 3.7, 3));
    vec3 earthshine = vec3(0.7, 0.85, 1.0) * 0.32 * (1.0 - A.moonDir.w); // the planet lights the thin crescent's dark side
    earthshine *= (1.0 - A.eclipse.z) * (1.0 - 0.85 * A.eclipse.y);
    vec3 radiance = A.moonIlluminance.rgb * maria * (lit * 22.0 + 0.05 + earthshine);
    if (A.eclipse.z > 0.0) {
        // Total or partial eclipse of the moon (D-W57): the round shadow of the planet, dusky at its rim; inside only the red
        // light of all sunsets around the planet arrives, brighter near the rim, where a little blue mixes in.
        float d = length(rd + A.sunDir.xyz) / rad;
        float umbra = smoothstep(2.78, 2.56, d), half_ = smoothstep(4.3, 2.7, d);
        vec3 copper = mix(vec3(0.075, 0.012, 0.004), vec3(0.20, 0.052, 0.018), smoothstep(0.6, 2.4, d)) + vec3(0.02, 0.04, 0.06) * smoothstep(2.3, 2.7, d);
        radiance *= mix(vec3(1.0 - 0.6 * half_), copper, umbra);
    }
    return radiance * edge;
}

// Around the covered sun (D-W57): the corona, white streamers longer along the sun's equator, a thin red rim with flames, and
// the last bead of sunlight like the stone on a ring.
vec3 corona(vec3 rd) {
    vec3 m = A.moonDir.xyz, t, b;
    if (dot(rd, m) < 0.94) return vec3(0.0);
    float rad = A.moonIlluminance.w;
    atmoBasis(A.sunDir.xyz, t, b);
    vec2 q = vec2(dot(rd, t), dot(rd, b)) / A.sunDir.w;
    float r = length(q), behind = smoothstep(rad * 0.985, rad * 1.01, length(rd - m));
    if (behind <= 0.0) return vec3(0.0);
    vec2 u = q / max(r, 1e-3);
    float rays = 0.5 + 0.5 * valueNoise3(vec3(u * 3.1, 7.0)), fine = 0.5 + 0.5 * valueNoise3(vec3(u * 11.0, 3.0 + 0.25 * r));
    float belt = abs(u.x * 0.92 + u.y * 0.39); // the equator lies aslant
    float reach = mix(0.45, 1.5, rays * rays) * mix(0.55, 1.6, belt * belt) * mix(0.75, 1.2, fine);
    float out_ = max(r - 1.0, 0.0);
    float light = 0.75 * exp(-out_ * 4.5) + 0.32 * exp(-out_ / max(reach, 0.1)) * (0.6 + 0.6 * fine) + 0.05 * exp(-out_ * 0.35);
    vec3 col = mix(vec3(1.0, 0.98, 0.95), vec3(0.78, 0.88, 1.0), clamp(out_ * 0.5, 0.0, 1.0)) * light;
    float flame = smoothstep(0.62, 0.8, 0.5 + 0.5 * valueNoise3(vec3(u * 5.0, 21.0)));
    col += vec3(1.6, 0.22, 0.35) * smoothstep(1.42 + 0.13 * flame, 1.32, r) * (0.25 + flame);
    vec3 off = A.sunDir.xyz - m;
    if (A.eclipse.x > 0.0 && dot(off, off) > 1e-12) {
        float far = length(rd - normalize(A.sunDir.xyz + normalize(off) * A.sunDir.w)) / A.sunDir.w;
        col += vec3(1.0, 0.97, 0.9) * (5.0 * exp(-far * 6.0) + 0.7 * exp(-far * 1.6)) * smoothstep(0.0, 0.004, A.eclipse.x) * smoothstep(0.05, 0.01, A.eclipse.x);
    }
    return col * (A.eclipse.y * behind * 0.55);
}
// Dusk all around: beyond the shadow of the moon the sun shines, its light comes in over the horizon from every side.
vec3 eclipseDusk(vec3 rd) {
    float low = exp(-max(rd.y, 0.0) * 9.0), wide = exp(-max(rd.y, 0.0) * 2.5);
    return A.eclipse.y * (vec3(1.0, 0.46, 0.17) * 0.05 * low + vec3(0.32, 0.36, 0.62) * 0.012 * wide);
}

// The shooting star of the moment: a bright head on a great circle with a tail behind it.
vec3 shootingStar(vec3 rd) {
    if (A.meteorTo.w <= 0.0) return vec3(0.0);
    vec3 from = A.meteorFrom.xyz, to = A.meteorTo.xyz, axis = normalize(cross(from, to));
    float across = dot(rd, axis);
    if (abs(across) > 0.02) return vec3(0.0);
    float along = atan(dot(cross(from, rd), axis), dot(from, rd)), len = acos(clamp(dot(from, to), -1.0, 1.0));
    float p = A.meteorFrom.w, head = len * min(p, 1.0);
    if (along < -0.01 || along > head + 0.01) return vec3(0.0);
    float width = 0.0011, fade = 1.0 - clamp(p - 1.0, 0.0, 1.0);
    float behind = head - along, rise = smoothstep(0.0, 0.25 * len, along); // it brightens on its way
    float tail = exp(-max(behind, 0.0) / (0.35 * len)) * rise * fade * fade;
    float line = exp(-across * across / (width * width * mix(1.0, 0.3, clamp(behind / len, 0.0, 1.0))));
    float ball = p < 1.0 ? exp(-(across * across + behind * behind) / (width * width * 4.0)) : 0.0;
    vec3 col = mix(vec3(0.55, 1.0, 0.75), vec3(1.0, 0.75, 0.5), clamp(behind / (0.5 * len), 0.0, 1.0));
    return A.meteorTo.w * (col * tail * line * 1.3 + vec3(0.95, 1.0, 0.95) * ball * 6.0 * rise);
}

// What calm water shows of the stars (a point light needs its own place in the mirror: skyColor without discs has none).
vec3 mirroredStars(vec3 r) {
    if (A.storm.w <= 0.0 || r.y <= 0.02) return vec3(0.0);
    float open = 1.0 - clamp(A.clouds.x * A.clouds.y * 1.6, 0.0, 1.0);
    if (open <= 0.0) return vec3(0.0);
    vec3 stars = max(starField(r) - starGlow(r), vec3(0.0)) * A.storm.z * A.storm.w * (1.0 - moonCovers(r));
    return (stars + shootingStar(r)) * transmittanceToTop(cameraRadius(), r.y) * open;
}
