#pragma once
#include <imgui.h>

// Retro Pacman arcade theming helpers.
namespace theme {

extern const ImU32 kYellow;
extern const ImU32 kMazeBlue;
extern const ImU32 kWhite;
extern const ImU32 kDim;
extern const ImU32 kPellet;
extern const ImU32 kGhostPink;
extern const ImU32 kGhostCyan;
extern const ImU32 kGhostRed;
extern const ImU32 kBlack;

// Filled pie with the mouth opening to the right. mouth is the half-angle
// in radians.
void pacman(ImDrawList* dl, ImVec2 center, float radius, float mouth);

// Classic ghost: dome top, wavy feet, eyes.
void ghost(ImDrawList* dl, ImVec2 top_center, float width, ImU32 body);

// Double-line maze frame with corner power pellets.
void maze_frame(ImDrawList* dl, ImVec2 min, ImVec2 max);

}  // namespace theme
