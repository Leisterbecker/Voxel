#ifndef SEAICE_GLSL
#define SEAICE_GLSL
// Ice on the sea (D-W45). Thickness and floes of a place are a function of its voxel column: twin of SeaIceField in
// engine/world/SeaIce.cpp, which decides where bodies stand. Needs common.glsl.

// Flowing water at sea level is the sea (SeaIceField::isSea).
bool seaIceNear() { return U.seaIceLook.y > 0.5; }
bool isSea(float altitudeM) { return altitudeM > U.seaIceLook.x - 0.35 - U.seaIceLook.w && altitudeM < U.seaIceLook.x + 0.15 + U.seaIceLook.w; }

// Thickness (m) at `relM`, m relative to the render origin.
float seaIceAt(vec2 relM) {
    float h = U.seaIce.x + dot(U.seaIce.yz, relM);
    if (h < -0.06) return 0.0;
    vec2 xz = relM + vec2(U.origin.xz) * U.camPos.w;
    float n = valueNoise2(xz / 1700.0) * 0.6 + valueNoise2(xz / 430.0) * 0.4 - 0.5;
    return max(h + n * (0.05 + 0.3 * clamp(h, 0.0, 1.0)), 0.0);
}
// Open water between the floes: 0 = closed sheet .. 1 = none left.
float seaOpenAt(vec2 relM) {
    float o = clamp(U.seaIceOpen.x + dot(U.seaIceOpen.yz, relM), 0.0, 1.0);
    vec2 xz = relM + vec2(U.origin.xz) * U.camPos.w;
    return clamp(o + 1.8 * min(o, 1.0 - o) * (valueNoise2(xz / 140.0) - 0.5), 0.0, 1.0);
}

struct SeaFloe {
    float edge; // m inside the floe, < 0: water between floes
    float seam; // m to the nearest seam that has not opened yet
    float tone; // 0..1, its own shade
    uint side;  // of that seam, the same from both sides
};
// Cell of `size` voxels and the place in it 0..1.
ivec2 seaCell(ivec2 v, int size, out vec2 f) {
    ivec2 c = ivec2(floor(vec2(v) / float(size)));
    c += ivec2(greaterThanEqual(v - c * size, ivec2(size))) - ivec2(lessThan(v - c * size, ivec2(0))); // floats are not exact far out
    f = (vec2(v - c * size) + 0.5) / float(size);
    return c;
}
vec2 seaSeed(ivec2 c, uint salt, out uint h) {
    h = hash3i(ivec3(c, int(salt & 0x7FFFFFFFu)));
    return 0.08 + 0.84 * vec2(h & 1023u, (h >> 10) & 1023u) / 1023.0;
}
// Large plates break into smaller ones as the sheet opens, some early, some late; smaller floes and rubble drift in the
// leads between them. Twin of SeaIceField::floe. `column`: level-0 voxel column in the world.
SeaFloe seaFloe(ivec2 column, float open) {
    float o = 1.0 - pow(1.0 - open, 1.7); // so that `open` is about the share of water
    float vs = U.camPos.w, largest = U.seaIceOpen.w * vs;
    // Breaks are neither straight nor smooth: the place is shifted by noise of four sizes.
    const vec4 LENGTH = vec4(47.0, 15.0, 4.7, 1.3), SHIFT = vec4(20.0, 7.5, 2.2, 0.6);
    vec2 bend = vec2(0.0);
    for (int k = 0; k < 4; ++k) {
        vec2 f;
        ivec2 c = seaCell(column, max(int(LENGTH[k] / vs + 0.5), 1), f);
        f = f * f * (3.0 - 2.0 * f);
        for (int i = 0; i < 4; ++i) {
            uint h = hash3i(ivec3(c + ivec2(i & 1, i >> 1), 6047 + k));
            bend += (vec2(h & 0xFFFFu, h >> 16) / 65535.0 - 0.5) * (SHIFT[k] * ((i & 1) != 0 ? f.x : 1.0 - f.x) * ((i >> 1) != 0 ? f.y : 1.0 - f.y));
        }
    }
    SeaFloe r = SeaFloe(1e9, 1e9, 0.0, 0u);
    float size = largest, from = 0.0; // from: openness at which the plate around has broken
    float room = 0.0;  // m from here to the plates or larger floes around
    float width = 0.0; // m, half the lead here
    uint parent = 6011u;
    for (int level = 0; level < 8; ++level) { // 0..3 plates breaking up, 4..7 what drifts in the water between them
        bool loose = level >= 4;
        vec2 f;
        ivec2 c = seaCell(column, max(int(size / vs + 0.5), 1), f);
        f += bend / size;
        c += ivec2(floor(f));
        f -= floor(f);
        ivec2 best = ivec2(0);
        vec2 a = vec2(0.0);
        uint ha = 0u, h;
        float da = 1e9;
        for (int k = 0; k < 9; ++k) {
            ivec2 at = ivec2(k % 3, k / 3) - 1;
            vec2 s = vec2(at) + seaSeed(c + at, parent, h);
            float d = dot(f - s, f - s);
            if (d < da) da = d, a = s, ha = h, best = at;
        }
        float own = float(ha >> 20) / 4095.0;
        float shown = loose ? 1.0 : smoothstep(from - 0.1, from + 0.05, o); // seams of a plate about to break
        r.tone = level == 0 || loose ? own : mix(r.tone, own, shown);
        float left = clamp((0.55 + 0.45 * own - o) / 0.25, 0.0, 1.0); // loose floes melt one by one
        bool there = loose && (hash32(ha) & 1023u) < 560u && left > 0.0 && size < 1.6 * width; // no larger than the lead
        float edge = 1e9, border = 1e9;
        for (int k = 0; k < 9; ++k) {
            if (k == 4) continue;
            ivec2 at = best + ivec2(k % 3, k / 3) - 1;
            vec2 s = vec2(at) + seaSeed(c + at, parent, h);
            float d = dot(0.5 * (a + s) - f, normalize(s - a)) * size;
            // Every seam gives way at its own openness: until then its two sides are one floe.
            float hold = from + (1.0 - from) * 0.45 * float(hash32(ha ^ h) & 1023u) / 1023.0;
            float x = max(o - hold, 0.0) / (1.0 - hold);
            border = min(border, d);
            if (!loose && x <= 0.0) {
                float seam = d + 2.0 * (1.0 - shown);
                if (seam < r.seam) r.seam = seam, r.side = ha ^ h;
                continue;
            }
            float gap = loose ? size * (0.05 + 0.12 * own + 0.45 * (1.0 - left)) + 0.2 : size * (0.06 * x + 0.7 * x * x * x * x) + 1.6 * x;
            float e = d - gap, worn = min(1.5 * gap, 0.2 * size); // corners are worn off
            float t = max(worn - abs(edge - e), 0.0) / max(worn, 1e-3);
            edge = min(edge, e) - 0.25 * worn * t * t;
            if (!loose && edge < r.edge && e <= edge + 0.25 * worn) width = gap;
        }
        parent = ha;
        size /= 2.7;
        if (!loose) {
            r.edge = min(r.edge, edge);
            from += (1.0 - from) * (0.04 + 0.8 * own);
            if (level < 3 && o > from - 0.1) continue;
            if (r.edge > -0.8) break; // on a plate, or right beside it
            room = -r.edge - 0.5;
            level = 3;
            size = 0.24 * largest;
            parent = 6053u;
        } else {
            if (there) {
                r.edge = max(r.edge, min(edge, room));
                break;
            }
            room = min(room, border);
            if (room < 0.3) break;
        }
    }
    return r;
}

// Young ice, too thin to carry: round pancakes with raised rims, rubbed against each other by the swell, in a dull slush.
// x: 0..1 from the rim to the middle (< 0 between them), y: random per pancake.
vec2 seaPancake(vec2 xz, float grown) {
    vec2 best = vec2(-1.0, 0.0);
    for (int k = 0; k < 18; ++k) { // large ones, then small ones that fill the gaps
        int n = k % 9;
        bool small = k >= 9;
        if (small && best.x > 0.0) break;
        vec2 p = xz / (small ? 0.63 : 1.7);
        ivec2 c = ivec2(floor(p)) + ivec2(n % 3, n / 3) - 1;
        uint h = hash3i(ivec3(c, small ? 6043 : 6029));
        vec2 s = vec2(c) + 0.25 + 0.5 * vec2(h & 1023u, (h >> 10) & 1023u) / 1023.0;
        float own = float((h >> 20) & 1023u) / 1023.0;
        float in1 = 1.0 - length(p - s) / (mix(0.26, 0.5, own) * mix(0.6, 1.3, grown));
        if (in1 > best.x) best = vec2(in1, own);
    }
    return best;
}

// Share of the sea covered by ice, for places seen as a whole (far land, waves).
float seaCover(vec2 relM) {
    if (!seaIceNear()) return 0.0;
    float h = seaIceAt(relM);
    return smoothstep(0.0, 0.8 * U.seaIce.w, h) * (1.0 - smoothstep(0.05, 0.8, seaOpenAt(relM))); // as the pattern of floes covers it
}

// The surface of the sea at one point, read once per pixel (every inlined copy costs a lot of compile time).
struct SeaSurface {
    float ice;    // m
    bool closed;  // ice, seen as solid ground by the ray marcher; else open water
    SeaFloe floe;
    vec2 cake;    // seaPancake
    vec2 xz;      // m, middle of the voxel; wraps far away from any seam one would notice
};
SeaSurface gSea = SeaSurface(0.0, false, SeaFloe(1.0, 1.0, 0.0, 0u), vec2(0.0), vec2(0.0));
void readSea(vec3 p) { // relative level-0 units
    ivec2 column = ivec2(floor(p.xz)) + U.origin.xz;
    vec2 relM = p.xz * U.camPos.w;
    gSea.ice = seaIceNear() ? seaIceAt(relM) : 0.0;
    gSea.closed = false;
    if (gSea.ice <= 0.0) return;
    gSea.floe = seaFloe(column, seaOpenAt(relM));
    gSea.xz = (vec2(column & 0xFFFF) + 0.5) * U.camPos.w;
    float grown = gSea.ice / U.seaIce.w;
    if (grown < 3.0) gSea.cake = seaPancake(gSea.xz, min(grown, 1.0));
    // Young ice: a film only calms the water, then come the pancakes.
    gSea.closed = gSea.floe.edge > 0.0 && (grown >= 1.0 || (grown > 0.12 && gSea.cake.x > 0.0));
}

// Open water at the point read by readSea: how far ice in it hides its mirror image (dull slush between young ice, the foot
// of the floes beside them).
float seaDull(float fresnel) {
    if (gSea.ice <= 0.0) return 0.0;
    if (gSea.ice < U.seaIce.w) return 0.75 * smoothstep(0.0, 0.5, gSea.ice / U.seaIce.w);
    return 0.45 * smoothstep(-0.5, 0.0, gSea.floe.edge) * (1.0 - fresnel);
}

// Look of the ice at the point read by readSea: rgb albedo, a: opacity.
vec4 seaIceLook(float footprint) {
    vec2 xz = gSea.xz;
    float ice = gSea.ice, vox = hashF(ivec3(floor(xz / U.camPos.w), 6037));
    float grown = clamp(ice / U.seaIce.w, 0.0, 1.0);
    float fine = 1.0 - smoothstep(0.12, 0.5, footprint);
    float tone = valueNoise2(xz * 0.13 + 7.0) * 0.6 + valueNoise2(xz * 0.7 + 31.0) * 0.4;
    // Sheet: brine and air bubbles make it milky, blue-green where it is bare and thin, white where old snow froze onto it.
    float thick = smoothstep(0.1, 0.9, ice);
    vec3 bare = mix(vec3(0.34, 0.45, 0.5), vec3(0.5, 0.63, 0.68), thick);
    vec3 col = mix(bare, vec3(0.74, 0.8, 0.84), smoothstep(0.35, 0.65, tone) * mix(0.45, 0.9, thick));
    // The pancakes it froze together from stay visible while it is thin.
    float relic = 1.0 - smoothstep(1.0, 3.0, ice / U.seaIce.w);
    if (relic > 0.0 && footprint < 0.9) {
        vec2 cake = gSea.cake;
        float rim = 1.0 - smoothstep(0.1, 0.26, cake.x);
        vec3 c = mix(vec3(0.27, 0.35, 0.4), vec3(0.46, 0.54, 0.59), cake.y) * (0.9 + 0.2 * tone);
        c = cake.x < 0.0 ? vec3(0.24, 0.32, 0.37) : mix(c, vec3(0.62, 0.68, 0.72), rim);
        col = mix(col, c, relic * (1.0 - smoothstep(0.4, 0.9, footprint)));
    }
    float a = mix(0.8, 1.0, smoothstep(0.03, 0.35, ice));
    SeaFloe f = gSea.floe;
    if (ice >= U.seaIce.w) {
        // Seams: some are ridges of broken blocks pushed up, some leads that froze over again, dark and smooth.
        float kind = float((f.side >> 10) & 1023u) / 1023.0;
        if (f.seam < f.edge) { // still closed
            float wide = mix(0.25, 1.4, float((f.side >> 20) & 1023u) / 1023.0);
            if (kind < 0.45) {
                float ridge = 1.0 - smoothstep(0.4 * wide, wide, f.seam + 0.5 * (vox - 0.5));
                col = mix(col, mix(vec3(0.52, 0.68, 0.76), vec3(0.9, 0.93, 0.95), vox), ridge * thick);
            } else if (kind > 0.8) {
                float lead = 1.0 - smoothstep(0.8 * wide, 0.9 * wide, f.seam);
                col = mix(col, vec3(0.24, 0.33, 0.38), 0.85 * lead);
            }
            col = mix(col, vec3(0.3, 0.42, 0.48), fine * 0.7 * (1.0 - smoothstep(0.03, 0.1, f.seam)));
        }
        col = mix(col, vec3(0.88, 0.92, 0.94), 0.75 * (1.0 - smoothstep(0.15, 0.55, f.edge + 0.2 * (vox - 0.5)))); // rim washed up by the swell
        // Each floe has its own shade.
        col *= mix(1.0, 0.88 + 0.2 * f.tone, smoothstep(0.0, 0.2, U.seaIceOpen.x));
    }
    // Melt ponds in the warm part of the year.
    float pond = U.seaIceLook.z * smoothstep(0.56, 0.6, valueNoise2(xz * 0.31 + 61.0) * 0.7 + valueNoise2(xz * 1.3 + 17.0) * 0.3) * step(0.8, f.edge);
    col = mix(col, vec3(0.2, 0.5, 0.58), 0.85 * pond);
    return vec4(col * (1.0 + 0.1 * fine * (vox - 0.5)), a);
}
#endif
