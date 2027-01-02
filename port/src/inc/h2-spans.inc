// Copy short, contiguous spans verified by the remap pass without overread.
// Source and destination are disjoint. The last two vector loads can
// overlap the first pair, with the same bytes written to the same offsets.
static inline void h2_span_bytes(BYTE *restrict dst,BYTE const *restrict src,size_t n){
    if(n>=64){
        if(n>384){memcpy(dst,src,n);return;}
        do{
            uint8x16_t a=vld1q_u8(src),b=vld1q_u8(src+16);
            uint8x16_t c=vld1q_u8(src+32),d=vld1q_u8(src+48);
            vst1q_u8(dst,a);vst1q_u8(dst+16,b);
            vst1q_u8(dst+32,c);vst1q_u8(dst+48,d);
            src+=64;dst+=64;n-=64;
        }while(n>=64);
        if(!n)return;
    }
    if(n>=32){
        const uint8x16_t a=vld1q_u8(src),b=vld1q_u8(src+16);
        const uint8x16_t c=vld1q_u8(src+n-32),d=vld1q_u8(src+n-16);
        vst1q_u8(dst,a);vst1q_u8(dst+16,b);
        vst1q_u8(dst+n-32,c);vst1q_u8(dst+n-16,d);
    }else if(n>=16){
        const uint8x16_t a=vld1q_u8(src),b=vld1q_u8(src+n-16);
        vst1q_u8(dst,a);vst1q_u8(dst+n-16,b);
    }else if(n>=8){
        const uint8x8_t a=vld1_u8(src),b=vld1_u8(src+n-8);
        vst1_u8(dst,a);vst1_u8(dst+n-8,b);
    }else if(n>=4){
        memcpy(dst,src,4);memcpy(dst+n-4,src+n-4,4);
    }else if(n){
        dst[0]=src[0];dst[n/2]=src[n/2];dst[n-1]=src[n-1];
    }
}
