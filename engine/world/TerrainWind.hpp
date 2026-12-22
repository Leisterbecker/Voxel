#pragma once
// Wind and terrain (D-W34): the weather gives one mean wind for the region, the ground bends it. Ridges and summits
// speed it up, the lee of a slope lies still, valleys turn it along their axis and narrow ones squeeze it. The result is
// a small grid of local mean winds around the observer; WindField::at (CPU) and windAt (shaders/weather.glsl) read it the
// same way, so grass, trees, snow and sound agree. Flat land keeps the region's wind.
#include "core/Types.hpp"

#include <nlohmann/json_fwd.hpp>

#include <array>
#include <functional>
#include <future>
#include <vector>

namespace vox {

class TerrainWind {
public:
    static constexpr int SIZE = 12;       // grid points of the local wind along an edge
    static constexpr float CELL = 40.0f;  // m
    static constexpr int REACH = 20;      // cells the wind looks up- and downstream
    static constexpr int TRAVEL = 5;      // cells the observer may move before the ground is read again
    static constexpr int GROUND = SIZE + 2 * (REACH + TRAVEL + 1);

    struct Params {
        float strength = 1.0f;          // 0 = off (the region's wind everywhere), 1 = full
        float ridge = 3.0f;             // speed-up per steepness of a ridge (height over half width)
        float ridgeMax = 1.0f;          // at most this much faster
        float hollow = 1.2f;            // slow-down in hollows, same measure
        float shelter = 0.75f;          // share of the wind missing deep in the lee
        vec2 shelterSlope{0.1f, 0.45f}; // slope of the skyline upwind: first effect, full lee
        float channel = 0.85f;          // share of the wind across a valley that is lost
        vec2 channelDepth{0.06f, 0.3f}; // steepness of the valley sides: first effect, full
        float narrow = 0.6f;            // speed-up along a narrow, deep valley
        void load(const nlohmann::json& j);
    } params;

    using HeightFn = std::function<void(float* out, dvec2 corner, int n, float spacing)>; // coarse ground (m)
    using SubmitFn = std::function<void(std::function<void()>)>;

    // Follows the observer (world xz, m); reads the ground in the background.
    void update(dvec2 observer, const HeightFn& heights, const SubmitFn& submit);
    void reset(); // new terrain; waits for a running job (it reads the old one)
    bool settled() const { return params.strength <= 0.0f || (valid_ && !pending_.valid()); }
    // Fills the grid for the region's mean wind (m/s, xz).
    void respond(vec2 region);

    // Local mean wind (m/s, xz) at a world position (m); the region's wind outside the grid.
    vec2 at(dvec2 xz, vec2 region) const;

    bool active() const { return active_; }
    dvec2 corner() const { return corner_; }                                   // world xz (m) of point (0, 0)
    const std::array<u32, SIZE * SIZE>& packed() const { return packed_; } // two half floats per point

private:
    struct Ground {
        dvec2 corner{0.0};
        std::vector<float> h;
    };
    float height(vec2 cell) const; // bilinear, in cells of the ground map
    vec2 pointWind(vec2 cell, vec2 dir) const; // for a region wind of 1 m/s

    Ground ground_;
    std::future<Ground> pending_;
    bool valid_ = false, active_ = false;
    dvec2 observer_{0.0}, corner_{0.0};
    std::array<vec2, SIZE * SIZE> wind_{};
    std::array<u32, SIZE * SIZE> packed_{};
};

} // namespace vox
