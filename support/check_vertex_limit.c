/* SPDX-License-Identifier: GPL-3.0-only */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include "vertex_limit.h"

static uint32_t seed = 20261224;
static unsigned tests;

static uint32_t next_value(void)
{
    seed = 1664525u * seed + 1013904223u;
    return seed;
}

static void compare(uint64_t first, uint32_t width, uint32_t stride, uint32_t end)
{
    const uint32_t sentinel = 123456789u;
    uint32_t index = sentinel;
    int ok = h700_vertex_limit(first, width, stride, end, &index);

    /* Check the inclusive result and the next index by address. This check
     * uses no division. Check first before adding so UINT64_MAX is safe. */
    int fits = first <= end && width != 0 && first + width <= end;
    if (ok != fits || (!ok && index != sentinel) ||
        (ok && (first + width + (uint64_t)index * stride > end ||
                (index != UINT32_MAX &&
                 first + width + ((uint64_t)index + 1) * stride <= end)))) {
        fprintf(stderr, "Mismatch at offset %" PRIu64 ", width %" PRIu32
                ", stride %" PRIu32 ", end %" PRIu32 "\n",
                first, width, stride, end);
        exit(EXIT_FAILURE);
    }
    ++tests;
}

int main(void)
{
    static const uint32_t edge[] = {
        0, 1, 2, 3, 4, 7, 8, 12, 16, 20, 24, 32, 48, 64, 128,
        65535, 65536, 0x4000000, 0x7fffffff, 0x80000000u, UINT32_MAX
    };
    const uint32_t end = 0x4000000;
    if (h700_vertex_limit(0, 1, 1, end, NULL))
        return EXIT_FAILURE;
    for (uint32_t width = 1; width <= 16; ++width) {
        for (size_t j = 0; j < sizeof edge / sizeof edge[0]; ++j) {
            for (int delta = -32; delta <= 32; ++delta)
                compare((uint64_t)((int64_t)end - width + delta), width, edge[j], end);
        }
    }
    for (unsigned i = 0; i < 2000000; ++i) {
        uint64_t first = next_value() % end;
        uint32_t width = 1 + next_value() % 16;
        uint32_t stride = i & 1 ? next_value() % 129 : next_value();
        if (i % 7 == 0) {
            first += next_value();
            first += next_value();
        }
        compare(first, width, stride, end);
    }
    compare(0, 0, 1, end);
    compare(0, 1, 0, 0);
    compare(0, UINT32_MAX, 3, end);
    compare(UINT64_MAX, 1, 0, end);
    compare(UINT64_MAX - 1, 8, 8, UINT32_MAX);
    compare(0, 1, 1, UINT32_MAX);
    compare(0, UINT32_MAX, UINT32_MAX, UINT32_MAX);
    compare(UINT32_MAX - 1, 1, UINT32_MAX, UINT32_MAX);
    printf("Verified %u vertex bounds and a null result pointer\n", tests);
    return EXIT_SUCCESS;
}
