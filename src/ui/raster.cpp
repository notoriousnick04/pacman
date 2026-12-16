#include "ui/raster.hpp"

#include <algorithm>
#include <cmath>

namespace {

float edge(float ax, float ay, float bx, float by, float px, float py) {
  return (px - ax) * (by - ay) - (py - ay) * (bx - ax);
}

uint32_t blend(uint32_t dst, uint32_t src) {
  const uint32_t sa = src >> 24;
  if (sa == 0) return dst;
  if (sa == 255) return src;

  const uint32_t da = dst >> 24;
  const uint32_t inv = 255 - sa;
  const uint32_t out_a = sa + da * inv / 255;
  if (out_a == 0) return 0;

  auto channel = [&](int shift) -> uint32_t {
    const uint32_t s = (src >> shift) & 0xFF;
    const uint32_t d = (dst >> shift) & 0xFF;
    return ((s * sa + d * da * inv / 255) / out_a) & 0xFF;
  };
  return (out_a << 24) | (channel(16) << 16) | (channel(8) << 8) | channel(0);
}

}  // namespace

void raster_triangle(const RasterVertex& a, const RasterVertex& b, const RasterVertex& c,
                     RasterTarget& t) {
  if (!t.pixels || t.width <= 0 || t.height <= 0) return;

  float area = edge(a.x, a.y, b.x, b.y, c.x, c.y);
  if (area == 0) return;

  const RasterVertex* v0 = &a;
  const RasterVertex* v1 = &b;
  const RasterVertex* v2 = &c;
  if (area < 0) {
    std::swap(v1, v2);
    area = -area;
  }

  const float minxf = std::min({v0->x, v1->x, v2->x});
  const float maxxf = std::max({v0->x, v1->x, v2->x});
  const float minyf = std::min({v0->y, v1->y, v2->y});
  const float maxyf = std::max({v0->y, v1->y, v2->y});

  const int minX = std::max(static_cast<int>(std::floor(minxf)), std::max(t.clip_x0, 0));
  const int maxX = std::min(static_cast<int>(std::ceil(maxxf)), std::min(t.clip_x1, t.width));
  const int minY = std::max(static_cast<int>(std::floor(minyf)), std::max(t.clip_y0, 0));
  const int maxY = std::min(static_cast<int>(std::ceil(maxyf)), std::min(t.clip_y1, t.height));

  const float cr0 = static_cast<float>((v0->color >> 16) & 0xFF);
  const float cg0 = static_cast<float>((v0->color >> 8) & 0xFF);
  const float cb0 = static_cast<float>(v0->color & 0xFF);
  const float ca0 = static_cast<float>(v0->color >> 24);
  const float cr1 = static_cast<float>((v1->color >> 16) & 0xFF);
  const float cg1 = static_cast<float>((v1->color >> 8) & 0xFF);
  const float cb1 = static_cast<float>(v1->color & 0xFF);
  const float ca1 = static_cast<float>(v1->color >> 24);
  const float cr2 = static_cast<float>((v2->color >> 16) & 0xFF);
  const float cg2 = static_cast<float>((v2->color >> 8) & 0xFF);
  const float cb2 = static_cast<float>(v2->color & 0xFF);
  const float ca2 = static_cast<float>(v2->color >> 24);

  const float invArea = 1.0f / area;

  for (int y = minY; y < maxY; ++y) {
    const float py = static_cast<float>(y) + 0.5f;
    uint32_t* row = t.pixels + static_cast<size_t>(y) * t.width;
    for (int x = minX; x < maxX; ++x) {
      const float px = static_cast<float>(x) + 0.5f;

      const float w0 = edge(v1->x, v1->y, v2->x, v2->y, px, py);
      const float w1 = edge(v2->x, v2->y, v0->x, v0->y, px, py);
      const float w2 = edge(v0->x, v0->y, v1->x, v1->y, px, py);
      if (w0 < 0 || w1 < 0 || w2 < 0) continue;

      const float l0 = w0 * invArea;
      const float l1 = w1 * invArea;
      const float l2 = w2 * invArea;

      float r = l0 * cr0 + l1 * cr1 + l2 * cr2;
      float g = l0 * cg0 + l1 * cg1 + l2 * cg2;
      float b = l0 * cb0 + l1 * cb1 + l2 * cb2;
      float alpha = l0 * ca0 + l1 * ca1 + l2 * ca2;

      if (t.tex && t.tex_w > 0 && t.tex_h > 0) {
        const float u = l0 * v0->u + l1 * v1->u + l2 * v2->u;
        const float v = l0 * v0->v + l1 * v1->v + l2 * v2->v;
        int tx = static_cast<int>(u * static_cast<float>(t.tex_w));
        int ty = static_cast<int>(v * static_cast<float>(t.tex_h));
        tx = std::clamp(tx, 0, t.tex_w - 1);
        ty = std::clamp(ty, 0, t.tex_h - 1);
        const uint8_t* texel = t.tex + (static_cast<size_t>(ty) * t.tex_w + tx) * 4;
        r = r * texel[0] / 255.0f;
        g = g * texel[1] / 255.0f;
        b = b * texel[2] / 255.0f;
        alpha = alpha * texel[3] / 255.0f;
      }

      const uint32_t src = (static_cast<uint32_t>(std::clamp(alpha, 0.0f, 255.0f)) << 24) |
                           (static_cast<uint32_t>(std::clamp(r, 0.0f, 255.0f)) << 16) |
                           (static_cast<uint32_t>(std::clamp(g, 0.0f, 255.0f)) << 8) |
                           static_cast<uint32_t>(std::clamp(b, 0.0f, 255.0f));
      row[x] = blend(row[x], src);
    }
  }
}
