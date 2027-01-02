/* Map the handful of x87 environment operations to VFP. The precision and
   infinity-control fields have no ARM equivalent and are retained per thread. */
#include <fenv.h>
static inline unsigned read_fpscr(void){
    unsigned v;
    __asm__ volatile("vmrs %0, fpscr":"=r"(v));
    return v;
}
static inline void write_fpscr(unsigned v){
    __asm__ volatile("vmsr fpscr, %0"::"r"(v):"memory");
}
static inline unsigned round_control(unsigned v){
    return ((v&1)<<1)|((v&2)>>1);
}
static inline unsigned translate_exceptions(unsigned v) {
    return (v&1u)|((v>>6)&2)|((v&30)<<1);
}
static __thread unsigned precision=0x300;
static unsigned int port_x87_get_control(void){
    unsigned v=read_fpscr();
    return precision|0x40|((~translate_exceptions(v>>8))&63u)|
       (round_control(v>>22)<<10);
}
static void port_x87_set_control(unsigned v) {
    unsigned mask=~v;
    precision=v&0x1300;
    unsigned flags=(mask&1)|((mask&2)<<6)|((mask&60)>>1);
    unsigned state=(read_fpscr() & ~(0x9f00u|(3u<<22)))|
                   (flags<<8)|(round_control(v>>10)<<22);
    write_fpscr(state);
}
static unsigned int port_x87_get_status_and_clear(void){
    unsigned f=read_fpscr();
    write_fpscr(f&~0x9fu);
    return translate_exceptions(f);
}
