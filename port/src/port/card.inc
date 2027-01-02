/* The player's maps, read from the card itself.

   On Knulli a program has the exFAT partition with the games in its hands (mount.exfat, through FUSE). Whatever the game reads there
   wakes that program up, and is copied three times and kept twice. Measured on the RG CubeXX, that is some 45 ms of work for a
   megabyte, in a game that leaves no core idle while the player turns round and the textures of the new view are read; and a third to
   two thirds of the card's speed is lost. The maps never change, and the game may read the partition as well. So where a map lies is
   looked up once, in the partition's own tables, and it is read there. Nothing is ever written.
   A file counts as found only where samples of it are the same both ways, one from the beginning of each part. Otherwise, without the
   rights, or with another kind of file system (where the kernel reads the card itself), the file is read as usual. H2_CARD=0: always.
   What is read goes straight into the game's memory. Through the kernel's cache it would be more than was asked for, copied, and in the
   way when memory is wanted: clearing that away took up to a fifth of a core just while the textures of a new view were read.
   H2_CARD=cache: that way, to compare. */
#include <ctype.h>
#include <stdint.h>
#include <sys/sysmacros.h>

_Static_assert(sizeof(off_t) == 8, "a card has more than 2 GB");

struct card_run { uint64_t at, size; };            /* a part of a file: where it begins on the partition */
struct card_file { int device, straight; unsigned count; struct card_run *runs; };       /* no parts: it is not known where it lies */
static struct card_volume                          /* the partitions looked at */
{
	dev_t number;                                  /* the device's; 0: this place is free */
	int device;                                    /* open to be read from now on, or -1: it is no exFAT or may not be read */
	int straight;                                  /* the same, past the kernel's cache, for whole sectors; or -1 */
	unsigned cluster;                              /* bytes */
	uint64_t fat, heap;                            /* where its table of clusters and its first cluster are */
	uint32_t clusters, root;
	uint64_t near;                                 /* a piece of that table, and where it is from */
	unsigned char table[4096];
} card_volumes[4];
static pthread_mutex_t card_lock = PTHREAD_MUTEX_INITIALIZER;

static uint32_t card_word(unsigned char const *at) { return at[0] | at[1] << 8 | at[2] << 16 | (uint32_t)at[3] << 24; }
static uint64_t card_long(unsigned char const *at) { return card_word(at) | (uint64_t)card_word(at + 4) << 32; }

static int card_read(int device, void *to, size_t size, uint64_t at)
{
	size_t done = 0;
	while (done < size)
	{
		ssize_t const n = pread(device, (char *)to + done, size - done, (off_t)(at + done));
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			return 0;
		done += (size_t)n;
	}
	return 1;
}

/* A folder's name in the list of mounts has spaces and the like as \040. Its length without that. */
static size_t card_plain(char *name)
{
	char *to = name;
	for (char const *at = name; *at; to++)
		if (at[0] == '\\' && at[1] >= '0' && at[1] <= '3' && at[2] >= '0' && at[2] <= '7' && at[3] >= '0' && at[3] <= '7')
			*to = (char)((at[1] - '0') << 6 | (at[2] - '0') << 3 | (at[3] - '0')), at += 4;
		else
			*to = *at++;
	*to = 0;
	return (size_t)(to - name);
}

/* The partition NUMBER, on which PATH (without links) is, NULL if it cannot be read. INSIDE gets the path on the partition itself: some
   systems mount only a folder of it, or a folder at a second place. */
static struct card_volume *card_find(char const *path, dev_t number, char *inside, size_t size)
{
	struct card_volume *v = card_volumes, *const end = card_volumes + sizeof(card_volumes) / sizeof(*card_volumes);
	char line[2048], type[32] = "", source[64];
	size_t longest = 0;
	unsigned char boot[512];
	struct stat is;
	FILE *const mounts = fopen("/proc/self/mountinfo", "re");

	if (!mounts)
		return NULL;
	while (fgets(line, sizeof(line), mounts))
	{
		char root[256], folder[1024], more_of_it[256], *more;
		unsigned major, minor;
		size_t n;
		for (char const *of = line; !strchr(of, '\n') && fgets(more_of_it, sizeof(more_of_it), mounts); of = more_of_it)
			;                                      /* (the rest of a long line is options) */
		if (sscanf(line, "%*s %*s %u:%u %255s %1023s", &major, &minor, root, folder) != 4 || !(more = strstr(line, " - ")))
		{
			type[0] = 0;
			break;
		}
		n = card_plain(folder);
		if (n == 1)
			n = 0;                                 /* ("/") */
		if (strncmp(path, folder, n) || path[n] != '/' || n < longest)
			continue;
		/* (of several at one place the last one is seen) */
		longest = n;
		if (makedev(major, minor) != number || sscanf(more, " - %31s %63s", type, source) != 2 ||
			snprintf(inside, size, "%s%s", card_plain(root) > 1 ? root : "", path + n) >= (int)size)
			type[0] = 0;
	}
	fclose(mounts);
	if (strcmp(type, "fuseblk") || strncmp(source, "/dev/", 5))
		return NULL;
	for (; v != end && v->number; v++)
		if (v->number == number)
			return v->device >= 0 ? v : NULL;
	if (v == end)
		return NULL;
	v->number = number;
	v->device = open(source, O_RDONLY | O_CLOEXEC);
	if (v->device < 0)
		return NULL;
	/* (one table of clusters, and that in use) */
	if (!fstat(v->device, &is) && S_ISBLK(is.st_mode) && is.st_rdev == number && card_read(v->device, boot, sizeof(boot), 0) &&
		!memcmp(boot + 3, "EXFAT   ", 8) && boot[108] >= 9 && boot[108] <= 12 && boot[109] <= 25 - boot[108] && boot[110] == 1 && !(boot[106] & 1))
	{
		unsigned const sector = 1u << boot[108];
		v->cluster = sector << boot[109];
		v->fat = (uint64_t)card_word(boot + 80) * sector;
		v->heap = (uint64_t)card_word(boot + 88) * sector;
		v->clusters = card_word(boot + 92);
		v->root = card_word(boot + 96);
		v->straight = open(source, O_RDONLY | O_CLOEXEC | O_DIRECT);
		if (v->straight >= 0 && (fstat(v->straight, &is) || !S_ISBLK(is.st_mode) || is.st_rdev != number))
		{
			close(v->straight);
			v->straight = -1;
		}
		return v;
	}
	close(v->device);
	v->device = -1;
	return NULL;
}

static int card_is_cluster(struct card_volume const *v, uint32_t c) { return c >= 2 && c - 2 < v->clusters; }
/* The cluster after C, by the partition's table. */
static uint32_t card_next(struct card_volume *v, uint32_t c)
{
	uint64_t const at = v->fat + 4ull * c, piece = at - at % sizeof(v->table);
	if (v->near != piece || !piece)
	{
		v->near = 0;
		if (!card_read(v->device, v->table, sizeof(v->table), piece))
			return 0;
		v->near = piece;
	}
	return card_word(v->table + at % sizeof(v->table));
}

/* The entry of NAME (LENGTH letters) in the folder that begins at cluster C (WHOLE: its clusters follow each other, SIZE bytes of them;
   otherwise the table has them). */
struct card_entry { uint32_t first; uint64_t size, valid; int whole, folder; };
static int card_look(struct card_volume *v, uint32_t c, int whole, uint64_t size, char const *name, size_t length, struct card_entry *found)
{
	unsigned char *const block = malloc(v->cluster);
	struct card_entry e = {0};
	unsigned left = 0, named = 0, rounds = 0;
	size_t letters = 0;
	int same = 0, done = 0;

	while (block && card_is_cluster(v, c) && !done && rounds++ < 4096)
	{
		if (!card_read(v->device, block, v->cluster, v->heap + (uint64_t)(c - 2) * v->cluster))
			break;
		for (unsigned at = 0; at < v->cluster && !done; at += 32)
		{
			unsigned char const *const d = block + at;
			if (!d[0])
			{
				done = -1;                         /* (the end) */
				break;
			}
			if (d[0] == 0x85)
			{
				e = (struct card_entry){.folder = d[4] >> 4 & 1};
				left = d[1];
				letters = named = 0;
				same = 0;
				continue;
			}
			if (!left)
				continue;
			left--;
			if (d[0] == 0xc0)
			{
				e.whole = d[1] >> 1 & 1;
				letters = d[3];
				e.valid = card_long(d + 8);
				e.first = card_word(d + 20);
				e.size = card_long(d + 24);
				same = letters == length;
			}
			else if (d[0] == 0xc1 && same)
			{
				for (unsigned i = 0; i < 15 && named < letters; i++, named++)
					same &= !d[3 + 2 * i] && (unsigned char)name[named] < 128 && tolower(d[2 + 2 * i]) == tolower((unsigned char)name[named]);
				if (same && named == letters)
				{
					*found = e;
					done = 1;
				}
			}
			else if (d[0] != 0xc1)
				left = 0;
		}
		if (whole)
		{
			if (size <= v->cluster)
				break;
			size -= v->cluster;
			c++;
		}
		else
			c = card_next(v, c);
	}
	free(block);
	return done > 0;
}

/* As pread, from the parts of a file. */
static ssize_t card_pread(struct card_file *f, void *to, size_t size, off_t at)
{
	uint64_t from = (uint64_t)at;
	size_t done = 0;
	unsigned i;
	for (i = 0; i < f->count && done < size; i++)
	{
		struct card_run const r = f->runs[i];
		size_t part;
		if (from >= r.size)
		{
			from -= r.size;
			continue;
		}
		part = size - done < r.size - from ? size - done : (size_t)(r.size - from);
		errno = 0;
		if (f->straight < 0 || ((r.at + from) | part | (uintptr_t)to | done) & 511 || !card_read(f->straight, (char *)to + done, part, r.at + from))
		{
			/* (after an error of the card both ways may differ: this file is then read one way only) */
			if (errno && errno != EINVAL)
				f->straight = -1;
			if (!card_read(f->device, (char *)to + done, part, r.at + from))
				return done ? (ssize_t)done : -1;
		}
		done += part;
		from = 0;
	}
	return (ssize_t)done;
}

/* The parts of a file of SIZE bytes on the partition NUMBER, which PATH names, or none. */
static int card_parts(char const *path, dev_t number, uint64_t size, struct card_file *f)
{
	struct card_volume *v;
	struct card_entry e = {0};
	char inside[1536], *rest = inside;
	unsigned room = 0;
	uint64_t left;
	uint32_t c;

	if (!(v = card_find(path, number, inside, sizeof(inside))))
		return 0;
	v->near = 0;                                   /* (files may have changed since) */
	e.first = v->root;
	e.folder = 1;
	while (*rest == '/')
	{
		size_t const length = strcspn(++rest, "/");
		if (!e.folder || !length || !card_look(v, e.first, e.whole, e.size, rest, length, &e))
			return 0;
		rest += length;
	}
	if (e.folder || e.size != size || e.valid != size || !size)
		return 0;
	f->device = v->device;
	f->straight = v->straight;
	for (c = e.first, left = size; left; c = card_next(v, c))
	{
		uint64_t const at = v->heap + (uint64_t)(c - 2) * v->cluster, part = e.whole || left < v->cluster ? left : v->cluster;
		struct card_run *const last = f->count ? f->runs + f->count - 1 : NULL;
		if (!card_is_cluster(v, c) || (e.whole && (size - 1) / v->cluster >= v->clusters - (c - 2)))
			return 0;
		if (last && last->at + last->size == at)
			last->size += part;
		else
		{
			if (f->count == room)
			{
				struct card_run *const more = realloc(f->runs, (room = room ? 2 * room : 16) * sizeof(*more));
				if (!more)
					return 0;
				f->runs = more;
			}
			f->runs[f->count++] = (struct card_run){at, part};
		}
		if (!(left -= part))
			break;
	}
	return e.whole || card_next(v, c) >= 0xfffffff8u; /* (the table has to end where the file does) */
}

/* Where the opened file FD lies. */
static struct card_file card_open(int fd)
{
	static unsigned char a[4096], b[4096];
	char const *const off = getenv("H2_CARD");
	struct card_file f = {0};
	char name[32], path[1024];
	struct stat is;
	ssize_t n;
	size_t size;
	off_t at = 0;
	unsigned i, step;
	int same;

	if ((off && !strcmp(off, "0")) || fstat(fd, &is) || !S_ISREG(is.st_mode))
		return f;
	snprintf(name, sizeof(name), "/proc/self/fd/%d", fd);
	if ((n = readlink(name, path, sizeof(path) - 1)) <= 0)
		return f;
	path[n] = 0;
	pthread_mutex_lock(&card_lock);
	same = card_parts(path, is.st_dev, (uint64_t)is.st_size, &f);
	if (off && !strcmp(off, "cache"))
		f.straight = -1;
	size = is.st_size < (off_t)sizeof(a) ? (size_t)is.st_size : sizeof(a);
	/* (of a file in more than 64 parts every second, or third, ..., and always the file's end) */
	step = (f.count + 63) / 64;
	for (i = 0; i <= f.count && same; i++)
	{
		off_t const from = i == f.count || at > is.st_size - (off_t)size ? is.st_size - (off_t)size : at;
		if (i == f.count || i % step == 0)
			same = pread(fd, a, size, from) == (ssize_t)size && card_pread(&f, b, size, from) == (ssize_t)size && !memcmp(a, b, size);
		if (i < f.count)
			at += (off_t)f.runs[i].size;
	}
	if (same)
		fprintf(stderr, "H2CARD %s is read from the card itself, %u parts\n", strrchr(path, '/') + 1, f.count);
	else
	{
		free(f.runs);
		f = (struct card_file){0};
	}
	pthread_mutex_unlock(&card_lock);
	return f;
}
