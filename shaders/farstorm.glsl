// Sheet lightning (D-W53): a thunderstorm far beyond the horizon flickers at night, too far away to be heard. Its tower of
// clouds (up to 11 km high) stands over the horizon, lowered by the curvature of the earth, and lights up from within.
//   A.farStorm: xy = direction towards it (x/z), z = distance (m), w = brightness of the flash (0 = none)
//   A.farFlash: x = seed, yz = place of the flash in the cloud (m across, m above the sea), w = share of the haze

vec3 farStormLight(vec3 rd, vec3 camW) {
    float flash = A.farStorm.w;
    float hl = length(rd.xz);
    if (flash < 0.003 || hl < 0.2) return vec3(0.0);
    vec2 u = rd.xz / hl, to = A.farStorm.xy;
    float along = dot(u, to);
    if (along < 0.5) return vec3(0.0);
    float d = A.farStorm.z, seed = A.farFlash.x;
    float x = atan(u.x * to.y - u.y * to.x, along) * d;                 // m across
    float y = camW.y + rd.y / hl * d + d * d / 12.74e6;                 // m above the sea there
    // Outline: a tower with lower ones beside it, heads like cauliflower, an anvil that the high wind draws to one side.
    float n = valueNoise2(vec2(x / 5200.0, seed)), m = valueNoise2(vec2(x / 2100.0 + 7.0, y / 2600.0 + seed));
    float bulge = 2600.0 * (m - 0.5) + 1100.0 * (valueNoise2(vec2(x / 800.0 + 3.0, y / 800.0 + seed * 1.3)) - 0.5) +
                  420.0 * (valueNoise2(vec2(x, y) / 330.0 + vec2(0.0, seed * 2.1)) - 0.5);
    float xc = x - 3500.0 * (valueNoise2(vec2(seed * 3.1, 0.5)) - 0.5);
    float a0 = xc / (4300.0 + 3800.0 * m), a1 = (xc + 6800.0) / 3600.0, a2 = (xc - 8200.0) / 4200.0;
    float top = 2300.0 + 7900.0 * exp(-a0 * a0) + 4200.0 * n * exp(-a1 * a1) + 2600.0 * (1.0 - n) * exp(-a2 * a2) + 900.0 * n;
    float body = smoothstep(260.0, -260.0, y - top - bulge) * smoothstep(15500.0, 12000.0, abs(x) + bulge);
    float ax = abs(xc - 3800.0) * (xc > 3800.0 ? 0.8 : 1.25);
    float anvil = smoothstep(15500.0, 3000.0, ax + 1.2 * bulge) * smoothstep(7000.0 + 0.17 * ax, 9000.0 + 0.08 * ax, y + 0.6 * bulge) *
                  (1.0 - smoothstep(10300.0, 11200.0, y + 0.25 * bulge));
    float cloud = max(body, 0.8 * anvil) * smoothstep(900.0, 1500.0, y + 0.25 * bulge);
    // Lit from within: the folds have a bright side towards the flash and a dark one away from it.
    vec2 q = vec2(x, y) - A.farFlash.yz;
    float near = length(q * vec2(0.8, 1.0));
    vec2 g = q / (near + 3000.0) * 260.0, c = vec2(x, y);
    float folds = 0.5 * valueNoise2(c / 1700.0 + seed) + 0.32 * valueNoise2(c / 700.0 + seed) + 0.18 * valueNoise2(c / 290.0 + seed);
    float beyond = 0.5 * valueNoise2((c + 2.0 * g) / 1700.0 + seed) + 0.32 * valueNoise2((c + g) / 700.0 + seed) + 0.18 * valueNoise2((c + 0.5 * g) / 290.0 + seed);
    float relief = clamp(0.62 + 2.6 * (folds - beyond) + 0.9 * (folds - 0.5), 0.05, 1.6);
    float light = 0.75 * exp(-near * near / 7.0e6) * relief + 0.34 * exp(-near / 3600.0) * relief * relief + 0.03 * relief;
    // Rain below the cloud and the haze in between glow faintly.
    float halo = 0.07 * exp(-near / 9000.0) + 0.1 * exp(-near / 7000.0) * smoothstep(1600.0, 700.0, y) * smoothstep(9000.0, 5000.0, abs(x));
    // The long way through the air reddens and dims what stands low over the horizon.
    float low = exp(-max(y - camW.y - d * d / 12.74e6, 0.0) / d * 14.0);
    vec3 tint = mix(vec3(1.0), vec3(1.0, 0.74, 0.5), 0.75 * low);
    return LIGHTNING_COLOR * tint * flash * (cloud * light + halo) * mix(1.0, 0.45, A.farFlash.w * low);
}
