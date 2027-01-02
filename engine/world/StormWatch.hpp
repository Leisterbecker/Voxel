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
    std::vector<float> grow{14.0f, 22.0f, 32.0f, 44.0f, 58.0f, 74.0f}; // days until each stage of the new forest (D-W62)
    float clearDays = 90.0f;        // then the old trees stand again
    vec2 wrack{0.5f, 1.3f};         // m above the sea: so high the waves of a storm carry wood (weakest, strongest)
    int most = 20;                  // blows remembered

    // Lane of a tornado (D-W60)
    float lane = 1.0f;              // 0 = tornadoes leave the forest alone
    vec2 laneWind{18.0f, 40.0f};    // m/s at the funnel's edge: the first trees fall .. nearly all
    float laneSeconds = 2.5f;       // real time between two looks at the world
    float laneSpare = 22.0f;        // m around the player

    void load(const nlohmann::json& j);
    int ageAfter(double days) const;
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
    void grown(int age); // the newest blow, by hand
    void strike(float force, const Now& now, int age, float voxelSize, const Guards& guards, bool sparing = false);
    // A tornado draws its lane through the forest (D-W60). Every frame while there is one, `speed` = 0 once it is gone.
    struct Funnel {
        dvec2 at{0.0};       // m
        float radius = 0.0f; // m, fastest wind
        float speed = 0.0f;  // m/s there, > 0: counterclockwise
    };
    bool whirl(float dt, const Funnel& f, const Now& now, float voxelSize, const Guards& guards);
    bool laneBegins() const { return laneSteps_ == 1; } // the last change was its first piece
    // A finished lane by hand: through `through` (m), on towards `dir` (radians, x/z), `length` m.
    void drawLane(dvec2 through, float dir, float length, float radius, const Now& now, float voxelSize, const Guards& guards);
    // Trees of a storm fall before the eyes of the player (D-W59, D-W61). False: the storm is forgotten.
    bool loosen(u32 storm, const std::vector<i64vec3>& trees, StormBlow::Phase phase);
    bool loosen(u32 storm, const i64vec3& tree, StormBlow::Phase phase) { return loosen(storm, std::vector<i64vec3>{tree}, phase); }
    void clear(); // the forest as if there had never been a storm

    std::shared_ptr<const StormDamage> state() const { return state_; }
    int storms() const { return static_cast<int>(storm_); }
    double skipped(double hours) const { return known_ && hours - last_ > 1.5 ? last_ : hours; } // since when time was skipped

private:
    void blow(float force, const Now& now, float voxelSize, const Guards& guards, bool sparing);
    void publish();
    void room(); // the oldest makes way for a new one
    void beginLane(const Now& now, float turns, float voxelSize, const Guards& guards);
    void endLane(); // the one under way is complete
    static void enclose(StormBlow& b);

    std::vector<StormBlow> blows_;
    std::vector<double> struck_; // game hours, one per blow
    std::shared_ptr<const StormDamage> state_;
    u32 version_ = 0, storm_ = 0;
    double last_ = 0.0, gale_ = -1e9; // game hours: last update, last gale
    bool known_ = false, fixed_ = false;
    float peak_ = 0.0f, since_ = 1e9f;
    static constexpr u32 LANES = 0x10000; // lanes are numbered apart from the gales
    u32 lanes_ = 0, lane_ = 0; // drawn so far; the one under way, 0 = none
    std::vector<StormBlow::Knot> knots_; // of the lane under way
    float shown_ = 0.0f;       // s since the world was told
    int laneSteps_ = 0;
    bool grown_ = false;       // there are knots it does not know
};

} // namespace vox
