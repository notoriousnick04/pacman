#include "ui/theme.hpp"

namespace theme {

constexpr float kPi = 3.14159265358979323846f;

const ImU32 kYellow = IM_COL32(255, 204, 0, 255);
const ImU32 kMazeBlue = IM_COL32(33, 33, 222, 255);
const ImU32 kWhite = IM_COL32(255, 255, 255, 255);
const ImU32 kDim = IM_COL32(136, 136, 136, 255);
const ImU32 kPellet = IM_COL32(255, 184, 151, 255);
const ImU32 kGhostPink = IM_COL32(255, 184, 255, 255);
const ImU32 kGhostCyan = IM_COL32(0, 255, 255, 255);
const ImU32 kGhostRed = IM_COL32(255, 0, 0, 255);
const ImU32 kBlack = IM_COL32(0, 0, 0, 255);

void pacman(ImDrawList* dl, ImVec2 center, float radius, float mouth) {
  const int segments = 24;
  dl->PathArcTo(center, radius, mouth, 2.0f * kPi - mouth, segments);
  dl->PathFillConvex(kYellow);
}

void ghost(ImDrawList* dl, ImVec2 top_center, float width, ImU32 body) {
  const float r = width / 2.0f;
  const float bottom = top_center.y + width * 1.15f;
  const ImVec2 center(top_center.x, top_center.y + r);

  dl->AddRectFilled(ImVec2(top_center.x - r, top_center.y), ImVec2(top_center.x + r, bottom),
                    body, r, ImDrawFlags_RoundCornersTop);

  // Feet: triangular humps along the bottom edge.
  const int feet = 4;
  const float step = width / feet;
  const float depth = step / 2.0f;
  for (int i = 0; i < feet; ++i) {
    const float x = top_center.x - r + step * i;
    dl->AddTriangleFilled(ImVec2(x, bottom), ImVec2(x + step / 2, bottom - depth),
                          ImVec2(x + step, bottom), body);
  }

  // Eyes.
  const float eye_r = r * 0.30f;
  const float pupil_r = eye_r * 0.5f;
  for (int side = -1; side <= 1; side += 2) {
    const ImVec2 eye(center.x + side * r * 0.38f, center.y - r * 0.1f);
    dl->AddCircleFilled(eye, eye_r, kWhite);
    dl->AddCircleFilled(ImVec2(eye.x + side * pupil_r * 0.4f, eye.y), pupil_r, kBlack);
  }
}

void maze_frame(ImDrawList* dl, ImVec2 min, ImVec2 max) {
  dl->AddRect(min, max, kMazeBlue, 0.0f, 0, 6.0f);
  dl->AddRect(ImVec2(min.x + 14, min.y + 14), ImVec2(max.x - 14, max.y - 14), kMazeBlue,
              0.0f, 0, 2.0f);

  // Corner power pellets.
  const float dot = 7.0f;
  const ImVec2 corners[] = {
      ImVec2(min.x + 14, min.y + 14), ImVec2(max.x - 14, min.y + 14),
      ImVec2(min.x + 14, max.y - 14), ImVec2(max.x - 14, max.y - 14),
  };
  for (const ImVec2& c : corners) dl->AddCircleFilled(c, dot, kPellet);

  // A few pellets along the top and bottom to suggest the maze.
  for (float x = min.x + 90; x < max.x - 80; x += 120) {
    dl->AddCircleFilled(ImVec2(x, min.y + 14), 3.0f, kPellet);
    dl->AddCircleFilled(ImVec2(x, max.y - 14), 3.0f, kPellet);
  }
}

}  // namespace theme
