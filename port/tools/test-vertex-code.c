/* SPDX-License-Identifier: GPL-3.0-or-later */
/* test-vertex-code [programs] [seed]: the code that src/vertex-code.c makes of random vertex programs, against a plain interpreter of their
 * instructions, bit by bit. Nothing of a game is needed. tools/test-vertex-code.sh builds and runs it. */
#include "../src/vertex-code.h"
#include <arm_neon.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { GROUPS = 4, ROWS = 206 };
typedef float row[GROUPS][4];
static row before[ROWS] __attribute__((aligned(16))), rows[ROWS] __attribute__((aligned(16)));
static float constants[192][4];

static unsigned long long state;
static unsigned any(unsigned below) { state ^= state << 13; state ^= state >> 7; state ^= state << 17; return (unsigned)(state >> 20) % below; }
static float number(int wild)
{
	static const float odd[] = {0.f, -0.f, 1.f, -1.f, INFINITY, -INFINITY, NAN, 1e-40f, -1e-40f, 1e20f, -1e20f, 1e-20f, 3e38f, 1e-38f, 191.f, 192.f, -1.5f, 2e9f, -3e9f};
	return wild && !any(4) ? odd[any(sizeof odd / sizeof *odd)] : (float)any(1 << 24) / (1 << 22) - 1.f;
}

/* an instruction: the fields of its four words, as the port's rows.c has them */
static void instruction(uint32_t w[4], int last, int addresses, int functions)
{
	unsigned vector = any(8) ? 1 + any(12) : 0, scalar = any(3) ? 0 : 1 + any(functions ? 7 : 4);
	const int indexed = addresses && !any(4);
	if (addresses && !any(12)) vector = 13;
	w[0] = 0;
	w[1] = scalar << 25 | vector << 21 | any(addresses ? 200 : 192) << 13 | any(16) << 9 | !any(4) << 8 | (any(2) ? 0x1b : any(256));
	w[2] = any(13) << 28 | (1 + any(3)) << 26 | !any(4) << 25 | (any(2) ? 0x1b : any(256)) << 17 | any(13) << 13 | (1 + any(3)) << 11 | !any(4) << 10 | (any(2) ? 0x1b : any(256)) << 2;
	const unsigned temporary = any(13), to = any(13), out = any(13);
	w[2] |= temporary >> 2;
	w[3] = (temporary & 3) << 30 | (1 + any(3)) << 28 | (any(3) ? any(16) : 0) << 24 | to << 20 | (scalar && any(3) ? any(16) : 0) << 16 | (any(2) ? any(16) : 0) << 12 | 1 << 11
		| out << 3 | (scalar && any(2)) << 2 | indexed << 1 | last;
}

static unsigned bits(uint32_t word, unsigned at, unsigned n) { return word >> at & ((1u << n) - 1); }
static void operand(float to[4], unsigned kind, unsigned parts, int negative, const float *temporary, const float *input, const float *constant)
{
	static const float none[4];
	const float *const from = kind == 1 ? temporary : kind == 2 ? input : kind == 3 ? constant : none;
	for (int i = 0; i < 4; i++) { const float x = from[parts >> (6 - 2 * i) & 3]; to[i] = negative ? -x : x; }
}
static void write(float *to, const float *from, unsigned mask) { for (int i = 0; i < 4; i++) if (mask & 8 >> i) to[i] = from[i]; }
/* the two quotients: EXACT as C has them, otherwise from the processor's estimates */
static float over(float x, int exact)
{
	if (exact) return 1.f / x;
	const float32x4_t v = vdupq_n_f32(x), e = vrecpeq_f32(v);
	return vgetq_lane_f32(vmulq_f32(e, vrecpsq_f32(e, v)), 0);
}
static float over_root(float x, int exact)
{
	if (exact) return 1.f / sqrtf(fabsf(x));
	const float32x4_t v = vdupq_n_f32(fabsf(x)); float32x4_t e = vrsqrteq_f32(v);
	for (int i = 0; i < 2; i++) e = vmulq_f32(vrsqrtsq_f32(vmulq_f32(v, e), e), e);
	return over(vgetq_lane_f32(vmulq_f32(v, e), 0), 0);
}
static void function(unsigned op, const float c[4], float to[4])
{
	const float s = c[0];
	to[3] = 1.f;
	if (op == 5) { to[0] = exp2f(floorf(s)); to[1] = s - floorf(s); to[2] = exp2f(s); }
	else if (op == 6) {
		if (s == 0.f) { to[0] = to[2] = -INFINITY; to[1] = 1.f; return; }
		const float e = floorf(log2f(fabsf(s))); to[0] = e; to[1] = fabsf(s) / exp2f(e); to[2] = log2f(fabsf(s));
	} else {
		const float power = c[3] < -127.9961f ? -127.9961f : c[3] > 127.9961f ? 127.9961f : c[3];
		to[0] = 1.f; to[1] = c[0] > 0.f ? c[0] : 0.f; to[2] = c[0] > 0.f && c[1] > 0.f ? powf(c[1], power) : 0.f;
	}
}
/* one vertex, one instruction after the other */
static void interpret(const uint32_t (*w)[4], unsigned count, const float in[16][4], float out[16][4], int exact)
{
	float r[16][4] = {{0}}, address = 0;
	for (int o = 0; o < 16; o++) out[o][0] = out[o][1] = out[o][2] = 0, out[o][3] = 1;
	for (unsigned j = 0; j < count; j++, w++) {
		const unsigned vector = bits((*w)[1], 21, 4), scalar = bits((*w)[1], 25, 3), to = bits((*w)[3], 20, 4), vector_mask = bits((*w)[3], 24, 4), scalar_mask = bits((*w)[3], 16, 4), out_mask = bits((*w)[3], 12, 4);
		const float place = (float)bits((*w)[1], 13, 8) + (bits((*w)[3], 1, 1) && address == address ? floorf(address) : 0.f), *const input = in[bits((*w)[1], 9, 4)];
		static const float none[4];
		const float *const constant = place >= 0.f && place < 192.f ? constants[(int)place] : none;
		float a[4], b[4], c[4], v[4] = {0}, s[4] = {0};
		memcpy(r[12], out[0], 16);
		operand(a, bits((*w)[2], 26, 2), bits((*w)[1], 0, 8), bits((*w)[1], 8, 1), r[bits((*w)[2], 28, 4)], input, constant);
		operand(b, bits((*w)[2], 11, 2), bits((*w)[2], 17, 8), bits((*w)[2], 25, 1), r[bits((*w)[2], 13, 4)], input, constant);
		operand(c, bits((*w)[3], 28, 2), bits((*w)[2], 2, 8), bits((*w)[2], 10, 1), r[bits((*w)[2], 0, 2) << 2 | bits((*w)[3], 30, 2)], input, constant);
		for (int i = 0; i < 4; i++) switch (vector) {
			case 1: v[i] = a[i]; break;
			case 2: v[i] = a[i] * b[i]; break;
			case 3: v[i] = a[i] + c[i]; break;
			case 4: v[i] = a[i] * b[i]; v[i] = v[i] + c[i]; break;
			case 5: case 6: case 7: {
				const float x = a[0] * b[0], y = a[1] * b[1], z = a[2] * b[2], u = a[3] * b[3];
				v[i] = x + y; v[i] = v[i] + z;
				if (vector > 5) v[i] = v[i] + (vector == 6 ? b[3] : u);
				break;
			}
			case 8: v[i] = i == 0 ? 1.f : i == 1 ? a[1] * b[1] : i == 2 ? a[2] : b[3]; break;
			case 9: v[i] = a[i] < b[i] ? a[i] : b[i]; break;
			case 10: v[i] = a[i] >= b[i] ? a[i] : b[i]; break;
			case 11: v[i] = a[i] < b[i] ? 1.f : 0.f; break;
			case 12: v[i] = a[i] >= b[i] ? 1.f : 0.f; break;
		}
		if (vector == 13) address = a[0];
		for (int i = 0; i < 4; i++) switch (scalar) {
			case 1: s[i] = c[i]; break;
			case 2: s[i] = over(c[0], exact); break;
			case 3: { const float x = over(c[0], exact), y = fabsf(x); s[i] = copysignf(!(y > 5.42101e-20f) ? 5.42101e-20f : !(y < 1.884467e19f) ? 1.884467e19f : y, x < 0.f ? -1.f : 1.f); if (x != x) s[i] = NAN; break; }
			case 4: s[i] = over_root(c[0], exact); break;
		}
		if (scalar >= 5) function(scalar, c, s);
		if (vector && vector != 13) write(r[to], v, vector_mask);
		if (scalar) write(r[vector ? 1 : to], s, scalar_mask);
		if (bits((*w)[3], 2, 1) ? scalar : vector) write(out[bits((*w)[3], 3, 4)], bits((*w)[3], 2, 1) ? s : v, out_mask);
		if (to == 12 && ((vector && vector != 13 && vector_mask) || (scalar && scalar_mask && !(vector && vector_mask)))) memcpy(out[0], r[12], 16);
	}
}

int main(int argc, char **argv)
{
	static const unsigned char parts[16] = {4, 0, 0, 4, 4, 1, 1, 0, 0, 4, 4, 4, 4};               /* of each output that is stored */
	const unsigned programs = argc > 1 ? (unsigned)atoi(argv[1]) : 1000;
	unsigned wrong = 0, none = 0, made = 0; unsigned long long cycles = 0, instructions = 0;
	state = argc > 2 ? strtoull(argv[2], NULL, 0) : 88172645463325252ull;
	/* as the vector unit does it: no numbers below 2^-126, one kind of NaN */
	unsigned mode; __asm__ volatile("vmrs %0, fpscr" : "=r"(mode)); mode |= 3u << 24; __asm__ volatile("vmsr fpscr, %0" :: "r"(mode));
	for (unsigned p = 0; p < programs && wrong < 10; p++) {
		uint32_t code[136][4];
		const unsigned count = 1 + any(any(4) ? 30 : 90);
		const int addresses = !any(3), functions = !any(6);
		for (unsigned j = 0; j < count; j++) instruction(code[j], j + 1 == count, addresses, functions);
		for (int exact = 0; exact <= 4; exact += exact ? 3 : 1) {
			struct vertex_code_numbers n;
			vertex_run *const run = vertex_code((const uint32_t (*)[4])code, count, exact, &n);
			if (!run) { none++; printf("program %u (%u instructions), exact %d: no code, line %u\n", p, count, exact, vertex_code_failed()); continue; }
			made++; cycles += n.cycles; instructions += count;
			for (int turn = 0; turn < 4; turn++) {
				for (int i = 0; i < 192 * 4; i++) constants[i / 4][i % 4] = number(turn);
				for (int i = 0; i < ROWS * GROUPS * 4; i++) before[i / 16][i / 4 % 4][i % 4] = number(turn > 1) * (turn == 3 ? 60.f : 1.f);
				memcpy(rows, before, sizeof rows);
				run(rows, GROUPS, constants);
				for (int v = 0; v < GROUPS * 4; v++) if (exact != 1 || v % 4 == 0) {
					float in[16][4], out[16][4];
					for (int i = 0; i < 64; i++) in[i / 4][i % 4] = before[128 + i][v / 4][v % 4];
					interpret((const uint32_t (*)[4])code, count, (const float (*)[4])in, out, exact);
					for (int o = 0; o < 16; o++) for (int i = 0; i < parts[o] && (n.outputs >> o & 1); i++) {
						const float x = rows[64 + 4 * o + i][v / 4][v % 4], y = out[o][i];
						if (!memcmp(&x, &y, 4) || (x != x && y != y)) continue;
						printf("program %u (%u instructions), exact %d, turn %d, vertex %d: output %d part %d is %g, not %g\n", p, count, exact, turn, v, o, i, x, y);
						wrong++; goto next;
					}
				}
			}
next:			vertex_code_forget();
		}
	}
	printf("%u programs, %u pieces of code, %.1f cycles an instruction for four vertices; %u without code, %u wrong\n", programs, made, (double)cycles / (double)instructions, none, wrong);
	return wrong != 0;
}
