#pragma once
#include "ui/app.hpp"



// Acts on s.optionsIndex.
void options_activate(AppState& s);

// The options menu entries, in the order flow.cpp handles them.
constexpr int kOptionsCount = 1;
extern const char* const kOptions[kOptionsCount];
