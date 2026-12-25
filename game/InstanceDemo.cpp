#include "InstanceDemo.hpp"

#include "render/Renderer.hpp"
#include "world/Materials.hpp"
#include "world/VoxelModel.hpp"
#include "world/World.hpp"

#include <cmath>

namespace vox {

namespace {
// Box-shaped part of `size` voxels filled with `mat`, a second material on the given y rows (e.g. hooves).
VoxelModel boxModel(ivec3 size, ivec3 anchor, MaterialId mat, MaterialId accent, int accentRows, bool accentTop) {
    std::vector<MaterialId> dense(static_cast<size_t>(size.x) * size.y * size.z, mat);
    for (int z = 0; z < size.z; ++z)
        for (int y = 0; y < size.y; ++y)
            for (int x = 0; x < size.x; ++x) {
                const bool accentRow = accentTop ? y >= size.y - accentRows : y < accentRows;
                if (accentRow) dense[x + static_cast<size_t>(y) * size.x + static_cast<size_t>(z) * size.x * size.y] = accent;
            }
    return VoxelModel(size, anchor, dense);
}
MaterialId pick(const MaterialRegistry& m, const char* name, const char* fallback) {
    const MaterialId id = m.find(name);
    return id != AIR ? id : m.find(fallback);
}
} // namespace

InstanceDemo::InstanceDemo(Renderer& renderer, const MaterialRegistry& materials, const World& world, float voxelSize)
    : renderer_(renderer), world_(world), scale_(0.1f / voxelSize), materials_(materials) {}

double InstanceDemo::groundAt(double x, double z, double fromY) const {
    const auto hit = world_.raycast(dvec3(x, fromY, z), dvec3(0.0, -1.0, 0.0), 400.0);
    return hit ? static_cast<double>(hit->voxel.y + 1) : fromY - 20.0;
}

void InstanceDemo::start(dvec3 eye, float yaw, int count, std::optional<double> floor) {
    floor_ = floor;
    if (!registered_) {
        // Model x = forward, y = up. Sizes in 0.1-m voxels: body 1.4 x 0.7 x 0.6 m, legs 0.9 m.
        const MaterialId fur = pick(materials_, "clay", "dirt");
        const MaterialId dark = pick(materials_, "oak_bark_dark", "dirt");
        const MaterialId light = pick(materials_, "flower_white", "sand");
        body_ = renderer_.registerVoxelModel(boxModel({14, 7, 6}, {7, 3, 3}, fur, light, 2, false));
        head_ = renderer_.registerVoxelModel(boxModel({6, 5, 4}, {0, 2, 2}, fur, dark, 1, true));
        leg_ = renderer_.registerVoxelModel(boxModel({2, 9, 2}, {1, 9, 1}, fur, dark, 2, false));
        registered_ = true;
    }
    walkers_.clear();
    const double unit = static_cast<double>(scale_); // level-0 voxels per 0.1 m
    const dvec3 fwd(std::sin(yaw), 0.0, -std::cos(yaw));
    const dvec3 right(std::cos(yaw), 0.0, std::sin(yaw));
    for (int i = 0; i < count; ++i) {
        const double a = (static_cast<double>(i) + 0.5) / count - 0.5;
        const dvec3 c = eye + fwd * (80.0 + 20.0 * (i % 3)) * unit + right * a * 160.0 * unit;
        walkers_.push_back({c, (15.0 + 5.0 * (i % 4)) * unit, i * 1.7, (i % 2 ? 1.0 : -1.0) * (0.6 + 0.1 * (i % 3))});
    }
    renderer_.instanceProvider = [this](double time, std::vector<VoxelInstance>& out) {
        out.clear();
        const double u = static_cast<double>(scale_);
        u32 id = 1;
        for (const Walker& w : walkers_) {
            // Walk on the circle; the body faces along the tangent.
            const double ang = w.phase + time * w.speed * (12.0 * u) / w.radius;
            const dvec3 pos = w.center + dvec3(std::cos(ang), 0.0, std::sin(ang)) * w.radius;
            const dvec3 tangent = dvec3(-std::sin(ang), 0.0, std::cos(ang)) * (w.speed > 0.0 ? 1.0 : -1.0);
            const float heading = static_cast<float>(std::atan2(-tangent.z, tangent.x)); // model x -> tangent
            const glm::quat yawQ = glm::angleAxis(heading, vec3(0, 1, 0));
            const double ground = floor_ ? *floor_ : groundAt(pos.x, pos.z, w.center.y + 60.0 * u);
            const double stride = time * std::abs(w.speed) * 9.0;
            const double bob = std::abs(std::sin(stride)) * 0.4 * u;
            const dvec3 body = dvec3(pos.x, ground + 12.0 * u + bob, pos.z);
            auto local = [&](vec3 v) { return body + dvec3(yawQ * (v * static_cast<float>(u))); };
            out.push_back({body_, body, yawQ, scale_, id++});
            const glm::quat headQ = yawQ * glm::angleAxis(0.35f + 0.1f * static_cast<float>(std::sin(stride * 0.5)), vec3(0, 0, 1));
            out.push_back({head_, local(vec3(7.0f, 3.0f, 0.0f)), headQ, scale_, id++});
            const vec3 hips[4] = {{5, -2, 2}, {5, -2, -2}, {-5, -2, 2}, {-5, -2, -2}};
            for (int l = 0; l < 4; ++l) {
                const double ph = stride + ((l == 0 || l == 3) ? 0.0 : 3.14159265);
                const glm::quat legQ = yawQ * glm::angleAxis(static_cast<float>(0.5 * std::sin(ph)), vec3(0, 0, 1));
                out.push_back({leg_, local(hips[l]), legQ, scale_, id++});
            }
        }
    };
}

void InstanceDemo::stop() {
    walkers_.clear();
    renderer_.instanceProvider = nullptr;
    renderer_.setInstances({});
}

} // namespace vox
