#pragma once
// Terrain and weather (D-W23): how the wind over hills and mountains shapes clouds, rain and warmth around the
// observer. The lift of the air at a place is its ground height minus the mean height of the ground the air crossed
// before (upwind, weighted exponentially): positive on windward slopes and summits (air rises, clouds thicken, more
// rain), negative in the lee (air sinks: clouds break up, dry and warm foehn).
#include "core/Types.hpp"
#include "world/Atmosphere.hpp"

#include <nlohmann/json_fwd.hpp>

#include <array>
#include <functional>
#include <future>
#include <vector>

namespace vox {

struct OrographyParams {
    bool enabled = true;
    float upwindKm = 8.0f;      // memory of the air for the ground it crossed
    float threshold = 100.0f;   // m of lift without effect (hills)
    float cloudUp = 900.0f;     // m of lift (beyond the threshold) that closes the cloud cover in moist air
    float cloudDown = 700.0f;   // m of sinking that dissolves the clouds
    float rainUp = 700.0f;      // m of lift that doubles the precipitation
    float rainDown = 600.0f;    // m of sinking that dries it up
    float foehnWarming = 0.0035f; // °C per m of sinking (dry minus moist adiabatic lapse rate)
    void load(const nlohmann::json& j);
};

class Orography {
public:
    static constexpr int SIZE = 64;          // cells of the lift map along an edge
    static constexpr float CELL = 1000.0f;   // m
    static constexpr int MARGIN = 24;        // extra cells of heights on every side (the way of the air)
    static constexpr int HEIGHTS = SIZE + 2 * MARGIN;
    static constexpr float LIFT_STEP = 10.0f; // m per unit of the packed map

    // Fills n x n ground heights (m) from the world corner (m) with the given spacing (m).
    using HeightFn = std::function<void(float* out, dvec2 corner, int n, float spacing)>;

    OrographyParams params;

    using SubmitFn = std::function<void(std::function<void()>)>; // runs a job in the background

    // Follows the observer (world xz, m) and the wind direction (degrees, as AtmosphereState::windDir). Heights are
    // read again after some kilometers of travel: through `submit` in the background (about 30 ms of work) while the
    // old map still covers the observer, at once after a jump or without `submit`. The lift follows heights and wind.
    void update(dvec2 observer, float windDir, const HeightFn& heights, const SubmitFn& submit = {});
    void reset(); // new terrain; waits for a running job (it reads the old one)
    struct Heights {
        dvec2 corner{0.0};
        std::vector<float> h;
    };
    // Before a jump (D-G61): read the ground there in a job, hand it over on arrival; the next update takes the wind over it.
    static Heights read(dvec2 observer, const HeightFn& heights);
    void offer(Heights h);
    bool active() const { return params.enabled && valid_; }

    float strongest() const { return strongest_; } // largest |lift| on the map (m): plains have no effect
    float liftAt(dvec2 xz) const;    // m, bilinear; 0 outside the map
    float heightAt(int i, int j) const { return heights_[(i + MARGIN) + (j + MARGIN) * HEIGHTS]; }
    dvec2 corner() const { return corner_; } // world xz (m) of cell (0, 0)
    // Lift in LIFT_STEP units + 128, four cells per word (for the GPU, atmosphere.glsl orographicLift).
    const std::array<u32, SIZE * SIZE / 4>& packed() const { return packed_; }

    // Weather at a place with the given lift; mirrors frontCloudsAt / frontMoreAt in atmosphere.glsl.
    static void apply(AtmosphereState& s, float lift, const OrographyParams& p);

private:
    bool valid_ = false;
    dvec2 corner_{0.0};
    float windDir_ = 0.0f, strongest_ = 0.0f;
    std::vector<float> heights_;
    std::array<float, SIZE * SIZE> lift_{};
    std::array<u32, SIZE * SIZE / 4> packed_{};
    std::future<Heights> pending_;
    bool stale_ = false; // what is pending belongs to a place the observer has left
    void computeLift();
};

} // namespace vox
