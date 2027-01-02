/* The mixer's inner loops, in single precision and four values at a time.

   The mix is worked out in floats: their 24 bits are 8 more than the output has, and
   the processor takes four of them where it takes one double. A sound_pair is two
   floats, so a vector holds two frames: left, right, left, right. NEON takes a value
   too small for a normal float as zero, so a tail that dies away costs no more than
   any other sound; the clock thread sets the same for the scalar unit (mixer.c). */
#ifndef H2_SOUND_KERNELS_H
#define H2_SOUND_KERNELS_H
#include <arm_neon.h>
#include "state.h"

/* A stereo voice selects one channel for each send, in list order. */
enum output_side { both_ears, left_channel, right_channel };

/* A path's gain for one block: TO, or a glide from FROM to TO over TOTAL
   frames of which DONE came in the blocks before (routing a gain that has
   arrived, or that does not glide, has DONE == TOTAL == 0). The glide's last frame,
   and any after it, has the end's gain itself. */
struct path_gain {
    struct sound_pair from, to;
    unsigned done, total;
};

static inline struct path_gain plain_gain(struct sound_pair gain)
{
    return (struct path_gain){gain, gain, 0, 0};
}

static inline float32x4_t side_of(float32x4_t v, enum output_side ch)
{
    return ch == left_channel ? vtrnq_f32(v, v).val[0] : ch == right_channel ? vtrnq_f32(v, v).val[1] : v;
}

static inline struct sound_pair side_pair(struct sound_pair v, enum output_side ch)
{
    return ch == left_channel ? (struct sound_pair){v.left, v.left} :
           ch == right_channel ? (struct sound_pair){v.right, v.right} : v;
}

/* DEST += gain * IN, the gain FIRST + frame * SLOPE */
static inline __attribute__((always_inline)) void add_pairs(struct sound_pair *restrict dest, const struct sound_pair *restrict in,
        unsigned frames, struct sound_pair first, struct sound_pair slope, int moving, enum output_side ch)
{
    float *restrict to = &dest->left;
    const float *restrict from = &in->left;
    float32x4_t gain = {first.left, first.right, first.left + slope.left, first.right + slope.right};
    const float32x4_t step = {2 * slope.left, 2 * slope.right, 2 * slope.left, 2 * slope.right};
    unsigned i = 0;
    for (; i + 4 <= frames; i += 4, to += 8, from += 8) {
        float32x4_t a = side_of(vld1q_f32(from), ch), b = side_of(vld1q_f32(from + 4), ch);
        float32x4_t c = vld1q_f32(to), d = vld1q_f32(to + 4), second = moving ? vaddq_f32(gain, step) : gain;
        vst1q_f32(to, vmlaq_f32(c, a, gain));
        vst1q_f32(to + 4, vmlaq_f32(d, b, second));
        if (moving)
            gain = vaddq_f32(second, step);
    }
    for (; i < frames; ++i) {
        struct sound_pair v = side_pair(in[i], ch);
        dest[i].left += (first.left + i * slope.left) * v.left;
        dest[i].right += (first.right + i * slope.right) * v.right;
    }
}

static inline void add_path(struct sound_pair *dest, const struct sound_pair *in, unsigned frames,
                            const struct path_gain *gain, enum output_side ch)
{
    static const struct sound_pair still = {0, 0};
    unsigned left = gain->done < gain->total ? gain->total - gain->done : 0, moving = left < frames ? left : frames;
    if (moving) {
        double unit = 1.0 / gain->total, back = (left - 1) * unit;
        struct sound_pair slope = {(float)(((double)gain->to.left - gain->from.left) * unit), (float)(((double)gain->to.right - gain->from.right) * unit)};
        struct sound_pair first = {(float)(gain->to.left - ((double)gain->to.left - gain->from.left) * back),
                                   (float)(gain->to.right - ((double)gain->to.right - gain->from.right) * back)};
        if (first.left != 0 || first.right != 0 || slope.left != 0 || slope.right != 0) {
            if (ch == both_ears)
                add_pairs(dest, in, moving, first, slope, 1, both_ears);
            else if (ch == left_channel)
                add_pairs(dest, in, moving, first, slope, 1, left_channel);
            else
                add_pairs(dest, in, moving, first, slope, 1, right_channel);
        }
    }
    if (moving == frames || (gain->to.left == 0 && gain->to.right == 0))
        return;
    dest += moving;
    in += moving;
    frames -= moving;
    if (ch == both_ears)
        add_pairs(dest, in, frames, gain->to, still, 0, both_ears);
    else if (ch == left_channel)
        add_pairs(dest, in, frames, gain->to, still, 0, left_channel);
    else
        add_pairs(dest, in, frames, gain->to, still, 0, right_channel);
}
#endif
