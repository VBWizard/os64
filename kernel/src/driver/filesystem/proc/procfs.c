// procfs.c — /proc: processes as files. Design and lineage: PROC.md.
//
// os64's first filesystem with no disk under it. FAT and ext2 answer a read by
// fetching sectors; this one answers by rendering the scheduler's task list as
// text. The VFS above it cannot tell the difference, which is the entire point
// of having a VFS — vfs_resolve_mount routes "/proc/7/status" here by pure
// string matching, and syscall_open/read/readdir call the same dops/fops they
// call for a file on the NVMe disk.
//
// The namespace (see PROC.md for why each name is what it is):
//
//   /proc/                      one entry per live task, named by decimal ID
//   /proc/<id>/status           state, parent, timing, fault counts
//   /proc/<id>/cmdline          argv, one argument per line
//   /proc/<id>/cwd              the task's current directory
//   /proc/<id>/handles          the handle table, one row per open handle
//   /proc/<id>/maps             the address space, one row per VMA
//   /proc/<id>/ctl              WRITE: control.  READ: the vocabulary.
//   /proc/<id>/thread/<tid>/status
//   /proc/<id>/syscalls and /proc/<id>/thread/<tid>/syscalls
//
// Every file is text, one record per line: keyed reports use "key<TAB>value"
// and syscalls uses a column table. `cat` and `ls` already exist, and a
// report is not a binary ABI.

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#include "driver/filesystem/proc/procfs.h"
#include "driver/filesystem/vfs/vfs.h"
#include "driver/filesystem/vfs/synthfs.h"
#include "kmalloc.h"
#include "memcpy.h"
#include "memset.h"
#include "strings/strings.h"
#include "sprintf.h"
#include "serial_logging.h"
#include "scheduler.h"
#include "task.h"
#include "tty.h"
#include "console.h"        // console_fg_hold — the terminal's foreground, held while it is read   // task_tty — the /proc tty + foreground fields
#include "thread.h"
#include "signals.h"
#include "handle.h"
#include "memory/vma.h"
#include "memory/mmap.h"   // MAP_ANONYMOUS — maps tells a file-backed VMA from an anonymous one
#include "shared_object.h" // MAP_SHARED_LIBRARY VMAs point at one of these, not a vfs_file_t
#include "memory/paging.h"
#include "memory/allocator.h"   // allocator_copy_from_task_va — the fault-proof task read
#include "CONFIG.h"
#include "BasicRenderer.h"   // printf — the mount line belongs on the glass too
#include "smp.h"             // core_local_storage_t (/proc/self's identity read)
#include "smp_core.h"        // mpAcctSettleAll — status and syscall table freshness
#include "accounting.h"
#include "syscall.h"          // syscall_table names for the timing rows
#include "os64/heap.h"       // os64_heap_report_t — what ring 3 publishes for /proc/<id>/heap
#include "os64/syscall_numbers.h"   // OS64_SPAWN_ARG_MAX — how long a cmdline argument can be

extern uint64_t  kCPUCyclesPerSecond;  // boot-calibrated: the cycles→µs exchange rate

extern uint64_t kTicksSinceStart;
extern uintptr_t kHHDMOffset;
extern bool kUseOldExceptions;

// A task's VMA list and handle table are walked WITHOUT a lock (os64 has no
// per-task lock to take). A corrupted or concurrently-spliced list must not
// become an infinite loop in the kernel, so every walk is bounded. See the
// "un-synchronized snapshot" note in PROC.md.
#define PROC_MAX_LIST_WALK 512

// The growable text buffer, the path-component parsers, and the snapshot
// file-handle life cycle all live in synthfs now (synthfs.h) — extracted
// 2026-08-08 when sysfs became the second synthetic filesystem. What remains
// here is what only procfs can know: the path grammar, the task lookup, the
// generators, and ctl.

// ── Path parsing ────────────────────────────────────────────────────────────
// Paths arrive fs-local (the mount prefix is already stripped by
// vfs_resolve_mount), always absolute: "/", "/7", "/7/status", "/7/thread",
// "/7/thread/7", "/7/thread/7/status".

typedef enum
{
	PROC_NODE_INVALID = 0,
	PROC_NODE_ROOT,          // /
	PROC_NODE_TASK,          // /<id>
	PROC_NODE_TASK_FILE,     // /<id>/<name>
	PROC_NODE_THREADDIR,     // /<id>/thread
	PROC_NODE_THREAD,        // /<id>/thread/<tid>
	PROC_NODE_THREAD_FILE,   // /<id>/thread/<tid>/<name>
	// /cores lived here 2026-08-07..08-12, then moved to /sys/cpu/<n>/time:
	// a machine fact never belonged at a process-tree address (the exact
	// silting Linux spent a decade regretting — see sysfs.c's header).
} proc_node_type_t;

#define PROC_NAME_MAX 32

typedef struct
{
	proc_node_type_t type;
	uint64_t taskID;
	uint64_t threadID;
	char     name[PROC_NAME_MAX];   // the leaf file name, for the *_FILE types
} proc_path_t;

// The file names a task directory offers, in listing order. The order is the
// order `ls /proc/7` prints, so it is arranged most-useful-first rather than
// alphabetically.
static const char *kProcTaskFiles[] = { "status", "syscalls", "cmdline", "cwd", "handles", "maps", "mem", "heap", "tty", "ctl" };
#define PROC_TASK_FILE_COUNT (sizeof(kProcTaskFiles) / sizeof(kProcTaskFiles[0]))

static const char *kProcThreadFiles[] = { "status", "syscalls" };
#define PROC_THREAD_FILE_COUNT (sizeof(kProcThreadFiles) / sizeof(kProcThreadFiles[0]))

// Classify an fs-local path. Purely syntactic, with ONE deliberate
// exception: "self" resolves to the calling task's ID (below) — whether the
// task actually exists is still a separate question, answered by
// proc_find_task at open time.
static void proc_parse_path(const char *path, proc_path_t *out)
{
	char comp[PROC_NAME_MAX];
	size_t pos = 0;

	memset(out, 0, sizeof(*out));
	out->type = PROC_NODE_INVALID;

	if (path == NULL)
		return;

	// Component 1: the task ID (absent = the /proc root itself).
	if (!synth_next_component(path, &pos, comp, sizeof(comp)))
	{
		out->type = PROC_NODE_ROOT;
		return;
	}
	// "/proc/self" — the caller's own entry, by name. Linux needs a magic
	// per-opener symlink for this; os64 needs six lines, because this parse
	// already runs in the OPENER's syscall context and identity is one CLS
	// read away. Open-time semantics, embraced: `cat /proc/self/status`
	// names CAT, not your shell — the opener is the self, which is exactly
	// why husk's $$ (expansion-time, the shell's own pid frozen into the
	// argv) is the other spelling and both exist. Deliberately ABSENT from
	// the root listing: `ls /proc` is a census of real tasks, and an alias
	// that answers differently for every asker has no business in a census.
	if (strcmp(comp, "self") == 0)
	{
		core_local_storage_t *cls = get_core_local_storage();
		if (cls == NULL || cls->task == NULL)
			return;   // no identity, no entry (early boot has no self)
		out->taskID = cls->task->taskID;
	}
	else if (!synth_parse_u64(comp, &out->taskID))
		return;   // "/proc/notanumber" — no such entry

	// Component 2: a task file, or the "thread" subdirectory.
	if (!synth_next_component(path, &pos, comp, sizeof(comp)))
	{
		out->type = PROC_NODE_TASK;
		return;
	}
	if (strcmp(comp, "thread") != 0)
	{
		if (!synth_name_in(comp, kProcTaskFiles, PROC_TASK_FILE_COUNT))
			return;
		strncpy(out->name, comp, PROC_NAME_MAX - 1);
		// A trailing component after a file name means the path names
		// something inside a file, which is not a thing.
		if (synth_next_component(path, &pos, comp, sizeof(comp)))
			return;
		out->type = PROC_NODE_TASK_FILE;
		return;
	}

	// Component 3: the thread ID.
	if (!synth_next_component(path, &pos, comp, sizeof(comp)))
	{
		out->type = PROC_NODE_THREADDIR;
		return;
	}
	if (!synth_parse_u64(comp, &out->threadID))
		return;

	// Component 4: a thread file.
	if (!synth_next_component(path, &pos, comp, sizeof(comp)))
	{
		out->type = PROC_NODE_THREAD;
		return;
	}
	if (!synth_name_in(comp, kProcThreadFiles, PROC_THREAD_FILE_COUNT))
		return;
	strncpy(out->name, comp, PROC_NAME_MAX - 1);
	if (synth_next_component(path, &pos, comp, sizeof(comp)))
		return;
	out->type = PROC_NODE_THREAD_FILE;
}

// ── Task lookup ─────────────────────────────────────────────────────────────

// Is this task something /proc should show?
//
// kTaskList is APPEND-ONLY — nothing has ever unlinked from it, so it holds
// every task the system has ever created, including long-dead reaped ones.
// That is a pre-existing leak, not procfs's to fix, but /proc must not put
// the corpses on display: a reaped task is not a process. The distinction is
// available without extra bookkeeping — scheduler_reap_zombie_thread sets the
// thread's state to NONE when it reaps, so:
//
//   not exited                      → live task, show it
//   exited, thread still ZOMBIE     → a real zombie awaiting its parent, show it
//   exited, thread NONE             → reaped and gone, hide it
static bool proc_task_is_visible(task_t *t)
{
	if (t == NULL || t == (task_t *)NO_TASK)
		return false;
	if (!t->exited)
		return true;
	return (t->threads != NULL && t->threads->threadState == THREAD_STATE_ZOMBIE);
}

static task_t *proc_first_task(void)
{
	task_t *t = kTaskList;
	return (t == NULL || t == (task_t *)NO_TASK) ? NULL : t;
}

static task_t *proc_next_task(task_t *t)
{
	if (t == NULL)
		return NULL;
	task_t *n = (task_t *)t->next;
	return (n == NULL || n == (task_t *)NO_TASK) ? NULL : n;
}

static task_t *proc_find_task(uint64_t taskID)
{
	for (task_t *t = proc_first_task(); t != NULL; t = proc_next_task(t))
		if (t->taskID == taskID && proc_task_is_visible(t))
			return t;
	return NULL;
}

// A task's threads. thread_t's prev/next are the SCHEDULER QUEUE links —
// following them walks whatever queue a thread currently sits in, not the
// task's threads — so the chain here is `taskNext`, the per-task list added
// when ring-3 threads landed (2026-08-02). This function's older comment
// predicted exactly that ("when real multi-threading lands, task_t needs its
// own thread chain and this is the one function that has to learn about it"),
// and it was right: teaching this one walk is what made every thread in a
// task visible to /proc, and therefore to top.
static thread_t *proc_task_thread(task_t *t, uint64_t threadID)
{
	if (t == NULL)
		return NULL;
	for (thread_t *th = t->threads; th != NULL; th = th->taskNext)
		if (th->threadID == threadID)
			return th;
	return NULL;
}

// How many threads this task owns, and their combined CPU time.
//
// A process's CPU is the SUM of its threads — that is what every other
// system reports (Linux's /proc/<pid>/stat aggregates the whole thread
// group; times() and getrusage(RUSAGE_SELF) do the same), and it is why a
// six-thread program legitimately reads 600%. Per-thread detail lives one
// level down in /<id>/thread/<tid>, so a reader can have either view.
//
// Without this walk the numbers lie in a particularly confusing way: the
// only visible thread would be the FIRST one, which in a typical worker
// program is the one parked in join doing nothing — so a task burning six
// cores reports 0%. (`hog &` did exactly that, 2026-08-02.)
static uint32_t proc_task_thread_count(task_t *t)
{
	uint32_t n = 0;
	for (thread_t *th = (t ? t->threads : NULL); th != NULL; th = th->taskNext)
		n++;
	return n;
}

static uint64_t proc_task_run_cycles(task_t *t)
{
	uint64_t cycles = 0;
	for (thread_t *th = (t ? t->threads : NULL); th != NULL; th = th->taskNext)
		cycles += th->runCycles;
	return cycles;
}

// Each thread tuple is copied coherently. The task's several threads can
// advance between copies; the whole-machine snapshot plan addresses that
// wider observation problem.
static bool proc_task_accounting(task_t *task, accounting_thread_cycles_t *out,
                                 bool *has_idle)
{
	accounting_thread_cycles_t sum = {0};
	*has_idle = false;
	for (thread_t *th = task ? task->threads : NULL; th != NULL; th = th->taskNext)
	{
		accounting_thread_cycles_t one;
		if (!accounting_read_thread(th, &one))
			return false;
		if (UINT64_MAX - sum.runtime < one.runtime ||
		    UINT64_MAX - sum.user < one.user ||
		    UINT64_MAX - sum.system < one.system ||
		    UINT64_MAX - sum.idle < one.idle ||
		    UINT64_MAX - sum.fault < one.fault ||
		    UINT64_MAX - sum.syscall < one.syscall ||
		    UINT64_MAX - sum.interrupt < one.interrupt ||
		    UINT64_MAX - sum.interrupt_count < one.interrupt_count ||
		    UINT64_MAX - sum.self_ipi_halt < one.self_ipi_halt ||
		    UINT64_MAX - sum.self_ipi_halt_count < one.self_ipi_halt_count)
			return false;
		sum.runtime += one.runtime;
		sum.user += one.user;
		sum.system += one.system;
		sum.idle += one.idle;
		sum.fault += one.fault;
		sum.syscall += one.syscall;
		sum.interrupt += one.interrupt;
		sum.interrupt_count += one.interrupt_count;
		sum.self_ipi_halt += one.self_ipi_halt;
		sum.self_ipi_halt_count += one.self_ipi_halt_count;
		*has_idle |= th->idleThread;
	}
	*out = sum;
	return true;
}

// The old `ticks` counter, summed the same way runtime_us is — the two
// CPU-time fields in the status file must describe the same set of threads
// or they contradict each other under load.
static uint64_t proc_task_run_ticks(task_t *t)
{
	uint64_t ticks = 0;
	for (thread_t *th = (t ? t->threads : NULL); th != NULL; th = th->taskNext)
		ticks += th->totalRunTicks;
	return ticks;
}

// Which thread SPEAKS for the task: the most alive one. The task status
// file already sums CPU across all threads (the doctrine above), so the
// per-thread fields alongside it (state, core) must describe the same
// program — not whichever thread happens to sit first in the list. hog
// proved the point on 2026-08-07: its launch thread sleeps forever on the
// core it was born on while its worker burns a different core flat out,
// and the first-thread report dressed a 100%-CPU task as "isleep, core 1".
// Ranking: running > runnable > usleep (imminent work, Linux's D) >
// isleep (parked) > stopped > zombie > none. First thread at the highest
// rank wins a tie — stable, and ties above "runnable" are momentary.
static int proc_state_rank(eThreadState s)
{
	switch (s)
	{
		case THREAD_STATE_RUNNING:  return 6;
		case THREAD_STATE_RUNNABLE: return 5;
		case THREAD_STATE_USLEEP:   return 4;
		case THREAD_STATE_ISLEEP:   return 3;
		case THREAD_STATE_STOPPED:  return 2;
		case THREAD_STATE_ZOMBIE:   return 1;
		default:                    return 0;
	}
}

static thread_t *proc_task_liveliest_thread(task_t *t)
{
	thread_t *best = NULL;
	int bestRank = -1;
	for (thread_t *th = (t ? t->threads : NULL); th != NULL; th = th->taskNext)
	{
		int rank = proc_state_rank(th->threadState);
		if (rank > bestRank)
		{
			best = th;
			bestRank = rank;
		}
	}
	return best;
}

// Copy a NUL-terminated string OUT OF A TASK'S ADDRESS SPACE into `out`.
//
// Necessary because a task_t field being kernel-readable does not make what it
// POINTS AT kernel-readable. task->argv is the trap: the pointer ARRAY is a
// kmalloc'd kernel object, but every pointer inside it is a TASK virtual
// address (TASK_ARGV_VIRT + offset — see task_create), because the program has
// to see a self-consistent argv in its own address space. Dereferencing one
// from kernel context does not fault; it reads whatever the vestigial low
// identity window happens to map at that address, which during bring-up meant
// husk's cmdline reporting "/idle7" — another task's argv blob entirely.
//
// So: walk the TASK'S OWN page tables to get the physical page, then read
// through the HHDM alias, which is the technique CLAUDE.md prescribes for
// exactly this. The string is appended to `t` as it is read, never gathered
// on the stack first: a spawn argument may be OS64_SPAWN_ARG_MAX long, which
// is more than a kernel stack holds.
//
// Chunks through the fault-proof reader (PR #26, round seven — this copier
// had the same walk-vs-burial window as its heap sibling since birth, booked
// in DEBTS and paid the day the ruling arrived), each no wider than the rest
// of its page, so a string that straddles a boundary is read correctly and
// an unreadable page ends it there: truncated but honest. Stops at the
// terminator or after `max` bytes. Returns whether any of it was readable —
// an empty string that was is still an argument.
static bool proc_add_task_string(synth_text_t *t, task_t *task,
                                 uintptr_t task_va, size_t max)
{
	if (task == NULL || task->pml4v == NULL || task_va == 0)
		return false;

	char chunk[256];
	size_t n = 0;
	bool readable = false;
	while (n < max)
	{
		uintptr_t va = task_va + n;
		size_t want = PAGE_SIZE - (size_t)(va & 0xFFF);
		if (want > sizeof(chunk))
			want = sizeof(chunk);
		if (want > max - n)
			want = max - n;

		if (!allocator_copy_from_task_va(task->pml4v, va, chunk, want))
			break;   // unmapped or mid-burial — the string ends here
		readable = true;

		size_t k = 0;
		while (k < want && chunk[k] != '\0')
			k++;
		synth_text_add(t, chunk, k);
		n += k;
		if (k < want)
			break;   // found the NUL inside this chunk
	}
	return readable;
}

static const char *proc_state_name(eThreadState s)
{
	switch (s)
	{
		case THREAD_STATE_NONE:     return "none";
		case THREAD_STATE_RUNNING:  return "running";
		case THREAD_STATE_RUNNABLE: return "runnable";
		case THREAD_STATE_STOPPED:  return "stopped";
		case THREAD_STATE_USLEEP:   return "usleep";     // uninterruptable
		case THREAD_STATE_ISLEEP:   return "isleep";     // interruptable
		case THREAD_STATE_ZOMBIE:   return "zombie";
		default:                    return "unknown";
	}
}

static const char *proc_handle_type_name(handle_type_t t)
{
	switch (t)
	{
		case HANDLE_CONSOLE_IN:  return "console-in";
		case HANDLE_CONSOLE_OUT: return "console-out";
		case HANDLE_CONSOLE_ERR: return "console-err";
		case HANDLE_PIPE_READ:   return "pipe-read";
		case HANDLE_PIPE_WRITE:  return "pipe-write";
		case HANDLE_FILE:        return "file";
		case HANDLE_DIR:         return "dir";
		case HANDLE_THREAD:      return "thread";
		case HANDLE_NET_UDP:     return "udp";
		case HANDLE_NET_TCP:     return "tcp";
		case HANDLE_NET_ICMP:    return "icmp";
		case HANDLE_PTY_MASTER:  return "pty-master";
		case HANDLE_NET_LISTENER: return "listener";
		case HANDLE_GLASS:        return "glass";
		case HANDLE_BELL:         return "bell";
		case HANDLE_AUDIO:        return "audio";
		case HANDLE_MEDIA_KEYS:   return "mediakeys";
		case HANDLE_RESERVED:    return "reserved";
		case HANDLE_CLOSING:     return "closing";
		default:                 return "none";
	}
}

// ── The file generators ─────────────────────────────────────────────────────
// Each fills a synth_text_t with the whole file. They run once, at open, under
// kKernelPML4 (open_do's kernel context) — so kernel structures are readable
// and nothing here may touch a user pointer.

// TSC cycles → microseconds, at the read boundary. Raw cycles never leave
// the kernel (the ABI speaks TIME — same doctrine as sleep's milliseconds):
// userland gets µs, and the TSC rate stays a kernel implementation detail.
static uint64_t proc_cycles_to_us(uint64_t cycles)
{
	uint64_t per_us = kCPUCyclesPerSecond / 1000000;
	return per_us ? cycles / per_us : 0;
}

// Nanoseconds, for the mapping lock's waits and holds: a walk of the list
// is far shorter than a microsecond.
static uint64_t proc_cycles_to_ns(uint64_t cycles)
{
	uint64_t per_ms = kCPUCyclesPerSecond / 1000;
	return per_ms ? cycles / per_ms * 1000000 + cycles % per_ms * 1000000 / per_ms : 0;
}

// A counted lock's line: taken, waited, the worst wait and hold, since it
// began and since the last read.
// `tag`, when not NULL, names what a holder's hold_tag counts, printed after
// each worst hold.
static void proc_add_counted_lock(synth_text_t *t, const char *key, const counted_lock_stats_t *l, const char *tag)
{
	synth_text_addf(t, "%s\t%lu taken %lu waited %lu ns worst wait %lu ns worst hold %lu ns",
	                key, l->acquires, l->contended, proc_cycles_to_ns(l->wait_cycles),
	                proc_cycles_to_ns(l->max_wait_cycles), proc_cycles_to_ns(l->max_hold_cycles));
	if (tag != NULL)
		synth_text_addf(t, " (%lu %s)", l->max_hold_tag, tag);
	synth_text_addf(t, "; since read %lu taken %lu waited %lu ns worst wait %lu ns worst hold %lu ns",
	                l->window_acquires, l->window_contended, proc_cycles_to_ns(l->window_wait_cycles),
	                proc_cycles_to_ns(l->window_max_wait_cycles), proc_cycles_to_ns(l->window_max_hold_cycles));
	if (tag != NULL)
		synth_text_addf(t, " (%lu %s)", l->window_max_hold_tag, tag);
	synth_text_addf(t, "\n");
}

// The task's list of mappings: how many, the walks the lookups took (in
// mappings stepped over; a miss steps over all of them), the pages of
// syscall ranges the page table answered for without a lookup, and the
// waits and holds of its lock (each worst hold with the nodes its holder
// walked) and of the task's page lock (which a fault
// publishes a page under and unmap removes one under), each since the task
// began and since this file was last read (MAPPING_LIST.md). A long walk is
// the list lock's hold, which is why both are here.
static void proc_add_mapping_counts(synth_text_t *t, task_t *task)
{
	vma_counts_t c;
	vma_read_counts(task, &c);
	synth_text_addf(t, "mappings\t%u\n", c.listed);
	synth_text_addf(t, "mapping_walks\t%lu lookups %lu misses %lu steps longest %lu; "
	                "since read %lu lookups %lu misses %lu steps longest %lu\n",
	                c.walks.lookups, c.walks.misses, c.walks.steps, c.walks.steps_most,
	                c.walks_since.lookups, c.walks_since.misses, c.walks_since.steps, c.walks_since.steps_most);
	synth_text_addf(t, "pages_by_table\t%lu; since read %lu\n", c.table_answers, c.table_answers_since);
	proc_add_counted_lock(t, "mapping_lock", &c.lock, "walked");
	proc_add_counted_lock(t, "page_lock", &c.page_lock, NULL);
}

static void proc_add_system_causes(synth_text_t *t, const accounting_thread_cycles_t *cycles,
                                   uint64_t system_us)
{
	uint64_t fault_us = proc_cycles_to_us(cycles->fault);
	uint64_t syscall_us = proc_cycles_to_us(cycles->syscall);
	uint64_t interrupt_us = proc_cycles_to_us(cycles->interrupt);
	uint64_t halt_us = proc_cycles_to_us(cycles->self_ipi_halt);
	if (!kUseOldExceptions)
		synth_text_addf(t, "fault_us\t%lu\n", fault_us);
	synth_text_addf(t, "syscall_us\t%lu\n", syscall_us);
	synth_text_addf(t, "interrupts\t%lu\n", cycles->interrupt_count);
	synth_text_addf(t, "interrupt_us\t%lu\n", interrupt_us);
	synth_text_addf(t, "self_ipi_halts\t%lu\n", cycles->self_ipi_halt_count);
	synth_text_addf(t, "self_ipi_halt_us\t%lu\n", halt_us);
	if (!kUseOldExceptions)
	{
		// The raw counters are disjoint and bounded by system cycles. Derive
		// the displayed remainder after conversion so these printed fields
		// also sum exactly to system_us despite per-bucket truncation.
		uint64_t other_us = system_us - fault_us - syscall_us - interrupt_us - halt_us;
		synth_text_addf(t, "other_system_us\t%lu\n", other_us);
	}
}

// The per-core CPU-time ledger lived here as proc_gen_cores until 2026-08-12;
// it is sys_gen_cpu_time now (sysfs.c), one file per core under /sys/cpu.

static void proc_gen_task_status(synth_text_t *t, task_t *task)
{
	// The liveliest thread represents the task (see the helper's doctrine) —
	// its state and core answer "what is this PROGRAM doing, and where",
	// consistent with the summed runtime_us/ticks below. Per-thread truth
	// lives in /<id>/thread/<tid>/status for anyone who wants the roster.
	thread_t *th = proc_task_liveliest_thread(task);

	// Same settle as /sys/cpu/<n>/time (rate-limited to once a tick):
	// runtime_us below must not be a scheduler-pass stale on a monopolized core.
	mpAcctSettleAll();

	synth_text_addf(t, "task\t%lu\n", task->taskID);
	synth_text_addf(t, "name\t%s\n", task->exename[0] ? task->exename : "(none)");
	synth_text_addf(t, "state\t%s\n", th ? proc_state_name(th->threadState) : "none");
	synth_text_addf(t, "parent\t%lu\n",
	           task->parentTask ? task->parentTask->taskID : 0);
	synth_text_addf(t, "kernel\t%s\n", task->kernelTask ? "yes" : "no");
	// The console-ownership bits SIGINT.md introduced, per-terminal since the
	// VT slice. Worth surfacing: "which task would Ctrl+C hit, and on which
	// terminal" is exactly the sort of question /proc exists to answer
	// without a debugger. tty is 1-based here because that is what the
	// Alt+F keys say (task_tty resolves the no-terminal default to tty1).
	// A pty says so by name — "pty0", 0-based, its own namespace (PTY.md):
	// there is no Alt+F key to agree with, and the master's holder knows
	// its ptys by creation order.
	// HELD (tty.h task_tty_hold): this task is somebody else's — a session
	// child that has exited, say — and its pty may be buried already while
	// its pointer still says where it was. A buried terminal reports as
	// gone rather than being read.
	tty_t *tty = task_tty_hold(task);
	if (tty == NULL)
	{
		synth_text_addf(t, "tty\tgone\n");
		synth_text_addf(t, "foreground\tno\n");
	}
	else
	{
		if (tty->is_pty)
			synth_text_addf(t, "tty\tpty%u\n", tty->index);
		else
			synth_text_addf(t, "tty\t%u\n", tty->index + 1);
		synth_text_addf(t, "foreground\t%s\n", (tty->fgTask == task) ? "yes" : "no");
		task_tty_release(tty);
	}
	synth_text_addf(t, "shell\t%s\n", task->controllingShell ? "yes" : "no");
	// Made: every thread on the task's chain, which keeps a thread_t until
	// burial. Live: those whose stacks are not yet released (thread_reap.h);
	// a released one never runs again. The first number is what this line
	// has always said, so a reader taking one number reads the same.
	uint32_t threads_made = 0, threads_live = 0;
	for (thread_t *th = task->threads; th != NULL; th = th->taskNext)
	{
		threads_made++;
		if (__atomic_load_n(&th->reap.state, __ATOMIC_RELAXED) != REAP_DONE)
			threads_live++;
	}
	synth_text_addf(t, "threads\t%u made, %u live\n", threads_made, threads_live);
	synth_text_addf(t, "reaps_pending\t%u\n", __atomic_load_n(&task->reaps.pending, __ATOMIC_RELAXED));
	// User copies that faulted on a page the handler could not give them (a
	// sibling took it away after the check, or it could not be read in),
	// answered not copied instead of a panic (USER_COPY.md).
	synth_text_addf(t, "copy_recoveries\t%lu\n", __atomic_load_n(&task->copyRecoveries, __ATOMIC_RELAXED));
	// The heap range holds the task's mappings and its threads' stacks; the
	// next line says how much of it the stacks took, guards included.
	synth_text_addf(t, "heap\t%p-%p\n", (void *)task->heapStart, (void *)task->heapEnd);
	synth_text_addf(t, "stacks\t%lu bytes in %lu ranges\n",
	                (unsigned long)__atomic_load_n(&task->stackBytes, __ATOMIC_RELAXED),
	                (unsigned long)__atomic_load_n(&task->stackRanges, __ATOMIC_RELAXED));
	synth_text_addf(t, "entry\t%p\n", (void *)task->entryPoint);
	if (task->loadBias)
		synth_text_addf(t, "bias\t%p\n", (void *)task->loadBias);
	uint64_t minor_faults = 0, major_faults = 0, anon_zero_pages = 0;
	for (thread_t *fault_th = task->threads; fault_th != NULL; fault_th = fault_th->taskNext)
	{
		minor_faults += __atomic_load_n(&fault_th->minorFaults, __ATOMIC_RELAXED);
		major_faults += __atomic_load_n(&fault_th->majorFaults, __ATOMIC_RELAXED);
		anon_zero_pages += __atomic_load_n(&fault_th->anonZeroPages, __ATOMIC_RELAXED);
	}
	synth_text_addf(t, "faults\t%lu minor %lu major\n", minor_faults, major_faults);
	synth_text_addf(t, "anon_zero_pages\t%lu\n", anon_zero_pages);
	proc_add_mapping_counts(t, task);
	synth_text_addf(t, "switches\t%u\n", task->cSwitches);
	// Which CPU the task's thread last ran on — the answer to "whose plate
	// did this time come off", without which per-CPU arithmetic is guesswork.
	if (th != NULL)
		synth_text_addf(t, "cpu\t%u\n", th->lastRunCPU);
	// CPU time committed at privilege and scheduler boundaries. `ticks`
	// below is the old sampling counter, retained for the text ABI.
	//
	// SUMMED ACROSS THE TASK'S THREADS, which is what makes this number mean
	// "what this program cost" rather than "what its first thread cost" —
	// and on a threaded program those differ wildly, because the first
	// thread is usually the one waiting.
	accounting_thread_cycles_t cycles;
	bool has_idle;
	if (proc_task_accounting(task, &cycles, &has_idle))
	{
		// Convert user, system, and idle separately; runtime is their printed sum.
		uint64_t user = proc_cycles_to_us(cycles.user);
		uint64_t system = proc_cycles_to_us(cycles.system);
		uint64_t idle = proc_cycles_to_us(cycles.idle);
		uint64_t runtime = user + system + idle;
		synth_text_addf(t, "runtime_us\t%lu\n", runtime);
		synth_text_addf(t, "user_us\t%lu\n", user);
		synth_text_addf(t, "system_us\t%lu\n", system);
		proc_add_system_causes(t, &cycles, system);
		if (has_idle)
			synth_text_addf(t, "idle_us\t%lu\n", idle);
	}
	else
		synth_text_addf(t, "runtime_us\t%lu\n", proc_cycles_to_us(proc_task_run_cycles(task)));
	if (th != NULL)
		synth_text_addf(t, "ticks\t%lu\n", proc_task_run_ticks(task));
	// A live task has no exit status; saying "-" beats printing a zero that
	// looks like "exited successfully".
	if (task->exited)
		synth_text_addf(t, "exit\t%lu\n", task->retVal);
	else
		synth_text_addf(t, "exit\t-\n");
}

static void proc_gen_cmdline(synth_text_t *t, task_t *task)
{
	// One argument per LINE, not NUL-separated (PROC.md): the unambiguity is
	// the same and `cat` renders it correctly, which Linux's version does not.
	if (task->argv == NULL || task->argc <= 0)
	{
		// argv[0] is not always populated for kernel-launched tasks; the
		// executable name is still the honest answer to "what is this".
		if (task->exename[0])
			synth_text_addf(t, "%s\n", task->exename);
		return;
	}
	for (int i = 0; i < task->argc && i < PROC_MAX_LIST_WALK; i++)
	{
		// argv[i] is a TASK virtual address, not a kernel one — it must be
		// translated, never dereferenced. See proc_add_task_string.
		if (proc_add_task_string(t, task, (uintptr_t)task->argv[i], OS64_SPAWN_ARG_MAX - 1))
			synth_text_add(t, "\n", 1);
	}
}

static void proc_gen_cwd(synth_text_t *t, task_t *task)
{
	synth_text_addf(t, "%s\n", (task->cwd != NULL) ? task->cwd : "/");
}

// /proc/<pid>/tty — the CONTROLLING TERMINAL's geometry and state, reached
// through /proc/self so a program (or a human at a shell) asks about ITS
// terminal without knowing any handle. This is os64's answer to Unix's
// TIOCGWINSZ ioctl (4.3BSD's winsize-on-the-fd), reshaped as a file per the
// house doctrine: reads of state are files, actions are ctl verbs, only
// hot-path or binary-shaped things earn syscalls — and a program reads its
// geometry once at startup or per redraw, never in a loop. Same key<TAB>value
// grammar as status, so the same five-line parser reads it. Generated fresh
// per open: the day GUI terminal windows resize, this file is already right.
static void proc_gen_tty(synth_text_t *t, task_t *task)
{
	// HELD (tty.h task_tty_hold): the task whose file this is may be one
	// whose pty a sibling's teardown has buried; a buried terminal has no
	// geometry to report and the file says so in one line.
	tty_t *tty = task_tty_hold(task);
	if (tty == NULL)
	{
		synth_text_addf(t, "tty\tgone\n");
		return;
	}

	// The geometry is ONE fact read under the grid lock, because tty_resize
	// stores rows and cols as two words under that same lock: a handler that
	// opens this file during back-to-back resizes must never see the old row
	// count paired with the new column count — a shape no grid ever had, and
	// this file is how a SIGWINCH handler learns the shape (Codex #32). The
	// history depth travels with it; it is set in the same store.
	uint64_t flags = spinlock_acquire_irqsave(&tty->lock);
	uint32_t rows = tty->rows, cols = tty->cols, hist = tty->hist_lines;
	spinlock_release_irqrestore(&tty->lock, flags);

	if (tty->is_pty)
		synth_text_addf(t, "tty\tpty%u\n", tty->index);   // its own namespace (PTY.md)
	else
		synth_text_addf(t, "tty\t%u\n", tty->index + 1);   // 1-based, as Alt+F says
	synth_text_addf(t, "rows\t%u\n", rows);
	synth_text_addf(t, "cols\t%u\n", cols);
	// Whether the glass is currently showing this terminal — an app can skip
	// expensive redraw work while nobody is looking (and a human debugging
	// "why is my output not on screen" gets the answer in one cat).
	synth_text_addf(t, "focused\t%s\n", (kTTYFocused == tty) ? "yes" : "no");
	synth_text_addf(t, "state\t%s\n", (tty->state == TTY_LIVE) ? "live" : "dormant");
	// How much history Shift+PgUp can reach right now — a pager that knows
	// the terminal already holds N lines can choose not to repeat them.
	synth_text_addf(t, "scrollback\t%u\n", hist);
	// ONE read of the foreground for every line that derives from it: the
	// pointer changes hands at a spawn, a wait and a departure, and a
	// report that read it twice could say `mode raw` and then name a
	// cooked task as raw_task — a pair no terminal was ever in. Held, so
	// the task cannot be buried between the read and the lines below.
	task_t *fg = console_fg_hold(tty);
	synth_text_addf(t, "fg_task\t%lu\n", fg ? fg->taskID : 0);
	// The line discipline, such as it is: `cooked` means Ctrl+C is SIGINT
	// and Ctrl+D is end-of-input; `raw` means both are bytes, and raw_task
	// names the foreground task whose wish that is (SIGINT.md § Raw mode).
	// The same two words are what a write to this file accepts — a control
	// surface that describes itself.
	bool raw = fg != NULL && fg->wantsRaw;
	synth_text_addf(t, "mode\t%s\n", raw ? "raw" : "cooked");
	synth_text_addf(t, "raw_task\t%lu\n", raw ? fg->taskID : 0);
	if (fg != NULL)
		task_release(fg);
	task_tty_release(tty);
}

// A write to /proc/self/tty is a COMMAND, the ctl file's rule: the first
// word is the verb, the whole write is consumed. Two verbs, and only the
// terminal's foreground task may speak them (tty.c says why). -1 for a word
// this kernel does not know or a caller the terminal does not answer to.
static int proc_tty_command(task_t *task, const char *word, size_t consumed)
{
	bool raw;
	if (strcmp(word, "raw") == 0)
		raw = true;
	else if (strcmp(word, "cooked") == 0)
		raw = false;
	else
		return -1;
	// Held (tty.h task_tty_hold): a buried terminal takes no mode.
	tty_t *tty = task_tty_hold(task);
	if (tty == NULL)
		return -1;
	int rc = tty_set_raw(tty, task, raw);
	task_tty_release(tty);
	if (rc != 0)
		return -1;
	printd(DEBUG_SYSCALL, "proc: tty '%s' by task %lu (%s)\n", word, task->taskID, task->exename);
	return (int)consumed;
}

// The leading "handle<TAB>type<TAB><escaped mount><escaped path>" of a file
// or directory row, in several addf calls because one fully-escaped path can
// fill synth_text_addf's per-call line buffer on its own (synthfs.c), and an
// overflowing row is truncated mid-field. The caller finishes the line —
// what follows the path differs by handle type.
static void proc_add_handle_path(synth_text_t *t, int handle, const char *type,
                                 const char *prefix, const char *path)
{
	char eprefix[VFS_MOUNT_PREFIX_MAX * 4];
	char epath[VFS_REG_PATH_MAX * 4];
	synth_text_escape(prefix, eprefix, sizeof(eprefix));
	synth_text_escape(path, epath, sizeof(epath));
	synth_text_addf(t, "%d\t%s\t", handle, type);
	synth_text_addf(t, "%s", eprefix);
	synth_text_addf(t, "%s", epath);
}

static void proc_gen_handles(synth_text_t *t, task_t *task)
{
	// THE FIRST LINE IS THE TABLE ITSELF (handle_blocks.h): "table", then
	// the entries held, the room the table has now, the ceiling it may
	// grow to, the most ever held at once, and the opens refused for want of
	// room. Its first field is not a number, so a reader tells it from the
	// rows.
	synth_text_addf(t, "table\theld %u\troom %u\tceiling %u\tmost %u\tfailed %lu\n",
	                __atomic_load_n(&task->handleCounts.held, __ATOMIC_RELAXED), handle_table_room(task),
	                TASK_HANDLES_CEILING, __atomic_load_n(&task->handleCounts.most, __ATOMIC_RELAXED),
	                (unsigned long)__atomic_load_n(&task->handleCounts.failed, __ATOMIC_RELAXED));
	// "handle<TAB>type[<TAB>detail]" — files and directories expose their
	// full path, and FILE rows append the fs-local identity (vfs.h f_ident:
	// ext2 inode, FAT start cluster) so lsof can join a task's handle to a
	// /sys/openfiles row by IDENTITY rather than by path string — a path can
	// be renamed while the file is open, the identity cannot be recycled.
	// Pipes expose the shared object identity that ties their ends together.
	// Other tags currently have no public detail to append.
	//
	// THE PATH IS DATA AND IS ESCAPED, the same rule and the same transform
	// the /sys reports use (synth_text_escape in synthfs.h). An ext2
	// filename may hold a newline or a tab, and this report is delimited by
	// both: one such name turns a row into two, and lsof — which rejects a
	// malformed row rather than guess — loses the whole task's handles.
	// The reader reverses it with os64_unescape_field after splitting.
	uint32_t room = handle_table_room(task);
	for (int i = 0; i < (int)room; i++)
	{
		handle_t *h = handle_entry(task, i);
		if (h->type == HANDLE_NONE)
			continue;

		if (h->type == HANDLE_FILE && h->object != NULL)
		{
			vfs_file_t *f = (vfs_file_t *)h->object;
			// f_path is the fs-local TAIL the mount router handed the driver;
			// the mount prefix is recovered from the owning fs, so the column
			// is a FULL path again. That lets userland correlate an open file
			// with the namespace spelling its callers use.
			char prefix[VFS_MOUNT_PREFIX_MAX] = "";
			vfs_prefix_for_fs((vfs_filesystem_t *)f->owner, prefix, sizeof(prefix));
			proc_add_handle_path(t, i, proc_handle_type_name(h->type), prefix,
			                     (f->f_path != NULL) ? f->f_path : "(unnamed)");
			synth_text_addf(t, "\t%lu\n", f->f_ident);
		}
		else if (h->type == HANDLE_DIR && h->object != NULL)
		{
			vfs_directory_t *d = (vfs_directory_t *)h->object;
			char prefix[VFS_MOUNT_PREFIX_MAX] = "";
			vfs_prefix_for_fs((vfs_filesystem_t *)d->owner, prefix, sizeof(prefix));
			proc_add_handle_path(t, i, proc_handle_type_name(h->type), prefix,
			                     (d->f_path != NULL) ? d->f_path : "(unnamed)");
			synth_text_addf(t, "\n");
		}
		else if (h->type == HANDLE_PIPE_READ || h->type == HANDLE_PIPE_WRITE)
		{
			// The pipe's identity is its object pointer — two tasks showing the
			// same value are the two ends of one pipeline, which is exactly what
			// you want to see when a pipeline hangs.
			synth_text_addf(t, "%d\t%s\t%p\n", i, proc_handle_type_name(h->type), h->object);
		}
		else
		{
			synth_text_addf(t, "%d\t%s\n", i, proc_handle_type_name(h->type));
		}
	}
}

// ── maps: the WHOLE address space, not just the VMAs (2026-08-22) ──────────
// "start-end<TAB>prot<TAB>flags<TAB>what" — one row per region, sorted by
// address. Until today this walked task->mmaps only, which is the ELF
// segments and whatever malloc mapped: honest about VMAs and silent about
// everything else the kernel had put in the task's address space by hand —
// the stacks, their guard pages, argv, the environment, the exit trampoline.
// A debugger reading `??` at an address that is plainly a stack deserves a
// map that says so. Chris's ask ("all known task memory ranges... and what
// the region is mapped to"), the day after hexedit learned to read maps.
//
// The fourth column is WHAT the region is: a full path for a file-backed
// VMA (the binary, a shared object), or a bracketed name for the kernel's
// own furniture — [heap] [stack:<tid>] [kstack:<tid>] [guard] [argv] [env]
// [exit] [anon]. The bracket vocabulary is Linux's (its maps says [heap] and
// [stack]), kept on merit: Plan 9's `segment` file said Text/Data/Stack in
// words, and brackets read better beside a path.
//
// Guards are LISTED, with prot `---`: they are deliberate holes, and a map
// that hides deliberate holes is a map that lies a little — for a debugger,
// "the fault was in [guard]" IS the stack-overflow diagnosis. [kstack] rows
// are the thread's ring-0 stack, mapped in this address space but
// supervisor-only; the prot column cannot say "supervisor", so the name does.
//
// The regions come from three places and are sorted at the end: the VMA
// list; three fixed windows (TASK_ARGV_VIRT, TASK_ENV_VIRT,
// TASK_EXIT_TRAMPOLINE_VIRT — sizes from argvPages, env->page_count, and one
// page); and per thread, the two guarded stacks (esp3BaseV with the size it
// got, esp3Size; esp0BaseV with THREAD_KERNEL_STACK_SIZE; and
// THREAD_STACK_GUARD_PAGE_COUNT pages either side). A kernel task's threads
// have no ring-3 stack (esp3BaseV == 0), and a thread whose stacks the reap
// released (thread_reap.h) has neither; what is not there draws no row.

typedef struct
{
	uintptr_t start, end;
	char prot[4];
	const char *flags;          // "private", "shared,cow", ... — static strings
	char what[TASK_MAX_PATH_LEN];
} proc_map_row_t;

// The full path of a file-backed VMA: the mount's prefix plus the file's
// fs-local path (which is absolute within its mount — "/bin/cat" under the
// root, "/boot/x" under /fat). The owner filesystem is matched back to its
// mount entry by pointer; a file with no owner (should not exist) or an
// unmatched one prints its local path bare rather than nothing.
static void proc_map_file_path(const vma_facts_t *v, char *out, size_t cap)
{
	// MAP_SHARED_LIBRARY REPURPOSES vma->file: it holds a shared_object_t*,
	// not a vfs_file_t* (memory/vma.h says so, and a VMA is only ever one or
	// the other). Reading it as a vfs_file_t here was a kernel #GP waiting for
	// its first customer, and on 2026-08-22 — the day userland started linking
	// against a real libos64.so — it got one: `cat /proc/self/maps` faulted
	// instantly. The failure was almost beautiful. shared_object_t begins with
	// an INLINE `char path[]` array, so reading f->f_path pulled eight bytes
	// out of the middle of the library's own pathname and used them as a
	// pointer; the exception report showed RAX = 0x006f732e3436736f, which is
	// "os64.so" — the kernel dereferencing the name of the file it was trying
	// to name. Take the path from the right union arm and the object names
	// itself for free, mount prefix and all, because a shared object's path is
	// already stored canonically.
	if (v->flags & MAP_SHARED_LIBRARY)
	{
		const shared_object_t *so = (const shared_object_t *)v->file;
		snprintf(out, cap, "%s", (so != NULL && so->path[0] != '\0') ? so->path : "?");
		return;
	}

	const vfs_file_t *f = (const vfs_file_t *)v->file;
	const char *local = (f != NULL && f->f_path != NULL) ? f->f_path : "?";
	const char *prefix = "";
	if (f != NULL)
		for (int i = 0; i < kMountCount; i++)
			if (kMountTable[i].fs == (vfs_filesystem_t *)f->owner && kMountTable[i].prefix_len > 1)
			{
				prefix = kMountTable[i].prefix;
				break;
			}
	snprintf(out, cap, "%s%s", prefix, local);
}

static void proc_map_row(proc_map_row_t *r, uintptr_t start, uintptr_t end,
                         const char *prot, const char *flags, const char *what)
{
	r->start = start;
	r->end = end;
	for (int i = 0; i < 3; i++) r->prot[i] = prot[i];
	r->prot[3] = '\0';
	r->flags = flags;
	snprintf(r->what, sizeof(r->what), "%s", what);
}

static void proc_gen_maps(synth_text_t *t, task_t *task)
{
	// The mappings' facts are copied out of the list under its lock, then
	// formatted with the lock released: nothing is formatted or allocated
	// under it. At most the walk guard's worth: past it, the rows are the
	// mappings most recently found or made (the list's order, maplist.h).
	vma_facts_t *facts = kmalloc(PROC_MAX_LIST_WALK * sizeof(vma_facts_t));
	if (facts == NULL)
	{
		synth_text_addf(t, "(out of memory)\n");
		return;
	}
	size_t vmaCount = vma_copy_all_facts(task, facts, PROC_MAX_LIST_WALK, NULL);

	// Then allocate exactly: the mappings copied + 3 fixed windows + 6 rows
	// per thread (two stacks, two guards each).
	size_t threadCount = 0;
	for (thread_t *th = task->threads; th != NULL && threadCount < PROC_MAX_LIST_WALK; th = th->taskNext)
		threadCount++;

	size_t cap = vmaCount + 3 + threadCount * 6;
	proc_map_row_t *rows = kmalloc(cap * sizeof(proc_map_row_t));
	if (rows == NULL)
	{
		kfree(facts);
		synth_text_addf(t, "(out of memory)\n");
		return;
	}
	size_t count = 0;

	// 1. The VMAs — what the task mapped, or had mapped for it by the loader.
	// A file-backed or library mapping's `file` stays good to read here
	// while the task lives: unmap takes only anonymous mappings, so only
	// burial removes the others. Burial running between the copy and this
	// formatting is not ruled out, as the rest of this file's reads of a
	// task are not: /proc holds no reference on the task it reads (DEBTS,
	// the lockless list walkers' lifetime).
	{
		for (size_t i = 0; i < vmaCount; i++)
		{
			const vma_facts_t *v = &facts[i];
			char prot[4];
			prot[0] = (v->prot & PROT_READ)  ? 'r' : '-';
			prot[1] = (v->prot & PROT_WRITE) ? 'w' : '-';
			prot[2] = (v->prot & PROT_EXEC)  ? 'x' : '-';
			prot[3] = '\0';
			const char *flags =
				(v->flags & MAP_SHARED) ? (v->cow ? "shared,cow" : "shared")
				: (v->flags & MAP_SHARED_LIBRARY) ? (v->cow ? "private,cow,lib" : "private,lib")
				: (v->cow ? "private,cow" : "private");

			proc_map_row_t *r = &rows[count++];
			if (!(v->flags & MAP_ANONYMOUS) && v->file != NULL)
			{
				proc_map_row(r, v->start, v->end, prot, flags, "");
				proc_map_file_path(v, r->what, sizeof(r->what));
			}
			else
				proc_map_row(r, v->start, v->end, prot, flags,
				             (v->start >= TASK_HEAP_START && v->end <= TASK_HEAP_END) ? "[heap]" : "[anon]");
		}
	}

	// 2. The fixed windows the kernel maps by hand at task creation.
	if (task->argvPages != 0)
		proc_map_row(&rows[count++], TASK_ARGV_VIRT,
		             TASK_ARGV_VIRT + (uintptr_t)task->argvPages * PAGE_SIZE, "rw-", "private", "[argv]");
	if (task->env != NULL && task->env->page_count != 0)
		proc_map_row(&rows[count++], TASK_ENV_VIRT,
		             TASK_ENV_VIRT + (uintptr_t)task->env->page_count * PAGE_SIZE, "rw-", "private", "[env]");
	proc_map_row(&rows[count++], TASK_EXIT_TRAMPOLINE_VIRT,
	             TASK_EXIT_TRAMPOLINE_VIRT + PAGE_SIZE, "r-x", "private", "[exit]");

	// 3. Per thread: the ring-3 stack, the ring-0 stack, and their guards.
	{
		size_t walked = 0;
		const uintptr_t guardBytes = (uintptr_t)THREAD_STACK_GUARD_PAGE_COUNT * PAGE_SIZE;
		for (thread_t *th = task->threads; th != NULL && walked < threadCount; th = th->taskNext, walked++)
		{
			char name[32];
			// Each address loaded once: the reap clears it when it releases
			// the stack (thread_reap.h), and a second load could see 0.
			uintptr_t user = __atomic_load_n(&th->esp3BaseV, __ATOMIC_ACQUIRE);
			uintptr_t kernel = __atomic_load_n(&th->esp0BaseV, __ATOMIC_ACQUIRE);
			if (user != 0)
			{
				// The size it got: a main thread's is what its program
				// declared (SCRIPT_STACK.md), and yonder reads it here.
				uintptr_t s = user, e = s + th->esp3Size;
				snprintf(name, sizeof(name), "[stack:%lu]", (unsigned long)th->threadID);
				proc_map_row(&rows[count++], s - guardBytes, s, "---", "private", "[guard]");
				proc_map_row(&rows[count++], s, e, "rw-", "private", name);
				proc_map_row(&rows[count++], e, e + guardBytes, "---", "private", "[guard]");
			}
			if (kernel != 0)
			{
				uintptr_t s = kernel, e = s + THREAD_KERNEL_STACK_SIZE;
				snprintf(name, sizeof(name), "[kstack:%lu]", (unsigned long)th->threadID);
				proc_map_row(&rows[count++], s - guardBytes, s, "---", "private", "[guard]");
				proc_map_row(&rows[count++], s, e, "rw-", "private", name);
				proc_map_row(&rows[count++], e, e + guardBytes, "---", "private", "[guard]");
			}
		}
	}

	// Sort by start — a dozen or two rows; insertion sort is the honest size.
	for (size_t i = 1; i < count; i++)
	{
		proc_map_row_t key = rows[i];
		size_t j = i;
		while (j > 0 && rows[j - 1].start > key.start)
		{
			rows[j] = rows[j - 1];
			j--;
		}
		rows[j] = key;
	}

	for (size_t i = 0; i < count; i++)
		synth_text_addf(t, "%p-%p\t%s\t%s\t%s\n",
		                (void *)rows[i].start, (void *)rows[i].end,
		                rows[i].prot, rows[i].flags, rows[i].what);

	kfree(rows);
	kfree(facts);
}

// Copy `len` bytes OUT OF A TASK'S ADDRESS SPACE — the fixed-length sibling
// of proc_add_task_string. Per-page, because a struct that straddles a page
// boundary must be correct for free rather than by luck, and because an
// untouched (demand-paged) page must end the copy honestly.
//
// The walk AND the copy both live inside allocator_copy_from_task_va now
// (PR #26, rounds two and seven): a concurrent os64_unmap could fault the
// copy, and a concurrent phase-2 BURIAL could fault the walk itself — the
// arena's recycled table pages hold garbage entries that point anywhere, and
// following one through the HHDM is a ring-0 fault one hop removed. Every
// page, table or leaf, is liveness-verified under the allocator's lock
// before it is touched. A user program must not be able to panic the kernel
// by unmapping — or by dying — while we read what it told us to read.
static bool proc_copy_task_bytes(task_t *task, uintptr_t task_va,
                                 void *out, size_t len)
{
	uint8_t *dst = (uint8_t *)out;
	size_t done = 0;

	if (out == NULL || len == 0 || task == NULL || task->pml4v == NULL || task_va == 0)
		return false;

	while (done < len)
	{
		uintptr_t va = task_va + done;
		size_t offset = (size_t)(va & 0xFFF);
		size_t chunk = 0x1000 - offset;
		if (chunk > len - done)
			chunk = len - done;

		if (!allocator_copy_from_task_va(task->pml4v, va, dst + done, chunk))
			return false;   // unmapped, freed, or buried — "unreadable" is honest
		done += chunk;
	}
	return true;
}

// /proc/<id>/heap — the userland allocator's own numbers, rendered by the
// kernel (SYSCALL_HEAP_REPORT, 2026-08-15).
//
// THE ONLY FILE IN /proc WHOSE CONTENT COMES FROM RING 3. A heap's shape —
// how many blocks are live, how fragmented the free space is, how many
// regions have gone home to the kernel — is known only to the allocator that
// owns it, and that allocator is libos64's malloc. So malloc publishes the
// address of one struct at startup and the kernel renders the file: procfs
// keeps the pen and the keyed-report grammar used by status and heap; the
// application writes not one line of it.
//
// A program with no libos64 heap (a raw fixture, a foreign binary) says so
// plainly rather than pretending to have an empty heap.
// The rows a /proc/<pid>/heap prints at most (os64/heap.h,
// OS64_HEAP_REPORT_ROWS), and the most a program may say its array has.
// A `caller` line is at most 146 bytes (every number at its widest), so a
// full table of the print cap is under 150 KiB of text, the lib lines after
// it, which the synthetic file's buffer grows to hold; past the cap the file
// says how many rows it cut.
#define PROC_HEAP_ROWS_PRINT   1024u
#define PROC_HEAP_ROWS_CAP_MAX 65536u

// What reading a program's rows came to.
typedef enum
{
	PROC_ROWS_NONE,         // the program carries no rows' array
	PROC_ROWS_OK,           // `rows_n` rows copied
	PROC_ROWS_REFUSED,      // the program's address, size or count broke a rule
	PROC_ROWS_UNREADABLE,   // a page of the array is not the task's mapped memory
} proc_rows_state_t;

// Whether the report's rows' array may be copied, and how many rows: the
// address, size and count are the program's word, so each is held to a rule
// before anything is read through them. `*why` names the one broken.
static bool proc_heap_rows_plan(const os64_heap_report_t *r, uint64_t *n, const char **why)
{
	if (r->rows_at == 0 || (r->rows_at & 0x7) != 0)
	{
		*why = "rows_at is not an aligned address";
		return false;
	}
	if (r->rows_cap > PROC_HEAP_ROWS_CAP_MAX)
	{
		*why = "rows_cap past the most a reader takes";
		return false;
	}
	if (r->rows_used > r->rows_cap)
	{
		*why = "rows_used past rows_cap";
		return false;
	}
	*n = r->rows_used < PROC_HEAP_ROWS_PRINT ? r->rows_used : PROC_HEAP_ROWS_PRINT;
	uint64_t bytes = *n * sizeof(os64_heap_caller_t);
	if (r->rows_at >= USER_CANONICAL_MAX || bytes > USER_CANONICAL_MAX - r->rows_at)
	{
		*why = "the rows reach past the task's half";
		return false;
	}
	return true;
}

// The task's report, its first `want` bytes, and with `plan` the rows'
// array it names, as many of them as `room` (the rows `rows` holds) takes:
// false when the report could not be read at all, `*stable` whether two
// copies bracketed one even generation, and `*rows_state` (with `*rows_n`
// and `*why`) what came of the rows.
static bool proc_heap_read(task_t *task, os64_heap_report_t *r, os64_heap_report_t *check, size_t want,
                           bool plan, os64_heap_caller_t *rows, uint64_t room, uint64_t *rows_n,
                           proc_rows_state_t *rows_state, const char **why, bool *stable)
{
	// SEQLOCK READ (PR #26, Codex's catch): the copy is byte-sequential and
	// `generation` sits at offset 16, long before the counters — so a single
	// pass can capture an EVEN generation and then counters a writer is
	// already mutating: a mixed snapshot stamped "torn no", complete with a
	// false "audit BROKEN". The classic cure: copy TWICE and accept only when
	// both generations match and are even — equality across the second copy's
	// generation read brackets the first copy's entire window, and the rows,
	// copied between the two, which every writer changes under the same
	// generation. The count of rows is the first copy's, fixed before they
	// are read. A heap busy enough to defeat four attempts is reported torn,
	// never guessed at.
	*stable = false;
	*rows_state = PROC_ROWS_NONE;
	*rows_n = 0;
	for (int attempt = 0; attempt < 4 && !*stable; attempt++)
	{
		if (!proc_copy_task_bytes(task, task->heapReportVirt, r, want))
			return false;
		if (plan)
		{
			*rows_n = 0;
			bool planned = proc_heap_rows_plan(r, rows_n, why);
			if (*rows_n > room)
				*rows_n = room;
			if (!planned)
				*rows_state = PROC_ROWS_REFUSED;
			else if (*rows_n == 0)
				*rows_state = PROC_ROWS_OK;
			else if (!proc_copy_task_bytes(task, (uintptr_t)r->rows_at, rows, *rows_n * sizeof(*rows)))
				*rows_state = PROC_ROWS_UNREADABLE;
			else
				*rows_state = PROC_ROWS_OK;
		}
		if (!proc_copy_task_bytes(task, task->heapReportVirt, check, want))
			return false;
		*stable = ((r->generation & 1) == 0) && (check->generation == r->generation);
	}
	return true;
}

// The libraries the task has mapped, the program among them, each with the
// address its first page runs at and its file's identity: what a `caller`
// line's address is read against offline, against the build that identity
// names. Walked from the task's own list of loaded objects, not its
// mappings, so a heap of many regions cannot push them out of view; the list
// is made at the task's creation and let go at its burial, and is read here
// on the terms the rest of this file reads a task.
static void proc_heap_libraries(synth_text_t *t, task_t *task)
{
	if (task->shared_objects == NULL)
		return;
	for (dlist_node_t *node = task->shared_objects->head; node != NULL; node = node->next)
	{
		const shared_object_t *so = (const shared_object_t *)node->data;
		if (so == NULL)
			continue;
		char path[TASK_MAX_PATH_LEN * 4];
		synth_text_escape(so->path, path, sizeof(path));
		synth_text_addf(t, "lib\t0x%lx ident %lu %s\n", (uint64_t)shared_object_page_va(so, 0), so->ident, path);
	}
}

// One row of who took regions: `who` names a sentinel row, NULL prints the
// caller's address.
static void proc_heap_caller_line(synth_text_t *t, const os64_heap_caller_t *c, const char *who)
{
	char address[24];
	if (who == NULL)
	{
		snprintf(address, sizeof(address), "0x%lx", c->caller);
		who = address;
	}
	synth_text_addf(t, "caller\t%s taken %lu given %lu bytes_taken %lu bytes_given %lu\n", who, c->taken,
	                c->given, c->bytes_taken, c->bytes_given);
}

static void proc_gen_heap(synth_text_t *t, task_t *task)
{
	os64_heap_report_t r, check;

	if (task->heapReportVirt == 0)
	{
		synth_text_addf(t, "heap\tnone\n");
		synth_text_addf(t, "why\tthis task never registered one (no libos64 malloc)\n");
		return;
	}

	// The version-1 bytes first, which every program has (os64/heap.h, AN
	// EXTENSION, NOT A BUMP), then only as far as its bits say: reading past
	// a program's report would read whatever its memory holds next, or fail
	// on a page it never mapped and lose the whole report. The rows' array
	// is read with the report it belongs to, into storage of its own, never
	// on this stack; a program carrying both layouts is read by its array.
	memset(&r, 0, sizeof(r));
	bool stable = false;
	uint64_t rows_n = 0;
	proc_rows_state_t rows_state = PROC_ROWS_NONE;
	const char *why = NULL;
	os64_heap_caller_t *rows = NULL;
	bool read = proc_heap_read(task, &r, &check, OS64_HEAP_REPORT_V1_BYTES, false, NULL, 0, &rows_n, &rows_state,
	                           &why, &stable);
	if (read && r.magic == OS64_HEAP_REPORT_MAGIC && r.version == OS64_HEAP_REPORT_VERSION)
	{
		uint32_t bits = r.extensions;
		if (bits & OS64_HEAP_REPORT_ROWS)
		{
			// The copy is sized to the rows this read takes, planned from a
			// first read with no room: every process listing opens this file
			// for every task, and a copy the print cap's size is a frame run
			// whose free unmaps it and shoots the mapping down on every CPU,
			// where a small program's few rows are a ledger object. An
			// attempt that finds more rows than were planned takes what the
			// copy holds, and `callers_cut` says the rest.
			read = proc_heap_read(task, &r, &check, sizeof(r), true, NULL, 0, &rows_n, &rows_state, &why, &stable);
			uint64_t room = 0;
			if (read && rows_state == PROC_ROWS_OK && proc_heap_rows_plan(&r, &room, &why) && room != 0)
			{
				rows = kmalloc(room * sizeof(*rows));
				if (rows == NULL)
				{
					rows_state = PROC_ROWS_REFUSED;
					why = "no memory for the copy";
				}
				else
					read = proc_heap_read(task, &r, &check, sizeof(r), true, rows, room, &rows_n, &rows_state, &why,
					                      &stable);
			}
		}
		else if (bits & OS64_HEAP_REPORT_CALLERS)
		{
			read = proc_heap_read(task, &r, &check, OS64_HEAP_REPORT_CALLERS_BYTES, false, NULL, 0, &rows_n,
			                      &rows_state, &why, &stable);
		}
		// The bits that chose how far to read choose what is printed, whatever
		// a later copy of the word says.
		r.extensions = bits;
	}
	if (!read)
	{
		kfree(rows);
		synth_text_addf(t, "heap\tunreadable\n");
		synth_text_addf(t, "report_at\t%p\n", (void *)task->heapReportVirt);
		return;
	}

	if (r.magic != OS64_HEAP_REPORT_MAGIC || r.version != OS64_HEAP_REPORT_VERSION)
	{
		// Registered, but what is there is not (or is no longer) a report this
		// kernel knows how to read. Print what was found instead of numbers
		// invented from it — a file that guesses is worse than one that admits.
		synth_text_addf(t, "heap\tunrecognized\n");
		synth_text_addf(t, "report_at\t%p\n", (void *)task->heapReportVirt);
		synth_text_addf(t, "magic\t%p\n", (void *)r.magic);
		synth_text_addf(t, "version\t%u\n", r.version);
		kfree(rows);   // the reread can find what the first read did not
		return;
	}

	// The report is a photograph of a moving thing. `torn no` now means the
	// seqlock read above PROVED the numbers coexisted; anything less honest
	// says so out loud rather than hiding it.
	synth_text_addf(t, "torn\t%s\n", stable ? "no" : "yes");
	synth_text_addf(t, "generation\t%lu\n", r.generation);

	synth_text_addf(t, "regions\t%lu\n", r.regions);
	synth_text_addf(t, "pools\t%lu\n", r.region_pools);
	synth_text_addf(t, "dedicated\t%lu\n", r.region_dedicated);
	synth_text_addf(t, "mapped\t%lu\n", r.bytes_mapped);
	synth_text_addf(t, "live\t%lu\n", r.bytes_live);
	synth_text_addf(t, "free\t%lu\n", r.bytes_free);
	synth_text_addf(t, "overhead\t%lu\n", r.bytes_overhead);
	synth_text_addf(t, "virgin\t%lu\n", r.bytes_virgin);

	// The audit identity, CHECKED here rather than merely printed: every
	// mapped byte must be live, free, overhead, or never-carved. A torn read
	// can break it innocently, so a torn snapshot says so instead of crying
	// wolf. (os64/memory.h does the same for the physical allocator: a report
	// that can catch its own author lying is worth four extra lines.)
	uint64_t accounted = r.bytes_live + r.bytes_free + r.bytes_overhead + r.bytes_virgin;
	if (accounted == r.bytes_mapped)
		synth_text_addf(t, "audit\tok\n");
	else if (!stable)
		synth_text_addf(t, "audit\ttorn (off by %ld)\n",
		                (int64_t)accounted - (int64_t)r.bytes_mapped);
	else
		synth_text_addf(t, "audit\tBROKEN (off by %ld)\n",
		                (int64_t)accounted - (int64_t)r.bytes_mapped);
	synth_text_addf(t, "blocks_live\t%lu\n", r.blocks_live);
	synth_text_addf(t, "blocks_free\t%lu\n", r.blocks_free);
	synth_text_addf(t, "largest_free\t%lu\n", r.largest_free);
	synth_text_addf(t, "high_water\t%lu\n", r.high_water);

	// Fragmentation, pre-computed so nobody does Linux-style column
	// arithmetic on a report (the doctrine os64/memory.h opens with): the
	// percentage of free bytes NOT in the single largest free block. 0% means
	// the free space is one contiguous piece; 90% means it is confetti.
	if (r.bytes_free > 0 && r.bytes_free >= r.largest_free)
		synth_text_addf(t, "fragmentation_pct\t%lu\n",
		                ((r.bytes_free - r.largest_free) * 100) / r.bytes_free);
	else
		synth_text_addf(t, "fragmentation_pct\t0\n");

	synth_text_addf(t, "calls_malloc\t%lu\n", r.calls_malloc);
	synth_text_addf(t, "calls_free\t%lu\n", r.calls_free);
	synth_text_addf(t, "calls_calloc\t%lu\n", r.calls_calloc);
	synth_text_addf(t, "calls_realloc\t%lu\n", r.calls_realloc);
	synth_text_addf(t, "regions_taken\t%lu\n", r.calls_map);
	synth_text_addf(t, "regions_returned\t%lu\n", r.calls_unmap);

	// The live-block histogram, one line per non-empty bucket, keyed by the
	// bucket's floor: "live.64  12" = twelve live blocks whose payload
	// capacity is 64..127 bytes. Empty buckets are omitted — a file nobody
	// has to scroll past zeros to read.
	for (uint32_t i = 0; i < OS64_HEAP_CLASSES; i++)
	{
		if (r.live_by_class[i] == 0)
			continue;
		synth_text_addf(t, "live.%lu\t%lu\n",
		                (uint64_t)1 << (i + OS64_HEAP_CLASS_MIN_SHIFT),
		                r.live_by_class[i]);
	}

	// WHO MAPS (os64/heap.h): one line a row, raw addresses, then the
	// libraries to read them against. A count the program gave is held to
	// the table before it indexes anything, and a copied row is printed,
	// never followed.
	if (r.extensions & OS64_HEAP_REPORT_ROWS)
	{
		if (rows_state == PROC_ROWS_REFUSED)
			synth_text_addf(t, "callers\trefused (%s: rows_at %p rows_cap %lu rows_used %lu)\n", why,
			                (void *)r.rows_at, r.rows_cap, r.rows_used);
		else if (rows_state == PROC_ROWS_UNREADABLE)
			synth_text_addf(t, "callers\tunreadable (rows_at %p, %lu rows)\n", (void *)r.rows_at, rows_n);
		else
		{
			for (uint64_t i = 0; i < rows_n; i++)
			{
				const os64_heap_caller_t *c = &rows[i];
				bool others = i == OS64_HEAP_ROW_OTHERS && c->caller == OS64_HEAP_CALLER_OTHERS;
				bool pools = i == OS64_HEAP_ROW_POOLS && c->caller == OS64_HEAP_CALLER_POOLS;
				if (c->taken != 0)
					proc_heap_caller_line(t, c, others ? "others" : pools ? "pools" : NULL);
			}
			if (r.rows_used > rows_n)
				synth_text_addf(t, "callers_cut\t%lu\n", r.rows_used - rows_n);
		}
		if (r.unrowed >= OS64_HEAP_UNROWED_MAX)
			synth_text_addf(t, "callers_unrowed\t%u or more\n", OS64_HEAP_UNROWED_MAX);
		else
			synth_text_addf(t, "callers_unrowed\t%lu\n", r.unrowed);
	}
	else if (r.extensions & OS64_HEAP_REPORT_CALLERS)
	{
		uint64_t used = r.callers_used < OS64_HEAP_CALLERS ? r.callers_used : OS64_HEAP_CALLERS;
		for (uint64_t i = 0; i < OS64_HEAP_CALLERS; i++)
		{
			const os64_heap_caller_t *c = &r.callers[i];
			bool others = i == OS64_HEAP_CALLERS - 1 && c->caller == OS64_HEAP_CALLER_OTHERS;
			if ((i >= used && !others) || c->taken == 0)
				continue;
			proc_heap_caller_line(t, c, others ? "others" : c->caller == OS64_HEAP_CALLER_POOLS ? "pools" : NULL);
		}
	}
	kfree(rows);
	if (r.extensions & (OS64_HEAP_REPORT_ROWS | OS64_HEAP_REPORT_CALLERS))
		proc_heap_libraries(t, task);
}

static void proc_gen_thread_status(synth_text_t *t, task_t *task, thread_t *th)
{
	mpAcctSettleAll();   // same freshness contract as the task status file

	synth_text_addf(t, "thread\t%lu\n", th->threadID);
	synth_text_addf(t, "task\t%lu\n", task->taskID);
	// Empty when unnamed. Printed as it is: the rule admits printable ASCII
	// alone (os64/thread_name.h), so no tab or newline can split the record.
	synth_text_addf(t, "name\t%s\n", th->name);
	synth_text_addf(t, "state\t%s\n", proc_state_name(th->threadState));
	// pinnedCPU is the thread's PINNED AFFINITY, not the CPU it is running on —
	// a distinction worth the extra word, because labelling it "core" printed
	// 18446744073709551615 for every ordinary thread during bring-up (that is
	// THREAD_NO_AFFINITY, which means "any CPU", not CPU number 2^64-1).
	// Which CPU a thread is on RIGHT NOW lives in each CPU's CLS and would
	// have to be found by scanning them; it joins this file when something
	// needs it.
	if (th->pinnedCPU == THREAD_NO_AFFINITY)
		synth_text_addf(t, "affinity\tany\n");
	else
		synth_text_addf(t, "affinity\t%lu\n", th->pinnedCPU);
	synth_text_addf(t, "idle\t%s\n", th->idleThread ? "yes" : "no");
	synth_text_addf(t, "cpu\t%u\n", th->lastRunCPU);   // last dispatched here
	synth_text_addf(t, "ring\t%u\n", (unsigned)(th->regs.CS & 3));
	synth_text_addf(t, "rip\t%p\n", (void *)th->regs.RIP);
	synth_text_addf(t, "rsp\t%p\n", (void *)th->regs.RSP);
	synth_text_addf(t, "ticks\t%lu\n", th->totalRunTicks);
	synth_text_addf(t, "faults\t%lu minor %lu major\n",
	                __atomic_load_n(&th->minorFaults, __ATOMIC_RELAXED),
	                __atomic_load_n(&th->majorFaults, __ATOMIC_RELAXED));
	synth_text_addf(t, "anon_zero_pages\t%lu\n",
	                __atomic_load_n(&th->anonZeroPages, __ATOMIC_RELAXED));
	accounting_thread_cycles_t cycles;
	if (accounting_read_thread(th, &cycles))
	{
		// Keep the same monotonic text partition as task status.
		uint64_t user = proc_cycles_to_us(cycles.user);
		uint64_t system = proc_cycles_to_us(cycles.system);
		uint64_t idle = proc_cycles_to_us(cycles.idle);
		uint64_t runtime = user + system + idle;
		synth_text_addf(t, "runtime_us\t%lu\n", runtime);
		synth_text_addf(t, "user_us\t%lu\n", user);
		synth_text_addf(t, "system_us\t%lu\n", system);
		proc_add_system_causes(t, &cycles, system);
		if (th->idleThread)
			synth_text_addf(t, "idle_us\t%lu\n", idle);
	}
	else
		synth_text_addf(t, "runtime_us\t%lu\n", proc_cycles_to_us(th->runCycles));
	// The pending SET, as the bitmask it is. `.bits` because the set is a
	// tagged type now (signals.h) — the wrapper is what made the 2026-08-23
	// renumbering safe, and reaching through it here is the one place a reader
	// legitimately wants the raw word.
	synth_text_addf(t, "signals\t%p\n", (void *)(uintptr_t)th->signals.sigind.bits);
}

// Each thread table is a coherent snapshot. Task rows are sums of those
// snapshots, like the task status clocks; the threads can advance between
// copies, so the task file does not claim one simultaneous instant.
static void proc_gen_syscalls(synth_text_t *t, task_t *task, thread_t *single)
{
	// Match status: settle open spans before taking coherent row copies.
	// mpAcctSettleAll coalesces nearby /proc reads to one request per tick.
	mpAcctSettleAll();
	accounting_syscall_row_t sums[ACCOUNTING_SYSCALL_ROWS] = {0};
	accounting_syscall_row_t rows[ACCOUNTING_SYSCALL_ROWS];
	for (thread_t *th = single ? single : task->threads; th != NULL;
	     th = single ? NULL : th->taskNext)
	{
		if (!accounting_read_syscalls(th, rows))
		{
			synth_text_addf(t, "unavailable\n");
			return;
		}
		for (unsigned i = 0; i < ACCOUNTING_SYSCALL_ROWS; i++)
		{
			if (UINT64_MAX - sums[i].calls < rows[i].calls ||
			    UINT64_MAX - sums[i].cycles < rows[i].cycles)
			{
				synth_text_addf(t, "unavailable\n");
				return;
			}
			sums[i].calls += rows[i].calls;
			sums[i].cycles += rows[i].cycles;
		}
	}
	synth_text_addf(t, "# number name calls us\n");
	for (unsigned i = 0; i < ACCOUNTING_SYSCALL_ROWS; i++)
	{
		if (sums[i].calls == 0 && sums[i].cycles == 0)
			continue;
		const char *name = i == ACCOUNTING_SYSCALL_OVERFLOW ? ">=128" :
		                   (syscall_table[i].name ? syscall_table[i].name : "-");
		synth_text_addf(t, "%u %s %lu %lu\n", i, name, sums[i].calls,
		                proc_cycles_to_us(sums[i].cycles));
	}
}

// ── ctl ─────────────────────────────────────────────────────────────────────

// The vocabulary, in one table, used for BOTH directions: the parser matches
// against it and a read of ctl prints it. A control surface that describes
// itself cannot drift out of sync with its documentation.
typedef struct
{
	const char *word;
	signals     signal;    // the signal NUMBER a write raises (signals.h)
	const char *effect;    // what a reader is told it does
} proc_ctl_verb_t;

static const proc_ctl_verb_t kProcCtlVerbs[] = {
	{ "kill",      SIGKILL, "terminate the task (uncatchable), exit 137" },
	{ "interrupt", SIGINT,  "terminate the task (catchable later), exit 130" },
};
#define PROC_CTL_VERB_COUNT (sizeof(kProcCtlVerbs) / sizeof(kProcCtlVerbs[0]))

static void proc_gen_ctl(synth_text_t *t, task_t *task)
{
	(void)task;
	// "word<TAB>effect" — same tabular shape as every other file here, so the
	// same five-line parser reads it.
	for (size_t i = 0; i < PROC_CTL_VERB_COUNT; i++)
		synth_text_addf(t, "%s\t%s\n", kProcCtlVerbs[i].word, kProcCtlVerbs[i].effect);
}

// A ctl write NEVER touches a scheduler queue — it ORs a pending-signal bit
// and returns, exactly as the keyboard IRQ does for Ctrl+C. The queue surgery
// and the reaping happen where they are already safe: at the per-core
// scheduler checkpoint under kSchedulerSwitchTasksLock, and at the victim's
// own syscall boundary. See PROC.md and SIGINT.md — Ctrl+C paid for all of
// this machinery three commits ago, and ctl simply inherits it.
//
// Returns the number of bytes consumed (the whole write, on success), or -1
// for a word this kernel does not know.
static int proc_ctl_command(task_t *task, const char *word, size_t consumed)
{
	for (size_t i = 0; i < PROC_CTL_VERB_COUNT; i++)
	{
		if (strcmp(word, kProcCtlVerbs[i].word) != 0)
			continue;

		if (task->threads == NULL)
			return -1;   // nothing to signal

		// Refuse to signal the kernel's own tasks. A `ctl kill` aimed at the
		// idle task or ktask would take the machine down, and "the filesystem
		// let me shoot the kernel" is not a tinkering experience anyone wants.
		if (task->kernelTask)
		{
			printd(DEBUG_SYSCALL, "proc: refusing '%s' on kernel task %lu (%s)\n",
			       word, task->taskID, task->exename);
			return -1;
		}

		// Every thread, not just the first: a ctl verb aimed at a task is
		// aimed at the whole task. Killing only the main thread left the
		// workers running (and four cores hot) while the task showed as a
		// zombie — see task_signal_all_threads.
		task_signal_all_threads(task, kProcCtlVerbs[i].signal);
		printd(DEBUG_SYSCALL | DEBUG_TASK, "proc: ctl '%s' -> task %lu (%s), %u thread%s signalled\n",
		       word, task->taskID, task->exename,
		       proc_task_thread_count(task),
		       proc_task_thread_count(task) == 1 ? "" : "s");
		return (int)consumed;
	}
	return -1;
}

// ── The open file object ────────────────────────────────────────────────────

typedef struct
{
	synth_snapshot_t snap;  // MUST be first — the generic fops see only this
	                        // head, and close frees the whole struct by it
	bool     is_ctl;        // writes to this handle are commands (signals)
	bool     is_tty;        // writes to this handle are commands (raw/cooked)
	bool     is_mem;        // reads come from the task's address space, live
	uint64_t mem_pos;       // mem's cursor: a virtual address in the task
	uint64_t taskID;        // ctl's/mem's target, re-resolved at every use
} proc_file_handle_t;

// ── /proc/<id>/mem — the bytes themselves (2026-08-22) ─────────────────────
// Killian's original file, the one `maps` said it was NOT: the task's address
// space as a seekable stream, where offset N is virtual address N. Plan 9
// had no ptrace at all — acid, its debugger, worked entirely through
// /proc/n/mem, /proc/n/regs and /proc/n/ctl — and that is where this is
// going: `regs` and `ctl stop/start` are the next two files, and a hex editor
// pointed at this one is the first debugger os64 has.
//
// READ-ONLY, BY CONTRACT, TODAY. Chris's ruling: the open refuses every mode
// but "r" (the boundary gate in proc_open already does), not merely "the
// client promises not to write". When the debugger arrives with an int3 in
// its hand the write path gets built, and the thing that must be written
// down beside it THEN is this: a kernel write through the HHDM ignores every
// protection the task's own page table carries — read-only, no-execute, all
// of it — because those flags live in the TASK's mapping and the kernel is
// writing through its own. That is exactly what a breakpoint needs (text is
// read-only to its owner by design) and exactly why the node stays read-only
// until one is needed.
//
// SECURITY, stated the way os64serve.py states it: there is none, and there
// cannot be yet — os64 has no users, so every task is already root and this
// adds no privilege a program did not have in principle. The day a second
// user exists, this file needs an owner check before anything else does
// (Linux's /proc/pid/mem went a decade with writes disabled because the
// check was wrong, enabled them in 2011, and Mempodipper rooted machines
// through it within months). Gate: "when there is a second user".
//
// WHAT A READ RETURNS. Per page, through allocator_copy_from_task_va — the
// liveness-verified copy that a concurrent unmap or a dying task cannot turn
// into a ring-0 fault. The copy stops at the first page that is not PRESENT
// and reports the bytes before it: a short read is "the mapping ended here".
// A request whose FIRST byte is unmapped is an ERROR, not zero bytes (his
// ruling) — zero would read as end-of-file on a file that has no end. Pages a
// task owns but has never touched (demand-paged, in a VMA with no PTE yet)
// are "unmapped" to this v1; the map says they exist and a read says they
// don't, which a hex editor shows as ??. Populating them on the reader's
// behalf is v2, booked — "depending on whether ?? is annoying".
//
// The stream ends where the task's address space does: USER_CANONICAL_MAX.
// Above it lies non-canonical space, which the page walk would answer for
// with some OTHER slot — the kernel half's, the HHDM among them — so a seek
// past the ceiling is refused and a read stops at it (and
// allocator_copy_from_task_va refuses it besides). SEEK_SET/SEEK_CUR land
// anywhere in 0..USER_CANONICAL_MAX and the walk answers for whether anything
// is there. SEEK_END stays refused: that end is the hardware's, not the
// task's, and no program wants to count back from it.
static int proc_mem_read(proc_file_handle_t *h, void *buffer, size_t size)
{
	if (buffer == NULL || size == 0)
		return 0;

	// Re-resolve, never trust a pointer across calls (the ctl write's rule).
	task_t *task = proc_find_task(h->taskID);
	if (task == NULL || task->pml4v == NULL)
		return -1;

	uint8_t *dst = (uint8_t *)buffer;
	size_t done = 0;
	while (done < size)
	{
		uintptr_t va = (uintptr_t)h->mem_pos + done;
		if (va >= USER_CANONICAL_MAX)
			break;                                  // the task's address space ends here
		size_t in_page = (size_t)(va & (PAGE_SIZE - 1));
		size_t chunk = PAGE_SIZE - in_page;
		if (chunk > size - done)
			chunk = size - done;
		if (!allocator_copy_from_task_va(task->pml4v, va, dst + done, chunk))
			break;                                  // the mapping ends here
		done += chunk;
	}

	if (done == 0)
		return -1;                                  // nothing there at all: an error, not EOF
	h->mem_pos += done;
	return (int)done;
}

static int proc_mem_seek(proc_file_handle_t *h, long offset, int whence)
{
	int64_t base;
	switch (whence)
	{
		case SEEK_SET: base = 0; break;
		case SEEK_CUR: base = (int64_t)h->mem_pos; break;
		case SEEK_END: return -1;                   // an address space has no end
		default:       return -1;
	}
	if ((offset > 0 && base > INT64_MAX - offset) ||
	    (offset < 0 && base < INT64_MIN - offset))
		return -1;
	int64_t target = base + offset;
	if (target < 0 || (uint64_t)target > USER_CANONICAL_MAX)
		return -1;
	h->mem_pos = (uint64_t)target;
	return 0;
}

// The per-file dispatch: mem is LIVE, everything else is a snapshot taken at
// open. One fops table, two kinds of file, and the flag decides.
static int proc_read(vfs_file_t *vfs_file, void *buffer, size_t size)
{
	proc_file_handle_t *h = (proc_file_handle_t *)vfs_file->handle;
	if (h->is_mem)
		return proc_mem_read(h, buffer, size);
	return synth_snapshot_read(vfs_file, buffer, size);
}

static int proc_seek(vfs_file_t *vfs_file, long offset, int whence)
{
	proc_file_handle_t *h = (proc_file_handle_t *)vfs_file->handle;
	if (h->is_mem)
		return proc_mem_seek(h, offset, whence);
	return synth_snapshot_seek(vfs_file, offset, whence);
}

static int64_t proc_tell(vfs_file_t *vfs_file)
{
	proc_file_handle_t *h = (proc_file_handle_t *)vfs_file->handle;
	if (h->is_mem)
		return h->mem_pos <= INT64_MAX ? (int64_t)h->mem_pos : -1;
	return synth_snapshot_tell(vfs_file);
}

static int proc_open(vfs_file_t **vfs_file, const char *path, const char *mode,
                     vfs_filesystem_t *vfs_fs)
{
	proc_path_t pp;

	// /proc is read-only except for ctl, and even ctl is not "written to" in
	// the create/truncate/append sense — it is commanded. Rejecting the write
	// modes here, at the boundary, beats a write that silently goes nowhere.
	if (mode == NULL || mode[1] != '\0' || (mode[0] != 'r' && mode[0] != 'w'))
		return -1;

	proc_parse_path(path, &pp);
	if (pp.type != PROC_NODE_TASK_FILE && pp.type != PROC_NODE_THREAD_FILE)
		return -1;   // directories go through dops; everything else is not a file

	task_t *task = proc_find_task(pp.taskID);
	thread_t *th = NULL;
	if (task == NULL)
		return -1;

	if (pp.type == PROC_NODE_THREAD_FILE)
	{
		th = proc_task_thread(task, pp.threadID);
		if (th == NULL)
			return -1;
	}

	bool is_ctl = (pp.type == PROC_NODE_TASK_FILE && strcmp(pp.name, "ctl") == 0);
	bool is_mem = (pp.type == PROC_NODE_TASK_FILE && strcmp(pp.name, "mem") == 0);
	bool is_tty = (pp.type == PROC_NODE_TASK_FILE && strcmp(pp.name, "tty") == 0);
	// A write is a command, and two files take one: ctl (signals) and tty
	// (raw/cooked). tty's is the task's OWN terminal mode, so a write to
	// another task's tty file is refused at the boundary: only /proc/self.
	if (mode[0] == 'w' && !is_ctl && !is_tty)
		return -1;   // nothing else accepts a write, ever — mem included (see it)
	if (mode[0] == 'w' && is_tty)
	{
		core_local_storage_t *cls = get_core_local_storage();
		if (cls == NULL || cls->task != task)
			return -1;
	}

	// Generate the whole file NOW, into a snapshot (PROC.md: an internally
	// consistent file beats a fresh one — you can never read the first half of
	// one task's status and the second half of its successor's).
	synth_text_t text;
	if (!synth_text_init(&text, 512))
		return -1;

	if (pp.type == PROC_NODE_THREAD_FILE)
	{
		if (strcmp(pp.name, "status") == 0)
			proc_gen_thread_status(&text, task, th);
		else
			proc_gen_syscalls(&text, task, th);
	}
	else if (strcmp(pp.name, "status") == 0)   proc_gen_task_status(&text, task);
	else if (strcmp(pp.name, "syscalls") == 0) proc_gen_syscalls(&text, task, NULL);
	else if (strcmp(pp.name, "cmdline") == 0)  proc_gen_cmdline(&text, task);
	else if (strcmp(pp.name, "cwd") == 0)      proc_gen_cwd(&text, task);
	else if (strcmp(pp.name, "handles") == 0)  proc_gen_handles(&text, task);
	else if (strcmp(pp.name, "maps") == 0)     proc_gen_maps(&text, task);
	else if (is_mem)                           { /* no snapshot: mem is read live */ }
	else if (strcmp(pp.name, "heap") == 0)     proc_gen_heap(&text, task);
	else if (strcmp(pp.name, "tty") == 0)      proc_gen_tty(&text, task);
	else if (is_ctl)                           proc_gen_ctl(&text, task);
	else
	{
		kfree(text.buf);
		return -1;
	}

	// The snapshot handle + vfs_file wiring is synthfs's job; the two fields
	// past the snapshot head are ours.
	proc_file_handle_t *h = synth_snapshot_publish(vfs_file, &text, path, vfs_fs,
	                                               sizeof(proc_file_handle_t),
	                                               FILETYPE_PROCFILE);
	                                               // ^ the enum's oldest fossil, finally true
	if (h == NULL)
		return -1;

	h->is_ctl = is_ctl;
	h->is_tty = is_tty;
	h->is_mem = is_mem;
	h->mem_pos = 0;
	h->taskID = pp.taskID;
	return 0;
}

// Writing to a /proc file is a COMMAND, not a store. ctl takes one (a
// signal) and the task's own tty file takes one (raw/cooked).
//
// The buffer arrives as whatever the writer sent — `echo kill` sends "kill\n",
// a program might send "kill" with no newline, husk might one day send several.
// So: take the first whitespace-delimited word, act on it, and report the whole
// write as consumed. A partial write would make `echo` retry the tail, which is
// exactly the wrong thing for a command.
static int proc_write(vfs_file_t *vfs_file, const void *buffer, size_t size)
{
	proc_file_handle_t *h = (proc_file_handle_t *)vfs_file->handle;
	char word[PROC_NAME_MAX];
	size_t i = 0, n = 0;

	if ((!h->is_ctl && !h->is_tty) || buffer == NULL || size == 0)
		return -1;

	const char *b = (const char *)buffer;

	while (i < size && (b[i] == ' ' || b[i] == '\t' || b[i] == '\n' || b[i] == '\r'))
		i++;
	while (i < size && b[i] != ' ' && b[i] != '\t' && b[i] != '\n' && b[i] != '\r')
	{
		if (n + 1 < sizeof(word))
			word[n++] = b[i];
		i++;
	}
	word[n] = '\0';

	if (n == 0)
		return (int)size;   // whitespace only — consumed, nothing commanded

	// Re-resolve the target NOW rather than trusting a task_t* captured at
	// open: between `open` and `write` the task may have exited and been
	// reaped, and a stale pointer into freed memory is precisely the wild
	// dereference the lazy HHDM exists to catch. An ID cannot go stale.
	task_t *task = proc_find_task(h->taskID);
	if (task == NULL)
		return -1;   // the task is gone — the command has no target

	// A tty command is spoken by THE TASK THAT WRITES, never by the task
	// that opened: `echo raw > /proc/self/tty &` has the shell open the
	// file and a background child write through the inherited handle, and
	// attributing that to the opener would make the shell the holder of a
	// mode nobody it seated asked for. A handle that changed hands carries
	// no authority here — the writer must be the task the file names.
	if (h->is_tty)
	{
		core_local_storage_t *cls = get_core_local_storage();
		task_t *writer = cls ? cls->task : NULL;
		if (writer == NULL || writer != task)
			return -1;
		return proc_tty_command(writer, word, size);
	}
	return proc_ctl_command(task, word, size);
}

// ── Directory operations ────────────────────────────────────────────────────

typedef struct
{
	proc_path_t path;
	// The listing cursor. For fixed name tables it is an index; for the /proc
	// root it is "the last task ID handed out", which is stable across the
	// list growing underneath us (kTaskList only ever appends) in a way an
	// index is not.
	int      index;
	uint64_t lastTaskID;
	bool     started;
} proc_dir_handle_t;

static int proc_open_dir(vfs_directory_t **vfs_dir, const char *path,
                         vfs_filesystem_t *vfs_fs)
{
	proc_path_t pp;
	proc_parse_path(path, &pp);

	if (pp.type != PROC_NODE_ROOT && pp.type != PROC_NODE_TASK &&
	    pp.type != PROC_NODE_THREADDIR && pp.type != PROC_NODE_THREAD)
		return -1;

	// A task directory only exists while its task does.
	if (pp.type != PROC_NODE_ROOT)
	{
		task_t *task = proc_find_task(pp.taskID);
		if (task == NULL)
			return -1;
		if ((pp.type == PROC_NODE_THREAD) &&
		    proc_task_thread(task, pp.threadID) == NULL)
			return -1;
	}

	proc_dir_handle_t *h = kmalloc(sizeof(proc_dir_handle_t));
	*vfs_dir = kmalloc(sizeof(vfs_directory_t));
	if (h == NULL || *vfs_dir == NULL)
	{
		if (h) kfree(h);
		if (*vfs_dir) kfree(*vfs_dir);
		*vfs_dir = NULL;
		return -1;
	}

	h->path = pp;
	h->index = 0;
	h->lastTaskID = 0;
	h->started = false;

	(*vfs_dir)->handle = h;
	(*vfs_dir)->f_path = (char *)path;   // same lifetime contract as files
	(*vfs_dir)->dops   = vfs_fs->dops;
	(*vfs_dir)->owner  = vfs_fs;
	return 0;
}

static int proc_read_dir(vfs_directory_t *vfs_dir, os64_dirent_t *entry)
{
	proc_dir_handle_t *h = (proc_dir_handle_t *)vfs_dir->handle;

	memset(entry, 0, sizeof(*entry));

	switch (h->path.type)
	{
		case PROC_NODE_ROOT:
		{
			// Walk kTaskList for the lowest visible task ID greater than the
			// last one we handed out. Cursor-by-ID rather than by index: the
			// list can grow between calls (a spawn), and an index would then
			// repeat or skip an entry. IDs only ever increase, so this is
			// stable — and it also sorts the listing, which an index does not.
			task_t *best = NULL;
			for (task_t *t = proc_first_task(); t != NULL; t = proc_next_task(t))
			{
				if (!proc_task_is_visible(t))
					continue;
				if (h->started && t->taskID <= h->lastTaskID)
					continue;
				if (best == NULL || t->taskID < best->taskID)
					best = t;
			}
			if (best == NULL)
				return 0;   // end of directory

			h->lastTaskID = best->taskID;
			h->started = true;
			entry->flags = OS64_DE_DIR;
			snprintf(entry->name, OS64_DIRENT_NAME_MAX, "%lu", best->taskID);
			return 1;
		}

		case PROC_NODE_TASK:
		{
			// The fixed file table, then the "thread" subdirectory last.
			if (h->index < (int)PROC_TASK_FILE_COUNT)
			{
				strncpy(entry->name, kProcTaskFiles[h->index], OS64_DIRENT_NAME_MAX);
				// Size 0 for every /proc file: the content does not exist until
				// something opens it, so any number here would be a guess. `ls`
				// prints 0; `cat` reads until EOF and never consults a size.
				entry->size = 0;
				h->index++;
				return 1;
			}
			if (h->index == (int)PROC_TASK_FILE_COUNT)
			{
				strncpy(entry->name, "thread", OS64_DIRENT_NAME_MAX);
				entry->flags = OS64_DE_DIR;
				h->index++;
				return 1;
			}
			return 0;
		}

		case PROC_NODE_THREADDIR:
		{
			// Every thread the task owns, walked through taskNext (the
			// per-task chain; prev/next belong to the run queues). h->index
			// is the caller's position, so each readdir call advances one
			// link — the list is short by nature and this keeps the handle
			// stateless beyond a counter.
			//
			// A thread that exits between two readdir calls simply stops
			// appearing; the walk re-runs from the head each time rather
			// than caching a pointer that could be freed underneath it.
			task_t *task = proc_find_task(h->path.taskID);
			if (task == NULL)
				return 0;
			thread_t *th = task->threads;
			for (int skip = 0; skip < h->index && th != NULL; skip++)
				th = th->taskNext;
			if (th == NULL)
				return 0;
			entry->flags = OS64_DE_DIR;
			snprintf(entry->name, OS64_DIRENT_NAME_MAX, "%lu", th->threadID);
			h->index++;
			return 1;
		}

		case PROC_NODE_THREAD:
		{
			if (h->index >= (int)PROC_THREAD_FILE_COUNT)
				return 0;
			strncpy(entry->name, kProcThreadFiles[h->index], OS64_DIRENT_NAME_MAX);
			entry->size = 0;
			h->index++;
			return 1;
		}

		default:
			return -1;
	}
}

static int proc_close_dir(vfs_directory_t *vfs_dir)
{
	if (vfs_dir->handle != NULL)
		kfree(vfs_dir->handle);
	kfree(vfs_dir);
	return 0;
}

// stat is readdir for exactly one name (vfs.h): fill the same os64_dirent_t
// for whatever the path names, file or directory.
static int proc_stat(const char *path, os64_dirent_t *entry, vfs_filesystem_t *vfs_fs)
{
	proc_path_t pp;
	(void)vfs_fs;

	proc_parse_path(path, &pp);
	memset(entry, 0, sizeof(*entry));

	switch (pp.type)
	{
		case PROC_NODE_ROOT:
			entry->flags = OS64_DE_DIR;
			strncpy(entry->name, "proc", OS64_DIRENT_NAME_MAX);
			return 0;

		case PROC_NODE_TASK:
			if (proc_find_task(pp.taskID) == NULL)
				return -1;
			entry->flags = OS64_DE_DIR;
			snprintf(entry->name, OS64_DIRENT_NAME_MAX, "%lu", pp.taskID);
			return 0;

		case PROC_NODE_THREADDIR:
			if (proc_find_task(pp.taskID) == NULL)
				return -1;
			entry->flags = OS64_DE_DIR;
			strncpy(entry->name, "thread", OS64_DIRENT_NAME_MAX);
			return 0;

		case PROC_NODE_THREAD:
		{
			task_t *task = proc_find_task(pp.taskID);
			if (task == NULL || proc_task_thread(task, pp.threadID) == NULL)
				return -1;
			entry->flags = OS64_DE_DIR;
			snprintf(entry->name, OS64_DIRENT_NAME_MAX, "%lu", pp.threadID);
			return 0;
		}

		case PROC_NODE_TASK_FILE:
		case PROC_NODE_THREAD_FILE:
		{
			task_t *task = proc_find_task(pp.taskID);
			if (task == NULL)
				return -1;
			if (pp.type == PROC_NODE_THREAD_FILE &&
			    proc_task_thread(task, pp.threadID) == NULL)
				return -1;
			// Size 0, for the same reason readdir reports 0 — see above.
			strncpy(entry->name, pp.name, OS64_DIRENT_NAME_MAX);
			return 0;
		}

		default:
			return -1;
	}
}

vfs_file_operations_t proc_fops = {
	.open  = proc_open,
	.read  = proc_read,              // dispatch: mem is live, the rest are
	.write = proc_write,             // snapshots via synthfs (see proc_read);
	.seek  = proc_seek,              // only the ctl write is a store
	.tell  = proc_tell,
	.close = synth_snapshot_close,   // mem's empty snapshot frees the same way
};

vfs_directory_operations_t proc_dops = {
	.open  = proc_open_dir,
	.read  = proc_read_dir,
	.close = proc_close_dir,
	.stat  = proc_stat,
};

// ── Mounting ────────────────────────────────────────────────────────────────

void procfs_mount(void)
{
	// The whole mount dance (why kRegisterFilesystem cannot be used, why bops
	// stays NULL, why the GUID stays zero) lives in synthfs_mount now — its
	// comments carried the doctrine with it.
	synthfs_mount("/proc", &proc_fops, &proc_dops, "processes as files");
}
