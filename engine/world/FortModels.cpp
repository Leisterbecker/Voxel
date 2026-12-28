// Forts on the border wall (D-G55), all long abandoned. Same rules as RuinModels.cpp: masonry in the placeholder stones,
// y = 0 is the first free layer above the ground, 0.1 m. Front (-Z) = the inner, safe side; the border wall meets the
// flanks at x = +-hx, somewhere near z = 0 (it may run up to `aligned` degrees askew, see BorderWall.cpp).
//   wall_fort     the garrison: ramparts with rounded corners, four gates, headquarters, granaries, barracks, and what
//                 later centuries made of it: a tower house in one corner, a sheepfold, a chapel, or nothing but woods
//   wall_fortlet  a gate through the wall with a small yard and two rows of rooms behind it
#include "world/RuinKit.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>
#include <vector>

namespace vox::generators::kit {

namespace {

constexpr int DEEP = -26;

struct Site {
    ModelBuilder& b;
    Rng& rng;
    const Masonry& ms;
    float wear; // 0 nearly whole .. 1 foundations
    MaterialId timber, cobble, turf, earth;
};

// Four walls of a building without a roof; `lo`, `hi` = what is left of them, doors(side, u, y): side 0 -z, 1 +z, 2 -x, 3 +x,
// u = distance from the middle of that wall.
template <class Doors> void house(Site& s, vec2 a, vec2 e, float half, float lo, float hi, Doors&& doors) {
    const u64 k = s.rng.next();
    const vec2 mid = (a + e) * 0.5f;
    for (int side = 0; side < 4; ++side) {
        const bool alongX = side < 2;
        const vec2 p = side == 0 ? a : side == 1 ? vec2(a.x, e.y) : side == 2 ? a : vec2(e.x, a.y);
        const vec2 q = side == 0 ? vec2(e.x, a.y) : side == 1 ? e : side == 2 ? vec2(a.x, e.y) : e;
        const float middle = alongX ? mid.x - a.x : mid.y - a.y;
        wallRun(s.b, p, q, half, DEEP, s.ms, [&](float t) { return broken(t + side * 731.0f, lo, hi, 34.0f, k + side); }, [&](float t, float y) { return doors(side, t - middle, y); });
    }
}

// Streets: worn cobbles, grass growing in from the sides.
void street(Site& s, ivec2 a, ivec2 e, u64 seed) {
    const float hx = 0.5f * (e.x - a.x), hz = 0.5f * (e.y - a.y);
    for (int z = a.y; z <= e.y; ++z)
        for (int x = a.x; x <= e.x; ++x) {
            const float side = hx < hz ? std::abs(x - (a.x + hx)) / hx : std::abs(z - (a.y + hz)) / hz;
            if (valueNoise3(vec3(x * 0.16f, 0.5f, z * 0.16f), seed) + 0.8f * valueNoise3(vec3(x * 0.03f, 3.5f, z * 0.03f), seed) > -0.35f + 0.9f * side * side + 0.5f * s.wear) s.b.set({x, -1, z}, s.cobble);
        }
}

// Square tower with thick walls around a room, open to the inside of the fort at `door`; loses its top on one side.
void squareTower(Site& s, vec2 c, float r, float height, vec2 door, float loss) {
    const u64 k = s.rng.next();
    const float fa = s.rng.range(0.0f, 2.0f * PI);
    const vec2 fallen(std::cos(fa), std::sin(fa));
    s.b.field(vec3(c.x - r - 2, DEEP, c.y - r - 2), vec3(c.x + r + 2, height + 14, c.y + r + 2), [&](vec3 q) -> MaterialId {
        const vec2 d(q.x - c.x, q.z - c.y);
        const float edge = std::max(std::abs(d.x), std::abs(d.y));
        if (edge > r + std::max(0.0f, 10.0f - q.y) * 0.12f) return AIR;
        const float lost = smooth01(glm::dot(d, fallen) / r + 0.25f) * loss;
        float top = std::floor((height * (1.0f - lost) + 7.0f * valueNoise3(vec3(q.x, 0, q.z) * 0.08f, k)) / 3.0f) * 3.0f;
        const float along = std::abs(d.x) > std::abs(d.y) ? d.y : d.x;
        if (lost < 0.04f) top = height + (edge > r - 4.0f && fdiv(static_cast<int>(along + 300.0f), 9) % 2 ? 10.0f : 1.0f);
        if (q.y > top) return AIR;
        const bool inside = edge < r - 9.0f;
        if (inside && q.y > 0.0f) {
            const float floor = std::fmod(q.y, 42.0f);
            if (floor > 38.0f && static_cast<int>(q.x + 900.0f) % 9 < 3 && hashToFloat(hash2(fdiv(static_cast<int>(q.x + 900.0f), 9), static_cast<int>(q.y / 42.0f), k)) > 0.35f + 0.5f * lost) return s.timber;
            return AIR;
        }
        const bool towards = glm::dot(d, door) > (r - 10.0f) * glm::length(door);
        if (towards && pointedArch(along, q.y, 5.5f, 0.0f, 13.0f)) return AIR;
        if (!inside && std::abs(along) < 1.2f + 0.15f * (r - edge) && std::fmod(q.y, 42.0f) > 16.0f && std::fmod(q.y, 42.0f) < 28.0f && !towards) return AIR; // slits
        return s.ms.at(static_cast<int>(along + 400.0f), static_cast<int>(std::floor(q.y)) + 60, static_cast<int>(r - edge));
    });
    if (loss > 0.0f) debris(s.b, s.rng, vec3(c.x + fallen.x * (r + 10.0f), 0, c.y + fallen.y * (r + 10.0f)), 20.0f, static_cast<int>(16 + 46 * loss), s.ms);
}

// Heaps of fallen stone, shrubs and trees that took over.
void overgrow(Site& s, Ctx& c, ivec2 half, int trees, int shrubs, int grass, u64 seed) {
    const LeafTones oak = wildLeaves(c), birch{c.mats.id("birch_leaves_dark"), c.mats.id("birch_leaves"), c.mats.id("birch_leaves_light")};
    const auto spot = [&](float margin) {
        vec3 p(0);
        for (int k = 0; k < 24; ++k) {
            p = vec3(s.rng.range(-half.x + margin, half.x - margin), 0, s.rng.range(-half.y + margin, half.y - margin));
            bool free = true;
            for (int i = 0; i < 9 && free; ++i) free = s.b.get(ivec3(p) + ivec3((i % 3 - 1) * 7, 3, (i / 3 - 1) * 7)) == AIR;
            if (free) break;
        }
        return p;
    };
    for (int i = 0; i < trees; ++i) {
        const bool pale = s.rng.chance(0.5f);
        selfSownTree(s.b, s.rng, spot(30.0f), s.rng.range(60.0f, 125.0f), c.mats.id(pale ? "birch_bark" : "oak_bark"), pale ? birch : oak);
    }
    for (int i = 0; i < shrubs; ++i) shrub(s.b, s.rng, spot(16.0f), s.rng.range(4.0f, 9.0f), oak);
    meadow(s.b, s.rng, c, -half, half, grass, seed, [](ivec3) { return true; });
}

struct Gate { vec2 at, out; float half; }; // middle of the passage on the line of the wall, unit vector outwards

VoxelModel wallFort(Ctx& c) {
    Rng& rng = c.rng;
    const Masonry ms = masonry(c);
    const float hx = 238.0f, hz = 208.0f, round = 58.0f; // line of the curtain wall
    ModelBuilder b({-292, DEEP - 2, -262}, {293, 158, 263}, c.scale);
    const u64 seed = rng.next();
    const float wear = c.num("wear", rng.uniform());
    Site s{b, rng, ms, wear, c.mats.id("timber_dark"), c.mats.id("cobblestone"), c.mats.id("grass"), c.mats.id("dirt")};
    const float H = 54.0f, low = glm::mix(26.0f, 4.0f, wear);
    const float sideZ = -118.0f; // the side gates lie behind the wall
    const std::array<Gate, 4> gates{{{{0, hz}, {0, 1}, 17}, {{0, -hz}, {0, -1}, 17}, {{-hx, sideZ}, {-1, 0}, 13}, {{hx, sideZ}, {1, 0}, 13}}};

    // --- Curtain wall with rounded corners, an earth bank behind it that carried the walk.
    const auto border = [&](vec2 p, float& along) { // distance to the wall line, > 0 outside; metres around the fort
        const vec2 q = glm::abs(p) - vec2(hx - round, hz - round);
        along = std::atan2(p.y / hz, p.x / hx) * 226.0f + 800.0f;
        return glm::length(glm::max(q, vec2(0.0f))) + std::min(std::max(q.x, q.y), 0.0f) - round;
    };
    const u64 ws = rng.next();
    const float bankH = glm::mix(34.0f, 16.0f, wear);
    // The plan is the same at every height: worked out once per column.
    struct Plan { float d = 99.0f, along = 0.0f, top = 0.0f; bool known = false; };
    const float sc = b.scale();
    const int px = static_cast<int>(2 * (hx + 18) * sc) + 4, pz = static_cast<int>(2 * (hz + 18) * sc) + 4;
    std::vector<Plan> plan(static_cast<size_t>(px) * pz);
    const auto planAt = [&](vec2 p) -> const Plan& {
        Plan& c = plan[static_cast<size_t>((p.x + hx + 18) * sc) + static_cast<size_t>((p.y + hz + 18) * sc) * px];
        if (c.known) return c;
        c.known = true;
        float along;
        const float d = border(p, along);
        if (d > 13.0f || d < -62.0f) return c;
        for (const Gate& g : gates)
            if (std::abs(glm::dot(p - g.at, vec2(-g.out.y, g.out.x))) < g.half + (d < -11.0f ? 10.0f : 0.0f) && std::abs(glm::dot(p - g.at, g.out)) < 70.0f) return c;
        c.d = d, c.along = along, c.top = broken(along, low, H, 62.0f, ws);
        if (d > -11.0f) {
            if (c.top > H - 4.0f) c.top = H + (d > 6.0f ? (fdiv(static_cast<int>(along), 10) % 2 ? 4.0f : 11.0f) : 0.0f);
            else c.top += 2.5f * valueNoise3(vec3(p.x * 0.3f, 0.5f, p.y * 0.3f), ws + 1);
        } else {
            const float left = std::min(bankH, c.top + 6.0f); // where the wall broke the bank slid out
            c.top = left * (1.0f - smooth01((-d - 24.0f) / 34.0f)) + 2.5f * valueNoise3(vec3(p.x * 0.07f, 0.5f, p.y * 0.07f), ws + 2);
        }
        return c;
    };
    b.field(vec3(-hx - 16, DEEP, -hz - 16), vec3(hx + 16, H + 14, hz + 16), [&](vec3 q) -> MaterialId {
        const Plan& c = planAt(vec2(q.x, q.z));
        if (c.d > 13.0f || q.y > c.top) return AIR;
        if (c.d <= -11.0f) return q.y > c.top - 1.6f ? s.turf : s.earth;
        if (c.d > 11.0f + std::max(0.0f, 9.0f - q.y) * 0.2f) return AIR;
        return ms.at(static_cast<int>(c.along), static_cast<int>(std::floor(q.y)) + 60, static_cast<int>(c.d + 11.0f));
    });
    // --- Gates: a pair of towers each, the arch between them.
    for (const Gate& g : gates) {
        const vec2 side(-g.out.y, g.out.x);
        const bool main = g.half > 15.0f;
        const float r = main ? 29.0f : 23.0f, tall = main ? 92.0f : 74.0f, loss = std::clamp(rng.range(-0.3f, 0.7f) + 0.55f * wear, 0.0f, 0.95f);
        squareTower(s, g.at + side * (g.half + r) - g.out * 6.0f, r, tall, -g.out, loss);
        squareTower(s, g.at - side * (g.half + r) - g.out * 6.0f, r, tall, -g.out, std::clamp(rng.range(-0.3f, 0.7f) + 0.55f * wear, 0.0f, 0.95f));
        const u64 k = rng.next();
        const bool arch = rng.chance(1.0f - 0.75f * wear);
        const vec2 a = g.at - side * (g.half + 3.0f), e = g.at + side * (g.half + 3.0f);
        if (arch) wallRun(b, a, e, 7.0f, DEEP, ms, [&](float t) { return 50.0f + 3.0f * valueNoise3(vec3(t * 0.1f, 0.5f, 0.5f), k); }, [&](float t, float y) { return pointedArch(t - g.half - 3.0f, y, g.half - 3.0f, 0.0f, 22.0f); });
        else debris(b, rng, vec3(g.at.x - g.out.x * 10.0f, 0, g.at.y - g.out.y * 10.0f), 22.0f, 44, ms);
    }
    // --- Corner towers inside the curve of the wall.
    for (const float sx : {-1.0f, 1.0f})
        for (const float sz : {-1.0f, 1.0f})
            squareTower(s, vec2(sx * (hx - 42.0f), sz * (hz - 42.0f)), 25.0f, 78.0f, vec2(sz * sx > 0 ? -sx : 0.0f, sz * sx > 0 ? 0.0f : -sz), std::clamp(rng.range(-0.1f, 0.8f) + 0.5f * wear, 0.0f, 0.97f));

    // --- Streets.
    const int sz = static_cast<int>(sideZ);
    street(s, {-262, sz - 13}, {262, sz + 13}, seed + 1);
    street(s, {-13, -256}, {13, sz}, seed + 2);
    street(s, {-13, 72}, {13, 256}, seed + 3);

    const auto door = [](float u, float y, float at, float half = 5.0f, float spring = 13.0f) { return pointedArch(u - at, y, half, 0.0f, spring); };
    // --- Headquarters: a court with columns, the hall across, five rooms behind it, the middle one with the strongroom.
    const float hall = glm::mix(74.0f, 26.0f, wear);
    house(s, {-72, -94}, {72, 60}, 4.0f, low * 0.6f, 34.0f, [&](int side, float u, float y) { return side == 0 && pointedArch(u, y, 12.0f, 0.0f, 20.0f); });
    const u64 hs = rng.next();
    for (const float z : {-12.0f, 34.0f})
        wallRun(b, {-72, z}, {72, z}, 4.5f, DEEP, ms, [&](float t) { return broken(t + z * 9.0f, hall * 0.25f, hall, 44.0f, hs); },
                [&](float t, float y) {
                    const float u = t - 72.0f;
                    if (z < 0.0f) return pointedArch(u, y, 13.0f, 0.0f, 26.0f) || pointedArch(std::abs(u) - 40.0f, y, 8.0f, 0.0f, 18.0f) || pointedArch(std::fmod(u + 288.0f, 24.0f) - 12.0f, y, 3.5f, 52.0f, 60.0f);
                    return pointedArch(std::fmod(u + 144.0f + 14.0f, 28.0f) - 14.0f, y, 6.0f, 0.0f, 14.0f);
                });
    for (const float x : {-43.0f, -14.0f, 14.0f, 43.0f}) wallRun(b, {x, 34}, {x, 60}, 3.0f, DEEP, ms, [&](float t) { return broken(t + x, low * 0.5f, 34.0f, 20.0f, hs + 1); }, closed);
    for (int i = 0; i < 18; ++i) { // colonnade: whole columns, stumps, drums on the ground
        const bool sides = i >= 6;
        const vec2 p = sides ? vec2(i % 2 ? 50.0f : -50.0f, -80.0f + ((i - 6) / 2) * 11.5f) : vec2(-50.0f + i * 20.0f, -76.0f);
        if (!sides && std::abs(p.x) < 14.0f) continue;
        const float f = rng.uniform(), h = f < 0.35f * (1.0f - wear) ? 38.0f : f < 0.8f ? rng.range(3.0f, 24.0f) : 0.0f;
        b.box({static_cast<int>(p.x) - 4, -1, static_cast<int>(p.y) - 4}, {static_cast<int>(p.x) + 4, 1, static_cast<int>(p.y) + 4}, ms.light);
        if (h > 0.0f) b.capsule(vec3(p.x, 0, p.y), vec3(p.x, h, p.y), 2.8f, 2.4f, ms.light);
        if (h > 0.0f && h < 30.0f && rng.chance(0.6f)) {
            const float a = rng.range(0, 2 * PI);
            b.capsule(vec3(p.x + std::cos(a) * 9, 2, p.y + std::sin(a) * 9), vec3(p.x + std::cos(a) * 26, 2, p.y + std::sin(a) * 26), 2.6f, 2.5f, ms.light);
        }
    }
    for (int x = -60; x <= 60; ++x) // paving of the court
        for (int z = -88; z < -16; ++z)
            if (valueNoise3(vec3(x * 0.07f, 1.5f, z * 0.07f), seed + 4) > -0.1f + 0.5f * wear && x % 9 && z % 8) b.set({x, -1, z}, ms.light);
    b.box({-7, 0, -2}, {7, 4, 8}, ms.main), b.box({-5, 5, 0}, {5, 14, 6}, ms.light); // altar in the hall
    debris(b, rng, vec3(rng.range(-50.0f, 50.0f), 0, 12), 26.0f, static_cast<int>(40 + 60 * wear), ms);

    // --- Granaries: thick walls with buttresses, the floor on rows of short pillars.
    for (const float x0 : {-186.0f, -134.0f}) {
        house(s, {x0, -92}, {x0 + 42.0f, 58}, 5.0f, low, 46.0f, [&](int side, float u, float y) { return side == 0 && door(u, y, 0.0f, 7.0f, 18.0f); });
        for (int k = 0; k <= 7; ++k)
            for (const float side : {-1.0f, 1.0f}) {
                const float x = x0 + 21.0f + side * 28.0f, z = -84.0f + k * 19.5f, top = rng.range(low, 40.0f);
                for (int y = DEEP; y < static_cast<int>(top); ++y)
                    for (int w = -3; w <= 3; ++w)
                        for (int t = -2; t <= 2; ++t) b.setIfAir({static_cast<int>(x) + t, y, static_cast<int>(z) + w}, ms.at(w + 30, y));
            }
        for (int z = -84; z < 52; z += 10)
            for (int x = static_cast<int>(x0) + 11; x < static_cast<int>(x0) + 36; x += 10)
                if (rng.chance(0.85f)) b.box({x - 1, 0, z - 1}, {x + 1, rng.rangeInt(3, 6), z + 1}, ms.dark);
    }
    // --- House of the commander around a small court.
    house(s, {92, -94}, {186, 58}, 4.0f, low * 0.5f, 36.0f, [&](int side, float u, float y) { return side == 2 && door(u, y, -20.0f, 6.0f); });
    house(s, {120, -58}, {160, 20}, 3.5f, 2.0f, 26.0f, [&](int side, float u, float y) { return door(u, y, 0.0f) || (side > 1 && (door(u, y, -24.0f) || door(u, y, 24.0f))); });
    for (const float z : {-62.0f, -20.0f, 24.0f})
        for (const float x : {92.0f, 160.0f}) wallRun(b, {x, z}, {x + 26.0f, z}, 3.0f, DEEP, ms, [&](float t) { return broken(t + x + z, 0.0f, 24.0f, 18.0f, hs + 2); }, [&](float t, float y) { return door(t, y, 13.0f, 4.0f, 11.0f); });

    // --- Barracks: long rows of rooms with a porch. What later centuries built takes the place of one of them.
    const int later = std::min(static_cast<int>(c.num("later", static_cast<float>(rng.rangeInt(0, 3)))), 3); // 0 nothing, 1 tower house, 2 sheepfold, 3 chapel
    const auto barrack = [&](vec2 a, vec2 e, float front) {
        const float hi = glm::mix(34.0f, 14.0f, wear);
        const bool south = front < 0.0f;
        house(s, a, e, 3.5f, 1.0f, hi, [&](int side, float u, float y) {
            const float t = u + (e.x - a.x) * 0.5f;
            return side == (south ? 0 : 1) && pointedArch(std::fmod(t, 27.0f) - 13.5f, y, 4.5f, 0.0f, 12.0f);
        });
        const u64 k = rng.next();
        for (float x = a.x + 27.0f; x < e.x - 14.0f; x += 27.0f) wallRun(b, {x, a.y}, {x, e.y}, 2.5f, DEEP, ms, [&](float t) { return broken(t + x, 0.0f, hi * 0.8f, 20.0f, k); }, closed);
        for (float x = a.x + 13.0f; x < e.x; x += 27.0f) { // posts of the porch and a hearth in every room
            const float z = south ? a.y - 12.0f : e.y + 12.0f;
            if (rng.chance(0.4f)) b.box({static_cast<int>(x) - 1, 0, static_cast<int>(z) - 1}, {static_cast<int>(x) + 1, rng.rangeInt(2, 20), static_cast<int>(z) + 1}, s.timber);
            const int hz0 = static_cast<int>(south ? e.y - 8.0f : a.y + 5.0f);
            b.box({static_cast<int>(x) - 4, 0, hz0}, {static_cast<int>(x) + 4, 1, hz0 + 4}, ms.dark);
        }
    };
    barrack({20, 84}, {176, 128}, 1.0f);
    barrack({24, -172}, {168, -140}, 1.0f);
    barrack({-168, -172}, {-24, -140}, 1.0f);
    const vec2 yard(-98, 112); // middle of the free quarter
    if (later == 0) barrack({-176, 84}, {-20, 128}, 1.0f);
    if (later == 1) { // tower house of a border family, itself a ruin by now
        squareTower(s, yard, 37.0f, 138.0f, {1, 0}, rng.range(0.0f, 0.55f));
        const u64 k = rng.next();
        for (int i = 0; i < 4; ++i) { // yard wall of robbed stones
            const vec2 q[5] = {{-172, 78}, {-24, 78}, {-24, 152}, {-172, 152}, {-172, 78}};
            wallRun(b, q[i], q[i + 1], 3.5f, DEEP, ms, [&](float t) { return broken(t + i * 97.0f, 4.0f, 26.0f, 28.0f, k); }, [&](float t, float y) { return i == 0 && pointedArch(t - 106.0f, y, 9.0f, 0.0f, 30.0f); });
        }
    } else if (later == 2) { // round sheepfold of loose stones, a hut leaning on it
        const u64 k = rng.next();
        b.field(vec3(yard.x - 50, -6, yard.y - 46), vec3(yard.x + 50, 16, yard.y + 40), [&](vec3 q) -> MaterialId {
            const vec2 d = (vec2(q.x, q.z) - yard) / vec2(1.25f, 1.0f);
            const float r = glm::length(d) - 34.0f - 3.0f * valueNoise3(vec3(d.x * 0.05f, 0.5f, d.y * 0.05f), k), a = std::atan2(d.y, d.x);
            if (std::abs(r) > 3.6f - 0.08f * q.y || std::abs(a + PI * 0.5f) < 0.2f) return AIR;
            const float top = 9.0f + 4.0f * valueNoise3(vec3(a * 3.0f, 1.5f, 0.5f), k + 1);
            const float f = hashToFloat(hash3(fdiv(static_cast<int>(q.x), 3), fdiv(static_cast<int>(q.y), 2), fdiv(static_cast<int>(q.z), 3), k));
            return q.y > top || (q.y > 0.0f && f < 0.07f) ? AIR : f < 0.35f ? ms.dark : f > 0.85f ? ms.light : ms.main;
        });
        house(s, {-172, 92}, {-146, 128}, 3.5f, 10.0f, 22.0f, [&](int side, float u, float y) { return side == 3 && door(u, y, 0.0f, 4.5f, 11.0f); });
        for (int i = 0; i < 5; ++i) b.capsule(vec3(-172, 20, 96 + i * 7), vec3(-146 + rng.range(-12.0f, 0.0f), rng.range(6.0f, 24.0f), 96 + i * 7), 1.0f, 0.9f, s.timber);
    } else if (later == 3) { // chapel out of robbed blocks, graves beside it
        house(s, {-140, 92}, {-66, 130}, 4.5f, 18.0f, 44.0f, [&](int side, float u, float y) { return (side == 2 && pointedArch(u, y, 6.0f, 0.0f, 15.0f)) || (side == 3 && pointedArch(u, y, 5.0f, 16.0f, 30.0f)) || (side < 2 && pointedArch(std::abs(u) - 18.0f, y, 2.6f, 18.0f, 28.0f)); });
        b.box({-78, 0, 106}, {-72, 9, 116}, ms.light);
        for (int i = 0; i < 9; ++i) {
            const vec2 p(-168.0f + (i % 3) * 11.0f, 86.0f + (i / 3) * 17.0f);
            if (rng.chance(0.8f)) slab(b, vec3(p.x, 4, p.y), vec3(1.2f, rng.range(4.5f, 7.5f), 3.2f), rng.range(-0.25f, 0.25f), rng.range(-0.25f, 0.25f), rng.range(-0.2f, 0.2f), ms, rng.next());
        }
    }
    for (int i = 0; i < static_cast<int>(4 + 7 * wear); ++i) debris(b, rng, vec3(rng.range(-180.0f, 180.0f), 0, rng.range(-150.0f, 150.0f)), rng.range(12.0f, 24.0f), rng.rangeInt(18, 46), ms);
    overgrow(s, c, {230, 200}, static_cast<int>(rng.range(3.0f, 7.0f) + 7.0f * wear), static_cast<int>(16 + 22 * wear), 5200, seed + 9);
    for (const MaterialId m : {ms.main, ms.dark, ms.light}) mossTops(b, {-290, 1, -260}, {290, 156, 260}, m, c.mats.id("moss"), 0.3f + 0.15f * wear, seed + 13);
    return b.build();
}

// Fortlet: the wall runs into its outer front, the yard lies behind.
VoxelModel wallFortlet(Ctx& c) {
    Rng& rng = c.rng;
    const Masonry ms = masonry(c);
    ModelBuilder b({-132, DEEP - 2, -172}, {133, 128, 92}, c.scale);
    const u64 seed = rng.next();
    const float wear = rng.uniform();
    Site s{b, rng, ms, wear, c.mats.id("timber_dark"), c.mats.id("cobblestone"), c.mats.id("grass"), c.mats.id("dirt")};
    const float hx = 86.0f, z0 = -138.0f, z1 = 48.0f, H = 52.0f, low = glm::mix(24.0f, 5.0f, wear);
    house(s, {-hx, z0}, {hx, z1}, 10.0f, low, H, [&](int side, float u, float y) { return side < 2 && std::abs(u) < (side ? 40.0f : 15.0f) && y > 0.0f; });
    // Gate tower over the way through the wall, in the outer front.
    const float tall = glm::mix(96.0f, 52.0f, wear);
    const u64 k = rng.next();
    for (const float x : {-37.0f, 37.0f}) wallRun(b, {x, z1 - 60.0f}, {x, z1}, 8.0f, DEEP, ms, [&](float t) { return broken(t + x, tall * 0.55f, tall, 40.0f, k); }, [&](float t, float y) { return pointedArch(t - 26.0f, y, 5.0f, 47.0f, 58.0f); });
    for (const float z : {z1 - 60.0f, z1}) wallRun(b, {-37, z}, {37, z}, 8.0f, DEEP, ms, [&](float t) { return std::max(broken(t + z, tall * 0.5f, tall, 40.0f, k + 1), 46.0f); },
                                                   [&](float t, float y) { return pointedArch(t - 37.0f, y, 15.0f, 0.0f, 22.0f) || pointedArch(std::abs(t - 37.0f) - 11.0f, y, 3.0f, 58.0f, 68.0f); });
    // Rooms on both sides of the yard.
    for (const float side : {-1.0f, 1.0f}) {
        const float x0 = side < 0 ? -76.0f : 34.0f;
        house(s, {x0, z0 + 14.0f}, {x0 + 42.0f, -34.0f}, 3.5f, 2.0f, glm::mix(36.0f, 14.0f, wear), [&](int w, float u, float y) { return w == (side < 0 ? 3 : 2) && pointedArch(std::abs(u) - 22.0f, y, 4.5f, 0.0f, 12.0f); });
        wallRun(b, {x0, -79}, {x0 + 42.0f, -79}, 3.0f, DEEP, ms, [&](float t) { return broken(t + x0, 0.0f, 22.0f, 20.0f, k + 2); }, closed);
    }
    for (int y = 0; y < 34; ++y) // stairs up to the walk
        for (int z = 0; z < 10; ++z) b.box({static_cast<int>(-hx) + 12 + 0, y, -24 + 0 + y}, {static_cast<int>(-hx) + 24, y, 14}, ms.main);
    street(s, {-13, -168}, {13, 90}, seed + 1);
    debris(b, rng, vec3(rng.range(-60.0f, 60.0f), 0, z1 + 18.0f), 20.0f, static_cast<int>(20 + 40 * wear), ms);
    debris(b, rng, vec3(rng.range(-60.0f, 60.0f), 0, z0 - 16.0f), 18.0f, static_cast<int>(16 + 40 * wear), ms);
    debris(b, rng, vec3(rng.range(-24.0f, 24.0f), 0, -70), 18.0f, 26, ms);
    overgrow(s, c, {80, 130}, rng.rangeInt(1, 3), 9, 1100, seed + 9);
    for (const MaterialId m : {ms.main, ms.dark, ms.light}) mossTops(b, {-130, 1, -170}, {130, 126, 90}, m, c.mats.id("moss"), 0.35f, seed + 13);
    return b.build();
}

} // namespace

GenFn fortGenerator(const std::string& name) {
    static const std::unordered_map<std::string, GenFn> r = {{"wall_fort", wallFort}, {"wall_fortlet", wallFortlet}};
    const auto it = r.find(name);
    return it == r.end() ? nullptr : it->second;
}

} // namespace vox::generators::kit
