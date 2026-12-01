#ifndef WAIT_IF_H
#define WAIT_IF_H

// wait_if — A WAIT RETURNS WITH THE INTERRUPT STATE IT WAS ENTERED WITH.
//
// A wait turns interrupts on while it waits, as it must: the pass that parks
// it, or the tick its spin watches, arrives by interrupt. What it gives back
// is the caller's own state. A syscall body enters with IF=0 (SFMASK) and so
// runs its whole length, head and tail, with interrupts off: nothing can
// preempt or move it except its own waits, and a per-CPU value read after a
// wait names the CPU it is running on. A daemon enters with IF=1 and gets
// IF=1 back, as before. The doors that wait (scheduler_trigger, wait,
// waitTicks, the shared-object page spin) each bracket their waiting with
// wait_if_enter and wait_if_leave.
//
// WAITSTI on the kernel command line keeps the old behaviour for a boot:
// every wait returns with interrupts on, so one install can be measured both
// ways. Like every token it does not travel to the P5; it is added at the
// Limine menu.
//
// /sys/cpu/waits (sysfs.c) reports what this costs and one tripwire:
//   - a syscall's STRETCH runs from a wait's return to the next wait's entry
//     or the syscall's end, whichever comes first, and is timed with
//     micros_now(). Under B a stretch runs with interrupts off, which is the
//     cost; under WAITSTI the same stretch is timed with them on, to compare.
//     The longest since boot and since the last read, each with the syscall
//     that set it, how many, and how many of 1 ms or more.
//   - KERNEL THREADS ENTERING A WAIT WITH INTERRUPTS OFF: a wait entered with
//     IF=0 outside a syscall, a page fault and call_in_kernel_context, each
//     of which puts IF back on its own way out (sysret, iretq, popfq), by a
//     thread that is not dying (whose last breath halts) and not abandoning
//     its continuation (sigreturn's resume, whose park never returns). A
//     kernel thread has no such door, so under B it would stay off for good.
//     Zero is the expected number; the first is logged under
//     DEBUG_EXCEPTIONS with its return address.

#include <stdbool.h>
#include <stdint.h>

typedef struct s_thread thread_t;

// Set by the WAITSTI token (kernel_commandline.c).
extern bool kWaitSti;

// The caller's RFLAGS, read at a wait's entry: wait_if_leave puts its IF
// back. It also ends the current thread's stretch and counts the tripwire.
// `ret` is the return address of the wait's own caller, for the log.
uint64_t wait_if_enter(const void *ret);

// The end of a wait: interrupts as `flags` had them (on always, under
// WAITSTI), and the current thread's next stretch begins if it is in a
// syscall. Called with interrupts in any state.
void wait_if_leave(uint64_t flags);

// The dispatcher, as the handler returns: ends the current thread's stretch,
// charging it to `syscall_number`.
void wait_if_syscall_done(uint64_t syscall_number);

typedef struct {
    uint64_t us;            // the stretch, microseconds
    int64_t syscall;        // the syscall it ended in, -1 for none yet
} wait_if_longest_t;

typedef struct {
    uint64_t stretches;     // every stretch ended
    uint64_t long_stretches;// of them, 1 ms or more
    wait_if_longest_t boot; // the longest since boot
    wait_if_longest_t since;// the longest since the last read
    uint64_t kernel_off;    // the tripwire
    bool waitsti;           // this boot's mode
} wait_if_counts_t;

// The counts; `since` starts again at each read.
void wait_if_read(wait_if_counts_t *out);

// The tripwire's count alone, for test_wait_if.
uint64_t wait_if_kernel_off(void);

// test_wait_if's own deliberate interrupts-off waits: while this names the
// running thread, a wait the tripwire would count is counted here instead,
// and nothing is logged, so the boot's count stays the machine's.
extern thread_t *volatile kWaitIfDeliberate;
uint64_t wait_if_deliberate(void);

#endif // WAIT_IF_H
