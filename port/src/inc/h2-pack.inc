/* A block's vertices from the rows of its program straight into the form the GPU reads (104 bytes, h2-gpu-color16.inc): bit by bit
 * what h2_job_block, h2_outside_on and h2_pack_colors make of them one after the other, sixteen at a time. */
struct Packed {
    float place[4];
    uint16_t color[2][4];
    float texture[4][4],fog,point_size;
};
_Static_assert(sizeof(struct Packed)==H2_COLOR_STRIDE&&offsetof(struct Packed,texture)==32&&offsetof(struct Packed,fog)==96,"as h2_pack_colors writes it");

/* what a program does not write is the same in every vertex */
static void packed_rest(struct Packed *v,const struct H2Task *t){
    for(unsigned i=0;i<PORT_PROGRAM_BLOCK;i++,v++){
        for(unsigned k=0;k<2;k++)if(!(t->outputs>>(3+k)&1)){v->color[k][0]=v->color[k][1]=v->color[k][2]=0;v->color[k][3]=0x3c00;}
        for(unsigned k=0;k<4;k++)if(!(t->outputs>>(9+k)&1)){v->texture[k][0]=v->texture[k][1]=v->texture[k][2]=0;v->texture[k][3]=1;}
        v->fog=v->point_size=1;
    }
}
/* one value of four vertices; TO is its place in the first */
static inline void packed_four(float *to,float32x4_t x,float32x4_t y,float32x4_t z,float32x4_t w){
    enum { NEXT=sizeof(struct Packed)/4 };
    const float32x4x2_t a=vtrnq_f32(x,y),b=vtrnq_f32(z,w);
    vst1q_f32(to,vcombine_f32(vget_low_f32(a.val[0]),vget_low_f32(b.val[0])));
    vst1q_f32(to+NEXT,vcombine_f32(vget_low_f32(a.val[1]),vget_low_f32(b.val[1])));
    vst1q_f32(to+2*NEXT,vcombine_f32(vget_high_f32(a.val[0]),vget_high_f32(b.val[0])));
    vst1q_f32(to+3*NEXT,vcombine_f32(vget_high_f32(a.val[1]),vget_high_f32(b.val[1])));
}
/* a part of a colour: from nought to one (what is no number stays), then half as long */
static inline uint16x4_t packed_part(float32x4_t v){
    const float32x4_t one=vdupq_n_f32(1);
    const uint32x4_t above=vcgtq_f32(v,one),below=vcltq_f32(v,vdupq_n_f32(0));
    return vreinterpret_u16_f16(vcvt_f16_f32(vreinterpretq_f32_u32(vbicq_u32(vreinterpretq_u32_f32(vbslq_f32(above,one,v)),below))));
}
/* V: room for a block. Returns the vertices that need the clipper (h2_bad_lanes); WAYS as in h2_outside_on. */
static inline uint32x4_t packed_block(const struct H2Task *t,__m128 (*rows)[PORT_PROGRAM_GROUPS],unsigned take,struct Packed *v,unsigned *ways,unsigned ends){
    const unsigned groups=(take+3)/4,outputs=t->outputs;
    __m128 (*const o)[PORT_PROGRAM_GROUPS]=rows+PORT_ROW_OUTPUT;
    uint32x4_t invalid=vdupq_n_u32(0);
    for(unsigned g=0;g<groups;g++){
        invalid=vorrq_u32(invalid,h2_bad_lanes(o[0][g],o[1][g],o[3][g],take-4*g));
        packed_four(v[4*g].place,o[0][g],o[1][g],o[2][g],o[3][g]);
    }
    if(*ways){
        const float32x4_t least=vdupq_n_f32(-4),right=vdupq_n_f32((float)(ends&65535)+4.f),top=vdupq_n_f32((float)(ends>>16)+4.f);
        const uint32x4_t ids={0,1,2,3};
        uint32x4_t all[5]={vdupq_n_u32(~0u),vdupq_n_u32(~0u),vdupq_n_u32(~0u),vdupq_n_u32(~0u),vdupq_n_u32(~0u)};
        for(unsigned g=0;g<groups;g++){
            const float32x4_t x=o[0][g],y=o[1][g];
            const uint32x4_t none=vcgeq_u32(ids,vdupq_n_u32(take-4*g)),behind=vcltq_f32(o[3][g],vdupq_n_f32(0));
            all[0]=vandq_u32(all[0],vorrq_u32(none,vbicq_u32(vcltq_f32(x,least),behind)));
            all[1]=vandq_u32(all[1],vorrq_u32(none,vbicq_u32(vcgtq_f32(x,right),behind)));
            all[2]=vandq_u32(all[2],vorrq_u32(none,vbicq_u32(vcltq_f32(y,least),behind)));
            all[3]=vandq_u32(all[3],vorrq_u32(none,vbicq_u32(vcgtq_f32(y,top),behind)));
            all[4]=vandq_u32(all[4],vorrq_u32(none,behind));
        }
        unsigned now=0;
        for(unsigned k=0;k<5;k++){
            const uint32x2_t pair=vand_u32(vget_low_u32(all[k]),vget_high_u32(all[k]));
            now|=(vget_lane_u32(pair,0)&vget_lane_u32(pair,1)&1)<<k;
        }
        *ways&=now;
    }
    for(unsigned k=0;k<2;k++)if(outputs>>(3+k)&1){
        __m128 (*const c)[PORT_PROGRAM_GROUPS]=o+4*(3+k);
        for(unsigned g=0;g<groups;g++){
            const uint16x4x2_t a=vtrn_u16(packed_part(c[0][g]),packed_part(c[1][g])),b=vtrn_u16(packed_part(c[2][g]),packed_part(c[3][g]));
            const uint32x2x2_t even=vtrn_u32(vreinterpret_u32_u16(a.val[0]),vreinterpret_u32_u16(b.val[0])),odd=vtrn_u32(vreinterpret_u32_u16(a.val[1]),vreinterpret_u32_u16(b.val[1]));
            vst1_u16(v[4*g].color[k],vreinterpret_u16_u32(even.val[0]));
            vst1_u16(v[4*g+1].color[k],vreinterpret_u16_u32(odd.val[0]));
            vst1_u16(v[4*g+2].color[k],vreinterpret_u16_u32(even.val[1]));
            vst1_u16(v[4*g+3].color[k],vreinterpret_u16_u32(odd.val[1]));
        }
    }
    for(unsigned k=0;k<4;k++)if(outputs>>(9+k)&1){
        __m128 (*const c)[PORT_PROGRAM_GROUPS]=o+4*(9+k);
        for(unsigned g=0;g<groups;g++)packed_four(v[4*g].texture[k],c[0][g],c[1][g],c[2][g],c[3][g]);
    }
    if(t->fog)for(unsigned g=0;g<groups;g++){
        const float32x4_t f=port_fog_ends(o[20][g]);
        vst1q_lane_f32(&v[4*g].fog,f,0);vst1q_lane_f32(&v[4*g+1].fog,f,1);vst1q_lane_f32(&v[4*g+2].fog,f,2);vst1q_lane_f32(&v[4*g+3].fog,f,3);
    }
    if(t->size)for(unsigned g=0;g<groups;g++){
        const float32x4_t f=o[24][g];
        vst1q_lane_f32(&v[4*g].point_size,f,0);vst1q_lane_f32(&v[4*g+1].point_size,f,1);vst1q_lane_f32(&v[4*g+2].point_size,f,2);vst1q_lane_f32(&v[4*g+3].point_size,f,3);
    }
    return invalid;
}
/* (one after the other, as memory that is not cached likes it) */
static inline void packed_out(unsigned char *restrict to,const struct Packed *v,unsigned count){
    const unsigned char *from=(const unsigned char*)v,*const end=from+count*sizeof(*v);
    for(;end-from>=64;from+=64,to+=64){
        const uint8x16x2_t a=vld1q_u8_x2(from),b=vld1q_u8_x2(from+32);
        vst1q_u8_x2(to,a);vst1q_u8_x2(to+32,b);
    }
    for(;from<end;from+=8,to+=8)vst1_u8(to,vld1_u8(from));
}
