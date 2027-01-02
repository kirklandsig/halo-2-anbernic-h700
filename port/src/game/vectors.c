/* Port of the small vector operations. The guest pointer slots are 32-bit
   in the generated code, including when the native helper has 64-bit pointers. */
#include "h2-native.h"
typedef u32 uint4 __attribute__((vector_size(16)));
static inline void *target(const u32 *p) {
    u32 slot;
    __builtin_memcpy(&slot,p,sizeof(slot));
    return (void *)(__UINTPTR_TYPE__)slot;
}
static inline lanes load4(const void *p) {
    lanes value;
    __builtin_memcpy(&value,p,sizeof(value));
    return value;
}
static inline float load1(const void *p) {
    float f; __builtin_memcpy(&f,p,sizeof f);return f;
}
static inline void store4(u32 *p,lanes value) {
    __builtin_memcpy(target(p),&value,sizeof(value));
}
static inline lanes unpack(const u32 *slot) {
    short data[4];
    __builtin_memcpy(data,target(slot),8);
    return (lanes){data[0],data[1],data[2],data[3]};
}
static inline float hsum(lanes q) {
    return (q[0]+q[2])+(q[1]+q[3]);
}
static inline lanes normalize(lanes q) {
    return q*h2_rsqrt(hsum(q*q));
}
void h2_qblend(u32 *a,u32 *b,float *amount,void *mask,u32 *out) {
    lanes x=load4(target(a)), y=load4(target(b));
    bits dp={.f=hsum(x*y)};
    u32 sign;
    __builtin_memcpy(&sign,mask,4);
    y=(lanes)((uint4)y^(dp.u&sign));
    store4(out,normalize((y-x)*load1(amount)+x));
}
#define shuffle(v,n) __builtin_shufflevector(v,v, ((n)>>0)&3, ((n)>>2)&3, ((n)>>4)&3, ((n)>>6)&3)
void h2_qmul(u32 *a,u32 *b,void *mask1,void *mask2,u32 *out) {
    lanes x=load4(target(a)), y=load4(target(b));
    lanes xyz=shuffle(x,36);
    lanes sum=shuffle(x,255)*y;
    lanes t=shuffle(y,63)*xyz;
    sum+=(lanes)((uint4)t^(uint4)load4(mask1));
    xyz=shuffle(xyz,73);
    t=shuffle(y,82)*xyz;
    sum+=(lanes)((uint4)t^(uint4)load4(mask2));
    store4(out,sum-shuffle(xyz,73)*shuffle(y,137));
}
void h2_unorm(u32 *a,u32 *out) {store4(out,normalize(unpack(a)));}
void h2_unpackblend(u32 *a,u32 *b,u32 *unused,float *one,float *two,u32 *out) {
    (void)unused;
    store4(out,normalize(unpack(a)*load1(one)+unpack(b)*load1(two)));
}
void h2_nlerp(u32 *a,u32 *b,float *amount,u32 *out) {
    lanes x=load4(target(a)),y=load4(target(b));
    store4(out,normalize((y-x)*load1(amount)+x));
}
int h2_dot9(float *out,u32 *a,u32 *b) {
    float *x=target(a),*y=target(b);
    lanes product=load4(x)*load4(y)+load4(x+4)*load4(y+4);
    bits answer={.f=(product[1]+product[3])+(load1(x+8)*load1(y+8)+(product[0]+product[2]))};
    __builtin_memcpy(out,&answer.f,4);
    return (int)answer.u;
}
int h2_distance(u32 *out,u32 *a,u32 *b) {
    float x[3],y[3];
    __builtin_memcpy(x,target(a),12);
    __builtin_memcpy(y,target(b),12);
    float l=x[0]-y[0],m=x[1]-y[1],n=x[2]-y[2];
    float d=(l*l+m*m)+n*n;
    __builtin_memcpy(target(out),&d,4);
    return (int)*out;
}
int h2_down(float *a,float *threshold) {
    float x=load1(a);
    int i=h2_trunc(x);
    return (int)((u32)i - (x!= (float)i && x<load1(threshold)));
}
u64 h2_mul64(float *a,float *b) {
    union {double d; u64 bits;} value={.d=(double)load1(a)*load1(b)};
    return value.bits;
}
