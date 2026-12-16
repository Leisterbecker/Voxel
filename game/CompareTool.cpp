#include "CompareTool.hpp"

#include "core/Log.hpp"
#include "core/Paths.hpp"

#include <SDL3/SDL.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <cstring>
#include <set>

namespace game {

namespace fs = std::filesystem;

namespace {

struct Image {
    int w = 0, h = 0;
    std::vector<u8> rgb;
};

bool loadBmp(const fs::path& file, Image& img) {
    SDL_Surface* s = SDL_LoadBMP(file.string().c_str());
    if (!s) return false;
    SDL_Surface* c = SDL_ConvertSurface(s, SDL_PIXELFORMAT_RGB24);
    SDL_DestroySurface(s);
    if (!c) return false;
    img.w = c->w;
    img.h = c->h;
    img.rgb.resize(static_cast<size_t>(img.w) * img.h * 3);
    for (int y = 0; y < img.h; ++y)
        std::memcpy(img.rgb.data() + static_cast<size_t>(y) * img.w * 3, static_cast<u8*>(c->pixels) + y * c->pitch,
                    static_cast<size_t>(img.w) * 3);
    SDL_DestroySurface(c);
    return true;
}

// Difference image: A | B | heat map of the per-pixel difference over a dimmed A.
nlohmann::json compareImages(const fs::path& a, const fs::path& b, const fs::path& outImage) {
    Image ia, ib;
    if (!loadBmp(a, ia)) throw std::runtime_error("Kann " + a.string() + " nicht laden: " + SDL_GetError());
    if (!loadBmp(b, ib)) throw std::runtime_error("Kann " + b.string() + " nicht laden: " + SDL_GetError());
    if (ia.w != ib.w || ia.h != ib.h)
        return {{"error", std::format("Groesse unterschiedlich: {}x{} / {}x{}", ia.w, ia.h, ib.w, ib.h)}};
    const int w = ia.w, h = ia.h;
    SDL_Surface* out = SDL_CreateSurface(w * 3, h, SDL_PIXELFORMAT_RGB24);
    double sum = 0;
    int maxDiff = 0;
    size_t changed = 0;
    for (int y = 0; y < h; ++y) {
        u8* row = static_cast<u8*>(out->pixels) + y * out->pitch;
        for (int x = 0; x < w; ++x) {
            const u8* pa = &ia.rgb[(static_cast<size_t>(y) * w + x) * 3];
            const u8* pb = &ib.rgb[(static_cast<size_t>(y) * w + x) * 3];
            int d = 0;
            for (int c = 0; c < 3; ++c) {
                const int dc = std::abs(pa[c] - pb[c]);
                sum += dc;
                d = std::max(d, dc);
            }
            maxDiff = std::max(maxDiff, d);
            if (d > 8) ++changed;
            std::memcpy(row + x * 3, pa, 3);
            std::memcpy(row + (w + x) * 3, pb, 3);
            // Heat: black -> red -> yellow -> white, amplified 4x, over a dimmed gray A.
            const float t = std::min(1.0f, d * 4.0f / 255.0f);
            const float gray = (pa[0] + pa[1] + pa[2]) / 3.0f * 0.25f;
            const float r = std::min(255.0f, gray + 255.0f * std::min(1.0f, t * 3.0f));
            const float g = std::min(255.0f, gray + 255.0f * std::clamp(t * 3.0f - 1.0f, 0.0f, 1.0f));
            const float bl = std::min(255.0f, gray + 255.0f * std::clamp(t * 3.0f - 2.0f, 0.0f, 1.0f));
            u8* p = row + (2 * w + x) * 3;
            p[0] = static_cast<u8>(r), p[1] = static_cast<u8>(g), p[2] = static_cast<u8>(bl);
        }
    }
    SDL_SaveBMP(out, outImage.string().c_str());
    SDL_DestroySurface(out);
    const double mean = sum / (static_cast<double>(w) * h * 3);
    const double mse = [&] {
        double s2 = 0;
        for (size_t i = 0; i < ia.rgb.size(); ++i) {
            const double d = static_cast<double>(ia.rgb[i]) - ib.rgb[i];
            s2 += d * d;
        }
        return s2 / static_cast<double>(ia.rgb.size());
    }();
    const double psnr = mse > 0 ? 10.0 * std::log10(255.0 * 255.0 / mse) : 99.0;
    auto r2 = [](double v) { return std::round(v * 100.0) / 100.0; };
    return {{"meanAbsDiff", r2(mean)},
            {"maxDiff", maxDiff},
            {"changedPercent", r2(100.0 * static_cast<double>(changed) / (static_cast<double>(w) * h))},
            {"psnr", r2(psnr)},
            {"image", outImage.generic_string()}};
}

nlohmann::json readJson(const fs::path& f) { return nlohmann::json::parse(paths::readText(f), nullptr, true, true); }

// Benchmark comparison: B relative to A for the main metrics.
nlohmann::json compareBench(const fs::path& a, const fs::path& b) {
    const auto ja = readJson(a), jb = readJson(b);
    nlohmann::json r = nlohmann::json::object();
    // Breakdown values (ms per frame/job) count as changed only above 5 % and 0.05 ms; totals above 2 %.
    auto metric = [&](const std::string& label, const nlohmann::json::json_pointer& p, bool lowerIsBetter) {
        if (!ja.contains(p) || !jb.contains(p)) return;
        const double va = ja[p].get<double>(), vb = jb[p].get<double>();
        const double pct = va != 0 ? (vb - va) / va * 100.0 : 0.0;
        const bool better = lowerIsBetter ? vb < va : vb > va;
        const bool breakdown = label.find('.') != std::string::npos && label.find("frameMs") == std::string::npos &&
                               label.find("gpuMs") == std::string::npos;
        const bool noise = breakdown ? (std::abs(pct) < 5.0 || std::abs(vb - va) < 0.05) : std::abs(pct) < 2.0;
        log::info("  {:36} {:10.2f} -> {:10.2f}  {:+7.1f}%  {}", label, va, vb, pct, noise ? "~" : better ? "besser" : "schlechter");
        r[label] = {{"a", va}, {"b", vb}, {"percent", std::round(pct * 10.0) / 10.0}};
    };
    using P = nlohmann::json::json_pointer;
    log::info("Benchmark {} -> {}", a.filename().string(), b.filename().string());
    for (const char* key : {"device", "build", "resolution", "path"})
        if (ja.value(key, nlohmann::json()) != jb.value(key, nlohmann::json()))
            log::warn("  {} unterschiedlich: {} / {}", key, ja.value(key, nlohmann::json()).dump(), jb.value(key, nlohmann::json()).dump());
    metric("fps", P("/fps"), false);
    metric("frameMs.avg", P("/frameMs/avg"), true);
    metric("frameMs.p95", P("/frameMs/p95"), true);
    metric("frameMs.p99", P("/frameMs/p99"), true);
    metric("frameMs.max", P("/frameMs/max"), true);
    metric("gpuMs.avg", P("/gpuMs/avg"), true);
    metric("gpuMs.p95", P("/gpuMs/p95"), true);
    metric("chunksGenerated", P("/chunksGenerated"), false);
    // Breakdown (from the profiler): CPU scopes, GPU passes, job execution times.
    auto escape = [](std::string k) {
        std::string o;
        for (char c : k) o += c == '~' ? std::string("~0") : c == '/' ? std::string("~1") : std::string(1, c);
        return o;
    };
    for (const char* group : {"cpuMs", "gpuPassMs"})
        if (ja.contains(group) && jb.contains(group))
            for (const auto& [k, v] : ja[group].items())
                if (jb[group].contains(k)) metric(std::string(group) + "." + k, P("/" + std::string(group) + "/" + escape(k)), true);
    if (ja.contains("jobs") && jb.contains("jobs"))
        for (const auto& [k, v] : ja["jobs"].items())
            if (jb["jobs"].contains(k)) metric("jobs." + k + ".avgMs", P("/jobs/" + escape(k) + "/avgMs"), true);
    return r;
}

} // namespace

int compareRuns(const LaunchOptions& options) {
    const fs::path a = options.compare.at(0), b = options.compare.at(1);
    const fs::path out = options.out.empty() ? fs::path("compare_out") : options.out;
    std::error_code ec;
    fs::create_directories(out, ec);
    nlohmann::json report = {{"a", a.generic_string()}, {"b", b.generic_string()}, {"results", nlohmann::json::object()}};
    int differing = 0;

    auto one = [&](const fs::path& fa, const fs::path& fb, const std::string& name) {
        if (fa.extension() == ".json") {
            report["results"][name] = compareBench(fa, fb);
            return;
        }
        const auto r = compareImages(fa, fb, out / (fs::path(name).stem().string() + "_vergleich.bmp"));
        report["results"][name] = r;
        if (r.contains("error")) {
            log::warn("{:28} {}", name, r["error"].get<std::string>());
            ++differing;
            return;
        }
        // Temporal lighting leaves a little noise between identical runs (< 1 % of the pixels, mostly dark caves).
        const bool differs = r["changedPercent"].get<double>() > 1.0;
        differing += differs;
        log::info("{:28} mittl. Abw. {:6.2f}  geaendert {:6.2f}%  max {:3}  PSNR {:6.2f} dB  {}", name, r["meanAbsDiff"].get<double>(),
                  r["changedPercent"].get<double>(), r["maxDiff"].get<int>(), r["psnr"].get<double>(),
                  differs ? "UNTERSCHIED" : "gleich");
    };

    if (fs::is_directory(a) && fs::is_directory(b)) {
        std::set<std::string> names;
        for (const auto& e : fs::directory_iterator(a))
            if (e.path().extension() == ".bmp" || e.path().extension() == ".json") names.insert(e.path().filename().string());
        for (const auto& name : names) {
            if (!fs::exists(b / name)) {
                log::warn("{:28} fehlt in {}", name, b.string());
                continue;
            }
            if (name == "compare.json") continue;
            one(a / name, b / name, name);
        }
        for (const auto& e : fs::directory_iterator(b))
            if (!names.count(e.path().filename().string()) && (e.path().extension() == ".bmp" || e.path().extension() == ".json"))
                log::warn("{:28} nur in {}", e.path().filename().string(), b.string());
    } else {
        one(a, b, a.filename().string());
    }
    std::ofstream(out / "compare.json") << report.dump(2) << "\n";
    log::info("Vergleich: {} mit Unterschieden; Bilder und compare.json in {}", differing, out.string());
    return 0;
}

} // namespace game
