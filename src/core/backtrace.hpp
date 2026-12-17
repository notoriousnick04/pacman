#pragma once
#include <cstdint>

#include "core/log.hpp"

// Minimal unwind declarations: the SDK has no unwind.h but libc exports these.
struct _Unwind_Context;
using UnwindReasonCode = int;
using UnwindTraceFn = UnwindReasonCode (*)(_Unwind_Context*, void*);
extern "C" UnwindReasonCode _Unwind_Backtrace(UnwindTraceFn, void*);
extern "C" uintptr_t _Unwind_GetIP(_Unwind_Context*);

struct BacktraceState {
  uintptr_t addresses[16];
  int count;
};

inline UnwindReasonCode unwind_callback(_Unwind_Context* context, void* arg) {
  BacktraceState* state = static_cast<BacktraceState*>(arg);
  const uintptr_t ip = _Unwind_GetIP(context);
  if (ip && state->count < 16) state->addresses[state->count++] = ip;
  return 0;  // _URC_NO_REASON
}

// Writes up to 16 return addresses to the log, with a base the offline
// addr2line can subtract (the ELF is PIE).
inline void log_backtrace(const char* label) {
  BacktraceState state{};
  _Unwind_Backtrace(unwind_callback, &state);
  app_log("%s base=%p", label, reinterpret_cast<void*>(&log_backtrace));
  for (int i = 0; i < state.count; ++i) {
    app_log("  bt[%d]=%p", i, reinterpret_cast<void*>(state.addresses[i]));
  }
}
