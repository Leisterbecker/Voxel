// Northern and southern lights (D-W27), included by atmosphere.glsl. Curtains of glowing air between 95 and 350 km:
// thin folded sheets along the auroral oval, whose pattern depends only on the place below (the field lines stand
// almost upright), so the folds draw vertical rays by themselves. The view ray is stepped through the altitudes on
// the curved planet; the color follows the altitude (green oxygen from 100 km, red above 200 km, violet lower edge).
// A.aurora: x middle of the oval from the observer towards the pole (km), y intensity, z half width (km), w time (s)
// A.auroraAxis: xy direction to the pole (world xz), z activity, w radiance scale

// Density of the curtains at a place: p = (along the oval, towards the pole from its middle), km. `blur` (km): how
// far the ray moves across the ground within one step, thinner sheets are widened to it.
float auroraCurtain(vec2 p, float blur) {
    float t = A.aurora.w, act = A.auroraAxis.z;
    float q = p.y / A.aurora.z;
    float band = exp(-1.2 * q * q * q * q);
    if (band < 0.01) return 0.0;
    // Large folds wander slowly, small ones run along the sheet.
    float fold = (valueNoise2(vec2(p.x / 260.0 + t * 0.0025, p.y / 500.0)) - 0.5) * 170.0;
    fold += (valueNoise2(vec2(p.x / 62.0 - t * 0.012, p.y / 210.0 + 7.0)) - 0.5) * 60.0 * (0.4 + act);
    fold += (valueNoise2(vec2(p.x / 17.0 + t * 0.05, p.y / 90.0 + 31.0)) - 0.5) * 14.0 * act;
    // Sheets lie side by side about 75 km apart, each with its own strength that changes along it.
    float s = (p.y + fold) / 75.0;
    float k = floor(s), d = (s - k - 0.5) * 75.0;
    float strength = smoothstep(0.42, 0.78, valueNoise2(vec2(p.x / 330.0 + k * 17.3 - t * 0.004, k * 5.7 + t * 0.002)));
    float w = 3.5 + 0.7 * blur;
    // Sharp on the side towards the equator, fading towards the pole.
    float sheet = d < 0.0 ? exp(-d * d / (w * w)) : exp(-d / (w * 2.2));
    sheet *= 3.5 / w * 2.2;
    // Rays: bright strands along the sheet, faster than its folds.
    float rays = 0.35 + 1.3 * smoothstep(0.25, 0.8, valueNoise2(vec2(p.x / 5.0 + fold * 0.05 + t * 0.22, k * 3.1 + t * 0.03)));
    rays = mix(rays, 1.0, clamp(blur / 30.0, 0.0, 1.0));
    // Diffuse glow between the sheets.
    return band * (sheet * strength * rays + 0.025 + 0.07 * act * strength);
}

// Radiance along a direction (unattenuated). `steps`: 18 for the visible sky, fewer for reflections and light.
vec3 auroraLight(vec3 rd, int steps, float jitter) {
    if (A.aurora.y <= 0.0 || rd.y < -0.02) return vec3(0.0);
    const float R = 6360.0, LOW = 95.0, HIGH = 350.0;
    float act = A.auroraAxis.z;
    vec2 pole = A.auroraAxis.xy, along = vec2(-pole.y, pole.x);
    float hor = length(rd.xz);
    vec2 dir = hor > 1e-4 ? rd.xz / hor : vec2(1.0, 0.0);
    vec2 dirL = vec2(dot(dir, along), dot(dir, pole));
    // Whole band out of reach for this ray? (ground distance to the top of the glow)
    vec3 sum = vec3(0.0);
    float b = R * rd.y;
    float prevT = -b + sqrt(b * b + 2.0 * R * LOW + LOW * LOW);
    float prevS = prevT * hor;
    for (int i = 0; i < steps; ++i) {
        float u1 = float(i + 1) / float(steps);
        float hTop = LOW + (HIGH - LOW) * u1 * u1;
        float t1 = -b + sqrt(b * b + 2.0 * R * hTop + hTop * hTop);
        float f = clamp(jitter, 0.0, 1.0);
        float t = mix(prevT, t1, f);
        float h = sqrt(R * R + t * t + 2.0 * b * t) - R;
        // Distance over the ground (arc), for far low rays shorter than the chord's shadow.
        float s = R * atan(t * hor, R + t * rd.y);
        float ds = t1 - prevT;
        vec2 p = s * dirL - vec2(0.0, A.aurora.x);
        float dens = auroraCurtain(p, (t1 * hor - prevS) * 0.5);
        if (dens > 0.0) {
            float edge = smoothstep(95.0, 104.0, h);
            vec3 c = vec3(0.10, 1.0, 0.42) * edge * exp(-max(h - 108.0, 0.0) / 32.0);
            c += vec3(1.0, 0.07, 0.10) * (0.05 + 0.25 * act * act) * smoothstep(130.0, 230.0, h) * exp(-max(h - 230.0, 0.0) / 70.0);
            c += vec3(0.75, 0.18, 0.9) * act * act * 0.8 * exp(-(h - 98.0) * (h - 98.0) / 18.0);
            c += vec3(0.16, 0.12, 0.55) * 0.12 * edge * exp(-max(h - 120.0, 0.0) / 90.0);
            sum += c * dens * ds;
        }
        prevT = t1;
        prevS = t1 * hor;
    }
    return sum * (A.aurora.y * A.auroraAxis.w / 40.0);
}
