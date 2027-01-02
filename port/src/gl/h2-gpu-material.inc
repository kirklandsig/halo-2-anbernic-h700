/* The graphics thread creates and consults materials, the driver's thread
 * only while that one waits for it (drv_run). The fixed array
 * never moves. Use a few words to select a chain, then compare the entire
 * key, including the less common flags. A collision cannot alias programs. */
enum { MATERIAL_SLOTS=2048 };
static struct Material *most_recent;
static unsigned short heads[MATERIAL_SLOTS],links[NMAT];
_Static_assert(NMAT<65535,"material slots");
static unsigned material_slot(const struct port_shader_key *k){
    unsigned v=k->combiners*131u+k->alpha_function+3u*k->depth+11u*k->fog;
    v^=k->reads*0x85ebca6bu+k->stage_rgb_in[0]*29u+k->stage_alpha_in[0];
    v^=k->stage_rgb_out[0]+k->final_abcd*13u+k->final_efg;
    v+=k->modes[0]*3u+k->modes[1]*37u+k->modes[2]*101u+k->modes[3]*139u+k->first_lane*0x9e3779b1u+k->stipple*0x85ebca77u;
    v^=v>>16;
    return (v*0x9e3779b1u)>>21;
}
static struct Material *known_material(const struct port_shader_key *k){
    if(most_recent&&h2_record_equal(k,&most_recent->key,sizeof(*k)))return most_recent;
    unsigned slot=material_slot(k);
    for(unsigned i=heads[slot];i;i=links[i-1]){
        struct Material *m=materials+(i-1);
        if(m!=most_recent&&h2_record_equal(&m->key,k,sizeof(*k))){
            most_recent=m;
            return m;
        }
    }
    return NULL;
}
static void forget_material(struct Material *m){        /* the last one registered */
    const unsigned id=(unsigned)(m-materials),slot=material_slot(&m->key);
    if(heads[slot]!=id+1)abort();
    heads[slot]=links[id];
    most_recent=NULL;
}
static void register_material(struct Material *m){
    unsigned id=(unsigned)(m-materials);
    unsigned slot=material_slot(&m->key);
    m->pairs=wave_pairs(&m->key);
    links[id]=heads[slot];
    heads[slot]=id+1;
    most_recent=m;
}
