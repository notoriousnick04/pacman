// Guards every C allocation in the process (linked with
// -Wl,--wrap=malloc,calloc,realloc,free): an overflow past any malloc'ed
// block is reported with its size instead of silently corrupting the heap.
// C++ allocations go through ps4_new.cpp which calls the real malloc.
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <pthread.h>

#include "core/log.hpp"

extern "C" {
void* __real_malloc(std::size_t);
void* __real_calloc(std::size_t, std::size_t);
void* __real_realloc(void*, std::size_t);
void __real_free(void*);
}

namespace {

constexpr uint64_t kMagic = 0x574D414C4C4F4350ull;  // "PCOLLAMW"
constexpr std::size_t kHeaderSize = 16;
constexpr std::size_t kTrailerSize = 8;
constexpr std::size_t kSlots = 1u << 16;

struct Entry {
  void* user;
  void* base;
  std::size_t size;
};

Entry g_entries[kSlots];
pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
bool g_full_logged = false;

// Freed blocks stay poisoned in quarantine so use-after-free is visible
// (0xDD pattern) and double frees are caught.
constexpr int kQuarantineSlots = 4096;
constexpr std::size_t kQuarantineBytes = 32 * 1024 * 1024;
struct Quarantined { void* base; std::size_t size; };
Quarantined g_quarantine[kQuarantineSlots];
int g_quarantine_count = 0;
std::size_t g_quarantine_bytes = 0;

// Returns a base to really free when the quarantine overflows.
void* quarantine_push(void* base, std::size_t size) {
  void* evict = nullptr;
  pthread_mutex_lock(&g_lock);
  g_quarantine_bytes += size;
  g_quarantine[g_quarantine_count++] = {base, size};
  if (g_quarantine_bytes > kQuarantineBytes || g_quarantine_count == kQuarantineSlots) {
    evict = g_quarantine[0].base;
    g_quarantine_bytes -= g_quarantine[0].size;
    for (int i = 1; i < g_quarantine_count; ++i) g_quarantine[i - 1] = g_quarantine[i];
    --g_quarantine_count;
  }
  pthread_mutex_unlock(&g_lock);
  return evict;
}

bool quarantine_contains(void* p) {
  bool found = false;
  pthread_mutex_lock(&g_lock);
  for (int i = 0; i < g_quarantine_count; ++i) {
    if (g_quarantine[i].base == p) { found = true; break; }
  }
  pthread_mutex_unlock(&g_lock);
  return found;
}

std::size_t slot_for(void* p) {
  return (reinterpret_cast<uintptr_t>(p) >> 4) & (kSlots - 1);
}

bool track(void* user, void* base, std::size_t size) {
  bool ok = false;
  pthread_mutex_lock(&g_lock);
  for (std::size_t i = 0; i < kSlots; ++i) {
    Entry& e = g_entries[(slot_for(user) + i) & (kSlots - 1)];
    if (e.user == nullptr) {
      e = {user, base, size};
      ok = true;
      break;
    }
  }
  if (!ok && !g_full_logged) {
    g_full_logged = true;
    app_log("malloc wrap: table full, allocations after this are unguarded");
  }
  pthread_mutex_unlock(&g_lock);
  return ok;
}

bool untrack(void* user, void*& base, std::size_t& size) {
  bool found = false;
  pthread_mutex_lock(&g_lock);
  for (std::size_t i = 0; i < kSlots; ++i) {
    Entry& e = g_entries[(slot_for(user) + i) & (kSlots - 1)];
    if (e.user == nullptr) break;
    if (e.user == user) {
      base = e.base;
      size = e.size;
      e = {};
      found = true;
      break;
    }
  }
  pthread_mutex_unlock(&g_lock);
  return found;
}

}  // namespace

extern "C" void* __wrap_malloc(std::size_t size) {
  char* base = static_cast<char*>(__real_malloc(kHeaderSize + size + kTrailerSize));
  if (!base) return nullptr;
  *reinterpret_cast<std::size_t*>(base) = size;
  *reinterpret_cast<uint64_t*>(base + 8) = kMagic;
  char* user = base + kHeaderSize;
  *reinterpret_cast<uint64_t*>(user + size) = kMagic;
  if (!track(user, base, size)) {
    __real_free(base);
    return __real_malloc(size);
  }
  return user;
}

extern "C" void* __wrap_calloc(std::size_t count, std::size_t size) {
  if (size != 0 && count > static_cast<std::size_t>(-1) / size) return nullptr;
  const std::size_t total = count * size;
  void* p = __wrap_malloc(total);
  if (p) std::memset(p, 0, total);
  return p;
}

extern "C" void __wrap_free(void* p) {
  if (!p) {
    __real_free(p);
    return;
  }
  void* base = nullptr;
  std::size_t size = 0;
  if (!untrack(p, base, size)) {
    if (quarantine_contains(p)) {
      app_log("MALLOC DOUBLE FREE");
      return;
    }
    // Not from our wrapper (libc-internal allocation, aligned new, ...).
    __real_free(p);
    return;
  }
  const uint64_t front = *reinterpret_cast<uint64_t*>(static_cast<char*>(base) + 8);
  const uint64_t back = *reinterpret_cast<uint64_t*>(static_cast<char*>(p) + size);
  if (front != kMagic || back != kMagic) {
    app_log("MALLOC OVERFLOW size=%zu front_bad=%d back_bad=%d", size,
            front != kMagic ? 1 : 0, back != kMagic ? 1 : 0);
  }
  std::memset(p, 0xDD, size);
  if (void* evict = quarantine_push(base, size)) __real_free(evict);
}

extern "C" void* __wrap_realloc(void* p, std::size_t size) {
  if (!p) return __wrap_malloc(size);
  void* base = nullptr;
  std::size_t old_size = 0;
  if (!untrack(p, base, old_size)) return __real_realloc(p, size);

  void* fresh = __wrap_malloc(size);
  if (!fresh) return nullptr;
  std::memcpy(fresh, p, old_size < size ? old_size : size);
  __wrap_free(p);
  return fresh;
}
