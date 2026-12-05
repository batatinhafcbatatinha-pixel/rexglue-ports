// The title app (SDK 0.12) of the ports that draw with native_gpu. Graphics: no GPU emulation; the game's
// Direct3D calls are served by the native D3D11 renderer, whose driver (gpu_driver.h) also starts the native
// audio system (no APU model). The game's port_app.h defines PORT_SCRIPT_INPUT_ENV before including this:
// <that variable>=<file> adds a scripted pad for tests (script_input.h) beside the real ones.
// A port with another graphics driver (the D3D-hook ports, native/native_systems.h) includes that driver's
// header and defines PORT_GRAPHICS_DRIVER to its type first.
#pragma once
#ifndef PORT_SCRIPT_INPUT_ENV
#error define PORT_SCRIPT_INPUT_ENV before including native_port_app.h
#endif
#include <cstdlib>
#include <filesystem>
#include <rex/app/title_app.h>
#include <rex/driver_module.h>
#include <rex/platform/file.h>
#ifndef PORT_GRAPHICS_DRIVER
#include "native_gpu/gpu_driver.h"
#define PORT_GRAPHICS_DRIVER native_gpu_driver::NativeGpuDriver
#endif
#include "pc_game_info.h"
#include "pc_settings.h"
#include "script_input.h"

class NativeModule final : public rex::IModule, public rex::IDriverModule {
 public:
  REX_MODULE_SERVES(rex::IDriverModule)
  std::string_view GetName() const override { return "port-native"; }
  rex::Result<void> Connect(rex::IInterfaceFactory&) override { return rex::Ok(); }
  void Disconnect() override {}
  rex::Result<void> Init() override { return rex::Ok(); }
  void Shutdown() override {}
  rex::IInterface* QueryInterface(std::string_view name, uint32_t version) override {
    return rex::FindModuleInterface<rex::IDriverModule>(*this, name, version);
  }
  std::span<const rex::DriverRegistration> GetDrivers() const override {
    static const rex::DriverRegistration drivers[] = {
      {rex::DriverType::kGraphics, "native", rex::GraphicsFamily::kXenos,
       []() -> std::unique_ptr<rex::IDriver> { return std::make_unique<PORT_GRAPHICS_DRIVER>(); }},
      {rex::DriverType::kInput, "script", rex::GraphicsFamily::kNone,
       []() -> std::unique_ptr<rex::IDriver> {
         const char* path = std::getenv(PORT_SCRIPT_INPUT_ENV);
         return std::make_unique<ScriptInputDriver>(path ? path : "");
       }}
    };
    return drivers;
  }
};

class PortApp final : public rex::app::TitleApp {
 public:
  PortApp() : TitleApp("port", kPPCImageConfig) {}
 protected:
  rex::AppSysRequirements GetRequirements() const override {
    return {rex::GraphicsFamily::kXenos, false, true, true};
  }
  void OnRegisterModules(std::vector<rex::IModule*>& modules) override { modules.push_back(&native_); }
  rex::Result<void> OnConfigure(rex::SettingsRegistry& settings) override {
    // In-game PC settings (F1): window size/mode from the game's -pc.ini.
    pcs::Configure(PcGameInfo());
#ifdef PORT_REGISTER_SETTINGS
    // The game's own settings (its port_app.h names the function).
    REX_TRY_VOID(PORT_REGISTER_SETTINGS(settings));
#endif
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "gpu.driver", "native"));
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "apu.driver", "none"));
    if (const char* path = std::getenv(PORT_SCRIPT_INPUT_ENV); path && *path) {
      REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "hid.drivers", "sdl3,script"));
      // The scripted pad plays as user 0, the only signed-in profile: since SDK 0.12 a pad takes the
      // next free user, so with a real pad on slot 0 the script would play as user 1 and the game
      // stops at its sign-in prompt.
      REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "hid.shared_pads", "true"));
    }
    // The game's files in a "game" folder beside the executable, as the launcher installs them;
    // --game_data_root (a later layer) still wins.
    std::error_code ec;
    const auto installed = rex::platform::GetExecutableFolder() / "game";
    if (std::filesystem::is_regular_file(installed / "default.xex", ec))
      REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "title.game_root", installed.string()));
    return rex::Ok();
  }
 private:
  NativeModule native_;
};
