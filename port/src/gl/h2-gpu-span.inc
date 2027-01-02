/* Only the submitting thread writes these addresses and the page table.
 * Hold the two repeated surface ranges separately. Fold each old interval
 * back into the page table before reusing its slot: the game's thread may
 * be looking (h2_memory_wait), first at the two ranges and then at the
 * table, so that what moves from here to there is never missed. */
static struct H2SurfaceUse {uint32_t first,end,seq;} latest_surface[2];
static void mark_surface(unsigned slot,const void *ptr,uint64_t len,uint32_t seq){
    if(!ptr||!len)return;
    uint32_t lo=(uintptr_t)ptr;
    if(len-1>UINT32_MAX-lo||len>64u*1024*1024){unknown_access=seq;return;}
    uint32_t first=lo>>12,end=(lo+(uint32_t)len-1)>>12;
    struct H2SurfaceUse *s=latest_surface+slot;
    if(s->first!=first||s->end!=end){
        if(s->seq)for(uint32_t i=s->first;i<=s->end;i++)
            if(last_access[i]<s->seq)last_access[i]=s->seq;
        atomic_thread_fence(memory_order_release);
        s->first=first;s->end=end;
    }
    s->seq=seq;
}
static uint32_t access_through(uint32_t first,uint32_t end){
    uint32_t last=unknown_access;
    for(unsigned j=0;j<2;j++){
        const struct H2SurfaceUse *s=latest_surface+j;
        if(first<=s->end && end>=s->first && last<s->seq)last=s->seq;
    }
    atomic_thread_fence(memory_order_acquire);
    for(uint32_t i=first;i<=end;i++)if(last_access[i]>last)last=last_access[i];
    return last;
}
