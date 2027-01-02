/* The code stays in memory.

   Programs and libraries lie on a card, and a page of them is read from there when it is used for the first time, or again
   after its memory was needed for something else. That takes 10 ms and more, in the middle of a picture: a mission's first
   explosion stood still for 60 ms, because it is the first to need what the graphics driver has for volume textures. So once
   the driver is loaded a thread of its own reads all code there is and keeps it (some 30 MB). Then it has time for the vertex
   programs that the GPU works out a part of: they are divided before the graphics ask for them. */
#define _GNU_SOURCE
#include <link.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <unistd.h>
#include "vertex-splits.h"

enum { PARTS = 256, PAGE = 4096 };
static struct { uintptr_t from, to; int keep; } parts[PARTS];
static int found;

static int note(struct dl_phdr_info *library, size_t size, void *user)
{
	int i;
	(void)size, (void)user;
	for (i = 0; i < library->dlpi_phnum && found < PARTS; i++)
	{
		ElfW(Phdr) const *const p = library->dlpi_phdr + i;
		uintptr_t const at = library->dlpi_addr + p->p_vaddr;
		if (p->p_type != PT_LOAD || !p->p_filesz)
			continue;
		parts[found].from = at & ~(uintptr_t)(PAGE - 1);
		parts[found].to = (at + p->p_filesz + PAGE - 1) & ~(uintptr_t)(PAGE - 1);
		parts[found++].keep = !(p->p_flags & PF_W);   /* (what can be written is only read ahead: kept, each page would become a copy) */
	}
	return 0;
}

static void *read_code(void *unused)
{
	uint64_t const began = h2_counter();
	unsigned kept = 0, refused = 0;
	int i;
	(void)unused;
	prctl(PR_SET_NAME, "H2 code", 0, 0, 0);
	setpriority(PRIO_PROCESS, 0, 10);   /* (this thread) */
	dl_iterate_phdr(note, NULL);
	for (i = 0; i < found; i++)
	{
		size_t const size = parts[i].to - parts[i].from;
		if (parts[i].keep && !mlock((void *)parts[i].from, size))
			kept += size;
		else
		{
			refused += parts[i].keep ? size : 0;
			madvise((void *)parts[i].from, size, MADV_WILLNEED);
		}
	}
	fprintf(stderr, "H2CODE %u KB in memory after %.2f s, %u KB only read ahead\n", kept / 1024,
		(h2_counter() - began) / 24e6, refused / 1024);
	vertex_splits_begin();
	return NULL;
}

void h2_keep_code(void)
{
	pthread_attr_t how;
	pthread_t thread;
	if (!h2_number("H2_KEEP_CODE", 1))   /* (to compare) */
		return;
	pthread_attr_init(&how);
	pthread_attr_setdetachstate(&how, PTHREAD_CREATE_DETACHED);
	pthread_attr_setstacksize(&how, 1 << 20);
	pthread_create(&thread, &how, read_code, NULL);
	pthread_attr_destroy(&how);
}
