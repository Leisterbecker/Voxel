#pragma once
// Bindings by action (D-P3, D-P7): assets/input.json maps action names ("moveForward", "jump", "interact", ...) to SDL
// key names ("W", "Space", "Left Shift" – see SDL_GetScancodeFromName) or mouse buttons ("Mouse Left", "Mouse Right",
// "Mouse Middle"), and in "gamepad" to SDL gamepad buttons ("a", "leftshoulder", "lefttrigger" ...). `read` turns one
// frame of input into the actions of a player (D28): game logic reads those, not keys.
#include "Actions.hpp"
#include "platform/Window.hpp"

#include <nlohmann/json_fwd.hpp>

#include <string>
#include <unordered_map>
#include <vector>

namespace game::player {

class Gamepad;

class InputMap {
public:
    InputMap(); // defaults for all actions (keyboard + mouse + gamepad)
    // Unknown names are logged and keep the default.
    void load(const nlohmann::json& inputJson);
    void bindDefault(const std::string& action, SDL_Scancode key) { keys_.try_emplace(action, std::vector<int>{key}); }

    // One frame of a player's actions. `mouseLook`: the mouse turns the view (captured); `uiOpen`: menus have the
    // input (movement and actions are suppressed, toggles that close the UI still count).
    PlayerActions read(const vox::Input& in, const Gamepad* pad, bool mouseLook, bool uiOpen, float dt) const;

    // Keyboard/mouse by action name (prompts, old call sites).
    bool down(const vox::Input& in, const std::string& action) const;
    bool pressed(const vox::Input& in, const std::string& action) const;
    std::string keyName(const std::string& action) const; // first key, for prompts ("E")
    std::string padName(const std::string& action) const; // first gamepad button ("x"), "" if none
    bool rebind(const std::string& action, const std::string& keyName); // false if the key name is unknown

    float mouseSensitivity = 0.0025f; // radians per pixel (settings.json → player.mouseSensitivity)
    float padLookSpeed = 160.0f;      // degrees per second at full stick
    bool padInvertY = false;
    float padDeadzone = 0.18f;

    static constexpr int MOUSE_BASE = 100000; // binding codes >= this are mouse buttons (0 left, 1 right, 2 middle)

private:
    static int parseKey(const std::string& name); // scancode, MOUSE_BASE + button, or -1
    std::unordered_map<std::string, std::vector<int>> keys_;
    std::unordered_map<std::string, std::vector<int>> pad_; // Gamepad inputs
};

} // namespace game::player
