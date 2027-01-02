/* Magnitudes of IEEE binary32 normals have the same unsigned ordering as
 * positive floats. Both upper bounds also reject infinities and all NaNs. */
#include <arm_neon.h>
static inline uint32_t h2_float_key(float f){
    uint32_t v;__builtin_memcpy(&v,&f,4);return v;
}
static inline uint32x4_t h2_magnitude(__m128 f){
    uint32x4_t bits;__builtin_memcpy(&bits,&f,16);
    return vandq_u32(bits,vdupq_n_u32(0x7fffffff));
}
static inline uint32x4_t h2_bad_lanes(__m128 x,__m128 y,__m128 w,unsigned n){
    uint32x4_t m=h2_magnitude(w);
    uint32x4_t xy=vmaxq_u32(h2_magnitude(x),h2_magnitude(y));
    uint32x4_t valid=vcgtq_u32(m,vdupq_n_u32(h2_float_key(1.e-10f)));
    valid=vandq_u32(valid,vcltq_u32(m,vdupq_n_u32(h2_float_key(1.e20f))));
    valid=vandq_u32(valid,vcltq_u32(xy,vdupq_n_u32(h2_float_key(1.e15f))));
    uint32x4_t ids={0,1,2,3};
    return vbicq_u32(vcltq_u32(ids,vdupq_n_u32(n)),valid);
}
static inline unsigned h2_has_bad_lane(uint32x4_t invalid){
    uint32x2_t pair=vorr_u32(vget_low_u32(invalid),vget_high_u32(invalid));
    return !!(vget_lane_u32(pair,0)|vget_lane_u32(pair,1));
}
