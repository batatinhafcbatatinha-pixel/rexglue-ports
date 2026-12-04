#pragma once
#include <rex/gpu/xenos_graphics_driver.h>
#include "native_audio/audio_system.h"

namespace fs3gfx {
// The SDK owns registers and interrupt registration; drawing stays in the API hooks.
class NativeGraphicsSystem final : public rex::gpu::IXenosGraphicsDriver {
 public:
  NativeGraphicsSystem();
  ~NativeGraphicsSystem() override;
  std::string_view GetName() const override { return "native"; }
  rex::Result<void> Initialize(rex::IDriverContext&) override;
  void Shutdown() override;
  rex::Result<void> AttachTitle(const rex::TitleInfo&, rex::IPhysicalMemory&,
      rex::IPhysicalWriteWatch&, rex::IGuestInterrupts&) override;
  void DetachTitle() override;
  void InitializeRingBuffer(uint32_t, uint32_t) override {}
  void EnableReadPointerWriteBack(uint32_t, uint32_t) override {}
  uint32_t ReadRegister(uint32_t index) override;
  void WriteRegister(uint32_t, uint32_t) override {}
  rex::gpu::FrameStatus WaitForFrame(uint32_t timeout_ms) override;
  void ResizeSurface(uint32_t, uint32_t) override {}
  bool BeginPresent() override { return false; }
  void EndPresent() override {}
  void RenderOverlays(ImDrawData&) override {}
  void DispatchInterrupt(uint32_t source, uint32_t cpu);
 private:
  rex::IGuestInterrupts* interrupts_ = nullptr;
  rex::ScopeGuard vblank_;
  std::unique_ptr<fs3audio::NativeAudioSystem> audio_;
  rex::VideoMode mode_;
};
NativeGraphicsSystem* GraphicsSystem();
}
