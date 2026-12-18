// Allocation diagnostics for the console (stderr goes nowhere there):
// - logs the requested size, UI phase, thread and call stack when an
//   allocation fails
// - keeps a registry of live blocks with canaries around each one, scanned
//   periodically so an overrun is reported (with the victim's size and the
//   phase that allocated it) instead of silently corrupting an object
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <new>
#include <pthread.h>

#include "core/backtrace.hpp"
#include "core/log.hpp"

const char* g_alloc_phase = "startup";

extern "C" void* __real_malloc(std::size_t);
extern "C" void __real_free(void*);

namespace {

constexpr uint64_t kCanary = 0x5041434D414E504Bull;  // "PACMANPK"

struct Header {
  std::size_t size;
  uint64_t canary;
  const char* phase;
  Header* prev;
  Header* next;
};

pthread_mutex_t g_heap_mutex = PTHREAD_MUTEX_INITIALIZER;
Header* g_heap_head = nullptr;

// Freed blocks are poisoned and kept for a while: a use-after-free then
// reads 0xDD bytes instead of live data, and a double free is detectable.
constexpr int kQuarantineSlots = 4096;
constexpr std::size_t kQuarantineBytes = 32 * 1024 * 1024;
Header* g_quarantine[kQuarantineSlots];
int g_quarantine_count = 0;
std::size_t g_quarantine_bytes = 0;
constexpr uint64_t kFreedCanary = ~kCanary;

void heap_link(Header* header) {
  pthread_mutex_lock(&g_heap_mutex);
  header->prev = nullptr;
  header->next = g_heap_head;
  if (g_heap_head) g_heap_head->prev = header;
  g_heap_head = header;
  pthread_mutex_unlock(&g_heap_mutex);
}

void heap_unlink(Header* header) {
  pthread_mutex_lock(&g_heap_mutex);
  if (header->prev) header->prev->next = header->next;
  if (header->next) header->next->prev = header->prev;
  if (g_heap_head == header) g_heap_head = header->next;
  header->prev = header->next = nullptr;
  pthread_mutex_unlock(&g_heap_mutex);
}

}  // namespace

void heap_check_all();

void* operator new(std::size_t size) {
  heap_check_all();  // damage is reported right after the write, not a second later
  const std::size_t request = size ? size : 1;
  char* raw = static_cast<char*>(__real_malloc(sizeof(Header) + request + sizeof(uint64_t)));
  if (!raw) {
    app_log("OPERATOR NEW FAILED size=%zu phase=%s tid=%p", size, g_alloc_phase,
            reinterpret_cast<void*>(pthread_self()));
    log_backtrace("allocation site:");
    throw std::bad_alloc();
  }
  Header* header = reinterpret_cast<Header*>(raw);
  header->size = request;
  header->canary = kCanary;
  header->phase = g_alloc_phase;
  header->prev = header->next = nullptr;
  char* user = raw + sizeof(Header);
  *reinterpret_cast<uint64_t*>(user + request) = kCanary;
  heap_link(header);
  return user;
}

void* operator new[](std::size_t size) { return operator new(size); }

void operator delete(void* p) noexcept {
  if (!p) return;
  char* raw = static_cast<char*>(p) - sizeof(Header);
  Header* header = reinterpret_cast<Header*>(raw);

  if (header->canary == kFreedCanary) {
    app_log("DOUBLE FREE size=%zu freed_in=%s", header->size, g_alloc_phase);
    return;
  }

  heap_unlink(header);
  const uint64_t back = *reinterpret_cast<uint64_t*>(static_cast<char*>(p) + header->size);
  if (header->canary != kCanary || back != kCanary) {
    app_log("HEAP CANARY CORRUPTED size=%zu front_bad=%d back_bad=%d allocated_in=%s freed_in=%s",
            header->size, header->canary != kCanary ? 1 : 0, back != kCanary ? 1 : 0,
            header->phase, g_alloc_phase);
  }

  header->canary = kFreedCanary;
  std::memset(p, 0xDD, header->size);

  void* to_free = nullptr;
  pthread_mutex_lock(&g_heap_mutex);
  g_quarantine_bytes += header->size;
  g_quarantine[g_quarantine_count++] = header;
  if (g_quarantine_bytes > kQuarantineBytes || g_quarantine_count == kQuarantineSlots) {
    to_free = g_quarantine[0];
    g_quarantine_bytes -= reinterpret_cast<Header*>(to_free)->size;
    for (int i = 1; i < g_quarantine_count; ++i) g_quarantine[i - 1] = g_quarantine[i];
    --g_quarantine_count;
  }
  pthread_mutex_unlock(&g_heap_mutex);
  if (to_free) __real_free(to_free);
}

void operator delete[](void* p) noexcept { operator delete(p); }
void operator delete(void* p, std::size_t) noexcept { operator delete(p); }
void operator delete[](void* p, std::size_t) noexcept { operator delete(p); }

// Nothrow forms must match too, or an allocation from one family could be
// freed by another (reading a bogus header and corrupting the heap).
void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
  try {
    return operator new(size);
  } catch (...) {
    return nullptr;
  }
}
void* operator new[](std::size_t size, const std::nothrow_t& tag) noexcept {
  return operator new(size, tag);
}
void operator delete(void* p, const std::nothrow_t&) noexcept { operator delete(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { operator delete(p); }

// Over-aligned types get their own family; these are plain aligned
// allocations so the paired aligned delete just frees them.
void* operator new(std::size_t size, std::align_val_t alignment) {
  void* p = nullptr;
  if (posix_memalign(&p, static_cast<std::size_t>(alignment), size ? size : 1) != 0) {
    app_log("OPERATOR NEW ALIGNED FAILED size=%zu align=%zu", size,
            static_cast<std::size_t>(alignment));
    throw std::bad_alloc();
  }
  return p;
}
void* operator new[](std::size_t size, std::align_val_t alignment) {
  return operator new(size, alignment);
}
void operator delete(void* p, std::align_val_t) noexcept { std::free(p); }
void operator delete[](void* p, std::align_val_t) noexcept { std::free(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { std::free(p); }

// Scans every live block; call periodically from the main loop.
void heap_check_all() {
  struct Finding {
    std::size_t size;
    int front_bad;
    int back_bad;
    const char* phase;
  };
  Finding findings[8];
  int count = 0;

  pthread_mutex_lock(&g_heap_mutex);
  for (Header* h = g_heap_head; h && count < 8; h = h->next) {
    const uint64_t back =
        *reinterpret_cast<uint64_t*>(reinterpret_cast<char*>(h) + sizeof(Header) + h->size);
    if (h->canary != kCanary || back != kCanary) {
      findings[count++] = {h->size, h->canary != kCanary ? 1 : 0, back != kCanary ? 1 : 0,
                           h->phase};
    }
  }
  pthread_mutex_unlock(&g_heap_mutex);

  // Log outside the lock: app_log allocates too.
  for (int i = 0; i < count; ++i) {
    app_log("HEAP DAMAGE size=%zu front_bad=%d back_bad=%d allocated_in=%s checked_in=%s",
            findings[i].size, findings[i].front_bad, findings[i].back_bad, findings[i].phase,
            g_alloc_phase);
  }
}
