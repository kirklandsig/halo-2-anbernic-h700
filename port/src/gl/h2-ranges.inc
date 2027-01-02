/* The console's combiners held every value between -1 and 1 at each of their steps, and the generator writes all these limits
 * down: a hundred clamps and more in a text. Most can't change anything: texels, vertex colours and constants are between
 * zero and one, and so is what they are multiplied to. The driver's compiler doesn't know that and works them out. Here each
 * value's range is followed through the text (every name is given a value once), clamps that do nothing go, and one inside
 * another becomes one. The values stay the same to the last bit. */
#include <math.h>
struct Range { float low,high; };
struct RangeName { char name[32]; struct Range is; };
struct RangeText {
    const char *at;                                     /* what is read, */
    char *to;                                           /* and written: the same but for the clamps */
    struct RangeName *names;
    unsigned count;
    int wrong;                                          /* something here is not known to this reader: leave the line */
    char *limited,*limits;                              /* a clamp that stays: where it starts, and where its limits do, */
    struct Range limit;                                 /* and which; it ends at TO as long as nothing follows */
    char *limited_end;
};
enum { RANGE_NAMES=1024 };
static const struct Range range_any={-INFINITY,INFINITY};
static struct Range range_expression(struct RangeText *r);
static int range_letter(char c){return isalnum((unsigned char)c)||c=='_';}
static void range_space(struct RangeText *r){while(*r->at==' ')*r->to++=*r->at++;}
static int range_sign(struct RangeText *r,const char *sign){
    const size_t n=strlen(sign);
    range_space(r);
    if(strncmp(r->at,sign,n))return 0;
    memcpy(r->to,sign,n);r->to+=n;r->at+=n;
    return 1;
}
static float range_number(struct RangeText *r){         /* a limit of a clamp; not written */
    char *end;
    while(*r->at==' ')r->at++;
    const float v=strtof(r->at,&end);
    if(end==r->at)r->wrong=1;
    r->at=end;
    return v;
}
static int range_limit(char *to,float v){               /* a limit as the generator writes them, or with all its digits */
    int n=sprintf(to,"%.1f",v);
    if(strtof(to,NULL)!=v){n=sprintf(to,"%.9g",v);if(!strpbrk(to,".e"))n+=sprintf(to+n,".0");}
    return n;
}
static struct Range range_name(struct RangeText *r){
    char name[48];
    unsigned n=0,row;
    int used=0;
    char part;
    while(range_letter(r->at[n])&&n<sizeof name-1){name[n]=r->at[n];n++;}
    name[n]=0;
    if(!n||range_letter(r->at[n])){r->wrong=1;return range_any;}
    char *const start=r->to;
    memcpy(r->to,name,n);r->to+=n;r->at+=n;
    if(*r->at=='('){
        *r->to++=*r->at++;
        if(!strcmp(name,"clamp")){
            char *const inside=r->to;
            struct Range x=range_expression(r);
            char *const end=r->to;
            const int nested=r->limited==inside&&r->limited_end==end;
            if(*r->at++!=','){r->wrong=1;return range_any;}
            const float low=range_number(r);
            if(*r->at++!=','){r->wrong=1;return range_any;}
            const float high=range_number(r);
            if(*r->at++!=')'){r->wrong=1;return range_any;}
            if(x.low>=low&&x.high<=high){               /* it changes nothing: (x) */
                memmove(start+1,inside,end-inside);
                *start='(';r->to=start+1+(end-inside);*r->to++=')';
                r->limited=NULL;
                return x;
            }
            struct Range limit={low,high};
            char *limits=end;
            if(nested&&fmaxf(low,r->limit.low)<=fminf(high,r->limit.high)){
                limit=(struct Range){fmaxf(low,r->limit.low),fminf(high,r->limit.high)};
                memmove(start,inside,r->limits-inside);
                limits=start+(r->limits-inside);
            }
            r->limited=start;r->limits=limits;r->limit=limit;
            r->to=limits;
            *r->to++=',';*r->to++=' ';r->to+=range_limit(r->to,limit.low);
            *r->to++=',';*r->to++=' ';r->to+=range_limit(r->to,limit.high);*r->to++=')';
            r->limited_end=r->to;
            return (struct Range){fmaxf(limit.low,fminf(x.low,limit.high)),fminf(limit.high,fmaxf(x.high,limit.low))};
        }
        if(*r->at!=')')do range_expression(r);while(!r->wrong&&range_sign(r,","));
        if(!range_sign(r,")"))r->wrong=1;
        return strcmp(name,"abs")?range_any:(struct Range){0,INFINITY};
    }
    if(sscanf(r->at,"._m0[%u].%c%n",&row,&part,&used)==2&&used){                  /* a constant: the first twenty rows are colours of bytes */
        memcpy(r->to,r->at,used);r->to+=used;r->at+=used;
        return row<20?(struct Range){0,1}:range_any;
    }
    while(*r->at=='.'||*r->at=='['){                    /* a part of it; an index could be anything */
        if(*r->at=='['){r->wrong=1;return range_any;}
        do *r->to++=*r->at++;while(range_letter(*r->at));
    }
    for(unsigned i=0;i<r->count;i++)if(!strcmp(r->names[i].name,name))return r->names[i].is;
    return range_any;
}
static struct Range range_single(struct RangeText *r){
    range_space(r);
    if(*r->at=='('){
        *r->to++=*r->at++;
        const struct Range x=range_expression(r);
        if(!range_sign(r,")"))r->wrong=1;
        return x;
    }
    if(*r->at=='-'||*r->at=='!'){
        const char sign=*r->to++=*r->at++;
        const struct Range x=range_single(r);
        return sign=='-'?(struct Range){-x.high,-x.low}:range_any;
    }
    if(isdigit((unsigned char)*r->at)){
        char *end;
        const float v=strtof(r->at,&end);
        if(*end=='u'||*end=='f')end++;
        memcpy(r->to,r->at,end-r->at);r->to+=end-r->at;r->at=end;
        return (struct Range){v,v};
    }
    return range_name(r);
}
static float range_times(float a,float b){return a==0||b==0?0:a*b;}
static struct Range range_steps(struct RangeText *r,unsigned level){
    static const char *const signs[6][5]={{"||"},{"&&"},{"==","!="},{"<=",">=","<",">"},{"+ ","- "},{"* ","/ "}};
    if(level==6)return range_single(r);
    struct Range a=range_steps(r,level+1);
    for(;!r->wrong;){
        unsigned k=0;
        while(signs[level][k]&&!range_sign(r,signs[level][k]))k++;      /* (spaces are skipped first) */
        if(!signs[level][k])return a;
        const struct Range b=range_steps(r,level+1);
        if(level<4)a=range_any;
        else if(level==4)a=k?(struct Range){a.low-b.high,a.high-b.low}:(struct Range){a.low+b.low,a.high+b.high};
        else if(k)a=range_any;
        else{
            const float p=range_times(a.low,b.low),q=range_times(a.low,b.high),s=range_times(a.high,b.low),t=range_times(a.high,b.high);
            a=(struct Range){fminf(fminf(p,q),fminf(s,t)),fmaxf(fmaxf(p,q),fmaxf(s,t))};
        }
        if(isnan(a.low)||isnan(a.high))a=range_any;
    }
    return a;
}
static struct Range range_expression(struct RangeText *r){
    const struct Range a=range_steps(r,0);
    if(!range_sign(r,"?"))return a;
    const struct Range b=range_expression(r);
    if(!range_sign(r,":")){r->wrong=1;return range_any;}
    const struct Range c=range_expression(r);
    return (struct Range){fminf(b.low,c.low),fmaxf(b.high,c.high)};
}
/* a lookup and nothing else: "texture(...);", or a swizzle of it */
static int range_lookup(const char *at){
    int depth=0;
    if(strncmp(at,"texture(",8))return 0;
    at+=7;
    do{if(*at=='(')depth++;else if(*at==')')depth--;else if(!*at||*at=='\n')return 0;at++;}while(depth);
    if(*at=='.')do at++;while(range_letter(*at));
    return *at==';';
}
/* whether the lookup AT is in one of the textures PAIRS (a bit each), which hold signed numbers */
static int range_signed(const char *text,const char *at,unsigned pairs){
    char name[24],want[64];
    if(!pairs)return 0;
    if(sscanf(at,"texture(%23[_0-9],",name)==1)for(unsigned i=0;i<4;i++){
        snprintf(want,sizeof want,"layout(binding = %u) uniform highp sampler2D %s;",i,name);
        if(strstr(text,want))return pairs>>i&1;
    }
    return 1;
}
/* names that LINE gives a value again: they could be anything from here on */
static void range_again(struct RangeText *r,const char *line,const char *end){
    for(const char *at=line+1;at<end;at++){
        if(*at!='='||at[1]=='='||strchr("=!<>",at[-1]))continue;
        const char *last=at,*first;
        while(last>line&&strchr(" +-*/",last[-1]))last--;
        for(first=last;first>line&&(range_letter(first[-1])||first[-1]=='.'||first[-1]=='['||first[-1]==']');)first--;
        for(last=first;range_letter(*last);)last++;
        for(unsigned i=0;i<r->count;i++)
            if(strlen(r->names[i].name)==(size_t)(last-first)&&!strncmp(r->names[i].name,first,last-first))r->names[i].is=range_any;
    }
}
/* TEXT without the clamps that do nothing; it frees TEXT where it gives another. */
static char *quick_ranges(char *text,unsigned pairs){
    struct RangeText r={.at=text,.names=malloc(RANGE_NAMES*sizeof *r.names)};
    char *const out=malloc(strlen(text)*2+64);           /* (limits are written anew, never longer than twice) */
    if(!out||!r.names||strstr(text,"for (")||strstr(text,"while (")){free(out);free(r.names);return text;}
    for(r.to=out;*r.at;){
        const char *const line=r.at,*const end=line+strcspn(line,"\n");
        char *const back=r.to;
        char type[12],name[32];
        int used=0;
        struct Range is=range_any;
        const char *from=line+strspn(line," ");
        if(!strncmp(from,"highp ",6))from+=6;
        else if(!strncmp(from,"mediump ",8))from+=8;
        if(sscanf(from,"%11[a-z0-9] %31[A-Za-z0-9_] = %n",type,name,&used)==2&&used&&r.count<RANGE_NAMES){
            const int texel=!strcmp(type,"vec4")&&range_lookup(from+used);
            for(unsigned i=0;i<r.count;i++)if(!strcmp(r.names[i].name,name))r.names[i].is=range_any;     /* (another of that name) */
            if(texel)is=(struct Range){range_signed(text,from+used,pairs)?-1:0,1};       /* (the others hold bytes, or depths between zero and one) */
            else if(!strcmp(type,"float")){
                memcpy(r.to,line,from+used-line);r.to+=from+used-line;
                r.at=from+used;r.wrong=0;r.limited=NULL;
                is=range_expression(&r);
                if(r.wrong||r.at!=end-1||*r.at!=';'){is=range_any;r.at=line;r.to=back;}
            }
            snprintf(r.names[r.count].name,sizeof r.names[0].name,"%s",name);r.names[r.count++].is=is;
        }else range_again(&r,line,end);
        memcpy(r.to,r.at,end-r.at);r.to+=end-r.at;r.at=end;
        if(*r.at)*r.to++=*r.at++;
    }
    *r.to=0;
    free(r.names);free(text);
    return out;
}
