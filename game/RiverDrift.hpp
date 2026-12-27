#pragma once
// What floats by on brooks and rivers (D-W52): leaves, twigs, reeds, in a flood branches, sods and trunks, thin floes when the
// ice breaks up. Small voxel models that the current carries along; they keep off the banks, sink when they strand for long
// and only live around the observer. Nothing collides with them.
#include "core/Hash.hpp"
#include "render/VoxelInstances.hpp"

#include <functional>
#include <vector>

namespace vox {
class MaterialRegistry;
class VoxelModel;
class World;
} // namespace vox

namespace game {
using namespace vox;

class RiverDrift {
public:
    struct Scene {
        dvec3 observer{0.0};  // voxels
        float amount = 1.0f;  // 0 = nothing floats
        float flood = 0.0f;   // m above the normal level
        float leaves = 0.2f;  // 0..1: autumn
        float floes = 0.0f;   // 0..1: ice breaks up
        float time = 0.0f;
    };
    using CurrentFn = std::function<vec2(double x, double z)>;    // voxels -> m/s
    using SurfaceFn = std::function<double(double x, double z)>; // voxels: where the water should stand, to look for it there
    using RegisterFn = std::function<int(const VoxelModel&)>;     // model id or -1

    void bind(const MaterialRegistry& mats, const RegisterFn& add);
    void update(float dt, const Scene& s, const World& world, const MaterialRegistry& mats, const CurrentFn& current, const SurfaceFn& surface, float voxelSize);
    void append(std::vector<VoxelInstance>& out, float voxelSize) const;
    void fill() { fill_ = true; } // at once, also right in front of the observer
    void clear() { pieces_.clear(); }
    size_t count() const { return pieces_.size(); }

private:
    enum Kind : u8 { Leaf, Twig, Reed, Branch, Sod, Trunk, Floe, KINDS };
    struct Model {
        int id = -1;
        float scale = 1.0f; // 0.1-m units per model voxel
        float out = 0.0f;   // 0.1-m units its anchor stands above the surface
    };
    struct Piece {
        dvec3 pos{0.0}; // y: water surface below it
        dvec2 vel{0.0}; // m/s
        double goal = 0.0;
        float yaw = 0.0f, spin = 0.0f, age = 0.0f, stuck = 0.0f, look = 0.0f, phase = 0.0f, gone = 0.0f;
        Kind kind = Leaf;
        u8 model = 0;
        u32 id = 0;
    };
    bool top(const World& world, const MaterialRegistry& mats, double x, double z, double near, double& y) const;
    void spawn(const Scene& s, const World& world, const MaterialRegistry& mats, const CurrentFn& current, const SurfaceFn& surface, float voxelSize, bool close);

    std::vector<Model> models_[KINDS];
    std::vector<Piece> pieces_;
    Rng rng_{0xD81F7};
    u32 next_ = 0;
    float wait_ = 0.0f;
    bool fill_ = false, bound_ = false;
};

} // namespace game
