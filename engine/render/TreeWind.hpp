#pragma once
// Trees swaying in the wind (D-R18). Every tree and bush near the camera is a damped oscillator driven by the wind
// field at its place: tall trees swing slowly, bushes fast. A small map around the camera (texels of MAP_TEXEL m) tells
// the ray marcher which tree stands where and how far its top is out; primary rays are bent back by that (trace.glsl).
#include <array>
#include <functional>
#include <future>
#include <memory>
#include <span>
#include <vector>

#include "core/Types.hpp"

namespace vox {

// A swaying structure of the world, lengths in level-0 voxels.
struct TreeInfo {
    dvec3 base{0.0};     // trunk on the ground
    float height = 0.0f; // above the base
    float radius = 0.0f; // crown
    float flex = 1.0f;   // how easily it bends (1 = broadleaf tree, 0 = rigid: stops the trees next to it)
    int trunk = -1;      // height above the base with a solid voxel (TreeWind::Standing), -1: unknown
    u64 id = 0;
};

class TreeWind {
public:
    static constexpr int MAP_SIZE = 256;     // must match trace.glsl
    static constexpr float MAP_TEXEL = 0.75f; // m
    static constexpr size_t MAP_VALUES = size_t(MAP_SIZE) * MAP_SIZE * 2; // vec4 per buffer, see write()
    static constexpr int BUFFERS = 2;        // frames in flight

    float strength = 1.0f; // 0 = off
    float flutter = 1.0f;  // small movement of the foliage

    ~TreeWind() { reset(); }
    // Forgets all trees; waits for a running job (it reads the world generator).
    void reset();
    void lookAgain() { center_ = dvec3(1e18); } // other trees stand here now (D-W58); the rest keep swinging

    struct Field {
        std::vector<TreeInfo> trees;
        std::vector<float> ground; // height at the MAP_SIZE^2 texels
    };
    using Gather = std::function<Field(i64vec2 minVoxels, int size, double texelVoxels)>;
    using Submit = std::function<void(std::function<void()>)>;
    // Is there still something solid at this world voxel? Trees that were cut down stop bending the space around them.
    using Standing = std::function<bool(i64vec3)>;
    // Collects the trees around `center` (voxels) in a job when the camera has moved far enough.
    void follow(dvec3 center, float voxelSize, const Gather& gather, const Submit& submit, const Standing& standing);

    // Advances the oscillators by dt. dt <= 0: the trees stand still in their mean lean (scripts).
    // `bodies` drag the bushes they walk through along; behind them the bush swings back (D-R32).
    struct Body {
        dvec3 position{0.0}; // feet, world m
        float radius = 0.3f;
        vec2 velocity{0.0f}; // m/s
    };
    void update(float dt, float time, const std::function<vec3(dvec3 worldM)>& wind, std::span<const Body> bodies = {});
    static constexpr float BUSH_HEIGHT = 3.5f; // m; must match trace.glsl

    // Writes the map for the shader into the buffer of a frame. First half: xy sway of the tree top (voxels), z ground
    // relative to originY, w whole number of 1/8 voxels: height above it, fraction: how much the foliage flutters.
    // Second half: xy change of the sway since the last call. `scale`: for all movement (snow load).
    // Returns the highest tree top (relative).
    float write(std::span<vec4> out, int buffer, i64 originY, float scale);
    vec2 swayOf(dvec3 base) const; // m the top of the tree at this place is out (x/z), 0 if there is none (D-W59)
    bool active() const { return strength > 0.0f && map_ && !map_->texels.empty(); }
    i64vec2 mapMin() const { return map_ ? map_->min : i64vec2(0); } // voxels
    size_t count() const { return map_ ? map_->trees.size() : 0; }

private:
    struct Texel {
        u32 cell;        // index in the map
        u16 tree[2];     // the two trees with the largest weight
        float weight[2]; // sum <= 1
        float flutter;   // 0 at the trunks (wood is stiff), 1 in the outer crown
        float ground;    // voxels; at least the base of the tree, so the slope above a tree stands still
        float height;    // of the trees above it
    };
    struct Map {
        i64vec2 min{0};
        i64 baseY = 0;
        std::vector<TreeInfo> trees; // flex > 0
        std::vector<Texel> texels;   // only cells with a tree
    };
    struct State {
        vec2 pos{0.0f}, vel{0.0f}; // tip displacement (m)
        vec2 written{0.0f};        // displacement of the last frame (voxels)
        bool known = false;        // `written` is valid
        bool standing = true;
    };
    static std::shared_ptr<Map> build(Field field, i64vec2 min, float voxelSize);

    std::shared_ptr<Map> map_;
    std::vector<State> states_;
    std::future<std::shared_ptr<Map>> pending_;
    std::array<const void*, BUFFERS> filled_{}; // map whose empty cells are already cleared in this buffer
    size_t checkNext_ = 0;
    dvec3 center_{1e18};
    float voxelSize_ = 0.1f;
};

} // namespace vox
