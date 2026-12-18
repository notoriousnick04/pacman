#pragma once
#include <string>

// Registers and starts a system install task for a local PKG.
// Returns false with a human-readable detail on failure.
bool install_package(const std::string& path, std::string& detail);
