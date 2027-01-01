#pragma once
// Surf (D-R33): swell from the open sea runs up to reefs and beaches, bends towards the shallows, breaks where it gets too
// shallow and spends itself on the reef flat. The CPU reads the sea floor around the observer and solves when a crest
// arrives at each place and how much of the wave is left there; shaders/surf.glsl moves the crests and draws the foam.
#include "core/Types.hpp"

#include <functional>
#include <future>
#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <vector>

namespace vox {

class Surf {
public:
    static constexpr int SIZE = 256;     // cells along an edge; must match surf.glsl
    static constexpr float CELL = 8.0f;  // m
    static constexpr int WIDE = 128;     // points of the look around for the open sea
    static constexpr float WIDE_CELL = 256.0f; // m
    static constexpr int VIEW = 17;      // points of the map that look for the open sea
    static constexpr int WORDS = 2 * SIZE * SIZE;

    struct Params {
        float strength = 1.0f;       // 0 = off
        float swell = 1.5f;          // m: height of the swell of the open sea on a calm day
        float wind = 0.09f;          // m more per m/s of wind
        float period = 8.5f;         // s between two crests
        float deep = 10.0f;          // m: from here on the floor shapes the waves
        vec2 breaks{0.75f, 0.4f};    // height / depth: where a wave breaks, where it stops breaking
        float decay = 0.13f;         // how fast a breaking wave loses its height (per depth)
        float setup = 0.35f;         // a storm piles up the water on the reef: m per m of swell more than on a calm day
        float foam = 45.0f;          // m the foam lasts behind the breakers
        float walls = 0.9f;          // 0..1: how hard waves burst on masonry and cliffs in the sea (0 = they only end there)
        vec2 cliffs{0.45f, 0.9f};    // slope of the shore: from here on waves burst on it, from here on as on a wall
        float splash = 5.0f;         // height of the water thrown up there, per m of the wave
        vec2 from{-0.8f, -0.6f};     // where the swell runs to (x, z)
        void load(const nlohmann::json& j);
    } params;

    // Depth of the sea floor below the sea level (m, land < 0): n x n points from a world corner (m).
    using DepthFn = std::function<void(float* out, dvec2 corner, int n, float spacing)>;
    // What rises out of the sea between a point and the next one in +x (1) and in +z (2), points as for the depth.
    enum : u8 { WALL_X = 1, WALL_Z = 2 };
    using WallFn = std::function<void(u8* out, dvec2 corner, int n, float spacing)>;
    using SubmitFn = std::function<void(std::function<void()>)>;

    struct Map {
        dvec2 corner{0.0};     // world m of cell (0, 0)
        double start = 0.0;    // s: added to the arrival times
        float swell = 0.0f;    // m
        float highest = 0.0f;  // m: highest wave (0 = no surf here)
        float burst = 0.0f;    // m: highest wave that hits a wall or a cliff
        // Per cell: arrival time of a crest (float bits, s; the lowest four: how hard it hits a wall or a cliff here), then its height (8 bits, 0..5 m), how hard it breaks (8 bits),
        // foam left behind by the breakers (8 bits), depth (8 bits, 0..12.75 m).
        std::vector<u32> words;
    };

    void update(dvec2 observer, float windSpeed, const DepthFn& depth, const WallFn& walls, const SubmitFn& submit);
    void refresh() { again_ = true; } // the water stands at another height: read the depth again, meanwhile the old waves stay
    void reset(); // new terrain; waits for a running job
    bool settled() const { return settled_ && !pending_.valid(); }
    // Water in the air from breakers and from crests that hit walls and cliffs, at a place (world m) `over` m above the sea
    // (D-R39): 0..1. time: the clock of the crests. Near enough to shaders/surfspray.glsl; where a crest comes early or late
    // along the reef it ignores.
    float sprayAt(dvec2 at, float over, double time) const;
    const std::shared_ptr<const Map>& map() const { return map_; } // null without surf around

private:
    struct Floor { // read once per place
        dvec2 corner{0.0};
        bool sea = false;
        std::vector<float> depth, open; // open: 0..1 share of the open sea (VIEW x VIEW over the map)
        std::vector<u8> walls;          // WALL_X | WALL_Z per cell
    };
    static std::shared_ptr<const Floor> read(dvec2 observer, const DepthFn& depth, const WallFn& walls);
    static std::shared_ptr<const Map> run(const Floor& f, float swell, const Params& p);

    struct Result {
        std::shared_ptr<const Floor> floor;
        std::shared_ptr<const Map> map;
        float swell;
    };
    std::shared_ptr<const Floor> floor_;
    std::shared_ptr<const Map> map_;
    std::future<Result> pending_;
    float swell_ = -1.0f;
    bool settled_ = false;
    bool again_ = false;
};

} // namespace vox
