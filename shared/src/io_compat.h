// Kernel file I/O as on the console where SDK 0.12 differs (io_compat.cpp).
#pragma once

#include <cstdint>

namespace pcsdk {

// Called after every NtReadFile with the guest base, the file handle, the buffer, its length and the
// returned status. One observer at a time; null removes it.
using ReadObserver = void (*)(uint8_t* base, uint32_t handle, uint32_t buffer, uint32_t length, uint32_t status);
void SetReadObserver(ReadObserver observer);

}  // namespace pcsdk
