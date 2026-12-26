#include "world/Planet.hpp"

#include "core/Hash.hpp"
#include "core/Log.hpp"
#include "world/Noise.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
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
        // Seaways (D-G38): old rifts along the zero lines of a broad field split the land into several continents and
        // leave straits, gulfs and inland seas; their depth varies, so some stay land bridges.
        if (const auto sw = def.value("seaways", nlohmann::json::object()); sw.value("depth", 0.0f) > 0.0f) {
            std::vector<float> line, open;
            torusField(NoiseField(noiseDef(sw, "line", 1.0 / (sw.value("scaleKm", 1500.0) * 1000.0), 4), seed + 79, 1.0f), w_, h_, cell_, line, &warpX, &warpZ, 0.6);
            torusField(NoiseField(noiseDef(sw, "open", 1.0 / 7.0e5, 2), seed + 83, 1.0f), w_, h_, cell_, open);
            const float depth = sw.value("depth", 0.0f), width = sw.value("width", 0.09f), bridges = sw.value("bridges", -0.15f);
            for (size_t k = 0; k < N; ++k) crust_[k] -= depth * std::exp(-sq(line[k] / width)) * smooth(bridges - 0.3f, bridges + 0.3f, open[k]);
        }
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
    // Interior ranges (D-G20 feedback): old, worn-down mountain belts inside continents, away from plate borders
    // (Appalachians, Urals, central European uplands) - without them the land was lowland plus a few border chains.
    const auto& ir = def.contains("interiorRanges") ? def["interiorRanges"] : nlohmann::json::object();
    const float irHeight = ir.value("height", 0.0f), irShare = ir.value("share", 0.35f);
    std::vector<float> nIrMask, nIrRidge;
    if (irHeight > 0.0f) {
        torusField(NoiseField(noiseDef(ir, "mask", 1.0 / ir.value("maskKm", 700.0) / 1000.0, 3), seed + 41, 1.0f), w_, h_, cell_, nIrMask);
        // Long ridged noise: its crests are connected lines -> elongated belts with side ridges, not blobs.
        torusField(NoiseField(noiseDef(ir, "ridges", 1.0 / ir.value("ridgeKm", 350.0) / 1000.0, 4, "ridged"), seed + 43, 1.0f), w_, h_,
                   cell_, nIrRidge);
    }
    // Inland belts (D-G38): young mountain chains in the middle of plates, raised by far-off collisions and old sutures
    // (Tian Shan, Altai, Rocky Mountains), so high ranges are not bound to today's plate borders. They follow the zero lines
    // of a broad field: long and winding, with branches where two lines meet, high stretches, passes and gaps.
    const auto& ib = def.contains("inlandBelts") ? def["inlandBelts"] : nlohmann::json::object();
    const float ibHeight = ib.value("height", 0.0f), ibWidth = ib.value("width", 0.05f), ibShare = ib.value("share", 0.5f), ibFoot = ib.value("foothills", 0.22f);
    std::vector<float> nIbLine, nIbHigh;
    if (ibHeight > 0.0f) {
        torusField(NoiseField(noiseDef(ib, "line", 1.0 / (ib.value("scaleKm", 1300.0) * 1000.0), 3), seed + 89, 1.0f), w_, h_, cell_, nIbLine, &warpX, &warpZ, 0.5);
        torusField(NoiseField(noiseDef(ib, "high", 1.0 / 5.5e5, 3), seed + 97, 1.0f), w_, h_, cell_, nIbHigh);
    }
    // Splinters between big plates would rise as one block from border to border: the smaller the plate, the weaker its belts.
    std::vector<float> plateSize(nPlates, 1.0f);
    if (const float full = def.value("smallPlateShare", 0.0f); full > 0.0f) {
        std::vector<size_t> area(nPlates, 0);
        for (size_t k = 0; k < N; ++k) ++area[plate_[k]];
        for (int p = 0; p < nPlates; ++p) plateSize[p] = 0.12f + 0.88f * smooth(0.0f, full, static_cast<float>(area[p]) / static_cast<float>(N));
    }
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
                if (irHeight > 0.0f) {
                    const float m = smooth(1.0f - 2.0f * irShare, 1.0f - irShare, nIrMask[k] * 0.5f + 0.5f);
                    const float rg = nIrRidge[k] * 0.5f + 0.5f, fine = nRidged[k] * 0.5f + 0.5f;
                    e += cw * m * irHeight * (0.08f + 0.92f * rg * rg * rg) * (0.7f + 0.3f * fine); // swell, belts, side ridges
                }
                if (ibHeight > 0.0f) {
                    const float line = std::abs(nIbLine[k] + 0.012f * nRidged[k]) / ibWidth;
                    if (line < 6.0f) {
                        const float high = smooth(1.0f - 2.0f * ibShare, 1.35f - ibShare, nIbHigh[k]); // stretches of the belt that rose
                        const float crest = std::exp(-sq(line)), foot = std::exp(-sq(line / 2.8f));
                        e += cw * ibHeight * high * (crest * (0.55f + 0.45f * nRidged[k]) + ibFoot * foot);
                    }
                }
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
                            e += mHeight * plateSize[a] * kc * youth * (ridge * rough + rise + hills) * cw;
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
    // Foreland (D-G38): the ground rises over a long distance towards every high range (rubble carried out of the
    // mountains, crust bent up in front of them), first as hill country, then as foothills. The coastline stays.
    if (const auto fl = def.value("foreland", nlohmann::json::object()); fl.value("share", 0.0f) > 0.0f) {
        const float from = fl.value("from", 1100.0f), share = fl.value("share", 0.0f);
        std::vector<float> rise(N);
        for (size_t k = 0; k < N; ++k) rise[k] = std::max(elev_[k] - from, 0.0f);
        blurTorus(rise, w_, h_, std::max(1, static_cast<int>(fl.value("km", 60.0) / km)), 3);
        for (size_t k = 0; k < N; ++k)
            if (elev_[k] > 0.0f) elev_[k] += share * rise[k] * smooth(0.0f, 350.0f, elev_[k]) * (1.0f - smooth(1200.0f, 3000.0f, elev_[k]));
    }
    raiseIslands(def, seed);
    carveFjords(def, seed);

    buildClimate(def, seed);
    coast_ = coastDistances();
    buildRivers(def);

    // --- Start region: temperate hill country near the start latitude.
    {
        const double lat0 = def.value("startLatitude", 50.0);
        const float minRain = def.value("startMinPrecip", 550.0f);
        // Start near the sea (D-G29): startCoastKm = [nearest, farthest] distance to the sea instead of keeping away from
        // it, startMinSeasons = least half annual temperature range (deg C), so the start has real winters and summers.
        // A seed without such a place falls back to the rule for the inland start.
        const bool wantSea = def.contains("startCoastKm");
        const vec2 coastKm = wantSea ? vec2(def["startCoastKm"][0].get<float>(), def["startCoastKm"][1].get<float>()) : vec2(0.0f);
        const float minSeasons = def.value("startMinSeasons", 0.0f);
        float best = -1e30f;
        const auto search = [&](bool nearSea) {
            for (int j = 0; j < h_; ++j) {
                const double lat = latitudeOfRow(j);
                if (std::abs(lat - lat0) > 3.0) continue;
                if (latitudeOfRow(j - 1) < lat) continue; // north is -z at the start (the map holds every latitude twice, mirrored)
                for (int i = 0; i < w_; i += nearSea ? 1 : 2) {
                    const float e = elev_[index(i, j)];
                    if (e < 80.0f || e > 700.0f) continue;
                    if (nearSea) {
                        const size_t kc = index(i, j);
                        const int cls = climateClass(temp_[kc], tamp_[kc], precip_[kc]);
                        if ((cls != 3 && cls != 4) || precip_[kc] < minRain || tamp_[kc] < minSeasons) continue;
                        float coast = 1e9f, deepest = 0.0f, top = e;
                        const int R = static_cast<int>(30.0 / km) + 1;
                        for (int dj = -R; dj <= R; ++dj)
                            for (int di = -R; di <= R; ++di) {
                                const float d = static_cast<float>(std::sqrt(static_cast<double>(di * di + dj * dj)) * km);
                                if (d > 30.0f) continue;
                                const float q = elev_[index(i + di, j + dj)];
                                if (q < 0.0f) coast = std::min(coast, d), deepest = std::min(deepest, q);
                                if (d <= 15.0f) top = std::max(top, q);
                            }
                        if (coast < coastKm.x || coast > coastKm.y || top > 1400.0f) continue;
                        // Middle height, a sea that gets deep soon, enough rain for forest.
                        const float score = -std::abs(static_cast<float>(lat - lat0)) * 20.0f - std::abs(e - 250.0f) * 0.2f +
                                            std::min(-deepest, 200.0f) * 0.1f - std::abs(precip_[kc] - 800.0f) * 0.03f;
                        if (score > best) best = score, start_ = ivec2(i, j);
                        continue;
                    }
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
                    const size_t kc = index(i, j);
                    const int cls = climateClass(temp_[kc], tamp_[kc], precip_[kc]);
                    if ((cls != 3 && cls != 4) || precip_[kc] < minRain) continue; // temperate and moist enough for forest
                    const float score = -std::abs(static_cast<float>(lat - lat0)) * 40.0f - std::abs(e - 300.0f) * 0.2f -
                                        std::abs(relief - 250.0f) * 0.3f - std::abs(precip_[kc] - 750.0f) * 0.05f +
                                        hashToFloat(hash2(i, j, 0x57A7)) * 20.0f;
                    if (score > best) best = score, start_ = ivec2(i, j);
                }
            }
        };
        if (wantSea) search(true);
        if (best < -1e29f) search(false);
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
    {
        std::vector<size_t> cls(CLIMATE_CLASSES, 0);
        for (size_t k = 0; k < N; ++k)
            if (elev_[k] > 0.0f) ++cls[climateClass(temp_[k], tamp_[k], precip_[k])];
        std::string line;
        for (int c = 0; c < CLIMATE_CLASSES; ++c)
            line += std::format("{} {:.0f} %{}", climateClassName(c), 100.0 * cls[c] / std::max<size_t>(1, landCells), c + 1 < CLIMATE_CLASSES ? ", " : "");
        const size_t ks = index(start_.x, start_.y);
        log::info("Planet climate on land: {}", line);
        log::info("Start region: {:.1f} C mean, +-{:.1f} C over the year, {:.0f} mm/a, continentality {:.2f} -> {}", temp_[ks], tamp_[ks],
                  precip_[ks], cont_[ks], climateClassName(climateClass(temp_[ks], tamp_[ks], precip_[ks])));
    }
    stats_.buildSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    {
        size_t land = 0, l1 = 0, l2 = 0;
        double sum = 0.0;
        for (size_t k = 0; k < N; ++k)
            if (elev_[k] > 0.0f) ++land, sum += elev_[k], l1 += elev_[k] > 1000.0f, l2 += elev_[k] > 2000.0f;
        log::info("Planet land: mean {:.0f} m, >1000 m {:.0f} %, >2000 m {:.1f} % of land (Earth ~800 m, ~28 %, ~11 %)",
                  sum / std::max<size_t>(land, 1), 100.0 * l1 / std::max<size_t>(land, 1), 100.0 * l2 / std::max<size_t>(land, 1));
    }
    log::info("Planet {}x{} km ({} m cells, {} plates): land {:.0f} %, >2000 m {:.1f} %, >4000 m {:.2f} %, {:.0f}..{:.0f} m, "
              "start cell {},{} at {:.1f} deg ({:.0f} m); built in {:.1f} s",
              static_cast<int>(w_ * km), static_cast<int>(h_ * km), static_cast<int>(cell_), nPlates, stats_.landShare * 100.0f,
              stats_.above2000 * 100.0f, stats_.above4000 * 100.0f, stats_.minElevation, stats_.maxElevation, start_.x, start_.y,
              latitudeOfRow(start_.y), elev_[index(start_.x, start_.y)], stats_.buildSeconds);
}

// Archipelagos (D-G38): where a broad mask says so, the sea floor swells to a shallow bank and warped noise lifts parts
// of it above the sea: large islands with bays, smaller ones around them, submerged banks between. Volcanic chains follow
// the plate motion like hotspot tracks, but as a band in which the same noise decides where land stands, so no island is a
// round cone. Nothing happens on continents.
void PlanetMap::raiseIslands(const nlohmann::json& planetDef, int seed) {
    const nlohmann::json def = planetDef.value("islands", nlohmann::json::object());
    const float share = def.value("share", 0.0f);
    const int chains = def.value("chains", 0);
    if (share <= 0.0f && chains <= 0) return;
    const double km = cell_ / 1000.0;
    const size_t N = elev_.size();
    std::vector<float> mask, wx, wz, shape, ridge;
    torusField(NoiseField(noiseDef(def, "mask", 1.0 / (def.value("maskKm", 650.0) * 1000.0), 3), seed + 53, 1.0f), w_, h_, cell_, mask);
    torusField(NoiseField(noiseDef(def, "warpX", 1.0 / 1.4e5, 4), seed + 59, 1.0f), w_, h_, cell_, wx);
    torusField(NoiseField(noiseDef(def, "warpZ", 1.0 / 1.4e5, 4), seed + 61, 1.0f), w_, h_, cell_, wz);
    const double warp = def.value("warpKm", 45.0) / km, scale = def.value("scaleKm", 170.0) * 1000.0;
    torusField(NoiseField(noiseDef(def, "shape", 1.0 / scale, 6), seed + 67, 1.0f), w_, h_, cell_, shape, &wx, &wz, warp);
    torusField(NoiseField(noiseDef(def, "ridge", 1.6 / scale, 4, "ridged"), seed + 71, 1.0f), w_, h_, cell_, ridge, &wx, &wz, warp);
    // Chains: a bending track of a hotspot; `track` = closeness to it (1 on it), fading with the age of the volcanoes.
    std::vector<float> track(N, 0.0f);
    Rng rng(hash2(seed, 0x15A7D5, 0x5EED));
    const float bandKm = def.value("chainKm", 34.0f);
    for (int c = 0; c < chains; ++c) {
        dvec2 p(rng.uniform() * w_, rng.uniform() * h_);
        for (int tries = 0; tries < 60 && crust_[index(static_cast<int>(p.x), static_cast<int>(p.y))] > landLevel_ - 0.16f; ++tries)
            p = dvec2(rng.uniform() * w_, rng.uniform() * h_); // out at sea
        const vec2 v = -plates_[plate_[index(static_cast<int>(p.x), static_cast<int>(p.y))]].velocity;
        double angle = std::atan2(v.y, v.x);
        const double bend = rng.range(-0.3f, 0.3f), length = rng.range(350.0f, 1100.0f), step = 14.0;
        double phase = rng.range(0.0f, 6.28f);
        for (double at = 0.0; at < length; at += step) {
            angle += bend * step / 100.0 + rng.range(-0.06f, 0.06f);
            phase += step / rng.range(16.0f, 150.0f);
            p += dvec2(std::cos(angle), std::sin(angle)) * (step / km);
            const float age = static_cast<float>(at / length);
            const float size = bandKm * (0.65f + 0.35f * static_cast<float>(std::sin(phase))) * (1.0f - 0.35f * age);
            const float strength = (1.0f - 0.75f * age) * (0.7f + 0.3f * static_cast<float>(std::sin(phase)));
            const int r = static_cast<int>(size * 2.4f / km) + 1;
            for (int dj = -r; dj <= r; ++dj)
                for (int di = -r; di <= r; ++di) {
                    const int ci = static_cast<int>(std::floor(p.x)) + di, cj = static_cast<int>(std::floor(p.y)) + dj;
                    const float d = static_cast<float>(glm::length(dvec2(ci, cj) - p) * km);
                    float& t = track[index(ci, cj)];
                    t = std::max(t, strength * std::exp(-sq(d / size)));
                }
        }
    }
    // Tropical groups (D-G38, like the Caribbean): many small islands on wide, shallow banks in warm seas.
    const auto tr = def.value("tropical", nlohmann::json::object());
    const float trShare = tr.value("share", 0.0f), trLat = tr.value("latitude", 24.0f), trBank = tr.value("bankDepth", 45.0f), trHeight = tr.value("height", 900.0f), trLevel = tr.value("level", 0.2f);
    std::vector<float> trMask, trShape;
    float trThreshold = 0.0f;
    if (trShare > 0.0f) {
        const double trScale = tr.value("scaleKm", 60.0) * 1000.0;
        torusField(NoiseField(noiseDef(tr, "mask", 1.0 / (tr.value("maskKm", 330.0) * 1000.0), 3), seed + 113, 1.0f), w_, h_, cell_, trMask);
        torusField(NoiseField(noiseDef(tr, "shape", 1.0 / trScale, 5), seed + 127, 1.0f), w_, h_, cell_, trShape, &wx, &wz, 14.0 / km);
        trThreshold = quantile(trMask, 1.0f - trShare);
    }
    isles_.assign(N, 0);
    const float threshold = quantile(mask, 1.0f - share);
    const float bank = def.value("bankDepth", 260.0f), height = def.value("height", 2600.0f), chainHeight = def.value("chainHeight", 4200.0f);
    const float level = def.value("level", 0.1f);
    parallelRows(h_, [&](int j0, int j1) {
        for (int j = j0; j < j1; ++j)
            for (int i = 0; i < w_; ++i) {
                const size_t k = static_cast<size_t>(i) + static_cast<size_t>(j) * w_;
                const float sea = 1.0f - smooth(landLevel_ - 0.09f, landLevel_ - 0.02f, crust_[k]); // off the continents
                if (sea <= 0.0f || elev_[k] > 0.0f) continue;
                if (trShare > 0.0f) {
                    const float warm = sea * (1.0f - smooth(trLat - 3.0f, trLat + 4.0f, static_cast<float>(std::abs(latitudeOfRow(j)))));
                    const float group = warm * smooth(trThreshold - 0.08f, trThreshold + 0.14f, trMask[k]);
                    if (group > 0.02f) {
                        const float n = trShape[k] + 0.25f * ridge[k], over = n - trLevel - 0.8f * (1.0f - group);
                        const float flat = glm::mix(elev_[k], std::max(elev_[k], -trBank * (1.0f - 0.7f * n)), smooth(0.05f, 0.6f, group));
                        elev_[k] = std::max(elev_[k], over > 0.0f ? 6.0f + trHeight * group * std::pow(over, 1.4f) : flat);
                        isles_[k] = static_cast<u8>(std::lround(255.0f * smooth(0.1f, 0.7f, group)));
                    }
                }
                const float zone = sea * smooth(threshold - 0.12f, threshold + 0.16f, mask[k]);
                const float volcanic = sea * track[k];
                const float both = std::max(zone, volcanic);
                if (both < 0.02f) continue;
                isles_[k] = std::max(isles_[k], static_cast<u8>(std::lround(255.0f * smooth(0.15f, 0.75f, both))));
                const float n = 0.72f * shape[k] + 0.4f * ridge[k]; // fbm for outlines, ridges for elongated backs
                float e = glm::mix(elev_[k], std::max(elev_[k], -bank * (1.35f - 0.5f * shape[k])), smooth(0.0f, 0.75f, both));
                // Land where the noise passes a level that rises towards the rim of the zone.
                const float over = std::max(n - level - 0.9f * (1.0f - zone) - (zone > 0.0f ? 0.0f : 1.0f), 0.95f * volcanic + 1.0f * n - 0.62f);
                if (over > -0.12f) {
                    const float top = over > 0.0f ? glm::mix(height * zone, chainHeight * volcanic, volcanic / (zone + volcanic + 1e-4f)) * std::pow(over, 1.25f) : 0.0f;
                    e = over > 0.0f ? std::max(e, 12.0f + top) : std::max(e, glm::mix(-bank, 12.0f, 1.0f + over / 0.12f));
                }
                elev_[k] = std::max(elev_[k], e);
            }
    });
}

// Fjord coasts (D-G38): cold coasts with high ground behind them, once under ice. The land rises steeply right at the
// shore, and long, narrow arms of the sea follow the zero lines of a warped field far inland. `fjord_` marks these
// coasts for the world generator, which drowns the smaller valleys and builds the walls (Coast.cpp).
void PlanetMap::carveFjords(const nlohmann::json& planetDef, int seed) {
    const nlohmann::json def = planetDef.value("fjords", nlohmann::json::object());
    const float share = def.value("share", 0.0f);
    if (share <= 0.0f) return;
    const double km = cell_ / 1000.0;
    const size_t N = elev_.size();
    const std::vector<float> coast = coastDistances();
    // Mean height of the land in the hinterland (sea cells do not count).
    std::vector<float> high(N), land(N), mask, line;
    for (size_t k = 0; k < N; ++k) high[k] = std::max(elev_[k], 0.0f), land[k] = elev_[k] > 0.0f ? 1.0f : 0.0f;
    const int r = std::max(1, static_cast<int>(def.value("hinterlandKm", 40.0) / km));
    blurTorus(high, w_, h_, r, 2), blurTorus(land, w_, h_, r, 2);
    torusField(NoiseField(noiseDef(def, "mask", 1.0 / 4.5e5, 3), seed + 101, 1.0f), w_, h_, cell_, mask);
    std::vector<float> wx, wz;
    torusField(NoiseField(noiseDef(def, "warpX", 1.0 / 5.0e4, 3), seed + 103, 1.0f), w_, h_, cell_, wx);
    torusField(NoiseField(noiseDef(def, "warpZ", 1.0 / 5.0e4, 3), seed + 107, 1.0f), w_, h_, cell_, wz);
    torusField(NoiseField(noiseDef(def, "line", 1.0 / (def.value("spacingKm", 90.0) * 1000.0), 2), seed + 109, 1.0f), w_, h_, cell_, line, &wx, &wz, 9.0 / km);
    const float threshold = quantile(mask, 1.0f - share);
    const vec2 lat = def.contains("latitude") ? vec2(def["latitude"][0].get<float>(), def["latitude"][1].get<float>()) : vec2(46.0f, 54.0f);
    const float minHigh = def.value("minHinterland", 300.0f), lengthKm = def.value("lengthKm", 75.0f), depth = def.value("depth", 420.0f);
    const float rise = def.value("rise", 550.0f), width = def.value("width", 0.035f);
    fjord_.assign(N, 0);
    parallelRows(h_, [&](int j0, int j1) {
        for (int j = j0; j < j1; ++j) {
            const float cold = smooth(lat.x, lat.y, static_cast<float>(std::abs(latitudeOfRow(j))));
            if (cold <= 0.0f) continue;
            for (int i = 0; i < w_; ++i) {
                const size_t k = static_cast<size_t>(i) + static_cast<size_t>(j) * w_;
                const float c = coast[k]; // > 0 at sea
                if (c > 30.0f || c < -lengthKm * 1.6f) continue;
                const float f = cold * smooth(minHigh * 0.6f, minHigh * 1.4f, high[k] / std::max(land[k], 0.05f)) * smooth(threshold - 0.12f, threshold + 0.1f, mask[k]);
                if (f <= 0.02f) continue;
                fjord_[k] = static_cast<u8>(std::lround(255.0f * f * smooth(30.0f, 12.0f, c)));
                if (elev_[k] <= 0.0f) continue;
                const float inland = -c;
                const float e0 = elev_[k];
                float e = e0 + f * rise * (0.75f + 0.5f * line[k]) * smooth(0.0f, 7.0f, inland) * (1.0f - smooth(500.0f, 1300.0f, e0));
                // Main arms: deep between the walls, shallower and narrower towards the head.
                const float len = lengthKm * (0.55f + 0.9f * std::clamp(0.5f + 0.5f * wx[k], 0.0f, 1.0f)) * f;
                const float along = 1.0f - smooth(0.45f * len, std::max(len, 1.0f), inland);
                const float across = 1.0f - smooth(width * 0.55f, width * 1.35f, std::abs(line[k]));
                e = glm::mix(e, -depth * (0.6f + 0.4f * along), along * across);
                elev_[k] = e;
            }
        }
    });
}

std::vector<float> PlanetMap::coastDistances() const {
    // Two-pass chamfer distance on the torus (two rounds, so it carries over the wrapped borders), once from the land
    // and once from the sea. Distances count from the middle between a land and a sea cell.
    const int W = w_, H = h_;
    const float km = static_cast<float>(cell_ / 1000.0), diag = km * 1.41421356f;
    auto distances = [&](bool toLand) {
        std::vector<float> d(elev_.size());
        for (size_t k = 0; k < d.size(); ++k) d[k] = (elev_[k] >= 0.0f) == toLand ? 0.0f : 1e9f;
        for (int round = 0; round < 2; ++round)
            for (const int dir : {1, -1})
                for (int jj = 0; jj < H; ++jj)
                    for (int ii = 0; ii < W; ++ii) {
                        const int i = dir > 0 ? ii : W - 1 - ii, j = dir > 0 ? jj : H - 1 - jj;
                        const int l = (i - dir + W) % W, r = (i + dir + W) % W, u = (j - dir + H) % H;
                        const size_t row = static_cast<size_t>(j) * W, up = static_cast<size_t>(u) * W;
                        float& v = d[row + i];
                        v = std::min({v, d[row + l] + km, d[up + i] + km, d[up + l] + diag, d[up + r] + diag});
                    }
        return d;
    };
    const std::vector<float> land = distances(true), sea = distances(false);
    std::vector<float> out(elev_.size());
    for (size_t k = 0; k < out.size(); ++k) out[k] = land[k] > 0.0f ? land[k] - 0.5f * km : -(sea[k] - 0.5f * km);
    return out;
}

float PlanetMap::share(const std::vector<u8>& f, double x, double z) const {
    if (f.empty()) return 0.0f;
    const double gx = x / cell_ - 0.5, gz = z / cell_ - 0.5;
    const double fx = std::floor(gx), fz = std::floor(gz);
    const int i = static_cast<int>(fx), j = static_cast<int>(fz);
    const float tx = static_cast<float>(gx - fx), tz = static_cast<float>(gz - fz);
    const auto at = [&](int a, int b) { return static_cast<float>(f[index(a, b)]) / 255.0f; };
    return glm::mix(glm::mix(at(i, j), at(i + 1, j), tx), glm::mix(at(i, j + 1), at(i + 1, j + 1), tx), tz);
}

float PlanetMap::coastDistanceKm(double x, double z) const {
    const double gx = x / cell_ - 0.5, gz = z / cell_ - 0.5;
    const double fx = std::floor(gx), fz = std::floor(gz);
    const int i = static_cast<int>(fx), j = static_cast<int>(fz);
    const float tx = static_cast<float>(gx - fx), tz = static_cast<float>(gz - fz);
    return glm::mix(glm::mix(coast_[index(i, j)], coast_[index(i + 1, j)], tx), glm::mix(coast_[index(i, j + 1)], coast_[index(i + 1, j + 1)], tx), tz);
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
                } else if (layer == "temperature") {
                    static const vec4 T[] = {{0.55f, 0.35f, 0.75f, -25}, {0.25f, 0.45f, 0.90f, -10}, {0.55f, 0.80f, 0.95f, 0},
                                             {0.55f, 0.80f, 0.40f, 10},  {0.95f, 0.85f, 0.35f, 20},  {0.85f, 0.25f, 0.15f, 30}};
                    c = ramp(T, 6, temp_[k]);
                    if (elev_[k] <= 0.0f) c = glm::mix(c, vec3(0.1f, 0.15f, 0.3f), 0.55f);
                } else if (layer == "precipitation") {
                    static const vec4 P[] = {{0.80f, 0.65f, 0.40f, 0}, {0.90f, 0.85f, 0.55f, 300}, {0.55f, 0.78f, 0.40f, 800},
                                             {0.20f, 0.60f, 0.35f, 1500}, {0.10f, 0.40f, 0.60f, 2500}, {0.15f, 0.15f, 0.55f, 4000}};
                    c = ramp(P, 6, precip_[k]);
                    if (elev_[k] <= 0.0f) c = glm::mix(c, vec3(0.1f, 0.15f, 0.3f), 0.6f);
                } else if (layer == "climate") {
                    c = elev_[k] <= 0.0f ? vec3(0.12f, 0.22f, 0.42f) : climateClassColor(climateClass(temp_[k], tamp_[k], precip_[k]));
                } else if (layer == "snow") {
                    // Share of the year with frost (snow falls and stays, D-W9): from green over speckled winter white to the
                    // lasting snow of the firn biome (warmest month below 0 C). At sea: ice in winter, pack ice all year.
                    const float e = elev_[k], t = temp_[k] + (e > 0.0f ? 0.0f : 1.8f), a = std::max(tamp_[k], 0.1f); // sea water freezes at -1.8 C
                    const float frost = t <= -a ? 1.0f : t >= a ? 0.0f : static_cast<float>(std::acos(t / a) / PI);
                    const vec3 bare = e > 0.0f ? glm::mix(vec3(0.42f, 0.52f, 0.30f), vec3(0.50f, 0.42f, 0.34f), smooth(300.0f, 3000.0f, e)) : vec3(0.12f, 0.22f, 0.42f);
                    c = glm::mix(bare, e > 0.0f ? vec3(0.93f, 0.95f, 0.98f) : vec3(0.70f, 0.82f, 0.90f), std::pow(frost, 0.8f) * 0.9f);
                    if (t + a < 0.0f) c = vec3(1.0f);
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

// ------------------------------------------------------------------------------------------ climate (D-G18)

int PlanetMap::windFromWest(double lat) {
    const double a = std::abs(lat);
    return (a >= 30.0 && a < 60.0) ? 1 : -1; // westerlies between 30 and 60 degrees, easterlies (trades, polar) elsewhere
}

void PlanetMap::buildClimate(const nlohmann::json& planetDef, int seed) {
    const nlohmann::json def = planetDef.value("climate", nlohmann::json::object());
    const double km = cell_ / 1000.0;
    const size_t N = elev_.size();
    const float lapse = def.value("lapseRate", 6.5f) / 1000.0f;          // deg C per m
    lapse_ = lapse;
    const float tEq = def.value("equatorTemp", 27.0f), tPole = def.value("poleTemp", -18.0f);
    const float ampSea = def.value("seasonalitySea", 4.0f), ampLand = def.value("seasonalityInland", 26.0f);
    const float inlandKm = def.value("inlandKm", 1500.0f);
    const float pMin = def.value("precipMin", 60.0f), pMoist = def.value("precipMoist", 2300.0f);
    const float pOrog = def.value("precipOrographic", 9.0f);             // mm/a per (m rise per km) and unit moisture
    const float landDecayKm = def.value("landDecayKm", 4500.0f), recoverKm = def.value("oceanRecoverKm", 500.0f);
    const float orographicM = def.value("orographicM", 2600.0f);        // rise (m) that rains out all moisture
    const float recycle = def.value("recycling", 0.45f);                  // moisture floor over land (share of saturation)
    temp_.resize(N), tamp_.resize(N), precip_.resize(N), cont_.resize(N);
    const float zItcz = def.value("itcz", 1.05f), zItczWidth = def.value("itczWidth", 9.0f), zMid = def.value("midLatitudes", 0.4f), zDry = def.value("subtropicalDry", 0.5f);
    const float tCurve = def.value("tempCurve", 1.1f), polarCold = def.value("polarCold", 0.0f), polarFrom = def.value("polarFrom", 58.0f);
    // Zonal pattern of rain: wet tropics (ITCZ), dry subtropics, wet mid-latitudes, dry polar air.
    auto zonal = [&](double lat) {
        const double a = std::abs(lat);
        const double f = 0.45 + zItcz * std::exp(-sq(static_cast<float>(lat / zItczWidth))) +
                         zMid * std::exp(-sq(static_cast<float>((a - 50.0) / 13.0))) - 0.25 * smooth(66.0f, 86.0f, static_cast<float>(a));
        return std::clamp(static_cast<float>(f), 0.06f, 1.7f);
    };
    // Sinking air of the subtropics. It dries continents out where no sea air arrives: west sides and the interior; the
    // east sides under the trades and monsoons stay moist (D-G38).
    auto subtropics = [&](double lat) { return zDry * std::exp(-sq(static_cast<float>((std::abs(lat) - 25.0) / 7.0))); };
    // Belts wander north and south by some degrees, as currents and pressure systems bend them.
    std::vector<float> nBelt;
    torusField(NoiseField(noiseDef(def, "belts", 1.0 / 1.1e6, 3), seed + 73, 1.0f), w_, h_, cell_, nBelt);
    const float beltShift = def.value("beltShift", 0.0f);
    parallelRows(h_, [&](int j0, int j1) {
        for (int j = j0; j < j1; ++j) {
            const double lat = latitudeOfRow(j);
            const float cl = static_cast<float>(std::cos(lat * PI / 180.0));
            const float tSea = tPole + (tEq - tPole) * std::pow(cl, tCurve) -
                               polarCold * smooth(polarFrom, 78.0f, static_cast<float>(std::abs(lat))); // ice reflects the sun: caps stay cold
            const float sat = 0.2f + 0.8f * smooth(-12.0f, 28.0f, tSea); // warm air carries more water
            const int dir = windFromWest(lat);
            // Two laps along the row in the wind direction: moisture picked up over the sea rains out over land, most on
            // the windward side of mountains; the lee stays dry. Upwind land distance = continentality.
            float m = sat * 0.6f, inland = 0.0f, ePrev = 0.0f;
            for (int lap = 0; lap < 2; ++lap)
                for (int s = 0; s < w_; ++s) {
                    const int i = dir > 0 ? s : w_ - 1 - s;
                    const size_t k = static_cast<size_t>(j) * w_ + i;
                    const float e = elev_[k];
                    const double latHere = lat + beltShift * nBelt[k];
                    const float zf = std::max(0.06f, zonal(latHere) - subtropics(latHere) * (1.0f - smooth(0.42f, 0.9f, m / sat)));
                    float p = 0.0f;
                    if (e <= 0.0f) {
                        m += (sat - m) * std::min(1.0f, static_cast<float>(km) / recoverKm);
                        inland = std::max(0.0f, inland - static_cast<float>(km) * 4.0f); // sea air: maritime again quickly
                        p = zf * (pMin + pMoist * m * 0.8f);
                        ePrev = 0.0f;
                    } else {
                        const float rise = std::max(0.0f, e - ePrev);
                        const float before = m;
                        const float loss = std::min(1.0f, static_cast<float>(km) / landDecayKm + rise / orographicM);
                        m -= m * loss;
                        m = std::max(m, recycle * sat * (1.0f - std::min(1.0f, rise / orographicM * 4.0f))); // evapotranspiration
                        inland += static_cast<float>(km);
                        p = zf * (pMin + pMoist * m) + pOrog * before * rise / static_cast<float>(km) * std::max(0.4f, zf);
                        ePrev = e;
                    }
                    if (lap == 1) {
                        precip_[k] = p;
                        cont_[k] = smooth(0.0f, inlandKm, inland);
                        const float alt = std::max(0.0f, e);
                        temp_[k] = tSea - lapse * alt - 2.0f * cont_[k] * smooth(40.0f, 70.0f, static_cast<float>(std::abs(lat)));
                        tamp_[k] = std::max(1.0f, static_cast<float>(std::abs(std::sin(lat * PI / 180.0))) *
                                                      (ampSea + (ampLand - ampSea) * (e > 0.0f ? cont_[k] : 0.0f)));
                    }
                }
        }
    });
    // Large-scale wobble: climate zones fray into each other instead of running as straight belts.
    {
        std::vector<float> np, nt;
        torusField(NoiseField(noiseDef(def, "precipWobble", 1.0 / 9.0e5, 4), seed, 1.0f), w_, h_, cell_, np);
        torusField(NoiseField(noiseDef(def, "tempWobble", 1.0 / 1.2e6, 3), seed, 1.0f), w_, h_, cell_, nt);
        const float pw = def.value("precipWobble", 0.9f), tw = def.value("tempWobble", 3.0f);
        for (size_t k = 0; k < N; ++k) precip_[k] *= std::max(0.2f, 1.0f + pw * np[k]), temp_[k] += tw * nt[k];
    }
    // Rows are independent above: blur across them so the rain pattern has no streaks.
    blurTorus(precip_, w_, h_, std::max(1, static_cast<int>(def.value("precipBlurKm", 24.0) / km)), 2);
    // Warm shallow water between tropical islands feeds showers of its own: no deserts there (D-G38).
    const float isleRain = planetDef.value("islands", nlohmann::json::object()).value("tropical", nlohmann::json::object()).value("minPrecip", 0.0f);
    if (isleRain > 0.0f && !isles_.empty())
        for (size_t k = 0; k < N; ++k)
            if (isles_[k] && temp_[k] > 18.0f) precip_[k] = std::max(precip_[k], isleRain * (0.6f + 0.4f * nBelt[k]) * isles_[k] / 255.0f * smooth(18.0f, 22.0f, temp_[k]));
    blurTorus(cont_, w_, h_, std::max(1, static_cast<int>(40.0 / km)), 1);
    blurTorus(tamp_, w_, h_, std::max(1, static_cast<int>(def.value("seasonBlurKm", 0.0) / km)), 1);
}

PlanetMap::ClimateSample PlanetMap::climateAt(double xMeters, double zMeters) const {
    const double gx = xMeters / cell_ - 0.5, gz = zMeters / cell_ - 0.5;
    const int ix = static_cast<int>(std::floor(gx)), iz = static_cast<int>(std::floor(gz));
    const float tx = static_cast<float>(gx - ix), tz = static_cast<float>(gz - iz);
    auto bl = [&](const std::vector<float>& f) {
        return glm::mix(glm::mix(f[index(ix, iz)], f[index(ix + 1, iz)], tx), glm::mix(f[index(ix, iz + 1)], f[index(ix + 1, iz + 1)], tx), tz);
    };
    ClimateSample c;
    c.tempMean = bl(temp_), c.tempAmp = bl(tamp_), c.precip = bl(precip_), c.continentality = bl(cont_);
    c.latitude = latitude(zMeters);
    auto land = [&](int i, int j) { return std::max(0.0f, elev_[index(i, j)]); };
    c.elevation = glm::mix(glm::mix(land(ix, iz), land(ix + 1, iz), tx), glm::mix(land(ix, iz + 1), land(ix + 1, iz + 1), tx), tz);
    return c;
}

int PlanetMap::climateClass(float t, float a, float p) {
    const float warm = t + a, cold = t - a;
    if (warm < 0.0f) return 0;                               // ice
    if (warm < 10.0f) return 1;                              // tundra
    const float dry = 20.0f * std::max(t, 0.0f) + 200.0f;  // Koeppen-like aridity limit (mm/a)
    if (p < dry * 0.5f) return 7;                            // desert
    if (p < dry) return 6;                                   // steppe
    if (cold >= 18.0f) return p > 1700.0f ? 9 : 8;           // rain forest / savanna
    if (cold < -3.0f) return t + 0.5f * a < 10.0f ? 2 : 3;   // boreal: fewer than four months above 10 C / continental
    return warm >= 22.0f ? 5 : 4;                            // humid subtropical / temperate oceanic
}

const char* PlanetMap::climateClassName(int c) {
    static const char* names[CLIMATE_CLASSES] = {"Eis",          "Tundra",      "Borealer Wald", "Kontinental", "Gemäßigt ozeanisch",
                                                 "Feuchte Subtropen", "Steppe", "Wüste",         "Savanne",     "Regenwald"};
    return names[std::clamp(c, 0, CLIMATE_CLASSES - 1)];
}

vec3 PlanetMap::climateClassColor(int c) {
    static const vec3 colors[CLIMATE_CLASSES] = {{0.95f, 0.97f, 1.0f}, {0.62f, 0.70f, 0.72f}, {0.18f, 0.40f, 0.38f}, {0.35f, 0.58f, 0.62f},
                                                 {0.30f, 0.62f, 0.30f}, {0.55f, 0.75f, 0.25f}, {0.85f, 0.78f, 0.45f}, {0.95f, 0.85f, 0.55f},
                                                 {0.85f, 0.60f, 0.25f}, {0.05f, 0.45f, 0.12f}};
    return colors[std::clamp(c, 0, CLIMATE_CLASSES - 1)];
}

} // namespace vox
