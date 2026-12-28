/* THE SYSTEM A LINK RUNS ON, hosted (test_yonder_scripts_host.c; yonder.c
 * § WINDOWS A SCRIPT OPENS). links.c's pipes are real pipes, its threads
 * real threads and its bells a flag under a mutex; a window a script opens
 * is a forked copy of this process (test_yonder_windows.inc), so both ends
 * of a link are yonder.c and libdom as they run. A pipe's ends are known by
 * number (s_link_fd), and only those reach the real read, write and close:
 * every other handle keeps the fake it always had. */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>

#define LINK_FDS 4096
static bool s_link_fd[LINK_FDS];
static bool link_fd(int32_t h) { return h >= 0 && h < LINK_FDS && __atomic_load_n(&s_link_fd[h], __ATOMIC_ACQUIRE); }
static void link_fd_mark(int32_t h, bool on) {
    if (h >= 0 && h < LINK_FDS) __atomic_store_n(&s_link_fd[h], on, __ATOMIC_RELEASE);
}

int64_t os64_pipe(int32_t h[2]) {
    int fds[2];
    if (pipe(fds) != 0) return -1;
    h[0] = fds[0]; h[1] = fds[1];
    link_fd_mark(h[0], true); link_fd_mark(h[1], true);
    return 0;
}
int64_t os64_read_for(int32_t handle, void *buf, size_t len, uint64_t timeout_ms) {
    if (!link_fd(handle)) return -1;
    struct pollfd p = {.fd = handle, .events = POLLIN};
    int wait = timeout_ms == OS64_WAIT_FOREVER ? -1 : (int)(timeout_ms > 100000 ? 100000 : timeout_ms);
    int r;
    do r = poll(&p, 1, wait); while (r < 0 && errno == EINTR);
    if (r == 0) return OS64_ERR_TIMEOUT;
    ssize_t n;
    do n = read(handle, buf, len); while (n < 0 && errno == EINTR);
    return n < 0 ? -1 : n;
}
static int64_t link_read(int32_t handle, void *buf, size_t len) {
    ssize_t n;
    do n = read(handle, buf, len); while (n < 0 && errno == EINTR);
    return n < 0 ? -1 : n;
}
static int64_t link_write(int32_t handle, const void *buf, size_t len) {
    ssize_t n;
    do n = write(handle, buf, len); while (n < 0 && errno == EINTR);
    return n < 0 ? -1 : n;
}
static bool s_sleep_real;   /* os64_sleep sleeps, where a link's writer is the one waited for */
static void link_nap(void) {
    struct timespec ms = {0, 1000000L};
    nanosleep(&ms, NULL);
}
static int64_t link_close(int32_t handle) {
    link_fd_mark(handle, false);
    return close(handle) == 0 ? 0 : -1;
}

/* Whether this is one of the threads made here, and how far its own reads
 * have moved os64_micros past the window's: a worker's budget and task
 * times run on, and what the window measures is left alone. */
static __thread bool s_link_thread;
static __thread uint64_t s_link_thread_us;
/* Which of them this is, by the order they were made, from 1; 0 on the
 * window's thread. */
static __thread uint64_t s_link_thread_order;

/* Bells. `s_link_slow_wake_ms`, set before any thread is made, has a
 * thread that waited for a ring and took it wait that long before it goes
 * on, as on a machine too busy to run it. */
static unsigned s_link_slow_wake_ms;
#define LINK_BELLS 256
typedef struct { bool used, rung, closed; pthread_mutex_t mutex; pthread_cond_t cond; } LinkBell;
static LinkBell s_link_bells[LINK_BELLS];
static pthread_mutex_t s_link_bells_lock = PTHREAD_MUTEX_INITIALIZER;
int64_t os64_bell_make(os64_bell_t *bell) {
    bell->handle = -1;
    pthread_mutex_lock(&s_link_bells_lock);
    for (int i = 0; i < LINK_BELLS; i++)
        if (!s_link_bells[i].used) {
            LinkBell *b = &s_link_bells[i];
            b->used = true; b->rung = b->closed = false;
            pthread_mutex_init(&b->mutex, NULL); pthread_cond_init(&b->cond, NULL);
            bell->handle = i;
            break;
        }
    pthread_mutex_unlock(&s_link_bells_lock);
    return bell->handle >= 0 ? 0 : -1;
}
int64_t os64_bell_ring(os64_bell_t *bell) {
    if (bell->handle < 0) return -1;
    LinkBell *b = &s_link_bells[bell->handle];
    pthread_mutex_lock(&b->mutex); b->rung = true; pthread_cond_signal(&b->cond); pthread_mutex_unlock(&b->mutex);
    return 0;
}
int64_t os64_bell_wait(os64_bell_t *bell, uint64_t timeout_ms) {
    if (bell->handle < 0) return -1;
    LinkBell *b = &s_link_bells[bell->handle];
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    uint64_t ms = timeout_ms == OS64_WAIT_FOREVER ? 3600000u : timeout_ms;
    until.tv_sec += (time_t)(ms / 1000);
    until.tv_nsec += (long)(ms % 1000) * 1000000L;
    if (until.tv_nsec >= 1000000000L) { until.tv_sec++; until.tv_nsec -= 1000000000L; }
    pthread_mutex_lock(&b->mutex);
    int64_t answer = 1;
    while (!b->rung && !b->closed)
        if (pthread_cond_timedwait(&b->cond, &b->mutex, &until) == ETIMEDOUT) { answer = OS64_ERR_TIMEOUT; break; }
    if (b->closed) answer = 0;
    else if (b->rung) { b->rung = false; answer = 1; }
    pthread_mutex_unlock(&b->mutex);
    for (unsigned i = 0; s_link_thread && answer == 1 && i < s_link_slow_wake_ms; i++) link_nap();
    return answer;
}
void os64_bell_close(os64_bell_t *bell) {
    if (bell->handle < 0) return;
    LinkBell *b = &s_link_bells[bell->handle];
    pthread_mutex_lock(&b->mutex); b->closed = true; pthread_cond_broadcast(&b->cond); pthread_mutex_unlock(&b->mutex);
    pthread_mutex_destroy(&b->mutex); pthread_cond_destroy(&b->cond);
    pthread_mutex_lock(&s_link_bells_lock); b->used = false; pthread_mutex_unlock(&s_link_bells_lock);
    bell->handle = -1;
}

/* Threads: a join leaves the handle open, and a close gives it back. */
#define LINK_THREADS 64
#define LINK_THREAD_BASE 100000
typedef struct { bool used; pthread_t thread; int64_t (*fn)(void *); void *arg; uint64_t order; } LinkThread;
static LinkThread s_link_threads[LINK_THREADS];
static pthread_mutex_t s_link_threads_lock = PTHREAD_MUTEX_INITIALIZER;
static void *link_thread_main(void *arg) { LinkThread *t = arg; s_link_thread = true; s_link_thread_order = t->order; t->fn(t->arg); return NULL; }
/* A thread made with `stack` bytes of stack, 0 for the default. */
static int64_t link_thread_start(int64_t (*fn)(void *), void *arg, uint64_t stack) {
    static uint64_t made;
    pthread_mutex_lock(&s_link_threads_lock);
    int found = -1;
    for (int i = 0; i < LINK_THREADS && found < 0; i++)
        if (!s_link_threads[i].used) found = i;
    if (found >= 0) {
        LinkThread *t = &s_link_threads[found];
        t->used = true; t->fn = fn; t->arg = arg; t->order = ++made;
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        if (stack != 0) pthread_attr_setstacksize(&attr, (size_t)stack);
        if (pthread_create(&t->thread, &attr, link_thread_main, t) != 0) { t->used = false; found = -1; }
        pthread_attr_destroy(&attr);
    }
    pthread_mutex_unlock(&s_link_threads_lock);
    return found < 0 ? -1 : LINK_THREAD_BASE + found;
}
int64_t os64_thread_named(int64_t (*fn)(void *), void *arg, const char *name) {
    (void)name;
    return link_thread_start(fn, arg, 0);
}
/* A dedicated worker's thread (worker.c), with the stack it asks for. */
int64_t os64_thread_sized(int64_t (*fn)(void *), void *arg, const char *name, uint64_t stack) {
    (void)name;
    return link_thread_start(fn, arg, stack);
}
/* The threads made and not yet closed. */
static unsigned link_threads_open(void) {
    unsigned n = 0;
    pthread_mutex_lock(&s_link_threads_lock);
    for (int i = 0; i < LINK_THREADS; i++) n += s_link_threads[i].used;
    pthread_mutex_unlock(&s_link_threads_lock);
    return n;
}
int64_t os64_thread_join(int32_t handle, int64_t *retval) {
    if (retval) *retval = 0;
    int i = handle - LINK_THREAD_BASE;
    if (i < 0 || i >= LINK_THREADS || !s_link_threads[i].used) return -1;
    pthread_join(s_link_threads[i].thread, NULL);
    return 0;
}
static bool link_thread_close(int32_t handle) {
    int i = handle - LINK_THREAD_BASE;
    if (i < 0 || i >= LINK_THREADS) return false;
    pthread_mutex_lock(&s_link_threads_lock); s_link_threads[i].used = false; pthread_mutex_unlock(&s_link_threads_lock);
    return true;
}

/* THE WINDOWS STARTED, as forked copies: os64_spawn_redirected forks for
 * yonder's `--opened` and runs opened_main (test_yonder_windows.inc) in the
 * child, which never returns; os64_reap is waitpid's, and a child that
 * failed a check fails the run. /proc/<pid>/ctl takes `kill`. */
#ifndef YONDER_HOST_FAKES_ONLY
static void opened_main(int32_t in, int32_t out, int32_t copy) __attribute__((noreturn));
#endif
static unsigned s_spawned, s_reaped, s_reaped_failed;
static int64_t s_spawn_refuse;   /* the next spawn fails */
int64_t os64_spawn_redirected(const char *path, char *const argv[], int32_t in, int32_t out, int32_t err,
                              uint64_t flags) {
    (void)flags;
    if (s_spawn_refuse) { s_spawn_refuse = 0; return -1; }
    if (!os64_streq(path, "/bin/yonder") || argv[1] == NULL || !os64_streq(argv[1], "--opened")) return -1;
#ifdef YONDER_HOST_FAKES_ONLY
    /* A build that takes these fakes without the windows' cases has no
     * opened role to run: a spawn is refused, as one the system refuses. */
    (void)in; (void)out; (void)err; (void)s_spawned;
    return -1;
#else
    fflush(NULL);
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) opened_main(in, out, err);
    s_spawned++;
    return pid;
#endif
}
int64_t os64_reap(int32_t *exit_code) {
    int status = 0;
    pid_t pid = waitpid(-1, &status, WNOHANG);
    if (pid <= 0) return 0;
    s_reaped++;
    int code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + (WIFSIGNALED(status) ? WTERMSIG(status) : 0);
    if (exit_code) *exit_code = code;
    if (code != 0 && code != 128 + SIGKILL) {
        s_reaped_failed++;
        fprintf(stderr, "FAIL: an opened window exited %d\n", code);
        failures++;
    }
    return pid;
}
#define PROC_CTL_HANDLE 900
static pid_t s_proc_ctl;
static int64_t proc_ctl_open(const char *path) {
    long pid = 0;
    if (sscanf(path, "/proc/%ld/ctl", &pid) != 1 || pid <= 0) return -1;
    s_proc_ctl = (pid_t)pid;
    return PROC_CTL_HANDLE;
}
static int64_t proc_ctl_write(const void *b, size_t n) {
    if (n == 4 && memcmp(b, "kill", 4) == 0 && s_proc_ctl > 0) kill(s_proc_ctl, SIGKILL);
    return (int64_t)n;
}
