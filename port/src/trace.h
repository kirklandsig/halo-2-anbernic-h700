/* A timeline of who works and who waits: H2_TRACE names a file, and each mark
   below goes there as 8 bytes (a shared mapping, so a crash keeps it).
   Without H2_TRACE a mark is one load and a branch. */
#ifndef H2_TRACE_H
#define H2_TRACE_H
#include <stdatomic.h>
#include <stdint.h>

enum h2_mark_kind
{
	MARK_NONE,
	MARK_GAME_SWAP, MARK_GAME_GO,             /* the game ends a picture; the next one begins */
	MARK_GAME_WAIT, MARK_GAME_WAITED,         /* the game waits for the device thread (value: the place) */
	MARK_DEVICE_SLEEP, MARK_DEVICE_WAKE,      /* no recorded call */
	MARK_DEVICE_SWAP, MARK_DEVICE_SWAPPED,    /* the device thread hands a picture on */
	MARK_QUEUE_WAIT, MARK_QUEUE_WAITED,       /* whoever has the port waits for the graphics thread (1 commands, 2 barrier, 3 vertices, 4 window) */
	MARK_GL_SLEEP, MARK_GL_WAKE,              /* no command */
	MARK_GL_VERTICES, MARK_GL_VERTICES_IN,    /* the transform worker is behind */
	MARK_GL_END, MARK_GL_SWAP, MARK_GL_SWAPPED,   /* the picture's last draw is made; eglSwapBuffers; its return */
	MARK_GL_FENCE, MARK_GL_FENCED,            /* the GPU is behind (1 vertices, 2 uniforms, 3 visibility) */
	MARK_WORK_SLEEP, MARK_WORK_WAKE,          /* the transform worker has nothing to do */
	MARK_GPU_DONE,                            /* the GPU finished a picture */
	MARK_GL_PASS,                             /* the graphics thread turns to another target (value: draws so far) */
	MARK_FLIP_HELD,                           /* a finished picture waits for its time */
	MARK_GAME_PACE, MARK_GAME_PACED,          /* the game waits for the time to begin a picture */
	MARK_FLIP, MARK_FLIPPED,                  /* the driver shows a finished picture (its pan call; value: the buffer's row) */
	MARK_GL_UNSHOWN,                          /* a picture the driver will not show */
	MARK_DRIVER_SLEEP, MARK_DRIVER_WAKE,      /* the driver's thread has no call to make */
	MARK_DRIVER_WAIT, MARK_DRIVER_WAITED,     /* the graphics thread waits for it (1 room, 2 an answer, 3 names, 4 bytes) */
	MARK_IOCTL, MARK_IOCTL_DONE,              /* a call of the kernel, most of them the GPU driver's (value: the request's low half) */
	MARK_PLACE,                               /* a test puts the player at its next place */
	MARK_CARD, MARK_CARD_READ,                /* the game waits for a piece of a map (value: KB) */
	/* (kept traces and the tools that read them have these numbers: new kinds go here) */
	MARK_CPU = 64,                            /* + thread: its processor time in 16 us units, at each MARK_GL_SWAPPED */
	MARK_DELAY = 128,                         /* + thread: how long it was ready to run and had no processor (H2_TRACE_DELAY) */
	MARK_READ = 192                           /* + thread: the pages it had to wait for, read from the card (H2_TRACE_FAULTS; only where there were some) */
};

struct h2_mark { uint32_t at; uint16_t kind, value; };   /* at: 3 MHz */
enum { H2_MARKS = 3 << 20 };
extern struct h2_mark *h2_marks;
extern atomic_uint h2_marked;

static inline uint64_t h2_counter(void)
{
	uint32_t low, high;
	__asm__ __volatile__("mrrc p15, 1, %0, %1, c14" : "=r"(low), "=r"(high));
	return (uint64_t)high << 32 | low;
}

static inline void h2_mark(unsigned kind, unsigned value)
{
	struct h2_mark *const marks = h2_marks;
	if (__builtin_expect(marks != 0, 0))
	{
		unsigned const n = atomic_fetch_add_explicit(&h2_marked, 1, memory_order_relaxed);
		if (n < H2_MARKS)
			marks[n] = (struct h2_mark){(uint32_t)(h2_counter() >> 3), (uint16_t)kind, (uint16_t)value};
	}
}

/* At each picture's end, on the graphics thread: every thread's processor time. */
void h2_mark_threads(void);
#endif
