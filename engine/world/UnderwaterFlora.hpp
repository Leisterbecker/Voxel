#pragma once
// Generators of the aquatic flora and finds (D-U4, UnderwaterFlora.cpp): names starting with "uw_".
#include "world/VoxelModel.hpp"

#include <nlohmann/json_fwd.hpp>
#include <string>

namespace vox {
class MaterialRegistry;
class Rng;
namespace generators {
// Builds the model if `name` is one of the underwater generators; false otherwise.
bool generateUnderwater(const std::string& name, Rng& rng, const MaterialRegistry& mats, const nlohmann::json& params,
                        float voxelSize, VoxelModel& out);
// Wrecks and sunken ruins (UnderwaterWrecks.cpp, D-U6), also "uw_" names; called by generateUnderwater.
bool generateWreck(const std::string& name, Rng& rng, const MaterialRegistry& mats, const nlohmann::json& params,
                   float voxelSize, VoxelModel& out);
// Corals, sponges and giant clams of the warm sea (UnderwaterReef.cpp, D-U7), also "uw_" names; called by generateWreck.
bool generateReef(const std::string& name, Rng& rng, const MaterialRegistry& mats, const nlohmann::json& params,
                  float voxelSize, VoxelModel& out);
// Deep-sea life (UnderwaterDeep.cpp, D-U10), also "uw_" names; called by generateReef.
bool generateDeep(const std::string& name, Rng& rng, const MaterialRegistry& mats, const nlohmann::json& params,
                  float voxelSize, VoxelModel& out);
} // namespace generators
} // namespace vox
