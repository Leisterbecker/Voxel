#pragma once
// Decides when a storm throws trees (D-W58): watches the gusts, turns heavy ones into blows (Windthrow.hpp), lets the leaves of
// the fallen wither and clears everything away after a year. The world itself is changed by the caller.
#include "world/Windthrow.hpp"

#include <nlohmann/json_fwd.hpp>
#include <functional>

namespace vox {

struct StormWatchParams {
    float strength = 1.0f;          // 0 = storms leave no trace
    vec2 gust{26.0f, 56.0f};        // m/s in the gusts: the first tree falls .. full force
    float pauseHours = 14.0f;       // so long calm: the next one is another storm
    float step = 0.05f;             // a storm that grows by this strikes again
    float everySeconds = 15.0f, again = 50.0f; // real time between two blows; again at the same force: what was spared before
    float spare = 45.0f, viewReach = 170.0f, viewAngle = 65.0f; // m, m, degrees: nothing changes before the eyes
    float reach = 90000.0f;         // m: a storm is this wide
    vec2 wither{3.0f, 12.0f};       // days until the leaves are brown, until they are gone
    float clearDays = 40.0f;        // then the forest has recovered
    vec2 wrack{0.5f, 1.3f};         // m above the sea: so high the waves of a storm carry wood (weakest, strongest)
    int most = 20;                  // blows remembered

    void load(const nlohmann::json& j);
    float force(float gust) const; // 0..1
};

class StormWatch {
public:
    StormWatchParams params;

    struct Now {
        double hours = 0.0;        // game time
        float gust = 0.0f;         // m/s in the gusts here
        float windDir = 0.0f;      // degrees, as AtmosphereState
        float seaRise = 0.0f;      // m, storm surge
        dvec2 at{0.0};             // m, the player
        vec2 view{0.0f, -1.0f};    // where the player looks (x, z)
        float slept = 0.0f;        // strongest gust of the hours that were skipped, if any
    };
    // True: `state()` has changed. `guards`: asked for only when there is a blow.
    using Guards = std::function<std::shared_ptr<const std::unordered_set<u64>>()>;
    bool update(float dt, const Now& now, float voxelSize, const Guards& guards);
    // One blow by hand: `force` 0..1; age 0..2 as in StormBlow; spares nobody.
    void strike(float force, const Now& now, int age, float voxelSize, const Guards& guards, bool sparing = false);
    // A tree the newest blow spared falls after all (D-W59). False: its storm is forgotten.
    bool loosen(u32 storm, const i64vec3& tree, StormBlow::Phase phase);
    void clear(); // the forest as if there had never been a storm

    std::shared_ptr<const StormDamage> state() const { return state_; }
    int storms() const { return static_cast<int>(storm_); }
    double skipped(double hours) const { return known_ && hours - last_ > 1.5 ? last_ : hours; } // since when time was skipped

private:
    void blow(float force, const Now& now, float voxelSize, const Guards& guards, bool sparing);
    void publish();

    std::vector<StormBlow> blows_;
    std::vector<double> struck_; // game hours, one per blow
    std::shared_ptr<const StormDamage> state_;
    u32 version_ = 0, storm_ = 0;
    double last_ = 0.0, gale_ = -1e9; // game hours: last update, last gale
    bool known_ = false, fixed_ = false;
    float peak_ = 0.0f, since_ = 1e9f;
};

} // namespace vox
