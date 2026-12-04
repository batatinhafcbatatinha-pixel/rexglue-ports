#pragma once

namespace rex::kernel { class GuestAddressSpace; }

namespace m3audio {
// Compatibility boundary for this XEX's XMAPlayback command writes. Decoding is
// done by the native FFmpeg engine, not the SDK's XmaDecoder/APU implementation.
bool InstallXmaCommands(rex::kernel::GuestAddressSpace* memory);
// Takes the APU register block (again). SDK 0.12 routes it to the last recipient attached, and its own XMA
// decoder attaches it when guest audio starts, after InstallXmaCommands: the first XMACreateContext calls this.
void AttachXmaCommands();
}
