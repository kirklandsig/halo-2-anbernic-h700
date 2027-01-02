// Full-stride reads of an indexed stream. Source and immutable destination
// never overlap. Keep four independent reads ahead of the writes on A53.
// A tail of 2 or 4 bytes never touches the following vertex or any padding.
#define H2_COPY_WORD(N,A,B) __builtin_memcpy((A),(B),N)
#define H2_READ4(N) do { \
    unsigned k=0; \
    for(;k+4<=n;k+=4){ \
        const BYTE *a=first+N*(size_t)src[k],*b=first+N*(size_t)src[k+1]; \
        const BYTE *c=first+N*(size_t)src[k+2],*d=first+N*(size_t)src[k+3]; \
        BYTE *out=to+k*N; \
        if(N==4){ \
            unsigned x,y,z,w; \
            H2_COPY_WORD(4,&x,a); H2_COPY_WORD(4,&y,b); \
            H2_COPY_WORD(4,&z,c); H2_COPY_WORD(4,&w,d); \
            H2_COPY_WORD(4,out,&x); H2_COPY_WORD(4,out+4,&y); \
            H2_COPY_WORD(4,out+8,&z); H2_COPY_WORD(4,out+12,&w); \
        }else{ \
            const uint8x8_t x=vld1_u8(a),y=vld1_u8(b),z=vld1_u8(c),w=vld1_u8(d); \
            if(N==8){ \
                vst1q_u8(out,vcombine_u8(x,y));vst1q_u8(out+16,vcombine_u8(z,w)); \
            }else{ \
                vst1_u8(out,x); H2_COPY_WORD((N>8?N-8:0),out+8,a+8); \
                vst1_u8(out+N,y); H2_COPY_WORD((N>8?N-8:0),out+N+8,b+8); \
                vst1_u8(out+2*N,z); H2_COPY_WORD((N>8?N-8:0),out+2*N+8,c+8); \
                vst1_u8(out+3*N,w); H2_COPY_WORD((N>8?N-8:0),out+3*N+8,d+8); \
            } \
        } \
    } \
    for(;k<n;++k)H2_COPY_WORD(N,to+k*N,first+(size_t)src[k]*N); \
    for(;k<padded;++k)H2_COPY_WORD(N,to+k*N,to+start*N); \
} while(0)
static inline int h2_read_whole(BYTE *restrict to,const BYTE *first,unsigned n,unsigned start,
                                unsigned padded,UINT const *src,unsigned width){
    switch(width){
        case 4:H2_READ4(4);return 1;
        case 8:H2_READ4(8);return 1;
        case 10:H2_READ4(10);return 1;
        case 12:H2_READ4(12);return 1;
        default:return 0;
    }
}
#undef H2_READ4
#undef H2_COPY_WORD
