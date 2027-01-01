/* YONDER'S WINDOW LINKS ON THE HOST (userland/apps/yonder/links.c): the
 * table, its threads, the queues between them and the page, the drain and
 * the deadlines, over POSIX pipes and threads standing in for libos64's.
 *
 * Two kinds of window sit at the other end of a link. A REAL one is
 * another links table in this process, started on the ends the spawn was
 * given (links_start_read, links_make_opened) and driven by the test as its
 * page. A FAKE one is the ends alone, which the test writes and reads by
 * hand to break a rule, hang, or die mid-record; killing it closes them.
 *
 * Held throughout: SIGPIPE keeps its default, so a write that ever found
 * no reader would end the suite. Every read of a link's COPY (the read end
 * a side keeps of its own outgoing pipe, which only the drain reads) must
 * be a poll: a read of one with any other patience fails the suite. And
 * ASan's leak check (or TSan's race check, in the second build) runs over
 * every case.
 *
 *   tools/test_yonder_links_host.sh */

#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "../userland/apps/yonder/links.h"
#include "os64/bell.h"
#include "os64/fmt.h"
#include "os64/io.h"
#include "os64/mem.h"
#include "os64/proc.h"
#include "os64/str.h"
#include "os64/syscall_numbers.h"
#include "os64/thread.h"

static unsigned checks, failures;

static void check(bool ok, const char *what)
{
    __atomic_add_fetch(&checks, 1, __ATOMIC_RELAXED);
    if (!ok) {
        __atomic_add_fetch(&failures, 1, __ATOMIC_RELAXED);
        fprintf(stderr, "FAIL: %s\n", what);
    }
}

static int64_t now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

static void nap_ms(unsigned ms) { usleep(ms * 1000u); }

// ── libos64, beneath ─────────────────────────────────────────────────────

static __thread char t_thread_name[32];
static __thread int t_fail_countdown;   // > 0: the allocation that brings it to 0 fails
static __thread bool t_fail_all;        // every allocation on this thread fails
static int s_reader_fail;               // the next allocation on a reader thread fails
static int s_thread_fail;               // the next thread start fails
static int s_bell_fail;                 // the next bell fails
static int s_pipe_fail;                 // the next pipe fails

void *os64_malloc(size_t n)
{
    if (t_fail_all) return NULL;
    if (t_fail_countdown > 0 && --t_fail_countdown == 0) return NULL;
    if (strncmp(t_thread_name, "link-read", 9) == 0 &&
        __atomic_exchange_n(&s_reader_fail, 0, __ATOMIC_ACQ_REL))
        return NULL;
    return malloc(n);
}
void os64_free(void *p) { free(p); }
void *os64_memset(void *d, int c, size_t n) { return memset(d, c, n); }
void *os64_memcpy(void *d, const void *s, size_t n) { return n ? memcpy(d, s, n) : d; }
int os64_memcmp(const void *a, const void *b, size_t n) { return memcmp(a, b, n); }
size_t os64_strlen(const char *s) { return strlen(s); }
bool os64_streq(const char *a, const char *b) { return strcmp(a, b) == 0; }
int32_t os64_snprintf(char *out, size_t cap, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(out, cap, fmt, ap);
    va_end(ap);
    return n;
}
int64_t os64_micros(void) { return now_us(); }
void os64_yield(void) { sched_yield(); }

// The copy ends: a read of one must be a poll, and each read is counted by
// whose copy it is.
#define MAX_FD 4096
enum { COPY_NONE, COPY_OPENER, COPY_WINDOW, COPY_KINDS };
static int s_copy[MAX_FD];
static unsigned s_copy_violations;
static unsigned s_copy_reads[COPY_KINDS];

static void mark_copy(int fd, int kind)
{
    if (fd >= 0 && fd < MAX_FD) __atomic_store_n(&s_copy[fd], kind, __ATOMIC_RELEASE);
}
static int copy_kind(int fd) { return fd >= 0 && fd < MAX_FD ? __atomic_load_n(&s_copy[fd], __ATOMIC_ACQUIRE) : COPY_NONE; }
static bool is_copy(int fd) { return copy_kind(fd) != COPY_NONE; }
static unsigned copy_reads(int kind) { return __atomic_load_n(&s_copy_reads[kind], __ATOMIC_ACQUIRE); }

int64_t os64_pipe(int32_t h[2])
{
    if (__atomic_exchange_n(&s_pipe_fail, 0, __ATOMIC_ACQ_REL)) return -1;
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) != 0) return -1;
    h[0] = fds[0];
    h[1] = fds[1];
    return 0;
}

static void thread_handle_close(int32_t handle);
#define THREAD_HANDLE_BASE 100000  // thread handles, apart from every fd

int64_t os64_close(int32_t handle)
{
    if (handle >= THREAD_HANDLE_BASE) {
        thread_handle_close(handle);
        return 0;
    }
    mark_copy(handle, COPY_NONE);
    return close(handle) == 0 ? 0 : -1;
}

int64_t os64_read_for(int32_t handle, void *buf, size_t len, uint64_t timeout_ms)
{
    int kind = copy_kind(handle);
    if (kind != COPY_NONE) __atomic_add_fetch(&s_copy_reads[kind], 1, __ATOMIC_ACQ_REL);
    if (timeout_ms != 0 && kind != COPY_NONE) {
        __atomic_add_fetch(&s_copy_violations, 1, __ATOMIC_RELAXED);
        check(false, "a copy read with patience");
    }
    struct pollfd p = {.fd = handle, .events = POLLIN};
    int wait = timeout_ms == OS64_WAIT_FOREVER ? -1 : (int)(timeout_ms > 100000 ? 100000 : timeout_ms);
    int r;
    do r = poll(&p, 1, wait);
    while (r < 0 && errno == EINTR);
    if (r == 0) return OS64_ERR_TIMEOUT;
    ssize_t n = read(handle, buf, len);
    return n < 0 ? -1 : n;
}

int64_t os64_read(int32_t handle, void *buf, size_t len)
{
    if (is_copy(handle)) {
        __atomic_add_fetch(&s_copy_violations, 1, __ATOMIC_RELAXED);
        check(false, "a copy read that waits");
    }
    ssize_t n;
    do n = read(handle, buf, len);
    while (n < 0 && errno == EINTR);
    return n < 0 ? -1 : n;
}

int64_t os64_write(int32_t handle, const void *buf, size_t len)
{
    ssize_t n;
    do n = write(handle, buf, len);
    while (n < 0 && errno == EINTR);
    return n < 0 ? -1 : n;
}

// Bells: a flag under a mutex.
#define MAX_BELLS 256
typedef struct {
    bool used, rung, closed;
    pthread_mutex_t mutex;
    pthread_cond_t cond;
} HostBell;
static HostBell s_bells[MAX_BELLS];
static pthread_mutex_t s_bells_lock = PTHREAD_MUTEX_INITIALIZER;

int64_t os64_bell_make(os64_bell_t *bell)
{
    bell->handle = -1;
    if (__atomic_exchange_n(&s_bell_fail, 0, __ATOMIC_ACQ_REL)) return -1;
    pthread_mutex_lock(&s_bells_lock);
    for (int i = 0; i < MAX_BELLS; i++)
        if (!s_bells[i].used) {
            s_bells[i].used = true;
            s_bells[i].rung = s_bells[i].closed = false;
            pthread_mutex_init(&s_bells[i].mutex, NULL);
            // The wait's deadline is CLOCK_MONOTONIC's, so the condition
            // must be: under the default clock every deadline is long past,
            // and each wait answers at once (shim_bell_cases).
            pthread_condattr_t attr;
            pthread_condattr_init(&attr);
            pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
            pthread_cond_init(&s_bells[i].cond, &attr);
            pthread_condattr_destroy(&attr);
            bell->handle = i;
            break;
        }
    pthread_mutex_unlock(&s_bells_lock);
    return bell->handle >= 0 ? 0 : -1;
}

int64_t os64_bell_ring(os64_bell_t *bell)
{
    if (bell->handle < 0) return -1;
    HostBell *b = &s_bells[bell->handle];
    pthread_mutex_lock(&b->mutex);
    b->rung = true;
    pthread_cond_signal(&b->cond);
    pthread_mutex_unlock(&b->mutex);
    return 0;
}

int64_t os64_bell_wait(os64_bell_t *bell, uint64_t timeout_ms)
{
    if (bell->handle < 0) return -1;
    HostBell *b = &s_bells[bell->handle];
    struct timespec until;
    clock_gettime(CLOCK_MONOTONIC, &until);
    uint64_t ms = timeout_ms == OS64_WAIT_FOREVER ? 3600000u : timeout_ms;
    until.tv_sec += (time_t)(ms / 1000);
    until.tv_nsec += (long)(ms % 1000) * 1000000L;
    if (until.tv_nsec >= 1000000000L) {
        until.tv_sec++;
        until.tv_nsec -= 1000000000L;
    }
    pthread_mutex_lock(&b->mutex);
    int64_t answer = 1;
    while (!b->rung && !b->closed) {
        if (pthread_cond_timedwait(&b->cond, &b->mutex, &until) == ETIMEDOUT) {
            answer = OS64_ERR_TIMEOUT;
            break;
        }
    }
    if (b->closed) answer = 0;
    else if (b->rung) {
        b->rung = false;
        answer = 1;
    }
    pthread_mutex_unlock(&b->mutex);
    return answer;
}

void os64_bell_close(os64_bell_t *bell)
{
    if (bell->handle < 0) return;
    HostBell *b = &s_bells[bell->handle];
    pthread_mutex_lock(&b->mutex);
    b->closed = true;
    pthread_cond_broadcast(&b->cond);
    pthread_mutex_unlock(&b->mutex);
    pthread_mutex_destroy(&b->mutex);
    pthread_cond_destroy(&b->cond);
    pthread_mutex_lock(&s_bells_lock);
    b->used = false;
    pthread_mutex_unlock(&s_bells_lock);
    bell->handle = -1;
}

// Threads. As libos64's: a join reads the handle and leaves it open, and
// only a close gives it back, so a handle never closed is counted open.
#define MAX_THREADS 256
typedef struct {
    bool used, joined;
    pthread_t thread;
    int64_t (*fn)(void *);
    void *arg;
    char name[32];
} HostThread;
static HostThread s_threads[MAX_THREADS];
static pthread_mutex_t s_threads_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned s_threads_live;

static void *thread_trampoline(void *arg)
{
    HostThread *h = arg;
    snprintf(t_thread_name, sizeof(t_thread_name), "%s", h->name);
    h->fn(h->arg);
    return NULL;
}

int64_t os64_thread_named(int64_t (*fn)(void *), void *arg, const char *name)
{
    if (__atomic_exchange_n(&s_thread_fail, 0, __ATOMIC_ACQ_REL)) return -1;
    pthread_mutex_lock(&s_threads_lock);
    int found = -1;
    for (int i = 0; i < MAX_THREADS && found < 0; i++)
        if (!s_threads[i].used) found = i;
    if (found >= 0) {
        HostThread *h = &s_threads[found];
        h->used = true;
        h->joined = false;
        h->fn = fn;
        h->arg = arg;
        snprintf(h->name, sizeof(h->name), "%s", name);
        if (pthread_create(&h->thread, NULL, thread_trampoline, h) != 0) {
            h->used = false;
            found = -1;
        } else {
            s_threads_live++;
        }
    }
    pthread_mutex_unlock(&s_threads_lock);
    return found < 0 ? -1 : THREAD_HANDLE_BASE + found;
}

static HostThread *thread_of(int32_t handle)
{
    int i = handle - THREAD_HANDLE_BASE;
    bool ok = i >= 0 && i < MAX_THREADS && s_threads[i].used;
    check(ok, "a thread handle names a thread");
    return ok ? &s_threads[i] : NULL;
}

int64_t os64_thread_join(int32_t handle, int64_t *retval)
{
    if (retval) *retval = 0;
    HostThread *h = thread_of(handle);
    if (!h || h->joined) {
        check(false, "a thread is joined once");
        return -1;
    }
    pthread_join(h->thread, NULL);
    pthread_mutex_lock(&s_threads_lock);
    h->joined = true;
    s_threads_live--;
    pthread_mutex_unlock(&s_threads_lock);
    return 0;
}

static void thread_handle_close(int32_t handle)
{
    HostThread *h = thread_of(handle);
    if (!h) return;
    check(h->joined, "a thread handle is closed after its join");
    pthread_mutex_lock(&s_threads_lock);
    h->used = false;
    pthread_mutex_unlock(&s_threads_lock);
}

static unsigned threads_live(void)
{
    pthread_mutex_lock(&s_threads_lock);
    unsigned n = s_threads_live;
    pthread_mutex_unlock(&s_threads_lock);
    return n;
}

// Thread handles not yet closed, joined or not.
static unsigned thread_handles_open(void)
{
    pthread_mutex_lock(&s_threads_lock);
    unsigned n = 0;
    for (int i = 0; i < MAX_THREADS; i++) n += s_threads[i].used;
    pthread_mutex_unlock(&s_threads_lock);
    return n;
}

// ── Pages and the windows they start ─────────────────────────────────────

typedef enum { SPAWN_REAL, SPAWN_FAKE, SPAWN_FAIL } SpawnMode;

// ── A fake jar ───────────────────────────────────────────────────────────
// It stands for libway's (links.h's links_jar_t): a change is a u16 length
// and its bytes, stamped in the order made, and a change whose first byte
// is '!' breaks the format. A change made here points at the test's own
// bytes; one applied keeps its first FAKE_TEXT bytes and its length and
// hash, which is all a test compares.
#define FAKE_CHANGES 32
#define FAKE_TEXT 128
typedef struct {
    uint64_t stamp;
    uint8_t from;
    size_t length;
    uint32_t hash;
    const uint8_t *bytes;      // the test's, for a change made here
    uint8_t own[FAKE_TEXT];    // the first bytes of an applied one
} FakeChange;

typedef struct {
    bool watching, refuse_watch, refusing;
    unsigned watches, unwatches, told_calls, tell_fails;
    uint64_t tells, told_oldest;
    unsigned n;
    FakeChange changes[FAKE_CHANGES];
} FakeJar;

#define FAKE_JARS 64
static FakeJar s_fake_jars[FAKE_JARS];
static unsigned s_fake_jar_next;

static FakeJar *fake_jar_take(void)
{
    FakeJar *j = &s_fake_jars[s_fake_jar_next++ % FAKE_JARS];
    memset(j, 0, sizeof(*j));
    return j;
}

static uint32_t fake_hash(const uint8_t *b, size_t n)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
    return h;
}

static const uint8_t *fake_text(const FakeChange *c) { return c->bytes ? c->bytes : c->own; }

static FakeChange *fake_add(FakeJar *j, const uint8_t *bytes, size_t length, uint8_t from, bool keep)
{
    if (j->n >= FAKE_CHANGES) return NULL;
    FakeChange *c = &j->changes[j->n++];
    *c = (FakeChange){.stamp = j->watching ? ++j->tells : 0, .from = from, .length = length,
                      .hash = fake_hash(bytes, length), .bytes = keep ? bytes : NULL};
    if (!keep) memcpy(c->own, bytes, length < FAKE_TEXT ? length : FAKE_TEXT);
    return c;
}

static bool fake_has(const FakeJar *j, const char *text)
{
    size_t n = strlen(text);
    for (unsigned i = 0; i < j->n; i++)
        if (j->changes[i].length == n && j->changes[i].hash == fake_hash((const uint8_t *)text, n)) return true;
    return false;
}

static int32_t fake_changes(const uint8_t *b, size_t length)
{
    size_t at = 0;
    int32_t n = 0;
    while (at < length) {
        if (length - at < 2) return -1;
        size_t l = (size_t)b[at] | (size_t)b[at + 1] << 8;
        at += 2;
        if (l == 0 || length - at < l || b[at] == '!') return -1;
        at += l;
        n++;
    }
    return n;
}

typedef struct Page Page;

typedef struct {
    bool used;
    int64_t pid;
    int in, out, err;          // the window's own ends (dups), -1 when closed
    bool fake, exited, reaped, killed;
    Page *page;                // a real window's page
} Window;

#define MAX_WINDOWS 32

struct Page {
    const char *who;
    links_t *t;
    links_env_t env;
    unsigned rings;
    SpawnMode mode;
    Window windows[MAX_WINDOWS];
    int64_t next_pid;
    unsigned kills, real_kills, reaped_others;
    unsigned navigates, focuses, leaves, leave_posts;
    char navigate_address[OWL_ADDRESS_MAX + 1], navigate_from[OWL_ADDRESS_MAX + 1];
    char navigate_initiator[OWL_ORIGIN_MAX + 1];
    uint8_t navigate_bits, navigate_policy;
    char navigate_type[OWL_CONTENT_TYPE_MAX + 1];
    uint8_t navigate_body[OWL_BODY_MAX];
    size_t navigate_body_length;
    links_token_t navigate_link;
    const void *navigate_context;
    bool taking;               // the page takes the messages that reach it
    bool left;                 // links_leave was called for a CLOSE
    unsigned messages;
    uint8_t last_pack[64];
    size_t last_pack_length;
    uint64_t last_number[LINKS_SLOTS];  // each link's last message's
    char last_origin[OWL_ORIGIN_MAX + 1], last_target[OWL_ORIGIN_MAX + 1];
    Page *opened;              // for a real window: its own page
    links_start_t start;
    uint64_t clock_us;         // the page's time for its turns and closes; 0: the host's clock
    FakeJar *jar;
    unsigned jar_at_message;   // the jar's changes when the page took its latest message
    // The lanes: what the page heard, in order, as "M" (a message taken),
    // "P<lane>:<pack>" and "C<lane>"; what `port` and `port_closed` answer
    // (`port_later` LATER answers first); the links env.ended named.
    char lane_log[512];
    links_port_taken_t port_answer;
    unsigned port_later;
    bool close_known;
    unsigned ports, closes, ended;
    links_token_t ended_token;
};

static void lane_log(Page *p, const char *fmt, ...)
{
    size_t at = strlen(p->lane_log);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(p->lane_log + at, sizeof(p->lane_log) - at, fmt, ap);
    va_end(ap);
}

// The fake jar's links_jar_t, on the page's thread (`changes` on any).
static FakeJar *jar_of(void *opaque) { return ((Page *)opaque)->jar; }

static bool fj_watch(void *opaque)
{
    FakeJar *j = jar_of(opaque);
    j->watches++;
    if (j->refuse_watch) return false;
    j->watching = true;
    // A change made before the watch is stamped at it, as everything the
    // file does not hold is.
    for (unsigned i = 0; i < j->n; i++) j->changes[i].stamp = ++j->tells;
    return true;
}

static void fj_unwatch(void *opaque)
{
    FakeJar *j = jar_of(opaque);
    j->watching = false;
    j->unwatches++;
}

static uint64_t fj_tells(void *opaque) { return jar_of(opaque)->tells; }

static size_t fj_tell(void *opaque, uint64_t after, uint8_t skip, uint8_t *out, size_t cap, uint64_t *through)
{
    FakeJar *j = jar_of(opaque);
    *through = after;
    if (!j->watching) return 0;
    if (j->tell_fails) {
        j->tell_fails--;
        return 0;
    }
    size_t used = 0;
    uint64_t upto = after;
    bool all = true;
    for (unsigned i = 0; i < j->n; i++) {
        const FakeChange *c = &j->changes[i];
        if (c->stamp <= after) continue;
        size_t size = skip != 0 && c->from == skip ? 0 : 2 + c->length;
        if (used + size > cap) {
            all = false;
            break;
        }
        if (size) {
            out[used] = (uint8_t)c->length;
            out[used + 1] = (uint8_t)(c->length >> 8);
            memcpy(out + used + 2, fake_text(c), c->length);
            used += size;
        }
        upto = c->stamp;
    }
    *through = all ? j->tells : upto;
    return used;
}

static bool fj_apply(void *opaque, const uint8_t *b, size_t length, uint8_t from, links_jar_applied_t *counts)
{
    Page *p = opaque;
    FakeJar *j = p->jar;
    if (fake_changes(b, length) < 0) return false;
    for (size_t at = 0; at < length;) {
        size_t l = (size_t)b[at] | (size_t)b[at + 1] << 8;
        at += 2;
        bool same = false;
        for (unsigned i = 0; i < j->n && !same; i++)
            same = j->changes[i].length == l && j->changes[i].hash == fake_hash(b + at, l);
        if (j->refusing) counts->dropped++;
        else if (same) counts->same++;
        else if (fake_add(j, b + at, l, from, false)) counts->set++;
        else counts->dropped++;
        at += l;
    }
    return true;
}

static void fj_told(void *opaque, uint64_t oldest)
{
    FakeJar *j = jar_of(opaque);
    j->told_calls++;
    j->told_oldest = oldest;
}

static const links_jar_t kFakeJar = {.watch = fj_watch, .unwatch = fj_unwatch, .tells = fj_tells, .tell = fj_tell,
                                     .changes = fake_changes, .apply = fj_apply, .told = fj_told};

static void env_ring(void *opaque);

// The page sets a cookie: the jar stamps it and rings the page, as libway's
// ring does at the first change after a tell.
static void jar_set(Page *p, const char *text)
{
    fake_add(p->jar, (const uint8_t *)text, strlen(text), 0, true);
    env_ring(p);
}

static uint64_t page_now(const Page *p) { return p->clock_us ? p->clock_us : (uint64_t)now_us(); }

static links_answer_t close_now(Page *p, links_token_t token) { return links_close(p->t, token, page_now(p)); }

static void env_ring(void *opaque) { __atomic_add_fetch(&((Page *)opaque)->rings, 1, __ATOMIC_RELAXED); }
static void env_pack_free(uint8_t *pack) { free(pack); }
// The numbers a page's queued tasks take (os64_dom_task_number).
static uint64_t env_number(void)
{
    static uint64_t number;
    return __atomic_add_fetch(&number, 1, __ATOMIC_RELAXED);
}

static void span_copy(char *out, owl_span_t s)
{
    memcpy(out, s.bytes, s.length);
    out[s.length] = 0;
}

static void env_navigate(void *opaque, links_token_t link, const void *context, const owl_navigate_t *n)
{
    Page *p = opaque;
    p->navigates++;
    p->navigate_link = link;
    p->navigate_context = context;
    p->navigate_bits = n->bits;
    p->navigate_policy = n->referrer_policy;
    span_copy(p->navigate_address, n->address);
    span_copy(p->navigate_from, n->from);
    span_copy(p->navigate_initiator, n->initiator);
    span_copy(p->navigate_type, n->type);
    memcpy(p->navigate_body, n->body.bytes, n->body.length);
    p->navigate_body_length = n->body.length;
}

static void env_focus(void *opaque) { ((Page *)opaque)->focuses++; }

static links_port_taken_t env_port(void *opaque, links_token_t link, const owl_port_t *port)
{
    (void)link;
    Page *p = opaque;
    if (p->port_later) {
        p->port_later--;
        return LINKS_PORT_LATER;
    }
    p->ports++;
    lane_log(p, "P%u:%.*s ", port->lane, (int)port->pack.length, (const char *)port->pack.bytes);
    return p->port_answer;
}

static bool env_port_closed(void *opaque, links_token_t link, uint32_t lane)
{
    (void)link;
    Page *p = opaque;
    p->closes++;
    lane_log(p, "C%u ", lane);
    return p->close_known;
}

static void env_ended(void *opaque, links_token_t link)
{
    Page *p = opaque;
    p->ended++;
    p->ended_token = link;
}
static uint8_t *pack_of(const char *text);

// A window's last words: `leave_posts` messages up as it leaves.
static void env_leave(void *opaque)
{
    Page *p = opaque;
    p->leaves++;
    for (unsigned i = 0; i < p->leave_posts; i++) {
        uint8_t *pack = pack_of("last");
        if (links_post(p->t, links_parent(p->t), "https://b.test", "*", pack, 4, NULL, 0) != LINKS_OK) free(pack);
    }
}

static Window *window_of(Page *p, int64_t pid)
{
    for (int i = 0; i < MAX_WINDOWS; i++)
        if (p->windows[i].used && p->windows[i].pid == pid) return &p->windows[i];
    return NULL;
}

static void window_close_ends(Window *w)
{
    if (w->in >= 0) os64_close(w->in);
    if (w->out >= 0) os64_close(w->out);
    if (w->err >= 0) os64_close(w->err);
    w->in = w->out = w->err = -1;
}

static void page_init(Page *p, const char *who);

static int64_t env_spawn(void *opaque, int32_t in, int32_t out, int32_t err)
{
    Page *p = opaque;
    if (p->mode == SPAWN_FAIL) return -1;
    Window *w = NULL;
    for (int i = 0; i < MAX_WINDOWS && !w; i++)
        if (!p->windows[i].used) w = &p->windows[i];
    if (!w) return -1;
    *w = (Window){.used = true, .pid = p->next_pid++, .in = dup(in), .out = out >= 0 ? dup(out) : -1,
                  .err = err >= 0 ? dup(err) : -1, .fake = p->mode == SPAWN_FAKE};
    // The opener keeps `in` as its copy; the window's own copy is `err`.
    if (out >= 0) mark_copy(in, COPY_OPENER);
    if (w->err >= 0) mark_copy(w->err, COPY_WINDOW);
    if (w->fake) return w->pid;
    Page *child = calloc(1, sizeof(*child));
    page_init(child, "opened");
    w->page = child;
    links_start_read(w->in, &child->start);
    if (!child->start.ok || (child->start.hello.bits & OWL_HELLO_NOOPENER)) {
        // An unlinked (or startless) window: it holds what it was given
        // and lives on its own.
        window_close_ends(w);
        w->exited = true;
        return w->pid;
    }
    child->t = links_make_opened(&child->env, &child->start, w->in, w->out, w->err);
    w->in = w->out = w->err = -1;  // the table's now
    return w->pid;
}

static void env_kill(void *opaque, int64_t pid)
{
    Page *p = opaque;
    p->kills++;
    Window *w = window_of(p, pid);
    check(w != NULL, "a kill names a window");
    if (!w) return;
    check(!w->reaped, "a kill never names a reaped pid");
    if (!w->fake) {
        p->real_kills++;
        return;
    }
    window_close_ends(w);
    w->killed = w->exited = true;
}

static int64_t env_reap(void *opaque)
{
    Page *p = opaque;
    for (int i = 0; i < MAX_WINDOWS; i++) {
        Window *w = &p->windows[i];
        if (w->used && w->exited && !w->reaped) {
            w->reaped = true;
            return w->pid;
        }
    }
    return 0;
}

static void env_reaped_other(void *opaque, int64_t pid)
{
    (void)pid;
    ((Page *)opaque)->reaped_others++;
}

static void page_init(Page *p, const char *who)
{
    memset(p, 0, sizeof(*p));
    p->who = who;
    p->next_pid = 100;
    p->taking = true;
    p->jar = fake_jar_take();
    p->env = (links_env_t){.opaque = p, .spawn = env_spawn, .kill = env_kill, .reap = env_reap,
                           .reaped_other = env_reaped_other, .ring = env_ring, .pack_free = env_pack_free,
                           .navigate = env_navigate, .focus = env_focus, .leave = env_leave, .jar = &kFakeJar,
                           .port = env_port, .port_closed = env_port_closed, .ended = env_ended, .number = env_number};
    p->close_known = true;
}

// One pass of a page: its turn, its messages, a CLOSE answered by leaving.
static void page_pass(Page *p)
{
    if (!p->t) return;
    links_turn(p->t, page_now(p));
    if (p->taking)
        for (uint32_t i = 0; i < LINKS_SLOTS; i++) {
            links_message_t m;
            while (links_message_peek(p->t, i, &m)) {
                p->jar_at_message = p->jar->n;
                p->messages++;
                // Asked only of one that fails: how many messages come is the
                // threads' to say, and the count of checks is not to follow it.
                if (m.number <= p->last_number[i])
                    check(false, "a link's messages come with numbers that rise");
                p->last_number[i] = m.number;
                size_t n = m.message.pack.length < sizeof(p->last_pack) ? m.message.pack.length : sizeof(p->last_pack);
                memcpy(p->last_pack, m.message.pack.bytes, n);
                p->last_pack_length = m.message.pack.length;
                span_copy(p->last_origin, m.message.origin);
                span_copy(p->last_target, m.message.target);
                lane_log(p, "M ");
                links_message_taken(p->t, i, LINKS_ARRIVAL_MESSAGE);
            }
        }
    if (p->leaves && !p->left) {
        p->left = true;
        links_leave(p->t);
    }
}

static bool table_empty(const links_t *t)
{
    for (uint32_t i = 0; i < LINKS_SLOTS; i++) {
        links_info_t info;
        links_info(t, i, &info);
        if (info.state != LINKS_FREE) return false;
    }
    return true;
}

// Every real window's page and the windows it opened, and its exit once its
// table is empty after it left (or once the suite says it may go).
static void windows_pass(Page *p, bool let_go)
{
    for (int i = 0; i < MAX_WINDOWS; i++) {
        Window *w = &p->windows[i];
        if (!w->used || !w->page || !w->page->t) continue;
        page_pass(w->page);
        windows_pass(w->page, let_go);
        if ((w->page->left || let_go) && table_empty(w->page->t)) {
            links_free(w->page->t);
            w->page->t = NULL;
            w->exited = true;
        }
    }
}

typedef bool (*Until)(Page *p, void *arg);

// Pass the opener and its windows until `until` holds; false at 5 s.
static bool pump(Page *p, Until until, void *arg, bool let_go)
{
    int64_t by = now_us() + 5000000;
    while (now_us() < by) {
        page_pass(p);
        windows_pass(p, let_go);
        if (until(p, arg)) return true;
        nap_ms(1);
    }
    return false;
}

static links_state_t state_of(const links_t *t, links_token_t token)
{
    links_info_t info;
    links_info(t, (uint32_t)((token & 15) - 1), &info);
    return info.token == token ? info.state : LINKS_FREE;
}

static links_info_t info_of(const links_t *t, links_token_t token)
{
    links_info_t info;
    links_info(t, (uint32_t)((token & 15) - 1), &info);
    return info;
}

static bool until_state(Page *p, void *arg)
{
    links_token_t token = *(links_token_t *)arg;
    return state_of(p->t, token) == LINKS_OPEN;
}

static bool until_slot_free(Page *p, void *arg)
{
    links_token_t token = *(links_token_t *)arg;
    links_info_t info;
    links_info(p->t, (uint32_t)((token & 15) - 1), &info);
    return info.token != token;
}

// Every window has exited and every slot is free: nothing runs.
static bool until_quiet(Page *p, void *arg)
{
    (void)arg;
    if (!table_empty(p->t)) return false;
    for (int i = 0; i < MAX_WINDOWS; i++)
        if (p->windows[i].used && p->windows[i].page && p->windows[i].page->t) return false;
    return true;
}

// A window's own windows' pages, freed as the window's is.
static void windows_free(Page *p)
{
    for (int i = 0; i < MAX_WINDOWS; i++) {
        Window *w = &p->windows[i];
        if (!w->used) continue;
        window_close_ends(w);
        if (w->page) windows_free(w->page);
        free(w->page);
        w->page = NULL;
    }
}

// A case ends with the opener leaving and every fake window gone; a table
// is freed only once its threads are joined (links_free's contract), so a
// case that cannot get there leaks, and the leak check says so too.
static void page_end(Page *p)
{
    for (int i = 0; i < MAX_WINDOWS; i++) {
        Window *w = &p->windows[i];
        if (w->used && w->fake) {
            window_close_ends(w);
            w->exited = true;
        }
    }
    bool quiet = true;
    if (p->t) {
        links_leave(p->t);
        quiet = pump(p, until_quiet, NULL, true);
        check(quiet, "the case's links all end");
    }
    if (!quiet) return;
    windows_free(p);
    if (p->t) links_free(p->t);
    p->t = NULL;
}

static links_open_ask_t ask_for(const char *address, const char *name)
{
    // A touched page under `allow`: opened without a question.
    return (links_open_ask_t){.popups = LINKS_POPUPS_ALLOW, .touched = true, .address = address, .name = name, .name_length = strlen(name),
                              .width = 480, .height = 360, .cookies = 1,
                              .document_address = "https://a.test/signin", .document_origin = "https://a.test",
                              .from = "https://a.test/signin", .from_policy = 6, .activation = true};
}

static uint8_t *pack_of(const char *text)
{
    size_t n = strlen(text);
    uint8_t *p = malloc(n);
    memcpy(p, text, n);
    return p;
}

// ── A fake window's bytes ────────────────────────────────────────────────

static void fake_write(Window *w, const void *bytes, size_t n)
{
    check(w->out >= 0 && write(w->out, bytes, n) == (ssize_t)n, "a fake window writes");
}

static size_t fake_hello(uint8_t *out, uint8_t role, uint16_t version)
{
    owl_hello_t h = {.version = version, .role = role, .width = -1, .height = -1};
    return owl_put_hello(out, 512, &h);
}

// Read what the opener wrote, without waiting: the bytes, or -1 at end.
static ssize_t fake_read(Window *w, uint8_t *out, size_t cap)
{
    struct pollfd pfd = {.fd = w->in, .events = POLLIN};
    if (poll(&pfd, 1, 0) <= 0) return 0;
    ssize_t n = read(w->in, out, cap);
    return n == 0 ? -1 : n;
}

static Window *only_window(Page *p)
{
    for (int i = MAX_WINDOWS - 1; i >= 0; i--)
        if (p->windows[i].used) return &p->windows[i];
    return NULL;
}

// ── The loopback link ────────────────────────────────────────────────────

static bool until_child_has_link(Page *p, void *arg)
{
    (void)arg;
    Window *w = only_window(p);
    return w && w->page && w->page->t;
}

// The newest window's first-load hold has ended; `arg` gets the answer.
static bool until_child_hold_ends(Page *p, void *arg)
{
    Window *w = only_window(p);
    Page *c = w ? w->page : NULL;
    if (!c || !c->t) return false;
    links_hold_t *h = arg;
    *h = links_hold(c->t, page_now(c));
    return *h != LINKS_HOLD_WAITING;
}

static bool until_messages(Page *p, void *arg)
{
    unsigned want = *(unsigned *)arg;
    Window *w = only_window(p);
    return p->messages >= want && w && w->page && w->page->messages >= want;
}

static bool until_both_heard(Page *p, void *arg)
{
    (void)arg;
    Window *w = only_window(p);
    return p->messages >= 1 && w && w->page && w->page->messages >= 2;
}

static bool until_child_navigated(Page *p, void *arg)
{
    unsigned want = *(unsigned *)arg;
    Window *w = only_window(p);
    return w && w->page && w->page->navigates >= want;
}

static bool until_child_focused(Page *p, void *arg)
{
    (void)arg;
    Window *w = only_window(p);
    return w && w->page && w->page->focuses == 1;
}

static bool until_serial(Page *p, void *arg)
{
    links_token_t token = *(links_token_t *)arg;
    links_mirror_t m;
    links_state(p->t, token, &m);
    return m.serial >= 1 && strcmp(m.address, "https://b.test/after") == 0;
}

static bool until_parent_serial(Page *p, void *arg)
{
    (void)arg;
    Window *w = only_window(p);
    if (!w || !w->page || !w->page->t) return false;
    links_mirror_t m;
    links_state(w->page->t, links_parent(w->page->t), &m);
    return !m.closed && strcmp(m.address, "https://a.test/next") == 0;
}

static bool until_opener_navigated(Page *p, void *arg)
{
    (void)arg;
    return p->navigates == 1;
}

// The link has an end on its record, or its slot is gone.
static bool until_ended(Page *p, void *arg)
{
    links_token_t token = *(links_token_t *)arg;
    links_info_t info = info_of(p->t, token);
    return info.token != token || info.end != LINKS_END_NONE;
}

// THE SHIM'S OWN BELL: a wait nobody rings blocks until its timeout, and a
// ring from another thread ends a FOREVER wait. A bell whose waits answer
// at once turns every parked thread into a poller, and the suite would
// pass a thread that nobody wakes.
static int64_t shim_ring_later(void *arg)
{
    nap_ms(30);
    os64_bell_ring(arg);
    return 0;
}

static void shim_bell_cases(void)
{
    os64_bell_t bell;
    check(os64_bell_make(&bell) == 0, "shim: a bell is made");
    int64_t began = now_us();
    int64_t answer = os64_bell_wait(&bell, 50);
    int64_t waited = now_us() - began;
    check(answer == OS64_ERR_TIMEOUT && waited >= 45000,
          "shim: a wait nobody rings blocks for its timeout and answers TIMEOUT");
    int64_t ringer = os64_thread_named(shim_ring_later, &bell, "shim-ringer");
    check(ringer >= 0, "shim: the ringer starts");
    began = now_us();
    answer = os64_bell_wait(&bell, OS64_WAIT_FOREVER);
    waited = now_us() - began;
    check(answer == 1 && waited >= 20000, "shim: a ring from another thread ends a FOREVER wait, and only the ring");
    if (ringer >= 0) {
        os64_thread_join((int32_t)ringer, NULL);
        os64_close((int32_t)ringer);
    }
    os64_bell_close(&bell);
}

static void loopback_case(void)
{
    Page p;
    page_init(&p, "opener");
    p.t = links_make(&p.env);
    check(p.t != NULL, "loopback: a table");
    const char *context = "frame-context";
    links_open_ask_t ask = ask_for("https://b.test/signin?code=1", "signin");
    ask.context = context;
    ask.cluster = "cluster";
    ask.popup = true;
    links_token_t token;
    check(links_open(p.t, &ask, &token) == LINKS_OPENED && token == ((1u << 4) | 2u), "loopback: open answers slot 1, generation 1");
    links_mirror_t m;
    links_state(p.t, token, &m);
    check(!m.closed && m.serial == 0 && strcmp(m.address, "about:blank") == 0 && strcmp(m.origin, "https://a.test") == 0,
          "loopback: ASKING reads about:blank with the opener's origin");
    // A post and a navigate while ASKING: the post waits behind the start,
    // the navigate replaces the start's.
    check(links_post(p.t, token, "https://a.test", "*", pack_of("early"), 5, NULL, 0) == LINKS_OK, "loopback: a post in ASKING is queued");
    check(links_navigate(p.t, token, "https://b.test/instead", false, "https://a.test/signin", 3, "https://a.test", false, NULL) == LINKS_OK,
          "loopback: a navigate in ASKING");
    check(pump(&p, until_child_has_link, NULL, false), "loopback: the window starts with a link");
    Window *w = only_window(&p);
    Page *c = w->page;
    check(c->start.ok && c->start.has_state, "loopback: the start is read whole");
    // The jar is told even with nothing stamped, so HELLO says a tell follows.
    check(c->start.hello.role == OWL_ROLE_OPENER && c->start.hello.bits == (OWL_HELLO_POPUP | OWL_HELLO_JAR) &&
          c->start.hello.cookies == 1 &&
          c->start.hello.width == 480 && c->start.hello.height == 360 && c->start.hello.name.length == 6 &&
          memcmp(c->start.hello.name.bytes, "signin", 6) == 0, "loopback: HELLO carries the open's fields");
    char text[OWL_ADDRESS_MAX + 1];
    span_copy(text, c->start.state.address);
    check(strcmp(text, "https://a.test/signin") == 0, "loopback: STATE is the opener's document");
    span_copy(text, c->start.navigate.address);
    check(strcmp(text, "https://b.test/instead") == 0 && c->start.navigate.bits == 0 &&
          c->start.navigate.referrer_policy == 3,
          "loopback: the start NAVIGATE is the one asked last");
    check(pump(&p, until_state, &token, false), "loopback: HELLO opens the link");
    links_state(c->t, links_parent(c->t), &m);
    check(!m.closed && strcmp(m.origin, "https://a.test") == 0 && strcmp(m.address, "https://a.test/signin") == 0,
          "loopback: the opened window mirrors its opener's start");
    unsigned one = 1;
    check(pump(&p, until_messages, &one, false) || c->messages == 1, "loopback: the early post arrives");
    check(c->messages == 1 && c->last_pack_length == 5 && memcmp(c->last_pack, "early", 5) == 0 &&
          strcmp(c->last_origin, "https://a.test") == 0 && strcmp(c->last_target, "*") == 0,
          "loopback: the message whole at the opened window");
    // The other way: STATE, then a message.
    links_document(c->t, "https://b.test/after", "https://b.test");
    check(pump(&p, until_serial, &token, false), "loopback: the opened window's STATE moves the mirror");
    links_state(p.t, token, &m);
    check(strcmp(m.origin, "https://b.test") == 0 && m.serial == 1, "loopback: the mirror's origin and serial");
    check(links_post(c->t, links_parent(c->t), "https://b.test", "https://a.test", pack_of("hi"), 2, NULL, 0) == LINKS_OK,
          "loopback: the opened window posts up");
    check(links_post(p.t, token, "https://a.test", "https://b.test", pack_of("back"), 4, NULL, 0) == LINKS_OK, "loopback: and down");
    unsigned two = 2;
    check(pump(&p, until_both_heard, NULL, false), "loopback: both arrive");
    check(c->messages == 2 && c->last_pack_length == 4 && memcmp(c->last_pack, "back", 4) == 0,
          "loopback: the second message down");
    check(p.messages == 1 && p.last_pack_length == 2 && strcmp(p.last_target, "https://a.test") == 0,
          "loopback: the opener heard the opened window");
    // FOCUS, and NAVIGATE each way.
    check(links_focus(p.t, token) == LINKS_OK, "loopback: focus");
    check(pump(&p, until_child_focused, NULL, false), "loopback: the window is focused");
    check(links_navigate(p.t, token, "https://b.test/third", true, "https://a.test/signin", 5, "https://a.test", true, NULL) == LINKS_OK,
          "loopback: w.location");
    check(pump(&p, until_child_navigated, &one, false), "loopback: the window navigates");
    check(strcmp(c->navigate_address, "https://b.test/third") == 0 && strcmp(c->navigate_from, "https://a.test/signin") == 0 &&
          strcmp(c->navigate_initiator, "https://a.test") == 0 && c->navigate_policy == 5 &&
          c->navigate_bits == (OWL_NAVIGATE_REPLACE | OWL_NAVIGATE_ACTIVATION) && c->navigate_link == links_parent(c->t) &&
          c->navigate_context == NULL, "loopback: the navigation's fields");
    check(links_navigate(c->t, links_parent(c->t), "https://a.test/back", false, "https://b.test/after", 4, "https://b.test", false, NULL) == LINKS_OK,
          "loopback: opener.location");
    check(pump(&p, until_opener_navigated, NULL, false), "loopback: the opener navigates");
    check(p.navigate_link == token && p.navigate_context == context && strcmp(p.navigate_address, "https://a.test/back") == 0,
          "loopback: on the context the link is filed under");
    // The opener's own document, for the window's mirror of it.
    links_document(p.t, "https://a.test/next", "https://a.test");
    check(pump(&p, until_parent_serial, NULL, false), "loopback: the opener's STATE");
    // A name found, by the context that opened it: navigated, not opened.
    links_open_ask_t again = ask_for("https://b.test/fourth", "signin");
    again.context = context;
    links_token_t found;
    check(links_open(p.t, &again, &found) == LINKS_FOUND && found == token, "loopback: a name finds its link");
    check(pump(&p, until_child_navigated, &two, false) && strcmp(c->navigate_address, "https://b.test/fourth") == 0 &&
          c->navigate_policy == 6, "loopback: and navigates it, under the ask's own policy");
    again.context = NULL;
    links_token_t other;
    links_counts_t counts;
    links_counts(p.t, &counts);
    check(counts.found == 1 && counts.opened == 1, "loopback: the counts");
    // Another context of its origin finds it, one whose sandbox keeps it to
    // the windows it opened does not: a second window.
    again.address = "";
    check(links_named(p.t, &again) && links_open(p.t, &again, &found) == LINKS_FOUND && found == token,
          "loopback: a name is found from another context of its origin");
    again.own_only = true;
    check(!links_named(p.t, &again), "loopback: and not by one kept to its own windows");
    check(links_open(p.t, &again, &other) == LINKS_OPENED && other != token, "loopback: which opens anew");
    check(links_named(p.t, &again), "loopback: and finds that one after");
    check(close_now(&p, other) == LINKS_OK && state_of(p.t, other) == LINKS_FREE,
          "loopback: CLOSE in ASKING frees the slot at once, nothing started");
    check(!links_named(p.t, &again), "loopback: a closed window's name is nobody's");
    again.context = context;
    check(links_named(p.t, &again), "loopback: the context that opened a window finds it, kept to its own or not");
    again.own_only = false;
    // Another origin's name is not this one's.
    again.document_origin = "https://b.test";
    check(!links_named(p.t, &again), "loopback: another origin does not find it");
    check(links_open(p.t, &again, &other) == LINKS_OPENED && other != token, "loopback: a name of another origin opens anew");
    check(close_now(&p, other) == LINKS_OK, "loopback: and is closed");
    // Two opaque origins read alike and are not one: the context tells.
    again.document_origin = "null";
    check(links_open(p.t, &again, &other) == LINKS_OPENED && other != token && links_named(p.t, &again),
          "loopback: an opaque origin's window is found by its own context");
    again.context = NULL;
    check(!links_named(p.t, &again), "loopback: and by no other");
    check(close_now(&p, other) == LINKS_OK, "loopback: and closed");
    // A window with no name is not what no name finds.
    links_open_ask_t nameless = ask_for("", "");
    check(links_open(p.t, &nameless, &other) == LINKS_OPENED && !links_named(p.t, &nameless),
          "loopback: no name finds no window, one with none open");
    check(close_now(&p, other) == LINKS_OK, "loopback: which is closed");
    check(!links_named(NULL, &again), "loopback: a page with no table finds none");
    // An opened window cannot close its opener; a pack past owl's bound is
    // refused before it is read.
    check(close_now(c, links_parent(c->t)) == LINKS_IS_CLOSED, "loopback: the opener is not the window's to close");
    uint8_t small[16] = {0};
    check(links_post(p.t, token, "https://a.test", "*", small, OWL_PACK_MAX + 1, NULL, 0) == LINKS_IS_FULL,
          "loopback: a pack past OWL_PACK_MAX answers FULL");
    // CLOSE: closed at once, then CLOSING and end-of-file.
    check(close_now(&p, token) == LINKS_OK, "loopback: close");
    links_state(p.t, token, &m);
    check(m.closed && strcmp(m.address, "") == 0 && strcmp(m.origin, "null") == 0, "loopback: closed from the CLOSE");
    uint8_t *late = pack_of("late");
    check(links_post(p.t, token, "https://a.test", "*", late, 4, NULL, 0) == LINKS_IS_CLOSED, "loopback: a post after close answers closed");
    free(late);
    check(close_now(&p, token) == LINKS_IS_CLOSED, "loopback: a second close answers closed");
    links_info_t before = info_of(p.t, token);
    check(before.closing, "loopback: the record says closing");
    // The window reads CLOSE and leaves: it says CLOSING, then its end.
    check(pump(&p, until_ended, &token, false) && info_of(p.t, token).end == LINKS_END_CLOSING,
          "loopback: the window says CLOSING");
    check(pump(&p, until_slot_free, &token, false), "loopback: the link ends and its slot is freed");
    check(c->leaves == 1, "loopback: the window heard CLOSE");
    check(pump(&p, until_quiet, NULL, false), "loopback: every thread ends");
    check(p.kills == 0, "loopback: nothing killed");
    check(links_exit_owed(p.t), "loopback: the window's exit is owed");
    check(env_reap(&p) == w->pid && links_reaped(p.t, w->pid) && !links_exit_owed(p.t), "loopback: reaped");
    links_state(p.t, token, &m);
    check(m.closed, "loopback: the old token reads closed");
    page_end(&p);
}

// A link severed by its context, and one by its cluster.
static bool until_child_orphaned(Page *p, void *arg)
{
    (void)arg;
    Window *w = only_window(p);
    if (!w || !w->page || !w->page->t) return w && w->exited;
    links_mirror_t m;
    links_state(w->page->t, links_parent(w->page->t), &m);
    return m.closed;
}

static void sever_case(bool by_cluster)
{
    Page p;
    page_init(&p, "opener");
    p.t = links_make(&p.env);
    links_open_ask_t ask = ask_for("https://b.test/", "");
    ask.context = "ctx";
    ask.cluster = "cl";
    links_token_t token;
    check(links_open(p.t, &ask, &token) == LINKS_OPENED, "sever: open");
    check(pump(&p, until_state, &token, false), "sever: open link");
    links_cluster_retired(p.t, "other");
    links_context_ended(p.t, "other");
    check(state_of(p.t, token) == LINKS_OPEN, "sever: another context or cluster leaves it");
    if (by_cluster) links_cluster_retired(p.t, "cl");
    else links_context_ended(p.t, "ctx");
    check(state_of(p.t, token) == LINKS_SEVERED, "sever: SEVERED at once");
    uint8_t *pack = pack_of("x");
    check(links_post(p.t, token, "https://a.test", "*", pack, 1, NULL, 0) == LINKS_IS_CLOSED, "sever: a post answers closed");
    free(pack);
    check(pump(&p, until_child_orphaned, NULL, false), "sever: the window is orphaned");
    check(pump(&p, until_slot_free, &token, true), "sever: the link ends");
    check(info_of(p.t, token).state == LINKS_FREE, "sever: freed");
    check(pump(&p, until_quiet, NULL, true), "sever: every thread ends");
    check(p.kills == 0, "sever: nothing killed");
    page_end(&p);
}

// ── A CLOSE and a SEVER taken in order ───────────────────────────────────

// A window told to close is not what its name finds, while its link still
// ends in its slot: an open by that name makes another.
static void closing_name_case(void)
{
    Page p;
    page_init(&p, "opener");
    p.t = links_make(&p.env);
    links_token_t first, second, again;
    links_open_ask_t ask = ask_for("https://b.test/", "w");
    check(links_open(p.t, &ask, &first) == LINKS_OPENED && pump(&p, until_state, &first, false), "closing name: open");
    check(close_now(&p, first) == LINKS_OK && info_of(p.t, first).token == first,
          "closing name: told to close, its slot still held");
    check(!links_named(p.t, &ask), "closing name: its name finds nothing");
    check(links_open(p.t, &ask, &second) == LINKS_OPENED && second != first, "closing name: and opens another window");
    check(links_open(p.t, &ask, &again) == LINKS_FOUND && again == second, "closing name: which it finds from then");
    page_end(&p);
}

// The link's record at the last pass it was still in its slot.
typedef struct {
    links_token_t token;
    links_info_t last;
} Watch;

static bool until_gone_watching(Page *p, void *arg)
{
    Watch *w = arg;
    links_info_t info = info_of(p->t, w->token);
    if (info.token != w->token) return true;
    w->last = info;
    return false;
}

// What the window posted before the CLOSE reached it and as it left all
// reaches the opener, then CLOSING; the window reads nothing of its copy.
// Run many times: a side that reads its own copy early eats what the
// other side is about to read.
static void close_order_case(unsigned rounds)
{
    unsigned bad_messages = 0, bad_end = 0, window_reads = 0;
    for (unsigned round = 0; round < rounds; round++) {
        Page p;
        page_init(&p, "opener");
        p.t = links_make(&p.env);
        links_open_ask_t ask = ask_for("https://b.test/", "");
        links_token_t token;
        check(links_open(p.t, &ask, &token) == LINKS_OPENED, "close order: open");
        check(pump(&p, until_state, &token, false), "close order: open link");
        Page *c = only_window(&p)->page;
        c->leave_posts = 5;
        unsigned reads = copy_reads(COPY_WINDOW);
        for (int i = 0; i < 20; i++) {
            uint8_t *pack = pack_of("before");
            if (links_post(c->t, links_parent(c->t), "https://b.test", "*", pack, 6, NULL, 0) != LINKS_OK) free(pack);
        }
        check(close_now(&p, token) == LINKS_OK, "close order: close");
        Watch watch = {.token = token};
        check(pump(&p, until_gone_watching, &watch, false), "close order: the link ends");
        check(pump(&p, until_quiet, NULL, false), "close order: the window leaves");
        if (p.messages != 25) {
            if (!bad_messages) fprintf(stderr, "  close order: the opener heard %u of 25\n", p.messages);
            bad_messages++;
        }
        if (watch.last.end != LINKS_END_CLOSING || watch.last.rule != 0) {
            if (!bad_end) fprintf(stderr, "  close order: ended %s, rule %u\n", links_end_name(watch.last.end), watch.last.rule);
            bad_end++;
        }
        window_reads += copy_reads(COPY_WINDOW) - reads;
        page_end(&p);
    }
    check(bad_messages == 0, "close order: every message before and during the leave arrives");
    check(bad_end == 0, "close order: the opener's end says closing, with no rule");
    check(window_reads == 0, "close order: a window that took CLOSE reads nothing of its copy");
}

// A SEVER with the window's messages in flight: the opener's end stays
// severed, no rule, and the window reads nothing of its copy.
static void sever_order_case(unsigned rounds)
{
    unsigned bad_end = 0, window_reads = 0;
    for (unsigned round = 0; round < rounds; round++) {
        Page p;
        page_init(&p, "opener");
        p.t = links_make(&p.env);
        links_open_ask_t ask = ask_for("https://b.test/", "");
        ask.context = "ctx";
        links_token_t token;
        check(links_open(p.t, &ask, &token) == LINKS_OPENED, "sever order: open");
        check(pump(&p, until_state, &token, false), "sever order: open link");
        Page *c = only_window(&p)->page;
        unsigned reads = copy_reads(COPY_WINDOW);
        for (int i = 0; i < 20; i++) {
            uint8_t *pack = malloc(4096);
            memset(pack, i, 4096);
            if (links_post(c->t, links_parent(c->t), "https://b.test", "*", pack, 4096, NULL, 0) != LINKS_OK) free(pack);
        }
        links_context_ended(p.t, "ctx");
        Watch watch = {.token = token};
        check(pump(&p, until_gone_watching, &watch, true), "sever order: the link ends");
        if (watch.last.end != LINKS_END_SEVERED || watch.last.rule != 0) {
            if (!bad_end) fprintf(stderr, "  sever order: ended %s, rule %u\n", links_end_name(watch.last.end), watch.last.rule);
            bad_end++;
        }
        check(pump(&p, until_quiet, NULL, true), "sever order: every thread ends");
        window_reads += copy_reads(COPY_WINDOW) - reads;
        page_end(&p);
    }
    check(bad_end == 0, "sever order: the opener's end stays severed, with no rule");
    check(window_reads == 0, "sever order: a window that took SEVER reads nothing of its copy");
}

// The window's writer held in a write when the SEVER reaches it, the
// opener's page not turning: the window does not drain (the opener reads
// its end to end-of-file once its page turns), and its writer is freed by
// that.
static void sever_held_case(void)
{
    Page p;
    page_init(&p, "opener");
    p.t = links_make(&p.env);
    links_open_ask_t ask = ask_for("https://b.test/", "");
    ask.context = "ctx";
    links_token_t token;
    check(links_open(p.t, &ask, &token) == LINKS_OPENED, "sever held: open");
    check(pump(&p, until_state, &token, false), "sever held: open link");
    Page *c = only_window(&p)->page;
    // The opener turns no more: its reader holds at its bound, the pipe
    // fills, and the window's writer is held, writing nothing for 300 ms
    // with its queue at FULL.
    bool held = false;
    uint64_t written = 0;
    int64_t still_since = now_us();
    int64_t by = now_us() + 20000000;
    while (!held && now_us() < by) {
        uint8_t *pack = malloc(65536);
        memset(pack, 7, 65536);
        bool full = links_post(c->t, links_parent(c->t), "https://b.test", "*", pack, 65536, NULL, 0) == LINKS_IS_FULL;
        if (full) {
            free(pack);
            nap_ms(5);
        }
        page_pass(c);
        links_info_t ci;
        links_info(c->t, 0, &ci);
        if (ci.out_records != written) {
            written = ci.out_records;
            still_since = now_us();
        }
        held = full && now_us() - still_since > 300000;
    }
    check(held, "sever held: the window's writer is held");
    unsigned reads = copy_reads(COPY_WINDOW);
    links_context_ended(p.t, "ctx");
    links_mirror_t m;
    by = now_us() + 5000000;
    do {
        page_pass(c);
        links_state(c->t, links_parent(c->t), &m);
        nap_ms(1);
    } while (!m.closed && now_us() < by);
    check(m.closed, "sever held: the window took the SEVER");
    for (int i = 0; i < 200; i++) {
        page_pass(c);
        nap_ms(1);
    }
    links_info_t ci;
    links_info(c->t, 0, &ci);
    if (ci.state != LINKS_ORPHANED || ci.end != LINKS_END_SEVERED)
        fprintf(stderr, "  sever held: the window's link is %d, ended %s\n", (int)ci.state, links_end_name(ci.end));
    check(ci.state == LINKS_ORPHANED && ci.end == LINKS_END_SEVERED, "sever held: the window's link is orphaned, severed");
    check(copy_reads(COPY_WINDOW) == reads, "sever held: the window reads nothing of its copy");
    // The opener turns again: it reads to end-of-file, which frees the
    // window's writer.
    Watch watch = {.token = token};
    check(pump(&p, until_gone_watching, &watch, true), "sever held: the opener's link ends");
    check(watch.last.end == LINKS_END_SEVERED && watch.last.rule == 0, "sever held: severed, with no rule");
    check(pump(&p, until_quiet, NULL, true), "sever held: every thread ends");
    check(copy_reads(COPY_WINDOW) == reads, "sever held: and still nothing");
    page_end(&p);
}

// A window started for a link filed under the window is not severed by a
// cluster (only frame-filed links carry one).
static void window_filed_case(void)
{
    Page p;
    page_init(&p, "opener");
    p.t = links_make(&p.env);
    links_open_ask_t ask = ask_for("https://b.test/", "");
    ask.cluster = "cl";
    links_token_t token;
    check(links_open(p.t, &ask, &token) == LINKS_OPENED, "window-filed: open");
    links_cluster_retired(p.t, "cl");
    check(state_of(p.t, token) == LINKS_ASKING, "window-filed: a cluster does not sever it");
    links_context_ended(p.t, NULL);
    check(state_of(p.t, token) == LINKS_ASKING, "window-filed: no context to end");
    check(close_now(&p, token) == LINKS_OK, "window-filed: closed");
    page_end(&p);
}

// ── Refusals, unlinked, the limit ────────────────────────────────────────

static void refusal_cases(void)
{
    Page p;
    page_init(&p, "opener");
    p.t = links_make(&p.env);
    links_token_t token;
    links_open_ask_t ask = ask_for("https://b.test/", "");
    ask.popups = LINKS_POPUPS_OFF;
    check(links_open(p.t, &ask, &token) == LINKS_REFUSED && token == LINKS_NO_TOKEN, "refusals: popups off");
    ask = ask_for("JavaScript:alert(1)", "");
    check(links_open(p.t, &ask, &token) == LINKS_REFUSED, "refusals: javascript:");
    char name[300];
    memset(name, 'n', sizeof(name));
    ask = ask_for("https://b.test/", "");
    ask.name = name;
    ask.name_length = 256;
    check(links_open(p.t, &ask, &token) == LINKS_REFUSED, "refusals: a name of 256");
    ask.name_length = 255;
    check(links_open(p.t, &ask, &token) == LINKS_OPENED, "refusals: a name of 255 opens");
    check(close_now(&p, token) == LINKS_OK, "refusals: closed");
    p.mode = SPAWN_FAIL;
    ask = ask_for("https://b.test/", "");
    check(links_open(p.t, &ask, &token) == LINKS_OPENED, "refusals: admitted");
    links_turn(p.t, page_now(&p));
    links_mirror_t m;
    links_state(p.t, token, &m);
    check(m.closed && info_of(p.t, token).state == LINKS_FREE, "refusals: a failed spawn reads closed, slot freed");
    links_counts_t counts;
    links_counts(p.t, &counts);
    check(counts.refused_popups == 1 && counts.refused_javascript == 1 && counts.refused_name == 1 && counts.spawn_failed == 1 &&
          counts.live == 0, "refusals: each counted");
    // A pipe that will not open, and a bell that will not ring.
    p.mode = SPAWN_FAKE;
    check(links_open(p.t, &ask, &token) == LINKS_OPENED, "refusals: admitted again");
    s_pipe_fail = 1;
    links_turn(p.t, page_now(&p));
    check(info_of(p.t, token).state == LINKS_FREE, "refusals: no pipe, no window");
    check(links_open(p.t, &ask, &token) == LINKS_OPENED, "refusals: and again");
    s_bell_fail = 1;
    links_turn(p.t, page_now(&p));
    check(info_of(p.t, token).state == LINKS_FREE && only_window(&p) == NULL, "refusals: no bell, no window");
    links_counts(p.t, &counts);
    check(counts.spawn_failed == 3, "refusals: each a failed start");
    page_end(&p);
}

static void unlinked_case(void)
{
    Page p;
    page_init(&p, "opener");
    p.t = links_make(&p.env);
    links_token_t token;
    links_open_ask_t ask = ask_for("https://b.test/x", "");
    ask.noopener = ask.noreferrer = true;
    check(links_open(p.t, &ask, &token) == LINKS_UNLINKED && token == LINKS_NO_TOKEN, "unlinked: started with no token");
    Window *w = only_window(&p);
    check(w && w->page && w->page->start.ok && (w->page->start.hello.bits & OWL_HELLO_NOOPENER) &&
          !w->page->start.has_state && w->page->start.navigate.from.length == 0 &&
          w->page->start.navigate.referrer_policy == 6,
          "unlinked: HELLO and NAVIGATE, no STATE, from empty under noreferrer, the ask's policy with it");
    check(table_empty(p.t), "unlinked: no slot");
    links_counts_t counts;
    links_counts(p.t, &counts);
    check(counts.unlinked == 1 && counts.live == 1, "unlinked: a process row");
    check(env_reap(&p) == w->pid && links_reaped(p.t, w->pid), "unlinked: reaped by its row");
    links_counts(p.t, &counts);
    check(counts.live == 0, "unlinked: the row is free");
    check(!links_reaped(p.t, 4242), "unlinked: a stranger's pid is not a row");
    p.mode = SPAWN_FAIL;
    check(links_open(p.t, &ask, &token) == LINKS_REFUSED, "unlinked: a failed spawn");
    page_end(&p);
}

static links_counts_t counts_now(const links_t *t)
{
    links_counts_t c;
    links_counts(t, &c);
    return c;
}

// ── A form's POST ────────────────────────────────────────────────────

// Whether a window's start carries exactly the POST `sent`, or with NULL a
// GET's nothing.
static bool start_carries(const Page *c, const links_sent_t *sent)
{
    if (!c || !c->start.ok) return false;
    const owl_navigate_t *n = &c->start.navigate;
    if (!sent) return !(n->bits & (OWL_NAVIGATE_POST | OWL_NAVIGATE_DOWNGRADE)) &&
                      n->type.length == 0 && n->body.length == 0;
    return (n->bits & OWL_NAVIGATE_POST) && !(n->bits & OWL_NAVIGATE_DOWNGRADE) == !sent->downgrade &&
           n->type.length == strlen(sent->type) && memcmp(n->type.bytes, sent->type, n->type.length) == 0 &&
           n->body.length == sent->body_length && memcmp(n->body.bytes, sent->body, n->body.length) == 0;
}

static bool navigate_carried(const Page *c, const links_sent_t *sent)
{
    return (c->navigate_bits & OWL_NAVIGATE_POST) && strcmp(c->navigate_type, sent->type) == 0 &&
           c->navigate_body_length == sent->body_length &&
           memcmp(c->navigate_body, sent->body, sent->body_length) == 0;
}

static void posted_cases(void)
{
    static const uint8_t kBody[] = "name=x\0y&next=\r\n";
    links_sent_t sent = {.type = "multipart/form-data; boundary=b", .body = kBody, .body_length = sizeof(kBody),
                         .downgrade = true};
    links_sent_t second = {.type = "text/plain", .body = (const uint8_t *)"z", .body_length = 1};
    Page p;
    page_init(&p, "opener");
    p.t = links_make(&p.env);
    links_token_t token, found;
    links_open_ask_t ask = ask_for("https://b.test/act", "w");
    ask.sent = &sent;
    check(links_open(p.t, &ask, &token) == LINKS_OPENED, "posted: opened");
    check(pump(&p, until_state, &token, false), "posted: the link opens");
    Page *c = only_window(&p) ? only_window(&p)->page : NULL;
    check(start_carries(c, &sent), "posted: the start carries the method, the type and the body whole");
    // Found by its name: the POST goes to it, and a GET after it carries none of it.
    unsigned one = 1, two = 2;
    ask.sent = &second;
    check(links_open(p.t, &ask, &found) == LINKS_FOUND && found == token, "posted: the name finds it");
    check(c && pump(&p, until_child_navigated, &one, false) && navigate_carried(c, &second) &&
              !(c->navigate_bits & OWL_NAVIGATE_DOWNGRADE) && c->navigate_policy == ask.from_policy,
          "posted: and it is sent the second POST, under the ask's own policy");
    ask.sent = NULL;
    check(links_open(p.t, &ask, &found) == LINKS_FOUND, "posted: found again by a GET");
    check(c && pump(&p, until_child_navigated, &two, false) && c->navigates == 2 &&
              !(c->navigate_bits & (OWL_NAVIGATE_POST | OWL_NAVIGATE_DOWNGRADE)) &&
              c->navigate_type[0] == 0 && c->navigate_body_length == 0, "posted: which carries nothing");
    // A body or a type past owl's bound: nothing is sent, the refusal counted.
    static uint8_t large[OWL_BODY_MAX + 1];
    memset(large, 'L', sizeof(large));
    links_sent_t over = {.type = "text/plain", .body = large, .body_length = sizeof(large)};
    links_counts_t was = counts_now(p.t);
    ask.sent = &over;
    check(links_open(p.t, &ask, &found) == LINKS_REFUSED && counts_now(p.t).refused_full == was.refused_full + 1,
          "posted: a body past the bound is not sent to a window");
    ask.name = "";
    ask.name_length = 0;
    check(links_open(p.t, &ask, &found) == LINKS_REFUSED && counts_now(p.t).opened == was.opened &&
              counts_now(p.t).live == was.live, "posted: nor does it open one");
    over.body_length = ((size_t)1 << 32) + 1;
    check(links_open(p.t, &ask, &found) == LINKS_REFUSED, "posted: a length past 32 bits is not read as a short one");
    page_end(&p);
}

// While a question holds the window, the start bytes hold the body: a later
// ask of the name replaces it whole, and an unlinked window's waits too.
static void posted_question_cases(void)
{
    static uint8_t large[OWL_BODY_MAX];
    memset(large, 'q', sizeof(large));
    links_sent_t sent = {.type = "text/plain", .body = large, .body_length = sizeof(large)};
    links_sent_t second = {.type = "a/b", .body = (const uint8_t *)"12", .body_length = 2};
    const links_sent_t *const kNext[] = {NULL, &second, &sent};
    for (size_t i = 0; i < sizeof(kNext) / sizeof(kNext[0]); i++) {
        Page p;
        page_init(&p, "opener");
        p.t = links_make(&p.env);
        links_token_t token, found;
        links_open_ask_t ask = ask_for("https://b.test/act", "w");
        ask.popups = LINKS_POPUPS_ASK;
        ask.sent = i == 2 ? NULL : &sent;
        check(links_open(p.t, &ask, &token) == LINKS_ASKED, "posted question: asked");
        ask.sent = kNext[i];
        ask.from = "";
        ask.from_policy = 1;
        check(links_open(p.t, &ask, &found) == LINKS_FOUND && found == token, "posted question: asked again by its name");
        check(links_answer(p.t, token, LINKS_SAY_YES) == LINKS_ANSWER_STARTING, "posted question: Yes");
        check(pump(&p, until_state, &token, false), "posted question: it opens");
        const Page *c = only_window(&p) ? only_window(&p)->page : NULL;
        check(start_carries(c, kNext[i]), "posted question: with what was asked last and nothing of the first");
        check(c && c->start.navigate.from.length == 0 && c->start.navigate.referrer_policy == 1,
              "posted question: and names whom the last does");
        page_end(&p);
    }
    Page p;
    page_init(&p, "opener");
    p.t = links_make(&p.env);
    links_token_t token;
    links_open_ask_t ask = ask_for("https://b.test/act", "");
    ask.popups = LINKS_POPUPS_ASK;
    ask.noopener = true;
    ask.sent = &sent;
    check(links_open(p.t, &ask, &token) == LINKS_ASKED_UNLINKED, "posted question: a window with no link");
    check(links_answer(p.t, token, LINKS_SAY_NO) == LINKS_ANSWER_CLOSED && only_window(&p) == NULL &&
              table_empty(p.t), "posted question: No starts nothing and frees what held the body");
    check(links_open(p.t, &ask, &token) == LINKS_ASKED_UNLINKED &&
              links_answer(p.t, token, LINKS_SAY_YES) == LINKS_ANSWER_STARTED, "posted question: Yes to another");
    check(start_carries(only_window(&p) ? only_window(&p)->page : NULL, &sent), "posted question: carries its body");
    page_end(&p);
}

// The largest start there is, with every field at its bound, goes into the
// empty pipe before the window runs.
static void posted_largest_case(void)
{
    static char address[OWL_ADDRESS_MAX + 1], origin[OWL_ORIGIN_MAX + 1], name[OWL_NAME_MAX + 1];
    static char type[OWL_CONTENT_TYPE_MAX + 1];
    static uint8_t body[OWL_BODY_MAX];
    memset(address, 'a', OWL_ADDRESS_MAX);
    memset(origin, 'o', OWL_ORIGIN_MAX);
    memset(name, 'n', OWL_NAME_MAX);
    memset(type, 't', OWL_CONTENT_TYPE_MAX);
    links_sent_t sent = {.type = type, .body = body, .body_length = sizeof(body)};
    Page p;
    page_init(&p, "opener");
    p.t = links_make(&p.env);
    links_open_ask_t ask = ask_for(address, name);
    ask.document_address = ask.from = address;
    ask.document_origin = origin;
    ask.sent = &sent;
    links_token_t token;
    check(links_open(p.t, &ask, &token) == LINKS_OPENED && pump(&p, until_state, &token, false), "posted largest: opens");
    check(start_carries(only_window(&p) ? only_window(&p)->page : NULL, &sent), "posted largest: read whole");
    page_end(&p);
}

// ── Questions (WINDOW_OPEN.md § 4, the person's answer) ───────────────

// Admission's order: who is asked, who is not, and who is refused.
static void admission_cases(void)
{
    Page p;
    page_init(&p, "opener");
    p.mode = SPAWN_FAKE;
    p.t = links_make(&p.env);
    links_token_t token, other;
    links_open_ask_t ask = ask_for("https://b.test/", "");
    ask.popups = LINKS_POPUPS_ASK;
    unsigned rings = p.rings;
    check(links_open(p.t, &ask, &token) == LINKS_ASKED && token != LINKS_NO_TOKEN && p.rings == rings,
          "admission: ask asks, and rings nothing");
    check(links_asking(p.t, token) && info_of(p.t, token).question && !info_of(p.t, token).unlinked,
          "admission: the slot holds the question");
    links_turn(p.t, page_now(&p));
    links_turn(p.t, page_now(&p));
    check(only_window(&p) == NULL && state_of(p.t, token) == LINKS_ASKING, "admission: nothing starts while asked");
    uint32_t lane;
    check(links_lane(p.t, token, &lane) == LINKS_IS_CLOSED, "admission: a question gives no lane");
    links_mirror_t m;
    links_state(p.t, token, &m);
    check(!m.closed, "admission: the handle is not closed while asked");
    // Another ask that would raise a question, while one is up.
    ask.question_up = true;
    check(links_open(p.t, &ask, &other) == LINKS_REFUSED && other == LINKS_NO_TOKEN, "admission: busy under ask");
    ask.popups = LINKS_POPUPS_ALLOW;
    ask.touched = false;
    check(links_open(p.t, &ask, &other) == LINKS_REFUSED, "admission: busy under allow, untouched");
    check(counts_now(p.t).refused_busy == 2, "admission: each busy refusal counted");
    // Not asked, so not busy: a touched page under allow, and a press.
    ask.touched = true;
    check(links_open(p.t, &ask, &other) == LINKS_OPENED, "admission: allow, touched, opens with a question up");
    check(close_now(&p, other) == LINKS_OK, "admission: closed");
    ask.popups = LINKS_POPUPS_ASK;
    ask.touched = false;
    ask.pressed = true;
    ask.activation = false;
    check(links_open(p.t, &ask, &other) == LINKS_OPENED, "admission: a press opens under ask, a question up");
    check(close_now(&p, other) == LINKS_OK, "admission: closed again");
    ask.question_up = false;
    ask.pressed = false;
    // allow asks an untouched page and opens a touched one.
    ask.popups = LINKS_POPUPS_ALLOW;
    check(links_open(p.t, &ask, &other) == LINKS_ASKED, "admission: allow asks an untouched page");
    check(links_answer(p.t, other, LINKS_SAY_WITHDRAW) == LINKS_ANSWER_CLOSED, "admission: withdrawn");
    // After a No: refused without transient activation, whatever the
    // setting; asked with it; opened by a press.
    ask.said_no = true;
    ask.touched = true;
    check(links_open(p.t, &ask, &other) == LINKS_REFUSED, "admission: after No, allow and touched, refused");
    ask.popups = LINKS_POPUPS_ASK;
    check(links_open(p.t, &ask, &other) == LINKS_REFUSED, "admission: after No, ask, refused");
    ask.noopener = true;
    check(links_open(p.t, &ask, &other) == LINKS_REFUSED, "admission: after No, unlinked, refused");
    ask.noopener = false;
    check(counts_now(p.t).refused_after_no == 3, "admission: each after-No refusal counted");
    ask.activation = true;
    check(links_open(p.t, &ask, &other) == LINKS_ASKED, "admission: after No, transient activation asks");
    check(links_answer(p.t, other, LINKS_SAY_WITHDRAW) == LINKS_ANSWER_CLOSED, "admission: withdrawn again");
    ask.activation = false;
    ask.pressed = true;
    check(links_open(p.t, &ask, &other) == LINKS_OPENED, "admission: after No, a press opens");
    check(close_now(&p, other) == LINKS_OK, "admission: closed a third time");
    // off refuses a press too: yonder reads a pressed link in place itself.
    ask.popups = LINKS_POPUPS_OFF;
    check(links_open(p.t, &ask, &other) == LINKS_REFUSED && counts_now(p.t).refused_popups == 1,
          "admission: off refuses");
    links_counts_t c = counts_now(p.t);
    check(c.asked == 3 && c.withdrawn == 2 && c.answered_yes == 0 && c.answered_no == 0,
          "admission: questions counted");
    check(links_answer(p.t, token, LINKS_SAY_NO) == LINKS_ANSWER_CLOSED, "admission: the first answered No");
    page_end(&p);
}

// A linked question: Yes starts it at the next turn, watching the jar only
// from then; No and every way a slot ends withdraw it.
static void question_linked_cases(void)
{
    Page p;
    page_init(&p, "opener");
    p.t = links_make(&p.env);
    jar_set(&p, "sid=1");
    links_token_t token, found;
    links_open_ask_t ask = ask_for("https://b.test/", "w");
    ask.popups = LINKS_POPUPS_ASK;
    check(links_open(p.t, &ask, &token) == LINKS_ASKED, "question: asked");
    links_turn(p.t, page_now(&p));
    check(p.jar->watches == 0 && !p.jar->watching, "question: the jar is not watched while asked");
    // The name finds it while asked; a new address is the start's.
    links_open_ask_t again = ask_for("https://b.test/again", "w");
    again.popups = LINKS_POPUPS_ASK;
    check(links_open(p.t, &again, &found) == LINKS_FOUND && found == token, "question: found by its name");
    // A post made while the question is up waits behind the start.
    check(links_post(p.t, token, "https://a.test", "*", pack_of("asked"), 5, NULL, 0) == LINKS_OK,
          "question: a post while asked is queued");
    // No thread of the link's runs yet, so each ring counted is the page's.
    unsigned rings = p.rings;
    check(links_answer(p.t, token, LINKS_SAY_YES) == LINKS_ANSWER_STARTING && !links_asking(p.t, token),
          "question: Yes starts it");
    check(p.rings == rings + 1, "question: Yes rings the page, whose turn is the start");
    check(links_answer(p.t, token, LINKS_SAY_YES) == LINKS_ANSWER_NONE, "question: answered once");
    check(only_window(&p) == NULL, "question: nothing spawned before the turn");
    links_turn(p.t, page_now(&p));
    check(p.jar->watches == 1 && p.jar->watching, "question: the jar watched from the start");
    Window *w = only_window(&p);
    Page *c = w ? w->page : NULL;
    check(c && c->t && (c->start.hello.bits & OWL_HELLO_JAR) && c->start.hello.width == 480 &&
              c->start.hello.name.length == 1 && c->start.has_state,
          "question: HELLO put again with the jar's bit, the rest kept");
    if (c && c->t) {
        char address[OWL_ADDRESS_MAX + 1];
        span_copy(address, c->start.navigate.address);
        check(strcmp(address, "https://b.test/again") == 0, "question: the start's address is the found one's");
    }
    check(pump(&p, until_state, &token, false), "question: open after Yes");
    unsigned one = 1;
    check(c && (pump(&p, until_messages, &one, false) || c->messages == 1) && c->messages == 1 &&
              c->last_pack_length == 5 && memcmp(c->last_pack, "asked", 5) == 0,
          "question: the post made while asked arrives after Yes");
    check(close_now(&p, token) == LINKS_OK, "question: closed");
    check(pump(&p, until_slot_free, &token, false), "question: gone");
    links_counts_t c0 = counts_now(p.t);
    check(c0.asked == 1 && c0.answered_yes == 1 && c0.opened == 1 && c0.withdrawn == 0, "question: Yes counted");
    // No.
    check(links_open(p.t, &ask, &token) == LINKS_ASKED, "question: asked again");
    check(links_answer(p.t, token, LINKS_SAY_NO) == LINKS_ANSWER_CLOSED, "question: No");
    links_mirror_t m;
    links_state(p.t, token, &m);
    check(m.closed && state_of(p.t, token) == LINKS_FREE && !links_asking(p.t, token),
          "question: No reads closed, slot freed");
    check(counts_now(p.t).answered_no == 1 && counts_now(p.t).withdrawn == 0, "question: No counted, not withdrawn");
    check(links_answer(p.t, token, LINKS_SAY_NO) == LINKS_ANSWER_NONE, "question: no second No");
    // w.close() while asked.
    check(links_open(p.t, &ask, &token) == LINKS_ASKED, "question: asked a third time");
    check(close_now(&p, token) == LINKS_OK && !links_asking(p.t, token), "question: closed while asked");
    check(counts_now(p.t).withdrawn == 1, "question: a close withdraws");
    // The asking frame ends, its cluster retires, the policy switches, the
    // window leaves.
    links_open_ask_t framed = ask;
    framed.context = "frame";
    framed.cluster = "cl";
    check(links_open(p.t, &framed, &token) == LINKS_ASKED, "question: a frame asks");
    links_context_ended(p.t, "frame");
    check(!links_asking(p.t, token) && counts_now(p.t).withdrawn == 2, "question: its frame ended withdraws");
    check(links_open(p.t, &framed, &token) == LINKS_ASKED, "question: a frame asks again");
    links_cluster_retired(p.t, "cl");
    check(!links_asking(p.t, token) && counts_now(p.t).withdrawn == 3, "question: its cluster retired withdraws");
    check(links_open(p.t, &ask, &token) == LINKS_ASKED, "question: asked under a policy");
    links_policy_sever(p.t);
    check(!links_asking(p.t, token) && counts_now(p.t).withdrawn == 4, "question: a policy switch withdraws");
    check(links_open(p.t, &ask, &token) == LINKS_ASKED, "question: asked before leaving");
    // Spawn fails after Yes.
    links_token_t failing;
    links_open_ask_t second = ask_for("https://b.test/2", "");
    second.popups = LINKS_POPUPS_ALLOW;
    second.touched = false;
    check(links_open(p.t, &second, &failing) == LINKS_ASKED, "question: allow asks untouched");
    p.mode = SPAWN_FAIL;
    check(links_answer(p.t, failing, LINKS_SAY_YES) == LINKS_ANSWER_STARTING, "question: Yes before a failing spawn");
    links_turn(p.t, page_now(&p));
    links_state(p.t, failing, &m);
    check(m.closed && counts_now(p.t).spawn_failed == 1, "question: a failed spawn after Yes reads closed");
    p.mode = SPAWN_REAL;
    links_leave(p.t);
    check(!links_asking(p.t, token) && counts_now(p.t).withdrawn == 5, "question: leaving withdraws");
    page_end(&p);
}

// An unlinked question: its start bytes wait in a slot that no page holds,
// and Yes spawns it then and frees the slot.
static void question_unlinked_cases(void)
{
    Page p;
    page_init(&p, "opener");
    p.t = links_make(&p.env);
    links_token_t token, other;
    links_open_ask_t ask = ask_for("https://b.test/u", "n");
    ask.popups = LINKS_POPUPS_ASK;
    ask.noopener = ask.noreferrer = true;
    check(links_open(p.t, &ask, &token) == LINKS_ASKED_UNLINKED && token != LINKS_NO_TOKEN,
          "unlinked question: asked, a token for the question");
    check(info_of(p.t, token).unlinked && info_of(p.t, token).question, "unlinked question: held in a slot");
    links_turn(p.t, page_now(&p));
    check(only_window(&p) == NULL, "unlinked question: nothing spawned while asked");
    // Its name is not a window's to find.
    links_open_ask_t named = ask_for("https://b.test/", "n");
    check(links_open(p.t, &named, &other) == LINKS_OPENED && other != token, "unlinked question: not found by name");
    check(close_now(&p, other) == LINKS_OK, "unlinked question: the named one closed");
    check(links_answer(p.t, token, LINKS_SAY_YES) == LINKS_ANSWER_STARTED && state_of(p.t, token) == LINKS_FREE,
          "unlinked question: Yes started it, slot freed");
    Window *w = only_window(&p);
    check(w && w->page && w->page->start.ok && (w->page->start.hello.bits & OWL_HELLO_NOOPENER) &&
              !(w->page->start.hello.bits & OWL_HELLO_JAR) && !w->page->start.has_state &&
              w->page->start.navigate.from.length == 0,
          "unlinked question: HELLO and NAVIGATE, no STATE, no jar");
    links_counts_t c = counts_now(p.t);
    check(c.unlinked == 1 && c.answered_yes == 1 && c.asked == 1 && c.opened == 1, "unlinked question: counted");
    check(links_open(p.t, &ask, &token) == LINKS_ASKED_UNLINKED, "unlinked question: asked again");
    check(links_answer(p.t, token, LINKS_SAY_NO) == LINKS_ANSWER_CLOSED && state_of(p.t, token) == LINKS_FREE,
          "unlinked question: No frees it");
    check(links_open(p.t, &ask, &token) == LINKS_ASKED_UNLINKED, "unlinked question: asked a third time");
    p.mode = SPAWN_FAIL;
    check(links_answer(p.t, token, LINKS_SAY_YES) == LINKS_ANSWER_FAILED && state_of(p.t, token) == LINKS_FREE,
          "unlinked question: a failed spawn after Yes");
    c = counts_now(p.t);
    check(c.spawn_failed == 1 && c.unlinked == 1 && c.answered_yes == 2 && c.answered_no == 1,
          "unlinked question: the failure counted");
    page_end(&p);
}

// A question holds its place against the limit, linked or not.
static void question_limit_case(void)
{
    Page p;
    page_init(&p, "opener");
    p.mode = SPAWN_FAKE;
    p.t = links_make(&p.env);
    links_token_t tokens[8], token;
    links_open_ask_t ask = ask_for("https://b.test/", "");
    ask.popups = LINKS_POPUPS_ASK;
    for (int i = 0; i < 8; i++) {
        ask.noopener = i % 2 == 1;
        check(links_open(p.t, &ask, &tokens[i]) == (ask.noopener ? LINKS_ASKED_UNLINKED : LINKS_ASKED),
              "question limit: eight asked");
    }
    ask.pressed = true;
    check(links_open(p.t, &ask, &token) == LINKS_REFUSED && counts_now(p.t).refused_limit == 1,
          "question limit: a ninth refused, a press too");
    for (int i = 0; i < 8; i++) links_answer(p.t, tokens[i], LINKS_SAY_NO);
    check(table_empty(p.t), "question limit: every No frees its slot");
    page_end(&p);
}

static bool until_closed_all(Page *p, void *arg)
{
    links_token_t *tokens = arg;
    for (int i = 0; i < 8; i++)
        if (info_of(p->t, tokens[i]).token == tokens[i]) return false;
    return true;
}

static void limit_case(void)
{
    Page p;
    page_init(&p, "opener");
    p.mode = SPAWN_FAKE;
    p.env.hello_ms = 60000;
    p.t = links_make(&p.env);
    links_token_t tokens[8], token;
    links_open_ask_t ask = ask_for("https://b.test/", "");
    for (int i = 0; i < 8; i++) check(links_open(p.t, &ask, &tokens[i]) == LINKS_OPENED, "limit: eight open");
    check(links_open(p.t, &ask, &token) == LINKS_REFUSED, "limit: the ninth, while eight ask, is refused");
    ask.noopener = true;
    check(links_open(p.t, &ask, &token) == LINKS_REFUSED, "limit: an unlinked ninth, while eight ask, is refused");
    ask.noopener = false;
    links_turn(p.t, page_now(&p));
    check(links_open(p.t, &ask, &token) == LINKS_REFUSED, "limit: the ninth, with eight running, is refused");
    // Unlinked counts the same.
    ask.noopener = true;
    check(links_open(p.t, &ask, &token) == LINKS_REFUSED, "limit: an unlinked ninth too");
    ask.noopener = false;
    // Each window says HELLO, is closed, and exits.
    for (int i = 0; i < MAX_WINDOWS; i++) {
        Window *w = &p.windows[i];
        if (!w->used) continue;
        uint8_t hello[512];
        fake_write(w, hello, fake_hello(hello, OWL_ROLE_OPENED, OWL_VERSION));
    }
    for (int i = 0; i < 8; i++) check(pump(&p, until_state, &tokens[i], false), "limit: each opens");
    for (int i = 0; i < 8; i++) check(close_now(&p, tokens[i]) == LINKS_OK, "limit: each closed");
    for (int i = 0; i < 50; i++) {
        links_turn(p.t, page_now(&p));
        nap_ms(2);
    }
    for (int i = 0; i < MAX_WINDOWS; i++) {
        Window *w = &p.windows[i];
        if (!w->used) continue;
        uint8_t closing[12];
        fake_write(w, closing, owl_put_empty(closing, sizeof(closing), OWL_CLOSING));
        window_close_ends(w);
        w->exited = true;
    }
    check(pump(&p, until_closed_all, tokens, false), "limit: all eight end");
    check(p.kills == 0, "limit: no kill");
    links_counts_t counts;
    links_counts(p.t, &counts);
    check(counts.live == 8, "limit: eight rows until reaped");
    check(info_of(p.t, tokens[0]).state == LINKS_FREE, "limit: slot 1 free");
    // A child of the page's that is no window of the table's.
    p.windows[MAX_WINDOWS - 1] = (Window){.used = true, .pid = 999, .in = -1, .out = -1, .err = -1, .exited = true};
    check(links_open(p.t, &ask, &token) == LINKS_OPENED, "limit: the ninth, after the reaps, opens");
    links_counts(p.t, &counts);
    check(counts.live == 0 && p.reaped_others == 1, "limit: the open reaped all eight and handed on the stranger");
    check((token & 15) == (tokens[0] & 15) && token >> 4 == (tokens[0] >> 4) + 1,
          "limit: the ninth takes slot 1 with the next generation");
    links_mirror_t m;
    links_state(p.t, tokens[0], &m);
    uint8_t *pack = pack_of("old");
    check(m.closed && links_post(p.t, tokens[0], "https://a.test", "*", pack, 3, NULL, 0) == LINKS_IS_CLOSED &&
          links_focus(p.t, tokens[0]) == LINKS_IS_CLOSED && close_now(&p, tokens[0]) == LINKS_IS_CLOSED,
          "limit: the old token is closed while its slot holds the new link");
    free(pack);
    links_state(p.t, token, &m);
    check(!m.closed, "limit: the new token is live");
    check(close_now(&p, token) == LINKS_OK, "limit: closed");
    page_end(&p);
}

// ── Broken records ───────────────────────────────────────────────────────

typedef struct {
    const char *what;
    uint8_t bytes[600];
    size_t length;
    bool hello_first;
    uint32_t rule;
} Breaking;

static size_t put_header(uint8_t *out, uint8_t type, uint32_t length)
{
    memcpy(out, "OWL1", 4);
    out[4] = type;
    out[5] = out[6] = out[7] = 0;
    out[8] = (uint8_t)length;
    out[9] = (uint8_t)(length >> 8);
    out[10] = (uint8_t)(length >> 16);
    out[11] = (uint8_t)(length >> 24);
    return 12;
}

// Each owl rule and each link rule, sent to an opener by its window: the
// link ends broken with that rule, and the window is not killed for it.
static void broken_cases(void)
{
    Breaking cases[24];
    size_t count = 0;
    uint8_t *b;
    Breaking *k;
#define ADD(name, first, r) (k = &cases[count++], *k = (Breaking){.what = name, .hello_first = first, .rule = r}, b = k->bytes)
    ADD("bad magic", true, OWL_BAD_MAGIC);
    k->length = put_header(b, OWL_FOCUS, 0);
    b[0] = 'X';
    ADD("unknown type", true, OWL_UNKNOWN_TYPE);
    k->length = put_header(b, OWL_PORT_CLOSE + 1, 0);
    ADD("header flags", true, OWL_HEADER_FLAGS);
    k->length = put_header(b, OWL_FOCUS, 0);
    b[5] = 1;
    ADD("reserved", true, OWL_RESERVED);
    k->length = put_header(b, OWL_FOCUS, 0);
    b[7] = 1;
    ADD("too long", true, OWL_TOO_LONG);
    k->length = put_header(b, OWL_SEVER, 2);
    ADD("short", true, OWL_SHORT);
    // A STATE whose address length runs past its three bytes.
    k->length = put_header(b, OWL_STATE, 3);
    memcpy(b + 12, "\x05\x00\x00", 3);
    k->length += 3;
    ADD("field long", true, OWL_FIELD_LONG);
    k->length = put_header(b, OWL_STATE, 8);
    memcpy(b + 12, "\x00\x20\x00\x00\x01\x00\x00\x00", 8);
    k->length += 8;
    ADD("empty", true, OWL_EMPTY);
    k->length = put_header(b, OWL_STATE, 9);
    memcpy(b + 12, "\x00\x00\x00\x00\x01\x00\x00\x00o", 9);
    k->length += 9;
    ADD("nul", true, OWL_NUL);
    k->length = put_header(b, OWL_STATE, 10);
    memcpy(b + 12, "\x01\x00\x00\x00\x00\x01\x00\x00\x00o", 10);
    k->length += 10;
    ADD("bad bits", true, OWL_BAD_BITS);
    {
        owl_navigate_t n = {.address = {(const uint8_t *)"a", 1}, .initiator = {(const uint8_t *)"o", 1}};
        k->length = owl_put_navigate(b, 600, &n);
        b[12] = 0x80;
    }
    ADD("bad value", true, OWL_BAD_VALUE);
    k->length = put_header(b, OWL_SEVER, 1);
    b[12] = 7;
    k->length = 13;
    ADD("trailing", true, OWL_TRAILING);
    {
        // A STATE with a byte after its last field.
        owl_state_t s = {{(const uint8_t *)"a", 1}, {(const uint8_t *)"o", 1}};
        k->length = owl_put_state(b, 600, &s);
        b[8]++;
        b[k->length++] = 0;
    }
    ADD("hello not first", false, LINKS_RULE_HELLO_NOT_FIRST);
    k->length = owl_put_empty(b, 600, OWL_FOCUS);
    ADD("hello again", true, LINKS_RULE_HELLO_AGAIN);
    k->length = fake_hello(b, OWL_ROLE_OPENED, OWL_VERSION);
    ADD("version", false, LINKS_RULE_VERSION);
    k->length = fake_hello(b, OWL_ROLE_OPENED, OWL_VERSION + 1);
    ADD("role", false, LINKS_RULE_ROLE);
    k->length = fake_hello(b, OWL_ROLE_OPENER, OWL_VERSION);
    ADD("direction", true, LINKS_RULE_DIRECTION);
    k->length = owl_put_empty(b, 600, OWL_CLOSE);
    ADD("javascript", true, LINKS_RULE_JAVASCRIPT);
    {
        owl_navigate_t n = {.address = {(const uint8_t *)"JAVASCRIPT:x", 12}, .initiator = {(const uint8_t *)"o", 1}};
        k->length = owl_put_navigate(b, 600, &n);
    }
    ADD("policy", true, LINKS_RULE_POLICY);
    {
        owl_navigate_t n = {.opener_policy = 1, .address = {(const uint8_t *)"https://b.test/", 15},
                            .initiator = {(const uint8_t *)"o", 1}};
        k->length = owl_put_navigate(b, 600, &n);
    }
    ADD("jar changes", true, LINKS_RULE_JAR);
    k->length = owl_put_jar_head(b, 600, 0, 4);
    memcpy(b + k->length, "\x02\x00!x", 4);
    k->length += 4;
#undef ADD
    for (size_t i = 0; i < count; i++) {
        Page p;
        page_init(&p, "opener");
        p.mode = SPAWN_FAKE;
        p.t = links_make(&p.env);
        links_token_t token;
        links_open_ask_t ask = ask_for("https://b.test/", "");
        check(links_open(p.t, &ask, &token) == LINKS_OPENED, "broken: open");
        links_turn(p.t, page_now(&p));
        Window *w = only_window(&p);
        if (cases[i].hello_first) {
            uint8_t hello[512];
            fake_write(w, hello, fake_hello(hello, OWL_ROLE_OPENED, OWL_VERSION));
        }
        fake_write(w, cases[i].bytes, cases[i].length);
        bool ended = pump(&p, until_ended, &token, false);
        links_info_t info = info_of(p.t, token);
        if (!(ended && info.end == LINKS_END_BROKEN && info.rule == cases[i].rule))
            fprintf(stderr, "  %s: end %s rule %s\n", cases[i].what, links_end_name(info.end), links_rule_name(info.rule));
        check(ended && info.end == LINKS_END_BROKEN && info.rule == cases[i].rule && info.state == LINKS_CLOSED,
              "broken: the link is CLOSED with the rule");
        check((info.jar_refused == 1) == (cases[i].rule == LINKS_RULE_JAR) && info.jar_heard_records == 0 &&
                  p.jar->n == 0,
              "broken: a JAR breaking the format is refused whole, nothing applied");
        links_mirror_t m;
        links_state(p.t, token, &m);
        check(m.closed, "broken: and reads closed");
        // The window reads our end-of-file and may live on, orphaned: it is
        // not killed, and its row waits for a reap.
        check(pump(&p, until_slot_free, &token, false), "broken: the threads end");
        links_counts_t counts;
        links_counts(p.t, &counts);
        check(p.kills == 0 && !links_exit_owed(p.t) && counts.live == 1, "broken: no kill, and the row stays");
        check((counts.other_version == 1) == (cases[i].rule == LINKS_RULE_VERSION),
              "broken: a HELLO of another version is counted as one");
        window_close_ends(w);
        w->exited = true;
        check(env_reap(&p) == w->pid && links_reaped(p.t, w->pid), "broken: reaped when it goes");
        page_end(&p);
    }
}

// The same at an opened window: its parent link ORPHANED with the rule.
static bool until_parent_ended(Page *p, void *arg)
{
    (void)arg;
    links_info_t info;
    links_info(p->t, 0, &info);
    return info.state == LINKS_FREE || info.end != LINKS_END_NONE;
}

typedef struct {
    int down[2], up[2];
    uint8_t hello_bits;        // a linked start's HELLO bits, set before opened_make
    Page page;
} Opened;

// An opened window made by hand: the start written into `down`, the table
// on the child's ends, the opener's ends kept by the test.
static bool opened_make(Opened *o, bool linked)
{
    page_init(&o->page, "opened");
    if (pipe2(o->down, O_CLOEXEC) || pipe2(o->up, O_CLOEXEC)) return false;
    uint8_t start[OWL_START_MAX];
    owl_hello_t h = {.version = OWL_VERSION, .role = OWL_ROLE_OPENER, .bits = linked ? o->hello_bits : OWL_HELLO_NOOPENER, .cookies = 2,
                     .width = -1, .height = -1, .name = {(const uint8_t *)"w", 1}};
    size_t n = owl_put_hello(start, sizeof(start), &h);
    if (linked) {
        owl_state_t s = {{(const uint8_t *)"https://a.test/", 15}, {(const uint8_t *)"https://a.test", 14}};
        n += owl_put_state(start + n, sizeof(start) - n, &s);
    }
    owl_navigate_t nv = {.address = {(const uint8_t *)"https://b.test/", 15}, .initiator = {(const uint8_t *)"https://a.test", 14}};
    n += owl_put_navigate(start + n, sizeof(start) - n, &nv);
    // A record past the start, already in the pipe: the parent link's.
    n += owl_put_empty(start + n, sizeof(start) - n, OWL_FOCUS);
    check(write(o->down[1], start, n) == (ssize_t)n, "opened: the start written");
    links_start_read(o->down[0], &o->page.start);
    if (!o->page.start.ok) return false;
    // The window's own copy of its outgoing pipe; the test keeps up[0] as
    // the opener's end. down[0], up[1] and the copy are the table's.
    int copy = dup(o->up[0]);
    mark_copy(copy, COPY_WINDOW);
    o->page.t = links_make_opened(&o->page.env, &o->page.start, o->down[0], o->up[1], copy);
    return o->page.t != NULL;
}

static bool opened_until(Opened *o, bool (*until)(Page *, void *), void *arg)
{
    int64_t by = now_us() + 5000000;
    while (now_us() < by) {
        page_pass(&o->page);
        if (until(&o->page, arg)) return true;
        nap_ms(1);
    }
    return false;
}

static bool until_page_focused(Page *p, void *arg)
{
    (void)arg;
    return p->focuses == 1;
}

static void opened_cases(void)
{
    static const struct {
        const char *what;
        uint8_t type;
        uint32_t rule;
    } rules[] = {
        {"closing to an opened window", OWL_CLOSING, LINKS_RULE_DIRECTION},
        {"a second hello", OWL_HELLO, LINKS_RULE_HELLO_AGAIN},
    };
    for (size_t i = 0; i < sizeof(rules) / sizeof(rules[0]); i++) {
        Opened *o = calloc(1, sizeof(*o));
        check(opened_make(o, true), "opened: made");
        check(opened_until(o, until_page_focused, NULL), "opened: a record past the start is the link's");
        // The window's HELLO back is the first thing up.
        uint8_t got[64];
        ssize_t n = read(o->up[0], got, sizeof(got));
        owl_hello_t back;
        check(n == 12 + 18 && got[4] == OWL_HELLO && owl_parse_hello(got + 12, 18, &back) == OWL_OK &&
              back.role == OWL_ROLE_OPENED && back.cookies == 2, "opened: HELLO back, its cookies the opener's");
        uint8_t bytes[512];
        size_t length = rules[i].type == OWL_HELLO ? fake_hello(bytes, OWL_ROLE_OPENER, OWL_VERSION)
                                                   : owl_put_empty(bytes, sizeof(bytes), (owl_type_t)rules[i].type);
        check(write(o->down[1], bytes, length) == (ssize_t)length, "opened: the bad record");
        check(opened_until(o, until_parent_ended, NULL), "opened: the parent link ends");
        links_info_t info;
        links_info(o->page.t, 0, &info);
        if (info.state != LINKS_FREE)
            check(info.state == LINKS_ORPHANED && info.end == LINKS_END_BROKEN && info.rule == rules[i].rule,
                  "opened: ORPHANED with the rule");
        links_mirror_t m;
        links_state(o->page.t, links_parent(o->page.t), &m);
        check(m.closed, "opened: opener reads null");
        close(o->down[1]);
        check(opened_until(o, until_parent_ended, NULL), "opened: still ended");
        int64_t by = now_us() + 5000000;
        while (!table_empty(o->page.t) && now_us() < by) {
            page_pass(&o->page);
            nap_ms(1);
        }
        bool ended = table_empty(o->page.t);
        check(ended, "opened: its threads end");
        if (ended) links_free(o->page.t);
        close(o->up[0]);
        free(o);
    }
    // An unlinked start: ok, the noopener bit, no STATE; it makes no
    // parent link, and the ends it was given are closed.
    Opened *o = calloc(1, sizeof(*o));
    check(!opened_make(o, false) && o->page.t == NULL, "opened: an unlinked start makes no parent link");
    check(o->page.start.ok && (o->page.start.hello.bits & OWL_HELLO_NOOPENER) && !o->page.start.has_state,
          "opened: an unlinked start reads whole");
    check(fcntl(o->down[0], F_GETFD) < 0 && fcntl(o->up[1], F_GETFD) < 0, "opened: its ends are closed");
    close(o->down[1]);
    close(o->up[0]);
    free(o);
    // A start from another version of yonder: no start, said so, and the
    // ends given are answered with this build's HELLO before they close.
    {
        int down[2], up[2];
        check(pipe2(down, O_CLOEXEC) == 0 && pipe2(up, O_CLOEXEC) == 0, "other version: pipes");
        uint8_t bytes[1024];
        size_t n = fake_hello(bytes, OWL_ROLE_OPENER, OWL_VERSION + 1);
        check(write(down[1], bytes, n) == (ssize_t)n, "other version: written");
        links_start_t *start = malloc(sizeof(*start));
        links_start_read(down[0], start);
        check(!start->ok && start->other_version && start->why != NULL, "other version: refused, and said why");
        Page q;
        page_init(&q, "opened");
        check(links_make_opened(&q.env, start, down[0], up[1], -1) == NULL, "other version: no parent link");
        uint8_t got[64];
        ssize_t r = read(up[0], got, sizeof(got));
        owl_hello_t back;
        check(r == 12 + 18 && got[4] == OWL_HELLO && owl_parse_hello(got + 12, 18, &back) == OWL_OK &&
              back.version == OWL_VERSION && back.role == OWL_ROLE_OPENED, "other version: this build's HELLO back");
        check(read(up[0], got, sizeof(got)) == 0, "other version: then the end");
        free(start);
        close(down[1]);
        close(up[0]);
        // A start of the right version and the wrong role is not one.
        check(pipe2(down, O_CLOEXEC) == 0, "other role: a pipe");
        n = fake_hello(bytes, OWL_ROLE_OPENED, OWL_VERSION);
        check(write(down[1], bytes, n) == (ssize_t)n, "other role: written");
        start = malloc(sizeof(*start));
        links_start_read(down[0], start);
        check(!start->ok && !start->other_version, "other role: refused, not as another version");
        free(start);
        close(down[0]);
        close(down[1]);
    }
    // Starts that are no start at all.
    static const struct {
        const char *what;
        int kind;
    } bad[] = {{"nothing", 0}, {"a STATE first", 1}, {"a HELLO from an opened window", 2}, {"no NAVIGATE", 3},
               {"half a HELLO", 4}, {"a javascript: start", 5}};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        int fds[2];
        check(pipe2(fds, O_CLOEXEC) == 0, "start: a pipe");
        uint8_t bytes[1024];
        size_t n = 0;
        owl_state_t s = {{(const uint8_t *)"a", 1}, {(const uint8_t *)"o", 1}};
        owl_navigate_t nv = {.address = {(const uint8_t *)"javascript:1", 12}, .initiator = {(const uint8_t *)"o", 1}};
        switch (bad[i].kind) {
        case 1: n = owl_put_state(bytes, sizeof(bytes), &s); break;
        case 2: n = fake_hello(bytes, OWL_ROLE_OPENED, OWL_VERSION); break;
        case 3:
            n = fake_hello(bytes, OWL_ROLE_OPENER, OWL_VERSION);
            n += owl_put_state(bytes + n, sizeof(bytes) - n, &s);
            break;
        case 4: n = fake_hello(bytes, OWL_ROLE_OPENER, OWL_VERSION) - 3; break;
        case 5:
            n = fake_hello(bytes, OWL_ROLE_OPENER, OWL_VERSION);
            n += owl_put_state(bytes + n, sizeof(bytes) - n, &s);
            n += owl_put_navigate(bytes + n, sizeof(bytes) - n, &nv);
            break;
        }
        if (n) check(write(fds[1], bytes, n) == (ssize_t)n, "start: written");
        links_start_t *start = malloc(sizeof(*start));
        links_start_read(fds[0], start);
        if (start->ok) fprintf(stderr, "  %s read as a start\n", bad[i].what);
        check(!start->ok && start->why != NULL, "start: refused, with a reason");
        free(start);
        close(fds[0]);
        close(fds[1]);
    }
}

// ── HELLO's deadline ─────────────────────────────────────────────────────

static bool until_timeout(Page *p, void *arg)
{
    links_token_t token = *(links_token_t *)arg;
    return info_of(p->t, token).end == LINKS_END_HELLO_TIMEOUT;
}

static void hello_deadline_case(bool drips)
{
    Page p;
    page_init(&p, "opener");
    p.mode = SPAWN_FAKE;
    p.env.hello_ms = 600;
    p.t = links_make(&p.env);
    links_token_t token;
    links_open_ask_t ask = ask_for("https://b.test/", "");
    check(links_open(p.t, &ask, &token) == LINKS_OPENED, "hello deadline: open");
    links_turn(p.t, page_now(&p));
    int64_t started = now_us();
    Window *w = only_window(&p);
    uint8_t hello[512];
    size_t n = fake_hello(hello, OWL_ROLE_OPENED, OWL_VERSION);
    bool timed = false;
    if (drips) {
        // Four bytes, then two more, then nothing: the deadline is the
        // whole record's, from STARTING.
        int64_t by = started + 3000000;
        bool four = false, two = false;
        while (now_us() < by && !timed) {
            int64_t at = now_us() - started;
            if (!four && at >= 250000) {
                fake_write(w, hello, 4);
                four = true;
            }
            if (!two && at >= 500000) {
                fake_write(w, hello + 4, 2);
                two = true;
            }
            links_turn(p.t, page_now(&p));
            timed = info_of(p.t, token).end == LINKS_END_HELLO_TIMEOUT;
            nap_ms(1);
        }
    } else {
        timed = pump(&p, until_timeout, &token, false);
    }
    int64_t took_ms = (now_us() - started) / 1000;
    if (drips && took_ms >= 1000) fprintf(stderr, "  the HELLO timeout took %lld ms\n", (long long)took_ms);
    check(timed && took_ms >= 550 && (!drips || took_ms < 1000), "hello deadline: timed out at the whole record's deadline");
    check(p.kills == 1 && w->killed, "hello deadline: the window is killed by pid");
    links_mirror_t m;
    links_state(p.t, token, &m);
    check(m.closed && info_of(p.t, token).state != LINKS_OPEN, "hello deadline: CLOSED");
    check(pump(&p, until_slot_free, &token, false), "hello deadline: the reader reads the kill's end-of-file and ends");
    check(links_exit_owed(p.t) && env_reap(&p) == w->pid && links_reaped(p.t, w->pid), "hello deadline: reaped");
    (void)n;
    page_end(&p);
}

// ── CLOSE, and a window that does not go ─────────────────────────────────

// The page's time is set by hand: CLOSE at T, the deadline T + 300 ms.
// The window reads nothing, so a 1 MiB post holds the writer and the CLOSE
// is never written; the page kills at the deadline all the same, and not a
// microsecond before. A window whose end-of-file comes in time is not.
static void close_kill_case(bool ends_in_time)
{
    const uint64_t T = 50000000;
    Page p;
    page_init(&p, "opener");
    p.mode = SPAWN_FAKE;
    p.env.close_ms = 300;
    p.clock_us = T - 1000000;
    p.t = links_make(&p.env);
    links_token_t token;
    links_open_ask_t ask = ask_for("https://b.test/", "");
    check(links_open(p.t, &ask, &token) == LINKS_OPENED, "close kill: open");
    links_turn(p.t, page_now(&p));
    Window *w = only_window(&p);
    uint8_t hello[512];
    fake_write(w, hello, fake_hello(hello, OWL_ROLE_OPENED, OWL_VERSION));
    check(pump(&p, until_state, &token, false), "close kill: open link");
    uint8_t *pack = malloc(1u << 20);
    memset(pack, 3, 1u << 20);
    check(links_post(p.t, token, "https://a.test", "*", pack, 1u << 20, NULL, 0) == LINKS_OK, "close kill: a held post");
    check(links_wake_us(p.t) == UINT64_MAX, "close kill: no deadline before the close");
    p.clock_us = T;
    check(close_now(&p, token) == LINKS_OK, "close kill: close");
    check(links_wake_us(p.t) == T + 300000, "close kill: the page's wake is the deadline");
    if (ends_in_time) {
        p.clock_us = T + 100000;
        window_close_ends(w);
        w->exited = true;
        check(pump(&p, until_ended, &token, false) && info_of(p.t, token).end == LINKS_END_EOF,
              "close kill: the window's end-of-file in time");
        check(links_wake_us(p.t) == UINT64_MAX, "close kill: no deadline once it came");
        p.clock_us = T + 10000000;
        page_pass(&p);
        check(p.kills == 0, "close kill: a window that went in time is not killed");
        check(pump(&p, until_slot_free, &token, false), "close kill: its threads end");
        page_end(&p);
        return;
    }
    for (int i = 0; i < 20; i++) {
        p.clock_us = T + 299999;
        page_pass(&p);
        nap_ms(1);
    }
    check(p.kills == 0, "close kill: not before the deadline");
    p.clock_us = T + 300000;
    page_pass(&p);
    check(p.kills == 1 && w->killed, "close kill: killed at the deadline, the writer held");
    check(info_of(p.t, token).end == LINKS_END_KILLED, "close kill: the record says killed");
    check(links_wake_us(p.t) == UINT64_MAX, "close kill: no deadline once killed");
    check(pump(&p, until_slot_free, &token, false), "close kill: the drain frees the writer and the threads end");
    check(p.kills == 1, "close kill: killed once");
    check(links_exit_owed(p.t), "close kill: the exit is owed");
    page_end(&p);
}

// A window CLOSE was asked of exits before its end-of-file reaches the
// page (the reader is held at its bound) and is reaped at the limit; the
// next window started takes its row. The deadline passes: the new window
// is not killed for the old link's CLOSE.
static void reaped_row_case(void)
{
    const uint64_t T = 70000000;
    Page p;
    page_init(&p, "opener");
    p.mode = SPAWN_FAKE;
    p.env.hello_ms = 60000;
    p.env.close_ms = 300;
    p.clock_us = T;
    p.taking = false;
    p.t = links_make(&p.env);
    // One linked window and seven unlinked: the limit, with slots to spare.
    links_open_ask_t ask = ask_for("https://b.test/", "");
    links_token_t first, token;
    check(links_open(p.t, &ask, &first) == LINKS_OPENED, "reaped row: open");
    links_turn(p.t, page_now(&p));
    Window *a = only_window(&p);
    links_open_ask_t unlinked = ask;
    unlinked.noopener = true;
    for (int i = 0; i < 7; i++) check(links_open(p.t, &unlinked, &token) == LINKS_UNLINKED, "reaped row: seven unlinked");
    check(links_open(p.t, &ask, &token) == LINKS_REFUSED, "reaped row: at the limit");
    uint8_t bytes[64];
    fake_write(a, bytes, fake_hello(bytes, OWL_ROLE_OPENED, OWL_VERSION));
    owl_message_t m = {{(const uint8_t *)"https://b.test", 14}, {(const uint8_t *)"*", 1}, {(const uint8_t *)"m", 1}};
    size_t n = owl_put_message_head(bytes, sizeof(bytes), &m);
    bytes[n++] = 'm';
    for (unsigned i = 0; i < LINKS_RECEIVE_RECORDS + 40; i++) fake_write(a, bytes, n);
    check(pump(&p, until_state, &first, false), "reaped row: the first opens");
    nap_ms(100);
    page_pass(&p);
    uint64_t taken = info_of(p.t, first).in_records;
    check(taken >= LINKS_RECEIVE_RECORDS && taken < LINKS_RECEIVE_RECORDS + 41, "reaped row: its reader holds at its bound");
    check(close_now(&p, first) == LINKS_OK, "reaped row: close");
    window_close_ends(a);
    a->exited = true;
    check(links_open(p.t, &ask, &token) == LINKS_OPENED, "reaped row: the ninth opens once the first is reaped");
    links_turn(p.t, page_now(&p));
    Window *b = only_window(&p);
    check(b && b->pid != a->pid && !b->exited, "reaped row: a new window");
    for (int i = 0; i < 10; i++) {
        p.clock_us = T + 400000 + (uint64_t)i;
        page_pass(&p);
        nap_ms(1);
    }
    check(p.kills == 0 && b && !b->killed, "reaped row: the new window is not killed for the old link's CLOSE");
    p.taking = true;
    page_end(&p);
}

// ── A window killed mid-write, with the opener's writer held ─────────────

static void killed_mid_write_case(void)
{
    Page p;
    page_init(&p, "opener");
    p.mode = SPAWN_FAKE;
    p.t = links_make(&p.env);
    links_token_t token;
    links_open_ask_t ask = ask_for("https://b.test/", "");
    check(links_open(p.t, &ask, &token) == LINKS_OPENED, "killed: open");
    links_turn(p.t, page_now(&p));
    Window *w = only_window(&p);
    uint8_t hello[512];
    fake_write(w, hello, fake_hello(hello, OWL_ROLE_OPENED, OWL_VERSION));
    check(pump(&p, until_state, &token, false), "killed: open link");
    // The window reads nothing: 8 MiB of posts fill its pipe and hold the
    // opener's writer in a write.
    for (int i = 0; i < 8; i++) {
        uint8_t *pack = malloc(1u << 20);
        memset(pack, i, 1u << 20);
        check(links_post(p.t, token, "https://a.test", "*", pack, 1u << 20, NULL, 0) == LINKS_OK, "killed: a large post");
    }
    nap_ms(100);
    links_turn(p.t, page_now(&p));
    // The start's tell, an empty END, is out ahead of the posts.
    check(info_of(p.t, token).out_records == 1, "killed: the writer is held in its first post");
    // Half a record, then the window dies.
    uint8_t part[20];
    size_t n = put_header(part, OWL_MESSAGE, 40);
    fake_write(w, part, n + 4);
    nap_ms(20);
    unsigned reads = copy_reads(COPY_OPENER);
    int64_t died = now_us();
    window_close_ends(w);
    w->exited = true;
    check(pump(&p, until_ended, &token, false) && info_of(p.t, token).end == LINKS_END_MID_RECORD,
          "killed: the link ends mid-record");
    check(pump(&p, until_slot_free, &token, false), "killed: the drain frees the writer and both threads end");
    // The rest of a 1 MiB record, polled while polls find bytes.
    check((now_us() - died) / 1000 < 2000, "killed: the drain reads on while it finds bytes");
    check(copy_reads(COPY_OPENER) > reads, "killed: the drain read the copy");
    check(p.kills == 0, "killed: no kill was needed");
    page_end(&p);
}

// ── The drain that never parks ───────────────────────────────────────────

// A writer that is not held in a write closes and rings: the drain sees
// end-of-file within one bound of it.
static bool until_close_written(Page *p, void *arg)
{
    (void)p;
    Window *w = arg;
    uint8_t buf[256];
    ssize_t n = fake_read(w, buf, sizeof(buf));
    return n > 0 && n >= 12 && buf[n - 12 + 4] == OWL_CLOSE;
}

static void drain_close_case(void)
{
    Page p;
    page_init(&p, "opener");
    p.mode = SPAWN_FAKE;
    p.env.close_ms = 1500;
    p.t = links_make(&p.env);
    links_token_t token;
    links_open_ask_t ask = ask_for("https://b.test/", "");
    check(links_open(p.t, &ask, &token) == LINKS_OPENED, "drain: open");
    links_turn(p.t, page_now(&p));
    Window *w = only_window(&p);
    uint8_t hello[512];
    fake_write(w, hello, fake_hello(hello, OWL_ROLE_OPENED, OWL_VERSION));
    check(pump(&p, until_state, &token, false), "drain: open link");
    // Drain what the start wrote, then CLOSE: the writer writes it and
    // closes its end.
    uint8_t buf[OWL_START_MAX];
    while (fake_read(w, buf, sizeof(buf)) > 0) {}
    check(close_now(&p, token) == LINKS_OK, "drain: close");
    int64_t by = now_us() + 3000000;
    bool closed = false;
    while (!closed && now_us() < by) {
        links_turn(p.t, page_now(&p));
        closed = until_close_written(&p, w);
        nap_ms(1);
    }
    check(closed, "drain: CLOSE reaches the window");
    // A broken record now, inside the close's deadline: the link is retired
    // with its writer done, so the drain reads nothing and nothing is
    // killed.
    unsigned reads = copy_reads(COPY_OPENER);
    uint8_t bad[12];
    put_header(bad, OWL_FOCUS, 0);
    bad[0] = 'Z';
    int64_t broke = now_us();
    fake_write(w, bad, 12);
    check(pump(&p, until_slot_free, &token, false), "drain: both threads end");
    int64_t took_ms = (now_us() - broke) / 1000;
    check(took_ms < 1000, "drain: well before the close deadline");
    check(copy_reads(COPY_OPENER) == reads, "drain: a writer that finishes by itself leaves the copy unread");
    check(p.kills == 0, "drain: no kill");
    page_end(&p);
}

// ── What the page is rung for ────────────────────────────────────────────

// Pass the page only when something rang it (the threads, or links.c for
// the page itself), starting with one pass; false at 2 s.
static bool ring_pump(Page *p, Until until, void *arg)
{
    unsigned seen = __atomic_load_n(&p->rings, __ATOMIC_ACQUIRE);
    page_pass(p);
    int64_t by = now_us() + 2000000;
    while (now_us() < by) {
        if (until(p, arg)) return true;
        unsigned rings = __atomic_load_n(&p->rings, __ATOMIC_ACQUIRE);
        if (rings != seen) {
            seen = rings;
            page_pass(p);
        }
        nap_ms(1);
    }
    return until(p, arg);
}

// The threads have rung all they will: no ring for 150 ms.
static void rings_settle(Page *p)
{
    unsigned last = __atomic_load_n(&p->rings, __ATOMIC_ACQUIRE);
    int64_t still = now_us();
    while (now_us() - still < 150000) {
        nap_ms(5);
        unsigned rings = __atomic_load_n(&p->rings, __ATOMIC_ACQUIRE);
        if (rings != last) {
            last = rings;
            still = now_us();
        }
    }
}

static bool until_navigated_and_ended(Page *p, void *arg)
{
    links_token_t token = *(links_token_t *)arg;
    links_info_t info = info_of(p->t, token);
    return p->navigates == 1 && (info.token != token || info.end != LINKS_END_NONE);
}

static bool until_navigated(Page *p, void *arg)
{
    (void)arg;
    return p->navigates == 1;
}

// A window writes a MESSAGE, then a NAVIGATE (or nothing), then closes its
// end (or, with `stays_open`, writes nothing more), all before the page's
// first pass. The turn stops at the MESSAGE and the page takes it; with no
// further ring from the threads, what was behind it is applied, and the
// link ends when its end has come. A window that stays open is what tells
// the take's own ring for the record behind from the ring the stream's end
// would give anyway.
static void message_taken_case(bool navigate_behind, bool stays_open)
{
    Page p;
    page_init(&p, "opener");
    p.mode = SPAWN_FAKE;
    p.t = links_make(&p.env);
    links_token_t token;
    links_open_ask_t ask = ask_for("https://b.test/", "");
    check(links_open(p.t, &ask, &token) == LINKS_OPENED, "taken: open");
    links_turn(p.t, page_now(&p));
    Window *w = only_window(&p);
    uint8_t bytes[512];
    size_t n = fake_hello(bytes, OWL_ROLE_OPENED, OWL_VERSION);
    owl_message_t m = {{(const uint8_t *)"https://b.test", 14}, {(const uint8_t *)"*", 1}, {(const uint8_t *)"m", 1}};
    n += owl_put_message_head(bytes + n, sizeof(bytes) - n, &m);
    bytes[n++] = 'm';
    if (navigate_behind) {
        owl_navigate_t nv = {.address = {(const uint8_t *)"https://a.test/next", 19},
                             .initiator = {(const uint8_t *)"https://b.test", 14}};
        n += owl_put_navigate(bytes + n, sizeof(bytes) - n, &nv);
    }
    fake_write(w, bytes, n);
    if (stays_open) {
        rings_settle(&p);
        check(ring_pump(&p, until_navigated, NULL), "taken: the NAVIGATE behind the MESSAGE, the window still open");
        check(p.messages == 1, "taken: the MESSAGE, the window still open");
    }
    window_close_ends(w);
    w->exited = true;
    rings_settle(&p);
    if (navigate_behind) {
        check(ring_pump(&p, until_navigated_and_ended, &token), "taken: the NAVIGATE behind the MESSAGE, then the end");
    } else {
        check(ring_pump(&p, until_ended, &token), "taken: the end behind the MESSAGE");
    }
    check(p.messages == 1, "taken: the MESSAGE");
    check(info_of(p.t, token).token != token || info_of(p.t, token).end == LINKS_END_EOF, "taken: ended at end-of-file");
    page_end(&p);
}

// The window reads nothing: a 1 MiB post holds the writer, a STATE waits
// behind it in the slot's node, and a second document is skipped while the
// node is busy. The window then reads: the writer releases the node and
// rings, and the latest document is sent with no turn but the rung ones.
typedef struct {
    Window *w;
    char tail[128];
    size_t tail_length;
    bool seen;
} Reading;

static bool until_read_second(Page *p, void *arg)
{
    (void)p;
    Reading *r = arg;
    static const char want[] = "https://a.test/second";
    uint8_t buf[65536];
    ssize_t n;
    while ((n = fake_read(r->w, buf, sizeof(buf))) > 0) {
        // The last bytes of what was read before, then these: a name split
        // across two reads is found too.
        char joined[sizeof(r->tail) + sizeof(buf)];
        memcpy(joined, r->tail, r->tail_length);
        memcpy(joined + r->tail_length, buf, (size_t)n);
        size_t length = r->tail_length + (size_t)n;
        if (memmem(joined, length, want, sizeof(want) - 1)) r->seen = true;
        size_t keep = length < 64 ? length : 64;
        memcpy(r->tail, joined + length - keep, keep);
        r->tail_length = keep;
    }
    return r->seen;
}

static void state_release_case(void)
{
    Page p;
    page_init(&p, "opener");
    p.mode = SPAWN_FAKE;
    p.t = links_make(&p.env);
    links_token_t token;
    links_open_ask_t ask = ask_for("https://b.test/", "");
    check(links_open(p.t, &ask, &token) == LINKS_OPENED, "state release: open");
    links_turn(p.t, page_now(&p));
    Window *w = only_window(&p);
    uint8_t hello[512];
    fake_write(w, hello, fake_hello(hello, OWL_ROLE_OPENED, OWL_VERSION));
    check(pump(&p, until_state, &token, false), "state release: open link");
    uint8_t *pack = malloc(1u << 20);
    memset(pack, 5, 1u << 20);
    check(links_post(p.t, token, "https://a.test", "*", pack, 1u << 20, NULL, 0) == LINKS_OK, "state release: a held post");
    links_document(p.t, "https://a.test/first", "https://a.test");
    links_turn(p.t, page_now(&p));
    links_document(p.t, "https://a.test/second", "https://a.test");
    links_turn(p.t, page_now(&p));
    rings_settle(&p);
    Reading r = {.w = w};
    check(ring_pump(&p, until_read_second, &r), "state release: the latest STATE leaves once the node is free");
    page_end(&p);
}

// ── The record that ends a side's writing ────────────────────────────────

// Everything the opener wrote to a fake window, to its end-of-file: the
// last `want` bytes, and whether the end came within 10 s.
static bool read_to_end(Window *w, uint8_t *last, size_t want)
{
    uint8_t buf[65536];
    size_t have = 0;
    int64_t by = now_us() + 10000000;
    while (now_us() < by) {
        ssize_t n = fake_read(w, buf, sizeof(buf));
        if (n < 0) return have == want;
        if (n == 0) {
            nap_ms(1);
            continue;
        }
        if ((size_t)n >= want) {
            memcpy(last, buf + n - want, want);
            have = want;
        } else {
            // Keep the newest of what was kept, then these bytes.
            size_t drop = have + (size_t)n > want ? have + (size_t)n - want : 0;
            memmove(last, last + drop, have - drop);
            memcpy(last + have - drop, buf, (size_t)n);
            have = have - drop + (size_t)n;
        }
    }
    return false;
}

// The window reads nothing and the opener queues NAVIGATEs of about 16 KiB
// each: they stop at LINKS_SEND_BYTES with FULL, as a FOCUS and a POST do
// there. The CLOSE (or the SEVER) still goes, and is the last record the
// window reads before its end-of-file.
static void send_bound_case(bool sever)
{
    Page p;
    page_init(&p, "opener");
    p.mode = SPAWN_FAKE;
    p.env.close_ms = 60000;
    p.t = links_make(&p.env);
    links_token_t token;
    links_open_ask_t ask = ask_for("https://b.test/", "full");
    ask.context = "ctx";
    check(links_open(p.t, &ask, &token) == LINKS_OPENED, "send bound: open");
    links_turn(p.t, page_now(&p));
    Window *w = only_window(&p);
    uint8_t hello[512];
    fake_write(w, hello, fake_hello(hello, OWL_ROLE_OPENED, OWL_VERSION));
    check(pump(&p, until_state, &token, false), "send bound: open link");
    static char address[8001], from[8001];
    memcpy(address, "https://b.test/", 15);
    memset(address + 15, 'a', sizeof(address) - 16);
    memcpy(from, "https://a.test/", 15);
    memset(from + 15, 'f', sizeof(from) - 16);
    owl_navigate_t nv = {.address = {(const uint8_t *)address, 8000}, .from = {(const uint8_t *)from, 8000},
                         .initiator = {(const uint8_t *)"https://a.test", 14}};
    uint64_t size = owl_size_navigate(&nv);
    unsigned queued = 0;
    bool full = false;
    for (unsigned i = 0; i < 1200 && !full; i++) {
        links_answer_t a = links_navigate(p.t, token, address, false, from, 0, "https://a.test", false, NULL);
        if (a == LINKS_OK) queued++;
        else full = a == LINKS_IS_FULL;
    }
    if (!full) fprintf(stderr, "  send bound: %u NAVIGATEs queued\n", queued);
    check(full && (uint64_t)queued * size > LINKS_SEND_BYTES - size &&
          (uint64_t)queued * size <= LINKS_SEND_BYTES + (1u << 20), "send bound: NAVIGATE stops at the bound with FULL");
    // What is left under the bound is less than a NAVIGATE: FOCUSes fill
    // it, and stop at it.
    unsigned focuses = 0;
    while (focuses < 4096 && links_focus(p.t, token) == LINKS_OK) focuses++;
    check(focuses < 4096 && (uint64_t)focuses * OWL_HEADER_BYTES < size, "send bound: FOCUS stops at the bound with FULL");
    uint8_t *pack = pack_of("p");
    check(links_post(p.t, token, "https://a.test", "*", pack, 1, NULL, 0) == LINKS_IS_FULL, "send bound: POST answers FULL there");
    free(pack);
    check(info_of(p.t, token).full >= 3, "send bound: each counted");
    // An open of its name finds it, cannot send it the address, and is
    // refused by that name.
    links_open_ask_t again = ask_for("https://b.test/2", "full");
    again.context = "ctx";
    links_token_t found;
    links_counts_t was, now;
    links_counts(p.t, &was);
    check(links_open(p.t, &again, &found) == LINKS_REFUSED && found == LINKS_NO_TOKEN, "send bound: a found window that is full");
    links_counts(p.t, &now);
    check(now.refused_full == was.refused_full + 1 && now.found == was.found && now.opened == was.opened,
          "send bound: is counted as full, nothing found or opened");
    // A lane left open holds the other window's port: its close is held to
    // no bound, and a PORT is.
    pack = pack_of("p");
    check(links_port_post(p.t, token, 2, pack, 1, NULL, 0) == LINKS_IS_FULL && links_port_close(p.t, token, 2) == LINKS_OK,
          "send bound: a PORT answers FULL, its PORT_CLOSE is queued");
    free(pack);
    if (sever) {
        links_context_ended(p.t, "ctx");
        check(state_of(p.t, token) == LINKS_SEVERED, "send bound: SEVER at the bound");
    } else {
        check(close_now(&p, token) == LINKS_OK && info_of(p.t, token).closing, "send bound: CLOSE at the bound");
    }
    uint8_t last[13];
    size_t want = sever ? 13 : 12;
    check(read_to_end(w, last, want) && last[4] == (sever ? OWL_SEVER : OWL_CLOSE),
          sever ? "send bound: the SEVER is the last record" : "send bound: the CLOSE is the last record");
    window_close_ends(w);
    w->exited = true;
    check(pump(&p, until_slot_free, &token, false), "send bound: the link ends");
    check(p.kills == 0, "send bound: no kill");
    page_end(&p);
}

// Every allocation refused while a context ends, a window is closed and the
// page leaves: each link still ends in order, its message ahead of the
// record that ends it.
static void no_memory_end_case(void)
{
    Page p;
    page_init(&p, "opener");
    p.t = links_make(&p.env);
    links_open_ask_t ask = ask_for("https://b.test/", "");
    links_token_t severed, closed, left;
    ask.context = "ctx";
    check(links_open(p.t, &ask, &severed) == LINKS_OPENED, "no memory: open one");
    ask.context = NULL;
    check(links_open(p.t, &ask, &closed) == LINKS_OPENED && links_open(p.t, &ask, &left) == LINKS_OPENED,
          "no memory: and two");
    links_token_t tokens[3] = {severed, closed, left};
    for (int i = 0; i < 3; i++) {
        check(pump(&p, until_state, &tokens[i], false), "no memory: open link");
        check(links_post(p.t, tokens[i], "https://a.test", "*", pack_of("m"), 1, NULL, 0) == LINKS_OK, "no memory: a message");
    }
    t_fail_all = true;
    links_context_ended(p.t, "ctx");
    links_answer_t answer = close_now(&p, closed);
    links_leave(p.t);
    t_fail_all = false;
    check(state_of(p.t, severed) == LINKS_SEVERED && answer == LINKS_OK && info_of(p.t, closed).closing,
          "no memory: severed and closed");
    check(pump(&p, until_quiet, NULL, true), "no memory: every link ends");
    unsigned heard = 0, leaves = 0;
    for (int i = 0; i < MAX_WINDOWS; i++)
        if (p.windows[i].used && p.windows[i].page) {
            heard += p.windows[i].page->messages == 1;
            leaves += p.windows[i].page->leaves;
        }
    check(heard == 3, "no memory: each window heard its message first");
    check(leaves == 1, "no memory: the closed window took its CLOSE");
    check(p.kills == 0, "no memory: no kill");
    page_end(&p);
}

// A link a context, a cluster or an opener policy's switch ends while its
// CLOSE is on the way, or before: it delivers nothing from then on, a
// MESSAGE already taken from the pipe included, and its last record is the
// first that ended it. The switch counts it either way.
enum { SEVER_BY_CONTEXT, SEVER_BY_CLUSTER, SEVER_BY_POLICY };
static bool until_in_two(Page *p, void *arg)
{
    return info_of(p->t, *(links_token_t *)arg).in_records >= 2;
}

static void sever_closing_case(int by, bool close_first)
{
    Page p;
    page_init(&p, "opener");
    p.mode = SPAWN_FAKE;
    p.taking = false;
    p.t = links_make(&p.env);
    links_token_t token;
    links_open_ask_t ask = ask_for("https://b.test/", "");
    ask.context = "ctx";
    ask.cluster = "cl";
    check(links_open(p.t, &ask, &token) == LINKS_OPENED, "sever closing: open");
    links_turn(p.t, page_now(&p));
    Window *w = only_window(&p);
    uint8_t bytes[512];
    size_t n = fake_hello(bytes, OWL_ROLE_OPENED, OWL_VERSION);
    owl_message_t m = {{(const uint8_t *)"https://b.test", 14}, {(const uint8_t *)"*", 1}, {(const uint8_t *)"m", 1}};
    n += owl_put_message_head(bytes + n, sizeof(bytes) - n, &m);
    bytes[n++] = 'm';
    fake_write(w, bytes, n);
    check(pump(&p, until_in_two, &token, false), "sever closing: the window's MESSAGE is the page's");
    if (close_first) check(close_now(&p, token) == LINKS_OK, "sever closing: close");
    if (by == SEVER_BY_CLUSTER) {
        links_cluster_retired(p.t, "cl");
    } else if (by == SEVER_BY_POLICY) {
        links_counts_t counts;
        check(links_policy_sever(p.t) == 1, "sever closing: the switch severs it");
        links_counts(p.t, &counts);
        check(counts.severed_by_policy == 1, "sever closing: and counts it");
    } else {
        links_context_ended(p.t, "ctx");
    }
    check(state_of(p.t, token) == LINKS_SEVERED, "sever closing: SEVERED at once");
    if (!close_first) check(close_now(&p, token) == LINKS_IS_CLOSED, "sever closing: a close after answers closed");
    p.taking = true;
    for (int i = 0; i < 20; i++) {
        page_pass(&p);
        nap_ms(1);
    }
    check(p.messages == 0, "sever closing: nothing more is delivered");
    uint8_t last[13];
    size_t want = close_first ? 12 : 13;
    check(read_to_end(w, last, want) && last[4] == (close_first ? OWL_CLOSE : OWL_SEVER),
          "sever closing: the first record to end it is the last written");
    n = owl_put_message_head(bytes, sizeof(bytes), &m);
    bytes[n++] = 'm';
    n += owl_put_empty(bytes + n, sizeof(bytes) - n, OWL_CLOSING);
    fake_write(w, bytes, n);
    window_close_ends(w);
    w->exited = true;
    Watch watch = {.token = token};
    check(pump(&p, until_gone_watching, &watch, false), "sever closing: the link ends");
    check(watch.last.end == LINKS_END_SEVERED && p.messages == 0, "sever closing: severed, and heard nothing");
    check(p.kills == 0, "sever closing: no kill");
    page_end(&p);
}

// ── javascript: ──────────────────────────────────────────────────────────

static bool until_child_messages_one(Page *p, void *arg)
{
    (void)arg;
    Window *w = only_window(p);
    return w && w->page && w->page->messages == 1;
}

// A javascript: address is never sent: an open that would find a window by
// name is refused before the name is looked up, and a handle's navigation
// answers its own refusal. The link stays OPEN and carries a message after.
static void javascript_case(void)
{
    Page p;
    page_init(&p, "opener");
    p.t = links_make(&p.env);
    links_token_t token, none;
    links_open_ask_t ask = ask_for("https://b.test/", "w");
    check(links_navigate(p.t, LINKS_NO_TOKEN, "javascript:1", false, "", 0, "https://a.test", false, NULL) == LINKS_IS_CLOSED,
          "javascript: no link answers closed");
    check(links_open(p.t, &ask, &token) == LINKS_OPENED, "javascript: open a named window");
    check(links_navigate(p.t, token, "javascript:1", false, "", 0, "https://a.test", false, NULL) == LINKS_IS_JAVASCRIPT,
          "javascript: refused while the link asks");
    check(pump(&p, until_state, &token, false), "javascript: open link");
    links_open_ask_t again = ask_for("JavaScript:alert(1)", "w");
    check(links_open(p.t, &again, &none) == LINKS_REFUSED && none == LINKS_NO_TOKEN,
          "javascript: an open naming the window is refused");
    links_counts_t counts;
    links_counts(p.t, &counts);
    check(counts.refused_javascript == 1 && counts.found == 0, "javascript: counted, and no name looked up");
    check(links_navigate(p.t, token, "javascript:alert(1)", false, "", 0, "https://a.test", false, NULL) == LINKS_IS_JAVASCRIPT,
          "javascript: a handle's navigation is refused");
    check(links_post(p.t, token, "https://a.test", "*", pack_of("m"), 1, NULL, 0) == LINKS_OK, "javascript: a message after");
    check(pump(&p, until_child_messages_one, NULL, false), "javascript: it arrives");
    Window *w = only_window(&p);
    check(state_of(p.t, token) == LINKS_OPEN && w->page->navigates == 0 && w->page->t &&
          state_of(w->page->t, links_parent(w->page->t)) == LINKS_OPEN, "javascript: the link is open both ways, unbroken");
    page_end(&p);
}

// ── A stalled receiver ───────────────────────────────────────────────────

static bool until_full(Page *p, void *arg)
{
    (void)p;
    return *(bool *)arg;
}

static bool until_child_quiet(Page *p, void *arg)
{
    (void)arg;
    Window *w = only_window(p);
    return w && w->exited && until_quiet(p, NULL);
}

// The window's reader holds at either bound alone: `posts` packs of `size`
// bytes, of which it takes `held` while its page takes none, and every one
// once the page takes again.
static bool until_child_messages(Page *p, void *arg)
{
    unsigned want = *(unsigned *)arg;
    Window *w = only_window(p);
    return w && w->page && w->page->messages >= want;
}

static void receive_bound_case(size_t size, unsigned posts, unsigned held)
{
    Page p;
    page_init(&p, "opener");
    p.t = links_make(&p.env);
    links_token_t token;
    links_open_ask_t ask = ask_for("https://b.test/", "");
    check(links_open(p.t, &ask, &token) == LINKS_OPENED, "bound: open");
    check(pump(&p, until_state, &token, false), "bound: open link");
    Page *c = only_window(&p)->page;
    // The start's END applied first, so it is out of the reader's queue.
    links_hold_t got = LINKS_HOLD_WAITING;
    check(pump(&p, until_child_hold_ends, &got, false), "bound: the window's first tell applied");
    c->taking = false;
    // A post may find the send queue full until the writer has moved it on.
    int64_t by = now_us() + 5000000;
    for (unsigned i = 0; i < posts && now_us() < by;) {
        uint8_t *pack = malloc(size);
        memset(pack, (int)i, size);
        if (links_post(p.t, token, "https://a.test", "*", pack, size, NULL, 0) == LINKS_OK) {
            i++;
        } else {
            free(pack);
            nap_ms(1);
        }
    }
    links_info_t ci;
    int64_t until = now_us() + 5000000;
    do {
        page_pass(&p);
        page_pass(c);
        links_info(c->t, 0, &ci);
        if (ci.in_records >= held + 1) break;
        nap_ms(1);
    } while (now_us() < until);
    nap_ms(100);
    page_pass(c);
    links_info(c->t, 0, &ci);
    // The bound's messages, and the start's empty END, taken and applied.
    if (ci.in_records != held + 1) fprintf(stderr, "  %zu-byte packs: the window took %llu\n", size, (unsigned long long)ci.in_records);
    check(ci.in_records == held + 1, "bound: the reader holds at the bound");
    c->taking = true;
    check(pump(&p, until_child_messages, &posts, false) && c->messages == posts, "bound: every message once it takes");
    page_end(&p);
}

static void stalled_case(bool receiver_leaves)
{
    Page p;
    page_init(&p, "opener");
    p.t = links_make(&p.env);
    links_token_t token;
    links_open_ask_t ask = ask_for("https://b.test/", "");
    ask.context = "ctx";
    check(links_open(p.t, &ask, &token) == LINKS_OPENED, "stalled: open");
    check(pump(&p, until_state, &token, false), "stalled: open link");
    Window *w = only_window(&p);
    Page *c = w->page;
    // The start's END applied first, so it is out of the reader's queue.
    links_hold_t got = LINKS_HOLD_WAITING;
    check(pump(&p, until_child_hold_ends, &got, false), "stalled: the window's first tell applied");
    c->taking = false;
    // 64 KiB packs until FULL: the window's reader holds at its bound, its
    // pipe fills, the opener's writer is held, and its queue reaches 16 MiB.
    bool full = false;
    unsigned posted = 0;
    int64_t by = now_us() + 20000000;
    while (!full && now_us() < by) {
        uint8_t *pack = malloc(65536);
        memset(pack, (int)posted, 65536);
        links_answer_t a = links_post(p.t, token, "https://a.test", "*", pack, 65536, NULL, 0);
        if (a == LINKS_IS_FULL) {
            free(pack);
            full = true;
        } else {
            posted++;
        }
        page_pass(&p);
        page_pass(c);
    }
    check(pump(&p, until_full, &full, false) && full, "stalled: POST answers FULL");
    // 256 packs of 64 KiB reach both bounds at once; the reader takes
    // that many and no more.
    links_info_t ci;
    int64_t until = now_us() + 5000000;
    do {
        page_pass(c);
        links_info(c->t, 0, &ci);
        if (ci.in_records >= LINKS_RECEIVE_RECORDS + 1) break;
        nap_ms(1);
    } while (now_us() < until);
    nap_ms(100);
    page_pass(c);
    links_info(c->t, 0, &ci);
    // The bound's messages, and the start's empty END, taken and applied.
    if (ci.in_records != LINKS_RECEIVE_RECORDS + 1) fprintf(stderr, "  the window took %llu\n", (unsigned long long)ci.in_records);
    check(ci.in_records == LINKS_RECEIVE_RECORDS + 1, "stalled: the window's reader holds at its bound");
    links_info_t oi = info_of(p.t, token);
    // FULL comes once the opener holds LINKS_SEND_BYTES of its own: what
    // the window holds, a pack in the pipe, and 16 MiB queued.
    if (posted > 2 * LINKS_RECEIVE_RECORDS + 4) fprintf(stderr, "  FULL after %u posts\n", posted);
    check(oi.full >= 1 && posted > LINKS_RECEIVE_RECORDS && posted <= 2 * LINKS_RECEIVE_RECORDS + 4,
          "stalled: the opener's queue went to its bound past what the window holds");
    if (receiver_leaves) {
        // The window goes: CLOSING, its end closed. The opener retires,
        // and its drain frees its held writer.
        links_leave(c->t);
        c->left = true;
        check(pump(&p, until_ended, &token, false) && info_of(p.t, token).end == LINKS_END_CLOSING,
              "stalled: the window said CLOSING");
        check(pump(&p, until_slot_free, &token, false), "stalled: the opener's link ends");
    } else {
        // The opener's link is severed behind 16 MiB of messages.
        links_context_ended(p.t, "ctx");
    }
    // The window takes again: what is left reaches it, and it ends.
    c->taking = true;
    check(pump(&p, until_child_quiet, NULL, true), "stalled: both pairs of threads end");
    check(p.kills == 0 && p.real_kills == 0, "stalled: no kill");
    if (!receiver_leaves) check(c->messages == posted, "stalled: every message reached the window before the SEVER");
    page_end(&p);
}

// ── STATE allocates nothing ──────────────────────────────────────────────

static bool until_state_seen(Page *p, void *arg)
{
    const char *want = arg;
    Window *w = only_window(p);
    if (!w || !w->page || !w->page->t) return false;
    links_mirror_t m;
    links_state(w->page->t, links_parent(w->page->t), &m);
    return strcmp(m.address, want) == 0;
}

static void state_case(void)
{
    Page p;
    page_init(&p, "opener");
    p.t = links_make(&p.env);
    links_token_t token;
    links_open_ask_t ask = ask_for("https://b.test/", "");
    check(links_open(p.t, &ask, &token) == LINKS_OPENED, "state: open");
    check(pump(&p, until_state, &token, false), "state: open link");
    Window *w = only_window(&p);
    // The start's END is written and taken before the count is read.
    links_hold_t got = LINKS_HOLD_WAITING;
    check(pump(&p, until_child_hold_ends, &got, false), "state: the window's first tell taken");
    links_info_t before = info_of(p.t, token);
    // Many documents in one pass, every allocation refused: one STATE,
    // the last.
    t_fail_countdown = 1;
    char address[64];
    for (int i = 0; i < 50; i++) {
        snprintf(address, sizeof(address), "https://a.test/%d", i);
        links_document(p.t, address, "https://a.test");
        t_fail_countdown = 1;
    }
    links_turn(p.t, page_now(&p));
    check(t_fail_countdown == 1, "state: the pass allocated nothing");
    t_fail_countdown = 0;
    check(pump(&p, until_state_seen, "https://a.test/49", false), "state: the latest arrives");
    for (int i = 0; i < 20; i++) {
        page_pass(&p);
        windows_pass(&p, false);
        nap_ms(1);
    }
    links_info_t after = info_of(p.t, token);
    check(after.out_records == before.out_records + 1, "state: one STATE for the pass");
    // Again while one is being written: each pass sends at most one, and
    // only the latest is sent once it can be.
    for (int i = 0; i < 5; i++) {
        snprintf(address, sizeof(address), "https://a.test/again/%d", i);
        links_document(p.t, address, "https://a.test");
        links_turn(p.t, page_now(&p));
    }
    check(pump(&p, until_state_seen, "https://a.test/again/4", false), "state: the latest again");
    after = info_of(p.t, token);
    check(after.out_records <= before.out_records + 6, "state: never more than one a pass");
    (void)w;
    check(close_now(&p, token) == LINKS_OK, "state: close");
    check(pump(&p, until_quiet, NULL, false), "state: ends");
    page_end(&p);
}

// ── Every allocation refused ─────────────────────────────────────────────

static void allocation_cases(void)
{
    // Each allocation the page makes in one scenario refused in turn, until
    // a run refuses none: every refusal answers, and nothing leaks.
    bool table_refused = false, slot_refused = false, unlinked_refused = false, post_full = false;
    bool navigate_full = false, finished = false;
    for (int k = 1; k < 64 && !finished; k++) {
        Page p;
        page_init(&p, "opener");
        p.mode = SPAWN_FAKE;
        // No jar told, so no start's END: a written node the writer frees
        // would serve the post, and its allocation would go untested.
        p.jar->refuse_watch = true;
        t_fail_countdown = k;
        p.t = links_make(&p.env);
        if (!p.t) {
            t_fail_countdown = 0;
            table_refused = true;
            continue;
        }
        links_open_ask_t ask = ask_for("https://b.test/", "");
        links_token_t token, none;
        links_open_answer_t a = links_open(p.t, &ask, &token);
        if (a == LINKS_REFUSED) slot_refused = true;
        links_open_ask_t un = ask;
        un.noopener = true;
        if (links_open(p.t, &un, &none) == LINKS_REFUSED) unlinked_refused = true;
        if (a == LINKS_OPENED) {
            links_turn(p.t, page_now(&p));
            // A post or navigate whose node is refused answers FULL, and
            // the pack stays the caller's.
            uint8_t *pack = pack_of("p");
            links_answer_t answer = links_post(p.t, token, "https://a.test", "*", pack, 1, NULL, 0);
            if (answer != LINKS_OK) {
                free(pack);
                post_full = true;
            }
            check(answer == LINKS_OK || answer == LINKS_IS_FULL, "allocation: a post answers OK or FULL");
            // A form's POST, whose body the record's own bytes hold.
            links_sent_t sent = {.type = "text/plain", .body = (const uint8_t *)"a=1", .body_length = 3};
            answer = links_navigate(p.t, token, "https://b.test/2", false, "", 0, "https://a.test", false, &sent);
            if (answer != LINKS_OK) navigate_full = true;
            check(answer == LINKS_OK || answer == LINKS_IS_FULL, "allocation: a navigate answers OK or FULL");
        }
        finished = t_fail_countdown > 0;
        t_fail_countdown = 0;
        page_end(&p);
    }
    check(finished, "allocation: each allocation refused in turn, to the last");
    check(table_refused && slot_refused && unlinked_refused, "allocation: a table, a slot, an unlinked window refused");
    check(post_full && navigate_full, "allocation: a post and a navigate refused");
    // An arrival with no memory breaks the link, and nothing leaks.
    Page p;
    page_init(&p, "opener");
    p.t = links_make(&p.env);
    links_token_t token;
    links_open_ask_t ask = ask_for("https://b.test/", "");
    check(links_open(p.t, &ask, &token) == LINKS_OPENED, "arrival: open");
    check(pump(&p, until_state, &token, false), "arrival: open link");
    Window *w = only_window(&p);
    // Armed once the window's reader has taken the start's END, so the
    // opener's reader is the one that meets it.
    links_hold_t got = LINKS_HOLD_WAITING;
    check(pump(&p, until_child_hold_ends, &got, false), "arrival: the window's first tell taken");
    __atomic_store_n(&s_reader_fail, 1, __ATOMIC_RELEASE);
    check(links_post(w->page->t, links_parent(w->page->t), "https://b.test", "*", pack_of("m"), 1, NULL, 0) == LINKS_OK,
          "arrival: a post up");
    check(pump(&p, until_ended, &token, false), "arrival: the link ends");
    links_info_t info = info_of(p.t, token);
    check(info.end == LINKS_END_BROKEN && info.rule == LINKS_RULE_NO_MEMORY, "arrival: broken, no memory");
    check(pump(&p, until_quiet, NULL, true), "arrival: every thread ends");
    page_end(&p);
    // A thread that will not start: the window is ended.
    page_init(&p, "opener");
    p.mode = SPAWN_FAKE;
    p.t = links_make(&p.env);
    check(links_open(p.t, &ask, &token) == LINKS_OPENED, "thread: open");
    s_thread_fail = 1;
    links_turn(p.t, page_now(&p));
    check(info_of(p.t, token).state == LINKS_FREE && p.kills == 1, "thread: no reader, the window is killed");
    page_end(&p);
}

// ── Leaving ──────────────────────────────────────────────────────────────

static bool until_flushed(Page *p, void *arg)
{
    (void)arg;
    return links_flushed(p->t);
}

static void leave_case(void)
{
    Page p;
    page_init(&p, "opener");
    p.t = links_make(&p.env);
    links_token_t a, b;
    links_open_ask_t ask = ask_for("https://b.test/", "");
    check(links_open(p.t, &ask, &a) == LINKS_OPENED && links_open(p.t, &ask, &b) == LINKS_OPENED, "leave: two");
    check(pump(&p, until_state, &a, false) && pump(&p, until_state, &b, false), "leave: both open");
    links_token_t asking;
    check(links_open(p.t, &ask, &asking) == LINKS_OPENED, "leave: one asking");
    links_leave(p.t);
    check(info_of(p.t, asking).state == LINKS_FREE, "leave: what never started goes");
    check(pump(&p, until_flushed, NULL, false), "leave: every writer finishes");
    check(pump(&p, until_quiet, NULL, true), "leave: the windows are orphaned and every thread ends");
    page_end(&p);
}

// Every thread a case started is joined and its handle closed by its end.
static void handles_closed(const char *which)
{
    unsigned open = thread_handles_open();
    if (open) fprintf(stderr, "  %s: %u thread handles open\n", which, open);
    check(open == 0, "every thread handle is closed by the end of its case");
}

// ── The jar over the links ───────────────────────────────────────────────

// The cookies set before a window is opened, while it is asked for and
// before a post all reach it ahead of the post; nothing comes back.
static void jar_order_case(void)
{
    Page p;
    page_init(&p, "opener");
    p.t = links_make(&p.env);
    jar_set(&p, "sid=1");
    links_token_t token;
    links_open_ask_t ask = ask_for("https://b.test/", "");
    ask.opener_policy = 3;
    check(links_open(p.t, &ask, &token) == LINKS_OPENED, "jar order: open");
    check(p.jar->watches == 0 && !p.jar->watching, "jar order: a link not yet started does not watch");
    check(links_post(p.t, token, "https://a.test", "*", pack_of("early"), 5, NULL, 0) == LINKS_OK, "jar order: a post asked");
    check(links_navigate(p.t, token, "https://b.test/instead", false, "", 0, "https://a.test", false, NULL) == LINKS_OK,
          "jar order: a navigate asked");
    jar_set(&p, "asking=2");
    links_turn(p.t, page_now(&p));
    check(p.jar->watches == 1 && p.jar->watching, "jar order: the first link watches the jar from its start");
    Window *w = only_window(&p);
    Page *c = w ? w->page : NULL;
    check(c && c->t && (c->start.hello.bits & OWL_HELLO_JAR), "jar order: HELLO says a tell follows");
    if (!c || !c->t) return;
    char address[OWL_ADDRESS_MAX + 1];
    span_copy(address, c->start.navigate.address);
    check(c->start.navigate.opener_policy == 3 && strcmp(address, "https://b.test/instead") == 0,
          "jar order: the start NAVIGATE carries the policy asked, through a navigate while asking");
    uint64_t now = page_now(c);
    check(links_hold(c->t, now) == LINKS_HOLD_WAITING, "jar order: the first load waits");
    check(links_wake_us(c->t) <= now + (uint64_t)LINKS_JAR_MS * 1000, "jar order: its deadline is a wake");
    unsigned one = 1, two = 2, three = 3;
    check(pump(&p, until_child_messages, &one, false), "jar order: the early post arrives");
    check(c->jar_at_message == 2 && fake_has(c->jar, "sid=1") && fake_has(c->jar, "asking=2"),
          "jar order: the start's tell went ahead of the post asked with it");
    check(links_hold(c->t, page_now(c)) == LINKS_HOLD_END && links_hold(c->t, page_now(c)) == LINKS_HOLD_NONE,
          "jar order: the wait ends at END, answered once");
    links_counts_t counts;
    links_counts(c->t, &counts);
    check(counts.hold_end == 1 && counts.hold_ended == 0 && counts.hold_late == 0, "jar order: and counted");
    jar_set(&p, "late=3");
    check(links_post(p.t, token, "https://a.test", "*", pack_of("hi"), 2, NULL, 0) == LINKS_OK, "jar order: a post");
    check(pump(&p, until_child_messages, &two, false) && c->jar_at_message == 3 && fake_has(c->jar, "late=3"),
          "jar order: a cookie set before a post is applied before the post is reachable");
    // The same value again changes nothing there.
    jar_set(&p, "sid=1");
    check(links_post(p.t, token, "https://a.test", "*", pack_of("re"), 2, NULL, 0) == LINKS_OK, "jar order: a third post");
    check(pump(&p, until_child_messages, &three, false), "jar order: it arrives");
    // Turns enough for the window to tell what it heard, were it to.
    for (int i = 0; i < 40; i++) {
        page_pass(&p);
        windows_pass(&p, false);
        nap_ms(10);
    }
    links_info_t up = info_of(p.t, token), down = info_of(c->t, links_parent(c->t));
    check(up.jar_told_records == 3 && up.jar_told_changes == 4, "jar order: the opener's counts");
    check(down.jar_heard_records == 3 && down.jar_heard_changes == 4 && down.jar_same == 1 && down.jar_dropped == 0 &&
              c->jar->n == 3,
          "jar order: the window's counts, the value set again changing nothing");
    check(p.jar->n == 4 && up.jar_heard_records == 0 && down.jar_told_records == 0,
          "jar order: nothing heard is told back");
    check(p.jar->told_calls > 0 && p.jar->told_oldest == p.jar->tells, "jar order: the jar hears what every link has");
    check(close_now(&p, token) == LINKS_OK && pump(&p, until_slot_free, &token, false), "jar order: closed");
    check(p.jar->unwatches == 1 && !p.jar->watching, "jar order: the last link's end unwatches the jar");
    page_end(&p);
}

// Paced at the turn, at once ahead of a post and a navigate and on asking,
// not ahead of a focus; a tell short of memory answers FULL and moves
// nothing.
static void jar_pace_case(void)
{
    Page p;
    page_init(&p, "opener");
    p.mode = SPAWN_FAKE;
    p.clock_us = 1000000;
    p.t = links_make(&p.env);
    links_token_t token;
    links_open_ask_t ask = ask_for("https://b.test/", "");
    check(links_open(p.t, &ask, &token) == LINKS_OPENED, "jar pace: open");
    links_turn(p.t, p.clock_us);
    Window *w = only_window(&p);
    uint8_t hello[512];
    fake_write(w, hello, fake_hello(hello, OWL_ROLE_OPENED, OWL_VERSION));
    check(pump(&p, until_state, &token, false), "jar pace: open link");
    check(info_of(p.t, token).jar_told_records == 1 && info_of(p.t, token).jar_told_changes == 0,
          "jar pace: an empty jar is told one empty END at the start");
    // The pace counts from that tell.
    p.clock_us += (uint64_t)LINKS_TELL_MS * 1000;
    uint64_t base = p.clock_us;
    jar_set(&p, "a=1");
    check(links_wake_us(p.t) <= p.clock_us, "jar pace: a change past the pace wakes the turn now");
    links_turn(p.t, p.clock_us);
    check(info_of(p.t, token).jar_told_records == 2, "jar pace: the turn tells");
    p.clock_us += 100000;
    jar_set(&p, "b=2");
    links_turn(p.t, p.clock_us);
    check(info_of(p.t, token).jar_told_records == 2, "jar pace: not again within LINKS_TELL_MS");
    check(links_wake_us(p.t) == base + (uint64_t)LINKS_TELL_MS * 1000, "jar pace: the next tell is a wake");
    p.clock_us = base + (uint64_t)LINKS_TELL_MS * 1000;
    links_turn(p.t, p.clock_us);
    check(info_of(p.t, token).jar_told_records == 3 && links_wake_us(p.t) == UINT64_MAX,
          "jar pace: told at LINKS_TELL_MS, and nothing owed after");
    p.clock_us += 10000;
    jar_set(&p, "c=3");
    check(links_tell_all(p.t) == 1 && info_of(p.t, token).jar_told_records == 4,
          "jar pace: asked for every link, told whatever the pace, and the link counted");
    jar_set(&p, "d=4");
    check(links_focus(p.t, token) == LINKS_OK && info_of(p.t, token).jar_told_records == 4,
          "jar pace: a focus does not tell");
    check(links_navigate(p.t, token, "https://b.test/2", false, "", 0, "https://a.test", false, NULL) == LINKS_OK &&
              info_of(p.t, token).jar_told_records == 5,
          "jar pace: a navigate tells first");
    jar_set(&p, "e=5");
    p.jar->tell_fails = 1;
    uint64_t full = info_of(p.t, token).full;
    uint8_t *pack = pack_of("x");
    check(links_post(p.t, token, "https://a.test", "*", pack, 1, NULL, 0) == LINKS_IS_FULL, "jar pace: a tell short of memory: FULL");
    free(pack);
    check(info_of(p.t, token).jar_told_records == 5 && info_of(p.t, token).full == full + 1,
          "jar pace: counted once, nothing told");
    check(links_post(p.t, token, "https://a.test", "*", pack_of("y"), 1, NULL, 0) == LINKS_OK &&
              info_of(p.t, token).jar_told_records == 6 && info_of(p.t, token).jar_told_changes == 5,
          "jar pace: then told from where it was");
    window_close_ends(w);
    w->exited = true;
    check(pump(&p, until_slot_free, &token, false), "jar pace: the link ends");
    page_end(&p);
}

// A JAR that does not fit the send bound answers FULL, and the post behind
// it; the cursor stays, so the tell ahead of CLOSE, which the bound does not
// hold, carries the change.
static void jar_full_case(void)
{
    Page p;
    page_init(&p, "opener");
    p.mode = SPAWN_FAKE;
    p.env.close_ms = 60000;
    p.t = links_make(&p.env);
    links_token_t token;
    links_open_ask_t ask = ask_for("https://b.test/", "");
    check(links_open(p.t, &ask, &token) == LINKS_OPENED, "jar full: open");
    links_turn(p.t, page_now(&p));
    Window *w = only_window(&p);
    uint8_t hello[512];
    fake_write(w, hello, fake_hello(hello, OWL_ROLE_OPENED, OWL_VERSION));
    check(pump(&p, until_state, &token, false), "jar full: open link");
    static char address[8001];
    memcpy(address, "https://b.test/", 15);
    memset(address + 15, 'a', sizeof(address) - 16);
    unsigned queued = 0;
    while (queued < 4096 && links_navigate(p.t, token, address, false, "", 0, "https://a.test", false, NULL) == LINKS_OK) queued++;
    while (queued < 8192 && links_focus(p.t, token) == LINKS_OK) queued++;
    static const char kBig[] = "big=vvvvvvvvvvvvvvvvvvvvvvvvvvvvvvvvvvvvvv";
    jar_set(&p, kBig);
    uint64_t full = info_of(p.t, token).full;
    uint8_t *pack = pack_of("p");
    check(links_post(p.t, token, "https://a.test", "*", pack, 1, NULL, 0) == LINKS_IS_FULL, "jar full: the post behind it is FULL");
    free(pack);
    links_info_t info = info_of(p.t, token);
    // One record told before: the start's empty END.
    check(info.jar_told_records == 1 && info.full == full + 1, "jar full: the JAR not queued, counted once");
    check(close_now(&p, token) == LINKS_OK && info_of(p.t, token).jar_told_records == 2,
          "jar full: the tell ahead of CLOSE is queued at the bound");
    size_t jar_length = OWL_JAR_HEAD_BYTES + 2 + sizeof(kBig) - 1;
    uint8_t last[256];
    check(read_to_end(w, last, jar_length + OWL_HEADER_BYTES), "jar full: the stream read to its end");
    check(last[4] == OWL_JAR && last[12] == 0 && last[13] == sizeof(kBig) - 1 &&
              memcmp(last + 15, kBig, sizeof(kBig) - 1) == 0 && last[jar_length + 4] == OWL_CLOSE,
          "jar full: the change the FULL left is told, then CLOSE");
    window_close_ends(w);
    w->exited = true;
    check(pump(&p, until_slot_free, &token, false), "jar full: the link ends");
    page_end(&p);
}

typedef struct {
    Page *page;
    links_token_t token;
} LinkOf;

static bool until_link_open(Page *p, void *arg)
{
    (void)p;
    LinkOf *l = arg;
    return state_of(l->page->t, l->token) == LINKS_OPEN;
}

static bool until_link_free(Page *p, void *arg)
{
    (void)p;
    LinkOf *l = arg;
    return info_of(l->page->t, l->token).token != l->token;
}

static bool until_has(Page *p, void *arg)
{
    (void)p;
    return fake_has(((Page *)arg)->jar, "g=1");
}

// Three windows in a chain: the grandchild's change reaches the opener
// through the window between, and no jar hears it back.
static void jar_chain_case(void)
{
    Page a;
    page_init(&a, "opener");
    a.t = links_make(&a.env);
    links_token_t tb, tc;
    links_open_ask_t ask = ask_for("https://b.test/", "");
    check(links_open(a.t, &ask, &tb) == LINKS_OPENED && pump(&a, until_state, &tb, false), "jar chain: a opens b");
    Page *b = only_window(&a)->page;
    ask = ask_for("https://c.test/", "");
    check(links_open(b->t, &ask, &tc) == LINKS_OPENED, "jar chain: b opens c");
    LinkOf bc = {b, tc};
    check(pump(&a, until_link_open, &bc, false), "jar chain: c's link open");
    Page *c = only_window(b)->page;
    jar_set(c, "g=1");
    check(pump(&a, until_has, &a, false), "jar chain: c's change reaches a");
    for (int i = 0; i < 40; i++) {
        page_pass(&a);
        windows_pass(&a, false);
        nap_ms(10);
    }
    check(fake_has(b->jar, "g=1") && a.jar->n == 1 && b->jar->n == 1 && c->jar->n == 1,
          "jar chain: each jar holds it once");
    // Each link down the chain was told one empty END at its start, and
    // nothing of g=1.
    check(info_of(c->t, links_parent(c->t)).jar_heard_records == 1 &&
              info_of(c->t, links_parent(c->t)).jar_heard_changes == 0 && info_of(b->t, tc).jar_told_changes == 0 &&
              info_of(a.t, tb).jar_told_changes == 0 && info_of(b->t, links_parent(b->t)).jar_told_records == 1 &&
              info_of(b->t, links_parent(b->t)).jar_told_changes == 1,
          "jar chain: told on up the chain, never back");
    check(close_now(b, tc) == LINKS_OK && pump(&a, until_link_free, &bc, false), "jar chain: b closes c");
    page_end(&a);
}

static bool until_hold_ends(Page *p, void *arg)
{
    links_hold_t *h = arg;
    *h = links_hold(p->t, (uint64_t)now_us());
    return *h != LINKS_HOLD_WAITING;
}

static bool until_jar_has(Page *p, void *arg) { return fake_has(p->jar, arg); }

// An opener with nothing stamped still says a tell follows: the cookie it
// sets while the link is asked for is in the window's jar before its first
// load.
static void jar_bit_case(void)
{
    Page p;
    page_init(&p, "opener");
    p.t = links_make(&p.env);
    links_token_t token;
    links_open_ask_t ask = ask_for("https://b.test/", "");
    check(links_open(p.t, &ask, &token) == LINKS_OPENED, "jar bit: open");
    jar_set(&p, "asking=1");
    links_turn(p.t, page_now(&p));
    Window *w = only_window(&p);
    Page *c = w ? w->page : NULL;
    check(c && c->t && (c->start.hello.bits & OWL_HELLO_JAR), "jar bit: HELLO says a tell follows from an empty jar");
    if (!c || !c->t) return;
    links_hold_t got = LINKS_HOLD_WAITING;
    check(pump(&p, until_child_hold_ends, &got, false) && got == LINKS_HOLD_END && fake_has(c->jar, "asking=1"),
          "jar bit: the first load waits for the cookie set while asking");
    page_end(&p);
}

typedef struct {
    Page *page;
    const char *text;
} JarWant;

static bool until_page_jar_has(Page *p, void *arg)
{
    (void)p;
    const JarWant *w = arg;
    return fake_has(w->page->jar, w->text);
}

// The running window in `p`'s table whose process is neither `a` nor `b`.
static Window *window_besides(Page *p, int64_t a, int64_t b)
{
    for (int i = 0; i < MAX_WINDOWS; i++) {
        Window *w = &p->windows[i];
        if (w->used && !w->exited && w->page && w->pid != a && w->pid != b) return w;
    }
    return NULL;
}

// A slot reused while the jar stays watched: a cookie its last occupant
// brought is marked with the slot's number, and the new window's first
// tell carries it all the same.
static void jar_reuse_case(void)
{
    Page a;
    page_init(&a, "opener");
    a.t = links_make(&a.env);
    links_token_t tb, td, te;
    links_open_ask_t ask = ask_for("https://b.test/", "");
    check(links_open(a.t, &ask, &tb) == LINKS_OPENED && pump(&a, until_state, &tb, false), "jar reuse: b opens");
    Window *wb = only_window(&a);
    Page *b = wb->page;
    int64_t pb = wb->pid;
    check(links_open(a.t, &ask, &td) == LINKS_OPENED && pump(&a, until_state, &td, false), "jar reuse: d opens");
    Window *wd = window_besides(&a, pb, -1);
    check(wd != NULL, "jar reuse: d's page");
    if (!wd) return;
    Page *d = wd->page;
    int64_t pd = wd->pid;
    jar_set(b, "s=1");
    JarWant opener_has = {&a, "s=1"}, d_has = {d, "s=1"};
    check(pump(&a, until_page_jar_has, &opener_has, false) && pump(&a, until_page_jar_has, &d_has, false),
          "jar reuse: b's cookie reaches the opener, and d through it");
    check(close_now(&a, tb) == LINKS_OK && pump(&a, until_slot_free, &tb, false), "jar reuse: b closed");
    check(a.jar->watching, "jar reuse: d keeps the jar watched");
    check(links_open(a.t, &ask, &te) == LINKS_OPENED && (te & 15) == (tb & 15) && pump(&a, until_state, &te, false),
          "jar reuse: e opens in b's slot");
    Window *we = window_besides(&a, pb, pd);
    check(we != NULL, "jar reuse: e's page");
    if (!we) return;
    JarWant e_has = {we->page, "s=1"};
    check(pump(&a, until_page_jar_has, &e_has, false), "jar reuse: e's first tell carries b's cookie");
    page_end(&a);
}

// A NAVIGATE from the opener, written to the opened window's pipe.
static size_t put_navigate(uint8_t *out, size_t cap, const char *address)
{
    owl_navigate_t nv = {.address = {(const uint8_t *)address, (uint32_t)strlen(address)},
                         .initiator = {(const uint8_t *)"http://o.test", 13}};
    return owl_put_navigate(out, cap, &nv);
}

// The opened window's first load waits: for END, not for a JAR without
// it; for the link's end; or until LINKS_JAR_MS. A NAVIGATE the opener
// sent while it waits supersedes it, applied in the turn that also brings
// END (window.open(url) then w.location = a second address) or alone, and
// so does a navigation the window begins itself (links_hold_supersede).
static void jar_hold_cases(void)
{
    static const links_hold_t kWant[] = {LINKS_HOLD_END,        LINKS_HOLD_ENDED,      LINKS_HOLD_LATE,
                                         LINKS_HOLD_SUPERSEDED, LINKS_HOLD_SUPERSEDED, LINKS_HOLD_SUPERSEDED,
                                         LINKS_HOLD_ENDED};
    for (int how = 0; how < 7; how++) {
        Opened *o = calloc(1, sizeof(*o));
        o->hello_bits = OWL_HELLO_JAR;
        check(opened_make(o, true), "hold: made");
        Page *p = &o->page;
        uint64_t now = (uint64_t)now_us();
        check(links_hold(p->t, now) == LINKS_HOLD_WAITING, "hold: the first load waits");
        check(links_wake_us(p->t) > now && links_wake_us(p->t) <= now + (uint64_t)LINKS_JAR_MS * 1000,
              "hold: its deadline is a wake");
        links_hold_t got = LINKS_HOLD_WAITING;
        if (how == 0) {
            uint8_t bytes[64];
            size_t n = owl_put_jar_head(bytes, sizeof(bytes), 0, 5);
            memcpy(bytes + n, "\x03\x00x=1", 5);
            n += 5;
            check(write(o->down[1], bytes, n) == (ssize_t)n, "hold: a JAR");
            check(opened_until(o, until_jar_has, "x=1"), "hold: applied");
            check(links_hold(p->t, (uint64_t)now_us()) == LINKS_HOLD_WAITING, "hold: a JAR without END keeps it");
            n = owl_put_jar_head(bytes, sizeof(bytes), OWL_JAR_END, 5);
            memcpy(bytes + n, "\x03\x00y=2", 5);
            n += 5;
            check(write(o->down[1], bytes, n) == (ssize_t)n, "hold: the JAR marked END");
            check(opened_until(o, until_hold_ends, &got) && fake_has(p->jar, "y=2"),
                  "hold: ends with its changes applied");
        } else if (how == 1) {
            close(o->down[1]);
            o->down[1] = -1;
            check(opened_until(o, until_hold_ends, &got), "hold: ends");
        } else if (how == 2) {
            got = links_hold(p->t, now + (uint64_t)LINKS_JAR_MS * 1000);
        } else if (how == 6) {
            // A severed link delivers nothing more, so the wait is over at
            // once, while the slot still stands to write its SEVER.
            check(links_policy_sever(p->t) == 1, "hold: the link severed");
            got = links_hold(p->t, now);
        } else if (how == 5) {
            // The window begins a navigation of its own, then END arrives.
            links_hold_supersede(p->t);
            uint8_t bytes[16];
            size_t n = owl_put_jar_head(bytes, sizeof(bytes), OWL_JAR_END, 0);
            check(write(o->down[1], bytes, n) == (ssize_t)n, "hold: END after the window's own navigation");
            check(opened_until(o, until_hold_ends, &got) && p->navigates == 0,
                  "hold: ends, the opener having navigated nothing");
        } else {
            uint8_t bytes[700];
            size_t n = 0;
            if (how == 3) n = owl_put_jar_head(bytes, sizeof(bytes), OWL_JAR_END, 0);
            n += put_navigate(bytes + n, sizeof(bytes) - n, "http://o.test/two");
            check(write(o->down[1], bytes, n) == (ssize_t)n, "hold: a NAVIGATE while it waits");
            check(opened_until(o, until_hold_ends, &got), "hold: ends");
            check(p->navigates == 1 && strcmp(p->navigate_address, "http://o.test/two") == 0,
                  "hold: the NAVIGATE is made");
            check(links_wake_us(p->t) == UINT64_MAX, "hold: its deadline is no longer a wake");
        }
        check(got == kWant[how] && links_hold(p->t, now) == LINKS_HOLD_NONE, "hold: the end, answered once");
        // Answered, the hold is past superseding.
        links_hold_supersede(p->t);
        check(links_hold(p->t, now) == LINKS_HOLD_NONE, "hold: a navigation after the answer supersedes nothing");
        links_counts_t counts;
        links_counts(p->t, &counts);
        check(counts.hold_end == (how == 0) && counts.hold_ended == (how == 1 || how == 6) &&
                  counts.hold_late == (how == 2) && counts.hold_superseded == (how >= 3 && how <= 5),
              "hold: counted by its end");
        if (o->down[1] >= 0) close(o->down[1]);
        int64_t by = now_us() + 5000000;
        while (!table_empty(p->t) && now_us() < by) {
            page_pass(p);
            nap_ms(1);
        }
        bool ended = table_empty(p->t);
        check(ended, "hold: its threads end");
        if (ended) links_free(p->t);
        check(p->jar->unwatches == 1, "hold: the jar unwatched");
        close(o->up[0]);
        free(o);
    }
}

static bool until_both_orphaned(Page *p, void *arg)
{
    (void)arg;
    unsigned done = 0;
    for (int i = 0; i < MAX_WINDOWS; i++) {
        Window *w = &p->windows[i];
        if (!w->used || !w->page) continue;
        if (!w->page->t) {
            done++;
            continue;
        }
        links_mirror_t m;
        links_state(w->page->t, links_parent(w->page->t), &m);
        done += m.closed && fake_has(w->page->jar, "s=1");
    }
    return done == 2;
}

// An opener's policy switching severs every link, its changes told first;
// an opened window's severs its parent.
static void jar_policy_cases(void)
{
    Page p;
    page_init(&p, "opener");
    p.t = links_make(&p.env);
    links_token_t t1, t2;
    links_open_ask_t ask = ask_for("https://b.test/", "");
    check(links_open(p.t, &ask, &t1) == LINKS_OPENED && links_open(p.t, &ask, &t2) == LINKS_OPENED,
          "policy: two windows");
    check(pump(&p, until_state, &t1, false) && pump(&p, until_state, &t2, false), "policy: both open");
    check(p.jar->watches == 1, "policy: the jar watched once for both");
    jar_set(&p, "s=1");
    check(links_policy_sever(p.t) == 2 && state_of(p.t, t1) == LINKS_SEVERED && state_of(p.t, t2) == LINKS_SEVERED,
          "policy: every link severed");
    // After the start's empty END, the change: told first.
    check(info_of(p.t, t1).jar_told_records == 2 && info_of(p.t, t2).jar_told_records == 2 &&
              info_of(p.t, t1).jar_told_changes == 1 && info_of(p.t, t2).jar_told_changes == 1,
          "policy: each told first");
    links_counts_t counts;
    links_counts(p.t, &counts);
    check(counts.severed_by_policy == 2 && links_policy_sever(p.t) == 0, "policy: counted, and none left");
    check(pump(&p, until_both_orphaned, NULL, false), "policy: both windows heard the change, then the SEVER");
    page_end(&p);

    Page q;
    page_init(&q, "opener");
    q.t = links_make(&q.env);
    links_token_t t;
    ask = ask_for("https://b.test/", "");
    ask.opener_policy = 2;
    check(links_open(q.t, &ask, &t) == LINKS_OPENED && pump(&q, until_state, &t, false), "policy: a window");
    Page *c = only_window(&q)->page;
    check(c->start.navigate.opener_policy == 2, "policy: a start nothing navigated since carries the policy asked");
    jar_set(c, "up=1");
    check(links_policy_sever(c->t) == 1, "policy: the opened window severs its parent");
    links_mirror_t m;
    links_state(c->t, links_parent(c->t), &m);
    check(m.closed, "policy: its opener reads null");
    check(pump(&q, until_ended, &t, false) && info_of(q.t, t).end == LINKS_END_SEVERED && fake_has(q.jar, "up=1"),
          "policy: the opener hears the change, then the SEVER");
    page_end(&q);

    // On the wire: SEVER says why.
    Page f;
    page_init(&f, "opener");
    f.mode = SPAWN_FAKE;
    f.t = links_make(&f.env);
    ask = ask_for("https://b.test/", "");
    check(links_open(f.t, &ask, &t) == LINKS_OPENED, "policy: a fake window");
    links_turn(f.t, page_now(&f));
    Window *w = only_window(&f);
    uint8_t hello[512];
    fake_write(w, hello, fake_hello(hello, OWL_ROLE_OPENED, OWL_VERSION));
    check(pump(&f, until_state, &t, false) && links_policy_sever(f.t) == 1, "policy: severed");
    uint8_t last[13];
    check(read_to_end(w, last, sizeof(last)) && last[4] == OWL_SEVER && last[12] == OWL_SEVER_POLICY,
          "policy: SEVER's why is the policy");
    window_close_ends(w);
    w->exited = true;
    check(pump(&f, until_slot_free, &t, false), "policy: the fake window's link ends");
    page_end(&f);
}

// Cookies off: the jar will not watch, so nothing is told and HELLO says
// nothing follows; the next link asks again at its start.
static void jar_off_case(void)
{
    Page p;
    page_init(&p, "opener");
    p.mode = SPAWN_FAKE;
    p.jar->refuse_watch = true;
    jar_set(&p, "x=1");
    p.t = links_make(&p.env);
    links_token_t token;
    links_open_ask_t ask = ask_for("https://b.test/", "");
    check(links_open(p.t, &ask, &token) == LINKS_OPENED && p.jar->watches == 0, "jar off: open");
    links_turn(p.t, page_now(&p));
    check(p.jar->watches == 1 && !p.jar->watching, "jar off: started, the jar not watched");
    links_start_t *start = malloc(sizeof(*start));
    links_start_read(only_window(&p)->in, start);
    check(start->ok && !(start->hello.bits & OWL_HELLO_JAR), "jar off: HELLO says no tell follows");
    free(start);
    check(info_of(p.t, token).jar_told_records == 0, "jar off: nothing told");
    links_token_t other;
    check(links_open(p.t, &ask, &other) == LINKS_OPENED, "jar off: the next link");
    links_turn(p.t, page_now(&p));
    check(p.jar->watches == 2, "jar off: the next link asks again");
    page_end(&p);
}

// The longest change a tell carries crosses in one JAR.
static void jar_longest_case(void)
{
    static uint8_t longest[LINKS_JAR_CAP - 2];
    memset(longest, 'L', sizeof(longest));
    Page p;
    page_init(&p, "opener");
    p.t = links_make(&p.env);
    fake_add(p.jar, longest, sizeof(longest), 0, true);
    links_token_t token;
    links_open_ask_t ask = ask_for("https://b.test/", "");
    check(links_open(p.t, &ask, &token) == LINKS_OPENED && pump(&p, until_state, &token, false), "jar longest: open");
    Page *c = only_window(&p)->page;
    int64_t by = now_us() + 5000000;
    while (c->jar->n == 0 && now_us() < by) {
        page_pass(&p);
        windows_pass(&p, false);
        nap_ms(1);
    }
    check(c->jar->n == 1 && c->jar->changes[0].length == sizeof(longest) &&
              c->jar->changes[0].hash == fake_hash(longest, sizeof(longest)) &&
              info_of(p.t, token).jar_told_records == 1,
          "jar longest: one JAR, whole");
    page_end(&p);
}

// ── Lanes: a MessagePort across the link (WINDOW_OPEN.md § WO.6) ────────

static bool until_log(Page *p, void *arg)
{
    const char *want = arg;
    return strstr(p->lane_log, want) != NULL;
}

static bool until_child_log(Page *p, void *arg)
{
    Window *w = only_window(p);
    return w && w->page && until_log(w->page, arg);
}

// The opened window's page has answered its first LATER.
static bool until_child_later(Page *p, void *arg)
{
    (void)arg;
    Window *w = only_window(p);
    return w && w->page && w->page->port_later == 2;
}

static bool until_child_ended(Page *p, void *arg)
{
    (void)arg;
    Window *w = only_window(p);
    return w && w->page && w->page->ended == 1;
}

// The newest window's parent link ended broken by a lane's rule, read from
// its slot or, once freed, from what the slot's last link came to.
static bool until_child_broken(Page *p, void *arg)
{
    uint32_t rule = arg != NULL ? *(const uint32_t *)arg : LINKS_RULE_LANE;
    Window *w = only_window(p);
    if (!w || !w->page || !w->page->t) return false;
    links_info_t info;
    links_info(w->page->t, 0, &info);
    if (info.state == LINKS_FREE && !links_last(w->page->t, 0, &info)) return false;
    return info.end == LINKS_END_BROKEN && info.rule == rule;
}

// A PORT whose lanes the page could not close back for want of memory
// breaks the link with LINKS_RULE_NO_MEMORY: nothing would tell those
// closes again.
static void lanes_lost_case(void)
{
    Page p;
    page_init(&p, "opener");
    p.t = links_make(&p.env);
    links_open_ask_t ask = ask_for("https://b.test/", "");
    links_token_t token;
    check(links_open(p.t, &ask, &token) == LINKS_OPENED, "lanes lost: open");
    check(pump(&p, until_state, &token, false), "lanes lost: the link opens");
    Page *c = only_window(&p)->page;
    c->port_answer = LINKS_PORT_LOST;
    check(links_port_post(p.t, token, 2, pack_of("lost"), 4, NULL, 0) == LINKS_OK &&
          links_port_post(p.t, token, 2, pack_of("after"), 5, NULL, 0) == LINKS_OK, "lanes lost: a PORT");
    uint32_t rule = LINKS_RULE_NO_MEMORY;
    check(pump(&p, until_child_broken, &rule, false), "lanes lost: the link breaks for want of memory");
    check(strstr(c->lane_log, "P2:after") == NULL, "lanes lost: nothing behind the break is heard");
    check(pump(&p, until_ended, &token, false), "lanes lost: the opener's end ends too");
    check(pump(&p, until_slot_free, &token, true), "lanes lost: the slot is freed");
    page_end(&p);
}

static void lanes_case(void)
{
    Page p;
    page_init(&p, "opener");
    p.t = links_make(&p.env);
    links_open_ask_t ask = ask_for("https://b.test/", "");
    links_token_t token;
    check(links_open(p.t, &ask, &token) == LINKS_OPENED, "lanes: open");
    uint32_t lane = 99;
    check(links_lane(p.t, token, &lane) == LINKS_IS_CLOSED && lane == 0, "lanes: a window not started gives no lane");
    check(pump(&p, until_state, &token, false), "lanes: the link opens");
    Page *c = only_window(&p)->page;
    links_token_t up = links_parent(c->t);
    uint32_t a, b, x, y;
    check(links_lane(p.t, token, &a) == LINKS_OK && links_lane(p.t, token, &b) == LINKS_OK && a == 2 && b == 4,
          "lanes: the opener's lanes, its bit 0, never 0");
    check(links_lane(c->t, up, &x) == LINKS_OK && links_lane(c->t, up, &y) == LINKS_OK && x == 3 && y == 5,
          "lanes: the opened window's, its bit 1");
    // A message and the two messages waiting on its port, in one ask, read
    // in order: the message first, each PORT once it is taken.
    links_port_record_t follow[2] = {{a, pack_of("w1"), 2}, {a, pack_of("w2"), 2}};
    check(links_post(p.t, token, "https://a.test", "*", pack_of("take"), 4, follow, 2) == LINKS_OK,
          "lanes: a message with its port's waiting messages behind it");
    check(pump(&p, until_child_log, "P2:w2 ", false), "lanes: all three arrive");
    check(strcmp(c->lane_log, "M P2:w1 P2:w2 ") == 0, "lanes: in order, the PORTs behind the message");
    // Each way on the lane.
    check(links_port_post(c->t, up, a, pack_of("back"), 4, NULL, 0) == LINKS_OK, "lanes: the opened window posts");
    check(pump(&p, until_log, "P2:back ", false), "lanes: the opener hears it");
    links_port_record_t more = {x, pack_of("f"), 1};
    check(links_port_post(p.t, token, a, pack_of("again"), 5, &more, 1) == LINKS_OK, "lanes: a PORT with one behind");
    check(pump(&p, until_child_log, "P3:f ", false) && strstr(c->lane_log, "P2:again P3:f ") != NULL,
          "lanes: both, in order");
    // What the page answers is counted: no lane, a relay dropped full.
    c->port_answer = LINKS_PORT_NO_LANE;
    check(links_port_post(p.t, token, 8, pack_of("n"), 1, NULL, 0) == LINKS_OK, "lanes: a PORT for no lane");
    check(pump(&p, until_child_log, "P8:n ", false), "lanes: heard");
    c->port_answer = LINKS_PORT_FULL;
    check(links_port_post(p.t, token, 8, pack_of("r"), 1, NULL, 0) == LINKS_OK, "lanes: a PORT relayed full");
    check(pump(&p, until_child_log, "P8:r ", false), "lanes: heard");
    c->port_answer = LINKS_PORT_HEARD;
    // A PORT the page cannot take now stays at the head, and what follows
    // waits behind it.
    // It is asked again at a deadline the page's wait meets, not at a bell.
    c->port_later = 3;
    uint64_t frozen = (uint64_t)now_us();
    c->clock_us = frozen;
    check(links_port_post(p.t, token, a, pack_of("later"), 5, NULL, 0) == LINKS_OK &&
          links_port_close(p.t, token, a) == LINKS_OK, "lanes: a PORT asked again, a PORT_CLOSE behind it");
    check(pump(&p, until_child_later, NULL, false), "lanes: the page answers LATER");
    // Both records are across before the bell is counted.
    for (int i = 0; i < 25; i++) {
        page_pass(&p);
        windows_pass(&p, false);
        nap_ms(2);
    }
    uint64_t due = frozen + (uint64_t)LINKS_LATER_MS * 1000;
    check(c->port_later == 2 && links_wake_us(c->t) == due,
          "lanes: not asked again before its deadline, which is the page's wake");
    unsigned rings = __atomic_load_n(&c->rings, __ATOMIC_RELAXED);
    c->clock_us = due;
    page_pass(c);
    check(c->port_later == 1 && __atomic_load_n(&c->rings, __ATOMIC_RELAXED) == rings &&
          links_wake_us(c->t) == due + (uint64_t)LINKS_LATER_MS * 1000,
          "lanes: asked again at the deadline, with no bell, and a new deadline");
    c->clock_us = 0;
    check(pump(&p, until_child_log, "C2 ", false) && strstr(c->lane_log, "P2:later C2 ") != NULL && c->port_later == 0,
          "lanes: the PORT once the page takes it, then the close");
    check(links_wake_us(c->t) == UINT64_MAX || links_wake_us(c->t) > (uint64_t)now_us(),
          "lanes: a PORT taken leaves no deadline behind");
    c->close_known = false;
    check(links_port_close(p.t, token, 12) == LINKS_OK, "lanes: a PORT_CLOSE for no lane");
    check(pump(&p, until_child_log, "C12 ", false), "lanes: heard");
    links_info_t pi = info_of(p.t, token), ci;
    links_info(c->t, 0, &ci);
    check(pi.lanes_opened == 2 && pi.lanes_closed == 2 && pi.port_out == 7 && pi.port_in == 1,
          "lanes: the opener's counts");
    check(ci.lanes_opened == 2 && ci.lanes_closed == 2 && ci.port_in == 7 && ci.port_out == 1 &&
          ci.port_no_lane == 2 && ci.port_full == 1 && ci.port_later == 3 && pi.port_later == 0,
          "lanes: the opened window's counts");
    // A follow is held to the send bound with its record: past it the whole
    // ask is refused and nothing queued; within it, all of it is taken.
    size_t half = OWL_PACK_MAX / 2;
    uint8_t *big[3] = {calloc(1, half), calloc(1, half), calloc(1, half)}, *small = pack_of("s");
    links_port_record_t three[3] = {{a, big[0], half}, {a, big[1], half}, {a, big[2], half}};
    uint64_t out_before = info_of(p.t, token).port_out, full_before = info_of(p.t, token).full;
    check(links_port_post(p.t, token, a, small, 1, three, 3) == LINKS_IS_FULL &&
          info_of(p.t, token).port_out == out_before && info_of(p.t, token).full == full_before + 1,
          "lanes: a follow past the bound refuses the whole ask, counted full");
    check(links_post(p.t, token, "https://a.test", "*", small, 1, three, 3) == LINKS_IS_FULL,
          "lanes: and so does a message's");
    free(big[1]);
    free(big[2]);
    check(links_port_post(p.t, token, a, small, 1, three, 1) == LINKS_OK && info_of(p.t, token).port_out == out_before + 2,
          "lanes: one within it is taken whole");
    check(pump(&p, until_child_log, "P2:s P2: ", false), "lanes: both heard, in order");
    // Refusals take nothing: a follow out of owl's bounds, a closed lane 0.
    uint8_t *kept = pack_of("kept"), *kept2 = pack_of("k2");
    links_port_record_t bad = {0, kept2, 2};
    check(links_post(p.t, token, "https://a.test", "*", kept, 4, &bad, 1) == LINKS_IS_FULL &&
          links_port_post(p.t, token, a, kept, 4, &bad, 1) == LINKS_IS_FULL &&
          links_port_post(p.t, token, 0, kept, 4, NULL, 0) == LINKS_IS_CLOSED &&
          links_port_close(p.t, token, 0) == LINKS_IS_CLOSED, "lanes: refused whole, the packs the caller's");
    free(kept);
    free(kept2);
    // A PORT the page finds against a lane's rule breaks the link, which
    // ends as broken and is told ended once.
    c->port_answer = LINKS_PORT_BROKEN;
    check(links_port_post(p.t, token, 6, pack_of("bad"), 3, NULL, 0) == LINKS_OK &&
          links_port_post(p.t, token, 6, pack_of("after"), 5, NULL, 0) == LINKS_OK, "lanes: a PORT that breaks a rule");
    check(pump(&p, until_child_ended, NULL, false), "lanes: the link is told ended");
    check(strstr(c->lane_log, "P6:after") == NULL, "lanes: nothing behind the break is heard");
    check(pump(&p, until_ended, &token, false), "lanes: the opener's end ends too");
    check(pump(&p, until_child_broken, NULL, false), "lanes: the opened window's link ends broken");
    check(c->ended == 1 && c->ended_token == up, "lanes: told ended once, for its link");
    check(p.ended == 1 && p.ended_token == token, "lanes: the opener's link told ended once");
    check(links_lane(p.t, token, &lane) == LINKS_IS_CLOSED && lane == 0, "lanes: an ended link gives no lane");
    check(pump(&p, until_slot_free, &token, true), "lanes: the slot is freed");
    check(p.ended == 1, "lanes: and is not told again");
    page_end(&p);
}

int main(void)
{
    // SIGPIPE keeps its default: a write that finds no reader ends the suite.
    shim_bell_cases();
    loopback_case(), handles_closed("loopback");
    sever_case(false), handles_closed("sever by context");
    sever_case(true), handles_closed("sever by cluster");
    closing_name_case(), handles_closed("closing name");
    close_order_case(40), handles_closed("close order");
    sever_order_case(40), handles_closed("sever order");
    sever_held_case(), handles_closed("sever held");
    window_filed_case(), handles_closed("window-filed");
    refusal_cases(), handles_closed("refusals");
    unlinked_case(), handles_closed("unlinked");
    posted_cases(), handles_closed("posted");
    posted_question_cases(), handles_closed("posted question");
    posted_largest_case(), handles_closed("posted largest");
    limit_case(), handles_closed("limit");
    broken_cases(), handles_closed("broken");
    opened_cases(), handles_closed("opened");
    hello_deadline_case(false), handles_closed("hello deadline");
    hello_deadline_case(true), handles_closed("hello deadline, drips");
    close_kill_case(false), handles_closed("close kill");
    close_kill_case(true), handles_closed("close in time");
    reaped_row_case(), handles_closed("reaped row");
    killed_mid_write_case(), handles_closed("killed mid-write");
    drain_close_case(), handles_closed("drain");
    message_taken_case(true, false), handles_closed("taken, a NAVIGATE behind");
    message_taken_case(true, true), handles_closed("taken, a NAVIGATE behind, the window open");
    message_taken_case(false, false), handles_closed("taken, the end behind");
    state_release_case(), handles_closed("state release");
    send_bound_case(false), handles_closed("send bound, CLOSE");
    send_bound_case(true), handles_closed("send bound, SEVER");
    no_memory_end_case(), handles_closed("no memory");
    sever_closing_case(SEVER_BY_CONTEXT, true), handles_closed("sever closing, context");
    sever_closing_case(SEVER_BY_CLUSTER, true), handles_closed("sever closing, cluster");
    sever_closing_case(SEVER_BY_POLICY, true), handles_closed("sever closing, policy");
    sever_closing_case(SEVER_BY_CONTEXT, false), handles_closed("sever, then close, context");
    sever_closing_case(SEVER_BY_CLUSTER, false), handles_closed("sever, then close, cluster");
    sever_closing_case(SEVER_BY_POLICY, false), handles_closed("sever, then close, policy");
    javascript_case(), handles_closed("javascript");
    receive_bound_case(1, 1000, LINKS_RECEIVE_RECORDS), handles_closed("receive bound, records");
    receive_bound_case(128 << 10, 200, (LINKS_RECEIVE_BYTES >> 17)), handles_closed("receive bound, bytes");
    stalled_case(true), handles_closed("stalled, leaving");
    stalled_case(false), handles_closed("stalled, severed");
    state_case(), handles_closed("state");
    allocation_cases(), handles_closed("allocation");
    leave_case(), handles_closed("leave");
    jar_order_case(), handles_closed("jar order");
    jar_pace_case(), handles_closed("jar pace");
    jar_full_case(), handles_closed("jar full");
    jar_chain_case(), handles_closed("jar chain");
    jar_hold_cases(), handles_closed("jar hold");
    jar_bit_case(), handles_closed("jar bit");
    jar_reuse_case(), handles_closed("jar reuse");
    jar_policy_cases(), handles_closed("jar policy");
    jar_off_case(), handles_closed("jar off");
    jar_longest_case(), handles_closed("jar longest");
    lanes_case(), handles_closed("lanes");
    lanes_lost_case(), handles_closed("lanes lost");
    admission_cases(), handles_closed("admission");
    question_linked_cases(), handles_closed("question linked");
    question_unlinked_cases(), handles_closed("question unlinked");
    question_limit_case(), handles_closed("question limit");
    check(threads_live() == 0, "no thread outlives its case");
    check(s_copy_violations == 0, "no copy was read with patience");
    printf("links: %u checks, %u failed\n", checks, failures);
    return failures != 0;
}
