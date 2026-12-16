#include "ui/flow.hpp"

#include "app_info.h"

const char* const kOptions[kOptionsCount] = {
    "CHECK FOR UPDATES",
    "WEB SETUP",
    "SKIP CHECK ON STARTUP",
    "ABOUT",
};

FlowAction options_activate(AppState& s) {
  switch (s.optionsIndex) {
    case 0:
      s.userInitiatedCheck = true;
      return FlowAction::CheckUpdates;
    case 1:
      return FlowAction::OpenWebSetup;
    case 2:
      s.config.skipUpdateCheck = !s.config.skipUpdateCheck;
      return FlowAction::None;
    case 3:
      s.toast = std::string(app::kName) + " v" + app::kVersion + " - updates from " +
                app::kUpdateRepo;
      return FlowAction::None;
    default:
      return FlowAction::None;
  }
}

void apply_update_check(AppState& s, const UpdateCheck& result) {
  s.update = result;
  switch (result.status) {
    case UpdateCheck::Status::Available:
      s.screen = Screen::UpdateDialog;
      s.dialogIndex = 0;
      break;
    case UpdateCheck::Status::ManualRequired:
      s.modal = "Update required manually: v" + version_to_string(result.latest);
      break;
    case UpdateCheck::Status::UpToDate:
      s.toast = std::string("Already up to date (v") + app::kVersion + ")";
      break;
    case UpdateCheck::Status::Error:
      s.modal = "Update check failed: " + result.error;
      break;
    default:
      break;
  }
}

void apply_startup_check(AppState& s, const UpdateCheck& result) {
  s.update = result;
  switch (result.status) {
    case UpdateCheck::Status::Available:
      s.toast = "Update v" + version_to_string(result.latest) + " available";
      break;
    case UpdateCheck::Status::Error:
      s.toast = "Update check failed: " + result.error;
      break;
    case UpdateCheck::Status::UpToDate:
      s.toast.clear();  // drop the stale "checking..." message
      break;
    default:
      break;
  }
}

void handle_install_result(AppState& s, const BgftResult& result) {
  s.installStarted = result.ok;
  if (result.ok) {
    s.toast = "Installing in background - closing";
  } else {
    s.modal = "Install failed: " + result.message;
  }
}
