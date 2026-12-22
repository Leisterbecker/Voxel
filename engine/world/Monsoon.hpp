#pragma once
// Monsoon (D-W30): where a warm sea lies towards the equator and a large land mass towards the pole, the land heats
// up in summer and draws the moist sea air in: months of rain with the wind from the sea, then a dry season with the
// trade wind. Read from the planet map, so the monsoon coasts follow from the geography.
#include "core/Types.hpp"

namespace vox {

class PlanetMap;

// 0..1 at planet coordinates (meters); a few dozen map reads, meant to be called when the climate is sampled.
float monsoonAt(const PlanetMap& planet, double xMeters, double zMeters);

} // namespace vox
