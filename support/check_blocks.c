/* SPDX-License-Identifier: GPL-3.0-only */
#include "blocks.h"
#include <assert.h>
#include <stdio.h>

static void check_color(const uint8_t *p, unsigned r, unsigned g, unsigned b, unsigned a)
{
    assert(p[0] == r && p[1] == g && p[2] == b && p[3] == a);
}

static void check_alpha(unsigned high, unsigned low, const uint8_t expected[8])
{
    uint8_t input[16] = {0}, output[64];
    uint64_t codes = 0;
    input[0] = high;
    input[1] = low;
    for (unsigned i = 0; i < 16; ++i)
        codes |= (uint64_t)(i % 8) << (i * 3);
    for (unsigned i = 0; i < 6; ++i)
        input[2 + i] = (uint8_t)(codes >> (8 * i));
    assert(h700_decode_blocks(5, input, 16, 16, 4, 4, output, 64));
    for (unsigned i = 0; i < 16; ++i)
        check_color(output + 4 * i, 0, 0, 0, expected[i % 8]);
}

int main(void)
{
    /* RGB565 endpoints red and blue. Each row uses all four codes. */
    const uint8_t colors[8] = {0, 248, 31, 0, 228, 228, 228, 228};
    uint8_t out[104], blocks[34] = {0};
    for (size_t pos = 0; pos < 2; ++pos) {
        memcpy(blocks + 17 * pos, colors, 8);
        memcpy(blocks + 17 * pos + 8, colors, 8);
    }
    memset(out, 0x57, sizeof out);
    assert(!h700_decode_blocks(1, blocks, 32, 17, 5, 5, out + 2, 100));
    assert(!h700_decode_blocks(1, blocks, 34, 15, 5, 5, out + 2, 100));
    assert(!h700_decode_blocks(1, blocks, 34, 17, 5, 5, out + 2, 99));
    assert(!h700_decode_blocks(3, blocks, 16, 16, 0, 1, out, 0));
    assert(!h700_decode_blocks(2, blocks, 16, 16, 4, 4, out, 64));
    for (unsigned i = 0; i < sizeof out; ++i)
        assert(out[i] == 0x57);
    assert(h700_decode_blocks(1, blocks, 33, 17, 5, 5, out + 2, 100));
    for (unsigned j = 0; j < 5; ++j) {
        const uint8_t *row = out + 2 + 20 * j;
        check_color(row, 255, 0, 0, 255);
        check_color(row + 4, 0, 0, 255, 255);
        check_color(row + 8, 170, 0, 85, 255);
        check_color(row + 12, 85, 0, 170, 255);
        check_color(row + 16, 255, 0, 0, 255);
    }
    assert(out[0] == 0x57 && out[1] == 0x57 && out[102] == 0x57 && out[103] == 0x57);
    memcpy(blocks, colors + 2, 2);
    memcpy(blocks + 2, colors, 2);
    assert(h700_decode_blocks(1, blocks, 8, 8, 4, 4, out, 64));
    check_color(out + 8, 127, 0, 127, 255);
    check_color(out + 12, 0, 0, 0, 0);
    for (unsigned i = 0; i < 8; ++i)
        blocks[i] = (uint8_t)(2 * i + ((2 * i + 1) << 4));
    assert(h700_decode_blocks(3, blocks, 16, 16, 4, 4, out, 64));
    for (unsigned i = 0; i < 16; ++i)
        assert(out[4 * i + 3] == i * 17);
    check_alpha(210, 0, (uint8_t[]){210, 0, 180, 150, 120, 90, 60, 30});
    check_alpha(0, 200, (uint8_t[]){0, 200, 40, 80, 120, 160, 0, 255});
    puts("Passed DXT1, DXT3, DXT5, partial blocks, row padding and buffer limits");
    return 0;
}
