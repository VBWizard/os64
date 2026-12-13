#ifndef OS64_MEM_H
#define OS64_MEM_H

// libos64 memory (LIBOS64.md layer). The kernel's contribution to a heap is
// exactly two calls — everything above this line is LIBRARY, and the library
// is where malloc/free/realloc live (see the heap section at the bottom of
// this header; the design record is MALLOC.md).
//
// There is NO brk/sbrk in os64 and never will be (ratified — see DEBTS.md).
// brk's model is one heap with one movable end, which is why the classic
// malloc can only return memory to the OS from the very top. Regions are
// independent: a heap built on map/unmap can hand memory back from the
// MIDDLE, which makes brk's famous flaw structurally impossible here.

#include <stddef.h>
#include <stdint.h>
#include "os64/memory.h"   // os64_memory_t — the abi contract for os64_memory()
#include "os64/heap.h"     // os64_heap_report_t — the abi contract for /proc/<pid>/heap

// Allocate a fresh anonymous memory region of at least `len` bytes (rounded
// up to whole 4KB pages). Returns the region base, or NULL. The region is:
//   - DEMAND-PAGED: no physical memory moves until you actually touch a
//     page; untouched pages cost nothing.
//   - ZEROED: every page arrives all-zero, guaranteed (calloc's first
//     argument-half is free).
//   - GUARDED: an unmapped guard page follows every region — run off the
//     end and you fault immediately instead of corrupting a neighbor.
// Region base addresses are never reused after unmap (v1): a stale pointer
// into a released region always faults, never aliases new data.
void *os64_map(size_t len);

// Release an ENTIRE region previously returned by os64_map — whole regions
// only, by design (a heap gives back the regions it took; partial returns
// are bookkeeping nobody needs yet). Returns 0, or negative for an address
// that isn't a live region base. Touching the region afterwards faults —
// that's the use-after-free tripwire working, not a bug.
int64_t os64_unmap(void *base);

// Fill *out with the physical memory picture — one atomic kernel snapshot
// (see os64/memory.h for every field's meaning, fixed forever, and the
// free + used == usable audit identity). Returns 0, or negative on a bad
// pointer. The number a program deciding whether to allocate wants is
// out->available — JUST that field, no arithmetic; that's the whole point.
int64_t os64_memory(os64_memory_t *out);

// ── The heap ────────────────────────────────────────────────────────────────
//
// malloc/free over the regions above. The engine is boundary-tagged first-fit
// (Knuth 1968, refined by Doug Lea's in-use bit) with a region ledger that
// hands an emptied region straight back to the kernel — which is the thing
// brk-based allocators cannot do, since they can only shrink from the top.
// The whole design conversation, including the rulings and their dates, is
// MALLOC.md. What a CALLER needs to know is only this:
//
//   - Allocations are 16-byte aligned, always.
//   - malloc() returns memory with NO promise about its contents: a fresh
//     block from a fresh region happens to be zero (the kernel guarantees
//     that), a recycled block holds 0xA5 poison from its last free. Do not
//     rely on either — call calloc() when you mean zero, which skips the
//     memset when it can prove the memory is already zero.
//   - free(NULL) is a no-op, as it has been since V7.
//   - free() of anything that is NOT a live block from this heap KILLS THE
//     PROGRAM (Chris's ruling, 2026-08-15). So does a block whose canary a
//     neighbour has stomped. A heap that has been corrupted has already lost;
//     routing around the crime scene hides the criminal (os32's malloc
//     silently skipped bad markers — "not even a debug print... for shame").
//     The exit codes spell the crime: 0xF12EEBAD ("FREE BAD") for a bad or
//     double free, 0xCA9A12ED ("CANARIED") for a stomped block.
//   - The heap is LOCKED: threads in one task share an address space and
//     therefore share this heap. malloc is the first consumer of shared
//     mutable state os64 has had (DEBTS' thread rows called it), so it
//     carries its own lock rather than waiting for a general mutex.

// Allocate at least `size` bytes, 16-byte aligned. NULL if the kernel is out
// of memory or `size` is absurd. size 0 returns a real, freeable, minimum
// block (never NULL) — so `free(malloc(0))` is honest rather than a special
// case every caller has to remember.
void *os64_malloc(size_t size);

// Allocate at least `size` bytes whose address is a multiple of `alignment`,
// a power of two from 16 to 4096; any other alignment returns NULL. The
// block is an ordinary one: os64_free, os64_realloc and os64_malloc_size
// take it exactly as they take malloc's. os64_realloc keeps only malloc's
// promise, 16 bytes: a block it moves lands wherever malloc puts it.
// A request of 128 KB or more gets its own region, whose payload is 64-byte
// aligned; an alignment above 64 for one is refused (NULL). Counted as a
// malloc in /proc/<pid>/heap. FFmpeg is the reason it exists: its AVX
// routines load its buffers with aligned instructions, and it frees and
// reallocs those buffers through plain free and realloc.
void *os64_malloc_aligned(size_t size, size_t alignment);

// Return the live block's payload capacity, including alignment slack but
// excluding allocator metadata. NULL returns zero. Other pointers must be
// live allocation bases from this heap; invalid pointers end the program
// through the same validation as free/realloc. No allocation/report counters
// change. The caller must prevent concurrent free/realloc of this block.
size_t os64_malloc_size(const void *ptr);

// Release a block from os64_malloc/calloc/realloc. NULL is a no-op; anything
// else that isn't a live block ends the program (see above).
void os64_free(void *ptr);

// count * size bytes, zeroed. Skips the memset when the memory is provably
// still virgin kernel-zeroed pages — the one place os64's map() guarantee
// pays a direct dividend. Returns NULL on overflow of count * size.
void *os64_calloc(size_t count, size_t size);

// Resize. Grows in place when the following block is free and big enough
// (the boundary tags make that check one load), shrinks in place always,
// otherwise allocates-copies-frees. realloc(NULL, n) == malloc(n);
// realloc(p, 0) frees p and returns NULL. The result is 16-byte aligned,
// whatever os64_malloc_aligned gave the block it started as.
void *os64_realloc(void *ptr, size_t size);

// The same four, for a WRAPPER: a function between its own caller and the
// heap. A region the heap takes for a block is booked in /proc/<pid>/heap to
// the code that asked (os64/heap.h, WHO MAPS), which a public door reads as
// its own return address; through a wrapper that would be the wrapper,
// always. A wrapper calls these instead, handing its own return address
// (`__builtin_return_address(0)`, with the wrapper kept out of line so that
// address is its caller's), and the region is booked there. Everything else
// is the plain door's.
//
// ON THE HOST (a tools/ suite, built by the host's compiler, which defines
// __linux__; os64's cross compiler does not) they are the plain doors,
// inline: a suite's shim stands in for the heap and has no regions to book,
// and the shims are the suites' own. A file that defines the doors itself
// says OS64_HEAP_SOURCE first: the heap, and a shim that stands in for it
// under code built for os64.
#if defined(__linux__) && !defined(OS64_HEAP_SOURCE)
static inline void *os64_malloc_from(size_t size, const void *caller)
{
    (void)caller;
    return os64_malloc(size);
}
static inline void *os64_malloc_aligned_from(size_t size, size_t alignment, const void *caller)
{
    (void)caller;
    return os64_malloc_aligned(size, alignment);
}
static inline void *os64_calloc_from(size_t count, size_t size, const void *caller)
{
    (void)caller;
    return os64_calloc(count, size);
}
static inline void *os64_realloc_from(void *ptr, size_t size, const void *caller)
{
    (void)caller;
    return os64_realloc(ptr, size);
}
#else
void *os64_malloc_from(size_t size, const void *caller);
void *os64_malloc_aligned_from(size_t size, size_t alignment, const void *caller);
void *os64_calloc_from(size_t count, size_t size, const void *caller);
void *os64_realloc_from(void *ptr, size_t size, const void *caller);
#endif

// Called ONCE by libos64's own init, before main. Zeroes the heap state and
// registers the report struct with the kernel so /proc/<pid>/heap answers
// even for a program that never allocates. Idempotent.
void os64_heap_init(void);

// Walk every region, every block, and every canary, right now. Returns the
// number of problems found (0 = the heap is intact); each one is reported on
// stderr and the serial wire. This is MALLOC_CHECK done honestly: a bug-hunt
// tool a program can call between suspicious operations, not a mode that
// quietly changes the allocator's behaviour.
uint64_t os64_heap_verify(void);

// This program's own heap report (os64/heap.h), the figures /proc/<pid>/heap
// renders, without the text round trip: a program that wants to say what it
// holds (yonder's page record, MEMORY_CENSUS.md) reads them directly. Never
// torn. Costs one lock and a copy.
//
// It copies the VERSION-1 fields alone (OS64_HEAP_REPORT_V1_BYTES), with no
// extension bit set in the copy: a program built before an extension passes
// a buffer of that size, and the library it runs against may be newer.
void os64_heap_report_copy(os64_heap_report_t *out);
// The report's first `size` bytes, at most the whole of it, extensions and
// all, into `out`; returns how many were copied. A program asks for what its
// own build of the struct holds (`sizeof`), so a newer library never writes
// past it, and reads an extension only when the copy's `extensions` has its
// bit, which an older library never sets. Nothing is written past `size`.
size_t os64_heap_report_copy_sized(os64_heap_report_t *out, size_t size);
// This program's rows of who took regions (os64/heap.h, WHO MAPS), which
// the report names by address and does not carry: the first `cap` of them
// into `out` (none with a NULL `out`), and the count of distinct callers that
// found no row into `*unrowed` (unless NULL; OS64_HEAP_UNROWED_MAX means that
// many or more). Returns how many rows are made, which may be more than
// `cap`. Taken under the heap's lock, so the rows and the count coexisted.
uint64_t os64_heap_rows_copy(os64_heap_caller_t *out, uint64_t cap, uint64_t *unrowed);

// Tell the kernel where this program's heap report lives, so procfs can
// render /proc/<pid>/heap. LIBRARY PLUMBING — os64_heap_init calls it once
// and no application ever should. It lives beside os64_map rather than in
// heap.c so that the heap engine itself makes no syscalls directly and can be
// unit-tested on the HOST (tools/test_heap_host.c) with these three functions
// stubbed out. Pass NULL to withdraw the registration.
int64_t os64_heap_publish(const os64_heap_report_t *report);

#endif // OS64_MEM_H
