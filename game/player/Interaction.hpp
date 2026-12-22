#pragma once
// Usable objects (D-P3): the general interface for everything the player can use with the interact key – portal
// shrines first, later doors, chests, NPCs. Two sources:
//   * ECS entities with a `Usable` component (creatures, NPCs, props): position from Transform, box around it.
//   * Providers for objects without an entity (shrines placed by the generator, voxel doors): a function that lists
//     the candidates near the eye each frame.
// Every frame the system picks the target the player looks at (the nearest box the view ray hits, else the nearest
// one in a narrow cone), checks that no wall is in between, highlights it and shows the prompt ("[E] Truhe öffnen").
// The interact key (assets/input.json) calls its action.
#include "core/Types.hpp"

#include <entt/entt.hpp>

#include <functional>
#include <string>
#include <vector>

namespace vox {
class World;
}

namespace game::player {

using namespace vox;

// What an action gets: the registry, the player and a way to show a short message.
struct UseContext {
    entt::registry& registry;
    entt::entity player = entt::null;
    dvec3 eye{0};          // level-0 voxels
    float voxelSize = 0.1f;
    std::function<void(const std::string&)> notify;
};

// ECS component: this entity can be used. The box is centered at Transform::position + center.
struct Usable {
    std::string label;          // what it is, e.g. "Truhe" (UI, German)
    std::string verb = "benutzen"; // what using it does, e.g. "öffnen" -> prompt "[E] Truhe öffnen"
    float reach = 3.0f;         // m, from the eye to the nearest point of the box
    vec3 center{0.0f};          // m, box center relative to the entity position
    vec3 halfExtent{0.3f};      // m
    bool enabled = true;
    std::function<void(entt::entity self, UseContext&)> onUse;
};

// A candidate (from an entity or a provider).
struct InteractTarget {
    std::string label, verb;
    dvec3 boxMin{0}, boxMax{0}; // level-0 voxels
    double reach = 30.0;        // level-0 voxels
    entt::entity entity = entt::null; // set for ECS targets
    u64 key = 0;                // stable id for provider targets (e.g. shrine id), for highlight continuity
    std::function<void(UseContext&)> use;
};

// Lists the candidates of one source near the eye (level-0 voxels, `radius` level-0 voxels).
using UsableProvider = std::function<void(dvec3 eye, double radius, std::vector<InteractTarget>& out)>;

class InteractionSystem {
public:
    void addProvider(const std::string& name, UsableProvider provider);
    void removeProvider(const std::string& name);

    // Picks the target for this frame. `forward` = view direction (unit).
    void update(entt::registry& registry, const World& world, dvec3 eye, vec3 forward, float voxelSize);
    const InteractTarget* target() const { return target_ >= 0 ? &candidates_[target_] : nullptr; }
    const std::vector<InteractTarget>& candidates() const { return candidates_; } // in reach, with line of sight
    // Uses the current target; false if there is none.
    bool use(UseContext& ctx);

    // Short message at the bottom of the screen (also logged).
    void notify(const std::string& text, float seconds = 3.0f);
    // Highlight + prompt + messages (ImGui, background draw list). `keyName` = the interact key for the prompt.
    struct View {
        dvec3 eye{0};
        vec3 forward{0}, right{0}, up{0};
        float fovDeg = 75.0f;
    };
    void draw(const View& view, const std::string& keyName, float dt);

    float coneDeg = 9.0f; // looking roughly at a small object is enough

private:
    struct Provider {
        std::string name;
        UsableProvider fn;
    };
    std::vector<Provider> providers_;
    std::vector<InteractTarget> candidates_;
    int target_ = -1;
    struct Message {
        std::string text;
        float left;
    };
    std::vector<Message> messages_;
    float highlight_ = 0.0f; // fade-in of the highlight
    entt::entity lastEntity_ = entt::null;
    u64 lastKey_ = 0;
};

} // namespace game::player
