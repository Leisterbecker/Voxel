#include "render/CaveGlow.hpp"

#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <cmath>

namespace vox {

i64vec3 CaveGlow::window(const dvec3& eye) {
    constexpr i64 STEP = 4; // cells: the window follows in steps
    const i64vec3 c = i64vec3(glm::floor(eye / static_cast<double>(CELL * STEP))) * STEP;
    return c - i64vec3(X, Y, Z) / i64(2);
}

void CaveGlow::pour(const std::vector<GpuWorld::LightBox>& lights, const std::vector<GpuMaterial>& materials, const i64vec3& lo, u32* out) {
    const ivec3 n(X, Y, Z);
    std::vector<vec3> sum(CELLS, vec3(0.0f));
    std::vector<u32> hit; // cells with light
    const i64vec3 first = lo * i64(CELL), last = (lo + i64vec3(n)) * i64(CELL);
    for (const GpuWorld::LightBox& l : lights) {
        const i64vec3 a = glm::max(l.min, first), b = glm::min(l.max, last);
        if (a.x >= b.x || a.y >= b.y || a.z >= b.z) continue;
        const GpuMaterial& m = materials[std::min<size_t>(l.material, materials.size() - 1)];
        if (m.params.x < 1e-4f) continue;
        const dvec3 e(l.max - l.min);
        const double area = 2.0 * (e.x * e.y + e.y * e.z + e.x * e.z), volume = e.x * e.y * e.z;
        // Even spread over the box. Mean radiance of a light in open air at a few cells' distance, as the lattice of
        // glow.comp carries it (a point source S there gives 3 S / (2 pi r)).
        const vec3 light = vec3(m.color) * m.params.x * static_cast<float>(area / (48.0 * CELL * CELL) / volume);
        const i64vec3 c0 = a / i64(CELL) - i64vec3(a.x % CELL < 0, a.y % CELL < 0, a.z % CELL < 0);
        for (i64 z = c0.z; z * CELL < b.z; ++z)
            for (i64 y = c0.y; y * CELL < b.y; ++y)
                for (i64 x = c0.x; x * CELL < b.x; ++x) {
                    const i64vec3 c(x, y, z), p = glm::max(a, c * i64(CELL)), q = glm::min(b, (c + i64(1)) * i64(CELL)), d = q - p;
                    const auto wrap = [](i64 v, int size) { return static_cast<u32>(((v % size) + size) % size); };
                    const u32 i = wrap(x, X) + X * (wrap(y, Y) + Y * wrap(z, Z));
                    if (sum[i] == vec3(0.0f)) hit.push_back(i);
                    sum[i] += light * static_cast<float>(d.x * d.y * d.z);
                }
    }
    std::fill(out, out + CELLS, 0u);
    for (const u32 i : hit) out[i] = glm::packF3x9_E1x5(sum[i]);
}

} // namespace vox
