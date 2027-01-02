/* The driver's finished programs, kept in the file that H2_PROGRAMS_OWN names: it takes 50 to 700 ms to make one from its text,
 * which froze the picture whenever a mission needed a material for the first time. A program is known by its two texts. The
 * file begins with the driver it is from and is worth nothing to another. The number in its name is to be raised when a
 * record or struct port_shader_key changes.  Driver's thread, but for stored_material and note_want. */
#include <fcntl.h>
#include <stdatomic.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include "h2-material-line.h"
struct ProgramFileHead {char magic[8];uint64_t driver;};
struct ProgramRecord {uint64_t text,sum;uint32_t format,bytes;};   /* the bytes follow, then up to 7 more, so that the next one is aligned */
static struct ProgramFile {const unsigned char *at;size_t bytes;} programs_file;      /* as it was at the start */
static int programs_own=-1;
static unsigned programs_read,programs_written;
/* What the files hold and what was made since, to be found at once: a program by its text, a note by its material. */
static struct Known {uint64_t key;const struct ProgramRecord *record;} *known;
static unsigned known_room,known_count;                 /* the first is a power of two */

static uint64_t text_hash(const char *s,uint64_t h){
    if(!h)h=0xcbf29ce484222325u;
    while(*s)h=(h^(unsigned char)*s++)*0x100000001b3u;
    return h;
}
static size_t record_size(const struct ProgramRecord *r){return sizeof *r+((r->bytes+(size_t)7)&~(size_t)7);}
static const struct ProgramRecord *program_after(const struct ProgramFile *f,size_t *at){
    const size_t left=f->bytes>*at?f->bytes-*at:0;
    const struct ProgramRecord *r=(const struct ProgramRecord*)(const void*)(f->at+*at);
    if(left<sizeof *r||r->bytes>left-sizeof *r||record_size(r)>left)return NULL;
    *at+=record_size(r);
    return r;
}
/* A handheld may be switched off while a record is being written, and the driver is not to be given what is left of it. */
static uint64_t record_sum(const struct ProgramRecord *r){
    const uint64_t *words=(const uint64_t*)(const void*)r;
    uint64_t h=0xcbf29ce484222325u;
    for(size_t i=0,n=record_size(r)/8;i<n;i++)if(words+i!=&r->sum)h=(h^words[i])*0x100000001b3u,h^=h>>32;
    return h;
}
static void known_add(uint64_t key,const struct ProgramRecord *r){
    if(2*known_count>=known_room){
        struct Known *old=known;
        const unsigned room=known_room;
        known=calloc(known_room=room?2*room:4096,sizeof *known);
        if(!known)abort();
        known_count=0;
        for(unsigned i=0;i<room;i++)if(old[i].record)known_add(old[i].key,old[i].record);
        free(old);
    }
    unsigned at=(unsigned)(key^key>>32)&(known_room-1);
    while(known[at].record)at=(at+1)&(known_room-1);
    known[at]=(struct Known){key,r};
    known_count++;
}
/* The records under KEY, one after the other: AT is NULL at first. */
static const struct ProgramRecord *known_next(uint64_t key,const struct Known **at){
    if(!known_room)return NULL;
    unsigned i=*at?(unsigned)(*at-known)+1:(unsigned)(key^key>>32);
    for(;known[i&=known_room-1].record;i++)if(known[i].key==key){*at=known+i;return known[i].record;}
    return NULL;
}
static void record_known(const struct ProgramRecord *r);
static void programs_open(void){
    const struct ProgramFileHead head={"H2PROG2",text_hash((const char*)glGetString(GL_VERSION),text_hash((const char*)glGetString(GL_RENDERER),0))};
    const char *const path=getenv("H2_PROGRAMS_OWN");
    struct stat st;
    size_t at=0;
    void *map=NULL;
    const int fd=path&&*path?open(path,O_RDWR|O_CREAT|O_APPEND|O_CLOEXEC,0644):-1;
    if(fd<0)return;
    /* (one that cannot be looked at now is left alone) */
    if(fstat(fd,&st)||(st.st_size&&(map=mmap(NULL,(size_t)st.st_size,PROT_READ,MAP_PRIVATE,fd,0))==MAP_FAILED)){close(fd);return;}
    if((size_t)st.st_size>=sizeof head&&!memcmp(map,&head,sizeof head)){
        const struct ProgramRecord *r;
        unsigned n=0;
        size_t next=sizeof head;
        programs_file=(struct ProgramFile){map,(size_t)st.st_size};
        mlock(map,(size_t)st.st_size);                  /* (a program is wanted at once, and the card is slow) */
        for(at=next;(r=program_after(&programs_file,&next))&&r->sum==record_sum(r);at=next,n++)record_known(r);
        programs_file.bytes=at;
        fprintf(stderr,"H2PROGRAMS %s: %u, %zu of %zu bytes\n",path,n,at,(size_t)st.st_size);
    }
    /* (what follows a damaged record, or is another driver's, goes) */
    if(ftruncate(fd,(off_t)at)||(!at&&write(fd,&head,sizeof head)!=(ssize_t)sizeof head)){close(fd);return;}
    programs_own=fd;
}
static int program_load(GLuint p,const struct ProgramRecord *r){
    GLint ok=0;
    glProgramBinary(p,r->format,r+1,(GLsizei)r->bytes);
    glGetProgramiv(p,GL_LINK_STATUS,&ok);
    if(glGetError()!=GL_NO_ERROR||!ok)return 0;
    programs_read++;
    return 1;
}
static const struct ProgramRecord *program_known(uint64_t text){
    const struct Known *at=NULL;
    for(const struct ProgramRecord *r;(r=known_next(text,&at));)if(r->format&&r->text==text)return r;
    return NULL;
}
static GLuint program_take(uint64_t text){
    const struct ProgramRecord *r=program_known(text);
    const GLuint p=r?glCreateProgram():0;
    if(p&&program_load(p,r))return p;
    if(p)glDeleteProgram(p);
    return 0;
}
static void program_write(struct ProgramRecord *r){
    r->sum=record_sum(r);
    if(programs_own>=0&&write(programs_own,r,record_size(r))!=(ssize_t)record_size(r)){close(programs_own);programs_own=-1;}
}
static void program_keep(uint64_t text,GLuint program){
    GLint size=0;
    GLsizei got=0;
    GLenum format=0;
    struct ProgramRecord *r;
    if(programs_own<0)return;
    glGetProgramiv(program,GL_PROGRAM_BINARY_LENGTH,&size);
    if(size<=0||!(r=calloc(1,sizeof *r+(size_t)size+8)))return;
    glGetProgramBinary(program,size,&got,&format,r+1);
    if(got>0&&glGetError()==GL_NO_ERROR){
        r->text=text;r->format=format;r->bytes=(uint32_t)got;
        program_write(r);
        programs_written++;
        record_known(r);
    }else free(r);
}

/* Beside the programs: which of them each material has, so that its texts need not be written again (20 ms each) and all
 * materials seen so far are ready before the game begins. Notes are good for as long as nothing that makes the texts
 * changes; of others only the materials are used. */
struct MaterialNote {uint64_t made,text;struct port_shader_key key;uint32_t variant,arrays,inputs;};   /* variant: 0, or 1 + the place in table103 */
static uint64_t notes_made;
extern const char h2_texts[] __attribute__((visibility("hidden")));     /* build.sh: its address is the mark of all code that makes texts */
static uint64_t this_build(void){
    const char *color=getenv("H2_COLOR_MATH"),*fixed=getenv("H2_FIXED_W"),*quick=getenv("H2_QUICK");
    return text_hash(color?color:"\1",text_hash(fixed?fixed:"\1",text_hash(quick?quick:"\1",(uintptr_t)h2_texts)));
}
static const struct MaterialNote *note_of(const struct ProgramRecord *r){
    return !r->format&&r->bytes==sizeof(struct MaterialNote)?(const struct MaterialNote*)(const void*)(r+1):NULL;
}
static const struct MaterialNote *note_after(const struct ProgramFile *f,size_t *at){
    for(const struct ProgramRecord *r;(r=program_after(f,at));)if(note_of(r))return note_of(r);
    return NULL;
}
_Static_assert(sizeof(struct port_shader_key)==4*MATERIAL_WORDS&&offsetof(struct port_shader_key,combiners)==4*MATERIAL_COUNT&&
    offsetof(struct port_shader_key,stage_rgb_in)==4*MATERIAL_RGB_IN&&offsetof(struct port_shader_key,stage_rgb_out)==4*MATERIAL_RGB_OUT&&
    offsetof(struct port_shader_key,stage_alpha_in)==4*MATERIAL_ALPHA_IN&&offsetof(struct port_shader_key,stage_alpha_out)==4*MATERIAL_ALPHA_OUT&&
    offsetof(struct port_shader_key,final_abcd)==4*MATERIAL_FINAL&&offsetof(struct port_shader_key,final_efg)==4*MATERIAL_FINAL+4,"h2-material-line.h");
static uint64_t note_name(const struct port_shader_key *key,unsigned variant,uint64_t made){return material_digest(key,made^variant);}
static void record_known(const struct ProgramRecord *r){
    const struct MaterialNote *n=note_of(r);
    if(r->format)known_add(r->text,r);
    else if(n){
        known_add(note_name(&n->key,n->variant,n->made),r);
        if(n->made&&!n->variant)known_add(material_digest(&n->key,0),r);        /* (for listed_material) */
    }
}
static const struct MaterialNote *note_known(const struct port_shader_key *key,unsigned variant,uint64_t made){
    const struct Known *at=NULL;
    for(const struct ProgramRecord *r;(r=known_next(note_name(key,variant,made),&at));){
        const struct MaterialNote *n=note_of(r);
        if(n&&n->made==made&&n->variant==variant&&!memcmp(&n->key,key,sizeof *key))return n;
    }
    return NULL;
}
/* The program that this build's note of a material names, where the store has it; and the note. */
static const struct ProgramRecord *stored_program(const struct port_shader_key *key,const struct MaterialNote **note){
    const struct MaterialNote *const n=*note=note_known(key,0,notes_made);
    return n?program_known(n->text):NULL;
}
/* The program of a material's VARIANT; *LIGHT: whether that one TAKES_LIGHT. */
static GLuint note_take(struct Material *m,unsigned variant,unsigned *light){
    const struct MaterialNote *n=note_known(&m->key,variant,notes_made);
    const GLuint p=n?program_take(n->text):0;
    if(p&&!variant)m->arrays=n->arrays,m->inputs=n->inputs;
    if(p)*light=n->inputs&TAKES_LIGHT;
    return p;
}
static void note_add(const struct MaterialNote *note){
    struct ProgramRecord *r=calloc(1,sizeof *r+sizeof *note);
    if(!r)return;
    r->text=note->text;r->bytes=sizeof *note;
    memcpy(r+1,note,sizeof *note);
    program_write(r);
    record_known(r);
}
static void note_keep(const struct Material *m,unsigned variant,uint64_t text,unsigned light){
    note_add(&(struct MaterialNote){.made=notes_made,.text=text,.key=m->key,.variant=variant,.arrays=m->arrays,.inputs=(m->inputs&~TAKES_LIGHT)|light});
}
/* One that is to be made at the next start (its MADE is 0, which no build's mark is). */
static void note_want(const struct port_shader_key *key){
    if(!note_known(key,0,0))note_add(&(struct MaterialNote){.key=*key});
}
/* A material of a list (h2-material-line.h): as the store has it, if it was seen before, and otherwise with what it takes of the player's disc. */
static int disc_maps[MATERIAL_MAPS];                    /* these files: 0 before the first use, -1 where there is none */
static int read_map(void *to,unsigned size,unsigned map,unsigned at){
    if(!disc_maps[map])disc_maps[map]=h2_open_map(material_maps[map]);
    return disc_maps[map]>0&&pread(disc_maps[map],to,size,(off_t)at)==(ssize_t)size;
}
static int listed_material(const char *line,struct port_shader_key *key){
    const uint64_t digest=strtoull(line,NULL,16);
    const struct Known *at=NULL;
    uint32_t words[MATERIAL_WORDS];
    for(const struct ProgramRecord *r;(r=known_next(digest,&at));){
        const struct MaterialNote *const n=note_of(r);
        if(n&&!n->variant&&material_digest(&n->key,0)==digest){*key=n->key;return 1;}
    }
    if(!material_of_line(line,words,read_map))return 0;
    memcpy(key,words,sizeof *key);
    return 1;
}
