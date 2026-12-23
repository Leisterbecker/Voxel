#pragma once
// Inspector (F6): what is the voxel under the crosshair? Material, generator data at that point (biome, climate,
// water, ground, depth, underground biome via WorldGenerator::probe), chunk/brick coordinates and the chunk's state
// in every LOD level. Optionally outlines the voxel, its brick and chunk in the image. `inspect` prints the same.
#include "world/Materials.hpp"
#include "world/World.hpp"
#include "world/WorldGenerator.hpp"

#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace game {

using namespace vox;

struct InspectorContext {
    const World* world = nullptr;
    const WorldGenerator* generator = nullptr;
    const MaterialRegistry* materials = nullptr;
    float voxelSize = 0.1f;
    dvec3 eye{0};    // level-0 voxels
    vec3 forward{0}; // camera basis as used by the renderer
    vec3 right{0};
    vec3 up{0};
    float fovDeg = 75.0f;
};

class Inspector {
public:
    bool open = false;
    bool pinned = false;        // keep the current target while moving
    bool browseRequested = false; // "Im Strukturbrowser" pressed: the game opens the browser on targetStructure()
    bool showVoxel = true, showBrick = true, showChunk = true, showNeighbors = false, showStructure = true;
    float maxDistance = 150.0f; // meters

    // Updates the target (raycast along the view) unless pinned. Call once per frame.
    void update(const InspectorContext& ctx);
    // Window and outlines (inside the ImGui frame).
    void draw(const InspectorContext& ctx);
    // Report for a point (level-0 voxel) or the current target; one line per entry.
    std::vector<std::string> report(const InspectorContext& ctx) const;
    std::vector<std::string> reportAt(const InspectorContext& ctx, i64vec3 voxel) const;
    bool hasTarget() const { return target_.has_value(); }
    // Structure the target voxel belongs to (D-T10), -1 if none; for "im Browser zeigen".
    int targetStructure() const { return structures_.empty() || structures_[0].material == AIR ? -1 : structures_[0].placement.structure; }
    int targetVariant() const { return targetStructure() < 0 ? 0 : structures_[0].placement.variant; }

private:
    struct Target {
        i64vec3 voxel{0};
        ivec3 normal{0};
        double distance = 0; // level-0 voxels
        MaterialId material = AIR;
    };
    std::vector<std::string> describe(const InspectorContext& ctx, const Target& t, bool fromRay) const;
    void drawOutlines(const InspectorContext& ctx) const;

    std::optional<Target> target_;
    // Generator data is cached per target voxel (probe costs a few noise samples).
    mutable i64vec3 probedVoxel_{std::numeric_limits<i64>::min()};
    mutable WorldGenerator::Probe probe_;
    mutable std::vector<WorldGenerator::StructureHit> structures_; // structures at probedVoxel_ (D-T10)
};

} // namespace game
