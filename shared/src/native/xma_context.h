/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2021 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 *
 * @modified    Tom Clay, 2026 - Adapted for ReXGlue runtime
 */

// The XMA context layout and packet helpers that the native audio of the D3D-hook ports reads.
// SDK 0.10 published them as rex/audio/xma/context.h and helpers.h; SDK 0.12 keeps them private
// (src/kernel/xma), so this copy carries them.

#pragma once

#include <cstdint>
#include <cstring>

#include <rex/memory.h>
#include <rex/types.h>

namespace rex::audio {

/**
 * XMA context as laid out in physical memory, 64 bytes of big endian bitfields.
 * Loaded byte swapped so the bitfields apply.
 */
struct XMA_CONTEXT_DATA {
  // DWORD 0
  u32 input_buffer_0_packet_count : 12; /**< XMASetInputBuffer0, 2KB packets, max 4095 */
  u32 loop_count : 8;
  u32 input_buffer_0_valid : 1;
  u32 input_buffer_1_valid : 1;
  u32 output_buffer_block_count : 5; /**< SizeWrite in 256 byte blocks */
  /** XMAGetOutputBufferWriteOffset (OffsetWrite) */
  u32 output_buffer_write_offset : 5;

  // DWORD 1
  u32 input_buffer_1_packet_count : 12; /**< XMASetInputBuffer1, 2KB packets, max 4095 */
  /** XMAPlaybackSetLoop dwLoopSubframeEnd, the last loop frame plays subframes 0..end */
  u32 loop_subframe_end : 2;
  u32 unk_dword_1_a : 3;
  /**
   * XMAPlaybackSetLoop dwLoopSubframeSkip, subframes discarded at loop start.
   * 4 means a whole warm up frame (frame aligned loops).
   */
  u32 loop_subframe_skip : 3;
  u32 subframe_decode_count : 4;
  /** Extra output blocks reserved per decoded frame */
  u32 output_buffer_padding : 3;
  u32 sample_rate : 2; /**< Index into kIdToSampleRate */
  u32 is_stereo : 1;
  u32 unk_dword_1_c : 1;
  u32 output_buffer_valid : 1;

  // DWORD 2
  u32 input_buffer_read_offset : 26; /**< XMAGetInputBufferReadOffset */
  u32 error_status : 5;
  u32 error_set : 1;

  // DWORD 3
  u32 loop_start : 26; /**< XMASetLoopData LoopStartOffset, frame offset in bits */
  u32 parser_error_status : 5;
  u32 parser_error_set : 1;

  // DWORD 4
  u32 loop_end : 26;       /**< XMASetLoopData LoopEndOffset, frame offset in bits */
  u32 packet_metadata : 5; /**< XMAGetPacketMetadata */
  u32 current_buffer : 1;

  // DWORD 5
  u32 input_buffer_0_ptr; /**< Physical address */
  // DWORD 6
  u32 input_buffer_1_ptr; /**< Physical address */
  // DWORD 7
  u32 output_buffer_ptr; /**< Physical address */
  // DWORD 8
  u32 work_buffer_ptr;

  // DWORD 9
  /** XMAGetOutputBufferReadOffset (WriteBufferOffsetRead) */
  u32 output_buffer_read_offset : 5;
  u32 : 25;
  u32 stop_when_done : 1;
  u32 interrupt_when_done : 1;

  u32 unk_dwords_10_15[6];

  explicit XMA_CONTEXT_DATA(const void* ptr) {
    memory::copy_and_swap(reinterpret_cast<u32*>(this), reinterpret_cast<const u32*>(ptr),
                          sizeof(XMA_CONTEXT_DATA) / 4);
  }

  void Store(void* ptr) {
    memory::copy_and_swap(reinterpret_cast<u32*>(ptr), reinterpret_cast<const u32*>(this),
                          sizeof(XMA_CONTEXT_DATA) / 4);
  }

  bool IsInputBufferValid(u8 buffer_index) const {
    return buffer_index == 0 ? input_buffer_0_valid : input_buffer_1_valid;
  }

  bool IsCurrentInputBufferValid() const { return IsInputBufferValid(current_buffer); }

  bool IsAnyInputBufferValid() const { return input_buffer_0_valid || input_buffer_1_valid; }

  u32 GetInputBufferAddress(u8 buffer_index) const {
    return buffer_index == 0 ? input_buffer_0_ptr : input_buffer_1_ptr;
  }

  u32 GetCurrentInputBufferAddress() const { return GetInputBufferAddress(current_buffer); }

  u32 GetInputBufferPacketCount(u8 buffer_index) const {
    return buffer_index == 0 ? input_buffer_0_packet_count : input_buffer_1_packet_count;
  }

  u32 GetCurrentInputBufferPacketCount() const { return GetInputBufferPacketCount(current_buffer); }

  bool IsConsumeOnlyContext() const {
    return (input_buffer_0_packet_count | input_buffer_1_packet_count) == 0;
  }
};

}  // namespace rex::audio

namespace rex::audio::xma {

static constexpr uint32_t kMaxFrameLength = 0x7FFF;

// Get number of frames that /begin/ in this packet. Valid only for XMA2 packets.
inline uint8_t GetPacketFrameCount(const uint8_t* packet) {
  return packet[0] >> 2;
}

// Get the first frame offset in bits
inline uint32_t GetPacketFrameOffset(const uint8_t* packet) {
  uint32_t val =
      static_cast<uint16_t>(((packet[0] & 0x3) << 13) | (packet[1] << 5) | (packet[2] >> 3));
  return val + 32;
}

inline uint8_t GetPacketMetadata(const uint8_t* packet) {
  return packet[2] & 0x7;
}

inline bool IsPacketXma2Type(const uint8_t* packet) {
  return GetPacketMetadata(packet) == 1;
}

inline uint8_t GetPacketSkipCount(const uint8_t* packet) {
  return packet[3];
}

}  // namespace rex::audio::xma
