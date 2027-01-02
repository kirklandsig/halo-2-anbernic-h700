/* port/graphics/graphics_draw.c: the headless device's drawing calls:
   immediate primitives (begin, the vertex data registers, end) and the
   draws from vertex streams and index lists. An immediate primitive is
   drawn: each vertex goes through the loaded vertex program when it ends
   (graphics_program.c), and at the end the vertices go to the target
   layer as triangles (graphics_target.c, graphics_raster.c). The draws
   from streams are counted.

   The push words the game writes itself are read here too (port_push_run,
   below): the device runs what the game wrote into its push buffer since
   it last looked whenever it gets control (a space request, the end of
   the game's own block, the frame's end, a clear, a state or program
   call), as the graphics unit reads the buffer behind the game. What
   draws is run: begin and end, the inline vertex array, and the vertex
   data words; so is the visibility tests' pixel count (its clear and its
   switch); the rest is counted.

   Each call says above it what its callers rely on: none reads a result.

   Round 357: a draw from the streams gathers the vertices it runs four
   at a time for the vertex stage (graphics_program.c), and copies its
   reused vertices once all have run.

   Round 358: a draw from the streams works out where each attribute is
   once (port_stream_plan), and each vertex reads only its attributes.

   Round 368: a block's attributes are read four vertices at a time
   straight into the vertex stage's rows (port_stream_rows_fill).

   Lane 7's round 348 (a review): the words the game wrote itself between
   two vertex data calls are read before the next one
   (port_push_catch_up); a stream draw that names a vertex past the end of
   the console's memory is not made (port_stream_plan's last vertex);
   what is left out for want of room says so (port_draw_room_for). */

#define _GNU_SOURCE
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#define SIMDE_ENABLE_NATIVE_ALIASES
#include <simde/x86/sse2.h>
#include "../window/window.h"

#include "graphics.h"
#include "device.h"

/* the vertices of the primitive being given, after the vertex stage */
static struct port_vertex_out *port_draw_vertices;
static unsigned port_draw_count, port_draw_room;
/* round 371: the primitive begun is one of a frame left out
   (graphics_frames.c) and is not drawn: 2 its vertices are not run
   either, 1 they are, as the program writes constants a later draw may
   read */
static int port_draw_passed;
/* the most one primitive keeps (more is a game that never ends one) */
#define PORT_DRAW_MOST (1u << 20)

/* room for count vertices, kept from draw to draw; 0 where there is none
   (the vertices kept so far stay as they are) */
static int port_draw_room_for(unsigned count)
{
	if (count <= port_draw_room)
		return 1;
	if (count <= PORT_DRAW_MOST)
	{
		/* twice as many each time, for a primitive given a vertex at a
		   time */
		unsigned room = port_draw_room < 128 ? 256 : port_draw_room > PORT_DRAW_MOST / 2 ? PORT_DRAW_MOST :
			2 * port_draw_room;
		struct port_vertex_out *more;
		if (room < count)
			room = count;
		more = realloc(port_draw_vertices, (size_t)room * sizeof(*more));
		if (more)
		{
			port_draw_vertices = more;
			port_draw_room = room;
			return 1;
		}
	}
	port_graphics_note("graphics: more vertices in one primitive than the device has room for: those past it are not drawn");
	return 0;
}

static void port_draw_begin(D3DPRIMITIVETYPE primitive)
{
	port_draw_count = 0;
	port_graphics.in_begin = 1;
	port_graphics.primitive = primitive;
	port_graphics.primitives_begun++;
	port_draw_passed = port_frames_fewer && port_target_passed(0) ? 1 + !port_program_writes_constants() : 0;
}

static void port_draw_end(void)
{
	if (port_graphics.in_begin && !port_draw_passed)
		port_target_draw(port_graphics.primitive, port_draw_vertices, port_draw_count);
	port_draw_count = 0;
	port_graphics.in_begin = 0;
}

/* D3DDevice_Begin(primitive) and D3DDevice_End(): ten and nine game files
   wrap vertex data calls in them (function_1ee60's lines, the menus'
   quads); begin and end pair up.

   Lane 7's round 348: the game may write words of its own between the
   two, which the graphics unit takes in their place: function_1ed70, the
   outline of a rectangle, begins a strip of lines, writes its colour into
   the push buffer (register 9 as four bytes) and gives the corners by
   vertex data calls. So a vertex data call and the end read what the
   buffer holds first; before, the corners took the colour the register
   had from an earlier draw, and the outline's own came after its end. */
static inline void port_push_catch_up(void)
{
}

PORT_GFX_EXPORT(D3DDevice_Begin, "_D3DDevice_Begin@4");
void WINAPI port_D3DDevice_Begin(D3DPRIMITIVETYPE primitive)
{
	port_push_run();
	port_draw_begin(primitive);
}

PORT_GFX_EXPORT(D3DDevice_End, "_D3DDevice_End@0");
void WINAPI port_D3DDevice_End(void)
{
	port_push_catch_up();
	port_draw_end();
}

/* a vertex ends between begin and end: it goes through the vertex program
   now, with the registers as they are */
static void port_vertex_end(void)
{
	if (!port_graphics.in_begin || port_draw_passed == 2)
		return;
	if (!port_program_ready())
	{
		port_graphics_note("graphics: a vertex was given with no vertex program loaded: not drawn");
		return;
	}
	if (!port_draw_room_for(port_draw_count + 1))
		return;
	/* round 349: the vertex stage's time */
	port_time_enter(PORT_TIME_VERTEX);
	if (port_program_run((float const (*)[4])port_graphics.vertex_registers, &port_draw_vertices[port_draw_count]))
		port_draw_count++;
	port_time_leave();
}

/* a vertex data register: the position is register 0 and -1 is the
   vertex itself (function_34770 tests for -1); writing the position or
   the vertex ends a vertex */
static void port_vertex_data(int index, float a, float b, float c, float d)
{
	int slot = index < 0 ? 0 : index;
	port_push_catch_up();
	if (slot < PORT_VERTEX_REGISTERS)
	{
		port_graphics.vertex_registers[slot][0] = a;
		port_graphics.vertex_registers[slot][1] = b;
		port_graphics.vertex_registers[slot][2] = c;
		port_graphics.vertex_registers[slot][3] = d;
	}
	if (index == D3DVSDE_POSITION || index == D3DVSDE_VERTEX)
	{
		port_graphics.vertices++;
		port_vertex_end();
	}
}

/* D3DDevice_SetVertexData2f/2s/4f/4ub/Color(index, ...): between begin
   and end (and the game's own push words), a register's two or four
   values. The two-value forms fill the other two with 0 and 1. The colour
   and byte forms give each byte as a fraction of 255: function_363a0
   gives its colour in register 9 as a colour word, and the game's
   built-in program (g_43f2b0) moves register 9 straight to the colour
   output, whose parts run from 0 to 1. */
PORT_GFX_EXPORT(D3DDevice_SetVertexData2f, "_D3DDevice_SetVertexData2f@12");
void WINAPI port_D3DDevice_SetVertexData2f(int index, float a, float b)
{
	port_vertex_data(index, a, b, 0.0f, 1.0f);
}

PORT_GFX_EXPORT(D3DDevice_SetVertexData2s, "_D3DDevice_SetVertexData2s@12");
void WINAPI port_D3DDevice_SetVertexData2s(int index, short a, short b)
{
	port_vertex_data(index, (float)a, (float)b, 0.0f, 1.0f);
}

PORT_GFX_EXPORT(D3DDevice_SetVertexData4f, "_D3DDevice_SetVertexData4f@20");
void WINAPI port_D3DDevice_SetVertexData4f(int index, float a, float b, float c, float d)
{
	port_vertex_data(index, a, b, c, d);
}

PORT_GFX_EXPORT(D3DDevice_SetVertexData4ub, "_D3DDevice_SetVertexData4ub@20");
void WINAPI port_D3DDevice_SetVertexData4ub(int index, BYTE a, BYTE b, BYTE c, BYTE d)
{
	port_vertex_data(index, (float)a / 255.0f, (float)b / 255.0f, (float)c / 255.0f, (float)d / 255.0f);
}

/* a colour word: red, green, blue and alpha (the word has alpha in its
   top byte, then red, green and blue: graphics_target.c) */
PORT_GFX_EXPORT(D3DDevice_SetVertexDataColor, "_D3DDevice_SetVertexDataColor@8");
void WINAPI port_D3DDevice_SetVertexDataColor(int index, D3DCOLOR color)
{
	port_vertex_data(index, (float)((color >> 16) & 0xff) / 255.0f, (float)((color >> 8) & 0xff) / 255.0f,
		(float)(color & 0xff) / 255.0f, (float)(color >> 24) / 255.0f);
}

/* ---- the push words the game writes itself ---- */

/* The words: a method word (the method's address in bits 2 to 12, its
   count of value words from bit 18, bit 30 when every value goes to the
   one address; graphics_push.h), then its values; a zero word does
   nothing. What the game writes (function_4b220, function_23ed30,
   function_1ef70):
   - 0x17fc, begin and end: a primitive's kind begins it (function_4b220
     writes g_43fdc0's 1, 2, 5, 8 and 6, the numbers the platform layer
     gives D3DPT_POINTLIST, LINELIST, TRIANGLELIST, QUADLIST and
     TRIANGLESTRIP), 0 ends it (function_1ef70).
   - 0x1818, the inline vertex array (with bit 30): vertices one after
     another, each its registers' values in register order, for each
     register the attribute table gives a size (the table is the one
     function_1c330 fills and function_1c710 passes to
     D3DDevice_SelectVertexShaderDirect: 16 entries of 16 bytes, the
     third word the format, function_35790's codes: the type in the low
     four bits, 2 a float, 0 a colour word's bytes, 4 bytes in order, 1
     and 5 shorts, 6 three packed parts; the count of parts above it).
     The public descriptions of the graphics unit give that order and
     those types; each register's values take a whole number of words.
   - 0x1a00 + register * 16 (four floats, function_23ed30's constant
     inputs), 0x1880 + register * 8 (two floats), 0x1940 + register * 4
     (four bytes in one word, the first the lowest): a register's values,
     as D3DDevice_SetVertexData4f, 2f and 4ub; register 0's last value
     ends a vertex. */

/* the game's attribute entry (function_1c330's output) */
struct port_attribute_entry
{
	int32_t stream;
	int32_t offset;
	int32_t format;
	uint8_t flags[2];
	int16_t unused;
};

static struct port_attribute_entry const *port_inline_table;
static DWORD port_inline_words[64];              /* the vertex being read from an inline array */
static unsigned port_inline_count;
static unsigned long port_push_words_read, port_push_words_passed;

void port_inline_attributes(void const *table)
{
	if (table)
		port_inline_table = table;
}

/* the words one vertex of an inline array takes (0 when there is no table
   or a type the device does not know) */
static unsigned port_inline_size(void)
{
	unsigned words = 0, i;
	if (!port_inline_table)
		return 0;
	for (i = 0; i < 16; i++)
	{
		DWORD format = (DWORD)port_inline_table[i].format, type = format & 15, count = (format >> 4) & 15;
		if (!count)
			continue;
		switch (type)
		{
		case 2: words += count; break;               /* floats */
		case 0: case 4: words += (count + 3) / 4; break;   /* bytes */
		case 1: case 5: words += (count + 1) / 2; break;   /* shorts */
		case 6: words += 1; break;                   /* three packed parts */
		default: return 0;
		}
	}
	return words <= 64 ? words : 0;
}

/* a signed part of a packed word, as a fraction of its largest value */
static float port_packed_part(DWORD value, int shift, int bits)
{
	int32_t part = (int32_t)(value << (32 - shift - bits)) >> (32 - bits);
	return (float)part / (float)((1 << (bits - 1)) - 1);
}

/* the vertex read from an inline array: its registers, then the vertex
   stage */
static void port_inline_vertex(void)
{
	DWORD const *word = port_inline_words;
	unsigned i, k;
	for (i = 0; i < 16; i++)
	{
		DWORD format = (DWORD)port_inline_table[i].format, type = format & 15, count = (format >> 4) & 15;
		float value[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		if (!count)
			continue;
		if (count > 4)
			count = 4;
		switch (type)
		{
		case 2:
			for (k = 0; k < count; k++)
				memcpy(&value[k], &word[k], sizeof(float));
			word += (format >> 4) & 15;
			break;
		case 0:
			/* a colour word: alpha, red, green, blue from the top byte;
			   the register is red, green, blue, alpha */
			value[0] = (float)((word[0] >> 16) & 0xff) / 255.0f;
			value[1] = (float)((word[0] >> 8) & 0xff) / 255.0f;
			value[2] = (float)(word[0] & 0xff) / 255.0f;
			value[3] = (float)(word[0] >> 24) / 255.0f;
			word += (((format >> 4) & 15) + 3) / 4;
			break;
		case 4:
			for (k = 0; k < count; k++)
				value[k] = (float)((word[k / 4] >> (8 * (k % 4))) & 0xff) / 255.0f;
			word += (((format >> 4) & 15) + 3) / 4;
			break;
		case 1: case 5:
			for (k = 0; k < count; k++)
			{
				int16_t part = (int16_t)(word[k / 2] >> (16 * (k % 2)));
				value[k] = type == 1 ? (float)part / 32767.0f : (float)part;
			}
			word += (((format >> 4) & 15) + 1) / 2;
			break;
		case 6:
			value[0] = port_packed_part(word[0], 0, 11);
			value[1] = port_packed_part(word[0], 11, 11);
			value[2] = port_packed_part(word[0], 22, 10);
			word += 1;
			break;
		}
		memcpy(port_graphics.vertex_registers[i], value, sizeof(value));
	}
	port_graphics.vertices++;
	port_vertex_end();
}

/* where a stream's vertices are: the buffer word is a resource header
   whose data word is the vertices' physical address (function_43890 sets
   it to the buffer & 0x0fffffff, function_439d0 reads the vertices at data
   | 0x80000000); NULL when the header or its data cannot be the game's */
static BYTE const *port_stream_base(DWORD buffer)
{
	struct D3DResource const *header = (struct D3DResource const *)(uintptr_t)buffer;
	DWORD data;
	if (buffer < 0x10000u)
		return NULL;
	data = header->Data & 0x0fffffffu;
	if (data < 0x61000u || data >= PORT_VIDEO_PHYSICAL_END)
		return NULL;
	return (BYTE const *)port_video_pointer(data);
}

/* one vertex of a stream draw: each register the attribute table gives
   parts is read from its stream (the table's stream, the place in the
   vertex), in the types the inline array has (floats, a colour word,
   bytes, shorts, three packed parts), and the others keep the values the
   vertex data calls gave them; then the vertex program */
/* round 357: a vertex's registers from the streams (the vertex registers
   where the table reads no stream); 0 where a stream cannot be read */
static int port_stream_registers(UINT index, float registers[PORT_VERTEX_REGISTERS][4])
{
	unsigned r, k;
	memcpy(registers, port_graphics.vertex_registers, PORT_VERTEX_REGISTERS * sizeof(registers[0]));
	for (r = 0; r < 16; r++)
	{
		DWORD format = (DWORD)port_inline_table[r].format, type = format & 15, count = (format >> 4) & 15;
		DWORD stream = (DWORD)port_inline_table[r].stream;
		BYTE const *base, *p;
		float value[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		if (!count)
			continue;
		if (stream >= 16 || stream >= port_graphics.stream_count || !(base = port_stream_base(port_graphics.streams[stream][0])))
			return 0;
		p = base + port_graphics.streams[stream][2] + (size_t)index * port_graphics.streams[stream][1] +
			(DWORD)port_inline_table[r].offset;
		if (count > 4)
			count = 4;
		switch (type)
		{
		case 2:
			memcpy(value, p, count * sizeof(float));
			break;
		case 0:
			value[0] = (float)p[2] / 255.0f;
			value[1] = (float)p[1] / 255.0f;
			value[2] = (float)p[0] / 255.0f;
			value[3] = (float)p[3] / 255.0f;
			break;
		case 4:
			for (k = 0; k < count; k++)
				value[k] = (float)p[k] / 255.0f;
			break;
		case 1: case 5:
			for (k = 0; k < count; k++)
			{
				int16_t part;
				memcpy(&part, p + 2 * k, 2);
				value[k] = type == 1 ? (float)part / 32767.0f : (float)part;
			}
			break;
		case 6:
		{
			DWORD word;
			memcpy(&word, p, 4);
			value[0] = port_packed_part(word, 0, 11);
			value[1] = port_packed_part(word, 11, 11);
			value[2] = port_packed_part(word, 22, 10);
			break;
		}
		default:
			port_graphics_note("graphics: a stream attribute type the device does not read: the draw is not drawn");
			return 0;
		}
		memcpy(registers[r], value, sizeof(value));
	}
	return 1;
}

/* round 358: a draw's stream reads, worked out once a draw. Within a draw
   the streams, the attribute table and the vertex registers do not
   change (no call of the game's comes between its vertices), so each
   attribute's place in vertex 0 (the stream's base, the stream's offset,
   the table's offset), the stream's vertex size, the type and the count
   are the same for every vertex; port_stream_registers above found them
   again at every vertex. port_stream_plan tests the table the same way in
   the same order (a stream that cannot be read, then a type the device
   does not read, which it notes as before) and gives 0 where
   port_stream_registers would give 0 for every vertex of the draw. Each
   vertex then reads only its attributes, into registers that hold the
   vertex registers elsewhere, as port_stream_registers fills them.
   HALO2_PORT_STREAM_PLAN: unset or 1 the plan, 0 port_stream_registers at
   every vertex as before, "check" both at every vertex, the registers
   compared bit for bit (the differences counted and noted). */
struct port_stream_read
{
	BYTE const *first;      /* the attribute in the draw's vertex 0 */
	DWORD stride;           /* the stream's vertex size */
	unsigned char reg, type, count;
};
static struct port_stream_read port_stream_reads[16];
static unsigned port_stream_read_count;
/* lane 7's round 348: the last vertex whose every attribute lies in the
   console's memory */
static DWORD port_stream_last;
static int port_stream_plan_mode = -1;     /* -1 not read yet; 0 off, 1 on, 2 check */
static unsigned long port_stream_planned_draws, port_stream_plan_checked, port_stream_plan_different;

void port_stream_plan_counts(unsigned long *draws, unsigned long *checked, unsigned long *different)
{
	*draws = port_stream_planned_draws;
	*checked = port_stream_plan_checked;
	*different = port_stream_plan_different;
}

static void port_stream_note_past_end(void)
{
	port_graphics_note("graphics: a draw from vertex streams names a vertex past the end of the console's memory: "
		"not drawn");
}

#include <stdint.h>
/* The offset is validated in 64 bits before entry. Only the distance
 * remaining in the 64 MiB video aperture is divided in the native width. */
_Static_assert(PORT_VIDEO_PHYSICAL_END<=UINT32_MAX,"32-bit video range required");
_Static_assert(sizeof(DWORD)==4,"32-bit stream stride required");
static inline DWORD last730(unsigned long long from,DWORD bytes,DWORD stride){
    const DWORD space=(DWORD)(PORT_VIDEO_PHYSICAL_END-bytes-from);
    return stride?space/stride:0xffffffffu;
}

static int port_stream_plan(void)
{
	/* an attribute's bytes by its type, for each of its parts (0: a word
	   for them all) */
	static unsigned char const part_bytes[7] = { 0, 2, 4, 0, 1, 2, 0 };
	unsigned r;
    DWORD prev732=16, stride732=0, limit732=0;
    BYTE const *cached732=NULL;
    unsigned long long offset732=0;
	port_stream_read_count = 0;
	port_stream_last = 0xffffffffu;
	for (r = 0; r < 16; r++)
	{
		DWORD format = (DWORD)port_inline_table[r].format, type = format & 15, count = (format >> 4) & 15;
		DWORD stream = (DWORD)port_inline_table[r].stream;
		BYTE const *base;
		struct port_stream_read *read;
		if (!count)
			continue;
		if (prev732!=stream || !cached732) {
            if (stream >= 16 || stream >= port_graphics.stream_count || !(base = port_stream_base(port_graphics.streams[stream][0])))
			return 0;
            if (stride732) {
            const DWORD bound732=last730(limit732,0,stride732);
            if(bound732<port_stream_last) port_stream_last=bound732;
        }
            prev732=stream;
            stride732=port_graphics.streams[stream][1];
            offset732=(unsigned long long)port_video_physical(base)+port_graphics.streams[stream][2];
            limit732=0;
            cached732=base;
        } else base=cached732;
		if (type != 0 && type != 1 && type != 2 && type != 4 && type != 5 && type != 6)
		{
			port_graphics_note("graphics: a stream attribute type the device does not read: the draw is not drawn");
			return 0;
		}
		read = &port_stream_reads[port_stream_read_count++];
		read->first = base + port_graphics.streams[stream][2] + (DWORD)port_inline_table[r].offset;
		read->stride = stride732;
		read->reg = (unsigned char)r;
		read->type = (unsigned char)type;
		read->count = (unsigned char)(count > 4 ? 4 : count);
		{
			unsigned long long const from = offset732 + (DWORD)port_inline_table[r].offset;
			DWORD const bytes = part_bytes[type] ? part_bytes[type] * read->count : 4;
			
			if (from + bytes > PORT_VIDEO_PHYSICAL_END)
			{
				port_stream_note_past_end();
				return 0;
			}
			_Static_assert(sizeof(read->stride)==4,"stride");
			const DWORD end732=(DWORD)(from+bytes);
            if(end732>limit732) limit732=end732;
		}
	}
	if (stride732) {
            const DWORD bound732=last730(limit732,0,stride732);
            if(bound732<port_stream_last) port_stream_last=bound732;
        }
    if (port_stream_plan_mode)
		port_stream_planned_draws++;
	return 1;
}

/* round 364: the first count (1 to 4) of four lanes into a register's
   parts, the others left as they are */
static inline void port_stream_lanes_out(float *value, __m128 lanes, unsigned count)
{
	float parts[4];
	_mm_storeu_ps(parts, lanes);
	switch (count)
	{
	case 4:
		value[3] = parts[3];
		/* fall through */
	case 3:
		value[2] = parts[2];
		/* fall through */
	case 2:
		value[1] = parts[1];
		/* fall through */
	default:
		value[0] = parts[0];
		break;
	}
}

/* a vertex's attributes, as port_stream_registers reads them, into
   registers whose other rows the caller has filled */
static void port_stream_read_vertex(UINT index, float registers[PORT_VERTEX_REGISTERS][4])
{
	unsigned n;
	for (n = 0; n < port_stream_read_count; n++)
	{
		struct port_stream_read const *read = &port_stream_reads[n];
		BYTE const *p = read->first + (size_t)index * read->stride;
		float *value = registers[read->reg];
		value[0] = value[1] = value[2] = 0.0f;
		value[3] = 1.0f;
		switch (read->type)
		{
		case 2:
			/* round 361: each float's four bytes copied on their own, in
			   line, the last first (count is 1 to 4), where one copy of
			   count floats was a call of the C library's for every
			   attribute of every vertex (on map A the main thread's third
			   largest share of its copies); the same bytes. Written out,
			   not as a loop, which the compiler would make that call
			   again */
			switch (read->count)
			{
			case 4:
				memcpy(&value[3], p + 12, sizeof(float));
				/* fall through */
			case 3:
				memcpy(&value[2], p + 8, sizeof(float));
				/* fall through */
			case 2:
				memcpy(&value[1], p + 4, sizeof(float));
				/* fall through */
			default:
				memcpy(&value[0], p, sizeof(float));
				break;
			}
			break;
		/* round 364: the bytes, shorts and packed parts below divided four
		   at a time, one SSE division where port_stream_registers makes
		   one a part (each lane of the SSE division rounds as the single
		   division does, and the parts are whole numbers the conversion
		   gives exactly, so the same floats); the parts the count does
		   not name keep 0 and 1 as before. On map C the divisions were
		   about half of this function's share of the main thread */
		case 0:
			_mm_storeu_ps(value, _mm_div_ps(_mm_cvtepi32_ps(_mm_setr_epi32(p[2], p[1], p[0], p[3])),
				_mm_set1_ps(255.0f)));
			break;
		case 4:
			port_stream_lanes_out(value, _mm_div_ps(_mm_cvtepi32_ps(_mm_setr_epi32(p[0],
				read->count > 1 ? p[1] : 0, read->count > 2 ? p[2] : 0, read->count > 3 ? p[3] : 0)),
				_mm_set1_ps(255.0f)), read->count);
			break;
		case 1: case 5:
		{
			int16_t parts[4] = { 0, 0, 0, 0 };
			__m128 q;
			switch (read->count)
			{
			case 4:
				memcpy(&parts[3], p + 6, 2);
				/* fall through */
			case 3:
				memcpy(&parts[2], p + 4, 2);
				/* fall through */
			case 2:
				memcpy(&parts[1], p + 2, 2);
				/* fall through */
			default:
				memcpy(&parts[0], p, 2);
				break;
			}
			q = _mm_cvtepi32_ps(_mm_setr_epi32(parts[0], parts[1], parts[2], parts[3]));
			if (read->type == 1)
				q = _mm_div_ps(q, _mm_set1_ps(32767.0f));
			port_stream_lanes_out(value, q, read->count);
			break;
		}
		default:
		{
			/* port_packed_part's three parts: 11, 11 and 10 bits, signed,
			   over 1023, 1023 and 511 */
			DWORD word;
			memcpy(&word, p, 4);
			port_stream_lanes_out(value, _mm_div_ps(_mm_cvtepi32_ps(_mm_setr_epi32((int32_t)(word << 21) >> 21,
				(int32_t)(word << 10) >> 21, (int32_t)word >> 22, 0)), _mm_setr_ps(1023.0f, 1023.0f, 511.0f, 1.0f)), 3);
			break;
		}
		}
	}
}

/* the check: the plan's registers against port_stream_registers' */
static void port_stream_plan_check(UINT index, float const registers[PORT_VERTEX_REGISTERS][4])
{
	float again[PORT_VERTEX_REGISTERS][4];
	port_stream_plan_checked++;
	if (!port_stream_registers(index, again) ||
		memcmp(again, registers, PORT_VERTEX_REGISTERS * sizeof(registers[0])) != 0)
	{
		port_stream_plan_different++;
		port_graphics_note("graphics: stream plan check: a vertex's registers read from the plan and at the vertex "
			"differed");
	}
}

static int port_stream_vertex(UINT index, struct port_vertex_out *out)
{
	float registers[PORT_VERTEX_REGISTERS][4];
	if (port_stream_plan_mode == 0)
	{
		if (!port_stream_registers(index, registers))
			return 0;
	}
	else
	{
		memcpy(registers, port_graphics.vertex_registers, sizeof(registers));
		port_stream_read_vertex(index, registers);
		if (port_stream_plan_mode == 2)
			port_stream_plan_check(index, (float const (*)[4])registers);
	}
	return port_program_run((float const (*)[4])registers, out);
}

/* round 368: a block's attributes straight into the vertex stage's rows.
   Until now each vertex of a block had its attributes read into registers
   of its own, a register at a time, and the rows' runner
   (graphics_program.c, round 366) then turned four vertices' registers
   into each part's row again. Here each attribute is read for the whole
   block, four vertices at a time, and its parts written where the runner
   reads them: the same bytes read, the same conversions and divisions
   (whole numbers a float holds exactly, then one division a part, a lane
   each), and floats moved with their bits as they are, so every number is
   port_stream_read_vertex's, bit for bit. Only the registers the program
   reads are filled; those no stream gives take the vertex registers in
   every lane. No byte is read that the attribute does not name (a last
   vertex may end where the game's memory does).
   HALO2_PORT_STREAM_ROWS: unset or 1 so; 0 a vertex at a time, as before;
   check, so, with every register of every vertex also read a vertex at a
   time and compared bit for bit (a difference counted and noted). Used
   where the reads are worked out once a draw (HALO2_PORT_STREAM_PLAN
   unset) and the blocks run in rows with no check of their own
   (port_program_rows_ready). */
static int port_stream_rows_mode = -1;     /* -1 not read yet; 0 off, 1 on, 2 check */
static unsigned long port_stream_rows_blocks, port_stream_rows_checked, port_stream_rows_different;

void port_stream_rows_counts(unsigned long *blocks, unsigned long *checked, unsigned long *different)
{
	*blocks = port_stream_rows_blocks;
	*checked = port_stream_rows_checked;
	*different = port_stream_rows_different;
}

static int port_stream_rows_on(void)
{
	if (port_stream_rows_mode < 0)
	{
		char const *rows = getenv("HALO2_PORT_STREAM_ROWS");
		port_stream_rows_mode = rows && !strcmp(rows, "0") ? 0 : rows && !strcmp(rows, "check") ? 2 : 1;
	}
	return port_stream_rows_mode;
}

/* the four bytes at each of four places, a lane each */
static inline __m128i port_stream_four_words(BYTE const *const p[4], int offset)
{
	int32_t w[4];
	memcpy(&w[0], p[0] + offset, 4);
	memcpy(&w[1], p[1] + offset, 4);
	memcpy(&w[2], p[2] + offset, 4);
	memcpy(&w[3], p[3] + offset, 4);
	return _mm_setr_epi32(w[0], w[1], w[2], w[3]);
}

/* the byte, and the signed short, at each of four places */
static inline __m128 port_stream_four_bytes(BYTE const *const p[4], int offset)
{
	return _mm_cvtepi32_ps(_mm_setr_epi32(p[0][offset], p[1][offset], p[2][offset], p[3][offset]));
}

static inline __m128 port_stream_four_shorts(BYTE const *const p[4], int offset)
{
	int16_t v[4];
	memcpy(&v[0], p[0] + offset, 2);
	memcpy(&v[1], p[1] + offset, 2);
	memcpy(&v[2], p[2] + offset, 2);
	memcpy(&v[3], p[3] + offset, 2);
	return _mm_cvtepi32_ps(_mm_setr_epi32(v[0], v[1], v[2], v[3]));
}

/* two floats at each of four places: the first ones, and the second */
static inline void port_stream_four_pairs(BYTE const *const p[4], int offset, __m128 *first, __m128 *second)
{
    float32x4_t a=vreinterpretq_f32_u8(vcombine_u8(vld1_u8(p[0]+offset),vld1_u8(p[1]+offset)));
    float32x4_t b=vreinterpretq_f32_u8(vcombine_u8(vld1_u8(p[2]+offset),vld1_u8(p[3]+offset)));
    float32x4x2_t v=vuzpq_f32(a,b);
    *first=v.val[0];*second=v.val[1];
}

/* the vertices of these indices (lanes of them, a multiple of four) into
   the rows: part i of register r of lane l at
   rows[(4 * r + i) * PORT_PROGRAM_BLOCK + l]; wanted: the registers (a bit
   each) to fill */
static void port_stream_rows_fill(void const *what, int lanes, DWORD wanted, float *rows)
{
	UINT const *index = what;
	size_t place[PORT_PROGRAM_BLOCK];
	__m128 const none = _mm_setzero_ps(), one = _mm_set1_ps(1.0f);
	__m128 const bytes = _mm_set1_ps(255.0f), shorts = _mm_set1_ps(32767.0f);
	__m128i const low = _mm_set1_epi32(255);
	DWORD stride = 0;
	unsigned n, r, known = 0;
	int l, i;
	for (n = 0; n < port_stream_read_count; n++)
	{
		struct port_stream_read const *read = &port_stream_reads[n];
		float *to = rows + 4 * PORT_PROGRAM_BLOCK * read->reg;
		unsigned const count = read->count, type = read->type;
		if (!(wanted & (1u << read->reg)))
			continue;
		wanted &= ~(1u << read->reg);
		/* attributes of one stream lie one vertex size apart */
		if (!known || read->stride != stride)
		{
			stride = read->stride;
			known = 1;
			for (l = 0; l < lanes; l++)
				place[l] = (size_t)index[l] * stride;
		}
		for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = read->first + place[l];
			p[1] = read->first + place[l + 1];
			p[2] = read->first + place[l + 2];
			p[3] = read->first + place[l + 3];
			switch (type)
			{
			case 2:
				if (count == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (count == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (count == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = port_stream_four_words(p, 0);
				x = _mm_div_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_div_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_div_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_div_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_div_ps(port_stream_four_bytes(p, 0), bytes);
				if (count > 1)
					y = _mm_div_ps(port_stream_four_bytes(p, 1), bytes);
				if (count > 2)
					z = _mm_div_ps(port_stream_four_bytes(p, 2), bytes);
				if (count > 3)
					w = _mm_div_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (count > 1)
					y = port_stream_four_shorts(p, 2);
				if (count > 2)
					z = port_stream_four_shorts(p, 4);
				if (count > 3)
					w = port_stream_four_shorts(p, 6);
				if (type == 1)
				{
					x = _mm_div_ps(x, shorts);
					if (count > 1)
						y = _mm_div_ps(y, shorts);
					if (count > 2)
						z = _mm_div_ps(z, shorts);
					if (count > 3)
						w = _mm_div_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = port_stream_four_words(p, 0);
				__m128 const wide = _mm_set1_ps(1023.0f);
				x = _mm_div_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_div_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_div_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), _mm_set1_ps(511.0f));
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		}
	}
	/* the registers no stream gives: the vertex registers, every lane */
    _Static_assert(PORT_VERTEX_REGISTERS==16 && PORT_PROGRAM_BLOCK==16,"register window");
    for (wanted &= 0xffffu; wanted; wanted &= wanted-1u) {
        r = __builtin_ctz(wanted);
			for (i = 0; i < 4; i++)
			{
				float *to = rows + PORT_PROGRAM_BLOCK * (4 * r + (unsigned)i);
				__m128 const v = _mm_castsi128_ps(_mm_set1_epi32(
					((int32_t const *)(void const *)port_graphics.vertex_registers[r])[i]));
				for (l = 0; l < lanes; l += 4)
					_mm_storeu_ps(to + l, v);
			}
    }
}

/* the check: every register of the lanes, both ways; the lanes that differ */
static unsigned port_stream_rows_check(UINT const *index, int lanes)
{
	static __m128 rows[PORT_VERTEX_REGISTERS * 4][PORT_PROGRAM_BLOCK / 4];
	float const *all = (float const *)rows;
	unsigned different = 0;
	int l, k;
	port_stream_rows_fill(index, lanes, (1u << PORT_VERTEX_REGISTERS) - 1u, (float *)rows);
	for (l = 0; l < lanes; l++)
	{
		float registers[PORT_VERTEX_REGISTERS][4], turned[PORT_VERTEX_REGISTERS * 4];
		memcpy(registers, port_graphics.vertex_registers, sizeof(registers));
		port_stream_read_vertex(index[l], registers);
		for (k = 0; k < PORT_VERTEX_REGISTERS * 4; k++)
			memcpy(&turned[k], &all[k * PORT_PROGRAM_BLOCK + l], sizeof(float));
		if (memcmp(registers, turned, sizeof(registers)) != 0)
			different++;
	}
	return different;
}

/* a caller's own attributes through the check (host/stream_test.c): one
   for each register with a format, the first vertex's place and the vertex
   size its own; the lanes that differ */
unsigned port_stream_rows_try(BYTE const *const first[16], DWORD const stride[16], DWORD const format[16],
	UINT const *index, int lanes)
{
	unsigned r;
	port_stream_read_count = 0;
	for (r = 0; r < 16; r++)
		if ((format[r] >> 4) & 15)
		{
			struct port_stream_read *read = &port_stream_reads[port_stream_read_count++];
			read->first = first[r];
			read->stride = stride[r];
			read->reg = (unsigned char)r;
			read->type = (unsigned char)(format[r] & 15);
			read->count = (unsigned char)(((format[r] >> 4) & 15) > 4 ? 4 : (format[r] >> 4) & 15);
		}
	return port_stream_rows_check(index, lanes);
}

/* a block of the vertices of these indices (n of them) into the draw's
   places at[], its inputs filled by port_stream_rows_fill */
static void port_stream_rows_run(UINT const at[PORT_PROGRAM_BLOCK], UINT index[PORT_PROGRAM_BLOCK], int n)
{
	struct port_vertex_out *outs[PORT_PROGRAM_BLOCK];
	static struct port_vertex_out spare;
	int l, lanes = (n + 3) & ~3;
	for (l = 0; l < n; l++)
		outs[l] = &port_draw_vertices[at[l]];
	/* the lanes past n repeat lane 0 */
	for (; l < lanes; l++)
	{
		index[l] = index[0];
		outs[l] = &spare;
	}
	if (port_stream_rows_mode == 2)
	{
		unsigned different = port_stream_rows_check(index, lanes);
		port_stream_rows_checked += (unsigned long)n;
		if (different)
		{
			port_stream_rows_different += different;
			port_graphics_note("graphics: stream rows check: a vertex's registers read into the rows and at the "
				"vertex differed");
		}
	}
	port_stream_rows_blocks++;
	port_program_run_filled(port_stream_rows_fill, index, outs, n);
}

/* round 357: n (1 to 4) gathered vertices run at once, into the draw's
   places at[]; round 365: n up to PORT_PROGRAM_BLOCK, a block of groups
   of four (the lanes past n up to the next multiple of four repeat lane 0
   into a place whose result is not used) */
static float port_stream_lanes[PORT_PROGRAM_BLOCK][PORT_VERTEX_REGISTERS][4];
static void port_stream_four(UINT const at[PORT_PROGRAM_BLOCK], int n)
{
	float const (*inputs[PORT_PROGRAM_BLOCK])[4];
	struct port_vertex_out *outs[PORT_PROGRAM_BLOCK];
	static struct port_vertex_out spare;
	int l, lanes = (n + 3) & ~3;
	for (l = 0; l < lanes; l++)
	{
		inputs[l] = (float const (*)[4])port_stream_lanes[l < n ? l : 0];
		outs[l] = l < n ? &port_draw_vertices[at[l]] : &spare;
	}
	port_program_run_block(inputs, outs, n);
}

static void port_push_method(DWORD method, DWORD value)
{
	float f;
	memcpy(&f, &value, sizeof(f));
	if (method == D3DPUSH_SET_BEGIN_END)
	{
		if (value)
			port_draw_begin((D3DPRIMITIVETYPE)value);
		else
			port_draw_end();
		port_inline_count = 0;
	}
	else if (method == D3DPUSH_INLINE_ARRAY)
	{
		unsigned size = port_inline_size();
		if (!size)
		{
			port_graphics_note("graphics: an inline vertex array with no attribute table the device can read: passed over");
			port_push_words_passed++;
			return;
		}
		port_inline_words[port_inline_count++] = value;
		if (port_inline_count >= size)
		{
			port_inline_vertex();
			port_inline_count = 0;
		}
	}
	else if (method >= 0x1a00 && method < 0x1b00)
	{
		DWORD slot = (method - 0x1a00) / 16, part = ((method - 0x1a00) / 4) & 3;
		port_graphics.vertex_registers[slot][part] = f;
		if (slot == 0 && part == 3)
		{
			port_graphics.vertices++;
			port_vertex_end();
		}
	}
	else if (method >= 0x1880 && method < 0x1900)
	{
		DWORD slot = (method - 0x1880) / 8, part = ((method - 0x1880) / 4) & 1;
		port_graphics.vertex_registers[slot][part] = f;
		if (part == 1)
		{
			port_graphics.vertex_registers[slot][2] = 0.0f;
			port_graphics.vertex_registers[slot][3] = 1.0f;
			if (slot == 0)
			{
				port_graphics.vertices++;
				port_vertex_end();
			}
		}
	}
	else if (method >= 0x1940 && method < 0x1980)
	{
		DWORD slot = (method - 0x1940) / 4, k;
		for (k = 0; k < 4; k++)
			port_graphics.vertex_registers[slot][k] = (float)((value >> (8 * k)) & 0xff) / 255.0f;
		if (slot == 0)
		{
			port_graphics.vertices++;
			port_vertex_end();
		}
	}
	/* the visibility tests' pair (function_20bb0): the pixel count cleared,
	   then counted (graphics_visibility.c) */
	else if (method == PORT_PUSH_REPORT_CLEAR)
		port_visibility_clear(value);
	else if (method == PORT_PUSH_PIXEL_COUNT)
		port_visibility_enable(value);
	else
	{
		port_graphics_note("graphics: push words of methods the device does not run yet were passed over: counted");
		port_push_words_passed++;
	}
}

// One inline attribute layout check per partial vertex. The result must
// be read again after emitting the vertex. Keep the serial fallback.
static void reference1264(float registers[16][4])
{
	DWORD const *word = port_inline_words;
	unsigned i, k;
	for (i = 0; i < 16; i++)
	{
		DWORD format = (DWORD)port_inline_table[i].format, type = format & 15, count = (format >> 4) & 15;
		float value[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		if (!count)
			continue;
		if (count > 4)
			count = 4;
		switch (type)
		{
		case 2:
			for (k = 0; k < count; k++)
				memcpy(&value[k], &word[k], sizeof(float));
			word += (format >> 4) & 15;
			break;
		case 0:
			/* a colour word: alpha, red, green, blue from the top byte;
			   the register is red, green, blue, alpha */
			value[0] = (float)((word[0] >> 16) & 0xff) / 255.0f;
			value[1] = (float)((word[0] >> 8) & 0xff) / 255.0f;
			value[2] = (float)(word[0] & 0xff) / 255.0f;
			value[3] = (float)(word[0] >> 24) / 255.0f;
			word += (((format >> 4) & 15) + 3) / 4;
			break;
		case 4:
			for (k = 0; k < count; k++)
				value[k] = (float)((word[k / 4] >> (8 * (k % 4))) & 0xff) / 255.0f;
			word += (((format >> 4) & 15) + 3) / 4;
			break;
		case 1: case 5:
			for (k = 0; k < count; k++)
			{
				int16_t part = (int16_t)(word[k / 2] >> (16 * (k % 2)));
				value[k] = type == 1 ? (float)part / 32767.0f : (float)part;
			}
			word += (((format >> 4) & 15) + 1) / 2;
			break;
		case 6:
			value[0] = port_packed_part(word[0], 0, 11);
			value[1] = port_packed_part(word[0], 11, 11);
			value[2] = port_packed_part(word[0], 22, 10);
			word += 1;
			break;
		}
		memcpy(registers[i], value, sizeof(value));
	}

}
/* In a single nonincrementing inline command, four signed shorts in
 * position and no other inputs. All other commands keep the same loop. */
static unsigned groups1264,audits1264,outputs1264;
static inline int four1264(const DWORD *words,unsigned count){
    if(count<8||port_inline_count||!port_inline_table||
       ((unsigned)port_inline_table[0].format&255)!=0x45||
       !port_graphics.in_begin||port_draw_passed||port_draw_count>port_draw_room||
       port_draw_room-port_draw_count<4)return 0;
    unsigned used=0;
    for(unsigned i=1;i<16;i++)used|=(unsigned)port_inline_table[i].format;
    if((used&240)||!port_program_ready()||port_program_writes_constants())return 0;
    const int audit=++groups1264<=256||!(groups1264&511u);
    if(audit&&port_inline_size()!=2)__builtin_trap();
    unsigned before=port_draw_count;
    port_time_enter(PORT_TIME_VERTEX);
    for(unsigned i=0;i<4;i++){
        float (*reg)[4]=port_graphics.vertex_registers;
        memcpy(port_inline_words,words+i*2,8);
        float reference[16][4];
        if(audit){memcpy(reference,reg,sizeof reference);reference1264(reference);}
#if defined(__arm__)
        int16x4_t shorts;
        memcpy(&shorts,port_inline_words,8);
        vst1q_f32(reg[0],vcvtq_f32_s32(vmovl_s16(shorts)));
#else
        int16_t shorts[4];
        memcpy(shorts,port_inline_words,8);
        for(unsigned j=0;j<4;j++)reg[0][j]=(float)shorts[j];
#endif
        if(audit&&memcmp(reg,reference,sizeof reference))__builtin_trap();
        ++port_graphics.vertices;
        if(port_program_run((float const (*)[4])reg,port_draw_vertices+port_draw_count))++port_draw_count;
    }
    port_time_leave();
    audits1264+=audit;
    outputs1264+=port_draw_count-before;
    if(groups1264==1||!(groups1264&65535u))
        fprintf(stderr,"H2WORD1264 %u %u %u\n",groups1264,audits1264,outputs1264);
    return 1;
}

static void burst880(const DWORD *words,unsigned count) {
    static unsigned bursts880,fast880,words880,fallback880;
    words880+=count;
    if(!(++bursts880&16383u))
        fprintf(stderr,"H2PUSH880 %u %u %u %u\n",bursts880,words880,fast880,fallback880);
    while(count){
        if(four1264(words,count)){fast880+=8;words+=8;count-=8;continue;}
        unsigned room=port_inline_size();
        if(!room || room>64 || port_inline_count>=room){
            ++fallback880;
            port_push_method(D3DPUSH_INLINE_ARRAY,*words++);
            --count;
            continue;
        }
        unsigned take=room-port_inline_count;
        if(take>count)take=count;
        memcpy(port_inline_words+port_inline_count,words,take*sizeof(*words));
        port_inline_count+=take;
        words+=take;
        count-=take;
        fast880+=take;
        if(port_inline_count==room){
            port_inline_vertex();
            port_inline_count=0;
        }
    }
}
// Complete, adjacent 46-word particle packets only. Every method before
// begin writes a nonzero register. No state command, query or clip change
// can appear between these quads. The renderer keeps their original order.
#define PM1624(method,n) ((DWORD)(method)|((DWORD)(n)<<18))
static inline int sprite1624(const DWORD *w){
    return w[0]==PM1624(0x1a10,4) && w[5]==PM1624(0x1890,2) &&
      w[8]==PM1624(0x1a40,4) && w[13]==PM1624(0x18a8,2) &&
      w[16]==PM1624(0x1960,1) && w[18]==PM1624(0x1a30,4) &&
      w[23]==PM1624(0x1a60,4) && w[28]==PM1624(0x1a70,4) &&
      w[33]==PM1624(D3DPUSH_SET_BEGIN_END,1) && w[34]==D3DPT_QUADLIST &&
      w[35]==(PM1624(D3DPUSH_INLINE_ARRAY,8)|D3DPUSH_NOINCREMENT_FLAG) &&
      !w[36] && !w[37] && w[38]==1 && !w[39] && w[40]==0x10001 &&
      !w[41] && w[42]==0x10000 && !w[43] &&
      w[44]==PM1624(D3DPUSH_SET_BEGIN_END,1) && !w[45];
}
static inline void attrs1624(const DWORD *w,float (*r)[4]){
    memcpy(r[1],w+1,16);
    memcpy(r[2],w+6,8);r[2][2]=0.f;r[2][3]=1.f;
    memcpy(r[4],w+9,16);
    memcpy(r[5],w+14,8);r[5][2]=0.f;r[5][3]=1.f;
    for(unsigned j=0;j<4;j++)r[8][j]=(float)((w[17]>>(8*j))&255)/255.f;
    memcpy(r[3],w+19,16);
    memcpy(r[6],w+24,16);
    memcpy(r[7],w+29,16);
}
static int offload1630(const DWORD *,unsigned);
static unsigned group1624(const DWORD *w,const DWORD *end){
    static unsigned possible,combined,packets,maxlen,singles,declined;
    if(end-w<46||!sprite1624(w))return 0;
    if(!(possible++ & 32767u))
        fprintf(stderr,"H2PACK1624 %u %u %u %u %u %u\n",possible,combined,packets,maxlen,singles,declined);
    // Room is established by ordinary draws. Do not grow or change its owner.
    if(port_graphics.in_begin||port_inline_count||port_draw_count||port_frames_fewer||
       port_draw_room<8||!port_inline_table||((unsigned)port_inline_table[0].format&255)!=0x45||
       !port_program_ready()||port_program_writes_constants()||port_visibility_serial()){
        ++declined;return 0;
    }
    unsigned used=0;
    for(unsigned j=1;j<16;j++)used|=(unsigned)port_inline_table[j].format;
    if(used&240){++declined;return 0;}
    unsigned n=1;
    while(n<32&&n<port_draw_room/4&&end-w>=46*(n+1)&&sprite1624(w+n*46))++n;
    if(n==1){++singles;return 0;}
    ++combined;packets+=n;if(maxlen<n)maxlen=n;
    port_draw_begin(D3DPT_QUADLIST);
    port_graphics.primitives_begun+=n-1;
    if(offload1630(w,n))return n*46;
    for(unsigned i=0;i<n;i++,w+=46){
        attrs1624(w,port_graphics.vertex_registers);
        if(!four1264(w+36,8))__builtin_trap();
    }
    port_draw_end();
    return n*46;
}
#undef PM1624

static int running894;
static __attribute__((noinline)) void drain894(DWORD *word,DWORD *end){
running894 = 1;
	/* round 349: the push words' own time (their draws take theirs out) */
	port_time_enter(PORT_TIME_PUSH);
	while (word < end)
	{
        if(*word==(0x1a10u|(4u<<18))){
            unsigned handled=group1624(word,end);
            if(handled){word+=handled;port_push_words_read+=handled;continue;}
        }
		DWORD header = *word++, method, count, i;
		int same;
		port_push_words_read++;
		if (!header)
			continue;
		/* a jump or a call (the low two bits, or bit 29): the game writes
		   none; the rest of the block is passed over */
		if ((header & 3) || (header & 0xa0000000u))
		{
			port_graphics_note("graphics: a push word the device does not follow (a jump) ended a block: counted");
			port_push_words_passed += (unsigned long)(end - word) + 1;
			break;
		}
		method = header & 0x1ffcu;
		count = (header >> 18) & 0x7ffu;
		same = (header & D3DPUSH_NOINCREMENT_FLAG) != 0;
		if (count > (DWORD)(end - word))
			count = (DWORD)(end - word);
        if(same && method==D3DPUSH_INLINE_ARRAY && count>=2)burst880(word,count);
        else {
		for (i = 0; i < count; i++)
			port_push_method(same ? method : method + 4 * i, word[i]);
        }
		port_push_words_read += count;
		word += count;
	}
	port_time_leave();
	running894 = 0;
}
/* The words the game writes into the push buffer reach the device through
   device.c, in their place between the calls. */
void port_push_words(DWORD *word, DWORD *end)
{
	drain894(word, end);
}

void port_push_vertex_anew(void)
{
	port_inline_count = 0;
}

void port_push_run(void)
{
}

void port_push_resync(void)
{
}

void port_push_counts(unsigned long *read, unsigned long *passed)
{
	*read = port_push_words_read;
	*passed = port_push_words_passed;
}

/* D3DDevice_DrawVertices(primitive, start, count) and
   D3DDevice_DrawIndexedVertices(primitive, count, indices): the game draws
   from the streams it set (graphics_state.c keeps them) with the attribute
   table its program selection passed. Four game files call them
   (unknown_01cf50.cpp, unknown_03bcb0.cpp, unknown_03f2b0.cpp,
   unknown_224fd0.cpp): DrawVertices of quads and lists from a first
   vertex, DrawIndexedVertices of strips and lists through 16-bit indices
   the game passes itself (D3DDevice_SetIndices's base, which its one
   caller gives as 0, is added). Each vertex is read from the streams
   (port_stream_vertex above), goes through the vertex program, and the
   primitive is drawn as an immediate one. */
static unsigned long port_stream_draws, port_stream_vertices, port_stream_undrawn;

/* round 352: a draw through indices runs each index's vertex once. A
   vertex is the same whenever its index is (its streams' bytes, the
   vertex registers, the attribute table, the program and its constants
   do not change within a draw), unless the program writes a constant,
   which the next vertex then reads: such a program runs every vertex.
   The table holds, for each 16-bit index, the draw that ran it last (a
   draw's stamp) and where its result is in the draw's vertices.
   HALO2_PORT_VERTEX_REUSE=0 runs every vertex as before; with
   HALO2_PORT_VERTEX_PLAN=check each vertex reused is run again too, and
   the two compared bit for bit. */
#define PORT_STREAM_INDICES 65536
static DWORD port_stream_stamps[PORT_STREAM_INDICES];
static DWORD port_stream_places[PORT_STREAM_INDICES];
static DWORD port_stream_stamp;
static int port_stream_reuse = -1;   /* -1 not read yet */
static unsigned long port_stream_reused, port_stream_reuse_checked, port_stream_reuse_different;

void port_stream_reuse_counts(unsigned long *reused, unsigned long *checked, unsigned long *different)
{
	*reused = port_stream_reused;
	*checked = port_stream_reuse_checked;
	*different = port_stream_reuse_different;
}

/* round 357: the draw's reused vertices, copied once all are run */
static UINT *port_stream_later;
static UINT port_stream_later_room;
static int port_stream_later_room_for(UINT count)
{
	UINT *more;
	if (count <= port_stream_later_room)
		return 1;
	more = realloc(port_stream_later, (size_t)count * sizeof(*more));
	if (!more)
		return 0;
	port_stream_later = more;
	port_stream_later_room = count;
	return 1;
}

static __m128 h2_scale[4];
static void h2_fast_fill(void const *what, int lanes, DWORD wanted, float *rows)
{
	UINT const *index = what;
	size_t place[PORT_PROGRAM_BLOCK];
	__m128 const none = _mm_setzero_ps(), one = _mm_set1_ps(1.0f);
	__m128 const bytes = h2_scale[0], shorts = h2_scale[1];
	__m128i const low = _mm_set1_epi32(255);
	DWORD stride = 0;
	unsigned n, r, known = 0;
	int l, i;
	for (n = 0; n < port_stream_read_count; n++)
	{
		struct port_stream_read const *read = &port_stream_reads[n];
		float *to = rows + 4 * PORT_PROGRAM_BLOCK * read->reg;
		unsigned const count = read->count, type = read->type;
		if (!(wanted & (1u << read->reg)))
			continue;
		wanted &= ~(1u << read->reg);
		/* attributes of one stream lie one vertex size apart */
		if (!known || read->stride != stride)
		{
			stride = read->stride;
			known = 1;
			for (l = 0; l < lanes; l++)
				place[l] = (size_t)index[l] * stride;
		}
		switch(type*8+count){
case 1:
case 2:
case 3:
case 4:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = read->first + place[l];
			p[1] = read->first + place[l + 1];
			p[2] = read->first + place[l + 2];
			p[3] = read->first + place[l + 3];
			switch (0)
			{
			case 2:
				if (4 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (4 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (4 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (4 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (4 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (4 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (4 > 1)
					y = port_stream_four_shorts(p, 2);
				if (4 > 2)
					z = port_stream_four_shorts(p, 4);
				if (4 > 3)
					w = port_stream_four_shorts(p, 6);
				if (0 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (4 > 1)
						y = _mm_mul_ps(y, shorts);
					if (4 > 2)
						z = _mm_mul_ps(z, shorts);
					if (4 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 9:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = read->first + place[l];
			p[1] = read->first + place[l + 1];
			p[2] = read->first + place[l + 2];
			p[3] = read->first + place[l + 3];
			switch (1)
			{
			case 2:
				if (1 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (1 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (1 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (1 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (1 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (1 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (1 > 1)
					y = port_stream_four_shorts(p, 2);
				if (1 > 2)
					z = port_stream_four_shorts(p, 4);
				if (1 > 3)
					w = port_stream_four_shorts(p, 6);
				if (1 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (1 > 1)
						y = _mm_mul_ps(y, shorts);
					if (1 > 2)
						z = _mm_mul_ps(z, shorts);
					if (1 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 10:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = read->first + place[l];
			p[1] = read->first + place[l + 1];
			p[2] = read->first + place[l + 2];
			p[3] = read->first + place[l + 3];
			switch (1)
			{
			case 2:
				if (2 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (2 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (2 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (2 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (2 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (2 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (2 > 1)
					y = port_stream_four_shorts(p, 2);
				if (2 > 2)
					z = port_stream_four_shorts(p, 4);
				if (2 > 3)
					w = port_stream_four_shorts(p, 6);
				if (1 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (2 > 1)
						y = _mm_mul_ps(y, shorts);
					if (2 > 2)
						z = _mm_mul_ps(z, shorts);
					if (2 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 11:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = read->first + place[l];
			p[1] = read->first + place[l + 1];
			p[2] = read->first + place[l + 2];
			p[3] = read->first + place[l + 3];
			switch (1)
			{
			case 2:
				if (3 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (3 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (3 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (3 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (3 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (3 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (3 > 1)
					y = port_stream_four_shorts(p, 2);
				if (3 > 2)
					z = port_stream_four_shorts(p, 4);
				if (3 > 3)
					w = port_stream_four_shorts(p, 6);
				if (1 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (3 > 1)
						y = _mm_mul_ps(y, shorts);
					if (3 > 2)
						z = _mm_mul_ps(z, shorts);
					if (3 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 12:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = read->first + place[l];
			p[1] = read->first + place[l + 1];
			p[2] = read->first + place[l + 2];
			p[3] = read->first + place[l + 3];
			switch (1)
			{
			case 2:
				if (4 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (4 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (4 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (4 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (4 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (4 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (4 > 1)
					y = port_stream_four_shorts(p, 2);
				if (4 > 2)
					z = port_stream_four_shorts(p, 4);
				if (4 > 3)
					w = port_stream_four_shorts(p, 6);
				if (1 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (4 > 1)
						y = _mm_mul_ps(y, shorts);
					if (4 > 2)
						z = _mm_mul_ps(z, shorts);
					if (4 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 17:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = read->first + place[l];
			p[1] = read->first + place[l + 1];
			p[2] = read->first + place[l + 2];
			p[3] = read->first + place[l + 3];
			switch (2)
			{
			case 2:
				if (1 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (1 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (1 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (1 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (1 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (1 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (1 > 1)
					y = port_stream_four_shorts(p, 2);
				if (1 > 2)
					z = port_stream_four_shorts(p, 4);
				if (1 > 3)
					w = port_stream_four_shorts(p, 6);
				if (2 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (1 > 1)
						y = _mm_mul_ps(y, shorts);
					if (1 > 2)
						z = _mm_mul_ps(z, shorts);
					if (1 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 18:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = read->first + place[l];
			p[1] = read->first + place[l + 1];
			p[2] = read->first + place[l + 2];
			p[3] = read->first + place[l + 3];
			switch (2)
			{
			case 2:
				if (2 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (2 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (2 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (2 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (2 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (2 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (2 > 1)
					y = port_stream_four_shorts(p, 2);
				if (2 > 2)
					z = port_stream_four_shorts(p, 4);
				if (2 > 3)
					w = port_stream_four_shorts(p, 6);
				if (2 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (2 > 1)
						y = _mm_mul_ps(y, shorts);
					if (2 > 2)
						z = _mm_mul_ps(z, shorts);
					if (2 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 19:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = read->first + place[l];
			p[1] = read->first + place[l + 1];
			p[2] = read->first + place[l + 2];
			p[3] = read->first + place[l + 3];
			switch (2)
			{
			case 2:
				if (3 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (3 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (3 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (3 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (3 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (3 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (3 > 1)
					y = port_stream_four_shorts(p, 2);
				if (3 > 2)
					z = port_stream_four_shorts(p, 4);
				if (3 > 3)
					w = port_stream_four_shorts(p, 6);
				if (2 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (3 > 1)
						y = _mm_mul_ps(y, shorts);
					if (3 > 2)
						z = _mm_mul_ps(z, shorts);
					if (3 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 20:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = read->first + place[l];
			p[1] = read->first + place[l + 1];
			p[2] = read->first + place[l + 2];
			p[3] = read->first + place[l + 3];
			switch (2)
			{
			case 2:
				if (4 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (4 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (4 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (4 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (4 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (4 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (4 > 1)
					y = port_stream_four_shorts(p, 2);
				if (4 > 2)
					z = port_stream_four_shorts(p, 4);
				if (4 > 3)
					w = port_stream_four_shorts(p, 6);
				if (2 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (4 > 1)
						y = _mm_mul_ps(y, shorts);
					if (4 > 2)
						z = _mm_mul_ps(z, shorts);
					if (4 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 33:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = read->first + place[l];
			p[1] = read->first + place[l + 1];
			p[2] = read->first + place[l + 2];
			p[3] = read->first + place[l + 3];
			switch (4)
			{
			case 2:
				if (1 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (1 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (1 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (1 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (1 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (1 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (1 > 1)
					y = port_stream_four_shorts(p, 2);
				if (1 > 2)
					z = port_stream_four_shorts(p, 4);
				if (1 > 3)
					w = port_stream_four_shorts(p, 6);
				if (4 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (1 > 1)
						y = _mm_mul_ps(y, shorts);
					if (1 > 2)
						z = _mm_mul_ps(z, shorts);
					if (1 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 34:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = read->first + place[l];
			p[1] = read->first + place[l + 1];
			p[2] = read->first + place[l + 2];
			p[3] = read->first + place[l + 3];
			switch (4)
			{
			case 2:
				if (2 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (2 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (2 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (2 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (2 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (2 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (2 > 1)
					y = port_stream_four_shorts(p, 2);
				if (2 > 2)
					z = port_stream_four_shorts(p, 4);
				if (2 > 3)
					w = port_stream_four_shorts(p, 6);
				if (4 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (2 > 1)
						y = _mm_mul_ps(y, shorts);
					if (2 > 2)
						z = _mm_mul_ps(z, shorts);
					if (2 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 35:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = read->first + place[l];
			p[1] = read->first + place[l + 1];
			p[2] = read->first + place[l + 2];
			p[3] = read->first + place[l + 3];
			switch (4)
			{
			case 2:
				if (3 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (3 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (3 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (3 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (3 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (3 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (3 > 1)
					y = port_stream_four_shorts(p, 2);
				if (3 > 2)
					z = port_stream_four_shorts(p, 4);
				if (3 > 3)
					w = port_stream_four_shorts(p, 6);
				if (4 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (3 > 1)
						y = _mm_mul_ps(y, shorts);
					if (3 > 2)
						z = _mm_mul_ps(z, shorts);
					if (3 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 36:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = read->first + place[l];
			p[1] = read->first + place[l + 1];
			p[2] = read->first + place[l + 2];
			p[3] = read->first + place[l + 3];
			switch (4)
			{
			case 2:
				if (4 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (4 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (4 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (4 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (4 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (4 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (4 > 1)
					y = port_stream_four_shorts(p, 2);
				if (4 > 2)
					z = port_stream_four_shorts(p, 4);
				if (4 > 3)
					w = port_stream_four_shorts(p, 6);
				if (4 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (4 > 1)
						y = _mm_mul_ps(y, shorts);
					if (4 > 2)
						z = _mm_mul_ps(z, shorts);
					if (4 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 41:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = read->first + place[l];
			p[1] = read->first + place[l + 1];
			p[2] = read->first + place[l + 2];
			p[3] = read->first + place[l + 3];
			switch (5)
			{
			case 2:
				if (1 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (1 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (1 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (1 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (1 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (1 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (1 > 1)
					y = port_stream_four_shorts(p, 2);
				if (1 > 2)
					z = port_stream_four_shorts(p, 4);
				if (1 > 3)
					w = port_stream_four_shorts(p, 6);
				if (5 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (1 > 1)
						y = _mm_mul_ps(y, shorts);
					if (1 > 2)
						z = _mm_mul_ps(z, shorts);
					if (1 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 42:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = read->first + place[l];
			p[1] = read->first + place[l + 1];
			p[2] = read->first + place[l + 2];
			p[3] = read->first + place[l + 3];
			switch (5)
			{
			case 2:
				if (2 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (2 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (2 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (2 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (2 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (2 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (2 > 1)
					y = port_stream_four_shorts(p, 2);
				if (2 > 2)
					z = port_stream_four_shorts(p, 4);
				if (2 > 3)
					w = port_stream_four_shorts(p, 6);
				if (5 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (2 > 1)
						y = _mm_mul_ps(y, shorts);
					if (2 > 2)
						z = _mm_mul_ps(z, shorts);
					if (2 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 43:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = read->first + place[l];
			p[1] = read->first + place[l + 1];
			p[2] = read->first + place[l + 2];
			p[3] = read->first + place[l + 3];
			switch (5)
			{
			case 2:
				if (3 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (3 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (3 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (3 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (3 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (3 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (3 > 1)
					y = port_stream_four_shorts(p, 2);
				if (3 > 2)
					z = port_stream_four_shorts(p, 4);
				if (3 > 3)
					w = port_stream_four_shorts(p, 6);
				if (5 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (3 > 1)
						y = _mm_mul_ps(y, shorts);
					if (3 > 2)
						z = _mm_mul_ps(z, shorts);
					if (3 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 44:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = read->first + place[l];
			p[1] = read->first + place[l + 1];
			p[2] = read->first + place[l + 2];
			p[3] = read->first + place[l + 3];
			switch (5)
			{
			case 2:
				if (4 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (4 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (4 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (4 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (4 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (4 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (4 > 1)
					y = port_stream_four_shorts(p, 2);
				if (4 > 2)
					z = port_stream_four_shorts(p, 4);
				if (4 > 3)
					w = port_stream_four_shorts(p, 6);
				if (5 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (4 > 1)
						y = _mm_mul_ps(y, shorts);
					if (4 > 2)
						z = _mm_mul_ps(z, shorts);
					if (4 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 49:
case 50:
case 51:
case 52:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = read->first + place[l];
			p[1] = read->first + place[l + 1];
			p[2] = read->first + place[l + 2];
			p[3] = read->first + place[l + 3];
			switch (6)
			{
			case 2:
				if (4 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (4 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (4 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (4 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (4 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (4 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (4 > 1)
					y = port_stream_four_shorts(p, 2);
				if (4 > 2)
					z = port_stream_four_shorts(p, 4);
				if (4 > 3)
					w = port_stream_four_shorts(p, 6);
				if (6 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (4 > 1)
						y = _mm_mul_ps(y, shorts);
					if (4 > 2)
						z = _mm_mul_ps(z, shorts);
					if (4 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
default: for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = read->first + place[l];
			p[1] = read->first + place[l + 1];
			p[2] = read->first + place[l + 2];
			p[3] = read->first + place[l + 3];
			switch (type)
			{
			case 2:
				if (count == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (count == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (count == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (count > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (count > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (count > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (count > 1)
					y = port_stream_four_shorts(p, 2);
				if (count > 2)
					z = port_stream_four_shorts(p, 4);
				if (count > 3)
					w = port_stream_four_shorts(p, 6);
				if (type == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (count > 1)
						y = _mm_mul_ps(y, shorts);
					if (count > 2)
						z = _mm_mul_ps(z, shorts);
					if (count > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;}
	}
	/* the registers no stream gives: the vertex registers, every lane */
    _Static_assert(PORT_VERTEX_REGISTERS==16 && PORT_PROGRAM_BLOCK==16,"register window");
    for (wanted &= 0xffffu; wanted; wanted &= wanted-1u) {
        r = __builtin_ctz(wanted);
			for (i = 0; i < 4; i++)
			{
				float *to = rows + PORT_PROGRAM_BLOCK * (4 * r + (unsigned)i);
				__m128 const v = _mm_castsi128_ps(_mm_set1_epi32(
					((int32_t const *)(void const *)port_graphics.vertex_registers[r])[i]));
				for (l = 0; l < lanes; l += 4)
					_mm_storeu_ps(to + l, v);
			}
    }
}
/* No pointer escapes the immutable task. Source streams are gathered in
 * original vertex order into separate arrays of the exact declared width. */
struct H2PackedRead { BYTE const *first; DWORD stride; unsigned char reg,type,count; };
struct H2Packed {
    void (*decode)(struct H2Packed const *,unsigned,int,float *);
    struct H2PackedRead fields[16];
    unsigned count,mask;
    float registers[16][4];
    unsigned char *data __attribute__((aligned(16)));
    unsigned used1447;
};
typedef int H2Pack(struct H2Packed *,unsigned,unsigned,const UINT *);

_Static_assert(__builtin_offsetof(struct H2Packed,decode)==0,"worker decode ABI");
_Static_assert(__builtin_offsetof(struct H2Packed,fields)==4,"worker reads ABI");
_Static_assert(__builtin_offsetof(struct H2Packed,data)==464,"worker payload ABI");
_Static_assert(sizeof(struct H2Packed)==480,"worker stride ABI");
static void decode_packed(struct H2Packed const *input,unsigned base,int lanes,float *rows)
{
	DWORD wanted = input->mask;
	
	__m128 const none = _mm_setzero_ps(), one = _mm_set1_ps(1.0f);
	__m128 const bytes = h2_scale[0], shorts = h2_scale[1];
	__m128i const low = _mm_set1_epi32(255);
	
	unsigned n, r;
	int l, i;
	for (n = 0; n < input->count; n++)
	{
		struct H2PackedRead const *read = &input->fields[n];
		float *to = rows + 4 * PORT_PROGRAM_BLOCK * read->reg;
		unsigned const count = read->count, type = read->type;
		if (!(wanted & (1u << read->reg)))
			continue;
		wanted &= ~(1u << read->reg);
		const size_t step=read->stride;
        BYTE const *first=read->first+(size_t)base*step;
        if(type==2 && step==4*count){
            // The packed buffer is contiguous here. Use byte loads so
            // even unaligned streams preserve every float bit pattern.
            for(l=0;l<lanes;l+=4,to+=4){
                BYTE const *v=first+l*step;
                float32x4_t x,y=none,z=none,w=one;
                if(count==1)x=vreinterpretq_f32_u8(vld1q_u8(v));
                else if(count==2){
                    const float32x4_t a=vreinterpretq_f32_u8(vld1q_u8(v));
                    const float32x4_t b=vreinterpretq_f32_u8(vld1q_u8(v+16));
                    const float32x4x2_t xy=vuzpq_f32(a,b);
                    x=xy.val[0];y=xy.val[1];
                }else if(count==3){
                    // vld3.32 with no alignment hint, packed stream offset
                    // zero because the field fills the entire stride.
                    const float32x4x3_t xyz=vld3q_f32((float const *)(void const *)v);
                    x=xyz.val[0];y=xyz.val[1];z=xyz.val[2];
                }else{
                    const float32x4x4_t f=vld4q_f32((float const *)(void const *)v);
                    x=f.val[0];y=f.val[1];z=f.val[2];w=f.val[3];
                }
                vst1q_f32(to,x);
                vst1q_f32(to+PORT_PROGRAM_BLOCK,y);
                vst1q_f32(to+2*PORT_PROGRAM_BLOCK,z);
                vst1q_f32(to+3*PORT_PROGRAM_BLOCK,w);
            }
            continue;
        }
        switch(type*8+count){
case 1:
case 2:
case 3:
case 4:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = first+(size_t)(l+0)*step;
			p[1] = first+(size_t)(l+1)*step;
			p[2] = first+(size_t)(l+2)*step;
			p[3] = first+(size_t)(l+3)*step;
			switch (0)
			{
			case 2:
				if (4 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (4 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (4 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (4 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (4 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (4 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (4 > 1)
					y = port_stream_four_shorts(p, 2);
				if (4 > 2)
					z = port_stream_four_shorts(p, 4);
				if (4 > 3)
					w = port_stream_four_shorts(p, 6);
				if (0 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (4 > 1)
						y = _mm_mul_ps(y, shorts);
					if (4 > 2)
						z = _mm_mul_ps(z, shorts);
					if (4 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 9:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = first+(size_t)(l+0)*step;
			p[1] = first+(size_t)(l+1)*step;
			p[2] = first+(size_t)(l+2)*step;
			p[3] = first+(size_t)(l+3)*step;
			switch (1)
			{
			case 2:
				if (1 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (1 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (1 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (1 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (1 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (1 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (1 > 1)
					y = port_stream_four_shorts(p, 2);
				if (1 > 2)
					z = port_stream_four_shorts(p, 4);
				if (1 > 3)
					w = port_stream_four_shorts(p, 6);
				if (1 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (1 > 1)
						y = _mm_mul_ps(y, shorts);
					if (1 > 2)
						z = _mm_mul_ps(z, shorts);
					if (1 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 10:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = first+(size_t)(l+0)*step;
			p[1] = first+(size_t)(l+1)*step;
			p[2] = first+(size_t)(l+2)*step;
			p[3] = first+(size_t)(l+3)*step;
			switch (1)
			{
			case 2:
				if (2 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (2 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (2 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (2 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (2 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (2 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (2 > 1)
					y = port_stream_four_shorts(p, 2);
				if (2 > 2)
					z = port_stream_four_shorts(p, 4);
				if (2 > 3)
					w = port_stream_four_shorts(p, 6);
				if (1 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (2 > 1)
						y = _mm_mul_ps(y, shorts);
					if (2 > 2)
						z = _mm_mul_ps(z, shorts);
					if (2 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 11:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = first+(size_t)(l+0)*step;
			p[1] = first+(size_t)(l+1)*step;
			p[2] = first+(size_t)(l+2)*step;
			p[3] = first+(size_t)(l+3)*step;
			switch (1)
			{
			case 2:
				if (3 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (3 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (3 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (3 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (3 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (3 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (3 > 1)
					y = port_stream_four_shorts(p, 2);
				if (3 > 2)
					z = port_stream_four_shorts(p, 4);
				if (3 > 3)
					w = port_stream_four_shorts(p, 6);
				if (1 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (3 > 1)
						y = _mm_mul_ps(y, shorts);
					if (3 > 2)
						z = _mm_mul_ps(z, shorts);
					if (3 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 12:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = first+(size_t)(l+0)*step;
			p[1] = first+(size_t)(l+1)*step;
			p[2] = first+(size_t)(l+2)*step;
			p[3] = first+(size_t)(l+3)*step;
			switch (1)
			{
			case 2:
				if (4 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (4 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (4 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (4 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (4 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (4 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (4 > 1)
					y = port_stream_four_shorts(p, 2);
				if (4 > 2)
					z = port_stream_four_shorts(p, 4);
				if (4 > 3)
					w = port_stream_four_shorts(p, 6);
				if (1 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (4 > 1)
						y = _mm_mul_ps(y, shorts);
					if (4 > 2)
						z = _mm_mul_ps(z, shorts);
					if (4 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 17:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = first+(size_t)(l+0)*step;
			p[1] = first+(size_t)(l+1)*step;
			p[2] = first+(size_t)(l+2)*step;
			p[3] = first+(size_t)(l+3)*step;
			switch (2)
			{
			case 2:
				if (1 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (1 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (1 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (1 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (1 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (1 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (1 > 1)
					y = port_stream_four_shorts(p, 2);
				if (1 > 2)
					z = port_stream_four_shorts(p, 4);
				if (1 > 3)
					w = port_stream_four_shorts(p, 6);
				if (2 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (1 > 1)
						y = _mm_mul_ps(y, shorts);
					if (1 > 2)
						z = _mm_mul_ps(z, shorts);
					if (1 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 18:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = first+(size_t)(l+0)*step;
			p[1] = first+(size_t)(l+1)*step;
			p[2] = first+(size_t)(l+2)*step;
			p[3] = first+(size_t)(l+3)*step;
			switch (2)
			{
			case 2:
				if (2 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (2 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (2 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (2 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (2 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (2 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (2 > 1)
					y = port_stream_four_shorts(p, 2);
				if (2 > 2)
					z = port_stream_four_shorts(p, 4);
				if (2 > 3)
					w = port_stream_four_shorts(p, 6);
				if (2 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (2 > 1)
						y = _mm_mul_ps(y, shorts);
					if (2 > 2)
						z = _mm_mul_ps(z, shorts);
					if (2 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 19:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = first+(size_t)(l+0)*step;
			p[1] = first+(size_t)(l+1)*step;
			p[2] = first+(size_t)(l+2)*step;
			p[3] = first+(size_t)(l+3)*step;
			switch (2)
			{
			case 2:
				if (3 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (3 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (3 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (3 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (3 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (3 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (3 > 1)
					y = port_stream_four_shorts(p, 2);
				if (3 > 2)
					z = port_stream_four_shorts(p, 4);
				if (3 > 3)
					w = port_stream_four_shorts(p, 6);
				if (2 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (3 > 1)
						y = _mm_mul_ps(y, shorts);
					if (3 > 2)
						z = _mm_mul_ps(z, shorts);
					if (3 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 20:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = first+(size_t)(l+0)*step;
			p[1] = first+(size_t)(l+1)*step;
			p[2] = first+(size_t)(l+2)*step;
			p[3] = first+(size_t)(l+3)*step;
			switch (2)
			{
			case 2:
				if (4 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (4 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (4 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (4 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (4 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (4 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (4 > 1)
					y = port_stream_four_shorts(p, 2);
				if (4 > 2)
					z = port_stream_four_shorts(p, 4);
				if (4 > 3)
					w = port_stream_four_shorts(p, 6);
				if (2 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (4 > 1)
						y = _mm_mul_ps(y, shorts);
					if (4 > 2)
						z = _mm_mul_ps(z, shorts);
					if (4 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 33:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = first+(size_t)(l+0)*step;
			p[1] = first+(size_t)(l+1)*step;
			p[2] = first+(size_t)(l+2)*step;
			p[3] = first+(size_t)(l+3)*step;
			switch (4)
			{
			case 2:
				if (1 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (1 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (1 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (1 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (1 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (1 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (1 > 1)
					y = port_stream_four_shorts(p, 2);
				if (1 > 2)
					z = port_stream_four_shorts(p, 4);
				if (1 > 3)
					w = port_stream_four_shorts(p, 6);
				if (4 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (1 > 1)
						y = _mm_mul_ps(y, shorts);
					if (1 > 2)
						z = _mm_mul_ps(z, shorts);
					if (1 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 34:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = first+(size_t)(l+0)*step;
			p[1] = first+(size_t)(l+1)*step;
			p[2] = first+(size_t)(l+2)*step;
			p[3] = first+(size_t)(l+3)*step;
			switch (4)
			{
			case 2:
				if (2 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (2 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (2 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (2 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (2 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (2 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (2 > 1)
					y = port_stream_four_shorts(p, 2);
				if (2 > 2)
					z = port_stream_four_shorts(p, 4);
				if (2 > 3)
					w = port_stream_four_shorts(p, 6);
				if (4 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (2 > 1)
						y = _mm_mul_ps(y, shorts);
					if (2 > 2)
						z = _mm_mul_ps(z, shorts);
					if (2 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 35:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = first+(size_t)(l+0)*step;
			p[1] = first+(size_t)(l+1)*step;
			p[2] = first+(size_t)(l+2)*step;
			p[3] = first+(size_t)(l+3)*step;
			switch (4)
			{
			case 2:
				if (3 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (3 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (3 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (3 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (3 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (3 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (3 > 1)
					y = port_stream_four_shorts(p, 2);
				if (3 > 2)
					z = port_stream_four_shorts(p, 4);
				if (3 > 3)
					w = port_stream_four_shorts(p, 6);
				if (4 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (3 > 1)
						y = _mm_mul_ps(y, shorts);
					if (3 > 2)
						z = _mm_mul_ps(z, shorts);
					if (3 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 36:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = first+(size_t)(l+0)*step;
			p[1] = first+(size_t)(l+1)*step;
			p[2] = first+(size_t)(l+2)*step;
			p[3] = first+(size_t)(l+3)*step;
			switch (4)
			{
			case 2:
				if (4 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (4 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (4 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (4 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (4 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (4 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (4 > 1)
					y = port_stream_four_shorts(p, 2);
				if (4 > 2)
					z = port_stream_four_shorts(p, 4);
				if (4 > 3)
					w = port_stream_four_shorts(p, 6);
				if (4 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (4 > 1)
						y = _mm_mul_ps(y, shorts);
					if (4 > 2)
						z = _mm_mul_ps(z, shorts);
					if (4 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 41:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = first+(size_t)(l+0)*step;
			p[1] = first+(size_t)(l+1)*step;
			p[2] = first+(size_t)(l+2)*step;
			p[3] = first+(size_t)(l+3)*step;
			switch (5)
			{
			case 2:
				if (1 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (1 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (1 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (1 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (1 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (1 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (1 > 1)
					y = port_stream_four_shorts(p, 2);
				if (1 > 2)
					z = port_stream_four_shorts(p, 4);
				if (1 > 3)
					w = port_stream_four_shorts(p, 6);
				if (5 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (1 > 1)
						y = _mm_mul_ps(y, shorts);
					if (1 > 2)
						z = _mm_mul_ps(z, shorts);
					if (1 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 42:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = first+(size_t)(l+0)*step;
			p[1] = first+(size_t)(l+1)*step;
			p[2] = first+(size_t)(l+2)*step;
			p[3] = first+(size_t)(l+3)*step;
			switch (5)
			{
			case 2:
				if (2 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (2 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (2 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (2 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (2 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (2 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (2 > 1)
					y = port_stream_four_shorts(p, 2);
				if (2 > 2)
					z = port_stream_four_shorts(p, 4);
				if (2 > 3)
					w = port_stream_four_shorts(p, 6);
				if (5 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (2 > 1)
						y = _mm_mul_ps(y, shorts);
					if (2 > 2)
						z = _mm_mul_ps(z, shorts);
					if (2 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 43:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = first+(size_t)(l+0)*step;
			p[1] = first+(size_t)(l+1)*step;
			p[2] = first+(size_t)(l+2)*step;
			p[3] = first+(size_t)(l+3)*step;
			switch (5)
			{
			case 2:
				if (3 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (3 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (3 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (3 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (3 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (3 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (3 > 1)
					y = port_stream_four_shorts(p, 2);
				if (3 > 2)
					z = port_stream_four_shorts(p, 4);
				if (3 > 3)
					w = port_stream_four_shorts(p, 6);
				if (5 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (3 > 1)
						y = _mm_mul_ps(y, shorts);
					if (3 > 2)
						z = _mm_mul_ps(z, shorts);
					if (3 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 44:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = first+(size_t)(l+0)*step;
			p[1] = first+(size_t)(l+1)*step;
			p[2] = first+(size_t)(l+2)*step;
			p[3] = first+(size_t)(l+3)*step;
			switch (5)
			{
			case 2:
				if (4 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (4 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (4 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (4 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (4 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (4 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (4 > 1)
					y = port_stream_four_shorts(p, 2);
				if (4 > 2)
					z = port_stream_four_shorts(p, 4);
				if (4 > 3)
					w = port_stream_four_shorts(p, 6);
				if (5 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (4 > 1)
						y = _mm_mul_ps(y, shorts);
					if (4 > 2)
						z = _mm_mul_ps(z, shorts);
					if (4 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
case 49:
case 50:
case 51:
case 52:
for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = first+(size_t)(l+0)*step;
			p[1] = first+(size_t)(l+1)*step;
			p[2] = first+(size_t)(l+2)*step;
			p[3] = first+(size_t)(l+3)*step;
			switch (6)
			{
			case 2:
				if (4 == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (4 == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (4 == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (4 > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (4 > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (4 > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (4 > 1)
					y = port_stream_four_shorts(p, 2);
				if (4 > 2)
					z = port_stream_four_shorts(p, 4);
				if (4 > 3)
					w = port_stream_four_shorts(p, 6);
				if (6 == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (4 > 1)
						y = _mm_mul_ps(y, shorts);
					if (4 > 2)
						z = _mm_mul_ps(z, shorts);
					if (4 > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;
default: for (l = 0; l < lanes; l += 4, to += 4)
		{
			BYTE const *p[4];
			__m128 x, y = none, z = none, w = one;
			p[0] = first+(size_t)(l+0)*step;
			p[1] = first+(size_t)(l+1)*step;
			p[2] = first+(size_t)(l+2)*step;
			p[3] = first+(size_t)(l+3)*step;
			switch (type)
			{
			case 2:
				if (count == 1)
					x = _mm_castsi128_ps(port_stream_four_words(p, 0));
				else
					port_stream_four_pairs(p, 0, &x, &y);
				if (count == 3)
					z = _mm_castsi128_ps(port_stream_four_words(p, 8));
				else if (count == 4)
					port_stream_four_pairs(p, 8, &z, &w);
				break;
			case 0:
			{
				/* a colour word: red in bits 16 to 23 first */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 16), low)), bytes);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(words, 8), low)), bytes);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(words, low)), bytes);
				w = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(words, 24)), bytes);
				break;
			}
			case 4:
				x = _mm_mul_ps(port_stream_four_bytes(p, 0), bytes);
				if (count > 1)
					y = _mm_mul_ps(port_stream_four_bytes(p, 1), bytes);
				if (count > 2)
					z = _mm_mul_ps(port_stream_four_bytes(p, 2), bytes);
				if (count > 3)
					w = _mm_mul_ps(port_stream_four_bytes(p, 3), bytes);
				break;
			case 1: case 5:
				x = port_stream_four_shorts(p, 0);
				if (count > 1)
					y = port_stream_four_shorts(p, 2);
				if (count > 2)
					z = port_stream_four_shorts(p, 4);
				if (count > 3)
					w = port_stream_four_shorts(p, 6);
				if (type == 1)
				{
					x = _mm_mul_ps(x, shorts);
					if (count > 1)
						y = _mm_mul_ps(y, shorts);
					if (count > 2)
						z = _mm_mul_ps(z, shorts);
					if (count > 3)
						w = _mm_mul_ps(w, shorts);
				}
				break;
			default:
			{
				/* three packed parts: 11, 11 and 10 bits, signed */
				__m128i const words = step==4 ? vreinterpretq_s32_u8(vld1q_u8(p[0])) : port_stream_four_words(p, 0);
				__m128 const wide = h2_scale[2];
				x = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 21), 21)), wide);
				y = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_slli_epi32(words, 10), 21)), wide);
				z = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(words, 22)), h2_scale[3]);
				break;
			}
			}
			_mm_storeu_ps(to, x);
			_mm_storeu_ps(to + PORT_PROGRAM_BLOCK, y);
			_mm_storeu_ps(to + 2 * PORT_PROGRAM_BLOCK, z);
			_mm_storeu_ps(to + 3 * PORT_PROGRAM_BLOCK, w);
		} break;}
	}
	/* the registers no stream gives: the vertex registers, every lane */
    _Static_assert(PORT_VERTEX_REGISTERS==16 && PORT_PROGRAM_BLOCK==16,"register window");
    for (wanted &= 0xffffu; wanted; wanted &= wanted-1u) {
        r = __builtin_ctz(wanted);
			for (i = 0; i < 4; i++)
			{
				float *to = rows + PORT_PROGRAM_BLOCK * (4 * r + (unsigned)i);
				__m128 const v = _mm_castsi128_ps(_mm_set1_epi32(
					((int32_t const *)(void const *)input->registers[r])[i]));
				for (l = 0; l < lanes; l += 4)
					_mm_storeu_ps(to + l, v);
			}
    }
}
/* Classify only fully populated layouts. The job owns this copy until completion.
 * Each specialized writer sets exactly the requested registers, including w. */
_Static_assert(PORT_PROGRAM_BLOCK==16,"revisit the vector group stride");
enum { H580=PORT_PROGRAM_BLOCK };
static inline void store580(float *p,float32x4_t x,float32x4_t y,float32x4_t z,float32x4_t w){
    vst1q_f32(p,x);vst1q_f32(p+H580,y);vst1q_f32(p+2*H580,z);vst1q_f32(p+3*H580,w);
}
static inline void normal580(float *p,int32x4_t raw){
    const int32x4_t x=vshrq_n_s32(vshlq_n_s32(raw,21),21);
    const int32x4_t y=vshrq_n_s32(vshlq_n_s32(raw,10),21);
    const int32x4_t z=vshrq_n_s32(raw,22);
    store580(p,vmulq_f32(vcvtq_f32_s32(x),h2_scale[2]),vmulq_f32(vcvtq_f32_s32(y),h2_scale[2]),
             vmulq_f32(vcvtq_f32_s32(z),h2_scale[3]),vdupq_n_f32(1.f));
}
static inline void pos580(const struct H2Packed *in,unsigned base,int lanes,float *rows){
    const float *p=(const float *)(const void *)in->fields[0].first+base*3;
    for(int j=0;j<lanes;j+=4){
        const float32x4x3_t v=vld3q_f32(p+3*j);
        store580(rows+j,v.val[0],v.val[1],v.val[2],vdupq_n_f32(1.f));
    }
}
static inline void uv580(const struct H2Packed *in,unsigned base,int lanes,float *rows){
    const BYTE *p=in->fields[1].first+base*8;
    for(int j=0;j<lanes;j+=4){
        float32x4x2_t v=vuzpq_f32(vreinterpretq_f32_u8(vld1q_u8(p+8*j)),vreinterpretq_f32_u8(vld1q_u8(p+8*j+16)));
        store580(rows+4*H580+j,v.val[0],v.val[1],vdupq_n_f32(0),vdupq_n_f32(1));
    }
}
static void data1_580(const struct H2Packed *in,unsigned base,int lanes,float *rows){pos580(in,base,lanes,rows);}
static void data3_580(const struct H2Packed *in,unsigned base,int lanes,float *rows){
    pos580(in,base,lanes,rows);uv580(in,base,lanes,rows);
}
static void data31_580(const struct H2Packed *in,unsigned base,int lanes,float *rows){
    pos580(in,base,lanes,rows);uv580(in,base,lanes,rows);
    const int32_t *p=(const int32_t *)(const void *)in->fields[2].first+base*3;
    for(int j=0;j<lanes;j+=4){
        const int32x4x3_t v=vld3q_s32(p+3*j);
        normal580(rows+8*H580+j,v.val[0]);normal580(rows+12*H580+j,v.val[1]);normal580(rows+16*H580+j,v.val[2]);
    }
}
static inline int field580(const struct H2PackedRead *f,unsigned reg,unsigned type,unsigned width,unsigned step){
    return f->reg==reg&&f->type==type&&f->count==width&&f->stride==step;
}
/* All streams are private, padded to complete quads. Keep the same FP operations
 * and signs, including -32768. Unspecified lanes remain untouched. */
static inline float32x4_t signed582(int16x4_t s){
    return vmulq_f32(vcvtq_f32_s32(vmovl_s16(s)),h2_scale[1]);
}
static inline float32x4_t byte582(uint8x8_t s){
    return vmulq_f32(vcvtq_f32_u32(vmovl_u16(vget_low_u16(vmovl_u8(s)))),h2_scale[0]);
}
static inline void xyz582(const struct H2Packed *in,unsigned base,int lanes,float *rows){
    const int16_t *p=(const int16_t *)(const void *)in->fields[0].first+base*3;
    for(int j=0;j<lanes;j+=4){
        int16x4x3_t v=vld3_s16(p+3*j);
        store580(rows+j,signed582(v.val[0]),signed582(v.val[1]),signed582(v.val[2]),vdupq_n_f32(1.f));
    }
}
static inline void tex582(const struct H2Packed *in,unsigned base,int lanes,float *rows,unsigned i){
    const int16_t *p=(const int16_t *)(const void *)in->fields[i].first+base*2;
    for(int j=0;j<lanes;j+=4){
        int16x4x2_t v=vld2_s16(p+2*j);
        store580(rows+4*H580*i+j,signed582(v.val[0]),signed582(v.val[1]),vdupq_n_f32(0.f),vdupq_n_f32(1.f));
    }
}
static inline void triple582(const struct H2Packed *in,unsigned base,int lanes,float *rows,unsigned k){
    const int32_t *p=(const int32_t *)(const void *)in->fields[k].first+base*3;
    for(int j=0;j<lanes;j+=4){
        int32x4x3_t v=vld3q_s32(p+3*j);
        normal580(rows+4*k*H580+j,v.val[0]);
        normal580(rows+(4*k+4)*H580+j,v.val[1]);
        normal580(rows+(4*k+8)*H580+j,v.val[2]);
    }
}
static inline void word582(const struct H2Packed *in,unsigned base,int lanes,float *rows,unsigned i){
    const int32_t *p=(const int32_t *)(const void *)in->fields[i].first+base;
    for(int j=0;j<lanes;j+=4)normal580(rows+4*H580*i+j,vld1q_s32(p+j));
}
static inline void rgb582(const struct H2Packed *in,unsigned base,int lanes,float *rows){
    const uint8_t *p=in->fields[6].first+base*3;
    for(int j=0;j<lanes;j+=4){
        const uint8_t *s=p+3*j;
        uint8x8x2_t v={{vld1_u8(s),vld1_u8(s+4)}};
        uint8x8_t xy=vtbl2_u8(v,(uint8x8_t){0,3,6,13,1,4,7,14});
        uint8x8_t z=vtbl2_u8(v,(uint8x8_t){2,5,12,15,0,0,0,0});
        store580(rows+24*H580+j,byte582(xy),byte582(vext_u8(xy,xy,4)),byte582(z),vdupq_n_f32(1.f));
    }
}
static inline void bone582(const struct H2Packed *in,unsigned base,int lanes,float *rows){
    const int16_t *p=(const int16_t *)(const void *)in->fields[0].first+base*4;
    for(int j=0;j<lanes;j+=4){
        int16x4x4_t v=vld4_s16(p+4*j);
        store580(rows+j,signed582(v.val[0]),signed582(v.val[1]),signed582(v.val[2]),vdupq_n_f32(1.f));
        uint16x4_t idx=vand_u16(vreinterpret_u16_s16(v.val[3]),vdup_n_u16(255));
        store580(rows+4*H580+j,vmulq_f32(vcvtq_f32_u32(vmovl_u16(idx)),h2_scale[0]),
            vdupq_n_f32(0.f),vdupq_n_f32(0.f),vdupq_n_f32(1.f));
    }
}
static inline void default582(const struct H2Packed *in,int lanes,float *rows,unsigned r){
    for(unsigned i=0;i<4;++i){
        uint32_t raw;
        __builtin_memcpy(&raw,(const char*)in->registers[r]+i*4,4);
        float32x4_t v=vreinterpretq_f32_u32(vdupq_n_u32(raw));
        for(int j=0;j<lanes;j+=4)vst1q_f32(rows+(4*r+i)*H580+j,v);
    }
}
static void draw582_1(const struct H2Packed *in,unsigned base,int lanes,float *rows){
    xyz582(in,base,lanes,rows);
    tex582(in,base,lanes,rows,1);
    triple582(in,base,lanes,rows,2);
}
static void draw582_2(const struct H2Packed *in,unsigned base,int lanes,float *rows){
    pos580(in,base,lanes,rows);
    uv580(in,base,lanes,rows);
    triple582(in,base,lanes,rows,2);
    word582(in,base,lanes,rows,5);
    tex582(in,base,lanes,rows,6);
}
static void draw582_3(const struct H2Packed *in,unsigned base,int lanes,float *rows){
    xyz582(in,base,lanes,rows);
    tex582(in,base,lanes,rows,1);
    triple582(in,base,lanes,rows,2);
    word582(in,base,lanes,rows,5);
    rgb582(in,base,lanes,rows);
}
static void draw582_4(const struct H2Packed *in,unsigned base,int lanes,float *rows){
    pos580(in,base,lanes,rows);
    uv580(in,base,lanes,rows);
    default582(in,lanes,rows,10);
}
static void draw582_5(const struct H2Packed *in,unsigned base,int lanes,float *rows){
    bone582(in,base,lanes,rows);
    tex582(in,base,lanes,rows,2);
    triple582(in,base,lanes,rows,3);
}
static void draw582_6(const struct H2Packed *in,unsigned base,int lanes,float *rows){
    bone582(in,base,lanes,rows);
    tex582(in,base,lanes,rows,2);
}
static void draw582_7(const struct H2Packed *in,unsigned base,int lanes,float *rows){
    pos580(in,base,lanes,rows);
    uv580(in,base,lanes,rows);
    triple582(in,base,lanes,rows,2);
    word582(in,base,lanes,rows,5);
    rgb582(in,base,lanes,rows);
}
static void draw582_8(const struct H2Packed *in,unsigned base,int lanes,float *rows){
    xyz582(in,base,lanes,rows);
    tex582(in,base,lanes,rows,1);
}
static void draw582_9(const struct H2Packed *in,unsigned base,int lanes,float *rows){
    xyz582(in,base,lanes,rows);
    tex582(in,base,lanes,rows,1);
    triple582(in,base,lanes,rows,2);
    word582(in,base,lanes,rows,5);
    tex582(in,base,lanes,rows,6);
}
static void draw582_10(const struct H2Packed *in,unsigned base,int lanes,float *rows){
    bone582(in,base,lanes,rows);
    tex582(in,base,lanes,rows,2);
    default582(in,lanes,rows,10);
}
static void draw582_11(const struct H2Packed *in,unsigned base,int lanes,float *rows){
    pos580(in,base,lanes,rows);
}
static void draw582_12(const struct H2Packed *in,unsigned base,int lanes,float *rows){
    pos580(in,base,lanes,rows);
    uv580(in,base,lanes,rows);
}
static void draw582_13(const struct H2Packed *in,unsigned base,int lanes,float *rows){
    pos580(in,base,lanes,rows);
    uv580(in,base,lanes,rows);
    triple582(in,base,lanes,rows,2);
}
static void draw582_14(const struct H2Packed *in,unsigned base,int lanes,float *rows){
    bone582(in,base,lanes,rows);
    tex582(in,base,lanes,rows,2);
    word582(in,base,lanes,rows,3);
    default582(in,lanes,rows,11);
    default582(in,lanes,rows,12);
    default582(in,lanes,rows,13);
    default582(in,lanes,rows,14);
    default582(in,lanes,rows,15);
}
static void draw582_15(const struct H2Packed *in,unsigned base,int lanes,float *rows){
    xyz582(in,base,lanes,rows);
    tex582(in,base,lanes,rows,1);
    word582(in,base,lanes,rows,2);
    default582(in,lanes,rows,10);
    default582(in,lanes,rows,11);
}
static void draw582_16(const struct H2Packed *in,unsigned base,int lanes,float *rows){
    xyz582(in,base,lanes,rows);
    tex582(in,base,lanes,rows,1);
    word582(in,base,lanes,rows,2);
    default582(in,lanes,rows,11);
    default582(in,lanes,rows,12);
    default582(in,lanes,rows,13);
    default582(in,lanes,rows,14);
    default582(in,lanes,rows,15);
}
static unsigned choose582(struct H2Packed *in){const struct H2PackedRead *f=in->fields;
    if(in->mask==31u&&in->count==5&&field580(f+0,0,1,3,6)&&!((uintptr_t)f[0].first&1)&&field580(f+1,1,1,2,4)&&!((uintptr_t)f[1].first&1)&&field580(f+2,2,6,1,12)&&!((uintptr_t)f[2].first&3)&&field580(f+3,3,6,1,12)&&f[3].first==f[2].first+4&&field580(f+4,4,6,1,12)&&f[4].first==f[2].first+8){in->decode=draw582_1;return 1;}
    if(in->mask==127u&&in->count==7&&field580(f+0,0,2,3,12)&&!((uintptr_t)f[0].first&3)&&field580(f+1,1,2,2,8)&&!((uintptr_t)f[1].first&3)&&field580(f+2,2,6,1,12)&&!((uintptr_t)f[2].first&3)&&field580(f+3,3,6,1,12)&&f[3].first==f[2].first+4&&field580(f+4,4,6,1,12)&&f[4].first==f[2].first+8&&field580(f+5,5,6,1,4)&&!((uintptr_t)f[5].first&3)&&field580(f+6,6,1,2,4)&&!((uintptr_t)f[6].first&1)){in->decode=draw582_2;return 2;}
    if(in->mask==127u&&in->count==7&&field580(f+0,0,1,3,6)&&!((uintptr_t)f[0].first&1)&&field580(f+1,1,1,2,4)&&!((uintptr_t)f[1].first&1)&&field580(f+2,2,6,1,12)&&!((uintptr_t)f[2].first&3)&&field580(f+3,3,6,1,12)&&f[3].first==f[2].first+4&&field580(f+4,4,6,1,12)&&f[4].first==f[2].first+8&&field580(f+5,5,6,1,4)&&!((uintptr_t)f[5].first&3)&&field580(f+6,6,4,3,3)){in->decode=draw582_3;return 3;}
    if(in->mask==1027u&&in->count==2&&field580(f+0,0,2,3,12)&&!((uintptr_t)f[0].first&3)&&field580(f+1,1,2,2,8)&&!((uintptr_t)f[1].first&3)){in->decode=draw582_4;return 4;}
    if(in->mask==63u&&in->count==6&&field580(f+0,0,1,3,8)&&!((uintptr_t)f[0].first&1)&&field580(f+1,1,4,1,8)&&f[1].first==f[0].first+6&&field580(f+2,2,1,2,4)&&!((uintptr_t)f[2].first&1)&&field580(f+3,3,6,1,12)&&!((uintptr_t)f[3].first&3)&&field580(f+4,4,6,1,12)&&f[4].first==f[3].first+4&&field580(f+5,5,6,1,12)&&f[5].first==f[3].first+8){in->decode=draw582_5;return 5;}
    if(in->mask==7u&&in->count==3&&field580(f+0,0,1,3,8)&&!((uintptr_t)f[0].first&1)&&field580(f+1,1,4,1,8)&&f[1].first==f[0].first+6&&field580(f+2,2,1,2,4)&&!((uintptr_t)f[2].first&1)){in->decode=draw582_6;return 6;}
    if(in->mask==127u&&in->count==7&&field580(f+0,0,2,3,12)&&!((uintptr_t)f[0].first&3)&&field580(f+1,1,2,2,8)&&!((uintptr_t)f[1].first&3)&&field580(f+2,2,6,1,12)&&!((uintptr_t)f[2].first&3)&&field580(f+3,3,6,1,12)&&f[3].first==f[2].first+4&&field580(f+4,4,6,1,12)&&f[4].first==f[2].first+8&&field580(f+5,5,6,1,4)&&!((uintptr_t)f[5].first&3)&&field580(f+6,6,4,3,3)){in->decode=draw582_7;return 7;}
    if(in->mask==3u&&in->count==2&&field580(f+0,0,1,3,6)&&!((uintptr_t)f[0].first&1)&&field580(f+1,1,1,2,4)&&!((uintptr_t)f[1].first&1)){in->decode=draw582_8;return 8;}
    if(in->mask==127u&&in->count==7&&field580(f+0,0,1,3,6)&&!((uintptr_t)f[0].first&1)&&field580(f+1,1,1,2,4)&&!((uintptr_t)f[1].first&1)&&field580(f+2,2,6,1,12)&&!((uintptr_t)f[2].first&3)&&field580(f+3,3,6,1,12)&&f[3].first==f[2].first+4&&field580(f+4,4,6,1,12)&&f[4].first==f[2].first+8&&field580(f+5,5,6,1,4)&&!((uintptr_t)f[5].first&3)&&field580(f+6,6,1,2,4)&&!((uintptr_t)f[6].first&1)){in->decode=draw582_9;return 9;}
    if(in->mask==1031u&&in->count==3&&field580(f+0,0,1,3,8)&&!((uintptr_t)f[0].first&1)&&field580(f+1,1,4,1,8)&&f[1].first==f[0].first+6&&field580(f+2,2,1,2,4)&&!((uintptr_t)f[2].first&1)){in->decode=draw582_10;return 10;}
    if(in->mask==1u&&in->count==1&&field580(f+0,0,2,3,12)&&!((uintptr_t)f[0].first&3)){in->decode=draw582_11;return 11;}
    if(in->mask==3u&&in->count==2&&field580(f+0,0,2,3,12)&&!((uintptr_t)f[0].first&3)&&field580(f+1,1,2,2,8)&&!((uintptr_t)f[1].first&3)){in->decode=draw582_12;return 12;}
    if(in->mask==31u&&in->count==5&&field580(f+0,0,2,3,12)&&!((uintptr_t)f[0].first&3)&&field580(f+1,1,2,2,8)&&!((uintptr_t)f[1].first&3)&&field580(f+2,2,6,1,12)&&!((uintptr_t)f[2].first&3)&&field580(f+3,3,6,1,12)&&f[3].first==f[2].first+4&&field580(f+4,4,6,1,12)&&f[4].first==f[2].first+8){in->decode=draw582_13;return 13;}
    if(in->mask==63503u&&in->count==4&&field580(f+0,0,1,3,8)&&!((uintptr_t)f[0].first&1)&&field580(f+1,1,4,1,8)&&f[1].first==f[0].first+6&&field580(f+2,2,1,2,4)&&!((uintptr_t)f[2].first&1)&&field580(f+3,3,6,1,4)&&!((uintptr_t)f[3].first&3)){in->decode=draw582_14;return 14;}
    if(in->mask==3079u&&in->count==3&&field580(f+0,0,1,3,6)&&!((uintptr_t)f[0].first&1)&&field580(f+1,1,1,2,4)&&!((uintptr_t)f[1].first&1)&&field580(f+2,2,6,1,4)&&!((uintptr_t)f[2].first&3)){in->decode=draw582_15;return 15;}
    if(in->mask==63495u&&in->count==3&&field580(f+0,0,1,3,6)&&!((uintptr_t)f[0].first&1)&&field580(f+1,1,1,2,4)&&!((uintptr_t)f[1].first&1)&&field580(f+2,2,6,1,4)&&!((uintptr_t)f[2].first&3)){in->decode=draw582_16;return 16;}
    return 0;
}

#include "h2-packed7.inc"
#include "h2-unit-gather.inc"
#include "pair.inc"
#include "h2-spans.inc"
struct H2Pieces {
    const UINT *order;
    unsigned count;
    uint16_t end[48];
};
static const struct H2Pieces *packed_pieces;
static unsigned copied_runs,copied_vertices;
static int general664(struct H2Packed *restrict dest,unsigned n,unsigned mask,UINT const *restrict src){
    const unsigned padded=(n+3)&~3u;
    const unsigned start=(n-1)&~(PORT_PROGRAM_BLOCK-1);
    dest->decode=decode_packed;
    dest->count=0;
    dest->mask=mask;
    struct Piece { const struct port_stream_read *r; unsigned width; } parts[16];
    unsigned live=0;
    unsigned at=0;
    for(unsigned j=0;j<port_stream_read_count;j++){
        const struct port_stream_read *r=port_stream_reads+j;
        unsigned a=r->type,c=r->count;
        if(c<1||c>4||a>6||a==3||r->reg>=16)return 0;
        if(!(mask&(1u<<r->reg)))continue;
        mask&=~(1u<<r->reg);
        unsigned width=a==0||a==6?4:a==2?4*c:a==4?c:2*c;
        parts[live++]=(struct Piece){r,width};
    }
    static unsigned calls,records,copied,whole,combined;
    static unsigned widths[65], contiguous[65];
    records+=live;
    if(!(++calls%65536)){
        fprintf(stderr,"H2FIELDS calls %u records %u copies %u combined %u linear %u\n",calls,records,copied,combined,whole);
        if(!(calls%262144)){
            fprintf(stderr,"H2RUNS %u calls %u vertices\n",copied_runs,copied_vertices);
            fprintf(stderr,"H2WIDTH vertices unit-stride/total");
            for(unsigned i=1;i<=64;++i)if(widths[i]>10000)
                fprintf(stderr," %u=%u/%u",i,contiguous[i],widths[i]);
            fprintf(stderr,"\n");
        }
    }
    int linear=-1;
    struct H2PairCopy pending={0};
    if(!(calls%65536))
        fprintf(stderr,"H2DOUBLE %u paired batches, %u indices, %u singles\n",pair_batches,pair_values,single_batches);
    for(unsigned j=0;j<live;){
        const struct port_stream_read *r=parts[j].r;
        unsigned end_piece=j+1,width=parts[j].width;
        // Never bridge padding or read an unused component. Some shaders
        // declare two or three adjacent fields from one interleaved stream.
        while(end_piece<live && parts[end_piece].r->stride==r->stride &&
              (uintptr_t)parts[end_piece].r->first==(uintptr_t)r->first+width &&
              width+parts[end_piece].width<=64 && width+parts[end_piece].width<=r->stride)
            width+=parts[end_piece++].width;
        unsigned expand=0;
        if(width==7 && r->stride!=7 && __BYTE_ORDER__==__ORDER_LITTLE_ENDIAN__){
            // Treat the remaining pieces separately for this upper
            // bound. Never displace a later field or create a fallback.
            unsigned ceiling=at+8*padded;
            for(unsigned t=end_piece;t<live;t++)ceiling+=15+parts[t].width*padded;
            if(ceiling<=65536u)expand=1;
        }
        unsigned end=at+(width+expand)*padded;
        if(end>65536u)return 0;
        BYTE *to=dest->data+at;
        ++copied;combined+=end_piece>j+1;
        for(unsigned off=0;j<end_piece;++j){
            const struct port_stream_read *field=parts[j].r;
            dest->fields[dest->count++]=(struct H2PackedRead){to+off,width+expand,field->reg,field->type,field->count};
            off+=parts[j].width;
        }
        if(expand){
            if(r->stride==8)h2_gather7(to,r->first,n,start,padded,src,8);
            else h2_gather7(to,r->first,n,start,padded,src,r->stride);
            at=(end+15)&~15u;
            continue;
        }
        if(packed_pieces && packed_pieces->order==src && packed_pieces->count && width==r->stride){
            const struct H2Pieces *segments=packed_pieces;
            unsigned k=0;
            for(unsigned piece=0;piece<segments->count;++piece){
                unsigned end=segments->end[piece];
                h2_span_bytes(to+k*width,r->first+(size_t)src[k]*width,(end-k)*width);
                k=end;
            }
            static unsigned packets,spans,values,more;
            spans+=segments->count;values+=n;
            if(segments->count>12 || 8*segments->count>n)more+=n;
            if(++packets%262144==0)
                fprintf(stderr,"H2RUNPACK streams %u spans %u elements %u extra %u\n",packets,spans,values,more);
            copied_vertices+=n;
            ++copied_runs;
            h2_pad_last(to,n,padded,start,width);
            at=(end+15)&~15u;
            continue;
        }
        if(linear<0 && width==r->stride){
            unsigned seq=1;
            if(n>3 && src[n-1]>=src[0] && src[n-1]-src[0]==n-1)
                while(seq<n && src[seq]-src[0]==seq)seq++;
            linear=seq==n && n>3;
        }
        if(linear==1 && width==r->stride){
            h2_span_bytes(to,r->first+(size_t)src[0]*width,n*width);
            ++whole;
        }else{
            BYTE const *const first=r->first;
            const size_t step=r->stride;
            widths[width]+=n;
            if(step==width)contiguous[width]+=n;
            if(step==width && (width==4||width==8||width==10||width==12)){
                struct H2PairCopy here={to,first,width};
                if(!pending.width)pending=here;
                else{h2_both_copy(pending,here,src,n,start,padded);pending.width=0;}
                at=(end+15)&~15u;
                continue;
            }
#define GATHER(N) case N: for(unsigned k=0;k<n;++k){memcpy(to+k*N,first+(size_t)src[k]*step,N);}break
            // Four independent indexed loads. Keep the base and stride
            // available even across potentially aliasing byte stores.
#define GATHER4(N) case N: { \
                unsigned k=0; \
                for(;k+4<=n;k+=4){ \
                    if(k+10<n){ \
                        __builtin_prefetch(first+(size_t)src[k+8]*step,0,1); \
                        __builtin_prefetch(first+(size_t)src[k+10]*step,0,1); \
                    } \
                    const BYTE *a=first+(size_t)src[k]*step,*b=first+(size_t)src[k+1]*step; \
                    const BYTE *c=first+(size_t)src[k+2]*step,*d=first+(size_t)src[k+3]*step; \
                    BYTE *target=to+k*N; \
                    memcpy(target,a,N);memcpy(target+N,b,N); \
                    memcpy(target+2*N,c,N);memcpy(target+3*N,d,N); \
                } \
                for(;k<n;k++)memcpy(to+k*N,first+(size_t)src[k]*step,N); \
                break;}
            switch(width){
                GATHER(1);GATHER(2);GATHER(3);GATHER4(4);GATHER(5);GATHER(6);GATHER4(7);GATHER4(8);
                GATHER(10);GATHER4(12);GATHER(14);GATHER(16);GATHER(20);GATHER(24);GATHER(28);
                GATHER(32);GATHER(36);GATHER(40);GATHER(44);GATHER(48);GATHER(56);GATHER(64);
                default:
                    for(unsigned k=0;k<n;++k)memcpy(to+k*width,r->first+(size_t)src[k]*r->stride,width);
            }
#undef GATHER
#undef GATHER4
        }
        h2_pad_last(to,n,padded,start,width);
        at=(end+15)&~15u;
    }
    if(pending.width)h2_one_copy(&pending,src,n,start,padded);
    if(mask)memcpy(dest->registers,port_graphics.vertex_registers,sizeof(dest->registers));
    static unsigned select582,items582,total582,count582;
    unsigned k=choose582(dest);
    total582+=n;
    if(k){++select582;items582+=n;}
    if(!(++count582&262143))fprintf(stderr,"H2L582 %u %u %u %u\n",count582,total582,select582,items582);
    dest->used1447=at;
    return 1;
}



static unsigned jobs664,linear664,taken664,vertices664,checks664;
static void late1202_1(struct H2Packed const *in,unsigned base0,int lanes,float *output){
    // Only this job's sole decoder may mutate its owned storage. No game
    // or queue thread reads the descriptor after publication.
    struct H2Packed *dest=(struct H2Packed *)in;
    unsigned n=dest->count,padded=(n+3)&~3u,start=(n-1)&~(PORT_PROGRAM_BLOCK-1);
    if(base0||!n||n>1536)abort();
    dest->decode=draw582_1;dest->count=5;
            unsigned at=0;
            dest->fields[0]=(struct H2PackedRead){dest->data+at+0,6,0,1,3};
            h2_pad_last(dest->data+at,n,padded,start,6);
            at=(at+padded*6+15)&~15u;
            dest->fields[1]=(struct H2PackedRead){dest->data+at+0,4,1,1,2};
            h2_pad_last(dest->data+at,n,padded,start,4);
            at=(at+padded*4+15)&~15u;
            dest->fields[2]=(struct H2PackedRead){dest->data+at+0,12,2,6,1};
            dest->fields[3]=(struct H2PackedRead){dest->data+at+4,12,3,6,1};
            dest->fields[4]=(struct H2PackedRead){dest->data+at+8,12,4,6,1};
            h2_pad_last(dest->data+at,n,padded,start,12);
            at=(at+padded*12+15)&~15u;
    if(lanes)draw582_1(in,base0,lanes,output);
}
static void late1202_2(struct H2Packed const *in,unsigned base0,int lanes,float *output){
    // Only this job's sole decoder may mutate its owned storage. No game
    // or queue thread reads the descriptor after publication.
    struct H2Packed *dest=(struct H2Packed *)in;
    unsigned n=dest->count,padded=(n+3)&~3u,start=(n-1)&~(PORT_PROGRAM_BLOCK-1);
    if(base0||!n||n>1536)abort();
    dest->decode=draw582_2;dest->count=7;
            unsigned at=0;
            dest->fields[0]=(struct H2PackedRead){dest->data+at+0,12,0,2,3};
            h2_pad_last(dest->data+at,n,padded,start,12);
            at=(at+padded*12+15)&~15u;
            dest->fields[1]=(struct H2PackedRead){dest->data+at+0,8,1,2,2};
            h2_pad_last(dest->data+at,n,padded,start,8);
            at=(at+padded*8+15)&~15u;
            dest->fields[2]=(struct H2PackedRead){dest->data+at+0,12,2,6,1};
            dest->fields[3]=(struct H2PackedRead){dest->data+at+4,12,3,6,1};
            dest->fields[4]=(struct H2PackedRead){dest->data+at+8,12,4,6,1};
            h2_pad_last(dest->data+at,n,padded,start,12);
            at=(at+padded*12+15)&~15u;
            dest->fields[5]=(struct H2PackedRead){dest->data+at+0,4,5,6,1};
            h2_pad_last(dest->data+at,n,padded,start,4);
            at=(at+padded*4+15)&~15u;
            dest->fields[6]=(struct H2PackedRead){dest->data+at+0,4,6,1,2};
            h2_pad_last(dest->data+at,n,padded,start,4);
            at=(at+padded*4+15)&~15u;
    if(lanes)draw582_2(in,base0,lanes,output);
}
static void late1202_3(struct H2Packed const *in,unsigned base0,int lanes,float *output){
    // Only this job's sole decoder may mutate its owned storage. No game
    // or queue thread reads the descriptor after publication.
    struct H2Packed *dest=(struct H2Packed *)in;
    unsigned n=dest->count,padded=(n+3)&~3u,start=(n-1)&~(PORT_PROGRAM_BLOCK-1);
    if(base0||!n||n>1536)abort();
    dest->decode=draw582_3;dest->count=7;
            unsigned at=0;
            dest->fields[0]=(struct H2PackedRead){dest->data+at+0,6,0,1,3};
            h2_pad_last(dest->data+at,n,padded,start,6);
            at=(at+padded*6+15)&~15u;
            dest->fields[1]=(struct H2PackedRead){dest->data+at+0,4,1,1,2};
            h2_pad_last(dest->data+at,n,padded,start,4);
            at=(at+padded*4+15)&~15u;
            dest->fields[2]=(struct H2PackedRead){dest->data+at+0,12,2,6,1};
            dest->fields[3]=(struct H2PackedRead){dest->data+at+4,12,3,6,1};
            dest->fields[4]=(struct H2PackedRead){dest->data+at+8,12,4,6,1};
            h2_pad_last(dest->data+at,n,padded,start,12);
            at=(at+padded*12+15)&~15u;
            dest->fields[5]=(struct H2PackedRead){dest->data+at+0,4,5,6,1};
            h2_pad_last(dest->data+at,n,padded,start,4);
            at=(at+padded*4+15)&~15u;
            dest->fields[6]=(struct H2PackedRead){dest->data+at+0,3,6,4,3};
            h2_pad_last(dest->data+at,n,padded,start,3);
            at=(at+padded*3+15)&~15u;
    if(lanes)draw582_3(in,base0,lanes,output);
}
static void late1202_4(struct H2Packed const *in,unsigned base0,int lanes,float *output){
    // Only this job's sole decoder may mutate its owned storage. No game
    // or queue thread reads the descriptor after publication.
    struct H2Packed *dest=(struct H2Packed *)in;
    unsigned n=dest->count,padded=(n+3)&~3u,start=(n-1)&~(PORT_PROGRAM_BLOCK-1);
    if(base0||!n||n>1536)abort();
    dest->decode=draw582_4;dest->count=2;
            unsigned at=0;
            dest->fields[0]=(struct H2PackedRead){dest->data+at+0,12,0,2,3};
            h2_pad_last(dest->data+at,n,padded,start,12);
            at=(at+padded*12+15)&~15u;
            dest->fields[1]=(struct H2PackedRead){dest->data+at+0,8,1,2,2};
            h2_pad_last(dest->data+at,n,padded,start,8);
            at=(at+padded*8+15)&~15u;
    if(lanes)draw582_4(in,base0,lanes,output);
}
static void late1202_5(struct H2Packed const *in,unsigned base0,int lanes,float *output){
    // Only this job's sole decoder may mutate its owned storage. No game
    // or queue thread reads the descriptor after publication.
    struct H2Packed *dest=(struct H2Packed *)in;
    unsigned n=dest->count,padded=(n+3)&~3u,start=(n-1)&~(PORT_PROGRAM_BLOCK-1);
    if(base0||!n||n>1536)abort();
    dest->decode=draw582_5;dest->count=6;
            unsigned at=0;
            dest->fields[0]=(struct H2PackedRead){dest->data+at+0,8,0,1,3};
            dest->fields[1]=(struct H2PackedRead){dest->data+at+6,8,1,4,1};
            at=(at+padded*8+15)&~15u;
            dest->fields[2]=(struct H2PackedRead){dest->data+at+0,4,2,1,2};
            h2_pad_last(dest->data+at,n,padded,start,4);
            at=(at+padded*4+15)&~15u;
            dest->fields[3]=(struct H2PackedRead){dest->data+at+0,12,3,6,1};
            dest->fields[4]=(struct H2PackedRead){dest->data+at+4,12,4,6,1};
            dest->fields[5]=(struct H2PackedRead){dest->data+at+8,12,5,6,1};
            h2_pad_last(dest->data+at,n,padded,start,12);
            at=(at+padded*12+15)&~15u;
    if(lanes)draw582_5(in,base0,lanes,output);
}
static void late1202_6(struct H2Packed const *in,unsigned base0,int lanes,float *output){
    // Only this job's sole decoder may mutate its owned storage. No game
    // or queue thread reads the descriptor after publication.
    struct H2Packed *dest=(struct H2Packed *)in;
    unsigned n=dest->count,padded=(n+3)&~3u,start=(n-1)&~(PORT_PROGRAM_BLOCK-1);
    if(base0||!n||n>1536)abort();
    dest->decode=draw582_6;dest->count=3;
            unsigned at=0;
            dest->fields[0]=(struct H2PackedRead){dest->data+at+0,8,0,1,3};
            dest->fields[1]=(struct H2PackedRead){dest->data+at+6,8,1,4,1};
            at=(at+padded*8+15)&~15u;
            dest->fields[2]=(struct H2PackedRead){dest->data+at+0,4,2,1,2};
            h2_pad_last(dest->data+at,n,padded,start,4);
            at=(at+padded*4+15)&~15u;
    if(lanes)draw582_6(in,base0,lanes,output);
}
static void late1202_7(struct H2Packed const *in,unsigned base0,int lanes,float *output){
    // Only this job's sole decoder may mutate its owned storage. No game
    // or queue thread reads the descriptor after publication.
    struct H2Packed *dest=(struct H2Packed *)in;
    unsigned n=dest->count,padded=(n+3)&~3u,start=(n-1)&~(PORT_PROGRAM_BLOCK-1);
    if(base0||!n||n>1536)abort();
    dest->decode=draw582_7;dest->count=7;
            unsigned at=0;
            dest->fields[0]=(struct H2PackedRead){dest->data+at+0,12,0,2,3};
            h2_pad_last(dest->data+at,n,padded,start,12);
            at=(at+padded*12+15)&~15u;
            dest->fields[1]=(struct H2PackedRead){dest->data+at+0,8,1,2,2};
            h2_pad_last(dest->data+at,n,padded,start,8);
            at=(at+padded*8+15)&~15u;
            dest->fields[2]=(struct H2PackedRead){dest->data+at+0,12,2,6,1};
            dest->fields[3]=(struct H2PackedRead){dest->data+at+4,12,3,6,1};
            dest->fields[4]=(struct H2PackedRead){dest->data+at+8,12,4,6,1};
            h2_pad_last(dest->data+at,n,padded,start,12);
            at=(at+padded*12+15)&~15u;
            dest->fields[5]=(struct H2PackedRead){dest->data+at+0,4,5,6,1};
            h2_pad_last(dest->data+at,n,padded,start,4);
            at=(at+padded*4+15)&~15u;
            dest->fields[6]=(struct H2PackedRead){dest->data+at+0,3,6,4,3};
            h2_pad_last(dest->data+at,n,padded,start,3);
            at=(at+padded*3+15)&~15u;
    if(lanes)draw582_7(in,base0,lanes,output);
}
static void late1202_8(struct H2Packed const *in,unsigned base0,int lanes,float *output){
    // Only this job's sole decoder may mutate its owned storage. No game
    // or queue thread reads the descriptor after publication.
    struct H2Packed *dest=(struct H2Packed *)in;
    unsigned n=dest->count,padded=(n+3)&~3u,start=(n-1)&~(PORT_PROGRAM_BLOCK-1);
    if(base0||!n||n>1536)abort();
    dest->decode=draw582_8;dest->count=2;
            unsigned at=0;
            dest->fields[0]=(struct H2PackedRead){dest->data+at+0,6,0,1,3};
            h2_pad_last(dest->data+at,n,padded,start,6);
            at=(at+padded*6+15)&~15u;
            dest->fields[1]=(struct H2PackedRead){dest->data+at+0,4,1,1,2};
            h2_pad_last(dest->data+at,n,padded,start,4);
            at=(at+padded*4+15)&~15u;
    if(lanes)draw582_8(in,base0,lanes,output);
}
static void late1202_9(struct H2Packed const *in,unsigned base0,int lanes,float *output){
    // Only this job's sole decoder may mutate its owned storage. No game
    // or queue thread reads the descriptor after publication.
    struct H2Packed *dest=(struct H2Packed *)in;
    unsigned n=dest->count,padded=(n+3)&~3u,start=(n-1)&~(PORT_PROGRAM_BLOCK-1);
    if(base0||!n||n>1536)abort();
    dest->decode=draw582_9;dest->count=7;
            unsigned at=0;
            dest->fields[0]=(struct H2PackedRead){dest->data+at+0,6,0,1,3};
            h2_pad_last(dest->data+at,n,padded,start,6);
            at=(at+padded*6+15)&~15u;
            dest->fields[1]=(struct H2PackedRead){dest->data+at+0,4,1,1,2};
            h2_pad_last(dest->data+at,n,padded,start,4);
            at=(at+padded*4+15)&~15u;
            dest->fields[2]=(struct H2PackedRead){dest->data+at+0,12,2,6,1};
            dest->fields[3]=(struct H2PackedRead){dest->data+at+4,12,3,6,1};
            dest->fields[4]=(struct H2PackedRead){dest->data+at+8,12,4,6,1};
            h2_pad_last(dest->data+at,n,padded,start,12);
            at=(at+padded*12+15)&~15u;
            dest->fields[5]=(struct H2PackedRead){dest->data+at+0,4,5,6,1};
            h2_pad_last(dest->data+at,n,padded,start,4);
            at=(at+padded*4+15)&~15u;
            dest->fields[6]=(struct H2PackedRead){dest->data+at+0,4,6,1,2};
            h2_pad_last(dest->data+at,n,padded,start,4);
            at=(at+padded*4+15)&~15u;
    if(lanes)draw582_9(in,base0,lanes,output);
}
static void late1202_10(struct H2Packed const *in,unsigned base0,int lanes,float *output){
    // Only this job's sole decoder may mutate its owned storage. No game
    // or queue thread reads the descriptor after publication.
    struct H2Packed *dest=(struct H2Packed *)in;
    unsigned n=dest->count,padded=(n+3)&~3u,start=(n-1)&~(PORT_PROGRAM_BLOCK-1);
    if(base0||!n||n>1536)abort();
    dest->decode=draw582_10;dest->count=3;
            unsigned at=0;
            dest->fields[0]=(struct H2PackedRead){dest->data+at+0,8,0,1,3};
            dest->fields[1]=(struct H2PackedRead){dest->data+at+6,8,1,4,1};
            at=(at+padded*8+15)&~15u;
            dest->fields[2]=(struct H2PackedRead){dest->data+at+0,4,2,1,2};
            h2_pad_last(dest->data+at,n,padded,start,4);
            at=(at+padded*4+15)&~15u;
    if(lanes)draw582_10(in,base0,lanes,output);
}
static void late1202_11(struct H2Packed const *in,unsigned base0,int lanes,float *output){
    // Only this job's sole decoder may mutate its owned storage. No game
    // or queue thread reads the descriptor after publication.
    struct H2Packed *dest=(struct H2Packed *)in;
    unsigned n=dest->count,padded=(n+3)&~3u,start=(n-1)&~(PORT_PROGRAM_BLOCK-1);
    if(base0||!n||n>1536)abort();
    dest->decode=draw582_11;dest->count=1;
            unsigned at=0;
            dest->fields[0]=(struct H2PackedRead){dest->data+at+0,12,0,2,3};
            h2_pad_last(dest->data+at,n,padded,start,12);
            at=(at+padded*12+15)&~15u;
    if(lanes)draw582_11(in,base0,lanes,output);
}
static void late1202_12(struct H2Packed const *in,unsigned base0,int lanes,float *output){
    // Only this job's sole decoder may mutate its owned storage. No game
    // or queue thread reads the descriptor after publication.
    struct H2Packed *dest=(struct H2Packed *)in;
    unsigned n=dest->count,padded=(n+3)&~3u,start=(n-1)&~(PORT_PROGRAM_BLOCK-1);
    if(base0||!n||n>1536)abort();
    dest->decode=draw582_12;dest->count=2;
            unsigned at=0;
            dest->fields[0]=(struct H2PackedRead){dest->data+at+0,12,0,2,3};
            h2_pad_last(dest->data+at,n,padded,start,12);
            at=(at+padded*12+15)&~15u;
            dest->fields[1]=(struct H2PackedRead){dest->data+at+0,8,1,2,2};
            h2_pad_last(dest->data+at,n,padded,start,8);
            at=(at+padded*8+15)&~15u;
    if(lanes)draw582_12(in,base0,lanes,output);
}
static void late1202_13(struct H2Packed const *in,unsigned base0,int lanes,float *output){
    // Only this job's sole decoder may mutate its owned storage. No game
    // or queue thread reads the descriptor after publication.
    struct H2Packed *dest=(struct H2Packed *)in;
    unsigned n=dest->count,padded=(n+3)&~3u,start=(n-1)&~(PORT_PROGRAM_BLOCK-1);
    if(base0||!n||n>1536)abort();
    dest->decode=draw582_13;dest->count=5;
            unsigned at=0;
            dest->fields[0]=(struct H2PackedRead){dest->data+at+0,12,0,2,3};
            h2_pad_last(dest->data+at,n,padded,start,12);
            at=(at+padded*12+15)&~15u;
            dest->fields[1]=(struct H2PackedRead){dest->data+at+0,8,1,2,2};
            h2_pad_last(dest->data+at,n,padded,start,8);
            at=(at+padded*8+15)&~15u;
            dest->fields[2]=(struct H2PackedRead){dest->data+at+0,12,2,6,1};
            dest->fields[3]=(struct H2PackedRead){dest->data+at+4,12,3,6,1};
            dest->fields[4]=(struct H2PackedRead){dest->data+at+8,12,4,6,1};
            h2_pad_last(dest->data+at,n,padded,start,12);
            at=(at+padded*12+15)&~15u;
    if(lanes)draw582_13(in,base0,lanes,output);
}
static void late1202_14(struct H2Packed const *in,unsigned base0,int lanes,float *output){
    // Only this job's sole decoder may mutate its owned storage. No game
    // or queue thread reads the descriptor after publication.
    struct H2Packed *dest=(struct H2Packed *)in;
    unsigned n=dest->count,padded=(n+3)&~3u,start=(n-1)&~(PORT_PROGRAM_BLOCK-1);
    if(base0||!n||n>1536)abort();
    dest->decode=draw582_14;dest->count=4;
            unsigned at=0;
            dest->fields[0]=(struct H2PackedRead){dest->data+at+0,8,0,1,3};
            dest->fields[1]=(struct H2PackedRead){dest->data+at+6,8,1,4,1};
            at=(at+padded*8+15)&~15u;
            dest->fields[2]=(struct H2PackedRead){dest->data+at+0,4,2,1,2};
            h2_pad_last(dest->data+at,n,padded,start,4);
            at=(at+padded*4+15)&~15u;
            dest->fields[3]=(struct H2PackedRead){dest->data+at+0,4,3,6,1};
            h2_pad_last(dest->data+at,n,padded,start,4);
            at=(at+padded*4+15)&~15u;
    if(lanes)draw582_14(in,base0,lanes,output);
}
static void late1202_15(struct H2Packed const *in,unsigned base0,int lanes,float *output){
    // Only this job's sole decoder may mutate its owned storage. No game
    // or queue thread reads the descriptor after publication.
    struct H2Packed *dest=(struct H2Packed *)in;
    unsigned n=dest->count,padded=(n+3)&~3u,start=(n-1)&~(PORT_PROGRAM_BLOCK-1);
    if(base0||!n||n>1536)abort();
    dest->decode=draw582_15;dest->count=3;
            unsigned at=0;
            dest->fields[0]=(struct H2PackedRead){dest->data+at+0,6,0,1,3};
            h2_pad_last(dest->data+at,n,padded,start,6);
            at=(at+padded*6+15)&~15u;
            dest->fields[1]=(struct H2PackedRead){dest->data+at+0,4,1,1,2};
            h2_pad_last(dest->data+at,n,padded,start,4);
            at=(at+padded*4+15)&~15u;
            dest->fields[2]=(struct H2PackedRead){dest->data+at+0,4,2,6,1};
            h2_pad_last(dest->data+at,n,padded,start,4);
            at=(at+padded*4+15)&~15u;
    if(lanes)draw582_15(in,base0,lanes,output);
}
static void late1202_16(struct H2Packed const *in,unsigned base0,int lanes,float *output){
    // Only this job's sole decoder may mutate its owned storage. No game
    // or queue thread reads the descriptor after publication.
    struct H2Packed *dest=(struct H2Packed *)in;
    unsigned n=dest->count,padded=(n+3)&~3u,start=(n-1)&~(PORT_PROGRAM_BLOCK-1);
    if(base0||!n||n>1536)abort();
    dest->decode=draw582_16;dest->count=3;
            unsigned at=0;
            dest->fields[0]=(struct H2PackedRead){dest->data+at+0,6,0,1,3};
            h2_pad_last(dest->data+at,n,padded,start,6);
            at=(at+padded*6+15)&~15u;
            dest->fields[1]=(struct H2PackedRead){dest->data+at+0,4,1,1,2};
            h2_pad_last(dest->data+at,n,padded,start,4);
            at=(at+padded*4+15)&~15u;
            dest->fields[2]=(struct H2PackedRead){dest->data+at+0,4,2,6,1};
            h2_pad_last(dest->data+at,n,padded,start,4);
            at=(at+padded*4+15)&~15u;
    if(lanes)draw582_16(in,base0,lanes,output);
}
static inline unsigned mode1484(const UINT *src,unsigned n){
    const __typeof__(*packed_pieces) *p=packed_pieces;
    if(!p||p->order!=src||!p->count)return 2;
    if(p->count>48||p->end[p->count-1]!=n)abort();
    return p->count>1;
}
// Copy only the addressed bytes. Ownership stays with this job until
// the single vertex worker has finished reconstructing its fields.
static __attribute__((noinline)) void copy1484(BYTE *restrict dst,const BYTE *restrict from,const UINT *restrict src,unsigned n,unsigned width,unsigned mode){
    if(mode==0){
        h2_span_bytes(dst,from+(size_t)src[0]*width,(size_t)n*width);
        return;
    }
    if(mode==1){
        const __typeof__(*packed_pieces) *p=packed_pieces;
        unsigned start=0;
        for(unsigned j=0;j<p->count;j++){
            unsigned stop=p->end[j];
            if(stop<=start||stop>n)abort();
            h2_span_bytes(dst+start*width,from+(size_t)src[start]*width,(stop-start)*width);
            start=stop;
        }
        return;
    }
#define FIELD1484(X) case X: for(unsigned j=0;j<n;++j)memcpy(dst+(size_t)j*X,from+(size_t)src[j]*X,X);break
    switch(width){
        FIELD1484(1); FIELD1484(2); FIELD1484(3); FIELD1484(4); FIELD1484(6);
        FIELD1484(8); FIELD1484(10); FIELD1484(12); FIELD1484(16);
        default:abort();
    }
#undef FIELD1484
}
static unsigned groups1492[3];
static int pack1202(struct H2Packed *restrict dest,unsigned n,unsigned mask,UINT const *restrict src){
    const unsigned padded=(n+3)&~3u,start=(n-1)&~(PORT_PROGRAM_BLOCK-1);
    const struct port_stream_read *r=port_stream_reads;
    const unsigned num=port_stream_read_count;
    const unsigned mode=mode1484(src,n);
    linear664+=mode==0;
    switch(mask){
    case 31:
        if(num>=5 &&
           r[0].reg==0 && r[0].type==1 && r[0].count==3 && r[0].stride==6 &&
           r[1].reg==1 && r[1].type==1 && r[1].count==2 && r[1].stride==4 &&
           r[2].reg==2 && r[2].type==6 && r[2].count==1 && r[2].stride==12 &&
           r[3].reg==3 && r[3].type==6 && r[3].count==1 && r[3].stride==12 &&
           (uintptr_t)r[3].first==(uintptr_t)r[2].first+4 &&
           r[4].reg==4 && r[4].type==6 && r[4].count==1 && r[4].stride==12 &&
           (uintptr_t)r[4].first==(uintptr_t)r[2].first+8){
            for(unsigned k=5;k<num;k++)
                if(r[k].reg>=16||r[k].type==3||r[k].type>6||!r[k].count||r[k].count>4||(mask&~31u&(1u<<r[k].reg)))return 0;
            if(padded*22u+30u>65536u)return 0;
            dest->decode=late1202_1;dest->count=n;dest->mask=mask;
            unsigned at=0;
const BYTE *s0=r[0].first; BYTE *d0=dest->data+at; at=(at+padded*6+15)&~15u;
const BYTE *s1=r[1].first; BYTE *d1=dest->data+at; at=(at+padded*4+15)&~15u;
const BYTE *s2=r[2].first; BYTE *d2=dest->data+at; at=(at+padded*12+15)&~15u;
        ++groups1492[mode];
        if(mode==2){
            for(unsigned j=0;j<n;j++){
                size_t first=src[j];
                if(!(j&3u)&&j+6<n){
                    size_t next=src[j+6];
                    __builtin_prefetch(s0+next*6,0,1);
__builtin_prefetch(s1+next*4,0,1);
__builtin_prefetch(s2+next*12,0,1);
                }
                memcpy(d0+j*6,s0+first*6,6);
memcpy(d1+j*4,s1+first*4,4);
memcpy(d2+j*12,s2+first*12,12);
            }
        }else{
            unsigned j=0;
            unsigned parts=mode?packed_pieces->count:1;
            for(unsigned k=0;k<parts;++k){
                const unsigned stop=mode?packed_pieces->end[k]:n;
                if(stop<=j||stop>n)abort();
                const size_t first=src[j];
                __builtin_prefetch(s0+first*6,0,1);
__builtin_prefetch(s1+first*4,0,1);
__builtin_prefetch(s2+first*12,0,1);
h2_span_bytes(d0+j*6,s0+first*6,(size_t)(stop-j)*6);
h2_span_bytes(d1+j*4,s1+first*4,(size_t)(stop-j)*4);
h2_span_bytes(d2+j*12,s2+first*12,(size_t)(stop-j)*12);
                j=stop;
            }
        }
            dest->used1447=at;return 1;
        }
        if(num>=5 &&
           r[0].reg==0 && r[0].type==2 && r[0].count==3 && r[0].stride==12 &&
           r[1].reg==1 && r[1].type==2 && r[1].count==2 && r[1].stride==8 &&
           r[2].reg==2 && r[2].type==6 && r[2].count==1 && r[2].stride==12 &&
           r[3].reg==3 && r[3].type==6 && r[3].count==1 && r[3].stride==12 &&
           (uintptr_t)r[3].first==(uintptr_t)r[2].first+4 &&
           r[4].reg==4 && r[4].type==6 && r[4].count==1 && r[4].stride==12 &&
           (uintptr_t)r[4].first==(uintptr_t)r[2].first+8){
            for(unsigned k=5;k<num;k++)
                if(r[k].reg>=16||r[k].type==3||r[k].type>6||!r[k].count||r[k].count>4||(mask&~31u&(1u<<r[k].reg)))return 0;
            if(padded*32u+30u>65536u)return 0;
            dest->decode=late1202_13;dest->count=n;dest->mask=mask;
            unsigned at=0;
const BYTE *s0=r[0].first; BYTE *d0=dest->data+at; at=(at+padded*12+15)&~15u;
const BYTE *s1=r[1].first; BYTE *d1=dest->data+at; at=(at+padded*8+15)&~15u;
const BYTE *s2=r[2].first; BYTE *d2=dest->data+at; at=(at+padded*12+15)&~15u;
        ++groups1492[mode];
        if(mode==2){
            for(unsigned j=0;j<n;j++){
                size_t first=src[j];
                if(!(j&3u)&&j+6<n){
                    size_t next=src[j+6];
                    __builtin_prefetch(s0+next*12,0,1);
__builtin_prefetch(s1+next*8,0,1);
__builtin_prefetch(s2+next*12,0,1);
                }
                memcpy(d0+j*12,s0+first*12,12);
memcpy(d1+j*8,s1+first*8,8);
memcpy(d2+j*12,s2+first*12,12);
            }
        }else{
            unsigned j=0;
            unsigned parts=mode?packed_pieces->count:1;
            for(unsigned k=0;k<parts;++k){
                const unsigned stop=mode?packed_pieces->end[k]:n;
                if(stop<=j||stop>n)abort();
                const size_t first=src[j];
                __builtin_prefetch(s0+first*12,0,1);
__builtin_prefetch(s1+first*8,0,1);
__builtin_prefetch(s2+first*12,0,1);
h2_span_bytes(d0+j*12,s0+first*12,(size_t)(stop-j)*12);
h2_span_bytes(d1+j*8,s1+first*8,(size_t)(stop-j)*8);
h2_span_bytes(d2+j*12,s2+first*12,(size_t)(stop-j)*12);
                j=stop;
            }
        }
            dest->used1447=at;return 1;
        }
        break;
    case 127:
        if(num>=7 &&
           r[0].reg==0 && r[0].type==2 && r[0].count==3 && r[0].stride==12 &&
           r[1].reg==1 && r[1].type==2 && r[1].count==2 && r[1].stride==8 &&
           r[2].reg==2 && r[2].type==6 && r[2].count==1 && r[2].stride==12 &&
           r[3].reg==3 && r[3].type==6 && r[3].count==1 && r[3].stride==12 &&
           (uintptr_t)r[3].first==(uintptr_t)r[2].first+4 &&
           r[4].reg==4 && r[4].type==6 && r[4].count==1 && r[4].stride==12 &&
           (uintptr_t)r[4].first==(uintptr_t)r[2].first+8 &&
           r[5].reg==5 && r[5].type==6 && r[5].count==1 && r[5].stride==4 &&
           r[6].reg==6 && r[6].type==1 && r[6].count==2 && r[6].stride==4){
            for(unsigned k=7;k<num;k++)
                if(r[k].reg>=16||r[k].type==3||r[k].type>6||!r[k].count||r[k].count>4||(mask&~127u&(1u<<r[k].reg)))return 0;
            if(padded*40u+60u>65536u)return 0;
            dest->decode=late1202_2;dest->count=n;dest->mask=mask;
            unsigned at=0;
const BYTE *s0=r[0].first; BYTE *d0=dest->data+at; at=(at+padded*12+15)&~15u;
const BYTE *s1=r[1].first; BYTE *d1=dest->data+at; at=(at+padded*8+15)&~15u;
const BYTE *s2=r[2].first; BYTE *d2=dest->data+at; at=(at+padded*12+15)&~15u;
const BYTE *s5=r[5].first; BYTE *d5=dest->data+at; at=(at+padded*4+15)&~15u;
const BYTE *s6=r[6].first; BYTE *d6=dest->data+at; at=(at+padded*4+15)&~15u;
        ++groups1492[mode];
        if(mode==2){
            for(unsigned j=0;j<n;j++){
                size_t first=src[j];
                if(!(j&3u)&&j+6<n){
                    size_t next=src[j+6];
                    __builtin_prefetch(s0+next*12,0,1);
__builtin_prefetch(s1+next*8,0,1);
__builtin_prefetch(s2+next*12,0,1);
__builtin_prefetch(s5+next*4,0,1);
__builtin_prefetch(s6+next*4,0,1);
                }
                memcpy(d0+j*12,s0+first*12,12);
memcpy(d1+j*8,s1+first*8,8);
memcpy(d2+j*12,s2+first*12,12);
memcpy(d5+j*4,s5+first*4,4);
memcpy(d6+j*4,s6+first*4,4);
            }
        }else{
            unsigned j=0;
            unsigned parts=mode?packed_pieces->count:1;
            for(unsigned k=0;k<parts;++k){
                const unsigned stop=mode?packed_pieces->end[k]:n;
                if(stop<=j||stop>n)abort();
                const size_t first=src[j];
                __builtin_prefetch(s0+first*12,0,1);
__builtin_prefetch(s1+first*8,0,1);
__builtin_prefetch(s2+first*12,0,1);
__builtin_prefetch(s5+first*4,0,1);
__builtin_prefetch(s6+first*4,0,1);
h2_span_bytes(d0+j*12,s0+first*12,(size_t)(stop-j)*12);
h2_span_bytes(d1+j*8,s1+first*8,(size_t)(stop-j)*8);
h2_span_bytes(d2+j*12,s2+first*12,(size_t)(stop-j)*12);
h2_span_bytes(d5+j*4,s5+first*4,(size_t)(stop-j)*4);
h2_span_bytes(d6+j*4,s6+first*4,(size_t)(stop-j)*4);
                j=stop;
            }
        }
            dest->used1447=at;return 1;
        }
        if(num>=7 &&
           r[0].reg==0 && r[0].type==1 && r[0].count==3 && r[0].stride==6 &&
           r[1].reg==1 && r[1].type==1 && r[1].count==2 && r[1].stride==4 &&
           r[2].reg==2 && r[2].type==6 && r[2].count==1 && r[2].stride==12 &&
           r[3].reg==3 && r[3].type==6 && r[3].count==1 && r[3].stride==12 &&
           (uintptr_t)r[3].first==(uintptr_t)r[2].first+4 &&
           r[4].reg==4 && r[4].type==6 && r[4].count==1 && r[4].stride==12 &&
           (uintptr_t)r[4].first==(uintptr_t)r[2].first+8 &&
           r[5].reg==5 && r[5].type==6 && r[5].count==1 && r[5].stride==4 &&
           r[6].reg==6 && r[6].type==4 && r[6].count==3 && r[6].stride==3){
            for(unsigned k=7;k<num;k++)
                if(r[k].reg>=16||r[k].type==3||r[k].type>6||!r[k].count||r[k].count>4||(mask&~127u&(1u<<r[k].reg)))return 0;
            if(padded*29u+60u>65536u)return 0;
            dest->decode=late1202_3;dest->count=n;dest->mask=mask;
            unsigned at=0;
const BYTE *s0=r[0].first; BYTE *d0=dest->data+at; at=(at+padded*6+15)&~15u;
const BYTE *s1=r[1].first; BYTE *d1=dest->data+at; at=(at+padded*4+15)&~15u;
const BYTE *s2=r[2].first; BYTE *d2=dest->data+at; at=(at+padded*12+15)&~15u;
const BYTE *s5=r[5].first; BYTE *d5=dest->data+at; at=(at+padded*4+15)&~15u;
const BYTE *s6=r[6].first; BYTE *d6=dest->data+at; at=(at+padded*3+15)&~15u;
        ++groups1492[mode];
        if(mode==2){
            for(unsigned j=0;j<n;j++){
                size_t first=src[j];
                if(!(j&3u)&&j+6<n){
                    size_t next=src[j+6];
                    __builtin_prefetch(s0+next*6,0,1);
__builtin_prefetch(s1+next*4,0,1);
__builtin_prefetch(s2+next*12,0,1);
__builtin_prefetch(s5+next*4,0,1);
__builtin_prefetch(s6+next*3,0,1);
                }
                memcpy(d0+j*6,s0+first*6,6);
memcpy(d1+j*4,s1+first*4,4);
memcpy(d2+j*12,s2+first*12,12);
memcpy(d5+j*4,s5+first*4,4);
memcpy(d6+j*3,s6+first*3,3);
            }
        }else{
            unsigned j=0;
            unsigned parts=mode?packed_pieces->count:1;
            for(unsigned k=0;k<parts;++k){
                const unsigned stop=mode?packed_pieces->end[k]:n;
                if(stop<=j||stop>n)abort();
                const size_t first=src[j];
                __builtin_prefetch(s0+first*6,0,1);
__builtin_prefetch(s1+first*4,0,1);
__builtin_prefetch(s2+first*12,0,1);
__builtin_prefetch(s5+first*4,0,1);
__builtin_prefetch(s6+first*3,0,1);
h2_span_bytes(d0+j*6,s0+first*6,(size_t)(stop-j)*6);
h2_span_bytes(d1+j*4,s1+first*4,(size_t)(stop-j)*4);
h2_span_bytes(d2+j*12,s2+first*12,(size_t)(stop-j)*12);
h2_span_bytes(d5+j*4,s5+first*4,(size_t)(stop-j)*4);
h2_span_bytes(d6+j*3,s6+first*3,(size_t)(stop-j)*3);
                j=stop;
            }
        }
            dest->used1447=at;return 1;
        }
        if(num>=7 &&
           r[0].reg==0 && r[0].type==2 && r[0].count==3 && r[0].stride==12 &&
           r[1].reg==1 && r[1].type==2 && r[1].count==2 && r[1].stride==8 &&
           r[2].reg==2 && r[2].type==6 && r[2].count==1 && r[2].stride==12 &&
           r[3].reg==3 && r[3].type==6 && r[3].count==1 && r[3].stride==12 &&
           (uintptr_t)r[3].first==(uintptr_t)r[2].first+4 &&
           r[4].reg==4 && r[4].type==6 && r[4].count==1 && r[4].stride==12 &&
           (uintptr_t)r[4].first==(uintptr_t)r[2].first+8 &&
           r[5].reg==5 && r[5].type==6 && r[5].count==1 && r[5].stride==4 &&
           r[6].reg==6 && r[6].type==4 && r[6].count==3 && r[6].stride==3){
            for(unsigned k=7;k<num;k++)
                if(r[k].reg>=16||r[k].type==3||r[k].type>6||!r[k].count||r[k].count>4||(mask&~127u&(1u<<r[k].reg)))return 0;
            if(padded*39u+60u>65536u)return 0;
            dest->decode=late1202_7;dest->count=n;dest->mask=mask;
            unsigned at=0;
const BYTE *s0=r[0].first; BYTE *d0=dest->data+at; at=(at+padded*12+15)&~15u;
const BYTE *s1=r[1].first; BYTE *d1=dest->data+at; at=(at+padded*8+15)&~15u;
const BYTE *s2=r[2].first; BYTE *d2=dest->data+at; at=(at+padded*12+15)&~15u;
const BYTE *s5=r[5].first; BYTE *d5=dest->data+at; at=(at+padded*4+15)&~15u;
const BYTE *s6=r[6].first; BYTE *d6=dest->data+at; at=(at+padded*3+15)&~15u;
        ++groups1492[mode];
        if(mode==2){
            for(unsigned j=0;j<n;j++){
                size_t first=src[j];
                if(!(j&3u)&&j+6<n){
                    size_t next=src[j+6];
                    __builtin_prefetch(s0+next*12,0,1);
__builtin_prefetch(s1+next*8,0,1);
__builtin_prefetch(s2+next*12,0,1);
__builtin_prefetch(s5+next*4,0,1);
__builtin_prefetch(s6+next*3,0,1);
                }
                memcpy(d0+j*12,s0+first*12,12);
memcpy(d1+j*8,s1+first*8,8);
memcpy(d2+j*12,s2+first*12,12);
memcpy(d5+j*4,s5+first*4,4);
memcpy(d6+j*3,s6+first*3,3);
            }
        }else{
            unsigned j=0;
            unsigned parts=mode?packed_pieces->count:1;
            for(unsigned k=0;k<parts;++k){
                const unsigned stop=mode?packed_pieces->end[k]:n;
                if(stop<=j||stop>n)abort();
                const size_t first=src[j];
                __builtin_prefetch(s0+first*12,0,1);
__builtin_prefetch(s1+first*8,0,1);
__builtin_prefetch(s2+first*12,0,1);
__builtin_prefetch(s5+first*4,0,1);
__builtin_prefetch(s6+first*3,0,1);
h2_span_bytes(d0+j*12,s0+first*12,(size_t)(stop-j)*12);
h2_span_bytes(d1+j*8,s1+first*8,(size_t)(stop-j)*8);
h2_span_bytes(d2+j*12,s2+first*12,(size_t)(stop-j)*12);
h2_span_bytes(d5+j*4,s5+first*4,(size_t)(stop-j)*4);
h2_span_bytes(d6+j*3,s6+first*3,(size_t)(stop-j)*3);
                j=stop;
            }
        }
            dest->used1447=at;return 1;
        }
        if(num>=7 &&
           r[0].reg==0 && r[0].type==1 && r[0].count==3 && r[0].stride==6 &&
           r[1].reg==1 && r[1].type==1 && r[1].count==2 && r[1].stride==4 &&
           r[2].reg==2 && r[2].type==6 && r[2].count==1 && r[2].stride==12 &&
           r[3].reg==3 && r[3].type==6 && r[3].count==1 && r[3].stride==12 &&
           (uintptr_t)r[3].first==(uintptr_t)r[2].first+4 &&
           r[4].reg==4 && r[4].type==6 && r[4].count==1 && r[4].stride==12 &&
           (uintptr_t)r[4].first==(uintptr_t)r[2].first+8 &&
           r[5].reg==5 && r[5].type==6 && r[5].count==1 && r[5].stride==4 &&
           r[6].reg==6 && r[6].type==1 && r[6].count==2 && r[6].stride==4){
            for(unsigned k=7;k<num;k++)
                if(r[k].reg>=16||r[k].type==3||r[k].type>6||!r[k].count||r[k].count>4||(mask&~127u&(1u<<r[k].reg)))return 0;
            if(padded*30u+60u>65536u)return 0;
            dest->decode=late1202_9;dest->count=n;dest->mask=mask;
            unsigned at=0;
const BYTE *s0=r[0].first; BYTE *d0=dest->data+at; at=(at+padded*6+15)&~15u;
const BYTE *s1=r[1].first; BYTE *d1=dest->data+at; at=(at+padded*4+15)&~15u;
const BYTE *s2=r[2].first; BYTE *d2=dest->data+at; at=(at+padded*12+15)&~15u;
const BYTE *s5=r[5].first; BYTE *d5=dest->data+at; at=(at+padded*4+15)&~15u;
const BYTE *s6=r[6].first; BYTE *d6=dest->data+at; at=(at+padded*4+15)&~15u;
        ++groups1492[mode];
        if(mode==2){
            for(unsigned j=0;j<n;j++){
                size_t first=src[j];
                if(!(j&3u)&&j+6<n){
                    size_t next=src[j+6];
                    __builtin_prefetch(s0+next*6,0,1);
__builtin_prefetch(s1+next*4,0,1);
__builtin_prefetch(s2+next*12,0,1);
__builtin_prefetch(s5+next*4,0,1);
__builtin_prefetch(s6+next*4,0,1);
                }
                memcpy(d0+j*6,s0+first*6,6);
memcpy(d1+j*4,s1+first*4,4);
memcpy(d2+j*12,s2+first*12,12);
memcpy(d5+j*4,s5+first*4,4);
memcpy(d6+j*4,s6+first*4,4);
            }
        }else{
            unsigned j=0;
            unsigned parts=mode?packed_pieces->count:1;
            for(unsigned k=0;k<parts;++k){
                const unsigned stop=mode?packed_pieces->end[k]:n;
                if(stop<=j||stop>n)abort();
                const size_t first=src[j];
                __builtin_prefetch(s0+first*6,0,1);
__builtin_prefetch(s1+first*4,0,1);
__builtin_prefetch(s2+first*12,0,1);
__builtin_prefetch(s5+first*4,0,1);
__builtin_prefetch(s6+first*4,0,1);
h2_span_bytes(d0+j*6,s0+first*6,(size_t)(stop-j)*6);
h2_span_bytes(d1+j*4,s1+first*4,(size_t)(stop-j)*4);
h2_span_bytes(d2+j*12,s2+first*12,(size_t)(stop-j)*12);
h2_span_bytes(d5+j*4,s5+first*4,(size_t)(stop-j)*4);
h2_span_bytes(d6+j*4,s6+first*4,(size_t)(stop-j)*4);
                j=stop;
            }
        }
            dest->used1447=at;return 1;
        }
        break;
    case 1027:
        if(num>=2 &&
           r[0].reg==0 && r[0].type==2 && r[0].count==3 && r[0].stride==12 &&
           r[1].reg==1 && r[1].type==2 && r[1].count==2 && r[1].stride==8){
            for(unsigned k=2;k<num;k++)
                if(r[k].reg>=16||r[k].type==3||r[k].type>6||!r[k].count||r[k].count>4||(mask&~3u&(1u<<r[k].reg)))return 0;
            if(padded*20u+15u>65536u)return 0;
            dest->decode=late1202_4;dest->count=n;dest->mask=mask;
            unsigned at=0;
const BYTE *s0=r[0].first; BYTE *d0=dest->data+at; at=(at+padded*12+15)&~15u;
const BYTE *s1=r[1].first; BYTE *d1=dest->data+at; at=(at+padded*8+15)&~15u;
        ++groups1492[mode];
        if(mode==2){
            for(unsigned j=0;j<n;j++){
                size_t first=src[j];
                if(!(j&3u)&&j+6<n){
                    size_t next=src[j+6];
                    __builtin_prefetch(s0+next*12,0,1);
__builtin_prefetch(s1+next*8,0,1);
                }
                memcpy(d0+j*12,s0+first*12,12);
memcpy(d1+j*8,s1+first*8,8);
            }
        }else{
            unsigned j=0;
            unsigned parts=mode?packed_pieces->count:1;
            for(unsigned k=0;k<parts;++k){
                const unsigned stop=mode?packed_pieces->end[k]:n;
                if(stop<=j||stop>n)abort();
                const size_t first=src[j];
                __builtin_prefetch(s0+first*12,0,1);
__builtin_prefetch(s1+first*8,0,1);
h2_span_bytes(d0+j*12,s0+first*12,(size_t)(stop-j)*12);
h2_span_bytes(d1+j*8,s1+first*8,(size_t)(stop-j)*8);
                j=stop;
            }
        }
            memcpy(dest->registers,port_graphics.vertex_registers,sizeof(dest->registers));
            dest->used1447=at;return 1;
        }
        break;
    case 63:
        if(num>=6 &&
           r[0].reg==0 && r[0].type==1 && r[0].count==3 && r[0].stride==8 &&
           r[1].reg==1 && r[1].type==4 && r[1].count==1 && r[1].stride==8 &&
           (uintptr_t)r[1].first==(uintptr_t)r[0].first+6 &&
           r[2].reg==2 && r[2].type==1 && r[2].count==2 && r[2].stride==4 &&
           r[3].reg==3 && r[3].type==6 && r[3].count==1 && r[3].stride==12 &&
           r[4].reg==4 && r[4].type==6 && r[4].count==1 && r[4].stride==12 &&
           (uintptr_t)r[4].first==(uintptr_t)r[3].first+4 &&
           r[5].reg==5 && r[5].type==6 && r[5].count==1 && r[5].stride==12 &&
           (uintptr_t)r[5].first==(uintptr_t)r[3].first+8 &&
           padded*24u+60u<=65536u){
            for(unsigned k=6;k<num;k++)
                if(r[k].reg>=16||r[k].type==3||r[k].type>6||!r[k].count||r[k].count>4||(mask&~63u&(1u<<r[k].reg)))return 0;
            if(padded*24u+30u>65536u)return 0;
            dest->decode=late1202_5;dest->count=n;dest->mask=mask;
            unsigned at=0;
            h2_gather7(dest->data+at,r[0].first,n,start,padded,src,8);
            at=(at+padded*8+15)&~15u;
            copy1484(dest->data+at,r[2].first,src,n,4,mode);
            at=(at+padded*4+15)&~15u;
            copy1484(dest->data+at,r[3].first,src,n,12,mode);
            at=(at+padded*12+15)&~15u;
            dest->used1447=at;return 1;
        }
        break;
    case 7:
        if(num>=3 &&
           r[0].reg==0 && r[0].type==1 && r[0].count==3 && r[0].stride==8 &&
           r[1].reg==1 && r[1].type==4 && r[1].count==1 && r[1].stride==8 &&
           (uintptr_t)r[1].first==(uintptr_t)r[0].first+6 &&
           r[2].reg==2 && r[2].type==1 && r[2].count==2 && r[2].stride==4 &&
           padded*12u+15u<=65536u){
            for(unsigned k=3;k<num;k++)
                if(r[k].reg>=16||r[k].type==3||r[k].type>6||!r[k].count||r[k].count>4||(mask&~7u&(1u<<r[k].reg)))return 0;
            if(padded*12u+15u>65536u)return 0;
            dest->decode=late1202_6;dest->count=n;dest->mask=mask;
            unsigned at=0;
            h2_gather7(dest->data+at,r[0].first,n,start,padded,src,8);
            at=(at+padded*8+15)&~15u;
            copy1484(dest->data+at,r[2].first,src,n,4,mode);
            at=(at+padded*4+15)&~15u;
            dest->used1447=at;return 1;
        }
        break;
    case 3:
        if(num>=2 &&
           r[0].reg==0 && r[0].type==1 && r[0].count==3 && r[0].stride==6 &&
           r[1].reg==1 && r[1].type==1 && r[1].count==2 && r[1].stride==4){
            for(unsigned k=2;k<num;k++)
                if(r[k].reg>=16||r[k].type==3||r[k].type>6||!r[k].count||r[k].count>4||(mask&~3u&(1u<<r[k].reg)))return 0;
            if(padded*10u+15u>65536u)return 0;
            dest->decode=late1202_8;dest->count=n;dest->mask=mask;
            unsigned at=0;
const BYTE *s0=r[0].first; BYTE *d0=dest->data+at; at=(at+padded*6+15)&~15u;
const BYTE *s1=r[1].first; BYTE *d1=dest->data+at; at=(at+padded*4+15)&~15u;
        ++groups1492[mode];
        if(mode==2){
            for(unsigned j=0;j<n;j++){
                size_t first=src[j];
                if(!(j&3u)&&j+6<n){
                    size_t next=src[j+6];
                    __builtin_prefetch(s0+next*6,0,1);
__builtin_prefetch(s1+next*4,0,1);
                }
                memcpy(d0+j*6,s0+first*6,6);
memcpy(d1+j*4,s1+first*4,4);
            }
        }else{
            unsigned j=0;
            unsigned parts=mode?packed_pieces->count:1;
            for(unsigned k=0;k<parts;++k){
                const unsigned stop=mode?packed_pieces->end[k]:n;
                if(stop<=j||stop>n)abort();
                const size_t first=src[j];
                __builtin_prefetch(s0+first*6,0,1);
__builtin_prefetch(s1+first*4,0,1);
h2_span_bytes(d0+j*6,s0+first*6,(size_t)(stop-j)*6);
h2_span_bytes(d1+j*4,s1+first*4,(size_t)(stop-j)*4);
                j=stop;
            }
        }
            dest->used1447=at;return 1;
        }
        if(num>=2 &&
           r[0].reg==0 && r[0].type==2 && r[0].count==3 && r[0].stride==12 &&
           r[1].reg==1 && r[1].type==2 && r[1].count==2 && r[1].stride==8){
            for(unsigned k=2;k<num;k++)
                if(r[k].reg>=16||r[k].type==3||r[k].type>6||!r[k].count||r[k].count>4||(mask&~3u&(1u<<r[k].reg)))return 0;
            if(padded*20u+15u>65536u)return 0;
            dest->decode=late1202_12;dest->count=n;dest->mask=mask;
            unsigned at=0;
const BYTE *s0=r[0].first; BYTE *d0=dest->data+at; at=(at+padded*12+15)&~15u;
const BYTE *s1=r[1].first; BYTE *d1=dest->data+at; at=(at+padded*8+15)&~15u;
        ++groups1492[mode];
        if(mode==2){
            for(unsigned j=0;j<n;j++){
                size_t first=src[j];
                if(!(j&3u)&&j+6<n){
                    size_t next=src[j+6];
                    __builtin_prefetch(s0+next*12,0,1);
__builtin_prefetch(s1+next*8,0,1);
                }
                memcpy(d0+j*12,s0+first*12,12);
memcpy(d1+j*8,s1+first*8,8);
            }
        }else{
            unsigned j=0;
            unsigned parts=mode?packed_pieces->count:1;
            for(unsigned k=0;k<parts;++k){
                const unsigned stop=mode?packed_pieces->end[k]:n;
                if(stop<=j||stop>n)abort();
                const size_t first=src[j];
                __builtin_prefetch(s0+first*12,0,1);
__builtin_prefetch(s1+first*8,0,1);
h2_span_bytes(d0+j*12,s0+first*12,(size_t)(stop-j)*12);
h2_span_bytes(d1+j*8,s1+first*8,(size_t)(stop-j)*8);
                j=stop;
            }
        }
            dest->used1447=at;return 1;
        }
        break;
    case 1031:
        if(num>=3 &&
           r[0].reg==0 && r[0].type==1 && r[0].count==3 && r[0].stride==8 &&
           r[1].reg==1 && r[1].type==4 && r[1].count==1 && r[1].stride==8 &&
           (uintptr_t)r[1].first==(uintptr_t)r[0].first+6 &&
           r[2].reg==2 && r[2].type==1 && r[2].count==2 && r[2].stride==4 &&
           padded*12u+15u<=65536u){
            for(unsigned k=3;k<num;k++)
                if(r[k].reg>=16||r[k].type==3||r[k].type>6||!r[k].count||r[k].count>4||(mask&~7u&(1u<<r[k].reg)))return 0;
            if(padded*12u+15u>65536u)return 0;
            dest->decode=late1202_10;dest->count=n;dest->mask=mask;
            unsigned at=0;
            h2_gather7(dest->data+at,r[0].first,n,start,padded,src,8);
            at=(at+padded*8+15)&~15u;
            copy1484(dest->data+at,r[2].first,src,n,4,mode);
            at=(at+padded*4+15)&~15u;
            memcpy(dest->registers,port_graphics.vertex_registers,sizeof(dest->registers));
            dest->used1447=at;return 1;
        }
        break;
    case 1:
        if(num>=1 &&
           r[0].reg==0 && r[0].type==2 && r[0].count==3 && r[0].stride==12){
            for(unsigned k=1;k<num;k++)
                if(r[k].reg>=16||r[k].type==3||r[k].type>6||!r[k].count||r[k].count>4||(mask&~1u&(1u<<r[k].reg)))return 0;
            if(padded*12u+0u>65536u)return 0;
            dest->decode=late1202_11;dest->count=n;dest->mask=mask;
            unsigned at=0;
            copy1484(dest->data+at,r[0].first,src,n,12,mode);
            at=(at+padded*12+15)&~15u;
            dest->used1447=at;return 1;
        }
        break;
    case 63503:
        if(num>=4 &&
           r[0].reg==0 && r[0].type==1 && r[0].count==3 && r[0].stride==8 &&
           r[1].reg==1 && r[1].type==4 && r[1].count==1 && r[1].stride==8 &&
           (uintptr_t)r[1].first==(uintptr_t)r[0].first+6 &&
           r[2].reg==2 && r[2].type==1 && r[2].count==2 && r[2].stride==4 &&
           r[3].reg==3 && r[3].type==6 && r[3].count==1 && r[3].stride==4 &&
           padded*16u+30u<=65536u){
            for(unsigned k=4;k<num;k++)
                if(r[k].reg>=16||r[k].type==3||r[k].type>6||!r[k].count||r[k].count>4||(mask&~15u&(1u<<r[k].reg)))return 0;
            if(padded*16u+30u>65536u)return 0;
            dest->decode=late1202_14;dest->count=n;dest->mask=mask;
            unsigned at=0;
            h2_gather7(dest->data+at,r[0].first,n,start,padded,src,8);
            at=(at+padded*8+15)&~15u;
            copy1484(dest->data+at,r[2].first,src,n,4,mode);
            at=(at+padded*4+15)&~15u;
            copy1484(dest->data+at,r[3].first,src,n,4,mode);
            at=(at+padded*4+15)&~15u;
            memcpy(dest->registers,port_graphics.vertex_registers,sizeof(dest->registers));
            dest->used1447=at;return 1;
        }
        break;
    case 3079:
        if(num>=3 &&
           r[0].reg==0 && r[0].type==1 && r[0].count==3 && r[0].stride==6 &&
           r[1].reg==1 && r[1].type==1 && r[1].count==2 && r[1].stride==4 &&
           r[2].reg==2 && r[2].type==6 && r[2].count==1 && r[2].stride==4){
            for(unsigned k=3;k<num;k++)
                if(r[k].reg>=16||r[k].type==3||r[k].type>6||!r[k].count||r[k].count>4||(mask&~7u&(1u<<r[k].reg)))return 0;
            if(padded*14u+30u>65536u)return 0;
            dest->decode=late1202_15;dest->count=n;dest->mask=mask;
            unsigned at=0;
const BYTE *s0=r[0].first; BYTE *d0=dest->data+at; at=(at+padded*6+15)&~15u;
const BYTE *s1=r[1].first; BYTE *d1=dest->data+at; at=(at+padded*4+15)&~15u;
const BYTE *s2=r[2].first; BYTE *d2=dest->data+at; at=(at+padded*4+15)&~15u;
        ++groups1492[mode];
        if(mode==2){
            for(unsigned j=0;j<n;j++){
                size_t first=src[j];
                if(!(j&3u)&&j+6<n){
                    size_t next=src[j+6];
                    __builtin_prefetch(s0+next*6,0,1);
__builtin_prefetch(s1+next*4,0,1);
__builtin_prefetch(s2+next*4,0,1);
                }
                memcpy(d0+j*6,s0+first*6,6);
memcpy(d1+j*4,s1+first*4,4);
memcpy(d2+j*4,s2+first*4,4);
            }
        }else{
            unsigned j=0;
            unsigned parts=mode?packed_pieces->count:1;
            for(unsigned k=0;k<parts;++k){
                const unsigned stop=mode?packed_pieces->end[k]:n;
                if(stop<=j||stop>n)abort();
                const size_t first=src[j];
                __builtin_prefetch(s0+first*6,0,1);
__builtin_prefetch(s1+first*4,0,1);
__builtin_prefetch(s2+first*4,0,1);
h2_span_bytes(d0+j*6,s0+first*6,(size_t)(stop-j)*6);
h2_span_bytes(d1+j*4,s1+first*4,(size_t)(stop-j)*4);
h2_span_bytes(d2+j*4,s2+first*4,(size_t)(stop-j)*4);
                j=stop;
            }
        }
            memcpy(dest->registers,port_graphics.vertex_registers,sizeof(dest->registers));
            dest->used1447=at;return 1;
        }
        break;
    case 63495:
        if(num>=3 &&
           r[0].reg==0 && r[0].type==1 && r[0].count==3 && r[0].stride==6 &&
           r[1].reg==1 && r[1].type==1 && r[1].count==2 && r[1].stride==4 &&
           r[2].reg==2 && r[2].type==6 && r[2].count==1 && r[2].stride==4){
            for(unsigned k=3;k<num;k++)
                if(r[k].reg>=16||r[k].type==3||r[k].type>6||!r[k].count||r[k].count>4||(mask&~7u&(1u<<r[k].reg)))return 0;
            if(padded*14u+30u>65536u)return 0;
            dest->decode=late1202_16;dest->count=n;dest->mask=mask;
            unsigned at=0;
const BYTE *s0=r[0].first; BYTE *d0=dest->data+at; at=(at+padded*6+15)&~15u;
const BYTE *s1=r[1].first; BYTE *d1=dest->data+at; at=(at+padded*4+15)&~15u;
const BYTE *s2=r[2].first; BYTE *d2=dest->data+at; at=(at+padded*4+15)&~15u;
        ++groups1492[mode];
        if(mode==2){
            for(unsigned j=0;j<n;j++){
                size_t first=src[j];
                if(!(j&3u)&&j+6<n){
                    size_t next=src[j+6];
                    __builtin_prefetch(s0+next*6,0,1);
__builtin_prefetch(s1+next*4,0,1);
__builtin_prefetch(s2+next*4,0,1);
                }
                memcpy(d0+j*6,s0+first*6,6);
memcpy(d1+j*4,s1+first*4,4);
memcpy(d2+j*4,s2+first*4,4);
            }
        }else{
            unsigned j=0;
            unsigned parts=mode?packed_pieces->count:1;
            for(unsigned k=0;k<parts;++k){
                const unsigned stop=mode?packed_pieces->end[k]:n;
                if(stop<=j||stop>n)abort();
                const size_t first=src[j];
                __builtin_prefetch(s0+first*6,0,1);
__builtin_prefetch(s1+first*4,0,1);
__builtin_prefetch(s2+first*4,0,1);
h2_span_bytes(d0+j*6,s0+first*6,(size_t)(stop-j)*6);
h2_span_bytes(d1+j*4,s1+first*4,(size_t)(stop-j)*4);
h2_span_bytes(d2+j*4,s2+first*4,(size_t)(stop-j)*4);
                j=stop;
            }
        }
            memcpy(dest->registers,port_graphics.vertex_registers,sizeof(dest->registers));
            dest->used1447=at;return 1;
        }
        break;
    }
    return 0;
}
static void compare664(const struct H2Packed *a,const struct H2Packed *b,unsigned n){
    if(a->count!=b->count||a->decode!=b->decode||a->mask!=b->mask)abort();
    unsigned extra=a->mask;
    for(unsigned j=0;j<a->count;j++){
        const struct H2PackedRead *x=&a->fields[j],*y=&b->fields[j];
        if(x->reg!=y->reg||x->type!=y->type||x->count!=y->count||x->stride!=y->stride||
           x->first-a->data!=y->first-b->data)abort();
        extra&=~(1u<<x->reg);
        if(!j||x->first>=a->fields[j-1].first+a->fields[j-1].stride)
            if(memcmp(x->first,y->first,((n+3)&~3u)*x->stride))abort();
    }
    if(extra&&memcmp(a->registers,b->registers,sizeof(a->registers)))abort();
}
/* 2: DEST's streams have still to be laid out by its decoder (late1202) */
static int gather(struct H2Packed *restrict dest,unsigned n,unsigned mask,UINT const *restrict src){
    int laid_out=0;
    static unsigned hits1484[3],checked1484[3],vertices1484[3];
    unsigned type1484=mode1484(src,n);
    int hit=pack1202(dest,n,mask,src);
    hits1484[type1484]+=!!hit;
    if(hit)vertices1484[type1484]+=n;
    if(hit){
        vertices664+=n;
        if(taken664<64||!(taken664&1023)||checked1484[type1484]<1024||!(hits1484[type1484]&511u)){
            ++checked1484[type1484];
            static unsigned char storage1447[65536] __attribute__((aligned(64)));
            static struct H2Packed gold;
            gold.data=storage1447;
            if(!general664(&gold,n,mask,src))abort();
            dest->decode(dest,0,0,NULL);
            laid_out=1;
            compare664(dest,&gold,n);
            if(dest->used1447>65536u || gold.used1447>65536u)abort();
            ++checks664;
            if(checks664==1||!(checks664&255u))
                fprintf(stderr,"H2WORK1202 %u %u %u\n",taken664+1,checks664,vertices664);
        }
        ++taken664;
    }
    if(!(++jobs664&65535))
        fprintf(stderr,"H2LINEAR664 %u %u %u %u %u\n",jobs664,linear664,taken664,vertices664,checks664);
    if(!(jobs664&65535u))
        fprintf(stderr,"H2RAW1484 %u %u %u %u %u %u %u %u %u %u\n",jobs664,
            hits1484[0],hits1484[1],hits1484[2],checked1484[0],checked1484[1],checked1484[2],
            vertices1484[0],vertices1484[1],vertices1484[2]);
    if(!(jobs664&65535u))fprintf(stderr,"H2SETS1492 %u %u %u %u\n",jobs664,groups1492[0],groups1492[1],groups1492[2]);
    return hit?2-laid_out:general664(dest,n,mask,src);
}

/* A draw stays synchronous to the game. Only distinct transformed vertices
 * of an already verified side-effect-free plan can be assigned to a helper. */
#include <stdatomic.h>
#include <errno.h>
#include <semaphore.h>
#include <pthread.h>
#include <sys/prctl.h>
#include <stdio.h>
extern void h2_native_run(float const (*const inputs[])[4],port_program_fill *fill,void const *what,
    struct port_vertex_out *const outs[],int groups,int *fog_out);
extern int h2_native_ready(void);
extern struct port_vertex_out *h2_vertex_view(unsigned count,struct port_vertex_out *original);
extern void h2_draw_unique(D3DPRIMITIVETYPE primitive,struct port_vertex_out *data,
    unsigned unique,const uint16_t *map,unsigned count);
enum { SPLIT_MAX=8192 };
static UINT positions[SPLIT_MAX+16],sources[SPLIT_MAX+16];
static UINT assignments;
static sem_t batch_ready,batch_done;
static pthread_t vertex_thread;
static int split_enabled=-1,halt_vertex;
static unsigned split_checks,split_failed,split_draws,split_rows,split_remote;
static int h2_scale_ok;
static int setup_normalization(void){
    static const int den[4]={255,32767,1023,511};
    for(int j=0;j<4;j++){
        const int top=den[j];
        __m128 v=_mm_set1_ps((float)top);
        h2_scale[j]=_mm_div_ps(_mm_set1_ps(1.f),v);
        for(int base=j?-top-1:0;base<=top;base+=4){
            __m128 u=_mm_set_ps(base+3,base+2,base+1,base);
            __m128 a=_mm_div_ps(u,v);
            __m128 b=_mm_mul_ps(u,h2_scale[j]);
            if(memcmp(&a,&b,sizeof(a)))return 0;
        }
    }
    return 1;
}
static void compute_vertices(unsigned base,unsigned end){
    struct port_vertex_out spare,*out[PORT_PROGRAM_BLOCK];
    for(unsigned first=base;first<end;first+=PORT_PROGRAM_BLOCK){
        unsigned n=end-first;
        if(n>PORT_PROGRAM_BLOCK)n=PORT_PROGRAM_BLOCK;
        int fog;
        for(unsigned i=0;i<n;i++)out[i]=&port_draw_vertices[positions[first+i]];
        for(unsigned i=n;i<((n+3)&~3u);i++){
            out[i]=&spare;sources[first+i]=sources[first];
        }
        h2_native_run(NULL,h2_scale_ok?h2_fast_fill:port_stream_rows_fill,sources+first,out,(n+3)/4,&fog);
    }
}
static void wait_batch(sem_t *signal){
    while(sem_wait(signal)!=0)if(errno!=EINTR)abort();
}
static void *vertex_work(void *unused){
    prctl(PR_SET_NAME,"H2 vertices",0,0,0);
    for(;;){
        wait_batch(&batch_ready);
        if(halt_vertex)return NULL;
        compute_vertices(0,assignments);
        sem_post(&batch_done);
    }
}
static void vertex_stop(void){
    halt_vertex=1;
    sem_post(&batch_ready);
    pthread_join(vertex_thread,NULL);
    sem_destroy(&batch_ready);sem_destroy(&batch_done);
}
static int h2_parallel_enabled(void){
    if(split_enabled<0){
        split_enabled=0;
        h2_scale_ok=setup_normalization();
        fprintf(stderr,"H2NORM exhaustive match %d\n",h2_scale_ok);
        if(sem_init(&batch_ready,0,0)==0 && sem_init(&batch_done,0,0)==0 &&
           pthread_create(&vertex_thread,NULL,vertex_work,NULL)==0){
            atexit(vertex_stop);
            split_enabled=1;
        }
    }
    return split_enabled;
}
static uint16_t local_ids[SPLIT_MAX];
extern int h2_native_task(struct port_vertex_out *,unsigned,H2Pack *,UINT *,sem_t *,unsigned *,int);
extern int h2_held1248(unsigned);
#include "h2-kept.inc"
extern int h2_defer_draw(D3DPRIMITIVETYPE primitive,struct port_vertex_out *dst,
    unsigned n,const uint16_t *ids,unsigned count,int (*produce)(sem_t *,unsigned *),unsigned *last1248);
/* Cache only the index-to-vertex permutation. A hit requires the same base
 * and the same indices (by their digest, or all of them where there is
 * none), even if a game buffer was updated in place. Vertex
 * data, registers and graphics state are still gathered afresh. This array
 * belongs to the producer. A queue entry can retain its immutable local indices. */
enum { MAP_BUCKETS=2048, MAP_COUNT=4096, MAP_UNIQUE=1536, MAP_SMALL=768, MAP_LARGE=128 };
struct H2Remap {
    struct H2Order *order;
    UINT count,base,unique,linear;
    unsigned long long digest;                          /* h2_indices_digest of ORIGINAL, or 0 */
    struct H2Pieces parts;
    WORD *original;
    uint16_t *local;
    UINT *from;
    unsigned space,max_unique,last1248;
};
// A handful of large meshes account for many of the transformed vertices.
// Keep them out of the small-draw buckets. Each slot owns its arrays.
static struct SmallIndices {
    struct H2Remap map;
    WORD original[MAP_SMALL];
    uint16_t local[MAP_SMALL];
    UINT from[MAP_SMALL+PORT_PROGRAM_BLOCK];
} saved_maps[MAP_BUCKETS];
static struct LargeIndices {
    struct H2Remap map;
    WORD original[MAP_COUNT];
    uint16_t local[MAP_COUNT];
    UINT from[MAP_UNIQUE+PORT_PROGRAM_BLOCK];
} large_maps[MAP_LARGE];
static unsigned large_lookups,large_found,large_indices;
static unsigned map_calls,map_hits,map_items,map_saved;
static struct H2Remap *map_slot(WORD const *indices,UINT count,UINT base){
    if(!indices||count<16||count>MAP_COUNT)return NULL;
    const unsigned long long whole=h2_indices_digest;
    unsigned key=base*0x45d9f3bu ^ count*0x9e3779b1u;
    key+=whole?(unsigned)whole:indices[0]*0xd168aaadu+indices[count/2]*0xaf723597u+indices[count-1]*0x969a34f3u;
    if(count<=MAP_SMALL){
        // The selector and tag are hints. map_exact decides.
        static unsigned next[1024],tags[2048];
        static unsigned calls,alternate,loads;
        unsigned fingerprint=key ^ (whole?(unsigned)(whole>>32):((unsigned)indices[count/4]*0x95b951f9u)
                              ^ ((unsigned)indices[(3*count)/4]*0x61c88647u));
        fingerprint^=fingerprint>>16;
        const unsigned pair=(fingerprint*0x9e3779b1u)>>(32-10);
        const unsigned i=pair*2+next[pair],j=i^1;
        unsigned pick=i;
        if(tags[j]==fingerprint&&saved_maps[j].map.count==count&&saved_maps[j].map.base==base){
            pick=j;
        }else if(tags[i]==fingerprint&&saved_maps[i].map.count==count&&saved_maps[i].map.base==base){
            ++alternate;
        }else ++loads;
        next[pair]=(pick&1)^1;
        tags[pick]=fingerprint;
        struct SmallIndices *p=saved_maps+pick;
        if(++calls%262144==0)
            fprintf(stderr,"H2TWOWAY calls %u second tags %u selector misses %u\n",calls,alternate,loads);

        if(!p->map.original){
            p->map.original=p->original;p->map.local=p->local;p->map.from=p->from;
            p->map.space=p->map.max_unique=MAP_SMALL;
        }
        return &p->map;
    }
    struct LargeIndices *p=large_maps+(key>>(32-7));
    if(!p->map.original){
        p->map.original=p->original;p->map.local=p->local;p->map.from=p->from;
        p->map.space=MAP_COUNT;p->map.max_unique=MAP_UNIQUE;
    }
    return &p->map;
}
/* The map lookup checks 16 or more indices, at least 32 bytes.
 * Neither caller buffer needs alignment beyond its ordinary WORD alignment. */
static inline int equal748(const void *sa,const void *sb,size_t n){
    const unsigned char *a=sa,*b=sb;
    if(n<32)return !n||memcmp(a,b,n)==0;
    uint8x16_t u=vdupq_n_u8(0),v=u;
    while(n>=64){
        const uint8x16x2_t a0=vld1q_u8_x2(a),b0=vld1q_u8_x2(b);
        const uint8x16x2_t a1=vld1q_u8_x2(a+32),b1=vld1q_u8_x2(b+32);
        u=vorrq_u8(u,vorrq_u8(veorq_u8(a0.val[0],b0.val[0]),veorq_u8(a0.val[1],b0.val[1])));
        v=vorrq_u8(v,vorrq_u8(veorq_u8(a1.val[0],b1.val[0]),veorq_u8(a1.val[1],b1.val[1])));
        a+=64;b+=64;n-=64;
    }
    if(n>32){
        u=vorrq_u8(u,veorq_u8(vld1q_u8(a),vld1q_u8(b)));
        v=vorrq_u8(v,veorq_u8(vld1q_u8(a+16),vld1q_u8(b+16)));
    }
    if(n){
        // Overlap only data we already consumed. n started at 32 or larger.
        const uint8x16x2_t aa=vld1q_u8_x2(a+n-32),bb=vld1q_u8_x2(b+n-32);
        u=vorrq_u8(u,veorq_u8(aa.val[0],bb.val[0]));
        v=vorrq_u8(v,veorq_u8(aa.val[1],bb.val[1]));
    }
    const uint32x4_t any=vreinterpretq_u32_u8(vorrq_u8(u,v));
    const uint32x2_t small=vorr_u32(vget_low_u32(any),vget_high_u32(any));
    return (vget_lane_u32(small,0)|vget_lane_u32(small,1))==0;
}

static int map_exact(struct H2Remap *slot,WORD const *indices,UINT count,UINT base){
    /* (both lists are far away in memory by now: the digest was made when the game's thread had the words at hand) */
    static unsigned looks;
    int exact=0;
    if(slot&&indices&&count>=16&&count<=slot->space&&slot->count==count&&slot->base==base){
        const int known=h2_indices_digest&&slot->digest;
        exact=known?h2_indices_digest==slot->digest:equal748(slot->original,indices,count*sizeof(*indices));
        if(known&&exact&&!(++looks&255u)&&!equal748(slot->original,indices,count*sizeof(*indices))){
            fprintf(stderr,"H2INDEX other indices with the same digest\n");
            exact=0;
        }
    }
    if(count>MAP_SMALL){
        if(exact){++large_found;large_indices+=count;}
        if(++large_lookups==32768){
            fprintf(stderr,"H2BIGMAP %u of %u exact, %u indices\n",large_found,large_lookups,large_indices);
            large_found=large_indices=large_lookups=0;
        }
    }
    return exact;
}
static void map_record(struct H2Remap *slot,WORD const *indices,UINT count,UINT base,
                       UINT n,UINT const *from,uint16_t const *ids){
    if(!slot||n<4||n>slot->max_unique||n>count||count<16||count>slot->space)return;
    slot->order=NULL;slot->count=count;slot->base=base;slot->unique=n;slot->digest=h2_indices_digest;
    memcpy(slot->original,indices,count*sizeof(*indices));
    slot->linear=0;
    slot->parts.count=0;
    slot->parts.order=slot->from;
    // The fast path needs a pure vertex program with no constant writes.
    // Fill a compact range in memory order and rebase each original index.
    // The exact same index sequence goes to the clipper or graphics device.
    UINT lo=from[0],hi=from[0];
    for(unsigned j=1;j<n;++j){
        if(from[j]<lo)lo=from[j];
        if(from[j]>hi)hi=from[j];
    }
    if(hi-lo==n-1){
        unsigned char seen[MAP_UNIQUE];memset(seen,0,n);
        unsigned good=1;
        for(unsigned j=0;j<n;++j){
            if(seen[from[j]-lo]){good=0;break;}
            seen[from[j]-lo]=1;
        }
        if(good){
            for(unsigned j=0;j<count;++j){
                unsigned id=base+indices[j]-lo;
                if(id>=n || ids[j]>=n || from[ids[j]]!=lo+id){good=0;break;}
                slot->local[j]=id;
            }
        }
        if(good){
            for(unsigned j=0;j<n;++j)slot->from[j]=lo+j;
            slot->linear=1;
            slot->parts.end[0]=n;
            slot->parts.count=1;
            return;
        }
    }
    // A compact handful of disjoint consecutive ranges also permits
    // bulk copies. Never include an unused vertex between two spans.
    if(n>=12 && hi-lo<4*n && hi-lo>=n){
        uint16_t ordinal[MAP_UNIQUE*4];
        memset(ordinal,0xff,(hi-lo+1)*sizeof(*ordinal));
        unsigned count_runs=0,seen=0;
        for(unsigned j=0;j<n;j++)ordinal[from[j]-lo]=0;
        for(unsigned j=0;j<=hi-lo;j++){
            if(ordinal[j]==UINT16_MAX)continue;
            ordinal[j]=seen;
            slot->from[seen++]=lo+j;
            if(j==hi-lo||ordinal[j+1]==UINT16_MAX){
                if(count_runs==48||4*(count_runs+1)>n){seen=0;break;}
                slot->parts.end[count_runs++]=seen;
            }
        }
        if(seen==n){
            unsigned ok=1;
            for(unsigned i=0;i<count;i++){
                UINT v=base+indices[i];
                if(v-lo>hi-lo||ids[i]>=n||from[ids[i]]!=v||ordinal[v-lo]>=n){ok=0;break;}
                slot->local[i]=ordinal[v-lo];
            }
            if(ok){
                slot->parts.count=count_runs;
                return;
            }
        }
    }
    memcpy(slot->from,from,n*sizeof(*from));
    memcpy(slot->local,ids,count*sizeof(*ids));
}

// A rejected asynchronous draw still has a valid index permutation. Keep
// the guest's first-use order for the synchronous path, even when the
// successful queue uses an alternative packed order. Never keep vertices.
enum { ORDER_LIMIT=64 };
struct H2Order {
    struct H2Remap *owner;
    UINT from[MAP_UNIQUE];
    uint16_t local[MAP_COUNT];
};
static struct H2Order original_order[ORDER_LIMIT];
static unsigned order_next;
static void h2_save_order(struct H2Remap *slot,UINT n,UINT count,UINT const* in,uint16_t const* ids){
    if(!slot || n!=slot->unique || count!=slot->count || !n || n>MAP_UNIQUE || count>MAP_COUNT)return;
    struct H2Order *p=&original_order[order_next++ % ORDER_LIMIT];
    // One producer owns these pointers. A record replacement clears the
    // slot handle before changing any of the keys or index arrays.
    p->owner=slot;slot->order=p;
    memcpy(p->from,in,n*sizeof(*in));
    memcpy(p->local,ids,count*sizeof(*ids));
}
static int h2_restore_order(struct H2Remap *slot,UINT count,UINT *out,UINT *place,uint16_t *ids){
    struct H2Order const *p=slot->order;
    if(!p || p->owner!=slot || count!=slot->count || count>MAP_COUNT || !slot->unique || slot->unique>MAP_UNIQUE)return 0;
    memcpy(out,p->from,slot->unique*sizeof(*out));
    memcpy(ids,p->local,count*sizeof(*ids));
    for(UINT j=0;j<slot->unique;j++)place[j]=j;
    return 1;
}

static UINT *job_sources;
static unsigned job_length,posted;
extern __attribute__((visibility("hidden"))) int quads1630(struct port_vertex_out *,unsigned,const DWORD *,sem_t *,unsigned *);
static const DWORD *start1630;
static struct port_vertex_out *region1630;
static unsigned count1630;
static int produce1630(sem_t *ready,unsigned *bad){
    return quads1630(region1630,count1630,start1630,ready,bad);
}
static int offload1630(const DWORD *w,unsigned groups){
    static uint16_t idx[32*6];
    static unsigned attempts,sent,quads,skips,initialized;
    if(groups<2||groups>32)return 0;
    if(!initialized){
        for(unsigned i=0,k=0;i<128;i+=4){
            idx[k++]=i;idx[k++]=i+1;idx[k++]=i+2;
            idx[k++]=i;idx[k++]=i+2;idx[k++]=i+3;
        }
        initialized=1;
    }
    if(!(++attempts&8191u)||attempts==1)
        fprintf(stderr,"H2OFFER1630 %u %u %u %u\n",attempts,sent,quads,skips);
    start1630=w;
    count1630=groups*4;
    region1630=h2_vertex_view(count1630,port_draw_vertices);
    if(!region1630 || region1630==port_draw_vertices ||
       !h2_defer_draw(D3DPT_TRIANGLELIST,region1630,count1630,idx,groups*6,produce1630,NULL)){
        ++skips;return 0;
    }
    ++sent;quads+=groups;
    // Match the last inline vertex and empty begin/end state.
    const DWORD *last=w+(groups-1)*46;
    attrs1624(last,port_graphics.vertex_registers);
    const float tail[4]={0.f,1.f,0.f,0.f};
    memcpy(port_graphics.vertex_registers[0],tail,sizeof tail);
    memcpy(port_inline_words,last+42,8);
    port_graphics.vertices+=groups*4;
    port_graphics.in_begin=0;
    port_draw_count=0;
    port_inline_count=0;
    return 1;
}

static int produce_task(sem_t *ready,unsigned *unsafe){
    const unsigned n=job_length;
    int verify=posted<128 || (posted&1023)==0;
    if(verify){
        for(unsigned j=0;j<n;j+=PORT_PROGRAM_BLOCK)
            port_stream_rows_run(positions+j,job_sources+j,n-j>PORT_PROGRAM_BLOCK?PORT_PROGRAM_BLOCK:n-j);
    }
    int ok=h2_native_task(port_draw_vertices,n,gather_or_kept,job_sources,ready,unsafe,verify);
    posted+=ok;
    return ok;
}
_Static_assert(D3DPT_QUADLIST==8,"sampled primitive");
// A non-indexed triangle run already has one vertex per input. Preserve
// that order and expose a consecutive list to the indexed queue. The
// producer completes the packed input and index copies before returning.
static int h2_linear_job(D3DPRIMITIVETYPE primitive,UINT count,UINT start){
    if(!h2_scale_ok||count<4||count>1536||start>UINT32_MAX-count+1u)return 0;
    // The source port emits (0,1,2) and (0,2,3) for each independent
    // group of four. Build indices in that order, keeping the diagonal,
    // winding, and one vertex evaluation per corner. All eligibility
    // tests, including depth mode and visibility, stay in h2_defer_draw.
    const unsigned quad=primitive==D3DPT_QUADLIST;
    static unsigned submitted_quads,quad_calls,quad_vertices;
    static uint16_t expanded[2304];
    if(quad){
        if(count>1536||count%4)return 0;
        primitive=D3DPT_TRIANGLELIST;
    }
    if(primitive!=D3DPT_TRIANGLELIST&&primitive!=D3DPT_TRIANGLESTRIP&&primitive!=D3DPT_TRIANGLEFAN)return 0;
    if(!quad&&primitive==D3DPT_TRIANGLELIST&&count%3)return 0;
    static uint16_t ascending[1536];
    static unsigned prepared,attempts,hits,vertices;
    if(!prepared){
        for(unsigned i=0;i<1536;i++)ascending[i]=i;
        for(unsigned v=0,k=0;v<1536;v+=4){
            expanded[k++]=v;expanded[k++]=v+1;expanded[k++]=v+2;
            expanded[k++]=v;expanded[k++]=v+2;expanded[k++]=v+3;
        }
        prepared=1;
    }
    struct H2Pieces linear={.order=sources,.count=1,.end={count}};
    for(unsigned i=0;i<count;i++)sources[i]=start+i;
    if(posted<128 || (posted&1023)==0)
        for(unsigned i=0;i<count;i++)positions[i]=i;
    job_sources=sources;job_length=count;
    packed_pieces=&linear;
    // The two tables were initialized once before their first use.
    static unsigned static1248;
    const int ok=h2_defer_draw(primitive,port_draw_vertices,count,quad?expanded:ascending,quad?count/4*6:count,produce_task,&static1248);
    packed_pieces=NULL;
    if(quad){
        submitted_quads+=ok;quad_vertices+=ok?count:0;
        if(++quad_calls==1||!(quad_calls%8192))
            fprintf(stderr,"H2QUAD1204 %u %u %u\n",quad_calls,submitted_quads,quad_vertices);
    }
    if(ok){++hits;vertices+=count;}
    if(++attempts==16384){
        fprintf(stderr,"H2LINEAR %u commands accepted of %u, %u vertices\n",hits,attempts,vertices);
        hits=attempts=vertices=0;
    }
    return ok;
}

static unsigned h2_distribute(D3DPRIMITIVETYPE primitive,UINT count,UINT start,WORD const *indices,int reuse,int dense){
    unsigned n=0,later=0;
    packed_pieces=NULL;
    unsigned base=port_graphics.index_base;
    struct H2Remap *fallback=NULL;
    struct H2Remap *slot=dense&&h2_scale_ok?map_slot(indices,count,base):NULL;
    if(slot){
        map_items+=count;
        if(!(++map_calls%65536)){
            fprintf(stderr,"H2REMAP hits %u calls %u indices %u of %u\n",map_hits,map_calls,map_saved,map_items);
            map_calls=map_hits=map_items=map_saved=0;
        }
        static unsigned trials,matched,bytes_matched;
        const int found=map_exact(slot,indices,count,base);
        if(found){++matched;bytes_matched+=count*2;}
        if(++trials%262144==0)
            fprintf(stderr,"H2EXACT cases %u permutations %u bytes %u\n",trials,matched,bytes_matched);
        if(found){
            job_sources=slot->from;job_length=slot->unique;
            packed_pieces=&slot->parts;
            if(posted<128 || (posted&1023)==0)
                for(unsigned j=0;j<job_length;j++)positions[j]=j;
            if(h2_defer_draw(primitive,port_draw_vertices,job_length,slot->local,count,produce_task,&slot->last1248)){
                port_stream_reused+=count-job_length;
                ++map_hits;map_saved+=count;
                return 0;
            }
            packed_pieces=NULL;
            static unsigned calls,saved,total,restored;
            ++calls;total+=count;
            const int hit=h2_restore_order(slot,count,sources,positions,local_ids);
            saved+=hit;restored+=hit?count:0;
            if(!(calls%2048))
                fprintf(stderr,"H2ORDER reused %u of %u synchronous permutations, %u of %u indices\n",saved,calls,restored,total);
            if(hit){
                n=slot->unique;
                later=count-n;
                goto sync_now;
            }
            fallback=slot;
            slot=NULL;
        }
    }
    for(UINT i=0;i<count;i++){
        UINT index=indices?(UINT)indices[i]+port_graphics.index_base:start+i;
        if(reuse){
            WORD key=indices[i];
            if(port_stream_stamps[key]==port_stream_stamp){
                if(dense)local_ids[i]=port_stream_places[key];
                else port_stream_later[later]=i;
                ++later;
                continue;
            }
            port_stream_stamps[key]=port_stream_stamp;
            port_stream_places[key]=dense?n:i;
            if(dense)local_ids[i]=n;
        }
        positions[n]=dense?n:i;sources[n++]=index;
    }
    if(dense&&n>=4&&n<=1536&&count<=4096&&h2_scale_ok){
        job_sources=sources;job_length=n;
        // Collision with an in-flight exact hit takes the ordinary uncached
        // draw. Do not block the game or change an array the worker may read.
        if(slot&&slot->count&&h2_held1248(slot->last1248))slot=NULL;
        if(slot){slot->count=0;slot->order=NULL;}
        map_record(slot,indices,count,base,n,sources,local_ids);
        const uint16_t *pending_ids=local_ids;
        if(slot&&slot->count==count&&slot->parts.count&&slot->unique==n){
            job_sources=slot->from;
            packed_pieces=&slot->parts;
            pending_ids=slot->local;
        }
        if(h2_defer_draw(primitive,port_draw_vertices,n,pending_ids,count,produce_task,NULL)){
            port_stream_reused+=later;
            packed_pieces=NULL;
            return 0;
        }
        packed_pieces=NULL;
        job_sources=sources;
        h2_save_order(fallback?fallback:slot,n,count,sources,local_ids);
    }
    // Blocks and partial groups keep the same lanes as the serial routine.
    {
        static unsigned v[6],commands[6],samples;
        unsigned bucket=!h2_scale_ok?0:!indices?1:!dense?2:n<4?3:n>1536||count>4096?4:5;
        v[bucket]+=n;++commands[bucket];
        if(++samples==8192){
            fprintf(stderr,"H2BYPASS vertices and calls scale,linear,sparse,tiny,oversize,other");
            for(unsigned b=0;b<6;++b){
                fprintf(stderr," %u/%u",v[b],commands[b]);
                v[b]=commands[b]=0;
            }
            fprintf(stderr,"\n");samples=0;
        }
    }
sync_now:;
    unsigned remote=n<96?0:(n/2)&~(PORT_PROGRAM_BLOCK-1);
    if(remote){
        assignments=remote;
        sem_post(&batch_ready);
    }
    compute_vertices(remote,n);
    if(remote)wait_batch(&batch_done);
    if((split_draws<128 || (split_draws&4095)==0)){
        for(unsigned j=0;j<n;j+=PORT_PROGRAM_BLOCK){
            unsigned len=n-j>PORT_PROGRAM_BLOCK?PORT_PROGRAM_BLOCK:n-j;
            struct port_vertex_out trial[PORT_PROGRAM_BLOCK];
            for(unsigned k=0;k<len;k++)trial[k]=port_draw_vertices[positions[j+k]];
            port_stream_rows_run(positions+j,sources+j,len);
            for(unsigned k=0;k<len;k++){
                split_checks++;
                if(memcmp(&trial[k],&port_draw_vertices[positions[j+k]],sizeof(*trial))){
                    split_enabled=0;
                    if(!split_failed++)fprintf(stderr,"H2SPLIT difference at %u, restoring serial vertex loop\n",j+k);
                }
            }
        }
    }
    for(UINT k=0;!dense&&k<later;k++){
        UINT i=port_stream_later[k];
        port_draw_vertices[i]=port_draw_vertices[port_stream_places[indices[i]]];
    }
    split_rows+=n;split_remote+=remote;
    port_stream_reused+=later;
    if((++split_draws&8191u)==0)
        fprintf(stderr,"H2SPLIT draws %u unique %u worker %u checked %u different %u\n",split_draws,split_rows,split_remote,split_checks,split_failed);
    return dense?n:count;
}

/* lane 7's round 348: whether every vertex a draw names lies in the
   console's memory (port_stream_plan's last vertex). A vertex past it is
   memory the host does not have, and reading it would end the game. The
   indices are looked through only where the largest a word can hold would
   pass the end, which takes vertices near the end of the memory */
static int port_stream_all_within(UINT count, UINT start, WORD const *indices)
{
	UINT i, most = 0;
	if (!indices)
		return (unsigned long long)start + count - 1 <= port_stream_last;
	if ((unsigned long long)port_graphics.index_base + 0xffffu <= port_stream_last)
		return 1;
	for (i = 0; i < count; i++)
		if (indices[i] > most)
			most = indices[i];
	return (unsigned long long)port_graphics.index_base + most <= port_stream_last;
}

extern void h2_draw_quads1242(D3DPRIMITIVETYPE,struct port_vertex_out *,unsigned,const uint16_t *,unsigned);
static inline int quad_ready1311(int mode,unsigned count,unsigned unique,
        struct port_vertex_out *v,struct port_vertex_out *original){
    return mode==D3DPT_QUADLIST && v && v==original &&
           count>4096u && count<=6144u && !(count&3u) && unique && unique<count;
}

/* Only for the synchronous path with vertex reuse already enabled.
 * The same first appearances reach the program in the same lane groups.
 * As on the native path, draw_ids is copied before the command is visible.
 * A software fallback expands the indices backwards in the full region. */
static int dense1242(D3DPRIMITIVETYPE primitive, UINT count, WORD const *indices,
                     int reuse, int passed, int block, int filled) {
    if(!reuse || passed || port_stream_reuse!=1 || port_stream_plan_mode!=1 ||
       !indices || count<=4096 || count>6144 || (count&3) ||
       primitive!=D3DPT_QUADLIST ||
       (block && (block<4 || (block&3) || block>PORT_PROGRAM_BLOCK)) ||
       (filled && port_stream_rows_mode!=1))return 0;
    struct port_vertex_out *saved=port_draw_vertices;
    struct port_vertex_out *dest=h2_vertex_view(count,saved);
    if(!dest)return 0;
    if((UINT)block>count)block=(int)(count&~3u);
    if(block&&!filled)for(int i=0;i<block;i++)
        memcpy(port_stream_lanes[i],port_graphics.vertex_registers,sizeof(port_stream_lanes[i]));
    UINT at[PORT_PROGRAM_BLOCK],from[PORT_PROGRAM_BLOCK],n=0;
    int pending=0;
    port_draw_vertices=dest;
    for(UINT i=0;i<count;i++){
        const WORD k=indices[i];
        if(port_stream_stamps[k]==port_stream_stamp){
            local_ids[i]=(uint16_t)port_stream_places[k];
            continue;
        }
        UINT input=(UINT)k+port_graphics.index_base;
        if(block){
            if(filled)from[pending]=input;
            else port_stream_read_vertex(input,port_stream_lanes[pending]);
            at[pending++]=n;
        }else if(!port_stream_vertex(input,&dest[n])){
            port_draw_vertices=saved;
            port_time_leave();++port_stream_undrawn;
            return 1;
        }
        port_stream_stamps[k]=port_stream_stamp;
        port_stream_places[k]=n;
        local_ids[i]=(uint16_t)n++;
        if(block&&pending==block){
            if(filled)port_stream_rows_run(at,from,pending);
            else port_stream_four(at,pending);
            pending=0;
        }
    }
    if(pending){
        if(filled)port_stream_rows_run(at,from,pending);
        else port_stream_four(at,pending);
    }
    port_draw_vertices=saved;
    static unsigned calls,groups,skipped,checks,scalar,vertices,bucket[3],saved1242[3];
    unsigned band=count<5120?0:count<5712?1:2;
    vertices+=count;
    ++bucket[band];
    saved1242[band]+=count-n;
    ++calls;
    if(!block)++scalar;
    if(n<count){
        ++groups;
        skipped+=count-n;
    }
    if(calls<=64 || !(calls&255u)){
        /* Verify the entire permutation by reconstructing the first
         * appearances, including the backwards CPU expansion rule. */
        static WORD back[SPLIT_MAX];
        unsigned next=0;
        for(UINT i=0;i<count;i++){
            UINT j=local_ids[i];
            if(j>next||j>i||j>=n)abort();
            if(j==next)back[next++]=indices[i];
            if(back[j]!=indices[i])abort();
        }
        if(next!=n)abort();
        ++checks;
    }
    if(calls==1||!(calls&63u))
        fprintf(stderr,"H2IDX1242 %u %u %u %u %u %u %u %u %u %u %u %u\n",calls,groups,skipped,checks,scalar,vertices,bucket[0],bucket[1],bucket[2],saved1242[0],saved1242[1],saved1242[2]);
    port_stream_reused+=count-n;
    port_time_leave();
    port_stream_vertices+=count;
    port_stream_draws++;
    if(n<count)h2_draw_quads1242(primitive,dest,n,local_ids,count);
    else port_target_draw(primitive,dest,count);
    return 1;
}

/* This synchronous indexed quad path expands its first-use list backwards
 * and reads every result again for the software triangle builder. Keep
 * this work in the original cached output, already sized for the whole
 * draw. Preserve the normal stream reservation and all submit decisions. */
static inline struct port_vertex_out *quad_output1309(
        struct port_vertex_out *region,struct port_vertex_out *original,
        unsigned room,unsigned count,int shape,int indexed,int reuse){
    if(!region || !original || region==original || !indexed || !reuse ||
       shape!=D3DPT_QUADLIST || count<=4096u || count>6144u ||
       count>room || (count&3u)) return region;
    return original;
}

/* The helper threads take at most 1,536 different vertices and 4,096 indices
   at once (h2_defer_draw). A larger mesh goes to them in pieces, each a draw
   of its own; the city behind the main menu is made of such. Where an index
   list is cut is found once. */
static void port_stream_draw(D3DPRIMITIVETYPE primitive, UINT count, UINT start, WORD const *indices);
static int draw_in_pieces(D3DPRIMITIVETYPE primitive, UINT count, WORD const *indices)
{
	enum { MOST = 1536, LONGEST = 4096, PIECES = 24 };
	static struct { unsigned long long digest; UINT count, shared; unsigned pieces; unsigned short length[PIECES]; } known[128], *mesh;
	static int inside;
	UINT const shared = primitive == D3DPT_TRIANGLESTRIP ? 2 : 0, step = shared ? 2 : 3;
	UINT at, i, n;
	unsigned k;
	if (inside || !indices || count <= MOST || (primitive != D3DPT_TRIANGLESTRIP && primitive != D3DPT_TRIANGLELIST))
		return 0;
	unsigned long long const whole = h2_indices_digest;
	mesh = &known[(unsigned)(whole >> 32) % 128];
	if (!whole || mesh->digest != whole || mesh->count != count || mesh->shared != shared)
	{
		mesh->digest = whole;
		mesh->count = count;
		mesh->shared = shared;
		mesh->pieces = 0;
		for (at = 0; at + shared < count && mesh->pieces < PIECES; at += i - shared)
		{
			if (++port_stream_stamp == 0)
			{
				memset(port_stream_stamps, 0, sizeof(port_stream_stamps));
				port_stream_stamp = 1;
			}
			/* (whole triangles; a strip's pieces begin at an even place, so that each triangle keeps its side) */
			for (i = n = 0; at + i < count && i + step <= LONGEST && n + step <= MOST; i += step)
				for (k = 0; k < step && at + i + k < count; k++)
					if (port_stream_stamps[indices[at + i + k]] != port_stream_stamp)
					{
						port_stream_stamps[indices[at + i + k]] = port_stream_stamp;
						n++;
					}
			if (at + i > count)
				i = count - at;
			mesh->length[mesh->pieces++] = (unsigned short)i;
		}
		if (at + shared < count)
			mesh->pieces = 0;   /* too long: as before */
	}
	if (mesh->pieces < 2)
		return 0;
	inside = 1;
	for (k = 0, at = 0; k < mesh->pieces; at += mesh->length[k++] - shared)
	{
		if (whole)
			h2_indices_digest = (whole ^ ((unsigned long long)at << 32 | mesh->length[k])) * 0x9e3779b185ebca87ull | 1;
		port_stream_draw(primitive, mesh->length[k], 0, indices + at);
	}
	h2_indices_digest = whole;
	inside = 0;
	return 1;
}

/* The box around a draw's positions; 0 where they are in no form that is looked at here. */
static int stream_box(UINT count, UINT start, WORD const *indices, float side[3][2])
{
	struct port_stream_read const *read = port_stream_reads;
	UINT const base = indices ? port_graphics.index_base : start;
	float32x4_t low, high;
	UINT i;
	int k;
	if (!port_stream_read_count || read->reg || read->count != 3)
		return 0;
	if (read->type == 2)
	{
		low = vdupq_n_f32(3.4e38f), high = vdupq_n_f32(-3.4e38f);
		for (i = 0; i < count; i++)
		{
			float const *p = (float const *)(void const *)(read->first + (size_t)(base + (indices ? indices[i] : i)) * read->stride);
			float32x4_t const v = vcombine_f32(vld1_f32(p), vld1_dup_f32(p + 2));
			low = vminq_f32(low, v), high = vmaxq_f32(high, v);
		}
	}
	else if (read->type == 1)
	{
		int16x4_t least = vdup_n_s16(32767), most = vdup_n_s16(-32768);
		for (i = 0; i < count; i++)
		{
			int16_t const *p = (int16_t const *)(void const *)(read->first + (size_t)(base + (indices ? indices[i] : i)) * read->stride);
			int16x4_t const v = vld1_lane_s16(p + 2, vld1_lane_s16(p + 1, vld1_dup_s16(p), 1), 2);
			least = vmin_s16(least, v), most = vmax_s16(most, v);
		}
		low = signed582(least), high = signed582(most);
	}
	else
		return 0;
	for (k = 0; k < 3; k++)
		side[k][0] = low[k], side[k][1] = high[k];
	return 1;
}

/* Whether a draw is known to be outside the picture (rows.c, h2-box.inc). */
extern unsigned h2_draw_ends(struct port_target const *t);
extern int h2_early_gone(float side[3][2], unsigned ends);
extern int h2_early_known(unsigned mark);
extern void h2_early_over(void);
static int early_out(D3DPRIMITIVETYPE primitive, UINT count, UINT start, WORD const *indices)
{
	static unsigned draws, looked, gone, vertices;
	struct port_target t;
	float side[3][2];
	unsigned mark, ends;
	if (primitive < D3DPT_TRIANGLELIST || port_visibility_serial())
		return 0;
	if (!(++draws % 65536))
	{
		fprintf(stderr, "H2EARLY %u of %u draws over at once, %u vertices, %u looked at\n", gone, draws, vertices, looked);
		draws = looked = gone = vertices = 0;
	}
	/* (without a digest the list's address has to do: then the draw is a new one each time) */
	mark = (h2_indices_digest ? (unsigned)(h2_indices_digest >> 32) : (unsigned)(size_t)indices) * 0x9e3779b1u ^ (start + port_graphics.index_base) * 0x45d9f3bu ^ count * 0xaf723597u ^ (unsigned)(size_t)port_stream_reads[0].first;
	if (!h2_early_known(mark ^ mark >> 13))
		return 0;
	if (!port_target_describe((struct D3DPixelContainer const *)port_graphics.render_target, &t) || !(ends = h2_draw_ends(&t)))
		return 0;
	looked++;
	if (!stream_box(count, start, indices, side) || !h2_early_gone(side, ends))
		return 0;
	gone++;
	vertices += count;
	return 1;
}

static void port_stream_draw(D3DPRIMITIVETYPE primitive, UINT count, UINT start, WORD const *indices)
{
	UINT i, k;
	int reuse, passed;
	port_push_run();
	if (draw_in_pieces(primitive, count, indices))
		return;
	port_graphics.draws++;
	port_graphics.vertices += count;
	if (!count)
		return;
	/* round 371: a draw of a frame left out is passed over here, before
	   its vertices are read; with a program that writes constants they
	   are run (a later draw may read those) and only the drawing is
	   passed over */
	passed = port_frames_fewer && port_target_passed(0);
	if (passed && !port_program_writes_constants())
		return;
	if (!port_program_ready() || !port_inline_table)
	{
		port_stream_undrawn++;
		port_graphics_note("graphics: a draw from vertex streams with no program or attribute table: not drawn");
		return;
	}
	if (!port_draw_room_for(count))
	{
		port_stream_undrawn++;
		return;
	}
	/* round 349: the vertex stage's time */
	port_time_enter(PORT_TIME_VERTEX);
	if (port_stream_reuse < 0)
	{
		char const *asked = getenv("HALO2_PORT_VERTEX_REUSE");
		char const *plan = getenv("HALO2_PORT_VERTEX_PLAN");
		port_stream_reuse = asked && !strcmp(asked, "0") ? 0 : plan && !strcmp(plan, "check") ? 2 : 1;
	}
	/* round 358: the draw's stream reads, once */
	if (port_stream_plan_mode < 0)
	{
		char const *plan = getenv("HALO2_PORT_STREAM_PLAN");
		port_stream_plan_mode = plan && !strcmp(plan, "0") ? 0 : plan && !strcmp(plan, "check") ? 2 : 1;
	}
	if (!port_stream_plan())
	{
		port_time_leave();
		port_stream_undrawn++;
		return;
	}
	if (!port_stream_all_within(count, start, indices))
	{
		port_time_leave();
		port_stream_undrawn++;
		port_stream_note_past_end();
		return;
	}
	reuse = indices && port_stream_reuse && count > 1 && !port_program_writes_constants();
	if (reuse && ++port_stream_stamp == 0)
	{
		/* the stamps came round: every index is unknown again */
		memset(port_stream_stamps, 0, sizeof(port_stream_stamps));
		port_stream_stamp = 1;
	}
	/* round 357: four vertices at once. The vertices to run are gathered
	   four at a time in the draw's order; a reused vertex is copied after
	   all are run (its earlier run may still be gathered), with the
	   reuse's check run then */
	if (count >= 4 && port_program_four_ready() && port_stream_later_room_for(count))
	{
		UINT at[PORT_PROGRAM_BLOCK], from[PORT_PROGRAM_BLOCK], later = 0;
		/* round 365: gathered up to a block of port_program_block_lanes()
		   (PORT_PROGRAM_BLOCK, HALO2_PORT_VERTEX_BLOCK's number up to it,
		   four with 0), no more than the draw has */
		int pending = 0, block = port_program_block_lanes();
		/* round 368: the block's attributes read into the rows */
		int const filled = port_stream_plan_mode == 1 && port_stream_rows_on() && port_program_rows_ready();
		if (filled && reuse!=2 && port_stream_rows_mode==1 && block==PORT_PROGRAM_BLOCK &&
            count<=SPLIT_MAX && count>=4 && !port_program_writes_constants() && h2_native_ready() && h2_parallel_enabled()){
            if(early_out(primitive,count,start,indices)){
                h2_early_over();
                port_time_leave();
                port_stream_vertices+=count;
                port_stream_draws++;
                return;
            }
            struct port_vertex_out *original=port_draw_vertices;
            struct port_vertex_out *region=h2_vertex_view(count,original);
            struct port_vertex_out *result1309=quad_output1309(region,original,port_draw_room,
                count,(int)primitive,indices!=NULL,reuse);
            if(result1309!=region){
                static unsigned changed1309;
                if(++changed1309==1 || !(changed1309&63u))
                    fprintf(stderr,"H2CACHED1309 %u %u %u\n",(unsigned)port_graphics.swaps,changed1309,count);
                region=result1309;
            }
            if(region)port_draw_vertices=region;
            static int indexed=-1;
            if(indexed<0)indexed=getenv("H2_INDEXED")!=NULL;
            int dense=region&&reuse&&indices&&indexed;
            unsigned unique=(!indices && !reuse && indexed && region &&
                h2_linear_job(primitive,count,start))?0:h2_distribute(primitive,count,start,indices,reuse,dense);
            h2_early_over();
            port_draw_vertices=original;
            port_time_leave();
            port_stream_vertices+=count;
            port_stream_draws++;
            if(!unique)return;
            if(dense&&unique<count) {
                // The queue takes an immediate copy of both the converted
                // six-index groups and the CPU vertices. On any rejection
                // the original fallback expands back-to-front, as before.
                if(quad_ready1311(primitive,count,unique,region,original)){
                    static unsigned hits1311;
                    if(++hits1311<=4 || !(hits1311&31u))
                        fprintf(stderr,"H2FAST1311 %u %u %u %u\n",(unsigned)port_graphics.swaps,hits1311,unique,count);
                    h2_draw_quads1242(primitive,region,unique,local_ids,count);
                }else h2_draw_unique(primitive,region,unique,local_ids,count);
            }
            else port_target_draw(primitive,region?region:original,count);
            return;
        }
        if(count>4096&&dense1242(primitive,count,indices,reuse,passed,block,filled))return;
        if ((UINT)block > count)
			block = (int)(count & ~3u);
		/* round 358: the lanes' registers the streams do not give, once a
		   draw (each vertex then reads its attributes over them) */
		if (port_stream_plan_mode && !filled)
			for (k = 0; k < (UINT)block; k++)
				memcpy(port_stream_lanes[k], port_graphics.vertex_registers, sizeof(port_stream_lanes[k]));
		for (i = 0; i < count; i++)
		{
			UINT index = indices ? (UINT)indices[i] + port_graphics.index_base : start + i;
			if (reuse && port_stream_stamps[indices[i]] == port_stream_stamp)
			{
				port_stream_later[later++] = i;
				continue;
			}
			if (filled)
				from[pending] = index;
			else if (port_stream_plan_mode)
			{
				port_stream_read_vertex(index, port_stream_lanes[pending]);
				if (port_stream_plan_mode == 2)
					port_stream_plan_check(index, (float const (*)[4])port_stream_lanes[pending]);
			}
			else if (!port_stream_registers(index, port_stream_lanes[pending]))
			{
				if (pending)
					port_stream_four(at, pending);
				port_time_leave();
				port_stream_undrawn++;
				return;
			}
			at[pending++] = i;
			if (reuse)
			{
				port_stream_stamps[indices[i]] = port_stream_stamp;
				port_stream_places[indices[i]] = i;
			}
			if (pending == block)
			{
				if (filled)
					port_stream_rows_run(at, from, block);
				else
					port_stream_four(at, block);
				pending = 0;
			}
		}
		if (pending && filled)
			port_stream_rows_run(at, from, pending);
		else if (pending)
			port_stream_four(at, pending);
		for (k = 0; k < later; k++)
		{
			struct port_vertex_out const *earlier;
			i = port_stream_later[k];
			earlier = &port_draw_vertices[port_stream_places[indices[i]]];
			port_stream_reused++;
			if (port_stream_reuse == 2)
			{
				/* the check: run it again by itself, and compare */
				if (!port_stream_vertex((UINT)indices[i] + port_graphics.index_base, &port_draw_vertices[i]))
				{
					port_time_leave();
					port_stream_undrawn++;
					return;
				}
				port_stream_reuse_checked++;
				if (memcmp(earlier, &port_draw_vertices[i], sizeof(*earlier)) != 0)
				{
					port_stream_reuse_different++;
					port_graphics_note("graphics: vertex reuse check: a vertex of an index run twice in a draw "
						"differed");
				}
			}
			memcpy(&port_draw_vertices[i], earlier, sizeof(*earlier));
		}
		port_time_leave();
		port_stream_vertices += count;
		port_stream_draws++;
		if (!passed)
			port_target_draw(primitive, port_draw_vertices, count);
		return;
	}
    if(count>4096&&dense1242(primitive,count,indices,reuse,passed,0,0))return;
	for (i = 0; i < count; i++)
	{
		UINT index = indices ? (UINT)indices[i] + port_graphics.index_base : start + i;
		if (reuse && port_stream_stamps[indices[i]] == port_stream_stamp)
		{
			struct port_vertex_out const *earlier = &port_draw_vertices[port_stream_places[indices[i]]];
			port_stream_reused++;
			if (port_stream_reuse == 2)
			{
				/* the check: run it again, and compare */
				if (!port_stream_vertex(index, &port_draw_vertices[i]))
				{
					port_time_leave();
					port_stream_undrawn++;
					return;
				}
				port_stream_reuse_checked++;
				if (memcmp(earlier, &port_draw_vertices[i], sizeof(*earlier)) != 0)
				{
					port_stream_reuse_different++;
					port_graphics_note("graphics: vertex reuse check: a vertex of an index run twice in a draw "
						"differed");
				}
			}
			memcpy(&port_draw_vertices[i], earlier, sizeof(*earlier));
			continue;
		}
		if (!port_stream_vertex(index, &port_draw_vertices[i]))
		{
			port_time_leave();
			port_stream_undrawn++;
			return;
		}
		if (reuse)
		{
			port_stream_stamps[indices[i]] = port_stream_stamp;
			port_stream_places[indices[i]] = i;
		}
	}
	port_time_leave();
	port_stream_vertices += count;
	port_stream_draws++;
	if (!passed)
		port_target_draw(primitive, port_draw_vertices, count);
}

PORT_GFX_EXPORT(D3DDevice_DrawVertices, "_D3DDevice_DrawVertices@12");
void WINAPI port_D3DDevice_DrawVertices(D3DPRIMITIVETYPE primitive, UINT start, UINT count)
{
	port_stream_draw(primitive, count, start, NULL);
}

PORT_GFX_EXPORT(D3DDevice_DrawIndexedVertices, "_D3DDevice_DrawIndexedVertices@12");
void WINAPI port_D3DDevice_DrawIndexedVertices(D3DPRIMITIVETYPE primitive, UINT count, void const *indices)
{
	if (!indices)
	{
		port_stream_undrawn++;
		return;
	}
	port_stream_draw(primitive, count, 0, (WORD const *)indices);
}

void port_stream_counts(unsigned long *drawn, unsigned long *vertices, unsigned long *undrawn)
{
	*drawn = port_stream_draws;
	*vertices = port_stream_vertices;
	*undrawn = port_stream_undrawn;
}

/* Whether the index lists of one visible part can go as one draw of up to MOST
   indices (device.c): each vertex is run once a draw, so none may depend on
   the vertices before it. */
int port_draw_can_group(unsigned most)
{
	return port_stream_reuse == 1 && port_stream_plan_mode == 1 && port_inline_table && port_program_ready() &&
		!port_program_writes_constants() && !port_visibility_serial() && port_draw_room >= most;
}
