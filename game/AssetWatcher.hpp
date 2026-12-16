#pragma once
// Polls modification times of the asset files (assets/**/*.json, *.vox and extra files such as a
// --settings override) and reports files that changed and then stayed unchanged for a short moment,
// so half-written files from an editor are not picked up.
#include <chrono>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace game {

class AssetWatcher {
public:
    explicit AssetWatcher(std::filesystem::path root, std::vector<std::filesystem::path> extraFiles = {});
    // Call every frame; scans at most every `interval`. Returns changed files (paths relative to the root
    // for assets, absolute for extra files).
    std::vector<std::string> poll();

private:
    using Clock = std::chrono::steady_clock;
    struct State {
        std::filesystem::file_time_type time{};
        bool pending = false;
        Clock::time_point changedAt{};
    };
    void scan(bool initial);
    void check(const std::filesystem::path& file, const std::string& name, bool initial);

    std::filesystem::path root_;
    std::vector<std::filesystem::path> extra_;
    std::unordered_map<std::string, State> files_;
    Clock::time_point lastScan_{};
    std::vector<std::string> ready_;
};

} // namespace game
