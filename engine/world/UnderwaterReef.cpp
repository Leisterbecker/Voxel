// Models of the warm sea (D-U7): corals, sponges, anemones, giant clams and the small life of a tropical reef.
// Generators like those in UnderwaterFlora.cpp (design units of 0.1 m, y = 0 is the first water voxel above the bed),
// reached through generators::generateUnderwater for names starting with "uw_". Placement and data: Underwater.cpp,
// assets/underwater.json (sea characters "saumriff", "lagune", "korallengarten").
// Every growth form is a draw function into a ModelBuilder; single colonies wrap one of them, coral heads and knolls
// ("uw_coral_mound", "bommie") combine many on a rock core. Colours come from palettes (params "colors" etc.), so one
// species shows several colour morphs like on a real reef.
#include "world/UnderwaterFlora.hpp"

#include "core/Hash.hpp"
#include "world/Materials.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <numbers>
#include <nlohmann/json.hpp>
#include <string>
#include <unordered_map>

namespace vox::generators {

namespace {

constexpr float PI = std::numbers::pi_v<float>;

struct Ctx {
    Rng& rng;
    const MaterialRegistry& mats;
    const nlohmann::json& params;
    float scale;
    MaterialId mat(const char* key, const char* fallback) const { return mats.id(params.value(key, std::string(fallback))); }
    float num(const char* key, float fallback) const { return params.value(key, fallback); }
    // Length ranges: JSON in meters, result in design units.
    float lenRange(const char* key, float lo, float hi) const {
        if (params.contains(key)) return rng.range(params[key][0].get<float>(), params[key][1].get<float>()) * 10.0f;
        return rng.range(lo, hi);
    }
    // One colour of a palette: params[key] (list of material names) or the defaults.
    MaterialId pick(const char* key, std::initializer_list<const char*> defaults) const {
        if (params.contains(key) && params[key].is_array() && !params[key].empty())
            return mats.id(params[key][rng.next() % params[key].size()].get<std::string>());
        return mats.id(*(defaults.begin() + rng.next() % defaults.size()));
    }
};

// Palettes (material names in materials.json).
#define PAL_BRANCH {"coral_staghorn", "coral_purple", "coral_blue", "coral_pink", "coral_lime", "coral_yellow", "coral_cyan"}
#define PAL_TIP {"coral_white_tip", "coral_cyan", "coral_staghorn_tip", "coral_yellow", "coral_pink"}
#define PAL_PLATE {"coral_table", "coral_green", "coral_blue", "coral_purple", "coral_lime", "coral_elkhorn"}
#define PAL_DOME {"coral_brain", "coral_green", "coral_lime", "coral_orange", "coral_boulder_alt", "coral_magenta"}
#define PAL_SOFT {"coral_soft", "coral_soft_alt", "coral_magenta", "coral_orange", "coral_purple", "coral_red", "coral_pink"}
#define PAL_FAN {"coral_fan", "coral_fan_red", "coral_purple", "coral_orange", "coral_yellow"}
#define PAL_SPONGE {"sponge_orange", "sponge_purple", "coral_red", "coral_yellow", "coral_blue"}
#define PAL_ANEMONE {"anemone_magenta", "anemone_green", "anemone_purple", "anemone_orange", "anemone_white"}
#define PAL_WHIP {"sea_whip_yellow", "sea_whip_red", "coral_purple", "coral_orange"}

ivec3 fl(vec3 p) { return ivec3(glm::floor(p)); }

vec3 rotateAround(vec3 v, vec3 axis, float a) { // Rodrigues
    const float c = std::cos(a), s = std::sin(a);
    return v * c + glm::cross(axis, v) * s + axis * glm::dot(axis, v) * (1.0f - c);
}

// A line of voxels from a to e with radius r (0 = one voxel), the last `tipLen` design units in `tip`.
void line(ModelBuilder& b, vec3 a, vec3 e, MaterialId m, MaterialId tip = AIR, float tipLen = 0.0f, float r = 0.0f) {
    const float len = glm::length(e - a);
    const int n = std::max(1, static_cast<int>(std::ceil(len * 1.5f)));
    const int ri = static_cast<int>(std::ceil(r));
    for (int i = 0; i <= n; ++i) {
        const float t = static_cast<float>(i) / n;
        const MaterialId mm = tip != AIR && (1.0f - t) * len < tipLen ? tip : m;
        const ivec3 p = fl(glm::mix(a, e, t));
        if (ri == 0) b.setIfAir(p, mm);
        else
            for (int dz = -ri; dz <= ri; ++dz)
                for (int dy = -ri; dy <= ri; ++dy)
                    for (int dx = -ri; dx <= ri; ++dx)
                        if (static_cast<float>(dx * dx + dy * dy + dz * dz) <= r * r + 0.3f) b.setIfAir(p + ivec3(dx, dy, dz), mm);
    }
}

// --- Growth forms --------------------------------------------------------------------------------------------------

// Branching coral (Geweihkoralle): forking branches growing up and out, a contrasting tip.
void branchRec(ModelBuilder& b, Rng& rng, vec3 p, vec3 dir, float len, int depth, MaterialId m, MaterialId tip, float r) {
    const vec3 e = p + dir * len;
    line(b, p, e, m, depth == 0 ? tip : AIR, 1.0f, r);
    if (depth == 0) return;
    const int kids = rng.chance(0.35f) ? 3 : 2;
    for (int k = 0; k < kids; ++k) {
        const vec3 side = glm::normalize(glm::cross(dir, vec3(rng.range(-1.0f, 1.0f), rng.range(-0.2f, 0.2f), rng.range(-1.0f, 1.0f))) + vec3(1e-4f));
        vec3 nd = rotateAround(dir, side, rng.range(0.3f, 0.65f));
        nd.y = std::max(nd.y, 0.2f); // keep growing upwards
        branchRec(b, rng, e, glm::normalize(nd), len * rng.range(0.72f, 0.92f), depth - 1, m, tip, depth > 2 ? r : 0.0f);
    }
}

void drawBranching(ModelBuilder& b, Rng& rng, vec3 base, float spread, float h, MaterialId m, MaterialId tip) {
    const int roots = std::max(2, static_cast<int>(spread * spread / 5.0f * rng.range(0.6f, 1.0f)));
    for (int i = 0; i < roots; ++i) {
        const float a = rng.range(0.0f, 2.0f * PI), r = spread * std::sqrt(rng.range(0.0f, 1.0f)) * 0.7f;
        const vec3 p = base + vec3(std::cos(a) * r, 0.0f, std::sin(a) * r);
        const vec3 dir = glm::normalize(vec3(std::cos(a) * 0.45f + rng.range(-0.3f, 0.3f), 1.0f, std::sin(a) * 0.45f + rng.range(-0.3f, 0.3f)));
        branchRec(b, rng, p, dir, h * rng.range(0.22f, 0.3f), rng.rangeInt(3, 4), m, tip, h > 12.0f ? 0.6f : 0.0f);
    }
}

// Elkhorn coral (Elchgeweihkoralle): a stout trunk with broad, flattened palms spreading outwards and slightly up.
void drawElkhorn(ModelBuilder& b, Rng& rng, vec3 base, float size, MaterialId m, MaterialId tip) {
    const float trunk = size * rng.range(0.25f, 0.4f);
    line(b, base, base + vec3(0, trunk, 0), m, AIR, 0.0f, 1.2f);
    for (int k = rng.rangeInt(3, 5); k > 0; --k) {
        const float a = rng.range(0.0f, 2.0f * PI);
        const vec3 out(std::cos(a), 0.0f, std::sin(a)), side(-out.z, 0.0f, out.x);
        const vec3 o = base + vec3(0, trunk, 0);
        const float len = size * rng.range(0.6f, 1.0f), rise = rng.range(0.15f, 0.45f);
        for (float t = 0.0f; t <= len; t += 0.5f) {
            const float w = 1.0f + std::min(t, len - t) * 0.35f; // widest in the middle of the palm
            const vec3 cc = o + out * t + vec3(0, t * rise, 0);
            for (float s = -w; s <= w; s += 0.5f)
                b.setIfAir(fl(cc + side * s), t > len - 1.5f || std::abs(s) > w - 0.8f ? tip : m);
            if (t > len * 0.6f && rng.chance(0.08f)) // the palm splits into fingers near its end
                line(b, cc, cc + out * rng.range(2.0f, 4.0f) + side * rng.range(-3.0f, 3.0f) + vec3(0, 1.5f, 0), m, tip, 1.0f);
        }
    }
}

// Table/plate coral (Tischkoralle): a stalk carrying a flat, slightly dished plate with a ragged, paler rim.
void drawTable(ModelBuilder& b, Rng& rng, vec3 base, float r, float stalk, MaterialId m, MaterialId rim, int tiers) {
    const float tilt = rng.range(0.0f, 0.12f), tiltA = rng.range(0.0f, 2.0f * PI);
    const u64 seed = rng.next();
    for (int t = 0; t < tiers; ++t) {
        const float rr = r * (t ? rng.range(0.45f, 0.65f) : 1.0f);
        const vec3 cc = base + (t ? vec3(rng.range(-0.3f, 0.3f) * r, 0.0f, rng.range(-0.3f, 0.3f) * r) : vec3(0.0f));
        const float y0 = base.y + stalk + (t ? rng.range(3.0f, 6.0f) : 0.0f);
        line(b, vec3(cc.x, base.y, cc.z), vec3(cc.x, y0, cc.z), m, AIR, 0.0f, rr > 8.0f ? 1.0f : 0.0f);
        b.field(vec3(cc.x - rr - 1, y0 - 2, cc.z - rr - 1), vec3(cc.x + rr + 1, y0 + rr * 0.4f + 2, cc.z + rr + 1), [&](vec3 q) -> MaterialId {
            const vec2 d(q.x - cc.x, q.z - cc.z);
            const float dist = glm::length(d);
            const float ang = std::atan2(d.y, d.x);
            const float edge = rr * (0.85f + 0.1f * std::sin(ang * 5.0f + static_cast<float>(seed % 7)) +
                                     0.08f * (hashToFloat(hash2(static_cast<i64>(ang * 9.0f), t, seed)) - 0.5f));
            if (dist > edge) return AIR;
            const float surf = y0 + 0.12f * dist * dist / rr + tilt * (d.x * std::cos(tiltA) + d.y * std::sin(tiltA)); // dished
            if (std::abs(q.y - surf) > (dist < rr * 0.3f ? 1.1f : 0.6f)) return AIR;
            return dist > edge - 1.5f ? rim : m;
        }, true);
    }
}

// Lettuce/foliose coral (Salatkoralle): whorls of thin, wavy, upturned plates around a centre.
void drawLettuce(ModelBuilder& b, Rng& rng, vec3 base, float r, MaterialId m, MaterialId rim) {
    const u64 seed = rng.next();
    const int whorls = rng.rangeInt(3, 6);
    b.field(base - vec3(r + 1, 0.0f, r + 1), base + vec3(r + 1, r * 1.1f, r + 1), [&](vec3 q) -> MaterialId {
        const vec3 d = q - base;
        const float dist = glm::length(vec2(d.x, d.z));
        if (dist > r) return AIR;
        const float ang = std::atan2(d.z, d.x);
        // Concentric upturned sheets, waved along the angle.
        const float phase = dist / r * static_cast<float>(whorls) + 0.35f * std::sin(ang * 4.0f + static_cast<float>(seed % 11));
        const float frac = phase - std::floor(phase);
        const float sheetY = dist * 0.9f * (0.4f + 0.6f * frac) + 0.8f * std::sin(ang * 7.0f + dist * 0.5f);
        if (std::abs(d.y - sheetY) > 0.7f || frac < 0.55f) return AIR;
        return frac > 0.88f ? rim : m;
    }, true);
}

// Brain coral (Hirnkoralle): a dome with a maze of grooves, carved one voxel deep and darker in the bottom.
void drawBrain(ModelBuilder& b, Rng& rng, vec3 base, float r, MaterialId m, MaterialId groove) {
    const float hy = r * rng.range(0.6f, 0.85f);
    const float f = rng.range(1.0f, 1.4f), ph = rng.range(0.0f, 6.0f);
    b.field(base + vec3(-r - 1, -1.0f, -r - 1), base + vec3(r + 1, hy + 1, r + 1), [&](vec3 q0) -> MaterialId {
        const vec3 q = q0 - base;
        const float d = glm::length(vec3(q.x / r, (q.y + 0.5f) / hy, q.z / r));
        if (d > 1.0f) return AIR;
        const float shell = (1.0f - d) * r;
        if (shell > 2.2f) return m;
        const float v = std::sin(f * q.x + 1.6f * std::sin(0.45f * q.z + ph)) * std::sin(f * q.z + 1.6f * std::sin(0.45f * q.x - ph));
        const bool inGroove = std::abs(v) < 0.3f;
        if (inGroove && shell < 0.9f) return AIR;
        return inGroove ? groove : m;
    }, true);
}

// Pillar coral (Säulenkoralle): upright columns from a common base, fuzzy with polyps (paler skin).
void drawPillars(ModelBuilder& b, Rng& rng, vec3 base, float spread, float h, MaterialId m, MaterialId skin) {
    for (int i = rng.rangeInt(3, 8); i > 0; --i) {
        const vec3 p = base + vec3(rng.range(-spread, spread), 0.0f, rng.range(-spread, spread));
        const float hh = h * rng.range(0.45f, 1.0f), r = rng.range(0.9f, 1.8f);
        for (float y = 0.0f; y < hh; y += 0.5f) {
            const float k = y > hh - r ? (y - hh + r) / r : 0.0f;
            const float rr = r * std::sqrt(std::max(0.0f, 1.0f - k * k)); // rounded top
            for (float a = 0.0f; a < 2.0f * PI; a += 0.5f / std::max(rr, 0.5f))
                b.setIfAir(fl(p + vec3(std::cos(a) * rr, y, std::sin(a) * rr)), rng.chance(0.35f) ? skin : m);
            b.setIfAir(fl(p + vec3(0, y, 0)), m);
        }
    }
}

// Massive coral (Porenkoralle): lumpy mounds of a few blobs.
void drawMassive(ModelBuilder& b, Rng& rng, vec3 base, float r, float h, MaterialId m, MaterialId alt) {
    for (int i = rng.rangeInt(2, 4); i > 0; --i) {
        const float a = rng.range(0.0f, 2.0f * PI), rr = i > 1 ? rng.range(0.2f, 0.6f) * r : 0.0f;
        const vec3 ctr = base + vec3(std::cos(a) * rr, 0.0f, std::sin(a) * rr);
        const vec3 rad = vec3(rng.range(0.5f, 0.85f), i > 1 ? rng.range(0.5f, 0.9f) : 1.0f, rng.range(0.5f, 0.85f)) * vec3(r, h, r);
        b.blob(ctr, rad, rng.chance(0.3f) ? alt : m, 0.22f, 0.25f, rng.next(), true, 0.0f, alt, 0.15f, -0.05f);
    }
}

// Sea fan (Gorgonie): a lace of fine branches in one vertical plane through `base` along `u`.
void fanRec(ModelBuilder& b, Rng& rng, vec3 o, vec3 u, vec2 p, vec2 dir, float len, int depth, MaterialId m) {
    const vec2 e = p + dir * len;
    line(b, o + u * p.x + vec3(0, p.y, 0), o + u * e.x + vec3(0, e.y, 0), m);
    if (depth == 0) return;
    for (const float s : {-1.0f, 1.0f}) {
        const float a = s * rng.range(0.25f, 0.55f);
        const vec2 nd(dir.x * std::cos(a) - dir.y * std::sin(a), dir.x * std::sin(a) + dir.y * std::cos(a));
        fanRec(b, rng, o, u, e, glm::normalize(vec2(nd.x, std::max(nd.y, 0.1f))), len * rng.range(0.72f, 0.88f), depth - 1, m);
    }
}

void drawFan(ModelBuilder& b, Rng& rng, vec3 base, float h, vec3 u, MaterialId m) {
    const float trunk = rng.range(1.0f, 2.5f);
    line(b, base, base + vec3(0.0f, trunk, 0.0f), m, AIR, 0.0f, 0.5f);
    for (const float a : {-0.75f, 0.0f, 0.75f}) // three main limbs spread the fan sideways
        fanRec(b, rng, base, u, vec2(0.0f, trunk), glm::normalize(vec2(a + rng.range(-0.15f, 0.15f), 1.0f)), h * 0.27f, 4, m);
    const float w = h * 0.55f;
    for (int i = static_cast<int>(w * h * 0.2f); i > 0; --i) { // fine cross-links make the lace
        const vec2 q(rng.range(-w, w), rng.range(trunk + 1.0f, h + trunk));
        if (glm::length(vec2(q.x / w, (q.y - trunk) / h)) > 0.95f) continue;
        const vec2 e = q + vec2(rng.range(-1.5f, 1.5f), rng.range(-1.0f, 1.0f));
        line(b, base + u * q.x + vec3(0, q.y, 0), base + u * e.x + vec3(0, e.y, 0), m);
    }
}

// Sea whips (Peitschenkorallen): a few long, thin, gently curved rods.
void drawWhips(ModelBuilder& b, Rng& rng, vec3 base, float h, MaterialId m) {
    for (int i = rng.rangeInt(3, 7); i > 0; --i) {
        vec3 p = base + vec3(rng.range(-2.0f, 2.0f), 0.0f, rng.range(-2.0f, 2.0f));
        vec3 dir = glm::normalize(vec3(rng.range(-0.3f, 0.3f), 1.0f, rng.range(-0.3f, 0.3f)));
        const vec3 bend(rng.range(-0.04f, 0.04f), 0.0f, rng.range(-0.04f, 0.04f));
        for (int k = static_cast<int>(h * rng.range(0.5f, 1.0f)); k > 0; --k) {
            b.setIfAir(fl(p), m);
            dir = glm::normalize(dir + bend);
            p += dir;
        }
    }
}

// Soft coral (Weichkoralle): pale stalks carrying lobed, porous cushions.
void drawSoft(ModelBuilder& b, Rng& rng, vec3 base, float spread, float h, MaterialId m, MaterialId stalk) {
    for (int i = rng.rangeInt(2, 5); i > 0; --i) {
        const vec3 p = base + vec3(rng.range(-spread, spread) * 0.6f, 0.0f, rng.range(-spread, spread) * 0.6f);
        const float sh = rng.range(0.4f, 0.8f) * h;
        line(b, p, p + vec3(rng.range(-1.0f, 1.0f), sh, rng.range(-1.0f, 1.0f)), stalk, AIR, 0.0f, 0.5f);
        for (int k = rng.rangeInt(3, 5); k > 0; --k)
            b.blob(p + vec3(rng.range(-2.0f, 2.0f), sh + rng.range(-1.0f, 2.0f), rng.range(-2.0f, 2.0f)), vec3(rng.range(1.3f, 2.8f)), m, 0.35f, 0.6f,
                   rng.next(), true, 0.25f);
    }
}

// Anemones (Anemonen): a carpet of short tentacles on a disc, bright colours.
void drawAnemone(ModelBuilder& b, vec3 base, float r, MaterialId m, MaterialId column) {
    b.field(base + vec3(-r - 1, 0.0f, -r - 1), base + vec3(r + 1, 4.0f, r + 1), [&](vec3 q0) -> MaterialId {
        const vec3 q = q0 - base;
        const float d = glm::length(vec2(q.x, q.z));
        if (d > r) return AIR;
        if (q.y < 1.0f) return column;
        const float tent = 1.5f + 2.0f * hashToFloat(hash2(static_cast<i64>(std::floor(q0.x)), static_cast<i64>(std::floor(q0.z)), 0xA3E));
        return q.y < tent && d > 0.8f ? m : AIR;
    }, true);
}

// Tube sponges (Röhrenschwämme): hollow upright tubes; `barrel`: one wide vase with ridges (Fassschwamm).
void drawTubes(ModelBuilder& b, Rng& rng, vec3 base, float spread, float hMax, bool barrel, float rMax, MaterialId m) {
    for (int i = barrel ? 1 : rng.rangeInt(3, 7); i > 0; --i) {
        const vec2 p = vec2(base.x, base.z) + vec2(rng.range(-spread, spread), rng.range(-spread, spread));
        const float h = barrel ? hMax : rng.range(0.4f, 1.0f) * hMax;
        const float r0 = barrel ? rMax * 0.55f : rng.range(1.2f, 2.5f), r1 = barrel ? rMax : r0 * rng.range(0.9f, 1.3f);
        const float wall = barrel ? 1.8f : 1.0f;
        const vec2 lean(rng.range(-0.08f, 0.08f), rng.range(-0.08f, 0.08f));
        b.field(vec3(p.x - r1 - 2, base.y, p.y - r1 - 2), vec3(p.x + r1 + 2, base.y + h, p.y + r1 + 2), [&](vec3 q) -> MaterialId {
            const float y = q.y - base.y, t = y / h;
            const vec2 ctr = p + lean * y;
            const float rad = glm::mix(r0, r1, barrel ? std::sqrt(t) : t);
            const vec2 d(q.x - ctr.x, q.z - ctr.y);
            float dist = glm::length(d);
            if (barrel) dist += 0.4f * std::sin(std::atan2(d.y, d.x) * 9.0f); // vertical ridges
            if (dist > rad) return AIR;
            if (dist < rad - wall && y > 1.0f) return AIR; // hollow, closed at the foot
            return m;
        }, true);
    }
}

// Colonies on the upper surface of what is built so far within radius r of the axis: first solid voxel from above at
// random spots, one growth form each (coral heads, knolls, arches).
void colonize(ModelBuilder& b, const Ctx& c, Rng& rng, float r, int topY, int count, float sz) {
    for (int i = count; i > 0; --i) {
        const float a = rng.range(0.0f, 2.0f * PI), rr = r * std::sqrt(rng.range(0.0f, 1.0f)) * 0.9f;
        const int x = static_cast<int>(std::cos(a) * rr), z = static_cast<int>(std::sin(a) * rr);
        int y = topY;
        while (y > 0 && b.get({x, y, z}) == AIR) --y;
        if (y <= 0) continue;
        const vec3 base(static_cast<float>(x), static_cast<float>(y) + 0.5f, static_cast<float>(z));
        const vec3 out = std::abs(x) + std::abs(z) > 0 ? glm::normalize(vec3(x, 0, z)) : vec3(1, 0, 0);
        switch (rng.next() % 11) {
        case 0:
        case 1: drawBranching(b, rng, base, rng.range(3.0f, 6.0f) * sz, rng.range(6.0f, 11.0f) * sz, c.pick("branch", PAL_BRANCH), c.pick("tips", PAL_TIP)); break;
        case 2: drawTable(b, rng, base, rng.range(5.0f, 10.0f) * sz, rng.range(1.0f, 3.0f), c.pick("plate", PAL_PLATE), c.pick("rims", {"coral_white_tip", "coral_cyan", "coral_table_rim"}), 1); break;
        case 3: drawBrain(b, rng, base - vec3(0, 1, 0), rng.range(3.0f, 6.0f) * sz, c.pick("dome", PAL_DOME), c.mat("groove", "coral_brain_groove")); break;
        case 4: drawSoft(b, rng, base, rng.range(2.0f, 4.0f), rng.range(3.0f, 6.0f), c.pick("soft", PAL_SOFT), c.mat("stalk", "coral_soft_stalk")); break;
        case 5: drawFan(b, rng, base, rng.range(8.0f, 16.0f) * sz, vec3(-out.z, 0.0f, out.x), c.pick("fan", PAL_FAN)); break;
        case 6: drawAnemone(b, base, rng.range(1.5f, 3.0f), c.pick("anemone", PAL_ANEMONE), c.mat("column", "anemone_column")); break;
        case 7: drawTubes(b, rng, base, rng.range(1.0f, 2.5f), rng.range(5.0f, 12.0f), false, 2.5f, c.pick("sponge", PAL_SPONGE)); break;
        case 8: drawPillars(b, rng, base, rng.range(1.0f, 3.0f), rng.range(6.0f, 14.0f) * sz, c.pick("pillar", {"coral_elkhorn", "coral_yellow", "coral_staghorn"}), c.mat("skin", "coral_white_tip")); break;
        case 9: drawLettuce(b, rng, base - vec3(0, 0.5f, 0), rng.range(4.0f, 7.0f), c.pick("lettuce", {"coral_green", "coral_lime", "coral_purple", "coral_orange"}), c.mat("rim", "coral_white_tip")); break;
        default: drawWhips(b, rng, base, rng.range(6.0f, 12.0f), c.pick("whip", PAL_WHIP)); break;
        }
    }
}

// Life hanging under ceilings (arches, ledges, grottos): sponges, soft corals and anemones on the first solid voxel above
// random spots between lo.y and hi.y, and a few whips hanging down.
void underside(ModelBuilder& b, const Ctx& c, Rng& rng, vec3 lo, vec3 hi, int count) {
    for (int i = count; i > 0; --i) {
        const int x = static_cast<int>(rng.range(lo.x, hi.x)), z = static_cast<int>(rng.range(lo.z, hi.z));
        int y = static_cast<int>(lo.y);
        while (y < hi.y && b.get({x, y, z}) == AIR) ++y;
        if (y >= hi.y || y <= static_cast<int>(lo.y)) continue;
        const vec3 p(static_cast<float>(x), static_cast<float>(y) - 0.5f, static_cast<float>(z));
        switch (rng.next() % 4) {
        case 0: b.blob(p, vec3(rng.range(1.0f, 2.2f)), c.pick("sponge", PAL_SPONGE), 0.3f, 0.6f, rng.next(), true, 0.2f); break;
        case 1: b.blob(p, vec3(rng.range(1.2f, 2.5f)), c.pick("soft", PAL_SOFT), 0.35f, 0.6f, rng.next(), true, 0.3f); break;
        case 2: b.blob(p, vec3(rng.range(0.8f, 1.6f), 0.8f, rng.range(0.8f, 1.6f)), c.pick("anemone", PAL_ANEMONE), 0.3f, 0.8f, rng.next(), true, 0.4f); break;
        default: line(b, p, p - vec3(rng.range(-1.0f, 1.0f), rng.range(3.0f, 7.0f), rng.range(-1.0f, 1.0f)), c.pick("whip", PAL_WHIP)); break;
        }
    }
}

// --- Single colonies -------------------------------------------------------------------------------------------------

VoxelModel branchingCoral(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.pick("colors", PAL_BRANCH), tip = c.pick("tips", PAL_TIP);
    const float spread = c.lenRange("radius", 6.0f, 15.0f), h = c.lenRange("height", 8.0f, 16.0f);
    const int ext = static_cast<int>(spread + h * 0.7f) + 3;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, static_cast<int>(h * 1.3f) + 4, ext + 1}, c.scale);
    drawBranching(b, rng, vec3(0.0f), spread, h, m, tip);
    return b.build();
}

VoxelModel elkhornCoral(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.mat("material", "coral_elkhorn"), tip = c.pick("tips", {"coral_white_tip", "coral_yellow"});
    const float size = c.lenRange("size", 10.0f, 18.0f);
    const int ext = static_cast<int>(size * 1.3f) + 4;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, static_cast<int>(size * 0.9f) + 6, ext + 1}, c.scale);
    drawElkhorn(b, rng, vec3(0.0f), size, m, tip);
    return b.build();
}

VoxelModel tableCoral(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.pick("colors", PAL_PLATE), rim = c.pick("rims", {"coral_table_rim", "coral_white_tip", "coral_cyan", "coral_yellow"});
    const float r = c.lenRange("radius", 9.0f, 20.0f), stalk = c.lenRange("stalk", 3.0f, 8.0f);
    const int ext = static_cast<int>(r) + 3;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, static_cast<int>(stalk + r * 0.5f) + 10, ext + 1}, c.scale);
    drawTable(b, rng, vec3(0.0f), r, stalk, m, rim, rng.chance(0.35f) ? 2 : 1);
    return b.build();
}

VoxelModel lettuceCoral(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.pick("colors", {"coral_green", "coral_lime", "coral_yellow", "coral_orange", "coral_purple"}),
                     rim = c.pick("rims", {"coral_white_tip", "coral_cyan", "coral_yellow"});
    const float r = c.lenRange("radius", 6.0f, 12.0f);
    const int ext = static_cast<int>(r) + 2;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, static_cast<int>(r * 1.2f) + 4, ext + 1}, c.scale);
    drawLettuce(b, rng, vec3(0.0f), r, m, rim);
    return b.build();
}

VoxelModel brainCoral(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.pick("colors", PAL_DOME), groove = c.mat("groove", "coral_brain_groove");
    const float r = c.lenRange("radius", 5.0f, 13.0f);
    const int ext = static_cast<int>(r) + 2;
    ModelBuilder b({-ext, -2, -ext}, {ext + 1, static_cast<int>(r) + 3, ext + 1}, c.scale);
    drawBrain(b, rng, vec3(0.0f), r, m, groove);
    return b.build();
}

VoxelModel pillarCoral(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.pick("colors", {"coral_elkhorn", "coral_yellow", "coral_staghorn", "coral_lime"}),
                     skin = c.pick("skins", {"coral_white_tip", "coral_cyan", "coral_pink"});
    const float spread = c.lenRange("radius", 2.0f, 5.0f), h = c.lenRange("height", 10.0f, 24.0f);
    const int ext = static_cast<int>(spread) + 4;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, static_cast<int>(h) + 3, ext + 1}, c.scale);
    drawPillars(b, rng, vec3(0.0f), spread, h, m, skin);
    return b.build();
}

VoxelModel seaFan(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.pick("colors", PAL_FAN);
    const float h = c.lenRange("height", 10.0f, 22.0f);
    const int ext = static_cast<int>(h) + 2;
    ModelBuilder b({-ext, -1, -3}, {ext + 1, ext + 5, 4}, c.scale);
    drawFan(b, rng, vec3(0.0f), h, vec3(1, 0, 0), m);
    return b.build();
}

VoxelModel seaWhips(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.pick("colors", PAL_WHIP);
    const float h = c.lenRange("height", 8.0f, 18.0f);
    const int ext = static_cast<int>(h * 0.5f) + 4;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, static_cast<int>(h) + 3, ext + 1}, c.scale);
    drawWhips(b, rng, vec3(0.0f), h, m);
    return b.build();
}

VoxelModel softCoral(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.pick("colors", PAL_SOFT), stalk = c.mat("stalk", "coral_soft_stalk");
    const float spread = c.lenRange("radius", 3.0f, 7.0f), h = c.lenRange("height", 4.0f, 10.0f);
    const int ext = static_cast<int>(spread) + 6;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, static_cast<int>(h) + 7, ext + 1}, c.scale);
    drawSoft(b, rng, vec3(0.0f), spread, h, m, stalk);
    return b.build();
}

VoxelModel anemones(Ctx& c) {
    Rng& rng = c.rng;
    const float spread = c.lenRange("radius", 2.0f, 6.0f);
    const int ext = static_cast<int>(spread) + 5;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, 6, ext + 1}, c.scale);
    const MaterialId column = c.mat("column", "anemone_column");
    for (int i = rng.rangeInt(1, 4); i > 0; --i) {
        const vec3 p(rng.range(-spread, spread), 0.0f, rng.range(-spread, spread));
        drawAnemone(b, p, rng.range(1.5f, 3.5f), c.pick("colors", PAL_ANEMONE), column);
    }
    return b.build();
}

VoxelModel tubeSponges(Ctx& c) {
    Rng& rng = c.rng;
    const bool barrel = c.num("barrel", 0.0f) > 0.0f;
    const MaterialId m = barrel ? c.pick("colors", {"sponge_barrel", "sponge_barrel", "coral_red", "sponge_orange"}) : c.pick("colors", PAL_SPONGE);
    const float spread = barrel ? 0.0f : c.lenRange("radius", 2.0f, 5.0f);
    const float hMax = barrel ? c.lenRange("height", 8.0f, 16.0f) : c.lenRange("height", 6.0f, 18.0f);
    const float rMax = barrel ? c.lenRange("width", 6.0f, 10.0f) : 3.0f;
    const int ext = static_cast<int>(spread + rMax) + 3;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, static_cast<int>(hMax) + 3, ext + 1}, c.scale);
    drawTubes(b, rng, vec3(0.0f), spread, hMax, barrel, rMax, m);
    return b.build();
}

// Massive coral as a lumpy mound.
VoxelModel massiveCoral(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.pick("colors", {"coral_boulder", "coral_boulder", "coral_green", "coral_purple", "coral_brain"}),
                     alt = c.pick("alts", {"coral_boulder_alt", "coral_lime", "coral_magenta"});
    const float r = c.lenRange("radius", 7.0f, 18.0f), h = r * rng.range(0.6f, 1.0f);
    const int ext = static_cast<int>(r * 1.4f) + 3;
    ModelBuilder b({-ext, -2, -ext}, {ext + 1, static_cast<int>(h * 1.3f) + 4, ext + 1}, c.scale);
    drawMassive(b, rng, vec3(0.0f), r, h, m, alt);
    return b.build();
}

// Coral head (Korallenstock, "uw_coral_mound") and big knoll ("bommie": 1): a rock core crowned with many colonies
// of different growth forms and colours, the richest pieces of a reef.
VoxelModel coralMound(Ctx& c) {
    Rng& rng = c.rng;
    const bool bommie = c.num("bommie", 0.0f) > 0.0f;
    const float r = bommie ? c.lenRange("radius", 18.0f, 35.0f) : c.lenRange("radius", 10.0f, 18.0f);
    const vec2 ratio = c.params.contains("heightRatio") ? vec2(c.params["heightRatio"][0].get<float>(), c.params["heightRatio"][1].get<float>())
                                                       : (bommie ? vec2(1.0f, 1.5f) : vec2(0.45f, 0.8f));
    const float h = r * rng.range(ratio.x, ratio.y);
    const int ext = static_cast<int>(r * 1.5f) + 22;
    ModelBuilder b({-ext, -2, -ext}, {ext + 1, static_cast<int>(h * 1.5f) + 28, ext + 1}, c.scale);
    const MaterialId rock = c.mat("rock", "reef_rock");
    const MaterialId crust = c.pick("encrust", {"coral_boulder_alt", "coral_magenta", "sponge_purple", "coral_lime", "coral_pink"});
    // Core: overlapping lumps, crust colour speckled in.
    for (int i = bommie ? rng.rangeInt(5, 9) : rng.rangeInt(2, 4); i > 0; --i) {
        const float a = rng.range(0.0f, 2.0f * PI), rr = i > 1 ? rng.range(0.2f, 0.6f) * r : 0.0f;
        const vec3 ctr(std::cos(a) * rr, 0.0f, std::sin(a) * rr);
        const vec3 rad = vec3(rng.range(0.55f, 0.85f), i > 1 ? rng.range(0.5f, 0.9f) : 1.0f, rng.range(0.55f, 0.85f)) * vec3(r, h, r);
        b.blob(ctr, rad, rock, 0.25f, 0.2f, rng.next(), false, 0.0f, crust, 0.25f, -0.05f);
    }
    colonize(b, c, rng, r, static_cast<int>(h * 1.5f) + 2, bommie ? rng.rangeInt(28, 45) : rng.rangeInt(10, 18), bommie ? 1.0f : 0.8f);
    return b.build();
}

// Rock core of reef limestone with a speckled crust colour: overlapping lumps within an ellipsoid.
void reefCore(ModelBuilder& b, const Ctx& c, Rng& rng, vec3 ctr, vec3 rad, int lumps) {
    const MaterialId rock = c.mat("rock", "reef_rock");
    const MaterialId crust = c.pick("encrust", {"coral_boulder_alt", "coral_magenta", "sponge_purple", "coral_lime", "coral_pink"});
    for (int i = lumps; i > 0; --i) {
        const vec3 o = i > 1 ? vec3(rng.range(-0.4f, 0.4f) * rad.x, 0.0f, rng.range(-0.4f, 0.4f) * rad.z) : vec3(0.0f);
        const vec3 rr = rad * vec3(rng.range(0.6f, 0.9f), i > 1 ? rng.range(0.6f, 0.95f) : 1.0f, rng.range(0.6f, 0.9f));
        b.blob(ctr + o, rr, rock, 0.25f, 0.2f, rng.next(), false, 0.0f, crust, 0.25f, -0.05f);
    }
}

// Reef arch (Riffbogen): two reef pillars joined by a thick span, a swim-through beneath; colonies on top, sponges and
// soft corals hanging from the underside.
VoxelModel reefArch(Ctx& c) {
    Rng& rng = c.rng;
    const float span = c.lenRange("span", 25.0f, 50.0f), height = c.lenRange("height", 18.0f, 32.0f), thick = c.lenRange("thickness", 7.0f, 11.0f);
    const int ext = static_cast<int>(span * 0.5f + thick * 1.5f) + 22;
    ModelBuilder b({-ext, -2, -ext}, {ext + 1, static_cast<int>(height + thick) + 30, ext + 1}, c.scale);
    const MaterialId rock = c.mat("rock", "reef_rock");
    const MaterialId crust = c.pick("encrust", {"coral_boulder_alt", "coral_magenta", "sponge_purple", "coral_lime", "coral_pink"});
    // The arch: a half ring in the x-y plane (radius to the middle of the band), squashed to the height, its foot
    // widened into pillars.
    const float R = span * 0.5f + thick * 0.5f;
    const u64 seed = rng.next();
    b.field(vec3(-R - thick - 3, -1.0f, -thick - 3), vec3(R + thick + 3, height + thick + 2, thick + 3), [&](vec3 q) -> MaterialId {
        const float yy = q.y * R / height;                         // circle in squashed space
        const float d = std::abs(std::sqrt(q.x * q.x + yy * yy) - R);
        const float foot = 1.0f + 0.8f * std::max(0.0f, 1.0f - q.y / (height * 0.4f)); // pillars widen at the foot
        const float n = 1.2f * (hashToFloat(hash3(static_cast<i64>(q.x * 0.4f), static_cast<i64>(q.y * 0.4f), static_cast<i64>(q.z * 0.4f), seed)) - 0.5f);
        const float w = thick * 0.5f * foot + n;
        if (d > w || std::abs(q.z) > w * 1.1f || q.y < -0.5f) return AIR;
        return hashToFloat(hash3(static_cast<i64>(q.x), static_cast<i64>(q.y), static_cast<i64>(q.z), seed ^ 0xC2)) < 0.25f ? crust : rock;
    });
    for (const float sx : {-1.0f, 1.0f}) reefCore(b, c, rng, vec3(sx * R, 0.0f, 0.0f), vec3(thick * 1.1f, height * 0.35f, thick * 1.1f), 3);
    colonize(b, c, rng, R + thick, static_cast<int>(height + thick) + 4, rng.rangeInt(18, 30), 0.8f);
    underside(b, c, rng, vec3(-R, 1.0f, -thick), vec3(R, height + thick, thick), rng.rangeInt(14, 24));
    return b.build();
}

// Reef overhang (Überhang): a knoll whose upper part juts out over a hollow on one side (+x), a dim niche beneath.
VoxelModel reefOverhang(Ctx& c) {
    Rng& rng = c.rng;
    const float r = c.lenRange("radius", 14.0f, 24.0f), h = c.lenRange("height", 16.0f, 28.0f), reach = c.lenRange("reach", 10.0f, 18.0f);
    const int ext = static_cast<int>(r + reach) + 24;
    ModelBuilder b({-ext, -2, -ext}, {ext + 1, static_cast<int>(h * 1.4f) + 30, ext + 1}, c.scale);
    reefCore(b, c, rng, vec3(0.0f), vec3(r, h, r), rng.rangeInt(3, 5));
    // The ledge: a flattened lump at the top, pushed out over the hollow.
    reefCore(b, c, rng, vec3(reach * 0.7f, h * 0.75f, 0.0f), vec3(r * 0.9f + reach * 0.5f, h * 0.28f, r * 0.85f), 3);
    // Carve the niche under the ledge.
    const float nh = h * 0.6f;
    b.edit(vec3(0.0f, -1.0f, -r), vec3(r + reach + 4, nh + 2, r), [&](vec3 q, MaterialId m) -> MaterialId {
        const float d = glm::length(vec3((q.x - r * 0.95f) / (reach * 0.9f + 3.0f), q.y / nh, q.z / (r * 0.7f)));
        return d < 1.0f && q.y > 0.0f ? AIR : m;
    });
    colonize(b, c, rng, r + reach, static_cast<int>(h * 1.4f) + 2, rng.rangeInt(16, 28), 0.9f);
    underside(b, c, rng, vec3(r * 0.3f, 1.0f, -r * 0.6f), vec3(r + reach, nh + 2, r * 0.6f), rng.rangeInt(10, 18));
    return b.build();
}

// Reef grotto (Riffgrotte): a big coral knoll with a small cave running through it (two openings), the walls inside
// encrusted with sponges, soft corals and anemones.
VoxelModel reefGrotto(Ctx& c) {
    Rng& rng = c.rng;
    const float r = c.lenRange("radius", 22.0f, 34.0f), h = r * rng.range(0.9f, 1.25f), cave = c.lenRange("caveRadius", 8.0f, 12.0f);
    const int ext = static_cast<int>(r * 1.4f) + 24;
    ModelBuilder b({-ext, -2, -ext}, {ext + 1, static_cast<int>(h * 1.5f) + 30, ext + 1}, c.scale);
    reefCore(b, c, rng, vec3(0.0f), vec3(r, h, r), rng.rangeInt(5, 8));
    // Tunnel: a bent tube from one side to the other along x, a chamber in the middle, floor at the bed.
    const float bend = rng.range(-0.3f, 0.3f) * r, cy = cave * 0.85f;
    b.edit(vec3(-r * 1.6f, -1.0f, -r * 1.6f), vec3(r * 1.6f, cy + cave * 1.6f, r * 1.6f), [&](vec3 q, MaterialId m) -> MaterialId {
        if (m == AIR || q.y < 0.5f) return m;
        const float t = q.x / (r * 1.4f);
        const float zc = bend * (1.0f - t * t);                     // the tube bends sideways
        const float rad = cave * (1.0f + 0.45f * std::exp(-t * t * 8.0f)); // wider in the middle: the chamber
        const float d = glm::length(vec2((q.z - zc) / rad, (q.y - cy) / (rad * 0.85f)));
        return d < 1.0f ? AIR : m;
    });
    // Skylight: sometimes a small hole in the roof lets a shaft of light in.
    if (rng.chance(0.5f)) {
        const float sx = rng.range(-0.3f, 0.3f) * r;
        b.edit(vec3(sx - 4, cy, -4.0f + bend), vec3(sx + 4, h * 1.6f, 4.0f + bend), [&](vec3 q, MaterialId m) -> MaterialId {
            return glm::length(vec2(q.x - sx, q.z - bend)) < 2.2f ? AIR : m;
        });
    }
    colonize(b, c, rng, r, static_cast<int>(h * 1.5f) + 2, rng.rangeInt(26, 40), 1.0f);
    underside(b, c, rng, vec3(-r * 1.2f, 1.0f, -cave * 1.5f + bend), vec3(r * 1.2f, cy + cave * 1.6f, cave * 1.5f + bend), rng.rangeInt(25, 40));
    // Floor of the cave: sand with a few anemones.
    for (int i = rng.rangeInt(2, 5); i > 0; --i)
        drawAnemone(b, vec3(rng.range(-r, r) * 0.8f, 0.0f, bend + rng.range(-cave, cave) * 0.5f), rng.range(1.2f, 2.2f), c.pick("anemone", PAL_ANEMONE), c.mat("column", "anemone_column"));
    return b.build();
}

// Sunken portal shrine (D-U9, portal shrines D-P5): a ruined gate of ashlar blocks on a stepped platform, 1–3 sockets on
// the front step (-z, the side travellers step out to), runes and a faintly glowing ring inside the arch. Overgrown by
// its water: kelp, wrack crust and anemones ("warm": 0) or corals, sponges and fans ("warm": 1).
VoxelModel portalShrine(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId stone = c.mat("stone", "stone_ruin"), dark = c.mat("stoneAlt", "stone_ruin_dark"), rune = c.mat("rune", "portal_rune"),
                     ring = c.mat("ring", "portal_glow"), socket = c.mat("socket", "stone_ruin_dark");
    const bool warm = c.num("warm", 0.0f) > 0.0f;
    const int sockets = std::clamp(static_cast<int>(c.num("sockets", 2.0f)), 1, 3);
    ModelBuilder b({-56, -22, -56}, {57, 75, 57}, c.scale);
    const u64 seed = rng.next();
    auto block = [&](ivec3 p) { // ashlar pattern: blocks of 4 x 3 x 4 with darker joints
        const bool joint = (p.y % 3 == 0) || ((p.x + (p.y / 3) * 2) % 4 == 0);
        return joint ? dark : stone;
    };
    // Platform with a foundation reaching into the bed; broken edges.
    for (int z = -26; z <= 26; ++z)
        for (int x = -30; x <= 30; ++x) {
            const bool edge = std::abs(x) > 27 || std::abs(z) > 23;
            if (edge && hashToFloat(hash2(x, z, seed)) < 0.3f) continue;
            for (int y = -20; y < 3; ++y) b.set({x, y, z}, block({x + 64, y + 30, z + 64}));
        }
    // Front step with the sockets.
    for (int z = -32; z < -26; ++z)
        for (int x = -20; x <= 20; ++x)
            for (int y = -20; y < 1; ++y) b.set({x, y, z}, block({x + 64, y + 30, z + 64}));
    for (int i = 0; i < sockets; ++i) {
        const int sx = static_cast<int>(std::lround((static_cast<float>(i) - (sockets - 1) * 0.5f) * 10.0f));
        for (int y = 1; y < 5; ++y)
            for (int z = -31; z <= -28; ++z)
                for (int x = sx - 2; x <= sx + 2; ++x) b.set({x, y, z}, y == 4 && std::abs(x - sx) <= 1 && z >= -30 && z <= -29 ? socket : stone);
        b.set({sx, 4, -29}, AIR); // the hollow for the stone
        b.set({sx, 4, -30}, rune);
    }
    // Pillars and the arch (plane z in [-4, 4]).
    const float archY = 40.0f, archR = 18.0f, band = 3.6f;
    for (int z = -4; z <= 4; ++z)
        for (int y = 3; y < 64; ++y)
            for (int x = -24; x <= 24; ++x) {
                const bool pillar = y < archY && std::abs(std::abs(x) - 18) <= 4;
                const float d = std::sqrt(static_cast<float>(x * x) + (y - archY) * (y - archY));
                const bool arch = y >= archY && std::abs(d - archR) <= band;
                if (!pillar && !arch) continue;
                // Ruin: the arch is broken on one side near its top.
                if (arch && x > 2 && x < 9 && hashToFloat(seed) < 0.5f) continue;
                const bool isRune = (pillar && std::abs(x) == 14 && y % 5 == 2 && z == -4) || (arch && std::abs(d - (archR - band)) < 0.6f && z == -4 && (x + y) % 4 == 0);
                b.set({x, y, z}, isRune ? rune : block({x + 64, y, z + 64}));
            }
    // The glowing ring inside the arch.
    for (float a = 0.0f; a < 2.0f * PI; a += 0.02f) {
        const vec3 q(std::cos(a) * 12.5f, archY - 8.0f + std::sin(a) * 12.5f, 0.0f);
        if (q.y > 3.5f) b.set(fl(q), ring);
    }
    // Fallen blocks around.
    for (int i = rng.rangeInt(3, 7); i > 0; --i) {
        const float a = rng.range(0.0f, 2.0f * PI), r = rng.range(32.0f, 48.0f);
        const ivec3 p(static_cast<int>(std::cos(a) * r), 0, static_cast<int>(std::sin(a) * r));
        b.box(p, p + ivec3(rng.rangeInt(3, 5), rng.rangeInt(2, 3), rng.rangeInt(3, 5)), rng.chance(0.5f) ? stone : dark);
    }
    // Overgrowth.
    if (warm) {
        colonize(b, c, rng, 30.0f, 70, rng.rangeInt(18, 30), 0.8f);
        underside(b, c, rng, vec3(-14.0f, 4.0f, -4.0f), vec3(14.0f, 62.0f, 4.0f), rng.rangeInt(6, 12));
    } else {
        const MaterialId algae = c.mat("coat", "algae_coat"), kelp = c.mat("kelp", "kelp"), anem = c.mat("anemone", "anemone_orange");
        for (int z = -50; z <= 50; ++z) // crust on upper faces
            for (int x = -50; x <= 50; ++x) {
                int y = 70;
                while (y > -20 && b.get({x, y, z}) == AIR) --y;
                if (y <= -20 || b.get({x, y, z}) == ring) continue;
                const float h = hashToFloat(hash2(x, z, seed ^ 0xA1));
                if (h < 0.35f) b.set({x, y, z}, algae);
                else if (h < 0.37f) b.setIfAir({x, y + 1, z}, anem);
                else if (h < 0.39f) line(b, vec3(x, y + 1, z), vec3(x + rng.range(-2.0f, 2.0f), y + rng.range(8.0f, 22.0f), z + rng.range(-2.0f, 2.0f)), kelp);
            }
    }
    return b.build();
}

// Giant clam (Riesenmuschel): two thick valves with a wavy lip, half sunk, the coloured mantle filling the gape; with
// "pearl" a softly glowing pearl (fantasy, a find).
VoxelModel giantClam(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId shell = c.mat("material", "clam_shell");
    const MaterialId mantle = c.pick("mantles", {"clam_mantle", "clam_mantle_alt", "coral_purple", "coral_cyan"});
    const bool pearl = c.num("pearl", 0.0f) > 0.0f;
    const float L = c.lenRange("length", 6.0f, 12.0f) * (pearl ? 1.3f : 1.0f);
    const float W = L * 0.55f, H = L * 0.5f;
    const int ext = static_cast<int>(L) + 2;
    ModelBuilder b({-ext, -2, -ext}, {ext + 1, static_cast<int>(H) + 3, ext + 1}, c.scale);
    const float freq = static_cast<float>(rng.rangeInt(4, 6)) * PI / L;
    b.field(vec3(-L - 1, -1.0f, -W - 1), vec3(L + 1, H + 1, W + 1), [&](vec3 q) -> MaterialId {
        const float e = glm::length(vec3(q.x / L, (q.y + 1.0f) / (H + 1.0f), q.z / W));
        if (e > 1.0f) return AIR;
        const float lip = 0.35f * W * std::sin(q.x * freq);
        const float gape = std::abs(q.z - lip * 0.3f);
        if (q.y > H * 0.55f && gape < 1.0f + 0.8f * (1.0f - std::abs(q.x) / L)) return mantle;
        if (e > 0.82f) return (static_cast<int>(std::floor(q.x * freq / PI * 2.0f)) & 1) && e > 0.93f ? AIR : shell; // ribs
        return e < 0.7f ? mantle : shell;
    });
    if (pearl) b.set({0, static_cast<int>(H * 0.6f), 0}, c.mat("pearlMaterial", "pearl_glow"));
    return b.build();
}

// Sea cucumbers (Seegurken): dark sausages lying on sand.
VoxelModel seaCucumbers(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.mat("material", "sea_cucumber");
    const float spread = c.lenRange("radius", 3.0f, 8.0f);
    const int ext = static_cast<int>(spread) + 4;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, 3, ext + 1}, c.scale);
    for (int i = rng.rangeInt(1, 3); i > 0; --i) {
        const vec3 p(rng.range(-spread, spread), 0.0f, rng.range(-spread, spread));
        const float a = rng.range(0.0f, PI), len = rng.range(2.0f, 3.5f);
        const vec3 d(std::cos(a) * len, 0.0f, std::sin(a) * len);
        line(b, p - d * 0.5f, p + d * 0.5f, m);
        line(b, p - d * 0.4f + vec3(0, 0, 0.6f), p + d * 0.4f + vec3(0, 0, 0.6f), m);
    }
    return b.build();
}

// Dead coral and rubble (abgestorbene Korallen): bleached stumps of branches and broken pieces lying around.
VoxelModel deadCoral(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.mat("material", "coral_dead"), rub = c.mat("rubble", "coral_rubble");
    const float spread = c.lenRange("radius", 3.0f, 7.0f);
    const int ext = static_cast<int>(spread) + 5;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, 9, ext + 1}, c.scale);
    for (int i = rng.rangeInt(1, 3); i > 0; --i) {
        const vec3 p(rng.range(-spread, spread) * 0.5f, 0.0f, rng.range(-spread, spread) * 0.5f);
        branchRec(b, rng, p, glm::normalize(vec3(rng.range(-0.4f, 0.4f), 1.0f, rng.range(-0.4f, 0.4f))), rng.range(1.5f, 2.5f), 1, m, m, 0.0f);
    }
    for (int i = static_cast<int>(spread * 2.0f); i > 0; --i) {
        const vec3 p(rng.range(-spread, spread), 0.0f, rng.range(-spread, spread));
        const float a = rng.range(0.0f, PI);
        line(b, p, p + vec3(std::cos(a), 0.0f, std::sin(a)) * rng.range(1.0f, 2.5f), rng.chance(0.5f) ? m : rub);
    }
    return b.build();
}

using GenFn = VoxelModel (*)(Ctx&);
const std::unordered_map<std::string, GenFn>& registry() {
    static const std::unordered_map<std::string, GenFn> r = {
        {"uw_coral_branching", branchingCoral}, {"uw_coral_elkhorn", elkhornCoral}, {"uw_coral_table", tableCoral},
        {"uw_coral_lettuce", lettuceCoral},     {"uw_coral_brain", brainCoral},     {"uw_coral_pillar", pillarCoral},
        {"uw_coral_massive", massiveCoral},     {"uw_coral_mound", coralMound},     {"uw_sea_fan", seaFan},
        {"uw_sea_whips", seaWhips},             {"uw_soft_coral", softCoral},       {"uw_reef_anemones", anemones},
        {"uw_tube_sponges", tubeSponges},       {"uw_giant_clam", giantClam},       {"uw_sea_cucumbers", seaCucumbers},
        {"uw_dead_coral", deadCoral},           {"uw_reef_arch", reefArch},         {"uw_reef_overhang", reefOverhang},
        {"uw_reef_grotto", reefGrotto},      {"uw_portal_shrine", portalShrine},
    };
    return r;
}

} // namespace

bool generateReef(const std::string& name, Rng& rng, const MaterialRegistry& mats, const nlohmann::json& params,
                  float voxelSize, VoxelModel& out) {
    auto it = registry().find(name);
    if (it == registry().end()) return generateDeep(name, rng, mats, params, voxelSize, out);
    Ctx ctx{rng, mats, params, 0.1f / voxelSize};
    out = it->second(ctx);
    return true;
}

} // namespace vox::generators
