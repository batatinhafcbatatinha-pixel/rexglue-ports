// LZX decompression of one block, for the font loader (pc_font.cpp). SDK 0.10 exported this as
// lzx_decompress (rex/system/lzx.h, Xenia's wrapper over libmspack); SDK 0.12 keeps its LZX private, so the
// ports link libmspack themselves (tools/build_local.py takes the static library from the SDK 0.10.1 package,
// like FFmpeg) and call its LZX decoder through this wrapper. libmspack is LGPL 2.1; only its public
// interface is declared here.
#pragma once

#include <algorithm>
#include <cstddef>
#include <new>
#include <cstdint>
#include <cstring>
#include <sys/types.h>

extern "C" {
struct mspack_file;
struct mspack_system {
  struct mspack_file* (*open)(struct mspack_system* self, const char* filename, int mode);
  void (*close)(struct mspack_file* file);
  int (*read)(struct mspack_file* file, void* buffer, int bytes);
  int (*write)(struct mspack_file* file, void* buffer, int bytes);
  int (*seek)(struct mspack_file* file, off_t offset, int mode);
  off_t (*tell)(struct mspack_file* file);
  void (*message)(struct mspack_file* file, const char* format, ...);
  void* (*alloc)(struct mspack_system* self, size_t bytes);
  void (*free)(void* ptr);
  void (*copy)(void* src, void* dest, size_t bytes);
  void* null_ptr;
};
struct lzxd_stream;
struct lzxd_stream* lzxd_init(struct mspack_system* system, struct mspack_file* input, struct mspack_file* output,
                              int window_bits, int reset_interval, int input_buffer_size, off_t output_length,
                              char is_delta);
int lzxd_decompress(struct lzxd_stream* lzx, off_t out_bytes);
void lzxd_free(struct lzxd_stream* lzx);
}

namespace pcs_lzx {

// A memory buffer as an mspack file.
struct MemoryFile {
  uint8_t* data;
  size_t size;
  size_t at;
};

inline int Read(mspack_file* f, void* buffer, int bytes) {
  auto* m = reinterpret_cast<MemoryFile*>(f);
  const size_t n = bytes < 0 ? 0 : std::min<size_t>(size_t(bytes), m->size - m->at);
  std::memcpy(buffer, m->data + m->at, n);
  m->at += n;
  return int(n);
}
inline int Write(mspack_file* f, void* buffer, int bytes) {
  auto* m = reinterpret_cast<MemoryFile*>(f);
  if (bytes < 0 || size_t(bytes) > m->size - m->at) return -1;
  std::memcpy(m->data + m->at, buffer, size_t(bytes));
  m->at += size_t(bytes);
  return bytes;
}
inline void* Alloc(mspack_system*, size_t bytes) { return ::operator new(bytes, std::nothrow); }
inline void Free(void* p) { ::operator delete(p); }
inline void Copy(void* src, void* dest, size_t bytes) { std::memmove(dest, src, bytes); }

// Decompresses `len` bytes of LZX (window `window_size`, a power of two) into exactly `dest_len` bytes.
// Returns 0 on success.
inline int Decompress(const void* data, size_t len, void* dest, size_t dest_len, uint32_t window_size) {
  int bits = 0;
  while ((1u << bits) < window_size) ++bits;
  mspack_system sys{};
  sys.read = Read;
  sys.write = Write;
  sys.alloc = Alloc;
  sys.free = Free;
  sys.copy = Copy;
  MemoryFile in{static_cast<uint8_t*>(const_cast<void*>(data)), len, 0};
  MemoryFile out{static_cast<uint8_t*>(dest), dest_len, 0};
  lzxd_stream* lzx = lzxd_init(&sys, reinterpret_cast<mspack_file*>(&in), reinterpret_cast<mspack_file*>(&out),
                               bits, 0, 0x8000, off_t(dest_len), 0);
  if (!lzx) return -1;
  const int result = lzxd_decompress(lzx, off_t(dest_len));
  lzxd_free(lzx);
  return result;
}

}  // namespace pcs_lzx
