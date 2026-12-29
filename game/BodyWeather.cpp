// What the weather is like at the player's body (D-W44): shelter from wind and rain, sun or shade, water, lava close
// by, caves. Feeds world/BodyClimate; the consequences are the player's side (docs/ideas/ueberleben.md).
#include "Game.hpp"

#include "core/Log.hpp"
#include "core/Profiler.hpp"

#include <algorithm>
#include <cmath>

namespace game {

namespace {
constexpr double SHELTER_RANGE = 14.0; // m: walls and roofs farther away do not help
constexpr int SHELTER_FRAMES = 12;     // probe again after so many frames

// Share (0..1) of wind, rain or sun a ray lets through: walls and rock nothing, leaves about half.
float passes(const World& world, const MaterialRegistry& materials, dvec3 from, dvec3 dir, double range) {
    float left = 1.0f;
    while (range > 0.0) {
        const auto hit = world.raycast(from, dir, range);
        if (!hit) return left;
        const std::string& kind = materials.get(hit->material).acoustic;
        if (materials.isSolid(hit->material) && kind != "foliage") return left < 1.0f ? 0.1f : 0.0f; // a branch in the crown, or a roof
        if (kind == "foliage") left *= 0.8f; // per voxel of crown, hedge or reed
        if (left < 0.15f) return 0.15f; // even a dense crown drips and lets some light and wind in
        const double step = std::max(hit->distance, 0.0) + 1.0;
        from += dir * step;
        range -= step;
    }
    return left;
}

// Does a ray meet lava before anything solid? (World::raycast looks through liquids.)
bool seesLava(const World& world, const MaterialRegistry& materials, dvec3 from, dvec3 dir, double range) {
    const auto hit = world.raycast(from, dir, range);
    const double end = hit ? hit->distance : range;
    for (double t = 2.0; t < end; t += 3.0)
        if (materials.isLava(world.voxel(i64vec3(glm::floor(from + dir * t))))) return true;
    return false;
}
} // namespace

BodyClimate::Surroundings Game::bodySurroundings() {
    VOX_PROFILE_SCOPE("Wetter am Koerper");
    const auto& body = registry_.get<CharacterBody>(player_);
    const double vs = voxelSize_;
    const dvec3 feet = body.position * vs, chest = body.position + dvec3(0.0, 0.7 * body.height, 0.0);
    const AtmosphereState& w = weather_.state();
    const WeatherSim* sim = weather_.simulation();
    const bool simulated = sim && sim->loaded();
    BodyClimate::Surroundings s;

    // Roof and walls around, now and then.
    const vec2 wind = vec2(sky_.wind().at(feet).x, sky_.wind().at(feet).z);
    const vec3 sun = sky_.sunDirection(hour_);
    if (++bodyShelterAge_ >= SHELTER_FRAMES) {
        bodyShelterAge_ = 0;
        const double range = SHELTER_RANGE / vs;
        float rain = 0.0f, upwind = 0.0f, weights = 0.0f;
        int lava = 0, rays = 0;
        const vec2 fall = wind * 0.12f; // rain slants with the wind
        for (int i = 0; i < 5; ++i) {
            const double a = i * 1.2566 + 0.3, r = i == 0 ? 0.0 : 0.22;
            rain += passes(*world_, *materials_, chest, glm::normalize(dvec3(std::cos(a) * r - fall.x, 1.0, std::sin(a) * r - fall.y)), 2.5 * range);
        }
        const double into = std::atan2(-wind.y, -wind.x);
        for (int i = -3; i <= 3; ++i) {
            const double a = into + i * 0.45;
            const float weight = 1.0f - 0.2f * static_cast<float>(std::abs(i));
            upwind += weight * passes(*world_, *materials_, chest, glm::normalize(dvec3(std::cos(a), 0.12, std::sin(a))), range);
            weights += weight;
        }
        for (; rays < 48; ++rays) { // the glow of lava, all around
            const double y = 1.0 - (2.0 * rays + 1.0) / 48.0, r = std::sqrt(1.0 - y * y), a = 2.399963 * rays + 0.7;
            lava += seesLava(*world_, *materials_, chest, dvec3(std::cos(a) * r, y, std::sin(a) * r), 0.7 * range);
        }
        bodyShelter_ = {rain / 5.0f, upwind / weights, sun.y > 0.02f ? passes(*world_, *materials_, chest, dvec3(sun), 4.0 * range) : 0.0f,
                        static_cast<float>(lava) / static_cast<float>(rays)};
    }

    s.rain = w.rain * bodyShelter_.open;
    s.snow = w.snow * bodyShelter_.open;
    s.humidity = w.humidity;
    s.wind = glm::length(wind) * 0.7f * (0.08f + 0.92f * bodyShelter_.windward); // slower at body height than at 10 m
    s.sun = sky_.eclipse(hour_).sun * bodyShelter_.sun * glm::smoothstep(0.0f, 0.6f, sun.y) * (1.0f - 0.85f * std::clamp(w.cloudCover * w.cloudDensity, 0.0f, 1.0f));
    s.air = w.temperature - w.lapseRate * (static_cast<float>(feet.y) - climateDatum_);
    // Below ground the air keeps the year's mean, deeper down it gets warmer, over the lava belt hot (D-H9).
    const float surface = generator_->surfaceAt(body.position.x, body.position.z).height * voxelSize_, depth = surface - static_cast<float>(feet.y);
    if (depth > 2.0f && bodyShelter_.open < 0.4f) {
        const float mean = (simulated ? sim->climate().meanTemp : 9.0f) - w.lapseRate * (surface - climateDatum_);
        const vec2 belt = generator_->beltAt(body.position.x, body.position.z);
        float cave = std::max(mean, 1.0f) + 0.015f * depth;
        if (belt.y > 0.0f) cave += 35.0f * glm::smoothstep(belt.x - 120.0f, belt.x, depth);
        const float in = glm::smoothstep(2.0f, 14.0f, depth);
        s.air = glm::mix(s.air, cave, in);
        s.humidity = glm::mix(s.humidity, 0.9f, in);
        s.wind *= 1.0f - 0.9f * in;
    }
    s.radiant = std::min(110.0f * bodyShelter_.lava, 60.0f);

    // Water up to where? It follows the season, slower than the air, and freezes from above.
    int wet = 0;
    for (int i = 0; i < 6; ++i) {
        bool loaded = false;
        const MaterialId m = world_->voxel(i64vec3(glm::floor(body.position + dvec3(0.0, body.height * (i + 0.5) / 6.0, 0.0))), &loaded);
        wet += loaded && materials_->isWater(m);
    }
    s.submerged = static_cast<float>(wet) / 6.0f;
    const float season = (simulated ? sim->seasonMean(weather_.gameTime(hour_)) : w.temperature) - w.lapseRate * (static_cast<float>(feet.y) - climateDatum_);
    s.water = w.ice > 0.01f ? 0.5f : std::clamp(season + 1.0f, 0.5f, 30.0f);
    const dvec3 v = body.velocity * vs;
    s.speed = static_cast<float>(glm::length(wet > 2 ? v : dvec3(v.x, 0.0, v.z)));
    return s;
}

void Game::updateBodyClimate(float dt) {
    if (!survivalMode() || !bodyClimateOn_) {
        bodyClimate_.reset();
        return;
    }
    BodyClimate::Surroundings s = bodySurroundings();
    addSurvivalSurroundings(s); // clothing and campfires (D-P10)
    bodyClimate_.update(dt, s);
}

void Game::registerBodyCommands() {
    console_->addCommand("body", "body [reset | wet <0..1>]", "Wetter am Koerper (D-W44): Luft, Wind, Sonne, Schutz, Naesse, Koerpertemperatur (zaehlt nur im Ueberleben)",
                         [this](const Console::Args& a) {
                             if (a.size() > 1 && a[1] == "reset") bodyClimate_.reset();
                             if (a.size() > 2 && a[1] == "wet") bodyClimate_.soak(std::stof(a[2]));
                             bodyShelterAge_ = 1000;
                             BodyClimate::Surroundings s = bodySurroundings();
                             addSurvivalSurroundings(s); // clothing and campfires (D-P10)
                             log::info("Koerper: {:.1f} C ({}), Kleidung {:.0f} % nass, gefuehlt {:.0f} C, Bilanz {:.0f} W/m2, zittert {:.0f} %, schwitzt {:.0f} %{}",
                                       bodyClimate_.core(), bodyClimate_.label(), 100.0f * bodyClimate_.wetness(), bodyClimate_.felt(), bodyClimate_.balance(),
                                       100.0f * bodyClimate_.shivering(), 100.0f * bodyClimate_.sweating(), survivalMode() ? "" : " (Kreativ: steht still)");
                             log::info("  Luft {:.1f} C, Feuchte {:.0f} %, Wind am Koerper {:.1f} m/s, Sonne {:.2f}, Regen {:.2f}, Schnee {:.2f}, im Wasser {:.0f} % ({:.0f} C), Glut +{:.0f} C, Tempo {:.1f} m/s, Kleidung +{:.1f} clo, {:.0f} % regendicht",
                                       s.air, 100.0f * s.humidity, s.wind, s.sun, s.rain, s.snow, 100.0f * s.submerged, s.water, s.radiant, s.speed,
                                       s.clothing, 100.0f * s.waterproof);
                             log::info("  offen nach oben {:.0f} %, gegen den Wind {:.0f} %, Sonne {:.0f} %", 100.0f * bodyShelter_.open,
                                       100.0f * bodyShelter_.windward, 100.0f * bodyShelter_.sun);
                         });
    console_->bindBool("body.climate", "Wetter wirkt im Ueberleben auf den Koerper (misst nur, D-W44)", bodyClimateOn_);
    console_->bindFloat("body.speed", "Wie viel schneller der Koerper auskuehlt und sich erhitzt als in echt (D-W44)", bodyClimate_.params.speed, 0.0f, 200.0f);
}

} // namespace game
