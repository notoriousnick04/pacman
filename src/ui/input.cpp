#include "ui/input.hpp"

#include <SDL.h>

#include <imgui.h>

#include <imgui_impl_sdl2.h>

#include "core/log.hpp"

namespace {

SDL_GameController* g_controller = nullptr;
SDL_Joystick* g_joystick = nullptr;
bool g_scanned = false;
bool g_stick_up = false;
bool g_stick_down = false;

constexpr int kAxisThreshold = 16384;  // ~half of SDL's 32768

void open_devices() {
  if (g_scanned) return;
  g_scanned = true;
  const int count = SDL_NumJoysticks();
  for (int i = 0; i < count; ++i) {
    if (!g_controller && SDL_IsGameController(i)) {
      g_controller = SDL_GameControllerOpen(i);
    } else if (!g_joystick) {
      g_joystick = SDL_JoystickOpen(i);
    }
  }
}

}  // namespace

InputState poll_input() {
  InputState in;
  open_devices();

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
      case SDL_CONTROLLERDEVICEADDED:
        if (!g_controller) g_controller = SDL_GameControllerOpen(e.cdevice.which);
        break;
      case SDL_CONTROLLERDEVICEREMOVED:
        if (g_controller &&
            e.cdevice.which == SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(g_controller))) {
          SDL_GameControllerClose(g_controller);
          g_controller = nullptr;
        }
        break;
      case SDL_JOYDEVICEADDED:
        if (!g_joystick) g_joystick = SDL_JoystickOpen(e.jdevice.which);
        break;
      case SDL_CONTROLLERBUTTONDOWN:
        app_log("raw: controller button=%d", e.cbutton.button);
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
      case SDL_CONTROLLERAXISMOTION:
        if (e.caxis.axis == SDL_CONTROLLER_AXIS_LEFTY && (e.caxis.value < -8000 || e.caxis.value > 8000)) {
          const bool up = e.caxis.value < -kAxisThreshold;
          const bool down = e.caxis.value > kAxisThreshold;
          if (up && !g_stick_up) in.up = true;
          if (down && !g_stick_down) in.down = true;
          g_stick_up = up;
          g_stick_down = down;
        }
        break;
      case SDL_JOYBUTTONDOWN:
        app_log("raw: joy button=%d", e.jbutton.button);
        // Raw DualShock layout when no game controller mapping exists.
        switch (e.jbutton.button) {
          case 0: in.confirm = true; break;   // Cross
          case 1: in.back = true; break;      // Circle
          case 3: in.menu = true; break;      // Triangle
          case 9: in.menu = true; break;      // Options
          default: break;
        }
        break;
      case SDL_JOYHATMOTION:
        app_log("raw: hat=%d", e.jhat.value);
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
