// The wall of clouds around the eye of a hurricane (D-W54), seen from inside: a stadium of cumulonimbus 12 km high, leaning
// outwards, streaked by the rotation, lit by the sun where it looks over the opposite rim.

const float EYE_TOP = 11800.0;

// Where a ray from world meters `p` meets the wall: horizontal distance (m), height above the sea there; x < 0: not inside.
vec2 eyeWallHit(vec3 p, vec3 rd, out vec2 foot) {
    float hl = max(length(rd.xz), 1e-4);
    vec2 u = rd.xz / hl, o = p.xz - A.hurricane.xy;
    float b = dot(o, u), r2 = dot(o, o), inner = 0.8 * A.hurricane.z, y = p.y, t = 0.0;
    foot = o;
    if (r2 > inner * inner) return vec2(-1.0, 0.0);
    for (int i = 0; i < 3; ++i) {
        float R = inner * (0.94 + 0.3 * clamp(y / EYE_TOP, 0.0, 1.0));
        t = -b + sqrt(max(b * b - r2 + R * R, 0.0));
        y = p.y + rd.y / hl * t + t * t / 12.74e6;
    }
    foot = o + u * t;
    return vec2(t, y);
}
float eyeWallTop(float x) { return EYE_TOP + 1500.0 * (valueNoise2(vec2(x / 9000.0, 3.0)) - 0.5) + 700.0 * (valueNoise2(vec2(x / 2600.0, 9.0)) - 0.5); }

// The sun low over the rim leaves the eye in shadow.
float eyeWallShadow(vec3 worldMeters, vec3 L) {
    vec2 foot, h = eyeWallHit(worldMeters, L, foot);
    return h.x < 0.0 ? 1.0 : mix(1.0, smoothstep(-900.0, 900.0, h.y - EYE_TOP), A.hurricaneLook.w * 0.96);
}

float eyeWallFolds(vec2 c) {
    return 0.45 * valueNoise2(c / 2600.0) + 0.3 * valueNoise2(c / 1100.0 + 17.0) + 0.17 * valueNoise2(c / 460.0 + 5.0) + 0.08 * valueNoise2(c / 190.0 + 31.0);
}

vec4 eyeWall(vec3 rd, vec3 camW, bool fine) {
    if (rd.y < -0.02 || rd.y > 0.985) return vec4(0.0);
    vec2 foot, h = eyeWallHit(camW, rd, foot);
    if (h.x < 0.0 || h.y > EYE_TOP + 2500.0) return vec4(0.0);
    float R = length(foot), x = atan(foot.y, foot.x) * 0.9 * A.hurricane.z, y = h.y, spin = A.hurricaneLook.x;
    // The rotation draws the heads out into slanting streaks; they climb and drift around.
    vec2 c = vec2(x + spin * (0.55 * y), y * 1.7) + vec2(A.hurricaneLook.y * 0.9 * A.hurricane.z * spin, 0.0);
    vec3 L = U.sunDir.xyz;
    vec2 rad = foot / max(R, 1.0);
    float folds = 0.5, tilt = 0.0;
    if (fine) {
        folds = eyeWallFolds(c);
        // Slope of the folds towards the light, in the plane of the wall.
        vec2 along = vec2(-rad.y, rad.x), l = vec2(dot(L.xz, along), L.y * 1.7);
        tilt = (folds - eyeWallFolds(c + normalize(l + 1e-4) * 330.0)) * 3.2;
    }
    float edge = y - eyeWallTop(x) - 1700.0 * (folds - 0.5);
    float a = smoothstep(320.0, -320.0, edge);
    if (a <= 0.0) return vec4(0.0);
    // Sun: on the side opposite to it, above the shadow of the other rim.
    float facing = dot(L.xz, -rad); // > 0: this part of the wall looks towards the sun
    float chord = 2.0 * R * max(facing / max(length(L.xz), 1e-3), 0.0);
    float over = y + chord * L.y / max(length(L.xz), 1e-3) - EYE_TOP;
    float direct = clamp(0.35 + 0.65 * facing + 0.35 * L.y + tilt, 0.0, 1.4) * smoothstep(-1100.0, 1300.0, over) * smoothstep(-0.25, 0.1, facing + 0.3 * L.y);
    vec3 zenith = skyViewRadiance(vec3(0.0, 1.0, 0.0));
    vec3 col = lightAtAltitude(max(y, 500.0)) * (0.19 * direct) + zenith * (0.55 + 0.35 * y / EYE_TOP) * (0.75 + 0.9 * (folds - 0.5) + 0.6 * tilt) + A.airglow.rgb * 3.0;
    // Below the clouds hangs the rain, grey and even.
    float low = smoothstep(1500.0, 300.0, y);
    col = mix(col, zenith * 0.5, 0.7 * low);
    if (A.storm.y > 0.0) col += LIGHTNING_COLOR * A.storm.y * 0.25 * folds;
    // The air in between: the wall is far away.
    float far = 1.0 - exp(-length(vec2(h.x, y - camW.y)) / 52000.0);
    vec3 air = skyViewRadiance(normalize(vec3(rd.x, max(rd.y, 0.03), rd.z)));
    return vec4(mix(col, air, far), a * A.hurricaneLook.w);
}
