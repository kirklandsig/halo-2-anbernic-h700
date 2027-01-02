/* port/graphics/graphics_raster.c: the triangles of a draw. A primitive's
   vertices, as the vertex stage left them (graphics_program.c), become
   triangles in the window, and the software rasteriser draws them into a
   target's memory: the headless device's drawing, and the reference the
   drawing backend's pipeline is checked against (graphics_vulkan.c draws
   the same triangles, and with HALO2_PORT_GRAPHICS_CHECK every frame is
   compared byte for byte).

   The rules both follow, the common ones of the public graphics
   interfaces (the backend's device follows them itself):
   - A pixel is drawn when its centre is inside the triangle. The game's
     programs put a pixel's centre at its corner plus a half: function_12fa0
     adds 0.5 to the window offset it gives the program (register -85).
   - A corner's place is taken to 1/256 of a pixel (the nearest step,
     ties to the even one), as the backend's software device does.
   - A centre exactly on an edge is drawn for the triangle whose top or
     left edge it is, so two triangles that share an edge draw each pixel
     along it once.
   - The colour is the corners' colours, weighed by where the centre lies
     (plane equations through the three corners, taken from the first
     corner, in single precision), as a byte: the value times 255 to the
     nearest whole number, a value exactly half-way going to the lower
     (PORT_RASTER_NUDGE, graphics.h). The backend's device weighs in its
     own way; where the two land either side of a rounding point the byte
     differs by one (the test's frame of 300 random triangles and 21
     blended polygons: one pixel in 307,200), which the check counts apart
     from real differences.
   - A triangle whose corners have different w (a 3D draw: the game's
     programs leave w in the position output) has its colours and texture
     coordinates weighed through 1/w: each corner's share of the pixel on
     the screen times its 1/w, over the sum of the three, so a texture
     lies still on a surface that goes into the depth. The shares come
     from the same edge values that decide the pixel, so a pixel never
     gets a value from outside the triangle. With one w at all three
     corners (the text, the screen rectangles) the planes above are used,
     as before.
   - A triangle with a corner far outside the window is cut at the guard
     lines first, for both paths (port_clip_guard below), so the
     backend's device is never given one it would cut itself.
   Without the pixel stage each pixel gets the colour; with it (a pixel
   program, a blend, the alpha test, the depth or the stencil test set:
   graphics_pixel.c) the stencil and depth tests come first (after the
   pixel's alpha when a failing test would change the stencil and the
   alpha test is on), the colour goes through the textures and the
   program, then the alpha test and the blend with the pixel already
   there; a pixel that passes writes its depth and its stencil operation.
   Then the colour word's bytes the game's write mask covers alone
   (D3DRS_COLORWRITEENABLE: one bit per byte of the word, 0x1010101 the
   four, 0x10101 the three colours without the alpha at the top).

   A large draw is shared between threads by rows: bands of
   PORT_RASTER_BAND_ROWS rows dealt round in turn, the drawing thread
   taking the first. Each thread goes through every triangle of the draw
   in order and works the pixels of its own rows alone, with its own copy
   of the draw's pixel state and its own counts (added up after the draw),
   and the drawing thread's floating-point environment; so each pixel is
   worked exactly as by one thread, its tests, blend and writes in the
   draw's order, and the target's bytes are the same. The threads:
   HALO2_PORT_RASTER_THREADS (1 for none), else the host's processors, at
   most PORT_RASTER_THREADS_AT_MOST. (Round 251: the queued draws'
   threads, further down, are up to PORT_PIPE_THREADS_AT_MOST, those past
   the sixteenth at work only while the host has processors for them.) */

#define _GNU_SOURCE
#include <fenv.h>
#include <limits.h>
#include <math.h>
#include <stddef.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#define SIMDE_ENABLE_NATIVE_ALIASES
#include <simde/x86/sse2.h>   /* round 252: the list copy's streaming stores */

#include "graphics.h"
static float clip_constants[12][4];
static struct port_pixel_counts worker_counts;
#define port_pixel_counts worker_counts
 /* port_host_fault_stack */

/* four floats, four whole numbers (round 237; at the top since round 242,
   for the guard lines' tests) */
typedef float port_raster_vec __attribute__((vector_size(16)));
typedef int port_raster_ivec __attribute__((vector_size(16)));

/* ---- assembling ---- */

static void port_triangle_of(struct port_triangle *out, struct port_vertex_out const *a, struct port_vertex_out const *b,
	struct port_vertex_out const *c)
{
	struct port_vertex_out const *corner[3];
	int i;
	corner[0] = a;
	corner[1] = b;
	corner[2] = c;
	for (i = 0; i < 3; i++)
	{
		out->x[i] = corner[i]->x;
		out->y[i] = corner[i]->y;
		out->z[i] = corner[i]->z;
		out->w[i] = corner[i]->w;
		memcpy(out->color[i], corner[i]->color, sizeof(out->color[i]));
		memcpy(out->specular[i], corner[i]->specular, sizeof(out->specular[i]));
		memcpy(out->texture[i], corner[i]->texture, sizeof(out->texture[i]));
		out->fog[i] = corner[i]->fog;
	}
}

/* the cull mode: the game draws its text and its screen rectangles with
   0x901 (function_35b90, function_043a40) as quads and fans whose corners
   go round clockwise on the screen (function_1f3a0: top left, top right,
   bottom right, bottom left; function_36880 the same), and those are
   drawn: so 0x901 drops the triangles that turn the other way, and 0x900
   (function_116b00 writes it as 0x901 - 1) those that turn clockwise. The
   turn is taken from the corners in the window, y downwards. */
/* (round 252: the turn's test as a call of its own, the cull's and the
   assembly's: 1 when the mode drops a triangle with these corners) */
static inline __attribute__((always_inline)) int port_cull_drops(float x0, float y0, float x1, float y1, float x2,
	float y2, DWORD mode)
{
	float area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
	int clockwise = area > 0.0f;
	return (mode == D3DCULL_CCW && !clockwise) || (mode == D3DCULL_CW && clockwise);
}

/* ---- round 252 (speed): the cull at the assembly ----

   A draw's triangles were written three times on the device's thread:
   put together from the vertices (port_assemble: every triangle, 348
   bytes each), moved down over the ones the cull dropped (port_cull: a
   copy of each one kept after the first one dropped), and copied into the
   queue. In map C's steady scene the cull drops about half of what the
   assembly makes.

   port_assemble now leaves out, as it goes, a triangle the cull would
   drop: it is never written and the kept ones are never moved. The test
   is the cull's own (port_cull_drops, on the vertices' places, which are
   the triangle's corners bit for bit). Between the assembly and the cull
   the device may cut the list (graphics_target.c: at the near plane with
   the depth test on w, at the depth range on z with
   D3DRS_DEPTHCLIPCONTROL's bit 0, at the eye's plane with no depth test)
   and counts the triangles on z with a corner at or behind the eye. Each
   cut takes a triangle wholly inside its bound as it is, in its place in
   the order, so a triangle left out here is one that:
   - has every corner's x, y, z and w finite (the eye's cut leaves out the
     others first and counts them apart);
   - has every w at or past the eye's plane (PORT_EYE_NEAR, so above 0:
     not one of those counted on z) and, with D3DRS_ZENABLE 2, at or past
     the near plane the device will cut at (the device's plane as
     port_pixel_clip_planes reads it, 1 where it has none);
   - with D3DRS_ZENABLE 1 and the depth clip's bit set, has every corner
     inside both bounds of the depth range (port_depth_bound_distance, the
     cut's own test).
   Such a triangle reaches the cull unchanged whichever cut comes, and the
   cull drops it; left out here, the list the cull leaves is the same,
   triangle for triangle. The states are read here as the device reads
   them a few lines later, on the same thread with no call of the game's
   between. Where a list would come out empty its first triangle is put
   back for the cull to drop, so the device takes the same path as before
   (a draw with no triangle put together is counted apart). The count of
   culled triangles is the same: those left out here are added to it.

   HALO2_PORT_RASTER_CULL: unset or 1, this; 0, every triangle put
   together and the cull alone drops; check, every triangle put together,
   the ones this would leave out kept beside the list, and at the cull
   each of them looked for, in order, among the triangles the cull drops:
   one not found there bit for bit is counted and told on the error output
   ("graphics: raster cull check: ..."; the counts are also in the
   "raster cull:" notes line every 4096 waits, with the queue's notes).

   Measured (a 420 s campaign run alone on the machine, map C's steady
   scene of 697 draws a frame, the device's thread's processor time a
   frame by function, the round's start files against this):
   - 132 million of the run's 138 million culled triangles were left out
     here (96%; the others are on lines and points' draws, or near a cut);
   - port_cull 0.29 ms a frame to 0.09; port_assemble 1.24 ms to 1.21:
     its writes of the dropped triangles went to a list the cache holds,
     and reading the vertices, which it still does for every triangle, is
     most of its time;
   - the device's thread 29.98 ms a frame to 29.62 with the named copy
     below (port_raster_list_copy); 26.35 frames a second to 26.54, the
     runs' own spread.
   Tried forms: none other; the test on the vertices' places is the
   cull's own, so the dropped list is the same bit for bit. */
struct port_early_cull
{
	int on;             /* 0 off, 1 leaves out, 2 the check */
	DWORD mode;         /* D3DRS_CULLMODE */
	float w_least;      /* every corner's w at least this */
	int z_range;        /* the cut at the depth range may come */
	unsigned left;      /* triangles left out so far in this list */
	struct port_vertex_out const *first[3];   /* the first one left out */
};

static int port_early_mode_value = -1;
/* the triangles left out at the assembly; the check's: those compared at
   the cull, and those of them the cull did not drop as they were */
static unsigned long port_early_left, port_early_checked, port_early_different;
/* the check's copies of the triangles the assembly would leave out */
static struct port_triangle *port_early_kept;
static unsigned port_early_kept_count, port_early_kept_room;

static __attribute__((noinline)) int port_early_mode_read(void)
{
	char const *asked = getenv("HALO2_PORT_RASTER_CULL");
	int mode = asked && strcmp(asked, "0") == 0 ? 0 : asked && strcmp(asked, "check") == 0 ? 2 : 1;
	port_early_mode_value = mode;
	return mode;
}

static inline __attribute__((always_inline)) int port_early_mode(void)
{
	int mode = port_early_mode_value;
	return mode >= 0 ? mode : port_early_mode_read();
}

static void port_early_report(char const *when)
{
	fprintf(stderr, "graphics: raster cull check: %s%lu triangles the assembly would leave out, %lu of them not "
		"dropped by the cull as they were\n", when, port_early_checked, port_early_different);
}

__attribute__((destructor)) static void port_early_last_report(void)
{
	if (port_early_mode_value == 2)
		port_early_report("at the end, ");
}

/* the check, at the cull: every triangle the assembly kept a copy of is
   one the cull drops now, the same bits, in the same order */
static __attribute__((noinline)) void port_early_check(struct port_triangle const *triangles, unsigned count, DWORD mode)
{
	unsigned next = 0, i;
	unsigned long different;
	for (i = 0; i < count && next < port_early_kept_count; i++)
	{
		struct port_triangle const *t = &triangles[i];
		if ((mode == D3DCULL_CW || mode == D3DCULL_CCW) &&
			port_cull_drops(t->x[0], t->y[0], t->x[1], t->y[1], t->x[2], t->y[2], mode) &&
			!memcmp(t, &port_early_kept[next], sizeof(*t)))
			next++;
	}
	different = port_early_kept_count - next;
	port_early_checked += port_early_kept_count;
	port_early_different += different;
	port_early_kept_count = 0;
	if (different && port_early_different - different < 20)
		port_early_report("");
}

/* the check's copy of a triangle the assembly would leave out */
static __attribute__((noinline)) void port_early_keep(struct port_triangle const *triangle)
{
	if (port_early_kept_count == port_early_kept_room)
	{
		unsigned room = port_early_kept_room ? 2 * port_early_kept_room : 256;
		struct port_triangle *more = realloc(port_early_kept, (size_t)room * sizeof(*more));
		if (!more)
		{
			/* no room for the copy: told as a triangle not found */
			port_early_checked++;
			port_early_different++;
			return;
		}
		port_early_kept = more;
		port_early_kept_room = room;
	}
	port_early_kept[port_early_kept_count++] = *triangle;
}

unsigned port_cull(struct port_triangle *triangles, unsigned count, DWORD mode)
{
	unsigned kept = 0, i;
	if (port_early_mode_value == 2)
		port_early_check(triangles, count, mode);
	if (mode != D3DCULL_CW && mode != D3DCULL_CCW)
		return count;
	for (i = 0; i < count; i++)
	{
		struct port_triangle const *t = &triangles[i];
		if (port_cull_drops(t->x[0], t->y[0], t->x[1], t->y[1], t->x[2], t->y[2], mode))
		{
			port_pixel_counts.culled++;
			continue;
		}
		if (kept != i)
			triangles[kept] = triangles[i];
		kept++;
	}
	return kept;
}

/* the near plane. The game's vertex programs end in the window: x times
   the scale over w plus the centre, for x, y and z, the scale and centre
   being function_12fa0's registers -86 and -85 (the game's programs read
   them as constants 10 and 11 in their last instructions, the window
   transform the built-in g_43f2b0 ends with too). So a corner's place
   before the division is the window place less the centre, times w over
   the scale; a triangle is cut where w reaches the near plane along its
   edges (every output weighed there as well), and the pieces go back to
   the window the same way. */
#define PORT_CLIP_PARTS 29   /* x, y, z, w, colour 4, specular 4, textures 16, fog */

/* the order of an edge's two ends, by their places before the division
   (x, then y, z, w): a cut works a new corner from the end that comes
   first, so the two triangles that share an edge, which go along it in
   opposite directions, get the same corner on it and still meet there */
static int port_clip_before(float const a[PORT_CLIP_PARTS], float const b[PORT_CLIP_PARTS])
{
	int k;
	for (k = 0; k < 4; k++)
		if (a[k] != b[k])
			return a[k] < b[k];
	return 0;
}

static void port_unproject(struct port_triangle const *t, int i, float const scale[3], float const centre[3],
	float out[PORT_CLIP_PARTS])
{
	out[0] = (t->x[i] - centre[0]) * t->w[i] / scale[0];
	out[1] = (t->y[i] - centre[1]) * t->w[i] / scale[1];
	out[2] = (t->z[i] - centre[2]) * t->w[i] / scale[2];
	out[3] = t->w[i];
	memcpy(&out[4], t->color[i], 4 * sizeof(float));
	memcpy(&out[8], t->specular[i], 4 * sizeof(float));
	memcpy(&out[12], t->texture[i], 16 * sizeof(float));
	out[28] = t->fog[i];
}

static void port_project(struct port_triangle *t, int i, float const in[PORT_CLIP_PARTS], float const scale[3],
	float const centre[3])
{
	float over = 1.0f / in[3];
	t->x[i] = in[0] * scale[0] * over + centre[0];
	t->y[i] = in[1] * scale[1] * over + centre[1];
	t->z[i] = in[2] * scale[2] * over + centre[2];
	t->w[i] = in[3];
	memcpy(t->color[i], &in[4], 4 * sizeof(float));
	memcpy(t->specular[i], &in[8], 4 * sizeof(float));
	memcpy(t->texture[i], &in[12], 16 * sizeof(float));
	t->fog[i] = in[28];
}

/* the cut at the plane where w is near, each triangle cut counted in
   cuts: port_clip_near's, and port_clip_eye's for the draws with no depth
   test */
static unsigned port_clip_w(struct port_triangle const *triangles, unsigned count, struct port_triangle *out, float near,
	unsigned long *cuts)
{
	float const *scale = clip_constants[10], *centre = clip_constants[11];
	unsigned made = 0, t;
	for (t = 0; t < count; t++)
	{
		struct port_triangle const *triangle = &triangles[t];
		float corner[3][PORT_CLIP_PARTS], polygon[4][PORT_CLIP_PARTS];
		int inside[3], i, n = 0;
		for (i = 0; i < 3; i++)
			inside[i] = triangle->w[i] >= near;
		if (inside[0] && inside[1] && inside[2])
		{
			out[made++] = *triangle;
			continue;
		}
		(*cuts)++;
		if ((!inside[0] && !inside[1] && !inside[2]) || scale[0] == 0.0f || scale[1] == 0.0f || scale[2] == 0.0f)
			continue;
		for (i = 0; i < 3; i++)
			port_unproject(triangle, i, scale, centre, corner[i]);
		/* the corners past the plane, in order, and where each edge
		   crosses it */
		for (i = 0; i < 3; i++)
		{
			int j = (i + 1) % 3, k;
			if (inside[i])
				memcpy(polygon[n++], corner[i], sizeof(corner[i]));
			if (inside[i] != inside[j])
			{
				int i_first = port_clip_before(corner[i], corner[j]);
				float const *first = i_first ? corner[i] : corner[j], *second = i_first ? corner[j] : corner[i];
				float along = (near - first[3]) / (second[3] - first[3]);
				for (k = 0; k < PORT_CLIP_PARTS; k++)
					polygon[n][k] = first[k] + (second[k] - first[k]) * along;
				polygon[n][3] = near;
				n++;
			}
		}
		for (i = 1; i + 1 < n; i++)
		{
			struct port_triangle *piece = &out[made++];
			port_project(piece, 0, polygon[0], scale, centre);
			port_project(piece, 1, polygon[i], scale, centre);
			port_project(piece, 2, polygon[i + 1], scale, centre);
		}
	}
	return made;
}

unsigned port_clip_near(struct port_triangle const *triangles, unsigned count, struct port_triangle *out, float near)
{
	return port_clip_w(triangles, count, out, near, &port_pixel_counts.near_cut);
}

/* the eye's plane for the draws with no depth test (round 346). The
   triangles of a draw with no depth test were drawn wherever their
   corners' window places lay, whatever their w: a corner at or behind the
   eye (w at or below 0) has a window place mirrored through the centre,
   so a triangle across the eye's plane was drawn through infinity (its
   corners' places joined the wrong way round, over the part of the screen
   it does not reach), and one wholly behind the eye was drawn mirrored.
   No device draws either: what lies at or behind the eye has no place on
   the screen. A whole game's run (round 346) found millions of such
   triangles in the second level's draws with no depth test, most of them
   with corners of no number (NaN) at all.
   So, before the cull and for both paths alike: a triangle with a corner
   whose x, y, z or w is no finite number has no place and is left out;
   the rest are cut where w reaches PORT_EYE_NEAR, a little before the eye
   (no depth test gives a near plane of its own), as the near plane cuts
   them (port_clip_w): those wholly before it are left out, those across it
   cut into one or two whose new corners lie far out (the guard lines cut
   them next). A draw whose corners all lie past it is as before. */
int port_eye_cut_needed(struct port_triangle const *triangles, unsigned count)
{
	unsigned t;
	int i;
	for (t = 0; t < count; t++)
		for (i = 0; i < 3; i++)
			if (!(triangles[t].w[i] >= PORT_EYE_NEAR) || !isfinite(triangles[t].w[i]) ||
				!isfinite(triangles[t].x[i]) || !isfinite(triangles[t].y[i]) || !isfinite(triangles[t].z[i]))
				return 1;
	return 0;
}

unsigned port_clip_eye(struct port_triangle const *triangles, unsigned count, struct port_triangle *out)
{
	unsigned made = 0, t;
	for (t = 0; t < count; t++)
	{
		struct port_triangle const *triangle = &triangles[t];
		int i, placed = 1;
		for (i = 0; i < 3; i++)
			if (!isfinite(triangle->w[i]) || !isfinite(triangle->x[i]) || !isfinite(triangle->y[i]) ||
				!isfinite(triangle->z[i]))
				placed = 0;
		if (!placed)
		{
			port_pixel_counts.eye_placeless++;
			continue;
		}
		made += port_clip_w(triangle, 1, out + made, PORT_EYE_NEAR, &port_pixel_counts.eye_cut);
	}
	return made;
}

/* the counts of the eye's cut, for the tests: triangles cut, and left
   out with a corner of no finite place (round 346) */
void port_eye_counts(unsigned long counts[2])
{
	counts[0] = port_pixel_counts.eye_cut;
	counts[1] = port_pixel_counts.eye_placeless;
}

/* the depth range on z (round 345). With the depth test on the window z
   (D3DRS_ZENABLE 1) and D3DRS_DEPTHCLIPCONTROL's bit 0 set, which the
   light passes that draw the casters into the shadow map set
   (function_0495e0: 1, or 0x10 when g_4ba014's bit 4 is set), a pixel
   whose depth lies before 0 or past the largest is left out, not held at
   the end. The cut is made on the triangle, before the division, as the
   near plane's: a corner's window z times its w, z w, is a sum of its
   place before the division (x, y, z, w) and so changes evenly along an
   edge there; the depth range is 0 <= z w <= largest w. That also leaves
   out every part of a triangle at or behind the eye (w at or below 0:
   both bounds hold only where w is not negative), which the window place
   of such a corner cannot show: a light's casters in the second level
   reach behind the light, and their corners came out with window z near
   -2e9 and 3e9, spread across the whole map (round 345). One bound at a
   time: lo 1 keeps z w >= 0, lo 0 keeps z w <= largest w; a corner on
   neither side of a bound (w and z w both 0) has no window place, and the
   rasteriser drops its triangle (port_snap_with). */
/* (round 252: a corner's distance from a bound, the cut's and the
   assembly's: inside where it is not below 0) */
static inline __attribute__((always_inline)) float port_depth_bound_distance(float z, float w, int lo, float largest)
{
	float zw = z * w;
	return lo ? zw : largest * w - zw;
}

static unsigned port_clip_depth_bound(struct port_triangle const *triangles, unsigned count, struct port_triangle *out,
	int lo, float largest)
{
	float const *scale = clip_constants[10], *centre = clip_constants[11];
	unsigned made = 0, t;
	for (t = 0; t < count; t++)
	{
		struct port_triangle const *triangle = &triangles[t];
		float corner[3][PORT_CLIP_PARTS], polygon[4][PORT_CLIP_PARTS], distance[3];
		int inside[3], i, n = 0;
		/* the bound's distance, 0 where the cut puts a corner: z w is the
		   place before the division's z times the scale plus w times the
		   centre, so it changes evenly along an edge as that place does */
		for (i = 0; i < 3; i++)
		{
			distance[i] = port_depth_bound_distance(triangle->z[i], triangle->w[i], lo, largest);
			inside[i] = distance[i] >= 0.0f;
		}
		if (inside[0] && inside[1] && inside[2])
		{
			out[made++] = *triangle;
			continue;
		}
		port_pixel_counts.depth_range_cut++;
		if ((!inside[0] && !inside[1] && !inside[2]) || scale[0] == 0.0f || scale[1] == 0.0f || scale[2] == 0.0f)
			continue;
		for (i = 0; i < 3; i++)
			port_unproject(triangle, i, scale, centre, corner[i]);
		for (i = 0; i < 3; i++)
		{
			int j = (i + 1) % 3, k;
			if (inside[i])
				memcpy(polygon[n++], corner[i], sizeof(corner[i]));
			if (inside[i] != inside[j])
			{
				int i_first = port_clip_before(corner[i], corner[j]);
				float const *first = i_first ? corner[i] : corner[j], *second = i_first ? corner[j] : corner[i];
				float d_first = i_first ? distance[i] : distance[j], d_second = i_first ? distance[j] : distance[i];
				float along = d_first / (d_first - d_second);
				for (k = 0; k < PORT_CLIP_PARTS; k++)
					polygon[n][k] = first[k] + (second[k] - first[k]) * along;
				n++;
			}
		}
		for (i = 1; i + 1 < n; i++)
		{
			struct port_triangle *piece = &out[made++];
			port_project(piece, 0, polygon[0], scale, centre);
			port_project(piece, 1, polygon[i], scale, centre);
			port_project(piece, 2, polygon[i + 1], scale, centre);
		}
	}
	return made;
}

unsigned port_clip_depth_range(struct port_triangle const *triangles, unsigned count, struct port_triangle *out,
	struct port_triangle *between, float largest)
{
	unsigned made = port_clip_depth_bound(triangles, count, between, 1, 0.0f);
	return port_clip_depth_bound(between, made, out, 0, largest);
}

/* the guard lines. A triangle with a corner far outside the window (the
   ground under the eye, cut at the near plane, has corners thousands of
   pixels out) is cut at four lines, PORT_GUARD pixels either side of the
   window's first pixel in x and in y. The drawing backend's viewport
   reaches a pixel further (graphics_vulkan.c), so its host device is never
   given a triangle it would cut itself, with corners of its own making;
   both paths draw the pieces made here, from the same corners. The
   headless device draws them too: the picture does not depend on which
   path draws, and a corner too far out for the rasteriser's steps
   (port_snap_with) no longer drops its triangle.

   The cut is made before the division, as the near plane's is: a corner's
   x, y and z times its w, and w, and its outputs change evenly along an
   edge there. A new corner on an edge is worked from the edge's two ends
   alone and always from the same end first (port_clip_before), so two
   triangles that share the edge get the same corner and their pieces
   still meet along it. A
   triangle with a corner at or behind the eye, or with a place that is no
   number, is left as it is. */
struct port_guard_corner
{
	float part[PORT_CLIP_PARTS];   /* x w, y w, z w, w, then the outputs as port_unproject lays them */
	int source;                    /* the triangle's own corner (0 to 2); -1: one the cut made */
};

/* one line: the side where sign times x (axis 0) or y (axis 1) is at most
   the guard is kept, which before the division is guard * w - sign * part
   at least 0. in has n corners, out room for n + 1; how many are left */
static int port_guard_line(struct port_guard_corner const *in, int n, struct port_guard_corner *out, int axis,
	float sign, float guard)
{
	int made = 0, i, k;
	for (i = 0; i < n; i++)
	{
		struct port_guard_corner const *a = &in[i], *b = &in[(i + 1) % n];
		float da = guard * a->part[3] - sign * a->part[axis], db = guard * b->part[3] - sign * b->part[axis];
		if (da >= 0.0f)
			out[made++] = *a;
		if ((da >= 0.0f) != (db >= 0.0f))
		{
			int a_first = port_clip_before(a->part, b->part);
			struct port_guard_corner const *first = a_first ? a : b, *second = a_first ? b : a;
			float df = a_first ? da : db, ds = a_first ? db : da;
			float along = df / (df - ds);
			for (k = 0; k < PORT_CLIP_PARTS; k++)
				out[made].part[k] = first->part[k] + (second->part[k] - first->part[k]) * along;
			out[made].source = -1;
			made++;
		}
	}
	return made;
}

/* round 242 (speed): 1 when every corner is on the kept side of a line
   (port_guard_line's own test on each, the same steps on the same
   numbers) */
static int port_guard_keeps_all(struct port_guard_corner const *in, int n, int axis, float sign, float guard)
{
	int i;
	for (i = 0; i < n; i++)
		if (!(guard * in[i].part[3] - sign * in[i].part[axis] >= 0.0f))
			return 0;
	return 1;
}

static void port_guard_corner_of(struct port_triangle *piece, int i, struct port_guard_corner const *corner,
	struct port_triangle const *from)
{
	if (corner->source >= 0)
	{
		int c = corner->source;
		piece->x[i] = from->x[c];
		piece->y[i] = from->y[c];
		piece->z[i] = from->z[c];
		piece->w[i] = from->w[c];
	}
	else
	{
		piece->x[i] = corner->part[0] / corner->part[3];
		piece->y[i] = corner->part[1] / corner->part[3];
		piece->z[i] = corner->part[2] / corner->part[3];
		piece->w[i] = corner->part[3];
	}
	memcpy(piece->color[i], &corner->part[4], 4 * sizeof(float));
	memcpy(piece->specular[i], &corner->part[8], 4 * sizeof(float));
	memcpy(piece->texture[i], &corner->part[12], 16 * sizeof(float));
	piece->fog[i] = corner->part[28];
}

/* whether a triangle is cut at the guard lines: a corner beyond one, every
   corner before the eye, every place a number. Round 242 (speed): the
   twelve numbers (x, y, z and w of the three corners, one after another
   in the triangle) tested side by side, where before each corner was
   tested in turn: finite as its exponent bits not all set (isfinite's
   answer), a finite w above 0 as its bits above 0 as a signed whole number
   (the answer the compiled scalar test gives in every mode of the SSE
   unit: the compiler made it a test of the bits, so a tiny w counts as
   above 0 even with denormals taken as zero), and the size of x and y
   above the guard the same compare as before on the same float. The
   answer is 0 when any corner fails a test, else whether any is beyond,
   which does not depend on the order the tests are made in, so it is the
   same for every triangle. */
typedef char port_guard_numbers_in_a_row[offsetof(struct port_triangle, w) ==
	offsetof(struct port_triangle, x) + 9 * sizeof(float) ? 1 : -1];

static int port_guard_cuts(struct port_triangle const *t, float guard)
{
	port_raster_ivec const exponent = { 0x7f800000, 0x7f800000, 0x7f800000, 0x7f800000 };
	port_raster_ivec const size = { 0x7fffffff, 0x7fffffff, 0x7fffffff, 0x7fffffff };
	port_raster_vec a, b, c, g = { guard, guard, guard, guard };
	port_raster_ivec ai, bi, ci, bad, beyond, nothing = { 0, 0, 0, 0 };
	memcpy(&a, &t->x[0], sizeof(a));   /* x0 x1 x2 y0 */
	memcpy(&b, &t->y[1], sizeof(b));   /* y1 y2 z0 z1 */
	memcpy(&c, &t->z[2], sizeof(c));   /* z2 w0 w1 w2 */
	ai = (port_raster_ivec)a;
	bi = (port_raster_ivec)b;
	ci = (port_raster_ivec)c;
	bad = ((ai & exponent) == exponent) | ((bi & exponent) == exponent) | ((ci & exponent) == exponent) |
		(~(ci > nothing) & (port_raster_ivec){ 0, -1, -1, -1 });
	if (_mm_movemask_ps((__m128)bad))
		return 0;
	beyond = ((port_raster_vec)(ai & size) > g) | (((port_raster_vec)(bi & size) > g) & (port_raster_ivec){ -1, -1, 0, 0 });
	return _mm_movemask_ps((__m128)beyond) != 0;
}

unsigned port_guard_count(struct port_triangle const *triangles, unsigned count, float guard)
{
	unsigned cuts = 0, t;
	for (t = 0; t < count; t++)
		cuts += (unsigned)port_guard_cuts(&triangles[t], guard);
	return cuts;
}

unsigned port_clip_guard(struct port_triangle const *triangles, unsigned count, struct port_triangle *out, float guard)
{
	unsigned made = 0, t;
	for (t = 0; t < count; t++)
	{
		struct port_triangle const *triangle = &triangles[t];
		struct port_guard_corner a[8], b[8], *in = a, *other = b, *swap;
		int n = 3, i, line;
		if (!port_guard_cuts(triangle, guard))
		{
			out[made++] = *triangle;
			continue;
		}
		port_pixel_counts.guard_cut++;
		for (i = 0; i < 3; i++)
		{
			a[i].part[0] = triangle->x[i] * triangle->w[i];
			a[i].part[1] = triangle->y[i] * triangle->w[i];
			a[i].part[2] = triangle->z[i] * triangle->w[i];
			a[i].part[3] = triangle->w[i];
			memcpy(&a[i].part[4], triangle->color[i], 4 * sizeof(float));
			memcpy(&a[i].part[8], triangle->specular[i], 4 * sizeof(float));
			memcpy(&a[i].part[12], triangle->texture[i], 16 * sizeof(float));
			a[i].part[28] = triangle->fog[i];
			a[i].source = i;
		}
		/* round 242 (speed): a line no corner is beyond is passed over:
		   port_guard_line keeps every corner of it in order and makes
		   none, so the corners are already its answer */
		for (line = 0; line < 4; line++)
		{
			int axis = line >> 1;
			float sign = (line & 1) ? -1.0f : 1.0f;
			if (port_guard_keeps_all(in, n, axis, sign, guard))
				continue;
			n = port_guard_line(in, n, other, axis, sign, guard);
			swap = in;
			in = other;
			other = swap;
		}
		for (i = 1; i + 1 < n; i++)
		{
			struct port_triangle *piece = &out[made++];
			port_guard_corner_of(piece, 0, &in[0], triangle);
			port_guard_corner_of(piece, 1, &in[i], triangle);
			port_guard_corner_of(piece, 2, &in[i + 1], triangle);
		}
	}
	return made;
}

/* A line from a to b, as two triangles: the parallelogram whose two long
   sides run beside the line, half the width either way across its major
   axis (up and down for a line more across the window than down it,
   left and right for one more down it), and whose two ends are on its
   ends, square to that axis. Each end's two corners carry that end's
   vertex (its place in the depth, colours, coordinates and fog), so a
   value changes along the line alone. The rasteriser's rules then decide
   its pixels as for any triangle (a centre on the start's end is drawn,
   one on the far end not, as a left or top edge is): a line one pixel
   wide gets one pixel in each column it crosses (each row, for a line
   more down than across), from its start up to its end. Both paths draw
   the same triangles, so the drawing backend and the software path give
   a line the same pixels. The width is the line width state's float
   (D3DRS_LINEWIDTH: function_1ee60 sets 1.0 for its lines and
   function_1ef70 puts the size it kept back; the weather's streaks,
   function_39780's callers in unknown_02b400.cpp, set their tag's width);
   a width not above 0 or not a number (a state never set) draws one
   pixel wide, a working device's start. A choice: the game's code shows
   no rule for the pixels of a line. A line with its ends at one place
   makes none. */
static unsigned port_line_triangles(struct port_triangle *out, struct port_vertex_out const *a,
	struct port_vertex_out const *b, float width)
{
	struct port_vertex_out corner[4];
	float half = (width > 0.0f && width < 4096.0f ? width : 1.0f) * 0.5f;
	float dx = b->x - a->x, dy = b->y - a->y;
	int across = fabsf(dx) >= fabsf(dy);
	if (dx == 0.0f && dy == 0.0f)
		return 0;
	corner[0] = *a;
	corner[1] = *b;
	corner[2] = *b;
	corner[3] = *a;
	if (across)
	{
		corner[0].y -= half;
		corner[1].y -= half;
		corner[2].y += half;
		corner[3].y += half;
	}
	else
	{
		corner[0].x += half;
		corner[1].x += half;
		corner[2].x -= half;
		corner[3].x -= half;
	}
	port_triangle_of(&out[0], &corner[0], &corner[1], &corner[2]);
	port_triangle_of(&out[1], &corner[0], &corner[2], &corner[3]);
	return 2;
}

/* A point as a square of two triangles, its sides the point's size
   (port_vertex_out's point_size: the vertex program's point size output,
   else one pixel) and its centre the point's place, every corner the
   point's vertex; the rasteriser's rules decide its pixels (a point one
   pixel square gets the one pixel whose centre it holds). With point
   sprites on (D3DRS_POINTSPRITEENABLE: the weather's points,
   unknown_02b400.cpp, turn them on), stage 3's texture coordinates run
   across the square from 0, 0 at its top left corner to 1, 1 at its
   bottom right (and 0, 1 in the last two parts): the weather's pixel
   program reads its texture on stage 3 alone for points
   (function_39780: stage 3's mode the flat texture's, its texel times the
   colour), so that stage is the sprite's. A size not above 0 or not a
   number draws nothing. Choices: the game's code shows no rule for a
   point's pixels, and the point scale states (A, B and C,
   unknown_02b400.cpp) are left to the vertex program, which works out the
   size. */
static unsigned port_point_triangles(struct port_triangle *out, struct port_vertex_out const *point, int sprites)
{
	static float const across[4] = { 0.0f, 1.0f, 1.0f, 0.0f }, down[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
	struct port_vertex_out corner[4];
	float half = point->point_size * 0.5f;
	int i;
	if (!(point->point_size > 0.0f && point->point_size < 4096.0f))
		return 0;
	for (i = 0; i < 4; i++)
	{
		corner[i] = *point;
		corner[i].x += across[i] ? half : -half;
		corner[i].y += down[i] ? half : -half;
		if (sprites)
		{
			corner[i].texture[3][0] = across[i];
			corner[i].texture[3][1] = down[i];
			corner[i].texture[3][2] = 0.0f;
			corner[i].texture[3][3] = 1.0f;
		}
	}
	port_triangle_of(&out[0], &corner[0], &corner[1], &corner[2]);
	port_triangle_of(&out[1], &corner[0], &corner[2], &corner[3]);
	return 2;
}

int port_primitive_culled(D3DPRIMITIVETYPE primitive)
{
	return primitive == D3DPT_TRIANGLELIST || primitive == D3DPT_TRIANGLESTRIP || primitive == D3DPT_TRIANGLEFAN ||
		primitive == D3DPT_QUADLIST;
}

/* round 252 (speed): the near plane and the depth clip as the pixel stage
   and the device read them (graphics_pixel.c) */
int port_pixel_clip_planes(float *near_plane, float *far_plane);

/* round 252 (speed): what the cull at the assembly needs of a draw (the
   note above port_cull): the states the device's cuts and its cull will
   read */
static void port_early_begin(struct port_early_cull *early, D3DPRIMITIVETYPE primitive)
{ memset(early,0,sizeof(*early)); }


/* a vertex's x, y, z and w lie in a row (read four at once below) */
typedef char port_vertex_place_in_a_row[offsetof(struct port_vertex_out, w) ==
	offsetof(struct port_vertex_out, x) + 3 * sizeof(float) ? 1 : -1];

/* 1 when the cull drops the triangle of these vertices and no cut before
   the cull can touch it */
static inline __attribute__((always_inline)) int port_early_drops(struct port_early_cull const *early,
	struct port_vertex_out const *a, struct port_vertex_out const *b, struct port_vertex_out const *c)
{
	__m128 pa, pb, pc, sum;
	if (!port_cull_drops(a->x, a->y, b->x, b->y, c->x, c->y, early->mode))
		return 0;
	if (!(a->w >= early->w_least && b->w >= early->w_least && c->w >= early->w_least))
		return 0;
	/* every x, y, z and w finite: a number less itself is 0 then, and no
	   number otherwise, which the sums keep */
	pa = _mm_loadu_ps(&a->x);
	pb = _mm_loadu_ps(&b->x);
	pc = _mm_loadu_ps(&c->x);
	sum = _mm_add_ps(_mm_add_ps(_mm_sub_ps(pa, pa), _mm_sub_ps(pb, pb)), _mm_sub_ps(pc, pc));
	if (_mm_movemask_ps(_mm_cmpeq_ps(sum, _mm_setzero_ps())) != 15)
		return 0;
	if (early->z_range)
	{
		float const largest = (float)PORT_DEPTH_MAX;
		if (!(port_depth_bound_distance(a->z, a->w, 1, 0.0f) >= 0.0f &&
			port_depth_bound_distance(b->z, b->w, 1, 0.0f) >= 0.0f &&
			port_depth_bound_distance(c->z, c->w, 1, 0.0f) >= 0.0f &&
			port_depth_bound_distance(a->z, a->w, 0, largest) >= 0.0f &&
			port_depth_bound_distance(b->z, b->w, 0, largest) >= 0.0f &&
			port_depth_bound_distance(c->z, c->w, 0, largest) >= 0.0f))
			return 0;
	}
	return 1;
}

/* a triangle of the list: put together into out (1), or left out (0) */
static inline __attribute__((always_inline)) unsigned port_assemble_one(struct port_early_cull *early,
	struct port_triangle *out, struct port_vertex_out const *a, struct port_vertex_out const *b,
	struct port_vertex_out const *c)
{
	if (early->on && port_early_drops(early, a, b, c))
	{
		if (early->on == 1)
		{
			if (!early->left++)
			{
				early->first[0] = a;
				early->first[1] = b;
				early->first[2] = c;
			}
			return 0;
		}
		port_triangle_of(out, a, b, c);
		port_early_keep(out);
		return 1;
	}
	port_triangle_of(out, a, b, c);
	return 1;
}

unsigned port_assemble(D3DPRIMITIVETYPE primitive, struct port_vertex_out const *vertices, unsigned count,
	struct port_triangle *out, unsigned room, float stroke_width, int sprites)
{
	unsigned made = 0, i;
	struct port_early_cull early;
	port_early_begin(&early, primitive);
	switch ((int)primitive)
	{
	case D3DPT_POINTLIST:
		for (i = 0; i < count && made + 1 < room; i++)
			made += port_point_triangles(&out[made], &vertices[i], sprites);
		break;
	case D3DPT_LINELIST:
		for (i = 0; i + 1 < count && made + 1 < room; i += 2)
			made += port_line_triangles(&out[made], &vertices[i], &vertices[i + 1], stroke_width);
		break;
	case D3DPT_LINESTRIP:
		for (i = 0; i + 1 < count && made + 1 < room; i++)
			made += port_line_triangles(&out[made], &vertices[i], &vertices[i + 1], stroke_width);
		break;
	case D3DPT_TRIANGLELIST:
		for (i = 0; i + 2 < count && made < room; i += 3)
			made += port_assemble_one(&early, &out[made], &vertices[i], &vertices[i + 1], &vertices[i + 2]);
		break;
	case D3DPT_TRIANGLESTRIP:
		/* every other triangle turned round, so all keep one winding */
		for (i = 0; i + 2 < count && made < room; i++)
			if (i & 1)
				made += port_assemble_one(&early, &out[made], &vertices[i + 1], &vertices[i], &vertices[i + 2]);
			else
				made += port_assemble_one(&early, &out[made], &vertices[i], &vertices[i + 1], &vertices[i + 2]);
		break;
	case D3DPT_TRIANGLEFAN:
		for (i = 1; i + 1 < count && made < room; i++)
			made += port_assemble_one(&early, &out[made], &vertices[0], &vertices[i], &vertices[i + 1]);
		break;
	case D3DPT_QUADLIST:
		/* a quad's four corners in order: two triangles over its first
		   corner's diagonal (the game's quads, function_023540's, are
		   rectangles given corner after corner) */
		for (i = 0; i + 3 < count && made + 1 < room; i += 4)
		{
			made += port_assemble_one(&early, &out[made], &vertices[i], &vertices[i + 1], &vertices[i + 2]);
			made += port_assemble_one(&early, &out[made], &vertices[i], &vertices[i + 2], &vertices[i + 3]);
		}
		break;
	default:
		break;
	}
	/* round 252: the triangles left out are the cull's (counted as it
	   counts them); a list left empty gets its first one back, for the
	   cull to drop */
	if (early.left)
	{
		if (!made)
		{
			port_triangle_of(&out[made++], early.first[0], early.first[1], early.first[2]);
			early.left--;
		}
		port_pixel_counts.culled += early.left;
		port_early_left += early.left;
	}
	return made;
}


unsigned h2_native_reclip(unsigned prim, struct port_vertex_out const *src,
 const uint16_t *ids, unsigned n, unsigned cull, float near_plane,
 const float *constants, struct port_triangle *a, struct port_triangle *b,
 struct port_vertex_out *v){
    memcpy(clip_constants+10,constants,32);
    if(ids){
        for(unsigned i=0;i<n;i++)v[i]=src[ids[i]];
        src=v;
    }
    unsigned made=port_assemble(prim,src,n,a,n,0,0);
    made=port_clip_near(a,made,b,near_plane>0.f?near_plane:1.f);
    made=port_cull(b,made,cull);
    return port_clip_guard(b,made,a,PORT_GUARD);
}
