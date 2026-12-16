#include "ui/app.hpp"

#include <SDL.h>

#include <imgui.h>
#include <imgui_impl_sdl2.h>

#include <atomic>
#include <cstdarg>
#include <cctype>
#include <cstdio>
#include <signal.h>
#include <thread>
#include <unistd.h>

#include "app_info.h"
#include "core/bgft.hpp"
#include "core/config.hpp"
#include "core/http.hpp"
#include "core/log.hpp"
#include "core/update.hpp"
#include "ui/flow.hpp"
#include "ui/input.hpp"
#include "ui/soft_renderer.hpp"
#include "ui/theme.hpp"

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
constexpr int kOptionsCount = 3;

const char* kOptions[kOptionsCount] = {
    "CHECK FOR UPDATES",
    "SKIP CHECK ON STARTUP",
    "ABOUT",
};

ImFont* g_font_small = nullptr;
ImFont* g_font_body = nullptr;
ImFont* g_font_title = nullptr;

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

void load_fonts(ImGuiIO& io) {
  const std::string path = find_asset("assets/fonts/pixel.ttf");
  app_log("font path: %s", path.c_str());
  g_font_title = io.Fonts->AddFontFromFileTTF(path.c_str(), 40.0f);
  g_font_body = io.Fonts->AddFontFromFileTTF(path.c_str(), 24.0f);
  g_font_small = io.Fonts->AddFontFromFileTTF(path.c_str(), 16.0f);
  if (!g_font_body) {
    app_log("font load failed, using default");
    g_font_body = io.Fonts->AddFontDefault();
    g_font_title = g_font_body;
    g_font_small = g_font_body;
  }
  if (!g_font_title) g_font_title = g_font_body;
  if (!g_font_small) g_font_small = g_font_body;
}

void apply_style() {
  ImGui::StyleColorsDark();
  ImGuiStyle& style = ImGui::GetStyle();
  style.WindowRounding = 0.0f;
  style.FrameRounding = 0.0f;
  style.WindowPadding = ImVec2(0, 0);
  style.ItemSpacing = ImVec2(8, 8);
  style.Colors[ImGuiCol_WindowBg] = ImVec4(0, 0, 0, 1);
  style.Colors[ImGuiCol_Text] = ImVec4(1, 1, 1, 1);
}

float text_width(ImFont* font, const char* text) {
  ImGui::PushFont(font);
  const float w = ImGui::CalcTextSize(text).x;
  ImGui::PopFont();
  return w;
}

void text_at(ImVec2 pos, const char* text, ImU32 color, ImFont* font) {
  ImGui::SetCursorScreenPos(pos);
  ImGui::PushFont(font);
  ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(color), "%s", text);
  ImGui::PopFont();
}

void centered_text(float y, const char* text, ImU32 color, ImFont* font) {
  ImGuiViewport* vp = ImGui::GetMainViewport();
  const float x = vp->Pos.x + (vp->Size.x - text_width(font, text)) / 2.0f;
  text_at(ImVec2(x, y), text, color, font);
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
          s.toast = "CHECKING FOR UPDATES...";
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
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  theme::pacman(dl, ImVec2(vp->Pos.x + 100, vp->Pos.y + 102), 26.0f, 0.5f);
  text_at(ImVec2(vp->Pos.x + 150, vp->Pos.y + 70), "PACMAN", theme::kYellow, g_font_title);

  char version[32];
  std::snprintf(version, sizeof(version), "v%s", app::kVersion);
  const float w = text_width(g_font_small, version);
  text_at(ImVec2(vp->Pos.x + vp->Size.x - 70 - w, vp->Pos.y + 88), version, theme::kDim,
          g_font_small);
}

void draw_downloads(AppState& s) {
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float cx = vp->Pos.x + vp->Size.x / 2.0f;

  theme::ghost(dl, ImVec2(cx, vp->Pos.y + 300), 140.0f, theme::kGhostPink);

  centered_text(vp->Pos.y + 560, "NO DOWNLOADS YET", theme::kWhite, g_font_title);
  centered_text(vp->Pos.y + 640, "PASTING PKG LINKS ARRIVES IN v0.2", theme::kDim, g_font_body);

  if (s.update.status == UpdateCheck::Status::Available) {
    char line[128];
    std::snprintf(line, sizeof(line), "UPDATE v%s AVAILABLE - OPTIONS > CHECK FOR UPDATES",
                  version_to_string(s.update.latest).c_str());
    centered_text(vp->Pos.y + 720, line, theme::kYellow, g_font_body);
  }
}

void draw_options(AppState& s) {
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x / 2, vp->Pos.y + vp->Size.y / 2),
                         ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(940, 480));

  if (ImGui::Begin("##options", nullptr,
                   ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                       ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                       ImGuiWindowFlags_NoSavedSettings)) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 wp = ImGui::GetWindowPos();
    const ImVec2 ws = ImGui::GetWindowSize();
    theme::maze_frame(dl, wp, ImVec2(wp.x + ws.x, wp.y + ws.y));

    const float title_w = text_width(g_font_title, "OPTIONS");
    text_at(ImVec2(wp.x + (ws.x - title_w) / 2, wp.y + 46), "OPTIONS", theme::kYellow,
            g_font_title);

    for (int i = 0; i < kOptionsCount; ++i) {
      const bool selected = (i == s.optionsIndex);
      const float y = wp.y + 160 + i * 84;
      if (selected) {
        theme::pacman(dl, ImVec2(wp.x + 90, y + 14), 13.0f, 0.6f);
      }
      text_at(ImVec2(wp.x + 130, y), kOptions[i], selected ? theme::kYellow : theme::kWhite,
              g_font_body);
      if (i == 1) {
        const char* value = s.config.skipUpdateCheck ? "[ON]" : "[OFF]";
        text_at(ImVec2(wp.x + 130 + text_width(g_font_body, kOptions[i]) + 24, y), value,
                theme::kYellow, g_font_body);
      }
    }

    const char* hint = "X SELECT   O BACK";
    const float hint_w = text_width(g_font_small, hint);
    text_at(ImVec2(wp.x + (ws.x - hint_w) / 2, wp.y + ws.y - 60), hint, theme::kDim,
            g_font_small);
  }
  ImGui::End();
}

void draw_update_dialog(AppState& s) {
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x / 2, vp->Pos.y + vp->Size.y / 2),
                         ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(1060, 440));

  if (ImGui::Begin("##update", nullptr,
                   ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                       ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                       ImGuiWindowFlags_NoSavedSettings)) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 wp = ImGui::GetWindowPos();
    const ImVec2 ws = ImGui::GetWindowSize();
    theme::maze_frame(dl, wp, ImVec2(wp.x + ws.x, wp.y + ws.y));

    const float title_w = text_width(g_font_title, "UPDATE");
    text_at(ImVec2(wp.x + (ws.x - title_w) / 2, wp.y + 46), "UPDATE", theme::kYellow,
            g_font_title);

    if (s.installStarted) {
      const char* msg = "INSTALLING IN BACKGROUND...";
      const float w = text_width(g_font_body, msg);
      text_at(ImVec2(wp.x + (ws.x - w) / 2, wp.y + 200), msg, theme::kYellow, g_font_body);
    } else {
      char line[128];
      std::snprintf(line, sizeof(line), "NEW VERSION v%s AVAILABLE",
                    version_to_string(s.update.latest).c_str());
      float w = text_width(g_font_body, line);
      text_at(ImVec2(wp.x + (ws.x - w) / 2, wp.y + 150), line, theme::kWhite, g_font_body);

      std::snprintf(line, sizeof(line), "YOU HAVE v%s", app::kVersion);
      w = text_width(g_font_body, line);
      text_at(ImVec2(wp.x + (ws.x - w) / 2, wp.y + 200), line, theme::kDim, g_font_body);

      const char* labels[2] = {"UPDATE NOW", "LATER"};
      float widths[2] = {text_width(g_font_body, labels[0]), text_width(g_font_body, labels[1])};
      const float gap = 160.0f;
      const float total = widths[0] + widths[1] + gap;
      float x = wp.x + (ws.x - total) / 2;
      for (int i = 0; i < 2; ++i) {
        const bool selected = (i == s.dialogIndex);
        if (selected) theme::pacman(dl, ImVec2(x - 34, wp.y + 300 + 14), 13.0f, 0.6f);
        text_at(ImVec2(x, wp.y + 300), labels[i], selected ? theme::kYellow : theme::kWhite,
                g_font_body);
        x += widths[i] + gap;
      }

      const char* hint = "LEFT/RIGHT CHOOSE   X SELECT   O BACK";
      const float hint_w = text_width(g_font_small, hint);
      text_at(ImVec2(wp.x + (ws.x - hint_w) / 2, wp.y + ws.y - 60), hint, theme::kDim,
              g_font_small);
    }
  }
  ImGui::End();
}

void draw_toast(AppState& s) {
  if (s.toast.empty() || s.installStarted) return;
  std::string upper = s.toast;
  for (char& c : upper) c = static_cast<char>(toupper(static_cast<unsigned char>(c)));
  const std::string& shown = upper;
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + 60, vp->Pos.y + vp->Size.y - 170));
  if (ImGui::Begin("##toast", nullptr,
                   ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                       ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                       ImGuiWindowFlags_NoBackground)) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 wp = ImGui::GetWindowPos();
    const float w = text_width(g_font_body, shown.c_str()) + 60;
    const float h = 70;
    dl->AddRectFilled(wp, ImVec2(wp.x + w, wp.y + h), theme::kBlack);
    dl->AddRect(wp, ImVec2(wp.x + w, wp.y + h), theme::kYellow, 0, 0, 2.0f);
    text_at(ImVec2(wp.x + 30, wp.y + (h - 24) / 2), shown.c_str(), theme::kYellow, g_font_body);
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

  ImDrawList* dl = ImGui::GetWindowDrawList();
  theme::maze_frame(dl, ImVec2(vp->Pos.x + 30, vp->Pos.y + 30), ImVec2(vp->Pos.x + vp->Size.x - 30, vp->Pos.y + vp->Size.y - 30));

  draw_header();
  if (s.screen == Screen::Downloads) draw_downloads(s);

  const char* hint = "X SELECT    O BACK    OPTIONS MENU";
  const float hint_w = text_width(g_font_small, hint);
  text_at(ImVec2(vp->Pos.x + (vp->Size.x - hint_w) / 2, vp->Pos.y + vp->Size.y - 90), hint,
          theme::kDim, g_font_small);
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
  load_fonts(io);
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
  std::string last_toast;
  uint32_t toast_deadline = 0;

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
      state.toast = "CHECKING FOR UPDATES...";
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

    // Toasts live 3 seconds; detect changes to (re)arm the timer.
    if (state.toast != last_toast) {
      last_toast = state.toast;
      toast_deadline = SDL_GetTicks() + 3000;
      dirty = true;
    } else if (!state.toast.empty() && SDL_GetTicks() > toast_deadline) {
      state.toast.clear();
      last_toast.clear();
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
  // Terminate the PS4 process directly: returning from main crashes during
  // CRT teardown on the console.
  _exit(0);
}
