/* Hardware sampler state is independent of the cached texture. */
static GLuint sampler_for(const struct port_sampler *s){
    static GLuint ids[2][2][3][5][5][2];
    int m=s->mip_reads&&s->mip_filter<=2?s->mip_filter:0;
    int u=s->address_u<=4?s->address_u:3,v=s->address_v<=4?s->address_v:3;
    int a=s->mag_filter==D3DTEXF_LINEAR,i=s->min_filter==D3DTEXF_LINEAR;
    int border=s->border==0xffffffffu;
    if(s->format==PORT_SHADOW_FORMAT)m=a=i=0;
    GLuint *name=&ids[i][a][m][u][v][border];
    if(!*name){
        GLint wrap[]={GL_CLAMP_TO_EDGE,GL_REPEAT,GL_MIRRORED_REPEAT,GL_CLAMP_TO_EDGE,GL_CLAMP_TO_EDGE};
        GLint minify[][3]={{GL_NEAREST,GL_NEAREST_MIPMAP_NEAREST,GL_NEAREST_MIPMAP_LINEAR},{GL_LINEAR,GL_LINEAR_MIPMAP_NEAREST,GL_LINEAR_MIPMAP_LINEAR}};
        glGenSamplers(1,name);
        glSamplerParameteri(*name,GL_TEXTURE_MIN_FILTER,minify[i][m]);
        glSamplerParameteri(*name,GL_TEXTURE_MAG_FILTER,a?GL_LINEAR:GL_NEAREST);
        glSamplerParameteri(*name,GL_TEXTURE_WRAP_S,wrap[u]);
        glSamplerParameteri(*name,GL_TEXTURE_WRAP_T,wrap[v]);
        checked("sampler");
    }
    return *name;
}
