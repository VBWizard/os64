// test_outlive_host — the requests that outlive their page
// (userland/apps/yonder/outlive.c) on real threads, driven by
// tools/test_outlive_host.sh under ThreadSanitizer and under ASan/UBSan:
//  1  THE LANE: jobs run at once up to its threads, the rest wait their
//     turn, each is reaped once in the order it finished, with its product.
//  2  THE BUDGET: 64 KiB a document, counted until the reap; another
//     document has its own; a cancel gives the bytes back at once.
//  3  A CANCEL of a job waiting, running or finished: let go once, never
//     reaped.
//  4  THE REFUSALS: a full lane, no memory, and no thread; with a thread
//     already there, a job no thread could be made for waits for it.
//  5  THE FINISH: it returns as soon as the last job ends, and past its
//     time cancels what is left; every job and product is let go.
//  6  A STORM of submits, cancels and reaps, then a finish.
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "dom/dom.h"
#include "outlive.h"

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

static atomic_long s_live;
static int s_allocs_to_fail = -1;       // the window thread's: that many succeed, then one fails
void *os64_calloc(size_t count, size_t size)
{
    if (s_allocs_to_fail >= 0 && s_allocs_to_fail-- == 0)
        return NULL;
    void *at = calloc(count, size);
    if (at != NULL)
        atomic_fetch_add(&s_live, 1);
    return at;
}
void os64_free(void *at)
{
    if (at != NULL)
        atomic_fetch_sub(&s_live, 1);
    free(at);
}
void os64_yield(void) { sched_yield(); }
int64_t os64_sleep(uint64_t ms)
{
    usleep((useconds_t)(ms * 1000));
    return 0;
}
int64_t os64_micros(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

typedef struct { pthread_t thread; int64_t (*fn)(void *); void *arg; bool used, open; } HostThread;
static HostThread s_threads[4096];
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

// ── A job ───────────────────────────────────────────────────────────────

typedef struct {
    atomic_bool go;             // its run ends when this is set, or it is cancelled
    atomic_int began, ended, cut;
    int released;               // the window thread's
    int product;
} Job;

static atomic_int s_running, s_most, s_rings;

static int64_t job_run(void *job, bool (*cancelled)(void *ctx), void *ctx, void **out)
{
    Job *j = job;
    int now = atomic_fetch_add(&s_running, 1) + 1;
    for (int most = atomic_load(&s_most); now > most && !atomic_compare_exchange_weak(&s_most, &most, now);)
        ;
    atomic_fetch_add(&j->began, 1);
    while (!atomic_load(&j->go))
        if (cancelled(ctx)) {
            atomic_fetch_add(&j->cut, 1);
            break;
        } else {
            sched_yield();
        }
    j->product = 7;
    *out = &j->product;
    atomic_fetch_sub(&s_running, 1);
    atomic_fetch_add(&j->ended, 1);
    return 0;
}
static void job_release(void *job, void *product)
{
    Job *j = job;
    CHECK(product == NULL || product == &j->product, "a product is let go with its own job");
    j->released++;
}
static void job_ring(void) { atomic_fetch_add(&s_rings, 1); }
static const yonder_outlive_ops_t kOps = {job_run, job_release, job_ring};

static void until_equal(atomic_int *at, int want)
{
    int64_t end = os64_micros() + 20000000;
    while (atomic_load(at) != want && os64_micros() < end)
        usleep(200);
    CHECK(atomic_load(at) == want, "waited for %d, have %d", want, atomic_load(at));
}
// The next finished job, waited for.
static Job *reaped(yonder_outlive_t *lane, uint64_t *id)
{
    void *job = NULL, *product = NULL;
    int64_t end = os64_micros() + 20000000;
    while (!yonder_outlive_reap(lane, id, &job, &product)) {
        if (os64_micros() > end) {
            CHECK(false, "nothing came to be reaped");
            return NULL;
        }
        usleep(200);
    }
    CHECK(product == NULL || product == &((Job *)job)->product, "a reap gives the job's own product");
    return job;
}

static void lane_cases(void)
{
    yonder_outlive_t *lane = yonder_outlive_new(&kOps);
    enum { JOBS = YONDER_OUTLIVE_THREADS + 5 };
    static Job jobs[JOBS];
    uint64_t ids[JOBS];
    int rings = atomic_load(&s_rings);
    atomic_store(&s_most, 0);
    for (int i = 0; i < JOBS; i++) {
        ids[i] = yonder_outlive_submit(lane, &jobs[i], 0, 1);
        CHECK(ids[i] != 0 && (ids[i] & YONDER_OUTLIVE_ID) != 0, "job %d is taken, by an id of the lane's", i);
        for (int k = 0; k < i; k++)
            CHECK(ids[k] != ids[i], "ids differ");
    }
    until_equal(&s_running, YONDER_OUTLIVE_THREADS);
    CHECK(yonder_outlive_out(lane) == JOBS, "all are out");
    uint64_t id = 0;
    void *job, *product;
    CHECK(!yonder_outlive_reap(lane, &id, &job, &product), "nothing is finished");
    // They finish in the order they are let go, whatever order they came in.
    static const int order[] = {3, 0, 7, 1};
    for (int i = 0; i < 4; i++) {
        atomic_store(&jobs[order[i]].go, true);
        Job *got = reaped(lane, &id);
        CHECK(got == &jobs[order[i]] && id == ids[order[i]], "job %d is the one reaped", order[i]);
        CHECK(got == NULL || got->released == 0, "a reaped job is the window's to let go");
    }
    until_equal(&s_running, YONDER_OUTLIVE_THREADS);
    for (int i = 0; i < JOBS; i++)
        atomic_store(&jobs[i].go, true);
    for (int i = 4; i < JOBS; i++)
        (void)reaped(lane, &id);
    CHECK(yonder_outlive_out(lane) == 0, "none is out");
    CHECK(atomic_load(&s_most) == YONDER_OUTLIVE_THREADS, "at most %d ran at once, saw %d", YONDER_OUTLIVE_THREADS,
          atomic_load(&s_most));
    for (int i = 0; i < JOBS; i++)
        CHECK(atomic_load(&jobs[i].began) == 1 && atomic_load(&jobs[i].cut) == 0, "job %d ran once, whole", i);
    until_equal(&s_rings, rings + JOBS);
    // A seat whose thread ended and was not joined yet is had again: no reap
    // comes between these, and there are more of them than seats.
    static Job rest[YONDER_OUTLIVE_THREADS * 2];
    for (int i = 0; i < YONDER_OUTLIVE_THREADS * 2; i++) {
        atomic_store(&rest[i].go, true);
        CHECK(yonder_outlive_submit(lane, &rest[i], 0, 1) != 0, "job %d is taken after others ended", i);
        until_equal(&rest[i].ended, 1);
        usleep(1000);
    }
    for (int i = 0; i < YONDER_OUTLIVE_THREADS * 2; i++)
        (void)reaped(lane, &id);
    // A lane gone quiet serves the next job with a thread made for it.
    static Job late = {.go = true};
    CHECK(yonder_outlive_submit(lane, &late, 0, 1) != 0 && reaped(lane, &id) == &late, "a quiet lane still serves");
    yonder_outlive_finish(lane, os64_micros());
    CHECK(s_joined == s_nthreads && s_closed == s_nthreads, "each of %d threads is joined (%d) and closed (%d)",
          s_nthreads, s_joined, s_closed);
}

static void budget_cases(void)
{
    const size_t all = OS64_DOM_OUTLIVING_MAX;
    yonder_outlive_t *lane = yonder_outlive_new(&kOps);
    static Job a, b, c, d, e, f, g;
    uint64_t id, ia = yonder_outlive_submit(lane, &a, 40000, 1);
    CHECK(ia != 0, "40,000 bytes fit");
    CHECK(yonder_outlive_submit(lane, &b, all - 40000 + 1, 1) == 0, "one byte past what is left does not");
    CHECK(b.released == 0, "a refused job stays the caller's");
    CHECK(yonder_outlive_submit(lane, &b, all - 40000, 1) != 0, "what is left does");
    CHECK(yonder_outlive_submit(lane, &c, 1, 1) == 0, "nothing is left for another byte");
    CHECK(yonder_outlive_submit(lane, &c, 0, 1) != 0, "and an empty body goes");
    CHECK(yonder_outlive_submit(lane, &d, all, 2) != 0, "another document has all of its own");
    CHECK(yonder_outlive_submit(lane, &e, all + 1, 3) == 0, "no document has more than that");
    // Finished is not yet given back; reaped is.
    atomic_store(&a.go, true);
    until_equal(&a.ended, 1);
    CHECK(yonder_outlive_submit(lane, &e, 1, 1) == 0, "a finished job holds its bytes until it is reaped");
    CHECK(reaped(lane, &id) == &a, "the finished one is reaped");
    CHECK(yonder_outlive_submit(lane, &e, 40000, 1) != 0, "and its bytes are the document's again");
    // A cancel gives them back at once.
    CHECK(yonder_outlive_submit(lane, &f, 1, 2) == 0, "document 2 has none left");
    uint64_t id2 = 0;
    yonder_outlive_cancel(lane, ia);            // an id no longer out
    yonder_outlive_cancel(lane, 0);
    CHECK(yonder_outlive_out(lane) == 4, "neither cancels anything: %u out", yonder_outlive_out(lane));
    atomic_store(&d.go, true);
    CHECK(reaped(lane, &id) == &d, "document 2's ends");
    id2 = yonder_outlive_submit(lane, &f, all, 2);
    CHECK(id2 != 0 && yonder_outlive_submit(lane, &g, 1, 2) == 0, "and its budget is full again");
    yonder_outlive_cancel(lane, id2);
    CHECK(yonder_outlive_submit(lane, &g, all, 2) != 0, "a cancelled job counts for nothing");
    atomic_store(&b.go, true);
    atomic_store(&c.go, true);
    atomic_store(&e.go, true);
    atomic_store(&g.go, true);
    yonder_outlive_finish(lane, os64_micros() + 20000000);
    CHECK(b.released == 1 && c.released == 1 && e.released == 1 && f.released == 1 && g.released == 1,
          "the finish lets go what it finds");
    CHECK(a.released == 0 && d.released == 0, "and nothing the window reaped");
    // A cancel may come before its run began, which then never does.
    CHECK(atomic_load(&g.cut) == 0 && atomic_load(&f.cut) == atomic_load(&f.began),
          "the cancelled one was cut, and only it");
}

static void cancel_cases(void)
{
    yonder_outlive_t *lane = yonder_outlive_new(&kOps);
    static Job jobs[YONDER_OUTLIVE_THREADS + 2];
    uint64_t ids[YONDER_OUTLIVE_THREADS + 2], id;
    void *job, *product;
    for (int i = 0; i < YONDER_OUTLIVE_THREADS + 2; i++)
        ids[i] = yonder_outlive_submit(lane, &jobs[i], 0, 1);
    until_equal(&s_running, YONDER_OUTLIVE_THREADS);
    // One waiting: it never runs.
    Job *waiting = &jobs[YONDER_OUTLIVE_THREADS];
    yonder_outlive_cancel(lane, ids[YONDER_OUTLIVE_THREADS]);
    // One running: its run ends.
    yonder_outlive_cancel(lane, ids[0]);
    until_equal(&jobs[0].cut, 1);
    // One finished and not reaped.
    atomic_store(&jobs[1].go, true);
    until_equal(&jobs[1].ended, 1);
    usleep(2000);
    yonder_outlive_cancel(lane, ids[1]);
    until_equal(&jobs[YONDER_OUTLIVE_THREADS + 1].began, 1);
    CHECK(yonder_outlive_out(lane) == YONDER_OUTLIVE_THREADS - 1, "three are out no more: %u",
          yonder_outlive_out(lane));
    int64_t end = os64_micros() + 20000000;
    do {
        CHECK(!yonder_outlive_reap(lane, &id, &job, &product), "none of the three is reaped");
        usleep(200);
    } while (jobs[0].released + jobs[1].released + waiting->released < 3 && os64_micros() < end);
    CHECK(atomic_load(&waiting->began) == 0, "the one that waited never ran");
    CHECK(jobs[0].released == 1 && jobs[1].released == 1 && waiting->released == 1, "each was let go, once");
    yonder_outlive_finish(lane, os64_micros());
    for (int i = 0; i < YONDER_OUTLIVE_THREADS + 2; i++)
        CHECK(jobs[i].released == 1, "job %d let go %d times", i, jobs[i].released);
}

static void refusal_cases(void)
{
    static Job jobs[YONDER_OUTLIVE_MAX + 1];
    uint64_t id;
    yonder_outlive_t *lane = yonder_outlive_new(&kOps);
    for (int i = 0; i < YONDER_OUTLIVE_MAX; i++)
        CHECK(yonder_outlive_submit(lane, &jobs[i], 0, 1) != 0, "job %d of a full lane is taken", i);
    CHECK(yonder_outlive_submit(lane, &jobs[YONDER_OUTLIVE_MAX], 0, 1) == 0, "one past it is refused");
    atomic_store(&jobs[2].go, true);
    CHECK(reaped(lane, &id) == &jobs[2], "one is reaped");
    CHECK(yonder_outlive_submit(lane, &jobs[YONDER_OUTLIVE_MAX], 0, 1) != 0, "and makes room");
    yonder_outlive_finish(lane, os64_micros());
    for (int i = 0; i <= YONDER_OUTLIVE_MAX; i++)
        CHECK(jobs[i].released == (i != 2), "job %d let go", i);

    s_allocs_to_fail = 0;
    CHECK(yonder_outlive_new(&kOps) == NULL, "no memory for a lane");
    s_allocs_to_fail = -1;
    static Job a, b, c;
    CHECK(yonder_outlive_submit(NULL, &a, 0, 1) == 0, "no lane takes nothing");
    CHECK(yonder_outlive_out(NULL) == 0, "and has nothing out");
    yonder_outlive_cancel(NULL, 1);
    yonder_outlive_finish(NULL, 0);
    lane = yonder_outlive_new(&kOps);
    s_allocs_to_fail = 0;
    CHECK(yonder_outlive_submit(lane, &a, 0, 1) == 0, "no memory for a job");
    s_allocs_to_fail = -1;
    s_no_threads = true;
    CHECK(yonder_outlive_submit(lane, &a, 0, 1) == 0 && yonder_outlive_out(lane) == 0, "no thread to run it on");
    CHECK(a.released == 0, "a refused job stays the caller's");
    s_no_threads = false;
    CHECK(yonder_outlive_submit(lane, &b, 0, 1) != 0, "a thread can be made again");
    until_equal(&b.began, 1);
    s_no_threads = true;
    CHECK(yonder_outlive_submit(lane, &c, 0, 1) != 0, "a job waits for the thread that is there");
    atomic_store(&b.go, true);
    atomic_store(&c.go, true);
    CHECK(reaped(lane, &id) == &b && reaped(lane, &id) == &c, "which serves both");
    s_no_threads = false;
    yonder_outlive_finish(lane, os64_micros());
}

static void finish_cases(void)
{
    static Job quick = {.go = true}, slow, after;
    yonder_outlive_t *lane = yonder_outlive_new(&kOps);
    int64_t began = os64_micros();
    (void)yonder_outlive_submit(lane, &quick, 5, 1);
    yonder_outlive_finish(lane, began + 20000000);
    CHECK(os64_micros() - began < 10000000, "it returns once nothing is out");
    CHECK(quick.released == 1 && atomic_load(&quick.cut) == 0, "the quick one ended whole");

    lane = yonder_outlive_new(&kOps);
    (void)yonder_outlive_submit(lane, &slow, 5, 1);
    until_equal(&slow.began, 1);
    began = os64_micros();
    yonder_outlive_finish(lane, began + 60000);
    int64_t took = os64_micros() - began;
    CHECK(took >= 60000, "the slow one was given its time: %ld us", (long)took);
    CHECK(slow.released == 1 && atomic_load(&slow.cut) == 1, "and then cut");

    // No time at all: cut at once, one that waits with it.
    lane = yonder_outlive_new(&kOps);
    (void)yonder_outlive_submit(lane, &after, 5, 1);
    yonder_outlive_finish(lane, 0);
    CHECK(after.released == 1, "a finish with no time lets go too");
}

static unsigned s_seed = 20261228;
static unsigned dice(unsigned n)
{
    s_seed = s_seed * 1103515245u + 12345u;
    return (s_seed >> 16) % n;
}

static void storm_case(void)
{
    enum { JOBS = 600 };
    static Job jobs[JOBS];
    static uint64_t ids[JOBS];
    static size_t bytes[JOBS];
    static unsigned owners[JOBS];
    static bool cancelled[JOBS];
    yonder_outlive_t *lane = yonder_outlive_new(&kOps);
    int submitted = 0, taken = 0, kept = 0, got = 0;
    while (submitted < JOBS) {
        uint64_t id;
        void *job, *product;
        switch (dice(4)) {
        case 0:
        case 1: {
            // The window knows what it has out, so a refusal is the
            // budget's or a full lane's and never a thread's just ending.
            atomic_store(&jobs[submitted].go, dice(4) != 0);
            size_t out = bytes[submitted] = dice(9000);
            unsigned owner = owners[submitted] = dice(3), held = 0;
            for (int i = 0; i < submitted; i++) {
                bool in = ids[i] != 0 && jobs[i].released == 0;
                held += in;
                out += in && !cancelled[i] && owners[i] == owner ? bytes[i] : 0;
            }
            ids[submitted] = yonder_outlive_submit(lane, &jobs[submitted], bytes[submitted], owner);
            CHECK((ids[submitted] != 0) == (held < YONDER_OUTLIVE_MAX && out <= OS64_DOM_OUTLIVING_MAX),
                  "job %d: %u held, %zu bytes with it", submitted, held, out);
            taken += ids[submitted] != 0;
            submitted++;
            break;
        }
        case 2:
            if (submitted > 0) {
                int i = submitted - 1 - (int)dice((unsigned)(submitted < 30 ? submitted : 30));
                atomic_store(&jobs[i].go, true);
                if (dice(2) == 0) {
                    yonder_outlive_cancel(lane, ids[i]);
                    cancelled[i] = true;
                }
            }
            break;
        default:
            while (yonder_outlive_reap(lane, &id, &job, &product)) {
                ((Job *)job)->released++;
                got++;
            }
        }
    }
    yonder_outlive_finish(lane, os64_micros() + 1000);
    for (int i = 0; i < JOBS; i++) {
        CHECK(jobs[i].released == (ids[i] != 0), "job %d let go %d times", i, jobs[i].released);
        CHECK(atomic_load(&jobs[i].began) <= 1, "job %d ran at most once", i);
        kept += jobs[i].released;
    }
    CHECK(kept == taken && got > 0 && taken > 100, "%d taken, %d let go, %d reaped", taken, kept, got);
}

// A finish joins its threads, so one that did not cancel what it left would
// wait for ever, and a program that is closing would never end. The checks
// cannot see that from the thread that waits: a minute, many times what they
// take, is the failure.
static void *watch(void *arg)
{
    (void)arg;
    sleep(60);
    printf("FAIL: the lane has not come back in a minute\n");
    fflush(stdout);
    _exit(1);
}

int main(void)
{
    pthread_t watching;
    if (pthread_create(&watching, NULL, watch, NULL) != 0 || pthread_detach(watching) != 0) {
        printf("FAIL: no thread to watch the time\n");
        return 1;
    }
    lane_cases();
    budget_cases();
    cancel_cases();
    refusal_cases();
    finish_cases();
    storm_case();
    CHECK(s_joined == s_nthreads && s_closed == s_nthreads, "each of %d threads is joined (%d) and closed (%d)",
          s_nthreads, s_joined, s_closed);
    CHECK(atomic_load(&s_live) == 0, "%ld allocations left", (long)atomic_load(&s_live));
    printf("outlive: %u checks, %u failed\n", s_checks, s_failed);
    return s_failed != 0;
}
