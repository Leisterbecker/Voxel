#include "platform/Window.hpp"

#include <SDL3/SDL.h>
#include <imgui_impl_sdl3.h>

#include <stdexcept>

namespace vox {

Window::Window(const std::string& title, int width, int height, bool hidden) {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS))
        throw std::runtime_error(std::string("SDL_Init failed: ") + SDL_GetError());
    SDL_WindowFlags flags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (hidden) flags |= SDL_WINDOW_HIDDEN;
    window_ = SDL_CreateWindow(title.c_str(), width, height, flags);
    if (!window_) throw std::runtime_error(std::string("SDL_CreateWindow failed: ") + SDL_GetError());
}

Window::~Window() {
    if (window_) SDL_DestroyWindow(window_);
    SDL_Quit();
}

void Window::setMouseCaptured(bool captured) {
    captured_ = captured;
    SDL_SetWindowRelativeMouseMode(window_, captured);
}

bool Window::consumeResized() {
    const bool r = resized_;
    resized_ = false;
    return r;
}

bool Window::poll(Input& input, bool imguiWantsMouse, bool imguiWantsKeyboard) {
    input.pressed.fill(false);
    input.rawPressed.fill(false);
    input.mouseDelta = vec2(0);
    input.wheel = 0;
    for (bool& b : input.mousePressed) b = false;
    bool running = true;
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        ImGui_ImplSDL3_ProcessEvent(&e);
        switch (e.type) {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED: running = false; break;
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        case SDL_EVENT_WINDOW_RESIZED: resized_ = true; break;
        case SDL_EVENT_WINDOW_FOCUS_LOST: setMouseCaptured(false); break;
        case SDL_EVENT_KEY_DOWN:
            if (!e.key.repeat) input.rawPressed[e.key.scancode] = true;
            if (imguiWantsKeyboard && !captured_) break;
            if (!e.key.repeat) input.pressed[e.key.scancode] = true;
            input.down[e.key.scancode] = true;
            break;
        case SDL_EVENT_KEY_UP: input.down[e.key.scancode] = false; break;
        case SDL_EVENT_MOUSE_MOTION:
            if (captured_) input.mouseDelta += vec2(e.motion.xrel, e.motion.yrel);
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN: {
            if (imguiWantsMouse && !captured_) break;
            const int b = e.button.button == SDL_BUTTON_LEFT ? 0 : e.button.button == SDL_BUTTON_RIGHT ? 1 : 2;
            input.mouseDown[b] = true;
            input.mousePressed[b] = true;
            break;
        }
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            const int b = e.button.button == SDL_BUTTON_LEFT ? 0 : e.button.button == SDL_BUTTON_RIGHT ? 1 : 2;
            input.mouseDown[b] = false;
            break;
        }
        case SDL_EVENT_MOUSE_WHEEL:
            if (!imguiWantsMouse || captured_) input.wheel += e.wheel.y;
            break;
        default: break;
        }
    }
    return running;
}

} // namespace vox
