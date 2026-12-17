#pragma once
#include "ui/app.hpp"

enum class FlowAction { None, OpenWebSetup };

// Acts on s.optionsIndex and returns what the caller must do.
FlowAction options_activate(AppState& s);

// The options menu entries, in the order flow.cpp handles them.
constexpr int kOptionsCount = 2;
extern const char* const kOptions[kOptionsCount];
