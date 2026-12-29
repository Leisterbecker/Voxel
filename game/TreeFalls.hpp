#pragma once
// Trees that fall before the eyes of the player during a storm (D-W59): one at a time, TreeFallGame.cpp. Which tree and how it
// moves: WorldGenerator::nextTreeFall, world/TreeFall.
#include "core/Hash.hpp"
#include "render/VoxelInstances.hpp"
#include "world/TreeFall.hpp"

#include <nlohmann/json_fwd.hpp>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace game {
using namespace vox;

struct TreeFallParams { // weather.json -> stormDamage.topple
    float strength = 1.0f;       // 0 = trees fall only where nobody looks
    vec2 every{14.0f, 45.0f};    // s of real time between two, in the strongest and in the weakest storm
    float near = 6.0f, far = 110.0f; // m: keeps away from the player; search radius
    float harm = 60.0f, limbHarm = 14.0f; // HP a trunk, a limb takes at most
    void load(const nlohmann::json& j);
};

struct TreeFalls {
    enum class Phase : u8 { Idle, Seeking, Loosening, Falling, Settling };
    struct Chip { // leaves and splinters
        dvec3 pos{0.0};
        vec3 vel{0.0f}, axis{0.0f, 1.0f, 0.0f};
        float spin = 0.0f, turn = 0.0f, life = 0.0f, top = 1.5f; // top: m/s it sinks at
        u32 model = 0;
    };
    struct Noise { // on its way to the ear
        double when = 0.0;
        std::string event;
        dvec3 at{0.0};
        float gain = 1.0f, pitch = 1.0f;
    };

    TreeFallParams params;
    Phase phase = Phase::Idle;
    std::shared_ptr<TreeFall> tree;
    std::future<std::shared_ptr<TreeFall>> seeking;
    float wait = 8.0f;           // s until the next one
    float t = 0.0f, since = 0.0f; // time of the fall; since the world was told
    u32 version = 0;             // of the storm damage that shows the present phase
    bool forced = false;         // by command, also in scripts
    std::optional<float> hold;   // s at which it stands still, for pictures
    bool hurt = false, cracked = false, struck = false;
    float pending = 0.0f;        // HP it does to the player in the next step
    std::vector<PackedModel> models; // on their way to the GPU
    std::vector<Chip> chips;
    std::vector<Noise> noises;
    double clock = 0.0;
    Rng rng{0x7F3E5};
    int count = 0;

    bool busy() const { return phase != Phase::Idle; }
    bool settled() const { return phase == Phase::Idle || (phase == Phase::Falling && hold && t >= *hold); }
};

} // namespace game
