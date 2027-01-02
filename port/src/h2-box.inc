/* A mesh outside the picture is known from the box around it: eight corners instead of up to 1536 vertices (a third of
 * all vertices in the menu's city). It needs a program that places a vertex by nothing but its position, as a camera
 * does: w is a sum of the position's parts, x and y are such sums over w. What lies within the box then lies within its
 * corners in the picture too. */
enum { BOX_EVEN, BOX_SUM, BOX_INVERSE, BOX_RATIO, BOX_OTHER };    /* the same for all vertices; a sum; one over the sum .of; a sum over it */
struct BoxValue {unsigned short kind,of;};
static unsigned short box_sums;
static struct BoxValue box_value(unsigned kind,unsigned of){
    return (struct BoxValue){(unsigned short)kind,(unsigned short)(kind==BOX_SUM?++box_sums:of)};
}
static struct BoxValue box_times(struct BoxValue a,struct BoxValue b){
    if(a.kind>b.kind){struct BoxValue c=a;a=b;b=c;}
    if(a.kind==BOX_EVEN)return b.kind==BOX_SUM?box_value(BOX_SUM,0):b.kind==BOX_INVERSE?box_value(BOX_RATIO,b.of):b;
    return a.kind==BOX_SUM&&b.kind==BOX_INVERSE?box_value(BOX_RATIO,b.of):box_value(BOX_OTHER,0);
}
static struct BoxValue box_plus(struct BoxValue a,struct BoxValue b){
    if(a.kind>b.kind){struct BoxValue c=a;a=b;b=c;}
    if(b.kind==BOX_EVEN||b.kind==BOX_OTHER)return b;
    if(b.kind==BOX_SUM)return box_value(BOX_SUM,0);
    return a.kind==BOX_EVEN||(a.kind!=BOX_SUM&&a.of==b.of)?box_value(BOX_RATIO,b.of):box_value(BOX_OTHER,0);
}
/* The current program's steps, on such values instead of numbers: port_program_rows_steps. */
static int box_program(void){
    struct BoxValue row[PORT_ROWS]={{0,0}},address={0,0};
    box_sums=0;
    for(int i=4;i<64;i++)row[PORT_ROW_INPUT+i].kind=BOX_OTHER;
    for(int i=0;i<3;i++)row[PORT_ROW_INPUT+i]=box_value(BOX_SUM,0);      /* (w is 1) */
    for(int k=0;k<port_row_count;k++){
        const struct port_row_step *s=port_row_steps+k;
        struct BoxValue a[4],b[4],c[4],v[4],o[4],d;
        if(s->position)memcpy(row+48,row+PORT_ROW_OUTPUT,4*sizeof *row);
        for(int i=0;i<4;i++)row[PORT_ROW_CONSTANT+i].kind=s->constant==2&&address.kind!=BOX_EVEN?BOX_OTHER:BOX_EVEN;
        for(int i=0;i<4;i++){
            a[i]=row[s->a[i]/PORT_ROW_PLACE(1)];b[i]=row[s->b[i]/PORT_ROW_PLACE(1)];c[i]=row[s->c[i]/PORT_ROW_PLACE(1)];
        }
        d=box_plus(box_plus(box_times(a[0],b[0]),box_times(a[1],b[1])),box_times(a[2],b[2]));
        if(s->vector_op==6)d=box_plus(d,b[3]);
        if(s->vector_op==7)d=box_plus(d,box_times(a[3],b[3]));
        for(int i=0;i<4;i++){
            switch(s->vector_op){
            case 0:case 13:v[i]=box_value(BOX_EVEN,0);break;
            case 1:v[i]=a[i];break;
            case 2:v[i]=box_times(a[i],b[i]);break;
            case 3:v[i]=box_plus(a[i],c[i]);break;
            case 4:v[i]=box_plus(box_times(a[i],b[i]),c[i]);break;
            case 5:case 6:case 7:v[i]=d;break;
            case 8:v[i]=i==0?box_value(BOX_EVEN,0):i==1?box_times(a[1],b[1]):i==2?a[2]:b[3];break;
            default:v[i]=box_value(a[i].kind==BOX_EVEN&&b[i].kind==BOX_EVEN?BOX_EVEN:BOX_OTHER,0);
            }
            switch(s->scalar_op){
            case 1:o[i]=c[i];break;
            case 2:case 3:o[i]=c[0].kind==BOX_SUM?box_value(BOX_INVERSE,c[0].of):box_value(c[0].kind==BOX_EVEN?BOX_EVEN:BOX_OTHER,0);break;
            default:o[i]=box_value((c[0].kind|c[1].kind|c[2].kind|c[3].kind)==BOX_EVEN?BOX_EVEN:BOX_OTHER,0);
            }
        }
        if(s->vector_op==13)address=a[0];
        for(int i=0;i<4;i++)if(s->vector_mask&(8u>>i))row[s->vector_row+i]=v[i];
        for(int i=0;i<4;i++)if(s->scalar_mask&(8u>>i))row[s->scalar_row+i]=o[i];
        for(int i=0;i<4;i++)if(s->output_mask&(8u>>i))row[s->output_row+i]=s->output_from_scalar?o[i]:v[i];
        if(s->position_back)memcpy(row+PORT_ROW_OUTPUT,row+48,4*sizeof *row);
    }
    const struct BoxValue *at=row+PORT_ROW_OUTPUT,w=at[3];
    for(int i=0;i<2;i++)
        if(at[i].kind!=BOX_EVEN&&!(w.kind==BOX_EVEN?at[i].kind==BOX_SUM:w.kind==BOX_SUM&&at[i].kind==BOX_RATIO&&at[i].of==w.of))return 0;
    return w.kind==BOX_SUM||w.kind==BOX_EVEN;
}
/* Its answer for the current plan, worked out once.  Device thread. */
static int box_fits(void){
    static signed char fits[H2_PLANS];                   /* 1 yes, -1 no */
    if(!fits[h2_plan]){
        fits[h2_plan]=box_program()?1:-1;
        fprintf(stderr,"H2BOX program %u: %d\n",h2_plan,fits[h2_plan]>0);
    }
    return fits[h2_plan]>0;
}
static atomic_uint box_wrong;                       /* a mesh was not outside after all: no more boxes, on neither thread */
static void box_failed(const struct H2Task *job){
    if(!atomic_exchange(&box_wrong,1))fprintf(stderr,"H2BOX a mesh of %u vertices is not outside after all; no more boxes\n",job->n);
}
static inline uint32x2_t box_all(uint32x4_t a,uint32x4_t b){          /* whether A holds in all four lanes, and B */
    return vpmin_u32(vpmin_u32(vget_low_u32(a),vget_high_u32(a)),vpmin_u32(vget_low_u32(b),vget_high_u32(b)));
}
/* What h2_outside says of the box's eight corners. ROWS: the caller's own, zeros at first; the inputs after the position stay so.
 * SIDE: the least and the greatest of each part of the position. */
static int box_corners(__m128 rows[PORT_ROWS][PORT_PROGRAM_GROUPS],float side[3][2],port_row_code_run *run,const void *constants,unsigned ends){
    const float32x2_t across=vld1_f32(side[0]),down=vld1_f32(side[1]);
    const float32x4_t zero=vdupq_n_f32(0.f),edge=vdupq_n_f32(-4.f);
    if(!ends)return 0;
    for(int g=0;g<2;g++){
        rows[PORT_ROW_INPUT+0][g]=vcombine_f32(across,across);
        rows[PORT_ROW_INPUT+1][g]=vcombine_f32(vdup_lane_f32(down,0),vdup_lane_f32(down,1));
        rows[PORT_ROW_INPUT+2][g]=vdupq_n_f32(side[2][g]);
        rows[PORT_ROW_INPUT+3][g]=vdupq_n_f32(1.f);
    }
    run(rows,2,constants);
    const __m128 *x=rows[PORT_ROW_OUTPUT],*y=rows[PORT_ROW_OUTPUT+1],*w=rows[PORT_ROW_OUTPUT+3];
    const float32x4_t left=vminq_f32(x[0],x[1]),right=vmaxq_f32(x[0],x[1]),low=vminq_f32(y[0],y[1]),high=vmaxq_f32(y[0],y[1]);
    const float32x4_t near=vminq_f32(w[0],w[1]),far=vmaxq_f32(w[0],w[1]);
    const float32x4_t most=vmaxq_f32(vmaxq_f32(vabsq_f32(left),vabsq_f32(right)),vmaxq_f32(vabsq_f32(low),vabsq_f32(high)));
    /* The vertices' own limits; and beyond 1e18 one over w is cut off, so that it is a ratio no more. A NaN passes none of these. */
    const uint32x4_t fit=vandq_u32(vandq_u32(vcgtq_f32(vminq_f32(vabsq_f32(w[0]),vabsq_f32(w[1])),vdupq_n_f32(1.e-10f)),
        vcltq_f32(vmaxq_f32(vabsq_f32(near),vabsq_f32(far)),vdupq_n_f32(1.e18f))),vcltq_f32(most,vdupq_n_f32(1.e15f)));
    const uint32x2_t behind=box_all(vcltq_f32(far,zero),fit),front=box_all(vcgtq_f32(near,zero),fit);
    const uint32x2_t beside=vorr_u32(box_all(vcltq_f32(right,edge),vcgtq_f32(left,vdupq_n_f32((float)(ends&65535)+4.f))),
        box_all(vcltq_f32(high,edge),vcgtq_f32(low,vdupq_n_f32((float)(ends>>16)+4.f))));
    return (vget_lane_u32(front,1)&(vget_lane_u32(behind,0)|(vget_lane_u32(front,0)&(vget_lane_u32(beside,0)|vget_lane_u32(beside,1)))))!=0;
}
/* Before the vertices of a job for such a program. ROWS: the caller's own, zeros at first. */
static int box_outside(struct H2Task *job,__m128 rows[PORT_ROWS][PORT_PROGRAM_GROUPS]){
    const struct H2PackedRead *f=job->packed.fields;
    float32x4_t low[3],high[3];
    job->packed.decode(&job->packed,0,0,NULL);       /* (lays the streams out, where that is still to come) */
    if(f->reg||f->count!=3)return 0;
    if(f->type==2&&f->stride==12){
        const float *p=(const float*)(const void*)f->first;
        float32x4x3_t v=vld3q_f32(p);
        for(int k=0;k<3;k++)low[k]=high[k]=v.val[k];
        for(unsigned i=4;i<job->n;i+=4){
            __builtin_prefetch((const char*)(p+3*i)+256);
            v=vld3q_f32(p+3*i);
            for(int k=0;k<3;k++)low[k]=vminq_f32(low[k],v.val[k]),high[k]=vmaxq_f32(high[k],v.val[k]);
        }
    }else if(f->type==1&&(f->stride==6||f->stride==8)){
        const int16_t *p=(const int16_t*)(const void*)f->first;
        int16x4_t least[3]={vdup_n_s16(32767),vdup_n_s16(32767),vdup_n_s16(32767)},most[3]={vdup_n_s16(-32768),vdup_n_s16(-32768),vdup_n_s16(-32768)};
        for(unsigned i=0;i<job->n;i+=4){
            int16x4_t v[3];
            __builtin_prefetch((const char*)p+i*f->stride+256);
            if(f->stride==6){const int16x4x3_t t=vld3_s16(p+3*i);v[0]=t.val[0];v[1]=t.val[1];v[2]=t.val[2];}
            else{const int16x4x4_t t=vld4_s16(p+4*i);v[0]=t.val[0];v[1]=t.val[1];v[2]=t.val[2];}
            for(int k=0;k<3;k++)least[k]=vmin_s16(least[k],v[k]),most[k]=vmax_s16(most[k],v[k]);
        }
        for(int k=0;k<3;k++)low[k]=vmulq_n_f32(vcvtq_f32_s32(vmovl_s16(least[k])),1.f/32767.f),high[k]=vmulq_n_f32(vcvtq_f32_s32(vmovl_s16(most[k])),1.f/32767.f);
    }else return 0;
    float side[3][2];
    for(int k=0;k<3;k++){
        float32x2_t a=vpmin_f32(vget_low_f32(low[k]),vget_high_f32(low[k])),b=vpmax_f32(vget_low_f32(high[k]),vget_high_f32(high[k]));
        side[k][0]=vget_lane_f32(vpmin_f32(a,a),0);side[k][1]=vget_lane_f32(vpmax_f32(b,b),0);
    }
    return box_corners(rows,side,job->run,job->constants,*job->bad);
}

/* In some missions two thirds of all draws are outside the picture, eleven vertices each. The worker notes which were,
 * under a mark made of the draw's own data; when such a draw comes again the device's thread looks at its box before it
 * prepares anything, and when that is outside the draw is over. Of these draws every 64th (after 65536 of them every 1024th) goes on as before and the worker
 * looks whether it is outside indeed. */
enum { EARLY_MARKS=16384 };
static atomic_uchar early_known[EARLY_MARKS];       /* (both threads') 0 in the picture, 1 outside, more: outside, but not by its box; not looked at for so long */
static unsigned early_mark,early_expected;          /* of the draw under way (h2_native_task) */
/* Whether the draw h2_early_known was last asked about is over. */
int h2_early_gone(float side[3][2],unsigned ends){
    static unsigned gone;
    static __m128 rows[PORT_ROWS][PORT_PROGRAM_GROUPS] __attribute__((aligned(16)));
    port_row_code_run *const run=h2_plan<SPLITS&&vertex_splits[h2_plan].run?vertex_splits[h2_plan].run:port_row_code;   /* (only the position is wanted) */
    if(!box_fits()||!box_corners(rows,side,run,port_graphics.vertex_constants,ends)){
        atomic_store_explicit(early_known+early_mark,33,memory_order_relaxed);
        return 0;
    }
    ++gone;
    if(gone%(gone<65536?64:1024))return 1;
    early_expected=1;
    return 0;
}
int h2_early_known(unsigned mark){
    if(atomic_load_explicit(&box_wrong,memory_order_relaxed))return 0;
    early_mark=mark%(EARLY_MARKS-1)+1;
    const unsigned known=atomic_load_explicit(early_known+early_mark,memory_order_relaxed);
    if(known>1)atomic_store_explicit(early_known+early_mark,(unsigned char)(known-1),memory_order_relaxed);
    return known==1;
}
void h2_early_over(void){early_mark=early_expected=0;}
/* whoever worked the mesh out */
static void early_note(const struct H2Task *job,unsigned unsafe){
    atomic_uchar *known=early_known+job->mark;
    if(!job->mark)return;
    if(unsafe!=2)atomic_store_explicit(known,0,memory_order_relaxed);
    else if(!atomic_load_explicit(known,memory_order_relaxed))atomic_store_explicit(known,1,memory_order_relaxed);
    if(job->expected&&unsafe!=2)box_failed(job);
}
