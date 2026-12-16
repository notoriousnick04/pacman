#include "ui/theme.hpp"

namespace theme {

constexpr float kPi = 3.14159265358979323846f;

const ImU32 kBg = IM_COL32(16, 18, 38, 255);
const ImU32 kPanelBg = IM_COL32(24, 28, 56, 255);
const ImU32 kBorder = IM_COL32(232, 228, 208, 255);
const ImU32 kShadow = IM_COL32(8, 8, 20, 255);
const ImU32 kAccent = IM_COL32(255, 210, 63, 255);
const ImU32 kText = IM_COL32(240, 236, 220, 255);
const ImU32 kDim = IM_COL32(140, 146, 180, 255);
const ImU32 kPellet = IM_COL32(255, 184, 151, 255);
const ImU32 kGhostPink = IM_COL32(255, 184, 255, 255);
const ImU32 kGhostCyan = IM_COL32(0, 255, 255, 255);
const ImU32 kGhostRed = IM_COL32(255, 0, 0, 255);

void panel(ImDrawList* dl, ImVec2 min, ImVec2 max) {
  dl->AddRectFilled(ImVec2(min.x + 6, min.y + 6), ImVec2(max.x + 6, max.y + 6), kShadow, 8.0f);
  dl->AddRectFilled(min, max, kBorder, 8.0f);
  dl->AddRectFilled(ImVec2(min.x + 5, min.y + 5), ImVec2(max.x - 5, max.y - 5), kPanelBg,
                    5.0f);
  dl->AddRect(ImVec2(min.x + 9, min.y + 9), ImVec2(max.x - 9, max.y - 9), kShadow, 3.0f, 0,
              1.0f);
}

void pacman(ImDrawList* dl, ImVec2 center, float radius, float mouth) {
  dl->PathArcTo(center, radius, mouth, 2.0f * kPi - mouth, 24);
  dl->PathFillConvex(kAccent);
}

void ghost(ImDrawList* dl, ImVec2 top_center, float width, ImU32 body) {
  const float r = width / 2.0f;
  const float bottom = top_center.y + width * 1.15f;
  const ImVec2 center(top_center.x, top_center.y + r);

  dl->AddRectFilled(ImVec2(top_center.x - r, top_center.y), ImVec2(top_center.x + r, bottom),
                    body, r, ImDrawFlags_RoundCornersTop);

  const int feet = 4;
  const float step = width / feet;
  const float depth = step / 2.0f;
  for (int i = 0; i < feet; ++i) {
    const float x = top_center.x - r + step * i;
    dl->AddTriangleFilled(ImVec2(x, bottom), ImVec2(x + step / 2, bottom - depth),
                          ImVec2(x + step, bottom), body);
  }

  const float eye_r = r * 0.30f;
  const float pupil_r = eye_r * 0.5f;
  for (int side = -1; side <= 1; side += 2) {
    const ImVec2 eye(center.x + side * r * 0.38f, center.y - r * 0.1f);
    dl->AddCircleFilled(eye, eye_r, kBorder);
    dl->AddCircleFilled(ImVec2(eye.x + side * pupil_r * 0.4f, eye.y), pupil_r, kShadow);
  }
}

void cursor(ImDrawList* dl, ImVec2 pos, float size, ImU32 color) {
  dl->AddTriangleFilled(pos, ImVec2(pos.x, pos.y + size),
                        ImVec2(pos.x + size * 0.8f, pos.y + size / 2.0f), color);
}

}  // namespace theme
