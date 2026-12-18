#pragma once

// Registers and starts a system install task for a local PKG.
// Returns 0 on failure with a message in detail.
int install_package(const char* path, char* detail, int detail_size);
