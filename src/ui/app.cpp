#include "ui/app.hpp"

#include <SDL.h>

#include <imgui.h>
#include <imgui_impl_sdl2.h>

#include <atomic>
#include <cctype>
#include <cstdlib>
#include <exception>
#include <new>
#include <mutex>
#include <cstdarg>
#include <cstdio>
#include <signal.h>
#include <sys/stat.h>
#include <thread>
#include <time.h>
#include <unistd.h>
#include <vector>

#include "app_info.h"
#include "core/backtrace.hpp"
#include "core/config.hpp"
#include "core/http.hpp"
#include "core/speed_meter.hpp"
#include "core/log.hpp"
#include "core/web_form.hpp"
#include "platform/ps4/ps4_server.hpp"
#include "platform/ps4/ps4_worker.hpp"
#include "platform/ps4/ps4_worker_ctl.hpp"
#include "ui/flow.hpp"
#include "ui/input.hpp"
#include "ui/qr.hpp"
#include "ui/soft_renderer.hpp"
#include "ui/theme.hpp"

#include <orbis/SystemService.h>

#ifndef PACMAN_BUILD_ID
#define PACMAN_BUILD_ID "dev"
#endif

void heap_check_all();

namespace {

void terminate_handler() {
  if (std::exception_ptr current = std::current_exception()) {
    try {
      std::rethrow_exception(current);
    } catch (const std::exception& e) {
      app_log("TERMINATE: uncaught exception: %s", e.what());
    } catch (...) {
      app_log("TERMINATE: uncaught non-std exception");
    }
  } else {
    app_log("TERMINATE: no active exception (joinable thread destroyed or noexcept violation)");
  }
  abort();
}

void crash_handler(int sig) {
  // Best effort in a signal handler; addresses are resolved offline.
  app_log("CRASH signal=%d", sig);
  log_backtrace("crash site:");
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
constexpr float kMargin = 40.0f;

ImFont* g_font_small = nullptr;
ImFont* g_font_body = nullptr;
ImFont* g_font_title = nullptr;

struct ToastEntry {
  std::string text;
  uint32_t until;
};
std::vector<ToastEntry> g_toasts;

// The web server thread never touches AppState: it posts commands here and
// the UI thread applies them (avoids racing on our strings).
enum class WebCommandKind { SetKey, SubmitLinks, SetPassword };
struct WebCommand {
  WebCommandKind kind;
  std::string value;
  std::string password;
  int job_id = 0;
};
std::mutex g_web_mutex;
std::vector<WebCommand> g_web_commands;
std::atomic<bool> g_key_set_snapshot{false};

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

void handle_input(AppState& s, const InputState& in) {
  switch (s.screen) {
    case Screen::Downloads: {
      const int count = s.queue ? static_cast<int>(s.queue->snapshot().size()) : 0;
      if (count > 0) {
        if (s.download_index >= count) s.download_index = count - 1;
        if (in.down) s.download_index = (s.download_index + 1) % count;
        if (in.up) s.download_index = (s.download_index + count - 1) % count;
        if (in.confirm) {
          const std::vector<DownloadJob> jobs = s.queue->snapshot();
          const DownloadJob& job = jobs[s.download_index];
          if (job.state == JobState::Failed) {
            const int id = job.id;
            s.queue->update(id, [](DownloadJob& j) {
              j.state = JobState::Queued;
              j.error.clear();
              j.note.clear();
              j.done_bytes = 0;
              j.speed_bps = 0;
            });
            s.toast = "Retrying " + job.display_name;
          } else if (job.state == JobState::Done && is_package_filename(job.save_path)) {
            if (!s.worker_running) {
              s.toast = "Start the worker first (Options)";
            } else if (s.pending_command >= 0) {
              s.toast = "Waiting for the worker to answer";
            } else {
              const int number =
                  send_worker_command({WorkerCommand::Kind::Install, job.save_path});
              if (number > 0) {
                s.pending_command = number;
                s.pending_since = SDL_GetTicks();
                s.toast = "Install requested";
                const int id = job.id;
                s.queue->update(id, [](DownloadJob& j) { j.note = "install requested"; });
              } else {
                s.toast = "Could not reach the worker";
              }
            }
          }
        }
      }
      if (in.menu) {
        s.screen = Screen::Options;
        s.optionsIndex = 0;
      }
      break;
    }
    case Screen::Options: {
      if (in.down) s.optionsIndex = (s.optionsIndex + 1) % kOptionsCount;
      if (in.up) s.optionsIndex = (s.optionsIndex + kOptionsCount - 1) % kOptionsCount;
      if (in.back) {
        s.screen = Screen::Downloads;
        break;
      }
      if (in.confirm) {
        const FlowAction action = options_activate(s);
        if (action == FlowAction::StartWorker) {
          std::string error;
          if (send_worker_payload(find_asset("assets/pacman-worker.elf"), error)) {
            s.toast = "Worker sent - enabling PayLoader first if it fails";
          } else {
            s.toast = error;
          }
        }
      }
      break;
    }
  }
}

void draw_header() {
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 min(vp->Pos.x + kMargin, vp->Pos.y + kMargin);
  const ImVec2 max(vp->Pos.x + vp->Size.x - kMargin, vp->Pos.y + 140);
  theme::panel(dl, min, max);

  theme::pacman_sprite(dl, ImVec2(min.x + 28, (min.y + max.y) / 2 - 22), 3.0f,
                       theme::kAccent);
  text_at(ImVec2(min.x + 90, min.y + 22), "PACMAN", theme::kAccent, g_font_title);

  char version[32];
  std::snprintf(version, sizeof(version), "v%s", app::kVersion);
  const float w = text_width(g_font_small, version);
  text_at(ImVec2(max.x - 30 - w, min.y + 40), version, theme::kDim, g_font_small);
}

void draw_footer() {
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 min(vp->Pos.x + kMargin, vp->Pos.y + vp->Size.y - 140);
  const ImVec2 max(vp->Pos.x + vp->Size.x - kMargin, vp->Pos.y + vp->Size.y - kMargin);
  theme::panel(dl, min, max);

  const char* hint = "OPTIONS: MENU";
  const float w = text_width(g_font_small, hint);
  text_at(ImVec2(min.x + (max.x - min.x - w) / 2, (min.y + max.y - 14) / 2), hint,
          theme::kDim, g_font_small);
}

void draw_qr_panel(AppState& s) {
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 min(vp->Pos.x + vp->Size.x - 460, vp->Pos.y + 170);
  const ImVec2 max(vp->Pos.x + vp->Size.x - kMargin, vp->Pos.y + vp->Size.y - 170);
  theme::panel(dl, min, max);

  const float cx = (min.x + max.x) / 2;
  if (s.web_url.empty()) {
    text_at(ImVec2(min.x + 30, min.y + 60), "NO NETWORK", theme::kText, g_font_body);
    return;
  }

  // The QR's quiet zone extends ~4 modules past the symbol on each side, so
  // the text below starts after it.
  const float qr_size = 280.0f;
  const float qr_top = min.y + 60;
  draw_qr(dl, s.web_url, ImVec2(cx - qr_size / 2, qr_top), qr_size, theme::kShadow,
          theme::kBorder);
  // 4-module quiet zone: module size is qr_size / 33 for a version-4 code.
  const float text_top = qr_top + qr_size + qr_size / 33.0f * 4.0f + 24.0f;

  const float url_w = text_width(g_font_small, s.web_url.c_str());
  text_at(ImVec2(cx - url_w / 2, text_top), s.web_url.c_str(), theme::kAccent,
          g_font_small);

  const std::string code_line = "CODE " + s.web_code;
  const float code_w = text_width(g_font_title, code_line.c_str());
  text_at(ImVec2(cx - code_w / 2, text_top + 40), code_line.c_str(), theme::kText,
          g_font_title);

  const char* hint = "SCAN OR OPEN THE LINK";
  const float hint_w = text_width(g_font_small, hint);
  text_at(ImVec2(cx - hint_w / 2, text_top + 90), hint, theme::kDim, g_font_small);
}

void draw_downloads(AppState& s) {
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 min(vp->Pos.x + kMargin, vp->Pos.y + 170);
  const ImVec2 max(vp->Pos.x + vp->Size.x - 480, vp->Pos.y + vp->Size.y - 170);
  theme::panel(dl, min, max);

  draw_qr_panel(s);

  const std::vector<DownloadJob> jobs = s.queue ? s.queue->snapshot() : std::vector<DownloadJob>{};
  const float cx = (min.x + max.x) / 2;

  text_at(ImVec2(min.x + 30, min.y + 18), s.worker_running ? "WORKER: RUNNING" : "WORKER: STOPPED",
          s.worker_running ? IM_COL32(125, 216, 125, 255) : theme::kDim, g_font_small);
  {
    char count_text[32];
    std::snprintf(count_text, sizeof(count_text), "%u ITEM%s", static_cast<unsigned>(jobs.size()),
                  jobs.size() == 1 ? "" : "S");
    const float count_w = text_width(g_font_small, count_text);
    text_at(ImVec2(max.x - 30 - count_w, min.y + 18), count_text, theme::kDim, g_font_small);
  }

  if (jobs.empty()) {
    theme::ghost_sprite(dl, ImVec2(cx - 45, min.y + 80), 6.0f, theme::kGhostPink);
    centered_text(min.y + 260, "NO DOWNLOADS YET", theme::kText, g_font_title);
    centered_text(min.y + 320, "PASTE LINKS ON THE WEB PAGE", theme::kDim, g_font_body);
    return;
  }

  float y = min.y + 70;
  int shown = 0;
  for (const DownloadJob& job : jobs) {
    if (shown >= 6) break;
    const bool selected = shown++ == s.download_index;
    if (selected) {
      // Unmistakable selection: a band behind the row plus the cursor.
      dl->AddRectFilled(ImVec2(min.x + 14, y - 6), ImVec2(max.x - 14, y + 90),
                        IM_COL32(255, 210, 63, 26));
      dl->AddRectFilled(ImVec2(min.x + 14, y - 6), ImVec2(min.x + 18, y + 90),
                        theme::kAccent);
      theme::cursor(dl, ImVec2(min.x + 26, y + 2), 18.0f, theme::kAccent);
    }
    text_at(ImVec2(min.x + 60, y), job.display_name.c_str(),
            selected ? theme::kAccent : theme::kText, g_font_body);

    if (selected) {
      const char* hint = nullptr;
      ImU32 hint_color = theme::kAccent;
      if (s.pending_command >= 0) {
        hint = "WAITING FOR WORKER";
        hint_color = theme::kDim;
      } else if (job.state == JobState::Done && is_package_filename(job.save_path)) {
        hint = s.worker_running ? "X INSTALL" : "START WORKER TO INSTALL";
      } else if (job.state == JobState::Failed) {
        hint = "X RETRY";
      } else if (job.state == JobState::PasswordRequired) {
        hint = "SET PASSWORD ON WEB PAGE";
        hint_color = theme::kDim;
      } else if (job.state == JobState::Downloading || job.state == JobState::Resolving) {
        hint = "IN PROGRESS";
        hint_color = theme::kDim;
      } else {
        hint = "WAITING";
        hint_color = theme::kDim;
      }
      const float hint_w = text_width(g_font_small, hint);
      text_at(ImVec2(max.x - 30 - hint_w, y + 2), hint, hint_color, g_font_small);
    }

    const ImVec2 bar_min(min.x + 60, y + 34);
    const ImVec2 bar_max(max.x - 60, y + 52);
    dl->AddRect(bar_min, bar_max, theme::kDim, 0.0f, 0, 2.0f);
    if (job.total_bytes > 0 && job.done_bytes > 0) {
      const float fraction = std::min(
          1.0f, static_cast<float>(job.done_bytes) / static_cast<float>(job.total_bytes));
      dl->AddRectFilled(bar_min,
                        ImVec2(bar_min.x + (bar_max.x - bar_min.x) * fraction, bar_max.y),
                        theme::kAccent);
    }

    const ImU32 state_color =
        job.state == JobState::Failed   ? IM_COL32(255, 107, 107, 255)
        : job.state == JobState::Done   ? IM_COL32(125, 216, 125, 255)
        : job.state == JobState::PasswordRequired ? theme::kAccent
                                                  : theme::kDim;
    char size_text[64];
    if (job.total_bytes > 0) {
      std::snprintf(size_text, sizeof(size_text), "%lu.%lu / %lu.%lu MB",
                    job.done_bytes / (1024 * 1024), (job.done_bytes / (1024 * 100)) % 10,
                    job.total_bytes / (1024 * 1024), (job.total_bytes / (1024 * 100)) % 10);
    } else {
      std::snprintf(size_text, sizeof(size_text), "%lu.%lu MB",
                    job.done_bytes / (1024 * 1024), (job.done_bytes / (1024 * 100)) % 10);
    }
    std::string meta = job_state_name(job.state);
    meta += "   ";
    meta += size_text;
    const std::string speed = format_speed(job.speed_bps);
    if (!speed.empty()) meta += "   " + speed;
    text_at(ImVec2(min.x + 60, y + 58), meta.c_str(), state_color, g_font_small);

    if (!job.error.empty()) {
      text_at(ImVec2(min.x + 60, y + 76), job.error.c_str(),
              job.state == JobState::Failed ? IM_COL32(255, 107, 107, 255) : theme::kDim,
              g_font_small);
    }
    y += 100;
  }
}

void draw_options(AppState& s) {
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x / 2, vp->Pos.y + vp->Size.y / 2),
                         ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(700, 320));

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
      if (selected) theme::cursor(dl, ImVec2(wp.x + 90, y), 18.0f, theme::kAccent);
      text_at(ImVec2(wp.x + 130, y - 4), kOptions[i], selected ? theme::kAccent : theme::kText,
              g_font_body);
    }

    const char* hint = "X SELECT    O BACK";
    const float hint_w = text_width(g_font_small, hint);
    text_at(ImVec2(wp.x + (ws.x - hint_w) / 2, wp.y + ws.y - 60), hint, theme::kDim,
            g_font_small);
  }
  ImGui::End();
}

void draw_toasts() {
  if (g_toasts.empty()) return;
  ImGuiViewport* vp = ImGui::GetMainViewport();
  const float base_y = vp->Pos.y + vp->Size.y - 140;
  int index = 0;
  for (const ToastEntry& t : g_toasts) {
    const float y = base_y - 80.0f * (index + 1);
    const std::string shown = upper(t.text);
    const float w = text_width(g_font_body, shown.c_str()) + 64;
    const float h = 64;
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + kMargin + 6, y));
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
    ++index;
  }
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
  draw_toasts();
}

}  // namespace

int run_app() {
  app_log_reset();
  install_crash_handlers();
  std::set_terminate(terminate_handler);
  app_log("run_app: enter v%s build=%s", app::kVersion, PACMAN_BUILD_ID);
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
  app_log("config loaded, key=%d", state.config.torboxApiKey.empty() ? 0 : 1);
  const std::string ca_bundle = find_asset("assets/cacert.pem");
  const HttpRequestFn request = make_platform_request(ca_bundle, state.config.insecureTls);
  const HttpDownloadFn download = make_platform_download(ca_bundle, state.config.insecureTls);

  DownloadQueue queue("/data/pkg", std::string(app::kDataDir) + "/downloads",
                      std::string(app::kDataDir) + "/queue.json");
  queue.prepare_directories();
  queue.load();
  state.queue = &queue;
  g_key_set_snapshot = !state.config.torboxApiKey.empty();

  // On the console SDL_GetTicks() and &state repeat across launches (no
  // ASLR, similar boot timing), which made the token predictable.
  timespec now_ts{};
  clock_gettime(CLOCK_REALTIME, &now_ts);
  uint32_t seed = static_cast<uint32_t>(now_ts.tv_sec) * 2654435761u ^
                  static_cast<uint32_t>(now_ts.tv_nsec) ^
                  (static_cast<uint32_t>(getpid()) << 16) ^
                  static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&state)) ^ SDL_GetTicks();
  char token[16];
  std::snprintf(token, sizeof(token), "%08x", static_cast<unsigned>(seed));
  state.web_token = token;
  char code[8];
  std::snprintf(code, sizeof(code), "%04u", static_cast<unsigned>(seed / 2654435761u % 10000));
  state.web_code = code;
  WebSetupHandlers handlers;
  handlers.set_key = [](const std::string& key) {
    std::lock_guard<std::mutex> lock(g_web_mutex);
    g_web_commands.push_back({WebCommandKind::SetKey, key});
  };
  handlers.submit_links = [](const std::string& links, const std::string& password) {
    std::lock_guard<std::mutex> lock(g_web_mutex);
    g_web_commands.push_back({WebCommandKind::SubmitLinks, links, password, 0});
  };
  handlers.set_password = [](int job_id, const std::string& password) {
    std::lock_guard<std::mutex> lock(g_web_mutex);
    g_web_commands.push_back({WebCommandKind::SetPassword, "", password, job_id});
  };
  handlers.key_set = [] { return g_key_set_snapshot.load(); };
  handlers.queue_rows_html = [&queue, &state] {
    std::string rows;
    for (const DownloadJob& job : queue.snapshot()) {
      std::string state_cell = html_escape(job_state_name(job.state));
      if (!job.error.empty()) state_cell += " - " + html_escape(job.error);
      if (job.state == JobState::PasswordRequired) {
        state_cell += "<form method=\"post\" action=\"/" + state.web_token +
                      "/set-password\"><input type=\"hidden\" name=\"id\" value=\"" +
                      std::to_string(job.id) +
                      "\"><input name=\"password\" placeholder=\"password\">"
                      "<button type=\"submit\">RETRY</button></form>";
      }
      rows += "<tr><td>" + html_escape(job.display_name) + "</td><td class=\"state\">" +
              state_cell + "</td><td>" + std::to_string(job.total_bytes) + "</td></tr>";
    }
    return rows;
  };

  std::string server_error;
  if (start_web_server(8080, state.web_token, state.web_code, handlers, server_error)) {
    state.web_port = web_server_port();
  } else {
    app_log("web: %s", server_error.c_str());
    state.toast = "Web setup unavailable: " + server_error;
  }
  {
    const std::string ip = local_ip_address();
    state.web_url = ip.empty() ? ""
                               : "http://" + ip + ":" + std::to_string(state.web_port) + "/";
  }
  start_worker(queue, request, download);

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
    try {
    const Uint32 frame_start = SDL_GetTicks();
    InputState in = poll_input();
    if (in.quit) running = false;

    {
      std::vector<WebCommand> commands;
      {
        std::lock_guard<std::mutex> lock(g_web_mutex);
        commands.swap(g_web_commands);
      }
      for (const WebCommand& command : commands) {
        if (command.kind == WebCommandKind::SetKey) {
          state.config.torboxApiKey = command.value;
          config_save(state.config, config_path());
          g_key_set_snapshot = true;
          state.toast = "TorBox key saved";
        } else if (command.kind == WebCommandKind::SetPassword) {
          queue.set_password(command.job_id, command.password);
          state.toast = "Password saved - retrying";
        } else {
          int count = 0;
          size_t pos = 0;
          while (pos < command.value.size()) {
            size_t eol = command.value.find('\n', pos);
            std::string line = command.value.substr(
                pos, eol == std::string::npos ? std::string::npos : eol - pos);
            const size_t b = line.find_first_not_of(" \t\r");
            const size_t e = line.find_last_not_of(" \t\r");
            line = b == std::string::npos ? "" : line.substr(b, e - b + 1);
            if (!line.empty()) {
              queue.submit(line, state.config.torboxApiKey, command.password);
              ++count;
            }
            if (eol == std::string::npos) break;
            pos = eol + 1;
          }
          state.toast = std::to_string(count) + " link(s) queued";
        }
        dirty = true;
      }
    }

    const bool any_input = in.up || in.down || in.left || in.right || in.confirm ||
                           in.back || in.menu;
    if (any_input) {
      app_log("input: up=%d down=%d left=%d right=%d confirm=%d back=%d menu=%d", in.up,
              in.down, in.left, in.right, in.confirm, in.back, in.menu);
      dirty = true;
    }

    // Worker liveness and install results, checked twice a second-ish.
    {
      static uint32_t last_worker_check = 0;
      static bool last_worker_state = false;
      if (SDL_GetTicks() - last_worker_check >= 1000) {
        last_worker_check = SDL_GetTicks();
        const bool alive = worker_alive();
        if (alive != last_worker_state) {
          last_worker_state = alive;
          state.worker_running = alive;
          dirty = true;
        }
        queue.save_if_dirty();
        std::string result;
        if (poll_worker_result(result)) {
          state.toast = result;
          state.pending_command = -1;
          dirty = true;
        }
        if (state.pending_command >= 0 && SDL_GetTicks() - state.pending_since > 20000) {
          state.pending_command = -1;
          state.toast = "The worker did not answer - restart it";
          dirty = true;
        }
      }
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
      handle_input(state, in);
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

    // Live queue progress: redraw at ~4 fps while any job is active so the
    // bars, speed and ETA actually move (plus one final redraw on settle).
    {
      static uint32_t last_queue_redraw = 0;
      static bool had_active = false;
      bool active = false;
      if (state.queue) {
        for (const DownloadJob& job : state.queue->snapshot()) {
          if (job.state == JobState::Queued || job.state == JobState::Resolving ||
              job.state == JobState::Downloading) {
            active = true;
            break;
          }
        }
      }
      if ((active || had_active) && SDL_GetTicks() - last_queue_redraw >= 250) {
        last_queue_redraw = SDL_GetTicks();
        dirty = true;
      }
      // Don't let the console enter rest mode in the middle of a transfer.
      static uint32_t last_keep_awake = 0;
      if (active && SDL_GetTicks() - last_keep_awake >= 10000) {
        last_keep_awake = SDL_GetTicks();
        sceSystemServicePowerTick();
      }
      had_active = active;
    }

    ++heartbeat_frames;
    if (SDL_GetTicks() - heartbeat_last >= 1000) {
      app_log("alive: %u ms, %d frames, screen=%d", SDL_GetTicks() - heartbeat_last,
              heartbeat_frames, static_cast<int>(state.screen));
      heartbeat_last = SDL_GetTicks();
      heartbeat_frames = 0;
    }

    } catch (const std::exception& e) {
      app_log("EXCEPTION in main loop: %s", e.what());
      throw;
    } catch (...) {
      app_log("EXCEPTION in main loop: unknown");
      throw;
    }
  }

  app_log("loop exited");

  app_log("stopping services");
  stop_worker();
  stop_web_server();
  app_log("services stopped");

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
