/* Sleeping on a word of this process, for the rings between the threads. */
#ifndef H2_FUTEX_H
#define H2_FUTEX_H
#include <limits.h>
#include <linux/futex.h>
#include <stdatomic.h>
#include <sys/syscall.h>
#include <unistd.h>

/* while it still has this value */
static inline void h2_nap(atomic_uint *word, unsigned value)
{
	syscall(SYS_futex, word, FUTEX_WAIT_PRIVATE, value, 0, 0, 0);
}

static inline void h2_wake(atomic_uint *word)
{
	syscall(SYS_futex, word, FUTEX_WAKE_PRIVATE, INT_MAX, 0, 0, 0);
}

/* ... or for NS nanoseconds at the longest, less than a second */
static inline void h2_nap_for(atomic_uint *word, unsigned value, long ns)
{
	struct { long s, ns; } const most = {0, ns};
	syscall(SYS_futex, word, FUTEX_WAIT_PRIVATE, value, &most, 0, 0);
}

static inline void h2_relax(void)
{
	__asm__ __volatile__("yield");
}
#endif
