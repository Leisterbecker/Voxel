// Game side of the player's body and camera (D-P1), held items (D-P2), usable objects and key bindings (D-P3):
// creation, renderer binding, console commands and variables.
#include "../Game.hpp"

#include "core/Log.hpp"
#include "core/Paths.hpp"

#include <imgui.h>

#include <algorithm>
#include <format>

namespace game {


void Game::initPlayerBody(const nlohmann::json& settings) {
    player::Appearance look;
    try {
        look = player::Appearance::fromJson(
            nlohmann::json::parse(paths::readText(paths::asset("player.json")), nullptr, true, true));
    } catch (const std::exception& e) {
        log::error("player.json: {} (Standardfigur)", e.what());
        look = player::Appearance::fromJson(nlohmann::json::object());
    }
    avatar_ = std::make_unique<player::PlayerAvatar>(look);
    camera_ = std::make_unique<player::PlayerCamera>(player::PlayerCamera::settingsFrom(settings.at("player")), voxelSize_);
    if (!options_.cameraLog.empty()) camera_->openLog(options_.cameraLog.string());
    avatar_->bindRenderer(*materials_, [this](const VoxelModel& m) {
        if (renderer_.voxelModelCount() >= Renderer::MAX_INSTANCE_MODELS) return -1;
        return static_cast<int>(renderer_.registerVoxelModel(m));
    });
    // Start facing the look direction.
    avatar_->anim().bodyYaw = registry_.get<Transform>(player_).yaw;

    initRiver(); // driftwood (D-W52)
    initTreeFalls(); // D-W59
    // Items (D-P2): every item model is registered once; the hands are filled per frame (updateHeldItems).
    try {
        items_.load(nlohmann::json::parse(paths::readText(paths::asset("items.json")), nullptr, true, true));
        for (const player::ItemDef& it : items_.items()) {
            if (renderer_.voxelModelCount() >= Renderer::MAX_INSTANCE_MODELS) break;
            itemModels_[it.id] = static_cast<int>(renderer_.registerVoxelModel(player::ItemLibrary::toMaterials(it, *materials_)));
        }
        log::info("Gegenstaende: {} geladen", items_.items().size());
    } catch (const std::exception& e) {
        log::error("items.json: {} (keine Gegenstaende in der Hand)", e.what());
    }
    initMining(); // material groups and their items (D-P6), after the item models
    initSkills(); // skills by doing (D-P8), after the mining groups
    initClimbing(); // walls and ladders (D-P9)
    // Inventory (D-P4): the tools of the start kit.
    {
        auto& inv = registry_.emplace_or_replace<player::Inventory>(player_);
        for (const char* id : {"pickaxe", "axe", "shovel"})
            if (items_.find(id)) inv.add(items_, id, 1);
    }
    initSurvival(); // health, clothing, campfires (D-P10), after the items and the inventory
    selectHotbar(0);
    const auto& ps = settings.at("player");
    rightHandItem_ = ps.value("rightHand", rightHandItem_);
    leftHandBlock_ = ps.value("leftHandBlock", leftHandBlock_);

    // Key bindings (D-P3, D-P7): defaults for all actions (InputMap), then assets/input.json; the gamepad (SDL3).
    registry_.emplace_or_replace<player::PlayerActions>(player_);
    gamepad_ = std::make_unique<player::Gamepad>();
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad; // menus and inventory with the gamepad
    try {
        inputMap_.load(nlohmann::json::parse(paths::readText(paths::asset("input.json")), nullptr, true, true));
    } catch (const std::exception& e) {
        log::error("input.json: {} (Standardtasten)", e.what());
    }
    gamepad_->deadzone = inputMap_.padDeadzone;

    Console& c = *console_;
    using Args = Console::Args;
    c.addCommand("interact", "interact [list]",
                 "Benutzt das angeschaute Objekt wie die Interaktionstaste; list zeigt alle benutzbaren Objekte in Reichweite",
                 [this](const Args& a) {
                     if (a.size() >= 2 && a[1] == "list") {
                         const auto& cs = interaction_.candidates();
                         log::info("{} benutzbare Objekte in Reichweite", cs.size());
                         for (const auto& t : cs) {
                             const dvec3 m = (t.boxMin + t.boxMax) * 0.5 * static_cast<double>(voxelSize_);
                             log::info("  {} {} bei ({:.1f}, {:.1f}, {:.1f}) m{}", t.label, t.verb, m.x, m.y, m.z,
                                       interaction_.target() == &t ? "  <- Ziel" : "");
                         }
                         return;
                     }
                     player::UseContext ctx{registry_, player_, view_.head, voxelSize_, {}};
                     if (!interaction_.use(ctx)) log::info("Nichts zum Benutzen im Blick");
                 });
    c.addCommand("usable", "usable test [abstand] | usable clear",
                 "Stellt eine Testtruhe (benutzbares Objekt) im Blick vor den Spieler (Standard 2 m) bzw. entfernt alle",
                 [this](const Args& a) {
                     if (a.size() >= 2 && a[1] == "clear") {
                         std::vector<entt::entity> gone; // only the test chests, not belongings or supplies
                         for (auto [e, box] : registry_.view<player::Container>().each())
                             if (box.label == "Truhe") gone.push_back(e);
                         registry_.destroy(gone.begin(), gone.end());
                         return;
                     }
                     const double dist = (a.size() >= 3 ? std::stod(a[2]) : 2.0) / voxelSize_;
                     const auto& tr = registry_.get<Transform>(player_);
                     const dvec3 flat = glm::normalize(dvec3(std::sin(tr.yaw), 0.0, -std::cos(tr.yaw)));
                     dvec3 p = tr.position + flat * dist;
                     // Onto the ground below (or above) that point.
                     if (const auto hit = world_->raycast(p + dvec3(0, 20.0, 0), dvec3(0, -1, 0), 60.0))
                         p.y = static_cast<double>(hit->voxel.y + 1);
                     const entt::entity e = registry_.create();
                     registry_.emplace<Transform>(e).position = p;
                     auto& box = registry_.emplace<player::Container>(e);
                     box.yaw = tr.yaw + 3.14159265f; // front to the player
                     box.contents.add(items_, "portal_stone", 1, "Norden");
                     box.contents.add(items_, "portal_stone", 1, "Küste");
                     registry_.emplace<player::Usable>(e, containerUsable(box));
                     log::info("Testtruhe bei ({:.1f}, {:.1f}, {:.1f}) m", p.x * voxelSize_, p.y * voxelSize_, p.z * voxelSize_);
                 });
    c.addCommand("give", "give <gegenstand> [anzahl] [zusatz]", "Gegenstand aus items.json ins Inventar legen (zusatz z. B. Ziel eines Portalsteins)",
                 [this](const Args& a) {
                     if (a.size() < 2 || !items_.find(a[1])) {
                         std::string ids;
                         for (const auto& it : items_.items()) ids += " " + it.id;
                         log::error("give <gegenstand> [anzahl] [zusatz]; Gegenstaende:{}", ids);
                         return;
                     }
                     const int n = a.size() > 2 ? std::stoi(a[2]) : 1;
                     const int left = registry_.get<player::Inventory>(player_).add(items_, a[1], n, a.size() > 3 ? a[3] : "");
                     log::info("{} x{} ins Inventar{}", a[1], n - left, left > 0 ? std::format(" ({} passen nicht)", left) : "");
                 });
    c.addCommand("inventory", "inventory [open|close]", "Inventar auflisten bzw. das Fenster oeffnen/schliessen (Taste Tab)",
                 [this](const Args& a) {
                     if (a.size() > 1) {
                         inventoryOpen_ = a[1] == "open";
                         updateMouseCapture();
                         return;
                     }
                     const auto& inv = registry_.get<player::Inventory>(player_);
                     log::info("Inventar: {} von {} Plaetzen belegt", inv.usedSlots(), inv.slots.size());
                     for (size_t i = 0; i < inv.slots.size(); ++i)
                         if (!inv.slots[i].empty())
                             log::info("  {:2}: {} x{}", i + 1, player::stackName(items_, inv.slots[i]), inv.slots[i].count);
                 });
    c.addCommand("menu", "menu <nummer> | menu close", "Eintrag des offenen Auswahlmenues waehlen (wie ein Klick) oder schliessen",
                 [this](const Args& a) {
                     if (!menu_.isOpen()) {
                         log::info("Kein Menue offen");
                         return;
                     }
                     if (a.size() > 1 && a[1] == "close") {
                         closePlayerUi();
                         return;
                     }
                     for (size_t i = 0; i < menu_.entries().size(); ++i)
                         log::info("  {}. {} {}", i + 1, menu_.entries()[i].label, menu_.entries()[i].detail);
                     if (a.size() > 1 && !menu_.choose(std::stoi(a[1]) - 1)) log::error("Eintrag {} nicht waehlbar", a[1]);
                 });
    c.addCommand("hold", "hold <aktion> <sekunden>", "Skript: haelt eine Aktion gedrueckt (Namen wie in input.json, z. B. jump, moveForward)",
                 [this](const Args& a) {
                     if (a.size() < 3) throw std::runtime_error("hold <aktion> <sekunden>");
                     for (int i = 0; i < player::ACTION_COUNT; ++i)
                         if (a[1] == player::actionName(static_cast<player::Action>(i))) {
                             heldByScript_[i] = 1e6f + std::stof(a[2]); // + 1e6: not pressed yet
                             return;
                         }
                     throw std::runtime_error("Unbekannte Aktion " + a[1]);
                 });
    c.addCommand("bind", "bind [aktion] [taste]", "Taste einer Aktion zeigen oder setzen (Namen wie in assets/input.json)",
                 [this](const Args& a) {
                     if (a.size() < 2) {
                         for (int i = 0; i < player::ACTION_COUNT; ++i) {
                             const char* act = player::actionName(static_cast<player::Action>(i));
                             const std::string pad = inputMap_.padName(act);
                             log::info("  {} = {}{}", act, inputMap_.keyName(act), pad.empty() ? "" : " / Gamepad " + pad);
                         }
                         log::info("Gamepad: {}", gamepad_ && gamepad_->connected() ? gamepad_->name() : std::string("keins"));
                         return;
                     }
                     if (a.size() < 3) {
                         log::info("{} = {}", a[1], inputMap_.keyName(a[1]));
                         return;
                     }
                     if (!inputMap_.rebind(a[1], a[2])) log::error("Unbekannte Taste '{}'", a[2]);
                     else log::info("{} = {}", a[1], inputMap_.keyName(a[1]));
                 });
    initShrines(); // portal shrines (D-P5, ShrineGame.cpp)
    auto& cs = camera_->settings();
    c.bindFloat("player.camera.bob", "Kopfbewegung beim Gehen (0 = ruhig, 1 = normal)", cs.bob, 0.0f, 3.0f);
    c.bindFloat("player.camera.roll", "Seitenneigung je Schritt (Grad)", cs.roll, 0.0f, 5.0f);
    c.bindFloat("player.camera.sprintFov", "Zusaetzliches Sichtfeld beim Rennen (Grad)", cs.sprintFov, 0.0f, 30.0f);
    c.bindFloat("player.camera.landing", "Staerke des Landestosses", cs.landing, 0.0f, 3.0f);
    c.bindFloat("player.camera.crouchHeight", "Hoehe beim Ducken (m)", cs.crouchHeight, 0.6f, 1.8f);
    c.bindFloat("player.camera.swimBob", "Schaukeln im Wasser (m)", cs.swimBob, 0.0f, 0.2f);
    c.bindFloat("player.camera.flyBank", "Neigung in Flugkurven", cs.flyBank, 0.0f, 3.0f);
    c.bindFloat("player.camera.thirdPersonDistance", "Abstand der dritten Person (m)", cs.thirdPersonDistance, 0.5f, 20.0f);
    c.bindBool("player.camera.showBody", "Eigenen Koerper in der Ego-Sicht zeigen", cs.showBody);
    c.addVar(
        "player.camera.thirdPerson", "Dritte Person (0/1, Taste V)",
        [this] { return std::string(registry_.get<player::CameraRig>(player_).thirdPerson ? "1" : "0"); },
        [this](const std::string& s) {
            registry_.get<player::CameraRig>(player_).thirdPerson = s == "1" || s == "true" || s == "on";
            return true;
        });
    c.addVar(
        "player.rightHand", "Gegenstand in der rechten Hand (id aus items.json, leer = nichts)",
        [this] { return rightHandItem_; },
        [this](const std::string& s) {
            if (!s.empty() && s != "none" && !items_.find(s)) return false;
            rightHandItem_ = s == "none" ? "" : s;
            return true;
        });
    c.bindBool("player.leftHandBlock", "Baumaterial als Block in der linken Hand", leftHandBlock_);
    c.addVar(
        "player.crouch", "Ducken erzwingen (0/1, fuer Skripte; sonst Strg)",
        [this] { return std::string(registry_.get<PlayerControl>(player_).crouched ? "1" : "0"); },
        [this](const std::string& s) {
            forceCrouch_ = s == "1" || s == "true" || s == "on";
            return true;
        });
}

void Game::closePlayerUi() {
    menu_.close();
    inventoryOpen_ = false;
    updateMouseCapture();
}

void Game::updatePlayerActions(const Input& in, float dt) {
    if (gamepad_) gamepad_->update(dt);
    inputMap_.mouseSensitivity = players_->settings().mouseSensitivity; // live tunable (player.mouseSensitivity)
    const bool consoleOpen = console_->isOpen();
    const bool uiOpen = consoleOpen || playerUiOpen() || map_->fullscreen();
    auto& act = registry_.get<player::PlayerActions>(player_);
    act = inputMap_.read(in, gamepad_.get(), window_->mouseCaptured() && !consoleOpen, uiOpen, dt);
    if (consoleOpen) act.clearAll(); // typing in the console moves nobody
    for (int i = 0; i < player::ACTION_COUNT; ++i) // scripts: actions held by `hold`
        if (heldByScript_[i] > 0.0f) {
            if (!act.down[i] && heldByScript_[i] >= 1e6f) act.pressed[i] = true; // the first frame counts as a press
            act.down[i] = true;
            heldByScript_[i] = heldByScript_[i] >= 1e6f ? heldByScript_[i] - 1e6f : heldByScript_[i] - dt;
            if (i <= static_cast<int>(player::Action::MoveRight)) { // movement keys also steer
                if (i == static_cast<int>(player::Action::MoveForward)) act.move.y = 1.0f;
                if (i == static_cast<int>(player::Action::MoveBack)) act.move.y = -1.0f;
                if (i == static_cast<int>(player::Action::MoveRight)) act.move.x = 1.0f;
                if (i == static_cast<int>(player::Action::MoveLeft)) act.move.x = -1.0f;
            }
        }
    // Prompts follow the device used last.
    if (act.fromGamepad) usingGamepad_ = true;
    else if (glm::length(in.mouseDelta) > 2.0f || act.pressed.any() || act.held(player::Action::MoveForward)) usingGamepad_ = false;
    if (act.hit(player::Action::Map)) setMapOpen(!map_->fullscreen());
}

std::string Game::promptKey(const std::string& action) const {
    const std::string pad = inputMap_.padName(action);
    return usingGamepad_ && !pad.empty() ? pad : inputMap_.keyName(action);
}

void Game::updateInteraction(float dt) {
    const auto& act = registry_.get<player::PlayerActions>(player_);
    if (act.hit(player::Action::Inventory) && !console_->isOpen() && !menu_.isOpen()) {
        inventoryOpen_ = !inventoryOpen_;
        updateMouseCapture();
    }
    trackMovementXp(); // walking and swimming practice (D-P8)
    updateShrines(dt); // awakening, journeys (D-P5)
    interaction_.update(registry_, *world_, view_.head, view_.forward, voxelSize_);
    if (transit_.phase == 0 && !survivalDying() && act.hit(player::Action::Interact)) {
        player::UseContext ctx{registry_, player_, view_.head, voxelSize_, {}};
        if (interaction_.use(ctx) && avatar_) { // a short reach with the free hand
            avatar_->anim().action = 1.0f;
            avatar_->anim().actionArm = 0;
        }
    }
}

void Game::drawInteractionUi(float dt) {
    player::InteractionSystem::View v{view_.eye, view_.forward, view_.right, view_.up, view_.fovDeg};
    interaction_.draw(v, promptKey("interact"), dt);
    const bool menuWasOpen = menu_.isOpen();
    menu_.draw();
    if (menuWasOpen && !menu_.isOpen()) updateMouseCapture();
    if (inventoryOpen_) drawInventory();
    drawHotbar(); // survival (D-P6)
    drawClimbing(); // stamina (D-P9)
    drawSurvival(); // health, breath, cold and heat (D-P10)
    drawShrineUi();
}

void Game::drawInventory() {
    auto& inv = registry_.get<player::Inventory>(player_);
    const ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    bool keep = true;
    if (ImGui::Begin(std::format("Inventar ({}/{})###inventory", inv.usedSlots(), inv.slots.size()).c_str(), &keep,
                     ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
        constexpr int cols = 6;
        for (size_t i = 0; i < inv.slots.size(); ++i) {
            player::ItemStack& st = inv.slots[i];
            ImGui::PushID(static_cast<int>(i));
            if (i % cols) ImGui::SameLine();
            const player::ItemDef* d = st.empty() ? nullptr : items_.find(st.id);
            std::string text = st.empty() ? "" : (d ? d->name : st.id);
            if (!st.tag.empty()) text += "\n" + st.tag;
            if (st.count > 1) text += std::format("\nx{}", st.count);
            const bool held = d && d->kind == "tool" && st.id == rightHandItem_;
            if (held) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.45f, 0.38f, 0.18f, 1.0f));
            if (ImGui::Button(text.c_str(), ImVec2(92, 60)) && d) {
                if (d->kind == "tool") rightHandItem_ = held ? "" : st.id; // click a tool: into the right hand (again: away)
                else if (d->kind == "block") survivalBlock_ = st.id;       // material: into the left hand (D-P6)
                else if (!d->wear.slot.empty()) wearItem(static_cast<int>(i)); // clothing: put it on (D-P10)
            }
            if (held) ImGui::PopStyleColor();
            if (d && ImGui::IsItemHovered()) {
                std::string tip = d->kind == "tool" ? (held ? "In der Hand – Klick legt es weg" : "Klick nimmt es in die Hand") : d->name;
                if (!d->wear.slot.empty())
                    tip += std::format("\n{}: {:.1f} clo{} – Klick zieht es an", player::wearSlotName(player::wearSlot(d->wear.slot)), d->wear.clo,
                                       d->wear.waterproof > 0.05f ? std::format(", hält {:.0f} % Regen ab", 100.0f * d->wear.waterproof) : "");
                // Portal stones point to their shrine (D-P5): direction and distance as a compass.
                if (st.id == player::ShrineNetwork::STONE_ITEM && !st.tag.empty()) {
                    const auto b = shrines_.bearing(st.tag, registry_.get<Transform>(player_).position, voxelSize_);
                    tip += b ? std::format("\nEr zieht nach {} ({:.1f} km).", b->compass, b->meters / 1000.0)
                             : std::string("\nEr summt kaum – sein Schrein ist weit fort.");
                }
                ImGui::SetTooltip("%s", tip.c_str());
            }
            ImGui::PopID();
        }
        drawClothing(); // what one wears, building a campfire (D-P10)
        drawSkills(); // ranks and experience (D-P8)
        ImGui::TextDisabled("Tab oder Esc schliesst");
    }
    ImGui::End();
    if (!keep) closePlayerUi();
}

void Game::appendPlayerInstances(std::vector<VoxelInstance>& out) {
    const auto& rig = registry_.get<player::CameraRig>(player_);
    updateHeldItems();
    if (avatar_->bound() && camera_->bodyVisible(rig, registry_.get<PlayerControl>(player_)))
        avatar_->appendInstances(camera_->bodyFeet(registry_.get<Transform>(player_), registry_.get<CharacterBody>(player_)),
                                 voxelSize_, rig.thirdPerson, out);
    appendShrineInstances(out); // placeholder shrines and loose portal stones (D-P5)
    appendSurvivalInstances(out); // campfires (D-P10)
    // Chests and belongings (usable test, D-P10): the item model of their state.
    for (auto [e, tr, prop] : registry_.view<Transform, player::Container>().each()) {
        const player::ItemDef* it = items_.find(prop.isOpen ? prop.open : prop.closed);
        const auto m = it ? itemModels_.find(it->id) : itemModels_.end();
        if (!it || m == itemModels_.end()) continue;
        VoxelInstance vi;
        vi.model = static_cast<u32>(m->second);
        vi.pos = tr.position;
        vi.rot = glm::angleAxis(-prop.yaw, vec3(0, 1, 0));
        vi.scale = it->voxel / voxelSize_;
        vi.id = 0xFFFE0000u + static_cast<u32>(entt::to_entity(e));
        out.push_back(vi);
    }
}

player::Usable Game::containerUsable(const player::Container& box) {
    player::Usable u;
    u.label = box.label;
    u.verb = box.takeAll ? "aufheben" : "öffnen";
    const player::ItemDef* it = items_.find(box.closed);
    const vec3 size = it ? vec3(it->model.size()) * it->voxel : vec3(0.7f, 0.5f, 0.45f);
    const float half = 0.5f * std::max(size.x, size.z) + 0.03f;
    u.center = vec3(0.0f, 0.5f * size.y, 0.0f);
    u.halfExtent = vec3(half, 0.5f * size.y + 0.02f, half);
    u.onUse = [this](entt::entity self, player::UseContext&) { openContainer(self); };
    return u;
}

void Game::openContainer(entt::entity self) {
    auto& box = registry_.get<player::Container>(self);
    auto& inv = registry_.get<player::Inventory>(player_);
    auto take = [this, &inv](player::ItemStack& st) {
        const int left = inv.add(items_, st.id, st.count, st.tag);
        if (left < st.count) interaction_.notify(std::format("{} genommen", player::stackName(items_, st)));
        if (left > 0) interaction_.notify("Das Inventar ist voll.");
        st.count = left;
        if (st.count <= 0) st = {};
    };
    if (box.takeAll) { // belongings: everything at once, back into the same slots where free; the bundle goes when it is empty
        for (size_t i = 0; i < box.contents.slots.size() && i < inv.slots.size(); ++i)
            if (inv.slots[i].empty() && !box.contents.slots[i].empty()) {
                inv.slots[i] = std::move(box.contents.slots[i]);
                box.contents.slots[i] = {};
            }
        for (auto& st : box.contents.slots)
            if (!st.empty()) take(st);
        if (box.contents.usedSlots() == 0) {
            interaction_.notify(box.label + " aufgehoben.");
            registry_.get<player::Usable>(self).enabled = false; // removed in updateSurvival
        }
        return;
    }
    box.isOpen = !box.isOpen;
    registry_.get<player::Usable>(self).verb = box.isOpen ? "schließen" : "öffnen";
    if (!box.isOpen) {
        menu_.close();
        updateMouseCapture();
        return;
    }
    if (box.contents.usedSlots() == 0) {
        interaction_.notify("Die " + box.label + " ist leer.");
        return;
    }
    // Contents as a menu: take one stack or everything (D-P4).
    menu_.open(box.label, [this, self, take] {
        std::vector<player::MenuEntry> out;
        if (!registry_.valid(self)) return out;
        auto& c = registry_.get<player::Container>(self).contents;
        for (auto& st : c.slots) {
            if (st.empty()) continue;
            player::MenuEntry m;
            m.label = player::stackName(items_, st) + " nehmen";
            m.detail = std::format("x{}", st.count);
            m.action = [&st, take] { take(st); };
            out.push_back(std::move(m));
        }
        if (out.size() > 1)
            out.push_back({"Alles nehmen", "", true, [&c, take] {
                               for (auto& st : c.slots)
                                   if (!st.empty()) take(st);
                           }});
        if (out.empty()) return out; // empty: the menu closes itself
        out.push_back({"Schließen", "", true, [this] {
                           menu_.close();
                           updateMouseCapture();
                       }});
        return out;
    });
    updateMouseCapture();
}

void Game::updateHeldItems() {
    if (!avatar_ || !avatar_->bound()) return;
    // Right hand: the tool.
    const player::ItemDef* tool = rightHandItem_.empty() ? nullptr : items_.find(rightHandItem_);
    const auto it = tool ? itemModels_.find(tool->id) : itemModels_.end();
    if (tool && it != itemModels_.end()) avatar_->setHeld(1, it->second, tool->voxel, tool->hold);
    else avatar_->setHeld(1, -1, 0.0125f, vec3(0.0f));
    // Left hand: a small block of the selected build material (real world material, 9 cm).
    int block = -1;
    if (const MaterialId m = heldBuildMaterial(); leftHandBlock_ && m != AIR) { // survival: the material of the hotbar (D-P6)
        auto b = blockModels_.find(m);
        if (b == blockModels_.end()) {
            int id = -1;
            if (renderer_.voxelModelCount() < Renderer::MAX_INSTANCE_MODELS) {
                constexpr int n = 7; // 7 x 1.25 cm
                const std::vector<MaterialId> dense(n * n * n, m);
                id = static_cast<int>(renderer_.registerVoxelModel(VoxelModel(ivec3(n), ivec3(n / 2, 0, n / 2), dense)));
            }
            b = blockModels_.emplace(m, id).first;
        }
        block = b->second;
    }
    avatar_->setHeld(0, block, 0.0125f, vec3(0.0f));
}

} // namespace game
