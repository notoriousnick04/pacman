#pragma once
#include <cstdint>

// Vertex in screen space with normalized UV and 0xAARRGGBB color.
struct RasterVertex {
  float x = 0, y = 0;
  float u = 0, v = 0;
  uint32_t color = 0xFFFFFFFF;
};

struct RasterTarget {
  uint32_t* pixels = nullptr;
  int width = 0;
  int height = 0;
  const uint8_t* tex = nullptr;  // RGBA8, optional
  int tex_w = 0;
  int tex_h = 0;
  int clip_x0 = 0;
  int clip_y0 = 0;
  int clip_x1 = 0x7FFFFFFF;
  int clip_y1 = 0x7FFFFFFF;
};

void raster_triangle(const RasterVertex& a, const RasterVertex& b, const RasterVertex& c,
                     RasterTarget& target);

// Cheap instrumentation for perf logs.
struct RasterStats { unsigned long long triangles = 0; unsigned long long pixels = 0; unsigned long long fast_triangles = 0; };
RasterStats raster_stats();
void raster_stats_reset();
