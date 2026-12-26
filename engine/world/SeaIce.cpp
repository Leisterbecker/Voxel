#include "world/SeaIce.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace vox {

namespace {

// Bit-exact copies of hash32 / hash3i / hashF / valueNoise2 in shaders/common.glsl.
u32 hash32(u32 x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}
u32 hash3i(ivec3 p) {
    return hash32(static_cast<u32>(p.x) * 73856093u ^ hash32(static_cast<u32>(p.y) * 19349663u ^ hash32(static_cast<u32>(p.z) * 83492791u)));
}
float hashF(ivec3 p) { return static_cast<float>(hash3i(p) & 0xFFFFFFu) / 16777216.0f; }

float valueNoise2(dvec2 p) {
    const dvec2 fl = glm::floor(p);
    const ivec2 i(fl);
    vec2 f(p - fl);
    f = f * f * (3.0f - 2.0f * f);
    const float a = hashF(ivec3(i, 0)), b = hashF(ivec3(i + ivec2(1, 0), 0));
    const float c = hashF(ivec3(i + ivec2(0, 1), 0)), d = hashF(ivec3(i + ivec2(1, 1), 0));
    return glm::mix(glm::mix(a, b, f.x), glm::mix(c, d, f.x), f.y);
}

} // namespace

void SeaIceParams::load(const nlohmann::json& j) {
    freezeAt = j.value("freezeAt", freezeAt);
    waterLagDays = std::max(j.value("waterLagDays", waterLagDays), 1.0f);
    growth = j.value("growth", growth);
    melt = j.value("melt", melt);
    maxIce = j.value("maxIce", maxIce);
    breakUp = j.value("breakUp", breakUp);
    closing = std::max(j.value("closing", closing), 1.0f);
    stormWind = std::max(j.value("stormWind", stormWind), 1.0f);
    stormOpening = j.value("stormOpening", stormOpening);
    carry = std::max(j.value("carry", carry), 0.01f);
    floeSize = std::max(j.value("floeSize", floeSize), 1.0f);
}

void SeaIceState::step(const SeaIceParams& p, float air, float wind, float days) {
    const float frost = p.freezeAt - air; // > 0: it freezes
    if (ice <= 0.0f) {
        open = frost > 0.0f || air < water ? open * std::exp(-0.15f * days) : 1.0f; // no floes left; what forms next is a closed skin
        water += (air - water) * (1.0f - std::exp(-days / p.waterLagDays));
        if (water > p.freezeAt) return;
        water = p.freezeAt;
        ice = 0.004f;
    }
    if (frost > 0.0f) {
        ice = std::min(std::sqrt(ice * ice + p.growth * p.growth * frost * days), std::max(p.maxIce, ice));
        open *= std::exp(-frost * days / p.closing);
    } else {
        const float loss = -p.melt * frost * days;
        const float left = std::max(1.0f - loss / ice, 0.0f);
        open = 1.0f - (1.0f - open) * std::pow(left, p.breakUp);
        ice = ice > loss ? ice - loss : 0.0f;
    }
    // Storms tear the sheet open; the leads freeze over again.
    const float storm = std::max(wind / p.stormWind - 1.0f, 0.0f);
    open = std::max(open, std::min(open + p.stormOpening * storm * days, 0.25f));
}

SeaIceState SeaIceState::season(const SeaIceParams& p, float mean, float amplitude, float phase) {
    constexpr int YEARS = 3, STEPS = 73;
    SeaIceState s;
    s.water = std::max(mean, p.freezeAt);
    s.ice = mean < p.freezeAt - 6.0f ? 0.5f * p.maxIce : 0.0f; // where it never melts it is old
    for (int i = -YEARS * STEPS + 1; i <= 0; ++i) {
        const float t = phase + static_cast<float>(i) / STEPS;
        s.step(p, mean - amplitude * std::cos(6.2831853f * t), 6.0f, 365.0f / STEPS);
    }
    return s;
}

float SeaIceField::thickness(dvec2 xz) const {
    const vec2 d(xz - ref);
    const float h = level + glm::dot(levelAcross, d);
    if (h < -0.06f) return 0.0f;
    const float n = valueNoise2(xz / 1700.0) * 0.6f + valueNoise2(xz / 430.0) * 0.4f - 0.5f;
    return std::max(h + n * (0.05f + 0.3f * std::clamp(h, 0.0f, 1.0f)), 0.0f);
}

float SeaIceField::openAt(dvec2 xz) const {
    const float o = std::clamp(open + glm::dot(openAcross, vec2(xz - ref)), 0.0f, 1.0f);
    return std::clamp(o + 1.8f * std::min(o, 1.0f - o) * (valueNoise2(xz / 140.0) - 0.5f), 0.0f, 1.0f);
}

SeaIceField::Floe SeaIceField::floe(i64vec2 column, double voxelSize) const {
    const float o = 1.0f - std::pow(1.0f - openAt((dvec2(column) + 0.5) * voxelSize), 1.7f); // so that `open` is about the share of water
    const float vs = static_cast<float>(voxelSize);
    const auto cells = [](i64vec2 v, int size, vec2& f) { // cell of `size` voxels and the place in it 0..1
        const i64vec2 c = i64vec2(glm::floor(dvec2(v) / static_cast<double>(size)));
        f = (vec2(ivec2(v - c * static_cast<i64>(size))) + 0.5f) / static_cast<float>(size);
        return ivec2(c);
    };
    // Breaks are neither straight nor smooth: the place is shifted by noise of four sizes.
    constexpr float LENGTH[4] = {47.0f, 15.0f, 4.7f, 1.3f}, SHIFT[4] = {20.0f, 7.5f, 2.2f, 0.6f};
    vec2 bend(0.0f);
    for (int k = 0; k < 4; ++k) {
        vec2 f;
        const ivec2 c = cells(column, std::max(static_cast<int>(std::lround(LENGTH[k] / vs)), 1), f);
        f = f * f * (3.0f - 2.0f * f);
        const auto two = [&](int x, int y) {
            const u32 h = hash3i(ivec3(c + ivec2(x, y), 6047 + k));
            return vec2(static_cast<float>(h & 0xFFFFu), static_cast<float>(h >> 16)) / 65535.0f - 0.5f;
        };
        bend += SHIFT[k] * glm::mix(glm::mix(two(0, 0), two(1, 0), f.x), glm::mix(two(0, 1), two(1, 1), f.x), f.y);
    }
    const auto smooth = [](float a, float b, float x) {
        const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    };
    Floe r;
    float size = floeSize, from = 0.0f; // from: openness at which the plate around has broken
    u32 parent = 6011;
    float room = 0.0f;  // m from here to the plates or larger floes around
    float width = 0.0f; // m, half the lead here
    for (int level = 0; level < 8; ++level) { // 0..3 plates breaking up, 4..7 what drifts in the water between them
        const bool loose = level >= 4;
        vec2 f;
        ivec2 c = cells(column, std::max(static_cast<int>(std::lround(size / vs)), 1), f);
        f += bend / size;
        const vec2 whole = glm::floor(f);
        c += ivec2(whole);
        f -= whole;
        const auto seed = [&](ivec2 at, u32& h) {
            h = hash3i(ivec3(c + at, static_cast<int>(parent & 0x7FFFFFFFu)));
            return vec2(at) + 0.08f + 0.84f * vec2(static_cast<float>(h & 1023u), static_cast<float>((h >> 10) & 1023u)) / 1023.0f;
        };
        ivec2 best(0);
        vec2 a(0.0f);
        u32 ha = 0;
        float da = 1e9f;
        for (int k = 0; k < 9; ++k) {
            const ivec2 at = ivec2(k % 3, k / 3) - 1;
            u32 h;
            const vec2 s = seed(at, h);
            if (const float d = glm::dot(f - s, f - s); d < da) da = d, a = s, ha = h, best = at;
        }
        const float own = static_cast<float>(ha >> 20) / 4095.0f;
        const float shown = loose ? 1.0f : smooth(from - 0.1f, from + 0.05f, o); // seams of a plate about to break
        r.tone = level == 0 ? own : loose ? own : glm::mix(r.tone, own, shown);
        const float left = std::clamp((0.55f + 0.45f * own - o) / 0.25f, 0.0f, 1.0f); // loose floes melt one by one
        const bool there = loose && (hash32(ha) & 1023u) < 560u && left > 0.0f && size < 1.6f * width; // no larger than the lead
        float edge = 1e9f, border = 1e9f;
        for (int k = 0; k < 9; ++k) {
            if (k == 4) continue;
            u32 h;
            const vec2 s = seed(best + ivec2(k % 3, k / 3) - 1, h);
            const float d = glm::dot(0.5f * (a + s) - f, glm::normalize(s - a)) * size;
            // Every seam gives way at its own openness: until then its two sides are one floe.
            const float hold = from + (1.0f - from) * 0.45f * static_cast<float>(hash32(ha ^ h) & 1023u) / 1023.0f;
            const float x = std::max(o - hold, 0.0f) / (1.0f - hold);
            border = std::min(border, d);
            if (!loose && x <= 0.0f) {
                r.seam = std::min(r.seam, d + 2.0f * (1.0f - shown));
                continue;
            }
            const float gap = loose ? size * (0.05f + 0.12f * own + 0.45f * (1.0f - left)) + 0.2f : size * (0.06f * x + 0.7f * x * x * x * x) + 1.6f * x;
            const float e = d - gap, round = std::min(1.5f * gap, 0.2f * size); // corners are worn off
            const float t = std::max(round - std::abs(edge - e), 0.0f) / std::max(round, 1e-3f);
            edge = std::min(edge, e) - 0.25f * round * t * t;
            if (!loose && edge < r.edge && e <= edge + 0.25f * round) width = gap;
        }
        parent = ha;
        size /= 2.7f;
        if (!loose) {
            r.edge = std::min(r.edge, edge);
            from += (1.0f - from) * (0.04f + 0.8f * own);
            if (level < 3 && o > from - 0.1f) continue;
            if (r.edge > -0.8f) break; // on a plate, or right beside it
            room = -r.edge - 0.5f;
            level = 3;
            size = 0.24f * floeSize;
            parent = 6053;
        } else {
            if (there) {
                r.edge = std::max(r.edge, std::min(edge, room));
                break;
            }
            room = std::min(room, border);
            if (room < 0.3f) break;
        }
    }
    return r;
}

bool SeaIceField::carries(i64vec2 column, double voxelSize) const {
    // The collision asks for the same few columns many times a frame.
    struct Entry {
        i64vec2 column{0};
        SeaIceField field;
        bool known = false, carries = false;
    };
    thread_local std::array<Entry, 1024> cache;
    Entry& e = cache[static_cast<size_t>((column.x & 31) | ((column.y & 31) << 5))];
    if (e.known && e.column == column && e.field == *this) return e.carries;
    e = {column, *this, true, thickness((dvec2(column) + 0.5) * voxelSize) >= carry && floe(column, voxelSize).edge > 0.0f};
    return e.carries;
}

} // namespace vox
