// The kernel's verbs for frame_batch (frame_batch.h): the broadcast is the
// unwaited shootdown IPI every free used to send, the free is
// free_memory_quiet, and the books are what /sys/memory/shootdown shows.

#include "memory/frame_batch.h"
#include "memory/allocator.h"

extern void mpSendInvTLB();  // smp_core.c — TLB-shootdown IPI to the other cores

frame_batch_books_t kFrameBatchBooks;

static void kernel_broadcast(void *ctx)
{
	(void)ctx;
	mpSendInvTLB();
}

static void kernel_free_quiet(void *ctx, uint64_t phys)
{
	(void)ctx;
	free_memory_quiet(phys);
}

const frame_batch_ops_t kFrameBatchOps = { kernel_broadcast, kernel_free_quiet, NULL, &kFrameBatchBooks };
