// Snow on branches (D-W49). Thinner than a voxel, so it is drawn on the faces of the voxel that carries it: the top is white
// and the upper part of the sides with a ragged lower edge. Wind-driven snow sticks to the windward side of trunks.
// How much lies there: treeSnowAt (weather.glsl). Columns seen from above get a real cushion in snow_surface.comp.

// Snow 0..1 on a face of bark or leaves. `w`: point on the tree at rest (m), `footprint`: size of the pixel there (m).
float snowOnBranch(Hit h, vec3 w, vec3 n, uint flags, float footprint) {
    if ((U.flags.x & FEATURE_WEATHER) == 0u || n.y < -0.5) return 0.0;
    float voxelM = U.camPos.w * float(1 << h.level), snow = 0.0;
    float amount = treeSnowAt(w - n * (0.25 * voxelM));
    if (amount <= 0.0) return 0.0;
    ivec3 v = h.voxel - h.shift;
    if ((materialFlags(voxelAt(h.level, v + ivec3(0, 1, 0))) & MAT_SOLID) == 0u) {
        // Branches above keep some of it.
        for (int k = 2; k <= 8; k += k < 3 ? 1 : k - 1) // 2, 3, 5
            if ((materialFlags(voxelAt(h.level, v + ivec3(0, k, 0))) & MAT_SOLID) != 0u) amount *= 0.8;
        if (n.y > 0.5) snow = smoothstep(0.1, 0.4, amount);
        else {
            float top = (floor(w.y / voxelM + 1e-3) + 1.0) * voxelM;
            int along = int(floor((n.x != 0.0 ? w.z : w.x) / 0.025)); // steps of a quarter voxel
            float deep = voxelM * amount * (0.35 + 0.4 * hashF(ivec3(along, v.y + U.origin.y / (1 << h.level), n.x != 0.0 ? 1 : 0)));
            float aa = max(0.6 * footprint, 0.002);
            snow = mix(1.0 - smoothstep(deep - aa, deep + aa, top - w.y), deep / voxelM, smoothstep(0.4, 1.2, footprint / voxelM));
        }
    }
    float facing = -dot(n.xz, U.snowDrifts.xy);
    if ((flags & MAT_BARK) != 0u && facing > 0.1) {
        float stuck = 0.5 + 0.5 * (0.6 * valueNoise3(w * vec3(7.0, 2.2, 7.0)) + 0.4 * valueNoise3(w * 17.0));
        snow = max(snow, smoothstep(0.62, 0.8, stuck + 0.45 * facing - 0.1) * min(3.0 * amount, 1.0) * 0.95);
    }
    return snow;
}
