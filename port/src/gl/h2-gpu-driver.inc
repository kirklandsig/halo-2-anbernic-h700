/* The driver's own thread.

   A GL call costs this driver far more than deciding on it does (a draw some 28 us),
   and the two together took one thread more than a picture's time in a heavy scene.
   So the graphics thread notes each call in a ring, and a second thread, "H2 driver",
   owns the context and makes the calls in the same order.

   Every gl name below this file means one of its functions. On the driver's thread,
   or where there is none (H2_DRIVER=0), it calls the driver at once; on the graphics
   thread it records. What needs an answer:
   - Names (glGen...) come from a stock that the driver's thread fills.
   - An error or an unusable framebuffer is reported by the driver's thread.
   - A fence is a slot here, marked once the GPU has passed it.
   - Everything else runs on the driver's thread while the graphics thread waits (drv_run).

   H2_DRIVER_TIMES=1 prints each call's number and time per picture. */
#include <sys/prctl.h>
#include "futex.h"
#include "trace.h"

enum { DRV_WORDS=1<<15, DRV_BYTES=4<<20, DRV_LOOKS=1500, DRV_STEP=64, DRV_NAMES=32, DRV_FENCES=640 };
static uint32_t drv_ring[DRV_WORDS] __attribute__((aligned(64)));
static unsigned char drv_bytes[DRV_BYTES] __attribute__((aligned(64)));
/* the graphics thread's side */
static unsigned drv_filled,drv_known,drv_last_shown,drv_bytes_filled;
static int drv_on;                                      /* there is a driver thread */
static int drv_closed;                                  /* the driver's: the context is gone */
/* both */
static _Alignas(64) atomic_uint drv_shown;              /* recorded up to here */
static _Alignas(64) atomic_uint drv_done;               /* made up to here */
static atomic_uint drv_bytes_done;
static _Alignas(64) atomic_uint drv_asleep;             /* 1: it waits for more, and sleeps on this word (as the thread in device.c) */
static atomic_int drv_waiting,drv_fence_wanted;
static void *_Atomic drv_self;
static pthread_t drv_thread;

static inline int drv_here(void){
    return !drv_on||__builtin_thread_pointer()==atomic_load_explicit(&drv_self,memory_order_relaxed);
}
/* Lets the driver's thread go on up to the last recorded call. */
static void drv_show(void){
    if(!drv_on||drv_filled==drv_last_shown)return;
    drv_last_shown=drv_filled;
    __asm__ __volatile__("dsb st":::"memory");          /* what was written to the GPU's memory first */
    atomic_store_explicit(&drv_shown,drv_filled,memory_order_release);
    atomic_thread_fence(memory_order_seq_cst);
    if(atomic_load_explicit(&drv_asleep,memory_order_relaxed)&&atomic_exchange(&drv_asleep,0))h2_wake(&drv_asleep);
}
static void drv_wait(unsigned to,int why){
    unsigned at;
    for(int look=0;look<DRV_LOOKS;look++){
        if((int)(atomic_load_explicit(&drv_done,memory_order_acquire)-to)>=0)return;
        h2_relax();
    }
    h2_mark(MARK_DRIVER_WAIT,why);
    atomic_fetch_add(&drv_waiting,1);
    while((int)((at=atomic_load(&drv_done))-to)<0)h2_nap(&drv_done,at);
    atomic_fetch_sub(&drv_waiting,1);
    h2_mark(MARK_DRIVER_WAITED,why);
}
static void drv_sync(int why){
    drv_show();
    drv_wait(drv_filled,why);
    drv_known=drv_filled;
}
static __attribute__((noinline)) void drv_room(unsigned end){
    drv_known=atomic_load_explicit(&drv_done,memory_order_acquire);
    if(end-drv_known<=DRV_WORDS)return;
    drv_show();
    drv_wait(end-DRV_WORDS,1);
    drv_known=atomic_load_explicit(&drv_done,memory_order_acquire);
}
static inline uint32_t *drv_put(unsigned id,unsigned n){
    unsigned const left=DRV_WORDS-drv_filled%DRV_WORDS,skip=left<n+1?left:0,end=drv_filled+skip+n+1;
    if(__builtin_expect(end-drv_known>DRV_WORDS,0))drv_room(end);
    if(skip)drv_ring[drv_filled%DRV_WORDS]=skip<<16;
    uint32_t *w=drv_ring+(end-n-1)%DRV_WORDS;
    w[0]=id|(n+1)<<16;
    drv_filled=end;
    return w+1;
}
/* The bytes a call takes, copied for it; the call gives them back (drv_bytes_done). */
static uint32_t drv_copy(const void *data,size_t n){
    unsigned at=drv_bytes_filled;
    unsigned const room=(n+15)&~15u;
    if(DRV_BYTES-at%DRV_BYTES<room)at+=DRV_BYTES-at%DRV_BYTES;
    if(at+room-atomic_load_explicit(&drv_bytes_done,memory_order_acquire)>DRV_BYTES)drv_sync(4);
    memcpy(drv_bytes+at%DRV_BYTES,data,n);
    drv_bytes_filled=at+room;
    return at;
}

/* ---- the calls ---- */
#define DRV_CALLS(X) \
    X(glActiveTexture,1) X(glBeginQuery,2) X(glBindBuffer,2) X(glBindBufferBase,3) X(glBindBufferRange,5) \
    X(glBindFramebuffer,2) X(glBindSampler,2) X(glBindTexture,2) X(glBindVertexArray,1) X(glBindVertexBuffer,4) \
    X(glBlendEquation,1) X(glBlendFunc,2) X(glBlitFramebuffer,10) X(glClear,1) X(glClearStencil,1) X(glColorMask,4) \
    X(glCopyTexSubImage2D,8) X(glCullFace,1) X(glDeleteProgram,1) X(glDepthFunc,1) X(glDepthMask,1) X(glDisable,1) \
    X(glDrawArrays,3) X(glDrawElements,4) X(glDrawRangeElements,6) X(glEnable,1) X(glEndQuery,1) X(glFlush,0) \
    X(glFramebufferTexture2D,5) X(glPixelStorei,2) X(glReadBuffer,1) X(glSamplerParameteri,3) X(glScissor,4) \
    X(glStencilFunc,3) X(glStencilMask,1) X(glStencilOp,3) X(glTexParameteri,3) X(glTexStorage2D,5) X(glTexStorage3D,6) \
    X(glUseProgram,1) X(glViewport,4)
/* recorded in a form of their own */
#define DRV_OTHERS(X) \
    X(skip) X(glBlendColor) X(glClearColor) X(glClearDepthf) X(glDrawBuffers) X(glBufferData) X(glTexSubImage2D) X(glTexSubImage3D) X(glTexImage2D) \
    X(glDeleteBuffers) X(glDeleteTextures) X(glDeleteFramebuffers) X(glDeleteVertexArrays) X(glGen) X(glFenceSync) X(glGetError) \
    X(glCheckFramebufferStatus) X(mark) X(call) X(end)
#define DRV_ID(name,...) D_##name,
enum { DRV_OTHERS(DRV_ID) DRV_CALLS(DRV_ID) DRV_KINDS };
#undef DRV_ID
#define DRV_NAME(name,...) #name,
static const char *const drv_name[]={DRV_OTHERS(DRV_NAME) DRV_CALLS(DRV_NAME)};
#undef DRV_NAME

#define DRV_P0 void
#define DRV_P1 uint32_t a
#define DRV_P2 DRV_P1,uint32_t b
#define DRV_P3 DRV_P2,uint32_t c
#define DRV_P4 DRV_P3,uint32_t d
#define DRV_P5 DRV_P4,uint32_t e
#define DRV_P6 DRV_P5,uint32_t f
#define DRV_P8 DRV_P6,uint32_t g,uint32_t h
#define DRV_P10 DRV_P8,uint32_t i,uint32_t j
#define DRV_A0
#define DRV_A1 a
#define DRV_A2 a,b
#define DRV_A3 a,b,c
#define DRV_A4 a,b,c,d
#define DRV_A5 a,b,c,d,e
#define DRV_A6 a,b,c,d,e,f
#define DRV_A8 a,b,c,d,e,f,g,h
#define DRV_A10 a,b,c,d,e,f,g,h,i,j
#define DRV_S0
#define DRV_S1 w[0]=a;
#define DRV_S2 DRV_S1 w[1]=b;
#define DRV_S3 DRV_S2 w[2]=c;
#define DRV_S4 DRV_S3 w[3]=d;
#define DRV_S5 DRV_S4 w[4]=e;
#define DRV_S6 DRV_S5 w[5]=f;
#define DRV_S8 DRV_S6 w[6]=g; w[7]=h;
#define DRV_S10 DRV_S8 w[8]=i; w[9]=j;
#define DRV_W0
#define DRV_W1 w[0]
#define DRV_W2 w[0],w[1]
#define DRV_W3 w[0],w[1],w[2]
#define DRV_W4 w[0],w[1],w[2],w[3]
#define DRV_W5 w[0],w[1],w[2],w[3],w[4]
#define DRV_W6 w[0],w[1],w[2],w[3],w[4],w[5]
#define DRV_W8 w[0],w[1],w[2],w[3],w[4],w[5],w[6],w[7]
#define DRV_W10 w[0],w[1],w[2],w[3],w[4],w[5],w[6],w[7],w[8],w[9]
/* Integers and pointers only: each is one word, in the same registers whatever its type. */
#define DRV_RECORD(name,n) \
    static inline void d_##name(DRV_P##n){ \
        if(drv_here()){((void(*)(DRV_P##n))p_##name)(DRV_A##n);return;} \
        uint32_t *w=drv_put(D_##name,n);(void)w;DRV_S##n \
    }
DRV_CALLS(DRV_RECORD)
#undef DRV_RECORD

typedef void (*DrvTask)(uint32_t,uint32_t);
/* TASK on the driver's thread, in its turn. */
static void drv_later(DrvTask task,uint32_t a,uint32_t b){
    if(drv_here()){task(a,b);return;}
    uint32_t *w=drv_put(D_call,3);
    w[0]=(uint32_t)(uintptr_t)task;w[1]=a;w[2]=b;
}
/* The same, and waits for it. */
static void drv_run(DrvTask task,uint32_t a,uint32_t b){
    drv_later(task,a,b);
    if(!drv_here())drv_sync(2);
}
static void drv_mark(unsigned kind,unsigned value){
    if(drv_here()){h2_mark(kind,value);return;}
    if(!h2_marks)return;
    uint32_t *w=drv_put(D_mark,2);w[0]=kind;w[1]=value;
}

static inline uint32_t drv_bits(float v){uint32_t u;memcpy(&u,&v,4);return u;}
static inline float drv_float(uint32_t u){float v;memcpy(&v,&u,4);return v;}
static void d_glBlendColor(float r,float g,float b,float a){
    if(drv_here()){p_glBlendColor(r,g,b,a);return;}
    uint32_t *w=drv_put(D_glBlendColor,4);w[0]=drv_bits(r);w[1]=drv_bits(g);w[2]=drv_bits(b);w[3]=drv_bits(a);
}
static void d_glClearColor(float r,float g,float b,float a){
    if(drv_here()){p_glClearColor(r,g,b,a);return;}
    uint32_t *w=drv_put(D_glClearColor,4);w[0]=drv_bits(r);w[1]=drv_bits(g);w[2]=drv_bits(b);w[3]=drv_bits(a);
}
static void d_glClearDepthf(float v){
    if(drv_here()){p_glClearDepthf(v);return;}
    drv_put(D_glClearDepthf,1)[0]=drv_bits(v);
}
static void d_glDrawBuffers(GLsizei n,const GLenum *which){
    if(drv_here()){p_glDrawBuffers(n,which);return;}
    if(n!=1)abort();
    drv_put(D_glDrawBuffers,1)[0]=*which;
}
struct DrvLarge {GLenum target,format,type;GLint level,x,y,z;GLsizei w,h;const void *data;size_t size;GLenum usage;int layers;};
static void drv_large(uint32_t at,uint32_t unused){
    const struct DrvLarge *l=(const struct DrvLarge*)(uintptr_t)at;
    (void)unused;
    if(l->usage)p_glBufferData(l->target,l->size,l->data,l->usage);
    else if(l->layers)p_glTexSubImage3D(l->target,l->level,l->x,l->y,l->z,l->w,l->h,1,l->format,l->type,l->data);
    else p_glTexSubImage2D(l->target,l->level,l->x,l->y,l->w,l->h,l->format,l->type,l->data);
}
static void d_glBufferData(GLenum target,GLsizeiptr size,const void *data,GLenum usage){
    if(drv_here()){p_glBufferData(target,size,data,usage);return;}
    if(data&&size>DRV_BYTES/4){
        struct DrvLarge l={.target=target,.size=size,.data=data,.usage=usage};
        drv_run(drv_large,(uint32_t)(uintptr_t)&l,0);
        return;
    }
    uint32_t at=data?drv_copy(data,size):0;
    uint32_t *w=drv_put(D_glBufferData,6);w[0]=target;w[1]=size;w[2]=data!=NULL;w[3]=at;w[4]=drv_bytes_filled;w[5]=usage;
}
static size_t drv_pixels(GLsizei w,GLsizei h,GLenum format,GLenum type){
    if(!(format==GL_RGBA&&(type==GL_UNSIGNED_BYTE||type==GL_BYTE||type==GL_FLOAT))&&!(format==GL_DEPTH_STENCIL&&type==GL_UNSIGNED_INT_24_8))abort();
    return (size_t)w*h*(type==GL_FLOAT?16:4);
}
static void d_glTexSubImage2D(GLenum target,GLint level,GLint x,GLint y,GLsizei width,GLsizei height,GLenum format,GLenum type,const void *data){
    if(drv_here()){p_glTexSubImage2D(target,level,x,y,width,height,format,type,data);return;}
    size_t const size=drv_pixels(width,height,format,type);
    if(size>DRV_BYTES/4){
        struct DrvLarge l={.target=target,.level=level,.x=x,.y=y,.w=width,.h=height,.format=format,.type=type,.data=data};
        drv_run(drv_large,(uint32_t)(uintptr_t)&l,0);
        return;
    }
    uint32_t at=drv_copy(data,size);
    uint32_t *w=drv_put(D_glTexSubImage2D,10);
    w[0]=target;w[1]=level;w[2]=x;w[3]=y;w[4]=width;w[5]=height;w[6]=format;w[7]=type;w[8]=at;w[9]=drv_bytes_filled;
}
static void d_glTexSubImage3D(GLenum target,GLint level,GLint x,GLint y,GLint z,GLsizei width,GLsizei height,GLsizei depth,GLenum format,GLenum type,const void *data){
    if(drv_here()){p_glTexSubImage3D(target,level,x,y,z,width,height,depth,format,type,data);return;}
    size_t const size=drv_pixels(width,height,format,type);
    if(depth!=1)abort();
    if(size>DRV_BYTES/4){
        struct DrvLarge l={.target=target,.level=level,.x=x,.y=y,.z=z,.w=width,.h=height,.format=format,.type=type,.data=data,.layers=1};
        drv_run(drv_large,(uint32_t)(uintptr_t)&l,0);
        return;
    }
    uint32_t at=drv_copy(data,size);
    uint32_t *w=drv_put(D_glTexSubImage3D,11);
    w[0]=target;w[1]=level;w[2]=x;w[3]=y;w[4]=width;w[5]=height;w[6]=format;w[7]=type;w[8]=at;w[9]=drv_bytes_filled;w[10]=z;
}
static void d_glTexImage2D(GLenum target,GLint level,GLint inside,GLsizei width,GLsizei height,GLint border,GLenum format,GLenum type,const void *data){
    if(drv_here()){p_glTexImage2D(target,level,inside,width,height,border,format,type,data);return;}
    if(data)abort();
    uint32_t *w=drv_put(D_glTexImage2D,8);
    w[0]=target;w[1]=level;w[2]=inside;w[3]=width;w[4]=height;w[5]=border;w[6]=format;w[7]=type;
}

/* ---- names ---- */
enum { NAMES_TEXTURE,NAMES_BUFFER,NAMES_FRAMEBUFFER,NAMES_QUERY,NAMES_SAMPLER,NAMES_PROGRAM,NAMES_KINDS };
static struct { GLuint name[DRV_NAMES];unsigned used,asked;atomic_uint made; } drv_names[NAMES_KINDS];
static void drv_gen(unsigned kind,GLuint *name){
    switch(kind){
    case NAMES_TEXTURE:p_glGenTextures(1,name);break;
    case NAMES_BUFFER:p_glGenBuffers(1,name);break;
    case NAMES_FRAMEBUFFER:p_glGenFramebuffers(1,name);break;
    case NAMES_QUERY:p_glGenQueries(1,name);break;
    case NAMES_SAMPLER:p_glGenSamplers(1,name);break;
    case NAMES_PROGRAM:*name=p_glCreateProgram();break;
    }
}
static void drv_take(unsigned kind,GLsizei n,GLuint *out){
    for(;n>0;n--,out++){
        if(drv_here()){drv_gen(kind,out);continue;}
        __typeof__(drv_names[0]) *s=drv_names+kind;
        if(s->asked-s->used<=DRV_NAMES/2){
            s->asked=s->used+DRV_NAMES;
            uint32_t *w=drv_put(D_glGen,2);w[0]=kind;w[1]=s->asked;
        }
        if(atomic_load_explicit(&s->made,memory_order_acquire)==s->used)drv_sync(3);
        *out=s->name[s->used++%DRV_NAMES];
    }
}
static void d_glGenTextures(GLsizei n,GLuint *out){drv_take(NAMES_TEXTURE,n,out);}
static void d_glGenBuffers(GLsizei n,GLuint *out){drv_take(NAMES_BUFFER,n,out);}
static void d_glGenFramebuffers(GLsizei n,GLuint *out){drv_take(NAMES_FRAMEBUFFER,n,out);}
static void d_glGenQueries(GLsizei n,GLuint *out){drv_take(NAMES_QUERY,n,out);}
static void d_glGenSamplers(GLsizei n,GLuint *out){drv_take(NAMES_SAMPLER,n,out);}
#define DRV_DELETE(name) static void d_##name(GLsizei n,const GLuint *which){ \
        if(drv_here()){p_##name(n,which);return;} \
        for(;n>0;n--)drv_put(D_##name,1)[0]=*which++; \
    }
DRV_DELETE(glDeleteTextures) DRV_DELETE(glDeleteBuffers) DRV_DELETE(glDeleteFramebuffers) DRV_DELETE(glDeleteVertexArrays)
#undef DRV_DELETE

/* ---- checks ---- */
static int drv_errors(const char *name,unsigned at){
    static unsigned told;
    GLenum e=p_glGetError();
    if(e==GL_NO_ERROR)return 1;
    if(told++<24)fprintf(stderr,"H2GL error code %x in %s at %u\n",e,name,at);
    return 0;
}
static int drv_checked(const char *name,unsigned at){
    if(drv_here())return drv_errors(name,at);
    uint32_t *w=drv_put(D_glGetError,2);w[0]=(uint32_t)(uintptr_t)name;w[1]=at;
    return 1;
}
static GLenum d_glCheckFramebufferStatus(GLenum target){
    if(drv_here())return p_glCheckFramebufferStatus(target);
    drv_put(D_glCheckFramebufferStatus,1)[0]=target;
    return GL_FRAMEBUFFER_COMPLETE;
}

/* ---- fences ----
   They pass in the order they were made. The driver's thread looks at the oldest
   one whenever it has made what was shown to it. */
static struct DrvFence { GLsync real;atomic_uint passed;int held; } drv_fences[DRV_FENCES];   /* held: the graphics thread's, until it deletes it */
static unsigned drv_fence_next;                         /* the graphics thread */
static unsigned drv_fence_made,drv_fence_seen;          /* the driver's */
static unsigned short drv_fence_order[DRV_FENCES];      /* and the slots in the order they were made: some are kept much longer than others */
static GLsync d_glFenceSync(GLenum condition,GLbitfield flags){
    if(drv_here())return p_glFenceSync(condition,flags);
    unsigned slot,looks=0;
    do{slot=drv_fence_next++%DRV_FENCES;if(looks++==DRV_FENCES)abort();}while(drv_fences[slot].held);
    drv_fences[slot].held=1;
    drv_put(D_glFenceSync,1)[0]=slot;
    return (GLsync)(drv_fences+slot);
}
static GLenum d_glClientWaitSync(GLsync sync,GLbitfield flags,GLuint64 most){
    if(drv_here())return p_glClientWaitSync(sync,flags,most);
    struct DrvFence *f=(struct DrvFence*)sync;
    if(atomic_load_explicit(&f->passed,memory_order_acquire))return GL_ALREADY_SIGNALED;
    if(!most)return GL_TIMEOUT_EXPIRED;
    atomic_store(&drv_fence_wanted,1);
    drv_put(D_skip,0);                                  /* it may be asleep: something new to look at */
    drv_show();
    while(!atomic_load(&f->passed))h2_nap(&f->passed,0);
    atomic_store(&drv_fence_wanted,0);
    return GL_CONDITION_SATISFIED;
}
static void d_glDeleteSync(GLsync sync){
    if(drv_here()){p_glDeleteSync(sync);return;}
    struct DrvFence *f=(struct DrvFence*)sync;
    if(!atomic_load(&f->passed))d_glClientWaitSync(sync,0,1);
    atomic_store(&f->passed,0);
    f->held=0;
}
static void try_results(void);
/* The fences and visibility tests that have passed. WAIT: at least one fence. */
static void drv_look(int wait){
    if(drv_closed)return;
    while(drv_fence_seen!=drv_fence_made){
        struct DrvFence *f=drv_fences+drv_fence_order[drv_fence_seen%DRV_FENCES];
        GLenum result=p_glClientWaitSync(f->real,wait?GL_SYNC_FLUSH_COMMANDS_BIT:0,wait?1000000000ull:0);
        if(result==GL_TIMEOUT_EXPIRED)break;
        if(result==GL_WAIT_FAILED)p_glFinish();
        p_glDeleteSync(f->real);f->real=NULL;
        atomic_store(&f->passed,1);
        if(atomic_load(&drv_fence_wanted))h2_wake(&f->passed);
        drv_fence_seen++;wait=0;
    }
    try_results();
}

/* ---- the rest: with an answer the graphics thread waits for ---- */
struct DrvRead {GLint x,y;GLsizei w,h;GLenum format,type;void *out;};
static void drv_read(uint32_t at,uint32_t unused){
    const struct DrvRead *r=(const struct DrvRead*)(uintptr_t)at;
    (void)unused;p_glReadPixels(r->x,r->y,r->w,r->h,r->format,r->type,r->out);
}
static void d_glReadPixels(GLint x,GLint y,GLsizei w,GLsizei h,GLenum format,GLenum type,void *out){
    struct DrvRead r={x,y,w,h,format,type,out};
    drv_run(drv_read,(uint32_t)(uintptr_t)&r,0);
}
static void drv_finish(uint32_t a,uint32_t b){(void)a;(void)b;p_glFinish();}
static void d_glFinish(void){drv_run(drv_finish,0,0);}
static void drv_query(uint32_t id,uint32_t out){p_glGetQueryObjectuiv(id,GL_QUERY_RESULT,(GLuint*)(uintptr_t)out);}
static void d_glGetQueryObjectuiv(GLuint id,GLenum what,GLuint *out){
    if(drv_here()){p_glGetQueryObjectuiv(id,what,out);return;}
    if(what!=GL_QUERY_RESULT)abort();
    drv_run(drv_query,id,(uint32_t)(uintptr_t)out);
}
static void drv_must(const char *name){
    if(drv_here())return;
    fprintf(stderr,"H2DRIVER %s on the wrong thread\n",name);abort();
}

/* ---- the driver's thread ---- */
static int drv_times;                                   /* H2_DRIVER_TIMES: the calls' times are reported after so many pictures */
static struct { unsigned calls,told_calls;uint64_t ticks,told_ticks; } drv_time[DRV_KINDS];
static void drv_report(uint32_t frames,uint32_t unused){
    char line[4096];
    int at=snprintf(line,sizeof line,"GLTIME %u",frames);
    (void)unused;
    for(unsigned i=1;i<DRV_KINDS;i++){
        unsigned const n=drv_time[i].calls-drv_time[i].told_calls;
        double const us=(drv_time[i].ticks-drv_time[i].told_ticks)/24./drv_times;
        if(us>=2&&at<3900)at+=snprintf(line+at,sizeof line-at," %s=%.1f/%.0fus",drv_name[i]+(drv_name[i][0]=='g'?2:0),n/(double)drv_times,us);
        drv_time[i].told_calls=drv_time[i].calls;drv_time[i].told_ticks=drv_time[i].ticks;
    }
    fprintf(stderr,"%s\n",line);
}
static int drv_make(unsigned at,unsigned to){
    unsigned step=0;
    while(at!=to){
        const uint32_t *w=drv_ring+at%DRV_WORDS;
        unsigned const id=*w&0xffff,words=*w>>16;
        uint64_t const began=drv_times?h2_counter():0;
        w++;
        switch(id){
        case D_skip:break;
        #define DRV_MAKE(name,n) case D_##name:((void(*)(DRV_P##n))p_##name)(DRV_W##n);break;
        DRV_CALLS(DRV_MAKE)
        #undef DRV_MAKE
        case D_glBlendColor:p_glBlendColor(drv_float(w[0]),drv_float(w[1]),drv_float(w[2]),drv_float(w[3]));break;
        case D_glClearColor:p_glClearColor(drv_float(w[0]),drv_float(w[1]),drv_float(w[2]),drv_float(w[3]));break;
        case D_glClearDepthf:p_glClearDepthf(drv_float(w[0]));break;
        case D_glDrawBuffers:p_glDrawBuffers(1,w);break;
        case D_glBufferData:
            p_glBufferData(w[0],w[1],w[2]?drv_bytes+w[3]%DRV_BYTES:NULL,w[5]);
            if(w[2])atomic_store_explicit(&drv_bytes_done,w[4],memory_order_release);
            break;
        case D_glTexSubImage2D:
            p_glTexSubImage2D(w[0],w[1],w[2],w[3],w[4],w[5],w[6],w[7],drv_bytes+w[8]%DRV_BYTES);
            atomic_store_explicit(&drv_bytes_done,w[9],memory_order_release);
            break;
        case D_glTexSubImage3D:
            p_glTexSubImage3D(w[0],w[1],w[2],w[3],w[10],w[4],w[5],1,w[6],w[7],drv_bytes+w[8]%DRV_BYTES);
            atomic_store_explicit(&drv_bytes_done,w[9],memory_order_release);
            break;
        case D_glTexImage2D:p_glTexImage2D(w[0],w[1],w[2],w[3],w[4],w[5],w[6],w[7],NULL);break;
        case D_glDeleteBuffers:p_glDeleteBuffers(1,w);break;
        case D_glDeleteTextures:p_glDeleteTextures(1,w);break;
        case D_glDeleteFramebuffers:p_glDeleteFramebuffers(1,w);break;
        case D_glDeleteVertexArrays:p_glDeleteVertexArrays(1,w);break;
        case D_glGen:
            for(unsigned made=atomic_load(&drv_names[w[0]].made);made!=w[1];){
                drv_gen(w[0],&drv_names[w[0]].name[made%DRV_NAMES]);
                atomic_store_explicit(&drv_names[w[0]].made,++made,memory_order_release);
            }
            break;
        case D_glFenceSync:
            if(!(drv_fences[w[0]].real=p_glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0)))abort();
            drv_fence_order[drv_fence_made++%DRV_FENCES]=w[0];
            break;
        case D_glGetError:drv_errors((const char*)(uintptr_t)w[0],w[1]);break;
        case D_glCheckFramebufferStatus:
            if(p_glCheckFramebufferStatus(w[0])!=GL_FRAMEBUFFER_COMPLETE){
                static unsigned told;
                if(told++<18)fprintf(stderr,"H2GL incomplete framebuffer\n");
            }
            break;
        case D_mark:h2_mark(w[0],w[1]);break;
        case D_call:((DrvTask)(uintptr_t)w[0])(w[1],w[2]);break;
        case D_end:return 0;
        default:fprintf(stderr,"H2DRIVER call %u at %u\n",id,at);abort();
        }
        if(drv_times){drv_time[id].ticks+=h2_counter()-began;drv_time[id].calls++;}
        at+=words;
        if(at==to||++step==DRV_STEP){
            step=0;
            atomic_store_explicit(&drv_done,at,memory_order_release);
            atomic_thread_fence(memory_order_seq_cst);
            if(atomic_load_explicit(&drv_waiting,memory_order_relaxed))h2_wake(&drv_done);
        }
    }
    return 1;
}
static void *drv_main(void *unused){
    unsigned at=0,to;
    (void)unused;
    prctl(PR_SET_NAME,"H2 driver",0,0,0);
    atomic_store(&drv_self,__builtin_thread_pointer());
    for(;;){
        int look=0;
        while((to=atomic_load_explicit(&drv_shown,memory_order_acquire))==at){
            if(atomic_load(&drv_fence_wanted)&&drv_fence_seen!=drv_fence_made){drv_look(1);continue;}
            if(++look<DRV_LOOKS){h2_relax();continue;}
            h2_mark(MARK_DRIVER_SLEEP,0);
            atomic_store(&drv_asleep,1);
            if(atomic_load(&drv_shown)==at)h2_nap(&drv_asleep,1);
            h2_mark(MARK_DRIVER_WAKE,0);
            atomic_store(&drv_asleep,0);
            look=0;
        }
        if(!drv_make(at,to))return NULL;
        at=to;
        drv_look(0);
    }
}
static void drv_start(void){
    const char *v=getenv("H2_DRIVER");
    if(drv_on||(v&&!strcmp(v,"0")))return;
    drv_times=(v=getenv("H2_DRIVER_TIMES"))?atoi(v):0;
    if(pthread_create(&drv_thread,NULL,drv_main,NULL))return;
    while(!atomic_load(&drv_self))sched_yield();
    drv_on=1;
}
static void drv_stop(void){
    if(!drv_on)return;
    drv_sync(2);
    drv_put(D_end,0);
    drv_show();
    pthread_join(drv_thread,NULL);
    drv_on=0;
}

/* from here on every name means the functions above */
#undef glActiveTexture
#define glActiveTexture d_glActiveTexture
#undef glBeginQuery
#define glBeginQuery d_glBeginQuery
#undef glBindBuffer
#define glBindBuffer d_glBindBuffer
#undef glBindBufferBase
#define glBindBufferBase d_glBindBufferBase
#undef glBindBufferRange
#define glBindBufferRange d_glBindBufferRange
#undef glBindFramebuffer
#define glBindFramebuffer d_glBindFramebuffer
#undef glBindSampler
#define glBindSampler d_glBindSampler
#undef glBindTexture
#define glBindTexture d_glBindTexture
#undef glBindVertexArray
#define glBindVertexArray d_glBindVertexArray
#undef glBindVertexBuffer
#define glBindVertexBuffer d_glBindVertexBuffer
#undef glBlendEquation
#define glBlendEquation d_glBlendEquation
#undef glBlendFunc
#define glBlendFunc d_glBlendFunc
#undef glBlitFramebuffer
#define glBlitFramebuffer d_glBlitFramebuffer
#undef glClear
#define glClear d_glClear
#undef glClearStencil
#define glClearStencil d_glClearStencil
#undef glColorMask
#define glColorMask d_glColorMask
#undef glCopyTexSubImage2D
#define glCopyTexSubImage2D d_glCopyTexSubImage2D
#undef glCullFace
#define glCullFace d_glCullFace
#undef glDeleteProgram
#define glDeleteProgram d_glDeleteProgram
#undef glDepthFunc
#define glDepthFunc d_glDepthFunc
#undef glDepthMask
#define glDepthMask d_glDepthMask
#undef glDisable
#define glDisable d_glDisable
#undef glDrawArrays
#define glDrawArrays d_glDrawArrays
#undef glDrawElements
#define glDrawElements d_glDrawElements
#undef glDrawRangeElements
#define glDrawRangeElements d_glDrawRangeElements
#undef glEnable
#define glEnable d_glEnable
#undef glEndQuery
#define glEndQuery d_glEndQuery
#undef glFlush
#define glFlush d_glFlush
#undef glFramebufferTexture2D
#define glFramebufferTexture2D d_glFramebufferTexture2D
#undef glPixelStorei
#define glPixelStorei d_glPixelStorei
#undef glReadBuffer
#define glReadBuffer d_glReadBuffer
#undef glSamplerParameteri
#define glSamplerParameteri d_glSamplerParameteri
#undef glScissor
#define glScissor d_glScissor
#undef glStencilFunc
#define glStencilFunc d_glStencilFunc
#undef glStencilMask
#define glStencilMask d_glStencilMask
#undef glStencilOp
#define glStencilOp d_glStencilOp
#undef glTexParameteri
#define glTexParameteri d_glTexParameteri
#undef glTexStorage2D
#define glTexStorage2D d_glTexStorage2D
#undef glTexStorage3D
#define glTexStorage3D d_glTexStorage3D
#undef glUseProgram
#define glUseProgram d_glUseProgram
#undef glViewport
#define glViewport d_glViewport
#undef glBlendColor
#define glBlendColor d_glBlendColor
#undef glClearColor
#define glClearColor d_glClearColor
#undef glClearDepthf
#define glClearDepthf d_glClearDepthf
#undef glDrawBuffers
#define glDrawBuffers d_glDrawBuffers
#undef glBufferData
#define glBufferData d_glBufferData
#undef glTexSubImage2D
#define glTexSubImage2D d_glTexSubImage2D
#undef glTexSubImage3D
#define glTexSubImage3D d_glTexSubImage3D
#undef glTexImage2D
#define glTexImage2D d_glTexImage2D
#undef glDeleteBuffers
#define glDeleteBuffers d_glDeleteBuffers
#undef glDeleteTextures
#define glDeleteTextures d_glDeleteTextures
#undef glDeleteFramebuffers
#define glDeleteFramebuffers d_glDeleteFramebuffers
#undef glDeleteVertexArrays
#define glDeleteVertexArrays d_glDeleteVertexArrays
#undef glGenTextures
#define glGenTextures d_glGenTextures
#undef glGenBuffers
#define glGenBuffers d_glGenBuffers
#undef glGenFramebuffers
#define glGenFramebuffers d_glGenFramebuffers
#undef glGenQueries
#define glGenQueries d_glGenQueries
#undef glGenSamplers
#define glGenSamplers d_glGenSamplers
#undef glCheckFramebufferStatus
#define glCheckFramebufferStatus d_glCheckFramebufferStatus
#undef glFenceSync
#define glFenceSync d_glFenceSync
#undef glClientWaitSync
#define glClientWaitSync d_glClientWaitSync
#undef glDeleteSync
#define glDeleteSync d_glDeleteSync
#undef glReadPixels
#define glReadPixels d_glReadPixels
#undef glFinish
#define glFinish d_glFinish
#undef glGetQueryObjectuiv
#define glGetQueryObjectuiv d_glGetQueryObjectuiv
/* only on the driver's thread */
#undef glAttachShader
#define glAttachShader (drv_must("glAttachShader"),p_glAttachShader)
#undef glCompileShader
#define glCompileShader (drv_must("glCompileShader"),p_glCompileShader)
#undef glCreateProgram
#define glCreateProgram (drv_must("glCreateProgram"),p_glCreateProgram)
#undef glCreateShader
#define glCreateShader (drv_must("glCreateShader"),p_glCreateShader)
#undef glDeleteShader
#define glDeleteShader (drv_must("glDeleteShader"),p_glDeleteShader)
#undef glEnableVertexAttribArray
#define glEnableVertexAttribArray (drv_must("glEnableVertexAttribArray"),p_glEnableVertexAttribArray)
#undef glGenVertexArrays
#define glGenVertexArrays (drv_must("glGenVertexArrays"),p_glGenVertexArrays)
#undef glGetError
#define glGetError (drv_must("glGetError"),p_glGetError)
#undef glGetIntegerv
#define glGetIntegerv (drv_must("glGetIntegerv"),p_glGetIntegerv)
#undef glGetIntegeri_v
#define glGetIntegeri_v (drv_must("glGetIntegeri_v"),p_glGetIntegeri_v)
#undef glGetProgramInfoLog
#define glGetProgramInfoLog (drv_must("glGetProgramInfoLog"),p_glGetProgramInfoLog)
#undef glGetProgramiv
#define glGetProgramiv (drv_must("glGetProgramiv"),p_glGetProgramiv)
#undef glGetShaderInfoLog
#define glGetShaderInfoLog (drv_must("glGetShaderInfoLog"),p_glGetShaderInfoLog)
#undef glGetShaderiv
#define glGetShaderiv (drv_must("glGetShaderiv"),p_glGetShaderiv)
#undef glGetString
#define glGetString (drv_must("glGetString"),p_glGetString)
#undef glGetStringi
#define glGetStringi (drv_must("glGetStringi"),p_glGetStringi)
#undef glLinkProgram
#define glLinkProgram (drv_must("glLinkProgram"),p_glLinkProgram)
#undef glProgramBinary
#define glProgramBinary (drv_must("glProgramBinary"),p_glProgramBinary)
#undef glGetProgramBinary
#define glGetProgramBinary (drv_must("glGetProgramBinary"),p_glGetProgramBinary)
#undef glProgramParameteri
#define glProgramParameteri (drv_must("glProgramParameteri"),p_glProgramParameteri)
#undef glMapBufferRange
#define glMapBufferRange (drv_must("glMapBufferRange"),p_glMapBufferRange)
#undef glShaderSource
#define glShaderSource (drv_must("glShaderSource"),p_glShaderSource)
#undef glUnmapBuffer
#define glUnmapBuffer (drv_must("glUnmapBuffer"),p_glUnmapBuffer)
#undef glVertexAttribBinding
#define glVertexAttribBinding (drv_must("glVertexAttribBinding"),p_glVertexAttribBinding)
#undef glVertexAttribFormat
#define glVertexAttribFormat (drv_must("glVertexAttribFormat"),p_glVertexAttribFormat)
#undef glVertexAttribPointer
#define glVertexAttribPointer (drv_must("glVertexAttribPointer"),p_glVertexAttribPointer)
#undef eglSwapBuffers
#define eglSwapBuffers (drv_must("eglSwapBuffers"),p_eglSwapBuffers)
#undef eglMakeCurrent
#define eglMakeCurrent (drv_must("eglMakeCurrent"),p_eglMakeCurrent)
