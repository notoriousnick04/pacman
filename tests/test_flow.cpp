#include "harness.hpp"
#include "ui/flow.hpp"

TEST(options_activate_check_updates) {
  AppState s; s.optionsIndex = 0;
  CHECK(options_activate(s) == FlowAction::CheckUpdates);
}

TEST(options_activate_web_setup) {
  AppState s; s.optionsIndex = 1;
  CHECK(options_activate(s) == FlowAction::OpenWebSetup);
}

TEST(options_activate_toggles_skip) {
  AppState s; s.optionsIndex = 2; bool before = s.config.skipUpdateCheck;
  CHECK(options_activate(s) == FlowAction::None);
  CHECK(s.config.skipUpdateCheck != before);
}

TEST(options_activate_about) {
  AppState s; s.optionsIndex = 3;
  CHECK(options_activate(s) == FlowAction::None);
  CHECK(!s.toast.empty());
}

TEST(available_update_opens_dialog) {
  AppState s; UpdateCheck u; u.status = UpdateCheck::Status::Available; u.latest = {0,2,0};
  apply_update_check(s, u);
  CHECK(s.screen == Screen::UpdateDialog);
}

TEST(manual_required_does_not_open_dialog) {
  AppState s; s.screen = Screen::Options;
  UpdateCheck u; u.status = UpdateCheck::Status::ManualRequired; u.latest = {9,0,0};
  apply_update_check(s, u);
  CHECK(s.screen == Screen::Options);
  CHECK(s.modal.find("manual") != std::string::npos);
}

TEST(error_check_opens_modal) {
  AppState s; s.screen = Screen::Options;
  UpdateCheck u; u.status = UpdateCheck::Status::Error; u.error = "connection refused";
  apply_update_check(s, u);
  CHECK(s.modal.find("connection refused") != std::string::npos);
}

TEST(startup_check_never_opens_dialog) {
  AppState s; UpdateCheck u; u.status = UpdateCheck::Status::Available; u.latest = {0,2,0};
  apply_startup_check(s, u);
  CHECK(s.screen == Screen::Downloads);
}

TEST(successful_install_sets_started) {
  AppState s; handle_install_result(s, {true, 0, "install started"});
  CHECK(s.installStarted);
}

TEST(failed_install_shows_error) {
  AppState s; handle_install_result(s, {false, (int)0x80990039, "Insufficient storage"});
  CHECK(!s.installStarted);
  CHECK(s.modal.find("storage") != std::string::npos);
}

TEST(startup_error_shows_toast) {
  AppState s; UpdateCheck u; u.status = UpdateCheck::Status::Error; u.error = "connection refused";
  apply_startup_check(s, u);
  CHECK(s.toast.find("connection refused") != std::string::npos);
  CHECK(s.screen == Screen::Downloads);
}

TEST(startup_up_to_date_clears_checking_toast) {
  AppState s; s.toast = "CHECKING FOR UPDATES...";
  UpdateCheck u; u.status = UpdateCheck::Status::UpToDate; u.latest = {0,1,1};
  apply_startup_check(s, u);
  CHECK(s.toast.empty());
}

TEST(options_list_matches_flow_indices) {
  CHECK_EQ(kOptionsCount, 4);
  CHECK_EQ(std::string(kOptions[1]), std::string("WEB SETUP"));
}
