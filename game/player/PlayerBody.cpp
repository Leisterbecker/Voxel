#include "PlayerBody.hpp"

#include <format>

#include "render/VoxelInstances.hpp"
#include "world/Materials.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace game::player {

namespace {

constexpr float PI = 3.14159265f;

// Palette indices (fixed; colors from player.json).
enum : u16 { SKIN = 1, HAIR, SHIRT, SHIRT_DARK, TROUSERS, BELT, BOOTS, EYES, HANDS, PALETTE_SIZE }; // HANDS: skin, gloves (D-P10)

vec3 hexToLinear(const std::string& hex) {
    if (hex.size() != 7 || hex[0] != '#') throw std::runtime_error("player.json: Farbe '" + hex + "' ist kein #rrggbb");
    auto ch = [&](int i) {
        const float c = static_cast<float>(std::stoi(hex.substr(1 + 2 * i, 2), nullptr, 16)) / 255.0f;
        return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
    };
    return {ch(0), ch(1), ch(2)};
}

// Signed distance to a box with rounded edges (half extents h, radius r), centered at the origin.
float roundBox(vec3 p, vec3 h, float r) {
    const vec3 q = glm::abs(p) - (h - vec3(r));
    return glm::length(glm::max(q, vec3(0.0f))) + std::min(std::max({q.x, q.y, q.z}), 0.0f) - r;
}
// Vertical capsule from y = 0 down to y = -len with radius r.
float capsuleDown(vec3 p, float len, float r) {
    const float y = std::clamp(p.y, -len, 0.0f);
    return glm::length(p - vec3(0.0f, y, 0.0f)) - r;
}

// Rasterizes color(p) (p = voxel center in meters relative to the pivot, 0 = empty) over [lo, hi] meters.
template <class F> VoxelModel rasterize(float voxel, vec3 lo, vec3 hi, F&& color) {
    const ivec3 l = ivec3(glm::floor(lo / voxel)), h = ivec3(glm::ceil(hi / voxel));
    const ivec3 size = h - l;
    std::vector<MaterialId> dense(static_cast<size_t>(size.x) * size.y * size.z, AIR);
    for (int z = 0; z < size.z; ++z)
        for (int y = 0; y < size.y; ++y)
            for (int x = 0; x < size.x; ++x) {
                const vec3 p = (vec3(l + ivec3(x, y, z)) + 0.5f) * voxel;
                dense[x + static_cast<size_t>(y) * size.x + static_cast<size_t>(z) * size.x * size.y] = color(p);
            }
    return VoxelModel(size, -l, dense);
}

mat4 rotX(float a) { return glm::rotate(mat4(1.0f), a, vec3(1, 0, 0)); }
mat4 rotY(float a) { return glm::rotate(mat4(1.0f), a, vec3(0, 1, 0)); }
mat4 rotZ(float a) { return glm::rotate(mat4(1.0f), a, vec3(0, 0, 1)); }
mat4 move(vec3 t) { return glm::translate(mat4(1.0f), t); }

float wrapAngle(float a) {
    a = std::fmod(a + PI, 2.0f * PI);
    if (a < 0) a += 2.0f * PI;
    return a - PI;
}

} // namespace

Appearance Appearance::fromJson(const nlohmann::json& j) {
    Appearance a;
    if (j.contains("proportions")) {
        const auto& p = j.at("proportions");
        auto f = [&](const char* k, float& v) { v = p.value(k, v); };
        f("voxel", a.p.voxel);
        f("hipHeight", a.p.hipHeight);
        f("thigh", a.p.thigh);
        f("shin", a.p.shin);
        f("foot", a.p.foot);
        f("eyeForwardDown", a.p.eyeForwardDown);
        f("torso", a.p.torso);
        f("shoulderWidth", a.p.shoulderWidth);
        f("waist", a.p.waist);
        f("depth", a.p.depth);
        f("upperArm", a.p.upperArm);
        f("forearm", a.p.forearm);
        f("hand", a.p.hand);
        f("head", a.p.head);
        f("neck", a.p.neck);
        f("eyeAboveNeck", a.p.eyeAboveNeck);
        f("eyeForward", a.p.eyeForward);
        a.p.hipHeight = a.p.thigh + a.p.shin + a.p.foot; // the legs define the hip height
    }
    const nlohmann::json c = j.value("colors", nlohmann::json::object());
    auto col = [&](const char* k, const char* def) { return hexToLinear(c.value(k, std::string(def))); };
    a.c.skin = col("skin", "#d9a37e");
    a.c.hair = col("hair", "#4a2f1b");
    a.c.shirt = col("tunic", "#5b6e3a");
    a.c.shirtDark = col("tunicTrim", "#3b4726");
    a.c.trousers = col("trousers", "#5a4a3a");
    a.c.belt = col("belt", "#3a2716");
    a.c.boots = col("boots", "#2e2118");
    a.c.eyes = col("eyes", "#2a2420");
    return a;
}

creatures::CreatureModel buildBody(const Appearance& a) {
    const BodyProportions& p = a.p;
    const float v = p.voxel;
    creatures::CreatureModel m;
    m.label = "Spieler";
    m.voxel = v;
    m.palette.colors.resize(PALETTE_SIZE);
    m.palette.variation.assign(PALETTE_SIZE, 0.05f);
    m.palette.variation[0] = 0.0f;
    m.palette.colors[SKIN] = a.c.skin;
    m.palette.colors[HAIR] = a.c.hair;
    m.palette.colors[SHIRT] = a.c.shirt;
    m.palette.colors[SHIRT_DARK] = a.c.shirtDark;
    m.palette.colors[TROUSERS] = a.c.trousers;
    m.palette.colors[BELT] = a.c.belt;
    m.palette.colors[BOOTS] = a.c.boots;
    m.palette.colors[EYES] = a.c.eyes;
    m.palette.colors[HANDS] = a.c.skin;
    m.palette.variation[SKIN] = 0.02f;
    m.palette.variation[EYES] = 0.0f;

    const float hw = p.waist * 0.5f, hd = p.depth * 0.5f;
    const float shoulderHalf = p.shoulderWidth * 0.5f - 0.055f; // torso half width at the shoulders
    const float pelvisTop = 0.12f;
    auto part = [&](const char* name, VoxelModel model, int parent, vec3 offsetM) {
        m.parts.push_back({name, std::move(model), parent, offsetM / v});
    };

    // Pelvis: pivot between the hip joints. Belt at the top.
    part("pelvis",
         rasterize(v, vec3(-hw, -0.09f, -hd), vec3(hw, pelvisTop, hd),
                   [&](vec3 q) -> u16 {
                       if (roundBox(q - vec3(0, 0.015f, 0), vec3(hw, 0.105f, hd * 0.95f), 0.04f) > 0) return 0;
                       return q.y > pelvisTop - 0.045f ? BELT : TROUSERS;
                   }),
         -1, vec3(0, p.hipHeight, 0));
    // Torso: pivot at the waist; tapers from the waist to the shoulders, tunic hem and collar darker.
    part("torso",
         rasterize(v, vec3(-shoulderHalf, -0.06f, -hd - 0.02f), vec3(shoulderHalf, p.torso, hd + 0.01f),
                   [&](vec3 q) -> u16 {
                       const float t = std::clamp(q.y / p.torso, 0.0f, 1.0f);
                       const float halfW = glm::mix(hw + 0.005f, shoulderHalf, glm::smoothstep(0.0f, 0.65f, t));
                       const float halfD = hd * (0.92f + 0.12f * std::sin(t * PI * 0.8f)); // chest
                       const vec3 c(0, (p.torso - 0.06f) * 0.5f, -0.005f);
                       if (roundBox(q - c, vec3(halfW, (p.torso + 0.06f) * 0.5f, halfD), 0.05f) > 0) return 0;
                       if (q.y < 0.0f) return SHIRT_DARK; // hem over the belt
                       if (q.y > p.torso - 0.035f && std::abs(q.x) < 0.07f) return SHIRT_DARK; // collar
                       return SHIRT;
                   }),
         PELVIS, vec3(0, pelvisTop, 0));
    // Head: pivot at the neck joint (top of the torso). Hair on top and at the back, two dark eyes.
    {
        const float hh = p.head * 0.5f, top = p.neck + p.head;
        const vec3 hc(0, p.neck + hh, 0.0f);
        part("head",
             rasterize(v, vec3(-0.11f, -0.01f, -0.13f), vec3(0.11f, top + 0.02f, 0.12f),
                       [&](vec3 q) -> u16 {
                           const bool neck = q.y < p.neck + 0.02f && glm::length(vec2(q.x, q.z)) < 0.05f;
                           const bool skull = roundBox(q - hc, vec3(0.095f, hh, 0.11f), 0.045f) <= 0;
                           const bool hairCap = roundBox(q - hc - vec3(0, 0.012f, 0.008f), vec3(0.103f, hh, 0.115f), 0.05f) <= 0 &&
                                                (q.y > hc.y + hh * 0.35f || q.z > 0.02f) && q.y > p.neck + 0.05f;
                           if (!skull && !hairCap && !neck) return 0;
                           const float eyeY = p.neck + p.eyeAboveNeck;
                           if (skull && q.z < -0.085f && std::abs(q.y - eyeY) < v * 0.75f && std::abs(std::abs(q.x) - 0.04f) < v * 0.75f)
                               return EYES;
                           if (hairCap && (!skull || q.y > hc.y + hh * 0.55f || q.z > 0.05f)) return HAIR;
                           return SKIN;
                       }),
             TORSO, vec3(0, p.torso, 0));
    }
    // Arms: pivot at the shoulder / elbow, hanging down.
    auto upperArm = [&](vec3 q) -> u16 { return capsuleDown(q, p.upperArm, 0.055f) <= 0 ? SHIRT : u16(0); };
    auto forearm = [&](vec3 q) -> u16 {
        if (q.y < -p.forearm + 0.01f) // hand: a flat block, slightly cupped forward
            return roundBox(q - vec3(0, -p.forearm - p.hand * 0.5f + 0.01f, -0.005f), vec3(0.028f, p.hand * 0.5f, 0.045f), 0.015f) <= 0 ? HANDS : u16(0);
        if (capsuleDown(q, p.forearm - 0.02f, 0.046f) > 0) return 0;
        return q.y > -p.forearm * 0.55f ? SHIRT : (q.y > -p.forearm * 0.62f ? SHIRT_DARK : SKIN); // sleeve, cuff, wrist
    };
    const vec3 armLo(-0.06f, -p.upperArm - 0.06f, -0.06f), armHi(0.06f, 0.06f, 0.06f);
    const vec3 foreLo(-0.05f, -p.forearm - p.hand - 0.02f, -0.06f), foreHi(0.05f, 0.05f, 0.05f);
    const float shoulderY = p.torso - 0.06f, shoulderX = shoulderHalf + 0.05f;
    part("upper_arm_l", rasterize(v, armLo, armHi, upperArm), TORSO, vec3(-shoulderX, shoulderY, 0));
    part("forearm_l", rasterize(v, foreLo, foreHi, forearm), UPPER_ARM_L, vec3(0, -p.upperArm, 0));
    part("upper_arm_r", rasterize(v, armLo, armHi, upperArm), TORSO, vec3(shoulderX, shoulderY, 0));
    part("forearm_r", rasterize(v, foreLo, foreHi, forearm), UPPER_ARM_R, vec3(0, -p.upperArm, 0));
    // Legs: pivot at the hip / knee / ankle. The foot is its own part so it stays flat when the knees bend.
    auto thigh = [&](vec3 q) -> u16 { return capsuleDown(q, p.thigh, 0.075f) <= 0 ? TROUSERS : u16(0); };
    auto shin = [&](vec3 q) -> u16 {
        if (capsuleDown(q, p.shin, q.y < -p.shin + 0.17f ? 0.062f : 0.058f) > 0) return 0;
        return q.y < -p.shin + 0.17f ? BOOTS : TROUSERS; // boot shaft
    };
    auto foot = [&](vec3 q) -> u16 {
        return roundBox(q - vec3(0, -p.foot * 0.5f, -0.05f), vec3(0.055f, p.foot * 0.5f + 0.005f, 0.12f), 0.025f) <= 0 ? BOOTS : u16(0);
    };
    const vec3 thighLo(-0.08f, -p.thigh - 0.08f, -0.08f), thighHi(0.08f, 0.08f, 0.08f);
    const vec3 shinLo(-0.07f, -p.shin - 0.07f, -0.07f), shinHi(0.07f, 0.07f, 0.07f);
    const vec3 footLo(-0.06f, -p.foot - 0.01f, -0.18f), footHi(0.06f, 0.01f, 0.08f);
    const float hipX = hw - 0.075f;
    part("thigh_l", rasterize(v, thighLo, thighHi, thigh), PELVIS, vec3(-hipX, 0, 0));
    part("shin_l", rasterize(v, shinLo, shinHi, shin), THIGH_L, vec3(0, -p.thigh, 0));
    part("foot_l", rasterize(v, footLo, footHi, foot), SHIN_L, vec3(0, -p.shin, 0));
    part("thigh_r", rasterize(v, thighLo, thighHi, thigh), PELVIS, vec3(hipX, 0, 0));
    part("shin_r", rasterize(v, shinLo, shinHi, shin), THIGH_R, vec3(0, -p.thigh, 0));
    part("foot_r", rasterize(v, footLo, footHi, foot), SHIN_R, vec3(0, -p.shin, 0));

    m.height = p.hipHeight + pelvisTop + p.torso + p.neck + p.head;
    m.eyeHeight = p.hipHeight + pelvisTop + p.torso + p.eyeAboveNeck;
    m.boundsMin = vec3(-p.shoulderWidth * 0.5f - 0.05f, 0, -0.2f) / v;
    m.boundsMax = vec3(p.shoulderWidth * 0.5f + 0.05f, m.height, 0.15f) / v;
    return m;
}

void poseBody(const creatures::CreatureModel& model, const Appearance& a, const BodyAnim& an, PoseResult& out) {
    const BodyProportions& p = a.p;
    const float legLen = p.thigh + p.shin; // hip to ankle (the foot stays flat)
    const float walk = std::min(an.stride, 1.0f) * (1.0f - an.swim);
    const float run = std::clamp(an.stride - 1.0f, 0.0f, 1.0f) * (1.0f - an.swim);
    const float ground = (1.0f - an.air) * (1.0f - an.swim);
    const float s = std::sin(an.phase), c = std::cos(an.phase);

    // Pelvis height: crouch, gait bounce (lowest when the legs are spread), landing dip.
    const float crouchDrop = an.crouch * 0.48f;
    const float gaitDrop = (0.022f * walk + 0.03f * run) * s * s * ground;
    const float drop = std::clamp((crouchDrop + gaitDrop + an.land) * ground + 0.06f * an.air * (1.0f - an.swim), 0.0f, legLen * 0.7f);
    const float bend = std::acos(1.0f - drop / legLen); // thigh angle that keeps the feet under the hips

    // Leg swing: thigh forward = +x rotation, knee bend = shin backwards (-x).
    const float swingAmp = 0.42f * walk + 0.25f * run;
    float thigh[2], knee[2];
    for (int l = 0; l < 2; ++l) {
        const float side = l == 0 ? 1.0f : -1.0f;
        const float sw = s * side, forward = c * side; // forward > 0: the leg swings forward (lifted)
        const float lift = std::max(forward, 0.0f) * (0.55f * walk + 0.9f * run) + std::max(-sw, 0.0f) * 0.25f * walk;
        thigh[l] = bend + sw * swingAmp + an.air * 0.35f;
        knee[l] = -2.0f * bend - lift - an.air * 0.7f;
    }
    // Feet: flat on the ground (cancel thigh + knee), toes down in the air and in the swing phase.
    float footAngle[2];
    for (int l = 0; l < 2; ++l) {
        const float side = l == 0 ? 1.0f : -1.0f;
        const float toe = -0.35f * an.air - 0.25f * std::max(c * side, 0.0f) * (walk + run);
        footAngle[l] = -(thigh[l] + knee[l]) + toe;
    }
    // Swimming: slow flutter kick.
    const float sp = std::sin(an.swimPhase), cp = std::cos(an.swimPhase);
    thigh[0] = glm::mix(thigh[0], 0.25f + 0.3f * std::sin(an.swimPhase * 2.0f), an.swim);
    thigh[1] = glm::mix(thigh[1], 0.25f - 0.3f * std::sin(an.swimPhase * 2.0f), an.swim);
    knee[0] = glm::mix(knee[0], -0.5f - 0.3f * std::max(0.0f, std::sin(an.swimPhase * 2.0f)), an.swim);
    knee[1] = glm::mix(knee[1], -0.5f - 0.3f * std::max(0.0f, -std::sin(an.swimPhase * 2.0f)), an.swim);
    for (int l = 0; l < 2; ++l) footAngle[l] = glm::mix(footAngle[l], -0.9f, an.swim);

    // Torso: leans forward when crouched or running; hips go back to keep the balance. Twist towards the look.
    const float lookDelta = wrapAngle(an.lookYaw - an.bodyYaw);
    const float twist = std::clamp(lookDelta, -0.9f, 0.9f) * 0.5f;
    const float lean = -(0.42f * an.crouch + 0.14f * run + 0.25f * an.swim);
    out.torsoPitch = lean;

    // Arms: swing opposite to the legs, elbows bend more when running and crouching.
    float armPitch[2], armOut[2], elbow[2];
    for (int l = 0; l < 2; ++l) {
        const float side = l == 0 ? 1.0f : -1.0f;
        armPitch[l] = -s * side * (0.35f * walk + 0.45f * run) + 0.45f * an.crouch - lean * 0.6f;
        armOut[l] = 0.07f + 0.3f * an.air;
        elbow[l] = 0.12f + 0.25f * walk * std::max(0.0f, -s * side) + 1.1f * run + 0.55f * an.crouch;
        // Breaststroke.
        armPitch[l] = glm::mix(armPitch[l], 1.4f + 0.5f * sp, an.swim);
        armOut[l] = glm::mix(armOut[l], 0.35f + 0.45f * cp, an.swim);
        elbow[l] = glm::mix(elbow[l], 0.6f - 0.4f * sp, an.swim);
    }
    // Holding something (D-P2): the arm comes up in front of the body and follows the look, so the item stays in view.
    // Pitches are relative to the torso; `- lean` keeps the arm's direction when the torso leans forward.
    const float aim = an.lookPitch > 0.0f ? std::min(an.lookPitch, 1.0f) : std::max(an.lookPitch, -1.2f) * 0.55f;
    for (int l = 0; l < 2; ++l) {
        const float h = an.hold[l] * (1.0f - an.swim);
        if (h <= 0.0f) continue;
        const float side = l == 0 ? 1.0f : -1.0f;
        const float carryPitch = (l == 1 ? 1.0f : 0.95f) + aim - lean + 0.05f * s * side * (walk + run);
        const float carryElbow = (l == 1 ? 1.25f : 1.35f) + 0.15f * run;
        armPitch[l] = glm::mix(armPitch[l], carryPitch, h);
        armOut[l] = glm::mix(armOut[l], l == 1 ? -0.12f : -0.2f, h);
        elbow[l] = glm::mix(elbow[l], carryElbow, h);
    }
    // Digging / building. Empty hand: the right arm swings forward and down. With a tool: wind up, then strike;
    // the left hand pushes the block forward when building.
    if (an.action > 0.0f) {
        const float t = 1.0f - an.action; // 0 .. 1
        const int arm = std::clamp(an.actionArm, 0, 1);
        const float h = an.hold[arm] * (1.0f - an.swim);
        const float plain = std::sin(PI * t);
        if (arm == 1) {
            const float swing = std::sin(2.0f * PI * t) * (1.0f - t); // up first, then down past the rest pose
            // Wind up out to the side (the arm must not cross the face), strike down past the rest pose.
            // With a tool the wind-up pulls the arm back and out (the head goes up behind the shoulder), the strike swings the
            // whole arm down.
            const float up = std::max(swing, 0.0f), down = std::min(swing, 0.0f);
            armPitch[1] += glm::mix(1.5f * plain, -0.3f * up + 0.8f * down, h);
            armOut[1] += h * 0.35f * up;
            elbow[1] += glm::mix(0.4f * plain, 0.7f * up + 0.35f * down, h);
        } else {
            armPitch[0] += glm::mix(1.2f * plain, 0.45f * plain, h);
            elbow[0] -= glm::mix(0.0f, 0.65f * plain, h);
        }
    }

    // Head: the rest of the look direction after the torso twist; pitch from the look.
    const float headYaw = std::clamp(lookDelta - twist, -1.2f, 1.2f);
    const float headPitch = std::clamp(an.lookPitch, -1.1f, 1.1f) - lean * 0.8f;

    // Hierarchy in meters (part pivot -> body space), converted to model voxels at the end.
    const float v = model.voxel;
    auto offset = [&](int i) { return model.parts[i].offset * v; };
    std::vector<mat4> M(PART_COUNT, mat4(1.0f));
    M[PELVIS] = move(vec3(0, p.hipHeight - drop, 0.12f * an.crouch * ground)) * rotY(-twist * 0.3f) *
                rotX(lean * 0.35f);
    M[TORSO] = M[PELVIS] * move(offset(TORSO)) * rotY(-twist * 0.7f) * rotX(lean * 0.65f);
    M[HEAD] = M[TORSO] * move(offset(HEAD)) * rotY(-headYaw) * rotX(headPitch);
    M[UPPER_ARM_L] = M[TORSO] * move(offset(UPPER_ARM_L)) * rotZ(-armOut[0]) * rotX(armPitch[0]);
    M[FOREARM_L] = M[UPPER_ARM_L] * move(offset(FOREARM_L)) * rotX(elbow[0]);
    M[UPPER_ARM_R] = M[TORSO] * move(offset(UPPER_ARM_R)) * rotZ(armOut[1]) * rotX(armPitch[1]);
    M[FOREARM_R] = M[UPPER_ARM_R] * move(offset(FOREARM_R)) * rotX(elbow[1]);
    M[THIGH_L] = M[PELVIS] * rotX(-lean * 0.35f) * move(offset(THIGH_L)) * rotX(thigh[0]);
    M[SHIN_L] = M[THIGH_L] * move(offset(SHIN_L)) * rotX(knee[0]);
    M[FOOT_L] = M[SHIN_L] * move(offset(FOOT_L)) * rotX(footAngle[0]);
    M[THIGH_R] = M[PELVIS] * rotX(-lean * 0.35f) * move(offset(THIGH_R)) * rotX(thigh[1]);
    M[SHIN_R] = M[THIGH_R] * move(offset(SHIN_R)) * rotX(knee[1]);
    M[FOOT_R] = M[SHIN_R] * move(offset(FOOT_R)) * rotX(footAngle[1]);

    out.neck = vec3(M[TORSO] * vec4(offset(HEAD), 1.0f));
    // Grip: in the middle of the hand, slightly in front of the palm; the item's handle (+y) points along the
    // forearm's -z (up when the forearm is level), its working end (-z) along the forearm.
    const vec3 grip(0.0f, -(p.forearm + p.hand * 0.5f) + 0.01f, -0.01f);
    out.hand[0] = M[FOREARM_L] * move(grip) * rotX(-PI * 0.5f);
    out.hand[1] = M[FOREARM_R] * move(grip) * rotX(-PI * 0.5f);
    out.parts.resize(PART_COUNT);
    for (int i = 0; i < PART_COUNT; ++i) {
        mat4 r = M[i];
        r[3] = vec4(vec3(r[3]) / v, 1.0f);
        out.parts[i] = r;
    }
}

vec3 eyeInBody(const Appearance& a, const BodyAnim& an, const PoseResult& pose) {
    const float turn = wrapAngle(an.lookYaw - an.bodyYaw);
    const glm::quat lookQ = glm::angleAxis(-turn, vec3(0, 1, 0)) * glm::angleAxis(an.lookPitch, vec3(1, 0, 0));
    const float down = std::clamp(-an.lookPitch / 1.5f, 0.0f, 1.0f);
    return pose.neck + lookQ * vec3(0.0f, a.p.eyeAboveNeck, -a.p.eyeForward) +
           glm::angleAxis(-turn * 0.5f, vec3(0, 1, 0)) * vec3(0.0f, 0.0f, -a.p.eyeForwardDown * down * down);
}

PlayerAvatar::PlayerAvatar(Appearance a) : a_(a), model_(buildBody(a_)) { computePose(); }

void PlayerAvatar::addMaterials(MaterialRegistry& materials, const nlohmann::json& playerJson) {
    const creatures::CreatureModel m = buildBody(Appearance::fromJson(playerJson));
    for (size_t i = 1; i < m.palette.colors.size(); ++i) materials.addColorMaterial("vox_default", m.palette.colors[i]);
}

void PlayerAvatar::bindRenderer(MaterialRegistry& materials, const std::function<int(const VoxelModel&)>& registerModel) {
    materials_ = &materials;
    register_ = registerModel;
    partIds_ = bindParts({});
    outfits_[""] = partIds_;
}

std::vector<int> PlayerAvatar::bindParts(const std::vector<std::pair<int, vec3>>& colors) const {
    std::vector<vec3> palette = model_.palette.colors;
    for (const auto& [index, color] : colors)
        if (index > 0 && index < static_cast<int>(palette.size())) palette[index] = color;
    std::vector<MaterialId> map(palette.size(), AIR);
    for (size_t i = 1; i < map.size(); ++i) map[i] = materials_->addColorMaterial("vox_default", palette[i]);
    std::vector<int> ids(model_.parts.size(), -1);
    for (size_t i = 0; i < model_.parts.size(); ++i) {
        const VoxelModel& src = model_.parts[i].model;
        const ivec3 n = src.size();
        std::vector<MaterialId> dense(static_cast<size_t>(n.x) * n.y * n.z, AIR);
        for (int z = 0; z < n.z; ++z)
            for (int y = 0; y < n.y; ++y)
                for (int x = 0; x < n.x; ++x)
                    dense[x + static_cast<size_t>(y) * n.x + static_cast<size_t>(z) * n.x * n.y] = map[src.get(x, y, z)];
        ids[i] = register_(VoxelModel(n, src.anchor(), dense));
    }
    return ids;
}

int PlayerAvatar::colorIndex(const std::string& name) {
    static const std::pair<const char*, int> names[] = {{"skin", SKIN},         {"hair", HAIR},         {"tunic", SHIRT},
                                                        {"tunicTrim", SHIRT_DARK}, {"trousers", TROUSERS}, {"belt", BELT},
                                                        {"boots", BOOTS},       {"hands", HANDS}};
    for (const auto& [n, i] : names)
        if (name == n) return i;
    return -1;
}

void PlayerAvatar::setOutfit(const std::vector<std::pair<int, vec3>>& colors) {
    if (partIds_.empty()) return;
    std::string key;
    for (const auto& [i, c] : colors) key += std::format("{}:{:.4f},{:.4f},{:.4f};", i, c.r, c.g, c.b);
    auto it = outfits_.find(key);
    if (it == outfits_.end()) {
        // Every outfit costs one model per part; past a few dozen the figure keeps its last look.
        if (outfits_.size() >= 24) return;
        it = outfits_.emplace(key, bindParts(colors)).first;
    }
    if (std::find(it->second.begin(), it->second.end(), -1) == it->second.end()) partIds_ = it->second;
}

void PlayerAvatar::setHeld(int hand, int model, float voxel, vec3 holdDeg) {
    Held& h = held_[std::clamp(hand, 0, 1)];
    h.model = model;
    h.voxel = voxel;
    h.rot = glm::quat(glm::radians(holdDeg)); // pitch (x), yaw (y), roll (z)
}

void PlayerAvatar::appendInstances(dvec3 feet, float voxelSize, bool showHead, std::vector<VoxelInstance>& out) const {
    if (partIds_.empty()) return;
    const glm::quat yawQ = glm::angleAxis(-anim_.bodyYaw, vec3(0, 1, 0));
    const float toWorld = model_.voxel / voxelSize; // level-0 voxels per model voxel
    for (size_t i = 0; i < pose_.parts.size(); ++i) {
        if (partIds_[i] < 0 || (!showHead && i == HEAD)) continue;
        const mat4& m = pose_.parts[i];
        const glm::quat r = glm::quat_cast(glm::mat3(glm::normalize(vec3(m[0])), glm::normalize(vec3(m[1])), glm::normalize(vec3(m[2]))));
        VoxelInstance vi;
        vi.model = static_cast<u32>(partIds_[i]);
        vi.pos = feet + dvec3(yawQ * (vec3(m[3]) * toWorld));
        vi.rot = yawQ * r;
        vi.scale = toWorld;
        vi.id = 0xFFFF0000u + static_cast<u32>(i); // stable, away from the creature ids
        out.push_back(vi);
    }
    for (int h = 0; h < 2; ++h) {
        if (held_[h].model < 0) continue;
        const mat4& m = pose_.hand[h];
        const glm::quat r = glm::quat_cast(glm::mat3(m));
        VoxelInstance vi;
        vi.model = static_cast<u32>(held_[h].model);
        vi.pos = feet + dvec3(yawQ * (vec3(m[3]) / voxelSize));
        vi.rot = yawQ * r * held_[h].rot;
        vi.scale = held_[h].voxel / voxelSize;
        vi.id = 0xFFFF0100u + static_cast<u32>(h);
        out.push_back(vi);
    }
}

} // namespace game::player
