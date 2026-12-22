#include "InputMap.hpp"

#include "core/Log.hpp"

#include <SDL3/SDL.h>

#include <nlohmann/json.hpp>

namespace game::player {

void InputMap::load(const nlohmann::json& j) {
    if (!j.contains("actions")) return;
    for (const auto& [action, v] : j.at("actions").items()) {
        std::vector<SDL_Scancode> keys;
        auto add = [&](const std::string& name) {
            const SDL_Scancode s = SDL_GetScancodeFromName(name.c_str());
            if (s == SDL_SCANCODE_UNKNOWN) vox::log::warn("input.json: {}: unbekannte Taste '{}'", action, name);
            else keys.push_back(s);
        };
        if (v.is_array())
            for (const auto& k : v) add(k.get<std::string>());
        else add(v.get<std::string>());
        if (!keys.empty()) keys_[action] = std::move(keys);
    }
}

bool InputMap::down(const vox::Input& in, const std::string& action) const {
    const auto it = keys_.find(action);
    if (it == keys_.end()) return false;
    for (SDL_Scancode s : it->second)
        if (in.key(s)) return true;
    return false;
}

bool InputMap::pressed(const vox::Input& in, const std::string& action) const {
    const auto it = keys_.find(action);
    if (it == keys_.end()) return false;
    for (SDL_Scancode s : it->second)
        if (in.keyPressed(s)) return true;
    return false;
}

std::string InputMap::keyName(const std::string& action) const {
    const auto it = keys_.find(action);
    if (it == keys_.end() || it->second.empty()) return "?";
    return SDL_GetScancodeName(it->second.front());
}

bool InputMap::rebind(const std::string& action, const std::string& name) {
    const SDL_Scancode s = SDL_GetScancodeFromName(name.c_str());
    if (s == SDL_SCANCODE_UNKNOWN) return false;
    keys_[action] = {s};
    return true;
}

} // namespace game::player
