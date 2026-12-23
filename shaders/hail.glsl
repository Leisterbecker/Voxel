// Hail in the air, stones bouncing off the ground, sparks of a struck tree (D-W35). After TAA, like the rain. What lies on
// the ground: hailGround (weather.glsl).

// Stones that hit the ground hop once: a short ballistic arc away from the impact. `w`: ground point the pixel shows.
float hailBounce(vec3 w, vec3 rd, float footprint, float amount) {
    const float CELL = 0.35, LIFE = 0.3, G = 9.81;
    ivec2 base = ivec2(floor(w.xz / CELL));
    float cov = 0.0;
    for (int dz = -1; dz <= 1; ++dz)
        for (int dx = -1; dx <= 1; ++dx) {
            ivec2 c = base + ivec2(dx, dz);
            uint h0 = hash3i(ivec3(c, 5501));
            float cycle = A.volume.w / (LIFE * 1.3) + hashUnit(h0, 0u);
            float age = fract(cycle) * LIFE * 1.3;
            uint h = hash3i(ivec3(c, 6007 + int(floor(cycle)) % 100000));
            if (age > LIFE || hashUnit(h, 1u) > amount) continue;
            vec3 v = vec3(hashUnit(h, 2u) - 0.5, 0.0, hashUnit(h, 3u) - 0.5) * 1.4;
            v.y = 0.5 * G * LIFE; // lands again at the end of its life
            vec3 p = vec3((float(c.x) + 0.2 + 0.6 * hashUnit(h, 4u)) * CELL, w.y, (float(c.y) + 0.2 + 0.6 * hashUnit(h, 5u)) * CELL) +
                     v * age - vec3(0.0, 0.5 * G * age * age, 0.0);
            vec3 d = p - w;
            float dist = length(d - rd * dot(d, rd)); // to the pixel's ray
            float r = A.hail.z, rr = max(r, 0.6 * footprint);
            cov = max(cov, (1.0 - smoothstep(0.6 * rr, rr, dist)) * (r / rr) * (r / rr));
        }
    return cov;
}

// Sparks and glowing splinters thrown out of the tree top the bolt hit, for two seconds.
vec3 strikeSparks(vec3 rd, float sceneT, float pixelAngle) {
    float age = A.struck.x;
    if (A.struck.y <= 0.0 || age > 2.0) return vec3(0.0);
    vec3 foot = A.lightning.xyz;
    float far = length(foot);
    if (far > 700.0 || length(foot - rd * dot(foot, rd)) > 25.0) return vec3(0.0);
    uint seed = uint(A.lightningShape.z) * 131u + 7u;
    float sum = 0.0;
    for (uint i = 0u; i < 40u; ++i) {
        uint h = hash32(seed + i);
        float life = 0.6 + 1.4 * hashUnit(h, 1u);
        if (age > life) continue;
        float a = 6.2831853 * hashUnit(h, 2u), out_ = 2.0 + 9.0 * hashUnit(h, 3u);
        vec3 v = vec3(cos(a) * out_, 1.0 + 7.0 * hashUnit(h, 4u), sin(a) * out_);
        float drag = (1.0 - exp(-1.5 * age)) / 1.5; // light splinters slow down in the air
        vec3 p = foot + v * drag - vec3(0.0, 1.5 * age * age, 0.0);
        float s = dot(p, rd);
        if (s < 0.2 || s > sceneT) continue;
        float r = max(0.03, 0.8 * s * pixelAngle), x = length(p - rd * s) / r;
        if (x < 4.0) sum += exp(-x * x) * (1.0 - age / life) * min(1.0, 0.03 / r * 6.0);
    }
    return vec3(1.0, 0.55, 0.18) * sum;
}

vec3 applyHail(vec3 ldr, ivec2 px, ivec2 size) {
    if ((U.flags.x & FEATURE_WEATHER) == 0u || U.flags.y != 0u) return ldr;
    bool hail = A.hail.x > 1e-3, sparks = A.struck.y > 0.0 && A.struck.x < 2.0;
    if (!hail && !sparks) return ldr;
    float fd = imageLoad(gAlbedo, px).w;
    float sceneT = fd >= 0.0 ? fd * U.camPos.w : 1e9;
    vec3 rd = cameraRayUnjittered(vec2(px), size);
    float pixelAngle = 2.0 * U.camForward.w / float(size.y);
    if (hail) {
        vec3 camW = cameraWorldMeters();
        vec3 light = vec3(0.85, 0.9, 0.95) * (skyAmbient() + 0.5 * U.sunColor.rgb * U.sunDir.w * cloudShadow(camW));
        vec4 acc = particleField(rd, sceneT, pixelAngle, fallingHail(), light);
        if (fd >= 0.0 && sceneT < 12.0 && rd.y < -0.15) {
            vec4 pos = imageLoad(gPos[curBuf()], px);
            vec3 w = camW + rd * sceneT;
            if (pos.w >= 0.0 && normalIndexFromCode(pos.w) == 2) {
                float open = precipExposure(w + vec3(0.0, 0.02, 0.0));
                float c = open > 0.0 ? hailBounce(w, rd, sceneT * pixelAngle, A.hail.x * open) * (1.0 - smoothstep(8.0, 12.0, sceneT)) : 0.0;
                acc += (1.0 - acc.a) * vec4(light, 1.0) * c;
            }
        }
        if (acc.a > 1e-4) ldr = mix(ldr, aces(acc.rgb / acc.a * U.skyHorizon.w * E.exposure), acc.a);
    }
    if (sparks) ldr += (1.0 - ldr) * (1.0 - exp(-strikeSparks(rd, sceneT, pixelAngle) * 3.0));
    return ldr;
}
