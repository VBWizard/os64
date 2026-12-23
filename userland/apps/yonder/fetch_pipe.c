// fetch_pipe.c — a script's request's answer as it arrives (fetch_pipe.h).
//
// The body's bytes live in one byte RING (fetch_ring.h's arithmetic): the
// writer reads off the wire straight into the ring's free space and the
// reader copies straight out of its unread bytes, so a byte is copied once
// on its way through and nothing is allocated a chunk. The lock is held for
// the counts and the pointers alone, never across a copy, an allocation, a
// free or a network read.
//
// GROWTH. The ring is born just past the body's length when a
// Content-Length says it is small, else at 64 KiB: a reader that keeps up never needs more,
// however long the body. It grows only when it is full, which is when the
// reader has fallen behind, up to YONDER_FETCH_PIPE_WINDOW, where the
// writer waits for the reader instead. With a length it grows at once to
// the room for the rest of the body (yonder_fetch_ring_grow_size), so a
// lagging body is copied once, its first 64 KiB; without one, or past a
// length the body outran, it grows to four times its size, so the copies
// come to about a third of the ring's final size. A grow allocates and
// copies outside the lock (only the writer writes the buffer; the reader
// only reads it, so both may read it at once) and swaps the new buffer in
// under the lock. A buffer swapped out
// while the reader has a span borrowed in it is RETIRED, kept until the
// reader gives the span back, and the reader frees it; a second grow waits
// while one is retired. The ring never shrinks: it is freed with the pipe.

#include "fetch_pipe.h"

#include "fetch_ring.h"
#include "os64/lock.h"
#include "os64/mem.h"
#include "os64/proc.h"
#include "os64/str.h"

// How long a writer waiting for room sleeps between looks: the reader
// takes bytes when the page reads them, which is the page's pace.
#define ROOM_WAIT_MS 10
// A ring's least and its usual first size.
#define RING_FLOOR ((size_t)4 * 1024)
#define RING_BIRTH ((size_t)64 * 1024)

// Everything below `lock` is under it. The head is written once, before
// `headed` is set, and only read after.
struct yonder_fetch_pipe {
    os64_lock_t lock;
    uint32_t holders;           // 2, then 1 when a side has let go
    void (*ring)(void *ctx);
    void *ring_ctx;
    bool headed, ended, ok;
    bool asked;                 // the reader wants the next piece
    bool rung;                  // rung since the reader last looked
    yonder_fetched_t head;
    yonder_fetch_ring_t g;      // the counts and the buffer's size
    uint8_t *buf;               // the ring's buffer, NULL before the body's first bytes
    size_t birth;               // the size the buffer is born at
    int64_t length;             // the body's length (yonder_fetch_pipe_expect), -1 for none
    bool borrowed;              // the reader holds a span (in `buf`, or in `retired`)
    uint8_t *retired;           // a buffer grown out of while borrowed, the reader's to free
    yonder_fetch_pipe_counts_t counts;
};

// A piece this long or longer becomes a chunk the engine's allocator maps.
#define BIG_PIECE ((size_t)128 * 1024)

yonder_fetch_pipe_t *yonder_fetch_pipe_new(void (*ring)(void *ctx), void *ctx)
{
    yonder_fetch_pipe_t *p = os64_calloc(1, sizeof(*p));
    if (p == NULL)
        return NULL;
    p->holders = 2;
    p->ring = ring;
    p->ring_ctx = ctx;
    p->birth = RING_BIRTH;
    p->length = -1;
    return p;
}

void yonder_fetch_pipe_release(yonder_fetch_pipe_t *p)
{
    if (p == NULL)
        return;
    os64_lock_acquire(&p->lock);
    bool last = --p->holders == 0;
    os64_lock_release(&p->lock);
    if (!last)
        return;
    os64_free(p->buf);
    os64_free(p->retired);
    os64_free(p->head.url);
    os64_free(p->head.headers);
    os64_free(p);
}

// Whether the writer rings now: news the reader has not been rung for.
// Under the lock.
static bool ring_locked(yonder_fetch_pipe_t *p)
{
    if (p->rung)
        return false;
    p->rung = true;
    return true;
}

static void ring(yonder_fetch_pipe_t *p)
{
    if (p->ring != NULL)
        p->ring(p->ring_ctx);
}

// ── The writer ──────────────────────────────────────────────────────────

bool yonder_fetch_pipe_head(yonder_fetch_pipe_t *p, const yonder_fetched_t *head)
{
    // Only what the page is handed: the body, the bytecode and the
    // record's facts are the job's product's.
    yonder_fetched_t copy = {
        .ok = head->ok, .type = head->type, .status = head->status, .redirected = head->redirected,
        .hops = head->hops, .has_body = head->has_body,
    };
    os64_strcopy(copy.status_text, sizeof(copy.status_text), head->status_text);
    size_t url_len = head->url != NULL ? os64_strlen(head->url) : 0;
    copy.url = os64_malloc(url_len + 1);
    copy.headers = os64_malloc(head->headers_len + 1);
    if (copy.url == NULL || copy.headers == NULL) {
        os64_free(copy.url);
        os64_free(copy.headers);
        return false;
    }
    if (url_len != 0)
        os64_memcpy(copy.url, head->url, url_len);
    copy.url[url_len] = '\0';
    if (head->headers_len != 0)
        os64_memcpy(copy.headers, head->headers, head->headers_len);
    copy.headers[head->headers_len] = '\0';
    copy.headers_len = head->headers_len;
    os64_lock_acquire(&p->lock);
    p->head = copy;
    p->headed = true;
    bool rings = ring_locked(p);
    os64_lock_release(&p->lock);
    if (rings)
        ring(p);
    return true;
}

void yonder_fetch_pipe_expect(yonder_fetch_pipe_t *p, int64_t length)
{
    if (length < 0)
        return;
    size_t birth = RING_BIRTH;
    if ((uint64_t)length < RING_BIRTH) {
        // Past the body by a byte at least: the read that finds its end
        // needs room, and a ring the body filled would grow for it.
        birth = RING_FLOOR;
        while (birth <= (size_t)length)
            birth *= 2;
    }
    os64_lock_acquire(&p->lock);
    if (p->buf == NULL) {
        p->birth = birth;
        p->length = length;
        p->counts.length = true;
    }
    os64_lock_release(&p->lock);
}

// The writer's grow, the ring full and under the window, nothing retired:
// a buffer of yonder_fetch_ring_grow_size's size with the unread bytes at
// their places, swapped in. False on no memory.
static bool grow(yonder_fetch_pipe_t *p)
{
    os64_lock_acquire(&p->lock);
    yonder_fetch_ring_t g = p->g;
    uint8_t *old = p->buf;
    int64_t length = p->length;
    os64_lock_release(&p->lock);
    size_t cap = yonder_fetch_ring_grow_size(&g, length, YONDER_FETCH_PIPE_WINDOW);
    uint8_t *bigger = os64_malloc(cap);
    if (bigger == NULL)
        return false;
    yonder_fetch_ring_move_t moves[3];
    int n = yonder_fetch_ring_grow_plan(&g, g.r, cap, moves);
    size_t copied = 0;
    for (int i = 0; i < n; i++) {
        os64_memcpy(bigger + moves[i].to, old + moves[i].from, moves[i].len);
        copied += moves[i].len;
    }
    os64_lock_acquire(&p->lock);
    p->buf = bigger;
    p->g.cap = cap;
    uint8_t *spent = NULL;
    if (p->borrowed)
        p->retired = old;
    else
        spent = old;
    p->counts.allocations++;
    p->counts.grows++;
    p->counts.copied += copied;
    os64_lock_release(&p->lock);
    os64_free(spent);
    return true;
}

uint8_t *yonder_fetch_pipe_lend(yonder_fetch_pipe_t *p, size_t *length, bool (*cancelled)(void *ctx), void *ctx)
{
    *length = 0;
    for (;;) {
        os64_lock_acquire(&p->lock);
        bool alone = p->holders < 2;
        size_t birth = p->buf == NULL ? p->birth : 0;
        size_t at = 0, span = alone || birth != 0 ? 0 : yonder_fetch_ring_free_span(&p->g, &at);
        bool may_grow = !alone && birth == 0 && span == 0 && p->g.cap < YONDER_FETCH_PIPE_WINDOW &&
                        p->retired == NULL;
        uint8_t *buf = p->buf;
        os64_lock_release(&p->lock);
        if (alone || (cancelled != NULL && cancelled(ctx)))
            return NULL;
        if (birth != 0) {
            uint8_t *b = os64_malloc(birth);
            if (b == NULL)
                return NULL;
            os64_lock_acquire(&p->lock);
            p->buf = b;
            p->g.cap = birth;
            p->counts.allocations++;
            os64_lock_release(&p->lock);
            continue;
        }
        if (span != 0) {
            // Only this writer moves the buffer, so the span stays put
            // until its commit.
            *length = span;
            return buf + at;
        }
        if (may_grow) {
            if (!grow(p))
                return NULL;
            continue;
        }
        (void)os64_sleep(ROOM_WAIT_MS);
    }
}

void yonder_fetch_pipe_commit(yonder_fetch_pipe_t *p, size_t length)
{
    if (length == 0)
        return;
    os64_lock_acquire(&p->lock);
    yonder_fetch_ring_put(&p->g, length);
    bool rings = p->asked && ring_locked(p);
    os64_lock_release(&p->lock);
    if (rings)
        ring(p);
}

void yonder_fetch_pipe_end(yonder_fetch_pipe_t *p, bool ok)
{
    os64_lock_acquire(&p->lock);
    p->ended = true;
    p->ok = ok;
    bool rings = ring_locked(p);
    os64_lock_release(&p->lock);
    if (rings)
        ring(p);
}

// ── The reader ──────────────────────────────────────────────────────────

void yonder_fetch_pipe_look(yonder_fetch_pipe_t *p, yonder_fetch_pipe_state_t *out)
{
    os64_lock_acquire(&p->lock);
    p->rung = false;
    *out = (yonder_fetch_pipe_state_t){.headed = p->headed, .unread = yonder_fetch_ring_unread(&p->g),
                                       .ended = p->ended, .ok = p->ok, .alone = p->holders < 2};
    os64_lock_release(&p->lock);
}

void yonder_fetch_pipe_counts(yonder_fetch_pipe_t *p, yonder_fetch_pipe_counts_t *out)
{
    os64_lock_acquire(&p->lock);
    *out = p->counts;
    os64_lock_release(&p->lock);
}

const yonder_fetched_t *yonder_fetch_pipe_headed(yonder_fetch_pipe_t *p)
{
    os64_lock_acquire(&p->lock);
    bool headed = p->headed;
    os64_lock_release(&p->lock);
    return headed ? &p->head : NULL;
}

void yonder_fetch_pipe_ask(yonder_fetch_pipe_t *p)
{
    os64_lock_acquire(&p->lock);
    p->asked = true;
    os64_lock_release(&p->lock);
}

const uint8_t *yonder_fetch_pipe_borrow(yonder_fetch_pipe_t *p, size_t max, size_t *length)
{
    os64_lock_acquire(&p->lock);
    size_t at = 0, span = p->borrowed ? 0 : yonder_fetch_ring_unread_span(&p->g, max, &at);
    if (span != 0) {
        p->borrowed = true;
        // Answered: an ask the page makes while it is handed these bytes is
        // a new one, which the next commit rings for.
        p->asked = false;
    }
    const uint8_t *bytes = span != 0 ? p->buf + at : NULL;
    os64_lock_release(&p->lock);
    *length = span;
    return bytes;
}

void yonder_fetch_pipe_give_back(yonder_fetch_pipe_t *p, size_t length)
{
    os64_lock_acquire(&p->lock);
    yonder_fetch_ring_take(&p->g, length);
    p->borrowed = false;
    uint8_t *spent = p->retired;
    p->retired = NULL;
    if (length != 0) {
        p->counts.bytes += length;
        p->counts.pieces++;
        p->counts.big += length >= BIG_PIECE;
    }
    os64_lock_release(&p->lock);
    os64_free(spent);
}

void yonder_fetched_response(const yonder_fetched_t *got, os64_dom_response_t *out)
{
    if (got == NULL) {
        *out = (os64_dom_response_t){.ok = false};
        return;
    }
    *out = (os64_dom_response_t){
        .ok = got->ok, .type = got->type, .status = got->status,
        .status_text = got->status_text, .url = got->url != NULL ? got->url : "", .redirected = got->redirected,
        .headers = got->headers, .headers_length = got->headers_len, .has_body = got->has_body,
        .body = got->body, .body_length = got->body_len,
    };
}
