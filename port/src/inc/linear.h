/* Linear 16-bit ARGB4444 to RGBA8. No typed word reads or alignment assumptions. */
#ifndef H2_LINEAR716_H
#define H2_LINEAR716_H
#include <stdint.h>
#include <stddef.h>
static inline int linear716(const uint8_t *src,size_t len,size_t pitch,
                            unsigned w,unsigned h,uint8_t *dst,size_t cap){
    if(!src || !dst || !w || !h || w>16384 || h>16384 || cap/4/w<h) return 0;
    size_t bytes=2u*w;
    if(pitch<bytes || len<bytes || (len-bytes)/pitch<h-1) return 0;
    for(unsigned y=0;y<h;y++){
        const uint8_t *p=src+y*pitch;
        for(unsigned x=0;x<w;x++){
            unsigned bg=p[x*2],ar=p[x*2+1];
            dst[4*x]=(uint8_t)((ar&15)*17);
            dst[4*x+1]=(uint8_t)((bg>>4)*17);
            dst[4*x+2]=(uint8_t)((bg&15)*17);
            dst[4*x+3]=(uint8_t)((ar>>4)*17);
        }
        dst+=4*w;
    }
    return 1;
}
#endif
