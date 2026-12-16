#include "ui/app.hpp"

#include <SDL.h>

#include <imgui.h>
#include <imgui_impl_sdl2.h>

#include "ui/soft_renderer.hpp"

#include <cstdio>

#include "app_info.h"
#include "core/config.hpp"
#include "ui/input.hpp"

namespace {

constexpr int kWidth = 1920;
constexpr int kHeight = 1080;
constexpr int kOptionsCount = 4;

const char* kOptions[kOptionsCount] = {
    "Check for updates",
    "Skip check on startup",
    "About",
    "Exit",
};

const ImVec4 kYellow(1.0f, 0.80f, 0.0f, 1.0f);
const ImVec4 kDim(0.6f, 0.6f, 0.65f, 1.0f);

std::string config_path() { return std::string(app::kDataDir) + "/config.json"; }

ImFont* load_font(ImGuiIO& io) {
  const char* candidates[] = {
      "app0:/assets/fonts/ui.ttf",
      "assets/fonts/ui.ttf",
      "/app0/assets/fonts/ui.ttf",
  };
  for (const char* path : candidates) {
    if (FILE* f = std::fopen(path, "rb")) {
      std::fclose(f);
      if (ImFont* font = io.Fonts->AddFontFromFileTTF(path, 30.0f)) return font;
    }
  }
  return io.Fonts->AddFontDefault();
}

void apply_style() {
  ImGui::StyleColorsDark();
  ImGuiStyle& style = ImGui::GetStyle();
  style.WindowRounding = 12.0f;
  style.FrameRounding = 8.0f;
  style.ItemSpacing = ImVec2(12, 14);
  style.WindowPadding = ImVec2(32, 28);
  ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
}

void handle_input(AppState& s, const InputState& in) {
  switch (s.screen) {
    case Screen::Downloads:
      if (in.menu || in.confirm) {
        s.screen = Screen::Options;
        s.optionsIndex = 0;
      }
      break;
    case Screen::Options:
      if (in.down) s.optionsIndex = (s.optionsIndex + 1) % kOptionsCount;
      if (in.up) s.optionsIndex = (s.optionsIndex + kOptionsCount - 1) % kOptionsCount;
      if (in.back) s.screen = Screen::Downloads;
      if (in.confirm) {
        if (s.optionsIndex == 3) {
          s.quitRequested = true;
        } else if (s.optionsIndex == 0) {
          s.toast = "Update check arrives in the next task";
        } else if (s.optionsIndex == 1) {
          s.config.skipUpdateCheck = !s.config.skipUpdateCheck;
        }
      }
      break;
    case Screen::UpdateDialog:
      if (in.back) s.screen = Screen::Options;
      break;
  }
}

void draw_header() {
  ImGui::PushStyleColor(ImGuiCol_Text, kYellow);
  ImGui::TextUnformatted("PACMAN");
  ImGui::PopStyleColor();
  ImGui::SameLine();
  ImGui::TextDisabled("v%s", app::kVersion);
  ImGui::Separator();
}

void draw_downloads(AppState& s) {
  draw_header();
  ImGui::Dummy(ImVec2(0, 60));
  ImGui::TextDisabled("No downloads yet.");
  ImGui::TextDisabled("Pasting PKG links arrives in v0.2.");
  (void)s;
}

void draw_options(AppState& s) {
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x / 2, vp->Pos.y + vp->Size.y / 2),
                         ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(760, 0));
  if (ImGui::Begin("Options", nullptr,
                   ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                       ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
    for (int i = 0; i < kOptionsCount; ++i) {
      bool selected = (i == s.optionsIndex);
      if (selected) ImGui::PushStyleColor(ImGuiCol_Text, kYellow);
      ImGui::Text("%s%s", selected ? "> " : "  ", kOptions[i]);
      if (selected) ImGui::PopStyleColor();
      if (i == 1) {
        ImGui::SameLine();
        ImGui::TextColored(kYellow, "%s", s.config.skipUpdateCheck ? "[x]" : "[ ]");
      }
    }
    ImGui::Separator();
    ImGui::TextDisabled("Cross: select   Circle: back");
  }
  ImGui::End();
}

void draw_update_dialog(AppState& s) {
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x / 2, vp->Pos.y + vp->Size.y / 2),
                         ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(820, 0));
  if (ImGui::Begin("Update", nullptr,
                   ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                       ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
    ImGui::Text("New version v%s available (you have v%s).",
                version_to_string(s.update.latest).c_str(), app::kVersion);
    ImGui::Separator();
    ImGui::TextDisabled("Circle: later");
  }
  ImGui::End();
}

void draw_toast(AppState& s) {
  if (s.toast.empty()) return;
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + 40, vp->Pos.y + vp->Size.y - 140));
  ImGui::SetNextWindowBgAlpha(0.9f);
  if (ImGui::Begin("##toast", nullptr,
                   ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                       ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing)) {
    ImGui::TextUnformatted(s.toast.c_str());
  }
  ImGui::End();
}

void draw(AppState& s) {
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(vp->Pos);
  ImGui::SetNextWindowSize(vp->Size);
  ImGui::Begin("##root", nullptr,
               ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                   ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                   ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBringToFrontOnFocus);

  draw_header();
  ImGui::Dummy(ImVec2(0, 40));
  ImGui::BeginChild("##content", ImVec2(0, vp->Size.y - 240));
  if (s.screen == Screen::Downloads) draw_downloads(s);
  ImGui::EndChild();

  ImGui::Separator();
  ImGui::TextDisabled("Cross: select   Circle: back   Options: menu");
  ImGui::End();

  if (s.screen == Screen::Options) draw_options(s);
  if (s.screen == Screen::UpdateDialog) draw_update_dialog(s);
  draw_toast(s);
}

}  // namespace

int run_app() {
  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_JOYSTICK) != 0) {
    return 1;
  }

  SDL_Window* window =
      SDL_CreateWindow("Pacman", 0, 0, kWidth, kHeight, SDL_WINDOW_FULLSCREEN);
  if (!window) {
    SDL_Quit();
    return 1;
  }

  SDL_Renderer* renderer = SDL_CreateRenderer(
      window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
  if (!renderer) renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  load_font(io);
  apply_style();
  ImGui_ImplSDL2_InitForSDLRenderer(window, renderer);
  soft_renderer_init(renderer);
  soft_renderer_create_font_texture();

  AppState state;
  state.config = config_load(config_path());

  bool running = true;
  while (running) {
    InputState in = poll_input();
    if (in.quit) running = false;

    ImGui_ImplSDL2_NewFrame();
    soft_renderer_new_frame();
    ImGui::NewFrame();

    handle_input(state, in);
    draw(state);

    ImGui::Render();
    soft_renderer_render_draw_data(ImGui::GetDrawData());
    SDL_RenderPresent(renderer);

    if (state.quitRequested) running = false;
  }

  soft_renderer_shutdown();
  ImGui_ImplSDL2_Shutdown();
  ImGui::DestroyContext();
  SDL_DestroyRenderer(renderer);
  SDL_DestroyWindow(window);
  SDL_Quit();
  return 0;
}
