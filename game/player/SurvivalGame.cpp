// Game side of real survival (D-P10, docs/ideas/ueberleben.md): harm from cold, heat, water, falls and lava, dying and
// waking up at the last fire, the belongings left behind, clothing, campfires and the display. The weather at the body
// comes from BodyClimate (D-W44, game/BodyWeather.cpp); clothing and fires go back into it (addSurvivalSurroundings).
#include "../Game.hpp"

#include "core/Log.hpp"
#include "core/Paths.hpp"

#include <utility>
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>

namespace game {

namespace {
constexpr u32 FIRE_INSTANCE_ID = 0xFFFD0000u;

// Compass word for a direction on the map (-z = north).
const char* compass(dvec2 d) {
    static const char* names[] = {"Norden", "Nordosten", "Osten", "Südosten", "Süden", "Südwesten", "Westen", "Nordwesten"};
    const double a = std::atan2(d.x, -d.y); // 0 = north, clockwise
    const int i = static_cast<int>(std::lround(a / (3.14159265358979 / 4.0)));
    return names[((i % 8) + 8) % 8];
}

dvec3 flatForward(float yaw) { return dvec3(std::sin(yaw), 0.0, -std::cos(yaw)); }

// First solid voxel below `from` (through water, past grass and flowers): the top of it, or nothing within `range`.
std::optional<i64> groundBelow(const World& world, const MaterialRegistry& mats, dvec3 from, double range) {
    while (range > 0.0) {
        const auto hit = world.raycast(from, dvec3(0, -1, 0), range);
        if (!hit) return std::nullopt;
        if (!mats.isPlant(hit->material)) return hit->voxel.y + 1;
        const double step = std::max(hit->distance, 0.0) + 1.0;
        from.y -= step;
        range -= step;
    }
    return std::nullopt;
}
} // namespace

void Game::initSurvival() {
    try {
        survival_.load(nlohmann::json::parse(paths::readText(paths::asset("survival.json")), nullptr, true, true));
    } catch (const std::exception& e) {
        log::error("survival.json: {} (Standardwerte)", e.what());
    }
    auto material = [this](const std::string& name) {
        try {
            return materials_->id(name);
        } catch (const std::exception& e) {
            log::error("survival.json: Material {} fehlt ({})", name, e.what());
            return AIR;
        }
    };
    emberMat_ = material(survival_.fire.ember);
    ashMat_ = material(survival_.fire.ash);
    initBarometer(); // D-W53
    for (const auto& id : survival_.startKit)
        if (!items_.find(id)) log::error("survival.json: startKit nennt unbekannten Gegenstand {}", id);
    for (const auto& id : survival_.supplies)
        if (!items_.find(id)) log::error("survival.json: supplies nennt unbekannten Gegenstand {}", id);
    for (const auto& it : items_.items())
        for (const auto& [part, color] : it.wear.look)
            if (player::PlayerAvatar::colorIndex(part) < 0) log::error("items.json: {}: wear.look nennt unbekannte Koerperfarbe {}", it.id, part);

    registry_.emplace_or_replace<player::Vitals>(player_);
    registry_.emplace_or_replace<player::Clothing>(player_);
    spawnPos_ = registry_.get<Transform>(player_).position;
    {
        auto& inv = registry_.get<player::Inventory>(player_);
        for (const auto& id : survival_.startKit)
            if (items_.find(id)) inv.add(items_, id, 1);
    }

    Console& c = *console_;
    using Args = Console::Args;
    c.addCommand("health", "health [<lp> | hurt <lp> | kill | full]",
                 "Leben, Atem, Wärme und Aufwachpunkt (D-P10); setzt die Lebenspunkte, fügt Schaden zu oder stirbt (nur im Überleben)",
                 [this](const Args& a) {
                     auto& v = registry_.get<player::Vitals>(player_);
                     if (v.health < 0.0f) v.health = survival_.health;
                     if (v.breath < 0.0f) v.breath = survival_.breath;
                     if (a.size() >= 2) {
                         if (a[1] == "kill") dieNow(player::Harm::Other);
                         else if (a[1] == "full") v.health = survival_.health, v.breath = survival_.breath;
                         else if (a[1] == "hurt" && a.size() >= 3) {
                             v.health -= std::stof(a[2]);
                             v.hurt = 1.0f;
                             v.lastHarm = player::Harm::Other;
                             if (v.health <= 0.0f) dieNow(player::Harm::Other);
                         } else v.health = std::clamp(std::stof(a[1]), 0.0f, survival_.health);
                     }
                     const auto eff = player::clothingEffect(registry_.get<player::Clothing>(player_), items_);
                     log::info("Leben {:.0f}/{:.0f}, Atem {:.0f}/{:.0f} s, kalt {:.2f}, heiss {:.2f}, zittert {:.0f} %, Kleidung +{:.1f} clo ({:.0f} % regendicht){}{}",
                               v.health, survival_.health, v.breath, survival_.breath, bodyClimate_.cold(), bodyClimate_.hot(),
                               100.0f * bodyClimate_.shivering(), eff.clo, 100.0f * eff.waterproof, survivalMode() ? "" : " (Kreativ: kein Schaden)",
                               v.dying() ? std::format(", stirbt (Phase {}, {:.1f} s)", v.phase, v.t) : "");
                     const dvec3 w = (v.hasWake ? v.wakeAt : spawnPos_) * static_cast<double>(voxelSize_);
                     log::info("  Aufwachen {} bei ({:.1f}, {:.1f}, {:.1f}) m{}", v.hasWake ? "am Feuer" : "am Start", w.x, w.y, w.z,
                               v.hasBelongings ? std::format(", Sachen bei ({:.1f}, {:.1f}, {:.1f}) m", v.belongings.x * voxelSize_,
                                                             v.belongings.y * voxelSize_, v.belongings.z * voxelSize_)
                                               : "");
                 });
    c.addCommand("wear", "wear [<gegenstand> | off <kopf|koerper|haende|fuesse|alles>]",
                 "Zeigt die Kleidung oder zieht ein Kleidungsstück aus dem Inventar an bzw. aus (D-P10)", [this](const Args& a) {
                     auto& cl = registry_.get<player::Clothing>(player_);
                     if (a.size() >= 3 && a[1] == "off") {
                         static const char* names[] = {"kopf", "koerper", "haende", "fuesse"};
                         for (int s = 0; s < player::WEAR_COUNT; ++s)
                             if (a[2] == names[s] || a[2] == "alles") takeOff(s);
                     } else if (a.size() >= 2) {
                         auto& inv = registry_.get<player::Inventory>(player_);
                         bool found = false;
                         for (size_t i = 0; i < inv.slots.size() && !found; ++i)
                             if (inv.slots[i].id == a[1]) found = wearItem(static_cast<int>(i));
                         if (!found) log::error("wear: {} ist kein Kleidungsstueck im Inventar", a[1]);
                     }
                     for (int s = 0; s < player::WEAR_COUNT; ++s) {
                         const player::ItemDef* d = cl.worn[s].empty() ? nullptr : items_.find(cl.worn[s]);
                         log::info("  {}: {}", player::wearSlotName(s), d ? std::format("{} ({:.1f} clo, {:.0f} % regendicht)", d->name, d->wear.clo,
                                                                                        100.0f * d->wear.waterproof)
                                                                          : std::string("-"));
                     }
                     const auto eff = player::clothingEffect(cl, items_);
                     log::info("Kleidung: Grundkleidung {:.1f} clo + {:.1f} clo, {:.0f} % regendicht", bodyClimate_.params.clothing, eff.clo,
                               100.0f * eff.waterproof);
                 });
    c.addCommand("campfire", "campfire [build | list | out | wood <s>]",
                 "Lagerfeuer (D-P10): vor dem Spieler bauen (im Überleben aus Holz), auflisten, das nächste löschen oder seine Brenndauer setzen",
                 [this](const Args& a) {
                     const dvec3 p = registry_.get<Transform>(player_).position;
                     entt::entity nearest = entt::null;
                     double best = 1e30;
                     for (auto [e, f] : registry_.view<player::Campfire>().each())
                         if (const double d = glm::distance(f.ember, p); d < best) best = d, nearest = e;
                     const std::string cmd = a.size() >= 2 ? a[1] : "list";
                     if (cmd == "build") {
                         buildCampfire();
                     } else if (cmd == "out" && nearest != entt::null) {
                         auto& f = registry_.get<player::Campfire>(nearest);
                         f.lit = false;
                         setFireEmbers(f, false);
                     } else if (cmd == "wood" && a.size() >= 3 && nearest != entt::null) {
                         auto& f = registry_.get<player::Campfire>(nearest);
                         f.fuel = std::stof(a[2]);
                         if (!f.lit && f.fuel > 0.0f) f.lit = true, setFireEmbers(f, true);
                     }
                     for (auto [e, f] : registry_.view<player::Campfire>().each())
                         log::info("  Feuer {} bei ({:.1f}, {:.1f}, {:.1f}) m, {:.0f} m weg: {}, Holz fuer {:.0f} s, nass {:.0f} %, offen {:.0f} %{}", f.id,
                                   f.ember.x * voxelSize_, f.ember.y * voxelSize_, f.ember.z * voxelSize_, glm::distance(f.ember, p) * voxelSize_,
                                   f.lit ? "brennt" : "aus", f.fuel, 100.0f * f.wet, 100.0f * f.open,
                                   e == nearest && f.lit ? std::format(", +{:.0f} C hier", player::fireHeat(survival_.fire, static_cast<float>(best * voxelSize_))) : "");
                 });
    c.bindBool("survival.harm", "Im Ueberleben schaden Kaelte, Hitze, Wasser, Stuerze und Lava (D-P10)", survivalHarm_);
    c.bindFloat("survival.regen", "Lebenspunkte je Sekunde, solange es dem Koerper gut geht (D-P10)", survival_.regen, 0.0f, 100.0f);
    c.bindFloat("survival.harmAtOne", "Lebenspunkte je Sekunde bei toedlicher Kaelte oder Hitze (D-P10)", survival_.harmAtOne, 0.0f, 100.0f);
}

bool Game::survivalDying() const {
    const auto* v = registry_.valid(player_) ? registry_.try_get<player::Vitals>(player_) : nullptr;
    return v && v->dying();
}

float Game::survivalStaminaFactor() const {
    if (!survivalMode() || !survivalHarm_) return 1.0f;
    return player::staminaFactor(survival_, bodyClimate_.cold(), bodyClimate_.hot());
}

float Game::survivalHandFactor() const {
    if (!survivalMode() || !survivalHarm_) return 1.0f;
    return player::handFactor(survival_, bodyClimate_.shivering());
}

void Game::applySurvivalEffects() {
    auto& loco = registry_.get<Locomotion>(player_);
    if (survivalDying()) {
        loco.wish = dvec3(0.0);
        return;
    }
    if (!survivalMode() || !survivalHarm_ || loco.mode != Locomotion::Mode::Walk) return;
    const double k = player::walkFactor(survival_, bodyClimate_.cold(), bodyClimate_.hot());
    loco.wish.x *= k;
    loco.wish.z *= k;
}

void Game::addSurvivalSurroundings(BodyClimate::Surroundings& s) const {
    if (!registry_.valid(player_) || !registry_.all_of<player::Clothing, CharacterBody>(player_)) return;
    const auto eff = player::clothingEffect(registry_.get<player::Clothing>(player_), items_);
    s.clothing += eff.clo;
    s.waterproof = std::max(s.waterproof, eff.waterproof);
    const auto& body = registry_.get<CharacterBody>(player_);
    const dvec3 chest = body.position + dvec3(0.0, 0.5 * body.height, 0.0);
    float heat = 0.0f;
    for (auto [e, f] : registry_.view<const player::Campfire>().each())
        if (f.lit) heat += player::fireHeat(survival_.fire, static_cast<float>(glm::distance(f.ember, chest) * voxelSize_)) * (1.0f - 0.5f * f.wet);
    s.radiant += std::min(heat, survival_.fire.maxHeat);
}

void Game::updateSurvival(float dt) {
    survivalClock_ += dt;
    updateFires(dt);
    // Belongings that were picked up go away.
    {
        std::vector<entt::entity> gone;
        for (auto [e, box] : registry_.view<player::Container>().each())
            if (box.takeAll && box.contents.usedSlots() == 0) gone.push_back(e);
        registry_.destroy(gone.begin(), gone.end());
        if (!gone.empty()) {
            auto& v = registry_.get<player::Vitals>(player_);
            v.hasBelongings = false;
            for (auto [e, tr, box] : registry_.view<Transform, player::Container>().each())
                if (box.takeAll) v.hasBelongings = true, v.belongings = tr.position;
            selectHotbar(hotbar_); // the tools are back in their slots
        }
    }
    auto& v = registry_.get<player::Vitals>(player_);
    if (v.dying()) {
        updateDying(dt);
        return;
    }
    auto& body = registry_.get<CharacterBody>(player_);
    const auto& pc = registry_.get<PlayerControl>(player_);
    const auto& tr = registry_.get<Transform>(player_);
    const double vs = voxelSize_;
    const bool climbing = registry_.get<player::ClimbState>(player_).climbing;
    auto keepCalm = [&] {
        v.lastVy = body.velocity.y * vs;
        v.wasOnGround = true;
        v.hurt = std::max(0.0f, v.hurt - dt);
    };
    if (!survivalMode()) return keepCalm();
    if (!suppliesPlaced_) placeSupplies();
    if (!survivalHarm_ || pc.flying || pc.noclip || transit_.phase != 0 || !world_->isLoadedAround(tr.position)) return keepCalm();

    player::VitalsInput in;
    in.dt = dt;
    in.cold = bodyClimate_.cold();
    in.hot = bodyClimate_.hot();
    auto at = [&](double height) {
        bool loaded = false;
        const MaterialId m = world_->voxel(i64vec3(glm::floor(body.position + dvec3(0.0, height, 0.0))), &loaded);
        return loaded ? m : AIR;
    };
    in.headUnderWater = materials_->isWater(at(0.93 * body.height));
    in.inLava = materials_->isLava(at(0.05 / vs)) || materials_->isLava(at(0.5 / vs));
    const bool ground = body.onGround;
    if (ground && !v.wasOnGround && !body.inLiquid && !climbing) in.impact = static_cast<float>(std::max(0.0, -v.lastVy));
    v.wasOnGround = ground || body.inLiquid || climbing;
    v.lastVy = body.velocity.y * vs;
    in.avalanche = std::min(survival_.avalanche * avalancheGrip_ * dt, std::max(survival_.avalancheMost - carriedHarm_, 0.0f)); // D-W50
    carriedHarm_ += in.avalanche;
    in.tree = std::exchange(treeFalls_.pending, 0.0f); // D-W59
    if (avalancheGrip_ > 0.05f) in.impact = 0.0f; // tumbling down in the snow, not falling
    std::string warn;
    const bool died = player::updateVitals(v, survival_, in, warn);
    if (!warn.empty()) interaction_.notify(warn, 4.0f);
    if (in.impact > survival_.fallSafe && !died) log::info("Sturz: {:.1f} m/s, Leben {:.0f}", in.impact, v.health);
    if (died) dieNow(v.cause);
}

void Game::dieNow(player::Harm cause) {
    auto& v = registry_.get<player::Vitals>(player_);
    if (v.dying()) return;
    v.phase = 1;
    v.t = 0.0f;
    v.cause = cause;
    v.health = 0.0f;
    closePlayerUi();
    const auto& body = registry_.get<CharacterBody>(player_);
    const double vs = voxelSize_;
    // The belongings stay where it happened: on the ground below (through water).
    auto& inv = registry_.get<player::Inventory>(player_);
    if (inv.usedSlots() > 0) {
        dvec3 p = body.position;
        if (const auto g = groundBelow(*world_, *materials_, p + dvec3(0.0, 0.5 / vs, 0.0), 200.0 / vs)) p.y = static_cast<double>(*g);
        const entt::entity e = registry_.create();
        registry_.emplace<Transform>(e).position = p;
        auto& box = registry_.emplace<player::Container>(e);
        box.label = "Deine Sachen";
        box.closed = box.open = "bundle";
        box.takeAll = true;
        box.yaw = registry_.get<Transform>(player_).yaw;
        box.contents = inv;          // same slots: picked up, everything returns to its place
        inv = player::Inventory{};   // empty, same size
        inv.slots.resize(box.contents.slots.size());
        registry_.emplace<player::Usable>(e, containerUsable(box));
        v.hasBelongings = true;
        v.belongings = p;
        rightHandItem_.clear();
        survivalBlock_.clear();
    }
    log::info("Tod: {} bei ({:.1f}, {:.1f}, {:.1f}) m", player::deathText(cause), body.position.x * vs, body.position.y * vs, body.position.z * vs);
}

void Game::updateDying(float dt) {
    auto& v = registry_.get<player::Vitals>(player_);
    auto& tr = registry_.get<Transform>(player_);
    auto& body = registry_.get<CharacterBody>(player_);
    auto& pc = registry_.get<PlayerControl>(player_);
    const double vs = voxelSize_;
    v.t += dt;
    if (v.phase == 1 && v.t >= survival_.deathFade) {
        // Behind the veil: wake up at the last fire, or at the start.
        cancelJump();
        tr.position = v.hasWake ? v.wakeAt : spawnPos_;
        if (v.hasWake) tr.yaw = v.wakeYaw;
        tr.pitch = 0.0f;
        body.position = tr.position;
        body.velocity = dvec3(0.0);
        pc.flying = false;
        bodyClimate_.reset();
        v.health = 0.6f * survival_.health;
        v.breath = survival_.breath;
        v.hurt = 0.0f;
        v.coldWarned = v.hotWarned = 0;
        v.phase = 2, v.t = 0.0f;
    } else if (v.phase == 2 && v.t >= 0.4f && (world_->isLoadedAround(tr.position) || v.t > 30.0f)) {
        // Stand on the ground there (the start may lie in the air: --pos, a bookmark), never fall again on waking.
        // The fine voxels only reach a few dozen meters around the camera: below that the generator knows the ground.
        if (const auto g = groundBelow(*world_, *materials_, tr.position + dvec3(0, 2.0 / vs, 0), 600.0 / vs))
            tr.position.y = static_cast<double>(*g);
        else
            tr.position.y = std::min(tr.position.y, std::ceil(static_cast<double>(generator_->surfaceAt(tr.position.x, tr.position.z).height)) + 0.3 / vs);
        body.position = tr.position;
        body.velocity = dvec3(0.0);
        v.lastVy = 0.0;
        v.wasOnGround = true;
        v.phase = 3, v.t = 0.0f;
    } else if (v.phase == 3 && v.t >= survival_.wakeFade) {
        v.phase = 0, v.t = 0.0f;
        interaction_.notify(v.hasBelongings ? "Du wachst auf. Deine Sachen liegen noch dort, wo es dich erwischt hat." : "Du wachst auf.", 5.0f);
        log::info("Aufgewacht bei ({:.1f}, {:.1f}, {:.1f}) m", tr.position.x * vs, tr.position.y * vs, tr.position.z * vs);
    }
}

// --- Campfires ---

void Game::setFireEmbers(const player::Campfire& f, bool lit) {
    const MaterialId m = lit ? emberMat_ : ashMat_;
    if (m == AIR) return;
    world_->editSphere(f.ember, survival_.fire.emberRadius / voxelSize_, m);
}

std::optional<dvec3> Game::groundAhead(double meters) const {
    const double vs = voxelSize_;
    const auto& tr = registry_.get<Transform>(player_);
    const dvec3 p = tr.position + flatForward(tr.yaw) * (meters / vs);
    const auto top = groundBelow(*world_, *materials_, p + dvec3(0.0, 1.5 / vs, 0.0), 4.0 / vs);
    if (!top) return std::nullopt;
    return dvec3(std::floor(p.x) + 0.5, static_cast<double>(*top), std::floor(p.z) + 0.5);
}

// A clear place to build on: grass and flowers go (only plants, walls and stones stay).
void Game::clearPlants(dvec3 base, double radius, double height) {
    const double vs = voxelSize_;
    const int r = static_cast<int>(std::ceil(radius / vs)), h = static_cast<int>(std::ceil(height / vs));
    const i64vec3 c(glm::floor(base));
    for (int bz = -r; bz < r; bz += 2)
        for (int bx = -r; bx < r; bx += 2) {
            if ((bx + 1) * (bx + 1) + (bz + 1) * (bz + 1) > r * r) continue;
            for (int by = 0; by < h; by += 2) {
                bool plant = false, solid = false;
                for (int i = 0; i < 8; ++i) {
                    const MaterialId m = world_->voxel(c + i64vec3(bx + (i & 1), by + ((i >> 1) & 1), bz + (i >> 2)));
                    plant |= materials_->isPlant(m);
                    solid |= m != AIR && !materials_->isPlant(m) && !materials_->isLiquid(m);
                }
                if (plant && !solid) world_->editSphere(dvec3(c + i64vec3(bx, by, bz)) + 1.0, 1.0f, AIR);
            }
        }
}

bool Game::buildCampfire() {
    const auto& fr = survival_.fire;
    auto& inv = registry_.get<player::Inventory>(player_);
    const bool pay = survivalMode();
    if (pay && inv.count(fr.wood) < fr.build) {
        interaction_.notify(std::format("Für ein Lagerfeuer brauchst du {} Holz (du hast {}).", fr.build, inv.count(fr.wood)));
        return false;
    }
    const double vs = voxelSize_;
    const auto& tr = registry_.get<Transform>(player_);
    const dvec3 fwd = flatForward(tr.yaw);
    const dvec3 p = tr.position + fwd * (1.6 / vs);
    const auto hit = world_->raycast(p + dvec3(0.0, 1.5 / vs, 0.0), dvec3(0, -1, 0), 4.0 / vs);
    const auto top = groundBelow(*world_, *materials_, p + dvec3(0.0, 1.5 / vs, 0.0), 4.0 / vs);
    if (!hit || !top) {
        interaction_.notify("Hier ist kein Boden für ein Feuer.");
        return false;
    }
    const i64 ground = *top;
    const dvec3 base(std::floor(p.x) + 0.5, static_cast<double>(ground), std::floor(p.z) + 0.5);
    auto at = [&](double up) { return world_->voxel(i64vec3(glm::floor(base + dvec3(0.0, up, 0.0)))); };
    if (materials_->isLiquid(at(0.5)) || materials_->isLiquid(hit->material)) {
        interaction_.notify("Im Wasser brennt kein Feuer.");
        return false;
    }
    if (world_->blocks(i64vec3(glm::floor(base + dvec3(0.0, 0.6 / vs, 0.0))))) {
        interaction_.notify("Hier ist zu wenig Platz für ein Feuer.");
        return false;
    }
    clearPlants(base, 0.9, 1.2);
    if (pay) inv.remove(fr.wood, fr.build);
    const entt::entity e = registry_.create();
    registry_.emplace<Transform>(e).position = base;
    auto& f = registry_.emplace<player::Campfire>(e);
    f.id = nextFireId_++;
    f.lit = true;
    f.fuel = std::min(fr.maxBurn, static_cast<float>(fr.build) * fr.burnPerWood);
    f.yaw = static_cast<float>(f.id) * 2.39996f + tr.yaw;
    f.ember = base;
    setFireEmbers(f, true);
    player::Usable u;
    u.label = "Lagerfeuer";
    u.verb = "Holz nachlegen";
    u.center = vec3(0.0f, 0.2f, 0.0f);
    u.halfExtent = vec3(0.42f, 0.25f, 0.42f);
    u.onUse = [this](entt::entity self, player::UseContext&) { useCampfire(self); };
    registry_.emplace<player::Usable>(e, std::move(u));
    auto& v = registry_.get<player::Vitals>(player_);
    v.hasWake = true;
    v.wakeAt = base - fwd * (1.3 / vs);
    v.wakeYaw = tr.yaw;
    interaction_.notify("Das Feuer brennt. Hier wachst du auf, wenn dir etwas zustößt.", 4.0f);
    log::info("Lagerfeuer {} bei ({:.1f}, {:.1f}, {:.1f}) m", f.id, base.x * vs, base.y * vs, base.z * vs);
    return true;
}

void Game::useCampfire(entt::entity fire) {
    const auto& fr = survival_.fire;
    auto& f = registry_.get<player::Campfire>(fire);
    auto& inv = registry_.get<player::Inventory>(player_);
    const bool pay = survivalMode();
    if (!f.lit && f.wet > 0.5f) {
        interaction_.notify("Die Feuerstelle ist zu nass zum Anzünden.");
        return;
    }
    if (f.lit && f.fuel > fr.maxBurn - 0.5f * fr.burnPerWood * static_cast<float>(fr.feed)) {
        interaction_.notify("Das Feuer ist gut versorgt.");
    } else {
        if (pay && inv.count(fr.wood) < fr.feed) {
            interaction_.notify(std::format("Du brauchst {} Holz (du hast {}).", fr.feed, inv.count(fr.wood)));
            return;
        }
        if (pay) inv.remove(fr.wood, fr.feed);
        f.fuel = std::min(fr.maxBurn, std::max(f.fuel, 0.0f) + static_cast<float>(fr.feed) * fr.burnPerWood);
        if (!f.lit) {
            f.lit = true;
            setFireEmbers(f, true);
        }
        interaction_.notify(std::format("Holz nachgelegt, das Feuer brennt noch etwa {:.0f} min. Hier wachst du auf.", std::ceil(f.fuel / 60.0f)), 4.0f);
    }
    // Wake up here, on the side one stands, facing the fire.
    const double vs = voxelSize_;
    const dvec3 p = registry_.get<Transform>(player_).position;
    dvec3 away(p.x - f.ember.x, 0.0, p.z - f.ember.z);
    away = glm::length(away) > 1e-3 ? glm::normalize(away) : dvec3(0, 0, 1);
    auto& v = registry_.get<player::Vitals>(player_);
    v.hasWake = true;
    v.wakeAt = dvec3(f.ember.x, p.y, f.ember.z) + away * (1.3 / vs);
    v.wakeYaw = static_cast<float>(std::atan2(-away.x, away.z));
}

void Game::updateFires(float dt) {
    const AtmosphereState& w = weather_.state();
    const double vs = voxelSize_;
    const dvec3 me = registry_.get<Transform>(player_).position;
    for (auto [e, f, u] : registry_.view<player::Campfire, player::Usable>().each()) {
        if ((f.probe -= dt) <= 0.0f) { // is there a roof or a crown above it?
            f.probe = 2.0f;
            const auto hit = world_->raycast(f.ember + dvec3(0.0, 0.7 / vs, 0.0), dvec3(0, 1, 0), 30.0 / vs);
            f.open = !hit ? 1.0f : materials_->get(hit->material).acoustic == "foliage" || materials_->get(hit->material).acoustic == "leaves" ? 0.35f : 0.0f;
        }
        const auto ev = player::updateFire(f, survival_.fire, dt, w.rain, w.snow);
        if (ev != player::FireEvent::None) {
            setFireEmbers(f, false);
            if (glm::distance(f.ember, me) * vs < 40.0)
                interaction_.notify(ev == player::FireEvent::RainedOut ? "Der Regen hat das Feuer gelöscht." : "Das Feuer ist heruntergebrannt.", 4.0f);
            log::info("Lagerfeuer {} ist aus ({})", f.id, ev == player::FireEvent::RainedOut ? "Regen" : "abgebrannt");
        }
        u.verb = f.lit ? "Holz nachlegen" : "anzünden";
    }
}

void Game::placeSupplies() {
    if (survival_.supplies.empty()) {
        suppliesPlaced_ = true;
        return;
    }
    const double vs = voxelSize_;
    dvec3 p = spawnPos_ + dvec3(2.0 / vs, 0.0, -1.0 / vs);
    if (!world_->isLoadedAround(p)) return;
    suppliesPlaced_ = true;
    if (const auto g = groundBelow(*world_, *materials_, p + dvec3(0.0, 4.0 / vs, 0.0), 600.0 / vs)) p.y = static_cast<double>(*g);
    else p.y = std::ceil(static_cast<double>(generator_->surfaceAt(p.x, p.z).height)); // below the fine voxels
    const entt::entity e = registry_.create();
    registry_.emplace<Transform>(e).position = p;
    auto& box = registry_.emplace<player::Container>(e);
    box.label = "Kleiderkiste";
    box.yaw = 1.2f;
    for (const auto& id : survival_.supplies)
        if (items_.find(id)) box.contents.add(items_, id, 1);
    registry_.emplace<player::Usable>(e, containerUsable(box));
    log::info("Kleiderkiste bei ({:.1f}, {:.1f}, {:.1f}) m", p.x * vs, p.y * vs, p.z * vs);
}

// --- Clothing ---

bool Game::wearItem(int inventorySlot) {
    auto& inv = registry_.get<player::Inventory>(player_);
    if (inventorySlot < 0 || inventorySlot >= static_cast<int>(inv.slots.size())) return false;
    player::ItemStack& st = inv.slots[inventorySlot];
    const player::ItemDef* d = st.empty() ? nullptr : items_.find(st.id);
    const int slot = d ? player::wearSlot(d->wear.slot) : -1;
    if (slot < 0) return false;
    auto& cl = registry_.get<player::Clothing>(player_);
    const std::string old = cl.worn[slot];
    cl.worn[slot] = st.id;
    if (--st.count <= 0) st = {};
    if (!old.empty() && inv.add(items_, old, 1) > 0) interaction_.notify("Das Inventar ist voll."); // cannot happen: a slot came free
    updateOutfit();
    interaction_.notify(d->name + " angezogen");
    return true;
}

bool Game::takeOff(int slot) {
    auto& cl = registry_.get<player::Clothing>(player_);
    if (slot < 0 || slot >= player::WEAR_COUNT || cl.worn[slot].empty()) return false;
    if (registry_.get<player::Inventory>(player_).add(items_, cl.worn[slot], 1) > 0) {
        interaction_.notify("Das Inventar ist voll.");
        return false;
    }
    const player::ItemDef* d = items_.find(cl.worn[slot]);
    cl.worn[slot].clear();
    updateOutfit();
    if (d) interaction_.notify(d->name + " ausgezogen");
    return true;
}

void Game::updateOutfit() {
    if (!avatar_) return;
    std::vector<std::pair<int, vec3>> colors;
    for (const std::string& id : registry_.get<player::Clothing>(player_).worn)
        if (const player::ItemDef* d = id.empty() ? nullptr : items_.find(id))
            for (const auto& [part, color] : d->wear.look)
                if (const int i = player::PlayerAvatar::colorIndex(part); i > 0) colors.emplace_back(i, color);
    avatar_->setOutfit(colors);
}

void Game::drawClothing() {
    auto& cl = registry_.get<player::Clothing>(player_);
    ImGui::SeparatorText("Kleidung");
    for (int s = 0; s < player::WEAR_COUNT; ++s) {
        ImGui::PushID(1000 + s);
        if (s) ImGui::SameLine();
        const player::ItemDef* d = cl.worn[s].empty() ? nullptr : items_.find(cl.worn[s]);
        if (ImGui::Button(std::format("{}\n{}", player::wearSlotName(s), d ? d->name : "-").c_str(), ImVec2(140, 40)) && d) takeOff(s);
        if (d && ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", std::format("{:.1f} clo, {:.0f} % regendicht\nKlick zieht es aus", d->wear.clo, 100.0f * d->wear.waterproof).c_str());
        ImGui::PopID();
    }
    const auto eff = player::clothingEffect(cl, items_);
    ImGui::TextDisabled("Wärme %.1f clo (mit Grundkleidung %.1f), %.0f %% regendicht", eff.clo, eff.clo + bodyClimate_.params.clothing,
                        100.0f * eff.waterproof);
    if (!survivalMode()) return;
    ImGui::Text("Körper: %s, %.1f °C, Kleidung %.0f %% nass", bodyClimate_.label(), bodyClimate_.core(), 100.0f * bodyClimate_.wetness());
    const auto& v = registry_.get<player::Vitals>(player_);
    if (v.hasBelongings) {
        const dvec3 d = (v.belongings - registry_.get<Transform>(player_).position) * static_cast<double>(voxelSize_);
        ImGui::Text("Deine Sachen liegen %.0f m im %s.", glm::length(dvec2(d.x, d.z)), compass(dvec2(d.x, d.z)));
    }
    ImGui::SeparatorText("Herstellen");
    const auto& fr = survival_.fire;
    const int wood = registry_.get<player::Inventory>(player_).count(fr.wood);
    ImGui::BeginDisabled(wood < fr.build);
    if (ImGui::Button(std::format("Lagerfeuer bauen ({} Holz, du hast {})", fr.build, wood).c_str()) && buildCampfire()) closePlayerUi();
    ImGui::EndDisabled();
    drawBarometerCrafting(); // D-W53
}

// --- Display ---

void Game::drawSurvival() {
    const auto& v = registry_.get<player::Vitals>(player_);
    const ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const ImVec2 size = io.DisplaySize;
    if (v.dying()) { // black veil with the cause
        const float a = v.phase == 1 ? std::clamp(v.t / survival_.deathFade, 0.0f, 1.0f) : v.phase == 2 ? 1.0f
                                                                                           : 1.0f - std::clamp(v.t / survival_.wakeFade, 0.0f, 1.0f);
        dl->AddRectFilled(ImVec2(0, 0), size, IM_COL32(0, 0, 0, static_cast<int>(255.0f * a)));
        if (v.phase <= 2) {
            const char* text = player::deathText(v.cause);
            const ImVec2 ts = ImGui::CalcTextSize(text);
            dl->AddText(ImVec2((size.x - ts.x) * 0.5f, size.y * 0.45f), IM_COL32(230, 220, 210, static_cast<int>(255.0f * std::min(1.0f, 2.0f * a))), text);
        }
        return;
    }
    if (!survivalMode()) return;
    if (v.hurt > 0.01f) { // red edge after harm
        const int a = static_cast<int>(150.0f * std::min(v.hurt, 1.0f));
        const ImU32 red = IM_COL32(150, 10, 0, a), none = IM_COL32(150, 10, 0, 0);
        const float e = 0.16f * std::min(size.x, size.y);
        dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(size.x, e), red, red, none, none);
        dl->AddRectFilledMultiColor(ImVec2(0, size.y - e), size, none, none, red, red);
        dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(e, size.y), red, none, none, red);
        dl->AddRectFilledMultiColor(ImVec2(size.x - e, 0), size, none, red, red, none);
    }
    // Health, breath and how the body feels: bottom left, small.
    const float health = v.health < 0.0f ? 1.0f : v.health / survival_.health;
    const ImVec2 o(18.0f, size.y - 30.0f);
    constexpr float w = 170.0f;
    dl->AddRectFilled(ImVec2(o.x - 1, o.y - 1), ImVec2(o.x + w + 1, o.y + 9), IM_COL32(0, 0, 0, 150));
    dl->AddRectFilled(o, ImVec2(o.x + w * health, o.y + 8), health < 0.3f ? IM_COL32(235, 60, 40, 235) : IM_COL32(200, 45, 40, 220));
    dl->AddText(ImVec2(o.x, o.y - 17.0f), IM_COL32(235, 235, 235, 210), std::format("Leben {:.0f}", v.health < 0.0f ? survival_.health : v.health).c_str());
    float y = o.y - 17.0f;
    if (v.breath >= 0.0f && v.breath < survival_.breath - 0.01f) {
        const float b = v.breath / survival_.breath;
        y -= 14.0f;
        dl->AddRectFilled(ImVec2(o.x - 1, y - 1), ImVec2(o.x + w + 1, y + 7), IM_COL32(0, 0, 0, 150));
        dl->AddRectFilled(ImVec2(o.x, y), ImVec2(o.x + w * b, y + 6), b < 0.35f ? IM_COL32(240, 240, 255, 235) : IM_COL32(90, 170, 240, 225));
        y -= 4.0f;
    }
    const float cold = bodyClimate_.cold(), hot = bodyClimate_.hot();
    if (std::max(cold, hot) > 0.12f || bodyClimate_.wetness() > 0.5f) {
        const ImU32 col = cold >= hot ? IM_COL32(150, 200, 255, 235) : IM_COL32(255, 170, 90, 235);
        std::string text = bodyClimate_.label(); // ASCII from BodyClimate: "unterkuehlt" -> "unterkühlt"
        for (const auto& [from, to] : {std::pair<const char*, const char*>{"ue", "ü"}, {"ae", "ä"}, {"oe", "ö"}})
            for (size_t i; (i = text.find(from)) != std::string::npos;) text.replace(i, 2, to);
        if (bodyClimate_.wetness() > 0.5f && text.find("nass") == std::string::npos) text += ", nass";
        y -= 16.0f;
        dl->AddText(ImVec2(o.x, y), std::max(cold, hot) > 0.12f ? col : IM_COL32(200, 220, 240, 210), text.c_str());
    }
}

void Game::appendSurvivalInstances(std::vector<VoxelInstance>& out) {
    appendBarometers(out); // D-W53
    const auto& fr = survival_.fire;
    auto model = [&](const std::string& id, const player::ItemDef*& def) {
        def = items_.find(id);
        const auto m = def ? itemModels_.find(id) : itemModels_.end();
        return m == itemModels_.end() ? -1 : m->second;
    };
    for (auto [e, tr, f] : registry_.view<Transform, player::Campfire>().each()) {
        const player::ItemDef* d = nullptr;
        if (const int m = model(fr.model, d); m >= 0) {
            VoxelInstance vi;
            vi.model = static_cast<u32>(m);
            vi.pos = tr.position;
            vi.rot = glm::angleAxis(f.yaw, vec3(0, 1, 0));
            vi.scale = d->voxel / voxelSize_;
            vi.id = FIRE_INSTANCE_ID + 2u * f.id;
            out.push_back(vi);
        }
        if (!f.lit || fr.flames.empty()) continue;
        // Flames: the frames take turns, a little flicker in size; small while it burns low or in the rain.
        const double t = survivalClock_ * 7.0 + f.id * 1.7;
        const size_t frame = static_cast<size_t>(t) % fr.flames.size();
        if (const int m = model(fr.flames[frame], d); m >= 0) {
            const float low = std::clamp(f.fuel / 120.0f, 0.35f, 1.0f) * (1.0f - 0.4f * f.wet);
            VoxelInstance vi;
            vi.model = static_cast<u32>(m);
            vi.pos = tr.position + dvec3(0.0, 0.03 / voxelSize_, 0.0);
            vi.rot = glm::angleAxis(f.yaw + 0.9f * static_cast<float>(frame), vec3(0, 1, 0));
            vi.scale = d->voxel / voxelSize_ * low * (0.92f + 0.08f * static_cast<float>(std::sin(t * 2.3)));
            vi.id = FIRE_INSTANCE_ID + 2u * f.id + 1u;
            out.push_back(vi);
        }
    }
}

} // namespace game
