#include "core/Paths.hpp"

#include "core/Log.hpp"

#include <SDL3/SDL_filesystem.h>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;

namespace vox::paths {

namespace {

fs::path searchUp(const fs::path& start, const fs::path& marker) {
    std::error_code ec;
    fs::path dir = fs::weakly_canonical(start, ec);
    for (int i = 0; i < 8 && !dir.empty(); ++i) {
        if (fs::exists(dir / marker, ec)) return dir;
        if (dir == dir.parent_path()) break;
        dir = dir.parent_path();
    }
    return {};
}

fs::path exeDir() {
    const char* base = SDL_GetBasePath();
    return base ? fs::path(base) : fs::current_path();
}

} // namespace

const fs::path& assetRoot() {
    static const fs::path root = [] {
        for (const fs::path& start : {exeDir(), fs::current_path(), fs::path(VOX_SOURCE_DIR)}) {
            fs::path found = searchUp(start, fs::path("assets") / "materials.json");
            if (!found.empty()) return found / "assets";
        }
        throw std::runtime_error("Could not locate the assets/ directory");
    }();
    return root;
}

const fs::path& shaderDir() {
    static const fs::path dir = [] {
        for (const fs::path& start : {exeDir(), fs::current_path()}) {
            fs::path found = searchUp(start, fs::path("shaders") / "raymarch.comp.spv");
            if (!found.empty()) return found / "shaders";
        }
        return fs::path(VOX_SHADER_DIR);
    }();
    return dir;
}

fs::path asset(const std::string& relative) { return assetRoot() / relative; }

std::vector<char> readBinary(const fs::path& file) {
    std::ifstream in(file, std::ios::binary | std::ios::ate);
    if (!in) throw std::runtime_error("Cannot open file: " + file.string());
    const auto size = static_cast<size_t>(in.tellg());
    std::vector<char> data(size);
    in.seekg(0);
    in.read(data.data(), static_cast<std::streamsize>(size));
    return data;
}

std::string readText(const fs::path& file) {
    std::ifstream in(file);
    if (!in) throw std::runtime_error("Cannot open file: " + file.string());
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

} // namespace vox::paths
