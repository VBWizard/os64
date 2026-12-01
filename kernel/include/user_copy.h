#ifndef USER_COPY_H
#define USER_COPY_H

// The copies that touch user memory by its user address, and the only ones
// that may (USER_COPY.md). Each answers 0 when every byte was copied, else
// the bytes not copied, counting an 8-byte step the fault interrupted as
// not copied at all: a page the fault handler cannot give the copy (a
// sibling took it away after the check, user_range_accessible, or it could
// not be read in) faults inside the copy, and the fault resumes at the
// copy's failure exit instead of panicking (copy_fault.h). The check
// stays the gate: give these only a range it has just passed.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "copy_fault.h"
#include "exception_report.h"   // exception_context_t

struct task;

size_t user_copy_in(void *kernel_dst, const void *user_src, size_t n);
size_t user_copy_out(void *user_dst, const void *kernel_src, size_t n);

// user_copy.S's resume table, read by the page-fault handler; its entries
// run from kCopyResumeTable up to kCopyResumeTableEnd.
extern const copy_resume_t kCopyResumeTable[];
extern const copy_resume_t kCopyResumeTableEnd[];

// Recoveries taken since boot, machine-wide (/sys/memory/usercopy), with the
// last one's task and faulting address; and since the file was last read
// (the read starts that count again). A task's own count is
// task->copyRecoveries (/proc status).
//
// THE MOVED-MID-CHECK TRIPWIRE: the check takes its task from the running
// thread, read in one load (smp_core.h current_thread), and also reads it the
// old way, the storage pointer and then its `task`, two loads a migration can
// fall between. A difference is a check that would have walked another task's
// tables: counted, with the last one's task, the CPU the two loads read and
// the thread that CPU's storage named when the miss was counted (integers
// from storage that is never freed: the task the two loads named may be
// exiting, and nothing holds it), and the call it was in.
typedef struct {
    uint64_t total, since_read;
    uint64_t last_task, last_cr2;
    uint64_t moved, moved_since_read;
    uint64_t moved_task, moved_other_cpu, moved_other_thread;
    int64_t moved_syscall;
} user_copy_counts_t;
void user_copy_counts_read(user_copy_counts_t *out);

// THE CHECK'S REFUSALS (syscall.c's user_range_accessible and the NULL
// refusals before it), kept in a fixed ring of the last ones
// (user_refusal.h): one is noted with the task whose tables the check
// walked (`walked`; NULL for a refusal before any walk, which then names the
// thread's own), the running thread, its own task and syscall, and the
// clock, from any syscall, with no lock and no log line. The read copies
// the ring, most recent first, into `out` (at most `cap`) and gives the
// counts.
void user_copy_refused(const struct task *walked, uint8_t door, uint8_t test, const void *addr, size_t length,
                       bool for_write, uintptr_t page, const uint64_t walk[4], uint8_t walked_entries,
                       uint8_t second);
size_t user_copy_refusals_read(void *out, size_t cap, uint64_t *total, uint64_t *since_read, uint64_t *dropped);

// Called by the page-fault handler on a ring-0 fault it would otherwise
// panic on: true, with the fault's own frame `ctx` resuming at the copy's
// failure exit and the recovery counted, when copy_fault_resume says so.
// False with a NULL frame (the old exception path), and for any fault not
// a user copy's.
// The tripwire above, for the check of a range on behalf of `task` (the
// running thread's own). Any context the check runs in; no lock.
void user_copy_moved_check(const struct task *task);

bool user_copy_recover(exception_context_t *ctx, struct task *task, uint64_t cr2,
                       uint64_t error_code, uint64_t rip);

#endif
