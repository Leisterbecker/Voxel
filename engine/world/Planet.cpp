#include "world/Planet.hpp"

#include "core/Hash.hpp"
#include "core/Log.hpp"
#include "world/Noise.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <future>
#include <thread>

namespace vox {

namespace {

constexpr double PI = 3.14159265358979323846;

float smooth(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
float sq(float x) { return x * x; }

// Runs f(j0, j1) over row ranges on all cores.
template <class F> void parallelRows(int rows, F&& f) {
    const int n = std::max(1u, std::thread::hardware_concurrency());
    std::vector<std::future<void>> jobs;
    for (int t = 0; t < n; ++t) {
        const int j0 = rows * t / n, j1 = rows * (t + 1) / n;
        jobs.push_back(std::async(std::launch::async, [&, j0, j1] { f(j0, j1); }));
    }
    for (auto& j : jobs) j.get();
}

// Fills `out` (w*h) with seamless torus noise; positions in meters, optionally displaced by warp fields (cells * scale).
void torusField(const NoiseField& n, int w, int h, double cell, std::vector<float>& out, const std::vector<float>* wx = nullptr,
                const std::vector<float>* wz = nullptr, double warpScale = 0.0) {
    out.resize(static_cast<size_t>(w) * h);
    parallelRows(h, [&](int j0, int j1) {
        std::vector<double> xs(w), zs(w);
        for (int j = j0; j < j1; ++j) {
            for (int i = 0; i < w; ++i) {
                const size_t k = static_cast<size_t>(j) * w + i;
                xs[i] = (i + (wx ? (*wx)[k] * warpScale : 0.0)) * cell, zs[i] = (j + (wz ? (*wz)[k] * warpScale : 0.0)) * cell;
            }
            n.torus2D(out.data() + static_cast<size_t>(j) * w, w, xs.data(), zs.data(), w * cell, h * cell);
        }
    });
}

// Separable box blur on the torus, `passes` times (approximates a Gaussian).
void blurTorus(std::vector<float>& f, int w, int h, int r, int passes) {
    std::vector<float> tmp(f.size());
    const float inv = 1.0f / (2 * r + 1);
    for (int p = 0; p < passes; ++p) {
        parallelRows(h, [&](int j0, int j1) {
            for (int j = j0; j < j1; ++j) {
                const float* row = f.data() + static_cast<size_t>(j) * w;
                float s = 0;
                for (int k = -r; k <= r; ++k) s += row[((k % w) + w) % w];
                for (int i = 0; i < w; ++i) {
                    tmp[static_cast<size_t>(j) * w + i] = s * inv;
                    s += row[(i + r + 1) % w] - row[((i - r) % w + w) % w];
                }
            }
        });
        parallelRows(w, [&](int i0, int i1) {
            for (int i = i0; i < i1; ++i) {
                float s = 0;
                for (int k = -r; k <= r; ++k) s += tmp[static_cast<size_t>(((k % h) + h) % h) * w + i];
                for (int j = 0; j < h; ++j) {
                    f[static_cast<size_t>(j) * w + i] = s * inv;
                    s += tmp[static_cast<size_t>((j + r + 1) % h) * w + i] - tmp[static_cast<size_t>(((j - r) % h + h) % h) * w + i];
                }
            }
        });
    }
}

// Quantile of a field (approximate, from a strided sample).
float quantile(const std::vector<float>& f, float q) {
    std::vector<float> s;
    for (size_t k = 0; k < f.size(); k += 7) s.push_back(f[k]);
    const size_t n = std::min(s.size() - 1, static_cast<size_t>(q * (s.size() - 1)));
    std::nth_element(s.begin(), s.begin() + static_cast<long>(n), s.end());
    return s[n];
}

u64 nameHash(const char* s) {
    u64 h = 1469598103934665603ull;
    for (; *s; ++s) h = (h ^ static_cast<u8>(*s)) * 1099511628211ull;
    return h;
}

nlohmann::json noiseDef(const nlohmann::json& def, const char* key, double frequency, int octaves, const char* type = "fbm") {
    nlohmann::json d = {{"type", type}, {"frequency", frequency}, {"octaves", octaves}, {"seed", static_cast<int>(nameHash(key) & 0xFFFF)}};
    if (def.contains("noise") && def["noise"].contains(key)) d.merge_patch(def["noise"][key]);
    d["base"] = "simplex"; // 4D-capable (torus)
    return d;
}

} // namespace

dvec2 PlanetMap::wrapDelta(dvec2 d) const {
    d.x -= std::round(d.x / w_) * w_;
    d.y -= std::round(d.y / h_) * h_;
    return d;
}

double PlanetMap::latitudeOfRow(double j) const {
    double u = j / h_;
    u -= std::floor(u);
    // sin(latitude) as a triangle wave: 0 at the equator (u = 0, 0.5), 1 at the north pole (0.25), -1 at the south pole.
    const double s = u < 0.25 ? 4.0 * u : (u < 0.75 ? 2.0 - 4.0 * u : 4.0 * u - 4.0);
    return std::asin(std::clamp(s, -1.0, 1.0)) * 180.0 / PI;
}

PlanetMap::PlanetMap(const nlohmann::json& def, int seed) {
    const auto t0 = std::chrono::steady_clock::now();
    enabled_ = def.value("enabled", false);
    cell_ = def.value("cellKm", 2.0) * 1000.0;
    w_ = h_ = std::max(64, static_cast<int>(def.value("sizeKm", 5000.0) * 1000.0 / cell_));
    const double km = cell_ / 1000.0; // km per cell
    const size_t N = static_cast<size_t>(w_) * h_;
    Rng rng(hash2(seed, 0x91A4E7, 0x5EED));

    // --- Plates: weighted Voronoi with warped borders.
    const int nPlates = std::clamp(def.value("plates", 16), 2, 250);
    for (int p = 0; p < nPlates; ++p) {
        Plate pl;
        pl.seed = dvec2(rng.uniform() * w_, rng.uniform() * h_);
        const double r = w_ * 0.12;
        pl.weight = rng.uniform() * rng.uniform() * r * r; // a few large plates, many small ones
        const float a = rng.range(0.0f, 6.2831853f), s = rng.range(0.3f, 1.0f);
        pl.velocity = vec2(std::cos(a), std::sin(a)) * s;
        pl.continental = false;
        plates_.push_back(pl);
    }
    std::vector<float> warpX, warpZ;
    {
        const double warpKm = def.value("plateWarpKm", 260.0);
        NoiseField nx(noiseDef(def, "plateWarpX", 1.0 / 1.3e6, 3), seed, 1.0f), nz(noiseDef(def, "plateWarpZ", 1.0 / 1.3e6, 3), seed + 17, 1.0f);
        torusField(nx, w_, h_, cell_, warpX);
        torusField(nz, w_, h_, cell_, warpZ);
        // A second, finer warp bends the borders on a smaller scale, so plates (and mountain belts) are not polygons.
        std::vector<float> fx, fz;
        const double fineKm = def.value("plateWarpFineKm", 80.0);
        torusField(NoiseField(noiseDef(def, "plateWarpFineX", 1.0 / 2.6e5, 3), seed, 1.0f), w_, h_, cell_, fx);
        torusField(NoiseField(noiseDef(def, "plateWarpFineZ", 1.0 / 2.6e5, 3), seed + 29, 1.0f), w_, h_, cell_, fz);
        for (size_t k = 0; k < N; ++k) {
            warpX[k] = static_cast<float>((warpX[k] * warpKm + fx[k] * fineKm) / km);
            warpZ[k] = static_cast<float>((warpZ[k] * warpKm + fz[k] * fineKm) / km);
        }
    }
    plate_.resize(N);
    parallelRows(h_, [&](int j0, int j1) {
        for (int j = j0; j < j1; ++j)
            for (int i = 0; i < w_; ++i) {
                const size_t k = static_cast<size_t>(i) + static_cast<size_t>(j) * w_;
                const dvec2 p(i + warpX[k], j + warpZ[k]);
                int best = 0;
                double bestD = 1e300;
                for (int q = 0; q < nPlates; ++q) {
                    const dvec2 d = wrapDelta(p - plates_[q].seed);
                    const double v = glm::dot(d, d) - plates_[q].weight;
                    if (v < bestD) bestD = v, best = q;
                }
                plate_[k] = static_cast<u8>(best);
            }
    });
    // Continental plates in random order until their area reaches the share.
    {
        std::vector<size_t> area(nPlates, 0);
        for (size_t k = 0; k < N; ++k) ++area[plate_[k]];
        std::vector<int> order(nPlates);
        for (int p = 0; p < nPlates; ++p) order[p] = p;
        for (int p = nPlates - 1; p > 0; --p) std::swap(order[p], order[static_cast<int>(rng.next() % (p + 1))]);
        const double share = def.value("continentalShare", 0.42);
        size_t acc = 0;
        for (int p : order) {
            if (acc >= share * N) break;
            plates_[p].continental = true;
            acc += area[p];
        }
    }

    // --- Crust: continents are not whole plates. A warped, many-octave noise shapes them; the continental plates only
    // add a broad, strongly blurred tendency (so their polygons don't show). Land above the quantile for the land share.
    crust_.resize(N);
    for (size_t k = 0; k < N; ++k) crust_[k] = plates_[plate_[k]].continental ? 0.5f : -0.5f;
    blurTorus(crust_, w_, h_, std::max(1, static_cast<int>(def.value("crustBlurKm", 300.0) / km / 2.0)), 3);
    {
        std::vector<float> n;
        torusField(NoiseField(noiseDef(def, "crust", 1.0 / 1.5e6, 7), seed, 1.0f), w_, h_, cell_, n, &warpX, &warpZ,
                   def.value("crustWarp", 1.3));
        const float amp = def.value("crustNoise", 1.0f), plateW = def.value("crustPlates", 0.55f);
        for (size_t k = 0; k < N; ++k) crust_[k] = plateW * crust_[k] + amp * n[k];
    }
    landLevel_ = quantile(crust_, 1.0f - def.value("landShare", 0.32f));

    // --- Plate borders: distance (chamfer transform on the torus) and the plate across the nearest border.
    std::vector<u8> other(N, 255);
    bdist_.assign(N, 1e9f);
    for (int j = 0; j < h_; ++j)
        for (int i = 0; i < w_; ++i) {
            const size_t k = index(i, j);
            for (const ivec2 o : {ivec2(1, 0), ivec2(-1, 0), ivec2(0, 1), ivec2(0, -1)})
                if (const u8 q = plate_[index(i + o.x, j + o.y)]; q != plate_[k]) {
                    other[k] = q;
                    bdist_[k] = 0.0f;
                    break;
                }
        }
    for (int iter = 0; iter < 2; ++iter) {
        auto relax = [&](size_t k, size_t n, float cost) {
            if (bdist_[n] + cost < bdist_[k] && plate_[n] == plate_[k]) bdist_[k] = bdist_[n] + cost, other[k] = other[n];
        };
        for (int j = 0; j < h_; ++j)
            for (int i = 0; i < w_; ++i) {
                const size_t k = index(i, j);
                relax(k, index(i - 1, j), 1.0f), relax(k, index(i, j - 1), 1.0f);
                relax(k, index(i - 1, j - 1), 1.4142f), relax(k, index(i + 1, j - 1), 1.4142f);
            }
        for (int j = h_ - 1; j >= 0; --j)
            for (int i = w_ - 1; i >= 0; --i) {
                const size_t k = index(i, j);
                relax(k, index(i + 1, j), 1.0f), relax(k, index(i, j + 1), 1.0f);
                relax(k, index(i + 1, j + 1), 1.4142f), relax(k, index(i - 1, j + 1), 1.4142f);
            }
    }
    conv_.resize(N);
    for (size_t k = 0; k < N; ++k) {
        bdist_[k] *= static_cast<float>(km);
        const int a = plate_[k], b = other[k];
        if (b == 255) {
            conv_[k] = 0.0f;
            continue;
        }
        const dvec2 n = glm::normalize(wrapDelta(plates_[b].seed - plates_[a].seed));
        conv_[k] = std::clamp(static_cast<float>(glm::dot(dvec2(plates_[a].velocity - plates_[b].velocity), n)) * 0.5f, -1.0f, 1.0f);
    }

    // --- Elevation.
    const float oceanDepth = def.value("oceanDepth", 4200.0f), shelfDepth = def.value("shelfDepth", 120.0f);
    const float lowland = def.value("lowland", 220.0f);
    const auto& mt = def.contains("mountains") ? def["mountains"] : nlohmann::json::object();
    const float mHeight = mt.value("height", 5200.0f), ridgeKm = mt.value("ridgeKm", 45.0f), upliftKm = mt.value("upliftKm", 260.0f);
    const float plateau = mt.value("plateau", 0.42f), foothills = mt.value("foothills", 0.12f);
    const float arcHeight = def.value("arcHeight", 3400.0f), arcKm = def.value("arcKm", 30.0f);
    const float trenchDepth = def.value("trenchDepth", 2600.0f), trenchKm = def.value("trenchKm", 55.0f);
    const float riftDepth = def.value("riftDepth", 700.0f), riftKm = def.value("riftKm", 45.0f);
    const float ridgeHeight = def.value("oceanRidgeHeight", 2000.0f), ridgeOceanKm = def.value("oceanRidgeKm", 90.0f);
    std::vector<float> nLow, nRidged, nDetail, nArc;
    torusField(NoiseField(noiseDef(def, "lowland", 1.0 / 4.0e5, 4), seed, 1.0f), w_, h_, cell_, nLow);
    torusField(NoiseField(noiseDef(def, "ridges", 1.0 / 9.0e4, 5, "ridged"), seed, 1.0f), w_, h_, cell_, nRidged);
    torusField(NoiseField(noiseDef(def, "detail", 1.0 / 6.0e4, 5), seed, 1.0f), w_, h_, cell_, nDetail);
    torusField(NoiseField(noiseDef(def, "arcs", 1.0 / 1.2e5, 3), seed, 1.0f), w_, h_, cell_, nArc);
    std::vector<float> nHigh, nSeg, base(N);
    torusField(NoiseField(noiseDef(def, "segments", 1.0 / 5.0e5, 3), seed, 1.0f), w_, h_, cell_, nSeg);
    torusField(NoiseField(noiseDef(def, "highland", 1.0 / 1.1e6, 4), seed, 1.0f), w_, h_, cell_, nHigh);
    const float highland = def.value("highland", 1300.0f), highlandFrom = def.value("highlandFrom", 0.55f);
    elev_.resize(N);
    parallelRows(h_, [&](int j0, int j1) {
        for (int j = j0; j < j1; ++j)
            for (int i = 0; i < w_; ++i) {
                const size_t k = static_cast<size_t>(i) + static_cast<size_t>(j) * w_;
                const float c = crust_[k];
                const float cw = smooth(landLevel_ - 0.05f, landLevel_ + 0.05f, c);
                // Base: continental lowland or sea floor with shelves.
                const float land = lowland * (0.55f + 0.9f * (nLow[k] * 0.5f + 0.5f));
                const float floorD = -oceanDepth * (0.85f + 0.15f * nLow[k]);
                const float sea = glm::mix(floorD, -shelfDepth, smooth(landLevel_ - 0.28f, landLevel_ - 0.03f, c));
                float e = glm::mix(sea, land, cw);
                // Highlands inside continents: broad uplifted blocks and worn-down old ranges (not tied to plates).
                const float hl = smooth(highlandFrom, 1.0f, nHigh[k] * 0.5f + 0.5f);
                e += cw * hl * highland * (0.75f + 0.5f * (nRidged[k] * 0.5f + 0.5f));
                base[k] = e;
                e = 0.0f; // tectonic term, blurred below so nearest-border switches leave no seams
                // Tectonics at the nearest plate border.
                const float cv = conv_[k], d = bdist_[k];
                const int a = plate_[k], b = other[k];
                if (b != 255) {
                    const u64 pair = hash2(std::min(a, b), std::max(a, b), static_cast<u64>(seed) ^ 0x0A6E);
                    const float age = hashToFloat(pair); // 0 young .. 1 old orogen
                    const bool otherCont = plates_[b].continental;
                    // Belts vary along the border (segments, gaps, saddles) instead of following it as one straight wall.
                    const float along = 0.25f + 0.75f * smooth(-0.6f, 0.6f, nSeg[k]);
                    if (cv > 0.08f) {
                        const float kc = smooth(0.08f, 0.55f, cv) * along;
                        if (cw > 0.05f) { // continental side: mountain belt with a wide rise behind it
                            const float youth = 1.0f - 0.7f * age, wsc = 1.0f + age;
                            const float ridge = std::exp(-sq((d - ridgeKm * 0.7f * wsc) / (ridgeKm * wsc)));
                            const float rise = plateau * (1.0f - smooth(ridgeKm * 0.5f, upliftKm * wsc, d));
                            const float hills = foothills * (1.0f - smooth(0.0f, upliftKm * 1.7f * wsc, d));
                            const float rough = 0.5f + 0.5f * nRidged[k] * (1.0f - 0.5f * age);
                            e += mHeight * kc * youth * (ridge * rough + rise + hills) * cw;
                        }
                        if (cw < 0.95f) {
                            if (otherCont) {
                                e -= trenchDepth * kc * std::exp(-sq(d / trenchKm)) * (1.0f - cw); // ocean under continent
                            } else if (a < b) {
                                const float arc = std::exp(-sq((d - arcKm) / arcKm)) * std::max(0.0f, 0.35f + 0.65f * nArc[k]);
                                e += arcHeight * kc * arc * (1.0f - cw); // island arc on the overriding plate
                            } else {
                                e -= trenchDepth * kc * std::exp(-sq(d / trenchKm)) * (1.0f - cw);
                            }
                        }
                    } else if (cv < -0.08f) {
                        const float kd = smooth(0.08f, 0.55f, -cv);
                        e -= riftDepth * kd * std::exp(-sq(d / riftKm)) * cw;                // rift valley
                        e += ridgeHeight * kd * std::exp(-sq(d / ridgeOceanKm)) * (1.0f - cw); // mid-ocean ridge
                    }
                }
                elev_[k] = e;
            }
    });
    blurTorus(elev_, w_, h_, std::max(1, static_cast<int>(def.value("tectonicBlurKm", 8.0) / km)), 2);
    for (size_t k = 0; k < N; ++k) {
        float e = base[k] + elev_[k];
        e += nDetail[k] * (60.0f + 0.12f * std::abs(e)) * (e > 0 ? 1.0f : 0.5f); // detail: rougher in high terrain
        elev_[k] = e;
    }
    std::vector<float>().swap(base);
    // Hotspots: chains of volcanic islands along the plate motion, older (lower) downstream.
    {
        const int nHot = def.value("hotspots", 8);
        const float hotH = def.value("hotspotHeight", 5200.0f), hotKm = def.value("hotspotKm", 22.0f);
        for (int s = 0; s < nHot; ++s) {
            const dvec2 p0(rng.uniform() * w_, rng.uniform() * h_);
            const int pl = plate_[index(static_cast<int>(p0.x), static_cast<int>(p0.y))];
            const vec2 dir = -glm::normalize(plates_[pl].velocity + vec2(1e-4f));
            const int count = rng.rangeInt(4, 9);
            for (int q = 0; q < count; ++q) {
                const dvec2 c = p0 + dvec2(dir) * (q * 70.0 / km) + dvec2(rng.range(-6.0f, 6.0f), rng.range(-6.0f, 6.0f)) / km;
                const float hq = hotH * std::pow(0.8f, static_cast<float>(q)) * rng.range(0.7f, 1.1f);
                const int r = static_cast<int>(hotKm * 3.0f / km) + 1;
                for (int dj = -r; dj <= r; ++dj)
                    for (int di = -r; di <= r; ++di) {
                        const int ci = static_cast<int>(std::floor(c.x)) + di, cj = static_cast<int>(std::floor(c.y)) + dj;
                        const float dist = static_cast<float>(glm::length(dvec2(ci, cj) - c) * km);
                        float& e = elev_[index(ci, cj)];
                        e = std::max(e, e + hq * std::exp(-sq(dist / hotKm)));
                    }
            }
        }
    }

    // --- Start region: temperate hill country near the start latitude.
    {
        const double lat0 = def.value("startLatitude", 50.0);
        float best = -1e30f;
        for (int j = 0; j < h_; ++j) {
            const double lat = latitudeOfRow(j);
            if (std::abs(lat - lat0) > 3.0) continue;
            for (int i = 0; i < w_; i += 2) {
                const float e = elev_[index(i, j)];
                if (e < 80.0f || e > 700.0f) continue;
                float hi = e, lo = e;
                bool coast = false;
                for (int k = 0; k < 16; ++k) {
                    const double ang = k * PI / 8, rr = (k % 2 ? 40.0 : 15.0) / km;
                    const float q = elev_[index(i + static_cast<int>(std::cos(ang) * rr), j + static_cast<int>(std::sin(ang) * rr))];
                    hi = std::max(hi, q), lo = std::min(lo, q);
                    if (q < 5.0f) coast = true;
                }
                if (coast || hi > 1400.0f) continue;
                const float relief = hi - lo; // some hills, but no mountains
                const float score = -std::abs(static_cast<float>(lat - lat0)) * 40.0f - std::abs(e - 300.0f) * 0.2f -
                                    std::abs(relief - 250.0f) * 0.3f + hashToFloat(hash2(i, j, 0x57A7)) * 20.0f;
                if (score > best) best = score, start_ = ivec2(i, j);
            }
        }
        if (best < -1e29f) log::warn("Planet: no temperate hill country near {:.0f} degrees, start at the origin", lat0);
    }

    // --- Statistics.
    size_t landCells = 0, a2 = 0, a4 = 0;
    stats_.maxElevation = -1e9f, stats_.minElevation = 1e9f;
    for (size_t k = 0; k < N; ++k) {
        const float e = elev_[k];
        landCells += e > 0.0f, a2 += e > 2000.0f, a4 += e > 4000.0f;
        stats_.maxElevation = std::max(stats_.maxElevation, e), stats_.minElevation = std::min(stats_.minElevation, e);
    }
    stats_.landShare = static_cast<float>(landCells) / N;
    stats_.above2000 = static_cast<float>(a2) / N, stats_.above4000 = static_cast<float>(a4) / N;
    stats_.buildSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    log::info("Planet {}x{} km ({} m cells, {} plates): land {:.0f} %, >2000 m {:.1f} %, >4000 m {:.2f} %, {:.0f}..{:.0f} m, "
              "start cell {},{} at {:.1f} deg ({:.0f} m); built in {:.1f} s",
              static_cast<int>(w_ * km), static_cast<int>(h_ * km), static_cast<int>(cell_), nPlates, stats_.landShare * 100.0f,
              stats_.above2000 * 100.0f, stats_.above4000 * 100.0f, stats_.minElevation, stats_.maxElevation, start_.x, start_.y,
              latitudeOfRow(start_.y), elev_[index(start_.x, start_.y)], stats_.buildSeconds);
}

float PlanetMap::elevationAt(double xMeters, double zMeters) const {
    // Catmull-Rom over 4x4 cells: smooth enough that the 1-2 km grid leaves no facets.
    const double gx = xMeters / cell_ - 0.5, gz = zMeters / cell_ - 0.5;
    const double fx = std::floor(gx), fz = std::floor(gz);
    const int ix = static_cast<int>(fx), iz = static_cast<int>(fz);
    const float tx = static_cast<float>(gx - fx), tz = static_cast<float>(gz - fz);
    auto cr = [](float p0, float p1, float p2, float p3, float t) {
        return p1 + 0.5f * t * (p2 - p0 + t * (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3 + t * (3.0f * (p1 - p2) + p3 - p0)));
    };
    float rows[4];
    for (int r = 0; r < 4; ++r) {
        const int j = iz - 1 + r;
        rows[r] = cr(elev_[index(ix - 1, j)], elev_[index(ix, j)], elev_[index(ix + 1, j)], elev_[index(ix + 2, j)], tx);
    }
    return cr(rows[0], rows[1], rows[2], rows[3], tz);
}

std::vector<u32> PlanetMap::render(const std::string& layer, int size, int* outHeight) const {
    const int W = size, H = std::max(1, size * h_ / w_);
    if (outHeight) *outHeight = H;
    std::vector<u32> img(static_cast<size_t>(W) * H);
    auto pack = [](vec3 c) {
        auto u = [](float v) { return static_cast<u32>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
        return u(c.r) | (u(c.g) << 8) | (u(c.b) << 16) | (255u << 24);
    };
    auto ramp = [](const vec4* stops, int n, float v) {
        if (v <= stops[0].w) return vec3(stops[0]);
        for (int k = 1; k < n; ++k)
            if (v <= stops[k].w) return glm::mix(vec3(stops[k - 1]), vec3(stops[k]), (v - stops[k - 1].w) / (stops[k].w - stops[k - 1].w));
        return vec3(stops[n - 1]);
    };
    static const vec4 SEA[] = {{0.05f, 0.10f, 0.30f, -6000}, {0.10f, 0.25f, 0.55f, -3000}, {0.30f, 0.55f, 0.80f, -150}, {0.45f, 0.70f, 0.85f, 0}};
    static const vec4 LAND[] = {{0.30f, 0.55f, 0.28f, 0},     {0.55f, 0.68f, 0.35f, 400},  {0.78f, 0.72f, 0.45f, 1200},
                                {0.62f, 0.48f, 0.34f, 2500}, {0.55f, 0.50f, 0.48f, 3800}, {0.96f, 0.96f, 0.98f, 5000}};
    parallelRows(H, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y)
            for (int x = 0; x < W; ++x) {
                const int i = x * w_ / W, j = y * h_ / H;
                const size_t k = index(i, j);
                vec3 c;
                if (layer == "plates") {
                    const u64 hs = hash2(plate_[k], 7, 0xC010);
                    const vec3 base(hashToFloat(hs), hashToFloat(hashCombine(hs, 1)), hashToFloat(hashCombine(hs, 2)));
                    c = plates_[plate_[k]].continental ? 0.45f + 0.45f * base : 0.1f + 0.3f * base;
                    if (bdist_[k] < 2.5f * cell_ / 1000.0f)
                        c = conv_[k] > 0.08f ? vec3(0.9f, 0.15f, 0.1f) : (conv_[k] < -0.08f ? vec3(0.2f, 0.4f, 1.0f) : vec3(0.85f));
                    if (std::abs(crust_[k] - landLevel_) < 0.012f) c = vec3(0.0f);
                } else if (layer == "crust") {
                    c = vec3(std::clamp(crust_[k] * 0.8f + 0.2f, 0.0f, 1.0f));
                    if (std::abs(crust_[k] - landLevel_) < 0.012f) c = vec3(0.9f, 0.2f, 0.1f);
                } else { // height with hillshade from the north-west
                    const float e = elev_[k];
                    c = e < 0.0f ? ramp(SEA, 4, e) : ramp(LAND, 6, e);
                    const float dx = elev_[index(i + 1, j)] - elev_[index(i - 1, j)];
                    const float dz = elev_[index(i, j + 1)] - elev_[index(i, j - 1)];
                    const float shade = std::clamp(1.0f - (dx + dz) / static_cast<float>(cell_) * 2.5f, 0.6f, 1.3f);
                    c *= e < 0.0f ? 1.0f : shade;
                }
                // Latitude lines every 30 degrees, equator brighter; start region marked.
                const double la = latitudeOfRow(j), lb = latitudeOfRow(j + static_cast<double>(h_) / H);
                if (std::floor(la / 30.0) != std::floor(lb / 30.0) || la * lb < 0) c = glm::mix(c, vec3(1.0f), la * lb < 0 ? 0.6f : 0.35f);
                if (std::abs(i - start_.x) < 2 * w_ / W + 2 && std::abs(j - start_.y) < 2 * h_ / H + 2) c = vec3(1.0f, 0.0f, 1.0f);
                img[static_cast<size_t>(y) * W + x] = pack(c);
            }
    });
    return img;
}

} // namespace vox
