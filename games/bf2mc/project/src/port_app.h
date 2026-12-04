#pragma once
#include <rex/result.h>
namespace rex { class SettingsRegistry; }
rex::Result<void> RegisterInputSettings(rex::SettingsRegistry& settings);  // input_remap.cpp
#define PORT_SCRIPT_INPUT_ENV "BF2_INPUT"
#define PORT_REGISTER_SETTINGS RegisterInputSettings
#include "native_gpu/native_port_app.h"
