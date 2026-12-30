// Game side of the portal shrines (D-P5): shrines and loose stones as usable objects, the shrine menu (destinations,
// sockets), the journey (fade, move, wait for the target, fade in), placeholder shrines (`shrine test`) and commands.
#include "../Game.hpp"

#include "core/Log.hpp"
#include "core/Profiler.hpp"
#include "world/Planet.hpp"

#include <imgui.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>

namespace game {

namespace {
constexpr double PI = 3.14159265358979;
dvec3 flatDir(float yaw) { return dvec3(std::sin(yaw), 0.0, -std::cos(yaw)); }
std::string inQuotes(const std::string& s) { return "»" + s + "«"; } // Latin-1: the UI font has no „“
} // namespace

namespace {
player::ShrineSite siteOf(const WorldGenerator::PortalShrine& w) {
    player::ShrineSite s;
    s.id = w.id, s.name = w.name, s.pos = w.pos, s.yaw = w.yaw, s.exit = w.exit, s.sockets = w.sockets, s.socketPos = w.socketPos;
    s.link = w.link, s.primal = w.primal;
    s.model = ""; // the world stamps the shrine
    return s;
}
} // namespace

std::optional<player::ShrineSite> Game::lookUpShrine(const std::string& name) {
    if (!generator_ || (!generator_->isPortalShrine(name) && !generator_->isCaveShrine(name))) return std::nullopt;
    if (const auto it = shrineLookups_.find(name); it != shrineLookups_.end())
        return it->second.wait_for(std::chrono::seconds(0)) == std::future_status::ready ? it->second.get() : std::nullopt;
    auto task = std::make_shared<std::packaged_task<std::optional<player::ShrineSite>()>>([gen = generator_.get(), name]() -> std::optional<player::ShrineSite> {
        VOX_PROFILE_SCOPE("Portalschrein suchen");
        if (const auto w = gen->isCaveShrine(name) ? gen->caveShrineByName(name) : gen->portalShrineByName(name)) return siteOf(*w);
        return std::nullopt;
    });
    shrineLookups_.emplace(name, task->get_future().share());
    jobs_->submit(400.0f, [task] { (*task)(); }, "Portalschrein");
    return std::nullopt;
}

void Game::initShrines() {
    // Shrines on land and the stones that lead to them (worldgen, D-G39).
    player::ShrineSource land;
    land.near = [this](dvec3 c, double r, std::vector<player::ShrineSite>& out) {
        if (!generator_) return;
        std::vector<WorldGenerator::PortalShrine> found;
        generator_->portalShrinesNear(c, r, found);
        for (const auto& w : found) {
            out.push_back(siteOf(w));
            if (!w.link.empty()) lookUpShrine(w.link); // its partner is needed for the view through the gate
        }
    };
    land.byName = [this](const std::string& name) { return lookUpShrine(name); };
    land.stones = [this](dvec3 c, double r, std::vector<player::StoneSite>& out) {
        if (!generator_) return;
        std::vector<WorldGenerator::PortalStone> found;
        generator_->portalStonesNear(c, r, found);
        for (const auto& s : found) out.push_back({s.id, s.pos, s.target});
    };
    shrines_.addSource("land", std::move(land));

    // Shrines in the caves and the stones there (caves, D-H32).
    player::ShrineSource caves;
    caves.near = [this](dvec3 c, double r, std::vector<player::ShrineSite>& out) {
        if (!generator_) return;
        std::vector<WorldGenerator::PortalShrine> found;
        generator_->caveShrinesNear(c, r, found);
        for (const auto& w : found) {
            out.push_back(siteOf(w));
            if (!w.link.empty()) lookUpShrine(w.link);
        }
    };
    caves.byName = [this](const std::string& name) { return lookUpShrine(name); };
    caves.stones = [this](dvec3 c, double r, std::vector<player::StoneSite>& out) {
        if (!generator_) return;
        std::vector<WorldGenerator::PortalStone> found;
        generator_->caveStonesNear(c, r, found);
        for (const auto& s : found) out.push_back({s.id, s.pos, s.target});
    };
    shrines_.addSource("caves", std::move(caves));

    // Sunken shrines from the world (underwater, D-U9): shown, awakened only with a later diving skill.
    auto toSite = [this](const WorldGenerator::UnderwaterShrine& u) {
        player::ShrineSite s;
        s.id = u.id, s.name = u.name, s.pos = u.pos, s.yaw = u.yaw, s.exit = u.exit, s.sockets = u.sockets;
        s.reachable = false;
        s.model = ""; // the world stamps the shrine
        const dvec3 front(std::sin(u.yaw), 0.0, -std::cos(u.yaw)), right(std::cos(u.yaw), 0.0, std::sin(u.yaw));
        for (int i = 0; i < u.sockets; ++i) // hollows on the front step of uw_portal_shrine
            s.socketPos.push_back(u.pos + (right * ((i - (u.sockets - 1) * 0.5) * 1.0) + front * 2.9 + dvec3(0.0, 0.1, 0.0)) / static_cast<double>(voxelSize_));
        return s;
    };
    player::ShrineSource uw;
    uw.near = [this, toSite](dvec3 c, double r, std::vector<player::ShrineSite>& out) {
        if (!generator_) return;
        std::vector<WorldGenerator::UnderwaterShrine> found;
        generator_->underwaterShrinesNear(c, r, found);
        for (const auto& u : found) out.push_back(toSite(u));
    };
    uw.byName = [this, toSite](const std::string& name) -> std::optional<player::ShrineSite> {
        if (!generator_) return std::nullopt;
        if (auto u = generator_->underwaterShrineByName(name)) return toSite(*u);
        return std::nullopt;
    };
    uw.stones = [this](dvec3 c, double r, std::vector<player::StoneSite>& out) {
        if (!generator_) return;
        std::vector<WorldGenerator::UnderwaterStone> found;
        generator_->underwaterStonesNear(c, r, found);
        for (const auto& s : found) out.push_back({s.id, s.pos, s.target});
    };
    shrines_.addSource("underwater", std::move(uw));

    // Shrines as usable objects (D-P3 provider): the portal of every known shrine near the eye.
    interaction_.addProvider("shrines", [this](dvec3 eye, double radius, std::vector<player::InteractTarget>& out) {
        const double vs = voxelSize_;
        for (const auto& s : shrines_.shrines()) {
            const dvec3 c = s.site.pos + dvec3(0, 1.4 / vs, 0);
            if (glm::length(c - eye) > radius + 3.0 / vs) continue;
            const bool alongX = std::abs(std::cos(s.site.yaw)) > 0.7; // portal plane faces ±z: wide along x
            const dvec3 half = dvec3(alongX ? 1.0 : 0.45, 1.3, alongX ? 0.45 : 1.0) / vs;
            player::InteractTarget t;
            t.label = "Portalschrein " + inQuotes(s.site.name);
            t.verb = "benutzen";
            t.boxMin = c - half;
            t.boxMax = c + half;
            t.reach = 4.5 / vs; // a large object: using it from the step is enough
            t.key = s.site.id ? s.site.id : std::hash<std::string>{}(s.site.name);
            const std::string name = s.site.name;
            t.use = [this, name](player::UseContext&) { openShrineMenu(name); };
            out.push_back(std::move(t));
        }
        // Loose portal stones: pick up.
        for (const auto& st : shrines_.stonesNear(eye, radius + 1.0 / vs)) {
            player::InteractTarget t;
            t.label = "Portalstein (" + st.target + ")";
            t.verb = "aufheben";
            const dvec3 half = dvec3(0.12, 0.1, 0.12) / vs;
            t.boxMin = st.pos + dvec3(0, 0.07 / vs, 0) - half;
            t.boxMax = st.pos + dvec3(0, 0.07 / vs, 0) + half;
            t.reach = 3.0 / vs;
            t.key = st.id;
            t.use = [this, st](player::UseContext& ctx) {
                auto& inv = ctx.registry.get<player::Inventory>(ctx.player);
                if (inv.add(items_, player::ShrineNetwork::STONE_ITEM, 1, st.target) > 0) {
                    interaction_.notify("Das Inventar ist voll.");
                    return;
                }
                shrines_.pickUp(st.id);
                interaction_.notify(std::format("Portalstein ({}) aufgehoben", st.target));
            };
            out.push_back(std::move(t));
        }
    });

    Console& c = *console_;
    using Args = Console::Args;
    c.addCommand(
        "shrine",
        "shrine test | list | plan | wake <name|all> | use [name] | go <name> | goto <name> | stone <name> | compass | clear",
        "Portalschreine: Platzhalter-Netz aufstellen (Start vor dem Spieler, Norden, Kueste), auflisten, die naechsten der Welt (plan), erwecken, "
        "Menue des naechsten Schreins (use), vom naechsten Schrein reisen (go) bzw. ohne Portal hinspringen (goto), Stein ins Inventar, Platzhalter entfernen",
        [this](const Args& a) {
            const std::string cmd = a.size() > 1 ? a[1] : "list";
            const std::string arg = a.size() > 2 ? a[2] : "";
            const double vs = voxelSize_;
            auto& tr = registry_.get<Transform>(player_);
            if (cmd == "test") {
                placeTestShrines();
            } else if (cmd == "plan") { // the nearest shrines of the plan (D-G39)
                auto plan = generator_->portalShrinePlan();
                const dvec2 me(tr.position.x, tr.position.z);
                std::sort(plan.begin(), plan.end(), [&](const auto& a, const auto& b) { return glm::length(a.at - me) < glm::length(b.at - me); });
                log::info("{} Portalschreine an Land, die naechsten:", plan.size());
                for (size_t i = 0; i < std::min<size_t>(plan.size(), 12); ++i)
                    log::info("  {} ({}) {:.0f} km, um ({:.0f}, {:.0f}) m, fest mit {}, Stein nach {}", plan[i].name, plan[i].style, glm::length(plan[i].at - me) * vs / 1000.0,
                              plan[i].at.x * vs, plan[i].at.y * vs, plan[i].link.empty() ? "-" : plan[i].link, plan[i].stoneFor.empty() ? "-" : plan[i].stoneFor);
            } else if (cmd == "clear") {
                shrines_.removePlaceholders();
                log::info("Platzhalter-Schreine entfernt");
            } else if (cmd == "wake") {
                if (arg == "all")
                    for (auto& s : shrines_.shrines()) s.awakened = true;
                else if (!shrines_.awaken(arg))
                    log::info("{} ist unbekannt oder schon erweckt", arg);
            } else if (cmd == "go") {
                const auto* from = nearestShrine(tr.position, 50.0 / vs);
                if (!from) {
                    log::error("Kein Schrein im Umkreis von 50 m");
                    return;
                }
                if (!travelTo(from->site.name, arg)) log::error("Von {} nach {} ist keine Verbindung offen", from->site.name, arg);
            } else if (cmd == "use") {
                const auto* sh = arg.empty() ? nearestShrine(tr.position, 50.0 / vs) : shrines_.find(arg);
                if (!sh) log::error("Kein Schrein im Umkreis von 50 m");
                else openShrineMenu(sh->site.name);
            } else if (cmd == "goto") {
                if (generator_) // do not wait for the job here
                    if (const auto w = generator_->isCaveShrine(arg) ? generator_->caveShrineByName(arg) : generator_->portalShrineByName(arg)) shrines_.add(siteOf(*w));
                const auto* s = shrines_.find(arg);
                if (!s) {
                    log::error("Unbekannter Schrein {}", arg);
                    return;
                }
                teleport(s->site.exit, 0.0, [this, yaw = s->site.yaw] {
                    registry_.get<Transform>(player_).yaw = yaw;
                    registry_.get<PlayerControl>(player_).flying = false;
                });
            } else if (cmd == "compass") {
                for (const auto& st : registry_.get<player::Inventory>(player_).slots)
                    if (st.id == player::ShrineNetwork::STONE_ITEM)
                        if (const auto b = shrines_.bearing(st.tag, tr.position, vs))
                            log::info("Portalstein ({}): {} {:.1f} km", st.tag, b->compass, b->meters / 1000.0);
            } else if (cmd == "stone") {
                const int left = registry_.get<player::Inventory>(player_).add(items_, player::ShrineNetwork::STONE_ITEM, 1, arg);
                if (left) log::info("Inventar voll");
                else log::info("Portalstein ({}) ins Inventar", arg);
            } else {
                log::info("{} bekannte Schreine", shrines_.shrines().size());
                for (const auto& s : shrines_.shrines()) {
                    const dvec3 m = s.site.pos * vs;
                    std::string sockets;
                    for (const auto& st : s.sockets.slots) sockets += st.empty() ? " [ ]" : " [" + st.tag + "]";
                    log::info("  {} bei ({:.0f}, {:.0f}, {:.0f}) m, {:.1f} km, {}{}, Sockel:{}{}", s.site.name, m.x, m.y, m.z,
                              glm::length(s.site.pos - tr.position) * vs / 1000.0, s.awakened ? "erweckt" : "schlafend",
                              s.site.link.empty() ? "" : ", fest mit " + s.site.link + (s.site.primal ? " (Urpaar)" : ""),
                              sockets, s.placeholder ? " (Platzhalter)" : "");
                    for (const auto& d : shrines_.destinations(s.site.name))
                        log::info("      -> {}: {}{}", d.name, player::linkStateName(d.state), d.via.empty() ? "" : " (" + d.via + ")");
                }
            }
        });
    c.bindFloat("player.shrine.awakenRadius", "Abstand zum Schrein, ab dem er zu Fuss erweckt wird (m)", shrines_.awakenRadius, 1.0f, 50.0f);
}

const player::ShrineNetwork::Shrine* Game::nearestShrine(dvec3 p, double radius) const {
    const player::ShrineNetwork::Shrine* best = nullptr;
    double bd = radius;
    for (const auto& s : shrines_.shrines()) {
        const double d = glm::length(s.site.pos - p);
        if (d < bd) bd = d, best = &s;
    }
    return best;
}

// Placeholder network until worldgen places shrines: "Start" in front of the player (primal pair with "Norden" far
// north, at once open), "Küste" a few km east (needs a stone and a visit). The stone for the coast lies at the
// northern shrine (the chain of the spec), the test chest (`usable test`) holds more stones.
void Game::placeTestShrines() {
    const double vs = voxelSize_;
    auto& tr = registry_.get<Transform>(player_);
    auto ground = [&](dvec2 xz) {
        const auto s = generator_->surfaceAt(xz.x, xz.y);
        return std::max(s.height, generator_->seaLevelVoxels());
    };
    auto make = [&](const std::string& name, dvec3 pos, float yaw, int sockets) {
        for (const dvec2 c : {dvec2(1.2, 1.0), dvec2(-1.2, 1.0), dvec2(1.2, -1.0), dvec2(-1.2, -1.0)})
            pos.y = std::min(pos.y, static_cast<double>(ground(dvec2(pos.x, pos.z) + c / vs))); // sinks into slopes
        player::ShrineSite s;
        s.id = std::hash<std::string>{}("test:" + name);
        s.name = name;
        s.pos = pos;
        s.yaw = yaw;
        const dvec2 e = dvec2(pos.x, pos.z) + dvec2(flatDir(yaw).x, flatDir(yaw).z) * (2.6 / vs);
        s.exit = dvec3(e.x, ground(e) + 0.05 / vs, e.y);
        s.sockets = sockets;
        return s;
    };
    shrines_.removePlaceholders();

    // Start: 4.5 m ahead, front towards the player, on the loaded ground.
    const dvec3 fwd = flatDir(tr.yaw);
    dvec3 p = tr.position + fwd * (4.5 / vs);
    if (const auto hit = world_->raycast(p + dvec3(0, 20.0 / vs, 0), dvec3(0, -1, 0), 60.0 / vs)) p.y = static_cast<double>(hit->voxel.y + 1);
    else p.y = ground(dvec2(p.x, p.z));
    const float faceYaw = tr.yaw + static_cast<float>(PI);
    auto start = make("Start", p, faceYaw, 2);
    start.link = "Norden";
    start.primal = true;
    // The exit of the start shrine is the loaded ground between player and shrine.
    start.exit = p + fwd * (-2.6 / vs);
    if (const auto hit = world_->raycast(start.exit + dvec3(0, 20.0 / vs, 0), dvec3(0, -1, 0), 60.0 / vs))
        start.exit.y = static_cast<double>(hit->voxel.y + 1);
    shrines_.add(start, true).awakened = true;

    // North: a cold place on land, preferably ~400 km to −z; searched on the planet map (fast; surfaceAt far away
    // builds hydrology tiles and costs about a second each).
    const PlanetMap* planet = generator_->planet();
    auto best = [&](auto score, double step = 10000.0, double range = 1200000.0) { // grid search
        dvec2 bestP(p.x, p.z - 400000.0 / vs);
        double bestS = 1e300;
        if (!planet) return bestP;
        for (double dz = -range; dz <= range; dz += step)
            for (double dx = -range; dx <= range; dx += step) {
                const dvec2 q(p.x + dx / vs, p.z + dz / vs);
                const dvec2 pp = generator_->planetPosition(q.x, q.y);
                const double sc = score(dx, dz, planet->elevationAt(pp.x, pp.y), planet->climateAt(pp.x, pp.y));
                if (sc < bestS) bestS = sc, bestP = q;
            }
        return bestP;
    };
    // Far north (latitude >= 62°) and not high up; else any cold land.
    dvec2 north = best([](double dx, double dz, float elev, const PlanetMap::ClimateSample& c) {
        if (elev < 20.0f || elev > 1200.0f || c.latitude < 62.0 || c.tempMean > -3.0f) return 1e300;
        return std::hypot(dx, dz + 400000.0);
    });
    if (north == dvec2(p.x, p.z - 400000.0 / vs))
        north = best([](double dx, double dz, float elev, const PlanetMap::ClimateSample& c) {
            if (elev < 20.0f || c.tempMean > -4.0f || dz > -100000.0) return 1e300;
            return std::hypot(dx, dz + 400000.0);
        });
    auto n = make("Norden", dvec3(north.x, ground(north), north.y), static_cast<float>(PI), 2); // front to the south
    n.link = "Start";
    n.primal = true;
    shrines_.add(n, true);
    // The stone for the coast lies next to the northern shrine.
    {
        const dvec3 f = flatDir(n.yaw), r(-f.z, 0.0, f.x);
        dvec3 sp = n.exit + (f * 1.3 + r * 0.4) / vs;
        sp.y = ground(dvec2(sp.x, sp.z));
        shrines_.addLooseStone({std::hash<std::string>{}("teststone:Küste"), sp, "Küste"});
    }

    // Coast: the lowest land 4–40 km from the start (then: near, east).
    const dvec2 coast = best([](double dx, double dz, float elev, const PlanetMap::ClimateSample&) {
        const double d = std::hypot(dx, dz);
        if (elev < 2.0f || d < 4000.0 || d > 40000.0) return 1e300;
        return elev * 1000.0 + d * 0.01 - dx * 0.005;
    }, 1000.0, 40000.0);
    shrines_.add(make("Küste", dvec3(coast.x, ground(coast), coast.y), static_cast<float>(-PI / 2), 1), true);

    for (const auto& s : shrines_.shrines())
        if (s.placeholder)
            log::info("Schrein {} bei ({:.0f}, {:.0f}, {:.0f}) m", s.site.name, s.site.pos.x * vs, s.site.pos.y * vs, s.site.pos.z * vs);
}

void Game::openShrineMenu(const std::string& name) {
    if (transit_.phase != 0) return;
    menu_.open("Portalschrein " + inQuotes(name), [this, name] {
        std::vector<player::MenuEntry> out;
        auto* here = shrines_.find(name);
        if (!here) return out;
        // Destinations.
        for (const auto& d : shrines_.destinations(name)) {
            player::MenuEntry m;
            m.label = "Reisen nach " + inQuotes(d.name);
            m.detail = player::linkStateName(d.state);
            m.enabled = d.state == player::LinkState::Open;
            if (m.enabled)
                m.action = [this, name, to = d.name] {
                    menu_.close();
                    updateMouseCapture();
                    travelTo(name, to);
                };
            out.push_back(std::move(m));
        }
        if (out.empty()) out.push_back({"Keine Ziele", "noch kein Stein, kein anderer Schrein erweckt", false, {}});
        // Sockets: take stones out.
        auto& inv = registry_.get<player::Inventory>(player_);
        int freeSockets = 0;
        for (size_t i = 0; i < here->sockets.slots.size(); ++i) {
            const auto& st = here->sockets.slots[i];
            if (st.empty()) {
                ++freeSockets;
                continue;
            }
            out.push_back({"Stein " + inQuotes(st.tag) + " entnehmen", std::format("Sockel {}", i + 1), true, [this, name, i] {
                               std::string why;
                               auto& inv = registry_.get<player::Inventory>(player_);
                               if (!shrines_.takeStone(name, static_cast<int>(i), inv, items_, why)) interaction_.notify(why);
                           }});
        }
        // Stones from the inventory: insert.
        std::vector<std::string> tags;
        for (const auto& st : inv.slots)
            if (!st.empty() && st.id == player::ShrineNetwork::STONE_ITEM && std::find(tags.begin(), tags.end(), st.tag) == tags.end())
                tags.push_back(st.tag);
        for (const auto& tag : tags) {
            player::MenuEntry m;
            m.label = "Stein " + inQuotes(tag) + " einsetzen";
            m.detail = tag == name ? "führt hierher" : freeSockets ? std::format("{} Sockel frei", freeSockets) : "alle Sockel belegt";
            m.enabled = tag != name && freeSockets > 0;
            m.action = [this, name, tag] {
                std::string why;
                auto& inv = registry_.get<player::Inventory>(player_);
                if (!shrines_.insertStone(name, inv, items_, tag, why)) interaction_.notify(why);
                else interaction_.notify(std::format("Stein {} eingesetzt", inQuotes(tag)));
            };
            out.push_back(std::move(m));
        }
        out.push_back({"Schließen", "", true, [this] {
                           menu_.close();
                           updateMouseCapture();
                       }});
        return out;
    });
    updateMouseCapture();
}

bool Game::travelTo(const std::string& from, const std::string& to) {
    if (transit_.phase != 0 || !shrines_.canTravel(from, to) || (!shrines_.find(to) && !generator_->isPortalShrine(to))) return false;
    cancelJump();
    transit_ = {};
    transit_.phase = 1;
    transit_.from = from;
    transit_.to = to;
    portalView_.choice[from] = to; // the portal shows this target from now on (D-R24)
    portalView_.choice[to] = from;
    log::info("Portal: {} -> {}", from, to);
    return true;
}

void Game::updateShrines(float dt) {
    const double vs = voxelSize_;
    auto& tr = registry_.get<Transform>(player_);
    auto& pc = registry_.get<PlayerControl>(player_);
    for (const auto& name : shrines_.update(tr.position, !pc.flying && transit_.phase == 0, dt, vs))
        interaction_.notify("Der Schrein " + inQuotes(name) + " ist erwacht.", 4.0f);

    if (transit_.phase == 0) return;
    transit_.t += dt;
    constexpr float fadeOut = 0.45f, fadeIn = 0.7f, minHold = 0.3f, maxHold = 30.0f;
    if (transit_.phase == 1 && transit_.t >= fadeOut) {
        // Behind the veil: move the traveller to the exit of the target shrine.
        const auto* src = shrines_.find(transit_.from);
        const auto* dst = shrines_.find(transit_.to);
        if (!dst && transit_.t < maxHold && generator_->isPortalShrine(transit_.to)) return; // its place is still being worked out
        if (!dst) {
            transit_.phase = 3, transit_.t = 0.0f;
            return;
        }
        if (!jumpsWait()) { // the picture goes on behind the veil until the land there is known (D-G61)
            if (!transit_.landing) transit_.landing = ground_->land(*generator_, toPoint(dst->site.exit, 0.0));
            if (!transit_.landing->done && transit_.t < maxHold) return;
        }
        player::PortalTravel ev{transit_.from, transit_.to, src ? src->site.pos : tr.position, dst->site.exit};
        auto& body = registry_.get<CharacterBody>(player_);
        tr.position = dst->site.exit;
        tr.yaw = dst->site.yaw;
        tr.pitch = 0.0f;
        body.position = tr.position;
        body.velocity = dvec3(0);
        pc.flying = false; // physics waits until the ground at the target is loaded (updateMovement)
        if (dst->site.reachable) shrines_.awaken(transit_.to); // only the primal pair is open before the first visit
        shrines_.notifyTravel(ev);
        log::info("Portal: angekommen in {} bei ({:.1f}, {:.1f}, {:.1f}) m", transit_.to, tr.position.x * vs, tr.position.y * vs,
                  tr.position.z * vs);
        transit_.phase = 2, transit_.t = 0.0f;
    } else if (transit_.phase == 2 && transit_.t >= minHold && (world_->isLoadedAround(tr.position) || transit_.t > maxHold)) {
        // Something may lie where one arrives (a log, a player's wall): stand on it, not in it.
        auto& body = registry_.get<CharacterBody>(player_);
        if (const auto hit = world_->raycast(tr.position + dvec3(0, 2.0 / vs, 0), dvec3(0, -1, 0), 2.0 / vs)) tr.position.y = body.position.y = static_cast<double>(hit->voxel.y + 1);
        transit_.phase = 3, transit_.t = 0.0f;
    } else if (transit_.phase == 3 && transit_.t >= fadeIn) {
        transit_ = {};
    }
}

float Game::transitVeil() const {
    switch (transit_.phase) {
    case 1: return std::clamp(transit_.t / 0.45f, 0.0f, 1.0f);
    case 2: return 1.0f;
    case 3: return 1.0f - std::clamp(transit_.t / 0.7f, 0.0f, 1.0f);
    default: return 0.0f;
    }
}

void Game::drawShrineUi() {
    // The picture itself warps into a tunnel of light (portalwarp.glsl, D-R24); here only the caption.
    const float a = transitVeil();
    if (a <= 0.0f) return;
    const ImGuiIO& io = ImGui::GetIO();
    if (transit_.phase == 2) {
        const std::string text = "Reise nach " + inQuotes(transit_.to) + " ...";
        const ImVec2 ts = ImGui::CalcTextSize(text.c_str());
        const ImVec2 at((io.DisplaySize.x - ts.x) * 0.5f, io.DisplaySize.y * 0.72f); // below the bright middle of the tunnel
        ImDrawList* dl = ImGui::GetForegroundDrawList();
        dl->AddText(ImVec2(at.x + 1.5f, at.y + 1.5f), ImGui::GetColorU32(ImVec4(0.04f, 0.10f, 0.20f, 0.85f)), text.c_str());
        dl->AddText(at, ImGui::GetColorU32(ImVec4(1.0f, 1.0f, 1.0f, 1.0f)), text.c_str());
    }
}

void Game::appendShrineInstances(std::vector<VoxelInstance>& out) {
    const double vs = voxelSize_;
    const dvec3 eye = view_.head;
    auto model = [&](const std::string& id, const player::ItemDef*& def) {
        def = items_.find(id);
        const auto m = def ? itemModels_.find(id) : itemModels_.end();
        return m == itemModels_.end() ? -1 : m->second;
    };
    u32 n = 0;
    for (const auto& s : shrines_.shrines()) {
        ++n;
        // Shrines the world draws: only the stones in their sockets.
        if (s.site.model.empty() && glm::length(s.site.pos - eye) * vs < 200.0)
            for (size_t i = 0; i < std::min(s.sockets.slots.size(), s.site.socketPos.size()); ++i) {
                const player::ItemDef* sd = nullptr;
                const int sid = s.sockets.slots[i].empty() ? -1 : model(player::ShrineNetwork::STONE_ITEM, sd);
                if (sid < 0) continue;
                VoxelInstance st;
                st.model = static_cast<u32>(sid);
                st.pos = s.site.socketPos[i];
                st.rot = glm::angleAxis(-s.site.yaw, vec3(0, 1, 0));
                st.scale = sd->voxel / voxelSize_;
                st.id = 0xFFFD8000u + n * 4 + static_cast<u32>(i);
                out.push_back(st);
            }
        if (s.site.model.empty() || glm::length(s.site.pos - eye) * vs > 400.0) continue;
        const player::ItemDef* def = nullptr;
        const int id = model(s.site.model, def);
        if (id < 0) continue;
        VoxelInstance vi;
        vi.model = static_cast<u32>(id);
        vi.pos = s.site.pos;
        vi.rot = glm::angleAxis(-s.site.yaw, vec3(0, 1, 0));
        vi.scale = def->voxel / voxelSize_;
        vi.id = 0xFFFD0000u + n;
        out.push_back(vi);
        // Stones in the sockets: on the step in front of the portal.
        for (size_t i = 0; i < s.sockets.slots.size(); ++i) {
            if (s.sockets.slots[i].empty()) continue;
            const player::ItemDef* sd = nullptr;
            const int sid = model(player::ShrineNetwork::STONE_ITEM, sd);
            if (sid < 0) continue;
            const double x = (static_cast<double>(i) - (s.sockets.slots.size() - 1) * 0.5) * 0.45;
            const dvec3 local(x, 0.15, -0.92); // meters, model space (front −z)
            const dvec3 w = dvec3(glm::angleAxis(-s.site.yaw, vec3(0, 1, 0)) * vec3(local));
            VoxelInstance st;
            st.model = static_cast<u32>(sid);
            st.pos = s.site.pos + w / vs;
            st.rot = vi.rot;
            st.scale = sd->voxel / voxelSize_;
            st.id = 0xFFFD8000u + n * 4 + static_cast<u32>(i);
            out.push_back(st);
        }
    }
    // Loose stones.
    n = 0;
    for (const auto& st : shrines_.stonesNear(eye, 120.0 / vs)) {
        const player::ItemDef* sd = nullptr;
        const int sid = model(player::ShrineNetwork::STONE_ITEM, sd);
        if (sid < 0) break;
        VoxelInstance vi;
        vi.model = static_cast<u32>(sid);
        vi.pos = st.pos;
        vi.rot = glm::angleAxis(static_cast<float>(st.id % 628) * 0.01f, vec3(0, 1, 0));
        vi.scale = sd->voxel / voxelSize_;
        vi.id = 0xFFFC0000u + ++n;
        out.push_back(vi);
    }
}

} // namespace game
