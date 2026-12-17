// Logs the requested size when an allocation fails, so a corrupted size
// field can be told apart from real out-of-memory on the console (where
// stderr goes nowhere).
#include <cstddef>
#include <cstdlib>
#include <new>

#include "core/log.hpp"

extern const char* g_alloc_phase;  // set by the UI loop

void* operator new(std::size_t size) {
  void* p = std::malloc(size ? size : 1);
  if (!p) {
    app_log("OPERATOR NEW FAILED size=%zu phase=%s", size, g_alloc_phase);
    throw std::bad_alloc();
  }
  return p;
}

void* operator new[](std::size_t size) { return operator new(size); }

void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
