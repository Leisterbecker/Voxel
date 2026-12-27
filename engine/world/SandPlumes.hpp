#pragma once
// Banners of sand on the crests of dunes (D-G52): in strong wind the sand that runs up the windward side shoots over the
// sharp edge and hangs as a thin, streaky veil over the lee. The CPU reads the dunes around the observer, finds the crests
// for the wind of the moment and carries their sand downwind into a map; shaders/sandplume.glsl integrates it along
// the view ray.
#include "core/Types.hpp"

#include <functional>
#include <future>
#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <vector>

namespace vox {

class SandPlumes {
public:
    static constexpr int SIZE = 256;       // cells along an edge; must match sandplume.glsl
    static constexpr float CELL = 4.0f;    // m
    static constexpr int BLOCK = 8;        // cells per block of the coarse map
    static constexpr int BLOCKS = SIZE / BLOCK;
    static constexpr int MARGIN = 18;      // cells around the map: crests whose sand blows into it
    static constexpr int WORDS = SIZE * SIZE + BLOCKS * BLOCKS;

    struct Params {
        float strength = 1.0f;     // 0 = off
        vec2 wind{4.2f, 9.5f};    // m/s at the ground: first wisps, full banners
        float length = 26.0f;      // m: the veil thins to a third
        float density = 0.55f;     // extinction 1/m in the middle of a full banner at the edge
        float range = 460.0f;      // m from the camera
        vec2 drop{0.12f, 0.45f};   // slope behind the edge: begins to count as a crest, full
        void load(const nlohmann::json& j);
    } params;

    using HeightFn = std::function<void(float* out, dvec2 corner, int n, float spacing)>; // finished ground (m)
    using SandFn = std::function<float(double x, double z)>;                              // 0..1 loose dunes (world m)
    using SubmitFn = std::function<void(std::function<void()>)>;

    struct Map {
        dvec2 corner{0.0};      // world m of cell (0, 0)
        float base = 0.0f;      // m: height 0 of the packed values
        vec2 dir{1.0f, 0.0f};   // where the wind blows to
        float strongest = 0.0f; // 0 = no crest here
        float lowest = 0.0f, highest = 0.0f; // m above `base`: the veils
        // Per cell: height of the veil above `base` (16 bits, 5 cm), density (8 bits), way from its crest (8 bits, 0.25 m).
        // Then per block: lowest and highest veil (16 bits each), 0xFFFF in the lower half = none.
        std::vector<u32> words;
    };

    // Follows the observer (world m) and the wind (m/s, towards); `shift`: how far the dunes have wandered (m).
    void update(dvec2 observer, vec2 wind, float shift, const HeightFn& heights, const SandFn& sand, const SubmitFn& submit);
    void reset(); // new terrain; waits for a running job
    bool settled() const { return ground_ && !pending_.valid(); }
    // Null without dunes around.
    const std::shared_ptr<const Map>& map() const { return map_; }
    float amount() const { return map_ ? amount_ : 0.0f; } // 0..1 in the wind of the moment

private:
    struct Ground { // read once per place
        dvec2 corner{0.0};
        float shift = 0.0f;
        bool dunes = false;
        std::vector<float> height, sand;
    };
    static std::shared_ptr<const Ground> read(dvec2 observer, float shift, const HeightFn& heights, const SandFn& sand);
    static std::shared_ptr<const Map> blow(const Ground& g, vec2 dir, const Params& p);

    struct Result {
        std::shared_ptr<const Ground> ground;
        std::shared_ptr<const Map> map;
    };
    std::shared_ptr<const Ground> ground_;
    std::shared_ptr<const Map> map_;
    std::future<Result> pending_;
    float amount_ = 0.0f;
};

} // namespace vox
