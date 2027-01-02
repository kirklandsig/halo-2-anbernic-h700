/* The GL thread owns all slots. Only cache render targets, never the
 * separately bound read framebuffer used by copies and scanout. */
struct H2Framebuffer {GLuint name,color,depth;uint64_t age;};
enum {H2_FB_SLOTS=24};
static struct H2Framebuffer h2_fb[H2_FB_SLOTS];
static int h2_keep_fb=-1;
static uint64_t h2_age;
static unsigned h2_picks,h2_matched,h2_binds;
static void h2_forget_fb(GLuint tex){
    if(!tex||h2_keep_fb!=1)return;
    for(unsigned i=0;i<H2_FB_SLOTS;++i){
        struct H2Framebuffer *f=h2_fb+i;
        if(!f->name||(f->color!=tex&&f->depth!=tex))continue;
        if(last_fb==f->name)last_fb=0;
        glDeleteFramebuffers(1,&f->name);
        *f=(struct H2Framebuffer){0};
    }
}
/* The colour of the pass under way, if DEPTH is its depth, else 0. */
static GLuint pass_color(GLuint depth){
    for(unsigned i=0;i<H2_FB_SLOTS;++i)
        if(last_fb&&h2_fb[i].name==last_fb)return h2_fb[i].depth==depth?h2_fb[i].color:0;
    return 0;
}
static void pass_ends(void);
static int h2_select_fb(GLuint color,GLuint depth){
    struct H2Framebuffer *next=h2_fb;
    int hit=0;
    for(unsigned i=0;i<H2_FB_SLOTS;++i){
        struct H2Framebuffer *f=h2_fb+i;
        if(f->name && f->color==color && f->depth==depth){
            next=f;hit=1;break;
        }
        if(f->age<next->age)next=f;
    }
    if(!next->name){
        glGenFramebuffers(1,&next->name);
        if(!next->name)return 0;
    }
    if(last_fb!=next->name){
        pass_ends();
        glBindFramebuffer(GL_FRAMEBUFFER,next->name);
        last_fb=next->name;
        ++h2_binds;
    }
    if(!hit){
        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,color,0);
        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_STENCIL_ATTACHMENT,GL_TEXTURE_2D,depth,0);
        GLenum which=color?GL_COLOR_ATTACHMENT0:GL_NONE;
        glDrawBuffers(1,&which);glReadBuffer(which);
        ++attachment_changes;
        if(glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE){
            glDeleteFramebuffers(1,&next->name);
            last_fb=0;
            *next=(struct H2Framebuffer){0};
            return 0;
        }
        next->color=color;next->depth=depth;
    }else ++h2_matched;
    next->age=++h2_age;
    if(++h2_picks==32768){
        fprintf(stderr,"H2FB exact %u of %u changed %u binds %u\n",h2_matched,h2_picks,h2_picks-h2_matched,h2_binds);
        h2_matched=h2_picks=h2_binds=0;
    }
    apply_clears(color,depth);
    return 1;
}
