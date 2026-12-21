// --player-catalog dir: renders the player's body in its poses (CPU, no GPU) and checks that the first-person eye
// stays outside the body in every pose and look direction (otherwise the camera would sit inside a voxel).
#include "PlayerCatalog.hpp"

#include "PlayerBody.hpp"
#include "../creatures/CreatureCatalog.hpp"
#include "core/Log.hpp"
#include "core/Paths.hpp"

#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>

#include <cmath>
#include <filesystem>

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

    // Eye clearance: the eye (and a 2-voxel margin around it) must not touch a body voxel without the head, for all
    // poses x look pitch x head turn.
    int bad = 0, checks = 0;
    float minClear = 1e9f;
    for (const NamedPose& np : catalogPoses()) {
        for (float pitch = -1.5f; pitch <= 1.51f; pitch += 0.25f)
            for (float yaw = -0.8f; yaw <= 0.81f; yaw += 0.4f) {
                BodyAnim a = np.anim;
                a.lookPitch = pitch;
                a.lookYaw = yaw;
                PoseResult pose;
                poseBody(model, ap, a, pose);
                pose.parts[HEAD] = mat4(0.0f); // hidden in first person
                const VoxelModel body = creatures::composePose(model, pose.parts);
                const vec3 eye = eyeInBody(ap, a, pose) / model.voxel + vec3(body.anchor());
                // Distance to the nearest body voxel within 6 voxels.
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
                        log::warn("Auge zu nah am Koerper: {} Blick {:.2f}/{:.2f}: {:.1f} cm", np.name, pitch, yaw,
                                  nearest * model.voxel * 100.0f);
                }
            }
    }
    log::info("Augenabstand zum Koerper: min {:.1f} cm in {} Pruefungen, {} zu nah (< {:.1f} cm)", minClear * model.voxel * 100.0f,
              checks, bad, model.voxel * 100.0f);
    return bad == 0 ? 0 : 1;
}

} // namespace game::player
