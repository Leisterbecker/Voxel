#pragma once
#include "core/Types.hpp"

#include <filesystem>
#include <string>

namespace game::creatures {

// --creature-catalog dir [--catalog-filter robin,roe_deer]: <dir>/<species>.bmp (all variants) and
// <dir>/<species>_poses.bmp (pose sheet). CPU only, a few seconds.
int writeCreatureCatalog(const std::filesystem::path& dir, const std::string& filter, vox::u64 seed);

} // namespace game::creatures
