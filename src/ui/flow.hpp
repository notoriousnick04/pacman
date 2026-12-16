#pragma once
#include "ui/app.hpp"

enum class FlowAction { None, CheckUpdates, InstallUpdate, OpenWebSetup, Quit };

// The options menu entries, in the order flow.cpp handles them.
constexpr int kOptionsCount = 4;
extern const char* const kOptions[kOptionsCount];

// Acts on s.optionsIndex and returns what the caller must do.
FlowAction options_activate(AppState& s);

void apply_update_check(AppState& s, const UpdateCheck& result);
void apply_startup_check(AppState& s, const UpdateCheck& result);
