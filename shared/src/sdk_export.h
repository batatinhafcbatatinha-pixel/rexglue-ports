// The SDK's own body of a kernel or XAM export. ReXGlue 0.12 implements the exports in rexkernel and
// exports each body there as __imp__<name>; a port that hooks an export (REX_HOOK_RAW(__imp__X)) calls
// the SDK's body through here for the cases it leaves alone. A REX_IMPORT of the hooked name would
// resolve to the hook itself and recurse.
#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>  // before windows.h, for the files that use sockets
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include <rex/logging/log_category.h>
#include <rex/ppc/context.h>

namespace pcsdk {

using SdkBody = void (*)(PPCContext&, uint8_t*);

// The body of `name` (without the __imp__ prefix), or nullptr when no SDK library exports it.
inline SdkBody SdkExport(const char* name) {
  static std::mutex mu;
  static std::vector<std::pair<std::string, SdkBody>> found;
  std::lock_guard<std::mutex> lock(mu);
  for (auto& [n, f] : found)
    if (n == name) return f;
  const std::string symbol = std::string("__imp__") + name;
  SdkBody body = nullptr;
#ifdef _WIN32
  for (const char* module : {"rexkernel.dll", "rexkernelrd.dll", "rexkerneld.dll"})
    if (HMODULE h = GetModuleHandleA(module); h && !body)
      body = reinterpret_cast<SdkBody>(GetProcAddress(h, symbol.c_str()));
#else
  for (const char* module : {"librexkernel.so", "librexkernelrd.so", "librexkerneld.so", "librexkernel.dylib",
                             "librexkernelrd.dylib", "librexkerneld.dylib"})
    if (void* h = dlopen(module, RTLD_NOW | RTLD_NOLOAD); h && !body)
      body = reinterpret_cast<SdkBody>(dlsym(h, symbol.c_str()));
#endif
  if (!body) REXLOG_ERROR("[pc] the SDK has no export {}", symbol);
  found.emplace_back(name, body);
  return body;
}

// Runs the SDK's body of `name` on these registers; its result is left in r3.
inline void CallSdk(const char* name, PPCContext& ctx, uint8_t* base) {
  if (SdkBody body = SdkExport(name)) body(ctx, base);
}

// Completes an XOVERLAPPED at once (SDK 0.12 keeps its own helper private): extended error and length
// first, then the result, then its event is signaled. A completion routine is not queued.
inline void CompleteOverlapped(PPCContext& ctx, uint8_t* base, uint32_t overlapped, uint32_t result,
                               uint32_t length = 0) {
  if (!overlapped) return;
  auto store = [&](uint32_t offset, uint32_t value) {
    value = (value >> 24) | ((value >> 8) & 0xFF00u) | ((value << 8) & 0xFF0000u) | (value << 24);
    *reinterpret_cast<volatile uint32_t*>(base + overlapped + offset) = value;
  };
  store(24, 0);      // extended_error
  store(4, length);  // length
  store(0, result);  // result
  const uint8_t* e = base + overlapped + 12;
  const uint32_t event = (uint32_t(e[0]) << 24) | (uint32_t(e[1]) << 16) | (uint32_t(e[2]) << 8) | e[3];
  if (event) {
    PPCContext call = ctx;
    call.r3.u64 = event;
    call.r4.u64 = 0;
    CallSdk("NtSetEvent", call, base);
  }
}

}  // namespace pcsdk
