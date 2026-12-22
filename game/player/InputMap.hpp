#pragma once
// Key bindings by action (D-P3): assets/input.json maps action names ("interact", "toggleView", ...) to SDL key names
// ("E", "V", "Left Shift" – see SDL_GetScancodeFromName). The first step towards freely mappable controls; the
// remaining hard-coded keys move here bit by bit.
#include "platform/Window.hpp"

#include <nlohmann/json_fwd.hpp>

#include <string>
#include <unordered_map>
#include <vector>

namespace game::player {

class InputMap {
public:
    // Unknown key names are logged and fall back to the default.
    void load(const nlohmann::json& inputJson);
    void bindDefault(const std::string& action, SDL_Scancode key) { keys_.try_emplace(action, std::vector<SDL_Scancode>{key}); }

    bool down(const vox::Input& in, const std::string& action) const;
    bool pressed(const vox::Input& in, const std::string& action) const;
    std::string keyName(const std::string& action) const; // first key, for prompts ("E")
    bool rebind(const std::string& action, const std::string& keyName); // false if the key name is unknown

private:
    std::unordered_map<std::string, std::vector<SDL_Scancode>> keys_;
};

} // namespace game::player
