// Asynchronous reads that fail (SDK 0.12).
//
// SDK 0.12's NtReadFile returns an error (end of file above all) straight to the caller and leaves
// the I/O status block and the completion event untouched. The console kernel, and SDK 0.10 before
// it, write the status into the block and signal the event in that case too. Streaming code that
// queues reads ahead and polls the block (a movie player reading past the end of its file) then
// sees "pending" for ever and stops. This hook calls the SDK and, when a read failed with a status
// the file system produced, fills the block (status, 0 bytes), queues the completion APC and signals
// the event as the console does. An asynchronous request (one with an event or an APC) then returns
// STATUS_PENDING, as the other asynchronous reads do (the game finds the error in the block);
// a synchronous one keeps the error.
//
// A port that needs to see the reads (the text rename of one game's menu) registers an observer.
#include "io_compat.h"

#include <atomic>

#include <rex/logging/log_category.h>
#include <rex/kernel/object/kernel_thread.h>
#include <rex/memory.h>
#include <rex/ppc/hook.h>

#include "sdk_export.h"

namespace {

std::atomic<pcsdk::ReadObserver> g_observer{nullptr};

constexpr uint32_t kStatusInvalidHandle = 0xC0000008;
constexpr uint32_t kStatusInvalidParameter = 0xC000000D;
constexpr uint32_t kStatusPending = 0x103;

bool IsError(uint32_t status) { return (status & 0xC0000000u) == 0xC0000000u; }

// After a failed read: the status block gets {status, 0}, the APC (bit 0 of the routine masked off) is
// queued to the calling thread and the event is signaled.
void CompleteFailedRead(PPCContext& ctx, uint8_t* base, uint32_t event, uint32_t apc, uint32_t apc_context,
                        uint32_t iosb, uint32_t status) {
  if (!IsError(status) || status == kStatusInvalidHandle || status == kStatusInvalidParameter) return;
  if (!event && !(apc & ~3u)) return;
  if (iosb) {
    rex::memory::store_and_swap<uint32_t>(rex::memory::GuestPtr(base, iosb), status);
    rex::memory::store_and_swap<uint32_t>(rex::memory::GuestPtr(base, iosb + 4), 0);
  }
  if (const uint32_t routine = apc & ~3u) {
    if (auto* thread = rex::kernel::KernelThread::GetCallingThread())
      thread->EnqueueAPC(routine, apc_context, iosb, 0);
  }
  if (event) {
    PPCContext call = ctx;
    call.r3.u64 = event;
    call.r4.u64 = 0;
    pcsdk::CallSdk("NtSetEvent", call, base);
  }
  ctx.r3.u64 = kStatusPending;
  static std::atomic<int> logged{0};
  if (logged.fetch_add(1) < 4)
    REXLOG_DEBUG("[io] failed read completed as on the console: status {:08X}, event {:08X}, apc {:08X}", status, event, apc);
}

}  // namespace

namespace pcsdk {
void SetReadObserver(ReadObserver observer) { g_observer.store(observer); }
}  // namespace pcsdk

// NtReadFile(handle, event, apc, apc_context, io_status, buffer, length, offset)
REX_HOOK_RAW(__imp__NtReadFile) {
  const uint32_t handle = ctx.r3.u32, event = ctx.r4.u32, apc = ctx.r5.u32, apc_context = ctx.r6.u32,
                 iosb = ctx.r7.u32, buffer = ctx.r8.u32, length = ctx.r9.u32;
  pcsdk::CallSdk("NtReadFile", ctx, base);
  CompleteFailedRead(ctx, base, event, apc, apc_context, iosb, ctx.r3.u32);
  if (auto observer = g_observer.load()) observer(base, handle, buffer, length, ctx.r3.u32);
}

// NtReadFileScatter(handle, event, apc, apc_context, io_status, segments, length, offset)
REX_HOOK_RAW(__imp__NtReadFileScatter) {
  const uint32_t event = ctx.r4.u32, apc = ctx.r5.u32, apc_context = ctx.r6.u32, iosb = ctx.r7.u32;
  pcsdk::CallSdk("NtReadFileScatter", ctx, base);
  CompleteFailedRead(ctx, base, event, apc, apc_context, iosb, ctx.r3.u32);
}
