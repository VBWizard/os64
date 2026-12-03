// A worker owns the encoded copy and planar blocks until the window reaps
// its result. Cancellation hands their disposal to the pool; the worker
// never enters a realm or dereferences a Window-owned ticket.
#include "media.h"
#include <os64/lock.h>
#include <os64/os64.h>
#include <os64/work.h>

enum { INPUT_CAP = 128u << 20, STAGING_CAP = 128u << 20, MAX_JOBS = 32 };

typedef struct Block {
    struct Block *next;
    uint32_t frames;
    float samples[];
} Block;

typedef struct Decode Decode;
typedef struct {
    os64_work_id_t id;
    Decode *result;
    bool ok;
} Ticket;

struct Decode {
    Ticket *ticket;
    Decode *next;
    uint64_t owner;
    uint8_t *input;
    size_t length, at, staged;
    uint32_t rate, channels, frames;
    bool (*cancelled)(void *);
    void *cancel_ctx;
    Block *first, *last;
};

static struct {
    os64_work_pool_t *pool;
    int64_t window;
    uint32_t bit;
    os64_lock_t lock;
    Decode *active;
    uint64_t last_owner;
    unsigned jobs;
    size_t inputs, staged;
} decoder;

static int64_t read_input(void *opaque, uint8_t *out, size_t cap)
{
    Decode *d = opaque;
    if (d->cancelled(d->cancel_ctx)) return -1;
    size_t n = d->length - d->at;
    if (n > cap) n = cap;
    os64_memcpy(out, d->input + d->at, n);
    d->at += n;
    return n;
}

static int64_t seek_input(void *opaque, uint64_t offset)
{
    Decode *d = opaque;
    if (offset > d->length || d->cancelled(d->cancel_ctx)) return -1;
    d->at = offset;
    return offset;
}

static bool append(void *opaque, const float *const *planes, uint32_t channels, uint32_t frames)
{
    Decode *d = opaque;
    if (d->cancelled(d->cancel_ctx) || !channels || channels > 32 ||
        (d->channels && channels != d->channels) || frames > UINT32_MAX - d->frames) return false;
    size_t bytes = sizeof(Block) + (size_t)channels * frames * sizeof(float);
    os64_lock_acquire(&decoder.lock);
    bool fits = bytes <= STAGING_CAP - decoder.staged;
    if (fits) decoder.staged += bytes;
    os64_lock_release(&decoder.lock);
    if (!fits) return false;
    d->staged += bytes;
    Block *block = os64_malloc(bytes);
    if (!block) return false;
    block->next = NULL;
    block->frames = frames;
    for (uint32_t i = 0; i < channels; ++i)
        os64_memcpy(block->samples + (size_t)i * frames, planes[i], frames * sizeof(float));
    if (d->last) d->last->next = block;
    else d->first = block;
    d->last = block;
    d->channels = channels;
    d->frames += frames;
    return true;
}

static int64_t run(void *opaque, bool (*cancelled)(void *), void *ctx, void **out)
{
    (void)out;
    Decode *d = opaque;
    d->cancelled = cancelled;
    d->cancel_ctx = ctx;
    os64_media_source_t source = {.ctx=d, .read=read_input, .seek=seek_input, .size=d->length};
    return os64_media_decode_buffer(&source, d->rate, STAGING_CAP, append, d);
}

static void discard(void *opaque, void *product)
{
    (void)product;
    Decode *d = opaque;
    while (d->first) {
        Block *next = d->first->next;
        os64_free(d->first);
        d->first = next;
    }
    os64_free(d->input);
    os64_lock_acquire(&decoder.lock);
    Decode **link = &decoder.active;
    while (*link != d) link = &(*link)->next;
    *link = d->next;
    decoder.inputs -= d->length;
    decoder.staged -= d->staged;
    --decoder.jobs;
    os64_lock_release(&decoder.lock);
    os64_free(d);
}

static void *submit(uint64_t *owner, const uint8_t *input, size_t length, uint32_t rate)
{
    if (!length || length > INPUT_CAP) return NULL;
    if (!decoder.pool)
        decoder.pool = os64_work_pool_create_named(2, 2u * STAGING_CAP, decoder.window, decoder.bit, "audio-decode");
    if (!decoder.pool || os64_work_pool_error(decoder.pool)) return NULL;
    if (!*owner) {
        if (decoder.last_owner == UINT64_MAX) return NULL;
        *owner = ++decoder.last_owner;
    }
    Decode *d = os64_calloc(1, sizeof(*d));
    Ticket *ticket = os64_calloc(1, sizeof(*ticket));
    if (!d || !ticket) goto refuse;
    os64_lock_acquire(&decoder.lock);
    unsigned owned = 0;
    size_t bytes = 0;
    for (Decode *p = decoder.active; p; p = p->next) {
        if (p->owner == *owner) { ++owned; bytes += p->length; }
    }
    bool fits = decoder.jobs < MAX_JOBS && length <= INPUT_CAP - decoder.inputs &&
        owned < 8 && length <= ((size_t)64 << 20) - bytes;
    if (fits) {
        d->owner = *owner;
        d->length = length;
        d->next = decoder.active;
        decoder.active = d;
        ++decoder.jobs;
        decoder.inputs += length;
    }
    os64_lock_release(&decoder.lock);
    if (!fits) goto refuse;
    d->rate = rate;
    d->ticket = ticket;
    d->input = os64_malloc(length);
    if (d->input) {
        os64_memcpy(d->input, input, length);
        os64_work_t work = {.run=run, .release=discard, .job=d, .reserve=STAGING_CAP};
        ticket->id = os64_work_submit(decoder.pool, &work);
        if (ticket->id) return ticket;
    }
    discard(d, NULL);
    d = NULL;
refuse:
    os64_free(d);
    os64_free(ticket);
    return NULL;
}

static int poll(void *handle, uint32_t *channels, uint32_t *frames)
{
    Ticket *t = handle;
    os64_work_id_t id;
    int64_t verdict;
    void *job, *product;
    while (os64_work_reap(decoder.pool, &id, &verdict, &job, &product)) {
        Decode *d = job;
        d->ticket->result = d;
        d->ticket->ok = verdict == 0 && d->frames;
    }
    if (!t->result) return os64_work_pool_error(decoder.pool) ? -1 : 0;
    if (!t->ok) return -1;
    *channels = t->result->channels;
    *frames = t->result->frames;
    return 1;
}

static void copy(void *handle, float *const *planes)
{
    Decode *d = ((Ticket *)handle)->result;
    size_t start = 0;
    for (Block *b = d->first; b; b = b->next) {
        for (uint32_t i = 0; i < d->channels; ++i)
            os64_memcpy(planes[i] + start, b->samples + (size_t)i * b->frames, b->frames * sizeof(float));
        start += b->frames;
    }
}

static void release(void *handle)
{
    Ticket *t = handle;
    if (t->result) discard(t->result, NULL);
    else os64_work_cancel(decoder.pool, t->id);
    os64_free(t);
}

void yonder_audio_decode_init(int64_t window, uint32_t bit)
{
    decoder.window = window;
    decoder.bit = bit;
}

void yonder_audio_decode_shutdown(void)
{
    os64_work_pool_destroy(decoder.pool);
    decoder.pool = NULL;
}

const os64_dom_audio_decode_t yonder_audio_decode_ops = {submit, poll, copy, release};
