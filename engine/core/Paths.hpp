#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace vox::paths {

// Directory containing assets/ (found by walking up from the executable and the cwd).
const std::filesystem::path& assetRoot();
// Directory containing compiled *.spv shaders.
const std::filesystem::path& shaderDir();

std::filesystem::path asset(const std::string& relative);
std::vector<char> readBinary(const std::filesystem::path& file);
std::string readText(const std::filesystem::path& file);

} // namespace vox::paths
