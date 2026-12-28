#pragma once
// Air bubbles under water (D-R23): where they rise. Breath of a diving player, the plunge into the water, chains from
// springs, rotting mud and methane seeps, the churned pools below waterfalls. The shader (bubbles.glsl) draws the single bubbles.
#include "render/Renderer.hpp"
#include "world/WorldGenerator.hpp"

#include <span>
#include <string>
#include <vector>

namespace vox {

class Bubbles {
public:
    struct Frame {
        dvec3 eye{0};          // camera (level-0 voxels)
        dvec3 mouth{0};        // the player's face
        vec3 forward{0, 0, 1}; // where it looks
        double surface = 0;    // height of the water around the camera (voxels), valid while `diving`
        bool diving = false;   // the camera is in (or right at) the water
        bool breathing = false; // the player's head is under water
        float sinking = 0;     // downward speed of the player (m/s)
        float time = 0;        // animation time of the water (s)
        const WorldGenerator* generator = nullptr;
        std::span<const Renderer::Waterfall> falls;
    };
    void update(const Frame& f);
    // Writes the columns next to the camera into the uniforms.
    void write(FrameUniforms& u, i64vec3 origin) const;
    // A burst in front of the camera, `age` seconds old (scripts, whose time stands still).
    void test(const Frame& f, float age, bool plunge);

    std::string describe() const; // console: the columns around the camera

    float density = 1.0f; // of the chains, 0 = no bubbles at all

private:
    struct Column {
        dvec3 at{0};       // foot (voxels)
        float height = 0;  // m to the surface
        float start = -1e9f, end = 1e9f; // s, first and last emission
        float rate = 5, spread = 0.1f, radius = 0.004f, rise = 0.32f;
        float seed = 0;
        float skin = 0; // gas: share of the white hydrate skin (< 1)
        enum Kind { Steady, Chains, White, Gas } kind = Steady; // chains come with pauses, white water adds a cloud of fine
                                                               // air, gas swells and ebbs and dissolves on its way up
    };
    void breathe(const Frame& f, float start);
    void plunge(const Frame& f, float start, float length);
    void collect(const Frame& f);

    std::vector<Column> fixed_, bursts_;
    dvec3 collectedAt_{1e18};
    double surface_ = 0, sources_ = -1;
    dvec3 eye_{0};
    bool diving_ = false, wasBreathing_ = false;
    float nextBreath_ = 0, nextPlunge_ = 0, plungeEnd_ = 0, lastTime_ = 0, voxel_ = 0.1f;
    u32 seed_ = 0;
};

} // namespace vox
