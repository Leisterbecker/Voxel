// Storm damage in the game (D-W58): the gusts at the player feed the StormWatch, a job finds the chunks a blow changes, then the
// generator and the world switch over. Console command. Which trees fall: engine/world/Windthrow.cpp.
#include "Components.hpp"
#include "Game.hpp"
#include "core/Log.hpp"
#include "core/Profiler.hpp"

#include <algorithm>
#include <cmath>
#include <future>
#include <map>

namespace game {

using namespace vox;

static constexpr double STORM_MARGIN = 640.0; // voxels

StormWatch::Now Game::stormNow() {
    const Transform& tr = registry_.get<Transform>(player_);
    const dvec3 p = tr.position * static_cast<double>(voxelSize_);
    const AtmosphereState& a = weather_.state();
    StormWatch::Now n;
    n.hours = weather_.gameTime(hour_);
    n.gust = a.windSpeed * (1.0f + a.windGust);
    n.windDir = a.windDir, n.seaRise = a.seaRise;
    n.at = dvec2(p.x, p.z), n.view = vec2(std::sin(tr.yaw), -std::cos(tr.yaw));
    return n;
}

std::shared_ptr<const std::unordered_set<u64>> Game::stormGuards() const {
    auto out = std::make_shared<std::unordered_set<u64>>();
    static_assert(StormBlow::GUARD_CELL == CHUNK_SIZE);
    for (const auto& [key, m] : world_->modifiedChunks()) out->insert(StormBlow::guardKey(key.x, key.z));
    return out;
}

void Game::updateStormDamage(float dt) {
    const auto guards = [this] { return stormGuards(); };
    // Pictures and scripts have storms only by command, like all that takes its time.
    if (timeRuns_ && animTime_ < 0.0f && !scripted_) {
        StormWatch::Now now = stormNow();
        if (WeatherSim* sim = weather_.simulation(); sim && weather_.source() == WeatherController::Source::Simulation)
            for (double t = stormWatch_.skipped(now.hours); t < now.hours && now.hours - t < 72.0; t += 0.2) now.slept = std::max(now.slept, sim->gustAt(t));
        if (stormWatch_.update(dt, now, voxelSize_, guards))
            log::info("Sturm: {:.0f} m/s in den Boeen, {} Schlaege gemerkt", std::max(now.gust, now.slept), stormWatch_.state()->blows.size());
    }
    if (animTime_ < 0.0f && !scripted_) { // a tornado draws its lane, also while the clock stands still (D-W60)
        const WindField::Vortex v = tornado_.vortex();
        StormWatch::Funnel funnel;
        if (tornado_.alive() && tornado_.look().water < 0.5f) funnel = {v.center, v.radius, v.speed};
        if (stormWatch_.whirl(dt, funnel, stormNow(), voxelSize_, guards) && stormWatch_.laneBegins()) log::info("Wirbelsturm: reisst eine Schneise ab {:.0f} {:.0f}", v.center.x, v.center.y);
        const double vs = voxelSize_;
        if (std::abs(funnel.speed) > stormWatch_.params.laneWind.x && stormWatch_.params.lane > 0.0f && treeFalls_.rng.uniform() < 1.6f * dt && tornadoGround(v.center).open < 0.5f) {
            const float az = treeFalls_.rng.range(0.0f, 6.28f), kind = treeFalls_.rng.uniform();
            treeNoise(kind < 0.5f ? "tree.crack" : kind < 0.8f ? "tree.crash" : "tree.roots", dvec3(v.center.x + std::cos(az) * v.radius, tornado_.look().foot.y + 3.0, v.center.y + std::sin(az) * v.radius) / vs,
                      treeFalls_.rng.range(0.5f, 1.0f), treeFalls_.rng.range(0.8f, 1.15f));
        }
    }
    if (stormPending_.valid() && stormPending_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const auto lists = stormPending_.get();
        const dvec3 now = registry_.get<Transform>(player_).position;
        if (std::max(std::abs(now.x - stormAt_.x), std::abs(now.z - stormAt_.y)) > STORM_MARGIN) { // travelled since: look around there
            stormComing_ = nullptr;
            return;
        }
        generator_->setStorm(stormComing_);
        for (int l = 0; l < WorldGenerator::STORM_LEVELS; ++l) world_->remake(l, lists[l], stormComing_->version);
        stormComing_ = nullptr;
        treeWind_.lookAgain(); // the fallen no longer sway
    }
    const std::shared_ptr<const StormDamage> want = stormWatch_.state(), have = generator_->storm();
    if (stormPending_.valid() || !want || (have && have->version == want->version) || !world_->sandSettled()) return;
    if (seekLaneFalls(have, want)) return; // D-W61: first those that fall before the eyes
    stormComing_ = want;
    const dvec3 p = registry_.get<Transform>(player_).position;
    std::array<double, WorldGenerator::STORM_LEVELS> reach;
    stormAt_ = dvec2(p.x, p.z);
    for (int l = 0; l < WorldGenerator::STORM_LEVELS; ++l) // more than the box, for the way until the job is done
        reach[l] = static_cast<double>((std::max(worldSettings_.grid.x, worldSettings_.grid.z) / 2 + worldSettings_.hysteresis + 1) * (CHUNK_SIZE << l)) + STORM_MARGIN;
    auto task = std::make_shared<std::packaged_task<std::array<std::vector<i64vec3>, WorldGenerator::STORM_LEVELS>()>>(
        [gen = generator_.get(), have, want, p, reach] {
            VOX_PROFILE_SCOPE("Sturmschaeden");
            static const StormDamage NONE;
            return gen->stormChanges(have ? *have : NONE, *want, dvec2(p.x, p.z), reach);
        });
    stormPending_ = task->get_future();
    jobs_->submit(300.0f, [task] { (*task)(); }, "Sturmschaeden");
}

void Game::registerStormCommands() {
    Console& c = *console_;
    c.addCommand("stormdamage", "stormdamage [<staerke 0..1> [windrichtung] [alter 0..8] | clear | topple [hold <s>] | fall | lane [entfernung_m [richtung_grad [alter]]]]",
                 "Sturmschaeden (D-W58): was hier liegt; mit Staerke sofort einen Sturm hinterlassen (0.1 = Gewittersturm, 1 = Hurrikan; Richtung in Grad, in die der Wind weht; Alter 1 = welk, 2 = kahl, 3 bis 8 = der Wald waechst nach, D-W62); topple wirft jetzt einen Baum in der Naehe um (D-W59), hold haelt ihn nach s Sekunden an, fall laesst ihn weiterfallen; lane zieht die Schneise eines Wirbelsturms quer vor dem Spieler (D-W60)",
                 [this](const Console::Args& a) {
                     const auto guards = [this] { return stormGuards(); };
                     if (a.size() > 1 && a[1] == "clear") return stormWatch_.clear(), log::info("Sturmschaeden: weggeraeumt");
                     if (a.size() > 1 && a[1] == "fall") return treeFalls_.hold.reset();
                     if (a.size() > 1 && a[1] == "lane") {
                         const StormWatch::Now now = stormNow();
                         const double away = a.size() > 2 ? std::stod(a[2]) : 60.0;
                         const float dir = a.size() > 3 ? glm::radians(std::stof(a[3])) : std::atan2(now.view.x, -now.view.y) + 1.5708f;
                         stormWatch_.drawLane(now.at + dvec2(now.view) * away, std::atan2(-std::cos(dir), std::sin(dir)), 2400.0f, 1.3f * 0.5f * (tornado_.params.radius.x + tornado_.params.radius.y), now, voxelSize_, guards);
                         if (a.size() > 4) stormWatch_.grown(std::stoi(a[4]));
                         return log::info("Sturmschaeden: Schneise {:.0f} m voraus gezogen, die Welt folgt", away);
                     }
                     if (a.size() > 1 && a[1] == "topple") {
                         if (treeFalls_.busy() && a.size() > 3 && a[2] == "hold") { // the same one, further on
                             treeFalls_.hold = std::stof(a[3]);
                             return;
                         }
                         if (treeFalls_.busy()) return log::info("Baumsturz: einer faellt schon");
                         if (!stormWatch_.state() || stormWatch_.state()->gale() < 0) stormWatch_.strike(0.6f, stormNow(), 0, voxelSize_, guards, true);
                         treeFalls_.forced = true, treeFalls_.hold.reset();
                         if (a.size() > 3 && a[2] == "hold") treeFalls_.hold = std::stof(a[3]);
                         return;
                     }
                     if (a.size() > 1) {
                         StormWatch::Now now = stormNow();
                         if (a.size() > 2) now.windDir = std::stof(a[2]);
                         stormWatch_.strike(std::stof(a[1]), now, a.size() > 3 ? std::stoi(a[3]) : 0, voxelSize_, guards);
                         return log::info("Sturmschaeden: Sturm der Staerke {} hinterlassen, die Welt folgt", a[1]);
                     }
                     const dvec3 p = registry_.get<Transform>(player_).position;
                     const double vs = voxelSize_;
                     auto all = generator_->stormWrecksNear(p, 150.0 / vs);
                     const auto s = generator_->storm();
                     log::info("Sturmschaeden: {} Schlaege aus {} Stuermen gemerkt, Boeen hier {:.0f} m/s (ab {:.0f} fallen Baeume)", s ? s->blows.size() : 0, stormWatch_.storms(), stormNow().gust, stormWatch_.params.gust.x);
                     std::map<std::string, int> kinds;
                     for (const auto& w : all) kinds[w.kind]++;
                     for (const auto& [k, n] : kinds) log::info("  {}: {} im Umkreis von 150 m", k, n);
                     std::sort(all.begin(), all.end(), [&](const auto& u, const auto& v) { return glm::length(u.at - p) < glm::length(v.at - p); });
                     for (size_t i = 0; i < std::min<size_t>(all.size(), 5); ++i)
                         log::info("  {} {} ({:.0f} m) bei {:.0f} {:.0f} {:.0f}, {:.0f} m entfernt", structures_->get(all[i].structure).id, all[i].kind, all[i].length, all[i].at.x * vs, all[i].at.y * vs, all[i].at.z * vs, glm::length(all[i].at - p) * vs);
                 });
    c.bindFloat("tornado.lane", "Wirbelstuerme reissen Schneisen in den Wald (0 = nein, D-W60)", stormWatch_.params.lane, 0.0f, 1.0f);
    c.bindFloat("stormdamage.topple", "Baeume stuerzen im Sturm sichtbar um: Haeufigkeit (0 = nie, D-W59)", treeFalls_.params.strength, 0.0f, 10.0f);
    c.bindFloat("stormdamage.strength", "Sturmschaeden: Staerke (0 = keine neuen, D-W58)", stormWatch_.params.strength, 0.0f, 2.0f);
}

} // namespace game
