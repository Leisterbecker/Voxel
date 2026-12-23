#pragma once
// How much daylight can reach the eye by day: the share of directions (whole sphere) that leave the surroundings
// without meeting anything solid. Tells a dark adit or cave mouth from an overhang where depth below the terrain
// does not (D-H16).
#include "core/Types.hpp"

namespace vox {

class MaterialRegistry;
class World;

class Daylight {
public:
    // True when it is too dark at `eye` (level-0 voxels) to see without a lantern. `minShare` = share of open
    // directions below which it counts as dark, 0 = never. Cheap: probes again only after moving or a few frames.
    bool dark(const World& world, const MaterialRegistry& materials, dvec3 eye, float voxelSize, float minShare);

private:
    dvec3 probedAt_{1e30};
    int age_ = 0;
    bool dark_ = false;
};

} // namespace vox
