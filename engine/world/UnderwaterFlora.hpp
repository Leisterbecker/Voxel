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
} // namespace generators
} // namespace vox
