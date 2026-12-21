#pragma once
#include <filesystem>

namespace game::player {

// --player-catalog dir: <dir>/player_poses.bmp (the body in all poses, CPU) and a check that the first-person eye
// stays clear of the body in every pose and look direction. Returns 1 if the eye touches the body.
int writePlayerCatalog(const std::filesystem::path& dir);

} // namespace game::player
