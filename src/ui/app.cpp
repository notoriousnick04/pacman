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
#include "core/config.hpp"
#include "core/http.hpp"
#include "core/speed_meter.hpp"
#include "core/log.hpp"
#include "core/update.hpp"
#include "core/web_form.hpp"
#include "platform/ps4/ps4_server.hpp"
#include "platform/ps4/ps4_worker.hpp"
#include "ui/flow.hpp"
#include "ui/input.hpp"
#include "ui/qr.hpp"
#include "ui/soft_renderer.hpp"
#include "ui/theme.hpp"

// Read by the operator new override in ps4_new.cpp when an allocation fails.
const char* g_alloc_phase = "startup";

namespace {

// Minimal unwind declarations: the SDK has no unwind.h but libc exports these.
struct _Unwind_Context;
using UnwindReasonCode = int;
using UnwindTraceFn = UnwindReasonCode (*)(_Unwind_Context*, void*);
extern "C" UnwindReasonCode _Unwind_Backtrace(UnwindTraceFn, void*);
extern "C" uintptr_t _Unwind_GetIP(_Unwind_Context*);

struct BacktraceState {
  uintptr_t addresses[16];
  int count;
};

UnwindReasonCode unwind_callback(_Unwind_Context* context, void* arg) {
  BacktraceState* state = static_cast<BacktraceState*>(arg);
  const uintptr_t ip = _Unwind_GetIP(context);
  if (ip && state->count < 16) state->addresses[state->count++] = ip;
  return 0;  // _URC_NO_REASON
}

// Overrides the libc assert so its message reaches our log (stderr is lost
// on the console).
extern "C" void __assert_fail(const char* expr, const char* file, int line,
                             const char* func) {
  app_log("ASSERT FAILED: %s at %s:%d (%s)", expr, file, line, func ? func : "?");
  abort();
}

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
  // Best effort in a signal handler; addresses are resolved offline against
  // the ELF (base is the address of crash_handler itself).
  BacktraceState state{};
  _Unwind_Backtrace(unwind_callback, &state);
  app_log("CRASH signal=%d base=%p", sig, reinterpret_cast<void*>(&crash_handler));
  for (int i = 0; i < state.count; ++i) {
    app_log("  bt[%d]=%p", i, reinterpret_cast<void*>(state.addresses[i]));
  }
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
enum class WebCommandKind { SetKey, SubmitLinks };
struct WebCommand {
  WebCommandKind kind;
  std::string value;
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
    try {
      g_check_result = check_for_update(repo, current_version(), http);
    } catch (const std::exception& e) {
      g_check_result.error = std::string("exception: ") + e.what();
    } catch (...) {
      g_check_result.error = "exception: unknown";
    }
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

// The PKG download runs on a worker thread; the install service is then
// driven from the main thread (AppInstUtil crashes when called from a worker).
enum class OpState { Idle, Running, Downloaded, Failed };
std::thread g_op_thread;
std::atomic<int> g_op_state{static_cast<int>(OpState::Idle)};
std::atomic<unsigned long> g_op_bytes{0};
std::string g_op_message;  // written before the state flips to a final value
std::string g_op_path;

void start_download(const HttpDownloadFn& download, const std::string& url,
                    const std::string& dest_path) {
  if (g_op_thread.joinable()) return;
  g_op_state = static_cast<int>(OpState::Running);
  g_op_bytes = 0;
  g_op_path = dest_path;
  app_log("update op: starting download of %s", url.c_str());
  g_op_thread = std::thread([download, url, dest_path]() {
    app_log("update op: thread running");
    HttpDownloadResult dl = download(url, dest_path, [](unsigned long done, unsigned long) {
      g_op_bytes = done;
    }, CancelFn{});
    app_log("update op: download ok=%d err=%s", dl.ok ? 1 : 0, dl.error.c_str());
    if (!dl.ok) {
      g_op_message = "Download failed: " + dl.error;
      g_op_state = static_cast<int>(OpState::Failed);
      return;
    }
    g_op_state = static_cast<int>(OpState::Downloaded);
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
                  const HttpDownloadFn& download) {
  if (!s.modal.empty()) {
    if (in.confirm || in.back) s.modal.clear();
    return;
  }
  if (!s.busy.empty()) return;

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
          if (job.state == JobState::Paused) {
            s.queue->resume(job.id);
          } else {
            s.queue->pause(job.id);
            s.toast = job.torbox_key.empty()
                          ? "Paused"
                          : "Paused - TorBox links expire after ~3 hours, resume before then";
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
        const int index = s.optionsIndex;
        FlowAction action = options_activate(s);
        if (index == 2) config_save(s.config, config_path());
        if (action == FlowAction::CheckUpdates) {
          s.toast = "Checking for updates...";
          start_check(http, s.config.updateRepo);
        } else if (action == FlowAction::OpenWebSetup) {
          s.screen = Screen::WebSetup;
          // Recompute: the network may have come up after launch.
          const std::string ip = local_ip_address();
          s.web_url = ip.empty() ? ""
                                 : "http://" + ip + ":" + std::to_string(s.web_port) + "/" +
                                       s.web_token + "/";
        }
      }
      break;
    }
    case Screen::WebSetup:
      if (in.back || in.confirm) s.screen = Screen::Options;
      break;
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
        s.busy = "DOWNLOADING UPDATE...";
        start_download(download, s.update.pkgUrl, dest);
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

  const std::vector<DownloadJob> jobs = s.queue ? s.queue->snapshot() : std::vector<DownloadJob>{};
  const float cx = vp->Pos.x + vp->Size.x / 2.0f;

  if (jobs.empty()) {
    theme::ghost_sprite(dl, ImVec2(cx - 60, min.y + 100), 8.0f, theme::kGhostPink);
    centered_text(min.y + 360, "NO DOWNLOADS YET", theme::kText, g_font_title);
    centered_text(min.y + 430, "OPEN WEB SETUP TO PASTE LINKS", theme::kDim, g_font_body);
  } else {
    float y = min.y + 50;
    int shown = 0;
    for (const DownloadJob& job : jobs) {
      if (shown >= 7) break;
      const bool selected = shown++ == s.download_index;
      if (selected) theme::cursor(dl, ImVec2(min.x + 24, y + 2), 18.0f, theme::kAccent);
      text_at(ImVec2(min.x + 60, y), job.display_name.c_str(),
              selected ? theme::kAccent : theme::kText, g_font_body);
      const char* state_name = job_state_name(job.state);
      const ImU32 state_color = job.state == JobState::Failed   ? IM_COL32(255, 107, 107, 255)
                                : job.state == JobState::Done   ? IM_COL32(125, 216, 125, 255)
                                : job.state == JobState::Paused ? IM_COL32(125, 216, 255, 255)
                                                                : theme::kDim;
      std::string state_line = state_name;
      if (job.state == JobState::Paused && !job.torbox_key.empty()) {
        state_line += " - LINK EXPIRES AFTER ~3 HRS";
      }
      text_at(ImVec2(min.x + 60, y + 34), state_line.c_str(), state_color, g_font_small);

      // progress bar
      const ImVec2 bar_min(min.x + 420, y + 12);
      const ImVec2 bar_max(max.x - 60, y + 34);
      dl->AddRect(bar_min, bar_max, theme::kDim, 0.0f, 0, 2.0f);
      if (job.total_bytes > 0 && job.done_bytes > 0) {
        const float fraction =
            std::min(1.0f, static_cast<float>(job.done_bytes) / static_cast<float>(job.total_bytes));
        dl->AddRectFilled(bar_min, ImVec2(bar_min.x + (bar_max.x - bar_min.x) * fraction, bar_max.y),
                          theme::kAccent);
      }
      char size_text[64];
      if (job.total_bytes > 0) {
        std::snprintf(size_text, sizeof(size_text), "%lu.%lu / %lu.%lu MB",
                      job.done_bytes / (1024 * 1024), (job.done_bytes / (1024 * 100)) % 10,
                      job.total_bytes / (1024 * 1024), (job.total_bytes / (1024 * 100)) % 10);
      } else {
        std::snprintf(size_text, sizeof(size_text), "%lu.%lu MB",
                      job.done_bytes / (1024 * 1024), (job.done_bytes / (1024 * 100)) % 10);
      }
      std::string meta = size_text;
      const std::string speed = format_speed(job.speed_bps);
      if (!speed.empty()) {
        meta += "   " + speed;
        if (job.eta_seconds > 0) meta += "   ETA " + format_eta(job.eta_seconds);
      }
      text_at(ImVec2(bar_min.x, y + 34), meta.c_str(), theme::kDim, g_font_small);
      if (!job.error.empty()) {
        text_at(ImVec2(min.x + 60, y + 58), job.error.c_str(),
                job.state == JobState::Failed ? IM_COL32(255, 107, 107, 255)
                                              : theme::kDim,
                g_font_small);
        y += 30;
      }
      y += 96;
    }
  }

  if (s.update.status == UpdateCheck::Status::Available) {
    char line[128];
    std::snprintf(line, sizeof(line), "UPDATE v%s AVAILABLE - OPTIONS > CHECK FOR UPDATES",
                  version_to_string(s.update.latest).c_str());
    centered_text(max.y - 70, line, theme::kAccent, g_font_body);
  }
}

void draw_web_setup(AppState& s) {
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 min(vp->Pos.x + kMargin, vp->Pos.y + 200);
  const ImVec2 max(vp->Pos.x + vp->Size.x - kMargin, vp->Pos.y + vp->Size.y - 230);
  theme::panel(dl, min, max);

  const float cx = vp->Pos.x + vp->Size.x / 2.0f;
  centered_text(min.y + 40, "SCAN TO SETUP", theme::kAccent, g_font_title);

  if (s.web_url.empty()) {
    centered_text(min.y + 200, "CONNECT THE PS4 TO THE NETWORK FIRST", theme::kText, g_font_body);
    return;
  }

  const float qr_size = 440.0f;
  const ImVec2 qr_pos(cx - qr_size / 2, min.y + 90);
  draw_qr(dl, s.web_url, qr_pos, qr_size, theme::kShadow, theme::kBorder);

  const float url_w = text_width(g_font_small, s.web_url.c_str());
  text_at(ImVec2(cx - url_w / 2, qr_pos.y + qr_size + 60), s.web_url.c_str(), theme::kAccent,
          g_font_small);
  centered_text(qr_pos.y + qr_size + 90, "O BACK", theme::kDim, g_font_small);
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
      if (i == 2) {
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

    {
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
  if (s.screen == Screen::WebSetup) draw_web_setup(s);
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
  std::set_terminate(terminate_handler);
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
  const std::string ca_bundle = find_asset("assets/cacert.pem");
  const HttpGetFn http = make_platform_http(ca_bundle, state.config.insecureTls);
  const HttpRequestFn request = make_platform_request(ca_bundle, state.config.insecureTls);
  const HttpDownloadFn download = make_platform_download(ca_bundle, state.config.insecureTls);

  DownloadQueue queue("/data/pkg", std::string(app::kDataDir) + "/downloads");
  queue.prepare_directories();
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
  WebSetupHandlers handlers;
  handlers.set_key = [](const std::string& key) {
    std::lock_guard<std::mutex> lock(g_web_mutex);
    g_web_commands.push_back({WebCommandKind::SetKey, key});
  };
  handlers.submit_links = [](const std::string& links) {
    std::lock_guard<std::mutex> lock(g_web_mutex);
    g_web_commands.push_back({WebCommandKind::SubmitLinks, links});
  };
  handlers.key_set = [] { return g_key_set_snapshot.load(); };
  handlers.queue_rows_html = [&queue] {
    std::string rows;
    for (const DownloadJob& job : queue.snapshot()) {
      rows += "<tr><td>" + html_escape(job.display_name) + "</td><td class=\"state\">" +
              job_state_name(job.state) + "</td><td>" + std::to_string(job.total_bytes) +
              "</td></tr>";
    }
    return rows;
  };

  std::string server_error;
  if (start_web_server(8080, state.web_token, handlers, server_error)) {
    state.web_port = web_server_port();
  } else {
    app_log("web: %s", server_error.c_str());
    state.toast = "Web setup unavailable: " + server_error;
  }
  {
    const std::string ip = local_ip_address();
    state.web_url = ip.empty()
                        ? ""
                        : "http://" + ip + ":" + std::to_string(state.web_port) + "/" +
                              state.web_token + "/";
  }
  start_worker(queue, request, download);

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
              queue.submit(line, state.config.torboxApiKey);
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

    // Download progress, then install from the main thread.
    if (g_op_state.load() == static_cast<int>(OpState::Running)) {
      static unsigned long last_bytes = 0;
      const unsigned long bytes = g_op_bytes.load();
      if (bytes != last_bytes) {
        last_bytes = bytes;
        char text[128];
        std::snprintf(text, sizeof(text), "DOWNLOADING UPDATE... %.1f MB",
                      static_cast<double>(bytes) / (1024.0 * 1024.0));
        state.busy = text;
        dirty = true;
      }
    } else if (g_op_thread.joinable()) {
      g_op_thread.join();
      const int st = g_op_state.load();
      g_op_state = static_cast<int>(OpState::Idle);
      if (st == static_cast<int>(OpState::Downloaded)) {
        state.busy.clear();
        state.modal = "Update v" + version_to_string(state.update.latest) +
                      " downloaded to " + g_op_path +
                      "\nInstall it from Debug Settings > Package Installer (source: HDD).";
      } else {
        state.busy.clear();
        state.modal = g_op_message;
      }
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
      g_alloc_phase = "imgui-newframe";
      ImGui_ImplSDL2_NewFrame();
      soft_renderer_new_frame();
      ImGui::NewFrame();

      const Screen screen_before = state.screen;
      handle_input(state, in, http, download);
      if (screen_before != state.screen) {
        app_log("screen: %d", static_cast<int>(state.screen));
      }
      g_alloc_phase = "draw";
      draw(state);

      g_alloc_phase = "imgui-render";
      ImGui::Render();
      perf_ui += SDL_GetTicks() - ui_start;
      static bool logged_first_frame = false;
      if (!logged_first_frame) {
        app_log("first frame rendered");
        logged_first_frame = true;
      }
      g_alloc_phase = "soft-render";
      soft_renderer_render_draw_data(ImGui::GetDrawData());
      g_alloc_phase = "present";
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
      g_alloc_phase = "idle";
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
      had_active = active;
    }

    ++heartbeat_frames;
    if (SDL_GetTicks() - heartbeat_last >= 1000) {
      app_log("alive: %u ms, %d frames, screen=%d", SDL_GetTicks() - heartbeat_last,
              heartbeat_frames, static_cast<int>(state.screen));
      heartbeat_last = SDL_GetTicks();
      heartbeat_frames = 0;
    }

    if (state.quitRequested) running = false;
    } catch (const std::exception& e) {
      app_log("EXCEPTION in main loop: %s", e.what());
      throw;
    } catch (...) {
      app_log("EXCEPTION in main loop: unknown");
      throw;
    }
  }

  app_log("loop exited");
  if (g_check_thread.joinable()) g_check_thread.join();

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
