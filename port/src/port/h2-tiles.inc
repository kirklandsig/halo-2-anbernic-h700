/* A 4 x 4 Morton tile consists of four adjacent 2 x 2 squares. Swapping
   lanes 1 and 2 in each pair of 128-bit vectors is its own inverse. */
#include <stdint.h>
#include <arm_neon.h>
static inline void h2_pair458(uint8_t *to0,uint8_t *to1,const uint8_t *from0,const uint8_t *from1){
    uint8x16_t a=vld1q_u8(from0),b=vld1q_u8(from1);
    vst1q_u8(to0,vcombine_u8(vget_low_u8(a),vget_low_u8(b)));
    vst1q_u8(to1,vcombine_u8(vget_high_u8(a),vget_high_u8(b)));
}
static int h2_tiles458(uint8_t *memory,uint8_t *rows,unsigned w,unsigned h,unsigned pitch,
                        unsigned band,unsigned bands,unsigned back){
    if(!memory || !rows || w<4 || h<4 || w>4096 || h>4096 || (w&(w-1)) || (h&(h-1))
       || pitch<4*w || pitch>65536 || !bands || band>=bands || back>1)return 0;
    /* Disjoint allocations only. Leave odd rectangles and aliases to the original path. */
    uintptr_t a=(uintptr_t)memory,b=(uintptr_t)rows;
    if(a<b ? b-a<4*w*h : a-b<pitch*h)return 0;
    const unsigned mx=port_swizzle(w-1,0,w,h)&~15u;
    for(unsigned y=0;y<h;y+=4){
        if(bands>1 && (y/16)%bands!=band)continue;
        const unsigned down=port_swizzle(0,y,w,h);
        unsigned across=0;
        uint8_t *p=rows+y*pitch;
        if(!back){
            for(unsigned x=0;x<w;x+=4,p+=16,across=(across-mx)&mx){
                uint8_t *q=memory+4*(down|across);
                h2_pair458(p,p+pitch,q,q+16);
                h2_pair458(p+2*pitch,p+3*pitch,q+32,q+48);
            }
        }else{
            for(unsigned x=0;x<w;x+=4,p+=16,across=(across-mx)&mx){
                uint8_t *q=memory+4*(down|across);
                h2_pair458(q,q+16,p,p+pitch);
                h2_pair458(q+32,q+48,p+2*pitch,p+3*pitch);
            }
        }
    }
    return 1;
}
