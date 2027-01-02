/* These records belong to one draw. Compare the complete object
 * representation, including padding. Equal leading/trailing flags
 * alone never allow coalescing two submissions. */
#include <arm_neon.h>
#include <stddef.h>
#include <string.h>
static inline uint8x16_t h2_x32(const unsigned char *a,const unsigned char *b){
    uint8x16_t first=veorq_u8(vld1q_u8(a),vld1q_u8(b));
    uint8x16_t last=veorq_u8(vld1q_u8(a+16),vld1q_u8(b+16));
    return vorrq_u8(first,last);
}
static inline int h2_different(uint8x16_t x){
    uint32x4_t raw=vreinterpretq_u32_u8(x);
    uint32x2_t dif=vorr_u32(vget_low_u32(raw),vget_high_u32(raw));
    return (vget_lane_u32(dif,0)|vget_lane_u32(dif,1))!=0;
}
static inline int h2_record_equal(const void *av,const void *bv,size_t n){
    const unsigned char *a=av,*b=bv;
    if(n<64)return !n||memcmp(a,b,n)==0;
    if(h2_different(vorrq_u8(h2_x32(a,b),h2_x32(a+n-32,b+n-32))))return 0;
    a+=32;b+=32;n-=64;
    uint8x16_t x=vdupq_n_u8(0),y=x;
    while(n>=128){
        x=vorrq_u8(x,vorrq_u8(h2_x32(a,b),h2_x32(a+32,b+32)));
        y=vorrq_u8(y,vorrq_u8(h2_x32(a+64,b+64),h2_x32(a+96,b+96)));
        a+=128;b+=128;n-=128;
    }
    while(n>=32){
        x=vorrq_u8(x,h2_x32(a,b));
        a+=32;b+=32;n-=32;
    }
    /* For a short remainder, overlap with the checked suffix. */
    if(n)y=vorrq_u8(y,h2_x32(a,b));
    return !h2_different(vorrq_u8(x,y));
}
