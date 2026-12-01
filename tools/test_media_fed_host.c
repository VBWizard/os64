// test_media_fed_host — libmedia's fed media (os64/media_fed.h and media.c
// § THE FED MEDIA) on the host, driven by tools/test_media_fed_host.sh,
// which builds it under ThreadSanitizer and under ASan/UBSan over the
// pinned FFmpeg, with the fixture tools/make_dash_fixture.sh made
// (tools/pages/sync-fed-*.mp4 and their indexes) and ffmpeg's framecrc of
// each picture rendition.
//
//     test_media_fed_host <tools/pages> <directory of framecrc files>
//
//  1  STRAIGHT: the 720p pictures and the 44.1 kHz sound, each in a buffer
//     of its own, appended whole, then the end. Every picture comes out,
//     bit-exact against the host's ffmpeg (framecrc's Adler-32 of each
//     picture) and in presentation order; the sound runs to its length
//     with no silence and no cut (the placement plays it by count); every
//     slab's last frame ends at its last byte, which the decoders read
//     past into the fed media's padding.
//  2  A QUALITY SWITCH with B-frames: 720p's first two fragments, then
//     480p's initialization segment and its last three. Every picture of
//     both comes out (the decoder drained before its reopen, so none of
//     H.264's reordered pictures is lost), the first 240 at 1280x720 and
//     the rest at 854x480, each bit-exact against its own rendition; one
//     reopen.
//  3  A SEEK INTO WHAT IS NOT YET BUFFERED: the first two fragments, a seek
//     to 7 s, and GOT_WAIT; then the last two fragments, and the first
//     picture out is the one at 7 s, bit-exact.
//  4  TWO THREADS: one appends the fragments of both kinds a few
//     milliseconds apart while the other decodes, parked on GOT_WAIT; every
//     picture comes out, bit-exact. ThreadSanitizer must see no race.
//  5  TWO INITS IN ONE APPEND (seam change 10): the first one's duration.
//  6  A SWITCH APPENDED OVER WHAT IS BUFFERED AHEAD of the decoder plays on
//     to the end without waiting.
//  7  A RESYNC IN THE MIDDLE OF A GROUP drops pictures to the next keyframe,
//     which comes out next, and goes on to the end.
//  8  A REMOVAL PAST WHERE A DECODER FALLEN BEHIND IS READING: its cursors
//     resync on to the first data after the cut, and it plays to the end.
//  9  A SEEK PAST EVERYTHING after the end was said ends, never waits.
// 10  A SEEK TO 0 with the sound buffered from 0: the sound plays from 0.
// 11  SOUND ALONE TAKEN while the picture waits to reopen: GOT_FULL, no spin.
// 12  AN APPEND AFTER THE END, then a seek back: it plays again.
// 13  A SWITCH APPENDED OVER WHAT THE PICTURE CURSOR HAS READ: the pictures
//     already read still show, the new group joins in step, one picture
//     missing at most.
// 14  A SEEK TO A SOUND RANGE AFTER A GAP: the sound's run-in stays out of
//     the range before the gap, and the sound plays from the target.
// 15  CHANGETYPE'S QUESTION (os64_media_fed_can_retype): a type the fed
//     media takes, a change of kind among them, is yes; an unsupported
//     type, a removed buffer and a closed fed media are no; nothing changes.
// 16  RETYPE IS RESET PARSER STATE: every track needs a random access point
//     and its last decode time, last duration and highest end are unset,
//     from the retype itself; no kept frame or range moves; half an init
//     held is dropped; an ended fed media is reopened; in sequence mode the
//     group start becomes the group end.
// 17  AN INIT IS OWED after a retype: a media segment before it is the
//     append error, with nothing kept, and stays so through that error's
//     reset; the init pays it. A change of kind is the append error at its
//     init (a different number of picture and sound tracks).
// 18  MAIN TO HIGH through a retype: Main 480p's first two fragments, a
//     retype, then High 720p's init and its last three. Every picture of
//     both, bit-exact and of its size; one reopen; and after 60 pictures
//     of the new configuration, no picture wrapper or AVFrame is made.
// 19  THE SAME RENDITION AFTER A RETYPE in the middle of the read: no
//     reopen, no resync, every picture once. And the slabs: after a retype
//     to 1080p, rounds of its fragments reuse the spares and make none.
// 20  THE QUOTA (os64_media_fed_quota): a buffer added after the setter
//     takes its quotas, one added before keeps the defaults, and 0 is the
//     default. At 16 KiB of picture, appends ahead of the play position
//     fill it and the next is refused (QuotaExceededError) with nothing
//     evicted from the protected ten seconds; a removal behind makes room
//     and the same append fits. And the flag's spelling
//     (os64_media_fed_quota_parse): good values, and each malformed part.
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "libavutil/adler32.h"
#include "libavutil/frame.h"
#include "libavutil/imgutils.h"

#include "media_fed_internal.h"
#include "media_picture.h"
#include "os64/media.h"
#include "os64/media_fed.h"

// The library's allocations, counted where a steady state must take none:
// the shim's os64_calloc (a picture's wrapper) and media.c's av_frame_alloc.
// (The slabs say so themselves: os64_media_fed_counts_t's slabs_made.)
static uint64_t s_callocs, s_frames_made;
void *counted_calloc(size_t count, size_t size)
{
    __atomic_fetch_add(&s_callocs, 1, __ATOMIC_RELAXED);
    return calloc(count, size);
}
AVFrame *counted_av_frame_alloc(void);
AVFrame *counted_av_frame_alloc(void)
{
    __atomic_fetch_add(&s_frames_made, 1, __ATOMIC_RELAXED);
    return av_frame_alloc();
}

static unsigned s_checks, s_failed;
// Atomic: the feeding thread checks its appends too.
#define CHECK(ok, ...)                                    \
    do {                                                  \
        __atomic_fetch_add(&s_checks, 1, __ATOMIC_RELAXED); \
        if (!(ok)) {                                      \
            if (__atomic_add_fetch(&s_failed, 1, __ATOMIC_RELAXED) <= 40) { \
                printf("FAIL: ");                         \
                printf(__VA_ARGS__);                      \
                printf("\n");                             \
            }                                             \
        }                                                 \
    } while (0)

// ---------------------------------------------------------------- the fixture

typedef struct {
    uint8_t *data;
    size_t size;
    long init[2];
    int count;
    long frag[8][2];            // offset, length
    double start[8];
} rendition_t;

static void *slurp(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) { printf("cannot read %s\n", path); exit(2); }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *d = malloc((size_t)n + 1);
    if (fread(d, 1, (size_t)n, f) != (size_t)n) exit(2);
    fclose(f);
    d[n] = 0;
    *size = (size_t)n;
    return d;
}

// The index: "init":[o,l] ... "fragments":[[o,l,s,d],...] (the script's).
static void load(const char *dir, const char *name, rendition_t *r)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.mp4", dir, name);
    r->data = slurp(path, &r->size);
    snprintf(path, sizeof(path), "%s/%s.json", dir, name);
    size_t n;
    char *j = slurp(path, &n);
    char *p = strstr(j, "\"init\"");
    if (!p || sscanf(strchr(p, '[') + 1, "%ld , %ld", &r->init[0], &r->init[1]) != 2) exit(2);
    p = strstr(j, "\"fragments\"");
    p = strchr(p, '[') + 1;
    r->count = 0;
    while ((p = strchr(p, '[')) != NULL && r->count < 8) {
        double d;
        if (sscanf(p + 1, "%ld , %ld , %lf , %lf", &r->frag[r->count][0], &r->frag[r->count][1],
                   &r->start[r->count], &d) != 4)
            break;
        r->count++;
        p++;
    }
    free(j);
}

// framecrc's lines: "0, pts, pts, duration, size, 0x<adler>".
static int load_crcs(const char *dir, const char *name, uint32_t *out, int cap)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.framecrc", dir, name);
    FILE *f = fopen(path, "r");
    if (!f) { printf("cannot read %s\n", path); exit(2); }
    char line[256];
    int n = 0;
    while (fgets(line, sizeof(line), f) && n < cap) {
        if (line[0] == '#') continue;
        char *x = strstr(line, "0x");
        if (x) out[n++] = (uint32_t)strtoul(x, NULL, 16);
    }
    fclose(f);
    return n;
}

static uint32_t picture_crc(const os64_media_picture_t *p)
{
    const AVFrame *f = media_picture_frame(p);
    int size = av_image_get_buffer_size(f->format, f->width, f->height, 1);
    uint8_t *buf = malloc((size_t)size);
    av_image_copy_to_buffer(buf, size, (const uint8_t *const *)f->data, f->linesize, f->format, f->width,
                            f->height, 1);
    uint32_t crc = av_adler32_update(0, buf, (size_t)size);
    free(buf);
    return crc;
}

static void append(os64_media_fed_t *fed, os64_media_fed_buffer_t *b, const rendition_t *r, long off, long len)
{
    CHECK(os64_media_fed_take(fed, b, r->data + off, (size_t)len), "take %ld bytes", len);
    os64_media_fed_result_t res;
    os64_media_fed_parse(fed, b, &res);
    CHECK(res.status == OS64_MEDIA_FED_DONE, "parse: %s", res.message);
}

static void append_frag(os64_media_fed_t *fed, os64_media_fed_buffer_t *b, const rendition_t *r, int i)
{
    append(fed, b, r, r->frag[i][0], r->frag[i][1]);
}

// ---------------------------------------------------------------- pulling

typedef struct {
    int pictures;
    uint32_t crc[700];
    int64_t at[700];
    uint32_t width[700];
    int64_t sound_frames, sound_first, sound_next;
    bool sound_gap;
    int waits;
} pulled_t;

// Pulls until GOT_END, or until `waits_allowed` GOT_WAITs in a row (each
// answered by `on_wait`, which may append; NULL: stop at the first).
static void pull(os64_media_t *m, pulled_t *out, int (*on_wait)(void *), void *ctx)
{
    int16_t pcm[2 * 4096];
    memset(out, 0, sizeof(*out));
    out->sound_first = -1;
    for (;;) {
        os64_media_got_t got;
        int r = os64_media_next(m, OS64_MEDIA_WANT_SOUND | OS64_MEDIA_WANT_PICTURE, pcm, 4096, &got);
        CHECK(r == 0, "next: %d (%s)", r, os64_media_error_text(m));
        if (r != 0) return;
        if (got.kind == OS64_MEDIA_GOT_END) return;
        if (got.kind == OS64_MEDIA_GOT_WAIT) {
            out->waits++;
            if (on_wait == NULL || !on_wait(ctx)) return;
            continue;
        }
        if (got.kind == OS64_MEDIA_GOT_PICTURE) {
            if (out->pictures < 700) {
                out->crc[out->pictures] = picture_crc(got.picture);
                out->at[out->pictures] = got.picture->at;
                out->width[out->pictures] = got.picture->width;
            }
            out->pictures++;
            os64_media_picture_release(m, got.picture);
        } else if (got.kind == OS64_MEDIA_GOT_SOUND) {
            if (out->sound_first < 0) out->sound_first = got.at;
            else if (got.at != out->sound_next) out->sound_gap = true;
            out->sound_next = got.at + got.frames;
            out->sound_frames += got.frames;
        }
    }
}

static os64_media_t *open_fed(os64_media_fed_t *fed)
{
    media_fed_lock(fed);
    bool picked = media_fed_picked(fed);
    media_fed_unlock(fed);
    CHECK(picked, "the tracks are picked once every buffer has an init");
    os64_media_t *m = NULL;
    os64_media_info_t info;
    int r = media_open_fed(fed, OS64_MEDIA_WANT_SOUND | OS64_MEDIA_WANT_PICTURE, &m, &info);
    CHECK(r == 0 && m != NULL, "media_open_fed: %d", r);
    return m;
}

// ---------------------------------------------------------------- the cases

static rendition_t s_720, s_480, s_a44, s_1080;
static uint32_t s_crc720[700], s_crc480[700];
static int s_n720, s_n480;

static void straight(void)
{
    os64_media_fed_t *fed;
    CHECK(os64_media_fed_create(&fed) == 0, "create");
    media_fed_hold(fed, NULL);      // media_open_fed's caller holds the fed media, as the player does
    os64_media_fed_buffer_t *v = os64_media_fed_add(fed, "video/mp4; codecs=\"avc1.640020\"");
    os64_media_fed_buffer_t *a = os64_media_fed_add(fed, "audio/mp4; codecs=\"mp4a.40.2\"");
    CHECK(v && a, "two buffers");
    append(fed, v, &s_720, s_720.init[0], s_720.init[1]);
    append(fed, a, &s_a44, s_a44.init[0], s_a44.init[1]);
    for (int i = 0; i < s_720.count; i++) append_frag(fed, v, &s_720, i);
    for (int i = 0; i < s_a44.count; i++) append_frag(fed, a, &s_a44, i);
    os64_media_fed_end(fed);
    os64_media_fed_range_t rv[4], ra[4];
    uint32_t nv = os64_media_fed_ranges(fed, v, false, rv, 4, NULL), na = os64_media_fed_ranges(fed, a, false, ra, 4, NULL);
    // The pictures start two frames late (B-frames, and no edit list in a
    // file made with an empty moov); the sound at 0.
    CHECK(nv == 1 && rv[0].start > 0 && rv[0].start < 0.04 && na == 1 && ra[0].start == 0,
          "straight: the buffers hold [%g, %g) (%u) and [%g, %g) (%u)", nv ? rv[0].start : -1, nv ? rv[0].end : -1, nv,
          na ? ra[0].start : -1, na ? ra[0].end : -1, na);
    os64_media_t *m = open_fed(fed);
    if (m == NULL) return;
    static pulled_t got;
    pull(m, &got, NULL, NULL);
    CHECK(got.pictures == s_n720, "straight: %d pictures, ffmpeg %d (%d waits)", got.pictures, s_n720, got.waits);
    int bad = 0;
    for (int i = 0; i < got.pictures && i < s_n720; i++) bad += got.crc[i] != s_crc720[i];
    CHECK(bad == 0, "straight: %d pictures differ from ffmpeg's", bad);
    for (int i = 1; i < got.pictures && i < 700; i++)
        if (got.at[i] <= got.at[i - 1]) { CHECK(0, "straight: picture %d not after %d", i, i - 1); break; }
    CHECK(!got.sound_gap && got.sound_first == 0, "straight: the sound is contiguous from 0");
    CHECK(got.sound_frames > 47 * 10000 && got.sound_frames < 49 * 10500, "straight: %lld frames of sound",
          (long long)got.sound_frames);
    os64_media_fed_counts_t c;
    os64_media_fed_counts(fed, &c);
    CHECK(c.silence_frames == 0 && c.cut_frames == 0 && c.resyncs == 0 && c.reopens == 0,
          "straight: silence %llu, cut %llu, resyncs %llu, reopens %llu", (unsigned long long)c.silence_frames,
          (unsigned long long)c.cut_frames, (unsigned long long)c.resyncs, (unsigned long long)c.reopens);
    os64_media_close(m);
    media_fed_release(fed);
    os64_media_fed_close(fed);
}

// The holdings a page's reading shows: each buffer's ranges, frames and
// quota and its input's storage; the slabs against the frames; and an
// eviction counted with the bytes it removed.
static void buffer_counts(void)
{
    os64_media_fed_t *fed;
    os64_media_fed_create(&fed);
    os64_media_fed_buffer_t *v = os64_media_fed_add(fed, "video/mp4; codecs=\"avc1.640020\"");
    os64_media_fed_buffer_t *a = os64_media_fed_add(fed, "audio/mp4; codecs=\"mp4a.40.2\"");
    append(fed, v, &s_720, s_720.init[0], s_720.init[1]);
    append(fed, a, &s_a44, s_a44.init[0], s_a44.init[1]);
    long largest = 0;
    for (int i = 0; i < s_720.count; i++) {
        append_frag(fed, v, &s_720, i);
        largest = s_720.frag[i][1] > largest ? s_720.frag[i][1] : largest;
    }
    for (int i = 0; i < s_a44.count; i++) append_frag(fed, a, &s_a44, i);
    os64_media_fed_buffer_counts_t bv, ba, none;
    CHECK(os64_media_fed_buffer_counts(fed, 0, &bv) && os64_media_fed_buffer_counts(fed, 1, &ba) &&
          !os64_media_fed_buffer_counts(fed, 2, &none), "counts: two buffers, no third");
    CHECK(bv.video && !bv.audio && ba.audio && !ba.video, "counts: the kinds");
    CHECK(bv.ranges == 1 && bv.start > 0 && bv.start < 0.04 && bv.end > 9.9 && bv.seconds > 9.9 &&
          bv.seconds < 10.01, "counts: the picture holds %u ranges, [%g, %g), %g s", bv.ranges, bv.start, bv.end,
          bv.seconds);
    CHECK(bv.quota == OS64_MEDIA_QUOTA_PICTURE && ba.quota == OS64_MEDIA_QUOTA_SOUND, "counts: quotas %llu %llu",
          (unsigned long long)bv.quota, (unsigned long long)ba.quota);
    CHECK(bv.input_bytes >= (uint64_t)largest && bv.evictions == 0 && bv.evicted_bytes == 0,
          "counts: input %llu for a largest append of %ld, %llu evictions", (unsigned long long)bv.input_bytes,
          largest, (unsigned long long)bv.evictions);
    os64_media_fed_counts_t c;
    os64_media_fed_counts(fed, &c);
    CHECK(c.frame_bytes == bv.frame_bytes + ba.frame_bytes && bv.frame_bytes > 0 && ba.frame_bytes > 0,
          "counts: frames %llu = %llu + %llu", (unsigned long long)c.frame_bytes,
          (unsigned long long)bv.frame_bytes, (unsigned long long)ba.frame_bytes);
    CHECK(c.slab_bytes >= c.frame_bytes && c.block_bytes >= bv.input_bytes + ba.input_bytes,
          "counts: slabs %llu for frames %llu, blocks %llu", (unsigned long long)c.slab_bytes,
          (unsigned long long)c.frame_bytes, (unsigned long long)c.block_bytes);
    // A quota of half the frames held: the next append's eviction takes
    // whole units from the front, and is counted.
    media_fed_lock(fed);
    os64_media_track_t *t = media_fed_track(fed, OS64_MEDIA_FRAGMENT_VIDEO, NULL);
    if (t != NULL) t->quota = bv.frame_bytes / 2;
    media_fed_unlock(fed);
    bool fits = os64_media_fed_evict(fed, v, 1000, NAN);
    os64_media_fed_buffer_counts_t after;
    os64_media_fed_buffer_counts(fed, 0, &after);
    CHECK(t != NULL && fits && after.evictions == 1 && after.evicted_bytes == bv.frame_bytes - after.frame_bytes &&
          after.frame_bytes + 1000 <= bv.frame_bytes / 2 && after.start > bv.start,
          "counts: an eviction to %llu of %llu: %llu evictions taking %llu, now from %g",
          (unsigned long long)after.frame_bytes, (unsigned long long)bv.frame_bytes,
          (unsigned long long)after.evictions, (unsigned long long)after.evicted_bytes, after.start);
    // Every block given back is counted back: with both buffers gone (and
    // no player holding a slab) nothing is held.
    os64_media_fed_remove_buffer(fed, v);
    os64_media_fed_remove_buffer(fed, a);
    os64_media_fed_counts(fed, &c);
    CHECK(c.slab_bytes == 0 && c.block_bytes == 0, "counts: with the buffers gone, slabs %llu, blocks %llu",
          (unsigned long long)c.slab_bytes, (unsigned long long)c.block_bytes);
    os64_media_fed_close(fed);
}

// A playing media's pictures take no wrapper and no AVFrame once some have
// come back: a released picture's are kept for the next.
static void steady_pictures(void)
{
    os64_media_fed_t *fed;
    os64_media_fed_create(&fed);
    media_fed_hold(fed, NULL);
    os64_media_fed_buffer_t *v = os64_media_fed_add(fed, "video/mp4; codecs=\"avc1.640020\"");
    os64_media_fed_buffer_t *a = os64_media_fed_add(fed, "audio/mp4; codecs=\"mp4a.40.2\"");
    append(fed, v, &s_720, s_720.init[0], s_720.init[1]);
    append(fed, a, &s_a44, s_a44.init[0], s_a44.init[1]);
    for (int i = 0; i < s_720.count; i++) append_frag(fed, v, &s_720, i);
    for (int i = 0; i < s_a44.count; i++) append_frag(fed, a, &s_a44, i);
    os64_media_fed_end(fed);
    os64_media_t *m = open_fed(fed);
    if (m == NULL) return;
    int16_t pcm[2 * 4096];
    int pictures = 0;
    uint64_t callocs = 0, frames = 0;
    for (;;) {
        os64_media_got_t got;
        int r = os64_media_next(m, OS64_MEDIA_WANT_SOUND | OS64_MEDIA_WANT_PICTURE, pcm, 4096, &got);
        if (r != 0 || got.kind == OS64_MEDIA_GOT_END || got.kind == OS64_MEDIA_GOT_WAIT) break;
        if (got.kind != OS64_MEDIA_GOT_PICTURE) continue;
        os64_media_picture_release(m, got.picture);
        if (++pictures == 60) {
            callocs = __atomic_load_n(&s_callocs, __ATOMIC_RELAXED);
            frames = __atomic_load_n(&s_frames_made, __ATOMIC_RELAXED);
        }
    }
    CHECK(pictures == s_n720, "steady pictures: %d pictures, %d expected", pictures, s_n720);
    CHECK(s_callocs == callocs && s_frames_made == frames,
          "steady pictures: after 60, %llu callocs and %llu AVFrames for the next %d pictures",
          (unsigned long long)(s_callocs - callocs), (unsigned long long)(s_frames_made - frames), pictures - 60);
    os64_media_close(m);
    media_fed_release(fed);
    os64_media_fed_close(fed);
}

// A stream that keeps appending over what it holds (here each fragment
// again, whose overlap frees the old frames' slab, as an eviction does)
// takes no new slab once it has two spares; a switch to smaller segments
// lets the big spares go; the close lets every spare go.
static void steady_slabs(void)
{
    os64_media_fed_t *fed;
    os64_media_fed_create(&fed);
    os64_media_fed_buffer_t *v = os64_media_fed_add(fed, "video/mp4; codecs=\"avc1.640020\"");
    os64_media_fed_buffer_t *a = os64_media_fed_add(fed, "audio/mp4; codecs=\"mp4a.40.2\"");   // fed at the end
    append(fed, v, &s_1080, s_1080.init[0], s_1080.init[1]);
    for (int round = 0; round < 2; round++)
        for (int i = 0; i < s_1080.count; i++) append_frag(fed, v, &s_1080, i);
    os64_media_fed_counts_t c;
    os64_media_fed_counts(fed, &c);
    uint64_t made = c.slabs_made, reused = c.slabs_reused;
    for (int round = 0; round < 3; round++)
        for (int i = 0; i < s_1080.count; i++) append_frag(fed, v, &s_1080, i);
    os64_media_fed_counts(fed, &c);
    CHECK(c.slabs_made == made && c.slabs_reused == reused + 3 * (uint64_t)s_1080.count && c.spare_bytes > 0,
          "steady slabs: three rounds of %d fragments made %llu slabs and reused %llu, %llu bytes spare", s_1080.count,
          (unsigned long long)(c.slabs_made - made), (unsigned long long)(c.slabs_reused - reused),
          (unsigned long long)c.spare_bytes);
    // Segments under the recycling threshold (480p after 1080p, in this
    // build) make no recyclable ask: each passes over the spares it cannot
    // use, the 1080p slabs their overlaps free among them, and with the
    // sound's after them none is left.
    append(fed, v, &s_480, s_480.init[0], s_480.init[1]);
    for (int i = 0; i < s_480.count; i++) append_frag(fed, v, &s_480, i);
    append(fed, a, &s_a44, s_a44.init[0], s_a44.init[1]);
    for (int i = 0; i < s_a44.count; i++) append_frag(fed, a, &s_a44, i);
    os64_media_fed_counts(fed, &c);
    CHECK(s_a44.count >= 4 && c.spare_bytes == 0, "steady slabs: segments under the threshold left %llu spare",
          (unsigned long long)c.spare_bytes);
    os64_media_fed_close(fed);
}

static void quality_switch(void)
{
    os64_media_fed_t *fed;
    os64_media_fed_create(&fed);
    media_fed_hold(fed, NULL);
    os64_media_fed_buffer_t *v = os64_media_fed_add(fed, "video/mp4; codecs=\"avc1.640020\"");
    append(fed, v, &s_720, s_720.init[0], s_720.init[1]);
    append_frag(fed, v, &s_720, 0);
    append_frag(fed, v, &s_720, 1);
    append(fed, v, &s_480, s_480.init[0], s_480.init[1]);
    for (int i = 2; i < s_480.count; i++) append_frag(fed, v, &s_480, i);
    os64_media_fed_end(fed);
    os64_media_t *m = open_fed(fed);
    if (m == NULL) return;
    static pulled_t got;
    pull(m, &got, NULL, NULL);
    CHECK(got.pictures == s_n720, "switch: %d pictures, %d expected (none lost at the reopen)", got.pictures, s_n720);
    int bad = 0, wrong_size = 0;
    for (int i = 0; i < got.pictures && i < 700; i++) {
        bool first = i < 240;
        bad += got.crc[i] != (first ? s_crc720[i] : s_crc480[i]);
        wrong_size += got.width[i] != (first ? 1280u : 854u);
    }
    CHECK(bad == 0 && wrong_size == 0, "switch: %d pictures differ, %d of the wrong size", bad, wrong_size);
    os64_media_fed_counts_t c;
    os64_media_fed_counts(fed, &c);
    CHECK(c.reopens == 1, "switch: %llu reopens", (unsigned long long)c.reopens);
    os64_media_close(m);
    media_fed_release(fed);
    os64_media_fed_close(fed);
}

typedef struct {
    os64_media_fed_t *fed;
    os64_media_fed_buffer_t *v, *a;
    bool appended;
} late_t;

static int append_rest(void *ctx)
{
    late_t *l = ctx;
    if (l->appended) return 0;
    l->appended = true;
    for (int i = 3; i < s_720.count; i++) append_frag(l->fed, l->v, &s_720, i);
    for (int i = 3; i < s_a44.count; i++) append_frag(l->fed, l->a, &s_a44, i);
    os64_media_fed_end(l->fed);
    return 1;
}

static void seek_unbuffered(void)
{
    late_t l = { 0 };
    os64_media_fed_create(&l.fed);
    media_fed_hold(l.fed, NULL);
    l.v = os64_media_fed_add(l.fed, "video/mp4; codecs=\"avc1.640020\"");
    l.a = os64_media_fed_add(l.fed, "audio/mp4; codecs=\"mp4a.40.2\"");
    append(l.fed, l.v, &s_720, s_720.init[0], s_720.init[1]);
    append(l.fed, l.a, &s_a44, s_a44.init[0], s_a44.init[1]);
    for (int i = 0; i < 2; i++) {
        append_frag(l.fed, l.v, &s_720, i);
        append_frag(l.fed, l.a, &s_a44, i);
    }
    os64_media_t *m = open_fed(l.fed);
    if (m == NULL) return;
    CHECK(os64_media_seek(m, 7 * 48000) == 0, "seek to 7 s");
    static pulled_t got;
    pull(m, &got, append_rest, &l);
    CHECK(got.waits >= 1, "seek: it waited for what was not buffered (%d)", got.waits);
    // The picture at 7 s is ffmpeg's 418th: the first is at 2/60 s.
    CHECK(got.pictures > 0 && got.at[0] == 7 * 48000 && got.crc[0] == s_crc720[418],
          "seek: the first picture is the one at 7 s (at %lld)", got.pictures ? (long long)got.at[0] : -1LL);
    CHECK(got.sound_first == 7 * 48000, "seek: the sound starts at 7 s (%lld)", (long long)got.sound_first);
    os64_media_close(m);
    media_fed_release(l.fed);
    os64_media_fed_close(l.fed);
}

typedef struct {
    os64_media_fed_t *fed;
    os64_media_fed_buffer_t *v, *a;
} feeder_t;

static void *feeder(void *arg)
{
    feeder_t *f = arg;
    for (int i = 1; i < s_720.count || i < s_a44.count; i++) {
        struct timespec t = { 0, 3000000 };
        nanosleep(&t, NULL);
        if (i < s_720.count) append_frag(f->fed, f->v, &s_720, i);
        if (i < s_a44.count) append_frag(f->fed, f->a, &s_a44, i);
    }
    os64_media_fed_end(f->fed);
    return NULL;
}

// A GOT_WAIT answered by a millisecond's sleep, for ten seconds at most:
// past that the case fails with what it had, rather than hanging.
static int park(void *ctx)
{
    int *waits = ctx;
    struct timespec t = { 0, 1000000 };
    nanosleep(&t, NULL);
    return ++*waits < 10000;
}

static void two_threads(void)
{
    feeder_t f;
    os64_media_fed_create(&f.fed);
    media_fed_hold(f.fed, NULL);
    f.v = os64_media_fed_add(f.fed, "video/mp4; codecs=\"avc1.640020\"");
    f.a = os64_media_fed_add(f.fed, "audio/mp4; codecs=\"mp4a.40.2\"");
    append(f.fed, f.v, &s_720, s_720.init[0], s_720.init[1]);
    append(f.fed, f.a, &s_a44, s_a44.init[0], s_a44.init[1]);
    append_frag(f.fed, f.v, &s_720, 0);
    append_frag(f.fed, f.a, &s_a44, 0);
    os64_media_t *m = open_fed(f.fed);
    if (m == NULL) return;
    pthread_t t;
    pthread_create(&t, NULL, feeder, &f);
    static pulled_t got;
    int waits = 0;
    pull(m, &got, park, &waits);
    pthread_join(t, NULL);
    CHECK(waits < 10000, "two threads: still waiting after ten seconds, %d pictures and %lld frames of sound out",
          got.pictures, (long long)got.sound_frames);
    int bad = 0;
    for (int i = 0; i < got.pictures && i < s_n720; i++) bad += got.crc[i] != s_crc720[i];
    CHECK(got.pictures == s_n720 && bad == 0, "two threads: %d pictures (%d), %d differ", got.pictures, s_n720, bad);
    os64_media_close(m);
    media_fed_release(f.fed);
    os64_media_fed_close(f.fed);
}

// Case 5: inits of 10 s and of 5 s (720p's, its mvhd duration written
// over) in one append; the parse completes both and answers the FIRST
// one's duration, as two appends apart would.
static void two_inits(void)
{
    long n = s_720.init[1];
    uint8_t *both = malloc((size_t)n * 2);
    memcpy(both, s_720.data, (size_t)n);
    memcpy(both + n, s_720.data, (size_t)n);
    uint8_t *mvhd = memmem(both, (size_t)n, "mvhd", 4);
    CHECK(mvhd != NULL && mvhd[4] == 0, "the init has a version-0 mvhd");
    if (mvhd == NULL) { free(both); return; }
    uint32_t scale = (uint32_t)mvhd[16] << 24 | (uint32_t)mvhd[17] << 16 | (uint32_t)mvhd[18] << 8 | mvhd[19];
    for (int k = 0; k < 2; k++) {
        uint8_t *d = mvhd + k * n + 20;
        uint32_t dur = scale * (k == 0 ? 10u : 5u);
        d[0] = (uint8_t)(dur >> 24); d[1] = (uint8_t)(dur >> 16); d[2] = (uint8_t)(dur >> 8); d[3] = (uint8_t)dur;
    }
    os64_media_fed_t *fed;
    os64_media_fed_create(&fed);
    os64_media_fed_buffer_t *v = os64_media_fed_add(fed, "video/mp4; codecs=\"avc1.640020\"");
    CHECK(os64_media_fed_take(fed, v, both, (size_t)n * 2), "take both");
    os64_media_fed_result_t res;
    os64_media_fed_parse(fed, v, &res);
    CHECK(res.status == OS64_MEDIA_FED_DONE && res.inits == 2, "two inits completed (%u)", res.inits);
    CHECK(res.init_duration == 10.0, "the first init's duration, 10 s (%g)", res.init_duration);
    os64_media_fed_close(fed);
    free(both);
}

// Case 6: a switch appended OVER fragments already buffered ahead of the
// decoder (gplay --fed's `w`, as a player switching quality refetches the
// fragments after the one playing): 720p's first four fragments, part of
// it decoded, then 480p's init and fragments 2 to 4 over them, and the
// end. It plays on to the end without waiting, its last picture near 10 s.
static void switch_over_buffered(void)
{
    os64_media_fed_t *fed;
    os64_media_fed_create(&fed);
    media_fed_hold(fed, NULL);
    os64_media_fed_buffer_t *v = os64_media_fed_add(fed, "video/mp4; codecs=\"avc1.640020\"");
    os64_media_fed_buffer_t *a = os64_media_fed_add(fed, "audio/mp4; codecs=\"mp4a.40.2\"");
    append(fed, v, &s_720, s_720.init[0], s_720.init[1]);
    append(fed, a, &s_a44, s_a44.init[0], s_a44.init[1]);
    for (int i = 0; i < 4; i++) append_frag(fed, v, &s_720, i);
    for (int i = 0; i < s_a44.count; i++) append_frag(fed, a, &s_a44, i);
    os64_media_t *m = open_fed(fed);
    if (m == NULL) return;
    int16_t pcm[2 * 4096];
    int pictures = 0, waits = 0;
    int64_t last_at = -1;
    bool ended = false, appended = false;
    while (!ended && waits < 3) {
        if (!appended && pictures >= 100) {
            append(fed, v, &s_480, s_480.init[0], s_480.init[1]);
            for (int i = 2; i < s_480.count; i++) append_frag(fed, v, &s_480, i);
            os64_media_fed_end(fed);
            appended = true;
        }
        os64_media_got_t got;
        int r = os64_media_next(m, OS64_MEDIA_WANT_SOUND | OS64_MEDIA_WANT_PICTURE, pcm, 4096, &got);
        CHECK(r == 0, "switch over: next %d", r);
        if (r != 0) break;
        if (got.kind == OS64_MEDIA_GOT_END) ended = true;
        else if (got.kind == OS64_MEDIA_GOT_WAIT) waits++;
        else if (got.kind == OS64_MEDIA_GOT_PICTURE) {
            pictures++;
            last_at = got.picture->at;
            os64_media_picture_release(m, got.picture);
        }
    }
    os64_media_fed_counts_t c;
    os64_media_fed_counts(fed, &c);
    CHECK(ended && waits == 0, "switch over: it played on to the end (ended %d, waits %d, %d pictures, last at %lld, "
          "resyncs %llu, reopens %llu)", ended, waits, pictures, (long long)last_at, (unsigned long long)c.resyncs,
          (unsigned long long)c.reopens);
    CHECK(last_at > 9 * 48000, "switch over: the last picture near the end (%lld)", (long long)last_at);
    os64_media_close(m);
    media_fed_release(fed);
    os64_media_fed_close(fed);
}

// Case 13: a switch appended over the fragment the picture cursor is
// reading (gplay's `w`, a player's quality switch near its position): the
// 720p is playing at 2.17 s, inside its fragment from 2 s, when the 480p
// is appended from that fragment on, so the frames the cursor would read
// next are gone. Every packet already read still decodes and shows, the
// cursor goes on from the 480p's keyframe at 2 s with what it had read
// decoded again and not shown, and the pictures go on one every 800
// output frames to the end, none twice. One may be missing at the switch:
// a B-frame the cursor had not reached, whose later reference it had
// read, is shown by neither group (other browsers keep reading the old
// group to the new data's next keyframe, which v1 does not: DEBTS).
static void switch_at_the_read_point(void)
{
    os64_media_fed_t *fed;
    os64_media_fed_create(&fed);
    media_fed_hold(fed, NULL);
    os64_media_fed_buffer_t *v = os64_media_fed_add(fed, "video/mp4; codecs=\"avc1.640020\"");
    os64_media_fed_buffer_t *a = os64_media_fed_add(fed, "audio/mp4; codecs=\"mp4a.40.2\"");
    append(fed, v, &s_720, s_720.init[0], s_720.init[1]);
    append(fed, a, &s_a44, s_a44.init[0], s_a44.init[1]);
    for (int i = 0; i < s_720.count; i++) append_frag(fed, v, &s_720, i);
    for (int i = 0; i < s_a44.count; i++) append_frag(fed, a, &s_a44, i);
    os64_media_fed_end(fed);
    os64_media_t *m = open_fed(fed);
    if (m == NULL) return;
    int16_t pcm[2 * 4096];
    int pictures = 0, waits = 0, holes = 0, small = 0;
    int64_t last_at = -1, hole_at = -1, hole = 0;
    bool ended = false, appended = false;
    while (!ended && waits < 3) {
        if (!appended && pictures == 130) {
            append(fed, v, &s_480, s_480.init[0], s_480.init[1]);
            for (int i = 1; i < s_480.count; i++) append_frag(fed, v, &s_480, i);
            os64_media_fed_end(fed);
            appended = true;
        }
        os64_media_got_t got;
        int r = os64_media_next(m, OS64_MEDIA_WANT_SOUND | OS64_MEDIA_WANT_PICTURE, pcm, 4096, &got);
        CHECK(r == 0, "switch at the read point: next %d", r);
        if (r != 0) break;
        if (got.kind == OS64_MEDIA_GOT_END) ended = true;
        else if (got.kind == OS64_MEDIA_GOT_WAIT) waits++;
        else if (got.kind == OS64_MEDIA_GOT_PICTURE) {
            if (last_at >= 0 && got.picture->at != last_at + 800 && holes++ == 0) {
                hole_at = last_at;
                hole = got.picture->at - last_at;
            }
            if (got.picture->width == 854) small++;
            pictures++;
            last_at = got.picture->at;
            os64_media_picture_release(m, got.picture);
        }
    }
    os64_media_fed_counts_t c;
    os64_media_fed_counts(fed, &c);
    CHECK(ended && waits == 0 && pictures >= 599 && (holes == 0 || (holes == 1 && hole == 1600)),
          "switch at the read point: the pictures in step, one missing at most (ended %d, waits %d, %d pictures, "
          "%d holes, the first after %lld and %lld long, resyncs %llu)", ended, waits, pictures, holes,
          (long long)hole_at, (long long)hole, (unsigned long long)c.resyncs);
    CHECK(small > 400 && c.reopens == 1, "switch at the read point: the 480p from soon after the switch (%d small, "
          "%llu reopens)", small, (unsigned long long)c.reopens);
    os64_media_close(m);
    media_fed_release(fed);
    os64_media_fed_close(fed);
}

// Case 14 (Codex #771 rd7): a seek to the start of a sound range that a
// gap divides from the one before, as a player jumping a gap seeks. The
// sound's run-in (ten frames before the target) would land in the range
// before the gap, read to its end and wait there; it starts at the target,
// and the sound plays from it to the end.
static void seek_across_a_sound_gap(void)
{
    os64_media_fed_t *fed;
    os64_media_fed_create(&fed);
    media_fed_hold(fed, NULL);
    os64_media_fed_buffer_t *v = os64_media_fed_add(fed, "video/mp4; codecs=\"avc1.640020\"");
    os64_media_fed_buffer_t *a = os64_media_fed_add(fed, "audio/mp4; codecs=\"mp4a.40.2\"");
    append(fed, v, &s_720, s_720.init[0], s_720.init[1]);
    append(fed, a, &s_a44, s_a44.init[0], s_a44.init[1]);
    for (int i = 0; i < s_720.count; i++) append_frag(fed, v, &s_720, i);
    for (int i = 0; i < s_a44.count; i++) append_frag(fed, a, &s_a44, i);
    os64_media_fed_result_t res;
    os64_media_fed_remove(fed, a, 1.8, 2.0, &res);
    os64_media_fed_end(fed);
    os64_media_fed_range_t r[4];
    uint32_t n = os64_media_fed_ranges(fed, a, false, r, 4, NULL);
    CHECK(n == 2 && r[0].end < 1.85 && r[1].start > 1.95, "the sound has a gap before 2 s (%u ranges, %f to %f)", n,
          n > 0 ? r[0].end : 0.0, n > 1 ? r[1].start : 0.0);
    os64_media_t *m = open_fed(fed);
    if (m == NULL || n != 2) return;
    int64_t target = (int64_t)(r[1].start * 48000) + 1;
    CHECK(os64_media_seek(m, target) == 0, "seek to the range after the gap");
    static pulled_t got;
    pull(m, &got, NULL, NULL);
    CHECK(got.waits == 0 && got.sound_frames > (int64_t)((9.5 - r[1].start) * 48000),
          "across a sound gap: the sound plays from the target to the end (%d waits, %lld frames from %lld)", got.waits,
          (long long)got.sound_frames, (long long)got.sound_first);
    os64_media_close(m);
    media_fed_release(fed);
    os64_media_fed_close(fed);
}

// Case 7: a resync (os64_media_picture_resync, a player far behind) in the
// middle of a group: pictures are dropped until the next keyframe, which
// is the next picture out, and they go on from there to the end.
static void resync_mid_group(void)
{
    os64_media_fed_t *fed;
    os64_media_fed_create(&fed);
    media_fed_hold(fed, NULL);
    os64_media_fed_buffer_t *v = os64_media_fed_add(fed, "video/mp4; codecs=\"avc1.640020\"");
    append(fed, v, &s_720, s_720.init[0], s_720.init[1]);
    for (int i = 0; i < s_720.count; i++) append_frag(fed, v, &s_720, i);
    os64_media_fed_end(fed);
    os64_media_t *m = open_fed(fed);
    if (m == NULL) return;
    int pictures = 0, after = 0;
    int64_t first_after = -1, last_at = -1;
    bool ended = false;
    while (!ended) {
        if (pictures == 30) CHECK(os64_media_picture_resync(m) == 0, "resync");
        os64_media_got_t got;
        int r = os64_media_next(m, OS64_MEDIA_WANT_PICTURE, NULL, 0, &got);
        CHECK(r == 0 && got.kind != OS64_MEDIA_GOT_WAIT, "resync: next %d, kind %d", r, got.kind);
        if (r != 0 || got.kind == OS64_MEDIA_GOT_WAIT) break;
        if (got.kind == OS64_MEDIA_GOT_END) ended = true;
        else if (got.kind == OS64_MEDIA_GOT_PICTURE) {
            if (pictures >= 30) {
                if (after++ == 0) {
                    first_after = got.picture->at;
                    CHECK(got.picture->keyframe, "resync: the first picture after it is a keyframe");
                }
            }
            pictures++;
            last_at = got.picture->at;
            os64_media_picture_release(m, got.picture);
        }
    }
    CHECK(first_after == 2 * 48000 + 1600, "resync: decoding starts again at the keyframe at 2 s (%lld)",
          (long long)first_after);
    CHECK(ended && last_at > 9 * 48000, "resync: it goes on to the end (last at %lld)", (long long)last_at);
    os64_media_close(m);
    media_fed_release(fed);
    os64_media_fed_close(fed);
}

// Case 8: a removal past where a decoder fallen behind is reading (a
// player far behind, the page removing what is behind ITS position):
// 30 pictures of the 720p and its sound decoded, then [0 s, 4 s) of both
// removed. Each cursor resyncs, on to the first data after the cut, and it
// plays on to the end without waiting.
static void remove_under_decoder(void)
{
    os64_media_fed_t *fed;
    os64_media_fed_create(&fed);
    media_fed_hold(fed, NULL);
    os64_media_fed_buffer_t *v = os64_media_fed_add(fed, "video/mp4; codecs=\"avc1.640020\"");
    os64_media_fed_buffer_t *a = os64_media_fed_add(fed, "audio/mp4; codecs=\"mp4a.40.2\"");
    append(fed, v, &s_720, s_720.init[0], s_720.init[1]);
    append(fed, a, &s_a44, s_a44.init[0], s_a44.init[1]);
    for (int i = 0; i < s_720.count; i++) append_frag(fed, v, &s_720, i);
    for (int i = 0; i < s_a44.count; i++) append_frag(fed, a, &s_a44, i);
    os64_media_fed_end(fed);
    os64_media_t *m = open_fed(fed);
    if (m == NULL) return;
    int16_t pcm[2 * 4096];
    int pictures = 0, waits = 0;
    int64_t last_at = -1;
    bool ended = false, removed = false;
    while (!ended && waits < 3) {
        if (!removed && pictures == 30) {
            os64_media_fed_result_t res;
            os64_media_fed_remove(fed, v, 0, 4.0, &res);
            os64_media_fed_remove(fed, a, 0, 4.0, &res);
            os64_media_fed_end(fed);            // a removal reopens an ended source
            removed = true;
        }
        os64_media_got_t got;
        int r = os64_media_next(m, OS64_MEDIA_WANT_SOUND | OS64_MEDIA_WANT_PICTURE, pcm, 4096, &got);
        CHECK(r == 0, "remove under: next %d", r);
        if (r != 0) break;
        if (got.kind == OS64_MEDIA_GOT_END) ended = true;
        else if (got.kind == OS64_MEDIA_GOT_WAIT) waits++;
        else if (got.kind == OS64_MEDIA_GOT_PICTURE) {
            pictures++;
            last_at = got.picture->at;
            os64_media_picture_release(m, got.picture);
        }
    }
    os64_media_fed_counts_t c;
    os64_media_fed_counts(fed, &c);
    CHECK(ended && waits == 0 && c.resyncs >= 1, "remove under: on to the end (ended %d, waits %d, resyncs %llu)",
          ended, waits, (unsigned long long)c.resyncs);
    CHECK(last_at > 9 * 48000, "remove under: the last picture near the end (%lld)", (long long)last_at);
    os64_media_close(m);
    media_fed_release(fed);
    os64_media_fed_close(fed);
}

// Case 9: a seek past everything after the end was said ends at once,
// both kinds, rather than waiting for data that will never come.
static void seek_past_the_end(void)
{
    os64_media_fed_t *fed;
    os64_media_fed_create(&fed);
    media_fed_hold(fed, NULL);
    os64_media_fed_buffer_t *v = os64_media_fed_add(fed, "video/mp4; codecs=\"avc1.640020\"");
    os64_media_fed_buffer_t *a = os64_media_fed_add(fed, "audio/mp4; codecs=\"mp4a.40.2\"");
    append(fed, v, &s_720, s_720.init[0], s_720.init[1]);
    append(fed, a, &s_a44, s_a44.init[0], s_a44.init[1]);
    for (int i = 0; i < 2; i++) {
        append_frag(fed, v, &s_720, i);
        append_frag(fed, a, &s_a44, i);
    }
    os64_media_fed_end(fed);
    os64_media_t *m = open_fed(fed);
    if (m == NULL) return;
    CHECK(os64_media_seek(m, 8 * 48000) == 0, "seek past the end");
    static pulled_t got;
    pull(m, &got, NULL, NULL);
    CHECK(got.waits == 0, "past the end: it ended rather than waiting (%d waits, %d pictures)", got.waits,
          got.pictures);
    os64_media_close(m);
    media_fed_release(fed);
    os64_media_fed_close(fed);
}

// Case 10 (Codex #771 rd1): a seek to 0 with the sound buffered from 0.
// The sound's run-in would start before anything held; it starts at 0.
static void seek_to_zero(void)
{
    os64_media_fed_t *fed;
    os64_media_fed_create(&fed);
    media_fed_hold(fed, NULL);
    os64_media_fed_buffer_t *v = os64_media_fed_add(fed, "video/mp4; codecs=\"avc1.640020\"");
    os64_media_fed_buffer_t *a = os64_media_fed_add(fed, "audio/mp4; codecs=\"mp4a.40.2\"");
    append(fed, v, &s_720, s_720.init[0], s_720.init[1]);
    append(fed, a, &s_a44, s_a44.init[0], s_a44.init[1]);
    for (int i = 0; i < 2; i++) {
        append_frag(fed, v, &s_720, i);
        append_frag(fed, a, &s_a44, i);
    }
    os64_media_t *m = open_fed(fed);
    if (m == NULL) return;
    CHECK(os64_media_seek(m, 0) == 0, "seek to 0");
    static pulled_t got;
    pull(m, &got, NULL, NULL);
    CHECK(got.sound_first == 0 && got.sound_frames > 48000, "seek to 0: the sound plays from 0 (first %lld, %lld frames)",
          (long long)got.sound_first, (long long)got.sound_frames);
    os64_media_close(m);
    media_fed_release(fed);
    os64_media_fed_close(fed);
}

// Case 11 (Codex #771 rd1): sound alone taken (the picture queue full)
// while the picture waits to reopen for a new configuration and the sound
// has run dry: the answer is GOT_FULL naming the picture, which the caller
// must take before anything can move, not a spin inside os64_media_next.
static void reopen_not_taken(void)
{
    os64_media_fed_t *fed;
    os64_media_fed_create(&fed);
    media_fed_hold(fed, NULL);
    os64_media_fed_buffer_t *v = os64_media_fed_add(fed, "video/mp4; codecs=\"avc1.640020\"");
    os64_media_fed_buffer_t *a = os64_media_fed_add(fed, "audio/mp4; codecs=\"mp4a.40.2\"");
    append(fed, v, &s_720, s_720.init[0], s_720.init[1]);
    append(fed, a, &s_a44, s_a44.init[0], s_a44.init[1]);
    append_frag(fed, v, &s_720, 0);
    append_frag(fed, v, &s_720, 1);
    append(fed, v, &s_480, s_480.init[0], s_480.init[1]);
    for (int i = 2; i < s_480.count; i++) append_frag(fed, v, &s_480, i);
    append_frag(fed, a, &s_a44, 0);
    append_frag(fed, a, &s_a44, 1);
    os64_media_t *m = open_fed(fed);
    if (m == NULL) return;
    int16_t pcm[2 * 4096];
    bool full = false;
    for (int i = 0; i < 4000 && !full; i++) {
        os64_media_got_t got;
        int r = os64_media_next(m, OS64_MEDIA_WANT_SOUND, pcm, 4096, &got);
        if (r != 0) break;
        full = got.kind == OS64_MEDIA_GOT_FULL && got.full == OS64_MEDIA_WANT_PICTURE;
        if (got.kind == OS64_MEDIA_GOT_END || got.kind == OS64_MEDIA_GOT_WAIT) break;
    }
    CHECK(full, "reopen not taken: GOT_FULL names the picture");
    os64_media_close(m);
    media_fed_release(fed);
    os64_media_fed_close(fed);
}

// Case 12 (Fable's change 8): an append after the end reopens the source;
// after a seek back, a kind that answered GOT_END plays again. The whole
// 720p, the end, played to GOT_END; then [0 s, 2 s) removed and appended
// again (ended cleared), the end again, and a seek to 0: it plays from 0
// to the end once more.
static void append_after_end(void)
{
    os64_media_fed_t *fed;
    os64_media_fed_create(&fed);
    media_fed_hold(fed, NULL);
    os64_media_fed_buffer_t *v = os64_media_fed_add(fed, "video/mp4; codecs=\"avc1.640020\"");
    append(fed, v, &s_720, s_720.init[0], s_720.init[1]);
    for (int i = 0; i < s_720.count; i++) append_frag(fed, v, &s_720, i);
    os64_media_fed_end(fed);
    os64_media_t *m = open_fed(fed);
    if (m == NULL) return;
    static pulled_t got;
    pull(m, &got, NULL, NULL);
    int first = got.pictures;
    os64_media_fed_result_t res;
    os64_media_fed_remove(fed, v, 0, 2.0, &res);
    append_frag(fed, v, &s_720, 0);
    os64_media_fed_end(fed);
    CHECK(os64_media_seek(m, 0) == 0, "seek back");
    pull(m, &got, NULL, NULL);
    CHECK(first == s_n720 && got.pictures == s_n720 && got.waits == 0 && got.crc[0] == s_crc720[0],
          "after the end: it played again from 0 (%d then %d pictures, %d waits)", first, got.pictures, got.waits);
    os64_media_close(m);
    media_fed_release(fed);
    os64_media_fed_close(fed);
}

// ---------------------------------------------------------------- changeType

static const char *const kHigh = "video/mp4; codecs=\"avc1.640020\"";
static rendition_t s_480main;
static uint32_t s_crc480main[700];
static int s_n480main;

// Under the lock: the coded frame processing state of a buffer's picture track.
typedef struct { bool need_rap; int64_t last_dts, last_duration, highest_end, group_start, group_end; } track_state_t;
static track_state_t track_state(os64_media_fed_t *fed, os64_media_fed_buffer_t *b)
{
    media_fed_lock(fed);
    os64_media_buffer_t *tb = media_fed_buffer_tracks(b);
    os64_media_track_t *t = os64_media_buffer_track(tb, OS64_MEDIA_FRAGMENT_VIDEO);
    track_state_t st = { t->need_rap, t->last_dts, t->last_duration, t->highest_end, tb->group_start, tb->group_end };
    media_fed_unlock(fed);
    return st;
}

static uint64_t frame_bytes(os64_media_fed_t *fed)
{
    os64_media_fed_counts_t c;
    os64_media_fed_counts(fed, &c);
    return c.frame_bytes;
}

// Case 15.
static void retype_question(void)
{
    os64_media_fed_t *fed;
    os64_media_fed_create(&fed);
    media_fed_hold(fed, NULL);          // so the fed media outlives its close here
    os64_media_fed_buffer_t *v = os64_media_fed_add(fed, kHigh);
    os64_media_fed_buffer_t *w = os64_media_fed_add(fed, kHigh);
    append(fed, v, &s_720, s_720.init[0], s_720.init[1]);
    append_frag(fed, v, &s_720, 0);
    track_state_t before = track_state(fed, v);
    uint64_t bytes = frame_bytes(fed);
    CHECK(os64_media_fed_can_retype(fed, v, "video/mp4; codecs=\"avc1.4d401e\""), "can retype: another profile");
    CHECK(os64_media_fed_can_retype(fed, v, "audio/mp4; codecs=\"mp4a.40.2\""),
          "can retype: a change of kind is a supported type (refused at its init)");
    CHECK(!os64_media_fed_can_retype(fed, v, "video/webm; codecs=\"vp9\""), "can retype: WebM is refused");
    CHECK(!os64_media_fed_can_retype(fed, v, "video/mp4"), "can retype: no codecs is refused");
    CHECK(!os64_media_fed_can_retype(fed, v, NULL) && !os64_media_fed_can_retype(NULL, v, kHigh) &&
          !os64_media_fed_can_retype(fed, NULL, kHigh), "can retype: NULLs are refused");
    track_state_t after = track_state(fed, v);
    CHECK(after.need_rap == before.need_rap && after.last_dts == before.last_dts &&
          after.highest_end == before.highest_end && frame_bytes(fed) == bytes,
          "can retype: the question changes nothing");
    os64_media_fed_remove_buffer(fed, w);
    CHECK(!os64_media_fed_can_retype(fed, w, kHigh), "can retype: a removed buffer is refused");
    os64_media_fed_close(fed);
    CHECK(!os64_media_fed_can_retype(fed, v, kHigh), "can retype: a closed fed media is refused");
    media_fed_release(fed);
}

// Case 16.
static void retype_resets(void)
{
    os64_media_fed_t *fed;
    os64_media_fed_create(&fed);
    os64_media_fed_buffer_t *v = os64_media_fed_add(fed, kHigh);
    append(fed, v, &s_720, s_720.init[0], s_720.init[1]);
    append_frag(fed, v, &s_720, 0);
    append_frag(fed, v, &s_720, 1);
    track_state_t before = track_state(fed, v);
    CHECK(!before.need_rap && before.last_dts != OS64_MEDIA_NO_TIME && before.last_duration != OS64_MEDIA_NO_TIME &&
          before.highest_end != OS64_MEDIA_NO_TIME, "retype: the track's state is set before");
    os64_media_fed_range_t r0[4], r1[4];
    uint32_t n0 = os64_media_fed_ranges(fed, v, false, r0, 4, NULL);
    uint64_t bytes = frame_bytes(fed);
    // Half the next init held across appends, then the retype.
    CHECK(os64_media_fed_take(fed, v, s_480main.data + s_480main.init[0], (size_t)s_480main.init[1] / 2), "half an init");
    os64_media_fed_result_t res;
    os64_media_fed_parse(fed, v, &res);
    CHECK(res.status == OS64_MEDIA_FED_DONE && res.inits == 0, "half an init: held");
    os64_media_fed_end(fed);            // after the take, which would itself have reopened it
    os64_media_fed_retype(fed, v, "video/mp4; codecs=\"avc1.4d401e\"", &res);
    CHECK(res.status == OS64_MEDIA_FED_DONE && !res.parsing_media, "retype: done");
    track_state_t after = track_state(fed, v);
    CHECK(after.need_rap && after.last_dts == OS64_MEDIA_NO_TIME && after.last_duration == OS64_MEDIA_NO_TIME &&
          after.highest_end == OS64_MEDIA_NO_TIME,
          "retype: needs a random access point (%d), last dts, last duration and highest end unset", after.need_rap);
    uint32_t n1 = os64_media_fed_ranges(fed, v, false, r1, 4, NULL);
    CHECK(n1 == n0 && n0 == 1 && r1[0].start == r0[0].start && r1[0].end == r0[0].end && frame_bytes(fed) == bytes,
          "retype: no kept frame or range moves");
    media_fed_lock(fed);
    bool ended = media_fed_ended(fed);
    media_fed_unlock(fed);
    CHECK(!ended, "retype: an ended fed media is reopened");
    // The whole init now parses: the half before it was dropped.
    append(fed, v, &s_480main, s_480main.init[0], s_480main.init[1]);
    append_frag(fed, v, &s_480main, 2);
    // Sequence mode: the retype's reset starts the next group at the group end.
    os64_media_fed_set(fed, v, OS64_MEDIA_FED_SEQUENCE, 0, OS64_MEDIA_FED_GROUP_AT_END, 0, INFINITY);
    append_frag(fed, v, &s_480main, 3);
    track_state_t seq = track_state(fed, v);
    os64_media_fed_retype(fed, v, kHigh, &res);
    track_state_t seq_after = track_state(fed, v);
    CHECK(seq.group_end != OS64_MEDIA_NO_TIME && seq_after.group_start == seq.group_end,
          "retype in sequence mode: the group starts at the group end (%lld, %lld)",
          (long long)seq_after.group_start, (long long)seq.group_end);
    os64_media_fed_close(fed);
}

// Case 17.
static void retype_owes_an_init(void)
{
    os64_media_fed_t *fed;
    os64_media_fed_create(&fed);
    os64_media_fed_buffer_t *v = os64_media_fed_add(fed, kHigh);
    append(fed, v, &s_720, s_720.init[0], s_720.init[1]);
    append_frag(fed, v, &s_720, 0);
    os64_media_fed_result_t res;
    os64_media_fed_retype(fed, v, kHigh, &res);
    uint64_t bytes = frame_bytes(fed);
    const char *before_init = os64_media_fragment_rule_name(OS64_MEDIA_FRAGMENT_MEDIA_BEFORE_INIT);
    for (int i = 0; i < 2; i++) {
        CHECK(os64_media_fed_take(fed, v, s_720.data + s_720.frag[1][0], (size_t)s_720.frag[1][1]), "take");
        os64_media_fed_parse(fed, v, &res);
        CHECK(res.status == OS64_MEDIA_FED_ERROR && strcmp(res.message, before_init) == 0 && !res.frames &&
              frame_bytes(fed) == bytes, "owed init (%d): a media segment before it is the append error (%s), nothing kept",
              i, res.message);
    }
    append(fed, v, &s_720, s_720.init[0], s_720.init[1]);
    append_frag(fed, v, &s_720, 1);
    CHECK(frame_bytes(fed) > bytes, "owed init: the init pays it, and its media segment is kept");
    // A change of kind: the other kind's init is the append error.
    os64_media_fed_retype(fed, v, "audio/mp4; codecs=\"mp4a.40.2\"", &res);
    bytes = frame_bytes(fed);
    CHECK(os64_media_fed_take(fed, v, s_a44.data + s_a44.init[0], (size_t)s_a44.init[1]), "take");
    os64_media_fed_parse(fed, v, &res);
    CHECK(res.status == OS64_MEDIA_FED_ERROR &&
          strcmp(res.message, os64_media_fragment_rule_name(OS64_MEDIA_FRAGMENT_TRACK_COUNT_CHANGED)) == 0 &&
          frame_bytes(fed) == bytes, "change of kind: its init is the append error (%s)", res.message);
    os64_media_fed_close(fed);
}

// Case 18.
static void retype_main_to_high(void)
{
    os64_media_fed_t *fed;
    os64_media_fed_create(&fed);
    media_fed_hold(fed, NULL);
    os64_media_fed_buffer_t *v = os64_media_fed_add(fed, "video/mp4; codecs=\"avc1.4d401e\"");
    append(fed, v, &s_480main, s_480main.init[0], s_480main.init[1]);
    append_frag(fed, v, &s_480main, 0);
    append_frag(fed, v, &s_480main, 1);
    CHECK(os64_media_fed_can_retype(fed, v, kHigh), "main to high: can retype");
    os64_media_fed_result_t res;
    os64_media_fed_retype(fed, v, kHigh, &res);
    append(fed, v, &s_720, s_720.init[0], s_720.init[1]);
    for (int i = 2; i < s_720.count; i++) append_frag(fed, v, &s_720, i);
    os64_media_fed_end(fed);
    os64_media_t *m = open_fed(fed);
    if (m == NULL) return;
    int16_t pcm[2 * 4096];
    int pictures = 0, bad = 0, wrong_size = 0;
    uint64_t callocs = 0, frames = 0;
    for (;;) {
        os64_media_got_t got;
        int r = os64_media_next(m, OS64_MEDIA_WANT_PICTURE, pcm, 4096, &got);
        if (r != 0 || got.kind == OS64_MEDIA_GOT_END || got.kind == OS64_MEDIA_GOT_WAIT) break;
        if (got.kind != OS64_MEDIA_GOT_PICTURE) continue;
        bool first = pictures < 240;
        if (pictures < 700) {
            bad += picture_crc(got.picture) != (first ? s_crc480main[pictures] : s_crc720[pictures]);
            wrong_size += got.picture->width != (first ? 854u : 1280u);
        }
        os64_media_picture_release(m, got.picture);
        if (++pictures == 300) {       // 60 of the new configuration
            callocs = __atomic_load_n(&s_callocs, __ATOMIC_RELAXED);
            frames = __atomic_load_n(&s_frames_made, __ATOMIC_RELAXED);
        }
    }
    CHECK(pictures == s_n720, "main to high: %d pictures, %d expected", pictures, s_n720);
    CHECK(bad == 0 && wrong_size == 0, "main to high: %d pictures differ, %d of the wrong size", bad, wrong_size);
    CHECK(s_callocs == callocs && s_frames_made == frames,
          "main to high: after the new configuration's first 60, %llu callocs and %llu AVFrames for %d pictures",
          (unsigned long long)(s_callocs - callocs), (unsigned long long)(s_frames_made - frames), pictures - 300);
    os64_media_fed_counts_t c;
    os64_media_fed_counts(fed, &c);
    CHECK(c.reopens == 1 && c.resyncs == 0, "main to high: %llu reopens, %llu resyncs", (unsigned long long)c.reopens,
          (unsigned long long)c.resyncs);
    os64_media_close(m);
    media_fed_release(fed);
    os64_media_fed_close(fed);
}

static int append_720_rest(void *ctx)
{
    void **p = ctx;
    os64_media_fed_t *fed = p[0];
    os64_media_fed_buffer_t *v = p[1];
    if (p[2] != NULL) return 0;
    p[2] = v;
    for (int i = 2; i < s_720.count; i++) append_frag(fed, v, &s_720, i);
    os64_media_fed_end(fed);
    return 1;
}

// Case 19.
static void retype_same_rendition(void)
{
    os64_media_fed_t *fed;
    os64_media_fed_create(&fed);
    media_fed_hold(fed, NULL);
    os64_media_fed_buffer_t *v = os64_media_fed_add(fed, kHigh);
    append(fed, v, &s_720, s_720.init[0], s_720.init[1]);
    append_frag(fed, v, &s_720, 0);
    append_frag(fed, v, &s_720, 1);
    os64_media_t *m = open_fed(fed);
    if (m == NULL) return;
    // Read into the buffered fragments, then the retype and the same init
    // again while the cursor is mid-range, then the rest.
    int16_t pcm[2 * 4096];
    int early = 0;
    uint32_t crc[100];
    while (early < 100) {
        os64_media_got_t got;
        int r = os64_media_next(m, OS64_MEDIA_WANT_PICTURE, pcm, 4096, &got);
        if (r != 0 || got.kind == OS64_MEDIA_GOT_END || got.kind == OS64_MEDIA_GOT_WAIT) break;
        if (got.kind != OS64_MEDIA_GOT_PICTURE) continue;
        crc[early++] = picture_crc(got.picture);
        os64_media_picture_release(m, got.picture);
    }
    os64_media_fed_result_t res;
    os64_media_fed_retype(fed, v, kHigh, &res);
    append(fed, v, &s_720, s_720.init[0], s_720.init[1]);
    void *ctx[3] = { fed, v, NULL };
    static pulled_t got;
    pull(m, &got, append_720_rest, ctx);
    int bad = 0;
    for (int i = 0; i < early; i++) bad += crc[i] != s_crc720[i];
    for (int i = 0; i < got.pictures && early + i < 700; i++) bad += got.crc[i] != s_crc720[early + i];
    CHECK(early == 100 && early + got.pictures == s_n720 && bad == 0,
          "same rendition: %d then %d pictures, %d expected, %d differ", early, got.pictures, s_n720, bad);
    os64_media_fed_counts_t c;
    os64_media_fed_counts(fed, &c);
    CHECK(c.reopens == 0 && c.resyncs == 0, "same rendition: %llu reopens, %llu resyncs", (unsigned long long)c.reopens,
          (unsigned long long)c.resyncs);
    os64_media_close(m);
    media_fed_release(fed);
    os64_media_fed_close(fed);

    // The slabs across a retype: 1080p after it reuses its spares.
    os64_media_fed_create(&fed);
    v = os64_media_fed_add(fed, "video/mp4; codecs=\"avc1.4d401e\"");
    append(fed, v, &s_480main, s_480main.init[0], s_480main.init[1]);
    for (int i = 0; i < s_480main.count; i++) append_frag(fed, v, &s_480main, i);
    os64_media_fed_retype(fed, v, kHigh, &res);
    append(fed, v, &s_1080, s_1080.init[0], s_1080.init[1]);
    for (int round = 0; round < 2; round++)
        for (int i = 0; i < s_1080.count; i++) append_frag(fed, v, &s_1080, i);
    os64_media_fed_counts(fed, &c);
    uint64_t made = c.slabs_made, reused = c.slabs_reused;
    for (int round = 0; round < 3; round++)
        for (int i = 0; i < s_1080.count; i++) append_frag(fed, v, &s_1080, i);
    os64_media_fed_counts(fed, &c);
    CHECK(c.slabs_made == made && c.slabs_reused == reused + 3 * (uint64_t)s_1080.count,
          "slabs across a retype: three rounds made %llu and reused %llu", (unsigned long long)(c.slabs_made - made),
          (unsigned long long)(c.slabs_reused - reused));
    os64_media_fed_close(fed);
}

// Case 20.
static void quota(void)
{
    os64_media_fed_t *fed;
    os64_media_fed_create(&fed);
    os64_media_fed_buffer_t *before = os64_media_fed_add(fed, kHigh);
    os64_media_fed_quota(fed, 16 << 10, 0);
    os64_media_fed_buffer_t *v = os64_media_fed_add(fed, kHigh);
    os64_media_fed_buffer_t *a = os64_media_fed_add(fed, "audio/mp4; codecs=\"mp4a.40.2\"");
    append(fed, before, &s_720, s_720.init[0], s_720.init[1]);
    append(fed, v, &s_480, s_480.init[0], s_480.init[1]);
    append(fed, a, &s_a44, s_a44.init[0], s_a44.init[1]);
    os64_media_fed_buffer_counts_t cb, cv, ca;
    os64_media_fed_buffer_counts(fed, 0, &cb);
    os64_media_fed_buffer_counts(fed, 1, &cv);
    os64_media_fed_buffer_counts(fed, 2, &ca);
    CHECK(cb.quota == OS64_MEDIA_QUOTA_PICTURE && cv.quota == 16u << 10 && ca.quota == OS64_MEDIA_QUOTA_SOUND,
          "quota: before %llu, picture %llu, sound (0: default) %llu", (unsigned long long)cb.quota,
          (unsigned long long)cv.quota, (unsigned long long)ca.quota);
    // Appends ahead of a play position at 1 s until one is refused (at 0 it
    // would be in no range, the pictures starting two frames late, and so
    // protect nothing).
    int taken = 0;
    bool refused = false;
    for (int i = 0; i < s_480.count && !refused; i++) {
        uint64_t held = frame_bytes(fed);
        if (!os64_media_fed_evict(fed, v, (size_t)s_480.frag[i][1], 1.0)) {
            refused = true;
            CHECK(frame_bytes(fed) == held, "quota: the refusal evicted nothing from the protected ten seconds");
            // A removal behind the position (as a player answers), and the same append fits.
            os64_media_fed_result_t res;
            os64_media_fed_remove(fed, v, 0, 4.0, &res);
            CHECK(os64_media_fed_evict(fed, v, (size_t)s_480.frag[i][1], 4.5), "quota: after a removal the append fits");
            append_frag(fed, v, &s_480, i);
        } else {
            append_frag(fed, v, &s_480, i);
            taken++;
        }
    }
    CHECK(refused && taken >= 2 && taken <= 4, "quota: %d fragments of 480p taken before the refusal at 16 KiB", taken);
    printf("quota: %d fragments of 480p taken at 16 KiB before the refusal\n", taken);
    os64_media_fed_close(fed);

    // Before its init a buffer's kind is unknown, and the larger quota holds it.
    os64_media_fed_create(&fed);
    os64_media_fed_quota(fed, 8u << 10, 16u << 10);
    os64_media_fed_buffer_t *fresh = os64_media_fed_add(fed, kHigh);
    CHECK(!os64_media_fed_evict(fed, fresh, 17u << 10, NAN) && os64_media_fed_evict(fed, fresh, 15u << 10, NAN),
          "quota: before its init, held to the larger quota");
    os64_media_fed_close(fed);

    // The flag's spelling.
    uint64_t p = 1, q = 1;
    const char *why = NULL;
    CHECK(os64_media_fed_quota_parse("16K,8K", &p, &q, &why) && p == 16u << 10 && q == 8u << 10, "parse: 16K,8K");
    CHECK(os64_media_fed_quota_parse("2M", &p, &q, &why) && p == 2u << 20 && q == 0, "parse: 2M alone");
    CHECK(os64_media_fed_quota_parse("4096M,4194304K", &p, &q, &why) && p == 4096ull << 20 && q == 4096ull << 20,
          "parse: the largest");
    static const struct { const char *text, *part; } kBad[] = {
        { "0K", "picture" }, { "16", "picture" }, { "", "picture" }, { "K", "picture" }, { "4097M", "picture" },
        { "16G", "picture" }, { "-1K", "picture" }, { "16K,", "sound" }, { "16K,8", "sound" }, { "16K,0M", "sound" },
        { "16Kx", "after" }, { "16K,8K,4K", "after" }, { "16K 8K", "after" },
    };
    for (size_t i = 0; i < sizeof(kBad) / sizeof(kBad[0]); i++) {
        p = q = 7;
        why = NULL;
        bool ok = os64_media_fed_quota_parse(kBad[i].text, &p, &q, &why);
        CHECK(!ok && p == 7 && q == 7 && why != NULL && strstr(why, kBad[i].part) != NULL,
              "parse: \"%s\" is malformed in its %s part (%s)", kBad[i].text, kBad[i].part, why ? why : "no why");
    }
}

int main(int argc, char **argv)
{
    if (argc < 3) { printf("usage: test_media_fed_host <pages> <crcs>\n"); return 2; }
    setvbuf(stdout, NULL, _IOLBF, 0);       // each line out at once, whatever ends the run
    load(argv[1], "sync-fed-720p", &s_720);
    load(argv[1], "sync-fed-480p", &s_480);
    load(argv[1], "sync-fed-a44", &s_a44);
    load(argv[1], "sync-fed-1080p", &s_1080);
    load(argv[1], "sync-fed-480p-main", &s_480main);
    s_n720 = load_crcs(argv[2], "sync-fed-720p", s_crc720, 700);
    s_n480 = load_crcs(argv[2], "sync-fed-480p", s_crc480, 700);
    s_n480main = load_crcs(argv[2], "sync-fed-480p-main", s_crc480main, 700);
    CHECK(s_n720 == 600 && s_n480 == 600 && s_n480main == 600, "the references: %d, %d and %d pictures", s_n720,
          s_n480, s_n480main);
    // The types a MediaSource buffer takes: the parser's codecs only.
    CHECK(os64_media_fed_type_supported("audio/mp4; codecs=\"mp4a.40.2\""), "AAC-LC is taken");
    CHECK(os64_media_fed_type_supported("audio/mp4; codecs=\"mp4a.40.5\""), "HE-AAC is taken");
    CHECK(!os64_media_fed_type_supported("audio/mp4; codecs=\"mp4a.40.34\""), "MP3 in MP4 is refused");
    CHECK(!os64_media_fed_type_supported("audio/mp4"), "no codecs is refused");
    straight();
    buffer_counts();
    steady_pictures();
    steady_slabs();
    quality_switch();
    seek_unbuffered();
    two_threads();
    two_inits();
    switch_over_buffered();
    resync_mid_group();
    remove_under_decoder();
    seek_past_the_end();
    seek_to_zero();
    reopen_not_taken();
    append_after_end();
    switch_at_the_read_point();
    seek_across_a_sound_gap();
    retype_question();
    retype_resets();
    retype_owes_an_init();
    retype_main_to_high();
    retype_same_rendition();
    quota();
    printf("media fed: %u checks, %u failed\n", s_checks, s_failed);
    return s_failed != 0;
}
