#include "DevData.hpp"

#include "core/Log.hpp"
#include "core/Paths.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>

namespace game {

namespace fs = std::filesystem;

namespace {

nlohmann::json readJsonFile(const fs::path& file) {
    std::error_code ec;
    if (!fs::exists(file, ec)) return nlohmann::json::object();
    return nlohmann::json::parse(paths::readText(file), nullptr, true, true);
}

// Hand-editable layout: a comment line, then one entry per line with keys in a fixed order.
void writeJsonText(const fs::path& file, const std::string& text) {
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    std::ofstream out(file);
    if (!out) throw std::runtime_error("Kann " + file.string() + " nicht schreiben");
    out << text;
}


double round1(double v) { return std::round(v * 10.0) / 10.0; }

nlohmann::ordered_json orderedKey(const CameraKey& k) {
    nlohmann::ordered_json j;
    j["pos"] = nlohmann::ordered_json::array({round1(k.pos.x), round1(k.pos.y), round1(k.pos.z)});
    j["look"] = nlohmann::ordered_json::array({std::round(k.yaw), std::round(k.pitch)});
    return j;
}

float wrapDegrees(float a) { return a - 360.0f * std::floor((a + 180.0f) / 360.0f); }

dvec3 catmullRom(const dvec3& p0, const dvec3& p1, const dvec3& p2, const dvec3& p3, double t) {
    const double t2 = t * t, t3 = t2 * t;
    return 0.5 * ((2.0 * p1) + (-p0 + p2) * t + (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3) * t2 + (-p0 + 3.0 * p1 - 3.0 * p2 + p3) * t3);
}

double percentile(std::vector<double> v, double p) {
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    const size_t i = std::min(v.size() - 1, static_cast<size_t>(std::ceil(p * static_cast<double>(v.size())) - 1));
    return v[i];
}

nlohmann::json stats(const std::vector<double>& v) {
    double sum = 0, mx = 0;
    for (double x : v) sum += x, mx = std::max(mx, x);
    auto r = [](double x) { return std::round(x * 100.0) / 100.0; };
    return {{"avg", r(v.empty() ? 0 : sum / static_cast<double>(v.size()))},
            {"p50", r(percentile(v, 0.50))},
            {"p95", r(percentile(v, 0.95))},
            {"p99", r(percentile(v, 0.99))},
            {"max", r(mx)}};
}

} // namespace

nlohmann::json toJson(const CameraKey& k) {
    return {{"pos", {round1(k.pos.x), round1(k.pos.y), round1(k.pos.z)}},
            {"look", {std::round(k.yaw), std::round(k.pitch)}}};
}

CameraKey cameraKeyFromJson(const nlohmann::json& j) {
    CameraKey k;
    const auto& p = j.at("pos");
    k.pos = dvec3(p.at(0).get<double>(), p.at(1).get<double>(), p.at(2).get<double>());
    if (j.contains("look")) {
        k.yaw = j["look"].at(0).get<float>();
        k.pitch = j["look"].at(1).get<float>();
    }
    return k;
}

double CameraPath::length() const {
    double len = 0;
    for (size_t i = 1; i < keys.size(); ++i) len += glm::length(keys[i].pos - keys[i - 1].pos);
    return len;
}

CameraKey CameraPath::sample(double t) const {
    if (keys.empty()) return {};
    if (keys.size() == 1) return keys[0];
    t = std::clamp(t, 0.0, 1.0);
    // Find the segment by distance.
    const double total = std::max(length(), 1e-9);
    double target = t * total, acc = 0;
    size_t seg = 0;
    double u = 0;
    for (seg = 0; seg + 1 < keys.size(); ++seg) {
        const double len = glm::length(keys[seg + 1].pos - keys[seg].pos);
        if (acc + len >= target || seg + 2 == keys.size()) {
            u = len > 1e-9 ? std::clamp((target - acc) / len, 0.0, 1.0) : 1.0;
            break;
        }
        acc += len;
    }
    const CameraKey& a = keys[seg];
    const CameraKey& b = keys[seg + 1];
    const dvec3 p0 = seg > 0 ? keys[seg - 1].pos : a.pos * 2.0 - b.pos;
    const dvec3 p3 = seg + 2 < keys.size() ? keys[seg + 2].pos : b.pos * 2.0 - a.pos;
    CameraKey k;
    k.pos = catmullRom(p0, a.pos, b.pos, p3, u);
    const float su = static_cast<float>(u * u * (3.0 - 2.0 * u)); // ease angles within a segment
    k.yaw = a.yaw + wrapDegrees(b.yaw - a.yaw) * su;
    k.pitch = a.pitch + (b.pitch - a.pitch) * su;
    return k;
}

DevStore::DevStore(fs::path dir) : dir_(std::move(dir)) {
    try {
        const auto j = readJsonFile(dir_ / "bookmarks.json");
        for (const auto& b : j.value("bookmarks", nlohmann::json::array())) {
            Bookmark bm;
            bm.name = b.at("name").get<std::string>();
            bm.camera = cameraKeyFromJson(b);
            if (b.contains("hour")) bm.hour = b["hour"].get<float>();
            bm.note = b.value("note", "");
            bookmarks_.push_back(bm);
        }
    } catch (const std::exception& e) {
        log::error("scenes/bookmarks.json: {}", e.what());
    }
    try {
        const auto j = readJsonFile(dir_ / "paths.json");
        const nlohmann::json paths = j.value("paths", nlohmann::json::object()); // items() must not see a temporary
        for (const auto& [name, p] : paths.items()) {
            CameraPath path;
            for (const auto& k : p) path.keys.push_back(cameraKeyFromJson(k));
            paths_[name] = path;
        }
    } catch (const std::exception& e) {
        log::error("scenes/paths.json: {}", e.what());
    }
}

const Bookmark* DevStore::findBookmark(const std::string& name) const {
    for (const Bookmark& b : bookmarks_)
        if (b.name == name) return &b;
    return nullptr;
}

void DevStore::setBookmark(Bookmark b) {
    for (Bookmark& existing : bookmarks_)
        if (existing.name == b.name) {
            existing = std::move(b);
            return;
        }
    bookmarks_.push_back(std::move(b));
}

bool DevStore::removeBookmark(const std::string& name) {
    return std::erase_if(bookmarks_, [&](const Bookmark& b) { return b.name == name; }) > 0;
}

void DevStore::saveBookmarks() const {
    std::string text = "{\n  \"//\": \"Bookmarks: name, pos (Fuesse, m), look (yaw, pitch in Grad), hour. Konsole: bm add/go/del\",\n"
                       "  \"bookmarks\": [\n";
    for (size_t i = 0; i < bookmarks_.size(); ++i) {
        const Bookmark& b = bookmarks_[i];
        nlohmann::ordered_json j;
        j["name"] = b.name;
        const nlohmann::ordered_json cam = orderedKey(b.camera);
        j["pos"] = cam["pos"];
        j["look"] = cam["look"];
        if (b.hour) j["hour"] = std::round(*b.hour * 10.0f) / 10.0f;
        if (!b.note.empty()) j["note"] = b.note;
        text += "    " + j.dump(-1, ' ', false) + (i + 1 < bookmarks_.size() ? ",\n" : "\n");
    }
    text += "  ]\n}\n";
    writeJsonText(dir_ / "bookmarks.json", text);
}

const CameraPath* DevStore::findPath(const std::string& name) const {
    auto it = paths_.find(name);
    return it == paths_.end() ? nullptr : &it->second;
}

void DevStore::savePaths() const {
    std::string text = "{\n  \"//\": \"Kamerapfade: Liste von Schluesselpunkten (pos in m, look in Grad). Konsole: path key/play/shots\",\n"
                       "  \"paths\": {\n";
    size_t n = 0;
    for (const auto& [name, p] : paths_) {
        text += "    " + nlohmann::json(name).dump() + ": [\n";
        for (size_t i = 0; i < p.keys.size(); ++i)
            text += "      " + orderedKey(p.keys[i]).dump() + (i + 1 < p.keys.size() ? ",\n" : "\n");
        text += std::string("    ]") + (++n < paths_.size() ? ",\n" : "\n");
    }
    text += "  }\n}\n";
    writeJsonText(dir_ / "paths.json", text);
}

void BenchRecorder::frame(double frameMs, double gpuMs, size_t pendingJobs, double brickUsage) {
    frameMs_.push_back(frameMs);
    gpuMs_.push_back(gpuMs);
    maxPending_ = std::max(maxPending_, pendingJobs);
    maxBricks_ = std::max(maxBricks_, brickUsage);
}

void BenchRecorder::profile(const prof::FrameRecord& f) {
    for (int i = 0; i < prof::MAX_SCOPES; ++i) scopeSum_[i] += f.scopeMs[i];
    for (int i = 0; i < prof::MAX_GPU_PASSES; ++i) gpuPassSum_[i] += f.gpuPassMs[i];
    for (int i = 0; i < prof::MAX_COUNTERS; ++i) counterSum_[i] += f.counters[i];
    ++profiled_;
}

nlohmann::json BenchRecorder::result(const nlohmann::json& context, u64 chunksGenerated) const {
    double total = 0;
    for (double x : frameMs_) total += x;
    nlohmann::json r = context;
    r["frames"] = frameMs_.size();
    r["seconds"] = std::round(total) / 1000.0;
    r["fps"] = total > 0 ? std::round(static_cast<double>(frameMs_.size()) / total * 1000.0 * 10.0) / 10.0 : 0.0;
    r["frameMs"] = stats(frameMs_);
    r["gpuMs"] = stats(gpuMs_);
    r["chunksGenerated"] = chunksGenerated;
    r["maxPendingJobs"] = maxPending_;
    r["maxBrickUsagePercent"] = std::round(maxBricks_ * 1000.0) / 10.0;
    if (profiled_ > 0) {
        const double n = static_cast<double>(profiled_);
        auto r3 = [](double v) { return std::round(v * 1000.0) / 1000.0; };
        nlohmann::json cpu = nlohmann::json::object(), gpu = nlohmann::json::object(), counters = nlohmann::json::object();
        for (int i = 0; i < prof::scopeCount(); ++i)
            if (scopeSum_[i] > 0) cpu[prof::scopeName(i)] = r3(scopeSum_[i] / n);
        for (int i = 0; i < prof::gpuPassCount(); ++i) gpu[prof::gpuPassName(i)] = r3(gpuPassSum_[i] / n);
        for (int i = 0; i < prof::counterCount(); ++i) counters[prof::counterName(i)] = r3(counterSum_[i] / n);
        r["cpuMs"] = cpu;         // average per frame, main thread, inclusive
        r["gpuPassMs"] = gpu;     // average per frame
        r["countersAvg"] = counters;
    }
    return r;
}

} // namespace game
