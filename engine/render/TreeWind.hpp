#pragma once
// Trees swaying in the wind (D-R18). Every tree and bush near the camera is a damped oscillator driven by the wind
// field at its place: tall trees swing slowly, bushes fast. A small map around the camera (texels of MAP_TEXEL m) tells
// the ray marcher which tree stands where and how far its top is out; primary rays are bent back by that (trace.glsl).
#include <functional>
#include <future>
#include <memory>
#include <span>
#include <unordered_map>
#include <vector>

#include "core/Types.hpp"

namespace vox {

// A swaying structure of the world (WorldGenerator::treesNear), lengths in level-0 voxels.
struct TreeInfo {
    dvec3 base{0.0};     // trunk on the ground
    float height = 0.0f; // above the base
    float radius = 0.0f; // crown
    float flex = 1.0f;   // how easily it bends (1 = broadleaf tree)
    u64 id = 0;
};

class TreeWind {
public:
    static constexpr int MAP_SIZE = 256;        // must match trace.glsl
    static constexpr float MAP_TEXEL = 0.5f;    // m
    static constexpr float MAP_RADIUS = MAP_SIZE * MAP_TEXEL * 0.5f;

    float strength = 1.0f; // 0 = off
    float flutter = 1.0f;  // small movement of the foliage

    ~TreeWind() { reset(); }
    // Forgets all trees; waits for a running job (it reads the world generator).
    void reset();

    using Gather = std::function<std::vector<TreeInfo>(dvec3 centerVoxels, double radiusVoxels)>;
    using Submit = std::function<void(std::function<void()>)>;
    // Collects the trees around `center` (voxels) in a job when the camera has moved far enough.
    void follow(dvec3 center, float voxelSize, const Gather& gather, const Submit& submit);

    // Advances the oscillators by dt. dt <= 0: the trees stand still in their mean lean (scripts).
    void update(float dt, float time, const std::function<vec3(dvec3 worldM)>& wind);

    // Writes the map for the shader: xy sway of the tree top (voxels), z ground at the tree relative to originY,
    // w whole number of 1/8 voxels: height, fraction: how much the foliage flutters. Returns the highest tree top (relative).
    // `scale`: for all movement (snow load).
    float write(std::span<vec4> out, i64 originY, float scale) const;
    bool active() const { return strength > 0.0f && map_ && !map_->trees.empty(); }
    i64vec2 mapMin() const { return map_ ? map_->min : i64vec2(0); } // voxels
    size_t count() const { return map_ ? map_->trees.size() : 0; }

private:
    struct Texel {
        u32 cell;          // index in the map
        u16 tree[2];       // the two trees with the largest weight
        float weight[2];   // sum <= 1
        float flutter;     // 0 at the trunks (wood is stiff), 1 in the outer crown
    };
    struct Map {
        i64vec2 min{0};
        std::vector<TreeInfo> trees;
        std::vector<Texel> texels; // only cells with a tree
    };
    struct State {
        vec2 pos{0.0f}, vel{0.0f}; // tip displacement (m)
    };
    static std::shared_ptr<Map> build(std::vector<TreeInfo> trees, i64vec2 min, float voxelSize);

    std::shared_ptr<Map> map_;
    std::vector<State> states_;
    std::future<std::shared_ptr<Map>> pending_;
    dvec3 center_{1e18};
    float voxelSize_ = 0.1f;
};

} // namespace vox
