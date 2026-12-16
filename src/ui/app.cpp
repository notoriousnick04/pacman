#include "ui/app.hpp"

#include <SDL.h>

#include <imgui.h>
#include <imgui_impl_sdl2.h>

#include <atomic>
#include <cstdio>
#include <thread>

#include "app_info.h"
#include "core/bgft.hpp"
#include "core/config.hpp"
#include "core/http.hpp"
#include "core/update.hpp"
#include "ui/flow.hpp"
#include "ui/input.hpp"
#include "ui/soft_renderer.hpp"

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

std::string config_path() { return std::string(app::kDataDir) + "/config.json"; }

std::string find_asset(const char* rel) {
  const char* prefixes[] = {"app0:/", "/app0/", ""};
  for (const char* prefix : prefixes) {
    std::string path = std::string(prefix) + rel;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
      std::fclose(f);
      return path;
    }
  }
  return std::string("app0:/") + rel;
}

Version current_version() {
  Version v;
  parse_version(app::kVersion, v);
  return v;
}

// Update check runs on a worker thread so the UI never blocks on the network.
std::thread g_check_thread;
std::atomic<bool> g_check_done{false};
UpdateCheck g_check_result;

void start_check(const HttpGetFn& http, const std::string& repo) {
  if (g_check_thread.joinable()) return;
  g_check_done = false;
  g_check_thread = std::thread([http, repo]() {
    g_check_result = check_for_update(repo, current_version(), http);
    g_check_done = true;
  });
}

// Returns true (with the result) once a running check finished.
bool poll_check(UpdateCheck& out) {
  if (!g_check_thread.joinable() || !g_check_done) return false;
  g_check_thread.join();
  out = g_check_result;
  return true;
}

ImFont* load_font(ImGuiIO& io) {
  std::string path = find_asset("assets/fonts/ui.ttf");
  if (ImFont* font = io.Fonts->AddFontFromFileTTF(path.c_str(), 30.0f)) return font;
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

void handle_input(AppState& s, const InputState& in, const HttpGetFn& http) {
  switch (s.screen) {
    case Screen::Downloads:
      if (in.menu || in.confirm) {
        s.screen = Screen::Options;
        s.optionsIndex = 0;
      }
      break;
    case Screen::Options: {
      if (in.down) s.optionsIndex = (s.optionsIndex + 1) % kOptionsCount;
      if (in.up) s.optionsIndex = (s.optionsIndex + kOptionsCount - 1) % kOptionsCount;
      if (in.back) {
        s.screen = Screen::Downloads;
        break;
      }
      if (in.confirm) {
        const int index = s.optionsIndex;
        FlowAction action = options_activate(s);
        if (index == 1) config_save(s.config, config_path());
        if (action == FlowAction::CheckUpdates) {
          start_check(http, s.config.updateRepo);
        }
      }
      break;
    }
    case Screen::UpdateDialog:
      if (in.left || in.right) s.dialogIndex = 1 - s.dialogIndex;
      if (in.back) {
        s.screen = Screen::Options;
        break;
      }
      if (in.confirm) {
        if (s.dialogIndex == 1) {
          s.screen = Screen::Options;
          break;
        }
        BgftInstallFn install = make_platform_bgft();
        handle_install_result(s, install(s.update.pkgUrl, s.update.pkgSize));
      }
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
  ImGui::Dummy(ImVec2(0, 60));
  ImGui::TextDisabled("No downloads yet.");
  ImGui::TextDisabled("Pasting PKG links arrives in v0.2.");
  if (s.update.status == UpdateCheck::Status::Available) {
    ImGui::Dummy(ImVec2(0, 20));
    ImGui::TextColored(kYellow, "Update v%s available - Options > Check for updates",
                       version_to_string(s.update.latest).c_str());
  }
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
      const bool selected = (i == s.optionsIndex);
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
  ImGui::SetNextWindowSize(ImVec2(860, 0));
  if (ImGui::Begin("Update", nullptr,
                   ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                       ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
    ImGui::Text("New version v%s available (you have v%s).",
                version_to_string(s.update.latest).c_str(), app::kVersion);
    ImGui::Separator();
    if (s.installStarted) {
      ImGui::TextColored(kYellow, "%s", s.toast.c_str());
    } else {
      const char* labels[] = {"Update now", "Later"};
      for (int i = 0; i < 2; ++i) {
        const bool selected = (i == s.dialogIndex);
        if (selected) ImGui::PushStyleColor(ImGuiCol_Text, kYellow);
        ImGui::Text("%s%s", selected ? "> " : "  ", labels[i]);
        if (selected) ImGui::PopStyleColor();
        if (i == 0) ImGui::SameLine(0, 60);
      }
      ImGui::Separator();
      ImGui::TextDisabled("Left/Right: choose   Cross: select   Circle: back");
    }
  }
  ImGui::End();
}

void draw_toast(AppState& s) {
  if (s.toast.empty() || s.installStarted) return;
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
                   ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBringToFrontOnFocus |
                       ImGuiWindowFlags_NoBackground);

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

  SDL_Window* window = SDL_CreateWindow("Pacman", 0, 0, kWidth, kHeight, SDL_WINDOW_FULLSCREEN);
  if (!window) {
    SDL_Quit();
    return 1;
  }

  SDL_Renderer* renderer =
      SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
  if (!renderer) renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
  if (!renderer) {
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 1;
  }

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
  const HttpGetFn http =
      make_platform_http(find_asset("assets/cacert.pem"), state.config.insecureTls);

  bool startupCheckPending = !state.config.skipUpdateCheck;
  bool running = true;
  while (running) {
    InputState in = poll_input();
    if (in.quit) running = false;

    ImGui_ImplSDL2_NewFrame();
    soft_renderer_new_frame();
    ImGui::NewFrame();

    handle_input(state, in, http);
    draw(state);

    ImGui::Render();
    soft_renderer_render_draw_data(ImGui::GetDrawData());
    SDL_RenderPresent(renderer);

    if (startupCheckPending) {
      startupCheckPending = false;
      state.toast = "Checking for updates...";
      start_check(http, state.config.updateRepo);
    }

    UpdateCheck async_result;
    if (poll_check(async_result)) {
      if (state.userInitiatedCheck) {
        state.userInitiatedCheck = false;
        apply_update_check(state, async_result);
      } else {
        apply_startup_check(state, async_result);
      }
    }

    if (state.quitRequested) running = false;
    if (state.installStarted) {
      SDL_Delay(3000);
      running = false;
    }
  }

  if (g_check_thread.joinable()) g_check_thread.join();

  soft_renderer_shutdown();
  ImGui_ImplSDL2_Shutdown();
  ImGui::DestroyContext();
  SDL_DestroyRenderer(renderer);
  SDL_DestroyWindow(window);
  SDL_Quit();
  return 0;
}
