/* SPDX-License-Identifier: GPL-3.0-or-later */
/* materials-list <the disc's maps folder> <file ...>: writes the materials that the player has noted as lines for programs.list or src/gl/styles.inc
 * (src/gl/h2-material-line.h says what is in them, and what is not). A file is the one that H2_PROGRAMS_OWN names on a handheld, or a log with
 * lines of H2STYLE. It reads all of the maps, takes half a minute, and reads every line back to compare it.
 *
 *     cc -O2 -o materials-list tools/materials-list.c && ./materials-list disc/maps programs.bin > programs.list */
#include <fcntl.h>
#include <stdio.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../src/gl/h2-material-line.h"

typedef uint32_t material[MATERIAL_WORDS];
enum { MOST = 4096, PIECES = 8192, PLACES = 64 };
static material materials[MOST];
static unsigned count;
static struct piece { uint32_t w[4]; int final; unsigned places, next; struct place { unsigned map, at; } place[PLACES]; } pieces[PIECES];
static unsigned piece_count, buckets[1 << 16];
static struct place whole[MOST];
static unsigned char seen[1 << 21];                     /* a bit for each hash that a piece begins with */
static const unsigned char *maps[MATERIAL_MAPS];
static size_t sizes[MATERIAL_MAPS];

static uint32_t word(const unsigned char *b) { uint32_t w; memcpy(&w, b, 4); return w; }
static unsigned hash(uint32_t w) { return w * 2654435761u >> 8; }
static int read_map(void *to, unsigned size, unsigned map, unsigned at)
{
	if (!maps[map] || at > sizes[map] || size > sizes[map] - at) return 0;
	memcpy(to, maps[map] + at, size);
	return 1;
}
static void add(const uint32_t *w)
{
	for (unsigned i = 0; i < count; i++) if (!memcmp(materials[i], w, sizeof *materials)) return;
	if (count == MOST) exit(fprintf(stderr, "too many materials\n"));
	memcpy(materials[count++], w, sizeof *materials);
}
static void *file(const char *name, size_t *size)
{
	struct stat s;
	const int f = open(name, O_RDONLY);
	void *const m = f < 0 || fstat(f, &s) || !s.st_size ? MAP_FAILED : mmap(NULL, (size_t)s.st_size, PROT_READ, MAP_PRIVATE, f, 0);
	if (f >= 0) close(f);
	*size = m == MAP_FAILED ? 0 : (size_t)s.st_size;
	return m == MAP_FAILED ? NULL : m;
}
static void read_notes(const char *name)
{
	size_t size;
	const unsigned char *const b = file(name, &size);
	material w;
	if (!b) exit(fprintf(stderr, "%s cannot be read\n", name));
	if (size >= 16 && !memcmp(b, "H2PROG2", 8)) {   /* records of 24 bytes (format and size at 16) and what belongs to them; a note has format 0 */
		for (size_t at = 16; at + 24 <= size;) {
			const unsigned bytes = word(b + at + 20);
			if (!word(b + at + 16) && bytes >= 16 + sizeof w) memcpy(w, b + at + 40, sizeof w), add(w);
			at += 24 + ((bytes + (size_t)7) & ~(size_t)7);
		}
		return;
	}
	for (const unsigned char *p = b; (p = memmem(p, (size_t)(b + size - p), " key=", 5)) && (size_t)(b + size - p) >= 5 + 2 * sizeof w;) {
		char byte[3] = "";
		p += 5;
		for (unsigned i = 0; i < sizeof w; i++, p += 2) memcpy(byte, p, 2), ((unsigned char *)w)[i] = (unsigned char)strtoul(byte, NULL, 16);
		add(w);
	}
}
static int of_a_pass(const uint32_t *w) { return w[0] && (w[MATERIAL_COUNT] & 0xff00) == 0x1100; }
static struct piece *piece_of(uint32_t a, uint32_t b, uint32_t c, uint32_t d, int final, int make)
{
	const uint32_t w[4] = {a, b, c, d};
	const unsigned h = hash(a);
	for (unsigned i = buckets[h & 65535]; i; i = pieces[i - 1].next) if (pieces[i - 1].final == final && !memcmp(pieces[i - 1].w, w, sizeof w)) return pieces + i - 1;
	if (!make || piece_count == PIECES) return NULL;
	struct piece *const p = pieces + piece_count++;
	memcpy(p->w, w, sizeof w);
	p->final = final;
	p->next = buckets[h & 65535];
	buckets[h & 65535] = piece_count;
	seen[h >> 3] |= (unsigned char)(1 << (h & 7));
	return p;
}
static struct piece *stage(const uint32_t *w, unsigned i, int make) { return piece_of(w[MATERIAL_RGB_IN + i], w[MATERIAL_RGB_OUT + i], w[MATERIAL_ALPHA_IN + i], w[MATERIAL_ALPHA_OUT + i], 0, make); }
static struct piece *final(const uint32_t *w, int make) { return piece_of(w[MATERIAL_FINAL], 0, w[MATERIAL_FINAL + 1], 0, 1, make); }

static void search(unsigned map)
{
	const unsigned char *const b = maps[map];
	for (size_t at = 0; at + 240 <= sizes[map]; at += 2) {  /* (a tag's parts lie at even addresses) */
		const uint32_t w = word(b + at), stages = word(b + at + 212);
		const unsigned h = hash(w);
		if (seen[h >> 3] >> (h & 7) & 1) for (unsigned i = buckets[h & 65535]; i; i = pieces[i - 1].next) {
			struct piece *const p = pieces + i - 1;
			if (p->w[0] != w || p->w[2] != word(b + at + 8) || (!p->final && (p->w[1] != word(b + at + 4) || p->w[3] != word(b + at + 12)))) continue;
			if (p->places < PLACES) p->place[p->places++] = (struct place){map, (unsigned)at};
		}
		if ((stages & 0xffffff00) == 0x11100 && (stages & 255) <= 8) for (unsigned i = 0; i < count; i++) {
			if (whole[i].at || materials[i][MATERIAL_COUNT] != stages || materials[i][MATERIAL_FINAL] != word(b + at + 32)) continue;
			uint32_t definition[60];
			material m;
			memcpy(definition, b + at, sizeof definition);
			memcpy(m, materials[i], sizeof m);
			material_definition(m, definition);
			if (!memcmp(m, materials[i], sizeof m)) whole[i] = (struct place){map, (unsigned)at};
		}
	}
}
/* One of the places that a piece was found at: the next one after the piece before, as the game has them one after the other. */
static struct place near(const struct piece *p, struct place last)
{
	struct place best = p->place[0];
	unsigned distance = ~0u;
	for (unsigned i = 0; i < p->places; i++) {
		const unsigned d = p->place[i].map != last.map ? ~0u : p->place[i].at > last.at ? p->place[i].at - last.at : last.at - p->place[i].at + 4096;
		if (d < distance) distance = d, best = p->place[i];
	}
	return best;
}
/* Returns what its combiner words became: 0 words as they are, 1 a whole definition's place, 2 those of its pieces, 3 words of a pass that no map has. */
static int write_line(const material w, struct place program, char *line)
{
	const unsigned stages = w[MATERIAL_COUNT] & 255;
	char places[400] = "", *p = places;
	int kind = of_a_pass(w) ? program.at ? 1 : 2 : 0;
	if (kind == 1) sprintf(places, " D%c:%x", 'a' + (int)program.map, program.at);
	for (unsigned i = 0; kind == 2 && i < 9; i++) {
		static const uint32_t nothing[2] = {0xc, 0x2000};
		const struct piece *const piece = i < 8 ? stage(w, i, 0) : final(w, 0);
		if (i >= stages && i < 8) continue;
		if (i < 8 && piece && !(piece->w[0] | piece->w[1] | piece->w[2] | piece->w[3])) { p += sprintf(p, " S-"); continue; }
		if (i == 8 && !memcmp(w + MATERIAL_FINAL, nothing, sizeof nothing)) { sprintf(p, " %x:%x %x:%x", MATERIAL_FINAL, nothing[0], MATERIAL_FINAL + 1, nothing[1]); continue; }     /* (the game's C++ has it) */
		if (!piece || !piece->places) { kind = 3; break; }
		program = near(piece, program);
		p += sprintf(p, " %c%c:%x", i < 8 ? 'S' : 'F', 'a' + (int)program.map, program.at);
	}
	line += sprintf(line, "%016llx", (unsigned long long)material_digest(w, 0));
	for (unsigned i = 0; i < MATERIAL_WORDS; i++) if (w[i] && (kind == 0 || kind == 3 || i <= MATERIAL_COUNT || i >= MATERIAL_FINAL + 2)) line += sprintf(line, " %x:%x", i, w[i]);
	strcpy(line, kind == 1 || kind == 2 ? places : "");
	return kind;
}
int main(int arguments, char **argument)
{
	unsigned kinds[4] = {0};
	if (arguments < 3) return fprintf(stderr, "usage: materials-list <the disc's maps folder> <file ...>\n"), 1;
	for (int i = 2; i < arguments; i++) read_notes(argument[i]);
	for (unsigned i = 0; i < count; i++) if (of_a_pass(materials[i])) {
		for (unsigned k = 0; k < 8 && k < (materials[i][MATERIAL_COUNT] & 255); k++) stage(materials[i], k, 1);
		final(materials[i], 1);
	}
	for (unsigned i = 0; i < piece_count; i++) if (!(pieces[i].w[0] | pieces[i].w[1] | pieces[i].w[2] | pieces[i].w[3])) pieces[i].places = PLACES;      /* (nothing to look for) */
	for (unsigned i = 0; i < MATERIAL_MAPS; i++) {
		char name[1024];
		snprintf(name, sizeof name, "%s/%s.map", argument[1], material_maps[i]);
		if (!(maps[i] = file(name, sizes + i))) return fprintf(stderr, "%s is missing\n", name), 1;
		search(i);
	}
	for (unsigned i = 0; i < count; i++) {
		char line[2048];
		material back;
		kinds[write_line(materials[i], whole[i], line)]++;
		if (!material_of_line(line, back, read_map) || memcmp(back, materials[i], sizeof back)) return fprintf(stderr, "not the same when read back: %s\n", line), 1;
		puts(line);
	}
	fprintf(stderr, "%u materials: %u of the disc's programs whole, %u from their pieces, %u of the game's C++; %u of passes that the maps do not have (their words are in the line)\n",
		count, kinds[1], kinds[2], kinds[0], kinds[3]);
	return 0;
}
