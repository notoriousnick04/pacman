#include "ui/flow.hpp"

#include "app_info.h"

const char* const kOptions[kOptionsCount] = {
    "ABOUT",
};

void options_activate(AppState& s) {
  if (s.optionsIndex == 0) {
    s.toast = std::string(app::kName) + " v" + app::kVersion;
  }
}
