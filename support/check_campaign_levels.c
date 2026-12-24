/* SPDX-License-Identifier: GPL-3.0-only */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>

int h700_test_levels(void);

int main(void)
{
    static const struct {
        const char *setting;
        int expected;
    } cases[] = {
        {NULL, 1}, {"0", 0}, {"1", 1}, {"", 0}, {"10", 0}, {"1 ", 0},
        {"true", 0}, {"-1", 0}, {"01", 0}, {"1", 1}, {NULL, 1}
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        const char *s = cases[i].setting;
        if ((s ? setenv("H2_TEST_LEVELS", s, 1) : unsetenv("H2_TEST_LEVELS")) != 0) {
            perror("H2_TEST_LEVELS");
            return EXIT_FAILURE;
        }
        if (h700_test_levels() != cases[i].expected) {
            fprintf(stderr, "Unexpected campaign setting in case %zu\n", i);
            return EXIT_FAILURE;
        }
    }
    puts("Campaign settings passed");
    return EXIT_SUCCESS;
}
