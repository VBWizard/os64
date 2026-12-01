// libmedia's fed media (os64/media_fed.h): buffers of parsers and track
// buffers under one lock, fed by a page's appends and read by a player's
// decoding thread (media_fed_internal.h). MEDIA_SOURCE.md § 5 is the design.
//
// NOTHING IS FREED UNDER THE LOCK. The parser's slabs and the track
// buffers' blocks come back through `release`, which may be called under
// the lock (a cut, an eviction, a slab's last hold dropped by a decoder);
// it only threads the block onto the FREE QUEUE through the block's own
// header (or keeps a slab as a spare: SLABS ARE RECYCLED), so it allocates
// nothing, and media_fed_unlock frees the queue after letting go. A slab is
// the big free: hundreds of kilobytes, an unmap under the heap's lock.
//
// EVERY BLOCK HAS 64 ZEROED BYTES AFTER IT (MEDIA_FED_PADDING): FFmpeg's
// decoders read up to that far past a packet's data. A frame at the end of
// a slab is followed by those zeros; a frame inside one is followed by the
// next frame's bytes, which is safe for what the parser takes: H.264 in
// avcC is length-prefixed, so its parser stops at the frame's stated end
// and the over-read is only its bitstream reader's look-ahead, and an AAC
// raw data block ends by its own syntax, its reader's look-ahead likewise
// changing no decoded value.
#include "os64/media_fed.h"
#include "media_fed_internal.h"
#include "os64/lock.h"
#include "os64/media.h"
#include "os64/media_fragment.h"
#include "os64/mem.h"
#include "os64/str.h"

#define PIECE (64u * 1024u)     // a parse holds the lock for this much input at a time

// The header before every block the memory functions give: the size asked,
// the capacity it was made with (a recycled slab's may be more), the free
// queue's or the spares' link once it is released, and a spare's passes.
typedef struct block {
    struct block *next;
    uint64_t size, capacity;
    uint64_t passes;            // a spare's: slab asks since it was kept that it could not serve
} block_t;
_Static_assert(sizeof(block_t) % 16 == 0, "a block's payload stays 16-aligned");

// SLABS ARE RECYCLED. A playing stream with its quota met frees a slab at
// every eviction and asks for one at the next mdat, and on os64 a block this
// size is a region of its own: a map and an unmap each. So a released slab
// of at least SPARE_MIN (the heap's region threshold) is kept as a SPARE,
// SPARES of them at most, and an ask takes the smallest spare that holds it
// and is no bigger than the class of half again the ask. An ask no spare
// fits makes its block a quarter octave class big (at most 19% over, and a
// page's multiple), so that the next mdat, a little larger or smaller, fits
// it when it comes back.
// A SPARE NOBODY CAN USE GOES, so a quality drop pins no big slab: an ask of
// that size lets go of every spare bigger than its bound, and a release
// keeps none bigger than the latest such ask's; and since a stream whose
// segments fall under SPARE_MIN makes no such ask at all, every slab ask of
// any size (a smaller segment, the sound's beside it, the parser's own)
// counts a pass against each spare it cannot use, and a spare passed over
// SPARE_PASSES times is let go. (A spare that fits but was not the one
// taken is not passed over.) Spares are kept only while the page holds the
// fed media; its close lets them go.
#ifndef MEDIA_FED_SPARE_MIN             // a host test's, to recycle its small fixture's slabs
#define MEDIA_FED_SPARE_MIN (128u * 1024u)
#endif
#define SPARE_MIN MEDIA_FED_SPARE_MIN
#define SPARES 2
#define SPARE_PASSES 4

typedef struct {
    os64_media_fed_t *fed;
    bool slabs;                 // counted as slab bytes
} memory_t;

struct os64_media_fed_buffer {
    os64_media_fed_t *fed;
    os64_media_fragment_t parser;
    os64_media_buffer_t track;
    uint8_t *input;             // taken, not yet parsed: grown by doubling, kept while open
    size_t input_length, input_capacity;
    uint64_t evictions, evicted_bytes;  // os64_media_fed_buffer_counts_t's
    os64_media_fed_result_t last;
    // What the parse in hand saw, from the parser's sink.
    uint32_t inits;
    bool frames;
    os64_media_track_rule_t refused;    // the first frame or init the track buffer refused
    double init_duration;
    bool have_init, audio, video;
    struct os64_media_fed_buffer *next;
};

struct os64_media_fed {
    os64_lock_t lock;
    memory_t slab_memory, block_memory;
    int holders;                // the creator and the player
    bool closed;                // the creator let go
    os64_media_fed_buffer_t *buffers;
    bool picked;
    os64_media_fed_buffer_t *picked_buffer[3];  // by OS64_MEDIA_FRAGMENT_VIDEO / _AUDIO
    uint64_t changes;           // moves when a buffer goes
    bool ended;
    double duration;
    uint64_t quota_picture, quota_sound;    // os64_media_fed_quota's, for buffers added after it
    block_t *free_queue;
    block_t *spares;            // released slabs kept for the next mdat (SLABS ARE RECYCLED)
    uint32_t spare_count;
    size_t last_slab_ask;       // the latest recyclable ask: a released slab past its bound is not kept
    os64_bell_t *bell;
    os64_media_fed_counts_t counts;
};

// ---------------------------------------------------------------- memory

// A recycled slab's capacity for `bytes`: the next quarter octave class
// (half a power of two times 2^(k/4), in thousandths), a page's multiple.
static size_t slab_capacity(size_t bytes)
{
    static const uint32_t step[4] = {1190, 1415, 1682, 2000};
    if (bytes > SIZE_MAX / 4)
        return bytes;
    size_t half = 1;
    while (half * 2 < bytes)
        half *= 2;
    size_t c = 2 * half;
    for (int i = 0; i < 4; i++) {
        size_t s = half / 1000 * step[i] + half % 1000 * step[i] / 1000;
        if (s >= bytes) {
            c = s;
            break;
        }
    }
    return (c + 4095) & ~(size_t)4095;
}

// Under the lock: a spare onto the free queue (freed at the unlock).
static void spare_drop(os64_media_fed_t *fed, block_t **link)
{
    block_t *b = *link;
    *link = b->next;
    fed->spare_count--;
    fed->counts.spare_bytes -= b->capacity + MEDIA_FED_PADDING;
    b->next = fed->free_queue;
    fed->free_queue = b;
}

// The most a spare may hold for an ask of `bytes`: the class of half again
// the ask, so a block made for an ask of its own class always fits it.
static size_t spare_bound(size_t bytes)
{
    return bytes > SIZE_MAX / 2 ? bytes : slab_capacity(bytes + bytes / 2);
}

// Under the lock, at every slab ask of `bytes` (recyclable or not): the
// spares bigger than a recyclable ask's bound go, and each spare the ask
// cannot use is passed over once, and goes at its SPARE_PASSES'th.
static void spares_age(os64_media_fed_t *fed, size_t bytes, bool recyclable)
{
    size_t bound = recyclable ? spare_bound(bytes) : 0;
    for (block_t **l = &fed->spares; *l;) {
        block_t *b = *l;
        bool usable = recyclable && b->capacity >= bytes && b->capacity <= bound;
        if (recyclable && b->capacity > bound) {
            spare_drop(fed, l);
            continue;
        }
        if (!usable && ++b->passes >= SPARE_PASSES) {
            spare_drop(fed, l);
            continue;
        }
        l = &b->next;
    }
}

// Under the lock: the smallest spare that holds `bytes` within its bound,
// taken off the list; NULL when none fits.
static block_t *spare_take(os64_media_fed_t *fed, size_t bytes)
{
    size_t bound = spare_bound(bytes);
    block_t **best = 0;
    for (block_t **l = &fed->spares; *l; l = &(*l)->next)
        if ((*l)->capacity >= bytes && (*l)->capacity <= bound && (best == 0 || (*l)->capacity < (*best)->capacity))
            best = l;
    if (best == 0)
        return 0;
    block_t *b = *best;
    *best = b->next;
    fed->spare_count--;
    fed->counts.spare_bytes -= b->capacity + MEDIA_FED_PADDING;
    fed->counts.slabs_reused++;
    return b;
}

// Under the lock (every caller holds it).
static void *fed_alloc(void *context, size_t bytes)
{
    memory_t *m = context;
    if (bytes > SIZE_MAX - sizeof(block_t) - MEDIA_FED_PADDING)
        return 0;
    bool spared = m->slabs && bytes >= SPARE_MIN;
    if (spared)
        m->fed->last_slab_ask = bytes;
    block_t *b = spared ? spare_take(m->fed, bytes) : 0;
    if (m->slabs)
        spares_age(m->fed, bytes, spared);
    if (b == 0) {
        size_t capacity = spared ? slab_capacity(bytes) : bytes;
        b = os64_malloc(sizeof(block_t) + capacity + MEDIA_FED_PADDING);
        if (b == 0)
            return 0;
        b->capacity = capacity;
        if (spared)
            m->fed->counts.slabs_made++;
    }
    b->next = 0;
    b->size = bytes;
    uint8_t *payload = (uint8_t *)(b + 1);
    os64_memset(payload + bytes, 0, MEDIA_FED_PADDING);
    if (m->slabs)
        m->fed->counts.slab_bytes += b->capacity + MEDIA_FED_PADDING;
    else
        m->fed->counts.block_bytes += b->capacity + MEDIA_FED_PADDING;
    return payload;
}

// Under the lock (every caller holds it): kept as a spare, or onto the free
// queue.
static void fed_release(void *context, void *block)
{
    memory_t *m = context;
    if (block == 0)
        return;
    block_t *b = (block_t *)block - 1;
    os64_media_fed_t *fed = m->fed;
    if (m->slabs)
        fed->counts.slab_bytes -= b->capacity + MEDIA_FED_PADDING;
    else
        fed->counts.block_bytes -= b->capacity + MEDIA_FED_PADDING;
    if (m->slabs && b->capacity >= SPARE_MIN && !fed->closed && fed->spare_count < SPARES &&
        b->capacity <= spare_bound(fed->last_slab_ask)) {
        b->passes = 0;
        b->next = fed->spares;
        fed->spares = b;
        fed->spare_count++;
        fed->counts.spare_bytes += b->capacity + MEDIA_FED_PADDING;
        return;
    }
    b->next = fed->free_queue;
    fed->free_queue = b;
}

void media_fed_lock(os64_media_fed_t *fed)
{
    os64_lock_acquire(&fed->lock);
}

void media_fed_unlock(os64_media_fed_t *fed)
{
    block_t *queue = fed->free_queue;
    fed->free_queue = 0;
    os64_lock_release(&fed->lock);
    while (queue) {
        block_t *next = queue->next;
        os64_free(queue);
        queue = next;
    }
}

static void ring(os64_media_fed_t *fed)
{
    if (fed->bell)
        (void)os64_bell_ring(fed->bell);
}

// ---------------------------------------------------------------- times

static int64_t ns_of(double seconds, int64_t otherwise)
{
    int64_t ns;
    return os64_media_seconds_to_ns(seconds, &ns) ? ns : otherwise;
}

static double seconds_of(int64_t ns)
{
    return ns == OS64_MEDIA_NO_TIME ? __builtin_nan("") : os64_media_ns_to_seconds(ns);
}

// ---------------------------------------------------------------- the parser's sink

static void sink_init(void *context, const os64_media_fragment_init_t *init)
{
    os64_media_fed_buffer_t *b = context;
    if (b->refused != OS64_MEDIA_TRACK_OK)
        return;
    os64_media_track_rule_t r = os64_media_buffer_init_segment(&b->track, init);
    if (r != OS64_MEDIA_TRACK_OK) {
        b->refused = r;
        return;
    }
    // The first initialization segment a parse completes gives its
    // duration: the spec takes one only while the duration is unknown, so
    // two appended together answer as the same two appended apart.
    if (b->inits++ == 0)
        b->init_duration = init->duration == 0 || init->movie_timescale == 0
                               ? __builtin_nan("")
                               : (double)init->duration / (double)init->movie_timescale;
    if (!b->have_init) {
        b->have_init = true;
        for (uint32_t i = 0; i < init->track_count; i++) {
            if (init->track[i].kind == OS64_MEDIA_FRAGMENT_VIDEO)
                b->video = true;
            if (init->track[i].kind == OS64_MEDIA_FRAGMENT_AUDIO)
                b->audio = true;
        }
    }
}

static void sink_frame(void *context, const os64_media_fragment_frame_t *frame)
{
    os64_media_fed_buffer_t *b = context;
    if (b->refused != OS64_MEDIA_TRACK_OK)
        return;
    os64_media_track_rule_t r = os64_media_buffer_frame(&b->track, frame);
    if (r != OS64_MEDIA_TRACK_OK)
        b->refused = r;
    else
        b->frames = true;
}

// ---------------------------------------------------------------- results

static void result(os64_media_fed_buffer_t *b, os64_media_fed_result_t *out)
{
    out->init_duration = b->inits > 0 ? b->init_duration : __builtin_nan("");
    out->inits = b->inits;
    out->audio = b->audio;
    out->video = b->video;
    out->frames = b->frames;
    out->parsing_media = os64_media_fragment_parsing_media(&b->parser);
    out->group_end = seconds_of(b->track.group_end);
    out->highest_pts = seconds_of(os64_media_buffer_highest_pts(&b->track));
    out->timestamp_offset = os64_media_ns_to_seconds(b->track.offset);
}

static void begin(os64_media_fed_buffer_t *b, os64_media_fed_result_t *out)
{
    *out = (os64_media_fed_result_t){ .status = OS64_MEDIA_FED_DONE };
    b->inits = 0;
    b->frames = false;
}

// ---------------------------------------------------------------- the creator's calls

int os64_media_fed_create(os64_media_fed_t **out)
{
    if (out == 0)
        return OS64_MEDIA_BAD_ARGS;
    *out = 0;
    os64_media_fed_t *fed = os64_malloc(sizeof(*fed));
    if (fed == 0)
        return OS64_MEDIA_NO_MEMORY;
    os64_memset(fed, 0, sizeof(*fed));
    fed->slab_memory = (memory_t){ fed, true };
    fed->block_memory = (memory_t){ fed, false };
    fed->holders = 1;
    fed->duration = __builtin_nan("");
    fed->quota_picture = OS64_MEDIA_QUOTA_PICTURE;
    fed->quota_sound = OS64_MEDIA_QUOTA_SOUND;
    *out = fed;
    return 0;
}

// Under the lock: the buffer's parser and track buffer go (their blocks to
// the free queue), then the buffer itself.
static void buffer_destroy(os64_media_fed_t *fed, os64_media_fed_buffer_t *b)
{
    os64_media_fragment_destroy(&b->parser);
    os64_media_buffer_destroy(&b->track);
    for (int k = 0; k < 3; k++)
        if (fed->picked_buffer[k] == b)
            fed->picked_buffer[k] = 0;
    fed_release(&fed->block_memory, b->input);
    fed_release(&fed->block_memory, b);
    fed->changes++;
}

// Under the lock: a holder lets go. Answers whether the caller frees it.
static bool let_go(os64_media_fed_t *fed)
{
    return --fed->holders == 0;
}

void os64_media_fed_close(os64_media_fed_t *fed)
{
    if (fed == 0)
        return;
    media_fed_lock(fed);
    fed->closed = true;
    while (fed->spares)
        spare_drop(fed, &fed->spares);
    while (fed->buffers) {
        os64_media_fed_buffer_t *b = fed->buffers;
        fed->buffers = b->next;
        buffer_destroy(fed, b);
    }
    ring(fed);
    bool last = let_go(fed);
    media_fed_unlock(fed);
    if (last)
        os64_free(fed);
}

static bool lower_prefix(const char *s, const char *prefix)
{
    for (; *prefix; s++, prefix++) {
        char c = *s >= 'A' && *s <= 'Z' ? (char)(*s - 'A' + 'a') : *s;
        if (c != *prefix)
            return false;
    }
    return true;
}

bool os64_media_fed_type_supported(const char *type)
{
    if (type == 0 || !(lower_prefix(type, "video/mp4") || lower_prefix(type, "audio/mp4")))
        return false;
    // Each codec named is one the fragment parser takes: H.264 (avc1, avc3)
    // or AAC (mp4a.40.1, 2, 4, 5 or 29). libmedia's own answer then says
    // libav decodes it.
    const char *codecs = type;
    while (*codecs && !lower_prefix(codecs, "codecs="))
        codecs++;
    if (!*codecs)
        return false;
    const char *p = codecs + 7;
    if (*p == '"')
        p++;
    bool any = false;
    while (*p && *p != '"' && *p != ';') {
        while (*p == ' ' || *p == ',')
            p++;
        if (!*p || *p == '"' || *p == ';')
            break;
        if (lower_prefix(p, "mp4a.40.")) {
            // The AAC object types the fragment parser takes (main, LC,
            // LTP, SBR and PS): 34 is MP3, which libav decodes and the
            // parser refuses.
            int type = 0;
            for (const char *d = p + 8; *d >= '0' && *d <= '9'; d++) type = type * 10 + (*d - '0');
            if (type != 1 && type != 2 && type != 4 && type != 5 && type != 29)
                return false;
        } else if (!(lower_prefix(p, "avc1") || lower_prefix(p, "avc3"))) {
            return false;
        }
        any = true;
        while (*p && *p != ',' && *p != '"' && *p != ';')
            p++;
    }
    return any && os64_media_type_supported(type) == OS64_MEDIA_TYPE_PROBABLY;
}

void os64_media_fed_quota(os64_media_fed_t *fed, uint64_t picture_bytes, uint64_t sound_bytes)
{
    if (fed == 0)
        return;
    media_fed_lock(fed);
    fed->quota_picture = picture_bytes ? picture_bytes : OS64_MEDIA_QUOTA_PICTURE;
    fed->quota_sound = sound_bytes ? sound_bytes : OS64_MEDIA_QUOTA_SOUND;
    media_fed_unlock(fed);
}

// One `<count>K` or `<count>M` at *p, moving *p past it: 0 when it is not
// one, which is also what a count of 0 comes to.
static uint64_t quota_term(const char **p)
{
    const char *s = *p;
    uint64_t n = 0;
    int digits = 0;
    while (*s >= '0' && *s <= '9' && digits < 7) {     // 4096M is 4194304K: seven digits at most
        n = n * 10 + (uint64_t)(*s++ - '0');
        digits++;
    }
    if (digits == 0 || (*s >= '0' && *s <= '9'))
        return 0;
    uint64_t unit = *s == 'K' || *s == 'k' ? 1024u : *s == 'M' || *s == 'm' ? 1024u * 1024u : 0;
    if (unit == 0 || n * unit > 4096ull * 1024 * 1024)
        return 0;
    *p = s + 1;
    return n * unit;
}

bool os64_media_fed_quota_parse(const char *text, uint64_t *picture, uint64_t *sound, const char **why)
{
    const char *bad = 0;
    const char *p = text != 0 ? text : "";
    uint64_t pic = quota_term(&p), snd = 0;
    if (pic == 0)
        bad = "the picture's size is not a count of 1 to 4096M with a K or M after it";
    else if (*p == ',') {
        p++;
        snd = quota_term(&p);
        if (snd == 0)
            bad = "the sound's size is not a count of 1 to 4096M with a K or M after it";
    }
    if (bad == 0 && *p != '\0')
        bad = "text after the last size";
    if (bad != 0) {
        if (why)
            *why = bad;
        return false;
    }
    *picture = pic;
    *sound = snd;
    return true;
}

os64_media_fed_buffer_t *os64_media_fed_add(os64_media_fed_t *fed, const char *type)
{
    if (fed == 0 || !os64_media_fed_type_supported(type))
        return 0;
    media_fed_lock(fed);
    os64_media_fed_buffer_t *b = 0;
    if (!fed->picked && !fed->closed)
        b = fed_alloc(&fed->block_memory, sizeof(*b));
    if (b != 0) {
        os64_memset(b, 0, sizeof(*b));
        b->fed = fed;
        os64_media_fragment_memory_t pm = { fed_alloc, fed_release, &fed->slab_memory, 0, 0 };
        os64_media_fragment_sink_t sink = { sink_init, sink_frame, b };
        os64_media_fragment_init(&b->parser, &pm, &sink);
        os64_media_track_memory_t tm = { fed_alloc, fed_release, &fed->block_memory };
        os64_media_buffer_init(&b->track, &tm);
        b->track.quota_picture = fed->quota_picture;
        b->track.quota_sound = fed->quota_sound;
        b->init_duration = __builtin_nan("");
        os64_media_fed_buffer_t **tail = &fed->buffers;
        while (*tail)
            tail = &(*tail)->next;
        *tail = b;
    }
    media_fed_unlock(fed);
    return b;
}

void os64_media_fed_remove_buffer(os64_media_fed_t *fed, os64_media_fed_buffer_t *buf)
{
    if (fed == 0 || buf == 0)
        return;
    media_fed_lock(fed);
    for (os64_media_fed_buffer_t **p = &fed->buffers; *p; p = &(*p)->next)
        if (*p == buf) {
            *p = buf->next;
            buffer_destroy(fed, buf);
            break;
        }
    ring(fed);
    media_fed_unlock(fed);
}

// Under the lock: the coded frames' bytes the buffer keeps, which its quotas count.
static uint64_t buffer_frame_bytes(const os64_media_fed_buffer_t *b)
{
    uint64_t bytes = 0;
    for (uint32_t k = 0; k < b->track.track_count; k++)
        bytes += b->track.track[k].bytes;
    return bytes;
}

bool os64_media_fed_evict(os64_media_fed_t *fed, os64_media_fed_buffer_t *buf, size_t incoming, double play)
{
    if (fed == 0 || buf == 0)
        return false;
    media_fed_lock(fed);
    uint64_t before = buffer_frame_bytes(buf);
    bool fits = os64_media_buffer_make_room(&buf->track, incoming, ns_of(play, OS64_MEDIA_NO_TIME)) ==
                OS64_MEDIA_TRACK_OK;
    uint64_t after = buffer_frame_bytes(buf);
    if (after < before) {
        buf->evictions++;
        buf->evicted_bytes += before - after;
    }
    ring(fed);          // an eviction may take what a cursor was in
    media_fed_unlock(fed);
    return fits;
}

bool os64_media_fed_take(os64_media_fed_t *fed, os64_media_fed_buffer_t *buf, const uint8_t *bytes, size_t length)
{
    if (fed == 0 || buf == 0 || (bytes == 0 && length > 0))
        return false;
    media_fed_lock(fed);
    fed->ended = false;
    bool ok = true;
    if (buf->input_length + length > buf->input_capacity) {
        size_t want = buf->input_capacity ? buf->input_capacity : PIECE;
        while (want < buf->input_length + length)
            want *= 2;
        uint8_t *grown = fed_alloc(&fed->block_memory, want);
        if (grown == 0) {
            ok = false;
        } else {
            if (buf->input_length)
                os64_memcpy(grown, buf->input, buf->input_length);
            fed_release(&fed->block_memory, buf->input);
            buf->input = grown;
            buf->input_capacity = want;
        }
    }
    media_fed_unlock(fed);
    if (!ok)
        return false;
    // The copy is made outside the lock: only this thread touches the input.
    os64_memcpy(buf->input + buf->input_length, bytes, length);
    buf->input_length += length;
    return true;
}

void os64_media_fed_parse(os64_media_fed_t *fed, os64_media_fed_buffer_t *buf, os64_media_fed_result_t *out)
{
    if (fed == 0 || buf == 0 || out == 0)
        return;
    media_fed_lock(fed);
    begin(buf, out);
    buf->refused = OS64_MEDIA_TRACK_OK;
    size_t at = 0;
    const char *why = 0;
    while (at < buf->input_length && why == 0) {
        size_t n = buf->input_length - at < PIECE ? buf->input_length - at : PIECE;
        if (os64_media_fragment_append(&buf->parser, buf->input + at, n) < 0)
            why = os64_media_fragment_rule_name(os64_media_fragment_error(&buf->parser));
        else if (buf->refused != OS64_MEDIA_TRACK_OK)
            why = os64_media_track_rule_name(buf->refused);
        at += n;
        if (at < buf->input_length && why == 0) {
            media_fed_unlock(fed);          // frees what the piece released
            media_fed_lock(fed);
        }
    }
    buf->input_length = 0;
    if (why != 0) {
        // The append error: the parser reset (MSE § 3.5.6 via reset parser state).
        os64_media_fragment_reset(&buf->parser);
        os64_media_buffer_reset_parser(&buf->track);
        out->status = OS64_MEDIA_FED_ERROR;
        os64_strcopy(out->message, sizeof(out->message), why);
    }
    result(buf, out);
    buf->last = *out;
    if (buf->inits > 0 || buf->frames) {
        // The first time every buffer holds an initialization segment, the
        // tracks the player decodes are picked.
        if (!fed->picked && fed->buffers) {
            bool all = true;
            for (os64_media_fed_buffer_t *b = fed->buffers; b; b = b->next)
                all &= b->have_init;
            if (all) {
                for (os64_media_fed_buffer_t *b = fed->buffers; b; b = b->next) {
                    if (b->video && !fed->picked_buffer[OS64_MEDIA_FRAGMENT_VIDEO])
                        fed->picked_buffer[OS64_MEDIA_FRAGMENT_VIDEO] = b;
                    if (b->audio && !fed->picked_buffer[OS64_MEDIA_FRAGMENT_AUDIO])
                        fed->picked_buffer[OS64_MEDIA_FRAGMENT_AUDIO] = b;
                }
                fed->picked = true;
            }
        }
        ring(fed);
    }
    media_fed_unlock(fed);
}

void os64_media_fed_poll(os64_media_fed_t *fed, os64_media_fed_buffer_t *buf, os64_media_fed_result_t *out)
{
    if (fed == 0 || buf == 0 || out == 0)
        return;
    media_fed_lock(fed);
    *out = buf->last;
    media_fed_unlock(fed);
}

void os64_media_fed_reset(os64_media_fed_t *fed, os64_media_fed_buffer_t *buf, os64_media_fed_result_t *out)
{
    if (fed == 0 || buf == 0 || out == 0)
        return;
    media_fed_lock(fed);
    begin(buf, out);
    buf->input_length = 0;
    os64_media_fragment_reset(&buf->parser);
    os64_media_buffer_reset_parser(&buf->track);
    result(buf, out);
    media_fed_unlock(fed);
}

// Under the lock: whether the buffer is still one of the fed media's.
static bool listed(const os64_media_fed_t *fed, const os64_media_fed_buffer_t *buf)
{
    for (const os64_media_fed_buffer_t *b = fed->buffers; b; b = b->next)
        if (b == buf)
            return true;
    return false;
}

bool os64_media_fed_can_retype(os64_media_fed_t *fed, os64_media_fed_buffer_t *buf, const char *type)
{
    if (fed == 0 || buf == 0 || !os64_media_fed_type_supported(type))
        return false;
    media_fed_lock(fed);
    bool can = listed(fed, buf);        // a close removes every buffer
    media_fed_unlock(fed);
    return can;
}

void os64_media_fed_retype(os64_media_fed_t *fed, os64_media_fed_buffer_t *buf, const char *type,
                           os64_media_fed_result_t *out)
{
    (void)type;
    if (fed == 0 || buf == 0 || out == 0)
        return;
    media_fed_lock(fed);
    begin(buf, out);
    buf->input_length = 0;
    os64_media_fragment_reset(&buf->parser);
    os64_media_fragment_owe_init(&buf->parser);
    os64_media_buffer_reset_parser(&buf->track);
    fed->ended = false;
    result(buf, out);
    ring(fed);          // the end is gone, which readiness is judged by
    media_fed_unlock(fed);
}

void os64_media_fed_remove(os64_media_fed_t *fed, os64_media_fed_buffer_t *buf, double start, double end,
                           os64_media_fed_result_t *out)
{
    if (fed == 0 || buf == 0 || out == 0)
        return;
    media_fed_lock(fed);
    begin(buf, out);
    fed->ended = false;
    os64_media_buffer_remove(&buf->track, ns_of(start, 0), ns_of(end, OS64_MEDIA_TIME_MAX));
    result(buf, out);
    ring(fed);
    media_fed_unlock(fed);
}

void os64_media_fed_set(os64_media_fed_t *fed, os64_media_fed_buffer_t *buf, os64_media_fed_mode_t mode,
                        double timestamp_offset, os64_media_fed_group_t group, double window_start,
                        double window_end)
{
    if (fed == 0 || buf == 0)
        return;
    media_fed_lock(fed);
    os64_media_buffer_t *t = &buf->track;
    int m = mode == OS64_MEDIA_FED_SEQUENCE ? OS64_MEDIA_SEQUENCE : OS64_MEDIA_SEGMENTS;
    int64_t offset = ns_of(timestamp_offset, t->offset);
    if (group == OS64_MEDIA_FED_GROUP_AT_END)
        os64_media_buffer_set_mode(t, m);
    else
        t->mode = m;
    if (group == OS64_MEDIA_FED_GROUP_AT_OFFSET)
        os64_media_buffer_set_offset(t, offset);
    else
        t->offset = offset;
    t->window_start = ns_of(window_start, 0);
    t->window_end = ns_of(window_end, OS64_MEDIA_TIME_MAX);
    media_fed_unlock(fed);
}

uint32_t os64_media_fed_ranges(os64_media_fed_t *fed, os64_media_fed_buffer_t *buf, bool ended,
                               os64_media_fed_range_t *out, uint32_t cap, double *highest_end)
{
    if (highest_end)
        *highest_end = __builtin_nan("");
    if (fed == 0 || buf == 0)
        return 0;
    os64_media_time_range_t ns[64];     // ranges are few (DEBTS: they never merge)
    uint32_t fill = cap < 64 ? cap : 64;
    media_fed_lock(fed);
    uint32_t n = os64_media_buffer_buffered(&buf->track, ns, fill, ended);
    if (highest_end)
        *highest_end = seconds_of(os64_media_buffer_highest_end(&buf->track));
    media_fed_unlock(fed);
    for (uint32_t i = 0; i < n && i < fill; i++)
        out[i] = (os64_media_fed_range_t){ os64_media_ns_to_seconds(ns[i].start), os64_media_ns_to_seconds(ns[i].end) };
    return n;
}

void os64_media_fed_duration(os64_media_fed_t *fed, double seconds)
{
    if (fed == 0)
        return;
    media_fed_lock(fed);
    fed->duration = seconds;
    ring(fed);
    media_fed_unlock(fed);
}

void os64_media_fed_end(os64_media_fed_t *fed)
{
    if (fed == 0)
        return;
    media_fed_lock(fed);
    fed->ended = true;
    ring(fed);
    media_fed_unlock(fed);
}

void os64_media_fed_counts(os64_media_fed_t *fed, os64_media_fed_counts_t *out)
{
    if (out == 0)
        return;
    *out = (os64_media_fed_counts_t){ 0 };
    if (fed == 0)
        return;
    media_fed_lock(fed);
    *out = fed->counts;
    out->frame_bytes = 0;
    for (os64_media_fed_buffer_t *b = fed->buffers; b; b = b->next)
        out->frame_bytes += buffer_frame_bytes(b);
    media_fed_unlock(fed);
}

bool os64_media_fed_buffer_counts(os64_media_fed_t *fed, uint32_t index, os64_media_fed_buffer_counts_t *out)
{
    if (out == 0)
        return false;
    *out = (os64_media_fed_buffer_counts_t){ .start = __builtin_nan(""), .end = __builtin_nan("") };
    if (fed == 0)
        return false;
    os64_media_time_range_t ns[OS64_MEDIA_FED_COUNTED_RANGES];
    media_fed_lock(fed);
    os64_media_fed_buffer_t *b = fed->buffers;
    for (uint32_t i = 0; b && i < index; i++)
        b = b->next;
    uint32_t n = 0;
    if (b) {
        out->audio = b->audio;
        out->video = b->video;
        out->frame_bytes = buffer_frame_bytes(b);
        for (uint32_t k = 0; k < b->track.track_count; k++)
            out->quota += b->track.track[k].quota;
        out->evictions = b->evictions;
        out->evicted_bytes = b->evicted_bytes;
        out->input_bytes = b->input_capacity;
        n = os64_media_buffer_buffered(&b->track, ns, OS64_MEDIA_FED_COUNTED_RANGES, fed->ended);
    }
    media_fed_unlock(fed);
    if (!b)
        return false;
    out->ranges = n;
    uint32_t kept = n < OS64_MEDIA_FED_COUNTED_RANGES ? n : OS64_MEDIA_FED_COUNTED_RANGES;
    for (uint32_t i = 0; i < kept; i++)
        out->seconds += os64_media_ns_to_seconds(ns[i].end - ns[i].start);
    if (kept > 0) {
        out->start = os64_media_ns_to_seconds(ns[0].start);
        out->end = os64_media_ns_to_seconds(ns[kept - 1].end);
    }
    return true;
}

// ---------------------------------------------------------------- the decoding side

void media_fed_hold(os64_media_fed_t *fed, os64_bell_t *bell)
{
    media_fed_lock(fed);
    fed->holders++;
    fed->bell = bell;
    media_fed_unlock(fed);
}

void media_fed_release(os64_media_fed_t *fed)
{
    media_fed_lock(fed);
    fed->bell = 0;
    bool last = let_go(fed);
    media_fed_unlock(fed);
    if (last)
        os64_free(fed);
}

bool media_fed_picked(os64_media_fed_t *fed)
{
    return fed->picked && !fed->closed;
}

os64_media_track_t *media_fed_track(os64_media_fed_t *fed, int kind, uint64_t *changes)
{
    if (changes)
        *changes = fed->changes;
    if (fed->closed || kind < 1 || kind > 2 || fed->picked_buffer[kind] == 0)
        return 0;
    return os64_media_buffer_track(&fed->picked_buffer[kind]->track, kind);
}

bool media_fed_ended(const os64_media_fed_t *fed)
{
    return fed->ended;
}

double media_fed_duration(const os64_media_fed_t *fed)
{
    return fed->duration;
}

os64_media_buffer_t *media_fed_buffer_tracks(os64_media_fed_buffer_t *buf)
{
    return &buf->track;
}

void media_fed_count_resync(os64_media_fed_t *fed)
{
    fed->counts.resyncs++;
}

void media_fed_count_sound(os64_media_fed_t *fed, uint64_t silence_frames, uint64_t cut_frames)
{
    fed->counts.silence_frames += silence_frames;
    fed->counts.cut_frames += cut_frames;
}

void media_fed_count_reopen(os64_media_fed_t *fed)
{
    fed->counts.reopens++;
}

void media_fed_slab_drop(os64_media_fragment_slab_t *slab)
{
    memory_t *m = slab->context;        // the slab memory's: its fed media
    os64_media_fed_t *fed = m->fed;
    media_fed_lock(fed);
    os64_media_fragment_slab_drop(slab);
    media_fed_unlock(fed);
}

uint32_t media_fed_buffered(os64_media_fed_t *fed, int64_t from, os64_media_time_range_t *out, uint32_t cap)
{
    // Each picked track's ranges from `from` on (a window of 64: a track
    // buffer's ranges are few, DEBTS), and the highest end of any.
    os64_media_time_range_t r[2][64];
    uint32_t n[2] = { 0, 0 }, total[2] = { 0, 0 }, kinds = 0;
    int64_t highest = OS64_MEDIA_NO_TIME;
    for (int k = 0; k < 2; k++) {
        int kind = k == 0 ? OS64_MEDIA_FRAGMENT_VIDEO : OS64_MEDIA_FRAGMENT_AUDIO;
        os64_media_track_t *t = media_fed_track(fed, kind, 0);
        if (t == 0)
            continue;
        total[kinds] = os64_media_track_ranges_from(t, from, r[kinds], 64);
        n[kinds] = total[kinds] < 64 ? total[kinds] : 64;
        int64_t end = os64_media_buffer_highest_end(&fed->picked_buffer[kind]->track);
        if (end != OS64_MEDIA_NO_TIME && end > highest)
            highest = end;
        kinds++;
    }
    // After endOfStream each track's last range reaches the highest end (a
    // track whose last range is past the window has nothing to extend here).
    if (fed->ended)
        for (uint32_t k = 0; k < kinds; k++)
            if (n[k] && n[k] == total[k] && highest > r[k][n[k] - 1].end) r[k][n[k] - 1].end = highest;
    if (kinds < 2) {
        uint32_t m = kinds ? n[0] : 0;
        for (uint32_t i = 0; i < m && i < cap; i++)
            out[i] = r[0][i];
        return m;
    }
    uint32_t i = 0, j = 0, m = 0;
    while (i < n[0] && j < n[1]) {
        int64_t s = r[0][i].start > r[1][j].start ? r[0][i].start : r[1][j].start;
        int64_t e = r[0][i].end < r[1][j].end ? r[0][i].end : r[1][j].end;
        if (s < e) {
            if (m < cap)
                out[m] = (os64_media_time_range_t){ s, e };
            m++;
        }
        if (r[0][i].end < r[1][j].end) i++;
        else j++;
    }
    return m;
}
