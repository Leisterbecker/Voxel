// Creature catalog (--creature-catalog dir): renders every baked variant of every species, and a pose sheet per
// species, with a CPU ray caster (no GPU). Ground line with a scale bar (black/white 10 cm steps, 1 cm steps for
// small animals). Meant for model work: variation in size, shape, color and features at a glance.
#include "CreatureCatalog.hpp"

#include "CreatureModels.hpp"
#include "Species.hpp"
#include "core/Hash.hpp"
#include "core/Log.hpp"
#include "core/Paths.hpp"

#include <format>

#include <SDL3/SDL.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <future>
#include <sstream>

namespace game::creatures {

namespace {

struct Hit {
    bool hit = false;
    ivec3 voxel{0};
    int axis = 1;
    float t = 0.0f;
};

Hit trace(const VoxelModel& m, vec3 ro, vec3 rd, float tMax) {
    const vec3 inv = 1.0f / rd;
    const vec3 t0 = (vec3(0.0f) - ro) * inv, t1 = (vec3(m.size()) - ro) * inv;
    const vec3 tmin = glm::min(t0, t1), tmax = glm::max(t0, t1);
    const float tEnter = std::max({tmin.x, tmin.y, tmin.z, 0.0f});
    const float tExit = std::min({tmax.x, tmax.y, tmax.z, tMax});
    if (tEnter >= tExit) return {};
    ivec3 v = glm::clamp(ivec3(glm::floor(ro + rd * (tEnter + 1e-4f))), ivec3(0), m.size() - 1);
    const ivec3 step(rd.x > 0 ? 1 : -1, rd.y > 0 ? 1 : -1, rd.z > 0 ? 1 : -1);
    const vec3 delta = glm::abs(inv);
    vec3 side = (vec3(v) + vec3(glm::max(step, ivec3(0))) - ro) * inv;
    int axis = tEnter == tmin.x ? 0 : (tEnter == tmin.y ? 1 : 2);
    float t = tEnter;
    for (;;) {
        if (m.get(v.x, v.y, v.z) != AIR) return {true, v, axis, t};
        if (side.x < side.y && side.x < side.z) {
            t = side.x;
            side.x += delta.x;
            v.x += step.x;
            axis = 0;
        } else if (side.y < side.z) {
            t = side.y;
            side.y += delta.y;
            v.y += step.y;
            axis = 1;
        } else {
            t = side.z;
            side.z += delta.z;
            v.z += step.z;
            axis = 2;
        }
        if (t > tExit || glm::any(glm::lessThan(v, ivec3(0))) || glm::any(glm::greaterThanEqual(v, m.size()))) return {};
    }
}

float toSrgb(float c) {
    c = glm::clamp(c, 0.0f, 1.0f);
    return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
}

} // namespace

// Renders the tiles side by side (wrapping into rows) and saves a BMP. All models share the voxel size.
void renderSheet(const std::vector<CatalogTile>& tiles, float voxel, const std::string& file, int perRow) {
    using Tile = CatalogTile;
    if (tiles.empty()) return;
    // View from the front right and slightly above (creatures face -z).
    const float yaw = glm::radians(-120.0f), pitch = glm::radians(-14.0f);
    const vec3 dir = glm::normalize(vec3(std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch)));
    const vec3 right = glm::normalize(glm::cross(dir, vec3(0, 1, 0)));
    const vec3 up = glm::cross(right, dir);
    const vec3 sun = glm::normalize(vec3(-0.35f, 0.85f, -0.4f));

    // Common screen extent relative to the creature origin (feet).
    vec2 lo(1e9f), hi(-1e9f);
    for (const Tile& t : tiles)
        for (int c = 0; c < 8; ++c) {
            const vec3 p = vec3((c & 1) ? t.model.size().x : 0, (c & 2) ? t.model.size().y : 0, (c & 4) ? t.model.size().z : 0) -
                           vec3(t.model.anchor());
            lo = glm::min(lo, vec2(glm::dot(p, right), glm::dot(p, up)));
            hi = glm::max(hi, vec2(glm::dot(p, right), glm::dot(p, up)));
        }
    lo.y = std::min(lo.y, -0.02f / voxel);
    const float px = std::clamp(300.0f / (hi.y - lo.y), 1.0f, 14.0f);
    const int gap = 14, tileW = static_cast<int>((hi.x - lo.x) * px) + gap, tileH = static_cast<int>((hi.y - lo.y) * px) + 2 * gap;
    const int cols = std::min(perRow, static_cast<int>(tiles.size()));
    const int rows = (static_cast<int>(tiles.size()) + cols - 1) / cols;
    const int W = cols * tileW + gap, H = rows * tileH;
    std::vector<vec3> img(static_cast<size_t>(W) * H);
    const vec3 sky(0.62f, 0.72f, 0.85f), ground(0.33f, 0.36f, 0.30f);
    const float meterPx = px / voxel;
    const float bar = (hi.y - lo.y) * voxel > 0.6f ? 0.1f : 0.01f; // scale bar step in meters
    for (int r = 0; r < rows; ++r) {
        const int groundRow = r * tileH + tileH - gap - static_cast<int>((0.0f - lo.y) * px);
        for (int y = r * tileH; y < (r + 1) * tileH; ++y)
            for (int x = 0; x < W; ++x)
                img[static_cast<size_t>(y) * W + x] =
                    y >= groundRow ? ground : glm::mix(sky, sky * 0.8f, static_cast<float>(y - r * tileH) / tileH);
        // Scale bar below the ground line: alternating steps of `bar` meters.
        for (int x = gap; x < W - gap; ++x) {
            const int stepI = static_cast<int>((x - gap) / (bar * meterPx));
            const vec3 c = (stepI % 2) ? vec3(0.9f) : vec3(0.05f);
            for (int y = groundRow + 3; y < std::min(groundRow + 7, (r + 1) * tileH); ++y) img[static_cast<size_t>(y) * W + x] = c;
        }
    }
    std::vector<std::future<void>> jobs;
    for (size_t i = 0; i < tiles.size(); ++i) {
        jobs.push_back(std::async(std::launch::async, [&, i] {
            const Tile& t = tiles[i];
            const VoxelModel& m = t.model;
            const int col = static_cast<int>(i) % cols, row = static_cast<int>(i) / cols;
            const int x0 = gap + col * tileW, y0 = row * tileH;
            const vec3 anchor(m.anchor());
            const float diag = glm::length(vec3(m.size())) + 4.0f;
            const vec3 center = vec3(m.size()) * 0.5f;
            for (int py = 0; py < tileH; ++py)
                for (int pxl = 0; pxl < tileW - gap; ++pxl) {
                    const vec2 sp(lo.x + (pxl + 0.5f) / px, lo.y + (tileH - gap - py - 0.5f) / px);
                    vec3 ro = anchor + right * sp.x + up * sp.y;
                    ro += dir * (glm::dot(center - ro, dir) - diag);
                    const Hit h = trace(m, ro, dir, 4.0f * diag);
                    if (!h.hit) continue;
                    const MaterialId id = m.get(h.voxel.x, h.voxel.y, h.voxel.z);
                    vec3 n(0.0f);
                    n[h.axis] = dir[h.axis] > 0 ? -1.0f : 1.0f;
                    const vec3 hp = ro + dir * h.t + n * 0.01f;
                    const bool lit = glm::dot(n, sun) > 0 && !trace(m, hp, sun, diag).hit;
                    const float diffuse = lit ? glm::dot(n, sun) : 0.0f;
                    const float skyLight = 0.38f + 0.15f * n.y;
                    const float var = 1.0f + t.palette->variation[id] * (hashToFloat(hash3(h.voxel.x, h.voxel.y, h.voxel.z, 77)) * 2 - 1);
                    img[static_cast<size_t>(y0 + py) * W + x0 + pxl] = t.palette->colors[id] * var * (diffuse * 1.1f + skyLight);
                }
        }));
    }
    for (auto& j : jobs) j.get();
    SDL_Surface* out = SDL_CreateSurface(W, H, SDL_PIXELFORMAT_RGB24);
    auto* pix = static_cast<u8*>(out->pixels);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const vec3 c = img[static_cast<size_t>(y) * W + x];
            u8* p = pix + y * out->pitch + x * 3;
            p[0] = static_cast<u8>(toSrgb(c.r) * 255.0f + 0.5f);
            p[1] = static_cast<u8>(toSrgb(c.g) * 255.0f + 0.5f);
            p[2] = static_cast<u8>(toSrgb(c.b) * 255.0f + 0.5f);
        }
    SDL_SaveBMP(out, file.c_str());
    SDL_DestroySurface(out);
}


int writeCreatureCatalog(const std::filesystem::path& dir, const std::string& filterList, u64 seed) {
    const CreatureConfig cfg = CreatureConfig::fromJson(
        nlohmann::json::parse(paths::readText(paths::asset("creatures.json")), nullptr, true, true));
    std::vector<std::string> filter;
    {
        std::stringstream ss(filterList);
        for (std::string id; std::getline(ss, id, ',');)
            if (!id.empty()) filter.push_back(id);
    }
    std::filesystem::create_directories(dir);
    for (const SpeciesDef& sp : cfg.species) {
        if (!filter.empty() && std::find(filter.begin(), filter.end(), sp.id) == filter.end()) continue;
        const auto models = buildSpeciesModels(sp, seed);
        // Sheet 1: all variants in the standing pose.
        std::vector<CatalogTile> tiles;
        std::string labels;
        size_t voxels = 0;
        std::vector<mat4> pose;
        std::vector<CatalogTile> props;
        for (const CreatureModel& m : models) {
            computePose(sp, m, AnimState{}, pose);
            if (!m.prop.empty()) {
                props.push_back({composePose(m, pose), &m.palette});
                continue;
            }
            tiles.push_back({composePose(m, pose), &m.palette});
            labels += (labels.empty() ? "" : ", ") + m.label + std::format(" {:.2f} m (Fuss {:.3f})", m.height, m.boundsMin.y * m.voxel);
            for (const auto& p : m.parts) voxels += p.model.memoryBytes();
        }
        const std::string file = (dir / (sp.id + ".bmp")).string();
        renderSheet(tiles, sp.modelVoxel, file, static_cast<int>(sp.variants));
        log::info("Creature catalog: {} ({} Varianten, {:.0f} KB Modelle): {}", file, models.size(), voxels / 1024.0, labels);

        // Antler cycle (D-C23): a few males per row: hard, growing in velvet, full in velvet, cast.
        if (sp.antlers.has) {
            std::vector<CatalogTile> sheet;
            int rows = 0;
            for (const CreatureModel& m : models) {
                if (m.winter || m.antlerStage > 0 || m.antlers[0] < 0 || rows >= 4) continue;
                ++rows;
                for (int st = 0; st <= 3; ++st) {
                    const CreatureModel& v = st == 0 ? m : models[static_cast<size_t>(m.antlers[st - 1])];
                    computePose(sp, v, AnimState{}, pose);
                    sheet.push_back({composePose(v, pose), &v.palette});
                }
            }
            const std::string af = (dir / (sp.id + "_antlers.bmp")).string();
            renderSheet(sheet, sp.modelVoxel, af, 4);
            log::info("Creature catalog: {} (je Zeile: hart, Bast wachsend, Bast, abgeworfen)", af);
        }

        // Things at the home (lodge and stumps have their own voxel sizes: one sheet per kind).
        for (const char* kind : {"lodge", "stump", "remains", "nest", "anthill", "molehill"}) {
            std::vector<CatalogTile> sheet;
            float voxel = sp.modelVoxel;
            size_t k = 0;
            for (const CreatureModel& m : models) {
                if (m.prop.empty()) continue;
                if (m.prop == kind) {
                    sheet.push_back(props[k]);
                    voxel = m.voxel;
                }
                ++k;
            }
            renderSheet(sheet, voxel, (dir / (sp.id + "_" + kind + ".bmp")).string(), 4);
        }

        // Sheet 2: poses of the first variant of each sex (and the first young).
        std::vector<CatalogTile> poses;
        std::vector<PoseKind> kinds = {PoseKind::Stand, PoseKind::Move, PoseKind::Move, PoseKind::Forage, PoseKind::Alert, PoseKind::Rest,
                                       PoseKind::Call};
        if (sp.locomotor == Locomotor::Bird) kinds.push_back(PoseKind::Fly);
        if (sp.swims) {
            kinds.push_back(PoseKind::Swim);
            kinds.push_back(sp.body == "otter" ? PoseKind::Wallow : sp.locomotor == Locomotor::Swimmer ? PoseKind::Jump : PoseKind::Dabble);
        }
        if (sp.wades) kinds.push_back(PoseKind::Jump);
        if (sp.body == "frog" || sp.body == "cricket") {
            kinds.push_back(PoseKind::Jump);
            kinds.push_back(PoseKind::Swim);
        }
        if (sp.body == "deer" || sp.body == "boar" || sp.body == "fox" || sp.body == "wolf" || sp.body == "lynx" || sp.body == "chamois") kinds.push_back(PoseKind::Jump);
        if (sp.mudDistance > 0) kinds.push_back(PoseKind::Wallow);
        if (sp.body == "hedgehog") kinds.push_back(PoseKind::Curl);
        if (sp.mole.has) kinds.push_back(PoseKind::Dig);
        if (std::any_of(sp.actions.begin(), sp.actions.end(), [](const ActionDef& a) { return a.type == ActionType::Spar; })) kinds.push_back(PoseKind::Spar);
        std::vector<const CreatureModel*> subjects;
        for (int sx = 0; sx < static_cast<int>(sp.sexes.size()); ++sx)
            for (const auto& m : models)
                if (m.sexIndex == sx && m.age == Age::Adult) {
                    subjects.push_back(&m);
                    break;
                }
        for (const Age age : {Age::Juvenile, Age::Baby}) // one row per young stage
            for (const auto& m : models)
                if (m.age == age) {
                    subjects.push_back(&m);
                    break;
                }
        for (const auto& m : models) // the first grown animal in its winter coat
            if (m.winter && m.age == Age::Adult) {
                subjects.insert(subjects.begin() + static_cast<long>(sp.sexes.size()), &m);
                break;
            }
        for (const CreatureModel* m : subjects)
            for (size_t k = 0; k < kinds.size(); ++k) {
                AnimState an;
                an.pose = kinds[k];
                an.phase = 1.1f;
                an.time = kinds[k] == PoseKind::Forage ? 0.12f : (kinds[k] == PoseKind::Call ? 0.2f : 1.3f);
                an.gaitAmount = (k == 2) ? 1.0f : 0.0f; // second Move: run/gallop
                an.headYaw = 0.5f;
                if (kinds[k] == PoseKind::Fly) an.phase = 1.4f;
                if ((sp.wades || sp.swims) && kinds[k] == PoseKind::Jump) an.time = 0.2f; // beak down, tail up
                computePose(sp, *m, an, pose);
                poses.push_back({composePose(*m, pose), &m->palette});
            }
        const std::string poseFile = (dir / (sp.id + "_poses.bmp")).string();
        renderSheet(poses, sp.modelVoxel, poseFile, static_cast<int>(kinds.size()));
        log::info("Creature catalog: {} (Posen je Zeile: Stehen, Gehen, Rennen, Fressen, Sichern, Ruhen, Rufen{}{})", poseFile,
                  sp.body == "otter" ? ", Schwimmen, Rutschen" : (sp.body == "capybara" || sp.body == "slider" || sp.body == "hippo" || sp.body == "crocodile") ? ", Schwimmen" : sp.locomotor == Locomotor::Swimmer ? ", Schwimmen, Kellenschlag" : sp.swims ? ", Fliegen, Schwimmen, Gruendeln" : sp.wades ? ", Fliegen, Zustossen" : sp.locomotor == Locomotor::Bird ? ", Fliegen" : (sp.body == "frog" || sp.body == "cricket") ? ", Sprung, Schwimmen" : (sp.body == "deer" || sp.body == "boar" || sp.body == "fox" || sp.body == "wolf" || sp.body == "lynx") ? ", Sprung" : "",
                  sp.mudDistance > 0 ? ", Suhlen" : "");
    }
    return 0;
}

} // namespace game::creatures
