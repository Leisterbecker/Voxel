#pragma once
// The first connected gamepad (D-P7), read by polling SDL3 (events are pumped by Window::poll). Opens the device when it
// appears and lets it go when it disappears; buttons and axes by SDL name ("a", "leftshoulder", "lefttrigger" ...).
#include "core/Types.hpp"

#include <array>
#include <string>

struct SDL_Gamepad;

namespace game::player {

using namespace vox;

class Gamepad {
public:
    Gamepad();
    ~Gamepad();
    Gamepad(const Gamepad&) = delete;
    Gamepad& operator=(const Gamepad&) = delete;

    void update(float dt); // once per frame: (re)connect, read the state
    bool connected() const { return pad_ != nullptr; }
    std::string name() const;
    // Buttons: SDL_GamepadButton values; triggers count as buttons at "lefttrigger"/"righttrigger" (index BUTTONS + 0/1).
    static constexpr int BUTTONS = 26, LEFT_TRIGGER = BUTTONS, RIGHT_TRIGGER = BUTTONS + 1, INPUTS = BUTTONS + 2;
    static int inputFromName(const std::string& name); // -1 = unknown
    bool down(int input) const { return input >= 0 && input < INPUTS && now_[input]; }
    bool pressed(int input) const { return down(input) && !before_[input]; }
    vec2 leftStick() const { return left_; }   // x right, y forward (up on the stick), dead zone applied
    vec2 rightStick() const { return right_; } // x right, y up
    bool active() const { return active_; }    // any input this frame
    float deadzone = 0.18f;

private:
    SDL_Gamepad* pad_ = nullptr;
    float rescan_ = 0.0f;
    std::array<bool, INPUTS> now_{}, before_{};
    vec2 left_{0.0f}, right_{0.0f};
    bool active_ = false;
};

} // namespace game::player
