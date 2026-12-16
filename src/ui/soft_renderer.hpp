#pragma once

struct SDL_Renderer;
struct ImDrawData;

// Minimal ImGui renderer for SDL2 < 2.0.17 (no SDL_RenderGeometry):
// software-rasterizes ImDrawData into an ARGB8888 texture.

bool soft_renderer_init(SDL_Renderer* renderer);

// Call once after adding fonts and before the first frame.
void soft_renderer_create_font_texture();

void soft_renderer_new_frame();
void soft_renderer_render_draw_data(ImDrawData* draw_data);
void soft_renderer_shutdown();
