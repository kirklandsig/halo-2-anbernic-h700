#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <limits.h>
#include "quad_indices.h"
#define TEST(expr) do { if (!(expr)) abort(); } while(0)
int main(void){
    unsigned valid=0,cases=0,indices=0;
    TEST(!h700_quad_indices(4,UINT_MAX));
    const uint16_t *table=h700_quad_indices(5712,0);
    TEST(table && table[8567]==5711);
    for(unsigned k=0;k<3;++k)for(unsigned n=0;n<=65536;++n){
        const uint16_t *p=h700_quad_indices(n,k);
        ++cases;
        if(k || n<4 || n>6144 || n%4){TEST(!p);continue;}
        TEST(p==table);
        ++valid;
        for(unsigned j=0;j<n/4*6;++j){
            unsigned anchor=4*(j/6);
            unsigned off=j%6;
            if(off>=3)off=off==3?0:off-2;
            TEST(p[j]==anchor+off && p[j]<n);
            TEST(36864-n+p[j]<UINT16_MAX);
            ++indices;
        }
    }
    TEST(!h700_quad_indices(UINT_MAX-3,0) && valid==1536);
    printf("%u requests, %u valid sizes, %u ordered indices, %zu bytes\n",
        cases,valid,indices,H700_QUAD_ELEMENTS*sizeof(uint16_t));
    return 0;
}
