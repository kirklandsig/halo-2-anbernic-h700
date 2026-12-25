/* SPDX-License-Identifier: GPL-3.0-only */
/* A reader may bypass the completion wait only after acquiring earlier queue progress. */
#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#ifdef NDEBUG
#error This comparison requires assertions.
#endif

enum { capacity = 512, count = 1500000 };
static pthread_mutex_t gate = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t work = PTHREAD_COND_INITIALIZER;
static pthread_cond_t progress = PTHREAD_COND_INITIALIZER;
static uint32_t written, done;
static uint32_t stamps[capacity];
/* A single producer reads the last completion it observed under the
 * queue mutex. Zero means no dependency. Only a completed command in
 * this queue generation, within half the sequence space, can bypass
 * the lock. Reset the known value when starting another queue. */
static int safe_to_skip(uint32_t needed, uint32_t known)
{
    return !needed || (needed<=known && known-needed<0x80000000u);
}
static void *consume(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&gate);
    while (done < count) {
        while (done==written) pthread_cond_wait(&work,&gate);
        unsigned n=written-done;
        if(n>31)n=31;
        unsigned start=done;
        pthread_mutex_unlock(&gate);
        for(unsigned i=1;i<=n;i++) stamps[(start+i)%capacity]=start+i;
        pthread_mutex_lock(&gate);
        done+=n;
        pthread_cond_signal(&progress);
    }
    pthread_mutex_unlock(&gate);
    return NULL;
}
int main(void)
{
    assert(!safe_to_skip(1,UINT32_MAX));
    assert(!safe_to_skip(UINT32_MAX,1));
    assert(!safe_to_skip(0x40000000,0xc0000000));
    assert(safe_to_skip(UINT32_MAX-1,UINT32_MAX-1));
    pthread_t thread;
    assert(!pthread_create(&thread,0,consume,0));
    uint32_t x=42,known=0,skips=0,waits=0;
    for(uint32_t i=0;i<count;++i) {
        x=x*1664525u+1013904223u;
        const uint32_t delta=x%capacity;
        const uint32_t needed=i>delta?i-delta:0;
        if(needed && safe_to_skip(needed,known)) ++skips;
        else if(needed) {
            pthread_mutex_lock(&gate);
            while(done<needed)pthread_cond_wait(&progress,&gate);
            pthread_mutex_unlock(&gate);
            ++waits;
        }
        if(needed)assert(stamps[needed%capacity]==needed);
        pthread_mutex_lock(&gate);
        while(i-done>=capacity)pthread_cond_wait(&progress,&gate);
        known=done;
        ++written;
        pthread_cond_signal(&work);
        pthread_mutex_unlock(&gate);
    }
    assert(!pthread_join(thread,0));
    assert(written == done && done == count);
    assert(!safe_to_skip(16, 15) && safe_to_skip(16, 16));
    assert(safe_to_skip(0, 0) && safe_to_skip(14, 15));
    printf("Ordered %u reports, %u earlier completions, %u locked checks\n",done,skips,waits);
    return 0;
}
