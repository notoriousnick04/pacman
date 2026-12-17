// Allocation diagnostics for the console (stderr goes nowhere there):
// - logs the requested size, UI phase and thread when an allocation fails
// - canary-checks every allocation on free, so a buffer overflow is reported
//   with the size that was overrun
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <new>
#include <pthread.h>

#include "core/backtrace.hpp"
#include "core/log.hpp"

const char* g_alloc_phase = "startup";

namespace {

constexpr uint64_t kCanary = 0x5041434D414E504Bull;  // "PACMANPK"

struct Header {
  std::size_t size;
  uint64_t canary;
};

}  // namespace

void* operator new(std::size_t size) {
  const std::size_t request = size ? size : 1;
  char* raw = static_cast<char*>(std::malloc(sizeof(Header) + request + sizeof(uint64_t)));
  if (!raw) {
    app_log("OPERATOR NEW FAILED size=%zu phase=%s tid=%p", size, g_alloc_phase,
            reinterpret_cast<void*>(pthread_self()));
    log_backtrace("allocation site:");
    throw std::bad_alloc();
  }
  Header* header = reinterpret_cast<Header*>(raw);
  header->size = request;
  header->canary = kCanary;
  char* user = raw + sizeof(Header);
  *reinterpret_cast<uint64_t*>(user + request) = kCanary;
  return user;
}

void* operator new[](std::size_t size) { return operator new(size); }

void operator delete(void* p) noexcept {
  if (!p) return;
  char* raw = static_cast<char*>(p) - sizeof(Header);
  Header* header = reinterpret_cast<Header*>(raw);
  const uint64_t back =
      *reinterpret_cast<uint64_t*>(static_cast<char*>(p) + header->size);
  if (header->canary != kCanary || back != kCanary) {
    app_log("HEAP CANARY CORRUPTED size=%zu front_bad=%d back_bad=%d phase=%s tid=%p",
            header->size, header->canary != kCanary ? 1 : 0, back != kCanary ? 1 : 0,
            g_alloc_phase, reinterpret_cast<void*>(pthread_self()));
  }
  std::free(raw);
}

void operator delete[](void* p) noexcept { operator delete(p); }
void operator delete(void* p, std::size_t) noexcept { operator delete(p); }
void operator delete[](void* p, std::size_t) noexcept { operator delete(p); }
