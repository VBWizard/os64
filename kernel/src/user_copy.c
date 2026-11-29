// user_copy.c — a user copy's fault resumed at its failure exit, and the
// count of those (user_copy.h; USER_COPY.md). The copies themselves are
// user_copy.S; the rule for which faults recover is copy_fault.c.

#include "user_copy.h"

#include "micros.h"
#include "smp.h"            // core_local_storage_t
#include "smp_core.h"       // get_core_local_storage
#include "task.h"
#include "thread.h"
#include "user_refusal.h"
#include "CONFIG.h"
#include "memory/paging.h"   // USER_CANONICAL_MAX
#include "serial_logging.h"

// user_copy.S lays the table out by hand.
_Static_assert(sizeof(copy_resume_t) == 24, "user_copy.S writes 24-byte resume entries");

// Machine-wide, written only by the page-fault handler and read by
// /sys/memory/usercopy, each with relaxed atomics: a count, not a lock.
static user_copy_counts_t s_counts;

bool user_copy_recover(exception_context_t *ctx, struct task *task, uint64_t cr2,
                       uint64_t error_code, uint64_t rip)
{
    if (ctx == NULL || task == NULL)
        return false;
    uint64_t resume = copy_fault_resume(rip, cr2, error_code, ctx->rsi, ctx->rdi,
                                        PAGE_SIZE, USER_CANONICAL_MAX,
                                        kCopyResumeTable,
                                        (uint64_t)(kCopyResumeTableEnd - kCopyResumeTable));
    if (resume == 0)
        return false;
    ctx->rip = resume;
    __atomic_add_fetch(&task->copyRecoveries, 1, __ATOMIC_RELAXED);
    __atomic_add_fetch(&s_counts.total, 1, __ATOMIC_RELAXED);
    __atomic_add_fetch(&s_counts.since_read, 1, __ATOMIC_RELAXED);
    __atomic_store_n(&s_counts.last_task, task->taskID, __ATOMIC_RELAXED);
    __atomic_store_n(&s_counts.last_cr2, cr2, __ATOMIC_RELAXED);
    printd(DEBUG_DEMAND_PAGING, "user copy: %s (task %lu) faulted at 0x%016lx after its check; the call answers "
           "not copied\n", task->exename, task->taskID, cr2);
    return true;
}

// The check's refusals: a ring in the kernel's image, so writing one maps,
// allocates and locks nothing, from any context the check runs in.
static user_refusal_ring_t s_refusals;

void user_copy_refused(uint8_t door, uint8_t test, const void *addr, size_t length, bool for_write, uintptr_t page,
                       const uint64_t walk[4], uint8_t walked, uint8_t second)
{
    core_local_storage_t *cls = get_core_local_storage();
    task_t *task = cls != NULL ? cls->task : NULL;
    thread_t *thread = cls != NULL ? cls->currentThread : NULL;
    user_refusal_t r = {
        .at_us = micros_now(), .cpu = cls != NULL ? cls->cpu : 0,
        .task = task != NULL ? task->taskID : 0, .thread = thread != NULL ? thread->threadID : 0,
        .owner = thread != NULL && thread->ownerTask != NULL ? ((task_t *)thread->ownerTask)->taskID
                 : task != NULL                              ? task->taskID
                                                             : 0,
        .syscall = thread != NULL ? thread->syscallNow : -1,
        .door = door, .test = test, .second = second, .for_write = for_write,
        .addr = (uint64_t)(uintptr_t)addr, .length = length, .page = page, .walked = walked,
    };
    for (int i = 0; i < USER_REFUSAL_NAME && task != NULL && task->exename[i] != '\0'; i++)
        r.name[i] = task->exename[i];
    for (int i = 0; i < 4 && walk != NULL && i < walked; i++)
        r.walk[i] = walk[i];
    user_refusal_push(&s_refusals, &r);
}

size_t user_copy_refusals_read(void *out, size_t cap, uint64_t *total, uint64_t *since_read, uint64_t *dropped)
{
    user_refusal_counts(&s_refusals, total, since_read, dropped);
    return user_refusal_snapshot(&s_refusals, (user_refusal_t *)out, cap);
}

void user_copy_counts_read(user_copy_counts_t *out)
{
    out->total = __atomic_load_n(&s_counts.total, __ATOMIC_RELAXED);
    out->since_read = __atomic_exchange_n(&s_counts.since_read, 0, __ATOMIC_RELAXED);
    out->last_task = __atomic_load_n(&s_counts.last_task, __ATOMIC_RELAXED);
    out->last_cr2 = __atomic_load_n(&s_counts.last_cr2, __ATOMIC_RELAXED);
}
