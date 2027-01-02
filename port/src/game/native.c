/* Scalar equivalents for the 32-bit game's math on an ARM64 CPU.
   The time base is calibrated by the game at startup. */
#include "h2-native.h"
#include <time.h>
#include "h2-fp-control.h"
u64 h2_time(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return 1000000000ull * ts.tv_sec + ts.tv_nsec;
}
static int bounded(double value) {
    if (!(value >= -2147483648.0 && value < 2147483648.0)) return (-2147483647-1);
    return (int)value;
}
int h2_nearest(float value) { return bounded(__builtin_roundevenf(value)); }
int h2_product(float x, float y) { return bounded(__builtin_roundeven((double)x * y)); }
int h2_trunc(float value) { return bounded(value); }
static float zero_denorm(float value) {
    bits input={.f=value};
    if ((input.u & 0x7f800000u) == 0) input.u &= 0x80000000u;
    return input.f;
}
/* Use the precise reciprocal. The low mantissa bits of the original SSE
   estimates are implementation-specific. Keep signed zero and the upper lanes. */
float h2_rsqrt(float v) { return 1.f / __builtin_sqrtf(zero_denorm(v)); }
float h2_rcp(float v) { return zero_denorm(1.f/zero_denorm(v)); }
lanes h2_rsqrtss(lanes v) { v[0]=h2_rsqrt(v[0]); return v; }
int h2_bsf(u32 x) {return x ? __builtin_ctz(x) : -1;}
int h2_bsr(u32 x) {return x ? 31-__builtin_clz(x) : -1;}

void h2_mask_faults(void){ write_fpscr(read_fpscr() & ~0x9f00u); }
void h2_clear_flags(void){ write_fpscr(read_fpscr() & ~0x9fu); }
