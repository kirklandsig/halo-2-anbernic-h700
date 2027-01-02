/* The device's own thread.

   The game's thread records its Direct3D calls in a ring and goes on with the
   game. The device thread runs them in order, as the console's graphics unit
   read the push buffer behind the game. The rules follow upstream's
   graphics_calls.c and graphics_calls_after.c:

   - A recorded call carries every argument the game may change afterwards.
   - What the device reads in the game's memory only when it draws (texture,
     palette, target and stream headers, the vertex layout, the stipple) is
     copied before a draw when it changed. The device only ever sees copies.
   - Vertices, texels and palettes stay where they are. The game asks before it
     writes over them, and such a question waits for the recorded calls that may
     read them: for all of them where nothing better is known.
   - Two pictures can be outstanding. The first call after a swap waits for the
     last but one.
   - One thread of the game records at a time: the last one that drew or set
     something (the game hands the device over under locks of its own). Another
     one may lock or ask about a resource meanwhile. It waits for the draws
     recorded so far and then runs the port's function itself, never while the
     device thread is in one.

   Every call the game makes comes through this file, under the game's name for
   it. The port's own functions have a dev_ prefix (see build.sh).

   H2_DEVICE_THREAD: unset or 1, as above. 0, the game's thread runs each call
   itself. late, a test: nothing runs before the game waits for it. check, a
   test: the same, and a draw's vertices (and parts of its textures) are summed
   when recorded and again when drawn. (Both need H2_AHEAD=5: the screen is further behind.) */

#define _GNU_SOURCE
#include <errno.h>
#include <linux/futex.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#define XXH_INLINE_ALL
#include "xxhash.h"
#include "graphics.h"
#include "device.h"
#include "pace.h"
#include "../runtime/host_memory.h"

/* ---- the ring ---- */

enum { RING = 1u << 20, LARGEST = RING / 4, LOOKS = 2000, BATCH = 32 };
enum { THREAD_OFF, THREAD_ON, THREAD_LATE, THREAD_CHECK };

struct head
{
	void (*run)(void const *call);   /* NULL: the rest of the ring is left empty */
	unsigned bytes;                  /* to the next head */
};
static unsigned char ring[RING] __attribute__((aligned(64)));
static int mode = -1;
static pthread_t device_thread;

/* the game's side */
static void *owner;                  /* the thread that records (its thread pointer) */
static unsigned filled;              /* recorded up to here */
static unsigned known_done;          /* DONE when it was last looked at */
static int swap_out;                 /* a swap is recorded, and nothing after it */
static unsigned room_to;             /* up to here calls are recorded without a question (record) */
static unsigned swapped, swapped_before;   /* recorded up to the end of the last picture, and of the one before it */
static unsigned picture = 1;         /* the one that is being recorded */

static _Alignas(64) atomic_uint shown;    /* the device thread may run up to here */
static _Alignas(64) atomic_uint done;     /* it has run up to here */
static _Alignas(64) atomic_uint asleep;   /* 1: it waits for SHOWN to move, and sleeps on this word */
static atomic_int waiting;                /* how many threads wait for DONE to move */
static pthread_mutex_t running = PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP;   /* held by the thread that is in the port's functions */
static atomic_int ending;

void *volatile h2_port_thread;
static struct device_counts counted;

enum { TESTS = 2048 };
static DWORD tests_recorded[2][TESTS / 32];   /* visibility tests ended in calls the device may not have run yet: of this picture and of the last */
static int any_test_recorded;

static void nap(atomic_uint *word, unsigned value)
{
	syscall(SYS_futex, word, FUTEX_WAIT_PRIVATE, value, NULL, NULL, 0);
}

static void wake(atomic_uint *word)
{
	syscall(SYS_futex, word, FUTEX_WAKE_PRIVATE, 0x7fffffff, NULL, NULL, 0);
}

static inline void relax(void)
{
	__asm__ __volatile__("yield");
}

static inline int reached(unsigned at, unsigned to)
{
	return (int)(at - to) >= 0;
}

static unsigned long long clock_ns(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000000000ull + t.tv_nsec;
}

/* Runs the calls from AT to TO. DONE moves after each call, so the game can
   reuse its bytes. The game sets WAITING before it sleeps and looks at DONE
   once more; the fence here orders the two the other way round. */
static unsigned run_calls(unsigned at, unsigned to)
{
	unsigned count = 0;
	pthread_mutex_lock(&running);
	h2_port_thread = __builtin_thread_pointer();
	while (at != to)
	{
		struct head const *h = (struct head const *)(ring + at % RING);
		unsigned const bytes = h->bytes;
		unsigned char const *const next = ring + (at + bytes) % RING;
		__builtin_prefetch(next);
		__builtin_prefetch(next + 64);
		if (h->run)
			h->run(h + 1);
		at += bytes;
		atomic_store_explicit(&done, at, memory_order_release);
		if (at == to || ++count == BATCH)
		{
			count = 0;
			atomic_thread_fence(memory_order_seq_cst);
			if (atomic_load_explicit(&waiting, memory_order_relaxed))
				wake(&done);
			if (at != to)
			{
				pthread_mutex_unlock(&running);
				pthread_mutex_lock(&running);
				h2_port_thread = __builtin_thread_pointer();
			}
		}
	}
	pthread_mutex_unlock(&running);
	return at;
}

static void *device_main(void *unused)
{
	unsigned at = atomic_load(&done), to;
	(void)unused;
	prctl(PR_SET_NAME, "H2 device", 0, 0, 0);
	for (;;)
	{
		int look = 0;
		while ((to = atomic_load_explicit(&shown, memory_order_acquire)) == at)
		{
			if (atomic_load_explicit(&ending, memory_order_relaxed))
				return NULL;
			if (++look < LOOKS)
			{
				relax();
				continue;
			}
			h2_mark(MARK_DEVICE_SLEEP, 0);
			/* (whoever clears the mark before the nap ends the nap with it: it may be for calls that have run long ago,
			   and with the mark gone nobody would wake this thread for the next ones) */
			atomic_store(&asleep, 1);
			if (atomic_load(&shown) == at && !atomic_load(&ending))
				nap(&asleep, 1);
			h2_mark(MARK_DEVICE_WAKE, 0);
			atomic_store(&asleep, 0);
			look = 0;
		}
		at = run_calls(at, to);
	}
}

/* Lets the device thread see what is recorded up to TO. */
static void show(unsigned to)
{
	if (reached(atomic_load_explicit(&shown, memory_order_relaxed), to))
		return;
	atomic_store_explicit(&shown, to, memory_order_release);
	if (mode == THREAD_OFF)
	{
		run_calls(atomic_load_explicit(&done, memory_order_relaxed), to);
		return;
	}
	atomic_thread_fence(memory_order_seq_cst);
	if (atomic_load_explicit(&asleep, memory_order_relaxed) && atomic_exchange(&asleep, 0))
	{
		counted.wakes++;
		wake(&asleep);
	}
}

static inline void go(void)
{
	if (mode < THREAD_LATE)
		show(filled);
}

static unsigned wait_for(unsigned to)
{
	unsigned at;
	int look;
	for (look = 0; look < LOOKS; look++)
	{
		if (reached(at = atomic_load_explicit(&done, memory_order_acquire), to))
			return at;
		relax();
	}
	port_stop_begin();
	atomic_fetch_add(&waiting, 1);
	while (!reached(at = atomic_load(&done), to))
		nap(&done, at);
	atomic_fetch_sub(&waiting, 1);
	port_stop_end();
	return at;
}

static void run_to(unsigned to)
{
	show(mode < THREAD_LATE ? filled : to);
	known_done = wait_for(to);
}

/* A call from a thread that is not the one recording. */
static void tell_thread(char const *what, void *from)
{
	static atomic_uint told;
	unsigned const n = atomic_fetch_add(&told, 1) + 1;
	char name[32] = "";
	if (n > 64 && (n & (n - 1)))
		return;
	prctl(PR_GET_NAME, name, 0, 0, 0);
	fprintf(stderr, "H2DEVICE thread %ld (%s) %s at %p, call %u of its kind\n", syscall(SYS_gettid), name, what, from, n);
}

static inline int recording(void)
{
	return __builtin_thread_pointer() == owner;
}

static void take_over(void *from)
{
	tell_thread("records", from);
	owner = __builtin_thread_pointer();
	atomic_thread_fence(memory_order_seq_cst);
}

/* Waits until the calls up to TO, the end of one of them in this picture or the last two, have run. */
static void reach(int site, unsigned to)
{
	unsigned long long began;
	if (reached(known_done, to) || reached(known_done = atomic_load_explicit(&done, memory_order_acquire), to))
		return;
	began = clock_ns();
	counted.waits[site]++;
	counted.behind[site] += to - known_done;
	h2_mark(MARK_GAME_WAIT, site);
	run_to(to);
	h2_mark(MARK_GAME_WAITED, site);
	counted.wait_ns[site] += clock_ns() - began;
}

/* The first call of a picture waits until the last but one is drawn: as on the console, whose card may be a picture behind,
   what the game writes anew for every picture it has twice. */
static void catch_up(void)
{
	swap_out = 0;
	reach(DEVICE_WAIT_SWAP, swapped_before);
	if (any_test_recorded)
		memset(tests_recorded[picture & 1], 0, sizeof(tests_recorded[0]));
}

/* Waits until every recorded call has run. The device is then the caller's
   until it records the next one. */
static void finish_at(int site)
{
	swap_out = 0;
	if (any_test_recorded)
	{
		/* (every one of them has run once this returns, and nothing reads the bits before) */
		memset(tests_recorded, 0, sizeof(tests_recorded));
		any_test_recorded = 0;
	}
	reach(site, filled);
}

static void thread_start(void);

static void *place(void (*run)(void const *call), unsigned bytes)
{
	struct head *h;
	if (filled + bytes - known_done > RING)
	{
		known_done = atomic_load_explicit(&done, memory_order_acquire);
		if (filled + bytes - known_done > RING)
		{
			counted.full++;
			h2_mark(MARK_GAME_WAIT, 100);
			show(filled);            /* (the place waited for is in the middle of a call) */
			run_to(filled + LARGEST - RING);
			h2_mark(MARK_GAME_WAITED, 100);
		}
	}
	h = (struct head *)(ring + filled % RING);
	h->run = run;
	h->bytes = bytes;
	filled += bytes;
	return h + 1;
}

static __attribute__((noinline)) void *record_with_care(void (*run)(void const *call), size_t bytes, unsigned need)
{
	unsigned left;
	void *room;
	if (bytes > LARGEST - sizeof(struct head))
		return NULL;
	if (__builtin_expect(mode < 0, 0))
		thread_start();
	if (__builtin_expect(!recording(), 0))
		take_over(__builtin_return_address(0));
	if (swap_out)
		catch_up();
	left = RING - filled % RING;
	if (left < need)
		place(NULL, left);
	counted.calls++;
	room = place(run, need);
	room_to = known_done + RING;
	return room;
}

/* Room in the ring for a call of BYTES; NULL where it is too large. The caller
   fills it before it records another call or lets the device thread go on. */
static inline void *record(void (*run)(void const *call), size_t bytes)
{
	unsigned const need = sizeof(struct head) + (((unsigned)bytes + 7) & ~7u), at = filled % RING;
	struct head *h;
	if (__builtin_expect(bytes > LARGEST - sizeof(struct head) || !reached(room_to, filled + need) || at + need > RING || !recording(), 0))
		return record_with_care(run, bytes, need);
	h = (struct head *)(ring + at);
	h->run = run;
	h->bytes = need;
	filled += need;
	counted.calls++;
	return h + 1;
}

static void thread_start(void)
{
	char const *v = getenv("H2_DEVICE_THREAD");
	mode = v && !strcmp(v, "0") ? THREAD_OFF : v && !strcmp(v, "late") ? THREAD_LATE :
		v && !strcmp(v, "check") ? THREAD_CHECK : THREAD_ON;
	if (mode != THREAD_OFF && pthread_create(&device_thread, NULL, device_main, NULL))
		mode = THREAD_OFF;
	fprintf(stderr, "H2DEVICE mode %d\n", mode);
}

static void thread_stop(void)
{
	if (mode <= THREAD_OFF)
		return;
	finish_at(DEVICE_WAIT_OTHER);
	atomic_store(&ending, 1);
	if (atomic_exchange(&asleep, 0))
		wake(&asleep);
	pthread_join(device_thread, NULL);
	mode = THREAD_OFF;
}

/* ---- names ----
   DEVICE(Name, N): the port's function, and the one the game calls. */

#define DEVICE(name, n) \
	extern __typeof__(name) dev_##name __asm__("dev__" #name "@" #n); \
	__typeof__(name) game_##name __asm__("_" #name "@" #n)

DEVICE(D3DDevice_Begin, 4);
DEVICE(D3DDevice_BeginPush, 4);
DEVICE(D3DDevice_Clear, 24);
DEVICE(D3DDevice_CreatePalette2, 4);
DEVICE(D3DDevice_CreateTexture2, 28);
DEVICE(D3DDevice_DrawIndexedVertices, 12);
DEVICE(D3DDevice_DrawVertices, 12);
DEVICE(D3DDevice_End, 0);
DEVICE(D3DDevice_EndPush, 4);
DEVICE(D3DDevice_EndVisibilityTest, 4);
DEVICE(D3DDevice_FlushVertexCache, 0);
DEVICE(D3DDevice_GetBackBuffer, 12);
DEVICE(D3DDevice_GetBackBuffer2, 4);
DEVICE(D3DDevice_GetDepthStencilSurface, 4);
DEVICE(D3DDevice_GetRenderState, 8);
DEVICE(D3DDevice_GetTextureStageState, 12);
DEVICE(D3DDevice_GetViewport, 4);
DEVICE(D3DDevice_GetVisibilityTestResult, 12);
DEVICE(D3DDevice_InsertCallback, 12);
DEVICE(D3DDevice_IsBusy, 0);
DEVICE(D3DDevice_KickPushBuffer, 0);
DEVICE(D3DDevice_LoadVertexShaderProgram, 8);
DEVICE(D3DDevice_MakeSpace, 0);
DEVICE(D3DDevice_PersistDisplay, 0);
DEVICE(D3DDevice_Release, 0);
DEVICE(D3DDevice_Reset, 4);
DEVICE(D3DDevice_SelectVertexShaderDirect, 8);
DEVICE(D3DDevice_SetBackBufferScale, 8);
DEVICE(D3DDevice_SetDepthClipPlanes, 12);
DEVICE(D3DDevice_SetFlickerFilter, 4);
DEVICE(D3DDevice_SetGammaRamp, 8);
DEVICE(D3DDevice_SetIndices, 8);
DEVICE(D3DDevice_SetPalette, 8);
DEVICE(D3DDevice_SetPixelShader, 4);
DEVICE(D3DDevice_SetPixelShaderProgram, 4);
DEVICE(D3DDevice_SetRenderState, 8);
DEVICE(D3DDevice_SetRenderStateNotInline, 8);
DEVICE(D3DDevice_SetRenderState_Simple, 8);
DEVICE(D3DDevice_SetRenderState_ZEnable, 4);
DEVICE(D3DDevice_SetRenderTarget, 8);
DEVICE(D3DDevice_SetRenderTargetFast, 12);
DEVICE(D3DDevice_SetScissors, 12);
DEVICE(D3DDevice_SetShaderConstantMode, 4);
DEVICE(D3DDevice_SetSoftDisplayFilter, 4);
DEVICE(D3DDevice_SetStipple, 4);
DEVICE(D3DDevice_SetTexture, 8);
DEVICE(D3DDevice_SetTextureStageState, 12);
DEVICE(D3DDevice_SetVertexData2f, 12);
DEVICE(D3DDevice_SetVertexData2s, 12);
DEVICE(D3DDevice_SetVertexData4f, 20);
DEVICE(D3DDevice_SetVertexData4ub, 20);
DEVICE(D3DDevice_SetVertexDataColor, 8);
DEVICE(D3DDevice_SetVertexShaderConstant, 12);
DEVICE(D3DDevice_SetVertexShaderConstantFast, 12);
DEVICE(D3DDevice_SetVertexShaderInputDirect, 12);
DEVICE(D3DDevice_SetVerticalBlankCallback, 4);
DEVICE(D3DDevice_SetViewport, 4);
DEVICE(D3DDevice_Swap, 4);
DEVICE(Direct3D_CreateDevice, 24);
DEVICE(D3DResource_BlockUntilNotBusy, 4);
DEVICE(D3DResource_IsBusy, 4);
DEVICE(D3DResource_Release, 4);
DEVICE(D3DTexture_LockRect, 20);
DEVICE(D3DTexture_UnlockRect, 8);
DEVICE(D3DTexture_GetSurfaceLevel2, 8);
DEVICE(D3DCubeTexture_LockRect, 24);
DEVICE(D3DCubeTexture_UnlockRect, 12);
DEVICE(D3DVolumeTexture_LockBox, 20);
DEVICE(D3DVolumeTexture_UnlockBox, 8);
DEVICE(D3DPalette_Lock2, 8);
DEVICE(D3DPalette_Unlock, 4);
DEVICE(D3DSurface_GetDesc, 8);
DEVICE(D3DSurface_LockRect, 16);
DEVICE(D3DSurface_UnlockRect, 4);

extern void __stdcall dev_BlockOnResource(struct D3DResource *resource)
	__asm__("dev_?BlockOnResource@D3D@@YGXPAUD3DResource@@@Z");
extern void __stdcall dev_FindSurfaceWithinTexture(struct D3DPixelContainer *container, DWORD face, UINT level,
	BYTE **bits, DWORD *pitch, DWORD *width, DWORD *height, DWORD *slice)
	__asm__("dev_?FindSurfaceWithinTexture@PixelJar@D3D@@YGXPAUD3DPixelContainer@@KIPAPAEPAK222@Z");

/* ---- what the device reads only when it draws ---- */

enum
{
	PIECE_TEXTURE,
	PIECE_PALETTE = PIECE_TEXTURE + PORT_TEXTURE_STAGES,
	PIECE_TARGET = PIECE_PALETTE + PORT_TEXTURE_STAGES,
	PIECE_DEPTH,
	PIECE_TABLE,
	PIECE_PATTERN,
	PIECE_STREAM,
	STREAMS = 16,
	PIECES = PIECE_STREAM + STREAMS
};
struct looked
{
	struct D3DBaseTexture textures[PORT_TEXTURE_STAGES];
	struct D3DPalette palettes[PORT_TEXTURE_STAGES];
	struct D3DPixelContainer target, depth;
	DWORD table[PORT_VERTEX_REGISTERS][4];
	DWORD pattern[32];
	struct D3DResource streams[STREAMS];
};
#define PIECE(member) { offsetof(struct looked, member), sizeof(((struct looked *)0)->member) }
#define PIECE4(member, i) PIECE(member[i]), PIECE(member[i + 1]), PIECE(member[i + 2]), PIECE(member[i + 3])
static struct { unsigned short at, bytes; } const pieces[PIECES] = {
	PIECE4(textures, 0), PIECE4(palettes, 0), PIECE(target), PIECE(depth), PIECE(table), PIECE(pattern),
	PIECE4(streams, 0), PIECE4(streams, 4), PIECE4(streams, 8), PIECE4(streams, 12)
};

extern struct D3DResource *decal_vertices __asm__("?g_509444@@3PAUD3DResource@@A");    /* the game's: where all decals have theirs */
static int from_decals;                   /* the streams set now read them */
static unsigned decals_drawn;             /* recorded up to the last draw that does */
static DWORD game_streams[STREAMS][3];    /* the last draw's streams, as the game gave them (for the check) */
static void const *original[PIECES];      /* the game's addresses, NULL where it has set none */
static unsigned stream_count;             /* how many of the last draw's streams have a header */
static struct looked sent;                /* the pieces as they were sent last */
static struct looked copies;              /* the device's */
static void const *device_header[PORT_TEXTURE_STAGES];   /* the game's texture headers that copies.textures stand for */

static void *copy_of(unsigned piece, void const *header)
{
	return header ? (unsigned char *)&copies + pieces[piece].at : NULL;
}

void const *device_header_of(void const *header)
{
	size_t const at = (uintptr_t)header - (uintptr_t)copies.textures;
	return at < sizeof(copies.textures) ? device_header[at / sizeof(copies.textures[0])] : header;
}

struct call_piece { unsigned piece; unsigned char words[]; };
static void run_piece(void const *at)
{
	struct call_piece const *c = at;
	memcpy((unsigned char *)&copies + pieces[c->piece].at, c->words, pieces[c->piece].bytes);
}

/* the floating-point control word without its status flags */
#define FPSCR_CONTROL 0x07f79f00u
static unsigned rounding_sent = ~0u;
static void run_rounding(void const *at)
{
	__builtin_arm_set_fpscr(*(unsigned const *)at);
}

/* the game's own view of the device's tables (it reads these by name), and what the device was sent */
DWORD game_render[PORT_RENDER_STATE_COUNT] __asm__("game_D3D__RenderState");
DWORD game_stage[PORT_TEXTURE_STAGES][32] __asm__("game_D3D__TextureState");
DWORD game_dirty __asm__("game_D3D__DirtyFlags");
static DWORD sent_render[PORT_RENDER_STATE_COUNT], sent_stage[PORT_TEXTURE_STAGES][32];
static D3DVIEWPORT8 game_viewport;

struct call_state { DWORD state, value; };
static void run_state(void const *at)
{
	struct call_state const *c = at;
	dev_D3DDevice_SetRenderState((D3DRENDERSTATETYPE)c->state, c->value);
}
struct call_stage { DWORD stage, state, value; };
static void run_stage(void const *at)
{
	struct call_stage const *c = at;
	dev_D3DDevice_SetTextureStageState(c->stage, (D3DTEXTURESTAGESTATETYPE)c->state, c->value);
}

/* The pixel program's constants and the final combiner's are states too, which
   a new program sets as well: an equal value still has to go on. */
static inline int state_is_constant(DWORD state)
{
	return (state >= 10 && state < 26) || state == D3DRS_PSFINALCOMBINERCONSTANT0 ||
		state == D3DRS_PSFINALCOMBINERCONSTANT1;
}

static inline void words(void);

static void send_state(DWORD state, DWORD value)
{
	struct call_state *c;
	if (state >= PORT_RENDER_STATE_COUNT)
		return;
	words();   /* (what the game wrote to the push buffer before is drawn with the old value) */
	game_render[state] = value;
	if (sent_render[state] == value && !state_is_constant(state))
		return;
	sent_render[state] = value;
	c = record(run_state, sizeof(*c));
	c->state = state;
	c->value = value;
}

static void send_stage(DWORD stage, DWORD state, DWORD value)
{
	struct call_stage *c;
	if (stage >= PORT_TEXTURE_STAGES || state >= 32)
		return;
	words();
	game_stage[stage][state] = value;
	if (sent_stage[stage][state] == value)
		return;
	sent_stage[stage][state] = value;
	c = record(run_stage, sizeof(*c));
	c->stage = stage;
	c->state = state;
	c->value = value;
}

/* one of the game's functions (function_4fe20) writes the tables itself */
static void send_written_states(void)
{
	unsigned i, k;
	game_dirty = 0;
	for (i = 0; i < PORT_RENDER_STATE_COUNT; i++)
		if (game_render[i] != sent_render[i])
			send_state(i, game_render[i]);
	for (i = 0; i < PORT_TEXTURE_STAGES; i++)
		for (k = 0; k < 32; k++)
			if (game_stage[i][k] != sent_stage[i][k])
				send_stage(i, k, game_stage[i][k]);
}

static inline __attribute__((always_inline)) int differ(void const *a, void const *b, unsigned bytes)
{
	DWORD const *x = a, *y = b;
	DWORD d = 0;
	unsigned i;
	for (i = 0; i < bytes / 4; i++)
		d |= x[i] ^ y[i];
	return d != 0;
}

/* The textures of the game's cache (a header in each record of its pool), and the picture in which a draw had each of them
   set last. The last place stands for all other textures. */
enum { CACHED = 512, CACHED_HEADER = 0x14 };
extern struct { char name[32]; int capacity, stride; char more[0x44 - 0x28]; unsigned char *records; } *texture_records
	__asm__("?g_4e6454@@3PAUs_record_pool@@A");
static unsigned used_in[CACHED + 1];
static unsigned *used[PORT_TEXTURE_STAGES] = { used_in + CACHED, used_in + CACHED, used_in + CACHED, used_in + CACHED };
_Static_assert(PORT_TEXTURE_STAGES == 4, "one place a stage");

static unsigned *use_of(void const *header)
{
	size_t at;
	if (!texture_records || !header || texture_records->capacity > CACHED || texture_records->stride <= CACHED_HEADER)
		return used_in + CACHED;
	at = (size_t)header - (size_t)texture_records->records - CACHED_HEADER;
	if (at >= (size_t)texture_records->capacity * texture_records->stride || at % texture_records->stride)
		return used_in + CACHED;
	return used_in + at / texture_records->stride;
}

static inline __attribute__((always_inline)) void look_at(unsigned piece, unsigned bytes)
{
	void const *const header = original[piece];
	unsigned char *const last = (unsigned char *)&sent + pieces[piece].at;
	struct call_piece *c;
	if (!header || !differ(last, header, bytes))
		return;
	memcpy(last, header, bytes);
	c = record(run_piece, sizeof(*c) + bytes);
	c->piece = piece;
	memcpy(c->words, last, bytes);
}

static void look(void)
{
	unsigned i;
	unsigned const rounding = __builtin_arm_get_fpscr() & FPSCR_CONTROL;
	if (rounding != rounding_sent)
	{
		rounding_sent = rounding;
		*(unsigned *)record(run_rounding, sizeof(rounding)) = rounding;
	}
	for (i = 0; i < PORT_TEXTURE_STAGES; i++)
	{
		*used[i] = picture;
		look_at(PIECE_TEXTURE + i, sizeof(sent.textures[0]));
		look_at(PIECE_PALETTE + i, sizeof(sent.palettes[0]));
	}
	look_at(PIECE_TARGET, sizeof(sent.target));
	look_at(PIECE_DEPTH, sizeof(sent.depth));
	look_at(PIECE_TABLE, sizeof(sent.table));
	if (game_render[D3DRS_STIPPLEENABLE])
		look_at(PIECE_PATTERN, sizeof(sent.pattern));
	for (i = 0; i < stream_count; i++)
		look_at(PIECE_STREAM + i, sizeof(sent.streams[0]));
}

/* Before the device is made or reset it gets the game's headers back. */
static void give_back(void)
{
	port_graphics.render_target = (struct D3DSurface *)original[PIECE_TARGET];
	port_graphics.depth_target = (struct D3DSurface *)original[PIECE_DEPTH];
}

/* And after: what it set itself becomes the game's, and it gets the copies. */
static void adopt(void)
{
	unsigned i;
	original[PIECE_TARGET] = port_graphics.render_target;
	original[PIECE_DEPTH] = port_graphics.depth_target;
	port_graphics.render_target = copy_of(PIECE_TARGET, original[PIECE_TARGET]);
	port_graphics.depth_target = copy_of(PIECE_DEPTH, original[PIECE_DEPTH]);
	for (i = 0; i < PIECES; i++)
		if (original[i])
		{
			memcpy((unsigned char *)&sent + pieces[i].at, original[i], pieces[i].bytes);
			memcpy((unsigned char *)&copies + pieces[i].at, original[i], pieces[i].bytes);
		}
	memcpy(game_render, D3D__RenderState, sizeof(game_render));
	memcpy(sent_render, D3D__RenderState, sizeof(sent_render));
	memcpy(game_stage, D3D__TextureState, sizeof(game_stage));
	memcpy(sent_stage, D3D__TextureState, sizeof(sent_stage));
	game_viewport = port_graphics.viewport;
}

/* ---- the words the game writes into the push buffer itself ---- */

static DWORD *words_read;            /* recorded up to here */

struct call_words { DWORD count, words[]; };
static void run_words(void const *at)
{
	struct call_words const *c = at;
	port_push_words((DWORD *)c->words, (DWORD *)c->words + c->count);
}

/* Records the words written since the last look. Each call below does this
   first, so words and calls keep their order; blocks with no call between
   them go as one. */
static __attribute__((noinline)) void new_words(void)
{
	struct port_device_words const *device = port_device_words();
	DWORD *from, *to;
	struct call_words *c;
	size_t count;
	if (__builtin_expect(!recording(), 0))
		take_over(__builtin_return_address(0));
	from = words_read;
	if (!device || (to = device->push) == from)
		return;
	words_read = to;
	if (!from || from < port_graphics.push_start || to < from ||
		to > port_graphics.push_start + port_graphics.push_words)
		return;
	if (game_dirty)
		send_written_states();
	look();
	count = (size_t)(to - from);
	c = record(run_words, sizeof(*c) + count * 4);
	if (!c)
	{
		finish_at(DEVICE_WAIT_WORDS);
		port_push_words(from, to);
		return;
	}
	c->count = count;
	memcpy(c->words, from, count * 4);
	counted.words += count;
	if (from_decals)
		decals_drawn = filled;
	go();                   /* (another thread that asks about a resource waits for what is shown) */
}

static inline void words(void)
{
	struct port_device_words const *device = port_device_words();
	if (__builtin_expect(!recording() || (device && device->push != words_read), 0))
		new_words();
}

static void finish(int site)
{
	if (__builtin_expect(!recording(), 0) && owner)
	{
		/* every draw is shown as soon as it is recorded, so this waits for all of them */
		tell_thread("asks", __builtin_return_address(0));
		wait_for(atomic_load(&shown));
		return;
	}
	words();
	finish_at(site);
}

/* For the rest of the calling function: the recorded calls have run, and the port is this thread's. */
static inline void leave(int *held)
{
	(void)held;
	pthread_mutex_unlock(&running);
}
#define DIRECT(site) \
	__attribute__((cleanup(leave), unused)) int held = 0; \
	finish(site); \
	pthread_mutex_lock(&running); \
	h2_port_thread = __builtin_thread_pointer()

static void run_vertex_anew(void const *at)
{
	(void)at;
	port_push_vertex_anew();
}

static DWORD *push_room(DWORD count)
{
	DWORD *room;
	words();
	room = port_push_reserve(count);
	words_read = port_device_words() ? port_device_words()->push : NULL;
	record(run_vertex_anew, 0);
	return room;
}

DWORD *WINAPI game_D3DDevice_MakeSpace(void)
{
	return push_room(port_push_segment_size / 4);
}

DWORD *WINAPI game_D3DDevice_BeginPush(DWORD count)
{
	return push_room(count);
}

DWORD volatile *__stdcall port_MakeRequestedSpace(DWORD fallback_size, DWORD requested_size)
{
	return push_room(((requested_size > fallback_size ? requested_size : fallback_size) + 3) / 4);
}

void WINAPI game_D3DDevice_EndPush(DWORD *push)
{
	if (port_device_words() && push)
		port_device_words()->push = push;
}

DWORD __stdcall port_SetFence(DWORD flags)
{
	(void)flags;
	return ++port_graphics.fence;
}

void __thiscall port_LazySetStateVB(void *device, DWORD value)
{
	(void)device;
	(void)value;
}

void WINAPI game_D3DDevice_KickPushBuffer(void)
{
}

/* ---- calls recorded with their arguments alone ---- */

#define ARGUMENTS(...) __VA_ARGS__
#define RECORDED(name, parameters, members, values, arguments) \
	struct call_##name { members }; \
	static void run_##name(void const *at) \
	{ \
		struct call_##name const *c = at; \
		dev_##name arguments; \
	} \
	void WINAPI game_##name parameters \
	{ \
		words(); \
		*(struct call_##name *)record(run_##name, sizeof(struct call_##name)) = (struct call_##name){ ARGUMENTS values }; \
	}

RECORDED(D3DDevice_SetVertexData2f, (int i, float a, float b), int i; float a; float b;, (i, a, b), (c->i, c->a, c->b))
RECORDED(D3DDevice_SetVertexData2s, (int i, short a, short b), int i; short a; short b;, (i, a, b), (c->i, c->a, c->b))
RECORDED(D3DDevice_SetVertexData4f, (int i, float x, float y, float z, float w), int i; float x; float y; float z; float w;,
	(i, x, y, z, w), (c->i, c->x, c->y, c->z, c->w))
RECORDED(D3DDevice_SetVertexData4ub, (int i, BYTE x, BYTE y, BYTE z, BYTE w), int i; BYTE x; BYTE y; BYTE z; BYTE w;,
	(i, x, y, z, w), (c->i, c->x, c->y, c->z, c->w))
RECORDED(D3DDevice_SetVertexDataColor, (int i, D3DCOLOR v), int i; D3DCOLOR v;, (i, v), (c->i, c->v))
RECORDED(D3DDevice_SetShaderConstantMode, (DWORD m), DWORD m;, (m), (c->m))
RECORDED(D3DDevice_SetPixelShader, (DWORD h), DWORD h;, (h), (c->h))
RECORDED(D3DDevice_SetDepthClipPlanes, (float n, float f, DWORD k), float n; float f; DWORD k;, (n, f, k), (c->n, c->f, c->k))
RECORDED(D3DDevice_SetScissors, (DWORD n, BOOL x, void const *r), DWORD n; BOOL x; void const *r;, (n, x, r), (c->n, c->x, c->r))
RECORDED(D3DDevice_SetIndices, (struct D3DResource *r, UINT b), struct D3DResource *r; UINT b;, (r, b), (c->r, c->b))

/* ---- states ---- */

void WINAPI game_D3DDevice_SetRenderState(D3DRENDERSTATETYPE state, DWORD value)
{
	send_state((DWORD)state, value);
}

void WINAPI game_D3DDevice_SetRenderStateNotInline(D3DRENDERSTATETYPE state, DWORD value)
{
	send_state((DWORD)state, value);
}

void WINAPI game_D3DDevice_SetRenderState_Simple(DWORD method, DWORD value)
{
	DWORD const first = D3DSIMPLERENDERSTATEENCODE[0] & 0x3ffff, address = method & 0x3ffff;
	if (address >= first && !((address - first) & 3))
		send_state((address - first) / 4, value);
}

void WINAPI game_D3DDevice_SetRenderState_ZEnable(DWORD value)
{
	send_state(D3DRS_ZENABLE, value);
}

void WINAPI game_D3DDevice_GetRenderState(D3DRENDERSTATETYPE state, DWORD *value)
{
	if (value)
		*value = (DWORD)state < PORT_RENDER_STATE_COUNT ? game_render[state] : 0;
}

void WINAPI game_D3DDevice_SetTextureStageState(DWORD stage, D3DTEXTURESTAGESTATETYPE state, DWORD value)
{
	send_stage(stage, (DWORD)state, value);
}

void WINAPI game_D3DDevice_GetTextureStageState(DWORD stage, D3DTEXTURESTAGESTATETYPE state, DWORD *value)
{
	if (value)
		*value = stage < PORT_TEXTURE_STAGES && (DWORD)state < 32 ? game_stage[stage][state] : 0;
}

static void run_viewport(void const *at)
{
	dev_D3DDevice_SetViewport(at);
}

void WINAPI game_D3DDevice_SetViewport(D3DVIEWPORT8 const *viewport)
{
	if (!viewport || !memcmp(viewport, &game_viewport, sizeof(game_viewport)))
		return;
	words();
	*(D3DVIEWPORT8 *)record(run_viewport, sizeof(*viewport)) = game_viewport = *viewport;
}

void WINAPI game_D3DDevice_GetViewport(D3DVIEWPORT8 *viewport)
{
	if (viewport)
		*viewport = game_viewport;
}

/* ---- programs and constants ---- */

static void run_pixel_program(void const *at)
{
	dev_D3DDevice_SetPixelShaderProgram(at);
}

static void run_no_pixel_program(void const *at)
{
	(void)at;
	dev_D3DDevice_SetPixelShaderProgram(NULL);
}

void WINAPI game_D3DDevice_SetPixelShaderProgram(D3DPIXELSHADERDEF const *program)
{
	words();
	if (program)
		memcpy(record(run_pixel_program, sizeof(*program)), program, sizeof(*program));
	else
		record(run_no_pixel_program, 0);
}

struct call_constants { int address; DWORD count; float values[][4]; };
static void run_constants(void const *at)
{
	struct call_constants const *c = at;
	dev_D3DDevice_SetVertexShaderConstant(c->address, c->values, c->count);
}

static void send_constants(int address, void const *data, DWORD count)
{
	struct call_constants *c;
	if (!data || !count)
		return;
	if (count > PORT_VERTEX_CONSTANTS)
		count = PORT_VERTEX_CONSTANTS;
	words();
	c = record(run_constants, sizeof(*c) + count * sizeof(c->values[0]));
	c->address = address;
	c->count = count;
	memcpy(c->values, data, count * sizeof(c->values[0]));
}

void WINAPI game_D3DDevice_SetVertexShaderConstant(int address, void const *data, DWORD count)
{
	send_constants(address, data, count);
}

void WINAPI game_D3DDevice_SetVertexShaderConstantFast(int address, void const *data, DWORD count)
{
	send_constants(address, data, count);
}

struct call_load { DWORD address, program[]; };
static void run_load(void const *at)
{
	struct call_load const *c = at;
	dev_D3DDevice_LoadVertexShaderProgram(c->program, c->address);
}

void WINAPI game_D3DDevice_LoadVertexShaderProgram(DWORD const *program, DWORD address)
{
	struct call_load *c;
	size_t bytes;
	if (!program)
		return;
	/* the first word's bits 16 to 23 count the instructions, of four words each */
	bytes = 4 + ((program[0] >> 16) & 0xffu) * 16;
	words();
	c = record(run_load, sizeof(*c) + bytes);
	c->address = address;
	memcpy(c->program, program, bytes);
}

struct call_select { D3DVERTEXATTRIBUTEFORMAT *table; DWORD address; };
static void run_select(void const *at)
{
	struct call_select const *c = at;
	dev_D3DDevice_SelectVertexShaderDirect(c->table, c->address);
}

/* the device keeps the layout it had when it is given none */
static D3DVERTEXATTRIBUTEFORMAT *send_table(D3DVERTEXATTRIBUTEFORMAT const *attributes)
{
	if (attributes)
		original[PIECE_TABLE] = attributes;
	return copy_of(PIECE_TABLE, attributes);
}

void WINAPI game_D3DDevice_SelectVertexShaderDirect(D3DVERTEXATTRIBUTEFORMAT *attributes, DWORD address)
{
	struct call_select *c;
	words();
	c = record(run_select, sizeof(*c));
	c->table = send_table(attributes);
	c->address = address;
}

/* a stream: the address of its buffer's header, the vertex size and the first vertex's place */
struct call_streams { D3DVERTEXATTRIBUTEFORMAT *table; UINT count; DWORD streams[][3]; };
static void run_streams(void const *at)
{
	struct call_streams const *c = at;
	dev_D3DDevice_SetVertexShaderInputDirect(c->table, c->count, c->count ? (D3DSTREAM_INPUT *)c->streams : NULL);
}

void WINAPI game_D3DDevice_SetVertexShaderInputDirect(D3DVERTEXATTRIBUTEFORMAT *attributes, UINT count,
	D3DSTREAM_INPUT *streams)
{
	struct call_streams *c;
	UINT i;
	if (!streams)
		count = 0;
	if (count > STREAMS)
		count = STREAMS;
	words();
	c = record(run_streams, sizeof(*c) + count * sizeof(c->streams[0]));
	c->table = send_table(attributes);
	c->count = count;
	from_decals = 0;
	if (!count)
		return;
	memcpy(c->streams, streams, count * sizeof(c->streams[0]));
	memcpy(game_streams, streams, count * sizeof(c->streams[0]));
	for (i = 0; i < count; i++)
	{
		/* (below 0x10000 the word names nothing the device can read) */
		void const *header = c->streams[i][0] < 0x10000u ? NULL : (void const *)(uintptr_t)c->streams[i][0];
		original[PIECE_STREAM + i] = header;
		from_decals |= header && header == decal_vertices;
		if (header)
			c->streams[i][0] = (DWORD)(uintptr_t)copy_of(PIECE_STREAM + i, header);
	}
	stream_count = count;
}

/* ---- textures, palettes, targets, the stipple ---- */

static int header_is_set(void const *header)
{
	unsigned i;
	for (i = PIECE_TEXTURE; i < PIECE_TARGET; i++)
		if (original[i] == header)
			return 1;
	return 0;
}

/* The port's own resource goes with its last reference, once no stage has it. */
static void free_unused(void const *header)
{
	struct port_resource *r;
	if (!header || (((struct D3DResource const *)header)->Common & PORT_COMMON_REFCOUNT_MASK) || header_is_set(header))
		return;
	r = port_resource_lookup(header);
	if (!r || r == port_graphics.back_buffer || r == port_graphics.front_buffer || r == port_graphics.depth_buffer)
		return;
	DIRECT(DEVICE_WAIT_FREE);
	if (original[PIECE_TARGET] == header)
	{
		original[PIECE_TARGET] = NULL;
		port_graphics.render_target = NULL;
	}
	if (original[PIECE_DEPTH] == header)
	{
		original[PIECE_DEPTH] = NULL;
		port_graphics.depth_target = NULL;
	}
	port_resource_free(r);
}

struct call_header { DWORD stage; void const *header; };
static void run_texture(void const *at)
{
	struct call_header const *c = at;
	port_push_run();
	device_header[c->stage] = c->header;
	port_graphics.textures[c->stage] = copy_of(PIECE_TEXTURE + c->stage, c->header);
}

static void run_palette(void const *at)
{
	struct call_header const *c = at;
	port_push_run();
	port_graphics.palettes[c->stage] = copy_of(PIECE_PALETTE + c->stage, c->header);
}

static void send_header(unsigned first, DWORD stage, void const *header, void (*run)(void const *))
{
	struct call_header *c;
	void const *before;
	if (stage >= PORT_TEXTURE_STAGES || original[first + stage] == header)
		return;
	words();
	before = original[first + stage];
	original[first + stage] = header;
	if (first == PIECE_TEXTURE)
		used[stage] = use_of(header);
	c = record(run, sizeof(*c));
	c->stage = stage;
	c->header = header;
	free_unused(before);
}

void WINAPI game_D3DDevice_SetTexture(DWORD stage, struct D3DBaseTexture *texture)
{
	send_header(PIECE_TEXTURE, stage, texture, run_texture);
}

void WINAPI game_D3DDevice_SetPalette(DWORD stage, struct D3DPalette *palette)
{
	send_header(PIECE_PALETTE, stage, palette, run_palette);
}

struct call_targets { struct D3DSurface *target, *depth; };
static void run_targets(void const *at)
{
	struct call_targets const *c = at;
	dev_D3DDevice_SetRenderTarget(c->target, c->depth);
}

void WINAPI game_D3DDevice_SetRenderTarget(struct D3DSurface *target, struct D3DSurface *depth)
{
	struct call_targets *c;
	words();
	original[PIECE_TARGET] = target;
	original[PIECE_DEPTH] = depth;
	c = record(run_targets, sizeof(*c));
	c->target = copy_of(PIECE_TARGET, target);
	c->depth = copy_of(PIECE_DEPTH, depth);
}

void WINAPI game_D3DDevice_SetRenderTargetFast(struct D3DSurface *target, struct D3DSurface *depth, DWORD flags)
{
	(void)flags;
	game_D3DDevice_SetRenderTarget(target, depth);
}

static void run_stipple(void const *at)
{
	dev_D3DDevice_SetStipple(*(DWORD *const *)at);
}

void WINAPI game_D3DDevice_SetStipple(DWORD *pattern)
{
	if (original[PIECE_PATTERN] == pattern)
		return;
	words();
	original[PIECE_PATTERN] = pattern;
	*(DWORD **)record(run_stipple, sizeof(pattern)) = copy_of(PIECE_PATTERN, pattern);
}

/* ---- draws ---- */

/* the check: a sum over the vertices of a draw from streams, as the headers and the layout say now */
struct check { unsigned sum, low, high, texels[PORT_TEXTURE_STAGES]; };
static unsigned sum_vertices(struct looked const *l, DWORD const (*streams)[3], unsigned count, unsigned low, unsigned high)
{
	unsigned sum = 0, r;
	for (r = 0; r < PORT_VERTEX_REGISTERS; r++)
	{
		DWORD const stream = l->table[r][0], format = l->table[r][2];
		BYTE const *p;
		size_t i, bytes;
		if (!((format >> 4) & 15) || stream >= count || streams[stream][0] < 0x10000u)
			continue;
		p = (BYTE const *)port_video_pointer(l->streams[stream].Data & 0x0fffffffu) + streams[stream][2] +
			(size_t)low * streams[stream][1];
		bytes = (size_t)(high - low + 1) * streams[stream][1];
		for (i = 0; i + 4 <= bytes; i += 4)
			sum = (sum ^ *(unsigned const *)(p + i)) * 16777619u;
	}
	return sum;
}

/* 64 bytes of each 4096 of a texture, and the first colours of its palette */
static unsigned sum_texels(struct looked const *l, unsigned stage, int palette)
{
	struct D3DPixelContainer const *const t = (struct D3DPixelContainer const *)&l->textures[stage];
	size_t const bytes = t->Data < 0x61000u ? 0 : port_container_bytes(t);
	unsigned sum = 0;
	size_t i, k;
	if (bytes && bytes <= 4u << 20)
		for (i = 0; i + 64 <= bytes; i += 4096)
			for (k = 0; k < 64; k += 4)
				sum = (sum ^ *(unsigned const *)((BYTE const *)port_video_pointer(t->Data) + i + k)) * 16777619u;
	if (palette && l->palettes[stage].Data)
		for (k = 0; k < 128; k += 4)
			sum = (sum ^ *(unsigned const *)((BYTE const *)port_video_pointer(l->palettes[stage].Data) + k)) * 16777619u;
	return sum;
}

static void check_run(struct check const *c)
{
	unsigned i;
	if (c->low <= c->high)
		for (i = 0; i < PORT_TEXTURE_STAGES; i++)
			if (port_graphics.textures[i] && c->texels[i] != sum_texels(&copies, i, port_graphics.palettes[i] != NULL))
			{
				struct D3DPixelContainer const *const t = (struct D3DPixelContainer const *)&copies.textures[i];
				static unsigned told;
				if (told++ < 200)
					fprintf(stderr, "H2DEVICE check: a texture changed before its draw at swap %lu: stage %u data %08lx format %08lx size %08lx\n",
						port_graphics.swaps, i, (unsigned long)t->Data, (unsigned long)t->Format, (unsigned long)t->Size);
			}
	if (c->low <= c->high &&
		c->sum != sum_vertices(&copies, port_graphics.streams, port_graphics.stream_count, c->low, c->high))
	{
		static unsigned told;
		if (told++ < 200)
			fprintf(stderr, "H2DEVICE check: vertices %u to %u changed before their draw at swap %lu\n", c->low, c->high,
				port_graphics.swaps);
	}
}

static void check_record(struct check *c, UINT start, UINT count, WORD const *indices, UINT base)
{
	UINT i;
	c->low = 1;
	c->high = 0;
	if (mode != THREAD_CHECK || !count)
		return;
	if (indices)
	{
		c->low = ~0u;
		for (i = 0; i < count; i++)
		{
			if (indices[i] < c->low)
				c->low = indices[i];
			if (indices[i] > c->high)
				c->high = indices[i];
		}
		c->low += base;
		c->high += base;
	}
	else
	{
		c->low = start;
		c->high = start + count - 1;
	}
	c->sum = sum_vertices(&sent, (DWORD const (*)[3])game_streams, stream_count, c->low, c->high);
	for (i = 0; i < PORT_TEXTURE_STAGES; i++)
		c->texels[i] = original[PIECE_TEXTURE + i] ? sum_texels(&sent, i, original[PIECE_PALETTE + i] != NULL) : 0;
}

struct call_draw { D3DPRIMITIVETYPE primitive; UINT start, count; struct check check; unsigned long long digest; WORD indices[]; };
unsigned long long h2_indices_digest;
static void run_draw(void const *at)
{
	struct call_draw const *c = at;
	check_run(&c->check);
	dev_D3DDevice_DrawVertices(c->primitive, c->start, c->count);
}

static void run_indexed(void const *at)
{
	struct call_draw const *c = at;
	check_run(&c->check);
	h2_indices_digest = c->digest;
	dev_D3DDevice_DrawIndexedVertices(c->primitive, c->count, c->indices);
	h2_indices_digest = 0;
}

/* (made while the words are at hand: when the list is looked for, it and the one it is compared with are far away in memory) */
static unsigned long long digest_of(WORD const *list, UINT count)
{
	return XXH3_64bits(list, count * sizeof(*list)) | 1;
}

static inline void before_draw(void)
{
	words();
	if (game_dirty)
		send_written_states();
	look();
}

static void draw(D3DPRIMITIVETYPE primitive, UINT start, UINT count, WORD const *indices)
{
	size_t const bytes = indices ? count * sizeof(*indices) : 0;
	struct call_draw *c;
	before_draw();
	c = record(indices ? run_indexed : run_draw, sizeof(*c) + bytes);
	if (!c)
	{
		finish_at(DEVICE_WAIT_WORDS);
		dev_D3DDevice_DrawIndexedVertices(primitive, count, indices);
		return;
	}
	c->primitive = primitive;
	c->start = start;
	c->count = count;
	c->digest = indices ? digest_of(indices, count) : 0;
	if (indices)
		memcpy(c->indices, indices, bytes);
	if (from_decals)
		decals_drawn = filled;
	check_record(&c->check, start, count, indices, 0);
	counted.draws++;
	go();
}

void WINAPI game_D3DDevice_DrawVertices(D3DPRIMITIVETYPE primitive, UINT start, UINT count)
{
	draw(primitive, start, count, NULL);
}

void WINAPI game_D3DDevice_DrawIndexedVertices(D3DPRIMITIVETYPE primitive, UINT count, void const *indices)
{
	if (indices)
		draw(primitive, 0, count, indices);
}

static void run_begin(void const *at)
{
	dev_D3DDevice_Begin(*(D3DPRIMITIVETYPE const *)at);
}

void WINAPI game_D3DDevice_Begin(D3DPRIMITIVETYPE primitive)
{
	before_draw();
	*(D3DPRIMITIVETYPE *)record(run_begin, sizeof(primitive)) = primitive;
}

static void run_end(void const *at)
{
	(void)at;
	dev_D3DDevice_End();
}

void WINAPI game_D3DDevice_End(void)
{
	before_draw();
	record(run_end, 0);
	counted.draws++;
	go();
}

struct call_clear { DWORD flags; D3DCOLOR color; float z; DWORD stencil; };
static void run_clear(void const *at)
{
	struct call_clear const *c = at;
	dev_D3DDevice_Clear(0, NULL, c->flags, c->color, c->z, c->stencil);
}

void WINAPI game_D3DDevice_Clear(DWORD count, void const *rectangles, DWORD flags, D3DCOLOR color, float z, DWORD stencil)
{
	before_draw();
	(void)count;
	(void)rectangles;   /* (no caller passes any) */
	*(struct call_clear *)record(run_clear, sizeof(struct call_clear)) = (struct call_clear){ flags, color, z, stencil };
	go();
}

/* The game gives the index lists of one visible part one after another, with
   no other call between them (function_4daa0). They go as one draw where the
   device can take them so. */
enum { GROUP_PARTS = 64, GROUP_INDICES = 1536 };
struct call_group { unsigned parts, total; WORD sizes[GROUP_PARTS]; unsigned long long digest; WORD indices[]; };
static struct { unsigned parts, total; WORD sizes[GROUP_PARTS]; WORD const *lists[GROUP_PARTS]; } group;

static void run_group(void const *at)
{
	struct call_group const *c = at;
	WORD const *list = c->indices;
	unsigned i;
	if (port_draw_can_group(GROUP_INDICES))
	{
		h2_indices_digest = c->digest;
		dev_D3DDevice_DrawIndexedVertices(D3DPT_TRIANGLELIST, c->total, c->indices);
		h2_indices_digest = 0;
		return;
	}
	for (i = 0; i < c->parts; list += c->sizes[i++])
		dev_D3DDevice_DrawIndexedVertices(D3DPT_TRIANGLELIST, c->sizes[i], list);
}

static void send_group(void)
{
	struct call_group *c;
	WORD *to;
	unsigned i;
	if (group.parts == 1)
		draw(D3DPT_TRIANGLELIST, 0, group.total, group.lists[0]);
	else if (group.parts)
	{
		before_draw();
		c = record(run_group, sizeof(*c) + group.total * sizeof(WORD));
		c->parts = group.parts;
		c->total = group.total;
		to = c->indices;
		for (i = 0; i < group.parts; i++)
		{
			c->sizes[i] = group.sizes[i];
			memcpy(to, group.lists[i], group.sizes[i] * sizeof(WORD));
			to += group.sizes[i];
		}
		c->digest = digest_of(c->indices, group.total);
		if (from_decals)
			decals_drawn = filled;
		counted.draws++;
		go();
	}
	group.parts = group.total = 0;
}

__attribute__((visibility("hidden")))
void group1646(unsigned last, unsigned count, WORD const *indices, void (*unused)(D3DPRIMITIVETYPE, UINT, void const *))
{
	(void)unused;
	if (!indices || count < 3 || count % 3 || count > GROUP_INDICES)
	{
		send_group();
		game_D3DDevice_DrawIndexedVertices(D3DPT_TRIANGLELIST, count, indices);
		return;
	}
	if (group.parts == GROUP_PARTS || group.total + count > GROUP_INDICES)
		send_group();
	group.lists[group.parts] = indices;
	group.sizes[group.parts++] = count;
	group.total += count;
	if (last)
		send_group();
}

/* The sprite loop's bracket: words() already takes its packets together. */
__attribute__((visibility("hidden"))) void scope1628(int enter)
{
	(void)enter;
}

/* ---- visibility tests ---- */

static void run_test_end(void const *at)
{
	dev_D3DDevice_EndVisibilityTest(*(DWORD const *)at);
}

HRESULT WINAPI game_D3DDevice_EndVisibilityTest(DWORD index)
{
	if (index >= TESTS)
		return E_FAIL;
	before_draw();
	*(DWORD *)record(run_test_end, sizeof(index)) = index;
	tests_recorded[picture & 1][index / 32] |= 1u << index % 32;
	any_test_recorded = 1;
	return S_OK;
}

static int test_is_out(DWORD index)
{
	DWORD const bit = 1u << index % 32;
	if (tests_recorded[picture & 1][index / 32] & bit)
		return 1;
	if (!(tests_recorded[~picture & 1][index / 32] & bit))
		return 0;
	known_done = atomic_load_explicit(&done, memory_order_acquire);
	return !reached(known_done, swapped);
}

/* The game reads tests of earlier pictures. A count that is there is answered
   at once; the device is only asked for one that is still out. */
HRESULT WINAPI game_D3DDevice_GetVisibilityTestResult(DWORD index, UINT *pixels, ULONGLONG *timestamp)
{
	if (swap_out && recording())
		catch_up();
	if (index < TESTS && !test_is_out(index) && port_visibility_counted(index, pixels, timestamp))
	{
		counted.tests_ready++;
		return S_OK;
	}
	/* (the count sets how bright a light's flare is, which moves towards it over several pictures: the last whole count is as good as a wait) */
	if (index < TESTS && !port_frames_visibility_waits())
	{
		port_visibility_last(index, pixels, timestamp);
		counted.tests_ready++;
		return S_OK;
	}
	DIRECT(DEVICE_WAIT_TEST);
	return dev_D3DDevice_GetVisibilityTestResult(index, pixels, timestamp);
}

/* ---- the end of a picture ---- */

struct call_swap { int has_back; struct D3DPixelContainer back; };
static void run_swap(void const *at)
{
	struct call_swap const *c = at;
	h2_mark(MARK_DEVICE_SWAP, 0);
	port_presented = c->has_back ? &c->back : NULL;
	port_swap_present();
	port_presented = NULL;
	h2_mark(MARK_DEVICE_SWAPPED, 0);
}

static void report(void)
{
	static struct device_counts last;
	static char const *const names[DEVICE_WAITS] = { "swap", "busy", "block", "lock", "unlock", "test", "free", "make",
		"words", "callback", "flush", "surface", "memory", "other", "used" };
	struct device_counts const now = counted;
	double const n = DEVICE_REPORT;
	char line[512];
	int at, i;
	at = snprintf(line, sizeof(line), "H2DEVICE %lu calls %.0f draws %.0f words %.0f wakes %.1f full %u ready %.1f |",
		port_graphics.swaps, (now.calls - last.calls) / n, (now.draws - last.draws) / n, (now.words - last.words) / n,
		(now.wakes - last.wakes) / n, now.full - last.full, (now.tests_ready - last.tests_ready) / n);
	for (i = 0; i < DEVICE_WAITS && at < (int)sizeof(line) - 64; i++)
		if (now.waits[i] != last.waits[i])
			at += snprintf(line + at, sizeof(line) - at, " %s %.2f/%.2fms/%.0fB", names[i],
				(now.waits[i] - last.waits[i]) / n, (now.wait_ns[i] - last.wait_ns[i]) / 1e6 / n,
				(double)(now.behind[i] - last.behind[i]) / (now.waits[i] - last.waits[i]));
	fprintf(stderr, "%s\n", line);
	last = now;
}

/* The launcher asks for a normal end between two pictures: the game has made
   its last call by then, and nothing new can be recorded. */
static void quit_if_asked(void)
{
	extern void port_files_finish(void);
	extern void h2_player_join_gpu(void);
	extern int __llvm_profile_write_file(void) __attribute__((weak));     /* only in a program that counts (COUNT=1) */
	static char const *request;
	static int asked;
	if (!asked)
	{
		asked = 1;
		request = getenv("HALO2_CUBEXX_QUIT");
	}
	if (!request || !*request || access(request, F_OK))
		return;
	fputs("H2PLAYER normal exit requested at presentation\n", stderr);
	thread_stop();
	port_files_finish();
	fputs("H2PLAYER file writes settled\n", stderr);
	h2_player_join_gpu();
	if (__llvm_profile_write_file)
		__llvm_profile_write_file();
	fflush(NULL);
	exit(0);
}

extern struct { char unused[8]; int tick; } *game_time __asm__("?g_510c54@@3PAUs_game_time_globals@@A");   /* the game's own: the level's ticks so far */

extern void h2_tour(void) __attribute__((weak));     /* only in a build for tests */
static void watch_caches(void);

void WINAPI game_D3DDevice_Swap(DWORD flags)
{
	struct call_swap *c;
	(void)flags;
	h2_mark(MARK_GAME_SWAP, game_time ? game_time->tick : 0);
	quit_if_asked();
	words();
	c = record(run_swap, sizeof(*c));
	c->has_back = port_graphics.back_buffer != NULL;
	if (c->has_back)
		c->back = port_graphics.back_buffer->header.container;
	go();
	/* (the headers are the game's to see: it draws into the other buffer from here on) */
	port_flip();
	swap_out = 1;
	swapped_before = swapped;
	swapped = room_to = filled;     /* (the next call has to catch up first) */
	if (reached(swapped_before, decals_drawn))      /* (the places in the ring begin again some time) */
		decals_drawn = swapped_before;
	picture++;
	watch_caches();
	port_swap_pace();
	h2_pace_game();
	h2_mark(MARK_GAME_GO, 0);
	if (h2_tour)
		h2_tour();
	if (!((picture - 1) % DEVICE_REPORT))
		report();
}

/* ---- calls that need the device to have caught up ---- */

#define AFTER(site, type, name, parameters, arguments) \
	type WINAPI game_##name parameters \
	{ \
		DIRECT(site); \
		return dev_##name arguments; \
	}

AFTER(DEVICE_WAIT_BUSY, void, D3DDevice_IsBusy, (void), ())
AFTER(DEVICE_WAIT_CALLBACK, void, D3DDevice_InsertCallback, (port_d3dcallbacktype type, D3DCALLBACK callback, DWORD context),
	(type, callback, context))
AFTER(DEVICE_WAIT_BUSY, BOOL, D3DResource_IsBusy, (struct D3DResource *resource), (resource))
AFTER(DEVICE_WAIT_BLOCK, void, D3DResource_BlockUntilNotBusy, (struct D3DResource *resource), (resource))
AFTER(DEVICE_WAIT_UNLOCK, void, D3DTexture_UnlockRect, (struct D3DTexture *texture, UINT level), (texture, level))
AFTER(DEVICE_WAIT_LOCK, void, D3DCubeTexture_LockRect, (struct D3DCubeTexture *texture, D3DCUBEMAP_FACES face, UINT level,
	D3DLOCKED_RECT *locked, void const *rectangle, DWORD flags), (texture, face, level, locked, rectangle, flags))
AFTER(DEVICE_WAIT_UNLOCK, void, D3DCubeTexture_UnlockRect, (struct D3DCubeTexture *texture, D3DCUBEMAP_FACES face,
	UINT level), (texture, face, level))
AFTER(DEVICE_WAIT_LOCK, void, D3DVolumeTexture_LockBox, (struct D3DVolumeTexture *texture, UINT level, D3DLOCKED_BOX *locked,
	void const *box, DWORD flags), (texture, level, locked, box, flags))
AFTER(DEVICE_WAIT_UNLOCK, void, D3DVolumeTexture_UnlockBox, (struct D3DVolumeTexture *texture, UINT level), (texture, level))
AFTER(DEVICE_WAIT_LOCK, D3DCOLOR *, D3DPalette_Lock2, (struct D3DPalette *palette, DWORD flags), (palette, flags))
AFTER(DEVICE_WAIT_UNLOCK, void, D3DPalette_Unlock, (struct D3DPalette *palette), (palette))
AFTER(DEVICE_WAIT_UNLOCK, void, D3DSurface_UnlockRect, (struct D3DSurface *surface), (surface))
AFTER(DEVICE_WAIT_MAKE, struct D3DTexture *, D3DDevice_CreateTexture2, (UINT width, UINT height, UINT depth, UINT levels,
	DWORD usage, D3DFORMAT format, port_d3dresourcetype type), (width, height, depth, levels, usage, format, type))
AFTER(DEVICE_WAIT_MAKE, struct D3DPalette *, D3DDevice_CreatePalette2, (D3DPALETTESIZE size), (size))
AFTER(DEVICE_WAIT_MAKE, struct D3DSurface *, D3DTexture_GetSurfaceLevel2, (struct D3DTexture *texture, UINT level),
	(texture, level))
AFTER(DEVICE_WAIT_OTHER, void, D3DDevice_PersistDisplay, (void), ())
AFTER(DEVICE_WAIT_OTHER, void, D3DDevice_SetFlickerFilter, (DWORD filter), (filter))
AFTER(DEVICE_WAIT_OTHER, void, D3DDevice_SetSoftDisplayFilter, (BOOL enable), (enable))
AFTER(DEVICE_WAIT_OTHER, void, D3DDevice_SetGammaRamp, (DWORD flags, D3DGAMMARAMP const *ramp), (flags, ramp))

/* The game asks for this before it writes the vertices of a new decal over those of the oldest (function_439d0). */
void WINAPI game_D3DDevice_FlushVertexCache(void)
{
	if (recording())
	{
		words();
		reach(DEVICE_WAIT_FLUSH, decals_drawn);
		return;
	}
	DIRECT(DEVICE_WAIT_FLUSH);
	dev_D3DDevice_FlushVertexCache();
}

/* A lock with D3DLOCK_NOOVERWRITE does not wait for the card. The game reads a colour of the light map under somebody with
   one (function_1d2f0), and puts a new character into a free place of the picture they are kept in (function_1d5e0). */
static int pixels_of(struct D3DPixelContainer const *container, D3DLOCKED_RECT *locked)
{
	struct port_level level;
	if (!container || !locked || !container->Data || !port_container_level(container, 0, 0, &level))
		return 0;
	locked->pBits = (BYTE *)port_video_pointer(container->Data) + level.offset;
	locked->Pitch = (int)level.pitch;
	return 1;
}

void WINAPI game_D3DSurface_LockRect(struct D3DSurface *surface, D3DLOCKED_RECT *locked, void const *rectangle, DWORD flags)
{
	if (flags == D3DLOCK_NOOVERWRITE && !rectangle && pixels_of((struct D3DPixelContainer const *)surface, locked))
		return;                         /* (it is only read) */
	DIRECT(DEVICE_WAIT_LOCK);
	dev_D3DSurface_LockRect(surface, locked, rectangle, flags);
}

static void run_written(void const *at)
{
	dev_D3DTexture_UnlockRect((struct D3DTexture *)at, 0);
}

void WINAPI game_D3DTexture_LockRect(struct D3DTexture *texture, UINT level, D3DLOCKED_RECT *locked, void const *rectangle,
	DWORD flags)
{
	if (flags == D3DLOCK_NOOVERWRITE && recording() && !level && !rectangle &&
		pixels_of((struct D3DPixelContainer const *)texture, locked))
	{
		/* (what is written now no draw so far reads; those that do come after this) */
		words();
		memcpy(record(run_written, sizeof(*texture)), texture, sizeof(*texture));
		return;
	}
	DIRECT(DEVICE_WAIT_LOCK);
	dev_D3DTexture_LockRect(texture, level, locked, rectangle, flags);
}

/* reads the header alone, which nothing changes behind the game */
void WINAPI game_D3DSurface_GetDesc(struct D3DSurface *surface, D3DSURFACE_DESC *description)
{
	dev_D3DSurface_GetDesc(surface, description);
}

/* Which headers are the frame's: made with the device, and changed by nobody but the swap above. */
void WINAPI game_D3DDevice_GetBackBuffer(int index, DWORD type, struct D3DSurface **out)
{
	dev_D3DDevice_GetBackBuffer(index, type, out);
}

struct D3DSurface *WINAPI game_D3DDevice_GetBackBuffer2(int index)
{
	return dev_D3DDevice_GetBackBuffer2(index);
}

void WINAPI game_D3DDevice_GetDepthStencilSurface(struct D3DSurface **out)
{
	dev_D3DDevice_GetDepthStencilSurface(out);
}

void __stdcall port_BlockOnResource(struct D3DResource *resource)
{
	DIRECT(DEVICE_WAIT_BLOCK);
	dev_BlockOnResource(resource);
}

void __stdcall port_FindSurfaceWithinTexture(struct D3DPixelContainer *container, DWORD face, UINT level,
	BYTE **bits, DWORD *pitch, DWORD *width, DWORD *height, DWORD *slice)
{
	DIRECT(DEVICE_WAIT_SURFACE);
	dev_FindSurfaceWithinTexture(container, face, level, bits, pitch, width, height, slice);
}

/* ---- the game's caches of textures and geometry ---- */

/* Room for something new is found by asking, of every block a cache holds, whether the card still reads it: hundreds of
   questions for one texture. Each had the game wait until all it had recorded was drawn, and the answer was always no.
   The search is told so at once. What it picks is asked about once more before it is given away, and waited for. */
struct cache
{
	char name[32];
	void (*give_away)(long block);
	_Bool (*busy)(long block);       /* only the search asks through this */
};
extern struct cache *texture_cache __asm__("?g_4e6464@@3PAUs_physical_object@@A");
extern struct cache *geometry_cache __asm__("?g_4e649c@@3PAUs_physical_object@@A");
extern _Bool texture_busy(long block) __asm__("?texture_cache_entry_busy@@YG_NJ@Z");
extern _Bool geometry_busy(long block) __asm__("?geometry_cache_block_busy@@YG_NJ@Z");
static _Thread_local int searching;

static _Bool search_textures(long block)
{
	_Bool busy;
	searching = 1;
	busy = texture_busy(block);
	searching = 0;
	return busy;
}

static _Bool search_geometry(long block)
{
	_Bool busy;
	searching = 1;
	busy = geometry_busy(block);
	searching = 0;
	return busy;
}

/* after every picture: the caches are made with the game's own functions */
static void watch_caches(void)
{
	if (texture_cache && texture_cache->busy == texture_busy)
		texture_cache->busy = search_textures;
	if (geometry_cache && geometry_cache->busy == geometry_busy)
		geometry_cache->busy = search_geometry;
}

struct call_memory { void const *at; size_t bytes; };
static void run_changed(void const *at)
{
	struct call_memory const *c = at;
	h2_memory_changed(c->at, c->bytes);
}

/* A texture of the cache that no draw of this picture had set is waited for alone: what reads it came before the last swap,
   or the one before that. That its memory is about to hold something else the device's thread hears in its turn.
   0: not such a texture. */
static int wait_for_texture(struct D3DResource const *resource)
{
	unsigned const *const last = use_of(resource);
	struct call_memory memory;
	unsigned long long end;
	DWORD low;
	words();                /* (a draw in them may be this picture's first with it) */
	if (last == used_in + CACHED || *last == picture || (resource->Common & PORT_COMMON_TYPE_MASK) != PORT_COMMON_TYPE_TEXTURE ||
		resource->Data < 0x61000u)
		return 0;
	low = resource->Data & ~0xfffu;
	end = (unsigned long long)resource->Data + port_container_bytes((struct D3DPixelContainer const *)resource);
	if (end == resource->Data || end > PORT_VIDEO_PHYSICAL_END)
		return 0;
	memory.at = port_video_pointer(low);
	memory.bytes = (size_t)((end + 0xfffu) & ~0xfffull) - low;
	reach(DEVICE_WAIT_USED, *last == picture - 1 ? swapped : swapped_before);
	h2_memory_wait(memory.at, memory.bytes);
	*(struct call_memory *)record(run_changed, sizeof(memory)) = memory;
	return 1;
}

/* D3DResource_IsBusy */
int h2_observe_busy1036(void *resource)
{
	if (recording() && (searching || wait_for_texture(resource)))
		return 0;
	DIRECT(DEVICE_WAIT_BUSY);
	return h2_busy(resource, searching);
}

void WINAPI game_D3DResource_Release(struct D3DResource *resource)
{
	struct port_resource *r;
	struct D3DResource *parent;
	DWORD count;
	if (!resource)
		return;
	count = resource->Common & PORT_COMMON_REFCOUNT_MASK;
	if (count)
		resource->Common = (resource->Common & ~PORT_COMMON_REFCOUNT_MASK) | (count - 1);
	if (count > 1)
		return;
	r = port_resource_lookup(resource);
	if (!r || header_is_set(resource))
		return;
	parent = (struct D3DResource *)r->parent;
	if (parent && r != port_graphics.back_buffer && r != port_graphics.front_buffer && r != port_graphics.depth_buffer)
		game_D3DResource_Release(parent);
	free_unused(resource);
}

/* The runtime tells the port when the game hands physical memory on (XPhysicalProtect), on the game's thread. The port
   then draws what still reads that memory and tells the graphics thread that it changes. */
static port_host_physical_protected told_memory;
static void PORT_HOST_CALL memory_handed_on(void *address, size_t length, unsigned long protection)
{
	DIRECT(DEVICE_WAIT_MEMORY);
	told_memory(address, length, protection);
}

extern void PORT_HOST_CALL __real_port_host_physical_protect_call(port_host_physical_protected call);
void PORT_HOST_CALL __wrap_port_host_physical_protect_call(port_host_physical_protected call)
{
	told_memory = call;
	__real_port_host_physical_protect_call(call ? memory_handed_on : NULL);
}

/* two numbers the device only stores */
void WINAPI game_D3DDevice_SetBackBufferScale(float x, float y)
{
	(void)x;
	(void)y;
}

void WINAPI game_D3DDevice_SetVerticalBlankCallback(port_d3dvblankcallback callback)
{
	dev_D3DDevice_SetVerticalBlankCallback(callback);
}

/* ---- the device made, made anew and given up ---- */

void WINAPI game_Direct3D_CreateDevice(UINT adapter, port_d3ddevtype type, void *window, DWORD flags,
	D3DPRESENT_PARAMETERS *parameters, struct D3DDevice **device)
{
	DIRECT(DEVICE_WAIT_OTHER);
	give_back();
	dev_Direct3D_CreateDevice(adapter, type, window, flags, parameters, device);
	words_read = port_device_words() ? port_device_words()->push : NULL;
	adopt();
}

void WINAPI game_D3DDevice_Reset(D3DPRESENT_PARAMETERS *parameters)
{
	DIRECT(DEVICE_WAIT_OTHER);
	give_back();
	dev_D3DDevice_Reset(parameters);
	adopt();
}

void WINAPI game_D3DDevice_Release(void)
{
	unsigned i;
	for (i = 0; i < PORT_TEXTURE_STAGES; i++)
	{
		game_D3DDevice_SetTexture(i, NULL);
		game_D3DDevice_SetPalette(i, NULL);
	}
	DIRECT(DEVICE_WAIT_OTHER);
	give_back();
	dev_D3DDevice_Release();
	words_read = NULL;
	original[PIECE_TARGET] = original[PIECE_DEPTH] = NULL;
}
