// host_thread.c — see host_thread.h.
#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#include "host_thread.h"

// A handle is HOST_THREAD_BASE plus the slot, so a handle that names no
// thread is told from one that does.
#define HOST_THREADS 64
#define HOST_THREAD_BASE 100
static struct {
    pthread_t thread;
    bool used;
    int64_t (*fn)(void *);
    void *arg;
} s_threads[HOST_THREADS];
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_released = PTHREAD_COND_INITIALIZER;
static bool s_refuse, s_hold;
static uint64_t s_last_stack;
static char s_last_name[32];

void host_thread_refuse_next(void)
{
    pthread_mutex_lock(&s_lock);
    s_refuse = true;
    pthread_mutex_unlock(&s_lock);
}

void host_thread_hold(bool hold)
{
    pthread_mutex_lock(&s_lock);
    s_hold = hold;
    if (!hold)
        pthread_cond_broadcast(&s_released);
    pthread_mutex_unlock(&s_lock);
}

unsigned host_thread_alive(void)
{
    pthread_mutex_lock(&s_lock);
    unsigned n = 0;
    for (int i = 0; i < HOST_THREADS; i++)
        n += s_threads[i].used;
    pthread_mutex_unlock(&s_lock);
    return n;
}

uint64_t host_thread_last_stack(void)
{
    pthread_mutex_lock(&s_lock);
    uint64_t stack = s_last_stack;
    pthread_mutex_unlock(&s_lock);
    return stack;
}

const char *host_thread_last_name(void)
{
    return s_last_name;
}

static void *trampoline(void *arg)
{
    int i = (int)(intptr_t)arg;
    pthread_mutex_lock(&s_lock);
    while (s_hold)
        pthread_cond_wait(&s_released, &s_lock);
    int64_t (*fn)(void *) = s_threads[i].fn;
    void *fn_arg = s_threads[i].arg;
    pthread_mutex_unlock(&s_lock);
    fn(fn_arg);
    return NULL;
}

int64_t os64_thread_sized(int64_t (*fn)(void *), void *arg, const char *name, uint64_t stack)
{
    pthread_mutex_lock(&s_lock);
    if (s_refuse) {
        s_refuse = false;
        pthread_mutex_unlock(&s_lock);
        return -1;
    }
    int found = -1;
    for (int i = 0; i < HOST_THREADS && found < 0; i++)
        if (!s_threads[i].used)
            found = i;
    if (found >= 0) {
        s_threads[found].used = true;
        s_threads[found].fn = fn;
        s_threads[found].arg = arg;
        s_last_stack = stack;
        snprintf(s_last_name, sizeof(s_last_name), "%s", name != NULL ? name : "");
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        if (stack != 0)
            pthread_attr_setstacksize(&attr, (size_t)stack);
        if (pthread_create(&s_threads[found].thread, &attr, trampoline, (void *)(intptr_t)found) != 0) {
            s_threads[found].used = false;
            found = -1;
        }
        pthread_attr_destroy(&attr);
    }
    pthread_mutex_unlock(&s_lock);
    return found < 0 ? -1 : HOST_THREAD_BASE + found;
}

int64_t os64_thread_join(int32_t handle, int64_t *retval)
{
    if (retval != NULL)
        *retval = 0;
    int i = handle - HOST_THREAD_BASE;
    pthread_mutex_lock(&s_lock);
    bool ok = i >= 0 && i < HOST_THREADS && s_threads[i].used;
    pthread_t thread = ok ? s_threads[i].thread : (pthread_t)0;
    pthread_mutex_unlock(&s_lock);
    if (!ok)
        return -1;
    pthread_join(thread, NULL);
    return 0;
}

bool host_thread_close(int32_t handle)
{
    int i = handle - HOST_THREAD_BASE;
    pthread_mutex_lock(&s_lock);
    bool ok = i >= 0 && i < HOST_THREADS && s_threads[i].used;
    if (ok)
        s_threads[i].used = false;
    pthread_mutex_unlock(&s_lock);
    return ok;
}
