#include "ui/app.hpp"

#include <SDL.h>

#include <imgui.h>
#include <imgui_impl_sdl2.h>

#include <atomic>
#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <signal.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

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
constexpr float kMargin = 40.0f;

const char* kOptions[kOptionsCount] = {
    "CHECK FOR UPDATES",
    "SKIP CHECK ON STARTUP",
    "ABOUT",
};

ImFont* g_font_small = nullptr;
ImFont* g_font_body = nullptr;
ImFont* g_font_title = nullptr;

struct ToastEntry {
  std::string text;
  uint32_t until;
};
std::vector<ToastEntry> g_toasts;

std::string upper(std::string s) {
  for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return s;
}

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

// Update operation (download + install) runs on its own worker thread.
enum class OpState { Idle, Running, Succeeded, Failed };
std::thread g_op_thread;
std::atomic<int> g_op_state{static_cast<int>(OpState::Idle)};
std::atomic<int> g_op_phase{0};  // 0 download, 1 install
std::atomic<unsigned long> g_op_bytes{0};
std::string g_op_message;  // written before the state flips to a final value
std::string g_op_path;

void start_update_op(const HttpDownloadFn& download, const InstallPkgFn& install,
                     const std::string& url, const std::string& dest_path) {
  if (g_op_thread.joinable()) return;
  g_op_state = static_cast<int>(OpState::Running);
  g_op_phase = 0;
  g_op_bytes = 0;
  g_op_path = dest_path;
  app_log("update op: starting download of %s", url.c_str());
  g_op_thread = std::thread([download, install, url, dest_path]() {
    app_log("update op: thread running");
    HttpDownloadResult dl = download(url, dest_path, [](unsigned long done, unsigned long) {
      g_op_bytes = done;
    });
    app_log("update op: download ok=%d err=%s", dl.ok ? 1 : 0, dl.error.c_str());
    if (!dl.ok) {
      g_op_message = "Download failed: " + dl.error;
      g_op_state = static_cast<int>(OpState::Failed);
      return;
    }
    g_op_phase = 1;
    BgftResult inst = install(dest_path);
    app_log("update op: install ok=%d code=0x%08X msg=%s", inst.ok ? 1 : 0,
            static_cast<unsigned>(inst.code), inst.message.c_str());
    g_op_message = inst.ok ? "Install started - closing" : "Install failed: " + inst.message;
    g_op_state = static_cast<int>(inst.ok ? OpState::Succeeded : OpState::Failed);
  });
}

void load_fonts(ImGuiIO& io) {
  const std::string path = find_asset("assets/fonts/pixel.ttf");
  app_log("font path: %s", path.c_str());
  g_font_title = io.Fonts->AddFontFromFileTTF(path.c_str(), 36.0f);
  g_font_body = io.Fonts->AddFontFromFileTTF(path.c_str(), 22.0f);
  g_font_small = io.Fonts->AddFontFromFileTTF(path.c_str(), 14.0f);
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

void handle_input(AppState& s, const InputState& in, const HttpGetFn& http,
                  const HttpDownloadFn& download, const InstallPkgFn& install) {
  if (!s.modal.empty()) {
    if (in.confirm || in.back) s.modal.clear();
    return;
  }
  if (!s.busy.empty()) return;

  switch (s.screen) {
    case Screen::Downloads:
      if (in.menu) {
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
          s.toast = "Checking for updates...";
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
        const std::string dest = std::string("/data/pkg/pacman-v") +
                                 version_to_string(s.update.latest) + ".pkg";
        mkdir("/data/pkg", 0777);
        s.busy = "DOWNLOADING UPDATE...";
        start_update_op(download, install, s.update.pkgUrl, dest);
      }
      break;
  }
}

void draw_header() {
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 min(vp->Pos.x + kMargin, vp->Pos.y + kMargin);
  const ImVec2 max(vp->Pos.x + vp->Size.x - kMargin, vp->Pos.y + 170);
  theme::panel(dl, min, max);

  theme::pacman_sprite(dl, ImVec2(min.x + 36, (min.y + max.y) / 2 - 30), 4.0f,
                       theme::kAccent);
  text_at(ImVec2(min.x + 112, min.y + 30), "PACMAN", theme::kAccent, g_font_title);

  char version[32];
  std::snprintf(version, sizeof(version), "v%s", app::kVersion);
  const float w = text_width(g_font_small, version);
  text_at(ImVec2(max.x - 30 - w, min.y + 46), version, theme::kDim, g_font_small);
}

void draw_footer() {
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 min(vp->Pos.x + kMargin, vp->Pos.y + vp->Size.y - 190);
  const ImVec2 max(vp->Pos.x + vp->Size.x - kMargin, vp->Pos.y + vp->Size.y - kMargin);
  theme::panel(dl, min, max);

  const char* hint = "X SELECT    O BACK    OPTIONS MENU";
  const float w = text_width(g_font_small, hint);
  text_at(ImVec2(min.x + (max.x - min.x - w) / 2, (min.y + max.y - 14) / 2), hint,
          theme::kDim, g_font_small);
}

void draw_downloads(AppState& s) {
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 min(vp->Pos.x + kMargin, vp->Pos.y + 200);
  const ImVec2 max(vp->Pos.x + vp->Size.x - kMargin, vp->Pos.y + vp->Size.y - 230);
  theme::panel(dl, min, max);

  const float cx = vp->Pos.x + vp->Size.x / 2.0f;
  theme::ghost_sprite(dl, ImVec2(cx - 60, min.y + 100), 8.0f, theme::kGhostPink);

  centered_text(min.y + 360, "NO DOWNLOADS YET", theme::kText, g_font_title);
  centered_text(min.y + 430, "PASTING PKG LINKS ARRIVES IN v0.2", theme::kDim, g_font_body);

  if (s.update.status == UpdateCheck::Status::Available) {
    char line[128];
    std::snprintf(line, sizeof(line), "UPDATE v%s AVAILABLE - OPTIONS > CHECK FOR UPDATES",
                  version_to_string(s.update.latest).c_str());
    centered_text(min.y + 500, line, theme::kAccent, g_font_body);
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
                       ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground)) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 wp = ImGui::GetWindowPos();
    const ImVec2 ws = ImGui::GetWindowSize();
    theme::panel(dl, wp, ImVec2(wp.x + ws.x, wp.y + ws.y));

    const float title_w = text_width(g_font_title, "OPTIONS");
    text_at(ImVec2(wp.x + (ws.x - title_w) / 2, wp.y + 50), "OPTIONS", theme::kAccent,
            g_font_title);

    for (int i = 0; i < kOptionsCount; ++i) {
      const bool selected = (i == s.optionsIndex);
      const float y = wp.y + 160 + i * 84;
      if (selected) {
        theme::cursor(dl, ImVec2(wp.x + 90, y), 18.0f, theme::kAccent);
      }
      text_at(ImVec2(wp.x + 130, y - 4), kOptions[i], selected ? theme::kAccent : theme::kText,
              g_font_body);
      if (i == 1) {
        const char* value = s.config.skipUpdateCheck ? "[ON]" : "[OFF]";
        text_at(ImVec2(wp.x + 130 + text_width(g_font_body, kOptions[i]) + 24, y - 4), value,
                theme::kAccent, g_font_body);
      }
    }

    const char* hint = "X SELECT    O BACK";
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
                       ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground)) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 wp = ImGui::GetWindowPos();
    const ImVec2 ws = ImGui::GetWindowSize();
    theme::panel(dl, wp, ImVec2(wp.x + ws.x, wp.y + ws.y));

    const float title_w = text_width(g_font_title, "UPDATE");
    text_at(ImVec2(wp.x + (ws.x - title_w) / 2, wp.y + 50), "UPDATE", theme::kAccent,
            g_font_title);

    if (s.installStarted) {
      const char* msg = "INSTALLING IN BACKGROUND...";
      const float w = text_width(g_font_body, msg);
      text_at(ImVec2(wp.x + (ws.x - w) / 2, wp.y + 200), msg, theme::kAccent, g_font_body);
    } else {
      char line[128];
      std::snprintf(line, sizeof(line), "NEW VERSION v%s AVAILABLE",
                    version_to_string(s.update.latest).c_str());
      float w = text_width(g_font_body, line);
      text_at(ImVec2(wp.x + (ws.x - w) / 2, wp.y + 150), line, theme::kText, g_font_body);

      std::snprintf(line, sizeof(line), "YOU HAVE v%s", app::kVersion);
      w = text_width(g_font_body, line);
      text_at(ImVec2(wp.x + (ws.x - w) / 2, wp.y + 200), line, theme::kDim, g_font_body);

      const char* labels[2] = {"UPDATE NOW", "LATER"};
      const float widths[2] = {text_width(g_font_body, labels[0]),
                               text_width(g_font_body, labels[1])};
      const float gap = 160.0f;
      const float total = widths[0] + widths[1] + gap;
      float x = wp.x + (ws.x - total) / 2;
      for (int i = 0; i < 2; ++i) {
        const bool selected = (i == s.dialogIndex);
        if (selected) theme::cursor(dl, ImVec2(x - 34, wp.y + 300), 18.0f, theme::kAccent);
        text_at(ImVec2(x, wp.y + 296), labels[i], selected ? theme::kAccent : theme::kText,
                g_font_body);
        x += widths[i] + gap;
      }

      const char* hint = "LEFT/RIGHT CHOOSE    X SELECT    O BACK";
      const float hint_w = text_width(g_font_small, hint);
      text_at(ImVec2(wp.x + (ws.x - hint_w) / 2, wp.y + ws.y - 60), hint, theme::kDim,
              g_font_small);
    }
  }
  ImGui::End();
}

void draw_toasts() {
  if (g_toasts.empty()) return;
  ImGuiViewport* vp = ImGui::GetMainViewport();
  float y = vp->Pos.y + 200;
  for (const ToastEntry& t : g_toasts) {
    const std::string shown = upper(t.text);
    const float w = text_width(g_font_body, shown.c_str()) + 64;
    const float h = 64;
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x - kMargin - w - 6, y));
    ImGui::SetNextWindowSize(ImVec2(w, h));
    if (ImGui::Begin("##toast", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoFocusOnAppearing |
                         ImGuiWindowFlags_NoBackground)) {
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const ImVec2 wp = ImGui::GetWindowPos();
      theme::panel(dl, wp, ImVec2(wp.x + w, wp.y + h));
      text_at(ImVec2(wp.x + 32, wp.y + (h - 22) / 2), shown.c_str(), theme::kAccent,
              g_font_body);
    }
    ImGui::End();
    y += h + 16;
  }
}

void draw_busy(AppState& s) {
  if (s.busy.empty()) return;
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x / 2, vp->Pos.y + vp->Size.y / 2),
                         ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(1100, 320));

  if (ImGui::Begin("##busy", nullptr,
                   ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                       ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                       ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground)) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 wp = ImGui::GetWindowPos();
    const ImVec2 ws = ImGui::GetWindowSize();
    theme::panel(dl, wp, ImVec2(wp.x + ws.x, wp.y + ws.y));

    const float title_w = text_width(g_font_title, "UPDATE");
    text_at(ImVec2(wp.x + (ws.x - title_w) / 2, wp.y + 46), "UPDATE", theme::kAccent,
            g_font_title);

    const std::string shown = upper(s.busy);
    ImGui::SetCursorScreenPos(ImVec2(wp.x + 70, wp.y + 170));
    ImGui::PushTextWrapPos(wp.x + ws.x - 70);
    ImGui::PushFont(g_font_body);
    ImGui::TextUnformatted(shown.c_str());
    ImGui::PopFont();
    ImGui::PopTextWrapPos();
  }
  ImGui::End();
}

void draw_modal(AppState& s) {
  if (s.modal.empty()) return;
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x / 2, vp->Pos.y + vp->Size.y / 2),
                         ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(1100, 360));

  if (ImGui::Begin("##modal", nullptr,
                   ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                       ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                       ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground)) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 wp = ImGui::GetWindowPos();
    const ImVec2 ws = ImGui::GetWindowSize();
    theme::panel(dl, wp, ImVec2(wp.x + ws.x, wp.y + ws.y));

    const float title_w = text_width(g_font_title, "! MESSAGE !");
    text_at(ImVec2(wp.x + (ws.x - title_w) / 2, wp.y + 46), "! MESSAGE !", theme::kAccent,
            g_font_title);

    const std::string shown = upper(s.modal);
    ImGui::SetCursorScreenPos(ImVec2(wp.x + 70, wp.y + 140));
    ImGui::PushTextWrapPos(wp.x + ws.x - 70);
    ImGui::PushFont(g_font_body);
    ImGui::TextUnformatted(shown.c_str());
    ImGui::PopFont();
    ImGui::PopTextWrapPos();

    const char* hint = "X OK";
    const float hint_w = text_width(g_font_small, hint);
    text_at(ImVec2(wp.x + (ws.x - hint_w) / 2, wp.y + ws.y - 60), hint, theme::kDim,
            g_font_small);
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
  dl->AddRectFilled(vp->Pos, ImVec2(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y),
                    theme::kBg);

  draw_header();
  if (s.screen == Screen::Downloads) draw_downloads(s);
  draw_footer();
  ImGui::End();

  if (s.screen == Screen::Options) draw_options(s);
  if (s.screen == Screen::UpdateDialog) draw_update_dialog(s);
  draw_toasts();
  draw_busy(s);
  draw_modal(s);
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
  const HttpDownloadFn download =
      make_platform_download(find_asset("assets/cacert.pem"), state.config.insecureTls);
  const InstallPkgFn install = make_platform_install_pkg();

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

    // Update operation progress and completion.
    if (g_op_state.load() == static_cast<int>(OpState::Running)) {
      static int last_phase = -1;
      static unsigned long last_bytes = 0;
      const int phase = g_op_phase.load();
      const unsigned long bytes = g_op_bytes.load();
      if (phase != last_phase || bytes != last_bytes) {
        last_phase = phase;
        last_bytes = bytes;
        char text[128];
        if (phase == 0) {
          std::snprintf(text, sizeof(text), "DOWNLOADING UPDATE... %.1f MB",
                        static_cast<double>(bytes) / (1024.0 * 1024.0));
        } else {
          std::snprintf(text, sizeof(text), "INSTALLING UPDATE...");
        }
        state.busy = text;
        dirty = true;
      }
    } else if (g_op_thread.joinable()) {
      g_op_thread.join();
      const int st = g_op_state.load();
      state.busy.clear();
      if (st == static_cast<int>(OpState::Succeeded)) {
        state.toast = g_op_message;
        state.installStarted = true;
      } else {
        state.modal = g_op_message + "\nThe package was saved to " + g_op_path +
                      " - you can install it from Debug Settings > Package Installer.";
      }
      g_op_state = static_cast<int>(OpState::Idle);
      dirty = true;
    }

    // New messages become floating toasts; each lives 3 seconds.
    if (!state.toast.empty()) {
      g_toasts.push_back({state.toast, SDL_GetTicks() + 3000});
      if (g_toasts.size() > 3) g_toasts.erase(g_toasts.begin());
      state.toast.clear();
      dirty = true;
    }
    for (auto it = g_toasts.begin(); it != g_toasts.end();) {
      if (SDL_GetTicks() > it->until) {
        it = g_toasts.erase(it);
        dirty = true;
      } else {
        ++it;
      }
    }

    if (dirty) {
      const Uint32 ui_start = SDL_GetTicks();
      ImGui_ImplSDL2_NewFrame();
      soft_renderer_new_frame();
      ImGui::NewFrame();

      const Screen screen_before = state.screen;
      handle_input(state, in, http, download, install);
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
