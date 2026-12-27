#ifndef FRAME_BATCH_H
#define FRAME_BATCH_H

// Releasing a task's frames a batch at a time (docs/design/pending/
// TLB_BATCH.md). Pure: no kernel headers. tools/test_frame_batch_host.sh
// steps it beside a model of the CPUs' translations.
//
// A caller ADDS a frame once no CPU can reach it through the task's tables:
// its entry cleared, or the tables unreachable because no CPU will load
// them again (a buried task).
// The batch releases its frames together: first one broadcast, which tells
// every other CPU to drop its translations, then each frame through
// `free_quiet`, which clears the frame's HHDM alias on this CPU alone and
// gives the frame back. So every frame was cleared from the task's tables
// before the broadcast and is released after it, as when each free sent its
// own. `end` releases what is held and then broadcasts once more if any
// frame was released since the last broadcast, which is what drops the
// other CPUs' HHDM translations of the last batch's frames. A region of k
// batches costs k + 1 broadcasts.
//
// The broadcast is not waited for, exactly as the one each free used to
// send was not: a sibling thread on another CPU may still reach a released
// frame until it takes the interrupt (DEBTS "A mapping released under a
// running task is invalidated on the calling CPU only").

#include <stdbool.h>
#include <stdint.h>

#define FRAME_BATCH_MOST 128   // 1 KiB of addresses, on the caller's stack

// The counts /sys/memory/shootdown shows for this side: since boot and
// since the last read.
typedef struct
{
	uint64_t broadcasts, frames, batches, most;
	uint64_t window_broadcasts, window_frames, window_batches, window_most;
} frame_batch_books_t;

typedef frame_batch_books_t frame_batch_counts_t;

typedef struct
{
	// Tell every other CPU to drop its translations. Not waited for.
	void (*broadcast)(void *ctx);
	// Give back one frame, clearing its HHDM alias on this CPU alone.
	void (*free_quiet)(void *ctx, uint64_t phys);
	void *ctx;
	frame_batch_books_t *books;
} frame_batch_ops_t;

typedef struct
{
	const frame_batch_ops_t *ops;
	uint32_t n;          // frames held, not yet released
	bool broadcast_owed; // a frame was released since the last broadcast
	uint64_t phys[FRAME_BATCH_MOST];
} frame_batch_t;

void frame_batch_begin(frame_batch_t *b, const frame_batch_ops_t *ops);

// A frame no CPU can reach through the task's tables any more: its entry
// ALREADY cleared, or the tables never loaded again. Releases the batch
// first when it is full.
void frame_batch_add(frame_batch_t *b, uint64_t phys);

// Releases the batch when it is full, so that the next add only stores: for
// a caller that adds under a lock it must not free under.
void frame_batch_make_room(frame_batch_t *b);

// Releases what is held, then the closing broadcast if a frame was released
// since the last one. Every begin is closed by an end.
void frame_batch_end(frame_batch_t *b);

// The counts; the read starts the window again.
void frame_batch_read(frame_batch_books_t *books, frame_batch_counts_t *out);

// The kernel's verbs and books (frame_batch_kernel.c).
extern const frame_batch_ops_t kFrameBatchOps;
extern frame_batch_books_t kFrameBatchBooks;

#endif
