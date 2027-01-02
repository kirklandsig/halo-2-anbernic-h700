// Read two indexed positions in a 24-byte group with either two 4-byte
// or two 8-byte attributes. No alignment hint or extra byte on the tail.
// Clang otherwise mixes integer and vector accesses on each 12-byte stream.
#if defined(__arm__) && defined(__ARM_NEON)
#define H2_DUO(N,READ0,READ1,WRITE) do { \
    for (;j+2<=n;j+=2) { \
        const unsigned p=src[j],q=src[j+1]; \
        BYTE const *a=v+(size_t)12*p,*b=v+(size_t)12*q; \
        __asm__ volatile(READ0 "\n\t" \
                "vld1.8 {d16}, [%[a]]!\n\t" \
                READ1 "\n\t" \
                "vld1.32 {d17[0]}, [%[a]]\n\t" \
                "vld1.32 {d17[1]}, [%[b]]!\n\t" \
                "vld1.8 {d18}, [%[b]]\n\t" \
                WRITE "\n\t" \
                "vst1.8 {d16,d17,d18}, [%[y]]" \
                : [a]"+&r"(a),[b]"+&r"(b) \
                : [u]"r"(u+(size_t)(N)*p),[v]"r"(u+(size_t)(N)*q), \
                  [x]"r"(x+(N)*j),[y]"r"(y+12*j) \
                : "memory","d16","d17","d18","d20","d21"); \
    } \
}while(0)
#define H2_DUOS(W,Z) do { \
    if((W)==4 && (Z)==12)H2_DUO(4,"vld1.32 {d20[0]}, [%[u]]","vld1.32 {d20[1]}, [%[v]]","vst1.8 {d20}, [%[x]]"); \
    if((W)==8 && (Z)==12)H2_DUO(8,"vld1.8 {d20}, [%[u]]","vld1.8 {d21}, [%[v]]","vst1.8 {d20,d21}, [%[x]]"); \
}while(0)
#else
#define H2_DUOS(W,Z) do {}while(0)
#endif

/* Use each index for two attribute streams. Both snapshots are private
 * to this job. Do not rely on alignment or read an extra byte at a tail. */
struct H2PairCopy { BYTE *to; BYTE const *first; unsigned width; };
static unsigned pair_batches,pair_values,single_batches;
static inline void h2_one_copy(struct H2PairCopy *p,UINT const *src,
                               unsigned n,unsigned start,unsigned padded){
    ++single_batches;
    h2_read_whole(p->to,p->first,n,start,padded,src,p->width);
}
static __attribute__((noinline)) void h2_both_copy(struct H2PairCopy a,struct H2PairCopy b,
                                   UINT const *restrict src,unsigned n,unsigned start,unsigned padded){
    if(a.width>b.width){struct H2PairCopy tmp=a;a=b;b=tmp;}
    BYTE *restrict x=a.to,*restrict y=b.to;
    BYTE const *const u=a.first,*const v=b.first;
    ++pair_batches;pair_values+=n;
#define H2_LOAD(W,Z,J) do{ \
    unsigned input=src[(J)]; \
    memcpy(x+(W)*(J),u+(size_t)(W)*input,(W)); \
    memcpy(y+(Z)*(J),v+(size_t)(Z)*input,(Z)); \
}while(0)
#define H2_BOTH(W,Z) case ((W)*16+(Z)):{ \
    unsigned j=0; H2_DUOS(W,Z); \
    for(;j+2<=n;j+=2){H2_LOAD(W,Z,j);H2_LOAD(W,Z,j+1);} \
    if(j<n)H2_LOAD(W,Z,j); \
    for(j=n;j<padded;++j){memcpy(x+(W)*j,x+(W)*start,W);memcpy(y+(Z)*j,y+(Z)*start,Z);} \
    return; }
    switch(a.width*16+b.width){
        H2_BOTH(4,4) H2_BOTH(4,8) H2_BOTH(4,10) H2_BOTH(4,12)
        H2_BOTH(8,8) H2_BOTH(8,10) H2_BOTH(8,12)
        H2_BOTH(10,10) H2_BOTH(10,12) H2_BOTH(12,12)
        default:__builtin_trap();
    }
#undef H2_BOTH
#undef H2_LOAD
}
