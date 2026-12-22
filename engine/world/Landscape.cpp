#include "world/Landscape.hpp"

#include "core/Hash.hpp"
#include "core/Log.hpp"
#include "world/Materials.hpp"
#include "world/Planet.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <mutex>
#include <numeric>
#include <stdexcept>
#include <thread>
#include <unordered_map>

namespace vox {

namespace {

float smooth01(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Soft window: 1 inside [lo, hi], fading over `soft` outside.
float window(vec3 w, float v) {
    if (w.z <= 0.0f) return v >= w.x && v <= w.y ? 1.0f : 0.0f;
    return smooth01(w.x - w.z, w.x, v) * (1.0f - smooth01(w.y, w.y + w.z, v));
}

vec3 readWindow(const nlohmann::json& j, const char* key, vec3 fallback) {
    if (!j.contains(key)) return fallback;
    const auto& a = j.at(key);
    return {a.at(0).get<float>(), a.at(1).get<float>(), a.size() > 2 ? a.at(2).get<float>() : fallback.z};
}

vec3 hexColor(const std::string& hex) {
    const vec3 lin = srgbHexToLinear(hex);
    auto enc = [](float c) { return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f; };
    return {enc(lin.r), enc(lin.g), enc(lin.b)};
}

// Lattice hash for the warp noise: one mixing step (hash2 costs four), the warp is evaluated for every column sample.
inline float latticeValue(i64 x, i64 z, u64 seed) {
    return hashToFloat(splitmix64(seed ^ (static_cast<u64>(x) * 0x9E3779B97F4A7C15ull) ^ (static_cast<u64>(z) * 0xC2B2AE3D27D4EB4Full)));
}

// 2D value noise in [-1, 1], feature size `scale` (meters).
float valueNoise(double x, double z, double scale, u64 seed) {
    const double gx = x / scale, gz = z / scale;
    const double fx = std::floor(gx), fz = std::floor(gz);
    const i64 ix = static_cast<i64>(fx), iz = static_cast<i64>(fz);
    float tx = static_cast<float>(gx - fx), tz = static_cast<float>(gz - fz);
    tx = tx * tx * (3.0f - 2.0f * tx);
    tz = tz * tz * (3.0f - 2.0f * tz);
    const float a = latticeValue(ix, iz, seed), b = latticeValue(ix + 1, iz, seed);
    const float c = latticeValue(ix, iz + 1, seed), d = latticeValue(ix + 1, iz + 1, seed);
    return glm::mix(glm::mix(a, b, tx), glm::mix(c, d, tx), tz) * 2.0f - 1.0f;
}

template <class F> void parallelRows(int rows, F&& f) {
    const int threads = std::max(1u, std::min(16u, std::thread::hardware_concurrency()));
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back([&, t] {
            for (int j = t; j < rows; j += threads) f(j);
        });
    for (auto& th : pool) th.join();
}

} // namespace

LandscapeMap::LandscapeMap(const nlohmann::json& def, const PlanetMap& planet, int seed) {
    const auto t0 = std::chrono::steady_clock::now();
    seed_ = hashCombine(static_cast<u64>(seed), 0x1A2D5CA9Eull);
    if (def.contains("salt")) seed_ = hashCombine(seed_, def["salt"].get<u64>());
    const bool rock = def.contains("salt"); // the rock map has no climate windows: all land counts in the statistics
    const std::string mapName = def.value("logName", std::string("Landscape"));
    size_ = planet.sizeMeters();
    n_ = std::max(8, static_cast<int>(std::lround(size_ / (def.value("cellKm", 6.0) * 1000.0))));
    cell_ = size_ / n_;
    if (def.contains("warp")) warpA_ = def["warp"].at(0).get<float>(), warpB_ = def["warp"].at(1).get<float>();
    const float jitter = def.value("jitter", 0.8f);
    const float spread = def.value("sizeSpread", 0.3f);
    const vec2 sizeRange(def.value("sizeRange", std::vector<float>{0.7f, 1.45f})[0],
                         def.value("sizeRange", std::vector<float>{0.7f, 1.45f})[1]);
    const vec2 border(def.value("border", std::vector<float>{250.0f, 1500.0f})[0],
                      def.value("border", std::vector<float>{250.0f, 1500.0f})[1]);
    const float cohesion = def.value("cohesion", 0.45f);
    // Provinces: every type has a smooth preference field (two octaves of value noise, ~provinceKm), so types gather in
    // large landscapes where one or two dominate, as in real natural regions, instead of an even patchwork.
    const double provinceM = def.value("provinceKm", 90.0) * 1000.0;
    const float contrast = def.value("provinceContrast", 2.5f);

    for (const auto& t : def.at("types")) {
        LandscapeType lt;
        lt.name = t.at("name").get<std::string>();
        lt.label = t.value("label", lt.name);
        lt.mapColor = hexColor(t.value("mapColor", std::string("#808080")));
        lt.weight = t.value("weight", 1.0f);
        lt.temperature = readWindow(t, "temperature", lt.temperature);
        lt.precipitation = readWindow(t, "precipitation", lt.precipitation);
        lt.elevation = readWindow(t, "elevation", lt.elevation);
        lt.seaTemperature = readWindow(t, "seaTemperature", lt.seaTemperature);
        lt.boundaryKm = readWindow(t, "boundaryKm", lt.boundaryKm);
        lt.boost = t.value("boost", lt.boost);
        lt.boostKm = t.value("boostKm", lt.boostKm);
        lt.size = t.value("size", 1.0f);
        lt.cohesion = t.value("cohesion", 1.0f);
        lt.effects = t;
        types_.push_back(std::move(lt));
    }
    if (types_.empty() || types_.size() > 255) throw std::runtime_error("landscapes: 1..255 types expected");
    const std::string fb = def.value("fallback", types_[0].name);
    fallback_ = -1;
    for (size_t i = 0; i < types_.size(); ++i)
        if (types_[i].name == fb) fallback_ = static_cast<int>(i);
    if (fallback_ < 0) throw std::runtime_error("landscapes: unknown fallback type " + fb);

    // Pass 1: seed positions, weights and the character each seed draws from its own climate.
    const size_t count = static_cast<size_t>(n_) * n_;
    seeds_.resize(count);
    std::vector<float> baseS(count), cT(count), cP(count), cE(count), cS(count), cB(count);
    std::vector<u8> drawn(count), covered(count, 0); // covered: some type besides the fallback suits the climate
    const int T = typeCount();
    auto suit = [&](int t, size_t k) {
        const LandscapeType& lt = types_[t];
        const float f = window(lt.temperature, cT[k]) * window(lt.precipitation, cP[k]) * window(lt.elevation, cE[k]) *
                        window(lt.seaTemperature, cS[k]) * window(lt.boundaryKm, cB[k]);
        return lt.boost == 1.0f ? f : f * glm::mix(lt.boost, 1.0f, smooth01(lt.boostKm * 0.5f, lt.boostKm, cB[k]));
    };
    parallelRows(n_, [&](int j) {
        std::vector<float> w(T);
        for (int i = 0; i < n_; ++i) {
            const size_t k = static_cast<size_t>(i) + static_cast<size_t>(j) * n_;
            const u64 h = hash2(i, j, seed_);
            Seed& s = seeds_[k];
            s.x = static_cast<float>((0.5 + jitter * (hashToFloat(hashCombine(h, 1)) - 0.5)) * cell_);
            s.z = static_cast<float>((0.5 + jitter * (hashToFloat(hashCombine(h, 2)) - 0.5)) * cell_);
            // Roughly normal (sum of three uniforms) -> log-normal seed weight.
            const float g = (hashToFloat(hashCombine(h, 3)) + hashToFloat(hashCombine(h, 4)) + hashToFloat(hashCombine(h, 5)) - 1.5f) * 2.0f;
            baseS[k] = std::exp(spread * g);
            s.border = border.x * std::pow(border.y / border.x, hashToFloat(hashCombine(h, 6)));
            const double px = i * cell_ + s.x, pz = j * cell_ + s.z;
            const PlanetMap::ClimateSample c = planet.climateAt(px, pz);
            cT[k] = c.tempMean, cP[k] = c.precip, cE[k] = planet.elevationAt(px, pz);
            cS[k] = c.tempMean + planet.lapseRate() * c.elevation;
            const int N = planet.width();
            cB[k] = planet.boundaryDistanceKm(((static_cast<int>(px / planet.cellMeters()) % N) + N) % N,
                                              ((static_cast<int>(pz / planet.cellMeters()) % N) + N) % N);
            int pick = fallback_;
            if (cE[k] >= 0.0f) {
                float sum = 0.0f;
                for (int t = 0; t < T; ++t) {
                    w[t] = types_[t].weight * suit(t, k);
                    if (w[t] <= 0.0f) continue;
                    if (t != fallback_ && (rock || types_[t].temperature.x > -99.0f)) covered[k] = 1;
                    const u64 ts = hashCombine(seed_, 0x9100 + t);
                    const float f = 0.7f * valueNoise(px, pz, provinceM, ts) + 0.3f * valueNoise(px, pz, provinceM * 0.33, ts + 1);
                    sum += w[t] *= std::exp(contrast * f);
                }
                if (sum > 0.0f) {
                    float r = hashToFloat(hashCombine(h, 7)) * sum;
                    for (int t = 0; t < T; ++t)
                        if ((r -= w[t]) < 0.0f || t == T - 1) {
                            pick = t;
                            break;
                        }
                }
            }
            drawn[k] = static_cast<u8>(pick);
        }
    });
    // Pass 2: cohesion. A seed may take over the character of its strongest neighbour (largest weight), if that
    // character suits its climate -> clusters of one character, so region sizes spread widely.
    parallelRows(n_, [&](int j) {
        for (int i = 0; i < n_; ++i) {
            const size_t k = static_cast<size_t>(i) + static_cast<size_t>(j) * n_;
            int type = drawn[k];
            if (cE[k] >= 0.0f) {
                size_t best = k;
                for (int dj = -1; dj <= 1; ++dj)
                    for (int di = -1; di <= 1; ++di) {
                        const size_t o = static_cast<size_t>((i + di + n_) % n_) + static_cast<size_t>((j + dj + n_) % n_) * n_;
                        if (baseS[o] > baseS[best]) best = o;
                    }
                const int other = drawn[best];
                if (best != k && cE[best] >= 0.0f && other != type &&
                    hashToFloat(hashCombine(hash2(i, j, seed_), 8)) < cohesion * types_[other].cohesion && suit(other, k) > 0.25f)
                    type = other;
            }
            Seed& s = seeds_[k];
            s.type = static_cast<u8>(type);
            s.invS = 1.0f / std::clamp(baseS[k] * types_[type].size, sizeRange.x, sizeRange.y);
        }
    });

    // Statistics over the land where the types have a climate window (elsewhere everything is the fallback): share per
    // type and sizes of connected regions of one type (4-neighbours).
    {
        std::vector<int> parent(count);
        std::iota(parent.begin(), parent.end(), 0);
        auto find = [&](int a) {
            while (parent[a] != a) a = parent[a] = parent[parent[a]];
            return a;
        };
        std::vector<size_t> perType(T, 0);
        size_t land = 0;
        for (int j = 0; j < n_; ++j)
            for (int i = 0; i < n_; ++i) {
                const size_t k = static_cast<size_t>(i) + static_cast<size_t>(j) * n_;
                if (cE[k] < 0.0f || !covered[k]) continue;
                ++land, ++perType[seeds_[k].type];
                for (const ivec2 d : {ivec2(1, 0), ivec2(0, 1)}) {
                    const size_t o = static_cast<size_t>((i + d.x) % n_) + static_cast<size_t>((j + d.y) % n_) * n_;
                    if (cE[o] >= 0.0f && covered[o] && seeds_[o].type == seeds_[k].type)
                        parent[find(static_cast<int>(k))] = find(static_cast<int>(o));
                }
            }
        std::unordered_map<int, int> sizes;
        for (size_t k = 0; k < count; ++k)
            if (cE[k] >= 0.0f && covered[k]) ++sizes[find(static_cast<int>(k))];
        std::vector<float> km;
        for (const auto& [root, c] : sizes) km.push_back(static_cast<float>(std::sqrt(c * cell_ * cell_) / 1000.0));
        std::sort(km.begin(), km.end());
        auto q = [&](float f) { return km.empty() ? 0.0f : km[std::min(km.size() - 1, static_cast<size_t>(f * km.size()))]; };
        std::string shares;
        for (int t = 0; t < T; ++t)
            if (perType[t] > 0) shares += std::format("{} {:.1f} %, ", types_[t].name, 100.0 * perType[t] / std::max<size_t>(land, 1));
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        log::info("{} map: {} regions where types have a climate ({} seeds of {:.1f} km, {:.2f} s); size (sqrt area) p10 {:.0f} km, "
                  "median {:.0f} km, p90 {:.0f} km, p99 {:.0f} km, max {:.0f} km", mapName, km.size(), land, cell_ / 1000.0, secs, q(0.1f),
                  q(0.5f), q(0.9f), q(0.99f), km.empty() ? 0.0f : km.back());
        log::info("{} shares there: {}", mapName, shares);
    }
}

const LandscapeMap::Seed& LandscapeMap::seedAt(i64 i, i64 j) const {
    i %= n_, j %= n_;
    if (i < 0) i += n_;
    if (j < 0) j += n_;
    return seeds_[static_cast<size_t>(i) + static_cast<size_t>(j) * n_];
}

LandMix LandscapeMap::at(double x, double z) const {
    // Warped position: borders meander at several scales instead of running straight between seeds.
    const double C = cell_;
    const double qx = x + C * (warpA_ * valueNoise(x, z, 1.5 * C, seed_ + 11) + warpB_ * valueNoise(x, z, 0.3 * C, seed_ + 13));
    const double qz = z + C * (warpA_ * valueNoise(x, z, 1.5 * C, seed_ + 12) + warpB_ * valueNoise(x, z, 0.3 * C, seed_ + 14));
    const i64 gi = static_cast<i64>(std::floor(qx / C)), gj = static_cast<i64>(std::floor(qz / C));
    // Four nearest seeds by weighted distance.
    struct Near {
        float d;
        u32 idx;
        const Seed* s;
    };
    Near best[4] = {{1e30f, 0, nullptr}, {1e30f, 0, nullptr}, {1e30f, 0, nullptr}, {1e30f, 0, nullptr}};
    for (i64 dj = -2; dj <= 2; ++dj)
        for (i64 di = -2; di <= 2; ++di) {
            const i64 ci = gi + di, cj = gj + dj;
            const Seed& s = seedAt(ci, cj);
            const double dx = ci * C + s.x - qx, dz = cj * C + s.z - qz;
            const float d2 = static_cast<float>(dx * dx + dz * dz) * s.invS * s.invS; // squared weighted distance
            if (d2 >= best[3].d) continue;
            const float d = d2;
            int k = 3;
            while (k > 0 && best[k - 1].d > d) best[k] = best[k - 1], --k;
            i64 wi = ci % n_, wj = cj % n_;
            if (wi < 0) wi += n_;
            if (wj < 0) wj += n_;
            best[k] = {d, static_cast<u32>(wi + wj * n_), &s};
        }
    // Each other seed blends in over its own border width (one-sided, so a region with a wide border reaches far into
    // its neighbours); seeds of the same character merge (no border between them).
    for (Near& b : best) b.d = std::sqrt(b.d);
    LandMix m;
    m.region = best[0].idx;
    float tw[4] = {0, 0, 0, 0};
    u8 tt[4] = {0, 0, 0, 0};
    int nt = 0;
    for (const Near& b : best) {
        if (!b.s) continue;
        const float w = 1.0f - smooth01(0.0f, b.s->border, b.d - best[0].d);
        if (w <= 0.0f) continue;
        int k = 0;
        while (k < nt && tt[k] != b.s->type) ++k;
        if (k == nt) tt[nt] = b.s->type, tw[nt++] = 0.0f;
        tw[k] = std::max(tw[k], w);
    }
    // Strongest three, normalized.
    for (int i = 0; i < nt; ++i)
        for (int j = i + 1; j < nt; ++j)
            if (tw[j] > tw[i]) std::swap(tw[i], tw[j]), std::swap(tt[i], tt[j]);
    m.n = std::min(nt, 3);
    float sum = 0.0f;
    for (int i = 0; i < m.n; ++i) sum += tw[i];
    for (int i = 0; i < m.n; ++i) m.type[i] = tt[i], m.w[i] = tw[i] / sum;
    return m;
}

std::shared_ptr<const LandscapeMap> sharedLandscapes(const nlohmann::json& def, const nlohmann::json& planetDef,
                                                     const std::shared_ptr<const PlanetMap>& planet, int seed) {
    if (!planet || !def.is_object() || !def.value("enabled", true)) return nullptr;
    static std::mutex mutex;
    static std::unordered_map<std::string, std::weak_ptr<const LandscapeMap>> cache;
    const std::string key = def.dump() + "#" + planetDef.dump() + "#" + std::to_string(seed);
    std::lock_guard lock(mutex);
    if (auto it = cache.find(key); it != cache.end())
        if (auto p = it->second.lock()) return p;
    auto p = std::make_shared<const LandscapeMap>(def, *planet, seed);
    cache[key] = p;
    return p;
}

} // namespace vox
