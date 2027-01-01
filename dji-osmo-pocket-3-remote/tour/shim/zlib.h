// common/sim/screen.h packs its screenshots with zlib, and the page takes none.
#pragma once
#include <stdint.h>
typedef unsigned long uLongf;
static inline uint32_t crc32(uint32_t was, const uint8_t *data, unsigned length) { return 0; }
static inline int compress(uint8_t *out, uLongf *length, const uint8_t *in, unsigned long size) { return 0; }
