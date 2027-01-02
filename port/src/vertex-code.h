/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The console's GPU ran a small program for every vertex. Here the processor does, and that is fast when each of these programs has
 * code of its own. It is made when the game hands over a program, so nothing of the game has to be in this one. */
#ifndef H2_VERTEX_CODE_H
#define H2_VERTEX_CODE_H
#include <stdatomic.h>
#include <stdint.h>

/* ROWS: inputs and outputs as rows.c has them, a row for each part, in it up to four groups of four vertices. CONSTANTS: 192 of four parts. */
typedef void vertex_run(void *rows, int groups, const void *constants);
struct vertex_code_numbers { unsigned cycles, outputs; };        /* for a group of four vertices; a bit for each output that it writes */

/* The code of a program of COUNT instructions, or NULL. EXACT: 0 with the quick quotients and roots of port_program_rows_steps; 1 with those of
 * the words' interpreter, for the first vertex of a group; 4 for all four. */
vertex_run *vertex_code(const uint32_t (*code)[4], unsigned count, int exact, struct vertex_code_numbers *numbers);

/* Goes up when there is new code. A thread that runs code made by another one looks first, and where this is not what it saw last it needs an "isb":
 * its core may have read ahead what was at the place before. */
extern atomic_uint vertex_code_made;

/* A program of which the GPU works out a part: the two colours and the four places in textures. */
struct vertex_split {
	vertex_run *run;                    /* the processor's part. In the places of the six it puts what the GPU needs for them. */
	unsigned constants; short slots[32];        /* the constants' parts that the GPU needs */
	unsigned limit;                     /* above this power of two (its bits) a value or constant is too large for the GPU's part */
	char *shader;                       /* the GPU's part, in its language */
	struct rest *rest;                  /* and for the processor: */
};
/* 0: this program cannot be divided. ROOTS: the GPU may work out its inverse square roots. */
int vertex_split(const uint32_t (*code)[4], unsigned count, int roots, struct vertex_split *to);
/* the GPU's part for a vertex that ends up without it: PLACES had what .run left there, and gets the two colours and the four places */
void vertex_rest(const struct vertex_split *split, float places[24], const float constants[32]);

/* the line in vertex-code.c at which the last one failed */
unsigned vertex_code_failed(void);
/* Everything that was made is given up, and nobody may run it any more (for tests). */
void vertex_code_forget(void);
#endif
