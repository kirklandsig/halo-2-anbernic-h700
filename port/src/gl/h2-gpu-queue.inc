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

/* Only the consumer owns EGL. Producer copies triangles and draw state before
 * returning. Respect the port's memory fences and two-buffer window tickets.
 * A visibility query keeps its serial until the game reads back a result. */
#include <stdatomic.h>
#include <semaphore.h>
#include <errno.h>
#include <assert.h>
extern unsigned h2_native_reclip(unsigned, const struct port_vertex_out *,
    const uint16_t *, unsigned, unsigned, float, const float *,
    struct port_triangle *, struct port_triangle *, struct port_vertex_out *) __attribute__((weak));
#include <sys/prctl.h>
enum { QSIZE=1024, SLOT_MAX=16384, STORAGE=98304, QDRAW=1, QCLEAR=2, QCOPY=3, QVERTEX=4, QRESULTS=5, QCHANGE=6, QOPEN=7, QCLOSE=8 };
struct Cmd {
    /* what nearly every command is asked for, in as few cache lines as can be */
    unsigned kind,count,begin,has_pixel,query,enabled,waves,later,unsafe;
    unsigned flat;                                      /* textures whose place has a w of one (h2_flat in rows.c) */
    unsigned job;                                       /* h2_job_made (rows.c) */
    unsigned elements,element_offset;
    size_t length;
    struct port_pixel_state *state;
    union {void *dest;const uint16_t *read1248;};
    uint64_t direct_end;
    uint64_t alike;                                     /* h2_alike(state), of a draw with LATER; 0: not known */
    unsigned long epoch,scoped_epoch;
    DWORD x,y,w,h,mask,color,fog;
    unsigned face,primitive,native_type,slot,started;
    uint64_t end;
    sem_t ready;
    struct port_target target;
    float clip_registers[8];
    DWORD wave[4][4];                                   /* copy_waves */
    DWORD pattern[32];
    struct port_pixel_state pixel;
} __attribute__((aligned(64)));
// Keep 511 commands in flight. Extra slots protect descriptor owners
// through the next dequeue of the GL consumer. Both cursors keep using
// the power-of-two modulus, including across unsigned wrap.
enum { H2_QUEUE_LIMIT=511 };
_Static_assert((QSIZE&(QSIZE-1))==0 && QSIZE>2,"queue modulus");
static struct Cmd queue[QSIZE];
#include "h2-slices.inc"
_Thread_local struct Route103 *ask103;
static struct Route103 trace103[QSIZE];
static struct port_triangle *storage;
/* A batch can retain at most TRI*3 of the consumed vertices. The producer
 * leaves that whole tail untouched. A wrap breaks the batch at the next
 * direct draw. Other commands keep their original ring and their order. */
static uint64_t stream_published,stream_consumed;
static pthread_mutex_t gate=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t work=PTHREAD_COND_INITIALIZER;    /* the graphics thread waits for commands */
/* And this is for those who wait for it: two threads may at once. (Not a condition of the C library: up to 2.40 those can lose a wake-up
 * where more than one thread waits, its bug 25847.) They sleep on a number that moves with every word from the graphics thread; the gate is
 * held where it moves, and before and after the sleep. */
static atomic_uint told;
static void tell_waiting(void){atomic_fetch_add(&told,1);h2_wake(&told);}
static void wait_told(long most){                        /* (nanoseconds; 0: as long as it takes) */
    const unsigned seen=atomic_load(&told);
    pthread_mutex_unlock(&gate);
    if(most)h2_nap_for(&told,seen,most);else h2_nap(&told,seen);
    pthread_mutex_lock(&gate);
}
static pthread_t worker;
static pthread_once_t boot=PTHREAD_ONCE_INIT;
static unsigned written,read_count,waits,memory_waits,producer_full,peak,stopping;
static uint64_t begin_bytes,end_bytes;
static uint32_t last_access[1u<<20],unknown_access,delivered,completed;
static atomic_uint available;
static unsigned test_tail;
static int defer_visibility;
static void mark_span(const void *ptr,uint64_t len,uint32_t seq){
    if(!ptr||!len)return;
    uint32_t lo=(uintptr_t)ptr;
    if(len-1>UINT32_MAX-lo||len>64u*1024*1024){unknown_access=seq;return;}
    uint32_t end=(lo+(uint32_t)len-1)>>12;
    for(uint32_t i=lo>>12;i<=end;i++)last_access[i]=seq;
}
/* One producer. The GPU only reads a resource until its queue command has
 * consumed the original bytes. The command's GLES objects live longer. */
#include "h2-gpu-span.inc"
static void track_refs(const struct Cmd *c,unsigned seq){
    if(c->kind==QRESULTS||c->kind==QCHANGE)return;
    const struct port_target *t=&c->target;
    mark_surface(0,t->bits,(uint64_t)t->pitch*t->height,seq);
    if(c->kind==QOPEN||c->kind==QCLOSE)return;
    if(c->kind==QCOPY){mark_span(c->dest,4ull*t->width*t->height,seq);return;}
    if(c->kind==QCLEAR||!c->has_pixel)return;
    const struct port_pixel_state *p=c->state;
    if(p->depth||p->stencil)mark_surface(1,p->depth_bits,(uint64_t)p->depth_pitch*p->depth_height,seq);
    for(unsigned i=0;i<4;i++){
        const struct port_sampler *s=p->samplers+i;
        if(!s->on||!s->bits)continue;
        uint64_t length=s->size;
        unsigned n=s->mip_reads?s->mip_levels:1;
        if(n>PORT_SAMPLER_LEVELS||!n){unknown_access=seq;continue;}
        if(n>1)length=(uint64_t)s->mips[n-1].offset+s->mips[n-1].size;
        if(s->cube)length+=5ull*s->face_bytes;
        mark_span(s->bits,length,seq);
        if(s->palette)mark_span(s->palette,1024,seq);
    }
}
/* The next two are the driver's thread's (the graphics thread's where there is none). */
static void collect_tests(unsigned through){
    if((int32_t)(through-completed)<=0)return;
    h2_mark(MARK_GL_FENCE,3);
    while(completed!=through){
        struct Test *q=tests+(completed%TESTS);
        if(q->active){
            glGetQueryObjectuiv(q->id,GL_QUERY_RESULT,&q->result);
            if(q->result)q->result=MANY_PIXELS;
            q->active=0;
        }
        completed++;
    }
    h2_mark(MARK_GL_FENCED,3);
    atomic_store_explicit(&available,completed,memory_order_release);
}
static void all_results(uint32_t through,uint32_t unused){(void)unused;collect_tests(through);}
static void deliver_tests(void){
    unsigned stop=atomic_load_explicit(&available,memory_order_acquire);
    while(delivered!=stop){
        struct Test *q=tests+(delivered++%TESTS);
        port_visibility_query_read(q->serial,q->result);
    }
}
/* Limit polling to draws from frames
 * that have already been handed off for display. The original serial and
 * query object remain live until the actual result is available. */
static void try_results(void){
    if((int32_t)(test_tail-completed)<=0)return;
    unsigned head=completed;
    while(head!=test_tail){
        struct Test *q=tests+head%TESTS;
        if(q->active){
            GLuint ready=0;
            glGetQueryObjectuiv(q->id,GL_QUERY_RESULT_AVAILABLE,&ready);
            if(!ready)break;
        }
        ++head;
    }
    if(head!=completed)collect_tests(head);
}
static void results_until(uint32_t tail,uint32_t unused){(void)unused;test_tail=tail;try_results();}
static unsigned long own_draws,scoped_draws;
static atomic_int background;
/* gate protects both transitions. When the worker is idle let the producer
 * build a short run. Every producer wait and every query/present is urgent.
 * A gap in the command stream cannot strand a producer or a frame. */
// The single producer owns written and end_bytes. Every immutable slot
// becomes available via a release. While the gate is held the renderer
// can consume its entire acquired range before checking the next one.
// Both reserve waits and fences force another acquire and a wakeup.
static _Alignas(64) atomic_uint ready1472;
static _Alignas(64) unsigned posted1472;
static inline unsigned refresh1472(void){
    const unsigned n=atomic_load_explicit(&ready1472,memory_order_acquire);
    posted1472=n;
    if(n-read_count>peak)peak=n-read_count;
    return n;
}
static inline unsigned visible1472(void){
    return read_count==posted1472?refresh1472():posted1472;
}
static unsigned sleeping,awaiting;
static void nudge(void){
    if(sleeping){sleeping=0;pthread_cond_signal(&work);}
}
static void wait_progress(void){
    refresh1472();
    nudge();
    ++awaiting;
    wait_told(0);
    --awaiting;
}
static _Thread_local uintptr_t from_wait;
static void barrier(unsigned seq){
    if(!seq||atomic_load(&background)!=1||pthread_equal(worker,pthread_self()))return;
    pthread_mutex_lock(&gate);
    if(read_count<seq){
        waits++;
        h2_mark(MARK_QUEUE_WAIT,2);
        while(read_count<seq)wait_progress();
        h2_mark(MARK_QUEUE_WAITED,2);
    }
    pthread_mutex_unlock(&gate);
}
static void drain(void){
    if(atomic_load(&background)!=1||pthread_equal(worker,pthread_self()))return;
    pthread_mutex_lock(&gate);
    unsigned seq=refresh1472();
    pthread_mutex_unlock(&gate);
    barrier(seq);
}
static unsigned presented;
static void finish_copy(unsigned seq){
    pthread_mutex_lock(&gate);
    presented=seq;
    tell_waiting();
    pthread_mutex_unlock(&gate);
}
static void wait_pixels(unsigned seq){
    pthread_mutex_lock(&gate);
    if(presented<seq){
        pthread_cond_signal(&work);
        h2_mark(MARK_QUEUE_WAIT,4);
        while(presented<seq)wait_told(0);
        h2_mark(MARK_QUEUE_WAITED,4);
    }
    pthread_mutex_unlock(&gate);
}
/* A single consumer owns these rows. They never alias the port's own scratch
 * buffer. The guest address stays tracked until the matching close. */
static void h2_rows_command(const struct Cmd *c){
    if(c->target.width==H2WIDE_W && c->target.height==H2WIDE_H){
        if(c->kind==QOPEN)h2_wide_start(c->target.bits);
        else {
            h2_wide_end(c->target.bits);
            unsigned n=h2_wide.closes;
            if(n==1 || (n&1023u)==0)fprintf(stderr,"H2WIDE pairs=%u reads=%u writes=%u\n",n,h2_wide.reads,h2_wide.writes);
        }
        return;
    }
    if(c->target.width!=64||c->target.height!=64||c->target.pitch!=256)abort();
    if(c->kind==QOPEN)open1002((DWORD*)c->target.bits);
    else close1002((DWORD*)c->target.bits);
}
extern void h2_native_request_transform(void) __attribute__((weak));
extern void h2_help(unsigned needed,sem_t *ready);      /* (rows.c) */
/* OFFSET modulo SIZE, a multiple of 32768, without a division of 64 bits (right as long as less than 2^47 went through) */
_Static_assert(STORAGE%32768==0&&DIRECT_CAPACITY%32768==0,"in_ring");
static inline unsigned in_ring(uint64_t offset,unsigned size){
    return (unsigned)(offset>>15)%(size>>15)<<15|((unsigned)offset&32767u);
}
static void *submit_work(void *unused){
    defer_visibility=getenv("H2_DEFER_VIS")!=NULL;
    prctl(PR_SET_NAME,"H2 GL",0,0,0);
    int ok=gpu_init();
    if(ok)drv_run(use_mapping,0,0);
    pthread_mutex_lock(&gate);
    atomic_store(&background,ok?1:-1);
    tell_waiting();
    if(!ok){pthread_mutex_unlock(&gate);return NULL;}
    while(1){
        while(read_count==visible1472()&&!stopping){
            sleeping=1;
            drv_show();
            h2_mark(MARK_GL_SLEEP,0);
            pthread_cond_wait(&work,&gate);
            h2_mark(MARK_GL_WAKE,0);
            sleeping=0;
        }
        if(read_count==visible1472()&&stopping)break;
        struct Cmd *c=&queue[read_count%QSIZE];
        const unsigned more=visible1472()-read_count;
        pthread_mutex_unlock(&gate);
        /* (commands lie far apart: each used to begin with half a dozen waits for memory) */
        if(more>2){
            const char *soon=(const char*)&queue[(read_count+2)%QSIZE];
            for(unsigned k=0;k<offsetof(struct Cmd,clip_registers);k+=64)__builtin_prefetch(soon+k);
            __builtin_prefetch(queue[(read_count+1)%QSIZE].state);
        }
        // The previous command is immutable once copied. Force all queries
        // out before a fence, a copy, a transfer, or a change in resources.
        if(probe_count && (c->kind!=QDRAW || !c->query))flush();
        if(!drv_on && defer_visibility && read_count%64==0)try_results();
        unsigned result=0;
        if(pattern_on!=c->enabled || (pattern_on && memcmp(pattern_words,c->pattern,sizeof(pattern_words)))){
            h2_tail.valid=0;
            pattern_on=c->enabled;
            if(pattern_on)memcpy(pattern_words,c->pattern,sizeof(pattern_words));
        }
        gpu_epoch=c->epoch;
        gpu_scoped=c->scoped_epoch;
        gpu_fog=c->fog;
        gpu_waves=c->waves?(const DWORD (*)[4])c->wave:NULL;
        if(c->waves)h2_tail.valid=0;                    /* (the next mesh's may be other ones) */
        has_query=c->query;
        if(c->kind!=QVERTEX)h2_tail.valid=0;
        if(h2_tail.valid&&h2_tail.state!=queue[(read_count-1u)%QSIZE].state){
            fprintf(stderr,"H2PIN nonconsecutive slot\n");
            abort();
        }
        switch(c->kind){
        case QOPEN:case QCLOSE:h2_rows_command(c);break;
        case QVERTEX:
            gpu_alike=c->later?c->alike:0;
            gpu_flat=c->later?c->flat:c->count<=64?quick_look(&stream[c->begin].texture[0][3],sizeof *stream,c->count,1,0):0;
            if(c->element_offset==UINT32_MAX-1u){
                if(!c->later||!c->read1248||!c->elements||c->elements>4096)abort();
                if(c->length!=UINT32_MAX){
                    static unsigned checked1248;
                    if(c->length>=STORAGE||memcmp(c->read1248,storage+c->length,c->elements*2u))abort();
                    if(++checked1248==128||!(checked1248%512u))
                        fprintf(stderr,"H2CHECK1248 %u\n",checked1248);
                }
            }
            gl_first=c->direct_end-c->count;
            if(c->later){
                static unsigned jobs,late,slow;
                if(sem_trywait(&c->ready)){
                    ++late;
                    if(h2_native_request_transform)h2_native_request_transform();
                    /* Only submit completed work. Never inspect a slot's vertex
                     * results, shader selection, or unsafe flag until sem_wait.
                     * Leave small batches and likely direct appends together. */
                    static unsigned seen1222,early1222,draws1222,ready1222,joined1222;
                    ++seen1222;
                    int got1222=0;
                    if(pending.n>=12 && pending.vertices &&
                       !pending.query && !probe_count && !active_test && !has_query &&
                       !native_primitive && !native_elements &&
                       pending.direct+pending.vertices==stream+c->begin){
                        if(h2_tail.valid && h2_tail.state==c->state){
                            ++joined1222;
                        }else{
                            ++early1222;
                            draws1222+=pending.n;
                            h2_tail.valid=0;
                            flush();
                            if(pending.n || pending.vertices)abort();
                            if(sem_trywait(&c->ready)==0){
                                got1222=1;
                                ++ready1222;
                            }
                        }
                    }
                    if(!got1222){
                        drv_show();
                        h2_help(c->job,&c->ready);
                    }
                    if(!(seen1222%16384u))
                        fprintf(stderr,"H2SLACK1222 %u %u %u %u %u\n",
                                seen1222,early1222,draws1222,ready1222,joined1222);
                }
                if(!(++jobs%32768))
                    fprintf(stderr,"H2JOIN draws %u still running %u CPU clip %u\n",jobs,late,slow);
                if(c->unsafe==2){
                    // No depth, color, stencil or query samples. Leave an
                    // unreferenced vertex gap if the next draw can still
                    // use the batch, avoiding an extra framebuffer break.
                    if(c->query||!c->has_pixel||!c->elements)abort();
                    h2_tail.valid=0;
                    if(pending.vertices && pending.direct+pending.vertices==stream+c->begin &&
                       pending.vertices+c->count<=TRI*3)pending.vertices+=c->count;
                    break;
                }
                if(c->unsafe){
                    // Reclip may produce zero triangles and no submit_draw.
                    h2_tail.valid=0;
                    static struct port_vertex_out expanded[4096];
                    static struct port_triangle one[4096*10],two[4096*2];
                    ++slow;
                    unsigned n=h2_native_reclip(c->native_type,stream+c->begin,c->element_offset==UINT32_MAX-1u?c->read1248:(const uint16_t*)(storage+c->element_offset),
                        c->elements,c->face,c->state->depth_near,c->clip_registers,one,two,expanded);
                    if(n)submit_draw(&c->target,one,n,c->x,c->y,c->w,c->h,c->mask,c->state);
                    break;
                }
            }
            if(!c->later&&mapped_copy)h2_commit_vertices(stream+c->begin,c->count);
            current103=(c->later&&trace103[c-queue].planPlusOne)?&trace103[c-queue]:NULL;
            if(current103){
                static unsigned owners862,shared862;
                if(current103->pixel!=c->state||!c->has_pixel||!c->state)abort();
                shared862+=c->state!=&c->pixel;
                if((++owners862&16383u)==1)
                    fprintf(stderr,"H2OWNER862 %u %u\n",owners862,shared862);
            }
            native_primitive=c->primitive;
            native_face=c->face;
            native_elements=c->elements;
            native_indices=NULL;
            if(native_elements){
                if(c->element_offset==UINT32_MAX){
                    static unsigned runs918,checks918;
                    static unsigned long long saved918;
                    const uint16_t *shared=h700_quad_indices(c->count,0);
                    if(!shared||c->later||native_primitive!=GL_TRIANGLES||c->elements!=c->count/4u*6u)abort();
                    if(runs918<256||!(runs918&255u)){
                        ++checks918;
                        for(unsigned i=0,j=0;i<c->count;i+=4,j+=6)
                            if(shared[j]!=i||shared[j+1]!=i+1||shared[j+2]!=i+2||
                               shared[j+3]!=i||shared[j+4]!=i+2||shared[j+5]!=i+3)abort();
                    }
                    saved918+=2*c->elements;
                    if(!(++runs918&65535))fprintf(stderr,"H2QUAD918 %u %u %llu\n",runs918,checks918,saved918);
                    native_indices=shared;
                }else if(c->element_offset==UINT32_MAX-1u){
                    native_indices=c->read1248;
                }else{
                    if(c->element_offset>=STORAGE)abort();
                    native_indices=(const uint16_t*)(storage+c->element_offset);
                }
            }
            submit_draw(&c->target,(const struct port_triangle*)(stream+c->begin),c->count,c->x,c->y,c->w,c->h,c->mask,c->has_pixel?c->state:NULL);
            // A draw without a pixel program uses the static plain state.
            if(!c->has_pixel)h2_tail.valid=0;
            native_primitive=0;current103=NULL;
            native_elements=0;native_indices=NULL;
            break;
        case QCHANGE:
            active1036=c->mask;changed(c->dest,c->length);active1036=0;
            break;
        case QRESULTS:
            if((int32_t)(c->slot-atomic_load(&available))>0){flush();drv_run(all_results,c->slot,0);}
            break;
        case QDRAW:
            active_test=c->query?tests+c->slot:NULL;
            gpu_flat=c->count<=16?quick_look(&storage[c->begin].texture[0][0][3],sizeof *storage,c->count,3,sizeof storage->texture[0]):0;
            result=submit_draw(&c->target,storage+c->begin,c->count,c->x,c->y,c->w,c->h,c->mask,c->has_pixel?c->state:NULL);
            if(active_test&&!active_test->active)active_test->result=result;
            active_test=NULL;
            break;
        case QCLEAR:
            submit_clear(&c->target,c->x,c->y,c->w,c->h,c->mask,c->color);
            break;
        case QCOPY:{
            if(mapped_vertices && coalesce_fences){flush();seal_busy();}
            unsigned long ticket;
            submit_copy(&c->target,c->dest,&ticket);
            if(defer_visibility && screen_surface){
                drv_later(results_until,c->slot,0);
            }else drv_run(all_results,c->slot,0);
            finish_copy(read_count+1);
            break;
        }}
        if(c->kind==QVERTEX && mapped_vertices){
            if(pending.vertices && c->direct_end>gl_block+GL_GUARD)flush();
            retire_for(c->direct_end);
        }
        pthread_mutex_lock(&gate);
        if(c->kind==QVERTEX)stream_consumed=c->direct_end;
        begin_bytes=c->end;
        read_count++;
        if(awaiting)tell_waiting();
    }
    pthread_mutex_unlock(&gate);
    flush();
    if(mapped_vertices){seal_busy();while(oldest!=newest)retire_one();}
    drv_run(release_device,0,0);
    drv_stop();
    return NULL;
}
static void stop_queue(void){
    if(atomic_load(&background)!=1||pthread_equal(worker,pthread_self()))return;
    pthread_mutex_lock(&gate);stopping=1;pthread_cond_broadcast(&work);pthread_mutex_unlock(&gate);
    pthread_join(worker,NULL);
    atomic_store(&background,-1);
}
/* At the game's presentation boundary no further jobs will be enqueued.
 * Finish every submitted draw before the transform or audio workers stop. */
void h2_player_join_gpu(void){
    drain();
    stop_queue();
    fprintf(stderr,"H2PLAYER render queue joined\n");
}
static void launch(void){
    if(!getenv("H2_QUEUE")){atomic_store(&background,-1);return;}
    storage=malloc(STORAGE*sizeof(*storage));
    stream=malloc(DIRECT_CAPACITY*sizeof(*stream));
    if(!storage||!stream){free(storage);free(stream);atomic_store(&background,-1);return;}
    pthread_mutex_lock(&gate);
    if(pthread_create(&worker,NULL,submit_work,NULL)){
        atomic_store(&background,-1);
    }else{
        while(!atomic_load(&background))wait_told(0);
        if(atomic_load(&background)==1)atexit(stop_queue);
    }
    pthread_mutex_unlock(&gate);
}
static int queued(void){
    pthread_once(&boot,launch);
    return atomic_load(&background)==1;
}
/* There is one producer, the port's device thread. The slot is invisible
 * until publish. A wait can consume earlier slots during a large copy. */
/* Only the producer reserves space and increments the three write cursors.
 * Each publish holds the lock already. Remember the consumer positions
 * there. An older snapshot only underestimates free space. If any ring
 * might fill, get a fresh snapshot before waiting. No command or storage
 * slot is recycled without an acquire of the corresponding completion. */
static unsigned free_commands_at;
/* A command owns the final read of an index permutation. Both cursors
 * below are producer snapshots, the second acquired under the queue mutex.
 * A stale completion may deny a replacement, never allow an early one.
 * Unsigned subtraction remains valid through wrap since the number of
 * outstanding commands is bounded by the queue capacity. */
static inline int live1248(unsigned end,unsigned retired,unsigned seq){
    return end-seq < end-retired;
}

static unsigned denied1248;
int h2_held1248(unsigned seq){
    int held=live1248(written,free_commands_at,seq);
    denied1248+=held;
    return held;
}

static uint64_t free_storage_at,free_stream_at;
static inline void remember_progress(void){
    free_commands_at=read_count;
    free_storage_at=begin_bytes;
    free_stream_at=stream_consumed;
}
/* For the thread that makes the commands: three quarters of those there is room for are still to be looked at. */
int h2_far_ahead(void){return written-free_commands_at>=H2_QUEUE_LIMIT*3u/4u;}
/* A command from a thread that is not the port's now: it would write over the other's. */
static uintptr_t stranger_via;
static __attribute__((noinline)) void stranger(const char *what,unsigned kind,void *from){
    static atomic_uint told;
    char name[32]="";
    if(atomic_fetch_add(&told,1)>=200)return;
    prctl(PR_GET_NAME,name,0,0,0);
    fprintf(stderr,"H2STRANGER %s kind %u thread %s from %p owner %p self %p via %08lx\n",what,kind,name,from,h2_port_thread,__builtin_thread_pointer(),(unsigned long)stranger_via);
}
static struct Cmd *reserve(unsigned kind,const struct port_target *t,unsigned count){
    if(h2_port_thread!=__builtin_thread_pointer())stranger("reserve",kind,__builtin_return_address(0));
    uint64_t offset=end_bytes;
    if(in_ring(offset,STORAGE)+count>STORAGE)offset+=STORAGE-in_ring(offset,STORAGE);
    if(written-free_commands_at>=H2_QUEUE_LIMIT||offset+count-free_storage_at>STORAGE){
        pthread_mutex_lock(&gate);
        int began1380=0;
        while(written-read_count>=H2_QUEUE_LIMIT||offset+count-begin_bytes>STORAGE){
            if(!began1380){began1380=1;h2_mark(MARK_QUEUE_WAIT,1);}
            producer_full++;wait_progress();
        }
        if(began1380)h2_mark(MARK_QUEUE_WAITED,1);
        remember_progress();
        pthread_mutex_unlock(&gate);
    }
    struct Cmd *c=queue+written%QSIZE;
    const char *const next=(const char*)&queue[(written+1)%QSIZE];
    for(unsigned k=0;k<offsetof(struct Cmd,clip_registers);k+=64)__builtin_prefetch(next+k,1);
    c->later=0;
    c->state=&c->pixel;
    c->end=offset+count;c->begin=in_ring(offset,STORAGE);c->count=count;
    c->kind=kind;c->target=*t;c->query=0;
    c->epoch=port_memory_epoch-own_draws;
    c->scoped_epoch=c->epoch-scoped_draws;
    c->fog=D3D__RenderState[D3DRS_FOGCOLOR];
    return c;
}
static uint64_t vertex_region(unsigned count){
    uint64_t offset=stream_published;
    if(in_ring(offset,DIRECT_CAPACITY)+count>DIRECT_CAPACITY)
        offset+=DIRECT_CAPACITY-in_ring(offset,DIRECT_CAPACITY);
    unsigned limit=DIRECT_CAPACITY-(mapped_vertices?GL_GUARD:DIRECT_TAIL);
    if(offset+count-free_stream_at>limit){
        pthread_mutex_lock(&gate);
        int began1380=0;
        while(offset+count-stream_consumed>limit){
            if(!began1380){began1380=1;h2_mark(MARK_QUEUE_WAIT,3);}
            producer_full++;
            wait_progress();
        }
        if(began1380)h2_mark(MARK_QUEUE_WAITED,3);
        remember_progress();
        pthread_mutex_unlock(&gate);
    }
    return offset;
}
/* One producer. A view here does not publish a command. On the fallback
 * path the CPU reads the view synchronously and reuses it for the next
 * draw. A raw submission claims this same region only after both workers
 * have finished. vertex_region keeps the pending batch protected too. */
struct port_vertex_out *h2_vertex_view(unsigned count,struct port_vertex_out *original){
    static int enabled=-1;
    if(enabled<0)enabled=getenv("H2_VERTEX_VIEW")&&getenv("H2_DIRECT");
    if(!enabled || !count || count>DIRECT_TAIL || !queued())return NULL;
    struct port_vertex_out *direct=stream+in_ring(vertex_region(count),DIRECT_CAPACITY);
    // The wrapper does not accept a nonlinear target. Keep the same
    // dense permutation and in-place expansion, in the already allocated
    // game buffer. Both asynchronous paths also check target eligibility.
    const struct D3DPixelContainer *rt964=(const struct D3DPixelContainer*)port_graphics.render_target;
    if(mapped_vertices && !mapped_copy && original && rt964 && !rt964->Size){
        static unsigned avoided964,vertices964;
        vertices964+=count;
        if(++avoided964==1||!(avoided964&1023u))
            fprintf(stderr,"H2STORE964 %u %u %u\n",(unsigned)port_graphics.swaps,avoided964,vertices964);
        return original;
    }
    return direct;
}
static struct Cmd *reserve_vertices(const struct port_target *t,unsigned count,const uint16_t *map,unsigned length){
    size_t bytes=length*sizeof(*map);
    struct Cmd *c=reserve(QVERTEX,t,(bytes+sizeof(*storage)-1)/sizeof(*storage));
    c->elements=length;
    c->flat=0;
    c->element_offset=c->begin;
    if(length)memcpy(storage+c->begin,map,bytes);
    uint64_t offset=vertex_region(count);
    c->begin=in_ring(offset,DIRECT_CAPACITY);
    c->direct_end=stream_published=offset+count;
    return c;
}
static unsigned publish(struct Cmd *c){
    if(h2_port_thread!=__builtin_thread_pointer())stranger("publish",c->kind,__builtin_return_address(0));
    c->enabled=(c->kind==QDRAW||c->kind==QVERTEX)?h2_copy_pattern(c->pattern):0;
    if(c->kind!=QVERTEX||!c->has_pixel||c->state!=h2_prev.value||h2_prev.seq!=written+1)h2_prev.value=NULL;
    track_refs(c,written+1);
    /* a picture's first draw goes on at once */
    static unsigned drew;
    unsigned const draw=c->kind==QDRAW||c->kind==QVERTEX,first=draw&&!drew;
    c->waves=draw&&c->has_pixel&&copy_waves(c->state,c->wave);
    if(draw)drew=1;else if(c->kind==QCOPY)drew=0;
    unsigned seq=written+1;
    if(draw&&!first&&(seq&7u)){
        end_bytes=c->end;
        written=seq;
        atomic_store_explicit(&ready1472,seq,memory_order_release);
        return seq;
    }
    pthread_mutex_lock(&gate);
    remember_progress();
    end_bytes=c->end;
    written=seq;
    unsigned wake1472=seq-read_count>=12||c->kind==QCOPY||c->kind==QRESULTS;
    atomic_store_explicit(&ready1472,seq,memory_order_release);
    refresh1472();
    if(wake1472)nudge();
    pthread_mutex_unlock(&gate);
    return seq;
}
int h2_queue_open(struct port_target const *t,struct port_target *rows){
    if(!t||!t->swizzled||!t->bits||!t->physical||t->depth||
       !((t->width==64 && t->height==64 && t->pitch==256)||
         (t->width==H2WIDE_W && t->height==H2WIDE_H && t->pitch==H2WIDE_W*4))||
       port_video_pointer(t->physical)!=t->bits||port_video_physical(t->bits)!=t->physical||
       !queued())return 0;
    *rows=*t;rows->bits=t->width==H2WIDE_W ? h2_wide_rows : (BYTE*)h2_rows;
    publish(reserve(QOPEN,t,0));
    return 1;
}
void h2_queue_close(struct port_target const *t){publish(reserve(QCLOSE,t,0));}
static unsigned long deferred_serial;
/* Memory the graphics thread may have read has new contents from here on. SEARCH: may have them (h2_busy). */
static void tell_changed(const void *p,size_t bytes,unsigned search){
    struct port_target empty={0};
    struct Cmd *c=reserve(QCHANGE,&empty,0);
    c->mask=search;c->dest=(void*)p;c->length=bytes;
    publish(c);
}
/* graphics_target.c copies a swizzled surface back after the queued draw
 * has completed. Only its original packed range can be changed by that
 * write. Keep the guest epoch intact and record a second, scoped version
 * for comparison against the conservative rules. */
static void mark_swizzled(const struct port_target *t,unsigned events){
    if(!t||!t->swizzled||!t->physical||t->width>1024||t->height>1024||!t->width||!t->height)return;
    void *dest=port_video_pointer(t->physical);
    if(!dest || port_video_physical(dest)!=t->physical)return;
    tell_changed(dest,(size_t)t->width*t->height*4,0);
    scoped_draws+=events;
}
/* A valid texture or surface lock has already advanced the guest epoch.
 * Mark only the covered pages in the separate GLES shadow epoch. Keep the
 * original wait and the full fallback for malformed or unknown layouts. */
void h2_changed_resource(const void *bits,size_t bytes){
    if(!bits || !bytes || atomic_load(&background)!=1 || pthread_equal(worker,pthread_self()))return;
    tell_changed(bits,bytes,0);
    ++scoped_draws;
}
extern __typeof__(port_vulkan_queries_settle) __real_port_vulkan_queries_settle;
#include "select.inc"
static void h2_settle_through(unsigned long serial){
    static unsigned total, skipped, ready;
    deliver_tests();
    unsigned through=h2_test_end(serial,delivered,issued);
    if(serial){
        total++;
        if(through!=issued)skipped++;
        if(through==delivered)ready++;
        if((total&1023u)==0)
            fprintf(stderr,"H2ONE waits %u kept-newer %u ready %u\n",total,skipped,ready);
    }
    if(through!=delivered&&atomic_load(&background)==1&&!pthread_equal(worker,pthread_self())){
        struct port_target empty={0};
        struct Cmd *c=reserve(QRESULTS,&empty,0);
        c->slot=through;
        unsigned seq=publish(c);
        if(defer_visibility){
            pthread_mutex_lock(&gate);
            while((int32_t)(through-atomic_load_explicit(&available,memory_order_acquire))>0 && read_count<seq)
                wait_progress();
            pthread_mutex_unlock(&gate);
        }else barrier(seq);
        deliver_tests();
    }
    __real_port_vulkan_queries_settle(serial);
}
void __wrap_port_vulkan_queries_settle(unsigned long serial){h2_settle_through(serial);}
void h2_settle_one(unsigned long serial){h2_settle_through(serial);}
extern __typeof__(port_visibility_software) __real_port_visibility_software;
void __wrap_port_visibility_software(unsigned long pixels,int answer){
    if(deferred_serial&&deferred_serial==port_visibility_serial()&&pixels==0){
        deferred_serial=0;
        return;
    }
    __real_port_visibility_software(pixels,answer);
}
unsigned long __wrap_port_raster(const struct port_target *t,const struct port_triangle *v,unsigned count,DWORD x,DWORD y,DWORD x1,DWORD y1,DWORD mask,struct port_pixel_state *p){
    unsigned query=port_visibility_serial();
    deferred_serial=0;
    if(!queued()){
        pattern_on=h2_copy_pattern(pattern_words);h2_tail.valid=0;
        static DWORD waves[4][4];
        gpu_waves=p&&copy_waves(p,waves)?(const DWORD (*)[4])waves:NULL;
        gpu_fog=D3D__RenderState[D3DRS_FOGCOLOR];gpu_flat=0;has_query=query;
        return submit_draw(t,v,count,x,y,x1,y1,mask,p);
    }
    unsigned total=0;
    while(count){
        if(query&&issued-delivered>=TESTS)__wrap_port_vulkan_queries_settle(0);
        unsigned limit=query?TRI:SLOT_MAX;
        unsigned n=count>limit?limit:count;
        struct Cmd *c=reserve(QDRAW,t,n);
        c->has_pixel=p!=NULL;if(p)c->pixel=*p;
        c->x=x;c->y=y;c->w=x1;c->h=y1;c->mask=mask;c->query=query;
        memcpy(storage+c->begin,v,n*sizeof(*v));
        if(query){
            c->slot=(issued++)%TESTS;
            struct Test *q=tests+c->slot;
            q->serial=deferred_serial=query;q->active=0;q->result=0;
            port_visibility_query_made(query);
        }
        publish(c);
        count-=n;v+=n;
    }
    if(t && !t->swizzled)own_draws++;
    else mark_swizzled(t,2);
    return total;
}
int __wrap_port_raster_clear(const struct port_target *t,DWORD x,DWORD y,DWORD w,DWORD h,DWORD mask,D3DCOLOR color){
    if(!queued())return submit_clear(t,x,y,w,h,mask,color);
    if(!t||!t->bits||!w||!h||x+w>t->width||y+h>t->height)return 0;
    struct Cmd *c=reserve(QCLEAR,t,0);
    c->x=x;c->y=y;c->w=w;c->h=h;c->mask=mask;c->color=color;
    publish(c);own_draws++;
    mark_swizzled(t,1);
    return 1;
}
int __wrap_port_raster_copy(const struct port_target *t,void *out,unsigned long *ticket){
    if(!queued())return submit_copy(t,out,ticket);
    if(!t||!out||!ticket)return 0;
    deliver_tests();
    struct Cmd *c=reserve(QCOPY,t,0);
    c->dest=out;c->slot=issued;
    *ticket=0x80000000ul|publish(c);
    return 1;
}
void __wrap_port_raster_copy_wait(unsigned long ticket){
    if(ticket==~0ul)return;
    if(ticket&0x80000000ul)wait_pixels(ticket&0x7ffffffful);
    else __real_port_raster_copy_wait(ticket);
    deliver_tests();
}
extern __typeof__(port_raster_finish) __real_port_raster_finish;
__attribute__((noinline)) void __wrap_port_raster_finish(void){
    from_wait=(uintptr_t)__builtin_return_address(0);
    drain();from_wait=0;
    __real_port_raster_finish();
}
extern __typeof__(port_raster_wait_memory) __real_port_raster_wait_memory;
extern int real_busy1036(void *) __asm__("dev__D3DResource_IsBusy..at..4");
static _Thread_local unsigned scan1036;
int h2_busy(void *p,int search){
    scan1036=search;
    const int result=real_busy1036(p);
    scan1036=0;
    return result;
}
/* The next two are for device.c (device.h). */
/* (The device's thread goes on meanwhile, and a page may bear the number of a command that is not published yet: a draw with something
 * else in the same page. Nobody would have to wake the graphics thread for that one, so this looks again every millisecond.) */
void h2_memory_wait(void const *p,size_t bytes){
    const uint32_t low=(uintptr_t)p;
    const unsigned seq=access_through(low>>12,(low+(uint32_t)bytes-1)>>12);
    if(!seq||atomic_load(&background)!=1)return;
    pthread_mutex_lock(&gate);
    if(read_count<seq){
        waits++;
        h2_mark(MARK_QUEUE_WAIT,2);
        while(read_count<seq){
            refresh1472();
            nudge();
            ++awaiting;
            wait_told(1000000);
            --awaiting;
        }
        h2_mark(MARK_QUEUE_WAITED,2);
    }
    pthread_mutex_unlock(&gate);
}
void h2_memory_changed(void const *p,size_t bytes){
    if(atomic_load(&background)==1)tell_changed(p,bytes,0);
}
void __wrap_port_raster_wait_memory(void const *p,size_t bytes){
    stranger_via=(uintptr_t)__builtin_return_address(0);
    if(atomic_load(&background)==1&&!pthread_equal(worker,pthread_self())){
        if(omit1040(scan1036,p,bytes,atomic_load_explicit(&allow1040,memory_order_relaxed))){
            atomic_fetch_add_explicit(&skips1040,1,memory_order_relaxed);
            __real_port_raster_wait_memory(p,bytes);
            return;
        }
        pthread_mutex_lock(&gate);memory_waits++;pthread_mutex_unlock(&gate);
        from_wait=(uintptr_t)__builtin_return_address(0);
        uint32_t low=(uintptr_t)p;
        if(!p||!bytes||bytes-1>UINT32_MAX-low)drain();
        else {
            barrier(access_through(low>>12,(low+(uint32_t)bytes-1)>>12));
        }
        from_wait=0;
        tell_changed(p,bytes,scan1036);
    }
    __real_port_raster_wait_memory(p,bytes);
}
