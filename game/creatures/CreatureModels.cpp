// Procedural creature models (D-C2). All shapes are written in meters for an adult of the species; the sculptor
// scales them by the individual's size and rasterizes at the species' model voxel size. Each part is drawn
// around its own pivot (joint), so the pose code can rotate it.
#include "CreatureModels.hpp"

#include <functional>

#include "core/Hash.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace game::creatures {

using glm::mat3;
using glm::quat;

namespace {

constexpr float PI = 3.14159265f;

vec3 hexToLinear(const std::string& hex) {
    if (hex.size() != 7 || hex[0] != '#') throw std::runtime_error("creatures.json: Farbe '" + hex + "' ist kein #rrggbb");
    auto ch = [&](int i) {
        const float c = static_cast<float>(std::stoi(hex.substr(1 + 2 * i, 2), nullptr, 16)) / 255.0f;
        return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
    };
    return {ch(0), ch(1), ch(2)};
}

// Picks one color of a list (or the single string) and varies its brightness slightly.
vec3 pickColor(const nlohmann::json& a, const char* key, Rng& rng, float jitter = 0.06f, const char* fallback = "#808080") {
    vec3 c;
    if (!a.contains(key)) c = hexToLinear(fallback);
    else if (a.at(key).is_array()) {
        const auto& arr = a.at(key);
        c = hexToLinear(arr.at(rng.rangeInt(0, static_cast<int>(arr.size()) - 1)).get<std::string>());
    } else c = hexToLinear(a.at(key).get<std::string>());
    return c * (1.0f + rng.range(-jitter, jitter));
}

// Rasterizes primitives (meters, relative to the part pivot) into a ModelBuilder at the model voxel size.
// `s` scales every coordinate (individual size).
class Sculpt {
public:
    Sculpt(float voxel, float s, vec3 loM, vec3 hiM)
        : s_(s), minR_((s < 0.7f ? 0.85f : 0.55f) * voxel / s) /* small (young) animals: else thin legs break up */, b_(ivec3(glm::floor(loM * s * 10.0f)) - 1, ivec3(glm::ceil(hiM * s * 10.0f)) + 1, 0.1f / voxel) {}

    // color(p) gets the point in unscaled meters (part space) and returns a palette index (0 = skip).
    template <class C> void ellipsoid(vec3 c, vec3 r, C&& color, bool onlyAir = true, const mat3& rot = mat3(1.0f)) {
        r = glm::max(r, vec3(minR_)); // thinner than a voxel would vanish
        const float rmax = std::max({r.x, r.y, r.z});
        const mat3 inv = glm::transpose(rot);
        fill(c - vec3(rmax), c + vec3(rmax), [&](vec3 p) -> u16 {
            const vec3 q = inv * (p - c) / r;
            return glm::dot(q, q) <= 1.0f ? color(p) : u16(0);
        }, onlyAir);
    }
    template <class C> void sphere(vec3 c, float r, C&& color, bool onlyAir = true) { ellipsoid(c, vec3(r), color, onlyAir); }
    // Tapered capsule from a (radius ra) to b (radius rb).
    template <class C> void capsule(vec3 a, vec3 b, float ra, float rb, C&& color, bool onlyAir = true) {
        ra = std::max(ra, minR_);
        rb = std::max(rb, minR_);
        const float rm = std::max(ra, rb);
        const vec3 ab = b - a;
        const float len2 = std::max(glm::dot(ab, ab), 1e-12f);
        fill(glm::min(a, b) - vec3(rm), glm::max(a, b) + vec3(rm), [&](vec3 p) -> u16 {
            const float t = std::clamp(glm::dot(p - a, ab) / len2, 0.0f, 1.0f);
            const float r = ra + (rb - ra) * t;
            const vec3 d = p - (a + ab * t);
            return glm::dot(d, d) <= r * r ? color(p) : u16(0);
        }, onlyAir);
    }
    // Generic field over a box (unscaled meters).
    template <class F> void fill(vec3 lo, vec3 hi, F&& f, bool onlyAir = true) {
        b_.field(lo * s_ * 10.0f, hi * s_ * 10.0f, [&](vec3 design) -> MaterialId { return f(design * 0.1f / s_); }, onlyAir);
    }
    VoxelModel build() const { return b_.build(); }

private:
    float s_;
    float minR_; // half a voxel (unscaled meters): thin legs and beaks stay at least one voxel thick
    ModelBuilder b_;
};

auto solid(u16 c) {
    return [c](vec3) { return c; };
}

mat3 rotX(float a) { return mat3(glm::rotate(mat4(1.0f), a, vec3(1, 0, 0))); }
mat3 rotZ(float a) { return mat3(glm::rotate(mat4(1.0f), a, vec3(0, 0, 1))); }
mat3 rotY(float a) { return mat3(glm::rotate(mat4(1.0f), a, vec3(0, 1, 0))); }

// Model under construction: palette + parts; offsets in meters until finish() converts to model voxels.
struct Draft {
    CreatureModel m;
    std::vector<vec3> offsetM;
    int add(const std::string& name, VoxelModel model, int parent, vec3 offsetMeters) {
        m.parts.push_back({name, std::move(model), parent, vec3(0)});
        offsetM.push_back(offsetMeters);
        return static_cast<int>(m.parts.size()) - 1;
    }
};

// Antlers through the year (D-C23): `appearance.antlerStage` 0 hard, 1 growing in velvet, 2 full grown in velvet,
// 3 cast. Velvet colors come from a stream of their own so the rest of the animal stays the same in every stage.
struct AntlerLook {
    u16 beam = 0, base = 0, tip = 0;
    float grow = 1.0f, thick = 1.0f, tipRadius = 0.0f; // length factor, radius factor, rounded tips (m) in velvet
    bool cast = false;
    std::string label;
};
AntlerLook antlerLook(const nlohmann::json& a, Palette& pal, u64 seed, u16 beam, u16 base, u16 tip) {
    AntlerLook l{beam, base, tip};
    const int stage = a.value("antlerStage", 0);
    if (stage == 0) return l;
    Rng vr(hashCombine(seed, 0xBA57));
    if (stage == 3) {
        l.cast = true;
        l.base = pal.add(pickColor(a, "pedicle", vr, 0.04f, "#5a3a2c"), 0.08f); // fresh scab on the pedicles
        l.label = " - Geweih abgeworfen";
        return l;
    }
    const vec3 v = pickColor(a, "velvet", vr, 0.05f, "#6f5e50");
    l.beam = pal.add(v, 0.10f);
    l.base = pal.add(v * 0.85f, 0.08f);
    l.tip = pal.add(glm::mix(v, vec3(0.55f, 0.5f, 0.45f), 0.25f), 0.06f); // lighter, swollen ends
    l.grow = stage == 1 ? 0.55f : 1.0f;
    l.thick = 1.35f;
    l.tipRadius = 0.009f;
    l.label = stage == 1 ? " - Bast, wachsend" : " - Bast";
    return l;
}

// ---------------------------------------------------------------------------------------------------------------
// Roe deer (Capreolus capreolus): red-brown summer to grey-brown coat, white rump patch, black nose with white
// chin, bucks with spike / fork / six-point antlers, fawns spotted with large ears and long legs.
// ---------------------------------------------------------------------------------------------------------------
void buildDeer(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    [[maybe_unused]] const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    [[maybe_unused]] const float headUp = young ? 1.25f : juv ? 1.08f : 1.0f; // young animals: big heads, short tails and wings
    [[maybe_unused]] const float shorter = young ? 0.6f : juv ? 0.88f : 1.0f;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 1.04f : 0.97f);
    const float headK = young ? 1.18f : juv ? 1.06f : (male ? 1.0f : 0.95f); // fawns: big heads
    const float legK = young ? 1.12f : juv ? 1.06f : 1.0f;                   // fawns: long legs
    const float bulk = rng.range(0.93f, 1.08f) * (male ? 1.04f : 1.0f) * (juv ? 0.9f : 1.0f); // body width/depth

    Palette& pal = d.m.palette;
    const vec3 coatC = pickColor(a, "coats", rng);
    const u16 coat = pal.add(coatC, 0.10f);
    const u16 coatDark = pal.add(coatC * 0.72f, 0.10f);
    const u16 coatLight = pal.add(glm::mix(coatC, vec3(0.55f, 0.45f, 0.35f), 0.35f), 0.10f);
    const u16 legC = pal.add(glm::mix(coatC, vec3(0.18f, 0.15f, 0.13f), 0.25f), 0.08f);
    const u16 belly = pal.add(pickColor(a, "belly", rng, 0.04f), 0.06f);
    const u16 rump = pal.add(pickColor(a, "rump", rng, 0.03f), 0.04f);
    const u16 muzzle = pal.add(pickColor(a, "muzzle", rng, 0.03f), 0.04f);
    const u16 nose = pal.add(pickColor(a, "nose", rng, 0.05f), 0.05f);
    const u16 eye = pal.add(pickColor(a, "eye", rng, 0.0f), 0.02f);
    const u16 hoof = pal.add(pickColor(a, "hoof", rng, 0.05f), 0.05f);
    const u16 innerEar = pal.add(pickColor(a, "inner_ear", rng, 0.05f), 0.06f);
    const u16 spots = pal.add(pickColor(a, "spots", rng, 0.02f), 0.03f);
    const u16 hardAntler = pal.add(pickColor(a, "antler", rng, 0.08f), 0.10f);
    const u16 hardBase = pal.add(pickColor(a, "antlerBase", rng, 0.08f), 0.12f);
    const u16 hardTip = pal.add(pickColor(a, "antlerTip", rng, 0.03f), 0.05f);
    // Antler cycle (D-C23): 0 hard, 1 growing in velvet, 2 full grown in velvet, 3 cast (only the pedicles). Velvet colors
    // from their own random stream, so the animal itself stays the same in every stage.
    const AntlerLook al = antlerLook(a, pal, seed, hardAntler, hardBase, hardTip);
    const u16 antler = al.beam, antlerBase = al.base, antlerTip = al.tip;

    const u64 fur = hashCombine(seed, 11);
    auto furColor = [&](vec3 p, float topY, float bellyY) -> u16 {
        const float n = valueNoise3(p * 38.0f, fur);
        if (p.y < bellyY) return n > 0.35f ? coat : belly;
        if (p.y > topY) return n > 0.2f ? coat : coatDark;
        return n > 0.55f ? coatLight : coat;
    };

    // Body (root): pivot at the torso center.
    const float bodyY = 0.58f * legK;
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.25f, -0.3f, -0.5f), vec3(0.25f, 0.3f, 0.5f));
        const u64 spotSeed = hashCombine(seed, 23);
        auto col = [&](vec3 p) -> u16 {
            if (p.z > 0.28f && p.y < 0.13f && p.y > -0.12f && std::abs(p.x) < 0.11f) return rump; // "Spiegel"
            if (young && p.y > 0.02f) {
                // Rows of white spots along the back (fawn coat).
                const float row = std::round((std::abs(p.x) - 0.04f) / 0.035f);
                if (row >= 0 && row <= 2) {
                    const float cz = std::round(p.z / 0.045f + row * 0.5f) - row * 0.5f;
                    const vec2 c(0.04f + row * 0.035f, cz * 0.045f);
                    const vec2 q(std::abs(p.x), p.z);
                    if (glm::length(q - c) < 0.013f && hashToFloat(hash3(static_cast<i64>(row), static_cast<i64>(cz), 0, spotSeed)) > 0.25f)
                        return spots;
                }
            }
            return furColor(p, 0.15f, -0.1f);
        };
        b.ellipsoid(vec3(0, 0.0f, -0.17f), vec3(0.14f * bulk, 0.19f * bulk, 0.25f), col);  // chest
        b.ellipsoid(vec3(0, 0.02f, 0.19f), vec3(0.135f * bulk, 0.18f * bulk, 0.23f), col); // hindquarters
        b.ellipsoid(vec3(0, -0.06f, 0.0f), vec3(0.12f * bulk, 0.15f * bulk, 0.2f), col);   // belly
        b.ellipsoid(vec3(0, 0.03f, 0.01f), vec3(0.13f * bulk, 0.16f * bulk, 0.3f), col);   // back line between the blobs
        b.sphere(vec3(0, 0.1f, 0.41f), 0.03f, solid(rump));                                // tail nub
        d.add("body", b.build(), -1, vec3(0, bodyY, 0));
    }
    // Neck and head: pivot at the neck base, so grazing bends the whole neck down.
    {
        Sculpt h(sp.modelVoxel, s, vec3(-0.2f, -0.15f, -0.5f), vec3(0.2f, 0.65f, 0.25f));
        const float k = headK;
        auto headCol = [&](vec3 p) -> u16 {
            if (p.z < -0.285f * k) return nose;
            if (p.z < -0.24f * k && p.y < 0.235f * k) return muzzle; // white chin and lips
            return furColor(p, 0.33f * k, 0.12f);
        };
        h.capsule(vec3(0, -0.02f, 0.02f), vec3(0, 0.2f, -0.1f), 0.075f * bulk, 0.058f, [&](vec3 p) { return furColor(p, 0.4f, -1.0f); });
        h.ellipsoid(vec3(0, 0.26f, -0.14f) * k, vec3(0.062f, 0.068f, 0.085f) * k, headCol);
        h.capsule(vec3(0, 0.25f, -0.18f) * k, vec3(0, 0.215f, -0.3f) * k, 0.05f * k, 0.031f * k, headCol);
        for (int side = -1; side <= 1; side += 2) {
            const float x = static_cast<float>(side);
            h.sphere(vec3(0.052f * x, 0.275f, -0.17f) * k, 0.015f * k, solid(eye), false);
            // Ears: flattened ellipsoids, tilted outwards; the front face is dark.
            const mat3 r = rotZ(-0.55f * x) * rotX(-0.15f);
            const float earK = young ? 1.2f : 1.0f;
            const vec3 ec = vec3(0.062f * x, 0.355f, -0.1f) * k;
            h.ellipsoid(ec, vec3(0.03f, 0.075f, 0.014f) * k * earK,
                        [&](vec3 p) { return (p.z < ec.z - 0.004f && std::abs(p.x - ec.x) < 0.016f * k && p.y > ec.y - 0.03f * k) ? innerEar : coat; },
                        true, r);
        }
        if (male && !young) {
            // Antlers: "spike" (yearling), "fork" (one front tine), "six" (front and back tine).
            const auto& at = a.value("antlers", nlohmann::json::object());
            float total = 0;
            for (const auto& [_, v] : at.items()) total += v.get<float>();
            float pick = rng.uniform() * std::max(total, 1e-6f);
            std::string kind = "six";
            for (const auto& [kk, v] : at.items()) {
                pick -= v.get<float>();
                if (pick <= 0) {
                    kind = kk;
                    break;
                }
            }
            if (juv) kind = "spike"; // yearling: short spikes
            const float len = (juv ? 0.55f : 1.0f) * (kind == "spike" ? rng.range(0.11f, 0.17f) : rng.range(0.19f, 0.26f)) * al.grow;
            const float spread = rng.range(0.02f, 0.07f), lean = rng.range(0.0f, 0.05f);
            for (int side = -1; side <= 1; side += 2) {
                const float x = static_cast<float>(side);
                const vec3 base = vec3(0.03f * x, 0.335f, -0.125f) * k;
                if (al.cast) {
                    h.capsule(base + vec3(0, -0.01f, 0), base + vec3(0, 0.004f, 0), 0.017f, 0.017f, solid(antlerBase), false); // pedicle
                    continue;
                }
                const vec3 mid = base + vec3(spread * 0.5f * x, len * 0.55f, lean * 0.6f);
                const vec3 tip = base + vec3(spread * x, len, lean - 0.015f);
                auto beamCol = [&](vec3 p) -> u16 {
                    const float t = (p.y - base.y) / len;
                    return t > 0.85f ? antlerTip : (t < 0.35f ? antlerBase : antler);
                };
                const float th = al.thick, tine = al.grow * al.grow; // tines sprout late
                h.capsule(base + vec3(0, -0.01f, 0), base + vec3(0, 0.012f, 0), 0.02f, 0.02f, solid(antlerBase), false); // rose
                h.capsule(base, mid, 0.014f * th, 0.011f * th, beamCol, false);
                h.capsule(mid, tip, 0.011f * th, std::max(0.006f, al.tipRadius), beamCol, false);
                if (kind != "spike" && tine > 0.2f) {
                    const vec3 f0 = base + (mid - base) * (kind == "six" ? 0.85f : 1.0f);
                    h.capsule(f0, f0 + vec3(0.005f * x, 0.05f, -0.06f) * tine, 0.009f * th, std::max(0.005f, al.tipRadius), solid(antlerTip), false); // front tine
                }
                if (kind == "six" && tine > 0.2f) {
                    const vec3 b0 = mid + (tip - mid) * 0.35f;
                    h.capsule(b0, b0 + vec3(0.0f, 0.045f, 0.05f) * tine, 0.008f * th, std::max(0.004f, al.tipRadius), solid(antlerTip), false); // back tine
                }
            }
            d.m.label = std::string("Bock (") + (kind == "spike" ? "Spiesser" : kind == "fork" ? "Gabler" : "Sechser") + ")" + al.label;
        }
        d.add("head", h.build(), 0, vec3(0, 0.1f, -0.33f) * s);
    }
    // Legs: front legs straight, hind legs with the hock bent backwards.
    const float hipY = bodyY - 0.02f, shoulderY = bodyY - 0.06f;
    const float lt = young ? 1.35f : 1.0f; // fawn legs: thicker relative to the voxel size, else they break up
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        {
            const float L = shoulderY;
            Sculpt l(sp.modelVoxel, s, vec3(-0.08f, -L - 0.02f, -0.1f), vec3(0.08f, 0.05f, 0.1f));
            l.capsule(vec3(0, 0, 0), vec3(0, -L * 0.48f, 0.01f), 0.048f * lt, 0.026f * lt, [&](vec3 p) { return furColor(p, 1.0f, -1.0f); });
            l.capsule(vec3(0, -L * 0.48f, 0.01f), vec3(0, -L * 0.9f, 0.0f), 0.024f * lt, 0.019f * lt, solid(legC));
            l.capsule(vec3(0, -L * 0.9f, -0.005f), vec3(0, -L + 0.012f, -0.015f), 0.02f * lt, 0.021f * lt, solid(hoof));
            d.add(side < 0 ? "leg_fl" : "leg_fr", l.build(), 0, vec3(0.072f * x * bulk, -0.06f, -0.22f) * s);
        }
        {
            const float L = hipY;
            Sculpt l(sp.modelVoxel, s, vec3(-0.1f, -L - 0.02f, -0.12f), vec3(0.1f, 0.08f, 0.15f));
            l.ellipsoid(vec3(0, -0.07f, 0.0f), vec3(0.055f * bulk, 0.12f, 0.085f), [&](vec3 p) { return furColor(p, 1.0f, -1.0f); });
            l.capsule(vec3(0, -0.1f, 0.02f), vec3(0, -L * 0.55f, 0.08f), 0.042f * lt, 0.024f * lt, [&](vec3 p) { return furColor(p, 1.0f, -1.0f); });
            l.capsule(vec3(0, -L * 0.55f, 0.08f), vec3(0, -L * 0.92f, 0.045f), 0.023f * lt, 0.019f * lt, solid(legC));
            l.capsule(vec3(0, -L * 0.92f, 0.04f), vec3(0, -L + 0.012f, 0.03f), 0.02f * lt, 0.021f * lt, solid(hoof));
            d.add(side < 0 ? "leg_hl" : "leg_hr", l.build(), 0, vec3(0.068f * x * bulk, -0.02f, 0.24f) * s);
        }
    }
    if (d.m.label.empty()) d.m.label = (male ? "Bock" : "Ricke");
    d.offsetM[0] = vec3(0, bodyY * s, 0); // body pivot height scales with the individual
}

// ---------------------------------------------------------------------------------------------------------------
// European robin (Erithacus rubecula): olive-brown upperparts, orange-red face and breast framed by blue-grey,
// white belly. Sexes look alike (the female's breast is often a touch paler); juveniles are brown with buff spots.
// ---------------------------------------------------------------------------------------------------------------
void buildBird(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    [[maybe_unused]] const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    [[maybe_unused]] const float headUp = young ? 1.25f : juv ? 1.08f : 1.0f; // imm animals: big heads, short tails and wings
    [[maybe_unused]] const float shorter = young ? 0.6f : juv ? 0.88f : 1.0f;
    const bool imm = age != Age::Adult; // spotted plumage without the orange bib
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age);
    const float plump = rng.range(0.94f, 1.08f);
    Palette& pal = d.m.palette;
    const vec3 backC = pickColor(a, "back", rng, 0.05f);
    const u16 back = pal.add(backC, 0.08f);
    const u16 backDark = pal.add(backC * 0.7f, 0.08f);
    const u16 breast = pal.add(pickColor(a, (male || !a.contains("breastFemale")) ? "breast" : "breastFemale", rng, 0.05f), 0.06f);
    const u16 border = pal.add(pickColor(a, "border", rng, 0.04f), 0.05f);
    const u16 belly = pal.add(pickColor(a, "belly", rng, 0.03f), 0.04f);
    const u16 beak = pal.add(young ? hexToLinear("#d9a53a") : pickColor(a, "beak", rng, 0.0f), 0.03f); // fledgling: yellow gape
    const u16 eye = pal.add(pickColor(a, "eye", rng, 0.0f), 0.02f);
    const u16 legs = pal.add(pickColor(a, "legs", rng, 0.05f), 0.05f);
    const vec3 juvC = pickColor(a, "juvenile", rng, 0.05f);
    const u16 spotted = pal.add(young ? glm::mix(juvC, vec3(0.2f, 0.18f, 0.16f), 0.45f) : juvC, 0.08f);
    const u16 juvSpot = pal.add(pickColor(a, "juvenileSpots", rng, 0.05f), 0.06f);
    const u64 spotSeed = hashCombine(seed, 5);

    auto plumage = [&](vec3 p, float frontness, float borderW) -> u16 {
        // frontness > 0: the orange bib; a blue-grey band separates it from the brown upperparts.
        if (imm) return hashToFloat(hash3(static_cast<i64>(p.x * 220), static_cast<i64>(p.y * 220), static_cast<i64>(p.z * 220), spotSeed)) > 0.72f ? juvSpot : spotted;
        if (frontness > 0.0f) return breast;
        if (frontness > -borderW && p.y > -0.01f) return border;
        return p.y < -0.012f ? belly : back;
    };

    const float bodyY = 0.052f;
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.06f), vec3(0.06f));
        const mat3 tilt = rotX(0.35f);
        b.ellipsoid(vec3(0, 0, 0.004f), vec3(0.031f, 0.033f, 0.049f) * plump, [&](vec3 p) {
            const float front = -p.z * 0.9f + p.y * 0.35f - 0.004f; // breast faces forward and down
            if (p.y < -0.016f && p.z > -0.02f) return imm ? spotted : belly;
            if (p.y > 0.018f || p.z > 0.012f) return imm ? spotted : back;
            return plumage(p, front, 0.007f);
        }, true, tilt);
        d.add("body", b.build(), -1, vec3(0, bodyY * s, 0));
    }
    {
        Sculpt h(sp.modelVoxel, s * headUp, vec3(-0.05f), vec3(0.05f));
        h.sphere(vec3(0, 0.018f, -0.012f), 0.021f, [&](vec3 p) {
            const float front = -(p.z + 0.012f) * 1.0f - (p.y - 0.02f) * 0.9f; // face: front and lower half
            if (p.y > 0.03f) return imm ? spotted : back;
            return plumage(p, front, 0.006f);
        });
        for (int side = -1; side <= 1; side += 2) h.sphere(vec3(0.0135f * side, 0.021f, -0.022f), 0.0045f, solid(eye), false);
        h.capsule(vec3(0, 0.016f, -0.03f), vec3(0, 0.014f, -0.046f), 0.0045f, 0.0012f, solid(beak), false);
        d.add("head", h.build(), 0, vec3(0, 0.028f, -0.03f) * s);
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        // Spread wing along +-x; the pose folds it back along the body.
        Sculpt w(sp.modelVoxel, s * (young ? 0.8f : 1.0f), vec3(-0.12f, -0.02f, -0.05f), vec3(0.12f, 0.02f, 0.06f));
        w.ellipsoid(vec3(0.04f * x, 0, 0.01f), vec3(0.045f, 0.0055f, 0.026f), [&](vec3 p) -> u16 {
            const float out = std::abs(p.x);
            if (imm) return spotted;
            return (out > 0.055f || p.z > 0.022f) ? backDark : back; // darker flight feathers
        });
        d.add(side < 0 ? "wing_l" : "wing_r", w.build(), 0, vec3(0.027f * x, 0.012f, -0.01f) * s);
    }
    {
        Sculpt t(sp.modelVoxel, s * (young ? 0.75f : juv ? 0.9f : 1.0f), vec3(-0.03f, -0.02f, -0.01f), vec3(0.03f, 0.03f, 0.07f));
        t.fill(vec3(-0.02f, -0.006f, 0.0f), vec3(0.02f, 0.012f, 0.06f), [&](vec3 p) -> u16 {
            const float hw = 0.009f + p.z * 0.12f;
            const float y = p.z * 0.06f;
            return (std::abs(p.x) <= hw && std::abs(p.y - y) <= 0.0035f) ? (imm ? spotted : backDark) : u16(0);
        });
        d.add("tail", t.build(), 0, vec3(0, 0.004f, young ? 0.036f : 0.045f) * s);
    }
    {
        Sculpt l(sp.modelVoxel, s, vec3(-0.03f, -0.04f, -0.02f), vec3(0.03f, 0.01f, 0.02f));
        for (int side = -1; side <= 1; side += 2) {
            const float x = 0.008f * side;
            l.capsule(vec3(x, 0, 0), vec3(x, -0.028f, 0.002f), 0.0028f, 0.0022f, solid(legs));
            l.capsule(vec3(x, -0.03f, 0.004f), vec3(x, -0.031f, -0.012f), 0.0018f, 0.0015f, solid(legs)); // toes
        }
        d.add("legs", l.build(), 0, vec3(0, -0.022f, 0.004f) * s);
    }
    d.m.label = (male ? "Maennchen" : "Weibchen");
}

// ---------------------------------------------------------------------------------------------------------------
// Pond / edible frog (Pelophylax kl. esculentus): green to olive-brown back with dark spots and a light dorsal
// stripe, golden eyes, white belly, banded hind legs; males have white vocal sacs at the mouth corners.
// ---------------------------------------------------------------------------------------------------------------
void buildFrog(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    [[maybe_unused]] const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    [[maybe_unused]] const float headUp = young ? 1.25f : juv ? 1.08f : 1.0f; // young animals: big heads, short tails and wings
    [[maybe_unused]] const float shorter = young ? 0.6f : juv ? 0.88f : 1.0f;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 0.92f : 1.05f);
    Palette& pal = d.m.palette;
    const vec3 skinC = glm::mix(pickColor(a, "skins", rng, 0.06f), vec3(0.11f, 0.09f, 0.05f), young ? 0.55f : juv ? 0.25f : 0.0f); // froglets duller
    const u16 skin = pal.add(skinC, 0.08f);
    const u16 skinSide = pal.add(glm::mix(skinC, vec3(0.45f, 0.42f, 0.25f), 0.3f), 0.08f);
    const u16 stripe = pal.add(pickColor(a, "stripe", rng, 0.05f), 0.05f);
    const u16 spot = pal.add(pickColor(a, "spots", rng, 0.05f), 0.06f);
    const u16 belly = pal.add(pickColor(a, "belly", rng, 0.03f), 0.04f);
    const u16 eyeC = pal.add(pickColor(a, "eye", rng, 0.05f), 0.05f);
    const u16 pupil = pal.add(pickColor(a, "pupil", rng, 0.0f), 0.02f);
    const u16 sac = pal.add(pickColor(a, "vocalSac", rng, 0.02f), 0.03f);
    const bool hasStripe = rng.chance(0.75f);
    const float spotDensity = rng.range(0.3f, 0.6f);
    const u64 spotSeed = hashCombine(seed, 9);

    auto skinCol = [&](vec3 p) -> u16 {
        if (p.y < -0.006f) return belly;
        if (hasStripe && std::abs(p.x) < 0.0028f && p.y > 0.004f) return stripe;
        const float n = valueNoise3(p * 160.0f, spotSeed);
        if (n > 1.0f - spotDensity && p.y > -0.002f) return spot;
        return std::abs(p.x) > 0.022f ? skinSide : skin;
    };
    const float bodyY = 0.021f;
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.06f), vec3(0.06f));
        b.ellipsoid(vec3(0, 0.002f, 0.008f), vec3(0.029f, 0.015f, 0.04f), skinCol, true, rotX(0.18f));
        b.ellipsoid(vec3(0, 0.005f, -0.028f), vec3(0.027f, 0.012f, 0.022f), skinCol);
        for (int side = -1; side <= 1; side += 2) {
            const vec3 e(0.0135f * side, 0.0155f, -0.031f);
            b.sphere(e, 0.0068f, solid(eyeC), false);
            b.sphere(e + vec3(0.003f * side, 0.0015f, -0.003f), 0.0032f, solid(pupil), false);
        }
        d.add("body", b.build(), -1, vec3(0, bodyY * s, 0));
    }
    if (male) {
        Sculpt v(sp.modelVoxel, s, vec3(-0.05f), vec3(0.05f));
        for (int side = -1; side <= 1; side += 2) v.sphere(vec3(0.024f * side, 0.0f, -0.004f), 0.0085f, solid(sac));
        d.add("sacs", v.build(), 0, vec3(0, -0.001f, -0.024f) * s);
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        auto band = [&](vec3 p) -> u16 {
            return std::sin(glm::length(p) * 520.0f) > 0.45f ? spot : skin; // banded legs
        };
        Sculpt l(sp.modelVoxel, s, vec3(-0.06f), vec3(0.06f));
        // Folded Z: thigh forward, shin back, foot forward.
        l.capsule(vec3(0), vec3(0.016f * x, -0.004f, -0.014f), 0.0085f, 0.006f, band);
        l.capsule(vec3(0.016f * x, -0.004f, -0.014f), vec3(0.024f * x, -0.012f, 0.02f), 0.0058f, 0.004f, band);
        l.capsule(vec3(0.024f * x, -0.016f, 0.02f), vec3(0.03f * x, -0.019f, -0.016f), 0.004f, 0.0028f, band);
        l.fill(vec3(-0.06f), vec3(0.06f), [&](vec3 p) -> u16 { // webbed toes
            const vec3 q = p - vec3(0.031f * x, -0.0195f, -0.02f);
            return (std::abs(q.y) < 0.0015f && q.z > -0.008f && q.z < 0.002f && std::abs(q.x) < 0.006f - q.z * 0.2f) ? skinSide : u16(0);
        });
        d.add(side < 0 ? "leg_hl" : "leg_hr", l.build(), 0, vec3(0.021f * x, -0.005f, 0.03f) * s);
        Sculpt f(sp.modelVoxel, s, vec3(-0.03f), vec3(0.03f));
        f.capsule(vec3(0), vec3(0.006f * x, -0.017f, -0.006f), 0.0042f, 0.0032f, band);
        f.capsule(vec3(0.006f * x, -0.018f, -0.006f), vec3(0.009f * x, -0.019f, -0.013f), 0.0025f, 0.002f, solid(skinSide));
        d.add(side < 0 ? "leg_fl" : "leg_fr", f.build(), 0, vec3(0.017f * x, -0.004f, -0.02f) * s);
    }
    if (young) {
        // Just out of the water: the rest of the tadpole tail.
        Sculpt t(sp.modelVoxel, s, vec3(-0.02f, -0.03f, -0.01f), vec3(0.02f, 0.03f, 0.08f));
        t.capsule(vec3(0), vec3(0, -0.004f, 0.055f), 0.013f, 0.005f, solid(skinSide));
        d.add("tail", t.build(), 0, vec3(0, -0.004f, 0.03f) * s);
    }
    d.m.label = male ? "Maennchen" : "Weibchen";
}

// ---------------------------------------------------------------------------------------------------------------
// Red squirrel (Sciurus vulgaris): fox-red to dark brown or almost black fur, creamy white belly, large bushy tail,
// ear tufts (long in winter, short or missing in summer).
// ---------------------------------------------------------------------------------------------------------------
void buildSquirrel(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    [[maybe_unused]] const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    [[maybe_unused]] const float headUp = young ? 1.25f : juv ? 1.08f : 1.0f; // young animals: big heads, short tails and wings
    [[maybe_unused]] const float shorter = young ? 0.6f : juv ? 0.88f : 1.0f;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 1.02f : 0.98f);
    Palette& pal = d.m.palette;
    const vec3 furC = pickColor(a, "furs", rng, 0.06f);
    const u16 fur = pal.add(furC, 0.10f);
    const u16 furDark = pal.add(furC * 0.7f, 0.10f);
    const u16 furTail = pal.add(furC * rng.range(0.8f, 1.05f), 0.16f);
    const u16 belly = pal.add(pickColor(a, "belly", rng, 0.03f), 0.05f);
    const u16 eye = pal.add(pickColor(a, "eye", rng, 0.0f), 0.02f);
    const u16 nose = pal.add(pickColor(a, "nose", rng, 0.04f), 0.04f);
    const u16 claw = pal.add(pickColor(a, "claw", rng, 0.03f), 0.04f);
    const vec2 tuftRange = a.contains("tufts") ? vec2(a["tufts"][0].get<float>(), a["tufts"][1].get<float>()) : vec2(0.5f);
    const float tuft = rng.range(tuftRange.x, tuftRange.y) * (young ? 0.0f : juv ? 0.4f : 1.0f);
    const u64 furSeed = hashCombine(seed, 31);
    auto furCol = [&](vec3 p) -> u16 {
        if (p.y < -0.02f) return belly;
        return valueNoise3(p * 140.0f, furSeed) > 0.45f ? furDark : fur;
    };
    auto legCol = [&](vec3 p) -> u16 { return valueNoise3(p * 140.0f, furSeed) > 0.45f ? furDark : fur; };

    const float bodyY = 0.072f;
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.08f, -0.08f, -0.12f), vec3(0.08f, 0.08f, 0.12f));
        b.ellipsoid(vec3(0, 0, 0.005f), vec3(0.038f, 0.041f, 0.082f), [&](vec3 p) -> u16 {
            if (p.z < -0.035f && p.y < 0.002f) return belly; // white chest
            return furCol(p);
        }, true, rotX(-0.12f));
        d.add("body", b.build(), -1, vec3(0, bodyY * s, 0));
    }
    {
        Sculpt h(sp.modelVoxel, s * headUp, vec3(-0.06f, -0.05f, -0.1f), vec3(0.06f, 0.1f, 0.05f));
        auto headCol = [&](vec3 p) -> u16 {
            if (p.y < -0.004f && p.z < -0.02f) return belly;
            return furCol(p);
        };
        h.ellipsoid(vec3(0, 0.012f, -0.028f), vec3(0.029f, 0.029f, 0.034f), headCol);
        h.capsule(vec3(0, 0.007f, -0.05f), vec3(0, 0.001f, -0.069f), 0.018f, 0.0095f, headCol);
        h.sphere(vec3(0, 0.002f, -0.077f), 0.005f, solid(nose), false);
        for (int side = -1; side <= 1; side += 2) {
            const float x = static_cast<float>(side);
            h.sphere(vec3(0.019f * x, 0.02f, -0.042f), 0.0065f, solid(eye), false);
            h.ellipsoid(vec3(0.016f * x, 0.045f, -0.016f), vec3(0.008f, 0.017f, 0.0055f), solid(fur), true, rotZ(-0.25f * x));
            if (tuft > 0.15f)
                h.capsule(vec3(0.019f * x, 0.058f, -0.016f), vec3(0.022f * x, 0.058f + 0.026f * tuft, -0.014f), 0.004f, 0.0015f,
                          solid(furDark));
        }
        d.add("head", h.build(), 0, vec3(0, 0.022f, -0.07f) * s);
    }
    {
        // Bushy tail along an S-curve up behind the back; ragged edges from noise.
        const vec3 pts[] = {{0, 0, 0}, {0, 0.02f, 0.055f}, {0, 0.075f, 0.1f}, {0, 0.145f, 0.085f}, {0, 0.19f, 0.035f}, {0, 0.195f, -0.01f}};
        Sculpt t(sp.modelVoxel, s * shorter, vec3(-0.07f, -0.05f, -0.06f), vec3(0.07f, 0.26f, 0.17f));
        const u64 hair = hashCombine(seed, 41);
        for (int i = 0; i + 1 < 6; ++i) {
            const float r0 = 0.011f + 0.024f * std::min(1.0f, i / 2.0f), r1 = 0.011f + 0.024f * std::min(1.0f, (i + 1) / 2.0f);
            t.capsule(pts[i], pts[i + 1], r0, r1, [&](vec3 p) -> u16 {
                const float n = valueNoise3(p * 220.0f, hair);
                if (n > 0.55f) return u16(0); // ragged hair
                return n > 0.1f ? furTail : furDark;
            });
        }
        d.add("tail", t.build(), 0, vec3(0, 0.012f, 0.078f) * s);
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        Sculpt f(sp.modelVoxel, s, vec3(-0.03f, -0.08f, -0.04f), vec3(0.03f, 0.02f, 0.03f));
        f.capsule(vec3(0), vec3(0, -0.042f, -0.004f), 0.0085f, 0.0055f, legCol);
        f.capsule(vec3(0, -0.044f, -0.004f), vec3(0, -0.046f, -0.013f), 0.0045f, 0.003f, solid(claw));
        d.add(side < 0 ? "leg_fl" : "leg_fr", f.build(), 0, vec3(0.021f * x, -0.03f, -0.052f) * s);
        Sculpt h(sp.modelVoxel, s, vec3(-0.04f, -0.08f, -0.05f), vec3(0.04f, 0.03f, 0.05f));
        h.ellipsoid(vec3(0, -0.012f, 0.0f), vec3(0.019f, 0.028f, 0.03f), legCol);
        h.capsule(vec3(0, -0.025f, 0.012f), vec3(0, -0.05f, 0.02f), 0.01f, 0.007f, legCol);
        h.capsule(vec3(0, -0.056f, 0.025f), vec3(0, -0.057f, -0.02f), 0.0065f, 0.004f, legCol); // long hind foot
        d.add(side < 0 ? "leg_hl" : "leg_hr", h.build(), 0, vec3(0.027f * x, -0.014f, 0.045f) * s);
    }
    d.m.label = (male ? "Maennchen" : "Weibchen");
}

// ---------------------------------------------------------------------------------------------------------------
// Wild boar (Sus scrofa): massive front, wedge-shaped head with a flat snout disc, bristly dark grey-brown coat with
// a darker mane along the back, short legs; males (Keiler) with curved tusks, piglets (Frischlinge) striped.
// Quadruped parts and poses like the deer.
// ---------------------------------------------------------------------------------------------------------------
void buildBoar(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    [[maybe_unused]] const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    [[maybe_unused]] const float headUp = young ? 1.25f : juv ? 1.08f : 1.0f; // young animals: big heads, short tails and wings
    [[maybe_unused]] const float shorter = young ? 0.6f : juv ? 0.88f : 1.0f;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 1.08f : 0.92f);
    const float bulk = rng.range(0.92f, 1.1f) * (male ? 1.06f : 1.0f);
    const float headK = young ? 1.2f : juv ? 1.08f : 1.0f;
    Palette& pal = d.m.palette;
    const vec3 furC = glm::mix(pickColor(a, "furs", rng, 0.07f), hexToLinear("#7a4f34"), juv ? 0.55f : 0.0f); // yearlings (Ueberlaeufer) red-brown
    const u16 fur = pal.add(furC, 0.16f);
    const u16 furDark = pal.add(furC * 0.55f, 0.14f);
    const u16 furLight = pal.add(glm::mix(furC, vec3(0.45f, 0.38f, 0.3f), 0.35f), 0.14f);
    const u16 snout = pal.add(pickColor(a, "snout", rng, 0.05f), 0.06f);
    const u16 eye = pal.add(pickColor(a, "eye", rng, 0.0f), 0.02f);
    const u16 hoof = pal.add(pickColor(a, "hoof", rng, 0.04f), 0.05f);
    const u16 tusk = pal.add(pickColor(a, "tusk", rng, 0.03f), 0.04f);
    const u16 piglet = pal.add(pickColor(a, "piglet", rng, 0.05f), 0.10f);
    const u16 stripe = pal.add(pickColor(a, "pigletStripes", rng, 0.04f), 0.06f);
    const u64 fs = hashCombine(seed, 71);
    auto coat = [&](vec3 p) -> u16 {
        if (young) {
            // Frischling: light stripes along the body.
            if (p.y > -0.05f && std::sin(std::abs(p.x) * 150.0f + p.y * 30.0f) > 0.55f) return stripe;
            return piglet;
        }
        if (p.y > 0.17f && std::abs(p.x) < 0.06f) return furDark; // mane
        const float n = valueNoise3(p * 45.0f, fs);
        return n > 0.4f ? furDark : (n < -0.45f ? furLight : fur);
    };
    const float bodyY = 0.44f;
    const float lt = young ? 1.6f : 1.25f; // sturdy legs (piglets: else they break up at the voxel size)
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.35f, -0.4f, -0.65f), vec3(0.35f, 0.45f, 0.65f));
        b.ellipsoid(vec3(0, 0.04f, -0.18f), vec3(0.19f * bulk, 0.26f * bulk, 0.33f), coat); // heavy front
        b.ellipsoid(vec3(0, 0.0f, 0.22f), vec3(0.16f * bulk, 0.21f * bulk, 0.27f), coat);
        b.capsule(vec3(0, 0.06f, 0.47f), vec3(0, -0.12f, 0.52f), 0.02f, 0.012f, coat); // tail
        d.add("body", b.build(), -1, vec3(0, bodyY * s, 0));
    }
    {
        Sculpt h(sp.modelVoxel, s, vec3(-0.25f, -0.35f, -0.6f), vec3(0.25f, 0.3f, 0.15f));
        const float k = headK;
        h.capsule(vec3(0, 0.02f, 0.02f), vec3(0, -0.1f, -0.36f) * k, 0.15f * bulk, 0.06f * k, coat);
        h.ellipsoid(vec3(0, -0.11f, -0.4f) * k, vec3(0.055f, 0.05f, 0.02f) * k, solid(snout), false); // snout disc
        for (int side = -1; side <= 1; side += 2) {
            const float x = static_cast<float>(side);
            h.sphere(vec3(0.07f * x, 0.02f, -0.17f) * k, 0.013f * k, solid(eye), false);
            h.ellipsoid(vec3(0.08f * x, 0.13f, -0.03f) * k, vec3(0.03f, 0.065f, 0.02f) * k, coat, true, rotZ(-0.4f * x));
            if (male && age == Age::Adult) {
                const vec3 t0 = vec3(0.05f * x, -0.12f, -0.33f);
                h.capsule(t0, t0 + vec3(0.03f * x, 0.06f, 0.02f), 0.011f, 0.005f, solid(tusk), false);
            }
        }
        d.add("head", h.build(), 0, vec3(0, 0.08f, -0.45f) * s);
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        for (int front = 0; front < 2; ++front) {
            const float L = bodyY - (front ? 0.14f : 0.1f);
            Sculpt l(sp.modelVoxel, s, vec3(-0.12f, -L - 0.02f, -0.12f), vec3(0.12f, 0.06f, 0.12f));
            l.capsule(vec3(0), vec3(0, -L * 0.5f, 0.0f), 0.07f * bulk * lt, 0.04f * lt, coat);
            l.capsule(vec3(0, -L * 0.5f, 0), vec3(0, -L * 0.88f, 0.0f), 0.034f * lt, 0.03f * lt, solid(furDark));
            l.capsule(vec3(0, -L * 0.88f, -0.005f), vec3(0, -L + 0.014f, -0.015f), 0.03f * lt, 0.031f * lt, solid(hoof));
            const vec3 off = front ? vec3(0.1f * x * bulk, -0.14f, -0.3f) : vec3(0.09f * x * bulk, -0.1f, 0.3f);
            d.add(front ? (side < 0 ? "leg_fl" : "leg_fr") : (side < 0 ? "leg_hl" : "leg_hr"), l.build(), 0, off * s);
        }
    }
    d.offsetM[0] = vec3(0, bodyY * s, 0);
    d.m.label = (male ? "Keiler" : "Bache");
}

// ---------------------------------------------------------------------------------------------------------------
// Red fox (Vulpes vulpes): slender, orange-red coat (from yellowish to dark brick red), white throat, chest and tail
// tip, black "stockings" and ear backs, long bushy tail; cubs grey-brown with short snouts.
// ---------------------------------------------------------------------------------------------------------------
void buildFox(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    [[maybe_unused]] const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    [[maybe_unused]] const float headUp = young ? 1.25f : juv ? 1.08f : 1.0f; // young animals: big heads, short tails and wings
    [[maybe_unused]] const float shorter = young ? 0.6f : juv ? 0.88f : 1.0f;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 1.05f : 0.95f);
    const float headK = headUp;
    const float snoutK = young ? 0.6f : juv ? 0.88f : 1.0f;
    Palette& pal = d.m.palette;
    const vec3 cubC = pickColor(a, "cub", rng, 0.05f);
    const vec3 furC = young ? cubC : glm::mix(pickColor(a, "furs", rng, 0.06f), cubC, juv ? 0.35f : 0.0f);
    const u16 fur = pal.add(furC, 0.10f);
    const u16 furDark = pal.add(furC * 0.75f, 0.10f);
    const u16 white = pal.add(pickColor(a, "white", rng, 0.03f), 0.05f);
    const u16 black = pal.add(pickColor(a, "black", rng, 0.05f), 0.06f);
    const u16 eye = pal.add(pickColor(a, "eye", rng, 0.04f), 0.03f);
    const u64 fs = hashCombine(seed, 81);
    auto coat = [&](vec3 p) -> u16 { return valueNoise3(p * 70.0f, fs) > 0.45f ? furDark : fur; };
    const float bodyY = 0.3f;
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.15f, -0.15f, -0.35f), vec3(0.15f, 0.15f, 0.35f));
        b.ellipsoid(vec3(0, 0, 0), vec3(0.075f, 0.09f, 0.27f), [&](vec3 p) -> u16 {
            if (p.z < -0.12f && p.y < -0.01f) return white; // chest
            if (p.y < -0.06f) return furDark;
            return coat(p);
        });
        d.add("body", b.build(), -1, vec3(0, bodyY * s, 0));
    }
    {
        Sculpt h(sp.modelVoxel, s, vec3(-0.12f, -0.12f, -0.32f), vec3(0.12f, 0.2f, 0.1f));
        const float k = headK;
        auto headCol = [&](vec3 p) -> u16 {
            if (p.y < 0.035f * k && p.z < -0.02f) return white; // cheeks and throat
            return coat(p);
        };
        h.capsule(vec3(0, -0.02f, 0.05f), vec3(0, 0.06f, -0.05f), 0.055f, 0.05f, coat); // neck
        h.ellipsoid(vec3(0, 0.07f, -0.08f) * k, vec3(0.06f, 0.055f, 0.06f) * k, headCol);
        h.capsule(vec3(0, 0.06f, -0.12f) * k, vec3(0, 0.04f, -0.12f * k - 0.11f * snoutK), 0.032f * k, 0.012f, headCol);
        h.sphere(vec3(0, 0.042f, -0.12f * k - 0.115f * snoutK), 0.012f, solid(black), false); // nose
        for (int side = -1; side <= 1; side += 2) {
            const float x = static_cast<float>(side);
            h.sphere(vec3(0.03f * x, 0.085f, -0.125f) * k, 0.01f * k, solid(eye), false);
            // Pointed ears, black backs.
            h.ellipsoid(vec3(0.037f * x, 0.15f, -0.07f) * k, vec3(0.025f, 0.05f, 0.01f) * k,
                        [&](vec3 p) { return p.z > -0.068f * k ? black : fur; }, true, rotZ(-0.25f * x));
        }
        d.add("head", h.build(), 0, vec3(0, 0.04f, -0.25f) * s);
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        for (int front = 0; front < 2; ++front) {
            const float L = bodyY - 0.03f;
            const float lt = young ? 1.5f : 1.0f;
            Sculpt l(sp.modelVoxel, s, vec3(-0.06f, -L - 0.02f, -0.06f), vec3(0.06f, 0.05f, 0.06f));
            l.capsule(vec3(0), vec3(0, -L * 0.5f, 0.005f), 0.03f * lt, 0.018f * lt, coat);
            l.capsule(vec3(0, -L * 0.5f, 0.005f), vec3(0, -L + 0.01f, -0.01f), 0.014f * lt, 0.013f * lt, solid(black)); // stockings
            const vec3 off = front ? vec3(0.045f * x, -0.03f, -0.2f) : vec3(0.045f * x, -0.03f, 0.2f);
            d.add(front ? (side < 0 ? "leg_fl" : "leg_fr") : (side < 0 ? "leg_hl" : "leg_hr"), l.build(), 0, off * s);
        }
    }
    {
        Sculpt t(sp.modelVoxel, s * shorter, vec3(-0.1f, -0.25f, -0.05f), vec3(0.1f, 0.1f, 0.5f));
        const vec3 pts[] = {{0, 0, 0}, {0, -0.04f, 0.14f}, {0, -0.1f, 0.28f}, {0, -0.14f, 0.4f}};
        const u64 hair = hashCombine(seed, 83);
        for (int i = 0; i + 1 < 4; ++i)
            t.capsule(pts[i], pts[i + 1], 0.025f + 0.015f * i, 0.04f + 0.012f * i, [&](vec3 p) -> u16 {
                if (valueNoise3(p * 160.0f, hair) > 0.6f) return u16(0);
                if (p.z > 0.37f) return white; // white tip
                return coat(p);
            });
        d.add("tail", t.build(), 0, vec3(0, 0.03f, 0.26f) * s);
    }
    d.offsetM[0] = vec3(0, bodyY * s, 0);
    d.m.label = (male ? "Rüde" : "Fähe");
}

// ---------------------------------------------------------------------------------------------------------------
// Grey wolf (Canis lupus, D-C29): like a big, heavy fox on long legs: broad head with a blunt snout and short ears,
// grizzled grey to yellowish coat with a darker saddle, pale cheeks, throat, belly and legs, straight hanging tail with
// a dark tip. Pups dark grey-brown, round-headed; yearlings lanky.
// ---------------------------------------------------------------------------------------------------------------
void buildWolf(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    const float headK = (young ? 1.3f : juv ? 1.06f : 1.0f) * 1.15f;
    const float snoutK = young ? 0.6f : juv ? 0.9f : 1.0f;
    const float legK = young ? 0.8f : juv ? 1.05f : 1.0f; // yearlings: all legs
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 1.06f : 0.94f);
    Palette& pal = d.m.palette;
    const vec3 pupC = pickColor(a, "pup", rng, 0.05f);
    const vec3 furC = young ? pupC : pickColor(a, "furs", rng, 0.05f);
    const u16 fur = pal.add(furC, 0.12f);
    const u16 saddle = pal.add(young ? pupC * 0.85f : glm::mix(furC, pickColor(a, "saddle", rng, 0.05f), 0.5f), 0.12f); // grizzled, not black
    const u16 pale = pal.add(young ? glm::mix(pupC, vec3(0.6f), 0.3f) : pickColor(a, "pale", rng, 0.04f), 0.08f);
    const u16 dark = pal.add(pickColor(a, "dark", rng, 0.04f), 0.06f);
    const u16 eye = pal.add(pickColor(a, "eye", rng, 0.04f), 0.03f);
    const u64 fs = hashCombine(seed, 91);
    auto coat = [&](vec3 p) -> u16 {
        const float n = valueNoise3(p * 90.0f, fs);
        if (p.y > 0.07f) return n > 0.3f ? saddle : fur; // darker saddle on the back, fine grizzle
        return n > 0.75f ? saddle : fur;
    };
    const float bodyY = 0.56f * legK;
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.25f, -0.25f, -0.6f), vec3(0.25f, 0.25f, 0.6f));
        b.ellipsoid(vec3(0, 0.01f, -0.05f), vec3(0.16f, 0.2f, 0.46f), [&](vec3 p) -> u16 {
            if (p.z < -0.25f && p.y < -0.02f) return pale; // chest
            if (p.y < -0.1f) return pale;               // belly
            return coat(p);
        });
        b.ellipsoid(vec3(0, 0.07f, -0.3f), vec3(0.14f, 0.16f, 0.2f), coat); // heavy shoulders and ruff
        d.add("body", b.build(), -1, vec3(0, bodyY * s, 0));
    }
    {
        Sculpt h(sp.modelVoxel, s, vec3(-0.2f, -0.2f, -0.5f), vec3(0.2f, 0.32f, 0.2f));
        const float k = headK;
        auto headCol = [&](vec3 p) -> u16 {
            if (p.y < 0.05f * k && p.z < -0.05f) return pale; // cheeks, muzzle and throat
            return coat(p);
        };
        h.capsule(vec3(0, -0.03f, 0.08f), vec3(0, 0.08f, -0.08f), 0.11f, 0.09f, coat); // thick neck
        h.ellipsoid(vec3(0, 0.1f, -0.13f) * k, vec3(0.1f, 0.09f, 0.1f) * k, headCol);
        h.capsule(vec3(0, 0.08f, -0.19f) * k, vec3(0, 0.05f, -0.19f * k - 0.15f * snoutK), 0.055f * k, 0.03f, headCol); // blunt snout
        h.sphere(vec3(0, 0.06f, -0.19f * k - 0.155f * snoutK), 0.02f, solid(dark), false); // nose
        for (int side = -1; side <= 1; side += 2) {
            const float x = static_cast<float>(side);
            h.sphere(vec3(0.048f * x, 0.13f, -0.2f) * k, 0.014f * k, solid(eye), false);
            h.ellipsoid(vec3(0.06f * x, 0.21f, -0.11f) * k, vec3(0.035f, 0.055f, 0.014f) * k, // short, wide ears
                        [&](vec3 p) { return p.y > 0.24f * k ? dark : fur; }, true, rotZ(-0.2f * x));
        }
        d.add("head", h.build(), 0, vec3(0, 0.08f, -0.42f) * s);
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        for (int front = 0; front < 2; ++front) {
            const float L = bodyY - 0.04f;
            const float lt = young ? 1.4f : 1.0f;
            Sculpt l(sp.modelVoxel, s, vec3(-0.1f, -L - 0.04f, -0.1f), vec3(0.1f, 0.1f, 0.1f));
            l.capsule(vec3(0), vec3(0, -L * 0.45f, 0.008f), 0.075f * lt, 0.045f * lt, coat);
            l.capsule(vec3(0, -L * 0.45f, 0.008f), vec3(0, -L + 0.02f, -0.01f), 0.037f * lt, 0.032f * lt, solid(pale));
            l.ellipsoid(vec3(0, -L + 0.02f, -0.03f), vec3(0.032f, 0.02f, 0.045f) * lt, solid(pale)); // big paws
            const vec3 off = front ? vec3(0.08f * x, -0.05f, -0.34f) : vec3(0.08f * x, -0.05f, 0.3f);
            d.add(front ? (side < 0 ? "leg_fl" : "leg_fr") : (side < 0 ? "leg_hl" : "leg_hr"), l.build(), 0, off * s);
        }
    }
    {
        const float shorter = young ? 0.55f : 1.0f;
        Sculpt t(sp.modelVoxel, s * shorter, vec3(-0.12f, -0.5f, -0.06f), vec3(0.12f, 0.12f, 0.3f));
        const vec3 pts[] = {{0, 0, 0}, {0, -0.12f, 0.1f}, {0, -0.27f, 0.15f}, {0, -0.42f, 0.17f}}; // hangs down
        const u64 hair = hashCombine(seed, 93);
        for (int i = 0; i + 1 < 4; ++i)
            t.capsule(pts[i], pts[i + 1], 0.035f + 0.008f * i, 0.045f + 0.006f * i, [&](vec3 p) -> u16 {
                if (valueNoise3(p * 120.0f, hair) > 0.7f) return u16(0);
                if (p.y < -0.36f) return dark; // dark tip
                return coat(p);
            });
        d.add("tail", t.build(), 0, vec3(0, 0.06f, 0.45f) * s);
    }
    d.offsetM[0] = vec3(0, bodyY * s, 0);
    d.m.label = young ? "Welpe" : juv ? "Jaehrling" : male ? "Ruede" : "Faehe";
}

// ---------------------------------------------------------------------------------------------------------------
// Eurasian lynx (Lynx lynx, D-C29): compact body on long legs (hind legs longer), big paws, round head with a facial
// ruff and black-tufted pointed ears, short tail with a black tip; reddish to greyish coat with dark spots (strong,
// weak or rosettes per variant), white belly, throat and inner legs. Kittens plain and fluffy.
// ---------------------------------------------------------------------------------------------------------------
void buildLynx(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    const float headK = (young ? 1.35f : juv ? 1.08f : 1.0f) * 1.2f;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 1.08f : 0.92f);
    Palette& pal = d.m.palette;
    const vec3 furC = pickColor(a, "furs", rng, 0.05f);
    const u16 fur = pal.add(young ? glm::mix(furC, vec3(0.6f, 0.55f, 0.48f), 0.4f) : furC, 0.08f);
    const u16 spot = pal.add(pickColor(a, "spot", rng, 0.04f), 0.08f);
    const u16 white = pal.add(pickColor(a, "white", rng, 0.03f), 0.05f);
    const u16 black = pal.add(pickColor(a, "black", rng, 0.03f), 0.04f);
    const u16 eye = pal.add(pickColor(a, "eye", rng, 0.04f), 0.03f);
    const u64 fs = hashCombine(seed, 97);
    const float spotty = young ? 0.15f : rng.range(0.25f, 0.75f); // plain .. strongly spotted
    auto coat = [&](vec3 p) -> u16 {
        const float n = valueNoise3(p * 70.0f, fs);
        return n > 0.75f - spotty * 0.3f ? spot : fur;
    };
    const float bodyY = 0.5f;
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.22f, -0.22f, -0.5f), vec3(0.22f, 0.22f, 0.5f));
        b.ellipsoid(vec3(0, 0, 0), vec3(0.14f, 0.17f, 0.3f), [&](vec3 p) -> u16 {
            if (p.y < -0.08f) return white;
            return coat(p);
        });
        d.add("body", b.build(), -1, vec3(0, bodyY * s, 0));
    }
    {
        Sculpt h(sp.modelVoxel, s, vec3(-0.2f, -0.2f, -0.35f), vec3(0.2f, 0.35f, 0.2f));
        const float k = headK;
        auto headCol = [&](vec3 p) -> u16 {
            if (p.y < 0.07f * k && p.z < -0.12f * k) return white; // muzzle and chin
            return coat(p);
        };
        h.capsule(vec3(0, -0.02f, 0.06f), vec3(0, 0.06f, -0.06f), 0.09f, 0.08f, coat);
        h.ellipsoid(vec3(0, 0.1f, -0.11f) * k, vec3(0.095f, 0.09f, 0.085f) * k, headCol); // round head
        h.ellipsoid(vec3(0, 0.07f, -0.17f) * k, vec3(0.05f, 0.04f, 0.04f) * k, headCol);  // short muzzle
        h.sphere(vec3(0, 0.08f, -0.205f) * k, 0.014f, solid(black), false);
        // Facial ruff: pale side whiskers hanging down, black-barred.
        for (int side = -1; side <= 1; side += 2) {
            const float x = static_cast<float>(side);
            h.ellipsoid(vec3(0.085f * x, 0.05f, -0.1f) * k, vec3(0.04f, 0.06f, 0.035f) * k,
                        [&](vec3 p) { return p.y < 0.02f * k ? black : white; }, true, rotZ(0.3f * x));
            h.sphere(vec3(0.042f * x, 0.13f, -0.18f) * k, 0.013f * k, solid(eye), false);
            // Pointed ears with long black tufts.
            h.ellipsoid(vec3(0.06f * x, 0.2f, -0.08f) * k, vec3(0.03f, 0.05f, 0.012f) * k, [&](vec3 p) { return p.y > 0.22f * k ? black : fur; },
                        true, rotZ(-0.15f * x));
            if (!young) h.capsule(vec3(0.066f * x, 0.225f, -0.08f) * k, vec3(0.07f * x, 0.29f, -0.08f) * k, 0.01f, 0.007f, solid(black), false);
        }
        d.add("head", h.build(), 0, vec3(0, 0.07f, -0.28f) * s);
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        for (int front = 0; front < 2; ++front) {
            const float L = bodyY - 0.03f + (front ? 0.0f : 0.03f); // hind legs longer
            const float lt = young ? 1.4f : 1.0f;
            Sculpt l(sp.modelVoxel, s, vec3(-0.1f, -L - 0.05f, -0.1f), vec3(0.1f, 0.1f, 0.1f));
            l.capsule(vec3(0), vec3(0, -L * 0.5f, front ? 0.01f : 0.04f), 0.055f * lt, 0.035f * lt, coat);
            l.capsule(vec3(0, -L * 0.5f, front ? 0.01f : 0.04f), vec3(0, -L + 0.03f, 0), 0.03f * lt, 0.03f * lt,
                      [&](vec3 p) { return p.x * x < 0 ? white : coat(p); });
            l.ellipsoid(vec3(0, -L + 0.03f, -0.025f), vec3(0.045f, 0.03f, 0.055f) * lt, solid(white)); // snowshoe paws
            const vec3 off = front ? vec3(0.075f * x, -0.04f, -0.2f) : vec3(0.075f * x, -0.04f, 0.19f);
            d.add(front ? (side < 0 ? "leg_fl" : "leg_fr") : (side < 0 ? "leg_hl" : "leg_hr"), l.build(), 0, off * s);
        }
    }
    {
        Sculpt t(sp.modelVoxel, s, vec3(-0.08f, -0.1f, -0.04f), vec3(0.08f, 0.1f, 0.2f));
        t.capsule(vec3(0), vec3(0, -0.04f, 0.14f), 0.04f, 0.035f, [&](vec3 p) { return p.z > 0.1f ? black : coat(p); }); // bobtail, black tip
        d.add("tail", t.build(), 0, vec3(0, 0.06f, 0.28f) * s);
    }
    d.offsetM[0] = vec3(0, bodyY * s, 0);
    d.m.label = young ? "Kaetzchen" : juv ? "Jungluchs" : male ? "Kuder" : "Katze";
}

// ---------------------------------------------------------------------------------------------------------------
// Tawny owl (Strix aluco): stocky, big round head without ear tufts, pale facial disc with a dark rim, large dark
// eyes, mottled and streaked plumage in a rufous-brown and a grey morph. Uses the bird parts and poses.
// ---------------------------------------------------------------------------------------------------------------
void buildOwl(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    [[maybe_unused]] const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    [[maybe_unused]] const float headUp = young ? 1.25f : juv ? 1.08f : 1.0f; // young animals: big heads, short tails and wings
    [[maybe_unused]] const float shorter = young ? 0.6f : juv ? 0.88f : 1.0f;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 0.95f : 1.05f);
    Palette& pal = d.m.palette;
    const vec3 baseC = pickColor(a, "morphs", rng, 0.05f);
    const u16 plum = pal.add(baseC, 0.12f);
    const u16 dark = pal.add(baseC * 0.45f, 0.10f);
    const u16 light = pal.add(glm::mix(baseC, pickColor(a, "pale", rng, 0.03f), 0.6f), 0.08f);
    const u16 disc = pal.add(glm::mix(baseC, pickColor(a, "pale", rng, 0.03f), 0.45f), 0.06f);
    const u16 rim = pal.add(baseC * 0.35f, 0.06f);
    const u16 eye = pal.add(pickColor(a, "eye", rng, 0.0f), 0.02f);
    const u16 beak = pal.add(pickColor(a, "beak", rng, 0.03f), 0.04f);
    const u16 feet = pal.add(pickColor(a, "feet", rng, 0.04f), 0.05f);
    const u16 down = pal.add(pickColor(a, "pale", rng, 0.03f), 0.10f);
    const u64 st = hashCombine(seed, 61);
    // Mottling: dark vertical streaks on the breast, pale spots on the back and wings.
    auto mottled = [&](vec3 p, bool front) -> u16 {
        if (young) return valueNoise3(p * 120.0f, st) > 0.35f ? plum : down; // fluffy fledgling
        if (juv && valueNoise3(p * 70.0f, st + 7) > 0.35f) return down; // last tufts of down
        const float n = valueNoise3(vec3(p.x * 90.0f, p.y * 25.0f, p.z * 90.0f), st);
        if (front) return n > 0.45f ? dark : (n < -0.4f ? plum : light);
        const float m = valueNoise3(p * 110.0f, st + 1);
        return m > 0.5f ? light : (m < -0.45f ? dark : plum);
    };

    const float bodyY = 0.15f;
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.15f), vec3(0.15f));
        b.ellipsoid(vec3(0, 0, 0.005f), vec3(0.085f, 0.11f, 0.075f), [&](vec3 p) { return mottled(p, p.z < -0.02f); }, true, rotX(0.25f));
        d.add("body", b.build(), -1, vec3(0, bodyY * s, 0));
    }
    {
        Sculpt h(sp.modelVoxel, s, vec3(-0.12f), vec3(0.12f));
        const vec3 c(0, 0.06f, -0.005f);
        h.ellipsoid(c, vec3(0.072f, 0.065f, 0.065f), [&](vec3 p) -> u16 {
            const vec3 q = p - c;
            if (q.z < -0.035f) {
                // Facial disc: two pale rings around the eyes, dark rim and a pale "eyebrow" X.
                const float r = std::min(glm::length(vec2(q.x - 0.026f, q.y)), glm::length(vec2(q.x + 0.026f, q.y)));
                if (r > 0.036f && r < 0.044f) return rim;
                if (std::abs(q.x) < 0.007f && q.y > 0.0f) return light;
                return young ? down : disc;
            }
            return mottled(p, false);
        });
        for (int side = -1; side <= 1; side += 2) {
            h.sphere(c + vec3(0.024f * side, 0.006f, -0.058f), 0.011f, solid(eye), false);
        }
        h.capsule(c + vec3(0, -0.012f, -0.06f), c + vec3(0, -0.026f, -0.07f), 0.006f, 0.003f, solid(beak), false);
        d.add("head", h.build(), 0, vec3(0, 0.085f, -0.01f) * s);
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        Sculpt w(sp.modelVoxel, s * (young ? 0.65f : 1.0f), vec3(-0.3f, -0.05f, -0.1f), vec3(0.3f, 0.05f, 0.12f));
        w.ellipsoid(vec3(0.13f * x, 0, 0.02f), vec3(0.14f, 0.012f, 0.07f), [&](vec3 p) -> u16 {
            // Barred flight feathers towards the tip.
            if (std::abs(p.x) > 0.17f || p.z > 0.06f) return std::sin(std::abs(p.x) * 160.0f) > 0.3f ? dark : light;
            return mottled(p, false);
        });
        d.add(side < 0 ? "wing_l" : "wing_r", w.build(), 0, vec3(0.07f * x, 0.035f, -0.01f) * s);
    }
    {
        Sculpt t(sp.modelVoxel, s * shorter, vec3(-0.06f, -0.03f, -0.02f), vec3(0.06f, 0.04f, 0.12f));
        t.fill(vec3(-0.05f, -0.01f, 0.0f), vec3(0.05f, 0.025f, 0.1f), [&](vec3 p) -> u16 {
            const float hw = 0.028f + p.z * 0.15f;
            return (std::abs(p.x) <= hw && std::abs(p.y - p.z * 0.1f) <= 0.006f) ? (std::sin(p.z * 220.0f) > 0.2f ? dark : plum) : u16(0);
        });
        d.add("tail", t.build(), 0, vec3(0, -0.06f, 0.06f) * s);
    }
    {
        Sculpt l(sp.modelVoxel, s, vec3(-0.06f, -0.08f, -0.05f), vec3(0.06f, 0.02f, 0.04f));
        for (int side = -1; side <= 1; side += 2) {
            const float x = 0.03f * side;
            l.capsule(vec3(x, 0, 0), vec3(x, -0.05f, -0.005f), 0.014f, 0.011f, solid(down)); // feathered legs
            l.capsule(vec3(x - 0.008f, -0.055f, -0.004f), vec3(x - 0.01f, -0.057f, -0.03f), 0.004f, 0.003f, solid(feet));
            l.capsule(vec3(x + 0.008f, -0.055f, -0.004f), vec3(x + 0.01f, -0.057f, -0.03f), 0.004f, 0.003f, solid(feet));
        }
        d.add("legs", l.build(), 0, vec3(0, -0.085f, 0.01f) * s);
    }
    d.m.label = (male ? "Maennchen" : "Weibchen");
}

// ---------------------------------------------------------------------------------------------------------------
// Field cricket (Gryllus campestris): shiny black body, big head, golden-yellow wing bases, long antennae, strong
// hind legs; males chirp by rubbing the forewings. Uses the frog parts (hops) and poses.
// ---------------------------------------------------------------------------------------------------------------
void buildCricket(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    [[maybe_unused]] const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    [[maybe_unused]] const float headUp = young ? 1.25f : juv ? 1.08f : 1.0f; // young animals: big heads, short tails and wings
    [[maybe_unused]] const float shorter = young ? 0.6f : juv ? 0.88f : 1.0f;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 0.95f : 1.05f);
    Palette& pal = d.m.palette;
    const u16 body = pal.add(glm::mix(pickColor(a, "body", rng, 0.08f), hexToLinear("#6a5236"), young ? 0.6f : juv ? 0.3f : 0.0f), 0.10f); // nymphs paler
    const u16 wing = pal.add(pickColor(a, "wingBase", rng, 0.08f), 0.08f);
    const u16 leg = pal.add(pickColor(a, "legs", rng, 0.06f), 0.08f);
    (void)seed;
    const float bodyY = 0.006f;
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.03f), vec3(0.03f));
        b.ellipsoid(vec3(0, 0, 0.002f), vec3(0.0045f, 0.004f, 0.011f), solid(body));
        b.sphere(vec3(0, 0.0015f, -0.011f), 0.0045f, solid(body));                                   // head
        if (!young) b.ellipsoid(vec3(0, 0.003f, -0.002f), vec3(0.0042f, 0.0015f, 0.004f) * (juv ? 0.6f : 1.0f), solid(wing), false); // wing bases (nymphs: none or pads)
        for (int side = -1; side <= 1; side += 2) {
            const float x = 0.002f * side;
            b.capsule(vec3(x, 0.003f, -0.014f), vec3(x * 6, 0.006f, -0.03f), 0.0005f, 0.0004f, solid(leg)); // antennae
        }
        if (!male && age == Age::Adult) b.capsule(vec3(0, 0, 0.012f), vec3(0, 0.001f, 0.024f), 0.0006f, 0.0005f, solid(leg)); // ovipositor
        d.add("body", b.build(), -1, vec3(0, bodyY * s, 0));
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        Sculpt h(sp.modelVoxel, s, vec3(-0.02f), vec3(0.02f));
        h.capsule(vec3(0), vec3(0.004f * x, 0.004f, 0.007f), 0.0016f, 0.0011f, solid(body)); // thick femur
        h.capsule(vec3(0.004f * x, 0.004f, 0.007f), vec3(0.005f * x, -0.005f, 0.011f), 0.0007f, 0.0006f, solid(leg));
        d.add(side < 0 ? "leg_hl" : "leg_hr", h.build(), 0, vec3(0.0035f * x, -0.001f, 0.003f) * s);
        Sculpt f(sp.modelVoxel, s, vec3(-0.01f), vec3(0.01f));
        f.capsule(vec3(0), vec3(0.003f * x, -0.005f, -0.002f), 0.0006f, 0.0005f, solid(leg));
        d.add(side < 0 ? "leg_fl" : "leg_fr", f.build(), 0, vec3(0.003f * x, -0.001f, -0.007f) * s);
    }
    d.m.label = male ? "Maennchen" : "Weibchen";
}

// ---------------------------------------------------------------------------------------------------------------
// Mice and voles (wood mouse Apodemus sylvaticus, bank vole Myodes glareolus): one body plan, shape from the
// appearance – wood mouse with big ears and eyes, pointed snout and a tail as long as the body; bank vole rounder,
// blunt snout, small ears half hidden in the fur, short tail, red-brown back. Young are greyer and smaller.
// ---------------------------------------------------------------------------------------------------------------
void buildMouse(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    [[maybe_unused]] const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    [[maybe_unused]] const float headUp = young ? 1.25f : juv ? 1.08f : 1.0f; // young animals: big heads, short tails and wings
    [[maybe_unused]] const float shorter = young ? 0.6f : juv ? 0.88f : 1.0f;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 1.03f : 0.97f);
    const float ear = a.value("ear", 1.0f) * rng.range(0.9f, 1.1f) * (young ? 1.15f : 1.0f);
    const float tailLen = a.value("tail", 1.0f) * rng.range(0.9f, 1.1f);
    const float snout = a.value("snout", 1.0f);
    const float round = a.value("round", 1.0f); // body plumpness (voles rounder)
    Palette& pal = d.m.palette;
    vec3 backC = pickColor(a, "backs", rng, 0.06f);
    backC = glm::mix(backC, vec3(0.16f, 0.15f, 0.14f), young ? 0.65f : juv ? 0.35f : 0.0f); // young ones grey
    const u16 back = pal.add(backC, 0.10f);
    const u16 backDark = pal.add(backC * 0.72f, 0.10f);
    const u16 flank = pal.add(glm::mix(backC, pickColor(a, "belly", rng, 0.03f), 0.35f), 0.08f);
    const u16 belly = pal.add(pickColor(a, "belly", rng, 0.04f), 0.05f);
    const u16 eye = pal.add(pickColor(a, "eye", rng, 0.0f), 0.02f);
    const u16 pink = pal.add(pickColor(a, "skin", rng, 0.04f), 0.05f);
    const u16 tailC = pal.add(glm::mix(backC, pickColor(a, "skin", rng, 0.03f), 0.45f), 0.06f);
    const u64 fs = hashCombine(seed, 91);
    auto coat = [&](vec3 p) -> u16 {
        if (p.y < -0.006f) return belly;
        if (p.y < 0.0f) return flank;
        return valueNoise3(p * 420.0f, fs) > 0.5f ? backDark : back;
    };
    const float bodyY = 0.018f * round;
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.04f), vec3(0.04f));
        b.ellipsoid(vec3(0, 0.002f, 0.004f), vec3(0.016f, 0.015f, 0.036f) * vec3(round, round, 1.0f), coat);
        b.ellipsoid(vec3(0, 0.001f, 0.026f), vec3(0.015f, 0.014f, 0.02f) * vec3(round, round, 1.0f), coat); // haunches
        d.add("body", b.build(), -1, vec3(0, bodyY * s, 0));
    }
    {
        Sculpt h(sp.modelVoxel, s * headUp, vec3(-0.03f, -0.025f, -0.045f), vec3(0.03f, 0.035f, 0.02f));
        auto headCol = [&](vec3 p) -> u16 { return p.y < -0.005f ? belly : coat(p); };
        h.ellipsoid(vec3(0, 0.003f, -0.01f), vec3(0.012f, 0.011f, 0.015f) * vec3(round, 1.0f, 1.0f), headCol);
        h.capsule(vec3(0, 0.001f, -0.018f), vec3(0, -0.002f, -0.018f - 0.012f * snout), 0.0085f, 0.004f, headCol);
        h.sphere(vec3(0, -0.002f, -0.019f - 0.012f * snout), 0.0022f, solid(pink), false); // nose
        for (int side = -1; side <= 1; side += 2) {
            const float x = static_cast<float>(side);
            h.sphere(vec3(0.0085f * x * round, 0.006f, -0.016f), 0.0032f * (snout > 0.9f ? 1.15f : 0.9f), solid(eye), false);
            // Round ears: wood mouse big and pink-rimmed, vole small in the fur.
            h.ellipsoid(vec3(0.008f * x, 0.013f + 0.004f * ear, -0.003f), vec3(0.006f, 0.0065f, 0.0018f) * ear,
                        [&](vec3 p) { return std::abs(p.x) > 0.0095f * ear ? backDark : pink; }, true, rotZ(-0.35f * x));
        }
        d.add("head", h.build(), 0, vec3(0, 0.006f, -0.034f) * s);
    }
    {
        // Thin tail in a low curve behind, one voxel thick at the tip.
        const float L = 0.085f * tailLen;
        Sculpt t(sp.modelVoxel, s * shorter, vec3(-0.05f, -0.03f, -0.01f), vec3(0.05f, 0.02f, 0.11f));
        const vec3 pts[] = {{0, 0, 0}, {0, -0.01f, L * 0.35f}, {0.006f, -0.014f, L * 0.7f}, {0.014f, -0.012f, L}};
        // At least 0.75 model voxels thick, else the thin tail breaks up into dashes at the voxel size.
        const float rMin = 0.75f * sp.modelVoxel / s;
        for (int i = 0; i + 1 < 4; ++i)
            t.capsule(pts[i], pts[i + 1], std::max(0.0028f - 0.0005f * i, rMin), std::max(0.0023f - 0.0005f * i, rMin), solid(tailC));
        d.add("tail", t.build(), 0, vec3(0, -0.002f, 0.042f) * s);
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        Sculpt f(sp.modelVoxel, s, vec3(-0.015f), vec3(0.015f));
        f.capsule(vec3(0), vec3(0, -0.011f, -0.002f), 0.0035f, 0.0025f, coat);
        f.capsule(vec3(0, -0.012f, -0.002f), vec3(0, -0.0125f, -0.007f), 0.0022f, 0.0018f, solid(pink));
        d.add(side < 0 ? "leg_fl" : "leg_fr", f.build(), 0, vec3(0.009f * x, -0.007f, -0.022f) * s);
        Sculpt hl(sp.modelVoxel, s, vec3(-0.02f), vec3(0.02f));
        hl.ellipsoid(vec3(0, -0.002f, 0), vec3(0.006f, 0.008f, 0.009f), coat);
        hl.capsule(vec3(0, -0.012f, 0.003f), vec3(0, -0.0135f, -0.009f), 0.0024f, 0.0018f, solid(pink)); // long hind foot
        d.add(side < 0 ? "leg_hl" : "leg_hr", hl.build(), 0, vec3(0.011f * x, -0.004f, 0.024f) * s);
    }
    d.m.label = (male ? "Maennchen" : "Weibchen");
}

// ---------------------------------------------------------------------------------------------------------------
// Brown hare (Lepus europaeus): long body with strong haunches, long black-tipped ears (own part, laid back when
// pressed flat), large amber eyes high on the head, long hind legs, tail white below and black on top. Coat grizzled
// grey- to rufous-brown, belly white; leverets smaller with shorter ears.
// ---------------------------------------------------------------------------------------------------------------
void buildHare(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    [[maybe_unused]] const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    [[maybe_unused]] const float headUp = young ? 1.25f : juv ? 1.08f : 1.0f; // young animals: big heads, short tails and wings
    [[maybe_unused]] const float shorter = young ? 0.6f : juv ? 0.88f : 1.0f;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 0.98f : 1.03f);
    // Rabbit (D-C55) from the same body: `earLength`, `legLength`, `earTips` (black tips), `tailTop` (colour of the scut's upper side).
    const float earK = rng.range(0.92f, 1.08f) * (young ? 0.7f : juv ? 0.9f : 1.0f) * a.value("earLength", 1.0f);
    const float legK = a.value("legLength", 1.0f);
    const bool earTips = a.value("earTips", true);
    const bool rabbit = a.value("tailTop", std::string("black")) == "fur";
    Palette& pal = d.m.palette;
    const vec3 furC = pickColor(a, "furs", rng, 0.05f);
    const u16 fur = pal.add(furC, 0.12f);
    const u16 furDark = pal.add(furC * 0.62f, 0.12f);
    const u16 furLight = pal.add(glm::mix(furC, vec3(0.7f, 0.62f, 0.5f), 0.4f), 0.10f);
    const u16 belly = pal.add(pickColor(a, "belly", rng, 0.03f), 0.05f);
    const u16 black = pal.add(pickColor(a, "black", rng, 0.05f), 0.05f);
    const u16 eye = pal.add(pickColor(a, "eye", rng, 0.05f), 0.03f);
    const u16 pupil = pal.add(vec3(0.02f), 0.0f);
    const u64 fs = hashCombine(seed, 101);
    auto coat = [&](vec3 p) -> u16 {
        if (p.y < -0.05f) return belly;
        const float n = valueNoise3(p * 90.0f, fs); // grizzled
        return n > 0.42f ? furDark : (n < -0.4f ? furLight : fur);
    };
    auto legCoat = [&](vec3 p) -> u16 { return valueNoise3(p * 90.0f, fs) > 0.42f ? furDark : fur; }; // legs: no belly white
    const float bodyY = 0.21f - 0.19f * (1.0f - legK); // shorter legs: the body sits lower
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.2f), vec3(0.2f, 0.2f, 0.3f));
        b.ellipsoid(vec3(0, 0.0f, -0.07f), vec3(0.075f, 0.085f, 0.15f), coat, true, rotX(0.15f));
        b.ellipsoid(vec3(0, 0.01f, 0.08f), vec3(0.095f, 0.1f, 0.12f), coat); // haunches
        d.add("body", b.build(), -1, vec3(0, bodyY * s, 0));
    }
    int head = -1;
    {
        Sculpt h(sp.modelVoxel, s * headUp, vec3(-0.1f, -0.1f, -0.16f), vec3(0.1f, 0.1f, 0.08f));
        auto headCol = [&](vec3 p) -> u16 { return p.y < -0.025f ? belly : coat(p); };
        h.ellipsoid(vec3(0, 0.0f, -0.045f), vec3(0.052f, 0.056f, 0.072f), headCol);
        h.ellipsoid(vec3(0, -0.012f, -0.105f), vec3(0.034f, 0.035f, 0.034f), [&](vec3 p) { return p.y < -0.02f ? belly : furLight; });
        for (int side = -1; side <= 1; side += 2) {
            const float x = static_cast<float>(side);
            h.sphere(vec3(0.042f * x, 0.016f, -0.06f), 0.013f, solid(eye), false);
            h.sphere(vec3(0.051f * x, 0.016f, -0.063f), 0.006f, solid(pupil), false);
        }
        head = d.add("head", h.build(), 0, vec3(0, 0.07f, -0.2f) * s);
    }
    {
        Sculpt e(sp.modelVoxel, s, vec3(-0.08f, -0.02f, -0.06f), vec3(0.08f, 0.2f, 0.06f));
        const float L = 0.12f * earK;
        for (int side = -1; side <= 1; side += 2) {
            const float x = static_cast<float>(side);
            e.ellipsoid(vec3(0.02f * x, L * 0.5f, 0.0f), vec3(0.016f, L * 0.5f, 0.008f),
                        [&](vec3 p) { return earTips && p.y > L * 0.85f ? black : (std::abs(p.x) < 0.017f && p.z < -0.004f ? furLight : fur); }, true,
                        rotZ(-0.12f * x));
        }
        d.add("ears", e.build(), head, vec3(0, 0.035f, -0.025f) * s * headUp);
    }
    {
        Sculpt t(sp.modelVoxel, s, vec3(-0.05f), vec3(0.05f));
        t.ellipsoid(vec3(0, 0.0f, 0.01f), vec3(0.025f, 0.03f, 0.022f), [&](vec3 p) { return p.z < 0.0f || p.y > 0.012f ? (rabbit ? furDark : black) : belly; });
        d.add("tail", t.build(), 0, vec3(0, 0.05f, 0.19f) * s);
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        Sculpt f(sp.modelVoxel, s, vec3(-0.04f, -0.22f, -0.05f), vec3(0.04f, 0.03f, 0.04f));
        f.capsule(vec3(0), vec3(0, -0.17f * legK, -0.01f), 0.02f, 0.013f, legCoat);
        f.capsule(vec3(0, -0.17f * legK, -0.01f), vec3(0, -0.19f * legK, -0.035f), 0.013f, 0.011f, solid(furLight));
        d.add(side < 0 ? "leg_fl" : "leg_fr", f.build(), 0, vec3(0.04f * x, -0.03f, -0.15f) * s);
        Sculpt h(sp.modelVoxel, s, vec3(-0.06f, -0.22f, -0.15f), vec3(0.06f, 0.06f, 0.1f));
        h.ellipsoid(vec3(0, -0.02f, 0.0f), vec3(0.038f, 0.07f, 0.06f), legCoat);                       // thigh
        h.capsule(vec3(0, -0.06f, 0.03f), vec3(0, -0.18f * legK, 0.06f), 0.022f, 0.016f, legCoat);           // shank
        h.capsule(vec3(0, -0.195f * legK, 0.065f), vec3(0, -0.2f * legK, -0.06f * legK), 0.016f, 0.013f, solid(furLight)); // long foot
        d.add(side < 0 ? "leg_hl" : "leg_hr", h.build(), 0, vec3(0.055f * x, -0.0f, 0.09f) * s);
    }
    d.m.label = male ? "Rammler" : "Haesin";
}

// ---------------------------------------------------------------------------------------------------------------
// Badger (Meles meles): wedge-shaped, low and broad, grizzled silver-grey back, black legs and underside, white
// head with two black stripes from the nose over the eyes to the small white-rimmed ears; strong digging claws.
// Quadruped parts and poses like the deer (heights scale with the body).
// ---------------------------------------------------------------------------------------------------------------
void buildBadger(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    [[maybe_unused]] const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    [[maybe_unused]] const float headUp = young ? 1.25f : juv ? 1.08f : 1.0f; // young animals: big heads, short tails and wings
    [[maybe_unused]] const float shorter = young ? 0.6f : juv ? 0.88f : 1.0f;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 1.05f : 0.96f);
    const float bulk = rng.range(0.92f, 1.1f) * (male ? 1.05f : 1.0f);
    const float stripeK = rng.range(0.75f, 1.2f); // stripe width
    Palette& pal = d.m.palette;
    const vec3 greyC = glm::mix(pickColor(a, "greys", rng, 0.05f), vec3(0.55f, 0.52f, 0.5f), young ? 0.35f : 0.0f);
    const u16 grey = pal.add(greyC, 0.14f);
    const u16 greyDark = pal.add(greyC * 0.6f, 0.12f);
    const u16 greyLight = pal.add(glm::mix(greyC, vec3(0.8f), 0.35f), 0.10f);
    const u16 black = pal.add(pickColor(a, "black", rng, 0.05f), 0.06f);
    const u16 white = pal.add(pickColor(a, "white", rng, 0.03f), 0.05f);
    const u16 claw = pal.add(pickColor(a, "claw", rng, 0.04f), 0.05f);
    const u16 eye = pal.add(vec3(0.02f), 0.0f);
    const u64 fs = hashCombine(seed, 111);
    auto coat = [&](vec3 p) -> u16 {
        if (p.y < -0.05f) return black;
        const float n = valueNoise3(p * 60.0f, fs);
        return n > 0.4f ? greyDark : (n < -0.45f ? greyLight : grey);
    };
    const float bodyY = 0.2f;
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.3f, -0.25f, -0.45f), vec3(0.3f, 0.25f, 0.45f));
        b.ellipsoid(vec3(0, 0.0f, 0.02f), vec3(0.16f * bulk, 0.12f * bulk, 0.3f), coat);
        b.ellipsoid(vec3(0, 0.01f, 0.14f), vec3(0.17f * bulk, 0.125f * bulk, 0.16f), coat); // broad rear
        b.capsule(vec3(0, 0.03f, 0.3f), vec3(0, 0.0f, 0.37f), 0.03f, 0.02f, solid(greyLight)); // short tail
        d.add("body", b.build(), -1, vec3(0, bodyY * s, 0));
    }
    {
        Sculpt h(sp.modelVoxel, s * headUp, vec3(-0.15f, -0.15f, -0.3f), vec3(0.15f, 0.15f, 0.1f));
        auto headCol = [&](vec3 p) -> u16 {
            const float ax = std::abs(p.x);
            // Two black stripes from the snout over the eyes to the ears, white in between and on the cheeks.
            const float c = 0.024f + 0.0f * p.z;
            if (p.y > -0.03f && ax > c * stripeK * 0.6f && ax < c * stripeK * 0.6f + 0.028f * stripeK) return black;
            if (p.y < -0.045f && p.z > -0.12f) return black; // throat
            return white;
        };
        h.capsule(vec3(0, 0.0f, 0.04f), vec3(0, -0.035f, -0.2f), 0.075f * bulk, 0.022f, headCol);
        h.sphere(vec3(0, -0.04f, -0.21f), 0.016f, solid(black), false); // nose
        for (int side = -1; side <= 1; side += 2) {
            const float x = static_cast<float>(side);
            h.sphere(vec3(0.033f * x, 0.02f, -0.1f), 0.009f, solid(eye), false);
            h.ellipsoid(vec3(0.06f * x, 0.055f, 0.02f), vec3(0.022f, 0.017f, 0.01f), [&](vec3 p) { return p.y > 0.066f ? white : black; });
        }
        d.add("head", h.build(), 0, vec3(0, 0.02f, -0.3f) * s);
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        for (int front = 0; front < 2; ++front) {
            const float L = bodyY - 0.02f;
            Sculpt l(sp.modelVoxel, s, vec3(-0.08f, -L - 0.04f, -0.1f), vec3(0.08f, 0.06f, 0.08f));
            l.capsule(vec3(0), vec3(0, -L * 0.85f, 0.0f), 0.05f * bulk, 0.035f, solid(black));
            l.capsule(vec3(0, -L + 0.012f, 0.0f), vec3(0, -L + 0.01f, -0.06f), 0.025f, 0.018f, solid(black));
            if (front) l.capsule(vec3(0, -L + 0.008f, -0.05f), vec3(0, -L + 0.004f, -0.085f), 0.012f, 0.006f, solid(claw));
            const vec3 off = front ? vec3(0.1f * x * bulk, -0.04f, -0.18f) : vec3(0.11f * x * bulk, -0.04f, 0.18f);
            d.add(front ? (side < 0 ? "leg_fl" : "leg_fr") : (side < 0 ? "leg_hl" : "leg_hr"), l.build(), 0, off * s);
        }
    }
    d.m.label = (male ? "Rüde" : "Fähe");
}

// ---------------------------------------------------------------------------------------------------------------
// Eurasian jay (Garrulus glandarius): pinkish-brown body, white rump and black tail, black-and-white wings with the
// blue, black-barred patch on the wing coverts, streaked crown (raised crest when alarmed – head part), black moustache,
// pale eye. Parts like the robin (bird poses), about 2.3 times as large.
// ---------------------------------------------------------------------------------------------------------------
void buildJay(Draft& d, const SpeciesDef& sp, Rng& rng, bool /*male*/, Age age, u64 seed) {
    [[maybe_unused]] const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    [[maybe_unused]] const float headUp = young ? 1.25f : juv ? 1.08f : 1.0f; // young animals: big heads, short tails and wings
    [[maybe_unused]] const float shorter = young ? 0.6f : juv ? 0.88f : 1.0f;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age);
    const float k = 2.3f; // robin -> jay
    const float blueW = rng.range(0.75f, 1.25f); // width of the blue wing patch
    Palette& pal = d.m.palette;
    const vec3 bodyC = glm::mix(pickColor(a, "body", rng, 0.05f), vec3(0.24f, 0.2f, 0.18f), young ? 0.4f : juv ? 0.15f : 0.0f);
    const u16 body = pal.add(bodyC, 0.07f);
    const u16 bodyDark = pal.add(bodyC * 0.8f, 0.07f);
    const u16 white = pal.add(pickColor(a, "white", rng, 0.02f), 0.03f);
    const u16 black = pal.add(pickColor(a, "black", rng, 0.03f), 0.04f);
    const u16 blue = pal.add(pickColor(a, "blue", rng, 0.05f), 0.06f);
    const u16 blueDark = pal.add(pickColor(a, "blue", rng, 0.05f) * 0.35f, 0.05f);
    const u16 crown = pal.add(pickColor(a, "crown", rng, 0.04f), 0.06f);
    const u16 beak = pal.add(pickColor(a, "beak", rng, 0.0f), 0.03f);
    const u16 eye = pal.add(pickColor(a, "eye", rng, 0.03f), 0.02f);
    const u16 legs = pal.add(pickColor(a, "legs", rng, 0.05f), 0.05f);
    const u64 cs = hashCombine(seed, 121);
    const float bodyY = 0.052f * k;
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.06f * k), vec3(0.06f * k));
        b.ellipsoid(vec3(0, 0, 0.004f * k), vec3(0.031f, 0.033f, 0.049f) * k, [&](vec3 p) -> u16 {
            if (p.z > 0.03f * k && p.y < 0.01f * k) return white; // rump
            return p.y < -0.015f * k ? bodyDark : body;
        }, true, rotX(0.35f));
        d.add("body", b.build(), -1, vec3(0, bodyY * s, 0));
    }
    {
        Sculpt h(sp.modelVoxel, s * headUp, vec3(-0.05f * k), vec3(0.05f * k));
        h.sphere(vec3(0, 0.018f, -0.012f) * k, 0.021f * k, [&](vec3 p) -> u16 {
            const vec3 q = p / k;
            if (q.y > 0.028f) return hashToFloat(hash3(static_cast<i64>(p.x * 300), static_cast<i64>(p.z * 300), 0, cs)) > 0.6f ? black : crown;
            if (q.y < 0.012f && q.z < -0.018f && std::abs(q.x) > 0.006f && std::abs(q.x) < 0.017f) return black; // moustache
            if (q.y < 0.008f && q.z < -0.01f) return white;                                                 // throat
            return body;
        });
        // Crest feathers on the back of the crown.
        if (!young) h.ellipsoid(vec3(0, 0.038f, -0.004f) * k, vec3(0.009f, 0.006f, 0.014f) * k, solid(crown), true, rotX(-0.5f));
        for (int side = -1; side <= 1; side += 2) {
            h.sphere(vec3(0.0135f * side, 0.021f, -0.022f) * k, 0.0045f * k, solid(eye), false);
            h.sphere(vec3(0.0165f * side, 0.021f, -0.023f) * k, 0.002f * k, solid(black), false);
        }
        h.capsule(vec3(0, 0.016f, -0.03f) * k, vec3(0, 0.013f, -0.044f) * k, 0.0055f * k, 0.002f * k, solid(beak), false);
        d.add("head", h.build(), 0, vec3(0, 0.028f, -0.03f) * k * s);
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        Sculpt w(sp.modelVoxel, s * (young ? 0.75f : 1.0f), vec3(-0.12f * k, -0.02f * k, -0.05f * k), vec3(0.12f * k, 0.02f * k, 0.06f * k));
        w.ellipsoid(vec3(0.04f * x, 0, 0.01f) * k, vec3(0.045f, 0.0055f, 0.026f) * k, [&](vec3 p) -> u16 {
            const vec3 q = p / k;
            const float out = std::abs(q.x);
            if (out < 0.035f * blueW && q.z < 0.0f) {
                // Blue coverts with fine black bars.
                return std::fmod(std::abs(q.x) * 900.0f, 3.0f) < 0.8f ? blueDark : blue;
            }
            if (out > 0.05f && q.z < 0.02f && out < 0.065f) return white; // white wing patch
            if (out > 0.04f || q.z > 0.018f) return black;                  // flight feathers
            return body;
        });
        d.add(side < 0 ? "wing_l" : "wing_r", w.build(), 0, vec3(0.027f * x, 0.012f, -0.01f) * k * s);
    }
    {
        Sculpt t(sp.modelVoxel, s * (young ? 0.5f : 1.0f), vec3(-0.03f, -0.02f, -0.01f) * k, vec3(0.03f, 0.03f, 0.075f) * k);
        t.fill(vec3(-0.02f, -0.006f, 0.0f) * k, vec3(0.02f, 0.012f, 0.065f) * k, [&](vec3 p) -> u16 {
            const vec3 q = p / k;
            const float hw = 0.009f + q.z * 0.08f;
            const float y = q.z * 0.06f;
            return (std::abs(q.x) <= hw && std::abs(q.y - y) <= 0.0035f) ? black : u16(0);
        });
        d.add("tail", t.build(), 0, vec3(0, 0.004f, 0.045f) * k * s);
    }
    {
        Sculpt l(sp.modelVoxel, s, vec3(-0.03f, -0.04f, -0.02f) * k, vec3(0.03f, 0.01f, 0.02f) * k);
        for (int side = -1; side <= 1; side += 2) {
            const float x = 0.008f * side * k;
            l.capsule(vec3(x, 0, 0), vec3(x, -0.028f * k, 0.002f * k), 0.0028f * k, 0.0022f * k, solid(legs));
            l.capsule(vec3(x, -0.03f * k, 0.004f * k), vec3(x, -0.031f * k, -0.012f * k), 0.0018f * k, 0.0015f * k, solid(legs));
        }
        d.add("legs", l.build(), 0, vec3(0, -0.022f, 0.004f) * k * s);
    }
    d.m.label = "Altvogel";
}

// ---------------------------------------------------------------------------------------------------------------
// Generic bird of the robin layout, scaled by k, colored by functions of the unscaled (robin-sized) position q.
// Parts: body, head, wing_l/r (spread along x, the pose folds them), tail, legs – the bird poses work unchanged.
// ---------------------------------------------------------------------------------------------------------------
struct BirdShape {
    float k = 1.0f;          // robin -> this bird
    vec3 bodyR{0.031f, 0.033f, 0.049f};
    float headSize = 1.0f;
    float wingLen = 1.0f;    // wing span factor
    float tailLen = 1.0f, tailWidth = 1.0f;
    float beakLen = 1.0f, beakThick = 1.0f, beakHook = 0.0f, legThick = 1.0f;
    std::function<u16(vec3)> body, head, wing, tail;
    u16 beak = 0, eye = 0, legs = 0;
};

void buildBirdShape(Draft& d, const SpeciesDef& sp, float s, const BirdShape& b) {
    const float k = b.k;
    const float bodyY = 0.052f * k;
    {
        Sculpt sc(sp.modelVoxel, s, vec3(-0.07f * k), vec3(0.07f * k));
        sc.ellipsoid(vec3(0, 0, 0.004f) * k, b.bodyR * k, [&](vec3 p) { return b.body(p / k); }, true, rotX(0.35f));
        d.add("body", sc.build(), -1, vec3(0, bodyY * s, 0));
    }
    {
        Sculpt h(sp.modelVoxel, s * b.headSize, vec3(-0.06f * k), vec3(0.06f * k));
        h.sphere(vec3(0, 0.018f, -0.012f) * k, 0.021f * k, [&](vec3 p) { return b.head(p / k); });
        for (int side = -1; side <= 1; side += 2) h.sphere(vec3(0.0135f * side, 0.021f, -0.022f) * k, 0.0045f * k, solid(b.eye), false);
        const vec3 tip = vec3(0, 0.014f - 0.004f * b.beakHook, -0.03f - 0.016f * b.beakLen) * k;
        h.capsule(vec3(0, 0.016f, -0.03f) * k, tip, 0.0045f * k * b.beakThick, 0.0014f * k, solid(b.beak), false);
        if (b.beakHook > 0) h.capsule(tip, tip + vec3(0, -0.006f * b.beakHook, 0.002f) * k, 0.0016f * k, 0.001f * k, solid(b.beak), false);
        d.add("head", h.build(), 0, vec3(0, 0.028f, -0.03f) * k * s);
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        const float L = b.wingLen;
        Sculpt w(sp.modelVoxel, s, vec3(-0.13f * L, -0.02f, -0.05f) * k, vec3(0.13f * L, 0.02f, 0.06f) * k);
        w.ellipsoid(vec3(0.04f * x * L, 0, 0.01f) * k, vec3(0.045f * L, 0.0055f, 0.026f) * k, [&](vec3 p) {
            vec3 q = p / k;
            q.x /= L;
            return b.wing(q);
        });
        d.add(side < 0 ? "wing_l" : "wing_r", w.build(), 0, vec3(0.027f * x, 0.012f, -0.01f) * k * s);
    }
    {
        const float TL = 0.06f * b.tailLen;
        Sculpt t(sp.modelVoxel, s, vec3(-0.03f, -0.02f, -0.01f) * k, vec3(0.03f, 0.03f, TL + 0.015f) * k);
        t.fill(vec3(-0.025f, -0.006f, 0.0f) * k, vec3(0.025f, 0.012f, TL) * k, [&](vec3 p) -> u16 {
            const vec3 q = p / k;
            const float hw = (0.009f + q.z * 0.1f) * b.tailWidth;
            const float y = q.z * 0.06f;
            return (std::abs(q.x) <= hw && std::abs(q.y - y) <= 0.0035f) ? b.tail(vec3(q.x, q.y, q.z / b.tailLen)) : u16(0);
        });
        d.add("tail", t.build(), 0, vec3(0, 0.004f, 0.045f) * k * s);
    }
    {
        Sculpt l(sp.modelVoxel, s, vec3(-0.03f, -0.04f, -0.02f) * k, vec3(0.03f, 0.01f, 0.02f) * k);
        for (int side = -1; side <= 1; side += 2) {
            const float x = 0.008f * side * k;
            l.capsule(vec3(x, 0, 0), vec3(x, -0.028f * k, 0.002f * k), 0.0028f * k * b.legThick, 0.0022f * k * b.legThick, solid(b.legs));
            l.capsule(vec3(x, -0.03f * k, 0.004f * k), vec3(x, -0.031f * k, -0.012f * k), 0.0018f * k * b.legThick, 0.0015f * k * b.legThick, solid(b.legs));
        }
        d.add("legs", l.build(), 0, vec3(0, -0.022f, 0.004f) * k * s);
    }
}

// Great spotted woodpecker (Dendrocopos major): black back with big white shoulder patches, white-barred black wings,
// white cheeks framed by a black stripe, buff-white underside, red vent; males with a red nape patch, juveniles with
// a red crown. Long chisel beak, stiff black tail as a prop.
void buildWoodpecker(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    [[maybe_unused]] const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    [[maybe_unused]] const float headUp = young ? 1.25f : juv ? 1.08f : 1.0f; // young animals: big heads, short tails and wings
    [[maybe_unused]] const float shorter = young ? 0.6f : juv ? 0.88f : 1.0f;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age);
    const bool imm = age != Age::Adult;
    Palette& pal = d.m.palette;
    const u16 black = pal.add(pickColor(a, "black", rng, 0.03f), 0.04f);
    const u16 white = pal.add(pickColor(a, "white", rng, 0.03f), 0.03f);
    const u16 under = pal.add(pickColor(a, "under", rng, 0.04f), 0.05f);
    const u16 red = pal.add(pickColor(a, "red", rng, 0.05f), 0.05f);
    (void)seed;
    BirdShape b;
    b.k = 1.6f;
    b.bodyR = vec3(0.028f, 0.031f, 0.052f);
    b.headSize = headUp;
    b.beakLen = young ? 0.9f : 1.5f;
    b.beakThick = 1.15f;
    b.tailLen = 1.1f * shorter;
    b.wingLen = young ? 0.75f : 1.0f;
    b.beak = pal.add(pickColor(a, "beak", rng, 0.03f), 0.03f);
    b.eye = pal.add(pickColor(a, "eye", rng, 0.03f), 0.02f);
    b.legs = pal.add(pickColor(a, "legs", rng, 0.04f), 0.04f);
    b.body = [&](vec3 q) -> u16 {
        if (q.y > 0.012f || q.z > 0.025f) return (std::abs(q.x) > 0.016f && q.z < 0.015f && q.y > 0.0f) ? white : black; // shoulder patches
        if (q.z > 0.02f && q.y < -0.01f) return red;                                                                     // vent
        return under;
    };
    b.head = [&, male, imm](vec3 q) -> u16 {
        if (q.y > 0.03f) return imm ? red : black;                       // crown
        if (q.y > 0.022f && q.z > 0.0f) return (male && !imm) ? red : black; // nape
        if (q.z < -0.012f && q.y < 0.026f && q.y > 0.006f) return std::abs(q.x) > 0.012f && q.y < 0.014f ? black : white; // cheek, moustache
        return q.y < 0.01f ? under : black;
    };
    b.wing = [&](vec3 q) -> u16 { return std::fmod(std::abs(q.x) * 700.0f + q.z * 300.0f, 3.0f) < 0.9f && std::abs(q.x) > 0.03f ? white : black; };
    b.tail = [&](vec3) -> u16 { return black; };
    buildBirdShape(d, sp, s, b);
    d.m.label = (male ? "Maennchen" : "Weibchen");
}

// Common buzzard (Buteo buteo): broad wings, short banded tail, hooked beak with yellow cere and yellow feet; plumage
// very variable from almost white to dark brown, mostly brown with a pale band across the breast.
void buildBuzzard(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    [[maybe_unused]] const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    [[maybe_unused]] const float headUp = young ? 1.25f : juv ? 1.08f : 1.0f; // young animals: big heads, short tails and wings
    [[maybe_unused]] const float shorter = young ? 0.6f : juv ? 0.88f : 1.0f;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * (male ? 0.93f : 1.05f) * sp.ageScale(age);
    Palette& pal = d.m.palette;
    const float pale = rng.uniform(); // morph: 0 dark .. 1 pale
    const vec3 darkC = pickColor(a, "brown", rng, 0.05f);
    const vec3 lightC = pickColor(a, "pale", rng, 0.03f);
    const vec3 mainC = young ? glm::mix(lightC, vec3(0.5f, 0.48f, 0.46f), 0.3f) : glm::mix(darkC, lightC, pale * pale * 0.8f); // chick: pale down
    const u16 main = pal.add(mainC, 0.10f);
    const u16 dark = pal.add(mainC * 0.6f, 0.08f);
    const u16 light = pal.add(glm::mix(mainC, lightC, 0.7f), 0.07f);
    const u16 band = pal.add(glm::mix(lightC, mainC, juv ? 0.75f : 0.2f), 0.06f); // juveniles: streaked, no clear band
    const u16 cere = pal.add(pickColor(a, "yellow", rng, 0.04f), 0.04f);
    const u64 fs = hashCombine(seed, 131);
    BirdShape b;
    b.k = 3.6f;
    b.bodyR = vec3(0.033f, 0.034f, 0.05f);
    b.headSize = headUp;
    b.wingLen = young ? 0.75f : 1.45f;
    b.tailLen = 0.85f * shorter;
    b.tailWidth = 1.2f;
    b.beakLen = 0.65f;
    b.beakThick = 1.2f;
    b.beakHook = 1.0f;
    b.beak = pal.add(pickColor(a, "beak", rng, 0.03f), 0.03f);
    b.eye = pal.add(pickColor(a, "eye", rng, 0.04f), 0.02f);
    b.legs = cere;
    auto mottle = [&](vec3 q, u16 base) -> u16 { return valueNoise3(q * 900.0f, fs) > 0.35f ? dark : base; };
    b.body = [&](vec3 q) -> u16 {
        if (q.y < 0.005f && q.z < -0.01f && q.y > -0.012f) return band; // pale breast band
        if (q.y < -0.012f) return mottle(q, light);
        return mottle(q, main);
    };
    b.head = [&](vec3 q) -> u16 {
        if (q.z < -0.028f && q.y < 0.02f && q.y > 0.012f) return cere;
        return q.y < 0.01f ? mottle(q, light) : mottle(q, main);
    };
    b.wing = [&](vec3 q) -> u16 {
        if (std::abs(q.x) > 0.07f) return dark;                       // dark primaries
        if (q.y < 0.0f) return std::abs(q.x) > 0.035f ? light : main; // pale underwing
        return mottle(q, main);
    };
    b.tail = [&](vec3 q) -> u16 { return std::fmod(q.z * 200.0f, 1.0f) < 0.3f ? dark : main; }; // barred
    buildBirdShape(d, sp, s, b);
    d.m.label = (male ? "Terzel" : "Weibchen");
}

// ---------------------------------------------------------------------------------------------------------------
// Northern gannet (Morus bassanus, D-C51): a big seabird, about 95 cm long with 1.75 m wings, cigar-shaped body, long
// narrow wings and a pointed tail, a dagger bill without a hook. Adults white with a buff-yellow head and nape and black
// wing tips, blue-grey bill, pale eye in a black ring; juveniles dark grey-brown with white dots; chicks white down.
// ---------------------------------------------------------------------------------------------------------------
void buildGannet(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age);
    Palette& pal = d.m.palette;
    const vec3 whiteC = young ? pickColor(a, "down", rng, 0.02f, "#f2f0ea") : pickColor(a, "white", rng, 0.02f);
    const u16 white = pal.add(whiteC, 0.04f);
    const u16 shade = pal.add(whiteC * 0.9f, 0.04f);
    const u16 buff = pal.add(young ? whiteC : pickColor(a, "head", rng, 0.04f), 0.05f);
    const u16 black = pal.add(pickColor(a, "black", rng, 0.03f), 0.04f);
    const u16 brown = pal.add(pickColor(a, "juvenile", rng, 0.05f), 0.08f);
    const u16 dot = pal.add(pickColor(a, "dot", rng, 0.03f, "#e8e4da"), 0.04f);
    const u64 fs = hashCombine(seed, 191);
    BirdShape b;
    b.k = 5.4f;
    b.bodyR = vec3(0.024f, 0.022f, 0.06f);
    b.headSize = young ? 1.15f : 0.68f;
    b.wingLen = young ? 0.55f : 1.55f;
    b.tailLen = young ? 0.4f : 1.1f;
    b.tailWidth = 0.6f;
    b.beakLen = young ? 0.8f : 1.9f;
    b.beakThick = 1.0f;
    b.beakHook = 0.0f;
    b.beak = pal.add(pickColor(a, "bill", rng, 0.03f), 0.03f);
    b.eye = pal.add(pickColor(a, "eye", rng, 0.03f), 0.02f);
    b.legs = pal.add(pickColor(a, "legs", rng, 0.03f), 0.03f);
    auto dots = [&](vec3 q, u16 base) -> u16 { return valueNoise3(q * 1400.0f, fs) > 0.62f ? dot : base; };
    b.body = [&](vec3 q) -> u16 {
        if (juv) return q.y < -0.01f ? dots(q, shade) : dots(q, brown);
        return q.y < -0.012f ? shade : white;
    };
    b.head = [&](vec3 q) -> u16 {
        if (!young && q.z < -0.03f && q.y > 0.012f && q.y < 0.02f && std::abs(q.x) > 0.008f) return black; // bare skin at the bill
        if (juv) return dots(q, brown);
        return q.y > 0.006f || q.z > 0.0f ? buff : white; // buff crown and nape
    };
    b.wing = [&](vec3 q) -> u16 {
        if (young) return white;
        if (juv) return std::abs(q.x) > 0.06f ? black : dots(q, brown);
        return std::abs(q.x) > 0.055f ? black : q.y < 0.0f ? shade : white; // black hand
    };
    b.tail = [&](vec3 q) -> u16 { return juv ? brown : white; };
    buildBirdShape(d, sp, s, b);
    d.m.label = young ? "Dunenjunges" : juv ? "Jungvogel" : male ? "Maennchen" : "Weibchen";
}

// ---------------------------------------------------------------------------------------------------------------
// Common kestrel (Falco tinnunculus, D-C39): a slim falcon a little smaller than a pigeon in body, long narrow pointed
// wings and a long tail, robin layout (buildBirdShape). Male with blue-grey head and tail (black band before the pale
// tip), rufous back with small black spots, buff breast with dark streaks; female rufous brown barred all over, tail
// barred too. Both with a dark moustache stripe, yellow cere, eye ring and feet, black wing tips. Juveniles like the
// female, more streaked; chicks white down.
// ---------------------------------------------------------------------------------------------------------------
void buildKestrel(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    const bool grey = male && !young && !juv;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * (male ? 0.95f : 1.04f) * sp.ageScale(age);
    Palette& pal = d.m.palette;
    const vec3 downC = pickColor(a, "down", rng, 0.03f, "#e8e4dc");
    const u16 rufous = pal.add(young ? downC : pickColor(a, "rufous", rng, 0.05f), 0.08f);
    const u16 spot = pal.add(pickColor(a, "spot", rng, 0.05f), 0.06f);
    const u16 buff = pal.add(young ? downC * 0.95f : pickColor(a, "buff", rng, 0.04f), 0.06f);
    const u16 greyC = pal.add(young ? downC : grey ? pickColor(a, "grey", rng, 0.04f) : pickColor(a, "rufous", rng, 0.05f) * 0.9f, 0.06f);
    const u16 tip = pal.add(pickColor(a, "tip", rng, 0.04f), 0.05f);
    const u16 yellow = pal.add(pickColor(a, "yellow", rng, 0.04f), 0.04f);
    const u64 fs = hashCombine(seed, 177);
    BirdShape b;
    b.k = 2.3f;
    b.bodyR = vec3(0.029f, 0.031f, 0.05f);
    b.headSize = young ? 1.25f : juv ? 1.06f : 1.0f;
    b.wingLen = young ? 0.6f : 1.35f;
    b.tailLen = young ? 0.5f : juv ? 1.25f : 1.45f;
    b.tailWidth = 0.9f;
    b.beakLen = 0.55f;
    b.beakThick = 1.1f;
    b.beakHook = 1.0f;
    b.beak = pal.add(pickColor(a, "beak", rng, 0.03f), 0.03f);
    b.eye = pal.add(pickColor(a, "eye", rng, 0.03f), 0.02f);
    b.legs = yellow;
    auto dots = [&](vec3 q, float f, float t, u16 base) -> u16 { return !young && valueNoise3(q * f, fs) > t ? spot : base; };
    b.body = [&](vec3 q) -> u16 {
        if (q.y < -0.004f) return dots(q, 1200.0f, juv || !male ? 0.45f : 0.55f, buff); // streaked breast
        return dots(q, 1000.0f, grey ? 0.55f : 0.4f, rufous);                         // spotted (male) or barred back
    };
    b.head = [&](vec3 q) -> u16 {
        if (q.z < -0.028f && q.y < 0.02f && q.y > 0.012f) return yellow;                    // cere
        if (!young && q.y < 0.012f && q.y > 0.0f && std::abs(q.x) > 0.012f && q.z < -0.012f) return spot; // moustache
        if (q.y < 0.004f) return buff;
        return grey ? greyC : dots(q, 1400.0f, 0.5f, rufous);
    };
    b.wing = [&](vec3 q) -> u16 {
        if (std::abs(q.x) > 0.075f) return young ? rufous : tip;             // black wing tips
        if (q.y < 0.0f) return dots(q, 1500.0f, 0.55f, buff);                 // pale underwing
        return dots(q, 1000.0f, grey ? 0.5f : 0.35f, rufous);
    };
    b.tail = [&](vec3 q) -> u16 {
        if (young) return rufous;
        const float u = q.z;                                                  // tip is at the largest z
        if (grey) return u > 0.075f ? buff : u > 0.062f ? tip : greyC;        // grey with a black band before the pale tip
        return std::fmod(q.z * 220.0f, 1.0f) < 0.3f ? tip : u > 0.075f ? buff : rufous; // barred
    };
    buildBirdShape(d, sp, s, b);
    d.m.label = male ? "Maennchen" : "Weibchen";
}

// ---------------------------------------------------------------------------------------------------------------
// Mallard (Anas platyrhynchos): boat-shaped body, upright neck, broad flat bill, short legs set far back. Drake with
// bottle-green head, white collar, chestnut breast, grey flanks and black rump; duck mottled brown with a dark eye
// stripe; both with the blue, white-edged wing patch. Ducklings yellow below, dark brown above. Bird parts and poses.
// ---------------------------------------------------------------------------------------------------------------
void buildDuck(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    [[maybe_unused]] const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    [[maybe_unused]] const float headUp = young ? 1.25f : juv ? 1.08f : 1.0f; // young animals: big heads, short tails and wings
    [[maybe_unused]] const float shorter = young ? 0.6f : juv ? 0.88f : 1.0f;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 1.03f : 0.96f);
    const bool drake = male && age == Age::Adult;
    Palette& pal = d.m.palette;
    const vec3 brownC = pickColor(a, "brown", rng, 0.06f);
    const u16 brown = pal.add(brownC, 0.10f);
    const u16 brownDark = pal.add(brownC * 0.45f, 0.08f);
    const u16 brownLight = pal.add(glm::mix(brownC, vec3(0.6f, 0.5f, 0.36f), 0.45f), 0.08f);
    const u16 green = pal.add(pickColor(a, "green", rng, 0.06f), 0.10f);
    const u16 white = pal.add(pickColor(a, "white", rng, 0.02f), 0.03f);
    const u16 breast = pal.add(pickColor(a, "breast", rng, 0.08f), 0.08f);
    const u16 flank = pal.add(pickColor(a, "flank", rng, 0.05f), 0.05f);
    const u16 back = pal.add(pickColor(a, "back", rng, 0.06f), 0.07f);
    const u16 black = pal.add(pickColor(a, "black", rng, 0.03f), 0.04f);
    const u16 blue = pal.add(pickColor(a, "speculum", rng, 0.06f), 0.05f);
    const u16 bill = pal.add(pickColor(a, drake ? "bill" : "billFemale", rng, 0.05f), 0.05f);
    const u16 legs = pal.add(pickColor(a, "legs", rng, 0.05f), 0.05f);
    const u16 eye = pal.add(vec3(0.015f), 0.0f);
    const u16 down = pal.add(pickColor(a, "duckling", rng, 0.05f), 0.06f);
    const u16 downDark = pal.add(pickColor(a, "ducklingDark", rng, 0.05f), 0.08f);
    const u64 fs = hashCombine(seed, 141);
    auto mottled = [&](vec3 p) -> u16 {
        const float n = valueNoise3(p * vec3(75.0f, 75.0f, 45.0f), fs); // dark feather centers with pale edges
        return n > 0.25f ? brownDark : (n < -0.4f ? brownLight : brown);
    };
    const float bodyY = 0.13f;
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.12f, -0.1f, -0.22f), vec3(0.12f, 0.12f, 0.24f));
        auto col = [&](vec3 p) -> u16 {
            if (young) return p.y > 0.025f ? downDark : down;
            if (!drake) return mottled(p);
            if (p.z > 0.13f) return black;                 // rump
            if (p.z < -0.07f && p.y < 0.055f) return breast;
            return p.y > 0.035f ? back : flank;
        };
        b.ellipsoid(vec3(0, 0, -0.01f), vec3(0.083f, 0.072f, 0.165f), col, true, rotX(-0.06f));
        b.ellipsoid(vec3(0, 0.015f, 0.12f), vec3(0.055f, 0.045f, 0.085f), col); // tapering stern
        d.add("body", b.build(), -1, vec3(0, bodyY * s, 0));
    }
    {
        const float big = young ? 1.35f : juv ? 1.08f : 1.0f; // ducklings: big heads, short necks
        const float neck = young ? 0.55f : juv ? 0.85f : 1.0f;
        const vec3 top = vec3(0, 0.125f * neck, -0.03f);
        Sculpt h(sp.modelVoxel, s, vec3(-0.07f, -0.06f, -0.17f), vec3(0.07f, 0.23f, 0.06f));
        auto neckCol = [&](vec3 p) -> u16 {
            if (young) return p.z > -0.01f ? downDark : down;
            if (!drake) return mottled(p);
            if (p.y < 0.025f) return breast;
            return p.y < 0.043f ? white : green; // collar
        };
        auto headCol = [&](vec3 p) -> u16 {
            const vec3 q = (p - top) / big;
            if (drake) return green;
            if (q.y > 0.022f) return young ? downDark : brownDark;                        // crown
            if (std::abs(q.y - 0.006f) < 0.006f) return young ? downDark : brownDark;     // eye stripe
            return young ? down : brownLight;
        };
        h.capsule(vec3(0, -0.02f, 0.01f), top, 0.042f, 0.027f, neckCol);
        h.ellipsoid(top + vec3(0, 0.012f, -0.012f) * big, vec3(0.031f, 0.033f, 0.042f) * big, headCol, false);
        h.ellipsoid(top + vec3(0, 0.0f, -0.072f) * big, vec3(0.018f, 0.0085f, 0.036f) * big, solid(bill)); // broad flat bill
        for (int side = -1; side <= 1; side += 2) h.sphere(top + vec3(0.028f * side, 0.018f, -0.027f) * big, 0.0065f * big, solid(eye), false);
        d.add("head", h.build(), 0, vec3(0, 0.03f, -0.13f) * s);
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        const float L = young ? 0.35f : juv ? 0.7f : 1.0f; // ducklings: stubs
        Sculpt w(sp.modelVoxel, s, vec3(-0.32f, -0.03f, -0.09f), vec3(0.32f, 0.03f, 0.12f));
        w.ellipsoid(vec3(0.13f * x * L, 0, 0.015f), vec3(0.145f * L, 0.013f, 0.06f), [&](vec3 p) -> u16 {
            if (young) return downDark;
            const float out = std::abs(p.x);
            if (p.z > 0.028f && out > 0.05f && out < 0.15f) return p.z > 0.055f || out < 0.06f || out > 0.14f ? white : blue; // speculum
            if (out > 0.17f) return brownDark; // primaries
            return drake ? back : mottled(p);
        });
        d.add(side < 0 ? "wing_l" : "wing_r", w.build(), 0, vec3(0.072f * x, 0.028f, -0.075f) * s);
    }
    {
        Sculpt t(sp.modelVoxel, s, vec3(-0.06f, -0.03f, -0.02f), vec3(0.06f, 0.06f, 0.12f));
        t.ellipsoid(vec3(0, 0.008f, 0.03f), vec3(0.036f, 0.01f, 0.05f) * (young ? 0.6f : 1.0f),
                    [&](vec3 p) -> u16 { return young ? downDark : drake ? (std::abs(p.x) < 0.012f ? black : white) : mottled(p); });
        if (drake) t.capsule(vec3(0, 0.015f, 0.02f), vec3(0, 0.04f, 0.035f), 0.007f, 0.005f, solid(black)); // curled feathers
        d.add("tail", t.build(), 0, vec3(0, 0.025f, 0.17f) * s);
    }
    {
        Sculpt l(sp.modelVoxel, s, vec3(-0.08f, -0.1f, -0.09f), vec3(0.08f, 0.02f, 0.05f));
        for (int side = -1; side <= 1; side += 2) {
            const float x = 0.038f * side;
            const float r = std::max(0.009f, 0.75f * sp.modelVoxel / s); // ducklings: thin legs would break up
            l.capsule(vec3(x, 0.01f, 0), vec3(x, -0.062f, 0.0f), std::max(0.012f, r), r, solid(legs));
            l.ellipsoid(vec3(x * 1.1f, -0.068f, -0.025f), vec3(0.022f, 0.006f, 0.035f), solid(legs)); // webbed feet
        }
        d.add("legs", l.build(), 0, vec3(0, -0.056f, 0.03f) * s);
    }
    d.m.label = (male ? "Erpel" : "Ente");
}

// ---------------------------------------------------------------------------------------------------------------
// Grey heron (Ardea cinerea): long legs with knees, S-shaped neck in two parts, dagger beak, broad grey wings folded
// in two, black shoulder patch and eye stripe with a long crest. Juveniles: grey crown, no crest, dull beak. Chicks:
// grey down with a scruffy crown, short beak, sitting in a nest of sticks (part "nest").
// ---------------------------------------------------------------------------------------------------------------
void buildHeron(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 1.03f : 0.97f);
    Palette& pal = d.m.palette;
    const vec3 greyC = pickColor(a, "grey", rng, 0.05f);
    const u16 grey = pal.add(greyC, 0.05f);
    const u16 greyLight = pal.add(glm::mix(greyC, vec3(0.75f), 0.35f), 0.04f);
    const u16 greyDark = pal.add(greyC * 0.45f, 0.06f);
    const u16 white = pal.add(pickColor(a, "white", rng, 0.02f), 0.03f);
    const u16 black = pal.add(pickColor(a, "black", rng, 0.03f), 0.04f);
    const u16 beak = pal.add(pickColor(a, juv || young ? "beakYoung" : "beak", rng, 0.06f), 0.05f);
    const u16 legC = pal.add(pickColor(a, "legs", rng, 0.05f), 0.05f);
    const u16 iris = pal.add(pickColor(a, "eye", rng, 0.03f), 0.02f);
    const u16 down = pal.add(pickColor(a, "down", rng, 0.05f), 0.08f);
    const u64 fs = hashCombine(seed, 151);
    const float legK = young ? 0.45f : 1.0f, neckK = young ? 0.6f : juv ? 0.95f : 1.0f, headK = young ? 1.35f : 1.0f;
    const float thin = 0.75f * sp.modelVoxel / s; // thinnest part that stays connected
    const float thigh = 0.21f * legK, shank = 0.25f * legK;
    const float bodyY = young ? 0.24f : thigh + shank + 0.045f;
    int body;
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.12f, -0.16f, -0.24f), vec3(0.12f, 0.16f, 0.26f));
        b.ellipsoid(vec3(0), vec3(0.078f, 0.085f, 0.175f), [&](vec3 p) -> u16 {
            if (young) return down;
            if (p.y < -0.02f) return std::abs(p.x) < 0.022f && p.z < 0.02f && valueNoise3(p * 60.0f, fs) > 0.0f ? greyDark : white; // streaked breast
            if (p.z < -0.09f && std::abs(p.x) > 0.035f) return juv ? greyDark : black;                                             // shoulder patch
            return grey;
        }, true, rotX(0.3f));
        body = d.add("body", b.build(), -1, vec3(0, bodyY * s, 0));
    }
    // Neck: a lower and an upper part (S-curve in the poses), the head level on top.
    const float n1 = 0.19f * neckK, n2 = 0.17f * neckK;
    auto neckCol = [&](vec3 p) -> u16 {
        if (young) return down;
        if (p.z < -0.012f && std::abs(p.x) < 0.012f) return valueNoise3(p * 70.0f, fs) > -0.1f ? black : white; // rows of streaks in front
        return juv ? grey : greyLight;
    };
    Sculpt k1(sp.modelVoxel, s, vec3(-0.06f, -0.05f, -0.06f), vec3(0.06f, 0.26f, 0.06f));
    k1.capsule(vec3(0, -0.02f, 0), vec3(0, n1, 0), 0.036f, 0.023f, neckCol);
    const int neck = d.add("neck", k1.build(), body, vec3(0, 0.055f, -0.135f) * s);
    Sculpt k2(sp.modelVoxel, s, vec3(-0.05f, -0.04f, -0.05f), vec3(0.05f, 0.24f, 0.05f));
    k2.capsule(vec3(0), vec3(0, n2, 0), 0.023f, 0.019f, neckCol);
    const int neck2 = d.add("neck2", k2.build(), neck, vec3(0, n1, 0) * s);
    {
        Sculpt h(sp.modelVoxel, s, vec3(-0.06f, -0.08f, -0.24f), vec3(0.06f, 0.08f, 0.18f));
        h.ellipsoid(vec3(0, 0.008f, -0.02f) * headK, vec3(0.024f, 0.026f, 0.045f) * headK, [&](vec3 p) -> u16 {
            const vec3 q = p / headK;
            if (young) return down;
            if (juv) return q.y > 0.012f ? greyDark : greyLight;
            return q.y > 0.01f && std::abs(q.x) > 0.009f ? black : white; // white crown between the black stripes
        });
        const float bl = young ? 0.55f : juv ? 0.92f : 1.0f;
        h.capsule(vec3(0, 0.002f, -0.055f) * headK, vec3(0, -0.004f, -0.055f - 0.13f * bl) * headK, 0.013f * headK, std::max(0.005f, thin), solid(beak));
        for (int side = -1; side <= 1; side += 2) h.sphere(vec3(0.021f * side, 0.008f, -0.038f) * headK, std::max(0.0065f, thin), solid(iris), false);
        if (age == Age::Adult) h.capsule(vec3(0, 0.014f, 0.02f), vec3(0, -0.03f, 0.13f), std::max(0.008f, thin), std::max(0.004f, thin), solid(black)); // crest plumes
        if (young) // scruffy down on the crown
            for (int k = 0; k < 7; ++k)
                h.capsule(vec3(0, 0.03f, -0.02f) * headK, vec3(rng.range(-0.03f, 0.03f), rng.range(0.04f, 0.055f), rng.range(-0.045f, 0.03f)) * headK, 0.007f, 0.005f, solid(down));
        d.add("head", h.build(), neck2, vec3(0, n2, 0) * s);
    }
    // Wings in two parts: arm (grey) and hand (black flight feathers), the hand folds back over the arm.
    const float W = young ? 0.32f : juv ? 0.94f : 1.0f;
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        Sculpt w(sp.modelVoxel, s, vec3(-0.44f, -0.04f, -0.1f), vec3(0.44f, 0.04f, 0.2f));
        w.ellipsoid(vec3(0.18f * x * W, 0, 0.045f * W), vec3(0.27f * W, std::max(0.011f, thin), 0.105f * W), [&](vec3 p) -> u16 {
            if (young) return down;
            return p.z > 0.075f ? (juv ? greyDark : black) : (p.z < -0.03f ? greyLight : grey);
        });
        const int arm = d.add(side < 0 ? "wing_l" : "wing_r", w.build(), body, vec3(0.055f * x, 0.055f, -0.11f) * s);
        Sculpt t(sp.modelVoxel, s, vec3(-0.44f, -0.04f, -0.1f), vec3(0.44f, 0.04f, 0.2f));
        t.ellipsoid(vec3(0.13f * x * W, 0, 0.04f * W), vec3(0.27f * W, std::max(0.009f, thin), 0.085f * W), [&](vec3) -> u16 { return young ? down : juv ? greyDark : black; });
        d.add(side < 0 ? "hand_l" : "hand_r", t.build(), arm, vec3(0.36f * x * W, 0, 0) * s);
    }
    {
        Sculpt t(sp.modelVoxel, s, vec3(-0.07f, -0.03f, -0.03f), vec3(0.07f, 0.03f, 0.17f));
        t.ellipsoid(vec3(0, 0, 0.05f), vec3(0.042f, std::max(0.012f, thin), 0.085f) * (young ? 0.5f : 1.0f), solid(young ? down : grey));
        d.add("tail", t.build(), body, vec3(0, -0.035f, 0.14f) * s);
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        Sculpt u(sp.modelVoxel, s, vec3(-0.05f, -0.26f, -0.05f), vec3(0.05f, 0.05f, 0.05f));
        u.capsule(vec3(0, 0.02f, 0), vec3(0, -thigh * 0.55f, 0), 0.026f, 0.014f, solid(young ? down : white)); // feathered thigh
        u.capsule(vec3(0, -thigh * 0.5f, 0), vec3(0, -thigh, 0), std::max(0.009f, thin), std::max(0.01f, thin), solid(legC));
        const int up = d.add(side < 0 ? "leg_l" : "leg_r", u.build(), body, vec3(0.034f * x, -0.045f, 0.01f) * s);
        Sculpt l(sp.modelVoxel, s, vec3(-0.06f, -0.3f, -0.12f), vec3(0.06f, 0.03f, 0.08f));
        const float r = std::max(0.0075f, thin);
        l.capsule(vec3(0), vec3(0, -shank + r, 0), std::max(0.01f, thin), r, solid(legC));
        for (const float dx : {-0.032f, 0.0f, 0.032f}) l.capsule(vec3(0, -shank + r, 0), vec3(dx, -shank + r, dx == 0 ? -0.075f : -0.06f), r, r * 0.8f, solid(legC)); // long toes
        l.capsule(vec3(0, -shank + r, 0), vec3(0, -shank + r, 0.04f), r, r * 0.8f, solid(legC));
        d.add(side < 0 ? "shank_l" : "shank_r", l.build(), up, vec3(0, -thigh, 0) * s);
    }
    if (young) {
        // Flat bowl of sticks, always at full size.
        const u16 stick = pal.add(pickColor(a, "stick", rng, 0.08f), 0.12f), stickDark = pal.add(pickColor(a, "stick", rng, 0.08f) * 0.6f, 0.1f);
        Sculpt n(sp.modelVoxel, 1.0f, vec3(-0.42f, -0.16f, -0.42f), vec3(0.42f, 0.12f, 0.42f));
        for (int k = 0; k < 90; ++k) {
            const float ang = rng.uniform() * 6.283f, rad = rng.range(0.1f, 0.3f), len = rng.range(0.1f, 0.17f);
            const float y = -0.11f + 0.15f * rad * rad / 0.09f * rng.range(0.4f, 1.0f);
            const float dir = ang + 1.57f + rng.range(-0.6f, 0.6f);
            const vec3 mid(std::cos(ang) * rad, y, std::sin(ang) * rad), half = vec3(std::cos(dir), rng.range(-0.15f, 0.15f), std::sin(dir)) * len;
            n.capsule(mid - half, mid + half, 0.012f, 0.009f, solid(rng.chance(0.4f) ? stickDark : stick));
        }
        n.ellipsoid(vec3(0, -0.09f, 0), vec3(0.24f, 0.055f, 0.24f), [&](vec3 p) -> u16 { return valueNoise3(p * 45.0f, fs) > 0.0f ? stick : stickDark; });
        d.add("nest", n.build(), -1, vec3(0, 0.06f, 0));
    }
    d.m.label = (male ? "Maennchen" : "Weibchen");
}

// ---------------------------------------------------------------------------------------------------------------
// Beaver (Castor fiber): plump body with a high rear, blunt head with small ears and orange incisors, small dark front
// paws, big webbed hind feet, flat scaly tail. Kits: round, big head, stubby tail, darker fluffy fur. Also the
// lodge (heap of sticks and mud) and gnawed hourglass stumps with chips, both without collision.
// ---------------------------------------------------------------------------------------------------------------
void buildBeaver(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age);
    const float bulk = rng.range(0.94f, 1.08f) * (young ? 0.95f : juv ? 0.92f : 1.0f);
    Palette& pal = d.m.palette;
    const vec3 furC = pickColor(a, "fur", rng, 0.06f) * (young ? 0.8f : 1.0f);
    const u16 fur = pal.add(furC, 0.10f);
    const u16 furDark = pal.add(furC * 0.6f, 0.09f);
    const u16 furLight = pal.add(glm::mix(furC, vec3(0.6f, 0.45f, 0.3f), 0.35f), 0.08f);
    const u16 skin = pal.add(pickColor(a, "skin", rng, 0.05f), 0.06f);
    const u16 scales = pal.add(pickColor(a, "tail", rng, 0.05f), 0.05f);
    const u16 scalesDark = pal.add(pickColor(a, "tail", rng, 0.05f) * 0.6f, 0.05f);
    const u16 teeth = pal.add(pickColor(a, "teeth", rng, 0.05f), 0.04f);
    const u16 eye = pal.add(vec3(0.015f), 0.0f);
    const u64 fs = hashCombine(seed, 171);
    auto coat = [&](vec3 p) -> u16 {
        const float n = valueNoise3(p * vec3(60.0f, 60.0f, 30.0f), fs);
        if (p.y < -0.07f) return furLight;
        return n > 0.35f ? furDark : (n < -0.5f ? furLight : fur);
    };
    const float bodyY = 0.17f;
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.24f, -0.2f, -0.36f), vec3(0.24f, 0.24f, 0.36f));
        b.ellipsoid(vec3(0, 0.0f, 0.03f), vec3(0.145f * bulk, 0.135f * bulk, 0.25f), coat);
        b.ellipsoid(vec3(0, 0.02f, 0.11f), vec3(0.15f * bulk, 0.145f * bulk, 0.16f), coat); // high rear
        b.ellipsoid(vec3(0, 0.01f, -0.16f), vec3(0.1f * bulk, 0.1f * bulk, 0.12f), coat);   // shoulders
        d.add("body", b.build(), -1, vec3(0, bodyY * s, 0));
    }
    {
        const float k = young ? 1.35f : juv ? 1.1f : 1.0f;
        Sculpt h(sp.modelVoxel, s * k, vec3(-0.12f, -0.12f, -0.24f), vec3(0.12f, 0.13f, 0.08f));
        h.ellipsoid(vec3(0, 0.01f, -0.05f), vec3(0.075f, 0.072f, 0.1f), coat);
        h.ellipsoid(vec3(0, -0.012f, -0.125f), vec3(0.048f, 0.045f, 0.045f), [&](vec3 p) -> u16 { return p.y < -0.03f ? furLight : fur; }); // blunt muzzle
        h.ellipsoid(vec3(0, 0.005f, -0.168f), vec3(0.02f, 0.014f, 0.01f), solid(skin), false);
        h.fill(vec3(-0.008f, -0.058f, -0.162f), vec3(0.008f, -0.036f, -0.148f), solid(teeth), false);
        for (int side = -1; side <= 1; side += 2) {
            const float x = static_cast<float>(side);
            h.sphere(vec3(0.055f * x, 0.034f, -0.1f), 0.008f, solid(eye), false);
            h.ellipsoid(vec3(0.052f * x, 0.072f, -0.02f), vec3(0.018f, 0.02f, 0.009f), solid(furDark));
        }
        d.add("head", h.build(), 0, vec3(0, 0.03f, -0.23f) * s);
    }
    {
        // Paddle: narrow furry root, then the flat oval with a scale pattern.
        const float L = young ? 0.6f : juv ? 0.85f : 1.0f;
        Sculpt t(sp.modelVoxel, s, vec3(-0.11f, -0.05f, -0.05f), vec3(0.11f, 0.05f, 0.36f));
        t.capsule(vec3(0, 0.01f, -0.02f), vec3(0, 0, 0.06f), 0.05f, 0.03f, coat);
        t.ellipsoid(vec3(0, -0.004f, 0.05f + 0.13f * L), vec3(0.068f * (young ? 0.75f : 1.0f), 0.0125f, 0.14f * L), [&](vec3 p) -> u16 {
            const float u = std::fmod(std::abs(p.x + p.z) * 45.0f, 1.0f), v = std::fmod(std::abs(p.x - p.z + 1.0f) * 45.0f, 1.0f);
            return u < 0.3f || v < 0.3f ? scalesDark : scales;
        });
        d.add("tail", t.build(), 0, vec3(0, -0.06f, 0.24f) * s);
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        for (int front = 0; front < 2; ++front) {
            const float L = bodyY - 0.075f;
            Sculpt l(sp.modelVoxel, s, vec3(-0.08f, -L - 0.04f, -0.14f), vec3(0.08f, 0.08f, 0.08f));
            if (front) {
                l.capsule(vec3(0, 0.01f, 0), vec3(0, -L * 0.8f, -0.01f), 0.036f, 0.022f, solid(furDark));
                l.capsule(vec3(0, -L + 0.012f, -0.012f), vec3(0, -L + 0.01f, -0.05f), 0.018f, 0.012f, solid(skin));
            } else {
                l.ellipsoid(vec3(0, 0.01f, 0), vec3(0.045f, 0.07f, 0.075f), coat);
                l.capsule(vec3(0, -0.02f, 0.01f), vec3(0, -L + 0.02f, 0.0f), 0.035f, 0.025f, solid(furDark));
                l.ellipsoid(vec3(0.005f * x, -L + 0.008f, -0.045f), vec3(0.036f, 0.01f, 0.062f), solid(skin)); // webbed
            }
            const vec3 off = front ? vec3(0.075f * x * bulk, -0.075f, -0.17f) : vec3(0.1f * x * bulk, -0.075f, 0.13f);
            d.add(front ? (side < 0 ? "leg_fl" : "leg_fr") : (side < 0 ? "leg_hl" : "leg_hr"), l.build(), 0, off * s);
        }
    }
    d.m.label = (male ? "Maennchen" : "Weibchen");
}

// ---------------------------------------------------------------------------------------------------------------
// Otter (Lutra lutra): long supple body in two parts (chest, hips), flat broad head with whiskers, short webbed legs,
// thick tapering tail; dark brown, pale throat and chest (light or dark form). Cubs: grey-brown, round head, thin tail.
// The part "fish" is only shown while eating.
// ---------------------------------------------------------------------------------------------------------------
void buildOtter(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 1.06f : 0.94f);
    const float bulk = rng.range(0.94f, 1.06f) * (young ? 1.1f : juv ? 0.94f : 1.0f);
    Palette& pal = d.m.palette;
    const vec3 furC = young ? glm::mix(pickColor(a, "fur", rng, 0.05f), pickColor(a, "cub", rng, 0.04f), 0.7f) : pickColor(a, "fur", rng, 0.06f);
    const u16 fur = pal.add(furC, 0.07f);
    const u16 furDark = pal.add(furC * 0.68f, 0.07f);
    const u16 throat = pal.add(glm::mix(furC, pickColor(a, "throat", rng, 0.04f), young ? 0.5f : rng.range(0.55f, 1.0f)), 0.05f);
    const u16 skin = pal.add(pickColor(a, "skin", rng, 0.05f), 0.05f);
    const u16 whisker = pal.add(pickColor(a, "whisker", rng, 0.03f), 0.03f);
    const u16 eye = pal.add(vec3(0.012f), 0.0f);
    const u64 fs = hashCombine(seed, 181);
    auto coat = [&](vec3 p) -> u16 { return valueNoise3(p * vec3(70.0f, 70.0f, 25.0f), fs) > 0.4f ? furDark : fur; };
    const float bodyY = 0.145f;
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.14f, -0.13f, -0.32f), vec3(0.14f, 0.14f, 0.14f));
        auto col = [&](vec3 p) -> u16 { return p.y < -0.02f && p.z < -0.06f ? throat : coat(p); };
        b.capsule(vec3(0, 0.0f, 0.02f), vec3(0, 0.005f, -0.14f), 0.074f * bulk, 0.066f * bulk, col);
        b.capsule(vec3(0, 0.005f, -0.12f), vec3(0, 0.03f, -0.23f), 0.064f * bulk, 0.05f, col); // thick neck
        d.add("body", b.build(), -1, vec3(0, bodyY * s, 0));
    }
    int hips;
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.14f, -0.13f, -0.09f), vec3(0.14f, 0.14f, 0.36f));
        b.capsule(vec3(0, 0, 0), vec3(0, 0.004f, 0.15f), 0.074f * bulk, 0.078f * bulk, coat);
        b.capsule(vec3(0, 0.004f, 0.15f), vec3(0, -0.012f, 0.25f), 0.076f * bulk, 0.045f, coat);
        hips = d.add("hips", b.build(), 0, vec3(0, 0, 0.03f) * s);
    }
    int head;
    {
        const float k = young ? 1.3f : juv ? 1.08f : 1.0f;
        Sculpt h(sp.modelVoxel, s * k, vec3(-0.1f, -0.09f, -0.18f), vec3(0.1f, 0.09f, 0.06f));
        h.ellipsoid(vec3(0, 0.008f, -0.04f), vec3(0.058f, 0.042f, 0.07f), [&](vec3 p) -> u16 { return p.y < -0.008f ? throat : fur; }); // flat skull
        h.ellipsoid(vec3(0, -0.006f, -0.1f), vec3(0.04f, 0.028f, 0.035f), [&](vec3 p) -> u16 { return p.y < -0.004f ? throat : fur; });  // broad muzzle
        h.ellipsoid(vec3(0, 0.008f, -0.133f), vec3(0.015f, 0.01f, 0.008f), solid(eye), false);
        for (int side = -1; side <= 1; side += 2) {
            const float x = static_cast<float>(side);
            h.sphere(vec3(0.034f * x, 0.026f, -0.086f), 0.0065f, solid(eye), false);
            h.sphere(vec3(0.05f * x, 0.03f, -0.015f), 0.012f, solid(furDark)); // tiny ears
            if (!young) h.capsule(vec3(0.036f * x, -0.008f, -0.112f), vec3(0.068f * x, -0.014f, -0.104f), 0.003f, 0.002f, solid(whisker));
        }
        head = d.add("head", h.build(), 0, vec3(0, 0.045f, -0.235f) * s);
    }
    {
        const float L = young ? 0.7f : juv ? 0.9f : 1.0f;
        Sculpt t(sp.modelVoxel, s, vec3(-0.07f, -0.06f, -0.04f), vec3(0.07f, 0.06f, 0.24f));
        t.capsule(vec3(0), vec3(0, 0, 0.19f * L), 0.043f * (young ? 0.75f : 1.0f), 0.026f, coat);
        const int root = d.add("tail", t.build(), hips, vec3(0, -0.014f, 0.255f) * s);
        Sculpt t2(sp.modelVoxel, s, vec3(-0.05f, -0.05f, -0.04f), vec3(0.05f, 0.05f, 0.24f));
        t2.capsule(vec3(0), vec3(0, 0, 0.19f * L), 0.026f, 0.009f, solid(furDark));
        d.add("tail2", t2.build(), root, vec3(0, 0, 0.18f * L) * s);
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        for (int front = 0; front < 2; ++front) {
            const float L = bodyY - 0.03f;
            Sculpt l(sp.modelVoxel, s, vec3(-0.07f, -L - 0.03f, -0.1f), vec3(0.07f, 0.06f, 0.06f));
            l.capsule(vec3(0, 0.015f, 0), vec3(0, -L * 0.8f, 0.0f), front ? 0.032f : 0.038f, 0.021f, coat);
            l.ellipsoid(vec3(0, -L + 0.01f, -0.022f), vec3(0.03f, 0.011f, 0.042f), solid(skin)); // webbed
            const vec3 off = front ? vec3(0.056f * x * bulk, -0.03f, -0.13f) : vec3(0.06f * x * bulk, -0.03f, 0.14f);
            d.add(front ? (side < 0 ? "leg_fl" : "leg_fr") : (side < 0 ? "leg_hl" : "leg_hr"), l.build(), front ? 0 : hips, off * s);
        }
    }
    {
        // Roach across the mouth, silver with a dark back and red fins; same size for all ages.
        const u16 silver = pal.add(pickColor(a, "fish", rng, 0.05f), 0.05f), back = pal.add(pickColor(a, "fish", rng, 0.05f) * 0.45f, 0.05f);
        const u16 fin = pal.add(pickColor(a, "fin", rng, 0.05f), 0.05f);
        Sculpt f(sp.modelVoxel, 1.0f, vec3(-0.14f, -0.05f, -0.04f), vec3(0.14f, 0.05f, 0.04f));
        f.ellipsoid(vec3(0), vec3(0.085f, 0.028f, 0.014f), [&](vec3 p) -> u16 { return p.y > 0.008f ? back : silver; });
        f.fill(vec3(0.07f, -0.035f, -0.006f), vec3(0.125f, 0.035f, 0.006f), [&](vec3 p) -> u16 { return std::abs(p.y) < (p.x - 0.06f) * 0.6f ? fin : u16(0); });
        d.add("fish", f.build(), head, vec3(0, -0.045f, -0.12f) * s);
    }
    d.m.label = (male ? "Ruede" : "Faehe");
}

// Heap of sticks over mud, 3 m across; the anchor lies 0.25 m under the waterline.
void buildLodge(Draft& d, const SpeciesDef& sp, Rng& rng, u64 seed) {
    const auto& a = sp.appearance;
    constexpr float VOXEL = 0.06f;
    Palette& pal = d.m.palette;
    u16 sticks[4];
    for (u16& c : sticks) c = pal.add(pickColor(a, "stick", rng, 0.1f), 0.10f);
    const u16 mud = pal.add(pickColor(a, "mud", rng, 0.06f), 0.10f), peeled = pal.add(pickColor(a, "peeled", rng, 0.05f), 0.06f);
    const float R = rng.range(1.2f, 1.4f), H = rng.range(1.0f, 1.3f);
    Sculpt b(VOXEL, 1.0f, vec3(-1.6f, -0.45f, -1.6f), vec3(1.6f, 1.7f, 1.6f));
    b.ellipsoid(vec3(0), vec3(R, H, R) * 0.9f, [&](vec3 p) -> u16 { return p.y < -0.4f ? u16(0) : valueNoise3(p * 4.0f, seed) > 0.1f ? mud : sticks[0]; });
    for (int k = 0; k < 300; ++k) {
        // Sticks lying on the dome, mostly sloping down, some crossing, their ends sticking out.
        const float ang = rng.uniform() * 6.283f, up = rng.uniform();
        const float r = std::sqrt(std::max(0.0f, 1.0f - up * up)), len = rng.range(0.4f, 0.95f);
        const vec3 p(std::cos(ang) * r * R, up * H, std::sin(ang) * r * R);
        const vec3 slope = glm::normalize(vec3(std::cos(ang) * up, -r * H / R, std::sin(ang) * up)), side(-std::sin(ang), 0, std::cos(ang));
        const float t = rng.range(-1.4f, 1.4f);
        const vec3 dir = glm::normalize(slope * std::cos(t) + side * std::sin(t) + p * rng.range(-0.35f, 0.35f));
        vec3 p0 = p - dir * len * 0.5f, p1 = p + dir * len * 0.5f;
        const float lim = 1.5f;
        p0 = glm::clamp(p0, vec3(-lim, -0.4f, -lim), vec3(lim, 1.6f, lim));
        p1 = glm::clamp(p1, vec3(-lim, -0.4f, -lim), vec3(lim, 1.6f, lim));
        b.capsule(p0, p1, rng.range(0.025f, 0.045f), 0.025f, solid(rng.chance(0.12f) ? peeled : sticks[k % 4]), false);
    }
    d.add("body", b.build(), -1, vec3(0));
    d.m.voxel = VOXEL;
    d.m.prop = "lodge";
    d.m.label = sp.home.label;
}

// Stump gnawed to a cone, fresh wood and chips around it; now and then the felled stem beside it.
void buildStump(Draft& d, const SpeciesDef& sp, Rng& rng, u64 seed) {
    const auto& a = sp.appearance;
    constexpr float VOXEL = 0.03f;
    Palette& pal = d.m.palette;
    const u16 bark = pal.add(pickColor(a, "stick", rng, 0.08f), 0.10f), wood = pal.add(pickColor(a, "peeled", rng, 0.04f), 0.06f);
    const u16 woodDark = pal.add(pickColor(a, "peeled", rng, 0.04f) * 0.75f, 0.06f);
    const float r = rng.range(0.08f, 0.14f), h = rng.range(0.28f, 0.42f);
    Sculpt b(VOXEL, 1.0f, vec3(-0.6f, -0.1f, -0.9f), vec3(0.6f, 0.75f, 0.9f));
    b.capsule(vec3(0, -0.05f, 0), vec3(0, h * 0.45f, 0), r * 1.1f, r, solid(bark));
    b.fill(vec3(-r, h * 0.4f, -r), vec3(r, h + 0.16f, r), [&](vec3 p) -> u16 {
        const float t = std::clamp((p.y - h * 0.4f) / (h * 0.6f + 0.12f), 0.0f, 1.0f);
        return std::hypot(p.x, p.z) < r * (1.0f - t) ? (valueNoise3(p * 40.0f, seed) > 0.3f ? woodDark : wood) : u16(0); // cone with tooth marks
    }, false);
    for (int k = 0; k < 26; ++k) {
        const float ang = rng.uniform() * 6.283f, q = rng.range(r, 0.5f);
        b.ellipsoid(vec3(std::cos(ang) * q, 0.01f, std::sin(ang) * q), vec3(0.03f, 0.012f, 0.02f), solid(rng.chance(0.5f) ? wood : woodDark));
    }
    if (rng.chance(0.5f)) {
        const float x = rng.range(0.2f, 0.4f);
        b.capsule(vec3(x, r * 0.8f, -0.75f), vec3(x + rng.range(-0.1f, 0.1f), r * 0.8f, 0.7f), r * 0.8f, r * 0.6f, solid(bark));
        b.sphere(vec3(x, r * 0.8f, -0.8f), r * 0.6f, solid(wood), false);
    }
    d.add("body", b.build(), -1, vec3(0));
    d.m.voxel = VOXEL;
    d.m.prop = "stump";
    d.m.label = "Frassspur";
}

// ---------------------------------------------------------------------------------------------------------------
// Red deer (Cervus elaphus): much bigger than roe deer, long neck, yellowish rump patch with a dark rim. Stags with a
// dark mane and antlers by age: 6, 8, 10 points or a crown (12), sometimes one tine fewer on one side ("ungerade").
// Yearling stags with plain spikes, calves spotted. Same part names as the roe deer (poseDeer).
// ---------------------------------------------------------------------------------------------------------------
void buildRedDeer(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const bool young = age == Age::Baby, juv = age == Age::Juvenile, stag = male && age == Age::Adult;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const int points = stag ? rng.rangeInt(3, 6) : 0; // per side; older stags carry more and are bigger
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (stag ? 1.06f + 0.03f * (points - 3) : male ? 1.03f : 0.95f);
    const float bulk = rng.range(0.95f, 1.06f) * (stag ? 1.06f : juv ? 0.9f : young ? 0.92f : 0.97f);
    const float headK = young ? 1.22f : juv ? 1.06f : 1.0f, legK = young ? 1.1f : juv ? 1.04f : 1.0f;
    Palette& pal = d.m.palette;
    const vec3 coatC = pickColor(a, "coats", rng, 0.05f);
    const u16 coat = pal.add(coatC, 0.09f);
    const u16 coatDark = pal.add(coatC * 0.7f, 0.09f);
    const u16 coatLight = pal.add(glm::mix(coatC, vec3(0.5f, 0.4f, 0.3f), 0.3f), 0.08f);
    const u16 mane = pal.add(pickColor(a, "mane", rng, 0.06f), 0.12f);
    const u16 belly = pal.add(pickColor(a, "belly", rng, 0.04f), 0.06f);
    const u16 rump = pal.add(pickColor(a, "rump", rng, 0.04f), 0.05f);
    const u16 nose = pal.add(pickColor(a, "nose", rng, 0.04f), 0.04f);
    const u16 eye = pal.add(pickColor(a, "eye", rng, 0.0f), 0.02f);
    const u16 hoof = pal.add(pickColor(a, "hoof", rng, 0.05f), 0.05f);
    const u16 spots = pal.add(pickColor(a, "spots", rng, 0.02f), 0.03f);
    const u16 hardAntler = pal.add(pickColor(a, "antler", rng, 0.08f), 0.10f), hardTip = pal.add(pickColor(a, "antlerTip", rng, 0.03f), 0.04f);
    const AntlerLook al = antlerLook(a, pal, seed, hardAntler, hardAntler, hardTip); // cycle as with the roe deer (D-C23)
    const u16 antler = al.beam, antlerTip = al.tip;
    const u64 fur = hashCombine(seed, 191);
    auto furCol = [&](vec3 p) -> u16 {
        const float n = valueNoise3(p * 24.0f, fur);
        if (p.y < -0.17f) return n > 0.4f ? coat : belly;
        if (p.y > 0.24f) return n > 0.1f ? coat : coatDark; // darker back line
        return n > 0.55f ? coatLight : coat;
    };
    const float bodyY = 0.98f * legK;
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.36f, -0.42f, -0.8f), vec3(0.36f, 0.42f, 0.8f));
        auto col = [&](vec3 p) -> u16 {
            if (p.z > 0.52f && p.y > -0.12f && std::abs(p.x) < 0.16f) return p.y > 0.2f || std::abs(p.x) > 0.135f ? coatDark : rump; // patch with a dark rim
            if (young && p.y > 0.03f) {
                const float row = std::round((std::abs(p.x) - 0.05f) / 0.1f), cz = std::round(p.z / 0.17f + row * 0.5f) - row * 0.5f;
                if (row >= 0 && row <= 1 && glm::length(vec2(std::abs(p.x), p.z) - vec2(0.05f + row * 0.1f, cz * 0.17f)) < 0.045f) return spots;
            }
            if (stag && p.z < -0.38f && p.y < 0.12f) return mane;
            return furCol(p);
        };
        b.ellipsoid(vec3(0, 0.0f, -0.32f), vec3(0.23f * bulk, 0.31f * bulk, 0.36f), col);  // deep chest
        b.ellipsoid(vec3(0, 0.03f, 0.33f), vec3(0.215f * bulk, 0.28f * bulk, 0.35f), col); // hindquarters
        b.ellipsoid(vec3(0, -0.07f, 0.02f), vec3(0.2f * bulk, 0.24f * bulk, 0.36f), col);  // belly
        b.ellipsoid(vec3(0, 0.06f, 0.0f), vec3(0.195f * bulk, 0.24f * bulk, 0.52f), col);  // back line
        b.capsule(vec3(0, 0.14f, 0.66f), vec3(0, 0.03f, 0.71f), 0.035f, 0.025f, solid(coatLight)); // tail
        d.add("body", b.build(), -1, vec3(0, bodyY * s, 0));
    }
    {
        Sculpt h(sp.modelVoxel, s, vec3(-0.55f, -0.24f, -0.72f), vec3(0.55f, 1.62f, 0.45f));
        const float k = headK, neck = young ? 0.72f : juv ? 0.92f : 1.0f;
        const vec3 top = vec3(0, 0.47f, -0.2f) * neck, hc = top + vec3(0, 0.07f, -0.06f) * k;
        auto neckCol = [&](vec3 p) -> u16 {
            if (stag) return p.z > -0.02f - 0.25f * p.y && valueNoise3(p * 30.0f, fur) > -0.2f && p.y > 0.1f ? coatDark : mane; // shaggy, dark in front
            return furCol(p + vec3(0, 0.1f, 0));
        };
        h.capsule(vec3(0, -0.08f, 0.05f), top, (stag ? 0.19f : 0.15f) * bulk, (stag ? 0.125f : 0.088f) * (young ? 0.95f : 1.0f), neckCol);
        if (stag) h.ellipsoid(vec3(0, 0.16f, -0.2f), vec3(0.11f, 0.24f, 0.1f), solid(mane), true, rotX(0.35f)); // hanging mane
        auto headCol = [&](vec3 p) -> u16 {
            if (p.z < hc.z - 0.335f * k) return nose;
            if (p.z < hc.z - 0.2f * k && p.y < hc.y - 0.1f * k) return belly;
            return valueNoise3(p * 30.0f, fur) > 0.4f ? coatDark : coat;
        };
        h.ellipsoid(hc, vec3(0.088f, 0.095f, 0.13f) * k, headCol);
        h.capsule(hc + vec3(0, -0.02f, -0.08f) * k, hc + vec3(0, -0.09f, -0.31f) * k, 0.07f * k, 0.046f * k, headCol);
        for (int side = -1; side <= 1; side += 2) {
            const float x = static_cast<float>(side);
            h.sphere(hc + vec3(0.075f * x, 0.02f, -0.07f) * k, 0.021f * k, solid(eye), false);
            const vec3 ec = hc + vec3(0.14f * x, 0.1f, 0.06f) * k;
            h.ellipsoid(ec, vec3(0.045f, 0.11f, 0.022f) * k, [&](vec3 p) { return p.z < ec.z - 0.006f && std::abs(p.x - ec.x) < 0.05f ? belly : coatDark; }, true, rotZ(-1.0f * x));
        }
        const vec3 base = hc + vec3(0, 0.085f, 0.01f) * k;
        const int uneven = rng.chance(0.3f) ? (rng.chance(0.5f) ? 1 : -1) : 0;
        if (stag) {
            const float L = (0.72f + 0.1f * (points - 3) + rng.range(-0.04f, 0.04f)) * al.grow, open = rng.range(0.85f, 1.15f);
            const float th = al.thick, tineK = al.grow * al.grow; // tines sprout late
            for (int side = -1; side <= 1; side += 2) {
                const float x = static_cast<float>(side);
                if (al.cast) {
                    h.capsule(base + vec3(0.045f * x, -0.02f, 0), base + vec3(0.045f * x, 0.006f, 0), 0.034f, 0.034f, solid(al.base), false); // pedicle
                    continue;
                }
                const int n = std::min(points - (uneven == side && points > 3 ? 1 : 0), 2 + static_cast<int>(tineK * 4.0f)); // crown last
                const vec3 p0 = base + vec3(0.045f * x, 0, 0), p1 = p0 + vec3(0.15f * open * x, 0.24f, 0.14f) * L, p2 = p0 + vec3(0.29f * open * x, 0.55f, 0.15f) * L,
                           p3 = p0 + vec3(0.27f * open * x, 0.86f, -0.02f) * L;
                auto tine = [&](vec3 from, vec3 dir) {
                    dir *= std::max(tineK, 0.25f);
                    h.capsule(from, from + dir * 0.6f, 0.018f * th, 0.013f * th, solid(antler), false);
                    h.capsule(from + dir * 0.6f, from + dir + vec3(0, 0.03f, 0) * tineK, 0.013f * th, std::max(0.006f, al.tipRadius * 2.0f), solid(antlerTip), false);
                };
                h.capsule(p0 - vec3(0, 0.02f, 0), p0 + vec3(0, 0.02f, 0), 0.04f, 0.036f, solid(antler), false); // rose
                h.capsule(p0, p1, 0.03f * th, 0.024f * th, solid(antler), false);
                h.capsule(p1, p2, 0.024f * th, 0.02f * th, solid(antler), false);
                h.capsule(p2, p3, 0.02f * th, std::max(0.008f, al.tipRadius * 2.0f), solid(antler), false);
                tine(p0 + vec3(0.01f * x, 0.03f, -0.01f), vec3(0.05f * x, 0.08f, -0.25f) * L);                      // brow
                tine(glm::mix(p1, p2, 0.35f), vec3(0.07f * x, 0.1f, -0.22f) * L);                                    // trez
                if (n >= 5) tine(glm::mix(p0, p1, 0.45f), vec3(0.09f * x, 0.1f, -0.2f) * L);                         // bez
                if (n >= 4) tine(glm::mix(p2, p3, 0.35f), vec3(0.03f * x, 0.17f, 0.15f) * L);                        // fork
                if (n >= 6) tine(glm::mix(p2, p3, 0.45f), vec3(0.16f * x, 0.17f, -0.02f) * L);                       // crown
            }
            const int total = 2 * points;
            static const char* names[] = {"Sechser", "Achter", "Zehner", "Zwoelfender"};
            d.m.label = std::string("Hirsch (") + (uneven && points > 3 ? "ungerader " : "") + names[total / 2 - 3] + ")" + al.label;
        } else if (juv && male) {
            const float L = rng.range(0.2f, 0.34f) * al.grow; // spikes
            for (int side = -1; side <= 1; side += 2) {
                if (al.cast) {
                    h.capsule(base + vec3(0.045f * side, -0.01f, 0), base + vec3(0.05f * side, 0.006f, 0), 0.022f, 0.022f, solid(al.base), false);
                    continue;
                }
                h.capsule(base + vec3(0.045f * side, 0, 0), base + vec3(0.09f * side, L, 0.05f), 0.02f * al.thick, std::max(0.009f, al.tipRadius * 2.0f),
                          [&](vec3 p) { return p.y > base.y + L * 0.7f ? antlerTip : antler; }, false);
            }
        }
        d.add("head", h.build(), 0, vec3(0, 0.15f, -0.56f) * s);
    }
    const float lt = young ? 1.3f : juv ? 1.18f : 1.0f; // thinner legs would break up at the voxel size
    auto legCol = [&](vec3 p) -> u16 { return valueNoise3(p * 24.0f, fur) > 0.5f ? coatDark : coat; };
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        {
            const float L = bodyY - 0.12f;
            Sculpt l(sp.modelVoxel, s, vec3(-0.12f, -L - 0.03f, -0.14f), vec3(0.12f, 0.1f, 0.14f));
            l.capsule(vec3(0, 0.02f, 0), vec3(0, -L * 0.46f, 0.01f), 0.085f * lt, 0.042f * lt, legCol);
            l.capsule(vec3(0, -L * 0.46f, 0.01f), vec3(0, -L * 0.91f, 0), 0.04f * lt, 0.03f * lt, solid(coatDark));
            l.capsule(vec3(0, -L * 0.91f, -0.005f), vec3(0, -L + 0.02f, -0.025f), 0.032f * lt, 0.036f * lt, solid(hoof));
            d.add(side < 0 ? "leg_fl" : "leg_fr", l.build(), 0, vec3(0.12f * x * bulk, -0.12f, -0.38f) * s);
        }
        {
            const float L = bodyY - 0.04f;
            Sculpt l(sp.modelVoxel, s, vec3(-0.15f, -L - 0.03f, -0.2f), vec3(0.15f, 0.14f, 0.24f));
            l.ellipsoid(vec3(0, -0.12f, 0), vec3(0.09f * bulk, 0.2f, 0.145f), legCol);
            l.capsule(vec3(0, -0.18f, 0.03f), vec3(0, -L * 0.54f, 0.13f), 0.072f * lt, 0.04f * lt, legCol);
            l.capsule(vec3(0, -L * 0.54f, 0.13f), vec3(0, -L * 0.93f, 0.07f), 0.038f * lt, 0.03f * lt, solid(coatDark));
            l.capsule(vec3(0, -L * 0.93f, 0.065f), vec3(0, -L + 0.02f, 0.05f), 0.032f * lt, 0.036f * lt, solid(hoof));
            d.add(side < 0 ? "leg_hl" : "leg_hr", l.build(), 0, vec3(0.11f * x * bulk, -0.04f, 0.4f) * s);
        }
    }
    if (d.m.label.empty()) d.m.label = male ? "Hirsch" : "Alttier";
}

// ---------------------------------------------------------------------------------------------------------------
// Carrion crow (Corvus corone): all black with a bluish or greenish sheen, stout beak. Juveniles dull brownish black;
// fledglings with grey down, stub tail and a pink gape. Robin layout (buildBirdShape). Also what hunters leave behind.
// ---------------------------------------------------------------------------------------------------------------
void buildCrow(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 1.03f : 0.97f);
    Palette& pal = d.m.palette;
    const vec3 blackC = young ? pickColor(a, "down", rng, 0.05f) : glm::mix(pickColor(a, "black", rng, 0.05f), vec3(0.045f, 0.035f, 0.028f), juv ? 0.7f : 0.0f);
    const u16 black = pal.add(blackC, 0.12f);
    const u16 deep = pal.add(blackC * 0.55f, 0.08f);
    const u16 sheen = pal.add(juv || young ? blackC * 1.3f : pickColor(a, "sheen", rng, 0.08f), 0.10f);
    const u64 fs = hashCombine(seed, 201);
    BirdShape b;
    b.k = 3.0f;
    b.bodyR = vec3(0.026f, 0.0275f, 0.056f);
    b.legThick = 1.7f;
    b.headSize = young ? 1.2f : 0.98f;
    b.wingLen = young ? 0.7f : 1.25f;
    b.tailLen = young ? 0.4f : 1.0f;
    b.beakLen = young ? 0.8f : 1.35f;
    b.beakThick = 2.3f;
    b.beak = pal.add(young ? pickColor(a, "gape", rng, 0.04f) : pickColor(a, "beak", rng, 0.04f), 0.03f);
    b.eye = pal.add(pickColor(a, "eye", rng, 0.03f), 0.02f);
    b.legs = pal.add(pickColor(a, "beak", rng, 0.04f), 0.03f);
    b.body = [&](vec3 q) -> u16 { return q.y > 0.01f && valueNoise3(q * 700.0f, fs) > 0.1f ? sheen : black; };
    b.head = [&](vec3 q) -> u16 { return q.y > 0.024f && valueNoise3(q * 700.0f, fs) > 0.0f ? sheen : black; };
    b.wing = [&](vec3 q) -> u16 { return std::abs(q.x) > 0.05f || q.z > 0.02f ? deep : (valueNoise3(q * 600.0f, fs) > 0.2f ? sheen : black); };
    b.tail = [&](vec3) -> u16 { return deep; };
    buildBirdShape(d, sp, s, b);
    d.m.label = male ? "Maennchen" : "Weibchen";
}

// ---------------------------------------------------------------------------------------------------------------
// Common cuckoo (Cuculus canorus, D-C24): slender, long-winged and long-tailed like a small falcon. Ash grey head,
// breast and back, white underside with fine dark bars, yellow eye ring and feet, dark tail with white spots. Some
// females are rufous with dark bars all over (hepatic). Juveniles grey-brown, barred, with a white patch on the nape;
// nestlings brown with a wide orange gape (raised by foster parents, so nobody looks after them here).
// ---------------------------------------------------------------------------------------------------------------
void buildCuckoo(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 1.02f : 0.98f);
    const bool hepatic = !male && !young && !juv && rng.chance(a.value("hepatic", 0.15f));
    Palette& pal = d.m.palette;
    const vec3 greyC = young || juv ? pickColor(a, "juvenile", rng, 0.05f) : hepatic ? pickColor(a, "rufous", rng, 0.05f) : pickColor(a, "grey", rng, 0.04f);
    const u16 grey = pal.add(greyC, 0.07f);
    const u16 greyDark = pal.add(greyC * 0.7f, 0.06f);
    const u16 white = pal.add(young || juv || hepatic ? glm::mix(pickColor(a, "white", rng, 0.02f), greyC, 0.3f) : pickColor(a, "white", rng, 0.02f), 0.03f);
    const u16 bar = pal.add(pickColor(a, "bars", rng, 0.04f) * (hepatic || juv || young ? 0.8f : 1.0f), 0.05f);
    const u16 buff = pal.add(pickColor(a, "buff", rng, 0.04f), 0.05f); // warm wash on the female's upper breast
    const u16 yellow = pal.add(pickColor(a, "yellow", rng, 0.03f), 0.04f);
    const u16 tailC = pal.add(greyC * 0.55f, 0.05f);
    const u64 fs = hashCombine(seed, 241);
    auto barred = [&](float z, float density) { return std::fmod(z * density + 50.0f, 1.0f) < 0.38f; };
    BirdShape b;
    b.k = 2.2f;
    b.bodyR = vec3(0.025f, 0.027f, 0.056f);
    b.headSize = young ? 1.25f : juv ? 1.05f : 0.92f;
    b.wingLen = young ? 0.6f : juv ? 1.15f : 1.35f;
    b.tailLen = young ? 0.45f : juv ? 1.5f : 2.0f;
    b.tailWidth = 0.75f;
    b.beakLen = young ? 0.6f : 0.75f;
    b.beakThick = young ? 1.8f : 1.0f;
    b.beakHook = young ? 0.0f : 0.25f;
    b.legThick = 1.2f;
    b.beak = pal.add(young ? pickColor(a, "gape", rng, 0.04f) : pickColor(a, "beak", rng, 0.04f), 0.03f);
    b.eye = yellow;
    b.legs = yellow;
    b.body = [&](vec3 q) -> u16 {
        if (q.y < -0.004f) return barred(q.z, 115.0f) ? bar : white; // barred underside
        if (q.y < 0.006f && q.z < -0.025f) return young || juv ? (barred(q.z, 115.0f) ? bar : white) : (!male && !hepatic ? buff : grey); // upper breast
        if (hepatic || young || juv) return barred(q.z + q.x * 0.3f, 110.0f) ? bar : grey;
        return valueNoise3(q * 600.0f, fs) > 0.55f ? greyDark : grey;
    };
    b.head = [&](vec3 q) -> u16 {
        if (juv && q.y > 0.022f && q.z > -0.004f) return white; // white nape patch
        if ((hepatic || young || juv) && q.y > 0.0f) return barred(q.y, 150.0f) ? bar : grey;
        return grey;
    };
    b.wing = [&](vec3 q) -> u16 {
        if (std::abs(q.x) > 0.05f || q.z > 0.02f) return (hepatic || juv || young) && barred(std::abs(q.x), 120.0f) ? bar : greyDark; // flight feathers
        return (hepatic || juv || young) && barred(q.z, 120.0f) ? bar : grey;
    };
    b.tail = [&](vec3 q) -> u16 {
        // White spots along the shafts and white tips.
        if (q.z > 0.056f) return white;
        if (std::abs(std::abs(q.x) - 0.006f) < 0.002f && barred(q.z, 120.0f)) return white;
        return hepatic && barred(q.z, 160.0f) ? bar : tailC;
    };
    buildBirdShape(d, sp, s, b);
    d.m.label = male ? "Maennchen" : hepatic ? "Weibchen (rotbraun)" : "Weibchen";
}

// ---------------------------------------------------------------------------------------------------------------
// White stork (Ciconia ciconia, D-C36): heron layout (same part names, poseHeron), but heavier: white body, neck and
// tail, black flight feathers (rear half of the arm and the whole hand), long thick red bill and red legs, black skin
// around the dark eye. Juveniles: dull brownish-red bill with a dark tip, paler legs, brownish flight feathers.
// Chicks: white-grey down, short black bill. The nest is a prop of its own (buildStorkNest).
// ---------------------------------------------------------------------------------------------------------------
void buildStork(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 1.03f : 0.97f);
    Palette& pal = d.m.palette;
    const vec3 whiteC = pickColor(a, "white", rng, 0.02f);
    const u16 white = pal.add(whiteC, 0.03f);
    const u16 shade = pal.add(whiteC * 0.8f, 0.04f); // soiled breast and belly, shaded feathers
    const u16 black = pal.add(pickColor(a, juv ? "blackYoung" : "black", rng, 0.03f), 0.05f);
    const u16 bill = pal.add(pickColor(a, young ? "billChick" : juv ? "billYoung" : "bill", rng, 0.05f), 0.04f);
    const u16 billTip = pal.add(pickColor(a, young ? "billChick" : "billChick", rng, 0.05f), 0.04f);
    const u16 legC = pal.add(pickColor(a, young ? "legsChick" : juv ? "legsYoung" : "legs", rng, 0.05f), 0.05f);
    const u16 iris = pal.add(pickColor(a, "eye", rng, 0.03f), 0.02f);
    const u16 down = pal.add(pickColor(a, "down", rng, 0.04f), 0.06f);
    const u64 fs = hashCombine(seed, 361);
    const float legK = young ? 0.45f : 1.0f, neckK = young ? 0.6f : juv ? 0.95f : 1.0f, headK = young ? 1.3f : 1.0f;
    const float thin = 0.75f * sp.modelVoxel / s;
    const float thigh = 0.22f * legK, shank = 0.27f * legK;
    const float bodyY = young ? 0.24f : thigh + shank + 0.05f;
    int body;
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.13f, -0.16f, -0.26f), vec3(0.13f, 0.16f, 0.27f));
        b.ellipsoid(vec3(0), vec3(0.095f, 0.098f, 0.195f), [&](vec3 p) -> u16 {
            if (young) return down;
            if (p.y < -0.05f && valueNoise3(p * 40.0f, fs) > 0.35f) return shade;
            if (p.z > 0.02f && std::abs(p.x) > 0.06f && p.y > -0.03f) return black; // folded flight feathers along the flanks
            return white;
        }, true, rotX(0.25f));
        body = d.add("body", b.build(), -1, vec3(0, bodyY * s, 0));
    }
    const float n1 = 0.15f * neckK, n2 = 0.14f * neckK;
    auto neckCol = [&](vec3 p) -> u16 { return young ? down : (p.z < -0.02f && valueNoise3(p * 60.0f, fs) > 0.5f ? shade : white); }; // ruffled throat
    Sculpt k1(sp.modelVoxel, s, vec3(-0.07f, -0.05f, -0.07f), vec3(0.07f, 0.22f, 0.07f));
    k1.capsule(vec3(0, -0.02f, 0), vec3(0, n1, 0), 0.045f, 0.031f, neckCol);
    const int neck = d.add("neck", k1.build(), body, vec3(0, 0.06f, -0.15f) * s);
    Sculpt k2(sp.modelVoxel, s, vec3(-0.06f, -0.04f, -0.06f), vec3(0.06f, 0.2f, 0.06f));
    k2.capsule(vec3(0), vec3(0, n2, 0), 0.031f, 0.025f, neckCol);
    const int neck2 = d.add("neck2", k2.build(), neck, vec3(0, n1, 0) * s);
    {
        Sculpt h(sp.modelVoxel, s, vec3(-0.07f, -0.08f, -0.3f), vec3(0.07f, 0.08f, 0.1f));
        h.ellipsoid(vec3(0, 0.008f, -0.02f) * headK, vec3(0.029f, 0.031f, 0.047f) * headK, solid(young ? down : white));
        const float bl = young ? 0.45f : juv ? 0.9f : 1.0f;
        const vec3 base = vec3(0, 0.003f, -0.058f) * headK, tip = vec3(0, -0.01f, -0.058f - 0.185f * bl) * headK;
        h.capsule(base, tip, 0.017f * headK, std::max(0.005f, thin), [&](vec3 p) -> u16 {
            return juv && glm::dot(p - base, tip - base) > 0.72f * glm::dot(tip - base, tip - base) ? billTip : bill; // dark tip when young
        });
        for (int side = -1; side <= 1; side += 2) {
            h.sphere(vec3(0.025f * side, 0.01f, -0.04f) * headK, std::max(0.011f, thin * 1.4f), solid(young ? down : black), false); // bare black skin
            h.sphere(vec3(0.027f * side, 0.011f, -0.041f) * headK, std::max(0.006f, thin), solid(iris), false);
        }
        if (young) // scruffy down on the crown
            for (int k = 0; k < 6; ++k)
                h.capsule(vec3(0, 0.03f, -0.02f) * headK, vec3(rng.range(-0.03f, 0.03f), rng.range(0.045f, 0.06f), rng.range(-0.045f, 0.03f)) * headK, 0.008f, 0.006f, solid(down));
        d.add("head", h.build(), neck2, vec3(0, n2, 0) * s);
    }
    // Broad wings, 2 m span: white coverts in front, black secondaries behind; the hand all black.
    const float W = young ? 0.3f : juv ? 0.95f : 1.0f;
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        Sculpt w(sp.modelVoxel, s, vec3(-0.5f, -0.04f, -0.12f), vec3(0.5f, 0.04f, 0.22f));
        w.ellipsoid(vec3(0.2f * x * W, 0, 0.05f * W), vec3(0.29f * W, std::max(0.012f, thin), 0.12f * W), [&](vec3 p) -> u16 {
            if (young) return down;
            return p.z > 0.03f ? black : white;
        });
        const int arm = d.add(side < 0 ? "wing_l" : "wing_r", w.build(), body, vec3(0.06f * x, 0.06f, -0.12f) * s);
        Sculpt t(sp.modelVoxel, s, vec3(-0.5f, -0.04f, -0.12f), vec3(0.5f, 0.04f, 0.22f));
        t.ellipsoid(vec3(0.16f * x * W, 0, 0.045f * W), vec3(0.3f * W, std::max(0.01f, thin), 0.1f * W), [&](vec3 p) -> u16 {
            if (young) return down;
            return std::abs(p.x) > 0.38f && std::fmod(std::abs(p.z) * 60.0f + std::abs(p.x) * 5.0f, 1.0f) < 0.2f ? shade : black; // fingered tips
        });
        d.add(side < 0 ? "hand_l" : "hand_r", t.build(), arm, vec3(0.4f * x * W, 0, 0) * s);
    }
    {
        Sculpt t(sp.modelVoxel, s, vec3(-0.08f, -0.03f, -0.03f), vec3(0.08f, 0.03f, 0.18f));
        t.ellipsoid(vec3(0, 0, 0.055f), vec3(0.05f, std::max(0.013f, thin), 0.085f) * (young ? 0.5f : 1.0f), solid(young ? down : white));
        d.add("tail", t.build(), body, vec3(0, -0.03f, 0.16f) * s);
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        Sculpt u(sp.modelVoxel, s, vec3(-0.05f, -0.27f, -0.05f), vec3(0.05f, 0.05f, 0.05f));
        u.capsule(vec3(0, 0.02f, 0), vec3(0, -thigh * 0.45f, 0), 0.03f, 0.016f, solid(young ? down : white)); // feathered thigh
        u.capsule(vec3(0, -thigh * 0.4f, 0), vec3(0, -thigh, 0), std::max(0.011f, thin), std::max(0.012f, thin), solid(legC));
        const int up = d.add(side < 0 ? "leg_l" : "leg_r", u.build(), body, vec3(0.04f * x, -0.05f, 0.01f) * s);
        Sculpt l(sp.modelVoxel, s, vec3(-0.06f, -0.31f, -0.11f), vec3(0.06f, 0.03f, 0.07f));
        const float r = std::max(0.009f, thin);
        l.capsule(vec3(0), vec3(0, -shank + r, 0), std::max(0.012f, thin), r, solid(legC));
        for (const float dx : {-0.03f, 0.0f, 0.03f}) l.capsule(vec3(0, -shank + r, 0), vec3(dx, -shank + r, dx == 0 ? -0.07f : -0.055f), r, r * 0.8f, solid(legC));
        l.capsule(vec3(0, -shank + r, 0), vec3(0, -shank + r, 0.03f), r, r * 0.8f, solid(legC));
        d.add(side < 0 ? "shank_l" : "shank_r", l.build(), up, vec3(0, -thigh, 0) * s);
    }
    d.m.label = (male ? "Maennchen" : "Weibchen");
}

// Stork nest: a drum of sticks 1.4-1.8 m across and 0.5-0.8 m high with a shallow, grass-lined cup; built up over the
// years, so some are tall. The anchor is the middle of the cup's floor (where the birds stand).
void buildStorkNest(Draft& d, const SpeciesDef& sp, Rng& rng, u64 seed) {
    const auto& a = sp.appearance;
    constexpr float VOXEL = 0.035f;
    Palette& pal = d.m.palette;
    u16 sticks[3];
    for (u16& c : sticks) c = pal.add(pickColor(a, "stick", rng, 0.1f), 0.1f);
    const u16 dark = pal.add(pickColor(a, "stick", rng, 0.08f) * 0.55f, 0.08f), lining = pal.add(pickColor(a, "lining", rng, 0.06f), 0.1f);
    const float R = rng.range(0.7f, 0.88f), H = rng.range(0.5f, 0.8f);
    Sculpt n(VOXEL, 1.0f, vec3(-1.0f, -H - 0.1f, -1.0f), vec3(1.0f, 0.2f, 1.0f));
    n.fill(vec3(-R, -H, -R), vec3(R, 0.08f, R), [&](vec3 p) -> u16 {
        const float r = std::sqrt(p.x * p.x + p.z * p.z);
        const float rim = R * (0.82f + 0.18f * (p.y + H) / (H + 0.08f)) + 0.05f * valueNoise3(p * 6.0f, seed); // wider at the top
        if (r > rim) return u16(0);
        const float cup = 0.08f * (1.0f - std::min(1.0f, r / (R * 0.6f))); // shallow bowl in the middle
        if (p.y > 0.08f - (r < R * 0.65f ? 0.08f + cup : 0.0f)) return u16(0);
        if (r < R * 0.65f && p.y > -cup - 0.03f) return lining;
        return valueNoise3(p * 14.0f, seed) > 0.25f ? dark : sticks[static_cast<int>(hashToFloat(hash3(static_cast<i64>(p.x * 30), static_cast<i64>(p.y * 30), static_cast<i64>(p.z * 30), seed)) * 3) % 3];
    });
    for (int k = 0; k < 140; ++k) { // sticks sticking out of the sides and over the rim
        const float ang = rng.uniform() * 6.283f, y = rng.range(-H, 0.06f);
        const vec3 at(std::cos(ang) * R * 0.95f, y, std::sin(ang) * R * 0.95f);
        const vec3 dir = glm::normalize(vec3(-std::sin(ang + rng.range(-0.6f, 0.6f)), rng.range(-0.3f, 0.25f), std::cos(ang + rng.range(-0.6f, 0.6f))));
        const float len = rng.range(0.15f, 0.35f);
        vec3 p0 = at - dir * len * 0.5f + vec3(std::cos(ang), 0, std::sin(ang)) * 0.06f, p1 = at + dir * len * 0.5f;
        p0 = glm::clamp(p0, vec3(-0.97f, -H - 0.08f, -0.97f), vec3(0.97f, 0.16f, 0.97f));
        p1 = glm::clamp(p1, vec3(-0.97f, -H - 0.08f, -0.97f), vec3(0.97f, 0.16f, 0.97f));
        n.capsule(p0, p1, 0.022f, 0.016f, solid(rng.chance(0.3f) ? dark : sticks[k % 3]), false);
    }
    d.add("body", n.build(), -1, vec3(0));
    d.m.voxel = VOXEL;
    d.m.prop = "nest";
    d.m.label = "Horst";
}

// ---------------------------------------------------------------------------------------------------------------
// Skylark (Alauda arvensis, D-C36): a stocky brown songbird of the open fields, robin layout (buildBirdShape) a bit
// bigger: sandy to grey-brown upperparts streaked dark, buff breast with fine dark streaks, whitish belly, pale
// eyebrow, short crest (part "crest" on the head), white outer tail feathers and a white trailing edge to the wing.
// Juveniles scaly with pale fringes; chicks yellowish-buff down in a cup of grass on the ground (part "nest").
// ---------------------------------------------------------------------------------------------------------------
void buildLark(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 1.02f : 0.98f);
    Palette& pal = d.m.palette;
    const vec3 backC = pickColor(a, "back", rng, 0.05f);
    const u16 back = pal.add(backC, 0.08f);
    const u16 streak = pal.add(pickColor(a, "streak", rng, 0.05f), 0.06f);
    const u16 fringe = pal.add(glm::mix(backC, vec3(0.8f, 0.72f, 0.55f), 0.45f), 0.05f);
    const u16 buff = pal.add(pickColor(a, "buff", rng, 0.04f), 0.05f);
    const u16 belly = pal.add(pickColor(a, "belly", rng, 0.03f), 0.04f);
    const u16 white = pal.add(pickColor(a, "white", rng, 0.02f), 0.03f);
    const u16 down = pal.add(pickColor(a, "down", rng, 0.05f), 0.08f);
    const u64 fs = hashCombine(seed, 383);
    auto streaky = [&](vec3 q, float density, float share) { return valueNoise3(vec3(q.x * density, q.y * density * 0.6f, q.z * density * 0.25f), fs) > 1.0f - 2.0f * share; };
    auto upper = [&](vec3 q) -> u16 {
        if (young) return streaky(q, 500.0f, 0.3f) ? fringe : down;
        if (juv) return std::fmod(q.z * 260.0f + q.x * 90.0f + 50.0f, 1.0f) < 0.3f ? fringe : streaky(q, 600.0f, 0.3f) ? streak : back; // scaly
        return streaky(q, 600.0f, 0.38f) ? streak : back;
    };
    BirdShape b;
    b.k = 1.3f;
    b.bodyR = vec3(0.03f, 0.031f, 0.05f);
    b.headSize = young ? 1.25f : juv ? 1.05f : 0.95f;
    b.wingLen = young ? 0.55f : juv ? 1.05f : 1.15f;
    b.tailLen = young ? 0.3f : juv ? 0.85f : 1.05f;
    b.tailWidth = 1.0f;
    b.beakLen = young ? 0.6f : 0.75f;
    b.beakThick = young ? 1.5f : 1.1f;
    b.legThick = 1.0f;
    b.beak = pal.add(young ? pickColor(a, "gape", rng, 0.04f) : pickColor(a, "beak", rng, 0.04f), 0.03f);
    b.eye = pal.add(pickColor(a, "eye", rng, 0.02f), 0.02f);
    b.legs = pal.add(pickColor(a, "legs", rng, 0.05f), 0.05f);
    b.body = [&](vec3 q) -> u16 {
        if (young) return q.y < -0.01f ? down : upper(q);
        if (q.y < -0.012f && q.z > -0.02f) return belly;
        if (q.y < 0.004f && q.z < 0.0f) return streaky(q, 700.0f, 0.3f) ? streak : buff; // streaked breast band
        return upper(q);
    };
    b.head = [&](vec3 q) -> u16 {
        if (young) return down;
        if (std::abs(std::abs(q.x) - 0.016f) < 0.004f && q.y > 0.02f && q.y < 0.027f && q.z < -0.005f) return fringe; // pale eyebrow
        if (q.y < 0.012f && q.z < -0.02f) return buff; // throat
        return upper(q);
    };
    b.wing = [&](vec3 q) -> u16 {
        if (young) return down;
        if (q.z > 0.028f && std::abs(q.x) < 0.07f) return white; // white trailing edge of the arm
        return std::fmod(q.z * 230.0f + 50.0f, 1.0f) < 0.35f ? fringe : upper(q);
    };
    b.tail = [&](vec3 q) -> u16 {
        if (young) return down;
        return std::abs(q.x) > 0.009f + q.z * 0.1f - 0.003f ? white : streak; // white outer feathers
    };
    buildBirdShape(d, sp, s, b);
    if (!young) { // short crest on the crown, raised when singing or alarmed (follows the head)
        Sculpt c(sp.modelVoxel, s, vec3(-0.02f, -0.01f, -0.03f), vec3(0.02f, 0.04f, 0.03f));
        const float k = b.k;
        for (int i = 0; i < 4; ++i) c.capsule(vec3((i - 1.5f) * 0.0025f, 0, -0.004f) * k, vec3((i - 1.5f) * 0.003f, 0.009f, 0.011f) * k, 0.0035f * k, 0.002f * k, solid(i % 2 ? streak : back));
        d.add("crest", c.build(), 1, vec3(0, 0.032f, -0.016f) * k * s);
    }
    if (young) { // grass cup in a hollow of the ground, always at full size
        const u16 grass = pal.add(pickColor(a, "nest", rng, 0.08f), 0.12f), grassDark = pal.add(pickColor(a, "nest", rng, 0.08f) * 0.6f, 0.1f);
        Sculpt n(sp.modelVoxel, 1.0f, vec3(-0.08f, -0.03f, -0.08f), vec3(0.08f, 0.04f, 0.08f));
        for (int k = 0; k < 60; ++k) {
            const float ang = rng.uniform() * 6.283f, rad = rng.range(0.035f, 0.06f), y = rng.range(-0.015f, 0.02f);
            const float dir = ang + 1.57f + rng.range(-0.5f, 0.5f), len = rng.range(0.025f, 0.05f);
            const vec3 mid(std::cos(ang) * rad, y, std::sin(ang) * rad), half = vec3(std::cos(dir), rng.range(-0.2f, 0.2f), std::sin(dir)) * len;
            n.capsule(mid - half, mid + half, 0.004f, 0.003f, solid(rng.chance(0.4f) ? grassDark : grass));
        }
        n.ellipsoid(vec3(0, -0.02f, 0), vec3(0.05f, 0.012f, 0.05f), solid(grassDark));
        d.add("nest", n.build(), -1, vec3(0, 0.0f, 0));
    }
    d.m.label = male ? "Maennchen" : "Weibchen";
}

// ---------------------------------------------------------------------------------------------------------------
// Fish (D-C25), origin at the middle of the body, head to -z. `appearance.form`: "deep" (roach: high back, silver
// flanks, red eye and red lower fins, forked tail) or "slender" (brown trout: olive-brown back, golden flanks with black
// and red spots, adipose fin, square tail). Sea fish of the kelp forest (D-C45): "pollack" (long and slim, bronze-olive
// back, golden flanks, dark lateral line arching over the pectoral fin, jutting lower jaw, three dorsal and two anal
// fins, tail slightly notched) and "wrasse" (ballan wrasse: stout, thick lips, one long spiny dorsal fin, rounded tail,
// green to red-brown mottled with a net of pale spots; young bright green). Parts: body, tail (pivot at the root of
// the tail, beats around y). Fry are small and pale, juveniles less colorful (trout parr with dark marks on the flanks).
// Open sea (D-C46): "herring" (slim, silver with a blue-green back, one dorsal fin, forked tail) and "mackerel" (spindle
// shaped, blue-green back with black wavy bars, two dorsal fins, small finlets before the deeply forked tail).
// ---------------------------------------------------------------------------------------------------------------
// ---------------------------------------------------------------------------------------------------------------
// Green moray (Gymnothorax funebris, D-C61): an eel, 1.6 m, in three parts (body = head and neck, mid, tail) that swing
// one after the other like a travelling wave. Blunt head with a long mouth, small eyes, tube nostrils; one fin runs
// from behind the head round the tail to the vent. Green (yellow mucus over a blue-grey skin), the young darker.
// ---------------------------------------------------------------------------------------------------------------
void buildMoray(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age);
    const float L = a.value("length", 1.6f);
    const float young = age == Age::Baby ? 0.5f : age == Age::Juvenile ? 0.25f : 0.0f;
    Palette& pal = d.m.palette;
    auto col = [&](const char* key, float jit) { return glm::mix(pickColor(a, key, rng, jit), pickColor(a, "fry", rng, 0.03f), young); };
    const u16 skin = pal.add(col("back", 0.05f), 0.07f);
    const u16 side = pal.add(col("flank", 0.05f), 0.06f);
    const u16 belly = pal.add(col("belly", 0.04f), 0.05f);
    const u16 fin = pal.add(col("fins", 0.05f), 0.06f);
    const u16 iris = pal.add(pickColor(a, "eye", rng, 0.04f), 0.03f);
    const u16 pupil = pal.add(vec3(0.01f), 0.0f);
    const u16 mouth = pal.add(pickColor(a, "lips", rng, 0.04f, "#3a3a2a"), 0.04f);
    const u64 fs = hashCombine(seed, 0x3E7);
    const float W = 0.036f * L, H = 0.05f * L; // half width and height of the trunk
    const float z0 = -0.5f * L, z1 = 0.5f * L;   // snout .. tail tip
    auto halfAt = [&](float z) { // taper: full behind the head, narrowing to a point at the tail; the head a little higher
        const float t = (z - z0) / (z1 - z0);
        if (t < 0.0f || t > 1.0f) return vec2(0);
        const float head = t < 0.08f ? 0.55f + 0.45f * t / 0.08f : 1.0f;
        const float tail = t > 0.55f ? 1.0f - 0.92f * std::pow((t - 0.55f) / 0.45f, 1.4f) : 1.0f;
        return vec2(W * head * tail, H * (t < 0.16f ? 1.06f : 1.0f) * (t < 0.08f ? head : 1.0f) * tail);
    };
    auto shape = [&](vec3 p) -> u16 { // unsegmented coordinates
        const vec2 h = halfAt(p.z);
        if (h.x <= 0) return 0;
        const float qx = p.x / h.x, qy = p.y / h.y, t = (p.z - z0) / (z1 - z0);
        if (qx * qx + qy * qy <= 1.0f) {
            if (t < 0.075f && std::abs(qy + 0.15f) < 0.09f && std::abs(qx) > 0.5f) return mouth; // the long gape
            if (qy < -0.55f && t < 0.6f) return belly;
            const float n = valueNoise3(p / L * 30.0f, fs);
            return n > 0.62f ? side : skin;
        }
        // The fin: a ridge along the back from behind the head, round the tail tip, along the belly back to the vent.
        const float ridge = 0.35f * H * (t > 0.85f ? 1.0f + 0.5f * (t - 0.85f) / 0.15f : 1.0f);
        if (std::abs(p.x) < 0.006f * L + 0.45f * sp.modelVoxel &&
            ((t > 0.14f && p.y > 0 && p.y < h.y + ridge) || (t > 0.5f && p.y < 0 && p.y > -h.y - ridge * 0.8f)))
            return fin;
        return 0;
    };
    static const char* names[] = {"body", "mid", "tail"};
    const float cuts[] = {z0, -0.15f * L, 0.18f * L, z1};
    const float pad = 2.0f * sp.modelVoxel / s, yMax = H * 1.5f;
    for (int k = 0; k < 3; ++k) {
        const float origin = k == 0 ? 0.0f : cuts[k];
        Sculpt b(sp.modelVoxel, s, vec3(-W * 1.3f, -yMax, cuts[k] - origin - pad), vec3(W * 1.3f, yMax, cuts[k + 1] - origin + pad));
        b.fill(vec3(-W * 1.3f, -yMax, cuts[k] - origin - (k == 0 ? pad : 0.0f)), vec3(W * 1.3f, yMax, cuts[k + 1] - origin + (k == 2 ? pad : 0.0f)),
               [&](vec3 p) { return shape(vec3(p.x, p.y, p.z + origin)); });
        if (k == 0)
            for (int sd = -1; sd <= 1; sd += 2) {
                const vec3 ec(W * 0.6f * sd, H * 0.55f, z0 + 0.045f * L); // small eyes high on the head
                b.sphere(ec, 0.011f * L, solid(iris), false);
                b.sphere(ec + vec3(0.004f * L * sd, 0, -0.002f * L), 0.006f * L, solid(pupil), false);
                const vec3 nz(W * 0.35f * sd, H * 0.25f, z0 + 0.008f * L); // tube nostrils at the snout
                b.capsule(nz, nz + vec3(0, 0.012f * L, -0.012f * L), 0.004f * L, 0.003f * L, solid(skin));
            }
        d.add(names[k], b.build(), k - 1, vec3(0, 0, origin - (k <= 1 ? 0.0f : cuts[k - 1])) * s);
    }
    d.m.label = age == Age::Baby ? "Brut" : age == Age::Juvenile ? "Jungfisch" : male ? "Maennchen" : "Weibchen";
}

void buildFish(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 0.97f : 1.03f);
    const std::string form = a.value("form", std::string("deep"));
    if (form == "moray") { buildMoray(d, sp, rng, male, age, seed); return; }
    const bool deep = form == "deep", pollack = form == "pollack", wrasse = form == "wrasse", trout = form == "slender";
    const bool herring = form == "herring", mackerel = form == "mackerel";
    // Cool sea and brackish water (D-C48): "cod", "flat" (plaice, flounder: lying on the left side, both eyes up), "mullet", "tuna".
    const bool cod = form == "cod", flat = form == "flat", mullet = form == "mullet", tuna = form == "tuna";
    // Warm reefs (D-C49): "parrot" (parrotfish: big scales, beak), "tang" (palette surgeonfish: tall disc, blue with a black
    // band, yellow tail), "barracuda" (long, silver with dark bars, jutting jaw).
    const bool parrot = form == "parrot", tang = form == "tang", barracuda = form == "barracuda";
    // Tropical fresh and brackish water (D-C58): "cichlid" (tilapia: deep, dark bars, long spiny dorsal), "piranha" (tall disc,
    // red throat, jutting toothed jaw), "catfish" (redtail catfish: broad flat head, long barbels, red tail), "archer" (archerfish:
    // straight back, big eyes, upturned mouth, black blotches on silver).
    const bool cichlid = form == "cichlid", piranha = form == "piranha", catfish = form == "catfish", archer = form == "archer";
    // Warm reefs, second round (D-C61): "lion" (red lionfish: red and white bands, huge fan-like pectoral fins, a crown of long
    // separate dorsal spines, feelers over the eyes), "puffer" (porcupinefish: round, big eyes, beak; spines that stand up when it
    // blows itself up, the part "spines"). The moray has a body of its own (buildMoray).
    const bool lion = form == "lion", puffer = form == "puffer";
    const bool forked = deep || herring || mackerel || mullet || tuna || barracuda || piranha;
    const float L = a.value("length", 0.22f); // m, grown
    const float deepK = deep ? rng.range(0.95f, 1.08f) : 1.0f;
    Palette& pal = d.m.palette;
    const float pale = young ? 0.6f : juv ? (wrasse ? 0.0f : 0.25f) : 0.0f;
    auto col = [&](const char* key, float jit) { return glm::mix(pickColor(a, key, rng, jit), pickColor(a, "fry", rng, 0.03f), pale); };
    const u16 back = pal.add(col("back", 0.05f), 0.08f);
    const u16 flank = pal.add(col("flank", 0.04f), 0.07f);
    const u16 belly = pal.add(col("belly", 0.03f), 0.04f);
    const u16 fin = pal.add(col("fins", 0.05f), 0.06f);
    const u16 iris = pal.add(pickColor(a, "eye", rng, 0.04f), 0.03f);
    const u16 pupil = pal.add(vec3(0.01f), 0.0f);
    const u16 spot = pal.add(pickColor(a, "spots", rng, 0.05f, "#1a1612"), 0.05f);
    const u16 red = pal.add(pickColor(a, "redSpots", rng, 0.05f, "#b03020"), 0.05f);
    const u16 halo = pal.add(pickColor(a, "halo", rng, 0.03f, "#e8dcc0"), 0.03f);
    const u16 line = pal.add(pickColor(a, "line", rng, 0.04f, "#3a3424"), 0.04f);
    const u16 net = pal.add(glm::mix(pickColor(a, "net", rng, 0.05f, "#c8c8a0"), pickColor(a, "fry", rng, 0.03f), pale), 0.06f);
    const u16 lips = pal.add(pickColor(a, "lips", rng, 0.04f, "#c8a880"), 0.04f);
    if (wrasse) pal.colors[back] = pal.colors[flank] * 0.68f; // one ground colour per fish (green, olive or red-brown), darker above
    if (wrasse && juv) { // young ballan wrasse: bright green all over
        pal.colors[back] = glm::mix(pal.colors[back], pickColor(a, "young", rng, 0.04f, "#3f7a3a"), 0.75f);
        pal.colors[flank] = glm::mix(pal.colors[flank], pickColor(a, "young", rng, 0.04f, "#3f7a3a"), 0.7f);
    }
    if (parrot && male && !young && !juv && a.contains("maleBack")) { // terminal-phase males: bright green-blue with pink edges
        pal.colors[back] = pickColor(a, "maleBack", rng, 0.04f);
        pal.colors[flank] = pickColor(a, "maleFlank", rng, 0.04f);
        pal.colors[net] = pickColor(a, "maleNet", rng, 0.04f);
        pal.colors[fin] = pickColor(a, "maleFins", rng, 0.04f);
    }
    const u64 fs = hashCombine(seed, 251);
    const vec3 R = deep      ? vec3(0.1f, 0.21f, 0.4f) * L * vec3(1, deepK, 1)
                   : pollack ? vec3(0.072f, 0.125f, 0.42f) * L
                   : wrasse  ? vec3(0.1f, 0.165f, 0.4f) * L
                   : herring ? vec3(0.06f, 0.115f, 0.42f) * L
                   : mackerel ? vec3(0.075f, 0.11f, 0.42f) * L
                   : cod     ? vec3(0.085f, 0.14f, 0.42f) * L
                   : flat    ? vec3(0.27f, 0.045f, 0.37f) * L // lying flat: wide, low
                   : mullet  ? vec3(0.085f, 0.115f, 0.42f) * L
                   : tuna    ? vec3(0.115f, 0.14f, 0.4f) * L
                   : parrot  ? vec3(0.1f, 0.17f, 0.4f) * L
                   : tang    ? vec3(0.06f, 0.24f, 0.34f) * L
                   : barracuda ? vec3(0.05f, 0.07f, 0.45f) * L
                   : cichlid ? vec3(0.09f, 0.19f, 0.4f) * L
                   : piranha ? vec3(0.085f, 0.25f, 0.36f) * L
                   : catfish ? vec3(0.11f, 0.095f, 0.43f) * L
                   : archer  ? vec3(0.075f, 0.18f, 0.4f) * L
                   : lion    ? vec3(0.075f, 0.15f, 0.38f) * L
                   : puffer  ? vec3(0.16f, 0.16f, 0.3f) * L
                             : vec3(0.085f, 0.15f, 0.4f) * L; // half widths
    auto bodyCol = [&](vec3 p) -> u16 {
        const float y = p.y / R.y;
        if (pollack && !young) {
            // Dark lateral line: high over the pectoral fin, falling to the middle of the flank towards the tail.
            const float u = std::clamp((p.z / R.z + 0.6f) / 1.5f, 0.0f, 1.0f);
            const float lineY = 0.62f - 0.6f * glm::smoothstep(0.0f, 0.55f, u);
            if (std::abs(y - lineY) < 0.07f && p.z > -R.z * 0.55f) return line;
            if (y > 0.35f) return back;
            if (y < -0.5f) return belly;
            return flank;
        }
        if (wrasse && !young) {
            // Mottled: a net of pale spots over a dark ground, the belly paler.
            const vec3 q = p / L * 26.0f;
            const float n = valueNoise3(q, fs), n2 = valueNoise3(q * 1.6f + vec3(3.3f), fs ^ 0x77);
            if (y > -0.6f && n2 > 0.62f) return net;
            if (y < -0.55f) return n > 0.5f ? net : belly;
            return n > 0.55f ? back : flank;
        }
        if (mackerel && !young && y > 0.15f) {
            // Black wavy bars across the back, slanting down towards the tail.
            const float w = p.z / L * 22.0f + 0.9f * std::sin(p.y / L * 26.0f + p.z / L * 9.0f) + 0.4f * valueNoise3(p / L * 10.0f, fs) - y * 2.0f;
            if (std::fmod(w + 100.0f, 2.0f) < (juv ? 0.5f : 0.7f)) return spot;
            return back;
        }
        if (cod && !young) {
            // Cod: olive to brown, densely freckled above, a pale lateral line arching over the pectoral fin, pale belly.
            const float u = std::clamp((p.z / R.z + 0.6f) / 1.5f, 0.0f, 1.0f);
            const float lineY = 0.35f - 0.35f * glm::smoothstep(0.0f, 0.6f, u);
            if (std::abs(y - lineY) < 0.06f && p.z > -R.z * 0.55f) return net;
            if (y < -0.45f) return belly;
            const float n = valueNoise3(p / L * 55.0f, fs);
            if (y > -0.25f && n > 0.58f) return spot;
            return y > 0.3f ? back : flank;
        }
        if (flat) {
            // Upper (eyed) side brown or olive and mottled, plaice with orange spots; the blind side white.
            if (p.y < 0.0f) return belly;
            const vec3 q = p / L * 18.0f;
            const float n = valueNoise3(q, fs), n2 = valueNoise3(q * 1.7f + vec3(2.1f), fs ^ 0x39);
            if (!young && n2 > (a.contains("redSpots") ? 0.7f : 2.0f)) return red;
            if (n > 0.6f) return spot;
            return n < 0.35f ? flank : back;
        }
        if (mullet && !young) {
            // Grey mullet: grey-green back, silver flanks with thin dark stripes along the scale rows.
            if (y > 0.45f) return back;
            if (y < -0.5f) return belly;
            if (y > -0.35f && std::fmod(y * 7.0f + 20.0f, 1.0f) < 0.18f) return line;
            return flank;
        }
        if (tuna && !young) {
            // Bluefin: dark blue back, a blue-grey band, silver flanks with pale dotted bars, white belly.
            if (y > 0.38f) return back;
            if (y > 0.22f) return line;
            if (y < -0.4f) return belly;
            if (!juv && std::fmod(p.z / L * 14.0f + 40.0f, 1.0f) < 0.14f && valueNoise3(p / L * 60.0f, fs) > 0.45f) return net;
            return flank;
        }
        if (parrot && !young) {
            // Big scales: each with a paler rim, darker above.
            const float sz = p.z / L * 12.0f, sy = p.y / L * 12.0f + (std::fmod(std::floor(sz) + 20.0f, 2.0f) < 1.0f ? 0.5f : 0.0f);
            const float fz = sz - std::floor(sz), fy = sy - std::floor(sy);
            if (fz < 0.13f || fy < 0.11f) return net;
            if (y < -0.55f) return belly;
            return y > 0.3f ? back : flank;
        }
        if (tang && !young) {
            // Palette surgeonfish: royal blue, a black band from the eye along the back that loops down to the tail.
            const float u = std::clamp((p.z / R.z + 0.75f) / 1.6f, 0.0f, 1.0f);
            const float upper = 0.42f - 0.1f * u, lower = 0.2f - 0.75f * u * u;
            if (y < upper && y > lower - 0.1f && u > 0.12f && (y > lower + 0.15f ? y > upper - 0.22f || u > 0.75f : true)) return spot;
            return flank;
        }
        if (barracuda && !young) {
            // Dark grey back, silver flanks with slanting dark bars on the upper half, white belly.
            if (y > 0.5f) return back;
            if (y < -0.45f) return belly;
            if (y > -0.05f && std::fmod(p.z / L * 11.0f - y * 0.8f + 40.0f, 1.0f) < 0.28f && p.z > -R.z * 0.5f) return spot;
            return flank;
        }
        if (cichlid && !young) {
            // Tilapia: grey-olive, 7-9 faint dark bars down the flanks, pale throat.
            if (y < -0.5f) return belly;
            if (y > -0.4f && std::fmod(p.z / L * 10.0f + 40.0f, 1.0f) < (juv ? 0.4f : 0.3f) && p.z > -R.z * 0.6f) return spot;
            return y > 0.4f ? back : flank;
        }
        if (piranha && !young) {
            // Red-bellied piranha: dark grey back, silver flanks glittering with small spots, red throat and belly.
            if (y > 0.45f) return back;
            if (y < -0.25f && p.z < R.z * 0.35f) return red;
            if (y < -0.5f) return belly;
            if (valueNoise3(p / L * 70.0f, fs) > 0.66f) return net;
            return flank;
        }
        if (catfish) {
            // Redtail catfish: dark grey above with fine dark spots, a broad white band low on the flanks, grey belly.
            if (y < -0.15f && y > -0.6f && p.z > -R.z * 0.7f) return net;
            if (y <= -0.6f) return belly;
            if (!young && valueNoise3(p / L * 45.0f, fs) > 0.67f) return spot;
            return y > 0.3f ? back : flank;
        }
        if (archer && !young) {
            // Archerfish: silver-white, 4-6 black wedges hanging from the back, olive back.
            if (y > 0.7f) return back;
            if (y < -0.5f) return belly;
            const float u = p.z / L * 7.5f + 20.0f, f = u - std::floor(u);
            const int k = static_cast<int>(std::floor(u)) % 2;
            if (k == 0 && y > 0.1f - 0.45f * std::abs(f - 0.5f) * 2.0f && f > 0.2f && f < 0.8f && p.z > -R.z * 0.55f) return spot;
            return flank;
        }
        if (lion && !young) {
            // Red lionfish: broad red-brown bars on a cream ground, thin ones between them, slanting back; the belly paler.
            const float w = p.z / L * 9.0f - y * 0.35f + 40.0f, f = w - std::floor(w);
            if (f < 0.42f) return spot;
            if (f > 0.66f && f < 0.76f) return juv ? flank : spot;
            return y < -0.55f ? belly : flank;
        }
        if (puffer) {
            // Porcupinefish: sandy to olive above, freckled with small dark spots, pale below; dark blotches behind the eyes.
            if (y < -0.35f) return belly;
            if (!young && valueNoise3(p / L * 60.0f, fs) > 0.66f) return spot;
            if (!young && glm::length(vec2((p.z + R.z * 0.3f) / (R.z * 0.1f), (y - 0.05f) / 0.22f)) < 1.0f && std::abs(p.x) > R.x * 0.6f) return line;
            return y > 0.3f ? back : flank;
        }
        if (herring && !young && y > 0.35f) return back;
        if ((herring || mackerel) && y < -0.35f) return belly;
        if (trout && !young) {
            // Trout: black spots on the upper flanks, red ones with pale rims along the lateral line; parr marks on juveniles.
            const vec3 q = p / L * 60.0f;
            const float n = valueNoise3(q, fs), n2 = valueNoise3(q * 0.8f + vec3(7.1f), fs ^ 0x51);
            if (juv && y > -0.4f && std::fmod(p.z / L * 9.0f + 20.0f, 1.0f) < 0.22f && y < 0.4f) return spot; // parr marks
            if (!juv && y > -0.15f && y < 0.25f && n2 > 0.72f) return n2 > 0.8f ? red : halo;
            if (!juv && y > 0.05f && n > 0.68f) return spot;
        }
        if (y > 0.45f) return back;
        if (y < -0.45f) return belly;
        return flank;
    };
    {
        const float rim = flat ? 0.06f * L : 0.0f; // flatfish: the fin fringe around the disc
        const vec3 lo = lion ? vec3(-R.x - 0.14f * L, -0.44f * L, -R.z * 1.2f) : vec3(-R.x - 0.02f - rim, -R.y * (flat ? 3.0f : 1.6f), -R.z * 1.2f);
        const vec3 hi = lion ? vec3(R.x + 0.14f * L, R.y + 0.36f * L, R.z * 1.1f) : vec3(R.x + 0.02f + rim, R.y * (flat ? 4.0f : 1.8f), R.z * 1.1f);
        Sculpt b(sp.modelVoxel, s, lo, hi);
        if (flat) {
            // Dorsal and anal fins run all around the two long edges of the disc.
            b.ellipsoid(vec3(0, 0, 0.02f * L), vec3(R.x + rim, R.y * 0.25f, R.z * 0.95f), solid(fin));
            b.ellipsoid(vec3(0), R, bodyCol);
            for (int k = 0; k < 2; ++k) { // both eyes on the upper side, near the head, one a little behind the other
                const vec3 ec(R.x * (k ? 0.12f : -0.1f), R.y * 0.85f, -R.z * (k ? 0.62f : 0.72f));
                b.sphere(ec, 0.035f * L, solid(iris), false);
                b.sphere(ec + vec3(0, 0.02f * L, 0), 0.018f * L, solid(pupil), false);
            }
            if (a.contains("redSpots")) // plaice: a row of bony knobs behind the eyes
                for (int k = 0; k < 4; ++k) b.sphere(vec3(R.x * 0.05f, R.y * 0.9f, -R.z * (0.5f - 0.05f * k)), 0.012f * L, solid(back), false);
            d.add("body", b.build(), -1, vec3(0));
        } else {
        b.ellipsoid(vec3(0), R, bodyCol);
        // Head and snout.
        const vec3 hc(0, deep ? -0.02f * L : 0.0f, -R.z * 0.72f);
        b.ellipsoid(hc, vec3(R.x * 0.85f, R.y * 0.72f, R.z * 0.38f), bodyCol);
        if (pollack) // the lower jaw juts out beyond the upper
            b.ellipsoid(hc + vec3(0, -R.y * 0.3f, -R.z * 0.3f), vec3(R.x * 0.45f, R.y * 0.18f, R.z * 0.16f), solid(belly));
        if (parrot) // the beak: fused teeth, pale
            b.ellipsoid(hc + vec3(0, -R.y * 0.05f, -R.z * 0.36f), vec3(R.x * 0.45f, R.y * 0.3f, R.z * 0.08f), solid(lips));
        if (barracuda) // the long lower jaw juts out
            b.ellipsoid(hc + vec3(0, -R.y * 0.35f, -R.z * 0.3f), vec3(R.x * 0.5f, R.y * 0.22f, R.z * 0.13f), solid(belly));
        if (cod) // a single barbel under the chin
            b.capsule(hc + vec3(0, -R.y * 0.55f, -R.z * 0.22f), hc + vec3(0, -R.y * 0.85f, -R.z * 0.18f), 0.008f * L, 0.005f * L, solid(net));
        if (piranha) { // the heavy lower jaw juts forward, a row of white teeth
            b.ellipsoid(hc + vec3(0, -R.y * 0.28f, -R.z * 0.3f), vec3(R.x * 0.6f, R.y * 0.2f, R.z * 0.14f), solid(red));
            for (int k = -2; k <= 2; ++k) b.sphere(hc + vec3(R.x * 0.14f * k, -R.y * 0.12f, -R.z * 0.42f + 0.004f * L * k * k), 0.008f * L, solid(lips), false);
        }
        if (catfish) { // broad, flat head; three pairs of long barbels
            b.ellipsoid(hc + vec3(0, -R.y * 0.1f, -R.z * 0.12f), vec3(R.x * 1.25f, R.y * 0.62f, R.z * 0.42f), bodyCol);
            for (int side = -1; side <= 1; side += 2) {
                const vec3 m0 = hc + vec3(R.x * 0.9f * side, -R.y * 0.05f, -R.z * 0.42f);
                b.capsule(m0, m0 + vec3(R.x * 2.2f * side, -R.y * 0.2f, R.z * 0.55f), 0.007f * L, 0.003f * L, solid(spot));
                for (int k = 0; k < 2; ++k) {
                    const vec3 c0 = hc + vec3(R.x * (0.25f + 0.25f * k) * side, -R.y * 0.55f, -R.z * 0.36f);
                    b.capsule(c0, c0 + vec3(R.x * 0.5f * side, -R.y * 0.6f, R.z * 0.3f), 0.005f * L, 0.003f * L, solid(belly));
                }
            }
        }
        if (archer) // the mouth points up: a jutting lower jaw at the top of the snout
            b.ellipsoid(hc + vec3(0, R.y * 0.15f, -R.z * 0.36f), vec3(R.x * 0.4f, R.y * 0.16f, R.z * 0.12f), solid(belly));
        if (puffer) // the beak: two fused tooth plates, pale
            b.ellipsoid(hc + vec3(0, -R.y * 0.15f, -R.z * 0.4f), vec3(R.x * 0.35f, R.y * 0.22f, R.z * 0.07f), solid(lips));
        if (lion) // a feeler over each eye, banded, and small flaps at the chin
            for (int side = -1; side <= 1; side += 2) {
                const vec3 e0 = hc + vec3(R.x * 0.5f * side, R.y * 0.45f, -R.z * 0.12f);
                b.capsule(e0, e0 + vec3(0.01f * L * side, 0.11f * L, -0.02f * L), 0.007f * L, 0.004f * L, [&](vec3 q) { return std::fmod(q.y / L * 40.0f + 20.0f, 1.0f) < 0.5f ? spot : fin; });
                b.ellipsoid(hc + vec3(R.x * 0.3f * side, -R.y * 0.6f, -R.z * 0.3f), vec3(0.004f * L, 0.02f * L, 0.012f * L), solid(fin));
            }
        if (wrasse || cichlid) // thick lips
            b.ellipsoid(hc + vec3(0, -R.y * 0.12f, -R.z * 0.36f), vec3(R.x * 0.5f, R.y * 0.25f, R.z * 0.07f), solid(lips));
        for (int side = -1; side <= 1; side += 2) {
            const float er = archer || lion ? 0.05f : puffer ? 0.042f : catfish ? 0.022f : 0.045f;
            const vec3 ec = hc + vec3(R.x * (catfish ? 1.05f : puffer ? 0.6f : 0.72f) * side, R.y * (archer ? 0.32f : catfish ? 0.2f : puffer ? 0.3f : 0.12f), -R.z * (puffer ? 0.02f : 0.12f));
            b.sphere(ec, er * L, solid(iris), false);
            b.sphere(ec + vec3(0.012f * L * side, 0, -0.008f * L), er * 0.53f * L, solid(pupil), false);
            // Pectoral and pelvic fins, angled back. Lionfish: a wide fan of long rays, banded, held out like wings.
            if (lion) {
                const vec3 base(R.x * 0.8f * side, -R.y * 0.15f, -R.z * 0.35f);
                const float Rf = 0.42f * L;
                b.fill(vec3(side < 0 ? lo.x : 0.0f, lo.y, base.z - 0.02f * L), vec3(side < 0 ? 0.0f : hi.x, hi.y, hi.z), [&](vec3 q) -> u16 {
                    const vec3 v = q - base;
                    const float r = glm::length(vec2(v.y, v.z)), ang = std::atan2(v.y, v.z); // 0 = straight back
                    if (r > Rf || r < 0.02f * L || ang < -1.15f || ang > 0.85f) return 0;
                    if (std::abs(v.x * side - 0.28f * r) > std::max(0.004f * L, 0.75f * sp.modelVoxel)) return 0; // a thin sheet, spread outwards
                    const float ray = (ang + 1.15f) / 2.0f * 13.0f, fr = ray - std::floor(ray);
                    if (r > Rf * (0.55f + 0.4f * std::sin(fr * PI)) || (r > Rf * 0.5f && fr > 0.3f && fr < 0.7f)) return 0; // free ray tips
                    return std::fmod(r / L * 16.0f, 1.0f) < 0.45f ? spot : fin;
                });
            } else
                b.ellipsoid(vec3(R.x * 0.8f * side, -R.y * 0.45f, -R.z * 0.4f), vec3(0.01f * L, 0.02f * L, (puffer ? 0.09f : 0.07f) * L), solid(fin), true, rotZ((puffer ? 1.2f : 0.6f) * side));
            b.ellipsoid(vec3(R.x * 0.35f * side, -R.y * 0.85f, R.z * 0.08f), vec3(0.008f * L, 0.03f * L, 0.06f * L), solid(fin), true, rotZ(0.4f * side));
        }
        // Dorsal and anal fins; trout with a small adipose fin.
        if (tuna) { // a spiny first dorsal, tall sickle second dorsal and anal fin, yellow finlets, long pectoral fins
            b.ellipsoid(vec3(0, R.y * 1.0f, -R.z * 0.22f), vec3(0.006f * L, R.y * 0.42f, 0.1f * L), solid(fin), true, rotX(-0.5f));
            b.ellipsoid(vec3(0, R.y * 1.15f, R.z * 0.2f), vec3(0.006f * L, R.y * 0.6f, 0.05f * L), solid(fin), true, rotX(-0.55f));
            b.ellipsoid(vec3(0, -R.y * 1.1f, R.z * 0.25f), vec3(0.006f * L, R.y * 0.55f, 0.05f * L), solid(fin), true, rotX(0.55f));
            for (int k = 0; k < 6; ++k)
                for (int sgn = -1; sgn <= 1; sgn += 2)
                    b.ellipsoid(vec3(0, sgn * (R.y * std::sqrt(1.0f - (0.48f + 0.08f * k) * (0.48f + 0.08f * k)) + 0.012f * L), R.z * (0.48f + 0.08f * k)), vec3(0.006f * L, 0.016f * L, 0.012f * L), solid(red));
            for (int side = -1; side <= 1; side += 2)
                b.ellipsoid(vec3(R.x * 0.9f * side, -R.y * 0.15f, -R.z * 0.2f), vec3(0.008f * L, 0.015f * L, 0.12f * L), solid(fin), true, rotZ(0.35f * side));
        } else if (tang) { // long dorsal and anal fins along the whole back and belly, black, edged in blue
            for (int sgn = -1; sgn <= 1; sgn += 2)
                b.fill(vec3(-0.008f * L, sgn > 0 ? R.y * 0.5f : -R.y * 1.3f, -R.z * 0.45f), vec3(0.008f * L, sgn > 0 ? R.y * 1.3f : -R.y * 0.5f, R.z * 0.85f), [&](vec3 q) -> u16 {
                    if (std::abs(q.x) > 0.005f * L + 0.4f * sp.modelVoxel) return 0;
                    const float x = q.z / R.z, body = R.y * std::sqrt(std::max(0.0f, 1.0f - x * x)), ay = std::abs(q.y);
                    const float edge = body + R.y * 0.28f * std::sqrt(std::max(0.0f, 1.0f - ((x - 0.2f) / 0.75f) * ((x - 0.2f) / 0.75f)));
                    if (ay < body - 0.01f * L || ay > edge) return 0;
                    return ay > edge - 0.012f * L ? flank : spot;
                });
        } else if (lion) { // a crown of 13 long, free spines, banded; a soft rear dorsal fin and anal fin with dark dots
            for (int k = 0; k < 13; ++k) {
                const float u = static_cast<float>(k) / 12.0f, z = R.z * (-0.5f + 0.85f * u), x = z / R.z;
                const float top = R.y * std::sqrt(std::max(0.0f, 1.0f - x * x)), h = (0.3f - 0.14f * u * u) * L * (juv ? 1.2f : 1.0f);
                const vec3 b0(0, top - 0.01f * L, z);
                b.capsule(b0, b0 + vec3(0, h, h * 0.35f), 0.006f * L, 0.0025f * L, [&](vec3 q) { return std::fmod(q.y / L * 22.0f + 20.0f, 1.0f) < 0.5f ? spot : fin; });
            }
            b.ellipsoid(vec3(0, R.y * 0.9f, R.z * 0.62f), vec3(0.006f * L, R.y * 0.45f, 0.08f * L), [&](vec3 q) { return valueNoise3(q / L * 80.0f, fs) > 0.6f ? spot : fin; }, true, rotX(-0.3f));
            b.ellipsoid(vec3(0, -R.y * 0.85f, R.z * 0.52f), vec3(0.006f * L, R.y * 0.45f, 0.07f * L), [&](vec3 q) { return valueNoise3(q / L * 80.0f, fs) > 0.6f ? spot : fin; }, true, rotX(0.35f));
        } else if (puffer) { // small soft dorsal and anal fins set far back, opposite each other
            b.ellipsoid(vec3(0, R.y * 0.85f, R.z * 0.6f), vec3(0.007f * L, R.y * 0.35f, 0.06f * L), solid(fin), true, rotX(-0.4f));
            b.ellipsoid(vec3(0, -R.y * 0.8f, R.z * 0.6f), vec3(0.007f * L, R.y * 0.32f, 0.06f * L), solid(fin), true, rotX(0.4f));
        } else if (barracuda) { // two small dorsal fins far apart
            b.ellipsoid(vec3(0, R.y * 1.0f, -R.z * 0.05f), vec3(0.006f * L, R.y * 0.6f, 0.04f * L), solid(fin), true, rotX(-0.45f));
            b.ellipsoid(vec3(0, R.y * 0.9f, R.z * 0.5f), vec3(0.006f * L, R.y * 0.5f, 0.035f * L), solid(fin), true, rotX(-0.35f));
            b.ellipsoid(vec3(0, -R.y * 0.85f, R.z * 0.52f), vec3(0.006f * L, R.y * 0.45f, 0.035f * L), solid(fin), true, rotX(0.35f));
        } else if (cod) { // three rounded dorsal fins, two anal fins
            for (int k = 0; k < 3; ++k)
                b.ellipsoid(vec3(0, R.y * 1.05f, R.z * (-0.42f + 0.4f * k)), vec3(0.007f * L, R.y * 0.42f, 0.09f * L), solid(fin), true, rotX(-0.15f));
            for (int k = 0; k < 2; ++k)
                b.ellipsoid(vec3(0, -R.y * 0.9f, R.z * (0.05f + 0.4f * k)), vec3(0.007f * L, R.y * 0.32f, 0.09f * L), solid(fin), true, rotX(0.15f));
        } else if (mullet) { // two small dorsal fins well apart, the first spiny
            b.ellipsoid(vec3(0, R.y * 1.0f, -R.z * 0.05f), vec3(0.006f * L, R.y * 0.4f, 0.05f * L), solid(fin), true, rotX(-0.4f));
            b.ellipsoid(vec3(0, R.y * 0.95f, R.z * 0.4f), vec3(0.006f * L, R.y * 0.35f, 0.05f * L), solid(fin), true, rotX(-0.35f));
            b.ellipsoid(vec3(0, -R.y * 0.85f, R.z * 0.42f), vec3(0.007f * L, R.y * 0.3f, 0.06f * L), solid(fin), true, rotX(0.35f));
        } else if (pollack) { // three dorsal fins one after the other, two anal fins
            for (int k = 0; k < 3; ++k)
                b.ellipsoid(vec3(0, R.y * 1.1f, R.z * (-0.45f + 0.42f * k)), vec3(0.007f * L, R.y * (0.62f - 0.1f * k), 0.08f * L), solid(fin), true, rotX(-0.3f));
            for (int k = 0; k < 2; ++k)
                b.ellipsoid(vec3(0, -R.y * 0.85f, R.z * (0.05f + 0.42f * k)), vec3(0.007f * L, R.y * 0.3f, 0.08f * L), solid(fin), true, rotX(0.3f));
        } else if (catfish) { // small tall dorsal fin, adipose fin, long low anal fin
            b.ellipsoid(vec3(0, R.y * 1.05f, -R.z * 0.3f), vec3(0.008f * L, R.y * 0.55f, 0.06f * L), solid(fin), true, rotX(-0.3f));
            b.ellipsoid(vec3(0, R.y * 0.85f, R.z * 0.45f), vec3(0.008f * L, R.y * 0.3f, 0.09f * L), solid(back));
            b.ellipsoid(vec3(0, -R.y * 0.85f, R.z * 0.45f), vec3(0.008f * L, R.y * 0.3f, 0.12f * L), solid(fin), true, rotX(0.2f));
        } else if (archer) { // dorsal fin set far back above the long anal fin, both spiny
            b.ellipsoid(vec3(0, R.y * 0.95f, R.z * 0.4f), vec3(0.007f * L, R.y * 0.4f, 0.1f * L), solid(spot), true, rotX(-0.3f));
            b.ellipsoid(vec3(0, -R.y * 0.85f, R.z * 0.3f), vec3(0.007f * L, R.y * 0.4f, 0.15f * L), solid(fin), true, rotX(0.25f));
        } else if (piranha) { // dorsal fin, adipose fin, a long dark anal fin
            b.ellipsoid(vec3(0, R.y * 1.0f, R.z * 0.05f), vec3(0.007f * L, R.y * 0.35f, 0.08f * L), solid(fin), true, rotX(-0.35f));
            b.ellipsoid(vec3(0, R.y * 0.6f, R.z * 0.72f), vec3(0.006f * L, 0.025f * L, 0.03f * L), solid(back));
            b.ellipsoid(vec3(0, -R.y * 0.8f, R.z * 0.4f), vec3(0.007f * L, R.y * 0.25f, 0.14f * L), solid(spot), true, rotX(0.25f));
        } else if (wrasse || cichlid) { // one long dorsal fin, spiny in front, and a long anal fin
            b.fill(vec3(-0.008f * L, R.y * 0.6f, -R.z * 0.5f), vec3(0.008f * L, R.y * 1.35f, R.z * 0.8f), [&](vec3 p) -> u16 {
                if (std::abs(p.x) > 0.005f * L + 0.4f * sp.modelVoxel) return 0;
                const float u = (p.z / R.z + 0.5f) / 1.3f; // 0 front .. 1 rear
                const float top = R.y * (0.95f + 0.3f * std::sin(u * 3.0f)), x = p.z / R.z, body = R.y * std::sqrt(std::max(0.0f, 1.0f - x * x));
                const bool spine = u < 0.55f && std::fmod(u * 40.0f, 1.0f) < 0.35f; // spiny front part: ray tips stick out
                return p.y < body - 0.01f * L || p.y > top + (spine ? 0.03f * L : 0.0f) ? u16(0) : u < 0.55f && !spine && p.y > top - 0.02f * L ? u16(0) : fin;
            });
            b.ellipsoid(vec3(0, -R.y * 0.85f, R.z * 0.45f), vec3(0.008f * L, R.y * 0.3f, 0.13f * L), solid(fin), true, rotX(0.25f));
        } else if (mackerel) { // two dorsal fins far apart, finlets above and below before the tail
            b.ellipsoid(vec3(0, R.y * 1.0f, -R.z * 0.2f), vec3(0.006f * L, R.y * 0.5f, 0.08f * L), solid(fin), true, rotX(-0.45f));
            b.ellipsoid(vec3(0, R.y * 0.9f, R.z * 0.35f), vec3(0.006f * L, R.y * 0.38f, 0.05f * L), solid(fin), true, rotX(-0.35f));
            b.ellipsoid(vec3(0, -R.y * 0.85f, R.z * 0.38f), vec3(0.006f * L, R.y * 0.35f, 0.05f * L), solid(fin), true, rotX(0.35f));
            for (int k = 0; k < 4; ++k)
                for (int sgn = -1; sgn <= 1; sgn += 2)
                    b.ellipsoid(vec3(0, sgn * R.y * (0.62f - 0.1f * k), R.z * (0.55f + 0.11f * k)), vec3(0.005f * L, 0.016f * L, 0.012f * L), solid(fin));
        } else {
            b.ellipsoid(vec3(0, R.y * 1.05f, -R.z * 0.05f), vec3(0.008f * L, R.y * (deep || herring ? 0.5f : 0.42f), 0.11f * L), solid(deep || herring ? fin : back), true, rotX(-0.35f));
            b.ellipsoid(vec3(0, -R.y * 0.82f, R.z * 0.5f), vec3(0.008f * L, R.y * 0.32f, 0.07f * L), solid(fin), true, rotX(0.35f));
        }
        if (trout) b.ellipsoid(vec3(0, R.y * 0.72f, R.z * 0.7f), vec3(0.007f * L, 0.022f * L, 0.03f * L), solid(back));
        d.add("body", b.build(), -1, vec3(0));
        if (puffer && !young) {
            // The spines: about 90 short spikes over the whole body, pointing out. At rest (scale 0.9) only their tips show as
            // bumps; blown up (poseFish) they stand out of the ball.
            Sculpt sp2(sp.modelVoxel, s, -R * 1.25f - vec3(0.01f * L), R * 1.25f + vec3(0.01f * L));
            const int n = 90;
            for (int k = 0; k < n; ++k) {
                const float yy = 1.0f - 2.0f * (static_cast<float>(k) + 0.5f) / n, rr = std::sqrt(1.0f - yy * yy), ph = static_cast<float>(k) * 2.39996f;
                const vec3 dir(rr * std::cos(ph), yy, rr * std::sin(ph));
                if (dir.z < -0.75f) continue; // none on the snout
                const vec3 pt = dir * R; // on the surface
                const vec3 nrm = glm::normalize(dir / R);
                sp2.capsule(pt - nrm * (0.05f * L), pt + nrm * (0.06f * L) + vec3(0, 0, 0.02f * L), 0.007f * L, 0.0025f * L, [&](vec3 q) { return glm::length(q / R) > 1.08f ? lips : back; });
            }
            d.add("spines", sp2.build(), 0, vec3(0));
        }
        }
    }
    {
        // Tail: narrowing stalk, then the fin (forked or square). Flatfish: a flat fan beating up and down ("tail_flat").
        const float TL = (deep ? 0.32f : 0.3f) * L * (flat ? 0.55f : puffer ? 0.7f : 1.0f);
        if (flat) {
            Sculpt t(sp.modelVoxel, s, vec3(-0.15f * L, -0.03f * L, -0.02f * L), vec3(0.15f * L, 0.03f * L, TL + 0.01f));
            t.fill(vec3(-0.15f * L, -0.012f * L, 0), vec3(0.15f * L, 0.012f * L, TL), [&](vec3 p) -> u16 {
                const float u = p.z / TL;
                if (std::abs(p.y) > 0.006f * L + 0.4f * sp.modelVoxel || std::abs(p.x) > (0.05f + u * 0.09f) * L) return 0;
                return u < 0.25f ? (p.y < 0.0f ? belly : back) : fin;
            });
            d.add("tail_flat", t.build(), 0, vec3(0, 0, R.z * 0.95f) * s);
            d.m.label = male ? "Maennchen" : "Weibchen";
            return;
        }
        const float tailH = tuna ? 0.26f * L : 0.22f * L;
        Sculpt t(sp.modelVoxel, s, vec3(-0.03f * L, -tailH, -0.02f * L), vec3(0.03f * L, tailH, TL + 0.01f));
        t.capsule(vec3(0), vec3(0, 0, TL * 0.5f), tang ? 0.09f * L : R.y * 0.42f, tang ? 0.05f * L : R.y * 0.22f,
                  [&](vec3 p) { return tang ? fin : p.y > R.y * 0.12f ? back : flank; }); // tang: the yellow tail starts at the stalk
        t.fill(vec3(-0.012f * L, -tailH, TL * 0.35f), vec3(0.012f * L, tailH, TL), [&](vec3 p) -> u16 {
            const float u = (p.z - TL * 0.35f) / (TL * 0.65f), ay = std::abs(p.y) / L;
            const float halfH = catfish ? 0.02f + u * 0.06f : 0.03f + u * (deep ? 0.12f : tuna ? 0.2f : piranha ? 0.15f : 0.1f);
            if (std::abs(p.x) > 0.006f * L + 0.4f * sp.modelVoxel || ay > halfH) return 0;
            if (tuna) { // crescent: two long thin lobes swept back
                const float lobe = 0.035f + u * 0.2f;
                if (ay > lobe || (u > 0.3f && ay < (u - 0.3f) * 0.3f + 0.02f && u > 0.45f)) return 0;
                return u < 0.25f ? (p.y > 0.0f ? back : flank) : fin;
            }
            if (forked && u > (mackerel ? 0.4f : 0.45f) && ay < (u - (mackerel ? 0.4f : 0.45f)) * (mackerel ? 0.24f : 0.2f)) return 0; // forked: a V cut into the rear edge
            if (cod && u > 0.85f && ay < 0.02f) return 0; // nearly square, a hint of a notch
            if (pollack && u > 0.8f && ay < (u - 0.8f) * 0.25f) return 0; // slightly notched
            if ((wrasse || cichlid || archer || lion || puffer) && u > 0.6f && ay > halfH * (1.0f - 1.6f * (u - 0.6f) * (u - 0.6f) * 6.0f)) return 0; // rounded
            if (catfish && u > 0.2f) return red; // redtail catfish: the bright red tail
            if (lion && u > 0.2f && valueNoise3(p / L * 90.0f, fs) > 0.58f) return spot; // lionfish: rows of dark dots
            if (piranha && u > 0.85f) return spot; // a dark rim
            if (tang && u > 0.75f && ay > halfH * (0.6f + (u - 0.75f) * 1.6f)) return 0; // shallow crescent
            return u < 0.2f && !tang ? (p.y > 0.0f ? back : flank) : fin;
        });
        d.add("tail", t.build(), 0, vec3(0, 0, R.z * 0.92f) * s);
    }
    d.m.label = wrasse || tuna || parrot || tang || barracuda || cichlid || piranha || catfish || archer || lion || puffer ? (male ? "Maennchen" : "Weibchen") : male ? "Milchner" : "Rogner";
}

// ---------------------------------------------------------------------------------------------------------------
// Common pipistrelle (Pipistrellus pipistrellus, D-C26): tiny brown body, dark face and ears, wide dark membrane
// wings (parts wing_l/wing_r beat around z). Origin at the body. Young paler and smaller.
// ---------------------------------------------------------------------------------------------------------------
void buildBat(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    (void)seed;
    const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 0.97f : 1.03f);
    Palette& pal = d.m.palette;
    const float pale = young ? 0.35f : juv ? 0.15f : 0.0f;
    const u16 fur = pal.add(glm::mix(pickColor(a, "fur", rng, 0.06f), vec3(0.45f, 0.4f, 0.36f), pale), 0.08f);
    const u16 face = pal.add(pickColor(a, "face", rng, 0.05f), 0.05f);
    const u16 wing = pal.add(glm::mix(pickColor(a, "wing", rng, 0.05f), vec3(0.3f, 0.26f, 0.24f), pale), 0.05f);
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.03f, -0.03f, -0.04f), vec3(0.03f, 0.03f, 0.04f));
        b.ellipsoid(vec3(0, 0, 0.004f), vec3(0.011f, 0.01f, 0.022f), solid(fur));
        b.sphere(vec3(0, 0.003f, -0.02f), 0.008f, solid(fur));
        b.capsule(vec3(0, 0.003f, -0.026f), vec3(0, 0.002f, -0.03f), 0.004f, 0.003f, solid(face));
        for (int side = -1; side <= 1; side += 2) b.ellipsoid(vec3(0.005f * side, 0.012f, -0.02f), vec3(0.0025f, 0.006f, 0.002f), solid(face));
        b.capsule(vec3(0, 0, 0.022f), vec3(0, -0.002f, 0.036f), 0.002f, 0.001f, solid(wing)); // tail in the membrane
        d.add("body", b.build(), -1, vec3(0));
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        Sculpt w(sp.modelVoxel, s, vec3(-0.12f, -0.01f, -0.04f), vec3(0.12f, 0.01f, 0.05f));
        // Membrane: thin, widest at the body, scalloped trailing edge, the arm bones along the front.
        w.fill(vec3(0.0f, -0.002f, -0.03f) * vec3(x, 1, 1) - vec3(x < 0 ? 0.11f : 0.0f, 0, 0), vec3(x < 0 ? 0.0f : 0.11f, 0.002f, 0.035f), [&](vec3 p) -> u16 {
            const float u = std::abs(p.x) / 0.11f;
            if (u > 1.0f) return 0;
            const float front = -0.012f - 0.012f * u, back = 0.03f * (1.0f - u * u) + 0.004f * std::cos(u * 18.0f);
            if (p.z < front || p.z > back) return 0;
            return wing;
        });
        w.capsule(vec3(0), vec3(0.11f * x, 0.0f, -0.024f), 0.0018f, 0.0012f, solid(face));
        d.add(side < 0 ? "wing_l" : "wing_r", w.build(), 0, vec3(0.008f * x, 0.002f, -0.006f) * s);
    }
    d.m.label = male ? "Maennchen" : "Weibchen";
}

// ---------------------------------------------------------------------------------------------------------------
// Firefly (Lampyris noctiluca, D-C26): dark brown, flat, a pale shield over the head, two yellow-green glowing segments
// at the end of the abdomen (part "lamp", emissive). Larvae: black segmented, two small glowing spots.
// ---------------------------------------------------------------------------------------------------------------
void buildFirefly(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    (void)seed;
    const bool larva = age == Age::Baby;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age);
    Palette& pal = d.m.palette;
    const u16 body = pal.add(pickColor(a, larva ? "larva" : "body", rng, 0.05f), 0.06f);
    const u16 shield = pal.add(pickColor(a, "shield", rng, 0.04f), 0.05f);
    const u16 light = pal.add(pickColor(a, "light", rng, 0.03f), 0.02f, true);
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.006f, -0.004f, -0.008f), vec3(0.006f, 0.004f, 0.009f));
        if (larva) {
            for (int k = 0; k < 6; ++k) b.ellipsoid(vec3(0, 0, -0.006f + k * 0.0022f), vec3(0.0024f, 0.0012f, 0.0014f), solid(body));
        } else {
            b.ellipsoid(vec3(0, 0, 0.001f), vec3(0.0022f, 0.0014f, 0.0055f), solid(body));
            b.ellipsoid(vec3(0, 0.0004f, -0.0045f), vec3(0.0026f, 0.0008f, 0.002f), solid(shield)); // shield over the head
        }
        d.add("body", b.build(), -1, vec3(0));
    }
    {
        Sculpt l(sp.modelVoxel, s, vec3(-0.004f), vec3(0.004f));
        l.ellipsoid(vec3(0), larva ? vec3(0.0014f, 0.001f, 0.001f) : vec3(0.0026f, 0.0018f, 0.0026f), solid(light));
        d.add("lamp", l.build(), 0, vec3(0, -0.0003f, larva ? 0.0075f : 0.0055f) * s);
    }
    d.m.label = larva ? "Larve" : male ? "Maennchen" : "Weibchen";
}

// ---------------------------------------------------------------------------------------------------------------
// Honeybee and bumblebee (D-C27): head, hairy thorax, striped abdomen, pale wings as parts wing_l/wing_r (they beat
// around z and lie back over the abdomen when sitting), hanging legs with pollen baskets on workers. Honeybee: amber and
// dark brown bands; drones bigger-eyed and blunt. Bumblebee (body "bumblebee", Bombus terrestris): round, black with a
// yellow collar and band and a white tail, smoky wings, short. Young bees: paler, greyer hair.
// ---------------------------------------------------------------------------------------------------------------
void buildBee(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    (void)seed;
    const bool bumble = sp.body == "bumblebee";
    const bool young = age == Age::Baby && !bumble; // honeybee: freshly hatched, still downy grey
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 1.12f : 1.0f);
    Palette& pal = d.m.palette;
    const float pale = young ? 0.45f : 0.0f;
    const vec3 grey(0.55f, 0.53f, 0.5f);
    const u16 dark = pal.add(pickColor(a, "dark", rng, 0.04f), 0.06f);
    const u16 hair = pal.add(glm::mix(pickColor(a, "hair", rng, 0.05f), grey, pale), 0.10f);
    const u16 band = pal.add(glm::mix(pickColor(a, "band", rng, 0.05f), grey, pale * 0.6f), 0.08f);
    const u16 tail = pal.add(pickColor(a, bumble ? "tail" : "dark", rng, 0.03f), 0.05f);
    const u16 eye = pal.add(pickColor(a, "eye", rng, 0.02f), 0.03f);
    const u16 wing = pal.add(pickColor(a, "wing", rng, 0.03f), 0.03f);
    const u16 pollen = pal.add(pickColor(a, "pollen", rng, 0.10f), 0.10f);
    const u16 face = male && bumble ? band : dark; // bumblebee drones: yellow face tuft
    // Body (meters, forward -z): bumblebee about 1.6x a honeybee and rounder.
    const float k = bumble ? 1.6f : 1.0f;
    const float round = bumble ? 1.25f : 1.0f;
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.008f, -0.008f, -0.012f) * k, vec3(0.008f, 0.006f, 0.012f) * k);
        // Head with the compound eyes (drones: eyes meeting on top).
        const vec3 hc = vec3(0, 0.0, -0.0048f) * k;
        b.ellipsoid(hc, vec3(0.0017f, 0.0017f, 0.0012f) * k, solid(face));
        const float eyeR = male ? 0.0011f : 0.0007f;
        for (int side = -1; side <= 1; side += 2)
            b.ellipsoid(hc + vec3(0.0012f * side, male ? 0.0005f : 0.0002f, 0.0001f) * k, vec3(0.6f, 1.0f, 0.8f) * eyeR * k, solid(eye), false);
        // Thorax: hairy; the bumblebee's front edge is a yellow collar.
        b.ellipsoid(vec3(0, 0.0002f, -0.0018f) * k, vec3(0.0021f, 0.002f, 0.0021f) * k * round, [&](vec3 p) -> u16 {
            if (bumble && p.z < -0.0028f * k) return band;
            return bumble ? dark : hair;
        });
        // Abdomen: bands front to back (drones blunt and wider).
        const vec3 ar = vec3(male ? 0.0024f : 0.0021f, 0.0019f, male ? 0.0036f : 0.004f) * k * round;
        b.ellipsoid(vec3(0, -0.0003f, 0.0032f) * k, ar, [&](vec3 p) -> u16 {
            const float u = (p.z / k - 0.0002f) / 0.0072f; // 0 at the waist .. 1 at the tip
            if (bumble) return u < 0.18f ? dark : u < 0.42f ? band : u < 0.68f ? dark : tail;
            return u < 0.3f ? band : u < 0.42f ? dark : u < 0.62f ? band : u < 0.72f ? hair : dark; // amber front, dark tip
        });
        // Legs hanging below the thorax; workers carry pollen in the baskets of the hind legs.
        for (int side = -1; side <= 1; side += 2) {
            const float x = static_cast<float>(side);
            for (int l = 0; l < 3; ++l) {
                const float z = (-0.0028f + 0.0012f * static_cast<float>(l)) * k;
                b.capsule(vec3(0.0011f * x * k, -0.0012f * k, z), vec3(0.0018f * x * k, -0.0026f * k, z + 0.0010f * k * static_cast<float>(l)),
                          0.00035f * k, 0.00025f * k, solid(dark));
            }
            if (!male && rng.chance(bumble ? 0.5f : 0.6f)) b.sphere(vec3(0.002f * x, -0.0026f, 0.0011f) * k, 0.0008f * k, solid(pollen), false);
        }
        d.add("body", b.build(), -1, vec3(0));
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        // Wing: a flat oval pointing out and back from the root on the thorax.
        const vec2 dir = glm::normalize(vec2(0.6f * x, 0.8f));
        const float len = (bumble ? 0.0042f : 0.0048f) * k, wid = (bumble ? 0.0011f : 0.0012f) * k;
        Sculpt w(sp.modelVoxel, s, vec3(-0.008f, -0.001f, -0.002f) * k, vec3(0.008f, 0.001f, 0.008f) * k);
        w.fill(vec3(-len, -0.0003f * k, -len), vec3(len, 0.0003f * k, len), [&](vec3 p) -> u16 {
            const float along = p.x * dir.x + p.z * dir.y, across = -p.x * dir.y + p.z * dir.x;
            if (along < 0) return 0;
            const float u = along / len - 0.5f, v = across / wid;
            return u * u * 4.0f + v * v <= 1.0f ? wing : u16(0);
        });
        d.add(side < 0 ? "wing_l" : "wing_r", w.build(), 0, vec3(0.0006f * x, 0.0018f, -0.0022f) * k * s);
    }
    if (bumble) d.m.label = male ? "Drohne" : age == Age::Baby ? "kleine Arbeiterin" : age == Age::Juvenile ? "Arbeiterin" : "Koenigin";
    else d.m.label = male ? "Drohne" : age == Age::Baby ? "Jungbiene" : "Arbeiterin";
}

// ---------------------------------------------------------------------------------------------------------------
// Red wood ant (Formica rufa, D-C38): worker 4-9 mm, head and mesosoma rust red with dark patches on top of the head
// and the front of the thorax, a scale-like petiole, gaster black-brown and glossy. Parts: "body" (mesosoma, root),
// "head" (mandibles, elbowed antennae), "gaster", "legs_l", "legs_r" (three legs each, swung as one in the gait) and
// "load" (a pine needle, a twig or a green caterpillar in the mandibles, scaled to 0 when not carrying).
// Babies are small workers (minors), juveniles freshly hatched callows, paler and greyish.
// ---------------------------------------------------------------------------------------------------------------
void buildAnt(Draft& d, const SpeciesDef& sp, Rng& rng, bool /*male*/, Age age, u64 seed) {
    (void)seed;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age);
    Palette& pal = d.m.palette;
    const float pale = age == Age::Juvenile ? 0.5f : 0.0f; // callows: the cuticle is still soft and light
    const vec3 callow = pickColor(a, "callow", rng, 0.04f, "#b8a080");
    auto col = [&](const char* key, float jitter, float var) { return pal.add(glm::mix(pickColor(a, key, rng, jitter), callow, pale), var); };
    const u16 red = col("red", 0.06f, 0.06f), dark = col("dark", 0.04f, 0.05f), gaster = col("gaster", 0.04f, 0.04f);
    const u16 leg = col("leg", 0.05f, 0.05f), eye = pal.add(pickColor(a, "eye", rng, 0.02f), 0.02f);
    // Load: needle (red-brown), twig (grey-brown) or prey (green), one per variant.
    const char* loads[] = {"needle", "twig", "prey"};
    const int loadKind = rng.rangeInt(0, 2);
    const u16 load = pal.add(pickColor(a, loads[loadKind], rng, 0.08f), 0.08f);
    const vec3 lo(-0.004f, -0.0008f, -0.0036f), hi(0.004f, 0.0028f, 0.0036f);
    {   // Mesosoma: a narrow hump, dark on the front top; the petiole scale behind it.
        Sculpt b(sp.modelVoxel, s, lo, hi);
        b.capsule(vec3(0, 0.0012f, -0.0012f), vec3(0, 0.0010f, 0.0005f), 0.00048f, 0.00036f, [&](vec3 p) -> u16 {
            return p.y > 0.0014f && p.z < -0.0006f ? dark : red;
        });
        b.ellipsoid(vec3(0, 0.0012f, 0.0010f), vec3(0.00028f, 0.00045f, 0.00016f), solid(red));
        d.add("body", b.build(), -1, vec3(0));
    }
    {   // Head with eyes, mandibles and elbowed antennae; pivot at the neck.
        Sculpt h(sp.modelVoxel, s, lo, hi);
        const vec3 hc(0, 0.0002f, -0.0007f);
        h.ellipsoid(hc, vec3(0.00068f, 0.00058f, 0.00064f), [&](vec3 p) -> u16 { return p.y > hc.y + 0.00025f ? dark : red; });
        for (int side = -1; side <= 1; side += 2) {
            const float x = static_cast<float>(side);
            h.sphere(hc + vec3(0.00058f * x, 0.00012f, 0.0001f), 0.00018f, solid(eye), false);
            h.capsule(hc + vec3(0.0002f * x, -0.0002f, -0.0005f), hc + vec3(0.00008f * x, -0.00022f, -0.0009f), 0.00014f, 0.0001f, solid(dark));
            const vec3 root = hc + vec3(0.00025f * x, 0.0004f, -0.00045f), elbow = root + vec3(0.0004f * x, 0.0005f, 0.0001f);
            h.capsule(root, elbow, 0.0001f, 0.0001f, solid(red));
            h.capsule(elbow, elbow + vec3(0.0003f * x, -0.0002f, -0.0012f), 0.0001f, 0.00012f, solid(dark));
        }
        d.add("head", h.build(), 0, vec3(0, 0.001f, -0.0017f) * s);
    }
    {   // Gaster: glossy dark oval behind the petiole; pivot at the waist.
        Sculpt g(sp.modelVoxel, s, lo, hi);
        g.ellipsoid(vec3(0, 0.0001f, 0.0013f), vec3(0.00085f, 0.00075f, 0.0012f), solid(gaster));
        d.add("gaster", g.build(), 0, vec3(0, 0.0011f, 0.0012f) * s);
    }
    for (int side = -1; side <= 1; side += 2) {
        // Three legs: up from the thorax to the knee, down and outwards to the foot (y = 0 at the ground).
        const float x = static_cast<float>(side);
        Sculpt l(sp.modelVoxel, s, lo, hi);
        for (int k = 0; k < 3; ++k) {
            const float z = -0.0008f + 0.0007f * static_cast<float>(k);
            const vec3 hip(0.0001f * x, 0, z), knee(0.0012f * x, 0.0005f, z + (k - 1) * 0.0005f), foot(0.0024f * x, -0.0008f, z + (k - 1) * 0.0014f);
            l.capsule(hip, knee, 0.00014f, 0.00012f, solid(leg));
            l.capsule(knee, foot, 0.00012f, 0.0001f, solid(leg));
        }
        d.add(side < 0 ? "legs_l" : "legs_r", l.build(), 0, vec3(0.0003f * x, 0.0008f, 0) * s);
    }
    {   // Load in the mandibles, crosswise (a needle is longer than the ant).
        Sculpt l(sp.modelVoxel, s, vec3(-0.007f, -0.001f, -0.002f), vec3(0.007f, 0.001f, 0.002f));
        if (loadKind == 2) l.ellipsoid(vec3(0), vec3(0.0018f, 0.0005f, 0.0005f), solid(load));
        else l.capsule(vec3(-0.0055f, 0.0002f, 0.0003f), vec3(0.0055f, -0.0002f, -0.0003f), 0.00012f, 0.0001f, solid(load));
        d.add("load", l.build(), 1, vec3(0, -0.0002f, -0.0019f) * s);
    }
    d.m.label = age == Age::Baby ? "kleine Arbeiterin" : age == Age::Juvenile ? "frisch geschluepft" : "Arbeiterin";
}

// Anthill of the red wood ant (D-C38): a dome of needles and twigs, 0.4-1.1 m high and 1.1-1.8 m wide, on a skirt that
// reaches into the ground (slopes), a ring of litter around its foot, entrances near the top, fresh lighter material on
// top. The surface follows `anthillHeight`, so the ants walk on it; `propSize` carries radius and height.
void buildAnthill(Draft& d, const SpeciesDef& sp, Rng& rng, u64 seed) {
    const auto& a = sp.appearance;
    constexpr float VOXEL = 0.04f;
    Palette& pal = d.m.palette;
    u16 needles[3];
    for (u16& c : needles) c = pal.add(pickColor(a, "mound", rng, 0.1f, "#6e4428"), 0.12f);
    const u16 dark = pal.add(pickColor(a, "mound", rng, 0.06f, "#6e4428") * 0.5f, 0.1f);
    const u16 fresh = pal.add(pickColor(a, "fresh", rng, 0.08f, "#9a6a40"), 0.1f);
    const u16 twig = pal.add(pickColor(a, "twig", rng, 0.08f, "#6a5a48"), 0.08f);
    const u16 hole = pal.add(pickColor(a, "hole", rng, 0.03f, "#1a120a"), 0.03f);
    const float R = rng.range(0.55f, 0.9f), H = std::clamp(R * rng.range(0.75f, 1.2f), 0.4f, 1.1f);
    Sculpt n(VOXEL, 1.0f, vec3(-1.13f, -0.35f, -1.13f), vec3(1.13f, H + 0.06f, 1.13f));
    n.fill(vec3(-R * 1.25f, -0.33f, -R * 1.25f), vec3(R * 1.25f, H + 0.05f, R * 1.25f), [&](vec3 p) -> u16 {
        const float r = std::sqrt(p.x * p.x + p.z * p.z);
        if (r > R * 1.25f || (p.y < 0.0f && r > R * 1.02f)) return u16(0);
        const float top = anthillHeight(r, R, H) + 0.03f * valueNoise3(p * 9.0f, seed);
        if (p.y > top) return u16(0);
        const float depth = top - p.y;
        const u64 cell = hash3(static_cast<i64>(std::floor(p.x * 12)), static_cast<i64>(std::floor(p.y * 12)), static_cast<i64>(std::floor(p.z * 12)), seed);
        if (depth < 0.06f && r < R * 0.55f && hashToFloat(cell) < 0.05f) return hole; // entrances
        if (depth < 0.06f && p.y > H * 0.6f) return valueNoise3(p * 11.0f, seed ^ 7) > 0.1f ? fresh : needles[cell % 3];
        return valueNoise3(p * 16.0f, seed) > 0.35f ? dark : needles[cell % 3];
    });
    for (int k = 0; k < 40; ++k) { // twigs lying on the surface
        const float ang = rng.uniform() * 6.283f, r0 = R * rng.range(0.1f, 1.05f), dirA = ang + rng.range(0.9f, 2.2f);
        const vec3 at(std::cos(ang) * r0, anthillHeight(r0, R, H) - 0.01f, std::sin(ang) * r0);
        const vec3 dir(std::cos(dirA), 0, std::sin(dirA));
        const float len = rng.range(0.08f, 0.22f);
        vec3 p0 = at - dir * len * 0.5f, p1 = at + dir * len * 0.5f;
        p0.y = anthillHeight(std::sqrt(p0.x * p0.x + p0.z * p0.z), R, H);
        p1.y = anthillHeight(std::sqrt(p1.x * p1.x + p1.z * p1.z), R, H);
        p0 = glm::clamp(p0, vec3(-1.1f, -0.3f, -1.1f), vec3(1.1f, H + 0.04f, 1.1f));
        p1 = glm::clamp(p1, vec3(-1.1f, -0.3f, -1.1f), vec3(1.1f, H + 0.04f, 1.1f));
        n.capsule(p0, p1, 0.018f, 0.014f, solid(twig), false);
    }
    d.add("body", n.build(), -1, vec3(0));
    d.m.voxel = VOXEL;
    d.m.prop = "anthill";
    d.m.label = "Ameisenhaufen";
    d.m.propSize = vec2(R, H);
}

// ---------------------------------------------------------------------------------------------------------------
// Butterflies (D-C28): slim dark body with antennae, each side one flat wing part (fore and hind wing) with the pattern
// of `appearance.pattern`: "brimstone" (leaf-shaped, sulphur yellow males, pale green-white females, an orange dot per
// wing) or "peacock" (red-brown with a big blue-yellow-black eye on each wing, dark edge). Babies are caterpillars
// (no wings): brimstone green with a pale side line, peacock black with white dots and spines. Juveniles: freshly
// hatched, a little smaller and brightest.
// ---------------------------------------------------------------------------------------------------------------
void buildButterfly(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    (void)seed;
    const auto& a = sp.appearance;
    const std::string pattern = a.value("pattern", "brimstone");
    const bool peacock = pattern == "peacock";
    const bool larva = age == Age::Baby;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age);
    Palette& pal = d.m.palette;
    const u16 body = pal.add(pickColor(a, "body", rng, 0.05f), 0.06f);
    if (larva) {
        const u16 skin = pal.add(pickColor(a, "larva", rng, 0.04f), 0.06f);
        const u16 mark = pal.add(pickColor(a, "larvaMark", rng, 0.03f), 0.04f);
        Sculpt b(sp.modelVoxel, s, vec3(-0.006f, -0.001f, -0.024f), vec3(0.006f, 0.01f, 0.022f));
        for (int k = 0; k < 11; ++k) {
            const float z = -0.016f + 0.0032f * static_cast<float>(k);
            b.ellipsoid(vec3(0, 0.003f, z), vec3(0.003f, 0.003f, 0.0022f), [&](vec3 p) -> u16 {
                if (peacock) return (p.y > 0.0042f && std::abs(p.x) > 0.0008f && k % 2 == 0) ? mark : skin; // white dots on the back
                return (p.y < 0.003f && std::abs(p.x) > 0.0018f) ? mark : skin; // pale line along the side
            });
            if (peacock && k % 2 == 1)
                for (int side = -1; side <= 1; side += 2) b.capsule(vec3(0.0014f * side, 0.005f, z), vec3(0.003f * side, 0.0075f, z), 0.0004f, 0.0003f, solid(body));
        }
        b.sphere(vec3(0, 0.003f, -0.019f), 0.0026f, solid(body)); // head
        d.add("body", b.build(), -1, vec3(0));
        d.m.label = "Raupe";
        return;
    }
    const bool fresh = age == Age::Juvenile;
    const u16 wingC = pal.add(pickColor(a, male || peacock ? "wing" : "wingFemale", rng, 0.04f) * (fresh ? 1.06f : 1.0f), 0.05f); // fresh: brightest
    const u16 dot = pal.add(pickColor(a, "dot", rng, 0.04f), 0.04f);
    const u16 edge = pal.add(pickColor(a, "edge", rng, 0.04f), 0.05f);
    const u16 ring = pal.add(pickColor(a, "ring", rng, 0.03f), 0.04f);
    const u16 blue = pal.add(pickColor(a, "eyeBlue", rng, 0.04f), 0.05f);
    const u16 black = pal.add(pickColor(a, "eyeBlack", rng, 0.02f), 0.03f);
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.004f, -0.003f, -0.016f), vec3(0.004f, 0.006f, 0.012f));
        b.capsule(vec3(0, 0, -0.008f), vec3(0, -0.0004f, 0.009f), 0.0017f, 0.0009f, solid(body));
        b.sphere(vec3(0, 0.0003f, -0.0095f), 0.0017f, solid(body));
        for (int side = -1; side <= 1; side += 2)
            b.capsule(vec3(0.0006f * side, 0.0012f, -0.0105f), vec3(0.0032f * side, 0.0042f, -0.0155f), 0.00035f, 0.0004f, solid(body));
        d.add("body", b.build(), -1, vec3(0));
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        Sculpt w(sp.modelVoxel, s, vec3(-0.032f, -0.001f, -0.024f), vec3(0.032f, 0.001f, 0.026f));
        w.fill(vec3(-0.031f, -0.0003f, -0.023f), vec3(0.031f, 0.0003f, 0.025f), [&](vec3 p) -> u16 {
            const float px = p.x * x; // outward
            if (px < 0.0005f) return 0;
            // Fore wing: an oval swept forward; brimstone with a pointed tip. Hind wing: a rounder lobe behind.
            const vec2 fq = vec2(px - 0.0145f, p.z + 0.0065f), hq = vec2(px - 0.0105f, p.z - 0.0085f);
            const float fr = (fq.x * fq.x) / (0.0155f * 0.0155f) + ((fq.y + fq.x * 0.25f) * (fq.y + fq.x * 0.25f)) / (0.0085f * 0.0085f);
            const float hr = (hq.x * hq.x) / (0.0115f * 0.0115f) + (hq.y * hq.y) / (0.0095f * 0.0095f);
            const bool tip = !peacock && px > 0.024f && px < 0.03f && std::abs(p.z + 0.0115f) < 0.0015f * (0.03f - px) / 0.006f;
            if (fr > 1.0f && hr > 1.0f && !tip) return 0;
            const bool fore = fr <= 1.0f || tip;
            if (peacock) {
                const float de = glm::length(fore ? vec2(px - 0.021f, p.z + 0.0095f) : vec2(px - 0.0125f, p.z - 0.0105f));
                if (fore ? de < 0.0018f : de < 0.0022f) return blue;
                if (fore ? de < 0.0030f : de < 0.0045f) return black;
                if (fore && de < 0.0046f) return ring;
                if ((fore ? fr : hr) > 0.78f) return edge;
                return wingC;
            }
            const float dd = glm::length(fore ? vec2(px - 0.0135f, p.z + 0.0055f) : vec2(px - 0.011f, p.z - 0.0075f));
            return dd < 0.0011f ? dot : wingC;
        });
        d.add(side < 0 ? "wing_l" : "wing_r", w.build(), 0, vec3(0.0008f * x, 0.0012f, -0.003f) * s);
    }
    d.m.label = fresh ? "frisch geschluepft" : male ? "Maennchen" : "Weibchen";
}

// ---------------------------------------------------------------------------------------------------------------
// Whales, dolphins and sharks (D-C30, D-C31), `appearance.kind`:
//   whales (body "cetacean", flukes beat up and down): "porpoise" 1.6 m, "dolphin" 2.8 m (beak, tall curved fin),
//   "humpback" 13.5 m (white throat pleats, knobs, hump fin, very long white flippers, bushy blow), "blue" 27 m (slender,
//   mottled blue-grey, tiny fin far back, tall slender blow), "fin" 20 m (slender, grey, white right jaw, small curved fin),
//   "sperm" 16 m (huge blunt box head, wrinkled dark skin, low hump, blow angled forward and left), "orca" 7 m (black and
//   white, eye patch, grey saddle, bulls with a tall straight fin);
//   sharks (body "shark", caudal fin upright, beats sideways): "basking" 9 m (gaping mouth, gill slits round the head,
//   big fin at the surface), "white" 5.5 m (grey over white, black fin tips, crescent tail), "blueshark" 3 m (indigo and
//   bright blue, long pectoral fins, long upper tail lobe).
// The trunk is a chain of parts (body, rear, rear2, rear3) short enough for the 64-voxel limit of instance models; then
// flukes or caudal fin, flippers or pectorals, and the blow, which grows while surfacing.
// ---------------------------------------------------------------------------------------------------------------
void buildCetacean(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const auto& a = sp.appearance;
    const std::string kind = a.value("kind", "porpoise");
    const bool shark = sp.body == "shark";
    const bool hump = kind == "humpback", dolph = kind == "dolphin", blueW = kind == "blue", finW = kind == "fin", sperm = kind == "sperm",
               orca = kind == "orca", basking = kind == "basking", whiteS = kind == "white" || kind == "megalodon", blueS = kind == "blueshark";
    const bool tipS = kind == "blacktip"; // blacktip reef shark (D-C61): grey, white belly with a pale flank flash, black fin tips
    const bool calf = age == Age::Baby;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (orca || sperm ? (male ? 1.1f : 0.9f) : male ? 0.97f : 1.03f);
    const float L = a.value("length", 1.6f);
    const float R = L * a.value("girth", 0.12f) * (calf ? 1.12f : 1.0f);
    const float vox = sp.modelVoxel;
    Palette& pal = d.m.palette;
    const u16 back = pal.add(pickColor(a, "back", rng, 0.04f), 0.06f);
    const u16 flank = pal.add(pickColor(a, "flank", rng, 0.04f), 0.06f);
    const u16 belly = pal.add(pickColor(a, "belly", rng, 0.04f), 0.05f);
    const u16 eye = pal.add(pickColor(a, "eye", rng, 0.02f), 0.03f);
    const u16 blowC = pal.add(pickColor(a, "blow", rng, 0.02f), 0.04f);
    const u16 mark = pal.add(pickColor(a, "mark", rng, 0.03f, "#e8e8e4"), 0.04f);
    const u16 dark = pal.add(pickColor(a, "dark", rng, 0.03f, "#101010"), 0.04f);
    const u16 knob = pal.add(pickColor(a, "back", rng, 0.04f) * 0.8f, 0.05f);
    const u64 ns = hashCombine(seed, 0xCE7);
    const float zNose = -0.5f * L, zEnd = (shark ? 0.4f : 0.42f) * L; // trunk: nose .. tail base
    auto tOf = [&](float z) { return (z - zNose) / (zEnd - zNose); };
    auto radius = [&](float z) {
        const float t = tOf(z);
        if (t < 0 || t > 1) return 0.0f;
        float r;
        if (shark) {
            r = t < 0.28f ? std::pow(t / 0.28f, basking ? 0.35f : 0.6f) : t < 0.45f ? 1.0f : 1.0f - 0.86f * std::pow((t - 0.45f) / 0.55f, 1.1f);
            if (basking && t < 0.28f) r = std::max(r, 0.6f);
        } else if (sperm) {
            r = t < 0.34f ? 0.95f * (t < 0.05f ? 0.8f + 0.2f * t / 0.05f : 1.0f) : 1.0f - 0.9f * std::pow((t - 0.34f) / 0.66f, 1.2f); // the box head, rounded front
        } else {
            const float peak = blueW || finW ? 0.38f : 0.32f;
            r = t < peak ? std::sqrt(t / peak) : 1.0f - 0.88f * std::pow((t - peak) / (1.0f - peak), 1.25f);
            if (dolph && t < 0.07f) r = 0.28f + 0.4f * t / 0.07f; // the beak
        }
        return R * std::max(r, 0.06f);
    };
    // Dorsal fin: position (z), height, half length, curved back.
    float fz = -0.04f * L, fh = 0.07f * L, fl = 0.09f * L;
    bool falcate = false, finOn = !hump && !sperm;
    if (dolph) fh = 0.12f * L, fl = 0.11f * L, falcate = true;
    if (blueW) fz = 0.26f * L, fh = 0.012f * L, fl = 0.03f * L, falcate = true;
    if (finW) fz = 0.2f * L, fh = 0.03f * L, fl = 0.04f * L, falcate = true;
    if (orca) fz = -0.05f * L, fh = (male ? 0.24f : 0.13f) * L, fl = 0.1f * L, falcate = !male;
    if (shark) fz = -0.07f * L, fh = (basking ? 0.13f : blueS ? 0.07f : 0.1f) * L, fl = 0.09f * L, falcate = true;
    if (calf) fh *= 0.7f;
    auto finAt = [&](vec3 p) {
        if (!finOn) return false;
        const float h = (p.y - radius(fz) * 0.8f) / fh;
        if (h < 0 || h > 1 || std::abs(p.x) > R * 0.1f * (1.0f - h) + 0.5f * vox) return false;
        const float lead = fz - fl * (1.0f - h) + (falcate ? fl * 0.9f * h * h : 0.0f);
        const float trail = fz + fl * (falcate ? 0.4f + 0.6f * h * h : (1.0f - h) * 0.6f);
        return p.z >= lead && p.z <= trail;
    };
    auto skin = [&](vec3 p, float r) -> u16 {
        const float v = p.y / std::max(r, 1e-4f), t = tOf(p.z), side = std::abs(p.x) / std::max(r, 1e-4f);
        if (shark) {
            if (basking && t < 0.03f && std::abs(v) < 0.7f) return dark; // the gaping mouth
            const bool gills = basking ? (t > 0.1f && t < 0.24f && std::fmod((t - 0.1f) / 0.028f, 1.0f) < 0.25f)
                                       : (t > 0.17f && t < 0.25f && side > 0.6f && v > -0.4f && v < 0.3f && std::fmod((t - 0.17f) / 0.017f, 1.0f) < 0.3f);
            if (gills) return basking ? mark : dark;
            if (whiteS) return v > -0.15f + 0.1f * std::sin(t * 20.0f) ? back : belly; // sharp line, a little wavy
            if (blueS) return v > 0.35f ? back : v > -0.35f ? flank : belly;
            if (tipS) { // the pale flash reaches up the rear flank like a wedge
                if (t > 0.45f && t < 0.75f && v < 0.1f - 0.5f * std::abs(t - 0.6f) / 0.15f && v > -0.55f && side > 0.5f) return mark;
                return v > -0.2f ? back : belly;
            }
            return valueNoise3(p * (8.0f / L), ns) > 0.62f ? flank : back; // basking: mottled
        }
        if (hump) {
            if (v < -0.35f && p.z < 0.05f * L) return (static_cast<int>(std::floor(p.x / (0.05f * L))) & 1) ? belly : flank; // throat pleats
            if (v < -0.55f) return belly;
            if (v > 0.55f && p.z < -0.3f * L && valueNoise3(p * (6.0f / L * 12.0f), ns) > 0.62f) return knob; // knobs on the head
            return back;
        }
        if (blueW) {
            if (v < -0.55f) return belly;
            return valueNoise3(p * (60.0f / L), ns) > 0.6f ? flank : back; // mottled
        }
        if (finW) {
            if (t < 0.2f && p.x > 0 && v < -0.1f) return mark; // the white right lower jaw
            return v < -0.4f ? belly : v < 0.1f ? flank : back;
        }
        if (sperm) {
            if (t < 0.32f && v < -0.75f && side < 0.45f) return mark; // white lips of the narrow lower jaw
            return valueNoise3(p * (25.0f / L), ns) > 0.6f ? knob : back; // wrinkled
        }
        if (orca) {
            if (t > 0.1f && t < 0.19f && v > -0.05f && v < 0.45f && side > 0.55f) return mark; // eye patch
            if (v < -0.45f && t < 0.75f) return belly;
            if (t > 0.5f && t < 0.62f && v > 0.62f) return flank; // grey saddle behind the fin
            if (t > 0.55f && t < 0.72f && v < -0.1f && v > -0.6f && side > 0.5f) return belly; // flank sweep
            return back;
        }
        if (v > 0.35f) return back;
        if (v > -0.3f) return dolph ? flank : (v > 0.0f ? back : flank);
        return belly;
    };
    auto shape = [&](vec3 p) -> u16 { // world (unsegmented) coordinates
        const float r = radius(p.z);
        if (r > 0) {
            const float ry = r * (hump ? 0.9f : shark ? 0.85f : 0.95f);
            const bool head = sperm && tOf(p.z) < 0.34f; // the sperm whale's head: narrow and deep, rounded box
            const float qx = p.x / (head ? r * 0.78f : r), qy = p.y / (head ? r * 1.02f : ry);
            const bool inside = head ? std::pow(std::abs(qx), 2.8f) + std::pow(std::abs(qy), 2.8f) <= 1.0f : qx * qx + qy * qy <= 1.0f;
            if (inside) return skin(p, r);
        }
        if (finAt(p)) return shark && (whiteS || tipS) && p.y > radius(fz) * 0.8f + fh * (tipS ? 0.72f : 0.85f) ? dark : back;
        if ((hump || sperm) && glm::length((p - vec3(0, radius(sperm ? 0.15f * L : 0.12f * L) * 0.85f, sperm ? 0.15f * L : 0.12f * L)) /
                                           vec3(R * 0.12f, R * (sperm ? 0.18f : 0.32f), 0.05f * L)) <= 1.0f)
            return back; // hump with a small fin (humpback) or the low hump (sperm whale)
        return 0;
    };
    // Trunk chain: as many parts as the 64-voxel limit needs (at most 4).
    const float segMax = 52.0f * vox / s;
    const int nSeg = std::clamp(static_cast<int>(std::ceil((zEnd - zNose) / segMax)), 2, 4);
    std::vector<float> zs(nSeg + 1);
    for (int k = 0; k <= nSeg; ++k) zs[k] = zNose + (zEnd - zNose) * static_cast<float>(k) / static_cast<float>(nSeg);
    const float yTop = std::max(R * 1.3f, finOn ? radius(fz) * 0.8f + fh + vox : 0.0f), pad = 2.0f * vox / s;
    int last = -1;
    for (int k = 0; k < nSeg; ++k) {
        const float origin = k == 0 ? 0.0f : zs[k];
        const float z0 = zs[k] - (k == 0 ? pad : 0.0f), z1 = zs[k + 1] + (k == nSeg - 1 ? pad : 0.0f);
        Sculpt b(vox, s, vec3(-R * 1.25f, -R * 1.2f, z0 - origin - pad), vec3(R * 1.25f, yTop, z1 - origin + pad));
        b.fill(vec3(-R * 1.25f, -R * 1.2f, z0 - origin), vec3(R * 1.25f, yTop, z1 - origin), [&](vec3 p) { return shape(vec3(p.x, p.y, p.z + origin)); });
        if (k == 0)
            for (int side = -1; side <= 1; side += 2) { // eyes low on the head
                const float ez = zNose + (sperm ? 0.3f : shark ? 0.1f : 0.13f) * L;
                b.sphere(vec3(radius(ez) * 0.72f * side, -R * (sperm ? 0.35f : 0.12f), ez), std::max(R * 0.07f, vox * 0.6f), solid(eye), false);
            }
        static const char* names[] = {"body", "rear", "rear2", "rear3"};
        const float parentOrigin = k <= 1 ? 0.0f : zs[k - 1];
        last = d.add(names[k], b.build(), k - 1, vec3(0, 0, origin - parentOrigin) * s);
    }
    const float lastOrigin = zs[nSeg - 1];
    if (!shark) { // flukes, flat
        const float W = (hump ? 0.17f : blueW || finW ? 0.12f : sperm ? 0.14f : 0.13f) * L, C = (hump ? 0.07f : 0.06f) * L; // half span, chord
        Sculpt f(vox, s, vec3(-W * 1.05f, -0.03f * L, -0.01f * L), vec3(W * 1.05f, 0.03f * L, C * 1.3f));
        f.fill(vec3(-W, -0.012f * L, 0), vec3(W, 0.012f * L, C * 1.2f), [&](vec3 p) -> u16 {
            const float u = std::abs(p.x) / W; // 0 at the notch .. 1 at the tip
            const float lead = C * 0.15f * u * u * 2.0f, trail = C * (1.0f - 0.85f * u * u) + C * 0.25f * u;
            if (p.z < lead || p.z > trail || u > 1.0f) return 0;
            if (hump && p.z > trail - C * 0.12f && valueNoise3(p * 30.0f, ns) > 0.5f) return 0; // ragged trailing edge
            return hump && p.y < 0 ? belly : back; // humpbacks: white undersides
        });
        d.add("flukes", f.build(), last, vec3(0, 0, zEnd - lastOrigin) * s);
    } else { // caudal fin, upright: upper lobe longer (blue shark: much longer), white shark nearly a crescent
        const float Hu = (blueS ? 0.2f : 0.15f) * L, Hl = (whiteS ? 0.13f : blueS ? 0.06f : 0.09f) * L, C = (blueS ? 0.16f : 0.12f) * L;
        auto inTri = [](vec2 p, vec2 a0, vec2 b0, vec2 c0) {
            auto cr = [](vec2 u, vec2 v, vec2 w) { return (v.x - u.x) * (w.y - u.y) - (v.y - u.y) * (w.x - u.x); };
            const float d1 = cr(a0, b0, p), d2 = cr(b0, c0, p), d3 = cr(c0, a0, p);
            return !((d1 < 0 || d2 < 0 || d3 < 0) && (d1 > 0 || d2 > 0 || d3 > 0));
        };
        Sculpt f(vox, s, vec3(-0.03f * L, -Hl * 1.1f, -0.02f * L), vec3(0.03f * L, Hu * 1.1f, C * 1.1f));
        f.fill(vec3(-R * 0.08f - vox, -Hl * 1.05f, 0), vec3(R * 0.08f + vox, Hu * 1.05f, C * 1.05f), [&](vec3 p) -> u16 {
            const vec2 q(p.z, p.y);
            const bool up = inTri(q, vec2(-0.02f * L, -0.03f * L), vec2(C, Hu), vec2(C * 0.42f, 0.0f));
            const bool low = inTri(q, vec2(-0.02f * L, 0.03f * L), vec2(C * 0.8f, -Hl), vec2(C * 0.42f, 0.0f));
            if (!up && !low) return 0;
            if (tipS && (p.y > Hu * 0.72f || p.y < -Hl * 0.6f || (p.z > C * 0.55f && p.z < C * 0.75f && p.y < Hu * 0.3f))) return dark; // black lobe tips, a dark rear edge
            return whiteS && (p.y > Hu * 0.85f || p.y < -Hl * 0.85f) ? dark : back;
        });
        d.add("caudal", f.build(), last, vec3(0, 0, zEnd - lastOrigin) * s);
    }
    for (int side = -1; side <= 1; side += 2) { // flippers (whales) or pectoral fins (sharks): flat blades
        const float x = static_cast<float>(side);
        const float FL = (hump ? 0.31f : shark ? (blueS ? 0.24f : 0.16f) : orca ? 0.15f : sperm ? 0.09f : blueW || finW ? 0.11f : 0.14f) * L;
        const float FW = (hump ? 0.045f : shark ? 0.06f : orca ? 0.07f : 0.05f) * L;
        const vec3 dir = shark ? glm::normalize(vec3(0.8f * x, -0.35f, 0.45f)) : glm::normalize(vec3(0.75f * x, -0.45f, 0.45f));
        const vec3 lo(x < 0 ? -FL * 1.05f : -FW * 1.5f, -FL * 0.7f, -FW * 1.5f), hi(x < 0 ? FW * 1.5f : FL * 1.05f, 0.04f * L, FL * 0.6f); // one side only (64-voxel limit)
        Sculpt fl(vox, s, lo, hi);
        const vec3 n = glm::normalize(glm::cross(dir, vec3(0, 0, 1))); // the thin axis
        fl.fill(lo, hi, [&](vec3 p) -> u16 {
            const float t = glm::dot(p, dir) / FL;
            if (t < 0 || t > 1) return 0;
            const vec3 q = p - dir * (t * FL);
            const float thick = std::abs(glm::dot(q, n)), wide = glm::length(q - n * glm::dot(q, n));
            if (thick > std::max(FW * 0.22f * (1.0f - 0.5f * t), vox * 0.6f) || wide > FW * (1.0f - (orca ? 0.2f : 0.55f) * t)) return 0;
            if (hump && valueNoise3(p * 25.0f, ns) > 0.72f) return knob; // knobbly edge
            if ((whiteS && t > 0.8f) || (tipS && t > 0.72f)) return dark; // black tips
            return hump ? belly : back;
        });
        const float pz = zNose + (shark ? 0.27f : 0.2f) * L;
        d.add(side < 0 ? "flipper_l" : "flipper_r", fl.build(), 0, vec3(radius(pz) * 0.7f * x, -R * 0.45f, pz) * s);
    }
    const float blowH = hump ? 0.25f : blueW ? 0.3f : finW ? 0.25f : sperm ? 0.2f : 0.0f;
    if (blowH > 0 && !calf) { // the blow: vapour above the blowhole while surfacing; bushy, tall and slender, or slanted (sperm whale)
        const float H = blowH * L, width = hump ? 0.3f : sperm ? 0.25f : 0.14f;
        const float bz = sperm ? zNose + 0.02f * L : zNose + 0.12f * L;
        const vec3 lean = sperm ? vec3(-0.45f, 0, -0.6f) : vec3(0); // forward and to the left
        const float bx = H * (0.06f + width) + vox, lx = std::abs(lean.x) * H, lz = std::abs(lean.z) * H;
        const vec3 lo(-bx - lx, 0, -bx - lz), hi(bx, H, bx); // leans only forward (-z) and left (-x)
        Sculpt bw(vox, s, lo, hi + vec3(0, 0.05f * H, 0));
        bw.fill(lo, hi, [&](vec3 p) -> u16 {
            const float h = p.y / H, w = H * (0.05f + width * h * h);
            const vec3 c = lean * p.y;
            if (glm::length(vec2(p.x - c.x, p.z - c.z)) > w || valueNoise3(p * (20.0f / H), ns) < 0.38f) return 0;
            return blowC;
        });
        d.add("blow", bw.build(), 0, vec3(sperm ? -R * 0.4f : 0.0f, radius(bz) * 0.9f, bz) * s);
    }
    if (shark) d.m.label = calf ? "Neugeborenes" : age == Age::Juvenile ? "Jungtier" : male ? "Maennchen" : "Weibchen";
    else d.m.label = calf ? "Kalb" : age == Age::Juvenile ? "Jungtier" : male ? "Bulle" : "Kuh";
}

// ---------------------------------------------------------------------------------------------------------------
// Common octopus (Octopus vulgaris, D-C32): a soft mantle behind the head with two raised eyes, eight arms in four
// parts of two (arms_fl, arms_fr, arms_bl, arms_br) radiating from the base, curling up at the tips, pale suckers below;
// mottled red-brown, grey or sandy (camouflage). Young ones smaller and paler.
// ---------------------------------------------------------------------------------------------------------------
void buildOctopus(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 1.05f : 0.95f);
    Palette& pal = d.m.palette;
    const vec3 skinC = pickColor(a, "skins", rng, 0.05f);
    const u16 skin = pal.add(age == Age::Baby ? glm::mix(skinC, vec3(0.8f, 0.7f, 0.6f), 0.4f) : skinC, 0.1f);
    const u16 spot = pal.add(skinC * 0.65f, 0.08f);
    const u16 sucker = pal.add(pickColor(a, "sucker", rng, 0.04f), 0.05f);
    const u16 eye = pal.add(pickColor(a, "eye", rng, 0.03f), 0.03f);
    const u64 ns = hashCombine(seed, 0x0C7);
    auto mottled = [&](vec3 p) -> u16 { return valueNoise3(p * 40.0f, ns) > 0.62f ? spot : skin; };
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.14f, -0.02f, -0.1f), vec3(0.14f, 0.26f, 0.26f));
        b.ellipsoid(vec3(0, 0.05f, 0.0f), vec3(0.08f, 0.055f, 0.075f), mottled);      // head
        b.ellipsoid(vec3(0, 0.12f, 0.1f), vec3(0.085f, 0.08f, 0.12f), mottled, true, rotX(-0.5f)); // mantle, tilted back and up
        for (int side = -1; side <= 1; side += 2) {
            b.sphere(vec3(0.055f * side, 0.085f, -0.02f), 0.022f, mottled);
            b.sphere(vec3(0.068f * side, 0.09f, -0.03f), 0.011f, solid(eye), false);
        }
        d.add("body", b.build(), -1, vec3(0));
    }
    const char* names[] = {"arms_fl", "arms_fr", "arms_bl", "arms_br"};
    for (int q = 0; q < 4; ++q) {
        Sculpt arm(sp.modelVoxel, s, vec3(-0.55f, -0.06f, -0.55f), vec3(0.55f, 0.2f, 0.55f));
        for (int k = 0; k < 2; ++k) {
            const float ang = (static_cast<float>(q * 2 + k) + 0.5f) / 8.0f * 6.2832f + rng.range(-0.15f, 0.15f);
            const float len = rng.range(0.4f, 0.5f), curl = rng.range(0.6f, 1.4f);
            vec3 prev(0.03f * std::sin(ang), 0.02f, -0.03f * std::cos(ang));
            for (int i = 1; i <= 10; ++i) {
                const float t = static_cast<float>(i) / 10.0f, r = len * t;
                const float a2 = ang + curl * t * t * 0.9f;
                const vec3 pnt(r * std::sin(a2), 0.01f + 0.06f * t * t * curl, -r * std::cos(a2));
                arm.capsule(prev, pnt, 0.022f * (1.0f - 0.8f * (t - 0.1f)), 0.022f * (1.0f - 0.8f * t),
                            [&](vec3 p) -> u16 { return p.y < prev.y + 0.002f ? sucker : mottled(p); });
                prev = pnt;
            }
        }
        d.add(names[q], arm.build(), 0, vec3(0, 0.01f, 0) * s);
    }
    d.m.label = age == Age::Baby ? "Jungkrake" : age == Age::Juvenile ? "Jungtier" : male ? "Maennchen" : "Weibchen";
}

// ---------------------------------------------------------------------------------------------------------------
// Giant squid (Architeuthis, D-C32): swims mantle first (-z): a long tapering mantle with two small fins at the tip,
// the head with huge silvery-ringed eyes, eight arms trailing behind (part arms) and the two feeding tentacles, each in
// two parts (tent_l, tent_l2, tent_r, tent_r2), with a club at the end. Deep red, paler below.
// ---------------------------------------------------------------------------------------------------------------
void buildSquid(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 0.95f : 1.05f);
    const float Lm = a.value("mantle", 2.2f), La = a.value("arms", 2.0f), Lt = a.value("tentacles", 7.0f);
    const float R = Lm * 0.16f, thin = sp.modelVoxel * 0.9f; // tentacles at least about a voxel thick
    Palette& pal = d.m.palette;
    const u16 skin = pal.add(pickColor(a, "skin", rng, 0.05f), 0.1f);
    const u16 pale = pal.add(pickColor(a, "pale", rng, 0.04f), 0.08f);
    const u16 eye = pal.add(pickColor(a, "eye", rng, 0.02f), 0.02f);
    const u16 ring = pal.add(pickColor(a, "ring", rng, 0.02f), 0.03f);
    const u64 ns = hashCombine(seed, 0x50D);
    auto col = [&](vec3 p) -> u16 { return p.y < -R * 0.3f ? pale : valueNoise3(p * 6.0f, ns) > 0.66f ? pale : skin; };
    {
        Sculpt b(sp.modelVoxel, s, vec3(-R * 2.2f, -R * 1.3f, -Lm * 1.05f), vec3(R * 2.2f, R * 1.3f, Lm * 0.27f));
        b.fill(vec3(-R * 1.1f, -R * 1.1f, -Lm), vec3(R * 1.1f, R * 1.1f, 0), [&](vec3 p) -> u16 { // mantle: a long cone
            const float t = -p.z / Lm, r = R * (1.0f - 0.85f * t * t);
            return p.x * p.x + p.y * p.y <= r * r ? col(p) : u16(0);
        });
        b.fill(vec3(-R * 2.1f, -R * 0.12f, -Lm), vec3(R * 2.1f, R * 0.12f, -Lm * 0.65f), [&](vec3 p) -> u16 { // fins at the tip
            const float t = (-p.z - Lm * 0.65f) / (Lm * 0.35f), w = R * 2.0f * std::sin(3.1416f * std::clamp(t, 0.0f, 1.0f));
            return std::abs(p.x) <= w && std::abs(p.y) < R * 0.1f + 0.5f * sp.modelVoxel ? col(p) : u16(0);
        });
        b.ellipsoid(vec3(0, 0, Lm * 0.09f), vec3(R * 0.95f, R * 0.85f, Lm * 0.13f), col); // head
        for (int side = -1; side <= 1; side += 2) {
            b.sphere(vec3(R * 0.82f * side, R * 0.1f, Lm * 0.09f), R * 0.42f, solid(ring), false);
            b.sphere(vec3(R * 0.9f * side, R * 0.1f, Lm * 0.09f), R * 0.3f, solid(eye), false);
        }
        d.add("body", b.build(), -1, vec3(0));
    }
    {
        Sculpt ar(sp.modelVoxel, s, vec3(-R * 1.6f, -R * 1.6f, -La * 0.03f), vec3(R * 1.6f, R * 1.6f, La * 1.05f));
        for (int k = 0; k < 8; ++k) {
            const float ang = static_cast<float>(k) / 8.0f * 6.2832f;
            const vec3 base(R * 0.45f * std::cos(ang), R * 0.45f * std::sin(ang), 0);
            const vec3 tip(R * 1.2f * std::cos(ang), R * 1.2f * std::sin(ang), La * rng.range(0.85f, 1.0f));
            ar.capsule(base, tip, std::max(R * 0.2f, thin), thin, col);
        }
        d.add("arms", ar.build(), 0, vec3(0, 0, Lm * 0.2f) * s);
    }
    for (int side = -1; side <= 1; side += 2) {
        const float h = Lt * 0.5f;
        Sculpt t1(sp.modelVoxel, s, vec3(-R * 0.6f, -R * 0.6f, -h * 0.02f), vec3(R * 0.6f, R * 0.6f, h * 1.03f));
        t1.capsule(vec3(0), vec3(0, 0, h), std::max(R * 0.07f, thin), std::max(R * 0.06f, thin), col);
        const int p1 = d.add(side < 0 ? "tent_l" : "tent_r", t1.build(), 0, vec3(R * 0.25f * side, -R * 0.2f, Lm * 0.2f) * s);
        Sculpt t2(sp.modelVoxel, s, vec3(-R * 0.5f, -R * 0.5f, -h * 0.02f), vec3(R * 0.5f, R * 0.5f, h * 1.03f));
        t2.capsule(vec3(0), vec3(0, 0, h * 0.8f), std::max(R * 0.06f, thin), std::max(R * 0.06f, thin), col);
        t2.ellipsoid(vec3(0, 0, h * 0.9f), vec3(R * 0.25f, R * 0.15f, h * 0.12f), col); // the club
        d.add(side < 0 ? "tent_l2" : "tent_r2", t2.build(), p1, vec3(0, 0, h) * s);
    }
    d.m.label = age == Age::Baby ? "Jungtier (klein)" : age == Age::Juvenile ? "Jungtier" : male ? "Maennchen" : "Weibchen";
}

// ---------------------------------------------------------------------------------------------------------------
// Giant sea serpent (fable, D-C32): a long scaly body in eight parts (head, s1..s6, tail), each short enough for the
// 64-voxel limit; a horned head with a long jaw and glowing amber eyes, a red crest of spines along the back, pale belly
// plates. It snakes sideways under water and throws humps out of the water when it surfaces.
// ---------------------------------------------------------------------------------------------------------------
void buildSerpent(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 1.05f : 0.95f);
    const float L = a.value("length", 36.0f), R = L * a.value("girth", 0.025f);
    Palette& pal = d.m.palette;
    const u16 scales = pal.add(pickColor(a, "scales", rng, 0.05f), 0.08f);
    const u16 scales2 = pal.add(pickColor(a, "scales", rng, 0.05f) * 0.7f, 0.08f);
    const u16 belly = pal.add(pickColor(a, "belly", rng, 0.04f), 0.06f);
    const u16 crest = pal.add(pickColor(a, "crest", rng, 0.05f), 0.06f);
    const u16 horn = pal.add(pickColor(a, "horn", rng, 0.04f), 0.05f);
    const u16 eye = pal.add(pickColor(a, "eye", rng, 0.03f), 0.02f, true); // glows
    const u64 ns = hashCombine(seed, 0x5E4);
    const float headL = L * 0.1f, segL = (L - headL) / 7.0f; // head + six segments + tail
    auto radiusAt = [&](float u) { return R * (u < 0.85f ? 1.0f - 0.25f * u : 0.79f * (1.0f - (u - 0.85f) / 0.15f * 0.9f)); }; // u 0 neck .. 1 tail tip
    auto skin = [&](vec3 p, float r) -> u16 {
        if (p.y < -r * 0.45f) return (static_cast<int>(std::floor(p.z / (r * 0.5f))) & 1) ? belly : scales2; // belly plates
        return valueNoise3(p * (2.0f / std::max(R, 0.1f)), ns) > 0.55f ? scales2 : scales;
    };
    auto spines = [&](vec3 p, float r) { // the crest: a spine every 0.7 R, swept back
        const float k = std::fmod(p.z / (R * 0.7f) + 100.0f, 1.0f), h = r * (0.9f - 0.8f * k);
        return std::abs(p.x) < R * 0.08f + 0.5f * sp.modelVoxel && p.y > r * 0.85f && p.y < r * 0.85f + h;
    };
    {
        Sculpt h(sp.modelVoxel, s, vec3(-R * 1.6f, -R * 1.4f, -headL - 0.3f), vec3(R * 1.6f, R * 2.4f, R + 0.3f));
        h.ellipsoid(vec3(0, R * 0.15f, -headL * 0.45f), vec3(R * 1.05f, R * 0.8f, headL * 0.55f), [&](vec3 p) { return skin(p, R); });
        h.ellipsoid(vec3(0, -R * 0.35f, -headL * 0.55f), vec3(R * 0.8f, R * 0.35f, headL * 0.45f), solid(belly)); // the long lower jaw
        h.capsule(vec3(0, 0, -headL * 0.1f), vec3(0, 0, R), R * 0.95f, R, [&](vec3 p) { return skin(p, R); }); // neck
        for (int side = -1; side <= 1; side += 2) {
            const float x = static_cast<float>(side);
            h.sphere(vec3(R * 0.72f * x, R * 0.45f, -headL * 0.62f), R * 0.2f, solid(eye), false);
            h.capsule(vec3(R * 0.5f * x, R * 0.75f, -headL * 0.4f), vec3(R * 0.9f * x, R * 2.0f, -headL * 0.05f), R * 0.16f, R * 0.04f, solid(horn)); // horns
            h.capsule(vec3(R * 0.9f * x, R * 0.2f, -headL * 0.25f), vec3(R * 1.5f * x, R * 0.5f, -headL * 0.05f), R * 0.12f, R * 0.03f, solid(crest)); // frills
        }
        d.add("body", h.build(), -1, vec3(0));
    }
    int parent = 0;
    for (int k = 0; k < 7; ++k) {
        const bool tail = k == 6;
        Sculpt b(sp.modelVoxel, s, vec3(-R * 1.1f, -R * 1.1f, -0.2f), vec3(R * 1.1f, R * 2.0f, segL + 0.25f));
        b.fill(vec3(-R * 1.05f, -R * 1.05f, -0.15f), vec3(R * 1.05f, R * 1.95f, segL + 0.15f), [&](vec3 p) -> u16 {
            const float u = (static_cast<float>(k) * segL + std::clamp(p.z, 0.0f, segL)) / (7.0f * segL);
            const float r = radiusAt(u);
            if (tail && p.z > segL * 0.6f) { // a tail fin, upright
                const float t = (p.z - segL * 0.6f) / (segL * 0.4f);
                if (std::abs(p.x) < R * 0.1f + 0.5f * sp.modelVoxel && std::abs(p.y) < R * 1.6f * std::sin(3.1416f * std::min(t, 1.0f) * 0.8f + 0.2f)) return crest;
            }
            if (p.x * p.x + p.y * p.y <= r * r) return skin(vec3(p.x, p.y, p.z + static_cast<float>(k) * segL), r);
            if (spines(vec3(p.x, p.y, p.z), r)) return crest;
            return u16(0);
        });
        static const char* names[] = {"s1", "s2", "s3", "s4", "s5", "s6", "tail"};
        parent = d.add(names[k], b.build(), parent, vec3(0, 0, k == 0 ? R * 0.9f : segL) * s);
    }
    d.m.label = age == Age::Baby ? "Jungtier (klein)" : age == Age::Juvenile ? "Jungtier" : male ? "Maennchen" : "Weibchen";
}

// ---------------------------------------------------------------------------------------------------------------
// Manta ray (Mobula birostris, D-C33): a body disk with the two curled cephalic fins in front of the wide mouth, two
// pointed wings (wing_l, wing_r) swept back, a thin tail. Black above with white shoulder patches, white below with dark
// spots. The wings beat slowly up and down.
// ---------------------------------------------------------------------------------------------------------------
void buildManta(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 0.95f : 1.05f);
    const float W = a.value("span", 6.0f) * 0.5f; // half span
    const float vox = sp.modelVoxel;
    Palette& pal = d.m.palette;
    const u16 top = pal.add(pickColor(a, "top", rng, 0.03f), 0.05f);
    const u16 patch = pal.add(pickColor(a, "patch", rng, 0.03f), 0.04f);
    const u16 belly = pal.add(pickColor(a, "belly", rng, 0.03f), 0.04f);
    const u16 spot = pal.add(pickColor(a, "spot", rng, 0.03f), 0.04f);
    const u16 mouth = pal.add(pickColor(a, "mouth", rng, 0.03f), 0.04f);
    const u64 ns = hashCombine(seed, 0x3A7);
    const float B = W * 0.18f; // half width of the body disk
    auto under = [&](vec3 p) -> u16 { return valueNoise3(p * (8.0f / W), ns) > 0.72f ? spot : belly; };
    {
        Sculpt b(vox, s, vec3(-B * 1.6f, -0.35f, -W * 0.62f), vec3(B * 1.6f, 0.35f, W * 0.42f));
        b.ellipsoid(vec3(0, 0, -0.02f * W), vec3(B, W * 0.075f, W * 0.3f), [&](vec3 p) -> u16 {
            if (p.y < 0) return under(p);
            return p.z < -0.05f * W && std::abs(p.x) > B * 0.45f ? patch : top;
        });
        b.ellipsoid(vec3(0, -W * 0.02f, -W * 0.3f), vec3(B * 0.75f, W * 0.04f, W * 0.04f), solid(mouth)); // the wide mouth
        for (int side = -1; side <= 1; side += 2) // cephalic fins, rolled
            b.capsule(vec3(B * 0.85f * side, 0, -W * 0.28f), vec3(B * 0.95f * side, -W * 0.02f, -W * 0.48f), W * 0.03f, W * 0.022f, solid(top));
        d.add("body", b.build(), -1, vec3(0));
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side), span = W - B * 0.8f;
        const vec3 lo(x < 0 ? -span * 1.02f : -vox, -0.3f, -W * 0.36f), hi(x < 0 ? vox : span * 1.02f, 0.3f, W * 0.3f);
        Sculpt w(vox, s, lo, hi);
        w.fill(lo, hi, [&](vec3 p) -> u16 {
            const float u = p.x * x / span; // 0 at the body .. 1 at the tip
            if (u < 0 || u > 1) return 0;
            const float lead = -W * 0.3f + W * 0.42f * std::pow(u, 1.3f), trail = W * 0.24f - W * 0.06f * u;
            const float th = std::max(W * 0.05f * (1.0f - u) + W * 0.004f, vox * 0.55f);
            if (p.z < lead || p.z > trail || std::abs(p.y) > th) return 0;
            if (p.y < 0) return under(p);
            return u < 0.32f && p.z < lead + W * 0.16f ? patch : top; // the white shoulder patch
        });
        d.add(side < 0 ? "wing_l" : "wing_r", w.build(), 0, vec3(B * 0.8f * x, 0, 0) * s);
    }
    {
        Sculpt t(vox, s, vec3(-0.1f, -0.1f, -0.05f), vec3(0.1f, 0.1f, W * 0.4f));
        t.capsule(vec3(0), vec3(0, 0, W * 0.38f), std::max(W * 0.015f, vox * 0.6f), vox * 0.55f, solid(top));
        d.add("tail", t.build(), 0, vec3(0, 0, W * 0.27f) * s);
    }
    d.m.label = age == Age::Baby ? "Jungtier (klein)" : age == Age::Juvenile ? "Jungtier" : male ? "Maennchen" : "Weibchen";
}

// ---------------------------------------------------------------------------------------------------------------
// Sea turtle (green turtle, D-C49): a low domed carapace with a pattern of scutes (radiating streaks of brown, olive and
// amber, pale seams), a pale yellow plastron, a blunt head with a short beak on a short neck, long paddle-like front
// flippers (flipper_fl/fr, beat up and down like wings), small rear flippers (flipper_rl/rr, steer). Hatchlings dark.
// ---------------------------------------------------------------------------------------------------------------
void buildTurtle(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 0.97f : 1.03f);
    const float L = a.value("length", 1.0f) * 0.5f; // half length of the carapace
    const float vox = sp.modelVoxel;
    const bool young = age == Age::Baby;
    Palette& pal = d.m.palette;
    const vec3 hatch = pickColor(a, "hatchling", rng, 0.03f, "#2a2a26");
    auto col = [&](const char* key, float jit) { return young ? glm::mix(pickColor(a, key, rng, jit), hatch, 0.8f) : pickColor(a, key, rng, jit); };
    const u16 shell = pal.add(col("shell", 0.05f), 0.06f);
    const u16 streak = pal.add(col("streak", 0.05f), 0.06f);
    const u16 seam = pal.add(col("seam", 0.04f), 0.04f);
    const u16 plastron = pal.add(pickColor(a, "plastron", rng, 0.04f), 0.04f);
    const u16 skin = pal.add(col("skin", 0.05f), 0.05f);
    const u16 scale = pal.add(col("scales", 0.04f), 0.04f);
    const u16 eye = pal.add(vec3(0.03f), 0.0f);
    const u64 ns = hashCombine(seed, 0x7A1);
    const vec3 C(L * 0.78f, L * 0.3f, L); // carapace half extents
    {
        Sculpt b(vox, s, vec3(-C.x - 0.05f, -C.y * 1.2f, -C.z * 1.65f), vec3(C.x + 0.05f, C.y * 1.3f, C.z * 1.25f));
        // Carapace: upper half of a flattened ellipsoid, scutes from a coarse cell pattern, streaks inside each scute.
        b.fill(vec3(-C.x, 0, -C.z), vec3(C.x, C.y, C.z), [&](vec3 p) -> u16 {
            const vec3 q = p / C;
            if (glm::dot(q, q) > 1.0f) return 0;
            const float cx = std::abs(p.x) / C.x, cz = (p.z / C.z + 1.0f) * 2.5f;
            const bool central = cx < 0.3f;
            const float fz = std::fmod(cz + (central ? 0.0f : 0.5f), 1.0f);
            if (fz < 0.07f || std::abs(cx - 0.3f) < 0.035f || std::abs(cx - 0.75f) < 0.03f) return seam;
            return valueNoise3(vec3(std::atan2(p.x, p.z) * 4.0f, fz * 3.0f, cx * 3.0f), ns) > 0.55f ? streak : shell;
        });
        b.ellipsoid(vec3(0, -C.y * 0.05f, 0), vec3(C.x * 0.9f, C.y * 0.35f, C.z * 0.92f), solid(plastron)); // the flat belly plate
        // Neck and head: blunt, with large scales on top and a short hooked beak.
        b.capsule(vec3(0, 0, -C.z * 0.85f), vec3(0, C.y * 0.1f, -C.z * 1.2f), L * 0.14f, L * 0.13f, solid(skin));
        const vec3 hc(0, C.y * 0.15f, -C.z * 1.35f);
        b.ellipsoid(hc, vec3(L * 0.15f, L * 0.13f, L * 0.2f), [&](vec3 p) -> u16 { return p.y > hc.y + L * 0.04f ? scale : skin; });
        b.ellipsoid(hc + vec3(0, -L * 0.04f, -L * 0.17f), vec3(L * 0.08f, L * 0.06f, L * 0.06f), solid(scale)); // beak
        for (int side = -1; side <= 1; side += 2) b.sphere(hc + vec3(L * 0.12f * side, L * 0.03f, -L * 0.07f), L * 0.035f, solid(eye), false);
        d.add("body", b.build(), -1, vec3(0));
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        // Front flipper: long, narrow, swept back, scaled leading edge; pivot at the shoulder.
        const float F = L * 1.25f;
        Sculpt f(vox, s, vec3(x < 0 ? -F : -vox, -0.06f, -L * 0.3f), vec3(x < 0 ? vox : F, 0.06f, F * 0.75f));
        f.fill(vec3(x < 0 ? -F : 0.0f, -0.05f, -L * 0.3f), vec3(x < 0 ? 0.0f : F, 0.05f, F * 0.75f), [&](vec3 p) -> u16 {
            const float u = p.x * x / F;
            if (u < 0 || u > 1) return 0;
            const float lead = -L * 0.18f + F * 0.32f * u * u, width = L * (0.3f - 0.18f * u);
            const float th = std::max(L * 0.05f * (1.0f - u) + L * 0.015f, vox * 0.55f);
            if (p.z < lead || p.z > lead + width || std::abs(p.y) > th) return 0;
            return p.z < lead + width * 0.3f ? scale : skin;
        });
        d.add(side < 0 ? "flipper_fl" : "flipper_fr", f.build(), 0, vec3(C.x * 0.7f * x, 0, -C.z * 0.5f) * s);
        // Rear flipper: small and rounded.
        Sculpt r(vox, s, vec3(-L * 0.35f, -0.05f, -L * 0.1f), vec3(L * 0.35f, 0.05f, L * 0.45f));
        r.ellipsoid(vec3(L * 0.12f * x, 0, L * 0.18f), vec3(L * 0.14f, std::max(L * 0.03f, vox * 0.6f), L * 0.22f), solid(skin), true, rotY(0.5f * x));
        d.add(side < 0 ? "flipper_rl" : "flipper_rr", r.build(), 0, vec3(C.x * 0.5f * x, 0, C.z * 0.8f) * s);
    }
    d.m.label = age == Age::Baby ? "Schluepfling" : age == Age::Juvenile ? "Jungtier" : male ? "Maennchen" : "Weibchen";
}

// ---------------------------------------------------------------------------------------------------------------
// Mudskipper (Periophthalmus, D-C56): an amphibious goby, 12-15 cm, long body tapering to the tail, a blunt head with
// two bulging eyes on top, two dorsal fins (the first a tall sail with a blue edge), pectoral fins as crutches. Built
// with the frog's part names so that it hops on the mud like one: leg_fl/fr = pectoral fins, leg_hl/hr = pelvic fins,
// tail = tail fin. Olive-brown with pale blue spots, belly pale.
// ---------------------------------------------------------------------------------------------------------------
void buildMudskipper(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 1.04f : 0.97f);
    Palette& pal = d.m.palette;
    const vec3 skinC = pickColor(a, "skins", rng, 0.05f);
    const u16 skin = pal.add(skinC, 0.08f);
    const u16 dark = pal.add(skinC * 0.6f, 0.06f);
    const u16 spot = pal.add(pickColor(a, "spots", rng, 0.04f), 0.05f);
    const u16 belly = pal.add(pickColor(a, "belly", rng, 0.03f), 0.04f);
    const u16 fin = pal.add(pickColor(a, "fin", rng, 0.04f), 0.05f);
    const u16 edge = pal.add(pickColor(a, "edge", rng, 0.04f), 0.05f);
    const u16 eyeC = pal.add(pickColor(a, "eye", rng, 0.04f), 0.03f);
    const u16 pupil = pal.add(vec3(0.02f), 0.0f);
    const u64 ns = hashCombine(seed, 0x5C1);
    auto skinCol = [&](vec3 p) -> u16 {
        if (p.y < -0.004f) return belly;
        const float n = valueNoise3(p * 220.0f, ns);
        return n > 0.62f ? spot : n < -0.55f ? dark : skin;
    };
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.03f, -0.02f, -0.07f), vec3(0.03f, 0.05f, 0.08f));
        b.ellipsoid(vec3(0, 0.0f, -0.025f), vec3(0.013f, 0.012f, 0.025f), skinCol);                  // blunt head
        b.ellipsoid(vec3(0, -0.001f, 0.015f), vec3(0.011f, 0.01f, 0.04f), skinCol);                    // body, tapering
        for (int side = -1; side <= 1; side += 2) {
            const vec3 e(0.0045f * side, 0.0115f, -0.034f);                                              // eyes on top
            b.sphere(e, 0.0048f, solid(eyeC), false);
            b.sphere(e + vec3(0.0018f * side, 0.002f, -0.0015f), 0.0022f, solid(pupil), false);
        }
        // First dorsal fin: a sail with a bright edge; second dorsal fin: long and low.
        b.fill(vec3(-0.0015f, 0.008f, -0.012f), vec3(0.0015f, 0.03f, 0.012f), [&](vec3 p) -> u16 {
            const float u = (p.z + 0.012f) / 0.024f, h = 0.008f + 0.02f * std::sin(u * 3.14159f) * (1.0f - 0.3f * u);
            return p.y > h ? u16(0) : p.y > h - 0.003f ? edge : fin;
        });
        b.fill(vec3(-0.0015f, 0.007f, 0.016f), vec3(0.0015f, 0.016f, 0.05f), [&](vec3 p) -> u16 {
            const float h = 0.014f - (p.z - 0.016f) * 0.12f;
            return p.y > h ? u16(0) : p.y > h - 0.002f ? edge : fin;
        });
        d.add("body", b.build(), -1, vec3(0, 0.012f * s, 0));
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        Sculpt f(sp.modelVoxel, s, vec3(-0.03f), vec3(0.03f));                                               // pectoral fin: a muscular crutch
        f.capsule(vec3(0), vec3(0.008f * x, -0.01f, -0.004f), 0.0035f, 0.003f, solid(dark));
        f.ellipsoid(vec3(0.01f * x, -0.012f, -0.004f), vec3(0.004f, 0.0015f, 0.006f), solid(fin));
        d.add(side < 0 ? "leg_fl" : "leg_fr", f.build(), 0, vec3(0.009f * x, -0.002f, -0.012f) * s);
        Sculpt h(sp.modelVoxel, s, vec3(-0.02f), vec3(0.02f));                                               // small pelvic fins
        h.ellipsoid(vec3(0.003f * x, -0.004f, 0.0f), vec3(0.0025f, 0.0012f, 0.004f), solid(fin));
        d.add(side < 0 ? "leg_hl" : "leg_hr", h.build(), 0, vec3(0.004f * x, -0.008f, 0.0f) * s);
    }
    {
        Sculpt t(sp.modelVoxel, s, vec3(-0.01f, -0.02f, -0.005f), vec3(0.01f, 0.02f, 0.03f));                // rounded tail fin
        t.fill(vec3(-0.0012f, -0.012f, 0.0f), vec3(0.0012f, 0.012f, 0.022f), [&](vec3 p) -> u16 {
            const float u = p.z / 0.022f;
            return std::abs(p.y) < 0.004f + 0.008f * std::sqrt(u) * (1.0f - 0.4f * u) ? (u > 0.85f ? edge : fin) : u16(0);
        });
        d.add("tail", t.build(), 0, vec3(0, 0.0f, 0.055f) * s);
    }
    d.m.label = age == Age::Baby ? "Jungfisch" : age == Age::Juvenile ? "Halbwuechsiger" : male ? "Maennchen" : "Weibchen";
}

// ---------------------------------------------------------------------------------------------------------------
// Sea cucumber (D-C56): a soft warty sausage lying on the mud, a ring of short feeding tentacles at the front end,
// tube feet in rows below. One part (body); it barely moves.
// ---------------------------------------------------------------------------------------------------------------
void buildSeaCucumber(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 1.0f : 1.0f);
    const float L = a.value("length", 0.25f) * 0.5f, R = L * 0.28f;
    Palette& pal = d.m.palette;
    const vec3 skinC = pickColor(a, "skins", rng, 0.05f);
    const u16 skin = pal.add(skinC, 0.08f);
    const u16 wart = pal.add(pickColor(a, "warts", rng, 0.05f), 0.06f);
    const u16 under = pal.add(pickColor(a, "under", rng, 0.04f), 0.05f);
    const u16 tent = pal.add(pickColor(a, "tentacles", rng, 0.04f), 0.05f);
    const u64 ns = hashCombine(seed, 0x5E1);
    const float bend = rng.range(-0.25f, 0.25f);
    Sculpt b(sp.modelVoxel, s, vec3(-L * 0.6f, -R * 0.2f, -L * 1.25f), vec3(L * 0.6f, R * 2.6f, L * 1.15f));
    b.fill(vec3(-L * 0.6f, 0.0f, -L * 1.2f), vec3(L * 0.6f, R * 2.4f, L * 1.1f), [&](vec3 p) -> u16 {
        const float u = p.z / L;                                       // -1 front .. 1 back
        if (std::abs(u) > 1.0f) return 0;
        const float cx = bend * L * 0.5f * (u * u - 0.3f), r = R * (1.0f - 0.35f * u * u);
        const vec2 q(p.x - cx, p.y - r);
        const float d0 = glm::length(q);
        const float bump = valueNoise3(p * (6.0f / R), ns);
        if (d0 > r * (1.0f + 0.12f * std::max(0.0f, bump))) return 0;
        if (q.y < -r * 0.6f) return under;
        return bump > 0.35f ? wart : skin;
    });
    for (int k = 0; k < 8; ++k) {                                      // feeding tentacles at the front
        const float ang = static_cast<float>(k) * 0.785f;
        const vec3 base(std::cos(ang) * R * 0.45f, R * (1.0f + std::sin(ang) * 0.45f), -L * 0.98f);
        b.capsule(base, base + vec3(std::cos(ang) * R * 0.5f, std::sin(ang) * R * 0.4f, -R * 0.6f), R * 0.12f, R * 0.06f, solid(tent));
    }
    d.add("body", b.build(), -1, vec3(0));
    d.m.label = age == Age::Baby ? "Larve" : age == Age::Juvenile ? "Jungtier" : "Seegurke";
}

// ---------------------------------------------------------------------------------------------------------------
// Crabs and lobsters (D-C50), `appearance.kind`: "crab" (edible crab: broad oval carapace with a crimped "pie-crust"
// edge, red-brown, claws with black tips; built sideways, the face to +x, so that it walks sideways) or "lobster"
// (European lobster: blue-black, long segmented tail with a tail fan, two big claws, long red antennae). Parts: body,
// legs_l, legs_r (four walking legs a side, swing as one), claw_l, claw_r (open and close, wave when alarmed).
// ---------------------------------------------------------------------------------------------------------------
void buildCrab(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const auto& a = sp.appearance;
    const bool lobster = a.value("kind", "crab") == "lobster";
    const bool fiddler = a.value("kind", "crab") == "fiddler"; // fiddler crab (D-C56): males with one huge bright claw, eyes on long stalks
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 1.05f : 0.95f);
    const float W = a.value("length", 0.2f) * 0.5f, vox = sp.modelVoxel;
    Palette& pal = d.m.palette;
    const u16 shell = pal.add(pickColor(a, "shell", rng, 0.04f), 0.06f);
    const u16 under = pal.add(pickColor(a, "under", rng, 0.04f), 0.05f);
    const u16 tip = pal.add(pickColor(a, "tip", rng, 0.03f), 0.04f);
    const u16 leg = pal.add(pickColor(a, "legs", rng, 0.04f), 0.05f);
    const u16 eye = pal.add(vec3(0.02f), 0.0f);
    const u64 ns = hashCombine(seed, 0xC4AB);
    auto mottled = [&](vec3 p) -> u16 { return p.y < 0.0f ? under : lobster && valueNoise3(p * (10.0f / W), ns) > 0.72f ? under : shell; };
    // Frame: "front" is the face. Crab: front = +x (walks along z, sideways); lobster: front = -z.
    const vec3 F = lobster ? vec3(0, 0, -1) : vec3(1, 0, 0), S = lobster ? vec3(1, 0, 0) : vec3(0, 0, 1);
    const float th = std::max(W * 0.06f, vox * 0.6f);
    {
        Sculpt b(vox, s, vec3(-W * 2.2f, -W * 0.5f, -W * 2.2f), vec3(W * 2.2f, W * 0.8f, W * 2.2f));
        if (lobster) {
            b.ellipsoid(vec3(0, W * 0.12f, -W * 0.35f), vec3(W * 0.32f, W * 0.28f, W * 0.55f), mottled);                  // carapace
            for (int k = 0; k < 6; ++k)                                                                                    // tail segments
                b.ellipsoid(vec3(0, W * 0.1f - 0.015f * k * W, W * (0.25f + 0.2f * k)), vec3(W * (0.28f - 0.02f * k), W * 0.18f, W * 0.13f), mottled);
            b.fill(vec3(-W * 0.4f, -th, W * 1.3f), vec3(W * 0.4f, th, W * 1.65f), [&](vec3 p) -> u16 {               // tail fan
                const float u = (p.z - W * 1.3f) / (W * 0.35f);
                return std::abs(p.x) < W * (0.12f + 0.26f * u) && u <= 1.0f ? shell : u16(0);
            });
            b.capsule(vec3(0, W * 0.2f, -W * 0.85f), vec3(0, W * 0.24f, -W * 1.0f), W * 0.05f, W * 0.03f, solid(shell)); // rostrum
            for (int side = -1; side <= 1; side += 2) {                                                                    // long antennae, swept back
                b.capsule(vec3(W * 0.12f * side, W * 0.2f, -W * 0.85f), vec3(W * 0.7f * side, W * 0.35f, -W * 1.4f), W * 0.025f, vox * 0.5f, solid(tip));
                b.capsule(vec3(W * 0.7f * side, W * 0.35f, -W * 1.4f), vec3(W * 1.0f * side, W * 0.25f, -W * 0.5f), vox * 0.55f, vox * 0.5f, solid(tip));
                b.sphere(vec3(W * 0.12f * side, W * 0.32f, -W * 0.82f), W * 0.05f, solid(eye), false);
            }
        } else {
            b.fill(vec3(-W * 0.75f, -W * 0.05f, -W * 1.05f), vec3(W * 0.75f, W * 0.45f, W * 1.05f), [&](vec3 p) -> u16 {
                // A broad oval, wider than long, domed, the front edge crimped.
                const float ex = p.x / (W * 0.72f), ez = p.z / W, r = ex * ex + ez * ez;
                const float crimp = (p.x > W * 0.2f) ? 0.06f * std::sin(std::atan2(p.z, p.x) * 18.0f) : 0.0f;
                if (r > 1.0f + crimp) return 0;
                const float top = W * 0.38f * std::sqrt(std::max(0.0f, 1.0f - r)) + W * 0.03f;
                if (p.y > top || p.y < -W * 0.02f) return 0;
                return mottled(p);
            });
            for (int side = -1; side <= 1; side += 2) {
                if (fiddler) { // eyes on long stalks, folded up from the front edge
                    b.capsule(vec3(W * 0.62f, W * 0.3f, W * 0.22f * side), vec3(W * 0.7f, W * 0.75f, W * 0.3f * side), W * 0.04f, W * 0.035f, solid(leg));
                    b.sphere(vec3(W * 0.7f, W * 0.8f, W * 0.3f * side), W * 0.07f, solid(eye), false);
                } else b.sphere(vec3(W * 0.68f, W * 0.3f, W * 0.12f * side), W * 0.05f, solid(eye), false);
            }
        }
        d.add("body", b.build(), -1, vec3(0));
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        // Four walking legs a side, bent down to the ground.
        Sculpt l(vox, s, vec3(-W * 2.0f, -W * 0.6f, -W * 2.0f), vec3(W * 2.0f, W * 0.6f, W * 2.0f));
        for (int k = 0; k < 4; ++k) {
            const float along = (lobster ? -0.55f : -0.5f) + 0.32f * k;
            const vec3 root = S * (lobster ? W * 0.28f * x : W * 0.6f * x) + (lobster ? vec3(0, 0, along * W) : vec3(-along * W * 0.9f, 0, 0)); // along the side
            const vec3 knee = root + S * (W * (lobster ? 0.25f : 0.38f) * x) + vec3(0, W * (lobster ? 0.08f : 0.2f), 0);
            const vec3 foot = knee + S * (W * 0.22f * x) + vec3(0, -W * (lobster ? 0.22f : 0.42f), 0);
            l.capsule(root, knee, th, th * 0.8f, solid(leg));
            l.capsule(knee, foot, th * 0.8f, vox * 0.5f, solid(leg));
        }
        d.add(side < 0 ? "legs_l" : "legs_r", l.build(), 0, vec3(0, W * 0.08f, 0) * s);
        // Claw: arm forward, then the pincer (lobster: large, crab: stout with black tips).
        const bool big = fiddler && male && age != Age::Baby && side > 0; // the waving claw
        const float CL = lobster ? W * 1.1f : big ? W * (age == Age::Juvenile ? 1.4f : 2.2f) : fiddler ? W * 0.45f : W * 0.7f;
        const u16 clawC = big ? pal.add(pickColor(a, "claw", rng, 0.04f), 0.05f) : shell;
        auto clawCol = [&](vec3 p) -> u16 { return big ? clawC : mottled(p); };
        Sculpt c(vox, s, vec3(-W * 2.0f, -W * 0.8f, -W * 2.0f), vec3(W * 2.0f, W * 0.8f, W * 2.0f));
        const vec3 r0 = S * (W * (lobster ? 0.2f : 0.45f) * x) + F * (lobster ? W * 0.8f : W * 0.6f), r1 = r0 + F * (CL * 0.45f) + S * (W * 0.2f * x), r2 = r1 + F * (CL * 0.55f) - S * (W * 0.15f * x);
        c.capsule(r0, r1, th * 1.2f * (big ? 1.8f : 1.0f), th * 1.3f * (big ? 1.8f : 1.0f), solid(big ? clawC : shell));
        c.ellipsoid(glm::mix(r1, r2, 0.45f), vec3(W * (big ? 0.3f : 0.16f)) * (lobster ? vec3(1.0f, 0.8f, 1.0f) : vec3(1.0f)) + glm::abs(F) * CL * 0.25f, clawCol);
        c.capsule(glm::mix(r1, r2, 0.75f), r2 + F * (W * 0.08f), W * (big ? 0.1f : 0.06f), vox * 0.5f, solid(big ? clawC : tip));
        d.add(side < 0 ? "claw_l" : "claw_r", c.build(), 0, vec3(0, W * 0.12f, 0) * s);
    }
    d.m.label = age == Age::Baby ? "Larve" : age == Age::Juvenile ? "Jungtier" : male ? "Maennchen" : "Weibchen";
}

// ---------------------------------------------------------------------------------------------------------------
// Jellyfish (D-C33), `appearance.kind`: "moon" (moon jelly: pale bell with four lilac rings, short fringe and oral
// arms), "lionsmane" (lion's mane: wide red-brown bell fading to yellow, a curtain of long fine tentacles and folded red
// oral arms), "mauve" (mauve stinger: small pink bell with glowing warts, eight long tentacles; glows at night). Parts
// bell and tent; the bell pulses, the tentacles sway. Ephyrae (babies) are tiny.
// ---------------------------------------------------------------------------------------------------------------
void buildJelly(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const auto& a = sp.appearance;
    const std::string kind = a.value("kind", "moon");
    const bool lion = kind == "lionsmane", mauve = kind == "mauve";
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 1.0f : 1.0f);
    const float Rb = a.value("bellSize", 0.15f), H = Rb * (lion ? 0.45f : mauve ? 1.0f : 0.4f), Lt = a.value("tentacles", 0.1f);
    const float vox = sp.modelVoxel, thin = vox * 0.6f;
    Palette& pal = d.m.palette;
    const u16 bell = pal.add(pickColor(a, "bell", rng, 0.04f), 0.05f);
    const u16 rim = pal.add(pickColor(a, "rim", rng, 0.04f), 0.05f);
    const u16 mark = pal.add(pickColor(a, "mark", rng, 0.04f), 0.04f, mauve); // mauve stinger: glowing warts
    const u16 tent = pal.add(pickColor(a, "tent", rng, 0.04f), 0.05f);
    const u64 ns = hashCombine(seed, 0x7E1);
    {
        Sculpt b(vox, s, vec3(-Rb * 1.1f, -Rb * 0.4f, -Rb * 1.1f), vec3(Rb * 1.1f, H * 1.1f, Rb * 1.1f));
        b.fill(vec3(-Rb, -vox, -Rb), vec3(Rb, H, Rb), [&](vec3 p) -> u16 {
            const float rr = glm::length(vec2(p.x, p.z)) / Rb, yy = p.y / H;
            if (yy < 0 || rr * rr + yy * yy > 1.0f) return 0;
            if (!mauve && yy < 0.35f && rr * rr + (yy + 0.25f) * (yy + 0.25f) < 0.75f) return 0; // hollow underside
            if (mauve) return valueNoise3(p * (14.0f / Rb), ns) > 0.68f ? mark : bell; // warts
            if (lion) return rr > 0.75f ? rim : valueNoise3(p * (6.0f / Rb), ns) > 0.6f ? rim : bell;
            // Moon jelly: four lilac horseshoes seen through the top.
            for (int k = 0; k < 4; ++k) {
                const float ang = 0.785f + 1.5708f * static_cast<float>(k);
                const float dd = glm::length(vec2(p.x, p.z) - vec2(std::cos(ang), std::sin(ang)) * (Rb * 0.32f)) / Rb;
                if (dd > 0.08f && dd < 0.16f && yy > 0.45f) return mark;
            }
            return rr > 0.9f ? rim : bell;
        });
        d.add("bell", b.build(), -1, vec3(0));
    }
    {
        const float down = Lt + Rb * 0.2f;
        Sculpt t(vox, s, vec3(-Rb * 1.1f, -down - 0.05f, -Rb * 1.1f), vec3(Rb * 1.1f, Rb * 0.1f, Rb * 1.1f));
        const int n = lion ? 40 : mauve ? 8 : 24;
        for (int k = 0; k < n; ++k) { // tentacles from the rim (moon jelly: a short fringe)
            const float ang = static_cast<float>(k) / static_cast<float>(n) * 6.2832f + rng.range(-0.05f, 0.05f);
            const float r0 = Rb * (lion ? rng.range(0.3f, 0.85f) : 0.95f), len = Lt * rng.range(0.7f, 1.0f);
            vec3 prev(std::cos(ang) * r0, 0, std::sin(ang) * r0);
            const int steps = 6;
            for (int i = 1; i <= steps; ++i) {
                const float u = static_cast<float>(i) / steps;
                const vec3 pnt = vec3(std::cos(ang) * r0 * (1.0f - 0.3f * u), -len * u, std::sin(ang) * r0 * (1.0f - 0.3f * u)) +
                                 vec3(std::sin(u * 7.0f + static_cast<float>(k)), 0, std::cos(u * 5.0f + static_cast<float>(k))) * (Rb * 0.08f * u);
                t.capsule(prev, pnt, thin, thin, solid(tent));
                prev = pnt;
            }
        }
        for (int k = 0; k < 4; ++k) { // oral arms: short frilly (moon), long curtains (lion's mane, mauve)
            const float ang = 0.785f + 1.5708f * static_cast<float>(k), len = lion ? Lt * 0.4f : mauve ? Lt * 0.35f : Rb * 0.6f;
            const vec3 base(std::cos(ang) * Rb * 0.12f, 0, std::sin(ang) * Rb * 0.12f), tip = base * 1.6f - vec3(0, len, 0);
            t.capsule(base, tip, std::max(Rb * (lion ? 0.12f : 0.08f), thin), thin, solid(lion ? rim : mauve ? mark : bell));
        }
        d.add("tent", t.build(), 0, vec3(0, 0, 0));
    }
    d.m.label = age == Age::Baby ? "Ephyra" : age == Age::Juvenile ? "junge Qualle" : "Qualle";
}

// ---------------------------------------------------------------------------------------------------------------
// Seals (D-C34), `appearance.kind`: "harbour" (harbour seal, 1.6 m: round head with a short dog-like muzzle, grey-brown
// with fine dark spots, grey pups) or "grey" (grey seal, bulls 2.3 m: long straight "Roman nose", bulls dark with pale
// blotches, cows pale with dark blotches, pups in a white fluffy coat) or "walrus" (D-C50, 3 m: fat, wrinkled pinkish-brown
// skin, broad whiskered muzzle, ivory tusks; calves without tusks). Parts: body (chest), hips (child), hind flippers
// (child of hips), head (neck pivot), fore flippers. Lying on the belly, body along -z.
// ---------------------------------------------------------------------------------------------------------------
void buildSeal(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const auto& a = sp.appearance;
    const bool grey = a.value("kind", "harbour") == "grey", walrus = a.value("kind", "harbour") == "walrus";
    const bool pup = age == Age::Baby;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? (grey ? 1.12f : 1.05f) : 0.95f);
    const float L = a.value("length", 1.6f), R = L * (walrus ? 0.17f : 0.13f) * (pup ? 1.15f : 1.0f);
    Palette& pal = d.m.palette;
    vec3 baseC = pickColor(a, grey ? (male ? "bull" : "cow") : "fur", rng, 0.05f);
    if (pup) baseC = pickColor(a, "pup", rng, 0.03f);
    const u16 fur = pal.add(baseC, 0.08f);
    const u16 spot = pal.add(grey ? (male ? glm::mix(baseC, vec3(0.75f), 0.45f) : baseC * 0.45f) : baseC * 0.55f, 0.08f);
    const u16 belly = pal.add(pup || walrus ? baseC * (walrus ? 0.88f : 1.0f) : glm::mix(baseC, vec3(0.85f, 0.83f, 0.78f), 0.45f), 0.06f);
    const u16 dark = pal.add(pickColor(a, "dark", rng, 0.03f), 0.04f);
    const u16 eye = pal.add(pickColor(a, "eye", rng, 0.02f), 0.02f);
    const u64 ns = hashCombine(seed, 0x5EA1);
    const float spotK = grey ? 18.0f : 45.0f, spotT = grey ? 0.6f : 0.68f;
    const u16 ivory = pal.add(pickColor(a, "tusk", rng, 0.03f, "#e8dcc0"), 0.03f);
    const u16 whisker = pal.add(pickColor(a, "whisker", rng, 0.03f, "#d8c8a8"), 0.04f);
    auto coat = [&](vec3 p) -> u16 {
        if (walrus) return std::fmod(p.z / L * 30.0f + valueNoise3(p * (12.0f / L), ns) * 2.0f + 50.0f, 1.0f) < 0.18f ? spot : p.y < R * 0.3f ? belly : fur; // folds
        if (p.y < R * 0.35f) return belly;
        if (pup && grey) return fur; // white lanugo, plain
        return valueNoise3(p * (spotK / L), ns) > spotT ? spot : fur;
    };
    {
        Sculpt b(sp.modelVoxel, s, vec3(-R * 1.3f, -0.05f, -L * 0.42f), vec3(R * 1.3f, R * 2.3f, L * 0.12f));
        b.ellipsoid(vec3(0, R, -L * 0.14f), vec3(R, R * 0.95f, L * 0.26f), coat); // chest
        d.add("body", b.build(), -1, vec3(0));
    }
    int hips;
    {
        Sculpt h(sp.modelVoxel, s, vec3(-R * 1.2f, -R * 1.1f, -0.05f), vec3(R * 1.2f, R * 1.1f, L * 0.42f));
        h.ellipsoid(vec3(0, 0, L * 0.12f), vec3(R * 0.85f, R * 0.8f, L * 0.24f), coat);
        h.ellipsoid(vec3(0, -R * 0.05f, L * 0.3f), vec3(R * 0.5f, R * 0.45f, L * 0.1f), coat); // tapering to the tail
        hips = d.add("hips", h.build(), 0, vec3(0, R * 0.95f, -L * 0.02f) * s);
    }
    {
        Sculpt f(sp.modelVoxel, s, vec3(-R * 1.1f, -R * 0.5f, -0.05f), vec3(R * 1.1f, R * 0.5f, L * 0.22f));
        for (int side = -1; side <= 1; side += 2) // two hind flippers held together, fanned at the end
            f.fill(vec3(-R, -R * 0.12f, 0), vec3(R, R * 0.12f, L * 0.2f), [&](vec3 p) -> u16 {
                const float t = p.z / (L * 0.2f), x = p.x * static_cast<float>(side);
                if (x < 0.02f * R || x > R * (0.25f + 0.55f * t) || std::abs(p.y) > R * 0.1f + 0.5f * sp.modelVoxel) return 0;
                return t > 0.85f ? dark : fur;
            });
        d.add("hind", f.build(), hips, vec3(0, 0, L * 0.38f) * s);
    }
    {
        const float nose = grey ? 0.21f : walrus ? 0.08f : 0.12f; // grey seal: long straight muzzle
        Sculpt h(sp.modelVoxel, s, vec3(-R * 1.1f, -R * (walrus ? 2.3f : 0.8f), -L * (0.12f + nose) - 0.05f), vec3(R * 1.1f, R * 1.1f, R * 0.6f));
        h.ellipsoid(vec3(0, 0, 0), vec3(R * 0.8f, R * 0.75f, R * 0.7f), coat); // neck
        const vec3 hc(0, R * 0.15f, -L * 0.07f);
        h.ellipsoid(hc, vec3(R * 0.72f, R * 0.66f, R * (grey ? 0.75f : 0.72f)), coat); // skull: round (harbour) or flat
        h.capsule(hc + vec3(0, grey ? R * 0.15f : -R * 0.05f, -R * 0.3f), vec3(0, grey ? R * 0.05f : -R * 0.05f, -L * (0.07f + nose)), R * (grey ? 0.42f : 0.4f), R * (grey ? 0.32f : 0.3f), coat);
        h.sphere(vec3(0, grey ? R * 0.18f : R * 0.05f, -L * (0.07f + nose) - R * 0.22f), R * 0.16f, solid(dark), false); // nostrils
        if (walrus) { // the broad bristly muzzle pad and, but for calves, two long tusks pointing down
            h.ellipsoid(vec3(0, -R * 0.12f, -L * (0.07f + nose) - R * 0.05f), vec3(R * 0.62f, R * 0.42f, R * 0.35f), solid(whisker));
            if (!pup) {
                const float tl = R * (age == Age::Juvenile ? 0.45f : male ? 1.25f : 0.9f);
                for (int side = -1; side <= 1; side += 2)
                    h.capsule(vec3(R * 0.22f * side, -R * 0.35f, -L * (0.07f + nose) - R * 0.05f), vec3(R * 0.26f * side, -R * 0.35f - tl, -L * (0.07f + nose) + R * 0.1f),
                              R * 0.09f, R * 0.06f, solid(ivory));
            }
        }
        for (int side = -1; side <= 1; side += 2)
            h.sphere(hc + vec3(R * 0.5f * side, R * 0.22f, -R * 0.42f), R * 0.17f, solid(eye), false); // big dark eyes
        d.add("head", h.build(), 0, vec3(0, R * 1.15f, -L * 0.38f) * s);
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        Sculpt f(sp.modelVoxel, s, vec3(-R * 0.8f, -R * 1.0f, -R * 0.6f), vec3(R * 0.8f, R * 0.4f, R * 0.9f));
        f.capsule(vec3(0), vec3(R * 0.55f * x, -R * 0.42f, R * 0.35f), R * 0.22f, R * 0.17f, coat); // flat against the side
        f.ellipsoid(vec3(R * 0.62f * x, -R * 0.48f, R * 0.45f), vec3(R * 0.14f, R * 0.07f, R * 0.3f), solid(dark)); // claws
        d.add(side < 0 ? "flipper_l" : "flipper_r", f.build(), 0, vec3(R * 0.75f * x, R * 0.75f, -L * 0.22f) * s);
    }
    if (walrus) d.m.label = pup ? "Kalb" : age == Age::Juvenile ? "Jungtier" : male ? "Bulle" : "Kuh";
    else if (grey) d.m.label = pup ? "Welpe (weiss)" : age == Age::Juvenile ? "Jungtier" : male ? "Bulle" : "Kuh";
    else d.m.label = pup ? "Heuler" : age == Age::Juvenile ? "Jungtier" : male ? "Bulle" : "Kuh";
}

// ---------------------------------------------------------------------------------------------------------------
// Common cuttlefish (Sepia officinalis, D-C35): an oval, flattened mantle with a narrow fin skirt along both sides (fin_l,
// fin_r: the ripple runs along them), the head with big W-pupilled eyes in front and eight short arms held together in a
// point (arms). Males with zebra stripes on the back, females mottled; pale below.
// ---------------------------------------------------------------------------------------------------------------
void buildCuttle(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 1.05f : 0.95f);
    const float L = a.value("length", 0.3f), W = L * 0.36f, H = L * 0.2f, vox = sp.modelVoxel;
    Palette& pal = d.m.palette;
    const u16 skin = pal.add(pickColor(a, "skin", rng, 0.06f), 0.08f);
    const u16 dark = pal.add(pickColor(a, "dark", rng, 0.05f), 0.06f);
    const u16 pale = pal.add(pickColor(a, "pale", rng, 0.04f), 0.05f);
    const u16 eye = pal.add(pickColor(a, "eye", rng, 0.03f), 0.03f);
    const u64 ns = hashCombine(seed, 0x5E9);
    const bool zebra = male && age == Age::Adult;
    auto pattern = [&](vec3 p) -> u16 {
        if (p.y < -H * 0.2f) return pale;
        if (zebra) return std::fmod(std::abs(p.x) / (W * 0.18f) + p.z / (L * 0.2f) + 100.0f, 1.0f) < 0.4f ? dark : skin; // stripes from the midline
        return valueNoise3(p * (25.0f / L), ns) > 0.62f ? dark : skin;
    };
    {
        Sculpt b(vox, s, vec3(-W * 1.1f, -H * 1.2f, -L * 0.75f), vec3(W * 1.1f, H * 1.4f, L * 0.55f));
        b.ellipsoid(vec3(0, 0, 0), vec3(W * 0.75f, H, L * 0.5f), pattern); // mantle
        b.ellipsoid(vec3(0, H * 0.1f, -L * 0.52f), vec3(W * 0.55f, H * 0.85f, L * 0.13f), pattern); // head
        for (int side = -1; side <= 1; side += 2) {
            b.sphere(vec3(W * 0.48f * side, H * 0.45f, -L * 0.52f), L * 0.06f, pattern, false);
            b.ellipsoid(vec3(W * 0.55f * side, H * 0.5f, -L * 0.52f), vec3(L * 0.012f, L * 0.03f, L * 0.035f), solid(eye), false); // the W pupil, roughly
        }
        d.add("body", b.build(), -1, vec3(0));
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        const vec3 lo(x < 0 ? -W * 1.15f : W * 0.5f, -H * 0.3f, -L * 0.52f), hi(x < 0 ? -W * 0.5f : W * 1.15f, H * 0.3f, L * 0.52f);
        Sculpt f(vox, s, lo, hi);
        f.fill(lo, hi, [&](vec3 p) -> u16 { // a thin skirt following the mantle's outline
            const float t = p.z / (L * 0.5f), edge = W * 0.75f * std::sqrt(std::max(0.0f, 1.0f - t * t));
            const float r = std::abs(p.x);
            return r > edge - vox * 0.5f && r < edge + W * 0.22f * (1.0f - 0.5f * t * t) && std::abs(p.y) < vox * 0.6f ? pale : u16(0);
        });
        d.add(side < 0 ? "fin_l" : "fin_r", f.build(), 0, vec3(0));
    }
    {
        Sculpt ar(vox, s, vec3(-W * 0.5f, -H * 0.6f, -L * 0.45f), vec3(W * 0.5f, H * 0.6f, 0.02f));
        for (int k = 0; k < 8; ++k) {
            const float ang = static_cast<float>(k) / 8.0f * 6.2832f;
            const vec3 base(std::cos(ang) * W * 0.3f, std::sin(ang) * H * 0.4f, 0);
            ar.capsule(base, vec3(base.x * 0.2f, base.y * 0.2f, -L * 0.38f), std::max(L * 0.03f, vox * 0.6f), vox * 0.55f, pattern);
        }
        d.add("arms", ar.build(), 0, vec3(0, 0, -L * 0.62f) * s);
    }
    d.m.label = age == Age::Baby ? "Jungtier (klein)" : age == Age::Juvenile ? "Jungtier" : male ? "Maennchen" : "Weibchen";
}

void buildRemains(Draft& d, const SpeciesDef& sp, Rng& rng) {
    constexpr float VOXEL = 0.018f;
    Palette& pal = d.m.palette;
    const auto& a = sp.appearance;
    const u16 bone = pal.add(pickColor(a, "bone", rng, 0.04f), 0.05f);
    const u16 tuft[3] = {pal.add(pickColor(a, "tuft", rng, 0.08f), 0.1f), pal.add(pickColor(a, "tuft", rng, 0.08f), 0.1f), pal.add(pickColor(a, "tuft", rng, 0.08f) * 0.6f, 0.1f)};
    Sculpt b(VOXEL, 1.0f, vec3(-0.35f, -0.03f, -0.35f), vec3(0.35f, 0.12f, 0.35f));
    for (int k = 0; k < 16; ++k) { // feathers and tufts of fur
        const float ang = rng.uniform() * 6.283f, r = 0.28f * std::sqrt(rng.uniform()), dir = rng.uniform() * 6.283f;
        const vec3 p(std::cos(ang) * r, rng.range(0.008f, 0.03f), std::sin(ang) * r);
        b.capsule(p, p + vec3(std::cos(dir) * 0.05f, rng.range(0.0f, 0.025f), std::sin(dir) * 0.05f), 0.009f, 0.007f, solid(tuft[k % 3]));
    }
    for (int k = 0; k < 4; ++k) {
        const float x = -0.06f + 0.035f * k;
        b.capsule(vec3(x, 0.01f, -0.03f), vec3(x + 0.01f, 0.05f, 0.0f), 0.007f, 0.006f, solid(bone), false); // ribs
    }
    b.capsule(vec3(-0.09f, 0.02f, 0.01f), vec3(0.08f, 0.02f, 0.02f), 0.009f, 0.008f, solid(bone), false);
    d.add("body", b.build(), -1, vec3(0));
    d.m.voxel = VOXEL;
    d.m.prop = "remains";
    d.m.label = "Reste";
}

// ---------------------------------------------------------------------------------------------------------------
// Hedgehog (Erinaceus europaeus): domed coat of banded spines, pale furry face with a pointed snout, short legs. The
// part "ball" replaces everything while it is rolled up. Babies with few white spines and a pinkish face.
// ---------------------------------------------------------------------------------------------------------------
void buildHedgehog(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age);
    const float bulk = rng.range(0.92f, 1.1f);
    Palette& pal = d.m.palette;
    const vec3 spineC = pickColor(a, "spines", rng, 0.06f), tipC = pickColor(a, "tips", rng, 0.04f);
    const u16 dark = pal.add(young ? glm::mix(spineC, tipC, 0.5f) : spineC, 0.12f);
    const u16 tip = pal.add(young ? glm::mix(tipC, vec3(0.8f), 0.4f) : tipC, 0.10f);
    const u16 fur = pal.add(young ? pickColor(a, "pink", rng, 0.04f) : pickColor(a, "fur", rng, 0.05f), 0.08f);
    const u16 mask = pal.add(pickColor(a, "mask", rng, 0.05f), 0.08f);
    const u16 black = pal.add(vec3(0.015f), 0.0f);
    const u64 fs = hashCombine(seed, 211);
    auto spine = [&](vec3 p) -> u16 { return valueNoise3(p * 210.0f, fs) > (juv ? -0.05f : 0.05f) ? tip : dark; };
    // Spines standing out of a dome around c with radii r.
    auto prickle = [&](Sculpt& b, vec3 c, vec3 r, int n, float minY) {
        for (int k = 0; k < n; ++k) {
            const float y = rng.range(minY, 1.0f), ang = rng.uniform() * 6.283f, q = std::sqrt(std::max(0.0f, 1.0f - y * y));
            const vec3 dir(std::cos(ang) * q, y, std::sin(ang) * q);
            const vec3 p = c + dir * r;
            b.capsule(p * 0.97f, p + glm::normalize(dir + vec3(0, 0.1f, 0.5f)) * 0.017f, 0.003f, 0.002f, solid(k % 3 ? tip : dark));
        }
    };
    const float bodyY = 0.07f;
    const vec3 r(0.07f * bulk, 0.062f * bulk, 0.105f);
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.12f, -0.09f, -0.15f), vec3(0.12f, 0.12f, 0.16f));
        b.ellipsoid(vec3(0, 0, 0.01f), r, [&](vec3 p) -> u16 { return p.y < -0.022f ? fur : spine(p); });
        prickle(b, vec3(0, 0, 0.01f), r, young ? 40 : 150, -0.2f);
        d.add("body", b.build(), -1, vec3(0, bodyY * s, 0));
    }
    {
        const float k = young ? 1.25f : juv ? 1.08f : 1.0f;
        Sculpt h(sp.modelVoxel, s * k, vec3(-0.06f, -0.05f, -0.1f), vec3(0.06f, 0.06f, 0.04f));
        h.capsule(vec3(0, 0, 0.005f), vec3(0, -0.014f, -0.062f), 0.036f, 0.009f, [&](vec3 p) -> u16 { return std::abs(p.x) > 0.012f && p.z < -0.012f && p.y > -0.014f ? mask : fur; });
        h.sphere(vec3(0, -0.013f, -0.071f), 0.0075f, solid(black), false);
        for (int side = -1; side <= 1; side += 2) {
            const float x = static_cast<float>(side);
            h.sphere(vec3(0.02f * x, 0.007f, -0.034f), 0.0055f, solid(black), false);
            h.ellipsoid(vec3(0.03f * x, 0.02f, -0.004f), vec3(0.011f, 0.012f, 0.005f), solid(mask));
        }
        d.add("head", h.build(), 0, vec3(0, -0.012f, -0.085f) * s);
    }
    for (int side = -1; side <= 1; side += 2)
        for (int front = 0; front < 2; ++front) {
            const float L = bodyY - 0.03f;
            Sculpt l(sp.modelVoxel, s, vec3(-0.03f, -L - 0.015f, -0.04f), vec3(0.03f, 0.03f, 0.03f));
            l.capsule(vec3(0, 0.01f, 0), vec3(0, -L + 0.007f, 0), 0.015f, 0.01f, solid(mask));
            l.capsule(vec3(0, -L + 0.006f, 0), vec3(0, -L + 0.005f, -0.018f), 0.008f, 0.006f, solid(mask));
            d.add(front ? (side < 0 ? "leg_fl" : "leg_fr") : (side < 0 ? "leg_hl" : "leg_hr"), l.build(), 0, vec3(0.042f * side * bulk, -0.03f, front ? -0.05f : 0.06f) * s);
        }
    {
        const vec3 br(0.078f * bulk, 0.068f * bulk, 0.082f);
        Sculpt b(sp.modelVoxel, s, vec3(-0.12f), vec3(0.12f));
        b.ellipsoid(vec3(0), br, spine);
        prickle(b, vec3(0), br, young ? 50 : 190, -0.8f);
        d.add("ball", b.build(), -1, vec3(0, 0.068f * bulk * s, 0));
    }
    d.m.label = male ? "Maennchen" : "Weibchen";
}

// ---------------------------------------------------------------------------------------------------------------
// European mole (Talpa europaea, D-C40): a velvety black cylinder without a neck, pointed pink snout with whiskers, eyes
// hidden in the fur, no outer ears, huge pink digging hands turned outwards beside the head, small hind feet, a short
// bristly tail held up. Babies are naked and pink (they stay in the nest), juveniles greyer and a little smaller.
// ---------------------------------------------------------------------------------------------------------------
void buildMole(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 1.04f : 0.96f);
    const float bulk = rng.range(0.93f, 1.08f);
    Palette& pal = d.m.palette;
    vec3 furC = pickColor(a, "furs", rng, 0.05f);
    if (juv) furC = glm::mix(furC, pickColor(a, "juvenile", rng, 0.03f), 0.55f);
    const vec3 skinC = pickColor(a, "skin", rng, 0.04f);
    const u16 fur = pal.add(young ? skinC : furC, young ? 0.05f : 0.07f);
    const u16 sheen = pal.add(young ? skinC * 1.05f : glm::mix(furC, vec3(0.3f, 0.29f, 0.31f), 0.18f), 0.05f); // velvet catching the light
    const u16 belly = pal.add(young ? skinC * 0.92f : furC * 0.85f, 0.05f);
    const u16 pink = pal.add(skinC, 0.05f);
    const u16 nail = pal.add(pickColor(a, "nails", rng, 0.03f), 0.03f);
    const u16 eye = pal.add(pickColor(a, "eye", rng, 0.0f), 0.0f);
    const u64 fs = hashCombine(seed, 401);
    auto coat = [&](vec3 p) -> u16 {
        if (p.y < -0.012f) return belly;
        return p.y > 0.008f && valueNoise3(p * 160.0f, fs) > 0.2f ? sheen : fur;
    };
    const float bodyY = 0.024f * bulk;
    {
        // Barrel without a waist: shoulders broad, rump round.
        Sculpt b(sp.modelVoxel, s, vec3(-0.045f, -0.04f, -0.08f), vec3(0.045f, 0.04f, 0.08f));
        b.ellipsoid(vec3(0, 0.0f, 0.004f), vec3(0.027f * bulk, 0.023f * bulk, 0.064f), coat);
        b.ellipsoid(vec3(0, 0.001f, -0.03f), vec3(0.03f * bulk, 0.024f * bulk, 0.03f), coat); // shoulders
        d.add("body", b.build(), -1, vec3(0, bodyY * s, 0));
    }
    {
        // Head: a cone running into the long naked snout, whiskers, eyes like pinheads in the fur.
        const float k = young ? 1.2f : juv ? 1.06f : 1.0f;
        Sculpt h(sp.modelVoxel, s * k, vec3(-0.03f, -0.025f, -0.06f), vec3(0.03f, 0.025f, 0.012f));
        h.ellipsoid(vec3(0, 0.0f, -0.008f), vec3(0.021f * bulk, 0.018f * bulk, 0.024f), coat);
        h.capsule(vec3(0, -0.001f, -0.02f), vec3(0, -0.004f, -0.042f), 0.011f, 0.005f, coat);
        h.capsule(vec3(0, -0.004f, -0.04f), vec3(0, -0.004f, -0.053f), 0.0045f, 0.0035f, solid(pink)); // snout
        for (int side = -1; side <= 1; side += 2) {
            const float x = static_cast<float>(side);
            if (!young) h.sphere(vec3(0.011f * x, 0.004f, -0.024f), 0.0016f, solid(eye), false); // babies: eyes closed
            h.capsule(vec3(0.004f * x, -0.004f, -0.045f), vec3(0.013f * x, -0.002f, -0.04f), 0.0007f, 0.0006f, solid(pink)); // whiskers
        }
        d.add("head", h.build(), 0, vec3(0, -0.001f, -0.058f) * s);
    }
    for (int side = -1; side <= 1; side += 2) {
        // Digging hand: a short furred arm out to the side, the broad pink palm upright and turned outwards, the claws
        // pointing forwards; its lower edge rests on the ground.
        const float x = static_cast<float>(side);
        Sculpt f(sp.modelVoxel, s, vec3(-0.03f), vec3(0.03f));
        f.capsule(vec3(0), vec3(0.01f * x, -0.006f, -0.004f), 0.0065f, 0.0055f, coat);
        const vec3 palm(0.016f * x, -0.008f, -0.007f);
        const float ps = young ? 0.75f : 1.0f;
        f.ellipsoid(palm, vec3(0.0035f, 0.0085f, 0.0085f) * ps, solid(pink), true, rotZ(0.35f * x));
        for (int c = 0; c < 5; ++c) {
            const float t = (static_cast<float>(c) - 2.0f) * 0.0034f * ps;
            f.capsule(palm + vec3(0.001f * x, t, -0.006f * ps), palm + vec3(0.003f * x, t * 1.1f, -0.012f * ps), 0.0013f, 0.0009f, solid(young ? pink : nail), false);
        }
        d.add(side < 0 ? "leg_fl" : "leg_fr", f.build(), 0, vec3(0.022f * x * bulk, -0.006f, -0.05f) * s);
        Sculpt hl(sp.modelVoxel, s, vec3(-0.02f), vec3(0.02f));
        hl.ellipsoid(vec3(0, -0.004f, 0), vec3(0.006f, 0.008f, 0.008f), coat);
        hl.capsule(vec3(0, -0.012f, 0.002f), vec3(0, -0.013f, -0.008f), 0.0028f, 0.0022f, solid(pink));
        d.add(side < 0 ? "leg_hl" : "leg_hr", hl.build(), 0, vec3(0.017f * x * bulk, -0.01f, 0.045f) * s);
    }
    {
        Sculpt t(sp.modelVoxel, s, vec3(-0.01f, -0.01f, -0.005f), vec3(0.01f, 0.03f, 0.04f));
        t.capsule(vec3(0), vec3(0, 0.006f, 0.017f), young ? 0.0025f : 0.0045f, young ? 0.002f : 0.0035f, solid(young ? pink : fur));
        d.add("tail", t.build(), 0, vec3(0, 0.006f, 0.064f) * s);
    }
    d.m.label = male ? "Maennchen" : "Weibchen";
}

// Molehill (D-C40): a round heap of crumbly soil, fresh ones dark and loose with clods, old ones settled, grey and
// grassed over. The foot is the origin; the mole comes out at the top.
void buildMolehill(Draft& d, const SpeciesDef& sp, Rng& rng, u64 seed, bool old) {
    const auto& a = sp.appearance;
    constexpr float VOXEL = 0.012f;
    Palette& pal = d.m.palette;
    u16 soil[3];
    for (u16& c : soil) c = pal.add(pickColor(a, old ? "oldSoil" : "soil", rng, 0.08f, "#3a2a1e"), 0.14f);
    const u16 clod = pal.add(pickColor(a, old ? "oldSoil" : "soil", rng, 0.05f, "#3a2a1e") * 0.7f, 0.1f);
    const u16 grass = pal.add(pickColor(a, "sprout", rng, 0.1f, "#4a6a2a"), 0.15f);
    const float R = rng.range(0.16f, 0.24f) * (old ? 1.1f : 1.0f), H = R * rng.range(0.5f, 0.68f) * (old ? 0.7f : 1.0f);
    auto height = [&](float r) { return r < R ? H * std::pow(1.0f - (r / R) * (r / R), 0.6f) : 0.0f; };
    Sculpt n(VOXEL, 1.0f, vec3(-R * 1.3f, -0.05f, -R * 1.3f), vec3(R * 1.3f, H + 0.04f, R * 1.3f));
    n.fill(vec3(-R * 1.25f, -0.04f, -R * 1.25f), vec3(R * 1.25f, H + 0.03f, R * 1.25f), [&](vec3 p) -> u16 {
        const float r = std::sqrt(p.x * p.x + p.z * p.z);
        const u64 cell = hash3(static_cast<i64>(std::floor(p.x * 60)), static_cast<i64>(std::floor(p.y * 60)), static_cast<i64>(std::floor(p.z * 60)), seed);
        if (r >= R) { // crumbs thrown around the foot
            return !old && p.y < 0.012f && p.y > -0.01f && r < R * 1.22f && hashToFloat(cell) < 0.35f * (1.25f - r / R) * 4.0f ? soil[cell % 3] : u16(0);
        }
        const float top = height(r) + (old ? 0.008f : 0.02f) * valueNoise3(p * 40.0f, seed);
        if (p.y > top || p.y < -0.04f) return u16(0);
        if (old && top - p.y < VOXEL * 1.2f && hashToFloat(cell ^ 0x9A55) < 0.12f) return grass;
        return valueNoise3(p * 70.0f, seed ^ 3) > (old ? 0.55f : 0.3f) ? clod : soil[cell % 3];
    });
    if (old)
        for (int k = 0; k < 14; ++k) { // grass growing through the settled soil
            const float ang = rng.uniform() * 6.283f, r0 = R * std::sqrt(rng.uniform()) * 0.95f;
            const vec3 at(std::cos(ang) * r0, height(r0) - 0.005f, std::sin(ang) * r0);
            n.capsule(at, at + vec3(rng.range(-0.015f, 0.015f), rng.range(0.025f, 0.06f), rng.range(-0.015f, 0.015f)), 0.004f, 0.003f, solid(grass), false);
        }
    else
        for (int k = 0; k < 7; ++k) { // fresh clods on top
            const float ang = rng.uniform() * 6.283f, r0 = R * std::sqrt(rng.uniform()) * 0.8f;
            n.sphere(vec3(std::cos(ang) * r0, height(r0), std::sin(ang) * r0), rng.range(0.012f, 0.022f), solid(clod), false);
        }
    d.add("body", n.build(), -1, vec3(0));
    d.m.voxel = VOXEL;
    d.m.prop = "molehill";
    d.m.propOld = old;
    d.m.label = old ? "Maulwurfshuegel (alt)" : "Maulwurfshuegel";
    d.m.propSize = vec2(R, H);
}

// ---------------------------------------------------------------------------------------------------------------
// Chamois (Rupicapra rupicapra, D-C41): a stocky goat-antelope of steep rocks, 75 cm at the shoulder. Summer coat red- to
// yellow-brown with a dark stripe along the back and dark legs, winter coat long and black-brown; the head white with
// a black band from the horn base over the eye to the muzzle. Both sexes carry black horns that rise straight up and
// hook backwards at the tip (bucks thicker and more hooked). Kids are plain light brown with a faint mask, no horns;
// yearlings have short spikes.
// ---------------------------------------------------------------------------------------------------------------
void buildChamois(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 1.05f : 0.96f);
    const float headK = young ? 1.2f : juv ? 1.07f : 1.0f;
    const float legK = young ? 1.12f : juv ? 1.05f : 1.0f;
    const float bulk = rng.range(0.95f, 1.08f) * (male ? 1.06f : 1.0f) * (juv ? 0.92f : 1.0f);
    Palette& pal = d.m.palette;
    vec3 coatC = pickColor(a, "coats", rng);
    if (young) coatC = pickColor(a, "kid", rng, 0.04f);
    const u16 coat = pal.add(coatC, 0.09f);
    const u16 coatDark = pal.add(coatC * 0.78f, 0.09f);
    const u16 stripe = pal.add(young ? coatC * 0.8f : pickColor(a, "stripe", rng, 0.04f), 0.06f);
    const u16 legC = pal.add(young ? coatC * 0.85f : pickColor(a, "legs", rng, 0.05f), 0.07f);
    const u16 belly = pal.add(pickColor(a, "belly", rng, 0.04f), 0.06f);
    const u16 face = pal.add(young ? glm::mix(coatC, pickColor(a, "face", rng, 0.02f), 0.6f) : pickColor(a, "face", rng, 0.03f), 0.04f);
    const u16 mask = pal.add(young ? coatC * 0.6f : pickColor(a, "mask", rng, 0.03f), 0.04f);
    const u16 nose = pal.add(pickColor(a, "nose", rng, 0.04f), 0.04f);
    const u16 eye = pal.add(pickColor(a, "eye", rng, 0.0f), 0.02f);
    const u16 hoof = pal.add(pickColor(a, "hoof", rng, 0.04f), 0.04f);
    const u16 horn = pal.add(pickColor(a, "horn", rng, 0.04f), 0.05f);
    const u16 innerEar = pal.add(pickColor(a, "inner_ear", rng, 0.04f), 0.05f);
    const u64 fur = hashCombine(seed, 41);
    auto furColor = [&](vec3 p, float topY, float bellyY) -> u16 {
        const float n = valueNoise3(p * 34.0f, fur);
        if (p.y < bellyY) return n > 0.4f ? coat : belly;
        if (p.y > topY && std::abs(p.x) < 0.035f) return stripe; // dark line along the back
        return n > 0.45f ? coatDark : coat;
    };
    const float bodyY = 0.56f * legK;
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.26f, -0.3f, -0.48f), vec3(0.26f, 0.3f, 0.48f));
        auto col = [&](vec3 p) { return furColor(p, 0.14f, -0.1f); };
        b.ellipsoid(vec3(0, 0.02f, -0.16f), vec3(0.15f * bulk, 0.2f * bulk, 0.24f), col);  // deep chest
        b.ellipsoid(vec3(0, 0.02f, 0.18f), vec3(0.14f * bulk, 0.18f * bulk, 0.22f), col);  // hindquarters
        b.ellipsoid(vec3(0, -0.05f, 0.0f), vec3(0.13f * bulk, 0.16f * bulk, 0.2f), col);
        b.ellipsoid(vec3(0, 0.04f, 0.01f), vec3(0.135f * bulk, 0.16f * bulk, 0.3f), col);
        b.capsule(vec3(0, 0.1f, 0.38f), vec3(0, 0.06f, 0.44f), 0.025f, 0.02f, solid(stripe)); // short dark tail
        d.add("body", b.build(), -1, vec3(0, bodyY, 0));
    }
    {
        // Neck held up, short head; horns between the ears. The neck is its own part, from low in the chest up to the poll, so
        // grazing can bend it down and lift the face again (D-C43). Shapes below are in the old head space (pivot at the
        // front of the chest); n0 is the neck's root and c the poll in that space.
        const vec3 n0(0.0f, -0.1f, 0.04f), c(0.0f, 0.2f, -0.09f);
        int neck = -1;
        {
            Sculpt nk(sp.modelVoxel, s, vec3(-0.15f, -0.1f, -0.25f), vec3(0.15f, 0.45f, 0.12f));
            nk.capsule(vec3(0, 0.06f, -0.02f), vec3(0, 0.31f, -0.14f), 0.085f * bulk, 0.064f,
                       [&](vec3 p) { return furColor(p + n0, 0.45f, -1.0f); });
            neck = d.add("neck", nk.build(), 0, (vec3(0, 0.04f, -0.33f) + n0) * s);
        }
        Sculpt h(sp.modelVoxel, s, vec3(-0.2f, -0.15f, -0.45f) - c, vec3(0.2f, 0.65f, 0.25f) - c);
        const float k = headK;
        auto headCol0 = [&](vec3 p) -> u16 {
            if (p.z < -0.275f * k) return nose;
            // Black band from the horn base over the eye down to the corner of the mouth on each side.
            const float t = std::clamp((p.z + 0.1f * k) / (-0.17f * k), 0.0f, 1.0f); // 0 at the horns .. 1 at the muzzle
            const float bandY = (0.33f - 0.11f * t) * k;
            if (std::abs(p.x) > 0.02f * k && std::abs(p.y - bandY) < 0.022f * k && p.z < -0.08f * k) return mask;
            if (p.y > 0.2f * k && p.z < -0.06f * k) return face;
            if (p.z < -0.2f * k) return face;
            return furColor(p, 0.4f, 0.12f);
        };
        auto headCol = [&](vec3 p) { return headCol0(p + c); };
        h.capsule(vec3(0, 0.12f, -0.05f) - c, vec3(0, 0.21f, -0.1f) - c, 0.07f * bulk, 0.064f, [&](vec3 p) { return furColor(p + c, 0.45f, -1.0f); }); // throat
        h.ellipsoid(vec3(0, 0.27f, -0.13f) * k - c, vec3(0.06f, 0.065f, 0.08f) * k, headCol);
        h.capsule(vec3(0, 0.255f, -0.17f) * k - c, vec3(0, 0.215f, -0.285f) * k - c, 0.048f * k, 0.03f * k, headCol);
        for (int side = -1; side <= 1; side += 2) {
            const float x = static_cast<float>(side);
            h.sphere(vec3(0.05f * x, 0.285f, -0.165f) * k - c, 0.014f * k, solid(eye), false);
            const mat3 r = rotZ(-0.45f * x) * rotX(-0.1f);
            const vec3 ec = vec3(0.058f * x, 0.355f, -0.09f) * k - c;
            h.ellipsoid(ec, vec3(0.022f, 0.06f, 0.012f) * k * (young ? 1.15f : 1.0f),
                        [&](vec3 p) { return p.z < ec.z - 0.003f && std::abs(p.x - ec.x) < 0.012f * k ? innerEar : coat; }, true, r);
            if (young) continue;
            // Horn: straight up, slightly apart, the last third hooked backwards and down.
            const float L = (juv ? 0.4f : 1.0f) * rng.range(0.17f, 0.24f) * (male ? 1.05f : 0.95f);
            const float th = (male ? 1.25f : 1.0f) * (juv ? 0.8f : 1.0f);
            const float hook = juv ? 0.0f : (male ? 1.0f : 0.7f);
            const vec3 b0 = vec3(0.022f * x, 0.335f, -0.135f) * k - c;
            const vec3 b1 = b0 + vec3(0.008f * x, L * 0.62f, 0.004f);
            const vec3 b2 = b1 + vec3(0.003f * x, L * (0.38f - 0.18f * hook), 0.03f * hook);
            const vec3 b3 = b2 + vec3(0.0f, -0.045f * hook, 0.03f * hook);
            h.capsule(b0, b1, 0.017f * th, 0.014f * th, solid(horn), false); // thick enough to stay whole at the voxel size
            h.capsule(b1, b2, 0.014f * th, 0.012f * th, solid(horn), false);
            if (hook > 0) h.capsule(b2, b3, 0.012f * th, 0.01f, solid(horn), false);
        }
        d.add("head", h.build(), neck, (c - n0) * s); // neck carried forward, not upright
    }
    const float hipY = bodyY - 0.02f, shoulderY = bodyY - 0.05f;
    const float lt = young ? 1.35f : 1.05f; // sturdy legs
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        {
            const float L = shoulderY;
            Sculpt l(sp.modelVoxel, s, vec3(-0.08f, -L - 0.02f, -0.1f), vec3(0.08f, 0.05f, 0.1f));
            l.capsule(vec3(0), vec3(0, -L * 0.48f, 0.01f), 0.05f * lt, 0.028f * lt, [&](vec3 p) { return p.y < -0.12f ? legC : furColor(p, 1.0f, -1.0f); });
            l.capsule(vec3(0, -L * 0.48f, 0.01f), vec3(0, -L * 0.9f, 0.0f), 0.026f * lt, 0.021f * lt, solid(legC));
            l.capsule(vec3(0, -L * 0.9f, -0.005f), vec3(0, -L + 0.013f, -0.016f), 0.022f * lt, 0.024f * lt, solid(hoof));
            d.add(side < 0 ? "leg_fl" : "leg_fr", l.build(), 0, vec3(0.075f * x * bulk, -0.06f, -0.21f) * s);
        }
        {
            const float L = hipY;
            Sculpt l(sp.modelVoxel, s, vec3(-0.1f, -L - 0.02f, -0.12f), vec3(0.1f, 0.08f, 0.15f));
            l.ellipsoid(vec3(0, -0.07f, 0.0f), vec3(0.058f * bulk, 0.12f, 0.085f), [&](vec3 p) { return furColor(p, 1.0f, -1.0f); });
            l.capsule(vec3(0, -0.1f, 0.02f), vec3(0, -L * 0.55f, 0.075f), 0.044f * lt, 0.026f * lt, [&](vec3 p) { return p.y < -0.2f ? legC : furColor(p, 1.0f, -1.0f); });
            l.capsule(vec3(0, -L * 0.55f, 0.075f), vec3(0, -L * 0.92f, 0.045f), 0.025f * lt, 0.021f * lt, solid(legC));
            l.capsule(vec3(0, -L * 0.92f, 0.04f), vec3(0, -L + 0.013f, 0.03f), 0.022f * lt, 0.024f * lt, solid(hoof));
            d.add(side < 0 ? "leg_hl" : "leg_hr", l.build(), 0, vec3(0.07f * x * bulk, -0.02f, 0.23f) * s);
        }
    }
    d.m.label = male ? "Bock" : "Geiss";
    d.offsetM[0] = vec3(0, bodyY * s, 0);
}

// ---------------------------------------------------------------------------------------------------------------
// Alpine marmot (Marmota marmota, D-C42): a stout ground squirrel of 50 cm with a 15 cm bushy tail, short legs and a blunt
// head. Grizzled grey-brown above, rusty yellow below, the top of the head dark, the muzzle pale, small round ears, the
// tail dark towards the tip. Young of the year are smaller and dark grey. Built from the mouse's parts, so it sits up
// and scurries with the mouse poses.
// ---------------------------------------------------------------------------------------------------------------
void buildMarmot(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 1.04f : 0.97f);
    const float fat = rng.range(0.92f, 1.1f); // fat before the winter sleep, lean in spring
    Palette& pal = d.m.palette;
    vec3 backC = pickColor(a, "backs", rng, 0.05f);
    if (young) backC = glm::mix(backC, pickColor(a, "young", rng, 0.03f), 0.7f);
    else if (juv) backC = glm::mix(backC, pickColor(a, "young", rng, 0.03f), 0.35f);
    const u16 back = pal.add(backC, 0.1f);
    const u16 grizzle = pal.add(glm::mix(backC, vec3(0.75f, 0.7f, 0.6f), 0.2f), 0.08f); // pale hair tips
    const u16 belly = pal.add(young ? glm::mix(backC, pickColor(a, "belly", rng, 0.03f), 0.4f) : pickColor(a, "belly", rng, 0.04f), 0.07f);
    const u16 cap = pal.add(pickColor(a, "cap", rng, 0.04f), 0.06f);
    const u16 muzzle = pal.add(pickColor(a, "muzzle", rng, 0.03f), 0.05f);
    const u16 nose = pal.add(pickColor(a, "nose", rng, 0.03f), 0.03f);
    const u16 eye = pal.add(pickColor(a, "eye", rng, 0.0f), 0.0f);
    const u16 tailTip = pal.add(pickColor(a, "tailTip", rng, 0.04f), 0.06f);
    const u16 claw = pal.add(pickColor(a, "claws", rng, 0.03f), 0.03f);
    const u64 fs = hashCombine(seed, 77);
    auto coat = [&](vec3 p) -> u16 {
        if (p.y < -0.04f) return belly;
        return valueNoise3(p * 60.0f, fs) > 0.5f ? grizzle : back;
    };
    const float bodyY = 0.11f * fat;
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.15f, -0.13f, -0.25f), vec3(0.15f, 0.13f, 0.27f));
        b.ellipsoid(vec3(0, 0.0f, -0.02f), vec3(0.1f * fat, 0.095f * fat, 0.2f), coat);
        b.ellipsoid(vec3(0, -0.005f, 0.1f), vec3(0.115f * fat, 0.1f * fat, 0.13f), coat); // heavy rump
        d.add("body", b.build(), -1, vec3(0, bodyY * s, 0));
    }
    {
        const float k = young ? 1.2f : juv ? 1.07f : 1.0f;
        Sculpt h(sp.modelVoxel, s * k, vec3(-0.08f, -0.07f, -0.12f), vec3(0.08f, 0.08f, 0.06f));
        auto headCol = [&](vec3 p) -> u16 {
            if (p.z < -0.085f) return p.y > -0.01f ? nose : muzzle;
            if (p.z < -0.05f && p.y < 0.01f) return muzzle; // pale cheeks and lips
            if (p.y > 0.02f && p.z < 0.02f) return cap;     // dark crown
            return coat(p);
        };
        h.ellipsoid(vec3(0, 0.005f, -0.02f), vec3(0.058f, 0.052f, 0.06f), headCol);
        h.capsule(vec3(0, -0.005f, -0.05f), vec3(0, -0.012f, -0.088f), 0.04f, 0.026f, headCol);
        for (int side = -1; side <= 1; side += 2) {
            const float x = static_cast<float>(side);
            h.sphere(vec3(0.036f * x, 0.018f, -0.05f), 0.008f, solid(eye), false);
            h.ellipsoid(vec3(0.04f * x, 0.04f, -0.005f), vec3(0.013f, 0.012f, 0.007f), solid(back)); // small round ears in the fur
        }
        d.add("head", h.build(), 0, vec3(0, 0.03f, -0.2f) * s);
    }
    {
        const float L = (young ? 0.6f : juv ? 0.85f : 1.0f) * rng.range(0.13f, 0.17f);
        Sculpt t(sp.modelVoxel, s, vec3(-0.05f, -0.05f, -0.02f), vec3(0.05f, 0.08f, 0.2f));
        t.capsule(vec3(0), vec3(0, 0.02f, L), 0.034f, 0.03f, [&](vec3 p) { return p.z > L * 0.55f ? tailTip : coat(p); });
        d.add("tail", t.build(), 0, vec3(0, 0.0f, 0.23f) * s);
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        Sculpt f(sp.modelVoxel, s, vec3(-0.05f, -0.1f, -0.06f), vec3(0.05f, 0.03f, 0.05f));
        f.capsule(vec3(0), vec3(0, -0.06f, -0.005f), 0.03f, 0.022f, coat);
        f.capsule(vec3(0, -0.062f, -0.005f), vec3(0, -0.068f, -0.03f), 0.019f, 0.015f, solid(cap));
        f.capsule(vec3(0, -0.068f, -0.03f), vec3(0, -0.07f, -0.042f), 0.007f, 0.005f, solid(claw), false);
        d.add(side < 0 ? "leg_fl" : "leg_fr", f.build(), 0, vec3(0.06f * x * fat, -0.04f, -0.13f) * s);
        Sculpt hl(sp.modelVoxel, s, vec3(-0.06f, -0.1f, -0.08f), vec3(0.06f, 0.05f, 0.06f));
        hl.ellipsoid(vec3(0, -0.015f, 0), vec3(0.04f, 0.05f, 0.055f), coat);
        hl.capsule(vec3(0, -0.055f, 0.01f), vec3(0, -0.07f, -0.035f), 0.02f, 0.016f, solid(cap)); // long hind foot
        d.add(side < 0 ? "leg_hl" : "leg_hr", hl.build(), 0, vec3(0.07f * x * fat, -0.035f, 0.11f) * s);
    }
    d.m.label = male ? "Baer" : "Katze";
}

// ---------------------------------------------------------------------------------------------------------------
// Capybara (Hydrochoerus hydrochaeris, D-C59): the largest rodent, 1.1-1.3 m, a heavy barrel on short legs (the hind
// ones longer, the rump high), no tail. A big blunt, almost square head with the eyes, ears and nostrils high up so
// they stay above the water; small round ears. Coarse fur reddish to grey-brown, paler on the belly; adult males carry
// a dark bare scent gland (morillo) on top of the snout. Partly webbed toes. Young: rounder, the head larger.
// ---------------------------------------------------------------------------------------------------------------
void buildCapybara(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male ? 0.98f : 1.02f);
    const float bulk = rng.range(0.94f, 1.06f) * (young ? 0.96f : 1.0f);
    Palette& pal = d.m.palette;
    const vec3 furC = pickColor(a, "fur", rng, 0.06f);
    const u16 fur = pal.add(furC, 0.11f);
    const u16 furDark = pal.add(furC * 0.7f, 0.1f);
    const u16 furTip = pal.add(glm::mix(furC, vec3(0.42f, 0.3f, 0.17f), 0.3f), 0.1f);
    const u16 belly = pal.add(pickColor(a, "belly", rng, 0.05f), 0.08f);
    const u16 skin = pal.add(pickColor(a, "skin", rng, 0.05f), 0.05f);
    const u16 gland = pal.add(pickColor(a, "gland", rng, 0.04f), 0.04f);
    const u16 eye = pal.add(vec3(0.012f), 0.0f);
    const u64 fs = hashCombine(seed, 0xCA9B);
    auto coat = [&](vec3 p) -> u16 { // coarse, uneven bristles
        if (p.y < -0.13f) return belly;
        const float n = valueNoise3(p * vec3(45.0f, 30.0f, 45.0f), fs);
        return n > 0.4f ? furDark : n < -0.45f ? furTip : fur;
    };
    const float bodyY = 0.36f;
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.27f, -0.25f, -0.52f), vec3(0.27f, 0.27f, 0.52f));
        b.ellipsoid(vec3(0, 0.0f, -0.04f), vec3(0.19f * bulk, 0.19f * bulk, 0.44f), coat);   // barrel
        b.ellipsoid(vec3(0, 0.03f, 0.2f), vec3(0.21f * bulk, 0.21f * bulk, 0.27f), coat);    // high, round rump without a tail
        b.ellipsoid(vec3(0, 0.02f, -0.3f), vec3(0.15f * bulk, 0.17f * bulk, 0.16f), coat);   // shoulders, thick neck
        d.add("body", b.build(), -1, vec3(0, bodyY * s, 0));
    }
    {
        const float k = young ? 1.3f : juv ? 1.12f : 1.0f; // young: larger head
        Sculpt h(sp.modelVoxel, s * k, vec3(-0.12f, -0.15f, -0.3f), vec3(0.12f, 0.14f, 0.06f));
        // Deep, blunt head: a rounded box from the cheeks to the square snout.
        h.fill(vec3(-0.085f, -0.11f, -0.27f), vec3(0.085f, 0.07f, 0.0f), [&](vec3 p) -> u16 {
            const float t = std::clamp(-p.z / 0.27f, 0.0f, 1.0f);                        // 0 at the neck, 1 at the nose
            const float hx = 0.085f - 0.025f * t, top = 0.07f - 0.035f * t, bot = -0.11f + 0.02f * t;
            const float ex = std::abs(p.x) / hx, ey = (p.y - (top + bot) * 0.5f) / ((top - bot) * 0.5f);
            if (ex * ex * ex * ex + ey * ey * ey * ey > 1.0f) return 0;                    // squarish section
            if (male && age == Age::Adult && t > 0.35f && t < 0.62f && p.y > top - 0.018f && std::abs(p.x) < 0.03f) return gland;
            return p.y < bot + 0.03f ? belly : coat(p);
        });
        h.fill(vec3(-0.07f, -0.08f, -0.29f), vec3(0.07f, 0.03f, -0.26f), [&](vec3 p) -> u16 { // flat nose pad, split lip
            if (std::abs(p.x) > 0.06f - (p.y < -0.06f ? 0.015f : 0.0f)) return 0;
            if (p.y < -0.055f && std::abs(p.x) < 0.006f) return 0;
            return p.y > -0.01f ? skin : furDark;
        });
        for (int side = -1; side <= 1; side += 2) {
            const float x = static_cast<float>(side);
            h.sphere(vec3(0.03f * x, 0.02f, -0.285f), 0.009f, solid(eye), false);           // nostrils
            h.sphere(vec3(0.075f * x, 0.04f, -0.1f), 0.012f, solid(eye), false);            // eyes high on the head
            h.ellipsoid(vec3(0.06f * x, 0.085f, -0.02f), vec3(0.022f, 0.026f, 0.012f), solid(skin)); // small round ears
        }
        d.add("head", h.build(), 0, vec3(0, 0.1f, -0.46f) * s);
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        for (int front = 0; front < 2; ++front) {
            const float offY = front ? -0.08f : 0.0f;
            const float L = bodyY + offY; // from the pivot down to the sole: the front legs are shorter
            Sculpt l(sp.modelVoxel, s, vec3(-0.09f, -L - 0.04f, -0.12f), vec3(0.09f, 0.1f, 0.1f));
            if (front) {
                l.capsule(vec3(0, 0.02f, 0), vec3(0, -L * 0.55f, 0.01f), 0.055f, 0.036f, coat);
                l.capsule(vec3(0, -L * 0.55f, 0.01f), vec3(0, -L + 0.02f, -0.005f), 0.034f, 0.028f, solid(furDark));
            } else {
                l.ellipsoid(vec3(0, 0.0f, 0.01f), vec3(0.075f, 0.12f, 0.1f), coat);           // thigh in the rump
                l.capsule(vec3(0, -0.06f, 0.04f), vec3(0, -L * 0.6f, 0.06f), 0.05f, 0.032f, coat);
                l.capsule(vec3(0, -L * 0.6f, 0.06f), vec3(0, -L + 0.02f, 0.03f), 0.032f, 0.026f, solid(furDark));
            }
            // Foot: broad, the toes webbed by skin, dark hoof-like nails.
            l.ellipsoid(vec3(0, -L + 0.012f, front ? -0.03f : -0.02f), vec3(0.038f, 0.014f, front ? 0.05f : 0.07f), solid(skin));
            const vec3 off = front ? vec3(0.11f * x * bulk, offY, -0.3f) : vec3(0.12f * x * bulk, offY, 0.24f);
            d.add(front ? (side < 0 ? "leg_fl" : "leg_fr") : (side < 0 ? "leg_hl" : "leg_hr"), l.build(), 0, off * s);
        }
    }
    d.m.label = male ? "Maennchen" : "Weibchen";
}

// ---------------------------------------------------------------------------------------------------------------
// Slider (Trachemys, D-C59): a freshwater turtle, carapace 20-28 cm (females larger), high oval dome with a low keel
// and a slightly serrated rear edge, olive to brown with yellow whorls in every scute and dark seams; yellow plastron
// with dark blotches. Head and limbs dark olive with yellow stripes, a red or orange patch behind the eye. Webbed
// feet with claws (males: long front claws), a short pointed tail. Parts: body (shell), head (with the neck; slides
// back into the shell when alarmed), leg_fl/fr/hl/hr, tail. Hatchlings bright green.
// ---------------------------------------------------------------------------------------------------------------
void buildSlider(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male && age == Age::Adult ? 0.82f : 1.0f);
    const float L = a.value("length", 0.25f) * 0.5f; // half length of the carapace
    const float vox = sp.modelVoxel;
    Palette& pal = d.m.palette;
    const float green = young ? 0.85f : juv ? 0.45f : 0.0f; // the young are bright green, adults darken
    const vec3 hatch = pickColor(a, "hatchling", rng, 0.03f, "#4a7a2a");
    auto col = [&](const char* key, float jit) { return glm::mix(pickColor(a, key, rng, jit), hatch, green); };
    const u16 shell = pal.add(col("shell", 0.06f), 0.06f);
    const u16 whorl = pal.add(glm::mix(pickColor(a, "whorl", rng, 0.05f), vec3(0.6f, 0.62f, 0.12f), green * 0.5f), 0.05f);
    const u16 seam = pal.add(pickColor(a, "seam", rng, 0.04f), 0.04f);
    const u16 plastron = pal.add(pickColor(a, "plastron", rng, 0.04f), 0.04f);
    const u16 blotch = pal.add(pickColor(a, "blotch", rng, 0.04f), 0.04f);
    const u16 skin = pal.add(col("skin", 0.05f), 0.05f);
    const u16 stripe = pal.add(pickColor(a, "stripe", rng, 0.04f), 0.04f);
    const u16 patch = pal.add(pickColor(a, "patch", rng, 0.05f), 0.04f);
    const u16 claw = pal.add(pickColor(a, "claw", rng, 0.04f, "#3a3428"), 0.03f);
    const u16 eye = pal.add(vec3(0.02f, 0.025f, 0.01f), 0.0f);
    const u64 ns = hashCombine(seed, 0x5711D);
    const vec3 C(L * 0.74f, L * 0.5f, L); // carapace half extents: a higher dome than the sea turtle
    const float bodyY = L * 0.3f;         // low: the legs sprawl to the sides
    {
        Sculpt b(vox, s, vec3(-C.x - 0.01f, -C.y * 0.45f, -C.z - 0.01f), vec3(C.x + 0.01f, C.y + 0.01f, C.z + 0.02f));
        b.fill(vec3(-C.x, -C.y * 0.12f, -C.z), vec3(C.x, C.y, C.z + 0.01f), [&](vec3 p) -> u16 {
            const vec3 q = vec3(p.x / C.x, std::max(p.y, 0.0f) / C.y, p.z / C.z);
            const float edge = p.z > C.z * 0.6f ? 0.04f * std::abs(std::sin(p.x / C.x * 9.0f)) : 0.0f; // serrated rear marginals
            if (glm::dot(q, q) > 1.0f + edge || p.y < -C.y * 0.12f) return 0;
            // Scutes: five vertebrals along the middle, four costals on each side, a ring of marginals at the rim.
            const float ax = std::abs(p.x) / C.x, rz = p.z / C.z;
            const float rim = glm::dot(vec2(ax, rz), vec2(ax, rz));
            if (q.y < 0.32f) return std::fmod((rz + 1.0f) * 6.0f + ax * 2.0f, 1.0f) < 0.12f ? seam : (q.y < 0.05f ? whorl : shell); // marginals, a thin yellow rim
            const bool central = ax < 0.26f;
            const float cz = central ? (rz + 1.0f) * 2.5f : (rz + 1.0f) * 2.0f + 0.5f;
            const float fz = std::fmod(cz, 1.0f);
            if (fz < 0.07f || std::abs(ax - 0.26f) < 0.03f || (rim > 0.86f && rim < 0.9f)) return seam;
            // A yellow whorl in each scute, from a ring around its middle.
            const float cx = central ? 0.0f : 0.55f;
            const float r = glm::length(vec2((ax - cx) * 2.2f, (fz - 0.5f) * 1.6f));
            const float ring = std::abs(r - 0.42f - 0.08f * valueNoise3(p * 60.0f, ns));
            return ring < 0.04f && !young ? whorl : shell;
        });
        b.ellipsoid(vec3(0, -C.y * 0.18f, 0), vec3(C.x * 0.82f, C.y * 0.2f, C.z * 0.9f), [&](vec3 p) -> u16 { // plastron
            return valueNoise3(p * 70.0f, ns ^ 1) > 0.45f && !young ? blotch : plastron;
        });
        if (!young) b.fill(vec3(-0.004f, C.y * 0.8f, -C.z * 0.6f), vec3(0.004f, C.y * 1.02f, C.z * 0.6f), [&](vec3 p) -> u16 { // low keel
            const vec3 q = vec3(0, (p.y - 0.002f) / C.y, p.z / C.z);
            return glm::dot(q, q) <= 1.0f && glm::dot(q, q) > 0.9f ? shell : u16(0);
        });
        d.add("body", b.build(), -1, vec3(0, bodyY * s, 0));
    }
    // Stripes on the skin: yellow lines along the limbs and the neck.
    auto striped = [&](float freq) {
        return [&, freq](vec3 p) -> u16 { return std::fmod(std::abs(p.x * freq + p.y * freq * 0.6f) + 10.0f, 1.0f) < 0.28f ? stripe : skin; };
    };
    {
        const float k = young ? 1.35f : juv ? 1.15f : 1.0f;
        Sculpt h(vox, s * k, vec3(-L * 0.25f, -L * 0.25f, -L * 0.85f), vec3(L * 0.25f, L * 0.3f, L * 0.1f));
        h.capsule(vec3(0, -0.002f, 0.0f), vec3(0, L * 0.06f, -L * 0.45f), L * 0.15f, L * 0.12f, striped(1.0f / (L * 0.08f)));
        const vec3 hc(0, L * 0.08f, -L * 0.58f);
        h.ellipsoid(hc, vec3(L * 0.16f, L * 0.13f, L * 0.2f), [&](vec3 p) -> u16 {
            const vec3 q = p - hc;
            if (std::abs(q.x) > L * 0.09f && q.z > -L * 0.02f && q.z < L * 0.12f && std::abs(q.y - L * 0.02f) < L * 0.045f) return patch; // red ear patch
            if (std::abs(q.x) > L * 0.07f && std::fmod(std::abs(q.y) / (L * 0.05f) + 0.3f, 1.0f) < 0.35f) return stripe;
            return skin;
        });
        h.ellipsoid(hc + vec3(0, -L * 0.03f, -L * 0.17f), vec3(L * 0.08f, L * 0.06f, L * 0.06f), solid(skin)); // pointed snout
        for (int side = -1; side <= 1; side += 2) h.sphere(hc + vec3(L * 0.12f * side, L * 0.05f, -L * 0.07f), L * 0.035f, solid(eye), false);
        d.add("head", h.build(), 0, vec3(0, C.y * 0.05f, -C.z * 0.82f) * s);
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        for (int front = 0; front < 2; ++front) {
            const float Ll = bodyY; // from the pivot at the shell edge down to the sole
            Sculpt l(vox, s, vec3(-L * 0.4f, -Ll - L * 0.08f, -L * 0.4f), vec3(L * 0.4f, L * 0.12f, L * 0.4f));
            const vec3 foot(L * 0.3f * x, -Ll + L * 0.03f, front ? -L * 0.12f : L * 0.08f);
            l.capsule(vec3(0), foot * vec3(0.7f, 0.6f, 0.7f), L * 0.1f, L * 0.08f, striped(1.0f / (L * 0.12f)));
            l.capsule(foot * vec3(0.7f, 0.6f, 0.7f), foot, L * 0.08f, L * 0.06f, solid(skin));
            l.ellipsoid(foot + vec3(0.0f, 0.0f, front ? -L * 0.07f : L * 0.0f), vec3(L * 0.1f, L * 0.03f, L * 0.12f), solid(skin)); // webbed paddle
            const float clawLen = front && male && age == Age::Adult ? L * 0.14f : L * 0.06f; // males: long claws for courtship
            for (int t = -1; t <= 1; ++t)
                l.capsule(foot + vec3(L * 0.05f * t, 0, front ? -L * 0.15f : -L * 0.08f), foot + vec3(L * 0.06f * t, -L * 0.01f, (front ? -L * 0.15f : -L * 0.08f) - clawLen),
                          L * 0.015f, L * 0.01f, solid(claw));
            const vec3 off(C.x * 0.62f * x, 0.0f, front ? -C.z * 0.55f : C.z * 0.6f);
            d.add(front ? (side < 0 ? "leg_fl" : "leg_fr") : (side < 0 ? "leg_hl" : "leg_hr"), l.build(), 0, off * s);
        }
    }
    {
        const float T = male && age == Age::Adult ? L * 0.45f : L * 0.3f; // males: longer, thicker tail
        Sculpt t(vox, s, vec3(-L * 0.12f, -L * 0.15f, -L * 0.05f), vec3(L * 0.12f, L * 0.1f, T + L * 0.05f));
        t.capsule(vec3(0), vec3(0, -L * 0.06f, T), L * 0.07f, L * 0.02f, striped(1.0f / (L * 0.1f)));
        d.add("tail", t.build(), 0, vec3(0, -C.y * 0.05f, C.z * 0.88f) * s);
    }
    d.m.label = male ? "Maennchen" : "Weibchen";
}

// ---------------------------------------------------------------------------------------------------------------
// Hippopotamus (Hippopotamus amphibius, D-C60): a barrel of 3.5-4.5 m on short pillar legs, nearly hairless grey-purple
// skin turning pink around the eyes, ears, the mouth and in the creases. A huge head: the broad muzzle with the nostrils
// on top, eyes and small ears high up, so all of them stay above the water. The lower jaw is a part of its own (jaw)
// with the long ivory tusks; it opens wide for the yawn. Short flat tail. Calves: rounder, pinker, the head larger.
// ---------------------------------------------------------------------------------------------------------------
void buildHippo(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male && age == Age::Adult ? 1.06f : 0.96f);
    const float bulk = rng.range(0.95f, 1.06f);
    Palette& pal = d.m.palette;
    const vec3 skinC = pickColor(a, "skin", rng, 0.05f);
    const vec3 pinkC = pickColor(a, "pink", rng, 0.05f);
    const u16 skin = pal.add(glm::mix(skinC, pinkC, young ? 0.35f : 0.0f), 0.06f);
    const u16 skinDark = pal.add(skinC * 0.72f, 0.05f);
    const u16 pink = pal.add(pinkC, 0.06f);
    const u16 mouth = pal.add(pickColor(a, "mouth", rng, 0.04f), 0.05f);
    const u16 tusk = pal.add(pickColor(a, "tusk", rng, 0.03f), 0.03f);
    const u16 nail = pal.add(skinC * 0.45f, 0.03f);
    const u16 eye = pal.add(vec3(0.02f, 0.012f, 0.01f), 0.0f);
    const u64 ns = hashCombine(seed, 0x1990);
    auto hide = [&](vec3 p) -> u16 { // smooth hide, pinkish below and in the creases, dark on the back
        if (p.y < -0.38f) return pink;
        const float n = valueNoise3(p * vec3(6.0f, 9.0f, 6.0f), ns);
        return n > 0.45f ? skinDark : (n < -0.6f && p.y < -0.1f ? pink : skin);
    };
    const float bodyY = 0.88f;
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.72f, -0.62f, -1.4f), vec3(0.72f, 0.62f, 1.4f));
        b.ellipsoid(vec3(0, 0.0f, 0.0f), vec3(0.6f * bulk, 0.54f * bulk, 1.25f), hide);           // barrel
        b.ellipsoid(vec3(0, 0.02f, 0.55f), vec3(0.64f * bulk, 0.56f * bulk, 0.72f), hide);        // broad rump
        b.ellipsoid(vec3(0, 0.05f, -0.75f), vec3(0.52f * bulk, 0.52f * bulk, 0.62f), hide);       // shoulders and the short thick neck
        d.add("body", b.build(), -1, vec3(0, bodyY * s, 0));
    }
    int head = -1;
    {
        const float k = (young ? 1.3f : juv ? 1.12f : 1.0f) * 1.22f; // a huge head
        Sculpt h(sp.modelVoxel, s * k, vec3(-0.4f, -0.35f, -0.95f), vec3(0.4f, 0.42f, 0.25f));
        h.ellipsoid(vec3(0, 0.05f, -0.15f), vec3(0.3f, 0.28f, 0.32f), hide);                       // cranium
        h.ellipsoid(vec3(0, -0.02f, -0.6f), vec3(0.3f, 0.2f, 0.3f), [&](vec3 p) -> u16 {          // bulbous upper muzzle
            return p.y < -0.12f ? pink : (std::abs(p.x) > 0.24f ? pink : skin);
        });
        for (int side = -1; side <= 1; side += 2) {
            const float x = static_cast<float>(side);
            h.ellipsoid(vec3(0.1f * x, 0.15f, -0.78f), vec3(0.07f, 0.05f, 0.06f), solid(skin));    // nostril mounds on top
            h.sphere(vec3(0.1f * x, 0.2f, -0.8f), 0.022f, solid(eye), false);
            h.ellipsoid(vec3(0.2f * x, 0.27f, -0.12f), vec3(0.07f, 0.06f, 0.07f), solid(skin));    // raised eye sockets
            h.ellipsoid(vec3(0.2f * x, 0.29f, -0.12f), vec3(0.06f, 0.035f, 0.05f), solid(pink));
            h.sphere(vec3(0.255f * x, 0.29f, -0.15f), 0.03f, solid(eye), false);
            h.ellipsoid(vec3(0.17f * x, 0.36f, 0.05f), vec3(0.04f, 0.06f, 0.03f), solid(pink));    // small ears
        }
        head = d.add("head", h.build(), 0, vec3(0, 0.08f, -1.22f) * s);
        // Lower jaw: hinge under the cheek, broad chin, pink inside, two long curved tusks and two forward incisors.
        Sculpt j(sp.modelVoxel, s * k, vec3(-0.38f, -0.3f, -0.85f), vec3(0.38f, 0.25f, 0.1f));
        j.ellipsoid(vec3(0, -0.05f, -0.4f), vec3(0.3f, 0.13f, 0.42f), [&](vec3 p) -> u16 { return p.y > 0.03f ? mouth : pink; });
        for (int side = -1; side <= 1; side += 2) {
            const float x = static_cast<float>(side);
            j.capsule(vec3(0.2f * x, 0.02f, -0.62f), vec3(0.22f * x, young ? 0.06f : 0.2f, young ? -0.66f : -0.72f), 0.035f, 0.02f, solid(tusk));
            j.capsule(vec3(0.06f * x, 0.0f, -0.78f), vec3(0.07f * x, 0.04f, young ? -0.82f : -0.9f), 0.025f, 0.018f, solid(tusk));
        }
        d.add("jaw", j.build(), head, vec3(0, -0.12f, -0.15f) * s * k);
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        for (int front = 0; front < 2; ++front) {
            const float offY = -0.22f;
            const float L = bodyY + offY;
            Sculpt l(sp.modelVoxel, s, vec3(-0.25f, -L - 0.08f, -0.25f), vec3(0.25f, 0.25f, 0.25f));
            l.ellipsoid(vec3(0, 0.0f, 0), vec3(0.22f, 0.3f, 0.24f), hide);                         // upper leg in the body
            l.capsule(vec3(0, -0.1f, 0), vec3(0, -L + 0.1f, 0), 0.17f, 0.15f, solid(skin));       // pillar
            l.ellipsoid(vec3(0, -L + 0.06f, -0.03f), vec3(0.17f, 0.07f, 0.18f), solid(skinDark)); // foot
            for (int t = -1; t <= 1; t += 2) l.sphere(vec3(0.08f * t, -L + 0.04f, -0.18f), 0.04f, solid(nail), false);
            const vec3 off = front ? vec3(0.36f * x * bulk, offY, -0.8f) : vec3(0.38f * x * bulk, offY, 0.8f);
            d.add(front ? (side < 0 ? "leg_fl" : "leg_fr") : (side < 0 ? "leg_hl" : "leg_hr"), l.build(), 0, off * s);
        }
    }
    {
        Sculpt t(sp.modelVoxel, s, vec3(-0.1f, -0.35f, -0.05f), vec3(0.1f, 0.08f, 0.2f));
        t.capsule(vec3(0), vec3(0, -0.28f, 0.1f), 0.07f, 0.04f, solid(skin));
        t.ellipsoid(vec3(0, -0.3f, 0.1f), vec3(0.06f, 0.05f, 0.025f), solid(skinDark)); // flattened bristly tip
        d.add("tail", t.build(), 0, vec3(0, 0.15f, 1.3f) * s);
    }
    d.m.label = male ? "Bulle" : "Kuh";
}

// ---------------------------------------------------------------------------------------------------------------
// Nile crocodile (Crocodylus niloticus, D-C60): 3.5-5 m, a low armoured trunk with rows of raised scutes (osteoderms),
// sprawling legs with webbed hind feet, a long flattened tail with a double crest that becomes single towards the tip
// (two parts, tail and tail2, for the swimming wave), a long flat snout with eyes and nostrils on top. The lower jaw is
// a part of its own (jaw) and gapes while basking; the teeth show along the closed jaw. Olive to grey-brown with dark
// bands on the back and tail, the belly cream. Hatchlings yellowish with black bands.
// ---------------------------------------------------------------------------------------------------------------
void buildCrocodile(Draft& d, const SpeciesDef& sp, Rng& rng, bool male, Age age, u64 seed) {
    const bool young = age == Age::Baby, juv = age == Age::Juvenile;
    const auto& a = sp.appearance;
    const vec2 scaleRange = a.contains("scale") ? vec2(a["scale"][0].get<float>(), a["scale"][1].get<float>()) : vec2(1);
    const float s = rng.range(scaleRange.x, scaleRange.y) * sp.ageScale(age) * (male && age == Age::Adult ? 1.08f : 0.9f);
    Palette& pal = d.m.palette;
    const float yellow = young ? 0.7f : juv ? 0.35f : 0.0f;
    const vec3 hatch = pickColor(a, "hatchling", rng, 0.03f, "#8a8a3a");
    const vec3 backC = glm::mix(pickColor(a, "back", rng, 0.05f), hatch, yellow);
    const u16 back = pal.add(backC, 0.07f);
    const u16 band = pal.add(pickColor(a, "band", rng, 0.04f), 0.05f);
    const u16 scute = pal.add(backC * 0.8f, 0.06f);
    const u16 belly = pal.add(pickColor(a, "belly", rng, 0.04f), 0.05f);
    const u16 mouth = pal.add(pickColor(a, "mouth", rng, 0.04f), 0.04f);
    const u16 tooth = pal.add(pickColor(a, "tooth", rng, 0.03f), 0.03f);
    const u16 eye = pal.add(pickColor(a, "eye", rng, 0.04f), 0.02f);
    const u16 pupil = pal.add(vec3(0.01f), 0.0f);
    const float bandFreq = 1.0f / 0.32f;
    auto hide = [&](vec3 p, float z0) -> u16 { // cream belly, dark bands across the back and flanks
        if (p.y < -0.06f) return belly;
        return std::fmod(std::abs(p.z + z0) * bandFreq, 1.0f) < (young ? 0.4f : 0.22f) ? band : back;
    };
    const float bodyY = 0.32f;
    {
        Sculpt b(sp.modelVoxel, s, vec3(-0.4f, -0.22f, -0.78f), vec3(0.4f, 0.26f, 0.78f));
        b.fill(vec3(-0.36f, -0.18f, -0.76f), vec3(0.36f, 0.22f, 0.76f), [&](vec3 p) -> u16 {
            const float t = p.z / 0.76f;                                       // -1 neck .. 1 hips
            const float w = 0.34f * std::sqrt(std::max(0.0f, 1.0f - t * t * 0.55f)), hgt = 0.17f * std::sqrt(std::max(0.0f, 1.0f - t * t * 0.6f));
            const float ex = p.x / w, ey = p.y / (p.y > 0 ? hgt : hgt * 0.9f);
            const bool grid = std::fmod(std::abs(p.z) * 7.0f, 1.0f) < 0.55f && std::fmod(std::abs(p.x) * 7.0f + 0.25f, 1.0f) < 0.5f;
            const float bump = ey / 1.22f;
            if (ex * ex + ey * ey * ey * ey > 1.0f) // raised scutes in rows along the back
                return ey > 0 && grid && ex * ex < 0.5f && ex * ex + bump * bump * bump * bump <= 1.0f ? scute : u16(0);
            if (ey > 0.9f && ex * ex < 0.5f) return scute;
            return hide(p, 0.0f);
        });
        d.add("body", b.build(), -1, vec3(0, bodyY * s, 0));
    }
    {
        const float k = young ? 1.4f : juv ? 1.15f : 1.0f;
        const float Lh = 0.62f;
        Sculpt h(sp.modelVoxel, s * k, vec3(-0.25f, -0.12f, -Lh - 0.04f), vec3(0.25f, 0.2f, 0.06f));
        // Upper skull and snout: a long flat wedge, the eyes raised on top at the back, the nostril knob at the tip.
        h.fill(vec3(-0.22f, -0.03f, -Lh), vec3(0.22f, 0.14f, 0.04f), [&](vec3 p) -> u16 {
            const float t = std::clamp(-p.z / Lh, 0.0f, 1.0f);
            const float w = 0.2f - 0.12f * t + (t > 0.85f ? 0.015f : 0.0f), top = 0.1f - 0.07f * t;
            if (std::abs(p.x) > w || p.y > top || p.y < -0.02f) return 0;
            if (p.y < 0.0f && std::abs(p.x) > w - 0.02f && std::fmod(-p.z * 30.0f, 1.0f) < 0.4f) return tooth; // teeth along the edge
            return hide(p, 0.9f);
        });
        for (int side = -1; side <= 1; side += 2) {
            const float x = static_cast<float>(side);
            h.ellipsoid(vec3(0.075f * x, 0.13f, -0.08f), vec3(0.045f, 0.04f, 0.05f), solid(back)); // eye knobs
            h.sphere(vec3(0.08f * x, 0.155f, -0.09f), 0.022f, solid(eye), false);
            h.fill(vec3(0.08f * x - 0.004f, 0.15f, -0.105f), vec3(0.08f * x + 0.004f, 0.18f, -0.075f), solid(pupil), false);
        }
        h.ellipsoid(vec3(0, 0.045f, -Lh + 0.04f), vec3(0.05f, 0.03f, 0.04f), solid(scute)); // nostril knob
        const int head = d.add("head", h.build(), 0, vec3(0, 0.03f, -0.76f) * s);
        Sculpt j(sp.modelVoxel, s * k, vec3(-0.25f, -0.12f, -Lh - 0.04f), vec3(0.25f, 0.06f, 0.06f));
        j.fill(vec3(-0.21f, -0.07f, -Lh), vec3(0.21f, 0.0f, 0.04f), [&](vec3 p) -> u16 {
            const float t = std::clamp(-p.z / Lh, 0.0f, 1.0f);
            const float w = 0.19f - 0.12f * t;
            if (std::abs(p.x) > w || p.y < -0.06f + 0.03f * t) return 0;
            if (p.y > -0.012f) return std::abs(p.x) > w - 0.02f && std::fmod(-p.z * 30.0f + 0.5f, 1.0f) < 0.4f ? tooth : mouth;
            return belly;
        });
        d.add("jaw", j.build(), head, vec3(0, -0.03f, 0.0f) * s * k);
    }
    {
        // Tail in two parts; tall, flat, with a double then single crest of scutes on top.
        auto tailPart = [&](float L, float h0, float h1, float w0, float w1, float z0) {
            Sculpt t(sp.modelVoxel, s, vec3(-w0 - 0.02f, -h0 - 0.02f, -0.04f), vec3(w0 + 0.02f, h0 + 0.1f, L + 0.04f));
            t.fill(vec3(-w0, -h0, -0.02f), vec3(w0, h0 + 0.08f, L), [&](vec3 p) -> u16 {
                const float u = std::clamp(p.z / L, 0.0f, 1.0f);
                const float w = w0 + (w1 - w0) * u, hh = h0 + (h1 - h0) * u;
                const float ey = p.y / hh;
                if (std::abs(p.x) > w * std::sqrt(std::max(0.0f, 1.0f - std::min(ey * ey, 1.0f)))) {
                    // crests: a ridge of plates above the tail (two rows near the base, one further out)
                    const bool two = z0 + p.z < 0.6f;
                    const float rx = two ? std::abs(std::abs(p.x) - w * 0.45f) : std::abs(p.x);
                    const bool plate = std::fmod(p.z * 8.0f, 1.0f) < 0.6f;
                    return (p.y > hh * 0.8f && p.y < hh + 0.06f * (1.0f - u * 0.5f) && rx < 0.015f + 0.01f * (1.0f - u) && plate) ? scute : u16(0);
                }
                if (std::abs(ey) > 1.0f) return 0;
                return hide(p, z0 + 0.76f);
            });
            return t.build();
        };
        const int t1 = d.add("tail", tailPart(0.85f, 0.15f, 0.1f, 0.2f, 0.11f, 0.0f), 0, vec3(0, -0.01f, 0.74f) * s);
        d.add("tail2", tailPart(0.95f, 0.1f, 0.03f, 0.11f, 0.02f, 0.85f), t1, vec3(0, 0.0f, 0.84f) * s);
    }
    for (int side = -1; side <= 1; side += 2) {
        const float x = static_cast<float>(side);
        for (int front = 0; front < 2; ++front) {
            const float offY = -0.04f;
            const float L = bodyY + offY;
            Sculpt l(sp.modelVoxel, s, vec3(-0.4f, -L - 0.05f, -0.25f), vec3(0.4f, 0.1f, 0.25f));
            const vec3 knee(0.16f * x, -0.05f, front ? 0.02f : -0.02f);
            const vec3 foot(0.22f * x, -L + 0.03f, front ? -0.06f : 0.02f);
            l.capsule(vec3(0), knee, front ? 0.06f : 0.08f, 0.055f, [&](vec3 p) { return hide(p + vec3(0, 0.1f, 0), 0.3f); });
            l.capsule(knee, foot, 0.05f, 0.04f, [&](vec3 p) { return hide(p + vec3(0, 0.1f, 0), 0.3f); });
            for (int t = -1; t <= 1; ++t) // splayed toes (webbed behind)
                l.capsule(foot, foot + vec3(0.05f * t + 0.03f * x, -0.01f, front ? -0.1f : -0.13f), 0.022f, 0.014f, solid(back));
            if (!front) l.ellipsoid(foot + vec3(0.03f * x, -0.01f, -0.08f), vec3(0.08f, 0.012f, 0.06f), solid(back));
            const vec3 off = front ? vec3(0.24f * x, offY, -0.5f) : vec3(0.26f * x, offY, 0.48f);
            d.add(front ? (side < 0 ? "leg_fl" : "leg_fr") : (side < 0 ? "leg_hl" : "leg_hr"), l.build(), 0, off * s);
        }
    }
    d.m.label = male ? "Maennchen" : "Weibchen";
}

void finish(Draft& d, const SpeciesDef& sp) {
    CreatureModel& m = d.m;
    if (m.prop.empty()) m.voxel = sp.modelVoxel;
    for (size_t i = 0; i < m.parts.size(); ++i) m.parts[i].offset = d.offsetM[i] / sp.modelVoxel;
    // Parent offsets were given relative to the parent's pivot in meters; parts are already in pivot space.
    std::vector<mat4> pose;
    computePose(sp, m, AnimState{}, pose);
    vec3 lo(1e9f), hi(-1e9f);
    for (size_t i = 0; i < m.parts.size(); ++i) {
        const VoxelModel& vm = m.parts[i].model;
        if (vm.empty()) continue;
        for (int c = 0; c < 8; ++c) {
            const vec3 corner = vec3((c & 1) ? vm.size().x : 0, (c & 2) ? vm.size().y : 0, (c & 4) ? vm.size().z : 0) - vec3(vm.anchor());
            const vec3 p = vec3(pose[i] * vec4(corner, 1.0f));
            lo = glm::min(lo, p);
            hi = glm::max(hi, p);
        }
    }
    m.boundsMin = lo;
    m.boundsMax = hi;
    m.height = hi.y * m.voxel;
    const int head = m.find("head");
    m.eyeHeight = head >= 0 ? vec3(pose[head] * vec4(0, 0, 0, 1)).y * m.voxel + 0.03f : m.height * 0.8f;
}

} // namespace

u16 Palette::add(vec3 linear, float var, bool glows) {
    if (colors.size() >= 0xFFFF) throw std::runtime_error("Creature palette full");
    colors.push_back(glm::clamp(linear, vec3(0.0f), vec3(1.0f)));
    variation.push_back(var);
    glow.push_back(glows ? 1 : 0);
    return static_cast<u16>(colors.size() - 1);
}

int CreatureModel::find(const std::string& part) const {
    for (size_t i = 0; i < parts.size(); ++i)
        if (parts[i].name == part) return static_cast<int>(i);
    return -1;
}

std::vector<CreatureModel> buildSpeciesModels(const SpeciesDef& sp, u64 seed) {
    std::vector<CreatureModel> out;
    u64 idHash = 1469598103934665603ull; // FNV-1a: the same on every compiler (std::hash is not)
    for (const char ch : sp.id) idHash = (idHash ^ static_cast<u8>(ch)) * 1099511628211ull;
    const u64 base = hashCombine(seed, idHash);
    auto make = [&](int sexIndex, Age age, int v) {
        Draft d;
        const u64 vs = hashCombine(hashCombine(base, static_cast<u64>(sexIndex * 2 + (age == Age::Baby ? 1 : age == Age::Juvenile ? 100 : 0))), static_cast<u64>(v));
        Rng rng(vs);
        const bool male = sp.sexes[sexIndex].id == "male";
        if (sp.body == "deer") buildDeer(d, sp, rng, male, age, vs);
        else if (sp.body == "red_deer") buildRedDeer(d, sp, rng, male, age, vs);
        else if (sp.body == "bird") buildBird(d, sp, rng, male, age, vs);
        else if (sp.body == "frog") buildFrog(d, sp, rng, male, age, vs);
        else if (sp.body == "squirrel") buildSquirrel(d, sp, rng, male, age, vs);
        else if (sp.body == "owl") buildOwl(d, sp, rng, male, age, vs);
        else if (sp.body == "boar") buildBoar(d, sp, rng, male, age, vs);
        else if (sp.body == "fox") buildFox(d, sp, rng, male, age, vs);
        else if (sp.body == "wolf") buildWolf(d, sp, rng, male, age, vs);
        else if (sp.body == "lynx") buildLynx(d, sp, rng, male, age, vs);
        else if (sp.body == "cricket") buildCricket(d, sp, rng, male, age, vs);
        else if (sp.body == "mouse") buildMouse(d, sp, rng, male, age, vs);
        else if (sp.body == "hare") buildHare(d, sp, rng, male, age, vs);
        else if (sp.body == "jay") buildJay(d, sp, rng, male, age, vs);
        else if (sp.body == "woodpecker") buildWoodpecker(d, sp, rng, male, age, vs);
        else if (sp.body == "buzzard") buildBuzzard(d, sp, rng, male, age, vs);
        else if (sp.body == "kestrel") buildKestrel(d, sp, rng, male, age, vs);
        else if (sp.body == "gannet") buildGannet(d, sp, rng, male, age, vs);
        else if (sp.body == "duck") buildDuck(d, sp, rng, male, age, vs);
        else if (sp.body == "heron") buildHeron(d, sp, rng, male, age, vs);
        else if (sp.body == "otter") buildOtter(d, sp, rng, male, age, vs);
        else if (sp.body == "beaver") buildBeaver(d, sp, rng, male, age, vs);
        else if (sp.body == "crow") buildCrow(d, sp, rng, male, age, vs);
        else if (sp.body == "cuckoo") buildCuckoo(d, sp, rng, male, age, vs);
        else if (sp.body == "stork") buildStork(d, sp, rng, male, age, vs);
        else if (sp.body == "lark") buildLark(d, sp, rng, male, age, vs);
        else if (sp.body == "fish") buildFish(d, sp, rng, male, age, vs);
        else if (sp.body == "bat") buildBat(d, sp, rng, male, age, vs);
        else if (sp.body == "firefly") buildFirefly(d, sp, rng, male, age, vs);
        else if (sp.body == "bee" || sp.body == "bumblebee") buildBee(d, sp, rng, male, age, vs);
        else if (sp.body == "butterfly") buildButterfly(d, sp, rng, male, age, vs);
        else if (sp.body == "ant") buildAnt(d, sp, rng, male, age, vs);
        else if (sp.body == "cetacean" || sp.body == "shark") buildCetacean(d, sp, rng, male, age, vs);
        else if (sp.body == "octopus") buildOctopus(d, sp, rng, male, age, vs);
        else if (sp.body == "squid") buildSquid(d, sp, rng, male, age, vs);
        else if (sp.body == "serpent") buildSerpent(d, sp, rng, male, age, vs);
        else if (sp.body == "manta") buildManta(d, sp, rng, male, age, vs);
        else if (sp.body == "turtle") buildTurtle(d, sp, rng, male, age, vs);
        else if (sp.body == "crab") buildCrab(d, sp, rng, male, age, vs);
        else if (sp.body == "mudskipper") buildMudskipper(d, sp, rng, male, age, vs);
        else if (sp.body == "seacucumber") buildSeaCucumber(d, sp, rng, male, age, vs);
        else if (sp.body == "seal") buildSeal(d, sp, rng, male, age, vs);
        else if (sp.body == "cuttle") buildCuttle(d, sp, rng, male, age, vs);
        else if (sp.body == "jelly") buildJelly(d, sp, rng, male, age, vs);
        else if (sp.body == "hedgehog") buildHedgehog(d, sp, rng, male, age, vs);
        else if (sp.body == "badger") buildBadger(d, sp, rng, male, age, vs);
        else if (sp.body == "mole") buildMole(d, sp, rng, male, age, vs);
        else if (sp.body == "chamois") buildChamois(d, sp, rng, male, age, vs);
        else if (sp.body == "marmot") buildMarmot(d, sp, rng, male, age, vs);
        else if (sp.body == "capybara") buildCapybara(d, sp, rng, male, age, vs);
        else if (sp.body == "slider") buildSlider(d, sp, rng, male, age, vs);
        else if (sp.body == "hippo") buildHippo(d, sp, rng, male, age, vs);
        else if (sp.body == "crocodile") buildCrocodile(d, sp, rng, male, age, vs);
        else throw std::runtime_error("creatures.json: unbekannter Koerperbau '" + sp.body + "' bei " + sp.id);
        d.m.sexIndex = sexIndex;
        d.m.age = age;
        if (age != Age::Adult) {
            static const char* stages[] = {"", " - Bast, wachsend", " - Bast", " - Geweih abgeworfen"};
            d.m.label = sp.ageDef(age).label + (male && age == Age::Juvenile ? stages[std::clamp(sp.appearance.value("antlerStage", 0), 0, 3)] : "");
        }
        finish(d, sp);
        out.push_back(std::move(d.m));
    };
    for (int sx = 0; sx < static_cast<int>(sp.sexes.size()); ++sx)
        for (int v = 0; v < sp.variants; ++v) make(sx, Age::Adult, v);
    const int nYoung = std::max(2, sp.variants / 3);
    for (const Age age : {Age::Baby, Age::Juvenile})
        for (int v = 0; v < nYoung; ++v) make(v % static_cast<int>(sp.sexes.size()), age, v);
    if (sp.appearance.contains("winter")) {
        // The same animals again in their winter coat: same seeds, colors from appearance.winter.
        SpeciesDef cold = sp;
        cold.appearance.merge_patch(sp.appearance.at("winter"));
        cold.appearance.erase("winter");
        std::vector<CreatureModel> twins = buildSpeciesModels(cold, seed);
        const int n = static_cast<int>(out.size());
        for (int i = 0; i < n; ++i) {
            out[i].twin = n + i;
            twins[i].winter = true;
        }
        std::move(twins.begin(), twins.end(), std::back_inserter(out));
    }
    if (sp.antlers.has) {
        // Antler cycle (D-C23): the males again with cast antlers and in velvet, in both coats (same seeds, so same animals).
        const int n = static_cast<int>(out.size());
        for (int stage = 1; stage <= 3; ++stage) {
            SpeciesDef st = sp;
            st.antlers.has = false;
            st.appearance["antlerStage"] = stage;
            if (st.appearance.contains("winter")) st.appearance["winter"]["antlerStage"] = stage;
            std::vector<CreatureModel> set = buildSpeciesModels(st, seed); // same layout as `out`: summer, then winter coats
            for (int i = 0; i < n && i < static_cast<int>(set.size()); ++i) {
                if (out[i].age == Age::Baby || !out[i].prop.empty() || sp.sexes[out[i].sexIndex].id != "male") continue; // no antlers anyway
                set[i].twin = -1;
                set[i].antlerStage = stage;
                out[i].antlers[stage - 1] = static_cast<int>(out.size());
                out.push_back(std::move(set[i]));
            }
        }
    }
    if (sp.body == "crow")
        for (int v = 0; v < 2; ++v) {
            Draft d;
            const u64 vs = hashCombine(hashCombine(base, 0x4E57), static_cast<u64>(v));
            Rng rng(vs);
            buildRemains(d, sp, rng);
            finish(d, sp);
            out.push_back(std::move(d.m));
        }
    if (sp.nestSite == "top") // stork nests (D-C36), placed with the pair
        for (int v = 0; v < 3; ++v) {
            Draft d;
            const u64 vs = hashCombine(hashCombine(base, 0x5707), static_cast<u64>(v));
            Rng rng(vs);
            buildStorkNest(d, sp, rng, vs);
            finish(d, sp);
            out.push_back(std::move(d.m));
        }
    if (sp.school.nest == "mound") // anthills (D-C38), placed with the colony
        for (int v = 0; v < 3; ++v) {
            Draft d;
            const u64 vs = hashCombine(hashCombine(base, 0xA27), static_cast<u64>(v));
            Rng rng(vs);
            buildAnthill(d, sp, rng, vs);
            finish(d, sp);
            out.push_back(std::move(d.m));
        }
    if (sp.mole.has) // molehills (D-C40): four fresh, three old, placed with the mole
        for (int v = 0; v < 7; ++v) {
            Draft d;
            const u64 vs = hashCombine(hashCombine(base, 0x301E), static_cast<u64>(v));
            Rng rng(vs);
            buildMolehill(d, sp, rng, vs, v >= 4);
            finish(d, sp);
            out.push_back(std::move(d.m));
        }
    if (sp.home.type == "lodge")
        for (int v = 0; v < 6; ++v) {
            Draft d;
            const u64 vs = hashCombine(hashCombine(base, 0x10D6E), static_cast<u64>(v));
            Rng rng(vs);
            if (v < 2) buildLodge(d, sp, rng, vs);
            else buildStump(d, sp, rng, vs);
            finish(d, sp);
            out.push_back(std::move(d.m));
        }
    // Instance models may be at most 64 voxels per axis (Renderer::MAX_MODEL_SIZE): a bigger part would not be drawn.
    for (const CreatureModel& m : out)
        for (const auto& part : m.parts)
            if (const ivec3 sz = part.model.size(); glm::any(glm::greaterThan(sz, ivec3(64))))
                throw std::runtime_error("creatures.json: Teil '" + part.name + "' von " + sp.id + " ist " + std::to_string(sz.x) + "x" + std::to_string(sz.y) + "x" +
                                         std::to_string(sz.z) + " Voxel gross (hoechstens 64): modelVoxel vergroessern oder Teil teilen");
    return out;
}

// ---------------------------------------------------------------------------------------------------------------
// Poses
// ---------------------------------------------------------------------------------------------------------------
namespace {

struct PartPose {
    quat r{1, 0, 0, 0};
    vec3 t{0}; // meters, in the parent's space
    vec3 scale{1};
};

quat rx(float a) { return glm::angleAxis(a, vec3(1, 0, 0)); }
quat ry(float a) { return glm::angleAxis(a, vec3(0, 1, 0)); }
quat rz(float a) { return glm::angleAxis(a, vec3(0, 0, 1)); }

float wave(float phase, float offset) { return std::sin(phase + offset * 2.0f * PI); }

constexpr float GRAZE_NECK = 2.1f, GRAZE_POLL = 0.5f;

void poseDeer(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p) {
    // Heights scale with the body (deer 0.58 m; boar, fox and fawns differ).
    const float q = m.parts.empty() ? 1.0f : m.parts[0].offset.y * m.voxel / 0.58f;
    auto at = [&](const char* n) -> PartPose* {
        const int i = m.find(n);
        return i >= 0 ? &p[i] : nullptr;
    };
    PartPose *body = at("body"), *head = at("head"), *fl = at("leg_fl"), *fr = at("leg_fr"), *hl = at("leg_hl"), *hr = at("leg_hr");
    PartPose* neck = at("neck"); // chamois: own neck joint (D-C43)
    const float ph = an.phase;
    switch (an.pose) {
    case PoseKind::Move: {
        const float g = an.gaitAmount; // 0 walk .. 1 gallop
        if (g < 0.6f) {
            // Walk (4-beat) blending into trot (diagonal pairs).
            const float amp = 0.32f + 0.25f * g;
            const float k = std::min(g / 0.6f, 1.0f);
            fl->r = rx(amp * wave(ph, 0.25f * (1 - k) + 0.0f * k));
            fr->r = rx(amp * wave(ph, 0.75f * (1 - k) + 0.5f * k));
            hl->r = rx(amp * wave(ph, 0.0f * (1 - k) + 0.5f * k));
            hr->r = rx(amp * wave(ph, 0.5f * (1 - k) + 0.0f * k));
            body->t.y = 0.008f * std::abs(std::sin(ph));
            head->r = rx(-0.08f + 0.05f * std::sin(ph * 2.0f));
        } else {
            // Gallop / bounding flight: front legs together, then hind legs; body rocks.
            const float amp = 0.85f;
            fl->r = rx(amp * wave(ph, 0.0f));
            fr->r = rx(amp * wave(ph, 0.08f));
            hl->r = rx(amp * wave(ph, 0.5f));
            hr->r = rx(amp * wave(ph, 0.58f));
            body->r = rx(0.12f * std::sin(ph + 0.5f * PI));
            body->t.y = 0.05f * q * std::max(0.0f, std::sin(ph + 0.3f * PI));
            head->r = rx(0.1f + 0.08f * std::sin(ph));
        }
        break;
    }
    case PoseKind::Forage: {
        // Grazing: neck down, small nibbling movements; one step now and then is done by the AI. Red deer reach further.
        if (neck) {
            // Short-necked chamois: the neck swings far down from low in the chest, the face is lifted again at the poll
            // and the forelegs straddle a little, so the muzzle reaches the grass.
            neck->r = rx(-GRAZE_NECK + 0.04f * std::sin(an.time * 0.9f)) * ry(0.12f * std::sin(an.time * 0.7f));
            head->r = rx(GRAZE_POLL + 0.06f * std::sin(an.time * 7.0f));
            fl->r = rz(-0.12f) * rx(0.12f);
            fr->r = rz(0.12f) * rx(0.05f);
            break;
        }
        head->r = rx((q > 1.2f ? -1.8f : -1.15f) + 0.05f * std::sin(an.time * 7.0f)) * ry(0.15f * std::sin(an.time * 0.7f));
        fl->r = rx(0.05f);
        break;
    }
    case PoseKind::Alert: {
        head->r = ry(std::clamp(an.headYaw, -1.2f, 1.2f)) * rx(0.18f);
        // Stamping a front hoof.
        const float stamp = std::fmod(an.time, 2.2f);
        if (stamp < 0.35f) fl->r = rx(0.6f * std::sin(stamp / 0.35f * PI));
        break;
    }
    case PoseKind::Rest: {
        // Lying down: legs folded under the body.
        const float k = an.blend;
        body->t.y = -0.34f * q * k;
        fl->r = rx(-1.45f * k);
        fr->r = rx(-1.45f * k);
        hl->r = rx(1.25f * k);
        hr->r = rx(1.25f * k);
        hl->t = vec3(0, 0.06f * q * k, 0);
        hr->t = vec3(0, 0.06f * q * k, 0);
        head->r = rx(0.05f) * ry(0.4f * std::sin(an.time * 0.13f));
        break;
    }
    case PoseKind::Wallow: {
        // Wallowing (D-C8): lying in the mud, rolling onto one flank, rubbing, back, then the other flank.
        const float k = an.blend;
        const float s = std::sin(an.time * 0.45f);
        const float roll = 1.25f * std::clamp(s * 1.8f, -1.0f, 1.0f) * k;
        const float side = std::abs(roll) / 1.25f; // 0 upright .. 1 on the flank
        const float rub = 0.08f * std::sin(an.time * 5.0f) * side;
        body->t.y = (-0.34f - 0.06f * side) * q * k;
        body->r = rz(roll + rub);
        // Folded legs while upright, stretched out sideways (kicking a little) on the flank.
        const float fold = 1.0f - side;
        const float kick = 0.25f * std::sin(an.time * 3.1f) * side;
        fl->r = rx(-1.45f * k * fold + kick);
        fr->r = rx(-1.45f * k * fold - kick);
        hl->r = rx(1.25f * k * fold - kick);
        hr->r = rx(1.25f * k * fold + kick);
        hl->t = hr->t = vec3(0, 0.06f * q * k * fold, 0);
        head->r = rx(-0.25f + 0.15f * std::sin(an.time * 1.7f)) * ry(0.2f * std::sin(an.time * 0.6f));
        break;
    }
    case PoseKind::Jump: {
        fl->r = fr->r = rx(1.0f);
        hl->r = hr->r = rx(-0.9f);
        head->r = rx(0.2f);
        break;
    }
    case PoseKind::Spar: {
        // Antlers locked: head low, twisting, legs braced, the hindquarters pushing.
        const float k = an.blend;
        head->r = rx(-1.25f * k + 0.08f * std::sin(an.time * 6.0f)) * rz(0.28f * std::sin(an.time * 2.3f) * k) * ry(0.12f * std::sin(an.time * 3.7f));
        body->r = rx(-0.09f * k);
        body->t.y = -0.05f * q * k;
        fl->r = rx(0.3f * k + 0.12f * std::sin(an.time * 5.0f));
        fr->r = rx(0.12f * k - 0.12f * std::sin(an.time * 5.0f));
        hl->r = rx(-0.35f * k + 0.1f * std::sin(an.time * 4.0f));
        hr->r = rx(-0.15f * k - 0.1f * std::sin(an.time * 4.0f));
        break;
    }
    case PoseKind::Call: // the red stag roars with the neck stretched forward and up, head thrown back
        head->r = q > 1.2f ? rx(-0.35f + 0.05f * std::sin(an.time * 9.0f)) : rx(0.35f);
        break;
    default: head->r = rx(-0.05f) * ry(0.25f * std::sin(an.time * 0.4f)); break;
    }
    if (neck && an.pose != PoseKind::Forage) {
        // Everything but grazing turns neck and head as one, as before the neck had its own part.
        neck->r = head->r;
        head->r = quat(1, 0, 0, 0);
    }
}

void poseBird(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p) {
    auto at = [&](const char* n) -> PartPose* {
        const int i = m.find(n);
        return i >= 0 ? &p[i] : nullptr;
    };
    PartPose *body = at("body"), *head = at("head"), *wl = at("wing_l"), *wr = at("wing_r"), *tail = at("tail"), *legs = at("legs");
    // Folded wings lie along the body, slightly drooped.
    const quat foldR = ry(-1.45f) * rz(-0.12f), foldL = ry(1.45f) * rz(0.12f);
    wr->r = foldR;
    wl->r = foldL;
    tail->r = rx(0.15f);
    switch (an.pose) {
    case PoseKind::Fly: {
        const float flap = 1.05f * std::sin(an.phase);
        wr->r = rz(flap);
        wl->r = rz(-flap);
        legs->r = rx(-1.3f);
        tail->r = rx(-0.05f);
        body->r = rx(std::clamp(an.bodyPitch, -0.6f, 0.6f));
        break;
    }
    case PoseKind::Forage: {
        // Peck every ~1.2 s, look around in between.
        const float c = std::fmod(an.time, 1.2f);
        if (c < 0.25f) {
            const float k = std::sin(c / 0.25f * PI);
            head->r = rx(-1.0f * k);
            body->r = rx(-0.35f * k);
        } else head->r = ry(0.5f * std::sin(an.time * 2.1f));
        break;
    }
    case PoseKind::Alert: {
        // Robins bob and flick wings and tail when nervous.
        const float c = std::fmod(an.time, 0.9f);
        const float k = c < 0.2f ? std::sin(c / 0.2f * PI) : 0.0f;
        tail->r = rx(0.15f + 0.7f * k);
        body->r = rx(-0.15f * k);
        body->t.y = -0.004f * k;
        wr->r = foldR * rz(0.25f * k);
        wl->r = foldL * rz(-0.25f * k);
        head->r = ry(std::clamp(an.headYaw, -1.5f, 1.5f));
        break;
    }
    case PoseKind::Call: {
        // Singing: head raised, throat trembling.
        head->r = rx(0.5f + 0.06f * std::sin(an.time * 70.0f)) * ry(0.3f * std::sin(an.time * 0.5f));
        body->r = rx(0.18f);
        break;
    }
    case PoseKind::Rest: {
        // Asleep: fluffed up, head turned back into the feathers.
        body->scale = vec3(1.1f);
        head->r = ry(2.5f) * rx(-0.3f);
        head->t = vec3(0, -0.006f, 0.008f);
        legs->t.y = 0.01f;
        break;
    }
    case PoseKind::Move: {
        body->t.y = 0.0f;
        head->r = rx(0.1f);
        break;
    }
    case PoseKind::Climb: {
        // Clinging upright to a trunk (the root is pitched up): tail as a prop against the bark, bursts of hacking
        // or drumming with the head, looking around in between.
        tail->r = rx(-0.55f);
        legs->r = rx(-0.9f);
        const float c = std::fmod(an.time, 2.6f);
        if (c < 1.1f) head->r = rx(-0.25f - 0.35f * std::abs(std::sin(an.time * 38.0f)));
        else head->r = ry(0.7f * std::sin(an.time * 1.3f)) * rx(0.15f);
        break;
    }
    case PoseKind::Swim: {
        // Paddling: feet kick below the waterline, the head nods a little with every stroke.
        legs->r = rx(0.5f * std::sin(an.phase));
        body->r = rx(0.03f + 0.015f * std::sin(an.phase * 0.5f)) * rz(0.02f * std::sin(an.time * 1.1f));
        head->r = rx(0.05f * std::sin(an.phase)) * ry(0.3f * std::sin(an.time * 0.5f));
        break;
    }
    case PoseKind::Dabble: {
        // Dabbling: in turns only the head goes under, or the duck upends with the tail in the air.
        const float c = std::fmod(an.time, 5.0f);
        const float k = glm::smoothstep(0.3f, 1.0f, c) * (1.0f - glm::smoothstep(3.4f, 4.1f, c));
        const bool upend = static_cast<int>(an.time / 5.0f) % 2 == 0;
        if (upend) {
            body->r = rx(-1.3f * k + 0.06f * k * std::sin(an.time * 7.0f));
            body->t.y = -0.02f * k;
            head->r = rx(-0.45f * k);
            legs->r = rx(-0.6f * k + 0.5f * k * std::sin(an.time * 9.0f)); // feet kicking to stay down
            tail->r = rx(0.15f) * ry(0.25f * k * std::sin(an.time * 8.0f));
        } else {
            head->r = rx(-1.9f * k + 0.08f * k * std::sin(an.time * 14.0f));
            body->r = rx(-0.12f * k);
        }
        break;
    }
    default: head->r = ry(0.6f * std::sin(an.time * 0.9f)); break;
    }
}

void poseHeron(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p, bool stork) {
    auto at = [&](const char* n) -> PartPose& { return p[static_cast<size_t>(m.find(n))]; };
    const bool chick = m.age == Age::Baby;
    PartPose &body = at("body"), &tail = at("tail");
    // Angles against the world for the neck parts and the beak (0 = upright / level, negative = forward / down).
    float lower = -0.75f, upper = 0.42f, bill = -0.05f, look = 0.0f, pitch = 0.0f;
    // Folded wings hug the flanks, trailing edges over the back; the hand lies back over the arm.
    at("wing_r").r = ry(-1.5f) * rz(-0.1f) * rx(-0.95f);
    at("wing_l").r = ry(1.5f) * rz(0.1f) * rx(-0.95f);
    at("hand_r").r = ry(-2.9f);
    at("hand_l").r = ry(2.9f);
    at("hand_r").t = at("hand_l").t = vec3(0, -0.014f, 0.0f); // under the grey arm, only its black edge shows
    float legL = 0, legR = 0, kneeL = 0, kneeR = 0;
    switch (an.pose) {
    case PoseKind::Fly: {
        // Slow deep beats, neck drawn in, legs trailing.
        const float flap = 0.1f + 0.6f * std::sin(an.phase), hand = 0.45f * std::sin(an.phase - 0.9f);
        at("wing_r").r = rz(flap);
        at("wing_l").r = rz(-flap);
        at("hand_r").r = rz(hand);
        at("hand_l").r = rz(-hand);
        at("hand_r").t = at("hand_l").t = vec3(0);
        pitch = std::clamp(an.bodyPitch, -0.5f, 0.5f) - 0.2f;
        lower = -1.25f;
        upper = 1.15f;
        legL = legR = -1.35f;
        kneeL = kneeR = -0.1f;
        break;
    }
    case PoseKind::Move: {
        // Deliberate strides: the lifted leg bends, the foot is drawn up before it swings forward; the head nods.
        auto leg = [&](float ph, float& hip, float& knee) {
            hip = 0.42f * std::sin(ph);
            const float lift = std::max(0.0f, std::cos(ph)); // swinging forward
            hip += 0.35f * lift;
            knee = -1.1f * lift;
        };
        leg(an.phase, legL, kneeL);
        leg(an.phase + PI, legR, kneeR);
        lower = -0.65f + 0.1f * std::sin(an.phase * 2.0f);
        upper = 0.3f - 0.1f * std::sin(an.phase * 2.0f);
        break;
    }
    case PoseKind::Forage: // lurking, bent forward over the water, only the head follows something down there
        pitch = -0.12f;
        lower = -1.0f;
        upper = -0.35f;
        bill = -0.45f;
        look = 0.12f * std::sin(an.time * 0.35f);
        break;
    case PoseKind::Jump: { // stab: draw back a little, shoot down, come up again (0.5 s)
        const float back = glm::smoothstep(0.0f, 0.07f, an.time) * (1.0f - glm::smoothstep(0.07f, 0.15f, an.time));
        const float out = glm::smoothstep(0.08f, 0.17f, an.time) * (1.0f - glm::smoothstep(0.27f, 0.5f, an.time));
        pitch = -0.12f - 0.55f * out;
        lower = -1.0f + 0.3f * back - 1.1f * out;
        upper = -0.35f + 0.7f * back - 2.0f * out;
        bill = -0.45f - 0.9f * out;
        break;
    }
    case PoseKind::Alert: // neck stretched, tall as a post
        lower = -0.12f;
        upper = -0.02f;
        bill = 0.05f;
        look = std::clamp(an.headYaw, -1.3f, 1.3f);
        break;
    case PoseKind::Call:
        lower = -0.4f;
        upper = -0.3f;
        bill = 0.35f + 0.12f * std::sin(an.time * 18.0f);
        break;
    case PoseKind::Rest: // hunched, head between the shoulders, one leg drawn up into the feathers
        lower = -1.15f;
        upper = 1.25f;
        bill = -0.3f;
        legR = 1.2f;
        kneeR = -2.5f;
        break;
    default: look = 0.7f * std::sin(an.time * 0.4f); break;
    }
    if (stork && an.pose != PoseKind::Fly) { // folded wings: white coverts on top, the black flight feathers below along the flanks
        at("wing_r").r = ry(-1.5f) * rz(-0.15f) * rx(0.35f);
        at("wing_l").r = ry(1.5f) * rz(0.15f) * rx(0.35f);
    }
    if (stork) {
        switch (an.pose) {
        case PoseKind::Fly: // neck stretched straight forward, bill a little down, legs trailing beyond the tail
            lower = -1.45f;
            upper = -1.5f;
            bill = -0.2f;
            break;
        case PoseKind::Forage: // striding over the meadow, looking down for frogs, mice and grasshoppers
            pitch = -0.08f;
            lower = -0.95f;
            upper = -0.55f;
            bill = -1.0f + 0.15f * std::sin(an.time * 0.8f);
            look = 0.25f * std::sin(an.time * 0.5f);
            break;
        case PoseKind::Call: { // clattering: head thrown back onto the back, bill up, rattling, then forward again
            const float c = std::fmod(an.time, 5.0f);
            const float k = glm::smoothstep(0.0f, 0.5f, c) * (1.0f - glm::smoothstep(3.6f, 4.4f, c));
            lower = glm::mix(-0.3f, 0.35f, k);
            upper = glm::mix(-0.2f, 1.6f, k);
            bill = glm::mix(0.2f, 2.4f, k) + 0.07f * k * std::sin(an.time * 55.0f);
            tail.r = rx(0.25f + 0.3f * k);
            break;
        }
        case PoseKind::Rest: // asleep standing, bill tucked down into the breast feathers
            lower = -0.5f;
            upper = 0.6f;
            bill = -1.35f;
            break;
        default: break;
        }
    }
    if (chick) { // sits in the nest, stretches up begging
        legL = legR = 1.25f;
        kneeL = kneeR = -2.4f;
        if (an.pose == PoseKind::Move || an.pose == PoseKind::Fly || an.pose == PoseKind::Forage || an.pose == PoseKind::Jump) lower = -0.55f, upper = 0.3f, bill = 0.0f, pitch = 0.0f;
        if (an.pose == PoseKind::Fly) { // flaps, but stays
            legL = legR = 1.25f;
        }
    }
    body.r = rx(pitch);
    if (!(stork && an.pose == PoseKind::Call)) tail.r = rx(0.25f);
    at("neck").r = rx(lower - pitch);
    at("neck2").r = rx(upper - lower);
    at("head").r = rx(bill - upper) * ry(look);
    at("leg_l").r = rx(legL - pitch);
    at("leg_r").r = rx(legR - pitch);
    at("shank_l").r = rx(kneeL);
    at("shank_r").r = rx(kneeR);
}

void poseFrog(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p) {
    auto at = [&](const char* n) -> PartPose* {
        const int i = m.find(n);
        return i >= 0 ? &p[i] : nullptr;
    };
    PartPose *body = at("body"), *sacs = at("sacs"), *hl = at("leg_hl"), *hr = at("leg_hr"), *fl = at("leg_fl"), *fr = at("leg_fr");
    body->r = rx(0.12f); // sitting: front raised
    if (sacs) sacs->scale = vec3(0.05f);
    switch (an.pose) {
    case PoseKind::Jump: {
        // Airborne: hind legs stretched back, front legs forward.
        body->r = rx(std::clamp(an.bodyPitch, -0.5f, 0.5f));
        // Stretched: the folded leg turned down and back, lengthened along its axis.
        hl->r = rx(-0.6f) * ry(0.25f);
        hr->r = rx(-0.6f) * ry(-0.25f);
        hl->scale = hr->scale = vec3(1.0f, 1.0f, 1.7f);
        fl->r = fr->r = rx(0.9f);
        break;
    }
    case PoseKind::Swim: {
        body->r = rx(-0.05f);
        const float kick = 0.5f + 0.5f * std::sin(an.phase);
        hl->r = rx(-0.6f * kick) * ry(0.3f * kick);
        hr->r = rx(-0.6f * kick) * ry(-0.3f * kick);
        hl->scale = hr->scale = vec3(1.0f, 1.0f, 1.0f + 0.7f * kick);
        fl->r = fr->r = rx(-0.6f);
        break;
    }
    case PoseKind::Call: {
        // Croaking: vocal sacs inflate in bursts, throat pumps.
        const float c = std::fmod(an.time, 0.55f);
        const float k = c < 0.4f ? std::sin(c / 0.4f * PI) : 0.0f;
        if (sacs) sacs->scale = vec3(0.35f + 0.75f * k);
        body->scale = vec3(1.0f + 0.04f * k);
        break;
    }
    case PoseKind::Forage: {
        // Lunging at an insect now and then.
        const float c = std::fmod(an.time, 2.6f);
        if (c < 0.18f) body->r = rx(0.12f - 0.4f * std::sin(c / 0.18f * PI));
        break;
    }
    case PoseKind::Rest: body->t.y = -0.004f; break;
    default: break;
    }
}

void poseSquirrel(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p) {
    auto at = [&](const char* n) -> PartPose* {
        const int i = m.find(n);
        return i >= 0 ? &p[i] : nullptr;
    };
    PartPose *body = at("body"), *head = at("head"), *tail = at("tail"), *fl = at("leg_fl"), *fr = at("leg_fr"), *hl = at("leg_hl"),
             *hr = at("leg_hr");
    const float ph = an.phase;
    auto sitUp = [&](float k) {
        // Sitting upright on the haunches: body tilted up around the hips, front paws raised.
        body->r = rx(0.95f * k);
        body->t = vec3(0, 0.035f * k, 0.03f * k);
        hl->r = hr->r = rx(-0.95f * k);
        fl->r = fr->r = rx(0.4f * k);
        head->r = rx(-0.55f * k);
        tail->r = rx(-0.75f * k);
    };
    switch (an.pose) {
    case PoseKind::Move:
    case PoseKind::Climb: {
        // Bounding gait: front pair, then hind pair; spine flexes; the tail streams out behind.
        const float amp = 0.55f + 0.35f * an.gaitAmount;
        fl->r = rx(amp * wave(ph, 0.0f));
        fr->r = rx(amp * wave(ph, 0.06f));
        hl->r = rx(amp * wave(ph, 0.5f));
        hr->r = rx(amp * wave(ph, 0.56f));
        body->r = rx(0.15f * std::sin(ph));
        body->t.y = 0.012f * std::max(0.0f, std::sin(ph + 0.4f * PI));
        tail->r = rx(-0.6f - 0.5f * an.gaitAmount + 0.15f * std::sin(ph));
        if (an.pose == PoseKind::Climb) tail->r = rx(-1.3f + 0.1f * std::sin(ph));
        break;
    }
    case PoseKind::Forage: {
        // Sitting up and nibbling, dropping down to search now and then.
        const float c = std::fmod(an.time, 5.0f);
        sitUp(c < 3.6f ? 1.0f : 0.0f);
        if (c < 3.6f) head->r = rx(-0.55f + 0.12f * std::sin(an.time * 11.0f));
        else head->r = rx(-0.6f);
        break;
    }
    case PoseKind::Alert:
    case PoseKind::Call: {
        sitUp(0.8f);
        head->r = ry(std::clamp(an.headYaw, -1.2f, 1.2f)) * rx(-0.4f);
        tail->r = rx(-0.6f + 0.45f * std::sin(an.time * 13.0f)); // flicking the tail
        break;
    }
    case PoseKind::Rest: {
        // Curled up with the tail over the back.
        body->r = rx(-0.15f);
        body->t.y = -0.02f;
        head->r = rx(-0.7f) * ry(0.5f);
        tail->r = rx(0.55f);
        fl->r = fr->r = rx(-1.2f);
        hl->r = hr->r = rx(1.1f);
        break;
    }
    default: sitUp(0.35f); break;
    }
}

void poseOtter(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p) {
    auto at = [&](const char* n) -> PartPose& { return p[static_cast<size_t>(m.find(n))]; };
    PartPose &body = at("body"), &hips = at("hips"), &head = at("head"), &tail = at("tail"), &tail2 = at("tail2"), &fl = at("leg_fl"), &fr = at("leg_fr"),
             &hl = at("leg_hl"), &hr = at("leg_hr"), &fish = at("fish");
    const float h = m.parts[0].offset.y * m.voxel, ph = an.phase;
    fish.scale = vec3(0.0f);
    tail.r = rx(0.25f);
    tail2.r = rx(-0.1f);
    // Sitting up on the haunches with the front paws free.
    auto sitUp = [&](float k) {
        body.r = rx(1.05f * k);
        body.t = vec3(0, 0.9f * h * k, 0.2f * h * k);
        hips.r = rx(-0.35f * k);
        hl.r = hr.r = rx(-0.7f * k);
        fl.r = fr.r = rx(0.35f * k);
        tail.r = rx(-0.55f * k);
        head.r = rx(-0.95f * k);
    };
    switch (an.pose) {
    case PoseKind::Move: {
        // Walk with a rolling back, at speed the bounding gallop of martens: arch and stretch.
        const float g = an.gaitAmount, arch = std::sin(ph);
        fl.r = rx(glm::mix(0.6f * wave(ph, 0.0f), 0.9f * arch, g));
        fr.r = rx(glm::mix(0.6f * wave(ph, 0.5f), 0.9f * std::sin(ph + 0.3f), g));
        hl.r = rx(glm::mix(0.6f * wave(ph, 0.55f), -0.9f * arch, g));
        hr.r = rx(glm::mix(0.6f * wave(ph, 0.05f), -0.9f * std::sin(ph + 0.3f), g));
        const float bend = 0.12f + 0.3f * g * (0.5f - 0.5f * arch);
        body.r = rx(-bend) * ry(0.07f * (1.0f - g) * std::sin(ph));
        hips.r = rx(2.0f * bend) * ry(-0.14f * (1.0f - g) * std::sin(ph));
        body.t.y = 0.1f * h + 0.35f * h * g * (0.5f + 0.5f * arch);
        head.r = rx(bend);
        tail.r = rx(0.15f - 0.3f * g) * ry(0.12f * std::sin(ph));
        break;
    }
    case PoseKind::Forage: { // eating: upright (on the bank or treading water), the fish in the paws at the mouth
        sitUp(0.75f);
        head.r = rx(-0.75f + 0.07f * std::sin(an.time * 15.0f)) * rz(0.2f * std::sin(an.time * 1.3f));
        fl.r = rx(1.5f) * rz(0.25f);
        fr.r = rx(1.5f) * rz(-0.25f);
        fish.scale = vec3(1.0f);
        fish.r = rz(0.15f * std::sin(an.time * 2.0f));
        break;
    }
    case PoseKind::Alert: // stands up like a post
        sitUp(1.0f);
        head.r = rx(-1.0f) * ry(std::clamp(an.headYaw, -1.2f, 1.2f));
        break;
    case PoseKind::Call: head.r = rx(0.4f); break;
    case PoseKind::Rest: // curled up
        body.t.y = -0.35f * h;
        body.r = ry(0.55f);
        hips.r = ry(-1.1f);
        tail.r = ry(-1.0f);
        tail2.r = ry(-0.9f);
        head.r = ry(0.8f) * rx(-0.25f);
        fl.r = fr.r = rx(1.2f);
        hl.r = hr.r = rx(1.1f);
        break;
    case PoseKind::Swim: // low in the water, body and tail in a slow wave
        body.r = rx(0.08f) * ry(0.07f * std::sin(ph));
        hips.r = rx(0.03f) * ry(-0.14f * std::sin(ph));
        tail.r = ry(0.25f * std::sin(ph - 0.8f));
        tail2.r = ry(0.35f * std::sin(ph - 1.6f));
        fl.r = fr.r = rx(-1.2f);
        hl.r = rx(-0.9f + 0.45f * std::sin(ph));
        hr.r = rx(-0.9f - 0.45f * std::sin(ph));
        head.r = rx(0.1f) * ry(-0.07f * std::sin(ph));
        break;
    case PoseKind::Wallow: // sliding on the belly, legs back
        body.t.y = -0.42f * h;
        body.r = rx(0.05f);
        fl.r = fr.r = rx(-1.45f);
        hl.r = hr.r = rx(-1.45f);
        tail.r = rx(0.0f) * ry(0.12f * std::sin(an.time * 9.0f));
        tail2.r = rx(0.0f);
        head.r = rx(0.15f);
        break;
    default: head.r = ry(0.7f * std::sin(an.time * 0.8f)); break;
    }
}

void poseBeaver(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p) {
    auto at = [&](const char* n) -> PartPose* {
        const int i = m.find(n);
        return i >= 0 ? &p[i] : nullptr;
    };
    PartPose *body = at("body"), *head = at("head"), *tail = at("tail"), *fl = at("leg_fl"), *fr = at("leg_fr"), *hl = at("leg_hl"), *hr = at("leg_hr");
    if (!body || !head || !tail || !fl || !fr || !hl || !hr) return; // lodge, stump
    const float h = m.parts[0].offset.y * m.voxel, ph = an.phase;
    tail->r = rx(0.2f); // drags on the ground
    switch (an.pose) {
    case PoseKind::Move: {
        const float amp = 0.5f + 0.25f * an.gaitAmount;
        fl->r = rx(amp * wave(ph, 0.0f));
        hr->r = rx(amp * wave(ph, 0.05f));
        fr->r = rx(amp * wave(ph, 0.5f));
        hl->r = rx(amp * wave(ph, 0.55f));
        body->r = rz(0.06f * std::sin(ph)); // waddles
        body->t.y = 0.05f * h * std::abs(std::sin(ph));
        tail->r = rx(0.2f) * ry(0.12f * std::sin(ph));
        break;
    }
    case PoseKind::Forage: // on the haunches at the trunk, tail as a prop, head gnawing sideways in bursts
        body->r = rx(0.8f);
        body->t = vec3(0, 0.45f * h, 0.3f * h);
        hl->r = hr->r = rx(-0.8f);
        hl->t = hr->t = vec3(0, -0.12f * h, 0.0f);
        fl->r = fr->r = rx(0.55f);
        tail->r = rx(-0.75f);
        head->r = rx(-0.75f + (std::fmod(an.time, 3.2f) < 2.3f ? 0.09f * std::sin(an.time * 26.0f) : 0.25f)) * rz(0.45f * std::sin(an.time * 0.6f));
        break;
    case PoseKind::Alert:
        body->r = rx(0.25f);
        head->r = rx(-0.05f) * ry(std::clamp(an.headYaw, -1.0f, 1.0f));
        hl->r = hr->r = fl->r = fr->r = rx(-0.25f);
        fl->t = fr->t = vec3(0, -0.1f * h, 0);
        break;
    case PoseKind::Rest:
        body->t.y = -0.25f * h;
        fl->r = fr->r = rx(1.2f);
        hl->r = hr->r = rx(1.0f);
        head->r = rx(-0.35f) * ry(0.5f);
        tail->r = rx(-0.05f);
        break;
    case PoseKind::Call: head->r = rx(0.35f); break;
    case PoseKind::Swim: // low and level, front paws folded, hind feet kicking, tail steering
        body->r = rx(0.06f);
        fl->r = fr->r = rx(-1.1f);
        hl->r = rx(-0.9f + 0.5f * std::sin(ph));
        hr->r = rx(-0.9f - 0.5f * std::sin(ph));
        head->r = rx(0.12f);
        head->t.y = 0.1f * h;
        tail->r = rx(-0.05f) * ry(0.25f * std::sin(ph * 0.5f));
        break;
    case PoseKind::Jump: { // slap (0.6 s): the tail goes up, smacks flat, the body rolls under
        const float up = glm::smoothstep(0.0f, 0.2f, an.time) * (1.0f - glm::smoothstep(0.24f, 0.3f, an.time));
        const float under = glm::smoothstep(0.32f, 0.6f, an.time);
        tail->r = rx(-1.3f * up + 0.05f);
        body->r = rx(-0.1f * up - 0.7f * under);
        body->t.y = -1.3f * h * under;
        fl->r = fr->r = rx(-1.1f);
        hl->r = hr->r = rx(-0.9f);
        break;
    }
    default: head->r = ry(0.5f * std::sin(an.time * 0.7f)); break;
    }
}

void poseFish(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p) {
    // Tail beats around y, faster and wider when swimming fast; the body swings a little against it.
    const int tail = m.find("tail"), body = m.find("body"), flatTail = m.find("tail_flat");
    const float amp = 0.25f + 0.35f * std::clamp(an.speed / 0.6f, 0.0f, 1.0f);
    if (const int mid = m.find("mid"); mid >= 0) { // moray (D-C61): a wave runs down the three parts
        const float w = 0.6f * amp;
        if (body >= 0) p[static_cast<size_t>(body)].r = ry(0.25f * w * std::sin(an.phase)) * rx(an.bodyPitch);
        p[static_cast<size_t>(mid)].r = ry(0.5f * w * std::sin(an.phase - 1.3f));
        if (tail >= 0) p[static_cast<size_t>(tail)].r = ry(0.8f * w * std::sin(an.phase - 2.6f));
        return;
    }
    if (const int spines = m.find("spines"); spines >= 0) { // porcupinefish (D-C61): blown up to a spiny ball while in danger
        const bool up = an.pose == PoseKind::Alert;
        if (body >= 0) p[static_cast<size_t>(body)].scale = vec3(up ? 1.5f : 1.0f);
        p[static_cast<size_t>(spines)].scale = vec3(up ? 1.2f : 0.9f);
    }
    if (tail >= 0) p[static_cast<size_t>(tail)].r = ry(amp * std::sin(an.phase));
    if (flatTail >= 0) { // flatfish (D-C48): the body ripples up and down, lying flat
        p[static_cast<size_t>(flatTail)].r = rx(0.8f * amp * std::sin(an.phase));
        if (body >= 0) p[static_cast<size_t>(body)].r = rx(an.bodyPitch - 0.08f * amp * std::sin(an.phase));
        return;
    }
    if (body >= 0) p[static_cast<size_t>(body)].r = ry(-0.12f * amp * std::sin(an.phase)) * rx(an.bodyPitch);
}

void poseBat(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p) {
    // Wing beats around z; resting: folded down.
    const float beat = an.pose == PoseKind::Rest ? 1.3f : 0.9f * std::sin(an.phase);
    if (const int l = m.find("wing_l"); l >= 0) p[static_cast<size_t>(l)].r = rz(-beat);
    if (const int r = m.find("wing_r"); r >= 0) p[static_cast<size_t>(r)].r = rz(beat);
    if (const int b = m.find("body"); b >= 0) p[static_cast<size_t>(b)].r = rx(an.bodyPitch);
}

void poseBee(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p) {
    // Flying: a blur of fast beats up and down; sitting on a flower: wings lie back over the abdomen.
    const bool sits = an.speed < 0.04f;
    const float beat = sits ? 0.0f : 0.7f * std::sin(an.phase);
    const float fold = sits ? 0.55f : 0.0f;
    if (const int l = m.find("wing_l"); l >= 0) p[static_cast<size_t>(l)].r = rz(-beat) * ry(fold);
    if (const int r = m.find("wing_r"); r >= 0) p[static_cast<size_t>(r)].r = rz(beat) * ry(-fold);
    if (const int b = m.find("body"); b >= 0) p[static_cast<size_t>(b)].r = rx(an.bodyPitch);
}

void poseAnt(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p) {
    // Walking: each side's three legs swing as one, the sides against each other; antennae feel ahead, the gaster bobs.
    // Alarm (Alert): gaster bent forward under the body (spraying formic acid), head up. gaitAmount > 0.5: carrying.
    const bool walks = an.speed > 0.004f, alarm = an.pose == PoseKind::Alert;
    const float sw = walks ? 0.35f * std::sin(an.phase) : 0.0f, lift = walks ? 0.12f * std::cos(an.phase) : 0.0f;
    if (const int l = m.find("legs_l"); l >= 0) p[static_cast<size_t>(l)].r = ry(sw) * rz(-lift);
    if (const int r = m.find("legs_r"); r >= 0) p[static_cast<size_t>(r)].r = ry(sw) * rz(-lift);
    if (const int h = m.find("head"); h >= 0) p[static_cast<size_t>(h)].r = rx(alarm ? 0.35f : 0.0f) * ry(0.18f * std::sin(an.phase * 0.31f + an.time));
    if (const int g = m.find("gaster"); g >= 0) p[static_cast<size_t>(g)].r = rx(alarm ? -0.9f : 0.06f * std::sin(an.phase * 0.5f));
    if (const int c = m.find("load"); c >= 0) p[static_cast<size_t>(c)].scale = vec3(an.gaitAmount > 0.5f ? 1.0f : 0.0f);
    if (const int b = m.find("body"); b >= 0) p[static_cast<size_t>(b)].r = rx(an.bodyPitch);
}

void poseButterfly(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p) {
    // Flying: slow, wide beats. Sitting: wings slowly open (basking) and close upright over the back.
    float up;
    if (an.speed < 0.04f) up = 1.45f * (0.5f + 0.5f * std::sin(an.phase * 0.03f));
    else up = 0.35f + 1.0f * std::sin(an.phase);
    if (const int l = m.find("wing_l"); l >= 0) p[static_cast<size_t>(l)].r = rz(-up);
    if (const int r = m.find("wing_r"); r >= 0) p[static_cast<size_t>(r)].r = rz(up);
    if (const int b = m.find("body"); b >= 0) p[static_cast<size_t>(b)].r = rx(an.bodyPitch) * (m.find("wing_l") < 0 ? ry(0.08f * std::sin(an.phase)) : quat(1, 0, 0, 0));
}

void poseCetacean(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p) {
    // A wave runs down the trunk chain to the tail: up and down for whales (flukes), sideways for sharks (upright caudal fin).
    // Flippers steer; the blow grows from the blowhole while surfacing (an.time 0..1).
    const bool sideways = m.find("caudal") >= 0;
    const float amp = 0.2f + 0.25f * std::clamp(an.speed / 3.0f, 0.0f, 1.0f);
    auto bend = [&](float a) { return sideways ? ry(a) : rx(a); };
    const char* chain[] = {"rear", "rear2", "rear3", sideways ? "caudal" : "flukes"};
    float k = 0.22f;
    for (int i = 0; i < 4; ++i) {
        const int part = m.find(chain[i]);
        if (part < 0) continue;
        const bool tail = i == 3;
        p[static_cast<size_t>(part)].r = bend((tail ? 0.6f : k) * amp * std::sin(an.phase - 0.6f * static_cast<float>(i + 1)));
        k += 0.08f;
    }
    if (const int c = m.find("body"); c >= 0) p[static_cast<size_t>(c)].r = rx(an.bodyPitch) * bend(-0.06f * amp * std::sin(an.phase));
    for (const char* n : {"flipper_l", "flipper_r"})
        if (const int f = m.find(n); f >= 0) p[static_cast<size_t>(f)].r = rx(sideways ? 0.0f : 0.1f * std::sin(an.phase * 0.5f));
    if (const int w = m.find("blow"); w >= 0) p[static_cast<size_t>(w)].scale = vec3(std::clamp(an.time, 0.0f, 1.0f));
}

void poseOctopus(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p) {
    // Arms ripple in turn (walking on the floor, a slow sway when still); the mantle breathes.
    const char* arms[] = {"arms_fl", "arms_fr", "arms_bl", "arms_br"};
    const float amp = 0.12f + 0.25f * std::clamp(an.speed / 0.4f, 0.0f, 1.0f);
    for (int i = 0; i < 4; ++i)
        if (const int a = m.find(arms[i]); a >= 0)
            p[static_cast<size_t>(a)].r = ry(amp * std::sin(an.phase + 1.6f * static_cast<float>(i))) * rx(0.15f * amp * std::cos(an.phase + static_cast<float>(i)));
    if (const int b = m.find("body"); b >= 0) p[static_cast<size_t>(b)].scale = vec3(1.0f + 0.04f * std::sin(an.phase * 0.5f));
}

void poseSquid(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p) {
    // Arms and tentacles trail and wave with a delay; the body pitches with the swimming direction.
    const float w = 0.12f + 0.1f * std::clamp(an.speed, 0.0f, 1.0f);
    if (const int b = m.find("body"); b >= 0) p[static_cast<size_t>(b)].r = rx(an.bodyPitch);
    if (const int a = m.find("arms"); a >= 0) p[static_cast<size_t>(a)].r = rx(w * std::sin(an.phase));
    const char* t[] = {"tent_l", "tent_l2", "tent_r", "tent_r2"};
    for (int i = 0; i < 4; ++i)
        if (const int k = m.find(t[i]); k >= 0)
            p[static_cast<size_t>(k)].r = ry(w * 1.5f * std::sin(an.phase - 0.9f * static_cast<float>(i % 2 + 1) + (i < 2 ? 0.0f : 1.3f))) *
                                          rx(w * std::cos(an.phase * 0.7f - 0.8f * static_cast<float>(i % 2)));
}

void poseSerpent(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p) {
    // A sideways wave down the body; while surfacing (an.time) vertical humps rise out of the water.
    const char* segs[] = {"s1", "s2", "s3", "s4", "s5", "s6", "tail"};
    const float side = 0.16f + 0.1f * std::clamp(an.speed / 3.0f, 0.0f, 1.0f), hump = 0.35f * std::clamp(an.time, 0.0f, 1.0f);
    for (int i = 0; i < 7; ++i)
        if (const int k = m.find(segs[i]); k >= 0)
            p[static_cast<size_t>(k)].r = ry(side * std::sin(an.phase - 0.9f * static_cast<float>(i + 1))) *
                                          rx(hump * std::sin(an.phase * 0.35f - 1.4f * static_cast<float>(i + 1)));
    if (const int b = m.find("body"); b >= 0) p[static_cast<size_t>(b)].r = rx(an.bodyPitch) * ry(-0.5f * side * std::sin(an.phase));
}

void poseManta(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p) {
    // Slow deep wing beats (the tips go far up and down), the tail trails.
    const float beat = 0.5f * std::sin(an.phase);
    if (const int l = m.find("wing_l"); l >= 0) p[static_cast<size_t>(l)].r = rz(-beat);
    if (const int r = m.find("wing_r"); r >= 0) p[static_cast<size_t>(r)].r = rz(beat);
    if (const int b = m.find("body"); b >= 0) p[static_cast<size_t>(b)].r = rx(an.bodyPitch * 0.6f);
    if (const int t = m.find("tail"); t >= 0) p[static_cast<size_t>(t)].r = ry(0.15f * std::sin(an.phase - 1.0f));
}

void poseTurtle(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p) {
    // The front flippers row up and down like slow wings (and twist), the rear ones steer; the head nods a little.
    const float beat = 0.55f * std::sin(an.phase), twist = 0.3f * std::cos(an.phase);
    if (const int l = m.find("flipper_fl"); l >= 0) p[static_cast<size_t>(l)].r = rz(-beat) * rx(twist);
    if (const int r = m.find("flipper_fr"); r >= 0) p[static_cast<size_t>(r)].r = rz(beat) * rx(twist);
    if (const int l = m.find("flipper_rl"); l >= 0) p[static_cast<size_t>(l)].r = ry(0.2f * std::sin(an.phase * 0.5f));
    if (const int r = m.find("flipper_rr"); r >= 0) p[static_cast<size_t>(r)].r = ry(-0.2f * std::sin(an.phase * 0.5f));
    if (const int b = m.find("body"); b >= 0) p[static_cast<size_t>(b)].r = rx(an.bodyPitch * 0.7f);
}

void poseCrab(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p) {
    // Walking: the legs of each side swing and lift against the other side; the claws open and close now and then and
    // are raised when alarmed.
    const bool walks = an.speed > 0.01f, alarm = an.pose == PoseKind::Alert;
    const float sw = walks ? 0.3f * std::sin(an.phase) : 0.0f, lift = walks ? 0.15f * std::cos(an.phase) : 0.0f;
    if (const int l = m.find("legs_l"); l >= 0) p[static_cast<size_t>(l)].r = ry(sw) * rz(-lift);
    if (const int r = m.find("legs_r"); r >= 0) p[static_cast<size_t>(r)].r = ry(-sw) * rz(lift);
    const float pinch = alarm ? 0.45f : 0.12f * std::sin(an.time * 1.3f);
    if (const int l = m.find("claw_l"); l >= 0) p[static_cast<size_t>(l)].r = rx(-pinch) * ry(0.1f * std::sin(an.time * 0.9f));
    if (const int r = m.find("claw_r"); r >= 0) p[static_cast<size_t>(r)].r = rx(-pinch) * ry(-0.1f * std::sin(an.time * 0.9f + 1.0f));
    if (an.pose == PoseKind::Call) // fiddler crab (D-C56): the big claw raised and lowered again and again
        if (const int r = m.find("claw_r"); r >= 0) p[static_cast<size_t>(r)].r = rz(0.9f * std::abs(std::sin(an.time * 2.6f)));
    if (const int b = m.find("body"); b >= 0) p[static_cast<size_t>(b)].r = rx(an.bodyPitch * 0.3f);
}

void poseJelly(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p) {
    // The bell pulses (flatter and wider, then taller and narrower); the tentacles sway after it. Always upright.
    const float k = std::sin(an.phase);
    if (const int b = m.find("bell"); b >= 0) p[static_cast<size_t>(b)].scale = vec3(1.0f + 0.07f * k, 1.0f - 0.1f * k, 1.0f + 0.07f * k);
    if (const int t = m.find("tent"); t >= 0) p[static_cast<size_t>(t)].r = rx(0.08f * std::sin(an.phase - 1.2f)) * rz(0.06f * std::cos(an.phase * 0.7f));
}

void poseSeal(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p) {
    auto at = [&](const char* n) -> PartPose* { const int i = m.find(n); return i >= 0 ? &p[static_cast<size_t>(i)] : nullptr; };
    PartPose *body = at("body"), *hips = at("hips"), *hind = at("hind"), *head = at("head"), *fl = at("flipper_l"), *fr = at("flipper_r");
    if (!body || !hips || !hind || !head || !fl || !fr) return;
    const float ph = an.phase;
    switch (an.pose) {
    case PoseKind::Swim: // the hind flippers sweep side to side, fore flippers tucked, head up at the surface
        hips->r = ry(0.18f * std::sin(ph));
        hind->r = ry(0.45f * std::sin(ph - 1.0f));
        fl->r = fr->r = rx(0.6f);
        head->r = rx(0.25f);
        body->r = rx(an.bodyPitch);
        break;
    case PoseKind::Move: { // galumphing on land: the body humps, the fore flippers prop it up
        const float k = std::sin(ph);
        body->t = vec3(0, 0.04f * std::max(k, 0.0f), 0);
        body->r = rx(0.12f * k);
        hips->r = rx(-0.3f * k);
        hind->r = rx(0.25f * k);
        fl->r = fr->r = rx(0.5f * std::cos(ph));
        head->r = rx(0.2f - 0.12f * k);
        break;
    }
    case PoseKind::Rest: { // the "banana": head and hind flippers raised, now and then the head down
        const bool headDown = std::fmod(an.time, 20.0f) > 13.0f;
        head->r = rx(headDown ? -0.15f : 0.45f);
        hips->r = rx(-0.12f);
        hind->r = rx(-0.35f);
        fl->r = fr->r = rx(-0.2f);
        break;
    }
    case PoseKind::Alert:
        head->r = rx(0.75f);
        body->r = rx(0.2f);
        hips->r = rx(-0.15f);
        break;
    default:
        head->r = rx(0.25f);
        break;
    }
}

void poseCuttle(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p) {
    // The fin skirts ripple (a small roll out of phase on both sides), the arms sway, the body follows the slope.
    if (const int l = m.find("fin_l"); l >= 0) p[static_cast<size_t>(l)].r = rz(-0.12f * std::sin(an.phase));
    if (const int r = m.find("fin_r"); r >= 0) p[static_cast<size_t>(r)].r = rz(0.12f * std::sin(an.phase + 1.5f));
    if (const int a = m.find("arms"); a >= 0) p[static_cast<size_t>(a)].r = rx(0.08f * std::sin(an.phase * 0.5f));
    if (const int b = m.find("body"); b >= 0) p[static_cast<size_t>(b)].r = rx(an.bodyPitch * 0.5f);
}

void poseFirefly(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p) {
    // The light swells and fades slowly (phase), never quite out.
    if (const int l = m.find("lamp"); l >= 0) p[static_cast<size_t>(l)].scale = vec3(0.55f + 0.45f * (0.5f + 0.5f * std::sin(an.phase)));
}

void poseHedgehog(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p) {
    auto at = [&](const char* n) -> PartPose& { return p[static_cast<size_t>(m.find(n))]; };
    PartPose &body = at("body"), &head = at("head"), &ball = at("ball");
    const float ph = an.phase, h = m.parts[0].offset.y * m.voxel;
    if (an.pose == PoseKind::Curl) { // only the ball, breathing a little
        body.scale = vec3(0.0f);
        ball.scale = vec3(1.0f + 0.015f * std::sin(an.time * 2.5f));
        return;
    }
    ball.scale = vec3(0.0f);
    switch (an.pose) {
    case PoseKind::Move:
        at("leg_fl").r = rx(0.6f * wave(ph, 0.0f));
        at("leg_hr").r = rx(0.6f * wave(ph, 0.05f));
        at("leg_fr").r = rx(0.6f * wave(ph, 0.5f));
        at("leg_hl").r = rx(0.6f * wave(ph, 0.55f));
        body.r = rz(0.05f * std::sin(ph));
        head.r = rx(-0.1f + 0.06f * std::sin(ph * 2.0f));
        break;
    case PoseKind::Forage: // snuffling along the ground
        head.r = rx(-0.4f + 0.12f * std::sin(an.time * 11.0f)) * ry(0.4f * std::sin(an.time * 1.6f));
        body.r = rx(-0.06f);
        break;
    case PoseKind::Rest:
        body.t.y = -0.35f * h;
        head.r = rx(-0.5f);
        for (const char* n : {"leg_fl", "leg_fr", "leg_hl", "leg_hr"}) at(n).t.y = 0.3f * h;
        break;
    case PoseKind::Call: head.r = rx(0.3f); break;
    default: head.r = rx(0.15f) * ry(0.5f * std::sin(an.time * 0.9f)); break;
    }
}

void poseMouse(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p, bool upright) {
    auto at = [&](const char* n) -> PartPose* {
        const int i = m.find(n);
        return i >= 0 ? &p[i] : nullptr;
    };
    PartPose *body = at("body"), *head = at("head"), *tail = at("tail"), *fl = at("leg_fl"), *fr = at("leg_fr"), *hl = at("leg_hl"),
             *hr = at("leg_hr");
    if (!body || !head || !tail || !fl || !fr || !hl || !hr) return;
    const float h = m.parts[0].offset.y * m.voxel; // body height (m)
    const float ph = an.phase;
    auto sitUp = [&](float k) {
        // On the haunches, front paws to the mouth.
        body->r = rx(0.85f * k);
        body->t = vec3(0, 0.5f * h * k, 0.4f * h * k);
        hl->r = hr->r = rx(-0.85f * k);
        fl->r = fr->r = rx(0.9f * k);
        head->r = rx(-0.5f * k);
        tail->r = rx(-0.6f * k);
    };
    switch (an.pose) {
    case PoseKind::Move:
    case PoseKind::Jump: {
        // Scurrying: quick alternating legs, low body, tail stretched out.
        const float amp = 0.7f;
        fl->r = rx(amp * wave(ph, 0.0f));
        hr->r = rx(amp * wave(ph, 0.1f));
        fr->r = rx(amp * wave(ph, 0.5f));
        hl->r = rx(amp * wave(ph, 0.6f));
        body->t.y = -0.1f * h + 0.08f * h * std::abs(std::sin(ph));
        head->r = rx(0.15f);
        tail->r = rx(-0.15f + 0.08f * std::sin(ph * 0.5f));
        break;
    }
    case PoseKind::Forage: {
        // Sniffing along the ground, sitting up now and then to nibble.
        const float c = std::fmod(an.time, 4.5f);
        if (c > 3.0f) {
            sitUp(1.0f);
            head->r = rx(-0.5f + 0.15f * std::sin(an.time * 18.0f));
        } else {
            head->r = rx(0.35f + 0.12f * std::sin(an.time * 9.0f)) * ry(0.3f * std::sin(an.time * 1.7f));
            body->t.y = -0.12f * h;
        }
        break;
    }
    case PoseKind::Alert:
    case PoseKind::Call: {
        if (upright) {
            // Marmot on guard (D-C43): fully upright on the hind feet, tipped back around the rump, front paws hanging
            // at the chest, head level and turning, tail flat on the ground behind.
            const float a = 1.38f;
            const quat r = rx(a);
            const vec3 pivot(0.0f, -0.85f * h, 0.9f * h); // rump on the ground, body space
            body->r = r;
            body->t = pivot - r * pivot + vec3(0.0f, 0.3f * h, 0.0f);
            hl->r = hr->r = rx(-a) * rx(0.25f);
            fl->r = fr->r = rx(-a + 0.35f);
            head->r = ry(std::clamp(an.headYaw, -1.0f, 1.0f)) * rx(-a + 0.05f);
            tail->r = rx(-a + 0.3f);
            break;
        }
        sitUp(0.7f);
        head->r = ry(std::clamp(an.headYaw, -1.0f, 1.0f)) * rx(-0.45f);
        break;
    }
    case PoseKind::Rest: {
        // Rolled into a ball, tail around the body.
        body->t.y = -0.25f * h;
        head->r = rx(0.8f);
        tail->r = ry(1.5f) * rx(-0.2f); // curled along the side, flat on the ground
        fl->r = fr->r = rx(-1.0f);
        hl->r = hr->r = rx(0.9f);
        break;
    }
    default: break;
    }
}

void poseHare(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p) {
    auto at = [&](const char* n) -> PartPose* {
        const int i = m.find(n);
        return i >= 0 ? &p[i] : nullptr;
    };
    PartPose *body = at("body"), *head = at("head"), *ears = at("ears"), *fl = at("leg_fl"), *fr = at("leg_fr"), *hl = at("leg_hl"),
             *hr = at("leg_hr");
    if (!body || !head || !ears || !fl || !fr || !hl || !hr) return;
    const float h = m.parts[0].offset.y * m.voxel; // body height (m)
    const float ph = an.phase;
    switch (an.pose) {
    case PoseKind::Move:
    case PoseKind::Jump: {
        // Bounding: front pair, then the long hind legs reach past them; the back flexes, ears stream back at speed.
        const float g = an.gaitAmount;
        const float amp = 0.45f + 0.6f * g;
        fl->r = rx(amp * wave(ph, 0.0f));
        fr->r = rx(amp * wave(ph, 0.07f));
        hl->r = rx(amp * 1.1f * wave(ph, 0.5f));
        hr->r = rx(amp * 1.1f * wave(ph, 0.57f));
        body->r = rx(0.18f * std::sin(ph + 0.5f * PI) * (0.4f + g));
        body->t.y = 0.25f * h * std::max(0.0f, std::sin(ph + 0.3f * PI)) * (0.3f + g);
        ears->r = rx(0.25f + 0.9f * g);
        head->r = rx(0.1f * g);
        break;
    }
    case PoseKind::Forage: {
        // Nibbling with the head low, ears up, now and then raising the head to listen.
        const float c = std::fmod(an.time, 6.0f);
        head->r = c < 4.8f ? rx(-0.55f + 0.04f * std::sin(an.time * 9.0f)) : rx(0.1f);
        body->r = rx(-0.08f);
        ears->r = rx(0.15f * std::sin(an.time * 0.9f));
        break;
    }
    case PoseKind::Alert:
    case PoseKind::Call: {
        // Up on the hind legs, ears high, turned towards the danger.
        body->r = rx(0.55f);
        body->t = vec3(0, 0.3f * h, 0.15f * h);
        hl->r = hr->r = rx(-0.55f);
        fl->r = fr->r = rx(-0.2f);
        head->r = ry(std::clamp(an.headYaw, -1.2f, 1.2f)) * rx(-0.45f);
        ears->r = rx(-0.1f);
        break;
    }
    case PoseKind::Rest: {
        // Pressed flat in the form: body on the ground, legs tucked, ears laid back along the back.
        const float k = an.blend;
        body->t.y = -0.45f * h * k;
        body->r = rx(-0.05f * k);
        fl->r = fr->r = rx(-1.3f * k);
        hl->r = hr->r = rx(1.1f * k);
        head->r = rx(0.15f * k);
        head->t = vec3(0, -0.15f * h * k, 0);
        ears->r = rx(1.35f * k);
        break;
    }
    default:
        // Sitting: haunches low, front legs straight, back sloping.
        body->r = rx(0.18f);
        hl->r = hr->r = rx(-0.2f);
        head->r = rx(-0.1f) * ry(0.25f * std::sin(an.time * 0.4f));
        break;
    }
}

} // namespace

// Mole (D-C40): waddling on the turned-out hands above ground; digging means shoving soil up and out with the hands in
// turn while the snout feels about (the body is pitched up by the creature system, the rest of it stays in the hill).
void poseMole(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p) {
    auto at = [&](const char* n) -> PartPose* {
        const int i = m.find(n);
        return i >= 0 ? &p[i] : nullptr;
    };
    PartPose *body = at("body"), *head = at("head"), *tail = at("tail"), *fl = at("leg_fl"), *fr = at("leg_fr"), *hl = at("leg_hl"), *hr = at("leg_hr");
    if (!body || !head || !tail || !fl || !fr || !hl || !hr) return;
    const float h = m.parts[0].offset.y * m.voxel, ph = an.phase, t = an.time;
    switch (an.pose) {
    case PoseKind::Move:
    case PoseKind::Jump: {
        // Hands swing out and back like oars, the body rolls a little, the snout sweeps from side to side.
        fl->r = rz(-0.35f * std::max(0.0f, wave(ph, 0.0f))) * rx(0.6f * wave(ph, 0.0f));
        fr->r = rz(0.35f * std::max(0.0f, wave(ph, 0.5f))) * rx(0.6f * wave(ph, 0.5f));
        hl->r = rx(0.7f * wave(ph, 0.55f));
        hr->r = rx(0.7f * wave(ph, 0.05f));
        body->r = rz(0.08f * std::sin(ph));
        body->t.y = -0.12f * h;
        head->r = ry(0.25f * std::sin(t * 3.1f)) * rx(-0.12f);
        tail->r = rx(0.2f);
        break;
    }
    case PoseKind::Dig: {
        // Shoving: one hand pushes up and out while the other comes back, in quick bouts; the head lifts the soil.
        const float bout = std::sin(t * 8.5f), k = 0.5f + 0.5f * std::sin(t * 1.3f);
        fl->r = rz(-0.6f - 0.5f * bout * k) * rx(-0.7f + 0.4f * bout);
        fr->r = rz(0.6f - 0.5f * bout * k) * rx(-0.7f - 0.4f * bout);
        head->r = rx(0.35f + 0.2f * std::sin(t * 4.0f)) * ry(0.35f * std::sin(t * 2.3f));
        break;
    }
    case PoseKind::Alert:
    case PoseKind::Call:
        head->r = ry(std::clamp(an.headYaw, -0.8f, 0.8f)) * rx(0.3f + 0.08f * std::sin(t * 9.0f)); // snout up, sniffing
        fl->r = rz(-0.3f);
        fr->r = rz(0.3f);
        break;
    case PoseKind::Rest:
        body->t.y = -0.15f * h;
        head->r = rx(-0.6f); // snout tucked under
        fl->r = rz(-0.3f);
        fr->r = rz(0.3f);
        break;
    case PoseKind::Forage:
        head->r = rx(-0.35f + 0.1f * std::sin(t * 7.0f)) * ry(0.4f * std::sin(t * 1.9f));
        fl->r = rz(-0.25f) * rx(0.3f * std::sin(t * 5.0f));
        fr->r = rz(0.25f) * rx(-0.3f * std::sin(t * 5.0f));
        break;
    default: head->r = ry(0.3f * std::sin(t * 1.1f)); break;
    }
}

// Capybara (D-C59): a heavy walker that grazes, lies down in the grass and swims with only the top of the head out.
void poseCapybara(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p) {
    auto at = [&](const char* n) -> PartPose* {
        const int i = m.find(n);
        return i >= 0 ? &p[i] : nullptr;
    };
    PartPose *body = at("body"), *head = at("head"), *fl = at("leg_fl"), *fr = at("leg_fr"), *hl = at("leg_hl"), *hr = at("leg_hr");
    if (!body || !head || !fl || !fr || !hl || !hr) return;
    const float h = m.parts[0].offset.y * m.voxel, ph = an.phase;
    switch (an.pose) {
    case PoseKind::Move: {
        const float amp = 0.35f + 0.3f * an.gaitAmount;
        fl->r = rx(amp * wave(ph, 0.0f));
        hr->r = rx(amp * wave(ph, 0.05f));
        fr->r = rx(amp * wave(ph, 0.5f));
        hl->r = rx(amp * wave(ph, 0.55f));
        body->t.y = 0.03f * h * std::abs(std::sin(ph));
        body->r = rz(0.03f * std::sin(ph));
        head->r = rx(-0.1f + 0.05f * std::sin(ph * 2.0f));
        break;
    }
    case PoseKind::Forage: // grazing: the head low in the grass, plucking in short jerks, a step now and then
        head->r = rx(-0.85f + (std::fmod(an.time, 2.6f) < 1.9f ? 0.05f * std::sin(an.time * 14.0f) : 0.18f)) * ry(0.2f * std::sin(an.time * 0.4f));
        body->r = rx(-0.05f);
        fl->r = rx(0.08f);
        break;
    case PoseKind::Alert: // head high, ears forward
        head->r = rx(0.25f) * ry(std::clamp(an.headYaw, -1.0f, 1.0f));
        break;
    case PoseKind::Rest: // lying on the belly, legs folded under, the chin on the ground
        body->t.y = -0.62f * h;
        fl->r = fr->r = rx(-1.45f);
        fl->t = fr->t = vec3(0, 0.1f * h, 0);
        hl->r = hr->r = rx(1.25f);
        hl->t = hr->t = vec3(0, 0.15f * h, 0);
        head->r = rx(-0.2f) * ry(0.15f);
        head->t.y = -0.08f * h;
        break;
    case PoseKind::Call: head->r = rx(0.3f); break; // a bark: the head up
    case PoseKind::Swim: // low in the water, nose up, the legs paddling
        body->r = rx(0.05f);
        head->r = rx(0.32f);
        fl->r = rx(0.6f * std::sin(ph));
        fr->r = rx(-0.6f * std::sin(ph));
        hl->r = rx(-0.3f - 0.6f * std::sin(ph));
        hr->r = rx(-0.3f + 0.6f * std::sin(ph));
        break;
    default: head->r = ry(0.35f * std::sin(an.time * 0.5f)) * rx(-0.1f); break;
    }
}

// Slider (D-C59): crawls slowly ashore, swims with all four webbed feet, basks with legs stretched out and the head
// raised, pulls the head in when alarmed.
void poseSlider(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p) {
    auto at = [&](const char* n) -> PartPose* {
        const int i = m.find(n);
        return i >= 0 ? &p[i] : nullptr;
    };
    PartPose *body = at("body"), *head = at("head"), *tail = at("tail"), *fl = at("leg_fl"), *fr = at("leg_fr"), *hl = at("leg_hl"), *hr = at("leg_hr");
    if (!body || !head || !tail || !fl || !fr || !hl || !hr) return;
    const float h = m.parts[0].offset.y * m.voxel, ph = an.phase;
    const float neck = 2.2f * h; // how far the head slides back into the shell
    switch (an.pose) {
    case PoseKind::Move: { // diagonal pairs, slow, the shell rocking
        const float amp = 0.45f;
        fl->r = rx(amp * wave(ph, 0.0f)) * rz(-0.15f);
        hr->r = rx(amp * wave(ph, 0.0f)) * rz(0.15f);
        fr->r = rx(amp * wave(ph, 0.5f)) * rz(0.15f);
        hl->r = rx(amp * wave(ph, 0.5f)) * rz(-0.15f);
        body->r = rz(0.04f * std::sin(ph));
        head->r = ry(0.15f * std::sin(ph * 0.5f));
        break;
    }
    case PoseKind::Swim: { // all four feet stroke, the front ones wider; the head stretched forward
        const float st = std::sin(ph);
        fl->r = rx(0.9f * st) * rz(-0.5f);
        fr->r = rx(-0.9f * st) * rz(0.5f);
        hl->r = rx(-0.6f - 0.5f * st) * rz(-0.4f);
        hr->r = rx(-0.6f + 0.5f * st) * rz(0.4f);
        head->r = rx(0.1f);
        head->t.z = -0.3f * h;
        body->r = rx(an.bodyPitch * 0.5f);
        break;
    }
    case PoseKind::Rest: // basking: flat on the bank, hind legs stretched back, neck out, head up to the sun
        body->t.y = -0.75f * h;
        hl->r = rx(-1.3f) * rz(-0.5f);
        hr->r = rx(-1.3f) * rz(0.5f);
        fl->r = rz(-0.95f);
        fr->r = rz(0.95f);
        head->r = rx(0.35f);
        head->t.z = -0.4f * h;
        break;
    case PoseKind::Alert: // head and legs pulled in
        head->t.z = neck;
        fl->r = hl->r = rz(-0.8f); // legs drawn up to the sides, the shell sinks onto the ground
        fr->r = hr->r = rz(0.8f);
        body->t.y = -0.35f * h;
        tail->r = ry(0.8f);
        break;
    case PoseKind::Forage: // snapping at plants and snails: the head darts down
        head->r = rx(-0.45f + 0.2f * std::max(0.0f, std::sin(an.time * 3.0f)));
        head->t.z = -0.3f * h;
        break;
    default: head->r = ry(0.3f * std::sin(an.time * 0.35f)); break;
    }
}

// Hippo (D-C60): walks heavily on its pillars, grazes with the muzzle on the ground, lies down, yawns with the jaw wide open.
void poseHippo(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p) {
    auto at = [&](const char* n) -> PartPose* {
        const int i = m.find(n);
        return i >= 0 ? &p[i] : nullptr;
    };
    PartPose *body = at("body"), *head = at("head"), *jaw = at("jaw"), *tail = at("tail"), *fl = at("leg_fl"), *fr = at("leg_fr"), *hl = at("leg_hl"), *hr = at("leg_hr");
    if (!body || !head || !jaw || !tail || !fl || !fr || !hl || !hr) return;
    const float h = m.parts[0].offset.y * m.voxel, ph = an.phase;
    tail->r = ry(0.3f * std::sin(an.time * 2.2f)); // flicks
    switch (an.pose) {
    case PoseKind::Move: {
        const float amp = 0.3f + 0.2f * an.gaitAmount;
        fl->r = rx(amp * wave(ph, 0.0f));
        hr->r = rx(amp * wave(ph, 0.05f));
        fr->r = rx(amp * wave(ph, 0.5f));
        hl->r = rx(amp * wave(ph, 0.55f));
        body->r = rz(0.035f * std::sin(ph));
        body->t.y = 0.015f * h * std::abs(std::sin(ph));
        head->r = rx(-0.08f + 0.04f * std::sin(ph * 2.0f));
        break;
    }
    case PoseKind::Forage: // cropping grass with the wide lips
        head->r = rx(-0.6f) * ry(0.15f * std::sin(an.time * 0.5f));
        jaw->r = rx(-0.08f * std::max(0.0f, std::sin(an.time * 5.0f)));
        break;
    case PoseKind::Alert: head->r = rx(0.15f) * ry(std::clamp(an.headYaw, -0.8f, 0.8f)); break;
    case PoseKind::Rest: // lying on the belly, legs folded, the chin resting
        body->t.y = -0.45f * h;
        fl->r = fr->r = rx(-1.2f);
        fl->t = fr->t = vec3(0, 0.2f * h, 0);
        hl->r = hr->r = rx(1.1f);
        hl->t = hr->t = vec3(0, 0.2f * h, 0);
        head->r = rx(-0.15f);
        head->t.y = -0.08f * h;
        break;
    case PoseKind::Call: { // the yawn: head up, jaw dropped wide, held, closed again
        const float t = std::fmod(an.time + 1.5f, 4.5f); // starts wide open, closes, opens again
        const float open = glm::smoothstep(0.0f, 0.8f, t) * (1.0f - glm::smoothstep(3.0f, 3.8f, t));
        head->r = rx(0.45f * open);
        jaw->r = rx(-1.15f * open);
        break;
    }
    case PoseKind::Swim: // walking on the bottom or floating, legs slow, head raised to keep the nostrils out
        head->r = rx(0.2f);
        fl->r = rx(0.4f * std::sin(ph));
        hr->r = rx(0.4f * std::sin(ph));
        fr->r = rx(-0.4f * std::sin(ph));
        hl->r = rx(-0.4f * std::sin(ph));
        break;
    default: head->r = ry(0.25f * std::sin(an.time * 0.3f)); break;
    }
}

// Crocodile (D-C60): high walk with the body off the ground and the tail swinging, swims with the legs laid back and
// the tail waving, basks flat with the jaws agape, hisses with the jaws open.
void poseCrocodile(const CreatureModel& m, const AnimState& an, std::vector<PartPose>& p) {
    auto at = [&](const char* n) -> PartPose* {
        const int i = m.find(n);
        return i >= 0 ? &p[i] : nullptr;
    };
    PartPose *body = at("body"), *head = at("head"), *jaw = at("jaw"), *tail = at("tail"), *tail2 = at("tail2"), *fl = at("leg_fl"), *fr = at("leg_fr"),
             *hl = at("leg_hl"), *hr = at("leg_hr");
    if (!body || !head || !jaw || !tail || !tail2 || !fl || !fr || !hl || !hr) return;
    const float h = m.parts[0].offset.y * m.voxel, ph = an.phase;
    switch (an.pose) {
    case PoseKind::Move: {
        const float amp = 0.45f + 0.2f * an.gaitAmount;
        fl->r = ry(-amp * wave(ph, 0.0f));
        hr->r = ry(amp * wave(ph, 0.0f));
        fr->r = ry(-amp * wave(ph, 0.5f));
        hl->r = ry(amp * wave(ph, 0.5f));
        body->r = ry(0.08f * std::sin(ph));
        tail->r = ry(-0.18f * std::sin(ph));
        tail2->r = ry(-0.25f * std::sin(ph - 0.8f));
        break;
    }
    case PoseKind::Swim: { // legs folded back along the body, the tail drives
        fl->r = rx(-1.2f) * rz(-0.3f);
        fr->r = rx(-1.2f) * rz(0.3f);
        hl->r = rx(-1.3f) * rz(-0.4f);
        hr->r = rx(-1.3f) * rz(0.4f);
        const float sw = std::min(1.0f, an.speed * 1.5f + 0.15f);
        tail->r = ry(0.3f * sw * std::sin(ph));
        tail2->r = ry(0.5f * sw * std::sin(ph - 1.2f));
        body->r = ry(-0.06f * sw * std::sin(ph)) * rx(an.bodyPitch * 0.5f);
        break;
    }
    case PoseKind::Rest: // basking flat on the bank, legs splayed, jaws open to cool
        body->t.y = -0.7f * h;
        fl->r = rz(-0.9f) * ry(0.5f);
        fr->r = rz(0.9f) * ry(-0.5f);
        hl->r = rz(-0.8f) * ry(-0.6f);
        hr->r = rz(0.8f) * ry(0.6f);
        head->r = rx(0.12f);
        jaw->r = rx(-0.5f * glm::smoothstep(0.0f, 2.0f, an.time + 1.0f)); // gaping to cool
        tail->r = ry(0.15f);
        tail2->r = ry(0.25f);
        break;
    case PoseKind::Alert: // raised, head up, tail tensed
        head->r = rx(0.1f) * ry(std::clamp(an.headYaw, -0.6f, 0.6f));
        tail->r = ry(0.1f * std::sin(an.time * 3.0f));
        break;
    case PoseKind::Call: // hiss / bellow: head up, jaws open
        head->r = rx(0.35f);
        jaw->r = rx(-0.45f);
        break;
    case PoseKind::Forage:
        head->r = rx(-0.15f);
        jaw->r = rx(-0.3f * std::max(0.0f, std::sin(an.time * 4.0f)));
        break;
    default:
        tail2->r = ry(0.2f * std::sin(an.time * 0.4f));
        break;
    }
}

void computePose(const SpeciesDef& sp, const CreatureModel& m, const AnimState& an, std::vector<mat4>& out) {
    std::vector<PartPose> p(m.parts.size());
    if (!m.prop.empty()) {} // lodge, stump, remains: no animal, no pose
    else if (sp.body == "deer" || sp.body == "red_deer" || sp.body == "boar" || sp.body == "fox" || sp.body == "wolf" || sp.body == "lynx" || sp.body == "badger" || sp.body == "chamois") poseDeer(m, an, p);
    else if (sp.body == "bird" || sp.body == "owl" || sp.body == "jay" || sp.body == "woodpecker" || sp.body == "buzzard" || sp.body == "kestrel" || sp.body == "gannet" || sp.body == "duck" || sp.body == "crow" || sp.body == "cuckoo" || sp.body == "lark") {
        poseBird(m, an, p);
        if (const int c = m.find("crest"); c >= 0 && (an.pose == PoseKind::Call || an.pose == PoseKind::Alert)) p[c].r = rx(0.6f); // crest raised
        if (sp.body == "owl" && an.pose != PoseKind::Fly) {
            // Upright owls: folded wings and tail point down along the back.
            for (const char* n : {"wing_l", "wing_r"})
                if (const int i = m.find(n); i >= 0) p[i].r = rx(1.05f) * p[i].r;
            if (const int t = m.find("tail"); t >= 0) p[t].r = rx(-0.9f) * p[t].r;
        }
    }
    else if (sp.body == "frog" || sp.body == "cricket" || sp.body == "mudskipper") poseFrog(m, an, p);
    else if (sp.body == "heron" || sp.body == "stork") poseHeron(m, an, p, sp.body == "stork");
    else if (sp.body == "squirrel") poseSquirrel(m, an, p);
    else if (sp.body == "otter") poseOtter(m, an, p);
    else if (sp.body == "beaver") poseBeaver(m, an, p);
    else if (sp.body == "capybara") poseCapybara(m, an, p);
    else if (sp.body == "slider") poseSlider(m, an, p);
    else if (sp.body == "hippo") poseHippo(m, an, p);
    else if (sp.body == "crocodile") poseCrocodile(m, an, p);
    else if (sp.body == "hedgehog") poseHedgehog(m, an, p);
    else if (sp.body == "mouse" || sp.body == "marmot") poseMouse(m, an, p, sp.body == "marmot");
    else if (sp.body == "mole") poseMole(m, an, p);
    else if (sp.body == "hare") poseHare(m, an, p);
    else if (sp.body == "fish") poseFish(m, an, p);
    else if (sp.body == "bat") poseBat(m, an, p);
    else if (sp.body == "firefly") poseFirefly(m, an, p);
    else if (sp.body == "bee" || sp.body == "bumblebee") poseBee(m, an, p);
    else if (sp.body == "butterfly") poseButterfly(m, an, p);
    else if (sp.body == "ant") poseAnt(m, an, p);
    else if (sp.body == "cetacean" || sp.body == "shark") poseCetacean(m, an, p);
    else if (sp.body == "octopus") poseOctopus(m, an, p);
    else if (sp.body == "squid") poseSquid(m, an, p);
    else if (sp.body == "serpent") poseSerpent(m, an, p);
    else if (sp.body == "manta") poseManta(m, an, p);
    else if (sp.body == "turtle") poseTurtle(m, an, p);
    else if (sp.body == "crab") poseCrab(m, an, p);
    else if (sp.body == "seal") poseSeal(m, an, p);
    else if (sp.body == "cuttle") poseCuttle(m, an, p);
    else if (sp.body == "jelly") poseJelly(m, an, p);
    out.resize(m.parts.size());
    const float toVox = 1.0f / m.voxel;
    for (size_t i = 0; i < m.parts.size(); ++i) {
        const ModelPart& part = m.parts[i];
        mat4 local = glm::translate(mat4(1.0f), part.offset + p[i].t * toVox) * glm::mat4_cast(p[i].r) *
                     glm::scale(mat4(1.0f), p[i].scale);
        if (part.parent < 0) {
            // Root: whole-body pitch (climbing) around the pivot.
            if (sp.body == "squirrel" || sp.body == "deer" || sp.body == "red_deer" || sp.body == "boar" || sp.body == "fox" || sp.body == "wolf" || sp.body == "lynx" || sp.body == "badger" || sp.body == "hare" || sp.body == "mole" || sp.body == "chamois" ||
                (an.pose == PoseKind::Climb && sp.locomotor == Locomotor::Bird))
                local = local * glm::mat4_cast(rx(an.bodyPitch));
            out[i] = local;
        } else {
            out[i] = out[part.parent] * local;
        }
    }
}

VoxelModel composePose(const CreatureModel& m, const std::vector<mat4>& parts) {
    vec3 lo(1e9f), hi(-1e9f);
    std::vector<mat4> inv(parts.size());
    std::vector<bool> use(parts.size(), false);
    for (size_t i = 0; i < parts.size(); ++i) {
        const VoxelModel& vm = m.parts[i].model;
        if (vm.empty() || std::abs(glm::determinant(parts[i])) < 1e-6f) continue;
        use[i] = true;
        inv[i] = glm::inverse(parts[i]);
        for (int c = 0; c < 8; ++c) {
            const vec3 corner = vec3((c & 1) ? vm.size().x : 0, (c & 2) ? vm.size().y : 0, (c & 4) ? vm.size().z : 0) - vec3(vm.anchor());
            const vec3 q = vec3(parts[i] * vec4(corner, 1.0f));
            lo = glm::min(lo, q);
            hi = glm::max(hi, q);
        }
    }
    if (lo.x > hi.x) return {};
    const ivec3 o = ivec3(glm::floor(lo)) - 1;
    const ivec3 size = ivec3(glm::ceil(hi)) + 1 - o;
    std::vector<MaterialId> dense(static_cast<size_t>(size.x) * size.y * size.z, AIR);
    for (size_t i = 0; i < parts.size(); ++i) {
        if (!use[i]) continue;
        const VoxelModel& vm = m.parts[i].model;
        // Only the output voxels inside this part's transformed box.
        vec3 plo(1e9f), phi(-1e9f);
        for (int c = 0; c < 8; ++c) {
            const vec3 corner = vec3((c & 1) ? vm.size().x : 0, (c & 2) ? vm.size().y : 0, (c & 4) ? vm.size().z : 0) - vec3(vm.anchor());
            const vec3 q = vec3(parts[i] * vec4(corner, 1.0f));
            plo = glm::min(plo, q);
            phi = glm::max(phi, q);
        }
        const ivec3 a = glm::max(ivec3(glm::floor(plo)) - o, ivec3(0)), b = glm::min(ivec3(glm::ceil(phi)) - o, size - 1);
        for (int z = a.z; z <= b.z; ++z)
            for (int y = a.y; y <= b.y; ++y)
                for (int x = a.x; x <= b.x; ++x) {
                    const vec3 c = vec3(o + ivec3(x, y, z)) + 0.5f;
                    const vec3 l = vec3(inv[i] * vec4(c, 1.0f)) + vec3(vm.anchor());
                    const ivec3 v = ivec3(glm::floor(l));
                    const MaterialId id = vm.get(v.x, v.y, v.z);
                    if (id != AIR) dense[x + static_cast<size_t>(y) * size.x + static_cast<size_t>(z) * size.x * size.y] = id;
                }
    }
    return VoxelModel(size, -o, dense);
}

} // namespace game::creatures
