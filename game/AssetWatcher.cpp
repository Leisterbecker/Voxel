#include "AssetWatcher.hpp"

namespace game {

namespace fs = std::filesystem;

namespace {
constexpr auto SCAN_INTERVAL = std::chrono::milliseconds(400);
constexpr auto SETTLE_TIME = std::chrono::milliseconds(250);
} // namespace

AssetWatcher::AssetWatcher(fs::path root, std::vector<fs::path> extraFiles)
    : root_(std::move(root)), extra_(std::move(extraFiles)) {
    scan(true);
}

void AssetWatcher::check(const fs::path& file, const std::string& name, bool initial) {
    std::error_code ec;
    const auto t = fs::last_write_time(file, ec);
    if (ec) return;
    State& s = files_[name];
    if (initial) {
        s.time = t;
        return;
    }
    if (t != s.time) {
        s.time = t;
        s.pending = true;
        s.changedAt = Clock::now();
    } else if (s.pending && Clock::now() - s.changedAt >= SETTLE_TIME) {
        s.pending = false;
        ready_.push_back(name);
    }
}

void AssetWatcher::scan(bool initial) {
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root_, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        const std::string ext = it->path().extension().string();
        if (ext != ".json" && ext != ".vox") continue;
        check(it->path(), fs::relative(it->path(), root_, ec).generic_string(), initial);
    }
    for (const fs::path& f : extra_) check(f, f.string(), initial);
}

std::vector<std::string> AssetWatcher::poll() {
    const auto now = Clock::now();
    if (now - lastScan_ >= SCAN_INTERVAL) {
        lastScan_ = now;
        scan(false);
    }
    std::vector<std::string> out;
    out.swap(ready_);
    return out;
}

} // namespace game
