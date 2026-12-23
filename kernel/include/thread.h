#ifndef THREAD_H
#define THREAD_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "signals.h"
#include "fpu.h"
#include "reaplist.h"
#include "os64/thread_name.h"

#define THREAD_STACK_GUARD_PAGE_COUNT	4			//Number of pages of unmapped memory assigned to each side of a stack as a guard

#define MAX_THREADS (1024 * 1024 - 1)
#define RESERVED_THREADS 32

// Syscalls 0..127 have individual accounting rows; higher numbers, including
// rejected ones, share row 128 so a new ABI number remains visible.
#define ACCOUNTING_SYSCALL_OVERFLOW 128
#define ACCOUNTING_SYSCALL_ROWS 129
#define ACCOUNTING_CAUSE_NESTING 16

typedef enum {
	ACCOUNTING_CAUSE_FAULT = 1,
	ACCOUNTING_CAUSE_INTERRUPT = 2,
} accounting_nested_cause_t;

#define THREAD_USER_STACK_VIRTUAL_START 0x1000
#define THREAD_USER_STACK_SIZE  0x100000	//1MB user stack: every thread's, unless a program asks more
// The most a program may ask for one thread's stack: its main thread's
// PT_GNU_STACK size (SCRIPT_STACK.md § 4), from THREAD_USER_STACK_SIZE up to
// this, is kept and any other gets the default; a spawned thread's size
// (the `thread` syscall's fifth argument, WORKERS.md § The thread's stack)
// past this is refused. The stack is physical and contiguous, so the cap
// keeps one thread from asking for the machine.
#define THREAD_USER_STACK_MAX   0x1000000	//16MB
#define THREAD_USER_STACK_INITIAL_VIRT_ADDRESS THREAD_USER_STACK_VIRTUAL_START + THREAD_USER_STACK_SIZE - 8

#define THREAD_KERNEL_STACK_VIRTUAL_START 0x20000
// MUST be a page multiple: the stack TOP (base + size) seeds RSP0/regs.RSP,
// and an odd size makes every kernel RSP in the OS odd.  That interacts
// fatally with the CPU's 16-byte RSP alignment on interrupt delivery — up to
// 15 bytes of live stack silently vanish per preemption.  (This was 0xFFFF,
// "64k" minus one byte; found during ring-3 bring-up as byte-SHIFTED values
// popping off resumed stacks.)
#define THREAD_KERNEL_STACK_SIZE  0x10000	//64k kernel stack
#define THREAD_KERNEL_STACK_INITIAL_VIRT_ADDRESS THREAD_KERNEL_STACK_VIRTUAL_START + THREAD_KERNEL_STACK_SIZE - 8

#define THREAD_VIRTUAL_STRUCT_ADDRESS 0xF0000000
#define NO_THREAD (void*)0xFFFFFFFFFFFFFFFF
#define THREAD_NO_AFFINITY UINT64_C(0xFFFFFFFFFFFFFFFF)

typedef enum
{
    THREAD_STATE_NONE = 0,
    THREAD_STATE_RUNNING = 1,
    THREAD_STATE_RUNNABLE = 2,
    THREAD_STATE_STOPPED = 3,
    THREAD_STATE_USLEEP = 4,
    THREAD_STATE_ISLEEP = 5,
    THREAD_STATE_ZOMBIE = 0xFF
} eThreadState;

typedef struct
{
	uint64_t R15, R14, R13, R12, R11, R10, R9, R8;
	uint64_t RDI, RSI, RBP, RDX, RCX, RBX, RAX;
	uint64_t RIP, CS, DS, ES, FS, GS, RFLAGS, RSP, SS, CR3;
	uintptr_t* userCR3;
	uint64_t SS0, RSP0;
	void *prev, *next;
} thread_context_t;

typedef struct s_thread
{
	uint64_t threadID;
	uint64_t pinnedCPU;   // the CPU number it may run on, or THREAD_NO_AFFINITY
	// The syscall this thread is inside, set by the dispatcher around the
	// handler; -1 from birth, between calls, and from the moment a handler
	// that never returns through the dispatcher abandons its continuation
	// (sigreturn's resume of an interrupted spin). A refused user copy
	// records it (/sys/memory/usercopy), and wait_if.h reads it as "in a
	// syscall".
	int64_t syscallNow;
	// When this thread's current stretch began (wait_if.h): the return from
	// its last wait inside a syscall, micros_now(); 0 when none is open.
	uint64_t waitStretchUs;
	// THE TWO HALVES OF DYING (split 2026-08-09; they were one flag, and the
	// seam cost a day). `exited` means RETIRED — nothing left to run, the
	// scheduler may file this thread under ZOMBIE and never wake it again.
	// `exiting` means ON ITS WAY OUT — still executing the teardown, must NOT
	// be redirected down the exit trampoline a second time, and must NOT be
	// zombied yet.
	//
	// One flag served both meanings until threads arrived (2026-08-02), and
	// before that they WERE the same event: one thread per task, so
	// thread-death and task-death happened together. The threads slice split
	// the event in two and left the flag whole, which opened a window in
	// task_exit_finish — see the long note there. Setting `exited` early is
	// the bug; it tells the scheduler "safe to zombie" while the thread still
	// has the entire task teardown ahead of it.
	volatile bool exited;
	volatile bool exiting;
	bool idleThread, execDontSaveRegisters;
	// A doorbell answered for this thread this pass: the pick takes it over
	// aging, once, and the dispatch clears it (doorbell.h). Not a priority.
	bool expedite;
	// A wake that found this thread registered as a waiter but not yet
	// parked (scheduler_wake_or_owe): the requeue that would park it in
	// ISLEEP makes it RUNNABLE instead, and the wait voids it at the top of
	// each pass. Read and written only under the scheduler queue lock
	// (WAKE_OWED.md).
	bool wakeOwed;
	volatile uint64_t retVal;
	thread_context_t regs;
	// The x87/MMX/SSE(/AVX) register file belongs to the thread just as regs does.
	// The scheduler saves it before another thread runs, and signal frames
	// snapshot it before a handler is allowed to use floating-point code.
	fpu_state_t fpuState;
	uintptr_t* pml4;
	eThreadState threadState;
	uint64_t totalRunTicks, ticksSinceLastInterrupted, prioritizedTicksInRunnable;
	uint64_t lastRunStartTicks, lastRunEndTicks, totalRunningTicks;
	// The two stacks (task.c § Stacks): V is the lowest usable byte in the
	// task's address space, P the physical address behind it (one frame run
	// per stack, guards excluded), Size the usable bytes. V is 0 once the
	// stack is released (the reap stores it first) and for a stack never
	// made (a kernel thread's ring-3 one); readers that race the reap load
	// V once.
	uintptr_t esp0BaseV, esp0BaseP, esp0Size, esp3BaseV, esp3BaseP, esp3Size;
	void* ownerTask;
	struct s_thread *forkedThread;
	// prev/next belong to the SCHEDULER's queues — a thread is on exactly
	// one of them at a time, and those links are rewritten every time it
	// moves. They are NOT a list of a task's threads.
	struct s_thread *prev, *next;
	// ...which is what this is (2026-08-02, os64's first ring-3 threads).
	// task->threads heads a chain of every thread the task owns, linked
	// through taskNext, so a task can have more than one without fighting
	// the run queues for the same two pointers. NULL-terminated; the first
	// thread (the one task_create builds) is always the head.
	struct s_thread *taskNext;
	signals_t signals;
	// Where syscall_Enter's 40-byte return frame sits on THIS THREAD's kernel
	// stack, for the duration of one in-flight syscall: [0]=user RFLAGS,
	// [8]=user RIP, [16]=user RSP — the three values sysretq is rebuilt from.
	// Signal delivery (SIGNALS.md §5) runs a handler by rewriting [8] and
	// [16]; sigreturn puts them back. Stored by syscall.S at entry, zeroed by
	// it on the way out, so a checkpoint reached from anywhere OTHER than a
	// syscall cannot mistake a stale frame for a live one.
	//
	// PER-THREAD, NOT PER-CORE, and it lived one day in core_local_storage
	// before review moved it here (2026-08-24). The frame is on the thread's
	// kernel stack, and a blocking syscall PARKS with the frame live: the
	// per-core slot then held a parked thread's frame while other threads ran,
	// and a woken sleeper reaching the dispatcher exit on such a core would
	// have delivered its signal into the PARKED stranger's saved return —
	// rewriting where an innocent program resumes. The same disease as the
	// cls->task staleness this arc already fixed (scheduler_load_thread):
	// per-core storage describing a per-thread fact. gs:[currentThread] always
	// names the running thread, so syscall.S reaches this in two instructions
	// and the pointer travels with the thread wherever it parks or migrates.
	uint64_t syscall_return_frame;
	// Per-thread syscall I/O bounce block, lazily kmalloc'd by syscall.c on the
	// thread's first read()/write() and REUSED for every one after (it used to
	// be kmalloc'd/kfree'd per call — with a no-freelist allocator that was a
	// page allocation, a 4KB zero, and a TLB-shootdown IPI per call; top
	// measured it in whole seconds). Per-THREAD, not per-core: console/pipe
	// reads BLOCK while holding the buffer, and a sleeping thread's scratch
	// must not be handed to whoever runs next on the core. Opaque here — the
	// layout ([params][data]) is syscall.c's business (syscall_io_scratch()).
	// Freed with the thread's stacks: by the reap for a thread that ended by
	// thread_exit, else by task_destroy. FUTURE FORK WARNING: if fork ever copies
	// thread_t wholesale, NULL this in the child or two threads will share
	// one bounce buffer.
	void *syscallIOScratch;
	// Its place among the stacks to release (reaplist.h; THREAD_STACKS.md
	// § The reap). syscall_thread_exit sets reapOnExit; the pass that files
	// the thread ZOMBIE then hands it to the list, and kworker releases its
	// stacks and scratch. A thread that ends with its task is never handed:
	// its stacks go at burial. `reap` is written under kReapLock.
	reap_node_t reap;
	bool reapOnExit;
	// The core this thread was most recently DISPATCHED on — stamped by
	// scheduler_load_thread, one store, no locking (single writer: the
	// dispatching core). This is "where did it last run", not affinity
	// (pinnedCPU is the pin; this is the history). Surfaced in /proc so a
	// human summing per-core books can tell whose plate the time came off
	// — the question that broke Chris's idle0 arithmetic the night the
	// accounting converged (kworker's 0.5% was on core 1 all along).
	// Since 2026-08-13 it is also load-bearing: the cache-home rule in
	// scheduler_find_thread_to_run reads it as "where this thread's caches
	// are warm" and keeps the thread there until waiting beats migrating.
	uint32_t lastRunCPU;
	// How many times a pass has loaded this thread, stamped beside
	// lastRunCPU: when it switches the thread IN, and when it reloads a
	// thread that just exec'd; a pass that keeps the current thread
	// otherwise does not call scheduler_load_thread. So a kernel thread,
	// which never execs, that reads it twice and finds it grown was off its
	// CPU in between: the frame clock asks exactly that of a late frame.
	uint64_t timesLoaded;
	// When this thread last ENTERED qRunnable (kTicksSinceStart units),
	// stamped by scheduler_change_thread_queue_locked under the queue lock.
	// The cache-home rule's other operand: a thread warm on another core is
	// skipped by foreign cores until (now - runnableSinceTick) crosses
	// SCHED_MIGRATION_COST_TICKS — wall-clock, deliberately NOT the aging
	// currency (prioritizedTicksInRunnable grows per-pass, and pass rate
	// varies with core count and backstop activity; a threshold in it would
	// mean a different real duration on every machine).
	uint64_t runnableSinceTick;
	// Committed CPU time, split at privilege and scheduler boundaries rather
	// than sampled at ticks. A charge adds one same-core TSC delta to this
	// total and to exactly one of the three buckets below. The sequence lets
	// a remote /proc reader copy the tuple without seeing a half-written
	// charge. Idle occupancy belongs to the idle bucket, including a
	// compositor hlt redirected to this core's idle thread.
	uint64_t acctSequence;
	uint64_t runCycles;
	uint64_t userCycles;
	uint64_t systemCycles;
	uint64_t idleCycles;
	// Recoverable faults and IRQs can nest in either order. The top cause
	// owns each committed kernel span; a blocked resolver keeps the stack
	// on its thread across dispatch and migration. Excess nesting is charged
	// to the remainder until it unwinds instead of misnaming the owner.
	uint8_t acctCauseStack[ACCOUNTING_CAUSE_NESTING];
	uint8_t acctCauseDepth;
	uint16_t acctCauseOverflow;
	uint64_t faultCycles;
	uint16_t acctSyscallNumber;
	bool acctInSyscall;
	bool acctSelfIpiHalt;
	// A running syscall keeps its row across a scheduler block and migration.
	// Nested fault and IRQ time and the self-IPI halt span are excluded.
	// The total is copied with systemCycles for a raw remainder.
	uint64_t syscallCyclesTotal;
	uint64_t interruptCycles;
	uint64_t interruptCount;
	uint64_t selfIpiHaltCycles;
	uint64_t selfIpiHaltCount;
	uint64_t acctSyscallCalls[ACCOUNTING_SYSCALL_ROWS];
	uint64_t acctSyscallCycles[ACCOUNTING_SYSCALL_ROWS];
	// Resolved page faults belong to the faulting thread. A major fault
	// needed a file read; anonZeroPages counts demand-zero pages allocated
	// while resolving faults, including a discarded twin resolution.
	uint64_t minorFaults;
	uint64_t majorFaults;
	uint64_t anonZeroPages;
	// Next handle index for task-window wait fairness; used by this thread.
	uint32_t gui_wait_cursor;
	// What the thread is for (os64/thread_name.h), "" when unnamed. Written
	// by thread_name_init before the thread is published to its task's list
	// or the scheduler, and never after, so a reader holding the thread
	// reads it without a lock.
	char name[OS64_THREAD_NAME_MAX];
} thread_t;

_Static_assert(offsetof(thread_t, fpuState) % FPU_IMAGE_ALIGN == 0,
		"thread FPU state must begin on XSAVE's 64-byte boundary");

// `userStack` is the ring-3 stack the program asked for, 0 for the default
// (THREAD_USER_STACK_SIZE): a task's main thread takes its PT_GNU_STACK
// size, a spawned thread what its `thread` syscall asked. A spawned thread
// (`mayRefuse`) gets that size or is refused; a main thread falls back to
// the default. The size it got is the thread's esp3Size, which every reader
// of the stack's bounds uses.
// `mayRefuse`: NULL, with nothing taken, when the memory for the thread or
// its stacks cannot be had (a thread a program asked for). Without it an
// allocation that fails panics, as a task's first thread always has:
// nothing unwinds a half-built task.
thread_t* createThread(void* parentTask, bool kernelThread, uint64_t userStack, bool mayRefuse);
// Give a thread its name: `name` is a kernel string os64_thread_name_valid
// takes, or NULL for unnamed. Only before the thread is published (its
// task's list, the scheduler): a name is fixed for the thread's life, which
// is what lets readers take it without a lock.
void thread_name_init(thread_t* thread, const char* name);
// Return a thread ID to the pool (thread.c owns the TID bitmap). Called by
// the undertaker (task_destroy) — a buried thread's ID is reusable.
bool mark_TID_unused(uint32_t tid);

#endif
