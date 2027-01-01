// Water on the lens after surfacing (D-R38): first a sheet of water runs off the picture, then drops stay behind; some let
// go and run down, leave small beads and take the drops in their way along. Everything is a function of the time since the
// eye came out of the water (U.lensWater.x), nothing is stored. Lengths in picture heights, y downwards.
// What a drop shows is the picture of the last frame, upside down as in any drop. Needs loadHistory (taa.comp).

const float LENS_RUNNER = 0.115; // width of a column with one running drop

int gLensSeed = 0;      // which set of drops: counts the dives, or the rounds of the rain
float gLensRun = 0.0;   // share of the columns with a running drop
float lensHash(ivec2 c, int k) { return hashF(ivec3(c, k + gLensSeed * 17)); }

vec3 lensPicture(vec2 q, ivec2 size) { return loadHistory(ivec2(floor(q * float(size.y))), size); }

// One drop: d = position in it (-1..1), grown: radius. rgb: what it shows, a: coverage.
vec4 lensDrop(vec2 q, vec2 center, vec2 radius, ivec2 size) {
    vec2 d = (q - center) / radius;
    float r = length(d), soft = 1.6 / (radius.x * float(size.y));
    if (r >= 1.0 || radius.x * float(size.y) < 0.8) return vec4(0.0);
    // The rim bends the light most: it shows the far ends of the picture.
    vec2 to = -d * (0.35 + 0.65 * r * r) * min(12.0 * radius.x, 0.24);
    vec2 aspect = vec2(float(size.x) / float(size.y), 1.0);
    vec3 sum = vec3(0.0);
    for (int i = 0; i < 4; ++i) {
        vec2 at = center + to + (vec2(i & 1, i >> 1) - 0.5) * 0.012;
        at = aspect - abs(aspect - abs(at)); // mirrored at the edges
        sum += 0.25 * lensPicture(at, size);
    }
    sum *= 1.08 - 0.5 * smoothstep(0.55, 1.0, r) * (0.65 - 0.35 * d.y); // dark rim, less so at the bottom, where it shows the sky
    return vec4(sum, 1.0 - smoothstep(1.0 - soft, 1.0, r));
}

// The running drop of a column: its way down. x of the path at height y; y of the head at time t (< -0.5: not yet running).
float runnerX(int col, float y) {
    float h = lensHash(ivec2(col, 0), 3), k = lensHash(ivec2(col, 0), 4);
    return (float(col) + 0.32 + 0.36 * h) * LENS_RUNNER + 0.010 * sin(17.0 * y + 40.0 * k) + 0.005 * sin(41.0 * y + 90.0 * h);
}
float runnerY(int col, float t) {
    if (lensHash(ivec2(col, 0), 5) > gLensRun) return -1.0;
    float s = t - 0.3 - 3.2 * lensHash(ivec2(col, 0), 6);
    if (s < 0.0) return -1.0;
    float v = 0.16 + 0.22 * lensHash(ivec2(col, 0), 7), w = 2.0 + 3.0 * lensHash(ivec2(col, 0), 8);
    return -0.1 + 0.6 * lensHash(ivec2(col, 0), 9) + v * (s - 0.95 * sin(w * s) / w); // stops and goes
}
float runnerRadius(int col) { return 0.009 + 0.008 * lensHash(ivec2(col, 0), 10); }

// The running drop of the column of q, with its wet track and the beads that break off it.
vec3 lensRunner(vec3 color, vec2 q, ivec2 size, float t, float grown) {
    int col = int(floor(q.x / LENS_RUNNER));
    float head = runnerY(col, t);
    if (head > -0.2) {
        float r = runnerRadius(col) * grown, x = runnerX(col, q.y), up = head - q.y;
        if (up > 0.0 && up < 0.34) { // the wet track behind it, and the beads it breaks up into
            float w = r * 0.62 * (1.0 - up / 0.34), e = (q.x - x) / max(w, 1e-4);
            if (abs(e) < 1.0) {
                float a = (1.0 - e * e) * (1.0 - up / 0.34);
                color = mix(color, lensPicture(q - vec2(e * abs(e) * 0.03, 0.0), size) * (1.0 - 0.12 * abs(e)), min(2.0 * a, 1.0));
            }
        }
        float gap = 0.031;
        int b = int(floor(q.y / gap));
        float by = (float(b) + 0.35 + 0.3 * lensHash(ivec2(col, b), 40)) * gap, behind = head - by;
        if (behind > r && behind < 0.75 && lensHash(ivec2(col, b), 41) < 0.6) {
            float br = r * (0.22 + 0.25 * lensHash(ivec2(col, b), 42)) * (1.0 - behind / 0.75);
            vec4 d = lensDrop(q, vec2(runnerX(col, by), by), vec2(br, br * 1.15), size);
            color = mix(color, d.rgb, d.a);
        }
        vec2 shape = vec2(1.0, q.y < head ? 1.7 : 1.1); // drawn out upwards
        vec4 d = lensDrop(q, vec2(runnerX(col, head), head), r * shape, size);
        color = mix(color, d.rgb, d.a);
    }
    return color;
}

vec3 wetLens(vec3 color, ivec2 px, ivec2 size) {
    float t = U.lensWater.x, much = U.lensWater.y;
    if (t < 0.0 || much <= 0.0) return color;
    gLensSeed = int(U.lensWater.z);
    gLensRun = 0.75 * much;
    vec2 q = (vec2(px) + 0.5) / float(size.y);

    // The sheet running off: its upper edge moves down, below it the picture swims.
    float edge = -0.25 + 1.5 * t + 0.07 * sin(5.0 * q.x + 1.3) + 0.035 * sin(13.0 * q.x + 2.0 * t) + 0.012 * sin(37.0 * q.x);
    float sheet = smoothstep(edge, edge + 0.10, q.y) * exp(-1.1 * t) * much;
    if (sheet > 0.004) {
        vec2 f = vec2(q.x, q.y - 0.9 * t);
        vec2 bend = vec2(sin(23.0 * f.x + 3.0 * sin(6.0 * f.y)) + 0.6 * sin(51.0 * f.x + 9.0 * f.y), sin(9.0 * f.y + 4.0 * sin(7.0 * f.x)) + 0.4 * sin(29.0 * f.y));
        // Fold at the edge: a bead of water along it.
        float fold = smoothstep(edge, edge + 0.03, q.y) * (1.0 - smoothstep(edge + 0.03, edge + 0.10, q.y));
        color = mix(color, lensPicture(q + bend * 0.013 * sheet + vec2(0.0, 0.05 * fold * much), size), smoothstep(0.0, 0.08, sheet));
    }

    // Drops that stay, small and large. Each lies inside its cell; they come out from under the sheet and dry one by one.
    for (int layer = 0; layer < 2; ++layer) {
        float cell = layer == 0 ? 0.047 : 0.104;
        vec2 g = q / cell + vec2(0.37, 0.61) * float(layer);
        ivec2 c = ivec2(floor(g));
        if (lensHash(c, 20 + layer) > (layer == 0 ? 0.42 : 0.30) * much) continue;
        float h = lensHash(c, 22 + layer), life = 1.6 + 6.0 * lensHash(c, 24 + layer);
        float r = cell * (0.10 + 0.19 * h * h);
        vec2 center = (vec2(c) + 0.32 + 0.36 * vec2(lensHash(c, 26 + layer), lensHash(c, 28 + layer)) - vec2(0.37, 0.61) * float(layer)) * cell;
        float free = -0.25 + 1.5 * t - center.y; // the edge of the sheet has passed
        r *= smoothstep(-0.05, 0.12, free) * sqrt(clamp((life - t) / 1.2, 0.0, 1.0));
        int col = int(floor(center.x / LENS_RUNNER));
        if (runnerY(col, t) > center.y && abs(center.x - runnerX(col, center.y)) < runnerRadius(col) + r) continue; // taken along
        vec4 d = lensDrop(q, center, r * vec2(1.0, 1.0 + 0.25 * h), size);
        color = mix(color, d.rgb, d.a);
    }

    return lensRunner(color, q, size, t, 1.0);
}

// Rain and spray that hit the lens (D-R39). U.lensWater.w: how wet it is, 0..1. Every cell has its own rhythm: a drop hits,
// stays, dries; in the next round it lands elsewhere. With less rain fewer cells take part, and their drops shrink away.
vec3 rainLens(vec3 color, ivec2 px, ivec2 size) {
    float wet = U.lensWater.w, time = U.swayTime.x;
    if (wet <= 0.004) return color;
    vec2 q = (vec2(px) + 0.5) / float(size.y);
    for (int layer = 0; layer < 3; ++layer) {
        float cell = layer == 0 ? 0.033 : layer == 1 ? 0.071 : 0.150;
        vec2 shift = vec2(0.37, 0.61) * float(layer) + 0.2;
        ivec2 c = ivec2(floor(q / cell + shift));
        gLensSeed = 101 + layer;
        float period = 3.5 + 5.0 * lensHash(c, 1), at = time / period + lensHash(c, 2), turn = floor(at), age = (at - turn) * period;
        gLensSeed = 200 + layer + 3 * (int(turn) & 1023);
        float share = (layer == 0 ? 0.42 : layer == 1 ? 0.34 : 0.22) * wet, pick = lensHash(c, 3);
        if (pick > share) continue;
        float h = lensHash(c, 4);
        float r = cell * (0.09 + 0.17 * h * h) * smoothstep(0.0, 0.05, share - pick + 0.02);
        r *= smoothstep(0.0, 0.05, age) * (1.0 + 0.35 * exp(-14.0 * age)) * sqrt(clamp((0.92 * period - age) / (0.4 * period), 0.0, 1.0)); // spreads as it hits, then dries
        vec2 center = (vec2(c) + 0.30 + 0.40 * vec2(lensHash(c, 5), lensHash(c, 6)) - shift) * cell;
        vec4 d = lensDrop(q, center, r * vec2(1.0, 1.0 + 0.25 * lensHash(c, 7)), size);
        color = mix(color, d.rgb, d.a);
    }
    // Where enough comes together, a drop runs down.
    const float ROUND = 7.0;
    int col = int(floor(q.x / LENS_RUNNER));
    gLensSeed = 90;
    float at = time / ROUND + lensHash(ivec2(col, 1), 1);
    gLensSeed = 300 + (int(floor(at)) & 1023);
    gLensRun = 0.45 * wet * wet;
    return lensRunner(color, q, size, fract(at) * ROUND, 0.8 * smoothstep(0.0, 0.08, gLensRun - lensHash(ivec2(col, 0), 5)) * smoothstep(1.0, 0.9, fract(at)));
}
