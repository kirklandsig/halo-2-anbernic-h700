/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The vertex programs of which the GPU works out a part (vertex-code.h). */
#ifndef H2_VERTEX_SPLITS_H
#define H2_VERTEX_SPLITS_H
#include "vertex-code.h"

enum { SPLITS = 22 };
/* .run is NULL where a program is not on the player's disc. */
extern struct vertex_split vertex_splits[SPLITS];
uint64_t vertex_split_digest(unsigned number);
/* Before the first use, on any thread: reads the programs from the disc's shared.map and divides them. */
void vertex_splits_begin(void);
/* one of the disc's maps, or -1 */
int h2_open_map(const char *name);
#endif
