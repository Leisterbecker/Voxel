// Procedural structure generators. Units are voxels (default 10 cm).
// Each generator gets its own deterministic Rng, so every variant is reproducible.
#include "world/Structures.hpp"

#include <cmath>
#include <functional>
#include <nlohmann/json.hpp>
#include <numbers>
#include <stdexcept>

namespace vox::generators {

namespace {

constexpr float PI = std::numbers::pi_v<float>;

struct Ctx {
    Rng& rng;
    const MaterialRegistry& mats;
    const nlohmann::json& params;

    MaterialId mat(const char* key, const char* fallback) const {
        return mats.id(params.value(key, std::string(fallback)));
    }
    float num(const char* key, float fallback) const { return params.value(key, fallback); }
    float rangeParam(const char* key, float lo, float hi) const {
        if (params.contains(key)) return rng.range(params[key][0].get<float>(), params[key][1].get<float>());
        return rng.range(lo, hi);
    }
};

vec3 dirFromAngles(float azimuth, float elevation) {
    return {std::cos(azimuth) * std::cos(elevation), std::sin(elevation), std::sin(azimuth) * std::cos(elevation)};
}

// Trunk as a chain of tapered capsules with a gentle random bend.
std::vector<vec3> trunkPath(Rng& rng, float height, float bend, int segments) {
    std::vector<vec3> pts;
    vec3 p(0.0f);
    vec2 drift(0.0f);
    for (int i = 0; i <= segments; ++i) {
        pts.push_back(p);
        drift += vec2(rng.range(-1, 1), rng.range(-1, 1)) * bend;
        p += vec3(drift.x, height / segments, drift.y);
    }
    return pts;
}

void drawTrunk(ModelBuilder& b, const std::vector<vec3>& pts, float r0, float r1, MaterialId m) {
    const int n = static_cast<int>(pts.size()) - 1;
    for (int i = 0; i < n; ++i) {
        const float ta = static_cast<float>(i) / n, tb = static_cast<float>(i + 1) / n;
        b.capsule(pts[i], pts[i + 1], glm::mix(r0, r1, ta), glm::mix(r0, r1, tb), m);
    }
}

vec3 pathPoint(const std::vector<vec3>& pts, float t) {
    const float f = t * (pts.size() - 1);
    const int i = std::min(static_cast<int>(f), static_cast<int>(pts.size()) - 2);
    return glm::mix(pts[i], pts[i + 1], f - i);
}

void roots(ModelBuilder& b, Rng& rng, float trunkR, MaterialId m) {
    const int count = rng.rangeInt(4, 6);
    const float base = rng.range(0, 2 * PI);
    for (int i = 0; i < count; ++i) {
        const float a = base + i * 2 * PI / count + rng.range(-0.3f, 0.3f);
        const float len = trunkR * rng.range(1.8f, 2.8f);
        const vec3 start(0, trunkR * 1.2f, 0);
        const vec3 end(std::cos(a) * len, -2.5f, std::sin(a) * len);
        b.capsule(start, end, trunkR * 0.55f, 1.2f, m);
    }
}

// ---------------------------------------------------------------------------- trees
VoxelModel treeBroadleaf(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "oak_bark");
    const MaterialId leaves = c.mat("leaves", "oak_leaves");
    const MaterialId leavesAlt = c.mat("leavesAlt", "oak_leaves_dark");
    const float height = c.rangeParam("height", 70, 110);
    const float r0 = c.rangeParam("trunkRadius", 4.5f, 6.5f);
    const float crown = c.rangeParam("crownRadius", 13, 19);
    ModelBuilder b({-80, -12, -80}, {80, static_cast<int>(height) + 60, 80});

    const auto trunk = trunkPath(rng, height, c.num("bend", 0.7f), 6);
    drawTrunk(b, trunk, r0, r0 * 0.45f, bark);
    roots(b, rng, r0, bark);

    std::vector<std::pair<vec3, float>> clusters;
    clusters.push_back({trunk.back() + vec3(0, crown * 0.3f, 0), crown * 1.1f});
    const int branches = rng.rangeInt(5, 8);
    const float az0 = rng.range(0, 2 * PI);
    for (int i = 0; i < branches; ++i) {
        const float t = rng.range(0.45f, 0.85f);
        const vec3 start = pathPoint(trunk, t);
        const float az = az0 + i * 2 * PI / branches + rng.range(-0.4f, 0.4f);
        const float el = rng.range(0.35f, 0.9f);
        const float len = rng.range(0.28f, 0.45f) * height * (1.1f - t * 0.4f);
        const vec3 mid = start + dirFromAngles(az, el) * len * 0.55f;
        const vec3 end = mid + dirFromAngles(az + rng.range(-0.5f, 0.5f), el * 0.6f) * len * 0.5f;
        b.capsule(start, mid, r0 * 0.5f, r0 * 0.32f, bark);
        b.capsule(mid, end, r0 * 0.32f, 1.0f, bark);
        clusters.push_back({end + vec3(0, crown * 0.15f, 0), crown * rng.range(0.75f, 1.0f)});
        if (rng.chance(0.6f)) clusters.push_back({mid + vec3(0, crown * 0.35f, 0), crown * rng.range(0.55f, 0.75f)});
    }
    for (const auto& [p, r] : clusters)
        b.blob(p, vec3(r, r * 0.72f, r), leaves, 0.35f, 0.12f, rng.next(), true, 0.25f, leavesAlt, 0.09f);
    return b.build();
}

VoxelModel treeConifer(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "pine_bark");
    const MaterialId needles = c.mat("leaves", "pine_needles");
    const MaterialId needlesAlt = c.mat("leavesAlt", "pine_needles_dark");
    const float height = c.rangeParam("height", 110, 170);
    const float r0 = c.rangeParam("trunkRadius", 3.0f, 4.2f);
    const float maxR = c.rangeParam("crownRadius", 22, 30);
    ModelBuilder b({-48, -10, -48}, {48, static_cast<int>(height) + 20, 48});

    const auto trunk = trunkPath(rng, height, 0.25f, 5);
    drawTrunk(b, trunk, r0, 0.8f, bark);
    roots(b, rng, r0, bark);

    const float y0 = height * rng.range(0.15f, 0.25f);
    const u64 seed = rng.next();
    for (float y = y0; y < height + 6; y += rng.range(5.0f, 8.0f)) {
        const float t = (y - y0) / (height + 6 - y0);
        const float r = 3.0f + (maxR - 3.0f) * std::pow(1.0f - t, 0.95f);
        const vec3 center = pathPoint(trunk, std::min(y / height, 1.0f));
        // Drooping disc: thick at the trunk, thin and lower at the rim.
        for (int z = -static_cast<int>(r) - 2; z <= static_cast<int>(r) + 2; ++z)
            for (int x = -static_cast<int>(r) - 2; x <= static_cast<int>(r) + 2; ++x) {
                const float d = std::sqrt(static_cast<float>(x * x + z * z));
                const vec3 p = center + vec3(x, 0, z);
                const float edge = r * (0.8f + 0.35f * valueNoise3(p * 0.25f, seed));
                if (d > edge) continue;
                const float droop = d * 0.35f;
                const int thick = 1 + static_cast<int>(3.5f * (1.0f - d / edge));
                for (int k = 0; k < thick; ++k) {
                    const ivec3 v(static_cast<int>(p.x), static_cast<int>(center.y - droop + k), static_cast<int>(p.z));
                    if (hashToFloat(hash3(v.x, v.y, v.z, seed)) < 0.1f) continue;
                    b.setIfAir(v, valueNoise3(vec3(v) * 0.15f, seed + 1) > 0.2f ? needlesAlt : needles);
                }
            }
    }
    return b.build();
}

VoxelModel treeBirch(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "birch_bark");
    const MaterialId barkDark = c.mat("barkDark", "birch_bark_dark");
    const MaterialId leaves = c.mat("leaves", "birch_leaves");
    const MaterialId leavesAlt = c.mat("leavesAlt", "birch_leaves_light");
    const float height = c.rangeParam("height", 80, 125);
    const float r0 = c.rangeParam("trunkRadius", 2.2f, 3.0f);
    ModelBuilder b({-45, -6, -45}, {45, static_cast<int>(height) + 35, 45});

    const auto trunk = trunkPath(rng, height, 0.45f, 6);
    drawTrunk(b, trunk, r0, 1.0f, bark);
    // Black bark marks.
    const u64 seed = rng.next();
    for (int z = -8; z <= 8; ++z)
        for (int y = 0; y < static_cast<int>(height); ++y)
            for (int x = -8; x <= 8; ++x)
                if (b.get({x, y, z}) == bark && hashToFloat(hash3(x, y / 2, z, seed)) < 0.12f) b.set({x, y, z}, barkDark);

    const int clusters = rng.rangeInt(5, 8);
    for (int i = 0; i < clusters; ++i) {
        const float t = rng.range(0.5f, 1.0f);
        const vec3 p = pathPoint(trunk, t) + vec3(rng.range(-9, 9), rng.range(0, 8), rng.range(-9, 9));
        const float r = rng.range(8, 13);
        b.capsule(pathPoint(trunk, t * 0.95f), p, 1.2f, 0.8f, bark);
        b.blob(p, vec3(r, r * 1.1f, r), leaves, 0.35f, 0.15f, rng.next(), true, 0.3f, leavesAlt, 0.12f);
    }
    return b.build();
}

VoxelModel treeAcacia(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "acacia_bark");
    const MaterialId leaves = c.mat("leaves", "acacia_leaves");
    const MaterialId leavesAlt = c.mat("leavesAlt", "acacia_leaves_dark");
    const float height = c.rangeParam("height", 55, 85);
    const float r0 = c.rangeParam("trunkRadius", 3.0f, 4.2f);
    ModelBuilder b({-70, -8, -70}, {70, static_cast<int>(height) + 40, 70});

    const vec3 fork(rng.range(-6, 6), height * rng.range(0.45f, 0.6f), rng.range(-6, 6));
    b.capsule(vec3(0), fork, r0, r0 * 0.7f, bark);
    roots(b, rng, r0, bark);
    const int arms = rng.rangeInt(2, 4);
    const float az0 = rng.range(0, 2 * PI);
    for (int i = 0; i < arms; ++i) {
        const float az = az0 + i * 2 * PI / arms + rng.range(-0.4f, 0.4f);
        const vec3 end = fork + dirFromAngles(az, rng.range(0.6f, 0.95f)) * rng.range(25.0f, 40.0f);
        b.capsule(fork, end, r0 * 0.6f, 1.2f, bark);
        const float r = rng.range(14, 22);
        b.blob(end + vec3(0, 2, 0), vec3(r, 4.5f, r), leaves, 0.3f, 0.12f, rng.next(), true, 0.2f, leavesAlt, 0.1f);
    }
    return b.build();
}

VoxelModel bush(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId leaves = c.mat("leaves", "bush_leaves");
    const MaterialId leavesAlt = c.mat("leavesAlt", "oak_leaves_dark");
    const MaterialId berry = c.mat("berry", "berry_red");
    const float r = c.rangeParam("radius", 5, 10);
    ModelBuilder b({-20, -4, -20}, {20, 24, 20});
    const int blobs = rng.rangeInt(1, 3);
    for (int i = 0; i < blobs; ++i) {
        const vec3 p(rng.range(-r * 0.5f, r * 0.5f), r * 0.55f, rng.range(-r * 0.5f, r * 0.5f));
        b.blob(p, vec3(r, r * 0.75f, r) * rng.range(0.7f, 1.0f), leaves, 0.3f, 0.2f, rng.next(), true, 0.2f,
               leavesAlt, 0.15f);
    }
    const bool berries = rng.chance(c.num("berryChance", 0.35f));
    if (berries) {
        const u64 seed = rng.next();
        for (int z = -20; z < 20; ++z)
            for (int y = 0; y < 24; ++y)
                for (int x = -20; x < 20; ++x)
                    if (b.get({x, y, z}) == leaves && b.get({x, y + 1, z}) == AIR &&
                        hashToFloat(hash3(x, y, z, seed)) < 0.06f)
                        b.set({x, y, z}, berry);
    }
    return b.build();
}

VoxelModel rock(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId stone = c.mat("stone", "stone");
    const MaterialId stoneAlt = c.mat("stoneAlt", "stone_dark");
    const MaterialId moss = c.mat("moss", "moss");
    const float s = c.rangeParam("size", 5, 12);
    const int ext = static_cast<int>(s * 2.2f) + 4;
    ModelBuilder b({-ext, -ext / 2, -ext}, {ext, ext, ext});
    const int parts = rng.rangeInt(1, 3);
    for (int i = 0; i < parts; ++i) {
        const vec3 r(s * rng.range(0.8f, 1.3f), s * rng.range(0.5f, 0.85f), s * rng.range(0.8f, 1.3f));
        const vec3 p(rng.range(-s * 0.4f, s * 0.4f), r.y * 0.35f, rng.range(-s * 0.4f, s * 0.4f));
        b.blob(p, r, stone, 0.25f, 1.6f / s, rng.next(), false, 0.0f, stoneAlt, 0.9f / s);
    }
    const float mossChance = c.num("mossAmount", 0.8f);
    const u64 seed = rng.next();
    for (int z = -ext; z < ext; ++z)
        for (int x = -ext; x < ext; ++x)
            for (int y = ext - 1; y >= -ext / 2; --y) {
                const MaterialId m = b.get({x, y, z});
                if (m == AIR) continue;
                if (mossChance > 0.0f && valueNoise3(vec3(x, y, z) * 0.18f, seed) > 0.2f - mossChance * 0.5f) b.set({x, y, z}, moss);
                break; // only the topmost voxel
            }
    return b.build();
}

// ---------------------------------------------------------------------------- buildings
// House facing -Z (door side). Anchor = ground center of the footprint.
VoxelModel house(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId found = c.mat("foundation", "cobblestone");
    const MaterialId plaster = c.mats.id(rng.chance(0.5f) ? "plaster_white" : (rng.chance(0.5f) ? "plaster_cream" : "plaster_ochre"));
    const MaterialId beam = c.mat("beam", "timber_dark");
    const MaterialId floor = c.mat("floor", "planks");
    const MaterialId glass = c.mat("glass", "glass");
    const MaterialId door = c.mat("door", "door_wood");
    const bool slate = rng.chance(0.35f);
    const MaterialId roofA = c.mats.id(slate ? "roof_slate" : (rng.chance(0.3f) ? "thatch" : "roof_tile"));
    const MaterialId roofB = c.mats.id(slate ? "roof_slate_dark" : (roofA == c.mats.id("thatch") ? "thatch_dark" : "roof_tile_dark"));
    const MaterialId chimney = c.mat("chimney", "stone_brick");

    const int hw = rng.rangeInt(24, 36);  // half width (x)
    const int hd = rng.rangeInt(30, 44);  // half depth (z)
    const int wallH = rng.rangeInt(28, 34);
    const int fy = 3;                     // floor level
    const int top = fy + wallH;
    const int over = 4;                   // roof overhang
    const float slope = rng.range(0.65f, 0.9f);
    const int ridge = top + static_cast<int>((hw + over) * slope) + 3;
    ModelBuilder b({-hw - over - 2, -26, -hd - over - 2}, {hw + over + 3, ridge + 14, hd + over + 3});

    b.box({-hw - 1, -26, -hd - 1}, {hw + 1, fy - 1, hd + 1}, found);
    b.box({-hw, fy - 1, -hd}, {hw, fy - 1, hd}, floor);

    // Walls with timber framing.
    for (int y = fy; y < top; ++y)
        for (int z = -hd; z <= hd; ++z)
            for (int x = -hw; x <= hw; ++x) {
                const bool wallX = x <= -hw + 2 || x >= hw - 2;
                const bool wallZ = z <= -hd + 2 || z >= hd - 2;
                if (!wallX && !wallZ) continue;
                const int along = wallZ ? x + hw : z + hd;
                const bool post = (along % 16) < 3 || (wallX && wallZ); // regular studs + corner posts
                const bool rail = y < fy + 2 || y >= top - 2 || std::abs(y - (fy + wallH / 2)) <= 0;
                const bool outer = x == -hw || x == hw || z == -hd || z == hd;
                MaterialId m = plaster;
                if ((post || rail) && outer) m = beam;
                else if (post || rail) m = beam;
                b.set({x, y, z}, m);
            }
    // Diagonal braces in some lower panels.
    for (int panel = 0; panel < (2 * hw) / 16; ++panel) {
        if (!rng.chance(0.4f)) continue;
        const int x0 = -hw + panel * 16 + 3;
        for (int i = 0; i < 12; ++i)
            for (int t = 0; t < 2; ++t) b.set({x0 + i, fy + 2 + i, -hd + t}, beam);
    }
    // Door on the front (-Z), windows on all sides.
    b.box({-6, fy, -hd - 1}, {6, fy + 22, -hd + 3}, AIR);
    b.box({-7, fy + 23, -hd}, {7, fy + 24, -hd + 2}, beam);
    b.box({-6, fy, -hd + 2}, {-5, fy + 21, -hd + 12}, door); // open door leaf
    auto window = [&](ivec3 center, bool alongX) {
        const ivec3 ext = alongX ? ivec3(5, 5, 0) : ivec3(0, 5, 5);
        const ivec3 depth = alongX ? ivec3(0, 0, 2) : ivec3(2, 0, 0);
        b.box(center - ext - depth - ivec3(alongX, 1, !alongX), center + ext + depth + ivec3(alongX, 1, !alongX), beam);
        b.box(center - ext + ivec3(alongX, 0, !alongX) * 1 - depth, center + ext - ivec3(alongX, 0, !alongX) * 1 + depth, glass);
        b.box(center - ivec3(0, ext.y, 0) - depth, center + ivec3(0, ext.y, 0) + depth, beam); // mullion
    };
    const int wy = fy + 14;
    for (int x = -hw + 12; x <= hw - 12; x += 16)
        if (std::abs(x) > 12) window({x, wy, -hd + 1}, true);
    for (int x = -hw + 12; x <= hw - 12; x += 16) window({x, wy, hd - 1}, true);
    for (int z = -hd + 12; z <= hd - 12; z += 18) {
        window({-hw + 1, wy, z}, false);
        window({hw - 1, wy, z}, false);
    }
    // Gabled roof, ridge along Z.
    for (int z = -hd - over; z <= hd + over; ++z)
        for (int x = -hw - over; x <= hw + over; ++x) {
            const int yRoof = top + static_cast<int>((hw + over - std::abs(x)) * slope);
            const MaterialId m = ((std::abs(x) / 3) % 2 == 0) ? roofA : roofB;
            for (int k = 0; k < 3; ++k) b.set({x, yRoof - k, z}, m);
        }
    // Gable walls.
    for (int y = top; y < ridge; ++y)
        for (int x = -hw; x <= hw; ++x) {
            const int yRoof = top + static_cast<int>((hw + over - std::abs(x)) * slope) - 3;
            if (y > yRoof) continue;
            for (int t = 0; t < 3; ++t) {
                b.set({x, y, -hd + t}, std::abs(x) < 2 ? beam : plaster);
                b.set({x, y, hd - t}, std::abs(x) < 2 ? beam : plaster);
            }
        }
    // Chimney.
    const int cx = hw / 2, cz = rng.rangeInt(-hd / 2, hd / 2);
    b.box({cx - 3, fy, cz - 3}, {cx + 3, ridge + 8, cz + 3}, chimney);
    b.box({cx - 1, top, cz - 1}, {cx + 1, ridge + 8, cz + 1}, AIR);
    // Stone steps in front of the door.
    b.box({-7, fy - 2, -hd - 5}, {7, fy - 1, -hd - 1}, found);
    return b.build();
}

VoxelModel well(Ctx& c) {
    const MaterialId stone = c.mat("stone", "cobblestone");
    const MaterialId water = c.mat("water", "water");
    const MaterialId wood = c.mat("wood", "timber_dark");
    const MaterialId roof = c.mat("roof", "roof_tile");
    ModelBuilder b({-14, -40, -14}, {15, 40, 15});
    for (int z = -10; z <= 10; ++z)
        for (int x = -10; x <= 10; ++x) {
            const float d = std::sqrt(static_cast<float>(x * x + z * z));
            if (d <= 9.5f) {
                for (int y = -40; y < 9; ++y) {
                    if (d > 6.5f && y >= -25) b.set({x, y, z}, stone);
                    else if (d <= 6.5f && y < -6 && y >= -25) b.set({x, y, z}, water);
                    else if (y < -25) b.set({x, y, z}, stone);
                }
            }
        }
    for (int s : {-1, 1}) b.box({s * 8 - 1, 9, -1}, {s * 8 + 1, 30, 1}, wood);
    b.box({-8, 26, -1}, {8, 27, 1}, wood);
    for (int z = -12; z <= 12; ++z)
        for (int x = -11; x <= 11; ++x) {
            const int y = 36 - std::abs(z) / 2;
            b.set({x, y, z}, roof);
            b.set({x, y - 1, z}, roof);
        }
    return b.build();
}

VoxelModel lampPost(Ctx& c) {
    const MaterialId wood = c.mat("wood", "timber_dark");
    const MaterialId lamp = c.mat("lamp", "lantern_glow");
    const MaterialId iron = c.mat("metal", "iron_dark");
    ModelBuilder b({-8, -6, -8}, {9, 40, 9});
    b.box({-1, -6, -1}, {1, 30, 1}, wood);
    b.box({-1, 30, -1}, {6, 31, 1}, wood);
    b.box({3, 24, -2}, {7, 28, 2}, lamp);
    b.box({3, 29, -2}, {7, 29, 2}, iron);
    b.box({3, 23, -2}, {7, 23, 2}, iron);
    return b.build();
}

VoxelModel tower(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId brickA = c.mat("brick", "stone_brick");
    const MaterialId brickB = c.mat("brickAlt", "stone_brick_dark");
    const MaterialId moss = c.mat("moss", "moss");
    const MaterialId roofA = c.mat("roof", "roof_slate");
    const MaterialId roofB = c.mat("roofAlt", "roof_slate_dark");
    const MaterialId floorM = c.mat("floor", "planks");
    const bool ruined = rng.chance(c.num("ruinChance", 0.5f));
    const int R = rng.rangeInt(24, 30);
    const int H = rng.rangeInt(130, 190);
    const int wall = 5;
    const int roofH = static_cast<int>(R * rng.range(1.8f, 2.4f));
    ModelBuilder b({-R - 26, -32, -R - 26}, {R + 27, H + roofH + 12, R + 27});
    const u64 seed = rng.next();

    for (int z = -R; z <= R; ++z)
        for (int x = -R; x <= R; ++x) {
            const float d = std::sqrt(static_cast<float>(x * x + z * z));
            if (d > R + 0.5f) continue;
            const float ang = std::atan2(static_cast<float>(z), static_cast<float>(x));
            int localTop = H;
            if (ruined) localTop = static_cast<int>(H * (0.55f + 0.3f * (0.5f + 0.5f * valueNoise3(vec3(ang * 2.2f, 0, 0), seed))));
            for (int y = -32; y < localTop; ++y) {
                const bool isWall = d > R - wall;
                if (y < 0 || isWall) {
                    // Brick pattern: rows of 4, staggered columns along the circumference.
                    const int row = (y + 64) / 4;
                    const int col = static_cast<int>((ang + PI) * R / 7.0f + (row % 2) * 0.5f);
                    MaterialId m = hashToFloat(hash3(row, col, 0, seed)) < 0.35f ? brickB : brickA;
                    if (isWall && y > 0 && valueNoise3(vec3(x, y, z) * 0.08f, seed + 3) > 0.45f) m = moss;
                    b.set({x, y, z}, m);
                } else if (!ruined && y > 0 && y % 40 == 0) {
                    b.set({x, y, z}, floorM);
                }
            }
        }
    // Door and window slits.
    b.box({-5, 0, -R - 1}, {5, 22, -R + wall + 1}, AIR);
    for (int y = 30; y < H - 15; y += 34)
        for (int k = 0; k < 4; ++k) {
            const float a = k * PI / 2 + (y / 34) * 0.7f;
            const ivec3 p(static_cast<int>(std::cos(a) * (R - 2)), y, static_cast<int>(std::sin(a) * (R - 2)));
            b.box(p - ivec3(2, 0, 2), p + ivec3(2, 12, 2), AIR);
        }
    if (!ruined) {
        // Battlement ring and conical roof.
        for (int z = -R - 3; z <= R + 3; ++z)
            for (int x = -R - 3; x <= R + 3; ++x) {
                const float d = std::sqrt(static_cast<float>(x * x + z * z));
                if (d <= R + 3 && d > R - 1)
                    for (int y = H - 6; y < H; ++y) b.set({x, y, z}, brickB);
                const float rr = R + 5.0f;
                if (d > rr) continue;
                const int yTop = H + static_cast<int>((1.0f - d / rr) * roofH);
                const MaterialId m = (static_cast<int>(d) / 3) % 2 ? roofA : roofB;
                for (int y = H; y <= yTop; ++y)
                    if (y >= yTop - 2) b.set({x, y, z}, m);
            }
    } else {
        // Rubble around the base.
        for (int i = 0; i < 40; ++i) {
            const float a = rng.range(0, 2 * PI);
            const float d = rng.range(R * 0.8f, R + 22.0f);
            b.blob(vec3(std::cos(a) * d, 1, std::sin(a) * d), vec3(rng.range(2, 5), rng.range(1.5f, 3), rng.range(2, 5)),
                   rng.chance(0.5f) ? brickA : brickB, 0.2f, 0.4f, rng.next(), true);
        }
    }
    return b.build();
}

VoxelModel stoneCircle(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId stone = c.mat("stone", "stone_light");
    const MaterialId stoneAlt = c.mat("stoneAlt", "stone");
    const MaterialId moss = c.mat("moss", "moss");
    const int count = rng.rangeInt(9, 13);
    const float radius = rng.range(55, 75);
    ModelBuilder b({-90, -14, -90}, {91, 50, 91});
    const u64 seed = rng.next();
    for (int i = 0; i < count; ++i) {
        if (rng.chance(0.15f)) continue; // fallen / missing stones
        const float a = i * 2 * PI / count;
        const vec3 base(std::cos(a) * radius, 0, std::sin(a) * radius);
        const float h = rng.range(24, 40), w = rng.range(4.5f, 6.5f), d = rng.range(3, 4.5f);
        const vec3 lean(rng.range(-0.08f, 0.08f), 1, rng.range(-0.08f, 0.08f));
        for (int y = -10; y < static_cast<int>(h); ++y) {
            const vec3 cpos = base + lean * static_cast<float>(y);
            const float taper = 1.0f - 0.25f * std::max(0, y) / h;
            for (int z = -8; z <= 8; ++z)
                for (int x = -8; x <= 8; ++x) {
                    // Rotate the slab to face the center.
                    const float lx = x * std::cos(a) + z * std::sin(a);
                    const float lz = -x * std::sin(a) + z * std::cos(a);
                    const vec3 p = cpos + vec3(x, 0, z);
                    const float n = valueNoise3(p * 0.3f, seed) * 0.8f;
                    if (std::abs(lz) > w * taper + n || std::abs(lx) > d * taper + n) continue;
                    MaterialId m = valueNoise3(p * 0.2f, seed + 1) > 0.2f ? stoneAlt : stone;
                    if (valueNoise3(p * 0.15f, seed + 2) > 0.35f) m = moss;
                    b.set(ivec3(glm::floor(p)), m);
                }
        }
    }
    // Altar stone.
    b.blob(vec3(0, 2, 0), vec3(9, 4, 6), stone, 0.15f, 0.3f, rng.next(), false);
    return b.build();
}

VoxelModel ruins(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId brickA = c.mat("brick", "sandstone_brick");
    const MaterialId brickB = c.mat("brickAlt", "sandstone_brick_dark");
    const MaterialId moss = c.mat("overgrowth", "vine");
    ModelBuilder b({-60, -12, -60}, {61, 60, 61});
    const u64 seed = rng.next();
    const int walls = rng.rangeInt(3, 6);
    for (int w = 0; w < walls; ++w) {
        const ivec3 start(rng.rangeInt(-40, 40), 0, rng.rangeInt(-40, 40));
        const bool alongX = rng.chance(0.5f);
        const int len = rng.rangeInt(20, 50);
        const int maxH = rng.rangeInt(18, 45);
        for (int i = 0; i < len; ++i) {
            const int h = static_cast<int>(maxH * (0.35f + 0.65f * (0.5f + 0.5f * valueNoise3(vec3(i * 0.15f, w, 0), seed))));
            for (int y = -10; y < h; ++y)
                for (int t = 0; t < 4; ++t) {
                    const ivec3 p = start + (alongX ? ivec3(i, y, t) : ivec3(t, y, i));
                    const int row = (y + 64) / 3;
                    const int col = (i + (row % 2) * 3) / 6;
                    MaterialId m = hashToFloat(hash3(row, col, w, seed)) < 0.4f ? brickB : brickA;
                    if (y > 2 && hashToFloat(hash3(p.x, p.y, p.z, seed + 9)) < 0.04f) continue; // erosion holes
                    if (valueNoise3(vec3(p) * 0.12f, seed + 4) > 0.5f) m = moss;
                    b.set(p, m);
                }
        }
    }
    // A few broken pillars.
    for (int i = 0; i < rng.rangeInt(2, 5); ++i) {
        const vec3 p(rng.range(-45, 45), 0, rng.range(-45, 45));
        b.capsule(p - vec3(0, 8, 0), p + vec3(0, rng.range(10, 40), 0), 4.5f, 4.0f, brickA);
    }
    return b.build();
}

using GenFn = VoxelModel (*)(Ctx&);
const std::unordered_map<std::string, GenFn>& registry() {
    static const std::unordered_map<std::string, GenFn> r = {
        {"tree_broadleaf", treeBroadleaf}, {"tree_conifer", treeConifer}, {"tree_birch", treeBirch},
        {"tree_acacia", treeAcacia},       {"bush", bush},                {"rock", rock},
        {"house", house},                  {"well", well},                {"lamp_post", lampPost},
        {"tower", tower},                  {"stone_circle", stoneCircle}, {"ruins", ruins},
    };
    return r;
}

} // namespace

VoxelModel generate(const std::string& name, Rng& rng, const MaterialRegistry& mats, const nlohmann::json& params) {
    auto it = registry().find(name);
    if (it == registry().end()) throw std::runtime_error("Unknown structure generator: " + name);
    Ctx ctx{rng, mats, params};
    return it->second(ctx);
}

} // namespace vox::generators
