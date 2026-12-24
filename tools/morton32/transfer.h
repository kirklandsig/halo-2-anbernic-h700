#ifndef H700_MORTON32_TRANSFER_H
#define H700_MORTON32_TRANSFER_H

/* A 4 x 4 Morton tile consists of four adjacent 2 x 2 squares. Swapping
   lanes 1 and 2 in each pair of 128-bit vectors is its own inverse. */
#include <arm_neon.h>
#include <stddef.h>
#include <stdint.h>
static inline void h700_transpose_pair(uint8_t *to0, uint8_t *to1,
                                       const uint8_t *from0,
                                       const uint8_t *from1) {
  uint8x16_t a = vld1q_u8(from0), b = vld1q_u8(from1);
  vst1q_u8(to0, vcombine_u8(vget_low_u8(a), vget_low_u8(b)));
  vst1q_u8(to1, vcombine_u8(vget_high_u8(a), vget_high_u8(b)));
}
/* Supply the existing pixel-address function for the source layout. We use
 * one column mask and one address per four rows. Its result is a pixel index,
 * with x on even bits, y on odd bits and the longer axis continuing above.
 *
 * memory holds 4*w*h bytes, rows holds pitch*h bytes. The caller guarantees
 * both allocations and owns the current 16-row band. back=0 unpacks to rows,
 * back=1 writes back into memory. A zero return leaves both buffers intact.
 */
typedef uint32_t (*h700_morton_index)(uint32_t x, uint32_t y, uint32_t w,
                                      uint32_t h);
static inline int h700_transfer_morton32(h700_morton_index morton_index,
                                         uint8_t *memory, uint8_t *rows,
                                         unsigned w, unsigned h, unsigned pitch,
                                         unsigned band, unsigned bands,
                                         unsigned back) {
  if (!morton_index || !memory || !rows || w < 4 || h < 4 || w > 4096 ||
      h > 4096 || (w & (w - 1)) || (h & (h - 1)) || pitch < 4 * w ||
      pitch > 65536 || !bands || band >= bands || back > 1)
    return 0;
  /* Disjoint allocations only. Leave odd rectangles and aliases to the original
   * path. */
  uintptr_t a = (uintptr_t)memory, b = (uintptr_t)rows;
  if (a < b ? b - a < 4 * w * h : a - b < pitch * h)
    return 0;
  const unsigned mx = morton_index(w - 1, 0, w, h) & ~15u;
  for (unsigned y = 0; y < h; y += 4) {
    if (bands > 1 && (y / 16) % bands != band)
      continue;
    const unsigned down = morton_index(0, y, w, h);
    unsigned across = 0;
    uint8_t *p = rows + y * pitch;
    if (!back) {
      for (unsigned x = 0; x < w;
           x += 4, p += 16, across = (across - mx) & mx) {
        uint8_t *q = memory + 4 * (down | across);
        h700_transpose_pair(p, p + pitch, q, q + 16);
        h700_transpose_pair(p + 2 * pitch, p + 3 * pitch, q + 32, q + 48);
      }
    } else {
      for (unsigned x = 0; x < w;
           x += 4, p += 16, across = (across - mx) & mx) {
        uint8_t *q = memory + 4 * (down | across);
        h700_transpose_pair(q, q + 16, p, p + pitch);
        h700_transpose_pair(q + 32, q + 48, p + 2 * pitch, p + 3 * pitch);
      }
    }
  }
  return 1;
}

#endif
