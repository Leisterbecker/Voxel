#pragma once
// Storm damage (D-W58): trees that heavy storms have thrown or broken, and the wood the sea leaves on the beach. The state is a
// short list of blows (gusts of a storm); which trees a blow took is a pure function of the seed, the place and the list, so
// every chunk and level sees the same wreckage. An empty list: the world as it always was. Windthrow.cpp draws it.
#include "core/Types.hpp"

#include <algorithm>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace vox {

// Trees fall to the first blow that is strong enough for them, unless it spared them.
struct StormBlow {
    u32 storm = 0;             // number of the storm: each finds other trees weak
    dvec2 center{0.0};         // voxels
    float reach = 0.0f;        // voxels: full force up to half of it, none beyond
    float force = 0.0f;        // 0..1
    float angle = 0.0f;        // radians: the wind blows towards (cos, sin) in x/z
    // Nothing changes before the eyes of the player: no tree falls this near, or in the view as far as one sees.
    dvec2 eye{0.0};
    float spare = 0.0f, viewReach = 0.0f; // voxels
    vec2 view{0.0f};
    float viewCos = 2.0f;
    int age = 0;               // 0 fresh, 1 withered leaves, 2 bare, 3 .. OLDEST the wood rots and the forest grows back (D-W62)
    static constexpr int OLDEST = 8;
    float wrack = 0.0f;        // m above the sea: so high the waves carried driftwood; 0 = none
    // Where the player built or dug (cells of GUARD_CELL voxels): no tree falls on it.
    static constexpr i64 GUARD_CELL = 32;
    std::shared_ptr<const std::unordered_set<u64>> guards;
    std::shared_ptr<const std::unordered_set<u64>> built; // the same when it last grew: nothing comes up there (D-W62)
    // Trees spared by `eye` that fell all the same, before the eyes of the player (D-W59): on their way down, or lying.
    enum Phase : u8 { Spared, Falling, Fallen };
    std::shared_ptr<const std::unordered_map<u64, Phase>> loose;
    // The lane of a tornado (D-W60) instead of a gust that is the same everywhere: where its foot went, one knot every few metres,
    // only ever added to at the end. `center` and `reach` then enclose it, `force`, `angle` and `eye` do not count.
    struct Knot {
        dvec2 at{0.0};         // voxels
        float radius = 0.0f;   // voxels: fastest wind; nearly all falls within it, nothing beyond LANE times that
        float force = 0.0f;    // 0..1
        dvec2 eye{0.0};        // the player at that time: `spare` voxels around stay as they are
        bool operator==(const Knot&) const = default;
    };
    static constexpr float LANE = 2.2f;
    std::shared_ptr<const std::vector<Knot>> track;
    bool growing = false;      // the funnel is under way at its end: what lies ahead of it still stands (D-W61)
    float turns = 1.0f;        // > 0: counterclockwise seen from above
    struct Pull {
        float force = 0.0f, angle = 0.0f;
        bool spared = false;
    };
    Pull pullAt(dvec2 p) const;                        // force and direction of the wind there
    bool touches(dvec2 mid, double r) const;           // anything within r?
    bool sameNear(const StormBlow& o, dvec2 mid, double r) const; // the same trees fall within r

    static u64 looseKey(const i64vec3& tree) { return guardKey(tree.x, tree.z); }
    Phase looseAt(const i64vec3& tree) const {
        if (!loose) return Spared;
        const auto it = loose->find(looseKey(tree));
        return it == loose->end() ? Spared : it->second;
    }
    static u64 guardKey(i64 cx, i64 cz) { return static_cast<u64>(static_cast<u32>(cx)) << 32 | static_cast<u32>(cz); }

    float forceAt(dvec2 p) const {
        const float d = static_cast<float>(glm::length(p - center)) / std::max(reach, 1.0f);
        return force * std::clamp(2.0f - 2.0f * d, 0.0f, 1.0f);
    }
    bool spares(dvec2 p) const {
        const dvec2 d = p - eye;
        const double r = glm::length(d);
        return r < spare || (r < viewReach && glm::dot(vec2(d), view) > viewCos * static_cast<float>(r));
    }
};

struct StormDamage {
    u32 version = 0; // counts up with every change
    std::vector<StormBlow> blows; // oldest first
    int gale() const { // the newest blow of a gale, -1 = none
        for (int i = static_cast<int>(blows.size()) - 1; i >= 0; --i) if (!blows[static_cast<size_t>(i)].track) return i;
        return -1;
    }
    bool sameNear(const StormDamage& o, dvec2 mid, double r) const;
};

} // namespace vox
