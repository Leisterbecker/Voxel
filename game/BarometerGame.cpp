// Weather glass one can build (D-W53), see Barometer.hpp. The forecast itself comes from world/WeatherForecast.
#include "Barometer.hpp"
#include "Game.hpp"

#include "core/Log.hpp"
#include "core/Paths.hpp"
#include "world/WeatherForecast.hpp"
#include "world/WeatherSim.hpp"

#include <imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <format>

namespace game {

using namespace vox;

namespace {
constexpr u32 INSTANCE_ID = 0xFFFC0000u;
}

void BarometerRules::load(const nlohmann::json& j) {
    cost.clear();
    for (const auto& [item, n] : j.at("cost").items()) cost.emplace_back(item, n.get<int>());
    stand = j.value("stand", stand);
    glasses = j.value("glasses", glasses);
    glassHeight = j.value("glassHeight", glassHeight);
    if (j.contains("pressure")) range = vec2(j.at("pressure").at(0).get<float>(), j.at("pressure").at(1).get<float>());
}

int BarometerRules::level(float pressure) const {
    const int n = static_cast<int>(glasses.size());
    const float f = (range.y - pressure) / std::max(range.y - range.x, 1.0f); // 0 = high pressure
    return std::clamp(static_cast<int>(std::lround(f * static_cast<float>(n - 1))), 0, std::max(n - 1, 0));
}

void Game::initBarometer() {
    try {
        const auto j = nlohmann::json::parse(paths::readText(paths::asset("survival.json")), nullptr, true, true);
        if (j.contains("barometer")) barometerRules_.load(j.at("barometer"));
    } catch (const std::exception& e) {
        log::error("survival.json: barometer: {}", e.what());
    }
    console_->addCommand("barometer", "barometer [build | read]", "Wetterglas (D-W53): vor dem Spieler bauen (im Ueberleben aus Holz und Sand) oder das naechste ablesen",
                         [this](const std::vector<std::string>& a) {
                             if (a.size() > 1 && a[1] == "build") buildBarometer();
                             const dvec3 p = registry_.get<Transform>(player_).position;
                             entt::entity nearest = entt::null;
                             double best = 1e30;
                             for (auto [e, tr, b] : registry_.view<Transform, Barometer>().each()) {
                                 if (const double d = glm::distance(tr.position, p); d < best) best = d, nearest = e;
                                 log::info("  Wetterglas {} bei ({:.1f}, {:.1f}, {:.1f}) m", b.id, tr.position.x * voxelSize_, tr.position.y * voxelSize_, tr.position.z * voxelSize_);
                             }
                             if (a.size() > 1 && a[1] == "read" && nearest != entt::null) readBarometer(nearest);
                         });
}

bool Game::canBuildBarometer() const {
    const auto& inv = registry_.get<player::Inventory>(player_);
    return std::all_of(barometerRules_.cost.begin(), barometerRules_.cost.end(), [&](const auto& c) { return inv.count(c.first) >= c.second; });
}

// "12 Holz, 20 Sand", with what one has if `have`.
std::string Game::barometerCost(bool have) const {
    const auto& inv = registry_.get<player::Inventory>(player_);
    std::string s;
    for (const auto& [item, n] : barometerRules_.cost) {
        const player::ItemDef* d = items_.find(item);
        s += std::format("{}{} {}", s.empty() ? "" : ", ", n, d ? d->name : item);
        if (have) s += std::format(" (du hast {})", inv.count(item));
    }
    return s;
}

bool Game::buildBarometer() {
    if (survivalMode() && !canBuildBarometer()) {
        interaction_.notify(std::format("Für ein Wetterglas brauchst du {}.", barometerCost(true)));
        return false;
    }
    const double vs = voxelSize_;
    const auto& tr = registry_.get<Transform>(player_);
    const dvec3 fwd(std::sin(tr.yaw), 0.0, -std::cos(tr.yaw));
    const auto base = groundAhead(1.5);
    if (!base || materials_->isLiquid(world_->voxel(i64vec3(glm::floor(*base + dvec3(0.0, 0.5, 0.0)))))) {
        interaction_.notify("Hier ist kein fester Boden für ein Wetterglas.");
        return false;
    }
    for (double h = 0.4; h < 1.3; h += 0.2)
        if (world_->blocks(i64vec3(glm::floor(*base + dvec3(0.0, h / vs, 0.0))))) {
            interaction_.notify("Hier ist zu wenig Platz für ein Wetterglas.");
            return false;
        }
    clearPlants(*base, 0.45, 1.4);
    if (survivalMode())
        for (const auto& [item, n] : barometerRules_.cost) registry_.get<player::Inventory>(player_).remove(item, n);
    const entt::entity e = registry_.create();
    registry_.emplace<Transform>(e).position = *base;
    auto& b = registry_.emplace<Barometer>(e);
    b.id = nextBarometerId_++;
    b.yaw = tr.yaw;
    player::Usable u;
    u.label = "Wetterglas";
    u.verb = "ablesen";
    u.center = vec3(0.0f, 0.75f, 0.0f);
    u.halfExtent = vec3(0.25f, 0.6f, 0.25f);
    u.onUse = [this](entt::entity self, player::UseContext&) { readBarometer(self); };
    registry_.emplace<player::Usable>(e, std::move(u));
    interaction_.notify("Das Wetterglas steht. Steigt das Wasser im Rohr, wird das Wetter schlechter.", 5.0f);
    log::info("Wetterglas {} bei ({:.1f}, {:.1f}, {:.1f}) m", b.id, base->x * vs, base->y * vs, base->z * vs);
    return true;
}

void Game::readBarometer(entt::entity self) {
    menu_.open("Wetterglas", [this, self] {
        std::vector<player::MenuEntry> out;
        if (!registry_.valid(self)) return out;
        const WeatherSim* sim = weather_.simulation();
        if (sim && sim->loaded() && weather_.source() == WeatherController::Source::Simulation) {
            const WeatherOutlook o = sim->outlook();
            out.push_back({pressureText(o), "", true, {}});
            for (const std::string& line : outlookText(o, hour_)) out.push_back({line, "", true, {}});
        } else {
            out.push_back({std::format("Luftdruck {:.0f} hPa", weather_.state().pressure), "", true, {}});
        }
        player::MenuEntry away;
        away.label = "Wetterglas abbauen";
        away.detail = barometerCost(false);
        away.action = [this, self] { removeBarometer(self); };
        out.push_back(std::move(away));
        return out;
    });
}

// Gives the material back.
void Game::removeBarometer(entt::entity self) {
    if (!registry_.valid(self)) return;
    auto& inv = registry_.get<player::Inventory>(player_);
    if (survivalMode())
        for (const auto& c : barometerRules_.cost)
            if (inv.add(items_, c.first, c.second) > 0) interaction_.notify("Das Inventar ist voll, ein Teil bleibt liegen.");
    registry_.destroy(self);
    menu_.close();
}

void Game::drawBarometerCrafting() {
    if (barometerRules_.cost.empty()) return;
    ImGui::BeginDisabled(!canBuildBarometer());
    if (ImGui::Button(std::format("Wetterglas bauen: {}", barometerCost(true)).c_str()) && buildBarometer()) closePlayerUi();
    ImGui::EndDisabled();
}

void Game::appendBarometers(std::vector<VoxelInstance>& out) {
    if (barometerRules_.glasses.empty()) return;
    const std::string& glass = barometerRules_.glasses[static_cast<size_t>(barometerRules_.level(weather_.state().pressure))];
    for (auto [e, tr, b] : registry_.view<Transform, Barometer>().each()) {
        u32 part = 0;
        for (const std::string& id : {barometerRules_.stand, glass}) {
            const player::ItemDef* d = items_.find(id);
            const auto m = d ? itemModels_.find(id) : itemModels_.end();
            if (m != itemModels_.end()) {
                VoxelInstance vi;
                vi.model = static_cast<u32>(m->second);
                vi.pos = tr.position + dvec3(0.0, part ? barometerRules_.glassHeight / voxelSize_ : 0.0, 0.0);
                vi.rot = glm::angleAxis(-b.yaw, vec3(0, 1, 0)); // its front (+z) towards the one who built it
                vi.scale = d->voxel / voxelSize_;
                vi.id = INSTANCE_ID + 2u * b.id + part;
                out.push_back(vi);
            }
            ++part;
        }
    }
}

} // namespace game
