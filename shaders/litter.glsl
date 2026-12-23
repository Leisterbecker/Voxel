// Leaf litter on the ground (D-R15): a layer of single leaves on the tops of solid ground under deciduous crowns.
// The litter is only 1..5 cm deep (less than a voxel), so it is a color layer, not geometry: the up-facing faces of
// the ground show a pattern of leaves finer than a voxel, faded to its mean color where a pixel covers several
// leaves. Amount and age come from the phenology (D-W17, `ground.x` depth under deciduous canopy, `ground.y` age),
// the place from the canopy map (canopy_map.comp), the color of fresh leaves from the autumn key of the crown's
// material (oak brown, maple red, birch yellow), old leaves turn dark brown.
// Included by trace.glsl (after materialAlbedo / seasonColor).

// Canopy map (binding 32): texels of U.litter.y meters on a horizontal grid around the camera, anchored in world
// space (toroidal). x: 0x80000000 | altitude of its top << 16 (crownOver) | material of the first deciduous crown
// above the ground (0 = none, bit 31 = traced), y: cell code (the texel's cell, so stale texels after camera moves read as untraced).
layout(set = 0, binding = 32, rg32ui) uniform uimage2D canopyMap;
const ivec2 CANOPY_MAP_SIZE = ivec2(512, 512);

ivec2 canopyAddr(ivec2 cell) { return (cell % CANOPY_MAP_SIZE + CANOPY_MAP_SIZE) % CANOPY_MAP_SIZE; }
uint canopyCellCode(ivec2 cell) { return (uint(cell.x) & 0xFFFFu) | (uint(cell.y) << 16); }

bool litterOn() { return U.litter.x > 0.0; }

// Deciduous canopy over a ground point: share 0..1 (bilinear over the texels) and the crown material of the
// strongest texel (0 = none).
float canopyAt(vec2 worldXZ, out uint mat) {
    vec2 p = worldXZ / U.litter.y - 0.5;
    ivec2 c0 = ivec2(floor(p));
    vec2 f = p - vec2(c0);
    float share = 0.0, best = 0.0;
    mat = 0u;
    for (int i = 0; i < 4; ++i) {
        ivec2 cell = c0 + ivec2(i & 1, i >> 1);
        uvec2 t = imageLoad(canopyMap, canopyAddr(cell)).xy;
        if ((t.x & 0x80000000u) == 0u || t.y != canopyCellCode(cell)) continue;
        uint m = t.x & 0xFFFFu;
        if (m == 0u) continue;
        float w = ((i & 1) != 0 ? f.x : 1.0 - f.x) * ((i >> 1) != 0 ? f.y : 1.0 - f.y);
        share += w;
        if (w > best) { best = w; mat = m; }
    }
    return share;
}

// The crown over a point (nearest texel): material (0 = none) and altitude of its top (m).
uint crownOver(vec2 worldXZ, out float top) {
    ivec2 cell = ivec2(floor(worldXZ / U.litter.y));
    uvec2 t = imageLoad(canopyMap, canopyAddr(cell)).xy;
    top = float((t.x >> 16) & 0x7FFFu) * 0.25 - 1000.0;
    return (t.x & 0x80000000u) == 0u || t.y != canopyCellCode(cell) ? 0u : t.x & 0xFFFFu;
}

// Color of a fresh fallen leaf of a crown material: the curve at its autumn color (D-R11), else its own color.
vec3 litterFreshColor(uint m) {
    return seasonColor(m, materials[m].color.rgb, 0.8);
}

// Fallen petals under a blossoming crown (D-W37): single petals near the camera, a pale veil further away. They wither with
// the end of the bloom.
vec3 petalCarpet(vec3 albedo, vec3 worldM, float canopy, uint crown, float footprint) {
    vec3 petals;
    float cover = blossomAt(crown, worldM, petals) * canopy * (0.25 + 0.5 * valueNoise2(worldM.xz * 0.8 + 11.0));
    if (cover <= 0.01) return albedo;
    const float CELL = 0.03;
    float fine = 1.0 - smoothstep(0.35 * CELL, 0.9 * CELL, footprint);
    vec3 far = mix(albedo, petals * 0.9, 0.45 * cover);
    if (fine <= 0.0) return far;
    vec2 q = worldM.xz / CELL;
    ivec2 c = ivec2(floor(q));
    uint h = hash3i(ivec3(c, 3307));
    float r0 = float(h & 0xFFu) / 255.0, r1 = float((h >> 8) & 0xFFu) / 255.0, a = float((h >> 16) & 0xFFu) / 255.0 * 6.2832;
    vec2 l = q - vec2(c) - 0.5 - 0.15 * vec2(cos(a * 3.0), sin(a * 5.0));
    vec2 e = vec2(cos(a) * l.x + sin(a) * l.y, -sin(a) * l.x + cos(a) * l.y) / vec2(0.36, 0.26);
    vec3 near = r0 < cover && dot(e, e) < 1.0 ? petals * (0.75 + 0.25 * r1) : albedo;
    return mix(far, near, fine);
}

// Albedo of a surface with leaf litter. worldM: hit point (m), n: normal, flags: material flags, footprint: size of a
// pixel there (m). Returns the albedo unchanged where no litter lies.
vec3 litterAlbedo(vec3 albedo, uint m, vec3 worldM, vec3 n, float footprint) {
    if (!litterOn() || n.y < 0.5 || m == uint(U.snowRelief.x)) return albedo;
    uint flags = uint(materials[m].params.y);
    if ((flags & (MAT_PLANT | MAT_LIQUID | MAT_DECIDUOUS | MAT_EMISSIVE)) != 0u) return albedo;
    // Ragged edges: the canopy is read at a point shifted by smooth noise (up to ~0.8 m).
    vec2 jitter = vec2(valueNoise2(worldM.xz * 0.6 + 3.1), valueNoise2(worldM.xz * 0.6 + 41.7)) - 0.5;
    uint crown;
    float canopy = canopyAt(worldM.xz + jitter * 1.6, crown);
    if (canopy <= 0.0 || crown == 0u) return albedo;
    albedo = petalCarpet(albedo, worldM, canopy, crown, footprint);
    vec4 plants, ground;
    phenologyAt(worldM.y, valueNoise2(worldM.xz * (1.0 / 9.0) + 31.7), plants, ground);
    // Depth -> cover; drifts and bare patches on a scale of ~2 m.
    float drift = 0.55 + 0.9 * valueNoise2(worldM.xz * 0.5 + 77.0);
    float cover = min(canopy * drift * ground.x / U.litter.w, 0.92) * min(U.litter.x, 1.0); // some soil shows
    if (cover <= 0.01) return albedo;
    // Fallen leaves are duller than the crown's autumn color.
    vec3 fresh = mix(litterFreshColor(crown), vec3(0.16, 0.09, 0.04), 0.3);
    const vec3 OLD = vec3(0.055, 0.042, 0.031); // decayed leaves, dark grey-brown (linear)
    float age = clamp(ground.y * 2.2, 0.0, 1.0); // mean age in years -> share of decayed color
    vec3 mean = mix(fresh * 0.85, OLD, age);
    float leaf = U.litter.z;
    // Leaves (two staggered layers of cells, an ellipse each with random size, offset and turn) while a pixel is
    // smaller than a leaf; beyond, the mean color.
    float detail = 1.0 - smoothstep(0.35 * leaf, leaf, footprint);
    if (detail <= 0.0) return mix(albedo, mean, cover);
    float hitCover = 0.0;
    vec3 col = vec3(0.0);
    for (int layer = 0; layer < 2; ++layer) {
        vec2 q = worldM.xz / leaf + (layer == 0 ? vec2(0.0) : vec2(0.5, 0.37));
        ivec2 cell = ivec2(floor(q));
        uint h = hash3i(ivec3(cell, 911 + layer));
        float r0 = float(h & 0xFFu) / 255.0, r1 = float((h >> 8) & 0xFFu) / 255.0;
        float r2 = float((h >> 16) & 0xFFu) / 255.0, r3 = float((h >> 24) & 0xFFu) / 255.0;
        if (r0 >= cover) continue;
        vec2 l = q - vec2(cell) - 0.5 - (vec2(r1, r2) - 0.5) * 0.3;
        float a = r3 * 3.14159;
        vec2 e = vec2(cos(a) * l.x + sin(a) * l.y, -sin(a) * l.x + cos(a) * l.y);
        float size = 0.38 + 0.2 * r1;
        if (dot(e / vec2(size, size * 0.6), e / vec2(size, size * 0.6)) > 1.0) continue;
        float leafAge = clamp(age + (r2 - 0.5) * 0.9, 0.0, 1.0); // fresh and old leaves mixed
        col = mix(fresh * (0.55 + 0.6 * r3), OLD, leafAge);
        hitCover = 1.0;
    }
    vec3 near = mix(albedo, col, hitCover);
    return mix(mix(albedo, mean, cover), near, detail);
}
