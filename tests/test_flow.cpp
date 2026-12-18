#include "harness.hpp"
#include "ui/flow.hpp"

TEST(options_list_matches_flow_indices) {
  CHECK_EQ(kOptionsCount, 2);
  CHECK_EQ(std::string(kOptions[0]), std::string("START WORKER"));
}

TEST(options_activate_start_worker) {
  AppState s; s.optionsIndex = 0;
  CHECK(options_activate(s) == FlowAction::StartWorker);
}

TEST(options_activate_about) {
  AppState s; s.optionsIndex = 1;
  CHECK(options_activate(s) == FlowAction::None);
  CHECK(!s.toast.empty());
}
