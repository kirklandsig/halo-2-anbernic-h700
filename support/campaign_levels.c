/* SPDX-License-Identifier: GPL-3.0-only */
/* Build as C for the host side of the ARM player. */
#include <stdio.h>
#include <stdlib.h>

int h700_test_levels(void)
{
    const char *option = getenv("H2_TEST_LEVELS");
    int on = !option || (option[0] == '1' && option[1] == '\0');
    fprintf(stderr, "H700 solo campaign list %s\n", on ? "all" : "normal");
    return on;
}
