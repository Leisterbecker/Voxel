#pragma once
// Fog that gathers in hollows (D-W24): cold air drains into valleys and fog fills them like a lake, each valley at its
// own height, ridges stay clear. For 4 x 4 km around the observer the map holds the altitude of the fog's surface:
// the local valley floor (lowest ground or water nearby) plus a depth that grows with the relief. In flat country the
// old layer on the observer's valley floor remains.
// Mist over wet ground (D-W32): bogs, shores and wet meadows get a shallow layer of their own, also in flat country and
// without fog in the region.
#include "core/Types.hpp"

#include <array>
#include <functional>
#include <future>
#include <vector>

namespace vox {

class ValleyFog {
public:
    static constexpr int SIZE = 64;           // cells of the map along an edge
    static constexpr float CELL = 64.0f;      // m
    static constexpr int FLOOR_RADIUS = 9;    // cells: how far the valley floor is looked for (~580 m)
    static constexpr int BLUR = 4;            // cells
    static constexpr int MARGIN = FLOOR_RADIUS + 2 * BLUR;
    static constexpr int HEIGHTS = SIZE + 2 * MARGIN;
    static constexpr float MIN_RELIEF = 15.0f, FULL_RELIEF = 50.0f; // m: from flat country to a valley
    static constexpr float FILL = 0.4f, MAX_DEPTH = 90.0f;          // share of the relief filled at full strength, m

    // Fills n x n surface heights (ground or water, m) from the world corner (m) with the given spacing (m).
    using HeightFn = std::function<void(float* out, dvec2 corner, int n, float spacing)>;
    // Wetness 0..1 (mist forms) and altitude (m) of the ground or water, n x n places like HeightFn.
    using WetFn = std::function<void(float* wet, float* ground, dvec2 corner, int n, float spacing)>;
    using SubmitFn = std::function<void(std::function<void()>)>; // runs a job in the background

    // Follows the observer (world xz, m); the ground is read in the background after some hundred meters of travel.
    void update(dvec2 observer, const HeightFn& heights, const WetFn& wet, const SubmitFn& submit);
    void reset(); // new terrain; waits for a running job (it reads the old one)
    // Nothing to load for the last observer (scripts wait for it).
    bool settled() const { return valid_ && !pending_.valid(); }

    // The surface of the fog for `flatTop` (m, altitude of the layer in flat country), `depth` (m above the valley
    // floor) and `strength` 0..1 (how far cold air has filled the valleys). False if the map has no effect.
    // `mist`: how far mist has risen over wet ground (0..1), `mistDepth` its height (m); `sink`: the region's own fog is
    // thinner than the mist by this many meters of its falloff, so its surface lies lower by them.
    bool surface(float flatTop, float depth, float strength, float mist = 0.0f, float mistDepth = 0.0f, float sink = 0.0f);
    float topAt(dvec2 xz, float flatTop) const; // m, after surface(); flatTop outside the map
    dvec2 corner() const { return corner_; }
    float base() const { return base_; }   // altitude (m) of packed value 0
    float unit() const { return unit_; }   // m per packed step
    const std::array<u32, SIZE * SIZE / 4>& packed() const { return packed_; }
    float floorAt(int i, int j) const { return map_.floor[i + j * SIZE]; }
    float reliefAt(int i, int j) const { return map_.relief[i + j * SIZE]; }
    float wetAt(dvec2 xz) const; // 0..1 (nearest cell), 0 outside the map
    float wetShare() const { return map_.wetShare; } // of the map

private:
    struct Map {
        dvec2 corner{0.0};
        std::vector<float> floor, relief; // SIZE x SIZE, m
        std::vector<float> wet, ground;   // SIZE x SIZE, 0..1 and m
        float wetShare = 0.0f;
        float maxRelief = 0.0f;
    };
    static Map read(dvec2 observer, const HeightFn& heights, const WetFn& wet);

    Map map_;
    std::future<Map> pending_;
    bool valid_ = false, active_ = false;
    dvec2 corner_{0.0};
    float base_ = 0.0f, unit_ = 1.0f;
    std::array<float, SIZE * SIZE> top_{};
    std::array<u32, SIZE * SIZE / 4> packed_{};
};

} // namespace vox
