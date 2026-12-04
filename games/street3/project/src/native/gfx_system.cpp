#include "gfx_system.h"
#include "renderer.h"
#include "pc_settings.h"
#include <algorithm>
#include <chrono>
#include <thread>
#include <rex/kernel/title_runtime.h>
#include <rex/kernel/heap.h>
#include <rex/logging/log_category.h>
#include <rex/ppc/hook.h>

namespace fs3gfx {
namespace { NativeGraphicsSystem* g_system = nullptr; }
NativeGraphicsSystem* GraphicsSystem() { return g_system; }
NativeGraphicsSystem::NativeGraphicsSystem() { g_system = this; }
NativeGraphicsSystem::~NativeGraphicsSystem() { Shutdown(); g_system = nullptr; }
rex::Result<void> NativeGraphicsSystem::Initialize(rex::IDriverContext&) {
  if (!Renderer::Get().Initialize())
    return rex::Err(rex::ErrorCategory::kGraphics, "Native renderer initialization failed");
  return rex::Ok();
}
rex::Result<void> NativeGraphicsSystem::AttachTitle(const rex::TitleInfo& info,
    rex::IPhysicalMemory&, rex::IPhysicalWriteWatch&, rex::IGuestInterrupts& interrupts) {
  mode_ = info.video_mode;
  interrupts_ = &interrupts;
  auto& title = *REX_RUNTIME();
  auto* memory = static_cast<rex::kernel::GuestAddressSpace*>(&title.GetGuestHeap());
  Renderer::Get().AttachMemory(memory);
  audio_ = std::make_unique<fs3audio::NativeAudioSystem>(memory);
  REX_TRY_VOID(audio_->Setup(interrupts));
  REX_TRY(thread, interrupts.StartHostThread("Native VBlank", [this](std::stop_token stop) {
    auto next = std::chrono::steady_clock::now();
    while (!stop.stop_requested()) {
      auto period = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
          std::chrono::duration<double>(1.0 / pcs::GuestRefreshHz()));
      auto now = std::chrono::steady_clock::now();
      if (now >= next) {
        DispatchInterrupt(0, 2);
        next += period;
        if (now - next > period * 4) next = now + period;
      } else std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
  }));
  vblank_ = std::move(thread);
  return rex::Ok();
}
void NativeGraphicsSystem::DetachTitle() {
  vblank_ = {};
  audio_.reset();
  Renderer::Get().Shutdown();
  interrupts_ = nullptr;
}
void NativeGraphicsSystem::Shutdown() { DetachTitle(); }
void NativeGraphicsSystem::DispatchInterrupt(uint32_t source, uint32_t cpu) {
  if (interrupts_) (void)interrupts_->RaiseGraphicsInterrupt(source, cpu);
}
uint32_t NativeGraphicsSystem::ReadRegister(uint32_t r) {
  switch (r) {
    case 0x0F00: return 0x08100748;
    case 0x0F01: return 0x0000200E;
    case 0x194C: return std::min(mode_.height, 0xFFFu);
    case 0x1951: return 1;
    case 0x1961: return (std::min(mode_.width, 0xFFFu) << 16) | std::min(mode_.height, 0xFFFu);
    default: return 0;
  }
}
rex::gpu::FrameStatus NativeGraphicsSystem::WaitForFrame(uint32_t timeout_ms) {
  std::this_thread::sleep_for(std::chrono::milliseconds(timeout_ms));
  return {};
}
}

// Keep the kernel's interrupt registration and capture the native device alongside it.
REX_IMPORT(__imp__VdSetGraphicsInterruptCallback, RegisterGraphicsInterrupt, void(uint32_t, uint32_t));
REX_HOOK_RAW(__imp__VdSetGraphicsInterruptCallback) {
  const uint32_t device = ctx.r4.u32;
  RegisterGraphicsInterrupt(ctx.r3.u32, device);
  fs3gfx::Renderer::Get().SetGuestDevice(device);
  if (device) fs3gfx::Renderer::Get().EnableGpulessMode(base, device);
}
