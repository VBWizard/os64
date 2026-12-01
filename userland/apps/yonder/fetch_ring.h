#ifndef YONDER_FETCH_RING_H
#define YONDER_FETCH_RING_H

// fetch_ring.h — a byte ring's arithmetic, for the fetch pipe (fetch_pipe.c,
// docs: kit FETCH_RING_DESIGN_STATE.md). Pure: no buffer, no lock, no
// allocation, so tools/test_fetch_ring_host.sh drives it against a model.
//
// Bytes are counted, never wrapped: `r` is how many the reader has taken
// and `w` how many the writer has put, ever. A byte at count i lives at
// i mod cap, so a span stays where it is for as long as the buffer does,
// and a grow (a bigger buffer) moves bytes to their places at the new cap
// without the counts changing. Spans are contiguous: one ends at the
// buffer's end or at the other side's place, whichever is first.

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint64_t r, w;      // bytes taken by the reader, put by the writer
    size_t cap;         // the buffer's size; 0 before it has one
} yonder_fetch_ring_t;

// Bytes put and not yet taken.
size_t yonder_fetch_ring_unread(const yonder_fetch_ring_t *g);
// The writer's span of free space: its length, and its offset in `*at`.
size_t yonder_fetch_ring_free_span(const yonder_fetch_ring_t *g, size_t *at);
// The writer put `n` bytes into its span.
void yonder_fetch_ring_put(yonder_fetch_ring_t *g, size_t n);
// The reader's span of unread bytes, at most `max`: its length, and its
// offset in `*at`.
size_t yonder_fetch_ring_unread_span(const yonder_fetch_ring_t *g, size_t max, size_t *at);
// The reader took `n` bytes from the front.
void yonder_fetch_ring_take(yonder_fetch_ring_t *g, size_t n);

// A grow: the bytes counted from `from` up to `w` copied from the buffer
// at `cap` to their places in one of `new_cap`, as at most three moves
// (the source may wrap, and so may the destination). Returns how many.
typedef struct {
    size_t from, to, len;   // offsets in the old and the new buffer
} yonder_fetch_ring_move_t;
int yonder_fetch_ring_grow_plan(const yonder_fetch_ring_t *g, uint64_t from, size_t new_cap,
                                yonder_fetch_ring_move_t out[3]);

// The size a full ring grows to, at most `window`. With the body's length
// (`length`, -1 for none) it is the room for all of the body the reader
// has not taken and one byte more, length - r + 1 rounded up to 4 KiB:
// what is unread AND what is still to arrive, so the ring is never full
// again and grows once, and the byte is room for the read that finds the
// body's end. The count is `r`, not `w`: the unread bytes stay in the
// ring alongside what is coming. When that is no more than the ring
// already holds (a length the body outran, or none), it is four times the
// ring, held to the window like the rest.
size_t yonder_fetch_ring_grow_size(const yonder_fetch_ring_t *g, int64_t length, size_t window);

#endif
