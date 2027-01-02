/* Host-only mixer clock. Fractions are in billionths of a sample. */
static inline uint64_t h2_sample_delta(uint64_t ns,uint64_t *rest){
    // Exactly 48 samples/ms. Retain every fractional sample between blocks.
    if(ns<=89000000 && *rest<1000000000 && !((unsigned)*rest%1000)){
        unsigned time48=(unsigned)ns*48u+(unsigned)*rest/1000u;
        *rest=(time48%1000000u)*1000u;
        return time48/1000000u;
    }
    uint64_t frac=(ns%1000000000u)*48000u+*rest;
    *rest=frac%1000000000u;
    return ns/1000000000u*48000u+frac/1000000000u;
}
static inline int h2_combine_mix(unsigned on,int callbacks,int flush,uint64_t now,uint64_t last){
    // With blocks of four milliseconds, the clock, callbacks
    // and outstanding flushes still pull immediately.
    return on&&!callbacks&&!flush&&now>=last&&(now-last)<4000000;
}
