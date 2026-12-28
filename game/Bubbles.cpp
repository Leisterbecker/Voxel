#include "Bubbles.hpp"

#include "core/Hash.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace vox {

void Bubbles::breathe(const Frame& f, float start) {
    // Out of the corners of the mouth, a little in front of the face, so they rise past the eyes.
    const vec3 right = glm::normalize(glm::cross(f.forward, vec3(0, 1, 0)) + vec3(1e-5f, 0, 0));
    ++seed_;
    for (const float side : {-1.0f, 1.0f}) {
        Column c;
        c.at = f.mouth + dvec3(f.forward * 0.34f + right * (side * 0.17f) - vec3(0, 0.2f, 0)) / static_cast<double>(voxel_);
        c.height = std::min(static_cast<float>((f.surface - c.at.y) * voxel_), 40.0f); // farther up nobody sees them
        c.start = start + (side > 0 ? 0.15f : 0.0f);
        c.end = c.start + 0.9f;
        c.rate = 9.0f;
        c.spread = 0.09f;
        c.radius = 0.0065f;
        c.rise = 0.36f;
        c.seed = static_cast<float>(seed_ * 2 % 1000) + (side > 0 ? 1.0f : 0.0f);
        bursts_.push_back(c);
    }
}

// Air a falling body drags along: `length` s of dense bubbles around it.
void Bubbles::plunge(const Frame& f, float start, float length) {
    ++seed_;
    Column c;
    c.at = f.mouth + dvec3(f.forward * 0.6f - vec3(0, 0.5f, 0)) / static_cast<double>(voxel_);
    c.height = std::min(static_cast<float>((f.surface - c.at.y) * voxel_), 40.0f); // farther up nobody sees them
    c.start = start;
    c.end = start + length;
    c.rate = 70.0f;
    c.spread = 0.5f;
    c.radius = 0.0075f;
    c.rise = 0.45f;
    c.seed = static_cast<float>(seed_ * 2 % 1000);
    bursts_.push_back(c);
}

void Bubbles::test(const Frame& f, float age, bool deep) {
    voxel_ = f.generator ? f.generator->voxelSize() : voxel_;
    if (deep) plunge(f, f.time - age, 0.6f);
    else breathe(f, f.time - age);
}

void Bubbles::collect(const Frame& f) {
    fixed_.clear();
    const double range = 16.0 / voxel_;
    const auto add = [&](double x, double z, float rate, float spread, float radius, Column::Kind kind, u64 seed) {
        const auto w = f.generator->waterAt(x, z);
        const float height = (w.water - w.height) * voxel_;
        // The same water as around the camera, deep enough for a chain.
        if (height < 0.4f || std::abs(static_cast<double>(w.water) - f.surface) * voxel_ > 0.5) return;
        Column c;
        c.at = dvec3(x, w.height, z);
        c.height = height;
        c.rate = rate;
        c.spread = spread;
        c.radius = radius;
        c.rise = 0.28f;
        c.kind = kind;
        c.seed = static_cast<float>(seed % 1000);
        fixed_.push_back(c);
    };
    // Rotting mud: single chains out of the bed, many in brown and murky water.
    const double cell = 3.5 / voxel_;
    const i64 cx = static_cast<i64>(std::floor(f.eye.x / cell)), cz = static_cast<i64>(std::floor(f.eye.z / cell));
    const i64 n = static_cast<i64>(std::ceil(range / cell));
    const auto here = f.generator->waterAt(f.eye.x, f.eye.z);
    const float murky = std::clamp((here.medium.absorb.b - 0.1f) / 0.6f, 0.0f, 1.0f);
    // Nothing rots like that in the deep sea.
    const float share = (here.water - here.height) * voxel_ > 100.0f ? 0.0f : density * glm::mix(0.05f, 0.3f, murky);
    for (i64 dz = -n; dz <= n; ++dz)
        for (i64 dx = -n; dx <= n; ++dx) {
            const u64 h = hashCombine(hashCombine(0xb0bb1e5ull, static_cast<u64>(cx + dx)), static_cast<u64>(cz + dz));
            if (static_cast<float>(h & 0xffff) / 65536.0f >= share) continue;
            const double x = (static_cast<double>(cx + dx) + static_cast<double>((h >> 16) & 0xff) / 255.0) * cell;
            const double z = (static_cast<double>(cz + dz) + static_cast<double>((h >> 24) & 0xff) / 255.0) * cell;
            if (glm::length(dvec2(x - f.eye.x, z - f.eye.z)) < range) add(x, z, 2.0f, 0.035f, 0.0095f, Column::Chains, h >> 32);
        }
    for (const auto& s : f.generator->springsNear(f.eye, range * 1.5))
        for (int i = 0; i < 3; ++i) {
            const double a = 2.1 * i, r = 0.35 * s.radius;
            add(s.center.x + r * std::cos(a), s.center.z + r * std::sin(a), 6.0f, 0.12f, 0.0065f, Column::Steady, 17u * static_cast<u64>(i) + 5u);
        }
    // Methane seeps (D-U31): the gas dissolves in the water and never reaches the surface from the deep.
    std::vector<WorldGenerator::SeepVent> vents;
    f.generator->seepVentsNear(dvec2(f.eye.x, f.eye.z), range, vents);
    for (const auto& v : vents) {
        const size_t before = fixed_.size();
        add(v.at.x, v.at.z, 0.25f * v.rate * density, 0.03f + 0.02f * v.rate, 0.006f, Column::Gas, v.seed);
        if (fixed_.size() == before) continue;
        Column& c = fixed_.back();
        c.skin = 0.8f * glm::smoothstep(250.0f, 400.0f, c.height); // cold and pressure coat the gas in white hydrate
        c.height = std::min(c.height, 12.0f + 8.0f * v.rate);
    }
    // White water: the fall drags air down into its pool.
    for (const auto& w : f.falls) {
        if (glm::length(w.lip - f.eye) > 2.0 * range) continue;
        const dvec2 side(-w.dir.y, w.dir.x);
        const int parts = std::clamp(static_cast<int>(w.width * voxel_ / 0.8f), 1, 5);
        for (int i = 0; i < parts; ++i) {
            const double off = ((i + 0.5) / parts - 0.5) * w.width;
            const double ahead = 0.8 + 0.35 * std::sin(2.4 * i + 1.0); // m, a ragged front
            const dvec2 p = dvec2(w.lip.x, w.lip.z) + dvec2(w.dir) * (ahead / voxel_) + side * off;
            const size_t before = fixed_.size();
            add(p.x, p.y, 20.0f, 0.95f, 0.008f, Column::White, 31u * static_cast<u64>(i) + 3u);
            if (fixed_.size() == before) continue;
            Column& c = fixed_.back(); // only as deep as the water plunges
            const float deep = std::min(c.height, 0.5f + 0.35f * std::sqrt(w.drop * voxel_));
            c.at.y += (c.height - deep) / voxel_;
            c.height = deep;
        }
    }
}

void Bubbles::update(const Frame& f) {
    if (!f.generator) return;
    voxel_ = f.generator->voxelSize();
    eye_ = f.eye;
    diving_ = f.diving && density > 0.0f;
    if (std::abs(f.time - lastTime_) > 5.0f) { // the clock was set
        bursts_.clear();
        nextBreath_ = f.time + 1.5f;
        plungeEnd_ = 0;
    }
    lastTime_ = f.time;
    if (f.breathing && !wasBreathing_) {
        if (f.sinking > 1.0f) plungeEnd_ = f.time + 1.5f, nextPlunge_ = f.time;
        nextBreath_ = f.time + 2.0f;
    }
    wasBreathing_ = f.breathing;
    // As long as the body still sinks fast after the jump, or the bubbles would stay behind above it.
    if (f.breathing && f.time < plungeEnd_ && f.time >= nextPlunge_ && f.sinking > 0.7f) {
        plunge(f, f.time, 0.18f);
        nextPlunge_ = f.time + 0.16f;
    }
    if (f.breathing && f.time >= nextBreath_) {
        breathe(f, f.time);
        nextBreath_ = f.time + 4.2f + 0.8f * std::sin(static_cast<float>(seed_) * 2.4f);
    }
    std::erase_if(bursts_, [&](const Column& c) { return f.time > c.end + c.height / (0.8f * c.rise); });
    if (!diving_) return;
    // The waterfalls are listed by the game now and then, after a jump a little later than the camera.
    double key = density + static_cast<double>(f.falls.size());
    for (const auto& w : f.falls) key += w.lip.x + 3.0 * w.lip.z;
    if (glm::length(f.eye - collectedAt_) * voxel_ > 1.5 || std::abs(f.surface - surface_) > 2.0 || key != sources_) {
        sources_ = key;
        collectedAt_ = f.eye;
        surface_ = f.surface;
        collect(f);
    }
}

std::string Bubbles::describe() const {
    std::string s = std::format("Blasen: {} Quellen, {} Schuebe{}", fixed_.size(), bursts_.size(), diving_ ? "" : " (Kamera nicht im Wasser)");
    for (const Column& c : fixed_)
        s += std::format("\n  {:.1f} {:.1f} {:.1f} m, {:.1f} m hoch, {:.0f}/s{}", c.at.x * voxel_, c.at.y * voxel_, c.at.z * voxel_, c.height,
                         4.0f * c.rate, c.kind == Column::Chains ? ", Kette" : (c.kind == Column::White ? ", Weisswasser" : (c.kind == Column::Gas ? ", Gas" : "")));
    return s;
}

void Bubbles::write(FrameUniforms& u, i64vec3 origin) const {
    u.bubbleInfo = vec4(0.0f);
    if (!diving_) return;
    std::vector<const Column*> near;
    near.reserve(bursts_.size() + fixed_.size());
    for (const Column& c : bursts_) near.push_back(&c);
    for (const Column& c : fixed_) near.push_back(&c);
    const auto dist = [&](const Column* c) { return glm::length(dvec2(c->at.x - eye_.x, c->at.z - eye_.z)); };
    // The nearest ones, drawn from far to near.
    std::sort(near.begin(), near.end(), [&](const Column* a, const Column* b) { return dist(a) < dist(b); });
    if (near.size() > MAX_BUBBLE_COLUMNS) near.resize(MAX_BUBBLE_COLUMNS);
    std::reverse(near.begin(), near.end());
    int n = 0;
    for (const Column* c : near) {
        if (c->height <= 0.0f) continue;
        u.bubbles[3 * n] = vec4(vec3(c->at - dvec3(origin)), c->height);
        u.bubbles[3 * n + 1] = vec4(c->start, c->end, c->rate, c->spread);
        u.bubbles[3 * n + 2] = vec4(c->radius, c->rise, c->seed, static_cast<float>(c->kind) + c->skin);
        ++n;
    }
    u.bubbleInfo.x = static_cast<float>(n);
}

} // namespace vox
