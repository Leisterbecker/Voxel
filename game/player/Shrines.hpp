#pragma once
// Portal shrines, player side (D-P5, docs/ideas/portalschreine.md): the network of known shrines and its state
// (awakened, stones in the sockets), which connections are open, and the loose portal stones lying in the world.
// Placement is not done here: worldgen/caves/underwater deliver shrines and stone find spots through a
// `ShrineSource`; until then `shrine test` registers placeholder shrines. Pure logic, no renderer, no Game.
//
// Rules (spec):
//   * A stone belongs to one target shrine; its inventory tag is the shrine's name (names are unique).
//   * Every shrine has a fixed link (`link`) and 1–3 sockets for stones.
//   * A connection is open when the target was reached on foot once ("awakened"); the primal pair (start <-> north)
//     is open at once. Open connections carry both ways: a stone for B in A's socket opens A <-> B.
//   * No costs, no cooldown.
#include "Inventory.hpp"
#include "core/Types.hpp"

#include <functional>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace game::player {

using namespace vox;

// One shrine as the world places it. Positions in level-0 voxels.
struct ShrineSite {
    u64 id = 0;              // stable (from the seed)
    std::string name;        // unique; also the tag of the portal stones that lead here
    dvec3 pos{0};            // center of the base, on the ground
    float yaw = 0.0f;        // the side travellers step out to (radians, 0 = -z, like Transform::yaw)
    dvec3 exit{0};           // feet position of arriving travellers, kept free by the placement
    int sockets = 2;         // 1–3
    std::vector<dvec3> socketPos; // where the stones rest in shrines drawn by the world (one per socket)
    std::string link;        // name of the fixed connection ("" = none)
    bool primal = false;     // the fixed link works without visiting the target (start <-> north)
    bool reachable = true;   // false: under water/behind something that needs a later skill (shown, not awakened)
    std::string model = "shrine"; // items.json model drawn as a placeholder; "" = the world draws the shrine itself
};

// A portal stone lying in the world (ruin, cave, boulder …). Picked-up stones stay gone (by id).
struct StoneSite {
    u64 id = 0;
    dvec3 pos{0};            // level-0 voxels, on the ground
    std::string target;      // shrine name
};

// Where shrines come from. All functions may be empty.
struct ShrineSource {
    std::function<void(dvec3 center, double radius, std::vector<ShrineSite>& out)> near;
    std::function<std::optional<ShrineSite>(const std::string& name)> byName; // far shrines (stone compass, travel)
    std::function<void(dvec3 center, double radius, std::vector<StoneSite>& out)> stones;
};

// A journey through a portal, for everyone who reacts to it (rendering: warp, sound, weather at the target,
// creatures: companions travel along). Positions in level-0 voxels; `toPos` is the exit point.
struct PortalTravel {
    std::string from, to;
    dvec3 fromPos{0}, toPos{0};
};

enum class LinkState { Open, NoStone, NotVisited };
const char* linkStateName(LinkState s); // "offen", "Stein fehlt", "nicht besucht" (UI)

class ShrineNetwork {
public:
    struct Shrine {
        ShrineSite site;
        bool awakened = false;
        bool placeholder = false; // added by `shrine test`
        Inventory sockets;        // one slot per socket, stack of 1
    };
    struct Destination {
        std::string name;
        LinkState state = LinkState::NotVisited;
        std::string via; // "feste Verbindung", "Stein hier", "Stein dort"
    };

    void addSource(const std::string& name, ShrineSource source);
    void removeSource(const std::string& name);

    // Known shrine with this name; asks the sources (byName) if it is not known yet.
    Shrine* find(const std::string& name);
    const Shrine* known(const std::string& name) const;
    // Registers a shrine (keeps the state of an already known one with this name).
    Shrine& add(const ShrineSite& site, bool placeholder = false);
    void removePlaceholders();
    const std::vector<Shrine>& shrines() const { return shrines_; }
    std::vector<Shrine>& shrines() { return shrines_; }

    // Per frame: asks the sources around the player (every few seconds) and awakens shrines the player reaches on
    // foot. Returns the names of shrines awakened in this call.
    std::vector<std::string> update(dvec3 feet, bool onFoot, float dt, double voxelSize);
    bool awaken(const std::string& name); // true if it was asleep

    // Where one can travel from `from`, with the state of each connection (no duplicates; awakened shrines without a
    // connection are listed as "Stein fehlt").
    std::vector<Destination> destinations(const std::string& from);
    bool canTravel(const std::string& from, const std::string& to);

    // Sockets: insert one stone from `inv` (tag = target), take one back. False if not possible (message in `why`).
    bool insertStone(const std::string& shrine, Inventory& inv, const ItemLibrary& items, const std::string& target,
                     std::string& why);
    bool takeStone(const std::string& shrine, int socket, Inventory& inv, const ItemLibrary& items, std::string& why);

    // Loose stones near a point that are still lying there; `pickUp` marks one as taken.
    std::vector<StoneSite> stonesNear(dvec3 center, double radius) const;
    void addLooseStone(const StoneSite& s) { looseStones_.push_back(s); } // placeholders (shrine test)
    void pickUp(u64 stoneId) { taken_.insert(stoneId); }

    // Compass of a stone: direction (unit, xz) and distance (m) from `from` to its shrine; nullopt if unknown.
    struct Bearing {
        dvec3 dir{0};
        double meters = 0.0;
        std::string compass; // "N", "NO", … (−z = north)
    };
    std::optional<Bearing> bearing(const std::string& target, dvec3 from, double voxelSize);

    // Journeys: listeners are called when the traveller is moved (after the fade-out, before the target is loaded).
    void onTravel(std::function<void(const PortalTravel&)> fn) { travelListeners_.push_back(std::move(fn)); }
    void notifyTravel(const PortalTravel& t) const {
        for (const auto& fn : travelListeners_) fn(t);
    }

    float awakenRadius = 6.0f;  // m from the shrine center, on foot
    float queryRadius = 300.0f; // m, sources are asked for shrines in this radius
    float queryInterval = 2.0f; // s

    static constexpr const char* STONE_ITEM = "portal_stone";

private:
    struct Source {
        std::string name;
        ShrineSource src;
    };
    std::vector<Source> sources_;
    std::vector<Shrine> shrines_;
    std::vector<StoneSite> looseStones_;
    std::unordered_set<u64> taken_;
    std::vector<std::function<void(const PortalTravel&)>> travelListeners_;
    float queryTimer_ = 0.0f;
    dvec3 lastQuery_{1e300};
};

} // namespace game::player
