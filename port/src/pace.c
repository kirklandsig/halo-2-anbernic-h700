/* When pictures appear, and when the game begins them.

   The game's rules advance 30 times a second. In a level the console showed one
   picture for each tick, for two refreshes of the screen (its frame lock,
   function_12b0e0). Without the lock a fight here gave some 35 pictures a second,
   some for one refresh and some for three, and an eighth of the work went into
   pictures with nothing new in them. So in a level:

   - The game's lock is on (its display setting's interval, two refreshes).
   - The driver shows a finished picture no earlier than two refreshes after the
     one before it. A picture that is ready early waits, and that time covers a
     later one that takes longer.
   - The game begins a picture once the third last one is on the screen. A picture
     then has 100 ms from its beginning to its place on the screen, about what
     one took without the lock.
   - The game's count of refreshes follows the panel's own, not a 60 Hz clock.

   The driver shows a picture with one call, FBIOPAN_DISPLAY, on a thread of its
   own. It returns at the refresh from which the picture is seen. The ioctl below
   stands before the C library's (the program is first in the search order;
   build.sh exports the name).

   That thread also hands the GPU its work and hears what is done. While it waited
   here for a picture's time, 31 of 33 ms, the GPU got nothing new and nobody
   heard what it had finished. So it only leaves its wish and goes on, and a
   thread of our own waits and makes the call. The driver then counts the buffer
   of the picture before as free although it is still seen: before the window is
   drawn into, h2_pace_window waits until its buffer has left the screen.

   H2_FPS: 30 or unset, as above; 60, no lock and nothing held back.
   H2_AHEAD: the pictures begun and not yet seen, 3 unless given. */
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/fb.h>
#include <linux/futex.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include "pace.h"

/* the game's own */
extern unsigned char *game_options __asm__("?g_4e6948@@3PAUs_game_options_view@@A");         /* +8 what is played (1 the campaign, 2 a game of several players, 3 the menus), +0x1120 it runs */
extern struct { unsigned char flags[2]; short interval; } game_display_wanted __asm__("?g_device_setup_storage@@3Us_device_setup_storage@@A"),
	game_display_now __asm__("?g_runtime_device_configuration@@3Us_runtime_device_configuration@@A");
extern long long game_last_refresh __asm__("?g_4e6398@@3Us_connection_counter@@A");          /* the refresh the last picture ends on */
extern long long volatile game_refreshes __asm__("?g_counters_storage@@3Us_counters_storage@@A");    /* the refreshes so far */
extern long long game_wait_began __asm__("?g_4e63a8@@3_JA"), game_wait_ended __asm__("?g_4e63b0@@3_JA");
extern struct { short interval, wanted; unsigned char due; } game_timing __asm__("?g_frame_timing@@3Us_frame_timing@@A");

static atomic_int steps = 1;                  /* the refreshes each picture stays */
static atomic_uint finished;                  /* pictures seen, or that the driver will not show */
static atomic_uint changed;                   /* a word to sleep on: a picture was seen, a refresh was counted */
static atomic_uint appeared;                  /* pictures seen */
static struct { int fd; struct fb_var_screeninfo mode; } wishes[8];
static atomic_uint wished, granted;           /* the first is a word to sleep on */
static int own_thread, buffers = 2;
static unsigned swaps;                        /* pictures handed to the driver: its thread here */
static atomic_int shows;                      /* the driver shows pictures this way */
static int paced;                             /* the game's thread: this picture began when it was time for it */

/* the panel's refreshes: BASE + n * PERIOD */
static pthread_mutex_t panel = PTHREAD_MUTEX_INITIALIZER;
static long long base, period;
static int trust;                             /* calls in a row that returned where a refresh was expected, up to 32 */

static long long clock_ns(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000000000ll + t.tv_nsec;
}

static void sleep_to(long long ns)
{
	struct timespec const t = {ns / 1000000000, ns % 1000000000};
	while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, NULL) == EINTR)
	{
	}
}

static void tell(void)
{
	atomic_fetch_add(&changed, 1);
	syscall(SYS_futex, &changed, FUTEX_WAKE_PRIVATE, INT_MAX, NULL, NULL, 0);
}

/* up to 20 ms, or until something is told after SEEN was read */
static void listen(unsigned seen)
{
	struct { long s, ns; } const most = {0, 20000000};
	syscall(SYS_futex, &changed, FUTEX_WAIT_PRIVATE, seen, &most, NULL, 0);
}

static long long divide_near(long long a, long long b)
{
	return a >= 0 ? (a + b / 2) / b : -((-a + b / 2) / b);
}

long long h2_refresh_near(long long ns)
{
	long long at = 0;
	pthread_mutex_lock(&panel);
	if (trust >= 8)
		at = base + divide_near(ns - base, period) * period;
	pthread_mutex_unlock(&panel);
	return at;
}

/* A call returned at NS: the refresh's number. */
static long long refresh_seen(long long ns)
{
	long long n, off;
	pthread_mutex_lock(&panel);
	if (!base)
		base = ns;
	n = divide_near(ns - base, period);
	off = ns - base - n * period;
	if (llabs(off) < 1500000)
	{
		/* (a return is late by the time the thread took to wake, never early) */
		base += off < 0 ? off / 2 : off / 64;
		if (trust < 32)
			trust++;
	}
	else if (!trust || !--trust)
	{
		base = ns - n * period;
		trust = 0;
	}
	pthread_mutex_unlock(&panel);
	return n;
}

static int show(int fd, struct fb_var_screeninfo *v)
{
	static long long last;                    /* the refresh the last picture appeared at */
	static unsigned count, held, long_ones;
	int const stay = atomic_load_explicit(&steps, memory_order_relaxed);
	long long at, n;
	int result;
	if (!period)
	{
		char name[20] = "";
		double const dots = (double)(v->xres + v->left_margin + v->right_margin + v->hsync_len) *
			(v->yres + v->upper_margin + v->lower_margin + v->vsync_len);
		period = (long long)(dots * v->pixclock / 1000);
		if (period < 6000000 || period > 25000000)
			period = 16666667;
		prctl(PR_GET_NAME, name, 0, 0, 0);
		fprintf(stderr, "H2PACE the panel's refresh is %.4f ms, shown by thread %s\n", period / 1e6, name);
	}
	if (stay > 1)
	{
		pthread_mutex_lock(&panel);
		/* the call shows the picture at the next refresh: it waits until that is the right one */
		at = trust >= 8 ? base + (last + stay - 1) * period + 400000 : 0;
		pthread_mutex_unlock(&panel);
		n = clock_ns();
		if (at > n && at - n < 60000000)
		{
			held++;
			h2_mark(MARK_FLIP_HELD, 0);
			sleep_to(at);
		}
	}
	h2_mark(MARK_FLIP, v->yoffset);
	result = syscall(SYS_ioctl, fd, FBIOPAN_DISPLAY, v);
	h2_mark(MARK_FLIPPED, v->yoffset);
	n = refresh_seen(clock_ns());
	if (stay > 1 && n > last + stay)
		long_ones++;
	last = n;
	atomic_store_explicit(&shows, 1, memory_order_relaxed);
	atomic_fetch_add(&appeared, 1);
	atomic_fetch_add(&finished, 1);
	tell();
	if (!(++count % 600))
	{
		fprintf(stderr, "H2PACE %u pictures, %u held for their time, %u longer than %d refreshes, trust %d\n", count, held, long_ones, stay, trust);
		held = long_ones = 0;
	}
	return result;
}

static void *panel_thread(void *unused)
{
	unsigned n, refused = 0;
	(void)unused;
	prctl(PR_SET_NAME, "panel", 0, 0, 0);
	for (n = 0;; n++)
	{
		while (atomic_load(&wished) == n)
			syscall(SYS_futex, &wished, FUTEX_WAIT_PRIVATE, n, NULL, NULL, 0);
		if (show(wishes[n % 8].fd, &wishes[n % 8].mode) && refused++ < 10)
			fprintf(stderr, "H2PACE the screen does not take a picture (%d)\n", errno);
		atomic_store(&granted, n + 1);
	}
	return NULL;
}

static int shown_by_driver(int fd, struct fb_var_screeninfo *v)
{
	unsigned n;
	if (!own_thread)
		return show(fd, v);
	n = atomic_load(&wished);
	while (n - atomic_load(&granted) >= 8)    /* (never: h2_pace_window waits long before) */
		usleep(1000);
	wishes[n % 8].fd = fd;
	wishes[n % 8].mode = *v;
	atomic_store(&wished, n + 1);
	syscall(SYS_futex, &wished, FUTEX_WAKE_PRIVATE, 1, NULL, NULL, 0);
	return 0;
}

void h2_pace_window(void)
{
	static unsigned lost;                     /* handed over and never shown */
	unsigned shown = atomic_load(&granted);
	long long since = clock_ns();
	if (!own_thread)
		return;
	if ((int)(swaps - lost - atomic_load(&appeared)) < 0)
		lost = swaps - atomic_load(&appeared);
	h2_mark(MARK_GL_FENCE, 0);
	/* the next buffer is that of BUFFERS pictures ago, which is seen until the one after it is */
	for (;;)
	{
		unsigned const seen = atomic_load(&changed), now = atomic_load(&granted);
		if ((int)(swaps - lost - atomic_load(&appeared)) < buffers - 1)
			break;
		if (now != shown)
			shown = now, since = clock_ns();
		/* (only when nothing at all is on its way: a slow picture still comes) */
		else if (now == atomic_load(&wished) && clock_ns() - since > 1000000000)
		{
			lost = swaps - atomic_load(&appeared);
			fprintf(stderr, "H2PACE a picture never appeared\n");
			break;
		}
		listen(seen);
	}
	h2_mark(MARK_GL_FENCED, 0);
}

void h2_pace_swapped(void)
{
	swaps++;
}

void h2_pace_settle(void)
{
	int tries;
	for (tries = 0; tries < 300 && atomic_load(&granted) != atomic_load(&wished); tries++)
		usleep(1000);
}

int h2_ioctl(int fd, unsigned long request, ...) __asm__("ioctl");
int h2_ioctl(int fd, unsigned long request, ...)
{
	int result;
	va_list list;
	void *argument;
	va_start(list, request);
	argument = va_arg(list, void *);
	va_end(list);
	if (request == FBIOPAN_DISPLAY)
		return shown_by_driver(fd, argument);
	h2_mark(MARK_IOCTL, (unsigned)request);
	result = syscall(SYS_ioctl, fd, request, argument);
	h2_mark(MARK_IOCTL_DONE, (unsigned)request);
	return result;
}

void h2_pace_unshown(void)
{
	h2_mark(MARK_GL_UNSHOWN, 0);
	atomic_fetch_add(&finished, 1);
	tell();
}

void h2_pace_blank(void)
{
	tell();
}

void h2_pace_game(void)
{
	static int locked = -1;
	static unsigned begun, ahead = 3;
	int const level = game_options && game_options[0x1120] && (*(int const *)(game_options + 8) == 1 || *(int const *)(game_options + 8) == 2);
	unsigned seen;
	int tries;
	if (locked < 0)
	{
		char const *fps = getenv("H2_FPS"), *more = getenv("H2_AHEAD");
		locked = !(fps && atoi(fps) == 60);
		if (more && atoi(more) > 0)
			ahead = atoi(more);
		fprintf(stderr, "H2PACE %s, %u pictures ahead\n", locked ? "two refreshes a picture in a level" : "no lock", ahead);
	}
	begun++;
	/* (both settings at once: the game makes the device again where they differ) */
	if (locked && game_display_now.interval == game_display_wanted.interval && (game_display_now.interval == 1 || game_display_now.interval == 2) &&
		game_display_now.interval != (level ? 2 : 1))
		game_display_now.interval = game_display_wanted.interval = level ? 2 : 1;
	atomic_store_explicit(&steps, locked && level ? 2 : 1, memory_order_relaxed);
	paced = 0;
	if (!locked || !level || !atomic_load_explicit(&shows, memory_order_relaxed))
		return;
	h2_mark(MARK_GAME_PACE, 0);
	/* the third last picture on the screen (at most a quarter of a second: nothing else depends on it) */
	for (tries = 0; tries < 12 && !paced; tries++)
	{
		seen = atomic_load(&changed);
		if ((int)(begun - atomic_load(&finished)) < (int)ahead)
			paced = 1;
		else
			listen(seen);
	}
	/* (one that never got to the screen must not hold up all those behind it) */
	if (!paced || (int)(begun - atomic_load(&finished)) < 0)
		begun = atomic_load(&finished) + (paced ? 0 : ahead - 1);
	h2_mark(MARK_GAME_PACED, 0);
}

/* The game's own function (0x12b2e0), before each of its pictures is presented:
   it waits for the refresh before the one the last picture asked for, and notes
   whether a picture is due. The game's body looks at the count in a loop; this
   one sleeps. A picture that began when it was time for it goes on at once: the
   screen gives the pace then, and the wait would only make the picture older. */
void game_wait(void) __asm__("?main_time_wait_for_vblank@@YIXXZ");
void game_wait(void)
{
	long long elapsed;
	game_wait_began = game_refreshes + 1;
	while (!paced && game_refreshes < game_last_refresh - 1)
	{
		unsigned const seen = atomic_load(&changed);
		if (game_refreshes >= game_last_refresh - 1)
			break;
		listen(seen);
	}
	game_wait_ended = game_refreshes + 1;
	elapsed = game_wait_ended - game_last_refresh;
	game_timing.due = game_timing.interval > 0 && elapsed <= 0;
}

struct h2_panel h2_panel = {720, 720};

struct h2_rect h2_on_panel(int width, int height)
{
	struct h2_rect r = {0, 0, width, height};
	if (r.w * 3 > r.h * 4)
		r.w = r.h * 4 / 3;
	else
		r.h = r.w * 3 / 4;
	r.x = (width - r.w) / 2;
	r.y = (height - r.h) / 2;
	return r;
}

/* The driver takes as many buffers as the screen's memory has pictures' rows. With
   two, the last step of a picture (its copy to the screen) waits until the one
   before it is seen, and by then the GPU has begun the next picture's work. */
int h2_pace_screens(int want)
{
	static struct fb_var_screeninfo old;
	static int changed_it;
	struct fb_var_screeninfo v;
	struct fb_fix_screeninfo f;
	int const fd = open("/dev/fb0", O_RDWR | O_CLOEXEC);
	int result = 0;
	if (fd < 0)
		return 0;
	if (!syscall(SYS_ioctl, fd, FBIOGET_VSCREENINFO, &v) && v.xres && v.yres)
		h2_panel = (struct h2_panel){v.xres, v.yres};
	if (!want)
	{
		h2_pace_settle();
		if (changed_it && !syscall(SYS_ioctl, fd, FBIOPUT_VSCREENINFO, &old))
			changed_it = 0;
	}
	else if (!syscall(SYS_ioctl, fd, FBIOGET_VSCREENINFO, &v) && !syscall(SYS_ioctl, fd, FBIOGET_FSCREENINFO, &f) && v.yres)
	{
		if (v.yres_virtual < v.yres * want && (unsigned long long)v.yres * want * f.line_length <= f.smem_len)
		{
			old = v;
			v.yres_virtual = v.yres * want;
			changed_it = !syscall(SYS_ioctl, fd, FBIOPUT_VSCREENINFO, &v);
			if (syscall(SYS_ioctl, fd, FBIOGET_VSCREENINFO, &v))    /* (what it is now) */
				v = old;
		}
		result = v.yres_virtual / v.yres;
		buffers = result > 2 ? result : 2;
		if (!own_thread && !(getenv("H2_PANEL_THREAD") && *getenv("H2_PANEL_THREAD") == '0'))
		{
			pthread_t thread;
			own_thread = !pthread_create(&thread, NULL, panel_thread, NULL);
			if (own_thread)
				pthread_detach(thread);
		}
		fprintf(stderr, "H2PACE %d pictures fit in the screen's memory%s\n", result, changed_it ? " now" : "");
	}
	close(fd);
	return result;
}
