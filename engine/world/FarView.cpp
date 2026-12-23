#include "world/FarView.hpp"

#include "world/Planet.hpp"
#include "world/WorldGenerator.hpp"

#include <algorithm>
#include <bit>
#include <cmath>

namespace vox {

namespace {
u32 packColor(vec3 linear, int a) {
    const auto c = [](float v) { return static_cast<u32>(std::sqrt(std::clamp(v, 0.0f, 1.0f)) * 255.0f + 0.5f); };
    return c(linear.r) | (c(linear.g) << 8) | (c(linear.b) << 16) | (static_cast<u32>(a) << 24);
}
} // namespace

FarView FarView::build(const WorldGenerator& gen, dvec3 place, float yearPhase) {
    FarView v;
    const float vs = gen.voxelSize();
    v.place = place * static_cast<double>(vs);
    v.cells.resize(static_cast<size_t>(NEAR * NEAR + FAR * FAR) * 2);
    const auto& mats = gen.materials();

    // Near: the finished terrain.
    const int step = std::max(1, static_cast<int>(std::lround(NEAR_CELL / vs)));
    const auto corner = [&](double c, int n, double s) { return static_cast<i64>(std::floor(c / s) - n / 2) * static_cast<i64>(s); };
    const i64 x0 = corner(place.x, NEAR, step), z0 = corner(place.z, NEAR, step);
    v.nearCorner = vec2(dvec2(static_cast<double>(x0) - place.x, static_cast<double>(z0) - place.z) * static_cast<double>(vs));
    std::vector<MapSample> s(static_cast<size_t>(NEAR) * NEAR);
    gen.sampleSurfaceGrid(x0, z0, NEAR, NEAR, step, s.data());
    vec3 sum(0.0f);
    int land = 0;
    for (int j = 0; j < NEAR; ++j)
        for (int i = 0; i < NEAR; ++i) {
            const MapSample& c = s[i + j * NEAR];
            const MapSample& cx = s[std::min(i + 1, NEAR - 1) + j * NEAR];
            const MapSample& cz = s[i + std::min(j + 1, NEAR - 1) * NEAR];
            const SurfaceBiome& b = gen.surfaceBiome(c.biome);
            const float slope = std::hypot(cx.height - c.height, cz.height - c.height) / static_cast<float>(step);
            vec3 col = mats.get(b.surface).color;
            if (!b.grass.empty()) col = glm::mix(col, mats.get(b.grass[0]).color, std::clamp(b.grassDensity * 1.5f, 0.0f, 0.8f));
            if (b.cliff != AIR) col = glm::mix(col, mats.get(b.cliff).color, glm::smoothstep(0.6f, 1.1f, slope / std::max(b.cliffSlope, 0.1f)));
            int a = b.canopy && slope < b.cliffSlope ? 130 : 0;
            float h = c.height;
            if (c.water > c.height) {
                const float depth = (c.water - c.height) * vs;
                col = glm::mix(col * 0.5f, vec3(0.012f, 0.045f, 0.06f), 1.0f - std::exp(-0.7f * depth));
                h = c.water;
                a = 255;
            } else {
                sum += col;
                ++land;
            }
            u32* out = &v.cells[static_cast<size_t>(i + j * NEAR) * 2];
            out[0] = std::bit_cast<u32>(static_cast<float>((static_cast<double>(h) - place.y) * vs));
            out[1] = packColor(col, a);
        }
    if (land > 0) v.landColor = sum / static_cast<float>(land);
    const MapSample& here = s[NEAR / 2 + (NEAR / 2) * NEAR];
    const double depth = (static_cast<double>(here.height) - place.y) * vs;
    if (here.water > here.height && depth < 4.0 && (static_cast<double>(here.water) - place.y) * vs > 1.0) v.kind = Kind::Water;
    else if (depth > 4.0) v.kind = Kind::Cave;

    // Far: the broad terrain, heights above the sea.
    std::vector<float> far(static_cast<size_t>(FAR) * FAR);
    const dvec2 fc = dvec2(v.place.x, v.place.z) - dvec2(0.5 * FAR * FAR_CELL);
    gen.broadHeights(far.data(), fc, FAR, FAR_CELL);
    v.farCorner = vec2(-0.5f * FAR * FAR_CELL);
    const double sea = static_cast<double>(gen.seaLevelVoxels()) * vs;
    for (int k = 0; k < FAR * FAR; ++k) {
        u32* out = &v.cells[static_cast<size_t>(NEAR * NEAR + k) * 2];
        const bool water = far[k] <= 0.0f;
        out[0] = std::bit_cast<u32>(static_cast<float>(sea + far[k] - v.place.y));
        out[1] = packColor(water ? vec3(0.012f, 0.045f, 0.06f) : v.landColor, water ? 255 : 0);
    }

    if (const PlanetMap* planet = gen.planet()) {
        const dvec2 p = gen.planetPosition(place.x, place.z);
        const auto c = planet->climateAt(p.x, p.y);
        const float phase = c.latitude < 0.0 ? yearPhase + 0.5f : yearPhase;
        const float now = c.tempMean - c.tempAmp * std::cos(6.2831853f * phase);
        const float line = c.elevation + now / std::max(planet->lapseRate(), 1e-4f); // altitude (m) of 0 degrees
        v.snowLine = static_cast<float>(line + sea - v.place.y);
        v.temperature = v.snowLine * planet->lapseRate();
    }
    return v;
}

} // namespace vox
