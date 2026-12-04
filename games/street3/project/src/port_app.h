#pragma once
#include <rex/app/title_app.h>
#include <rex/driver_module.h>
#include <rex/hid/input_system.h>
#include <rex/platform/file.h>
#include <filesystem>
#include "pc_game_info.h"
#include "native/gfx_system.h"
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
       []() -> std::unique_ptr<rex::IDriver> { return std::make_unique<fs3gfx::NativeGraphicsSystem>(); }},
      {rex::DriverType::kInput, "script", rex::GraphicsFamily::kNone,
       []() -> std::unique_ptr<rex::IDriver> {
         const char* path = std::getenv("FS3_INPUT");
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
    pcs::Configure(PcGameInfo());
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "gpu.driver", "native"));
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "apu.driver", "none"));
    // The game's files in a "game" folder beside the executable, as the launcher installs them;
    // --game_data_root (a later layer) still wins.
    std::error_code ec;
    const auto installed = rex::platform::GetExecutableFolder() / "game";
    if (std::filesystem::is_regular_file(installed / "default.xex", ec))
      REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "title.game_root", installed.string()));
    if (const char* path = std::getenv("FS3_INPUT"); path && *path)
      REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "hid.drivers", "sdl3,script"));
    return rex::Ok();
  }
 private:
  NativeModule native_;
};
