#pragma once
// Locomotion: what a character wants to do (set by player input or creature AI) and the shared physics step that
// turns it into motion with CharacterController (gravity, jumping, swimming, flying). One code path for the player
// and all creatures with a CharacterBody.
#include "physics/CharacterController.hpp"

namespace vox {

struct Locomotion {
    enum class Mode : u8 {
        Walk,      // gravity, ground friction, jump, swim
        Fly,       // free 3D movement with collision (player fly mode)
        Noclip,    // free 3D movement without collision
        Kinematic, // the owning system sets the position directly (climbing, bird flight); no physics step
    };
    Mode mode = Mode::Walk;
    dvec3 wish{0};          // m/s; Walk uses x/z, Fly/Noclip all three
    bool jump = false;      // one-shot: jump if on the ground (cleared by the step)
    bool swimUp = false;    // in liquid: paddle upwards
    float jumpHeight = 1.25f; // m
    float gravity = 24.0f;    // m/s^2
    float accelGround = 14.0f, accelAir = 2.5f, accelLiquid = 4.0f, accelFly = 10.0f; // 1/s (exponential approach)
    float liquidSpeed = 0.6f; // speed factor in liquid
    float groundSpeed = 1.0f; // speed factor from the ground, set each frame by the game (deep snow, D-W10)
    float iceGrip = 0.12f;    // share of accelGround on bare ice, set each frame by the game (snow gives grip, D-W25)
    float swimSpeed = 2.5f;   // m/s upwards when paddling
    dvec2 current{0};         // m/s: water that takes the body along, set each frame by the game (D-W52)
    float lavaSpeed = 0.2f;   // speed factor with the feet in lava: tough, one sinks in to the waist (D-H10)
};

// One physics step for a body (positions in level-0 voxels). `worldReady`: the chunks around the body exist;
// otherwise it does not fall (and moves without collision only in Noclip). Clamps dt to 50 ms.
void stepLocomotion(CharacterBody& body, Locomotion& loco, const World& world, const MaterialRegistry& mats,
                    bool worldReady, float voxelSize, float dt);

} // namespace vox
