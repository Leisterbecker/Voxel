#pragma once
// What one player wants to do this frame (D-P7, D28 point 2): keyboard, mouse and gamepad become actions of a player
// entity (ECS component), the game logic reads only these – never SDL keys directly. A second player later gets its
// own component, filled from its own device.
#include "core/Types.hpp"

#include <array>
#include <bitset>

namespace game::player {

using namespace vox;

enum class Action : int {
    MoveForward, MoveBack, MoveLeft, MoveRight, // digital movement (keys); the gamepad stick adds `move`
    Jump, Sprint, Crouch, FlyDown, ToggleFly, ToggleNoclip,
    Interact, ToggleView, Inventory, Map,
    Dig, Place, HotbarNext, HotbarPrev,
    Hotbar1, Hotbar2, Hotbar3, Hotbar4, Hotbar5, Hotbar6, Hotbar7, Hotbar8, Hotbar9,
    Count
};
constexpr int ACTION_COUNT = static_cast<int>(Action::Count);
const char* actionName(Action a); // name in assets/input.json ("moveForward", "jump", ...)

struct PlayerActions {
    vec2 move{0.0f};  // x = right, y = forward, length <= 1 (keys and stick combined)
    vec2 look{0.0f};  // radians this frame: x = yaw (to the right), y = pitch (up)
    float wheel = 0;  // mouse wheel steps (hotbar)
    std::bitset<ACTION_COUNT> down, pressed;
    bool fromGamepad = false; // the gamepad was used this frame (prompts, mouse capture)

    bool held(Action a) const { return down[static_cast<int>(a)]; }
    bool hit(Action a) const { return pressed[static_cast<int>(a)]; } // went down this frame
    void clearAll() { *this = PlayerActions{}; }
};

} // namespace game::player
