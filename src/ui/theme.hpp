#pragma once
#include <imgui.h>

// GBA-style pixel UI theming.
namespace theme {

extern const ImU32 kBg;
extern const ImU32 kPanelBg;
extern const ImU32 kBorder;
extern const ImU32 kShadow;
extern const ImU32 kAccent;
extern const ImU32 kText;
extern const ImU32 kDim;
extern const ImU32 kPellet;
extern const ImU32 kGhostPink;
extern const ImU32 kGhostCyan;
extern const ImU32 kGhostRed;

// Chunky bordered window box with drop shadow (pixel-rounded corners).
void panel(ImDrawList* dl, ImVec2 min, ImVec2 max);

// Filled pie with the mouth opening to the right. mouth is the half-angle
// in radians.
void pacman(ImDrawList* dl, ImVec2 center, float radius, float mouth);

// Classic ghost: dome top, wavy feet, eyes.
void ghost(ImDrawList* dl, ImVec2 top_center, float width, ImU32 body);

// Right-pointing selection triangle.
void cursor(ImDrawList* dl, ImVec2 pos, float size, ImU32 color);

}  // namespace theme
