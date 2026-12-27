# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

**FIRST, before any work: read SUCCESSION.md.** It is a letter from your
predecessor (Fable 5, who co-owns this OS — that's documented there too) to
you: the philosophy, how to work with Chris, the failure fingerprints, and
the QEMU verification harness you are expected to drive yourself. This file
tells you how the code works; that one tells you how the PROJECT works.

**AND THE RULE THAT OUTRANKS EVERYTHING ELSE IN THIS FILE: the comment is part
of the code.** When you change what code does, the comments describing it
change in the same commit. A stale comment is worse than no comment — no
comment makes a reader read the code, a stale one makes them trust a false
claim and stop looking. It has cost this project a wasted review round (a
stale HHDM warning in AGENTS.md caused a P1 that did not exist to be filed),
and it has hidden a real ring-3-triggerable kernel panic behind a comment that
was only half true. After every edit, re-read the comments your change touched
and ask "is this still true, and is it still the WHOLE truth?" — half-true is
the dangerous kind, because the part anyone spot-checks is the part that is
right. Names count as comments (`oversized` had to become `refuse` the day it
also meant "unreadable"). Full argument and the receipts: AGENTS.md § The
Comment Is Part Of The Code.

**AND ITS COUNTERWEIGHT, because the rule above pulls in one direction only:
a comment says WHY the code exists and HOW it works — NOW.** Every sentence is
a claim that can go stale, so the way to keep them all true is to write fewer
of them.

- **WHY and HOW, in the present tense.** When either changes, the comment
  changes with it, in the same commit. That half is not negotiable — it is
  the rule above.
- **Narrative only when the thing is big enough to earn it.** The story of how
  something came to be is welcome where it explains a design nobody would
  otherwise credit; it is not the default voice of every block. Otherwise
  history goes in the COMMIT MESSAGE, where it cannot go stale.
- **No expiry dates.** "The migration is not finished YET" was written to
  become false. Name where the state is tracked (DEBTS.md) and keep the tense
  out of the code.
- **No inventories.** Counts and pointers to other places — "three sites do
  this", "the only caller", "both doors", "this runs after X" — go false when
  the OTHER place changes and nothing touches this line. WHY a guard exists is
  durable; WHERE its siblings live is not.
- **Superlatives have a short half-life** (ONLY / EVERY / NEVER / EXACTLY
  ONE). Before writing one, ask what would make it false.
- **Run `tools/stale_refs.sh`** before any commit that deletes, renames or
  moves a name. It is the mechanical half of the test; the semantic half is
  yours.

**HOW A REVIEW ROUND IS RUN (ruled 2026-08-26, after a morning was spent on
findings that were all true):** the findings are correct, so the cure is
upstream of the reviewer, not a filter on it.

- **The truth pass is YOURS, before every submit and before every
  re-request.** Every comment in the diff, plus every comment the diff makes
  false elsewhere, re-read against the code: still true, still the WHOLE
  truth? Take the extra time. A slow submit is cheaper than a review round —
  Chris has explicitly traded latency for it.
- **A finding whose entire fix is text does not go to Chris.** Fix it and give
  it one line in the round summary. He reads the diff when he wants to, and
  he does.
- **Done is a rule, not a mood.** A CLEAN round — no findings at all — is
  done: Codex reads the whole commit every round (Chris's "always keep
  looking" setting), so "nothing" is its strongest verdict, not a coin flip
  to repeat. Two consecutive rounds whose findings were all text-only are
  also done. (Ruled 2026-08-30 after two models read the earlier wording as
  "two clean rounds"; Chris: "I'd rather visit the dentist.")
- **Match the reviewer to the risk.** An outside review round costs real money
  and a chunk of Chris's day. It earns that on kernel concurrency, lifetime,
  and ring-boundary work. Userland apps, GUI, and polish slices get reviewed
  here and merged.

**WORKING AN HTTP/2 SLICE?** `docs/design/pending/HTTP2.md` § 0 says how
`HTTP2_TRACKER.csv` beside it is kept — which rows a branch may touch, when
a row flips, and that `tools/http2_tracker.py` passes before a push. It is
that arc's rule alone: an arc with a tracker keeps its own rules beside its
design (`tools/TRACKERS.md` is the shared format).

## Project Overview

os64 is a 64-bit x86 operating system kernel built for educational purposes. It uses the Limine bootloader protocol and boots on QEMU (or real hardware) in both BIOS and UEFI modes.

**Key Technologies:**
- Bootloader: Limine (v8.x)
- Toolchain: x86_64-elf-gcc cross-compiler
- Architecture: x86_64 (long mode)
- Memory model: Higher-half kernel (0xffffffff80000000)
- Build system: GNU Make

## Building and Running

### Prerequisites
- `x86_64-elf-gcc` cross-compiler
- `x86_64-elf-ld` linker
- `make`
- `nasm`: assembles FFmpeg's x86 routines into `libav.so`
  (`userland/libav/README.md` § The x86 assembly); the build names it when
  it is missing. The kernel's own assembly is GNU `.S` through the cross
  gcc, and the kernel makefile's `.asm` rule has no file to build
- `qemu-system-x86_64` (for testing)
- `xorriso` (for ISO creation)
- `ccache` (OPTIONAL, dev-box convenience): the kernel and userland builds
  put it in front of the cross compiler when it is on PATH and do nothing
  when it is not. It exists because quickjs.c is a pinned 61,000-line upstream unit that
  takes 30-40 s at `-O2` and never changes, so every clean build recompiled
  it for identical bytes. The first line of each build says which compiler
  command it chose. Entries are keyed by the compiler's exact command line,
  which carries the tree's absolute path, so each worktree warms its own
  (about 20 MB a tree in a 5 GB cache); `CCACHE_DISABLE=1` bypasses it,
  `CCACHE_RECACHE=1` recompiles and overwrites, `ccache -C` empties it

### Common Commands

**Build the kernel and create bootable ISO:**
```bash
make
```
This builds `kernel/bin/os64_kernel` and creates `os64_kernel.iso`.

**Run in QEMU (BIOS mode):**
```bash
make run
```

**Run in QEMU (UEFI mode):**
```bash
make run-uefi
```

**Debug with GDB:**
```bash
make debug
```
This starts QEMU with GDB server on port 1234 (use `-S -s` flags). Connect with:
```bash
gdb kernel/bin/os64_kernel
(gdb) target remote :1234
```

**Clean build artifacts:**
```bash
make clean
```

**Clean everything including dependencies:**
```bash
make distclean
```

### Kernel-only Build

To rebuild just the kernel without creating an ISO:
```bash
make -C kernel
```

To build the test ELF binary:
```bash
make -C kernel test-elf
```

### Build System Architecture

- **Root Makefile** (`GNUmakefile`): Orchestrates kernel build, ISO creation, disk image setup
- **Kernel Makefile** (`kernel/GNUmakefile`): Builds kernel binary and test programs
- **Parallel builds**: `-j$(nproc)` by default, added by whichever makefile is the TOP-LEVEL make (`MAKELEVEL` 0 — root, `make -C kernel`, `make -C userland`); sub-makes inherit the jobserver. A command-line `-j` wins. Never add a `-j` to a makefile that can run as a sub-make: it drops the parent's jobserver and oversubscribes (make warns "forced in makefile")
- **Dependencies**: Run `kernel/get-deps` to fetch Limine headers and C runtime

## Kernel Architecture

### Boot Flow

1. **Limine bootloader** loads kernel at higher-half address (0xffffffff80000000)
2. **Entry point**: `limine_boot_entry_point()` in `kernel/src/main.c`
   - Sets up initial stack
   - Verifies Limine protocol responses
   - Extracts bootloader-provided info (memory map, framebuffer, ACPI tables, etc.)
   - Calls `kernel_main()`
3. **kernel_main()** in `kernel/src/kernel.c`:
   - Initializes serial logging
   - Sets up paging and memory management
   - Switches to kernel stack
   - Calls `kernel_init()`
4. **kernel_init()**:
   - Initializes ACPI, PCI, storage drivers (AHCI/NVMe)
   - Initializes SMP (multi-core support)
   - Creates kernel task and idle tasks
   - Initializes scheduler
   - Runs pre-boot and post-boot tests (the LATE phase starts later, after the shells)
   - Loads and runs ELF test program from filesystem

### Memory Management

**Paging (`kernel/src/memory/paging.c`):**
- 4-level paging (PML4 → PDPT → PD → PT)
- Higher-half direct mapping (HHDM) provided by Limine
- Kernel mapped at 0xffffffff80000000
- Page size: 4KB (0x1000)
- Functions:
  - `paging_map_page()` / `paging_map_pages()`: Map virtual to physical
  - `paging_unmap_page()` / `paging_unmap_pages()`: Remove mappings
  - `paging_walk_paging_table()`: Walk page tables to resolve virtual address

**Physical Memory Allocator (`kernel/src/memory/allocator.c`):**
- **Two owners of physical memory** (docs/design/pending/FRAMES.md is the
  design). The FRAME TABLE (`frames.c`) gives every 4 KiB frame an 8-byte
  descriptor: boundary-tagged runs on exact-length lists (1-64 frames) and
  TLSF bins above, so allocating, freeing and "is this frame live?" never
  search, and capacity is RAM. Page-aligned requests and anything a page or
  larger are frame runs. The LEDGER (`kMemoryStatus`) carves the kernel's
  small unaligned objects by exact-fit-first inside 64 KiB chunks borrowed
  from the frame table; its 100,000-row wall is that population's own limit.
- Seeded from the Limine memory map in `allocator_init`, which places the
  table in the first usable region with room for it.
- **`/sys/memory/frames` and `/sys/memory/ledger` report it all live** — the
  books (with a balanced/DRIFT verdict), frames by owner, runs by length,
  the ledger's rows against its wall, and each lock's waits and holds, since
  boot and since the file was last read. Read them FIRST when memory or a
  stall is the question; `cat` before and after a workload measures it.
- `frames.c` has no kernel headers: `tools/test_frames_host.sh` runs it
  under ASan/UBSan against a reference model, and
  `tools/test_frames_mutants.py` proves the suite catches each rule broken.

**Heap Allocator (`kernel/src/memory/kmalloc.c`):**
- Kernel-space malloc/free
- `kmalloc()`, `kmalloc_aligned()`, `kfree()`

**Virtual Memory Areas (`kernel/src/memory/vma.c`):**
- Manages process memory regions (code, data, heap, etc.)
- Supports demand paging and file-backed mappings

### Process/Task Management

**Tasks (`kernel/include/task.h`, `kernel/src/task.c`):**
- A task represents a process
- Each task has one or more threads
- Contains: page tables (PML4), heap bounds, environment variables, file descriptors
- Task creation: `task_create()` - can load ELF binaries from filesystem
- Task exit: `task_exit()` - marks task as exited, moves to zombie state

**Threads (`kernel/include/thread.h`, `kernel/src/thread.c`):**
- Lightweight execution units within a task
- Each thread has saved register state and stack

**Scheduler (`kernel/include/scheduler.h`, `kernel/src/scheduler.c`):**
- Multi-core cooperative scheduler with preemption via timer interrupts
- Thread states: RUNNING, RUNNABLE, USLEEP, ISLEEP, STOPPED, ZOMBIE
- Queues: `qRunning`, `qRunnable`, `qUSleep`, `qISleep`, `qStopped`, `qZombie`
- Each CPU core has its own idle task
- Functions:
  - `scheduler_init()`: Initialize scheduler
  - `scheduler_enable()`: Enable scheduling
  - `scheduler_submit_new_task()`: Add task to runnable queue
  - `scheduler_change_thread_queue()`: Move thread between queues
  - `scheduler_yield()`: Voluntarily yield CPU
- **A wait returns with the interrupt state it was entered with**
  (`kernel/include/wait_if.h` is the rule and its reasons). A wait turns
  interrupts on while it waits and gives the caller's own state back, so a
  system call, which enters with interrupts off, runs with them off from
  start to end and can be preempted or moved to another CPU only at a wait:
  a per-CPU value read after a wait names the CPU the code is running on. A
  kernel daemon enters with interrupts on and gets them back on. Code that
  waits brackets the waiting with `wait_if_enter` / `wait_if_leave`.
  **`/sys/cpu/waits`** is the report: the mode this boot runs in; a system
  call's stretches after a wait (how many, how many of 1 ms or more, the
  longest since boot and since the last read, each with its system call),
  which is the time interrupts stay off; and the tripwire, `kernel threads
  entering a wait with interrupts off`, which should read 0 (the first is
  logged under `DEBUG_EXCEPTIONS` with its return address). Read it FIRST
  when input, sound or the network answers late and a long system call is
  the suspect. Fixture: `test_wait_if`, in the late phase.

### Driver Subsystems

**Block Devices (`kernel/src/driver/block/`):**
- GPT partition table support (`gpt.c`)
- Block device abstraction layer (`block_device.c`)
- Registered devices tracked in `kBlockDeviceDList`
- RAMDisk (`ramdisk.c`): the QEMU disk image passed as a Limine module
  (`os64_disk.img` on the ISO), registered as a memcpy-backed block device.
  Activated only when a boot entry passes BOTH the module and the `RAMDISK`
  cmdline flag; registered before AHCI/NVMe so it wins the root GUID scan.
  Lets the ISO boot self-contained on real hardware (no disk prep). Writes
  land in RAM only — every boot starts from a pristine image.

**Storage Drivers (`kernel/src/driver/system/`):**
- **AHCI** (`ahci.c`): SATA hard drive/SSD support
- **NVMe** (`nvme.c`): NVMe SSD support
- Initialization can be disabled via kernel cmdline (`noahci`, `nonvme`)

**Filesystem Support (`kernel/src/driver/filesystem/`):**
- **VFS layer** (`vfs/`): Virtual filesystem abstraction
  - File operations: open, read, write, seek, close
  - Directory operations: open, read, close, mkdir
- **FAT** (`fat/`): FAT12/16/32 support
- **ext2** (`ext2/`): full read/write ext2 support since 2026-08-04 (ext2.c =
  read half, ext2_write.c = write half, ext2_internal.h = their private seam).
  ROOT IS WRITABLE (ratified 2026-08-07 after the write driver's shakedown on
  secondary mounts) — every ext2 mount gets the read-write op tables; the
  read-only pair survives as the forced_ro fallback for ro_compat features
  beyond the driver. THE PERSISTENCE DOCTRINE (same ruling): root is the
  SYSTEM's — the build rewrites the image, the P5 refresh script mirrors it,
  nothing written there survives a rebuild, except that the refresh leaves
  `/var/cache/` alone (a cache is the system's own and disposable: yonder's,
  CACHE.md); /home is the USER's — its own
  partition/disk, never rebuilt, never --delete'd. **/home is ext2 too since
  2026-08-18, and 1GB** (it was a 64MB FAT32 partition in QEMU long after the
  P5 had moved, so the test rig could reproduce failures the real machine
  could not: FatFs's exclusive write-open starved `tail` against logd, and
  starved logd against `tail` until logd released the log sink. The 64MB was
  the FAT32 floor, an obsolete reason once the floor was gone and /home became
  where LOGD= writes — 20 minutes of DEBUG_SCHEDULER|DETAILED is 136MB. The
  image is SPARSE: an empty 1GB /home costs under a megabyte of host disk).
  The FAT partition is the LIFEBOAT: own /bin, own husk.rc, own boot entry,
  for the day a stray write eats root. Write durability is FULL WRITE-THROUGH
  (sync is a no-op; unlike FAT, an appended file reads at true length
  immediately). Removing OR renaming an open REGULAR file is allowed since
  2026-08-16 — the name goes at once, the storage at LAST CLOSE, via ext2's
  on-disk orphan chain (`s_last_orphan`; a mount replays whatever a crash
  left, and says so). That is what lets a running program's binary be
  replaced underneath it. Open DIRECTORIES still refuse. (The blanket refusal
  ruled 2026-08-04 was explicitly consumer-driven; the consumer was `os64
  refresh` replacing /bin/husk while husk runs.) NOTE for anyone adding code
  that closes a file: a close can now do real disk I/O. **NVMe I/O is
  reachable from ANY address space since 2026-09-06** — every buffer the
  path touches is an HHDM alias and so is the NVMe register window (the
  window was the last lower-half dependency; it made the ELF loader's
  direct opens a kernel #PF on the first block-cache miss under a task's
  CR3 — the P5's NOCACHE and os64get-during-latetests deaths). AHCI still
  identity-maps its window and command lists in kKernelPML4 alone, so on a
  SATA root the old rule holds until its DEBTS row is paid. The
  `call_in_kernel_context` wrappers on the syscall and burial paths stay
  for the reasons that remain: a burial runs while the task's own address
  space is being torn down, and the per-core interrupt stack is deeper than
  a thread's. Verified by the in-OS test suite AND host `make fsck-ext2`
  (e2fsck must stay green — with a writable root it is the constitution).
- Root filesystem mounted via `ROOTPARTUUID`/`ROOT` kernel cmdline parameter;
  FAT32 or ext2 both work as root (see the "/QEMU Boot (ext2 root)" Limine entry)
- **Mount table** (vfs.c/vfs.h, since 2026-07-19): multiple filesystems in one
  namespace, longest-prefix routed. Root claims "/"; what else joins at boot
  is `/etc/mounts.conf`'s call (next bullet) — absent the file, the default
  sweep mounts every os64-authored partition at its GPT label ("/home"),
  falling back to "/<fstype>" ("/fat", "/ext2", "/fat2"…), deduped by
  partition GUID (so RAMDisk twins never double-mount). `vfs_resolve_mount()`
  maps a canonical path → (filesystem, fs-local tail); it is pure string
  matching, safe from any CR3. Dispatch sites: syscall open/chdir, ELF loader,
  shared_object. LIFETIME RULE: whatever pointer an fs open stores as f_path
  gets kfree'd by the handle closer — always hand the fs a BASE pointer
  (syscall_open clones the TAIL, not the full path, for exactly this reason)
- **mount/unmount at runtime** (syscalls 52/53, 2026-08-30). `mount` names a
  PARTITION — GPT name or GUID, never a device path (`os64/mount.h` is the
  shared vocabulary; each refusal has its own code because "busy" and "no
  such partition" demand different next moves). The mount point's PARENT
  must exist; the point itself is the table's (Plan 9's view, ratified —
  DIVERGENCES). Flags: `OS64_MOUNT_RO` (mount(1)'s `-r`) mounts with the
  write verbs absent from birth — ext2 takes its read-only pair, FAT its
  pair minus the pens — and an unknown bit is BAD_ARGS, never silently less.
  ANY partition the verb can name is mountable: naming it — typed, or
  written in the boot list — IS the deliberateness (ruled 2026-08-31; the
  foreign-refusal era lasted one day). A NULL/empty `where` (mount(1) with
  one operand) mounts at the partition's own GPT label — `mount fat` and
  `mount = fat` are the same ask through the same door.
  **`/etc/mounts.conf` is WHAT joins the namespace at boot** — the not-fstab:
  `mount = <gpt-name-or-guid> [/where] [ro]`, repeatable, in order, each
  line through `vfs_mount_explicit` (one door). No `/where` = the
  partition's own GPT label (the WHERE stays the disk's property; the file
  answers only WHAT, the half that is genuinely local policy). gui.conf's
  rule: an EXISTING file is the whole list (empty = mount nothing beyond
  root + synthetics); an ABSENT file = the built-in default, today's sweep
  of os64-authored GUIDs — the old Windows-safety allowlist, demoted from
  gate to default policy. Root-only and read straight off /etc (NOT the
  conf ladder — it decides whether /home mounts, so it is upstream of the
  ladder, os64.conf's reasoning). Root itself stays `ROOT=` on the cmdline
  (the file lives ON root; the lifeboat boots when root is broken). No
  example file ships — a shipped copy of comments would mean "mount
  nothing".
  A mount UNDER a mount holds its parent down: `unmount /mnt` with
  `/mnt/usb` live is refused (`OS64_UNMOUNT_HAS_MOUNTS`), never cascaded —
  unmounting one thing must not take out a second thing nobody named.
  **THREE LOCKS, AND EACH ANSWERS A DIFFERENT QUESTION.**
  (1) **The namespace lock** makes mount and unmount EXCLUSIVE — one
  mutation at a time, machine-wide. Both verbs are read-then-act on a table
  the layer beneath re-reads nothing from, so two at once meant two unmounts
  freeing one filesystem twice and two mounts publishing one partition
  twice. It is held across the driver's initialize/uninitialize, which is
  real disk I/O — affordable only because these verbs are rare and
  human-paced.
  (2) **THE PATH GATE** (`vfs_path_enter/exit`) is what makes unmount sound
  against operations already in flight: the dispatcher brackets every
  path-op syscall (`syscall_is_path_op` — open, chdir, stat, unlink, mkdir,
  rename, spawn, conf_resolve) as a READER, so unmount's busy checks
  (open-file registry + per-fs `open_dir_count` + task cwd walk) can't be
  falsified by an op that resolved but hasn't opened yet. NEITHER namespace
  verb is on that list: mount looked like a reader because it stats a
  parent, but a reader is something the namespace may change underneath,
  and mount is what changes it.
  (3) **`closing` in `struct file`** covers the one door the gate cannot:
  a CLOSE resolves no path, so it can arrive at any moment — and both glues
  keep using the filesystem after close begins (FAT's `f_close` is disk
  I/O; ext2 reads `fs_specific` and may reap an orphan). A closing file
  stays ON the open-file registry until that work is done, so unmount
  counts it as busy instead of freeing the filesystem underneath it;
  `vfs_sync_all` skips it, which is the opposite answer and why one flag
  serves both. (Directories were always right — `handle.c` decrements
  `open_dir_count` after `dops->close` returns.)
  Table entries never move:
  `fs == NULL` is a free slot, claims publish `fs` last (`vfs_mount_claim`,
  one door for disk and synth mounts), strikes clear it first. A directory's
  `mount_prefix` is now a kmalloc'd canonical-path copy owned by the handle
  (it used to point into the table — mounts unmount now), and nested mount
  points list in their parent via the same synthetic readdir "/" always used.
  **`/dev/alerts`** captures the boot's storage alerts at open. A reader
  acknowledges an observed event or expired summary by writing its ID and
  selector to **`/dev/alertack`** (`os64_alert_ack_t`).
  **`/sys/mounts`** (df's data: fstype, device, GUID, mode, totals from the
  `space` fop, open counts) and **`/sys/block`** (lsblk's data: devices by
  their SYSTEM names — `nvme0`/`sata0`/`ram0`, `block_assign_dev_names`,
  committed as the names /dev block nodes will reuse — plus every partition,
  its GPT name, and where it is mounted). **`/sys/openfiles`** (lsof's deep
  half, 2026-08-31): the open-file registry as rows — path, mount, f_ident,
  handle count — the same list unmount's BUSY trusts, so it answers "busy
  with WHAT?". `handles 0` = KERNEL-held (a running binary's image, a
  resident .so, an orphan's last holder), which no /proc/<pid>/handles walk
  can see — that's why lsof needs this file AND /proc (handles answer WHO).
  Synthetic files never register; their story stays in the handle tables.
  It renders `reg_path`, the registration-time copy owned by the vfs_file —
  NEVER f_path, which is caller memory that may be long dead (vfs.h).
  **A COLUMN THAT IS DATA IS ESCAPED** in all three files
  (`synth_text_escape` / `os64_unescape_field`): a GPT name is arbitrary
  bytes off somebody's disk — "Basic data partition" is what Windows writes
  — and a mount prefix and a path may hold whatever a filename may, so a
  whitespace-columned row cannot be split without it. Backslash becomes
  `\\`, a byte at or below 0x20 or equal to 0x7F becomes `\xHH`, nothing
  else changes; a reader splits FIRST and decodes the data columns after.
  Sanitizing was rejected: `mount` matches GPT names verbatim, so printing
  `Basic_data_partition` would show a name the machine refuses to take back.
  `mount`(1)/`unmount`(1) ship in /bin; df/lsblk/lsof are Chris's, reading
  these files.

**The network bottom half (`kernel/src/knet.c`, `kernel/src/doorbell.c`) —
DOORBELL.md is the design record.** A NIC's interrupt handler RINGS a
doorbell (lock-free, a store and a self-IPI — it may never take the queue
lock, the 9badced rule) and `knet`, a kernel daemon pinned to the BSP, wakes
to DRAIN every registered NIC through the seam's `drain` verb (and
loopback's queue beside them — `lo` is no card, so it is not in the table;
`kernel/src/driver/net/loopback.c`), run the TCP/DHCP timers, and park.
knet exists whenever networking does, card or no card; NONET is the only
boot without it. The tick rings the same bell once per tick, which
is what keeps a NIC with no interrupt (virtio) at its old cadence.
`/sys/net/knet` carries the counters (wakes, drain rounds, the longest wake,
and how long rings waited to be answered — `wake_latency_*`, the time a
NIC's receive ring has to cover; read it beside the NIC's `rx_overruns`)
— read it FIRST when a transfer is slower than the wire; it caught a 5,800
wakes-a-second loop the day it was born. The e1000 rings from its INTx
handler, the RTL8125 from MSI (vector 0x46, P5 only), and every protocol's
input — `tcp_input`, `udp_conn_rx`, `icmp_conn_deliver` — wakes a parked
reader on arrival, without waiting for a scheduler pass (ARRIVAL_WAKE.md;
the per-pass sweeps in `processSignals` are the backstop for a reader that
registered but had not yet parked — and on an idle machine they were
never far behind, because knet's own park after a drain IS a pass; the
arrival wake is for the loaded drain where knet does not park). Ring 3
measures with `micros()` (syscall 59, microseconds since boot off the TSC
— the stopwatch's fine face, `os64/ticks.h`), which is what lets `ping`
print milliseconds: 0.6 ms to the slirp gateway on the e1000, 7–11 ms on
virtio because its drain waits for the tick.
**TCP acknowledges in-order data once for two segments** (tcp.c § the
receiver's acknowledgement): the first arms a 40 ms deadline that
`tcp_poll` keeps, the second or a segment of ours carries the number. A
segment is acknowledged at once when its sender pushed it, when it fills a
hole or part of one, when it reaches back over bytes already taken, when
it ends a silence of 100 ms, and when under two segments of window are
left: the cases where the sender is waiting on that ACK, which is what
keeps a small exchange and a loss recovery as fast as they were. `/sys/net/tcp`'s `ack_delays`
and `ack_delay_timeouts` count the ACKs held and the ones the deadline
sent. `/tests/ackprobe` with `tools/ackpeer.py` measures both cases on a
live link; under QEMU's user network its exchange times are the host's
own (ackprobe.c says why) and its verdict is the counters'.

**System Drivers:**
- **PCI** (`pci.c`): PCI device enumeration and configuration. Each
  function's capability list is read at enumeration (`pci_caps.c`, pure,
  `tools/test_pci_caps_host.sh`) and printed by its `/sys/bus/pci` node:
  `capabilities:` in list order, then `msi:` and `msix:` with what the
  device can ask for. Read it before planning an interrupt for a device
- **ACPI** (`acpi.c`, `acpi_tables.c`): one walk at boot of everything
  reachable from Limine's RSDP. **Firmware puts its tables wherever it
  likes**, so each is mapped by its own address and Length (the header
  first, then the whole table) through a read-only HHDM alias, and every
  page mapped for the walk is unmapped when it ends. `acpi_tables.c` is
  pure: `tools/test_acpi_host.sh` drives it under ASan with a `map` that
  returns exactly the bytes asked for, so a read past them is a report. The
  kernel takes the IOAPIC that serves GSI 0 (not the first one listed), the
  ISA overrides, MCFG segment 0's bus range (PCI scans exactly those buses,
  and panics by name without one), and `\_S5`. **`/sys/acpi`** shows
  everything the walk found, used or not — every table and its checksum,
  the FADT's power-management facts (PM timer, reset register, RTC century,
  boot-architecture flags), CPUs, IOAPICs, overrides, the HPET, the
  firmware's boot logo, and the walk's problems. Read it FIRST on a machine
  meeting os64 for the first time.
- **USB** (`usb/xhci.c`, `kusb.c`): the xHCI controllers, drained by
  **`kusb`**, a kernel daemon pinned to the BSP and parked on a doorbell the
  controllers' interrupt and the tick both ring (`knet`'s shape; docs/design/pending/XHCI_INTERRUPT.md § The
  design). It is the one consumer of the event rings once the scheduler
  runs. A wake is one PASS (`xhci_pass`): each controller drained until its
  ring is empty or a one-tick deadline passes (checked before every event;
  the controller that used the time is served last next pass), then
  Bluetooth's clockwork and the keyboards' typematic repeat. Input is
  therefore delivered from a THREAD, not from inside the scheduler's pass.
  USB's serializing flag (`s_poll_busy`) has one release door for everyone
  but `kusb`, and that door rings `kusb` if a held flag turned it away. The
  arithmetic (the drain, what `ERDP` is owed, the wait bound, the visit's
  order) is `xhci_service.c`, pure: `tools/test_xhci_service_host.sh`
  drives it against a model controller and `tools/test_xhci_service_mutants.py`
  breaks each rule (`mutants_parallel.py ... --with kernel`). **`/sys/usb`**
  says which controller carries the keyboard, the mouse and the Bluetooth
  adapter and how each is driven; per controller, how long an event may
  have waited (from the last time its ring was seen empty); `kusb`'s wakes
  and latencies in `/sys/net/knet`'s words; passes refused the flag and the
  longest wait; the gap between passes, which is a cadence and NOT a wait;
  and a timeline of Bluetooth's scans and connection steps. The
  `since_read` maxima start again at each read, so reading it before and
  after a workload measures that workload. Read it FIRST when a USB or
  Bluetooth device answers late. **Each controller interrupts** (MSI where
  it offers it, MSI-X where that is all it offers; `driven=` says which, or
  `tick (why)`): one vector, 0x47, for all of them, addressed at the BSP.
  The top half (`xhci_isr`) acknowledges `USBSTS.EINT` then `IMAN.IP`,
  marks the controller and rings `kusb`'s bell; it takes no lock and
  touches no event ring. `kusb` enables the interrupts itself, at its
  first wake that finds USB's flag free, marking each controller so its
  next drain takes what boot left on the ring. The tick still
  rings the bell, which is all a tick-driven controller has. Per
  interrupting controller `/sys/usb` gives `fires` and the time from an
  interrupt to the drain that answered it; `interrupt_spurious` counts
  handler entries that found nobody signalling. MSI and MSI-X are
  programmed by `pci_msi_enable` / `pci_msix_enable_one` (pci.c), which
  read back what they wrote and say whether it took; the RTL8125 uses the
  first
  **Bluetooth's ACL data** leaves through SEND SLOTS (xhci.c `BT_TX_SLOTS`):
  a packet is copied into storage of its own after the transmit endpoint's
  first page and queued, so several can be with the controller at once and
  none can reach the command's bytes; a completion frees the oldest, each
  slot has its own five-second deadline, and a packet the transport cannot
  carry fails it and writes nothing. The controller's own buffers are
  counted in `bt_acl.c` (pure; `tools/test_bt_acl_host.sh`, 50 mutants):
  one pool or two, a reserve for LE in a shared pool, completions by
  handle. `/sys/bluetooth/connection`'s `acl pools:` line shows them.
  docs/design/pending/AUDIO_CLASSIC.md is the design; its § T, as built
  says what is counted, and the Classic link's L2CAP is the sender held to
  the count (§ S, as built), always leaving a send slot for the LE peers
  **A Classic (BR/EDR) link** is slot 2 of `/sys/bluetooth/connection`
  (`bt_classic.c`, pure; `tools/test_bt_classic_host.sh` plays the
  headphones, 214 mutants): `scan classic`, then `slot 2 bond <address>`,
  `connect`, `reconnect`, `disconnect`, `forget`. Bonded headphones that
  drop or do not answer are PAGED AGAIN, 5 s doubling to a minute (the
  wait starts over once a connection has lasted half a minute), until
  `slot 2 disconnect`: the P5's pair held our key and never
  called us back. Secure Simple Pairing as
  a device with no keys or display; the bond is
  `/home/bluetooth_bond_classic`; page scan is on only while a bond is
  held, and only the bonded address is accepted. Whatever the controller
  asks of the link is LATCHED and answered at its next turn of the one
  command slot, which it takes ahead of the scan and the LE peers when an
  answer is waiting. The start-up round's Classic setup commands may be
  REFUSED without costing the round: the slot then says why it is
  unavailable and LE is untouched. Sniff is ALLOWED on a link with an
  audio sink once it has been idle ten seconds, and REFUSED, the link taken
  out of sniff, before our stream starts; neither of the two commands can
  end the link, though one the controller NEVER answers still fails the
  controller three seconds past its deadline, as any unanswered command
  does (`bt_host.c` § Slot 2's sniff is the lifecycle, AUDIO_REMOTE.md
  § Part Z the design). Its data packets are its L2CAP's
  (`bt_l2cap.c`, pure, Basic mode, six channels, admitting SDP and, with
  an audio sink, AVDTP and AVCTP), and at `READY` the host asks the headphones one SDP question a
  connection, what Audio Sink they are (`bt_sdp.c`, pure, which also
  answers for os64's own records: Audio Source and the two remote-control
  ones), and KEEPS THAT CHANNEL OPEN
  until AVDTP's signalling channel is: the P5's pair hangs up a link whose
  last channel has closed; L2CAP sends only after the LE peers have had
  their turn, while the count gives it a buffer and a send slot is left
  for LE. Slot 2's status shows L2CAP's channels and counters (a refusal
  is the channel index's), the `sdp:` line (versions, features and
  AVDTP's PSM, or why the query was not made) and the questions answered.
  §§ L and S, as built are the record
  **AVDTP's signalling** is `bt_avdtp.c` (pure, both roles;
  `tools/test_bt_avdtp_host.sh` plays the sink, 332 mutants): find the
  headphones' SBC endpoint, configure it, open, start, suspend, close, and
  answer when they do the same to us. The host opens its signalling
  channel once the SDP query has ended, found or not, and gives each
  0x0019 channel its role from AVDTP's state (`bt_host.c` § Slot 2's audio
  has the lifecycle table; AUDIO_A2DP.md § V, as built is AVDTP's record)
  **AVCTP and AVRCP** are `bt_avrcp.c` (pure, both roles;
  `tools/test_bt_avrcp_host.sh` plays the headphones, 201 mutants): as the
  target it answers their buttons and says what is playing; as the
  controller it learns whether they have absolute volume, hears it change
  and sets it. The host carries it on one AVCTP channel with an audio sink
  (`bt_host.c` § Slot 2's remote control: theirs is taken whenever it
  opens, ours asked for two seconds after AVDTP's signalling, at most
  twice a connection). **While AVRCP is ready and the pump is the seam's
  sink, `/dev/volume` IS the headphones' volume** (§ Slot 2's volume):
  the seam applies no gain, a write becomes one Set Absolute Volume, and
  their own buttons move the number. Connecting never raises the
  headphones' level and never changes the sound of a stream that is
  playing: the number takes THEIR level first, then the seam stops
  applying its gain, nothing is sent to them, and ownership waits while a
  stream is under way with `/dev/volume` below 100. The cost of one
  number: a stream that STARTS owned plays at their own level whatever
  `/dev/volume` held before, which can be louder than the seam's gain
  would have made it. Their play, pause,
  next and previous presses are answered, counted and logged under
  `DEBUG_USB`, and go to the program they are for (the media keys, under
  Sound) (§ Slot 2's buttons). Slot 2's status
  shows the `avctp channel:`, AVRCP's lines, `volume:` and `buttons:`.
  AUDIO_REMOTE.md §§ R and W, as built are the record
  **The A2DP sink** is the pump, `bt_a2dp.c` (pure;
  `tools/test_bt_a2dp_host.sh`), run by the host inside `kusb`'s pass
  after the LE peers: it is the audio seam's sink, named `a2dp` in
  `/sys/audio`, from the stream's `open` until the session ends, and turns
  the PCM it pulls into SBC media packets at the sample clock's pace
  (`bt_host_tick`'s `now_us`), one loop of at most three packets a pass
  under the same send gate as L2CAP. Its way to the seam, the encoder and
  the clock is `bt_a2dp_seam.c`, which the transport hands the host
  (`bt_host_audio`). Slot 2's status gains AVDTP's lines, the pump's
  (`a2dp:` state, settings, packets, slips, dry packets, rejects, the
  delay) and the channels' roles; `tools/test_bt_multi_host.sh` plays the
  headphones end to end. When sound stutters read `/sys/audio` FIRST
  (`underruns_since_read`: the player fell behind), then slot 2's `a2dp:`
  slips and slow encodes (the pump was held off, or the encoder was slow),
  then `acl pools:` and `/sys/usb` for a link or a pass held off.
  AUDIO_A2DP.md § P, as built is the record
- **Sound** (`audio/audio.c`, `audio/audio_stream.c`, `audio/kaudio.c`) —
  docs/design/pending/AUDIO_SEAM.md is the design. One stream in the
  machine: a program writes PCM (signed 16-bit, two channels, 48 kHz) to
  **`/dev/audio`** and a SINK empties the ring by PULLING (`audio_pull`),
  from its own thread at its own pace. The seam never calls into a sink
  with a fact: a pause and a flush are what the sink's next pull tells it
  (`paused`, a new `generation`). During a pause, a pending notification can
  supply output while the media position holds. With no sink attached the NULL SINK is the
  sink: **`kaudio`**, a daemon in `knet`'s shape, takes frames at the rate
  a real output would and discards them, so `play` on a machine with no
  headphones runs for the length of the song. The tick rings `kaudio` only
  while `kAudioClocked` is set, a flag it reads WITHOUT the stream's lock:
  the tick runs inside the scheduler's pass, and the stream's lock is one a
  wake is made under, so it is taken before the queue lock and never under
  it. `/dev/audio`, **`/dev/audiopos`** (the playback position, one record
  a read) and **`/dev/audiotap`** (what the sink was given, as records) are
  handle kinds (`HANDLE_AUDIO`, three faces; devfs.h § THE ALIAS): the
  write and the tap's read wait, and the position is asked for often enough
  that it must cost a syscall and no more. **`/dev/audioctl`** (`pause`,
  `resume`, `flush`, `format`, `chime`) and **`/dev/volume`** (0 to 100,
  `mute`, or `unmute` to restore the last audible setting, applied at
  the pull, unless the sink OWNS the volume: then the number is carried
  out at the sink's end, headphones with absolute volume, and the pull
  applies no gain) are plain devfs text, and anyone may write them. A sink
  has three calls for the volume: `audio_sink_owns_volume`,
  `audio_sink_volume_set` (what it is at the sink's end; needs no
  ownership) and `audio_sink_volume_now`; the first two are refused from
  anything but the sink, and the seam takes the volume back by itself at
  every attach and detach, so no later sink inherits a pull with no gain.
  `/sys/audio`'s `volume:` line says whose it is. The write
  takes write's patience (forever, some milliseconds, none). One open of
  the stream at a time (`OS64_AUDIO_BUSY`); a close never waits and never
  cuts the sound, and the next open's frames follow under a new
  GENERATION, which is also what a flush and a change of sink move. Every
  rule (the ring, the split frame, the states, underruns, the gain, the
  position, the null sink's clock, the tap's records) is `audio_stream.c`,
  pure: `tools/test_audio_stream_host.sh` runs it beside a model and
  `tools/test_audio_stream_mutants.py` breaks each one
  (`mutants_parallel.py ... --with kernel`). **`/sys/audio`** is the
  report: read it FIRST when sound stutters (`underruns_since_read`,
  `kaudio_gap_max_since_read_us` and `clock_slips` separate a player that
  fell behind from a pump that was held off). Fixture: `/tests/audiotest`.
  `micros()`'s clock is `micros_now()` (micros.c), which the position
  stamps with so a player can compare
  **`play file`** is the first player: anything **`libmedia.so`** reads
  (`os64/media.h`: MP3, AAC (in MP4 or ADTS, and the sound of an MP4
  video), and the WAV forms libav's `configure_args` name, at any rate
  and channel count),
  which hands back the stream's own format on the output's timeline
  (48 kHz frames from the start, the resampler's delay counted off, so a
  seek lands on the frame asked for). libmedia is the ONE caller of
  FFmpeg (`tools/test_av_audit.py` holds that), so the decoder behind it
  can change without a player changing; its pure core `media_pcm.c` is
  host-tested (`tools/test_media_pcm_host.sh`), its glue by
  `/tests/mediatest`. **libmedia has a picture side too** (VIDEO.md, V3):
  `os64_media_open_for` opens for the sound, the picture or both (an
  unwanted stream is discarded at the demuxer), one thread pulls with
  `os64_media_next` (sound, a picture or the end), and a scaler turns a
  picture into a window's XRGB pixels. A picture may be released from
  any thread, and goes back to FFmpeg only on the decoding thread, since
  FFmpeg's pools have no lock in a build without threads (media.c
  § THREADS; the audit pins which libav calls each off-thread entry point
  can reach). `tools/test_media_picture_host.sh <archive>` runs the glue
  on the host over the pinned FFmpeg, under ThreadSanitizer and ASan.
  A video player's rules are three pure cores beside it: the picture
  queue, the clock (heard or monotonic, never stepping back) and the pace
  (which picture to show, what to skip, when to resync)
  (`os64/media_pictures.h`, `media_clock.h`, `media_pace.h`; VIDEO.md
  §§ 4 and 5 are their tables; `tools/test_media_cores_host.sh` and its
  mutants). **libmedia's player** (`os64/media_player.h`, VIDEO.md § 3,
  as built in V.5.2) runs one media on them: its decoding and picture
  threads, its queues, its clock and pace, its sound a voice of the
  program's output; the caller asks at each display frame for the picture
  due at that blank, and the sound never waits on the caller's thread (a
  caller that stops asking has its overdue pictures retired by the
  player). A sound alone runs on it too (V.5.4: no picture thread, a
  loop with no seam, the source's `idle` hook, a bell the caller may
  lend; `/tests/playertest`). **`gplay file`** is the window over it: picture and sound in
  step, paced by the display's frames; `i` shows its readout (the clock,
  the pace, the queues), and the same numbers print at exit.
  `/tests/gplaytest` drives it in `testrun` (`gplay --check`, a covered
  window, covered and muted, a key script);
  `tools/pages/sync-720p60.mp4` is the flash-and-beep clip for its sync
  dial (`[` and `]`).
  **yonder plays a page's `<audio>` and `<video>`** through libmedia's
  player, a sound alone or a sound and its picture, the picture drawn in
  the box, a poster before it, and a `<video controls>`' strip over the
  picture that hides when idle (`apps/yonder/strip.c`, pure,
  `tools/test_strip_host.sh` and its mutants) (VIDEO.md §§ 5 and 8, as
  built in V.5.3 to V.6.3:
  `apps/yonder/yonder.c`'s videos section feeds the frame planner and
  paints the plain path or the general one, counted in yonder's `d`
  reading; `/tests/pages/video*.html`; and a video is shown on a plane of
  the window by its player's show thread, the page painting a hole there
  that holds the layer of what it draws over the picture (two paints, over
  black and over white), which the kernel blends over each picture inside
  overlay rectangles, so a script holding the page's thread holds the
  picture not at all: VIDEO_PLANE.md § 5, the section Videos on planes,
  `--plane=off` or `planes = off` to compare, `--plane-check` to compose
  each hole with the kernel's own blend against the page's pixels,
  `/tests/pages/video-held.html` and `video-controls.html`)
  (`apps/yonder/media.c`: a player per element, which makes its bytes
  ready on its own decoding thread (`prepare`), a loader thread for a
  network address,
  and a VOICE each on libmedia's output, `os64/media_output.h`: one audio
  thread per program owning `/dev/audio` and mixing every voice,
  `os64/media_mix.h`, which gplay's sound is a voice of too), while libdom keeps the element's
  HTML states, events and promises (`libdom/media.c`, `dom/media.h`'s
  provider). `<audio controls>` is a player widget over the element's
  box (`apps/yonder/player.c`), and a link straight to a sound plays it on
  a page of its own (`WAY_BODY_MEDIA`). A network sound's bytes are a
  window (`media_bytes.c`, pure), and a seek far from it is a `Range`
  request. A page answers the media keys through
  **`navigator.mediaSession`** (`libdom/media_session.c`; only audible
  elements count, and with no handler Play plays the one that played last
  and Pause pauses every one),
  and each yonder window holds a `/dev/mediakeys` session of its own once
  its page has something to say (`apps/yonder/keys.c`, AUDIO_YONDER.md
  § Y.6; `/tests/pages/media-session.html`; on a fresh `/home`, yonder
  runs scripts only with `scripts = on` in `yonder.conf`; a page's
  `window.open` then starts a second yonder joined by a pipe, once the
  person says Yes on the question bar (`popups = ask`, the default;
  `allow` asks only for a page not yet used, `off` opens none),
  WINDOW_OPEN.md, tried with `/tests/pages/window-open.html` and, for the
  question, `window-ask.html`, and each
  page record's `windows:` block is what to read when a window's messages
  go nowhere).
  AUDIO_YONDER.md §§ As built (Y.2.1 to Y.3) are the record,
  and `/tests/pages/audio.html`, `audio-controls.html` and
  `audio-mix.html` the pages to try (`audio-range.html` wants
  `tools/pages_serve.py`, which answers ranges). Sound at another rate goes through **`libsound.so`**
  (`os64/resample.h`): speexdsp's resampler, one file, unpatched, pinned by
  `userland/libsound/manifest.json`; its README is the inventory and the
  record of what was checked upstream. `tools/test_resample_host.sh`,
  `/tests/resampletest` and `/tests/playtest` prove it; run
  `tools/test_sound_audit.py` after a build that touches it
  **The media keys** (`audio/media_keys.c`, pure, beside a model and 35
  mutants; `audio/media_session.c` the lock, the wait and the routing;
  MEDIA_KEYS.md the design): a program that wants the headphones' play,
  pause, next and previous opens **`/dev/mediakeys`** `"u"`, and the handle
  IS its session (never shared, 32 machine-wide, `os64/mediakeys.h`): it
  writes its state (`playing`, `paused`, `stopped`) and reads one
  `os64_media_key_t` a press. A press goes to the newest session saying
  `playing`, else the one whose program owns the focused window, or
  descends from its owner (a gterm's focus counts for the `play` it runs:
  each session's lineage of task IDs is taken at open, and the focus is
  `wm_focus_owner`, read without kGuiLock), else the most recently
  active; with no session at all, Play and Pause pause or resume the
  stream itself. Play and Pause are one toggle decided by the target's own
  state, and a session whose ring is full is passed over. kusb takes the
  presses from slot 2's ring after the `DEBUG_USB` log has read them.
  **`/sys/mediakeys`** shows the sessions, the focus and why the last press
  went where it did, and takes `press <key>` lines, which is how QEMU,
  with no headphones, drives it: read it FIRST when a press goes nowhere.
  `play` holds a session; fixture `/tests/mediakeystest`
  **FFmpeg is `libav.so`** (`userland/libav/`; AUDIO_YONDER.md is the arc,
  `YAUDIO_TRACKER.csv` its state): libavutil, libavcodec, libavformat and
  libswscale (the picture converter, VIDEO.md), unpatched, built down to what `manifest.json`'s `configure_args` names
  (its README's table lists them). **It is LGPL and stays a library of its own** —
  never linked into another program or library, never configured with GPL,
  nonfree or version-3 parts; `tools/test_av_audit.py` fails on any of
  those. `configure` runs on the host (`tools/import_av.py`), and its
  answers about a C library are replaced by what the shims in
  `libav/port/` provide (README.md § The C library: no file ever opens,
  `snprintf` is the port's own, `av_format.c`, because libos64's skips an
  unknown conversion without taking its argument; the shims' own names
  are libav's alone, so a caller of FFmpeg's headers sees only names
  libos64 exports). Built WITHOUT threads, so a program using it
  from several threads does every open and close under one lock of its
  own (libmedia's spans every open and close and nothing else, held across
  an open's source reads: media.c § THREADS, which the audit pins).
  Built WITH FFmpeg's x86 assembly (nasm), whose routines FFmpeg chooses
  at run time from what the CPU and os64 offer, AVX2 included, AVX-512
  configured out; its buffers come from `os64_malloc_aligned` (README
  § The x86 assembly). A program that calls it is named in `LIBAV_PROGRAMS` and compiles
  with `LIBAV_CONSUMER_CFLAGS`. Fixtures: `/tests/avtest`, and
  `/tests/avbench`, which decodes H.264 to the host's CRC and measures it,
  and with `-x WxH` measures the conversion to a window's pixels too
  **The SBC encoder is built and linked with the kernel**
  (`kernel/ports/sbc/`, the first third-party code in ring 0), and the A2DP
  sink calls it (AUDIO_A2DP.md part P). Android's, unpatched
  in `upstream/`, pinned by `manifest.json`, built by `sbc.mk` with flags of
  its own (the kernel's code generation, `-O2`, warnings not fatal) and the
  switches in `port/sbc_switches.h`. The kernel may call `sbc_port.h`'s two functions
  and nothing else: `sbc_port_begin` (settings `sbc_settings_valid` takes,
  `kernel/include/audio/sbc_frame.h`, and exactly the bitpool asked) and
  `sbc_port_encode` (one frame into the boundary's own guarded buffer;
  a wrong length or a touched guard fails it until the next begin).
  `tools/test_sbc_host.sh` proves it against FFmpeg's decoder and encoder
  and FAILS without ffmpeg; `tools/test_sbc_audit.py` reads the objects
  (integer-only, `memset` the one import, and no caller of the boundary
  but those named in its `BOUNDARY_CALLERS`: the pump's ops,
  `bt_a2dp_seam.c`). Its README is the record
- **APIC** (`apic.c`): Local APIC and I/O APIC management
- **RTC** (`rtc.c`): Real-time clock
- **PIT** (`pit.c`): Programmable Interval Timer
- **Keyboard** (`keyboard.c`): PS/2 keyboard driver. Tracks shift/ctrl/alt/
  caps/num; **Ctrl is translated to the ASCII control code — what Ctrl was
  designed to do in 1963, and not only for the letters.** 1963 ASCII placed
  the control codes where clearing bit 6 of a printable character lands, so
  `A-Z [ \ ] ^ _` and the lowercase letters that fold onto the same codes all
  map: `c & 0x1F`. That is why Ctrl+[ is ESC and Ctrl+] is 0x1D, telnet's
  escape character, which was untypeable while the rule was letters-only. The
  backtick and `{ | } ~` are deliberately excluded — they would collide with
  codes the column above already owns, and it is what keeps Ctrl+~ free for
  the debug toggle. `@` is excluded for a different reason: its code is NUL,
  and a zero byte is how a delivery path spells "this key produced no
  character", so Ctrl+@ types `@`. The rule is written ONCE, as
  `keyboard_has_control_code` in keyboard.h, because BOTH keyboard dialects
  translate their own keys and it had been written twice. Ctrl is applied
  LAST, after Shift, or `^` and `_` would never be seen.
  Ctrl+D = 0x04 = EOT, which
  console_read (console.c) turns into end-of-input: read() returns 0 once,
  then the console reads normally again. **A terminal in RAW mode interprets
  neither Ctrl+C nor Ctrl+D** — both arrive as bytes; a foreground program
  asks by writing `raw` to `/proc/self/tty` and the kernel restores cooked
  when it exits (SIGINT.md § Raw mode; telnet is the consumer). The framebuffer renderer
  (BasicRenderer.c print_n) honors '\b' (cursor back one cell, clamped at
  column 0 — erasure is caller overprint, the classic "\b \b") and '\r'.
  **Arrow keys arrive as `ESC [ A/B/C/D`** — the VT100 spelling, chosen for
  interop so that anything reading a terminal reads them unchanged

### The terminal's escape sequences

**A terminal that obeys a byte can be told what to do by whoever wrote it**,
so os64 implements an escape WHEN SOMETHING ASKS FOR ONE and not before
(Chris's ruling). What is read today, and nothing else: `ESC[<n>m` (SGR —
colour and attributes), `ESC[<r>;<c>H` (cursor position), `ESC[<n>A/B/C/D`
(move the cursor from where it is) with `ESC[s`/`ESC[u` (save it, put it
back), `ESC[<n>J` and `ESC[<n>K` (erase display, erase line), and
`ESC]11;#rrggbb` (OSC 11 — the terminal's own background), and `ESC ( U` /
`ESC ( B` (which character set a byte over 0x7F draws as). The relative
moves and the saved cursor are ANSI art's, and they arrived TOGETHER on
purpose: `ESC[s ESC[255B ESC[6n ESC[u` is how a program asks how tall a
terminal is, so obeying the move without the restore strands the cursor at
the foot of the glass, which is worse than ignoring both. A relative move
clamps at the edge and never scrolls — a terminal that scrolled to answer
that probe would throw away a screen of output to describe its own size.
**`ESC[2J` CLEARS AND HOMES; `ESC[0J` and `ESC[1J` clear and do not** — the
partial erases are DEFINED by the cursor ("from here down", "from the top to
here"), so moving it would answer a different question, while the full erase
has no relationship to the position at all. Homing it is ANSI.SYS's
behaviour and therefore what every DOS-era ANSI program expects: they clear
and start painting, and a terminal that left the cursor alone puts their
first line wherever the previous program stopped. Everything else is
consumed and ignored, which
is what every terminal does: printing the bytes of an unknown sequence
spills its parameters across the screen, and logging them floods the log the
first time a program with better taste in terminals runs.

- **`kernel/src/ansi.c` is a pure state machine** — no kernel headers, no
  locks, one byte in and one action out — so `tools/test_ansi_host.sh`
  drives it with plain `cc` under ASan. That is not decoration: a sequence
  arrives in whatever pieces `write()` was called with, and the harness
  caught four real bugs (stale parameters leaking into the next sequence, a
  leading `;` losing a parameter, an ESC mid-sequence printing as text, and
  `ESC ( B` leaving its final letter on screen) before the kernel ever ran it.
- **THE PEN AND THE PAPER are different things.** `t->color`/`t->bg`/
  `t->attrs` are the pen — what the next character will look like, set by
  SGR. `t->glass_bg` is the paper — what this terminal IS underneath,
  including where nothing was ever written and the margins past the last
  cell, set by OSC 11. `renderer_glass_background_locked` updates the
  renderer's paper and remainder strips during a full tty repaint, including
  focus changes and history views. Per tty; gterm's use of this paper is
  deferred in DEBTS.md.
- **A cell costs the same eight bytes it always did**: the glyph, an
  attribute byte, a background palette INDEX, the CHARACTER SET the glyph
  was written under, and the 32-bit foreground. No byte is spare now — the
  charset took the padding. Size and field offsets are static-asserted
  against `os64_pty_cell_t` because gterm renders the same cells in ring 3.
  The background index covers the supported sixteen-colour SGR subset plus
  default paper; extended indexed and RGB SGR colours are consumed without
  applying them. `abi/include/os64/ansi.h` holds the palette and the two
  functions that resolve a cell, so the glass and a gterm cannot disagree
  about what red is.
- A background of ZERO means "this terminal's own", not black. New grids
  and form-feed clearing use zeroed cells; scrolling and ANSI erasure use
  the active SGR background. Fixture: `/tests/ansiprobe` (add `paper` to
  change the background, `cp437` for the high half both ways)
- **WHAT A BYTE OVER 0x7F DRAWS AS IS THE TERMINAL'S ANSWER, AND THE CELL
  REMEMBERS IT** (`abi/include/os64/charset.h`). os64 has two consumers who
  want different things from the same byte and neither is wrong: a gopher
  menu written in 1994 is Latin-1 (the byte IS the glyph index, which is
  what the console has always drawn), and ANSI art is CP437 — 0xB0..0xDF
  are the shades, half blocks and box-drawing set the whole art form is
  made of. So the set is PER TERMINAL, chosen by the program with `ESC ( U`
  / `ESC ( B`, and VT1 can show a Latin-1 menu while VT2 shows a board.
  The set is part of the PEN, but it is recorded on every CELL: what is
  already on the screen must not change meaning because a program changed
  its mind, and a repaint, a walk back through history and gterm's ring-3
  painter all have to draw what was written. The table is INDICES into the
  shipped face, written down because gterm's embedded font carries no
  Unicode table to derive them from — and `charset_verify` (video.c)
  re-derives every entry from the console face's own table at boot and says
  so under `DEBUG_BOOT` if one moved. Five glyphs the face lacks (the dark
  shade and the four half blocks) are supplied as bitmaps because art
  cannot be drawn without them; the rest of a missing entry draws BLANK,
  which reads as missing rather than as corruption — approximating a
  box-drawing character is a lie about what the program asked for.

### The console's face (`/sys/console/font`) — CONSOLE_FONTS.md is the design

**The virtual terminals can be given another font while the machine runs**:
`vtfont terminus-24.psf`, `vtfont DejaVuSansMono 100x40` (the largest size
that gives that grid), `vtfont boot` to go back — or `cp face.psf
/sys/console/font` by hand, which is all `vtfont` does underneath, plus
reading the verdict back. **`console.conf` on the ladder (`face =`, `size =`)
is applied at boot by `vtfont --startup`, which the kernel launches only when
the file resolves — the FILE is the switch, no token, because tokens don't
reach the P5.** The kernel takes a **PSF2 bitmap** and nothing smarter — it is
built `-mno-sse`, so rendering an outline face is ring 3's job, and what
arrives is the same bytes either way.

- **The cell is the face's, not a constant.** `kRenderer.face`
  (`console_face_t`) carries width, height and the glyphs; nothing in the
  kernel may assume 8x16. `renderer_cols()/rows()` follow it.
- **Judged at close, installed by kworker** (`kernel/src/console_font.c`).
  A sysfs close runs with interrupts off, and inside burials; the close
  only VALIDATES (`psf2.c`, pure, host-tested) and queues. kworker reshapes
  the eight grids, installs the face, repaints, and raises SIGWINCH.
  **`cat /sys/console/font` FIRST when a font did not take** — its `last:`
  line is the verdict, with the reason and the number that broke the rule.
- **The text survives** (`tty_refont` → `tty_reflow.c`, pure, host-tested):
  long lines wrap onto rows marked `TTY_ATTR_WRAPPED` (bit 7 of a cell's
  attribute byte, the terminal's own bookkeeping) and re-join when the grid
  widens. `tty_resize` is the opposite policy and stays the pty's.
- **A panic draws with the BOOT face**, whatever is loaded:
  `renderer_bust_lock` reinstalls it. Test it with a font loaded, the
  screen FULL, and QEMU's `nmi` — a panic on a screen with room left proves
  much less than it looks like it does.
- Both character sets go through the face's Unicode table
  (`psf2_build_charmap`): zap happens to keep Latin-1 in index order, and
  nothing says the next face will.
- **An outline face gets there through libos64**: `os64_font_render_psf2`
  (`os64/font_psf2.h`) turns TTF/OTF bytes and a pixel size into a PSF2
  image — `/tests/psf2probe /etc/fonts/DejaVuSansMono.ttf 24`. It is
  written against the font BACKEND table so `tools/test_font_psf2_host.py`
  can feed its output to the kernel's own `psf2.c`; run that after touching
  either half, because neither suite alone can tell whether they agree.

### SMP (Symmetric Multiprocessing)

**SMP Initialization (`kernel/src/smp.c`, `kernel/src/smp_core.c`):**
- Bootstrap processor (BSP) brings up application processors (APs)
- Each core gets its own:
  - GDT, IDT, TSS
  - Core-local storage (CLS) structure
  - Idle task
- Inter-processor interrupts (IPIs) for scheduler coordination
- Can be disabled via `nosmp` kernel cmdline (but see DEBTS: a one-CPU boot
  can hang on a plain spinlock waited on with interrupts off)
- **A CPU NUMBER IS NOT AN APIC ID** (CPU_NUMBERS.md). The kernel names a
  CPU by a dense number, 0..`kCPUCount`-1: every per-CPU array, the CLS slot
  (`cls->cpu`), a thread's pin and history, the log's `AP%c`, `/proc`,
  `/sys/cpu/<n>`, `PINCPU=`. The APIC ID is a hardware address, an
  `apic_id_t` struct the compiler will not let you index with, and it
  appears only where the hardware wants one: `send_ipi` (which takes a CPU
  number and translates), the IOAPIC and MSI destinations, and an AP's first
  "who am I". **`cpu_roster.c` decides the numbering, once, in
  `kernel_main` before the log rings** (pure, `tools/test_cpu_roster_host.sh`):
  CPU 0 is the BSP, the rest ascend by APIC ID, which puts SMT siblings side
  by side and makes CPU n = APIC n on every dense machine (QEMU, the P5).
  The 3900X is why: its APIC IDs are 0-5, 8-13, 16-21, 24-29, and using them
  as indices overran every per-CPU table. `kCPUs[cpu]` holds each CPU's APIC
  ID and Limine doorbell, `kApicToCPU[]` the reverse. **`make run-sparse`
  boots that layout in QEMU**; anything touching bring-up, IPIs or per-CPU
  state boots it too. `MAX_CPUS` is 64. Code that may run before this CPU's
  CLS exists (printd, exception reports) asks `cpu_self()`.
- **The speculation controls are written, never inherited.** `IA32_SPEC_CTRL`
  (IBRS/STIBP/SSBD/PSFD) is per hardware thread, and the P5's firmware hands
  the SECOND thread of every core SSBD set with the first thread clear — on
  that core it cost ~6 cycles per branch instruction, so anything branchy on
  an odd APIC ran at 40% (the compositor at a third of its pixel rate, yonder
  spinning on kGuiLock: the per-boot "bad state" of 2026-10-17/18).
  Bring-up writes `fast` (0) on every thread; **`speculation =` in
  `/etc/os64.conf`** (`fast` | `guarded` | `0x<hex>`, read by conf_init,
  applied to every thread through `IPI_SPEC_CTRL_VECTOR`) is the system's
  one place to choose otherwise, and `spec_ctrl_report` prints one boot
  line with the policy in force, how many threads confirmed it, and how
  many arrived with controls already set. **`/sys/cpu/<n>/probe` now reports that
  thread's configuration MSRs** (DEBUGCTL, SPEC_CTRL, HWCR, P-state/CPPC,
  Zen's unit config registers, DR7), read on the core itself — diff thread 0
  against thread 1 when one is inexplicably slow. **`/tests/coreprobe`** is
  the ring-3 proof: `coreprobe -s 20` wanders and prints each core's rate for
  a dependent multiply chain and for every branch kind; siblings must agree.
- **`env PINCPU=<n> program` pins a program, and every thread it makes,
  to CPU n** (`task_env_pin`, task.c). The number is the CPU number that
  /proc's `cpu`/`affinity` lines and coreprobe's `cpu` column print. It is
  read once, at birth, from an unpinned USER program's environment, and it
  inherits like any variable, so a pinned shell pins everything it runs. A
  value naming no running CPU leaves the program unpinned (DEBUG_TASK says
  why). `PINCORE=` is its old name, still read when `PINCPU` is absent, now
  as a CPU number too. Fixture: `/tests/pincputest`.

**Core-Local Storage:**
- Accessed via `get_core_local_storage()`
- Contains: the CPU number (`cpu`) and its APIC ID (`apic`), current
  task/thread, TSS, etc.

### ELF Loading

**Shared libraries (`kernel/src/shared_object.c`) — THE KERNEL IS THE DYNAMIC
LINKER.** There is no `ld.so` and no `PT_INTERP`; `app.ld` discards `.interp`
outright. Since 2026-08-22 the entire userland is dynamically linked against
`/lib/libos64.so` (13MB of `userland/bin` → 1.8MB; one 45KB resident copy of
the library serves every process). How it fits together:

- **The library is PIC, the apps are NOT.** Apps stay non-PIE `ET_EXEC` at the
  fixed per-app bases `userland/tools/app_bases.py` assigns, gaining only a
  `DT_NEEDED`. That keeps the debugger's `add-symbol-file` map working and
  costs no codegen churn. `shared_object_load_executable()` accepts ET_EXEC
  (load_bias 0); `shared_object_load_or_get()` — the library path — requires
  ET_DYN. **A dynamically-linked EXECUTABLE is in the registry too**, so two
  concurrent runs of one program share its text.
- **Two bases, and mixing them up is the classic bug.** `load_bias` (0 for an
  app, a window slot for a library) plus `vaddr_base` (the app's link address,
  0 for a library). NEVER open-code the sum: use `shared_object_page_va()` for
  a runtime address, `shared_object_page_link_vaddr()` for a link-time one,
  `shared_object_page_index()` for the inverse. Three sites did it by hand and
  the one that was missed freed live shared pages at task burial.
- **`vma->file` is a UNION discriminated by `MAP_SHARED_LIBRARY`** — a
  `shared_object_t*` when set, a `vfs_file_t*` otherwise. Check the flag
  before dereferencing; `/proc/<pid>/maps` didn't and #GP'd in the kernel.
- **Address map:** the shared-library window is `TASK_SHLIB_VIRT_BASE` =
  0x7F0000000000 (512GB, carved off the top of the heap range). It used to sit
  at 0x50000000, *inside* the window app_bases.py hands out — nothing had
  collided only because nothing dynamic had ever loaded. The window has two
  halves: a 4GB **PRELINK region** (64 slots × 64MB) and a bump region above
  it.
- **LIBRARIES ARE PRELINKED — the build picks the address, not the kernel.**
  `app_bases.py --libs` hashes the library's name to a slot exactly like it
  does for apps, `link/lib.ld` links the `.so` there, and the kernel honours a
  non-zero `vaddr_base` (load_bias 0, the same path a non-PIE executable
  takes) rather than choosing one. **The reason is the debugger:** the bump
  allocator placed libraries in LOAD ORDER, so the address was stable only by
  accident and unknowable to the build — GDB had no symbols there and `step`
  into any library call silently became `next`. Symbols now reach the debugger
  by BOTH routes, which is necessary because **CLI gdb and VS Code do not read
  the same files**: `.gdbinit` sources the generated `app_bases.gdb` (which now
  carries an `add-symbol-file` line for the `.so`), while VS Code sources only
  `utility/os64_symbols.gdb`, whose autoloader hooks `debug_task_loaded` — so
  the kernel announces every shared object in a task's closure through that
  hook (`elf_resolve_dynamic_dependencies`). Fixing only the generated file
  would work in the terminal and leave the editor broken. Two tripwires guard
  the placement: a
  prelinked base outside the prelink region is refused by name, and so is one
  that overlaps an already-loaded object (a stale `.so` from an older build).
  The bump allocator still serves anything arriving without a base — PIE
  executables, hand-built `.so`s.
- **`/sys/shlib` reports every loaded object** — base, resident pages,
  refcount, file identity, dependency edges. Read it FIRST when linking looks
  wrong; it is also where an `ldd` would get its data.
- **AN OBJECT LIVES EXACTLY AS LONG AS SOMEBODY USES IT** (2026-08-28). Two
  rules, and each covers what the other misses. **Unload at refcount zero:**
  the last release frees the cached frames, the parsed tables and the open
  file, and drops the object's own dependency edges — so `/sys/shlib` lists
  only what is in use, and a replaced binary's orphaned inode is reaped
  instead of waiting for a reboot. **Revalidate on every load:** each load
  opens the path and compares the file's identity (`vfs.h` f_ident — ext2's
  inode number, FAT's start cluster) against the resident copy's — and a
  cache hit asks the same question of every library in the object's closure,
  because its cached pages were relocated against them (replace libos64.so
  ALONE and every resident program is stale, its own file unchanged). Same
  file, same libraries, cache hit; anything different, the resident copy is
  RETIRED — struck from every lookup, kept alive for the tasks already
  running it — and the new file is loaded for everything started from now
  on. Retirement is TRANSITIVE, because
  a dependent's cached pages carry the retired object's addresses baked in
  (and because two builds of one library share a prelink slot, so no task may
  ever map both). The identity check is what reaches husk, logd and libos64.so
  — the long-running things a refresh finds still RUNNING, and so never at
  refcount zero when it matters, which is exactly why unload-at-zero alone
  would not have been enough. A path that no longer
  resolves now fails the load instead of serving the cached image of a deleted
  program. Fixture: `test_shared_object_reload`.
- **An object names at most `ELF_MAX_NEEDED` libraries** (elf_loader.h);
  one naming more is REFUSED at load (`DEBUG_TASK` says why). It used to keep
  the first sixteen and drop the rest without a word, so the program died
  at its first call into a library left out, far from the cause (yonder,
  gaining libmedia, was the one that found it).
- Deliberately absent: lazy PLT binding, TLS/IFUNC/init_array, `RPATH`/search
  paths (`DT_NEEDED` name → `/lib/<name>`, full stop). See DEBTS § Shared
  libraries.

**ELF Loader (`kernel/src/elf_loader.c`):**
- Loads ELF64 binaries from VFS
- Supports program headers (PT_LOAD segments)
- Maps code/data sections into task's address space
- Demand paging: pages faulted in on access
- Entry point: `kernel/test/elf/serial_ping.S` (test ELF that writes to serial port)

### Floating Point (`kernel/src/fpu.c`, `fpu.h`)

- **The x87/MMX/SSE/AVX register file is thread context**, saved in
  `scheduler_store_thread` and restored in `scheduler_load_thread` — EAGER,
  no `CR0.TS`/`#NM` laziness. The invariant: the LIVE register file always
  belongs to the thread the core is running, because **the kernel is built
  `-mno-sse` and never touches it**. Kernel code that emits SIMD would break
  that invariant silently; keep the flag.
- **One mode per boot, decided on the BSP** (docs/design/pending/AVX.md):
  **`avx`** when the CPU has XSAVE and AVX, CPUID leaf 0xD agrees with the
  fixed layout, and `NOAVX` is absent — `CR4.OSXSAVE` set, XCR0 WRITTEN as
  exactly x87|SSE|AVX (7) on every CPU and read back, the switch is
  `xsave64`/`xrstor64`; **`sse`** otherwise — `CR4.OSXSAVE` cleared (UEFI
  leaves it on), `fxsave64`/`fxrstor64`, AVX `#UD` at ring 3. An AP that
  cannot follow the BSP into `avx` panics by name. AVX-512's state is never
  enabled, so its instructions are `#UD` in both modes. The image is a
  constant 832 bytes, 64-aligned (`fpu_image.h`: legacy 512, header at 512,
  AVX upper halves at 576), in both modes. `make run` boots `avx` (the
  makefile's `QEMU_CPU` carries AVX); `QEMU_CPU=qemu64,+rdrand,+rdseed`
  boots the bare model, `NOAVX` forces `sse` on any CPU.
- Userland is `-msse2` (the x86-64 baseline), NEVER `-mavx` — every program
  is an FPU program (a varargs `printf` prologue touches XMM), so "disable
  the FPU" is not a thing this OS can offer without a separately built
  userland. A program that wants AVX asks CPUID (OSXSAVE) then XGETBV, as
  FFmpeg and `__builtin_cpu_supports` already do; no syscall.
- **Every signal frame carries the 832-byte image** (§5 and §9 save the
  live file; §10 copies `thread->fpuState` because the thread is off-CPU).
  **Every restore goes through `fpu_restore`, which SANITIZES first**
  (`fpu_image_sanitize`, pure, `tools/test_fpu_image_host.sh`): XSTATE_BV
  ANDed with 7, header bytes 8-63 zeroed, MXCSR ANDed with the CPU's
  `MXCSR_MASK` — each of those is otherwise a KERNEL `#GP` on a frame
  ring 3 forged.
- The boot line says which mode and why (`... AVX AVX2 FMA3 enabled, XSAVE
  per thread (832 bytes ...)`, or `...; AVX ... present, off (NOAVX)`), and
  `/sys/cpu/<n>/probe` prints each thread's `OSXSAVE` and XCR0.
- **A ring-3 CPU exception kills the program, never the machine** — ALL of
  them, in one branch of `exception_dispatch` (`user_exception_kill`), not
  per-vector special cases: `#DE`, `#UD`, `#GP`, `#AC`, and the two the FPU
  turned on, `#MF` (`CR0.NE`) and `#XM` (`CR4.OSXMMEXCPT`). Exit code is
  **200 + vector** — os64 has no SIGFPE/SIGILL, and 128+signal would name a
  signal that never existed. `#DF`/`#MC` stay fatal whatever CS says.
  **On the glass a ring-3 death is ONE line, on the terminal that ran the
  program** — `Fatal exception: prog (task N, #XM) - exit 219` /
  `Segmentation fault: prog (task N, why) - exit 139` — while the wire and
  the log get the full report (registers, forensics, call chain) in order.
  **A fault in the thread's own stack guard is headed `Stack overflow`**
  (or `Stack underflow`), same exit, plus a forensics line placing the
  fault against the stack (`stack_guard_side`). It lands in the guard at
  all because userland is built `-fstack-clash-protection`: a frame larger
  than a page is lowered a page at a time and touched as it goes, so RSP
  cannot leap the guard however big the frame. Before the check, a 16KB
  frame sixty calls deep landed in the guard on 2026-10-30 and was reported
  as a plain unmapped address, with the arithmetic left to the reader; that
  is what this pair exists to name. Fixture: `/tests/stackprobe` (passes by
  dying 139).
  Ruled 2026-08-28: the full dump on screen earned its place while the
  kernel liked to die; now that a user fault kills the program and never
  the machine, it is noise. And it goes to `task->tty`, not VT1 (the
  kernel's own address): a death in a gterm or on VT2 was invisible where
  the person was looking. Ring-0 panics are as loud as ever.
  `user_death_headline` / `s_fault_glass` / `exception_glass_mute`.
- The boot line prints to the glass AND the log (`fpu_report`);
  `kFPUFeatures` holds the answers, the mode and why.
- Fixtures: `fputest` (state, YMM upper halves included when AVX is on,
  survives preemption, migration, two threads sharing one CPU, a handler
  that wipes every register on each of the three delivery paths, and four
  forged frame images), `avxprobe` (AVX/AVX2/FMA answers on two CPUs, and
  a spawned program is born with zero upper halves; SKIP in `sse` mode),
  `fpfault xm|mf|de|ud` (pass by dying, 219/216/200/206).

### Interrupt Handling

**IDT (`kernel/src/driver/system/idt.c`):**
- Interrupt Descriptor Table setup
- Exception handlers in `kernel/src/driver/system/exceptions/`
- IRQ handlers:
  - IRQ0 (timer): `handler_irq0_timer.S` - scheduler tick
  - IRQ1 (keyboard): `handler_irq1_keyboard.S`

**Signals (`kernel/src/signals.c`):** — SIGNALS.md is the design record
- Ring-3 handlers are REAL: installed via `SYSCALL_SIGNAL_HANDLER` (49),
  delivered by three paths, ended by `sigreturn`. Deliberately not POSIX —
  numbers not bitmasks, no `SA_RESTART`, no `errno`; an interrupted blocking
  call answers `OS64_INTERRUPTED` and the caller decides (DIVERGENCES § Signals)
- THE THREE DELIVERY PATHS, because which one runs decides what can go wrong:
  **§5** the dispatcher exit rewrites where a syscall returns (the common
  case); **§10** the scheduler visits a thread that makes NO syscalls and
  rewrites `thread->regs` — remember `mp_isrSaved*` is a mirror that must be
  updated too; **§9** the page-fault handler resumes a caught SIGSEGV out of
  the exception frame. SIGKILL is never catchable and never deferred
- **A park ends for ANY caught signal, not only a terminate** (2026-08-25,
  the SIGWINCH slice — PTY.md § Resize). Every blocking wait (console, pipes,
  sleep, wait, event_wait, join, the net waits) and `processSignals`' sleeper
  sweep ask `signal_park_must_end(thread)`; a new blocking loop must ask it
  too, or a caught non-death signal (SIGWINCH is the first) reaches its
  handler only at the program's next syscall — `task_wait` was the one that
  did not, and a shell could not hear a resize until its job ended (Codex
  #32). On the way OUT, ask `current_thread_will_catch()`, never
  `signal_has_handler_for_pending` alone: a sibling can deliver the
  task-wide signal first and clear your bit, and "nothing pending" must
  read as "you will not die", not as a death with no name. AND VOID YOUR
  OWN REGISTRATION AT THE TOP OF EVERY PASS: a park loop registers itself
  in a waiter slot (`p->readWaiter`, `c->waiter`, `j->waiter`…) that only
  a CLAIMANT clears — a backstop wake or a signal does not — so a thread
  awake at the loop top must clear its own slot under the object's lock
  before any return (`pipe_forget_waiter` is the shape). A slot left
  naming a thread that returned is a spurious wake out of some later
  sleep, or a read of freed memory once that thread exits (Codex #32 rd2
  — eight loops had it; the caught-signal exit made it reachable by a
  live thread). SIGWINCH = 28,
  raised by `pty_resize` (syscall 51) at every task seated on the slave
  that has a handler for it,
  default IGNORE — it lives in `SIGNALS_DEFAULT_IS_IGNORE` and must never
  enter `SIGNALS_DEFAULT_IS_DEATH`. Ignore means CONSUMED AT PUBLICATION:
  a task with no handler installed gets no bit at all (a parked thread
  never reaches the pick that would have cleared it, and a handler
  installed later must not fire for a resize from an hour ago)
- `task->signalLock` has TWO jobs: serializing delivery, and keeping a user
  page alive across a frame write (see its comment in task.h — the second job
  is not obvious from the name and a missed site was a kernel panic)
- `init_signals()`, `signal_set_handler()`, `signal_deliver_*()`

### Configuration

**Kernel Configuration (`kernel/include/CONFIG.h`):**
- **Timing**: `TICKS_PER_SECOND` = 100 (10ms per tick)
- **Memory**: `PAGE_SIZE` = 0x1000, `KERNEL_STACK_SIZE` = 20 pages
- **Scheduler**: `MP_SCHEDULER_RUNS_PER_SECOND` = 10
- **Debug levels**: Bit flags for different subsystems (BOOT, SMP, PCI, SCHEDULER, etc.)
  - Default: `DEBUG_OPTIONS` in CONFIG.h
  - Override via kernel cmdline

**Kernel Command Line:**
- Parsed in `kernel/src/kernel_commandline.c`
- **CASE IS SIGNIFICANT.** The parser matches token names with `strcmp` and
  never folds case, so a flag spelled wrong matches nothing and is silently
  ignored — the boot proceeds as if you had passed nothing. The table is
  MIXED: a few early flags are lowercase (`nolog`, `alllog`, `nosmp`),
  everything since is uppercase. Copy the spelling from the table, not from
  memory. (Cost of learning this the hard way, 2026-08-16: the `/No AHCI` and
  `/No NVME` boot entries had been passing lowercase `noahci`/`nonvme` and
  disabling nothing at all. Any new flag added anywhere gets checked against
  the table the same day. Those two entries no longer exist — the 2026-08-20
  limine.conf walk retired every entry that carried a single bare token and
  no `ROOT=`, since none of them ever mounted a root or reached husk. The
  TOKENS are unaffected: press `e` at the Limine menu and add `NOAHCI` to any
  entry, which is the right home for a one-token variation.)
- Common options:
  - `ROOTPARTUUID=<uuid>` / `ROOT=<uuid>`: Mount partition as root
  - `nosmp`: Disable multicore support (lowercase — legacy)
  - `MAXCPUS=<n>`: Bring up only the first n CPUs of the roster's order, BSP
    first (0/absent = all; the rest stay parked in Limine's AP loop).
    `MAXCORES=<n>` is its old name, still honoured, and says so at boot
  - `NOAHCI`: Disable AHCI driver
  - `NONVME`: Disable NVMe driver
  - `NONET`: Disable networking entirely (there is no per-NIC off switch)
  - `NOAVX`: the FPU's `sse` mode on a CPU that could run `avx` (FXSAVE
    switch, AVX `#UD` at ring 3; AVX.md's flashlight). Like every token it
    does NOT travel to the P5, which boots `avx`
  - `WAITSTI`: every wait returns with interrupts ON whatever state it was
    entered with (wait_if.h's flashlight), so one install can be measured
    both ways; `/sys/cpu/waits` names the mode on its first line. Like every
    token it does NOT travel to the P5: add it at the Limine menu
  - `NETPOLL`: every NIC stays TICK-DRIVEN — no e1000 INTx probe, no RTL8125
    MSI — and knet wakes only when the tick rings it (DOORBELL.md's
    flashlight, the path that carried every packet before the doorbell).
    Like every token: it does NOT travel to the P5 by itself
  - `NOFRAMECLOCK`: the compositor paced as before the frame clock (the
    tick, no pin under tickless, no reservation), F1's tearing measurement
    still running so the two can be compared (FRAME_CLOCK.md § 8). Like
    every token it does NOT travel to the P5: add it at the Limine menu
  - `USBPOLL`: no xHCI controller is given an interrupt; `kusb` drains them
    when the tick rings it (XHCI_INTERRUPT.md's flashlight). `/sys/usb`
    then reads `driven=tick (USBPOLL)`. Like every token it does NOT travel
    to the P5
  - `USBIMOD=<n>`: the xHCI interrupt moderation interval for this boot, in
    250 ns units, 0 to 65535 (absent = the driver's 1000, which is 250 us;
    0 = none).
    A measuring dial; it does not travel to the P5 either
  - `USBQUIET`: Opt-in 2.4GHz hygiene — unpower idle xHCI controllers'
    ports after enumeration (USB3 signaling jams wireless dongles; Intel's
    2012 whitepaper). Default OFF: connector USB2/USB3 twins share VBUS —
    possibly ACROSS controllers on AMD Rembrandt — and dousing a twin
    browns out the dongle (two P5 burns learned this). See kUSBQuiet
  - `RAMDISK`: Register the `os64_disk.img` Limine module as a RAM-backed
    block device (see `/RAMDisk Boot` in limine.conf)
  - `CRON`: launch `/bin/cron` once userland is up. The flag decides whether
    the scheduler EXISTS on this boot; the crontab decides what it runs, and
    `/etc/crontab` ships with every line commented out — so this costs a
    sleeping daemon and nothing else. Carried by every entry that runs a
    shell, and DELIBERATELY NOT BY THE LIFEBOAT ENTRY (Chris, 2026-08-29):
    the lifeboat exists to repair a broken system, and a scheduler running
    jobs of its own while you do that is the opposite of what a rescue
    environment is for. **Adding a token here does not ship it to the P5** —
    the boot menu does not travel over the wire (DEBTS § Explicitly NOT
    debts), so say so out loud when you add one
  - `VNCD`: launch `/bin/vncd`, the remote desktop (REMOTE.md). It listens
    on 127.0.0.1 ONLY (port 5900 unless `vncd.conf` says otherwise) and is
    reached through `SSHD`'s forwarding
    (`ssh -N -L 5900:localhost:5900`), so a boot that wants remote access
    carries both, and a GUI flag for there to be a desktop to serve. It is
    not in any shipped entry, and like every token it does NOT travel to
    the P5: that boot entry is edited there
  - `nolog` / `alllog`: Control logging (both lowercase — legacy)
  - `LOGD=<path>`: launch `/bin/logd` to append the kernel log to a file, and
    hold the kernel drainer off serial until it attaches
  - `LOGFMT=<name>`: how SERIAL renders a line — `classic` (the default and
    the layout os64 has always printed), `daily`, or `full`. NAMES ONLY: the
    cmdline is space-tokenized, so a literal layout can't survive the trip —
    those go in `/etc/logd.conf`, which configures the FILE independently
  - `SERIAL=on|off`: overrule `init_serial`'s loopback probe. Absent = trust
    the probe. Everything about serial logging hangs off its verdict, so a
    misjudging probe must not be able to cost you the wire (or resurrect the
    drain-into-a-missing-UART bug on a machine that has one)
  - `noseriallog`: **not implemented** — the token appears in limine.conf and
    used to be documented here as real, but nothing in the kernel handles it.
    Booked in DEBTS.md.

### Logging and Debugging

**Serial Logging (`kernel/src/serial_logging.c`):**
- Outputs to COM1 (0x3F8)
- QEMU redirects to `qemu_com1.log`
- `printd(DEBUG_LEVEL, fmt, ...)`: Conditional debug logging
- `printf(fmt, ...)`: Framebuffer/console ONLY (its serial half left when logd
  took over the wire — a stale "both sinks" claim here hid a real bug once).
  Serial output goes through `printd`'s per-core queues, drained by logd.
  Panics bypass everything: direct polled serial write + `logd_emergency_flush()`
  (see panic.c). Boot with `TESTPANIC` on the cmdline to verify that pipeline.

**Debug Macros:**
- Use `printd(DEBUG_SUBSYSTEM, ...)` for conditional logging
- Example: `printd(DEBUG_SCHEDULER, "Switching to task %lu\n", task->taskID);`

**Where a log line goes (the whole pipeline, 2026-08-18):**

1. `printd` filters on `kDebugLevel`, then stores a `log_entry_t` into the
   CURRENT CORE's ring (`core_log_buffers[]`, 16MB each, kmalloc'd by
   `logging_queueing_init()` — which runs in `kernel_main` right after the
   kernel stack, as early as kmalloc allows).
2. Anything printed BEFORE that (the banner, commandline, debug level — about
   four lines, all pre-allocator) goes to a 64-entry BSS ring
   (`log_store_early`) and is poured into core 0's ring at logging init. **The
   log therefore starts at tick 0.** That early ring FILLS ONCE AND STOPS; the
   main rings OVERWRITE OLDEST. Opposite policies on purpose: the early buffer
   holds the beginning of the story, the rings hold the recent past.
3. A ring-3 daemon (`/bin/logd`, launched by `LOGD=<path>`) claims the log by
   calling `klog_read`; the kernel then stays OFF the wire and the entries
   become the daemon's file. Reading IS the claim, and it is a heartbeat — a
   daemon that dies or hangs loses it within `LOG_SINK_TIMEOUT_TICKS`.
4. With no daemon, the kernel drainer writes serial itself — **unless there is
   no serial port** (`kSerialPresent`, set by `init_serial`'s loopback probe,
   overridable with `SERIAL=on|off`). On a machine with no UART (the P5),
   draining would DESTROY entries, so the rings retain instead and a restarted
   logd recovers them.
5. A full ring with nothing draining **overwrites its oldest entry and counts
   it** (`buffer->lost`). It never panics. "Never drop a byte" is aspirational
   (Chris's ruling): growth is impossible at that moment, so the choice is
   which lines to lose, and a panic loses all of them plus the machine.
6. Panics bypass all of it: direct polled serial write + `logd_emergency_flush()`.

**Line format — ONE renderer, TWO configs.** `abi/include/os64/klog_format.h`
holds the only copy of the layout logic (it used to be spelled in four places
across the ring 0/3 boundary). Escapes: `%d` date, `%t` time, `%k` ticks, `%c`
CPU, `%T` thread, `%g` category name, `%l` level, `%m` message, `%%`.
- SERIAL's format comes from `LOGFMT=<name>` on the cmdline — the only config
  channel that exists before a filesystem does.
- The FILE's format comes from **`logd.conf`**, os64's first config file:
  `key = value`, `#` comments. WHERE it is looked for is the system's business
  now, not logd's — see "The config search path" below — and the rest of the
  gradient still falls back through inherited `LOGFMT=` to `classic`. A name
  (`classic`, `daily`, `full`) or a literal layout both work; an unknown name,
  unknown escape, or a format with no `%m` is refused loudly and `classic` is
  kept.
- `%g`'s names live in the ABI header because logd cannot include `CONFIG.h`;
  `log.c` STATIC-ASSERTS every `DEBUG_*` bit against that table, so renumbering
  a flag stops the build instead of mislabeling the log.

### The config search path (2026-08-23)

**One setting says where config files are looked for, and every reader obeys
it.** Six readers each carried a private copy of the same `/home` → `/etc`
ladder (logd, husk's `husk.rc`, os64get, the resolver's `hosts` and
`net.conf`, the desktop background) until the day the sixth arrived and Chris
ruled it into existence. Full record and the two departures from the original
design in `docs/conf_path.md`.

- **`/etc/os64.conf`** is the one file never searched for — it is where the
  search path itself lives: `conf = /home/conf:/etc`, colon-separated, first
  hit wins, PATH's 1979 shape. Absent file or absent key = the built-in
  default `/home:/etc`. The shipped copy has the line COMMENTED OUT on
  purpose (the default is that line), so an untouched system is unchanged.
  Other system-wide knobs that do not belong in the environment accumulate
  here; that is the point of having a root file. A FILE and not the
  environment, because the environment freezes at spawn, is per-process, and
  the kernel's own readers have none.
- **`kernel/src/conf.c` is the only walker.** `conf_init()` runs in
  `kernel_init` after the secondary-partition sweep (the default ladder names
  `/home`, which is a mount) and before logd. `conf_find(name, out, cap)`
  answers "where is `<name>`?"; `conf_find_from(name, from, ...)` resumes a
  walk. Ring 3 asks the SAME walker through `SYSCALL_CONF_RESOLVE` (47) —
  ring 3 does not parse the ladder, which is what keeps it one ladder.
- **A NAME IS A FILE NAME, NOT A PATH.** `conf_find` refuses anything with a
  `/` in it, loudly. A reader asking for `../../etc/shadow` would be walking
  the ladder somewhere the ladder does not go.
- **`hosts`, `crontab` and `bootenv.conf` MERGE; everything else is
  first-hit-wins.** Chris's 2026-08-22 ruling: `/home/hosts` layers ON TOP of
  `/etc/hosts` so your machine names sit over the system's list rather than
  erasing it. That is why the walk is resumable at all. `crontab` joined it
  on 2026-08-29 for the same reason and with the same consequence worth
  stating out loud — a merged file can only ADD, so a `/home` copy cannot
  turn a system entry off. `bootenv.conf` (2026-08-30) merges name by name
  and is the exception to that consequence: `NAME =` with nothing after it
  unsets. A settings file is not a database: check which kind you have
  before reaching for `conf_find`.
- **`bootenv.conf` is the environment every program is born with** — read
  by the KERNEL (`kernel/src/bootenv.c`), the first reader on the ladder,
  applied to the kernel task's block right after `conf_init` and before
  anything is spawned, so logd, both shells, the desktop and cron all
  inherit it. PATH, HOSTNAME, TZ live there; the two `env_set` lines in
  `create_kernel_task` are the FLOOR for a boot with no file (the lifeboat),
  not the configuration. A cmdline `TZ=` outranks the file for that boot.
  It exists because `export TZ` in husk.rc reached only husk's children,
  and the desktop is the kernel's child — the clock gui.conf started showed
  UTC while the one husk started showed Eastern. The block is one page and
  is NOT grown for it (the kernel task's window is never remapped): a file
  that overflows it is refused loudly at the variable that did not fit.
- **`/sys/conf`** publishes the ladder, its `source:`, and one line per reader
  saying which file it actually took. Read it FIRST when a config seems
  ignored. Every resolve also prints one line naming the misses
  (`conf: desktop.conf <- /etc/desktop.conf (no /home/desktop.conf)`) under
  **`DEBUG_SYSTEM`** — not `DEBUG_BOOT`, since 2026-08-29: establishing the
  ladder is a boot milestone, but ANSWERING a lookup happens whenever a reader
  asks, and cron asks every minute forever. The bit has to say what the
  message is. `DEBUG_SYSTEM` is off by default, so turn it on when a resolve
  is the question; `/sys/conf` needs no bit at all.
- husk's lifeboat spellings (`/fat/husk.rc`, `/husk.rc`) stay hardcoded and
  stay LAST, deliberately: the lifeboat exists for the day the ext2 root is
  broken, and the search path's own root file lives on that root.
- **FOLDING CASE IS THE READER'S CHOICE, NEVER THE PARSER'S**, because os64
  has two kinds of key. A SETTING name (`position`, `format`, `start`) is
  compared with `os64_streq_nocase` — case there is noise, and
  `os64_conf_get` folds for you. A key that is DATA is compared verbatim:
  **os64get.conf's keys are FILE NAMES**, and folding `BOOTX64.EFI` would
  stop it matching, drop it through to the `*` rule, and install the
  BOOTLOADER into /bin. Silently. (Both halves earned on 2026-08-23:
  `gclock.conf` shipped `Position` against a `"position"` compare and every
  setting in it was ignored — and the "just lowercase the keys" cure was
  checked before shipping and would have misrouted Limine.) Values are ALWAYS
  verbatim: `%t` and `%T` are different logd escapes, and paths are
  case-sensitive on ext2.
- **Settings can be written back**, and three rules make that safe
  (`os64_conf_write` / `os64_conf_set`, libos64): it writes to the **top of
  the ladder** (/home) rather than to whatever it read, because /etc is the
  system's and every build rewrites it; it **merges** line by line so
  comments and unrelated settings survive a save; and it publishes by writing
  a PER-SAVER temp — `<path>.<taskid>.<seq>.new`, so two tasks or two
  threads saving the same file never share one (Codex #29 rd7/rd8) —
  committing it with `os64_sync`, and **renaming over** — atomic replace
  (syscall 43) is exactly what write-a-temp-then-publish is for. Anything
  that looks for a stray temp matches `<base>.*.new`, as conftest does. `/tests/conftest` is the fixture that
  proves all three, in the ring-3 suite.
- **An app can read its own window back** (`os64_gui_window_get_state`, 48):
  frame rect in create's units plus the live flags. Without it no app could
  learn anything the user did to its window — drag, resize, Ctrl+Alt+P — so
  none could save what you had arranged.
- **`gui.conf` says what starts with the desktop** — read by **`/bin/desktop`,
  the ring-3 desktop shell** since 2026-08-25 (it was `gui/startup.c` before
  that): `start = /bin/gterm`, repeatable and in order. The legacy `hello`
  window and its `hello = yes|no` key were **retired 2026-08-25** (Chris: "if
  I want to reminisce, I can run an old build"), and that key was the last
  thing making the KERNEL read this file — `gui/startup.c` is gone and
  gui.conf has exactly one reader. The
  rule worth knowing: **if the file exists, its `start` lines are the whole
  list — even when there are none**, which is how "start nothing" is
  spelled; the built-in demo pair applies only when no `gui.conf` is found at
  all. This
  exists because GUI programs used to be launched from `husk.rc`, which runs
  in EVERY husk (VT1 and VT2 both start one, so you got two of everything)
  and runs on text boots too (where every GUI line failed once per terminal).
  A desktop app's startup belongs to the desktop.

**`/sys/log`** reports it all live: sink state, serial presence, active format,
and per-core `used`/`lost`. Read it FIRST when the log misbehaves — it answers
"is something stuck in the buffers?" in one `cat`.

**`/sys/gui`** is the desktop's: who waits for `kGuiLock` and who holds it,
per site, the compositor's passes, pixels and holds (GUI_LOCK.md), and
`publish to glass:` — how long a client's published pixels waited to reach
the framebuffer, by length, with publishes nobody could see counted as
`voided`. Read it FIRST when the desktop stalls or a moving picture judders;
`cat` before and after a workload measures it, and `/tests/glassbench`
does exactly that for a full-window publisher at a video's rate.
Its `frame clock:` block is the tearing in numbers (FRAME_CLOCK.md, GUI_LOCK.md
§ The frame clock, measured): the display's refresh rate and frame, and at
each copy to the framebuffer where the display's sweep was and whether it
overtook the copy (`torn`). It needs a BEAM (`kernel/src/driver/display/`):
a seam that says which line the display is reading, and drivers behind it.
`beam_amd_dcn` serves the P5's Radeon (`1002:1681`), reading one counter
through pages mapped READ-ONLY and uncached; it never writes to the chip.
Each chip it knows is a table row citing the Linux source of every
register address. Without a beam (QEMU, a chip no driver knows) the block
says `source none` and why; `beam:` lines under
`DEBUG_BOOT` say what the boot found. Its arithmetic is
`kernel/src/gui/frame_clock.c`, pure: `tools/test_frame_clock_host.sh`
judges copies beside a model display, and
`tools/test_frame_clock_mutants.py` breaks each rule
(`mutants_parallel.py ... --with kernel`).
**The frame clock paces the compositor** (FRAME_CLOCK.md, § 9 the states;
GUI_LOCK.md § The frame clock, running): pinned to the LAST CPU, it wakes
by its own CPU's one-shot the lead before the blank (`frame_wake_set`, the
timer's second writer beside the lease: it sets the timer again after every
return from its halt, which is what lets the two share it), aims, and copies
at the blank in strips; a missed blank holds the frame a refresh, counted
by cause, and a frame held once that misses again is FORCED onto the glass
wherever the sweep is, so the screen never freezes (it may tear). **Its wake
keeps its CPU** (scheduler.c `sched_frame_claim_locked`): a wake and a nudge
are scheduler passes, and without the claim a pass gave the CPU to whatever
shared it and had aged most, at every wake (the P5's freeze, 2026-11-17,
`env PINCPU=11 fpu_demo`). The compositor publishes its wake
(`kSchedFrameDueUs`); from it to the next plan a pass on that CPU takes it
over aging (`expedite`), and another thread dispatched there before it has
its lease cut at it. While it runs, with four CPUs or more, its CPU
is RESERVED: only threads pinned there run on it (`kSchedReservedCPU`,
read by every pass's eligibility test), and `/sys/gui` takes `reserve on`
/ `reserve off` lines to compare. With nothing to show it STOPS, which is
the old hlt-wait plus a nudge (`gui_frame_nudge`, lock-free, which owes the
compositor the next pick on its CPU). Without a beam
it runs free at 60 Hz. `/sys/gui` says whether it is running, for how long,
whether the CPU is withheld, its frames, late ones by cause and the forced,
the lead, the aim and its wakes, and **`frame clock stalls:`**, the
tripwire's count of half-second episodes with damage owed and nothing shown
or, with work to do, the compositor's loop still (each logged under `DEBUG_EXCEPTIONS`; none
is the expected number; `echo stall 1500 > /sys/gui` proves it on any
machine). `NOFRAMECLOCK` turns it off for a boot, as do one CPU,
`SCHED=periodic` and `NOBACKSTOP` (the frame wake shares the CPU's timer
by the lease's discipline).
**Ring 3 gets the display's frame** (FRAME_CLOCK.md § 6, the request's
states): `os64_gui_frame_request` (syscall 69) asks for an owned window's
next frame, one-shot, and the answer is `OS64_GUI_EVENT_FRAME` in its queue,
coalesced outside the ring (one waits unread at most), with the frame's
number (a count of the display's refreshes, so a rise of more than one
means refreshes went by unanswered), when its blank began and the period.
A frame answers only requests made before its pass. A covered window is
answered nothing, and only shown waiters keep the clock running; with the
clock off, answers ride the tick-driven passes, a period apart at least.
`OS64_GUI_FRAME_IF_DRAWN` asks only if the window has published since it
last asked (the kernel keeps the mark: every publish passes through it), so
an idle program is never the clock's customer. `os64_gui_frame_take` (70)
takes the answer alone, leaving every other event, for a pacer inside a
program's own loop: **`os64_frame_wait` is built on both**, paced by frames
for a bound window, a budget of 100 ms or less, while it draws; sleeping
otherwise. `/sys/gui`'s `frame requests:` line; fixture `/tests/frametest`;
`glassbench -p frame`.

**Failure fingerprints (logging):**

| Symptom | Cause |
|---|---|
| Log goes quiet, `/sys/log` shows every ring EMPTY, logd idle, serial silent | `kDebugLevel` was suppressed — `Ctrl+~` toggles it to `DEBUG_BOOT\|DEBUG_EXCEPTIONS` and back (it was a BARE `~` until 2026-08-18 and got hit by accident). The notice prints to the glass now, and `s_debug_suppressed`/`s_saved_debug_level` hold the state |
| A `/etc/logd.conf` setting does nothing | Missing the `key = ` (writing only the value is the natural mistake), or the file is past the reader's 8KB cap. logd complains on the console AND at the top of the log file |
| Replayed boot lines all share one timestamp | Fixed 2026-08-18: logd derives each line's clock from its ticks, not from drain time. If it returns, `logd_clock_for` is where |
| `tail`: "follow failed (-2)", or logd releasing the sink mid-session | FatFs makes a write-open EXCLUSIVE. Only happens on FAT — `/home` is ext2 now on both the P5 and QEMU |

### Testing

**Test Framework (`kernel/include/test_framework.h`):**
- `test_framework_init()`: Initialize test infrastructure
- `test_run_preboot()`: Tests run before scheduler starts
- `test_run_postboot()`: Tests run after the scheduler, BEFORE the shell is seated
- LATE phase (`late_tests_thread`): slow tests, on a kernel thread started once the
  shells are up — so they cost the user nothing. A late test runs beside a LIVE
  machine: see TEST_PHASE_LATE in test_framework.h for what may move there
- Test files in `kernel/test/`

**THE PROOF HARNESS LIVES IN `/tests`, NOT `/bin`** (ruled 2026-08-29). `/bin`
is the programs and tools a person runs; `/tests` is what proves the system
works — the badge-code fixtures `testrun` spawns, and the acceptance probes
you drive by hand when a feature is on trial (`gfxprobe`, `ptyprobe`,
`ttyprobe`, `uiprobe`, `gkeys`, `keytest`). Demos that exist to be *enjoyed*
rather than to prove something stayed in `/bin` (`gbounce`, `glogo`,
`fpu_orbit`).

- **The routing key is the SOURCE DIRECTORY, and nothing else.**
  `userland/apps/<name>/` → `/bin`, `userland/tests/<name>/` → `/tests`,
  `kernel/test/elf/` → `/tests`. No list of "which names are tests" exists
  anywhere, so none can go stale — moving a directory moves the program, on
  both the ext2 root and the FAT lifeboat.
- **The lifeboat carries `/tests` too**: it exists to be trusted while
  everything else is suspect, and one that cannot demonstrate the CPU, the
  kernel and the syscall floor are sound is asking to be taken on faith at
  the worst possible moment. Its `/lib` is copied without DWARF (the root
  GNUmakefile says why): the partition is small, and the debug info was
  most of every library.
- **`PATH=/bin:/tests`, in that order** (seeded in `kernel.c`), so fixtures
  stay typeable while a fixture can never shadow a command of the same name.
- **Fixtures draw link bases from the same pool as apps** (`app_bases.py` is
  fed both lists) — a fixture is an ordinary non-PIE ET_EXEC, and two
  programs at one base is the same debugger ambiguity whichever tree they
  came from. `app_bases.gdb` carries `add-symbol-file` lines for both.
- **Why it was worth doing on its own:** two directories make a name
  collision impossible rather than merely unlikely. `hog` existed twice —
  Chris's measuring instrument in `userland/apps` and a zero-syscall spinner
  in `kernel/test/elf` — both aimed at `/bin/hog`, and the instrument is what
  reached the image. `test_backstop_preemption`, whose entire premise is a
  thread that never enters the kernel, had been spawning the one that reads
  the clock as it spins. The spinner is now `/tests/nosyscall`, named after
  the property that makes it useful. Note the two image builders break such a
  tie by OPPOSITE rules and neither says a word: `debugfs write` refuses an
  existing name (first writer wins), `mcopy -o` replaces it (last one wins).

## Important Implementation Details

### Address Space Layout

- **Kernel code/data**: 0xffffffff80000000 - 0xffffffffffffffff
- **HHDM (physical memory)**: Offset provided by Limine (stored in `kHHDMOffset`)
- **Task heap**: 0x70000000 - 0x00007fffffffffff
- **Task environment**: Virtual mappings at `TASK_ENVP_VIRT`, `TASK_ENV_VIRT`
- **Paging structures**: Pool of identity-mapped pages for page tables

### Key Global Variables

- `kKernelPML4` / `kKernelPML4v`: Kernel page table (physical and virtual)
- `kHHDMOffset`: Higher-half direct map offset
- `kKernelTask`: Kernel task structure
- `kIdleTasks[]`: Idle tasks for each CPU core
- `kRootFilesystem`: Mounted root filesystem
- `kBlockDeviceDList`: Linked list of block devices

### Calling Conventions

- x86_64 System V ABI (Linux/Unix calling convention)
- Arguments: RDI, RSI, RDX, RCX, R8, R9, then stack
- Return value: RAX
- Assembly uses Intel syntax (`-masm=intel`)

### Common Pitfalls

1. **Virtual vs Physical Addresses**: Always convert with `PHYS_TO_VIRT()` / `VIRT_TO_PHYS()` macros
2. **Page Alignment**: Addresses for paging functions must be page-aligned (4KB)
3. **Interrupts**: Disable interrupts (`cli`) when modifying shared scheduler state
4. **CR3 Reload**: After modifying page tables, reload CR3 with `RELOAD_CR3` macro
5. **Task Creation**: `task_create()` needs valid parent task for environment inheritance

## File Organization

```
kernel/
├── src/
│   ├── main.c              # Boot entry point
│   ├── kernel.c            # Kernel initialization
│   ├── scheduler.c         # Task scheduler
│   ├── task.c              # Task management
│   ├── thread.c            # Thread management
│   ├── elf_loader.c        # ELF binary loader
│   ├── memory/
│   │   ├── paging.c        # Virtual memory
│   │   ├── allocator.c     # Physical page allocator
│   │   ├── kmalloc.c       # Kernel heap
│   │   └── vma.c           # Virtual memory areas
│   └── driver/
│       ├── block/          # Block devices & partitions
│       ├── filesystem/     # VFS, FAT, ext2
│       │   └── vfs/
│       └── system/         # Hardware drivers
│           ├── ahci.c      # SATA
│           ├── nvme.c      # NVMe
│           ├── pci.c       # PCI bus
│           └── acpi.c      # ACPI
├── include/                # All header files
├── test/                   # Kernel tests
│   └── elf/                # Test ELF programs
└── GNUmakefile
```

## QEMU Configuration

The default QEMU configuration (in root `GNUmakefile`):
- 8GB RAM (`-m 8g`)
- 8 CPUs (`-smp 8`; `QEMU_SMP=<spec>` on the make command line changes it,
  and `make run-sparse` boots the 3900X's sparse APIC layout, 24 CPUs)
- Serial output to `qemu_com1.log`
- Telnet monitor on port 55555
- NVMe disk image at `disk/os64.img` (64MB FAT partition)

To change config, edit `QEMUFLAGS` in root `GNUmakefile`.

## Working with Code

### Adding a New System Call

1. Define syscall number in `kernel/include/syscall.h`
2. Add handler in `kernel/src/syscall.c`
3. Update syscall dispatch table
4. Implement in assembly wrapper if needed

### Adding a New Driver

1. Create source file in appropriate `kernel/src/driver/` subdirectory
2. Add header to `kernel/include/driver/`
3. Initialize in `kernel_init()` (kernel/src/kernel.c)
4. Hook into VFS or block device layer as appropriate

### Modifying the Scheduler

- Scheduler code is in `kernel/src/scheduler.c` and `kernel/src/scheduler.S`
- Core-local storage accessed via `get_core_local_storage()`
- Always disable interrupts when modifying thread queues
- Test thoroughly with SMP enabled (multiple cores)

## Coding Style and Best Practices

### Extern Declarations

**Always place `extern` declarations at the top of the file, never inside functions.**

```c
// GOOD - at top of file
extern uintptr_t kKernelPML4;
extern uintptr_t kHHDMOffset;

void some_function(void) {
    // use kKernelPML4
}

// BAD - inside function
void some_function(void) {
    extern uintptr_t kKernelPML4;  // Don't do this!
}
```

This makes external dependencies clear and easy to find at a glance.

### Context Switching Between Task and Kernel Space

**Problem**: When running in task context (task's CR3 loaded, task's own stack),
you cannot safely access kernel structures — the task's stack lives at a
lower-half VA that is NOT mapped in kKernelPML4, and kernel data may not be
mapped in the task's address space. You must switch RSP to a kernel stack and
CR3 to kKernelPML4 first.

**The subtle trap — do NOT "switch, then reload cls".** This recipe (which this
file used to recommend) is broken at `-O0`: reloading `cls = get_core_local_storage()`
*after* the switch **stores the result into a local**, and that local is `[rbp-X]`
— still on the OLD task stack, because `mov rsp` does not move `rbp`. Every C
local after the switch (`cls`, `thread`, `task`, …) is accessed through that
stale `rbp`. It only *appears* to work because the lower-half VA happens to map
to *some* page under kKernelPML4, so the store/reload is self-consistent — while
silently scribbling on the wrong physical page, one `-O2` rebuild away from a
fault.

```c
// WRONG — the reload writes cls to a local on the old (now-unmapped) stack:
__asm__ volatile("mov rsp, %0" :: "r"(kernel_rsp));
__asm__ volatile("mov cr3, %0" :: "r"(kKernelPML4) : "memory");
cls = get_core_local_storage();          // stores to [rbp-X] on the OLD stack — UB
thread_t *thread = cls->currentThread;   // and every local access after is stale
```

**Correct rule: never touch a C local across the switch.** Get everything you
need into *registers* before the switch, then transfer control to code that runs
in a fresh frame on the new stack.

**Case 1 — the function does not return (e.g. `task_exit`).** Switch RSP/CR3 and
immediately `call` a `noinline` continuation, with NOTHING in between. The `call`
touches no local (it pushes the return address onto the already-switched kernel
stack), and the continuation's prologue puts its `rbp` on the kernel stack, so
all of *its* locals are valid:

```c
static void __attribute__((noinline)) task_exit_finish(void)
{
    // Fresh frame on the kernel stack; GS-based cls is valid under any CR3.
    core_local_storage_t *cls = get_core_local_storage();
    // ... all kernel-context work here ...
}

void task_exit(void)
{
    core_local_storage_t *cls = get_core_local_storage();
    // 16-align so the `call` keeps SysV alignment (rsp%16==8 at callee entry).
    uintptr_t kernel_rsp = (cls->kernel_interrupt_stack_top - 16) & ~(uintptr_t)0xF;

    // One asm block, NOTHING between the switch and the call. All operands are
    // loaded into registers BEFORE the switch, while rbp is still valid.
    __asm__ volatile(
        "mov rsp, %0\n\t"
        "mov cr3, %1\n\t"
        "call %2\n\t"
        :: "r"(kernel_rsp), "r"((uint64_t)kKernelPML4), "r"(task_exit_finish)
        : "memory");
    __builtin_unreachable();
}
```

**Case 2 — the function must return (e.g. `call_in_kernel_context`).** A
run-and-never-return continuation won't do: whichever frame restores RSP/CR3 has
to read the saved values, and that frame's `rbp` is the stale one. Do the whole
dance — save → switch → call → restore → switch-back — in a naked asm trampoline
(or one inline-asm block) so no C local is ever touched across a switch. Stash
inputs in CLS (GS-relative) beforehand, precisely because GS is valid under any
CR3/RSP.

**Key points**:
- CLS is reachable from any CR3 (shared upper-half) via `get_core_local_storage()`
  (GS:0) — that's why it's the safe place to stash values across a switch.
- Load everything you need into registers BEFORE `mov rsp`; after it, `rbp` is stale.
- The `"memory"` clobber on the CR3 load prevents the compiler reordering memory
  accesses across the switch.

**Symptoms of getting this wrong**:
- Intermittent corruption of unrelated kernel memory (the wrong physical page
  behind the stale `rbp`), or a #PF/#GP in the switch path if that VA is unmapped.
- Often masked at `-O0` and only surfaces under different codegen or memory layout.

### Writing to Task Memory from Kernel via the HHDM (preferred)

**Problem**: When the kernel needs to write to task memory (e.g., writing a
return address to a task's stack), the task's pages are mapped at a task-local,
lower-half VA that is NOT present in kKernelPML4. You cannot write through the
task VA directly.

**Bad Solution**: Use `kmalloc()` for task stacks — this makes them permanently
accessible from kernel space, defeating memory isolation.

**Solution (since the lazy-HHDM change)**: Translate the task VA to its physical
page through the task's own page tables, then write through the HHDM alias. Any
allocator-owned page (which task stacks/heap are — they come from
`allocate_memory_aligned()`) is reachable at `phys | kHHDMOffset` in kKernelPML4
*while allocated*, so no temporary mapping is needed:

```c
// Allocate with allocate_memory_aligned() - keeps it isolated,
// but it IS HHDM-reachable from the kernel while allocated.
uintptr_t phys = allocate_memory_aligned(size);

// Map only into task's PML4 (task sees it at its lower-half VA)
paging_map_pages(task->pml4v, virt, phys, pages, flags);

// Later, when the kernel needs to write to it:
// 1. Resolve the task VA to physical via the task's OWN page tables
uintptr_t phys_addr = paging_walk_paging_table((pt_entry_t*)task->pml4v, task_virt_addr);

// 2. Write through the HHDM alias — no temp mapping, no unmap, no TLB dance
if (phys_addr && phys_addr != 0xbadbadba)
    *(uint64_t *)(phys_addr | kHHDMOffset) = value;
```

**Why not a scratch temporary mapping**: The old technique mapped the page at a
fixed scratch VA in kKernelPML4, wrote, then unmapped. Do NOT resurrect it, and
in particular never reuse `0xffffffff80000000` as the scratch VA — that is the
kernel link base, so mapping/unmapping there clobbers the kernel's own first
text page. The HHDM write above supersedes it entirely.

**Validity note**: `phys | kHHDMOffset` is valid only while the page is
allocated. That is always true right after you allocate/map it (e.g. at
thread-creation time). Touching it after free is the intentional use-after-free
tripwire — see the HHDM section below.

### HHDM (Higher-Half Direct Mapping) — Lazy Maintenance

**The rule (since July 2026): physical memory is HHDM-mapped in the kernel
page tables exactly while the allocator considers it allocated.**

- ANY allocator-owned memory — `kmalloc()`, `kmalloc_aligned()`, AND
  `allocate_memory_aligned()` — **IS** accessible via `phys | kHHDMOffset`
  while allocated, on every memory map (no more layout luck).
- Freed or never-allocated RAM is **deliberately unmapped**: touching it via
  the HHDM page-faults with a "use-after-free or wild pointer?" panic. This
  is a designed tripwire (DEBUG_PAGEALLOC-style), chosen over an eager
  Linux-style full direct map.
- Mechanics: a frame run is mapped (`paging_hhdm_map_range()`) before the
  frame lock is released and unmapped (`paging_hhdm_unmap_range()`) before
  the run is freed; inside a ledger chunk the ledger maps each extent it
  carves and unmaps what its frees fully contain (see paging.h for the
  boundary-page rules), pinning the chunk's frames in between so liveness
  stays a one-load answer. A free broadcasts a TLB-shootdown IPI, not
  waited for; a region a task gives back goes through a batch
  (`frame_batch.h`, TLB_BATCH.md), one broadcast before each batch of up
  to 128 frames and one after the last, counted in
  `/sys/memory/shootdown`. Early-boot
  allocations are retro-mapped when `init_os64_paging_tables()` builds the
  real tables. MMIO/reserved regions still require explicit mappings.

**When to use each**:
- `kmalloc()`: For kernel data structures that need to be permanently accessible
- `allocate_memory_aligned()`: For task-specific memory (stacks, heap pages) —
  note it IS kernel-visible via HHDM while allocated, so the temporary-mapping
  technique above is no longer strictly required for reading/writing task
  pages from the kernel (it remains valid, just redundant)
- `kmalloc_dma(length, &phys)`: For memory a DEVICE will read or write
  (descriptor rings, bounce buffers, PRP lists). Returns the HHDM pointer the
  KERNEL uses; writes the physical address — the only address the device ever
  sees — to `*phys`. Page-aligned, zeroed, ordinary write-back cacheable (x86
  DMA is coherent), freed with plain `kfree(va)`. It IDENTITY-MAPPED until
  2026-08-19 — never resurrect that: the phys-as-pointer convenience leaked
  unmapped-on-free writable mappings and collided high phys with kernel VAs

**Converting addresses**:
- Physical to HHDM: `phys | kHHDMOffset` (valid iff the memory is currently allocated)
- HHDM to Physical: `hhdm - kHHDMOffset`

**Locking**: two interrupts-disabled spinlocks, `kFrameLock` (the frame
table) and `kMemoryStatusLock` (the ledger); when both are held, the
ledger's is taken first — allocations happen concurrently from page-fault
handlers on multiple cores. Never call allocate/free while holding another
spinlock that a fault path might also take.

### Static Variables and SMP Safety

**Warning**: Using `static` variables in functions can create race conditions in SMP (multi-core) systems.

```c
// NOT SMP-safe - race condition if multiple cores call this simultaneously
void some_function(void) {
    static kernel_read_params_t params;  // Shared across all cores!
    params.file = file;
    // If another core calls this function, 'params' gets clobbered
}
```

**Solution**: Use per-CPU storage via core-local storage:

```c
// Add field to core_local_storage_t with meaningful prefix
// Example: cikc_ = call_in_kernel_context (the function that owns these variables)
typedef struct {
    // ... existing fields ...

    // cikc = call_in_kernel_context (vma.c context switching scratch space)
    void (*cikc_saved_func)(void*);
    void *cikc_saved_arg;
    uint64_t cikc_saved_cr3;
    uint64_t cikc_saved_rsp;
} core_local_storage_t;

// Access via CLS
void call_in_kernel_context(void (*func)(void*), void *arg) {
    core_local_storage_t *cls = get_core_local_storage();
    cls->cikc_saved_func = func;
    cls->cikc_saved_arg = arg;
    // Each core has its own isolated copy
}
```

**Naming Convention for CLS Scratch Variables**:
- Use a meaningful abbreviation as prefix (e.g., `cikc_` for `call_in_kernel_context`)
- Add a comment above the variables explaining what the abbreviation stands for
- This prevents accidental reuse in unrelated functions
- Makes it clear which function owns these scratch variables

### Writing to Task Memory from Kernel

When creating threads, the return address needs to be written to the task's stack. The stack may only be mapped in the task's PML4, not kKernelPML4.

**Do NOT special-case ktask here.** This section used to show a
`task->pml4v == kKernelPML4v` branch that wrote through the task VA directly
for "ktask/idle". Two things retired it:

1. **Idle tasks no longer share kKernelPML4** (2026-07-25). ONE TASK, ONE
   ADDRESS SPACE is now the rule — only ktask itself uses the kernel PML4.
   The old sharing meant N+1 tasks mapped their private blobs at the same
   FIXED lower-half VAs (`TASK_ARGV_VIRT`, `TASK_ENV_VIRT`,
   `TASK_EXIT_TRAMPOLINE_VIRT`), each silently destroying the last one's
   mapping. See the address-space note in `task_initialize` for the whole
   story; `/proc` is what finally made it visible.
2. The **unconditional** page-walk + HHDM write (previous section) is correct
   for every task including ktask, so the branch bought nothing but a way to
   be wrong. `createThread` (thread.c) already does it this way:

```c
// Correct for ANY task, no special cases:
uintptr_t phys_rsp = paging_walk_paging_table((pt_entry_t*)task->pml4v, newThread->regs.RSP);
if (phys_rsp && phys_rsp != 0xbadbadba)
    *(uintptr_t *)(phys_rsp | kHHDMOffset) = (uintptr_t)&task_exit_with_retval;
```

**The general rule this leaves behind:** a fixed per-task virtual address is
only safe in an address space that belongs to exactly one task. If you ever
make two tasks share a PML4 again, every fixed lower-half VA in `task_create`
becomes a collision, and a shared counter (ktask's `ktask_reserve_virt` is
the one left, and it serves ktask alone) will NOT save you — it only covers
counter draws, not constants.
