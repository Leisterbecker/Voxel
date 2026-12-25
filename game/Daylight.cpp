#include "Daylight.hpp"

#include "core/Profiler.hpp"
#include "world/World.hpp"

#include <algorithm>
#include <cmath>

namespace vox {

namespace {
constexpr int RAYS = 128;
constexpr int STRIDE = 37;         // coprime to RAYS: spreads the first rays over the sphere
constexpr double RANGE_M = 24.0;   // a ray this long without a hit sees daylight
constexpr double MOVE_M = 0.3;     // probe again after this distance ...
constexpr int MAX_AGE = 20;        // ... or after this many frames (digging, doors, streaming)
constexpr float HYSTERESIS = 1.6f; // leaving the dark takes this many times the share

// Foliage and glass let light pass: a thicket is not a cave.
bool translucent(const MaterialRegistry& materials, MaterialId m) {
    if (!materials.isSolid(m)) return true;
    const std::string& a = materials.get(m).acoustic;
    return a == "foliage" || a == "glass";
}

bool escapes(const World& world, const MaterialRegistry& materials, dvec3 from, const dvec3& dir, double range) {
    double left = range;
    while (left > 0.0) {
        const auto hit = world.raycast(from, dir, left);
        if (!hit) return true;
        if (!translucent(materials, hit->material)) return false;
        const double step = std::max(hit->distance, 0.0) + 0.5;
        from += dir * step;
        left -= step;
    }
    return true;
}
} // namespace

bool Daylight::dark(const World& world, const MaterialRegistry& materials, dvec3 eye, float voxelSize, float minShare) {
    if (minShare <= 0.0f) return false;
    const double move = MOVE_M / voxelSize;
    const dvec3 d = eye - probedAt_;
    if (++age_ < MAX_AGE && glm::dot(d, d) < move * move) return dark_;
    VOX_PROFILE_SCOPE("Tageslicht am Auge");
    probedAt_ = eye;
    age_ = 0;

    const float limit = minShare * RAYS * (dark_ ? HYSTERESIS : 1.0f);
    int open = 0;
    for (int i = 0; i < RAYS; ++i) {
        const int k = i * STRIDE % RAYS;
        const double y = 1.0 - (2.0 * k + 1.0) / RAYS; // Fibonacci sphere
        const double r = std::sqrt(1.0 - y * y);
        const double a = 2.399963229728653 * k + 0.7; // offset: no ray exactly along an axis (World::raycast)
        if (escapes(world, materials, eye, dvec3(std::cos(a) * r, y, std::sin(a) * r), RANGE_M / voxelSize) &&
            static_cast<float>(++open) > limit) {
            return dark_ = false; // outdoors this ends after a handful of rays
        }
    }
    return dark_ = true;
}

} // namespace vox
