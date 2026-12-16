#pragma once
#include <imgui.h>

#include <string>

// Draws text as a QR code inside a size x size square at top_left.
void draw_qr(ImDrawList* dl, const std::string& text, ImVec2 top_left, float size, ImU32 fg,
             ImU32 bg);
