// Placeholder display of creatures (until the ray marcher draws dynamic voxel instances, see docs/CREATURES.md):
// the visible surface voxels of every posed part are projected and drawn as small squares into ImGui's background
// list, back to front, with simple sun shading and the time of day. A ray from the eye to the creature hides it
// behind terrain and trees. Not occluded per voxel by grass; meant to see the animals move, not for looks.
#include "../Game.hpp"

#include "core/Profiler.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace game {

namespace {

struct SurfaceVoxel {
    vec3 p; // part space (model voxels, origin = pivot)
    vec3 n; // outward normal
    u16 color;
};

const std::vector<std::vector<SurfaceVoxel>>& surfaceOf(const creatures::CreatureModel& m) {
    static std::unordered_map<const creatures::CreatureModel*, std::vector<std::vector<SurfaceVoxel>>> cache;
    if (cache.size() > 4096) cache.clear();
    auto it = cache.find(&m);
    if (it != cache.end() && it->second.size() == m.parts.size()) return it->second;
    std::vector<std::vector<SurfaceVoxel>> parts;
    for (const auto& part : m.parts) {
        std::vector<SurfaceVoxel> list;
        const VoxelModel& vm = part.model;
        const ivec3 sz = vm.size();
        for (int z = 0; z < sz.z; ++z)
            for (int y = 0; y < sz.y; ++y)
                for (int x = 0; x < sz.x; ++x) {
                    const MaterialId c = vm.get(x, y, z);
                    if (c == AIR) continue;
                    vec3 n(0);
                    static const ivec3 dirs[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
                    for (const ivec3& d : dirs)
                        if (vm.get(x + d.x, y + d.y, z + d.z) == AIR) n += vec3(d);
                    if (n == vec3(0)) continue; // inside
                    list.push_back({vec3(x, y, z) + 0.5f - vec3(vm.anchor()), glm::normalize(n), c});
                }
        parts.push_back(std::move(list));
    }
    return cache[&m] = std::move(parts);
}

struct Quad {
    float depth;
    ImVec2 center;
    float half;
    ImU32 color;
};

} // namespace

void Game::drawCreatures(const dvec3& eye, const vec3& fwd) {
    if (!creatures_) return;
    VOX_PROFILE_SCOPE("Kreaturen: Platzhalter");
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    if (screen.x <= 0 || screen.y <= 0) return;
    const vec3 right = glm::normalize(glm::cross(fwd, vec3(0, 1, 0)));
    const vec3 up = glm::cross(right, fwd);
    const float tanHalf = std::tan(glm::radians(fovDeg_) * 0.5f);
    const float aspect = screen.x / screen.y;
    const SkyLight light = sky_.light(hour_, static_cast<float>(eye.y * voxelSize_), weather_.state());
    const float bright = 0.12f + 0.88f * light.day;
    const vec3 sun = light.lightDir;

    std::vector<creatures::CreatureInstance> inst;
    if (creatureOverlay_) creatures_->instances(registry_, eye, 70.0, inst);
    std::vector<Quad> quads;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    for (const auto& ci : inst) {
        const creatures::CreatureModel& m = *ci.model;
        const double toWorld = static_cast<double>(m.voxel) / voxelSize_; // model voxels -> level-0 voxels
        const dvec3 center = ci.position + dvec3(0, m.height * 0.5 / voxelSize_, 0);
        const dvec3 toC = center - eye;
        const double dist = glm::length(toC);
        const float zc = static_cast<float>(glm::dot(vec3(toC), fwd));
        if (zc * voxelSize_ < 0.05f) continue;
        // Hidden behind terrain or trees?
        if (dist > 2.0) {
            const auto hit = world_->raycast(eye, toC / dist, dist - 0.4 / voxelSize_);
            if (hit) continue;
        }
        const float pixPerModelVoxel = screen.y * 0.5f / (zc * voxelSize_ * tanHalf) * m.voxel;
        const int stride = std::clamp(static_cast<int>(1.0f / std::max(pixPerModelVoxel * pixPerModelVoxel, 1e-4f)), 1, 256);
        const float half = std::max(0.6f, pixPerModelVoxel * std::sqrt(static_cast<float>(stride)) * 0.62f);
        const float c = std::cos(-ci.yaw), s = std::sin(-ci.yaw);
        auto rotY = [&](vec3 v) { return vec3(v.x * c + v.z * s, v.y, -v.x * s + v.z * c); };
        const auto& surf = surfaceOf(m);
        for (size_t pi = 0; pi < surf.size(); ++pi) {
            const mat4& pm = ci.parts[pi];
            const glm::mat3 nm(pm);
            for (size_t i = 0; i < surf[pi].size(); i += stride) {
                const SurfaceVoxel& v = surf[pi][i];
                const vec3 local = vec3(pm * vec4(v.p, 1.0f));
                const vec3 w = rotY(local) * static_cast<float>(toWorld);
                const vec3 rel = vec3(ci.position - eye) + w; // level-0 voxels relative to the eye
                const vec3 n = glm::normalize(rotY(nm * v.n));
                if (glm::dot(n, rel) > 0.25f * glm::length(rel)) continue; // facing away
                const float z = glm::dot(rel, fwd);
                if (z * voxelSize_ < 0.05f) continue;
                const float x = glm::dot(rel, right) / (z * tanHalf * aspect), y = glm::dot(rel, up) / (z * tanHalf);
                if (std::abs(x) > 1.1f || std::abs(y) > 1.1f) continue;
                const float diffuse = std::max(0.0f, glm::dot(n, sun));
                const float sky = 0.35f + 0.15f * n.y;
                const vec3 col = m.palette.colors[v.color] * (diffuse * 0.9f + sky) * bright * 1.2f;
                // The swapchain is sRGB: ImGui colors are written as linear values and encoded on output.
                const vec3 cl = glm::clamp(col, vec3(0.0f), vec3(1.0f));
                const ImU32 rgba = IM_COL32(static_cast<int>(cl.r * 255), static_cast<int>(cl.g * 255), static_cast<int>(cl.b * 255), 255);
                quads.push_back({z, ImVec2((x + 1) * 0.5f * screen.x, (1 - y) * 0.5f * screen.y), half, rgba});
            }
        }
    }
    std::sort(quads.begin(), quads.end(), [](const Quad& a, const Quad& b) { return a.depth > b.depth; });
    for (const Quad& q : quads)
        dl->AddRectFilled(ImVec2(q.center.x - q.half, q.center.y - q.half), ImVec2(q.center.x + q.half, q.center.y + q.half), q.color);

    if (creatures_->debug) {
        // Paths (D-C5): polyline from the creature over its remaining waypoints, 0.2 m above the ground.
        auto project = [&](dvec3 p, ImVec2& out) {
            const vec3 rel = vec3(p - eye);
            const float z = glm::dot(rel, fwd);
            if (z * voxelSize_ < 0.2f) return false;
            out = ImVec2((glm::dot(rel, right) / (z * tanHalf * aspect) + 1) * 0.5f * screen.x,
                         (1 - glm::dot(rel, up) / (z * tanHalf)) * 0.5f * screen.y);
            return true;
        };
        const dvec3 lift(0, 0.2 / voxelSize_, 0);
        for (auto [e, b, tr] : registry_.view<creatures::Brain, Transform>().each()) {
            if (b.pathIndex >= b.path.size()) continue;
            ImVec2 a, c;
            bool ok = project(tr.position + lift, a);
            for (size_t i = b.pathIndex; i < b.path.size(); ++i) {
                const bool okc = project(b.path[i] + lift, c);
                if (ok && okc) dl->AddLine(a, c, b.pathPartial ? IM_COL32(255, 140, 60, 220) : IM_COL32(90, 220, 255, 220), 2.0f);
                if (okc) dl->AddCircleFilled(c, 3.0f, IM_COL32(255, 255, 255, 220));
                a = c;
                ok = okc;
            }
        }
        for (auto [e, cr, tr] : registry_.view<creatures::Creature, Transform>().each()) {
            const dvec3 head = tr.position + dvec3(0, creatures_->model(cr).height / voxelSize_ + 2.0, 0);
            const vec3 rel = vec3(head - eye);
            const float z = glm::dot(rel, fwd);
            if (z * voxelSize_ < 0.3f || z * voxelSize_ > 40.0f) continue;
            const float x = glm::dot(rel, right) / (z * tanHalf * aspect), y = glm::dot(rel, up) / (z * tanHalf);
            if (std::abs(x) > 1.0f || std::abs(y) > 1.0f) continue;
            const std::string text = creatures_->describe(registry_, e);
            dl->AddText(ImVec2((x + 1) * 0.5f * screen.x, (1 - y) * 0.5f * screen.y), IM_COL32(255, 255, 200, 230), text.c_str());
        }
    }
}

} // namespace game
