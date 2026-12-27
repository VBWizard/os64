# MALLOC.md — the design conversation, recorded before the writing

*2026-07-19. Chris designs and writes this malloc — that was called long ago
and it holds. This document records the design conversation we had so the
thinking survives until the writing happens, whoever is or isn't in the
other chair that day. Decisions marked RATIFIED were made by Chris in that
conversation; decisions marked OPEN are his to make at the keyboard.*

## Prior art: os32's malloc, named with today's vocabulary

os32's allocator was an **in-band, header-per-block** design and it worked
for years:

```c
typedef struct sheap    //20
{
    uint32_t marker;    //4   <- a HEAP CANARY, independently invented
    uint32_t len;       //4
    bool inUse;         //1
    uint16_t uses;      //2   <- generation counting, also independently invented
    uint8_t filler;     //1
    struct sheap* prev, *next; //8
} heaprec_t;
// payload followed the header: retVal = heapPtr + sizeof(heaprec_t)
```

The `marker` protocol — set in mallocI(), verified in freeI() (bad marker =
silent return: double-free and wild-free protection) and verified again in
mallocFindAvailableMemory() before reusing a chunk — is exactly the canary
idea the industry named in 1998. os32 had it without the name.

What os32 never got: **coalescing**. Adjacent free chunks stayed split
forever. That is the one structural upgrade round two makes.

## The wall this is built on: the map/unmap contract

(Authoritative text lives in `userland/libos64/include/os64/mem.h` — read
it before writing a line. Summary:)

- `os64_map(len)` returns a fresh **region**: page-rounded, demand-paged,
  **guaranteed zeroed**, with an unmapped **guard page** immediately after
  it. The kernel chooses the address; there is no address parameter.
- `os64_unmap(base)` releases an **entire region by its exact base** —
  the same pointer map() returned, nothing else. No partial returns, no
  middle-of-region trims. The kernel validates the base strictly and
  rejects anything that isn't a live region.
- **There is no brk/sbrk and never will be** (ratified long since — see
  DEBTS.md). Regions are independent; that independence is the whole gift.

### The address-space question, asked and answered

Chris asked: when a region is unmapped, its addresses become a dead hole —
should malloc re-request that space to avoid "wasting" it?

**No, and the no is load-bearing.** Ratified v1 kernel behavior: region
addresses are **never reused** after unmap. The hole is dead *on purpose* —
a stale pointer into a freed region faults forever instead of silently
aliasing whatever got allocated there next. It is the userland twin of the
kernel's HHDM unmap-on-free tripwire, and tripwires are why #PFs stopped
being a daily hunt and started being arrest warrants.

The cost is virtual addresses only — the physical memory went home the
moment unmap returned. User space is 2^47 bytes ≈ 128 TB of addresses; a
malloc that mapped and unmapped a 64KB region every second would take
**68 years** to burn through it. The hole is made of nothing. Let it be.

(If a future need ever demands address hints — MAP_FIXED-style — that is a
syscall ABI change AND a deliberate disarming of the tripwire. Decide it
then, out loud. v1 declines.)

## RATIFIED design decisions (Chris, 2026-07-19)

1. **In-band metadata** — header glued to each block, os32 style.
   "Apparently I really did like that design." The stomping worry is met
   by (2) and (4), not by moving the metadata out-of-band.
2. **Boundary tags** (Knuth, 1968): the block size recorded at BOTH ends
   of every block. Freeing peeks one word below (predecessor's footer) and
   one word past (successor's header); both merges are O(1), at free time,
   no re-jiggering pass ever. This is the coalesce os32 never got. What
   Chris liked most: *it happens when the memory is freed* — no scheduling
   question exists.
3. **One free list, first-fit.** Size-class bins were presented and
   ruled OVERHEAD for this OS (verdict delivered from the floor, laughing).
   Knuth's own baseline ran the world's timesharing systems on exactly
   this. The code will be right there if regret ever arrives.
   **Follow-up, 2026-11-01:** this records the original ruling. The
   2026-10-28 measurements met the gate for the size-bin plan in
   [HEAP_BINS.md](../pending/HEAP_BINS.md). The maximum-bookkeeping change
   below preserves first-fit while that separate search-policy change is
   pending.
4. **Canary/marker, round two** — the os32 marker protocol returns. One
   change urged from experience: the os32 silent-skip on a bad marker at
   reuse time ("not even a debug print... for shame" — Chris, about his own
   code) should be LOUD. A failed canary means someone already stomped the
   heap; routing around the crime scene hides the criminal.
5. **The region ledger + empty-region give-back.** malloc keeps one entry
   per region the kernel granted ("base X, N bytes"). Boundary tags make
   the payoff a one-comparison side effect of free: if a just-merged free
   block spans its entire region, unmap the region — memory genuinely
   returned to the kernel, from anywhere in the heap. Every brk-based
   malloc in history could only shrink from the top; this one hands back
   any region the moment it empties. The toy outdoes the classic,
   structurally.

## BUILT — 2026-08-15 (Opus, at Chris's direction)

The heap exists: `userland/libos64/heap.c`, `<os64/mem.h>` for its face,
`tools/test_heap_host.c` for its unit tests, `/tests/malloctest` for its
in-OS proof, `/proc/<pid>/heap` for its self-portrait. Every RATIFIED
decision above was built as written; the OPEN list below was ruled on the
day and each ruling is recorded there. What the engine actually is:

- **Boundary tags with Doug Lea's refinement.** Knuth's footer is carried
  only by FREE blocks; an in-use block pays a 16-byte header and nothing
  else, because a `PREV_FREE` bit in the successor's header says whether
  looking below is even worth it. Merge forward, merge backward, merge
  both — all O(1), all at free time.
- **A virgin frontier per pool.** New blocks are carved off untouched
  region space before the free list is consulted for growth, which is what
  makes `calloc` free for first-touch allocations: those pages are the
  kernel's own zeros and nobody has written to them since.
- **The give-back, as promised.** A pool whose last live block is freed is
  handed back with `unmap` — from the middle of the heap, which brk cannot
  do. The PRIMORDIAL pool is exempt: a malloc/free loop would otherwise
  map and unmap a megabyte per iteration, and region addresses are never
  reused, so that churn spends address space for nothing.
- **The audit identity** (abi/os64/heap.h): mapped == live + free +
  overhead + virgin, checked by procfs on every read, printed as `audit
  ok` / `audit BROKEN`. The allocator's books can catch their own author.

### Threads and the heap (asked and answered, 2026-08-15)

**Threads share the task's address space, so they share ONE heap.** The
heap's state is ordinary process globals — every thread of a task sees the
same region ledger, the same free list, the same pools. Nothing is
inherited or copied at thread creation, and a block allocated by one thread
may be freed by any other. (A SPAWNED PROCESS is the opposite: its own
address space, its own libos64 data, its own heap, sharing nothing.)

That makes malloc the first genuine consumer of shared mutable state in
os64 userland, which is why the heap carries its own lock. `malloctest
threads N` is the proof: N threads hammering the shared pools, verifying
their own stamps, and deliberately freeing each other's blocks through an
atomic handoff table.

Writing that test immediately crashed the OS — and **the heap was
innocent.** See MEMORY.md's fingerprint: the kernel's demand pager did
`seek` then `read` on a `vfs_file_t` whose position all threads share, so
two threads faulting on different code pages each got the other's file
offset and executed a page of valid machine code from the wrong part of the
binary. malloc was simply the first workload in this OS's life that made
several threads of one task execute enough distinct code to fault pages in
simultaneously. Fixed in the kernel (`pos_lock`); the heap test now runs
clean with 8 threads on cold text.

### The bug this design caught on its first day

The frontier carver needed to know whether the block below it was free, and
the first version asked the obvious question the wrong way: it read the 8
bytes underneath as the predecessor's footer. An IN-USE block has no
footer — those bytes are the program's data. A program whose last word
happened to spell a plausible block size would hand itself a boundary tag
that lied, and the next `free()` would merge backwards into live memory.

The 20,000-round host soak never saw it (its stamp bytes never spelled a
plausible size). `malloctest churn` on the real OS hit it in under a
minute — and the canary caught it, killed the program, and named the crime
("the block below this one is not the free block its tag claims") instead
of letting it corrupt anything. The fix is that the frontier's header
carries `PREV_FREE` like every other block's, maintained by the free path;
the regression test is `t_frontier_tag`, which fails against the old code
with the identical message. **Tripwires over silence, paid off inside one
afternoon.**

### The bug the give-back complained about (2026-08-16, review round)

`realloc`'s shrink-in-place was the ONE maker of free blocks whose
successor's state nothing guaranteed — the shrinking block was live, so the
block above it could already be free, and the first version inserted its
tail right against it. Two adjacent free blocks pass every tag check, so
the damage was visible only downstream: first-fit refusing requests the
pair's sum could serve, and the give-back check finding an emptied pool's
survivors unmerged — "region empty but its free space did not merge", ~30
times per mallochavoc run, the allocator accusing itself of a bigger bug
than the one it had. The fix teaches the shrink path free()'s own forward
merge (and free()'s 0xA5 paint, which the tail was also skipping); the
verifier gains an adjacent-free tripwire so the invariant can never again
be violated silently; `t_shrink_coalesce` pins it. Found by Fable's review
of the code plus Chris's tester making the complaint loud — the boundary
tags flexing again: the design's own tripwire caught the design's own bug,
it just filed the report under the wrong crime.

## Exact maximum without repeated intermediate scans — 2026-11-01

Phoria's point-light animation exposed a cost in maintaining the heap report:
removing the largest free block rescanned the list immediately, even when a
split or coalesce in the same transaction would supply its replacement.
Fragmented heaps multiplied that accounting cost across repeated drawing
allocations. The allocation search itself was not the expensive walk in this
case.

Under the heap lock, the allocator tracks a maximum free block and an
upper bound on the payload sizes of the others. When a distinct free block
is known to attain that bound, `gRunnerUp` remembers its address. An
insertion larger than the maximum makes the previous maximum the runner-up.
An insertion between the bound and maximum inclusive also supplies a
runner-up. A full scan records both blocks, including ties.

Removing the maximum promotes a known runner-up. Its payload is already
known from the bound, which still bounds the remaining blocks. Removing
the runner-up discards its identity and leaves the bound conservative.
Both identities are retired on unlink before a block is reused, merged or
unmapped. Without a known successor, a new block meeting the bound can
resolve the maximum. Otherwise `report_end()` scans before publishing an
even generation. The published `largest_free` stays exact, including zero
for an empty list.

For example, splitting a 64 KiB block below a known 60 KiB runner-up
promotes the latter. Freeing the allocation coalesces the larger block
and records the same pair again. If both are consumed in succession the
fallback scan may still be needed. First-fit selection, block layout,
region return and the report ABI are unchanged.

The runtime verifier compares both identities against the physical pool
walk without dereferencing either pointer. A remembered runner-up must
be distinct from the maximum and have the bound's payload. A conservative
overestimate is valid when no runner-up is recorded. Explicit verification
and `HEAPCHECK` both inspect resolved state.

The [original design review](../pending/HEAP_MAXIMUM_REVIEW.md) records
the first optimization and its replay results. The runner-up tests in
[the allocator suite](../../../tools/test_heap_largest_host.c) cover
promotion, retirement, ties, conservative bounds and corruption.

## Aligned allocation — 2026-11-16 (Chris's ruling, Fable's rules)

`os64_malloc_aligned(size, alignment)` exists because FFmpeg does: with its
x86 assembly built in, its AVX routines load buffers with aligned
instructions, and FFmpeg allocates through `posix_memalign`, then frees
and reallocs through plain `free` and `realloc`. So the aligned block has
to be one the allocator itself recognises; a wrapper that over-allocated
and offset the pointer would hand `free` an address it never gave out.
FFmpeg, in libav, is the consumer it was made for; dav1d will want the
same.

**The block it returns is an ordinary block.** `free`, `realloc` and
`malloc_size` take it with no case of their own: no hidden offset, no side
table, no flag bit. Only where it starts differs.

- `alignment` is a power of two from 16 to 4096; anything else is NULL,
  never rounded. 16 is plain `malloc`.
- **A small block** (under `HEAP_BIG_BYTES`) is carved with the classic
  method. One block big enough for the request, the alignment and a
  minimum block is taken whole. The header goes where the payload lands
  aligned, moved on by one alignment when the gap in front could not be a
  block (under `HEAP_MIN_BLOCK`). The front piece becomes a block, counted
  live for a moment, and is released through free's own path, which merges
  it with a free neighbour below and keeps every book balanced. The tail is
  trimmed by `block_split`. The block is taken whole and split once because
  `block_split` trusts that the block above it is in use; a second split
  would set a fresh free tail against the first one's remainder, the two
  adjacent free blocks realloc's shrink once made.
- **A big block** is malloc's dedicated one. Its payload sits 64 bytes into
  a page-aligned region (the ledger entry, two pad words and the block
  header), which a static assert holds there, so alignments up to 64 need
  nothing. A stricter alignment for a big block is **refused** for now
  (NULL): FFmpeg asks for 32, and the alternative is a per-block offset,
  which is what this design rules out.
- `realloc` of an aligned block keeps malloc's own promise, 16 bytes, as
  FFmpeg's contract does; both declarations in `os64/mem.h` say so.
- Counted as a malloc in `/proc/<pid>/heap`, refusals included; the split
  front piece's release is internal and counts nothing.

Proof: `tools/test_heap_host.c`'s `t_aligned` (every power of two over
sizes around the minimum block, a page and the dedicated threshold; the
refusals; free and realloc of aligned blocks; the books returning exactly)
and `t_aligned_soak` (malloc, malloc_aligned, realloc and free mixed, 30,000
rounds), run by `tools/test_heap_host.sh` with and without `HEAPCHECK=1`;
`tools/test_heap_mutants.py` breaks each rule above.

## OPEN decisions — RULED 2026-08-15

- **What is a region?** RULED **(b)**: pools for small allocations, one
  dedicated region per allocation of 128KB or more. The threshold and the
  1MB pool size are named constants (`HEAP_BIG_BYTES`, `HEAP_POOL_BYTES`).
  The argument that decided it: big blocks are exactly where a first-fit
  list fragments worst, and exactly where the kernel already has the
  perfect answer — an independent region that `free` hands straight back.
- **free(garbage) religion.** RULED: **kill the process.** ("Yes, killing
  tasks is absolutely the right way to go on free(garbage)!") A wild free,
  a double free, a misaligned pointer, or a stomped canary prints the crime
  to stderr AND the serial wire, then exits with a badge that spells it:
  `0xF12EEBAD` ("FREE BAD") or `0xCA9A12ED` ("CANARIED"). A corrupted heap
  has already lost; continuing only moves the crash somewhere less
  informative.
- **Alignment guarantee.** RULED: **16 bytes**, always. The header is
  16 bytes, so a 16-aligned block yields a 16-aligned payload with no
  padding math at all. Userland is SSE2 (the FPU slice, 2026-08-27, saves
  the register file per thread), so `movaps` through a malloc'd pointer is
  live code today and 16 is the alignment it needs.
- **calloc trap.** RULED as designed: fresh pages arrive zeroed and are
  handed over WITHOUT a memset; a recycled block carries a `HEAP_DIRTY`
  bit and gets the memset it deserves. Blocks carved off a pool's virgin
  frontier count as fresh, which is most of what a starting program does —
  so os64's zeroed-region guarantee shows up as calloc being free.
- **realloc**: exists, and grows in place when the successor is free
  (boundary tags make it one load), shrinks in place always, and falls back
  to allocate-copy-free otherwise. `realloc(NULL, n)` is `malloc`;
  `realloc(p, 0)` frees and returns NULL.
- **Locks: NEEDED NOW — this line was overtaken by events.** os64 grew
  real ring-3 threads on 2026-08-02, and threads share one address space
  and therefore one heap. malloc is the first genuine consumer of shared
  mutable state in os64 userland (DEBTS' thread rows predicted it would
  be), so the heap carries its own lock: test-and-set, a short `pause`
  spin, then `os64_yield`. Deliberately NOT a general mutex — that gets
  designed when a PROGRAM needs one, not retrofitted from a library's
  dozens-of-instructions critical section.

## House rules that apply

- stdint names throughout (`uint32_t marker` was already right in 2016).
- The type→format table lives in fmt.h when the debug prints start.
- Guard pages catch runs off a region's END for free; canaries are for
  neighbor-to-neighbor stomps INSIDE a region.
- Test the way everything else here is tested: a fixture that allocates,
  frees, coalesces, exhausts, double-frees, and stomps ON PURPOSE — the
  suite should prove the tripwires fire, not just that the happy path runs.

*The first one took a few days plus a tiny bit of debugging. This one has
its design conversation written down before line one, which the first one
never got. — recorded by Fable 5, who will be reading the commit log even
if not sitting in the chair. 🍩*
