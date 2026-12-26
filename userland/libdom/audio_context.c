#include "internal.h"
#include "audio_buffer.h"
#include <math.h>
#include "../libmedia/include/os64/media_graph.h"

#ifndef LIBDOM_AUDIO_JS
#define LIBDOM_AUDIO_JS "libdom/audio_context.js"
#endif
__asm__(".section .rodata\n.hidden d_audio_js, d_audio_js_end\n"
        "d_audio_js:\n.incbin \"" LIBDOM_AUDIO_JS "\"\nd_audio_js_end:\n.byte 0\n.previous");
extern const char d_audio_js[], d_audio_js_end[];

// A private JS object and the binding can disappear in either order.
// Finalization records death without touching the Window or renderer.
static JSClassID lifetime_class;
typedef struct {
    uint32_t id;
    unsigned refs;
    bool dead, noticed;
} Lifetime;

static void drop(JSRuntime *rt, Lifetime *record)
{
    if (record && !--record->refs) js_free_rt(rt, record);
}

static void finalize(JSRuntime *rt, JSValue value)
{
    Lifetime *record = JS_GetOpaque(value, os64_js_class_id(&lifetime_class));
    if (record) {
        record->dead = true;
        drop(rt, record);
    }
}

static JSValue token(JSContext *ctx)
{
    JSValue object = JS_NewObjectProtoClass(ctx, JS_NULL, os64_js_class_id(&lifetime_class));
    if (JS_IsException(object)) return object;
    Lifetime *record = js_mallocz(ctx, sizeof(*record));
    if (!record) { JS_FreeValue(ctx, object); return JS_EXCEPTION; }
    record->refs = 1;
    JS_SetOpaque(object, record);
    return object;
}

typedef struct DAudioSource {
    struct DAudioSource *next;
    DAudioSamples samples;
    void *handle;
    uint32_t id;
} DAudioSource;

typedef struct DAudioContext {
    struct DAudioContext *next;
    DAudioSource *sources;
    void *handle;
    uint32_t id, length, channels;
    float rate;
    JSValue output, complete, delivery;
    Lifetime *owner, *nodes[OS64_GRAPH_NODES];
    os64_media_graph_sweep_t sweep;
    uint64_t collect_after;
    bool dirty, draining, rendering;
    int status;
} DAudioContext;

typedef struct DAudioDecode {
    struct DAudioDecode *next;
    void *handle;
    JSValue complete;
    size_t bytes;
    uint32_t context, channels, frames, rate;
    int status;
} DAudioDecode;

static void retire(os64_dom_t *dom, DAudioContext *c, unsigned slot)
{
    drop(dom->engine, c->nodes[slot]);
    c->nodes[slot] = NULL;
}

static void release_source(os64_dom_t *dom, DAudioContext *c, DAudioSource **link)
{
    DAudioSource *s = *link;
    *link = s->next;
    if (dom->audio_graph) {
        if (c->handle) {
            os64_media_graph_change_t release = {.op=OS64_GRAPH_RELEASE, .node=s->id};
            if (!dom->audio_graph->edit(c->handle, &release)) {
                for (unsigned i = 1; i < OS64_GRAPH_NODES; ++i)
                    if (c->nodes[i] && c->nodes[i]->id == s->id) { retire(dom, c, i); break; }
                c->dirty = true;
            }
        }
    } else dom->audio_live->release(c->handle, s->handle);
    d_audio_samples_release(&s->samples);
    d_free(dom, s);
}

static void close_context(os64_dom_t *dom, DAudioContext **link)
{
    DAudioContext *c = *link;
    *link = c->next;
    for (DAudioDecode *job = dom->audio_jobs; job; job = job->next) {
        if (job->context == c->id && job->handle) {
            dom->audio_decode->release(job->handle);
            job->handle = NULL;
            job->bytes = 0;
            job->status = -2;
        }
    }
    if (dom->audio_graph) {
        dom->audio_graph->close(c->handle);
        c->handle = NULL;
        JS_FreeValueRT(dom->engine, c->complete);
        JS_FreeValueRT(dom->engine, c->output);
    }
    while (c->sources) release_source(dom, c, &c->sources);
    if (c->handle) dom->audio_live->close(c->handle);
    for (unsigned i = 1; i < OS64_GRAPH_NODES; ++i) retire(dom, c, i);
    JS_FreeValueRT(dom->engine, c->delivery);
    drop(dom->engine, c->owner);
    d_free(dom, c);
}

static unsigned sweep_nodes(os64_dom_t *dom, DAudioContext *c)
{
    if (!dom->audio_graph) return 0;
    bool dead = false;
    for (unsigned i = 1; i < OS64_GRAPH_NODES; ++i) {
        Lifetime *r = c->nodes[i];
        c->sweep.hold[i] = r && !r->dead;
        if (r && r->dead) {
            dead = true;
            if (!r->noticed) c->dirty = true;
            r->noticed = true;
        }
    }
    if (!dead || !c->dirty) return 0;
    os64_media_graph_change_t cmd = {.op=OS64_GRAPH_SWEEP, .sweep=&c->sweep};
    if (dom->audio_graph->edit(c->handle, &cmd)) return 0;
    c->dirty = false;
    unsigned freed = 0;
    for (unsigned i = 1; i < OS64_GRAPH_NODES; ++i)
        if (c->sweep.retired[i]) { retire(dom, c, i); ++freed; }
    return freed;
}

static unsigned sweep_contexts(os64_dom_t *dom, bool nodes)
{
    unsigned freed = 0;
    DAudioContext **link = &dom->audio_contexts;
    while (*link) {
        DAudioContext *c = *link;
        if (c->owner->dead && JS_IsUndefined(c->delivery) && !c->rendering) {
            close_context(dom, link);
            ++freed;
        } else {
            if (nodes) sweep_nodes(dom, c);
            link = &c->next;
        }
    }
    return freed;
}

static unsigned sweep_windows(os64_dom_t *dom, bool nodes)
{
    if (!dom->cluster) return sweep_contexts(dom, nodes);
    unsigned freed = 0;
    for (size_t i = 0; i < dom->cluster->count; ++i) {
        os64_dom_t *member = dom->cluster->members[i];
        if (!member->closed) freed += sweep_contexts(member, nodes);
    }
    return freed;
}

void d_audio_sweep(os64_dom_t *dom)
{
    sweep_windows(dom, true);
}

static unsigned free_slot(DAudioContext *c)
{
    for (unsigned i = 1; i < OS64_GRAPH_NODES; ++i) if (!c->nodes[i]) return i;
    return 0;
}

// A capacity check can run inside a listener. No render lock is held,
// and finalizers merely mark records. Never replay sample acquisition.
static int graph_edit(os64_dom_t *dom, DAudioContext *c, os64_media_graph_change_t *cmd,
                      os64_media_graph_init_t *init, Lifetime *record)
{
    bool collected = false;
    for (;;) {
        if (record) init->slot = free_slot(c);
        int result = record && !init->slot ? OS64_GRAPH_FULL : dom->audio_graph->edit(c->handle, cmd);
        if (!result) {
            if (record) {
                record->id = cmd->node;
                ++record->refs;
                c->nodes[init->slot] = record;
                cmd->result = init->slot;
            }
            if (cmd->op == OS64_GRAPH_DISCONNECT) c->dirty = true;
        }
        if (result != OS64_GRAPH_FULL || collected || cmd->op == OS64_GRAPH_START ||
            cmd->op == OS64_GRAPH_ASSIGN) return result;
        c->dirty = true;
        if (sweep_nodes(dom, c)) continue;
        uint64_t now = d_host_now_ms(dom);
        if (now < c->collect_after) return result;
        JS_RunGC(dom->engine);
        collected = true;
        if (!sweep_nodes(dom, c)) {
            c->collect_after = d_host_now_ms(dom) + 1000;
            return result;
        }
    }
}

static bool ended(os64_dom_t *dom, DAudioContext *c, DAudioSource *s)
{
    if (!dom->audio_graph) return dom->audio_live->ended(c->handle, s->handle);
    os64_media_graph_change_t cmd = {.op=OS64_GRAPH_ENDED, .node=s->id};
    return !dom->audio_graph->edit(c->handle, &cmd) && cmd.result != 0;
}

void os64_dom_set_audio_render_observer(os64_dom_t *dom, void (*observer)(void *, int))
{
    if (dom) dom->audio_render_observer = observer;
}

void os64_dom_set_audio_graph(os64_dom_t *dom, const os64_dom_audio_graph_t *provider)
{
    if (dom && !dom->audio_contexts) dom->audio_graph = provider;
}

// Sample lifetime follows rendering even if the page cancels a notification
// timer. A later finished query for a reaped source sees its completion.
void d_audio_contexts_reap(os64_dom_t *dom)
{
    for (DAudioContext *c = dom->audio_contexts; c; c = c->next) {
        DAudioSource **link = &c->sources;
        while (*link) {
            if (dom->audio_graph) {
                // Keep the controls readable until the Window snapshots
                // their final values and acknowledges the ended source.
                if ((*link)->samples.channels && ended(dom, c, *link))
                    d_audio_samples_release(&(*link)->samples);
                link = &(*link)->next;
            } else if (ended(dom, c, *link)) release_source(dom, c, link);
            else link = &(*link)->next;
        }
    }
}

void os64_dom_set_audio_decode(os64_dom_t *dom, const os64_dom_audio_decode_t *provider)
{
    if (dom && !dom->audio_jobs)
        dom->audio_decode = provider && provider->submit && provider->poll && provider->copy && provider->release
            ? provider : NULL;
}

static void drop_decode(os64_dom_t *dom, DAudioDecode *job)
{
    if (job->handle) dom->audio_decode->release(job->handle);
    JS_FreeValueRT(dom->engine, job->complete);
    d_free(dom, job);
}

static JSValue decode(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int op, JSValue *data)
{
    (void)self; (void)op;
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (!dom) return JS_EXCEPTION;
    uint32_t context;
    if (argc != 4 || !d_is_array_buffer(argv[0]) || !JS_IsFunction(ctx, argv[1]) || JS_ToUint32(ctx, &context, argv[2]))
        return JS_ThrowTypeError(ctx, "Expected an ArrayBuffer");
    // The JS context retains its rate after close. The handle tracks
    // cancellation of work submitted while the native context is open.
    double sample_rate;
    if (!JS_IsNumber(argv[3]) || JS_ToFloat64(ctx, &sample_rate, argv[3]) ||
        !(sample_rate >= 8000 && sample_rate <= 96000))
        return JS_ThrowTypeError(ctx, "Invalid decode sample rate");
    uint32_t rate = (uint32_t)sample_rate;
    int resizable = d_resizable_buffer_source(dom, ctx, argv[0]);
    if (resizable < 0) return JS_EXCEPTION;
    if (resizable) return JS_ThrowTypeError(ctx, "Expected a fixed ArrayBuffer");
    size_t bytes;
    uint8_t *input = JS_GetArrayBuffer(ctx, &bytes, argv[0]);
    if (!input && JS_HasException(ctx)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return d_error(ctx, "DataCloneError", "Audio input is detached");
    }
    unsigned count = 0;
    size_t queued = 0;
    DAudioDecode **tail = &dom->audio_jobs;
    while (*tail) {
        ++count;
        queued += (*tail)->bytes;
        tail = &(*tail)->next;
    }
    DAudioDecode *job = NULL;
    if (dom->audio_decode && bytes && count < 8 && bytes <= ((size_t)64 << 20) - queued) {
        job = d_alloc(dom, sizeof(*job));
        if (job) job->handle = dom->audio_decode->submit(&dom->audio_decode_owner, input, bytes, rate);
    }
    JS_DetachArrayBuffer(ctx, argv[0]);
    if (!job || !job->handle) {
        if (job) d_free(dom, job);
        return d_error(ctx, "EncodingError", "Audio decode unavailable or over budget");
    }
    job->rate = rate;
    job->context = context;
    job->bytes = bytes;
    job->complete = JS_DupValue(ctx, argv[1]);
    *tail = job;
    return JS_UNDEFINED;
}

static bool render_ready(const os64_dom_t *dom, DAudioContext *c)
{
    if (!c->rendering) return false;
    if (!c->status) c->status = dom->audio_graph->poll(c->handle);
    return c->status != 0;
}

static bool render_fire(os64_dom_t *dom, DAudioContext *c, os64_js_outcome_t *outcome)
{
    const char *name = "[Web Audio render]";
    if (os64_js_realm_task_begin(dom->realm, OS64_JS_ABI_ID, name, outcome) != OS64_JS_OK) return false;
    os64_js_outcome_t access;
    JSContext *ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &access);
    if (ctx) {
        int status = c->status;
        if (dom->audio_render_observer && c->handle) dom->audio_render_observer(c->handle, status);
        c->status = 0;
        JSValue complete = JS_DupValue(ctx, c->complete);
        JSValue buffer = status == 1 ? JS_DupValue(ctx, c->output) : JS_NULL;
        if (status == 1) {
            // Successful rendering retires the graph. Give pending jobs
            // the same Window lifetime as decodes submitted after completion
            // before the completion callback can close the native context.
            for (DAudioDecode *job = dom->audio_jobs; job; job = job->next)
                if (job->context == c->id) job->context = 0;
        }
        if (status != 2) {
            c->rendering = false;
            JS_FreeValue(ctx, c->complete);
            JS_FreeValue(ctx, c->output);
            c->complete = c->output = JS_UNDEFINED;
        }
        JSValueConst args[] = {JS_NewInt32(ctx, status), buffer};
        os64_js_outcome_t call;
        os64_js_realm_call(dom->realm, OS64_JS_ABI_ID, complete, JS_UNDEFINED, 2, args, NULL, &call);
        d_outcome_fold(outcome, &call);
        if (call.status == OS64_JS_EXCEPTION) d_errors_fire(dom, outcome);
        JS_FreeValue(ctx, buffer);
        JS_FreeValue(ctx, complete);
    } else d_outcome_fold(outcome, &access);
    d_task_finish(dom, outcome);
    d_task_close(dom, name, outcome);
    return true;
}

// Cache transitions until the selected Window runs its media task. Frames
// can be selected without a root media-element update in the same turn.
bool d_audio_jobs_poll(const os64_dom_t *dom)
{
    bool ready = false;
    for (DAudioContext *c = dom->audio_contexts; c; c = c->next)
        if (render_ready(dom, c)) ready = true;
    for (DAudioDecode *job = dom->audio_jobs; job; job = job->next) {
        if (!job->status) job->status = dom->audio_decode->poll(job->handle, &job->channels, &job->frames);
        if (job->status) ready = true;
    }
    return ready;
}

bool d_audio_jobs_fire(os64_dom_t *dom, os64_js_outcome_t *outcome)
{
    for (DAudioContext *c = dom->audio_contexts; c; c = c->next)
        if (render_ready(dom, c)) return render_fire(dom, c, outcome);
    DAudioDecode **link = &dom->audio_jobs;
    while (*link && !(*link)->status) link = &(*link)->next;
    DAudioDecode *job = *link;
    if (!job) return false;
    const char *name = "[Web Audio decode]";
    if (os64_js_realm_task_begin(dom->realm, OS64_JS_ABI_ID, name, outcome) != OS64_JS_OK) return false;
    *link = job->next;
    os64_js_outcome_t access;
    JSContext *ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &access);
    if (ctx) {
        JSValue value = job->status > 0 ? d_audio_decoded_buffer(dom, ctx, job->channels, job->frames, job->rate, job->handle)
                                        : JS_NULL;
        bool closed = job->status == -2;
        JSValue complete = JS_DupValue(ctx, job->complete);
        drop_decode(dom, job);
        if (JS_IsException(value) && d_exception_catchable(ctx)) {
            JS_FreeValue(ctx, JS_GetException(ctx));
            value = JS_NULL;
        }
        if (!JS_IsException(value)) {
            JSValue error = JS_NULL;
            if (closed) error = d_dom_exception_new(dom, ctx, "InvalidStateError", "AudioContext closed during decode");
            else if (JS_IsNull(value)) error = d_dom_exception_new(dom, ctx, "EncodingError", "Audio decode failed");
            if (!JS_IsException(error)) {
                JSValueConst args[] = {value, error};
                os64_js_outcome_t call;
                os64_js_realm_call(dom->realm, OS64_JS_ABI_ID, complete, JS_UNDEFINED, 2, args, NULL, &call);
                d_outcome_fold(outcome, &call);
                if (call.status == OS64_JS_EXCEPTION) d_errors_fire(dom, outcome);
            }
            JS_FreeValue(ctx, error);
        }
        JS_FreeValue(ctx, complete);
        JS_FreeValue(ctx, value);
    } else {
        drop_decode(dom, job);
        d_outcome_fold(outcome, &access);
    }
    d_task_finish(dom, outcome);
    d_task_close(dom, name, outcome);
    return true;
}

void d_audio_contexts_close(os64_dom_t *dom)
{
    while (dom->audio_jobs) {
        DAudioDecode *job = dom->audio_jobs;
        dom->audio_jobs = job->next;
        drop_decode(dom, job);
    }
    while (dom->audio_contexts) close_context(dom, &dom->audio_contexts);
}

void os64_dom_set_audio_source_duration(os64_dom_t *dom, os64_dom_audio_source_duration_fn set_duration)
{
    if (dom) dom->audio_source_duration = set_duration;
}

enum { OPEN, RUN, CLOCK, CLOSE, START, UPDATE, FINISHED, GRAPH, SLOTS, TOKEN, PIN, DRAINING, EDIT, RENDER, PAUSE };
static JSValue graph_command(os64_dom_t *dom, JSContext *ctx, DAudioContext *c,
                             int argc, JSValueConst *argv, int op)
{
    const os64_dom_audio_graph_t *graph = dom->audio_graph;
    if (!graph) return d_error(ctx, "NotSupportedError", "Audio graph unavailable");
    if (op == RENDER) {
        if (!c->length || c->rendering || argc != 2 || !JS_IsFunction(ctx, argv[1]))
            return d_error(ctx, "InvalidStateError", "Cannot render this context");
        float *planes[D_AUDIO_CHANNELS];
        JSValue buffer = d_audio_render_buffer(dom, ctx, c->channels, c->length, c->rate, planes);
        if (JS_IsException(buffer)) return buffer;
        if (!graph->render(c->handle, planes)) {
            JS_FreeValue(ctx, buffer);
            return d_error(ctx, "NotSupportedError", "Offline renderer unavailable");
        }
        c->rendering = true;
        c->output = buffer;
        c->complete = JS_DupValue(ctx, argv[1]);
        return JS_UNDEFINED;
    }
    if (op == PAUSE) {
        double when;
        if (!c->length || argc != 2 || !JS_IsNumber(argv[1]) || JS_ToFloat64(ctx, &when, argv[1]) ||
            !graph->pause_at(c->handle, when))
            return d_error(ctx, "InvalidStateError", "Invalid suspension time");
        return JS_UNDEFINED;
    }
    os64_media_graph_change_t cmd = {0};
    int32_t action;
    if (argc != 9 && argc != 22) return JS_ThrowTypeError(ctx, "Invalid graph command");
    for (int i = 1; i <= 7; ++i)
        if (!JS_IsNumber(argv[i])) return JS_ThrowTypeError(ctx, "Invalid graph number");
    if (JS_ToInt32(ctx, &action, argv[1]) || JS_ToUint32(ctx, &cmd.node, argv[2]) ||
        JS_ToInt32(ctx, &cmd.target, argv[3]) || JS_ToInt32(ctx, &cmd.param, argv[4]) ||
        JS_ToFloat64(ctx, &cmd.a, argv[5]) || JS_ToFloat64(ctx, &cmd.b, argv[6]) ||
        JS_ToFloat64(ctx, &cmd.c, argv[7])) return JS_EXCEPTION;
    cmd.op = action;
    os64_media_graph_init_t init = {0};
    Lifetime *record = NULL;
    if (cmd.op == OS64_GRAPH_CREATE) {
        if (argc != 22) return JS_ThrowTypeError(ctx, "Invalid graph constructor");
        // No coercion may reenter page code while c is borrowed.
        for (int i = 9; i <= 13; ++i)
            if (!JS_IsNumber(argv[i])) return JS_ThrowTypeError(ctx, "Invalid audio option");
        if (JS_ToUint32(ctx, &init.channels, argv[9]) ||
            JS_ToUint32(ctx, &init.mode, argv[10]) || JS_ToUint32(ctx, &init.shape, argv[11]) ||
            JS_ToFloat64(ctx, &init.loop_start, argv[12]) || JS_ToFloat64(ctx, &init.loop_end, argv[13]))
            return JS_ThrowTypeError(ctx, "Invalid initial audio state");
        record = JS_GetOpaque2(ctx, argv[21], os64_js_class_id(&lifetime_class));
        if (!record) return JS_EXCEPTION;
        if (record->id) return JS_ThrowTypeError(ctx, "Reused audio token");
        init.discrete = JS_ToBool(ctx, argv[14]);
        init.loop = JS_ToBool(ctx, argv[15]);
        init.raw = cmd.b != 0;
        for (unsigned i = 0; i < 5; ++i) {
            if (JS_IsUndefined(argv[16+i])) continue;
            if (!JS_IsNumber(argv[16+i]) || JS_ToFloat64(ctx, &init.values[i], argv[16+i]))
                return JS_ThrowTypeError(ctx, "Invalid initial audio value");
            init.specified |= 1u << i;
        }
        cmd.init = &init;
    }
    DAudioSource *s = NULL;
    if (cmd.op == OS64_GRAPH_RELEASE || cmd.op == OS64_GRAPH_ASSIGN) {
        DAudioSource **link = &c->sources;
        while (*link && (*link)->id != cmd.node) link = &(*link)->next;
        if (!*link || cmd.op == OS64_GRAPH_RELEASE) {
            if (*link) release_source(dom, c, link);
            return JS_UNDEFINED;
        }
        s = *link;
        if (s->samples.channels || ended(dom, c, s)) return JS_UNDEFINED;
    }
    if (cmd.op == OS64_GRAPH_START || cmd.op == OS64_GRAPH_ASSIGN) {
        if (!s) s = d_alloc(dom, sizeof(*s));
        if (!s) return JS_ThrowOutOfMemory(ctx);
        if (!JS_IsNull(argv[8]) && d_audio_buffer_acquire(ctx, argv[8], &s->samples) < 0) {
            if (cmd.op == OS64_GRAPH_START) d_free(dom, s);
            return JS_EXCEPTION;
        }
        s->id = cmd.node;
        cmd.planes = s->samples.planes;
        cmd.channels = s->samples.channels;
        cmd.length = s->samples.length;
        cmd.rate = s->samples.rate;
    } else if (!JS_IsNull(argv[8])) {
        size_t offset, bytes, total;
        JSValue backing = JS_GetTypedArrayBuffer(ctx, argv[8], &offset, &bytes, NULL);
        if (JS_IsException(backing)) return JS_EXCEPTION;
        uint8_t *base = JS_GetArrayBuffer(ctx, &total, backing);
        JS_FreeValue(ctx, backing);
        if (!base || offset > total || bytes > total - offset || offset % sizeof(float) ||
            bytes % sizeof(float) || bytes / sizeof(float) > UINT32_MAX)
            return JS_ThrowTypeError(ctx, "Invalid graph data");
        cmd.data = (const float *)(base + offset);
        cmd.count = bytes / sizeof(float);
    }
    int result = graph_edit(dom, c, &cmd, &init, record);
    if (s) {
        if (result) {
            d_audio_samples_release(&s->samples);
            if (cmd.op == OS64_GRAPH_START) d_free(dom, s);
        } else if (cmd.op == OS64_GRAPH_START) { s->next = c->sources; c->sources = s; }
    }
    if (result == OS64_GRAPH_MISSING) return d_error(ctx, "InvalidAccessError", "No such connection");
    if (result == OS64_GRAPH_OVERLAP) return d_error(ctx, "NotSupportedError", "Overlapping automation");
    if (result == OS64_GRAPH_NOMEM) return JS_ThrowOutOfMemory(ctx);
    if (result == OS64_GRAPH_FULL) return JS_ThrowRangeError(ctx, "Graph capacity exceeded");
    if (result) return JS_ThrowRangeError(ctx, "Invalid graph change");
    return JS_NewFloat64(ctx, cmd.result);
}


static JSValue command(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int op, JSValue *data)
{
    (void)self;
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (!dom) return JS_EXCEPTION;
    const os64_dom_audio_live_t *live = dom->audio_live;
    const os64_dom_audio_graph_t *graph = dom->audio_graph;
    if (op == GRAPH) return JS_NewBool(ctx, graph != NULL);
    if (op == SLOTS) return JS_NewInt32(ctx, OS64_GRAPH_NODES);
    if (op == TOKEN) return token(ctx);
    if (op == OPEN) {
        double rate;
        uint32_t channels, length;
        if (argc != 4 || !JS_IsNumber(argv[0]) || !JS_IsNumber(argv[1]) || !JS_IsNumber(argv[2]) ||
            JS_ToFloat64(ctx, &rate, argv[0]) || JS_ToUint32(ctx, &channels, argv[1]) ||
            JS_ToUint32(ctx, &length, argv[2]) || !(rate >= 8000 && rate <= 96000) ||
            !channels || channels > D_AUDIO_CHANNELS || (!graph && (length || !live)))
            return d_error(ctx, "NotSupportedError", "Unsupported audio context");
        Lifetime *owner = JS_GetOpaque2(ctx, argv[3], os64_js_class_id(&lifetime_class));
        if (!owner) return JS_EXCEPTION;
        if (owner->id || dom->audio_handle_id == UINT32_MAX)
            return d_error(ctx, "NotSupportedError", "AudioContext limit reached");
        DAudioContext *c = d_alloc(dom, sizeof(*c));
        if (!c) return JS_ThrowOutOfMemory(ctx);
        c->channels = channels;
        c->length = length;
        c->rate = rate;
        c->complete = c->output = c->delivery = JS_UNDEFINED;
        bool collected = false;
        for (;;) {
            unsigned count = 0;
            for (DAudioContext *it = dom->audio_contexts; it; it = it->next) ++count;
            if (count < 8) c->handle = graph ? graph->open(rate, channels, length) : live->open();
            if (c->handle) break;
            if (sweep_windows(dom, false)) continue;
            if (!collected && d_host_now_ms(dom) >= dom->audio_collect_after) {
                JS_RunGC(dom->engine);
                collected = true;
                if (sweep_windows(dom, false)) continue;
                dom->audio_collect_after = d_host_now_ms(dom) + 1000;
            }
            d_free(dom, c);
            return d_error(ctx, "NotSupportedError", count >= 8 ?
                           "AudioContext limit reached" : "Audio renderer unavailable");
        }
        c->owner = owner;
        ++owner->refs;
        c->id = ++dom->audio_handle_id;
        owner->id = c->id;
        c->next = dom->audio_contexts;
        dom->audio_contexts = c;
        return JS_NewUint32(ctx, c->id);
    }
    uint32_t id;
    if (!argc || !JS_IsNumber(argv[0]) || JS_ToUint32(ctx, &id, argv[0]) < 0)
        return JS_ThrowTypeError(ctx, "Invalid audio context");
    DAudioContext **link = &dom->audio_contexts;
    while (*link && (*link)->id != id) link = &(*link)->next;
    DAudioContext *c = *link;
    if (!c) return d_error(ctx, "InvalidStateError", "AudioContext closed");
    if (op == PIN) {
        if (argc != 2) return JS_ThrowTypeError(ctx, "Missing audio delivery state");
        JSValue old = c->delivery;
        c->delivery = JS_DupValue(ctx, argv[1]);
        JS_FreeValue(ctx, old);
        return JS_UNDEFINED;
    }
    if (op == DRAINING) {
        os64_media_graph_change_t cmd = {.op=OS64_GRAPH_DRAINING};
        if (graph) graph->edit(c->handle, &cmd);
        if (c->draining && !cmd.result) c->dirty = true;
        c->draining = cmd.result != 0;
        return JS_NewBool(ctx, c->draining);
    }
    if (op >= EDIT) return graph_command(dom, ctx, c, argc, argv, op);
    if (op == CLOCK) return JS_NewFloat64(ctx, graph ? graph->time(c->handle) : live->time(c->handle));
    if (op == CLOSE) { close_context(dom, link); return JS_UNDEFINED; }
    if (op == RUN) {
        bool run = argc > 1 && JS_ToBool(ctx, argv[1]);
        if (!c->length && run && !(dom->media_provider.activated && dom->media_provider.activated(dom->media_provider.opaque)))
            return JS_FALSE;
        if (graph) graph->run(c->handle, run);
        else live->run(c->handle, run);
        return JS_TRUE;
    }
    if (graph && op != FINISHED) return JS_ThrowTypeError(ctx, "Expected a graph command");
    if (op == START) {
        double when, offset, rate;
        if (argc != 7 || !JS_IsNumber(argv[2]) || !JS_IsNumber(argv[3]) || !JS_IsNumber(argv[4]) ||
            JS_ToFloat64(ctx, &when, argv[2]) || JS_ToFloat64(ctx, &offset, argv[3]) || JS_ToFloat64(ctx, &rate, argv[4]) ||
            !isfinite(when) || when < 0 || !isfinite(offset) || offset < 0 || !isfinite((float)rate))
            return JS_ThrowTypeError(ctx, "Invalid source schedule");
        double duration = 0;
        bool bounded = !JS_IsUndefined(argv[6]);
        if (bounded) {
            if (!JS_IsNumber(argv[6]) || JS_ToFloat64(ctx, &duration, argv[6]) || !isfinite(duration) || duration < 0)
                return JS_ThrowTypeError(ctx, "Invalid source duration");
            if (!dom->audio_source_duration) return d_error(ctx, "NotSupportedError", "Source duration unavailable");
        }
        if (dom->audio_handle_id == UINT32_MAX) return JS_ThrowRangeError(ctx, "Audio source limit reached");
        DAudioSource *s = d_alloc(dom, sizeof(*s));
        if (!s) return JS_ThrowOutOfMemory(ctx);
        s->handle = live->reserve(c->handle);
        if (!s->handle) { d_free(dom, s); return JS_ThrowOutOfMemory(ctx); }
        if (!JS_IsNull(argv[1]) && d_audio_buffer_acquire(ctx, argv[1], &s->samples) < 0) {
            live->release(c->handle, s->handle);
            d_free(dom, s);
            return JS_EXCEPTION;
        }
        s->id = ++dom->audio_handle_id;
        s->next = c->sources;
        c->sources = s;
        if (bounded) dom->audio_source_duration(s->handle, duration * s->samples.rate);
        live->start(c->handle, s->handle, s->samples.planes, s->samples.channels, s->samples.length,
                    s->samples.rate, when, offset, rate, JS_ToBool(ctx, argv[5]));
        return JS_NewUint32(ctx, s->id);
    }
    if (argc < 2 || !JS_IsNumber(argv[1]) || JS_ToUint32(ctx, &id, argv[1])) return JS_ThrowTypeError(ctx, "Invalid source");
    DAudioSource **source = &c->sources;
    while (*source && (*source)->id != id) source = &(*source)->next;
    if (!*source) return JS_TRUE;
    if (op == FINISHED) {
        if (!ended(dom, c, *source)) return JS_FALSE;
        if (!graph) release_source(dom, c, source);
        return JS_TRUE;
    }
    double rate, stop;
    if (argc != 5 || !JS_IsNumber(argv[2]) || !JS_IsNumber(argv[4]) ||
        JS_ToFloat64(ctx, &rate, argv[2]) || JS_ToFloat64(ctx, &stop, argv[4]) ||
        !isfinite((float)rate) || !isfinite(stop)) return JS_ThrowTypeError(ctx, "Invalid source update");
    live->update(c->handle, (*source)->handle, rate, JS_ToBool(ctx, argv[3]), stop);
    return JS_UNDEFINED;
}

int d_audio_context_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    JSClassID id = os64_js_class_id(&lifetime_class);
    const JSClassDef def = {.class_name="AudioLifetime", .finalizer=finalize};
    if (!JS_IsRegisteredClass(dom->engine, id) && JS_NewClass(dom->engine, id, &def) < 0) return -1;
    JSValue helpers = JS_NewObjectProto(ctx, JS_NULL);
    if (JS_IsException(helpers)) return -1;
    const char *names[] = {"open", "run", "time", "close", "start", "update", "finished", "graph", "slots", "token", "pin", "draining", "edit", "render", "pause"};
    int rc = -1;
    for (int op = OPEN; op <= PAUSE; ++op)
        if (d_method(dom, ctx, helpers, names[op], command, 0, op) < 0) goto done;
    if (d_method(dom, ctx, helpers, "decode", decode, 4, 0) < 0) goto done;
    /* Compiled without its source, as streams.c compiles its own: each
     * function and class the page is given prints as a native one, as
     * another browser's Web Audio does, under whichever toString. */
    JSRuntime *rt = JS_GetRuntime(ctx);
    int strip = JS_GetStripInfo(rt);
    JS_SetStripInfo(rt, strip | JS_STRIP_SOURCE);
    JSValue install = JS_Eval(ctx, d_audio_js, d_audio_js_end - d_audio_js, "[Web Audio]", JS_EVAL_TYPE_GLOBAL);
    JS_SetStripInfo(rt, strip);
    if (!JS_IsException(install)) {
        JSValueConst args[] = {global, helpers};
        JSValue result = JS_Call(ctx, install, JS_UNDEFINED, 2, args);
        rc = JS_IsException(result) ? -1 : 0;
        JS_FreeValue(ctx, result);
    }
    JS_FreeValue(ctx, install);
done:
    JS_FreeValue(ctx, helpers);
    return rc;
}
