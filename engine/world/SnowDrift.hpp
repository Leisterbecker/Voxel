#pragma once
// Snowdrifts (D-W48): wind carries loose snow off crests and windward faces and drops it behind walls, houses, rocks and in
// hollows. Which way and how far is the weather's memory of the wind of the last days (AtmosphereState::driftX/Z); where the
// snow ends up follows from the heights around a place. Twin of shaders/snow_drift.comp: the renderer draws the map, the
// physics asks for the depth under a body.
#include "core/Types.hpp"

#include <functional>

namespace vox {

struct SnowDrift {
    float share = 1.0f; // of the weather's snow depth that stays here
    float extra = 0.0f; // m piled up on top of that
    float depth(float base) const { return base * share + extra; }
};

// `top`: height (m) of the first solid surface at a world place (m), below -1e6 where none is known or a tree crown is.
// `drift`: wind the snow was carried by, length 0..1; `base`: the weather's snow depth (m); `step`: m between the heights
// read, no more than the thinnest wall.
SnowDrift snowDriftAt(const std::function<float(dvec2)>& top, dvec2 xz, vec2 drift, float base, float step = 0.3f);

} // namespace vox
