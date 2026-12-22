#include "Gamepad.hpp"

#include "core/Log.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>

namespace game::player {

static_assert(Gamepad::BUTTONS == SDL_GAMEPAD_BUTTON_COUNT);

Gamepad::Gamepad() {
    if (!SDL_WasInit(SDL_INIT_GAMEPAD) && !SDL_InitSubSystem(SDL_INIT_GAMEPAD))
        vox::log::warn("Gamepad: SDL-Subsystem nicht verfuegbar ({})", SDL_GetError());
}

Gamepad::~Gamepad() {
    if (pad_) SDL_CloseGamepad(pad_);
}

std::string Gamepad::name() const {
    const char* n = pad_ ? SDL_GetGamepadName(pad_) : nullptr;
    return n ? n : "";
}

int Gamepad::inputFromName(const std::string& name) {
    if (name == "lefttrigger") return LEFT_TRIGGER;
    if (name == "righttrigger") return RIGHT_TRIGGER;
    const SDL_GamepadButton b = SDL_GetGamepadButtonFromString(name.c_str());
    return b == SDL_GAMEPAD_BUTTON_INVALID ? -1 : static_cast<int>(b);
}

void Gamepad::update(float dt) {
    before_ = now_;
    now_.fill(false);
    left_ = right_ = vec2(0.0f);
    active_ = false;
    if (!SDL_WasInit(SDL_INIT_GAMEPAD)) return;
    if (pad_ && !SDL_GamepadConnected(pad_)) {
        vox::log::info("Gamepad getrennt: {}", name());
        SDL_CloseGamepad(pad_);
        pad_ = nullptr;
    }
    if (!pad_) {
        rescan_ -= dt;
        if (rescan_ > 0.0f) return;
        rescan_ = 1.0f;
        int n = 0;
        SDL_JoystickID* ids = SDL_GetGamepads(&n);
        if (ids && n > 0) {
            pad_ = SDL_OpenGamepad(ids[0]);
            if (pad_) vox::log::info("Gamepad verbunden: {}", name());
        }
        SDL_free(ids);
        if (!pad_) return;
    }
    for (int b = 0; b < BUTTONS; ++b) now_[b] = SDL_GetGamepadButton(pad_, static_cast<SDL_GamepadButton>(b));
    auto axis = [&](SDL_GamepadAxis a) { return static_cast<float>(SDL_GetGamepadAxis(pad_, a)) / 32767.0f; };
    now_[LEFT_TRIGGER] = axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 0.4f;
    now_[RIGHT_TRIGGER] = axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 0.4f;
    // Radial dead zone, rescaled so the stick starts at 0 just outside it.
    auto stick = [&](float x, float y) {
        vec2 v(x, y);
        const float len = glm::length(v);
        if (len <= deadzone) return vec2(0.0f);
        return v / len * std::min((len - deadzone) / (1.0f - deadzone), 1.0f);
    };
    left_ = stick(axis(SDL_GAMEPAD_AXIS_LEFTX), -axis(SDL_GAMEPAD_AXIS_LEFTY));
    right_ = stick(axis(SDL_GAMEPAD_AXIS_RIGHTX), -axis(SDL_GAMEPAD_AXIS_RIGHTY));
    active_ = glm::length(left_) > 0.0f || glm::length(right_) > 0.0f;
    for (bool b : now_) active_ = active_ || b;
}

} // namespace game::player
