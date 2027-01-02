/* The 48 kHz phase denominator is 375 times 2^19. After dropping
 * those low bits, split a large numerator above bit 22. The high
 * remainder times 2^23 plus the low part is always below 2^32. */
_Static_assert(frame_unit == (375u<<19),"48 kHz phase only");
static inline uint64_t h2_index408(uint64_t x){
    uint64_t v=x>>19;
    if(v<=UINT32_MAX)return (uint32_t)v/375u;
    const uint32_t hi=(uint32_t)(v>>23);
    const uint32_t lo=(uint32_t)v&0x7fffffu;
    const uint32_t carry=((hi%375u)<<23)|lo;
    return ((uint64_t)(hi/375u)<<23)+(carry/375u);
}
static inline unsigned h2_remainder408(uint64_t x,uint64_t q){
    return (uint32_t)x-(uint32_t)q*(uint32_t)frame_unit;
}
/* Called only for an active player with a nonzero step and end>phase.
 * Either the last requested frame is in the span, or compute the exact
 * shorter length. Do not multiply two values wider than 32 bits. */
static inline unsigned h2_take408(uint64_t available,uint64_t step,unsigned n){
    if(!n || (step<=UINT32_MAX && (uint64_t)(n-1)*(uint32_t)step<available))return n;
    const uint64_t left=1+(available-1)/step;
    return left<n?(unsigned)left:n;
}
