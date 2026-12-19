#pragma once
#include "CreatureModels.hpp"
#include "core/Types.hpp"

#include <filesystem>
#include <string>

namespace game::creatures {

// --creature-catalog dir [--catalog-filter robin,roe_deer]: <dir>/<species>.bmp (all variants) and
// <dir>/<species>_poses.bmp (pose sheet). CPU only, a few seconds.
// One posed model of a catalog sheet (voxel values = palette indices).
struct CatalogTile {
    vox::VoxelModel model;
    const Palette* palette = nullptr;
};
// CPU ray-cast sheet of models side by side (view from the front right), saved as BMP. Also used by the player
// catalog (game/player).
void renderSheet(const std::vector<CatalogTile>& tiles, float voxel, const std::string& file, int perRow);

int writeCreatureCatalog(const std::filesystem::path& dir, const std::string& filter, vox::u64 seed);

} // namespace game::creatures
