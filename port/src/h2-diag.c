/* What a crash leaves in the log: the place and the registers. The timeline of trace.h is kept here too. */
#define _GNU_SOURCE
#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <time.h>
#include <string.h>
#include <sys/prctl.h>
#include <stdio.h>
#include <ucontext.h>
#include <unistd.h>
#include <stdint.h>
#include "odd.h"
static void report(char *label, unsigned v){
    const char hex[]="0123456789abcdef";
    char s[12] = {label[0],label[1],' '};
    for (int i=0;i<8;i++)s[3+i]=hex[(v>>((7-i)*4))&15];
    s[11]='\n';
    if(write(STDERR_FILENO,s,sizeof s)<0)return;
}
static void location(int signo, siginfo_t *info,void *context) {
    static __thread void *first;
    if(first)context=first;   /* the access could not be done either: that is the fault to report */
    else {
        /* (this kernel reports an odd address as one that is not there, newer ones as a bus error) */
        int const odd=signo==SIGBUS?info->si_code==BUS_ADRALN:signo==SIGSEGV&&info->si_code==SEGV_MAPERR;
        first=context;
        if(odd&&h2_odd_access(context,info->si_addr)){first=0;return;}
    }
    char who[20]="TH ";
    prctl(PR_GET_NAME,who+3,0,0,0);
    unsigned len=strlen(who);who[len]='\n';
    if(write(STDERR_FILENO,who,len+1)<0)return;
    const mcontext_t *r=&((ucontext_t*)context)->uc_mcontext;
    report("PC",r->arm_pc);
    report("LR",r->arm_lr);
    report("AL",((uintptr_t)info->si_addr)&15);
    report("SC",info->si_code);
    report("R0",r->arm_r0);
    report("R1",r->arm_r1);
    report("R2",r->arm_r2);
    report("R3",r->arm_r3);
    report("R7",r->arm_r7);
    report("SP",r->arm_sp);
    report("R4",r->arm_r4);
    report("R5",r->arm_r5);
    report("R6",r->arm_r6);
    report("R8",r->arm_r8);
    report("R9",r->arm_r9);
    report("RA",r->arm_r10);
    report("IP",r->arm_ip);
    _exit(128+signo);
}
struct h2_mark *h2_marks;
atomic_uint h2_marked;

static struct h2_mark *trace_room;

/* H2_TRACE_AFTER: the seconds from the start that are left out, for a level behind long menus. */
static int trace_begins(void)
{
	static double after = -1;
	struct timespec t;
	if (!trace_room)
		return 0;
	clock_gettime(CLOCK_MONOTONIC, &t);
	if (after < 0)
		after = t.tv_sec + atof(getenv("H2_TRACE_AFTER"));
	if (t.tv_sec < after)
		return 0;
	h2_marks = trace_room;
	return 1;
}

static void trace_open(void)
{
	char const *path = getenv("H2_TRACE");
	void *at;
	int fd;
	if (!path || !*path)
		return;
	fd = open(path, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd < 0 || ftruncate(fd, sizeof(struct h2_mark) * H2_MARKS))
		return;
	at = mmap(NULL, sizeof(struct h2_mark) * H2_MARKS, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	close(fd);
	if (at != MAP_FAILED)
		trace_room = at;
	if (!getenv("H2_TRACE_AFTER"))
		h2_marks = trace_room;
}

void h2_mark_threads(void)
{
	static struct { int id, stat, faults; unsigned read; clockid_t clock; } threads[40];
	static unsigned count, frame;
	static int delays = -1, faults;
	unsigned i;
	if (!h2_marks && !trace_begins())
		return;
	if (delays < 0)
		delays = getenv("H2_TRACE_DELAY") != NULL, faults = getenv("H2_TRACE_FAULTS") != NULL;
	if (!(frame++ & 255))
	{
		/* (new threads get the next numbers; the numbers of old ones stay) */
		DIR *d = opendir("/proc/self/task");
		struct dirent *e;
		while (d && (e = readdir(d)))
		{
			int const id = atoi(e->d_name);
			char path[64], name[32] = "";
			FILE *f;
			for (i = 0; i < count && threads[i].id != id; i++)
				;
			if (id <= 0 || i < count || count == 40)
				continue;
			snprintf(path, sizeof(path), "/proc/self/task/%d/comm", id);
			if ((f = fopen(path, "r")))
			{
				if (!fgets(name, sizeof(name), f))
					name[0] = 0;
				fclose(f);
			}
			name[strcspn(name, "\n")] = 0;
			threads[count].id = id;
			snprintf(path, sizeof(path), "/proc/self/task/%d/schedstat", id);
			threads[count].stat = delays ? open(path, O_RDONLY | O_CLOEXEC) : -1;
			snprintf(path, sizeof(path), "/proc/self/task/%d/stat", id);
			threads[count].faults = faults ? open(path, O_RDONLY | O_CLOEXEC) : -1;
			threads[count].clock = (clockid_t)(((unsigned)~id << 3) | 6);   /* that thread's own processor clock */
			fprintf(stderr, "H2TRACE thread %u id %d name %s\n", count, id, name);
			count++;
		}
		if (d)
			closedir(d);
	}
	for (i = 0; i < count; i++)
	{
		struct timespec t;
		if (!clock_gettime(threads[i].clock, &t))
			h2_mark(MARK_CPU + i, (unsigned)((t.tv_sec * 1000000000ull + t.tv_nsec) >> 14));
		if (delays)
		{
			char text[80], *at;
			ssize_t const n = pread(threads[i].stat, text, sizeof(text) - 1, 0);
			if (n > 0 && (text[n] = 0, at = strchr(text, ' ')))
				h2_mark(MARK_DELAY + i, (unsigned)(strtoull(at, NULL, 10) >> 14));
		}
		if (faults)
		{
			char text[400], *at;
			ssize_t const n = pread(threads[i].faults, text, sizeof(text) - 1, 0);
			unsigned read = 0;
			if (n > 0 && (text[n] = 0, at = strrchr(text, ')')) && sscanf(at + 1, " %*c %*d %*d %*d %*d %*d %*u %*u %*u %u", &read) == 1)
			{
				if (read != threads[i].read)
					h2_mark(MARK_READ + i, read - threads[i].read);
				threads[i].read = read;
			}
		}
	}
}

extern int __real_main(int argc,char **argv);
int __wrap_main(int argc,char **argv) {
    struct sigaction a={.sa_sigaction=location,.sa_flags=SA_SIGINFO|SA_ONSTACK|SA_NODEFER};
    sigemptyset(&a.sa_mask);
    sigaction(SIGBUS,&a,0);
    sigaction(SIGSEGV,&a,0);
    sigaction(SIGILL,&a,0);
    trace_open();
    setenv("HALO2_PORT_VISIBILITY_WAIT","0",0);   /* a visibility test that is still out gives its light's last count (graphics_visibility.c) */
    return __real_main(argc,argv);
}

/* where.h: which check failed, and on which thread */
#undef abort
void h2_abort_at(char const *file, int line)
{
	char name[32] = "";
	FILE *f = fopen("/proc/thread-self/comm", "r");
	if (f)
	{
		if (!fgets(name, sizeof(name), f))
			name[0] = 0;
		fclose(f);
	}
	fprintf(stderr, "H2ABORT %s:%d thread %s\n", file, line, name);
	fflush(NULL);
	abort();
}
