/* Sample existing submissions. Timer queries are optional and never waited
 * on. Driver times are still available without the optional extension. */
enum { MAX_TIMED=48, ELAPSED_EXT=0x88bf, DISJOINT_EXT=0x8fbb };
static struct PassSample {
    GLuint timer;
    unsigned frame,slot,width,height,color,depth,query;
    unsigned calls,triangles,alpha,depth_only,depth_drawn,swizzled;
    unsigned reads[5],reads_count,whole;
    double begin,elapsed;
} samples[MAX_TIMED];
static unsigned sample_count;
static int trace_enabled=-1,timers;
static void (*time_names)(GLsizei,GLuint*);
static void (*time_start)(GLenum,GLuint);
static void (*time_end)(GLenum);
static void (*time_ready)(GLuint,GLenum,GLuint*);
static void (*time_read)(GLuint,GLenum,GLuint64*);
static void print_passes(void){
    if(!sample_count || samples[0].frame+3>frame)return;
    GLint disjoint=0;
    if(timers){
        GLuint good=0;
        time_ready(samples[sample_count-1].timer,GL_QUERY_RESULT_AVAILABLE,&good);
        if(!good)return;
        glGetIntegerv(DISJOINT_EXT,&disjoint);
    }
    for(unsigned i=0;i<sample_count;i++){
        struct PassSample *s=samples+i;
        GLuint64 ns=0;
        if(timers&&!disjoint)time_read(s->timer,GL_QUERY_RESULT,&ns);
        fprintf(stderr,"H2STAGE %u.%02u %ux%u c%u z%u sw%u q%u draws %u tris %u blend %u depth %u only %u large %u cpu %.2f gpu %.2f rt",
         s->frame,s->slot,s->width,s->height,s->color,s->depth,s->swizzled,s->query,s->calls,s->triangles,
         s->alpha,s->depth_drawn,s->depth_only,s->whole,1000*s->elapsed,timers&&!disjoint?ns/1e6:-1.0);
        for(unsigned k=0;k<s->reads_count;k++)fprintf(stderr," %u",s->reads[k]);
        fputc('\n',stderr);
    }
    sample_count=0;
}
static struct PassSample *watch_pass(struct Batch *b){
    if(trace_enabled<0){
        trace_enabled=drv_on?0:h2_number("H2_STAGES",0);
        if(trace_enabled){
            const char *ext=(const char*)glGetString(GL_EXTENSIONS);
            if(ext&&strstr(ext,"GL_EXT_disjoint_timer_query")){
                time_names=(void*)eglGetProcAddress("glGenQueriesEXT");
                time_start=(void*)eglGetProcAddress("glBeginQueryEXT");
                time_end=(void*)eglGetProcAddress("glEndQueryEXT");
                time_ready=(void*)eglGetProcAddress("glGetQueryObjectuivEXT");
                time_read=(void*)eglGetProcAddress("glGetQueryObjectui64vEXT");
                timers=!!(time_names&&time_start&&time_end&&time_ready&&time_read);
            }
            fprintf(stderr,"H2STAGE timer extension %d\n",timers);
        }
    }
    if(!trace_enabled||frame<900||frame%120||sample_count==MAX_TIMED||
       (sample_count&&samples[0].frame!=frame))return NULL;
    struct PassSample *s=samples+sample_count++;
    GLuint id=s->timer;
    if(!id&&timers)time_names(1,&id);
    *s=(struct PassSample){.frame=frame,.timer=id,.slot=sample_count,.calls=b->n,
         .color=b->color,.depth=b->depth,.query=!!b->query};
    for(unsigned j=0;j<NIMAGES;j++)if(images[j].id== (b->color?b->color:b->depth)){
        s->width=images[j].target.width;s->height=images[j].target.height;
        s->swizzled=images[j].target.swizzled;
    }
    for(unsigned i=0;i<b->n;i++){
        const struct Draw *d=b->draw+i;
        unsigned tris=d->primitive?(d->primitive==GL_TRIANGLES?d->count/3:d->count-2):d->count;
        s->triangles+=tris;s->alpha+=!!d->blend;s->depth_drawn+=!!d->depth;s->depth_only+=!d->mask;
        s->whole+=tris<=2 && d->w>=s->width && d->h>=s->height;
        for(unsigned k=0;k<4;k++)if(d->tex[k]&&s->reads_count<5){
            unsigned found=0;
            for(unsigned r=0;r<s->reads_count;r++)if(s->reads[r]==d->tex[k])found=1;
            if(found)continue;
            for(unsigned j=0;j<NIMAGES;j++)if(d->tex[k]==images[j].id){
                s->reads[s->reads_count++]=d->tex[k];break;
            }
        }
    }
    s->begin=now();
    if(timers)time_start(ELAPSED_EXT,id);
    return s;
}
static void end_watch(struct PassSample *s){
    if(!s)return;
    if(timers)time_end(ELAPSED_EXT);
    s->elapsed=now()-s->begin;
}
