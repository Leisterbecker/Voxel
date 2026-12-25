// Sandstorms (D-W42, engine/world/SandStorm.*). A wall of dust that travels with the wind: a billowing front seen from
// afar, dense near the ground inside, thinning out behind. Included by atmosphere.glsl; sandwall.glsl draws
// it for composite.comp. `s` is always the distance (m) behind the front, negative ahead of it.

// Dust in the storm along the wind at depth s: 1 inside, less towards its end, the settling rest behind.
float dustBody(float s) { return mix(A.dustBody.y, 1.0, 1.0 - smoothstep(0.6 * A.dustBody.x, A.dustBody.x, s)); }
// Distance behind the front, which is bent back at the sides, and what is left of the storm there.
float dustDepth(vec2 rel, out float beside) {
    float side = A.dustBody.z + dot(rel, vec2(-A.dust.z, A.dust.y));
    beside = 1.0 - smoothstep(0.4 * A.dustBody.w, 0.55 * A.dustBody.w, abs(side));
    return A.dust.x - dot(rel, A.dust.yz) - side * side / (1.7 * A.dustBody.w);
}

// Optical depth from a point (m, relative to the camera) towards the light: the storm as a plain slab without billows.
float dustTau(vec3 rel, vec3 L) {
    float beside, s = dustDepth(rel.xz, beside), above = rel.y + cameraWorldMeters().y - A.dustShape.w;
    if (beside <= 0.0 || above > A.dustShape.x) return 0.0;
    float up = max(L.y, 0.06), t1 = min((A.dustShape.x * 0.85 - above) / up, 9000.0), k = -dot(L.xz, A.dust.yz);
    if (t1 <= 0.0) return 0.0;
    // Part of the ray inside 0 < s < length.
    float a = 0.0, b = t1;
    if (abs(k) > 1e-3) {
        float ta = -s / k, tb = (0.85 * A.dustBody.x - s) / k;
        a = max(a, min(ta, tb));
        b = min(b, max(ta, tb));
    } else if (s < 0.0 || s > 0.85 * A.dustBody.x) b = 0.0;
    float inner = max(b - a, 0.0), behind = s > 0.0 ? A.dustBody.y * max(t1 - inner, 0.0) : 0.0;
    float low = smoothstep(-20.0, 60.0, s) * max(dustBody(s) - A.dustBody.y, 0.0) * A.dustShape.y * A.dustHere.w * exp(-max(above, 0.0) / A.dustHere.w) / up;
    return A.dust.w * beside * (A.dustShape.z * (inner + behind) + low);
}
// Sunlight left at a world point (m).
float dustShadow(vec3 worldMeters) {
    return A.dust.w > 0.0 ? exp(-dustTau(worldMeters - cameraWorldMeters(), U.sunDir.xyz)) : 1.0;
}

// Light that has bounced around in the dust: what a thick layer lets through and scatters back. Each bounce takes some
// blue and green, so thick dust is darker and redder.
vec3 dustGlow(float tau, vec3 sky) {
    vec3 sun = U.sunColor.rgb * U.sunDir.w * max(U.sunDir.y, 0.04);
    return pow(A.dustColor.rgb, vec3(1.0 + 0.3 * min(tau, 4.0))) * (sky * 0.5 + sun * 0.2) / (1.0 + 0.35 * tau);
}
// The sky as the ground sees it from inside the storm (secondary rays).
vec3 dustSky(vec3 sky, vec3 rd) {
    float T = exp(-A.dustHere.x / max(rd.y, 0.15));
    return mix(dustGlow(A.dustHere.x, skyAmbient()), sky, T);
}
