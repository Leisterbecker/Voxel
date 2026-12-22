// --player-catalog dir: renders the player's body in its poses (CPU, no GPU) and checks that the first-person eye
// stays outside the body in every pose and look direction (otherwise the camera would sit inside a voxel).
#include "PlayerCatalog.hpp"

#include "Items.hpp"
#include "PlayerBody.hpp"
#include "../creatures/CreatureCatalog.hpp"
#include "core/Log.hpp"
#include "core/Paths.hpp"

#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>

#include <SDL3/SDL.h>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <format>

namespace game::player {

namespace {
constexpr float PI = 3.14159265f;

struct NamedPose {
    const char* name;
    BodyAnim anim;
};

std::vector<NamedPose> catalogPoses() {
    std::vector<NamedPose> out;
    auto add = [&](const char* name, auto&& set) {
        BodyAnim a;
        set(a);
        out.push_back({name, a});
    };
    add("Stehen", [](BodyAnim&) {});
    for (int i = 0; i < 4; ++i)
        add("Gehen", [i](BodyAnim& a) {
            a.stride = 1.0f;
            a.phase = i * PI * 0.5f + 0.4f;
        });
    for (int i = 0; i < 2; ++i)
        add("Rennen", [i](BodyAnim& a) {
            a.stride = 1.75f;
            a.phase = i * PI + PI * 0.5f;
        });
    add("Ducken", [](BodyAnim& a) { a.crouch = 1.0f; });
    add("Schleichen", [](BodyAnim& a) {
        a.crouch = 1.0f;
        a.stride = 0.45f;
        a.phase = PI * 0.5f;
    });
    add("Sprung", [](BodyAnim& a) { a.air = 1.0f; });
    add("Landung", [](BodyAnim& a) { a.land = 0.15f; });
    add("Schwimmen", [](BodyAnim& a) {
        a.swim = 1.0f;
        a.swimPhase = 1.0f;
    });
    add("Abbauen", [](BodyAnim& a) { a.action = 0.5f; });
    add("Blick hoch", [](BodyAnim& a) { a.lookPitch = 0.9f; });
    add("Blick runter", [](BodyAnim& a) { a.lookPitch = -1.2f; });
    add("Kopf gedreht", [](BodyAnim& a) { a.lookYaw = 0.8f; });
    return out;
}

// Body + held items as one model for composePose: the item parts are appended with their palettes behind the body's.
// Item part matrices = hand grip (m) * hold rotation * item voxel scale, in body model voxels.
struct Outfit {
    creatures::CreatureModel model;
    int itemPart[2] = {-1, -1};
    vec3 hold[2]{vec3(0), vec3(0)};
    float itemVoxel[2] = {0, 0};
};

int addItemPart(creatures::CreatureModel& m, const VoxelModel& src, const std::vector<vec3>& palette, const char* name) {
    const u16 base = static_cast<u16>(m.palette.colors.size() - 1);
    for (size_t i = 1; i < palette.size(); ++i) {
        m.palette.colors.push_back(palette[i]);
        m.palette.variation.push_back(0.03f);
    }
    const ivec3 n = src.size();
    std::vector<MaterialId> dense(static_cast<size_t>(n.x) * n.y * n.z, AIR);
    for (int z = 0; z < n.z; ++z)
        for (int y = 0; y < n.y; ++y)
            for (int x = 0; x < n.x; ++x) {
                const MaterialId c = src.get(x, y, z);
                dense[x + static_cast<size_t>(y) * n.x + static_cast<size_t>(z) * n.x * n.y] = c == AIR ? AIR : static_cast<MaterialId>(c + base);
            }
    m.parts.push_back({name, VoxelModel(n, src.anchor(), dense), -1, vec3(0)});
    return static_cast<int>(m.parts.size()) - 1;
}

Outfit makeOutfit(const creatures::CreatureModel& body, const ItemDef* right, bool block) {
    Outfit o;
    o.model = body;
    if (right) {
        o.itemPart[1] = addItemPart(o.model, right->model, right->palette, right->id.c_str());
        o.hold[1] = right->hold;
        o.itemVoxel[1] = right->voxel;
    }
    if (block) { // stone-colored 9-cm block, like the game's build block in the left hand
        constexpr int n = 7;
        const std::vector<MaterialId> dense(n * n * n, 1);
        o.itemPart[0] = addItemPart(o.model, VoxelModel(ivec3(n), ivec3(n / 2, 0, n / 2), dense),
                                    {vec3(0), vec3(0.32f, 0.30f, 0.28f)}, "block");
        o.hold[0] = vec3(0);
        o.itemVoxel[0] = 0.0125f;
    }
    return o;
}

// Part matrices for the outfit (body pose + item parts in the hands).
std::vector<mat4> outfitPose(const Outfit& o, const PoseResult& pose) {
    std::vector<mat4> parts = pose.parts;
    parts.resize(o.model.parts.size(), mat4(0.0f));
    const float v = o.model.voxel;
    for (int h = 0; h < 2; ++h) {
        if (o.itemPart[h] < 0) continue;
        const mat4 hold = glm::mat4_cast(glm::quat(glm::radians(o.hold[h])));
        parts[o.itemPart[h]] = glm::scale(mat4(1.0f), vec3(1.0f / v)) * pose.hand[h] * hold *
                               glm::scale(mat4(1.0f), vec3(o.itemVoxel[h]));
    }
    return parts;
}

float srgb(float c) {
    c = glm::clamp(c, 0.0f, 1.0f);
    return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
}

// First-person view as the camera sees it (vertical field of view `fovDeg`, 16:9): the posed body without the head
// and the held items, a ground plane with a 10-cm checker at the feet, sky above. CPU ray cast per pixel.
void renderEgo(const VoxelModel& m, const creatures::Palette& pal, float voxel, vec3 eyeM, vec3 fwd, float fovDeg, int W,
               int H, std::vector<vec3>& img, int x0, int y0, int stride) {
    const vec3 right = glm::normalize(glm::cross(fwd, vec3(0, 1, 0)));
    const vec3 up = glm::cross(right, fwd);
    const float t = std::tan(glm::radians(fovDeg) * 0.5f), aspect = static_cast<float>(W) / H;
    const vec3 sun = glm::normalize(vec3(-0.35f, 0.85f, -0.4f));
    const vec3 ro = eyeM / voxel + vec3(m.anchor()); // model voxel coords
    const ivec3 size = m.size();
    for (int py = 0; py < H; ++py)
        for (int px = 0; px < W; ++px) {
            const float sx = ((px + 0.5f) / W * 2.0f - 1.0f) * t * aspect, sy = (1.0f - (py + 0.5f) / H * 2.0f) * t;
            const vec3 rd = glm::normalize(fwd + right * sx + up * sy);
            vec3 col = glm::mix(vec3(0.75f, 0.82f, 0.9f), vec3(0.45f, 0.6f, 0.85f), std::max(rd.y, 0.0f));
            float tHit = 1e9f;
            if (rd.y < 0.0f) { // ground plane y = 0 (m)
                const float tg = -eyeM.y / rd.y;
                const vec3 g = eyeM + rd * tg;
                const int ck = (static_cast<int>(std::floor(g.x * 10.0f)) + static_cast<int>(std::floor(g.z * 10.0f))) & 1;
                col = ck ? vec3(0.28f, 0.33f, 0.22f) : vec3(0.24f, 0.29f, 0.19f);
                tHit = tg / voxel;
            }
            // DDA through the model box.
            const vec3 inv = 1.0f / (rd + vec3(equal(rd, vec3(0.0f))) * 1e-7f);
            const vec3 t0 = (vec3(0.0f) - ro) * inv, t1 = (vec3(size) - ro) * inv;
            const vec3 tmin = glm::min(t0, t1), tmax = glm::max(t0, t1);
            float tc = std::max({tmin.x, tmin.y, tmin.z, 0.0f});
            const float tEnd = std::min({tmax.x, tmax.y, tmax.z, tHit});
            if (tc < tEnd) {
                ivec3 v = glm::clamp(ivec3(glm::floor(ro + rd * (tc + 1e-4f))), ivec3(0), size - 1);
                const ivec3 step(rd.x > 0 ? 1 : -1, rd.y > 0 ? 1 : -1, rd.z > 0 ? 1 : -1);
                vec3 side = (vec3(v) + vec3(glm::max(step, ivec3(0))) - ro) * inv;
                const vec3 delta = glm::abs(inv);
                int axis = tc == tmin.x ? 0 : (tc == tmin.y ? 1 : 2);
                for (int i = 0; i < 400; ++i) {
                    const MaterialId id = m.get(v.x, v.y, v.z);
                    if (id != AIR) {
                        vec3 n(0.0f);
                        n[axis] = rd[axis] > 0 ? -1.0f : 1.0f;
                        col = pal.colors[id] * (0.45f + 0.15f * n.y + 0.9f * std::max(glm::dot(n, sun), 0.0f));
                        break;
                    }
                    if (side.x < side.y && side.x < side.z) { tc = side.x; side.x += delta.x; v.x += step.x; axis = 0; }
                    else if (side.y < side.z) { tc = side.y; side.y += delta.y; v.y += step.y; axis = 1; }
                    else { tc = side.z; side.z += delta.z; v.z += step.z; axis = 2; }
                    if (tc > tEnd || glm::any(glm::lessThan(v, ivec3(0))) || glm::any(glm::greaterThanEqual(v, size))) break;
                }
            }
            img[static_cast<size_t>(y0 + py) * stride + x0 + px] = col;
        }
}

void saveBmp(const std::vector<vec3>& img, int W, int H, const std::string& file) {
    SDL_Surface* out = SDL_CreateSurface(W, H, SDL_PIXELFORMAT_RGB24);
    auto* pix = static_cast<u8*>(out->pixels);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const vec3 c = img[static_cast<size_t>(y) * W + x];
            u8* p = pix + y * out->pitch + x * 3;
            p[0] = static_cast<u8>(srgb(c.r) * 255.0f + 0.5f);
            p[1] = static_cast<u8>(srgb(c.g) * 255.0f + 0.5f);
            p[2] = static_cast<u8>(srgb(c.b) * 255.0f + 0.5f);
        }
    SDL_SaveBMP(out, file.c_str());
    SDL_DestroySurface(out);
}

} // namespace

int writePlayerCatalog(const std::filesystem::path& dir) {
    Appearance ap = Appearance::fromJson(nlohmann::json::parse(paths::readText(paths::asset("player.json")), nullptr, true, true));
    const creatures::CreatureModel model = buildBody(ap);
    std::filesystem::create_directories(dir);
    int voxels = 0;
    for (const auto& p : model.parts) {
        const ivec3 n = p.model.size();
        for (int z = 0; z < n.z; ++z)
            for (int y = 0; y < n.y; ++y)
                for (int x = 0; x < n.x; ++x) voxels += p.model.get(x, y, z) != AIR;
        if (glm::any(glm::greaterThan(n, ivec3(64)))) log::error("Spieler: Teil {} ist groesser als 64 Voxel ({}x{}x{})", p.name, n.x, n.y, n.z);
    }
    log::info("Spieler: {} Teile, {} Voxel, Hoehe {:.2f} m, Augenhoehe {:.2f} m", model.parts.size(), voxels, model.height,
              model.eyeHeight);

    std::vector<creatures::CatalogTile> tiles;
    std::string names;
    for (const NamedPose& np : catalogPoses()) {
        PoseResult pose;
        poseBody(model, ap, np.anim, pose);
        tiles.push_back({creatures::composePose(model, pose.parts), &model.palette});
        const vec3 eye = eyeInBody(ap, np.anim, pose);
        log::info("  {:<13} Auge {:.3f} m ueber dem Boden, {:.3f} m vor den Fuessen", np.name, eye.y, -eye.z);
        names += std::string(names.empty() ? "" : ", ") + np.name;
    }
    const std::string file = (dir / "player_poses.bmp").string();
    creatures::renderSheet(tiles, model.voxel, file, 6);
    log::info("Spieler-Posen ({}) -> {}", names, file);

    // Items (D-P2): one sheet per item, the poses with tool and block, and first-person views.
    ItemLibrary items;
    items.load(nlohmann::json::parse(paths::readText(paths::asset("items.json")), nullptr, true, true));
    for (const ItemDef& it : items.items()) {
        creatures::Palette pal;
        pal.colors = it.palette;
        pal.variation.assign(it.palette.size(), 0.03f);
        const std::string f = (dir / ("item_" + it.id + ".bmp")).string();
        const ivec3 n = it.model.size();
        creatures::renderSheet({{it.model, &pal}}, it.voxel, f, 1);
        log::info("Gegenstand {} ({}): {}x{}x{} Voxel zu {:.1f} mm -> {}", it.id, it.name, n.x, n.y, n.z, it.voxel * 1000.0f, f);
    }
    const ItemDef* tool = items.find("pickaxe");
    const Outfit armed = makeOutfit(model, tool, true);
    const Outfit bare = makeOutfit(model, nullptr, false);
    auto held = [](BodyAnim a) {
        a.hold[0] = a.hold[1] = 1.0f;
        return a;
    };
    std::vector<NamedPose> toolPoses;
    {
        auto add = [&](const char* name, auto&& set) {
            BodyAnim a;
            set(a);
            toolPoses.push_back({name, held(a)});
        };
        add("Halten", [](BodyAnim&) {});
        add("Gehen", [](BodyAnim& a) { a.stride = 1.0f; a.phase = PI * 0.5f; });
        add("Rennen", [](BodyAnim& a) { a.stride = 1.75f; a.phase = PI * 0.5f; });
        add("Ducken", [](BodyAnim& a) { a.crouch = 1.0f; });
        add("Ausholen", [](BodyAnim& a) { a.action = 0.8f; a.actionArm = 1; });
        add("Schlag", [](BodyAnim& a) { a.action = 0.3f; a.actionArm = 1; });
        add("Bauen", [](BodyAnim& a) { a.action = 0.5f; a.actionArm = 0; });
        add("Blick hoch", [](BodyAnim& a) { a.lookPitch = 0.8f; });
        add("Blick runter", [](BodyAnim& a) { a.lookPitch = -1.0f; });
        add("Schwimmen", [](BodyAnim& a) { a.swim = 1.0f; a.swimPhase = 1.0f; });
    }
    {
        std::vector<creatures::CatalogTile> t;
        for (const NamedPose& np : toolPoses) {
            PoseResult pose;
            poseBody(model, ap, np.anim, pose);
            t.push_back({creatures::composePose(armed.model, outfitPose(armed, pose)), &armed.model.palette});
        }
        const std::string f = (dir / "player_tools.bmp").string();
        creatures::renderSheet(t, model.voxel, f, 5);
        log::info("Posen mit Werkzeug -> {}", f);
    }
    {
        // First-person views (75 deg vertical like renderer.fov): what the eye sees of the own body and the items.
        struct Ego {
            const char* name;
            BodyAnim a;
        };
        std::vector<Ego> egos;
        auto add = [&](const char* name, auto&& set) {
            BodyAnim a;
            set(a);
            egos.push_back({name, held(a)});
        };
        add("geradeaus", [](BodyAnim&) {});
        add("30 Grad runter", [](BodyAnim& a) { a.lookPitch = -0.52f; });
        add("70 Grad runter", [](BodyAnim& a) { a.lookPitch = -1.22f; });
        add("30 Grad hoch", [](BodyAnim& a) { a.lookPitch = 0.52f; });
        add("Gehen", [](BodyAnim& a) { a.stride = 1.0f; a.phase = PI * 0.5f; a.lookPitch = -0.2f; });
        add("Ausholen", [](BodyAnim& a) { a.action = 0.8f; a.lookPitch = -0.3f; });
        add("Schlag", [](BodyAnim& a) { a.action = 0.3f; a.lookPitch = -0.3f; });
        add("Bauen", [](BodyAnim& a) { a.action = 0.5f; a.actionArm = 0; a.lookPitch = -0.3f; });
        const int W = 320, H = 180, cols = 4, gap = 6;
        const int rows = (static_cast<int>(egos.size()) + cols - 1) / cols;
        const int IW = cols * (W + gap) + gap, IH = rows * (H + gap) + gap;
        std::vector<vec3> img(static_cast<size_t>(IW) * IH, vec3(0.1f));
        for (size_t i = 0; i < egos.size(); ++i) {
            const BodyAnim& a = egos[i].a;
            PoseResult pose;
            poseBody(model, ap, a, pose);
            std::vector<mat4> parts = outfitPose(armed, pose);
            parts[HEAD] = mat4(0.0f);
            const VoxelModel m = creatures::composePose(armed.model, parts);
            const vec3 eye = eyeInBody(ap, a, pose);
            const float yaw = a.lookYaw - a.bodyYaw;
            const vec3 fwd(std::cos(a.lookPitch) * std::sin(yaw), std::sin(a.lookPitch), -std::cos(a.lookPitch) * std::cos(yaw));
            renderEgo(m, armed.model.palette, model.voxel, eye, fwd, 75.0f, W, H, img, gap + static_cast<int>(i % cols) * (W + gap),
                      gap + static_cast<int>(i / cols) * (H + gap), IW);
        }
        const std::string f = (dir / "player_ego.bmp").string();
        saveBmp(img, IW, IH, f);
        std::string names;
        for (const Ego& e : egos) names += std::string(names.empty() ? "" : ", ") + e.name;
        log::info("Ego-Ansichten ({}) -> {}", names, f);
    }

    // Eye clearance: the eye (and a margin around it) must not touch a body or item voxel without the head, for all
    // poses x look pitch x head turn, with empty hands and with tool + block.
    int bad = 0, checks = 0;
    float minClear = 1e9f;
    std::vector<NamedPose> all = catalogPoses();
    for (const NamedPose& np : toolPoses) all.push_back(np);
    for (const NamedPose& np : all) {
        const Outfit& o = np.anim.hold[1] > 0.0f ? armed : bare;
        for (float pitch = -1.5f; pitch <= 1.51f; pitch += 0.25f)
            for (float yaw = -0.8f; yaw <= 0.81f; yaw += 0.4f) {
                BodyAnim a = np.anim;
                a.lookPitch = pitch;
                a.lookYaw = yaw;
                PoseResult pose;
                poseBody(model, ap, a, pose);
                std::vector<mat4> parts = outfitPose(o, pose);
                parts[HEAD] = mat4(0.0f); // hidden in first person
                const VoxelModel body = creatures::composePose(o.model, parts);
                const vec3 eye = eyeInBody(ap, a, pose) / model.voxel + vec3(body.anchor());
                // Distance to the nearest voxel within 6 voxels.
                float nearest = 6.0f;
                const ivec3 c = ivec3(glm::floor(eye));
                for (int z = -6; z <= 6; ++z)
                    for (int y = -6; y <= 6; ++y)
                        for (int x = -6; x <= 6; ++x) {
                            const ivec3 v = c + ivec3(x, y, z);
                            if (body.get(v.x, v.y, v.z) == AIR) continue;
                            const vec3 d = glm::max(glm::abs(eye - (vec3(v) + 0.5f)) - 0.5f, vec3(0.0f));
                            nearest = std::min(nearest, glm::length(d));
                        }
                ++checks;
                minClear = std::min(minClear, nearest);
                if (nearest < 1.0f) {
                    ++bad;
                    if (bad <= 8)
                        log::warn("Auge zu nah am Koerper: {}{} Blick {:.2f}/{:.2f}: {:.1f} cm", np.name,
                                  np.anim.hold[1] > 0 ? " (Werkzeug)" : "", pitch, yaw, nearest * model.voxel * 100.0f);
                }
            }
    }
    log::info("Augenabstand zu Koerper und Gegenstaenden: min {:.1f} cm in {} Pruefungen, {} zu nah (< {:.1f} cm)",
              minClear * model.voxel * 100.0f, checks, bad, model.voxel * 100.0f);
    return bad == 0 ? 0 : 1;
}

} // namespace game::player
