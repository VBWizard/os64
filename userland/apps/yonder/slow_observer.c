#include "slow_observer.h"

#include <os64/bell.h>
#include <os64/fmt.h>
#include <os64/io.h>
#include <os64/mem.h>
#include <os64/proc.h>
#include <os64/str.h>
#include <os64/thread.h>

enum { SAMPLE_MS = 10, IDLE_MS = 50, MAX_GAP_US = 3 * SAMPLE_MS * 1000 };

typedef struct {
    uint64_t at, width, cost;  // open midpoint, open duration, total read duration
    uint64_t runtime, user, system, syscall, fault;
    bool valid, have_syscall, have_fault;
} Status;

typedef struct {
    uint64_t generation;
    Status initial;
    yonder_slow_samples_t samples;
} Reading;

struct yonder_slow_observer {
    os64_bell_t stop;
    int32_t thread;
    bool stopping, finished;
    uint8_t *marker;
    uint64_t pid, tid;
    uint64_t serial;              // Window's generation counter
    uint64_t active, start_us;    // shared, zero active means idle

    // Single writer, single reader. Each owns a slot. Exchange with the
    // third slot (latest) to hand a complete reading to the other side.
    // Neither has to wait for the other, even if it is descheduled.
    unsigned writer, reader, latest;
    Reading slot[3];
};

// At startup the caller must be the sole thread. A partial enumeration,
// a second entry or an invalid ID makes the CPU split unavailable.
static uint64_t window_tid(void)
{
    int64_t dir = os64_opendir("/proc/self/thread");
    if (dir < 0) return 0;
    os64_dirent_t ent;
    uint64_t tid = 0;
    bool ok = os64_readdir((int32_t)dir, &ent) == 1 && os64_parse_u64(ent.name, &tid) &&
              os64_readdir((int32_t)dir, &ent) == 0;
    os64_close((int32_t)dir);
    return ok ? tid : 0;
}

// The libos64 split reader omits the individual causes and opens the
// snapshot internally. Here the open itself must be bracketed, and the
// identity, split and causes must come from that same open.
static bool parse_status(Status *s, char *text, uint64_t pid, uint64_t tid)
{
    uint64_t task = 0, thread = 0;
    enum { REQUIRED = 5, SYSCALL = REQUIRED, FAULT };
    struct { const char *key; uint64_t *value; } fields[] = {
        {"task", &task}, {"thread", &thread}, {"runtime_us", &s->runtime},
        {"user_us", &s->user}, {"system_us", &s->system},
        {"syscall_us", &s->syscall}, {"fault_us", &s->fault}
    };
    unsigned seen = 0;
    while (*text) {
        char *line = text, *end = os64_strchr(line, '\n');
        if (!end) return false;
        *end = 0;
        text = end + 1;
        char *value = os64_strchr(line, '\t');
        if (!value) return false;
        *value++ = 0;
        for (unsigned i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i) {
            if (!os64_streq(line, fields[i].key)) continue;
            if ((seen & (1u << i)) || !os64_parse_u64(value, fields[i].value)) return false;
            seen |= 1u << i;
            break;
        }
    }
    s->have_syscall = (seen & (1u << SYSCALL)) != 0;
    s->have_fault = (seen & (1u << FAULT)) != 0;
    unsigned required = (1u << REQUIRED) - 1;
    return (seen & required) == required && task == pid && thread == tid &&
           s->user <= s->runtime && s->system == s->runtime - s->user &&
           s->syscall <= s->system && s->fault <= s->system - s->syscall;
}

static Status status_read(const yonder_slow_observer_t *o)
{
    Status s = {0};
    if (!o->tid) return s;
    char path[64], text[2048];
    os64_snprintf(path, sizeof(path), "/proc/self/thread/%lu/status", (unsigned long)o->tid);
    int64_t before = os64_micros();
    int64_t h = os64_open(path, "r");
    int64_t after = os64_micros();
    if (h < 0) return s;
    size_t used = 0;
    while (used < sizeof(text)) {
        int64_t n = os64_read((int32_t)h, text + used, sizeof(text) - used);
        if (n == 0) break;
        if (n < 0) { used = 0; break; }
        used += (size_t)n;
    }
    os64_close((int32_t)h);
    int64_t done = os64_micros();
    if (before < 0 || after < before || done < after) return s;
    s.width = (uint64_t)(after - before);
    s.at = (uint64_t)before + s.width / 2;
    s.cost = (uint64_t)(done - before);
    if (used && used < sizeof(text)) {
        text[used] = 0;
        s.valid = os64_strlen(text) == used && parse_status(&s, text, o->pid, o->tid);
    }
    return s;
}

// The remote open can see unsettled CPU charges. Use the actual interval
// between snapshots, with no extrapolation to the start of the task.
static yonder_slow_cpu_t cpu_delta(const Status *a, const Status *b, uint64_t start, uint64_t end)
{
    yonder_slow_cpu_t c = {0};
    if (!a->valid || !b->valid || a->at < start || a->at > end || b->at < end || b->at <= a->at)
        return c;
    c.from_us = a->at - start;
    c.to_us = b->at - start;
    c.first_open_us = a->width;
    c.last_open_us = b->width;
    c.read_us = a->cost + b->cost;
    uint64_t span = b->at - a->at;
    if (c.read_us >= span || b->runtime < a->runtime || b->user < a->user || b->system < a->system)
        return c;
    c.runtime_us = b->runtime - a->runtime;
    c.user_us = b->user - a->user;
    c.system_us = b->system - a->system;
    if (c.runtime_us > span) return c;
    c.have_syscall = a->have_syscall && b->have_syscall;
    c.have_fault = a->have_fault && b->have_fault;
    if (c.have_syscall) {
        if (b->syscall < a->syscall) return c;
        c.syscall_us = b->syscall - a->syscall;
    }
    if (c.have_fault) {
        if (b->fault < a->fault) return c;
        c.fault_us = b->fault - a->fault;
    }
    c.valid = c.syscall_us <= c.system_us && c.fault_us <= c.system_us - c.syscall_us;
    return c;
}

typedef struct {
    Reading reading;
    uint8_t previous;
    bool missed;
} Sampler;

// Charge each endpoint half of a measured gap. Long gaps stay unassigned,
// as do the prefix and tail, even for a task with a single observation.
static void observe(Sampler *s, uint64_t offset, uint8_t marker)
{
    yonder_slow_samples_t *m = &s->reading.samples;
    if (marker >= YONDER_SLOW_CATEGORIES) marker = 0;
    if (!m->count) m->first_us = offset;
    else {
        if (offset < m->last_us) s->missed = true;
        if (offset <= m->last_us || m->count == UINT32_MAX) return;
        uint64_t gap = offset - m->last_us;
        if (gap > m->largest_gap_us) m->largest_gap_us = gap;
        if (!s->missed && gap <= MAX_GAP_US) {
            m->category_us[s->previous] += gap / 2;
            m->category_us[marker] += gap - gap / 2;
        }
    }
    m->last_us = offset;
    m->count++;
    s->previous = marker;
    s->missed = false;
}

static uint64_t sample(yonder_slow_observer_t *o, Sampler *s)
{
    uint64_t generation = __atomic_load_n(&o->active, __ATOMIC_ACQUIRE);
    if (!generation) return IDLE_MS;
    uint64_t start = __atomic_load_n(&o->start_us, __ATOMIC_RELAXED);
    int64_t now = os64_micros();
    if (now < 0 || (uint64_t)now < start) {
        s->missed = true;
        return SAMPLE_MS;
    }
    uint64_t age = (uint64_t)now - start;
    if (age < YONDER_SLOW_THRESHOLD_US) {
        uint64_t wait = (YONDER_SLOW_THRESHOLD_US - age + 999) / 1000;
        return wait < IDLE_MS ? wait : IDLE_MS;
    }
    // A preemption during the marker load would backdate a later category.
    // Keep its midpoint when bracketed within one sampling period.
    uint8_t marker = __atomic_load_n(o->marker, __ATOMIC_RELAXED);
    int64_t after = os64_micros();
    if (after < now || after - now > SAMPLE_MS * 1000) {
        s->missed = true;
        return SAMPLE_MS;
    }
    age += (uint64_t)(after - now) / 2;
    if (generation != __atomic_load_n(&o->active, __ATOMIC_ACQUIRE)) return SAMPLE_MS;
    if (generation != s->reading.generation) {
        *s = (Sampler){0};
        s->reading.generation = generation;
        s->reading.samples.available = true;
        s->reading.initial = status_read(o);
        if (generation != __atomic_load_n(&o->active, __ATOMIC_ACQUIRE)) return SAMPLE_MS;
    }
    observe(s, age, marker);
    o->slot[o->writer] = s->reading;
    o->writer = __atomic_exchange_n(&o->latest, o->writer, __ATOMIC_ACQ_REL);
    return SAMPLE_MS;
}

static int64_t watch(void *arg)
{
    yonder_slow_observer_t *o = arg;
    Sampler sampler = {0};
    while (!__atomic_load_n(&o->stopping, __ATOMIC_ACQUIRE)) {
        int64_t rc = os64_bell_wait(&o->stop, sample(o, &sampler));
        if (rc != OS64_ERR_TIMEOUT && rc != OS64_INTERRUPTED && rc != 1) break;
    }
    __atomic_store_n(&o->finished, true, __ATOMIC_RELEASE);
    return 0;
}

yonder_slow_observer_t *yonder_slow_observer_start(uint8_t *marker)
{
    if (!marker) return NULL;
    yonder_slow_observer_t *o = os64_calloc(1, sizeof(*o));
    if (!o) return NULL;
    o->writer = 1;
    o->reader = 2;
    o->pid = os64_taskid();
    o->tid = window_tid();
    o->marker = marker;
    if (os64_bell_make(&o->stop) >= 0) {
        o->thread = (int32_t)os64_thread_named(watch, o, "task-observer");
        if (o->thread >= 0) return o;
        os64_bell_close(&o->stop);
    }
    os64_free(o);
    return NULL;
}

void yonder_slow_observer_stop(yonder_slow_observer_t *o)
{
    if (!o) return;
    __atomic_store_n(&o->stopping, true, __ATOMIC_RELEASE);
    os64_bell_ring(&o->stop);
    // A signal can interrupt a join. The watcher's final store also
    // fences the end of its borrows before the Window releases them.
    if (os64_thread_join(o->thread, NULL) < 0)
        while (!__atomic_load_n(&o->finished, __ATOMIC_ACQUIRE)) os64_yield();
    os64_close(o->thread);
    os64_bell_close(&o->stop);
    os64_free(o);
}

void yonder_slow_observer_begin(yonder_slow_observer_t *o, uint64_t start_us)
{
    if (!o) return;
    if (!++o->serial) ++o->serial;
    __atomic_store_n(&o->start_us, start_us, __ATOMIC_RELAXED);
    __atomic_store_n(&o->active, o->serial, __ATOMIC_RELEASE);
}

void yonder_slow_observer_end(yonder_slow_observer_t *o, uint64_t end_us, yonder_slow_samples_t *out)
{
    if (out) *out = (yonder_slow_samples_t){0};
    if (!o) return;
    uint64_t generation = __atomic_load_n(&o->active, __ATOMIC_RELAXED);
    __atomic_store_n(&o->active, 0, __ATOMIC_RELEASE);
    if (!generation || !out || __atomic_load_n(&o->finished, __ATOMIC_ACQUIRE)) return;
    uint64_t start = __atomic_load_n(&o->start_us, __ATOMIC_RELAXED);
    if (end_us < start) return;
    uint64_t elapsed = end_us - start;
    out->available = true;
    out->unsampled_us = elapsed;
    if (elapsed < YONDER_SLOW_THRESHOLD_US) return;

    o->reader = __atomic_exchange_n(&o->latest, o->reader, __ATOMIC_ACQ_REL);
    const Reading *r = &o->slot[o->reader];
    if (r->generation != generation) return;
    // The Window may have been preempted after freezing its end time. A
    // later poll spoils the histogram but can leave a usable CPU baseline.
    if (r->samples.last_us <= elapsed) *out = r->samples;
    if (r->initial.valid && r->initial.at <= end_us) {
        Status final = status_read(o);
        out->cpu = cpu_delta(&r->initial, &final, start, end_us);
    }
    out->unsampled_us = elapsed;
    for (unsigned i = 0; i < YONDER_SLOW_CATEGORIES; i++) out->unsampled_us -= out->category_us[i];
}
