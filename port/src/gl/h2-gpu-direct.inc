#ifndef H700_QUADS_562_H
#define H700_QUADS_562_H
#include <stdint.h>
/* Generate a single shared table on the producer. Each group keeps its
   original diagonal, winding, vertex values and sequence. */
enum { H700_QUAD_LIMIT=6144, H700_QUAD_ELEMENTS=H700_QUAD_LIMIT/4*6 };
static const uint16_t *h700_quad_indices(unsigned corners,unsigned indexed) {
    if(indexed || corners<4 || corners>H700_QUAD_LIMIT || corners%4)return 0;
    static uint16_t base[H700_QUAD_ELEMENTS];
    static int ready;
    if(!ready){
        for(unsigned i=0,j=0;i<H700_QUAD_LIMIT;i+=4){
            base[j++]=i; base[j++]=i+1; base[j++]=i+2;
            base[j++]=i; base[j++]=i+2; base[j++]=i+3;
        }
        ready=1;
    }
    return base;
}
#endif

_Static_assert(H700_QUAD_LIMIT<=DIRECT_TAIL && H700_QUAD_LIMIT<=TRI*3 && TRI*3<UINT16_MAX,"vertex limit");
_Static_assert(H700_QUAD_ELEMENTS<=6*TRI && H700_QUAD_ELEMENTS*sizeof(uint16_t)<=STORAGE*sizeof(*storage),"index limit");

/* The port already produced window coordinates. Keep runs of vertices in
 * their natural order and let the GPU assemble and clip triangles. Preserve
 * the CPU path on a swizzled surface, on a depth plane with an offset, in
 * visibility tests, and for the port's point, line and quad expansion. */
_Static_assert(sizeof(struct port_vertex_out)==30*sizeof(float),"vertex stride");
_Static_assert(offsetof(struct port_vertex_out, fog)==28*sizeof(float),"fog slot");
extern __typeof__(port_target_draw) __real_port_target_draw;
static _Thread_local const uint16_t *draw_ids;
static _Thread_local unsigned draw_elements;
static _Thread_local const uint16_t *quads1242;
/* Build only the element stream for a complete quad list. Geometry stays
 * in first-use order. The existing 6-per-4 table defines both triangles. */
static unsigned remap1242(uint16_t *out,const uint16_t *ids,unsigned corners,
                          unsigned count,const uint16_t *ref,int verify){
    if(!ids||!out||!ref||corners<=4096||corners>6144||(corners&3)||
       !count||count>=corners)return 0;
    unsigned length=corners/4*6;
    for(unsigned i=0,j=0;i<corners;i+=4,j+=6){
        uint16_t a=ids[i],b=ids[i+1],c=ids[i+2],d=ids[i+3];
        out[j]=a;out[j+1]=b;out[j+2]=c;
        out[j+3]=a;out[j+4]=c;out[j+5]=d;
    }
    if(verify){
        for(unsigned j=0;j<length;++j){
            if(ref[j]>=corners||out[j]!=ids[ref[j]]||out[j]>=count)return 0;
        }
    }
    return length;
}

// Caller has the gate. read_count covers the command currently held by
// the consumer. Never inspect that command, or cross an action or a wrap.
static int fold920(struct Cmd *c,unsigned pattern) {
    if((unsigned)(written-read_count)<2 || c!=&queue[written%QSIZE] ||
       c->kind!=QVERTEX||c->later||!c->has_pixel||c->query||!c->state||
       !c->epoch||c->primitive!=GL_TRIANGLES||c->element_offset!=UINT32_MAX||
       !c->count||c->count%4||c->count>H700_QUAD_LIMIT||
       c->elements!=6u*(c->count/4u)||c->state==&c->pixel||
       h2_prev.value!=c->state||h2_prev.seq!=written+1||!h2_prev.span) return 0;
    struct Cmd *p=queue+(written-1u)%QSIZE;
    if(p->kind!=QVERTEX||p->later||!p->has_pixel||p->query||
       p->element_offset!=UINT32_MAX||p->primitive!=c->primitive||
       !p->count||p->count%4||p->count>H700_QUAD_LIMIT-c->count||
       p->elements!=6u*(p->count/4u)||p->state!=c->state||
       p->epoch!=c->epoch||p->scoped_epoch!=c->scoped_epoch||p->fog!=c->fog||
       p->face!=c->face||p->mask!=c->mask||p->x!=c->x||p->y!=c->y||
       p->w!=c->w||p->h!=c->h||p->enabled!=pattern||
       p->end!=c->end||p->begin+p->count!=c->begin||
       p->direct_end+c->count!=c->direct_end||
       c->begin+c->count>DIRECT_CAPACITY||
       memcmp(&p->target,&c->target,sizeof p->target)||
       (pattern&&memcmp(p->pattern,c->pattern,sizeof p->pattern)))return 0;
    // All vertices are in the original order with the original diagonal.
    // No new reference is needed. They use the identical state owner and
    // the existing resource fences cover the entire command.
    p->count+=c->count;
    p->elements+=c->elements;
    p->direct_end=c->direct_end;
    --h2_prev.seq;
    --h2_prev.span;
    return 1;
}

static unsigned viewed920,attempts920,combined920,vertices920;
static int append920(struct Cmd *c){
    int folded=0;
    if(c->has_pixel&&c->state!=&c->pixel&&c->state==h2_prev.value&&h2_prev.span){
        ++attempts920;
        unsigned on=h2_copy_pattern(c->pattern);
        pthread_mutex_lock(&gate);
        folded=fold920(c,on);
        if(folded){
            remember_progress();
            if(written-read_count>=12)nudge();
        }
        pthread_mutex_unlock(&gate);
        if(folded){++combined920;vertices920+=c->count;}
    }
    if(!(++viewed920&65535u))
        fprintf(stderr,"H2FOLD920 %u %u %u %u\n",viewed920,attempts920,combined920,vertices920);
    return folded;
}

// Only x, y and w participate in this guard. Reduce the absolute bit patterns
// with unsigned min/max so that an infinity or NaN always fails.
#include <arm_neon.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
_Static_assert(offsetof(struct port_vertex_out,x)==0 && offsetof(struct port_vertex_out,y)==4 &&
               offsetof(struct port_vertex_out,w)==12 && sizeof(float)==4,"expected position layout");
static inline unsigned bits850(float f){unsigned n; memcpy(&n,&f,4);return n;}
static inline int clip850(const struct port_vertex_out *v,unsigned n,float near){
    unsigned j=0;
    int cut=0;
    if(n>=4){
        uint32x4_t hi=vdupq_n_u32(0),lo=vdupq_n_u32(~0u),sign=vdupq_n_u32(0x7fffffffu);
        float32x4_t ws=vdupq_n_f32(1.e20f);
        for(;j<=n-4;j+=4){
            uint32x4_t a,b,c,d;
            memcpy(&a,v+j,16);memcpy(&b,v+j+1,16);
            memcpy(&c,v+j+2,16);memcpy(&d,v+j+3,16);
            uint32x4_t x=vandq_u32(a,sign),y=vandq_u32(b,sign),z=vandq_u32(c,sign),w=vandq_u32(d,sign);
            hi=vmaxq_u32(hi,vmaxq_u32(vmaxq_u32(x,y),vmaxq_u32(z,w)));
            lo=vminq_u32(lo,vminq_u32(vminq_u32(x,y),vminq_u32(z,w)));
            float32x4_t aw=vreinterpretq_f32_u32(vzipq_u32(a,b).val[1]);
            float32x4_t bw=vreinterpretq_f32_u32(vzipq_u32(c,d).val[1]);
            ws=vminq_f32(ws,vcombine_f32(vget_high_f32(aw),vget_high_f32(bw)));
        }
        if(vgetq_lane_u32(hi,0)>=bits850(1.e15f)||vgetq_lane_u32(hi,1)>=bits850(1.e15f)||
           vgetq_lane_u32(hi,3)>=bits850(1.e20f)||vgetq_lane_u32(lo,3)<=bits850(1.e-10f))return -1;
        float32x2_t pair=vmin_f32(vget_low_f32(ws),vget_high_f32(ws));
        cut=vget_lane_f32(vpmin_f32(pair,pair),0)<near;
    }
    for(;j<n;j++){
        const float w=v[j].w;
        if(!(fabsf(w)>1.e-10f && fabsf(w)<1.e20f && fabsf(v[j].x)<1.e15f && fabsf(v[j].y)<1.e15f))return -1;
        cut|=w<near;
    }
    return cut;
}
void __wrap_port_target_draw(D3DPRIMITIVETYPE primitive,const struct port_vertex_out *v,unsigned count){
    GLenum mode=0;
    const uint16_t *quad=primitive==D3DPT_QUADLIST?h700_quad_indices(count,draw_elements):NULL;
    static unsigned accepted,corners,slow_calls,slow_vertices,slow_quad,slow_query;
    static unsigned large_total,large_ok,large_bad;
    if(quad&&count>4096)++large_total;
    const int indexed1242=quads1242&&draw_ids==quads1242&&primitive==D3DPT_QUADLIST;
    if(indexed1242){
        if(quad||draw_elements<=4096||draw_elements>6144||(draw_elements&3)||count>=draw_elements)abort();
        mode=GL_TRIANGLES;
    }
    if(quad)mode=GL_TRIANGLES;
    if(primitive==D3DPT_TRIANGLELIST)mode=GL_TRIANGLES;
    if(primitive==D3DPT_TRIANGLESTRIP)mode=GL_TRIANGLE_STRIP;
    if(primitive==D3DPT_TRIANGLEFAN)mode=GL_TRIANGLE_FAN;
    struct port_target t;
    static int enabled=-1;
    if(enabled<0)enabled=getenv("H2_DIRECT")!=NULL;
    if(!enabled||!mode||count<3||count>3*TRI||!v||port_visibility_serial()||
        !port_target_describe((struct D3DPixelContainer const *)port_graphics.render_target,&t)||!queued())goto normal;
    if(D3D__RenderState[D3DRS_ZENABLE]==1)goto normal;
    unsigned retain588,sequence588=written;
    struct Cmd *pending904=reserve(QVERTEX,&t,0);
    int active=preview588(pending904,sequence588,&retain588);
    struct port_pixel_state *pixel=pending904->state;
    if(sequence588!=written)abort();
    if(active&&(pixel->depth==1||pixel->depth_offset))goto normal;
    static int hardware=-1;
    static unsigned crossing,submitted;
    if(hardware<0)hardware=getenv("H2_FIXED_W")&&getenv("H2_CLIP_W");
    if(hardware&&active&&pixel->depth==2&&pixel->depth_near_test>=1.f&&pixel->depth_far>pixel->depth_near_test){
        /* The homogeneous clip uses the original W. Preserve the port's
         * fallback if any projected value cannot safely be reconstructed. */
        int cut=clip850(v,count,pixel->depth_near);
        static unsigned samples850,checks850;
        unsigned step850=++samples850;
        if(step850<=512 || !(step850%127u) || cut){
            int reference850=cut;
            {
        int cut=0;
        for(unsigned i=0;i<count;i++){
            const float w=v[i].w;
            if(!(fabsf(w)>1.e-10f && fabsf(w)<1.e20f && fabsf(v[i].x)<1.e15f && fabsf(v[i].y)<1.e15f)){cut=-1;break;}
            cut|=w<pixel->depth_near;
        }

                if(cut!=reference850)abort();
            }
            ++checks850;
        }
        if(!(step850&65535))fprintf(stderr,"H2CLIP850 %u %u\n",step850,checks850);
        if(cut<0)goto normal;
        crossing+=cut;
        if((++submitted&65535)==0)fprintf(stderr,"H2CLIP %u of %u lists cross the near plane\n",crossing,submitted);
    }else if(active&&pixel->depth==2){
        float near=pixel->depth_near>0.f?pixel->depth_near:1.f;
        for(unsigned i=0;i<count;i++)if(!(v[i].w>=near))goto normal;
    }else for(unsigned i=0;i<count;i++)if(!(v[i].w>0.f))goto normal;
    D3DVIEWPORT8 const *viewport=&port_graphics.viewport;
    DWORD x=viewport->X,y=viewport->Y;
    if(x>=t.width||y>=t.height)return;
    port_target_window_answer();
    if(sequence588!=written)goto normal;
    size_t bytes=sizeof(*v)*count;
    struct Cmd *c;
    if(quad){
        // The producer has initialized the table before this publish.
        c=reserve_vertices(&t,count,NULL,0);
        c->element_offset=UINT32_MAX;
        c->elements=6*(count/4);
        ++accepted;corners+=count;
        if(count>4096){
            ++large_ok;
            if(large_total==1||!(large_total&63))
                fprintf(stderr,"H2BIG %u %u %u %u %u\n",(unsigned)port_graphics.swaps,large_total,large_ok,large_bad,count);
        }
    }else if(indexed1242){
        static uint16_t packed1242[9216];
        static unsigned accepted1242,checked1242,emitted1242,original1242;
        unsigned seq=++accepted1242;
        int verify=1;
        const uint16_t *ref=h700_quad_indices(draw_elements,0);
        unsigned used=remap1242(packed1242,draw_ids,draw_elements,count,ref,verify);
        if(!used||used>H700_QUAD_ELEMENTS)abort();
        checked1242+=verify;
        emitted1242+=count;
        original1242+=draw_elements;
        c=reserve_vertices(&t,count,packed1242,used);
        if(verify&&(c->elements!=used||c->element_offset==UINT32_MAX||
            memcmp(storage+c->element_offset,packed1242,used*sizeof(uint16_t))))abort();
        if(seq==1||!(seq&63u))
            fprintf(stderr,"H2ELEM1242 %u %u %u %u\n",seq,checked1242,emitted1242,original1242);
    }else c=reserve_vertices(&t,count,draw_ids,draw_elements);
    c->x=x;c->y=y;
    c->w=viewport->Width<t.width-x?x+viewport->Width:t.width;
    c->h=viewport->Height<t.height-y?y+viewport->Height:t.height;
    c->mask=(D3D__RenderState[D3DRS_COLORWRITEENABLE]&0x01010101u)*0xffu;
    c->face=D3D__RenderState[D3DRS_CULLMODE];
    c->primitive=mode;c->count=count;
    c->has_pixel=active;
    if(c!=pending904 || sequence588!=written)abort();
    if(active){
        accept904(c,pixel,retain588);
        static unsigned inline904,refs904,total904;
        if(c->state==&c->pixel)inline904++;else refs904++;
        if(!(++total904&65535u))fprintf(stderr,"H2INLINE916 %u %u %u\n",total904,inline904,refs904);
    }
    static unsigned reused,raw;
    static uint64_t saved;
    if(v!=stream+c->begin)memcpy(stream+c->begin,v,bytes);
    else {++reused;saved+=bytes;}
    if((++raw&65535)==0)
        fprintf(stderr,"H2VIEW %u of %u draws, %llu MiB copy avoided\n",reused,raw,(unsigned long long)(saved>>20));
    if(indexed1242) {
        static unsigned ok1311;
        if(++ok1311<=4 || !(ok1311&31u))
            fprintf(stderr,"H2NATIVE1311 %u %u %u %u\n",(unsigned)port_graphics.swaps,ok1311,count,draw_elements);
    }
    if(!quad||!append920(c))publish(c);
    port_memory_changes();own_draws++;
    return;
normal:
    if(quad&&count>4096){
        ++large_bad;
        if(large_total==1||!(large_total&63))
            fprintf(stderr,"H2BIG %u %u %u %u %u\n",(unsigned)port_graphics.swaps,large_total,large_ok,large_bad,count);
    }
    slow_vertices+=draw_elements?draw_elements:count;
    if(primitive==D3DPT_QUADLIST)slow_quad+=draw_elements?draw_elements:count;
    if(port_visibility_serial())slow_query+=draw_elements?draw_elements:count;
    if(!(++slow_calls%4096))
        fprintf(stderr,"H2QUADSYNC calls %u corners %u fallback %u vertices %u quads %u query %u\n",
                accepted,corners,slow_calls,slow_vertices,slow_quad,slow_query);
    const int timed1309=primitive==D3DPT_QUADLIST && draw_elements>4096 && draw_elements<=6144 && !(draw_elements&3);
    const double start1309=timed1309?now():0.;
    const unsigned orig1309=count;
    if(draw_elements){
        /* First appearances are assigned in increasing order. Thus each
         * source index is <= its destination. Expand back to front into
         * the still unpublished full-size region on every CPU fallback. */
        struct port_vertex_out *data=(struct port_vertex_out*)v;
        for(unsigned i=draw_elements;i--;)data[i]=data[draw_ids[i]];
        count=draw_elements;
    }
    const double begin1309=timed1309?now():0.;
    __real_port_target_draw(primitive,v,count);
    if(timed1309) {
        const double stop1309=now();
        static unsigned checked1309;
        ++checked1309;
        if(checked1309<=16 || !(checked1309&7u) || stop1309-start1309>.009)
            fprintf(stderr,"H2TIME1309 %u %u %u %u %.0f %.0f\n",(unsigned)port_graphics.swaps,
                checked1309,orig1309,count,(begin1309-start1309)*1.e6,(stop1309-begin1309)*1.e6);
    }
}
void h2_draw_unique(D3DPRIMITIVETYPE primitive,struct port_vertex_out *data,
                    unsigned unique,const uint16_t *map,unsigned count){
    draw_ids=map;draw_elements=count;
    __wrap_port_target_draw(primitive,data,unique);
    draw_ids=NULL;draw_elements=0;
}

void h2_draw_quads1242(D3DPRIMITIVETYPE primitive,struct port_vertex_out *data,
                        unsigned unique,const uint16_t *map,unsigned count){
    if(quads1242||!map||draw_elements||draw_ids||primitive!=D3DPT_QUADLIST)abort();
    quads1242=map;
    h2_draw_unique(primitive,data,unique,map,count);
    quads1242=NULL;
}
