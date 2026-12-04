// The SDK 0.12 app of this port: native graphics through hooks of the game's Direct3D calls
// (shared/src/native) and the shared title app (native_gpu/native_port_app.h). The game code is the DLL
// module of the manifest; it reaches the driver through the exports below.
#pragma once
#include "native_systems.h"
#define PORT_GRAPHICS_DRIVER native_d3d::GraphicsDriver
#define PORT_SCRIPT_INPUT_ENV "WC2010_INPUT"
#include "native_gpu/native_port_app.h"

NATIVE_D3D_DEFINE_EXPORTS()
