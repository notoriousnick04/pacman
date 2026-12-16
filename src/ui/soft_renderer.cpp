#include "ui/soft_renderer.hpp"

#include <SDL.h>

#include <imgui.h>

#include <algorithm>
#include <cstdint>
#include <vector>

#include "core/log.hpp"
#include "ui/raster.hpp"

namespace {

SDL_Renderer* g_renderer = nullptr;
SDL_Texture* g_texture = nullptr;
std::vector<uint32_t> g_pixels;
std::vector<uint8_t> g_font_tex;
int g_font_w = 0;
int g_font_h = 0;
int g_w = 0;
int g_h = 0;

uint32_t g_perf_raster = 0;
uint32_t g_perf_upload = 0;
uint32_t g_perf_copy = 0;
int g_perf_frames = 0;
uint32_t g_perf_last = 0;

constexpr uint32_t kBackground = 0xFF0C0C14;  // 0xAARRGGBB

// ImGui colors are 0xAABBGGRR; our rasterizer wants 0xAARRGGBB.
uint32_t to_argb(uint32_t imgui_color) {
  return (imgui_color & 0xFF00FF00u) | ((imgui_color & 0xFFu) << 16) |
         ((imgui_color >> 16) & 0xFFu);
}

}  // namespace

bool soft_renderer_init(SDL_Renderer* renderer) {
  g_renderer = renderer;
  return renderer != nullptr;
}

void soft_renderer_create_font_texture() {
  unsigned char* pixels = nullptr;
  int w = 0, h = 0;
  ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);
  if (!pixels || w <= 0 || h <= 0) return;
  g_font_tex.assign(pixels, pixels + static_cast<size_t>(w) * h * 4);
  g_font_w = w;
  g_font_h = h;
  ImGui::GetIO().Fonts->SetTexID(static_cast<ImTextureID>(1));
}

void soft_renderer_new_frame() {}

void soft_renderer_render_draw_data(ImDrawData* data) {
  if (!g_renderer || !data) return;
  const int w = static_cast<int>(data->DisplaySize.x);
  const int h = static_cast<int>(data->DisplaySize.y);
  if (w <= 0 || h <= 0) return;

  if (w != g_w || h != g_h) {
    g_w = w;
    g_h = h;
    g_pixels.assign(static_cast<size_t>(w) * h, kBackground);
    if (g_texture) SDL_DestroyTexture(g_texture);
    g_texture = SDL_CreateTexture(g_renderer, SDL_PIXELFORMAT_ARGB8888,
                                 SDL_TEXTUREACCESS_STREAMING, w, h);
    if (!g_texture) return;
    SDL_SetTextureBlendMode(g_texture, SDL_BLENDMODE_NONE);
  }
  std::fill(g_pixels.begin(), g_pixels.end(), kBackground);

  const uint32_t t0 = SDL_GetTicks();

  const ImVec2 offset = data->DisplayPos;
  for (int n = 0; n < data->CmdListsCount; ++n) {
    const ImDrawList* list = data->CmdLists[n];
    for (const ImDrawCmd& cmd : list->CmdBuffer) {
      if (cmd.UserCallback) {
        if (cmd.UserCallback != ImDrawCallback_ResetRenderState)
          cmd.UserCallback(list, &cmd);
        continue;
      }
      RasterTarget target;
      target.pixels = g_pixels.data();
      target.width = g_w;
      target.height = g_h;
      target.tex = g_font_tex.data();
      target.tex_w = g_font_w;
      target.tex_h = g_font_h;
      target.clip_x0 = static_cast<int>(cmd.ClipRect.x - offset.x);
      target.clip_y0 = static_cast<int>(cmd.ClipRect.y - offset.y);
      target.clip_x1 = static_cast<int>(cmd.ClipRect.z - offset.x);
      target.clip_y1 = static_cast<int>(cmd.ClipRect.w - offset.y);

      const ImDrawIdx* indices = list->IdxBuffer.Data + cmd.IdxOffset;
      const ImDrawVert* vertices = list->VtxBuffer.Data + cmd.VtxOffset;
      for (unsigned i = 0; i + 2 < cmd.ElemCount; i += 3) {
        RasterVertex v[3];
        for (int k = 0; k < 3; ++k) {
          const ImDrawVert& src = vertices[indices[i + k]];
          v[k].x = src.pos.x - offset.x;
          v[k].y = src.pos.y - offset.y;
          v[k].u = src.uv.x;
          v[k].v = src.uv.y;
          v[k].color = to_argb(src.col);
        }
        raster_triangle(v[0], v[1], v[2], target);
      }
    }
  }

  const uint32_t t1 = SDL_GetTicks();
  SDL_UpdateTexture(g_texture, nullptr, g_pixels.data(), g_w * 4);
  const uint32_t t2 = SDL_GetTicks();
  SDL_RenderCopy(g_renderer, g_texture, nullptr, nullptr);
  const uint32_t t3 = SDL_GetTicks();

  g_perf_raster += t1 - t0;
  g_perf_upload += t2 - t1;
  g_perf_copy += t3 - t2;
  ++g_perf_frames;
  if (t3 - g_perf_last >= 5000) {
    const RasterStats stats = raster_stats();
    app_log("perf-detail: raster %u, upload %u, copy %u ms (n=%d; %llu tris, %llu px/frame)",
            g_perf_raster / g_perf_frames, g_perf_upload / g_perf_frames,
            g_perf_copy / g_perf_frames, g_perf_frames, stats.triangles / g_perf_frames,
            stats.pixels / g_perf_frames);
    raster_stats_reset();
    g_perf_last = t3;
    g_perf_raster = g_perf_upload = g_perf_copy = 0;
    g_perf_frames = 0;
  }
}

void soft_renderer_shutdown() {
  if (g_texture) SDL_DestroyTexture(g_texture);
  g_texture = nullptr;
  g_pixels.clear();
  g_font_tex.clear();
  g_w = g_h = 0;
}
