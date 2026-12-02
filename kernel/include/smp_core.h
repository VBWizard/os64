#ifndef SMP_CORE_H
#define SMP_CORE_H
#include <stddef.h>
#include "smp.h"
#include "msr.h"
#include "shootdown.h"

#define TIMER_SYNC_ITERATIONS 3
#define IA32_GS_BASE 0xC0000101 
#define APIC_TIMER_INIT_COUNT 0x380
#define APIC_TIMER_CURRENT_COUNT 0x390
#define APIC_LVT_TIMER 0x320
#define APIC_TIMER_DIVIDE_CONFIG 0x3E0
#define APIC_TIMER_PERIODIC_MODE_BIT 17  // Bit for setting the timer to periodic mode
#define APIC_LVT_MASK_BIT  16  // The mask bit is typically the 16th bit

#define APIC_SPURIOUS_VECTOR 0xF0

#define BASE_TIMER_VECTOR 0xF1          // Base timer vector for local APIC timer interrupts        
#define IPI_INVALIDATE_TLB_VECTOR 0x7B  // IPI vector for invalidating the TLB on APs
#define IPI_DISABLE_SCHEDULING_VECTOR 0x7C
#define IPI_ENABLE_SCHEDULING_VECTOR 0x7D
#define IPI_TIMER_SCHEDULE_VECTOR 0x7E        // IPI vector for scheduling APs
#define IPI_AP_INITIALIZATION_VECTOR 0x7f
// BOTH scheduler entry vectors MUST live in the same LAPIC priority class
// (vector >> 4 — here class 7, 0x70..0x7F).  This one was 0x81 = class 8 for
// no reason anyone recorded, which put it ABOVE the timer vector: a nudge from
// another core was therefore delivered straight into a core that was already
// mid-scheduler-pass, because the APIC only holds off interrupts of EQUAL or
// LOWER priority class.  Same class = the hardware itself holds the second
// entry pending until the first EOIs, which is the guarantee mp_inScheduler
// was only ever pretending to provide.  (2026-08-10, SCHEDULER_REENTRANCY.md.)
// Keep it here if you ever renumber: neighbors, not just ≥0x40.
#define IPI_MANUAL_SCHEDULE_VECTOR 0x7A
// CPU-time settle-on-read (accounting): each core charges its in-flight
// span locally so /proc reads never see books more than an IPI old.
// ≥0x40 REQUIRED: AP TPR is 0x30, lower vectors silently never fire there.
#define IPI_ACCT_SETTLE_VECTOR 0x82
// "Re-read the watchpoint table onto your own debug registers" (watchpoint.c).
// DR0-3/DR7 are per-CPU, so arming a watchpoint has to reach every core or it
// only watches one eighth of an eight-core machine. Same ≥0x40 rule as above.
#define IPI_WATCHPOINT_SYNC_VECTOR 0x83
// "Stop where you are, forever." Sent by a core that is about to report a
// FATAL exception and halt. Without it only the reporting core stops and the
// other seven keep scheduling — so a shell repainting on another core scribbles
// over the report before a human can read it. On real hardware that report is
// often the ONLY record (no serial capture), which makes this the difference
// between a diagnosis and a photograph of a screen that already moved on.
#define IPI_FREEZE_VECTOR 0x84
// Apply the speculation policy (/etc/os64.conf `speculation =`) on the
// receiving thread: SPEC_CTRL is per hardware thread and can only be written
// standing on it (smp_core.c, spec_ctrl_set_policy).
#define IPI_SPEC_CTRL_VECTOR 0x85

// IRQ0's vector, and the headstone of an attempt to move it (2026-08-10).
//
// TRIED AND REVERTED THE SAME DAY. Do not re-promote this without reading the
// whole note — the idea is sound, the measurement was real, and it still broke
// a supported hypervisor outright.
//
// THE ARGUMENT FOR MOVING IT: LAPIC delivery is arbitrated by priority CLASS
// (vector >> 4), so 0x20 puts the wall clock at class 2 — nearly the lowest
// thing in the machine. That is an inversion of the original design rather than
// an inheritance of it: on the 8259 IRQ0 was priority ZERO, the highest
// interrupt in the PC/AT, deliberately, because timekeeping must never be
// starved. The APIC turned priority into a function of the vector number, IRQ0
// kept its legacy vector out of inertia, and the clock was silently demoted.
// The cost is measurable: a scheduler pass holds ISR class 7, so IRQ0 cannot be
// delivered for the whole pass, and the IRR holds exactly ONE pending instance
// per vector — every tick landing in a long pass after the first is destroyed,
// not delayed. Chris measured ~30s of skew in minutes of periodic-mode soak.
//
// WHAT HAPPENED WHEN IT MOVED TO 0xE0 (class 14): QEMU was fine — 24+19 green,
// clock healthy, e1000 INTx probe confirmed on GSI 20. VBox froze at boot. The
// e1000's INTx probe reported EVERY candidate GSI silent, on both emulated card
// models, and the OS then wedged at scheduler start. A DIRECTLOG boot produced
// the decisive reading: kTicksSinceStart climbed normally to 560, and then all
// nine "GSI n stayed silent" lines carry the SAME timestamp, 597, across ~4.5
// seconds of wall clock. The clock did not merely slow — it STOPPED, and with
// it every other interrupt.
//
// That signature is one specific hardware state: a LAPIC ISR bit that is set
// and never cleared. With a class-14 bit stuck, PPR pins at 0xE0 and everything
// below is blocked forever — the NIC at class 4, the scheduler at class 7, and
// IRQ0 itself (a vector cannot re-deliver while its own ISR bit is set). One
// condition, every symptom.
//
// THE LESSON, and the reason this note is long: the promotion almost certainly
// did not CREATE that stuck bit — it made an old one lethal. At class 2 a stuck
// ISR bit blocks almost nothing and hides indefinitely; at class 14 it stops the
// machine. See the DEBTS row on the EOI window in ioapic_adopt_isa_irq for one
// mechanism that can strand exactly such a bit, found by inspection during this
// hunt (it does not by itself explain why 0x20 survives, so it is a lead, not a
// verdict). Proving the cause needs one reading: LAPIC ISR (0x100..0x170) on a
// wedged guest, looking for a set bit at the promoted vector.
//
// THE REAL FIX is not a different vector. Nothing high enough to outrank the
// scheduler's class 7 can avoid outranking devices at class 4, so this whole
// class of hazard is inherent to promoting an interrupt-counted clock. Stop
// COUNTING interrupts and READ a counter (TSC/HPET clocksource) — the DEBTS row
// carries the argument — and IRQ0's priority stops mattering at all.
#define IRQ0_APIC_VECTOR 0x20
void mpAcctSettleAll(void);
// THE WAITED INVALIDATION (THREAD_STACKS.md § The waited invalidation): asks
// every other running CPU to flush its translations (IPI_INVALIDATE_TLB_VECTOR,
// a CR3 reload), flushes its own, and returns only once every one of them has
// said it flushed after this call began (shootdown.h's rounds). So a caller
// that changed page tables before the call may free what they named once it
// returns. It never gives up: a CPU that has not answered after
// SHOOTDOWN_LATE_US is logged once under DEBUG_EXCEPTIONS and counted, and
// the wait goes on; when such a round settles, a second line names the CPU
// that answered last and the thread and task its flush interrupted.
// /sys/memory/shootdown has the counts.
//
// THREAD CONTEXT ONLY, WITH INTERRUPTS ON. An answer arrives only by its
// CPU taking the IPI, so a CPU that waits with interrupts off can deadlock
// against another waiting for it. Interrupts on also proves the caller
// holds no irqsave lock, signalLock, pageLock and mapLock among them, on
// this CPU. It panics, by name, if called with interrupts off. A syscall
// runs with them off (SFMASK), so no syscall path may call it.
#define SHOOTDOWN_LATE_US 100000
void tlb_shootdown_wait(void);
// The counts /sys/memory/shootdown prints; the read starts their window again.
void tlb_shootdown_read(shootdown_counts_t *out);
// The hlt-wait accounting bookends (smp.h's acctCurrentHalted doctrine):
// Begin under cli right before sti;hlt — settles the caller's real work,
// then routes the coming nap to this core's idle thread. Interrupt entry
// closes the nap and drops the redirect so the waking handler counts as
// work. End settles the post-wake tail and clears any remaining redirect.
void mpAcctHaltBegin(void);
void mpAcctHaltEnd(void);
// Permanently stop every other core — the full stop that precedes a fatal
// exception report. See IPI_FREEZE_VECTOR above for why a report needs it.
void mpFreezeOtherCores(void);
// Which core's scratch ("kernel interrupt") stack contains rsp? -1 = none.
// The dispatch tripwire's oracle — see the definition's comment for the
// stack-poisoner story it guards against.
int kernel_scratch_stack_owner(uintptr_t rsp);
#define ENABLE_TIMER(val) (val & ~(1U << APIC_LVT_MASK_BIT))
#define DISABLE_TIMER(val) (val | (1U << APIC_LVT_MASK_BIT))

// The bootstrap processor's CPU number: 0, by the roster's construction
// (cpu_roster.h), whatever APIC ID the firmware gave it.
#define BSP_CPU 0

extern bool kCLSInitialized;
extern bool kSMPInitDone;

void ap_initialization_handler();
// The boot line for the speculation controls every thread was brought up
// with (smp_core.c); meaningful only once every thread has run its init.
void spec_ctrl_report(void);
// `speculation = <fast|guarded|0x..>` from /etc/os64.conf: parse, write this
// thread, IPI the rest. Refuses loudly and keeps the policy in force on a
// value it cannot honour. The ISR is the IPI's receiving half.
bool spec_ctrl_set_policy(const char *value);
void spec_ctrl_apply_ISR(void);
void mp_enable_scheduling_vector(uint32_t cpu);
void mp_restart_apic_timer_count();
// Interrupt CPU `cpu` (a CPU number; the ICR is given its APIC ID here).
void send_ipi(uint32_t cpu, uint32_t vector, uint32_t delivery_mode, uint32_t level, uint32_t trigger_mode);
void ap_wake_up_aps();
void ap_enable_schedulers();

// The tickless preemption lease (smp_core.c doctrine): arm a one-shot LAPIC
// deadline for the dispatched thread / stop the timer for an idle dispatch.
// Core-local by nature — call only for the core you are standing on (the
// dispatch tail, and frame_wake_cancel restoring what the tail would leave).
void sched_backstop_arm(core_local_storage_t *cls);
void sched_backstop_disarm(void);
// The compositor's frame wake, the timer's second writer (smp_core.c has
// the invariant the two share it by): set this CPU's one-shot to fire in
// `wake_in_us` or at the lease, whichever is sooner; or cancel it back to
// the lease alone. Interrupts off, on the compositor's own CPU.
// frame_wake_cut is the same timer for another thread dispatched there,
// its lease cut at the compositor's wake (the dispatch tail's), counted
// apart.
void frame_wake_set(uint64_t wake_in_us);
void frame_wake_cut(uint64_t wake_in_us);
void frame_wake_cancel(void);

static inline core_local_storage_t* get_core_local_storage(void)
{
    core_local_storage_t *cls;
    asm volatile (
        "mov %0, [gs:0]"
        : "=r"(cls)
    );
    return cls;
}

// THE RUNNING THREAD AND THIS CPU'S NUMBER, EACH IN ONE LOAD. GS names the
// CPU executing the load, so a field read through gs in one instruction is
// this CPU's, wherever the thread ran a moment before. A pointer to the
// storage (get_core_local_storage) is not: code the scheduler can move to
// another CPU between reading the pointer and reading through it reads the
// CPU it left, whose thread and task are somebody else's. That is any code
// running with interrupts on: kernel threads always, and a syscall after a
// park on a WAITSTI boot (on others a syscall's waits give back the IF=0 it
// entered with, wait_if.h, so it moves only at a wait). Read the running
// thread, its task (thread->ownerTask, which never changes) and the CPU
// number through these wherever that can happen.
static inline thread_t *current_thread(void)
{
    thread_t *thread;
    asm volatile("mov %0, qword ptr gs:[%c1]"
                 : "=r"(thread)
                 : "i"(offsetof(core_local_storage_t, currentThread)));
    return thread;
}

static inline uint64_t current_cpu(void)
{
    uint64_t cpu;
    asm volatile("mov %0, qword ptr gs:[%c1]"
                 : "=r"(cpu)
                 : "i"(offsetof(core_local_storage_t, cpu)));
    return cpu;
}

// Exception paths can run on an AP before it installs GS, while the BSP's
// global kCLSInitialized flag is already set. Check this CPU's base before
// dereferencing it, including the window before the self pointer is stored.
static inline core_local_storage_t *try_get_core_local_storage(void)
{
    uintptr_t base = rdmsr64(IA32_GS_BASE);
    uintptr_t first = (uintptr_t)&kCoreLocalStorage[0];
    uintptr_t limit = (uintptr_t)&kCoreLocalStorage[MAX_CPUS];
    if (base < first || base >= limit ||
        (base - first) % sizeof(core_local_storage_t) != 0)
        return NULL;

    core_local_storage_t *cls = (core_local_storage_t *)base;
    return cls->self == cls ? cls : NULL;
}

// Which CPU is running this, for code that may run before this CPU's CLS
// exists — printd and the exception reports. Everything else reads
// cls->cpu. Returns CPU_ROSTER_NO_CPU for a CPU the roster never numbered.
// A function, not an inline: the host logging harness stubs it.
uint32_t cpu_self(void);

static inline core_local_storage_t* get_core_local_storage_for_core(uint32_t cpu)
{
	return (core_local_storage_t*)kCoreLocalStorage + cpu;
}
#endif // SMP_CORE_H
