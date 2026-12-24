/* SPDX-License-Identifier: GPL-3.0-only */
/* Run with a C11 compiler. No assets, GL context or device required. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "uniform_rows.h"

enum { capacity = 768, stride = 1024, visible = 992, guard = 32 };
static unsigned char original[capacity * stride + 2 * guard];
static unsigned char work[sizeof original];
static unsigned slots[capacity + 2];
static uint32_t seed = 968;
static uint32_t draw(void)
{
    seed = seed * UINT32_C(1664525) + UINT32_C(1013904223);
    return seed;
}

int main(void)
{
    size_t total = 0;
    for (unsigned test = 0; test < 1536; ++test) {
        unsigned n = test <= capacity ? test : draw() % (capacity + 1);
        unsigned char *p = original + guard;
        memset(original, 0x57, sizeof original);
        for (unsigned i = 0; i < n; ++i) {
            unsigned char *row = p + i * stride;
            if (i != 0)
                memcpy(row, row - stride, stride);
            /* Include differences at both ends and in unused padding. */
            switch (test % 8) {
            case 0: break;
            case 1: row[0] ^= 1; break;
            case 2: row[visible - 1] ^= 1; break;
            case 3: row[visible] ^= 1; break;
            case 4: row[stride - 1] ^= 1; break;
            case 5: row[3] ^= 0x80; break;
            case 6: row[i % visible] ^= i % 3 == 0; break;
            default: row[draw() % stride] ^= (unsigned char)(draw() >> 24); break;
            }
        }
        memcpy(work, original, sizeof work);
        memset(slots, 0xa5, sizeof slots);
        const unsigned sentinel = slots[0];
        unsigned count = h700_uniform_rows(work + guard, n, slots + 1);
        unsigned expected = 0;
        for (unsigned i = 0; i < n; ++i) {
            const unsigned char *row = p + i * stride;
            if (!i || memcmp(row - stride, row, visible))
                ++expected;
            if (slots[i + 1] != expected - 1 ||
                memcmp(work + guard + (size_t)(expected - 1) * stride, row, visible))
                return EXIT_FAILURE;
        }
        unsigned end = guard + n * stride;
        if (count != expected || slots[0] != sentinel || slots[n + 1] != sentinel ||
            memcmp(work, original, guard) ||
            memcmp(work + end, original + end, sizeof work - end))
            return EXIT_FAILURE;
        total += n;
    }
    printf("1536 batches and %zu draw ranges matched\n", total);
    return EXIT_SUCCESS;
}
