// Host-side ASan harness for the ImGui draw path + our rasterizer.
// Not part of the normal build; run manually:
//   g++ -std=c++17 -g -O1 -fsanitize=address -I src -I third_party/imgui \
//       -I third_party/imgui/backends -I third_party/qrcodegen \
//       tests/host_render_check.cpp src/ui/raster.cpp src/ui/qr.cpp \
//       third_party/imgui/imgui*.cpp third_party/qrcodegen/qrcodegen.cpp \
//       third_party/cjson/cJSON.c -o /tmp/render_check && /tmp/render_check
#include <cstdio>
#include <vector>

#include "imgui.h"
#include "imgui_internal.h"
#include "qrcodegen.hpp"
#include "ui/qr.hpp"
#include "ui/raster.hpp"

namespace {

std::vector<uint32_t> g_pixels(1920 * 1080);
uint8_t* g_font = nullptr;
int g_font_w = 0;
int g_font_h = 0;

void rasterize_all(ImDrawData* data) {
  RasterTarget target;
  target.pixels = g_pixels.data();
  target.width = 1920;
  target.height = 1080;
  target.tex = g_font;
  target.tex_w = g_font_w;
  target.tex_h = g_font_h;
  for (int n = 0; n < data->CmdListsCount; ++n) {
    const ImDrawList* list = data->CmdLists[n];
    for (const ImDrawCmd& cmd : list->CmdBuffer) {
      if (cmd.UserCallback) continue;
      target.clip_x0 = static_cast<int>(cmd.ClipRect.x);
      target.clip_y0 = static_cast<int>(cmd.ClipRect.y);
      target.clip_x1 = static_cast<int>(cmd.ClipRect.z);
      target.clip_y1 = static_cast<int>(cmd.ClipRect.w);
      const ImDrawIdx* indices = list->IdxBuffer.Data + cmd.IdxOffset;
      const ImDrawVert* vertices = list->VtxBuffer.Data + cmd.VtxOffset;
      for (unsigned i = 0; i + 2 < cmd.ElemCount; i += 3) {
        RasterVertex v[3];
        for (int k = 0; k < 3; ++k) {
          const ImDrawVert& src = vertices[indices[i + k]];
          v[k].x = src.pos.x;
          v[k].y = src.pos.y;
          v[k].u = src.uv.x;
          v[k].v = src.uv.y;
          v[k].color = (src.col & 0xFF00FF00u) | ((src.col & 0xFFu) << 16) |
                       ((src.col >> 16) & 0xFFu);
        }
        raster_triangle(v[0], v[1], v[2], target);
      }
    }
  }
}

}  // namespace

int main() {
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.DisplaySize = ImVec2(1920, 1080);
  io.Fonts->AddFontFromFileTTF("assets/fonts/pixel.ttf", 22.0f);
  io.Fonts->AddFontFromFileTTF("assets/fonts/pixel.ttf", 36.0f);
  unsigned char* pixels = nullptr;
  io.Fonts->GetTexDataAsRGBA32(&pixels, &g_font_w, &g_font_h);
  g_font = pixels;
  io.Fonts->SetTexID((ImTextureID)1);

  for (int frame = 0; frame < 200; ++frame) {
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(1920, 1080));
    ImGui::Begin("##root", nullptr, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoDecoration);
    ImGui::Text("FRAME %d HELLO PACMAN", frame);
    ImGui::Text("QUEUED RESOLVING DOWNLOADING DONE FAILED 12.3 / 45.6 MB 2.4 MB/s",
                ImGui::GetWindowSize().x);
    for (int i = 0; i < 10; ++i) {
      ImGui::Text("row %d - a moderately long line of text to exercise glyphs", i);
    }
    draw_qr(ImGui::GetWindowDrawList(), "http://192.168.0.105:8080/eeffa9ea/",
            ImVec2(200, 200), 440.0f, IM_COL32(0, 0, 0, 255), IM_COL32(255, 255, 255, 255));
    ImGui::End();
    ImGui::Render();
    rasterize_all(ImGui::GetDrawData());
  }

  ImGui::DestroyContext();
  std::printf("render check done, no ASan errors\n");
  return 0;
}
