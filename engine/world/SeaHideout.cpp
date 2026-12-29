// What smugglers built in a sea grotto (D-H24). See SeaHideout.hpp.
#include "world/SeaHideout.hpp"

#include "world/Chunk.hpp"
#include "world/VoxelModel.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vox {
namespace {
using Prop = SeaHideout::Prop;
using T = Prop::Type;
constexpr MaterialId KEEP = 0xFFFF;
constexpr float PI = std::numbers::pi_v<float>;

int cell(float v, float size) { return static_cast<int>(std::floor(v / size)); }
float roll(u64 seed, int a, int b = 0) { return hashToFloat(hash3(a, b, 0, seed)); }
bool box(vec3 q, vec3 lo, vec3 hi) { return glm::all(glm::greaterThanEqual(q, lo)) && glm::all(glm::lessThan(q, hi)); }

// Barrel along y from 0 to `tall`.
MaterialId barrel(vec3 q, float tall, u64 seed, const HideoutMaterials& m) {
    if (q.y < 0.0f || q.y >= tall) return KEEP;
    const float t = 2.0f * q.y / tall - 1.0f, r = 0.42f * tall * (1.0f - 0.2f * t * t), d = std::hypot(q.x, q.z);
    if (d >= r) return KEEP;
    if (std::abs(std::abs(t) - 0.55f) < 0.13f && d > r - 1.1f) return m.ironDark;
    if (d < r - 1.0f && q.y >= tall - 1.0f) return roll(seed, 1) < 0.3f ? m.plankWet : m.timber; // the lid lies a little lower
    return cell(std::atan2(q.z, q.x), 0.55f) & 1 ? m.plank : m.timber;
}

MaterialId crate(vec3 q, float s, float tall, u64 seed, const HideoutMaterials& m) {
    const float ax = std::abs(q.x), az = std::abs(q.z);
    if (ax >= s || az >= s || q.y < 0.0f || q.y >= tall) return KEEP;
    const bool open = roll(seed, 2) < 0.35f;
    if (open && ax < s - 1.0f && az < s - 1.0f && q.y > 1.0f) {
        if (q.y >= tall - 2.0f) return AIR;
        return roll(seed, cell(q.x, 2.0f) * 31 + cell(q.z, 2.0f), 5) < 0.4f && q.y >= tall - 4.0f ? m.bottle : m.straw;
    }
    const int edges = (ax >= s - 1.0f) + (az >= s - 1.0f) + (q.y < 1.0f || q.y >= tall - 1.0f);
    return edges >= 2 ? m.timber : m.plank;
}

MaterialId lampBox(vec3 q, const HideoutMaterials& m) {
    if (std::max(std::abs(q.x), std::abs(q.z)) >= 1.5f || q.y < 0.0f || q.y >= 4.0f) return KEEP;
    return q.y < 1.0f || q.y >= 3.0f ? m.ironDark : m.lamp;
}

// Hull of the boat: < 1 inside. Bow at +x, stern cut off.
float hull(vec3 q, float half, float wide) {
    const float t = q.x / half, k = t > 0.0f ? 1.0f - t * t * t : 1.0f - 0.35f * t * t;
    if (std::abs(t) >= 1.0f || k <= 0.0f) return 9.0f;
    const float sheer = 1.0f * t * t, low = -3.0f, h = (q.y - low) / (8.0f + sheer);
    if (h < 0.0f || q.y > 5.0f + 2.0f * sheer) return 9.0f;
    return std::abs(q.z) / (wide * k * std::min(1.0f, 0.55f + 0.75f * h));
}
MaterialId boat(vec3 q, vec3 size, const HideoutMaterials& m) {
    const float f = hull(q, size.x, size.z);
    if (f >= 1.0f) {
        // An oar on each side, and the mooring line.
        if (std::abs(std::abs(q.z) - size.z - 0.5f) < 0.6f && std::abs(q.y - 5.0f) < 0.6f && std::abs(q.x + 2.0f) < 11.0f && std::abs(q.x + 2.0f) > 5.0f) return m.plank;
        return KEEP;
    }
    // Closed all around: every neighbour must be inside as well.
    const bool shell = hull(q - vec3(0, 1.6f, 0), size.x, size.z) >= 1.0f || hull(q + vec3(1.6f, 0, 0), size.x, size.z) >= 1.0f || hull(q - vec3(1.6f, 0, 0), size.x, size.z) >= 1.0f ||
                       hull(q + vec3(0, 0, 1.6f), size.x, size.z) >= 1.0f || hull(q - vec3(0, 0, 1.6f), size.x, size.z) >= 1.0f;
    if (shell) return q.y >= 4.0f ? m.timber : q.y < 1.0f ? m.tar : m.plank;
    if (q.y < -1.0f) return m.plank;
    if (q.y >= 2.0f && q.y < 3.0f && (std::abs(q.x + 9.0f) < 1.5f || std::abs(q.x - 5.0f) < 1.5f)) return m.plank; // benches
    if (q.y < 3.0f && glm::length((q - vec3(-14.0f, -0.5f, 0.0f)) / vec3(3.0f, 3.0f, 3.5f)) < 1.0f) return m.sack;
    if (std::hypot(q.x - 11.0f, q.z) < 2.6f && std::hypot(q.x - 11.0f, q.z) > 1.0f && q.y < 0.0f) return m.rope;
    return AIR;
}

// Three boulders leaning on each other over the shaft, a hollow in them, a cleft towards +x. y = 0: ground.
MaterialId boulders(vec3 q, u64 seed, const HideoutMaterials& m, const MaterialId* rock) {
    const auto stone = [&](vec3 c, vec3 r, int k) {
        const vec3 o = q - c;
        // Flattened by a few cuts, so they look broken and not like eggs.
        float d = 1.0f - glm::length(o / r);
        for (int i = 0; i < 5; ++i) {
            const float a = 2.0f * PI * roll(seed, k, i), up = 0.9f * roll(seed, k, i + 10) - 0.1f;
            const vec3 n = glm::normalize(vec3(std::cos(a), up, std::sin(a)));
            d = std::min(d, 0.86f - glm::dot(o / r, n));
        }
        return d + 0.07f * valueNoise3(q * 0.16f, seed + static_cast<u64>(k));
    };
    const auto solid = [&](vec3 at) {
        const vec3 keep = q;
        q = at;
        const float d = std::max({stone(vec3(-6, 6, 0), vec3(30, 33, 31), 1), stone(vec3(13, 1, 22), vec3(19, 24, 15), 2), stone(vec3(16, 0, -21), vec3(16, 17, 14), 3)});
        q = keep;
        return d > 0.0f;
    };
    const float r = std::hypot(q.x, q.z), bend = 3.0f * std::sin(q.x * 0.12f);
    const bool shaft = r < 9.0f && q.x < 9.0f;
    if (q.y < 0.0f) {
        if (shaft) return KEEP;                  // cut by the cave
        return r < 24.0f && q.y >= -20.0f ? rock[static_cast<size_t>(valueNoise3(q * 0.2f, seed) > 0.2f)] : KEEP;
    }
    const bool hollow = glm::length((q - vec3(3.0f, 0.0f, 0.0f)) / vec3(19.0f, 25.0f, 13.0f)) < 1.0f;
    const bool cleft = q.x > 0.0f && q.x < 46.0f && std::abs(q.z - bend) < 6.0f && q.y < 22.0f;
    if (hollow || cleft) {
        // Ivy hangs over the cleft where it leaves the rock.
        if (cleft && q.x > 26.0f && q.x < 28.0f && q.y > 11.0f + 7.0f * roll(seed, cell(q.z, 1.0f), 40) && solid(vec3(q.x, 24.0f, q.z))) return m.ivy;
        return AIR;
    }
    if (!solid(q)) return KEEP;
    const float n = valueNoise3(q * 0.09f, seed + 9);
    if (!solid(q + vec3(0, 1.5f, 0)) && n > -0.25f) return m.moss;
    if (n > 0.45f && !solid(q * 1.06f)) return m.ivy;
    return rock[n < -0.3f ? 1 : n > 0.3f ? 2 : 0];
}
} // namespace

void SeaHideout::furnish(Rng& rng, float doorSlope) {
    const auto add = [&](T type, vec3 at, vec2 dir, vec3 size, float reach) { props.push_back({type, at, dir, size, rng.next() >> 16, reach}); };
    const vec2 side(-u.y, u.x);
    // The shore first: everything stands on it.
    add(T::Ground, centre, u, vec3(ra, up, rb), 1.1f * ra);
    pier = (doorSlope > 0.0f ? -1.0f : 1.0f) * rng.range(0.08f, 0.2f) * rb;
    pierLength = std::min(0.6f * ra, 105.0f) + 10.0f;
    add(T::Jetty, place(edge, pier, 0.0f), u, vec3(pierLength, 7.0f, 60.0f), pierLength + 70.0f);
    const float boatSide = rng.chance(0.5f) ? 1.0f : -1.0f;
    const float half = rng.range(18.0f, 23.0f), wide = rng.range(7.0f, 8.5f);
    // Far enough out for the floor to lie below its keel.
    const float berth = edge - 30.0f - half;
    add(T::Boat, place(berth, pier + boatSide * (9.5f + wide), 0.0f), -u, vec3(half, 0.0f, wide), half + 6.0f);
    add(T::Lantern, place(edge - pierLength + 3.0f, pier - boatSide * 5.0f, TERRACE), u, vec3(15.0f, 0, 0), 20.0f);
    add(T::Lantern, place(edge - 6.0f, pier + boatSide * 5.0f, TERRACE), u, vec3(15.0f, 0, 0), 20.0f);
    add(T::Crane, place(berth + 14.0f, pier + boatSide * 4.0f, TERRACE), side * boatSide, vec3(28.0f, 17.0f, 0), 34.0f);

    // Goods on the shore, away from the way between jetty and passage.
    std::vector<vec3> taken; // along, across, radius
    const auto spot = [&](float r, vec2& out, float hug) {
        for (int k = 0; k < 240; ++k) {
            const float a = rng.range(edge + r + 1.0f, 0.95f * ra), c = rng.range(-0.8f, 0.8f) * rb;
            if (!inside(a + r, std::abs(c) + r, TERRACE + 16.0f, 0.95f)) continue;
            if (k < 160 && inside(a + r, std::abs(c) + r, TERRACE + 16.0f, hug)) continue; // goods stand along the walls
            const float t = std::clamp((a - edge) / std::max(0.8f * ra - edge, 1.0f), 0.0f, 1.0f);
            const float way = a < 0.8f * ra ? glm::mix(pier, 0.0f, t) : (a - 0.8f * ra) * doorSlope;
            if (std::abs(c - way) < r + 9.0f) continue;
            bool ok = true;
            for (const vec3& o : taken) ok &= std::hypot(o.x - a, o.y - c) > o.z + r;
            if (!ok) continue;
            taken.push_back({a, c, r}), out = {a, c};
            return true;
        }
        return false;
    };
    const auto put = [&](T type, float r, vec3 size, float hug, int quarter = -1) {
        vec2 p;
        if (!spot(r, p, hug)) return;
        const int q = quarter >= 0 ? quarter : rng.rangeInt(0, 3);
        const vec2 dirs[4] = {u, side, -u, -side};
        const float a = std::atan2(dirs[q].y, dirs[q].x) + rng.range(-0.12f, 0.12f);
        add(type, place(p.x, p.y, TERRACE), {std::cos(a), std::sin(a)}, size, r + 24.0f);
    };
    put(T::Table, 12.0f, vec3(0), 0.0f);
    put(T::Hammock, 14.0f, vec3(0), 0.6f, 1);
    put(T::Chest, 7.0f, vec3(0), 0.75f, 2);
    for (int k = 0; k < 2; ++k) put(T::Lantern, 3.0f, vec3(15.0f, 0, 0), 0.6f);
    for (int k = rng.rangeInt(2, 3); k > 0; --k) put(T::BarrelPile, 12.0f, vec3(10.0f, 0, 0), 0.6f);
    for (int k = rng.rangeInt(5, 8); k > 0; --k) put(T::Crate, 7.5f, vec3(rng.range(4.0f, 6.5f), rng.range(7.0f, 11.0f), rng.uniform()), 0.55f);
    for (int k = rng.rangeInt(5, 9); k > 0; --k) put(T::Barrel, 5.0f, vec3(rng.range(9.0f, 12.0f), 0, 0), 0.5f);
    for (int k = rng.rangeInt(2, 4); k > 0; --k) put(T::Sacks, 7.0f, vec3(0), 0.5f);
    for (int k = 0; k < 2; ++k) put(T::Rope, 5.0f, vec3(4.0f, 0, 0), 0.0f);
}

void SeaHideout::draw(MaterialId* ws, vec3 base, float step, const HideoutMaterials& m, const MaterialId* rock, const MaterialRegistry& mats, float flood, MaterialId water) const {
    constexpr int N = CHUNK_SIZE;
    const float size = N * step;
    for (const Prop& p : props) {
        const vec3 away = glm::max(glm::max(base - p.at, p.at - (base + size)), vec3(0.0f));
        if (std::max({away.x, away.y, away.z}) >= p.reach) continue;
        const ivec3 lo = glm::clamp(ivec3(glm::floor((p.at - p.reach - base) / step)), ivec3(0), ivec3(N)), hi = glm::clamp(ivec3(glm::ceil((p.at + p.reach - base) / step)), ivec3(0), ivec3(N));
        for (int z = lo.z; z < hi.z; ++z)
            for (int y = lo.y; y < hi.y; ++y)
                for (int x = lo.x; x < hi.x; ++x) {
                    const vec3 w = base + (vec3(x, y, z) + 0.5f) * step, o = w - p.at;
                    const vec3 q(o.x * p.u.x + o.z * p.u.y, o.y, o.z * p.u.x - o.x * p.u.y);
                    MaterialId& dst = ws[voxelIndex(x, y, z)];
                    MaterialId v = KEEP;
                    switch (p.type) {
                    case T::Ground: { // trodden level, the walls above it cleared
                        if (q.y < -6.0f || q.x < edge - 40.0f || !inside(q.x, q.z, q.y, 1.0f)) break;
                        const float top = std::min(TERRACE, TERRACE - 0.55f * (edge - q.x));
                        if (q.y < top) {
                            if (dst == AIR || mats.isLiquid(dst) || mats.isPlant(dst) || (q.y >= top - 1.0f && valueNoise3(q * 0.07f, p.seed) < 0.3f)) v = m.sand;
                        } else if (q.y >= 0.0f && q.y < TERRACE + 20.0f && inside(q.x, q.z, q.y, 0.95f)) v = AIR;
                        break;
                    }
                    case T::Jetty: {
                        const float along = -q.x; // out over the water
                        if (along < -2.0f || along > p.size.x || std::abs(q.z) > p.size.y + 1.0f) break;
                        if (q.y >= TERRACE - 1.0f && q.y < TERRACE) {
                            const int k = cell(along, 2.5f);
                            const float skew = 1.2f * roll(p.seed, k, 1);
                            if (std::abs(q.z) < p.size.y - skew && (roll(p.seed, k, 2) > 0.07f || along < 12.0f)) v = roll(p.seed, k, 3) < 0.3f ? m.plankWet : m.plank;
                        } else if (q.y >= TERRACE - 3.0f && q.y < TERRACE - 1.0f && std::abs(std::abs(q.z) - 4.5f) < 1.0f) v = m.timber;
                        const float bay = std::fmod(along + 0.5f, 15.0f);
                        if (along > 6.0f && bay < 2.0f && std::abs(std::abs(q.z) - 6.5f) < 1.0f && q.y > -p.size.z && q.y < TERRACE + (cell(along, 15.0f) % 2 ? 4.0f : 0.0f))
                            if (dst == AIR || mats.isLiquid(dst) || mats.isPlant(dst)) v = q.y < 2.0f ? m.tar : m.timber;
                        break;
                    }
                    case T::Boat: v = boat(q, p.size, m); break;
                    case T::Barrel: v = barrel(q, p.size.x, p.seed, m); break;
                    case T::BarrelPile:
                        for (const vec2 c : {vec2(-4.4f, 4.2f), vec2(4.4f, 4.2f), vec2(0.0f, 11.4f)})
                            if (v == KEEP) v = barrel(vec3(q.x - c.x, q.z + 0.5f * p.size.x, q.y - c.y), p.size.x, p.seed, m);
                        if (q.y < 1.0f && q.y >= 0.0f && v == KEEP && std::abs(std::abs(q.x) - 9.0f) < 1.0f && std::abs(q.z) < 4.0f) v = m.timber; // wedges
                        break;
                    case T::Crate:
                        v = crate(q, p.size.x, p.size.y, p.seed, m);
                        if (v == KEEP && p.size.z > 0.5f && roll(p.seed, 2) >= 0.35f) v = crate(q - vec3(0.8f, p.size.y, -0.6f), p.size.x - 1.5f, p.size.y - 1.0f, p.seed + 1, m);
                        break;
                    case T::Sacks:
                        for (int k = 0; k < 4 && v == KEEP; ++k) {
                            const vec3 c(k == 3 ? 0.0f : 3.6f * std::cos(2.1f * static_cast<float>(k)), k == 3 ? 5.0f : 2.0f, k == 3 ? 0.0f : 3.6f * std::sin(2.1f * static_cast<float>(k)));
                            const vec3 s = (q - c) / vec3(4.0f, 2.8f, 3.2f);
                            if (glm::length(s) < 1.0f) v = std::abs(q.x - c.x - 2.4f) < 0.6f && k != 3 ? m.rope : m.sack;
                        }
                        if (q.y < 0.0f) v = KEEP;
                        break;
                    case T::Rope: {
                        const float r = std::hypot(q.x, q.z);
                        if (q.y >= 0.0f && q.y < 3.0f && r < p.size.x - 0.4f * q.y && r > 1.6f) v = m.rope;
                        break;
                    }
                    case T::Table:
                        if (box(q, vec3(-8, 7, -5), vec3(8, 8, 5))) v = m.plank;
                        else if (q.y >= 0.0f && q.y < 7.0f && std::abs(std::abs(q.x) - 6.0f) < 1.0f && std::abs(std::abs(q.z) - 3.0f) < 1.0f) v = m.timber;
                        else if (box(q, vec3(-4, 8, -3), vec3(4, 9, 3))) v = box(q, vec3(-1, 8, -1), vec3(1, 9, 0)) ? m.tar : m.map; // a chart
                        else if (q.y >= 8.0f && q.y < 9.0f + roll(p.seed, cell(q.x, 1.0f), cell(q.z, 1.0f)) && box(q, vec3(4, 8, 1), vec3(7, 10, 4)) && roll(p.seed, cell(q.x, 1.0f), cell(q.z, 1.0f) + 50) < 0.6f) v = m.coin;
                        else if (v = lampBox(q - vec3(-6, 8, -2), m); v != KEEP) break;
                        else if (std::hypot(std::abs(q.x) - 1.0f, std::abs(q.z) - 9.0f) < 2.3f && q.y >= 0.0f && q.y < 5.0f && q.x * q.z > -30.0f) v = q.y >= 4.0f ? m.plank : m.timber; // stools
                        break;
                    case T::Chest:
                        if (box(q, vec3(-3, 0, -5), vec3(3, 5, 5))) {
                            const bool in = box(q, vec3(-2, 1, -4), vec3(2, 5, 4));
                            v = in ? (q.y < 3.0f + 1.6f * roll(p.seed, cell(q.x, 1.0f), cell(q.z, 1.0f)) ? m.coin : AIR) : std::abs(std::abs(q.z) - 3.5f) < 0.6f ? m.ironDark : m.timber;
                        } else if (box(q, vec3(-4.5f, 4, -5), vec3(-3, 10, 5))) v = std::abs(std::abs(q.z) - 3.5f) < 0.6f ? m.ironDark : m.timber; // the lid stands open
                        break;
                    case T::Hammock: {
                        if (std::abs(std::abs(q.x) - 12.0f) < 1.0f && std::abs(q.z) < 1.0f && q.y >= 0.0f && q.y < 15.0f) v = m.timber;
                        const float sag = 6.0f + 7.0f * (q.x / 11.0f) * (q.x / 11.0f), w2 = 3.6f * (1.0f - std::pow(std::abs(q.x) / 11.0f, 3.0f)) + 0.6f;
                        if (std::abs(q.x) < 11.0f && std::abs(q.z) < w2 && std::abs(q.y - sag - 0.12f * q.z * q.z) < 0.9f) v = std::abs(q.x) > 8.5f ? m.rope : m.cloth;
                        break;
                    }
                    case T::Crane: { // x: out over the boat
                        const float h = p.size.x, arm = p.size.y;
                        if (std::abs(q.x) < 1.5f && std::abs(q.z) < 1.5f && q.y >= 0.0f && q.y < h) v = m.timber;
                        else if (std::abs(q.z) < 1.0f && q.x > -4.0f && q.x < arm + 1.0f && std::abs(q.y - h + 1.5f) < 1.0f) v = m.timber;
                        else if (std::abs(q.z) < 1.0f && q.x > 0.0f && q.x < 9.0f && std::abs(q.y - (h - 11.0f + q.x)) < 1.0f) v = m.timber;
                        else if (std::abs(q.x - arm + 0.5f) < 0.6f && std::abs(q.z) < 0.6f && q.y >= 14.0f && q.y < h - 1.0f) v = m.rope;
                        else if (std::abs(q.x + 2.5f) < 1.2f && std::hypot(q.y - 8.0f, q.z) < 2.4f) v = m.rope; // winch
                        else if (v = crate(q - vec3(arm - 0.5f, 7.0f, 0.0f), 3.5f, 7.0f, p.seed | 1, m); v == AIR) v = m.straw;
                        break;
                    }
                    case T::Lantern:
                        if (std::abs(q.x) < 1.0f && std::abs(q.z) < 1.0f && q.y >= 0.0f && q.y < p.size.x) v = m.timber;
                        else v = lampBox(q - vec3(0, p.size.x, 0), m);
                        break;
                    case T::Frame: // x: along the passage; at: on its floor
                        if (std::abs(q.x) < 1.2f && std::abs(q.z) < 12.0f && q.y >= -3.0f && q.y < 22.0f) {
                            if (q.y >= 20.0f || std::abs(q.z) >= 9.0f) v = m.timber;
                        } else if (p.size.x > 0.5f) v = lampBox(q - vec3(2.0f, 14.0f, 9.0f), m);
                        break;
                    case T::Curtain: // old sailcloth, drawn half aside
                        if (dst == AIR && q.y >= 0.0f && q.y < 24.0f && std::abs(q.z) < 14.0f) {
                            if (q.y >= 21.0f && q.y < 22.0f && std::abs(q.x) < 0.6f) v = m.timber;
                            else if (q.y < 21.0f && q.z > -1.0f && std::abs(q.x - 1.3f * std::sin(q.z * 1.3f)) < 0.8f && q.y > 1.0f + 2.0f * roll(p.seed, cell(q.z, 2.0f))) v = m.cloth;
                        }
                        break;
                    case T::Ladder: // from its foot up; the rock lies at +x
                        if (q.y >= 0.0f && q.y < p.size.x) {
                            if (q.x >= 7.0f && q.x < 8.0f && std::abs(q.z) < 3.0f && (std::abs(q.z) >= 2.0f || std::fmod(q.y, 3.0f) < 1.0f)) v = m.ladder;
                            else if (q.x >= 8.0f && q.x < 14.0f && std::abs(q.z) < 5.0f) v = q.x < 9.0f ? (std::abs(q.z) >= 4.0f ? m.timber : m.plank) : rock[0]; // boards on the rock
                            else if (q.x > -6.0f && q.x < 8.0f && std::abs(q.z) < 5.0f) v = AIR;
                        }
                        break;
                    case T::Boulders:
                        v = boulders(q, p.seed, m, rock);
                        // Broken stone as a ramp, where the ground falls away before the cleft.
                        if (v == KEEP && q.x > 18.0f && q.x < 54.0f && q.y > -30.0f && std::abs(q.z) < 9.0f && q.y < -0.6f * (q.x - 20.0f) + 1.5f * valueNoise3(q * 0.3f, p.seed) && (dst == AIR || mats.isPlant(dst)))
                            v = rock[valueNoise3(q * 0.25f, p.seed + 3) > 0.1f ? 1 : 0];
                        break;
                    }
                    if (v != KEEP) dst = v == AIR && w.y < flood ? water : v;
                }
    }
}

} // namespace vox
