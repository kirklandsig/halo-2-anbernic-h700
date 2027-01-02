/* Only the game thread looks up plans. Workers copy their executable
 * and output flags before queueing and never read the table itself. */
struct H2RowPlan {
    DWORD first, count, inputs, temps;
    unsigned which;
    port_row_code_run *run;
    struct port_row_shape shape;
    DWORD words[PORT_PROGRAM_SLOTS][4];
    struct port_row_step steps[PORT_PROGRAM_SLOTS];
};
static struct H2RowPlan h2_row_table[256];         /* (64 had two of the programs of a picture in one place too often) */
static unsigned h2_row_hits,h2_row_miss;
static inline struct H2RowPlan *h2_row_lookup(void){
    DWORD pc=port_program_start,n=port_program_four_steps;
    if(!n || n>PORT_PROGRAM_SLOTS || pc>=PORT_PROGRAM_SLOTS ||
       n>PORT_PROGRAM_SLOTS-pc || pc+n>port_program_loaded ||
       port_program_four!=1 || port_program_four_at!=pc ||
       !port_program_wide || port_row_code_on()!=1)return NULL;
    DWORD (*w)[4]=port_program_memory+pc;
    DWORD tag=n*0x9e3779b1u ^ w[n/2][1] ^ w[0][2] ^ w[n-1][3];
    return &h2_row_table[(tag^(tag>>9)^(tag>>20))&255];
}
static int h2_row_restore(struct H2RowPlan const *p){
    if(!p || !p->run || p->count!=port_program_four_steps ||
       p->first!=port_program_start || p->inputs!=port_program_four_inputs ||
       p->temps!=port_program_four_temporaries ||
       h2_bad[p->which] ||
       memcmp(p->words,port_program_memory+p->first,p->count*sizeof(*p->words)))return 0;
    port_row_shape=p->shape;
    port_row_steps=p->steps;
    port_row_count=(int)p->count;
    port_row_at=p->first;
    port_row_code=p->run;
    h2_plan=p->which;
    return 1;
}
static void h2_row_save(struct H2RowPlan *p){
    if(!p || !port_row_code || h2_bad[h2_plan] ||
       port_row_count!=(int)port_program_four_steps ||
       port_row_at!=port_program_start)return;
    if(port_row_steps!=h2_row_scratch)abort();
    p->which=h2_plan;
    p->first=port_program_start;
    p->inputs=port_program_four_inputs;
    p->temps=port_program_four_temporaries;
    p->count=port_program_four_steps;
    p->shape=port_row_shape;
    memcpy(p->words,port_program_memory+p->first,p->count*sizeof(*p->words));
    memcpy(p->steps,port_row_steps,p->count*sizeof(*p->steps));
    p->run=port_row_code;
}
