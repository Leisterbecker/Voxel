#include "world/Surf.hpp"

#include "core/Profiler.hpp"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <nlohmann/json.hpp>
#include <numeric>

namespace vox {

void Surf::Params::load(const nlohmann::json& j) {
    const auto pair = [&](const char* k, vec2& v) {
        if (j.contains(k)) v = vec2(j[k].at(0).get<float>(), j[k].at(1).get<float>());
    };
    strength = j.value("strength", strength);
    swell = j.value("swell", swell);
    wind = j.value("wind", wind);
    period = std::max(j.value("period", period), 1.0f);
    deep = std::max(j.value("deep", deep), 2.0f);
    decay = j.value("decay", decay);
    foam = std::max(j.value("foam", foam), 1.0f);
    setup = j.value("setup", setup);
    splash = std::max(j.value("splash", splash), 0.0f);
    walls = std::clamp(j.value("walls", walls), 0.0f, 1.0f);
    pair("breaks", breaks), pair("cliffs", cliffs), pair("from", from);
}

std::shared_ptr<const Surf::Floor> Surf::read(dvec2 observer, const DepthFn& depth, const WallFn& walls) {
    VOX_PROFILE_SCOPE("Brandung: Meeresgrund");
    auto f = std::make_shared<Floor>();
    const double cell = CELL;
    f->corner = glm::floor(observer / (8.0 * cell)) * (8.0 * cell) - dvec2(0.5 * SIZE * cell);
    // How much of the open sea does a place see? Reefs and land in the way keep the swell out.
    std::vector<float> wide(static_cast<size_t>(WIDE) * WIDE);
    const dvec2 corner = f->corner + dvec2(0.5 * SIZE * cell - 0.5 * WIDE * WIDE_CELL);
    depth(wide.data(), corner, WIDE, WIDE_CELL);
    f->sea = std::any_of(wide.begin(), wide.end(), [](float d) { return d > 10.0f; });
    if (!f->sea) return f;
    f->depth.resize(static_cast<size_t>(SIZE) * SIZE);
    depth(f->depth.data(), f->corner, SIZE, CELL);
    f->walls.assign(f->depth.size(), 0);
    walls(f->walls.data(), f->corner, SIZE, CELL);
    f->open.assign(static_cast<size_t>(VIEW) * VIEW, -1.0f);
    constexpr int DIRS = 32;
    constexpr float RATIO = CELL / WIDE_CELL;
    for (int j = 0; j < VIEW; ++j)
        for (int i = 0; i < VIEW; ++i) {
            const float x0 = static_cast<float>(i) * (SIZE - 1) / (VIEW - 1), z0 = static_cast<float>(j) * (SIZE - 1) / (VIEW - 1);
            if (f->depth[static_cast<size_t>(x0) + static_cast<size_t>(z0) * SIZE] < 6.0f) continue;
            float seen = 0.0f;
            for (int a = 0; a < DIRS; ++a) {
                const float w = 6.2831853f * (static_cast<float>(a) + 0.5f) / DIRS, dx = std::cos(w), dz = std::sin(w);
                float deepest = 0.0f, left = 1.0f;
                for (float s = 2.0f;; s += s < SIZE ? 2.0f : 1.0f / RATIO) { // in cells of the fine map
                    const int x = static_cast<int>(std::lround(x0 + dx * s)), z = static_cast<int>(std::lround(z0 + dz * s));
                    if (x >= 0 && z >= 0 && x < SIZE && z < SIZE) {
                        if (f->depth[x + static_cast<size_t>(z) * SIZE] < 3.0f) break;
                        continue;
                    }
                    const int u = static_cast<int>(std::lround((x0 + dx * s - 0.5f * SIZE) * RATIO + 0.5f * WIDE));
                    const int v = static_cast<int>(std::lround((z0 + dz * s - 0.5f * SIZE) * RATIO + 0.5f * WIDE));
                    if (u < 0 || v < 0 || u >= WIDE || v >= WIDE) {
                        seen += left * glm::smoothstep(48.0f, 62.0f, deepest); // a wide lagoon is not the open sea
                        break;
                    }
                    const float d = wide[u + static_cast<size_t>(v) * WIDE];
                    if (d < 3.0f && (left *= 0.35f) < 0.05f) break; // the points lie far apart: it may be a small island
                    deepest = std::max(deepest, d);
                }
            }
            f->open[i + static_cast<size_t>(j) * VIEW] = glm::smoothstep(0.04f, 0.25f, seen / DIRS);
        }
    // The shallows take over from the deep water beside them, so that nothing jumps in between.
    for (bool gaps = true; gaps;) {
        gaps = false;
        const std::vector<float> old = f->open;
        if (std::all_of(old.begin(), old.end(), [](float o) { return o < 0.0f; })) break;
        for (int j = 0; j < VIEW; ++j)
            for (int i = 0; i < VIEW; ++i) {
                float& o = f->open[i + static_cast<size_t>(j) * VIEW];
                if (o >= 0.0f) continue;
                float sum = 0.0f, w = 0.0f;
                for (int q = 0; q < 9; ++q) {
                    const int x = i + q % 3 - 1, z = j + q / 3 - 1;
                    if (x < 0 || z < 0 || x >= VIEW || z >= VIEW || old[x + static_cast<size_t>(z) * VIEW] < 0.0f) continue;
                    sum += old[x + static_cast<size_t>(z) * VIEW], w += 1.0f;
                }
                if (w > 0.0f) o = sum / w;
                else gaps = true;
            }
    }
    return f;
}

std::shared_ptr<const Surf::Map> Surf::run(const Floor& f, float swell, const Params& p) {
    if (!f.sea) return nullptr;
    VOX_PROFILE_SCOPE("Brandung: Wellen");
    constexpr int N = SIZE;
    const size_t count = f.depth.size();
    const auto speed = [&](float d) { return std::sqrt(9.81f * std::clamp(d, 0.4f, p.deep)); };
    const vec2 to = glm::normalize(p.from);
    // Arrival time: off the shallows a plane wave, from there |grad T| = 1 / speed (Eikonal equation, fast sweeping).
    std::vector<float> T(count, 1e9f);
    std::vector<u8> source(count, 0);
    std::vector<u32> open; // deep water that reaches in from outside; a pool in the reef sends no waves
    const auto enter = [&](int i, int j) {
        if (i < 0 || j < 0 || i >= N || j >= N) return;
        const u32 k = static_cast<u32>(i + j * N);
        if (!source[k] && f.depth[k] >= p.deep) source[k] = 1, open.push_back(k);
    };
    for (int i = 0; i < N; ++i) enter(i, 0), enter(i, N - 1), enter(0, i), enter(N - 1, i);
    while (!open.empty()) {
        const int i = static_cast<int>(open.back() % N), j = static_cast<int>(open.back() / N);
        open.pop_back();
        enter(i - 1, j), enter(i + 1, j), enter(i, j - 1), enter(i, j + 1);
    }
    const float cDeep = 1.15f * speed(p.deep);
    for (int j = 0; j < N; ++j)
        for (int i = 0; i < N; ++i) {
            const size_t k = i + static_cast<size_t>(j) * N;
            if (!source[k]) continue;
            T[k] = (to.x * static_cast<float>(i) + to.y * static_cast<float>(j)) * CELL / cDeep;
        }
    for (int sweep = 0; sweep < 12; ++sweep) {
        const bool ri = sweep & 1, rj = sweep & 2;
        for (int jj = 0; jj < N; ++jj)
            for (int ii = 0; ii < N; ++ii) {
                const int i = ri ? N - 1 - ii : ii, j = rj ? N - 1 - jj : jj;
                const size_t k = i + static_cast<size_t>(j) * N;
                if (source[k]) continue;
                const float a = std::min(i > 0 ? T[k - 1] : 1e9f, i < N - 1 ? T[k + 1] : 1e9f);
                const float b = std::min(j > 0 ? T[k - N] : 1e9f, j < N - 1 ? T[k + N] : 1e9f);
                const float s = CELL / speed(f.depth[k]);
                const float t = std::abs(a - b) >= s ? std::min(a, b) + s : 0.5f * (a + b + std::sqrt(2.0f * s * s - (a - b) * (a - b)));
                T[k] = std::min(T[k], t);
            }
    }
    // Masonry between two neighbours (D-G56): thinner than a cell, so it stands on the way from one to the other.
    const auto wall = [&](size_t a, size_t b) {
        const size_t lo = std::min(a, b);
        return (f.walls[lo] & (std::max(a, b) - lo == 1 ? WALL_X : WALL_Z)) != 0;
    };
    // The waves in the order of their arrival: what is left of them, where they break.
    std::vector<u32> order(count);
    std::iota(order.begin(), order.end(), 0u);
    std::sort(order.begin(), order.end(), [&](u32 a, u32 b) { return T[a] < T[b]; });
    std::vector<float> H(count, 0.0f), B(count, 0.0f), F(count, 0.0f);
    for (const u32 k : order) {
        const int i = static_cast<int>(k % N), j = static_cast<int>(k / N);
        const float d = f.depth[k];
        if (source[k]) {
            const float x = std::min(static_cast<float>(i) * (VIEW - 1) / (N - 1), VIEW - 1.001f), z = std::min(static_cast<float>(j) * (VIEW - 1) / (N - 1), VIEW - 1.001f);
            const int a = static_cast<int>(x), b = static_cast<int>(z);
            float sum = 0.0f;
            for (int q = 0; q < 4; ++q) {
                const float o = f.open[a + (q & 1) + static_cast<size_t>(b + (q >> 1)) * VIEW];
                const float g = ((q & 1) ? x - a : 1.0f - x + a) * ((q >> 1) ? z - b : 1.0f - z + b);
                sum += g * std::max(o, 0.0f);
            }
            H[k] = swell * sum;
            continue;
        }
        if (d <= 0.05f || T[k] > 1e8f) continue;
        float sum = 0.0f, h = 0.0f, foam = 0.0f, broke = 0.0f, before = 0.0f;
        const auto from = [&](size_t q) {
            const float w = T[k] - T[q];
            if (w <= 0.0f) return;
            sum += w, before += w * speed(f.depth[q]);
            if (!wall(k, q)) h += w * H[q], foam += w * F[q], broke += w * B[q]; // nothing comes through a wall
        };
        const size_t c = k;
        if (i > 0 && i < N - 1) from(T[c - 1] < T[c + 1] ? c - 1 : c + 1);
        if (j > 0 && j < N - 1) from(T[c - N] < T[c + N] ? c - N : c + N);
        if (sum <= 0.0f) continue;
        h /= sum, foam /= sum, broke /= sum;
        const float way = CELL * 1.1f, deep = d + p.setup * std::max(swell - p.swell, 0.0f), stable = p.breaks.y * deep;
        if (broke < 0.02f && before > 0.0f) h *= std::min(std::pow(before / sum / speed(d), 0.35f), 1.5f); // it rises where it slows down
        // How far it topples: from a little below the limit on, once broken until it is low enough.
        const float topples = std::max(glm::smoothstep(0.8f, 1.15f, h / (p.breaks.x * deep)), glm::smoothstep(1.0f, 1.2f, h / stable) * std::min(broke * 4.0f, 1.0f));
        if (topples > 0.0f) {
            const float e = stable * stable + (h * h - stable * stable) * std::exp(-p.decay * topples * way / deep);
            const float left = std::sqrt(std::max(e, 0.0f));
            B[k] = std::clamp((h * h - e) / (0.35f * h * h + 0.05f), 0.0f, 1.0f) * std::min(h / 0.5f, 1.0f);
            h = left;
        }
        B[k] = std::max(B[k], broke * std::exp(-way / p.foam) * std::min(h / 0.35f, 1.0f)); // the roller lives on as a bore
        H[k] = h;
        F[k] = std::max(B[k], foam * std::exp(-way / p.foam));
    }
    // How much the shore between the water k and the land q is a cliff: a beach lets the waves run out, a cliff throws them back.
    const auto cliff = [&](size_t k, size_t q) {
        return f.depth[q] > 0.05f || f.depth[k] <= 0.05f ? 0.0f : glm::smoothstep(p.cliffs.x, p.cliffs.y, (f.depth[k] - f.depth[q]) / CELL);
    };
    // Waves that run against a wall or a cliff pile up, burst into white water and leave foam in front of it.
    std::vector<float> water = f.depth; // the rock takes over the water before it, so that the crests reach it
    std::vector<float> hit(count, 0.0f), burst; // hit: with the backwash
    if (p.walls > 0.0f) {
        std::vector<u32> enclosed; // stands on the masonry itself
        for (int j = 1; j < N - 1; ++j)
            for (int i = 1; i < N - 1; ++i) {
                const size_t k = i + static_cast<size_t>(j) * N;
                int blocked = 0;
                for (const size_t q : {k - 1, k + 1, k - N, k + N}) {
                    const bool masonry = wall(k, q);
                    const float solid = masonry ? 1.0f : cliff(k, q);
                    if (solid <= 0.0f) continue;
                    blocked += masonry;
                    const float against = std::clamp((T[q] - T[k]) * speed(f.depth[k]) / CELL, 0.0f, 1.0f); // 1 = head on, 0 = along the wall
                    hit[k] = std::max(hit[k], p.walls * solid * glm::smoothstep(0.1f, 0.6f, against) * glm::smoothstep(0.15f, 0.8f, H[k]));
                }
                if (blocked == 4) enclosed.push_back(static_cast<u32>(k));
            }
        for (size_t k = 0; k < count; ++k) H[k] *= 1.0f + 0.35f * hit[k], B[k] = std::max(B[k], hit[k]), F[k] = std::max(F[k], hit[k]);
        for (const u32 k : enclosed)
            for (std::vector<float>* v : {&H, &B, &F}) (*v)[k] = 0.25f * ((*v)[k - 1] + (*v)[k + 1] + (*v)[k - N] + (*v)[k + N]);
        burst = hit;
        for (int pass = 0; pass < 3; ++pass) { // the backwash
            const std::vector<float> old = hit;
            for (int j = 1; j < N - 1; ++j)
                for (int i = 1; i < N - 1; ++i) {
                    const size_t k = i + static_cast<size_t>(j) * N;
                    if (f.depth[k] <= 0.05f) continue;
                    for (const size_t q : {k - 1, k + 1, k - N, k + N})
                        if (!wall(k, q)) hit[k] = std::max(hit[k], 0.65f * old[q]);
                    F[k] = std::max(F[k], hit[k]);
                }
        }
        for (int j = 1; j < N - 1; ++j)
            for (int i = 1; i < N - 1; ++i) {
                const size_t k = i + static_cast<size_t>(j) * N;
                if (f.depth[k] > 0.05f) continue;
                float most = 0.0f;
                size_t before = k;
                for (const size_t q : {k - 1, k + 1, k - N, k + N})
                    if (const float c = cliff(q, k); c * H[q] > most) most = c * H[q], before = q;
                if (before == k) continue;
                const float c = cliff(before, k);
                H[k] = c * H[before], B[k] = c * B[before], F[k] = c * F[before];
                T[k] = std::min(T[k], T[before] + CELL / speed(f.depth[before]));
                water[k] = c * f.depth[before], hit[k] = hit[before], burst[k] = burst[before];
            }
    }
    auto m = std::make_shared<Map>();
    m->corner = f.corner;
    // Whole periods more or less look the same: only the rest is kept.
    m->start = std::fmod((to.x * f.corner.x + to.y * f.corner.y) / cDeep, 4096.0 * p.period);
    m->swell = swell;
    m->words.resize(WORDS);
    const auto smooth = [&](const std::vector<float>& v, int i, int j) { // the cells are coarse
        float s = 0.0f, w = 0.0f;
        for (int b = -1; b <= 1; ++b)
            for (int a = -1; a <= 1; ++a) {
                const int x = i + a, z = j + b;
                if (x < 0 || z < 0 || x >= N || z >= N) continue;
                const size_t c = i + static_cast<size_t>(j) * N, across = x + static_cast<size_t>(j) * N, down = i + static_cast<size_t>(z) * N, to = x + static_cast<size_t>(z) * N;
                if (a && b ? (wall(c, across) || wall(across, to)) && (wall(c, down) || wall(down, to)) : (a || b) && wall(c, to)) continue; // the other side of a wall
                const float g = (a ? 1.0f : 2.0f) * (b ? 1.0f : 2.0f);
                s += g * v[x + static_cast<size_t>(z) * N], w += g;
            }
        return s / w;
    };
    for (int j = 0; j < N; ++j)
        for (int i = 0; i < N; ++i) {
            const size_t k = i + static_cast<size_t>(j) * N;
            // Swell far from the shallows belongs to the waves of the wind (waves.glsl), unless it is about to hit a cliff.
            const float d = f.depth[k], shown = std::max(1.0f - glm::smoothstep(p.deep, 2.5f * p.deep, d), std::min(1.4f * hit[k], 1.0f));
            const float edge = static_cast<float>(std::min(std::min(i, j), std::min(N - 1 - i, N - 1 - j)));
            const float fade = std::min(edge / 12.0f, 1.0f) * shown;
            const float h = smooth(H, i, j) * fade, b = smooth(B, i, j) * fade, fo = smooth(F, i, j) * fade;
            const auto byte = [](float v) { return static_cast<u32>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
            const float hard = burst.empty() ? 0.0f : burst[k] * std::min(edge / 12.0f, 1.0f);
            m->words[2 * k] = (std::bit_cast<u32>(std::min(T[k], 1e5f)) & ~15u) | static_cast<u32>(hard * 15.0f + 0.5f);
            if (hard > 0.03f) m->burst = std::max(m->burst, h);
            m->words[2 * k + 1] = byte(h / 5.0f) | (byte(b) << 8) | (byte(fo) << 16) | (byte(water[k] / 12.75f) << 24);
            if (d < 0.8f * p.deep || hit[k] > 0.0f) m->highest = std::max(m->highest, h);
        }
    return m->highest > 0.05f ? m : nullptr;
}

void Surf::update(dvec2 observer, float windSpeed, const DepthFn& depth, const WallFn& walls, const SubmitFn& submit) {
    if (pending_.valid() && pending_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        Result r = pending_.get();
        floor_ = std::move(r.floor), map_ = std::move(r.map), swell_ = r.swell;
    }
    if (pending_.valid()) return;
    const float swell = params.swell + params.wind * windSpeed;
    const dvec2 off = floor_ ? glm::abs(observer - floor_->corner - dvec2(0.5 * SIZE * CELL)) : dvec2(1e9);
    const bool moved = again_ || std::max(off.x, off.y) > 0.15 * SIZE * CELL;
    if (!moved && (!floor_->sea || std::abs(swell - swell_) < 0.15f)) {
        settled_ = true;
        return;
    }
    settled_ = false, again_ = false;
    auto task = std::make_shared<std::packaged_task<Result()>>([=, old = moved ? nullptr : floor_, p = params] {
        Result r;
        r.floor = old ? old : read(observer, depth, walls);
        r.map = run(*r.floor, swell, p);
        r.swell = swell;
        return r;
    });
    pending_ = task->get_future();
    submit([task] { (*task)(); });
}

float Surf::sprayAt(dvec2 at, float over, double time) const {
    if (!map_ || map_->highest <= 0.0f || params.strength <= 0.0f || over < -1.0f) return 0.0f;
    if (over > std::max(1.2f * params.splash * map_->burst, 2.6f * map_->highest + 1.0f) * params.strength) return 0.0f;
    constexpr float REACH = 14.0f; // m
    const dvec2 in = (at - map_->corner) / static_cast<double>(CELL);
    const ivec2 mid(glm::floor(in));
    float most = 0.0f;
    for (int z = std::max(mid.y - 1, 0); z <= std::min(mid.y + 2, SIZE - 1); ++z)
        for (int x = std::max(mid.x - 1, 0); x <= std::min(mid.x + 2, SIZE - 1); ++x) {
            const float away = static_cast<float>(glm::length(in - dvec2(x, z))) * CELL;
            if (away > REACH) continue;
            const u32 first = map_->words[2 * static_cast<size_t>(x + z * SIZE)], second = map_->words[2 * static_cast<size_t>(x + z * SIZE) + 1];
            const float high = static_cast<float>(second & 255u) / 255.0f * 5.0f * params.strength, breaks = static_cast<float>(second >> 8 & 255u) / 255.0f;
            const float burst = static_cast<float>(first & 15u) / 15.0f;
            if (high < 0.2f) continue;
            const double phase = (time - map_->start - std::bit_cast<float>(first & ~15u)) / params.period;
            const float age = static_cast<float>((phase - std::floor(phase + 0.1)) * params.period);
            if (age < 0.0f) continue;
            const float hard = glm::smoothstep(0.05f, 0.6f, burst), thrown = params.splash * high * hard, tumbling = 2.0f * high + 0.5f;
            const float jet = std::sqrt(hard) * glm::smoothstep(1.2f, 0.5f, over / std::max(thrown, 0.1f)) * std::exp(-0.35f * age);
            const float foam = breaks * glm::smoothstep(1.3f, 0.5f, over / tumbling) * std::exp(-0.6f * age) * std::min(high, 1.0f);
            most = std::max(most, std::max(jet, 0.8f * foam) * glm::smoothstep(REACH, 4.0f, away));
        }
    return most;
}

void Surf::reset() {
    if (pending_.valid()) pending_.wait(), pending_ = {};
    floor_ = nullptr, map_ = nullptr, settled_ = false;
}

} // namespace vox
