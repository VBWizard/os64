#include "slow_task.h"
#include "slow_observer.h"
#include <os64/fmt.h>
#include <os64/proc.h>
#include <os64/js_engine.h>

typedef enum { SELECT, CALLBACK, CLOSE, JOIN, FINISH, OTHER, PHASES } Phase;

_Static_assert(OS64_JS_MARK_UNKNOWN == 0 && OS64_JS_MARK_ENGINE == 1 &&
               OS64_JS_MARK_GC == 2 && OS64_JS_MARK_NATIVE == 3 && YONDER_SLOW_JOIN == 4,
               "sampling slots must match the runtime marker");
static uint8_t marker;
static bool enabled;
static yonder_slow_observer_t *observer;
typedef struct {
    bool active, invalid, entered;
    Phase phase, enclosing;
    uint8_t before_join;
    int64_t start, last;
    uint64_t us[PHASES];
    yonder_slow_counters_t before;
    yonder_slow_render_t render;
} WindowTask;
static WindowTask task;
// Window-owned. The observer thread sees the atomic marker byte alone.
// The slot outlives lazy runtime creation and retirement during dispatch.
static os64_js_task_metrics_t metrics;

os64_js_task_metrics_t *yonder_slow_metrics(void)
{
    return enabled ? &metrics : NULL;
}

void yonder_slow_start(void)
{
    enabled = true;
    observer = yonder_slow_observer_start(&marker);
}

void yonder_slow_stop(void)
{
    yonder_slow_cancel();
    yonder_slow_observer_stop(observer);
    observer = NULL;
    enabled = false;
}

uint8_t *yonder_slow_marker(void)
{
    return enabled ? &marker : NULL;
}

void yonder_slow_cancel(void)
{
    if (task.active) {
        metrics.active = false;
        yonder_slow_observer_end(observer, 0, NULL);
        task.active = false;
    }
}

void yonder_slow_begin(int64_t now, yonder_slow_counters_t counters)
{
    // A queued history or load event can take over the selection clock.
    yonder_slow_cancel();
    if (!enabled || now < 0) return;
    task = (WindowTask){.active = true, .start = now, .last = now, .before = counters};
    uint64_t next = metrics.serial + 1;
    metrics = (os64_js_task_metrics_t){.active = true, .serial = next ? next : 1};
    yonder_slow_observer_begin(observer, now);
}

static void change(Phase next, int64_t now)
{
    if (now < task.last) task.invalid = true;
    else task.us[task.phase] += now - task.last;
    task.last = now;
    task.phase = next;
}

void yonder_slow_phase(bool finishing)
{
    if (!task.active) return;
    Phase next = finishing ? FINISH : CALLBACK;
    if (task.phase == next) return;
    // An explicit checkpoint can occur without an ordinary task entry.
    if (!task.entered && finishing) task.phase = OTHER;
    task.entered = true;
    change(next, os64_micros());
}

void yonder_slow_audio(yonder_slow_audio_t event, const yonder_slow_render_t *render)
{
    if (!task.active) return;
    // The provider closes synchronously and cannot call script. Its join
    // sits inside close, and close can sit in a callback or a checkpoint.
    switch (event) {
    case SLOW_AUDIO_RENDER:
        task.render = *render;
        break;
    case SLOW_CLOSE_BEGIN:
        task.enclosing = task.phase;
        change(CLOSE, os64_micros());
        break;
    case SLOW_JOIN_BEGIN:
        change(JOIN, os64_micros());
        task.before_join = __atomic_exchange_n(&marker, YONDER_SLOW_JOIN, __ATOMIC_RELAXED);
        break;
    case SLOW_JOIN_END:
        __atomic_store_n(&marker, task.before_join, __ATOMIC_RELAXED);
        change(CLOSE, os64_micros());
        break;
    case SLOW_CLOSE_END:
        change(task.enclosing, os64_micros());
        break;
    }
}

static char text[YONDER_SLOW_TEXT];
static size_t used;

static void append(const char *fmt, ...) OS64_PRINTF(1, 2);
static void append(const char *fmt, ...)
{
    if (used >= sizeof(text)) return;
    va_list ap;
    va_start(ap, fmt);
    int n = os64_vsnprintf(text + used, sizeof(text) - used, fmt, ap);
    va_end(ap);
    if (n > 0) used += n;
}

static void describe_samples(const yonder_slow_samples_t *s)
{
    if (!s->available) {
        append("; sampling unavailable");
        return;
    }
    append("; samples %u", s->count);
    if (s->count)
        append(" first +%lu last +%lu max gap %lu", s->first_us, s->last_us, s->largest_gap_us);
    const uint64_t *m = s->category_us;
    if (s->count >= 2)
        append("; estimated engine %lu GC %lu native %lu join %lu unclassified %lu unsampled %lu",
               m[OS64_JS_MARK_ENGINE], m[OS64_JS_MARK_GC], m[OS64_JS_MARK_NATIVE], m[YONDER_SLOW_JOIN],
               m[OS64_JS_MARK_UNKNOWN], s->unsampled_us);
    else append(" (insufficient for estimates)");
    const yonder_slow_cpu_t *c = &s->cpu;
    if (!c->valid) {
        append("; thread CPU unavailable");
        return;
    }
    uint64_t wall = c->to_us - c->from_us;
    append("; thread CPU estimate +%lu to +%lu wall %lu charged %lu off CPU %lu user %lu system %lu",
           c->from_us, c->to_us, wall, c->runtime_us, wall - c->runtime_us, c->user_us, c->system_us);
    if (c->have_syscall) append(" syscall %lu", c->syscall_us);
    if (c->have_fault) append(" fault %lu", c->fault_us);
    append(" (open widths %lu/%lu reads %lu)", c->first_open_us, c->last_open_us, c->read_us);
}

// Convert job ticks using this dispatch's two clocks. An unavailable or
// inconsistent clock leaves counts intact. Job spans overlap the phases.
static void describe_jobs(uint64_t us, uint64_t ticks)
{
    const os64_js_task_metrics_t *m = &metrics;
    append("; microtasks %lu discarded %lu", m->jobs, m->discarded);
    if (m->jobs) {
        if (!ticks || m->clock_invalid || m->in_job || m->job_ticks > ticks || !m->longest_index) {
            append(" timing unavailable");
        } else {
            double scale = (double)us / (double)ticks;
            append(" estimated us %lu longest #%lu %lu",
                   (uint64_t)(m->job_ticks * scale + 0.5), m->longest_index,
                   (uint64_t)(m->longest_ticks * scale + 0.5));
        }
    }
    if (m->polls)
        append("; profile polls %lu in jobs %lu bytecode %lu C frame %lu other %lu"
               " busiest bytecode pair %lu unplaced %lu",
               m->polls, m->job_polls, m->bytecode, m->c_frame, m->other, m->hottest_pair, m->missed);
}

const char *yonder_slow_end(int64_t now, yonder_slow_counters_t after, uint64_t elapsed_ticks)
{
    if (!task.active) return "";
    if (now < task.start || now - task.start < YONDER_SLOW_THRESHOLD_US) {
        yonder_slow_cancel();
        return now < task.start ? "; task clock unavailable" : "";
    }
    change(OTHER, now);
    task.active = false;
    metrics.active = false;
    yonder_slow_samples_t samples;
    yonder_slow_observer_end(observer, now, &samples);
    used = 0;
    append("; task us %ld", now - task.start);
    if (!task.entered) {
        task.us[OTHER] += task.us[SELECT];
        task.us[SELECT] = 0;
    }
    if (task.invalid) append(" phases unavailable");
    else append(" selection %lu callback %lu close %lu join %lu finish %lu other %lu",
                task.us[SELECT], task.us[CALLBACK], task.us[CLOSE], task.us[JOIN], task.us[FINISH], task.us[OTHER]);
    yonder_slow_render_t r = task.render;
    if (r.status) {
        append("; offline worker %s segment %u (%u frames %u ch %u Hz) elapsed ",
               r.status == 2 ? "suspend" : r.status == 1 ? "complete" : "failed",
               r.segment, r.frames, r.channels, r.rate);
        if (r.elapsed_us >= 0) append("%ld", r.elapsed_us);
        else append("unavailable");
    }
    yonder_slow_counters_t b = task.before;
    if (b.runtime_id && b.runtime_id == after.runtime_id && after.runs >= b.runs &&
        after.ticks >= b.ticks && after.overflows >= b.overflows)
        append("; collections %lu ticks %lu marker overflows %lu",
               after.runs - b.runs, after.ticks - b.ticks, after.overflows - b.overflows);
    else append("; runtime deltas unavailable");
    if (after.runtime_id && (!b.runtime_id || b.runtime_id == after.runtime_id))
        describe_jobs(now - task.start, elapsed_ticks);
    else
        append("; microtasks unavailable");
    describe_samples(&samples);
    return text;
}
