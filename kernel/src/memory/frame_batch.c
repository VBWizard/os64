// Releasing a task's frames a batch at a time (frame_batch.h). Pure. A batch
// lives on one caller's stack and is used by that caller alone; the books are
// shared by every CPU, so they are reached atomically.

#include <stddef.h>

#include "memory/frame_batch.h"

// Raise the most at `at` to `value` if `value` is larger.
static void raise_to(uint64_t *at, uint64_t value)
{
	uint64_t now = __atomic_load_n(at, __ATOMIC_RELAXED);
	while (value > now)
		if (__atomic_compare_exchange_n(at, &now, value, true, __ATOMIC_RELAXED, __ATOMIC_RELAXED))
			return;
}

static void count(uint64_t *total, uint64_t *window, uint64_t by)
{
	__atomic_add_fetch(total, by, __ATOMIC_RELAXED);
	__atomic_add_fetch(window, by, __ATOMIC_RELAXED);
}

static void broadcast(frame_batch_t *b)
{
	b->ops->broadcast(b->ops->ctx);
	b->broadcast_owed = false;
	if (b->ops->books != NULL)
		count(&b->ops->books->broadcasts, &b->ops->books->window_broadcasts, 1);
}

// One broadcast, then every held frame. The broadcast also closes the
// previous batch's HHDM entries on the other CPUs.
static void release(frame_batch_t *b)
{
	uint32_t n = b->n;
	broadcast(b);
	for (uint32_t i = 0; i < n; i++)
		b->ops->free_quiet(b->ops->ctx, b->phys[i]);
	b->n = 0;
	b->broadcast_owed = true;
	frame_batch_books_t *books = b->ops->books;
	if (books != NULL)
	{
		count(&books->frames, &books->window_frames, n);
		count(&books->batches, &books->window_batches, 1);
		raise_to(&books->most, n);
		raise_to(&books->window_most, n);
	}
}

void frame_batch_begin(frame_batch_t *b, const frame_batch_ops_t *ops)
{
	b->ops = ops;
	b->n = 0;
	b->broadcast_owed = false;
}

void frame_batch_add(frame_batch_t *b, uint64_t phys)
{
	if (b->n == FRAME_BATCH_MOST)
		release(b);
	b->phys[b->n++] = phys;
}

void frame_batch_make_room(frame_batch_t *b)
{
	if (b->n == FRAME_BATCH_MOST)
		release(b);
}

void frame_batch_end(frame_batch_t *b)
{
	if (b->n != 0)
		release(b);
	if (b->broadcast_owed)
		broadcast(b);
}

// A batch released during the read may land in either window; it is never
// lost from the totals.
void frame_batch_read(frame_batch_books_t *books, frame_batch_counts_t *out)
{
	out->broadcasts = __atomic_load_n(&books->broadcasts, __ATOMIC_RELAXED);
	out->frames = __atomic_load_n(&books->frames, __ATOMIC_RELAXED);
	out->batches = __atomic_load_n(&books->batches, __ATOMIC_RELAXED);
	out->most = __atomic_load_n(&books->most, __ATOMIC_RELAXED);
	out->window_broadcasts = __atomic_exchange_n(&books->window_broadcasts, 0, __ATOMIC_RELAXED);
	out->window_frames = __atomic_exchange_n(&books->window_frames, 0, __ATOMIC_RELAXED);
	out->window_batches = __atomic_exchange_n(&books->window_batches, 0, __ATOMIC_RELAXED);
	out->window_most = __atomic_exchange_n(&books->window_most, 0, __ATOMIC_RELAXED);
}
