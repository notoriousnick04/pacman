#pragma once

struct InputState {
  bool up = false;
  bool down = false;
  bool left = false;
  bool right = false;
  bool confirm = false;
  bool back = false;
  bool menu = false;
  bool quit = false;
};

// Pumps SDL events once per frame; presses are edge-triggered.
InputState poll_input();
