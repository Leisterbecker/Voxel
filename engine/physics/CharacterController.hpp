#pragma once
// Axis-aligned box character collision against the level-0 voxel grid.
// Units: level-0 voxels. Includes automatic step-up, which micro voxel terrain needs:
// every slope is a staircase of tiny steps.
#include "core/Types.hpp"
#include "world/World.hpp"

namespace vox {

struct CharacterBody {
    dvec3 position{0};  // center of the feet
    dvec3 velocity{0};  // voxels per second
    double halfWidth = 3.0;
    double height = 18.0;
    double stepHeight = 6.0;
    bool onGround = false;
    bool inLiquid = false;
    bool onIce = false; // stands on frozen water (D-W25)
    bool inLava = false; // feet in lava (D-H10)
    double stepOffset = 0.0; // decays to 0; used to smooth the camera after step-ups
};

class CharacterController {
public:
    // Moves the body by `delta`, resolving collisions. With collide == false, it just moves.
    static void move(CharacterBody& body, const World& world, const MaterialRegistry& mats, dvec3 delta, bool collide);
    static bool overlaps(const World& world, const MaterialRegistry& mats, dvec3 min, dvec3 max, bool ice = true);

private:
    static bool inIce(const World& world, dvec3 min, dvec3 max);
    static double sweepAxis(const World& world, const MaterialRegistry& mats, dvec3 min, dvec3 max, int axis, double d,
                            bool ice);
};

} // namespace vox
