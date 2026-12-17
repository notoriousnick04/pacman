#pragma once
#include <string>
#include <vector>

#include "core/config.hpp"
#include "core/download_queue.hpp"
#include "ui/input.hpp"

enum class Screen { Downloads, Options, WebSetup };

struct AppState {
  Config config;
  Screen screen = Screen::Downloads;
  int optionsIndex = 0;
  std::string web_token;
  std::string web_url;
  std::string web_code;
  unsigned short web_port = 8080;
  DownloadQueue* queue = nullptr;
  std::string toast;
};

int run_app();
