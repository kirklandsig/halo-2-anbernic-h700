/* Each page's uniforms and indices have the same lifetime. Allocate
 * storage once per GL context. Only the GL thread sees these cursors.
 * A fence follows the final draw on a page before that page is recycled. */
enum { H2_PAGES=4,H2_UBLOCK=1024*1024,H2_IBLOCK=512*1024 };
struct H2Cursor { unsigned page,uniforms,indices; };
static struct H2Cursor params_cursor;
static struct H2Upload { GLuint name; unsigned char *data; } param_ubo,param_ibo;
static GLsync param_fence[H2_PAGES];
static unsigned page_waits,page_changes;
static int param_enabled=-1;
static struct H2Cursor param_next(struct H2Cursor prev,unsigned uniforms,unsigned indices){
    if(uniforms>H2_UBLOCK || indices>H2_IBLOCK)abort();
    if(prev.uniforms>H2_UBLOCK-uniforms || prev.indices>H2_IBLOCK-indices){
        prev.page=(prev.page+1)%H2_PAGES;
        prev.uniforms=prev.indices=0;
    }
    prev.uniforms+=uniforms;
    prev.indices+=indices;
    return prev;
}
static int param_allocate(struct H2Upload *obj,unsigned bytes){
    void (*allocate)(GLenum,GLsizeiptr,const void *,GLbitfield)=
        (void*)eglGetProcAddress("glBufferStorageEXT");
    if(!allocate)return 0;
    const GLbitfield flags=GL_MAP_WRITE_BIT|0x40u|0x80u;
    glGenBuffers(1,&obj->name);
    if(!obj->name)return 0;
    glBindBuffer(GL_COPY_WRITE_BUFFER,obj->name);
    allocate(GL_COPY_WRITE_BUFFER,bytes,NULL,flags);
    if(glGetError()!=GL_NO_ERROR)return 0;
    obj->data=glMapBufferRange(GL_COPY_WRITE_BUFFER,0,bytes,flags);
    return glGetError()==GL_NO_ERROR&&obj->data;
}
static void light_setup(void);
static void param_setup(uint32_t a,uint32_t b){
    (void)a;(void)b;
    param_enabled=0;
    if(!mapped_vertices||!getenv("H2_PARAM_STREAM"))return;
    if(!param_allocate(&param_ubo,H2_UBLOCK*H2_PAGES) ||
       !param_allocate(&param_ibo,H2_IBLOCK*H2_PAGES)){
        if(param_ubo.name)glDeleteBuffers(1,&param_ubo.name);
        if(param_ibo.name)glDeleteBuffers(1,&param_ibo.name);
        fprintf(stderr,"H2PARAM no coherent uploads, using transient buffers\n");
        return;
    }
    glBindBuffer(GL_COPY_WRITE_BUFFER,0);
    glBindVertexArray(formats[1]);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,param_ibo.name);
    glEnable(GL_PRIMITIVE_RESTART_FIXED_INDEX);
    param_enabled=1;
    fprintf(stderr,"H2PARAM coherent uniform and index pages %d\n",H2_PAGES);
    light_setup();
}
// Advance the index object only as the four-page cursor wraps. Keep
// every fence. On entering page 3 all four old pages have been waited
// on, so the previous storage can be released without glFinish.
static GLuint prior1334;
/* The next one is made ahead: the graphics thread would wait for it otherwise. */
static struct H2Upload spare1334;
static atomic_int spare_state;                          /* 0 none, 1 asked for, 2 there, 3 there is none to be had */
static void make_spare(uint32_t a,uint32_t b){
    struct H2Upload spare={0};
    int const ok=param_allocate(&spare,H2_IBLOCK*H2_PAGES);
    (void)a;(void)b;
    glBindBuffer(GL_COPY_WRITE_BUFFER,0);
    if(!ok&&spare.name)glDeleteBuffers(1,&spare.name);
    spare1334=spare;
    atomic_store(&spare_state,ok?2:3);
}
static unsigned renewed1334,released1334,failed1334;
static void progress1334(unsigned page,unsigned roll){
    if(page!=roll%H2_PAGES || H2_PAGES!=4)abort();
    if(prior1334 && page==H2_PAGES-1){
        if(prior1334==param_ibo.name)abort();
        glDeleteBuffers(1,&prior1334);
        prior1334=0;
        ++released1334;
    }
    if((roll&31u)==24u){
        atomic_store(&spare_state,1);
        drv_later(make_spare,0,0);
    }
    if(!(roll&31u)){
        if(prior1334 || page || !param_ibo.name || !param_ibo.data)abort();
        if(atomic_load(&spare_state)==1)drv_sync(2);
        if(atomic_load(&spare_state)==2){
            glBindVertexArray(formats[1]);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,spare1334.name);
            checked("index pages");
            prior1334=param_ibo.name;
            param_ibo=spare1334;
            ++renewed1334;
        }else ++failed1334;
        atomic_store(&spare_state,0);
        fprintf(stderr,"H2IBO1334 %u %u %u %u %u\n",roll,renewed1334,released1334,failed1334,page_waits);
    }
    if(released1334+!!prior1334!=renewed1334)abort();
}

/* Pages left since the last end of a pass, a bit each: they get their fence there (seal_due). */
static unsigned param_due;
static void param_seal(void){
    for(unsigned page=0;param_due;++page,param_due>>=1){
        if(!(param_due&1))continue;
        GLsync done=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);
        if(!done)glFinish();
        param_fence[page]=done;
    }
}
static void pass_ends(void){
    if(seal_due)seal_busy();
    if(param_due)param_seal();
}
static void param_stage(const void *values,unsigned ubytes,const void *elements,unsigned ibytes,
                        unsigned *uoffset,unsigned *ioffset){
    unsigned rounded=(ibytes+15u)&~15u;
    struct H2Cursor next=param_next(params_cursor,ubytes,rounded);
    if(next.page!=params_cursor.page){
        param_due|=1u<<params_cursor.page;
        if(param_due>>next.page&1)param_seal();
        if(param_fence[next.page]){
            GLsync safe=param_fence[next.page];
            GLenum rc=glClientWaitSync(safe,0,0);
            if(rc==GL_TIMEOUT_EXPIRED){
                ++page_waits;
                h2_mark(MARK_GL_FENCE,2);
                rc=glClientWaitSync(safe,GL_SYNC_FLUSH_COMMANDS_BIT,1000000000ull);
                h2_mark(MARK_GL_FENCED,2);
            }
            if(rc!=GL_CONDITION_SATISFIED&&rc!=GL_ALREADY_SIGNALED)glFinish();
            glDeleteSync(safe);
            param_fence[next.page]=NULL;
        }
        if((++page_changes&255)==0)
            fprintf(stderr,"H2PARAM pages %u waits %u\n",page_changes,page_waits);
        progress1334(next.page,page_changes);
    }
    *uoffset=next.page*H2_UBLOCK+next.uniforms-ubytes;
    *ioffset=next.page*H2_IBLOCK+next.indices-rounded;
    memcpy(param_ubo.data+*uoffset,values,ubytes);
    if(ibytes)memcpy(param_ibo.data+*ioffset,elements,ibytes);
    params_cursor=next;
}
