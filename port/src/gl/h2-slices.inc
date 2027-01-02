#include <stdlib.h>
/* Only the device thread reads this cache. Commands reference the immutable
 * descriptor owned by a preceding slot, never the key. The ordinary producer
 * still checks geometry, lifetime, scissor, clip, and texture hazards. */
enum { H2_BORROW_LIMIT=255 };
_Static_assert(QSIZE>H2_QUEUE_LIMIT+H2_BORROW_LIMIT,"a live tail may still reference the oldest owner");
_Static_assert(sizeof(struct port_pixel_state)==2956,"recheck inputs");
_Static_assert(PORT_TEXTURE_STAGES==4 && PORT_RENDER_STATE_COUNT==256,"recheck device");
struct H2Frozen {
    struct port_pixel_state *value;
    uint64_t alike;                                     /* h2_alike(value) */
    unsigned seq,span;
    D3DPIXELSHADERDEF shader;
    DWORD finals[2],render[72],tex[4][24];
    struct D3DPixelContainer depth,header[4];
    struct D3DBaseTexture *texture[4];
    unsigned own[4];
    float planes[2];
    unsigned reasons1324;
    DWORD data1324[4];
};
/* A bank of independently validated owners. Only the producer reads these keys.
 * A queue discontinuity or an abandoned draw expires every other bank. The
 * original occupancy check still applies to the age since the first owner. */
static struct H2Frozen banks912[16], *selected912=banks912;
#define h2_prev (*selected912)
static unsigned long long era912,stamp912[16];
static unsigned attempts912,hops912,tests912,stale912;
static unsigned used1324[4],saved1324[4],new1324,audits1324,missing1324,bad1324;
static DWORD palette1324(unsigned i){
    const struct D3DPalette *pal=port_graphics.palettes[i];
    return pal?pal->Data:0;
}
static struct H2Frozen *select912(unsigned seq,unsigned *gap){
    if(!h2_prev.value || h2_prev.seq!=seq || !seq){
        if(++era912==0)abort();
    }
    unsigned x=port_graphics.final_constants[0] ^ (port_graphics.final_constants[1]<<1);
    x^=(uintptr_t)device_header_of(port_graphics.textures[0])>>3;
    x^=(uintptr_t)device_header_of(port_graphics.textures[1])<<5;
    x^=(uintptr_t)device_header_of(port_graphics.textures[2])>>2;
    x^=port_graphics.pixel_shader_program.PSTextureModes;
    unsigned id=(x*2654435769u)>>28;
    struct H2Frozen *p=selected912=banks912+id;
    *gap=0;
    if(stamp912[id]!=era912){
        p->value=NULL;
        stamp912[id]=era912;
    }else if(p->value){
        const unsigned delta=seq-p->seq;
        if(delta>=H2_BORROW_LIMIT || p->span>=H2_BORROW_LIMIT-delta){
            ++stale912;
            p->value=NULL;
        }else{
            *gap=delta;
            p->span+=delta;
            p->seq=seq;
        }
    }
    return p;
}
static unsigned h2_hits,h2_builds,h2_checks,h2_fail,h2_attempts;
static inline int separate1212(struct H2Frozen const *p){
    return !(!h2_record_equal(&p->shader,&port_graphics.pixel_shader_program,sizeof p->shader) ||
       !h2_record_equal(p->render+0,D3D__RenderState+40,sizeof(DWORD)*8) ||
       !h2_record_equal(p->render+8,D3D__RenderState+56,sizeof(DWORD)*40) ||
       !h2_record_equal(p->render+48,D3D__RenderState+136,sizeof(DWORD)*24) ||
       !h2_record_equal(p->tex[0]+0,D3D__TextureState[0]+0,sizeof(DWORD)*12) ||
       !h2_record_equal(p->tex[0]+12,D3D__TextureState[0]+20,sizeof(DWORD)*12) ||
       !h2_record_equal(p->tex[1]+0,D3D__TextureState[1]+0,sizeof(DWORD)*12) ||
       !h2_record_equal(p->tex[1]+12,D3D__TextureState[1]+20,sizeof(DWORD)*12) ||
       !h2_record_equal(p->tex[2]+0,D3D__TextureState[2]+0,sizeof(DWORD)*12) ||
       !h2_record_equal(p->tex[2]+12,D3D__TextureState[2]+20,sizeof(DWORD)*12) ||
       !h2_record_equal(p->tex[3]+0,D3D__TextureState[3]+0,sizeof(DWORD)*12) ||
       !h2_record_equal(p->tex[3]+12,D3D__TextureState[3]+20,sizeof(DWORD)*12));
}
/* The device thread owns all these state arrays. Each lane accumulates
 * differences with bitwise OR. Changes in two fields can never cancel. */
_Static_assert(sizeof(DWORD)==4 && sizeof(D3DPIXELSHADERDEF)>=32,"packed key sizes");
static inline uint8x16_t fragment1212(const void *a,const void *b,unsigned off){
    return veorq_u8(vld1q_u8((const uint8_t*)a+off),vld1q_u8((const uint8_t*)b+off));
}
static inline void spans1212(const void *a,const void *b,unsigned n,uint8x16_t *lo,uint8x16_t *hi){
    unsigned i=0;
    for(;i+32<=n;i+=32){
        *lo=vorrq_u8(*lo,fragment1212(a,b,i));
        *hi=vorrq_u8(*hi,fragment1212(a,b,i+16));
    }
    if(i+16<n)*lo=vorrq_u8(*lo,fragment1212(a,b,i));
    if(i<n)*hi=vorrq_u8(*hi,fragment1212(a,b,n-16));
}
static inline int joined1212(struct H2Frozen const *p){
    uint8x16_t lo=vdupq_n_u8(0),hi=lo;
    spans1212(&p->shader,&port_graphics.pixel_shader_program,sizeof(p->shader),&lo,&hi);
    spans1212(p->render,D3D__RenderState+40,32,&lo,&hi);
    spans1212(p->render+8,D3D__RenderState+56,160,&lo,&hi);
    spans1212(p->render+48,D3D__RenderState+136,96,&lo,&hi);
    for(unsigned i=0;i<4;i++){
        spans1212(p->tex[i],D3D__TextureState[i],48,&lo,&hi);
        spans1212(p->tex[i]+12,D3D__TextureState[i]+20,48,&hi,&lo);
    }
    return !h2_different(vorrq_u8(lo,hi));
}
static unsigned calls1212,equal1212,checks1212;
static int check1212(struct H2Frozen const *p){
    int hit=joined1212(p);
    equal1212+=hit;
    unsigned k=++calls1212;
    if(k<=256 || !(k&1023u)){
        ++checks1212;
        if(hit!=separate1212(p))abort();
    }
    if(k==1||!(k&65535u))
        fprintf(stderr,"H2JOIN1212 %u %u %u\n",k,equal1212,checks1212);
    return hit;
}
static int h2_valid_key(struct H2Frozen const *p,unsigned seq){
    if(!p->value || p->seq!=seq || p->span>=H2_BORROW_LIMIT ||
       port_graphics.has_pixel_shader_program!=p->value->program ||
       !port_graphics.depth_target ||
       memcmp(p->finals,port_graphics.final_constants,sizeof p->finals) ||
       memcmp(p->texture,port_graphics.textures,sizeof p->texture) ||
       !check1212(p) ||
       memcmp(&p->depth,port_graphics.depth_target,sizeof p->depth))return 0;
    float planes[2];
    if(!port_pixel_clip_planes(planes,planes+1)||memcmp(p->planes,planes,sizeof planes))return 0;
    for(unsigned i=0;i<4;i++)if(p->value->samplers[i].on){
        const struct D3DBaseTexture *t=port_graphics.textures[i];
        if(!t||memcmp(&p->header[i],t,sizeof p->header[i])||
           (!t->Size && p->own[i]!=(port_resource_lookup(t)!=NULL)))return 0;
        if(((t->Format>>8)&255u)==11u&&palette1324(i)!=p->data1324[i])return 0;
    }else if(p->reasons1324&(16u<<i)){
        const struct D3DBaseTexture *t=port_graphics.textures[i];
        if(t&&t->Data)return 0;
    }
    return 1;
}
/* A number for all that a draw's description says, but for where texture 3 lies and how large it is: that is the baked light of a
 * level's walls, and draws that differ in nothing else can be made one (h2_same_tail). Never 0. */
static uint64_t h2_alike(const struct port_pixel_state *s){
    enum { HEAD=offsetof(struct port_pixel_state,samplers),EACH=offsetof(struct port_sampler,mips),REST=offsetof(struct port_pixel_state,fog) };
    const struct port_sampler *const l=&s->samplers[3];
    /* (the table of a texture's levels follows from its size, format and number of levels) */
    const DWORD light[]={l->on,l->kind,l->cube,l->face_bytes,l->volume,l->depth,l->slice,l->address_w,l->format,l->bytes,l->linear,l->swizzled,l->address_u,
        l->address_v,l->mag_filter,l->min_filter,l->border,l->palette!=NULL,l->shadow_function,l->mip_filter,l->max_level,l->mip_reads,l->mip_levels};
    unsigned char all[HEAD+3*EACH+sizeof light+8+sizeof *s-REST],*to=all;
    memcpy(to,s,HEAD);to+=HEAD;
    for(unsigned i=0;i<3;i++,to+=EACH)memcpy(to,&s->samplers[i],EACH);
    memcpy(to,light,sizeof light);to+=sizeof light;
    memcpy(to,&l->shadow_reference,4);memcpy(to+4,&l->lod_bias,4);to+=8;
    memcpy(to,(const char*)s+REST,sizeof *s-REST);
    const uint64_t n=XXH3_64bits(all,sizeof all);
    return n?n:1;
}
static void h2_make_key(struct H2Frozen *p,struct port_pixel_state *s,unsigned seq){
    p->value=NULL;
    if(!port_graphics.depth_target || !port_pixel_clip_planes(p->planes,p->planes+1)){++missing1324;return;}
    p->reasons1324=s->program?0:1;
    for(unsigned i=0;i<4;i++){
        const struct D3DBaseTexture *t=port_graphics.textures[i];
        if(!s->samplers[i].on){
            unsigned mode=s->texture_modes[i];
            if(!mode||mode==4)continue;
            // A dot product uses a result from another stage and never
            // touches this stage's texture. Avoid reading an unused pointer.
            if(mode==17&&(i==1||i==2)){
                p->reasons1324|=2;
                continue;
            }
            // The original sampler returns immediately on these inputs.
            // Compare all texture handles. Recheck zero Data on every hit.
            if(!t||!t->Data){
                p->reasons1324|=4u|(16u<<i);
                continue;
            }
            ++bad1324;
            return;
        }
        if(!t)return;
        // The descriptor holds the translated palette address only. Its
        // bytes remain live and still use the normal render-time tracking.
        if(((t->Format>>8)&255u)==11u){
            p->reasons1324|=8u;
            p->data1324[i]=palette1324(i);
        }
        memcpy(&p->header[i],t,sizeof p->header[i]);
        p->own[i]=!t->Size && port_resource_lookup(t)!=NULL;
    }
    memcpy(&p->depth,port_graphics.depth_target,sizeof p->depth);
    memcpy(p->texture,port_graphics.textures,sizeof p->texture);
    memcpy(p->finals,port_graphics.final_constants,sizeof p->finals);
    p->shader=port_graphics.pixel_shader_program;
    memcpy(p->render+0,D3D__RenderState+40,sizeof(DWORD)*8);
    memcpy(p->render+8,D3D__RenderState+56,sizeof(DWORD)*40);
    memcpy(p->render+48,D3D__RenderState+136,sizeof(DWORD)*24);
    memcpy(p->tex[0]+0,D3D__TextureState[0]+0,sizeof(DWORD)*12);
    memcpy(p->tex[0]+12,D3D__TextureState[0]+20,sizeof(DWORD)*12);
    memcpy(p->tex[1]+0,D3D__TextureState[1]+0,sizeof(DWORD)*12);
    memcpy(p->tex[1]+12,D3D__TextureState[1]+20,sizeof(DWORD)*12);
    memcpy(p->tex[2]+0,D3D__TextureState[2]+0,sizeof(DWORD)*12);
    memcpy(p->tex[2]+12,D3D__TextureState[2]+20,sizeof(DWORD)*12);
    memcpy(p->tex[3]+0,D3D__TextureState[3]+0,sizeof(DWORD)*12);
    memcpy(p->tex[3]+12,D3D__TextureState[3]+20,sizeof(DWORD)*12);
    p->span=0;p->seq=seq;p->value=s;p->alike=h2_alike(s);
    if(p->reasons1324)for(unsigned j=0;j<4;j++)saved1324[j]+=(p->reasons1324>>j)&1u;
}
static int h2_prepare_shared(struct Cmd *c,unsigned seq){
    unsigned gap912;
    struct H2Frozen *p=select912(seq,&gap912);
    struct port_pixel_state *s=&c->pixel;
    if(!h2_attempts)fprintf(stderr,"H2SLICE checked keys, 168 of 384 words\n");
    ++h2_attempts;
    int active;
    if(!h2_fail && h2_valid_key(p,seq)){
        unsigned audit1324=0;
        if(p->reasons1324){
            ++new1324;
            for(unsigned j=0;j<4;j++)used1324[j]+=(p->reasons1324>>j)&1u;
            audit1324=new1324<=16384||!(new1324%79u);
            audits1324+=audit1324;
        }
        ++h2_hits;
        hops912+=(gap912!=0);
        active=1;
        if(audit1324||h2_checks<8192||!(h2_hits&63)||(gap912&&(hops912<=8192||!(hops912&31)))){
            tests912+=(gap912!=0);
            h2_checks++;
            active=port_pixel_begin(s);
            if(!active || memcmp(s,p->value,sizeof *s)){
                ++h2_fail;
                fprintf(stderr,"H2BORROW mismatch at %u\n",seq);
            }
        }
        if(!h2_fail){
            c->state=p->value;
            p->span++;p->seq=seq+1;
        }
    }else{
        ++h2_builds;
        active=port_pixel_begin(s);
        if(!h2_fail && active && s->depth==2 && !s->depth_offset)
            h2_make_key(p,s,seq+1);
        else p->value=NULL;
    }
    c->alike=!h2_fail&&p->value?p->alike:0;
    if(!(attempts912&65535u))
        fprintf(stderr,"H2WIDE1324 %u %u %u %u %u %u %u %u %u %u %u %u %u %u\n",attempts912,new1324,audits1324,missing1324,bad1324,
            saved1324[0],saved1324[1],saved1324[2],saved1324[3],used1324[0],used1324[1],used1324[2],used1324[3],h2_fail);
    if(!(++attempts912&65535u))fprintf(stderr,"H2BANK912 %u %u %u %u %u %u\n",attempts912,h2_hits,hops912,tests912,stale912,h2_fail);
    if(h2_attempts%65536==0)
        fprintf(stderr,"H2BORROW attempts %u builds %u hits %u checked %u errors %u\n",
                h2_attempts,h2_builds,h2_hits,h2_checks,h2_fail);
    return active;
}

/* Single producer. Never pin a stack address. A direct draw can cancel
 * before it reserves a command. Publish a new owner only after it has one. */
static int preview588(struct Cmd *local,unsigned seq,unsigned *retain){
    local->state=&local->pixel;
    int active=h2_prepare_shared(local,seq);
    *retain=active&&!h2_fail&&h2_prev.value==local->state&&h2_prev.seq==seq+1;
    h2_prev.value=NULL;
    return active;
}
static void accept904(struct Cmd *c,struct port_pixel_state *which,unsigned retain){
    if(!which || h2_prev.value || c->state!=&c->pixel)abort();
    c->state=which;
    if(retain)h2_prev.value=which;
}
