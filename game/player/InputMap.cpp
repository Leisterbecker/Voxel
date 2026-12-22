#include "InputMap.hpp"

#include "Gamepad.hpp"
#include "core/Log.hpp"

#include <SDL3/SDL.h>

#include <nlohmann/json.hpp>

#include <cmath>

namespace game::player {

const char* actionName(Action a) {
    static const char* names[ACTION_COUNT] = {
        "moveForward", "moveBack", "moveLeft", "moveRight", "jump", "sprint", "crouch", "flyDown", "toggleFly",
        "toggleNoclip", "interact", "toggleView", "inventory", "map", "dig", "place", "hotbarNext", "hotbarPrev",
        "hotbar1", "hotbar2", "hotbar3", "hotbar4", "hotbar5", "hotbar6", "hotbar7", "hotbar8", "hotbar9"};
    return names[static_cast<int>(a)];
}

InputMap::InputMap() {
    auto key = [&](const char* action, std::initializer_list<int> codes) { keys_[action] = codes; };
    key("moveForward", {SDL_SCANCODE_W});
    key("moveBack", {SDL_SCANCODE_S});
    key("moveLeft", {SDL_SCANCODE_A});
    key("moveRight", {SDL_SCANCODE_D});
    key("jump", {SDL_SCANCODE_SPACE});
    key("sprint", {SDL_SCANCODE_LSHIFT, SDL_SCANCODE_RSHIFT});
    key("crouch", {SDL_SCANCODE_LCTRL});
    key("flyDown", {SDL_SCANCODE_C, SDL_SCANCODE_Q});
    key("toggleFly", {SDL_SCANCODE_F});
    key("toggleNoclip", {SDL_SCANCODE_N});
    key("interact", {SDL_SCANCODE_E});
    key("toggleView", {SDL_SCANCODE_V});
    key("inventory", {SDL_SCANCODE_TAB});
    key("map", {SDL_SCANCODE_M});
    key("dig", {MOUSE_BASE + 0});
    key("place", {MOUSE_BASE + 1});
    for (int i = 0; i < 9; ++i) keys_[actionName(static_cast<Action>(static_cast<int>(Action::Hotbar1) + i))] = {SDL_SCANCODE_1 + i};
    auto pad = [&](const char* action, std::initializer_list<const char*> names) {
        std::vector<int> v;
        for (const char* n : names) v.push_back(Gamepad::inputFromName(n));
        pad_[action] = v;
    };
    pad("jump", {"a"});
    pad("crouch", {"b"});
    pad("flyDown", {"b"});
    pad("interact", {"x"});
    pad("inventory", {"y"});
    pad("sprint", {"leftstick"});
    pad("toggleView", {"rightstick"});
    pad("map", {"back"});
    pad("toggleFly", {"dpup"});
    pad("dig", {"righttrigger"});
    pad("place", {"lefttrigger"});
    pad("hotbarNext", {"rightshoulder"});
    pad("hotbarPrev", {"leftshoulder"});
}

int InputMap::parseKey(const std::string& name) {
    if (name == "Mouse Left") return MOUSE_BASE + 0;
    if (name == "Mouse Right") return MOUSE_BASE + 1;
    if (name == "Mouse Middle") return MOUSE_BASE + 2;
    const SDL_Scancode s = SDL_GetScancodeFromName(name.c_str());
    return s == SDL_SCANCODE_UNKNOWN ? -1 : static_cast<int>(s);
}

void InputMap::load(const nlohmann::json& j) {
    auto list = [](const nlohmann::json& v) {
        std::vector<std::string> out;
        if (v.is_array())
            for (const auto& k : v) out.push_back(k.get<std::string>());
        else out.push_back(v.get<std::string>());
        return out;
    };
    if (j.contains("actions"))
        for (const auto& [action, v] : j.at("actions").items()) {
            std::vector<int> codes;
            for (const auto& name : list(v)) {
                const int c = parseKey(name);
                if (c < 0) vox::log::warn("input.json: {}: unbekannte Taste '{}'", action, name);
                else codes.push_back(c);
            }
            if (!codes.empty() || (v.is_array() && v.empty())) keys_[action] = std::move(codes);
        }
    if (j.contains("gamepad")) {
        const auto& g = j.at("gamepad");
        padLookSpeed = g.value("lookSpeed", padLookSpeed);
        padInvertY = g.value("invertY", padInvertY);
        padDeadzone = g.value("deadzone", padDeadzone);
        if (g.contains("buttons"))
            for (const auto& [action, v] : g.at("buttons").items()) {
                std::vector<int> codes;
                for (const auto& name : list(v)) {
                    const int c = Gamepad::inputFromName(name);
                    if (c < 0) vox::log::warn("input.json: gamepad {}: unbekannte Taste '{}'", action, name);
                    else codes.push_back(c);
                }
                if (!codes.empty() || (v.is_array() && v.empty())) pad_[action] = std::move(codes);
            }
    }
}

static bool keyDown(const vox::Input& in, int c) {
    return c >= InputMap::MOUSE_BASE ? in.mouseDown[c - InputMap::MOUSE_BASE] : in.key(static_cast<SDL_Scancode>(c));
}
static bool keyHit(const vox::Input& in, int c) {
    return c >= InputMap::MOUSE_BASE ? in.mousePressed[c - InputMap::MOUSE_BASE] : in.keyPressed(static_cast<SDL_Scancode>(c));
}

PlayerActions InputMap::read(const vox::Input& in, const Gamepad* pad, bool mouseLook, bool uiOpen, float dt) const {
    PlayerActions a;
    const bool padOn = pad && pad->connected();
    for (int i = 0; i < ACTION_COUNT; ++i) {
        const std::string name = actionName(static_cast<Action>(i));
        if (const auto it = keys_.find(name); it != keys_.end())
            for (int c : it->second) {
                // Mouse buttons only act while the mouse is captured (else they click the UI).
                if (c >= MOUSE_BASE && !mouseLook) continue;
                a.down[i] = a.down[i] || keyDown(in, c);
                a.pressed[i] = a.pressed[i] || keyHit(in, c);
            }
        if (padOn)
            if (const auto it = pad_.find(name); it != pad_.end())
                for (int c : it->second) {
                    a.down[i] = a.down[i] || pad->down(c);
                    a.pressed[i] = a.pressed[i] || pad->pressed(c);
                }
    }
    vec2 move(0.0f);
    if (a.held(Action::MoveForward)) move.y += 1.0f;
    if (a.held(Action::MoveBack)) move.y -= 1.0f;
    if (a.held(Action::MoveRight)) move.x += 1.0f;
    if (a.held(Action::MoveLeft)) move.x -= 1.0f;
    if (glm::length(move) > 0.0f) move = glm::normalize(move);
    if (padOn) move += pad->leftStick();
    if (glm::length(move) > 1.0f) move = glm::normalize(move);
    a.move = move;
    if (mouseLook) a.look = vec2(in.mouseDelta.x, -in.mouseDelta.y) * mouseSensitivity;
    if (padOn) {
        const vec2 r = pad->rightStick();
        // Squared response: fine aiming near the center, fast turns at full deflection.
        const vec2 curve = r * glm::length(r);
        a.look += vec2(curve.x, padInvertY ? -curve.y : curve.y) * glm::radians(padLookSpeed) * dt;
        a.fromGamepad = pad->active();
    }
    a.wheel = mouseLook ? in.wheel : 0.0f;
    if (uiOpen) { // menus have the input: keep only what closes them
        const bool inv = a.hit(Action::Inventory), map = a.hit(Action::Map);
        const bool fromPad = a.fromGamepad;
        a = PlayerActions{};
        a.pressed[static_cast<int>(Action::Inventory)] = inv;
        a.pressed[static_cast<int>(Action::Map)] = map;
        a.fromGamepad = fromPad;
    }
    return a;
}

bool InputMap::down(const vox::Input& in, const std::string& action) const {
    const auto it = keys_.find(action);
    if (it == keys_.end()) return false;
    for (int c : it->second)
        if (keyDown(in, c)) return true;
    return false;
}

bool InputMap::pressed(const vox::Input& in, const std::string& action) const {
    const auto it = keys_.find(action);
    if (it == keys_.end()) return false;
    for (int c : it->second)
        if (keyHit(in, c)) return true;
    return false;
}

std::string InputMap::keyName(const std::string& action) const {
    const auto it = keys_.find(action);
    if (it == keys_.end() || it->second.empty()) return "?";
    const int c = it->second.front();
    if (c >= MOUSE_BASE) return c == MOUSE_BASE ? "Mouse Left" : c == MOUSE_BASE + 1 ? "Mouse Right" : "Mouse Middle";
    return SDL_GetScancodeName(static_cast<SDL_Scancode>(c));
}

std::string InputMap::padName(const std::string& action) const {
    const auto it = pad_.find(action);
    if (it == pad_.end() || it->second.empty()) return "";
    const int c = it->second.front();
    if (c == Gamepad::LEFT_TRIGGER) return "LT";
    if (c == Gamepad::RIGHT_TRIGGER) return "RT";
    const char* n = SDL_GetGamepadStringForButton(static_cast<SDL_GamepadButton>(c));
    return n ? n : "";
}

bool InputMap::rebind(const std::string& action, const std::string& name) {
    const int c = parseKey(name);
    if (c < 0) return false;
    keys_[action] = {c};
    return true;
}

} // namespace game::player
