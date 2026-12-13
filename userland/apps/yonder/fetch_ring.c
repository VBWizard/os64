// fetch_ring.c — a byte ring's arithmetic (fetch_ring.h).

#include "fetch_ring.h"

size_t yonder_fetch_ring_unread(const yonder_fetch_ring_t *g)
{
    return (size_t)(g->w - g->r);
}

size_t yonder_fetch_ring_free_span(const yonder_fetch_ring_t *g, size_t *at)
{
    *at = 0;
    if (g->cap == 0)
        return 0;
    size_t free = g->cap - yonder_fetch_ring_unread(g);
    size_t pos = (size_t)(g->w % g->cap);
    size_t to_end = g->cap - pos;
    *at = pos;
    return free < to_end ? free : to_end;
}

void yonder_fetch_ring_put(yonder_fetch_ring_t *g, size_t n)
{
    g->w += n;
}

size_t yonder_fetch_ring_unread_span(const yonder_fetch_ring_t *g, size_t max, size_t *at)
{
    *at = 0;
    if (g->cap == 0)
        return 0;
    size_t unread = yonder_fetch_ring_unread(g);
    size_t pos = (size_t)(g->r % g->cap);
    size_t to_end = g->cap - pos;
    size_t n = unread < to_end ? unread : to_end;
    *at = pos;
    return n < max ? n : max;
}

void yonder_fetch_ring_take(yonder_fetch_ring_t *g, size_t n)
{
    g->r += n;
}

int yonder_fetch_ring_grow_plan(const yonder_fetch_ring_t *g, uint64_t from, size_t new_cap,
                                yonder_fetch_ring_move_t out[3])
{
    int moves = 0;
    uint64_t i = from;
    while (i < g->w) {
        // From count i: as far as the old buffer's end, the new buffer's
        // end and the last byte allow.
        size_t src = (size_t)(i % g->cap), dst = (size_t)(i % new_cap);
        uint64_t left = g->w - i;
        size_t len = g->cap - src;
        if (new_cap - dst < len)
            len = new_cap - dst;
        if (left < len)
            len = (size_t)left;
        out[moves++] = (yonder_fetch_ring_move_t){src, dst, len};
        i += len;
    }
    return moves;
}

size_t yonder_fetch_ring_grow_size(const yonder_fetch_ring_t *g, int64_t length, size_t window)
{
    // One byte past the body: the writer lends room for the read that finds
    // its end, and a ring the body filled exactly would grow again for it.
    uint64_t want = length >= 0 && (uint64_t)length >= g->r ? (uint64_t)length - g->r + 1 : 0;
    // With no length to aim at, four times: each grow copies the full ring,
    // so a ring that quadruples reaches the size a lagging body needs in
    // half the grows of one that doubles, and copies about a third of that
    // size where doubling copies about all of it.
    if (want <= g->cap)
        want = (uint64_t)g->cap * 4;
    else if (want > window)
        want = window;
    else
        want = (want + 4095) & ~(uint64_t)4095;
    return want > window ? window : (size_t)want;
}
