/* Decode P8 directly from the original one-byte texture with 256 ARGB entries.
 * The swizzled representation interleaves the bits up to the shorter side.
 * Select the original decoder for volumes, unusual layouts or truncated data. */
#ifndef H2_PALETTE712_H
#define H2_PALETTE712_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error This decoder writes little-endian RGBA bytes.
#endif
static inline int palette712(const uint8_t *src,size_t n,size_t pitch,
                             const void *colors,size_t palette_bytes,unsigned tiled,
                             unsigned w,unsigned h,uint8_t *dest,size_t capacity){
    if(!src||!dest||!w||!h||w>16384||h>16384||capacity/4/w<h||
       tiled>1||(colors&&palette_bytes<1024))return 0;
    if(tiled){
        if((w&(w-1))||(h&(h-1))||(size_t)w*h>n)return 0;
    }else if(pitch<w||n<w||(n-w)/pitch<h-1)return 0;
    if(!colors){memset(dest,0,(size_t)4*w*h);return 1;}
    uint32_t rgba[256];
    for(unsigned i=0;i<256;i++){
        uint32_t c;
        memcpy(&c,(const uint8_t *)colors+4*i,4);
        rgba[i]=(c&0xff00ff00u)|((c>>16)&255u)|((c&255u)<<16);
    }
    if(!tiled||w==1||h==1){
        for(unsigned y=0;y<h;y++){
            const uint8_t *row=src+y*(tiled?(size_t)w:pitch);
            for(unsigned x=0;x<w;x++)memcpy(dest+4*x,rgba+row[x],4);
            dest+=4*w;
        }
        return 1;
    }
    const unsigned small=w<h?w:h;
    const unsigned both=small*small-1u,full=w*h-1u;
    const unsigned mx=(both&0x55555555u)|(w>h?(full^both):0u);
    const unsigned my=full^mx;
    /* After the first two interleaved bits, every group of four indices
     * makes two adjacent pixels in each of two consecutive output rows. */
    const unsigned ax=mx&~3u,ay=my&~3u;
    unsigned sy=0;
    for(unsigned y=0;y<h;y+=2){
        unsigned sx=0;
        uint8_t *next=dest+4*w;
        for(unsigned x=0;x<w;x+=2){
            const uint8_t *p=src+(sx|sy);
            memcpy(dest+4*x,rgba+p[0],4);
            memcpy(dest+4*x+4,rgba+p[1],4);
            memcpy(next+4*x,rgba+p[2],4);
            memcpy(next+4*x+4,rgba+p[3],4);
            sx=(sx-ax)&ax;
        }
        sy=(sy-ay)&ay;
        dest=next+4*w;
    }
    return 1;
}
#endif
