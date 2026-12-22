#pragma once
// Clouds that belong to single mountains (D-W31), nearer and smaller than the cloud layer: banner clouds stream from
// steep summits into the lee when moist air blows over them, bands of cloud cling to the flanks after rain and on damp,
// calm days. The CPU knows the terrain around the observer (a coarse height map and the summits), the shader
// (mountainclouds.glsl) marches the clouds in front of the scene.
#include "core/Types.hpp"
#include "world/Atmosphere.hpp"

#include <nlohmann/json_fwd.hpp>

#include <array>
#include <functional>
#include <future>
#include <vector>

namespace vox {

class MountainClouds {
public:
    static constexpr int SIZE = 48;         // cells of the height map along an edge
    static constexpr float CELL = 80.0f;    // m (3.8 km: beyond the visible terrain)
    static constexpr int MARGIN = 8;        // cells around it, for the prominence of summits near the rim
    static constexpr int HEIGHTS = SIZE + 2 * MARGIN;
    static constexpr int PEAKS = 6;

    struct Params {
        float banners = 1.0f, bands = 1.0f;   // strength, 0 = off
        float bannerLength = 550.0f;          // m
        vec2 bannerWind{3.0f, 7.0f};          // m/s (region): first wisp, full banner
        vec2 bandHumidity{0.62f, 0.88f};      // 0..1
        vec2 bandWind{13.0f, 6.0f};           // m/s: blown away, undisturbed
        vec2 prominence{110.0f, 260.0f};      // m of a summit above its surroundings (~600 m)
        vec2 relief{180.0f, 450.0f};          // m between valley and summits for bands
        void load(const nlohmann::json& j);
    } params;

    struct Peak {
        dvec2 xz{0.0};         // world m
        float y = 0.0f;        // m
        float strength = 0.0f; // 0..1 by prominence
    };

    using HeightFn = std::function<void(float* out, dvec2 corner, int n, float spacing)>; // coarse ground (m)
    using PointFn = std::function<float(double x, double z)>;                             // exact ground (m)
    using SubmitFn = std::function<void(std::function<void()>)>;

    // Follows the observer (world xz, m); reads the ground in the background after some hundred meters of travel.
    void update(dvec2 observer, float dt, const HeightFn& heights, const PointFn& exact, const SubmitFn& submit);
    void reset(); // new terrain; waits for a running job (it reads the old one)
    bool settled() const { return valid_ && !pending_.valid(); }

    // Strength 0..1 in this weather (0 = none here).
    float bannerStrength(const AtmosphereState& s) const;
    float bandStrength(const AtmosphereState& s) const;

    dvec2 corner() const { return map_.corner; } // world xz (m) of cell (0, 0)
    float base() const { return map_.base; }     // altitude (m) of packed value 0
    float unit() const { return map_.unit; }     // m per packed step
    float valley() const { return valley_; }     // altitude (m) of the valleys and height of the summits above them,
    float relief() const { return relief_; }     // smoothed over time so the bands do not jump
    const std::vector<Peak>& peaks() const { return map_.peaks; } // strongest first, at most PEAKS
    const std::array<u32, SIZE * SIZE / 4>& packed() const { return map_.packed; }

private:
    struct Map {
        dvec2 corner{0.0};
        float base = 0.0f, unit = 1.0f, valley = 0.0f, relief = 0.0f;
        std::vector<Peak> peaks;
        std::array<u32, SIZE * SIZE / 4> packed{};
    };
    static Map read(dvec2 observer, const Params& p, const HeightFn& heights, const PointFn& exact);

    Map map_;
    std::future<Map> pending_;
    bool valid_ = false;
    float valley_ = 0.0f, relief_ = 0.0f;
};

} // namespace vox
