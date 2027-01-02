struct Draw {
    GLuint program,tex[4],sampler[4];
    unsigned arrays,x,y,w,h,mask,first,count;
    GLenum primitive;unsigned face,indexed;
    int blend,depth,stencil,writes;
    DWORD sf,df,op,blend_color,zfunc;
    DWORD sfail,zfail,pass,stfunc,ref,smask,wmask;
    unsigned low,high,pad[2];   /* an indexed draw's lowest and highest vertex */
};
_Static_assert(sizeof(struct Draw)%16==0,"h2_record_equal");
static struct Batch {
    struct Draw draw[DRAWS];
    float data[DRAWS][256];
    float corners[TRI*3*VF];
    const struct port_vertex_out *direct;
    unsigned n,tris,vertices,elements;
    /* Six TRI source indices, plus at most six TRI copied indices, three
     * TRI new ones and one strip restart per draw. */
    uint16_t idx[15*TRI+DRAWS];
    GLuint color,depth;
    unsigned query;
} pending;
_Static_assert(TRI*3<65535,"draw index");
static unsigned idraws,iunique,iall;
#include "h2-gpu-pass.inc"
/* Visibility readback is consumed by the game's device thread. Query names
 * stay owned by EGL. A slot lives until the game asks for a result or the
 * bounded pool fills. Each draw still gets an individual samples test. */
enum { TESTS=512 };
struct Test { GLuint id; unsigned long serial; unsigned active,result; };
/* The chip tells whether any pixel of a test passed, and not how many. The game divides the number by the pixels that were asked
 * about and takes at most all of them. A lens flare's are no more than this, and one that is seen is seen whole. The water asks
 * with the whole view, and the game draws it only where that gives a 256th part or more. */
enum { MANY_PIXELS=65535 };
static struct Test tests[TESTS],*active_test;
static unsigned issued,queries_started,query_fences;
static double query_time;
static GLuint oq;
// Test slots stay reserved until collect_tests makes them available. All
// triangles and parameters are already in pending, independent of the
// command queue. A serial in the producer is never treated as a GL name.
enum { PROBES=64 };
static struct Test *probes[PROBES];
static unsigned probe_count,probe_groups,probe_draws,probe_saved,probe_max;
static void probe_open(struct Test *slot){
    if(!slot || slot->active)abort();
    if(!slot->id)glGenQueries(1,&slot->id);
    glBeginQuery(GL_ANY_SAMPLES_PASSED,slot->id);
    ++queries_started;
}
static void probe_close(struct Test *slot){
    glEndQuery(GL_ANY_SAMPLES_PASSED);
    slot->active=1;
}
static unsigned visible;
#include "h2-gpu-merge.inc"
#include "h2-gpu-parameters.inc"
#include "h2-gpu-light.inc"
#include "h2-gpu-early.inc"
static void mask_of(DWORD mask){
    glColorMask(!!(mask&0xff0000),!!(mask&0xff00),!!(mask&255),!!(mask>>24));
}

/* A1220 only. Reuse a live color/depth pair if the missing attachment
 * is completely inactive. Never change logical targets, draw order, query
 * ownership or visibility. Normal attachment handling still applies clears. */
static inline unsigned match1220(const struct Batch *b, GLuint *out_c, GLuint *out_z){
    if(!b->n || b->n>DRAWS || h2_keep_fb!=1 || !last_fb ||
       (!!b->color==!!b->depth))return 0;
    const struct H2Framebuffer *fb=NULL;
    for(unsigned i=0;i<H2_FB_SLOTS;i++)if(h2_fb[i].name==last_fb){fb=h2_fb+i;break;}
    if(!fb || !fb->color || !fb->depth || fb->color==fb->depth ||
       (b->color && b->color!=fb->color) || (b->depth && b->depth!=fb->depth))return 0;
    const struct Image *c=NULL,*z=NULL;
    for(unsigned i=0;i<NIMAGES && !(c&&z);++i){
        if(images[i].id==fb->color)c=images+i;
        if(images[i].id==fb->depth)z=images+i;
    }
    if(!c || !z || c->target.depth || !z->target.depth ||
       c->clear_mask || z->clear_mask || !c->target.width || !c->target.height ||
       c->target.width!=z->target.width || c->target.height!=z->target.height ||
       c->target.physical==z->target.physical)return 0;
    for(unsigned i=0;i<b->n;i++){
        const struct Draw *d=b->draw+i;
        if(!b->color && d->mask)return 0;
        if(!b->depth && (d->depth || d->stencil))return 0;
        for(unsigned j=0;j<4;j++)
            if(d->tex[j]==fb->color || d->tex[j]==fb->depth)return 0;
    }
    *out_c=fb->color; *out_z=fb->depth;
    return b->color?2:1;
}
static inline int bind1220(const struct Batch *b){
    static unsigned batches,only_c,only_z,keep_c,keep_z,queries,draws;
    GLuint c=b->color,z=b->depth;
    unsigned k=match1220(b,&c,&z);
    only_c+=!!b->color&&!b->depth;
    only_z+=!!b->depth&&!b->color;
    if(k){
        keep_c+=k==1;keep_z+=k==2;
        queries+=!!b->query;draws+=b->n;
    }
    if(++batches==1 || !(batches%4096))
        fprintf(stderr,"H2PAIR1220 %u %u %u %u %u %u %u\n",
            batches,only_c,only_z,keep_c,keep_z,queries,draws);
    return attach(fbo,c,z);
}




static void flush(void){
    struct Batch *b=&pending;
    if(!b->n)return;
    /* H2_RANGE: 1 (or unset) the range of a draw's vertices is given, 0 not, 2 every other 120 frames */
    static int range_mode=-1;
    if(range_mode<0){const char *v=getenv("H2_RANGE");range_mode=v&&*v?atoi(v):1;}
    const int range_given=range_mode==2?(frame/120)&1:range_mode;
    h2_join(b);
    if(b->tris){
        glBindBuffer(GL_ARRAY_BUFFER,geometry[0]);
        glBufferData(GL_ARRAY_BUFFER,b->tris*3*VF*sizeof(float),b->corners,GL_STREAM_DRAW);
    }
    if(b->vertices&&mapped_vertices){
        glBindVertexArray(formats[1]);
        glBindVertexBuffer(0,geometry[1],(b->direct-stream)*mapped_stride,mapped_stride);
        if(light_ring)glBindVertexBuffer(1,light_buffer,(b->direct-stream)*sizeof *light_ring,sizeof *light_ring);
    }else if(b->vertices){
        glBindBuffer(GL_ARRAY_BUFFER,geometry[1]);
        glBufferData(GL_ARRAY_BUFFER,b->vertices*30*sizeof(float),b->direct,GL_STREAM_DRAW);
    }
    unsigned uniform_at=0,index_at=0;
    if(param_enabled<0)drv_run(param_setup,0,0);
    if(param_enabled){
        param_stage(b->data,b->n*1024,b->idx,b->elements*sizeof(uint16_t),&uniform_at,&index_at);
    }else{
        if(b->elements){
            static GLuint ibo;
            if(!ibo){
                glEnable(GL_PRIMITIVE_RESTART_FIXED_INDEX);
                glGenBuffers(1,&ibo);
                glBindVertexArray(formats[1]);
                glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,ibo);
            }
            glBindBuffer(GL_COPY_WRITE_BUFFER,ibo);
            glBufferData(GL_COPY_WRITE_BUFFER,b->elements*sizeof(uint16_t),b->idx,GL_STREAM_DRAW);
        }
        glBindBuffer(GL_UNIFORM_BUFFER,ubo);
        glBufferData(GL_UNIFORM_BUFFER,b->n*1024,b->data,GL_STREAM_DRAW);
    }
    if(!bind1220(b)){
        probe_count=b->query=0;
        drv_show();
        b->n=b->tris=b->vertices=b->elements=0;
        return;
    }
    GLuint current=0,last[4]={0},bound[4]={0};
    struct PassSample *pass=watch_pass(b);
    if(probe_count&&(!b->query||b->n!=probe_count||probe_count>PROBES||b->vertices))abort();
    if(b->query&&!probe_count){
        GLuint *id=active_test?&active_test->id:&oq;
        if(!*id)glGenQueries(1,id);
        glBeginQuery(GL_ANY_SAMPLES_PASSED,*id);
        ++queries_started;
    }
    int format=-1;
    static struct Draw previous;
    static unsigned hits,lists;
    const struct Draw *old=h2_fixed_live?&previous:NULL;
    hits+=h2_fixed_live;
    if(!(++lists%8192))fprintf(stderr,"H2FIXED kept %u of %u lists\n",hits,lists);
    for(unsigned k=0;k<b->n;k++){
        struct Draw *d=b->draw+k;
        if(d->program!=current)glUseProgram(current=d->program);
        if(!old||d->x!=old->x||d->y!=old->y||d->w!=old->w||d->h!=old->h)
            clip_window(d->x,d->y,d->w,d->h);
        if(!old||old->mask!=d->mask)mask_of(d->mask);
        if(!old||old->depth!=d->depth){
            if(d->depth)glEnable(GL_DEPTH_TEST);else glDisable(GL_DEPTH_TEST);
        }
        if(d->depth&&(!old||!old->depth||d->zfunc!=old->zfunc))
            glDepthFunc(d->zfunc?d->zfunc:GL_ALWAYS);
        if(!old||(d->depth&&d->writes)!=(old->depth&&old->writes))
            glDepthMask(d->depth&&d->writes);
        if(!old||old->stencil!=d->stencil){
            if(d->stencil)glEnable(GL_STENCIL_TEST);else glDisable(GL_STENCIL_TEST);
        }
        if(d->stencil&&(!old||!old->stencil||d->wmask!=old->wmask||d->stfunc!=old->stfunc||
           d->ref!=old->ref||d->smask!=old->smask||d->sfail!=old->sfail||d->zfail!=old->zfail||d->pass!=old->pass)){
            glStencilMask(d->wmask);glStencilFunc(d->stfunc,d->ref,d->smask);
            glStencilOp(d->sfail,d->zfail,d->pass);
        }
        if(!old||old->blend!=d->blend){
            if(d->blend)glEnable(GL_BLEND);else glDisable(GL_BLEND);
        }
        if(d->blend&&(!old||!old->blend||d->blend_color!=old->blend_color)){
            float c[4];rgba(d->blend_color,c);
            glBlendColor(c[0],c[1],c[2],c[3]);
        }
        if(d->blend&&(!old||!old->blend||d->sf!=old->sf||d->df!=old->df||d->op!=old->op)){
            glBlendFunc(d->sf,d->df);glBlendEquation(d->op?d->op:GL_FUNC_ADD);
        }
        for(unsigned i=0;i<4;i++)if(d->tex[i] && d->tex[i]!=last[i]){
            glActiveTexture(GL_TEXTURE0+i);
            glBindTexture(texture_target[texture_kind(d->arrays,i)],last[i]=d->tex[i]);
        }
        for(int i=0;i<4;i++)if(d->sampler[i]&&bound[i]!=d->sampler[i])glBindSampler(i,bound[i]=d->sampler[i]);
        glBindBufferRange(GL_UNIFORM_BUFFER,4,param_enabled?param_ubo.name:ubo,uniform_at+k*1024,992);
        if(format!=!!d->primitive){
            format=!!d->primitive;
            glBindVertexArray(formats[format]);
        }
        if(!old||!!old->primitive!=!!d->primitive||old->face!=d->face){
            if(d->primitive&&(d->face==D3DCULL_CW||d->face==D3DCULL_CCW)){
                glEnable(GL_CULL_FACE);glCullFace(d->face==D3DCULL_CW?GL_FRONT:GL_BACK);
            }else glDisable(GL_CULL_FACE);
        }
        old=d;
        if(probe_count)probe_open(probes[k]);
        if(d->indexed){
            /* the driver reads every index (from uncached memory) where it is not told their range */
            if(range_given)glDrawRangeElements(d->primitive,d->low,d->high,d->count,GL_UNSIGNED_SHORT,index_at+2*d->first);
            else glDrawElements(d->primitive,d->count,GL_UNSIGNED_SHORT,index_at+2*d->first);
        }else if(d->primitive){
            glDrawArrays(d->primitive,d->first,d->count);
        }else{
            glDrawArrays(GL_TRIANGLES,d->first*3,d->count*3);
        }
        if(probe_count)probe_close(probes[k]);



        if(k%16==15)drv_show();
    }
    if(old){previous=*old;h2_fixed_live=1;}
    if(probe_count){
        ++probe_groups;
        probe_draws+=probe_count;
        probe_saved+=probe_count-1;
        if(probe_count>probe_max)probe_max=probe_count;
        probe_count=b->query=0;
    }else if(b->query){
        glEndQuery(GL_ANY_SAMPLES_PASSED);
        if(active_test)active_test->active=1;
        else glGetQueryObjectuiv(oq,GL_QUERY_RESULT,&visible);
        b->query=0;
    }
    end_watch(pass);
    if(mapped_vertices&&b->vertices)note_busy(gl_block);
    checked("draw");
    drv_show();
    nsubmit++;
    b->n=b->tris=b->vertices=b->elements=0;
}
static void report(void){
    static double last;
    static unsigned nf;
    if(trace_enabled>0)print_passes();
    if(!last){last=now();frame=1;return;}
    frame++;nf++;
    if(drv_times&&!(frame%drv_times))drv_later(drv_report,frame,0);
    if(frame%64)return;
    double const passed=now()-last;
    if(passed<5)return;
    fprintf(stderr,"H2GPU frame=%u fps=%.2f mats=%d bad=%u sw=%u draws=%u tris=%u lists=%u clears=%u reads=%u loads=%u MB=%zu tests=%.1f fences=%u scoped=%u\n",
      frame,nf/passed,nmat,failures,nsoftware,ndraw/nf,ntriangle/nf,nsubmit/nf,nclear/nf,nread/nf,nupload,tex_bytes>>20,queries_started/(double)nf,wait_count,scoped_diff);
    queries_started=0;
    nf=ndraw=ntriangle=nsubmit=nclear=nread=nupload=0;
    last=now();
}
static int submit_clear(const struct port_target *t,DWORD x,DWORD y,DWORD w,DWORD h,DWORD mask,D3DCOLOR color){
    if(!gpu_init()||!t||!t->bits||!w||!h)return 0;
    flush();
    int full=!x&&!y&&w==t->width&&h==t->height&&mask;
    can_discard_initial=full&&mask==0xffffffffu;
    struct Image *a=target(t);
    can_discard_initial=0;
    if(!a)return 0;
    if(full){
        if(!a->clear_mask){if(t->depth)latest_load_depth++;else latest_load_color++;}
        a->clear_value=(a->clear_value&~mask)|(color&mask);
        a->clear_mask|=mask;a->dirty=1;
        nclear++;return 1;
    }
    if(!attach(fbo,t->depth?0:a->id,t->depth?a->id:0))return 0;
    h2_fixed_live=0;
    clip_window(x,y,w,h);
    if(t->depth){
        unsigned bits=0;
        if(mask&0xffffff00u){glDepthMask(GL_TRUE);glClearDepthf((color>>8)/16777215.f);bits|=GL_DEPTH_BUFFER_BIT;}
        if(mask&255u){glStencilMask(255);glClearStencil(color&255);bits|=GL_STENCIL_BUFFER_BIT;}
        glClear(bits);
    }else{
        float c[4];rgba(color,c);glClearColor(c[0],c[1],c[2],c[3]);mask_of(mask);glClear(GL_COLOR_BUFFER_BIT);
    }
    nclear++;a->dirty=1;
    checked("clear");drv_show();
    return 1;
}
extern __typeof__(port_raster) __real_port_raster;
void port_pixel_push_hold(const DWORD (*words)[4]);                 /* graphics_pixel.c: the waves' numbers for what this thread draws */
const DWORD (*port_pixel_push_holding(void))[4];
static __attribute__((noinline)) unsigned long h2_private_raster(
        const struct port_target *t,const struct port_triangle *triangles,unsigned count,
        DWORD x0,DWORD y0,DWORD x1,DWORD y1,DWORD mask,struct port_pixel_state *orig){
    struct port_pixel_state copy;
    if(orig)copy=*orig;
    const DWORD (*const held)[4]=port_pixel_push_holding();
    if(gpu_waves)port_pixel_push_hold(gpu_waves);
    const unsigned long pixels=__real_port_raster(t,triangles,count,x0,y0,x1,y1,mask,orig?&copy:NULL);
    port_pixel_push_hold(held);
    return pixels;
}
static void record110(unsigned count){
    accepted103+=count;
    if(!(++jobs103&16383))
        fprintf(stderr,"H2HYBRID %u %u %u %u\n",frame,jobs103,accepted103,restored103);
}
static unsigned long submit_draw(const struct port_target *t,const struct port_triangle *triangles,unsigned count,
 DWORD x0,DWORD y0,DWORD x1,DWORD y1,DWORD mask,struct port_pixel_state *s){
    if(!count||x1<=x0||y1<=y0){h2_tail.valid=0;return 0;}
    static struct port_pixel_state plain;
    struct port_pixel_state *orig=s;
    if(!s)s=&plain;
    if(!gpu_init()||!t||!t->bits){h2_tail.valid=0;goto software;}
    struct Material *m=NULL;
    if(current103&&!pattern_on){
        static unsigned attempts110,checks110,joined110;
        unsigned i=current103->ordinal110;
        if(!i||i>nmat||current103->pixel!=s||!current103->alt)abort();
        m=materials+(i-1);
        if(m->program!=current103->base)abort();
        ++attempts110;
        if(attempts110<=512u||!(attempts110&255u)){
            if(material(s)!=m)abort();
            for(unsigned j=vertex_splits[current103->planPlusOne-1].constants;j<32;j++){
                unsigned bits126;
                memcpy(&bits126,current103->packed+j,4);
                if(bits126)abort();
            }
            if(!attempts110||attempts110==1)fprintf(stderr,"H2PADDING840 checked material tail\n");
            ++checks110;
        }
        if((attempts110&8191u)==0)
            fprintf(stderr,"H2JOIN110 %u %u %u %u\n",frame,attempts110,checks110,joined110);
        if(native_primitive&&native_elements&&!has_query&&h2_tail.valid&&pending.n&&
           h2_tail.alt110==current103->alt&&pending.draw[pending.n-1].program==current103->alt&&
           !memcmp(pending.data[pending.n-1]+216,current103->packed,sizeof(current103->packed))){
            if(h2_same_tail(&pending,t,s,(const struct port_vertex_out*)triangles,count,
                            x0,y0,x1-x0,y1-y0,mask)){
                ++joined110;
                record110(count);
                return 0;
            }
        }
        h2_tail.valid=0;
    }else if(!current103&&native_primitive&&native_elements&&!has_query&&(!h2_tail.valid||!h2_tail.alt110)){
        if(++tail_tries%65536==0)
            fprintf(stderr,"H2TAIL %u direct appends in %u eligible draws\n",tail_hits,tail_tries);
        if(h2_same_tail(&pending,t,s,(const struct port_vertex_out*)triangles,count,
                        x0,y0,x1-x0,y1-y0,mask))return 0;
    }else h2_tail.valid=0;
    if(!m)m=material(s);
    if(!m||!m->program)goto software;
    if(current103&&(pattern_on||m->program!=current103->base))
        restore103((struct port_vertex_out*)triangles,count);
    struct Image *z=NULL,*a=NULL;
    if(s->depth||s->stencil){
        struct port_target depth={.physical=s->depth_physical,.bits=s->depth_bits,.pitch=s->depth_pitch,.width=s->depth_width,.height=s->depth_height,.depth=1};
        z=target(&depth);
        if(!z)goto software;
    }
    if(mask || !z){
        a=target(t);
        if(!a)goto software;
    }
    struct Draw d={
        .program=m->program,.arrays=m->arrays,.mask=mask,.x=x0,.y=y0,.w=x1-x0,.h=y1-y0,
        .blend=s->blend,.depth=s->depth,.writes=s->writes_depth,.stencil=s->stencil,.sf=s->source_factor,
        .df=s->destination_factor,.op=s->operation,.blend_color=s->blend_color,.zfunc=s->depth_function,
        .sfail=s->stencil_fail,.zfail=s->stencil_depth_fail,.pass=s->stencil_pass,.stfunc=s->stencil_function,
        .ref=s->stencil_reference,.smask=s->stencil_mask,.wmask=s->stencil_write_mask
    };
    struct Batch *b=&pending;
    GLuint color=a?a->id:0,depth=z?z->id:0;
    int query=has_query;
    const int probe=query && active_test && !native_primitive && !mask && !color &&
        depth && !m->inputs && !d.writes && !d.stencil && count<=TRI;
    /* A draw that writes no colour (a visibility test mostly) has no colour attached. A pass of its own for it would have the GPU
     * write the whole picture out and read it in again. (Another one than its own could be smaller, and would cut it off.) */
    if(!color&&depth&&!mask){
        const GLuint under=b->n&&b->depth==depth?b->color:pass_color(depth);
        const struct Image *const own=under?lookup(t->physical,t->width,t->height,0):NULL;
        if(own&&own->id==under)color=under;
    }
    // A single query never spans two groups. FBO switches and any other
    // draw type still end a group. Ordinary and synchronous queries retain
    // the original begin/end path.
    if(b->color!=color||b->depth!=depth || (!probe&&probe_count) ||
       (query&&(!probe || !probe_count || probe_count==PROBES || count>TRI-b->tris)))flush();
    unsigned feedback_this=0,surface_input=0;
    struct Light *light=NULL;
    int bytes[4]={0};
    for(unsigned i=0;i<4;i++){
        if(!(m->inputs&(1<<i)))continue;
        struct port_sampler *p=s->samplers+i;
        int arr=texture_kind(m->arrays,i);
        int shadow=p->format==PORT_SHADOW_FORMAT;
        struct Image *r=arr?NULL:lookup(p->physical,p->width,p->height,shadow);
        if(r)surface_input=1;
        if(r && r->dirty){
            if(r->clear_mask){
                flush();
                if(r->clear_mask){
                    if(!attach(read_fbo,shadow?0:r->id,shadow?r->id:0))goto software;
                    clear_resolves++;
                }
            }
            bytes[i]=!shadow;
            r->use=++serial;
            if(r->id==color){
                if(!feedback_this)feedback_this=snapshot(r);
                d.tex[i]=feedback_this;
            }else if(r->id!=depth)d.tex[i]=r->id;
        }else{
            d.tex[i]=get_tex(p,arr,m->pairs>>i&1,bytes+i);
            if(i==3&&light_ring&&native_primitive&&d.tex[3]&&(current103?current103->light:m->inputs&TAKES_LIGHT)&&(light=light_of(got_content,p))){
                d.tex[3]=light_copy[light_front].id;
                light_copy[light_front].used=frame;
            }
        }
        if(!d.tex[i])goto software;
        d.sampler[i]=sampler_for(p);
    }
    if(native_primitive){
        const struct port_vertex_out *v=(const struct port_vertex_out*)triangles;
        if(!current103)quick_check(v,count,m->key.first_lane);
        if(b->n>=DRAWS||b->vertices+count>TRI*3||b->elements+native_elements>6*TRI||
           (b->vertices && b->direct+b->vertices!=v))flush();
        b->color=color;b->depth=depth;b->query=0;
        d.first=b->vertices;d.count=count;d.primitive=native_primitive;d.face=native_face;
        if(native_elements){
            d.indexed=1;d.first=b->elements;d.count=native_elements;
            d.low=b->vertices;d.high=b->vertices+count-1;
            put_indices(b);
            ++idraws;iunique+=count;iall+=native_elements;
        }
        b->draw[b->n]=d;
        float *u=b->data[b->n++];
        uniforms(u,s);
        for(int i=0;i<4;i++)u[127+i*12]=bytes[i];
        if(light){
            /* (the small texture's size, which no program reads, would keep the draws apart) */
            u[112]=u[113]=u[156]=u[157]=u[4*QUICK_ROW+6]=u[4*QUICK_ROW+7]=0;
            u[87]=1.f/LIGHT_W;
            light_mark(v,count,&light->at);
            light_check(v,count,light);
        }
        if(current103){
            if(!current103->alt||!b->n)abort();
            b->draw[b->n-1].program=current103->alt;
            memcpy(u+216,current103->packed,sizeof current103->packed);
            record110(count);
        }
        if(!b->vertices){b->direct=v;gl_block=gl_first;}
        b->vertices+=count;
        ntriangle+=native_primitive==GL_TRIANGLES?d.count/3:d.count-2;
        ndraw++;native_calls++;native_vertices+=count;
        if(a)a->dirty=1;
        if(z)z->dirty=1;
        if(native_elements&&!query&&!surface_input&&!feedback_this&&gpu_epoch)
            h2_record_tail(t,s,light);
        return 0;
    }
    visible=0;
    unsigned any=0;
    for(unsigned first=0;first<count;){
        if(b->n==DRAWS||b->tris==TRI)flush();
        b->color=color;b->depth=depth;b->query=query;
        unsigned take=count-first;
        if(take>TRI-b->tris)take=TRI-b->tris;
        d.first=b->tris;d.count=take;
        b->draw[b->n]=d;
        float *u=b->data[b->n++];
        uniforms(u,s);
        for(int i=0;i<4;i++)u[127+i*12]=bytes[i];
        pack(s,triangles+first,take,b->corners+b->tris*3*VF);
        b->tris+=take;
        first+=take;
        ntriangle+=take;ndraw++;
        if(probe){
            if(take!=count||probe_count>=PROBES||b->n!=probe_count+1)abort();
            probes[probe_count++]=active_test;
        }else if(query){flush();any|=visible;}
    }
    if(a)a->dirty=1;
    if(z)z->dirty=1;
    return any?MANY_PIXELS:0;
software:
    if(current103)restore103((struct port_vertex_out*)triangles,count);
    if(native_primitive){
        if(native_elements){
            struct port_vertex_out *flat=malloc(native_elements*sizeof(*flat));
            if(!flat)abort();
            for(unsigned j=0;j<native_elements;j++)flat[j]=((const struct port_vertex_out*)triangles)[native_indices[j]];
            unsigned length=native_elements;
            native_elements=0;
            unsigned long result=submit_draw(t,(const struct port_triangle*)flat,length,x0,y0,x1,y1,mask,s);
            if(pending.vertices)flush();
            free(flat);
            return result;
        }
        struct port_triangle *expanded=malloc(count*sizeof(*expanded));
        if(!expanded)abort();
        int prim=native_primitive==GL_TRIANGLES?D3DPT_TRIANGLELIST:native_primitive==GL_TRIANGLE_STRIP?D3DPT_TRIANGLESTRIP:D3DPT_TRIANGLEFAN;
        unsigned made=port_assemble(prim,(const struct port_vertex_out*)triangles,count,expanded,count,1,0);
        made=port_cull(expanded,made,native_face);
        native_primitive=0;
        unsigned long r=submit_draw(t,expanded,made,x0,y0,x1,y1,mask,s);
        free(expanded);return r;
    }
    if(ready>0 && pthread_equal(render_thread,pthread_self())){
        flush();
        if(nsoftware++<15)fprintf(stderr,"H2GL cpu draw frame %u triangles %u fmt %lx mask %lx\n",frame,count,t->format,mask);
        struct Image *old=lookup(t->physical,t->width,t->height,0);
        h2_wide_cpu(t->bits,1);
        if(old&&old->dirty)read_color(old,t->bits,t->pitch);
        if(old){forget_target(old->id);*old=(struct Image){0};image_at[old-images]=0;}
    }
    if(t)h2_wide_cpu(t->bits,1);
    return h2_private_raster(t,triangles,count,x0,y0,x1,y1,mask,orig);
}
extern __typeof__(port_raster_copy) __real_port_raster_copy;
extern __typeof__(port_raster_copy_wait) __real_port_raster_copy_wait;
/* H2_TRACE: a thread that waits for each picture's end on the GPU */
#ifndef EGL_SYNC_FENCE_KHR
typedef void *EGLSyncKHR;
typedef uint64_t EGLTimeKHR;
#define EGL_SYNC_FENCE_KHR 0x30F9
#define EGL_FOREVER_KHR 0xFFFFFFFFFFFFFFFFull
#define EGL_NO_SYNC_KHR ((EGLSyncKHR)0)
#endif
static struct { EGLSyncKHR sync[8]; unsigned made,seen; pthread_mutex_t lock; pthread_cond_t more; EGLSyncKHR (*make)(EGLDisplay,EGLenum,const EGLint*); EGLint (*wait)(EGLDisplay,EGLSyncKHR,EGLint,EGLTimeKHR); EGLBoolean (*drop)(EGLDisplay,EGLSyncKHR); } gpu_ends={.lock=PTHREAD_MUTEX_INITIALIZER,.more=PTHREAD_COND_INITIALIZER};
static void *watch_gpu(void *unused){
    (void)unused;prctl(PR_SET_NAME,"trace gpu",0,0,0);
    for(;;){
        pthread_mutex_lock(&gpu_ends.lock);
        while(gpu_ends.made==gpu_ends.seen)pthread_cond_wait(&gpu_ends.more,&gpu_ends.lock);
        EGLSyncKHR s=gpu_ends.sync[gpu_ends.seen%8];
        pthread_mutex_unlock(&gpu_ends.lock);
        gpu_ends.wait(screen_display,s,0,EGL_FOREVER_KHR);
        h2_mark(MARK_GPU_DONE,gpu_ends.seen+1);
        gpu_ends.drop(screen_display,s);
        pthread_mutex_lock(&gpu_ends.lock);gpu_ends.seen++;pthread_mutex_unlock(&gpu_ends.lock);
    }
    return NULL;
}
static void trace_gpu(void){
    static int on=-1;
    if(!h2_marks||!on)return;
    if(on<0){
        pthread_t id;
        on=0;
        gpu_ends.make=(void*)eglGetProcAddress("eglCreateSyncKHR");
        gpu_ends.wait=(void*)eglGetProcAddress("eglClientWaitSyncKHR");
        gpu_ends.drop=(void*)eglGetProcAddress("eglDestroySyncKHR");
        if(!gpu_ends.make||!gpu_ends.wait||!gpu_ends.drop||pthread_create(&id,NULL,watch_gpu,NULL)){fprintf(stderr,"H2TRACE no GPU marks\n");return;}
        pthread_detach(id);on=1;
    }
    pthread_mutex_lock(&gpu_ends.lock);
    if(gpu_ends.made-gpu_ends.seen<8){
        EGLSyncKHR s=gpu_ends.make(screen_display,EGL_SYNC_FENCE_KHR,NULL);
        if(s!=EGL_NO_SYNC_KHR){gpu_ends.sync[gpu_ends.made++%8]=s;pthread_cond_signal(&gpu_ends.more);}
    }
    pthread_mutex_unlock(&gpu_ends.lock);
}
static atomic_int screen_lost;
/* On the driver's thread, once a picture's calls are made. */
static void present(uint32_t draws,uint32_t unused){
    (void)unused;
    h2_mark(MARK_GL_SWAP,draws);
    if(!eglSwapBuffers(screen_display,screen_surface)){
        fprintf(stderr,"H2DISPLAY failed to present (%x)\n",eglGetError());
        atomic_store(&screen_lost,1);
        h2_pace_unshown();
    }else h2_pace_swapped();
    h2_mark(MARK_GL_SWAPPED,0);
    h2_mark_threads();
    trace_gpu();
}
/* The same thread, before it draws into the window. (the GPU works on the picture meanwhile) */
static void before_window(uint32_t unused,uint32_t unused2){(void)unused;(void)unused2;p_glFlush();h2_pace_window();}
static int show_screen(struct Image *a,void *dest){
    static unsigned pictures;
    if(!screen_surface||!a||!a->dirty||a->target.width!=640||a->target.height!=480)return 0;
    if(atomic_load(&screen_lost)){screen_surface=EGL_NO_SURFACE;return 0;}
    h2_mark(MARK_GL_END,ndraw);
    if(!attach(read_fbo,a->id,0))return 0;
    drv_later(before_window,0,0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,0);
    glDisable(GL_SCISSOR_TEST);
    h2_fixed_live=0;
    glColorMask(1,1,1,1);
    glClearColor(0,0,0,1);
    glClear(GL_COLOR_BUFFER_BIT);
    // The port's top row is GL row zero. EGL presents the reverse row order.
    const struct h2_rect p=h2_on_panel(h2_panel.width,h2_panel.height);
    const int top=h2_panel.height-p.y;
    glBlitFramebuffer(0,0,extent(640),extent(480),p.x,top,p.x+p.w,top-p.h,GL_COLOR_BUFFER_BIT,GL_LINEAR);
    glEnable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER,read_fbo);
    checked("window");
    drv_later(present,ndraw,0);
    drv_show();
    report1040(++pictures);



    atomic_store(&screen_copy,dest);
    return 1;
}
static int submit_copy(const struct port_target *t,void *out,unsigned long *ticket){
    if(!gpu_init()||!t||!out||!ticket){if(t)h2_wide_cpu(t->bits,0);return __real_port_raster_copy(t,out,ticket);}
    flush();
    struct Image *a=lookup(t->physical,t->width,t->height,0);
    if(show_screen(a,out)){*ticket=~0ul;report();light_picture();return 1;}
    h2_pace_unshown();
    if(a&&a->dirty)read_color(a,out,t->width*4);
    else {h2_wide_cpu(t->bits,0); for(unsigned y=0;y<t->height;y++)memcpy((uint8_t*)out+4*y*t->width,t->bits+t->pitch*y,4*t->width);}
    *ticket=~0ul;
    report();return 1;
}
