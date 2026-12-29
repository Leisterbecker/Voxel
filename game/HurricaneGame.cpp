// Hurricanes in the game (D-W54, world/Hurricane.hpp): where the player is in one, the swell it sends ahead, the gale that
// pushes people along, and the console command.
#include "Components.hpp"
#include "Game.hpp"
#include "core/Log.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace game {

// After every (re)load of the generator, before the weather advances.
void Game::bindHurricanes() {
    const PlanetMap* planet = generator_ ? generator_->planet() : nullptr;
    if (hurricanePlanet_ == planet && planet) return;
    hurricanePlanet_ = planet;
    if (planet && planet->enabled()) {
        const dvec2 o = generator_->planetPosition(0.0, 0.0), z = generator_->planetPosition(0.0, 1.0);
        hurricanes_.setPlanet(planet, o, z.y > o.y ? 1.0 : -1.0, generator_->seed());
        tides_.setPlanet(planet, o, z.y > o.y ? 1.0 : -1.0); // D-W56
    } else {
        hurricanes_.setPlanet(nullptr, dvec2(0.0), 1.0, 0);
        tides_.setPlanet(nullptr, dvec2(0.0), 1.0);
    }
    if (const WeatherSim* sim = weather_.simulation()) hurricanes_.setCalendar(static_cast<float>(sim->daysPerYear()));
    weather_.setHurricanes(&hurricanes_);
}

void Game::updateHurricane() {
    const dvec3 p = registry_.get<Transform>(player_).position * static_cast<double>(voxelSize_);
    hurricaneHere_ = {};
    hurricaneShape_ = {};
    // Weather by hand or by script has none, unless a test put one there.
    if (weather_.source() == WeatherController::Source::Simulation || hurricanes_.forced()) {
        hurricaneHere_ = hurricanes_.at(dvec2(p.x, p.z), weather_.gameTime(hour_));
        hurricaneShape_ = hurricanes_.shape(hurricaneHere_, dvec2(p.x, p.z));
    }
    sky_.setHurricane(hurricaneHere_, hurricanes_.params.reach);
}

// Before the physics step, after the current of the water: who stands in the open is pushed along by the gale.
void Game::updateStormPush() {
    const auto& pc = registry_.get<PlayerControl>(player_);
    if (!hurricaneHere_ || !survivalMode() || pc.flying || pc.noclip || stormPush_ <= 0.0f) return;
    // With its gusts, so it comes in shoves.
    const vec3 w3 = sky_.wind().at(registry_.get<CharacterBody>(player_).position * static_cast<double>(voxelSize_) + dvec3(0.0, 1.5, 0.0));
    const vec2 w(w3.x, w3.z);
    const float speed = glm::length(w) * (0.1f + 0.9f * bodyShelter_.windward);
    if (speed < 20.0f) return;
    const float k = std::min((speed - 20.0f) / 22.0f, 1.0f) * 1.3f * stormPush_;
    registry_.get<Locomotion>(player_).current += dvec2(glm::normalize(w) * k);
}

void Game::registerHurricaneCommands() {
    Console& c = *console_;
    c.addCommand("hurricane", "hurricane [<km> [richtung] [staerke 0..1] [hold] | end | list]",
                 "Hurrikane (D-W54): Lage hier; mit km einen setzen, dessen Mitte so weit weg ist und naeher kommt (0 = im Auge, Tests); list nennt die naechsten",
                 [this](const Console::Args& a) {
                     const dvec3 p = registry_.get<Transform>(player_).position * static_cast<double>(voxelSize_);
                     const dvec2 here(p.x, p.z);
                     const double t = weather_.gameTime(hour_);
                     if (a.size() > 1 && a[1] == "end") {
                         hurricanes_.end();
                     } else if (a.size() > 1 && a[1] == "list") {
                         const PlanetMap* planet = generator_->planet();
                         const int y = static_cast<int>(std::floor(t / 24.0 / (weather_.simulation() ? weather_.simulation()->daysPerYear() : 40)));
                         int n = 0;
                         for (int k = std::max(y - 1, 0); k <= y + 1 && planet; ++k)
                             for (const auto& s : hurricanes_.year(k)) {
                                 if (s.end() < t || n >= 12) continue;
                                 ++n;
                                 // Where it reaches a coast, otherwise where it is strongest.
                                 size_t best = 0;
                                 bool shore = false;
                                 for (size_t i = 1; i < s.path.size(); ++i) {
                                     const bool hit = planet->coastDistanceKm(s.path[i].x, s.path[i].y) < 0.0f && planet->coastDistanceKm(s.path[i - 1].x, s.path[i - 1].y) >= 0.0f;
                                     if (hit > shore || (hit == shore && s.strength[i] > s.strength[best])) best = i, shore = hit;
                                 }
                                 const dvec2 w = hurricanes_.worldOf(s, best, here);
                                 const double when = s.start + static_cast<double>(best);
                                 log::info("  {:10} {} Tag {} {:02}:00 Uhr, Staerke {:.2f}, bei {:.0f} {:.0f} ({:.0f} km von hier)", s.name, shore ? "an Land" : "am staerksten",
                                           static_cast<int>(when / 24.0), static_cast<int>(std::fmod(when, 24.0)), s.strength[best], w.x, w.y, glm::length(w - here) / 1000.0);
                             }
                         return;
                     } else if (a.size() > 1) {
                         float strength = 1.0f;
                         if (a.size() > 3 && a[3] != "hold") strength = std::stof(a[3]);
                         const bool south = weather_.simulation() && weather_.simulation()->climate().latitude < 0.0;
                         hurricanes_.force(here, t, std::stof(a[1]) * 1000.0f, a.size() > 2 && a[2] != "hold" ? std::stof(a[2]) : 90.0f, strength, a.back() == "hold", south);
                         weather_.setHurricanes(&hurricanes_);
                         updateHurricane();
                         sky_.refreshClouds();
                     }
                     const auto h = hurricanes_.at(here, t);
                     if (!h) return log::info("Hurrikan: keiner in der Naehe (hurricane list nennt die naechsten)");
                     const auto s = hurricanes_.shape(h, here);
                     log::info("Hurrikan {}: Mitte {:.0f} km entfernt, Staerke {:.2f}, Augenrand {:.0f} km | Wind hier {:.0f} m/s, Wolkenschirm {:.2f}, Regenband {:.2f}, Augenwand {:.2f}, Auge {:.2f}, Druck -{:.0f} hPa",
                               *h.name, h.distance / 1000.0f, h.strength, h.radius / 1000.0f, s.wind, s.shield, s.band, s.wall, s.eye, s.drop);
                 });
    c.bindFloat("hurricane.strength", "Hurrikane: Staerke (0 = keine, D-W54)", hurricanes_.params.strength, 0.0f, 1.0f);
    c.bindFloat("hurricane.push", "Der Sturm schiebt Menschen im Freien (Ueberleben, 0 = nicht, D-W54)", stormPush_, 0.0f, 3.0f);
}

} // namespace game
