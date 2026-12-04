// The SDK 0.12 graphics driver of the ports that draw through hooks of the game's Direct3D calls
// (d3d_hooks.cpp), and the XMA register window of their native audio (native_audio.cpp).
//
// GraphicsDriver replaces GPU emulation with OS-level services only:
//  - guest interrupt delivery: 60 Hz vblank (the PC settings' guest refresh) plus the "GPU callback"
//    interrupts the game's D3D library requests at the end of a frame or for fences, raised from a
//    thread the SDK started (IGuestInterrupts::StartHostThread);
//  - the GPU register block (0x7FC80000): register stores are kept, loads return them, and the display
//    status register reads "vblank" so the game's interrupt handler takes the vblank path.
// Rendering is done by the D3D11 renderer in the game code; nothing here runs GPU command buffers.
//
// AudioRegisters owns the XMA register block (0x7FEA0000, rex::ppc::AttachMMIO): it keeps the registers
// the game reads (context array address, a rotating "current context") and forwards Kick / Lock / Clear
// to the native XMA engine (native_audio.cpp). Output goes to XAudio2 from the game code.
//
// The app (in the executable) creates both; the game code, which may live in a DLL module, reaches them
// through PortNativeGraphics() / PortNativeAudio(), exported by the executable (Get() below).
#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <mutex>
#include <string_view>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include <rex/gpu/xenos_graphics_driver.h>
#include <rex/kernel/heap.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/log_category.h>
#include <rex/ppc/mmio.h>

#include "pc_settings.h"

namespace native_d3d {

class GraphicsDriver;
class AudioRegisters;

namespace detail {
// The objects the executable created (null in the DLL module, which asks the executable).
inline std::atomic<GraphicsDriver*> g_graphics{nullptr};
inline std::atomic<AudioRegisters*> g_audio{nullptr};

template <typename T>
T* FromExecutable(const char* symbol) {
  using Getter = T* (*)();
#ifdef _WIN32
  auto getter = reinterpret_cast<Getter>(GetProcAddress(GetModuleHandleW(nullptr), symbol));
#else
  auto getter = reinterpret_cast<Getter>(dlsym(RTLD_DEFAULT, symbol));
#endif
  return getter ? getter() : nullptr;
}

inline rex::kernel::GuestAddressSpace* Memory() {
  return static_cast<rex::kernel::GuestAddressSpace*>(&REX_RUNTIME()->GetGuestHeap());
}
inline uint32_t Swap(uint32_t v) {
  return (v >> 24) | ((v >> 8) & 0xFF00u) | ((v << 8) & 0xFF0000u) | (v << 24);
}
}  // namespace detail

class AudioRegisters {
 public:
  static constexpr uint32_t kContextCount = 320;
  static constexpr uint32_t kContextSize = 64;

  // Native XMA engine entry points, installed by the game code.
  struct Handlers {
    void (*kick)(uint32_t context_index) = nullptr;
    void (*lock)(uint32_t context_index) = nullptr;
    void (*clear)(uint32_t context_index) = nullptr;
  };

  static AudioRegisters* Get() {
    if (auto* a = detail::g_audio.load()) return a;
    return detail::FromExecutable<AudioRegisters>("PortNativeAudio");
  }

  bool Setup() {
    auto* memory = detail::Memory();
    contexts_virtual_ = memory->SystemHeapAlloc(kContextCount * kContextSize, 256, rex::kernel::kSystemHeapPhysical);
    if (!contexts_virtual_) return false;
    std::memset(memory->TranslateVirtual<uint8_t*>(contexts_virtual_), 0, kContextCount * kContextSize);
    contexts_physical_ = memory->GetPhysicalAddress(contexts_virtual_);
    registers_.fill(0);
    registers_[0x600] = contexts_physical_;  // ContextArrayAddress
    Attach();
    REXLOG_INFO("native audio: XMA context array at {:08X} (physical {:08X})", contexts_virtual_, contexts_physical_);
    return true;
  }
  void Shutdown() { rex::ppc::DetachMMIO(rex::ppc::MMIOBlock::kAPU, this); }

  // SDK 0.12 routes the block to one recipient, the last one attached. The SDK's own XMA decoder attaches
  // it when guest audio starts in TitleRuntime::Launch, after the graphics driver's AttachTitle, so the
  // native engine attaches again when the game creates its first XMA context.
  void Attach() { rex::ppc::AttachMMIO(rex::ppc::MMIOBlock::kAPU, {this, ReadThunk, WriteThunk}); }

  void SetHandlers(const Handlers& handlers) {
    kick_.store(handlers.kick);
    lock_.store(handlers.lock);
    clear_.store(handlers.clear);
  }
  uint32_t contexts_virtual() const { return contexts_virtual_; }
  uint32_t contexts_physical() const { return contexts_physical_; }

 private:
  static uint32_t ReadThunk(void* self, uint32_t addr) { return static_cast<AudioRegisters*>(self)->Read(addr); }
  static void WriteThunk(void* self, uint32_t addr, uint32_t value) {
    static_cast<AudioRegisters*>(self)->Write(addr, value);
  }

  uint32_t Read(uint32_t addr) {
    const uint32_t r = (addr & 0xFFFF) / 4;
    if (r >= registers_.size()) return 0;
    if (r == 0x606) {
      // CurrentContextIndex: rotate so the game's lock code never sees a stuck context.
      registers_[0x606] = next_context_;
      next_context_ = (next_context_ + 1) % kContextCount;
    }
    return detail::Swap(registers_[r]);
  }

  void Write(uint32_t addr, uint32_t value) {
    const uint32_t r = (addr & 0xFFFF) / 4;
    value = detail::Swap(value);
    if (r >= registers_.size()) return;
    registers_[r] = value;
    auto dispatch = [&](uint32_t first, std::atomic<void (*)(uint32_t)>& handler) {
      auto* fn = handler.load();
      const uint32_t base_index = (r - first) * 32;
      for (uint32_t bit = 0; bit < 32 && value; ++bit, value >>= 1)
        if ((value & 1) && fn && base_index + bit < kContextCount) fn(base_index + bit);
    };
    if (r >= 0x650 && r < 0x65A) dispatch(0x650, kick_);
    else if (r >= 0x690 && r < 0x69A) dispatch(0x690, lock_);
    else if (r >= 0x6A0 && r < 0x6AA) dispatch(0x6A0, clear_);
  }

  uint32_t contexts_virtual_ = 0, contexts_physical_ = 0;
  std::array<uint32_t, 0x4000> registers_{};
  uint32_t next_context_ = 0;
  std::atomic<void (*)(uint32_t)> kick_{nullptr}, lock_{nullptr}, clear_{nullptr};
};

class GraphicsDriver final : public rex::gpu::IXenosGraphicsDriver {
 public:
  // Returns the active native graphics driver, or nullptr if the title uses another one.
  static GraphicsDriver* Get() {
    if (auto* g = detail::g_graphics.load()) return g;
    return detail::FromExecutable<GraphicsDriver>("PortNativeGraphics");
  }

  GraphicsDriver() { detail::g_graphics.store(this); }
  ~GraphicsDriver() override {
    DetachTitle();
    GraphicsDriver* self = this;
    detail::g_graphics.compare_exchange_strong(self, nullptr);
  }

  std::string_view GetName() const override { return "native"; }
  rex::Result<void> Initialize(rex::IDriverContext&) override { return rex::Ok(); }
  void Shutdown() override { DetachTitle(); }

  rex::Result<void> AttachTitle(const rex::TitleInfo&, rex::IPhysicalMemory& physical,
                                rex::IPhysicalWriteWatch& watch, rex::IGuestInterrupts& interrupts) override {
    interrupts_ = &interrupts;
    // The SDK's own mapping of guest physical memory: writes through it bypass the protection of the CPU
    // views (0xA0000000, 0xC0000000, 0xE0000000) and the write watches.
    auto span = physical.GetWritablePhysicalSpan({0, 0x20000000u});
    if (!span) return rex::Err(span.error());
    physical_base_ = reinterpret_cast<uint8_t*>(span->data());
    watch_ = &watch;
    registers_.fill(0);
    // Display controller status read by the game's interrupt handler: bit 0 set means "vblank".
    registers_[0x6544 / 4] = 1;
    if (!audio_.Setup()) return rex::Err(rex::ErrorCategory::kRuntime, "no memory for the XMA contexts");
    detail::g_audio.store(&audio_);
    running_ = true;
    auto started = interrupts.StartHostThread("Native Interrupts", [this](std::stop_token stop) { InterruptLoop(stop); });
    if (!started) return rex::Err(started.error());
    thread_ = std::move(*started);
    return rex::Ok();
  }

  void DetachTitle() override {
    if (!running_.exchange(false)) return;
    wake_.notify_all();
    thread_ = {};  // stops and joins the thread
    detail::g_audio.store(nullptr);
    audio_.Shutdown();
    interrupts_ = nullptr;
    watch_ = nullptr;
  }

  void InitializeRingBuffer(uint32_t, uint32_t) override {}
  void EnableReadPointerWriteBack(uint32_t ptr, uint32_t) override { read_pointer_writeback_ = ptr; }
  uint32_t ReadRegister(uint32_t index) override { return index < registers_.size() ? registers_[index] : 0; }
  void WriteRegister(uint32_t index, uint32_t value) override {
    if (index < registers_.size()) registers_[index] = value;
  }
  // No SDK presenter waits on frames here; sleep like an idle GPU.
  rex::gpu::FrameStatus WaitForFrame(uint32_t timeout_ms) override {
    std::this_thread::sleep_for(std::chrono::milliseconds(timeout_ms));
    return {};
  }
  void ResizeSurface(uint32_t, uint32_t) override {}
  bool BeginPresent() override { return false; }
  void EndPresent() override {}
  void RenderOverlays(ImDrawData&) override {}

  // --- Called from the game code -----------------------------------------------------------------

  // The D3D library asked for a CP interrupt that runs `function(argument)` once the GPU reaches this
  // point. Rendering is synchronous, so it is delivered right away from the interrupt thread (never
  // from inside the D3D call that requested it).
  void QueueGpuCallback(uint32_t status_block, uint32_t function, uint32_t argument) {
    {
      std::lock_guard lock(mutex_);
      callbacks_.push_back({status_block, function, argument});
    }
    wake_.notify_all();
  }

  // Ring read pointer as the D3D library expects the GPU to report it.
  void ReportReadPointer(uint32_t read_index) {
    if (!read_pointer_writeback_) return;
    auto* p = detail::Memory()->TranslatePhysical<uint32_t*>(read_pointer_writeback_);
    *p = detail::Swap(read_index);
  }

  // Called from the interrupt thread every millisecond (the game code publishes GPU completion there
  // once the D3D library's command-buffer workers are idle).
  void SetCompletionPoller(void (*poller)(void*), void* context) {
    poller_context_ = context;
    poller_.store(poller);
  }

  AudioRegisters* audio() { return &audio_; }
  // CPU writes to guest physical pages (the renderer's caches); null before the title is attached.
  rex::IPhysicalWriteWatch* write_watch() { return watch_; }
  // Guest physical memory through a mapping the CPU views' protection does not cover.
  uint8_t* physical_base() { return physical_base_; }
  // A host thread that may call into the title (the audio driver's mixer callbacks).
  rex::Result<rex::ScopeGuard> StartHostThread(std::string_view name, rex::MoveOnlyFunction<void(std::stop_token)> fn) {
    if (!interrupts_) return rex::Err<rex::ScopeGuard>(rex::ErrorCategory::kRuntime, "title not attached");
    return interrupts_->StartHostThread(name, std::move(fn));
  }
  uint64_t vblank_count() const { return vblank_count_.load(); }

 private:
  struct PendingCallback {
    uint32_t status_block, function, argument;
  };

  void Raise(uint32_t source) {
    auto result = interrupts_->RaiseGraphicsInterrupt(source, 2);
    static std::atomic<int> failures{0};
    if (!result && failures.fetch_add(1) < 4)
      REXLOG_ERROR("native graphics: interrupt {} not raised: {}", source, result.error().message);
  }

  void InterruptLoop(std::stop_token stop) {
    using clock = std::chrono::steady_clock;
    auto next_vblank = clock::now();
    while (running_ && !stop.stop_requested()) {
      std::deque<PendingCallback> callbacks;
      {
        std::unique_lock lock(mutex_);
        auto deadline = std::min(next_vblank, clock::now() + std::chrono::milliseconds(1));
        wake_.wait_until(lock, deadline, [this] { return !callbacks_.empty() || !running_; });
        callbacks.swap(callbacks_);
      }
      for (const auto& cb : callbacks) {
        // What the CP did before raising the interrupt: publish function/argument in the D3D status
        // block (+0x10/+0x14), which the game's handler consumes for source 1.
        auto* block = detail::Memory()->TranslateVirtual<uint32_t*>(cb.status_block);
        block[4] = detail::Swap(cb.function);
        block[5] = detail::Swap(cb.argument);
        Raise(1);
      }
      if (auto* poller = poller_.load()) poller(poller_context_);
      if (clock::now() >= next_vblank) {
        ++vblank_count_;
        Raise(0);
        next_vblank += std::chrono::nanoseconds(int64_t(1e9 / pcs::GuestRefreshHz()));  // live setting
        if (clock::now() > next_vblank + std::chrono::milliseconds(100)) next_vblank = clock::now();
      }
    }
  }

  rex::IGuestInterrupts* interrupts_ = nullptr;
  rex::IPhysicalWriteWatch* watch_ = nullptr;
  uint8_t* physical_base_ = nullptr;
  rex::ScopeGuard thread_;
  std::atomic<bool> running_{false};
  std::mutex mutex_;
  std::condition_variable wake_;
  std::deque<PendingCallback> callbacks_;
  std::array<uint32_t, 0x4000> registers_{};
  uint32_t read_pointer_writeback_ = 0;
  std::atomic<uint64_t> vblank_count_{0};
  std::atomic<void (*)(void*)> poller_{nullptr};
  void* poller_context_ = nullptr;
  AudioRegisters audio_;
};

}  // namespace native_d3d

// The executable's copies, for the game code in a DLL module (define once, in the app's translation unit).
#define NATIVE_D3D_DEFINE_EXPORTS()                                                                       \
  extern "C" REX_NATIVE_EXPORT native_d3d::GraphicsDriver* PortNativeGraphics() {                        \
    return native_d3d::detail::g_graphics.load();                                                         \
  }                                                                                                       \
  extern "C" REX_NATIVE_EXPORT native_d3d::AudioRegisters* PortNativeAudio() { return native_d3d::detail::g_audio.load(); }
#ifdef _WIN32
#define REX_NATIVE_EXPORT __declspec(dllexport)
#else
#define REX_NATIVE_EXPORT __attribute__((visibility("default")))
#endif
