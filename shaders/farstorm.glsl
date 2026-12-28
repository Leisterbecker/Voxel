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
    // Outline: a few towers of cauliflower heads and an anvil spreading at the top.
    float n = valueNoise2(vec2(x / 3800.0, seed)), m = valueNoise2(vec2(x / 1300.0, seed + 31.0)), s = valueNoise2(vec2(x / 420.0, seed + 57.0));
    float top = 2600.0 + 7400.0 * exp(-x * x / 5.5e7) * (0.55 + 0.6 * n) + 1500.0 * n + 900.0 * m + 320.0 * s;
    float body = smoothstep(150.0, -350.0, y - top);
    float ax = abs(x - 2500.0 * (n - 0.5));
    float anvil = smoothstep(19000.0, 7000.0, ax) * smoothstep(8300.0 + 0.06 * ax, 9600.0 + 0.02 * ax, y) * (1.0 - smoothstep(10300.0, 11200.0 + 400.0 * m, y));
    float cloud = max(body * smoothstep(24000.0, 14000.0, abs(x)), 0.8 * anvil);
    // Lit from within: bright around the flash, folds of the cloud stand out as light and dark heads.
    vec2 q = vec2(x, y) - A.farFlash.yz;
    float near = length(q * vec2(0.8, 1.0));
    float folds = valueNoise2(vec2(x, y * 1.25) / 1500.0 + seed) * 0.6 + valueNoise2(vec2(x, y * 1.2) / 560.0 + seed * 1.7) * 0.4;
    float light = exp(-near / 2600.0) * (0.55 + 0.9 * folds) + 0.32 * exp(-near / 8500.0) * smoothstep(0.2, 0.75, folds);
    float halo = 0.09 * exp(-near / 9000.0); // haze in between glows
    // The long way through the air reddens and dims what stands low over the horizon.
    float low = exp(-max(y - camW.y - d * d / 12.74e6, 0.0) / d * 14.0);
    vec3 tint = mix(vec3(1.0), vec3(1.0, 0.74, 0.5), 0.75 * low);
    return LIGHTNING_COLOR * tint * flash * (cloud * light + halo) * mix(1.0, 0.45, A.farFlash.w * low);
}
