#include "memory/frame_batch.h"
#include "memory/allocator.h"
#include "memory/paging.h"
#include "printd.h"
#include "CONFIG.h"

// A region released through the batch with the kernel's own verbs
// (frame_batch.h, TLB_BATCH.md § 7), on books of the test's own so the
// machine's other releases do not move the numbers:
//
//   1. 300 frames cost 3 batches and 4 broadcasts, not one broadcast a page;
//   2. every frame is still HHDM-mapped when its batch releases it (it was
//      the region's until then), and its batch's broadcast was sent first;
//   3. an add made after make_room releases nothing, as a caller adding
//      under a lock needs;
//   4. the frame table's audit is clean after the region.

#define FB_FRAMES 300

static frame_batch_books_t s_books;
static uint64_t s_broadcasts, s_released, s_late, s_unmapped;
static uint64_t s_added_at[FB_FRAMES];
static uint64_t s_phys[FB_FRAMES];

static void fb_broadcast(void *ctx)
{
	s_broadcasts++;
	kFrameBatchOps.broadcast(ctx);
}

static void fb_free_quiet(void *ctx, uint64_t phys)
{
	for (int i = 0; i < FB_FRAMES; i++)
		if (s_phys[i] == phys)
		{
			if (s_broadcasts <= s_added_at[i])
				s_late++;
			uintptr_t got = paging_walk_paging_table((pt_entry_t *)kKernelPML4v, phys | kHHDMOffset);
			if (got == 0 || got == 0xbadbadba)
				s_unmapped++;
		}
	s_released++;
	kFrameBatchOps.free_quiet(ctx, phys);
}

static bool fb_fail(const char *what, uint64_t got)
{
	printd(DEBUG_TESTS, "\tFAIL: test_frame_batch - %s (got %lu)\n", what, got);
	return false;
}

bool test_frame_batch(void)
{
	frame_batch_ops_t ops = kFrameBatchOps;
	ops.broadcast = fb_broadcast;
	ops.free_quiet = fb_free_quiet;
	ops.books = &s_books;
	s_broadcasts = s_released = s_late = s_unmapped = 0;

	frame_batch_t batch;
	frame_batch_begin(&batch, &ops);
	uint64_t add_released = 0;
	for (int i = 0; i < FB_FRAMES; i++)
	{
		s_phys[i] = allocate_memory_aligned(PAGE_SIZE);
		s_added_at[i] = s_broadcasts;
		if (i % 2 == 0)
		{
			frame_batch_make_room(&batch);
			uint64_t before = s_released;
			s_added_at[i] = s_broadcasts;
			frame_batch_add(&batch, s_phys[i]);
			add_released += s_released - before;
		}
		else
			frame_batch_add(&batch, s_phys[i]);
	}
	frame_batch_end(&batch);

	frame_batch_counts_t c;
	frame_batch_read(&s_books, &c);
	uint64_t batches = (FB_FRAMES + FRAME_BATCH_MOST - 1) / FRAME_BATCH_MOST;
	if (s_released != FB_FRAMES)
		return fb_fail("frames released", s_released);
	if (c.frames != FB_FRAMES || c.batches != batches)
		return fb_fail("batches the books count", c.batches);
	if (s_broadcasts != batches + 1 || c.broadcasts != batches + 1)
		return fb_fail("broadcasts for 300 frames", s_broadcasts);
	if (c.most != FRAME_BATCH_MOST)
		return fb_fail("the largest batch", c.most);
	if (s_late != 0)
		return fb_fail("frames released before their batch's broadcast", s_late);
	if (s_unmapped != 0)
		return fb_fail("frames already HHDM-unmapped when released", s_unmapped);
	if (add_released != 0)
		return fb_fail("frames an add after make_room released", add_released);
	uint64_t where = 0;
	const char *why = allocator_audit(&where);
	if (why != NULL)
	{
		printd(DEBUG_TESTS, "\ttest_frame_batch: audit after: %s at %lu\n", why, where);
		return fb_fail("frame table audit after the region", where);
	}
	printd(DEBUG_TESTS, "\ttest_frame_batch: %lu frames in %lu batches, %lu broadcasts\n", c.frames, c.batches,
	       s_broadcasts);
	return true;
}
