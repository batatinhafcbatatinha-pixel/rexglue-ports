#pragma once
#include <rex/result.h>
namespace rex { class SettingsRegistry; }
// debug_peek.cpp: DORITOS_PEEK=<dir> starts the guest memory reader (debug only).
rex::Result<void> StartDebugPeek(rex::SettingsRegistry& settings);
#define PORT_SCRIPT_INPUT_ENV "DORITOS_INPUT"
#define PORT_REGISTER_SETTINGS StartDebugPeek
#include "native_gpu/native_port_app.h"
