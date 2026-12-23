// What one sees through a portal shrine (D-R24): picks the opening that is active, has the land around its target read in
// the background and hands both to the renderer. Only one portal is active at a time.
#include "Game.hpp"

#include "core/Log.hpp"
#include "core/Profiler.hpp"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>

namespace game {

namespace {
// Opening of a shrine: middle above its base, half width and height (m), round arch on top or square.
struct Opening {
    float middle;
    vec2 half;
    bool arch;
};
Opening openingOf(const player::ShrineSite& s) {
    if (s.model.empty()) return {2.85f, {1.42f, 2.56f}, true}; // shrines of the world: uw_portal_shrine (D-U9)
    return {1.45f, {0.7f, 1.15f}, false};                      // items.json "shrine", the placeholder
}
constexpr double LOAD_RANGE = 80.0, OPEN_RANGE = 30.0; // m
vec2 facing(float yaw) { return {std::sin(yaw), -std::cos(yaw)}; }
} // namespace

void Game::updatePortalView(const dvec3& eye, float dt) {
    PortalView& v = portalView_;
    const double vs = voxelSize_;
    if (v.pending.valid() && v.pending.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        auto land = v.pending.get();
        if (v.pendingFor == v.to) {
            v.land = std::move(land);
            const auto mid = std::bit_cast<float>(v.land->cells[2 * (FarView::NEAR / 2 + FarView::NEAR / 2 * FarView::NEAR)]);
            log::info("Portalblick {} -> {}: {}, Boden {:+.1f} m, {:+.1f} Grad, Schneegrenze {:+.0f} m, Bodenfarbe {:.2f} {:.2f} {:.2f}", v.from, v.to,
                      v.land->kind == FarView::Kind::Land ? "Land" : v.land->kind == FarView::Kind::Cave ? "Hoehle" : "Wasser", mid, v.land->temperature, v.land->snowLine, v.land->landColor.r,
                      v.land->landColor.g, v.land->landColor.b);
        }
    }
    // The nearest shrine and where it leads: the last journey, else its first open connection.
    std::string from, to;
    double dist = 1e9;
    if (v.enabled)
        if (const auto* s = nearestShrine(eye, LOAD_RANGE / vs)) {
            from = s->site.name;
            dist = glm::length(s->site.pos - eye) * vs;
            const auto last = v.choice.find(from);
            for (const auto& d : shrines_.destinations(from)) {
                if (d.state != player::LinkState::Open) continue;
                if (to.empty() || (last != v.choice.end() && last->second == d.name)) to = d.name;
            }
            if (v.test) to = v.test->name;
        }
    const bool change = from != v.from || to != v.to;
    // A cave has no height field to show until its voxels are there.
    const bool ready = v.land && (v.land->kind != FarView::Kind::Cave || !v.voxels || (v.scene && v.shown == v.land && v.scene->settled()));
    const bool show = !change && !to.empty() && ready && dist < OPEN_RANGE;
    v.open = std::clamp(v.open + (show ? dt / 1.6f : -dt / 0.5f), 0.0f, 1.0f);
    if (change && (v.open <= 0.0f || from != v.from)) {
        v.from = from;
        if (const auto* s = from.empty() ? nullptr : shrines_.known(from)) {
            const auto w = generator_->waterAt(s->site.pos.x, s->site.pos.z);
            v.sunken = w.water > w.height && static_cast<double>(w.water) > s->site.pos.y + 0.5 / vs;
        }
        if (to != v.to) v.land = nullptr;
        v.to = to;
        v.open = 0.0f;
    }
    if (!v.to.empty() && !v.land && !v.pending.valid())
        if (const auto* s = v.test ? nullptr : shrines_.find(v.to); s || v.test) {
            v.target = v.test ? *v.test : s->site;
            auto task = std::make_shared<std::packaged_task<std::shared_ptr<const FarView>()>>(
                [gen = generator_.get(), place = v.target.pos, phase = renderer_.yearPhase] {
                    VOX_PROFILE_SCOPE("Portalblick");
                    return std::make_shared<const FarView>(FarView::build(*gen, place, phase));
                });
            v.pending = task->get_future();
            v.pendingFor = v.to;
            jobs_->submit(500.0f, [task] { (*task)(); }, "Portalblick");
        }
    renderer_.setPortalView(v.land);
    // The place itself as voxels (D-R26), generated after the land is known.
    const bool wanted = v.voxels && v.land && v.land->kind != FarView::Kind::Water && !v.to.empty();
    if (wanted && !v.scene) v.scene = std::make_unique<PortalScene>(*jobs_, gpuWorld_);
    if (v.scene) {
        if (wanted && v.shown != v.land) v.scene->show(*generator_, v.target.pos, facing(v.target.yaw));
        else if (!wanted && v.scene->shown()) v.scene->clear();
        v.shown = wanted ? v.land : nullptr;
        v.scene->update();
    }
}

void Game::writePortal(FrameUniforms& u, i64vec3 origin) const {
    const PortalView& v = portalView_;
    const float s = v.warpTest >= 0.0f ? v.warpTest : transitVeil();
    u.portalInfo = vec4(0.0f, 0.0f, 0.0f, s * s * (3.0f - 2.0f * s));
    const auto* from = v.to.empty() ? nullptr : shrines_.known(v.from);
    if (!from) return;
    const float vs = voxelSize_;
    const vec2 a = facing(from->site.yaw), b = facing(v.target.yaw);
    const bool scene = v.scene && v.scene->shown();
    u.portalInfo.x = v.land && v.land->kind == FarView::Kind::Land ? 2.0f : v.land && v.land->kind == FarView::Kind::Cave && scene ? 3.0f : 1.0f;
    u.portalOrigin = ivec4(0);
    if (scene) {
        u.portalOrigin = ivec4(ivec3(v.scene->origin()), static_cast<int>(gpuWorld_.portalSlots()));
        for (int i = 0; i < PortalScene::LEVELS; ++i) u.portalBox[i] = ivec4(v.scene->boxMin(i), 0);
        u.portalPlace = vec4(v.scene->placeRel(), 0.0f);
    }
    const Opening o = openingOf(from->site);
    u.portalInfo.y = v.open;
    u.portalInfo.z = o.arch ? 1.0f : 0.0f;
    u.portalPos = vec4(vec3(from->site.pos + dvec3(0.0, o.middle / vs, 0.0) - dvec3(origin)), 0.0f);
    u.portalAxis = vec4(a, o.half / vs);
    if (!v.land) return;
    // Cold air, flakes and rime where the target lies in frost (D-R25).
    if (v.land->kind == FarView::Kind::Land && !v.sunken)
        u.portalPos.w = v.cold * v.open * (1.0f - glm::smoothstep(-3.0f, 1.0f, v.land->temperature));
    // Walking in against the front of one shrine means stepping out along the front of the other.
    // From behind as well: whoever travels always arrives in front of the target (updateShrines).
    const float side = glm::dot(vec2(u.camPos.x - u.portalPos.x, u.camPos.z - u.portalPos.z), a) < 0.0f ? -1.0f : 1.0f;
    u.portalMap = vec4(-side * glm::dot(a, b), side * (a.y * b.x - a.x * b.y), o.middle, v.land->snowLine);
    u.portalGrid = vec4(v.land->nearCorner, v.land->farCorner);
}

} // namespace game
