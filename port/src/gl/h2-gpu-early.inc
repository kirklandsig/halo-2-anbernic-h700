/* Append indexed geometry to the previous direct draw only while its
 * entire state and backing memory remain unchanged. The consumer alone
 * owns this snapshot. An intervening command cancels the opportunity. */
static struct H2Tail {
    struct port_target output;
    struct port_pixel_state const *state;
    unsigned long epoch,scoped;
    uint32_t verified;
    DWORD fog;
    uint64_t alike;
    unsigned valid,alt110,flat;
    struct Light *light;                                /* NULL: it is not in the large texture */
} h2_tail;
static unsigned tail_hits,tail_tries;
/* a mesh's indices, behind those of the batch */
static void put_indices(struct Batch *b){
    uint16_t *restrict const to=b->idx+b->elements;
    const uint16_t *restrict const from=native_indices;
    const unsigned n=native_elements,first=b->vertices;
    for(unsigned j=0;j<n;j++)to[j]=(uint16_t)(first+from[j]);
    b->elements+=n;
}
/* The same, or (ALIKE) the same but for its baked light: that can be another one, if it is in the large texture as well. */
static int h2_same_tail(struct Batch *b,const struct port_target *t,
        struct port_pixel_state const *s,const struct port_vertex_out *v,unsigned count,
        DWORD x,DWORD y,DWORD w,DWORD h,DWORD mask){
    const unsigned valid=h2_tail.valid;
    h2_tail.valid=0;
    if(!valid||!native_elements||!native_indices||!native_primitive||!gpu_epoch||
       has_query||b->query||!b->n||b->n>=DRAWS||!b->vertices||
       b->vertices+count>TRI*3||b->direct+b->vertices!=v||
       h2_tail.verified!=stamp||h2_tail.epoch!=gpu_epoch||
       h2_tail.scoped!=gpu_scoped||h2_tail.fog!=gpu_fog||h2_tail.flat!=gpu_flat)return 0;
    struct Draw *d=&b->draw[b->n-1];
    if(!d->indexed || native_primitive!=d->primitive || d->first+d->count!=b->elements ||
       d->face!=native_face||d->mask!=mask||d->x!=x||d->y!=y||d->w!=w||d->h!=h)return 0;
    const unsigned gap=native_primitive!=GL_TRIANGLES;
    if(!gap && (d->count%3||native_elements%3))return 0;
    if(b->elements+native_elements+gap>6*TRI || memcmp(&h2_tail.output,t,sizeof(*t)))return 0;
    if(h2_tail.state!=s){
        if(!gpu_alike||!h2_tail.alike){
            if(!h2_record_equal(h2_tail.state,s,sizeof(*s)))return 0;
        }else{
            const struct port_sampler *const l=&s->samplers[3],*const was=&h2_tail.state->samplers[3];
            if(gpu_alike!=h2_tail.alike)return 0;
            if(l->bits!=was->bits||l->palette!=was->palette||l->physical!=was->physical||l->width!=was->width||l->height!=was->height||
               l->pitch!=was->pitch||l->size!=was->size||l->levels!=was->levels){
                struct Light *light;
                int bytes;
                if(!h2_tail.light||lookup(l->physical,l->width,l->height,0)||!get_tex((struct port_sampler*)l,0,0,&bytes)||
                   !(light=light_of(got_content,l))||!b->n)return 0;    /* (for a new texture the batch may have been sent off) */
                h2_tail.light=light;
            }
        }
    }
    if(gap){b->idx[b->elements++]=UINT16_MAX;++restarted;}
    put_indices(b);
    d->count+=gap+native_elements;
    d->high=b->vertices+count-1;
    if(h2_tail.light){light_mark(v,count,&h2_tail.light->at);light_check(v,count,h2_tail.light);}
    b->vertices+=count;
    ++idraws;iunique+=count;iall+=native_elements;
    ntriangle+=gap?native_elements-2:native_elements/3;
    ++ndraw;++native_calls;native_vertices+=count;
    ++tail_hits;
    // A successful append must advance the reference too.
    h2_tail.state=s;
    h2_tail.alike=gpu_alike;
    h2_tail.valid=1;
    return 1;
}
static void h2_record_tail(const struct port_target *t,struct port_pixel_state const *s,struct Light *light){
    h2_tail.alt110=current103?current103->alt:0;
    h2_tail.output=*t;
    h2_tail.state=s;
    h2_tail.alike=gpu_alike;
    static unsigned retained;
    if(!(++retained%131072))
        fprintf(stderr,"H2PIN saved %u copies of %u bytes\n",retained,(unsigned)sizeof(*s));
    h2_tail.epoch=gpu_epoch;
    h2_tail.scoped=gpu_scoped;
    h2_tail.verified=stamp;
    h2_tail.fog=gpu_fog;
    h2_tail.flat=gpu_flat;
    h2_tail.light=light;
    h2_tail.valid=1;
}
