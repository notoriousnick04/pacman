#include <cstdio>
#include <exception>

#include "ui/app.hpp"

int main() {
  try {
    return run_app();
  } catch (const std::exception& e) {
    std::fprintf(stderr, "fatal: %s\n", e.what());
    return 1;
  } catch (...) {
    std::fprintf(stderr, "fatal: unknown exception\n");
    return 1;
  }
}
