# Releasing a region costs one broadcast a page: the design (Fable, 2026-12-25)

Chris's go: 12/25 ("Agreed on both decisions"). Design mine, build builder C's
after the take-back and pin PRs, review Codex's (kernel concurrency).
Read first: DEBTS "Batch TLB
shootdowns during populated-region release" and "A mapping released under a
running task is invalidated on the calling CPU only",
`docs/webp-evidence/memory-profile.md` § Repair direction,
`docs/design/pending/THREAD_STACKS.md` § The waited invalidation.

## 1. What happens today (read from the code, userland at 5ad27d8f2)

`syscall_unmap` (syscall.c), for each 4 KiB page of the region:

| step | where | lock held |
|---|---|---|
| walk, clear the task's entry, `invlpg` on this CPU | `paging_unmap_page` | `signalLock`, `pageLock` |
| poison the frame (0xFE) | `frames_free_bytes` | `signalLock`, frame lock |
| clear the frame's HHDM entry, `invlpg` on this CPU | `paging_hhdm_unmap_range` | same |
| **IPI every other CPU** (each reloads CR3; not waited for) | `mpSendInvTLB` | same |
| release the frame | `frames_free` | same |

So a 1 MiB pool is 256 broadcasts, each to every other CPU. Task burial's
reclaim (`task_release_vmas`, task.c) is the same walk and pays the same, on
kworker, for a program's whole resident set.

What that one broadcast is doing, which nothing says in one place:

1. **For the HHDM alias** it bounds how long another CPU can miss the
   use-after-free tripwire. A stale entry there can never give a wrong
   translation (paging.c says so), so it needs no wait and no order.
2. **For the task's own mapping** it is the only thing that makes a sibling
   thread on another CPU drop its translation of the page. It is sent before
   the frame is released and not waited for. That is the hole DEBTS books
   ("...invalidated on the calling CPU only"): the frame can be handed out
   while a sibling still reaches it.
3. `signalLock` across the clear is what keeps a signal frame's store off a
   freed page: delivery resolves and stores inside one hold, so it lands
   wholly before the clear or finds nothing after it.

No kernel mapping is global, so a CR3 reload drops both kinds.

## 2. Two shapes, and my lean

**S1, the batch (this slice).** Clear a batch of entries, broadcast ONCE,
release the batch's frames with no broadcast of their own, and broadcast once
more when the region is done. Same promises as today, in the same order, at
2 broadcasts a pool where there were 256. Nothing waits, nothing is deferred,
no allocation, the books move when they move today.

**S2, the waited release (a later slice of its own).** Unmap clears the
entries and hands the frames to kworker, which runs ONE waited round
(`tlb_shootdown_wait`) for everything queued and then releases. That pays
the hole in (2) above and takes even the frees off the caller's thread. It
also changes when memory comes back (after kworker's round, not at the
syscall's return), needs a queue that costs no allocation (linked through
the dead frames), a way for a test to wait for it, and an answer for an
allocation that fails while frames are queued. It is the cure DEBTS names
and it is a lifetime change that wants its own lifecycle table and round.

**Lean: S1 now, S2 after, as two PRs.** S1 is small, removes the stall, and
is no weaker than today at any point (§ 5). S1's batch is the thing S2
changes the last step of, so nothing is thrown away. S2 is Chris's to order.

## 3. S1: the batch

One door, `kernel/src/memory/frame_batch.c` (+ `frame_batch.h`):

```c
#define FRAME_BATCH_MOST 128            // 1 KiB of addresses, on the caller's stack
typedef struct { const frame_batch_ops_t *ops; uint32_t n; bool broadcast_owed;
                 uint64_t phys[FRAME_BATCH_MOST]; } frame_batch_t;

void frame_batch_begin(frame_batch_t *b, const frame_batch_ops_t *ops);
// A frame whose entry in the task's tables has ALREADY been cleared.
// Releases the batch first when it is full.
void frame_batch_add(frame_batch_t *b, uint64_t phys);
// Releases the batch when it is full, so that the next add only stores: for
// a caller that adds under a lock it must not free under.
void frame_batch_make_room(frame_batch_t *b);
// Releases what is held, then the closing broadcast if any frame was
// released since the last one. Every begin is closed by an end.
void frame_batch_end(frame_batch_t *b);
```

`release` (private) is: one broadcast; then each frame through
`free_memory_quiet` (poison, HHDM clear with this CPU's `invlpg`, release,
all under the frame lock as today, NO broadcast); `n = 0`; `broadcast_owed`.
`end` is `release` when `n != 0`, then one broadcast when `broadcast_owed`.
`make_room` is `release` when `n == FRAME_BATCH_MOST`: unmap calls it before
it takes `signalLock` for a page, so the add inside that hold is a store and
nothing is freed under the lock. The host model checks that an add after
`make_room` releases nothing; the mutants `make-room-never` and
`make-room-early` break it.
A region of k batches costs k + 1 broadcasts: the broadcast that opens
batch i+1 is also the one that closes batch i's HHDM entries.

The order and the bookkeeping (what is held, when a broadcast is owed, the
full batch, the partial last one) are PURE: `frame_batch.c` takes its two
verbs (`broadcast`, `free_quiet`) through a small ops struct, as the other
pure cores do, so `tools/test_frame_batch_host.sh` steps it beside a model
of CPUs' translations and `tools/test_frame_batch_mutants.py` breaks each
rule.

The kernel's two verbs and the books are `kFrameBatchOps` and
`kFrameBatchBooks` in `frame_batch_kernel.c`, so `frame_batch.c` stays pure.

`free_memory_quiet(phys)` is `frames_free_bytes` with the broadcast lifted
out: `paging_hhdm_unmap_range` splits into the clearing half
(`paging_hhdm_unmap_range_local`) and the existing function, which is the
local half plus `mpSendInvTLB()`. `free_memory` keeps its behaviour for
every other caller. `free_memory_quiet` is named in allocator.h with its
rule: a caller owes a broadcast before it is done (`frame_batch_kernel.c` is
the caller; the audit in § 7 holds that). A ledger extent shares its pages
with live neighbours, so `free_memory_quiet` frees one as `free_memory` does,
broadcast and all.

The broadcast now has a caller with interrupts on (burial, from kworker),
where every earlier one ran under an irqsave lock. An ICR send is a wait
and two writes to one CPU's register, so `send_ipi` keeps interrupts off
from the wait to the low write (a handler's own IPI between them would
redirect ours or be overwritten while busy, and a move would send the low
half through another CPU's ICR), and `mpSendInvTLB` keeps them off across
its loop, so the CPU it skips is the CPU it runs on.

### The call sites (the class: a loop that frees a frame a page)

| site | today | S1 |
|---|---|---|
| `syscall_unmap` (syscall.c) | 1 broadcast a resident page | the batch; the per-page `signalLock` + `pageLock` round stays around the walk and the clear; the frame goes to the batch INSIDE that hold (a store to the caller's stack), and is released outside it |
| `task_release_vmas` (task.c), burial's reclaim | 1 a resident page, on kworker | the batch (no thread of the task is left, so its opening broadcast is only the HHDM's; one door is worth more than one broadcast) |
| `shared_object_unload_locked` (shared_object.c), a library's cached pages at refcount zero | 1 `kfree` a resident page | NOT in S1: it is on neither measured path (a library's resident pages, once, at its last user's exit), it frees through `kfree` rather than `free_memory`, so it would be a second road into the quiet free, and it runs under the registry lock, which § 5's argument does not cover. DEBTS books it, with the cure: a third caller of the same door |
| `arena_destroy` (arena.c), a paging arena's growth chain | 1 `kfree` a block, each a run of pages | unchanged: a handful of runs, one broadcast each |
| `task_arena_destroy` (task_arena.c) | `paging_unmap_page` a page, then one `kfree` of the buffer | unchanged: one free |
| `gui_canvas_pages_release` (gui_client.c), a canvas | `paging_unmap_pages`, then one `free_memory` of the run, under `signalLock` | unchanged: one run, one broadcast |
| `plane.c:294`, `gui_client.c:147/320`, `thread.c` (stack refusals), `thread_reap.c` (one run a stack, after its waited round), `simple_exceptions.c:1134`, `task.c:996`, `kmalloc.c`, the NIC drivers' teardowns | one or two frees a call | unchanged |

Every `free_memory` or `kfree` in a loop over pages is in this table, with
its answer.

## 4. Lifecycle of one frame through the batch

| state | entered by | the task's entry | HHDM | frame table | who can still reach it |
|---|---|---|---|---|---|
| mapped | fault | present | mapped | live | the task, the kernel |
| cleared, held | `frame_batch_make_room` outside the locks (a full batch is released there), then `paging_unmap_page` under `signalLock`+`pageLock`, then `frame_batch_add`, a store | gone; gone from this CPU's TLB | mapped | live (still the task's) | a sibling's CPU through a stale translation (a late unmap, harmless: the frame is still the task's); the kernel through the HHDM |
| broadcast sent | `release` | other CPUs told to reload | mapped | live | a CPU that has not yet taken the IPI (today's hole, unchanged) |
| released | `free_memory_quiet` | - | cleared here; stale elsewhere until the next broadcast | free | nobody rightly; another CPU's stale HHDM entry misses the tripwire until the closing broadcast |
| closed | the next batch's broadcast, or `end`'s | - | - | free | nobody |

A frame is never free and HHDM-mapped, nor live and HHDM-unmapped: both
change under one frame-lock hold, as today.

## 5. Why S1 is no weaker than today, promise by promise

| promise | today | S1 |
|---|---|---|
| a broadcast is sent after a page's entry is cleared and before its frame is released | per page | per batch: every frame in the batch was cleared before the batch's broadcast and is released after it |
| the time a sibling has between the broadcast and the release | a few instructions | the same for the batch's first frame, longer for every later one |
| a signal frame's store never lands on a freed page | clear and free inside one `signalLock` hold | the CLEAR is inside the hold; delivery resolves and stores inside one hold of its own, so it stores before the clear (frame live, and it stays live until the batch releases) or resolves nothing after it. The free needs no hold. The table below holds every reader that resolves a task's entry and then touches the frame through the HHDM |
| a fault's publish lands wholly before the walk or finds the mapping delisted | `pageLock` around the walk and clear | unchanged |
| the HHDM tripwire's lag on another CPU is bounded | one broadcast a free | at most one batch's releases, then a broadcast |
| interrupts-off time | the syscall's whole length (a syscall runs with them off) | shorter: fewer IPIs sent |
| frame-lock hold | one frame | one frame (unchanged; no batch is freed under one hold) |

A reader that resolved before the clear has its frame released later than
today; one that resolves after the clear finds nothing. So no reader has a
window S1 widens. The readers, with the lock each resolves under:

| | reader | resolves | touches | lock | can it meet a batched frame |
|---|---|---|---|---|---|
| (a) | signal delivery, §5 / §9 / §10 (`signal_write_user`) | `paging_resolve_user_writable`, again before every 8-byte store | the store, through the HHDM | `signalLock`: resolve and store in one hold | unmap clears under `signalLock`: delivery stores before the clear (the frame is the task's until its batch is released) or resolves nothing after it. Burial: no thread is left to deliver to |
| (b) | `allocator_copy_from_task_va`: `/proc/<id>/mem`, the heap report, `stack_trace`, the fault forensics' code bytes | walks every level itself | `memcpy` through the HHDM | `kFrameLock`, `frames_live` checked at every level | the release is under `kFrameLock`: it sees the frame live (still the task's) or not live. After unmap's clear the walk finds nothing; after burial's release (entries kept) `frames_live` refuses |
| (c) | the copy-on-write fault (simple_exceptions.c) | `paging_walk_paging_table` | `memcpy` from the old frame | none until the publish | no: `vma->cow` is set only for an ELF's writable segments; a `map()` region is never copy-on-write, and unmap refuses any other base |
| (d) | `createThread`'s ring-0 stack seed, `task_setup_ring3_exit_path` | the new thread's RSP | one 8-byte store | none | no: a stack being made has no VMA, so unmap refuses its base, and burial comes after every thread |
| (e) | GUI canvases and planes, `task_arena` | none: the address is kept from allocation | the compositor and the kernel through the HHDM | their own | no: none has a VMA, so unmap refuses it, and burial's VMA walk never frees it |
| (f) | user copies (`copy_to_user_buffer` and its kin) | a walk for the flags only | the user address under the task's CR3, with fault recovery (USER_COPY.md), never the HHDM | none | a stale user translation on another CPU is § 1 (2), unchanged: the batch's broadcast still precedes every release |
| (g) | the fault forensics' walks, `address_is_mapped` | a walk | prints only; code bytes through (b) | none | prints only |

What S1 does NOT fix, said in the code and in DEBTS: the hole in § 1 (2).

## 6. Caps, failure, the stack

- No allocation anywhere, so nothing can fail for memory.
- `FRAME_BATCH_MOST` 128: 1 KiB on a kernel stack of
  `THREAD_KERNEL_STACK_SIZE` (64 KiB). A 1 MiB pool is then 2 batches, 3
  broadcasts. The depth, read from the -O0 kernel's frames, with the deepest
  leg below each caller (a panic path through `printd`'s 2.5 KiB frame):

  | caller | stack | above it | itself | deepest below | today | with the batch |
  |---|---|---|---|---|---|---|
  | `syscall_unmap` | the thread's kernel stack, interrupts off | `syscall_Enter` 208, `_syscall_dispatch` 240 | 144 | 5,456 | about 6.0 KiB | about 7.1 KiB |
  | `task_release_vmas` | kworker's thread stack, interrupts on (an interrupt's frames land here too, unchanged) | `kworker_thread` > `kworker_run_maintenance` > `task_reap_eligible_zombies` > `task_destroy`, 400 | 96 | 5,408 | about 5.8 KiB | about 6.9 KiB |

  The batch's own release (the broadcast; the quiet free) is shallower than
  that leg.
- A full batch releases itself; `add` cannot overflow (the mutant removes
  the check and the host test's guard words catch it).
- A caller that returns without `end` leaks frames and owes a broadcast:
  both callers have one exit below the loop; the host test's model fails a
  walk that ends with frames held or a broadcast owed.

## 7. Seeing it, and proving it

- `/sys/memory/shootdown` gains the unwaited side: broadcasts sent, frames
  released through batches, batches, the largest batch; since boot and since
  the last read, so `cat` before and after a workload measures it.
- Host: `tools/test_frame_batch_host.sh` (model: per-CPU sets of
  translations for the task's entries and the HHDM, with other CPUs taking
  HHDM translations of frames not yet freed as the walk goes; checks § 5's first and
  fifth rows on random walks, and that every walk ends closed), mutants:
  no opening broadcast, release before the broadcast, no closing broadcast,
  closing broadcast when nothing was released, overflow, the last partial
  batch lost, `n` not reset, `make_room` that never releases or releases a
  batch short, and each count of the books.
- Kernel, late phase: a fixture that maps, touches and unmaps a region and
  reads the counts: broadcasts are batches + 1, not pages.
- `/tests/maprace` must pass as it does today (it is written around the
  hole; S1 must not move what it sees).
- `tools/test_frame_batch_host.sh` also fails when `free_memory_quiet` has a
  caller outside `frame_batch_kernel.c`.
- Bench, before and after, same build otherwise:
  1. QEMU, 8 CPUs, frames on: the memory page for 30 s, then the sandbox
     page; the pools the heap gives back on leaving and their release time
     (35 pools in 2.57 s before the pin PR, 11 in 0.82 s after it).
  2. memory-profile.md's release of 64 MiB: 5.86 s on eight CPUs against
     0.157 s on one.
  3. The twelve-round browser navigation and close stress.
  4. On the P5 (mine over SSH, output to /tmp): yonder leaving a heavy page,
     `/sys/memory/shootdown` and `/sys/cpu/waits` before and after; the
     longest `unmap` stretch is the number.
- Measured in QEMU, 8 CPUs, 2026-12-25 (base 7aa9f22a3, two runs each):
  1. Leaving the memory page: 11 and 14 unmaps in 0.66 and 0.93 s, the old
     page cleared in 0.61 and 0.90 s; after, 12 and 10 unmaps in 37 and
     27 ms, cleared in 50 and 48 ms. The sandbox page 6/6 both ways. (On
     1d0447870, before the pin: 34 unmaps in 2.48 s, cleared in 2.43 s;
     after, 38 in 99 ms, cleared in 126 ms.) The leave sent 989 and 992
     broadcasts for about 77,600 frames in about 650 batches.
  2. `memphase map touch 1`: 5.39 s a round to 0.16 s; `memphase heap
     touch 6`: 80.9 s to 14.5 s.
  On 1d0447870 and the batch over it, booted with nothing else running,
  `task_teardown_leak` passes on both, and 400 runs of `/tests/glutton`
  move `/sys/memory/frames`' used bytes by the same amount on both (65,584
  bytes for the second 400).
- Measured on the P5, 2026-12-30, items 3 and 4 in one run (the batch
  installed; the base build was not run, so the numbers have no before):
  the analyzer passed twelve rounds, every burst drained, and webpwatch
  exited 0. `/sys/memory/frames` said `balanced` before the run, after it
  and after yonder closed. Over the run, 2,681,682 frames were released in
  21,301 batches with 21,838 broadcasts, the largest batch 128. No
  shootdown round was late (over 100 ms); the longest wait was 683 us.
  `/sys/cpu/waits`' tripwire read 0, and its longest stretch was 11,766 us
  in `gui_event_wait_any`, not in `unmap`. The boot's `test_frame_batch`
  line said OK.
- What the speedup removes, to be stated with the P5's measured size and
  never QEMU's: the IPIs. The poison and the per-page locks stay.

### The navigation stress (item 3), as a procedure

The load is `docs/webp-evidence/stress.md`'s reproducer. Each round, a page
asks for six 4096 x 4096 WebP pictures (64 MiB decoded each) and leaves for
a page without images a second later, with picture jobs still running.
Fifteen seconds of idle follow. There are twelve rounds, then `done.html`.
It suits the batch because every round's image buffers are large regions
given back by unmap while the page is being left.

1. Pages: `python3 tools/webp_stress_pages.py --output <dir>` (twelve
   rounds by default), served over HTTP where the machine can reach it.
   `yonder.conf`: `scripts = on`, `diagnostics = /home/webp-stress-diag`,
   `cache = off`.
2. Before: `cat /sys/memory/frames /sys/memory/shootdown /sys/cpu/waits >
   /tmp/nav-before.txt`, and keep the boot's test lines from the log.
3. Run: `/tests/webpwatch http://<server>/start.html > /tmp/nav-watch.txt`.
   Close yonder after `done.html` arrives.
4. After: the same three files into `/tmp/nav-after.txt`.
5. Read the run with `tools/analyze_webp_stress.py <watch> <page records>
   --rounds 12 --address-prefix http://<server>/load-`.

A pass reads:

- webpwatch exits 0 with no watchdog kill, and the analyzer passes twelve
  rounds: every image burst drained and every stable heap sample balanced;
- `/sys/memory/frames` says `balanced` in both readings;
- in the after reading, `release batches since last read` shows the frames
  the run gave back, with far fewer broadcasts than frames, and `largest`
  no more than 128;
- `/sys/cpu/waits`' tripwire (`kernel threads entering a wait with
  interrupts off`) still reads 0, and its longest system-call stretch,
  with the call named, is the number to set beside the base build's;
- the boot's `test_frame_batch` line says OK. `task_teardown_leak` is
  judged beside the base build's verdict on the same machine, booted the
  same way. A FAIL alone convicts nothing, because the test fails on the
  P5 on code without the batch.

The base build runs the same steps, so each number has a before.

## 8. Text that changes with it

- `syscall_unmap`'s comment block: "EACH PAGE UNDER signalLock" stays true
  for the clear; "The frame is freed ... still under signalLock" becomes the
  § 5 argument; "next to the IPI already there" goes.
- `paging_hhdm_unmap_range`'s comment; allocator.c's "Unmapped before the
  run is released" stays true.
- CLAUDE.md § HHDM "Frees broadcast a TLB-shootdown IPI".
- DEBTS: the batching row is paid by S1 with what remains (the poison's
  cost, S2); the "calling CPU only" row gains S2's shape as its cure.
- This file goes into `docs/design/pending/` with the PR.

## 9. Ruled by Chris, 2026-12-25

1. S1 alone now; S2 is its own later slice ("yes, S1 alone, S2 later").
2. Burial goes through the same door in S1 ("I like #2 as well").
