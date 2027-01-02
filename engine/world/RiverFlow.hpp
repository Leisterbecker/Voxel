#pragma once
// The current of the rivers around the observer (D-W52) as a small map, for the look of the water (shaders/riverflow.glsl).
// WorldGenerator::currentAt says what flows where; a job fills the map when the observer has moved on or the water has risen.
#include "core/Types.hpp"

#include <functional>
#include <future>
#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <vector>

namespace vox {

class RiverFlow {
public:
    static constexpr int SIZE = 128;    // cells along an edge; must match riverflow.glsl
    static constexpr float CELL = 1.5f; // m
    static constexpr float MOST = 8.0f; // m/s at the ends of the packed range; must match riverflow.glsl

    struct Params {
        float look = 1.0f;   // how clearly the surface shows the current (0 = off)
        float pull = 1.0f;   // share of it that takes a swimmer along (0 = off)
        float drift = 1.0f;  // how much floats by (0 = nothing)
        vec2 stand{0.8f, 1.9f}; // depth (m) times speed (m/s): begins to push somebody who stands in it, sweeps them away
        void load(const nlohmann::json& j);
    } params;

    using CurrentFn = std::function<vec2(double x, double z)>; // world m -> m/s
    using SubmitFn = std::function<void(std::function<void()>)>;
    struct Map {
        dvec2 corner{0.0};      // world m of the middle of cell (0, 0)
        float stage = 0.0f, strongest = 0.0f; // m/s
        double depth = OPEN; // height it was made for, in a cave (D-H40)
        std::vector<u32> cells; // x and z as signed 16 bits of MOST
    };
    static constexpr double OPEN = 1e30;
    // `depth`: height (m) of an observer in a cave, whose water `current` then describes; OPEN under the sky.
    void update(dvec2 observer, float stage, const CurrentFn& current, const SubmitFn& submit, double depth = OPEN);
    void reset(); // new terrain; waits for a running job
    bool settled() const { return map_ && !pending_.valid(); }
    const std::shared_ptr<const Map>& map() const { return map_; }

    // Share of a current that moves a body: afloat all of it, on its feet only what is deep and fast enough.
    float grip(float depth, float speed, bool afloat) const;

private:
    std::shared_ptr<const Map> map_;
    std::future<std::shared_ptr<const Map>> pending_;
};

} // namespace vox
