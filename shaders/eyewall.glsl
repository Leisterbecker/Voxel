// The wall of clouds around the eye of a hurricane (D-W54), seen from inside: a stadium of cumulonimbus 12 km high, leaning
// outwards, streaked by the rotation, lit by the sun where it looks over the opposite rim.

const float EYE_TOP = 10800.0;

// Where a ray from world meters `p` meets the wall: horizontal distance (m), height above the sea there; x < 0: not inside.
vec2 eyeWallHit(vec3 p, vec3 rd, out vec2 foot) {
    float hl = max(length(rd.xz), 1e-4);
    vec2 u = rd.xz / hl, o = p.xz - A.hurricane.xy;
    float b = dot(o, u), r2 = dot(o, o), inner = 0.8 * A.hurricane.z, y = p.y, t = 0.0;
    foot = o;
    if (r2 > inner * inner) return vec2(-1.0, 0.0);
    for (int i = 0; i < 4; ++i) {
        float k = clamp(y / EYE_TOP, 0.0, 1.0), R = inner * (0.92 + 0.42 * k * sqrt(k));
        t = -b + sqrt(max(b * b - r2 + R * R, 0.0));
        y = p.y + rd.y / hl * t + t * t / 12.74e6;
    }
    foot = o + u * t;
    return vec2(t, y);
}
// The sun low over the rim leaves the eye in shadow.
float eyeWallShadow(vec3 worldMeters, vec3 L) {
    vec2 foot, h = eyeWallHit(worldMeters, L, foot);
    return h.x < 0.0 ? 1.0 : mix(1.0, smoothstep(-900.0, 900.0, h.y - EYE_TOP), A.hurricaneLook.w * 0.96);
}

float noise01(vec3 p) { return 0.5 * valueNoise3(p) + 0.5; }
// Heads of cumulus: round bumps with sharp creases between them, 0..1.
float billow(vec3 p) { return min(abs(2.0 * noise01(p) - 1.0) * 1.7, 1.0); }
float eyeWallFolds(vec3 p) {
    p += (vec3(noise01(p / 3000.0 + 7.0), noise01(p / 3000.0 + 19.0), noise01(p / 3000.0 + 31.0)) - 0.5) * 1500.0;
    return 0.42 * noise01(p * vec3(1.0, 0.8, 1.0) / 4200.0) + 0.27 * billow(p / 2600.0 + 3.0) + 0.17 * billow(p / 1050.0 + 11.0) +
           0.09 * billow(p / 430.0 + 5.0) + 0.05 * billow(p / 180.0);
}

vec4 eyeWall(vec3 rd, vec3 camW, bool fine) {
    if (rd.y < -0.02 || rd.y > 0.985) return vec4(0.0);
    vec2 foot, h = eyeWallHit(camW, rd, foot);
    if (h.x < 0.0 || h.y > EYE_TOP + 3500.0) return vec4(0.0);
    float R = length(foot), y = h.y;
    vec2 rad = foot / max(R, 1.0);
    vec3 L = U.sunDir.xyz;
    // The heads turn with the storm and lean back while they climb.
    float turn = A.hurricaneLook.x * (0.45 * y / A.hurricane.z) - A.hurricaneLook.y * A.hurricaneLook.x, cs = cos(turn), sn = sin(turn);
    float folds = 0.42, tilt = 0.0, rim = EYE_TOP;
    if (fine) {
        vec3 p = vec3(foot.x * cs - foot.y * sn, y, foot.x * sn + foot.y * cs), l = vec3(L.x * cs - L.z * sn, L.y, L.x * sn + L.z * cs);
        folds = eyeWallFolds(p);
        tilt = (folds - eyeWallFolds(p + l * 700.0)) * 1.5 + (folds - eyeWallFolds(p + l * 220.0)) * 1.2; // slopes towards the light
        rim += 2200.0 * (noise01(vec3(p.xz / 9000.0, 3.0)) - 0.5) + 1300.0 * (noise01(vec3(p.xz / 3200.0, 9.0)) - 0.5);
    }
    float a = smoothstep(380.0, -380.0, y - rim - 3000.0 * (folds - 0.42));
    if (a <= 0.0) return vec4(0.0);
    // Sun: on the side opposite to it, above the shadow of the other rim.
    float lh = max(length(L.xz), 1e-3), facing = -dot(L.xz, rad), chord = 2.0 * R * max(facing / lh, 0.0);
    float over = y + chord * L.y / lh - EYE_TOP + 3000.0 * (folds - 0.42);
    float direct = clamp(0.3 + 0.55 * max(facing, 0.0) + 0.45 * L.y + tilt, 0.02, 1.35) * smoothstep(-2600.0, 2600.0, over) * smoothstep(-0.35, 0.25, facing + 0.35 * L.y);
    vec3 zenith = skyViewRadiance(vec3(0.0, 1.0, 0.0)), lit = lightAtAltitude(max(y, 500.0));
    vec3 grey = vec3(luminance(zenith)) * vec3(1.0, 1.06, 1.16) + lit * 0.035;
    vec3 col = lit * (0.17 * direct) + mix(zenith, grey, 0.7) * (0.35 + 0.65 * smoothstep(0.12, 0.62, folds)) * (0.85 + 0.6 * y / EYE_TOP) * (1.0 + 0.5 * tilt) + A.airglow.rgb * 3.0;
    // Below the clouds hangs the rain, grey and even.
    col = mix(col, grey * 0.8, 0.7 * smoothstep(2600.0, 300.0, y + 900.0 * (folds - 0.42)));
    if (A.storm.y > 0.0) col += LIGHTNING_COLOR * A.storm.y * 0.25 * folds;
    // The air in between: the wall is far away.
    float far = 1.0 - exp(-length(vec2(h.x, y - camW.y)) / 70000.0);
    vec3 air = skyViewRadiance(normalize(vec3(rd.x, max(rd.y, 0.03), rd.z)));
    return vec4(mix(col, air, far), a * A.hurricaneLook.w);
}
