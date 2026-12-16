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

// Pixel-art sprites: a 15x15 Pacman and a 15x16 ghost, drawn from a
// low-res grid with each cell as a pixel_size square.
void pacman_sprite(ImDrawList* dl, ImVec2 top_left, float pixel_size, ImU32 color);
void ghost_sprite(ImDrawList* dl, ImVec2 top_left, float pixel_size, ImU32 body);

// Right-pointing selection triangle.
void cursor(ImDrawList* dl, ImVec2 pos, float size, ImU32 color);

}  // namespace theme
