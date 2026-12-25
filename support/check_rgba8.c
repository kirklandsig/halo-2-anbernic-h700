/* SPDX-License-Identifier: GPL-3.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rgba8.h"

static uint32_t seed = 524;
static uint32_t next(void)
{
    seed = seed * UINT32_C(1664525) + UINT32_C(1013904223);
    return seed;
}

/* Use a separate rounding step even on compilers that allow contraction. */
static __attribute__((noinline)) unsigned char reference(float x)
{
    if (!(x > 0.0f)) return 0;
    if (x >= 1.0f) return 255;
    volatile float product = x * 255.0f;
    return (uint8_t)(product + 0.5f);
}

int main(void)
{
    float storage[4100];
    uint8_t got[4144];
    const uint32_t fixed[] = { 0, 0x80000000u, 1, 0x80000001u, 0x7fc00000u,
        0x7f800000u, 0xff800000u, 0x3f800000u, 0x3f7fffffu, 0x3f800001u };
    unsigned total = 0;
    for (unsigned test = 0; test < 4096; ++test) {
        unsigned count = test <= 512 ? test : 4096;
        float *in = storage + (test & 3);
        uint8_t *out = got + 1 + (test % 31);
        for (unsigned i = 0; i < count; ++i) {
            uint32_t u = next();
            if (test < 513) u = fixed[(test + i) % (sizeof(fixed) / sizeof(fixed[0]))];
            else if (test % 3 == 0) {
                float midpoint = ((float)(i % 255) + 0.5f) / 255.0f;
                memcpy(&u, &midpoint, 4);
                u += (test / 3 + i) % 9 - 4;
            } else if (test % 3 == 1) {
                u = 0x3e000000u + (u % 0x01800000u);
            }
            memcpy(in + i, &u, 4);
        }
        memset(got, 0x5c, sizeof got);
        h700_rgba8(out, in, count);
        for (unsigned i = 0; i < count; ++i) {
            if (out[i] != reference(in[i])) {
                fprintf(stderr, "Mismatch in group %u at %u\n", test, i);
                return EXIT_FAILURE;
            }
        }
        for (unsigned i = 0; i < sizeof got; ++i)
            if ((got + i < out || got + i >= out + count) && got[i] != 0x5c)
                return EXIT_FAILURE;
        total += count;
    }
    printf("Matched %u channels in 4096 conversion tests\n", total);
    return EXIT_SUCCESS;
}
