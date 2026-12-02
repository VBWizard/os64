// wait_if.c — a wait returns with the interrupt state it was entered with,
// and what that costs (wait_if.h).

#include "wait_if.h"

#include "micros.h"
#include "serial_logging.h"
#include "smp.h"
#include "smp_core.h"
#include "spinlock.h"
#include "thread.h"
#include "CONFIG.h"

bool kWaitSti = false;

#define RFLAGS_IF 0x200ULL
// A stretch this long or longer is counted apart.
#define WAIT_IF_LONG_US 1000

static spinlock_t s_lock;
static wait_if_counts_t s_counts = {.boot = {0, -1}, .since = {0, -1}};
static bool s_kernel_off_logged;
static uint64_t s_deliberate;
thread_t *volatile kWaitIfDeliberate;

// The current thread, or NULL before this CPU has its storage (early boot)
// and for the idle placeholder. One GS-relative load once GS is known good,
// so a thread moved between two reads cannot be named for another.
static thread_t *self_or_null(void)
{
    if (try_get_core_local_storage() == NULL)
        return NULL;
    thread_t *t = current_thread();
    return t == NULL || t == NO_THREAD ? NULL : t;
}

// A page fault is being handled on this thread: the accounting's cause stack
// holds one (accounting_exception_enter pushes it for vector 14), or has
// overflowed, which only nesting does.
static bool in_fault(const thread_t *t)
{
    if (t->acctCauseOverflow != 0)
        return true;
    for (uint8_t i = 0; i < t->acctCauseDepth && i < ACCOUNTING_CAUSE_NESTING; i++)
        if (t->acctCauseStack[i] == ACCOUNTING_CAUSE_FAULT)
            return true;
    return false;
}

static void stretch_end(thread_t *t, int64_t syscall)
{
    uint64_t began = t->waitStretchUs;
    if (began == 0)
        return;
    t->waitStretchUs = 0;
    uint64_t now = micros_now();
    uint64_t us = now > began ? now - began : 0;
    uint64_t flags = spinlock_acquire_irqsave(&s_lock);
    s_counts.stretches++;
    if (us >= WAIT_IF_LONG_US)
        s_counts.long_stretches++;
    if (us > s_counts.boot.us)
        s_counts.boot = (wait_if_longest_t){us, syscall};
    if (us > s_counts.since.us)
        s_counts.since = (wait_if_longest_t){us, syscall};
    spinlock_release_irqrestore(&s_lock, flags);
}

uint64_t wait_if_enter(const void *ret)
{
    uint64_t flags;
    __asm__ volatile("pushfq\n\tpop %0" : "=r"(flags) :: "memory");
    thread_t *self = self_or_null();
    if (self != NULL)
        stretch_end(self, self->syscallNow);
    if (flags & RFLAGS_IF)
        return flags;
    // Entered with interrupts off. Each of these puts them back on its own
    // way out, or needs them no more; anything else is a kernel thread that
    // B would leave off. Two kinds need them no more. A dying thread
    // (`exiting`, from the start of its teardown): a death by an exception
    // or by a signal delivered at a syscall's exit tears down outside any
    // syscall, and its last breath halts. And a thread abandoning its
    // continuation (`execDontSaveRegisters`: sigreturn's resume of an
    // interrupted spin, which has left its syscall): the park never returns
    // here, and the context it resumes is crafted with the user's flags.
    uintptr_t rsp;
    __asm__ volatile("mov %0, rsp" : "=r"(rsp));
    if (self != NULL && (self->syscallNow >= 0 || in_fault(self) || self->exiting ||
                         self->execDontSaveRegisters))
        return flags;
    if (kernel_scratch_stack_owner(rsp) >= 0)   // call_in_kernel_context's body
        return flags;
    uint64_t lock = spinlock_acquire_irqsave(&s_lock);
    if (self != NULL && self == kWaitIfDeliberate)
    {
        s_deliberate++;
        spinlock_release_irqrestore(&s_lock, lock);
        return flags;
    }
    bool first = !s_kernel_off_logged;
    s_kernel_off_logged = true;
    s_counts.kernel_off++;
    spinlock_release_irqrestore(&s_lock, lock);
    if (first)
        printd(DEBUG_EXCEPTIONS, "wait_if: a kernel thread entered a wait with interrupts off "
               "(thread %lu, called from %p); under B nothing turns them back on\n",
               self != NULL ? self->threadID : 0UL, ret);
    return flags;
}

void wait_if_leave(uint64_t flags)
{
    if ((flags & RFLAGS_IF) || kWaitSti)
        __asm__ volatile("sti" ::: "memory");
    else
        __asm__ volatile("cli" ::: "memory");
    thread_t *self = self_or_null();
    if (self != NULL && self->syscallNow >= 0)
    {
        uint64_t now = micros_now();
        self->waitStretchUs = now != 0 ? now : 1;
    }
}

void wait_if_syscall_done(uint64_t syscall_number)
{
    thread_t *self = self_or_null();
    if (self != NULL)
        stretch_end(self, (int64_t)syscall_number);
}

void wait_if_read(wait_if_counts_t *out)
{
    uint64_t flags = spinlock_acquire_irqsave(&s_lock);
    *out = s_counts;
    out->waitsti = kWaitSti;
    s_counts.since = (wait_if_longest_t){0, -1};
    spinlock_release_irqrestore(&s_lock, flags);
}

uint64_t wait_if_kernel_off(void)
{
    uint64_t flags = spinlock_acquire_irqsave(&s_lock);
    uint64_t n = s_counts.kernel_off;
    spinlock_release_irqrestore(&s_lock, flags);
    return n;
}

uint64_t wait_if_deliberate(void)
{
    uint64_t flags = spinlock_acquire_irqsave(&s_lock);
    uint64_t n = s_deliberate;
    spinlock_release_irqrestore(&s_lock, flags);
    return n;
}
