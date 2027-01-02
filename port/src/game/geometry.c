/* Linux/ARM64 port of the remaining color, buffer and transform routines.
   These run with 32-bit addresses stored inside guest stack slots. */
#include "h2-native.h"
static inline void *indirect(const void *p) {
    u32 a;
    __builtin_memcpy(&a,p,4);
    return (void *)(__UINTPTR_TYPE__)a;
}
u32 h2_lerp32(const unsigned char *a,const unsigned char *b,const unsigned char *higha,
              const unsigned char *highb,const float *t,const float *factor,const void *bias) {
    const int weight=(short)h2_nearest(*t * *factor);
    short add[4];
    __builtin_memcpy(add,bias,8);
    u32 out=0;
    for(int i=0;i<4;i++){
        int x=a[i]+256*higha[i],y=b[i]+256*highb[i];
        int d=(short)((y-x)*8);
        int increment=(short)(((d*weight)>>16)+add[i]);
        int v=(short)(x+(increment>>1));
        out|=(u32)(v<0?0:v>255?255:v)<<(i*8);
    }
    return out;
}
u32 h2_color4(u32 *b,u32 *g,u32 *r,u32 *a,u32 *out,const u32 *p,const float *scale) {
    float c[4]; __builtin_memcpy(c,indirect(p),16);
    float s=*scale;
    *b=(u32)h2_product(c[3],s);
    *g=(u32)h2_product(c[2],s);
    *r=(u32)h2_product(c[1],s);
    *a=(u32)h2_product(c[0],s);
    u32 high=*a<<24;
    *out=*b|(*g<<8)|(*r<<16)|high;
    return high;
}
static u32 color(const u32 *p,float s) {
    float c[3]; __builtin_memcpy(c,indirect(p),12);
    return ((u32)h2_product(c[2],s)&255)
          |(((u32)h2_product(c[1],s)&255)<<8)
          |(((u32)h2_product(c[0],s)&255)<<16);
}
u32 h2_rgb(u32 *dst,const u32 *p,const float *s) {
    return *dst=color(p,*s);
}
u32 h2_argb(u32 *dst,const u32 *p,const float *alpha,const float *s) {
    return *dst=color(p,*s)|((u32)h2_product(*alpha,*s)<<24);
}
u32 h2_fold(const u32 *bytes,const u32 *data,unsigned char *init) {
    for(unsigned i=0;i<8;i++)init[i]=(unsigned char)(1u<<i);
    const unsigned char *p=indirect(data);
    u64 acc=0;
    u32 n=*bytes/8;
    if(n&1)__builtin_memcpy(&acc,init,8);
    while(n) {
        u64 q;__builtin_memcpy(&q,p+8*--n,8);
        acc^=q;
    }
    return (u32)acc^(u32)(acc>>32);
}
typedef u32 words __attribute__((vector_size(16)));
void h2_matrix(const u32 *src,const u32 *dst,const float *limit,const float *diag,
               const void *mask,const float *one,const float *last) {
    float data[8],m[13];
    __builtin_memcpy(data,indirect(src),sizeof(data));
    lanes q={data[0],data[1],data[2],data[3]};
    lanes v=q*q;
    float d=(v[0]+v[2])+(v[1]+v[3]);
    if(d>*limit) {
        float inv=h2_rcp(d);
        float u=(inv+inv)-(d*inv)*inv;
        lanes f=q*(u+u);
        lanes x=f*q[0], y=f*q[1], w=f*q[3];
        float zz=f[2]*q[2];
        words flip; __builtin_memcpy(&flip,mask,sizeof flip);
        lanes cross=(lanes){x[1],x[2],x[1],x[2]}+
                    (lanes)((words)(lanes){w[2],w[1],w[2],w[1]}^flip);
        m[1]=(*one-zz)-y[1];
        m[2]=cross[2];m[3]=cross[3];m[4]=cross[0];
        m[5]=(*one-zz)-x[0];
        m[6]=y[2]+w[0];m[7]=cross[1];m[8]=y[2]-w[0];
        m[9]=(*last-x[0])-y[1];
    } else {
        __builtin_memset(m+1,0,36);
        m[1]=m[5]=m[9]=*diag;
    }
    m[0]=data[7];
    __builtin_memcpy(m+10,data+4,12);
    __builtin_memcpy(indirect(dst),m,sizeof m);
}
u32 h2_points(const u32 *matrix,const int *n,const u32 *input,const u32 *output) {
    float m[13];__builtin_memcpy(m,indirect(matrix),52);
    int count=*n;
    if(count<=0)return 0;
    const unsigned char *src=indirect(input);
    unsigned char *dst=indirect(output);
    u32 diff=*output-*input;
    for(int i=1;i<=9;i++)m[i]*=m[0];
    for(int i=0;i<count;i++,src+=12,dst+=12) {
        float p[3],o[3];__builtin_memcpy(p,src,12);
        for(int j=0;j<3;j++)
            o[j]=(p[0]*m[1+j]+p[1]*m[4+j])+(p[2]*m[7+j]+m[10+j]);
        __builtin_memcpy(dst,o,12);
    }
    return diff;
}
u32 h2_compose(const void *left,const void *right,void *dest) {
    float a[13],b[13],out[13];
    __builtin_memcpy(a,left,sizeof a);__builtin_memcpy(b,right,sizeof b);
    out[0]=a[0]*b[0];
    for(int j=0;j<3;j++){
        out[j+10]=((b[10]*a[j+1]+b[11]*a[j+4])+b[12]*a[j+7])*a[0]+a[j+10];
        for(int k=1;k<=7;k+=3)
            out[k+j]=b[k]*a[j+1]+(b[k+1]*a[j+4]+b[k+2]*a[j+7]);
    }
    __builtin_memcpy(dest,out,sizeof out);
    return (u32)(__UINTPTR_TYPE__)dest;
}
