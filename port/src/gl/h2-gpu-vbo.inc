/* Stream only shader inputs used by the native filtering path. Depth stays
 * full precision. The port's own depth planes keep equality passes aligned. */
enum { VF=34 };
/* Direct and CPU-clipped triangles interleave frequently. Two separate
 * buffers let them share the same submission and uniform block, while
 * keeping the port's native 120-byte records unchanged. */
static GLuint geometry[2],formats[2];
static void format_vertices(void){
    glGenBuffers(2,geometry);
    glGenVertexArrays(2,formats);
    for(int direct=0;direct<=1;direct++){
        glBindVertexArray(formats[direct]);
        glBindBuffer(GL_ARRAY_BUFFER,geometry[direct]);
        unsigned stride=direct?30:VF;
        for(int i=0;i<9;i++){
            int offset=i==8?(direct?27:32):i*4;
            int size=i==8?2:(direct&&i==7)?2:4;
            glEnableVertexAttribArray(i);
            glVertexAttribPointer(i,size,GL_FLOAT,GL_FALSE,stride*sizeof(float),(void*)(uintptr_t)(4*offset));
        }
    }
}
static void pack(const struct port_pixel_state *s,const struct port_triangle *v,unsigned n,float *out){
    for(unsigned k=0;k<n;++k,++v){
        float d[5]={0};
        if(s->depth==1)port_triangle_z_plane(v,s,d);
        else if(s->depth==2)port_triangle_depth_plane(v,d);
        int through=port_triangle_perspective(v)||s->depth==2;
        for(int i=0;i<3;i++,out+=VF){
            float w=through&&v->w[i]>0.f?v->w[i]:1.f;
            out[0]=v->x[i];
            out[1]=v->y[i];
            out[2]=0.f;
            out[3]=w;
            memcpy(out+4,v->color[i],16);
            memcpy(out+8,v->specular[i],16);
            memcpy(out+12,v->texture[i],64);
            memcpy(out+28,d,20);
            out[33]=v->fog[i];
        }
    }
}
