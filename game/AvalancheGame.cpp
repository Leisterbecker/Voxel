// Avalanches in the game (D-W50): the search for a slope as a job, the look for the shaders, the player in its way, the
// console. The avalanche itself: world/Avalanche.
#include "Game.hpp"

#include "core/Log.hpp"
#include "core/Profiler.hpp"
#include "world/FarField.hpp"

#include <algorithm>
#include <cmath>

namespace game {

using namespace vox;

void Game::updateAvalanche(float dt, float gameHours) {
    const AtmosphereState& w = weather_.state();
    const dvec3 p = registry_.get<Transform>(player_).position * static_cast<double>(voxelSize_);
    Avalanche::Conditions c;
    c.cover = w.snowCover;
    c.snowLine = w.snowLine + climateDatum_;
    c.snowLineWidth = sky_.precipitation().snowLineWidth;
    c.snowLineCover = w.snowLineCover;
    c.snowfall = std::max(w.rain, w.snow);
    c.wind = w.windSpeed;
    c.temperature = placeAir_.temperature;
    c.simulated = weather_.source() == WeatherController::Source::Simulation;
    const u32 before = avalanche_.count();
    avalanche_.update(dt, gameHours, c, p, [this](dvec2 observer, Avalanche::CoverFn cover, u64 seed) {
        Avalanche::Terrain land;
        const WorldGenerator* gen = generator_.get();
        const MaterialRegistry* mats = materials_.get();
        const double vs = voxelSize_;
        land.cells = [gen, mats, vs](dvec2 corner, int n, float spacing, Avalanche::Cell* out) {
            std::vector<FarSample> s(static_cast<size_t>(n) * static_cast<size_t>(n));
            const int step = std::max(static_cast<int>(std::lround(spacing / vs)), 1);
            gen->farGrid(static_cast<i64>(std::floor(corner.x / vs)), static_cast<i64>(std::floor(corner.y / vs)), n, step, s.data());
            for (size_t i = 0; i < s.size(); ++i) out[i] = {s[i].height * static_cast<float>(vs), s[i].trees, mats->isLiquid(s[i].ground)};
        };
        land.exact = [gen, vs](dvec2 xz) { return static_cast<float>(gen->climateAt(xz.x / vs, xz.y / vs).height * vs); };
        auto task = std::make_shared<std::packaged_task<std::optional<Avalanche::Path>()>>([=, params = avalanche_.params] {
            VOX_PROFILE_SCOPE("Lawinenhang");
            return Avalanche::find(params, land, observer, cover, seed);
        });
        auto result = task->get_future();
        jobs_->submit(200.0f, [task] { (*task)(); }, "Lawinenhang");
        return result;
    });
    if (avalanche_.count() != before) { // a slab has just cracked
        const auto& path = avalanche_.path();
        const dvec3 at = path.nodes.front().position;
        log::info("Lawine: bricht bei {:.0f} {:.0f} {:.0f} los, {:.0f} m entfernt, {:.0f} m tief, {:.0f} m lang, {:.0f} s", at.x, at.y, at.z, glm::length(at - p), path.drop,
                  path.length(), path.duration());
        if (survivalMode() && !registry_.get<PlayerControl>(player_).flying && avalanche_.reaches(p) > 0.0f)
            interaction_.notify("Über dir bricht der Schnee ab – weg aus der Bahn!", 6.0f);
        carriedHarm_ = 0.0f;
    }
    weatherEnvironment_.setAvalanche(avalanche_.roar(), avalanche_.front(), avalanche_.alive() ? avalanche_.path().nodes.front().position : dvec3(0.0), avalanche_.alive() && avalanche_.running() <= 0.0f);
}

// The flowing snow takes the player along; only in survival mode and with both feet on the ground (D-W50).
void Game::applyAvalanche() {
    avalancheGrip_ = 0.0f;
    const auto& pc = registry_.get<PlayerControl>(player_);
    if (!survivalMode() || pc.flying || pc.noclip || registry_.get<player::Vitals>(player_).dying()) return;
    const Avalanche::Grip g = avalanche_.gripAt(registry_.get<Transform>(player_).position * static_cast<double>(voxelSize_));
    if (g.force <= 0.01f) return;
    auto& loco = registry_.get<Locomotion>(player_);
    loco.wish = loco.wish * static_cast<double>(1.0f - g.force) + dvec3(g.velocity.x, 0.0, g.velocity.z);
    if (g.force > 0.3f) loco.jump = false;
    avalancheGrip_ = g.force;
}

void Game::avalancheUniforms(FrameUniforms& u, const i64vec3& origin) const {
    if (!avalanche_.alive() || avalanche_.params.strength <= 0.0f) return;
    const auto& nodes = avalanche_.path().nodes;
    const dvec3 o = dvec3(origin) * static_cast<double>(voxelSize_);
    const float T = avalanche_.running(), settle = avalanche_.params.settle;
    const int count = static_cast<int>(nodes.size());
    vec2 lo(1e30f), hi(-1e30f);
    float front = 0.0f, most = 0.0f;
    int first = count, last = 0;
    for (int i = 0; i < count; ++i) {
        const Avalanche::Node& n = nodes[static_cast<size_t>(i)];
        const vec3 r(n.position - o);
        u.avalancheNodes[i] = vec4(r, n.half);
        u.avalancheRun[i] = vec4(n.along, n.arrival, n.speed, avalanche_.params.heap);
        lo = glm::min(lo, vec2(r.x, r.z) - 1.5f * n.half);
        hi = glm::max(hi, vec2(r.x, r.z) + 1.5f * n.half);
        most = std::max(most, n.half);
        if (n.arrival <= T) front = n.along, last = std::max(last, i);
        if (T - n.arrival < 6.0f * settle) first = std::min(first, i);
    }
    if (T > 0.0f && last + 1 < count) { // between two nodes
        const Avalanche::Node &a = nodes[static_cast<size_t>(last)], &b = nodes[static_cast<size_t>(last) + 1];
        front = glm::mix(a.along, b.along, std::clamp((T - a.arrival) / std::max(b.arrival - a.arrival, 1e-3f), 0.0f, 1.0f));
    }
    u.avalancheInfo = vec4(static_cast<float>(count), T, avalanche_.marks(), front);
    const float around = T > 0.0f && T < avalanche_.path().duration() + 6.0f * settle ? 120.0f : 5.0f; // the shadow of the cloud, too
    u.avalancheMarkBox = vec4(lo - around, hi + around);
    first = std::max(first - 1, 0);
    last = std::min(last + 3, count - 1);
    const bool cloud = T > 0.0f && first < last;
    u.avalancheLook = vec4(settle, cloud ? avalanche_.params.strength : 0.0f, avalanche_.path().length(), std::max(avalanche_.params.crack, 0.01f));
    if (!cloud) return;
    vec3 bl(1e30f), bh(-1e30f);
    for (int i = first; i <= last; ++i) {
        bl = glm::min(bl, vec3(u.avalancheNodes[i]));
        bh = glm::max(bh, vec3(u.avalancheNodes[i]));
    }
    const float side = 2.6f * most + 30.0f;
    u.avalancheBoxMin = vec4(bl - vec3(side, 25.0f, side), static_cast<float>(first));
    u.avalancheBoxMax = vec4(bh + vec3(side, 90.0f, side), static_cast<float>(last));
}

void Game::registerAvalancheCommands() {
    auto& c = *console_;
    c.addCommand("avalanche", "avalanche [now | hold <s> | end]",
                 "Lawine (D-W50): now sucht einen Hang in der Naehe, hold haelt sie s Sekunden nach dem Losbrechen an (negativ: Riss), ohne Angabe Zustand",
                 [this](const Console::Args& a) {
                     if (a.size() > 1 && a[1] == "end") avalanche_.end();
                     else if (a.size() > 1 && a[1] == "now") avalanche_.request();
                     else if (a.size() > 2 && a[1] == "hold") {
                         if (avalanche_.alive()) avalanche_.hold(std::stof(a[2]));
                         else avalanche_.request(std::stof(a[2]));
                     }
                     if (!avalanche_.alive()) {
                         log::info("Lawine: keine{}, Gefahr {:.2f}", avalanche_.searching() ? " (sucht einen Hang)" : "", avalanche_.danger());
                         return;
                     }
                     const dvec3 f = avalanche_.front(), p = registry_.get<Transform>(player_).position * static_cast<double>(voxelSize_);
                     log::info("Lawine: Front bei {:.0f} {:.0f} {:.0f}, {:.0f} m entfernt, {:.0f} m/s, {:.1f} von {:.0f} s, Spuren {:.2f}, Gefahr {:.2f}", f.x, f.y, f.z, glm::length(f - p),
                               avalanche_.frontSpeed(), avalanche_.running(), avalanche_.path().duration(), avalanche_.marks(), avalanche_.danger());
                 });
    c.bindFloat("avalanche.strength", "Lawinen (0 = keine, D-W50)", avalanche_.params.strength, 0.0f, 3.0f);
    c.bindFloat("avalanche.perHour", "Lawinen je Spielstunde bei voller Gefahr (D-W50)", avalanche_.params.perHour, 0.0f, 20.0f);
}

} // namespace game
