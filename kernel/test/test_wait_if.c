#include "wait_if.h"
#include "scheduler.h"
#include "smp_core.h"
#include "thread.h"
#include "time.h"
#include "printd.h"
#include "CONFIG.h"

// A wait returns with the interrupt state it was entered with (wait_if.h),
// from a kernel thread, each door both ways:
//
//   1. a park (scheduler_trigger) entered with interrupts off comes back
//      with them off, and one entered with them on comes back on;
//   2. waitTicks and wait the same;
//   3. a nap entered with them off PARKS (the thread is loaded again after
//      it; it is not a spin), and comes back with them off;
//   4. with kWaitSti set, as the WAITSTI token sets it, a park entered with
//      them off comes back with them on, which is the token's whole effect;
//   5. each interrupts-off entry above is one the tripwire sees (a kernel
//      thread, in no syscall, fault or call_in_kernel_context body). They
//      are counted apart, as deliberate, and the boot's own count does not
//      move.
//
// On a WAITSTI boot every wait comes back on, and 1 to 3 expect that.

#define RFLAGS_IF 0x200ULL

static uint64_t rflags(void)
{
	uint64_t flags;
	__asm__ volatile("pushfq\n\tpop %0" : "=r"(flags) :: "memory");
	return flags;
}

static bool failed(const char *what, uint64_t got)
{
	__asm__ volatile("sti" ::: "memory");
	kWaitIfDeliberate = NULL;
	printd(DEBUG_TESTS, "\tFAIL: test_wait_if - %s (got %lu)\n", what, got);
	return false;
}

// Interrupts as an off-entered wait should give them back.
static uint64_t off_back(void)
{
	return kWaitSti ? RFLAGS_IF : 0;
}

bool test_wait_if(void)
{
	thread_t *self = current_thread();
	uint64_t kernel_off = wait_if_kernel_off();
	uint64_t deliberate = wait_if_deliberate();
	kWaitIfDeliberate = self;

	// 1. A park, off then on.
	__asm__ volatile("cli" ::: "memory");
	scheduler_trigger(NULL);
	uint64_t got = rflags() & RFLAGS_IF;
	__asm__ volatile("sti" ::: "memory");
	if (got != off_back())
		return failed("a park entered with interrupts off came back with IF", got);
	scheduler_trigger(NULL);
	got = rflags() & RFLAGS_IF;
	if (got != RFLAGS_IF)
		return failed("a park entered with interrupts on came back with IF", got);

	// 2. waitTicks and wait, off.
	__asm__ volatile("cli" ::: "memory");
	waitTicks(1);
	got = rflags() & RFLAGS_IF;
	__asm__ volatile("sti" ::: "memory");
	if (got != off_back())
		return failed("waitTicks entered with interrupts off came back with IF", got);
	__asm__ volatile("cli" ::: "memory");
	wait(10);
	got = rflags() & RFLAGS_IF;
	__asm__ volatile("sti" ::: "memory");
	if (got != off_back())
		return failed("wait entered with interrupts off came back with IF", got);

	// 3. A nap, off: it parks (loaded again after it), and comes back off.
	uint64_t loads = self->timesLoaded;
	__asm__ volatile("cli" ::: "memory");
	nap(20);
	got = rflags() & RFLAGS_IF;
	__asm__ volatile("sti" ::: "memory");
	if (got != off_back())
		return failed("a nap entered with interrupts off came back with IF", got);
	if (self->timesLoaded == loads)
		return failed("a nap entered with interrupts off did not park (times loaded)", self->timesLoaded);

	// 4. The token's path, for this one park.
	bool token = kWaitSti;
	kWaitSti = true;
	__asm__ volatile("cli" ::: "memory");
	scheduler_trigger(NULL);
	got = rflags() & RFLAGS_IF;
	__asm__ volatile("sti" ::: "memory");
	kWaitSti = token;
	if (got != RFLAGS_IF)
		return failed("with WAITSTI a park entered with interrupts off came back with IF", got);

	// 5. Five interrupts-off entries: the park in 1, waitTicks, wait (whose
	//    waitTicks is the one entry), the nap's park, and the park in 4.
	kWaitIfDeliberate = NULL;
	uint64_t seen = wait_if_deliberate() - deliberate;
	if (seen != 5)
		return failed("the tripwire saw this many deliberate interrupts-off waits, not 5", seen);
	if (wait_if_kernel_off() != kernel_off)
		return failed("the boot's tripwire count moved during the test to", wait_if_kernel_off());

	printd(DEBUG_TESTS, "\ttest_wait_if: each wait gave back the state it was entered with (%s boot)\n",
	       kWaitSti ? "a WAITSTI" : "a B");
	return true;
}
