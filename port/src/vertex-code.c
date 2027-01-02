/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The game's vertex programs as ARM code, made from their instructions when the game hands them over (vertex-code.h).
 *
 * A program has no branches, so it is a graph of values: each is an input's part, a constant's part or an operation on other values.
 * build() makes the graph from the instructions, and lower() the processor's vector instructions from the graph, which work on
 * one part of four vertices at a time. order() puts them in an order in which few values are needed at once and none waits for
 * another. place() gives them registers, and what is missing there loads and stores. arrange() then sorts that once more by the
 * cycle in which each can begin, since a Cortex-A53 starts two instructions at once if one of them is a load, a store or a sum of
 * whole numbers. Every operation gives the bits that the interpreter's (rows.c) does: the same products are added in the same order. */
#include "vertex-code.h"
#include <arm_neon.h>
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

enum { STEPS = 136, NODES = 3000, VALUES = 1400, CODE = 4096, NONE = 0xffff };
enum { OUTPUT = 64, INPUT = 128, CONSTANT = 192, ZERO = 196, CONSTANTS = 192 };     /* the first rows of each kind, as in rows.c */
enum { ROW = 4 * 16 };                                                              /* bytes: four groups of four vertices */

/* --- the graph */
enum op { IN, C, LIT, IND, NEG, MUL, ADD, MIN, MAX, LT, GE, RCP, RCC, RSQ, FRACTION, POWER, POSITIVE, SPECIAL };
struct node { unsigned char op, had; unsigned short k, in[4]; };
struct graph {
	struct node node[NODES];
	unsigned short next[NODES], first[512], out[64];
	unsigned count, wrote, failed;
};
struct step {
	unsigned char kind[3], negative[3], place[3][4];
	unsigned char vector_op, scalar_op, vector_parts, scalar_parts, vector_mask, scalar_mask, output_mask, vector_row, scalar_row, output_row;
	unsigned char from_scalar, back, constant;
	unsigned index;
};

static const unsigned char parts_read[16] = {4, 0, 0, 4, 4, 1, 1, 0, 0, 4, 4, 4, 4};     /* of each output, by the port */
static unsigned bits(uint32_t word, unsigned at, unsigned n) { return word >> at & ((1u << n) - 1); }

/* an instruction, as port_program_decode and port_program_plan_rows in rows.c understand it */
static void decode(struct step *s, const uint32_t w[4])
{
	const unsigned scalar_op = bits(w[1], 25, 3), vector_op = bits(w[1], 21, 4), input = bits(w[1], 9, 4);
	const unsigned temporary[3] = {bits(w[2], 28, 4), bits(w[2], 13, 4), bits(w[2], 0, 2) << 2 | bits(w[3], 30, 2)};
	const unsigned parts[3] = {bits(w[1], 0, 8), bits(w[2], 17, 8), bits(w[2], 2, 8)};
	const unsigned kind[3] = {bits(w[2], 26, 2), bits(w[2], 11, 2), bits(w[3], 28, 2)};
	const unsigned negative[3] = {bits(w[1], 8, 1), bits(w[2], 25, 1), bits(w[2], 10, 1)};
	const unsigned reads = (vector_op == 0 ? 0 : vector_op == 1 || vector_op == 13 ? 1 : vector_op == 3 ? 5 : vector_op == 4 ? 7 : vector_op <= 12 ? 3 : 0) | (scalar_op ? 4 : 0);
	const unsigned to = bits(w[3], 20, 4), address = bits(w[3], 3, 8);
	memset(s, 0, sizeof *s);
	s->vector_op = vector_op; s->scalar_op = scalar_op; s->index = bits(w[1], 13, 8);
	s->vector_mask = bits(w[3], 24, 4); s->scalar_mask = bits(w[3], 16, 4); s->output_mask = bits(w[3], 12, 4);
	s->from_scalar = bits(w[3], 2, 1);
	for (int o = 0; o < 3; o++) {
		const int used = reads >> o & 1;
		s->kind[o] = used ? kind[o] : 0; s->negative[o] = used && negative[o];
		for (int i = 0; i < 4; i++) {
			const unsigned part = parts[o] >> (6 - 2 * i) & 3;
			s->place[o][i] = part + (s->kind[o] == 1 ? 4 * temporary[o] : s->kind[o] == 2 ? INPUT + 4 * input : s->kind[o] == 3 ? CONSTANT : ZERO);
		}
		if (s->kind[o] == 3) s->constant = bits(w[3], 1, 1) ? 2 : 1;
	}
	const int only_scalar = !(vector_op && s->vector_mask);
	if (vector_op == 0 || vector_op == 13) s->vector_mask = 0;
	if (!scalar_op) s->scalar_mask = 0;
	if (!(bits(w[3], 11, 1) && (s->from_scalar ? scalar_op : vector_op))) s->output_mask = 0;
	s->vector_row = 4 * to; s->scalar_row = 4 * (vector_op ? 1 : to); s->output_row = OUTPUT + 4 * (address & 15);
	s->vector_parts = s->vector_mask | (s->from_scalar ? 0 : s->output_mask); s->scalar_parts = s->scalar_mask | (s->from_scalar ? s->output_mask : 0);
	s->back = to == 12 && (s->vector_mask || (s->scalar_mask && only_scalar));         /* temporary 12 is the position's output */
}

/* the value made by this operation: each is there once */
static unsigned value(struct graph *g, enum op op, unsigned k, unsigned a, unsigned b, unsigned c, unsigned d)
{
	const unsigned h = (op * 31 + k * 7 + a * 131 + b * 1031 + c * 17 + d * 53) & 511;
	for (unsigned i = g->first[h]; i; i = g->next[i - 1]) {
		const struct node *n = g->node + i - 1;
		if (n->op == op && n->k == k && n->in[0] == a && n->in[1] == b && n->in[2] == c && n->in[3] == d) return i - 1;
	}
	if (g->count == NODES) { g->failed = 1; return 0; }
	g->node[g->count] = (struct node){op, 0, k, {a, b, c, d}};
	g->next[g->count] = g->first[h]; g->first[h] = g->count + 1;
	return g->count++;
}
static unsigned value2(struct graph *g, enum op op, unsigned a, unsigned b) { return value(g, op, 0, a, b, NONE, NONE); }

static void build(struct graph *g, const uint32_t (*code)[4], unsigned count)
{
	static struct step steps[STEPS];
	unsigned short r[ZERO + 4];
	g->count = g->wrote = g->failed = 0; memset(g->first, 0, sizeof g->first);
	const unsigned zero = value(g, LIT, 0, NONE, NONE, NONE, NONE), one = value(g, LIT, 1, NONE, NONE, NONE, NONE);
	unsigned address = zero;
	unsigned char read[64] = {0};
	if (!count || count > STEPS) { g->failed = 1; return; }
	for (unsigned i = 0; i < ZERO + 4; i++) r[i] = i >= OUTPUT && i < INPUT && i % 4 == 3 ? one : zero;
	for (unsigned j = 0; j < count; j++) {
		decode(steps + j, code[j]);
		for (int o = 0; o < 3; o++) for (int i = 0; i < 4; i++) if (steps[j].kind[o] == 2) read[steps[j].place[o][i] - INPUT] = 1;
	}
	for (unsigned k = 0; k < 64; k++) if (read[k]) r[INPUT + k] = value(g, IN, k, NONE, NONE, NONE, NONE);
	for (unsigned i = 0; i < g->count; i++) g->node[i].had = 1;
	for (const struct step *s = steps; s < steps + count; s++) {
		unsigned v[4] = {zero, zero, zero, zero}, t[4] = {zero, zero, zero, zero};
#define OPERAND(o, i) (s->negative[o] ? value2(g, NEG, r[s->place[o][i]], NONE) : r[s->place[o][i]])
#define PRODUCT(i) ({ const unsigned a_ = OPERAND(0, i), b_ = OPERAND(1, i); value2(g, MUL, a_, b_); })
		for (int i = 0; i < 4; i++) r[48 + i] = r[OUTPUT + i];
		for (unsigned i = 0; s->constant && i < 4; i++)
			r[CONSTANT + i] = s->constant == 1 ? value(g, C, 4 * s->index + i, NONE, NONE, NONE, NONE) : value(g, IND, 4 * s->index + i, address, NONE, NONE, NONE);
		const unsigned next_address = s->vector_op == 13 ? OPERAND(0, 0) : address;
		for (int i = 0; i < 4; i++) if (s->vector_parts & 8 >> i) switch (s->vector_op) {
			case 1: v[i] = OPERAND(0, i); break;
			case 2: v[i] = PRODUCT(i); break;
			case 3: { const unsigned a = OPERAND(0, i), c = OPERAND(2, i); v[i] = value2(g, ADD, a, c); break; }
			case 4: { const unsigned p = PRODUCT(i), c = OPERAND(2, i); v[i] = value2(g, ADD, p, c); break; }
			case 5: case 6: case 7: {
				const unsigned p = PRODUCT(2), x = PRODUCT(0), y = PRODUCT(1);
				unsigned f = value2(g, ADD, x, y);
				f = value2(g, ADD, p, f);
				if (s->vector_op == 6) { const unsigned b = OPERAND(1, 3); f = value2(g, ADD, f, b); }
				if (s->vector_op == 7) { const unsigned q = PRODUCT(3); f = value2(g, ADD, q, f); }
				v[i] = f; break;
			}
			case 8: v[i] = i == 0 ? one : i == 1 ? PRODUCT(1) : i == 2 ? OPERAND(0, 2) : OPERAND(1, 3); break;
			case 9: case 10: case 11: case 12: { const unsigned a = OPERAND(0, i), b = OPERAND(1, i); v[i] = value2(g, (enum op)(MIN + s->vector_op - 9), a, b); break; }
			default: break;
		}
		for (int i = 0; i < 4; i++) if (s->scalar_parts & 8 >> i) {
			if (s->scalar_op == 1) t[i] = OPERAND(2, i);
			else if (s->scalar_op <= 4) t[i] = value2(g, (enum op)(RCP + s->scalar_op - 2), OPERAND(2, 0), NONE);
			/* powers of two, logarithms, light: most programs want only a part of these that takes no function of the C library */
			else if (i == 3 || (i == 0 && s->scalar_op == 7)) t[i] = one;
			else if (i == 1 && s->scalar_op != 6) t[i] = value2(g, s->scalar_op == 5 ? FRACTION : POSITIVE, OPERAND(2, 0), NONE);
			else if (i == 0 && s->scalar_op == 5) t[i] = value2(g, POWER, OPERAND(2, 0), NONE);
			else { const unsigned a = OPERAND(2, 0), b = s->scalar_op == 7 ? OPERAND(2, 1) : NONE, d = s->scalar_op == 7 ? OPERAND(2, 3) : NONE; t[i] = value(g, SPECIAL, 4 * s->scalar_op + i, a, b, d, NONE); }
		}
#undef OPERAND
#undef PRODUCT
		address = next_address;
		for (int i = 0; i < 4; i++) if (s->vector_mask & 8 >> i) r[s->vector_row + i] = v[i];
		for (int i = 0; i < 4; i++) if (s->scalar_mask & 8 >> i) r[s->scalar_row + i] = t[i];
		for (int i = 0; i < 4; i++) if (s->output_mask & 8 >> i) r[s->output_row + i] = s->from_scalar ? t[i] : v[i];
		for (int i = 0; s->back && i < 4; i++) r[OUTPUT + i] = r[48 + i];
		if (s->back) g->wrote |= 1;
		if (s->output_mask) g->wrote |= 1u << (s->output_row - OUTPUT) / 4;
		for (int i = 0; i < ZERO; i++) g->node[r[i]].had = 1;
	}
	for (int i = 0; i < 64; i++) g->out[i] = r[OUTPUT + i];
}

/* --- the values as the processor works them out. The first kinds are not computed but made wherever they are missing. */
enum kind {
	V_ZERO, V_ONE, V_NUMBER, V_LOAD, V_DUP, V_PART,
	V_MUL, V_MULC, V_ADD, V_SUB, V_MLA, V_MLS, V_MLAC, V_MLSC,                      /* ...C: with a constant's part. The sums with a product end up in the place of in[0] */
	V_NEG, V_ABS, V_FLOOR, V_FIXED, V_GREATER, V_SMALLER, V_GT, V_GE, V_BELOW, V_TOP, V_OR, V_AND, V_PICK, /* V_PICK: in[0]'s bits choose, and it ends up there */
	V_RECIPROCAL, V_RECIPROCAL_STEP, V_ROOT, V_ROOT_STEP, V_DIVIDE, V_SQUARE_ROOT,
	V_ADDRESS, V_PAIR, V_PAIR2, V_CALL, V_STORE
};
struct val {
	unsigned char kind, placed;
	unsigned short k, in[4];
	unsigned short uses, first_use;                     /* how many, and where they begin in .use */
	unsigned short left, depth; int ready;              /* order()'s: users still to come, cycles from the beginning, earliest place from the end */
	short at, kept; unsigned short next;                /* place()'s: register or -1, place on the stack or -1, its next use */
	unsigned short other;                               /* V_PAIR's V_PAIR2 */
};
enum sort { WHOLE, HALVES, MEMORY_HALF, ALONE, NUMBER };
/* WHOLE: four vertices at once; HALVES: the same, and .low and .high are two instructions for two vertices each that do it as well;
 * MEMORY_HALF: a load or store that fits beside one of these halves; ALONE: no other vector instruction beside it; NUMBER: fits beside any */
struct instruction {
	uint32_t word, low, high, reads, late, writes;      /* (halves of vector registers, a bit each; .late: the sum that a product is added to) */
	uint64_t reads_kept, writes_kept;                   /* places on the stack */
	unsigned short reads_core, writes_core;
	unsigned char sort, wait, busy, bar;
};
enum { FLAGS = 1 << 15 };                               /* of .reads_core: the flags, */
#define CHECKED(bank) (2u << 12 * (bank))               /* and that an address is within the constants (r1 and r13 are in no instruction that is moved) */

static struct maker {
	struct graph g;
	unsigned short of[NODES], uses[NODES];              /* the value of a node, and by how many others it is used */
	struct val v[VALUES]; unsigned count;
	unsigned short list[VALUES], use[6 * VALUES]; unsigned listed, used;
	struct instruction code[CODE], best[CODE]; unsigned size, best_size;
	unsigned exact, careful, failed;
	unsigned cached, limit, taboo;                      /* vector registers for constants; values at once that order() aims for; registers for nothing else */
	/* registers */
	short holds[16]; unsigned freed[16], clock;
	short constant[16]; unsigned constant_loaded[16];
	unsigned short constant_next[CONSTANTS * 2], constant_end[CONSTANTS * 2];       /* their uses, in .use */
	unsigned char pool[12]; short window[16]; unsigned window_used[16]; unsigned pooled;
	signed char bank[VALUES]; int pointer[2]; unsigned kept, calls; uint64_t slots;     /* .kept: places on the stack; .slots: those in use */
} *maker;
static pthread_mutex_t making = PTHREAD_MUTEX_INITIALIZER;

static unsigned add(struct maker *m, enum kind kind, unsigned k, unsigned a, unsigned b, unsigned c)
{
	if (m->count == VALUES) { m->failed = __LINE__; return 0; }
	m->v[m->count] = (struct val){.kind = kind, .k = k, .in = {a, b, c, NONE}, .at = -1, .kept = -1};
	return m->count++;
}

static unsigned lower(struct maker *m, unsigned n);
static int is_constant(const struct graph *g, unsigned n) { return g->node[n].op == C && g->node[n].k < 4 * CONSTANTS; }
static unsigned without_sign(const struct graph *g, unsigned n, unsigned *negative)
{
	while (g->node[n].op == NEG) { *negative ^= 1; n = g->node[n].in[0]; }
	return n;
}
/* a product that nothing else needs is worked out within the sum */
static int within_sum(const struct maker *m, unsigned n) { return m->g.node[n].op == MUL && m->uses[n] == 1; }

/* TO + or - the product N (NONE: the product alone); SIGN: of the product */
static unsigned product(struct maker *m, unsigned n, unsigned to, unsigned *sign)
{
	const struct graph *g = &m->g;
	unsigned a = without_sign(g, g->node[n].in[0], sign), b = without_sign(g, g->node[n].in[1], sign);
	if (is_constant(g, a) && !is_constant(g, b)) { const unsigned t = a; a = b; b = t; }
	const unsigned x = lower(m, a);
	if (is_constant(g, b)) return to == NONE ? add(m, V_MULC, g->node[b].k, x, NONE, NONE) : add(m, *sign ? V_MLSC : V_MLAC, g->node[b].k, to, x, NONE);
	const unsigned y = lower(m, b);
	return to == NONE ? add(m, V_MUL, 0, x, y, NONE) : add(m, *sign ? V_MLS : V_MLA, 0, to, x, y);
}
/* N without its sign, which goes to *NEGATIVE */
static unsigned unsigned_value(struct maker *m, unsigned n, unsigned *negative)
{
	n = without_sign(&m->g, n, negative);
	if (m->g.node[n].op != MUL || m->of[n] != NONE) return lower(m, n);
	unsigned sign = 0;
	const unsigned v = product(m, n, NONE, &sign);
	if (!sign || m->uses[n] == 1) { if (!sign) m->of[n] = v; *negative ^= sign; return v; }
	return m->of[n] = add(m, V_NEG, 0, v, NONE, NONE);
}
static unsigned sum(struct maker *m, unsigned n)
{
	const struct graph *g = &m->g;
	unsigned sa = 0, sb = 0, a = without_sign(g, g->node[n].in[0], &sa), b = without_sign(g, g->node[n].in[1], &sb);
	if (is_constant(g, a) && !is_constant(g, b)) { unsigned t = a; a = b; b = t; t = sa; sa = sb; sb = t; }
	if (is_constant(g, b) && !is_constant(g, a)) {
		if (within_sum(m, a)) {                         /* product and constant: the product first */
			const unsigned x = unsigned_value(m, a, &sa);
			if (!sa) return add(m, sb ? V_MLSC : V_MLAC, g->node[b].k, x, lower(m, 1), NONE);          /* (with one times the constant, which takes no register of its own) */
			const unsigned c = lower(m, b);
			return sb ? add(m, V_SUB, 0, add(m, V_NEG, 0, c, NONE, NONE), x, NONE) : add(m, V_SUB, 0, c, x, NONE);
		}
		if (!sa && m->uses[a] == 1) { const unsigned x = lower(m, a); return add(m, sb ? V_MLSC : V_MLAC, g->node[b].k, x, lower(m, 1), NONE); }
	} else if (!(sa && sb)) {
		if (within_sum(m, a) && !within_sum(m, b)) { unsigned t = a; a = b; b = t; t = sa; sa = sb; sb = t; }
		if (within_sum(m, b) && !sa && m->uses[a] == 1) {
			unsigned s = 0;
			const unsigned to = unsigned_value(m, a, &s);
			if (!s) return product(m, b, to, &sb);
			const unsigned y = unsigned_value(m, b, &sb);           /* -a*b + c*d */
			return sb ? add(m, V_SUB, 0, add(m, V_NEG, 0, to, NONE, NONE), y, NONE) : add(m, V_SUB, 0, y, to, NONE);
		}
	}
	const unsigned x = unsigned_value(m, a, &sa), y = unsigned_value(m, b, &sb);
	if (sa && sb) return add(m, V_SUB, 0, add(m, V_NEG, 0, x, NONE, NONE), y, NONE);
	return sa ? add(m, V_SUB, 0, y, x, NONE) : add(m, sb ? V_SUB : V_ADD, 0, x, y, NONE);
}
/* one over X: an estimate and a step, as the interpreter has it on this processor, or a division */
static unsigned reciprocal(struct maker *m, unsigned x)
{
	if (m->exact) return add(m, V_DIVIDE, 0, x, NONE, NONE);
	const unsigned e = add(m, V_RECIPROCAL, 0, x, NONE, NONE);
	return add(m, V_MUL, 0, e, add(m, V_RECIPROCAL_STEP, 0, e, x, NONE), NONE);
}
static unsigned square_root(struct maker *m, unsigned x)
{
	if (m->exact) return add(m, V_SQUARE_ROOT, 0, x, NONE, NONE);
	unsigned e = add(m, V_ROOT, 0, x, NONE, NONE);
	for (int i = 0; i < 2; i++) e = add(m, V_MUL, 0, add(m, V_ROOT_STEP, 0, add(m, V_MUL, 0, x, e, NONE), e, NONE), e, NONE);
	return add(m, V_MUL, 0, x, e, NONE);
}
static unsigned lower(struct maker *m, unsigned n)
{
	const struct graph *g = &m->g;
	const struct node *p = g->node + n;
	unsigned v = NONE, s = 0;
	if (m->of[n] != NONE) return m->of[n];
	switch (p->op) {
	case IN: v = add(m, V_LOAD, p->k, NONE, NONE, NONE); break;
	case C: v = is_constant(g, n) ? add(m, V_DUP, p->k, NONE, NONE, NONE) : lower(m, 0); break;     /* (behind the constants there are zeros) */
	case LIT: v = add(m, p->k ? V_ONE : V_ZERO, 0, NONE, NONE, NONE); break;
	case IND: {
		unsigned low, a = NONE;
		for (unsigned i = 0; i < m->count && a == NONE; i++) if (m->v[i].kind == V_ADDRESS && m->v[i].k == p->in[0]) a = i;       /* (.k: the node that it is made of) */
		if (a == NONE) a = add(m, V_ADDRESS, p->in[0], lower(m, p->in[0]), NONE, NONE);
		low = add(m, V_PAIR, p->k / 2, a, NONE, NONE);
		const unsigned high = add(m, V_PAIR2, p->k / 2, low, NONE, NONE);
		m->v[low].other = high;
		for (unsigned i = 0; i < 2; i++) for (unsigned j = 0; j < g->count; j++)
			if (g->node[j].op == IND && g->node[j].in[0] == p->in[0] && g->node[j].k == (p->k & ~1u) + i) m->of[j] = i ? high : low;
		return m->of[n];
	}
	case NEG: case MUL: { const unsigned x = unsigned_value(m, n, &s); v = s ? add(m, V_NEG, 0, x, NONE, NONE) : x; break; }
	case ADD: v = sum(m, n); break;
	case MIN: case MAX: case LT: case GE: {
		const unsigned a = lower(m, p->in[0]), b = lower(m, p->in[1]), t = p->op == MIN || p->op == LT ? add(m, V_GT, 0, b, a, NONE) : add(m, V_GE, 0, a, b, NONE);
		v = p->op == MIN || p->op == MAX ? add(m, V_PICK, 0, t, a, b) : add(m, V_AND, 0, t, lower(m, 1), NONE);
		break;
	}
	case RCP: v = reciprocal(m, lower(m, p->in[0])); break;
	case RSQ: v = reciprocal(m, square_root(m, add(m, V_ABS, 0, lower(m, p->in[0]), NONE, NONE))); break;
	case RCC: {                                         /* one over it, not below 2^-64 nor above 2^64, with its sign */
		const unsigned r = reciprocal(m, lower(m, p->in[0]));
		unsigned x = add(m, V_ABS, 0, r, NONE, NONE);
		x = add(m, V_GREATER, 0, x, add(m, V_NUMBER, 0, NONE, NONE, NONE), NONE);
		x = add(m, V_SMALLER, 0, x, add(m, V_NUMBER, 1, NONE, NONE, NONE), NONE);
		v = add(m, V_OR, 0, x, add(m, V_TOP, 0, add(m, V_BELOW, 0, r, NONE, NONE), NONE, NONE), NONE);
		break;
	}
	case FRACTION: { const unsigned x = lower(m, p->in[0]); v = add(m, V_SUB, 0, x, add(m, V_FLOOR, 0, x, NONE, NONE), NONE); break; }
	case POWER: {                                       /* two to the floor: its exponent, from nothing to infinite, and what is no number stays so */
		const unsigned x = lower(m, p->in[0]), e = add(m, V_ADD, 0, add(m, V_FLOOR, 0, x, NONE, NONE), add(m, V_NUMBER, 2, NONE, NONE, NONE), NONE);
		v = add(m, V_FIXED, 0, add(m, V_SMALLER, 0, e, add(m, V_NUMBER, 3, NONE, NONE, NONE), NONE), NONE, NONE);
		v = add(m, V_PICK, 0, add(m, V_GE, 0, x, x, NONE), v, x);
		break;
	}
	case POSITIVE: { const unsigned x = lower(m, p->in[0]); v = add(m, V_AND, 0, add(m, V_GT, 0, x, lower(m, 0), NONE), x, NONE); break; }
	case SPECIAL: {                                     /* the C library's functions, all parts that are needed in one call */
		const unsigned op = p->k / 4;
		unsigned parts = 0;
#define SAME(j) (g->node[j].op == SPECIAL && g->node[j].k / 4 == op && !memcmp(g->node[j].in, p->in, sizeof p->in))
		for (unsigned j = 0; j < g->count; j++) if (SAME(j) && m->uses[j]) parts |= 1u << (g->node[j].k & 3);
		unsigned number = m->calls++, call = add(m, V_CALL, op | number << 4 | parts << 8, lower(m, p->in[0]), op == 7 ? lower(m, p->in[1]) : NONE, op == 7 ? lower(m, p->in[2]) : NONE);
		for (unsigned i = 0; i < 4; i++) for (unsigned j = 0; j < g->count; j++)
			if (parts >> i & 1 && SAME(j) && (g->node[j].k & 3) == i) m->of[j] = add(m, V_PART, 4 * number + i, call, NONE, NONE);
#undef SAME
		return m->of[n];
	}
	}
	return m->of[n] = v;
}

/* --- their order */
static const unsigned char waits[] = {                  /* cycles until the value is there, measured on a Cortex-A53 */
	[V_NUMBER] = 4, [V_LOAD] = 3, [V_DUP] = 2, [V_PART] = 3, [V_ZERO] = 1, [V_ONE] = 1,
	[V_MUL] = 4, [V_MULC] = 4, [V_ADD] = 4, [V_SUB] = 4, [V_MLA] = 8, [V_MLS] = 8, [V_MLAC] = 8, [V_MLSC] = 8,
	[V_NEG] = 4, [V_ABS] = 4, [V_FLOOR] = 4, [V_FIXED] = 4, [V_GREATER] = 4, [V_SMALLER] = 4, [V_GT] = 2, [V_GE] = 2, [V_BELOW] = 2, [V_TOP] = 2, [V_OR] = 1, [V_AND] = 1, [V_PICK] = 2,
	[V_RECIPROCAL] = 4, [V_RECIPROCAL_STEP] = 8, [V_ROOT] = 4, [V_ROOT_STEP] = 8, [V_DIVIDE] = 50, [V_SQUARE_ROOT] = 50,
	[V_ADDRESS] = 12, [V_PAIR] = 8, [V_PAIR2] = 8, [V_CALL] = 200, [V_STORE] = 1,
};
/* (a sum is read only when the product that it is added to is there, four cycles later than the product's numbers) */
static unsigned wait_for(const struct maker *m, const struct val *v, int o)
{
	const unsigned w = waits[m->v[v->in[o]].kind];
	return o || v->kind < V_MLA || v->kind > V_MLSC ? w : w > 5 ? w - 4 : 1;
}
static int made_anywhere(const struct val *v) { return v->kind <= V_PART; }
static int in_vector(const struct maker *m, unsigned i) { const unsigned k = m->v[i].kind; return k != V_ADDRESS && k != V_CALL && k != V_STORE; }
/* whether operand O is a value in a vector register */
static int operand(const struct maker *m, const struct val *v, int o)
{
	return v->in[o] != NONE && in_vector(m, v->in[o]);
}

/* V needs A: A is alive before it, and has to be there so many cycles earlier. */
static void needs(struct maker *m, unsigned a, int when, unsigned *live, unsigned *addresses)
{
	struct val *p = m->v + a;
	if (!p->placed) {
		p->placed = 1;
		if (p->kind == V_ADDRESS) ++*addresses; else if (in_vector(m, a) && p->kind > V_NUMBER) ++*live;
	}
	if (when > p->ready) p->ready = when;
}
/* how many more values are alive before I than after it */
static int growth(const struct maker *m, unsigned i)
{
	const struct val *v = m->v + i;
	int more = 0;
	for (int o = 0; o < 3; o++) if (operand(m, v, o) && !(o && v->in[o] == v->in[0]) && !(o == 2 && v->in[2] == v->in[1]))
		more += !m->v[v->in[o]].placed && m->v[v->in[o]].kind > V_NUMBER;
	if (v->placed && in_vector(m, i) && v->kind > V_NUMBER) more--;
	if (v->kind == V_PAIR && m->v[v->other].placed) more--;
	return more;
}
/* From the end to the beginning: what nobody further on waits for any more may come next, and of that the one with the longest way
 * from the beginning, or, when many values are alive, the one that leaves the fewest. */
static void order(struct maker *m)
{
	static unsigned short ready[VALUES];
	unsigned n = 0, live = 0, addresses = 0;
	int now = 0;
	for (unsigned i = 0; i < m->count; i++) m->v[i].left = m->v[i].placed = 0, m->v[i].ready = 0;
	for (unsigned i = 0; i < m->count; i++) {
		struct val *v = m->v + i;
		unsigned depth = 0;
		for (int o = 0; o < 3; o++) if (v->in[o] != NONE) {
			m->v[v->in[o]].left++;
			const unsigned d = m->v[v->in[o]].depth + wait_for(m, v, o);
			if (d > depth) depth = d;
		}
		v->depth = depth;
	}
	for (unsigned i = 0; i < m->count; i++) if (!m->v[i].left) {
		if (m->v[i].kind == V_PAIR2) m->v[m->v[i].in[0]].left--;        /* (a half that nobody needs) */
		else ready[n++] = i;
	}
	for (m->listed = 0; n;) {
		unsigned best = NONE; int best_score = 0;
		for (unsigned r = 0; r < n; r++) {
			const unsigned i = ready[r]; const struct val *v = m->v + i;
			const int more = growth(m, i), early = v->ready > now ? v->ready - now : 0;
			if (v->kind == V_PAIR && !m->v[v->in[0]].placed && addresses == 2) continue;        /* (there are registers for two addresses) */
			const int score = made_anywhere(v) ? 1 << 30 : (int)live + more > (int)m->limit ? -1000000 - 10000 * more - early
				: (early ? -4000 - 16 * early : 0) + v->depth - (live + 3 > m->limit ? 24 : 2) * more;
			if (best == NONE || score > best_score) best = r, best_score = score;
		}
		if (best == NONE) { m->failed = __LINE__; return; }
		const unsigned i = ready[best];
		struct val *v = m->v + i;
		ready[best] = ready[--n];
		if (!made_anywhere(v)) {
			m->list[m->listed++] = i;
			if (v->ready > now) now = v->ready;
		}
		if (v->placed && in_vector(m, i) && v->kind > V_NUMBER) live--;
		if (v->kind == V_PAIR && m->v[v->other].placed) live--;
		if (v->kind == V_ADDRESS) addresses--;
		for (int o = 0; o < 3; o++) if (v->in[o] != NONE) {
			unsigned a = v->in[o];
			needs(m, a, now + (int)wait_for(m, v, o), &live, &addresses);
			if (--m->v[a].left) continue;
			if (m->v[a].kind == V_PAIR2) {              /* both halves are loaded together */
				const int late = m->v[a].ready;
				a = m->v[a].in[0];
				if (late > m->v[a].ready) m->v[a].ready = late;
				if (--m->v[a].left) continue;
			}
			ready[n++] = a;
		}
		if (!made_anywhere(v)) now += v->kind == V_PAIR ? 4 : v->kind == V_ADDRESS ? 6 : 1;
	}
	for (unsigned i = 0; i < m->listed / 2; i++) { const unsigned short t = m->list[i]; m->list[i] = m->list[m->listed - 1 - i]; m->list[m->listed - 1 - i] = t; }
}

/* --- registers and instructions */
#define Q(n) (3u << 2 * (n))                            /* a vector register's two halves, as bits */
#define D(n) (1u << (n))
#define VD(q) (((q) & 7) << 13 | (uint32_t)((q) >> 3) << 22)
#define VN(q) (((q) & 7) << 17 | (uint32_t)((q) >> 3) << 7)
#define VM(q) (((q) & 7) << 1 | (uint32_t)((q) >> 3) << 5)
#define DD(d) (((d) & 15) << 12 | (uint32_t)((d) >> 4) << 22)
enum { HALF_D = 1 << 12, HALF_N = 1 << 16, HALF_M = 1 };    /* an operand's upper half, in an instruction for halves */

static struct instruction *emit(struct maker *m, enum sort sort, uint32_t word, uint32_t reads, uint32_t writes, unsigned wait)
{
	if (m->size == CODE) { m->failed = __LINE__; m->size = 0; }
	struct instruction *i = m->code + m->size++;
	*i = (struct instruction){.word = word, .reads = reads, .writes = writes, .wait = wait, .sort = sort, .busy = 1};
	return i;
}
/* UPPER: where the instruction for the upper halves differs; WIDTH: the bit that is clear in those for halves */
static struct instruction *vector(struct maker *m, uint32_t word, uint32_t width, uint32_t upper, uint32_t reads, uint32_t writes, unsigned wait)
{
	struct instruction *i = emit(m, HALVES, word, reads, writes, wait);
	i->low = word & ~width; i->high = i->low | upper;
	return i;
}
static struct instruction *core(struct maker *m, uint32_t word, unsigned reads, unsigned writes, unsigned wait)
{
	struct instruction *i = emit(m, NUMBER, word, 0, 0, wait);
	i->reads_core = reads; i->writes_core = writes;
	return i;
}
static struct instruction *memory_half(struct maker *m, uint32_t word, unsigned base, uint32_t reads, uint32_t writes)
{
	struct instruction *i = emit(m, MEMORY_HALF, word | base << 16, reads, writes, 3);
	i->reads_core = 1u << base;
	return i;
}
static void copy(struct maker *m, unsigned to, unsigned q) { vector(m, 0xf2200150u | VD(to) | VN(q) | VM(q), 0x40, HALF_D | HALF_N | HALF_M, Q(q), Q(to), 1); }

/* a whole number's register, for the address that WORD works out from FROM; NUMBER: what it is, if it may be used again, or -1 */
static unsigned address(struct maker *m, uint32_t word, unsigned from, int number)
{
	unsigned best = 0;
	for (unsigned i = 1; i < m->pooled; i++) if (m->window_used[i] < m->window_used[best]) best = i;
	const unsigned r = m->pool[best];
	m->window[best] = (short)number; m->window_used[best] = ++m->clock;
	core(m, word | from << 16 | r << 12, 1u << from, 1u << r, 1);
	return r;
}
/* the register that has an address's upper part. NUMBER: of a kilobyte, from 0 on in the rows, from 16 on in the constants */
static unsigned window(struct maker *m, unsigned number)
{
	if (number == 0) return 0;
	if (number == 16) return 2;
	for (unsigned i = 0; i < m->pooled; i++) if (m->window[i] == (short)number) { m->window_used[i] = ++m->clock; return m->pool[i]; }
	return address(m, 0xe2800b00u | (number & 15), number < 16 ? 0 : 2, (int)number);        /* add r, from, #number * 1024 */
}
static void load(struct maker *m, unsigned d, unsigned space, unsigned at)
{
	memory_half(m, 0xed900b00u | DD(d) | (at & 1023) / 4, window(m, (at >> 10) + space), 0, D(d));
}
enum { SCRATCH = 16, KEPT = SCRATCH + 64 * 4 };         /* the stack: a row of zeros, the calls' numbers, the values that found no register */
static void from_stack(struct maker *m, unsigned q, unsigned at, unsigned slot)
{
	for (unsigned h = 0; h < 2; h++) memory_half(m, 0xed900b00u | DD(2 * q + h) | (at + 8 * h) / 4, 13, 0, D(2 * q + h))->reads_kept = 1ull << slot;
}
static void store(struct maker *m, unsigned q, unsigned r) { memory_half(m, 0xf4000acfu | VD(q), r, Q(q), 0); }      /* vst1.64 {q}, [r] */
static void to_stack(struct maker *m, unsigned q, unsigned at, unsigned slot)
{
	store(m, q, address(m, 0xe2800e00u | at / 16, 13, -1));                                       /* add r, sp, #at */
	m->code[m->size - 1].writes_kept = 1ull << slot;
}

static unsigned use_after(const struct maker *m, const struct val *v) { return v->next < v->first_use + v->uses ? m->use[v->next] : 100000u; }
/* when the register Q is missed: 0 for a free one, and more the sooner */
static unsigned worth(const struct maker *m, unsigned q)
{
	if (m->holds[q] < 0) return 0;
	const struct val *v = m->v + m->holds[q];
	const unsigned next = use_after(m, v);
	return next >= 100000u ? 1 : 200000u - 2 * next + !(made_anywhere(v) || v->kept >= 0);        /* (rather one that costs no store) */
}
static void clear(struct maker *m, unsigned q)
{
	if (m->holds[q] < 0) return;
	struct val *v = m->v + m->holds[q];
	if (use_after(m, v) < 100000u && !made_anywhere(v) && v->kept < 0) {
		unsigned slot = 0;
		while (slot < 40 && m->slots >> slot & 1) slot++;
		if (slot == 40) { m->failed = __LINE__; return; }
		m->slots |= 1ull << slot; v->kept = (short)slot;
		if (m->kept <= slot) m->kept = slot + 1;
		to_stack(m, q, KEPT + 16 * v->kept, 4 + v->kept);
	}
	v->at = -1; m->holds[q] = -1;
}
/* a vector register, none of those in BUSY; of the free ones that which was given up first, so that few wait for each other */
static unsigned take(struct maker *m, unsigned busy)
{
	unsigned best = NONE;
	busy |= m->taboo;
	for (unsigned q = m->cached; q < 16; q++) if (!(busy >> q & 1)) {
		const unsigned a = worth(m, q), b = best == NONE ? ~0u : worth(m, best);
		if (a < b || (a == b && m->freed[q] < m->freed[best])) best = q;
	}
	if (best == NONE) { m->failed = __LINE__; return 15; }
	clear(m, best);
	return best;
}
/* two that follow each other: the first */
static unsigned take_two(struct maker *m)
{
	unsigned best = NONE, least = ~0u, oldest = 0;
	for (unsigned q = m->cached; q + 1 < 16; q++) if (!(m->taboo >> q & 3)) {
		const unsigned a = worth(m, q), b = worth(m, q + 1), w = a > b ? a : b, f = m->freed[q] > m->freed[q + 1] ? m->freed[q] : m->freed[q + 1];
		if (w < least || (w == least && f < oldest)) best = q, least = w, oldest = f;
	}
	if (best == NONE) { m->failed = __LINE__; return 14; }
	clear(m, best); clear(m, best + 1);
	return best;
}
static void put(struct maker *m, unsigned i, unsigned q) { m->v[i].at = (short)q; m->holds[q] = (short)i; }
static void give_up(struct maker *m, unsigned i)
{
	struct val *v = m->v + i;
	if (use_after(m, v) < 100000u) return;
	if (v->at >= 0) { m->holds[v->at] = -1; m->freed[v->at] = ++m->clock; v->at = -1; }
	if (v->kept >= 0) { m->slots &= ~(1ull << v->kept); v->kept = -1; }
}

/* the half register with this pair of a constant's parts; NOW: the place in the order */
static unsigned constant(struct maker *m, unsigned half, unsigned now)
{
	unsigned best = NONE, far = 0;
	for (unsigned d = 0; d < 2 * m->cached; d++) if (m->constant[d] == (short)half) return d;
	for (unsigned d = 0; d < 2 * m->cached; d++) {
		unsigned next = 200000u - m->constant_loaded[d];       /* (of those that are over the oldest) */
		if (m->constant[d] >= 0) {
			unsigned short *u = m->constant_next + m->constant[d];
			while (*u < m->constant_end[m->constant[d]] && m->use[*u] < now) ++*u;
			if (*u < m->constant_end[m->constant[d]]) next = m->use[*u];
		}
		if (best == NONE || next > far) best = d, far = next;
	}
	m->constant[best] = (short)half; m->constant_loaded[best] = ++m->clock;
	load(m, best, 16, 8 * half);
	return best;
}
static uint32_t by_part(unsigned d, unsigned k) { return (d & 15) | (k & 1) << 5; }

/* V in a register: loaded, made, or fetched from the stack where it is in none */
static unsigned here(struct maker *m, unsigned i, unsigned busy, unsigned now)
{
	struct val *v = m->v + i;
	if (v->at >= 0) return (unsigned)v->at;
	const unsigned d = v->kind == V_DUP ? constant(m, v->k / 2, now) : 0, q = take(m, busy);
	put(m, i, q);
	if (v->kept >= 0) { from_stack(m, q, KEPT + 16 * v->kept, 4 + v->kept); return q; }
	switch (v->kind) {
	case V_ZERO: vector(m, 0xf2800050u | VD(q), 0x40, HALF_D, 0, Q(q), 1); break;
	case V_ONE: vector(m, 0xf2870f50u | VD(q), 0x40, HALF_D, 0, Q(q), 1); break;
	case V_NUMBER: {
		static const float numbers[] = {5.42101e-20f, 1.884467e19f, 127.f, 255.f};
		uint32_t w; memcpy(&w, numbers + v->k, 4);
		const unsigned r = address(m, 0xe3000000u | (w & 0xf000) << 4 | (w & 0xfff), 0, -1);      /* movw r (this word has no register to read from), movt r */
		core(m, 0xe3400000u | (w >> 28) << 16 | r << 12 | (w >> 16 & 0xfff), 1u << r, 1u << r, 1);
		emit(m, WHOLE, 0xeea00b10u | (q & 7) << 17 | (uint32_t)(q >> 3) << 7 | r << 12, 0, Q(q), 4)->reads_core = 1u << r;
		break;
	}
	case V_LOAD: for (unsigned h = 0; h < 2; h++) load(m, 2 * q + h, 0, (INPUT + v->k) * ROW + 8 * h); break;
	case V_DUP: vector(m, 0xf3b40c40u | (v->k & 1) << 19 | VD(q) | (d & 15), 0x40, HALF_D, D(d), Q(q), 2); break;
	case V_PART: from_stack(m, q, SCRATCH + 64 * (v->k / 4) + 16 * (v->k & 3), v->k / 4); break;
	default: m->failed = __LINE__;
	}
	return q;
}

/* These parts (a bit each) of an operation that takes the C library, for four vertices. IO: its numbers, and then the parts. As the interpreter has it (port_four_scalar). */
static void special(float32x4_t *io, unsigned op, unsigned parts)
{
	float c[3][4], to[4][4];
	for (int i = 0; i < 3; i++) vst1q_f32(c[i], io[i]);
	for (int l = 0; l < 4; l++) {
		const float s = c[0][l];
		if (op == 5) to[2][l] = exp2f(s);
		else if (op == 6) {
			const float e = log2f(fabsf(s)), whole = floorf(e);
			to[0][l] = s == 0.f ? -INFINITY : whole;
			if (parts & 2) to[1][l] = s == 0.f ? 1.f : fabsf(s) / exp2f(whole);
			to[2][l] = s == 0.f ? -INFINITY : e;
		} else {
			const float power = c[2][l] < -127.9961f ? -127.9961f : c[2][l] > 127.9961f ? 127.9961f : c[2][l];
			to[2][l] = s > 0.f && c[1][l] > 0.f ? powf(c[1][l], power) : 0.f;
		}
	}
	for (int i = 0; i < 3; i++) if (parts >> i & 1) io[i] = vld1q_f32(to[i]);
}

static int by_constant(const struct val *v) { return v->kind == V_MULC || v->kind == V_MLAC || v->kind == V_MLSC; }
/* where each value is used, and where the addresses are (r4 to r7 and r8 to r11). What is left over of these holds other addresses. */
static void begin_place(struct maker *m)
{
	unsigned n[CONSTANTS * 2] = {0}, end[2] = {0, 0}, banks = 0;
	m->size = m->kept = m->used = 0; m->slots = 0;
	for (unsigned i = 0; i < 16; i++) m->holds[i] = m->constant[i] = m->window[i] = -1, m->freed[i] = m->constant_loaded[i] = m->window_used[i] = 0;
	for (unsigned i = 0; i < m->count; i++) m->v[i].uses = 0, m->v[i].at = m->v[i].kept = -1;
	for (unsigned p = 0; p < m->listed; p++) {
		const struct val *v = m->v + m->list[p];
		for (int o = 0; o < 3; o++) if (v->in[o] != NONE) m->v[v->in[o]].uses++;
		if (by_constant(v)) n[v->k / 2]++;
	}
	for (unsigned i = 0; i < m->count; i++) { m->v[i].first_use = m->v[i].next = m->used; m->used += m->v[i].uses; m->v[i].uses = 0; }
	for (unsigned i = 0; i < CONSTANTS * 2; i++) { m->constant_next[i] = m->used; m->used += n[i]; m->constant_end[i] = m->used; n[i] = m->constant_next[i]; }
	for (unsigned p = 0; p < m->listed; p++) {
		const struct val *v = m->v + m->list[p];
		for (int o = 0; o < 3; o++) if (v->in[o] != NONE) { struct val *a = m->v + v->in[o]; m->use[a->first_use + a->uses++] = p; }
		if (by_constant(v)) m->use[n[v->k / 2]++] = p;
	}
	for (unsigned p = 0; p < m->listed; p++) {
		const unsigned i = m->list[p]; const struct val *v = m->v + i;
		if (v->kind != V_ADDRESS) continue;
		const int b = end[0] <= p ? 0 : end[1] <= p ? 1 : -1;
		if (b < 0) { m->failed = __LINE__; return; }
		end[b] = (v->uses ? m->use[v->first_use + v->uses - 1] : p) + 1; m->bank[i] = (signed char)b;
		if (banks < (unsigned)b + 1) banks = b + 1;
	}
	m->pooled = 0; m->pool[m->pooled++] = 3; m->pool[m->pooled++] = 14;
	if (!m->careful) m->pool[m->pooled++] = 12;
	for (unsigned r = 4 + 4 * banks; r < 12; r++) m->pool[m->pooled++] = r;
}
/* each vertex's own place in the constants */
static void place_address(struct maker *m, unsigned i, unsigned q)
{
	struct val *v = m->v + i;
	const unsigned bank = (unsigned)m->bank[i], b = 4 + 4 * bank, to = take(m, 1u << q);
	unsigned high = 0;
	vector(m, 0xf3bb0340u | VD(to) | VM(q), 0x40, HALF_D | HALF_M, Q(q), Q(to), 4);                       /* the floor of each, a whole number */
	for (unsigned u = 0; u < v->uses; u++) { const unsigned k = m->v[m->list[m->use[v->first_use + u]]].k / 2; if (k > high) high = k; }
	const unsigned first = v->uses ? m->v[m->list[m->use[v->first_use]]].k / 2 : 0;
	if (!m->careful) vector(m, 0xf2a40750u | VD(to) | VM(to), 0x40, HALF_D | HALF_M, Q(to), Q(to), 3);    /* times 16, or as far as it goes */
	for (unsigned h = 0; h < 2; h++) {
		const unsigned x = b + 2 * h, hd = 2 * to + h;
		struct instruction *t = emit(m, ALONE, 0xec500b10u | (x + 1) << 16 | x << 12 | (hd & 15) | (hd >> 4) << 5, D(hd), 0, 2);
		t->writes_core = 3u << x;
	}
	m->freed[to] = ++m->clock;
	if (m->careful) return;
	/* within the constants, or the careful program does it */
	if (high >= CONSTANTS) { m->failed = __LINE__; return; }
	for (unsigned l = 0; l < 4; l++) core(m, (l ? 0x33500e00u : 0xe3500e00u) | (b + l) << 16 | (CONSTANTS - high), 1u << (b + l) | (l ? FLAGS : 0), FLAGS, 1);      /* cmp(lo) r, #... * 16 */
	core(m, 0x2a000000u, FLAGS, CHECKED(bank), 1)->bar = 2;            /* (where to is filled in at the end) */
	const unsigned from = first ? address(m, 0xe2800e00u | first, 2, -1) : 2;
	for (unsigned l = 0; l < 4; l++) core(m, 0xe0800000u | (b + l) << 16 | (b + l) << 12 | from, 1u << (b + l) | 1u << from, 1u << (b + l), 1);
	m->pointer[bank] = 16 * (int)first;
}
/* two parts of four vertices' constants: each vertex's own go to its places in both registers */
static void place_pair(struct maker *m, unsigned i)
{
	const struct val *v = m->v + i;
	const unsigned bank = (unsigned)m->bank[v->in[0]], b = 4 + 4 * bank, x = take_two(m);
	const int step = 8 * v->k - m->pointer[bank];
	put(m, i, x); put(m, v->other, x + 1);
	if (!m->careful && step) {
		if (abs(step) > 1020) { m->failed = __LINE__; return; }
		for (unsigned l = 0; l < 4; l++) core(m, (step > 0 ? 0xe2800f00u : 0xe2400f00u) | (b + l) << 16 | (b + l) << 12 | abs(step) / 4, 1u << (b + l), 1u << (b + l), 1);
	}
	m->pointer[bank] = 8 * v->k + 8;
	for (unsigned l = 0; l < 4; l++) {
		const unsigned hd = 2 * x + l / 2, r = m->careful ? 12 : b + l;
		if (m->careful) {
			core(m, 0xe2800000u | (b + l) << 16 | 12u << 12 | v->k / 2, 1u << (b + l), 1u << 12, 1);
			core(m, 0xe3500000u | 12u << 16 | CONSTANTS, 1u << 12, FLAGS, 1);
			core(m, 0x30800000u | 2u << 16 | 12u << 12 | 4u << 7 | 12, 1u << 2 | 1u << 12 | FLAGS, 1u << 12, 1);
			core(m, 0x228d0000u | 12u << 12, FLAGS | 1u << 12, 1u << 12, 1);               /* addhs ip, sp, #0: the zeros */
			if (v->k & 1) core(m, 0xe2800008u | 12u << 16 | 12u << 12, 1u << 12, 1u << 12, 1);
		}
		struct instruction *t = emit(m, ALONE, 0xf4a00940u | DD(hd) | r << 16 | (l & 1) << 7 | (m->careful ? 15 : 13), l & 1 ? D(hd) | D(hd + 2) : 0, D(hd) | D(hd + 2), 4);
		t->reads_core = 1u << r | (m->careful ? 0 : CHECKED(bank)); t->writes_core = m->careful ? 0 : 1u << r;       /* vld2.32 {d[l], d+2[l]}, [r]! */
	}
}
/* a function of the C library */
static void place_call(struct maker *m, const struct val *v, const unsigned q[3])
{
	const unsigned op = v->k & 15, number = v->k >> 4 & 15, parts = v->k >> 8;
	const uint32_t f = (uint32_t)(uintptr_t)special;
	if (number > 3) { m->failed = __LINE__; return; }
	for (int o = 0; o < 3; o++) if (v->in[o] != NONE) to_stack(m, q[o], SCRATCH + 64 * number + 16 * o, number);
	for (unsigned r = 0; r < 16; r++) if (r < 4 || r > 7) clear(m, r);                                     /* the callee keeps only q4 to q7 */
	for (unsigned x = 0; x < 16; x++) m->constant[x] = m->window[x] = -1;
	const uint32_t words[] = {
		0xe92d000fu, 0xe28d0f00u | (16 + SCRATCH + 64 * number) / 4, 0xe3a01000u | op, 0xe3a02000u | parts,        /* push {r0-r3}; add r0, sp, #...; mov r1, #op; mov r2, #parts */
		0xe3000000u | (f & 0xf000) << 4 | 12u << 12 | (f & 0xfff), 0xe3400000u | (f >> 28) << 16 | 12u << 12 | (f >> 16 & 0xfff), 0xe12fff3cu, 0xe8bd000fu};
	for (unsigned w = 0; w < sizeof words / 4; w++) core(m, words[w], 0, 0, 1)->bar = 1;
}

static void place(struct maker *m)
{
	begin_place(m);
	for (unsigned p = 0; p < m->listed && !m->failed; p++) {
		const unsigned i = m->list[p]; struct val *v = m->v + i;
		unsigned busy = 0, q[3] = {0, 0, 0}, d = 0, to;
		for (int o = 0; o < 3; o++) if (operand(m, v, o) && m->v[v->in[o]].at >= 0) busy |= 1u << m->v[v->in[o]].at;
		for (int o = 0; o < 3; o++) if (operand(m, v, o)) { q[o] = here(m, v->in[o], busy, p); busy |= 1u << q[o]; }
		if (by_constant(v)) d = constant(m, v->k / 2, p);
		for (int o = 0; o < 3; o++) if (v->in[o] != NONE) m->v[v->in[o]].next++;
		/* a sum with a product, and a choice, end up where their first operand is */
		const int within = v->kind >= V_MLA && v->kind <= V_MLSC, over = within || v->kind == V_PICK;
		if (over && use_after(m, m->v + v->in[0]) < 100000u) {
			const unsigned other = take(m, busy);
			copy(m, other, q[0]);
			q[0] = other;
		} else if (over) give_up(m, v->in[0]);
		for (int o = 0; o < 3; o++) if (operand(m, v, o)) give_up(m, v->in[o]);
		if (v->kind == V_STORE) { store(m, q[0], address(m, 0xe2800d00u | (OUTPUT + v->k), 0, -1)); continue; }         /* add r, r0, #row * 64 */
		if (v->kind == V_ADDRESS) { place_address(m, i, q[0]); continue; }
		if (v->kind == V_PAIR) { place_pair(m, i); give_up(m, i); give_up(m, v->other); continue; }
		if (v->kind == V_CALL) { place_call(m, v, q); continue; }
		to = over ? q[0] : take(m, 0);
		put(m, i, to);
		struct instruction *t = NULL;
#define THREE(word, a, b) t = vector(m, (word) | VD(to) | VN(a) | VM(b), 0x40, HALF_D | HALF_N | HALF_M, Q(a) | Q(b), Q(to), waits[v->kind])
#define TWO(word, a) t = vector(m, (word) | VD(to) | VM(a), 0x40, HALF_D | HALF_M, Q(a), Q(to), waits[v->kind])
#define PARTLY(word, a) t = vector(m, (word) | VD(to) | VN(a) | by_part(d, v->k), 1u << 24, HALF_D | HALF_N, Q(a) | D(d), Q(to), waits[v->kind])
		switch (v->kind) {
		case V_MUL: THREE(0xf3000d50u, q[0], q[1]); break;
		case V_MULC: PARTLY(0xf3a00940u, q[0]); break;
		case V_ADD: THREE(0xf2000d40u, q[0], q[1]); break;
		case V_SUB: THREE(0xf2200d40u, q[0], q[1]); break;
		case V_MLA: THREE(0xf2000d50u, q[1], q[2]); break;
		case V_MLS: THREE(0xf2200d50u, q[1], q[2]); break;
		case V_MLAC: PARTLY(0xf3a00140u, q[1]); break;
		case V_MLSC: PARTLY(0xf3a00540u, q[1]); break;
		case V_NEG: TWO(0xf3b907c0u, q[0]); break;
		case V_ABS: TWO(0xf3b90740u, q[0]); break;
		case V_FLOOR: TWO(0xf3ba06c0u, q[0]); break;
		case V_FIXED: TWO(0xf3a90f50u, q[0]); break;          /* vcvt.u32.f32 q, q, #23 */
		case V_GREATER: THREE(0xf2000f40u, q[0], q[1]); break;
		case V_SMALLER: THREE(0xf2200f40u, q[0], q[1]); break;
		case V_GT: THREE(0xf3200e40u, q[0], q[1]); break;
		case V_GE: THREE(0xf3000e40u, q[0], q[1]); break;
		case V_BELOW: TWO(0xf3b90640u, q[0]); break;
		case V_TOP: TWO(0xf2bf0550u, q[0]); break;
		case V_OR: THREE(0xf2200150u, q[0], q[1]); break;
		case V_AND: THREE(0xf2000150u, q[0], q[1]); break;
		case V_PICK: THREE(0xf3100150u, q[1], q[2]); t->reads |= Q(to); break;
		case V_RECIPROCAL: TWO(0xf3bb0540u, q[0]); break;
		case V_RECIPROCAL_STEP: THREE(0xf2000f50u, q[0], q[1]); t->busy = 2; break;
		case V_ROOT: TWO(0xf3bb05c0u, q[0]); break;
		case V_ROOT_STEP: THREE(0xf2200f50u, q[0], q[1]); t->busy = 2; break;
		case V_DIVIDE: case V_SQUARE_ROOT:              /* one vertex after the other, in q7 (s28 to s31) */
			copy(m, 7, q[0]);
			if (v->kind == V_DIVIDE) emit(m, WHOLE, 0xeeb70a00u | 12u << 12, 0, Q(6), 2);
			for (unsigned l = 0; l < (m->exact == 1 ? 1u : 4u); l++) {
				const uint32_t s = (14u + l / 2) << 12 | (l & 1) << 22 | (14u + l / 2) | (l & 1) << 5;
				emit(m, WHOLE, (v->kind == V_DIVIDE ? 0xee800a00u | 12u << 16 : 0xeeb10ac0u) | s, Q(7) | (v->kind == V_DIVIDE ? Q(6) : 0), Q(7), 13)->busy = 10;
			}
			copy(m, to, 7);
			break;
		default: m->failed = __LINE__;
		}
		if (within) t->late = Q(to);
		give_up(m, i);
	}
}

/* --- the instructions by the cycle in which each can begin */
static struct arranger {
	struct edge { unsigned short next, to; unsigned char cost; } edge[30000];
	struct reader { unsigned short next, by; } reader[30000];
	unsigned short first[CODE], before[CODE], height[CODE], early[CODE], ready[CODE];
	unsigned edges, readers, readies, now, written;
	struct instruction *to;
} arranger;

static void edge(struct maker *m, struct arranger *a, unsigned from, unsigned to, unsigned cost)
{
	if (a->edges == sizeof a->edge / sizeof *a->edge) { m->failed = __LINE__; return; }
	a->edge[a->edges] = (struct edge){a->first[from], (unsigned short)to, (unsigned char)cost};
	a->first[from] = a->edges++; a->before[to]++;
}
/* what has to wait for what, from START to END */
static void connect(struct maker *m, struct arranger *a, unsigned start, unsigned end)
{
	enum { PLACES = 64 + 48 };
	unsigned short last[PLACES], list[PLACES];
	for (unsigned i = 0; i < PLACES; i++) last[i] = NONE, list[i] = 0;
	a->edges = a->readers = 1;
	for (unsigned i = start; i < end; i++) a->first[i] = a->before[i] = a->height[i] = a->early[i] = 0;
	for (unsigned i = start; i < end && !m->failed; i++) {
		const struct instruction *x = m->code + i;
		const uint64_t late[2] = {x->late, 0}, r[2] = {x->reads | x->late | (uint64_t)x->reads_core << 32, x->reads_kept}, w[2] = {x->writes | (uint64_t)x->writes_core << 32, x->writes_kept};
		for (unsigned half = 0; half < 2; half++) {
			for (uint64_t b = r[half]; b; b &= b - 1) {
				const unsigned bit = (unsigned)__builtin_ctzll(b), k = bit + 64 * half;
				if (last[k] == NONE) continue;
				const unsigned wait = m->code[last[k]].wait;
				edge(m, a, last[k], i, late[half] >> bit & 1 && !(x->reads >> bit & 1 && !half) ? wait > 5 ? wait - 4 : 1 : wait);
			}
			for (uint64_t b = w[half]; b; b &= b - 1) {
				const unsigned k = (unsigned)__builtin_ctzll(b) + 64 * half;
				if (last[k] != NONE) edge(m, a, last[k], i, 1);
				for (unsigned e = list[k]; e; e = a->reader[e].next) if (a->reader[e].by != i) edge(m, a, a->reader[e].by, i, 0);
				list[k] = 0; last[k] = i;
			}
			for (uint64_t b = r[half] & ~w[half]; b; b &= b - 1) {
				const unsigned k = (unsigned)__builtin_ctzll(b) + 64 * half;
				if (a->readers == sizeof a->reader / sizeof *a->reader) { m->failed = __LINE__; return; }
				a->reader[a->readers] = (struct reader){list[k], (unsigned short)i}; list[k] = a->readers++;
			}
		}
	}
	for (unsigned i = end; i-- > start;) for (unsigned e = a->first[i]; e; e = a->edge[e].next) {
		const unsigned h = a->height[a->edge[e].to] + a->edge[e].cost;
		if (h > a->height[i]) a->height[i] = (unsigned short)h;
	}
}
/* of those of these sorts (a bit each) that can begin at WHEN, the one with the longest way to the end, but not EXCEPT: its place in .ready */
static unsigned next(const struct maker *m, const struct arranger *a, unsigned sorts, unsigned when, unsigned except)
{
	unsigned best = NONE;
	for (unsigned r = 0; r < a->readies; r++) {
		const unsigned i = a->ready[r];
		if (r == except || a->early[i] > when || !(sorts >> m->code[i].sort & 1)) continue;
		if (best == NONE || a->height[i] > a->height[a->ready[best]] || (a->height[i] == a->height[a->ready[best]] && i < a->ready[best])) best = r;
	}
	return best;
}
/* the instruction in this place begins now; WORD: as this one. DONE: it is not one of two halves, or the second. */
static void begin(struct maker *m, struct arranger *a, unsigned place, uint32_t word, int done)
{
	const unsigned i = a->ready[place];
	if (a->written == CODE) { m->failed = __LINE__; return; }
	a->to[a->written] = m->code[i]; a->to[a->written++].word = word;
	if (!done) return;
	a->ready[place] = a->ready[--a->readies];
	for (unsigned e = a->first[i]; e; e = a->edge[e].next) {
		const unsigned t = a->edge[e].to, when = a->now + a->edge[e].cost;
		if (when > a->early[t]) a->early[t] = (unsigned short)when;
		if (!--a->before[t]) a->ready[a->readies++] = (unsigned short)t;
	}
}
/* Returns how many cycles the instructions take, in their order in TO. */
static unsigned arrange(struct maker *m, struct instruction *to)
{
	struct arranger *a = &arranger;
	enum { ANY = 31, NUMBERS = 1 << NUMBER, HALF = 1 << MEMORY_HALF };
	unsigned total = 0;
	a->to = to; a->written = 0;
	for (unsigned start = 0, end; start < m->size && !m->failed; start = end) {
		for (end = start + 1; end < m->size && m->code[end].bar != 1 && m->code[start].bar != 1; end++);       /* as far as the next call */
		connect(m, a, start, end);
		a->readies = a->now = 0;
		for (unsigned i = start; i < end; i++) if (!a->before[i]) a->ready[a->readies++] = (unsigned short)i;
		while (a->readies && !m->failed) {
			unsigned best = next(m, a, ANY, a->now, NONE), one, two;
			if (best == NONE) { a->now++; continue; }
			const unsigned i = a->ready[best]; const struct instruction *x = m->code + i;
			/* an operation in two halves and two loads or stores beside them take two cycles, each on its own would take three */
			unsigned wide = x->sort == HALVES ? best : x->sort == MEMORY_HALF ? next(m, a, 1 << HALVES, a->now, NONE) : NONE;
			if (wide != NONE && m->code[a->ready[wide]].busy == 1 && (one = next(m, a, HALF, a->now, NONE)) != NONE && (two = next(m, a, HALF, a->now + 1, one)) != NONE) {
				const struct instruction *w = m->code + a->ready[wide];
				const unsigned first = a->ready[one], second = a->ready[two], operation = a->ready[wide];
				begin(m, a, wide, w->low, 0); begin(m, a, one, m->code[first].word, 1);
				a->now++;
				for (wide = 0; a->ready[wide] != operation; wide++);
				begin(m, a, wide, w->high, 1);
				for (two = 0; a->ready[two] != second; two++);
				begin(m, a, two, m->code[second].word, 1);
				a->now++;
				continue;
			}
			begin(m, a, best, x->word, 1);
			if (!x->bar) {
				const unsigned other = next(m, a, x->sort == NUMBER ? ANY : NUMBERS, a->now, NONE);
				if (other != NONE && !m->code[a->ready[other]].bar && !(x->sort == NUMBER && m->code[a->ready[other]].sort == MEMORY_HALF && next(m, a, 1 << HALVES, a->now, NONE) != NONE))
					{ const unsigned busy = m->code[a->ready[other]].busy; begin(m, a, other, m->code[a->ready[other]].word, 1); a->now += busy - 1; }
			}
			a->now += x->busy;
		}
		total += a->now;
	}
	return total;
}

/* --- the finished program */
enum { MEMORY = 8 << 20 };                              /* (only what is used of it is ever there) */
static unsigned char *memory; static unsigned taken;
atomic_uint vertex_code_made;

/* The code of the instructions in .best, for as many groups as it is asked for. CAREFUL: where the other program goes on when an
 * address lies outside of the constants (NULL: none of them can). */
static vertex_run *finish(struct maker *m, vertex_run *careful)
{
	const unsigned frame = KEPT + 16 * m->kept;                /* (above it: the stack's pointer before, r0 and r1) */
	const unsigned room = 4 * (m->best_size + 40);
	if (frame / 16 > 254 || room > MEMORY - taken) return NULL;
	uint32_t *const from = (uint32_t *)(void *)(memory + taken), *p = from;
	*p++ = 0xe3510001u; *p++ = 0xb12fff1eu;             /* cmp r1, #1; bxlt lr */
	*p++ = 0xe92d4ff0u; *p++ = 0xed2d8b10u;             /* push {r4-r11, lr}; vpush {d8-d15} */
	*p++ = 0xe1a0c00du; *p++ = 0xe24dde01u + frame / 16; *p++ = 0xe3cdd00fu;       /* mov ip, sp; sub sp, sp, #frame + 16; bic sp, sp, #15 */
	*p++ = 0xe58dc000u | frame; *p++ = 0xe58d0004u + frame; *p++ = 0xe58d1008u + frame;       /* str ip, r0, r1 */
	if (m->careful) { *p++ = 0xf2800050u; *p++ = 0xf40d0aefu; }      /* vmov.i32 q0, #0; vst1.64 {d0, d1}, [sp:128] */
	uint32_t *const top = p, *cold[16]; unsigned colds = 0;
	for (unsigned i = 0; i < m->best_size; i++) {
		if (m->best[i].bar == 2) { if (colds == 16) return NULL; cold[colds++] = p; }
		*p++ = m->best[i].word;
	}
	*p++ = 0xe2800010u; *p++ = 0xe2511001u;             /* add r0, r0, #16; subs r1, r1, #1 */
	*p = 0x1a000000u | ((uint32_t)(top - p - 2) & 0xffffff); p++;
	*p++ = 0xe59dd000u | frame; *p++ = 0xecbd8b10u; *p++ = 0xe8bd8ff0u;            /* ldr sp; vpop; pop {r4-r11, pc} */
	if (colds) {
		if (!careful) return NULL;
		for (unsigned i = 0; i < colds; i++) *cold[i] |= (uint32_t)(p - cold[i] - 2) & 0xffffff;
		*p++ = 0xe59d0004u + frame; *p++ = 0xe59d1008u + frame; *p++ = 0xe59dd000u | frame;    /* all groups once more */
		*p++ = 0xecbd8b10u; *p++ = 0xe8bd4ff0u;
		*p = 0xea000000u | ((uint32_t)((const uint32_t *)(const void *)careful - p - 2) & 0xffffff); p++;
	}
	__builtin___clear_cache((char *)from, (char *)p);
	taken = ((unsigned)((unsigned char *)p - memory) + 63) & ~63u;
	atomic_fetch_add_explicit(&vertex_code_made, 1, memory_order_release);
	return (vertex_run *)(void *)from;
}

/* The stores of a program: OUT[i] is the node for the output's part i, NONE for none. */
static vertex_run *make(struct maker *m, const unsigned short out[64], int exact, struct vertex_code_numbers *numbers)
{
	vertex_run *run = NULL;
	const struct graph *g = &m->g;
	static unsigned short todo[NODES];
	int indexed = 0;
	if (g->failed) return NULL;
	if (!memory) {
		void *at = mmap(NULL, MEMORY, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (at == MAP_FAILED) return NULL;
		memory = at;
	}
	/* how often each value is used by those that are needed */
	memset(m->uses, 0, sizeof m->uses);
	unsigned n = 0;
	for (int i = 0; i < 64; i++) if (out[i] != NONE && !m->uses[out[i]]++) todo[n++] = out[i];
	while (n) {
		const struct node *p = g->node + todo[--n];
		indexed |= p->op == IND;
		for (int o = 0; o < 4; o++) if (p->in[o] != NONE && !m->uses[p->in[o]]++) todo[n++] = p->in[o];
	}
	for (int careful = indexed; careful >= 0; careful--) {
		unsigned best = ~0u, best_kept = 0;
		static const unsigned char tries[][2] = {{2, 14}, {1, 15}};      /* (more of them find little that is better) */
		m->exact = (unsigned)exact; m->taboo = exact ? 3 << 6 : 0; m->careful = (unsigned)careful; m->best_size = 0;
		for (unsigned t = 0; t < (careful ? 1 : sizeof tries / sizeof *tries); t++) {
			m->cached = tries[t][0]; m->limit = tries[t][1] - (exact ? 2 : 0); m->failed = m->count = m->calls = 0;
			memset(m->of, 0xff, sizeof m->of);
			for (int i = 0; i < 64; i++) if (out[i] != NONE) { const unsigned x = lower(m, out[i]); add(m, V_STORE, i, x, NONE, NONE); }
			if (!m->failed) order(m);
			if (!m->failed) place(m);
			if (m->failed) continue;
			static struct instruction sorted[CODE];
			const unsigned cycles = arrange(m, sorted);
			if (m->failed || cycles >= best) continue;
			best = cycles; best_kept = m->kept; m->best_size = arranger.written; memcpy(m->best, sorted, arranger.written * sizeof *sorted);
		}
		if (best == ~0u) { if (careful) return NULL; break; }
		m->kept = best_kept;
		numbers->cycles = best;
		vertex_run *const made = finish(m, run);
		if (!made) return careful ? NULL : run;
		run = made;
	}
	return run;
}

static struct maker *start(const uint32_t (*code)[4], unsigned count)
{
	pthread_mutex_lock(&making);
	if (!maker) maker = calloc(1, sizeof *maker);
	if (maker) build(&maker->g, code, count);
	return maker;
}

unsigned vertex_code_failed(void) { return maker ? maker->failed : 0; }
void vertex_code_forget(void) { taken = 0; }

vertex_run *vertex_code(const uint32_t (*code)[4], unsigned count, int exact, struct vertex_code_numbers *numbers)
{
	struct vertex_code_numbers none = {0};
	vertex_run *run = NULL;
	struct maker *m = start(code, count);
	if (m) {
		unsigned short out[64];
		for (unsigned i = 0; i < 64; i++) out[i] = i % 4 < parts_read[i / 4] && (i < 4 || m->g.wrote >> i / 4 & 1) ? m->g.out[i] : NONE;
		if (!numbers) numbers = &none;
		*numbers = none; numbers->outputs = m->g.wrote | 1;
		run = make(m, out, exact, numbers);
	}
	pthread_mutex_unlock(&making);
	return run;
}

/* --- programs that the GPU does a part of */
/* The GPU can work out the two colours and the four places in textures itself: it has to for every vertex anyway what the processor
 * would only hand on. What both need, the processor works out once and passes on, in the places of what the GPU works out. */
enum { PARTS = 24, GIVEN = 24, SHARED = 32 };           /* of these outputs; values from vertex to vertex; constants */
struct rest { unsigned count; unsigned short out[PARTS]; struct { unsigned char op; unsigned short a, b; } line[]; };
struct set { unsigned char in[NODES]; };
struct division { struct set own, given, constant; unsigned owns, gives, constants, hard; };

static unsigned part_of(unsigned i) { return i < 8 ? 12 + i : 28 + i; }        /* outputs 3, 4 and 9 to 12 */
static int is_part(unsigned o) { return (o >= 12 && o < 20) || (o >= 36 && o < 52); }
static int is_leaf(unsigned op) { return op == IN || op == C || op == LIT; }

/* ALL gets N and everything that it is made from */
static void with(const struct graph *g, unsigned n, struct set *all)
{
	static unsigned short todo[4 * NODES];
	unsigned left = 0;
	todo[left++] = n;
	while (left) {
		const unsigned i = todo[--left];
		if (all->in[i]) continue;
		all->in[i] = 1;
		for (int o = 0; o < 4; o++) if (g->node[i].in[o] != NONE) todo[left++] = g->node[i].in[o];
	}
}
static unsigned work(const struct graph *g, const struct set *s)
{
	unsigned n = 0;
	for (unsigned i = 0; i < g->count; i++) n += s->in[i] && !is_leaf(g->node[i].op);
	return n;
}
/* the GPU's part when the processor has DONE: its own values, those it is given, the constants it reads */
static void divide(const struct graph *g, const struct set *done, int roots, struct division *d)
{
	static unsigned short todo[4 * NODES];
	unsigned left = 0;
	memset(d, 0, sizeof *d);
	for (unsigned i = 0; i < PARTS; i++) todo[left++] = g->out[part_of(i)];
	while (left) {
		const unsigned i = todo[--left]; const struct node *n = g->node + i;
		if (d->own.in[i]) continue;
		if (n->op == IN || (done->in[i] && n->had && n->op != C && n->op != LIT)) { d->gives += !d->given.in[i]; d->given.in[i] = 1; }
		else if (n->op == C) { d->constants += !d->constant.in[i]; d->constant.in[i] = 1; }
		else {
			d->own.in[i] = 1; d->owns++;
			d->hard += n->op == RCP || n->op == RCC || n->op == IND || n->op == SPECIAL || (!roots && n->op == RSQ);
			for (int o = 0; o < 4; o++) if (n->in[o] != NONE) todo[left++] = n->in[o];
		}
	}
}
static unsigned excess(const struct division *d) { return (d->gives > GIVEN ? d->gives - GIVEN : 0) + (d->constants > SHARED ? d->constants - SHARED : 0) + 8 * d->hard; }

/* Gives the processor more until the GPU's part fits: GIVEN values, SHARED constants, and nothing that a GPU works out in another way.
 * KEEP: which colours (a bit each) stay with the processor. */
static int cut(const struct graph *g, unsigned keep, int roots, struct division *d)
{
	static struct set all, done, more, best_done; static struct division parts, best_parts;
	memset(&all, 0, sizeof all); memset(&done, 0, sizeof done);
	for (unsigned o = 0; o < 64; o++) if (o % 4 < parts_read[o / 4]) {
		with(g, g->out[o], &all);
		if (!is_part(o) || (o < 20 && keep >> (o / 4 - 3) & 1)) with(g, g->out[o], &done);
	}
	divide(g, &done, roots, d);
	while (excess(d)) {
		unsigned best[5] = {~0u}; int found = 0;
		for (unsigned i = 0; i < g->count; i++) {
			if (!d->own.in[i] || !g->node[i].had || done.in[i]) continue;
			more = done; with(g, i, &more);
			divide(g, &more, roots, &parts);
			const unsigned e = excess(&parts), before = excess(d);
			if (!(e < before || (e == before && parts.hard < d->hard))) continue;
			/* the least work, then the least that is still too much */
			const unsigned score[5] = {work(g, &more), e, parts.hard, parts.gives + parts.constants, i};
			int less = !found;
			for (int k = 0; k < 5 && !less; k++) { if (score[k] > best[k]) break; less = score[k] < best[k]; }
			if (less) { found = 1; memcpy(best, score, sizeof best); best_done = more; best_parts = parts; }
		}
		if (!found) return 0;
		done = best_done; *d = best_parts;
	}
	return work(g, &all) >= work(g, &done) + 4 && d->gives;
}

/* The bits of the largest power of two that the values and constants may come to without an overflow in the GPU's part. */
static unsigned limit_of(const struct graph *g, const struct division *d)
{
	static unsigned m[NODES];
	for (unsigned top = 120; top; top--) {
		unsigned most = 0;
		for (unsigned i = 0; i < g->count; i++) {
			const struct node *n = g->node + i; unsigned x = 0;
			if (d->given.in[i] || d->constant.in[i]) x = top;
			else if (!d->own.in[i]) continue;
			else if (n->op == RSQ) x = 65;
			else if (n->op == MUL) x = m[n->in[0]] + m[n->in[1]];
			else if (n->op != LIT && n->op != LT && n->op != GE) {
				for (int o = 0; o < 4; o++) if (n->in[o] != NONE && m[n->in[o]] > x) x = m[n->in[o]];
				x += n->op == ADD;
			}
			m[i] = x; if (x > most) most = x;
		}
		if (most <= 121) return (127 + top) << 23;
	}
	return 0;
}

static char *print(char *p, char *end, const char *form, ...) __attribute__((format(printf, 3, 4)));
static char *print(char *p, char *end, const char *form, ...)
{
	va_list a; va_start(a, form);
	const int n = vsnprintf(p, (size_t)(end - p), form, a);
	va_end(a);
	return n < 0 || n >= end - p ? end - 1 : p + n;
}
/* the GPU's part in its language. PLACE: of the values that it is given, and of its constants, each from 0 on */
static char *shader(const struct graph *g, const struct division *d, const unsigned char *place)
{
	enum { ROOM = 32768, FIRST = 4, PLANES = 216 };     /* (the first part of h2Attr1, and where the constants begin in the uniforms: Plan103 in h2-gpu.c) */
	char *const text = malloc(ROOM), *p = text, *const end = text + ROOM;
	if (!text) return NULL;
	for (unsigned i = 0; i < g->count; i++) {
		const struct node *n = g->node + i; const unsigned a = n->in[0], b = n->in[1];
		if (!d->own.in[i] && !d->given.in[i] && !d->constant.in[i]) continue;
		p = print(p, end, "precise highp float v%u=", i);
		if (d->given.in[i]) { p = print(p, end, "h2Attr%u.%c;\n", (FIRST + place[i]) / 4, "xyzw"[place[i] % 4]); continue; }
		switch (n->op) {
		case C: p = print(p, end, "planes[%u].%c;\n", (PLANES + place[i]) / 4, "xyzw"[place[i] % 4]); break;
		case LIT: p = print(p, end, "%u.0;\n", n->k); break;
		case RSQ: p = print(p, end, "root117(abs(v%u));\n", a); break;
		case MUL: p = print(p, end, "v%u*v%u;\n", a, b); break;
		case ADD: p = print(p, end, "v%u+v%u;\n", a, b); break;
		case NEG: p = print(p, end, "-v%u;\n", a); break;
		case MIN: p = print(p, end, "(v%u<v%u?v%u:v%u);\n", a, b, a, b); break;
		case MAX: p = print(p, end, "(v%u>=v%u?v%u:v%u);\n", a, b, a, b); break;
		case LT: p = print(p, end, "(v%u<v%u?1.0:0.0);\n", a, b); break;
		case GE: p = print(p, end, "(v%u>=v%u?1.0:0.0);\n", a, b); break;
		default: free(text); return NULL;
		}
	}
	for (unsigned i = 0; i < PARTS; i += 4)
		p = print(p, end, "%shighp vec4 tex101_%u=vec4(v%u,v%u,v%u,v%u);", i ? "\n" : "", i / 4, g->out[part_of(i)], g->out[part_of(i + 1)], g->out[part_of(i + 2)], g->out[part_of(i + 3)]);
	if (p == end - 1) { free(text); return NULL; }
	return text;
}
/* and for the processor, for the draws that end up without it */
static struct rest *rest_of(const struct graph *g, const struct division *d, const unsigned char *place)
{
	struct rest *r = malloc(sizeof *r + (d->owns + d->gives + d->constants) * sizeof *r->line);
	static unsigned short at[NODES];
	if (!r) return NULL;
	r->count = 0;
	for (unsigned i = 0; i < g->count; i++) {
		const struct node *n = g->node + i;
		if (!d->own.in[i] && !d->given.in[i] && !d->constant.in[i]) continue;
		at[i] = r->count;
		r->line[r->count].op = d->given.in[i] ? IN : n->op;
		r->line[r->count].a = d->given.in[i] || n->op == C ? place[i] : n->op == LIT ? n->k : at[n->in[0]];
		r->line[r->count++].b = n->in[1] != NONE && !d->given.in[i] ? at[n->in[1]] : 0;
	}
	for (unsigned i = 0; i < PARTS; i++) r->out[i] = at[g->out[part_of(i)]];
	return r;
}

static float of_bits(uint32_t w) { float f; memcpy(&f, &w, 4); return f; }
static uint32_t bits_of(float f) { uint32_t w; memcpy(&w, &f, 4); return w; }
/* One over the square root, in the steps that the vector unit takes for it: from its two tables of estimates. */
static float inverse_root(float x)
{
	const uint32_t b = bits_of(x) & 0x7fffffffu, e = b >> 23;
	if (!e || e == 255) return of_bits(0x7fc00000u);
	x = of_bits(b);
	const float m = (float)((b >> 16 & 127) * 2 + 257) * (b >> 23 & 1 ? 1.f / 256 : 1.f / 128);           /* the middle of the numbers that share an estimate */
	float y = of_bits((190 - ((e + 1) >> 1)) << 23 | ((uint32_t)(512 / sqrtf(m) + .5f) - 256) << 15);
	for (int i = 0; i < 2; i++) y *= (3.f - (x * y) * y) * .5f;
	const float a = x * y; const uint32_t w = bits_of(a);
	const float q = of_bits((253 - (w >> 23)) << 23 | ((uint32_t)(262144.f / (float)(((w >> 15 & 255) << 1) + 513) + .5f) - 256) << 15);
	return q * (2.f - a * q);
}
void vertex_rest(const struct vertex_split *s, float places[24], const float constants[32])
{
	const struct rest *r = s->rest;
	float v[NODES];
	for (unsigned i = 0; i < r->count; i++) {
		const unsigned a = r->line[i].a, b = r->line[i].b;
		switch (r->line[i].op) {
		case IN: v[i] = places[a]; break;
		case C: v[i] = constants[a]; break;
		case LIT: v[i] = (float)a; break;
		case RSQ: v[i] = inverse_root(v[a]); break;
		case MUL: v[i] = v[a] * v[b]; break;
		case ADD: v[i] = v[a] + v[b]; break;
		case NEG: v[i] = -v[a]; break;
		case MIN: v[i] = v[a] < v[b] ? v[a] : v[b]; break;
		case MAX: v[i] = v[a] >= v[b] ? v[a] : v[b]; break;
		case LT: v[i] = v[a] < v[b] ? 1.f : 0.f; break;
		default: v[i] = v[a] >= v[b] ? 1.f : 0.f; break;
		}
	}
	for (unsigned i = 0; i < PARTS; i++) { const float x = v[r->out[i]]; places[i] = i >= 8 ? x : x < 0.f ? 0.f : x > 1.f ? 1.f : x; }
}

int vertex_split(const uint32_t (*code)[4], unsigned count, int roots, struct vertex_split *to)
{
	static struct division d;
	struct vertex_code_numbers numbers = {0};
	struct maker *m = start(code, count);
	int fine = m && !m->g.failed;
	memset(to, 0, sizeof *to);
	for (unsigned i = 0; fine && i < m->g.count; i++) fine = m->g.node[i].op != C || is_constant(&m->g, i);       /* (one that is not there) */
	if (fine) {
		const struct graph *g = &m->g;
		/* the first division that fits: all the GPU can do, or with one of the colours, or both, left to the processor */
		unsigned keep = 0;
		while (keep < 4 && !cut(g, keep, roots, &d)) keep++;
		if (keep < 4) {
			static unsigned char place[NODES];
			unsigned short out[64]; unsigned given = 0;
			for (unsigned o = 0; o < 64; o++) out[o] = o < 4 || ((o == 20 || o == 24) && g->wrote >> o / 4 & 1) ? g->out[o] : NONE;
			for (unsigned i = 0; i < PARTS; i++) out[part_of(i)] = 0;
			for (unsigned i = 0; i < g->count; i++) if (d.given.in[i]) { place[i] = (unsigned char)given; out[part_of(given++)] = (unsigned short)i; }
			for (unsigned i = 0; i < 4 * CONSTANTS; i++) for (unsigned j = 0; j < g->count; j++) if (d.constant.in[j] && g->node[j].k == i) { place[j] = (unsigned char)to->constants; to->slots[to->constants++] = (short)i; }
			to->limit = limit_of(g, &d); to->shader = shader(g, &d, place); to->rest = rest_of(g, &d, place);
			to->run = make(m, out, 0, &numbers);
		}
	}
	pthread_mutex_unlock(&making);
	if (!to->run || !to->shader || !to->rest || !to->limit) memset(to, 0, sizeof *to);        /* (.run tells whether there is one) */
	return to->run != NULL;
}
