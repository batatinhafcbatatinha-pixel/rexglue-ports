// XXH3_64bits over the SDK's XXH3 (rex::HashXXH3): SDK 0.12 no longer exports xxhash itself.
#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <rex/hash.h>

inline uint64_t XXH3_64bits(const void* data, size_t size) {
  return rex::HashXXH3(std::span<const uint8_t>(static_cast<const uint8_t*>(data), size));
}
