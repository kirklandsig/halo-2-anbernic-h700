/* Included before every unit (build.sh): an internal check that fails says where. */
#ifndef H2_WHERE_H
#define H2_WHERE_H
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <stdlib.h>
void h2_abort_at(char const *file, int line) __attribute__((noreturn, cold));
#include "trace.h"
#define abort() h2_abort_at(__FILE_NAME__, __LINE__)
/* a number from the environment (for tests), and what is meant without it */
static inline int h2_number(char const *name, int otherwise)
{
	char const *const v = getenv(name);
	return v && *v ? atoi(v) : otherwise;
}
#endif
