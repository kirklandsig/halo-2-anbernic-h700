/* port/graphics/graphics_program.c: the vertex stage, on the host's
   processor: the graphics unit's vertex programs, which the game loads
   itself (D3DDevice_LoadVertexShaderProgram: function_1c590 loads its
   built-in program, g_43f2b0, or a shader tag's), run one vertex at a time
   with the vertex registers as inputs and the constants the game sets
   (D3DDevice_SetVertexShaderConstant and its forms). The result of each
   vertex is its place in the window and its colour, which the device's
   drawing (graphics_draw.c) hands to the rasteriser of the backend that
   is on. A later step translates the programs for the host device
   instead; this file stays as the reference it is checked against.

   What the game's code shows:
   - A program is a word followed by instructions of four words each:
     function_1c2e0 gives the count as the program's bytes over 16
     (g_4670ec: 0x154 bytes, a header word and 21 instructions), and the
     header word holds that count in its bits 16 to 23 (g_43f2b0 starts
     with 0x00152078).
   - The constants are 192 four-float registers, the game's addresses -96
     to 95 (function_12fa0 writes twelve at -96; function_35b90 five at
     81). function_12fa0's registers -86 and -85 are the window's scale
     and offset (half the width and minus half the height, 16777215 for
     the depth; the centre plus 0.5): g_43f2b0's last instructions
     multiply the position by -86, by the reciprocal of its w, and add
     -85, so a program's position output is already in the window, its
     depth in 24-bit steps.
   - Immediate drawing writes input registers: 0 the position, 3 a
     texture coordinate, 9 a colour (function_363a0), and the colour is
     read back by the program as one input (g_43f2b0 moves input 9 to the
     first colour output).

   The instructions' fields follow the public, open-source descriptions of
   the graphics unit's vertex programs, said here in the port's own words
   (and they decode g_43f2b0 into a program that does exactly what
   function_35b90's and function_12fa0's constants are made for): in the
   second word, the scalar operation (bits 25 to 27), the vector operation
   (21 to 24), the constant (13 to 20, 96 being the game's address 0), the
   input register (9 to 12), then operand A's negation and swizzle (8, and
   two bits each from 6 down to 0); in the third word, A's temporary
   register (28 to 31) and source kind (26, 27: 1 a temporary, 2 an
   input, 3 a constant), B's negation (25), swizzle (17 to 24), temporary
   (13 to 16) and kind (11, 12), C's negation (10), swizzle (2 to 9) and
   the high two bits of its temporary (0, 1); in the fourth word, the low
   two bits of C's temporary (30, 31), C's kind (28, 29), the vector
   result's mask for a temporary (24 to 27), that temporary (20 to 23), the
   scalar result's mask for a temporary (16 to 19), the mask for an output
   (12 to 15), whether that output is an output register or a constant
   (11), its address (3 to 10), whether it takes the scalar result (2),
   whether the constant is indexed by the address register (1) and the
   last instruction (0). A mask's bits are x (8), y, z and w (1). Temporary
   12 is the position output itself. When both results go to temporaries
   the scalar one goes to temporary 1.

   Round 352: an instruction's fields are taken out of its words once,
   the first time it runs after it was loaded (port_program_decode), and
   each vertex then runs the decoded instructions through the same
   single-precision steps in the same order as the words' own
   interpreter, which stays as the reference (port_program_run_words).
   HALO2_PORT_VERTEX_PLAN chooses: unset or 1 the decoded instructions, 0
   the words' interpreter alone, "check" both at every vertex, their
   results compared bit for bit (a program that writes a constant runs
   once, decoded: running it twice would write the constant twice), the
   vertices that differed counted and noted.

   Round 357: a draw from the vertex streams runs its vertices four at
   once (port_program_run_four, one vertex a lane of the host's four-wide
   float registers), each lane the same steps in the same order as one
   vertex alone; HALO2_PORT_VERTEX_FOUR=0 runs one at a time.

   Round 358: the four-lane run does its scalar operations 1 to 4 on all
   four lanes at once (port_four_scalar_wide), with the same bits;
   HALO2_PORT_VERTEX_WIDE=0 does them lane by lane as before.

   Round 368: a block of 16 vertices can come with its inputs already in
   the rows (port_program_fill gives the rows, port_program_run_filled
   runs them; the drawing reads the streams straight into them), a part
   of a temporary or an output gets its starting value only when the
   program reads it before writing it, and a program gets code of its own
   (vertex-code.h), the same operations in the same order as the loops over
   the rows. HALO2_PORT_VERTEX_CODE chooses: unset or 1 so, 0 the loops,
   "check" both, compared bit for bit. */

#define _GNU_SOURCE
#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#define SIMDE_ENABLE_NATIVE_ALIASES
#include <simde/x86/sse2.h>
#include <math.h>

#ifdef H2_REFERENCE
static inline __m128 h2_reference_div(__m128 a,__m128 b){
    float x[4],y[4];
    _mm_storeu_ps(x,a);_mm_storeu_ps(y,b);
    for(int i=0;i<4;i++)x[i]=x[i]/y[i];
    return _mm_loadu_ps(x);
}
static inline __m128 h2_reference_sqrt(__m128 a){
    float x[4];
    _mm_storeu_ps(x,a);
    for(int i=0;i<4;i++)x[i]=sqrtf(x[i]);
    return _mm_loadu_ps(x);
}
#undef _mm_div_ps
#undef _mm_sqrt_ps
#define _mm_div_ps h2_reference_div
#define _mm_sqrt_ps h2_reference_sqrt
#endif


#include "graphics.h"
static float port_fog_end(float fog)
{
	return fog - fog == 0.0f ? fog : fog > 0.0f ? 1.0f : 0.0f;
}

static __m128 port_fog_ends(__m128 fog)
{
	__m128 zero = _mm_setzero_ps(), finite = _mm_cmpeq_ps(_mm_sub_ps(fog, fog), zero);
	return _mm_or_ps(_mm_and_ps(finite, fog), _mm_andnot_ps(finite, _mm_and_ps(_mm_cmpgt_ps(fog, zero), _mm_set1_ps(1.0f))));
}

/* the program memory: 136 instructions (the public descriptions' size;
   the game's programs are loaded at address 0, function_1c590) */
#define PORT_PROGRAM_SLOTS 136
static DWORD port_program_memory[PORT_PROGRAM_SLOTS][4];
static int literal_current=-2;
static DWORD port_program_loaded;     /* instructions loaded so far (the highest end) */
static DWORD port_program_start;      /* where the selected program starts */
static unsigned long port_program_runs, port_program_faults;

/* round 352: the instructions decoded, a slot each, valid until a program
   is loaded over the slot */
struct port_program_operand
{
	unsigned char kind;              /* 1 a temporary, 2 the input register, 3 the constant, else none */
	unsigned char temporary;
	unsigned char negate;
	unsigned char swizzle[4];        /* the part each of x, y, z and w reads */
};
struct port_program_step
{
	struct port_program_operand a, b, c;
	unsigned char scalar_op, vector_op, input;
	unsigned char vector_mask, result_temporary, scalar_mask, output_mask;
	unsigned char output_is_register, output_from_scalar, indexed, last;
	unsigned char reads;             /* the operands its operations read: A 1, B 2, C 4 */
	unsigned char position;          /* whether it reads or writes temporary 12, the position */
	DWORD output_address;
	long constant_index;
};
static struct port_program_step port_program_steps[PORT_PROGRAM_SLOTS];
static unsigned char port_program_decoded[PORT_PROGRAM_SLOTS];
/* whether the program at a start writes a constant (-1: not yet known;
   known for port_program_pure_at's start alone) */
static int port_program_writes_constant = -1;
static DWORD port_program_pure_at;
/* round 357: whether the program at a start runs four vertices at once
   (-1: not yet known; known for port_program_four_at's start alone), and
   the input registers it reads */
static int port_program_four = -1;
static DWORD port_program_four_at, port_program_four_inputs;
/* round 368: its steps, from its start to its last */
static DWORD port_program_four_steps;
/* round 358: the temporaries the program at port_program_four_at reads
   (an operand of a temporary its operations read) */
static DWORD port_program_four_temporaries;
static unsigned long port_program_four_runs, port_program_four_lanes;
/* round 365: the blocks of up to four groups of four lanes run */
static unsigned long port_program_blocks;
/* round 358: whether the four-lane run does scalar operations 1 to 4 on
   all lanes at once (HALO2_PORT_VERTEX_WIDE=0: lane by lane, as round 357
   did), and the scalar steps it ran each way */
static int port_program_wide = 1;
static unsigned long port_program_wide_steps, port_program_lane_steps;
/* round 366: the block runner's plan in rows (port_program_plan_rows):
   its steps (-1: no plan), the start it is of, and whether the program
   writes the fog output and the point size output; HALO2_PORT_VERTEX_ROWS:
   1 the rows (the default), 0 round 365's runner, -1 not read yet; and
   the blocks each ran */
static int port_row_count = -1;
static DWORD port_row_at;
static int port_program_rows = -1;
static unsigned long port_program_row_blocks, port_program_group_blocks, port_program_row_plans;
/* HALO2_PORT_VERTEX_PLAN: 1 decoded (the default), 0 the words, 2 check;
   -1 not read yet */
static int port_program_mode = -1;
static unsigned long port_program_checked, port_program_different;

void port_program_load(DWORD const *program, DWORD address)
{
	DWORD count, i;
	if (!program)
		return;
	count = (program[0] >> 16) & 0xffu;
	if (address >= PORT_PROGRAM_SLOTS)
		return;
	if (count > PORT_PROGRAM_SLOTS - address)
	{
		port_graphics_note("graphics: a vertex program longer than the program memory was cut");
		count = PORT_PROGRAM_SLOTS - address;
	}
    if(address==port_program_start && address+count<=port_program_loaded &&
       !memcmp(port_program_memory+address,program+1,count*sizeof(*port_program_memory)))return;
    literal_current=-2;
	for (i = 0; i < count; i++)
	{
		memcpy(port_program_memory[address + i], program + 1 + 4 * i, 4 * sizeof(DWORD));
		port_program_decoded[address + i] = 0;
	}
	port_program_writes_constant = -1;
	port_program_four = -1;
	port_row_count = -1;
	if (address + count > port_program_loaded)
		port_program_loaded = address + count;
	port_program_start = address;
}

void port_program_select(DWORD address)
{
	address = address < PORT_PROGRAM_SLOTS ? address : 0;
    if(address!=port_program_start)literal_current=-2;
	port_program_start = address;
	if (port_program_start != port_program_pure_at)
		port_program_writes_constant = -1;
	if (port_program_start != port_program_four_at)
		port_program_four = -1;
}

int port_program_ready(void)
{
	return port_program_loaded > port_program_start;
}

void port_program_counts(unsigned long *runs, unsigned long *faults)
{
	*runs = port_program_runs;
	*faults = port_program_faults;
}

static DWORD port_field(DWORD word, int bit, int bits)
{
	return (word >> bit) & ((1u << bits) - 1u);
}

/* an operand: its kind's register (a temporary, the instruction's input
   register or its constant), swizzled, negated */
static void port_operand(float out[4], DWORD kind, DWORD temporary, DWORD swizzle, DWORD negate,
	float const temporaries[16][4], float const *input, float const *constant)
{
	float const *source;
	float value[4];
	int i;
	switch (kind)
	{
	case 1: source = temporaries[temporary & 15]; break;
	case 2: source = input; break;
	case 3: source = constant; break;
	default: source = NULL; break;
	}
	for (i = 0; i < 4; i++)
		value[i] = source ? source[(swizzle >> (6 - 2 * i)) & 3] : 0.0f;
	for (i = 0; i < 4; i++)
		out[i] = negate ? -value[i] : value[i];
}

static void port_write(float destination[4], float const value[4], DWORD mask)
{
	int i;
	for (i = 0; i < 4; i++)
		if (mask & (8u >> i))
			destination[i] = value[i];
}

/* the clamped reciprocal: the reciprocal kept within the range the public
   descriptions give (about 5.42e-20 to 1.88e19 in size, its sign kept) */
static float port_rcc(float x)
{
	float r = 1.0f / x;
	float size = fabsf(r);
	if (size < 5.42101e-20f)
		size = 5.42101e-20f;
	else if (size > 1.884467e19f)
		size = 1.884467e19f;
	return r < 0.0f ? -size : size;
}

/* the words' interpreter (the reference): decodes every field of every
   instruction at every vertex */
static void port_program_outputs(float const outputs[16][4], int fog_written, int size_written,
	struct port_vertex_out *out);

static int port_program_run_words(float const inputs[PORT_VERTEX_REGISTERS][4], struct port_vertex_out *out,
	int *fog_out)
{
	float temporaries[16][4];
	float outputs[16][4];
	float address = 0.0f;
	DWORD pc = port_program_start, steps = 0;
	int i, fog_written = 0, size_written = 0;
	memset(temporaries, 0, sizeof(temporaries));
	for (i = 0; i < 16; i++)
	{
		outputs[i][0] = outputs[i][1] = outputs[i][2] = 0.0f;
		outputs[i][3] = 1.0f;
	}
	while (pc < port_program_loaded && steps++ < PORT_PROGRAM_SLOTS)
	{
		DWORD const *word = port_program_memory[pc];
		DWORD scalar_op = port_field(word[1], 25, 3), vector_op = port_field(word[1], 21, 4);
		long constant_index = (long)port_field(word[1], 13, 8);
		DWORD input = port_field(word[1], 9, 4);
		DWORD c_temporary = (port_field(word[2], 0, 2) << 2) | port_field(word[3], 30, 2);
		DWORD vector_mask = port_field(word[3], 24, 4), result_temporary = port_field(word[3], 20, 4);
		DWORD scalar_mask = port_field(word[3], 16, 4), output_mask = port_field(word[3], 12, 4);
		DWORD output_is_register = port_field(word[3], 11, 1), output_address = port_field(word[3], 3, 8);
		DWORD output_from_scalar = port_field(word[3], 2, 1), indexed = port_field(word[3], 1, 1);
		float a[4], b[4], c[4], vector[4], scalar[4], s;
		float const *constant;
		/* temporary 12 is the position output */
		memcpy(temporaries[12], outputs[0], sizeof(outputs[0]));
		if (indexed)
			constant_index += (long)port_floorf(address);
		constant = constant_index >= 0 && constant_index < PORT_VERTEX_CONSTANTS ?
			port_graphics.vertex_constants[constant_index] : NULL;
		{
			static float const zero[4];
			if (!constant)
				constant = zero;
		}
		port_operand(a, port_field(word[2], 26, 2), port_field(word[2], 28, 4),
			(port_field(word[1], 6, 2) << 6) | (port_field(word[1], 4, 2) << 4) | (port_field(word[1], 2, 2) << 2) |
			port_field(word[1], 0, 2), port_field(word[1], 8, 1), temporaries, inputs[input & 15],
			constant);
		port_operand(b, port_field(word[2], 11, 2), port_field(word[2], 13, 4), port_field(word[2], 17, 8),
			port_field(word[2], 25, 1), temporaries, inputs[input & 15], constant);
		port_operand(c, port_field(word[3], 28, 2), c_temporary, port_field(word[2], 2, 8),
			port_field(word[2], 10, 1), temporaries, inputs[input & 15], constant);
		memset(vector, 0, sizeof(vector));
		switch (vector_op)
		{
		case 0: break;                                     /* none */
		case 1: memcpy(vector, a, sizeof(vector)); break;  /* move */
		case 2: for (i = 0; i < 4; i++) vector[i] = a[i] * b[i]; break;
		case 3: for (i = 0; i < 4; i++) vector[i] = a[i] + c[i]; break;
		case 4: for (i = 0; i < 4; i++) vector[i] = a[i] * b[i] + c[i]; break;
		case 5: vector[0] = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
			vector[1] = vector[2] = vector[3] = vector[0]; break;
		case 6: vector[0] = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + b[3];
			vector[1] = vector[2] = vector[3] = vector[0]; break;
		case 7: vector[0] = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
			vector[1] = vector[2] = vector[3] = vector[0]; break;
		case 8: vector[0] = 1.0f; vector[1] = a[1] * b[1]; vector[2] = a[2]; vector[3] = b[3]; break;
		case 9: for (i = 0; i < 4; i++) vector[i] = a[i] < b[i] ? a[i] : b[i]; break;
		case 10: for (i = 0; i < 4; i++) vector[i] = a[i] >= b[i] ? a[i] : b[i]; break;
		case 11: for (i = 0; i < 4; i++) vector[i] = a[i] < b[i] ? 1.0f : 0.0f; break;
		case 12: for (i = 0; i < 4; i++) vector[i] = a[i] >= b[i] ? 1.0f : 0.0f; break;
		case 13: address = a[0]; break;                    /* the address register */
		default:
			port_program_faults++;
			port_graphics_note("graphics: a vertex program operation the vertex stage does not know was skipped");
			break;
		}
		s = c[0];
		switch (scalar_op)
		{
		case 0: break;
		case 1: memcpy(scalar, c, sizeof(scalar)); break;
		case 2: scalar[0] = scalar[1] = scalar[2] = scalar[3] = 1.0f / s; break;
		case 3: scalar[0] = scalar[1] = scalar[2] = scalar[3] = port_rcc(s); break;
		case 4: scalar[0] = scalar[1] = scalar[2] = scalar[3] = 1.0f / sqrtf(fabsf(s)); break;
		case 5:
			scalar[0] = exp2f(port_floorf(s));
			scalar[1] = s - port_floorf(s);
			scalar[2] = exp2f(s);
			scalar[3] = 1.0f;
			break;
		case 6:
			if (s == 0.0f)
			{
				scalar[0] = scalar[2] = -INFINITY;
				scalar[1] = 1.0f;
			}
			else
			{
				float e = port_floorf(log2f(fabsf(s)));
				scalar[0] = e;
				scalar[1] = fabsf(s) / exp2f(e);
				scalar[2] = log2f(fabsf(s));
			}
			scalar[3] = 1.0f;
			break;
		case 7:
		{
			float power = c[3] < -127.9961f ? -127.9961f : c[3] > 127.9961f ? 127.9961f : c[3];
			scalar[0] = scalar[3] = 1.0f;
			scalar[1] = c[0] > 0.0f ? c[0] : 0.0f;
			scalar[2] = c[0] > 0.0f && c[1] > 0.0f ? powf(c[1], power) : 0.0f;
			break;
		}
		}
		if (scalar_op == 0)
			memset(scalar, 0, sizeof(scalar));
		/* the results: the vector one to its temporary, the scalar one to
		   its own, or to temporary 1 whenever the instruction has a vector
		   operation too, even one that writes only an output: the game's
		   own programs read it there (the window transform at the end of
		   the title scene's programs pairs the reciprocal of w with a
		   multiply into a texture output, and its last instruction reads
		   the reciprocal from temporary 1's w); one of them to an output
		   or a constant */
		if (vector_op && vector_op != 13 && vector_mask)
			port_write(temporaries[result_temporary], vector, vector_mask);
		if (scalar_op && scalar_mask)
			port_write(temporaries[vector_op ? 1 : result_temporary], scalar, scalar_mask);
		if (output_mask && (output_from_scalar ? scalar_op != 0 : vector_op != 0))
		{
			float const *value = output_from_scalar ? scalar : vector;
			if (output_is_register)
			{
				port_write(outputs[output_address & 15], value, output_mask);
				/* output 5 is the fog output, 6 the point size */
				if ((output_address & 15) == 5)
					fog_written = 1;
				if ((output_address & 15) == 6)
					size_written = 1;
			}
			else if (output_address < PORT_VERTEX_CONSTANTS)
				port_write(port_graphics.vertex_constants[output_address], value, output_mask);
		}
		/* a write to temporary 12 is a write to the position */
		if ((vector_op && vector_op != 13 && vector_mask && result_temporary == 12) ||
			(scalar_op && scalar_mask && !(vector_op && vector_mask) && result_temporary == 12))
			memcpy(outputs[0], temporaries[12], sizeof(outputs[0]));
		if (word[3] & 1)
			break;
		pc++;
	}
	port_program_outputs((float const (*)[4])outputs, fog_written, size_written, out);
	*fog_out = fog_written;
	return 1;
}

/* the result of each vertex from its outputs */
static void port_program_outputs(float const outputs[16][4], int fog_written, int size_written,
	struct port_vertex_out *out)
{
	int i;
	out->x = outputs[0][0];
	out->y = outputs[0][1];
	out->z = outputs[0][2];
	out->w = outputs[0][3];
	for (i = 0; i < 4; i++)
		out->color[i] = outputs[3][i] < 0.0f ? 0.0f : outputs[3][i] > 1.0f ? 1.0f : outputs[3][i];
	for (i = 0; i < 4; i++)
		out->specular[i] = outputs[4][i] < 0.0f ? 0.0f : outputs[4][i] > 1.0f ? 1.0f : outputs[4][i];
	/* the texture coordinates: outputs 9 to 12 for stages 0 to 3 */
	for (i = 0; i < 16; i++)
		out->texture[i / 4][i % 4] = outputs[9 + i / 4][i % 4];
	/* the fog factor: output 5's first part (the outputs in the order the
	   game's programs and the public descriptions of the vertex programs
	   give: the position 0, the two colours 3 and 4, the fog 5, the
	   texture coordinates 9 to 12). A program that wrote none leaves the
	   pixel as it is: a factor of 1 (the port's choice), counted */
	out->fog = fog_written ? port_fog_end(outputs[5][0]) : 1.0f;
	/* a point's size: output 6's first part (the point size output, in
	   the public descriptions' order; the weather's points pass their
	   size to the program in the position's fourth part,
	   unknown_02b400.cpp), in pixels; a program that writes none draws a
	   point one pixel square (the port's choice: the game names no point
	   size state) */
	out->point_size = size_written ? outputs[6][0] : 1.0f;
}

/* round 352: an instruction's fields, once */
static void port_program_decode(DWORD pc)
{
	DWORD const *word = port_program_memory[pc];
	struct port_program_step *step = &port_program_steps[pc];
	DWORD a_swizzle = (port_field(word[1], 6, 2) << 6) | (port_field(word[1], 4, 2) << 4) |
		(port_field(word[1], 2, 2) << 2) | port_field(word[1], 0, 2);
	DWORD b_swizzle = port_field(word[2], 17, 8), c_swizzle = port_field(word[2], 2, 8);
	int i;
	memset(step, 0, sizeof(*step));
	step->scalar_op = (unsigned char)port_field(word[1], 25, 3);
	step->vector_op = (unsigned char)port_field(word[1], 21, 4);
	step->constant_index = (long)port_field(word[1], 13, 8);
	step->input = (unsigned char)port_field(word[1], 9, 4);
	step->a.kind = (unsigned char)port_field(word[2], 26, 2);
	step->a.temporary = (unsigned char)port_field(word[2], 28, 4);
	step->a.negate = (unsigned char)port_field(word[1], 8, 1);
	step->b.kind = (unsigned char)port_field(word[2], 11, 2);
	step->b.temporary = (unsigned char)port_field(word[2], 13, 4);
	step->b.negate = (unsigned char)port_field(word[2], 25, 1);
	step->c.kind = (unsigned char)port_field(word[3], 28, 2);
	step->c.temporary = (unsigned char)((port_field(word[2], 0, 2) << 2) | port_field(word[3], 30, 2));
	step->c.negate = (unsigned char)port_field(word[2], 10, 1);
	for (i = 0; i < 4; i++)
	{
		step->a.swizzle[i] = (unsigned char)((a_swizzle >> (6 - 2 * i)) & 3);
		step->b.swizzle[i] = (unsigned char)((b_swizzle >> (6 - 2 * i)) & 3);
		step->c.swizzle[i] = (unsigned char)((c_swizzle >> (6 - 2 * i)) & 3);
	}
	step->vector_mask = (unsigned char)port_field(word[3], 24, 4);
	step->result_temporary = (unsigned char)port_field(word[3], 20, 4);
	step->scalar_mask = (unsigned char)port_field(word[3], 16, 4);
	step->output_mask = (unsigned char)port_field(word[3], 12, 4);
	step->output_is_register = (unsigned char)port_field(word[3], 11, 1);
	step->output_address = port_field(word[3], 3, 8);
	step->output_from_scalar = (unsigned char)port_field(word[3], 2, 1);
	step->indexed = (unsigned char)port_field(word[3], 1, 1);
	step->last = (unsigned char)(word[3] & 1);
	/* the operands the operations read: the vector operation's (none
	   for 0; A for the move and the address; A and C for the add; all
	   three for the multiply-add; A and B for the others, and an
	   operation not known reads none), the scalar operation's C */
	switch (step->vector_op)
	{
	case 0: break;
	case 1: case 13: step->reads |= 1; break;
	case 3: step->reads |= 1 | 4; break;
	case 4: step->reads |= 1 | 2 | 4; break;
	default:
		if (step->vector_op <= 12)
			step->reads |= 1 | 2;
		break;
	}
	if (step->scalar_op)
		step->reads |= 4;
	/* temporary 12 mirrors the position (the words' interpreter copies
	   the position into it before each instruction): needed where an
	   operand read reads it or a result is written into it */
	step->position = ((step->reads & 1) && step->a.kind == 1 && step->a.temporary == 12) ||
		((step->reads & 2) && step->b.kind == 1 && step->b.temporary == 12) ||
		((step->reads & 4) && step->c.kind == 1 && step->c.temporary == 12) || step->result_temporary == 12 ||
		(step->scalar_op && step->scalar_mask && step->vector_op);
	port_program_decoded[pc] = 1;
}

/* an operand, as port_operand reads it (none reads zeros, negated to
   minus zero as there) */
static inline void port_program_fetch(float out[4], struct port_program_operand const *operand,
	float const temporaries[16][4], float const *input, float const *constant)
{
	static float const zero[4];
	float const *source = operand->kind == 1 ? temporaries[operand->temporary] : operand->kind == 2 ? input :
		operand->kind == 3 ? constant : zero;
	float value[4];
	int i;
	for (i = 0; i < 4; i++)
		value[i] = source[operand->swizzle[i]];
	if (operand->negate)
		for (i = 0; i < 4; i++)
			out[i] = -value[i];
	else
		for (i = 0; i < 4; i++)
			out[i] = value[i];
}

/* round 352: one vertex through the decoded instructions: the words'
   interpreter's steps, in its order, on the fields taken out once */
static int port_program_run_steps(float const inputs[PORT_VERTEX_REGISTERS][4], struct port_vertex_out *out,
	int *fog_out)
{
	float temporaries[16][4];
	float outputs[16][4];
	float address = 0.0f;
	DWORD pc = port_program_start, steps = 0;
	int i, fog_written = 0, size_written = 0;
	memset(temporaries, 0, sizeof(temporaries));
	for (i = 0; i < 16; i++)
	{
		outputs[i][0] = outputs[i][1] = outputs[i][2] = 0.0f;
		outputs[i][3] = 1.0f;
	}
	while (pc < port_program_loaded && steps++ < PORT_PROGRAM_SLOTS)
	{
		struct port_program_step const *step;
		float a[4], b[4], c[4], vector[4], scalar[4], s;
		float const *constant, *input;
		long constant_index;
		DWORD vector_op, scalar_op;
		if (!port_program_decoded[pc])
			port_program_decode(pc);
		step = &port_program_steps[pc];
		vector_op = step->vector_op;
		scalar_op = step->scalar_op;
		/* temporary 12 is the position output (copied only where the
		   instruction reads or writes it: it is read nowhere else) */
		if (step->position)
			memcpy(temporaries[12], outputs[0], sizeof(outputs[0]));
		constant_index = step->constant_index;
		if (step->indexed)
			constant_index += (long)port_floorf(address);
		{
			static float const zero[4];
			constant = constant_index >= 0 && constant_index < PORT_VERTEX_CONSTANTS ?
				port_graphics.vertex_constants[constant_index] : zero;
		}
		input = inputs[step->input];
		/* only the operands the operations read (the others have no
		   effect) */
		if (step->reads & 1)
			port_program_fetch(a, &step->a, (float const (*)[4])temporaries, input, constant);
		if (step->reads & 2)
			port_program_fetch(b, &step->b, (float const (*)[4])temporaries, input, constant);
		if (step->reads & 4)
			port_program_fetch(c, &step->c, (float const (*)[4])temporaries, input, constant);
		/* the vector result is all written by operations 1 to 12; else
		   zeros, as the words' interpreter has it */
		if (vector_op == 0 || vector_op > 12)
			memset(vector, 0, sizeof(vector));
		switch (vector_op)
		{
		case 0: break;                                     /* none */
		case 1: memcpy(vector, a, sizeof(vector)); break;  /* move */
		case 2: for (i = 0; i < 4; i++) vector[i] = a[i] * b[i]; break;
		case 3: for (i = 0; i < 4; i++) vector[i] = a[i] + c[i]; break;
		case 4: for (i = 0; i < 4; i++) vector[i] = a[i] * b[i] + c[i]; break;
		case 5: vector[0] = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
			vector[1] = vector[2] = vector[3] = vector[0]; break;
		case 6: vector[0] = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + b[3];
			vector[1] = vector[2] = vector[3] = vector[0]; break;
		case 7: vector[0] = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
			vector[1] = vector[2] = vector[3] = vector[0]; break;
		case 8: vector[0] = 1.0f; vector[1] = a[1] * b[1]; vector[2] = a[2]; vector[3] = b[3]; break;
		case 9: for (i = 0; i < 4; i++) vector[i] = a[i] < b[i] ? a[i] : b[i]; break;
		case 10: for (i = 0; i < 4; i++) vector[i] = a[i] >= b[i] ? a[i] : b[i]; break;
		case 11: for (i = 0; i < 4; i++) vector[i] = a[i] < b[i] ? 1.0f : 0.0f; break;
		case 12: for (i = 0; i < 4; i++) vector[i] = a[i] >= b[i] ? 1.0f : 0.0f; break;
		case 13: address = a[0]; break;                    /* the address register */
		default:
			port_program_faults++;
			port_graphics_note("graphics: a vertex program operation the vertex stage does not know was skipped");
			break;
		}
		/* the scalar result is read only when there is a scalar
		   operation, which writes all of it */
		switch (scalar_op)
		{
		case 0: break;
		case 1: memcpy(scalar, c, sizeof(scalar)); break;
		case 2: s = c[0]; scalar[0] = scalar[1] = scalar[2] = scalar[3] = 1.0f / s; break;
		case 3: s = c[0]; scalar[0] = scalar[1] = scalar[2] = scalar[3] = port_rcc(s); break;
		case 4: s = c[0]; scalar[0] = scalar[1] = scalar[2] = scalar[3] = 1.0f / sqrtf(fabsf(s)); break;
		case 5:
			s = c[0];
			scalar[0] = exp2f(port_floorf(s));
			scalar[1] = s - port_floorf(s);
			scalar[2] = exp2f(s);
			scalar[3] = 1.0f;
			break;
		case 6:
			s = c[0];
			if (s == 0.0f)
			{
				scalar[0] = scalar[2] = -INFINITY;
				scalar[1] = 1.0f;
			}
			else
			{
				float e = port_floorf(log2f(fabsf(s)));
				scalar[0] = e;
				scalar[1] = fabsf(s) / exp2f(e);
				scalar[2] = log2f(fabsf(s));
			}
			scalar[3] = 1.0f;
			break;
		case 7:
		{
			float power = c[3] < -127.9961f ? -127.9961f : c[3] > 127.9961f ? 127.9961f : c[3];
			scalar[0] = scalar[3] = 1.0f;
			scalar[1] = c[0] > 0.0f ? c[0] : 0.0f;
			scalar[2] = c[0] > 0.0f && c[1] > 0.0f ? powf(c[1], power) : 0.0f;
			break;
		}
		}
		/* the results, as the words' interpreter writes them */
		if (vector_op && vector_op != 13 && step->vector_mask)
			port_write(temporaries[step->result_temporary], vector, step->vector_mask);
		if (scalar_op && step->scalar_mask)
			port_write(temporaries[vector_op ? 1 : step->result_temporary], scalar, step->scalar_mask);
		if (step->output_mask && (step->output_from_scalar ? scalar_op != 0 : vector_op != 0))
		{
			float const *value = step->output_from_scalar ? scalar : vector;
			DWORD output_address = step->output_address;
			if (step->output_is_register)
			{
				port_write(outputs[output_address & 15], value, step->output_mask);
				/* output 5 is the fog output, 6 the point size */
				if ((output_address & 15) == 5)
					fog_written = 1;
				if ((output_address & 15) == 6)
					size_written = 1;
			}
			else if (output_address < PORT_VERTEX_CONSTANTS)
				port_write(port_graphics.vertex_constants[output_address], value, step->output_mask);
		}
		/* a write to temporary 12 is a write to the position */
		if ((vector_op && vector_op != 13 && step->vector_mask && step->result_temporary == 12) ||
			(scalar_op && step->scalar_mask && !(vector_op && step->vector_mask) && step->result_temporary == 12))
			memcpy(outputs[0], temporaries[12], sizeof(outputs[0]));
		if (step->last)
			break;
		pc++;
	}
	port_program_outputs((float const (*)[4])outputs, fog_written, size_written, out);
	*fog_out = fog_written;
	return 1;
}

/* round 352: whether the selected program writes a constant (an output
   to a constant in an instruction that has the result it outputs), from
   its start to its last instruction in the order it runs; such a program
   changes what the next vertex reads, so neither the check nor a draw's
   reuse of a vertex may run it again */
int port_program_writes_constants(void)
{
	DWORD pc = port_program_start, steps = 0;
	int writes = 0;
	if (port_program_writes_constant >= 0 && port_program_pure_at == port_program_start)
		return port_program_writes_constant;
	while (pc < port_program_loaded && steps++ < PORT_PROGRAM_SLOTS)
	{
		struct port_program_step const *step;
		if (!port_program_decoded[pc])
			port_program_decode(pc);
		step = &port_program_steps[pc];
		if (step->output_mask && !step->output_is_register &&
			(step->output_from_scalar ? step->scalar_op != 0 : step->vector_op != 0))
			writes = 1;
		if (step->last)
			break;
		pc++;
	}
	port_program_writes_constant = writes;
	port_program_pure_at = port_program_start;
	return writes;
}

static int port_program_mode_asked(void)
{
	if (port_program_mode < 0)
	{
		char const *asked = getenv("HALO2_PORT_VERTEX_PLAN");
		port_program_mode = !asked || !*asked ? 1 : !strcmp(asked, "check") ? 2 : !strcmp(asked, "0") ? 0 : 1;
	}
	return port_program_mode;
}

/* round 358: the four-float groups of a vertex's result that the
   four-lane run writes whole (the position, the colours, each texture
   coordinate) lie four floats in a row */
typedef char port_vertex_out_groups[offsetof(struct port_vertex_out, w) == offsetof(struct port_vertex_out, x) + 12 &&
	offsetof(struct port_vertex_out, color) == offsetof(struct port_vertex_out, x) + 16 &&
	sizeof(((struct port_vertex_out *)0)->texture[0]) == 16 ? 1 : -1];

/* round 357: four vertices at once (lane 2's round 242, request 4). The
   decoded steps run on four vertices together, one vertex a lane of the
   host's four-wide float registers, so each step's operand fetch, test
   and switch are paid once for four vertices. Each lane's arithmetic is
   the same operations in the same order as port_program_run_steps (the
   host's floats are single-precision SSE there too), so each vertex comes
   out the same, bit for bit: the minimum is the instruction's own (a < b ?
   a : b), the maximum and the compares take a mask (a >= b), the scalar
   operations run lane by lane through the same code. Only a program that
   writes no constant and whose operations are all known runs this way (the
   others one vertex at a time, as before). HALO2_PORT_VERTEX_FOUR=0 keeps
   every vertex to itself; HALO2_PORT_VERTEX_PLAN=check compares each lane
   with the words' interpreter, and the vertex reuse's check (which runs a
   reused vertex again by itself) compares it with the one-vertex run. */
int port_program_four_ready(void)
{
	static int asked = -1;
	DWORD pc = port_program_start, steps = 0, inputs = 0, temporaries = 0;
	int ready = 1;
	if (asked < 0)
	{
		char const *four = getenv("HALO2_PORT_VERTEX_FOUR");
		char const *wide = getenv("HALO2_PORT_VERTEX_WIDE");
		asked = !(four && !strcmp(four, "0"));
		port_program_wide = !(wide && !strcmp(wide, "0"));
	}
	if (!asked || port_program_mode_asked() == 0)
		return 0;
	if (port_program_four >= 0 && port_program_four_at == port_program_start)
		return port_program_four;
	if (port_program_writes_constants())
		ready = 0;
	while (ready && pc < port_program_loaded && steps++ < PORT_PROGRAM_SLOTS)
	{
		struct port_program_step const *step;
		if (!port_program_decoded[pc])
			port_program_decode(pc);
		step = &port_program_steps[pc];
		if (step->vector_op > 13)
			ready = 0;
		if (((step->reads & 1) && step->a.kind == 2) || ((step->reads & 2) && step->b.kind == 2) ||
			((step->reads & 4) && step->c.kind == 2))
			inputs |= 1u << step->input;
		if ((step->reads & 1) && step->a.kind == 1)
			temporaries |= 1u << step->a.temporary;
		if ((step->reads & 2) && step->b.kind == 1)
			temporaries |= 1u << step->b.temporary;
		if ((step->reads & 4) && step->c.kind == 1)
			temporaries |= 1u << step->c.temporary;
		if (step->last)
			break;
		pc++;
	}
	port_program_four = ready;
	port_program_four_inputs = inputs;
	port_program_four_temporaries = temporaries;
	port_program_four_steps = steps;
	port_program_four_at = port_program_start;
	return ready;
}

/* an operand for four lanes: each of its parts the source's part its
   swizzle names (none reads zeros), negated by the sign bit as the
   one-vertex fetch negates */
static inline void port_four_fetch(__m128 out[4], struct port_program_operand const *operand,
	__m128 const temporaries[16][4], __m128 const input[4], __m128 const constant[4])
{
	static __m128 const zeros[4];
	/* round 358: the source once, then its parts */
	__m128 const *source = operand->kind == 1 ? temporaries[operand->temporary] : operand->kind == 2 ? input :
		operand->kind == 3 ? constant : zeros;
	int i;
	for (i = 0; i < 4; i++)
		out[i] = source[operand->swizzle[i]];
	if (operand->negate)
	{
		__m128 const sign = _mm_set1_ps(-0.0f);
		for (i = 0; i < 4; i++)
			out[i] = _mm_xor_ps(out[i], sign);
	}
}

static inline void port_four_write(__m128 destination[4], __m128 const value[4], DWORD mask)
{
	int i;
	for (i = 0; i < 4; i++)
		if (mask & (8u >> i))
			destination[i] = value[i];
}

/* a scalar operation on one lane, as port_program_run_steps has it */
static void port_four_scalar(DWORD scalar_op, float const c[4], float scalar[4])
{
	float s;
	switch (scalar_op)
	{
	case 1: memcpy(scalar, c, 4 * sizeof(float)); break;
	case 2: s = c[0]; scalar[0] = scalar[1] = scalar[2] = scalar[3] = 1.0f / s; break;
	case 3: s = c[0]; scalar[0] = scalar[1] = scalar[2] = scalar[3] = port_rcc(s); break;
	case 4: s = c[0]; scalar[0] = scalar[1] = scalar[2] = scalar[3] = 1.0f / sqrtf(fabsf(s)); break;
	case 5:
		s = c[0];
		scalar[0] = exp2f(port_floorf(s));
		scalar[1] = s - port_floorf(s);
		scalar[2] = exp2f(s);
		scalar[3] = 1.0f;
		break;
	case 6:
		s = c[0];
		if (s == 0.0f)
		{
			scalar[0] = scalar[2] = -INFINITY;
			scalar[1] = 1.0f;
		}
		else
		{
			float e = port_floorf(log2f(fabsf(s)));
			scalar[0] = e;
			scalar[1] = fabsf(s) / exp2f(e);
			scalar[2] = log2f(fabsf(s));
		}
		scalar[3] = 1.0f;
		break;
	case 7:
	{
		float power = c[3] < -127.9961f ? -127.9961f : c[3] > 127.9961f ? 127.9961f : c[3];
		scalar[0] = scalar[3] = 1.0f;
		scalar[1] = c[0] > 0.0f ? c[0] : 0.0f;
		scalar[2] = c[0] > 0.0f && c[1] > 0.0f ? powf(c[1], power) : 0.0f;
		break;
	}
	default: scalar[0] = scalar[1] = scalar[2] = scalar[3] = 0.0f; break;
	}
}

/* round 358: scalar operations 1 to 4 (the move, the reciprocal, the
   clamped reciprocal, the reciprocal square root) on all four lanes at
   once: each lane the one-vertex code's operations on that lane's c[0]
   (the move: c itself), in the same order. The division and the square
   root are the single-precision ones of the one-vertex code (one rounding
   each, a lane at a time or four at once alike), the size the sign bit
   cleared (as fabsf), the clamp's tests the same ordered compares (false
   for a NaN, which keeps its size), the sign put back by the sign bit (as
   the one-vertex code's negation). The other operations (the powers of
   two, the logarithm and the lighting one) stay lane by lane through
   port_four_scalar, since they call the C library. Every float's bits
   come out as port_four_scalar gives them (round 358 compared the two for
   all 2^32 values of c[0]). */
static void port_four_scalar_wide(DWORD scalar_op, __m128 const c[4], __m128 scalar[4])
{
	__m128 const one = _mm_set1_ps(1.0f), sign = _mm_set1_ps(-0.0f);
	__m128 r;
	switch (scalar_op)
	{
	case 1:
		scalar[0] = c[0];
		scalar[1] = c[1];
		scalar[2] = c[2];
		scalar[3] = c[3];
		return;
	case 2:
		r = _mm_div_ps(one, c[0]);
		break;
	case 3:
	{
		__m128 const least = _mm_set1_ps(5.42101e-20f), most = _mm_set1_ps(1.884467e19f);
		__m128 size, below, above;
		r = _mm_div_ps(one, c[0]);
		size = _mm_andnot_ps(sign, r);
		below = _mm_cmplt_ps(size, least);
		size = _mm_or_ps(_mm_and_ps(below, least), _mm_andnot_ps(below, size));
		above = _mm_cmpgt_ps(size, most);
		size = _mm_or_ps(_mm_and_ps(above, most), _mm_andnot_ps(above, size));
		r = _mm_xor_ps(size, _mm_and_ps(_mm_cmplt_ps(r, _mm_setzero_ps()), sign));
		break;
	}
	default:
		r = _mm_div_ps(one, _mm_sqrt_ps(_mm_andnot_ps(sign, c[0])));
		break;
	}
	scalar[0] = scalar[1] = scalar[2] = scalar[3] = r;
}

/* round 365: a block of up to PORT_PROGRAM_GROUPS groups of four vertices
   through the decoded instructions (lane l of group g reads
   inputs[4 * g + l] and fills outs[4 * g + l]); the caller has asked
   port_program_four_ready. Each step is taken out of the program once for
   the whole block (its decoded fields, its operand tests, a constant that
   is not indexed made four-wide) and then run on each group in turn, so a
   group's lanes go through the same operations in the same order as round
   357's four-lane run (and so as one vertex alone): each vertex comes out
   the same, bit for bit, whatever block it is run in. Round 364's
   profile of map C had this function at about 22% of the main thread's
   processor time on Vulkan, most of it the work every step did again for
   each four vertices. */
#define PORT_PROGRAM_GROUPS (PORT_PROGRAM_BLOCK / 4)
static void port_program_run_steps_block(float const (*const inputs[])[4], struct port_vertex_out *const outs[],
	int groups, int *fog_out)
{
	__m128 temporaries[PORT_PROGRAM_GROUPS][16][4], outputs[PORT_PROGRAM_GROUPS][16][4];
	__m128 input[PORT_PROGRAM_GROUPS][PORT_VERTEX_REGISTERS][4];
	float address[PORT_PROGRAM_GROUPS][4];
	DWORD pc = port_program_start, steps = 0, read = port_program_four_inputs;
	int i, l, g, fog_written = 0, size_written = 0;
	__m128 const zero = _mm_setzero_ps(), one = _mm_set1_ps(1.0f);
	for (g = 0; g < groups; g++)
	{
		float const (*const *lanes)[4] = inputs + 4 * g;
		address[g][0] = address[g][1] = address[g][2] = address[g][3] = 0.0f;
		/* round 358: the temporaries start at zero where the program reads
		   them (one it never reads cannot change a result; temporary 12,
		   the position, is filled from output 0 before each step that reads
		   or writes it), and the outputs (0, 0, 0, 1) where a result reads
		   them (the position 0, the colours 3 and 4, the fog 5, the point
		   size 6, the texture coordinates 9 to 12) */
		for (i = 0; i < 16; i++)
		{
			if (port_program_four_temporaries & (1u << i))
				temporaries[g][i][0] = temporaries[g][i][1] = temporaries[g][i][2] = temporaries[g][i][3] = zero;
			if (i == 1 || i == 2 || i == 7 || i == 8 || i > 12)
				continue;
			outputs[g][i][0] = outputs[g][i][1] = outputs[g][i][2] = zero;
			outputs[g][i][3] = one;
		}
		/* the input registers the program reads, lane by lane into parts */
		for (i = 0; i < PORT_VERTEX_REGISTERS; i++)
			if (read & (1u << i))
			{
				__m128 x = _mm_loadu_ps(lanes[0][i]), y = _mm_loadu_ps(lanes[1][i]);
				__m128 z = _mm_loadu_ps(lanes[2][i]), w = _mm_loadu_ps(lanes[3][i]);
				_MM_TRANSPOSE4_PS(x, y, z, w);
				input[g][i][0] = x;
				input[g][i][1] = y;
				input[g][i][2] = z;
				input[g][i][3] = w;
			}
	}
	while (pc < port_program_loaded && steps++ < PORT_PROGRAM_SLOTS)
	{
		struct port_program_step const *step;
		__m128 shared[4];
		DWORD vector_op, scalar_op, output_address = 0;
		int reads_constant, writes_vector, writes_scalar, writes_output, position_back, wide;
		if (!port_program_decoded[pc])
			port_program_decode(pc);
		step = &port_program_steps[pc];
		vector_op = step->vector_op;
		scalar_op = step->scalar_op;
		reads_constant = ((step->reads & 1) && step->a.kind == 3) || ((step->reads & 2) && step->b.kind == 3) ||
			((step->reads & 4) && step->c.kind == 3);
		if (reads_constant && !step->indexed)
		{
			/* round 358: one constant for all four lanes, each part the
			   same in every lane (as the gather below gives it); round
			   365: and for every group of the block */
			static float const none[4];
			float const *row = step->constant_index >= 0 && step->constant_index < PORT_VERTEX_CONSTANTS ?
				port_graphics.vertex_constants[step->constant_index] : none;
			for (i = 0; i < 4; i++)
				shared[i] = _mm_set1_ps(row[i]);
		}
		/* what the step writes, the same for every group */
		writes_vector = vector_op && vector_op != 13 && step->vector_mask;
		writes_scalar = scalar_op && step->scalar_mask;
		writes_output = step->output_mask && step->output_is_register &&
			(step->output_from_scalar ? scalar_op != 0 : vector_op != 0);
		if (writes_output)
		{
			output_address = step->output_address & 15;
			if (output_address == 5)
				fog_written = 1;
			if (output_address == 6)
				size_written = 1;
		}
		position_back = (writes_vector && step->result_temporary == 12) ||
			(writes_scalar && !(vector_op && step->vector_mask) && step->result_temporary == 12);
		wide = scalar_op && scalar_op <= 4 && port_program_wide;
		for (g = 0; g < groups; g++)
		{
			__m128 (*const temporary)[4] = temporaries[g];
			__m128 a[4], b[4], c[4], vector[4], scalar[4], gathered[4];
			__m128 const *constant = shared;
			if (step->position)
				memcpy(temporary[12], outputs[g][0], sizeof(outputs[g][0]));
			if (reads_constant && step->indexed)
			{
				static float const none[4];
				float const *lane[4];
				for (l = 0; l < 4; l++)
				{
					long constant_index = step->constant_index + (long)port_floorf(address[g][l]);
					lane[l] = constant_index >= 0 && constant_index < PORT_VERTEX_CONSTANTS ?
						port_graphics.vertex_constants[constant_index] : none;
				}
				for (i = 0; i < 4; i++)
					gathered[i] = _mm_setr_ps(lane[0][i], lane[1][i], lane[2][i], lane[3][i]);
				constant = gathered;
			}
			if (step->reads & 1)
				port_four_fetch(a, &step->a, (__m128 const (*)[4])temporary, input[g][step->input], constant);
			if (step->reads & 2)
				port_four_fetch(b, &step->b, (__m128 const (*)[4])temporary, input[g][step->input], constant);
			if (step->reads & 4)
				port_four_fetch(c, &step->c, (__m128 const (*)[4])temporary, input[g][step->input], constant);
			switch (vector_op)
			{
			case 1: for (i = 0; i < 4; i++) vector[i] = a[i]; break;
			case 2: for (i = 0; i < 4; i++) vector[i] = _mm_mul_ps(a[i], b[i]); break;
			case 3: for (i = 0; i < 4; i++) vector[i] = _mm_add_ps(a[i], c[i]); break;
			case 4: for (i = 0; i < 4; i++) vector[i] = _mm_add_ps(_mm_mul_ps(a[i], b[i]), c[i]); break;
			/* round 358: the dot products' sums in the operand order the
			   one-vertex code's machine code has (the second product first
			   in the first addition). The values are the same either way;
			   where both operands of an addition are NaNs of different
			   signs the host keeps the first one's, so only this order
			   keeps the same NaN as the words' interpreter (round 358's
			   scratch test of random programs found round 357's order
			   keeping the other one in 0.1% of vertices, all of them in a
			   dot product, and none in this order; the game's own check had
			   found none) */
			case 5:
				vector[0] = _mm_add_ps(_mm_add_ps(_mm_mul_ps(a[1], b[1]), _mm_mul_ps(a[0], b[0])),
					_mm_mul_ps(a[2], b[2]));
				vector[1] = vector[2] = vector[3] = vector[0];
				break;
			case 6:
				vector[0] = _mm_add_ps(_mm_add_ps(_mm_add_ps(_mm_mul_ps(a[1], b[1]), _mm_mul_ps(a[0], b[0])),
					_mm_mul_ps(a[2], b[2])), b[3]);
				vector[1] = vector[2] = vector[3] = vector[0];
				break;
			case 7:
				vector[0] = _mm_add_ps(_mm_add_ps(_mm_add_ps(_mm_mul_ps(a[1], b[1]), _mm_mul_ps(a[0], b[0])),
					_mm_mul_ps(a[2], b[2])), _mm_mul_ps(a[3], b[3]));
				vector[1] = vector[2] = vector[3] = vector[0];
				break;
			case 8: vector[0] = one; vector[1] = _mm_mul_ps(a[1], b[1]); vector[2] = a[2]; vector[3] = b[3]; break;
			case 9: for (i = 0; i < 4; i++) vector[i] = _mm_min_ps(a[i], b[i]); break;
			case 10:
				for (i = 0; i < 4; i++)
				{
					__m128 m = _mm_cmpge_ps(a[i], b[i]);
					vector[i] = _mm_or_ps(_mm_and_ps(m, a[i]), _mm_andnot_ps(m, b[i]));
				}
				break;
			case 11: for (i = 0; i < 4; i++) vector[i] = _mm_and_ps(_mm_cmplt_ps(a[i], b[i]), one); break;
			case 12: for (i = 0; i < 4; i++) vector[i] = _mm_and_ps(_mm_cmpge_ps(a[i], b[i]), one); break;
			case 13:
				_mm_storeu_ps(address[g], a[0]);
				vector[0] = vector[1] = vector[2] = vector[3] = zero;
				break;
			default: vector[0] = vector[1] = vector[2] = vector[3] = zero; break;
			}
			if (wide)
			{
				port_four_scalar_wide(scalar_op, c, scalar);
				port_program_wide_steps++;
			}
			else if (scalar_op)
			{
				float parts[4][4], lane[4], result[4][4];
				for (i = 0; i < 4; i++)
					_mm_storeu_ps(parts[i], c[i]);
				for (l = 0; l < 4; l++)
				{
					for (i = 0; i < 4; i++)
						lane[i] = parts[i][l];
					port_four_scalar(scalar_op, lane, result[l]);
				}
				for (i = 0; i < 4; i++)
					scalar[i] = _mm_setr_ps(result[0][i], result[1][i], result[2][i], result[3][i]);
				port_program_lane_steps++;
			}
			if (writes_vector)
				port_four_write(temporary[step->result_temporary], vector, step->vector_mask);
			if (writes_scalar)
				port_four_write(temporary[vector_op ? 1 : step->result_temporary], scalar, step->scalar_mask);
			if (writes_output)
				port_four_write(outputs[g][output_address], step->output_from_scalar ? scalar : vector,
					step->output_mask);
			if (position_back)
				memcpy(outputs[g][0], temporary[12], sizeof(outputs[g][0]));
		}
		if (step->last)
			break;
		pc++;
	}
	/* round 358: each vertex's result straight from the lanes, as
	   port_program_outputs makes it from one vertex's outputs: each of its
	   four-float groups (the position from output 0, the colours from 3
	   and 4, the texture coordinates from 9 to 12) one lane of that
	   output's parts turned round, the colours kept within 0 and 1 on all
	   lanes at once by the same tests (x < 0 gives 0, else x > 1 gives 1,
	   else x, a NaN kept), the fog factor (output 5's first part, or 1)
	   and the point size (output 6's first part, or 1) a lane each */
	for (g = 0; g < groups; g++)
	{
		struct port_vertex_out *const *lanes = outs + 4 * g;
		float fog[4], size[4];
		for (i = 0; i < 7; i++)
		{
			static unsigned char const from[7] = { 0, 3, 4, 9, 10, 11, 12 };
			static size_t const place[7] = { offsetof(struct port_vertex_out, x),
				offsetof(struct port_vertex_out, color), offsetof(struct port_vertex_out, specular),
				offsetof(struct port_vertex_out, texture[0]), offsetof(struct port_vertex_out, texture[1]),
				offsetof(struct port_vertex_out, texture[2]), offsetof(struct port_vertex_out, texture[3]) };
			__m128 x = outputs[g][from[i]][0], y = outputs[g][from[i]][1];
			__m128 z = outputs[g][from[i]][2], w = outputs[g][from[i]][3];
			_MM_TRANSPOSE4_PS(x, y, z, w);
			if (i == 1 || i == 2)
			{
				__m128 v[4];
				int k;
				v[0] = x, v[1] = y, v[2] = z, v[3] = w;
				for (k = 0; k < 4; k++)
				{
					__m128 above = _mm_cmpgt_ps(v[k], one), below = _mm_cmplt_ps(v[k], zero);
					v[k] = _mm_andnot_ps(below, _mm_or_ps(_mm_and_ps(above, one), _mm_andnot_ps(above, v[k])));
				}
				x = v[0], y = v[1], z = v[2], w = v[3];
			}
			_mm_storeu_ps((float *)((char *)lanes[0] + place[i]), x);
			_mm_storeu_ps((float *)((char *)lanes[1] + place[i]), y);
			_mm_storeu_ps((float *)((char *)lanes[2] + place[i]), z);
			_mm_storeu_ps((float *)((char *)lanes[3] + place[i]), w);
		}
		_mm_storeu_ps(fog, fog_written ? outputs[g][5][0] : one);
		_mm_storeu_ps(size, size_written ? outputs[g][6][0] : one);
		for (l = 0; l < 4; l++)
		{
			lanes[l]->fog = port_fog_end(fog[l]);
			lanes[l]->point_size = size[l];
		}
	}
	*fog_out = fog_written;
}

/* round 366: the block in rows. Round 365's block runner still chose each
   operand's source by its kind and copied its parts by the swizzle for
   every group of four (on map C on Vulkan the runner was about 27% of
   the main thread's processor time, most of it that fetch and the
   per-group tests). Here each part (x, y, z or w) of each register of the
   block is one row: a host register for each group, the group's four
   vertices one a lane. The rows: the temporaries' 64 (temporary t's part
   p at 4t + p), the outputs' 64, the input registers' 64, the step's
   constant's four and four rows of zeros (an operand of no kind). Each
   step of the program is planned once (port_program_plan_rows: the row
   each part of each operand reads, its sign, the parts of each result
   something takes, the rows each result goes to, and the program's fog
   and point size outputs), the plan kept until a program is loaded or
   another one selected; a block then runs each step by its operation
   over its parts and the block's groups, each operand read where it lies
   (its row, its sign bit flipped by an exclusive or with the plan's
   sign, which is 0 for an operand not negated). The operations are round
   365's, in the same order and form on each group's lanes, the results
   written in its order (the vector one, the scalar one, the output, the
   position back from temporary 12), each read made before any write; a
   part no result takes is not computed (each part's arithmetic is its
   own, so the parts that are written come out the same). So each vertex
   comes out the same, bit for bit, as from round 365's runner and the
   words' interpreter (host/program_test.c compares all three on random
   programs with NaNs of both signs; HALO2_PORT_VERTEX_PLAN=check compares
   every vertex of a run with the words' interpreter).
   HALO2_PORT_VERTEX_ROWS=0 runs round 365's block runner instead. */
#define PORT_ROW_OUTPUT 64
#define PORT_ROW_INPUT 128
#define PORT_ROW_CONSTANT 192
#define PORT_ROW_ZERO 196
#define PORT_ROW_SINK 200
#define PORT_ROWS 201
/* a row's place in the block's rows, in bytes */
#define PORT_ROW_PLACE(row) ((row) * PORT_PROGRAM_GROUPS * (int)sizeof(__m128))
struct port_row_step
{
	__m128 sign[3];                     /* A's, B's and C's: the sign bit where negated, else 0 */
	long constant_index;
	unsigned short a[4], b[4], c[4];    /* where each part of each operand lies: its row's place (bytes) */
	unsigned char vector_op, scalar_op;
	unsigned char vector_parts, scalar_parts; /* the parts of each result a write takes (x 8 to w 1) */
	unsigned char vector_mask, scalar_mask, output_mask; /* 0 where the step writes nothing there */
	unsigned char vector_row, scalar_row, output_row;    /* each write's register's first row */
	unsigned char output_from_scalar, position, position_back;
	unsigned char constant;             /* 0 none read, 1 the step's own, 2 indexed by the address register */
	/* round 366: whether the step writes its vector result straight to
	   its rows (no scalar operation, and no part reads a row an earlier
	   part writes), and the row each part goes to as the vector result
	   (into its temporary) and as the output (each a row's place, in
	   bytes): the sink, a row nothing reads, where that part goes
	   nowhere */
	unsigned char direct;
	unsigned short vector_to[4], output_to[4];
};
/* A hit selects a read-only plan. Writers always target scratch. */
static struct port_row_step h2_row_scratch[PORT_PROGRAM_SLOTS];
static struct port_row_step const *port_row_steps=h2_row_scratch;
/* what a block needs of its program beside the steps */
struct port_row_shape
{
	/* the output registers the program writes (a bit each; output 0 too
	   where it writes temporary 12), and whether the fog output and the
	   point size output are among them */
	DWORD outputs;
	int fog, size;
	/* the textures (a bit each) whose place the program leaves with the fourth part every output starts with, one:
	   there is nothing to divide it by (src/gl/h2-quick.inc) */
	unsigned flat;
	/* round 368: the rows a block starts with a value in, 0 (zeros) or 1
	   (ones): the parts of the temporaries and the outputs that something
	   reads before the program has written them (port_row_starts). A
	   program's steps run in their order with no branch and each write is
	   made in every lane, so a part written before anything reads it never
	   shows what it held; the rounds before gave every part of every
	   temporary read and of every output a value for each group of every
	   block, 1.4% of the main thread on map C */
	int zero_count, one_count;
	unsigned char zeros[2 * 64], ones[16];
	/* round 368: its scalar operations done on all lanes at once, and lane
	   by lane, for a group (the counts the notes give) */
	int wide_steps, lane_steps;
};
static struct port_row_shape port_row_shape;

/* the four parts from this row on are read: those not written yet start
   with a value (an output's fourth part 1, every other part 0) */
static void port_row_starts(unsigned char seen[2 * 64], int first, int parts)
{
	int i;
	for (i = 0; i < parts; i++)
	{
		int const row = first + i;
		if (row >= 2 * 64 || seen[row])
			continue;
		seen[row] = 1;
		if (row >= PORT_ROW_OUTPUT && (row & 3) == 3)
			port_row_shape.ones[port_row_shape.one_count++] = (unsigned char)row;
		else
			port_row_shape.zeros[port_row_shape.zero_count++] = (unsigned char)row;
	}
}

static void port_row_written(unsigned char seen[2 * 64], int first, unsigned mask)
{
	int i;
	for (i = 0; i < 4; i++)
		if (mask & (8u >> i))
			seen[first + i] = 1;
}

static void port_row_operand(unsigned short places[4], __m128 *sign, struct port_program_operand const *operand,
	int read, DWORD input)
{
	int base, i;
	switch (read ? operand->kind : 0)
	{
	case 1: base = 4 * (operand->temporary & 15); break;
	case 2: base = PORT_ROW_INPUT + 4 * (int)(input & 15); break;
	case 3: base = PORT_ROW_CONSTANT; break;
	default: base = PORT_ROW_ZERO; break;
	}
	for (i = 0; i < 4; i++)
		places[i] = (unsigned short)PORT_ROW_PLACE(base + operand->swizzle[i]);
	*sign = read && operand->negate ? _mm_set1_ps(-0.0f) : _mm_setzero_ps();
}

/* the plan of the selected program (port_program_four_ready has walked it
   and found it fit for a block) */
static unsigned program_flat(void);
static void port_program_plan_rows(void)
{
    port_row_steps=h2_row_scratch;
	DWORD pc = port_program_start, steps = 0, outputs = 0;
	int n = 0, fog = 0, size = 0, k;
	/* round 368: a part written, or given its first value */
	unsigned char seen[2 * 64];
	static unsigned char const results[7] = { 0, 3, 4, 9, 10, 11, 12 };
	memset(seen, 0, sizeof(seen));
	port_row_shape.zero_count = port_row_shape.one_count = 0;
	port_row_shape.wide_steps = port_row_shape.lane_steps = 0;
	while (pc < port_program_loaded && steps++ < PORT_PROGRAM_SLOTS)
	{
		struct port_program_step const *step;
		struct port_row_step *row = &h2_row_scratch[n++];
		int writes_vector, writes_scalar, writes_output;
		if (!port_program_decoded[pc])
			port_program_decode(pc);
		step = &port_program_steps[pc];
		memset(row, 0, sizeof(*row));
		port_row_operand(row->a, &row->sign[0], &step->a, step->reads & 1, step->input);
		port_row_operand(row->b, &row->sign[1], &step->b, step->reads & 2, step->input);
		port_row_operand(row->c, &row->sign[2], &step->c, step->reads & 4, step->input);
		row->vector_op = step->vector_op;
		row->scalar_op = step->scalar_op;
		/* what the step writes, as round 365's runner tests it */
		writes_vector = step->vector_op && step->vector_op != 13 && step->vector_mask;
		writes_scalar = step->scalar_op && step->scalar_mask;
		writes_output = step->output_mask && step->output_is_register &&
			(step->output_from_scalar ? step->scalar_op != 0 : step->vector_op != 0);
		row->vector_mask = (unsigned char)(writes_vector ? step->vector_mask : 0);
		row->scalar_mask = (unsigned char)(writes_scalar ? step->scalar_mask : 0);
		row->output_mask = (unsigned char)(writes_output ? step->output_mask : 0);
		row->vector_row = (unsigned char)(4 * step->result_temporary);
		row->scalar_row = (unsigned char)(4 * (step->vector_op ? 1 : step->result_temporary));
		row->output_row = (unsigned char)(PORT_ROW_OUTPUT + 4 * (step->output_address & 15));
		row->output_from_scalar = step->output_from_scalar;
		row->vector_parts = (unsigned char)(row->vector_mask | (writes_output && !step->output_from_scalar ?
			step->output_mask : 0));
		row->scalar_parts = (unsigned char)(row->scalar_mask | (writes_output && step->output_from_scalar ?
			step->output_mask : 0));
		if (writes_output)
			outputs |= 1u << (step->output_address & 15);
		if (writes_output && (step->output_address & 15) == 5)
			fog = 1;
		if (writes_output && (step->output_address & 15) == 6)
			size = 1;
		if (step->scalar_op && step->scalar_op <= 4)
			port_row_shape.wide_steps++;
		else if (step->scalar_op)
			port_row_shape.lane_steps++;
		row->position = step->position;
		row->position_back = (unsigned char)((writes_vector && step->result_temporary == 12) ||
			(writes_scalar && !(step->vector_op && step->vector_mask) && step->result_temporary == 12));
		if (row->position_back)
			outputs |= 1u;
		if (((step->reads & 1) && step->a.kind == 3) || ((step->reads & 2) && step->b.kind == 3) ||
			((step->reads & 4) && step->c.kind == 3))
			row->constant = step->indexed ? 2 : 1;
		row->constant_index = step->constant_index;
		/* round 366: the straight writes, for the operations that compute
		   each part from the same part of their operands (1 to 4 and 9 to
		   12: the parts in turn, each over the groups) and the dot products
		   (each group's sum once, before its writes) */
		{
			int i, j, safe = !step->scalar_op && ((step->vector_op >= 1 && step->vector_op <= 7) ||
				(step->vector_op >= 9 && step->vector_op <= 12));
			for (i = 0; i < 4; i++)
			{
				row->vector_to[i] = (unsigned short)PORT_ROW_PLACE(row->vector_mask & (8u >> i) ?
					row->vector_row + i : PORT_ROW_SINK);
				row->output_to[i] = (unsigned short)PORT_ROW_PLACE(row->output_mask & (8u >> i) &&
					!row->output_from_scalar ? row->output_row + i : PORT_ROW_SINK);
			}
			if (safe && (step->vector_op <= 4 || step->vector_op >= 9))
				for (i = 0; i < 4; i++)
					for (j = i + 1; j < 4; j++)
						if ((row->vector_parts & (8u >> i)) && (row->vector_parts & (8u >> j)) &&
							row->vector_to[i] != PORT_ROW_PLACE(PORT_ROW_SINK) &&
							(row->a[j] == row->vector_to[i] || row->b[j] == row->vector_to[i] ||
							row->c[j] == row->vector_to[i]))
							safe = 0;
			row->direct = (unsigned char)safe;
		}
		/* round 368: what the step reads, then what it writes (temporary 12
		   is output 0's copy at each step that reads or writes it) */
		if (row->position)
		{
			port_row_starts(seen, PORT_ROW_OUTPUT, 4);
			port_row_written(seen, 48, 15u);
		}
		if ((step->reads & 1) && step->a.kind == 1)
			port_row_starts(seen, 4 * (step->a.temporary & 15), 4);
		if ((step->reads & 2) && step->b.kind == 1)
			port_row_starts(seen, 4 * (step->b.temporary & 15), 4);
		if ((step->reads & 4) && step->c.kind == 1)
			port_row_starts(seen, 4 * (step->c.temporary & 15), 4);
		port_row_written(seen, row->vector_row, row->vector_mask);
		port_row_written(seen, row->scalar_row, row->scalar_mask);
		port_row_written(seen, row->output_row, row->output_mask);
		if (row->position_back)
			port_row_written(seen, PORT_ROW_OUTPUT, 15u);
		if (step->last)
			break;
		pc++;
	}
	/* round 368: and what a vertex's result reads at the end */
	for (k = 0; k < 7; k++)
		if (!results[k] || (outputs & (1u << results[k])))
			port_row_starts(seen, PORT_ROW_OUTPUT + 4 * results[k], 4);
	if (fog)
		port_row_starts(seen, PORT_ROW_OUTPUT + 20, 1);
	if (size)
		port_row_starts(seen, PORT_ROW_OUTPUT + 24, 1);
	port_row_count = n;
	port_program_row_plans++;
	port_row_shape.outputs = outputs;
	port_row_shape.flat = program_flat();
	port_row_shape.fog = fog;
	port_row_shape.size = size;
	port_row_at = port_program_start;
}

/* round 366: a product and a sum whose machine instruction keeps the
   first operand where both are NaNs. The host's multiply and add keep
   the NaN of the operand their result register held; the compiler takes
   these operations as commutative and chooses that register itself, so
   the same C can keep either NaN depending on the code around it (the
   rows' first build kept the second operand's in about 1% of the random
   programs' vertices, all of them products and sums of two NaNs). Written
   as the one instruction with the first operand in the result register,
   the NaN kept is the one the source names first, which is the one the
   words' interpreter keeps in these operations (and round 358's order of
   the dot products' sums); the value is the same instruction's either
   way. */
static inline __m128 port_row_mul(__m128 a, __m128 b)
{
	a=_mm_mul_ps(a,b);
	return a;
}

static inline __m128 port_row_add(__m128 a, __m128 b)
{
	a=_mm_add_ps(a,b);
	return a;
}

/* each group of the block (the loops below run over the block's groups) */
#define PORT_ROW_GROUPS for (g = 0; g < groups; g++)
/* each part a result takes */
#define PORT_ROW_PARTS(parts) for (i = 0; i < 4; i++) if ((parts) & (8u >> i))

static inline __attribute__((always_inline)) void port_program_rows_steps(__m128 rows[PORT_ROWS][PORT_PROGRAM_GROUPS],
	float address[PORT_PROGRAM_GROUPS][4], int groups)
{
	__m128 const zero = _mm_setzero_ps(), one = _mm_set1_ps(1.0f);
	int i, g, k, l, count = port_row_count;
	for (k = 0; k < count; k++)
	{
		struct port_row_step const *s = &port_row_steps[k];
		__m128 vector[4][PORT_PROGRAM_GROUPS], scalar[4][PORT_PROGRAM_GROUPS];
		__m128 const sa = s->sign[0], sb = s->sign[1], sc = s->sign[2];
		unsigned parts = s->vector_parts;
		/* temporary 12 is the position output, read or written here */
		if (s->position)
			for (i = 0; i < 4; i++)
				PORT_ROW_GROUPS
					rows[48 + i][g] = rows[PORT_ROW_OUTPUT + i][g];
		/* the step's constant: one for every lane (each part the same in
		   all four), or each lane's by its address register, as round
		   365's runner has them (a row past the constants reads zeros) */
		if (s->constant == 1)
		{
			static float const none[4];
			float const *row = s->constant_index >= 0 && s->constant_index < PORT_VERTEX_CONSTANTS ?
				port_graphics.vertex_constants[s->constant_index] : none;
			for (i = 0; i < 4; i++)
			{
				__m128 const v = _mm_set1_ps(row[i]);
				PORT_ROW_GROUPS
					rows[PORT_ROW_CONSTANT + i][g] = v;
			}
		}
		else if (s->constant == 2)
		{
			static float const none[4];
			PORT_ROW_GROUPS
			{
				float const *lane[4];
				__m128 x, y, z, w;
				for (l = 0; l < 4; l++)
				{
					long constant_index = s->constant_index + (long)port_floorf(address[g][l]);
					lane[l] = constant_index >= 0 && constant_index < PORT_VERTEX_CONSTANTS ?
						port_graphics.vertex_constants[constant_index] : none;
				}
				x = _mm_loadu_ps(lane[0]), y = _mm_loadu_ps(lane[1]);
				z = _mm_loadu_ps(lane[2]), w = _mm_loadu_ps(lane[3]);
				_MM_TRANSPOSE4_PS(x, y, z, w);
				rows[PORT_ROW_CONSTANT + 0][g] = x;
				rows[PORT_ROW_CONSTANT + 1][g] = y;
				rows[PORT_ROW_CONSTANT + 2][g] = z;
				rows[PORT_ROW_CONSTANT + 3][g] = w;
			}
		}
#define PORT_ROW_AT(place) (*(__m128 *)((char *)rows + (place) + (int)sizeof(__m128) * g))
#define PORT_A(i) _mm_xor_ps(PORT_ROW_AT(s->a[i]), sa)
#define PORT_B(i) _mm_xor_ps(PORT_ROW_AT(s->b[i]), sb)
#define PORT_C(i) _mm_xor_ps(PORT_ROW_AT(s->c[i]), sc)
		/* round 366: the straight writes (see port_program_plan_rows):
		   each part's result into its rows (a part that goes nowhere into
		   the sink) as soon as it is computed */
		if (s->direct)
		{
#define PORT_ROW_TO(value) do { __m128 const r_ = (value); v[g] = r_; o[g] = r_; } while (0)
#define PORT_ROW_EACH PORT_ROW_PARTS(parts) for (v = (__m128 *)((char *)rows + s->vector_to[i]), \
	o = (__m128 *)((char *)rows + s->output_to[i]), g = 0; g < groups; g++)
			__m128 *v, *o;
			switch (s->vector_op)
			{
			case 1: PORT_ROW_EACH PORT_ROW_TO(PORT_A(i)); break;
			case 2: PORT_ROW_EACH PORT_ROW_TO(port_row_mul(PORT_A(i), PORT_B(i))); break;
			case 3: PORT_ROW_EACH PORT_ROW_TO(port_row_add(PORT_A(i), PORT_C(i))); break;
			case 4: PORT_ROW_EACH PORT_ROW_TO(port_row_add(port_row_mul(PORT_A(i), PORT_B(i)), PORT_C(i))); break;
			case 9: PORT_ROW_EACH PORT_ROW_TO(_mm_min_ps(PORT_A(i), PORT_B(i))); break;
			case 10:
				PORT_ROW_EACH
				{
					__m128 const a = PORT_A(i), b = PORT_B(i), m = _mm_cmpge_ps(a, b);
					PORT_ROW_TO(_mm_or_ps(_mm_and_ps(m, a), _mm_andnot_ps(m, b)));
				}
				break;
			case 11: PORT_ROW_EACH PORT_ROW_TO(_mm_and_ps(_mm_cmplt_ps(PORT_A(i), PORT_B(i)), one)); break;
			case 12: PORT_ROW_EACH PORT_ROW_TO(_mm_and_ps(_mm_cmpge_ps(PORT_A(i), PORT_B(i)), one)); break;
			default:
				/* the dot products (5 to 7), each group's sum once, in the
				   order below */
				PORT_ROW_GROUPS
				{
					__m128 d = port_row_add(port_row_mul(PORT_A(0), PORT_B(0)), port_row_mul(PORT_A(1), PORT_B(1)));
					d = port_row_add(port_row_mul(PORT_A(2), PORT_B(2)), d);
					if (s->vector_op == 6)
						d = port_row_add(d, PORT_B(3));
					else if (s->vector_op == 7)
						d = port_row_add(port_row_mul(PORT_A(3), PORT_B(3)), d);
					PORT_ROW_PARTS(parts)
					{
						PORT_ROW_AT(s->vector_to[i]) = d;
						PORT_ROW_AT(s->output_to[i]) = d;
					}
				}
				break;
			}
#undef PORT_ROW_TO
#undef PORT_ROW_EACH
		}
		else
		{
			/* the vector operation, on the parts a write takes */
			switch (s->vector_op)
			{
			case 1:
				PORT_ROW_PARTS(parts) PORT_ROW_GROUPS vector[i][g] = PORT_A(i);
				break;
			case 2:
				PORT_ROW_PARTS(parts) PORT_ROW_GROUPS vector[i][g] = port_row_mul(PORT_A(i), PORT_B(i));
				break;
			case 3:
				PORT_ROW_PARTS(parts) PORT_ROW_GROUPS vector[i][g] = port_row_add(PORT_A(i), PORT_C(i));
				break;
			case 4:
				PORT_ROW_PARTS(parts) PORT_ROW_GROUPS
					vector[i][g] = port_row_add(port_row_mul(PORT_A(i), PORT_B(i)), PORT_C(i));
				break;
			/* the dot products, the sum in every part. The NaN each sum keeps
			   is the words' interpreter's (round 366 searched every order of
			   the products' and sums' operands on random values with NaNs
			   against it): each product A's first, the first sum the first
			   product's, then the next product's (and for the fourth part
			   the fourth product's) over the sum so far, the sum so far over
			   B's fourth part. The values are those of round 358's order */
			case 5:
				if (parts)
					PORT_ROW_GROUPS
					{
						__m128 const d = port_row_add(port_row_mul(PORT_A(2), PORT_B(2)),
							port_row_add(port_row_mul(PORT_A(0), PORT_B(0)), port_row_mul(PORT_A(1), PORT_B(1))));
						vector[0][g] = vector[1][g] = vector[2][g] = vector[3][g] = d;
					}
				break;
			case 6:
				if (parts)
					PORT_ROW_GROUPS
					{
						__m128 const d = port_row_add(port_row_add(port_row_mul(PORT_A(2), PORT_B(2)),
							port_row_add(port_row_mul(PORT_A(0), PORT_B(0)), port_row_mul(PORT_A(1), PORT_B(1)))), PORT_B(3));
						vector[0][g] = vector[1][g] = vector[2][g] = vector[3][g] = d;
					}
				break;
			case 7:
				if (parts)
					PORT_ROW_GROUPS
					{
						__m128 const d = port_row_add(port_row_mul(PORT_A(3), PORT_B(3)),
							port_row_add(port_row_mul(PORT_A(2), PORT_B(2)),
							port_row_add(port_row_mul(PORT_A(0), PORT_B(0)), port_row_mul(PORT_A(1), PORT_B(1)))));
						vector[0][g] = vector[1][g] = vector[2][g] = vector[3][g] = d;
					}
				break;
			case 8:
				PORT_ROW_GROUPS
				{
					vector[0][g] = one;
					if (parts & 4)
						vector[1][g] = port_row_mul(PORT_A(1), PORT_B(1));
					vector[2][g] = PORT_A(2);
					vector[3][g] = PORT_B(3);
				}
				break;
			case 9:
				PORT_ROW_PARTS(parts) PORT_ROW_GROUPS vector[i][g] = _mm_min_ps(PORT_A(i), PORT_B(i));
				break;
			case 10:
				PORT_ROW_PARTS(parts) PORT_ROW_GROUPS
				{
					__m128 const a = PORT_A(i), b = PORT_B(i), m = _mm_cmpge_ps(a, b);
					vector[i][g] = _mm_or_ps(_mm_and_ps(m, a), _mm_andnot_ps(m, b));
				}
				break;
			case 11:
				PORT_ROW_PARTS(parts) PORT_ROW_GROUPS vector[i][g] = _mm_and_ps(_mm_cmplt_ps(PORT_A(i), PORT_B(i)), one);
				break;
			case 12:
				PORT_ROW_PARTS(parts) PORT_ROW_GROUPS vector[i][g] = _mm_and_ps(_mm_cmpge_ps(PORT_A(i), PORT_B(i)), one);
				break;
			case 13:
				/* the address register; an output of this step's vector
				   result takes zeros, as in round 365's runner */
				PORT_ROW_GROUPS
				{
					_mm_storeu_ps(address[g], PORT_A(0));
					vector[0][g] = vector[1][g] = vector[2][g] = vector[3][g] = zero;
				}
				break;
			default:
				break;
			}
			/* the scalar operation: 1 to 4 on all lanes at once (round 358),
			   the others lane by lane through the C library, as round 365's
			   runner has them */
			if (s->scalar_op)
			{
				unsigned want = s->scalar_parts;
				if (s->scalar_op <= 4 && port_program_wide)
				{
					switch (want ? s->scalar_op : 0)
					{
					case 0:
						break;
					case 1:
						PORT_ROW_PARTS(want) PORT_ROW_GROUPS scalar[i][g] = PORT_C(i);
						break;
					case 2:
						PORT_ROW_GROUPS
						{
							__m128 const r = _mm_div_ps(one, PORT_C(0));
							scalar[0][g] = scalar[1][g] = scalar[2][g] = scalar[3][g] = r;
						}
						break;
					case 3:
						PORT_ROW_GROUPS
						{
							__m128 const least = _mm_set1_ps(5.42101e-20f), most = _mm_set1_ps(1.884467e19f);
							__m128 const sign = _mm_set1_ps(-0.0f);
							__m128 r, size, below, above;
							r = _mm_div_ps(one, PORT_C(0));
							size = _mm_andnot_ps(sign, r);
							below = _mm_cmplt_ps(size, least);
							size = _mm_or_ps(_mm_and_ps(below, least), _mm_andnot_ps(below, size));
							above = _mm_cmpgt_ps(size, most);
							size = _mm_or_ps(_mm_and_ps(above, most), _mm_andnot_ps(above, size));
							r = _mm_xor_ps(size, _mm_and_ps(_mm_cmplt_ps(r, _mm_setzero_ps()), sign));
							scalar[0][g] = scalar[1][g] = scalar[2][g] = scalar[3][g] = r;
						}
						break;
					default:
						PORT_ROW_GROUPS
						{
							__m128 const r = _mm_div_ps(one, _mm_sqrt_ps(_mm_andnot_ps(_mm_set1_ps(-0.0f), PORT_C(0))));
							scalar[0][g] = scalar[1][g] = scalar[2][g] = scalar[3][g] = r;
						}
						break;
					}
					port_program_wide_steps += (unsigned long)groups;
				}
				else
				{
					if (want)
						PORT_ROW_GROUPS
					{
						float parts4[4][4], lane[4], result[4][4];
						for (i = 0; i < 4; i++)
							_mm_storeu_ps(parts4[i], PORT_C(i));
						for (l = 0; l < 4; l++)
						{
							for (i = 0; i < 4; i++)
								lane[i] = parts4[i][l];
							port_four_scalar(s->scalar_op, lane, result[l]);
						}
						for (i = 0; i < 4; i++)
							scalar[i][g] = _mm_setr_ps(result[0][i], result[1][i], result[2][i], result[3][i]);
					}
					port_program_lane_steps += (unsigned long)groups;
				}
			}
	#undef PORT_A
	#undef PORT_B
	#undef PORT_C
	#undef PORT_ROW_AT
			/* the writes, in round 365's order */
			if (s->vector_mask)
				PORT_ROW_PARTS(s->vector_mask) PORT_ROW_GROUPS rows[s->vector_row + i][g] = vector[i][g];
			if (s->scalar_mask)
				PORT_ROW_PARTS(s->scalar_mask) PORT_ROW_GROUPS rows[s->scalar_row + i][g] = scalar[i][g];
			if (s->output_mask)
			{
				__m128 (*const value)[PORT_PROGRAM_GROUPS] = s->output_from_scalar ? scalar : vector;
				PORT_ROW_PARTS(s->output_mask) PORT_ROW_GROUPS rows[s->output_row + i][g] = value[i][g];
			}
		}
		if (s->position_back)
			for (i = 0; i < 4; i++)
				PORT_ROW_GROUPS
					rows[PORT_ROW_OUTPUT + i][g] = rows[48 + i][g];
	}
}

/* ---- a program's own code ----

   port_program_rows_steps goes through the plan at every block: each
   step's operation chosen by a switch, each part by a test of its mask,
   each operand by its place. None of that changes until another program
   is loaded, so each program gets code of its own (vertex-code.h), which
   is known by the digest of the program's instructions. Where there is
   none, and after a comparison that failed, the loops run.

   HALO2_PORT_VERTEX_CODE: unset or 1, the code runs; 0, the loops; check,
   both from the same rows, every part a vertex's result reads compared bit
   for bit, a difference counted and noted. -1 not read yet */
static int port_row_code_mode = -1;
/* blocks run by the code, programs that got some, one that is not counted
   any more, programs without, and with the check blocks compared and
   different */
static unsigned long port_row_code_counted[6];

static int port_row_code_on(void)
{
	if (port_row_code_mode < 0)
	{
		char const *code = getenv("HALO2_PORT_VERTEX_CODE");
		port_row_code_mode = code && !strcmp(code, "0") ? 0 : code && !strcmp(code, "check") ? 2 : 1;
	}
	return port_row_code_mode;
}

int port_program_code_choose(int mode)
{
	int before = port_row_code_on();
	port_row_code_mode = mode;
	port_row_count = -1;
	return before;
}

void port_program_code_counts(unsigned long counts[6])
{
	memcpy(counts, port_row_code_counted, sizeof(port_row_code_counted));
}

/* the current program's code (NULL: none, the loops run) */
#include "vertex-splits.h"
typedef vertex_run port_row_code_run;
static port_row_code_run *port_row_code;
_Static_assert(PORT_ROW_OUTPUT==64&&PORT_ROW_INPUT==128&&PORT_ROW_CONSTANT==192&&PORT_ROW_ZERO==196&&PORT_PROGRAM_GROUPS==4&&PORT_PROGRAM_SLOTS==136&&PORT_VERTEX_CONSTANTS==192,"vertex-code.c has the same numbers");

/* The game hands over a program by its instructions. The first time it gets code of its own (vertex-code.h); from then on it is known by
   the digest of its instructions and has a number: 0 to SPLITS - 1 for those that the GPU may do a part of, and the next ones as they come. */
#include <stdint.h>
#include <stdio.h>
enum { H2_PLANS=512 };
static unsigned h2_plan,h2_bad[H2_PLANS],h2_trial[H2_PLANS];
#define XXH_INLINE_ALL
#include "xxhash.h"
/* .code: 0 the quick one; 1 and 2 with the interpreter's own quotients and roots, for one vertex and for all four of a group. .refused: a bit each */
static struct H2Program { XXH64_hash_t digest; port_row_code_run *code[3]; unsigned char refused; } h2_programs[H2_PLANS];
static unsigned h2_programs_known;
static XXH64_hash_t h2_digest(unsigned count){return XXH64(port_program_memory+port_program_start,count*sizeof(*port_program_memory),0);}
static __attribute__((noinline)) port_row_code_run *h2_make(struct H2Program *p,int kind){
    static const int exact[3]={0,1,4};
    if(p->refused>>kind&1)return NULL;
    p->code[kind]=vertex_code((const uint32_t (*)[4])(port_program_memory+port_program_start),(unsigned)port_row_count,exact[kind],NULL);
    ++port_row_code_counted[p->code[kind]?1:3];
    if(!p->code[kind]){
        p->refused|=1u<<kind;
        fprintf(stderr,"H2VERT no code for a program of %d instructions: vertex-code.c, line %u\n",port_row_count,vertex_code_failed());
    }
    return p->code[kind];
}
/* The code of P, which is the program in use, or NULL. */
static inline port_row_code_run *h2_code(struct H2Program *p,int kind){return p->code[kind]?p->code[kind]:h2_make(p,kind);}
static inline port_row_code_run *h2_exact(int four){return h2_code(h2_programs+h2_plan,1+four);}
static void h2_key(void){
    if(!port_row_code_on()||!port_program_wide)return;
    if(!h2_programs_known)for(vertex_splits_begin();h2_programs_known<SPLITS;h2_programs_known++)
        h2_programs[h2_programs_known].digest=vertex_split_digest(h2_programs_known);
    const XXH64_hash_t digest=h2_digest(port_row_count);
    unsigned i=0;
    while(i<h2_programs_known&&h2_programs[i].digest!=digest)i++;
    if(i==H2_PLANS)return;
    if(i==h2_programs_known)h2_programs[h2_programs_known++].digest=digest;
    h2_plan=i;
    if(!h2_bad[i])port_row_code=h2_code(h2_programs+i,0);
}
static unsigned long h2_groups,h2_native;
static inline void h2_count_groups(int groups){
    static unsigned calls;
    h2_groups+=groups;
    if(port_row_code)h2_native+=groups;
    if((++calls&65535)==0)fprintf(stderr,"H2VERT frame %lu groups %lu native %lu checked %lu mismatch %lu\n",port_graphics.swaps,h2_groups,h2_native,port_row_code_counted[4],port_row_code_counted[5]);
}

static unsigned task_flat;
/* the textures of the mesh handed over last whose places have a fourth part of one (port_row_shape.flat) */
unsigned h2_flat(void){return task_flat;}
/* The textures whose place the program in use gives no fourth part: that is one then, and a pixel has nothing to divide by. */
static unsigned program_flat(void){
    unsigned divided=0;
    for(DWORD pc=port_program_start;pc<port_program_loaded&&pc<port_program_start+PORT_PROGRAM_SLOTS;pc++){
        if(!port_program_decoded[pc])port_program_decode(pc);
        struct port_program_step const *step=port_program_steps+pc;
        const unsigned output=step->output_address&15;
        if((step->output_mask&1)&&step->output_is_register&&(step->output_from_scalar?step->scalar_op:step->vector_op)&&output>=9&&output<=12)divided|=1u<<(output-9);
        if(step->last)break;
    }
    return ~divided&15;
}
#include "h2-raw-rows.inc"
/* the selected program made ready for its blocks: its plan, and its code */
static void port_program_rows_begin(void)
{
    struct H2RowPlan *entry=h2_row_lookup();
    if(entry){
        if(((h2_row_hits+h2_row_miss)&32767)==32767)
            fprintf(stderr,"H2PLANS shared hits %u miss %u\n",h2_row_hits,h2_row_miss);
        if(h2_row_restore(entry)){++h2_row_hits;return;}
        ++h2_row_miss;
    }
	port_row_code = NULL;
	port_program_plan_rows();
	h2_key();
    h2_row_save(entry);
}

/* HALO2_PORT_VERTEX_ROWS, read at the first block: unset or 1 the rows,
   0 round 365's runner */
static int port_program_rows_asked(void)
{
	if (port_program_rows < 0)
	{
		char const *asked = getenv("HALO2_PORT_VERTEX_ROWS");
		port_program_rows = !(asked && !strcmp(asked, "0"));
	}
	return port_program_rows;
}

/* Whether two rows of numbers are the same. (A NaN is a NaN: of its sign and its other bits, which depend on the order of the operands,
 * nothing in a picture knows.) */
static int same_numbers(const void *x,const void *y,size_t bytes){
    const float *const a=x,*const b=y;
    if(!memcmp(x,y,bytes))return 1;
    for(size_t i=0;i<bytes/sizeof *a;i++)if(memcmp(a+i,b+i,sizeof *a)&&!(a[i]!=a[i]&&b[i]!=b[i]))return 0;
    return 1;
}
/* the code's check: the block's rows run by the loops too, and every part
   a vertex's result reads compared */
static __attribute__((noinline)) void port_row_code_check(__m128 rows[PORT_ROWS][PORT_PROGRAM_GROUPS],
	float address[PORT_PROGRAM_GROUPS][4], int groups)
{
	static __m128 again[PORT_ROWS][PORT_PROGRAM_GROUPS] __attribute__((aligned(16)));
	int i, different = 0;
	memcpy(again, rows, sizeof(again));
	port_program_rows_steps(again, address, groups);
	port_row_code(rows, groups, port_graphics.vertex_constants);
	for (i = 0; i < 64; i++)
	{
		int const output = i / 4;
		if (output == 0 || ((port_row_shape.outputs & (1u << output)) && (output == 3 || output == 4 ||
			(output >= 9 && output <= 12) || ((output == 5 || output == 6) && !(i & 3)))))
			different |= !same_numbers(rows[PORT_ROW_OUTPUT + i], again[PORT_ROW_OUTPUT + i], (size_t)groups * sizeof(__m128));
	}
	port_row_code_counted[4]++;
	if (different)
	{
		port_row_code_counted[5]++;
        memcpy(rows,again,sizeof(again));
        fprintf(stderr,"H2VERT failed plan %u, falling back to interpreter\n",h2_plan);
        h2_bad[h2_plan]=1;port_row_code=NULL;
		port_graphics_note("graphics: vertex code check: a block run by the program's code and by the loops differed");
	}
}

/* the results of a group's four vertices from its lanes, as round 365's runner makes them */
static inline void h2_vertices(__m128 (*const rows)[PORT_PROGRAM_GROUPS], int g, DWORD outputs, int fog_written, int size_written,
	struct port_vertex_out *const lanes[4])
{
	__m128 const zero = _mm_setzero_ps(), one = _mm_set1_ps(1.0f);
	int i, l;
	float fog[4], size[4];
	#pragma clang loop unroll(full)
	for (i = 0; i < 7; i++)
	{
		static unsigned char const from[7] = { 0, 3, 4, 9, 10, 11, 12 };
		static size_t const place[7] = { offsetof(struct port_vertex_out, x),
			offsetof(struct port_vertex_out, color), offsetof(struct port_vertex_out, specular),
			offsetof(struct port_vertex_out, texture[0]), offsetof(struct port_vertex_out, texture[1]),
			offsetof(struct port_vertex_out, texture[2]), offsetof(struct port_vertex_out, texture[3]) };
		int const first = PORT_ROW_OUTPUT + 4 * from[i];
		__m128 x, y, z, w;
		if (from[i] && !(outputs & (1u << from[i])))
		{
			/* an output the program never writes: (0, 0, 0, 1) in
			   every lane, as the transpose of its first values gives
			   it (and the colours' clamp keeps) */
			__m128 const none = _mm_setr_ps(0.0f, 0.0f, 0.0f, 1.0f);
			_mm_storeu_ps((float *)((char *)lanes[0] + place[i]), none);
			_mm_storeu_ps((float *)((char *)lanes[1] + place[i]), none);
			_mm_storeu_ps((float *)((char *)lanes[2] + place[i]), none);
			_mm_storeu_ps((float *)((char *)lanes[3] + place[i]), none);
			continue;
		}
		x = rows[first][g], y = rows[first + 1][g], z = rows[first + 2][g], w = rows[first + 3][g];
		_MM_TRANSPOSE4_PS(x, y, z, w);
		if (i == 1 || i == 2)
		{
			__m128 v[4];
			int k;
			v[0] = x, v[1] = y, v[2] = z, v[3] = w;
			for (k = 0; k < 4; k++)
			{
				__m128 above = _mm_cmpgt_ps(v[k], one), below = _mm_cmplt_ps(v[k], zero);
				v[k] = _mm_andnot_ps(below, _mm_or_ps(_mm_and_ps(above, one), _mm_andnot_ps(above, v[k])));
			}
			x = v[0], y = v[1], z = v[2], w = v[3];
		}
		_mm_storeu_ps((float *)((char *)lanes[0] + place[i]), x);
		_mm_storeu_ps((float *)((char *)lanes[1] + place[i]), y);
		_mm_storeu_ps((float *)((char *)lanes[2] + place[i]), z);
		_mm_storeu_ps((float *)((char *)lanes[3] + place[i]), w);
	}
	_mm_storeu_ps(fog, fog_written ? rows[PORT_ROW_OUTPUT + 20][g] : one);
	_mm_storeu_ps(size, size_written ? rows[PORT_ROW_OUTPUT + 24][g] : one);
	for (l = 0; l < 4; l++)
	{
		lanes[l]->fog = port_fog_end(fog[l]);
		lanes[l]->point_size = size[l];
	}
}
/* fill: round 368: where not NULL, it fills the input registers' rows
   itself (what: its own), and inputs is not read */
static void port_program_run_rows(float const (*const inputs[])[4], port_program_fill *fill, void const *what,
	struct port_vertex_out *const outs[], int groups, int *fog_out)
{
	__m128 rows[PORT_ROWS][PORT_PROGRAM_GROUPS] __attribute__((aligned(16)));
	float address[PORT_PROGRAM_GROUPS][4];
	DWORD read = port_program_four_inputs;
	__m128 const zero = _mm_setzero_ps(), one = _mm_set1_ps(1.0f);
	int i, g;
	if (port_row_count < 0 || port_row_at != port_program_start)
		port_program_rows_begin();
	h2_count_groups(groups);
	for (g = 0; g < groups; g++)
	{
		address[g][0] = address[g][1] = address[g][2] = address[g][3] = 0.0f;
		for (i = 0; i < 4; i++)
			rows[PORT_ROW_ZERO + i][g] = zero;
	}
	/* round 368: the temporaries' and outputs' parts something reads before
	   the program writes them (the plan's), the temporaries' 0, the
	   outputs' (0, 0, 0, 1), as in round 365's runner */
	for (i = 0; i < port_row_shape.zero_count; i++)
		for (g = 0; g < groups; g++)
			rows[port_row_shape.zeros[i]][g] = zero;
	for (i = 0; i < port_row_shape.one_count; i++)
		for (g = 0; g < groups; g++)
			rows[port_row_shape.ones[i]][g] = one;
	/* the input registers the program reads, lane by lane into parts */
	if (fill)
		fill(what, 4 * groups, read, (float *)rows[PORT_ROW_INPUT]);
	for (g = 0; !fill && g < groups; g++)
	{
		float const (*const *lanes)[4] = inputs + 4 * g;
		for (i = 0; i < PORT_VERTEX_REGISTERS; i++)
			if (read & (1u << i))
			{
				__m128 x = _mm_loadu_ps(lanes[0][i]), y = _mm_loadu_ps(lanes[1][i]);
				__m128 z = _mm_loadu_ps(lanes[2][i]), w = _mm_loadu_ps(lanes[3][i]);
				_MM_TRANSPOSE4_PS(x, y, z, w);
				rows[PORT_ROW_INPUT + 4 * i][g] = x;
				rows[PORT_ROW_INPUT + 4 * i + 1][g] = y;
				rows[PORT_ROW_INPUT + 4 * i + 2][g] = z;
				rows[PORT_ROW_INPUT + 4 * i + 3][g] = w;
			}
	}
	/* round 368: the program's own code (with its check, the loops too) */
	if (port_row_code)
	{
		if (port_row_code_mode == 2 || h2_trial[h2_plan]++<64)
			port_row_code_check(rows, address, groups);
		else
		{
			port_row_code(rows, groups, port_graphics.vertex_constants);
			port_program_wide_steps += (unsigned long)(port_row_shape.wide_steps * groups);
			port_program_lane_steps += (unsigned long)(port_row_shape.lane_steps * groups);
		}
		port_row_code_counted[0]++;
	}
	/* a full block's group count known to the compiler */
	else if (groups == PORT_PROGRAM_GROUPS)
		port_program_rows_steps(rows, address, PORT_PROGRAM_GROUPS);
	else
		port_program_rows_steps(rows, address, groups);
	for (g = 0; g < groups; g++)
		h2_vertices(rows, g, port_row_shape.outputs, port_row_shape.fog, port_row_shape.size, outs + 4 * g);
	*fog_out = port_row_shape.fog;
}
#undef PORT_ROW_GROUPS
#undef PORT_ROW_PARTS

#include "h2-precise.inc"
int port_program_run(float const inputs[PORT_VERTEX_REGISTERS][4], struct port_vertex_out *out)
{
	int fog_written = 0, mode = port_program_mode_asked();
	port_program_runs++;
	if (mode == 0)
		port_program_run_words(inputs, out, &fog_written);
	else
	{
        if(mode==1&&h2_try_single(inputs,out,&fog_written)){
            ++h2_single_hits;
        }else{
            ++h2_single_misses;
            port_program_run_steps(inputs, out, &fog_written);
        }
        if(h2_single_hits+h2_single_misses && !((h2_single_hits+h2_single_misses)&16383)){
            fprintf(stderr,"H2SINGLE native %u serial %u checked %u differences %u\n",
                    h2_single_hits,h2_single_misses,h2_single_checked,h2_single_errors);
        }
		if (mode == 2 && !port_program_writes_constants())
		{
			struct port_vertex_out words;
			int fog_words = 0;
			unsigned long faults = port_program_faults;
			memset(&words, 0, sizeof(words));
			port_program_run_words(inputs, &words, &fog_words);
			port_program_faults = faults;
			port_program_checked++;
			if (memcmp(&words, out, sizeof(words)) != 0 || fog_words != fog_written)
			{
				port_program_different++;
				port_graphics_note("graphics: vertex plan check: a vertex the decoded program and the words' "
					"interpreter ran differently");
			}
		}
	}
	if (!fog_written)
		port_pixel_counts.fog_unwritten++;
	return 1;
}

/* round 365: n vertices (1 to PORT_PROGRAM_BLOCK) at once, in groups of
   four; the lanes past n up to the next multiple of four repeat lane 0
   and their results go nowhere. Round 368: with fill, the rows' inputs
   filled by it, and inputs NULL (port_program_run_filled) */
static int port_program_block(float const (*const inputs[])[4], port_program_fill *fill, void const *what,
	struct port_vertex_out *const outs[], int n)
{
	int fog_written = 0, l, groups = (n + 3) / 4, mode = port_program_mode_asked();
	if (port_program_rows < 0)
		port_program_rows_asked();
	if (port_program_rows)
	{
		port_program_run_rows(inputs, fill, what, outs, groups, &fog_written);
		port_program_row_blocks++;
	}
	else
	{
		port_program_run_steps_block(inputs, outs, groups, &fog_written);
		port_program_group_blocks++;
	}
	port_program_runs += (unsigned long)n;
	port_program_four_runs += (unsigned long)groups;
	port_program_four_lanes += (unsigned long)n;
	port_program_blocks++;
	for (l = 0; l < n; l++)
	{
		if (mode == 2)
		{
			struct port_vertex_out words;
			int fog_words = 0;
			unsigned long faults = port_program_faults;
			memset(&words, 0, sizeof(words));
			port_program_run_words(inputs[l], &words, &fog_words);
			port_program_faults = faults;
			port_program_checked++;
			if (memcmp(&words, outs[l], sizeof(words)) != 0 || fog_words != fog_written)
			{
				port_program_different++;
				port_graphics_note("graphics: vertex plan check: a vertex the decoded program run four at once "
					"and the words' interpreter ran differently");
			}
		}
		if (!fog_written)
			port_pixel_counts.fog_unwritten++;
	}
	return 1;
}

int port_program_run_block(float const (*const inputs[])[4], struct port_vertex_out *const outs[], int n)
{
	return port_program_block(inputs, NULL, NULL, outs, n);
}

/* round 368: whether a block may be run with its inputs filled straight
   into the rows (port_program_run_filled): the rows are the blocks'
   runner, and no check wants each vertex's own registers */
int port_program_rows_ready(void)
{
	return port_program_rows_asked() && port_program_mode_asked() == 1;
}

int port_program_run_filled(port_program_fill *fill, void const *what, struct port_vertex_out *const outs[], int n)
{
	return port_program_block(NULL, fill, what, outs, n);
}

/* round 366: the block runner the next blocks take (1 the rows, 0 round
   365's runner, as HALO2_PORT_VERTEX_ROWS chooses at the first block),
   the one before returned (host/program_test.c runs both on the same
   blocks); the blocks each has run, and the plans made (one at the first
   block after a program is loaded or another selected) */
int port_program_rows_choose(int rows)
{
	int before = port_program_rows_asked();
	port_program_rows = rows ? 1 : 0;
	return before;
}

void port_program_row_counts(unsigned long *rows, unsigned long *groups, unsigned long *plans)
{
	*rows = port_program_row_blocks;
	*groups = port_program_group_blocks;
	*plans = port_program_row_plans;
}

/* round 357: n vertices (1 to 4) at once; the lanes past n repeat lane 0
   and their results go nowhere (round 365: a block of one group) */
int port_program_run_four(float const (*const inputs[4])[4], struct port_vertex_out *const outs[4], int n)
{
	return port_program_run_block(inputs, outs, n);
}

/* round 365: the vertices a stream draw gathers for one block:
   PORT_PROGRAM_BLOCK; HALO2_PORT_VERTEX_BLOCK=n, n of them (rounded down
   to a multiple of four, within 4 and PORT_PROGRAM_BLOCK); 0, four (one
   group, as rounds 357 to 364) */
int port_program_block_lanes(void)
{
	static int lanes;
	if (!lanes)
	{
		char const *block = getenv("HALO2_PORT_VERTEX_BLOCK");
		long asked = block && *block ? strtol(block, NULL, 10) : PORT_PROGRAM_BLOCK;
		if (asked < 4)
			asked = 4;
		if (asked > PORT_PROGRAM_BLOCK)
			asked = PORT_PROGRAM_BLOCK;
		lanes = (int)(asked & ~3L);
	}
	return lanes;
}

/* round 365: the blocks run (a block of one group counts as one) */
unsigned long port_program_block_count(void)
{
	return port_program_blocks;
}

void port_program_four_counts(unsigned long *runs, unsigned long *lanes)
{
	*runs = port_program_four_runs;
	*lanes = port_program_four_lanes;
}

/* round 358: the four-lane run's scalar steps done on all lanes at once
   and lane by lane */
void port_program_wide_counts(unsigned long *wide, unsigned long *lanes)
{
	*wide = port_program_wide_steps;
	*lanes = port_program_lane_steps;
}

void port_program_check_counts(unsigned long *checked, unsigned long *different)
{
	*checked = port_program_checked;
	*different = port_program_different;
}

void h2_native_run(float const (*const inputs[])[4], port_program_fill *fill, void const *what,
	struct port_vertex_out *const outs[], int groups, int *fog_out)
{
	__m128 rows[PORT_ROWS][PORT_PROGRAM_GROUPS] __attribute__((aligned(16)));
	float address[PORT_PROGRAM_GROUPS][4];
	DWORD read = port_program_four_inputs;
	int g;
	fill(what,4*groups,read,(float *)rows[PORT_ROW_INPUT]);
	port_row_code(rows,groups,port_graphics.vertex_constants);
	for (g = 0; g < groups; g++)
		h2_vertices(rows, g, port_row_shape.outputs, port_row_shape.fog, port_row_shape.size, outs + 4 * g);
	*fog_out = port_row_shape.fog;
}
unsigned h2_native_key(unsigned char *out,unsigned *size,unsigned *wanted){
    static struct {int ready,first,last;} ranges[H2_PLANS];
    if(!ranges[h2_plan].ready){
        int lo=PORT_VERTEX_CONSTANTS,hi=-1;
        for(int i=0;i<port_row_count;++i){
            const struct port_row_step *s=port_row_steps+i;
            if(s->constant==2){lo=0;hi=PORT_VERTEX_CONSTANTS-1;break;}
            if(s->constant==1 && s->constant_index>=0 && s->constant_index<PORT_VERTEX_CONSTANTS){
                if(s->constant_index<lo)lo=s->constant_index;
                if(s->constant_index>hi)hi=s->constant_index;
            }
        }
        ranges[h2_plan].first=lo;ranges[h2_plan].last=hi;ranges[h2_plan].ready=1;
    }
    unsigned char *start=out;
    unsigned meta[]={h2_plan,port_program_four_inputs,port_row_shape.outputs,port_row_shape.fog,port_row_shape.size};
    memcpy(out,meta,sizeof(meta));out+=sizeof(meta);
    *wanted=port_program_four_inputs;
    int lo=ranges[h2_plan].first,hi=ranges[h2_plan].last;
    if(lo<=hi){
        unsigned bytes=(hi-lo+1)*sizeof(port_graphics.vertex_constants[0]);
        memcpy(out,port_graphics.vertex_constants+lo,bytes);out+=bytes;
    }
    *size=out-start;
    return h2_plan;
}
int h2_native_ready(void){
    if(port_row_count<0||port_row_at!=port_program_start)port_program_rows_begin();
    return port_row_code && port_row_code_mode!=2 && !h2_bad[h2_plan] && h2_trial[h2_plan]>=64;
}


/* Only the producer reads the mutable program state or the original streams.
 * The helper sees private blocks of inputs and a copy of any constants it can use.
 * The destination is a still-owned contiguous slice of the GL vertex ring. */
#include <pthread.h>
#include <sys/prctl.h>
#include <semaphore.h>
#include <errno.h>
#include <math.h>
#include <stdatomic.h>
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
enum { TASK_N=256, MAX_RUN=1536 };
struct Route103 {
    unsigned planPlusOne,base,alt;
    unsigned ordinal110;
    float packed[32];
    int (*choose)(struct Route103*,unsigned);
    const void *pixel;
    unsigned light;
};
extern _Thread_local struct Route103 *ask103;
struct __attribute__((aligned(64))) H2Task {
    port_row_code_run *ordinary103;
    unsigned savedOutputs103;
    unsigned limit108,invalid108;
    struct Route103 *route103;
    float constants[PORT_VERTEX_CONSTANTS][4];
    struct port_vertex_out *out;
    port_row_code_run *run;
    sem_t *ready;
    unsigned *bad;
    unsigned n,outputs,fog,size,verify,box;     /* box: box_program */
    unsigned mark,expected;                     /* early_known; whether the draw should be outside */
    struct H2Packed packed;
    struct port_vertex_out *check;
};
#include <stddef.h>
_Static_assert(offsetof(struct H2Task,packed.data)<4096,"header outside first page");
/* One producer owns this directory. Only verified jobs need a reference
 * copy. The comparison is done before the job's place is free. Unsigned
 * wrap can conservatively decline an old slot, never accept a live one. */
enum { CHECKS1435=128 };
static struct port_vertex_out global1435[CHECKS1435][MAX_RUN] __attribute__((aligned(64)));
struct Check1435 { unsigned cursor,valid; };
static struct Check1435 loan1435[CHECKS1435];
static unsigned slot1435;
static struct port_vertex_out *reserve1435(unsigned cursor,unsigned active) {
    const unsigned i=slot1435&(CHECKS1435-1u);
    const struct Check1435 *p=loan1435+i;
    if(p->valid && cursor-p->cursor<=active)return NULL;
    return global1435[i];
}
static void publish1435(unsigned cursor) {
    const unsigned i=slot1435++&(CHECKS1435-1u);
    loan1435[i]=(struct Check1435){cursor,1};
}

static struct H2Task tasks[TASK_N] __attribute__((aligned(64)));
/* One producer. A task remains live until it is done (stamps).
 * Each tentative allocation has room for the largest accepted packet.
 * Only a successful pack advances the producer, by the actual padded size.
 * Oldest and head are unsigned byte cursors, at most ARENA682 apart. */
enum { MAX682=65536u, ARENA682=2097152u };
_Static_assert(TASK_N==256 && !(ARENA682&(ARENA682-1)) && ARENA682>=MAX682,"capacity");
static unsigned char pool682[ARENA682] __attribute__((aligned(64)));
static unsigned char spare682[TASK_N][MAX682] __attribute__((aligned(64)));
static unsigned begin682[TASK_N],head682;
struct plan682 { unsigned char *ptr; unsigned start,inside; };
static inline struct plan682 reserve682(unsigned serial,unsigned active){
    const unsigned old=active?begin682[(serial-active)%TASK_N]:head682;
    unsigned next=head682;
    const unsigned left=ARENA682-(next&(ARENA682-1));
    if(left<MAX682) next+=left;
    if(next-old>ARENA682-MAX682)
        return (struct plan682){spare682[serial%TASK_N],head682,0};
    return (struct plan682){pool682+(next&(ARENA682-1)),next,1};
}
static inline void finish682(struct plan682 p,unsigned serial,unsigned used){
    if(used>MAX682)abort();
    begin682[serial%TASK_N]=head682;
    if(p.inside)head682=p.start+((used+63u)&~63u);
}

_Static_assert(sizeof(struct H2Task)<=4096,"compact header");

/* One producer, which looks at the stamps before it changes any storage. If
 * fewer than HOT656 jobs remain live, the previous job with this ordinal
 * modulo HOT656 is done. Longer bursts keep their 256-slot backing.
 * Failed packs never publish a pointer or advance the ordinal. */
enum { HOT656=16 };
_Static_assert(TASK_N==256 && (HOT656&(HOT656-1))==0 && !(TASK_N%HOT656),"queue sizes");
static struct H2Task hot656[HOT656] __attribute__((aligned(64)));
static struct H2Task *pending656[TASK_N] __attribute__((aligned(64)));
static inline struct H2Task *choose656(unsigned cursor,unsigned active){
    return active<HOT656?hot656+cursor%HOT656:tasks+cursor%TASK_N;
}
static inline void link656(unsigned cursor,struct H2Task *slot){
    pending656[cursor%TASK_N]=slot;
}
static inline struct H2Task *read656(unsigned cursor){
    return pending656[cursor%TASK_N];
}

/* Who works a job out: the worker takes them in order, the graphics thread those it is waiting for (h2_help). A job's stamp is four
 * times its ordinal, one more once somebody has taken it, two more when it is done and its place may be used again. */
static atomic_uint stamps[TASK_N];
static inline int take(unsigned at){
    unsigned free=at*4u;
    return atomic_compare_exchange_strong_explicit(&stamps[at%TASK_N],&free,at*4u+1u,memory_order_acquire,memory_order_relaxed);
}
static inline void finished(unsigned at){atomic_store_explicit(&stamps[at%TASK_N],at*4u+2u,memory_order_release);}
static inline int is_finished(unsigned at){return atomic_load_explicit(&stamps[at%TASK_N],memory_order_acquire)==at*4u+2u;}

static sem_t todo;
/* The producer wakes a sleeping transform thread at a short burst. The
 * consumer can request even one outstanding job before waiting for it.
 * A set bell belongs to one signal or the worker draining that signal.
 * Test outstanding a second time after releasing it to avoid lost wakes. */
/* Keep the same FIFO and publish every job. Only the producer mutates
 * room1411 (all jobs before it are done), only the worker mutates
 * seen1411. The old tail always overestimates pending work, so it is safe
 * below either reuse limit. */
struct Line1411 { _Alignas(64) atomic_uint value; };
struct Local1411 { _Alignas(64) unsigned value; };
static struct Line1411 write1411;
static struct Local1411 room1411,seen1411;
static inline unsigned refresh1411(unsigned head){
    unsigned tail=room1411.value;
    while(tail!=head&&is_finished(tail))++tail;
    room1411.value=tail;
    return head-tail;
}
static inline unsigned active1411(unsigned head){
    unsigned used=head-room1411.value;
    if(used>=TASK_N || (used>=16u && !(head&3u)))return refresh1411(head);
    return used;
}
static inline void announce1411(unsigned head){
    // Every fourth publication pairs with the bell check on the worker.
    // Intervening jobs can also be observed and explicitly requested by GL.
    if(!(head&3u))atomic_store_explicit(&write1411.value,head,memory_order_seq_cst);
    else atomic_store_explicit(&write1411.value,head,memory_order_release);
}
static inline unsigned pending1411(unsigned tail){
    unsigned h=seen1411.value;
    if(h==tail){
        h=atomic_load_explicit(&write1411.value,memory_order_seq_cst);
        seen1411.value=h;
    }
    return h-tail;
}

static atomic_uint bell;
void h2_native_request_transform(void){
    if(!atomic_exchange(&bell,1))sem_post(&todo);
}
static pthread_t executor;
static int pending_start=-1;
static unsigned enqueue_cursor,dequeue_cursor;
static atomic_uint ending,failed_task;
static atomic_uint checks,issues,splits_off;             /* .splits_off: a shorter program was wrong: from now on the whole ones only */
#include "h2-lanes.inc"
#include "h2-edges.inc"
#include "gl/h2-gpu-color16.inc"
#include "h2-pack.inc"
static inline uint32x4_t h2_job_block(struct H2Task *t,unsigned start,unsigned take,struct port_vertex_out *out){
    struct port_vertex_out extra[3];
    uint32x4_t invalid=vdupq_n_u32(0);
    int groups=(take+3)/4;
    __m128 rows[PORT_ROWS][PORT_PROGRAM_GROUPS] __attribute__((aligned(16)));
    t->packed.decode(&t->packed,start,groups*4,(float*)rows[PORT_ROW_INPUT]);
    __m128 const zero=_mm_setzero_ps(),one=_mm_set1_ps(1.f);
    int i,g,l;
    t->run(rows,groups,t->constants);
    const int hybrid108=t->ordinary103&&t->ordinary103!=t->run;
    uint32x4_t peak108=vdupq_n_u32(0);
    /* each vertex's result from its lanes, as round 365's runner makes it */
	for (g = 0; g < groups; g++)
	{
		unsigned n=take-4*g;
        struct port_vertex_out *base=out+4*g;
        struct port_vertex_out *const lanes[4]={base,n>1?base+1:extra,n>2?base+2:extra+1,n>3?base+3:extra+2};
        invalid=vorrq_u32(invalid,h2_bad_lanes(rows[PORT_ROW_OUTPUT][g],rows[PORT_ROW_OUTPUT+1][g],
            rows[PORT_ROW_OUTPUT+3][g],n));
		float fog[4], size[4];
		#pragma clang loop unroll(full)
		for (i = 0; i < 7; i++)
		{
			static unsigned char const from[7] = { 0, 3, 4, 9, 10, 11, 12 };
			static size_t const place[7] = { offsetof(struct port_vertex_out, x),
				offsetof(struct port_vertex_out, color), offsetof(struct port_vertex_out, specular),
				offsetof(struct port_vertex_out, texture[0]), offsetof(struct port_vertex_out, texture[1]),
				offsetof(struct port_vertex_out, texture[2]), offsetof(struct port_vertex_out, texture[3]) };
			int const first = PORT_ROW_OUTPUT + 4 * from[i];
			__m128 x, y, z, w;
			if (from[i] && !(t->outputs & (1u << from[i])))
			{
				/* an output the program never writes: (0, 0, 0, 1) in
				   every lane, as the transpose of its first values gives
				   it (and the colours' clamp keeps) */
				__m128 const none = _mm_setr_ps(0.0f, 0.0f, 0.0f, 1.0f);
				_mm_storeu_ps((float *)((char *)lanes[0] + place[i]), none);
				_mm_storeu_ps((float *)((char *)lanes[1] + place[i]), none);
				_mm_storeu_ps((float *)((char *)lanes[2] + place[i]), none);
				_mm_storeu_ps((float *)((char *)lanes[3] + place[i]), none);
				continue;
			}
			x = rows[first][g], y = rows[first + 1][g], z = rows[first + 2][g], w = rows[first + 3][g];
			_MM_TRANSPOSE4_PS(x, y, z, w);
			if(hybrid108&&i>=1){
                uint32x4_t xy=vmaxq_u32(vshlq_n_u32(vreinterpretq_u32_f32(x),1),vshlq_n_u32(vreinterpretq_u32_f32(y),1));
                uint32x4_t zw=vmaxq_u32(vshlq_n_u32(vreinterpretq_u32_f32(z),1),vshlq_n_u32(vreinterpretq_u32_f32(w),1));
                peak108=vmaxq_u32(peak108,vmaxq_u32(xy,zw));
            }
            if (!hybrid108 && (i == 1 || i == 2))
			{
				__m128 v[4];
				int k;
				v[0] = x, v[1] = y, v[2] = z, v[3] = w;
				for (k = 0; k < 4; k++)
				{
					__m128 above = _mm_cmpgt_ps(v[k], one), below = _mm_cmplt_ps(v[k], zero);
					v[k] = _mm_andnot_ps(below, _mm_or_ps(_mm_and_ps(above, one), _mm_andnot_ps(above, v[k])));
				}
				x = v[0], y = v[1], z = v[2], w = v[3];
			}
			_mm_storeu_ps((float *)((char *)lanes[0] + place[i]), x);
			_mm_storeu_ps((float *)((char *)lanes[1] + place[i]), y);
			_mm_storeu_ps((float *)((char *)lanes[2] + place[i]), z);
			_mm_storeu_ps((float *)((char *)lanes[3] + place[i]), w);
		}
		_mm_storeu_ps(fog, t->fog ? rows[PORT_ROW_OUTPUT + 20][g] : one);
		_mm_storeu_ps(size, t->size ? rows[PORT_ROW_OUTPUT + 24][g] : one);
		for (l = 0; l < 4; l++)
		{
			lanes[l]->fog = port_fog_end(fog[l]);
			lanes[l]->point_size = size[l];
		}
	}
	
    if(hybrid108){
        uint32x2_t m108=vmax_u32(vget_low_u32(peak108),vget_high_u32(peak108));
        t->invalid108|=vget_lane_u32(vpmax_u32(m108,m108),0)>=(t->limit108<<1);
    }
    return invalid;
}

#include "h2-box.inc"

static inline void finish1206(struct H2Task *job){
    struct Route103 *selected=job->route103;
    if(!selected)return;
    unsigned plan=job->savedOutputs103;
    job->ordinary103=NULL;
    if(!atomic_load_explicit(&splits_off,memory_order_relaxed)&&selected->choose(selected,plan)){
        const struct vertex_split *info=&vertex_splits[plan];
        job->ordinary103=job->run;
        job->savedOutputs103=job->outputs;
        job->route103=selected;
        job->limit108=info->limit;
        job->invalid108=0;
        for(unsigned k=0;k<info->constants;k++){
            unsigned i=info->slots[k];
            selected->packed[k]=job->constants[i>>2][i&3u];
            unsigned bits108;
            memcpy(&bits108,selected->packed+k,4);
            job->invalid108|=(bits108&0x7fffffffu)>=info->limit;
        }
        if(info->constants<32)memset(selected->packed+info->constants,0,(32-info->constants)*sizeof(*selected->packed));
        job->run=info->run;
        job->outputs|=0x1e18u;
    }
}
static int replay1630(float const inputs[PORT_VERTEX_REGISTERS][4], struct port_vertex_out *out,
	int *fog_out,const float bank[192][4],const struct port_program_step *decoded,unsigned length)
{
	float temporaries[16][4];
	float outputs[16][4];
	float address = 0.0f;
	DWORD pc=0,steps=0;
	int i, fog_written = 0, size_written = 0;
	memset(temporaries, 0, sizeof(temporaries));
	for (i = 0; i < 16; i++)
	{
		outputs[i][0] = outputs[i][1] = outputs[i][2] = 0.0f;
		outputs[i][3] = 1.0f;
	}
	while (pc<length && steps++ < PORT_PROGRAM_SLOTS)
	{
		struct port_program_step const *step;
		float a[4], b[4], c[4], vector[4], scalar[4], s;
		float const *constant, *input;
		long constant_index;
		DWORD vector_op, scalar_op;
		step=decoded+pc;
		vector_op = step->vector_op;
		scalar_op = step->scalar_op;
		/* temporary 12 is the position output (copied only where the
		   instruction reads or writes it: it is read nowhere else) */
		if (step->position)
			memcpy(temporaries[12], outputs[0], sizeof(outputs[0]));
		constant_index = step->constant_index;
		if (step->indexed)
			constant_index += (long)port_floorf(address);
		{
			static float const zero[4];
			constant = constant_index >= 0 && constant_index < PORT_VERTEX_CONSTANTS ?
				bank[constant_index] : zero;
		}
		input = inputs[step->input];
		/* only the operands the operations read (the others have no
		   effect) */
		if (step->reads & 1)
			port_program_fetch(a, &step->a, (float const (*)[4])temporaries, input, constant);
		if (step->reads & 2)
			port_program_fetch(b, &step->b, (float const (*)[4])temporaries, input, constant);
		if (step->reads & 4)
			port_program_fetch(c, &step->c, (float const (*)[4])temporaries, input, constant);
		/* the vector result is all written by operations 1 to 12; else
		   zeros, as the words' interpreter has it */
		if (vector_op == 0 || vector_op > 12)
			memset(vector, 0, sizeof(vector));
		switch (vector_op)
		{
		case 0: break;                                     /* none */
		case 1: memcpy(vector, a, sizeof(vector)); break;  /* move */
		case 2: for (i = 0; i < 4; i++) vector[i] = a[i] * b[i]; break;
		case 3: for (i = 0; i < 4; i++) vector[i] = a[i] + c[i]; break;
		case 4: for (i = 0; i < 4; i++) vector[i] = a[i] * b[i] + c[i]; break;
		case 5: vector[0] = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
			vector[1] = vector[2] = vector[3] = vector[0]; break;
		case 6: vector[0] = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + b[3];
			vector[1] = vector[2] = vector[3] = vector[0]; break;
		case 7: vector[0] = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
			vector[1] = vector[2] = vector[3] = vector[0]; break;
		case 8: vector[0] = 1.0f; vector[1] = a[1] * b[1]; vector[2] = a[2]; vector[3] = b[3]; break;
		case 9: for (i = 0; i < 4; i++) vector[i] = a[i] < b[i] ? a[i] : b[i]; break;
		case 10: for (i = 0; i < 4; i++) vector[i] = a[i] >= b[i] ? a[i] : b[i]; break;
		case 11: for (i = 0; i < 4; i++) vector[i] = a[i] < b[i] ? 1.0f : 0.0f; break;
		case 12: for (i = 0; i < 4; i++) vector[i] = a[i] >= b[i] ? 1.0f : 0.0f; break;
		case 13: address = a[0]; break;                    /* the address register */
		default:
			abort();
			break;
		}
		/* the scalar result is read only when there is a scalar
		   operation, which writes all of it */
		switch (scalar_op)
		{
		case 0: break;
		case 1: memcpy(scalar, c, sizeof(scalar)); break;
		case 2: s = c[0]; scalar[0] = scalar[1] = scalar[2] = scalar[3] = 1.0f / s; break;
		case 3: s = c[0]; scalar[0] = scalar[1] = scalar[2] = scalar[3] = port_rcc(s); break;
		case 4: s = c[0]; scalar[0] = scalar[1] = scalar[2] = scalar[3] = 1.0f / sqrtf(fabsf(s)); break;
		case 5:
			s = c[0];
			scalar[0] = exp2f(port_floorf(s));
			scalar[1] = s - port_floorf(s);
			scalar[2] = exp2f(s);
			scalar[3] = 1.0f;
			break;
		case 6:
			s = c[0];
			if (s == 0.0f)
			{
				scalar[0] = scalar[2] = -INFINITY;
				scalar[1] = 1.0f;
			}
			else
			{
				float e = port_floorf(log2f(fabsf(s)));
				scalar[0] = e;
				scalar[1] = fabsf(s) / exp2f(e);
				scalar[2] = log2f(fabsf(s));
			}
			scalar[3] = 1.0f;
			break;
		case 7:
		{
			float power = c[3] < -127.9961f ? -127.9961f : c[3] > 127.9961f ? 127.9961f : c[3];
			scalar[0] = scalar[3] = 1.0f;
			scalar[1] = c[0] > 0.0f ? c[0] : 0.0f;
			scalar[2] = c[0] > 0.0f && c[1] > 0.0f ? powf(c[1], power) : 0.0f;
			break;
		}
		}
		/* the results, as the words' interpreter writes them */
		if (vector_op && vector_op != 13 && step->vector_mask)
			port_write(temporaries[step->result_temporary], vector, step->vector_mask);
		if (scalar_op && step->scalar_mask)
			port_write(temporaries[vector_op ? 1 : step->result_temporary], scalar, step->scalar_mask);
		if (step->output_mask && (step->output_from_scalar ? scalar_op != 0 : vector_op != 0))
		{
			float const *value = step->output_from_scalar ? scalar : vector;
			DWORD output_address = step->output_address;
			if (step->output_is_register)
			{
				port_write(outputs[output_address & 15], value, step->output_mask);
				/* output 5 is the fog output, 6 the point size */
				if ((output_address & 15) == 5)
					fog_written = 1;
				if ((output_address & 15) == 6)
					size_written = 1;
			}
			else if (output_address < PORT_VERTEX_CONSTANTS)
				abort();
		}
		/* a write to temporary 12 is a write to the position */
		if ((vector_op && vector_op != 13 && step->vector_mask && step->result_temporary == 12) ||
			(scalar_op && step->scalar_mask && !(vector_op && step->vector_mask) && step->result_temporary == 12))
			memcpy(outputs[0], temporaries[12], sizeof(outputs[0]));
		if (step->last)
			break;
		pc++;
	}
	port_program_outputs((float const (*)[4])outputs, fog_written, size_written, out);
	*fog_out = fog_written;
	return 1;
}
static inline void attrs1630(const DWORD *w,float (*r)[4]){
    memcpy(r[1],w+1,16);
    memcpy(r[2],w+6,8);r[2][2]=0.f;r[2][3]=1.f;
    memcpy(r[4],w+9,16);
    memcpy(r[5],w+14,8);r[5][2]=0.f;r[5][3]=1.f;
    for(unsigned j=0;j<4;j++)r[8][j]=(float)((w[17]>>(8*j))&255)/255.f;
    memcpy(r[3],w+19,16);
    memcpy(r[6],w+24,16);
    memcpy(r[7],w+29,16);
}
// The draw producer owns these counters. Every eligible packet is copied
// into the same fenced arena which backs the existing transform queue.
struct Shader1630 {
    unsigned plan,length,seen,checked,flat,inputs,outputs;
    int fog,size;
    port_row_code_run *run;
    struct port_program_step steps[PORT_PROGRAM_SLOTS];
};
static struct Shader1630 shaders1630[32];
static unsigned count1630;
/* The place of the program in use among them, or -1: a worker may have it when its code has done 2048 single vertices like the interpreter. */
static int shader1630(void){
    if(literal_current>=0)return literal_current;
    if(!h2_single_ready()||h2_seen_single[h2_plan]<2048||!h2_exact(1))return -1;
    unsigned k=0;
    while(k<count1630&&shaders1630[k].plan!=h2_plan)k++;
    if(k==sizeof(shaders1630)/sizeof(*shaders1630))return -1;
    if(k==count1630){
        struct Shader1630 *p=&shaders1630[count1630++];
        p->plan=h2_plan;p->length=(unsigned)port_row_count;p->run=h2_exact(1);p->flat=program_flat();
        p->inputs=port_program_four_inputs;p->outputs=port_row_shape.outputs;p->fog=port_row_shape.fog;p->size=port_row_shape.size;
        for(unsigned j=0;j<p->length;j++){
            const unsigned at=port_program_start+j;
            if(!port_program_decoded[at])port_program_decode(at);
            p->steps[j]=port_program_steps[at];
        }
    }
    return literal_current=(int)k;
}
static unsigned accepted1630,verified1630,vertices1630,attempt1630,notready1630,back1630;
_Static_assert(PORT_VERTEX_REGISTERS==16 && PORT_VERTEX_CONSTANTS==192 && sizeof(DWORD)==4,"immutable packet layout");
static int pack1630(struct H2Packed *p,unsigned n,unsigned unused,const UINT *src){
    if(!src||!n||n%4||n>128)abort();
    p->count=n;
    p->decode=NULL;
    p->mask=(unsigned)literal_current;
    if(p->mask>=count1630)abort();
    memcpy(p->registers,port_graphics.vertex_registers,sizeof p->registers);
    p->used1447=n/4*46*sizeof(DWORD);
    memcpy(p->data,src,p->used1447);
    return 1;
}
static inline void place1630(float (*reg)[4],unsigned k){
    reg[0][0]=(float)(k==1||k==2);
    reg[0][1]=(float)(k>1);
    reg[0][2]=0.f;
    reg[0][3]=0.f;
}
/* A quad at a time. All of an input is the same for its four vertices but the first, the corner. */
static __attribute__((noinline)) uint32x4_t work1630(struct H2Task *job){
    const struct Shader1630 *p=&shaders1630[job->packed.mask];
    const DWORD *src=(const DWORD *)job->packed.data;
    const float (*bank)[4]=(const float (*)[4])job->constants;
    __m128 rows[PORT_ROWS][PORT_PROGRAM_GROUPS] __attribute__((aligned(16)));
    float r[PORT_VERTEX_REGISTERS][4],corner[4][4];
    memcpy(r,job->packed.registers,sizeof r);
    for(unsigned k=0;k<4;k++){place1630(r,k);for(unsigned j=0;j<4;j++)corner[j][k]=r[0][j];}
    for(unsigned j=0;j<4;j++)rows[PORT_ROW_INPUT+j][0]=_mm_loadu_ps(corner[j]);
    unsigned bad=0;
    for(unsigned i=0;i<job->n;i+=4,src+=46){
        struct port_vertex_out *const v=job->out+i,*const lanes[4]={v,v+1,v+2,v+3};
        attrs1630(src,r);
        for(unsigned j=1;j<PORT_VERTEX_REGISTERS;j++)if(p->inputs>>j&1)
            for(unsigned k=0;k<4;k++)rows[PORT_ROW_INPUT+4*j+k][0]=_mm_set1_ps(r[j][k]);
        p->run(rows,1,bank);
        h2_vertices(rows,0,p->outputs,p->fog,p->size,lanes);
        for(unsigned k=0;k<4;k++){
            struct port_vertex_out *o=v+k;
            if(h2_literal_special(o)){
                int f=0;
                place1630(r,k);
                if(!replay1630((const float (*)[4])r,o,&f,bank,p->steps,p->length)||f!=p->fog)abort();
            }
            bad|=!(fabsf(o->w)>1.e-10f && fabsf(o->w)<1.e20f && fabsf(o->x)<1.e15f && fabsf(o->y)<1.e15f);
        }
    }
    return vdupq_n_u32(0u-bad);
}

/* What working a mesh out needs beside its job: one set for each thread that does. */
struct Bench {
    struct port_vertex_out made[MAX_RUN],again[MAX_RUN];
    __m128 box[PORT_ROWS][PORT_PROGRAM_GROUPS] __attribute__((aligned(16)));
    struct Packed block[PORT_PROGRAM_BLOCK] __attribute__((aligned(64)));
    unsigned rest,trials;                       /* what packed_rest has filled .block for, and one */
    unsigned code;                              /* vertex_code_made when this thread last looked */
};
/* Works a mesh out block by block, each of them straight into the memory the GPU reads. (All vertices of a large mesh do not fit the
 * caches: they went out to memory and came back to be looked at, and again to be packed.) Returns what *BAD is to become, 0 or 2, or -1
 * where the mesh has to go the long way: no such memory, a vertex for the clipper, a number too large for the shorter program. */
extern __attribute__((visibility("hidden"))) unsigned char *h2_mapped_place(const struct port_vertex_out *,unsigned);
/* The vertices from J on, and as many as a block has: the processor follows two streams of memory by itself, and a mesh has one for
 * each of its inputs. */
static inline void fetch_ahead(const struct H2Packed *p,unsigned j){
    const BYTE *last=NULL;
    for(unsigned i=0;i<p->count;i++){
        const unsigned stride=p->fields[i].stride;
        const BYTE *const at=p->fields[i].first+j*stride;
        if((uintptr_t)(at-last)<16)continue;            /* (a part of the input before it) */
        last=at;
        for(unsigned k=0;k<PORT_PROGRAM_BLOCK*stride;k+=64)__builtin_prefetch(at+k);
    }
}
static int work_straight(struct H2Task *job,struct Bench *bench){
    struct port_vertex_out *const dest=job->out;
    unsigned char *const to=h2_mapped_place(dest,job->n);
    if(!to)return -1;
    const unsigned n=job->n,ends=*job->bad;
    unsigned ways=ends?~0u:0;
    uint32x4_t invalid=vdupq_n_u32(0);
    if(!job->ordinary103){
        __m128 rows[PORT_ROWS][PORT_PROGRAM_GROUPS] __attribute__((aligned(16)));
        struct Packed *const block=bench->block;
        const unsigned rest=(job->outputs<<3)|(job->fog?4u:0u)|(job->size?2u:0u)|1u;
        if(bench->rest!=rest){packed_rest(block,job);bench->rest=rest;}
        job->packed.decode(&job->packed,0,0,NULL);      /* (lays the inputs out, where that is still to come) */
        fetch_ahead(&job->packed,0);
        for(unsigned j=0;j<n;j+=PORT_PROGRAM_BLOCK){
            const unsigned count=n-j>PORT_PROGRAM_BLOCK?PORT_PROGRAM_BLOCK:n-j,groups=(count+3)/4;
            job->packed.decode(&job->packed,j,groups*4,(float*)rows[PORT_ROW_INPUT]);
            if(j+PORT_PROGRAM_BLOCK<n)fetch_ahead(&job->packed,j+PORT_PROGRAM_BLOCK);
            job->run(rows,groups,job->constants);
            invalid=vorrq_u32(invalid,packed_block(job,rows,count,block,&ways,ends));
            packed_out(to+j*H2_COLOR_STRIDE,block,count);
        }
    }else{
        struct port_vertex_out block[PORT_PROGRAM_BLOCK] __attribute__((aligned(64)));
        for(unsigned j=0;j<n;j+=PORT_PROGRAM_BLOCK){
            const unsigned count=n-j>PORT_PROGRAM_BLOCK?PORT_PROGRAM_BLOCK:n-j;
            invalid=vorrq_u32(invalid,h2_job_block(job,j,count,block));
            ways=h2_outside_on(ways,block,count,ends);
            h2_pack_colors(to+j*H2_COLOR_STRIDE,block,count);
        }
    }
    if(h2_has_bad_lane(invalid))return -1;
    if(ways)return 2;
    return job->ordinary103&&job->invalid108?-1:0;
}
/* all vertices of a mesh, in the port's own form; returns those that need the clipper */
static uint32x4_t all_blocks(struct H2Task *job,struct port_vertex_out *to){
    uint32x4_t invalid=vdupq_n_u32(0);
    for(unsigned j=0;j<job->n;j+=PORT_PROGRAM_BLOCK)
        invalid=vorrq_u32(invalid,h2_job_block(job,j,job->n-j>PORT_PROGRAM_BLOCK?PORT_PROGRAM_BLOCK:job->n-j,to+j));
    return invalid;
}
/* The whole program instead of the shorter one. Returns what .bad is to become, as for any mesh. */
static unsigned work_whole(struct H2Task *job,struct port_vertex_out *made){
    job->run=job->ordinary103;
    job->outputs=job->savedOutputs103;
    job->route103->planPlusOne=0;
    job->ordinary103=NULL;
    const unsigned unsafe=h2_has_bad_lane(all_blocks(job,made));
    return !unsafe&&h2_outside(made,job->n,*job->bad)?2:unsafe;
}
static void work_out(struct H2Task *job,struct Bench *bench){
    const unsigned n=job->n,code=atomic_load_explicit(&vertex_code_made,memory_order_relaxed);
    /* (another core wrote new code since: this one forgets the instructions that it may have read ahead) */
    if(bench->code!=code){bench->code=code;__asm__ volatile("isb":::"memory");}
    const int box=job->box&&n>=64&&!job->expected&&!atomic_load_explicit(&box_wrong,memory_order_relaxed);   /* (.expected: its vertices are to say it) */
    const int gone=box&&box_outside(job,bench->box);
    struct port_vertex_out *const dest=job->out,*const made=bench->made;
    unsigned unsafe=2;
    int done=gone&&!job->verify;                /* such a mesh's vertices are not worked out at all */
    if(job->run&&!gone)finish1206(job);
    /* (every 512th mesh of a shorter program is compared with what the whole one makes of it) */
    const int trial=job->ordinary103&&!(bench->trials&511);
    if(!done&&job->run&&!gone&&!job->verify&&!trial){
        const int straight=work_straight(job,bench);
        if(straight>=0){unsafe=straight;done=1;}
    }
    if(!done){
        job->out=made;
        const uint32x4_t invalid=job->run?all_blocks(job,made):work1630(job);     /* (one without .run has no box) */
        if(job->verify){
            atomic_fetch_add_explicit(&checks,n,memory_order_relaxed);
            if(!same_numbers(made,job->check,n*sizeof(*made))){
                atomic_fetch_add_explicit(&issues,1,memory_order_relaxed);
                atomic_store(&failed_task,1);
                fprintf(stderr,"H2TASK mismatch in a mesh of %u vertices, stop deferred draws\n",n);
                memcpy(made,job->check,n*sizeof(*made));
            }
        }
        unsafe=h2_has_bad_lane(invalid);
        if(job->verify){
            unsigned checked=0;
            for(unsigned k=0;k<n;++k){
                const struct port_vertex_out *v=made+k;
                if(!(fabsf(v->w)>1.e-10f && fabsf(v->w)<1.e20f && fabsf(v->x)<1.e15f && fabsf(v->y)<1.e15f)){checked=1;break;}
            }
            if(checked!=unsafe){
                atomic_fetch_add_explicit(&issues,1,memory_order_relaxed);
                atomic_store(&failed_task,1);
                fprintf(stderr,"H2TASK clip mismatch in a mesh of %u vertices, restoring serial transform\n",n);
                unsafe=checked;
            }
        }
        if(!unsafe&&h2_outside(made,n,*job->bad))unsafe=2;
        if(job->ordinary103&&(unsafe||job->invalid108)&&unsafe!=2)unsafe=work_whole(job,made);
        if(trial&&job->ordinary103&&!unsafe){
            const unsigned k=job->route103->planPlusOne-1;
            job->run=job->ordinary103;
            job->outputs=job->savedOutputs103;
            (void)all_blocks(job,bench->again);
            for(unsigned j=0;j<n;j++){
                struct port_vertex_out test=made[j];
                float arr[24];
                memcpy(arr,(unsigned char*)&test+16,sizeof arr);
                vertex_rest(&vertex_splits[k],arr,job->route103->packed);
                memcpy((unsigned char*)&test+16,arr,sizeof arr);
                if(!same_numbers(&test,bench->again+j,sizeof test)){
                    fprintf(stderr,"H2VERIFY105 difference plan %u vertex %u, no more shorter programs\n",k,j);
                    atomic_store(&splits_off,1);
                    unsafe=work_whole(job,made);
                    break;
                }
            }
        }
        extern __attribute__((visibility("hidden"))) int sink1632(struct port_vertex_out *,const struct port_vertex_out *,unsigned);
        /* (the clipper reads the vertices where they were asked for, and nobody those outside) */
        if(unsafe==1||(!unsafe&&!sink1632(dest,made,n)))memcpy(dest,made,n*sizeof(*made));
        job->out=dest;
    }
    if(gone&&!unsafe)box_failed(job);
    early_note(job,unsafe);
    bench->trials+=job->ordinary103&&!unsafe;
    *job->bad=unsafe;
    sem_post(job->ready);
}

/* For the graphics thread, when the vertices of a mesh are not there yet. NEEDED: its job's ordinal and one.
 * It works meshes out itself, this one first and then those it will need next, until READY says that the vertices are there. */
enum { HELP_AHEAD=32 };
void h2_help(unsigned needed,sem_t *ready){
    static struct Bench bench __attribute__((aligned(64)));
    static unsigned meshes,vertices;
    unsigned at=needed-1u;
    while(sem_trywait(ready)){
        const unsigned head=atomic_load_explicit(&write1411.value,memory_order_acquire);
        while(at!=head&&at-(needed-1u)<HELP_AHEAD&&!take(at))++at;
        if(at==head||at-(needed-1u)>=HELP_AHEAD){
            h2_mark(MARK_GL_VERTICES,0);
            while(sem_wait(ready))if(errno!=EINTR)abort();
            h2_mark(MARK_GL_VERTICES_IN,0);
            return;
        }
        struct H2Task *job=read656(at);
        vertices+=job->n;
        work_out(job,&bench);
        finished(at);
        ++at;
        if(++meshes==1||!(meshes&65535u))fprintf(stderr,"H2HELP %u meshes, %u vertices\n",meshes,vertices);
    }
}

static void *job_worker(void *user){
    static struct Bench bench __attribute__((aligned(64)));
    unsigned jobs=0,vertices=0,big_jobs=0,big_vertices=0;
    prctl(PR_SET_NAME,"H2 transforms",0,0,0);
    unsigned wait=1,wakes=0;
    for(;;){
        if(wait){
            h2_mark(MARK_WORK_SLEEP,0);
            while(sem_wait(&todo)!=0)if(errno!=EINTR)abort();
            h2_mark(MARK_WORK_WAKE,0);
            ++wakes;
        }
        if(!pending1411(dequeue_cursor)){
            atomic_store(&bell,0);
            if(atomic_load(&ending)&&!pending1411(dequeue_cursor))break;
            wait=1;
            if(pending1411(dequeue_cursor)&&!atomic_exchange(&bell,1))wait=0;
            continue;
        }
        wait=0;
        const unsigned at=dequeue_cursor++;
        if(!take(at))continue;                  /* (the graphics thread has it, or had: its place may even hold a newer job) */
        struct H2Task *job=read656(at);
        const unsigned n=job->n;
        work_out(job,&bench);
        finished(at);
        vertices+=n;
        if(n>512){++big_jobs;big_vertices+=n;}
        if((jobs&65535)==65535)
            fprintf(stderr,"H2LARGE %u of %u vertices in %u larger draws\n",big_vertices,vertices,big_jobs);
        if((++jobs%32768)==0)
            fprintf(stderr,"H2TASK jobs %u vertices %u checked %u differences %u wakes %u\n",jobs,vertices,atomic_load_explicit(&checks,memory_order_relaxed),atomic_load_explicit(&issues,memory_order_relaxed),wakes);
    }
    return NULL;
}
static void finish_jobs(void){
    atomic_store(&ending,1);h2_native_request_transform();pthread_join(executor,NULL);
    /* The GL shutdown handler runs after this join. Its last request
     * may race a completed job. Keep the static semaphore alive. */
}
/* Only entered for matched local programs. Indexed reads can use any
 * register, so those programs keep their entire 3 KiB constant bank.
 * The producer alone builds and reads this immutable per-program table. */
static void h2_snapshot_constants(struct H2Task *job){
    struct Span { unsigned first,end; };
    struct Ranges { port_row_code_run *run; unsigned count; struct Span part[8]; };
    static struct Ranges ranges[H2_PLANS];
    struct Ranges *r=&ranges[h2_plan];
    if(r->run!=job->run){
        unsigned char used[PORT_VERTEX_CONSTANTS]={0};
        r->count=0;
        for(int i=0;i<port_row_count;++i){
            const struct port_row_step *s=port_row_steps+i;
            if(s->constant==2){
                memset(used,1,sizeof(used));
                break;
            }
            if(s->constant==1&&(unsigned)s->constant_index<PORT_VERTEX_CONSTANTS)
                used[s->constant_index]=1;
        }
        for(unsigned i=0;i<PORT_VERTEX_CONSTANTS;i++)if(used[i]){
            if(!r->count||(i>r->part[r->count-1].end+2 && r->count<8))
                r->part[r->count++].first=i;
            r->part[r->count-1].end=i+1;
        }
        r->run=job->run;
    }
    job->box=(unsigned)box_fits();
    static unsigned count,bytes;
    for(unsigned i=0;i<r->count;i++){
        unsigned a=r->part[i].first,len=(r->part[i].end-a)*sizeof(job->constants[0]);
        memcpy(job->constants+a,port_graphics.vertex_constants+a,len);
        bytes+=len;
    }
    if(++count==65536){
        fprintf(stderr,"H2SNAP average constants %u of %u bytes\n",bytes/count,(unsigned)sizeof(job->constants));
        count=bytes=0;
    }
}
/* The queue is full, or this thread so far ahead that it would soon have to wait for the graphics thread: it has nothing better
 * to do than to work a mesh out itself. As the worker does it, without what is there to save work on the GPU's account or to keep an eye on the rest.
 * (Such a mesh used to go the way of those that can't be handed over at all, at four times the cost of a vertex.) */
extern int h2_far_ahead(void);      /* (h2-gpu-queue.inc) */
/* the last mesh handed over: its job's ordinal and one */
unsigned h2_job_made;
/* the ordinal of the next one, and the first that may not be done yet (the device's thread asks) */
unsigned h2_jobs_made(void){return enqueue_cursor;}
unsigned h2_jobs_over(void){return enqueue_cursor-refresh1411(enqueue_cursor);}
static int h2_task_here(struct port_vertex_out *out,unsigned n,H2Pack *pack,UINT *from,sem_t *ready,unsigned *bad){
    static struct H2Task job __attribute__((aligned(64)));
    static unsigned char room[MAX682] __attribute__((aligned(64)));
    static struct Bench bench __attribute__((aligned(64)));
    static unsigned meshes,vertices;
    if(pack==pack1630||!port_row_code)return 0;
    job.out=out;job.n=n;job.run=port_row_code;job.outputs=port_row_shape.outputs;job.fog=port_row_shape.fog;job.size=port_row_shape.size;
    job.ready=ready;job.bad=bad;job.verify=0;job.mark=job.expected=0;job.ordinary103=NULL;job.route103=NULL;
    h2_snapshot_constants(&job);
    job.packed.data=room;job.packed.used1447=~0u;
    if(!pack(&job.packed,n,port_program_four_inputs,from))return 0;
    work_out(&job,&bench);
    vertices+=n;
    if(++meshes==1||!(meshes&16383u))fprintf(stderr,"H2HERE %u meshes, %u vertices\n",meshes,vertices);
    return 1;
}
int h2_native_task(struct port_vertex_out *out,unsigned n,H2Pack *pack,UINT *from,
                   sem_t *ready,unsigned *bad,int verify){
    if(!n||n>MAX_RUN||atomic_load(&failed_task))return 0;
    if(pending_start<0){
        pending_start=0;
        if(sem_init(&todo,0,0)==0&&
           pthread_create(&executor,NULL,job_worker,NULL)==0){
            pending_start=1;atexit(finish_jobs);
        }
    }
    static unsigned calls,full,rejected,above48,peak;
    unsigned active=active1411(enqueue_cursor);
    if(active>peak)peak=active;
    above48+=active>=48;
    if(++calls==65536){
        fprintf(stderr,"H2BURST %u tasks peak %u above48 %u full %u pack failures %u\n",
                calls,peak,above48,full,rejected);
        calls=peak=above48=full=rejected=0;
    }
    if(!pending_start)return 0;
    task_flat=pack==pack1630?shaders1630[literal_current].flat:port_row_shape.flat;
    if(active>=TASK_N){
        ++full;
        return !verify&&h2_task_here(out,n,pack,from,ready,bad);
    }
    if(active>=16&&!verify&&!early_expected&&h2_far_ahead()&&h2_task_here(out,n,pack,from,ready,bad))return 1;
    struct H2Task *job=choose656(enqueue_cursor,active);
    job->mark=early_mark;job->expected=early_expected;
    job->out=out;job->n=n;job->run=port_row_code;job->outputs=port_row_shape.outputs;
    job->fog=port_row_shape.fog;job->size=port_row_shape.size;
    job->ready=ready;job->bad=bad;job->verify=verify;
    static unsigned issued1435,verified1435,denied1435;
    if(verify){
        job->check=reserve1435(enqueue_cursor,active);
        if(!job->check){++denied1435;return 0;}
        memcpy(job->check,out,n*sizeof(*out));
    }
    if(pack==pack1630){
        job->run=NULL;job->outputs=0;job->fog=0;job->size=0;job->box=0;
        memcpy(job->constants,port_graphics.vertex_constants,sizeof job->constants);
    }else h2_snapshot_constants(job);
    struct plan682 allocation=reserve682(enqueue_cursor,active);
    job->packed.data=allocation.ptr;
    job->packed.used1447=~0u;
    if(!pack(&job->packed,n,port_program_four_inputs,from)){
        ++rejected;return 0;
    }
    static unsigned near656,shortV656;
    if(active<HOT656){++near656;shortV656+=n;}
    job->ordinary103=NULL;
    job->route103=NULL;
    if(pack!=pack1630&&ask103&&ask103->choose&&n>=64&&!verify&&h2_plan<SPLITS&&vertex_splits[h2_plan].run&&h2_programs[h2_plan].code[0]==job->run){
        job->route103=ask103;
        job->savedOutputs103=h2_plan;
    }
    if(verify){
        publish1435(enqueue_cursor);
        ++verified1435;
    }
    static unsigned extra1630,tests1630;
    if(pack==pack1630){++extra1630;tests1630+=verify;}
    if(issued1435==0||!((issued1435+1)&65535u))
        fprintf(stderr,"H2FILL1630 %u %u %u\n",issued1435+1,extra1630,tests1630);
    if(++issued1435==1 || !(issued1435&65535u))
        fprintf(stderr,"H2POOL1435 %u %u %u %u %u %u\n",
            issued1435,verified1435,denied1435,(unsigned)TASK_N,
            (unsigned)sizeof(*job),(unsigned)(sizeof global1435+sizeof loan1435+
                sizeof tasks+sizeof pending656+sizeof hot656));
    finish682(allocation,enqueue_cursor,job->packed.used1447);
    static unsigned hits1447,small1447;
    static unsigned long long bytes1447,pool1447;
    hits1447+=allocation.inside;
    small1447+=job->packed.used1447<=8192;
    bytes1447+=job->packed.used1447;
    if(allocation.inside)pool1447+=job->packed.used1447;
    if(!((enqueue_cursor+1)&65535u))
        fprintf(stderr,"H2ARENA1447 %u %u %u %llu %llu %u\n",enqueue_cursor+1,hits1447,small1447,bytes1447,pool1447,(unsigned)sizeof(*job));
    link656(enqueue_cursor,job);
    atomic_store_explicit(&stamps[enqueue_cursor%TASK_N],enqueue_cursor*4u,memory_order_release);
    h2_job_made=++enqueue_cursor;
    if(!(enqueue_cursor&65535u))
        fprintf(stderr,"H2BANK %u %u %u\n",enqueue_cursor,near656,shortV656);
    announce1411(enqueue_cursor);
    if(!(enqueue_cursor&3u)&&!atomic_load(&bell))h2_native_request_transform();
    if(!(enqueue_cursor&65535u))fprintf(stderr,"H2QUEUE1411 %u %u\n",enqueue_cursor,active);
    return 1;
}

#if !defined(__arm__) || defined(__x86_64__)
#error This path is ARM32 only
#endif
unsigned long port_program_code_again_count(void){return 0;}

__attribute__((visibility("hidden"),noinline))
int quads1630(struct port_vertex_out *out,unsigned n,const DWORD *src,sem_t *ready,unsigned *bad){
    if(!n||n%4||n>128||!src||port_program_mode_asked()!=1||port_program_writes_constants())return 0;
    if(!(++attempt1630&8191u)||attempt1630==1)
        fprintf(stderr,"H2SEND1630 %u %u %u %u %u %u\n",attempt1630,accepted1630,vertices1630,verified1630,notready1630,back1630);
    const int slot=shader1630();
    if(slot<0){++notready1630;return 0;}
    struct Shader1630 *p=&shaders1630[slot];
    // The reference uses the regular interpreter on the producer before
    // publication. A failed comparison restores its bytes and disables
    // subsequent transform jobs through the existing queue failure flag.
    int check=p->seen<64||!(p->seen&127u);
    if(check){
        float r[PORT_VERTEX_REGISTERS][4];
        memcpy(r,port_graphics.vertex_registers,sizeof r);
        for(unsigned i=0;i<n;i+=4){
            attrs1630(src+(i/4)*46,r);
            for(unsigned k=0;k<4;k++){
                int f=0;
                place1630(r,k);
                if(!port_program_run_steps((const float (*)[4])r,out+i+k,&f))abort();
                if(f!=p->fog)abort();
            }
        }
    }
    if(!h2_native_task(out,n,pack1630,(UINT *)(void *)src,ready,bad,check)){
        ++back1630;return 0;
    }
    ++p->seen;p->checked+=check;
    ++accepted1630;vertices1630+=n;verified1630+=check;
    port_program_runs+=n;
    if(!p->fog)port_pixel_counts.fog_unwritten+=n;
    return 1;
}

