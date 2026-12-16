#pragma once
// SDL3 window and per-frame input state.
#include "core/Types.hpp"

#include <SDL3/SDL_scancode.h>

#include <array>
#include <string>

struct SDL_Window;

namespace vox {

struct Input {
    std::array<bool, SDL_SCANCODE_COUNT> down{};
    std::array<bool, SDL_SCANCODE_COUNT> pressed{}; // went down this frame
    std::array<bool, SDL_SCANCODE_COUNT> rawPressed{}; // like pressed, even while ImGui has the keyboard (toggle keys)
    vec2 mouseDelta{0};
    float wheel = 0;
    bool mouseDown[3] = {};
    bool mousePressed[3] = {};

    bool key(SDL_Scancode s) const { return down[s]; }
    bool keyPressed(SDL_Scancode s) const { return pressed[s]; }
    bool keyPressedRaw(SDL_Scancode s) const { return rawPressed[s]; }
};

class Window {
public:
    Window(const std::string& title, int width, int height, bool hidden = false);
    ~Window();
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    // Polls events; returns false once the window should close.
    bool poll(Input& input, bool imguiWantsMouse, bool imguiWantsKeyboard);
    void setMouseCaptured(bool captured);
    bool mouseCaptured() const { return captured_; }
    bool consumeResized();
    SDL_Window* handle() const { return window_; }

private:
    SDL_Window* window_ = nullptr;
    bool captured_ = false;
    bool resized_ = false;
};

} // namespace vox
