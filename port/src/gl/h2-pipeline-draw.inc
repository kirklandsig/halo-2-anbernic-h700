/* The ends of what a draw can touch, right | bottom << 16 as h2_outside takes them; 0: nothing, or too large to say. */
unsigned h2_draw_ends(const struct port_target *t){
    D3DVIEWPORT8 const *v=&port_graphics.viewport;
    if(v->X>=t->width||v->Y>=t->height)return 0;
    const DWORD right=v->Width<t->width-v->X?v->X+v->Width:t->width,bottom=v->Height<t->height-v->Y?v->Y+v->Height:t->height;
    return right<65536&&bottom<65536?(unsigned)right|(unsigned)bottom<<16:0;
}
/* Called only by the main game thread. Preserve every route which needs
 * the application's synchronous visibility or a native CPU surface. */
extern unsigned h2_flat(void);
extern unsigned h2_job_made;        /* (rows.c) */
int h2_defer_draw(D3DPRIMITIVETYPE primitive,struct port_vertex_out *dst,
    unsigned n,const uint16_t *ids,unsigned count,
    int (*produce)(sem_t *,unsigned *),unsigned *last1248){
    static int enabled=-1;
    if(enabled<0)enabled=h2_native_reclip&&getenv("H2_FIXED_W")&&getenv("H2_CLIP_W")&&getenv("H2_DIRECT");
    GLenum mode=0;
    if(primitive==D3DPT_TRIANGLELIST)mode=GL_TRIANGLES;
    if(primitive==D3DPT_TRIANGLESTRIP)mode=GL_TRIANGLE_STRIP;
    if(primitive==D3DPT_TRIANGLEFAN)mode=GL_TRIANGLE_FAN;
    struct port_target t;
    if(!enabled || !mode || !dst || !ids || n<3 || n>1536 || count<n || count>4096 ||
       port_visibility_serial() || !port_target_describe((struct D3DPixelContainer const *)port_graphics.render_target,&t) ||
       D3D__RenderState[D3DRS_ZENABLE]!=2 || !queued() || dst!=stream+in_ring(vertex_region(n),DIRECT_CAPACITY))return 0;
    D3DVIEWPORT8 const *viewport=&port_graphics.viewport;
    DWORD x=viewport->X,y=viewport->Y;
    if(x>=t.width||y>=t.height)return 0;
    // Complete the reservation before allowing the helper to write, but
    // do not advance the ring on a failed job. Only the producer does this.
    const uint64_t before=stream_published;
    static unsigned accepted1248,normal1248,samples1248;
    static unsigned long long bytes1248;
    const int test1248=last1248&&(accepted1248<128||!((accepted1248+1)&1023u));
    struct Cmd *c=reserve_vertices(&t,n,ids,!last1248||test1248?count:0);
    if(last1248){
        c->read1248=ids;
        c->length=test1248?c->element_offset:UINT32_MAX;
        c->element_offset=UINT32_MAX-1u;c->elements=count;
    }
    // The producer has exclusive use of this slot until publish. Build
    // the sampler descriptors directly inside it. The index bytes remain
    // unpublished too if this draw needs the original CPU path.
    const int active=h2_prepare_shared(c,written);
    struct port_pixel_state *pixel=c->state;
    if(!active || pixel->depth!=2 || pixel->depth_offset ||
       !(pixel->depth_near_test>=1.f&&pixel->depth_far>pixel->depth_near_test)){
        h2_prev.value=NULL;stream_published=before;
        return 0;
    }
    port_target_window_answer();
    if(!c->started){
        if(sem_init(&c->ready,0,0)!=0){h2_prev.value=NULL;stream_published=before;return 0;}
        c->started=1;
    }
    c->primitive=mode;c->face=D3D__RenderState[D3DRS_CULLMODE];
    c->native_type=primitive;c->has_pixel=1;c->count=n;
    c->x=x;c->y=y;
    c->w=viewport->Width<t.width-x?x+viewport->Width:t.width;
    c->h=viewport->Height<t.height-y?y+viewport->Height:t.height;
    c->mask=(D3D__RenderState[D3DRS_COLORWRITEENABLE]&0x01010101u)*0xffu;
    memcpy(c->clip_registers,port_graphics.vertex_constants+10,32);
    // The worker owns this value until it signals the slot. Bit fields
    // carry the scissor's upper ends on input, the decision on output.
    c->unsafe=h2_draw_ends(&t);
    struct Route103 *meta=&trace103[c-queue];
    // This descriptor is protected by the GL slot until the worker posts ready.
    meta->pixel=c->state;
    if(!meta->pixel||meta->pixel!=pixel)abort();
    meta->planPlusOne=0;
    DWORD pattern1206[32];
    meta->choose=(n>=64 && !h2_copy_pattern(pattern1206))?choose103:NULL;
    ask103=meta;
    int sent103=produce(&c->ready,&c->unsafe);
    ask103=NULL;
    if(!sent103){
        h2_prev.value=NULL;stream_published=before;
        return 0;
    }
    c->later=1;
    c->job=h2_job_made;
    c->flat=h2_flat();
    unsigned ticket1248=publish(c);
    // Do not read the command after publication. The producer owns all
    // lease state and cannot replace any slot until this function returns.
    if(last1248){
        *last1248=ticket1248;
        samples1248+=test1248;
        if(!test1248)bytes1248+=2u*count;
        if(++accepted1248==128||!(accepted1248&65535u))
            fprintf(stderr,"H2LEASE1248 %u %u %u %u %llu\n",accepted1248,normal1248,samples1248,denied1248,bytes1248);
    }else ++normal1248;
    port_memory_changes();own_draws++;
    return 1;
}
