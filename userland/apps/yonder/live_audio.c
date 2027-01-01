// The Window owns the contexts. Each worker holds its list lock through a
// visit, then the context lock around a render step. Unlinking fences the
// worker's borrows before libdom releases input planes or private output.
#include "media.h"
#include <os64/audio.h>
#include <os64/bell.h>
#include <os64/lock.h>
#include <os64/media_channels.h>
#include <os64/media_graph.h>
#include <os64/media_output.h>
#include <os64/os64.h>
#include <os64/thread.h>

enum { QUANTUM = OS64_GRAPH_FRAMES, LEAD = 1536, CONTEXTS = 16, PAUSES = 128 };
typedef struct Context {
    struct Context *next;
    os64_lock_t lock;
    os64_media_graph_t *graph;
    os64_media_output_voice_t voice;
    os64_media_queue_t queue;
    int16_t storage[LEAD * 2];
    uint64_t cursor;
    int64_t elapsed_us, resumed_us;
    bool running, linked, admitted, admitting;
    double rate;
    uint32_t length, channels;
    float *planes[32];
    uint64_t pauses[PAUSES];
    unsigned pending;
    int status;
    bool tracing, measuring;
    int64_t started_us, worker_us;
    uint32_t segment;
} Context;

typedef struct {
    os64_lock_t lock;
    os64_bell_t bell;
    int64_t thread;
    os64_media_output_t *output;
    Context *contexts;
    bool quit;
} Renderer;

static Renderer live = {.bell = OS64_BELL_NONE, .thread = -1};
static Renderer offline = {.bell = OS64_BELL_NONE, .thread = -1};
static unsigned contexts;
static void (*notify_window)(void);
static yonder_audio_trace_t trace_audio;

// Installed before opening contexts. Polling can cache multiple results,
// so borrow the selected context again at delivery, before script runs.
void yonder_audio_graph_trace(yonder_audio_trace_t trace) { trace_audio = trace; }

void yonder_audio_graph_selected(void *handle, int status)
{
    if (!trace_audio) return;
    Context *c = handle;
    os64_lock_acquire(&c->lock);
    yonder_slow_render_t render = {c->worker_us, c->length, c->channels, (uint32_t)c->rate, c->segment, status};
    os64_lock_release(&c->lock);
    trace_audio(SLOW_AUDIO_RENDER, &render);
}

static float scratch[32][QUANTUM]; // Offline worker's partial final block.

void yonder_audio_graph_init(void (*notify)(void)) { notify_window = notify; }

static int64_t time_us(Context *c)
{
    return c->elapsed_us + (c->running ? os64_micros() - c->resumed_us : 0);
}

static void wake(void *opaque)
{
    (void)opaque;
    os64_bell_ring(&live.bell);
}

static uint64_t service(Context *c, bool *ring)
{
    if (!c->running || c->admitting) return OS64_WAIT_FOREVER;
    uint64_t now = (uint64_t)time_us(c) * (OS64_AUDIO_RATE / 1000) / 1000;
    uint64_t first = c->cursor > now ? c->cursor : now;
    bool connected;
    uint64_t next = os64_media_graph_due(c->graph, now + LEAD, &connected);
    if (!c->admitted) connected = false;
    // Disconnected sources still consume graph time while the mixer drains
    // the last connected block. They need neither a device nor queue room.
    if (!connected && c->voice.wants) {
        if (!os64_media_queue_ended(&c->queue)) {
            os64_media_queue_end(&c->queue);
            *ring = true;
        }
        if (c->voice.heard_all || c->voice.busy || c->voice.refused_device) {
            c->voice.wants = false;
            os64_media_queue_flush(&c->queue);
            *ring = true;
        }
    }
    if (next == UINT64_MAX || next > now + LEAD) {
        if (c->voice.wants) return 5;
        return next == UINT64_MAX ? OS64_WAIT_FOREVER : (next - now - LEAD) / 48 + 1;
    }
    if (first >= now + LEAD) return 2;
    if (c->voice.busy || c->voice.refused_device) {
        // The context clock advances during refusal. Frames queued for a
        // missed interval cannot be replayed on reacquisition.
        if (os64_media_queue_count(&c->queue) && c->cursor <= now)
            os64_media_queue_flush(&c->queue);
    }
    // A wake can land inside a quantum. Keep control sampling and DSP
    // on the context grid and submit the suffix that is still due.
    unsigned missed = first % QUANTUM;
    unsigned frames = QUANTUM - missed;
    if (connected && os64_media_queue_room(&c->queue) < frames) return 3;
    float left[QUANTUM] = {0}, right[QUANTUM] = {0};
    float *stereo[] = {left, right};
    if (!os64_media_graph_render_step(c->graph, first - missed, stereo)) return 0;
    if (connected) {
        int16_t pcm[2 * QUANTUM];
        os64_media_channels_stereo_s16(left + missed, right + missed, frames, pcm);
        os64_media_queue_reopen(&c->queue);
        os64_media_queue_push(&c->queue, c->queue.generation, pcm, frames, first);
        c->voice.heard_all = false;
        c->voice.wants = true;
        *ring = true;
    }
    c->cursor = first + frames;
    return 0;
}

static uint64_t render_offline(Context *c, bool *ring)
{
    if (!c->running || c->cursor >= c->length) return OS64_WAIT_FOREVER;
    // One interval per running segment. Paused time and time waiting for
    // Window delivery fall outside the worker's two clock reads.
    if (c->tracing && !c->measuring) {
        c->started_us = os64_micros();
        c->measuring = true;
        c->segment++;
    }
    if (c->pending && c->pauses[0] == c->cursor) {
        for (unsigned i = 1; i < c->pending; ++i) c->pauses[i - 1] = c->pauses[i];
        --c->pending;
        c->status = 2;
    } else {
        unsigned remaining = c->length - c->cursor;
        float *out[32];
        for (unsigned i = 0; i < c->channels; ++i)
            out[i] = remaining < QUANTUM ? scratch[i] : c->planes[i] + c->cursor;
        os64_media_graph_render(c->graph, c->cursor, out);
        if (remaining < QUANTUM)
            for (unsigned i = 0; i < c->channels; ++i)
                os64_memcpy(c->planes[i] + c->cursor, out[i], remaining * sizeof(float));
        c->cursor += QUANTUM;
        if (c->cursor < c->length) return 0;
        c->status = 1;
    }
    if (c->measuring) {
        int64_t end = os64_micros();
        c->worker_us = c->started_us >= 0 && end >= c->started_us ? end - c->started_us : -1;
        c->measuring = false;
    }
    c->running = false;
    *ring = true;
    return OS64_WAIT_FOREVER;
}

static int64_t render_main(void *arg)
{
    Renderer *r = arg;
    for (;;) {
        uint64_t wait = OS64_WAIT_FOREVER;
        bool ring = false;
        os64_lock_acquire(&r->lock);
        bool quit = r->quit;
        for (Context *c = r->contexts; c; c = c->next) {
            os64_lock_acquire(&c->lock);
            uint64_t delay = c->length ? render_offline(c, &ring) : service(c, &ring);
            os64_lock_release(&c->lock);
            if (delay < wait) wait = delay;
        }
        os64_lock_release(&r->lock);
        if (quit) return 0;
        if (ring) {
            if (r == &offline) notify_window();
            else if (r->output) os64_media_output_ring(r->output);
        }
        if (wait) os64_bell_wait(&r->bell, wait);
    }
}

static bool link_context(Context *c)
{
    if (c->linked) return true;
    Renderer *r = c->length ? &offline : &live;
    if (r->thread < 0) {
        if (os64_bell_make(&r->bell) < 0) return false;
        r->quit = false;
        r->thread = os64_thread_named(render_main, r, c->length ? "audio-offline" : "web-audio");
        if (r->thread < 0) { os64_bell_close(&r->bell); return false; }
    }
    os64_lock_acquire(&r->lock);
    c->next = r->contexts;
    r->contexts = c;
    c->linked = true;
    os64_lock_release(&r->lock);
    return true;
}

static void *context_open(double rate, uint32_t channels, uint32_t length)
{
    if (contexts >= CONTEXTS || (!length && (rate != OS64_AUDIO_RATE || channels != 2))) return NULL;
    Context *c = os64_calloc(1, sizeof(*c));
    if (!c) return NULL;
    c->graph = os64_media_graph_new(rate, channels, os64_calloc, os64_free);
    if (!c->graph) { os64_free(c); return NULL; }
    c->tracing = trace_audio != NULL;
    c->worker_us = -1;
    c->rate = rate;
    c->channels = channels;
    c->length = length;
    ++contexts;
    return c;
}

static void context_close(void *handle)
{
    if (trace_audio) trace_audio(SLOW_CLOSE_BEGIN, NULL);
    Context *c = handle;
    Renderer *r = c->length ? &offline : &live;
    if (c->linked) {
        os64_lock_acquire(&r->lock);
        Context **p = &r->contexts;
        while (*p != c) p = &(*p)->next;
        *p = c->next;
        os64_lock_release(&r->lock);
    }
    if (c->admitted) {
        os64_lock_acquire(&c->lock);
        c->voice.remove = true;
        os64_lock_release(&c->lock);
        os64_media_output_ring(r->output);
        for (;;) {
            os64_lock_acquire(&c->lock);
            bool gone = c->voice.gone;
            os64_lock_release(&c->lock);
            if (gone) break;
            os64_sleep(1);
        }
    }
    if (c->linked && !r->contexts) {
        os64_lock_acquire(&r->lock);
        r->quit = true;
        os64_lock_release(&r->lock);
        os64_bell_ring(&r->bell);
        if (trace_audio) trace_audio(SLOW_JOIN_BEGIN, NULL);
        os64_thread_join(r->thread, NULL);
        if (trace_audio) trace_audio(SLOW_JOIN_END, NULL);
        os64_close(r->thread);
        r->thread = -1;
        os64_bell_close(&r->bell);
        r->output = NULL;
    }
    os64_media_graph_free(c->graph);
    --contexts;
    os64_free(c);
    if (trace_audio) trace_audio(SLOW_CLOSE_END, NULL);
}

// Window thread. Defer the mixer until activation and a scheduled source.
static void prepare_live(Context *c)
{
    if (c->admitted || !c->running) return;
    if (!live.output) live.output = yonder_media_shared_output();
    // Linking can wake an existing worker before the mixer returns.
    // Preserve the first block until admission has a definite outcome.
    os64_lock_acquire(&c->lock);
    c->admitting = true;
    os64_media_queue_init(&c->queue, c->storage, LEAD);
    c->voice = (os64_media_output_voice_t){.lock=&c->lock, .queue=&c->queue, .room=wake, .look=wake,
        .refused=OS64_MEDIA_VOICE_PLAY_ON, .gain=1, .position=-1};
    os64_lock_release(&c->lock);
    bool admitted = link_context(c) && live.output && os64_media_output_add(live.output, &c->voice) >= 0;
    os64_lock_acquire(&c->lock);
    c->admitted = admitted;
    c->admitting = false;
    os64_lock_release(&c->lock);
}

static void context_run(void *handle, bool run)
{
    Context *c = handle;
    os64_lock_acquire(&c->lock);
    if (c->length && (!c->linked || c->cursor >= c->length || c->status)) {
        os64_lock_release(&c->lock);
        return;
    }
    bool audible;
    if (run != c->running) {
        if (!c->length) {
            c->elapsed_us = time_us(c);
            c->resumed_us = os64_micros();
            if (!run) c->voice.wants = false;
            else if (c->admitted && os64_media_queue_count(&c->queue)) c->voice.wants = true;
        }
        c->running = run;
    }
    bool scheduled = !c->length && os64_media_graph_due(c->graph, UINT64_MAX, &audible) != UINT64_MAX;
    os64_lock_release(&c->lock);
    if (scheduled) prepare_live(c);
    if (c->linked) os64_bell_ring(c->length ? &offline.bell : &live.bell);
    if (c->admitted) os64_media_output_ring(live.output);
}

static double clock_seconds(Context *c)
{
    return c->length ? c->cursor / c->rate : time_us(c) / 1000000.0;
}

static double context_time(void *handle)
{
    Context *c = handle;
    os64_lock_acquire(&c->lock);
    double result = clock_seconds(c);
    os64_lock_release(&c->lock);
    return result;
}

static int edit(void *handle, os64_media_graph_change_t *cmd)
{
    Context *c = handle;
    os64_lock_acquire(&c->lock);
    int result = os64_media_graph_edit(c->graph, cmd, clock_seconds(c));
    // The mixer can still own the last block after the final source ends.
    if (!result && cmd->op == OS64_GRAPH_DRAINING && c->running && c->voice.wants)
        cmd->result = 1;
    os64_lock_release(&c->lock);
    if (!result && cmd->op == OS64_GRAPH_SWEEP) os64_media_graph_dispose(c->graph, cmd->sweep);
    if (!c->length && !result && cmd->op != OS64_GRAPH_DRAINING) {
        if (cmd->op == OS64_GRAPH_START) prepare_live(c);
        if (c->linked && cmd->op != OS64_GRAPH_VALUE && cmd->op != OS64_GRAPH_ENDED) wake(NULL);
    }
    return result;
}

static bool submit_render(void *handle, float *const *planes)
{
    Context *c = handle;
    if (!c->length || c->linked || !notify_window || !link_context(c)) return false;
    os64_lock_acquire(&c->lock);
    for (unsigned i = 0; i < c->channels; ++i) c->planes[i] = planes[i];
    c->running = true;
    os64_lock_release(&c->lock);
    os64_bell_ring(&offline.bell);
    return true;
}

static int transition(void *handle)
{
    Context *c = handle;
    os64_lock_acquire(&c->lock);
    int status = c->status;
    c->status = 0;
    os64_lock_release(&c->lock);
    return status;
}

static bool pause_at(void *handle, double seconds)
{
    Context *c = handle;
    if (!(seconds >= 0 && seconds < c->length / c->rate)) return false;
    uint64_t frame = ((uint64_t)(seconds * c->rate) + QUANTUM - 1) / QUANTUM * QUANTUM;
    os64_lock_acquire(&c->lock);
    unsigned i = 0;
    while (i < c->pending && c->pauses[i] < frame) ++i;
    // Rounding a past request up to the current boundary would pause
    // the worker again as soon as it resumed.
    bool ok = seconds >= clock_seconds(c) && c->pending < PAUSES &&
              frame >= c->cursor && frame < c->length &&
              (i == c->pending || c->pauses[i] != frame);
    if (ok) {
        for (unsigned j = c->pending; j > i; --j) c->pauses[j] = c->pauses[j - 1];
        c->pauses[i] = frame;
        ++c->pending;
    }
    os64_lock_release(&c->lock);
    return ok;
}

const os64_dom_audio_graph_t yonder_audio_graph_ops = {
    context_open, context_close, context_time, context_run, edit, submit_render, transition, pause_at
};
