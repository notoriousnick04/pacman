#include "ui/raster.hpp"

#include <algorithm>
#include <cmath>

namespace {

RasterStats g_stats;

float edge(float ax, float ay, float bx, float by, float px, float py) {
  return (px - ax) * (by - ay) - (py - ay) * (bx - ax);
}

uint32_t multiply(uint32_t color, const uint8_t* texel) {
  const uint32_t r = ((color >> 16) & 0xFF) * texel[0] / 255;
  const uint32_t g = ((color >> 8) & 0xFF) * texel[1] / 255;
  const uint32_t b = (color & 0xFF) * texel[2] / 255;
  const uint32_t a = (color >> 24) * texel[3] / 255;
  return (a << 24) | (r << 16) | (g << 8) | b;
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

void fill_span(uint32_t* row, int x0, int x1, uint32_t color) {
  if ((color >> 24) == 255) {
    for (int x = x0; x <= x1; ++x) row[x] = color;
  } else {
    for (int x = x0; x <= x1; ++x) row[x] = blend(row[x], color);
  }
}

// Span-fills a triangle whose color (and texture sample) is constant.
void fill_solid_triangle(const RasterVertex& a, const RasterVertex& b, const RasterVertex& c,
                         RasterTarget& t, uint32_t color, int minX, int maxX, int minY,
                         int maxY) {
  for (int y = minY; y < maxY; ++y) {
    const float py = static_cast<float>(y) + 0.5f;
    float lo = 1e30f, hi = -1e30f;
    int n = 0;
    auto cross = [&](const RasterVertex& p, const RasterVertex& q) {
      if ((p.y <= py && q.y > py) || (q.y <= py && p.y > py)) {
        const float x = p.x + (py - p.y) * (q.x - p.x) / (q.y - p.y);
        lo = std::min(lo, x);
        hi = std::max(hi, x);
        ++n;
      }
    };
    cross(a, b);
    cross(b, c);
    cross(c, a);
    if (n < 2) continue;
    int x0 = static_cast<int>(std::ceil(lo - 0.5f));
    int x1 = static_cast<int>(std::floor(hi - 0.5f));
    x0 = std::max(x0, minX);
    x1 = std::min(x1, maxX - 1);
    if (x0 <= x1) fill_span(t.pixels + static_cast<size_t>(y) * t.width, x0, x1, color);
  }
}

}  // namespace

RasterStats raster_stats() { return g_stats; }
void raster_stats_reset() { g_stats = RasterStats(); }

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

  const int minX = std::max(static_cast<int>(std::floor(std::min({v0->x, v1->x, v2->x}))),
                           std::max(t.clip_x0, 0));
  const int maxX = std::min(static_cast<int>(std::ceil(std::max({v0->x, v1->x, v2->x}))),
                           std::min(t.clip_x1, t.width));
  const int minY = std::max(static_cast<int>(std::floor(std::min({v0->y, v1->y, v2->y}))),
                           std::max(t.clip_y0, 0));
  const int maxY = std::min(static_cast<int>(std::ceil(std::max({v0->y, v1->y, v2->y}))),
                           std::min(t.clip_y1, t.height));
  if (minX >= maxX || minY >= maxY) return;
  ++g_stats.triangles;

  const bool textured = t.tex && t.tex_w > 0 && t.tex_h > 0;
  const bool constant_color = a.color == b.color && b.color == c.color;
  const bool constant_uv =
      !textured || (a.u == b.u && b.u == c.u && a.v == b.v && b.v == c.v);

  if (constant_color && constant_uv) {
    uint32_t color = a.color;
    if (textured) {
      int tx = static_cast<int>(a.u * static_cast<float>(t.tex_w));
      int ty = static_cast<int>(a.v * static_cast<float>(t.tex_h));
      tx = std::clamp(tx, 0, t.tex_w - 1);
      ty = std::clamp(ty, 0, t.tex_h - 1);
      color = multiply(color, t.tex + (static_cast<size_t>(ty) * t.tex_w + tx) * 4);
    }
    fill_solid_triangle(*v0, *v1, *v2, t, color, minX, maxX, minY, maxY);
    ++g_stats.fast_triangles;
    return;
  }

  const float invArea = 1.0f / area;

  // Edge functions evaluated at the first pixel center, then stepped
  // incrementally: d/dpx of edge(ax,ay,bx,by,p) is (by - ay).
  float w0 = edge(v1->x, v1->y, v2->x, v2->y, minX + 0.5f, minY + 0.5f);
  float w1 = edge(v2->x, v2->y, v0->x, v0->y, minX + 0.5f, minY + 0.5f);
  float w2 = edge(v0->x, v0->y, v1->x, v1->y, minX + 0.5f, minY + 0.5f);
  const float dx0 = v2->y - v1->y;
  const float dx1 = v0->y - v2->y;
  const float dx2 = v1->y - v0->y;
  const float dy0 = v1->x - v2->x;
  const float dy1 = v2->x - v0->x;
  const float dy2 = v0->x - v1->x;

  const float u0 = v0->u, u1 = v1->u, u2 = v2->u;
  const float vv0 = v0->v, vv1 = v1->v, vv2 = v2->v;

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


  for (int y = minY; y < maxY; ++y) {
    uint32_t* row = t.pixels + static_cast<size_t>(y) * t.width;
    float rw0 = w0, rw1 = w1, rw2 = w2;
    for (int x = minX; x < maxX; ++x) {
      if (rw0 >= 0 && rw1 >= 0 && rw2 >= 0) {
        const float l0 = rw0 * invArea;
        const float l1 = rw1 * invArea;
        const float l2 = rw2 * invArea;

        float tex_r = 255.0f, tex_g = 255.0f, tex_b = 255.0f, tex_a = 255.0f;
        if (textured) {
          const float u = l0 * u0 + l1 * u1 + l2 * u2;
          const float v = l0 * vv0 + l1 * vv1 + l2 * vv2;
          int tx = static_cast<int>(u * static_cast<float>(t.tex_w));
          int ty = static_cast<int>(v * static_cast<float>(t.tex_h));
          tx = std::clamp(tx, 0, t.tex_w - 1);
          ty = std::clamp(ty, 0, t.tex_h - 1);
          const uint8_t* texel = t.tex + (static_cast<size_t>(ty) * t.tex_w + tx) * 4;
          tex_a = static_cast<float>(texel[3]);
          if (tex_a == 0.0f) {
            rw0 += dx0; rw1 += dx1; rw2 += dx2;
            continue;
          }
          tex_r = static_cast<float>(texel[0]);
          tex_g = static_cast<float>(texel[1]);
          tex_b = static_cast<float>(texel[2]);
        }

        float r = (l0 * cr0 + l1 * cr1 + l2 * cr2) * tex_r / 255.0f;
        float g = (l0 * cg0 + l1 * cg1 + l2 * cg2) * tex_g / 255.0f;
        float bl = (l0 * cb0 + l1 * cb1 + l2 * cb2) * tex_b / 255.0f;
        float alpha = (l0 * ca0 + l1 * ca1 + l2 * ca2) * tex_a / 255.0f;

        const uint32_t src = (static_cast<uint32_t>(std::clamp(alpha, 0.0f, 255.0f)) << 24) |
                             (static_cast<uint32_t>(std::clamp(r, 0.0f, 255.0f)) << 16) |
                             (static_cast<uint32_t>(std::clamp(g, 0.0f, 255.0f)) << 8) |
                             static_cast<uint32_t>(std::clamp(bl, 0.0f, 255.0f));
        row[x] = blend(row[x], src);
        ++g_stats.pixels;
      }
      rw0 += dx0;
      rw1 += dx1;
      rw2 += dx2;
    }
    w0 += dy0;
    w1 += dy1;
    w2 += dy2;
  }
}
