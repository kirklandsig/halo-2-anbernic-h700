#include <stdlib.h>
#include <stdio.h>
int h700_test_levels(void) __asm__("h700_test_levels");
int h700_test_levels(void) {
    const char *option=getenv("H2_TEST_LEVELS");
    int on= !option || (option[0]=='1' && !option[1]);
    fprintf(stderr,"H700 solo campaign list %s\n",on?"all":"normal");
    return on;
}
