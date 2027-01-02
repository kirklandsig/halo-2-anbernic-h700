/* SPDX-License-Identifier: GPL-3.0-or-later */
/* A material (struct port_shader_key, 70 words) as a line of text, without what is the game's. All numbers are hexadecimal:
 *
 *     DIGEST WORD:VALUE ... PLACE ...
 *
 * Some of the game's pixel programs are written in its C++: the line has their words as halo2-decompiled's source has them. Most belong to
 * shader passes on the disc. Those are not in the line: it says where the player's own disc has them, a map's letter and an offset in it.
 *
 *     Da:37e5348    all of it, a D3DPIXELSHADERDEF
 *     Sa:3800f48    the next combiner stage: inputs and outputs of its colours, then of its alpha (S- is one that does nothing)
 *     Fa:38010a8    the final combiner
 *
 * The game puts its programs together from the same pieces. The digest shows whether the result is right: another edition of the disc may
 * have them elsewhere. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum { MATERIAL_WORDS = 70, MATERIAL_COUNT = 17, MATERIAL_RGB_IN = 18, MATERIAL_RGB_OUT = 26, MATERIAL_ALPHA_IN = 34, MATERIAL_ALPHA_OUT = 42, MATERIAL_FINAL = 50 };
static const char *const material_maps[] = {    /* a, b, ... */
	"mainmenu", "shared", "single_player_shared", "00a_introduction", "01a_tutorial", "01b_spacestation", "03a_oldmombasa", "03b_newmombasa", "04a_gasgiant",
	"04b_floodlab", "05a_deltaapproach", "05b_deltatowers", "06a_sentinelwalls", "06b_floodzone", "07a_highcharity", "07b_forerunnership", "08a_deltacliffs",
	"08b_deltacontrol", "ascension", "beavercreek", "burial_mounds", "coagulation", "colossus", "cyclotron", "foundation", "headlong"};
enum { MATERIAL_MAPS = sizeof material_maps / sizeof *material_maps };

static uint64_t material_digest(const void *material, uint64_t mark)
{
	const unsigned char *b = material;
	uint64_t h = 0xcbf29ce484222325u ^ mark;
	for (size_t i = 0; i < 4 * MATERIAL_WORDS; i++) h = (h ^ b[i]) * 0x100000001b3u;
	return h;
}
/* The stages and the final combiner out of a D3DPIXELSHADERDEF's words. */
static void material_definition(uint32_t *words, const uint32_t *definition)
{
	for (unsigned i = 0; i < 8 && i < (words[MATERIAL_COUNT] & 255); i++) {
		words[MATERIAL_ALPHA_IN + i] = definition[i];
		words[MATERIAL_ALPHA_OUT + i] = definition[26 + i];
		words[MATERIAL_RGB_IN + i] = definition[34 + i];
		words[MATERIAL_RGB_OUT + i] = definition[45 + i];
	}
	memcpy(words + MATERIAL_FINAL, definition + 8, 8);
}
/* LINE's material; READ gives SIZE bytes of a map. Whether all was found and the digest is right. */
static int material_of_line(const char *line, uint32_t *words, int (*read)(void *to, unsigned size, unsigned map, unsigned at))
{
	char *end;
	const uint64_t digest = strtoull(line, &end, 16);
	unsigned stage = 0;
	memset(words, 0, 4 * MATERIAL_WORDS);
	while (*end == ' ') {
		const char kind = *++end;
		uint32_t piece[60] = {0};
		unsigned map, at;
		if (kind != 'D' && kind != 'S' && kind != 'F') {
			const unsigned long word = strtoul(end, &end, 16);
			if (word >= MATERIAL_WORDS || *end++ != ':') return 0;
			words[word] = (uint32_t)strtoul(end, &end, 16);
			continue;
		}
		if (end[1] == '-') end += 2;
		else {
			map = (unsigned)(end[1] - 'a');
			if (map >= MATERIAL_MAPS || end[2] != ':') return 0;
			at = (unsigned)strtoul(end + 3, &end, 16);
			if (!read(piece, kind == 'D' ? 240 : 16, map, at)) return 0;
		}
		if (kind == 'D') material_definition(words, piece);
		else if (kind == 'F') words[MATERIAL_FINAL] = piece[0], words[MATERIAL_FINAL + 1] = piece[2];
		else if (stage == 8) return 0;
		else {
			words[MATERIAL_RGB_IN + stage] = piece[0];
			words[MATERIAL_RGB_OUT + stage] = piece[1];
			words[MATERIAL_ALPHA_IN + stage] = piece[2];
			words[MATERIAL_ALPHA_OUT + stage++] = piece[3];
		}
	}
	return material_digest(words, 0) == digest;
}
