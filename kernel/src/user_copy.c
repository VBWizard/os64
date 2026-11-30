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

void user_copy_refused(const struct task *walked, uint8_t door, uint8_t test, const void *addr, size_t length,
                       bool for_write, uintptr_t page, const uint64_t walk[4], uint8_t walked_entries,
                       uint8_t second)
{
    // The thread, its task and the CPU each in one load (smp_core.h): a
    // refusal is noted from a syscall that may have been moved between CPUs.
    thread_t *thread = current_thread();
    const task_t *owner = thread != NULL ? (const task_t *)thread->ownerTask : NULL;
    const task_t *task = walked != NULL ? walked : owner;
    user_refusal_t r = {
        .at_us = micros_now(), .cpu = current_cpu(),
        .task = task != NULL ? task->taskID : 0, .thread = thread != NULL ? thread->threadID : 0,
        .owner = owner != NULL ? owner->taskID : 0,
        .syscall = thread != NULL ? thread->syscallNow : -1,
        .door = door, .test = test, .second = second, .for_write = for_write,
        .addr = (uint64_t)(uintptr_t)addr, .length = length, .page = page, .walked = walked_entries,
    };
    for (int i = 0; i < USER_REFUSAL_NAME && task != NULL && task->exename[i] != '\0'; i++)
        r.name[i] = task->exename[i];
    for (int i = 0; i < 4 && walk != NULL && i < walked_entries; i++)
        r.walk[i] = walk[i];
    user_refusal_push(&s_refusals, &r);
}

void user_copy_moved_check(const struct task *task)
{
    if (task == NULL)
        return;
    // The old way, on purpose: the storage pointer, then its task. A move
    // between the two reads the task of the CPU the check left.
    core_local_storage_t *cls = get_core_local_storage();
    if (cls == NULL)
        return;
    const task_t *two_loads = cls->task;
    if (two_loads == (const task_t *)task)
        return;
    thread_t *thread = current_thread();
    __atomic_add_fetch(&s_counts.moved, 1, __ATOMIC_RELAXED);
    __atomic_add_fetch(&s_counts.moved_since_read, 1, __ATOMIC_RELAXED);
    __atomic_store_n(&s_counts.moved_task, ((const task_t *)task)->taskID, __ATOMIC_RELAXED);
    // Not two_loads->taskID: that task is another CPU's, and nothing keeps it
    // alive here. The CPU's storage is never freed, so its integers are safe.
    __atomic_store_n(&s_counts.moved_other_cpu, cls->cpu, __ATOMIC_RELAXED);
    __atomic_store_n(&s_counts.moved_other_thread, cls->threadID, __ATOMIC_RELAXED);
    __atomic_store_n(&s_counts.moved_syscall, thread != NULL ? thread->syscallNow : -1, __ATOMIC_RELAXED);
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
    out->moved = __atomic_load_n(&s_counts.moved, __ATOMIC_RELAXED);
    out->moved_since_read = __atomic_exchange_n(&s_counts.moved_since_read, 0, __ATOMIC_RELAXED);
    out->moved_task = __atomic_load_n(&s_counts.moved_task, __ATOMIC_RELAXED);
    out->moved_other_cpu = __atomic_load_n(&s_counts.moved_other_cpu, __ATOMIC_RELAXED);
    out->moved_other_thread = __atomic_load_n(&s_counts.moved_other_thread, __ATOMIC_RELAXED);
    out->moved_syscall = __atomic_load_n(&s_counts.moved_syscall, __ATOMIC_RELAXED);
}
