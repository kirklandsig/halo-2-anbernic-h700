/* Native threads keep the game's signal stack for the lifetime of the thread.
   There is no x86 instruction handling in this build. */
#define _GNU_SOURCE
#include <signal.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include "host_faults.h"
static pthread_key_t stack_key;
static pthread_once_t key_once=PTHREAD_ONCE_INIT;
static int keyed;
static size_t size_bytes;
static void drop_stack(void *p) {
    stack_t stack;
    if (sigaltstack(NULL,&stack))return;
    if(stack.ss_sp==p) {
        stack_t off={.ss_flags=SS_DISABLE};
        if(sigaltstack(&off,NULL))return;
    }
    free(p);
}
static void init_key(void) {
    size_bytes=SIGSTKSZ;
    if(size_bytes<65536)size_bytes=65536;
    keyed=pthread_key_create(&stack_key,drop_stack)==0;
}
int port_host_fault_stack(void) {
    const char *setting=getenv("HALO2_PORT_FAULT_STACK");
    if(setting && !strcmp(setting,"0"))return 0;
    stack_t current;
    if(sigaltstack(NULL,&current))return 0;
    if(!(current.ss_flags&SS_DISABLE))return 1;
    if(pthread_once(&key_once,init_key)||!keyed)return 0;
    void *p=pthread_getspecific(stack_key);
    if(!p){
        p=malloc(size_bytes);
        if(!p)return 0;
        if(pthread_setspecific(stack_key,p)){free(p);return 0;}
    }
    stack_t next={.ss_sp=p,.ss_size=size_bytes,.ss_flags=0};
    return sigaltstack(&next,NULL)==0;
}

void port_files_finish(void) __attribute__((weak));

void PORT_HOST_CALL port_host_interrupt(void)
{
	static const char line[] = "port runtime: an interrupt from the program (port_host_interrupt); the program "
		"ends as at Ctrl+C (the interrupt signal)\n";
	struct sigaction now;
	sigset_t interrupt;
	int waited, handled = 0;
	if (sigaction(SIGINT, NULL, &now) == 0)
	{
		if (!(now.sa_flags & SA_SIGINFO) && now.sa_handler == SIG_IGN)
		{
			now.sa_handler = SIG_DFL;
			sigaction(SIGINT, &now, NULL);
		}
		handled = (now.sa_flags & SA_SIGINFO) ? now.sa_sigaction != NULL : now.sa_handler != SIG_DFL;
	}
	/* the line is a courtesy: a failed write changes nothing */
	if (write(2, line, sizeof(line) - 1) < 0)
		;
	/* the signal's default action runs no exit-time function, so a saved
	   file being written is waited for here (files.c) */
	if (!handled && port_files_finish)
		port_files_finish();
	sigemptyset(&interrupt);
	sigaddset(&interrupt, SIGINT);
	pthread_sigmask(SIG_UNBLOCK, &interrupt, NULL);
	kill(getpid(), SIGINT);
	if (handled)
		return;
	for (waited = 0; waited < 200; waited++)
	{
		struct timespec step = {0, 10000000L};
		nanosleep(&step, NULL);
	}
	_exit(128 + SIGINT);
}
