#pragma once

// One shared unpacking of SDL_GetMouseState: cursor position plus the raw button
// mask. The app loop and every view need the same x/y/buttons triple, so nobody
// hand-decodes the out-parameters again.

#include <SDL2/SDL.h>

#include <cstdint>

namespace kujira {

struct MouseState {
    int x = 0;
    int y = 0;
    uint32_t buttons = 0;
};

inline MouseState mouse_state() {
    MouseState s;
    s.buttons = SDL_GetMouseState(&s.x, &s.y);
    return s;
}

} // namespace kujira