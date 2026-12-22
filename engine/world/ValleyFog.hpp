#pragma once
// Fog that gathers in hollows (D-W24): cold air drains into valleys and fog fills them like a lake, each valley at its
// own height, ridges stay clear. For 4 x 4 km around the observer the map holds the altitude of the fog's surface:
// the local valley floor (lowest ground or water nearby) plus a depth that grows with the relief. In flat country the
// old layer on the observer's valley floor remains.
#include "core/Types.hpp"

#include <array>
#include <functional>
#include <future>
#include <vector>

namespace vox {

// Altitude of the fog's surface around the observer, as the shader reads it (atmosphere.glsl fogTopAt).
struct FogSurface {
    static constexpr int SIZE = 64; // cells along an edge
    dvec2 corner{0.0};              // world xz (m) of cell (0, 0)
    float cell = 64.0f;             // m
    float base = 0.0f, unit = 1.0f; // altitude (m) of packed value 0, m per step
    std::array<u32, SIZE * SIZE / 4> packed{};
    void pack(const std::array<float, SIZE * SIZE>& top);
};

class ValleyFog {
public:
    static constexpr int SIZE = FogSurface::SIZE; // cells of the map along an edge
    static constexpr float CELL = 64.0f;      // m
    static constexpr int FLOOR_RADIUS = 9;    // cells: how far the valley floor is looked for (~580 m)
    static constexpr int BLUR = 4;            // cells
    static constexpr int MARGIN = FLOOR_RADIUS + 2 * BLUR;
    static constexpr int HEIGHTS = SIZE + 2 * MARGIN;
    static constexpr float MIN_RELIEF = 15.0f, FULL_RELIEF = 50.0f; // m: from flat country to a valley
    static constexpr float FILL = 0.4f, MAX_DEPTH = 90.0f;          // share of the relief filled at full strength, m

    // Fills n x n surface heights (ground or water, m) from the world corner (m) with the given spacing (m).
    using HeightFn = std::function<void(float* out, dvec2 corner, int n, float spacing)>;
    using SubmitFn = std::function<void(std::function<void()>)>; // runs a job in the background

    // Follows the observer (world xz, m); the ground is read in the background after some hundred meters of travel.
    void update(dvec2 observer, const HeightFn& heights, const SubmitFn& submit);
    void reset(); // new terrain; waits for a running job (it reads the old one)
    // Nothing to load for the last observer (scripts wait for it).
    bool settled() const { return valid_ && !pending_.valid(); }

    // The surface of the fog for `flatTop` (m, altitude of the layer in flat country), `depth` (m above the valley
    // floor) and `strength` 0..1 (how far cold air has filled the valleys). False if the map has no effect.
    bool surface(float flatTop, float depth, float strength);
    float topAt(dvec2 xz, float flatTop) const; // m, after surface(); flatTop outside the map
    const FogSurface& map() const { return surface_; }
    float floorAt(int i, int j) const { return map_.floor[i + j * SIZE]; }
    float reliefAt(int i, int j) const { return map_.relief[i + j * SIZE]; }

private:
    struct Map {
        dvec2 corner{0.0};
        std::vector<float> floor, relief; // SIZE x SIZE, m
        float maxRelief = 0.0f;
    };
    static Map read(dvec2 observer, const HeightFn& heights);

    Map map_;
    std::future<Map> pending_;
    bool valid_ = false, active_ = false;
    std::array<float, SIZE * SIZE> top_{};
    FogSurface surface_;
};

} // namespace vox
