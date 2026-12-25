#pragma once
// Wind on open water (D-W40). Waves need wind and room: the stretch of open water upwind of a place (fetch) decides how
// big they get, so a pond stays calm where a large lake already breaks, and the shore the wind comes from lies in the
// lee. This keeps a map of the fetch around the observer; shaders/waves.glsl turns it and the local wind into waves,
// gust patches and whitecaps.
#include "core/Types.hpp"

#include <nlohmann/json_fwd.hpp>

#include <array>
#include <vector>

namespace vox {

class Waves {
public:
    static constexpr int SIZE = 64;                    // points along an edge
    static constexpr float LAKE = 3000.0f;             // m of open water assumed beyond the map on a lake
    static constexpr float SEA = 40000.0f;             // and on the sea
    enum Water : u8 { NONE = 0, INLAND = 1, OCEAN = 2 };

    struct Params {
        float strength = 1.0f, foam = 1.0f;  // 0 = off
        vec2 whitecaps{6.5f, 20.0f};         // wind (m/s): the first ones, rough all over
        void load(const nlohmann::json& j);
    } params;

    // Open water on a grid of SIZE x SIZE points `cell` m apart from `corner` (world xz, m).
    void setWater(dvec2 corner, float cell, const std::vector<u8>& water);
    // Follows the wind (m/s, xz); cheap unless its direction or the water changed.
    void update(vec2 wind);
    void reset() { valid_ = false; }

    bool active() const { return valid_ && params.strength > 0.0f; }
    dvec2 corner() const { return corner_; }
    float cell() const { return cell_; }
    float fetchAt(dvec2 xz) const; // m, nearest point
    const std::array<u32, SIZE * SIZE / 4>& packed() const { return packed_; } // one byte per point, see encode()

    // Significant wave height (m) and length of the longest waves (m) for a wind (m/s) and fetch (m).
    static float height(float wind, float fetch);
    static float length(float wind, float fetch);

private:
    static u32 encode(float fetch); // 0..255, logarithmic: 8 m * (2^(x * 12.3) - 1)
    float march(int i, int j, vec2 upwind) const;

    dvec2 corner_{0.0};
    float cell_ = 32.0f;
    bool valid_ = false, dirty_ = false;
    vec2 dir_{0.0f};
    std::vector<u8> water_;
    std::vector<float> fetch_;
    std::array<u32, SIZE * SIZE / 4> packed_{};
};

} // namespace vox
