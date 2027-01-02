/* A mesh of the level or of a model feeds its vertex programs the same numbers picture after picture, and they lie scattered: each vertex takes
 * its own from up to five places of memory, and waits for each. Gathered once (h2-unit-gather.inc) they are kept, as long as the game's cache of
 * geometry keeps the block they come from: nothing else changes what is in there. The game's thread says what the cache gives away. */
enum { KEPT=2048, KEPT_WAYS=2, KEPT_FIELDS=8, KEPT_PAGES=8, KEPT_LEAST=12, KEPT_ROOM=8u<<20, KEPT_MESH=65536 /* what one may take */, GEOMETRY_PAGES=2048 };
static atomic_uint geometry_low,geometry_pages,geometry_clock;      /* where the game's cache lies; how often something in it was given away */
static atomic_uint geometry_anew,geometry_turn[GEOMETRY_PAGES];     /* the clock when all of it last went, and each of its pages */
struct Kept {
    unsigned long long key;                         /* of the streams, the vertices taken from them and the inputs wanted */
    unsigned at,half,turn;                          /* the clock when it was gathered; its memory, and how often that has begun anew */
    unsigned short count,pages,page[KEPT_PAGES];
    unsigned char *data;
    void (*decode)(struct H2Packed const *,unsigned,int,float *);
    struct H2PackedRead fields[KEPT_FIELDS];
};
static struct Kept kept[KEPT/KEPT_WAYS][KEPT_WAYS] __attribute__((aligned(64)));
static unsigned char kept_room[2][KEPT_ROOM] __attribute__((aligned(64)));
static unsigned kept_half,kept_used,kept_turn[2],kept_last[2];      /* .last: the ordinal of the last job that reads a half */
static int kept_off=-1,kept_every;                                  /* H2_KEPT=0 does without, 2 compares every mesh with what it comes from */
extern unsigned h2_jobs_made(void),h2_jobs_over(void);              /* (rows.c) */

/* the game's thread, once no recorded draw reads it any more: this memory of the cache is about to hold something else */
void h2_geometry_gone(void const *at,size_t bytes){
    const unsigned from=(unsigned)(uintptr_t)at-atomic_load_explicit(&geometry_low,memory_order_relaxed),end=(unsigned)(((unsigned long long)from+bytes+4095)>>12);
    const unsigned now=atomic_fetch_add_explicit(&geometry_clock,1,memory_order_relaxed)+1;
    for(unsigned i=from>>12;i<end&&i<GEOMETRY_PAGES;i++)atomic_store_explicit(&geometry_turn[i],now,memory_order_relaxed);
}
/* and where the cache is from now on; nothing is in it yet */
void h2_geometry_at(void const *at,size_t bytes){
    const unsigned low=(unsigned)(uintptr_t)at,pages=(unsigned)(bytes>>12);
    atomic_store_explicit(&geometry_low,low,memory_order_relaxed);
    atomic_store_explicit(&geometry_pages,low&4095||pages>GEOMETRY_PAGES?0:pages,memory_order_relaxed);
    atomic_store_explicit(&geometry_anew,atomic_fetch_add_explicit(&geometry_clock,1,memory_order_relaxed)+1,memory_order_relaxed);
}
static int kept_holds(const struct Kept *k){
    if(k->turn!=kept_turn[k->half]||(int)(k->at-atomic_load_explicit(&geometry_anew,memory_order_relaxed))<0)return 0;
    for(unsigned i=0;i<k->pages;i++)if((int)(k->at-atomic_load_explicit(&geometry_turn[k->page[i]],memory_order_relaxed))<0)return 0;
    return 1;
}
/* whether what K keeps is still what the streams have: now and then, and for the first ones always */
static int kept_check(const struct Kept *k,unsigned n,unsigned mask,const UINT *src){
    static unsigned char room[65536] __attribute__((aligned(64)));
    static struct H2Packed fresh;
    fresh.data=room;
    const int form=gather(&fresh,n,mask,src);
    if(!form)return 1;
    if(form==2)fresh.decode(&fresh,0,0,NULL);
    int same=fresh.count==k->count&&fresh.decode==k->decode;
    for(unsigned j=0;j<k->count&&same;j++){
        const struct H2PackedRead *x=k->fields+j,*y=fresh.fields+j;
        same=x->stride==y->stride&&x->reg==y->reg&&x->type==y->type&&x->count==y->count&&x->first-k->data==y->first-room;
        if(same&&(!j||x->first>=x[-1].first+x[-1].stride))same=!memcmp(x->first,y->first,n*x->stride);
    }
    if(!same)fprintf(stderr,"H2KEPT other vertices than it has (%u of %08x); without it from now on\n",n,(unsigned)(uintptr_t)port_stream_reads->first);
    kept_off|=!same;
    return same;
}
static int gather_or_kept(struct H2Packed *restrict dest,unsigned n,unsigned mask,UINT const *restrict src){
    static unsigned looked,found,others,made,anew,why[4];                     /* (few vertices, no list, another memory, in parts of it) */
    if(kept_off<0){const char *const asked=getenv("H2_KEPT");kept_off=asked&&*asked=='0';kept_every=asked&&*asked=='2';}
    const struct port_stream_read *const r=port_stream_reads;
    const unsigned reads=port_stream_read_count,low=atomic_load_explicit(&geometry_low,memory_order_relaxed),pages=atomic_load_explicit(&geometry_pages,memory_order_relaxed);
    /* (the digest stands for the vertices only where they come from a list that is known: h2_distribute) */
    if(n<KEPT_LEAST||!packed_pieces||!h2_indices_digest||!reads||((unsigned)(uintptr_t)r->first-low)>>12>=pages||kept_off){
        ++others;++why[n<KEPT_LEAST?0:!packed_pieces||!h2_indices_digest?1:2];
        return gather(dest,n,mask,src);
    }
    if(!(++looked&65535u)){
        fprintf(stderr,"H2KEPT %u of %u found, %u gathered anew, rooms begun %u times, %u other meshes (%u small, %u without a list, %u %u from elsewhere)\n",
            found,looked,made,anew,others,why[0],why[1],why[2],why[3]);
        looked=found=made=others=why[0]=why[1]=why[2]=why[3]=0;
    }
    unsigned long long key=h2_indices_digest^((unsigned long long)port_graphics.index_base<<32|mask)*0x9e3779b185ebca87ull;
    for(unsigned j=0;j<reads;j++){
        key=(key^(key>>32)^((unsigned long long)(r[j].stride<<16|r[j].reg<<8|r[j].type<<4|r[j].count)<<32|(unsigned)(uintptr_t)r[j].first))*0x9e3779b185ebca87ull;
    }
    struct Kept *const set=kept[(unsigned)(key>>40)%(KEPT/KEPT_WAYS)],*k=set;
    while(k<set+KEPT_WAYS&&(k->key!=key||!kept_holds(k)))k++;
    if(k<set+KEPT_WAYS){
        static unsigned hits;
        if((++hits<=2048||!(hits&255u)||kept_every)&&!kept_check(k,n,mask,src))return gather(dest,n,mask,src);
        ++found;
        dest->decode=k->decode;dest->count=k->count;dest->mask=mask;dest->used1447=0;
        memcpy(dest->fields,k->fields,k->count*sizeof *k->fields);
        memcpy(dest->registers,port_graphics.vertex_registers,sizeof dest->registers);
        kept_last[k->half]=h2_jobs_made();
        return 1;
    }
    /* every stream in the cache, and few enough blocks */
    unsigned least=src[0],most=src[0],page[KEPT_PAGES],count=0;
    for(unsigned i=1;i<n;i++){const unsigned v=src[i];least=v<least?v:least;most=v>most?v:most;}
    for(unsigned j=0;j<reads;j++){
        const unsigned at=((unsigned)(uintptr_t)r[j].first+least*r[j].stride-low)>>12,end=((unsigned)(uintptr_t)r[j].first+most*r[j].stride+15-low)>>12;
        unsigned i=0;
        while(i<count&&page[i]!=at)i++;
        if(end>=pages||at>end||(i==count&&count==KEPT_PAGES)){++others;++why[3];return gather(dest,n,mask,src);}
        page[i]=at;count+=i==count;
    }
    if(kept_used+KEPT_MESH>KEPT_ROOM){
        const unsigned next=kept_half^1;
        if((int)(h2_jobs_over()-kept_last[next])<=0)return gather(dest,n,mask,src);     /* (a job may still read it) */
        kept_half=next;kept_used=0;++kept_turn[next];++anew;
    }
    unsigned char *const data=dest->data;
    const unsigned at=atomic_load_explicit(&geometry_clock,memory_order_relaxed);
    dest->data=kept_room[kept_half]+kept_used;
    const int form=gather(dest,n,mask,src);
    if(!form){dest->data=data;return 0;}
    if(form==2)dest->decode(dest,0,0,NULL);         /* (lays the streams out) */
    kept_used+=(dest->used1447+63u)&~63u;
    dest->used1447=0;
    kept_last[kept_half]=h2_jobs_made();
    ++made;
    if(dest->count>KEPT_FIELDS)return 1;
    k=!kept_holds(set)?set:!kept_holds(set+1)?set+1:set+(made&1);
    *k=(struct Kept){.key=key,.at=at,.half=kept_half,.turn=kept_turn[kept_half],.count=dest->count,.pages=count,.data=dest->data,.decode=dest->decode};
    for(unsigned i=0;i<count;i++)k->page[i]=page[i];
    memcpy(k->fields,dest->fields,dest->count*sizeof *k->fields);
    return 1;
}
