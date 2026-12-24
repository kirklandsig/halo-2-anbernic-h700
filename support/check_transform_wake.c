/* SPDX-License-Identifier: GPL-3.0-only */
/* Linux queue test. All work and results are synthetic. */
#define _POSIX_C_SOURCE 200809L
#include "transform_wake.h"

#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

enum { CAPACITY = 256, JOBS = 500017 };

static void require(int success)
{
    if (!success) {
        fputs("Transform queue test failed\n", stderr);
        exit(EXIT_FAILURE);
    }
}

static void wait_for(sem_t *event)
{
    struct timespec until;
    require(clock_gettime(CLOCK_REALTIME, &until) == 0);
    until.tv_sec += 30;
    while (sem_timedwait(event, &until))
        require(errno == EINTR);
}

struct task {
    unsigned id, vertices;
    uint32_t result;
    sem_t finished;
};

static struct task ring[CAPACITY];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static sem_t work;
static unsigned produced, consumed;
static int asleep = 1, stop;

/* The producer and worker hold the lock when changing the sleep flag. */
static void signal_work(void)
{
    if (asleep) {
        asleep = 0;
        require(sem_post(&work) == 0);
    }
}

static uint32_t mix(unsigned id, unsigned vertices)
{
    return (uint32_t)id * UINT32_C(2654435761) ^ (uint32_t)vertices;
}

static void *worker(void *unused)
{
    (void)unused;
    for (;;) {
        wait_for(&work);
        require(pthread_mutex_lock(&lock) == 0);
        while (consumed < produced) {
            struct task *next = &ring[consumed % CAPACITY];
            require(next->id == consumed);
            next->result = mix(next->id, next->vertices);
            ++consumed;
            require(sem_post(&next->finished) == 0);
        }
        asleep = 1;
        int done = stop;
        require(pthread_mutex_unlock(&lock) == 0);
        if (done)
            return NULL;
    }
}

static unsigned size_at(unsigned id)
{
    if (id == 0) return 512;
    if (id == 1) return 513;
    return id % 31 == 0 ? 513 + id % 1024 : 1 + id % 511;
}

static void retire(unsigned id)
{
    struct task *slot = &ring[id % CAPACITY];
    wait_for(&slot->finished);
    require(slot->id == id && slot->result == mix(id, size_at(id)));
}

int main(void)
{
    for (unsigned pending = 0; pending < CAPACITY; ++pending)
        for (unsigned n = 1; n <= 1536; ++n)
            require(h700_wake_transform(pending, n) == (pending + 1 >= 4 || n >= 513));

    require(sem_init(&work, 0, 0) == 0);
    for (unsigned i = 0; i < CAPACITY; ++i)
        require(sem_init(&ring[i].finished, 0, 0) == 0);
    pthread_t thread;
    require(pthread_create(&thread, NULL, worker, NULL) == 0);

    unsigned read = 0;
    for (unsigned i = 0; i < JOBS; ++i) {
        if (i - read == CAPACITY)
            retire(read++);
        require(pthread_mutex_lock(&lock) == 0);
        struct task *slot = &ring[i % CAPACITY];
        slot->id = i;
        slot->vertices = size_at(i);
        const unsigned pending = produced - consumed;
        ++produced;
        if (h700_wake_transform(pending, slot->vertices))
            signal_work();
        if (i == 0) require(asleep);
        if (i == 1) require(!asleep);
        require(pthread_mutex_unlock(&lock) == 0);

        /* The first pair must finish without a request from the reader. */
        if (i == 1 || i % 2003 == 1000) {
            if (i != 1) {
                require(pthread_mutex_lock(&lock) == 0);
                signal_work();
                require(pthread_mutex_unlock(&lock) == 0);
            }
            while (read <= i)
                retire(read++);
        }
    }

    require(pthread_mutex_lock(&lock) == 0);
    stop = 1;
    signal_work();
    require(pthread_mutex_unlock(&lock) == 0);
    while (read < JOBS)
        retire(read++);
    require(pthread_join(thread, NULL) == 0);
    require(produced == JOBS && consumed == JOBS);
    for (unsigned i = 0; i < CAPACITY; ++i)
        require(sem_destroy(&ring[i].finished) == 0);
    require(sem_destroy(&work) == 0);
    require(pthread_mutex_destroy(&lock) == 0);
    printf("Passed %u wake decisions and %u ordered tasks\n", CAPACITY * 1536u, read);
    return 0;
}
