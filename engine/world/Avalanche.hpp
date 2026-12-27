#pragma once
// Snow avalanches (D-W50). After heavy snowfall, in strong wind or a thaw a slab breaks loose now and then on a steep open
// mountainside near the observer. A job looks for the slope and follows it downhill; the front runs along that path like a
// body on a slope with friction (Voellmy), a cloud of powder over it. What it leaves behind (a scoured track, heaped snow at
// its foot) stays until new snow buries it. One at a time; everything visible is a function of its path and its age.
// Drawn by shaders/avalanche.glsl. Trees and buildings stay as they are.
#include "core/Hash.hpp"
#include "core/Types.hpp"

#include <nlohmann/json_fwd.hpp>

#include <array>
#include <functional>
#include <future>
#include <optional>
#include <vector>

namespace vox {

class Avalanche {
public:
    static constexpr int MAX_NODES = 32; // must match avalanche.glsl

    struct Params {
        float strength = 1.0f;          // 0 = none
        float perHour = 0.06f;          // per game hour at full danger where there is a slope for it
        vec2 slope{31.0f, 48.0f};       // degrees where a slab breaks; steeper ones never gather enough snow
        vec2 distance{150.0f, 2300.0f}; // m from the observer
        float minDrop = 90.0f;          // m in height
        vec2 width{16.0f, 42.0f};       // m: half the width of the track
        float friction = 0.23f, drag = 1700.0f; // Voellmy: dry friction, turbulent drag (m/s2)
        float crack = 4.5f;             // s between the crack and the slide
        float settle = 9.0f;            // s in which the powder thins out to a third
        float heap = 1.0f;              // m of snow where it comes to rest
        float buryHours = 60.0f;        // game hours until the track has vanished, faster under new snow
        float carry = 8.0f;             // m/s: how fast it carries a body along
        void load(const nlohmann::json& j);
    } params;

    struct Cell { // of the land around
        float height = 0.0f; // m
        float trees = 0.0f;  // m high woods
        bool water = false;
    };
    struct Terrain {
        std::function<void(dvec2 corner, int n, float spacing, Cell* out)> cells; // broad, any distance
        std::function<float(dvec2 xz)> exact;                                     // finished ground (m)
    };
    struct Node {
        dvec3 position{0.0}; // m, on the ground
        float half = 20.0f;  // m, half the width
        float along = 0.0f;  // m from the start
        float speed = 0.0f;  // m/s of the front
        float arrival = 0.0f; // s after the slide began
    };
    struct Path {
        std::vector<Node> nodes; // MAX_NODES at most, evenly spaced
        float drop = 0.0f, steepest = 0.0f;
        float length() const { return nodes.empty() ? 0.0f : nodes.back().along; }
        float duration() const { return nodes.empty() ? 0.0f : nodes.back().arrival; }
    };
    // Snow cover 0..1 at an altitude (m).
    using CoverFn = std::function<float(float altitude)>;
    // Looks for a slope around the observer; none: no value. Reads terrain: call it from a job.
    static std::optional<Path> find(const Params& p, const Terrain& terrain, dvec2 observer, const CoverFn& cover, u64 seed);

    struct Conditions {
        float cover = 0.0f, snowLine = 1e6f, snowLineWidth = 100.0f, snowLineCover = 0.0f; // as in the picture (m altitude)
        float snowfall = 0.0f;    // 0..1 rain or snow in the region: up there it is snow
        float wind = 0.0f;        // m/s
        float temperature = -5.0f; // °C at the observer
        bool simulated = false;   // the weather runs by itself: some may come
        CoverFn coverFn() const;
    };
    using SearchFn = std::function<std::future<std::optional<Path>>(dvec2 observer, CoverFn cover, u64 seed)>;
    void update(float dt, float gameHours, const Conditions& c, dvec3 observer, const SearchFn& search);
    // One near the observer now (console, pictures). `hold`: stays at that many seconds after the slide began.
    void request(std::optional<float> hold = {}) { requested_ = true, holdAt_ = hold; }
    void hold(float seconds) { holdAt_ = seconds; }
    void end();
    void reset(); // waits for a running search

    bool alive() const { return !path_.nodes.empty(); }
    bool searching() const { return pending_.valid(); }
    u32 count() const { return count_; }     // broken loose so far
    const Path& path() const { return path_; }
    float age() const { return age_; }       // s since the slab cracked
    float running() const { return age_ - params.crack; } // s since it began to slide
    float danger() const { return danger_; } // 0..1
    float marks() const { return marks_; }   // 0..1 how much of the track is still to be seen
    bool sliding() const { return alive() && running() > 0.0f && running() < path_.duration(); }
    dvec3 front() const;                     // m
    float frontSpeed() const;                // m/s, 0 when it has come to rest

    // What a body at a place (m) feels: carried along by the flowing snow.
    struct Grip {
        vec3 velocity{0.0f}; // m/s
        float force = 0.0f;  // 0..1
    };
    Grip gripAt(dvec3 at) const;
    // Will a place be hit by the one that has just broken loose? (Seconds left, < 0: no.)
    float reaches(dvec3 at) const;
    // Snow after it: `share` of what lay there, `heap` m on top (the shader adds lumps).
    struct Snow {
        float share = 1.0f, heap = 0.0f;
    };
    Snow snowAt(dvec2 xz) const;
    // Loudness of its roar 0..1 and where it comes from.
    float roar() const;

private:
    struct Near {
        int i = -1;
        float k = 0.0f, side = 0.0f, half = 1.0f, along = 0.0f, arrival = 0.0f, speed = 0.0f, ground = 0.0f;
        vec2 dir{1.0f, 0.0f};
    };
    Near nearest(dvec2 xz) const;
    void start(Path p);

    Path path_;
    float age_ = 0.0f, marks_ = 0.0f, danger_ = 0.0f, fresh_ = 0.0f;
    std::optional<float> holdAt_;
    float pause_ = 0.0f; // game hours without a new one
    bool requested_ = false;
    u32 count_ = 0;
    std::future<std::optional<Path>> pending_;
    Rng rng_{0xA7A1ull};
};

} // namespace vox
