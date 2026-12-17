#pragma once
#include <string>
#include <vector>

#include "core/config.hpp"
#include "core/download_queue.hpp"
#include "core/update.hpp"
#include "ui/input.hpp"

enum class Screen { Downloads, Options, UpdateDialog, WebSetup };

struct AppState {
  Config config;
  Screen screen = Screen::Downloads;
  int optionsIndex = 0;
  int dialogIndex = 0;
  UpdateCheck update;
  bool userInitiatedCheck = false;
  bool quitRequested = false;
  std::string web_token;
  std::string web_url;
  unsigned short web_port = 8080;
  DownloadQueue* queue = nullptr;
  int download_index = 0;
  std::string toast;
  std::string modal;  // non-empty: modal message box
  std::string busy;   // non-empty: blocking progress box
};

int run_app();
