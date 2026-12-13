// The window owns context and source handles. The render worker visits a
// context under the list lock, then its voice lock. The device mixer takes
// the voice lock independently. Calls into the mixer are outside both.
#include "media.h"
#include <os64/audio.h>
#include <os64/bell.h>
#include <os64/lock.h>
#include <os64/media_buffer_source.h>
#include <os64/media_channels.h>
#include <os64/media_output.h>
#include <os64/os64.h>
#include <os64/thread.h>

enum { QUANTUM = 128, LEAD = 1536, CONTEXTS = 16 };

typedef struct Source {
    struct Source *next;
    os64_media_buffer_source_t voice;
    os64_media_buffer_region_t region;
    double rate;
    bool started, empty, connected;
} Source;

typedef struct Context {
    struct Context *next;
    Source *sources;
    os64_lock_t lock;
    os64_media_output_voice_t voice;
    os64_media_queue_t queue;
    int16_t storage[LEAD * 2];
    uint64_t cursor;
    int64_t elapsed_us, resumed_us;
    bool running;
} Context;

static struct {
    os64_lock_t lock;
    os64_bell_t bell;
    int64_t thread;
    os64_media_output_t *output;
    Context *contexts;
    bool quit;
    float scratch[32][QUANTUM];
} renderer = {.bell = OS64_BELL_NONE, .thread = -1};

static uint64_t frame_at(double seconds)
{
    if (seconds >= (double)INT64_MAX / OS64_AUDIO_RATE) return INT64_MAX;
    double frame = seconds * OS64_AUDIO_RATE;
    uint64_t first = (uint64_t)frame;
    return first + (frame > (double)first);
}

static int64_t time_us(Context *c)
{
    return c->elapsed_us + (c->running ? os64_micros() - c->resumed_us : 0);
}

static void wake(void *opaque)
{
    (void)opaque;
    os64_bell_ring(&renderer.bell);
}

static void render_source(Source *s, uint64_t first, float *stereo[2])
{
    if (s->empty) {
        uint64_t end = s->voice.start_frame < s->voice.stop_frame ? s->voice.start_frame : s->voice.stop_frame;
        if (first + QUANTUM >= end) {
            s->voice.ended = true;
            s->voice.ended_frame = end;
        }
        return;
    }
    os64_media_buffer_source_t *v = &s->voice;
    const os64_media_buffer_region_t *region = s->region.duration >= 0 ? &s->region : NULL;
    while (!v->ended && v->next_frame != v->start_frame && v->next_frame < first) {
        uint64_t gap = first - v->next_frame;
        os64_media_buffer_source_render_region(v, v->next_frame, gap > UINT32_MAX ? UINT32_MAX : (uint32_t)gap,
                                             s->rate, 0, region, NULL);
    }
    if (v->ended) return;
    float *out[32];
    const float *input[32];
    if (s->connected) {
        for (unsigned i = 0; i < v->channels; ++i) {
            input[i] = out[i] = renderer.scratch[i];
            os64_memset(out[i], 0, QUANTUM * sizeof(float));
        }
    }
    os64_media_buffer_source_render_region(v, first, QUANTUM, s->rate, 0, region, s->connected ? out : NULL);
    if (s->connected)
        os64_media_channels_add(input, v->channels, stereo, 2, QUANTUM, OS64_MEDIA_CHANNELS_SPEAKERS);
}

// One quantum per visit lets another context feed the mixer between blocks.
static uint64_t service(Context *c, bool *ring)
{
    if (!c->running) return OS64_WAIT_FOREVER;
    uint64_t now = (uint64_t)time_us(c) * (OS64_AUDIO_RATE / 1000) / 1000;
    uint64_t first = c->cursor > now ? c->cursor : now;
    uint64_t next = UINT64_MAX;
    bool connected = false;
    for (Source *s = c->sources; s; s = s->next) {
        if (!s->started || s->voice.ended) continue;
        uint64_t due = s->voice.start_frame < s->voice.stop_frame ? s->voice.start_frame : s->voice.stop_frame;
        if (due < next) next = due;
        // Prefill toward an audible onset with timestamped silence. Opening
        // the mixer early must not move the first note ahead of its frame.
        if (s->connected && !s->empty && s->voice.start_frame <= now + LEAD &&
            s->voice.stop_frame > s->voice.start_frame) connected = true;
    }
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
    if (connected && os64_media_queue_room(&c->queue) < QUANTUM) return 3;
    float left[QUANTUM] = {0}, right[QUANTUM] = {0};
    float *stereo[] = {left, right};
    for (Source *s = c->sources; s; s = s->next) {
        if (!s->started || s->voice.ended) continue;
        if (s->voice.start_frame >= first + QUANTUM && s->voice.stop_frame > first + QUANTUM) continue;
        render_source(s, first, stereo);
    }
    if (connected) {
        int16_t pcm[2 * QUANTUM];
        os64_media_channels_stereo_s16(left, right, QUANTUM, pcm);
        os64_media_queue_reopen(&c->queue);
        os64_media_queue_push(&c->queue, c->queue.generation, pcm, QUANTUM, first);
        c->voice.heard_all = false;
        c->voice.wants = true;
        *ring = true;
    }
    c->cursor = first + QUANTUM;
    return 0;
}

static int64_t render_main(void *unused)
{
    (void)unused;
    for (;;) {
        uint64_t wait = OS64_WAIT_FOREVER;
        bool ring = false;
        os64_lock_acquire(&renderer.lock);
        bool quit = renderer.quit;
        for (Context *c = renderer.contexts; c; c = c->next) {
            os64_lock_acquire(&c->lock);
            uint64_t delay = service(c, &ring);
            os64_lock_release(&c->lock);
            if (delay < wait) wait = delay;
        }
        os64_lock_release(&renderer.lock);
        if (quit) return 0;
        if (ring) os64_media_output_ring(renderer.output);
        if (wait) os64_bell_wait(&renderer.bell, wait);
    }
}

static void *context_open(void)
{
    unsigned count = 0;
    for (Context *c = renderer.contexts; c; c = c->next) ++count; // window owns list mutations
    if (count >= CONTEXTS) return NULL;
    Context *c = os64_calloc(1, sizeof(*c));
    if (!c) return NULL;
    if (renderer.thread < 0) {
        renderer.output = yonder_media_shared_output();
        if (!renderer.output || os64_bell_make(&renderer.bell) < 0) goto fail;
        renderer.quit = false;
        renderer.thread = os64_thread_named(render_main, NULL, "web-audio");
        if (renderer.thread < 0) { os64_bell_close(&renderer.bell); goto fail; }
    }
    os64_media_queue_init(&c->queue, c->storage, LEAD);
    c->voice = (os64_media_output_voice_t){.lock=&c->lock, .queue=&c->queue, .room=wake, .look=wake,
        .refused=OS64_MEDIA_VOICE_PLAY_ON, .gain=1, .position=-1};
    if (os64_media_output_add(renderer.output, &c->voice) < 0) goto fail;
    os64_lock_acquire(&renderer.lock);
    c->next = renderer.contexts;
    renderer.contexts = c;
    os64_lock_release(&renderer.lock);
    return c;
fail:
    os64_free(c);
    return NULL;
}

static void context_close(void *handle)
{
    Context *c = handle;
    os64_lock_acquire(&renderer.lock);
    Context **p = &renderer.contexts;
    while (*p != c) p = &(*p)->next;
    *p = c->next;
    os64_lock_release(&renderer.lock);
    os64_lock_acquire(&c->lock);
    c->voice.remove = true;
    os64_lock_release(&c->lock);
    os64_media_output_ring(renderer.output);
    for (;;) {
        os64_lock_acquire(&c->lock);
        bool gone = c->voice.gone;
        os64_lock_release(&c->lock);
        if (gone) break;
        os64_sleep(1);
    }
    os64_free(c);
    if (!renderer.contexts) {
        os64_lock_acquire(&renderer.lock);
        renderer.quit = true;
        wake(NULL);
        os64_lock_release(&renderer.lock);
        os64_thread_join(renderer.thread, NULL);
        os64_close(renderer.thread);
        renderer.thread = -1;
        os64_bell_close(&renderer.bell);
    }
}

static void context_run(void *handle, bool run)
{
    Context *c = handle;
    os64_lock_acquire(&c->lock);
    if (run != c->running) {
        c->elapsed_us = time_us(c);
        c->resumed_us = os64_micros();
        c->running = run;
        if (!run) c->voice.wants = false;
        else if (os64_media_queue_count(&c->queue)) c->voice.wants = true;
    }
    os64_lock_release(&c->lock);
    wake(NULL);
    os64_media_output_ring(renderer.output);
}

static double context_time(void *handle)
{
    Context *c = handle;
    return time_us(c) / 1000000.0; // running and the clock origins are window-owned
}

static void *source_reserve(void *handle)
{
    Context *c = handle;
    Source *s = os64_calloc(1, sizeof(*s));
    if (s) {
        s->region.duration = -1;
        os64_lock_acquire(&c->lock);
        s->next = c->sources;
        c->sources = s;
        os64_lock_release(&c->lock);
    }
    return s;
}
void yonder_audio_source_duration(void *source, double input_frames)
{
    Source *s = source;
    s->region.duration = input_frames;
}

static void source_start(void *handle, void *source, const float *const *planes,
                         uint32_t channels, uint32_t length, float sample_rate,
                         double when, double offset, double rate, bool connected)
{
    Context *c = handle;
    Source *s = source;
    os64_lock_acquire(&c->lock);
    uint64_t start = frame_at(when);
    uint64_t now = frame_at(context_time(c));
    if (start < now) start = now;
    s->empty = !length || s->region.duration == 0;
    if (!s->empty) {
        os64_media_buffer_source_init(&s->voice, planes, channels, length, sample_rate, OS64_AUDIO_RATE,
                                      start, offset < length / (double)sample_rate ? offset * sample_rate : length);
        s->region.offset = s->voice.position;
    } else { s->voice.start_frame = start; s->voice.stop_frame = UINT64_MAX; }
    s->rate = rate;
    s->connected = connected;
    s->started = true;
    os64_lock_release(&c->lock);
    wake(NULL);
}
static void source_update(void *handle, void *source, double rate, bool connected, double stop)
{
    Context *c = handle;
    Source *s = source;
    os64_lock_acquire(&c->lock);
    s->rate = rate;
    s->connected = connected;
    if (stop >= 0) os64_media_buffer_source_stop(&s->voice, frame_at(stop));
    os64_lock_release(&c->lock);
    wake(NULL);
}
static bool source_ended(void *handle, void *source)
{
    Context *c = handle;
    Source *s = source;
    os64_lock_acquire(&c->lock);
    bool done = s->voice.ended && context_time(c) * OS64_AUDIO_RATE >= s->voice.ended_frame;
    os64_lock_release(&c->lock);
    return done;
}
static void source_release(void *handle, void *source)
{
    Context *c = handle;
    Source *s = source;
    os64_lock_acquire(&c->lock);
    Source **p = &c->sources;
    while (*p != s) p = &(*p)->next;
    *p = s->next;
    os64_lock_release(&c->lock);
    os64_free(s);
    wake(NULL);
}
const os64_dom_audio_live_t yonder_audio_live_ops = {
    context_open, context_close, context_run, context_time, source_reserve,
    source_start, source_update, source_ended, source_release
};
