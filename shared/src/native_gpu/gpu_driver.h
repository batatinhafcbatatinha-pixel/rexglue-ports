// The graphics driver of the ports that draw with native_gpu (SDK 0.12). The SDK owns the GPU register
// range and the interrupt registration; this driver answers the display registers the game's Direct3D
// library reads, hands gpu_hooks.cpp the IGuestInterrupts its vblank thread raises, and starts the
// native audio system (no APU model). Drawing stays in the API hooks of gpu_hooks.cpp.
#pragma once

#include <chrono>
#include <memory>
#include <thread>
#include <string_view>

#include <rex/gpu/xenos_graphics_driver.h>
#include <rex/kernel/heap.h>
#include <rex/kernel/title_runtime.h>

#include "native_audio/audio_system.h"
#include "native_gpu.h"

namespace native_gpu_driver {

#if PORT_GAME == PORT_GAME_BF2MC
namespace gpu = bf2n;
namespace audio = bf2audio;
#else /* madagascar3 doritos */
namespace gpu = m3gpu;
namespace audio = m3audio;
#endif /* PORT_GAME */

class NativeGpuDriver final : public rex::gpu::IXenosGraphicsDriver {
 public:
  ~NativeGpuDriver() override { DetachTitle(); }
  std::string_view GetName() const override { return "native"; }
  rex::Result<void> Initialize(rex::IDriverContext&) override { return rex::Ok(); }
  void Shutdown() override { DetachTitle(); }
  rex::Result<void> AttachTitle(const rex::TitleInfo&, rex::IPhysicalMemory&, rex::IPhysicalWriteWatch&,
                                rex::IGuestInterrupts& interrupts) override {
    gpu::NativeGpuAttach(&interrupts);
    auto* memory = static_cast<rex::kernel::GuestAddressSpace*>(&REX_RUNTIME()->GetGuestHeap());
    audio_ = std::make_unique<audio::NativeAudioSystem>(memory);
    return audio_->Setup(interrupts);
  }
  void DetachTitle() override {
    gpu::NativeGpuDetach();
    audio_.reset();
  }
  void InitializeRingBuffer(uint32_t, uint32_t) override {}
  void EnableReadPointerWriteBack(uint32_t, uint32_t) override {}
  uint32_t ReadRegister(uint32_t index) override { return gpu::NativeGpuReadRegister(index); }
  void WriteRegister(uint32_t index, uint32_t value) override { gpu::NativeGpuWriteRegister(index, value); }
  // No SDK presenter waits on frames here; sleep like an idle GPU (as the street3 driver does).
  rex::gpu::FrameStatus WaitForFrame(uint32_t timeout_ms) override {
    std::this_thread::sleep_for(std::chrono::milliseconds(timeout_ms));
    return {};
  }
  void ResizeSurface(uint32_t, uint32_t) override {}
  bool BeginPresent() override { return false; }
  void EndPresent() override {}
  void RenderOverlays(ImDrawData&) override {}

 private:
  std::unique_ptr<audio::NativeAudioSystem> audio_;
};

}  // namespace native_gpu_driver
