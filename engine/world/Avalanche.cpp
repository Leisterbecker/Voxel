#include "world/Avalanche.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>

namespace vox {

namespace {
float smooth(float a, float b, float x) { // also for a > b
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
constexpr float G = 9.81f;
constexpr float RUNOUT = 0.72f; // share of the way after which the snow begins to pile up; as in avalanche.glsl

// The cells around the observer with bilinear reads.
struct Patch {
    int n = 0;
    float spacing = 1.0f;
    dvec2 corner{0.0};
    std::vector<Avalanche::Cell> cells;
    const Avalanche::Cell& at(int x, int z) const {
        return cells[static_cast<size_t>(std::clamp(z, 0, n - 1)) * static_cast<size_t>(n) + static_cast<size_t>(std::clamp(x, 0, n - 1))];
    }
    bool inside(dvec2 xz) const {
        const dvec2 q = (xz - corner) / static_cast<double>(spacing);
        return q.x >= 2.0 && q.y >= 2.0 && q.x < n - 3 && q.y < n - 3;
    }
    float height(dvec2 xz) const {
        const dvec2 q = (xz - corner) / static_cast<double>(spacing), f = glm::floor(q);
        const int x = static_cast<int>(f.x), z = static_cast<int>(f.y);
        const vec2 k(q - f);
        return glm::mix(glm::mix(at(x, z).height, at(x + 1, z).height, k.x), glm::mix(at(x, z + 1).height, at(x + 1, z + 1).height, k.x), k.y);
    }
    vec2 slope(dvec2 xz) const { // rise per m
        const double d = 0.75 * spacing;
        return vec2(height(xz + dvec2(d, 0.0)) - height(xz - dvec2(d, 0.0)), height(xz + dvec2(0.0, d)) - height(xz - dvec2(0.0, d))) /
               static_cast<float>(2.0 * d);
    }
    // Can one see `to` (some m above the ground) from the eye of someone at `from`?
    bool sees(dvec2 from, dvec2 to, float above) const {
        const float a = height(from) + 2.0f, b = height(to) + above;
        const int n = std::clamp(static_cast<int>(glm::length(to - from) / spacing), 2, 80);
        for (int i = 1; i < n; ++i) {
            const float k = static_cast<float>(i) / static_cast<float>(n);
            if (height(glm::mix(from, to, static_cast<double>(k))) > glm::mix(a, b, k)) return false;
        }
        return true;
    }
    const Avalanche::Cell& nearest(dvec2 xz) const {
        const dvec2 q = glm::floor((xz - corner) / static_cast<double>(spacing) + 0.5);
        return at(static_cast<int>(q.x), static_cast<int>(q.y));
    }
};
} // namespace

void Avalanche::Params::load(const nlohmann::json& j) {
    auto pair = [&](const char* key, vec2& v) {
        if (j.contains(key)) v = vec2(j.at(key).at(0).get<float>(), j.at(key).at(1).get<float>());
    };
    strength = std::clamp(j.value("strength", strength), 0.0f, 3.0f);
    perHour = std::max(j.value("perHour", perHour), 0.0f);
    pair("slope", slope);
    pair("distance", distance);
    minDrop = std::max(j.value("minDrop", minDrop), 10.0f);
    pair("width", width);
    friction = std::clamp(j.value("friction", friction), 0.05f, 1.0f);
    drag = std::max(j.value("drag", drag), 100.0f);
    crack = std::clamp(j.value("crack", crack), 0.0f, 30.0f);
    settle = std::max(j.value("settle", settle), 0.5f);
    heap = std::clamp(j.value("heap", heap), 0.0f, 1.2f);
    buryHours = std::max(j.value("buryHours", buryHours), 0.1f);
    carry = std::clamp(j.value("carry", carry), 0.0f, 20.0f);
}

Avalanche::CoverFn Avalanche::Conditions::coverFn() const {
    return [c = cover, line = snowLine, wide = snowLineWidth, above = snowLineCover](float altitude) {
        return std::max(c, smooth(line, line + std::max(wide, 1.0f), altitude) * above);
    };
}

std::optional<Avalanche::Path> Avalanche::find(const Params& p, const Terrain& terrain, dvec2 observer, const CoverFn& cover, u64 seed) {
    Patch land;
    land.n = 160;
    land.spacing = std::ceil(2.4f * p.distance.y / static_cast<float>(land.n));
    // Samples and dice belong to places in the world: a step to the side does not change the outcome.
    const dvec2 cell = glm::floor(observer / static_cast<double>(land.spacing)) - 0.5 * land.n;
    land.corner = cell * static_cast<double>(land.spacing);
    land.cells.resize(static_cast<size_t>(land.n) * static_cast<size_t>(land.n));
    terrain.cells(land.corner, land.n, land.spacing, land.cells.data());
    Rng rng(seed);

    // Places where a slab can break, the ones above a hollow and close to the observer first.
    struct Start {
        dvec2 xz;
        float score;
    };
    std::vector<Start> starts;
    const vec2 tans(std::tan(glm::radians(p.slope.x)), std::tan(glm::radians(p.slope.y)));
    for (int z = 3; z < land.n - 3; ++z)
        for (int x = 3; x < land.n - 3; ++x) {
            const Cell& c = land.at(x, z);
            if (c.trees > 2.0f || c.water) continue;
            const dvec2 xz = land.corner + dvec2(x, z) * static_cast<double>(land.spacing);
            const float away = static_cast<float>(glm::length(xz - observer));
            if (away < p.distance.x || away > p.distance.y) continue;
            const float steep = glm::length(land.slope(xz));
            if (steep < tans.x || steep > tans.y || cover(c.height) < 0.7f) continue;
            const u64 h = hash3(static_cast<i64>(cell.x) + x, static_cast<i64>(cell.y) + z, 0, seed);
            starts.push_back({xz, static_cast<float>(h & 0xFFFFFFu) / 16777216.0f * std::exp(-away / 1100.0f)});
        }
    if (starts.empty()) return std::nullopt;
    const size_t tries = std::min<size_t>(starts.size(), 60);
    std::partial_sort(starts.begin(), starts.begin() + static_cast<std::ptrdiff_t>(tries), starts.end(), [](const Start& a, const Start& b) { return a.score > b.score; });

    std::optional<Path> best;
    float bestValue = 0.0f;
    for (size_t i = 0; i < tries; ++i) {
        // Up to the edge where the steep part begins, then down: along the slope, but with the momentum it has.
        dvec2 at = starts[i].xz;
        for (int k = 0; k < 12; ++k) {
            const vec2 g = land.slope(at);
            const float steep = glm::length(g);
            const dvec2 up = at + dvec2(g / std::max(steep, 1e-3f)) * 15.0;
            const float s = glm::length(land.slope(up));
            if (!land.inside(up) || s < tans.x || s > tans.y || land.nearest(up).trees > 2.0f || cover(land.height(up)) < 0.7f) break;
            at = up;
        }
        constexpr float STEP = 10.0f;
        std::vector<dvec2> line{at};
        std::vector<float> speeds{0.0f};
        const vec2 first = land.slope(at);
        vec2 dir = -first / std::max(glm::length(first), 1e-3f);
        float v = 2.0f, fastest = 0.0f, woods = 0.0f, steepest = 0.0f;
        int slow = 0;
        for (int k = 0; k < 330; ++k) {
            const vec2 g = land.slope(at);
            const float steep = glm::length(g);
            if (steep > 1e-3f) dir = glm::normalize(dir * (0.4f + 0.03f * v) - g);
            const dvec2 next = at + dvec2(dir * STEP);
            if (!land.inside(next) || land.nearest(next).water) break;
            const float down = (land.height(at) - land.height(next)) / STEP, c = 1.0f / std::sqrt(1.0f + down * down);
            const float v2 = v * v + 2.0f * STEP / c * (G * (down * c - p.friction * c) - G * v * v / p.drag);
            if (v2 < 4.0f) break;
            v = std::sqrt(v2);
            slow = v < 0.42f * fastest ? slow + 1 : 0; // it creeps on for a while in a gentle valley, not for ever
            if (slow > 12) break;
            fastest = std::max(fastest, v);
            steepest = std::max(steepest, down);
            woods += land.nearest(next).trees > 2.0f ? 1.0f : 0.0f;
            at = next;
            line.push_back(at);
            speeds.push_back(v);
        }
        const float drop = land.height(line.front()) - land.height(line.back());
        if (line.size() < 12 || drop < p.minDrop || drop > 1.0f * STEP * static_cast<float>(line.size()) || fastest < 14.0f || // no rock faces
             woods > 0.35f * static_cast<float>(line.size())) continue;
        double closest = 1e9;
        for (const dvec2& q : line) closest = std::min(closest, glm::length(q - observer));
        // One that the observer can watch, best of all.
        int seen = 0;
        for (size_t q = 0; q < 8; ++q) seen += land.sees(observer, line[q * (line.size() - 1) / 7], 12.0f) ? 1 : 0;
        const float value = std::min(drop, 500.0f) * (0.5f + rng.uniform()) * (0.1f + static_cast<float>(seen) / 8.0f) / (300.0f + static_cast<float>(closest));
        if (value <= bestValue) continue;
        bestValue = value;
        // Evenly spaced nodes, the ground below them exact.
        Path path;
        path.drop = drop;
        path.steepest = steepest;
        const float length = STEP * static_cast<float>(line.size() - 1), wide = rng.range(p.width.x, p.width.y) * smooth(60.0f, 400.0f, drop) + 0.5f * p.width.x;
        const int count = std::clamp(static_cast<int>(length / 14.0f) + 1, 8, MAX_NODES);
        for (int k = 0; k < count; ++k) {
            const float s = length * static_cast<float>(k) / static_cast<float>(count - 1), q = s / STEP;
            const size_t a = std::min(static_cast<size_t>(q), line.size() - 2);
            const float f = q - static_cast<float>(a), share = s / length;
            Node node;
            const dvec2 xz = glm::mix(line[a], line[a + 1], static_cast<double>(f));
            node.position = dvec3(xz.x, 0.0, xz.y);
            node.along = s;
            node.speed = std::max(glm::mix(speeds[a], speeds[a + 1], f), 3.0f);
            node.half = wide * (0.75f + 0.25f * smooth(0.0f, 0.2f, share)) * (1.0f + 0.35f * smooth(RUNOUT, 1.0f, share));
            path.nodes.push_back(node);
        }
        best = std::move(path);
    }
    if (!best) return best;
    for (size_t k = 0; k < best->nodes.size(); ++k) {
        Node& n = best->nodes[k];
        n.position.y = terrain.exact(dvec2(n.position.x, n.position.z));
        if (k == 0) continue;
        const Node& b = best->nodes[k - 1];
        const float ds = static_cast<float>(glm::length(n.position - b.position));
        n.arrival = b.arrival + 2.0f * ds / (n.speed + b.speed);
    }
    best->drop = static_cast<float>(best->nodes.front().position.y - best->nodes.back().position.y);
    return best;
}

void Avalanche::start(Path p) {
    path_ = std::move(p);
    age_ = 0.0f;
    marks_ = 1.0f;
    ++count_;
}

void Avalanche::end() {
    path_ = {};
    requested_ = false;
    holdAt_.reset();
    marks_ = age_ = 0.0f;
}

void Avalanche::reset() {
    if (pending_.valid()) pending_.wait();
    pending_ = {};
    end();
}

void Avalanche::update(float dt, float gameHours, const Conditions& c, dvec3 observer, const SearchFn& search) {
    // Loose new snow on the slopes: a day of heavy snowfall fills it up, it settles within two days.
    fresh_ = std::clamp(fresh_ + c.snowfall * gameHours / 9.0f - fresh_ * gameHours / 40.0f, 0.0f, 1.0f);
    const float loaded = smooth(0.15f, 0.8f, fresh_) * (0.5f + 0.5f * smooth(5.0f, 14.0f, c.wind));
    const float thaw = 0.45f * smooth(0.0f, 7.0f, c.temperature) * (1.0f - 0.7f * smooth(10.0f, 20.0f, c.temperature)) * // a hot valley lies far below the snow
                       smooth(0.02f, 0.3f, fresh_);
    danger_ = std::min(loaded + thaw, 1.0f) * std::max(c.cover, c.snowLineCover);
    pause_ = std::max(pause_ - gameHours, 0.0f);

    if (alive()) {
        age_ = holdAt_ ? params.crack + *holdAt_ : age_ + dt;
        const bool atRest = running() > path_.duration() + 5.0f * params.settle;
        if (atRest && !holdAt_) marks_ -= gameHours * (1.0f + 4.0f * c.snowfall + 0.3f * std::max(c.temperature, 0.0f)) / params.buryHours;
        const dvec3 d = observer - path_.nodes[path_.nodes.size() / 2].position;
        if (marks_ <= 0.0f || glm::length(dvec2(d.x, d.z)) > 9000.0) end();
    }
    if (pending_.valid() && pending_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        if (auto p = pending_.get()) start(std::move(*p));
        else holdAt_.reset();
        pause_ = alive() ? 6.0f : 1.0f;
    }
    if (pending_.valid() || !search) return;
    // The next one: only after the last has come to rest.
    const bool rest = !alive() || running() > path_.duration() + 6.0f * params.settle;
    const bool chance = c.simulated && rest && pause_ <= 0.0f && params.strength > 0.0f && rng_.uniform() < params.perHour * danger_ * gameHours;
    if (!requested_ && !chance) return;
    if (chance && !requested_) holdAt_.reset();
    requested_ = false;
    pending_ = search(dvec2(observer.x, observer.z), c.coverFn(), rng_.next());
}

dvec3 Avalanche::front() const {
    if (!alive()) return dvec3(0.0);
    const float t = running();
    for (size_t k = 1; k < path_.nodes.size(); ++k) {
        const Node &a = path_.nodes[k - 1], &b = path_.nodes[k];
        if (t < b.arrival) return glm::mix(a.position, b.position, static_cast<double>(std::clamp((t - a.arrival) / std::max(b.arrival - a.arrival, 1e-3f), 0.0f, 1.0f)));
    }
    return path_.nodes.back().position;
}

float Avalanche::frontSpeed() const {
    if (!sliding()) return 0.0f;
    const float t = running();
    for (size_t k = 1; k < path_.nodes.size(); ++k) {
        const Node &a = path_.nodes[k - 1], &b = path_.nodes[k];
        if (t < b.arrival) return glm::mix(a.speed, b.speed, std::clamp((t - a.arrival) / std::max(b.arrival - a.arrival, 1e-3f), 0.0f, 1.0f));
    }
    return 0.0f;
}

Avalanche::Near Avalanche::nearest(dvec2 xz) const { // as avalancheNear in avalanche.glsl
    Near r;
    float best = 1e30f;
    for (size_t k = 1; k < path_.nodes.size(); ++k) {
        const Node &a = path_.nodes[k - 1], &b = path_.nodes[k];
        const vec2 e(static_cast<float>(b.position.x - a.position.x), static_cast<float>(b.position.z - a.position.z));
        const vec2 q(static_cast<float>(xz.x - a.position.x), static_cast<float>(xz.y - a.position.z));
        const float f = std::clamp(glm::dot(q, e) / std::max(glm::dot(e, e), 1e-3f), 0.0f, 1.0f);
        const vec2 off = q - e * f;
        const float d = glm::dot(off, off);
        if (d >= best) continue;
        best = d;
        r.i = static_cast<int>(k) - 1;
        r.k = f;
        r.side = std::sqrt(d);
        r.half = glm::mix(a.half, b.half, f);
        r.along = glm::mix(a.along, b.along, f);
        r.arrival = glm::mix(a.arrival, b.arrival, f);
        r.speed = glm::mix(a.speed, b.speed, f);
        r.ground = static_cast<float>(glm::mix(a.position.y, b.position.y, static_cast<double>(f)));
        r.dir = e / std::max(glm::length(e), 1e-3f);
    }
    return r;
}

Avalanche::Grip Avalanche::gripAt(dvec3 at) const {
    Grip g;
    if (!alive() || running() <= 0.0f || running() > path_.duration() + 4.0f) return g;
    const Near n = nearest(dvec2(at.x, at.z));
    const float since = running() - n.arrival;
    if (n.i < 0 || since < 0.0f || since > 6.0f) return g;
    // The dense part: some meters high, as wide as the track. It slows down behind the front and in the runout.
    const float above = static_cast<float>(at.y) - n.ground;
    g.force = (1.0f - smooth(0.75f, 1.05f, n.side / n.half)) * (1.0f - smooth(3.5f, 6.0f, since)) * smooth(2.0f, 7.0f, n.speed) *
              (1.0f - smooth(6.0f, 14.0f, std::abs(above)));
    const Node &a = path_.nodes[static_cast<size_t>(n.i)], &b = path_.nodes[static_cast<size_t>(n.i) + 1];
    g.velocity = vec3(glm::normalize(b.position - a.position)) * std::min(params.carry, n.speed) * g.force;
    return g;
}

float Avalanche::reaches(dvec3 at) const {
    if (!alive()) return -1.0f;
    const Near n = nearest(dvec2(at.x, at.z));
    const float left = n.arrival - running();
    if (n.i < 0 || n.side > 1.4f * n.half || n.along <= 1.0f || std::abs(static_cast<float>(at.y) - n.ground) > 15.0f) return -1.0f;
    return left;
}

Avalanche::Snow Avalanche::snowAt(dvec2 xz) const {
    Snow s;
    if (!alive() || marks_ <= 0.0f || running() <= 0.0f) return s;
    const Near n = nearest(xz);
    if (n.i < 0) return s;
    const float in = (1.0f - smooth(0.8f, 1.0f, n.side / n.half)) * smooth(0.0f, 2.0f, running() - n.arrival) * std::min(3.0f * marks_, 1.0f);
    const float pile = smooth(RUNOUT, 0.88f, n.along / path_.length());
    s.share = 1.0f - 0.75f * in * (1.0f - pile);
    s.heap = 0.7f * params.heap * in * pile * smooth(0.0f, 0.5f, marks_);
    return s;
}

float Avalanche::roar() const {
    if (!alive() || running() <= 0.0f) return 0.0f;
    const float after = running() - path_.duration();
    return smooth(0.0f, 3.0f, running()) * (after > 0.0f ? std::exp(-after / 2.5f) : 0.35f + 0.65f * smooth(4.0f, 30.0f, frontSpeed()));
}

} // namespace vox
