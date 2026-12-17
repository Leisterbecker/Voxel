#pragma once
// Data for reproducible debugging: bookmarks (named camera positions), camera paths and benchmark results.
// Bookmarks and paths live in scenes/bookmarks.json and scenes/paths.json, so they are shared through the repo.
#include "core/Profiler.hpp"
#include "core/Types.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace game {

using namespace vox;

// Camera = player feet position (meters) and view angles (degrees), like --pos and --look.
struct CameraKey {
    dvec3 pos{0};
    float yaw = 0, pitch = 0;
};
nlohmann::json toJson(const CameraKey& k);
CameraKey cameraKeyFromJson(const nlohmann::json& j); // {"pos": [x,y,z], "look": [yaw, pitch]}

struct Bookmark {
    std::string name;
    CameraKey camera;
    std::optional<float> hour;
    std::string note;
};

// Smooth path through keys (Catmull-Rom), parameterized by distance so the camera moves at constant speed.
struct CameraPath {
    std::vector<CameraKey> keys;
    double length() const; // meters (straight segments)
    CameraKey sample(double t) const; // t in 0..1
};

// Bookmarks and camera paths, loaded from and saved to scenes/.
class DevStore {
public:
    explicit DevStore(std::filesystem::path dir);
    const std::filesystem::path& dir() const { return dir_; }

    std::vector<Bookmark>& bookmarks() { return bookmarks_; }
    const Bookmark* findBookmark(const std::string& name) const;
    void setBookmark(Bookmark b); // replaces one with the same name
    bool removeBookmark(const std::string& name);
    void saveBookmarks() const;

    std::map<std::string, CameraPath>& paths() { return paths_; }
    const CameraPath* findPath(const std::string& name) const;
    void savePaths() const;

private:
    std::filesystem::path dir_;
    std::vector<Bookmark> bookmarks_;
    std::map<std::string, CameraPath> paths_;
};

// Frame statistics of a benchmark run.
class BenchRecorder {
public:
    void frame(double frameMs, double gpuMs, size_t pendingJobs, double brickUsage);
    void profile(const prof::FrameRecord& f); // CPU scopes, GPU passes and counters of a finished frame
    // Summary as JSON; `context` (settings, device, path, ...) is stored with it.
    nlohmann::json result(const nlohmann::json& context, u64 chunksGenerated) const;
    size_t frames() const { return frameMs_.size(); }

private:
    std::vector<double> frameMs_, gpuMs_;
    size_t maxPending_ = 0;
    double maxBricks_ = 0;
    std::array<double, prof::MAX_SCOPES> scopeSum_{};
    std::array<double, prof::MAX_GPU_PASSES> gpuPassSum_{};
    std::array<double, prof::MAX_COUNTERS> counterSum_{};
    size_t profiled_ = 0;
};

} // namespace game
