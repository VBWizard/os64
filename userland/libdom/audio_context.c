#include "internal.h"
#include "audio_buffer.h"
#include <math.h>

#ifndef LIBDOM_AUDIO_JS
#define LIBDOM_AUDIO_JS "libdom/audio_context.js"
#endif
__asm__(".section .rodata\n.hidden d_audio_js, d_audio_js_end\n"
        "d_audio_js:\n.incbin \"" LIBDOM_AUDIO_JS "\"\nd_audio_js_end:\n.byte 0\n.previous");
extern const char d_audio_js[], d_audio_js_end[];

typedef struct DLiveSource {
    struct DLiveSource *next;
    DAudioSamples samples;
    void *handle;
    uint32_t id;
} DLiveSource;

typedef struct DLiveContext {
    struct DLiveContext *next;
    DLiveSource *sources;
    void *handle;
    uint32_t id;
} DLiveContext;

typedef struct DAudioDecode {
    struct DAudioDecode *next;
    void *handle;
    JSValue complete;
    size_t bytes;
    uint32_t context, channels, frames;
    int status;
} DAudioDecode;

static void release_source(os64_dom_t *dom, DLiveContext *c, DLiveSource **link)
{
    DLiveSource *s = *link;
    *link = s->next;
    dom->audio_live->release(c->handle, s->handle);
    d_audio_samples_release(&s->samples);
    d_free(dom, s);
}

static void close_context(os64_dom_t *dom, DLiveContext **link)
{
    DLiveContext *c = *link;
    *link = c->next;
    for (DAudioDecode *job = dom->audio_jobs; job; job = job->next) {
        if (job->context == c->id && job->handle) {
            dom->audio_decode->release(job->handle);
            job->handle = NULL;
            job->bytes = 0;
            job->status = -2;
        }
    }
    while (c->sources) release_source(dom, c, &c->sources);
    dom->audio_live->close(c->handle);
    d_free(dom, c);
}
// Sample lifetime follows rendering even if the page cancels a notification
// timer. A later finished query for a reaped source sees its completion.
void d_audio_contexts_reap(os64_dom_t *dom)
{
    for (DLiveContext *c = dom->audio_contexts; c; c = c->next) {
        DLiveSource **link = &c->sources;
        while (*link) {
            if (dom->audio_live->ended(c->handle, (*link)->handle)) release_source(dom, c, link);
            else link = &(*link)->next;
        }
    }
}

void os64_dom_set_audio_decode(os64_dom_t *dom, const os64_dom_audio_decode_t *provider)
{
    if (dom && !dom->audio_jobs) dom->audio_decode = provider;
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
    if (argc != 3 || !d_is_array_buffer(argv[0]) || !JS_IsFunction(ctx, argv[1]) || JS_ToUint32(ctx, &context, argv[2]))
        return JS_ThrowTypeError(ctx, "Expected an ArrayBuffer");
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
        if (job) job->handle = dom->audio_decode->submit(&dom->audio_decode_owner, input, bytes, 48000);
    }
    JS_DetachArrayBuffer(ctx, argv[0]);
    if (!job || !job->handle) {
        if (job) d_free(dom, job);
        return d_error(ctx, "EncodingError", "Audio decode unavailable or over budget");
    }
    job->context = context;
    job->bytes = bytes;
    job->complete = JS_DupValue(ctx, argv[1]);
    *tail = job;
    return JS_UNDEFINED;
}

bool d_audio_decode_poll(os64_dom_t *dom)
{
    bool ready = false;
    for (DAudioDecode *job = dom->audio_jobs; job; job = job->next) {
        if (!job->status) job->status = dom->audio_decode->poll(job->handle, &job->channels, &job->frames);
        if (job->status) ready = true;
    }
    return ready;
}

bool d_audio_decode_due(const os64_dom_t *dom)
{
    for (DAudioDecode *job = dom->audio_jobs; job; job = job->next)
        if (job->status) return true;
    return false;
}

bool d_audio_decode_fire(os64_dom_t *dom, os64_js_outcome_t *outcome)
{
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
        JSValue value = job->status > 0 ? d_audio_decoded_buffer(dom, ctx, job->channels, job->frames, 48000, job->handle)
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

enum { OPEN, RUN, CLOCK, CLOSE, START, UPDATE, FINISHED };
static JSValue command(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int op, JSValue *data)
{
    (void)self;
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (!dom) return JS_EXCEPTION;
    const os64_dom_audio_live_t *live = dom->audio_live;
    if (op == OPEN) {
        unsigned count = 0;
        for (DLiveContext *c = dom->audio_contexts; c; c = c->next) ++count;
        if (count >= 8 || dom->audio_handle_id == UINT32_MAX)
            return d_error(ctx, "NotSupportedError", "AudioContext limit reached");
        DLiveContext *c = d_alloc(dom, sizeof(*c));
        if (!c) return JS_ThrowOutOfMemory(ctx);
        c->handle = live->open();
        if (!c->handle) { d_free(dom, c); return d_error(ctx, "NotSupportedError", "Audio renderer unavailable"); }
        c->id = ++dom->audio_handle_id;
        c->next = dom->audio_contexts;
        dom->audio_contexts = c;
        return JS_NewUint32(ctx, c->id);
    }
    uint32_t id;
    if (!argc || !JS_IsNumber(argv[0]) || JS_ToUint32(ctx, &id, argv[0]) < 0)
        return JS_ThrowTypeError(ctx, "Invalid audio context");
    DLiveContext **link = &dom->audio_contexts;
    while (*link && (*link)->id != id) link = &(*link)->next;
    DLiveContext *c = *link;
    if (!c) return d_error(ctx, "InvalidStateError", "AudioContext closed");
    if (op == CLOCK) return JS_NewFloat64(ctx, live->time(c->handle));
    if (op == CLOSE) { close_context(dom, link); return JS_UNDEFINED; }
    if (op == RUN) {
        bool run = argc > 1 && JS_ToBool(ctx, argv[1]);
        if (run && !(dom->media_provider.activated && dom->media_provider.activated(dom->media_provider.opaque)))
            return JS_FALSE;
        live->run(c->handle, run);
        return JS_TRUE;
    }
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
        DLiveSource *s = d_alloc(dom, sizeof(*s));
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
    DLiveSource **source = &c->sources;
    while (*source && (*source)->id != id) source = &(*source)->next;
    if (!*source) return JS_TRUE;
    if (op == FINISHED) {
        if (!live->ended(c->handle, (*source)->handle)) return JS_FALSE;
        release_source(dom, c, source);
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
    JSValue helpers = JS_NewObjectProto(ctx, JS_NULL);
    if (JS_IsException(helpers)) return -1;
    const char *names[] = {"open", "run", "time", "close", "start", "update", "finished"};
    int rc = -1;
    for (int op = OPEN; op <= FINISHED; ++op)
        if (d_method(dom, ctx, helpers, names[op], command, 0, op) < 0) goto done;
    if (d_method(dom, ctx, helpers, "decode", decode, 3, 0) < 0) goto done;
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
