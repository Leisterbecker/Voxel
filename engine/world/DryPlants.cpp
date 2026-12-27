// Plants and stones of badlands, cold deserts and lava (D-G49): cacti, yuccas, saxaul, yareta cushions, silverswords, old
// twisted pines, hornitos, blades of ice. Design units of 0.1 m, see GeneratorKit.hpp.
#include "world/GeneratorKit.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace vox::generators::kit {

namespace {

// Ribbed column with a few arms that leave the stem level and turn upright.
VoxelModel cactusColumn(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId skin = c.mat("skin", "cactus_green"), rib = c.mat("rib", "cactus_rib"), bloom = c.mat("bloom", "flower_white");
    const float height = c.lenRange("height", 26, 62), r0 = c.lenRange("radius", 1.5f, 2.3f), arms = c.num("arms", 0.85f);
    const int ext = static_cast<int>(r0 * 3.0f + 14.0f);
    ModelBuilder b({-ext, -4, -ext}, {ext + 1, static_cast<int>(height) + 6, ext + 1}, c.scale);
    const auto column = [&](vec3 foot, float top, float r) {
        const int ribs = r > 1.4f ? 8 : 5;
        b.field(foot - vec3(r + 1, 2, r + 1), vec3(foot.x + r + 1, top + 1, foot.z + r + 1), [&](vec3 p) -> MaterialId {
            const vec2 d(p.x - foot.x, p.z - foot.z);
            const float t = top - p.y, wide = r * (t < r * 1.2f ? std::sqrt(std::max(0.0f, 1.0f - std::pow(1.0f - t / (r * 1.2f), 2.0f))) : 1.0f);
            const float a = std::atan2(d.y, d.x) * static_cast<float>(ribs), wave = std::cos(a);
            const float q = glm::length(d);
            if (q > wide * (1.0f + 0.1f * wave) || p.y < foot.y - 2) return AIR;
            return wave > 0.35f ? skin : rib;
        });
        if (rng.chance(0.45f))
            for (int i = 0; i < 4; ++i) b.set(ivec3(glm::floor(vec3(foot.x + rng.range(-r, r) * 0.6f, top, foot.z + rng.range(-r, r) * 0.6f))), bloom);
    };
    column(vec3(0), height, r0);
    const float turn = rng.range(0, 2 * PI);
    const int n = height > 34 && rng.chance(arms) ? rng.rangeInt(1, 5) : 0;
    for (int i = 0; i < n; ++i) {
        const float az = turn + i * 2.4f, from = height * rng.range(0.32f, 0.6f), out = r0 + rng.range(3.0f, 6.5f), r = r0 * rng.range(0.6f, 0.8f);
        const vec3 d(std::cos(az), 0, std::sin(az));
        b.capsule(vec3(0, from, 0), d * out + vec3(0, from + 1.5f, 0), r, r, skin);
        column(d * out + vec3(0, from + 1.0f, 0), from + (height - from) * rng.range(0.4f, 1.02f), r);
    }
    return b.build();
}

// Prickly pear: flat pads standing on each other, flowers and fruit on their rims.
VoxelModel cactusPads(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId skin = c.mat("skin", "cactus_pad"), light = c.mat("light", "cactus_pad_light"), bloom = c.mat("bloom", "flower_yellow"), fruit = c.mat("fruit", "berry_red");
    const float height = c.lenRange("height", 4, 10);
    const int ext = static_cast<int>(height * 1.6f) + 6;
    ModelBuilder b({-ext, -2, -ext}, {ext + 1, static_cast<int>(height * 1.6f) + 6, ext + 1}, c.scale);
    struct Pad { vec3 at; float az, r; int depth; };
    std::vector<Pad> todo;
    for (int i = rng.rangeInt(3, 7); i > 0; --i) {
        const float a = rng.range(0, 2 * PI), q = height * 0.55f * std::sqrt(rng.uniform());
        todo.push_back({vec3(std::cos(a) * q, 0, std::sin(a) * q), rng.range(0, PI), rng.range(1.5f, 2.2f), 0});
    }
    for (size_t k = 0; k < todo.size() && k < 60; ++k) {
        const Pad p = todo[k];
        const vec3 u(std::cos(p.az), 0, std::sin(p.az)), w(-u.z, 0, u.x), mid = p.at + vec3(0, p.r * 1.1f, 0);
        const MaterialId m = rng.chance(0.35f) ? light : skin;
        b.field(mid - vec3(p.r + 1), mid + vec3(p.r + 1), [&](vec3 q) -> MaterialId {
            const vec3 d = q - mid;
            const float a = glm::dot(d, u) / p.r, y = d.y / (p.r * 1.15f), t = glm::dot(d, w) / 0.62f;
            return a * a + y * y <= 1.0f && std::abs(t) <= 1.0f ? m : AIR;
        });
        if (mid.y + p.r > height || p.depth > 3) {
            if (rng.chance(0.55f)) b.set(ivec3(glm::floor(mid + vec3(0, p.r * 1.2f + 0.4f, 0))), rng.chance(0.6f) ? bloom : fruit);
            continue;
        }
        for (int s = rng.rangeInt(1, 2); s > 0; --s) {
            const float lean = rng.range(-0.9f, 0.9f);
            todo.push_back({mid + u * std::sin(lean) * p.r * 0.95f + vec3(0, std::cos(lean) * p.r * 0.95f, 0), p.az + rng.range(-0.9f, 0.9f), p.r * rng.range(0.8f, 1.02f), p.depth + 1});
        }
    }
    return b.build();
}

// Barrels: a cluster of ribbed balls, a crown of flowers on top.
VoxelModel cactusBarrel(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId skin = c.mat("skin", "cactus_green"), rib = c.mat("rib", "cactus_spine"), bloom = c.mat("bloom", "flower_yellow");
    const float size = c.lenRange("size", 1.6f, 3.6f);
    const int ext = static_cast<int>(size * 3.4f) + 5;
    ModelBuilder b({-ext, -3, -ext}, {ext + 1, static_cast<int>(size * 2.6f) + 5, ext + 1}, c.scale);
    const int n = rng.rangeInt(1, 5);
    for (int i = 0; i < n; ++i) {
        const float a = rng.range(0, 2 * PI), q = i ? size * rng.range(1.1f, 2.0f) : 0.0f, r = size * (i ? rng.range(0.45f, 0.9f) : 1.0f);
        const vec3 at(std::cos(a) * q, r * 0.75f, std::sin(a) * q);
        b.field(at - vec3(r + 1), at + vec3(r + 1), [&](vec3 p) -> MaterialId {
            const vec3 d = (p - at) / vec3(r, r * 1.12f, r);
            if (glm::dot(d, d) > 1.0f) return AIR;
            return std::cos(std::atan2(d.z, d.x) * 7.0f) > 0.55f ? rib : skin;
        });
        for (int k = 0; k < 6; ++k) {
            const float t = k * 1.047f;
            if (rng.chance(0.7f)) b.set(ivec3(glm::floor(at + vec3(std::cos(t) * r * 0.45f, r * 1.12f, std::sin(t) * r * 0.45f))), bloom);
        }
    }
    return b.build();
}

// Yucca and tree yucca: balls of dagger leaves on nothing, one stem or a forked, shaggy tree.
VoxelModel yucca(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId stem = c.mat("stem", "yucca_stem"), leaf = c.mat("leaf", "yucca_leaf"), dry = c.mat("dry", "yucca_dry"), bloom = c.mat("bloom", "flower_white");
    const float height = c.lenRange("height", 0, 8), len = c.lenRange("leafLength", 4, 6.5f), flower = c.num("flower", 0.4f);
    const int forks = static_cast<int>(c.num("forks", 0));
    const int ext = static_cast<int>(height * 0.75f + len * 1.4f) + 6;
    ModelBuilder b({-ext, -4, -ext}, {ext + 1, static_cast<int>(height * 1.35f + len * 3.4f) + 8, ext + 1}, c.scale);
    const auto head = [&](vec3 at, vec3 up) {
        const int n = 34;
        const float turn = rng.range(0, 2 * PI);
        for (int i = 0; i < n; ++i) { // leaves all around, the lowest dry and hanging
            const float t = (i + 0.5f) / n, y = 1.0f - 1.35f * t, r = std::sqrt(std::max(0.0f, 1.0f - y * y)), a = turn + i * 2.399f;
            vec3 d = glm::normalize(vec3(std::cos(a) * r, y, std::sin(a) * r) + up * 0.35f);
            b.capsule(at, at + d * len * rng.range(0.8f, 1.05f), 0.45f, 0.25f, t > 0.86f ? dry : leaf, true);
        }
    };
    std::vector<std::pair<vec3, vec3>> tips;
    if (height < 3) tips.push_back({vec3(0, 0.8f, 0), vec3(0, 1, 0)});
    else {
        struct Limb { vec3 from, dir; float len, r; int depth; };
        std::vector<Limb> todo{{vec3(0, -3, 0), glm::normalize(vec3(rng.range(-0.12f, 0.12f), 1, rng.range(-0.12f, 0.12f))), height * (forks ? 0.5f : 1.0f) + 3, height > 25 ? 2.3f : 1.3f, 0}};
        for (size_t k = 0; k < todo.size() && k < 40; ++k) {
            const Limb l = todo[k];
            const vec3 to = l.from + l.dir * l.len;
            b.capsule(l.from, to, l.r, l.r * 0.8f, stem);
            for (float t = 0.35f; t < 1.0f; t += 1.4f / std::max(l.len, 1.0f)) // old leaves cling to the stem
                for (int s = 0; s < 3; ++s) {
                    const float a = rng.range(0, 2 * PI);
                    const vec3 at = glm::mix(l.from, to, t);
                    if (l.depth) b.capsule(at, at + vec3(std::cos(a), -1.2f, std::sin(a)) * (l.r * 0.8f + 0.6f), 0.35f, 0.3f, dry, true);
                }
            if (l.depth >= forks) {
                tips.push_back({to, l.dir});
                continue;
            }
            const float turn = rng.range(0, 2 * PI);
            for (int s = rng.rangeInt(2, 3), i = 0; i < s; ++i) {
                const float a = turn + i * 2 * PI / s + rng.range(-0.4f, 0.4f), e = rng.range(0.35f, 0.95f);
                todo.push_back({to, glm::normalize(l.dir * 0.35f + vec3(std::cos(a) * std::cos(e), std::sin(e), std::sin(a) * std::cos(e))), height * rng.range(0.2f, 0.32f), l.r * 0.8f, l.depth + 1});
            }
        }
    }
    for (const auto& [at, up] : tips) {
        head(at, up);
        if (!rng.chance(flower)) continue;
        const float tall = len * rng.range(1.3f, 2.4f); // panicle of bells
        b.capsule(at, at + vec3(0, tall, 0), 0.45f, 0.35f, stem);
        for (int i = 0; i < static_cast<int>(tall * 4.0f); ++i) {
            const float t = rng.range(0.45f, 1.0f), a = rng.range(0, 2 * PI), q = (1.15f - t) * 2.4f;
            b.set(ivec3(glm::floor(at + vec3(std::cos(a) * q, tall * t, std::sin(a) * q))), bloom);
        }
    }
    return b.build();
}

// Saxaul: a thick, twisted, pale trunk that forks at once; no leaves, only a haze of thin green shoots.
VoxelModel saxaul(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "saxaul_bark"), dark = c.mat("dark", "saxaul_bark_dark"), shoot = c.mat("shoot", "saxaul_shoots"), shootAlt = c.mat("shootAlt", "saxaul_shoots_dark");
    const float height = c.lenRange("height", 14, 36), density = c.num("shoots", 1.0f);
    const int ext = static_cast<int>(height * 0.85f) + 8;
    ModelBuilder b({-ext, -5, -ext}, {ext + 1, static_cast<int>(height * 1.2f) + 8, ext + 1}, c.scale);
    struct Limb { vec3 at, dir; float len, r; int depth; };
    std::vector<Limb> todo;
    const int stems = rng.rangeInt(1, 3);
    const float turn = rng.range(0, 2 * PI);
    for (int i = 0; i < stems; ++i) {
        const float a = turn + i * 2 * PI / stems, lean = rng.range(0.25f, 0.8f);
        todo.push_back({vec3(0, -3, 0), glm::normalize(vec3(std::cos(a) * lean, 1, std::sin(a) * lean)), height * rng.range(0.4f, 0.55f), height * rng.range(0.045f, 0.075f), 0});
    }
    for (size_t k = 0; k < todo.size() && k < 90; ++k) {
        Limb l = todo[k];
        const int n = std::max(3, static_cast<int>(l.len / 2.0f));
        for (int i = 0; i < n; ++i) {
            const vec3 next = l.at + l.dir * (l.len / n);
            b.capsule(l.at, next, l.r, l.r * 0.9f, rng.chance(0.25f) ? dark : bark, l.depth > 0);
            l.at = next, l.r *= 0.93f;
            l.dir = glm::normalize(l.dir + vec3(rng.range(-0.55f, 0.55f), rng.range(-0.25f, 0.35f), rng.range(-0.55f, 0.55f)));
        }
        if (l.depth < 3)
            for (int i = rng.rangeInt(2, 3); i > 0; --i) {
                const float a = rng.range(0, 2 * PI);
                todo.push_back({l.at, glm::normalize(l.dir * 0.7f + vec3(std::cos(a) * 0.8f, 0.35f, std::sin(a) * 0.8f)), l.len * rng.range(0.5f, 0.75f), std::max(l.r * 0.75f, 0.35f), l.depth + 1});
            }
        if (l.depth >= 2)
            for (int i = static_cast<int>(density * 13.0f); i > 0; --i) { // shoots arch up and out, their tips hang
                const float a = rng.range(0, 2 * PI), out = rng.range(1.5f, 4.0f);
                const vec3 mid = l.at + vec3(std::cos(a) * out * 0.6f, rng.range(0.8f, 3.0f), std::sin(a) * out * 0.6f);
                b.capsule(l.at, mid, 0.3f, 0.3f, rng.chance(0.6f) ? shoot : shootAlt, true);
                b.capsule(mid, mid + vec3(std::cos(a) * out * 0.6f, -rng.range(0.2f, 1.6f), std::sin(a) * out * 0.6f), 0.3f, 0.25f, rng.chance(0.6f) ? shoot : shootAlt, true);
            }
    }
    return b.build();
}

// Yareta: hard, bright green cushions grown together to a mound, thousands of years old; bare patches where it has died.
VoxelModel yareta(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId green = c.mat("green", "yareta"), light = c.mat("light", "yareta_light"), dead = c.mat("dead", "yareta_dead");
    const float size = c.lenRange("size", 3, 13);
    const int ext = static_cast<int>(size * 1.7f) + 4;
    ModelBuilder b({-ext, -4, -ext}, {ext + 1, static_cast<int>(size * 0.95f) + 5, ext + 1}, c.scale);
    std::vector<vec4> balls;
    for (int i = 3 + static_cast<int>(size * 0.9f); i > 0; --i) {
        const float a = rng.range(0, 2 * PI), q = size * std::sqrt(rng.uniform()), r = size * rng.range(0.3f, 0.5f) * (1.15f - 0.55f * q / size);
        balls.push_back(vec4(std::cos(a) * q, r * 0.25f, std::sin(a) * q * 0.8f, r));
    }
    const u64 seed = rng.next();
    b.field(vec3(-ext, -3, -ext), vec3(ext, size, ext), [&](vec3 p) -> MaterialId {
        float in = 1e9f;
        for (const vec4& q : balls) in = std::min(in, glm::length((p - vec3(q)) / vec3(1, 0.85f, 1)) - q.w);
        if (in > 0.0f) return AIR;
        const float n = valueNoise3(p * 0.28f, seed);
        if (n > 0.62f) return dead;
        return valueNoise3(p * 0.9f, seed + 1) > 0.25f ? light : green;
    });
    return b.build();
}

// Silversword: a ball of silver leaves; once in its life it sends up a tower of dark red flowers.
VoxelModel silversword(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId leaf = c.mat("leaf", "silver_leaf"), leafAlt = c.mat("leafAlt", "silver_leaf_dark"), bloom = c.mat("bloom", "silversword_bloom"), stem = c.mat("stem", "silver_leaf_dark");
    const float r = c.lenRange("radius", 2.0f, 3.6f);
    const bool flowers = rng.chance(c.num("flower", 0.35f));
    const float tall = flowers ? r * rng.range(4.0f, 6.5f) : 0.0f;
    const int ext = static_cast<int>(r * 1.4f) + 4;
    ModelBuilder b({-ext, -2, -ext}, {ext + 1, static_cast<int>(std::max(tall * 1.1f, r * 2.0f)) + 6, ext + 1}, c.scale);
    for (int i = 0; i < 70; ++i) {
        const float t = (i + 0.5f) / 70.0f, y = 1.0f - 1.05f * t, q = std::sqrt(std::max(0.0f, 1.0f - y * y)), a = i * 2.399f;
        b.capsule(vec3(0, r * 0.35f, 0), vec3(std::cos(a) * q, y + 0.3f, std::sin(a) * q) * r, 0.4f, 0.28f, i % 4 ? leaf : leafAlt, true);
    }
    if (flowers) {
        b.capsule(vec3(0), vec3(0, tall, 0), 0.7f, 0.4f, stem);
        for (int i = 0; i < static_cast<int>(tall * 9.0f); ++i) {
            const float t = rng.range(0.14f, 1.0f), a = rng.range(0, 2 * PI), q = r * 0.62f * std::sqrt(std::max(1.0f - t, 0.0f)) + 0.6f;
            b.set(ivec3(glm::floor(vec3(std::cos(a) * q, tall * t, std::sin(a) * q))), rng.chance(0.7f) ? bloom : leaf);
        }
    }
    return b.build();
}

// Bristlecone: a very old, twisted trunk, half of it bare silver wood, short brushes of needles on the living side.
VoxelModel bristlecone(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId wood = c.mat("wood", "bristlecone_wood"), bark = c.mat("bark", "bristlecone_bark");
    const LeafTones tones = leafTones(c, "pine_needles", "pine_needles_dark", "pine_needles_light");
    const float height = c.lenRange("height", 30, 80), r0 = c.lenRange("trunkRadius", 3.0f, 6.5f);
    const int ext = extentFor(height * 0.6f);
    ModelBuilder b({-ext, -9, -ext}, {ext, static_cast<int>(height * 1.15f) + 8, ext}, c.scale);
    const float twist = rng.range(0.05f, 0.09f) * (rng.chance(0.5f) ? 1 : -1), alive = rng.range(0, 2 * PI);
    const u64 seed = rng.next();
    std::vector<vec3> path = trunkPath(rng, height * 0.62f, height * 0.13f, 7);
    b.field(vec3(-ext, -8, -ext), vec3(ext, height * 0.62f, ext), [&](vec3 p) -> MaterialId { // the bole: a wrung bundle of strands
        const float t = std::clamp(p.y / (height * 0.62f), 0.0f, 1.0f);
        const vec3 mid = p.y < 0 ? path[0] : pathPoint(path, t);
        const vec2 d(p.x - mid.x, p.z - mid.z);
        const float a = std::atan2(d.y, d.x) + twist * p.y, q = glm::length(d);
        const float strands = 0.16f * std::sin(a * 5.0f) + 0.09f * std::sin(a * 11.0f + 1.0f);
        const float r = r0 * (1.0f - 0.72f * t) * (1.0f + strands + 0.12f * valueNoise3(p * 0.3f, seed)) * (1.0f + 0.7f * std::exp(-std::max(p.y, 0.0f) / 3.5f));
        if (q > r) return AIR;
        return std::cos(a - alive) > 0.35f ? bark : wood;
    });
    const int limbs = rng.rangeInt(7, 12);
    for (int i = 0; i < limbs; ++i) {
        const float t = rng.range(0.3f, 1.0f), az = alive + i * 2.4f + rng.range(-0.4f, 0.4f), len = height * rng.range(0.2f, 0.42f) * (1.15f - 0.4f * t);
        const vec3 from = pathPoint(path, t), to = from + vec3(std::cos(az) * len, len * rng.range(0.15f, 0.8f), std::sin(az) * len);
        const std::vector<vec3> pts = limb(rng, from, to, 0.32f);
        const bool dead = rng.chance(0.42f);
        drawLimb(b, pts, r0 * 0.32f, 0.5f, dead ? wood : bark);
        if (dead) {
            for (int s = 0; s < 3; ++s) {
                const vec3 at = pathPoint(pts, rng.range(0.4f, 0.95f));
                b.capsule(at, at + vec3(rng.range(-4, 4), rng.range(0.5f, 4), rng.range(-4, 4)), 0.45f, 0.3f, wood);
            }
            continue;
        }
        for (int s = 0; s < 9; ++s) {
            const vec3 at = pathPoint(pts, rng.range(0.35f, 1.0f)), d = vec3(rng.range(-1.0f, 1.0f), rng.range(0.1f, 0.9f), rng.range(-1.0f, 1.0f)) * 3.6f;
            b.capsule(at, at + d, 0.45f, 0.4f, bark);
            b.blob(at + d, vec3(2.3f, 1.8f, 2.3f), tones.pick(rng, 0.3f + 0.6f * t), 0.35f, 0.5f, rng.next(), true, 0.25f);
        }
    }
    return b.build();
}

// Hornito: a small chimney of spatter over a lava tube, slag in lumps on top of each other, a dark throat.
VoxelModel hornito(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId slag = c.mat("slag", "lava_black"), red = c.mat("red", "cinder_red"), rust = c.mat("rust", "cinder_dark");
    const float height = c.lenRange("height", 12, 46), r0 = height * rng.range(0.24f, 0.42f);
    const int ext = static_cast<int>(r0 * 1.9f) + 6;
    ModelBuilder b({-ext, -6, -ext}, {ext + 1, static_cast<int>(height * 1.1f) + 6, ext + 1}, c.scale);
    const u64 seed = rng.next();
    const float lean = rng.range(-0.12f, 0.12f);
    b.field(vec3(-ext, -5, -ext), vec3(ext, height * 1.1f, ext), [&](vec3 p) -> MaterialId {
        const float t = std::max(p.y, 0.0f) / height;
        const float lump = valueNoise3(p * vec3(0.3f, 0.36f, 0.3f), seed), fine = valueNoise3(p * 0.7f, seed + 1);
        if (t > 1.0f + 0.1f * lump) return AIR;
        const vec2 d(p.x - lean * p.y, p.z);
        const float q = glm::length(d), r = r0 * (0.34f + 0.66f * std::pow(1.0f - std::min(t, 1.0f), 1.3f)) * (1.0f + 0.3f * lump + 0.12f * fine);
        if (q > r) return AIR;
        if (t > 0.45f && q < r0 * 0.2f * (1.0f + 0.3f * fine)) return AIR; // throat
        if (q < r0 * 0.34f && t > 0.4f) return red;
        return lump > 0.42f ? rust : fine > 0.55f ? red : slag;
    });
    return b.build();
}

// Penitentes: blades of hard snow, all leaning towards the noon sun.
VoxelModel iceBlades(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId snow = c.mat("snow", "snow"), ice = c.mat("ice", "glacier_ice");
    const float reach = c.lenRange("radius", 6, 13), height = c.lenRange("height", 5, 16);
    const int ext = static_cast<int>(reach * 1.3f) + 6;
    ModelBuilder b({-ext, -4, -ext}, {ext + 1, static_cast<int>(height * 1.2f) + 5, ext + 1}, c.scale);
    for (int i = static_cast<int>(reach * reach * 0.42f); i > 0; --i) {
        const float a = rng.range(0, 2 * PI), q = reach * std::sqrt(rng.uniform());
        const vec3 at(std::cos(a) * q, -2, std::sin(a) * q);
        const float h = height * rng.range(0.4f, 1.0f) * (1.15f - 0.6f * q / reach), wide = rng.range(1.2f, 2.6f);
        b.field(at - vec3(wide + 1, 0, 2), at + vec3(wide + 1, h + 3, h * 0.3f + 2), [&](vec3 p) -> MaterialId {
            const float t = (p.y - at.y) / (h + 2);
            if (t < 0 || t > 1) return AIR;
            const float x = std::abs(p.x - at.x) / (wide * (1 - t * t)), z = std::abs(p.z - at.z - t * h * 0.25f) / (0.95f * (1.05f - t));
            return x < 1 && z < 1 ? (t < 0.3f ? ice : snow) : AIR;
        });
    }
    return b.build();
}

// A boulder on a stalk of softer rock, or a stack of them.
VoxelModel balancedRock(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId stone = c.mat("stone", "stone"), dark = c.mat("dark", "stone_dark"), light = c.mat("light", "stone_light");
    const float height = c.lenRange("height", 16, 44), cap = height * rng.range(0.26f, 0.42f);
    const int ext = static_cast<int>(cap * 1.7f) + 6;
    ModelBuilder b({-ext, -7, -ext}, {ext + 1, static_cast<int>(height * 1.15f) + 6, ext + 1}, c.scale);
    const u64 seed = rng.next();
    const float neck = height - cap * 1.05f, thin = cap * rng.range(0.25f, 0.4f), a = rng.range(0, PI), stretch = rng.range(1.0f, 1.45f);
    const vec3 at(rng.range(-1.5f, 1.5f), height - cap * 0.55f, rng.range(-1.5f, 1.5f));
    b.field(vec3(-ext, -6, -ext), vec3(ext, height * 1.15f, ext), [&](vec3 p) -> MaterialId {
        const float n = valueNoise3(p * vec3(0.2f, 0.3f, 0.2f), seed), band = valueNoise3(vec3(3.3f, p.y * 0.55f + 0.4f * n, 1.7f), seed + 1);
        const MaterialId bed = band > 0.3f ? light : band < -0.3f ? dark : stone;
        const vec3 d = p - at;
        const float u = (d.x * std::cos(a) + d.z * std::sin(a)) / stretch, v = d.z * std::cos(a) - d.x * std::sin(a);
        if (std::pow(std::abs(u) / cap, 2.6f) + std::pow(std::abs(v) / cap, 2.6f) + std::pow(std::abs(d.y) / (cap * 0.62f), 2.6f) < 1.0f + 0.35f * n) return n > 0.4f ? light : stone;
        const float t = std::max(p.y, 0.0f) / neck;
        if (t > 1.05f) return AIR;
        const float r = thin * (1.0f + 1.7f * std::pow(1.0f - std::min(t, 1.0f), 2.2f)) * (1.0f + 0.16f * n + 0.14f * band);
        return glm::length(vec2(p.x - at.x * t, p.z - at.z * t)) < r ? bed : AIR;
    });
    return b.build();
}

// Tumbleweed: an open ball of dry twigs.
VoxelModel tumbleweed(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId twig = c.mat("twig", "tumbleweed"), dark = c.mat("dark", "deadwood");
    const float r = c.lenRange("radius", 2.0f, 4.2f);
    const int ext = static_cast<int>(r) + 4;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, static_cast<int>(r * 2.0f) + 4, ext + 1}, c.scale);
    for (int i = 0; i < 34; ++i) {
        const float a = rng.range(0, 2 * PI), e = rng.range(-1.2f, 1.4f);
        const vec3 d(std::cos(a) * std::cos(e), std::sin(e), std::sin(a) * std::cos(e)), side(-d.z, rng.range(-0.4f, 0.4f), d.x);
        vec3 p = vec3(0, r * 0.9f, 0);
        for (int k = 1; k <= 4; ++k) {
            const float t = k / 4.0f;
            const vec3 q = vec3(0, r * 0.95f, 0) + (d * std::sin(t * 1.5f) + side * 0.45f * t * t) * r;
            b.capsule(p, q, 0.28f, 0.28f, rng.chance(0.75f) ? twig : dark, true);
            p = q;
        }
    }
    return b.build();
}

} // namespace

GenFn dryPlantGenerator(const std::string& name) {
    static const std::unordered_map<std::string, GenFn> r = {{"cactus_column", cactusColumn}, {"cactus_pads", cactusPads}, {"cactus_barrel", cactusBarrel}, {"yucca", yucca},
        {"saxaul", saxaul}, {"yareta", yareta}, {"silversword", silversword}, {"bristlecone", bristlecone}, {"hornito", hornito}, {"ice_blades", iceBlades},
        {"balanced_rock", balancedRock}, {"tumbleweed", tumbleweed}};
    const auto it = r.find(name);
    return it == r.end() ? nullptr : it->second;
}

} // namespace vox::generators::kit
