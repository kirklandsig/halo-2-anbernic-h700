/* Coherent stream variant for the CubeXX. Keep the original screen
 * position, depth, all four texture vectors, fog and size in float32.
 * Only diffuse and specular are passed through a half format. */
#include <arm_neon.h>
enum { H2_COLOR_STRIDE=104 };
static inline void h2_pack_colors(unsigned char *restrict dst,const void *restrict records,unsigned n){
    const unsigned char *p=records;
    for(unsigned j=0;j<n;j++,p+=120,dst+=H2_COLOR_STRIDE){
        float32x4_t diffuse,specular;
        memcpy(&diffuse,p+16,16);
        memcpy(&specular,p+32,16);
        const float16x8_t both=vcombine_f16(vcvt_f16_f32(diffuse),vcvt_f16_f32(specular));
        vst1q_u8(dst,vld1q_u8(p));
        vst1q_u8(dst+16,vreinterpretq_u8_f16(both));
        vst1q_u8(dst+32,vld1q_u8(p+48));
        vst1q_u8(dst+48,vld1q_u8(p+64));
        vst1q_u8(dst+64,vld1q_u8(p+80));
        vst1q_u8(dst+80,vld1q_u8(p+96));
        vst1_u8(dst+96,vld1_u8(p+112));
    }
}
static unsigned h2_color_offset(unsigned i){
    if(i<3)return i==0?0:8+8*i;
    return i==8 ? 92 : 16*i-16;
}
