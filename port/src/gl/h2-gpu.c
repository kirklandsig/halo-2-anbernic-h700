/* The port's graphics with OpenGL ES 3.1, for the H700's Mali GPU. Device coordinates
 * are top down. Our offscreen image has game row zero at GL row zero, so the
 * port's texture coordinates, scissor, depth planes and readback all agree. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <math.h>
#include <time.h>
#include <stdatomic.h>
#include <dlfcn.h>
#include <EGL/egl.h>
#include "pace.h"
#include <GLES3/gl31.h>
#include "graphics.h"
#include "device.h"
#include "gpu-load.h"
#include "vertex-splits.h"
#include "h2-gpu-driver.inc"
static int h2_fixed_live;
int h2_cross(const uint32_t *,size_t,int,char **,int);
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
extern __typeof__(port_shader_fragment) h2_native_fragment;
static int ready,locations;
static pthread_t render_thread;
static unsigned frame,serial,native_calls,native_vertices;
static GLenum native_primitive;
static unsigned native_face;
static const uint16_t *native_indices;
static unsigned native_elements;
static int h2_copy_pattern(DWORD rows[32])
{
	DWORD const *pattern = port_graphics.stipple;
	DWORD all = ~(DWORD)0;
	int k;
	if (!pattern || !D3D__RenderState[D3DRS_STIPPLEENABLE])
		return 0;
	for (k = 0; k < 32; k++)
		all &= pattern[k];
	if (all == ~(DWORD)0)
		return 0;
	for (k = 0; k < 32; k++)
	{
		DWORD word = pattern[k];
		word = (word >> 1 & 0x55555555u) | (word & 0x55555555u) << 1;
		word = (word >> 2 & 0x33333333u) | (word & 0x33333333u) << 2;
		word = (word >> 4 & 0x0f0f0f0fu) | (word & 0x0f0f0f0fu) << 4;
		rows[k] = __builtin_bswap32(word);
	}
	return 1;
}
static DWORD gpu_fog,pattern_words[32];
static const DWORD (*gpu_waves)[4];                      /* the numbers of the water's stages (copy_waves); NULL: it is no water */
static unsigned gpu_flat;                               /* the textures whose place needs no division by w (h2-quick.inc) */
static uint64_t gpu_alike;                              /* h2_alike of the draw being put together, 0: not known */
static unsigned pattern_on;
static unsigned has_query;
static unsigned half_size;
static EGLDisplay screen_display;
static EGLSurface screen_surface;
static _Atomic(const void*) screen_copy;
int h2_displayed(const void *p){
    return p && atomic_compare_exchange_strong(&screen_copy,&p,NULL);
}
static void swap_rb(uint32_t *,size_t);
#include "h2-scale.inc"
static void clip_window(unsigned x,unsigned y,unsigned w,unsigned h){
    glScissor(extent(x),extent(y),extent(x+w)-extent(x),extent(y+h)-extent(y));
}
static GLuint ubo,fbo,read_fbo;
static unsigned failures,nsoftware,nupload,nsubmit,nclear,nread,ndraw,ntriangle;
static double tcross,tshader;
static int checked(const char *name){return drv_checked(name,frame);}
static void tex_defaults(GLenum type,int levels){
    glTexParameteri(type,GL_TEXTURE_MAX_LEVEL,levels-1);
    glTexParameteri(type,GL_TEXTURE_MIN_FILTER,GL_NEAREST_MIPMAP_NEAREST);
    glTexParameteri(type,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    glTexParameteri(type,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(type,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
}
enum { TRI=12288, DRAWS=768, HEIGHT=(TRI*40+255)/256, NIMAGES=64, NTEX=896, NMAT=2048 };
#include "h2-gpu-vbo.inc"
#include "h2-gpu-persistent.inc"
/* EGL handles are used only on the driver's thread. */
static EGLDisplay owner_display=EGL_NO_DISPLAY;
static EGLContext owner_context=EGL_NO_CONTEXT;
static EGLSurface owner_surface=EGL_NO_SURFACE;
static void release_device(uint32_t a,uint32_t b){
    (void)a;(void)b;
    if(owner_context==EGL_NO_CONTEXT)return;
    glFinish();
    h2_pace_settle();
    unsigned error=glGetError();
    int ok=eglMakeCurrent(owner_display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
    ok&=eglDestroySurface(owner_display,owner_surface);
    ok&=eglDestroyContext(owner_display,owner_context);
    ok&=eglTerminate(owner_display);
    ok&=eglReleaseThread();
    h2_pace_screens(0);
    owner_context=EGL_NO_CONTEXT;
    drv_closed=1;
    fprintf(stderr,"H2PLAYER graphics shutdown egl=%d gl=%u\n",ok,error);
}
static void open_device(uint32_t a,uint32_t b){
    (void)a;(void)b;
    EGLint n=0,major=0,minor=0;
    EGLint attrs[]={EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT,EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_NONE};
    EGLint size[]={EGL_WIDTH,32,EGL_HEIGHT,32,EGL_NONE},ver[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};
    EGLConfig cfg;
    if(getenv("H2_NATIVE_DISPLAY")){const char *n=getenv("H2_SCREENS");h2_pace_screens(n&&*n?atoi(n):3);}
    EGLDisplay d=eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if(d==EGL_NO_DISPLAY||!eglInitialize(d,&major,&minor)||!eglBindAPI(EGL_OPENGL_ES_API)||!eglChooseConfig(d,attrs,&cfg,1,&n)||!n)goto fail;
    EGLSurface surface=EGL_NO_SURFACE;
    if(getenv("H2_NATIVE_DISPLAY") && getenv("HALO2_CUBEXX_VIDEO") &&
       !getenv("HALO2_PORT_FRAME_FILE") && !getenv("H2_PIXEL_QUEUE")){
        EGLConfig screen_cfg;
        attrs[3]=EGL_WINDOW_BIT;
        if(eglChooseConfig(d,attrs,&screen_cfg,1,&n)&&n){
            surface=eglCreateWindowSurface(d,screen_cfg,(EGLNativeWindowType)(uintptr_t)&h2_panel,NULL);
            if(surface!=EGL_NO_SURFACE){
                EGLint sw=0,sh=0;
                eglQuerySurface(d,surface,EGL_WIDTH,&sw);
                eglQuerySurface(d,surface,EGL_HEIGHT,&sh);
                if(sw==h2_panel.width&&sh==h2_panel.height){
                    cfg=screen_cfg;
                    screen_surface=surface;
                    screen_display=d;
                    fprintf(stderr,"H2DISPLAY EGL %dx%d\n",sw,sh);
                }else{
                    eglDestroySurface(d,surface);
                    surface=EGL_NO_SURFACE;
                }
            }
        }
        if(surface==EGL_NO_SURFACE)fprintf(stderr,"H2DISPLAY falling back to copy EGL %x\n",eglGetError());
    }
    if(surface==EGL_NO_SURFACE)surface=eglCreatePbufferSurface(d,cfg,size);
    EGLContext context=eglCreateContext(d,cfg,EGL_NO_CONTEXT,ver);
    if(surface==EGL_NO_SURFACE||context==EGL_NO_CONTEXT||!eglMakeCurrent(d,surface,surface,context))goto fail;
    h2_fixed_live=0;
    owner_display=d;owner_surface=surface;owner_context=context;
    GLint stride=0;
    glGetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT,&stride);
    glGetIntegerv(GL_MAX_VARYING_VECTORS,&locations);
    fprintf(stderr,"H2GL %s %s align %d varyings %d\n",glGetString(GL_RENDERER),glGetString(GL_VERSION),stride,locations);
    extern void h2_keep_code(void);
    h2_keep_code();                                 /* (the driver is loaded now) */
    if(stride<1||1024%stride||locations<8)return;
    glGenFramebuffers(1,&fbo);glGenFramebuffers(1,&read_fbo);
    format_vertices();
    glGenBuffers(1,&ubo);glBindBuffer(GL_UNIFORM_BUFFER,ubo);
    glDisable(GL_DITHER);
    half_size=getenv("H2_THREE_QUARTERS")?2:getenv("H2_HALF_SIZE")!=NULL;
    int radius=extent(PORT_HOST_VIEWPORT_HALF);
    glViewport(-radius,-radius,2*radius,2*radius);
    fprintf(stderr,"H2GL internal viewport dimensions %u x %u\n",extent(640),extent(480));
    glEnable(GL_SCISSOR_TEST);
    if(checked("init"))ready=1;
    return;
fail:
    fprintf(stderr,"H2GL EGL initialization failed %x\n",eglGetError());
}
static int gpu_init(void){
    if(ready)return ready>0 && pthread_equal(render_thread,pthread_self());
    ready=-1;
    if(!getenv("H2_GPU")||!load_gpu())return 0;
    /* The colour arithmetic after the texture lookups in 16-bit floats, where no
       alpha test follows (the console's combiners had nine bits): the busiest
       pictures of the tank ride take 87% of the GPU instead of 99. The shader
       generator looks for the variable; 0 leaves everything in 32 bits. */
    const char *colour=getenv("H2_COLOR_MATH");
    if(!colour)setenv("H2_COLOR_MATH","1",1);
    else if(!strcmp(colour,"0"))unsetenv("H2_COLOR_MATH");
    drv_start();
    drv_run(open_device,0,0);
    render_thread=pthread_self();
    return ready>0;
}
struct Material {struct port_shader_key key; GLuint program; unsigned arrays,inputs,pairs;};       /* arrays: a bit for each texture in layers, and from bit 4 on for each cube; pairs: wave_pairs */
enum { TAKES_LIGHT=256 };                               /* of a program's inputs, beside a bit for each texture: texture 3 can be the large one of h2-gpu-light.inc */
static unsigned texture_kind(unsigned arrays,unsigned unit){return arrays>>unit&1?1:arrays>>(4+unit)&1?2:0;}
static const GLenum texture_target[3]={GL_TEXTURE_2D,GL_TEXTURE_2D_ARRAY,GL_TEXTURE_CUBE_MAP};
static struct Material materials[NMAT];
static int nmat;
#include "h2-programs.inc"
#include "h2-quick.inc"
/* PROG: 0, or the name it is to have (one the store has already, if with another program that the driver refused). */
static GLuint link_glsl(const char *const *src,GLuint prog,unsigned *arrays,unsigned *inputs,uint64_t *hash){
    char buf[1024];GLint ok;
    const uint64_t text=*hash=text_hash(src[1],text_hash(src[0],0));
    const int keep=!prog;
    if(keep){
        if((prog=program_take(text)))goto linked;
        prog=glCreateProgram();
    }
    for(int j=0;j<2;j++){
        GLuint sh=glCreateShader(j?GL_FRAGMENT_SHADER:GL_VERTEX_SHADER);
        glShaderSource(sh,1,&src[j],NULL);glCompileShader(sh);
        glGetShaderiv(sh,GL_COMPILE_STATUS,&ok);
        if(!ok){
            glGetShaderInfoLog(sh,sizeof buf,NULL,buf);fprintf(stderr,"H2GL compile stage %d %s\n",j,buf);
            glDeleteShader(sh);glDeleteProgram(prog);return 0;
        }
        glAttachShader(prog,sh);glDeleteShader(sh);
    }
    glProgramParameteri(prog,GL_PROGRAM_BINARY_RETRIEVABLE_HINT,GL_TRUE);
    glLinkProgram(prog);glGetProgramiv(prog,GL_LINK_STATUS,&ok);
    if(!ok){glGetProgramInfoLog(prog,sizeof buf,NULL,buf);fprintf(stderr,"H2GL link %s\n",buf);glDeleteProgram(prog);return 0;}
    if(keep)program_keep(text,prog);
linked:
    *arrays=*inputs=0;
    for(int i=0;i<4;i++){
        snprintf(buf,sizeof buf,"binding = %d) uniform highp sampler",i);
        const char *here=strstr(src[1],buf);
        if(!here)continue;
        *inputs|=1u<<i;
        here+=strlen(buf);
        if(!strncmp(here,"2DA",3))*arrays|=1u<<i;
        if(!strncmp(here,"Cube",4))*arrays|=16u<<i;
    }
    if(strstr(src[0],"h2Rect"))*inputs|=TAKES_LIGHT;
    return prog;
}
#include "h2-state-equal.inc"
#include "h2-gpu-material.inc"
#include <stdatomic.h>
struct Route103 {
    unsigned planPlusOne,base,alt;
    unsigned ordinal110;
    float packed[32];
    int (*choose)(struct Route103*,unsigned);
    const void *pixel;
    unsigned light;                                     /* as the program ALT has it, TAKES_LIGHT */
};
extern _Thread_local struct Route103 *ask103;
/* Compiled only during the normal material warmup. Components 216..247
 * are reserved for the stipple pattern. Only a non-stipple shader may
 * reuse the same space for the compact vertex constants. */
struct Plan103 {
#define H2_INVERSE121 "\nhighp float step117(highp float x){\n    highp uint b=floatBitsToUint(x);\n    highp uint e=(b>>23)&255u,i=(b>>15)&255u;\n    highp uint sign117=b&0x80000000u;\n    if(e==0u)return uintBitsToFloat(sign117|0x7f800000u);\n    if(e>=253u)return isnan(x)?x:uintBitsToFloat(sign117);\n    highp uint m=uint(262144.0/float(513u+(i<<1))+0.5)-256u;\n    precise highp float seed=uintBitsToFloat(sign117|((253u-e)<<23)|(m<<15));\n    precise highp float sub=2.0-x*seed;\n    precise highp float answer=sub*seed;\n    return answer;\n}\n\nhighp float root117(highp float x){\n    highp uint b=floatBitsToUint(x);\n    highp uint e=(b>>23)&255u,i=(b>>16)&255u;\n    if(e==0u||e==255u)return uintBitsToFloat(0x7fc00000u);\n    highp uint m=uint(512.0*inversesqrt(float(257u+((i&127u)<<1))*(i>=128u?1.0/256.0:1.0/128.0))+0.5)-256u;\n    precise highp float y=uintBitsToFloat(((190u-((e+1u)>>1))<<23)|(m<<15));\n    precise highp float q=(3.0-(x*y)*y)*0.5;\n    precise highp float z=q*y;\n    precise highp float t=(3.0-(x*z)*z)*0.5;\n    precise highp float a=t*z;\n    return step117(x*a);\n}\n"

    unsigned plan,material;                             /* .plan: its place in vertex_splits; .material: in h2_styles */
    struct port_shader_key key;
    GLuint base,alt;
    unsigned light;
};
static struct Plan103 table103[]={
    {.plan=0,.material=60},{.plan=1,.material=20},{.plan=2,.material=20},{.plan=3,.material=11},{.plan=4,.material=50},
    {.plan=3,.material=12},{.plan=0,.material=10},{.plan=0,.material=1},{.plan=5,.material=17},{.plan=6,.material=14},
    {.plan=7,.material=52},{.plan=8,.material=10},{.plan=6,.material=15},{.plan=9,.material=5},{.plan=10,.material=12},
    {.plan=0,.material=61},{.plan=11,.material=97},{.plan=11,.material=98},{.plan=12,.material=99},{.plan=13,.material=100},
    {.plan=14,.material=97},{.plan=15,.material=99},{.plan=16,.material=101},{.plan=15,.material=100},{.plan=11,.material=102},
    {.plan=0,.material=103},{.plan=17,.material=104},{.plan=6,.material=105},{.plan=18,.material=104},{.plan=19,.material=99},
    {.plan=9,.material=106},{.plan=13,.material=107},{.plan=12,.material=100},{.plan=13,.material=99},{.plan=15,.material=107},
    {.plan=17,.material=108},{.plan=20,.material=101},{.plan=14,.material=98},{.plan=19,.material=100},{.plan=21,.material=109},
};
#define COUNT103 (sizeof(table103)/sizeof(table103[0]))
static _Atomic unsigned long long ready_of103[SPLITS];  /* the entries of each program in table103 that are ready, a bit each */
_Static_assert(COUNT103<=64,"a bit for each entry");
static char *rewrite103(const char *src,const char *key,const char *value){
    const char *p=strstr(src,key);
    if(!p||strstr(p+strlen(key),key))return NULL;
    char *out=malloc(strlen(src)+strlen(value)+1);
    if(!out)return NULL;
    memcpy(out,src,p-src);strcpy(out+(p-src),value);
    strcat(out,p+strlen(key));
    return out;
}
static void ready103(struct Plan103 *p,const struct Material *m,GLuint alt){
    p->base=m->program;p->alt=alt;p->key=m->key;
    atomic_fetch_or_explicit(ready_of103+p->plan,1ull<<(p-table103),memory_order_release);
    fprintf(stderr,"H2SPLIT103 ready %u %u\n",p->plan,p->material);
}
/* Whether the store had all of them. */
static int stored103(struct Material *m,unsigned ordinal){
    int all=1;
    vertex_splits_begin();
    for(unsigned i=0;i<COUNT103;i++){
        GLuint alt;
        if(ordinal!=table103[i].material||table103[i].alt||m->key.stipple||!vertex_splits[table103[i].plan].run)continue;
        if((alt=note_take(m,1+i,&table103[i].light)))ready103(table103+i,m,alt);
        else all=0;
    }
    return all;
}
static void prepare103(const char **src,const struct Material *m,unsigned ordinal){
    if(!m->program||m->key.stipple||!src[0]||!src[1])return;
    vertex_splits_begin();
    for(unsigned i=0;i<COUNT103;i++){
        struct Plan103 *p=table103+i;
        const char *const part=vertex_splits[p->plan].shader;
        if(ordinal!=p->material||p->alt||!vertex_splits[p->plan].run)continue;
        const unsigned flat=quick_split(part);
        char *quick=quick_text(src[1],flat,wave_pairs(&m->key)),*const place=quick?quick_places(src[0],&quick,flat):NULL;
        const char *const vertex=place?place:src[0];
        int has=strstr(vertex,"uniform DepthPlanes")!=NULL;
        const char *empty="layout(std140,binding=4) uniform Inputs103 {highp vec4 planes[62];};\n";
        const char *inv=strstr(part,"root117(")?H2_INVERSE121:"";
        size_t capacity=strlen(part)+strlen(inv)+1408;
        char *entry=malloc(capacity);
        if(!entry){free(quick);free(place);continue;}
        int size=snprintf(entry,capacity,"%s%svoid main(){\n%s\n"
            "for(int j=0;j<4;j++){\n"
            "  if(tex101_0[j]<0.0)tex101_0[j]=0.0;else if(tex101_0[j]>1.0)tex101_0[j]=1.0;\n"
            "  if(tex101_1[j]<0.0)tex101_1[j]=0.0;else if(tex101_1[j]>1.0)tex101_1[j]=1.0;\n}\n"
            "#define h2Attr1 tex101_0\n#define h2Attr2 tex101_1\n"
            "#define h2Attr3 tex101_2\n#define h2Attr4 tex101_3\n"
            "#define h2Attr5 tex101_4\n#define h2Attr6 tex101_5\n"
            "highp vec2 pair103=vec2(tex101_5.w,h2Attr8.y);\n#define h2Attr8 pair103\n",has?"":empty,inv,part);
        if(size<0||(size_t)size>=capacity){free(entry);free(quick);free(place);continue;}
        char *original=has?rewrite103(vertex,"highp vec4 planes[54]","highp vec4 planes[62]"):NULL;
        char *body=(!has||original)?rewrite103(has?original:vertex,"void main(){",entry):NULL;
        char *v=body?rewrite103(body,"#version 310 es","#version 320 es"):NULL;
        char *f=rewrite103(quick?quick:src[1],"#version 310 es","#version 320 es");
        free(quick);free(place);
        free(original);free(body);free(entry);
        unsigned arrays=0,inputs=0;
        const char *code[2]={v,f};
        uint64_t text=0;
        GLuint alt=(v&&f)?link_glsl(code,0,&arrays,&inputs,&text):0;
        free(v);free(f);
        if(!alt||arrays!=m->arrays||((inputs^m->inputs)&~TAKES_LIGHT)){
            if(alt)glDeleteProgram(alt);
            fprintf(stderr,"H2SPLIT103 unsupported %u %u\n",p->plan,ordinal);
            continue;
        }
        p->light=inputs&TAKES_LIGHT;
        note_keep(m,1+i,text,p->light);
        ready103(p,m,alt);
    }
}


static int choose103(struct Route103 *r,unsigned plan){
    struct port_shader_key key;
    int ready=0;
    unsigned long long avail=plan<SPLITS?atomic_load_explicit(ready_of103+plan,memory_order_acquire):0;
    while(avail){
        unsigned i=__builtin_ctzll(avail);
        avail&=avail-1;
        struct Plan103 *p=table103+i;
        if(!ready){
            port_shader_key_of((struct port_pixel_state*)r->pixel,&key);
            key.stipple=0;
            ready=1;
        }
        if(!memcmp(&key,&p->key,sizeof key)){
            r->base=p->base;r->alt=p->alt;r->planPlusOne=plan+1;r->ordinal110=p->material;r->light=p->light;
            return 1;
        }
    }
    return 0;
}
static struct Route103 *current103;
static unsigned jobs103,accepted103,restored103;
static void restore103(struct port_vertex_out *v,unsigned n){
    if(!current103)return;
    const struct vertex_split *const split=&vertex_splits[current103->planPlusOne-1];
    for(unsigned i=0;i<n;i++){
        float x[24];
        _Static_assert(offsetof(struct port_vertex_out,texture)==48,"texture field");
        _Static_assert(offsetof(struct port_vertex_out,color)==16,"color field");
        memcpy(x,(unsigned char*)(v+i)+16,sizeof x);
        vertex_rest(split,x,current103->packed);
        memcpy((unsigned char*)(v+i)+16,x,sizeof x);
    }
    restored103+=n;
    current103=NULL;
}


struct MakeMaterial {struct port_shader_key key;struct Material *made;};
static void make_material(uint32_t at,uint32_t unused);
static int make_program(struct Material *m,int preparing,int refused);
/* The driver's thread fills the name that stored_material gave to a material. */
static void fill_program(uint32_t material,uint32_t record){
    static unsigned filled;
    static double spent,longest;
    struct Material *m=(struct Material*)(uintptr_t)material;
    const double t=now();
    if(!program_load(m->program,(const struct ProgramRecord*)(uintptr_t)record)&&!make_program(m,0,1))
        fprintf(stderr,"H2PROGRAMS neither the file's program nor a new one for material %d\n",(int)(m-materials));
    const double took=now()-t;
    spent+=took;if(took>longest)longest=took;
    if(!(++filled&31u))fprintf(stderr,"H2LOADED %u programs when first needed, %.1f ms each, the longest %.1f\n",filled,1000*spent/filled,1000*longest);
}
/* Graphics thread: a material whose program is in the store. (A mission needs a few hundred of them, so one is loaded when a
 * draw first needs it, in 0.4 ms. Nobody waits for that: the material gets a name that was made ahead, and the driver's
 * thread fills it before it comes to the draw.) */
static struct Material *stored_material(const struct port_shader_key *key){
    const struct MaterialNote *n;
    const struct ProgramRecord *r=stored_program(key,&n);
    GLuint name=0;
    if(r)drv_take(NAMES_PROGRAM,1,&name);
    if(!name)return NULL;
    struct Material *m=&materials[nmat++];
    *m=(struct Material){.key=*key,.program=name,.arrays=n->arrays,.inputs=n->inputs};
    drv_later(fill_program,(uint32_t)(uintptr_t)m,(uint32_t)(uintptr_t)r);
    register_material(m);
    return m;
}
/* PREPARING: before the game begins, 1 + the place in h2_styles (table103 has variants for some) or -1; 0 in play. */
static struct Material *from_key(struct port_shader_key key,int preparing){
    struct Material *found=known_material(&key);
    if(found)return found;
    if(nmat==NMAT)return NULL;
    if(!drv_here()){
        if((found=stored_material(&key)))return found;
        if(key.first_lane){
            /* (the text without w is not made yet: that is for the next start; the general one is right for every draw) */
            struct port_shader_key general=key;
            general.first_lane=0;
            found=from_key(general,0);
            if(found&&found->program&&nmat<NMAT){
                struct Material *m=&materials[nmat++];
                *m=*found;m->key=key;
                register_material(m);
                note_want(&key);
                return m;
            }
        }
        struct MakeMaterial make={key,NULL};
        drv_run(make_material,(uint32_t)(uintptr_t)&make,0);
        return make.made;
    }
    double t=now();
    struct Material *m=&materials[nmat++];
    *m=(struct Material){.key=key};
    unsigned light;
    m->program=note_take(m,0,&light);
    if((!m->program||(preparing>0&&!stored103(m,(unsigned)preparing)))&&!make_program(m,preparing,0)){
        if(preparing){ --nmat; return NULL; }
        ++failures;
    }
    register_material(m);
    if(!preparing && m->program){
        static const char digit[]="0123456789abcdef";
        const unsigned char *p=(const unsigned char*)&key;
        char line[sizeof(key)*2+1];
        for(unsigned i=0;i<sizeof(key);i++){
            line[2*i]=digit[p[i]>>4];line[2*i+1]=digit[p[i]&15];
        }
        line[2*sizeof(key)]=0;
        fprintf(stderr,"H2STYLE frame=%u number=%d key=%s\n",frame,nmat,line);
    }
    if(nmat<6 || nmat%10==0 || !m->program)fprintf(stderr,"H2GL material %d shader %u time %.1fms frame %u\n",nmat,m->program,1000*(now()-t),frame);
    return m;
}
/* Writes a material's texts and links them, where it has no program yet or (REFUSED) an empty one; whether it has one then.
 * PREPARING as from_key has it: one of h2_styles gets its split variants too.  Driver's thread. */
static int make_program(struct Material *m,int preparing,int refused){
    const struct port_shader_key key=m->key;
    const double t=now();
    int done=m->program&&!refused;
    size_t n=0;
    struct port_shader_key fs_key=key;
    int native_depth=key.depth==2 && !key.depth_read && getenv("H2_FIXED_W");
    if(native_depth)fs_key.depth=0;
    fs_key.first_lane=0;
    uint32_t *spv=h2_native_fragment(&fs_key,&n);
    if(spv && n){
        static unsigned tested658,alpha658,count658,decor658;
        unsigned relaxed=0,k=5;
        for(;k<n;){
            const unsigned size=spv[k]>>16;
            if(!size || size>n-k)abort();
            if((spv[k]&65535u)==71 && size==3u && !spv[k+2])++relaxed;
            k+=size;
        }
        const unsigned requested=(getenv("H2_COLOR_MATH")!=NULL);
        if(k!=n||(relaxed&&(!requested||key.alpha_function)))abort();
        alpha658+=!!key.alpha_function;
        count658+=!!relaxed;
        decor658+=relaxed;
        if(!((++tested658)&15u))
            fprintf(stderr,"H2SHADING %u %u %u %u %u\n",requested,tested658,alpha658,count658,decor658);
    }
    char *src[2]={0};
    if(spv && n && h2_cross(spv,n,locations,src,native_depth)){
        double a=now();tcross+=a-t;
        char *quick=quick_text(src[1],key.first_lane,wave_pairs(&key)),*const place=quick?quick_places(src[0],&quick,key.first_lane):NULL;
        const char *const code[2]={place?place:src[0],quick?quick:src[1]};
        /* (for looking at them: H2_TEXTS=<file>) */
        FILE *texts=getenv("H2_TEXTS")?fopen(getenv("H2_TEXTS"),"a"):NULL;
        if(texts){fprintf(texts,"@@ %d flat %u modes %u %u %u %u\n%s\n@@ fragment\n%s\n",nmat,(unsigned)key.first_lane,(unsigned)key.modes[0],(unsigned)key.modes[1],(unsigned)key.modes[2],(unsigned)key.modes[3],code[0],code[1]);fclose(texts);}
        if(!m->program||refused){
            uint64_t text;
            unsigned arrays=0,inputs=0;
            const GLuint p=link_glsl(code,m->program,&arrays,&inputs,&text);
            done=p!=0;
            if(!refused){
                m->program=p;m->arrays=arrays;m->inputs=inputs;
                if(p)note_keep(m,0,text,inputs&TAKES_LIGHT);
            }
        }
        if(preparing>0)prepare103((const char**)src,m,(unsigned)preparing);
        free(quick);free(place);
        tshader+=now()-a;
    }
    free(spv);free(src[0]);free(src[1]);
    return done;
}
static void make_material(uint32_t at,uint32_t unused){
    struct MakeMaterial *m=(struct MakeMaterial*)(uintptr_t)at;
    (void)unused;m->made=from_key(m->key,0);
}
#include "styles.inc"
// Draws at the start, never shown. All buffer, texture and framebuffer storage
// is local to this call and no game command, target or query is consumed.
#include <sys/resource.h>
struct WarmState1348 {
    GLint target,vao,vertices,indices,program,ub,block,active,tex,sampler;
    GLint write,compare,depth,blend,stencil,rgb[4],factor[4],op[2],box[4];
};
static struct WarmState1348 get1348(void){
    struct WarmState1348 s={0};
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&s.target);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&s.vao);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&s.vertices);
    glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING,&s.indices);
    glGetIntegerv(GL_CURRENT_PROGRAM,&s.program);
    glGetIntegerv(GL_UNIFORM_BUFFER_BINDING,&s.ub);
    glGetIntegeri_v(GL_UNIFORM_BUFFER_BINDING,4,&s.block);
    glGetIntegerv(GL_ACTIVE_TEXTURE,&s.active);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D,&s.tex);
    glGetIntegerv(GL_SAMPLER_BINDING,&s.sampler);
    glActiveTexture(s.active);
    glGetIntegerv(GL_DEPTH_WRITEMASK,&s.write);
    glGetIntegerv(GL_DEPTH_FUNC,&s.compare);
    glGetIntegerv(GL_DEPTH_TEST,&s.depth);
    glGetIntegerv(GL_STENCIL_TEST,&s.stencil);
    glGetIntegerv(GL_BLEND,&s.blend);
    glGetIntegerv(GL_COLOR_WRITEMASK,s.rgb);
    glGetIntegerv(GL_BLEND_SRC_RGB,s.factor);
    glGetIntegerv(GL_BLEND_DST_RGB,s.factor+1);
    glGetIntegerv(GL_BLEND_SRC_ALPHA,s.factor+2);
    glGetIntegerv(GL_BLEND_DST_ALPHA,s.factor+3);
    glGetIntegerv(GL_BLEND_EQUATION_RGB,s.op);
    glGetIntegerv(GL_BLEND_EQUATION_ALPHA,s.op+1);
    glGetIntegerv(GL_SCISSOR_BOX,s.box);
    return s;
}
static void warm1348(const struct Material *m){
    if(!m->program||m->arrays||m->inputs!=1||frame>2)return;
    struct WarmState1348 s=get1348();
    if(!checked("startup state"))abort();
    if(s.block || s.op[0]!=s.op[1]||s.factor[0]!=s.factor[2]||s.factor[1]!=s.factor[3]){
        fprintf(stderr,"H2SKIP1348 %d %d %d\n",s.block,s.op[0],s.op[1]);
        return;
    }
    GLuint t[3]={0},buffers[3]={0},fb=0,vao=0;
    double start=now();
    glGenFramebuffers(1,&fb);
    glGenTextures(3,t);
    glGenVertexArrays(1,&vao);
    glGenBuffers(3,buffers);
    if(!fb||!vao||!t[0]||!t[1]||!t[2]||!buffers[0]||!buffers[1]||!buffers[2])abort();
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,fb);
    glActiveTexture(GL_TEXTURE0);
    glBindSampler(0,0);
    for(unsigned j=0;j<3;j++){
        glBindTexture(GL_TEXTURE_2D,t[j]);
        glTexStorage2D(GL_TEXTURE_2D,1,j==1?GL_DEPTH24_STENCIL8:GL_RGBA8,4,4);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        if(j<2)glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,j?GL_DEPTH_STENCIL_ATTACHMENT:GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,t[j],0);
    }
    if(glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE)abort();
    glScissor(0,0,4,4);
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glEnable(GL_BLEND);
    glColorMask(1,1,1,0);
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER,buffers[0]);
    static const float v[30]={1.f,1.f,1.f,1.f};
    glBufferData(GL_ARRAY_BUFFER,sizeof v,v,GL_STATIC_DRAW);
    for(GLuint i=0;i<9;++i){
        glEnableVertexAttribArray(i);
        glVertexAttribPointer(i,i>=7?2:4,GL_FLOAT,GL_FALSE,sizeof v,(const void*)(uintptr_t)((i==8?27:i*4)*sizeof(float)));
    }
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,buffers[1]);
    static const uint16_t elements[6]={0,0,0,0,0,0};
    glBufferData(GL_ELEMENT_ARRAY_BUFFER,sizeof elements,elements,GL_STATIC_DRAW);
    glBindBuffer(GL_UNIFORM_BUFFER,buffers[2]);
    static const float values[256]={0};
    glBufferData(GL_UNIFORM_BUFFER,sizeof values,values,GL_STATIC_DRAW);
    glBindBufferRange(GL_UNIFORM_BUFFER,4,buffers[2],0,992);
    glUseProgram(m->program);
    if(!checked("startup setup"))abort();
    // The first real draw used additive factors with the component maximum.
    static const GLenum blend[][3]={{GL_ONE,GL_ONE,GL_MAX}};
    glDepthMask(GL_FALSE);
    glDepthFunc(GL_LEQUAL);
    for(unsigned i=0;i<sizeof blend/sizeof blend[0];++i){
        glBlendFunc(blend[i][0],blend[i][1]);
        glBlendEquation(blend[i][2]);
        struct rusage a,z;
        if(getrusage(RUSAGE_THREAD,&a))abort();
        const double issue=now();
        glDrawElements(GL_TRIANGLES,6,GL_UNSIGNED_SHORT,0);
        const double sent=now();
        if(getrusage(RUSAGE_THREAD,&z))abort();
        fprintf(stderr,"H2TRY1348 %u %u %u %u %u %u %u %ld %ld\n",
            frame,(unsigned)m->program,i,blend[i][0],blend[i][1],blend[i][2],
            (unsigned)((sent-issue)*1.e6+.5),
            (long)(z.ru_minflt-a.ru_minflt),(long)(z.ru_majflt-a.ru_majflt));
    }
    glDepthMask(s.write?GL_TRUE:GL_FALSE);
    glDepthFunc(s.compare);
    glFinish();
    if(!checked("startup draw"))abort();
    glUseProgram(s.program);
    glBindBufferBase(GL_UNIFORM_BUFFER,4,0);
    glBindBuffer(GL_UNIFORM_BUFFER,s.ub);
    glBindVertexArray(s.vao);
    glBindBuffer(GL_ARRAY_BUFFER,s.vertices);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,s.target);
    glBindTexture(GL_TEXTURE_2D,s.tex);
    glBindSampler(0,s.sampler);
    glActiveTexture(s.active);
    glScissor(s.box[0],s.box[1],s.box[2],s.box[3]);
    if(!s.depth)glDisable(GL_DEPTH_TEST);
    if(s.stencil)glEnable(GL_STENCIL_TEST);
    if(!s.blend)glDisable(GL_BLEND);
    glBlendEquation(s.op[0]);
    glBlendFunc(s.factor[0],s.factor[1]);
    glColorMask(s.rgb[0],s.rgb[1],s.rgb[2],s.rgb[3]);
    glDeleteFramebuffers(1,&fb);
    glDeleteTextures(3,t);
    glDeleteVertexArrays(1,&vao);
    glDeleteBuffers(3,buffers);
    struct WarmState1348 after=get1348();
    if(!checked("startup restore")||memcmp(&s,&after,sizeof s))abort();
    fprintf(stderr,"H2EARLY1348 %u %u %u\n",frame,(unsigned)m->program,(unsigned)((now()-start)*1.e6+.5));
}

/* Makes and keeps the program of a material that this build has none for. It is loaded when it is needed. */
static void prepare_material(const struct port_shader_key *key){
    const struct MaterialNote *mine;
    if(stored_program(key,&mine))return;
    struct Material *const m=from_key(*key,-1);
    if(!m||m!=materials+nmat-1||!stored_program(key,&mine))return;
    glDeleteProgram(m->program);
    forget_material(m);
    nmat--;
}
static void prepare_materials(uint32_t a,uint32_t b){
    const double start=now();
    const char *const name=getenv("H2_PROGRAMS");       /* the list that comes with the game: what its missions need */
    FILE *const list=name?fopen(name,"r"):NULL;
    struct port_shader_key key;
    char line[2048];
    unsigned listed=0,unknown=0;
    size_t at=sizeof(struct ProgramFileHead);
    (void)a;(void)b;
    programs_open();
    notes_made=this_build();
    for(unsigned i=0;i<H2_STYLES;i++)
        if(!listed_material(h2_styles[i],&key)||!from_key(key,1+(int)i)){
            materials[nmat++]=(struct Material){.key={.program=-1}};    /* (each has its place, also where another edition of the disc lacks one) */
            unknown++;
        }
    if(materials[61].program)warm1348(&materials[61]);
    while(list&&fgets(line,sizeof line,list)){
        if(*line=='#'||*line=='\n')continue;
        listed++;
        if(listed_material(line,&key))prepare_material(&key);
        else unknown++;
    }
    if(list)fclose(list);
    for(const struct MaterialNote *n;(n=note_after(&programs_file,&at));)if(!n->variant)prepare_material(&n->key);
    for(unsigned i=0;i<MATERIAL_MAPS;i++)if(disc_maps[i]>0)close(disc_maps[i]);
    fprintf(stderr,"H2PREPARE count=%u listed=%u unknown=%u seconds=%.3f texts=%.3f programs=%.3f read=%u new=%u\n",  /* (the start script waits for it) */
        (unsigned)H2_STYLES,listed,unknown,now()-start,tcross,tshader,programs_read,programs_written);
}
static struct Material *material(struct port_pixel_state *s){
    static int started;
    if(!started){started=1;drv_run(prepare_materials,0,0);}
    struct port_shader_key key;
    port_shader_key_of(s,&key);
    key.stipple=pattern_on;
    key.first_lane=current103?0:quick_flat(&key,gpu_flat);  /* (a split program has a text of its own for it) */
    return from_key(key,0);
}
static float part_of[256];                              /* n/255 (a draw has two dozen colours, and the processor divides slowly) */
__attribute__((constructor)) static void set_parts(void){for(int n=0;n<256;n++)part_of[n]=n/255.f;}
static void rgba(DWORD c,float *v){
    v[0]=part_of[c>>16&255];v[1]=part_of[c>>8&255];v[2]=part_of[c&255];v[3]=part_of[c>>24];
}
/* A stage of texture mode 6 moves its place by the pair that another texture holds, times four numbers of the game's: for each
 * of S's stages that is one. Returns whether there are any. */
enum { WAVE_ROW=42 };                                   /* of the constants: the generator's PORT_U_PUSH */
static unsigned copy_waves(const struct port_pixel_state *s,DWORD to[4][4]){
    static const unsigned char number[4]={D3DTSS_BUMPENVMAT00,D3DTSS_BUMPENVMAT01,D3DTSS_BUMPENVMAT10,D3DTSS_BUMPENVMAT11};
    unsigned waves=0;
    for(unsigned i=1;i<4;i++)if(s->texture_modes[i]==6){
        for(unsigned j=0;j<4;j++)to[i][j]=D3D__TextureState[i][number[j]];
        waves=1;
    }
    return waves;
}
static void uniforms(float *u,const struct port_pixel_state *s){
    memset(u,0,1024);
    if(pattern_on)memcpy(u+216,pattern_words,sizeof(pattern_words));
    for(int k=0;k<8;k++){
        rgba(s->definition.PSConstant0[k],u+4*k);rgba(s->definition.PSConstant1[k],u+4*(8+k));
    }
    rgba(s->final_constants[0],u+64);rgba(s->final_constants[1],u+68);
    rgba(gpu_fog|0xff000000u,u+72);rgba(s->blend_color,u+76);
    u[84]=s->alpha_reference;u[85]=s->depth_near_test;u[86]=s->depth_far;
    for(int i=0;i<4;i++){
        const struct port_sampler *a=&s->samplers[i];
        port_stage_lod_numbers(a,u+88+i*8);
        float *v=u+120+12*i;
        v[0]=a->width;v[1]=a->height;v[2]=a->address_u;v[3]=a->address_v;
        v[4]=a->mag_filter==D3DTEXF_LINEAR;v[5]=a->min_filter==D3DTEXF_LINEAR;
        v[6]=!!a->linear;v[7]=1;
        rgba(a->border,v+8);
        u[192+i]=a->volume&&a->depth?a->depth:1;u[196+i]=a->address_w;
        u[4*QUICK_ROW+2*i]=a->linear?quick_inverse(a->width):1;u[4*QUICK_ROW+2*i+1]=a->linear?quick_inverse(a->height):1;
        if(gpu_waves&&s->texture_modes[i]==6)memcpy(u+4*(WAVE_ROW+i),gpu_waves[i],sizeof gpu_waves[i]);
        for(int j=0;j<4;j++)u[200+4*i+j]=255;
    }
}
static void flush(void);
struct Image {
    struct port_target target;
    GLuint id;
    unsigned use;
    int dirty;
    DWORD clear_mask,clear_value;
};
static struct Image images[NIMAGES];
static DWORD image_at[NIMAGES];                         /* where each is in the game's memory: most lookups end here */
static unsigned cleared_in_place,clear_resolves,attachment_changes;
static GLuint latest_load_color,latest_load_depth;
static int can_discard_initial;
static void mask_of(DWORD mask);
static void apply_clears(GLuint color,GLuint depth){
    unsigned bits=0;
    if(!latest_load_color&&!latest_load_depth)return;
    for(unsigned i=0;i<NIMAGES;i++){
        struct Image *img=images+i;
        DWORD mask=img->clear_mask;
        if(!mask)continue;
        if(color && color==img->id){
            float value[4];rgba(img->clear_value,value);
            glClearColor(value[0],value[1],value[2],value[3]);
            mask_of(mask);bits|=GL_COLOR_BUFFER_BIT;
            img->clear_mask=0;cleared_in_place++;latest_load_color--;
        }else if(depth && depth==img->id){
            if(mask&0xffffff00u){
                glClearDepthf((img->clear_value>>8)/16777215.f);
                glDepthMask(1);bits|=GL_DEPTH_BUFFER_BIT;
            }
            if(mask&255u){
                glClearStencil(img->clear_value&255);
                glStencilMask(255);bits|=GL_STENCIL_BUFFER_BIT;
            }
            img->clear_mask=0;cleared_in_place++;latest_load_depth--;
        }
    }
    if(bits){
        h2_fixed_live=0;
        glDisable(GL_SCISSOR_TEST);
        glClear(bits);
        glEnable(GL_SCISSOR_TEST);
    }
}
static GLuint last_color[2],last_depth[2],last_fb;
#include "h2-gpu-attachments.inc"
static void forget_target(GLuint id){
    h2_forget_fb(id);
    for(int i=0;i<2;i++)if(last_color[i]==id||last_depth[i]==id)last_color[i]=last_depth[i]=~0u;
    glDeleteTextures(1,&id);
}
static struct Image *lookup(DWORD physical,unsigned w,unsigned h,int depth){
    const uint32x4_t at=vdupq_n_u32(physical);
    uint32x4_t any=vdupq_n_u32(0);
    for(unsigned i=0;i<NIMAGES;i+=4)any=vorrq_u32(any,vceqq_u32(vld1q_u32(image_at+i),at));
    if(!vget_lane_u64(vreinterpret_u64_u32(vorr_u32(vget_low_u32(any),vget_high_u32(any))),0))return NULL;
    for(unsigned i=0;i<NIMAGES;i++){
        struct Image *f=images+i;
        if(image_at[i]==physical && f->id && f->target.width==w && f->target.height==h && f->target.depth==depth)
            return f;
    }
    return NULL;
}
static void swap_rb(uint32_t *data,size_t n){
    for(size_t i=0;i<n;i++){
        uint32_t c=data[i];
        data[i]=(c&0xff00ff00u)|((c&255u)<<16)|((c>>16)&255u);
    }
}
/* A 4 x 4 Morton tile consists of four adjacent 2 x 2 squares. Swapping
   lanes 1 and 2 in each pair of 128-bit vectors is its own inverse. */
#include <stdint.h>
#include <arm_neon.h>
static inline void h2_pair458(uint8_t *to0,uint8_t *to1,const uint8_t *from0,const uint8_t *from1){
    uint8x16_t a=vld1q_u8(from0),b=vld1q_u8(from1);
    vst1q_u8(to0,vcombine_u8(vget_low_u8(a),vget_low_u8(b)));
    vst1q_u8(to1,vcombine_u8(vget_high_u8(a),vget_high_u8(b)));
}
static int h2_tiles458(uint8_t *memory,uint8_t *rows,unsigned w,unsigned h,unsigned pitch,
                        unsigned band,unsigned bands,unsigned back){
    if(!memory || !rows || w<4 || h<4 || w>4096 || h>4096 || (w&(w-1)) || (h&(h-1))
       || pitch<4*w || pitch>65536 || !bands || band>=bands || back>1)return 0;
    /* Disjoint allocations only. Leave odd rectangles and aliases to the original path. */
    uintptr_t a=(uintptr_t)memory,b=(uintptr_t)rows;
    if(a<b ? b-a<4*w*h : a-b<pitch*h)return 0;
    const unsigned mx=port_swizzle(w-1,0,w,h)&~15u;
    for(unsigned y=0;y<h;y+=4){
        if(bands>1 && (y/16)%bands!=band)continue;
        const unsigned down=port_swizzle(0,y,w,h);
        unsigned across=0;
        uint8_t *p=rows+y*pitch;
        if(!back){
            for(unsigned x=0;x<w;x+=4,p+=16,across=(across-mx)&mx){
                uint8_t *q=memory+4*(down|across);
                h2_pair458(p,p+pitch,q,q+16);
                h2_pair458(p+2*pitch,p+3*pitch,q+32,q+48);
            }
        }else{
            for(unsigned x=0;x<w;x+=4,p+=16,across=(across-mx)&mx){
                uint8_t *q=memory+4*(down|across);
                h2_pair458(q,q+16,p,p+pitch);
                h2_pair458(q+32,q+48,p+2*pitch,p+3*pitch);
            }
        }
    }
    return 1;
}

/* GL queue thread only. The producer passes a pointer token through QDRAW and
 * QCLEAR. QOPEN and QCLOSE are ordered with every CPU access to the rows. */
enum { H2WIDE_W=512, H2WIDE_H=256, H2WIDE_BYTES=4*H2WIDE_W*H2WIDE_H };
static _Alignas(64) uint8_t h2_wide_rows[H2WIDE_BYTES];
static struct {
    uint8_t *packed;
    unsigned fetched,dirty,opens,closes,reads,writes;
} h2_wide;
static void h2_wide_start(uint8_t *raw){
    if(!raw||h2_wide.packed)abort();
    h2_wide.packed=raw;
    h2_wide.fetched=h2_wide.dirty=0;
    ++h2_wide.opens;
}
/* The queue worker owns these scratch rows between QOPEN and QCLOSE.
 * Keep all previous texture, target, CPU raster and memory ordering rules.
 * A cached GPU surface often needs neither a load nor a CPU writeback. */
static _Alignas(64) DWORD h2_rows[4096],h2_before[4096];
static uint16_t h2_order[4096];
static unsigned opens,closes,writebacks;
static struct {
    DWORD *packed;
    unsigned fetched,reads,stores;
} small1002;
static void open1002(DWORD *raw){
    if(!raw||small1002.packed)abort();
    if(!opens)for(unsigned i=0;i<4096;i++)h2_order[i]=port_swizzle(i&63,i>>6,64,64);
    ++opens;
    small1002.packed=raw;
    small1002.fetched=0;
}
static void access1002(const void *bits,unsigned write){
    if(bits!=h2_rows)return;
    if(!small1002.packed)abort();
    if(!small1002.fetched){
        for(unsigned i=0;i<4096;i++)h2_rows[i]=small1002.packed[h2_order[i]];
        memcpy(h2_before,h2_rows,sizeof(h2_rows));
        ++small1002.reads;
        small1002.fetched=1;
    }
    small1002.stores+=!!write;
}
static void close1002(DWORD *raw){
    if(!raw||small1002.packed!=raw)abort();
    ++closes;
    if(small1002.fetched&&memcmp(h2_before,h2_rows,sizeof(h2_rows))){
        for(unsigned i=0;i<4096;i++)raw[h2_order[i]]=h2_rows[i];
        ++writebacks;
    }
    small1002.packed=NULL;
    if(closes==1||!(closes&8191u))
        fprintf(stderr,"H2ROWS1002 %u %u %u %u\n",closes,small1002.reads,small1002.stores,writebacks);
}
static void h2_wide_cpu(const void *bits,unsigned write){
    if(bits!=h2_wide_rows){access1002(bits,write);return;}
    if(!h2_wide.packed)abort();
    if(!h2_wide.fetched){
        if(!h2_tiles458(h2_wide.packed,h2_wide_rows,H2WIDE_W,H2WIDE_H,4*H2WIDE_W,0,1,0))abort();
        ++h2_wide.reads;
        h2_wide.fetched=1;
    }
    if(write)h2_wide.dirty=1;
}
static void h2_wide_end(uint8_t *raw){
    if(!raw || raw!=h2_wide.packed)abort();
    if(h2_wide.dirty){
        if(!h2_wide.fetched)abort();
        if(!h2_tiles458(h2_wide.packed,h2_wide_rows,H2WIDE_W,H2WIDE_H,4*H2WIDE_W,0,1,1))abort();
        ++h2_wide.writes;
    }
    h2_wide.packed=NULL;
    ++h2_wide.closes;
}

static struct Image *target(const struct port_target *t){
    struct Image *a=lookup(t->physical,t->width,t->height,t->depth);
    if(a){a->use=++serial;return a;}
    if(!t->bits||!t->width||!t->height||t->width>1024||t->height>1024||t->pitch<t->width*4)return NULL;
    a=images;
    for(int i=1;i<NIMAGES;i++)if(images[i].use<a->use)a=images+i;
    if(a->id){
        flush();
        if(a->clear_mask){if(a->target.depth)latest_load_depth--;else latest_load_color--;}
        forget_target(a->id);
    }
    *a=(struct Image){.target=*t,.use=++serial};
    image_at[a-images]=t->physical;
    glGenTextures(1,&a->id);
    glActiveTexture(GL_TEXTURE4);glBindTexture(GL_TEXTURE_2D,a->id);tex_defaults(GL_TEXTURE_2D,1);
    unsigned tw=extent(t->width),th=extent(t->height);
    glTexStorage2D(GL_TEXTURE_2D,1,t->depth?GL_DEPTH24_STENCIL8:GL_RGBA8,tw,th);
    size_t bytes=4*tw*th;
    uint32_t *temp=can_discard_initial?NULL:malloc(bytes);
    if(temp){
        h2_wide_cpu(t->bits,0);
        if(half_size){
            for(unsigned y=0;y<th;y++)for(unsigned x=0;x<tw;x++)
                memcpy(temp+tw*y+x,t->bits+source_item(y)*t->pitch+4*source_item(x),4);
        }else for(unsigned y=0;y<th;y++)memcpy(temp+tw*y,t->bits+y*t->pitch,tw*4);
        if(!t->depth)swap_rb(temp,bytes/4);
        glTexSubImage2D(GL_TEXTURE_2D,0,0,0,tw,th,t->depth?GL_DEPTH_STENCIL:GL_RGBA,t->depth?GL_UNSIGNED_INT_24_8:GL_UNSIGNED_BYTE,temp);
        free(temp);
    }
    checked("target");
    return a;
}
static int attach(GLuint fb,GLuint color,GLuint depth){

    if(h2_keep_fb<0)h2_keep_fb=getenv("H2_DRAW_FBO")!=NULL;
    if(h2_keep_fb && fb==fbo && (color||depth))return h2_select_fb(color,depth);
    unsigned index=fb==read_fbo;
    if(last_fb!=fb){pass_ends();glBindFramebuffer(GL_FRAMEBUFFER,fb);last_fb=fb;}
    if(last_color[index]==color&&last_depth[index]==depth){apply_clears(color,depth);return 1;}
    attachment_changes++;

    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,color,0);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_STENCIL_ATTACHMENT,GL_TEXTURE_2D,depth,0);
    GLenum which=color?GL_COLOR_ATTACHMENT0:GL_NONE;
    glDrawBuffers(1,&which);glReadBuffer(which);
    if(glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE){
        last_color[index]=last_depth[index]=~0u;return 0;
    }
    last_color[index]=color;last_depth[index]=depth;
    apply_clears(color,depth);
    return 1;
}
static void read_color(struct Image *a,void *dest,unsigned pitch){
    if(!a||!dest||!a->id||a->target.depth)return;
    flush();
    unsigned w=a->target.width,h=a->target.height;
    if(attach(read_fbo,a->id,0)){
        glPixelStorei(GL_PACK_ROW_LENGTH,pitch/4);
        glReadPixels(0,0,extent(w),extent(h),GL_RGBA,GL_UNSIGNED_BYTE,dest);
        glPixelStorei(GL_PACK_ROW_LENGTH,0);
        if(half_size){
            restore_target(dest,pitch,w,h);
        }else if(pitch==w*4)swap_rb(dest,w*h);
        else for(unsigned y=0;y<h;y++)swap_rb((uint32_t*)((char*)dest+pitch*y),w);
        checked("read");
        nread++;if(dest==a->target.bits)a->dirty=0;
    }
}
#include "h2-gpu-textures.inc"
#include "h2-gpu-sampler.inc"
#include "h2-gpu-draw.inc"
#include "h2-gpu-queue.inc"
#include "h2-gpu-direct.inc"
#include "h2-pipeline-draw.inc"
