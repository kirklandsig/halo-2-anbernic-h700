// Copy exactly seven bytes, even at the last vertex in the source
// allocation. A pair of overlapping four-byte reads leaves a zero in
// the eighth byte of the job's private record.
static inline void h2_expand7(BYTE *out, const BYTE *p){
    unsigned a,b;
    memcpy(&a,p,4);memcpy(&b,p+3,4);
    b>>=8;
    memcpy(out,&a,4);memcpy(out+4,&b,4);
}
static inline void h2_gather7(BYTE *to,const BYTE *first,unsigned n,unsigned start,
                              unsigned padded,UINT const *src,size_t step){
    unsigned k=0;
    for(;k+4<=n;k+=4){
        if(k+10<n){
            __builtin_prefetch(first+(size_t)src[k+8]*step,0,1);
            __builtin_prefetch(first+(size_t)src[k+10]*step,0,1);
        }
        const BYTE *a=first+(size_t)src[k]*step,*b=first+(size_t)src[k+1]*step;
        const BYTE *c=first+(size_t)src[k+2]*step,*d=first+(size_t)src[k+3]*step;
        h2_expand7(to+8*k,a);h2_expand7(to+8*k+8,b);
        h2_expand7(to+8*k+16,c);h2_expand7(to+8*k+24,d);
    }
    for(;k<n;k++)h2_expand7(to+8*k,first+(size_t)src[k]*step);
    for(;k<padded;k++)memcpy(to+8*k,to+8*start,8);
}
static inline void h2_pad_last(BYTE *to,unsigned n,unsigned padded,unsigned start,unsigned width){
    if(n==padded)return;
    const BYTE *p=to+start*width;
#define H2_PAD(N) case N: for(unsigned k=n;k<padded;k++)memcpy(to+k*N,p,N);return
    switch(width){
        H2_PAD(3);H2_PAD(4);H2_PAD(6);H2_PAD(7);H2_PAD(8);H2_PAD(10);H2_PAD(12);H2_PAD(16);
        default:for(unsigned k=n;k<padded;k++)memcpy(to+k*width,p,width);
    }
#undef H2_PAD
}
