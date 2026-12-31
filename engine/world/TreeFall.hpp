#pragma once
// A tree that falls while one watches (D-W59). WorldGenerator::nextTreeFall() picks one of those a storm would have thrown had
// nobody been near (Windthrow.cpp) and cuts it out of its model; here is how it moves: a pure function of the time since it began
// to give way. It ends exactly where the generator draws the fallen tree. Lengths in voxels, times in seconds.
#include "world/Chunk.hpp"

#include <glm/gtc/quaternion.hpp>
#include <vector>

namespace vox {

// A voxel model ready for the GPU: two materials per word, x fastest (Renderer::setReservedModels).
struct PackedModel {
    ivec3 size{0}, anchor{0};
    std::vector<u32> words;
};

struct TreeFall {
    enum Kind : u8 { Uprooted, Snapped, Limb };
    Kind kind = Uprooted;
    u32 storm = 0;
    i64vec3 tree{0};              // anchor of the tree: its key
    int structure = -1;

    std::vector<PackedModel> parts; // blocks of the piece, anchor = origin of the tree model
    int step = 1;                 // voxels per model voxel
    MaterialId leaf = AIR, wood = AIR; // what flies about when it strikes
    glm::quat stand{1, 0, 0, 0};  // how the model stood
    vec3 pivot{0.0f};             // model point it turns around
    dvec3 from{0.0}, to{0.0};     // world place of the pivot, standing and lying
    glm::quat lie{1, 0, 0, 0};
    vec3 dir{1.0f, 0.0f, 0.0f};   // horizontal, the way it falls
    float angle = 0.0f;           // radians, from upright to lying
    float height = 0.0f, trunk = 0.0f, crown = 0.0f; // of the piece; radii of the trunk and the crown
    i64vec3 probe{0};             // a voxel of the standing tree and what it is made of: gone once the world shows the gap
    MaterialId probed = AIR;
    i64vec3 stand0{0}, stand1{0}, lie0{0}, lie1{0}; // boxes around it, standing and lying

    // Works out the motion. `sway`: how far the wind holds the top out at the start (m, x/z).
    // `push` 0..1: a tornado throws it over instead of working it loose (D-W61).
    void prepare(float voxelSize, vec2 sway, float push = 0.0f);
    float creak() const { return creak_; }    // until it breaks or the roots let go
    float landing() const { return landing_; } // it strikes the ground
    float still() const { return landing_ + 1.6f; }
    struct Pose {
        dvec3 pos{0.0}; // of the model's origin
        glm::quat rot{1, 0, 0, 0};
    };
    Pose pose(float t) const;
    float speed(float t) const; // m/s of the top
    // Axis of the trunk at a time: from the lower end, `height` long.
    void axis(float t, dvec3& foot, vec3& along) const;

private:
    static constexpr float RATE = 60.0f;
    float at(float t) const; // angle while falling
    float creak_ = 0.0f, landing_ = 0.0f, start_ = 0.0f, voxelSize_ = 0.1f;
    vec2 sway_{0.0f};             // radians, x/z
    std::vector<float> angles_;   // from giving way on, RATE per second
};

} // namespace vox
