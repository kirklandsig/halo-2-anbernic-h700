/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef H700_BLOCKS528_H
#define H700_BLOCKS528_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error The packed output writes RGBA in little-endian order
#endif

static inline uint32_t h700_565(unsigned v)
{
    unsigned r = v >> 11, g = (v >> 5) & 63, b = v & 31;
    return ((r << 3) | (r >> 2)) | (((g << 2) | (g >> 4)) << 8) |
           (((b << 3) | (b >> 2)) << 16);
}

static inline uint32_t h700_blend(unsigned a, unsigned b, unsigned wa, unsigned wb)
{
    unsigned r = (wa * (a & 255) + wb * (b & 255)) / (wa + wb);
    unsigned g = (wa * ((a >> 8) & 255) + wb * ((b >> 8) & 255)) / (wa + wb);
    unsigned blue = (wa * (a >> 16) + wb * (b >> 16)) / (wa + wb);
    return r | (g << 8) | (blue << 16);
}

/* Decode one complete DXT1, DXT3 or DXT5 block. Write only live pixels
 * of the right and bottom edge blocks. Caller validates the format. */
static inline void h700_block(unsigned mode, const uint8_t *p, uint8_t *dest,
                              size_t stride, unsigned nx, unsigned ny)
{
    const uint8_t *rgb = p + (mode == 1 ? 0 : 8);
    unsigned u = rgb[0] | ((unsigned)rgb[1] << 8);
    unsigned v = rgb[2] | ((unsigned)rgb[3] << 8);
    uint32_t a = h700_565(u), b = h700_565(v);
    uint32_t palette[4] = {a, b, 0, 0};
    if (mode == 1 && u <= v) {
        palette[2] = h700_blend(a, b, 1, 1);
    } else {
        palette[2] = h700_blend(a, b, 2, 1);
        palette[3] = h700_blend(a, b, 1, 2);
    }
    uint32_t alpha[8] = {0};
    uint64_t bits = 0;
    if (mode == 1) {
        for (unsigned j = 0; j < (u <= v ? 3u : 4u); ++j)
            palette[j] |= UINT32_C(0xff000000);
    } else if (mode == 5) {
        unsigned x = p[0], y = p[1], scale = x > y ? 7 : 5;
        alpha[0] = x; alpha[1] = y; alpha[7] = 255;
        for (unsigned j = 1; j < scale; ++j)
            alpha[j + 1] = (x * (scale - j) + y * j) / scale;
        memcpy(&bits, p, 8);
        bits >>= 16;
    }
    for (unsigned j = 0; j < ny; ++j) {
        uint32_t row[4];
        unsigned indices = rgb[4 + j];
        unsigned ar = mode == 3 ? p[j * 2] | ((unsigned)p[j * 2 + 1] << 8) : 0;
        for (unsigned i = 0; i < 4; ++i) {
            uint32_t color = palette[(indices >> (2 * i)) & 3];
            if (mode == 3)
                color |= (((ar >> (4 * i)) & 15u) * 17u) << 24;
            if (mode == 5)
                color |= alpha[(bits >> (3 * i)) & 7] << 24;
            row[i] = color;
        }
        bits >>= 12;
        memcpy(dest + j * stride, row, nx * 4);
    }
}

/* Width and height are in pixels. Pitch, input size and output capacity
 * are in bytes. No partial writes if validation fails. */
static inline int h700_decode_blocks(unsigned mode, const uint8_t *src, size_t size,
                                      size_t pitch, unsigned w, unsigned h,
                                      uint8_t *dest, size_t capacity)
{
    if (!(mode == 1 || mode == 3 || mode == 5) || !w || !h ||
        !src || !dest || w > 16384 || h > 16384 || capacity / 4 / w < h)
        return 0;
    unsigned unit = mode == 1 ? 8 : 16;
    size_t width = ((w + 3) / 4) * unit;
    if (pitch < width || size < width || (size - width) / pitch < (h - 1) / 4)
        return 0;
    for (unsigned j = 0; j < h; j += 4) {
        unsigned ny = h - j < 4 ? h - j : 4;
        const uint8_t *row = src + (j / 4) * pitch;
        for (unsigned i = 0; i < w; i += 4) {
            unsigned nx = w - i < 4 ? w - i : 4;
            h700_block(mode, row + (i / 4) * unit, dest + ((size_t)j * w + i) * 4,
                       (size_t)w * 4, nx, ny);
        }
    }
    return 1;
}

#endif
