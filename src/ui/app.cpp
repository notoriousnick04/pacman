#include "ui/app.hpp"

#include <SDL.h>

#include <imgui.h>
#include <imgui_impl_sdl2.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <signal.h>
#include <thread>

#include "app_info.h"
#include "core/bgft.hpp"
#include "core/config.hpp"
#include "core/http.hpp"
#include "core/log.hpp"
#include "core/update.hpp"
#include "ui/flow.hpp"
#include "ui/input.hpp"
#include "ui/soft_renderer.hpp"

namespace {

void crash_handler(int sig) {
  app_log("CRASH signal=%d", sig);
  signal(sig, SIG_DFL);
  raise(sig);
}

void install_crash_handlers() {
  signal(SIGSEGV, crash_handler);
  signal(SIGABRT, crash_handler);
  signal(SIGBUS, crash_handler);
  signal(SIGILL, crash_handler);
  signal(SIGFPE, crash_handler);
}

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
  app_log("font path: %s", path.c_str());
  if (ImFont* font = io.Fonts->AddFontFromFileTTF(path.c_str(), 30.0f)) return font;
  app_log("font load failed, using default");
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
  install_crash_handlers();
  app_log("run_app: enter v%s", app::kVersion);
  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_JOYSTICK) != 0) {
    app_log("SDL_Init failed: %s", SDL_GetError());
    return 1;
  }
  app_log("SDL_Init ok");

  SDL_Window* window = SDL_CreateWindow("Pacman", 0, 0, kWidth, kHeight, SDL_WINDOW_FULLSCREEN);
  if (!window) {
    app_log("SDL_CreateWindow failed: %s", SDL_GetError());
    SDL_Quit();
    return 1;
  }
  app_log("window ok");

  SDL_Renderer* renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED);
  if (!renderer) renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
  if (!renderer) {
    app_log("SDL_CreateRenderer failed: %s", SDL_GetError());
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 1;
  }
  SDL_RendererInfo renderer_info{};
  SDL_GetRendererInfo(renderer, &renderer_info);
  app_log("renderer ok: %s flags=0x%x", renderer_info.name, renderer_info.flags);

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  app_log("imgui context ok");
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  load_font(io);
  apply_style();
  ImGui_ImplSDL2_InitForSDLRenderer(window, renderer);
  app_log("sdl2 backend ok");
  soft_renderer_init(renderer);
  soft_renderer_create_font_texture();
  app_log("soft renderer ok");

  AppState state;
  state.config = config_load(config_path());
  app_log("config loaded, repo=%s skip=%d", state.config.updateRepo.c_str(),
           state.config.skipUpdateCheck ? 1 : 0);
  const HttpGetFn http =
      make_platform_http(find_asset("assets/cacert.pem"), state.config.insecureTls);

  bool startupCheckPending = !state.config.skipUpdateCheck;
  bool running = true;
  bool dirty = true;  // render only when something changed
  uint32_t perf_last = SDL_GetTicks();
  uint32_t perf_accum = 0;
  uint32_t perf_ui = 0;
  uint32_t perf_present = 0;
  int perf_frames = 0;
  uint32_t heartbeat_last = SDL_GetTicks();
  int heartbeat_frames = 0;

  while (running) {
    const Uint32 frame_start = SDL_GetTicks();
    InputState in = poll_input();
    if (in.quit) running = false;

    const bool any_input = in.up || in.down || in.left || in.right || in.confirm ||
                           in.back || in.menu;
    if (any_input) {
      app_log("input: up=%d down=%d left=%d right=%d confirm=%d back=%d menu=%d", in.up,
              in.down, in.left, in.right, in.confirm, in.back, in.menu);
      dirty = true;
    }

    if (startupCheckPending) {
      startupCheckPending = false;
      state.toast = "Checking for updates...";
      start_check(http, state.config.updateRepo);
      dirty = true;
    }

    UpdateCheck async_result;
    if (poll_check(async_result)) {
      app_log("update check done: status=%d latest=%s err=%s",
              static_cast<int>(async_result.status),
              version_to_string(async_result.latest).c_str(), async_result.error.c_str());
      if (state.userInitiatedCheck) {
        state.userInitiatedCheck = false;
        apply_update_check(state, async_result);
      } else {
        apply_startup_check(state, async_result);
      }
      dirty = true;
    }

    if (dirty) {
      const Uint32 ui_start = SDL_GetTicks();
      ImGui_ImplSDL2_NewFrame();
      soft_renderer_new_frame();
      ImGui::NewFrame();

      const Screen screen_before = state.screen;
      handle_input(state, in, http);
      if (screen_before != state.screen) {
        app_log("screen: %d", static_cast<int>(state.screen));
      }
      draw(state);

      ImGui::Render();
      perf_ui += SDL_GetTicks() - ui_start;
      static bool logged_first_frame = false;
      if (!logged_first_frame) {
        app_log("first frame rendered");
        logged_first_frame = true;
      }
      soft_renderer_render_draw_data(ImGui::GetDrawData());
      const Uint32 present_start = SDL_GetTicks();
      SDL_RenderPresent(renderer);
      perf_present += SDL_GetTicks() - present_start;

      perf_accum += SDL_GetTicks() - frame_start;
      ++perf_frames;
      if (SDL_GetTicks() - perf_last >= 5000 && perf_frames > 0) {
        app_log("perf: %d frames in %u ms, avg %.1f ms/frame (ui %.1f, present %.1f)",
                perf_frames, static_cast<unsigned>(SDL_GetTicks() - perf_last),
                static_cast<double>(perf_accum) / perf_frames,
                static_cast<double>(perf_ui) / perf_frames,
                static_cast<double>(perf_present) / perf_frames);
        perf_last = SDL_GetTicks();
        perf_accum = 0;
        perf_ui = 0;
        perf_present = 0;
        perf_frames = 0;
      }
      dirty = false;
    } else {
      SDL_Delay(10);
    }

    ++heartbeat_frames;
    if (SDL_GetTicks() - heartbeat_last >= 1000) {
      app_log("alive: %u ms, %d frames, screen=%d", SDL_GetTicks() - heartbeat_last,
              heartbeat_frames, static_cast<int>(state.screen));
      heartbeat_last = SDL_GetTicks();
      heartbeat_frames = 0;
    }

    if (state.quitRequested) running = false;
    if (state.installStarted) {
      SDL_Delay(3000);
      running = false;
    }
  }

  app_log("loop exited");
  if (g_check_thread.joinable()) g_check_thread.join();

  app_log("shutdown: begin");
  soft_renderer_shutdown();
  app_log("shutdown: soft renderer done");
  ImGui_ImplSDL2_Shutdown();
  app_log("shutdown: sdl2 backend done");
  ImGui::DestroyContext();
  app_log("shutdown: imgui context done");
  SDL_DestroyRenderer(renderer);
  app_log("shutdown: renderer done");
  SDL_DestroyWindow(window);
  app_log("shutdown: window done");
  SDL_Quit();
  app_log("shutdown: sdl done");
  return 0;
}
