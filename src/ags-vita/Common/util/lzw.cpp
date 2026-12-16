//=============================================================================
//
// Adventure Game Studio (AGS)
//
// Copyright (C) 1999-2011 Chris Jones and 2011-2026 various contributors
// The full list of copyright holders can be found in the Copyright.txt
// file, which is part of this source code distribution.
//
// The AGS source code is provided under the Artistic License 2.0.
// A copy of this license can be found in the file License.txt and at
// https://opensource.org/license/artistic-2-0/
//
//=============================================================================
//
// LZW compression.
//
//=============================================================================
#include "util/lzw.h"
#include <stdlib.h>
#include <string.h>
#include "util/bbop.h"
#include "util/memory.h"
#include "util/stream.h"

using namespace AGS::Common;

int insert(int, int);
void _delete(int);

#define N 4096
#define F 16
#define THRESHOLD 3
#define min(xx,yy) ((yy<xx) ? yy : xx)

#define dad (node+1)
#define lson (node+1+N)
#define rson (node+1+N+N)
#define root (node+1+N+N+N)
#define NIL -1

uint8_t *lzbuffer;
int *node;
int pos;
size_t outbytes = 0;

int insert(int i, int run)
{
  int c, j, k, l, n, match;
  int *p;

  c = NIL;

  k = l = 1;
  match = THRESHOLD - 1;
  p = &root[lzbuffer[i]];
  lson[i] = rson[i] = NIL;
  while ((j = *p) != NIL) {
    for (n = min(k, l); n < run && (c = (lzbuffer[j + n] - lzbuffer[i + n])) == 0; n++) ;

    if (n > match) {
      match = n;
      pos = j;
    }

    if (c < 0) {
      p = &lson[j];
      k = n;
    } else if (c > 0) {
      p = &rson[j];
      l = n;
    } else {
      dad[j] = NIL;
      dad[lson[j]] = lson + i - node;
      dad[rson[j]] = rson + i - node;
      lson[i] = lson[j];
      rson[i] = rson[j];
      break;
    }
  }

  dad[i] = p - node;
  *p = i;
  return match;
}

void _delete(int z)
{
  int j;

  if (dad[z] != NIL) {
    if (rson[z] == NIL)
      j = lson[z];
    else if (lson[z] == NIL)
      j = rson[z];
    else {
      j = lson[z];
      if (rson[j] != NIL) {
        do {
          j = rson[j];
        } while (rson[j] != NIL);

        node[dad[j]] = lson[j];
        dad[lson[j]] = dad[j];
        lson[j] = lson[z];
        dad[lson[z]] = lson + j - node;
      }

      rson[j] = rson[z];
      dad[rson[z]] = rson + j - node;
    }

    dad[j] = dad[z];
    node[dad[z]] = j;
    dad[z] = NIL;
  }
}

bool lzwcompress(Stream *lzw_in, Stream *out)
{
  int ch, i, run, len, match, size, mask;
  uint8_t buf[17];

  lzbuffer = (uint8_t *)malloc(N + F + (N + 1 + N + N + 256) * sizeof(int));       // 28.5 k !
  if (lzbuffer == nullptr) {
    return false;
  }

  node = (int *)(lzbuffer + N + F);
  for (i = 0; i < 256; i++)
    root[i] = NIL;

  for (i = NIL; i < N; i++)
    dad[i] = NIL;

  size = mask = 1;
  buf[0] = 0;
  i = N - F - F;

  for (len = 0; len < F && (ch = lzw_in->ReadByte()) != -1; len++) {
    lzbuffer[i + F] = static_cast<uint8_t>(ch);
    i = (i + 1) & (N - 1);
  }

  run = len;

  do {
    ch = lzw_in->ReadByte();
    if (i >= N - F) {
      _delete(i + F - N);
      lzbuffer[i + F] = lzbuffer[i + F - N] = static_cast<uint8_t>(ch);
    } else {
      _delete(i + F);
      lzbuffer[i + F] = static_cast<uint8_t>(ch);
    }

    match = insert(i, run);
    if (ch == -1) {
      run--;
      len--;
    }

    if (len++ >= run) {
      if (match >= THRESHOLD) {
        buf[0] |= mask;
        Memory::WriteInt16LE(buf + size, static_cast<int16_t>(((match - 3) << 12) | ((i - pos - 1) & (N - 1))));
        size += 2;
        len -= match;
      } else {
        buf[size++] = lzbuffer[i];
        len--;
      }

      if (!((mask += mask) & 0xFF)) {
        out->Write(buf, size);
        outbytes += size;
        size = mask = 1;
        buf[0] = 0;
      }
    }
    i = (i + 1) & (N - 1);
  } while (len > 0);

  if (size > 1) {
    out->Write(buf, size);
    outbytes += size;
  }

  free(lzbuffer);
  return true;
}

bool lzwexpand(const uint8_t *src, size_t src_sz, uint8_t *dst, size_t dst_sz)
{
  if (dst_sz == 0)
    return false; // nowhere to expand to

  uint8_t lzbuf[N];
  int i = N - F;
  uint8_t *dst_ptr = dst;
  uint8_t *const dst_end = dst + dst_sz;
  const uint8_t *src_ptr = src;
  const uint8_t *const src_end = src + src_sz;

  // Phase 1: fill the first N (4096) output bytes using the circular dictionary
  // buffer so any early references are preserved identically.
  uint8_t *const dst_direct_start = (dst_sz >= static_cast<size_t>(N)) ? (dst + N) : dst_end;
  while ((src_ptr + 17 <= src_end) && (dst_ptr + 144 <= dst_end) && (dst_ptr < dst_direct_start)) {
    unsigned int bits = *(src_ptr++);
    for (int b = 0; b < 8; ++b, bits >>= 1) {
      if (bits & 1u) {
        uint16_t raw = static_cast<uint16_t>(src_ptr[0]) | (static_cast<uint16_t>(src_ptr[1]) << 8);
        src_ptr += 2;
        int len = ((raw >> 12) & 15) + 3;
        int j = (i - static_cast<int>(raw & (N - 1)) - 1) & (N - 1);
        while (len--) {
          uint8_t v = lzbuf[j];
          lzbuf[i] = v;
          *(dst_ptr++) = v;
          j = (j + 1) & (N - 1);
          i = (i + 1) & (N - 1);
        }
      } else {
        uint8_t v = *(src_ptr++);
        lzbuf[i] = v;
        *(dst_ptr++) = v;
        i = (i + 1) & (N - 1);
      }
    }
  }

  // Phase 2: once >= N bytes have been written, the last 4096 output bytes
  // live directly in [dst_ptr - N, dst_ptr), eliminating all lzbuf traffic
  // and ring-buffer index wraps.
  if (dst_ptr >= dst_direct_start && dst_sz >= static_cast<size_t>(N)) {
    while ((src_ptr + 17 <= src_end) && (dst_ptr + 144 <= dst_end)) {
      unsigned int bits = *(src_ptr++);
      for (int b = 0; b < 8; ++b, bits >>= 1) {
        if (bits & 1u) {
          uint16_t raw = static_cast<uint16_t>(src_ptr[0]) | (static_cast<uint16_t>(src_ptr[1]) << 8);
          src_ptr += 2;
          int len = ((raw >> 12) & 15) + 3;
          int dist = static_cast<int>(raw & (N - 1)) + 1;
          if (dist >= 4) {
            const uint8_t *m = dst_ptr - dist;
            while (len >= 4) {
              uint32_t w;
              memcpy(&w, m, 4);
              memcpy(dst_ptr, &w, 4);
              m += 4;
              dst_ptr += 4;
              len -= 4;
            }
            while (len--) {
              *(dst_ptr++) = *(m++);
            }
          } else if (dist == 1) {
            uint8_t v = dst_ptr[-1];
            uint32_t w = static_cast<uint32_t>(v) * 0x01010101u;
            while (len >= 4) {
              memcpy(dst_ptr, &w, 4);
              dst_ptr += 4;
              len -= 4;
            }
            while (len--) {
              *(dst_ptr++) = v;
            }
          } else {
            const uint8_t *m = dst_ptr - dist;
            while (len--) {
              *(dst_ptr++) = *(m++);
            }
          }
        } else {
          *(dst_ptr++) = *(src_ptr++);
        }
      }
    }

    // Phase 3: bounds-checked tail using direct lookback (dst_ptr >= dst + N).
    while ((src_ptr < src_end) && (dst_ptr < dst_end)) {
      unsigned int bits = *(src_ptr++);
      for (unsigned int mask = 0x01; mask & 0xFFu; mask <<= 1) {
        if (bits & mask) {
          if (static_cast<size_t>(src_end - src_ptr) < sizeof(int16_t))
            break;
          uint16_t raw = static_cast<uint16_t>(src_ptr[0]) | (static_cast<uint16_t>(src_ptr[1]) << 8);
          src_ptr += sizeof(int16_t);
          int len = ((raw >> 12) & 15) + 3;
          if (static_cast<size_t>(dst_end - dst_ptr) < static_cast<size_t>(len))
            break; // not enough dest buffer
          int dist = static_cast<int>(raw & (N - 1)) + 1;
          const uint8_t *m = dst_ptr - dist;
          while (len--) {
            *(dst_ptr++) = *(m++);
          }
        } else {
          if (src_ptr >= src_end)
            break;
          *(dst_ptr++) = *(src_ptr++);
        }
        if ((dst_ptr >= dst_end) || (src_ptr >= src_end)) {
          break;
        }
      }
    }

    return src_ptr == src_end;
  }

  // Fallback tail path for small outputs (< N bytes) where lzbuf is still current.
  while ((src_ptr < src_end) && (dst_ptr < dst_end)) {
    unsigned int bits = *(src_ptr++);
    for (unsigned int mask = 0x01; mask & 0xFFu; mask <<= 1) {
      if (bits & mask) {
        if (static_cast<size_t>(src_end - src_ptr) < sizeof(int16_t))
          break;

        short jshort = Memory::ReadInt16LE(src_ptr);
        src_ptr += sizeof(int16_t);
        int j = jshort;

        int len = ((j >> 12) & 15) + 3;
        j = (i - j - 1) & (N - 1);

        if (static_cast<size_t>(dst_end - dst_ptr) < static_cast<size_t>(len))
          break; // not enough dest buffer

        while (len--) {
          uint8_t v = lzbuf[j];
          lzbuf[i] = v;
          *(dst_ptr++) = v;
          j = (j + 1) & (N - 1);
          i = (i + 1) & (N - 1);
        }
      } else {
        if (src_ptr >= src_end)
          break;
        uint8_t v = *(src_ptr++);
        lzbuf[i] = v;
        *(dst_ptr++) = v;
        i = (i + 1) & (N - 1);
      }

      if ((dst_ptr >= dst_end) || (src_ptr >= src_end)) {
        break;
      }
    }
  }

  return src_ptr == src_end;
}

bool lzwexpand_with_header(const uint8_t *src, size_t src_sz, size_t uncomp_sz,
    uint8_t hdr[8], const std::function<uint8_t*(const uint8_t*, size_t&)> &alloc_body)
{
  if (uncomp_sz < 8u || src_sz == 0u)
    return false;

  uint8_t lzbuf[N];
  int i = N - F;
  const uint8_t *src_ptr = src;
  const uint8_t *const src_end = src + src_sz;

  uint8_t *dst = nullptr;
  uint8_t *dst_ptr = nullptr;
  uint8_t *dst_end = nullptr;
  size_t total_out = 0u;
  size_t body_limit = uncomp_sz - 8u;

  auto emit_byte = [&](uint8_t v) -> bool {
    lzbuf[i] = v;
    i = (i + 1) & (N - 1);
    if (total_out < 8u) {
      hdr[total_out] = v;
      total_out++;
      if (total_out == 8u) {
        size_t cap = body_limit;
        dst = alloc_body(hdr, cap);
        if (!dst)
          return false;
        dst_ptr = dst;
        dst_end = dst + cap;
      }
      return true;
    }
    if (dst_ptr < dst_end) {
      *(dst_ptr++) = v;
    }
    total_out++;
    return true;
  };

  // Phase 1: expand using circular lzbuf until header + first N body bytes are
  // written, finishing cleanly on an 8-bit flag byte boundary so Phase 2 can
  // read lookbacks directly from [dst_ptr - N, dst_ptr).
  while ((src_ptr < src_end) && (total_out < uncomp_sz)) {
    if (dst != nullptr && static_cast<size_t>(dst_ptr - dst) >= static_cast<size_t>(N))
      break;
    unsigned int bits = *(src_ptr++);
    for (unsigned int mask = 0x01; mask & 0xFFu; mask <<= 1) {
      if (bits & mask) {
        if (static_cast<size_t>(src_end - src_ptr) < sizeof(int16_t))
          return dst != nullptr;
        uint16_t raw = static_cast<uint16_t>(src_ptr[0]) | (static_cast<uint16_t>(src_ptr[1]) << 8);
        src_ptr += sizeof(int16_t);
        int len = ((raw >> 12) & 15) + 3;
        if (uncomp_sz - total_out < static_cast<size_t>(len))
          return dst != nullptr;
        int j = (i - static_cast<int>(raw & (N - 1)) - 1) & (N - 1);
        while (len--) {
          uint8_t v = lzbuf[j];
          j = (j + 1) & (N - 1);
          if (!emit_byte(v))
            return false;
        }
      } else {
        if (src_ptr >= src_end)
          return dst != nullptr;
        if (!emit_byte(*(src_ptr++)))
          return false;
      }
      if ((total_out >= uncomp_sz) || (src_ptr >= src_end))
        break;
    }
  }

  if (!dst)
    return false;

  // Phase 2: fast direct lookback directly inside dst (no lzbuf traffic).
  if (static_cast<size_t>(dst_ptr - dst) >= static_cast<size_t>(N)) {
    while ((src_ptr + 17 <= src_end) && (dst_ptr + 144 <= dst_end)) {
      unsigned int bits = *(src_ptr++);
      for (int b = 0; b < 8; ++b, bits >>= 1) {
        if (bits & 1u) {
          uint16_t raw = static_cast<uint16_t>(src_ptr[0]) | (static_cast<uint16_t>(src_ptr[1]) << 8);
          src_ptr += 2;
          int len = ((raw >> 12) & 15) + 3;
          int dist = static_cast<int>(raw & (N - 1)) + 1;
          if (dist >= 4) {
            const uint8_t *m = dst_ptr - dist;
            while (len >= 4) {
              uint32_t w;
              memcpy(&w, m, 4);
              memcpy(dst_ptr, &w, 4);
              m += 4;
              dst_ptr += 4;
              len -= 4;
            }
            while (len--) {
              *(dst_ptr++) = *(m++);
            }
          } else if (dist == 1) {
            uint8_t v = dst_ptr[-1];
            uint32_t w = static_cast<uint32_t>(v) * 0x01010101u;
            while (len >= 4) {
              memcpy(dst_ptr, &w, 4);
              dst_ptr += 4;
              len -= 4;
            }
            while (len--) {
              *(dst_ptr++) = v;
            }
          } else {
            const uint8_t *m = dst_ptr - dist;
            while (len--) {
              *(dst_ptr++) = *(m++);
            }
          }
        } else {
          *(dst_ptr++) = *(src_ptr++);
        }
      }
    }

    // Phase 3: bounds-checked tail using direct lookback.
    while ((src_ptr < src_end) && (dst_ptr < dst_end)) {
      unsigned int bits = *(src_ptr++);
      for (unsigned int mask = 0x01; mask & 0xFFu; mask <<= 1) {
        if (bits & mask) {
          if (static_cast<size_t>(src_end - src_ptr) < sizeof(int16_t))
            break;
          uint16_t raw = static_cast<uint16_t>(src_ptr[0]) | (static_cast<uint16_t>(src_ptr[1]) << 8);
          src_ptr += sizeof(int16_t);
          int len = ((raw >> 12) & 15) + 3;
          if (static_cast<size_t>(dst_end - dst_ptr) < static_cast<size_t>(len))
            break;
          int dist = static_cast<int>(raw & (N - 1)) + 1;
          const uint8_t *m = dst_ptr - dist;
          while (len--) {
            *(dst_ptr++) = *(m++);
          }
        } else {
          if (src_ptr >= src_end)
            break;
          *(dst_ptr++) = *(src_ptr++);
        }
        if ((dst_ptr >= dst_end) || (src_ptr >= src_end))
          break;
      }
    }
  }

  return true;
}
