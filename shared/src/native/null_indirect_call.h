// Appended to the precompiled header of a recompiled module (the port's CMakeLists.txt): an indirect call
// through a null pointer is skipped (logged once per module) instead of ending the process. It happens in
// the D3D library's command-buffer worker threads, whose callbacks only prepared data for the GPU command
// processor that the native renderer replaces. Other targets resolve as the SDK's own macros do
// (codegen template _indirect_call.inja, SDK 0.12).
#pragma once

#include <atomic>

#include <rex/logging/log_category.h>

#define NATIVE_NULL_INDIRECT_LOG()                                                         \
  do {                                                                                     \
    static std::atomic<bool> rex_null_logged_{false};                                      \
    if (!rex_null_logged_.exchange(true))                                                  \
      REXLOG_WARN("null indirect call skipped at lr={:08X}", static_cast<u32>(ctx.lr));    \
  } while (0)

#ifdef REX_CALL_INDIRECT_FUNC
#undef REX_CALL_INDIRECT_FUNC
#define REX_CALL_INDIRECT_FUNC(x)                                                          \
  do {                                                                                     \
    if (static_cast<u32>(x) == 0) [[unlikely]] {                                           \
      NATIVE_NULL_INDIRECT_LOG();                                                          \
      break;                                                                               \
    }                                                                                      \
    REX_RESOLVE_INDIRECT_FUNC(x)                                                           \
    rex_indirect_func_(ctx, base);                                                         \
  } while (0)
#endif

#ifdef REX_TAIL_INDIRECT_FUNC
#undef REX_TAIL_INDIRECT_FUNC
#define REX_TAIL_INDIRECT_FUNC(x)                                                          \
  do {                                                                                     \
    if (static_cast<u32>(x) == 0) [[unlikely]] {                                           \
      NATIVE_NULL_INDIRECT_LOG();                                                          \
      return;                                                                              \
    }                                                                                      \
    REX_RESOLVE_INDIRECT_FUNC(x)                                                           \
    REX_MUSTTAIL return rex_indirect_func_(ctx, base);                                     \
  } while (0)
#endif
