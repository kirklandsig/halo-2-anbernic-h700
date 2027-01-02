#include "linear.h"
#include "palette.h"
#include "blocks.h"
#include "unorm.h"
#define XXH_INLINE_ALL
#include "xxhash.h"
/* Guest textures. Match cached entries against the digest of what they held
 * before reusing them, including all six faces and palette changes. */
/* Scheduled guest compares are for clean, unchanged, scoped resources only.
 * A changed scope, write, palette, address, or observed discrepancy continues
 * to use the existing full comparison. Each slot has a fixed phase. On the
 * first eligible use after its deadline, check even if a draw was skipped. (Every 256 pictures. No such check has ever found
 * a difference, and with 32 they were half of all comparisons.) */
static inline int h2_audit_due(unsigned now,unsigned last,unsigned slot){
    unsigned phase=(slot*13u+(slot>>5)*7u)&255u;
    unsigned delay=1u+((phase-last-1u)&255u);
    return now-last>=delay;
}

struct Digest {uint64_t low,high;};
enum { TEXELS_BYTES, TEXELS_DEPTH, TEXELS_SIGNED };     /* what a texture is made of: bytes, depths as floats, signed bytes */
enum { KIND_PAIR=13, KIND_BLOCKS=29 };                  /* graphics_pixel.c's PORT_TEXEL_PAIR, two bytes of which the 15 kinds after it have signed ones, and what follows these */
/* A place in the game's memory that draws read a texture from, as the last of them found it. */
struct Texture {
    unsigned content;                                   /* the texture made of what it held; 0: none, the place is free */
    unsigned audited;
    DWORD physical,fmt,w,h,layers,levels,arr,texels;
    unsigned use,stride,linear;
    uint32_t verified;
    unsigned long epoch,scoped;
    const void *source,*palette;
    size_t size;
};
/* The textures made, found by what they hold. The game's own texture memory is small: when the player turns round, a hundred
 * textures and more are read from the disc again, to the same places or to others. Here they are still there, which spares
 * decoding them and giving them to the driver (2 to 5 ms each). Places with the same content share one. */
enum { NCONTENT=2048 };
static struct Content {struct Digest is;GLuint id;unsigned use,next,born;size_t bytes;} contents[NCONTENT];        /* [0] stands for none; BORN: a number that no other ever had */
static unsigned content_list[NCONTENT],content_count,content_found,content_made;
static size_t content_limit(void);
_Static_assert(NTEX==896 && sizeof(struct Texture)*256u<=32768u,"texture table budget");
static struct Compared {unsigned times;uint64_t bytes;} compared[4];   /* why a place was read again: another epoch, written to, not known to be the same, its turn */
static struct Texture texs[NTEX];
static size_t tex_bytes;
static struct Texture *hot[2048];
static unsigned long gpu_epoch,gpu_scoped;
static unsigned scoped_diff;                        /* textures that had changed without a word when they were looked at */
enum { SURPRISES=64 };                              /* so many of these, and every texture is compared each time */
static _Thread_local struct MemoryCaller { uintptr_t pc; unsigned count; } calls[64];
static _Thread_local unsigned callers;
extern __typeof__(port_memory_changes) __real_port_memory_changes;
__attribute__((noinline)) void __wrap_port_memory_changes(void){
    __real_port_memory_changes();
    uintptr_t pc=(uintptr_t)__builtin_return_address(0);
    unsigned i=0;
    for(;i<callers;i++)if(calls[i].pc==pc)break;
    if(i<64){
        if(i==callers){++callers;calls[i].pc=pc;}
        ++calls[i].count;
        if((calls[i].count & (calls[i].count-1))==0)
            fprintf(stderr,"H2MEM pc %08lx count %u\n",(unsigned long)pc,calls[i].count);
    }
}
static uint32_t stamp=1, pages[1u<<20];
/* Waits already serialize the consumer and the writing thread. Mark the
 * touched 4 KiB spans before the protected resource can be rewritten.
 * Adjacent unrelated textures can be rechecked, but an overlap never skips
 * the byte comparison. The draw epoch below excludes GPU-only submissions. */
/* Shadow a table that excludes only the busy callback used during texture heap
 * scans. Keep the real table, all fences and full guest comparisons intact. */
static uint32_t hard1036[1u<<20];
static unsigned active1036;
static void changed(const void *ptr,size_t len){
    if(!len||!ptr)return;
    uint32_t lo=(uint32_t)(uintptr_t)ptr;
    uint32_t hi=len-1>UINT32_MAX-lo?UINT32_MAX:lo+len-1;
    if(++stamp==0){
        for(unsigned i=0;i<NTEX;i++)texs[i].verified=0;
        for(unsigned i=0;i<(1u<<20);i++)hard1036[i]=pages[i]=1;
        stamp=1;
    }
    for(unsigned page=lo>>12;page<=(hi>>12);++page){pages[page]=stamp;if(!active1036)hard1036[page]=stamp;}
}
static int dirty(const void *ptr,size_t len,uint32_t last){
    uint32_t lo=(uint32_t)(uintptr_t)ptr;
    if(!len||!ptr)return 0;
    if(!last||len-1>UINT32_MAX-lo)return 1;
    for(unsigned page=lo>>12;page<=((lo+len-1)>>12);++page)
        if(pages[page]>last)return 1;
    return 0;
}
static int hard_dirty1036(const void *ptr,size_t len,uint32_t last){
    uint32_t lo=(uint32_t)(uintptr_t)ptr;
    if(!len||!ptr)return 0;
    if(!last||len-1>UINT32_MAX-lo)return 1;
    for(unsigned page=lo>>12;page<=((lo+len-1)>>12);++page)
        if(hard1036[page]>last)return 1;
    return 0;
}
static void validated(struct Texture *t,struct port_sampler *s){
    t->epoch=gpu_epoch;t->verified=stamp;t->source=s->bits;t->palette=s->palette;
    t->scoped=gpu_scoped;
}
/* how the bytes are read: the format, and of pairs of bytes which are signed */
static DWORD format_of(const struct port_sampler *s){return s->format|(DWORD)s->kind<<8;}
static int matches(const struct Texture *t,const struct port_sampler *s,unsigned layers,int array,unsigned levels,unsigned texels,size_t size){
    return t && t->content && t->physical==s->physical && t->fmt==format_of(s) && t->w==s->width && t->h==s->height && t->palette==s->palette &&
        t->layers==layers && t->arr==array && t->levels==levels && t->texels==texels && t->size==size && t->stride==s->pitch && t->linear==s->linear;
}
#include <arm_neon.h>
/* 128 bits that stand for a texture: its bytes, its palette and the way both are read. (A copy of every texture was compared
 * before that: twice as much to read, and a fifth of the memory.) */
static struct Digest digest(const struct port_sampler *s,unsigned layers,unsigned levels,int array,unsigned texels,size_t size,size_t palette){
    unsigned how[17+7*PORT_SAMPLER_LEVELS],n=0;
    how[n++]=format_of(s);how[n++]=s->width;how[n++]=s->height;how[n++]=layers;how[n++]=levels;how[n++]=array;how[n++]=texels;
    how[n++]=size;how[n++]=palette;how[n++]=s->swizzled;how[n++]=s->linear;how[n++]=s->pitch;how[n++]=s->bytes;
    how[n++]=s->cube;how[n++]=s->cube?s->face_bytes:0;how[n++]=s->volume;how[n++]=s->volume?s->slice:0;
    for(unsigned i=1;i<levels;i++){
        const struct port_sampler_level *l=s->mips+i;
        how[n++]=l->offset;how[n++]=l->width;how[n++]=l->height;how[n++]=l->pitch;how[n++]=l->size;how[n++]=l->depth;how[n++]=l->slice;
    }
    XXH128_hash_t h=XXH3_128bits_withSeed(s->bits,size,XXH3_64bits(how,n*sizeof *how));
    if(palette){
        const XXH128_hash_t p=XXH3_128bits_withSeed(s->palette,palette,h.low64);
        h.low64=p.low64;h.high64^=p.high64;
    }
    return (struct Digest){h.low64,h.high64};
}
/* A read-only probe cannot change an entry. Also recheck the ordinary
 * same-epoch hits on their usual phased deadline while omitting probes.
 * Once a scoped comparison differs, require full checks for the rest
 * of this diagnostic to cover all slots that were previously visited. */
static atomic_uint allow1040,skips1040;
static unsigned audits1040,diff1040;
static int due1040(int due,int eligible,int failed){
    return failed||(eligible&&due);
}
static inline int omit1040(int scan,const void *p,size_t n,int allowed){
    return scan&&allowed&&p&&n&&n-1<=UINT32_MAX-(uint32_t)(uintptr_t)p;
}
static void report1040(unsigned n){
    unsigned enable=n>1000&&scoped_diff<SURPRISES;
    atomic_store_explicit(&allow1040,enable,memory_order_relaxed);
    if(!(n&127)||diff1040)fprintf(stderr,"H2STILL1040 %u %u %u %u %u %u\n",
        n,enable,atomic_load_explicit(&skips1040,memory_order_relaxed),audits1040,diff1040,scoped_diff);
    if(!(n&127)){
        fprintf(stderr,"H2TEXTURES %u made, %u found again, %u there, %zu of %zu MB; compared",content_made,content_found,content_count,tex_bytes>>20,content_limit()>>20);
        for(unsigned i=0;i<4;i++)fprintf(stderr," %u/%llu KB",compared[i].times,(unsigned long long)compared[i].bytes>>10);
        fprintf(stderr,"\n");
        content_made=content_found=0;memset(compared,0,sizeof compared);      /* (the next 128 pictures) */
    }
}
/* Whether the place T, which matches S, still holds what its texture was made of. NOW: what it holds, where it does not. */
static int unchanged(struct Texture *t,struct port_sampler *s,size_t size,size_t palette,struct Digest *now){
    int audit1040=0,clean=0,candidate=0,match1036=0;
    const int due=h2_audit_due(frame,t->audited,(unsigned)(t-texs)),sure=scoped_diff<SURPRISES&&frame>1000&&!due;
    if(gpu_epoch && t->source==s->bits){
        if(t->epoch!=gpu_epoch){
            clean=!dirty(s->bits,size,t->verified)&&!dirty(s->palette,palette,t->verified);
            if(clean && gpu_scoped && t->scoped==gpu_scoped){
                static int early=-1;
                if(early<0)early=getenv("H2_SCOPED")!=NULL;
                if(early && sure)return 1;
                candidate=1;
            }
        }else if(t->verified==stamp||(!dirty(s->bits,size,t->verified)&&!dirty(s->palette,palette,t->verified))){
            if(!due1040(due,atomic_load_explicit(&allow1040,memory_order_relaxed),scoped_diff>=SURPRISES))return 1;
            ++audits1040;audit1040=1;
        }
        if(!clean && !hard_dirty1036(s->bits,size,t->verified) && !hard_dirty1036(s->palette,palette,t->verified)){
            if(gpu_scoped && gpu_scoped==t->scoped && sure)return 1;
            match1036=1;
        }
    }
    t->audited=frame;
    struct Compared *why=compared+(audit1040||candidate?3:clean?0:match1036?2:1);
    why->times++;why->bytes+=size;
    *now=digest(s,t->layers,t->levels,t->arr,t->texels,size,palette);
    const struct Digest *const was=&contents[t->content].is;
    if(now->low==was->low&&now->high==was->high)return 1;
    if(audit1040){++diff1040;atomic_store_explicit(&allow1040,0,memory_order_relaxed);}
    scoped_diff+=audit1040+candidate+match1036;
    return 0;
}
static unsigned char *pixels;
static float *decoded;
static size_t capacity;
static int reserve_pixels(size_t n){
    if(n<=capacity)return 1;
    if(n>2048*2048)return 0;
    void *more=realloc(decoded,n*4*sizeof(float));
    if(!more)return 0;
    decoded=more;
    more=realloc(pixels,n*4);
    if(!more)return 0;
    pixels=more;capacity=n;
    return 1;
}
static unsigned char byte_of(float n){
    return (n<=0.f)?0:(n>=1.f)?255:(unsigned char)(n*255.f+.5f);
}
static unsigned content_find(struct Digest d){
    unsigned i=content_list[d.low%NCONTENT];
    while(i&&(contents[i].is.low!=d.low||contents[i].is.high!=d.high))i=contents[i].next;
    return i;
}
static void content_drop(unsigned i){
    flush();                                            /* the draws that wait may read it */
    glDeleteTextures(1,&contents[i].id);
    unsigned *at=content_list+contents[i].is.low%NCONTENT;
    while(*at!=i)at=&contents[*at].next;
    *at=contents[i].next;
    tex_bytes-=contents[i].bytes;content_count--;
    contents[i]=(struct Content){0};
    for(unsigned k=0;k<NTEX;k++)if(texs[k].content==i)texs[k]=(struct Texture){0};
}
/* How much all textures may take: 128 MB, and more while the system has memory to spare (H2_TEXTURE_MB=<MB>: that much). */
static size_t content_limit(void){
    enum { LEAST=128, MOST=224, SPARE=170 };            /* MB */
    static size_t limit;
    static unsigned asked;
    static int fixed=-1;
    if(fixed<0){fixed=h2_number("H2_TEXTURE_MB",0);if(fixed<0||fixed>1024)fixed=0;limit=(size_t)fixed<<20;}
    if(fixed||(limit&&frame-asked<60))return limit;
    asked=frame;
    char text[256];
    const int fd=open("/proc/meminfo",O_RDONLY|O_CLOEXEC);
    const ssize_t got=fd<0?-1:read(fd,text,sizeof text-1);
    if(fd>=0)close(fd);
    text[got>0?got:0]=0;
    const char *at=strstr(text,"MemAvailable:");
    long most=(long)(tex_bytes>>20)+(at?atol(at+13)>>10:0)-SPARE;
    if(most>MOST)most=MOST;
    if(most<LEAST)most=LEAST;
    limit=(size_t)most<<20;
    return limit;
}
/* Room for a texture of BYTES bytes: those not used for longest go, but none that the draw being put together has. As many as
 * the new one needs; each takes 0.1 ms, so of the hundred that may be too many when the limit falls only some at a time. */
static void content_room(size_t bytes){
    enum { RECENT=16, AT_ONCE=6 };                      /* lookups (a draw has four); textures */
    const size_t limit=content_limit();
    size_t freed=0;
    for(unsigned gone=0;content_count&&(tex_bytes+bytes>limit||content_count>=NCONTENT-1)&&(freed<bytes||gone<AT_ONCE);gone++){
        unsigned oldest=0;
        for(unsigned i=1;i<NCONTENT;i++)if(contents[i].id&&(!oldest||serial-contents[i].use>serial-contents[oldest].use))oldest=i;
        if(serial-contents[oldest].use<RECENT)return;
        freed+=contents[oldest].bytes;
        content_drop(oldest);
    }
}
/* A place in the table for one; there is room. */
static unsigned content_add(struct Digest d,GLuint id,size_t bytes){
    unsigned i=1;
    while(contents[i].id)i++;
    static unsigned births;
    unsigned *list=content_list+d.low%NCONTENT;
    contents[i]=(struct Content){.is=d,.id=id,.use=serial,.next=*list,.born=++births,.bytes=bytes};
    *list=i;
    tex_bytes+=bytes;content_count++;content_made++;
    return i;
}

/* The texture that S describes, made from the game's memory; 0: it cannot be */
static GLuint make_texture(const struct port_sampler *s,int array,unsigned layers,unsigned levels,unsigned texels,size_t size,size_t palette){
    if(!reserve_pixels((size_t)s->width*s->height))return 0;
    GLuint id;
    GLenum type=texture_target[array];
    static const struct {GLenum inside,type;} made_of[3]={{GL_RGBA8,GL_UNSIGNED_BYTE},{GL_RGBA32F,GL_FLOAT},{GL_RGBA8_SNORM,GL_BYTE}};
    const GLenum format=made_of[texels].inside;
    const int raw=texels!=TEXELS_BYTES;
    glGenTextures(1,&id);glActiveTexture(GL_TEXTURE4);
    glBindTexture(type,id);tex_defaults(type,levels);
    if(array==1){
        glTexStorage3D(type,levels,format,s->width,s->height,layers);
        fprintf(stderr,"H2VOLUME frame %u: %u x %u x %u, %u levels, format %02x\n",frame,s->width,s->height,layers,levels,s->format);
    }
    else glTexStorage2D(type,levels,format,s->width,s->height);
    struct port_sampler sample=*s;
    if(texels==TEXELS_DEPTH)sample.shadow_function=PORT_SHADOW_RAW;
    for(unsigned level=0;level<levels;level++){
        unsigned w=level?sample.mips[level].width:sample.width;
        unsigned h=level?sample.mips[level].height:sample.height;
        unsigned n=level&&sample.volume?sample.mips[level].depth:layers;
        if(!w||!h||w>s->width||h>s->height||n>layers){glDeleteTextures(1,&id);return 0;}
        for(unsigned side=0;side<(array==2?6:n);side++){
            const unsigned f=side<n?side:0;             /* (a plain texture where a cube is meant: all sides are alike) */
            unsigned mode=sample.format==0x0c ? 1 : sample.format==0x0e ? 3 : sample.format==0x0f ? 5 : 0;
        int direct=0;
        static unsigned decoded_levels, verified_levels, wrong;
        static unsigned long long direct_pixels, inspected_pixels;
        if(mode && !raw && !sample.volume && !wrong){
            size_t offset=level?sample.mips[level].offset:0;
            size_t pitch=level?sample.mips[level].pitch:sample.pitch;
            size_t length=level?sample.mips[level].size:sample.size;
            uint64_t begin=(uint64_t)offset+(uint64_t)f*sample.face_bytes;
            if(begin<=size && length<=size-begin)
                direct=h700_decode_blocks(mode,sample.bits+begin,length,pitch,w,h,pixels,(size_t)4*w*h);
        }
        if(direct){
            ++decoded_levels;
            direct_pixels+=(size_t)w*h;
            if(decoded_levels<=12 || decoded_levels%1021==0){
                port_sampler_decode(&sample,level,f,decoded);
                ++verified_levels;
                inspected_pixels+=(size_t)w*h;
                for(size_t p=0;p<4u*w*h;++p)if(pixels[p]!=byte_of(decoded[p])){
                    ++wrong;
                    fprintf(stderr,"H2BLOCK mismatch frame %u at %zu\n",frame,p);
                    direct=0;
                    break;
                }
            }
            if(decoded_levels==1 || decoded_levels%64==0)
                fprintf(stderr,"H2BLOCK frame %u levels %u pixels %llu verified %u pixels %llu wrong %u\n",frame,decoded_levels,direct_pixels,verified_levels,inspected_pixels,wrong);
        }
                    if(sample.format==0x0b && !direct && !raw && !sample.volume && sample.bytes==1){
                static unsigned levels712,checks712,bad712;
                static unsigned long long pixels712,checked712;
                size_t offset=level?sample.mips[level].offset:0;
                size_t pitch=level?sample.mips[level].pitch:sample.pitch;
                size_t length=level?sample.mips[level].size:sample.size;
                unsigned depth=level?sample.mips[level].depth:sample.depth;
                uint64_t begin=(uint64_t)offset+(uint64_t)f*sample.face_bytes;
                if(!bad712 && depth<=1 && begin<=size && length<=size-begin)
                    direct=palette712(sample.bits+begin,length,pitch,sample.palette,palette,sample.swizzled,
                                      w,h,pixels,(size_t)4*w*h);
                if(direct){
                    ++levels712;
                    pixels712+=(size_t)w*h;
                    if(levels712<=8 || levels712%1021==0){
                        port_sampler_decode(&sample,level,f,decoded);
                        ++checks712;
                        checked712+=(size_t)w*h;
                        for(size_t p=0;p<4u*w*h;p++)if(pixels[p]!=byte_of(decoded[p])){
                            ++bad712;
                            direct=0;
                            fprintf(stderr,"H2PALETTE mismatch %u %zu\n",frame,p);
                            break;
                        }
                    }
                    if(levels712==1||!(levels712&63u))
                        fprintf(stderr,"H2P712 %u %u %llu %u %llu %u\n",frame,levels712,pixels712,checks712,checked712,bad712);
                }
            }
            if(!direct && sample.format==0x1d && !sample.swizzled && !sample.volume && !raw && sample.bytes==2){
                static unsigned levels716,wrong716;
                static unsigned long long pixels716;
                const size_t offset=level?sample.mips[level].offset:0;
                const size_t pitch=level?sample.mips[level].pitch:sample.pitch;
                const size_t length=level?sample.mips[level].size:sample.size;
                uint64_t begin=(uint64_t)offset+(uint64_t)f*sample.face_bytes;
                if(!wrong716 && begin<=size && length<=size-begin)
                    direct=linear716(sample.bits+begin,length,pitch,w,h,pixels,(size_t)4*w*h);
                if(direct){
                    ++levels716;
                    pixels716+=(size_t)w*h;
                    if(levels716==1 || !(levels716%509)){
                        port_sampler_decode(&sample,level,f,decoded);
                        for(size_t p=0;p<4u*w*h;p++)if(pixels[p]!=byte_of(decoded[p])){
                            wrong716=1;direct=0;
                            fprintf(stderr,"H2LINEAR mismatch %u %zu\n",frame,p);
                            break;
                        }
                    }
                    if(levels716==1||!(levels716&255u))fprintf(stderr,"H2L716 %u %u %llu %u\n",frame,levels716,pixels716,wrong716);
                }
            }
if(!direct)port_sampler_decode(&sample,level,f,decoded);
            if(texels==TEXELS_DEPTH)for(size_t p=0;p<4*w*h;p++)decoded[p]*=1.f/16777215.f;
            if(texels==TEXELS_SIGNED)for(size_t p=0;p<4*w*h;p++)((signed char*)pixels)[p]=(signed char)lrintf(127*fmaxf(-1,fminf(decoded[p],1)));
            if(!raw && !direct)h700_rgba8(pixels,decoded,4u*w*h);
            const void *data=texels==TEXELS_DEPTH?(void*)decoded:(void*)pixels;
            if(array==1)glTexSubImage3D(type,level,0,0,f,w,h,1,GL_RGBA,made_of[texels].type,data);
            else glTexSubImage2D(array==2?GL_TEXTURE_CUBE_MAP_POSITIVE_X+side:type,level,0,0,w,h,GL_RGBA,made_of[texels].type,data);
        }
    }
    if(!checked("upload")){glDeleteTextures(1,&id);return 0;}
    return id;
}

static unsigned got_content;                            /* the content that get_tex gave last */
/* ARRAY: its texture_kind; PAIR: it is one of the material's wave_pairs */
static GLuint get_tex(struct port_sampler *s,int array,unsigned pair,int *bytes){
    if(!s->on||!s->bits||!s->width||!s->height)return 0;
    unsigned layers=s->volume?s->depth:s->cube?6:1;
    unsigned levels=s->mip_reads?s->mip_levels:1;
    if(!layers||layers>256||!levels||levels>PORT_SAMPLER_LEVELS||(!array&&layers>1)||(array==2&&(s->width!=s->height||s->volume)))return 0;
    const unsigned texels=s->format==PORT_SHADOW_FORMAT?TEXELS_DEPTH:pair&&s->kind>KIND_PAIR&&s->kind<KIND_BLOCKS?TEXELS_SIGNED:TEXELS_BYTES;
    size_t size=s->size;
    if(levels>1)size=s->mips[levels-1].offset+s->mips[levels-1].size;
    if(s->cube)size+=s->face_bytes*5;
    if(size==0||size>32u*1024*1024||s->physical>PORT_VIDEO_PHYSICAL_END||size>PORT_VIDEO_PHYSICAL_END-s->physical)return 0;
    size_t palette=s->palette?1024:0;
    unsigned index=(((s->physical>>5)^((uint32_t)(uintptr_t)s->palette>>4)^s->format^(array<<8)^(texels<<10)^levels)*2654435761u)>>21;
    struct Texture *z=hot[index], *t=texs;
    if(!matches(z,s,layers,array,levels,texels,size+palette)){
        z=NULL;
        for(unsigned i=0;i<NTEX;++i){
            struct Texture *it=texs+i;
            if(!it->content || it->use<t->use)t=it;
            if(matches(it,s,layers,array,levels,texels,size+palette)){z=it;break;}
        }
        hot[index]=z;
    }
    struct Digest now;
    *bytes=texels!=TEXELS_DEPTH;
    if(z&&unchanged(z,s,size,palette,&now)){
        validated(z,s);
        contents[z->content].use=z->use=++serial;
        got_content=z->content;
        return contents[z->content].id;
    }
    if(z)t=z;else now=digest(s,layers,levels,array,texels,size,palette);
    *t=(struct Texture){.physical=s->physical,.fmt=format_of(s),.w=s->width,.h=s->height,.layers=layers,.levels=levels,.arr=array,.texels=texels,
        .stride=s->pitch,.linear=s->linear,.size=size+palette,.audited=frame,.use=++serial};
    validated(t,s);
    hot[index]=t;
    unsigned c=content_find(now);
    if(c)++content_found;
    else{
        const size_t bytes=(size_t)s->width*s->height*(array==2?6:layers)*(texels==TEXELS_DEPTH?16:4)*(levels>1?4:3)/3;
        content_room(bytes);
        const GLuint id=make_texture(s,array,layers,levels,texels,size,palette);
        if(!id)return 0;
        c=content_add(now,id,bytes);
        nupload++;
    }
    contents[c].use=serial;
    t->content=got_content=c;
    return contents[c].id;
}
static GLuint feedback;
static unsigned fw,fh;
static GLuint snapshot(struct Image *src){
    flush();
    if(!attach(read_fbo,src->id,0))return 0;
    glActiveTexture(GL_TEXTURE4);
    if(!feedback)glGenTextures(1,&feedback);
    glBindTexture(GL_TEXTURE_2D,feedback);
    if(fw!=extent(src->target.width)||fh!=extent(src->target.height)){
        fw=extent(src->target.width);fh=extent(src->target.height);
        tex_defaults(GL_TEXTURE_2D,1);glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,fw,fh,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
    }
    glCopyTexSubImage2D(GL_TEXTURE_2D,0,0,0,0,0,fw,fh);
    return checked("feedback")?feedback:0;
}
