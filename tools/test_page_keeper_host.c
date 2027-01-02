// test_page_keeper_host — the lane that writes a kept page
// (userland/apps/yonder/page_keeper.c) on real threads, driven by
// tools/test_page_keeper_host.sh under ThreadSanitizer and under ASan/UBSan.
// The disk is a table of files the write op fills, holds or refuses, and it
// judges each write as it comes: none on the window's thread, and no index
// that names a file which is not there.
//  1  ORDER: every file before the index that names it, the lines in the
//     order they were handed over, a resource that did not come a line alone.
//  2  A BURST behind one slow write costs one index write.
//  3  A RESOURCE'S WRITE FAILS: nothing later of that page is written, its
//     state says what the disk holds, and another page's jobs go on.
//  4  THE INDEX'S WRITE FAILS: the same.
//  5  THE PAGE'S BYTES: written fresh, one there already fails the page, a
//     page of no bytes is an empty file.
//  6  TWO PAGES INTERLEAVED: each index holds its own lines.
//  7  THE BUDGET: a resource past it waits for the disk, is counted, and
//     nothing is dropped; one larger than the budget is taken alone.
//  8  A PAGE DROPPED with jobs out is written to its end, then let go.
//  9  THE WAIT returns with everything handed over on the disk.
// 10  THE THREAD ends when nothing waits, a later resource starts another,
//     and each batch rings; no thread fails the page, and the next is tried.
// 11  A FAILURE THE WINDOW TELLS lets go what waits of the page.
// 12  THE WINDOW READS and hands over while the thread writes.
// 13  EVERY ALLOCATION REFUSED in turn: the page is whole or says why not,
//     and nothing leaks.
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "os64/mem.h"
#include "os64/proc.h"
#include "os64/str.h"
#include "os64/thread.h"
#include "page_keeper.h"

static unsigned s_checks, s_failed;
#define CHECK(cond, ...)                                                                                       \
    do {                                                                                                       \
        s_checks++;                                                                                            \
        if (!(cond)) {                                                                                         \
            s_failed++;                                                                                        \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                        \
            printf(__VA_ARGS__);                                                                               \
            printf("\n");                                                                                      \
        }                                                                                                      \
    } while (0)

// ── The system the lane runs on ─────────────────────────────────────────

static atomic_long s_live, s_asked;
static atomic_long s_refuse_at;         // the allocation refused, counted from 1; 0 refuses none
static void *taken(void *at)
{
    if (at != NULL)
        atomic_fetch_add(&s_live, 1);
    return at;
}
static bool refused(void)
{
    return atomic_fetch_add(&s_asked, 1) + 1 == atomic_load(&s_refuse_at);
}
void *os64_malloc(size_t n) { return refused() ? NULL : taken(malloc(n)); }
void *os64_calloc(size_t count, size_t size) { return refused() ? NULL : taken(calloc(count, size)); }
void *os64_realloc(void *at, size_t n)
{
    if (refused())
        return NULL;
    void *next = realloc(at, n);
    return at == NULL ? taken(next) : next;
}
void os64_free(void *at)
{
    if (at != NULL)
        atomic_fetch_sub(&s_live, 1);
    free(at);
}
void *os64_memcpy(void *to, const void *from, size_t n) { return memcpy(to, from, n); }
size_t os64_strlen(const char *s) { return strlen(s); }
int32_t os64_snprintf(char *out, size_t cap, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int n = vsnprintf(out, cap, format, args);
    va_end(args);
    return n;
}
void os64_yield(void) { sched_yield(); }

typedef struct { pthread_t thread; int64_t (*fn)(void *); void *arg; bool used, open; } HostThread;
static HostThread s_threads[8192];
static int s_nthreads, s_joined, s_closed;      // the window thread's
static bool s_no_threads;
static void *host_thread(void *arg)
{
    HostThread *t = arg;
    (void)t->fn(t->arg);
    return NULL;
}
int64_t os64_thread_named(int64_t (*fn)(void *), void *arg, const char *name)
{
    CHECK(name != NULL && name[0] != '\0', "a thread has a name");
    if (s_no_threads)
        return -1;
    if (s_nthreads == (int)(sizeof(s_threads) / sizeof(s_threads[0])))
        abort();
    HostThread *t = &s_threads[s_nthreads];
    *t = (HostThread){.fn = fn, .arg = arg, .used = true, .open = true};
    if (pthread_create(&t->thread, NULL, host_thread, t) != 0)
        abort();
    return s_nthreads++;
}
int64_t os64_thread_join(int32_t handle, int64_t *retval)
{
    (void)retval;
    CHECK(handle >= 0 && handle < s_nthreads && s_threads[handle].used, "a join names a thread, once");
    s_threads[handle].used = false;
    s_joined++;
    return pthread_join(s_threads[handle].thread, NULL);
}
// A join leaves the thread's handle open, and a close gives it back.
int64_t os64_close(int32_t handle)
{
    CHECK(handle >= 0 && handle < s_nthreads && !s_threads[handle].used && s_threads[handle].open,
          "a close gives back a joined thread's handle, once");
    s_threads[handle].open = false;
    s_closed++;
    return 0;
}

// ── The disk ────────────────────────────────────────────────────────────

#define HEADER "# a header\n"
#define FILES 4096
typedef struct { char path[64]; char *bytes; size_t n; unsigned writes; } File;
static pthread_mutex_t s_disk = PTHREAD_MUTEX_INITIALIZER;
static File s_files[FILES];
static int s_nfiles;
static unsigned s_on_window, s_early;   // writes on the window's thread; indexes naming an absent file
static const char *s_fail_at;           // the path whose write is refused
static pthread_t s_window;
static atomic_bool s_hold;              // writes wait while set
static atomic_int s_held, s_rings;

static File *file_at(const char *path)
{
    for (int i = 0; i < s_nfiles; i++)
        if (strcmp(s_files[i].path, path) == 0)
            return &s_files[i];
    return NULL;
}

// An index as the lane writes one: its header, then `<file>\n` or `-\n`
// (a resource that did not come) a line.
static void index_judged(const char *path, const char *text, size_t n)
{
    size_t at = strlen(HEADER);
    if (n < at || memcmp(text, HEADER, at) != 0) {
        s_early++;
        return;
    }
    while (at < n) {
        const char *end = memchr(text + at, '\n', n - at);
        if (end == NULL) {
            s_early++;
            return;
        }
        char file[128];
        snprintf(file, sizeof(file), "%.*s%.*s", (int)(strrchr(path, '/') + 1 - path), path,
                 (int)(end - text - at), text + at);
        if (text[at] != '-' && file_at(file) == NULL)
            s_early++;
        at = (size_t)(end - text) + 1;
    }
}

static bool disk_write(const char *path, const void *bytes, size_t n, bool fresh)
{
    if (atomic_load(&s_hold)) {
        atomic_fetch_add(&s_held, 1);
        while (atomic_load(&s_hold))
            sched_yield();
        atomic_fetch_sub(&s_held, 1);
    }
    pthread_mutex_lock(&s_disk);
    s_on_window += pthread_equal(pthread_self(), s_window) != 0;
    File *f = file_at(path);
    bool ok = !(s_fail_at != NULL && strcmp(path, s_fail_at) == 0) && !(fresh && f != NULL);
    if (ok) {
        if (strcmp(strrchr(path, '/'), "/index") == 0)
            index_judged(path, bytes, n);
        if (f == NULL) {
            if (s_nfiles == FILES)
                abort();
            f = &s_files[s_nfiles++];
            snprintf(f->path, sizeof(f->path), "%s", path);
        }
        free(f->bytes);
        f->bytes = malloc(n + 1);
        memcpy(f->bytes, bytes, n);
        f->bytes[n] = '\0';
        f->n = n;
        f->writes++;
    }
    pthread_mutex_unlock(&s_disk);
    return ok;
}
static void disk_ring(void) { atomic_fetch_add(&s_rings, 1); }
static const yonder_page_keeper_ops_t kOps = {disk_write, disk_ring};

// The readings below are made with the lane waited for, or held.
static const char *disk_text(const char *path)
{
    pthread_mutex_lock(&s_disk);
    File *f = file_at(path);
    const char *text = f != NULL ? f->bytes : NULL;
    pthread_mutex_unlock(&s_disk);
    return text;
}
static bool disk_is(const char *path, const char *text)
{
    const char *there = disk_text(path);
    return there != NULL && strcmp(there, text) == 0;
}
static unsigned disk_writes(const char *path)
{
    pthread_mutex_lock(&s_disk);
    File *f = file_at(path);
    unsigned writes = f != NULL ? f->writes : 0;
    pthread_mutex_unlock(&s_disk);
    return writes;
}

static long s_live_before;
static yonder_page_keeper_t *begun(void)
{
    for (int i = 0; i < s_nfiles; i++)
        free(s_files[i].bytes);
    memset(s_files, 0, sizeof(s_files));
    s_nfiles = 0;
    s_fail_at = NULL;
    atomic_store(&s_rings, 0);
    s_live_before = atomic_load(&s_live);
    return yonder_page_keeper_new(&kOps);
}
static void ended(yonder_page_keeper_t *lane, const char *what)
{
    yonder_page_keeper_free(lane);
    CHECK(atomic_load(&s_live) == s_live_before, "%s: everything is let go (%ld)", what,
          atomic_load(&s_live) - s_live_before);
    CHECK(s_joined == s_nthreads && s_closed == s_nthreads, "%s: every thread is joined and its handle given back",
          what);
    CHECK(s_on_window == 0, "%s: no write is made on the window's thread", what);
    CHECK(s_early == 0, "%s: no index names a file that is not there", what);
}
static void hold(void) { atomic_store(&s_hold, true); }
static void held_by_thread(void)
{
    while (atomic_load(&s_held) == 0)
        sched_yield();
}
static void let_on(void) { atomic_store(&s_hold, false); }

static yonder_kept_state_t state_of(const yonder_kept_page_t *page)
{
    yonder_kept_state_t now;
    yonder_kept_page_state(page, &now);
    return now;
}

// The resource `number`, its bytes `text` (NULL: it did not come).
static bool keep(yonder_kept_page_t *page, int number, const char *text)
{
    char file[16];
    snprintf(file, sizeof(file), "%d.js", number);
    const char *line = text != NULL ? file : "-";
    yonder_kept_job_t *job = yonder_kept_job_new(page, file, strlen(line) + 1, text, text != NULL ? strlen(text) : 0);
    if (job == NULL)
        return false;
    snprintf(yonder_kept_job_line(job), strlen(line) + 2, "%s\n", line);
    return yonder_kept_job_submit(job);
}
static bool keep_page(yonder_kept_page_t *page, const char *text)
{
    char *bytes = text != NULL ? os64_malloc(strlen(text) + 1) : NULL;
    if (bytes != NULL)
        memcpy(bytes, text, strlen(text) + 1);
    return yonder_kept_page_bytes(page, bytes, text != NULL ? strlen(text) : 0);
}

// ── The cases ───────────────────────────────────────────────────────────

static void case_order(void)
{
    yonder_page_keeper_t *lane = begun();
    yonder_kept_page_t *page = yonder_kept_page_new(lane, "/k/a.d", "/k/a.html", HEADER);
    CHECK(keep(page, 1, "one") && keep(page, 2, NULL) && keep(page, 3, "three") && keep(page, 4, ""),
          "1: four resources are taken");
    yonder_page_keeper_wait(lane);
    yonder_kept_state_t now = state_of(page);
    CHECK(now.lines == 4 && !now.bytes && now.failed == NULL && now.out == 0, "1: four lines are done");
    CHECK(disk_is("/k/a.d/1.js", "one") && disk_is("/k/a.d/3.js", "three") && disk_is("/k/a.d/4.js", "") &&
          disk_text("/k/a.d/2.js") == NULL, "1: each that came has its file, an empty one too");
    CHECK(disk_is("/k/a.d/index", HEADER "1.js\n-\n3.js\n4.js\n"), "1: the lines stand in the order asked");
    yonder_kept_page_drop(page);
    ended(lane, "1");
}

static void case_burst(void)
{
    yonder_page_keeper_t *lane = begun();
    yonder_kept_page_t *page = yonder_kept_page_new(lane, "/k/a.d", "/k/a.html", HEADER);
    hold();
    CHECK(keep(page, 1, "x"), "2: the first is taken");
    held_by_thread();
    for (int i = 2; i <= 100; i++)
        keep(page, i, "x");
    CHECK(state_of(page).out == 100 && yonder_page_keeper_out(lane) == 100 && state_of(page).lines == 0,
          "2: a hundred are out, and none is said to be done");
    let_on();
    yonder_page_keeper_wait(lane);
    CHECK(state_of(page).lines == 100 && yonder_page_keeper_out(lane) == 0, "2: all are done");
    CHECK(disk_writes("/k/a.d/index") == 2, "2: one index for the first and one for the burst behind it (%u)",
          disk_writes("/k/a.d/index"));
    yonder_kept_page_drop(page);
    ended(lane, "2");
}

static void case_write_fails(void)
{
    yonder_page_keeper_t *lane = begun();
    yonder_kept_page_t *a = yonder_kept_page_new(lane, "/k/a.d", "/k/a.html", HEADER);
    yonder_kept_page_t *b = yonder_kept_page_new(lane, "/k/b.d", "/k/b.html", HEADER);
    keep(a, 1, "one");
    yonder_page_keeper_wait(lane);
    s_fail_at = "/k/a.d/3.js";
    hold();
    keep(a, 2, "two");
    held_by_thread();
    keep(a, 3, "three");
    keep(a, 4, "four");
    keep(b, 1, "one");
    keep_page(a, "<p>");
    let_on();
    yonder_page_keeper_wait(lane);
    yonder_kept_state_t now = state_of(a);
    CHECK(now.failed != NULL && strcmp(now.failed, YONDER_KEPT_FAILED_STEP) == 0 && now.out == 0,
          "3: the page says a step failed");
    CHECK(now.lines == 2 && disk_is("/k/a.d/index", HEADER "1.js\n2.js\n"), "3: its lines are the index's (%u)",
          (unsigned)now.lines);
    CHECK(disk_text("/k/a.d/4.js") == NULL && disk_text("/k/a.html") == NULL && !now.bytes,
          "3: nothing later of it is written");
    CHECK(state_of(b).lines == 1 && state_of(b).failed == NULL && disk_is("/k/b.d/index", HEADER "1.js\n"),
          "3: another page's go on");
    CHECK(!keep(a, 5, "five") && !keep_page(a, "x") && state_of(a).out == 0, "3: nothing more of it is taken");
    yonder_kept_page_drop(a);
    yonder_kept_page_drop(b);
    ended(lane, "3");
}

static void case_index_fails(void)
{
    yonder_page_keeper_t *lane = begun();
    yonder_kept_page_t *page = yonder_kept_page_new(lane, "/k/a.d", "/k/a.html", HEADER);
    keep(page, 1, "one");
    yonder_page_keeper_wait(lane);
    s_fail_at = "/k/a.d/index";
    keep(page, 2, "two");
    yonder_page_keeper_wait(lane);
    s_fail_at = NULL;
    yonder_kept_state_t now = state_of(page);
    CHECK(now.failed != NULL && now.lines == 1 && disk_is("/k/a.d/index", HEADER "1.js\n"),
          "4: the lines said are the ones the index on the disk holds");
    CHECK(!keep(page, 3, "three") && disk_text("/k/a.d/3.js") == NULL, "4: nothing more of it is written");
    yonder_kept_page_drop(page);
    ended(lane, "4");
}

static void case_page_bytes(void)
{
    yonder_page_keeper_t *lane = begun();
    yonder_kept_page_t *a = yonder_kept_page_new(lane, "/k/a.d", "/k/a.html", HEADER);
    yonder_kept_page_t *b = yonder_kept_page_new(lane, "/k/b.d", "/k/b.html", HEADER);
    yonder_kept_page_t *c = yonder_kept_page_new(lane, "/k/c.d", "/k/a.html", HEADER);
    hold();
    CHECK(keep_page(a, "<p>hello") && !state_of(a).bytes, "5: bytes taken are not yet said to be kept");
    let_on();
    CHECK(keep_page(b, NULL) && keep_page(c, "<p>other"), "5: a page of none, and one whose name is taken, are taken");
    yonder_page_keeper_wait(lane);
    CHECK(state_of(a).bytes && state_of(a).failed == NULL && disk_is("/k/a.html", "<p>hello"),
          "5: the first is there as it was handed over, never written over");
    CHECK(state_of(b).bytes && disk_is("/k/b.html", ""), "5: a page of no bytes is an empty file");
    CHECK(!state_of(c).bytes && state_of(c).failed != NULL, "5: a name already there fails the page");
    CHECK(disk_text("/k/a.d/index") == NULL, "5: bytes alone write no index");
    yonder_kept_page_drop(a);
    yonder_kept_page_drop(b);
    yonder_kept_page_drop(c);
    ended(lane, "5");
}

static void case_interleaved(void)
{
    yonder_page_keeper_t *lane = begun();
    yonder_kept_page_t *a = yonder_kept_page_new(lane, "/k/a.d", "/k/a.html", HEADER);
    yonder_kept_page_t *b = yonder_kept_page_new(lane, "/k/b.d", "/k/b.html", HEADER);
    hold();
    keep(a, 1, "a1");
    held_by_thread();
    keep(b, 1, "b1");
    keep(a, 2, "a2");
    keep(a, 3, NULL);
    keep(b, 2, "b2");
    let_on();
    yonder_page_keeper_wait(lane);
    CHECK(disk_is("/k/a.d/index", HEADER "1.js\n2.js\n-\n") && disk_is("/k/b.d/index", HEADER "1.js\n2.js\n"),
          "6: each index holds its own lines");
    CHECK(state_of(a).lines == 3 && state_of(b).lines == 2 && disk_is("/k/b.d/1.js", "b1"), "6: and says so");
    yonder_kept_page_drop(a);
    yonder_kept_page_drop(b);
    ended(lane, "6");
}

static void *let_on_soon(void *arg)
{
    (void)arg;
    held_by_thread();
    for (int i = 0; i < 2000; i++)
        sched_yield();
    let_on();
    return NULL;
}
// A resource of `n` bytes.
static bool keep_large(yonder_kept_page_t *page, int number, const char *bytes, size_t n)
{
    char file[16];
    snprintf(file, sizeof(file), "%d.js", number);
    yonder_kept_job_t *job = yonder_kept_job_new(page, file, strlen(file) + 1, bytes, n);
    if (job == NULL)
        return false;
    snprintf(yonder_kept_job_line(job), strlen(file) + 2, "%s\n", file);
    return yonder_kept_job_submit(job);
}
static void case_budget(void)
{
    yonder_page_keeper_t *lane = begun();
    yonder_kept_page_t *page = yonder_kept_page_new(lane, "/k/a.d", "/k/a.html", HEADER);
    size_t most = YONDER_PAGE_KEEPER_BYTES;
    char *large = calloc(1, most + 1);
    hold();
    CHECK(keep_large(page, 1, large, most / 2) && keep_large(page, 2, large, most / 2 - 4096) &&
          yonder_page_keeper_waits(lane) == 0, "7: what fits does not wait");
    pthread_t soon;
    pthread_create(&soon, NULL, let_on_soon, NULL);
    CHECK(keep_large(page, 3, large, 8192) && yonder_page_keeper_waits(lane) == 1,
          "7: what does not waits for the disk, and is counted");
    CHECK(disk_text("/k/a.d/1.js") != NULL && disk_text("/k/a.d/2.js") != NULL,
          "7: what was held is on the disk before it goes on");
    pthread_join(soon, NULL);
    yonder_page_keeper_wait(lane);
    CHECK(keep_large(page, 4, large, most + 1) && yonder_page_keeper_waits(lane) == 1,
          "7: one larger than the budget is taken when nothing is held");
    CHECK(keep_large(page, 5, large, 1), "7: and the one after it is taken");
    yonder_page_keeper_wait(lane);
    CHECK(state_of(page).lines == 5 && state_of(page).failed == NULL, "7: nothing is dropped");
    pthread_mutex_lock(&s_disk);
    CHECK(file_at("/k/a.d/4.js")->n == most + 1 && file_at("/k/a.d/2.js")->n == most / 2 - 4096,
          "7: and each is whole");
    pthread_mutex_unlock(&s_disk);
    free(large);
    yonder_kept_page_drop(page);
    ended(lane, "7");
}

static void case_dropped(void)
{
    yonder_page_keeper_t *lane = begun();
    yonder_kept_page_t *page = yonder_kept_page_new(lane, "/k/a.d", "/k/a.html", HEADER);
    hold();
    keep(page, 1, "one");
    held_by_thread();
    keep(page, 2, "two");
    keep_page(page, "<p>");
    yonder_kept_page_drop(page);
    let_on();
    yonder_page_keeper_wait(lane);
    CHECK(disk_is("/k/a.d/index", HEADER "1.js\n2.js\n") && disk_is("/k/a.html", "<p>"),
          "8: a page dropped is written to its end");
    page = yonder_kept_page_new(lane, "/k/b.d", "/k/b.html", HEADER);
    yonder_kept_page_drop(page);
    yonder_kept_page_drop(NULL);
    ended(lane, "8");
}

static void case_leaving(void)
{
    yonder_page_keeper_t *lane = begun();
    yonder_kept_page_t *page = yonder_kept_page_new(lane, "/k/a.d", "/k/a.html", HEADER);
    for (int i = 1; i <= 300; i++)
        keep(page, i, "x");
    keep_page(page, "<p>");
    yonder_kept_page_drop(page);
    yonder_page_keeper_free(lane);
    CHECK(disk_text("/k/a.d/300.js") != NULL && disk_text("/k/a.html") != NULL, "9: the last handed over is there");
    unsigned lines = 0;
    for (const char *at = disk_text("/k/a.d/index"); at != NULL && *at != '\0'; at++)
        lines += *at == '\n';
    CHECK(lines == 301, "9: and the index names them all (%u)", lines);
    ended(NULL, "9");
}

static void case_thread(void)
{
    yonder_page_keeper_t *lane = begun();
    int before = s_nthreads;
    yonder_page_keeper_wait(lane);
    yonder_page_keeper_reap(lane);
    yonder_page_keeper_reap(NULL);
    yonder_page_keeper_wait(NULL);
    CHECK(s_nthreads == before && yonder_page_keeper_out(NULL) == 0 && yonder_page_keeper_waits(NULL) == 0,
          "10: no thread is there before something is kept");
    yonder_kept_page_t *page = yonder_kept_page_new(lane, "/k/a.d", "/k/a.html", HEADER);
    keep(page, 1, "one");
    while (s_joined < s_nthreads) {     // it ends by itself, and a reap joins it
        sched_yield();
        yonder_page_keeper_reap(lane);
    }
    CHECK(s_nthreads == before + 1 && atomic_load(&s_rings) == 1, "10: one thread, one batch, one ring");
    keep(page, 2, "two");
    yonder_page_keeper_wait(lane);
    CHECK(s_nthreads == before + 2 && atomic_load(&s_rings) == 2 && state_of(page).lines == 2,
          "10: a later resource starts another");
    s_no_threads = true;
    CHECK(!keep(page, 3, "three"), "10: with no thread it is not taken");
    yonder_kept_state_t now = state_of(page);
    CHECK(now.failed != NULL && strcmp(now.failed, YONDER_KEPT_NO_THREAD) == 0 && now.out == 0 && now.lines == 2 &&
          yonder_page_keeper_out(lane) == 0, "10: and the page says why");
    s_no_threads = false;
    yonder_kept_page_t *next = yonder_kept_page_new(lane, "/k/b.d", "/k/b.html", HEADER);
    CHECK(keep(next, 1, "one"), "10: the next page is tried");
    yonder_page_keeper_wait(lane);
    CHECK(state_of(next).lines == 1 && disk_is("/k/b.d/index", HEADER "1.js\n"), "10: and kept");
    yonder_kept_page_drop(page);
    yonder_kept_page_drop(next);
    ended(lane, "10");
}

static void case_window_fails(void)
{
    yonder_page_keeper_t *lane = begun();
    yonder_kept_page_t *page = yonder_kept_page_new(lane, "/k/a.d", "/k/a.html", HEADER);
    hold();
    keep(page, 1, "one");
    held_by_thread();
    keep(page, 2, "two");
    yonder_kept_page_fail(page, YONDER_KEPT_TOO_LARGE);
    yonder_kept_page_fail(page, YONDER_KEPT_NO_MEMORY);
    let_on();
    yonder_page_keeper_wait(lane);
    yonder_kept_state_t now = state_of(page);
    CHECK(now.out == 0 && disk_text("/k/a.d/2.js") == NULL && disk_text("/k/a.d/index") == NULL && now.lines == 0,
          "11: what waited is let go");
    CHECK(strcmp(now.failed, YONDER_KEPT_TOO_LARGE) == 0, "11: the first reason stands");
    yonder_kept_page_drop(page);
    ended(lane, "11");
}

static void case_together(void)
{
    yonder_page_keeper_t *lane = begun();
    for (int round = 0; round < 40; round++) {
        char folder[32], html[32];
        snprintf(folder, sizeof(folder), "/k/%d.d", round);
        snprintf(html, sizeof(html), "/k/%d.html", round);
        yonder_kept_page_t *page = yonder_kept_page_new(lane, folder, html, HEADER);
        uint32_t lines = 0;
        bool grew = true;
        for (int i = 1; i <= 50; i++) {
            keep(page, i, "x");
            yonder_kept_state_t now = state_of(page);
            grew = grew && now.lines >= lines && now.lines <= (uint32_t)i;
            lines = now.lines;
            if (i % 9 == 0)
                yonder_page_keeper_reap(lane);
        }
        keep_page(page, "<p>");
        CHECK(grew, "12: the lines said only grow, and never pass what was handed over");
        if (round % 2 == 0) {
            yonder_page_keeper_wait(lane);
            CHECK(state_of(page).lines == 50 && state_of(page).bytes, "12: all of a page is kept");
        }
        yonder_kept_page_drop(page);
    }
    ended(lane, "12");
}

// Everything a page does, for the allocation refused at `at` (0: none).
// Answers how many it asked for.
static long swept(long at)
{
    atomic_store(&s_asked, 0);
    atomic_store(&s_refuse_at, at);
    yonder_page_keeper_t *lane = begun();
    yonder_kept_page_t *page = yonder_kept_page_new(lane, "/k/a.d", "/k/a.html", HEADER);
    bool taken_all = page != NULL;
    for (int i = 1; i <= 4 && page != NULL; i++) {
        taken_all = keep(page, i, "some bytes") && taken_all;
        yonder_page_keeper_wait(lane);
    }
    if (page != NULL) {
        char *bytes = malloc(1);        // the caller's allocation is not one of these
        atomic_fetch_add(&s_live, 1);
        *bytes = 'p';
        taken_all = yonder_kept_page_bytes(page, bytes, 1) && taken_all;
        yonder_page_keeper_wait(lane);
        yonder_kept_state_t now = state_of(page);
        bool whole = now.failed == NULL;
        CHECK(now.out == 0 && whole == (now.lines == 4 && now.bytes) && (whole || !now.bytes),
              "13: refused at %ld, the page is whole or says it is not", at);
        CHECK(whole || strcmp(now.failed, YONDER_KEPT_NO_MEMORY) == 0, "13: and says it was memory");
        CHECK(whole == taken_all || !whole, "13: a step refused is a page not whole");
    }
    yonder_kept_page_drop(page);
    long asked = atomic_load(&s_asked);
    atomic_store(&s_refuse_at, 0);
    ended(lane, "13");
    return asked;
}
static void case_refused(void)
{
    long asked = swept(0);
    CHECK(asked >= 8, "13: the lane, the page and its jobs ask for memory (%ld)", asked);
    for (long at = 1; at <= asked; at++)
        (void)swept(at);
}

static int cost(void)
{
    enum { ROUNDS = 400 };
    static char bytes[1 << 20];
    memset(bytes, 'x', sizeof(bytes));
    static const size_t kSizes[] = {1 << 10, 16 << 10, 256 << 10, 1 << 20};
    for (size_t k = 0; k < sizeof(kSizes) / sizeof(kSizes[0]); k++) {
        yonder_page_keeper_t *lane = begun();
        yonder_kept_page_t *page = yonder_kept_page_new(lane, "/k/a.d", "/k/a.html", HEADER);
        int64_t spent = 0;
        for (int i = 1; i <= ROUNDS; i++) {
            struct timespec from, to;
            clock_gettime(CLOCK_MONOTONIC, &from);
            keep_large(page, i, bytes, kSizes[k]);
            clock_gettime(CLOCK_MONOTONIC, &to);
            spent += (to.tv_sec - from.tv_sec) * 1000000000ll + to.tv_nsec - from.tv_nsec;
            if (i % 16 == 0)
                yonder_page_keeper_wait(lane);
        }
        printf("%7zu bytes: %6.1f us handed over, %6.1f us a megabyte\n", kSizes[k], (double)spent / ROUNDS / 1000,
               (double)spent / ROUNDS / 1000 * (1 << 20) / (double)kSizes[k]);
        yonder_kept_page_drop(page);
        yonder_page_keeper_free(lane);
    }
    return 0;
}

int main(int argc, char **argv)
{
    s_window = pthread_self();
    if (argc > 1 && strcmp(argv[1], "--cost") == 0)
        return cost();
    case_order();
    case_burst();
    case_write_fails();
    case_index_fails();
    case_page_bytes();
    case_interleaved();
    case_budget();
    case_dropped();
    case_leaving();
    case_thread();
    case_window_fails();
    case_together();
    case_refused();
    yonder_page_keeper_free(begun());   // the disk of the last case
    printf("test_page_keeper_host: %u checks, %u failures\n", s_checks, s_failed);
    return s_failed != 0;
}
