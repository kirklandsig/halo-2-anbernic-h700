// Two neighboring 32-bit texels can begin on an odd column. In AArch32
// their address does not promise the alignment of an MMX or SSE vector.
#ifndef H2_PIXEL_PAIR
#define H2_PIXEL_PAIR
static inline __m128i h2_pixel_low(const void *p){
    __m128i v=_mm_setzero_si128();
    __builtin_memcpy(&v,p,8);
    return v;
}
static inline __m128 h2_pixel_high(__m128 v,const void *p){
    __builtin_memcpy((unsigned char*)&v+8,p,8);
    return v;
}
#endif
