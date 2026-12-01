#include "internal.h"
#include <math.h>

#define AUDIO_MAX_CHANNELS 32u
#define AUDIO_REALM_BYTES ((size_t)128 << 20)

typedef struct {
    os64_dom_t *owner;
    size_t bytes;
    float samples[];
} AudioPlane;

typedef struct {
    uint32_t length, channels;
    float rate;
    JSValue views[];
} AudioBuffer;

static JSClassID buffer_class;
enum { LENGTH, DURATION, RATE, CHANNELS, GET_CHANNEL, COPY_FROM, COPY_TO };

/* A page can retain or transfer the ArrayBuffer independently of the Web
 * Audio wrapper. Its finalizer follows the backing store through a transfer.
 * QuickJS also invokes it with a null pointer on a detached buffer. */
static void release_plane(JSRuntime *rt, void *opaque, void *data)
{
    (void)rt;
    if (!data) return;
    AudioPlane *plane = opaque;
    os64_dom_t *dom = plane->owner;
    dom->audio_sample_bytes -= plane->bytes;
    const os64_dom_web_audio_provider_t *provider = &dom->web_audio;
    provider->release_samples(provider->opaque, plane->bytes);
    d_free(dom, plane);
}

static JSValue new_view(os64_dom_t *dom, JSContext *ctx, uint32_t length)
{
    size_t bytes = (size_t)length * sizeof(float);
    const os64_dom_web_audio_provider_t *provider = &dom->web_audio;
    if (!provider->reserve_samples(provider->opaque, bytes))
        return JS_ThrowRangeError(ctx, "AudioBuffer sample budget exceeded");
    AudioPlane *plane = d_alloc_kind(dom, sizeof(*plane) + bytes, OS64_DOM_MEM_AUDIO_SAMPLES);
    if (!plane) {
        provider->release_samples(provider->opaque, bytes);
        return JS_ThrowRangeError(ctx, "AudioBuffer sample storage unavailable");
    }
    plane->owner = dom;
    plane->bytes = bytes;
    dom->audio_sample_bytes += bytes;
    JSValue backing = JS_NewArrayBuffer(ctx, (uint8_t *)plane->samples, bytes, release_plane, plane, false);
    if (JS_IsException(backing)) {
        release_plane(NULL, plane, plane->samples);
        return JS_EXCEPTION;
    }
    JSValueConst args[] = {backing, JS_NewInt32(ctx, 0), JS_NewUint32(ctx, length)};
    JSValue view = JS_NewTypedArray(ctx, 3, args, JS_TYPED_ARRAY_FLOAT32);
    JS_FreeValue(ctx, backing);
    return view;
}

static void finalize(JSRuntime *rt, JSValue value)
{
    AudioBuffer *buffer = JS_GetOpaque(value, os64_js_class_id(&buffer_class));
    if (!buffer) return;
    for (uint32_t i = 0; i < buffer->channels; i++)
        JS_FreeValueRT(rt, buffer->views[i]);
    js_free_rt(rt, buffer);
}

static void mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *visit)
{
    AudioBuffer *buffer = JS_GetOpaque(value, os64_js_class_id(&buffer_class));
    if (buffer)
        for (uint32_t i = 0; i < buffer->channels; i++)
            JS_MarkValue(rt, buffer->views[i], visit);
}

static int uint_option(JSContext *ctx, JSValueConst options, const char *name, bool required, uint32_t *out)
{
    JSValue value = JS_GetPropertyStr(ctx, options, name);
    if (JS_IsException(value)) return -1;
    if (required && JS_IsUndefined(value)) {
        JS_ThrowTypeError(ctx, "Missing AudioBuffer option %s", name);
        return -1;
    }
    int rc = JS_IsUndefined(value) ? 0 : JS_ToUint32(ctx, out, value);
    JS_FreeValue(ctx, value);
    return rc;
}

static JSValue construct(JSContext *ctx, JSValueConst target, int argc, JSValueConst *argv)
{
    os64_dom_t *dom = d_binding(ctx);
    if (!dom) return JS_EXCEPTION;
    if (!argc || !JS_IsObject(argv[0])) return JS_ThrowTypeError(ctx, "Expected AudioBuffer options");
    uint32_t length = 0, channels = 1;
    if (uint_option(ctx, argv[0], "length", true, &length) < 0 ||
        uint_option(ctx, argv[0], "numberOfChannels", false, &channels) < 0)
        return JS_EXCEPTION;
    JSValue value = JS_GetPropertyStr(ctx, argv[0], "sampleRate");
    if (JS_IsException(value)) return JS_EXCEPTION;
    double number;
    int rc = JS_ToFloat64(ctx, &number, value);
    JS_FreeValue(ctx, value);
    if (rc < 0) return JS_EXCEPTION;
    float rate = (float)number;
    if (!isfinite(rate)) return JS_ThrowTypeError(ctx, "AudioBuffer needs a finite sampleRate");
    if (!length || !channels || channels > AUDIO_MAX_CHANNELS || rate < 8000 || rate > 96000)
        return d_error(ctx, "NotSupportedError", "Unsupported AudioBuffer dimensions or rate");
    JSValue prototype = JS_GetPropertyStr(ctx, target, "prototype");
    if (JS_IsException(prototype)) return JS_EXCEPTION;
    JSClassID id = os64_js_class_id(&buffer_class);
    JSValue object = JS_IsObject(prototype) ? JS_NewObjectProtoClass(ctx, prototype, id) : JS_NewObjectClass(ctx, id);
    JS_FreeValue(ctx, prototype);
    if (JS_IsException(object)) return object;
    if ((uint64_t)channels * length * sizeof(float) > AUDIO_REALM_BYTES - dom->audio_sample_bytes) {
        JS_FreeValue(ctx, object);
        return JS_ThrowRangeError(ctx, "AudioBuffer realm sample budget exceeded");
    }
    AudioBuffer *buffer = js_mallocz(ctx, sizeof(*buffer) + channels * sizeof(JSValue));
    if (!buffer) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    buffer->length = length;
    buffer->rate = rate;
    JS_SetOpaque(object, buffer);
    for (uint32_t i = 0; i < channels; i++) {
        JSValue view = new_view(dom, ctx, length);
        if (JS_IsException(view)) {
            JS_FreeValue(ctx, object);
            return JS_EXCEPTION;
        }
        buffer->views[buffer->channels++] = view;
    }
    return object;
}

/* Read both views after coercing the channel and offset: either conversion
 * can run script and transfer a buffer. Look through engine slots so an own
 * buffer or byteOffset property cannot redirect the copy. */
static int span(JSContext *ctx, JSValueConst view, uint8_t **out, size_t *bytes)
{
    size_t at, total;
    JSValue backing = JS_GetTypedArrayBuffer(ctx, view, &at, bytes, NULL);
    if (JS_IsException(backing)) return -1;
    uint8_t *base = JS_GetArrayBuffer(ctx, &total, backing);
    JS_FreeValue(ctx, backing);
    if (!base && JS_HasException(ctx)) return -1;
    if (at > total || *bytes > total - at) {
        JS_ThrowTypeError(ctx, "Invalid channel view");
        return -1;
    }
    *out = base ? base + at : NULL;
    return 0;
}

static JSValue member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic, JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (!dom) return JS_EXCEPTION;
    AudioBuffer *buffer = JS_GetOpaque2(ctx, self, os64_js_class_id(&buffer_class));
    if (!buffer) return JS_EXCEPTION;
    switch (magic) {
    case LENGTH: return JS_NewUint32(ctx, buffer->length);
    case DURATION: return JS_NewFloat64(ctx, buffer->length / (double)buffer->rate);
    case RATE: return JS_NewFloat64(ctx, buffer->rate);
    case CHANNELS: return JS_NewUint32(ctx, buffer->channels);
    }
    bool copy = magic != GET_CHANNEL;
    if (argc < (copy ? 2 : 1)) return JS_ThrowTypeError(ctx, "Missing AudioBuffer channel argument");
    if (copy) {
        int kind = d_view_kind(dom, ctx, argv[0]);
        if (kind == -2) return JS_EXCEPTION;
        if (kind != JS_TYPED_ARRAY_FLOAT32) return JS_ThrowTypeError(ctx, "Expected Float32Array");
        int growable = d_resizable_buffer_source(dom, ctx, argv[0]);
        if (growable < 0) return JS_EXCEPTION;
        if (growable) return JS_ThrowTypeError(ctx, "Expected a fixed Float32Array");
    }
    uint32_t channel, offset = 0;
    if (JS_ToUint32(ctx, &channel, argv[copy ? 1 : 0]) < 0 ||
        (copy && argc > 2 && JS_ToUint32(ctx, &offset, argv[2]) < 0)) return JS_EXCEPTION;
    if (channel >= buffer->channels) return d_error(ctx, "IndexSizeError", "AudioBuffer channel out of range");
    JSValueConst view = buffer->views[channel];
    if (!copy) return JS_DupValue(ctx, view);
    uint8_t *external, *samples;
    size_t external_bytes, sample_bytes;
    if (span(ctx, argv[0], &external, &external_bytes) < 0 ||
        span(ctx, view, &samples, &sample_bytes) < 0) return JS_EXCEPTION;
    size_t start = (size_t)offset * sizeof(float);
    if (start < sample_bytes && external_bytes) {
        size_t count = sample_bytes - start;
        if (count > external_bytes) count = external_bytes;
        if (magic == COPY_FROM) os64_memmove(external, samples + start, count);
        else os64_memmove(samples + start, external, count);
    }
    return JS_UNDEFINED;
}

int d_audio_buffer_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    JSClassID id = os64_js_class_id(&buffer_class);
    const JSClassDef def = {.class_name = "AudioBuffer", .finalizer = finalize, .gc_mark = mark};
    if (!JS_IsRegisteredClass(dom->engine, id) && JS_NewClass(dom->engine, id, &def) < 0) return -1;
    JSValue prototype = JS_NewObject(ctx);
    if (JS_IsException(prototype) || !d_retain(dom, ctx, prototype)) return -1;
    JS_SetClassProto(ctx, id, JS_DupValue(ctx, prototype));
    JSValue ctor = d_interface_new(ctx, "AudioBuffer", 1, construct, prototype, JS_UNDEFINED);
    if (JS_IsException(ctor) || JS_DefinePropertyValueStr(ctx, global, "AudioBuffer", ctor,
        JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE) < 0) return -1;
    const char *names[] = {"length", "duration", "sampleRate", "numberOfChannels"};
    for (int i = LENGTH; i <= CHANNELS; i++)
        if (d_accessor(dom, ctx, prototype, names[i], member, i, false) < 0) return -1;
    if (d_method(dom, ctx, prototype, "getChannelData", member, 1, GET_CHANNEL) < 0 ||
        d_method(dom, ctx, prototype, "copyFromChannel", member, 2, COPY_FROM) < 0 ||
        d_method(dom, ctx, prototype, "copyToChannel", member, 2, COPY_TO) < 0) return -1;
    return 0;
}
