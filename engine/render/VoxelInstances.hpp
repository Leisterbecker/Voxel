#pragma once
// Dynamic voxel instances (animals, NPCs, carried objects): small voxel models drawn at arbitrary positions and
// rotations on top of the voxel world (D-R3).
//
//   Renderer::registerVoxelModel(model) -> model id   (once, e.g. at start; every rigid part is its own model)
//   Renderer::setInstances(list)                       (every frame, or an instance provider called per frame)
//
// The ray marcher tests each instance's bounding box and walks the model grid in model space. Instances are lit
// per frame (sun with shadow, sky, nearby lamps, lantern) without temporal light accumulation, so moving models
// neither smear nor flicker; their sun shadow on the world is applied per frame as well.
#include "core/Types.hpp"

#include <glm/gtc/quaternion.hpp>

namespace vox {

struct VoxelInstance {
    u32 model = 0;          // id from Renderer::registerVoxelModel
    dvec3 pos{0.0};         // world position of the model's anchor (level-0 voxels, like Transform::position)
    glm::quat rot{1, 0, 0, 0}; // rotation around the anchor
    float scale = 1.0f;     // level-0 voxels per model voxel (models built at the world's voxel size: 1)
    u32 id = 0;             // stable across frames (reprojection of moving parts); unique per instance
    bool weathered = false; // a piece of the world in motion (falling tree, D-W61): wet like it, seasons of its altitude
};

// GPU layout (std430), must match `VoxelInstanceGpu` in shaders/instances.glsl.
struct VoxelInstanceGpu {
    vec4 worldToModel[3];  // rows of the affine map (render-origin-relative level-0 voxels -> model voxels)
    vec4 modelToWorld[3];  // rows of the inverse
    vec4 prevModelToWorld[3]; // last frame's model -> world, in this frame's render-origin space
    vec4 boxMin;           // xyz: world-space bounds (relative), w: model id
    vec4 boxMax;           // xyz, w: instance id (hash input for per-voxel color variation), -1 - id = weathered
};

// Instances are written in spatial order; every INSTANCE_GROUP consecutive ones share a bounding box (2 vec4 after
// the MAX_INSTANCES instance records), and every INSTANCE_GROUP consecutive groups a super group box (after the
// MAX_INSTANCES / INSTANCE_GROUP group boxes): rays skip most instances with a few box tests.
constexpr int INSTANCE_GROUP = 8; // must match shaders/instances.glsl

struct VoxelModelInfoGpu {
    uvec4 info; // xyz: size in voxels, w: offset of the first voxel in the u32 word array (2 voxels per word)
};

} // namespace vox
