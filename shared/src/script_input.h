#include "port_game.h"
#if PORT_GAME == PORT_GAME_STREET3
// Scripted pad for automated tests. Set FS3_INPUT=<file>; each line is
#elif PORT_GAME == PORT_GAME_COPA2014
// Scripted pad for automated tests. Set COPA_INPUT=<file>; each line is
#elif PORT_GAME == PORT_GAME_BF2MC
// Scripted pad for automated tests. Set BF2_INPUT=<file>; each line is
#elif PORT_GAME == PORT_GAME_MADAGASCAR3
// Scripted pad for automated tests. Set MADAGASCAR3_INPUT=<file>; each line is
#elif PORT_GAME == PORT_GAME_DORITOS
// Scripted pad for automated tests. Set DORITOS_INPUT=<file>; each line is
#elif PORT_GAME == PORT_GAME_WC2010
// Scripted pad for automated tests. Set WC2010_INPUT=<file>; each line is
#else /* street4 */
// Scripted pad for automated tests. Set FS4_INPUT=<file>; each line is
#endif /* PORT_GAME */
//   <seconds> <BUTTON[+BUTTON...]> [hold_ms]
// with seconds measured from driver setup. Buttons: A B X Y START BACK UP DOWN
// LEFT RIGHT LB RB LT RT LS RS, or stick axes LX=<-1..1> LY=<-1..1>.
// The file is re-read when it grows, so lines can be appended while running.
// Lines starting with '#' are ignored.

#pragma once

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include <rex/hid/input_driver.h>
#include <rex/logging/log_category.h>


class ScriptInputDriver final : public rex::hid::IInputDriver {
 public:
  explicit ScriptInputDriver(std::string path)
      : path_(std::move(path)) {}

  rex::Result<void> Initialize(rex::IDriverContext&) override {
    start_ = std::chrono::steady_clock::now();
    REXLOG_INFO("script input: {}", path_);
    return rex::Ok();
  }

  std::string_view GetName() const override { return "script"; }
  void Shutdown() override {}
  uint64_t GetDeviceRevision() const override { return 1; }
  void EnumerateDevices(std::vector<rex::hid::PadDevice>& out) override {
    out.clear();
    out.push_back({kId, "Script pad"});
  }
  rex::Result<rex::hid::PadState> GetDeviceState(rex::hid::PadDeviceID id) override {
    if (id != kId) return rex::Err<rex::hid::PadState>(rex::ErrorCategory::kNotFound, "Unknown pad");
    rex::hid::PadState state;
    Current(&state);
    return state;
  }
  void Current(rex::hid::PadState* out) {
    Reload();
    double now = std::chrono::duration<double>(std::chrono::steady_clock::now() - start_).count();
    uint16_t buttons = 0;
    uint8_t lt = 0, rt = 0;
    int16_t lx = 0, ly = 0;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      for (const auto& e : events_) {
        if (now < e.t || now >= e.t + e.hold) continue;
        buttons |= e.buttons;
        if (e.lt) lt = 255;
        if (e.rt) rt = 255;
        if (e.has_lx) lx = e.lx;
        if (e.has_ly) ly = e.ly;
      }
    }
    std::memset(out, 0, sizeof(*out));
    out->buttons = buttons;
    out->left_trigger = lt;
    out->right_trigger = rt;
    out->thumb_lx = lx;
    out->thumb_ly = ly;
  }

  rex::Result<rex::hid::PadCapabilities> GetDeviceCapabilities(rex::hid::PadDeviceID id) override {
    if (id != kId) return rex::Err<rex::hid::PadCapabilities>(rex::ErrorCategory::kNotFound, "Unknown pad");
    rex::hid::PadCapabilities caps;
    caps.supported = {0xF3FF, 255, 255, -64, -64, -64, -64};
    return caps;
  }
  rex::Result<void> SetDeviceVibration(rex::hid::PadDeviceID, const rex::hid::PadVibration&) override {
    return rex::Ok();
  }
  // InputSystem generates keystrokes from these pad levels.
 private:
  static constexpr rex::hid::PadDeviceID kId{0x5C21F7};

  struct Event {
    double t = 0, hold = 0.12;
    uint16_t buttons = 0;
    bool lt = false, rt = false, has_lx = false, has_ly = false;
    int16_t lx = 0, ly = 0;
  };

  // The game polls the pad thousands of times a second: look at the file 4 times a second.
  std::chrono::steady_clock::time_point next_check_{};

  void Reload() {
    auto now = std::chrono::steady_clock::now();
    if (now < next_check_) return;
    next_check_ = now + std::chrono::milliseconds(250);
    std::error_code ec;
    auto size = std::filesystem::file_size(path_, ec);
    if (ec || size == loaded_size_) return;
    std::ifstream f(path_);
    std::vector<Event> events;
    std::string line;
    while (std::getline(f, line)) {
      if (line.empty() || line[0] == '#') continue;
      std::istringstream ss(line);
      Event e;
      std::string keys;
      double hold_ms = 120;
      if (!(ss >> e.t >> keys)) continue;
      ss >> hold_ms;
      e.hold = hold_ms / 1000.0;
      std::istringstream ks(keys);
      std::string k;
      while (std::getline(ks, k, '+')) Apply(e, k);
      events.push_back(e);
    }
    std::lock_guard<std::mutex> lock(mutex_);
#if PORT_GAME == PORT_GAME_STREET3
    REXLOG_INFO("script input: {} events loaded", events.size());
#else /* street4 copa2014 bf2mc madagascar3 doritos wc2010 */
#endif /* PORT_GAME */
    events_ = std::move(events);
    loaded_size_ = size;
  }

  static void Apply(Event& e, const std::string& k) {
    using namespace rex::hid;
    if (k.rfind("LX=", 0) == 0 || k.rfind("LY=", 0) == 0) {
      double v = std::clamp(std::atof(k.c_str() + 3), -1.0, 1.0);
      int16_t s = (int16_t)(v * 32767);
      if (k[1] == 'X') { e.lx = s; e.has_lx = true; } else { e.ly = s; e.has_ly = true; }
      return;
    }
    static const struct { const char* name; uint16_t bit; } kMap[] = {
        {"A", kPadA}, {"B", kPadB}, {"X", kPadX},
        {"Y", kPadY}, {"START", kPadStart},
        {"BACK", kPadBack}, {"UP", kPadDPadUp},
        {"DOWN", kPadDPadDown}, {"LEFT", kPadDPadLeft},
        {"RIGHT", kPadDPadRight}, {"LB", kPadLeftShoulder},
        {"RB", kPadRightShoulder}, {"LS", kPadLeftThumb},
        {"RS", kPadRightThumb}};
    if (k == "LT") { e.lt = true; return; }
    if (k == "RT") { e.rt = true; return; }
    for (const auto& m : kMap)
      if (k == m.name) e.buttons |= m.bit;
  }

  // VK_PAD_* by bit of X_INPUT_GAMEPAD::buttons, then LT/RT
  static constexpr uint16_t kVk[18] = {0x5810, 0x5811, 0x5812, 0x5813, 0x5814, 0x5815,
                                       0x5816, 0x5817, 0x5805, 0x5804, 0,      0,
                                       0x5800, 0x5801, 0x5802, 0x5803, 0x5806, 0x5807};
  uint32_t last_keys_ = 0;
  std::string path_;
  std::chrono::steady_clock::time_point start_;
  std::mutex mutex_;
  std::vector<Event> events_;
  uintmax_t loaded_size_ = UINTMAX_MAX;
  uint32_t packet_ = 0;
};
