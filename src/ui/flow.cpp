#include "ui/flow.hpp"

#include "app_info.h"

const char* const kOptions[kOptionsCount] = {
    "START WORKER",
    "ABOUT",
};

FlowAction options_activate(AppState& s) {
  switch (s.optionsIndex) {
    case 0:
      return FlowAction::StartWorker;
    case 1:
      s.toast = std::string(app::kName) + " v" + app::kVersion;
      return FlowAction::None;
    default:
      return FlowAction::None;
  }
}
