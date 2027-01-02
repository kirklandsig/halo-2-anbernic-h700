/* The game packs its data and was written for a processor that reads and writes at any address. ARM does that too, but not with each of
 * its instructions: the others end the program with a fault. tools/game/build.py tells the compiler so. An access that slipped through
 * all the same is done here in small pieces, and the program goes on behind it. */
#define _GNU_SOURCE
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>
#include <ucontext.h>
#include <unistd.h>
#include "odd.h"

struct access {
	int load, back;              /* back: the base register becomes `next` */
	unsigned base, at, next;
	unsigned even;               /* the instruction needs an address that is a multiple of this */
	unsigned fill;               /* what was loaded is repeated up to here */
	int half;                    /* what was loaded is half a register, and the other half becomes 0 */
	unsigned count;
	struct { void *of; unsigned bytes; } piece[16];
};

static atomic_uint places[8];

/* A line for each of the first places. (Only from a signal handler: no printf.) */
static void tell(unsigned pc, unsigned address)
{
	static char const digits[] = "0123456789abcdef";
	char line[] = "H2ODD an access to the odd address 00000000 at 00000000 was done by hand\n";
	unsigned i, k;
	for (i = 0; i < sizeof(places) / sizeof(*places); i++)
	{
		unsigned there = 0;
		if (atomic_compare_exchange_strong(&places[i], &there, pc))
			break;
		if (there == pc)
			return;
	}
	if (i == sizeof(places) / sizeof(*places))
		return;
	for (k = 0; k < 8; k++)
		line[35 + k] = digits[address >> (28 - 4 * k) & 15], line[47 + k] = digits[pc >> (28 - 4 * k) & 15];
	if (write(STDERR_FILENO, line, sizeof(line) - 1) < 0)
		return;
}

/* r: the registers; vectors: d0 to d31, or NULL. 0: none of the instructions that need an even address */
static int decode(unsigned i, unsigned long *r, unsigned char *vectors, struct access *a)
{
	unsigned const base = i >> 16 & 15, t = i >> 12 & 15, vector = (i >> 22 & 1) << 4 | t, at = r[base];
	int const before = i >> 24 & 1, up = i >> 23 & 1, back = i >> 21 & 1;
	unsigned k;
	a->load = i >> 20 & 1, a->back = back, a->base = base, a->at = a->next = at, a->even = 4, a->fill = 0, a->half = 0, a->count = 1;
	if (base == 15)
		return 0;                /* (constants among the code: never at an odd address) */
	if (i >> 28 == 15)
	{
		/* vld1, vst1: whole registers, one element, or one element repeated */
		unsigned const step = i & 15, kind = i >> 8 & 15, size = i >> 10 & 3, hint = i >> 4 & 3;
		unsigned char *const d = vectors + 8 * vector;
		unsigned bytes;
		if ((i & 0x0f100000) != 0x04000000 || !vectors)
			return 0;
		a->load = back;
		if (!up)
		{
			bytes = kind == 7 ? 8 : kind == 10 ? 16 : kind == 6 ? 24 : kind == 2 ? 32 : 0;
			if (!hint || hint > 1 && (bytes & 8 || hint == 3 && bytes == 16))
				return 0;
			a->even = 4u << hint;
			a->piece[0].of = d, a->piece[0].bytes = bytes;
		}
		else if (kind & 3)
			return 0;
		else if (size != 3)
		{
			if ((i >> 4 & (size == 2 ? 7 : 3)) != (size == 2 ? 3 : 1) || !size)
				return 0;
			a->even = bytes = 1u << size;
			a->piece[0].of = d + (i >> (5 + size) & 7u >> size) * bytes, a->piece[0].bytes = bytes;
		}
		else
		{
			unsigned const element = i >> 6 & 3;
			if (!a->load || !(hint & 1) || element < 1 || element > 2)
				return 0;
			a->even = bytes = 1u << element;
			a->piece[0].of = d, a->piece[0].bytes = bytes, a->fill = 8 << (i >> 5 & 1);
		}
		if (!bytes || vector + (bytes + a->fill) / 8 > 32)
			return 0;
		a->back = step != 15;
		a->next = at + (step == 13 ? bytes : r[step]);
		return 1;
	}
	if ((i & 0x0e400000) == 0x08000000)
	{
		/* ldm, stm */
		unsigned const all = 4 * __builtin_popcount(i & 0xffff);
		a->next = up ? at + all : at - all;
		a->at = (up ? at : a->next) + (before == up ? 4 : 0);
		for (a->count = k = 0; k < 15; k++)
			if (i >> k & 1)
				a->piece[a->count].of = &r[k], a->piece[a->count++].bytes = 4;
		if (a->load && i >> base & 1)
			a->back = 0;
		return a->count && !(i & 0x8000);
	}
	if ((i & 0x0f800ff0) == 0x01800c90 && ((a->load ? i : i >> 12) & 15) == 15 && ((a->load ? i >> 12 : i) & 15) != 15 && (i >> 21 & 1) == (i >> 22 & 1))
	{
		/* lda, stl, ldah, stlh: a word or half of one, in order with what is read and written around it */
		a->piece[0].of = &r[a->load ? t : i & 15];
		a->piece[0].bytes = a->even = back ? 2 : 4;
		a->half = back, a->back = 0;
		return 1;
	}
	if ((i & 0x0e1000d0) == 0x000000d0)
	{
		/* ldrd, strd */
		unsigned const offset = i >> 22 & 1 ? (i >> 4 & 0xf0) | (i & 15) : r[i & 15];
		a->next = up ? at + offset : at - offset;
		a->at = before ? a->next : at;
		a->back = back || !before;
		a->load = !(i >> 5 & 1);
		a->piece[0].of = &r[t], a->piece[0].bytes = 8;
		return !(t & 1) && t != 14 && (before || !back);
	}
	if ((i & 0x0e000e00) == 0x0c000a00 && vectors && (before || up))
	{
		/* vldr, vstr, vldm, vstm */
		int const wide = i >> 8 & 1, one = before && !back;
		unsigned const offset = (i & 255) * 4, first = wide ? 8 * vector : 4 * (t << 1 | (i >> 22 & 1));
		a->next = up ? at + offset : at - offset;
		a->at = one || !up ? a->next : at;
		a->piece[0].of = vectors + first;
		a->piece[0].bytes = one ? 4 << wide : wide ? offset & ~7u : offset;
		return (one || before != up && !(wide && i & 1)) && a->piece[0].bytes && first + a->piece[0].bytes <= (wide ? 256 : 128);
	}
	return 0;
}

/* The other instruction set of these processors, in which the most used instructions are 2 bytes long */
static int decode_thumb(unsigned short const *at, unsigned long *r, unsigned char *vectors, struct access *a, unsigned *length)
{
	unsigned i = at[0], k;
	*length = i >> 11 > 28 ? 4 : 2;
	if (*length == 2)
	{
		/* ldm, stm: always with the new base, unless it is loaded itself */
		unsigned const base = i >> 8 & 7;
		return i >> 12 == 12 && decode(0xe8a00000 | (i >> 11 & 1) << 20 | base << 16 | (i & 255), r, vectors, a);
	}
	i = i << 16 | at[1];
	if (i >> 24 == 0xf9)
		return decode(i ^ 0x0d000000, r, vectors, a);
	if ((i & 0xffe00f0f) == 0xe8c00f0f && (i >> 4 & 15) >= 9 && (i >> 4 & 15) <= 10)
	{
		/* lda, stl, ldah, stlh */
		int const half = (i >> 4 & 15) == 9, load = i >> 20 & 1;
		return decode(0xe1800c90 | (half ? 3 : 0) << 21 | load << 20 | (i & 0xf0000) | (load ? (i & 0xf000) | 15 : 0xf000 | (i >> 12 & 15)), r, vectors, a);
	}
	if ((i & 0xfe400000) == 0xe8400000 && i & 0x01200000)
	{
		/* ldrd, strd: any two registers */
		unsigned const base = i >> 16 & 15, offset = (i & 255) * 4, moved = i >> 23 & 1 ? r[base] + offset : r[base] - offset;
		int const before = i >> 24 & 1;
		a->load = i >> 20 & 1, a->back = i >> 21 & 1, a->base = base, a->at = before ? moved : r[base], a->next = moved;
		a->even = 4, a->fill = 0, a->half = 0, a->count = 2;
		for (k = 0; k < 2; k++)
			a->piece[k].of = &r[i >> (12 - 4 * k) & 15], a->piece[k].bytes = 4;
		return base != 15 && (i >> 12 & 15) != 15 && (i >> 8 & 15) != 15;
	}
	return i >> 28 == 14 && decode(i, r, vectors, a);
}

/* In the handler of a SIGBUS (BUS_ADRALN) or, from this kernel, a SIGSEGV (SEGV_MAPERR) at `fault`: does that access, if it was one to an
 * odd address, and moves on. 0: it was something else. */
int h2_odd_access(void *context, void const *fault)
{
	ucontext_t *const u = context;
	unsigned long *const r = &u->uc_mcontext.arm_r0, *const state = &u->uc_mcontext.arm_cpsr, *const room = (unsigned long *)u->uc_regspace;
	unsigned char *vectors = NULL;
	unsigned const pc = r[15], thumb = *state & 0x20;
	unsigned length = 4, all, k, at;
	struct access a;
	for (k = 0; k + 66 <= sizeof(u->uc_regspace) / sizeof(*room) && !vectors; k += 2)
		if (room[k] == 0x56465001)
			vectors = (unsigned char *)&room[k + 2];   /* (as the kernel keeps them for the time of a signal) */
	if (!(thumb ? decode_thumb((unsigned short const *)pc, r, vectors, &a, &length) : decode(*(unsigned const *)pc, r, vectors, &a)))
		return 0;
	for (k = all = 0; k < a.count; k++)
		all += a.piece[k].bytes;
	if (!(a.at & (a.even - 1)) || (unsigned)(uintptr_t)fault - a.at >= all)
		return 0;
	atomic_thread_fence(memory_order_seq_cst);
	if (!a.load)
		for (k = 0, at = a.at; k < a.count; at += a.piece[k++].bytes)
			memcpy((void *)(uintptr_t)at, a.piece[k].of, a.piece[k].bytes);
	if (a.back)
		r[a.base] = a.next;
	if (a.load)
		for (k = 0, at = a.at; k < a.count; at += a.piece[k++].bytes)
		{
			if (a.half)
				*(unsigned long *)a.piece[k].of = 0;
			memcpy(a.piece[k].of, (void *)(uintptr_t)at, a.piece[k].bytes);
		}
	for (k = a.load ? a.piece[0].bytes : a.fill; k < a.fill; k += a.piece[0].bytes)
		memcpy((unsigned char *)a.piece[0].of + k, a.piece[0].of, a.piece[0].bytes);
	atomic_thread_fence(memory_order_seq_cst);
	tell(pc, a.at);
	r[15] = pc + length;
	if (thumb)
	{
		/* one instruction less of an "if then" block */
		unsigned it = (*state >> 25 & 3) | (*state >> 8 & 0xfc);
		it = it & 7 ? (it & 0xe0) | (it << 1 & 0x1f) : 0;
		*state = (*state & ~0x0600fc00ul) | (unsigned long)(it & 3) << 25 | (it & 0xfc) << 8;
	}
	return 1;
}
