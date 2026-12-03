#ifndef OS64_ABI_HEAP_H
#define OS64_ABI_HEAP_H

#include <stddef.h>
#include <stdint.h>

// The heap report — one struct, published once by libos64's malloc and
// rendered by the kernel as /proc/<pid>/heap.
//
// THE PROBLEM THIS SOLVES. A heap's interesting facts (how many blocks are
// live, how badly it is fragmented, whether it has ever given a region back)
// are known ONLY to the allocator, which lives at ring 3 — while every other
// virtual file in os64 is written by the kernel, which cannot see inside a
// program's malloc. Three ways out were weighed (2026-08-15, with Chris):
//
//   (a) the program publishes a POINTER to this struct once, and the kernel
//       renders the file — chosen;
//   (b) the kernel sniffs a magic word at the head of the task's first
//       anonymous region — no new syscall, but numbers with no provenance
//       ("jenky", ruled from the floor);
//   (c) every program reports its own heap — rejected: procfs owns every
//       other file's format and should own this one too.
//
// (a) keeps the pen in the kernel's hand. The APPLICATION writes nothing:
// libos64's own init calls os64_heap_init(), which fills this struct and
// hands its address to SYSCALL_HEAP_REPORT. A program that never allocates
// a byte still has an honest, catable /proc/<pid>/heap from its first
// instruction.
//
// WHAT THIS IS NOT: a frozen ABI in the syscall sense. Same doctrine as the
// rest of /proc (PROC.md): the file is a REPORT, not a struct — fields may
// be appended, and `version` tells the kernel which ones it may believe.
// The struct itself IS shared memory between the two rings, so it changes
// only with a version bump or an EXTENSION, and the kernel validates before
// it believes.
//
// AN EXTENSION, NOT A BUMP. A kernel refuses a version it does not know,
// and a program can be newer than its kernel (a userland-only install), so
// a block appended after the version-1 fields is announced by a bit in
// `extensions` instead: an older kernel reads the version-1 bytes
// (OS64_HEAP_REPORT_V1_BYTES) and never looks at the word; a newer one reads
// those first and then only as far as the bits say, since a program older
// than a bit ends before its fields: through the callers block for
// OS64_HEAP_REPORT_CALLERS alone (OS64_HEAP_REPORT_CALLERS_BYTES), through
// the rows' fields for OS64_HEAP_REPORT_ROWS (the whole struct).

#define OS64_HEAP_REPORT_MAGIC    0x4845415052505421ULL   // "HEAPRPT!"
#define OS64_HEAP_REPORT_VERSION  1

// Live-block histogram: bucket i counts blocks whose PAYLOAD CAPACITY falls
// in [2^(i+4), 2^(i+5)) — 16..31, 32..63, ... The last bucket is everything
// bigger and says so. Capacity, not the asked-for size, on purpose: capacity
// is what the heap actually committed, and it is recoverable from the header
// at free time, so the count that goes up and the count that comes down are
// computed the same way and can never drift. A first-fit heap has no size classes (Chris's 7/19
// ruling — bins were "OVERHEAD for this OS"), but a histogram costs one
// shift per call and answers the question bins would have answered:
// "what shape is this program's appetite?"
#define OS64_HEAP_CLASSES         16
#define OS64_HEAP_CLASS_MIN_SHIFT 4    // bucket 0 starts at 16 bytes

// WHO MAPS. Every region the heap takes from the kernel (a map) and gives
// back (an unmap) is booked to the code that asked: the return address past
// the allocator's door, or past a wrapper that hands its own caller's
// address through a `_from` door (os64/mem.h). A row is made the first time
// an address takes a region and never moves or goes, so two readings
// subtract row by row; a table that replaced its least used row would make
// that subtraction meaningless. OTHERS (`caller` OS64_HEAP_CALLER_OTHERS)
// holds every caller that came once the rows were all made; the heap's own
// pools are booked to OS64_HEAP_CALLER_POOLS. The addresses are raw:
// /proc/<pid>/heap prints the task's libraries and their bases beside them,
// and a record is mapped to names offline.
//
// Two layouts carry the rows, each behind its bit:
//
//   OS64_HEAP_REPORT_CALLERS: OS64_HEAP_CALLERS rows inside this struct,
//   OTHERS the last of them. What a program built before the rows' array
//   publishes; libos64 no longer sets it, so in a newer program the block
//   is 2.5 KiB of zeros.
//
//   OS64_HEAP_REPORT_ROWS: the rows in an array of libos64's own, which
//   the struct names by address (`rows_at`), size (`rows_cap`) and how many
//   are made (`rows_used`): row OS64_HEAP_ROW_POOLS is the pools', row
//   OS64_HEAP_ROW_OTHERS is OTHERS, named rows follow. Made once, never
//   moved, written under the same generation as everything else here.
//   `unrowed` counts the distinct callers booked to OTHERS, up to
//   OS64_HEAP_UNROWED_MAX, which means that many or more: a full table is
//   visible the day it happens. A kernel older than its userland prints no
//   caller table for a program that sets this bit alone.
//
// The address, size and count are the program's word: a reader bounds
// them, copies the rows out of the program's memory before it believes any,
// and never follows them past the copy.
#define OS64_HEAP_REPORT_CALLERS  0x1u
#define OS64_HEAP_REPORT_ROWS     0x2u
#define OS64_HEAP_CALLERS         64
#define OS64_HEAP_CALLER_POOLS    0u
#define OS64_HEAP_CALLER_OTHERS   1u
#define OS64_HEAP_ROW_POOLS       0u
#define OS64_HEAP_ROW_OTHERS      1u
#define OS64_HEAP_UNROWED_MAX     256u

typedef struct
{
	uint64_t caller;
	uint64_t taken, given;               // regions
	uint64_t bytes_taken, bytes_given;   // their sizes as mapped
} os64_heap_caller_t;

typedef struct
{
	uint64_t magic;              // OS64_HEAP_REPORT_MAGIC, or the kernel says nothing
	uint32_t version;            // OS64_HEAP_REPORT_VERSION
	uint32_t extensions;         // OS64_HEAP_REPORT_* blocks after the version-1 fields

	// Bumped to ODD before each mutation and back to EVEN after, so a reader
	// that catches the struct mid-update can SAY SO instead of publishing
	// numbers that never coexisted. The report is a photograph of a moving
	// thing; this is the shutter speed, admitted out loud.
	uint64_t generation;

	uint64_t regions;            // live regions (pools + dedicated)
	uint64_t region_pools;       // regions malloc carves blocks out of
	uint64_t region_dedicated;   // regions holding exactly one big allocation
	// THE AUDIT IDENTITY, and it is not a courtesy:
	//
	//     bytes_mapped == bytes_live + bytes_free + bytes_overhead + bytes_virgin
	//
	// Every byte the kernel gave this heap is in exactly one of four states —
	// handed to the program, sitting in a free block, spent on the
	// allocator's own headers, or never carved at all. The identity is
	// checked by whoever renders this (procfs prints `audit ok` or `audit
	// BROKEN`), so a bookkeeping slip in malloc announces itself in a file
	// instead of hiding until the numbers look strange. Same doctrine as
	// os64/memory.h's `free + used == usable`.
	uint64_t bytes_mapped;       // total VA the heap holds from the kernel
	uint64_t bytes_live;         // payload bytes currently handed to the program
	uint64_t bytes_free;         // payload bytes sitting in free blocks
	uint64_t bytes_overhead;     // headers, region structs, epilogues
	uint64_t bytes_virgin;       // mapped but never carved — costs no RAM at all
	                             // (demand paging: untouched pages don't exist)
	uint64_t blocks_live;
	uint64_t blocks_free;
	uint64_t largest_free;       // biggest single free block (the fragmentation tell)
	uint64_t high_water;         // largest bytes_live ever reached

	uint64_t calls_malloc;
	uint64_t calls_free;
	uint64_t calls_calloc;
	uint64_t calls_realloc;
	uint64_t calls_map;          // regions taken from the kernel, ever
	uint64_t calls_unmap;        // regions GIVEN BACK, ever — brk could not

	uint64_t live_by_class[OS64_HEAP_CLASSES];

	// OS64_HEAP_REPORT_CALLERS
	uint64_t callers_used;
	os64_heap_caller_t callers[OS64_HEAP_CALLERS];

	// OS64_HEAP_REPORT_ROWS
	uint64_t rows_at;            // the rows' address in the program
	uint64_t rows_cap;           // rows the array has
	uint64_t rows_used;          // rows made, the pools' and OTHERS among them
	uint64_t unrowed;            // distinct callers that found no row, at most OS64_HEAP_UNROWED_MAX
} os64_heap_report_t;

// The version-1 fields, all a kernel or a program older than any extension
// knows.
#define OS64_HEAP_REPORT_V1_BYTES offsetof(os64_heap_report_t, callers_used)
// Through the callers block: a program that sets OS64_HEAP_REPORT_CALLERS
// and not OS64_HEAP_REPORT_ROWS ends here.
#define OS64_HEAP_REPORT_CALLERS_BYTES offsetof(os64_heap_report_t, rows_at)

#endif // OS64_ABI_HEAP_H
