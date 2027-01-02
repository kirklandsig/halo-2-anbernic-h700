/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The vertex programs that the GPU works out a part of: those where that saves most, as measured. The programs are the game's. They lie on
 * the player's disc in maps/shared.map, as Direct3D's compiled functions: the number 0x2078 | count << 16, then COUNT instructions of 16
 * bytes. Here they are known by the digest of these (XXH64), and by the place where the American disc has them. Another edition is searched. */
#include "vertex-splits.h"
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#define XXH_INLINE_ALL
#include "xxhash.h"

static const struct { uint64_t digest; int roots; unsigned at; } known[SPLITS] = {      /* .roots: the GPU may work out its inverse square roots */
	{0x892483e946b8d609ull, 1, 0xaafe858},
	{0xdf9c315471c5736aull, 1, 0xab33204},
	{0x0658d9655f01dab5ull, 1, 0xab33488},
	{0xa6a745721b8a1a75ull, 1, 0xaafc784},
	{0x62d05ac41f64db5cull, 0, 0xab2f914},
	{0x3a4296d80cfd7b33ull, 0, 0xab2b8b4},
	{0xee1d183cab21098full, 0, 0xaafd808},
	{0xe7c76940993aae33ull, 0, 0xab0d024},
	{0xbb9c783a0dc10f16ull, 1, 0xaafeae8},
	{0xbf0d9bb99a3ef7c6ull, 0, 0xab134dc},
	{0x1c941b61dbccf71bull, 0, 0xaafc610},
	{0x35ae5cd5bb77f85aull, 0, 0xab2e5d8},
	{0x648c3ec4b68e1b41ull, 0, 0xab2d4cc},
	{0xc9f9324a55b06af0ull, 0, 0xab2d348},
	{0x92f5ecf2883f05f3ull, 0, 0xab2a4a4},
	{0x18c241ccc445df31ull, 0, 0xab29124},
	{0x26ba2ebeb858254dull, 0, 0xaaffcf0},
	{0x851d74f147ae4a31ull, 0, 0xab0cf18},
	{0xc67e7461f8bc460dull, 0, 0xab0ce54},
	{0x2c6a7eac8514b557ull, 0, 0xab292d8},
	{0xa9b380193cf00dc3ull, 0, 0xaaffbd4},
	{0x8c232c0d921f7e30ull, 0, 0xab0e50c},
};
struct vertex_split vertex_splits[SPLITS];
uint64_t vertex_split_digest(unsigned number) { return known[number].digest; }

enum { MOST = 136, WORDS = 1 + 4 * MOST };              /* of a program: instructions, and its words with the number before them */

/* the program that begins with this number, divided if it is one of ours that is still missing */
static int is_program(const uint32_t *w, size_t words)
{
	const unsigned count = w[0] >> 16 & 255;
	if ((w[0] & 0xff00ffff) != 0x2078 || count < 4 || count > MOST || words < 1 + 4 * count) return 0;
	for (unsigned i = 1; i <= count; i++) if ((w[4 * i] & 1) != (i == count)) return 0;       /* (only the last instruction says that it is the last) */
	const uint64_t digest = XXH64(w + 1, 16 * count, 0);
	for (unsigned i = 0; i < SPLITS; i++) if (known[i].digest == digest && !vertex_splits[i].run)
		return vertex_split((const uint32_t (*)[4])(const void *)(w + 1), count, known[i].roots, vertex_splits + i);
	return 0;
}
int h2_open_map(const char *name)
{
	const char *const disc = getenv("HALO2_PORT_DRIVE_D");
	char path[512];
	snprintf(path, sizeof path, "%s/maps/%s.map", disc ? disc : "disc", name);
	return open(path, O_RDONLY | O_CLOEXEC);
}
static void read_programs(void)
{
	enum { ROOM = 4 << 20, SEARCHED = 4 };              /* (they lie close together near the end) */
	const uint64_t began = h2_counter();
	const int f = h2_open_map("shared");
	struct stat s = {0};
	uint32_t w[WORDS];
	unsigned found = 0;
	for (unsigned i = 0; f >= 0 && i < SPLITS; i++) {
		const ssize_t n = pread(f, w, sizeof w, known[i].at - 4);
		found += n > 4 && is_program(w, (size_t)n / 4);
	}
	uint32_t *const room = f >= 0 && found < SPLITS && !fstat(f, &s) ? malloc(ROOM + sizeof w) : NULL;
	for (off_t at = s.st_size & ~(off_t)3, k = 0; room && at > 0 && k < SEARCHED && found < SPLITS; k++) {
		at = at > ROOM ? at - ROOM : 0;
		const ssize_t n = pread(f, room, ROOM + sizeof w, at);
		for (size_t i = 0; n > 0 && i < (size_t)n / 4 && i < ROOM / 4; i++) if ((room[i] & 0xff00ffff) == 0x2078) found += (unsigned)is_program(room + i, (size_t)n / 4 - i);
	}
	free(room);
	if (f >= 0) close(f);
	fprintf(stderr, "H2SPLITS %u of %u vertex programs divided in %.0f ms\n", found, (unsigned)SPLITS, (double)(h2_counter() - began) / 24e3);
}
void vertex_splits_begin(void)
{
	static pthread_once_t once = PTHREAD_ONCE_INIT;
	pthread_once(&once, read_programs);
}
