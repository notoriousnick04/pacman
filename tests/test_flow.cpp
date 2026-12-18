#include "harness.hpp"
#include "ui/flow.hpp"

TEST(options_list_matches_flow_indices) {
  CHECK_EQ(kOptionsCount, 1);
  CHECK_EQ(std::string(kOptions[0]), std::string("ABOUT"));
}

TEST(options_activate_about) {
  AppState s; s.optionsIndex = 0;
  options_activate(s);
  CHECK(!s.toast.empty());
}
