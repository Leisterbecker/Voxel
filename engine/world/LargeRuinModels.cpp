// Large ruins (D-G40): a monastery with church, cloister and ranges as one model, and the bays that aqueducts and stone
// bridges are put together from (WorldGenerator::laySpan). Same rules as RuinModels.cpp: masonry in the placeholder
// stones, front = -Z, y = 0 is the first free layer above the ground. A bay has its origin on the deck instead: the
// piers reach down as far as the model is high, what is too long disappears in the ground.
#include "world/RuinKit.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>

namespace vox::generators::kit {

namespace {

// ---------------------------------------------------------------------------- monastery
// Plan (0.1 m, front = south = -Z): the church lies along X at the back, its front with the portal at -X, three tall
// lancets in the flat east end at +X. South of it the cloister: a garth with a well, arcades on four sides, the chapter
// house in the east range, the refectory with the gate passage in the south range, cellars in the west range.
VoxelModel monastery(Ctx& c) {
    Rng& rng = c.rng;
    const Masonry ms = masonry(c);
    const MaterialId moss = c.mat("moss", "moss"), timber = c.mat("timber", "timber_dark");
    ModelBuilder b({-232, -26, -252}, {233, 178, 222}, c.scale);
    const u64 seed = rng.next();
    constexpr int DEEP = -22;

    // --- Church: nave with two aisles.
    const float x0 = -215.0f, x1 = 200.0f, zs = 62.0f, zn = 196.0f, as = 96.0f, an = 162.0f; // walls: aisles south/north, arcades
    const float aisleH = 58.0f, naveH = 116.0f, bay = 41.5f;
    const bool northFell = rng.chance(0.5f); // one side is mostly gone
    const auto inBay = [&](float t) { return std::fmod(t + bay * 10.0f, bay) - bay * 0.5f; };
    for (const bool north : {false, true}) {
        const bool fell = north == northFell;
        const u64 a = rng.next(), n = rng.next();
        wallRun(b, {x0, north ? zn : zs}, {x1, north ? zn : zs}, 4.0f, DEEP, ms,
                [&](float t) { return fell ? broken(t, 4.0f, aisleH, 40.0f, a) : broken(t, aisleH * 0.7f, aisleH, 60.0f, a); },
                [&](float t, float y) { return pointedArch(inBay(t), y, 4.2f, 20.0f, 38.0f) || (!north && pointedArch(t - 60.0f, y, 6.0f, 0.0f, 16.0f)); });
        wallRun(b, {x0, north ? an : as}, {x1, north ? an : as}, 4.5f, DEEP, ms,
                [&](float t) { return fell ? broken(t, 6.0f, naveH, 52.0f, n) : broken(t, naveH * 0.72f, naveH, 70.0f, n); },
                [&](float t, float y) {
                    const float u = inBay(t);
                    return pointedArch(u, y, 14.5f, 0.0f, 26.0f) || pointedArch(u - 6.0f, y, 3.2f, 74.0f, 92.0f) || pointedArch(u + 6.0f, y, 3.2f, 74.0f, 92.0f);
                });
        const float out = north ? 1.0f : -1.0f;
        if (north) // buttresses on the free side
            for (int k = 0; k <= 10; ++k) {
                const int x = static_cast<int>(x0 + k * bay);
                const float top = fell ? rng.range(8.0f, 40.0f) : aisleH * 0.9f;
                for (int d = 0; d < 9; ++d)
                    for (int y = DEEP; y < static_cast<int>(top - d * 2.0f); ++y)
                        for (int w = -3; w <= 3; ++w) b.setIfAir({x + w, y, static_cast<int>(zn) + 4 + d}, ms.at(w + d + 20, y));
            }
        if (fell) {
            debris(b, rng, vec3(rng.range(-120.0f, 0.0f), 0, (north ? an : as) + out * 16.0f), 34.0f, 90, ms);
            debris(b, rng, vec3(rng.range(30.0f, 140.0f), 0, (north ? an : as) + out * 12.0f), 28.0f, 60, ms);
        }
    }
    const float mid = (as + an) * 0.5f;
    const auto gable = [&](float x, u64 s, auto&& open, float lost) { // end wall: nave with gable, lean-to aisles
        wallRun(b, {x, zs}, {x, zn}, 5.0f, DEEP, ms,
                [&](float t) {
                    const float u = std::abs(t + zs - mid);
                    const float h = u < 38.0f ? naveH + (38.0f - u) * 1.05f : aisleH + (std::max(0.0f, 66.0f - u)) * 0.7f;
                    return h - lost * std::max(0.0f, valueNoise3(vec3(t * 0.06f, 2.0f, 0.5f), s) + 0.2f);
                },
                open);
    };
    gable(x0, rng.next(), [&](float t, float y) {
        const float u = t + zs - mid, r = glm::length(vec2(u, y - 84.0f)), ang = std::atan2(y - 84.0f, u);
        const bool rose = r < 17.0f && r > 3.0f && (r < 10.5f || r > 12.5f) && std::abs(std::fmod(ang + 10.0f * PI, PI / 4.0f) - PI / 8.0f) * r > 0.9f;
        return pointedArch(u, y, 11.0f, 0.0f, 22.0f) || rose || pointedArch(std::abs(u) - 50.0f, y, 5.0f, 0.0f, 14.0f);
    }, 14.0f);
    for (int k = 1; k <= 3; ++k) // stepped portal in light stone
        for (int y = 0; y < 48; ++y)
            for (int z = -11 - k * 2; z <= 11 + k * 2; ++z)
                if (pointedArch(z + 0.5f, y + 0.5f, 11.0f + k * 2.0f, 0.0f, 22.0f) && !pointedArch(z + 0.5f, y + 0.5f, 9.0f + k * 2.0f, 0.0f, 22.0f))
                    b.box({static_cast<int>(x0) - 5 - k, y, static_cast<int>(mid) + z}, {static_cast<int>(x0) - 4, y, static_cast<int>(mid) + z}, k % 2 ? ms.light : ms.main);
    gable(x1, rng.next(), [&](float t, float y) { // three lancets, the middle one higher: the landmark of the ruin
        const float u = t + zs - mid;
        return pointedArch(u, y, 6.5f, 26.0f, 98.0f) || pointedArch(std::abs(u) - 18.0f, y, 5.5f, 26.0f, 80.0f) || pointedArch(std::abs(u) - 50.0f, y, 4.0f, 22.0f, 38.0f);
    }, 5.0f);
    // Ribs of the vault over the nave, a few still standing from wall to wall.
    for (int k = 1; k < 10; ++k) {
        if (rng.chance(0.55f)) continue;
        const int x = static_cast<int>(x0 + k * bay);
        const float w = (an - as) * 0.5f - 3.0f, cut = rng.chance(0.45f) ? 1e9f : rng.range(-14.0f, 10.0f);
        for (int z = static_cast<int>(as); z <= static_cast<int>(an); ++z)
            for (int y = 60; y < 170; ++y) {
                const float u = z + 0.5f - mid;
                if (!pointedArch(u, y + 0.5f, w, 0.0f, 74.0f) || pointedArch(u, y + 0.5f, w - 5.0f, 0.0f, 74.0f)) continue;
                if (cut < 1e8f && (u - cut) * (northFell ? 1.0f : -1.0f) > 0.0f) continue;
                for (int d = -2; d <= 1; ++d) b.setIfAir({x + d, y, z}, fdiv(y, 5) % 2 ? ms.dark : ms.light);
            }
    }
    // Floor slabs with grass between them, the altar on three steps.
    const auto paved = [&](int ax, int ex, int az, int ez, float worn) {
        for (int z = az; z <= ez; ++z)
            for (int x = ax; x <= ex; ++x) {
                if (valueNoise3(vec3(x * 0.07f, 0, z * 0.07f), seed + 4) > worn) continue;
                const bool joint = (x + 400) % 10 == 0 || (z + 400) % 10 == 0;
                b.set({x, -1, z}, joint ? moss : hashToFloat(hash3(fdiv(x + 400, 10), 0, fdiv(z + 400, 10), seed)) < 0.3f ? ms.dark : ms.light);
            }
    };
    paved(static_cast<int>(x0) + 5, static_cast<int>(x1) - 5, static_cast<int>(zs) + 4, static_cast<int>(zn) - 4, 0.12f);
    for (int k = 0; k < 3; ++k) b.box({142 + k * 5, k, static_cast<int>(mid) - 24 + k * 3}, {190, k, static_cast<int>(mid) + 24 - k * 3}, ms.main);
    b.box({164, 3, static_cast<int>(mid) - 11}, {174, 12, static_cast<int>(mid) + 11}, ms.dark);
    b.box({162, 13, static_cast<int>(mid) - 13}, {176, 14, static_cast<int>(mid) + 13}, ms.light);

    // --- Cloister: walks around the garth, arcades with twin openings, the lean-to roof mostly gone.
    const float cx0 = -160.0f, cx1 = 58.0f, cz0 = -164.0f, cz1 = zs, walk = 32.0f;
    const vec2 g0(cx0 + walk, cz0 + walk), g1(cx1 - walk, cz1 - walk); // garth
    const std::array<std::pair<vec2, vec2>, 4> sides{{{{g0.x, g0.y}, {g1.x, g0.y}}, {{g1.x, g0.y}, {g1.x, g1.y}}, {{g1.x, g1.y}, {g0.x, g1.y}}, {{g0.x, g1.y}, {g0.x, g0.y}}}};
    const int worst = rng.rangeInt(0, 3);
    for (int i = 0; i < 4; ++i) {
        const u64 s = rng.next();
        const float len = glm::length(sides[i].second - sides[i].first);
        const float w = len / std::round(len / 19.0f);
        wallRun(b, sides[i].first, sides[i].second, 2.6f, DEEP, ms,
                [&](float t) { return i == worst ? broken(t, 5.0f, 33.0f, 34.0f, s) : broken(t, 20.0f, 33.0f, 60.0f, s); },
                [&](float t, float y) {
                    const float u = std::fmod(t + w * 4.0f, w) - w * 0.5f;
                    if (std::abs(t - len * 0.5f) < w * 0.5f && y < 24.0f) return std::abs(u) < 6.0f; // way into the garth
                    return std::abs(u) > 0.9f && pointedArch(std::abs(u) - 4.0f, y, 3.0f, 8.0f, 19.0f);
                });
        const vec2 d = (sides[i].second - sides[i].first) / len, in(d.y, -d.x); // away from the garth
        for (float t = 6.0f; t < len; t += 9.0f) { // rafters
            if (valueNoise3(vec3(t * 0.03f, i * 3.0f, 0.5f), seed + 7) < 0.12f) continue;
            const vec2 a = sides[i].first + d * t, e = a + in * (walk - 3.0f);
            b.capsule(vec3(a.x, 34, a.y), vec3(e.x, 47 - rng.range(0.0f, 2.0f), e.y), 1.0f, 1.0f, timber, true);
        }
    }
    paved(static_cast<int>(cx0) + 4, static_cast<int>(cx1) - 4, static_cast<int>(cz0) + 4, static_cast<int>(g0.y) - 3, 0.25f);
    paved(static_cast<int>(cx0) + 4, static_cast<int>(cx1) - 4, static_cast<int>(g1.y) + 3, static_cast<int>(cz1) - 4, 0.25f);
    paved(static_cast<int>(cx0) + 4, static_cast<int>(g0.x) - 3, static_cast<int>(cz0) + 4, static_cast<int>(cz1) - 4, 0.25f);
    paved(static_cast<int>(g1.x) + 3, static_cast<int>(cx1) - 4, static_cast<int>(cz0) + 4, static_cast<int>(cz1) - 4, 0.25f);
    { // well in the middle, four overgrown beds of herbs around it
        const vec3 w((g0.x + g1.x) * 0.5f, 0, (g0.y + g1.y) * 0.5f);
        b.field(w - vec3(12, 14, 12), w + vec3(12, 10, 12), [&](vec3 q) -> MaterialId {
            const vec2 r2(std::abs(q.x - w.x), std::abs(q.z - w.z));
            const float r = std::max({r2.x, r2.y, (r2.x + r2.y) * 0.72f});
            if (r > 10.0f || q.y > 9.0f) return AIR;
            if (r > 7.0f) return q.y > 7.5f ? ms.light : ms.at(static_cast<int>(std::floor(q.x + q.z)) + 200, static_cast<int>(std::floor(q.y)));
            return q.y < -6.0f ? c.mats.id("mud_wet") : AIR;
        });
        b.edit(w - vec3(6, 6, 6), w + vec3(6, 0, 6), [&](vec3, MaterialId) { return AIR; });
        const MaterialId herbs[3] = {c.mats.id("flower_purple"), c.mats.id("flower_white"), c.mats.id("fireweed")};
        for (const int sx : {-1, 1})
            for (const int sz : {-1, 1})
                for (int i = 0; i < 70; ++i) {
                    const ivec3 p = fl(w + vec3(sx * rng.range(16.0f, 52.0f), 0, sz * rng.range(16.0f, 54.0f)));
                    const int h = rng.rangeInt(2, 6);
                    if (b.get(p) != AIR) continue;
                    for (int y = 0; y < h; ++y) b.set(p + ivec3(0, y, 0), c.mats.id("grass_blade_dark"));
                    if (rng.chance(0.55f)) b.set(p + ivec3(0, h, 0), herbs[(sx + 1) / 2 + (sz + 1) / 2]);
                }
    }

    // --- East range: chapter house with three open arches to the walk, dormitory above it.
    const float ex = 132.0f, H2 = 66.0f;
    const u64 es = rng.next();
    const auto twin = [](float u, float y, float y0) { return pointedArch(std::abs(u) - 3.6f, y, 2.8f, y0, y0 + 13.0f); };
    wallRun(b, {cx1, cz0}, {cx1, cz1 - 4.0f}, 4.0f, DEEP, ms, [&](float t) { return broken(t, H2 * 0.45f, H2, 48.0f, es); },
            [&](float t, float y) {
                const float u = t - 112.0f;
                return pointedArch(u, y, 7.0f, 0.0f, 15.0f) || pointedArch(std::abs(u) - 19.0f, y, 6.5f, 7.0f, 15.0f) || pointedArch(t - 30.0f, y, 6.0f, 0.0f, 13.0f) || twin(std::fmod(t, 28.0f) - 14.0f, y, 42.0f);
            });
    wallRun(b, {ex, cz0}, {ex, cz1 - 4.0f}, 4.0f, DEEP, ms, [&](float t) { return broken(t, 8.0f, H2, 44.0f, es + 1); },
            [&](float t, float y) { return twin(std::fmod(t, 28.0f) - 14.0f, y, 12.0f) || twin(std::fmod(t, 28.0f) - 14.0f, y, 42.0f); });
    for (const float t : {0.0f, 74.0f, 150.0f})
        wallRun(b, {cx1, cz0 + t}, {ex, cz0 + t}, 3.5f, DEEP, ms, [&](float u) { return broken(u + t, 12.0f, H2 * (t > 0.0f ? 0.7f : 1.0f), 30.0f, es + 2); }, closed);
    paved(static_cast<int>(cx1) + 5, static_cast<int>(ex) - 5, static_cast<int>(cz0) + 78, static_cast<int>(cz0) + 146, 0.3f);
    for (const int z : {-68, -36}) { // two columns of the chapter house
        const int x = 95, h = rng.rangeInt(8, 34);
        b.field(vec3(x - 4, DEEP, z - 4), vec3(x + 4, h, z + 4), [&](vec3 q) { return glm::length(vec2(q.x - x, q.z - z)) < (q.y < 3.0f ? 3.8f : 2.5f) ? ms.light : AIR; });
    }
    debris(b, rng, vec3(96, 0, -118), 26.0f, 44, ms);

    // --- South range: refectory left, gate passage, guest rooms right.
    const float sz0 = -236.0f, gx = -20.0f;
    const u64 ss = rng.next();
    wallRun(b, {cx0, sz0}, {ex, sz0}, 4.5f, DEEP, ms,
            [&](float t) { return std::max(broken(t, 10.0f, H2, 56.0f, ss), std::abs(t + cx0 - gx) < 30.0f ? 52.0f + 6.0f * valueNoise3(vec3(t * 0.1f), ss) : 0.0f); },
            [&](float t, float y) { return pointedArch(t + cx0 - gx, y, 13.0f, 0.0f, 20.0f) || (std::abs(t + cx0 - gx) > 26.0f && pointedArch(std::fmod(t, 26.0f) - 13.0f, y, 3.6f, 20.0f, 42.0f)); });
    wallRun(b, {cx0, cz0}, {ex, cz0}, 4.0f, DEEP, ms, [&](float t) { return broken(t, 14.0f, H2 * 0.8f, 50.0f, ss + 1); },
            [&](float t, float y) { return pointedArch(t + cx0 - gx, y, 12.0f, 0.0f, 18.0f) || pointedArch(t - 40.0f, y, 6.0f, 0.0f, 14.0f); });
    for (const float x : {cx0, gx - 24.0f, gx + 24.0f, ex}) {
        const bool end = x == cx0 || x == ex;
        wallRun(b, {x, sz0}, {x, cz0}, 4.0f, DEEP, ms,
                [&](float t) { return end ? H2 - 8.0f + (1.0f - std::abs(t / 36.0f - 1.0f)) * 34.0f - 26.0f * std::max(0.0f, valueNoise3(vec3(t * 0.07f, x, 0.5f), ss + 2)) : broken(t, 12.0f, H2 * 0.8f, 26.0f, ss + 3); },
                [&](float t, float y) { return end ? pointedArch(t - 36.0f, y, 5.0f, 40.0f, 56.0f) : pointedArch(t - 44.0f, y, 5.0f, 0.0f, 13.0f); });
    }
    for (int k = 0; k < 7; ++k) { // fallen beams of the refectory
        const vec3 p(rng.range(cx0 + 20.0f, gx - 40.0f), 1.0f, rng.range(sz0 + 14.0f, cz0 - 14.0f));
        b.capsule(p, p + vec3(rng.range(-26.0f, 26.0f), rng.range(0.0f, 24.0f), rng.range(-16.0f, 16.0f)), 1.4f, 1.1f, timber);
    }
    debris(b, rng, vec3(rng.range(cx0 + 30.0f, gx - 50.0f), 0, -200), 28.0f, 50, ms);
    for (int z = -250; z < static_cast<int>(g0.y); ++z) // worn cobbles through the gate
        for (int x = -10; x <= 10; ++x)
            if (valueNoise3(vec3(x * 0.2f, 0, z * 0.12f), seed + 5) > -0.2f + std::abs(x) * 0.03f) b.set({static_cast<int>(gx) + x, -1, z}, c.mats.id("cobblestone"));

    // --- West range: cellars, not much more than their foundations.
    const u64 wsd = rng.next();
    wallRun(b, {x0, cz0 + 30.0f}, {x0, zs - 6.0f}, 4.0f, DEEP, ms, [&](float t) { return broken(t, 3.0f, 30.0f, 40.0f, wsd); }, closed);
    wallRun(b, {cx0, cz0}, {cx0, cz1 - 4.0f}, 4.0f, DEEP, ms, [&](float t) { return broken(t, 12.0f, 46.0f, 46.0f, wsd + 1); }, [&](float t, float y) { return pointedArch(t - 60.0f, y, 5.5f, 0.0f, 13.0f); });
    for (const float t : {30.0f, 96.0f, 160.0f}) wallRun(b, {x0, cz0 + t}, {cx0, cz0 + t}, 3.5f, DEEP, ms, [&](float u) { return broken(u + t, 2.0f, 24.0f, 26.0f, wsd + 2); }, closed);
    debris(b, rng, vec3(-188, 0, -70), 22.0f, 40, ms);

    // --- What grew since.
    const LeafTones tones = wildLeaves(c), birch{c.mats.id("birch_leaves_dark"), c.mats.id("birch_leaves"), c.mats.id("birch_leaves_light")};
    selfSownTree(b, rng, vec3(rng.range(-120.0f, 60.0f), 0, mid + rng.range(-10.0f, 10.0f)), rng.range(90.0f, 125.0f), c.mats.id("oak_bark"), tones);
    selfSownTree(b, rng, vec3(g0.x + 30.0f, 0, g1.y - 30.0f), rng.range(48.0f, 64.0f), c.mats.id("oak_bark"), tones); // the old apple tree of the garth
    selfSownTree(b, rng, vec3(rng.range(-190.0f, -180.0f), 0, rng.range(-20.0f, 20.0f)), rng.range(60.0f, 86.0f), c.mats.id("birch_bark"), birch);
    selfSownTree(b, rng, vec3(100, 0, rng.range(-205.0f, -190.0f)), rng.range(60.0f, 90.0f), c.mats.id("birch_bark"), birch);
    for (int k = 0; k < 16; ++k) shrub(b, rng, vec3(rng.range(-205.0f, 190.0f), 0, k % 2 ? rng.range(-225.0f, -175.0f) : rng.range(70.0f, 185.0f)), rng.range(5.0f, 10.0f), tones);
    for (int k = 0; k < 9; ++k) shrub(b, rng, vec3(rng.range(144.0f, 220.0f), 0, rng.range(-200.0f, 40.0f)), rng.range(5.0f, 10.0f), tones);
    meadow(b, rng, c, {-205, -226}, {190, 190}, 4200, seed + 9, [](ivec3) { return true; });
    for (const MaterialId m : {ms.main, ms.dark, ms.light}) mossTops(b, {-231, 1, -251}, {231, 176, 220}, m, moss, 0.34f, seed + 13);
    return b.build();
}

// ---------------------------------------------------------------------------- bays of aqueducts and bridges
// One pier with half an arch to either side, `bay` wide along X, the deck at y = 0. Tall ones stand in tiers, so bays of
// different height fit together. "broken": the pier ends in a ragged stump below the deck.
VoxelModel spanBay(Ctx& c) {
    Rng& rng = c.rng;
    const Masonry ms = masonry(c);
    const MaterialId moss = c.mats.id("moss");
    const bool road = c.params.value("deck", std::string("channel")) == "road", ruined = c.params.value("broken", false);
    const float B = c.lenNum("bay", 90.0f), hb = B * 0.5f, T = c.lenNum("thick", 24.0f) * 0.5f, P = c.lenNum("pier", 22.0f) * 0.5f;
    const float rise = c.lenNum("rise", 34.0f), crown = c.lenNum("crown", 14.0f), tier = c.lenNum("tier", 115.0f), H = c.lenNum("height", 140.0f);
    const int reach = static_cast<int>(T) + 16;
    ModelBuilder b({-static_cast<int>(hb), -static_cast<int>(H), -reach}, {static_cast<int>(hb), 14, reach + 1}, c.scale);
    const u64 seed = rng.next();
    const float cut = ruined ? -rng.range(0.24f, 0.62f) * std::min(H, tier * 1.4f) - crown : 1e9f, lean = rng.range(-0.7f, 0.7f);
    b.field(vec3(-hb, -H, -reach), vec3(hb - 1, 13, reach), [&](vec3 q) -> MaterialId {
        const float ax = std::abs(q.x), az = std::abs(q.z), worn = 0.9f * valueNoise3(q * 0.15f, seed);
        if (ruined && q.y > cut + q.x * lean + 7.0f * valueNoise3(q * 0.09f, seed + 1)) return AIR;
        if (q.y > 0.0f) { // parapet, gaps where stones fell
            if (!road || az < T - 4.0f || az > T) return AIR;
            const float h = 9.0f - 9.0f * std::max(0.0f, valueNoise3(vec3(q.x * 0.05f, q.z > 0.0f ? 3.0f : 8.0f, 0.5f), seed + 2) + 0.05f) * 2.0f;
            return q.y < h ? ms.at(static_cast<int>(std::floor(q.x)) + 200, static_cast<int>(std::floor(q.y)) + 600) : AIR;
        }
        const int k = static_cast<int>(-q.y / tier);
        const float y = q.y + static_cast<float>(k) * tier, w = P + 2.5f * k, t = T + 3.0f * k; // each tier a little heavier
        const bool cornice = y > -5.0f && y < -1.5f;
        if (az > t + (cornice ? 2.2f : 0.0f) + (cornice ? 0.0f : worn * 0.6f)) {
            // Cutwaters of a bridge pier.
            return road && y < -crown - rise * 0.6f && ax + (az - t) * 0.9f < w ? ms.at(static_cast<int>(std::floor(q.x + q.z)) + 200, static_cast<int>(std::floor(q.y)) + 600) : AIR;
        }
        if (!road && k == 0 && y > -9.0f && az < 5.0f) return y < -8.0f ? moss : AIR; // the dry channel
        const float s = hb - w, R = (s * s + rise * rise) / (2.0f * rise), u = hb - ax;
        if (ax <= w + worn * 0.5f && y < -crown - rise) return ms.at(static_cast<int>(std::floor(q.x + (az > t - 3.0f ? 0.0f : q.z))) + 200, static_cast<int>(std::floor(q.y)) + 600, static_cast<int>(az));
        const float cy = -crown - R, d = std::sqrt(u * u + (y - cy) * (y - cy)); // circle of the arch around the joint
        if (y < -crown - rise || (u < s + 0.5f && d < R)) return AIR;
        if (d < R + 8.0f && y > -crown - rise) { // wedge stones
            const float a = std::atan2(u, y - cy) * R / 6.5f;
            return a - std::floor(a) < 0.16f ? ms.dark : hashToFloat(hash2(static_cast<i64>(std::floor(a)), q.x > 0.0f, seed)) < 0.3f ? ms.main : ms.light;
        }
        if (road && y > -1.0f) return valueNoise3(q * 0.12f, seed + 6) > 0.1f ? c.mats.id("cobblestone") : c.mats.id("grass");
        return ms.at(static_cast<int>(std::floor(q.x)) + 200, static_cast<int>(std::floor(q.y)) + 600, static_cast<int>(az));
    });
    if (!road && !ruined) // a few cover slabs of the channel are left
        for (int x = -static_cast<int>(hb); x < static_cast<int>(hb); x += 10)
            if (rng.chance(0.4f)) b.box({x, 0, -8}, {std::min(x + 8, static_cast<int>(hb) - 1), 1, 7}, rng.chance(0.3f) ? ms.dark : ms.main);
    const LeafTones tones = wildLeaves(c);
    if (rng.chance(ruined ? 0.7f : 0.35f)) { // whatever finds a crack
        const float x = rng.range(-hb * 0.4f, hb * 0.4f);
        int y = 13;
        while (y > -static_cast<int>(H) && b.get({static_cast<int>(x), y, 2}) == AIR) --y;
        shrub(b, rng, vec3(x, static_cast<float>(y), 2), rng.range(4.0f, 8.0f), tones);
    }
    for (const MaterialId m : {ms.main, ms.dark, ms.light}) mossTops(b, {-static_cast<int>(hb), -static_cast<int>(H), -reach}, {static_cast<int>(hb) - 1, 12, reach}, m, moss, 0.35f, seed + 13);
    return b.build();
}

// Ramp at the end of a bridge: solid masonry, sinking by "drop" towards +X.
VoxelModel spanRamp(Ctx& c) {
    Rng& rng = c.rng;
    const Masonry ms = masonry(c);
    const float B = c.lenNum("bay", 90.0f), hb = B * 0.5f, T = c.lenNum("thick", 40.0f) * 0.5f, drop = c.lenNum("drop", 24.0f), H = c.lenNum("height", 70.0f);
    const int reach = static_cast<int>(T) + 2;
    ModelBuilder b({-static_cast<int>(hb), -static_cast<int>(H), -reach}, {static_cast<int>(hb), 14, reach + 1}, c.scale);
    const u64 seed = rng.next();
    b.field(vec3(-hb, -H, -reach), vec3(hb - 1, 13, reach), [&](vec3 q) -> MaterialId {
        const float top = -drop * (q.x + hb) / B, az = std::abs(q.z);
        if (az > T + 0.5f * valueNoise3(q * 0.15f, seed)) return AIR;
        if (q.y > top) {
            const float h = 9.0f - 26.0f * std::max(0.0f, valueNoise3(vec3(q.x * 0.05f, q.z > 0.0f ? 3.0f : 8.0f, 0.5f), seed + 2) + 0.1f);
            return az > T - 4.0f && q.y < top + h ? ms.at(static_cast<int>(std::floor(q.x)) + 200, static_cast<int>(std::floor(q.y)) + 600) : AIR;
        }
        if (q.y > top - 1.2f) return valueNoise3(q * 0.12f, seed + 6) > 0.1f ? c.mats.id("cobblestone") : c.mats.id("grass");
        return ms.at(static_cast<int>(std::floor(q.x)) + 200, static_cast<int>(std::floor(q.y)) + 600, static_cast<int>(az));
    });
    return b.build();
}

// ---------------------------------------------------------------------------- places on the border wall (D-G41)
// Round watchtower: door to the inner side (-Z), openings to the wall-walk on all four sides (the wall may meet it at
// any angle), floor beams, battlements where it still has its height.
VoxelModel watchtower(Ctx& c) {
    Rng& rng = c.rng;
    const Masonry ms = masonry(c);
    const MaterialId timber = c.mats.id("timber_dark"), moss = c.mats.id("moss");
    ModelBuilder b({-70, -30, -70}, {71, 150, 71}, c.scale);
    const u64 seed = rng.next();
    const float R = rng.range(38.0f, 43.0f), H = rng.range(92.0f, 124.0f), fa = rng.range(0.0f, 2.0f * PI), loss = rng.chance(0.3f) ? 0.0f : rng.range(0.25f, 0.95f);
    const vec2 fallen(std::cos(fa), std::sin(fa));
    b.field(vec3(-R - 6, -26, -R - 6), vec3(R + 6, 146, R + 6), [&](vec3 q) -> MaterialId {
        const float r = glm::length(vec2(q.x, q.z)), a = std::atan2(q.x, -q.z); // 0 = front
        const float batter = R + std::max(0.0f, 14.0f - q.y) * 0.16f; // splayed foot
        if (r > batter) return AIR;
        const float inner = R - 9.0f + 1.5f * std::clamp(std::floor(q.y / 44.0f), 0.0f, 2.0f);
        const float lost = smooth01((glm::dot(vec2(q.x, q.z), fallen) / R + 0.15f) / 1.0f) * loss;
        float top = std::floor((H * (1.0f - lost) + 6.0f * valueNoise3(vec3(q.x, 0, q.z) * 0.09f, seed)) / 3.0f) * 3.0f;
        if (lost < 0.03f) top = H + (r > R - 4.0f ? (fdiv(static_cast<int>((a + PI) * R), 9) % 2 ? 4.0f : 12.0f) : 0.0f);
        if (q.y > top) return AIR;
        if (q.y > 0.0f && r < inner) {
            if (std::fmod(q.y, 44.0f) > 40.5f && q.y < top && static_cast<int>(q.x + 200.0f) % 9 < 3 && q.z + inner < hashToFloat(hash2(fdiv(static_cast<int>(q.x + 200.0f), 9), static_cast<int>(q.y / 44.0f), seed)) * R * 2.4f) return timber;
            return AIR;
        }
        const float quarter = std::fmod(a + 2.25f * PI, PI * 0.5f) - PI * 0.25f; // around the four sides
        if (std::abs(a) < 0.5f && pointedArch(a * R, q.y, 6.0f, 0.0f, 14.0f)) return AIR;
        if (pointedArch(quarter * R, q.y, 5.0f, 46.0f, 59.0f)) return AIR;
        const float slit = std::fmod(a + 2.0f * PI, PI / 3.0f) - PI / 6.0f;
        if (std::abs(slit) * r < 1.2f + 0.12f * (R - r) && std::fmod(q.y, 44.0f) > 14.0f && std::fmod(q.y, 44.0f) < 26.0f && q.y > 70.0f) return AIR;
        return ms.at(static_cast<int>((a + PI) * R), static_cast<int>(std::floor(q.y)) + 60, static_cast<int>(R - r));
    });
    if (loss > 0.0f) debris(b, rng, vec3(fallen.x * (R + 10.0f), 0, fallen.y * (R + 10.0f)), 20.0f, static_cast<int>(20 + 40 * loss), ms);
    if (rng.chance(0.4f)) selfSownTree(b, rng, vec3(rng.range(-10.0f, 10.0f), 0, rng.range(-10.0f, 10.0f)), rng.range(70.0f, 105.0f), c.mats.id("birch_bark"), {c.mats.id("birch_leaves_dark"), c.mats.id("birch_leaves"), c.mats.id("birch_leaves_light")});
    for (int k = 0; k < 3; ++k) {
        const float a = rng.range(0.6f, 5.6f);
        shrub(b, rng, vec3(std::sin(a) * (R + 9.0f), 0, -std::cos(a) * (R + 9.0f)), rng.range(5.0f, 8.0f), wildLeaves(c));
    }
    for (const MaterialId m : {ms.main, ms.dark, ms.light}) mossTops(b, {-69, 1, -69}, {69, 148, 69}, m, moss, 0.35f, seed + 13);
    return b.build();
}

// Gatehouse over the way through the wall, the wall joins on +-X: passage along Z, guard rooms on both sides, a chamber
// above the arch.
VoxelModel wallGate(Ctx& c) {
    Rng& rng = c.rng;
    const Masonry ms = masonry(c);
    const MaterialId timber = c.mats.id("timber_dark"), iron = c.mats.id("iron_dark"), moss = c.mats.id("moss"), cobble = c.mats.id("cobblestone");
    ModelBuilder b({-100, -30, -92}, {101, 134, 93}, c.scale);
    const u64 seed = rng.next();
    const float hx = 66.0f, hz = 46.0f, H = rng.range(76.0f, 92.0f);
    for (const float z : {-hz, hz}) {
        const u64 s = rng.next();
        wallRun(b, {-hx, z}, {hx, z}, 5.0f, -26, ms, [&](float t) { return std::max(broken(t, H * 0.55f, H, 46.0f, s), std::abs(t - hx) < 24.0f ? H * 0.72f : 0.0f); },
                [&](float t, float y) {
                    const float u = t - hx;
                    return pointedArch(u, y, 15.0f, 0.0f, 24.0f) || pointedArch(std::abs(u) - 9.0f, y, 3.6f, 58.0f, 68.0f) || (std::abs(std::abs(u) - 42.0f) < 1.3f && y > 16.0f && y < 28.0f);
                });
    }
    for (const float x : {-hx, -23.0f, 23.0f, hx}) {
        const u64 s = rng.next();
        const bool outside = std::abs(x) > 40.0f;
        wallRun(b, {x, -hz}, {x, hz}, outside ? 5.0f : 4.0f, -26, ms, [&](float t) { return broken(t, H * (outside ? 0.5f : 0.4f), H, 40.0f, s); },
                [&](float t, float y) { return outside ? pointedArch(t - hz, y, 5.0f, 47.0f, 60.0f) : pointedArch(t - 24.0f, y, 5.0f, 0.0f, 13.0f); });
    }
    b.field(vec3(-22, 30, -hz), vec3(22, 50, hz), [&](vec3 q) -> MaterialId { // vault of the passage, half of it fallen
        if (pointedArch(q.x, q.y, 18.0f, 0.0f, 24.0f) || q.y > 46.0f || valueNoise3(vec3(q.x * 0.05f, 0.5f, q.z * 0.05f), seed) > 0.12f) return AIR;
        return ms.at(static_cast<int>(q.x) + 60, static_cast<int>(q.y), 0);
    }, true);
    for (int x = -13; x <= 13; x += 5) b.box({x, 34 - rng.rangeInt(0, 9), static_cast<int>(hz) - 8}, {x, 46, static_cast<int>(hz) - 8}, iron); // portcullis to the outer side
    for (int k = 0; k < 6; ++k)
        if (rng.chance(0.7f)) b.box({-62, 44, -36 + k * 14}, {-62 + rng.rangeInt(14, 38), 45, -34 + k * 14}, timber);
    for (int z = -90; z <= 90; ++z)
        for (int x = -12; x <= 12; ++x)
            if (valueNoise3(vec3(x * 0.2f, 0, z * 0.12f), seed + 5) > -0.25f + std::abs(x) * 0.03f + std::max(0.0f, std::abs(z) - 50.0f) * 0.012f) b.set({x, -1, z}, cobble);
    debris(b, rng, vec3(rng.chance(0.5f) ? 44.0f : -44.0f, 0, rng.range(-20.0f, 20.0f)), 18.0f, 40, ms);
    debris(b, rng, vec3(rng.range(-60.0f, 60.0f), 0, hz + 14.0f), 20.0f, 34, ms);
    if (rng.chance(0.6f)) selfSownTree(b, rng, vec3(rng.chance(0.5f) ? 44.0f : -44.0f, 0, 18), rng.range(80.0f, 110.0f), c.mats.id("oak_bark"), wildLeaves(c));
    for (const MaterialId m : {ms.main, ms.dark, ms.light}) mossTops(b, {-99, 1, -91}, {99, 132, 91}, m, moss, 0.35f, seed + 13);
    return b.build();
}
} // namespace

GenFn largeRuinGenerator(const std::string& name) {
    static const std::unordered_map<std::string, GenFn> r = {{"monastery", monastery}, {"span_bay", spanBay}, {"span_ramp", spanRamp},
                                                               {"watchtower", watchtower}, {"wall_gate", wallGate}};
    const auto it = r.find(name);
    return it == r.end() ? nullptr : it->second;
}

} // namespace vox::generators::kit
