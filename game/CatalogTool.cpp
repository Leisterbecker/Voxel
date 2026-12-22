// Structure catalog: CPU ray caster for baked structures (trees, plants, rocks, buildings). Orthographic view from
// the south-west and slightly above, sun from the upper left with hard shadows, per-voxel brightness variation like
// the materials define. Meant for comparing variants and species quickly, not for final looks.
#include "CatalogTool.hpp"

#include "core/Log.hpp"
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"

#include <SDL3/SDL.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <future>
#include <sstream>

namespace game {

using namespace vox;

namespace {

nlohmann::json loadAsset(const std::string& name) {
    return nlohmann::json::parse(paths::readText(paths::asset(name)), nullptr, true, true);
}

struct Hit {
    bool hit = false;
    ivec3 voxel{0};
    int axis = 1; // face normal axis
    float t = 0.0f;
};

// Amanatides-Woo traversal through the model grid. `ro` in model voxel coordinates.
Hit trace(const VoxelModel& m, vec3 ro, vec3 rd, float tMax, MaterialId hidden) { // hidden: places of icicles (D-W26)
    const vec3 lo(0.0f), hi = vec3(m.size());
    const vec3 inv = 1.0f / rd;
    const vec3 t0 = (lo - ro) * inv, t1 = (hi - ro) * inv;
    const vec3 tmin = glm::min(t0, t1), tmax = glm::max(t0, t1);
    float tEnter = std::max({tmin.x, tmin.y, tmin.z, 0.0f});
    const float tExit = std::min({tmax.x, tmax.y, tmax.z, tMax});
    if (tEnter >= tExit) return {};
    vec3 p = ro + rd * (tEnter + 1e-4f);
    ivec3 v = glm::clamp(ivec3(glm::floor(p)), ivec3(0), m.size() - 1);
    const ivec3 step(rd.x > 0 ? 1 : -1, rd.y > 0 ? 1 : -1, rd.z > 0 ? 1 : -1);
    const vec3 delta = glm::abs(inv);
    vec3 side = (vec3(v) + vec3(glm::max(step, ivec3(0))) - ro) * inv;
    int axis = tEnter == tmin.x ? 0 : (tEnter == tmin.y ? 1 : 2);
    float t = tEnter;
    for (;;) {
        if (const MaterialId mat = m.get(v.x, v.y, v.z); mat != AIR && mat != hidden) return {true, v, axis, t};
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
        if (t > tExit || v.x < 0 || v.y < 0 || v.z < 0 || v.x >= m.size().x || v.y >= m.size().y || v.z >= m.size().z)
            return {};
    }
}

float toSrgb(float c) {
    c = glm::clamp(c, 0.0f, 1.0f);
    return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
}

struct View {
    vec3 dir, right, up;
};

View makeView() {
    const float yaw = glm::radians(35.0f), pitch = glm::radians(-18.0f);
    View v;
    v.dir = glm::normalize(vec3(std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch)));
    v.right = glm::normalize(glm::cross(v.dir, vec3(0, 1, 0)));
    v.up = glm::cross(v.right, v.dir);
    return v;
}

// Screen-space extent (in voxels) of a model's bounding box, relative to its anchor.
void screenExtent(const VoxelModel& m, const View& view, vec2& lo, vec2& hi) {
    for (int i = 0; i < 8; ++i) {
        const vec3 c = vec3((i & 1) ? m.size().x : 0, (i & 2) ? m.size().y : 0, (i & 4) ? m.size().z : 0) - vec3(m.anchor());
        const vec2 s(glm::dot(c, view.right), glm::dot(c, view.up));
        lo = glm::min(lo, s);
        hi = glm::max(hi, s);
    }
}

} // namespace

int writeStructureCatalog(const LaunchOptions& options) {
    nlohmann::json settings = loadAsset("settings.json");
    if (!options.settingsOverride.empty())
        settings.merge_patch(nlohmann::json::parse(paths::readText(options.settingsOverride), nullptr, true, true));
    const float voxelSize = settings.value("voxelSize", 0.1f);
    MaterialRegistry materials;
    materials.loadFromJson(loadAsset("materials.json"));
    StructureLibrary structures;
    structures.load(loadAsset("structures.json"), materials, 1, voxelSize);

    std::vector<std::string> filter;
    {
        std::stringstream ss(options.catalogFilter);
        for (std::string id; std::getline(ss, id, ',');)
            if (!id.empty()) filter.push_back(id);
    }
    std::filesystem::create_directories(options.catalog);
    const MaterialId icicle = materials.find("icicle");
    const View view = makeView();
    const vec3 sun = glm::normalize(vec3(-0.45f, 0.8f, 0.35f));
    const vec3 sky(0.62f, 0.72f, 0.85f), ground(0.33f, 0.36f, 0.30f);
    constexpr int TARGET_H = 560, MAX_VARIANTS = 8, GAP = 12;

    for (size_t si = 0; si < structures.count(); ++si) {
        const Structure& s = structures.get(static_cast<int>(si));
        if (!filter.empty() && std::find(filter.begin(), filter.end(), s.id) == filter.end()) continue;
        const int nv = std::min(static_cast<int>(s.variants.size()), MAX_VARIANTS);
        // Common scale for all variants of this structure; at least as large as a 1.8 m figure.
        vec2 lo(-0.5f / voxelSize, 0.0f), hi(0.5f / voxelSize, 1.8f / voxelSize);
        std::vector<vec2> vlo(nv, vec2(1e9f)), vhi(nv, vec2(-1e9f));
        for (int v = 0; v < nv; ++v) {
            screenExtent(s.variants[v].mips[0], view, vlo[v], vhi[v]);
            lo = glm::min(lo, vlo[v]);
            hi = glm::max(hi, vhi[v]);
        }
        const float pxPerVoxel = std::min(4.0f, TARGET_H / (hi.y - lo.y));
        const int tileH = static_cast<int>((hi.y - lo.y) * pxPerVoxel) + 2 * GAP;
        std::vector<int> tileW(nv);
        int width = GAP + static_cast<int>(0.6f / voxelSize * pxPerVoxel) + GAP; // figure column
        for (int v = 0; v < nv; ++v) width += tileW[v] = static_cast<int>((vhi[v].x - vlo[v].x) * pxPerVoxel) + GAP;
        std::vector<vec3> img(static_cast<size_t>(width) * tileH);
        for (int y = 0; y < tileH; ++y) {
            const float f = static_cast<float>(y) / tileH;
            for (int x = 0; x < width; ++x) img[y * width + x] = glm::mix(sky, sky * 0.8f, f);
        }
        // Ground line at the anchor height and a 1.8 m figure for scale.
        const auto rowOf = [&](float screenY) { return tileH - GAP - static_cast<int>((screenY - lo.y) * pxPerVoxel); };
        const int groundRow = rowOf(0.0f);
        for (int y = std::max(groundRow, 0); y < tileH; ++y)
            for (int x = 0; x < width; ++x) img[y * width + x] = ground;
        const int figW = std::max(2, static_cast<int>(0.45f / voxelSize * pxPerVoxel));
        const int figTop = rowOf(1.8f / voxelSize * view.up.y);
        for (int y = std::max(figTop, 0); y < groundRow; ++y)
            for (int x = GAP; x < GAP + figW; ++x) img[y * width + x] = vec3(0.55f, 0.15f, 0.12f);

        int x0 = GAP + static_cast<int>(0.6f / voxelSize * pxPerVoxel) + GAP;
        std::vector<std::future<void>> jobs;
        for (int v = 0; v < nv; ++v) {
            jobs.push_back(std::async(std::launch::async, [&, v, x0] {
                const VoxelModel& m = s.variants[v].mips[0];
                const vec3 anchor(m.anchor());
                const float diag = glm::length(vec3(m.size())) + 4.0f;
                const vec3 center = vec3(m.size()) * 0.5f;
                for (int py = 0; py < tileH; ++py)
                    for (int px = 0; px < tileW[v] - GAP; ++px) {
                        const vec2 sp(vlo[v].x + (px + 0.5f) / pxPerVoxel, lo.y + (tileH - GAP - py - 0.5f) / pxPerVoxel);
                        // Ray origin: on the screen plane through the anchor, moved back past the model.
                        vec3 ro = anchor + view.right * sp.x + view.up * sp.y;
                        ro += view.dir * (glm::dot(center - ro, view.dir) - diag);
                        const Hit h = trace(m, ro, view.dir, 4.0f * diag, icicle);
                        if (!h.hit) continue;
                        const MaterialId mat = m.get(h.voxel.x, h.voxel.y, h.voxel.z);
                        const MaterialDef& def = materials.get(mat);
                        vec3 n(0.0f);
                        n[h.axis] = view.dir[h.axis] > 0 ? -1.0f : 1.0f;
                        const vec3 hp = ro + view.dir * h.t + n * 0.01f;
                        const bool lit = glm::dot(n, sun) > 0 && !trace(m, hp, sun, diag, icicle).hit;
                        const float diffuse = lit ? glm::dot(n, sun) : 0.0f;
                        const float skyLight = 0.35f + 0.15f * n.y;
                        const float var = 1.0f + def.variation * (hashToFloat(hash3(h.voxel.x, h.voxel.y, h.voxel.z, 77)) * 2 - 1);
                        vec3 c = def.color * var * (diffuse * 1.1f + skyLight) + def.color * def.emissive;
                        img[py * width + x0 + px] = c;
                    }
            }));
            x0 += tileW[v];
        }
        for (auto& j : jobs) j.get();

        SDL_Surface* out = SDL_CreateSurface(width, tileH, SDL_PIXELFORMAT_RGB24);
        auto* px = static_cast<u8*>(out->pixels);
        for (int y = 0; y < tileH; ++y)
            for (int x = 0; x < width; ++x) {
                const vec3 c = img[y * width + x];
                u8* p = px + y * out->pitch + x * 3;
                p[0] = static_cast<u8>(toSrgb(c.r) * 255.0f + 0.5f);
                p[1] = static_cast<u8>(toSrgb(c.g) * 255.0f + 0.5f);
                p[2] = static_cast<u8>(toSrgb(c.b) * 255.0f + 0.5f);
            }
        const std::string file = (options.catalog / (s.id + ".bmp")).string();
        SDL_SaveBMP(out, file.c_str());
        SDL_DestroySurface(out);
        log::info("Catalog: {} ({} of {} variants, {:.1f} m tall, {:.2f} px per voxel)", file, nv, s.variants.size(),
                  (hi.y - lo.y) * voxelSize, pxPerVoxel);
    }
    return 0;
}

} // namespace game
