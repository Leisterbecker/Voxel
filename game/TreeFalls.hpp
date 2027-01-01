#pragma once
// Trees that fall before the eyes of the player during a storm (D-W59), one at a time, and by the dozen along the lane of a
// tornado (D-W61): TreeFallGame.cpp. Which trees and how they move: WorldGenerator::nextTreeFall, laneTreeFalls, world/TreeFall.
#include "core/Hash.hpp"
#include "render/VoxelInstances.hpp"
#include "world/TreeFall.hpp"
#include "world/Windthrow.hpp"

#include <nlohmann/json_fwd.hpp>
#include <algorithm>
#include <array>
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
    int lane = 10;               // at each step of a tornado's lane
    float laneFar = 160.0f;      // m
    float harm = 60.0f, limbHarm = 14.0f; // HP a trunk, a limb takes at most
    void load(const nlohmann::json& j);
};

struct TreeFalls {
    enum class Phase : u8 { Idle, Seeking, Loosening, Falling, Settling };
    struct Item { // one tree on its way
        std::shared_ptr<TreeFall> tree;
        u32 model = 0;            // first of its parts
        float t = 0.0f;           // time of the fall, < 0: not yet
        bool hurt = false, cracked = false, struck = false;
    };
    // Trees that go together: act 0 is the one of a gale, the others take turns along the lane of a tornado.
    struct Act {
        Phase phase = Phase::Idle;
        u32 bank = 0, words = 0;  // of the renderer (Renderer::reserveVoxelModels); 0 words: there is none
        std::vector<Item> items;
        std::future<std::vector<std::shared_ptr<TreeFall>>> seeking;
        std::vector<PackedModel> models; // on their way to the GPU
        MaterialId leaf = AIR;
        float since = 0.0f;       // s since the world was told
        u32 version = 0;          // of the storm damage that shows the present phase
    };
    struct Chip { // leaves and splinters
        dvec3 pos{0.0};
        vec3 vel{0.0f}, axis{0.0f, 1.0f, 0.0f};
        float spin = 0.0f, turn = 0.0f, life = 0.0f, top = 1.5f; // top: m/s it sinks at
        u32 model = 0;
        size_t act = 0;
    };
    struct Noise { // on its way to the ear
        double when = 0.0;
        std::string event;
        dvec3 at{0.0};
        float gain = 1.0f, pitch = 1.0f;
    };

    TreeFallParams params;
    std::array<Act, 4> acts;
    float wait = 8.0f;           // s until the next one of a gale
    bool forced = false;         // by command, also in scripts
    std::optional<float> hold;   // s at which act 0 stands still, for pictures
    std::shared_ptr<const std::vector<StormBlow::Knot>> laneAsked; // the lane as it was looked through last
    float pending = 0.0f;        // HP it does to the player in the next step
    std::vector<Chip> chips;
    std::vector<Noise> noises;
    double clock = 0.0;
    Rng rng{0x7F3E5};
    int count = 0;

    bool busy() const { return acts[0].phase != Phase::Idle; }
    bool settled() const {
        for (size_t i = 1; i < acts.size(); ++i) if (acts[i].phase != Phase::Idle) return false;
        const Act& a = acts[0];
        return a.phase == Phase::Idle || (a.phase == Phase::Falling && hold && a.items[0].t >= *hold);
    }
    bool chipsOf(size_t act) const { return std::any_of(chips.begin(), chips.end(), [&](const Chip& c) { return c.act == act; }); }
};

} // namespace game
