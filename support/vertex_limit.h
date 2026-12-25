/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef H700_VERTEX_LIMIT_H
#define H700_VERTEX_LIMIT_H

#include <stdint.h>

/* The video allocation covers [0, end). Keep the starting offset wide until
 * the entire first attribute fits. The remaining distance then fits in 32
 * bits, so ARMv7 builds with hardware divide can use UDIV. A zero stride
 * reads the same attribute at every index. Leave *last alone on failure. */
static inline int h700_vertex_limit(uint64_t first, uint32_t width,
                                    uint32_t stride, uint32_t end, uint32_t *last)
{
    if (!last || !width || width > end || first > end - width)
        return 0;
    uint32_t remaining = end - width - (uint32_t)first;
    *last = stride ? remaining / stride : UINT32_MAX;
    return 1;
}

#endif
