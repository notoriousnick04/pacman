#include "harness.hpp"
#include "ui/raster.hpp"

TEST(fills_axis_aligned_triangle) {
  uint32_t px[4 * 4] = {};
  RasterTarget t{px, 4, 4, nullptr, 0, 0};
  RasterVertex a{0, 0, 0, 0, 0xFFFFFFFF};
  RasterVertex b{4, 0, 0, 0, 0xFFFFFFFF};
  RasterVertex c{0, 4, 0, 0, 0xFFFFFFFF};
  raster_triangle(a, b, c, t);
  CHECK_EQ(px[0], 0xFFFFFFFFu);   // (0,0) center (0.5,0.5) inside
  CHECK_EQ(px[5], 0xFFFFFFFFu);   // (1,1) center (1.5,1.5) inside
  CHECK_EQ(px[3 * 4 + 3], 0u);    // (3,3) center (3.5,3.5) outside hypotenuse
}

TEST(samples_texture_per_texel) {
  // 2x2 texture: even texels opaque white, odd texels fully transparent.
  uint8_t tex[2 * 2 * 4] = {
      255, 255, 255, 255, 255, 255, 255, 0,
      255, 255, 255, 255, 255, 255, 255, 0,
  };
  uint32_t px[2 * 2] = {};
  RasterTarget t{px, 2, 2, tex, 2, 2};
  RasterVertex a{0, 0, 0, 0, 0xFFFFFFFF};
  RasterVertex b{2, 0, 1, 0, 0xFFFFFFFF};
  RasterVertex c{0, 2, 0, 1, 0xFFFFFFFF};
  RasterVertex d{2, 2, 1, 1, 0xFFFFFFFF};
  raster_triangle(a, b, c, t);
  raster_triangle(b, d, c, t);
  CHECK_EQ(px[0], 0xFFFFFFFFu);  // samples texel (0,0)
  CHECK_EQ(px[1], 0u);           // samples texel (1,0) - transparent
  CHECK_EQ(px[2], 0xFFFFFFFFu);  // samples texel (0,1)
  CHECK_EQ(px[3], 0u);           // samples texel (1,1)
}

TEST(alpha_blends_over_destination) {
  uint32_t px[1] = {0xFF0000FFu};  // opaque red destination (ARGB: A=FF R=00 G=00 B=FF)
  RasterTarget t{px, 1, 1, nullptr, 0, 0};
  RasterVertex a{0, 0, 0, 0, 0x80FFFFFF};  // 50% white
  RasterVertex b{1, 0, 0, 0, 0x80FFFFFF};
  RasterVertex c{0, 1, 0, 0, 0x80FFFFFF};
  raster_triangle(a, b, c, t);
  // ~50% white over red: R rises, B stays high, alpha stays opaque.
  CHECK((px[0] >> 24) == 0xFFu);
  CHECK(((px[0] >> 16) & 0xFF) > 0x40);
  CHECK(((px[0] >> 8) & 0xFF) > 0x40);
  CHECK((px[0] & 0xFF) > 0x40);
}

TEST(clips_to_target_rect) {
  uint32_t px[4 * 4] = {};
  RasterTarget t{px, 4, 4, nullptr, 0, 0};
  t.clip_x0 = 0; t.clip_y0 = 0; t.clip_x1 = 2; t.clip_y1 = 2;
  RasterVertex a{0, 0, 0, 0, 0xFFFFFFFF};
  RasterVertex b{4, 0, 0, 0, 0xFFFFFFFF};
  RasterVertex c{0, 4, 0, 0, 0xFFFFFFFF};
  raster_triangle(a, b, c, t);
  CHECK_EQ(px[0], 0xFFFFFFFFu);
  CHECK_EQ(px[3 * 4 + 3], 0u);  // outside clip
}

TEST(solid_slanted_triangle_scanline) {
  uint32_t px[4 * 4] = {};
  RasterTarget t{px, 4, 4, nullptr, 0, 0};
  RasterVertex a{0, 0, 0, 0, 0xFFFF0000};
  RasterVertex b{4, 2, 0, 0, 0xFFFF0000};
  RasterVertex c{0, 4, 0, 0, 0xFFFF0000};
  raster_triangle(a, b, c, t);
  CHECK_EQ(px[0], 0xFFFF0000u);       // row 0: only x=0
  CHECK_EQ(px[1], 0u);
  CHECK_EQ(px[4], 0xFFFF0000u);       // row 1: x=0..2
  CHECK_EQ(px[5], 0xFFFF0000u);
  CHECK_EQ(px[6], 0xFFFF0000u);
  CHECK_EQ(px[7], 0u);
  CHECK_EQ(px[12], 0xFFFF0000u);      // row 3: only x=0
  CHECK_EQ(px[13], 0u);
}

TEST(solid_triangles_take_the_fast_path) {
  raster_stats_reset();
  uint32_t px[4 * 4] = {};
  RasterTarget t{px, 4, 4, nullptr, 0, 0};
  RasterVertex a{0, 0, 0, 0, 0xFFFFFFFF};
  RasterVertex b{4, 0, 0, 0, 0xFFFFFFFF};
  RasterVertex c{0, 4, 0, 0, 0xFFFFFFFF};
  raster_triangle(a, b, c, t);
  CHECK_EQ(raster_stats().fast_triangles, 1ull);
}
