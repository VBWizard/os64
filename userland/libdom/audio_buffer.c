#include "internal.h"
#include "audio_buffer.h"
#include <math.h>

#define AUDIO_REALM_BYTES ((size_t)128 << 20)

typedef struct {
    os64_dom_t *owner;
    size_t bytes, refs;
    float samples[];
} AudioPlane;

/* A channel holds either a native plane or a JS view whose backing store
 * owns the plane. Script can independently transfer the latter. */
typedef struct {
    AudioPlane *plane;
    JSValue view;
} AudioChannel;

typedef struct {
    uint32_t length, channels;
    float rate;
    AudioChannel data[];
} AudioBuffer;

static JSClassID buffer_class;
enum { LENGTH, DURATION, RATE, CHANNELS, GET_CHANNEL, COPY_FROM, COPY_TO };

static void drop_plane(AudioPlane *plane)
{
    if (!plane || --plane->refs) return;
    os64_dom_t *dom = plane->owner;
    dom->audio_sample_bytes -= plane->bytes;
    const os64_dom_web_audio_provider_t *provider = &dom->web_audio;
    provider->release_samples(provider->opaque, plane->bytes);
    d_free(dom, plane);
}

// QuickJS carries this hook through a transfer and can call it again with
// null data when finalizing the detached buffer.
static void release_backing(JSRuntime *rt, void *opaque, void *data)
{
    (void)rt;
    if (data) drop_plane(opaque);
}

static AudioPlane *new_plane(os64_dom_t *dom, size_t bytes)
{
    const os64_dom_web_audio_provider_t *provider = &dom->web_audio;
    if (bytes > AUDIO_REALM_BYTES - dom->audio_sample_bytes ||
        !provider->reserve_samples(provider->opaque, bytes)) return NULL;
    AudioPlane *plane = d_alloc_kind(dom, sizeof(*plane) + bytes, OS64_DOM_MEM_AUDIO_SAMPLES);
    if (!plane) {
        provider->release_samples(provider->opaque, bytes);
        return NULL;
    }
    plane->owner = dom;
    plane->bytes = bytes;
    plane->refs = 1;
    dom->audio_sample_bytes += bytes;
    return plane;
}

// Return an owned writable reference. The caller commits the replacement
// after its remaining fallible work succeeds.
static AudioPlane *writable_plane(JSContext *ctx, AudioPlane *plane)
{
    if (plane->refs == 1) {
        ++plane->refs;
        return plane;
    }
    AudioPlane *copy = new_plane(plane->owner, plane->bytes);
    if (!copy) {
        d_error(ctx, "UnknownError", "AudioBuffer channel copy unavailable");
        return NULL;
    }
    os64_memcpy(copy->samples, plane->samples, plane->bytes);
    return copy;
}

static JSValue channel_view(JSContext *ctx, AudioChannel *channel)
{
    if (!channel->plane) return JS_DupValue(ctx, channel->view);
    AudioPlane *plane = writable_plane(ctx, channel->plane);
    if (!plane) return JS_EXCEPTION;
    JSValue backing = JS_NewArrayBuffer(ctx, (uint8_t *)plane->samples, plane->bytes, release_backing, plane, false);
    if (JS_IsException(backing)) {
        drop_plane(plane);
        return JS_EXCEPTION;
    }
    JSValueConst args[] = {backing, JS_NewInt32(ctx, 0), JS_NewUint32(ctx, plane->bytes / sizeof(float))};
    JSValue view = JS_NewTypedArray(ctx, 3, args, JS_TYPED_ARRAY_FLOAT32);
    JS_FreeValue(ctx, backing);
    if (JS_IsException(view)) return JS_EXCEPTION;
    channel->view = view;
    drop_plane(channel->plane);
    channel->plane = NULL;
    return JS_DupValue(ctx, view);
}

static AudioPlane *plane_from_samples(const float *data)
{
    return (AudioPlane *)((const uint8_t *)data - offsetof(AudioPlane, samples));
}

void d_audio_samples_release(DAudioSamples *samples)
{
    for (uint32_t i = 0; i < samples->channels; ++i)
        drop_plane(plane_from_samples(samples->planes[i]));
    *samples = (DAudioSamples){0};
}

int d_audio_buffer_acquire(JSContext *ctx, JSValueConst value, DAudioSamples *out)
{
    AudioBuffer *buffer = JS_GetOpaque2(ctx, value, os64_js_class_id(&buffer_class));
    if (!buffer) return -1;

    // Validate the entire buffer before detaching any view. The view is a
    // fixed native Float32Array; its engine slot lookup fails if detached.
    JSValue backing[D_AUDIO_CHANNELS];
    AudioPlane *planes[D_AUDIO_CHANNELS];
    uint32_t i = 0;
    for (; i < buffer->channels; ++i) {
        AudioChannel *ch = &buffer->data[i];
        backing[i] = JS_UNDEFINED;
        planes[i] = ch->plane;
        if (ch->plane) continue;
        backing[i] = JS_GetTypedArrayBuffer(ctx, ch->view, NULL, NULL, NULL);
        if (JS_IsException(backing[i])) {
            JS_FreeValue(ctx, JS_GetException(ctx));
            break;
        }
        size_t bytes;
        uint8_t *data = JS_GetArrayBuffer(ctx, &bytes, backing[i]);
        if (!data) {
            for (uint32_t j = 0; j <= i; ++j) JS_FreeValue(ctx, backing[j]);
            if (!JS_HasException(ctx)) JS_ThrowInternalError(ctx, "Missing AudioBuffer channel samples");
            return -1;
        }
        planes[i] = plane_from_samples((const float *)data);
    }
    if (i < buffer->channels) {
        while (i) JS_FreeValue(ctx, backing[--i]);
        return 0;
    }
    for (i = 0; i < buffer->channels; ++i) {
        AudioChannel *ch = &buffer->data[i];
        AudioPlane *plane = planes[i];
        if (!ch->plane) {
            ++plane->refs;
            ch->plane = plane;
            JS_DetachArrayBuffer(ctx, backing[i]);
            JS_FreeValue(ctx, backing[i]);
            JS_FreeValue(ctx, ch->view);
            ch->view = JS_UNDEFINED;
        }
        ++plane->refs;
        out->planes[i] = plane->samples;
    }
    out->length = buffer->length;
    out->rate = buffer->rate;
    out->channels = buffer->channels;
    return 0;
}

static void finalize(JSRuntime *rt, JSValue value)
{
    AudioBuffer *buffer = JS_GetOpaque(value, os64_js_class_id(&buffer_class));
    if (!buffer) return;
    for (uint32_t i = 0; i < buffer->channels; i++) {
        drop_plane(buffer->data[i].plane);
        JS_FreeValueRT(rt, buffer->data[i].view);
    }
    js_free_rt(rt, buffer);
}

static void mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *visit)
{
    AudioBuffer *buffer = JS_GetOpaque(value, os64_js_class_id(&buffer_class));
    if (buffer)
        for (uint32_t i = 0; i < buffer->channels; i++)
            JS_MarkValue(rt, buffer->data[i].view, visit);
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

static JSValue allocate_channels(os64_dom_t *dom, JSContext *ctx, JSValue object,
                                 uint32_t channels, uint32_t length, float rate)
{
    if (JS_IsException(object)) return object;
    if ((uint64_t)channels * length * sizeof(float) > AUDIO_REALM_BYTES - dom->audio_sample_bytes) {
        JS_FreeValue(ctx, object);
        return JS_ThrowRangeError(ctx, "AudioBuffer realm sample budget exceeded");
    }
    AudioBuffer *buffer = js_mallocz(ctx, sizeof(*buffer) + channels * sizeof(AudioChannel));
    if (!buffer) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    buffer->length = length;
    buffer->rate = rate;
    JS_SetOpaque(object, buffer);
    for (uint32_t i = 0; i < channels; i++) {
        AudioPlane *plane = new_plane(dom, (size_t)length * sizeof(float));
        if (!plane) {
            JS_FreeValue(ctx, object);
            return JS_ThrowRangeError(ctx, "AudioBuffer sample storage unavailable");
        }
        buffer->data[buffer->channels++] = (AudioChannel){plane, JS_UNDEFINED};
    }
    return object;
}

JSValue d_audio_render_buffer(os64_dom_t *dom, JSContext *ctx, uint32_t channels, uint32_t length, float rate,
                              float **planes)
{
    if (!channels || channels > D_AUDIO_CHANNELS || !length)
        return d_error(ctx, "EncodingError", "Invalid audio dimensions");
    JSClassID id = os64_js_class_id(&buffer_class);
    JSValue value = allocate_channels(dom, ctx, JS_NewObjectClass(ctx, id), channels, length, rate);
    if (!JS_IsException(value)) {
        AudioBuffer *buffer = JS_GetOpaque(value, id);
        for (uint32_t i = 0; i < channels; ++i) planes[i] = buffer->data[i].plane->samples;

    }
    return value;
}

JSValue d_audio_decoded_buffer(os64_dom_t *dom, JSContext *ctx, uint32_t channels, uint32_t length, float rate,
                               void *job)
{
    float *planes[D_AUDIO_CHANNELS];
    JSValue buffer = d_audio_render_buffer(dom, ctx, channels, length, rate, planes);
    if (!JS_IsException(buffer)) dom->audio_decode->copy(job, planes);
    return buffer;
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
    if (!length || !channels || channels > D_AUDIO_CHANNELS || rate < 8000 || rate > 96000)
        return d_error(ctx, "NotSupportedError", "Unsupported AudioBuffer dimensions or rate");
    JSValue prototype = JS_GetPropertyStr(ctx, target, "prototype");
    if (JS_IsException(prototype)) return JS_EXCEPTION;
    JSClassID id = os64_js_class_id(&buffer_class);
    JSValue object = JS_IsObject(prototype) ? JS_NewObjectProtoClass(ctx, prototype, id) : JS_NewObjectClass(ctx, id);
    JS_FreeValue(ctx, prototype);
    return allocate_channels(dom, ctx, object, channels, length, rate);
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
    AudioChannel *ch = &buffer->data[channel];
    if (!copy) return channel_view(ctx, ch);
    uint8_t *external, *samples;
    size_t external_bytes, sample_bytes;
    if (span(ctx, argv[0], &external, &external_bytes) < 0) return JS_EXCEPTION;
    size_t start = (size_t)offset * sizeof(float);
    if (ch->plane) {
        sample_bytes = ch->plane->bytes;
        if (start >= sample_bytes || !external_bytes) return JS_UNDEFINED;
        if (magic == COPY_TO && ch->plane->refs > 1) {
            AudioPlane *copy = writable_plane(ctx, ch->plane);
            if (!copy) return JS_EXCEPTION;
            drop_plane(ch->plane);
            ch->plane = copy;
        }
        samples = (uint8_t *)ch->plane->samples;
    } else if (span(ctx, ch->view, &samples, &sample_bytes) < 0) return JS_EXCEPTION;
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
    if (d_method(dom, ctx, prototype, "copyFromChannel", member, 2, COPY_FROM) < 0 ||
        d_method(dom, ctx, prototype, "copyToChannel", member, 2, COPY_TO) < 0 ||
        d_method(dom, ctx, prototype, "getChannelData", member, 1, GET_CHANNEL) < 0) return -1;
    return 0;
}
