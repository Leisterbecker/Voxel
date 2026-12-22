// Air inside the chasm (D-H11): below its rim the daylight fades with the depth, the sun reaches in as a slanting beam,
// and wisps of mist drift across. Without this the haze of the open sky would fill the hole with white light.
// U.chasm: rim centre relative to the camera (m), w: radius there (m, 0 = no chasm near).
// U.chasmAir: x: density of the wisps (1/m), y: depth of the hole (m), z: 1 = camera in or beside it.

bool chasmNear() { return U.chasm.w > 0.0; }
// Share of the sky seen from the middle of the hole at p (m, relative to the camera).
float chasmDay(vec3 p) {
    float d = max(U.chasm.y - p.y, 0.0), r = U.chasm.w;
    return r * r / (r * r + d * d) * (1.0 - smoothstep(1.0, 1.3, length(p.xz - U.chasm.xz) / r)); // the halls behind the wall are dark
}
// From inside, all air below the rim belongs to the hole and the halls beside it.
bool withinChasm() { return U.chasmAir.z > 0.5 && U.chasm.y > 20.0 && length(U.chasm.xz) < U.chasm.w * chasmReach(); }
bool inChasm(vec3 p) { return p.y < U.chasm.y && (withinChasm() || length(p.xz - U.chasm.xz) < U.chasm.w * 1.3); }
float chasmSun(vec3 p) { // does the main light reach p through the opening?
    if (U.sunDir.y <= 0.02) return 0.0;
    vec2 at = p.xz + U.sunDir.xz / U.sunDir.y * max(U.chasm.y - p.y, 0.0);
    return 1.0 - smoothstep(U.chasm.w * 0.92, U.chasm.w * 1.08, length(at - U.chasm.xz));
}
// Wisps: flat banks that drift with the ground fog, thinner where no light would show them.
float chasmMist(vec3 p) {
    vec3 q = p - U.chasm.xyz;
    if (U.chasmAir.x <= 0.0 || q.y > 0.0) return 0.0;
    vec3 w = vec3(q.x + A.fogBase.x, q.y, q.z + A.fogBase.y);
    float n = 0.62 * valueNoise3(w * vec3(0.0052, 0.017, 0.0052)) + 0.38 * valueNoise3(w * vec3(0.017, 0.046, 0.017) + 17.0);
    return U.chasmAir.x * smoothstep(0.16, 0.55, n) * smoothstep(5.0, 70.0, -q.y) * (0.3 + 0.7 * chasmDay(p));
}
// Part of the ray (from the camera, m) inside the hole; false = none.
bool chasmSegment(vec3 rd, float far, out float t0, out float t1) {
    t0 = 0.0, t1 = far;
    if (!chasmNear()) return false;
    vec2 o = -U.chasm.xz;
    float r = U.chasm.w * 1.3, a = dot(rd.xz, rd.xz), b = dot(o, rd.xz), c = dot(o, o) - r * r;
    if (withinChasm()) {
        // no wall in the way
    } else if (a > 1e-8) {
        float disc = b * b - a * c;
        if (disc <= 0.0) return false;
        disc = sqrt(disc);
        t0 = max(t0, (-b - disc) / a), t1 = min(t1, (-b + disc) / a);
    } else if (c > 0.0) return false;
    if (abs(rd.y) > 1e-5) {
        float tr = U.chasm.y / rd.y; // height of the rim
        if (rd.y < 0.0) t0 = max(t0, tr);
        else t1 = min(t1, tr);
        if (rd.y < 0.0) t1 = min(t1, (U.chasm.y - U.chasmAir.y) / rd.y);
    } else if (U.chasm.y < 0.0) return false;
    return t1 > t0 + 0.01;
}
// A primary ray that found nothing below the horizon ends in the dark of the hole, not in the sky.
bool chasmVoid(vec3 rd, inout float dist) {
    float t0, t1;
    if (!chasmNear() || rd.y >= 0.0 || !chasmSegment(rd, 1e5, t0, t1)) return false;
    dist = t1;
    return true;
}
// Haze and wisps between t0 and t1 (both inside the hole).
vec3 chasmAerial(vec3 col, vec3 rd, float t0, float t1, float jitter) {
    vec3 light = U.sunColor.rgb * U.sunDir.w * cloudShadow(cameraWorldMeters()) * phaseHG(dot(rd, U.sunDir.xyz), A.haze.w), amb = skyAmbient();
    float haze = A.haze.x * min(1.0, exp(-A.haze.y * (U.chasm.y + cameraWorldMeters().y - hazeBase()))), T = 1.0;
    vec3 S = vec3(0.0);
    const int N = 14;
    for (int i = 0; i < N; ++i) {
        float a = float(i) / float(N), b = float(i + 1) / float(N), u = mix(a, b, jitter);
        vec3 p = rd * (t0 + (t1 - t0) * u * u);
        float sigma = haze + chasmMist(p), stepT = exp(-sigma * (t1 - t0) * (b * b - a * a));
        S += T * (1.0 - stepT) * (light * chasmSun(p) + amb * chasmDay(p) + chasmGlow()) * A.hazeTint.rgb;
        T *= stepT;
    }
    return col * T + S;
}
