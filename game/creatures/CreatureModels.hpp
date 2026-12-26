#pragma once
// Creature voxel models (D-C2): baked at load time per species as variants (sex, age, individual traits), each made
// of rigid parts with pivots (body, head, legs, wings, tail ...) for animation. Models have their own voxel size
// (finer than the world grid, e.g. 6 mm for a robin) and their own color palette (voxel value = palette index,
// 0 = empty), so they need no entries in materials.json.
//
// Rendering interface: a creature is drawn as its parts, each a small VoxelModel with a transform from part
// space (model voxels, origin = pivot) to world space (see CreatureRenderInstance).
#include "Species.hpp"
#include "world/VoxelModel.hpp"

#include <cmath>
#include <string>
#include <vector>

namespace game::creatures {

struct Palette {
    std::vector<vec3> colors{vec3(0)}; // linear RGB; index 0 = empty
    std::vector<float> variation{0.0f}; // per-voxel brightness jitter
    std::vector<u8> glow{0};             // 1: emissive (fireflies, D-C26)
    u16 add(vec3 linear, float variation, bool glows = false);
};

struct ModelPart {
    std::string name;
    VoxelModel model;  // anchor = pivot
    int parent = -1;   // part index or -1 (root, attached to the creature origin)
    vec3 offset{0};    // pivot in the parent's part space (or creature space for roots), model voxels
};

enum class Sex : u8 { Female, Male };

struct CreatureModel {
    std::string label;      // e.g. "Bock (Gabler)"
    int sexIndex = 0;       // into SpeciesDef::sexes
    bool winter = false;    // winter coat (appearance.winter) of the model that names it as `twin`
    int twin = -1;          // same animal in its winter coat, -1: none
    int antlerStage = 0;    // antler cycle (D-C23): 0 hard, 1 growing in velvet, 2 full in velvet, 3 cast
    int antlers[3] = {-1, -1, -1}; // the same animal in antler stages 1..3 (same coat), -1: none
    std::string prop; // not an animal but something at its home: "lodge", "stump", "nest", "anthill", "molehill"
    vec2 propSize{0};  // anthill (D-C38), molehill (D-C40): radius and height (m) of the dome
    bool propOld = false; // molehill: settled, grey and grassed over (D-C40)
    Age age = Age::Adult;
    float voxel = 0.02f;    // m per model voxel
    Palette palette;
    std::vector<ModelPart> parts;
    vec3 boundsMin{0}, boundsMax{0}; // rest pose, creature space (model voxels, origin = between the feet)
    float height = 0.0f;              // m, rest pose
    float eyeHeight = 0.0f;           // m (senses, raycasts)
    int find(const std::string& part) const; // -1 if missing
};

// Surface of an anthill (D-C38), m above its foot at `r` m from the center: a dome of radius R and height H, then a
// thin ring of litter to 1.25 R. The model is built from it and the ants walk on it.
inline float anthillHeight(float r, float R, float H) {
    if (r < R) return H * std::pow(1.0f - (r / R) * (r / R), 0.75f);
    return r < R * 1.25f ? 0.04f * (1.0f - (r - R) / (0.25f * R)) : 0.0f;
}

// Animation state written by the creature systems and turned into a pose per body plan.
enum class PoseKind : u8 { Stand, Move, Forage, Alert, Rest, Call, Fly, Climb, Swim, Jump, Wallow, Dabble, Spar, Curl, Dig }; // Dig: mole pushing soil out of a hill (D-C40)
struct AnimState {
    PoseKind pose = PoseKind::Stand;
    float phase = 0.0f;  // gait cycle (radians), advanced by the speed
    float speed = 0.0f;  // m/s
    float gaitAmount = 0.0f; // 0 walk .. 1 full run/gallop
    float time = 0.0f;   // seconds in the current pose (sub-animations: pecking, tail flicks, singing)
    float blend = 1.0f;  // 0..1 towards the current pose (smooth transitions)
    float headYaw = 0.0f;  // radians, looking at a threat
    float bodyPitch = 0.0f; // radians, nose up (climbing: pi/2)
};

// Part transforms (part space -> creature space, model voxels) for the given animation state.
void computePose(const SpeciesDef& species, const CreatureModel& model, const AnimState& anim, std::vector<mat4>& out);

// Bakes all variants of a species (deterministic from the world seed and the species id).
std::vector<CreatureModel> buildSpeciesModels(const SpeciesDef& species, u64 seed);

// Rasterizes the posed parts into one model (for the catalog and simple stamping). Voxel values stay palette indices.
VoxelModel composePose(const CreatureModel& model, const std::vector<mat4>& parts);

} // namespace game::creatures
