#include "ui/theme.hpp"

#include <cmath>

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

namespace {

constexpr int kSpriteMax = 16;

struct Sprite {
  int w = 0;
  int h = 0;
  // 0 = empty, 1 = body, 2 = eye white, 3 = pupil.
  unsigned char cell[kSpriteMax][kSpriteMax] = {};
};

void draw_sprite(ImDrawList* dl, const Sprite& s, ImVec2 top_left, float px,
                 ImU32 body, ImU32 eye, ImU32 pupil) {
  for (int y = 0; y < s.h; ++y) {
    int run = -1;
    unsigned char run_kind = 0;
    for (int x = 0; x <= s.w; ++x) {
      const unsigned char kind = x < s.w ? s.cell[y][x] : 0;
      if (kind != 0 && run < 0) {
        run = x;
        run_kind = kind;
      } else if (run >= 0 && kind != run_kind) {
        const ImU32 color = run_kind == 1 ? body : (run_kind == 2 ? eye : pupil);
        dl->AddRectFilled(ImVec2(top_left.x + run * px, top_left.y + y * px),
                          ImVec2(top_left.x + x * px, top_left.y + (y + 1) * px), color);
        run = kind != 0 ? x : -1;
        run_kind = kind;
      }
    }
  }
}

const Sprite& pacman_grid() {
  static const Sprite s = [] {
    Sprite g;
    g.w = 15;
    g.h = 15;
    const float c = 7.5f;
    const float r = 7.3f;
    const float mouth = 0.42f;
    for (int y = 0; y < g.h; ++y) {
      for (int x = 0; x < g.w; ++x) {
        const float dx = x + 0.5f - c;
        const float dy = y + 0.5f - c;
        if (dx * dx + dy * dy > r * r) continue;
        if (dx > 0.0f && std::fabs(std::atan2(dy, dx)) < mouth) continue;
        g.cell[y][x] = 1;
      }
    }
    return g;
  }();
  return s;
}

const Sprite& ghost_grid() {
  static const Sprite s = [] {
    Sprite g;
    g.w = 15;
    g.h = 16;
    const float c = 7.0f;
    const float r = 7.0f;
    for (int y = 0; y < g.h; ++y) {
      for (int x = 0; x < g.w; ++x) {
        bool body = false;
        if (y <= 7) {
          const float dx = x + 0.5f - (c + 0.5f);
          const float dy = y + 0.5f - (c + 0.5f);
          body = dx * dx + dy * dy <= r * r;
        } else if (y < g.h - 1) {
          body = true;
        } else {
          body = (x % 4) < 2;  // wavy feet
        }
        if (body) g.cell[y][x] = 1;
      }
    }
    // Eyes.
    for (int y = 4; y <= 7; ++y) {
      for (int x = 3; x <= 5; ++x) g.cell[y][x] = 2;
      for (int x = 9; x <= 11; ++x) g.cell[y][x] = 2;
    }
    for (int y = 6; y <= 7; ++y) {
      g.cell[y][4] = 3;
      g.cell[y][5] = 3;
      g.cell[y][10] = 3;
      g.cell[y][11] = 3;
    }
    return g;
  }();
  return s;
}

}  // namespace

void panel(ImDrawList* dl, ImVec2 min, ImVec2 max) {
  dl->AddRectFilled(ImVec2(min.x + 6, min.y + 6), ImVec2(max.x + 6, max.y + 6), kShadow, 8.0f);
  dl->AddRectFilled(min, max, kBorder, 8.0f);
  dl->AddRectFilled(ImVec2(min.x + 5, min.y + 5), ImVec2(max.x - 5, max.y - 5), kPanelBg,
                    5.0f);
  dl->AddRect(ImVec2(min.x + 9, min.y + 9), ImVec2(max.x - 9, max.y - 9), kShadow, 3.0f, 0,
              1.0f);
}

void pacman_sprite(ImDrawList* dl, ImVec2 top_left, float pixel_size, ImU32 color) {
  draw_sprite(dl, pacman_grid(), top_left, pixel_size, color, kBorder, kShadow);
}

void ghost_sprite(ImDrawList* dl, ImVec2 top_left, float pixel_size, ImU32 body) {
  draw_sprite(dl, ghost_grid(), top_left, pixel_size, body, kBorder, kShadow);
}

void cursor(ImDrawList* dl, ImVec2 pos, float size, ImU32 color) {
  dl->AddTriangleFilled(pos, ImVec2(pos.x, pos.y + size),
                        ImVec2(pos.x + size * 0.8f, pos.y + size / 2.0f), color);
}

}  // namespace theme
