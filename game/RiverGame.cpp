// Currents in the game (D-W52): they take the player along, carry driftwood by and show on the water.
#include "Components.hpp"
#include "Game.hpp"
#include "core/Log.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>

namespace game {

void Game::initRiver() {
    riverDrift_.bind(*materials_, [this](const VoxelModel& m) {
        return renderer_.voxelModelCount() >= Renderer::MAX_INSTANCE_MODELS ? -1 : static_cast<int>(renderer_.registerVoxelModel(m));
    });
}

// Before the physics step: water around the player and what it does to them.
void Game::updateCurrent() {
    auto& loco = registry_.get<Locomotion>(player_);
    const auto& body = registry_.get<CharacterBody>(player_);
    const auto& pc = registry_.get<PlayerControl>(player_);
    loco.current = dvec2(0.0);
    riverHere_ = {};
    if (pc.flying || pc.noclip || riverFlow_.params.pull <= 0.0f) return;
    // Height of the water over the feet; plants that stand in it are part of it.
    int deep = 0;
    for (int k = 0, most = static_cast<int>(1.6f / voxelSize_); k < most; ++k) {
        const MaterialId m = world_->voxel(floorToVoxel(body.position + dvec3(0.0, 0.5 + k, 0.0)));
        if (materials_->isWater(m)) deep = k + 1;
        else if (m == AIR) break;
    }
    if (!deep) return;
    // Pools and rivers in caves below have nothing to do with the one on the surface.
    const auto here = generator_->climateAt(body.position.x, body.position.z);
    if (body.position.y < static_cast<double>(here.height) - 1.5 / voxelSize_) riverHere_.flow = generator_->caveCurrentAt(body.position); // D-H40
    else if (here.waterKind == 0 || body.position.y > static_cast<double>(here.water) + 0.5 / voxelSize_) return;
    else riverHere_.flow = generator_->currentAt(body.position.x, body.position.z);
    riverHere_.depth = static_cast<float>(deep) * voxelSize_;
    riverHere_.grip = riverFlow_.grip(riverHere_.depth, glm::length(riverHere_.flow), body.inLiquid && !body.onGround);
    loco.current = dvec2(riverHere_.flow * riverHere_.grip);
}

// The map of the current for the water surface, and what floats on it.
void Game::updateRiver(const dvec3& eye, float dt) {
    const WorldGenerator* gen = generator_.get();
    const double vs = voxelSize_;
    const auto submit = [this](std::function<void()> job) { jobs_->submit(850.0f, std::move(job), "Stroemung"); };
    const bool cave = caveAir_.biome >= 0;
    if (cave) { // its brooks and rivers (D-H40), gathered by the job
        auto brooks = std::make_shared<std::optional<std::vector<CaveForm>>>();
        riverFlow_.update(dvec2(eye.x, eye.z) * vs, 0.0f, [gen, vs, eye, brooks](double x, double z) {
            if (!*brooks) *brooks = gen->caveBrooksNear(eye, 0.75 * RiverFlow::SIZE * RiverFlow::CELL / vs, 30.0 / vs);
            return gen->caveCurrentAt(**brooks, dvec3(x / vs, eye.y, z / vs));
        }, submit, eye.y * vs);
    } else riverFlow_.update(dvec2(eye.x, eye.z) * vs, gen->waterStage(), [gen, vs](double x, double z) { return gen->currentAt(x / vs, z / vs); }, submit);
    renderer_.riverFlow = &riverFlow_;

    const AtmosphereState& w = weather_.state();
    const bool still = !options_.screenshot.empty() || scripted_; // pictures stay the same unless they ask for it
    RiverDrift::Scene s;
    s.observer = eye;
    s.flood = gen->waterStage();
    if (const WeatherSim* sim = weather_.simulation(); sim && sim->loaded() && weather_.source() == WeatherController::Source::Simulation) {
        const Phenology ph = sim->phenology(sim->time(), static_cast<float>(eye.y * vs) - climateDatum_);
        s.leaves = std::clamp(0.15f + 1.2f * ph.autumn * (1.0f - 0.8f * std::max(ph.litterAge - 0.3f, 0.0f)), 0.0f, 1.0f);
    }
    // Ice on still water that is too thin to hold and melts: floes from the calm bays. A frozen river carries nothing.
    const float ice = w.ice, frozen = world_->iceThickness(materials_->find("water_flow"), eye.y);
    s.floes = frozen > 0.0f ? 0.0f : glm::smoothstep(0.01f, 0.05f, ice) * glm::smoothstep(-3.0f, 1.0f, w.temperature);
    const auto map = riverFlow_.map();
    s.amount = cave || frozen > 0.0f || (still && !driftForced_) || !map || map->strongest < 0.15f ? 0.0f : riverFlow_.params.drift;
    riverDrift_.update(std::min(dt, 0.1f), s, *world_, *materials_, [gen](double x, double z) { return gen->currentAt(x, z); },
                       [gen](double x, double z) { return static_cast<double>(gen->climateAt(x, z).water); }, voxelSize_);
}

void Game::registerRiverCommands() {
    auto& c = *console_;
    c.addCommand("current", "current [x z]", "Stroemung (D-W52) hier oder an einem Ort: Tempo, Richtung, wie viel davon den Spieler mitnimmt", [this](const Console::Args& a) {
        const dvec3 p = registry_.get<Transform>(player_).position * static_cast<double>(voxelSize_);
        const dvec2 at = a.size() > 2 ? dvec2(std::stod(a[1]), std::stod(a[2])) : dvec2(p.x, p.z);
        const bool cave = a.size() <= 2 && caveAir_.biome >= 0; // the nearest water beside the player counts there (D-H40)
        const vec2 v = cave ? generator_->caveCurrentAt(generator_->caveBrooksNear(p / static_cast<double>(voxelSize_), 40.0, 120.0), p / static_cast<double>(voxelSize_)) : generator_->currentAt(at.x / voxelSize_, at.y / voxelSize_);
        log::info("Stroemung bei {:.0f} {:.0f}: {:.2f} m/s nach {:.0f} Grad, Pegel {:+.1f} m | Spieler: {:.1f} m Wasser, Anteil {:.2f} | Treibgut {} Stueck", at.x, at.y, glm::length(v),
                  std::fmod(glm::degrees(std::atan2(v.x, -v.y)) + 360.0f, 360.0f), generator_->waterStage(), riverHere_.depth, riverHere_.grip, riverDrift_.count());
    });
    c.addCommand("drift", "drift [now | end]", "Treibgut auf Baechen und Fluessen (D-W52): now setzt es sofort aus, auch in Skripten", [this](const Console::Args& a) {
        if (a.size() > 1 && a[1] == "now") driftForced_ = true, riverDrift_.clear(), riverDrift_.fill();
        else if (a.size() > 1 && a[1] == "end") driftForced_ = false, riverDrift_.clear();
        log::info("Treibgut: {} Stueck, Modelle im Renderer {} von {}", riverDrift_.count(), renderer_.voxelModelCount(), Renderer::MAX_INSTANCE_MODELS);
    });
    c.bindFloat("current.pull", "Stroemung nimmt den Spieler mit (0 = nicht, D-W52)", riverFlow_.params.pull, 0.0f, 3.0f);
    c.bindFloat("current.look", "Fliessendes Wasser sichtbar (0 = glatt, D-W52)", riverFlow_.params.look, 0.0f, 2.0f);
    c.bindFloat("current.drift", "Menge des Treibguts (0 = keins, D-W52)", riverFlow_.params.drift, 0.0f, 4.0f);
}

} // namespace game
