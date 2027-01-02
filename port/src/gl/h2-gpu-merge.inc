/* Join only adjacent draws with the same primitive, pixel uniforms,
 * textures, clip and fixed function state. Preserve restart boundaries for
 * every strip and fan, and for partial triangles. No visibility queries. */
static unsigned merged_draws,merged_runs,mergeable,same_gl,restarted;
static int h2_equal_state(const struct Draw *a,const struct Draw *b){
    struct Draw left=*a,right=*b;
    left.first=left.count=left.indexed=right.first=right.count=right.indexed=0;
    left.low=left.high=right.low=right.high=0;
    return h2_record_equal(&left,&right,sizeof(left));
}
static void h2_join(struct Batch *b){
    if(b->n<2||b->query)return;
    unsigned stop=b->n,kept=0;
    for(unsigned i=0;i<stop;){
        struct Draw first=b->draw[i];
        unsigned j=i+1;
        int contiguous=!first.indexed;
        while(j<stop && h2_equal_state(&first,b->draw+j)){
            ++same_gl;
            if(!h2_record_equal(b->data[i],b->data[j],992))break;
            const struct Draw *prev=b->draw+j-1;
            contiguous &= !b->draw[j].indexed && prev->first+prev->count==b->draw[j].first &&
                (!first.primitive || (first.primitive==GL_TRIANGLES && prev->count%3==0));
            ++j;
        }
        if(j>i+1){
            if(contiguous)first.count=b->draw[j-1].first+b->draw[j-1].count-first.first;
            else if(first.primitive){
                unsigned base=b->elements,low=~0u,high=0;
                for(unsigned k=i;k<j;k++){
                    const struct Draw *d=b->draw+k;
                    const unsigned lo=d->indexed?d->low:d->first,hi=d->indexed?d->high:d->first+d->count-1;
                    if(lo<low)low=lo;
                    if(hi>high)high=hi;
                    if(k>i && (first.primitive!=GL_TRIANGLES||b->draw[k-1].count%3!=0)){
                        b->idx[b->elements++]=UINT16_MAX;
                        restarted++;
                    }
                    if(d->indexed)memcpy(b->idx+b->elements,b->idx+d->first,d->count*sizeof(*b->idx));
                    else for(unsigned l=0;l<d->count;l++)b->idx[b->elements+l]=(uint16_t)(d->first+l);
                    b->elements+=d->count;
                }
                first.first=base;first.indexed=1;first.count=b->elements-base;
                first.low=low;first.high=high;
            }else j=i+1;
        }
        if(j>i+1){merged_draws+=j-i-1;merged_runs++;}
        if(kept!=i)memcpy(b->data[kept],b->data[i],sizeof(b->data[kept]));
        b->draw[kept++]=first;
        i=j;
    }
    mergeable+=stop;
    b->n=kept;
}
