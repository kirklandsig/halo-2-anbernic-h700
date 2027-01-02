/* The baked light. The walls of a level have their light in small textures of their own, one for every few walls, and that was
 * nearly all that kept their draws apart: of 450 in a view over the city 75 are left where the light is in one texture. So copies of
 * those textures lie side by side in a large one, each with its edge texels once more around it, and a draw's vertices have beside them
 * where theirs is (h2Rect, for texture 3: h2-quick.inc). The small textures stay, for the draws of other programs and for the
 * time before the large one has a copy.
 * The driver lets a texture that the GPU may still read be changed only after a wait and a copy of all of it: 5 ms. So there
 * are two large ones in turn, of which one is filled while the other one is drawn with.
 * H2_LIGHT=0: without, 2: every vertex's place is looked at, 3: the log tells each change.  Graphics thread. */
enum { LIGHT_W=2048,LIGHT_H=2048,LIGHT_MOST=512,        /* texels; the most of one texture's side */
       LIGHT_REST=3,                                    /* pictures until the GPU reads a texture no more */
       LIGHT_TEXELS=131072,                             /* how many are decoded for it in a picture */
       LIGHT_WAITING=512,LIGHT_LINES=LIGHT_W/8,LIGHT_NEVER=~0u };
/* in parts of LIGHT_W, both ways */
struct LightRect {uint16_t w,h,x,y;};
_Static_assert(sizeof(struct LightRect)==8&&LIGHT_W%LIGHT_H==0,"h2Rect");
static struct Light {unsigned turn,born,order,looked;struct LightRect at;} lights[NCONTENT];  /* of a content: when it got its place, which content that was, its copy's number, and how many of its draws were looked at (light_check) */
static struct LightCopy {GLuint id;unsigned used,has;} light_copy[2];                  /* the last picture drawn with it; how many of the copies made are in it */
static struct LightWait {unsigned char *pixels;unsigned short x,y,w,h;} light_wait[LIGHT_WAITING];
static unsigned light_turn=1,light_front,light_made,light_gone,light_spent;
static struct LightLine {unsigned short x,y,w;} light_line[LIGHT_LINES];               /* how far down it is taken, from left to right */
static unsigned light_lines;
static struct LightRect *light_ring;                    /* beside each vertex of the stream; NULL: there are no large textures */
static GLuint light_buffer;
static int light_mode;
/* Driver's thread, once. */
static void light_setup(void){
    struct H2Upload ring={0};
    light_mode=h2_number("H2_LIGHT",1);
    if(light_mode<1||quick_on()<5||mapped_stride!=H2_COLOR_STRIDE)return;
    if(param_allocate(&ring,DIRECT_CAPACITY*sizeof *light_ring)){
        glActiveTexture(GL_TEXTURE4);
        for(unsigned i=0;i<2;i++){
            glGenTextures(1,&light_copy[i].id);
            glBindTexture(GL_TEXTURE_2D,light_copy[i].id);tex_defaults(GL_TEXTURE_2D,1);
            glTexStorage2D(GL_TEXTURE_2D,1,GL_RGBA8,LIGHT_W,LIGHT_H);
        }
        if(checked("light")){
            glBindVertexArray(formats[1]);
            glEnableVertexAttribArray(9);
            glVertexAttribFormat(9,4,GL_UNSIGNED_SHORT,GL_FALSE,0);
            glVertexAttribBinding(9,1);
            glBindVertexBuffer(1,ring.name,0,sizeof *light_ring);
            light_buffer=ring.name;light_ring=(struct LightRect*)(void*)ring.data;
            return;
        }
        for(unsigned i=0;i<2;i++)glDeleteTextures(1,&light_copy[i].id);
    }
    if(ring.name)glDeleteBuffers(1,&ring.name);
    while(glGetError()!=GL_NO_ERROR);
}

/* Room for W by H texels, as far up as there is any. */
static int light_room(unsigned w,unsigned h,unsigned *x,unsigned *y){
    unsigned best=~0u,where=0;
    if(!light_lines){light_line[0]=(struct LightLine){0,0,LIGHT_W};light_lines=1;}
    if(light_lines==LIGHT_LINES)return 0;
    for(unsigned i=0;i<light_lines&&light_line[i].x+w<=LIGHT_W;i++){
        unsigned top=0,left=w;
        for(unsigned j=i;;j++){
            if(light_line[j].y>top)top=light_line[j].y;
            if(light_line[j].w>=left)break;
            left-=light_line[j].w;
        }
        if(top+h<=LIGHT_H&&top+h<best){best=top+h;where=i;}
    }
    if(best==~0u)return 0;
    *x=light_line[where].x;*y=best-h;
    memmove(light_line+where+1,light_line+where,(light_lines++-where)*sizeof *light_line);
    light_line[where]=(struct LightLine){(unsigned short)*x,(unsigned short)best,(unsigned short)w};
    for(unsigned i=where+1,end=*x+w;i<light_lines&&light_line[i].x<end;){
        struct LightLine *const l=light_line+i;
        const unsigned cut=end-l->x;
        if(l->w>cut){l->x+=cut;l->w-=cut;break;}
        memmove(l,l+1,(--light_lines-i)*sizeof *l);
    }
    return 1;
}
/* The copies before number UNTIL are needed no more. */
static void light_free(unsigned until){
    for(;light_gone!=until;light_gone++){
        struct LightWait *const t=light_wait+light_gone%LIGHT_WAITING;
        free(t->pixels);t->pixels=NULL;
    }
}
/* All places are given back. (The small textures do until the copies are made again.) */
static void light_anew(void){
    static unsigned last,times;
    if(times&&frame-last<600)return;                    /* (then a view has more than fits) */
    last=frame;
    fprintf(stderr,"H2LIGHT full for the %u. time, %u copies so far\n",++times,light_made);
    light_free(light_made);
    light_copy[0].has=light_copy[1].has=light_made;
    light_lines=0;
    if(++light_turn==LIGHT_NEVER){light_turn=1;memset(lights,0,sizeof lights);}
}
/* A copy of content C, which S describes, is made and waits for its way into the large textures. */
static void light_take(unsigned c,const struct port_sampler *s){
    const unsigned w=s->width,h=s->height;
    unsigned x,y;
    if((light_spent&&light_spent+w*h>LIGHT_TEXELS)||light_made-light_gone==LIGHT_WAITING)return;
    light_spent+=w*h;
    unsigned char *const copy=reserve_pixels((size_t)w*h)?malloc((size_t)4*(w+2)*(h+2)):NULL;
    if(!copy||!palette712(s->bits,s->size,s->pitch,s->palette,1024,s->swizzled,w,h,pixels,(size_t)4*w*h)){free(copy);lights[c]=(struct Light){.turn=LIGHT_NEVER,.born=contents[c].born};return;}
    if(!light_room(w+2,h+2,&x,&y)){free(copy);light_anew();return;}
    for(unsigned row=0;row<h+2;row++){
        const unsigned char *const from=pixels+(size_t)4*w*(row?row>h?h-1:row-1:0);
        unsigned char *const to=copy+(size_t)4*(w+2)*row;
        memcpy(to,from,4);memcpy(to+4,from,(size_t)4*w);memcpy(to+4+4*w,from+4*w-4,4);
    }
    light_wait[light_made%LIGHT_WAITING]=(struct LightWait){copy,(unsigned short)x,(unsigned short)y,(unsigned short)(w+2),(unsigned short)(h+2)};
    enum { DOWN=LIGHT_W/LIGHT_H };
    lights[c]=(struct Light){light_turn,contents[c].born,light_made++,0,{(uint16_t)w,(uint16_t)(h*DOWN),(uint16_t)(x+1),(uint16_t)((y+1)*DOWN)}};
}
/* Where content C, which S describes, is in the large texture that is drawn with; NULL: not there (yet). */
static struct Light *light_of(unsigned c,const struct port_sampler *s){
    struct Light *const l=lights+c;
    if(s->format!=0x0b||!s->palette||s->bytes!=1||s->cube||s->volume||s->linear||(s->mip_reads?s->mip_levels:1)!=1||
       s->address_u!=D3DTADDRESS_CLAMP||s->address_v!=D3DTADDRESS_CLAMP||s->width<8||s->height<8||s->width>LIGHT_MOST||s->height>LIGHT_MOST)return NULL;
    if(l->born==contents[c].born){
        if(l->turn==light_turn)return (int)(light_copy[light_front].has-l->order)>0?l:NULL;
        if(l->turn==LIGHT_NEVER)return NULL;
    }
    light_take(c,s);
    return NULL;
}
/* A picture is complete: the copies made go into the large texture that rested, and it is drawn with from here on. */
static void light_picture(void){
    struct LightCopy *const back=light_copy+!light_front;
    static unsigned pictures;
    light_spent=0;
    if(!light_ring||back->has==light_made||frame-back->used<LIGHT_REST)return;
    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D,back->id);
    for(;back->has!=light_made;back->has++){
        const struct LightWait *const t=light_wait+back->has%LIGHT_WAITING;
        glTexSubImage2D(GL_TEXTURE_2D,0,t->x,t->y,t->w,t->h,GL_RGBA,GL_UNSIGNED_BYTE,t->pixels);
    }
    if(light_copy[light_front].has!=light_made)light_front=!light_front;
    light_free((int)(light_copy[0].has-light_copy[1].has)<0?light_copy[0].has:light_copy[1].has);
    checked("light");
    if(!(pictures++%64)||light_mode==3)fprintf(stderr,"H2LIGHT picture %u: %u copies, %u lines\n",frame,light_made,light_lines);
}
/* The draw of the COUNT vertices from V on has its light at AT. */
static void light_mark(const struct port_vertex_out *v,unsigned count,const struct LightRect *at){
    const size_t first=v-stream;
    uint64_t all;
    if(first>=DIRECT_CAPACITY||count>DIRECT_CAPACITY-first)abort();
    memcpy(&all,at,8);
    uint64_t *const to=(uint64_t*)(void*)(light_ring+first);
    for(unsigned i=0;i<count;i++)to[i]=all;
}
/* All the vertices of a draw with its light in the large texture are on their own small one (a place beside that would be on another wall's,
 * so the vertex shader keeps them in, and that would bend the light). Looked at for the first two draws of a light L, and now and then
 * later, for no more of COUNT then: that memory is slow to read. */
static void light_check(const struct port_vertex_out *v,unsigned count,struct Light *l){
    static unsigned seen,wrong;
    if(light_mode!=2){
        if(l->looked<2)l->looked++;
        else{
            if(++seen&1023)return;
            if(count>32)count=32;
        }
    }
    const unsigned char *at=mapped_copy+(v-stream)*H2_COLOR_STRIDE;
    for(unsigned i=0;i<count;i++,at+=H2_COLOR_STRIDE){
        float x[24];                                    /* two colours, four places (restore103) */
        if(!current103)memcpy(x+20,at+h2_color_offset(3)+48,8);
        else{
            memcpy(x+8,at+h2_color_offset(3),64);
            vst1q_f32(x,vcvt_f32_f16(vreinterpret_f16_u16(vld1_u16((const uint16_t*)(const void*)(at+h2_color_offset(1))))));
            vst1q_f32(x+4,vcvt_f32_f16(vreinterpret_f16_u16(vld1_u16((const uint16_t*)(const void*)(at+h2_color_offset(2))))));
            vertex_rest(&vertex_splits[current103->planPlusOne-1],x,current103->packed);
        }
        if(x[20]>=-.001f&&x[20]<=1.001f&&x[21]>=-.001f&&x[21]<=1.001f)continue;
        if(wrong++<16)fprintf(stderr,"H2LIGHT wrong: vertex %u of %u at %g %g, plan %d; this light stays by itself\n",i,count,x[20],x[21],current103?(int)current103->planPlusOne-1:-1);
        l->turn=LIGHT_NEVER;
        return;
    }
}
