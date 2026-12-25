#ifndef H700_QUADS_562_H
#define H700_QUADS_562_H
#include <stdint.h>
/* Generate a single shared table on the producer. Each group keeps its
   original diagonal, winding, vertex values and sequence. */
enum { H700_QUAD_LIMIT=6144, H700_QUAD_ELEMENTS=H700_QUAD_LIMIT/4*6 };
static const uint16_t *h700_quad_indices(unsigned corners,unsigned indexed) {
    if(indexed || corners<4 || corners>H700_QUAD_LIMIT || corners%4)return 0;
    static uint16_t base[H700_QUAD_ELEMENTS];
    static int ready;
    if(!ready){
        for(unsigned i=0,j=0;i<H700_QUAD_LIMIT;i+=4){
            base[j++]=i; base[j++]=i+1; base[j++]=i+2;
            base[j++]=i; base[j++]=i+2; base[j++]=i+3;
        }
        ready=1;
    }
    return base;
}
#endif
