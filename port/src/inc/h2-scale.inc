// Use the same scaled boundaries for adjacent scissor rectangles and storage.
// The new ratio is fixed before the first target is created.
static unsigned extent(unsigned n){
    return half_size==2?n-n/4:half_size?n-n/2:n;
}
// First covered source item for each scaled texel.
static unsigned source_item(unsigned j){
    return half_size==2?j+j/3:half_size?j*2:j;
}
static unsigned sample_item(unsigned i,unsigned small){
    if(half_size!=2)return half_size?i/2:i;
    unsigned x=extent(i);return x<small?x:small-1;
}
static void restore_target(void *dest,unsigned pitch,unsigned w,unsigned h){
    if(!w||!h)return;
    const unsigned tw=extent(w),th=extent(h);
    unsigned char *top=dest;
    for(unsigned j=0;j<th;++j)swap_rb((uint32_t*)(top+(size_t)j*pitch),tw);
    // Destination indices are never below the corresponding source. Walk
    // both axes backward so reused rows and texels remain intact.
    for(unsigned j=h;j--;){
        const uint32_t *src=(const uint32_t*)(top+(size_t)sample_item(j,th)*pitch);
        uint32_t *dst=(uint32_t*)(top+(size_t)j*pitch);
        for(unsigned i=w;i--;)dst[i]=src[sample_item(i,tw)];
    }
}
