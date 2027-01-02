/* The game's copies of its maps, without the copying.

   The console copied a map from the disc to its hard disk before it played it, and while a mission was played the next one's, into
   files of fixed sizes: cache000.map and cache001.map on its drive Z for what the maps share, and on its drive N cache002.map for the
   main menu, cache003.map for a multiplayer map, cache004.map or cache005.map for a mission. Here the "disc" is a folder on the same
   card ($HALO2_PORT_DRIVE_D), and both drives ($HALO2_PORT_DRIVE_Z and _N) can be in memory, where whole copies have no room. So with
   H2_MAP_PAGES set a page of 4096 bytes that is the same as in the player's own map file is only noted, and read from that file;
   what differs is stored as usual, and the rest of the copy stays empty: it takes a few KB. The game sees a file like any other.
   Before the game copies a map it asks h2_map_same (files.c), which notes all of it at once; each page it writes itself is compared.
   What was noted ends with the program, so such a file is of no use to the next start: it begins empty then. */
#include <pthread.h>
#include "card.inc"
#include "../trace.h"

enum { MAP_PAGE = 4096, MAP_RUN = 16, MAP_PAGES = 545259520 / MAP_PAGE, MAP_COPIES = 6, MAP_FILES = 15 };

/* the copies, their sizes, and the player's maps that the game copies there */
#define MISSIONS {"00a_introduction", "01a_tutorial", "01b_spacestation", "03a_oldmombasa", "03b_newmombasa", "04a_gasgiant", "04b_floodlab", \
	"05a_deltaapproach", "05b_deltatowers", "06a_sentinelwalls", "06b_floodzone", "07a_highcharity", "07b_forerunnership", \
	"08a_deltacliffs", "08b_deltacontrol"}
static struct { char const *name, *drive; off_t size; char const *maps[MAP_FILES]; } const map_places[MAP_COPIES] = {
	{"cache002.map", "HALO2_PORT_DRIVE_N", 83886080, {"mainmenu"}},
	{"cache003.map", "HALO2_PORT_DRIVE_N", 83886080, {"ascension", "beavercreek", "burial_mounds", "coagulation", "colossus", "cyclotron", "foundation", "headlong",
		"lockout", "midship", "waterworks", "zanzibar"}},
	{"cache004.map", "HALO2_PORT_DRIVE_N", 293601280, MISSIONS},
	{"cache005.map", "HALO2_PORT_DRIVE_N", 293601280, MISSIONS},
	{"cache000.map", "HALO2_PORT_DRIVE_Z", 188743680, {"shared"}},
	{"cache001.map", "HALO2_PORT_DRIVE_Z", 545259520, {"single_player_shared"}}
};
#undef MISSIONS

static struct map_copy
{
	pthread_mutex_t lock;
	int looked;                        /* this copy was opened, and the player's maps for it were looked for */
	int maps;                          /* how many of them are open */
	int map[1 + MAP_FILES];            /* these files, from 1 on, and their sizes (0: not there) */
	off_t size[1 + MAP_FILES];
	struct card_file card[1 + MAP_FILES]; /* where they lie on the card (card.inc), once that was asked */
	unsigned char asked[1 + MAP_FILES];
	unsigned last;                     /* the one that had the page before: it is looked at first */
	dev_t device;                      /* the copy itself */
	ino_t inode;
	unsigned char from[MAP_PAGES];     /* for each page the file that has it; 0: it is in the copy */
	unsigned char bytes[MAP_PAGE * MAP_RUN];
	unsigned found, found_bytes;
} map_copies[MAP_COPIES];

/* As pread, from the player's map K. */
static ssize_t map_read(struct map_copy *m, unsigned k, void *to, size_t size, off_t at)
{
	if (!m->asked[k])
	{
		m->asked[k] = 1;
		m->card[k] = card_open(m->map[k]);
	}
	if (m->card[k].count)
	{
		ssize_t const n = card_pread(&m->card[k], to, size, at);
		if (n == (ssize_t)size)
			return n;
		if (at + (off_t)size <= m->size[k])
			m->card[k].count = 0;      /* (an error: from now on as usual) */
	}
	return pread(m->map[k], to, size, at);
}

/* A copy from an earlier start: without its first page the game takes it for empty. */
static int map_copy_forget(char const *path)
{
	static char const nothing[MAP_PAGE];
	int const fd = open(path, O_WRONLY | O_CLOEXEC | O_NOFOLLOW);
	int const done = fd >= 0 && pwrite(fd, nothing, MAP_PAGE, 0) == MAP_PAGE;
	if (fd >= 0)
		close(fd);
	return done;
}

/* Which copy the opened file is, from 1 on; 0: none. */
static int map_copy_open(char const *path, int flags)
{
	char const *const disc = getenv("HALO2_PORT_DRIVE_D");
	char name[1024];
	struct stat is;
	struct map_copy *m;
	int copy, i, n, known;

	if (!getenv("H2_MAP_PAGES") || !disc)
		return 0;
	for (copy = 1; copy <= MAP_COPIES; copy++)
	{
		char const *const drive = getenv(map_places[copy - 1].drive);
		n = snprintf(name, sizeof(name), "%s/%s", drive ? drive : "", map_places[copy - 1].name);
		if (drive && n > 0 && n < (int)sizeof(name) && !strcmp(name, path))
			break;
	}
	/* (a link leads to a file that is kept elsewhere: that one is left as it is) */
	if (copy > MAP_COPIES || lstat(path, &is) || !S_ISREG(is.st_mode) || is.st_nlink != 1)
		return 0;
	m = &map_copies[copy - 1];
	pthread_mutex_lock(&m->lock);
	/* (empty: the game has just made it, as at the first start, and gives it its size next) */
	if (!m->looked++ && (is.st_size == map_places[copy - 1].size ? !is.st_blocks || map_copy_forget(path) : !is.st_size))
		for (i = 1; i <= MAP_FILES && map_places[copy - 1].maps[i - 1]; i++)
		{
			struct stat map;
			int at;
			n = snprintf(name, sizeof(name), "%s/maps/%s.map", disc, map_places[copy - 1].maps[i - 1]);
			if (n <= 0 || n >= (int)sizeof(name) || (at = open(name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW)) < 0)
				continue;
			if (fstat(at, &map) || !S_ISREG(map.st_mode) || map.st_size < 1 || map.st_size > map_places[copy - 1].size ||
				(map.st_dev == is.st_dev && map.st_ino == is.st_ino))
			{
				close(at);
				continue;
			}
			m->map[i] = at;
			m->size[i] = map.st_size;
			if (!m->maps++)
			{
				m->last = (unsigned)i;
				m->device = is.st_dev;
				m->inode = is.st_ino;
			}
		}
	known = m->maps && m->device == is.st_dev && m->inode == is.st_ino;
	if (known && (flags & O_TRUNC))
		memset(m->from, 0, sizeof(m->from));
	pthread_mutex_unlock(&m->lock);
	return known ? copy : 0;
}

/* Puts page P into the copy itself, before a part of it changes. If that fails it is read from the map as before. */
static int map_copy_own(struct map_copy *m, int fd, unsigned p)
{
	off_t const at = (off_t)p * MAP_PAGE;
	if (!m->from[p])
		return 0;
	if (map_read(m, m->from[p], m->bytes, MAP_PAGE, at) != MAP_PAGE || pwrite(fd, m->bytes, MAP_PAGE, at) != MAP_PAGE)
	{
		errno = EIO;
		return -1;
	}
	m->from[p] = 0;
	return 0;
}

static int map_copy_resize(int copy, int fd, off_t size)
{
	struct map_copy *const m = &map_copies[copy - 1];
	int const within = size >= 0 && size < map_places[copy - 1].size;
	unsigned const p = within ? (unsigned)(size / MAP_PAGE) : 0;
	int failed = 0;
	pthread_mutex_lock(&m->lock);
	if (within && size % MAP_PAGE)
		failed = map_copy_own(m, fd, p);
	if (!failed)
		failed = ftruncate(fd, size);
	if (!failed && within)
		memset(m->from + p, 0, sizeof(m->from) - p);
	pthread_mutex_unlock(&m->lock);
	return failed;
}

/* A part of a page from file K: that page is the copy's own. */
static int map_copy_part(struct map_copy *m, int fd, unsigned k, off_t at, off_t end)
{
	ssize_t const size = (ssize_t)(end - at);
	return !size || (!map_copy_own(m, fd, (unsigned)(at / MAP_PAGE)) && map_read(m, k, m->bytes, (size_t)size, at) == size &&
		pwrite(fd, m->bytes, size, at) == size);
}

/* The game is about to copy SOURCE, from AT to its end at SIZE, to the same places here. Where that is one of the player's maps it
   is noted at once, and there is nothing to copy. */
static int map_copy_whole(int copy, int fd, int source, off_t at, off_t size)
{
	struct map_copy *const m = &map_copies[copy - 1];
	off_t const first = (at + MAP_PAGE - 1) / MAP_PAGE, end = size / MAP_PAGE;
	struct stat is, map, own;
	unsigned k;
	int done = 0;
	if (at < 0 || first > end || size > map_places[copy - 1].size || fstat(source, &is) || is.st_size != size)
		return 0;
	pthread_mutex_lock(&m->lock);
	for (k = fstat(fd, &own) || own.st_size < size ? MAP_FILES + 1 : 1; k <= MAP_FILES; k++)
		if (m->size[k] == size && !fstat(m->map[k], &map) && map.st_dev == is.st_dev && map.st_ino == is.st_ino)
			break;
	if (k <= MAP_FILES)
	{
		/* (where it lies on the card is looked up anew for each mission) */
		free(m->card[k].runs);
		m->card[k] = (struct card_file){0};
		m->asked[k] = 0;
	}
	/* (should one of these two fail, the game copies all from AT on) */
	if (k <= MAP_FILES && map_copy_part(m, fd, k, at, first * MAP_PAGE) && map_copy_part(m, fd, k, end * MAP_PAGE, size))
	{
		memset(m->from + first, (int)k, (size_t)(end - first));
		m->last = k;
		done = 1;
		fprintf(stderr, "H2SLOT%d map %u as it is, %u KiB\n", 1 + copy, k, (unsigned)(size / 1024));
	}
	pthread_mutex_unlock(&m->lock);
	return done;
}

/* As read and write, one run of pages at a time: the callers ask again for what is left. */
static ssize_t map_copy_read(int copy, int fd, void *to, size_t size)
{
	struct map_copy *const m = &map_copies[copy - 1];
	off_t const whole = map_places[copy - 1].size;
	ssize_t done = -1;
	off_t at;
	pthread_mutex_lock(&m->lock);
	at = lseek(fd, 0, SEEK_CUR);
	if (at >= whole || (at >= 0 && !size))
		done = read(fd, to, size);
	else if (at >= 0)
	{
		unsigned const p = (unsigned)(at / MAP_PAGE), from = m->from[p];
		unsigned end = p + 1;
		while (end < whole / MAP_PAGE && (size_t)((off_t)end * MAP_PAGE - at) < size && m->from[end] == from)
			end++;
		if (size > (size_t)((off_t)end * MAP_PAGE - at))
			size = (size_t)((off_t)end * MAP_PAGE - at);
		h2_mark(MARK_CARD, (unsigned)(size / 1024));
		done = from ? map_read(m, from, to, size, at) : read(fd, to, size);
		h2_mark(MARK_CARD_READ, (unsigned)(size / 1024));
		if (from && done > 0 && lseek(fd, at + done, SEEK_SET) < 0)
			done = -1;
	}
	pthread_mutex_unlock(&m->lock);
	return done;
}

/* The map that has these whole pages at this place, 0 for none. */
static unsigned map_copy_find(struct map_copy *m, void const *bytes, size_t size, off_t at)
{
	unsigned i;
	for (i = 0; i < MAP_FILES; i++)
	{
		unsigned const k = 1 + (m->last - 1 + i) % MAP_FILES;
		if (at + (off_t)size > m->size[k])
			continue;
		/* (a map that is not this one's differs at once) */
		if (i && (map_read(m, k, m->bytes, 32, at) != 32 || memcmp(bytes, m->bytes, 32)))
			continue;
		if (map_read(m, k, m->bytes, size, at) == (ssize_t)size && !memcmp(bytes, m->bytes, size))
			return k;
	}
	return 0;
}

static ssize_t map_copy_write(int copy, int fd, void const *bytes, size_t size)
{
	struct map_copy *const m = &map_copies[copy - 1];
	off_t const whole = map_places[copy - 1].size;
	ssize_t done = -1;
	off_t at;
	pthread_mutex_lock(&m->lock);
	at = lseek(fd, 0, SEEK_CUR);
	if (at >= whole || (at >= 0 && !size))
		done = write(fd, bytes, size);
	else if (at >= 0)
	{
		unsigned const p = (unsigned)(at / MAP_PAGE);
		if (at % MAP_PAGE || size < MAP_PAGE)
		{
			size_t const rest = MAP_PAGE - (size_t)(at % MAP_PAGE);
			if (!map_copy_own(m, fd, p))
				done = write(fd, bytes, size < rest ? size : rest);
		}
		else
		{
			unsigned pages = size / MAP_PAGE < MAP_RUN ? (unsigned)(size / MAP_PAGE) : MAP_RUN, k = 0, i;
			struct stat is;
			if (pages > whole / MAP_PAGE - p)
				pages = (unsigned)(whole / MAP_PAGE) - p;
			size = (size_t)pages * MAP_PAGE;
			if (!fstat(fd, &is) && is.st_size >= at + (off_t)size)
				k = map_copy_find(m, bytes, size, at);
			if (k)
			{
				if (lseek(fd, at + (off_t)size, SEEK_SET) >= 0)
				{
					memset(m->from + p, (int)k, pages);
					m->last = k;
					m->found_bytes += size;
					if (!(m->found++ & 255))
						fprintf(stderr, "H2SLOT%d map %u exact references %u KiB\n", 1 + copy, k, m->found_bytes / 1024);
					done = (ssize_t)size;
				}
			}
			else
			{
				for (i = 0; i < pages && !map_copy_own(m, fd, p + i); i++)
					;
				if (i == pages)
					done = write(fd, bytes, size);
			}
		}
	}
	pthread_mutex_unlock(&m->lock);
	return done;
}

/* Where the game puts what it writes at a checkpoint (patches/game/12-checkpoint-memory.patch). */
void *h2_checkpoint_memory(long size)
{
	static void *room;
	static long has;
	if (!room && (room = malloc((size_t)size)))
		has = size;
	return size <= has ? room : NULL;
}
