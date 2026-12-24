#ifdef NDEBUG
#error "Build the checker with assertions enabled"
#endif
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* Bit-interleaving oracle, independent of the tile walk and NEON shuffle. */
static unsigned morton_index(unsigned x, unsigned y, unsigned w, unsigned h) {
  unsigned out = 0, pos = 0;
  for (unsigned i = 1; i < w || i < h; i <<= 1) {
    if (i < w)
      out |= !!(x & i) << pos++;
    if (i < h)
      out |= !!(y & i) << pos++;
  }
  return out;
}
#include "transfer.h"
static uint32_t seed = 17761;
int main(void) {
  unsigned cases = 0;
  uint8_t left[128] = {0}, right[128] = {0};
  assert(!h700_transfer_morton32(NULL, left, right, 4, 4, 16, 0, 1, 0));
  assert(!h700_transfer_morton32(morton_index, NULL, right, 4, 4, 16, 0, 1, 0));
  assert(!h700_transfer_morton32(morton_index, left, right, 4, 4, 16, 0, 1, 2));
  assert(!h700_transfer_morton32(morton_index, left, right, 4, 4, 16, 0, 0, 0));
  assert(!h700_transfer_morton32(morton_index, left, right, 4, 5, 16, 0, 1, 0));
  uint64_t checked = 0;
  for (unsigned w = 4; w <= 4096; w *= 2)
    for (unsigned h = 4; h <= 4096; h *= 2) {
      if (w * h > 524288)
        continue;
      for (unsigned bands = 1; bands <= 4; ++bands) {
        unsigned pitch = 4 * w + ((bands & 1) ? 0 : 12);
        size_t total = (size_t)pitch * h + 128;
        uint8_t *a = malloc(total), *b = malloc(total), *c = malloc(total),
                *oracle = malloc(total);
        assert(a && b && c && oracle);
        for (size_t k = 0; k < total; k++) {
          seed = seed * 1664525u + 1013904223u;
          a[k] = seed >> 24;
        }
        memset(b, 0xb5, total);
        memset(oracle, 0xb5, total);
        memset(c, 0xc3, total);
        unsigned off = 32 + bands;
        for (unsigned band = 0; band < bands; band++) {
          for (unsigned j = 0; j < h; j++)
            if ((j / 16) % bands == band)
              for (unsigned i = 0; i < w; i++)
                memcpy(oracle + off + j * pitch + 4 * i,
                       a + off + 4 * morton_index(i, j, w, h), 4);
          assert(h700_transfer_morton32(morton_index, a + off, b + off, w, h,
                                        pitch, band, bands, 0));
          assert(!memcmp(b, oracle, total));
          assert(h700_transfer_morton32(morton_index, c + off, b + off, w, h,
                                        pitch, band, bands, 1));
          checked += total;
          ++cases;
        }
        assert(!memcmp(c + off, a + off, w * h * 4));
        for (size_t k = 0; k < total; k++)
          if (k < off || k >= off + w * h * 4)
            assert(c[k] == 0xc3);
        assert(!h700_transfer_morton32(morton_index, a + off, a + off + 4, w, h,
                                       pitch, 0, bands, 0));
        assert(!h700_transfer_morton32(morton_index, a, b, w - 1, h, pitch, 0,
                                       bands, 0));
        assert(!h700_transfer_morton32(morton_index, a, b, w, h, pitch, bands,
                                       bands, 0));
        assert(!h700_transfer_morton32(morton_index, a, b, w, h, w * 4 - 1, 0,
                                       bands, 0));
        free(a);
        free(b);
        free(c);
        free(oracle);
      }
    }
  printf("Verified %u band comparisons, %llu bytes, reverse copies and guard "
         "regions\n",
         cases, (unsigned long long)checked);
  return 0;
}
