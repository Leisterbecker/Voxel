// Tides in the game (D-W56, world/Tide.hpp): how high the sea stands here and now, the ground the ebb has left wet, and the
// console command. Game::updateWaterStage moves the water itself.
#include "Components.hpp"
#include "Game.hpp"
#include "core/Log.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace game {

float Game::tideAt(double hoursAhead) const {
    const dvec3 p = registry_.get<Transform>(player_).position * static_cast<double>(voxelSize_);
    float moon = sky_.moonPhase;
    if (hoursAhead > 0.0 && sky_.nightSky.moonDays > 0.0f && sky_.moonOverride < 0.0f) moon += static_cast<float>(hoursAhead / 24.0 / sky_.nightSky.moonDays);
    return tides_.at(dvec2(p.x, p.z), static_cast<float>(hour_ + hoursAhead), moon);
}

// Every frame, before the water moves. Like all that takes its time, pictures and scripts have none unless they ask for it.
void Game::updateTide(float hours) {
    tideNow_ = tideFixed_ > -100.0f ? tideFixed_ : animTime_ < 0.0f || tideAuto_ ? tideAt(0.0) : 0.0f;
    if (tideNow_ == 0.0f && tides_.params.strength <= 0.0f) wetLine_ = -1e9f;
    const float level = generator_->seaRise();
    // The ground dries from the top while the water stays away. A fixed level: as some hours after high water.
    if (tideFixed_ > -100.0f || wetLine_ < -1e8f) wetLine_ = std::min(level + 1.0f, 0.3f);
    wetLine_ = std::max(wetLine_ - 0.12f * std::max(hours, 0.0f), level);
    const float normal = generator_->seaLevelVoxels() * voxelSize_;
    sky_.setTide(normal + level, normal + (tideNow_ == 0.0f && level >= 0.0f ? level : wetLine_));
}

void Game::registerTideCommands() {
    Console& c = *console_;
    c.addCommand("tide", "tide [<m> | auto | off]",
                 "Ebbe und Flut (D-W56): Stand hier, naechstes Hoch- und Niedrigwasser; mit m das Meer so hoch stellen (-1.8 bis 4.5), auto = nach dem Mond, off = normaler Stand",
                 [this](const Console::Args& a) {
                     if (a.size() > 1) {
                         tideAuto_ = a[1] == "auto";
                         tideFixed_ = tideAuto_ ? -1e9f : a[1] == "off" ? 0.0f : std::clamp(std::stof(a[1]), -1.8f, 4.5f);
                         waterStageKnown_ = false; // at once
                         updateTide(0.0f);
                     }
                     const dvec3 p = registry_.get<Transform>(player_).position * static_cast<double>(voxelSize_);
                     const float range = tides_.range(dvec2(p.x, p.z));
                     if (range <= 0.0f) return log::info("Ebbe und Flut: hier nicht zu merken (zu weit im Land)");
                     std::string next;
                     int found = 0;
                     for (double h = 0.1; h < 30.0 && found < 2; h += 0.1) {
                         const float before = tideAt(h - 0.1), now = tideAt(h), after = tideAt(h + 0.1);
                         if ((now > before) == (after > now)) continue;
                         const double clock = std::fmod(hour_ + h, 24.0);
                         next += std::format(", {} um {:02}:{:02} Uhr ({:+.1f} m)", now > before ? "Hochwasser" : "Niedrigwasser", static_cast<int>(clock), static_cast<int>(clock * 60.0) % 60, now);
                         ++found;
                     }
                     log::info("Ebbe und Flut: {:+.2f} m nach dem Mond ({}), Tidenhub hier bis {:.1f} m{}; das Meer steht bei {:+.1f} m", tideAt(0.0), NightSkyParams::moonName(sky_.moonPhase), 2.0f * range, next,
                               generator_->seaRise());
                 });
    c.bindFloat("tide.strength", "Ebbe und Flut: Staerke (0 = keine, D-W56)", tides_.params.strength, 0.0f, 2.0f);
}

} // namespace game
