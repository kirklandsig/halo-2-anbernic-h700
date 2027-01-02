/* Coherent GL streaming for queued, transformed draws. Missing support or
 * a rejected mapping leaves the old glBufferData path intact. Only the GL
 * worker creates, checks or destroys syncs. Retire protection before
 * publishing the consumed cursor to the game. */
/* GL_GUARD: what the GPU may still be reading. The menu's city has some 80000 vertices a picture: with half this room the
 * graphics thread waited for the end of one picture before it could begin the next. */
enum { DIRECT_CAPACITY=24*TRI, DIRECT_TAIL=3*TRI, GL_GUARD=12*TRI };
static struct port_vertex_out *stream;
/* Optional second destination. The transform helper can read back its
 * freshly computed vertices from cache and push each finished span to
 * write-only coherent storage before it signals completion. */
#include "h2-gpu-color16.inc"
static unsigned char *mapped_copy;
static unsigned mapped_stride=sizeof(*stream);
void h2_commit_vertices(const struct port_vertex_out *v,unsigned count){
    if(!mapped_copy)return;
    size_t offset=v-stream;
    if(offset>=DIRECT_CAPACITY||count>DIRECT_CAPACITY-offset)abort();
    unsigned char *out=mapped_copy+offset*mapped_stride;
    if(mapped_stride==H2_COLOR_STRIDE)h2_pack_colors(out,v,count);
    else memcpy(out,v,count*sizeof(*v));
}
static unsigned mapped_vertices;
static uint64_t gl_first,gl_block;
enum { MAX_BUSY=512 };
struct BusyRegion { uint64_t first; GLsync done; };
static struct BusyRegion busy[MAX_BUSY];
static unsigned oldest,newest,wait_count,coalesce_fences;
static void use_mapping(uint32_t a,uint32_t b){
    (void)a;(void)b;
    if(!stream || !getenv("H2_PERSISTENT"))return;
    coalesce_fences=getenv("H2_FENCE_GROUPS")!=NULL;
    GLint n=0,ok=0;
    glGetIntegerv(GL_NUM_EXTENSIONS,&n);
    for(int i=0;i<n;++i){
        const char *ext=(const char*)glGetStringi(GL_EXTENSIONS,i);
        if(ext&&!strcmp(ext,"GL_EXT_buffer_storage"))ok=1;
    }
    void (*storage_fn)(GLenum,GLsizeiptr,const void *,GLbitfield)=
        (void*)eglGetProcAddress("glBufferStorageEXT");
    if(!ok||!storage_fn){fprintf(stderr,"H2MAP extension missing\n");return;}
    GLuint name=0;
    glGenBuffers(1,&name);
    if(!name)return;
    glBindBuffer(GL_ARRAY_BUFFER,name);
    int copy=1; /* CPU fallback can read every vertex on this storage. */
    int colors=1;
    unsigned stride=colors?H2_COLOR_STRIDE:sizeof(*stream);
    GLsizeiptr size=DIRECT_CAPACITY*stride;
    GLbitfield flags=(copy?0:GL_MAP_READ_BIT)|GL_MAP_WRITE_BIT|0x40u|0x80u;
    storage_fn(GL_ARRAY_BUFFER,size,NULL,flags);
    GLenum status=glGetError();
    struct port_vertex_out *ptr=NULL;
    if(!status){
        ptr=glMapBufferRange(GL_ARRAY_BUFFER,0,size,flags);
        status=glGetError();
    }
    if(!ptr||status){
        fprintf(stderr,"H2MAP unsupported flags 0x%x, keeping client buffer\n",status);
        glDeleteBuffers(1,&name);
        return;
    }
    glBindVertexArray(formats[1]);
    for(unsigned i=0;i<9;++i){
        unsigned offset=i==8?27:i*4;
        GLenum type=colors&&(i==1||i==2)?GL_HALF_FLOAT:GL_FLOAT;
        glVertexAttribFormat(i,i>=7?2:4,type,GL_FALSE,colors?h2_color_offset(i):offset*4);
        glVertexAttribBinding(i,0);
    }
    glBindVertexBuffer(0,name,0,stride);
    if(glGetError()!=GL_NO_ERROR)abort();
    glDeleteBuffers(1,geometry+1);
    geometry[1]=name;
    if(copy){
        mapped_stride=stride;
        mapped_copy=(unsigned char*)ptr;
        if(colors)fprintf(stderr,"H2MAP half colors, full position and texture coordinates, stride %u\n",stride);
        fprintf(stderr,"H2MAP write-only, CPU validation on cached stream\n");
    }else{free(stream);stream=ptr;
        fprintf(stderr,"H2RW604 full precision, readable mapping flags %u\n",(unsigned)flags);
    }
    mapped_vertices=1;
    fprintf(stderr,"H2MAP coherent vertex storage %lu bytes\n",(unsigned long)size);
}
static void retire_one(void){
    GLsync sync=busy[oldest%MAX_BUSY].done;
    GLenum result=glClientWaitSync(sync,0,0);
    if(result==GL_TIMEOUT_EXPIRED){
        ++wait_count;
        h2_mark(MARK_GL_FENCE,1);
        result=glClientWaitSync(sync,GL_SYNC_FLUSH_COMMANDS_BIT,1000000000ull);
        h2_mark(MARK_GL_FENCED,1);
    }
    if(result!=GL_ALREADY_SIGNALED&&result!=GL_CONDITION_SATISFIED)glFinish();
    glDeleteSync(sync);
    ++oldest;
}
/* GL thread only. All commands before the next fence form one region
 * starting with its earliest allocation. The producer can advance to
 * direct_end only after retire_for has protected that whole interval. */
static uint64_t first_unfenced;
static unsigned unfenced,tracked_flushes;
/* The fence is wanted, at the end of the pass (pass_ends): one in the middle cuts the pass in two. That took the driver 0.4 ms,
 * and the GPU has to store the half picture and load it again. */
static unsigned seal_due;
static void seal_busy(void){
    seal_due=0;
    if(!unfenced)return;
    uint64_t start=first_unfenced;
    unfenced=0;
    if(newest-oldest>=MAX_BUSY)retire_one();
    GLsync fence=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);
    if(!fence){glFinish();return;}
    busy[newest%MAX_BUSY]=(struct BusyRegion){start,fence};
    if(!(++newest%2048))
        fprintf(stderr,"H2MAP submissions %u waits %u live %u\n",newest,wait_count,newest-oldest);
}
static void note_busy(uint64_t start){
    if(!unfenced)first_unfenced=start;
    if(start<first_unfenced)abort();
    ++unfenced;
    if(!coalesce_fences)seal_busy();
    else if(start-first_unfenced>=TRI*2)seal_due=1;
    if(!(++tracked_flushes%16384))
        fprintf(stderr,"H2FENCE flushes %u groups %u awaiting %u\n",tracked_flushes,newest,unfenced);
}
static void retire_for(uint64_t end){
    if(unfenced && end>=first_unfenced+TRI*8)seal_busy();           /* (a pass that long is cut) */
    while(newest!=oldest && end>busy[oldest%MAX_BUSY].first+GL_GUARD)retire_one();
}

/* where the GPU reads N vertices of the stream, NULL where it reads the stream itself (rows.c: work_straight) */
__attribute__((visibility("hidden")))
unsigned char *h2_mapped_place(const struct port_vertex_out *dst,unsigned n){
    if(!mapped_copy||mapped_stride!=H2_COLOR_STRIDE||!mapped_vertices)return NULL;
    const size_t offset=dst-stream;
    if(!n||offset>=DIRECT_CAPACITY||n>DIRECT_CAPACITY-offset)abort();
    return mapped_copy+offset*H2_COLOR_STRIDE;
}
__attribute__((visibility("hidden"),noinline))
int sink1632(struct port_vertex_out *dst,const struct port_vertex_out *src,unsigned n){
    _Static_assert(sizeof(*dst)==120 && H2_COLOR_STRIDE==104,"color stride");
    unsigned char *const place=h2_mapped_place(dst,n);
    if(!place)return 0;
    // Keep the leading position for the optional depth trace. The GPU
    // consumes the mapped range after the usual post and queue join.
    memcpy(dst,src,sizeof *dst);
    h2_pack_colors(place,src,n);
    return 1;
}
