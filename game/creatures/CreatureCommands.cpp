// Game side of the creatures: creation, per-frame context, console commands and variables.
#include "../Game.hpp"

#include "core/Log.hpp"
#include "core/Paths.hpp"

#include <algorithm>
#include <format>
#include <sstream>

namespace game {

void Game::initCreatures() {
    try {
        const auto j = nlohmann::json::parse(paths::readText(paths::asset("creatures.json")), nullptr, true, true);
        creatures_ = std::make_unique<creatures::CreatureSystem>(j, *materials_, static_cast<u64>(generator_->seed()), voxelSize_);
        if (audio_) creatures_->setSoundLookup([this](const std::string& n) { return audio_ ? audio_->bank().find(n) : audio::NO_EVENT; });
        // Footsteps through the acoustic category of the ground, like the player's (PlayerAudio).
        creatures_->footstep = [this](MaterialId ground, MaterialId plant, dvec3 pos, float gain, float pitch) {
            if (!audio_) return;
            const auto& g = audio_->bank().categoryOf(ground);
            if (g.step != audio::NO_EVENT) audio_->playOneShot(g.step, pos, gain, pitch);
            if (plant != AIR) {
                const auto& p = audio_->bank().categoryOf(plant);
                if (p.rustle != audio::NO_EVENT) audio_->playOneShot(p.rustle, pos + dvec3(0, 0.3 / voxelSize_, 0), gain * 0.6f, pitch);
            }
        };
        // Draw the creatures as voxel instances of the ray marcher (D-R3).
        creatures_->bindRenderer(*materials_, [this](const VoxelModel& m) {
            if (renderer_.voxelModelCount() >= Renderer::MAX_INSTANCE_MODELS) return -1;
            return static_cast<int>(renderer_.registerVoxelModel(m));
        });
    } catch (const std::exception& e) {
        log::error("Kreaturen aus: {}", e.what());
        creatures_.reset();
    }
}

creatures::CreatureContext Game::creatureContext(float dt, double time) const {
    creatures::CreatureContext c;
    c.world = world_.get();
    c.materials = materials_.get();
    c.generator = generator_.get();
    c.jobs = jobs_.get();
    c.voxelSize = voxelSize_;
    c.time = time;
    c.dt = std::min(dt, 0.1f);
    c.hour = hour_;
    const auto& tr = registry_.get<Transform>(player_);
    const auto& body = registry_.get<CharacterBody>(player_);
    const auto& pc = registry_.get<PlayerControl>(player_);
    const AtmosphereState& atm = weather_.state();
    const SkyLight light = sky_.light(hour_, static_cast<float>(tr.position.y * voxelSize_), atm);
    c.daylight = light.day * light.seen; // they take an eclipse for the evening (D-W57)
    c.rain = std::clamp(atm.rain + atm.snow, 0.0f, 1.0f);
    c.player = tr.position;
    c.playerVelocity = body.velocity;
    c.playerSneaking = pc.sneaking;
    c.playerFlying = pc.flying;
    c.playerEntity = player_;
    c.season = renderer_.yearPhase; // as the vegetation shows it: calendar in the game, midsummer in scripts
    return c;
}

void Game::registerCreatureCommands() {
    Console& c = *console_;
    using Args = Console::Args;
    auto speciesIds = [this] {
        std::vector<std::string> v;
        if (creatures_)
            for (const auto& s : creatures_->config().species) v.push_back(s.id);
        return v;
    };
    c.addCommand(
        "creature", "creature spawn <art> [anzahl] [abstand] [baby|juvenile|adult] | creature do <aktion> [art] [sekunden] | creature look [art] [abstand] [home|hill] | creature packs | creature pack [art] [meter] | creature clear | creature reload",
        "Tiere setzen (3-10 m um den Spieler, mit Abstand in Metern davor im Blick), eine Aktion erzwingen (z. B. wallow), Kamera auf das naechste Tier richten (mit Abstand: daneben schweben), wandernde Rudel auflisten oder das naechste herholen (D-C37), alle entfernen oder creatures.json neu laden",
        [this](const Args& a) {
            if (a.size() >= 2 && a[1] == "reload") {
                if (creatures_) creatures_->clear(registry_);
                initCreatures();
                return;
            }
            if (!creatures_) throw std::runtime_error("Kreaturen sind aus (Fehler beim Laden, siehe Log)");
            if (a.size() >= 2 && a[1] == "clear") {
                creatures_->clear(registry_);
                return;
            }
            if (a.size() >= 3 && a[1] == "spawn") {
                const int n = a.size() >= 4 ? std::clamp(std::stoi(a[3]), 1, 50) : 1;
                const auto& ptr = registry_.get<Transform>(player_);
                const double dist = a.size() >= 5 ? std::stod(a[4]) : 0.0;
                int age = -1;
                for (int k = 0; k < 3; ++k)
                    if (a.size() >= 6 && a[5] == creatures::ageName(static_cast<creatures::Age>(k))) age = k;
                if (a.size() >= 6 && age < 0) throw std::runtime_error("Alter: baby, juvenile oder adult");
                const int placed = creatures_->spawnNear(registry_, creatureContext(0.0f, 0.0), a[2], n, ptr.position, dist, ptr.yaw, age);
                log::info("{} x {} gesetzt", placed, a[2]);
                return;
            }
            if (a.size() >= 2 && a[1] == "packs") { // roaming packs (D-C37): nearest first
                const dvec3 p = registry_.get<Transform>(player_).position;
                auto dist = [&](const creatures::CreatureSystem::Pack& k) { return std::hypot(k.pos.x - p.x, k.pos.z - p.z) * voxelSize_; };
                std::vector<const creatures::CreatureSystem::Pack*> list;
                for (const auto& k : creatures_->packs()) list.push_back(&k);
                std::sort(list.begin(), list.end(), [&](auto* x, auto* y) { return dist(*x) < dist(*y); });
                log::info("{} Rudel bekannt", list.size());
                for (size_t i = 0; i < list.size() && i < 8; ++i) {
                    const auto& k = *list[i];
                    const double dx = (k.pos.x - p.x) * voxelSize_, dz = (k.pos.z - p.z) * voxelSize_;
                    const char* dir[] = {"N", "NO", "O", "SO", "S", "SW", "W", "NW"};
                    const int sector = static_cast<int>(std::lround(std::atan2(dx, -dz) / (3.14159265 / 4))) & 7;
                    log::info("  {:6.0f} m {:2}  {} bei ({:.0f}, {:.0f}), Revier {:.1f} km, {:.1f} km gezogen, {}x erschienen", dist(k), dir[sector],
                              k.present ? "Tiere" : "Punkt", k.pos.x * voxelSize_, k.pos.z * voxelSize_, k.radius * voxelSize_ / 1000.0, k.travelled / 1000.0, k.visits);
                }
                return;
            }
            if (a.size() >= 2 && a[1] == "pack") { // the nearest pack, set this far east of the player and heading this way
                const std::string sp = a.size() >= 3 ? a[2] : "grey_wolf";
                const double m = a.size() >= 4 ? std::stod(a[3]) : 150.0;
                const dvec3 p = registry_.get<Transform>(player_).position;
                if (!creatures_->callPack(sp, p + dvec3(m / voxelSize_, 0, 0), p)) throw std::runtime_error("Kein Rudel dieser Art bekannt");
                log::info("Rudel ({}) {:.0f} m oestlich, kommt her", sp, m);
                return;
            }
            if (a.size() >= 3 && a[1] == "do") {
                const float seconds = a.size() >= 5 ? std::stof(a[4]) : 60.0f;
                const int n = creatures_->forceAction(registry_, creatureContext(0.0f, 0.0), a[2], a.size() >= 4 ? a[3] : "", seconds);
                log::info("{} Tiere: {} fuer {:.0f} s", n, a[2], seconds);
                return;
            }
            if (a.size() >= 2 && a[1] == "look") {
                // Aim the camera at the nearest visible animal; with a distance, move the camera (flying) next to it.
                const Transform ptr = registry_.get<Transform>(player_);
                const dvec3 eyeOffset = players_->eyePosition(ptr, registry_.get<CharacterBody>(player_)) - ptr.position;
                entt::entity best = entt::null;
                double bestD = 1e30;
                for (auto [e, cr, tr, m] : registry_.view<creatures::Creature, Transform, creatures::Motion>().each()) {
                    if (a.size() >= 3 && creatures_->species(cr.species).id != a[2]) continue;
                    if (m.mode == creatures::Motion::Mode::Hidden && a.size() < 5) continue;
                    const double d = glm::length(tr.position - ptr.position);
                    if (d < bestD) {
                        bestD = d;
                        best = e;
                    }
                }
                if (best == entt::null) throw std::runtime_error("Kein sichtbares Tier dieser Art in der Naehe");
                const auto& tr = registry_.get<Transform>(best);
                dvec3 target = tr.position + dvec3(0, creatures_->model(registry_.get<creatures::Creature>(best)).height * 0.5 / voxelSize_, 0);
                if (const auto* school = registry_.try_get<creatures::School>(best)) { // a swarm: one member (bees: one sitting on a flower)
                    double bestM = 1e30;
                    const bool ants = creatures_->species(registry_.get<creatures::Creature>(best).species).school.nest == "mound";
                    for (const auto& f : school->fish) {
                        if (f.task == creatures::SchoolFish::Task::InNest) continue;
                        const bool prefer = ants ? f.task == creatures::SchoolFish::Task::Free : f.task == creatures::SchoolFish::Task::OnFlower; // ants: one on the dome
                        const double dm = glm::length(f.pos - ptr.position) - (prefer ? 1e6 : 0.0);
                        if (dm < bestM) {
                            bestM = dm;
                            target = f.pos;
                        }
                    }
                }
                if (a.size() >= 5 && a[4] == "hill") { // a mole's hill (D-C40): the one being pushed up, else the newest
                    const auto* mo = registry_.try_get<creatures::Mole>(best);
                    if (!mo || mo->hills.empty()) throw std::runtime_error("Das naechste Tier dieser Art hat keine Huegel");
                    const auto& hl = mo->hills[static_cast<size_t>(mo->pushing >= 0 ? mo->pushing : static_cast<int>(mo->hills.size()) - 1)];
                    target = hl.pos + dvec3(0, 0.08 / voxelSize_, 0);
                } else if (a.size() >= 5 && a[4] == "home") { // its hole, sett, lodge or nest (stork, D-C36) instead
                    const auto* h = registry_.try_get<creatures::Home>(best);
                    const auto& bm = registry_.get<creatures::Motion>(best);
                    if (bm.hasNest) target = bm.nest + dvec3(0, 0.3 / voxelSize_, 0);
                    else if (!h || !h->found) throw std::runtime_error("Das naechste Tier dieser Art hat keinen Heim-Ort");
                    else target = h->entrance + dvec3(0, 0.6 / voxelSize_, 0);
                }
                dvec3 eye = ptr.position + eyeOffset;
                if (a.size() >= 4) {
                    // From the front side; clinging birds face the trunk, so from behind them.
                    const bool clings = registry_.get<creatures::Motion>(best).mode == creatures::Motion::Mode::Climb;
                    const double dist = std::stod(a[3]) / voxelSize_;
                    for (int i = 0; i < 8; ++i) { // the first direction without leaves or grass in between
                        const double angle = tr.yaw + (clings ? 2.3 : 1.0) + i * 0.785;
                        const dvec3 dir = glm::normalize(dvec3(std::sin(angle), 0.25, -std::cos(angle)));
                        if (i == 0 || !world_->raycast(target, dir, dist + 2.0)) eye = target + dir * dist;
                        if (!world_->raycast(target, dir, dist + 2.0)) break;
                    }
                }
                const dvec3 d = target - eye;
                CameraKey k = camera();
                k.pos = (eye - eyeOffset) * static_cast<double>(voxelSize_);
                k.yaw = static_cast<float>(glm::degrees(std::atan2(d.x, -d.z)));
                k.pitch = static_cast<float>(glm::degrees(std::atan2(d.y, std::hypot(d.x, d.z))));
                setCamera(k);
                {
                    const dvec3 tp = tr.position * static_cast<double>(voxelSize_);
                    log::info("Blick auf {} bei {:.1f},{:.1f},{:.1f}", creatures_->describe(registry_, best), tp.x, tp.y, tp.z);
                    if (const auto& bm = registry_.get<creatures::Motion>(best); bm.hasBuilding) {
                        const dvec3 bp = bm.building * static_cast<double>(voxelSize_);
                        log::info("  lebt am Bau bei {:.1f},{:.1f},{:.1f}", bp.x, bp.y, bp.z);
                    }
                }
                return;
            }
            throw std::runtime_error("creature spawn <art> [anzahl] [abstand] [baby|juvenile|adult] | creature do <aktion> [art] [sekunden] | creature look [art] [abstand] [home|hill] | "
                                     "creature packs | creature pack [art] [meter] | creature clear | creature reload");
        },
        [speciesIds] {
            auto v = speciesIds();
            v.insert(v.begin(), {"spawn", "do", "look", "packs", "pack", "clear", "reload"});
            return v;
        });
    c.addCommand("nav", "nav <x> <z> [art]", "Pfad vom Spieler zu x z (Meter) fuer eine Tierart (Standard: Reh); Laenge, Punkte, Zeit",
                 [this](const Args& a) {
                     if (!creatures_ || a.size() < 3) throw std::runtime_error("nav <x> <z> [art]");
                     const int si = creatures_->config().find(a.size() >= 4 ? a[3] : "roe_deer");
                     if (si < 0) throw std::runtime_error("Unbekannte Tierart");
                     const dvec3 from = registry_.get<Transform>(player_).position;
                     const dvec3 to(std::stod(a[1]) / voxelSize_, from.y, std::stod(a[2]) / voxelSize_);
                     auto* nav = creatures_->nav();
                     if (!nav) throw std::runtime_error("Navigation noch nicht bereit");
                     vox::NavGrid::Path p;
                     for (int i = 0; i < 200; ++i) { // build the needed tiles now (console: no frame budget)
                         nav->beginFrame(*world_, 0.0, 1e9);
                         p = nav->findPath(*world_, from, to, creatures_->agentFor(si, creatures::Age::Adult));
                         if (p.status != vox::NavGrid::Status::Pending) break;
                     }
                     static const char* names[] = {"gefunden", "teilweise", "wartend", "gescheitert"};
                     log::info("Pfad {}: {:.1f} m, {} Punkte, {} Knoten, {:.2f} ms", names[static_cast<int>(p.status)], p.length,
                               p.points.size(), p.expanded, p.ms);
                     for (const dvec3& q : p.points)
                         log::info("  ({:.1f}, {:.1f}, {:.1f})", q.x * voxelSize_, q.y * voxelSize_, q.z * voxelSize_);
                 });
    c.addCommand("creatures", "creatures [filter]", "Die naechsten Tiere mit Aktion, Gefahr und Beduerfnissen", [this](const Args& a) {
        if (!creatures_) return;
        const dvec3 p = registry_.get<Transform>(player_).position;
        std::vector<std::pair<double, entt::entity>> list;
        for (auto [e, cr, tr] : registry_.view<creatures::Creature, Transform>().each()) {
            if (a.size() >= 2 && creatures_->species(cr.species).id.find(a[1]) == std::string::npos) continue;
            list.emplace_back(glm::length(tr.position - p) * voxelSize_, e);
        }
        std::sort(list.begin(), list.end());
        log::info("{} Tiere", list.size());
        for (size_t i = 0; i < std::min<size_t>(list.size(), 20); ++i)
            log::info("  {:5.1f} m  {}", list[i].first, creatures_->describe(registry_, list[i].second));
    });
    c.bindBool("creatures.overlay", "Tiere zusaetzlich als ImGui-Voxelpunkte zeichnen (Fehlersuche)", creatureOverlay_);
    c.addVar(
        "creatures.enabled", "Tiere an/aus (0/1)", [this] { return std::string(creatures_ && creatures_->enabled ? "1" : "0"); },
        [this](const std::string& s) {
            if (creatures_) creatures_->enabled = s == "1" || s == "true" || s == "on";
            return creatures_ != nullptr;
        });
    c.addVar(
        "creatures.labels", "Beschriftung mit Aktion und Zustand (0/1)", [this] { return std::string(creatures_ && creatures_->debug ? "1" : "0"); },
        [this](const std::string& s) {
            if (creatures_) creatures_->debug = s == "1" || s == "true" || s == "on";
            return creatures_ != nullptr;
        });
    c.addVar(
        "creatures.density", "Dichte-Faktor fuer neu besetzte Zellen (0 .. 10)",
        [this] { return std::format("{:g}", creatures_ ? creatures_->densityScale : 0.0f); },
        [this](const std::string& s) {
            if (creatures_) creatures_->densityScale = std::clamp(std::stof(s), 0.0f, 10.0f);
            return creatures_ != nullptr;
        });
    c.addVar(
        "creatures.season", "Jahresphase fuer Tiere (0 Mittwinter, 0.5 Hochsommer, 0.78 Brunft; -1 = Kalender)",
        [this] { return std::format("{:g}", creatures_ ? creatures_->seasonOverride : -1.0f); },
        [this](const std::string& s) {
            if (creatures_) creatures_->seasonOverride = std::stof(s);
            return creatures_ != nullptr;
        });
    c.addVar(
        "creatures.ignorePlayer", "1: Tiere nehmen den Spieler nicht wahr (Bilder, Verhalten aus der Naehe ansehen)",
        [this] { return std::string(creatures_ && creatures_->ignorePlayer ? "1" : "0"); },
        [this](const std::string& s) {
            if (creatures_) creatures_->ignorePlayer = s == "1" || s == "true";
            return creatures_ != nullptr;
        });
    c.addVar(
        "creatures.timeScale", "Zeitraffer der Tiere (0 = angehalten, fuer Nahaufnahmen; 1 = normal)",
        [this] { return std::format("{:g}", creatures_ ? creatures_->timeScale : 1.0f); },
        [this](const std::string& s) {
            if (creatures_) creatures_->timeScale = std::max(0.0f, std::stof(s));
            return creatures_ != nullptr;
        });
    // Start options: --creatures roe_deer:3,robin
    if (!options_.creatureSpawn.empty()) {
        std::string cmd;
        std::stringstream ss(options_.creatureSpawn);
        for (std::string item; std::getline(ss, item, ',');) {
            if (item.empty()) continue;
            const auto colon = item.find(':');
            cmd += std::format("creature spawn {} {}; ", item.substr(0, colon), colon == std::string::npos ? "1" : item.substr(colon + 1));
        }
        console_->execute("waitload; " + cmd);
    }
}

} // namespace game
