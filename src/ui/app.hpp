#pragma once
#include <string>
#include <vector>

#include "core/config.hpp"
#include "core/download_queue.hpp"
#include "ui/input.hpp"

enum class Screen { Downloads, Options };

struct AppState {
  Config config;
  Screen screen = Screen::Downloads;
  int optionsIndex = 0;
  std::string web_token;
  std::string web_url;
  std::string web_code;
  unsigned short web_port = 8080;
  DownloadQueue* queue = nullptr;
  int download_index = 0;
  bool worker_running = false;
  std::string toast;
};

int run_app();
