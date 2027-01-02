/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef H700_RGBA8_H
#define H700_RGBA8_H

#include <arm_neon.h>
#include <stddef.h>
#include <stdint.h>

/* Compile with -ffp-contract=off. Round the multiply before adding 0.5.
 * Saturate and truncate. Non-numeric channels map to zero. */
static inline uint32x4_t h700_rgba4(const float *p)
{
    float32x4_t x = vld1q_f32(p);
    x = vmaxq_f32(x, vdupq_n_f32(0.0f));
    x = vminq_f32(x, vdupq_n_f32(1.0f));
    x = vmulq_n_f32(x, 255.0f);
    return vcvtq_u32_f32(vaddq_f32(x, vdupq_n_f32(0.5f)));
}

/* Input and output must be separate. Count is the number of channels. */
static inline void h700_rgba8(uint8_t *dst, const float *src, size_t count)
{
    while (count >= 16) {
        uint16x8_t low = vcombine_u16(vmovn_u32(h700_rgba4(src)),
                                      vmovn_u32(h700_rgba4(src + 4)));
        uint16x8_t high = vcombine_u16(vmovn_u32(h700_rgba4(src + 8)),
                                       vmovn_u32(h700_rgba4(src + 12)));
        vst1q_u8(dst, vcombine_u8(vmovn_u16(low), vmovn_u16(high)));
        src += 16;
        dst += 16;
        count -= 16;
    }
    for (size_t i = 0; i < count; ++i) {
        float x = src[i];
        dst[i] = !(x > 0.0f) ? 0 : x >= 1.0f ? 255 : (uint8_t)(x * 255.0f + 0.5f);
    }
}
#endif
