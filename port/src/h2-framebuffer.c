/* Shows a picture without the driver's window, where that can't be had.
 * The caller owns the display for the lifetime of the process.
 * Keep its current mode and pan origin. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <linux/fb.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "pace.h"
enum { WIDEST=2048 };
static int fd=-1, failed;
static unsigned char *fb;
static struct fb_var_screeninfo v;
static struct fb_fix_screeninfo f;
static struct h2_rect at;
static unsigned xmap[WIDEST];
static uint32_t row[WIDEST];
static int state(int good,const char *msg){
    const char *file=getenv("HALO2_PORT_WINDOW_STATE_FILE");
    FILE *out=file?fopen(file,"w"):NULL;
    if(out){fprintf(out,"%s: %s\n",good?"open":"none",msg);fclose(out);}
    fprintf(stderr,"CubeXX window: %s\n",msg);
    if(!good){
        failed=1;
        if(fd>=0){close(fd);fd=-1;}
    }
    return good;
}
static int init(void){
    fd=open("/dev/fb0",O_RDWR|O_CLOEXEC);
    if(fd<0||ioctl(fd,FBIOGET_VSCREENINFO,&v)||ioctl(fd,FBIOGET_FSCREENINFO,&f))return state(0,"framebuffer query failed");
    const uint64_t end=(uint64_t)v.yoffset+v.yres;
    if(!v.xres||v.xres>WIDEST||!v.yres||v.yres>WIDEST||v.xoffset||v.yres_virtual<end||
       v.bits_per_pixel!=32||v.red.offset!=16||v.green.offset!=8||v.blue.offset||
       v.red.length!=8||v.green.length!=8||v.blue.length!=8||f.line_length<4*v.xres||f.line_length&3||
       f.smem_len<end*f.line_length)return state(0,"unexpected mode");
    at=h2_on_panel(v.xres,v.yres);
    fb=mmap(NULL,f.smem_len,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    if(fb==MAP_FAILED)return state(0,"framebuffer map failed");
    for(int x=0;x<at.w;x++)xmap[x]=(x*640+320)/at.w;
    for(unsigned y=0;y<v.yres;y++)for(unsigned x=0;x<v.xres;x++)((uint32_t*)(fb+(v.yoffset+y)*f.line_length))[x]=0xff000000u;
    return state(1,"the picture is copied to the screen");
}
int __real_port_window_present(const void *,unsigned,unsigned,unsigned,unsigned);
extern int h2_displayed(const void *) __attribute__((weak));
int __wrap_port_window_present(const void *frame,unsigned w,unsigned h,unsigned pitch,unsigned format){
    const char *enable=getenv("HALO2_CUBEXX_VIDEO");
    if(!enable||strcmp(enable,"1"))return __real_port_window_present(frame,w,h,pitch,format);
    if(h2_displayed&&h2_displayed(frame)){
        static int reported=0;
        if(!reported++)state(1,"the driver's own window");
        return 1;
    }
    if(failed)return 0;
    if(!frame||((uintptr_t)frame & 3u)||(pitch & 3u)||w!=640||h!=480||pitch<2560||pitch>8192||(format!=0x12&&format!=0x1e))return state(0,"unexpected frame");
    if(!fb&&!init())return 0;
    for(int y=0;y<at.h;y++){
        const uint32_t *in=(const uint32_t *)((const char *)frame+pitch*((y*480+240)/at.h));
        for(int x=0;x<at.w;x++)row[x]=in[xmap[x]]|0xff000000;
        memcpy(fb+(v.yoffset+at.y+y)*f.line_length+4*at.x,row,4*at.w);
    }
    return 1;
}

