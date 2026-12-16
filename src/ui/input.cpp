#include "ui/input.hpp"

#include <SDL.h>

#include <imgui.h>

#include <imgui_impl_sdl2.h>

InputState poll_input() {
  InputState in;
  SDL_Event e;
  while (SDL_PollEvent(&e)) {
    ImGui_ImplSDL2_ProcessEvent(&e);
    switch (e.type) {
      case SDL_QUIT:
        in.quit = true;
        break;
      case SDL_KEYDOWN:
        switch (e.key.keysym.sym) {
          case SDLK_UP: in.up = true; break;
          case SDLK_DOWN: in.down = true; break;
          case SDLK_LEFT: in.left = true; break;
          case SDLK_RIGHT: in.right = true; break;
          case SDLK_RETURN: in.confirm = true; break;
          case SDLK_ESCAPE: in.back = true; break;
          case SDLK_TAB: in.menu = true; break;
          default: break;
        }
        break;
      case SDL_CONTROLLERBUTTONDOWN:
        switch (e.cbutton.button) {
          case SDL_CONTROLLER_BUTTON_DPAD_UP: in.up = true; break;
          case SDL_CONTROLLER_BUTTON_DPAD_DOWN: in.down = true; break;
          case SDL_CONTROLLER_BUTTON_DPAD_LEFT: in.left = true; break;
          case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: in.right = true; break;
          case SDL_CONTROLLER_BUTTON_A: in.confirm = true; break;
          case SDL_CONTROLLER_BUTTON_B: in.back = true; break;
          case SDL_CONTROLLER_BUTTON_Y:
          case SDL_CONTROLLER_BUTTON_START: in.menu = true; break;
          default: break;
        }
        break;
      case SDL_JOYBUTTONDOWN:
        // Raw DualShock layout when no game controller mapping exists.
        switch (e.jbutton.button) {
          case 1: in.confirm = true; break;   // Cross
          case 2: in.back = true; break;      // Circle
          case 3: in.menu = true; break;      // Triangle
          case 9: in.menu = true; break;      // Options
          default: break;
        }
        break;
      case SDL_JOYHATMOTION:
        if (e.jhat.value & SDL_HAT_UP) in.up = true;
        if (e.jhat.value & SDL_HAT_DOWN) in.down = true;
        if (e.jhat.value & SDL_HAT_LEFT) in.left = true;
        if (e.jhat.value & SDL_HAT_RIGHT) in.right = true;
        break;
      default:
        break;
    }
  }
  return in;
}
