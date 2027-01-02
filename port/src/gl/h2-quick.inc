/* The shader generator follows the console step by step, and the driver's compiler leaves in what is the same for all pixels.
 * For each texture a pixel divided its place by w and then by the texture's size, both ways each: a third to a half of the
 * GPU's time. The fragment text is put differently here. One over the size comes with the constants (uniforms). Nearly all
 * vertex programs leave a place's w at one: a material used with such a one has a text of its own without w (FLAT, a bit
 * for each texture, in the key's first_lane, which GLES has no other use for); in the others one over w is worked out once.
 * A cube texture was six layers of an array, and the pixel worked out which one its direction points at, and where: the
 * texture unit does that itself, and knows how far apart the pixels are at the cube's edges.
 * H2_QUICK=0 leaves it all as it was, 1 does without the texts of their own, 2 without the cubes, 3 without h2-ranges.inc,
 * 4 without quick_places. */
#include <ctype.h>
#include "h2-ranges.inc"
enum { QUICK_ROW=46 };                                  /* of the constants: textures 0 and 1 in the first, 2 and 3 in the next */
static int quick_on(void){
    static int on=-1;
    if(on<0)on=h2_number("H2_QUICK",5);
    return on;
}
static float quick_inverse(unsigned size){return size?1.f/(float)size:1.f;}
/* The textures (a bit each) whose places have nothing to divide by, from the vertices themselves: all w are one, or all zero,
   which counts as one. WS: the first vertex's w of the first texture; a triangle has its three corners CORNER bytes apart. */
static unsigned quick_look(const void *ws,unsigned stride,unsigned count,unsigned corners,unsigned corner){
    unsigned flat=0;
    for(unsigned k=0;k<4;k++){
        const char *const at=(const char *)ws+16*k;
        float first,w;
        unsigned same=1;
        memcpy(&first,at,4);
        if(first!=1&&first!=0)continue;
        for(unsigned i=0;i<count&&same;i++)for(unsigned c=0;c<corners;c++){
            memcpy(&w,at+i*stride+c*corner,4);
            same&=w==first;
        }
        flat|=same<<k;
    }
    return flat;
}
static unsigned quick_wrong;
/* now and then: whether a draw's bits FLAT are true of its first vertices, as the GPU gets them (that memory is slow to read) */
static void quick_check(const struct port_vertex_out *v,unsigned count,unsigned flat){
    static unsigned seen;
    if(!flat||(++seen>256&&seen&1023))return;
    if(count>32)count=32;
    const unsigned offset=mapped_stride==H2_COLOR_STRIDE?h2_color_offset(3):offsetof(struct port_vertex_out,texture);
    const unsigned found=mapped_copy?quick_look(mapped_copy+(v-stream)*mapped_stride+offset+12,mapped_stride,count,1,0):quick_look(&v->texture[0][3],sizeof *v,count,1,0);
    if(!(flat&~found))return;
    quick_wrong=1;
    fprintf(stderr,"H2FLAT wrong: %x, but %x (%u vertices, %u draws looked at); without it from now on\n",flat,found,count,seen);
}
/* the textures (of the draw's bits FLAT) that a material divides by w at all: for the others it needs no second text */
static unsigned quick_flat(const struct port_shader_key *k,unsigned flat){
    unsigned divides=0;
    for(unsigned i=0;i<4;i++)if(k->modes[i]==1||k->modes[i]==2)divides|=1u<<i;
    return quick_on()>1&&!quick_wrong?flat&divides:0;
}
/* TEXT with the cubes looked up by the texture unit; it frees TEXT where it gives another. A lookup reads
     texture(T, vec3(U * .., V * .., A ? (PX ? 0.0 : 1.0) : (B ? (PY ? 2.0 : 3.0) : (PZ ? 4.0 : 5.0))))
   with PX = x >= 0.0 and so on, U = (((..) / M) + 1.0) * 0.5, M = SOME ? .. : 1.0 and SOME = .. > 0.0. */
static char *rewrite103(const char *text,const char *from,const char *to);
static int quick_line(const char *text,const char *start,const char *name,const char *middle,char *line,size_t room){
    char want[80];
    snprintf(want,sizeof want,"%s %s = %s",start,name,middle);
    const char *at=strstr(text,want),*end=at?strchr(at,'\n'):NULL;
    if(!end||(size_t)(end-at)>=room)return 0;
    memcpy(line,at,end-at);line[end-at]=0;
    return 1;
}
static char *quick_cubes(char *text){
    for(const char *at=text;(at=strstr(at,"texture("));){
        char t[24],u[24],p[3][24],line[600],way[3][40],largest[24],some[24],want[100],put[200];
        int used=0;
        const size_t place=at-text;
        ++at;
        if(sscanf(text+place,"texture(%23[_0-9], vec3(%23[_0-9] * %*23[_0-9]._m0[%*u].%*1[xz], %*23[_0-9] * %*23[_0-9]._m0[%*u].%*1[yw], %*23[_0-9] ? (%23[_0-9] ? 0.0 : 1.0) : (%*23[_0-9] ? (%23[_0-9] ? 2.0 : 3.0) : (%23[_0-9] ? 4.0 : 5.0))))%n",
                  t,u,p[0],p[1],p[2],&used)!=5||!used||used>=(int)sizeof line)continue;
        unsigned good=1;
        for(unsigned i=0;i<3&&good;i++)good=quick_line(text,"bool",p[i],"",line,sizeof line)&&sscanf(strchr(line,'=')+1," %39[A-Za-z0-9_.] >= 0.0;",way[i])==1;
        if(!good||!quick_line(text,"highp float",u,"(((",line,sizeof line))continue;
        const char *over=strstr(line,") + 1.0) * 0.5;");
        while(over&&over>line&&over[-1]!=' ')over--;
        if(!over||sscanf(over,"%23[_0-9]) + 1.0) * 0.5;",largest)!=1||!quick_line(text,"highp float",largest,"",line,sizeof line)||
           sscanf(strchr(line,'=')+1," %23[_0-9] ? %*[_0-9] : 1.0;",some)!=1||!quick_line(text,"bool",some,"",line,sizeof line)||!strstr(line," > 0.0;"))continue;
        snprintf(want,sizeof want,"texture(%s,",t);
        const char *first=strstr(text,want);
        if(!first||strstr(first+1,want))continue;       /* (the unit is read somewhere else as well) */
        snprintf(want,sizeof want,"uniform highp sampler2DArray %s;",t);
        if(!strstr(text,want))continue;
        /* one after the other: the direction is some way at all; the lookup; the kind of texture */
        snprintf(put,sizeof put,"bool %s = dot(vec3(%s, %s, %s), vec3(%s, %s, %s)) > 0.0;",some,way[0],way[1],way[2],way[0],way[1],way[2]);
        char *one=rewrite103(text,line,put),*two=NULL,*three=NULL;
        memcpy(line,text+place,used);line[used]=0;
        snprintf(put,sizeof put,"texture(%s, vec3(%s, %s, %s))",t,way[0],way[1],way[2]);
        if(one)two=rewrite103(one,line,put);
        snprintf(put,sizeof put,"uniform highp samplerCube %s;",t);
        if(two)three=rewrite103(two,want,put);
        free(one);free(two);
        if(!three)continue;
        free(text);text=three;
        at=strstr(text,"void main()");
        if(!at)break;
    }
    return text;
}
/* The textures (a bit each) of pairs of signed numbers by which another stage's place is moved: the waves of the water. */
static unsigned wave_pairs(const struct port_shader_key *k){
    unsigned pairs=0;
    for(unsigned i=1;i<4;i++)if(k->modes[i]==6)pairs|=1u<<k->input_textures[i];
    return pairs;
}
/* TEXT with every C ? X : (X / B._m0[N].c) as X * B._m0[R].d, and with every division by a w, however it is used, as one
   by its inverse (_203 -> _203i). PAIRS: wave_pairs. A new one; NULL: as it was. */
static char *quick_text(const char *text,unsigned flat,unsigned pairs){
    const size_t length=strlen(text);
    char *out=quick_on()?malloc(length+4096):NULL,*to=out,w[8][24];
    unsigned ws=0;
    if(!out)return NULL;
    for(const char *at=text;*at;){
        char x[24],again[24],block[24],part;
        unsigned row;
        int used=0;
        if(!strncmp(at," ? ",3)&&sscanf(at," ? %23[A-Za-z0-9_] : (%23[A-Za-z0-9_] / %23[A-Za-z0-9_]._m0[%u].%c)%n",x,again,block,&row,&part,&used)==5&&used&&
           !strcmp(x,again)&&(part=='x'||part=='y')&&(row==30||row==33||row==36||row==39)){
            const unsigned k=(row-30)/3;
            while(to>out&&range_letter(to[-1]))to--;    /* (the condition) */
            to+=sprintf(to,"%s * %s._m0[%u].%c",x,block,QUICK_ROW+k/2,"xyzw"[k%2*2+(part=='y')]);
            at+=used;
            continue;
        }
        if(!strncmp(at,"highp float ",12)&&ws<8&&sscanf(at,"highp float %23[A-Za-z0-9_] = (%23[A-Za-z0-9_].w != 0.0) ? %23[A-Za-z0-9_].w : 1.0;%n",w[ws],x,again,&used)==3&&used&&!strcmp(x,again)){
            unsigned varying=0;
            if(sscanf(x,"h2V%ux",&varying)==1&&varying>=2&&varying<6&&(flat>>(varying-2)&1))
                to+=sprintf(to,"highp float %s = 1.0;\n    highp float %si = 1.0;",w[ws],w[ws]);
            else to+=sprintf(to,"highp float %s = (%s.w != 0.0) ? %s.w : 1.0;\n    highp float %si = 1.0 / %s;",w[ws],x,x,w[ws],w[ws]);
            ++ws;
            at+=used;
            continue;
        }
        if(!strncmp(at," / ",3)){
            unsigned k=0;
            size_t n=0;
            for(;k<ws;k++)if(n=strlen(w[k]),!strncmp(at+3,w[k],n)&&!range_letter(at[3+n]))break;
            if(k<ws){to+=sprintf(to," * %si",w[k]);at+=3+n;continue;}
        }
        *to++=*at++;
    }
    *to=0;
    if(quick_on()>2)out=quick_cubes(out);
    if(quick_on()>3)out=quick_ranges(out,pairs);
    return out;
}
/* how often the name NAME stands in TEXT */
static unsigned quick_times(const char *text,const char *name){
    const size_t n=strlen(name);
    unsigned times=0;
    for(const char *at=text;(at=strstr(at,name));at+=n)times+=(at==text||!range_letter(at[-1]))&&!range_letter(at[n]);
    return times;
}
/* TEXT has "highp float VALUE = NAME.PART * ONE;" once, and ONE is one. */
static int quick_part(const char *text,const char *name,char part,char value[24]){
    char want[48],one[24];
    snprintf(want,sizeof want," = %s.%c * ",name,part);
    const char *const at=strstr(text,want),*start=at;
    if(!at||sscanf(at+strlen(want),"%23[_0-9i];",one)!=1)return 0;
    while(start>text&&range_letter(start[-1]))start--;
    if(at==start||at-start>=24||start-text<12||memcmp(start-12,"highp float ",12))return 0;
    memcpy(value,start,at-start);value[at-start]=0;
    snprintf(want,sizeof want,"highp float %s = 1.0;",one);
    return strstr(text,want)!=NULL;
}
/* A texture's place took a pixel four steps: to get it, a product with one over the texture's size both ways, the lookup. Where it
 * has no w (FLAT) and goes nowhere else, the corners have it multiplied already, and for the GPU the rest is one step.
 * *FRAGMENT gets another text where there is one; returns the vertex text that belongs to it, NULL for VERTEX itself. */
static char *quick_places(const char *vertex,char **fragment,unsigned flat){
    char *v=NULL;
    if(quick_on()<5)return NULL;
    for(unsigned k=0;k<4;k++){
        const char *const text=*fragment,*const before=v?v:vertex,*const parts=k&1?"zw":"xy";
        char name[8],x[24],y[24],a[24],b[24],block[2][24],part[2],in[40],out[40],set[40],lookup[160],put[200];
        unsigned row[2];
        int used=0;
        if(!(flat>>k&1))continue;
        snprintf(name,sizeof name,"h2V%ux",k+2);
        if(quick_times(text,name)!=3||!quick_part(text,name,'x',x)||!quick_part(text,name,'y',y)||quick_times(text,x)!=2||quick_times(text,y)!=2)continue;
        snprintf(lookup,sizeof lookup,"vec2(%s * ",x);
        const char *const at=strstr(text,lookup);
        if(!at||sscanf(at,"vec2(%23[_0-9] * %23[_0-9]._m0[%u].%c, %23[_0-9] * %23[_0-9]._m0[%u].%c)%n",a,block[0],row,part,b,block[1],row+1,part+1,&used)!=8||!used||
           used>=(int)sizeof lookup||strcmp(b,y)||strcmp(block[0],block[1])||row[0]!=QUICK_ROW+k/2||row[1]!=row[0]||part[0]!=parts[0]||part[1]!=parts[1])continue;
        memcpy(lookup,at,used);lookup[used]=0;
        snprintf(in,sizeof in,"in highp vec4 %s;",name);snprintf(out,sizeof out,"out highp vec4 %s;",name);snprintf(set,sizeof set,"%s=h2Attr%u;",name,k+3);
        if(quick_times(before,name)!=2)continue;
        snprintf(put,sizeof put,"in highp vec2 %s;",name);
        char *const f1=rewrite103(text,in,put),*const f2=f1?rewrite103(f1,lookup,name):NULL;
        snprintf(put,sizeof put,"out highp vec2 %s;",name);
        char *const v1=f2?rewrite103(before,out,put):NULL;
        /* (texture 3 has the walls' baked light: h2-gpu-light.inc) */
        if(k==3)snprintf(put,sizeof put,"%s=h2Attr6.xy*planes[%u].%s+(clamp(h2Attr6.xy,0.0,1.0)*h2Rect.xy+h2Rect.zw)*planes[21].w;",name,row[0],parts);
        else snprintf(put,sizeof put,"%s=h2Attr%u.xy*planes[%u].%s;",name,k+3,row[0],parts);
        char *v2=v1?rewrite103(v1,set,put):NULL;
        if(v2&&!strstr(v2,"uniform DepthPlanes")){
            char *const v3=rewrite103(v2,"void main(){","layout(std140,binding=4) uniform DepthPlanes {highp vec4 planes[54];};\nvoid main(){");
            free(v2);v2=v3;
        }
        if(v2&&k==3){
            char *const v3=rewrite103(v2,"void main(){","layout(location=9) in highp vec4 h2Rect;\nvoid main(){");
            free(v2);v2=v3;
        }
        free(f1);free(v1);
        if(!v2){free(f2);continue;}
        free(*fragment);*fragment=f2;
        free(v);v=v2;
    }
    return v;
}
/* the same bits of a split program (table103): its text BODY makes the vertices' places itself */
static unsigned quick_split(const char *body){
    unsigned flat=0;
    for(unsigned k=0;k<4;k++){
        char name[24],last[24],one[48];
        snprintf(name,sizeof name,"tex101_%u=vec4(",k+2);
        const char *at=strstr(body,name);
        if(!at||sscanf(at+strlen(name),"%*[^,],%*[^,],%*[^,],%23[a-z0-9]",last)!=1)continue;
        snprintf(one,sizeof one,"highp float %s=1.0;",last);
        if(strstr(body,one))flat|=1u<<k;
    }
    return quick_on()>1?flat:0;
}
