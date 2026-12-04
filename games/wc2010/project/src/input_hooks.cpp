// Serializes the XAM input exports. The SDK's InputSystem has no lock: every GetState/GetCapabilities/SetState/
// GetKeystroke rebuilds its device vectors (RefreshDevices), and the game calls them from several threads at once.
// Two threads in RefreshDevices freed the same vector (06/11: AV in std::_Destroy_range<DeviceInfo>, and a freed
// XObject reused by a device name string, "Xbox 360", read by KeWaitForMultipleObjects).
// Wc2010InputLock is a named recursive mutex, so the PC settings code (pc_settings.cpp) shares it.
// The SDK's own body of each export is reached through pcsdk::CallSdk (sdk_export.h).
#ifdef _WIN32
#include <rex/ppc/hook.h>
#include "input_lock.h"
#include "sdk_export.h"

#define SERIAL_INPUT(name)                  \
  REX_HOOK_RAW(__imp__##name) {             \
    Wc2010InputLock lock;                   \
    pcsdk::CallSdk(#name, ctx, base);       \
  }
SERIAL_INPUT(XamInputGetState)
SERIAL_INPUT(XamInputGetCapabilities)
SERIAL_INPUT(XamInputSetState)
SERIAL_INPUT(XamInputGetKeystrokeEx)
#endif
