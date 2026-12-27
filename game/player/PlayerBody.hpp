#pragma once
// The player's own body (D-P1): a humanoid voxel model made of rigid parts (pelvis, torso, head, arms, legs), built at
// load time from assets/player.json (proportions and colors) and posed every frame from the movement state. It is
// drawn as voxel instances (D-R3) like the creatures, so it casts shadows, shows up in reflections and can be seen
// when looking down in first person. The camera is attached to the posed head (PlayerCamera), so body motion (gait
// bounce, crouch, landing) and camera motion are the same thing.
//
// Space: meters, figure looks along -z, x = right, y = up, origin between the feet on the ground.
#include "core/Types.hpp"

#include <glm/gtc/quaternion.hpp>
#include "../creatures/CreatureModels.hpp"

#include <nlohmann/json_fwd.hpp>

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace vox {
class MaterialRegistry;
struct VoxelInstance;
} // namespace vox

namespace game::player {

using namespace vox;

struct BodyProportions {
    float voxel = 0.025f;       // m per model voxel
    float hipHeight = 0.93f;    // hip joint above the ground (standing)
    float thigh = 0.45f, shin = 0.40f, foot = 0.08f; // shin: knee to ankle; foot: ankle to sole
    float torso = 0.42f, shoulderWidth = 0.44f, waist = 0.34f, depth = 0.22f;
    float upperArm = 0.30f, forearm = 0.27f, hand = 0.09f;
    float head = 0.24f, neck = 0.06f;
    float eyeAboveNeck = 0.15f, eyeForward = 0.10f; // eye position relative to the neck joint (head upright)
    float eyeForwardDown = 0.07f; // extra forward when looking straight down (the neck bends forward)
};

struct BodyColors {
    vec3 skin, hair, shirt, shirtDark, trousers, belt, boots, eyes; // linear RGB
};

struct Appearance {
    BodyProportions p;
    BodyColors c;
    static Appearance fromJson(const nlohmann::json& j);
};

// What the body does this frame (written by PlayerAvatar::update from the movement state).
struct BodyAnim {
    float phase = 0.0f;      // gait cycle (radians), advanced with the distance walked
    float speed = 0.0f;      // m/s horizontal (smoothed)
    float stride = 0.0f;     // 0 standing .. 1 full stride (walk), > 1 running
    float crouch = 0.0f;     // 0 standing .. 1 crouched (smoothed)
    float land = 0.0f;       // landing dip in m (spring, >= 0 compresses the knees)
    float air = 0.0f;        // 0 on the ground .. 1 in the air (smoothed)
    float swim = 0.0f;       // 0 .. 1 in water (smoothed)
    float swimPhase = 0.0f;  // stroke cycle
    float action = 0.0f;     // 1 .. 0 after digging/building (arm swing)
    int actionArm = 1;       // 0 left (build: push the block), 1 right (dig: swing the tool)
    float hold[2] = {0, 0};  // 0 .. 1: the hand holds something (arm raised into view, follows the look)
    float bodyYaw = 0.0f;    // radians, like Transform::yaw (feet and hips)
    float lookYaw = 0.0f, lookPitch = 0.0f; // head direction (Transform)
};

// Indices of the parts in the model (fixed order, see buildBody).
enum BodyPart : int {
    PELVIS, TORSO, HEAD, UPPER_ARM_L, FOREARM_L, UPPER_ARM_R, FOREARM_R, THIGH_L, SHIN_L, FOOT_L, THIGH_R, SHIN_R, FOOT_R,
    PART_COUNT
};

// Bakes the parts (palette indices) from the appearance.
creatures::CreatureModel buildBody(const Appearance& a);

// Pelvis drop (m) for a crouch amount and gait (shared by the body pose and the camera).
struct PoseResult {
    std::vector<mat4> parts; // part space -> body space (model voxels), like creatures::computePose
    vec3 neck{0};            // neck joint in body space (m), after the pose
    mat4 hand[2]{mat4(1.0f), mat4(1.0f)}; // grip frame of the left/right hand in body space (m): held items attach here
    float torsoPitch = 0.0f; // forward lean (radians)
};
void poseBody(const creatures::CreatureModel& model, const Appearance& a, const BodyAnim& anim, PoseResult& out);
// First-person eye in body space (m): neck joint of the pose + head offset turned with the look.
vec3 eyeInBody(const Appearance& a, const BodyAnim& anim, const PoseResult& pose);

// Owns the model, its GPU registration and the per-frame animation of the player's body.
class PlayerAvatar {
public:
    explicit PlayerAvatar(Appearance a);
    const Appearance& appearance() const { return a_; }
    const creatures::CreatureModel& model() const { return model_; }

    // Palette colors as extra materials, before the material table goes to the GPU (same order every load).
    static void addMaterials(MaterialRegistry& materials, const nlohmann::json& playerJson);
    // Registers the parts (material ids instead of palette indices) with the renderer.
    void bindRenderer(MaterialRegistry& materials, const std::function<int(const VoxelModel&)>& registerModel);
    bool bound() const { return !partIds_.empty(); }
    // Clothing (D-P10): body colors replaced by worn items (palette index from colorIndex -> linear RGB). The colors
    // must be materials already (ItemLibrary::addMaterials); every new combination registers the parts once more.
    void setOutfit(const std::vector<std::pair<int, vec3>>& colors);
    static int colorIndex(const std::string& name); // hair, tunic, tunicTrim, trousers, belt, boots, hands, skin; -1 unknown

    BodyAnim& anim() { return anim_; }
    const BodyAnim& anim() const { return anim_; }
    const PoseResult& pose() const { return pose_; }
    void computePose() { poseBody(model_, a_, anim_, pose_); }

    // Held items (D-P2): renderer model id (-1 = empty hand), model voxel size (m) and the rotation in the hand.
    void setHeld(int hand, int model, float voxel, vec3 holdDeg);
    bool holding(int hand) const { return held_[hand].model >= 0; }

    // Appends the posed parts (and held items) at `feet` (level-0 voxels). `showHead` = false in first person.
    void appendInstances(dvec3 feet, float voxelSize, bool showHead, std::vector<VoxelInstance>& out) const;

private:
    Appearance a_;
    creatures::CreatureModel model_;
    std::vector<int> partIds_;
    MaterialRegistry* materials_ = nullptr;
    std::function<int(const VoxelModel&)> register_;
    std::map<std::string, std::vector<int>> outfits_; // color key -> part models
    std::vector<int> bindParts(const std::vector<std::pair<int, vec3>>& colors) const;
    struct Held {
        int model = -1;
        float voxel = 0.0125f;
        glm::quat rot{1, 0, 0, 0};
    };
    Held held_[2];
    BodyAnim anim_;
    PoseResult pose_;
};

} // namespace game::player
