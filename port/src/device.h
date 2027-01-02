/* What device.c and the port's units share. */
#ifndef H2_DEVICE_H
#define H2_DEVICE_H

#include "graphics.h"

/* why the game's thread waited for the device's */
enum
{
	DEVICE_WAIT_SWAP, DEVICE_WAIT_BUSY, DEVICE_WAIT_BLOCK, DEVICE_WAIT_LOCK, DEVICE_WAIT_UNLOCK, DEVICE_WAIT_TEST,
	DEVICE_WAIT_FREE, DEVICE_WAIT_MAKE, DEVICE_WAIT_WORDS, DEVICE_WAIT_CALLBACK, DEVICE_WAIT_FLUSH, DEVICE_WAIT_SURFACE, DEVICE_WAIT_MEMORY,
	DEVICE_WAIT_OTHER, DEVICE_WAIT_USED, DEVICE_WAITS
};
#define DEVICE_REPORT 120   /* pictures between two lines of counts */
struct device_counts
{
	unsigned calls, draws, words, wakes, full, tests_ready;
	unsigned waits[DEVICE_WAITS];
	unsigned long long wait_ns[DEVICE_WAITS], behind[DEVICE_WAITS];
};

/* the game's texture header where HEADER is the device's copy of one, else HEADER */
void const *device_header_of(void const *header);

/* draw.c: words the game wrote into the push buffer; a partial inline vertex dropped; whether index lists of one part
   can go as one draw of up to MOST indices */
void port_push_words(DWORD *word, DWORD *end);
void port_push_vertex_anew(void);
int port_draw_can_group(unsigned most);

/* graphics_device.c: a swap's two halves, the device's and the game's; the exchange of the front and the back buffer, on the
   game's thread too. graphics_target.c: the back buffer as it was when the game asked for the swap being run, NULL for none */
void port_swap_present(void);
void port_swap_pace(void);
void port_flip(void);
extern struct D3DPixelContainer const *port_presented;

/* graphics_visibility.c: a test's result if every count is in, without asking the device */
int port_visibility_counted(DWORD index, UINT *pixels, ULONGLONG *timestamp);
void port_visibility_last(DWORD index, UINT *pixels, ULONGLONG *timestamp);

/* a digest of the index list that is being drawn, by which draw.c knows it again (its address is another one each time); 0 where
   there is none (device.c) */
extern unsigned long long h2_indices_digest;

/* the thread that is in the port's functions now (its thread pointer): the only one that may send the graphics thread
   anything (device.c) */
extern void *volatile h2_port_thread;

/* h2-gpu-queue.inc: D3DResource_IsBusy; SEARCH: asked by the search for room in one of the game's caches, which changes nothing */
int h2_busy(void *resource, int search);

/* h2-gpu-queue.inc: for the thread that records: waits for what the graphics thread was given to read of some memory; for the
   device's: some memory gets new contents */
void h2_memory_wait(void const *memory, size_t bytes);
void h2_memory_changed(void const *memory, size_t bytes);

#endif
