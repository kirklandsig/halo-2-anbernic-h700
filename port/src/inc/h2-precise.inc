/* Reuse matched native programs for the immediate vertex path. The game
 * is free to change any register or constant before the next vertex. */
static inline void h2_single_row(float const inputs[PORT_VERTEX_REGISTERS][4],
                                 struct port_vertex_out *out,int *fog_written,DWORD mask){
    __m128 rows[PORT_ROWS][PORT_PROGRAM_GROUPS] __attribute__((aligned(16)));
    for(unsigned i=0;i<PORT_VERTEX_REGISTERS;++i)if(mask&(1u<<i)){
        for(unsigned j=0;j<4;++j)rows[PORT_ROW_INPUT+4*i+j][0]=_mm_set1_ps(inputs[i][j]);
    }
    h2_exact(0)(rows,1,port_graphics.vertex_constants);
    const int from[7]={0,3,4,9,10,11,12};
    _Static_assert(sizeof(*out)==30*sizeof(float),"vertex layout");
    #pragma clang loop unroll(full)
    for(unsigned i=0;i<7;++i){
        float values[4]={0,0,0,1};
        if(!i || (port_row_shape.outputs&(1u<<from[i]))){
            for(unsigned j=0;j<4;++j){
                const unsigned idx=PORT_ROW_OUTPUT+4*from[i]+j;
                float v;
                memcpy(&v,&rows[idx][0],sizeof(v));
                if(i==1||i==2)v=v<0.f?0.f:v>1.f?1.f:v;
                values[j]=v;
            }
        }
        memcpy((char*)out+i*16,values,16);
    }
    out->fog=1.f;out->point_size=1.f;
    if(port_row_shape.fog)memcpy(&out->fog,&rows[PORT_ROW_OUTPUT+20][0],4);
    if(port_row_shape.size)memcpy(&out->point_size,&rows[PORT_ROW_OUTPUT+24][0],4);
    out->fog=port_fog_end(out->fog);
    *fog_written=port_row_shape.fog;
}
/* The optimizer can change the sign or payload of a NaN. Keep the exact
 * interpreter bit pattern.
 * Test exponent bits as integers to avoid changing the FP status. */
_Static_assert(sizeof(struct port_vertex_out)==30*sizeof(float),"vertex output");
static inline int h2_literal_special(const struct port_vertex_out *out){
    unsigned char const *p=(void const*)out;
    uint32x4_t a=vdupq_n_u32(0),b=a;
    const uint32x4_t exp=vdupq_n_u32(0x7f800000u);
#define H2_EXP(P) vandq_u32(vreinterpretq_u32_u8(vld1q_u8(p+(P)*4)),exp)
    // Last four words overlap the previous two and never touch the next vertex.
    a=vmaxq_u32(H2_EXP(0),H2_EXP(4));
    b=vmaxq_u32(H2_EXP(8),H2_EXP(12));
    a=vmaxq_u32(a,vmaxq_u32(H2_EXP(16),H2_EXP(20)));
    b=vmaxq_u32(b,vmaxq_u32(H2_EXP(24),H2_EXP(26)));
#undef H2_EXP
    uint32x4_t m=vceqq_u32(vmaxq_u32(a,b),exp);
    uint32x2_t fold=vorr_u32(vget_low_u32(m),vget_high_u32(m));
    return vget_lane_u64(vreinterpret_u64_u32(fold),0)!=0;
}
static unsigned h2_single_hits,h2_single_misses,h2_single_checked,h2_single_errors;
static unsigned h2_seen_single[H2_PLANS],h2_skip_single[H2_PLANS];
/* whether the program in use has code that is as good as the interpreter */
static int h2_single_ready(void){
    if(!port_program_four_ready()||!port_program_rows_ready())return 0;
    if(port_row_count<0||port_row_at!=port_program_start)port_program_rows_begin();
    return port_row_code&&port_row_code_mode!=2&&!h2_bad[h2_plan]&&!h2_skip_single[h2_plan]&&h2_exact(0);
}
static int h2_try_single(float const inputs[PORT_VERTEX_REGISTERS][4],struct port_vertex_out *out,int *fog){
    if(!h2_single_ready())return 0;
    unsigned seq=h2_seen_single[h2_plan]++;
    h2_single_row(inputs,out,fog,port_program_four_inputs);
    if(__builtin_expect(h2_literal_special(out),0))port_program_run_steps(inputs,out,fog);
    if(seq<4096 || !(seq&255u)){
        struct port_vertex_out ref;
        int written=0;
        port_program_run_steps(inputs,&ref,&written);
        ++h2_single_checked;
        if(written!=*fog || memcmp(out,&ref,sizeof(ref))){
            ++h2_single_errors;
            fprintf(stderr,"H2SINGLE mismatch plan %d count %u\n",h2_plan,seq);
            unsigned a[30],b[30];
            memcpy(a,out,sizeof(a));memcpy(b,&ref,sizeof(b));
            for(unsigned j=0;j<30;++j)if(a[j]!=b[j])
                fprintf(stderr,"H2COMP plan %u lane %u got %08x want %08x\n",h2_plan,j,a[j],b[j]);
            fprintf(stderr,"H2COMP plan %u fog %d want %d mask %lx\n",h2_plan,*fog,written,port_program_four_inputs);
            h2_skip_single[h2_plan]=1;
            *out=ref;
            *fog=written;
        }
    }
    return 1;
}
