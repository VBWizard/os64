# os64 Syscall & Userland ABI

*The design record for the kernel↔userland contract: the register
convention, the dispatch machinery, ring-3 task lifecycle, and the agreed
(partly unbuilt) userland structure. This ABI is **ours, not Linux's** —
numbers and semantics are free to diverge; Unix ideas are adopted when they
are genuinely good (handles 1/2 mirroring stdout/stderr, `spawn` over a
fork/exec split), never for compliance's sake.*

## The register contract

```
RAX = syscall number                     (numbers: abi-to-be/syscall_numbers.h,
RDI, RSI, RDX, R10, R8, R9 = args 0-5     today kernel/include/syscall_numbers.h)
RAX = result
```

- **R10 stands in for RCX** as arg 3: the CPU burns RCX for the return RIP
  on `SYSCALL` (and R11 for RFLAGS).
- **Clobbered for the caller:** RCX, R11 (hardware), plus all C
  caller-saved registers — exactly the set a plain C call clobbers, so a C
  syscall stub needs no special saving. Callee-saved (RBX, RBP, R12-R15)
  are preserved. **An INLINE-ASM stub must SAY so**: the argument registers
  are in-out operands (`"+D"`, not `"D"`) and RDI/RSI/RDX/R8/R9/R10 are
  listed as clobbers, because the kernel zeroes them and an input-only
  constraint promises GCC the opposite. A stub that omits this works at
  `-O0` and silently breaks at `-O2` (abi/include/os64/syscall.h,
  2026-08-27 — fpu_demo was the first program built optimized).
- Interrupts are masked at entry by SFMASK (mandatory — see
  "Interruptibility" below). TODAY they stay masked for the whole syscall;
  that is a bring-up simplification, not the design — the committed design
  is interruptible syscall bodies, required before `read` lands.
- `syscall_numbers.h` must stay **preprocessor-only** (bare #defines): it
  is shared between C and assembly (the exit trampoline template).
- **Error convention (decided 2026-07-08; code change lands with the
  libos64 scaffolding):** syscalls return a VALUE:STATUS pair in
  **RAX:RDX** — SysV already returns 16-byte structs that way, so
  handlers are plain C: `return (sysret_t){value, 0};`. RDX == 0 means
  success; error codes get an enum in `abi/include/`. The full 64-bit
  value space stays clean (no reserved ranges), and the error check sits
  at the call site — no errno-style action at a distance. syscall.S needs
  no change (RDX already survives the exit path untouched); the ABI
  change is that RDX becomes defined output instead of clobber garbage.
  UNTIL that lands, the code uses the interim sentinels `0xFFFF...FF`
  (INVALID) / `0xFFFF...FE` (BAD_USER_DATA) — don't add syscalls that can
  legally return values in that range before the pair convention exists.

## Entry and exit (syscall.S) — the invariants

1. **Never touch the user stack in the entry path.** A hostile ring-3
   program can point RSP at garbage and execute `syscall`; a #PF before
   the kernel has a good stack double-faults. The user RSP is stashed
   GS-relative in CLS — safe precisely because IF is masked, so nothing
   else runs on this core between stash and reload.
2. The kernel stack comes from `CLS.kernel_rsp0`, kept in sync with the
   running thread by `tss_set_rsp0()` at every context switch.
   CPU accounting closes the ring-3 span only after this trusted stack is
   installed. The entry helper preserves the syscall number and arguments;
   the return helper preserves RAX and RDX before `sysretq`.
3. `sysretq` reloads CS/SS from STAR[63:48] and RFLAGS from R11 — the
   user's IF comes back on. (History: an earlier `retfq`-based return left
   ring 3 running with interrupts off. If you ever see an unpreemptible
   user task, someone resurrected that path.)
4. The per-core MSR block — STAR (selectors), LSTAR (`syscall_Enter`),
   SFMASK, **EFER.SCE** (without which `syscall` is #UD) — is programmed
   per core in `ap_initialization_handler`. The GDT layout SYSRET demands
   (user code = user data + 8, kernel data = kernel code + 8) is enforced
   by `_Static_assert`s there: a GDT reshuffle fails the build, not the
   first sysret.

### Interruptibility (committed design — the bodies open up before `read`)

Why entry masking is non-negotiable: a gate-based syscall (the old 32-bit
OS) got a known-good kernel stack from the TSS *atomically in hardware*,
so a trap gate could leave IF on and be interruptible from instruction
one. `SYSCALL` is faster precisely because it skips that: it changes
CS/SS and nothing else — the kernel arrives at CPL 0 **still on the
user's stack**, which ring 3 controls. An interrupt in that window pushes
a ring-0 frame onto hostile memory: double fault at best. SFMASK clearing
IF over the entry (and the symmetric exit window: between reloading the
user RSP and `sysretq`) is how every SYSCALL-based kernel closes that
hole.

Masking the whole syscall BODY, though, is just the bring-up shortcut.
Its costs arrive with real syscalls: a blocking `read` under IF=0
deadlocks (it sleeps waiting for an interrupt that cannot be delivered),
long syscalls add input latency, and — already true today — a long
syscall on the BSP collapses pending IRQ0 ticks into one delivery, so
`kTicksSinceStart` drifts. The design, standard for SYSCALL kernels:
**mask across entry, `sti` once kernel context is established, `cli`
before the exit unwind.**

Migration list (short, because `yield` already proves the hard part —
the scheduler context-switches mid-syscall today, on the syscall kernel
stack, via the pre-CR3-switch frame reads):

1. `sti` in `syscall_Enter` immediately after the user-context frame is
   built (the CLS user-RSP stash is consumed into the frame by then — the
   stash itself must stay inside the masked window); `cli` before the
   sysret unwind.
2. Move `g_saved_cr3`/`g_saved_cr3_valid` from per-CPU arrays to
   per-THREAD state — a thread preempted mid-syscall can resume on a
   different core, and per-CPU is then the wrong home (the CLS-scratch
   rule's cousin).
3. Audit handlers for "nothing can preempt me" assumptions. The user-CR3
   copy window is the known one; it becomes preemption-safe once its
   state is per-thread (the scheduler already saves/restores CR3 per
   thread).

Until this lands, treat every syscall handler as running with interrupts
off: no waiting on interrupt-delivered events, keep bodies short.

## The dispatcher (syscall.c) — the rules that bit us

- **`needs_cr3_switch` is false for every entry, on purpose.** Every task
  PML4's upper-half entries point at the KERNEL'S OWN page tables — shared,
  not copied — so under the user's CR3, ring 0 sees the entire kernel
  (kRenderer, the scheduler queues, the whole HHDM...) PLUS this task's
  lower half. Ring 3 is fenced off the kernel half by the U/S bit (kernel
  mappings lack PAGE_USER), not by absence. A handler therefore needs
  nothing the user CR3 can't see — switching to kKernelPML4 gains nothing
  (identical kernel view) and LOSES the user's buffers. Flipping
  to kKernelPML4 under a C handler is actively fatal: the thread's syscall
  kernel stack is a task-local VA that kKernelPML4 does NOT map, so the
  next C statement faults, the #PF handler pushes onto the same unmapped
  stack, and the machine triple-faults (write() proved this the first time
  the flag was exercised). A syscall that truly needs kernel context must
  switch STACK and CR3 together — `call_in_kernel_context`
  (task_exit_asm.S) is the proven pattern.
- **`user_ptr_arg_mask`: only mark args that ARE user pointers.** Unused
  argument registers carry ring-3 garbage — and right after a previous
  syscall, that "garbage" is kernel addresses our own clobber convention
  left behind. A blanket check-all-six rejects valid calls: write() was
  the first casualty (R10 held a leftover kernel pointer from yield(), so
  a perfectly valid write bounced with BAD_USER_DATA before the handler
  ever ran). The mask is correctness, not laziness.
- **User data crosses the boundary through the copy helpers only** —
  `copy_user_string` (NUL-bounded, byte-walked) and `copy_user_buffer`
  (length-exact). Both validate the range against USER_CANONICAL_MAX, the
  top of the canonical lower half, with overflow-safe arithmetic — inside
  `user_range_accessible`, the vetting step the copy helpers share, so the
  bound travels with the vetting instead of with each caller. (The bound
  is NOT kHHDMOffset: the gap between the two is non-canonical, and a
  ring-0 touch there is a #GP, a panic.) Their bytes move through
  `user_copy_in`/`user_copy_out` (user_copy.S): a page a sibling thread
  took away between the vetting and the copy answers `false`, as a
  refused range does, instead of a ring-0 fault (USER_COPY.md). They ferry through bounded kernel
  chunks
  (write() uses 512 bytes) so a user-supplied length can never become
  unbounded kernel stack use. The helpers run inside a "user-CR3 window"
  that re-opens the user address space if a (future) CR3-switched handler
  is mid-flight — safe today because the whole syscall runs masked; under
  the interruptible-bodies design (below) its safety moves to per-thread
  CR3 state instead.
- **The boundary tripwire:** the dispatcher records CR3 at entry and
  panics if a syscall tries to leave on a different one. Escaping to
  ring 3 with the kernel CR3 "works" (kernel maps are a superset) right up
  until it corrupts something unrelated — the panic names the culprit
  syscall instead.

## Current syscall inventory

| # | Name | Notes |
|---|---|---|
| 0 | `yield` | Genuine APIC self-IPI into the scheduler — same nesting/EOI semantics as the timer path. Returns immediately if nothing else is runnable |
| 1 | `debug_log(msg, flags)` | Copies a user string, logs `[user] ...`. flags bit `OS64_DEBUG_LOG_SERIAL` ALSO writes the line straight to the serial wire (panic's door) — an unredirectable beacon for harness markers, added the day a healthy logd claimed the log and starved the watching harness |
| 2 | `exit(code)` | Stores task->retVal, `task_exit()`, never returns |
| 3 | `write(handle, buf, len, timeout_ms)` | Dispatches on the handle tag. TCP honors finite patience: 0 polls, milliseconds round up to ticks, `OS64_WAIT_FOREVER` blocks. Queues while room exists; a full ring past the deadline returns progress or `OS64_ERR_TIMEOUT` if none. Nonempty writes on other handle types refuse finite waits. `os64_write` supplies forever; `os64_write_for` exposes the argument. See write's patience in [syscall_numbers.h](abi/include/os64/syscall_numbers.h) |
| 4 | `read(handle, buf, len, timeout_ms)` | Dispatches on the tag: console keyboard (blocks), pipe read end (honors poll/finite/forever patience; ready bytes and EOF precede timeout; 0 = EOF = no writers left), or file (short near end, 0 AT end — same contract, zero file-awareness needed). Returns bytes read |
| 5 | `spawn(path, argv, in, out, err)` | Launch child, return pid (non-blocking). in/out/err = caller's handles to install as child's 0/1/2, −1 = the caller's own 0/1/2 (the console at the console, its redirect when redirected). Stdio flows down; NO blanket handle inheritance, by design. Arguments are measured before they are copied: each under `OS64_SPAWN_ARG_MAX` (128 KiB), at most 512, a mebibyte in all with their pointers — past any of those the answer is `OS64_SPAWN_TOO_LONG` (−3), never a truncated argv |
| 6 | `wait(pid, *code)` | Reap a child: pid>0 = that child, 0 = first of any. Returns ended pid, writes exit code via out-param. Returns immediately if already dead |
| 7 | `pipe(int[2])` | Create pipe; [0]=read end, [1]=write end. Creator holds BOTH ends and must close its copies after handing them to children |
| 8 | `close(handle)` | Drop the handle. For pipe ends this is signalling (EOF/EPIPE refcounts); for files it closes (and may flush) the VFS file. THREE ANSWERS (`os64/file.h`): 0, the handle is gone and nothing was left undone; `OS64_CLOSE_NOT_COMMITTED` (-3), the handle is gone but what was written did not land — a FAT flush failed at close, or a file that judges what it is given (`/sys/console/font`) refused it; `OS64_CLOSE_DEFERRED` (-5; not -4, which is `OS64_INTERRUPTED` system-wide and means "call again"), the handle is gone but another thread of the task was mid-operation on it, so the real close is that thread's and its outcome went to the log (a spawn on another thread with the handle as a redirection is such an operation until the child owns its copy; after that the copy answers for itself and the parent's close answers 0); -1, no such handle (so a double-close is -1, never -3). The slot is freed before anyone can be told, which is why the middle answers are not "bad handle" |
| 9 | `open(path, mode)` | Open a file on the root fs, return a handle (≥ 3). mode: "r"/"w"/"a"/"c" for files, "u" = UPDATE an existing file in place (read+write, no truncate — hexedit's mode, 2026-08-22), "x" = atomically create a NEW file for writing and refuse an existing name, "d" for a DIRECTORY (readdir handle); NULL ⇒ "r"; validated at the boundary. File handles plug into read/write/seek/close AND spawn redirection (`prog < file` for free); dir handles plug into readdir/close only (spawn rejects them — a child's 0/1/2 are byte streams, and a directory is not one) |
| 10 | `seek(handle, offset, whence)` | Files only. whence = OS64_SEEK_SET/CUR/END (abi header). Returns the NEW absolute position (yes, better than lseek). SEEK_END+0 = file size |
| 11 | `readdir(handle, entry*)` | Next entry of an open directory (handle from open(path,"d")) as an os64_dirent_t (abi/include/os64/dirent.h): name + size + DIR flag in ONE call, no per-entry stat dance. Returns 1 = entry delivered, 0 = end (sticky), sentinel on error. The dirent is ALSO the kernel VFS dops->read contract — fs-specific structs (FILINFO etc.) never cross the seam, so ls survives the root fs changing under it |
| 12 | `map(len)` | THE heap primitive (no brk/sbrk, ever — ratified): a fresh anonymous region, page-rounded, demand-paged, GUARANTEED zeroed, with an unmapped guard page after it. Returns the base. Region VAs are never reused (stale pointers always fault) |
| 13 | `unmap(base)` | Release an ENTIRE map() region — exact live base only (not the middle, not twice, not a code segment). Frees only pages actually touched; the VMA and its guard gap's tripwire semantics remain |
| 14 | `getcwd(buf, len)` | Copy the task's cwd (canonical absolute — chdir guarantees it) to user space; returns its length. Kernel-owned "here": every path-taking syscall (open, opendir via mode "d", spawn, chdir) resolves relative paths against it |
| 15 | `chdir(path)` | Resolve against cwd, CANONICALIZE (".."/"." collapse in vfs_canonicalize_path — the one place path hygiene happens), validate the target exists and is a directory via the real fs, store. Failure moves nothing. Children inherit cwd at spawn — which is why cd is a shell builtin, as it has been in every shell since the beginning |
| 16–22 | *(reserved)* | The GUI block (window create/destroy/surface/present, event poll/wait, screen info) — numbers assigned in GRAPHICS.md before stat arrived; reserved means reserved |
| 23 | `stat(path, entry_out)` | Fill one `os64_dirent_t` (the SAME struct readdir yields — stat is readdir for exactly one name; POSIX's separate `struct stat` is a fork os64 declines) for whatever `path` names, file or directory, without opening it. Resolves against cwd, routes through the mount table, per-fs via `dops->stat` (FAT: `f_stat`, root synthesized; ext2: inode resolve). 0 = filled; negative = nothing there. First consumer: husk's PATH search |
| 24 | `reap(*code)` | The wait that doesn't wait: collect any one dead child NOW, or return 0 = "nobody has died" as an ordinary answer. Husk calls it at every prompt — a shell buries its own dead |
| 25 | `sleep(ms)` | Park AT LEAST `ms` milliseconds; ms→ticks converts at the boundary, rounding UP to the live tick interval. `sleep(0)` = documented free yield. Returns 0, always (EINTR semantics wait on the SIGNALS.md ruling) |
| 26 | `ticks(out)` | Fill `os64_ticks_t`: monotonic ticks since boot + the active tick rate. The stopwatch, not the calendar |
| 27 | `memory(out)` | Fill `os64_memory_t`: one physical-memory snapshot under the allocator lock; every field's meaning fixed forever (see the header — that sentence took Linux 22 years) |
| 28 | `printat(x, y, str)` | The widget plane: park a string at an absolute console cell — no cursor motion, no wrap, no scroll, clips at the edge. OUTSIDE the future VT stack by doctrine (the corner clock survives an F3) |
| 29 | `time(out)` | Fill `os64_time_t`: UTC epoch seconds, configured zone offset, sub-second tick phase — one snapshot. The CALENDAR lives in libos64 (`<os64/date.h>`), exactly the split Unix landed on the third try |
| 30 | `setenv(key, value)` | Set (NULL value = remove) one variable in the CALLER's env block. Visible to own getenv immediately, inherited by children spawned AFTER — env flows down at spawn, never sideways, which is why `export` is a husk builtin |
| 31 | `klog_read(entries[], max)` | Consume up to `max` kernel log entries, oldest-first across every core. Reading CLAIMS the log (kernel serial drain stops) — claim is a heartbeat, lapses seconds after the reader dies, and EXCLUSIVE since 2026-08-04: a second live reader is refused (two readers = the log dealt randomly into two files) |
| 32 | `sync(handle)` | Commit a written file: bytes AND the directory entry holding its length (FAT keeps length in memory until sync/close — an appended-to file reads EMPTY to everyone else until this). logd's syscall |
| 33 | `thread(entry, arg, exit_stub, name, stack_bytes)` | Second line of execution in THIS task (shared everything). Returns a HANDLE: read = join (blocks, yields the int64 return value), close = detach. No wait/detach verbs — the handle model already means all three. `name` is what the thread is for, NULL or "" for unnamed: printable ASCII, at most 63 bytes (`os64/thread_name.h`), copied at the call; one that breaks the rule refuses the call (-1, or -2 when unreadable) and no thread is made. `stack_bytes` is the ring-3 stack's size: 0 for the default 1 MiB, or from that up to 16 MiB (`THREAD_USER_STACK_MAX`), given exactly (rounded up to a page) or refused (-1) with no thread made, never given less, whether the size breaks the rule or the machine cannot give it (WORKERS.md § The thread's stack). All five registers mean something: a caller passing fewer hands the kernel whatever R10 or R8 held |
| 34 | `thread_exit(retval)` | End the CALLING thread, recording retval for whoever reads its handle. Main thread returning still ends the whole task (exit means exit — Chris's ruling, 2026-08-02) |
| 35 | `unlink(path)` | os64's ONE removal verb: file or EMPTY directory (Plan 9's `remove()`, not POSIX's unlink/rmdir scar — ratified 2026-08-04, no rmdir ever). Refused, not half-done: read-only fs, missing path, non-empty directory. rm's `-r` is this verb depth-first |
| 36 | `mkdir(path)` | Create a directory, one atomic call — what took Unix until 4.2BSD (V6's mkdir(1) was setuid-root mknod+2×link, a crash away from fsck). Mount-routed via `dops->mkdir`; refused on read-only fs, missing parent, name taken |
| 37 | `net_dial(dest)` | Open a network conversation described by an `os64_netdest_t`; returns a handle that read/write/close speak to like any other. The verb is Plan 9's `dial`, kept because it says what it does |
| 38 | `sync_all()` | The broom: commit every open file's bytes AND directory entries. No arguments, because "everything" needs none |
| 39 | `shutdown(verb)` | The ordered descent — retire logd, sync everything, FLUSH CACHE the drives, power off. Does not return. 0 = power off; 1 is reserved for reboot |
| 40 | `taskid()` | Who am I. V1 had it in 1971, before pipes; the answer belongs in a register because the asker is already in the kernel's doorway. (`/proc/self` is the other spelling, resolved at open time.) Spelled `taskid`, not `getpid`, since 2026-08-24 — os64 runs TASKS, and the Unix noun read as per-*process* to a caller who needed per-thread. PER-TASK: every thread of a program gets the same number |
| 41 | `set_time(epoch)` | Replace the running UTC wall clock. The monotonic tick clock is untouched, so intervals never jump when an operator corrects the calendar |
| 42 | `heap_report(ptr)` | Where the CALLER's malloc publishes its `os64_heap_report_t` (abi/os64/heap.h); 0 withdraws it. The kernel only remembers the address — procfs reads it through the task's own page tables when somebody opens `/proc/<id>/heap`. The one place a ring-3 subsystem supplies the CONTENT of a kernel-rendered file, because a heap's shape is known only to the allocator that owns it |
| 43 | `rename(oldpath, newpath)` | The frozen two-argument legacy call: give a file a different name, possibly in another directory of the SAME filesystem. Existing regular destinations are replaced; ext2 does that atomically, while FAT retains its remove-then-rename window. Refused, never surprising: cross-filesystem (that's a copy — userland's job, Unix calls it EXDEV), a directory on either side of a replacement, an open DIRECTORY on either side, or a directory moved into its own descendant. Open FILES are fine in BOTH roles (2026-08-16): a reader holds an inode, not a name, and a file REPLACED while someone reads it survives nameless on ext2's orphan chain until they close — which is how a RUNNING program's own binary gets replaced underneath it. Trailing registers are ignored forever so already-built two-argument callers keep exactly this behavior |

| 51 | `pty_resize(master, cols, rows)` | Resize GRID/STREAM; 0 on success, -1 for invalid handle/mode/geometry, `OS64_PTY_ERR_HISTORY_BUDGET` (-3), `OS64_PTY_ERR_NO_MEMORY` (-5), or `OS64_PTY_ERR_BUSY` (-6). Refusal makes no change from this call. Successful geometry changes notify interested seats with SIGWINCH |
| 52 | `mount(what, where, flags)` | Put a partition into the namespace. `what` is a GPT partition name or dashed GUID — never a device path (a name travels with the disk; PARTLABEL is where Linux ended up and os64 starts). `where`'s PARENT must exist; the point itself is the mount table's (Plan 9's view — DIVERGENCES); NULL/empty `where` mounts at the partition's own GPT label, the same derivation a one-token mounts.conf line gets. `flags` = OS64_MOUNT_* bits (RO mounts with the write verbs absent from birth; an unknown bit is BAD_ARGS, never silently less than asked). Any partition the verb can name is mountable — the deliberateness IS the naming; the conservative default lives in the boot policy (/etc/mounts.conf, or the authored-GUIDs sweep when absent). Returns os64/mount.h codes verbatim — each refusal has its own number because "busy" and "no such partition" demand different next moves |
| 53 | `unmount(where)` | Take a mount out of the namespace. Refuses "/", the synthetics (/proc,/sys,/dev), and BUSY (open files + open dirs + any task's cwd inside). Sound against in-flight opens via the vfs path gate: the dispatcher runs every path-op syscall as a reader, unmount is the one writer (vfs.h) |
| 54 | `rename_with_flags(oldpath, newpath, flags)` | The policy-bearing rename door. `OS64_RENAME_NOREPLACE` atomically refuses when `newpath` exists. `OS64_RENAME_REQUIRE_ATOMIC_REPLACE` replaces an existing destination only if the filesystem can do so without first unlinking it: ext2 succeeds, FAT refuses and preserves both names; either filesystem renames when the destination is absent. The modes are mutually exclusive and unknown bits are refused. This is a separate syscall because syscall 43 never required callers to clear its unused third register |
| 57 | `gui_window_set_min_size(handle, width, height)` | Owner-only minimum content dimensions; zero uses the default resize floor, limits must fit the reserved canvas, and a too-small window grows with a resize notification. See [WINDOW_MINIMUM_SIZE.md](WINDOW_MINIMUM_SIZE.md) |
| 59 | `micros()` | Microseconds since boot, in RAX — the same stopwatch as `ticks` with a finer face, read from the TSC at the boot-calibrated rate. No pointer, no struct: one number in the unit the caller wants. Counts what the tick clock loses under load; the two drift by exactly those lost ticks (`os64/ticks.h`). First consumer: `ping`'s milliseconds (ARRIVAL_WAKE.md) |
| 60 | `pty_history(master, lines)` | GRID-only retention of 0..10000 additional rows. 0 on success; -1 invalid arguments/handle/mode, -3 history quota full, -5 allocation refused, -6 repeated concurrent reconfiguration. Preserves live cells and newest retained rows; no SIGWINCH. See [TERMINAL_CONTRACTS.md](TERMINAL_CONTRACTS.md) |
| 61 | `pty_viewport(master, header, cells, max_cells, first_line, epoch)` | Coherent 72-byte metadata plus a bounded viewport prefix; returns cells copied. Stable line IDs clamp evicted anchors; stale epochs select live view. GRID only; -1 invalid arguments/handle/mode, -2 bad user memory, -5 scratch allocation refused. Zero capacity polls metadata |
| 62 | `gui_window_focus(handle)` | Owner-only raise/focus; restores a minimized ordinary window within its stacking band. Desktop and popup windows refuse. Returns 0 or the existing `OS64_GUI_ERR_*` vocabulary; see [TERMINAL_CONTRACTS.md](TERMINAL_CONTRACTS.md) |
| 63 | `gui_event_wait_any(out_handle)` | Nonconsuming readiness for task-owned windows; 1 plus handle, or GUI error. One waiter per window, BUSY on conflict, round-robin selection; see `os64/gui.h` |
| 64 | `gui_window_get_content_rect(handle, out_rect)` | Owner-only screen-space content snapshot using current decoration insets; 0 or GUI error |
| 65 | `gui_window_set_title(handle, title, flags)` | Owner-only rename. The title crosses as create's does — `OS64_GUI_TITLE_MAX` with its NUL, refused (BAD_ARGS) when over-long or unreadable, never cut — and `flags` (`OS64_GUI_WINDOW_TITLE_UTF8` or 0) replaces the window's title encoding; any other bit is BAD_ARGS. Repaints the titlebar only. 0 or GUI error; see `os64/gui.h` |
| 67 | `bell()` | A new BELL, as a handle: one bit to wait on, for a thread another thread of its program must wake. `read` waits for a ring under read's patience (1 when rung, which consumes it; `OS64_ERR_TIMEOUT`; `OS64_INTERRUPTED`; 0 when closed under the wait), `write` rings and never blocks, `close` wakes a parked waiter. A ring made before the wait is kept; two are one. One waiter at a time, and never given to a spawned child. `os64/bell.h` in libos64 |
| 79 | `gui_corner_place(handle, options, right, top)` | Anchor an owned ordinary window, opt it out of Alt+Tab, or request a compact attention indicator for a pending storage alert. Returns 1 when another app has focused fullscreen, 0 otherwise, or a GUI error. The separate return-focus option restores the most recently focused other app. |
| 16-22 | GUI (reserved) | See GRAPHICS.md "The userland boundary" — create/destroy/get_surface/publish/event_poll/screen_info/event_wait |

**The environment block** (`abi/include/os64/env.h`): every task's env rides into
its address space read-only at `TASK_ENV_VIRT` and reaches `main()` as the third
argument (launch.S also stashes it for `os64_getenv`). Layout is ABI: a
12-byte header (`page_count`, `count`, `data_end`) then packed `key\0value\0`
pairs — real string keys, no `KEY=VALUE` re-splitting, no fixed-width slots.
The kernel seeds `PATH=/bin`; husk walks colon-separated PATH entries at spawn
(V7's gift — before 1979, Unix shells hardcoded `/bin`).

File syscalls (open/seek, and read/write/close on file handles) run their VFS
work under kKernelPML4 via `call_in_kernel_context` — the ELF-load-in-spawn
lesson generalized: disk I/O bottoms out in DMA structures only the kernel
tables map. Params + bounce buffers ride in kmalloc'd (HHDM) blocks, never on
the syscall's task-local stack. The one asymmetry: closing a file from the
task-exit path is ALREADY in kernel context, and re-entering
call_in_kernel_context from the kernel interrupt stack would reset RSP onto
the live frames — handle_file_object_close checks CR3 and calls straight
through in that case.

## Ring-3 task lifecycle

**Startup handoff (register-based, and already built):** os64 does NOT use a
SysV-style initial stack (argc/argv/envp/auxv pushed as a block). Instead
`task_create()` latches the new thread's entry registers directly —
`RDI=argc`, `RSI=argv` (the argv blob is built and mapped at
`TASK_ARGV_VIRT`=0x6f000000 with task-space pointers), `RDX=envp`
(`TASK_ENV_VIRT`) — which is exactly the SysV *calling* convention for
`main(argc, argv, envp)`. So the `launch` stub does nothing but pass those
registers through to `main`; the initial user stack carries ONLY the return
address to the exit trampoline (below). When no args are given, the kernel
synthesizes `argc=1, argv[0]=path`. (Historical footgun: an early `launch`
zeroed RDI/RSI/RDX and discarded the whole handoff — a stub must PRESERVE
them.)

**Birth:** `task_create()` loads the ELF (demand-paged via VMAs), builds
the user stack, and seeds its initial return address with
`TASK_EXIT_TRAMPOLINE_VIRT` — a user-mapped, **read-only + executable**
page holding a few bytes copied from the kernel's
`user_exit_trampoline_template`. A `_start` that plainly `ret`s lands
there at CPL 3 and executes: `mov rdi, rax` (exit code = return value),
`mov eax, SYSCALL_EXIT`, `syscall`. Design constraints that keep this
working: the template stays position-independent (it runs at a different
VA than it was assembled at — no absolute references, RIP-relative jumps
only) and the page is mapped without PAGE_WRITE (a program cannot scribble
on its own exit path). Kernel threads use the simpler ring-0 trick — their
stacks are seeded with `task_exit_with_retval` directly, since ring 0 may
return into kernel text; ring 3 cannot, which is the whole reason the
trampoline exists.

**Death:** `syscall_exit` → `task_exit()`, which switches to the per-core
kernel interrupt stack and kKernelPML4 in one asm block and `call`s a
noinline continuation — the never-touch-a-C-local-across-the-switch recipe
(CLAUDE.md, context-switching chapter) — marks task and thread exited,
and yields away for good. The thread lands in qZombie; reaping happens via
`task_reap_eligible_zombies` / parent wait. Anything that gives tasks
kernel-visible resources (GUI windows!) must hook its teardown into this
path BEFORE the address space is torn down — see GRAPHICS.md's "windows
die before pages."

## Adding a syscall (recipe)

1. Number in `syscall_numbers.h` (keep the header preprocessor-only).
2. Handler in syscall.c. TODAY: static, uniform 6-arg signature, `(void)`
   the unused args. DECIDED (2026-07-08; lands together with the RAX:RDX
   refresh): natural typed signatures — `sysret_t sys_write(uint64_t
   handle, const void *buf, size_t len)` — cast into the uniform table
   type by SYSCALL_DEFINE, Linux-style. Safe by construction on our one
   target ABI: the dispatcher always loads six argument registers, and a
   three-parameter callee reading three is exactly what SysV promises.
   User data in via the copy helpers only.
3. `SYSCALL_DEFINE(NUM, "name", fn, false, PTRMASK)` — the `false` is the
   CR3 flag; read its DANGER comment before ever passing true. PTRMASK
   marks exactly the pointer args, nothing more (see above for why).
4. A ring-3 test fixture exercising it in the post-boot phase (the
   fixtures are the ABI's regression suite), and VERIFICATION.md's greps
   stay green.
5. A `libos64` wrapper once userland scaffolding exists.

## The userland plan (agreed 2026-07-05, unbuilt — the shell-first roadmap)

- **Layout (in this repo):** `abi/include/` — the kernel↔userland contract
  headers (syscall numbers, handoff spec; deliberately OUTSIDE kernel
  source, the old OS proved referencing kernel headers from userland is
  ugly); `userland/{libos64, start, apps/<app>}`; one makefile above all.
- **Names:** the startup stub is **`launch`** (`userland/start/launch.S`)
  — not crt0; the library is **libos64**, headers `<os64/...>`.
- **The fence rule:** the kernel may ship user-runnable code only if its
  entire vocabulary is kernel ABI (the exit trampoline qualifies: three
  instructions, all ABI). Anything speaking *library* vocabulary gets
  linked into the binary from userland.
- **Process model:** BOTH patterns are first-class (decided 2026-07-08):
  `spawn(path, argv)` + `wait` as the everyday app-launch path, AND a
  fully supported fork/exec split — fork/exec earns its keep for the
  cases spawn can't express (set up the child's world — handles, pipes,
  environment — in the child itself, then exec). The unfinished fork
  register-load path (SCHEDULER.md, `justForked`) is where that work
  starts.
- **Order:** scaffolding (abi/ + launch + libos64 + hello) →
  **interruptible syscall bodies** (the migration list in
  "Interruptibility" above — a HARD GATE: the next step deadlocks without
  it) → console `read` (line-discipline design first: keyboard events →
  char stream, where echo lives) → spawn + wait → **the shell** (~200
  lines; review the old 32-bit kshell first — Chris liked how it worked)
  → per-task handle table + open/close/seek, with **pipes as the first
  handle type** (Unix small-utilities-composed-by-pipes is the stance;
  `ls` is an app, not a builtin).
- PIE-by-default with loader-assigned per-binary bias is planned (debug
  ergonomics: unique addresses per binary).

## Deferred debts (all commented at their sites)

**Interruptible syscall bodies** (the "Interruptibility" section — hard
gate before `read`, also queued in the roadmap order above); a
#DF IST emergency stack (turn stack-death triple faults into panics);
drop IOPL=3 for ring 3 once fixtures stop using `out`; the page-0/VA-0
NULL guard (MEMORY.md).

Resolved-in-design, code pending (land with the libos64 scaffolding):
the RAX:RDX error convention and natural typed handler signatures (both
above).

### Memory-protection hardening (discussed 2026-07-08)

The shared kernel upper half (every task PML4 points at the kernel's own
tables, U/S-protected) is a DELIBERATE, sound decision for os64's threat
model — we run our own binaries; there is no untrusted multi-tenant code.
It is NOT a debt. What Meltdown/KPTI unshared it for (a speculative
side-channel) is out of scope. But the audit that discussion triggered
found three real items:

1. **`mp_schedStack` is mapped USER** (`scheduler.c` scheduler_init,
   flag `0x7`) — a per-core kernel scheduler stack, at its HHDM VA, is
   ring-3 read/writable because PAGE_USER is set. Almost certainly a
   paste from the user-stack mapping path. Should be `0x3`
   (PRESENT|WRITE, no USER). An actual hole (ring 3 scribbling live
   kernel scheduling state), hobby-scale only because we run trusted
   code. **Cheapest real fix in the kernel — one digit.**
2. **SMEP** (CR4 bit 20) is not enabled. Without it a corrupted kernel
   function pointer aimed at a user-half page executes attacker code at
   CPL 0; with it that faults. The kernel never legitimately executes
   user pages (the exit trampoline is user-MAPPED but runs at CPL 3), so
   this is nearly free. Enable per-core in the same MSR block as
   EFER.SCE (ap_initialization_handler), **gated on
   `CPUID.(07H,0):EBX` bit 7** — detected, not assumed (AMD Zen+ and
   Intel Ivy Bridge+ have it; a feature-less VM must degrade, not #GP).
3. **SMAP** (CR4 bit 21, `CPUID.(07H,0):EBX` bit 20) — the hardware
   backstop against stray kernel↔user access. Higher cost: every
   deliberate user access must bracket with `stac`/`clac` or the kernel
   faults itself. The copy helpers (`copy_user_string`/`_buffer`) are
   already the hand-rolled chokepoint this would formalize, so it's a
   discipline-wide change, not a missing protection. Deferred with intent;
   the gate was the copy routines being the ONLY user-access path, which
   they are since USER_COPY.md (2026-11-27): the bracket goes around
   `user_copy_in`/`user_copy_out` (DEBTS has the row).

## Failure fingerprints (symptom → cause)

- **#UD on a task's first `syscall`:** EFER.SCE not set on that core —
  the per-core MSR block didn't run there.
- **#GP on the first sysret:** GDT layout no longer satisfies SYSRET's
  selector math — the static_asserts were bypassed or the GDT reshuffled.
- **Triple fault on the first C statement of a handler:** someone set
  `needs_cr3_switch=true` without a stack switch.
- **Valid syscall bounces with BAD_USER_DATA, handler never runs:** the
  ptr mask marks a non-pointer arg; leftover kernel addresses in unused
  arg registers are being "validated."
- **`entered on CR3 X but is leaving on Y` panic:** the named handler (or
  something it called) switched address spaces and didn't restore —
  exactly what the tripwire exists to catch.
- **User task runs unpreemptible (IF=0 at ring 3):** a return path that
  doesn't restore RFLAGS from the frame/R11 — the retfq ghost.
- **Wild jump when a user program's main returns:** the exit trampoline
  page wasn't seeded/mapped, or the template grew an absolute reference
  and stopped being position-independent.
