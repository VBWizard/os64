// A controlled sampling clock, two procfs snapshots and a real pthread
// racing the Window across task boundaries. No wall-time tolerances.
#include <assert.h>
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../userland/apps/yonder/slow_observer.c"
#include "../userland/apps/yonder/slow_task.h"
#include <os64/js_engine.h>

static unsigned checks;
#define CHECK(c) do { ++checks; assert(c); } while (0)

static int entries, listed, opens, handles;
static uint8_t marker;
static int64_t now, delay_after_clock;
static bool fail_bell, fail_thread, threaded;
static const char *report;
static size_t cursor;
static pthread_t watcher;
static void (*on_open)(void);

void *os64_calloc(size_t n, size_t size) { return calloc(n, size); }
void os64_free(void *p) { free(p); }
uint64_t os64_taskid(void) { return 77; }
int64_t os64_micros(void)
{
    int64_t t = __atomic_load_n(&now, __ATOMIC_RELAXED);
    if (delay_after_clock) {
        now += delay_after_clock;
        delay_after_clock = 0;
    }
    return t;
}
int32_t os64_vsnprintf(char *p, size_t n, const char *fmt, va_list ap)
{
    return vsnprintf(p, n, fmt, ap);
}
int32_t os64_snprintf(char *p, size_t n, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int result = vsnprintf(p, n, fmt, ap);
    va_end(ap);
    return result;
}

int64_t os64_opendir(const char *path)
{
    assert(!strcmp(path, "/proc/self/thread"));
    ++handles;
    listed = 0;
    return 10;
}

int64_t os64_readdir(int32_t h, os64_dirent_t *entry)
{
    assert(h == 10);
    if (entries == -1 && listed) return -1;
    if (listed == entries) return 0;
    strcpy(entry->name, listed++ ? "99" : "51");
    return 1;
}

int64_t os64_open(const char *path, const char *mode)
{
    assert(!strcmp(path, "/proc/self/thread/51/status") && !strcmp(mode, "r"));
    ++opens;
    cursor = 0;
    now += 20;
    if (on_open) on_open();
    if (!report) return -1;
    ++handles;
    return 11;
}

int64_t os64_read(int32_t h, void *dest, size_t len)
{
    assert(h == 11);
    size_t count = strlen(report) - cursor;
    if (count > len) count = len;
    if (count > 53) count = 53; // split proc lines across reads
    memcpy(dest, report + cursor, count);
    cursor += count;
    return (int64_t)count;
}

int64_t os64_close(int32_t h)
{
    if (h == 11) now += 5;
    --handles;
    return 0;
}

int64_t os64_bell_make(os64_bell_t *b)
{
    if (fail_bell) return -1;
    ++handles;
    b->handle = 12;
    return 0;
}

static unsigned polls;

int64_t os64_bell_wait(os64_bell_t *b, uint64_t ms)
{
    assert(b->handle == 12 && ms > 0 && ms <= IDLE_MS);
    __atomic_add_fetch(&polls, 1, __ATOMIC_RELEASE);
    sched_yield();
    return OS64_ERR_TIMEOUT;
}
int64_t os64_bell_ring(os64_bell_t *b) { assert(b->handle == 12); return 0; }
void os64_bell_close(os64_bell_t *b) { assert(b->handle == 12); --handles; }
void os64_yield(void) { sched_yield(); }
static void *start_watch(void *arg) { watch(arg); return NULL; }

int64_t os64_thread_named(int64_t (*fn)(void *), void *arg, const char *name)
{
    assert(fn == watch && !strcmp(name, "task-observer"));
    if (fail_thread) return -1;
    ++handles;
    if (threaded) assert(pthread_create(&watcher, NULL, start_watch, arg) == 0);
    return 13;
}

int64_t os64_thread_join(int32_t h, int64_t *retval)
{
    assert(h == 13 && !retval);
    if (threaded) assert(pthread_join(watcher, NULL) == 0);
    return 0;
}

#define IDS "task\t77\nthread\t51\n"
#define SPLIT "runtime_us\t30000\nuser_us\t20000\nsystem_us\t10000\n"
#define BASE IDS SPLIT
#define CAUSES "syscall_us\t5000\nfault_us\t3000\n"

static void status_cases(void)
{
    yonder_slow_observer_t *o;
    fail_bell = true;
    CHECK(!yonder_slow_observer_start(&marker) && !handles);
    fail_bell = false;
    fail_thread = true;
    CHECK(!yonder_slow_observer_start(&marker) && !handles);
    fail_thread = false;
    for (entries = -1; entries <= 2; ++entries) {
        o = yonder_slow_observer_start(&marker);
        CHECK(o && o->tid == (entries == 1 ? 51 : 0));
        yonder_slow_observer_stop(o);
        CHECK(!handles);
    }
    entries = 1;
    o = yonder_slow_observer_start(&marker);
    const char *bad[] = {NULL, "", IDS, SPLIT, BASE "task\t77\n", BASE "user_us\t1\n",
        BASE "fault_us\t7000\nsyscall_us\t4000\n", BASE "fault_us\t-1\n",
        BASE "fault_us\t18446744073709551616\n", "task\t77\nthread\t52\n" SPLIT,
        "task\t51\nthread\t77\n" SPLIT, BASE "syscall_us\t1", BASE "fault_us\t\n",
        IDS "runtime_us\t30001\nuser_us\t20000\nsystem_us\t10000\n"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        report = bad[i];
        CHECK(!status_read(o).valid);
    }
    char large[2200] = BASE "filler\t";
    memset(large + strlen(large), 'x', sizeof(large) - strlen(large) - 2);
    large[sizeof(large)-2] = '\n';
    report = large;
    CHECK(!status_read(o).valid);
    report = "ignored\t99\n" BASE;
    Status a = status_read(o);
    CHECK(a.valid && !a.have_fault && !a.have_syscall && a.width == 20 && a.cost == 25);
    a.at = 120000;
    Status b = a;
    b.at = 170000;
    b.runtime += 10000;
    b.user += 10000;
    yonder_slow_cpu_t cpu = cpu_delta(&a, &b, 0, 169999);
    CHECK(cpu.valid && cpu.runtime_us == 10000 && !cpu.have_syscall && !cpu.have_fault);
    b.at = a.at + 10000;
    CHECK(cpu_delta(&a, &b, 0, b.at).valid);
    b.at--;
    CHECK(!cpu_delta(&a, &b, 0, b.at).valid); // CPU exceeds wall
    b = a;
    b.at += 40;
    CHECK(!cpu_delta(&a, &b, 0, b.at).valid); // read overhead dominates
    b.at += 10000;
    b.runtime--;
    b.user--;
    CHECK(!cpu_delta(&a, &b, 0, b.at).valid);
    b.user++;
    b.runtime++;
    b.have_fault = a.have_fault = true;
    a.fault = 100;
    CHECK(!cpu_delta(&a, &b, 0, b.at).valid);
    b.fault = 101;
    CHECK(!cpu_delta(&a, &b, 0, b.at).valid); // fault rise without system charge
    yonder_slow_observer_stop(o);
    CHECK(!handles);
}

static yonder_slow_observer_t *reused;
static void switch_during_read(void)
{
    yonder_slow_samples_t result;
    on_open = NULL;
    yonder_slow_observer_end(reused, now, &result);
    CHECK(result.available && !result.cpu.valid && !result.count);
    yonder_slow_observer_begin(reused, now);
}

static void sample_cases(void)
{
    yonder_slow_samples_t m;
    yonder_slow_observer_end(NULL, 123, &m);
    CHECK(!m.available && !m.count && !m.cpu.valid);
    entries = 1;
    opens = 0;
    yonder_slow_observer_t *o = yonder_slow_observer_start(&marker);
    Sampler s = {0};
    CHECK(sample(o, &s) == IDLE_MS);
    report = BASE CAUSES;
    yonder_slow_observer_begin(o, 1000);
    now = 100999;
    CHECK(sample(o, &s) == 1 && !opens);
    now = 101000;
    marker = 1;
    CHECK(sample(o, &s) == SAMPLE_MS && opens == 1);
    now = 111001;
    marker = 2;
    sample(o, &s);
    now += MAX_GAP_US;
    marker = 3;
    sample(o, &s);
    now += MAX_GAP_US + 1;
    marker = YONDER_SLOW_JOIN;
    sample(o, &s);
    now += 10000;
    marker = 255;
    sample(o, &s);
    sample(o, &s);
    CHECK(opens == 1);
    now = 201000;
    report = IDS "runtime_us\t70000\nuser_us\t50000\nsystem_us\t20000\nsyscall_us\t9000\nfault_us\t5000\n";
    yonder_slow_observer_end(o, now, &m);
    CHECK(opens == 2 && m.available && m.count == 5);
    CHECK(m.first_us == 100000 && m.last_us == 180002 && m.largest_gap_us == 30001);
    CHECK(m.category_us[1] == 5000 && m.category_us[2] == 20001 && m.category_us[3] == 15000);
    CHECK(m.category_us[4] == 5000 && m.category_us[0] == 5000 && m.unsampled_us == 149999);
    CHECK(m.cpu.valid && m.cpu.from_us == 100010 && m.cpu.to_us == 200010 && m.cpu.read_us == 50);
    CHECK(m.cpu.first_open_us == 20 && m.cpu.last_open_us == 20 && m.cpu.runtime_us == 40000);
    CHECK(m.cpu.user_us == 30000 && m.cpu.system_us == 10000 && m.cpu.have_syscall &&
          m.cpu.syscall_us == 4000 && m.cpu.have_fault && m.cpu.fault_us == 2000);

    // The fake open ends this task and starts another before publishing.
    reused = o;
    on_open = switch_during_read;
    yonder_slow_observer_begin(o, now);
    now += 120000;
    sample(o, &s);
    CHECK(!on_open && opens == 3);
    // The close after the switch took 5 us in the new generation.
    now += 160000;
    yonder_slow_observer_end(o, now, &m);
    CHECK(opens == 3 && !m.count && m.unsampled_us == 160005 && !m.cpu.valid);

    report = NULL;
    yonder_slow_observer_begin(o, now);
    now += 100000;
    sample(o, &s);
    // The failed open cost 20 us before this next sleep.
    now += 10000;
    sample(o, &s);
    yonder_slow_observer_end(o, now, &m);
    CHECK(opens == 4 && m.count == 2 && m.category_us[0] == 10020 && !m.cpu.valid);
    yonder_slow_observer_begin(o, now);
    now += 100000;
    sample(o, &s);
    yonder_slow_observer_end(o, now, NULL);
    CHECK(sample(o, &s) == IDLE_MS && opens == 5);

    // A missing observation keeps the intervening time unassigned, even
    // if the next valid reading comes within three ticks.
    report = BASE CAUSES;
    marker = 1;
    int64_t start = now;
    yonder_slow_observer_begin(o, start);
    now = start + 100000;
    sample(o, &s);
    now = start + 110000;
    delay_after_clock = 11000;
    sample(o, &s);
    now = start + 129000;
    sample(o, &s);
    now = start + 139000;
    sample(o, &s);
    yonder_slow_observer_end(o, now, &m);
    CHECK(m.count == 3 && m.category_us[1] == 10000 && m.unsampled_us == 129000);
    CHECK(m.largest_gap_us == 29000 && m.cpu.valid && m.cpu.runtime_us == 0);

    // A late poll between the elapsed-time freeze and deactivation
    // invalidates the histogram independently of the first CPU read.
    start = now;
    yonder_slow_observer_begin(o, start);
    now = start + 100000;
    sample(o, &s);
    now = start + 110000;
    sample(o, &s);
    now = start + 120000;
    sample(o, &s);
    yonder_slow_observer_end(o, start + 115000, &m);
    CHECK(!m.count && m.unsampled_us == 115000 && m.cpu.valid);
    CHECK(m.cpu.from_us == 100010 && m.cpu.to_us == 120010);
    yonder_slow_observer_stop(o);
    CHECK(!handles);
}

static void periodic_cases(void)
{
    // A 50/50 workload with a 10 ms period sampled at a fixed phase
    // aliases to a single category. A half-period drift exposes both.
    for (unsigned step = 10000; step <= 15000; step += 5000) {
        Sampler s = {0};
        for (unsigned t = 100000; t <= 400000; t += step)
            observe(&s, t, t % 10000 < 5000 ? 1 : 2);
        yonder_slow_samples_t *m = &s.reading.samples;
        CHECK(m->category_us[1] + m->category_us[2] == 300000);
        CHECK(m->category_us[2] == (step == 10000 ? 0 : 150000));
    }
}

// A real racing writer. Hold a fixed marker throughout each generation,
// change it after end and before the next begin. No other category may
// inherit an interval, even across a skipped generation or a late poll.
static void race_cases(void)
{
    entries = 2;
    threaded = true;
    yonder_slow_observer_t *o = yonder_slow_observer_start(&marker);
    uint64_t charged = 0;
    for (unsigned trial = 0; trial < 10000; trial++) {
        unsigned kind = trial % YONDER_SLOW_CATEGORIES;
        uint64_t start = 1000000ULL + trial * 200000ULL;
        __atomic_store_n(&marker, kind, __ATOMIC_RELAXED);
        __atomic_store_n(&now, start, __ATOMIC_RELAXED);
        yonder_slow_observer_begin(o, start);
        for (unsigned j = 0; j < 4; j++) {
            __atomic_store_n(&now, start + 100000 + j * 10000, __ATOMIC_RELAXED);
            if (trial % 23 == 0) {
                unsigned from = __atomic_load_n(&polls, __ATOMIC_ACQUIRE);
                while (__atomic_load_n(&polls, __ATOMIC_ACQUIRE) - from < 2) sched_yield();
            }
        }
        yonder_slow_samples_t m;
        yonder_slow_observer_end(o, start + 140000, &m);
        CHECK(m.available && !m.cpu.valid && m.category_us[kind] + m.unsampled_us == 140000);
        charged += m.category_us[kind];
    }
    CHECK(charged > 0);
    yonder_slow_observer_stop(o);
    CHECK(!handles);
}

static void phase_cases(void)
{
    yonder_slow_counters_t before = {1, 2, 300, 0}, after = {1, 4, 320, 1};
    CHECK(!yonder_slow_marker());
    fail_thread = true;
    yonder_slow_start();
    uint8_t *byte = yonder_slow_marker();
    CHECK(byte != NULL);
    yonder_slow_begin(0, before);
    CHECK(!*yonder_slow_end(99999, after, 1000000));
    yonder_slow_begin(0, before);
    now = 10000;
    yonder_slow_phase(false);
    now += 15000;
    yonder_slow_audio(SLOW_CLOSE_BEGIN, NULL);
    now += 5000;
    __atomic_store_n(byte, 3, __ATOMIC_RELAXED);
    yonder_slow_audio(SLOW_JOIN_BEGIN, NULL);
    CHECK(__atomic_load_n(byte, __ATOMIC_RELAXED) == YONDER_SLOW_JOIN);
    now += 20000;
    yonder_slow_audio(SLOW_JOIN_END, NULL);
    CHECK(__atomic_load_n(byte, __ATOMIC_RELAXED) == 3);
    __atomic_store_n(byte, 0, __ATOMIC_RELAXED);
    now += 5000;
    yonder_slow_audio(SLOW_CLOSE_END, NULL);
    now += 5000;
    yonder_slow_phase(true);
    now += 5000;
    yonder_slow_phase(false);
    now += 5000;
    yonder_slow_phase(true);
    os64_js_task_metrics_t *m = yonder_slow_metrics();
    CHECK(m && m->active && m->serial && !m->jobs);
    uint64_t serial = m->serial;
    m->jobs = 4;
    m->job_ticks = 530000;
    m->longest_ticks = 400000;
    m->longest_index = 3;
    m->polls = 12;
    m->job_polls = 8;
    m->bytecode = 10;
    m->c_frame = 2;
    m->hottest_pair = 6;
    const char *line = yonder_slow_end(100000, after, 1000000);
    CHECK(!m->active && strstr(line, "microtasks 4 discarded 0 estimated us 53000 longest #3 40000"));
    CHECK(strstr(line, "profile polls 12 in jobs 8 bytecode 10 C frame 2 other 0 busiest bytecode pair 6"));
    CHECK(strstr(line, "selection 10000 callback 25000 close 10000 join 20000 finish 35000 other 0"));
    CHECK(strstr(line, "collections 2 ticks 20 marker overflows 1") && strstr(line, "sampling unavailable"));
    yonder_slow_begin(0, before);
    CHECK(m->active && m->serial != serial && !m->jobs && !m->polls);
    m->jobs = m->longest_index = 1;
    m->job_ticks = m->longest_ticks = 1000001;
    CHECK(strstr(yonder_slow_end(100000, after, 1000000), "microtasks 1 discarded 0 timing unavailable"));
    yonder_slow_begin(0, before);
    yonder_slow_cancel();
    CHECK(!m->active);
    CHECK(!*yonder_slow_end(200000, after, 1000000));
    yonder_slow_begin(0, before);
    after.runtime_id++;
    line = yonder_slow_end(200000, after, 1000000);
    CHECK(strstr(line, "other 200000") && strstr(line, "runtime deltas unavailable") &&
          strstr(line, "microtasks unavailable"));
    yonder_slow_begin(0, before);
    now = 150000;
    yonder_slow_phase(false);
    CHECK(strstr(yonder_slow_end(100000, after, 1000000), "phases unavailable"));
    yonder_slow_stop();
    CHECK(!handles && !yonder_slow_marker());
    fail_thread = false;
}

int main(void)
{
    phase_cases();
    status_cases();
    sample_cases();
    periodic_cases();
    race_cases();
    printf("slow task observer: %u checks passed\n", checks);
    return 0;
}
