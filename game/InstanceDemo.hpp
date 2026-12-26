#pragma once
// Test animals for the dynamic voxel instances (D-R3): four-legged walkers made of six rigid parts (body, head,
// four legs) that walk in circles and swing their legs. Console: `instances demo [n]`, `instances off`.
// Only for testing the renderer; real animals come from the creatures area.
#include "core/Types.hpp"

#include <optional>
#include <vector>

namespace vox {

class Renderer;
class MaterialRegistry;
class World;

class InstanceDemo {
public:
    InstanceDemo(Renderer& renderer, const MaterialRegistry& materials, const World& world, float voxelSize);
    // Places `count` walkers in a ring in front of `eye` (level-0 voxels), looking along `yaw` (radians).
    // `floor`: world height (level-0 voxels) they walk on instead of the ground, e.g. a water surface (mirror images, D-R31).
    void start(dvec3 eye, float yaw, int count, std::optional<double> floor = {});
    void stop();

private:
    struct Walker {
        dvec3 center;  // circle center (level-0 voxels)
        double radius; // level-0 voxels
        double phase, speed;
    };
    double groundAt(double x, double z, double fromY) const;

    Renderer& renderer_;
    const World& world_;
    float scale_ = 1.0f; // level-0 voxels per model voxel (models are drawn at 0.1 m)
    u32 body_ = 0, head_ = 0, leg_ = 0;
    bool registered_ = false;
    const MaterialRegistry& materials_;
    std::vector<Walker> walkers_;
    std::optional<double> floor_;
};

} // namespace vox
