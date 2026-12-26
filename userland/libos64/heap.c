// heap.c — os64's userland malloc.
//
// THE DESIGN, in one paragraph, so the code below reads as prose:
// memory comes from the kernel in REGIONS (os64_map — page-rounded,
// demand-paged, zeroed, guard page after, addresses never reused). Small
// requests are carved out of POOL regions with BOUNDARY TAGS (Knuth, 1968:
// the block's size recorded at both ends, so a free can merge with its
// neighbour on either side in O(1), at free time, with no scheduled pass
// ever). Requests at or above HEAP_BIG_BYTES get a DEDICATED region of their
// own, and freeing one is a single os64_unmap. A pool that empties out is
// handed back to the kernel too — which is the thing brk-based mallocs
// cannot do, since brk can only shrink from the top. The full design
// conversation, and which decisions were Chris's rulings on which date,
// is MALLOC.md.
//
// LINEAGE. This is the third generation of the same instinct. os32's
// allocator (2016) put a header on every block with a `marker` field it
// verified on free — a heap canary, independently invented, before the
// industry had settled the name. What os32 never got was coalescing: two
// adjacent free chunks stayed split forever. Round two gets Knuth's tags,
// gets the canary back with teeth (a bad one is now LOUD — os32 silently
// skipped the block, which Chris's verdict on his own code was "not even a
// debug print... for shame"), and gets a thing Knuth's machine could not
// have imagined: the ability to hand a whole region back to the operating
// system from the middle of the heap.
//
// Threads share the regions, free list and accounting. Allocator operations
// protect that state with gLock, using the shared spin-and-yield primitive
// in os64/lock.h. Runtime initialization precedes thread creation.

// The `_from` doors are defined here, on the host as on os64 (os64/mem.h).
#define OS64_HEAP_SOURCE
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "os64/heap.h"     // the ABI report struct — shared with procfs
#include "os64/io.h"       // os64_write, os64_serial_log
#include "os64/fmt.h"      // os64_snprintf
#include "os64/mem.h"      // os64_map / os64_unmap / os64_heap_publish
#include "os64/lock.h"
#include "os64/proc.h"     // os64_exit, os64_yield, os64_getenv
#include "os64/str.h"      // os64_memset / os64_memcpy / os64_streq

// ── The numbers, named out loud (MALLOC.md house rule: no magic literals) ───

#define HEAP_ALIGN         16u          // every payload, always (SSE-ready ABI)
#define HEAP_PAGE          4096u        // what the kernel rounds regions to

// A block: 16-byte header, payload, and — only while FREE — two list links at
// the front of the payload and a size footer at its end. So the smallest
// block that can ever be freed is header + links + footer, rounded to the
// alignment: 16 + 16 + 8 -> 48. An in-use block pays only the 16-byte header;
// the footer is Doug Lea's refinement of Knuth, and it is why the in-use bit
// exists (see HEAP_PREV_FREE).
#define HEAP_MIN_BLOCK     48u

// The first pool. Demand paging makes this nearly free: a mapped-but-untouched
// megabyte costs ZERO physical memory in os64, so the pool is generous and a
// program that mallocs forty bytes touches exactly one page.
#define HEAP_POOL_BYTES    (1024u * 1024u)

// At or above this, an allocation gets its own region and its free is one
// unmap. 128KB is the classic threshold (dlmalloc's, glibc's starting value)
// and it is chosen here for the reason it was chosen there: above it, the
// fragmentation a first-fit list suffers is worse than the cost of a syscall.
#define HEAP_BIG_BYTES     (128u * 1024u)

// os64_malloc_aligned's range: a power of two from HEAP_ALIGN to a page.
// A dedicated region's payload sits HEAP_DEDICATED_ALIGN into a page-aligned
// region (the ledger entry, two pad words and the block header ahead of it;
// asserted beside heap_dedicated_t), so a big block is that aligned already
// and a stricter alignment for one is refused rather than given an offset.
#define HEAP_ALIGNED_MAX     4096u
#define HEAP_DEDICATED_ALIGN 64u

// Block flags, in the low 4 bits of the size word (sizes are 16-aligned, so
// those bits are structurally free — the trick every boundary-tag allocator
// since 1968 has used).
#define HEAP_IN_USE        0x1u   // this block is the program's
#define HEAP_PREV_FREE     0x2u   // the block BELOW us is free: read its footer
#define HEAP_DIRTY         0x4u   // has held data/bookkeeping: calloc must zero
#define HEAP_DEDICATED     0x8u   // sole occupant of its own region
#define HEAP_FLAG_MASK     0xFu

// The canary. Address-tied and size-tied on purpose: a header copied from
// somewhere else in the heap does NOT validate at its new address, so this
// catches a stomp that a constant magic number would sail straight past.
// Two seeds, so that a live block and a freed block are distinguishable —
// which is exactly how a double free is caught by name instead of by
// symptom. (os32 used one constant and a silent skip. We know better now.)
#define HEAP_CANARY_LIVE   0x05CA9A12ABCDEF01ULL
#define HEAP_CANARY_FREE   0x0DEADCA9A12F1EEDULL
#define HEAP_CANARY_MIX    0x9E3779B97F4A7C15ULL   // golden ratio, 64-bit
#define HEAP_CANARY_SOLO   0x0DED1CA7ED000B10ULL   // "DEDICATED", squint — the
                                                   // role-tied term (round nine)

// Poison. A freed body is filled with this so a use-after-free reads
// obviously-wrong data LOUDLY instead of working by luck — the ring-3 sibling
// of the kernel's unmap-the-HHDM-on-free tripwire, one privilege level up.
#define HEAP_POISON        0xA5

// The region ledger's own magic, checked on every containment walk.
#define HEAP_REGION_MAGIC  0x5245474E30303634ULL   // "REGN0064"

// Exit codes for heap crimes. If we are going to die, we may as well die
// spelling (the fixture badges next door set the precedent).
#define HEAP_EXIT_FREE_BAD 0xF12EEBAD   // "FREE BAD" — wild free, or a second one
#define HEAP_EXIT_CANARIED 0xCA9A12ED   // "CANARIED" — somebody stomped a header

// ── Structures ──────────────────────────────────────────────────────────────

// A block header. Sixteen bytes, and every one of them earns its place.
typedef struct
{
	uint64_t size_flags;   // block size (multiple of 16) | flags
	uint64_t canary;
} heap_block_t;

// A free block's payload starts with these two links. (An in-use block's
// payload starts with the program's data — that is the whole point of the
// in-band design Chris ratified: the metadata is glued to the block, and the
// links live in space the program is not using anyway.)
typedef struct heap_free
{
	heap_block_t hdr;
	struct heap_free *next;
	struct heap_free *prev;
} heap_free_t;

// A region: one os64_map, one ledger entry. The ledger is THREADED THROUGH
// THE REGIONS THEMSELVES — each region's first 32 bytes are its own entry —
// so the ledger needs no allocation of its own and cannot run out of slots.
// (A static array of entries was the obvious alternative and would have had a
// bootstrap problem: the ledger would need a size chosen before anyone knew
// the program.)
typedef struct heap_region
{
	uint64_t             magic;      // HEAP_REGION_MAGIC
	struct heap_region  *next;
	uint64_t             bytes;      // exactly what we asked the kernel for
	uint64_t             flags;      // HEAP_REGION_* below
} heap_region_t;

#define HEAP_REGION_POOL       0x1u   // carved into blocks
#define HEAP_REGION_DEDICATED  0x2u   // one big allocation, alone
#define HEAP_REGION_KEEP       0x4u   // the primordial pool: never given back
// A region's row (os64/heap.h, WHO MAPS) is kept in its flags above the
// bits named here, 32 bits of it, so its give-back is booked to the row its
// taking was without a search.
#define HEAP_REGION_ROW_SHIFT  32

// A pool region's runtime state lives right behind its ledger entry. Kept in
// a second struct purely for readability: `heap_pool_t` is what a POOL region
// actually looks like in memory.
typedef struct
{
	heap_region_t region;
	uint64_t      frontier;   // offset of the first VIRGIN byte in this region
	uint64_t      live;       // blocks currently handed to the program
	uint64_t      carve_end;  // offset one past the last carvable byte
	uint64_t      pad;        // keeps the first block 16-aligned
} heap_pool_t;

// A dedicated region: ledger entry, one block header, then the payload.
typedef struct
{
	heap_region_t region;
	uint64_t      pad0, pad1;   // 16-align the block header that follows
	heap_block_t  block;
} heap_dedicated_t;

// The payload is HEAP_DEDICATED_ALIGN into a page-aligned region, which is
// the whole of os64_malloc_aligned's answer for a big block.
_Static_assert(sizeof(heap_dedicated_t) == HEAP_DEDICATED_ALIGN &&
               offsetof(heap_dedicated_t, block) + sizeof(heap_block_t) == HEAP_DEDICATED_ALIGN,
               "a dedicated payload must sit HEAP_DEDICATED_ALIGN into its region");

// ── State (per PROCESS: libos64 links into each program privately) ──────────

static heap_region_t *gRegions;      // the ledger, newest first
static heap_region_t *gLastRegion;   // successful containment lookup, under the heap lock
static heap_free_t   *gFreeList;     // one list, first-fit (Chris's ruling)
// gOtherFreeUpper bounds the payloads of free blocks other than the
// tracked maximum. When present, gRunnerUp is a distinct linked block
// attaining that bound, so it can succeed the maximum without a scan.
// Both pointers serve as identities. Unlink compares them by address.
static heap_free_t   *gLargestFree;
static heap_free_t   *gRunnerUp;
static uint64_t       gOtherFreeUpper;
static bool           gInited;
static bool           gCheckAlways;  // HEAPCHECK=1 in the environment
static os64_lock_t gLock = OS64_LOCK_INIT;

// The report the kernel renders as /proc/<pid>/heap. Its ADDRESS is what gets
// registered, so it must be a plain global: .bss, fixed for the life of the
// program, and (being written before any thread exists) safe to publish once.
static os64_heap_report_t gReport;
static void free_list_rescan_largest(void);

// WHO MAPS (os64/heap.h, OS64_HEAP_REPORT_ROWS): the rows the report names
// by address. 512 is room for a page's load and a video's decoders together,
// which 64 was not; a row costs 40 bytes, and only the pages holding rows
// made are ever touched. The index finds a caller's row without a walk: a
// slot holds row + 1 (0 empty), probed linearly from the caller's hash, and
// has twice the rows' slots, so a probe always ends. Rows never go, so
// neither do slots. The unrowed set holds the distinct callers booked to
// OTHERS, as many as the report's `unrowed` counts (0 empty: no caller is
// 0, which is the pools' sentinel and has a row). All three under the heap
// lock, inside a report transaction.
#define HEAP_ROWS        512u
#define HEAP_ROW_SLOTS   1024u
static os64_heap_caller_t gRows[HEAP_ROWS];
static uint16_t           gRowIndex[HEAP_ROW_SLOTS];
static uint64_t           gUnrowedSet[OS64_HEAP_UNROWED_MAX];
_Static_assert(HEAP_ROWS < 0xFFFFu && HEAP_ROW_SLOTS >= 2 * HEAP_ROWS &&
               (HEAP_ROW_SLOTS & (HEAP_ROW_SLOTS - 1)) == 0,
               "the index's slots hold row + 1, outnumber the rows twice, and are a power of two");
_Static_assert((OS64_HEAP_UNROWED_MAX & (OS64_HEAP_UNROWED_MAX - 1)) == 0, "the unrowed set's size is a power of two");

// ── The lock ────────────────────────────────────────────────────────────────
//
// Shared spin-and-yield lock; heap metadata stays protected through the
// map/unmap operations that grow or shrink its regions.

static void heap_lock(void) { os64_lock_acquire(&gLock); }
static void heap_unlock(void) { os64_lock_release(&gLock); }

// ── Complaint and death ─────────────────────────────────────────────────────

// Both doors: stderr for the human at the glass, the serial wire for the log
// that survives the program. panic() does exactly this in the kernel, and for
// the same reason — the last byte before a death is the one that matters.
static void heap_complain(const char *what, const void *ptr, uint64_t detail)
{
	char line[192];
	os64_snprintf(line, sizeof(line), "heap: %s (ptr=%p detail=0x%lx)\n",
	              what, ptr, detail);
	os64_write(2, line, os64_strlen(line));
	os64_serial_log(line);
}

// A heap crime kills the program. Chris's ruling, 2026-08-15: "killing tasks
// is absolutely the right way to go on free(garbage)." A corrupted heap has
// already lost; continuing only moves the crash somewhere less informative.
// The lock is dropped first — we are dying, and a held lock would hang any
// sibling thread that tried to report anything on the way out.
static void heap_die(const char *what, const void *ptr, uint64_t detail,
                     int32_t code) __attribute__((noreturn));
static void heap_die(const char *what, const void *ptr, uint64_t detail,
                     int32_t code)
{
	heap_unlock();
	heap_complain(what, ptr, detail);
	os64_exit(code);
}

// ── Block arithmetic ────────────────────────────────────────────────────────

static inline uint64_t block_size(const heap_block_t *b)
{
	return b->size_flags & ~(uint64_t)HEAP_FLAG_MASK;
}

static inline uint64_t block_flags(const heap_block_t *b)
{
	return b->size_flags & HEAP_FLAG_MASK;
}

static inline bool block_in_use(const heap_block_t *b)
{
	return (b->size_flags & HEAP_IN_USE) != 0;
}

// ROLE-TIED as well as address- and size-tied (PR #26, round nine): the
// canary authenticates every STABLE fact about a block — where it is, how
// big it is, whether it is live, and whether it owns a whole region. It
// deliberately excludes the two MUTABLE flags (PREV_FREE changes when a
// neighbour changes state, DIRTY when a block joins the free list — both
// legitimately flip without a block_set). HEAP_DEDICATED never changes for
// the life of a block, and leaving it unauthenticated meant a one-bit
// forgery passed the canary and sent free() down the dedicated branch —
// unmapping an entire POOL, live neighbours and all, on the word of a
// stomped bit.
static inline uint64_t heap_canary_for(const heap_block_t *b, uint64_t size,
                                       bool in_use, bool dedicated)
{
	return (in_use ? HEAP_CANARY_LIVE : HEAP_CANARY_FREE)
	     ^ (uint64_t)(uintptr_t)b
	     ^ (size * HEAP_CANARY_MIX)
	     ^ (dedicated ? HEAP_CANARY_SOLO : 0);
}

static inline void block_set(heap_block_t *b, uint64_t size, uint64_t flags)
{
	b->size_flags = size | (flags & HEAP_FLAG_MASK);
	b->canary = heap_canary_for(b, size, (flags & HEAP_IN_USE) != 0,
	                            (flags & HEAP_DEDICATED) != 0);
}

static inline bool block_canary_ok(const heap_block_t *b)
{
	return b->canary == heap_canary_for(b, block_size(b), block_in_use(b),
	                                    (b->size_flags & HEAP_DEDICATED) != 0);
}

static inline void *block_payload(heap_block_t *b)
{
	return (void *)((char *)b + sizeof(heap_block_t));
}

static inline heap_block_t *payload_block(void *p)
{
	return (heap_block_t *)((char *)p - sizeof(heap_block_t));
}

static inline heap_block_t *block_next(heap_block_t *b)
{
	return (heap_block_t *)((char *)b + block_size(b));
}

// The footer: the block's size, repeated at its last 8 bytes. Only free
// blocks carry one — an in-use block's neighbours never need to walk
// backwards into it, because HEAP_PREV_FREE tells them not to bother.
static inline void block_write_footer(heap_block_t *b)
{
	uint64_t size = block_size(b);
	*(uint64_t *)((char *)b + size - sizeof(uint64_t)) = size;
}

static inline uint64_t block_prev_footer(const heap_block_t *b)
{
	return *(const uint64_t *)((const char *)b - sizeof(uint64_t));
}

static inline uint64_t align_up(uint64_t v, uint64_t a)
{
	return (v + a - 1) & ~(a - 1);
}

// ── The report ──────────────────────────────────────────────────────────────

// Bucket a block by size: 16..31, 32..63, 64..127, ... The histogram counts
// PAYLOAD CAPACITY, not what the caller asked for. That is deliberate and it
// is the honest number: capacity is what the heap actually committed, and it
// is recoverable from the header at free time, so the count that goes up and
// the count that comes down are computed the same way and can never drift.
static uint32_t heap_class_of(uint64_t payload_bytes)
{
	uint32_t cls = 0;
	uint64_t limit = 1ULL << OS64_HEAP_CLASS_MIN_SHIFT;   // 16

	while (cls + 1 < OS64_HEAP_CLASSES && payload_bytes >= limit * 2)
	{
		limit *= 2;
		cls++;
	}
	return cls;
}

// generation: odd while the numbers are in motion, even when they agree with
// each other. The kernel prints "torn yes" if it catches an odd one, rather
// than publishing a set of figures that never coexisted.
//
// THE FENCES ARE THE SEQLOCK (PR #26, round five). The shutter only works if
// the odd store lands BEFORE any data store and the even store lands AFTER
// every one of them — and plain stores to distinct fields give the compiler
// no reason to keep that order at -O2 (today's -g build preserves program
// order by accident, which is the -O0-masked bug class CLAUDE.md warns
// about by name). A release fence is the compiler barrier that pins the
// order; on x86 it costs zero instructions, because TSO already keeps
// stores visible in program order — the hardware was never the problem,
// the optimizer was. The kernel-side reader is naturally ordered: its
// copies go through memcpy calls (opaque, compiler-barriered) and x86
// preserves load order too.
static inline void report_begin(void)
{
	gReport.generation++;                        // odd: the shutter opens...
	__atomic_thread_fence(__ATOMIC_RELEASE);     // ...before any number moves
}

// Overhead is DERIVED rather than accumulated, because it is exactly
// derivable: one header per block that exists, plus each region's fixed
// furniture (a pool's own struct and its end epilogue; a dedicated region's
// struct minus the block header already counted above). Deriving it means
// there is no third counter to drift out of step with the other two — and
// what is left over, bytes_virgin, is tracked by the three places that
// actually move the frontier, so the audit identity in os64/heap.h is a real
// check rather than an arithmetic tautology. Resolve a pending maximum before
// making the generation even, so readers get an exact fragmentation figure.
static inline void report_end(void)
{
	if (gLargestFree == NULL)
		free_list_rescan_largest();
	gReport.bytes_overhead =
	      (gReport.blocks_live + gReport.blocks_free) * sizeof(heap_block_t)
	    + gReport.region_pools * (sizeof(heap_pool_t) + sizeof(heap_block_t))
	    + gReport.region_dedicated * (sizeof(heap_dedicated_t) - sizeof(heap_block_t));
	__atomic_thread_fence(__ATOMIC_RELEASE);     // every number has landed...
	gReport.generation++;                        // ...then the shutter closes
}

// ── Free list ───────────────────────────────────────────────────────────────
//
// One doubly-linked list, first fit. Maximum tracking preserves this list's
// allocation order while skipping scans when a replacement is provably
// maximal. Size-class search is planned in docs/design/pending/HEAP_BINS.md.

static void free_list_insert(heap_free_t *f)
{
	// A BLOCK ON THIS LIST IS DIRTY BY DEFINITION, and marking it here is the
	// whole enforcement of that rule.
	//
	// HEAP_DIRTY answers exactly one question: "may calloc skip the memset?"
	// It may only when every byte of the payload is still the kernel's zero,
	// which is true of precisely two things — memory carved off a pool's
	// virgin frontier, and a fresh dedicated region. The instant a block
	// joins this list, the allocator writes its two list links into the front
	// of that payload and a size footer into the back, so the answer becomes
	// no, forever.
	//
	// It used to be marked by INHERITANCE instead (each split handed its
	// dirtiness to its leftover), and inheritance had a hole: realloc growing
	// a CLEAN live block over a freed neighbour, then splitting, gave the
	// leftover the parent's clean flag while the memory itself came from the
	// poisoned neighbour. The next calloc trusted the flag and handed a
	// caller 0xA5 (found by Chris's own malloc test, 2026-08-15, hours after
	// the heap shipped). One choke point ends the whole class: whoever splits,
	// merges, or shrinks anything cannot forget what they never had to
	// remember.
	f->hdr.size_flags |= HEAP_DIRTY;   // flags are outside the canary's input

	f->prev = NULL;
	f->next = gFreeList;
	if (gFreeList != NULL)
		gFreeList->prev = f;
	gFreeList = f;

	// Free bytes are counted as PAYLOAD, exactly like live bytes: the header
	// is overhead in both states, so a block changing hands never moves bytes
	// between the two columns. That is what keeps the audit identity honest.
	uint64_t payload = block_size(&f->hdr) - sizeof(heap_block_t);
	gReport.blocks_free++;
	gReport.bytes_free += payload;
	if (gLargestFree == NULL)
	{
		// Splitting or coalescing the maximum usually supplies its successor
		// in this transaction. A bound avoids a scan for each temporary unlink.
		if (payload >= gOtherFreeUpper)
		{
			gLargestFree = f;
			gReport.largest_free = payload;
		}
	}
	else if (payload > gReport.largest_free)
	{
		gRunnerUp = gLargestFree;
		gOtherFreeUpper = gReport.largest_free;
		gLargestFree = f;
		gReport.largest_free = payload;
	}
	else if (payload >= gOtherFreeUpper)
	{
		gRunnerUp = f;
		gOtherFreeUpper = payload;
	}
}

// Resolve the maximum before publishing an even report generation. The
// second-largest size bounds the survivors if that maximum is removed later.
static void free_list_rescan_largest(void)
{
	uint64_t largest = 0;
	gLargestFree = NULL;
	gRunnerUp = NULL;
	gOtherFreeUpper = 0;

	for (heap_free_t *f = gFreeList; f != NULL; f = f->next)
	{
		uint64_t s = block_size(&f->hdr) - sizeof(heap_block_t);
		if (s > largest)
		{
			gRunnerUp = gLargestFree;
			gOtherFreeUpper = largest;
			largest = s;
			gLargestFree = f;
		}
		else if (s > gOtherFreeUpper)
		{
			gRunnerUp = f;
			gOtherFreeUpper = s;
		}
	}
	gReport.largest_free = largest;
}

static void free_list_remove(heap_free_t *f)
{
	if (f->prev != NULL)
		f->prev->next = f->next;
	else
		gFreeList = f->next;
	if (f->next != NULL)
		f->next->prev = f->prev;
	f->next = NULL;
	f->prev = NULL;

	uint64_t payload = block_size(&f->hdr) - sizeof(heap_block_t);
	gReport.blocks_free--;
	gReport.bytes_free -= payload;
	if (f == gLargestFree)
	{
		// The bound still covers the survivors after promotion. Without a
		// runner-up, an insertion can resolve the maximum before report_end.
		gLargestFree = gRunnerUp;
		gRunnerUp = NULL;
		if (gLargestFree)
			gReport.largest_free = gOtherFreeUpper;
	}
	else if (f == gRunnerUp)
		gRunnerUp = NULL;
}

// ── Regions ─────────────────────────────────────────────────────────────────

static inline heap_pool_t *pool_of(heap_region_t *r) { return (heap_pool_t *)r; }

static inline heap_block_t *pool_first_block(heap_pool_t *p)
{
	return (heap_block_t *)((char *)p + sizeof(heap_pool_t));
}

static void region_link(heap_region_t *r)
{
	r->next = gRegions;
	gRegions = r;
	gReport.regions++;
	gReport.bytes_mapped += r->bytes;
}

static void region_unlink(heap_region_t *r)
{
	heap_region_t **pp = &gRegions;
	if (gLastRegion == r)
		gLastRegion = NULL;

	while (*pp != NULL && *pp != r)
		pp = &(*pp)->next;
	if (*pp == r)
		*pp = r->next;

	gReport.regions--;
	gReport.bytes_mapped -= r->bytes;
}

static bool region_contains(const heap_region_t *r, uintptr_t address)
{
	uintptr_t base = (uintptr_t)r;
	return address > base && address - base < r->bytes;
}

// Free-list reuse and the subsequent free often look up the same pool.
// The hint names a mapped ledger entry until region_unlink clears it.
// Establish containment before accessing any caller-supplied block header.
static heap_region_t *region_of(const void *p)
{
	uintptr_t address = (uintptr_t)p;
	if (gLastRegion != NULL && gLastRegion->magic == HEAP_REGION_MAGIC &&
	    region_contains(gLastRegion, address))
		return gLastRegion;

	for (heap_region_t *r = gRegions; r != NULL; r = r->next)
	{
		if (r->magic != HEAP_REGION_MAGIC)
		{
			heap_complain("region ledger corrupted", r, r->magic);
			return NULL;
		}
		if (region_contains(r, address))
		{
			gLastRegion = r;
			return r;
		}
	}
	return NULL;
}

// Where a caller's probe starts in a table of `slots` (a power of two):
// the high bits of a multiplicative hash, which spread addresses that
// differ only in their low bits.
static inline uint64_t caller_hash(uint64_t caller, uint64_t slots)
{
	return ((caller * 0x9E3779B97F4A7C15ULL) >> 32) & (slots - 1);
}

// `caller`'s row by the index: its row, or `rows_used` (no row yet), with
// `*slot` the empty slot its row would take.
static uint64_t row_find(uint64_t caller, uint64_t *slot)
{
	for (uint64_t s = caller_hash(caller, HEAP_ROW_SLOTS);; s = (s + 1) & (HEAP_ROW_SLOTS - 1))
	{
		uint16_t held = gRowIndex[s];
		if (held == 0)
		{
			*slot = s;
			return gReport.rows_used;
		}
		if (gRows[held - 1].caller == caller)
			return held - 1u;
	}
}

// A row for `caller`, made in `slot` of the index; the rows are not full.
// Every byte of it is written before the count admits it: a row can
// straddle a page of the array, a page untouched is not there yet (the
// array is demand paged), and the kernel copies made rows and never faults
// a page in, so one field left unwritten on a fresh page would make the
// whole table unreadable.
static uint64_t row_make(uint64_t caller, uint64_t slot)
{
	uint64_t row = gReport.rows_used;
	gRows[row] = (os64_heap_caller_t){.caller = caller};
	gRowIndex[slot] = (uint16_t)(row + 1);
	gReport.rows_used = row + 1;
	return row;
}

// A caller booked to OTHERS, counted once among the unrowed until the set
// is full, when `unrowed` stays at OS64_HEAP_UNROWED_MAX: that many or more.
static void unrowed_note(uint64_t caller)
{
	if (gReport.unrowed >= OS64_HEAP_UNROWED_MAX)
		return;
	for (uint64_t s = caller_hash(caller, OS64_HEAP_UNROWED_MAX);; s = (s + 1) & (OS64_HEAP_UNROWED_MAX - 1))
	{
		if (gUnrowedSet[s] == caller)
			return;
		if (gUnrowedSet[s] == 0)
		{
			gUnrowedSet[s] = caller;
			gReport.unrowed++;
			return;
		}
	}
}

// The row for `caller`, made at its first region (os64/heap.h, WHO MAPS).
// Once the rows are all made, every new caller is OTHERS. Inside a report
// transaction.
static uint64_t caller_row(uint64_t caller)
{
	uint64_t slot = 0;
	uint64_t row = row_find(caller, &slot);
	if (row < gReport.rows_used)
		return row;
	if (gReport.rows_used < HEAP_ROWS)
		return row_make(caller, slot);
	unrowed_note(caller);
	return OS64_HEAP_ROW_OTHERS;
}

// Take a fresh region from the kernel, booked to `caller`'s row. `bytes` is
// rounded to whole pages HERE rather than letting the kernel round silently,
// so the ledger's number is exactly what exists — the difference matters when
// the last block's end is compared against the region's end.
static heap_region_t *region_map(uint64_t bytes, uint64_t flags, uint64_t caller)
{
	bytes = align_up(bytes, HEAP_PAGE);
	if (bytes == 0)
		return NULL;   // the page-rounding itself wrapped — refuse, don't map(0)

	void *base = os64_map((size_t)bytes);
	if (base == NULL)
		return NULL;

	uint64_t row = caller_row(caller);
	gRows[row].taken++;
	gRows[row].bytes_taken += bytes;

	heap_region_t *r = (heap_region_t *)base;
	r->magic = HEAP_REGION_MAGIC;
	r->next  = NULL;
	r->bytes = bytes;
	r->flags = flags | (row << HEAP_REGION_ROW_SHIFT);

	gReport.calls_map++;
	region_link(r);
	return r;
}

static void region_give_back(heap_region_t *r)
{
	uint64_t flags = r->flags;
	os64_heap_caller_t *row = &gRows[(flags >> HEAP_REGION_ROW_SHIFT) % HEAP_ROWS];
	row->given++;
	row->bytes_given += r->bytes;

	region_unlink(r);
	if (flags & HEAP_REGION_POOL)
	{
		heap_pool_t *p = pool_of(r);
		gReport.bytes_virgin -= p->carve_end - p->frontier;   // uncarved tail goes home too
		gReport.region_pools--;
	}
	else
	{
		gReport.region_dedicated--;
	}

	// The ledger entry lives INSIDE the region being released, so nothing may
	// touch `r` after this call — the addresses stop existing (and by design
	// are never handed out again, so a stale pointer faults forever).
	os64_unmap(r);
	gReport.calls_unmap++;
}

// Grow the heap by one pool region big enough for `need` bytes of block.
static heap_pool_t *pool_new(uint64_t need)
{
	uint64_t want = sizeof(heap_pool_t) + need + sizeof(heap_block_t);
	uint64_t bytes = (want > HEAP_POOL_BYTES) ? want : HEAP_POOL_BYTES;

	heap_region_t *r = region_map(bytes, HEAP_REGION_POOL, OS64_HEAP_CALLER_POOLS);
	if (r == NULL)
		return NULL;

	heap_pool_t *p = pool_of(r);
	p->frontier  = sizeof(heap_pool_t);
	p->live      = 0;
	// The last 16 bytes are reserved for the EPILOGUE — a header with size 0,
	// which every walk treats as "stop". Without it, coalescing forward from
	// the final block would read the guard page and take the fault the guard
	// page exists to give. (Virgin memory reads as a size-0 header too, since
	// the kernel zeroes every page — so the frontier fenceposts itself. The
	// epilogue is written anyway: a fencepost that depends on nobody ever
	// writing there is a fencepost you find out about the hard way.)
	p->carve_end = r->bytes - sizeof(heap_block_t);
	p->pad       = 0;

	heap_block_t *epilogue = (heap_block_t *)((char *)p + p->carve_end);
	block_set(epilogue, 0, HEAP_IN_USE);

	// Everything between the pool header and the epilogue is VIRGIN: mapped,
	// never carved, and — this being os64 — costing not one byte of physical
	// memory until something touches it.
	gReport.bytes_virgin += p->carve_end - p->frontier;

	gReport.region_pools++;
	if (gReport.region_pools == 1)
		r->flags |= HEAP_REGION_KEEP;   // the primordial pool stays forever

	return p;
}

// ── Carving ─────────────────────────────────────────────────────────────────

// Split `b` (already removed from the free list, or freshly carved) so that it
// holds exactly `need` bytes, returning any remainder to the free list.
static void block_split(heap_block_t *b, uint64_t need, uint64_t keep_flags)
{
	uint64_t size = block_size(b);
	uint64_t rest = size - need;
	heap_block_t *successor = block_next(b);   // BEFORE b's size changes

	if (rest < HEAP_MIN_BLOCK)
	{
		// Not worth splitting: the caller gets the slack. (A remainder too
		// small to carry links and a footer could never be freed, which is
		// the whole reason for the minimum.)
		block_set(b, size, keep_flags | HEAP_IN_USE);

		// AND the successor must be told its neighbour is no longer free.
		// Forgetting this is a whole class of boundary-tag bug: the stale
		// PREV_FREE sends a later free BACKWARDS into a block that is now in
		// use, merging live memory into a free block. Caught here on the
		// first host run — the tag that lies costs more than the tag that
		// isn't there (heap.c's version of the house doctrine on names).
		//
		// Unconditional, epilogues included: a size-0 header is a fencepost
		// for WALKING, not an excuse to leave its neighbour bit stale — the
		// frontier's header is exactly such a fencepost and pool_carve reads
		// this bit out of it.
		successor->size_flags &= ~(uint64_t)HEAP_PREV_FREE;
		return;
	}

	block_set(b, need, keep_flags | HEAP_IN_USE);

	heap_block_t *tail = block_next(b);
	// The remainder inherits DIRTY from its parent: if the parent had ever
	// held data or list links, so has this memory.
	block_set(tail, rest, keep_flags & HEAP_DIRTY);
	block_write_footer(tail);

	heap_block_t *after = block_next(tail);
	after->size_flags |= HEAP_PREV_FREE;

	free_list_insert((heap_free_t *)tail);
}

// First fit, exactly as ratified: walk the one list, take the first block big
// enough. (Best-fit was the alternative Knuth analysed; first-fit wins on
// modern workloads for the same reason it won on his — it keeps the small
// leftovers together at the front instead of manufacturing new ones.)
static heap_block_t *free_list_first_fit(uint64_t need)
{
	for (heap_free_t *f = gFreeList; f != NULL; f = f->next)
	{
		if (!block_canary_ok(&f->hdr))
			heap_die("free-list block has a bad canary", f, f->hdr.canary,
			         HEAP_EXIT_CANARIED);
		if (block_size(&f->hdr) >= need)
			return &f->hdr;
	}
	return NULL;
}

// Carve `need` bytes off a pool's virgin frontier. Virgin memory has never
// held bookkeeping OR user data, so the block comes back CLEAN — which is
// what makes calloc free for the common case: the kernel already zeroed
// these pages and nobody has written to them since.
static heap_block_t *pool_carve(heap_pool_t *p, uint64_t need)
{
	if (p->frontier + need > p->carve_end)
		return NULL;

	heap_block_t *b = (heap_block_t *)((char *)p + p->frontier);

	// THE FRONTIER CARRIES A HEADER, AND THAT HEADER IS WHERE PREV_FREE LIVES.
	//
	// This block's predecessor may be free (somebody freed the last carved
	// block) or in use, and we must inherit the right answer — but there is
	// exactly one wrong way to find out, and this code did it first: peek at
	// the 8 bytes below and treat them as the predecessor's footer. An IN-USE
	// block has NO footer; those 8 bytes are the PROGRAM'S DATA. Guess with
	// them and a program whose last word happens to look like a small size
	// gets a PREV_FREE bit it never earned, and the next free() merges
	// backwards into the middle of somebody's live buffer.
	//
	// (Found within a minute of the churn fixture existing, on the real OS,
	// after a 20,000-round host soak sailed past it — the soak's stamp bytes
	// never happened to spell a plausible footer. The tripwire caught it as
	// designed: "the block below this one is not the free block its tag
	// claims", and the program died instead of corrupting itself quietly.)
	//
	// So the bit is READ from the header already sitting at the frontier,
	// which the free path maintains exactly like any other block's — and
	// which starts life correct for free, because a virgin region is zeroed
	// (size 0, no flags) and a zero header means "the block below is in use".
	uint64_t prev_free = block_flags(b) & HEAP_PREV_FREE;

	block_set(b, need, prev_free | HEAP_IN_USE);
	p->frontier += need;
	gReport.bytes_virgin -= need;

	// And the new frontier header inherits the truth about US: in use.
	// Unconditionally — the header at the frontier is either virgin zeroes or
	// the pool's end epilogue, and both are ours to keep honest.
	heap_block_t *after = block_next(b);
	after->size_flags &= ~(uint64_t)HEAP_PREV_FREE;

	return b;
}

// ── init ────────────────────────────────────────────────────────────────────

void os64_heap_init(void)
{
	if (gInited)
		return;
	gInited = true;

	os64_memset(&gReport, 0, sizeof(gReport));
	gReport.magic   = OS64_HEAP_REPORT_MAGIC;
	gReport.version = OS64_HEAP_REPORT_VERSION;
	// The rows' array, named before the report is published and never
	// again: the pools' row and OTHERS first, so a reader that cuts the list
	// keeps both. OTHERS is in no slot of the index; no caller finds it.
	gReport.extensions = OS64_HEAP_REPORT_ROWS;
	gReport.rows_at = (uint64_t)(uintptr_t)gRows;
	gReport.rows_cap = HEAP_ROWS;
	uint64_t slot = 0;
	(void)row_find(OS64_HEAP_CALLER_POOLS, &slot);
	(void)row_make(OS64_HEAP_CALLER_POOLS, slot);
	gRows[OS64_HEAP_ROW_OTHERS] = (os64_heap_caller_t){.caller = OS64_HEAP_CALLER_OTHERS};   // whole, as row_make
	gReport.rows_used = 2;
	_Static_assert(OS64_HEAP_ROW_POOLS == 0 && OS64_HEAP_ROW_OTHERS == 1, "the pools' row is made first, OTHERS second");

	// HEAPCHECK=1: verify every canary in every region on every malloc and
	// free. Slow on purpose — MALLOC_CHECK done honestly, as a bug-hunt gear
	// you shift into, not a mode that changes what the allocator DOES.
	const char *check = os64_getenv("HEAPCHECK");
	gCheckAlways = (check != NULL && check[0] == '1' && check[1] == '\0');

	// Hand the kernel the report's address. From this instant
	// /proc/<pid>/heap answers for this program — even if it never allocates
	// a byte, which is exactly why this is eager and not lazy-on-first-malloc.
	os64_heap_publish(&gReport);
}

// ── verify ──────────────────────────────────────────────────────────────────

static uint64_t heap_verify_locked(void)
{
	uint64_t problems = 0;
	uint64_t free_count = 0, largest = 0, other_largest = 0;
	uint64_t tracked_payload = 0;
	bool tracked_found = false, runner_found = false;

	for (heap_region_t *r = gRegions; r != NULL; r = r->next)
	{
		if (r->magic != HEAP_REGION_MAGIC)
		{
			heap_complain("region magic wrong", r, r->magic);
			problems++;
			break;   // the chain itself is suspect; walking further is guessing
		}

		if (r->flags & HEAP_REGION_DEDICATED)
		{
			heap_dedicated_t *d = (heap_dedicated_t *)r;
			if (!block_canary_ok(&d->block))
			{
				heap_complain("dedicated block canary", &d->block, d->block.canary);
				problems++;
			}
			continue;
		}

		heap_pool_t *p = pool_of(r);
		heap_block_t *b = pool_first_block(p);
		uint64_t walked = sizeof(heap_pool_t);
		bool prev_was_free = false;

		while (walked < p->frontier)
		{
			uint64_t size = block_size(b);

			// THE VERIFIER MUST SURVIVE THE DISEASE IT DIAGNOSES. Every
			// number below comes from memory that may already be stomped, so
			// the size is checked for containment BEFORE it is used to step
			// anywhere: a clobbered header holding 0xCCCC... passes an
			// alignment test happily and then walks the verifier off the map.
			// (It did exactly that the first time the HEAPCHECK knob was
			// turned on over a deliberately corrupted heap — the same shape
			// as panic() being forbidden to touch the filesystem, which it
			// learned from a panic caused by an unreadable filesystem.)
			if (size == 0 || (size & (HEAP_ALIGN - 1)) != 0
			    || size > p->frontier - walked)
			{
				heap_complain("block size implausible", b, size);
				problems++;
				break;
			}
			if (!block_canary_ok(b))
			{
				// Stop walking THIS region: past a corrupt header every
				// further step is a guess, and a guess that reports twenty
				// invented problems buries the one real one.
				heap_complain("block canary", b, b->canary);
				problems++;
				break;
			}
			if (prev_was_free != ((block_flags(b) & HEAP_PREV_FREE) != 0))
			{
				heap_complain("prev-free bit disagrees with the block below",
				              b, block_flags(b));
				problems++;
			}
			// Two free neighbours is the invariant coalescing EXISTS to keep,
			// and it is invisible to every tag check above: both blocks carry
			// honest sizes, honest canaries, and consistent bits. It needs its
			// own tripwire — the realloc-shrink bug lived exactly here for a
			// day, detectable only as a downstream give-back complaint.
			if (prev_was_free && !block_in_use(b))
			{
				heap_complain("two adjacent free blocks (a merge was missed)",
				              b, block_size(b));
				problems++;
			}
			if (!block_in_use(b))
			{
				uint64_t payload = size - sizeof(heap_block_t);
				free_count++;
				if (payload > largest)
					largest = payload;
				// Compare identities during the validated physical walk; a
				// corrupt cached pointer must not become a verifier dereference.
				if ((heap_free_t *)b == gLargestFree)
				{
					tracked_found = true;
					tracked_payload = payload;
				}
				else
				{
					if (payload > other_largest)
						other_largest = payload;
					if ((heap_free_t *)b == gRunnerUp && payload == gOtherFreeUpper)
						runner_found = true;
				}
				uint64_t footer = *(uint64_t *)((char *)b + size - sizeof(uint64_t));
				if (footer != size)
				{
					heap_complain("footer disagrees with header", b, footer);
					problems++;
				}
			}

			prev_was_free = !block_in_use(b);
			walked += size;
			b = block_next(b);
		}

		// A walk that stopped early already reported WHY (and problems > 0
		// says so); only a clean walk that still doesn't land on the frontier
		// is news.
		if (walked != p->frontier && problems == 0)
		{
			heap_complain("block walk overshot the frontier", p, walked);
			problems++;
		}
	}

	// These callers observe resolved cache state: explicit verification holds
	// the lock outside mutation, and HEAPCHECK runs before mutation (although
	// report_begin has already made its generation odd). Skip derived checks
	// after a damaged physical walk rather than report an invented maximum.
	if (problems == 0)
	{
		if (gReport.blocks_free != free_count)
		{
			heap_complain("free-block count disagrees with pool walk", &gReport, free_count);
			problems++;
		}
		if ((gLargestFree == NULL && free_count != 0)
		    || (gLargestFree != NULL && (!tracked_found || tracked_payload != largest))
		    || gReport.largest_free != largest)
		{
			heap_complain("cached largest free block disagrees with pool walk", gLargestFree, largest);
			problems++;
		}
		if (other_largest > gOtherFreeUpper)
		{
			heap_complain("other-free bound is below a free block", &gOtherFreeUpper, other_largest);
			problems++;
		}
		if (gRunnerUp && !runner_found)
		{
			heap_complain("cached runner-up disagrees with pool walk", gRunnerUp, gOtherFreeUpper);
			problems++;
		}
	}

	// The audit identity (os64/heap.h): every mapped byte is live, free,
	// overhead, or virgin — nothing else, and nothing twice.
	uint64_t accounted = gReport.bytes_live + gReport.bytes_free
	                   + gReport.bytes_overhead + gReport.bytes_virgin;
	if (accounted != gReport.bytes_mapped)
	{
		heap_complain("the books do not balance (live+free+overhead+virgin != mapped)",
		              &gReport, accounted);
		problems++;
	}

	return problems;
}

uint64_t os64_heap_verify(void)
{
	heap_lock();
	uint64_t problems = heap_verify_locked();
	heap_unlock();
	return problems;
}

// The report as the heap stands now, copied under the heap's own lock, so
// the copy is never torn and its generation is always even.
void os64_heap_report_copy(os64_heap_report_t *out)
{
	if (out == NULL)
		return;
	heap_lock();
	os64_memcpy(out, &gReport, OS64_HEAP_REPORT_V1_BYTES);
	heap_unlock();
	out->extensions = 0;
}

size_t os64_heap_report_copy_sized(os64_heap_report_t *out, size_t size)
{
	if (out == NULL)
		return 0;
	if (size > sizeof(gReport))
		size = sizeof(gReport);
	heap_lock();
	os64_memcpy(out, &gReport, size);
	heap_unlock();
	// A copy short of the extensions' fields says it carries none, when it
	// reaches the word that says so; a copy that does not is written nowhere
	// past its size.
	if (size < sizeof(gReport) &&
	    size >= offsetof(os64_heap_report_t, extensions) + sizeof(out->extensions))
		out->extensions = 0;
	return size;
}

uint64_t os64_heap_rows_copy(os64_heap_caller_t *out, uint64_t cap, uint64_t *unrowed)
{
	if (!gInited)
		os64_heap_init();
	heap_lock();
	uint64_t used = gReport.rows_used;
	if (out != NULL)
		os64_memcpy(out, gRows, (size_t)(used < cap ? used : cap) * sizeof(*out));
	if (unrowed != NULL)
		*unrowed = gReport.unrowed;
	heap_unlock();
	return used;
}

// ── malloc ──────────────────────────────────────────────────────────────────

static void *malloc_dedicated(uint64_t size, uint64_t caller)
{
	uint64_t want = sizeof(heap_dedicated_t) + size;

	// The SECOND overflow door (PR #26, round two — Codex again): malloc's
	// guard checks size + the 16-byte block header, so a size within
	// sizeof(heap_dedicated_t) of SIZE_MAX sails past it and wraps THIS
	// addition instead — want=32, one page mapped, ~4KB handed back for a
	// request of nearly 2^64. The lesson generalizes: every addition a
	// caller's size reaches needs its own guard, not a guard upstream that
	// checked a different sum.
	if (want < size)
		return NULL;

	heap_region_t *r = region_map(want, HEAP_REGION_DEDICATED, caller);
	if (r == NULL)
		return NULL;

	heap_dedicated_t *d = (heap_dedicated_t *)r;
	d->pad0 = 0;
	d->pad1 = 0;

	// The block covers everything from its header to the end of the region:
	// page rounding means the caller silently gets the slack, which is the
	// one place in this allocator where "more than you asked for" is free.
	uint64_t block_bytes = r->bytes - (uint64_t)((char *)&d->block - (char *)r);
	block_set(&d->block, block_bytes, HEAP_IN_USE | HEAP_DEDICATED);

	gReport.region_dedicated++;
	return block_payload(&d->block);
}

// A pool block of at least `need` bytes, taken WHOLE: off the free list
// (unlinked, its header still the free one), or carved off a frontier, or
// out of a new pool. The caller splits it, exactly once: block_split trusts
// that the block above is in use, which holds for a block taken whole (the
// list never holds two neighbours, and a frontier's header says in use) and
// stops holding for a remainder block_split has just freed. NULL is out of
// memory. Under the lock.
static heap_block_t *take_block(uint64_t need, heap_pool_t **home)
{
	heap_block_t *b = free_list_first_fit(need);

	if (b != NULL)
	{
		// region_of finds no home only when the ledger itself is stomped
		// (it has already said so); counting the block into no pool would
		// carry the corruption on, so it ends here instead.
		heap_region_t *r = region_of(b);
		if (r == NULL)
			heap_die("a free-list block lies in no region of the ledger", b, 0,
			         HEAP_EXIT_CANARIED);
		free_list_remove((heap_free_t *)b);
		*home = pool_of(r);
		return b;
	}

	// Nothing on the list fits. Try each pool's virgin frontier, newest
	// first (the newest pool is the one most likely to have room).
	for (heap_region_t *r = gRegions; r != NULL; r = r->next)
		if (r->flags & HEAP_REGION_POOL)
		{
			b = pool_carve(pool_of(r), need);
			if (b != NULL)
			{
				*home = pool_of(r);
				return b;
			}
		}

	heap_pool_t *p = pool_new(need);
	if (p == NULL)
		return NULL;
	*home = p;
	return pool_carve(p, need);
}

// THE ONE ALLOCATION ENGINE, and the caller names the public column its
// attempt lands in (PR #26, round six). calloc used to let malloc count the
// attempt and RECLASSIFY it afterwards — and a /proc reader in that window
// saw a public calloc recorded as a malloc, in a perfectly stable,
// even-generation snapshot: the seqlock cannot defend numbers that were
// misfiled inside one honest transaction. So the reclassify pattern dies
// entirely: every public entry passes the counter it answers to, the tally
// happens inside the engine's own report transaction, and `counter == NULL`
// means an INTERNAL allocation performed on behalf of an already-counted
// public call (realloc's fallback) — nothing ticks, nothing needs un-ticking.
// `caller` is who a region this takes is booked to (os64/heap.h, WHO MAPS):
// the public door's own caller, or the address a `_from` door was handed.
static void *heap_alloc(size_t size, uint64_t *counter, uint64_t caller)
{
	if (!gInited)
		os64_heap_init();

	// A block must hold header + payload, be 16-aligned, and be at least big
	// enough to be freeable later. malloc(0) therefore returns a real,
	// freeable minimum block rather than NULL — `free(malloc(0))` is honest.
	uint64_t need = align_up((uint64_t)size + sizeof(heap_block_t), HEAP_ALIGN);
	if (need < HEAP_MIN_BLOCK)
		need = HEAP_MIN_BLOCK;

	heap_lock();
	report_begin();
	if (counter != NULL)
		(*counter)++;

	// Overflow of the addition above — refused AFTER the tally (PR #26,
	// round four): the round-three commit preached "failed calls count as
	// themselves" while malloc's own front door still returned before its
	// counter. The last uncounted exit in the family, closed by the
	// reviewer grading that commit against its own thesis.
	if (need < size)
	{
		report_end();
		heap_unlock();
		return NULL;
	}

	if (gCheckAlways)
		heap_verify_locked();

	void *out = NULL;

	if (size >= HEAP_BIG_BYTES)
	{
		out = malloc_dedicated((uint64_t)size, caller);
		if (out != NULL)
		{
			heap_block_t *b = payload_block(out);
			uint64_t payload = block_size(b) - sizeof(heap_block_t);
			gReport.blocks_live++;
			gReport.bytes_live += payload;
			gReport.live_by_class[heap_class_of(payload)]++;
			if (gReport.bytes_live > gReport.high_water)
				gReport.high_water = gReport.bytes_live;
		}
		report_end();
		heap_unlock();
		return out;
	}

	heap_pool_t  *home = NULL;
	heap_block_t *b = take_block(need, &home);

	if (b == NULL)
	{
		report_end();
		heap_unlock();
		return NULL;    // out of memory: NULL, not a death
	}
	block_split(b, need, block_flags(b) & (HEAP_PREV_FREE | HEAP_DIRTY));
	home->live++;

	uint64_t payload = block_size(b) - sizeof(heap_block_t);
	gReport.blocks_live++;
	gReport.bytes_live += payload;
	gReport.live_by_class[heap_class_of(payload)]++;
	if (gReport.bytes_live > gReport.high_water)
		gReport.high_water = gReport.bytes_live;

	out = block_payload(b);
	report_end();
	heap_unlock();
	return out;
}

// Each public door books a region to its own caller, read here where it is
// the door's return address; a `_from` door is handed it by a wrapper that
// would otherwise be named in its caller's place (os64/mem.h).
void *os64_malloc(size_t size)
{
	return heap_alloc(size, &gReport.calls_malloc, (uint64_t)(uintptr_t)__builtin_return_address(0));
}

void *os64_malloc_from(size_t size, const void *caller)
{
	return heap_alloc(size, &gReport.calls_malloc, (uint64_t)(uintptr_t)caller);
}

// ── free ────────────────────────────────────────────────────────────────────

// Each caller names its operation without weakening the shared validation.
typedef struct {
	const char *outside;
	const char *misaligned;
	const char *freed;
} heap_pointer_diagnostics_t;

static const heap_pointer_diagnostics_t gFreePointer = {
	"free of a pointer this heap never handed out",
	"free of a misaligned pointer",
	"free of a block that is already free (double free)"
};
static const heap_pointer_diagnostics_t gReallocPointer = {
	"realloc of a pointer this heap never handed out",
	"realloc of a misaligned pointer",
	"realloc of a freed block (use after free)"
};
static const heap_pointer_diagnostics_t gSizePointer = {
	"size query on a pointer this heap never handed out",
	"size query on a misaligned pointer",
	"size query on a freed block (use after free)"
};

// Validate a caller's pointer down to the bone, then hand back its block.
// Order matters: containment FIRST (reads only our own ledger), then the
// canary (reads the header, now known to be inside a region we own).
static heap_block_t *block_from_user_pointer(void *ptr, heap_region_t **region_out,
                                            const heap_pointer_diagnostics_t *diagnostics)
{
	heap_region_t *r = region_of(ptr);

	if (r == NULL)
		heap_die(diagnostics->outside, ptr, 0,
		         HEAP_EXIT_FREE_BAD);

	if (((uintptr_t)ptr & (HEAP_ALIGN - 1)) != 0)
		heap_die(diagnostics->misaligned, ptr, (uintptr_t)ptr & (HEAP_ALIGN - 1),
		         HEAP_EXIT_FREE_BAD);

	heap_block_t *b = payload_block(ptr);

	if (block_canary_ok(b))
	{
		if (!block_in_use(b))
			heap_die(diagnostics->freed,
			         ptr, b->canary, HEAP_EXIT_FREE_BAD);
	}
	else
	{
		// A freed block's canary uses the FREE seed. If THAT is what we are
		// looking at, this is a freed block and deserves to be named as one
		// rather than reported as generic corruption.
		if (b->canary == heap_canary_for(b, block_size(b), false,
		                                 (b->size_flags & HEAP_DEDICATED) != 0))
			heap_die(diagnostics->freed,
			         ptr, b->canary, HEAP_EXIT_FREE_BAD);

		heap_die("block header canary is wrong — the heap has been stomped",
		         ptr, b->canary, HEAP_EXIT_CANARIED);
	}

	*region_out = r;
	return b;
}

size_t os64_malloc_size(const void *ptr)
{
	if (ptr == NULL)
		return 0;
	if (!gInited)
		os64_heap_init();
	heap_lock();
	heap_region_t *region = NULL;
	heap_block_t *block = block_from_user_pointer((void *)ptr, &region, &gSizePointer);
	size_t capacity = (size_t)(block_size(block) - sizeof(heap_block_t));
	heap_unlock();
	return capacity;
}

// Fill the body with poison, skipping the bytes the allocator itself is about
// to use (the two list links at the front, the footer at the back).
static void block_poison(heap_block_t *b)
{
	uint64_t size = block_size(b);
	char *start = (char *)b + sizeof(heap_free_t);
	char *end   = (char *)b + size - sizeof(uint64_t);

	if (end > start)
		os64_memset(start, HEAP_POISON, (size_t)(end - start));
}

static void release_block_locked(heap_region_t *r, heap_block_t *b, const void *ptr);

// The release engine, heap_alloc's mirror: the caller names its column
// (calls_free for the public door, calls_realloc for realloc(p,0)'s edge,
// NULL for an internal release an already-counted call performs itself).
static void heap_release(void *ptr, uint64_t *counter)
{
	if (ptr == NULL)
		return;      // as it has been since V7 — free(NULL) is a no-op, and
		             // DELIBERATELY uncounted: the count-as-yourself doctrine
		             // covers calls that attempt an operation (including ones
		             // that fail); a contractual no-op attempts nothing, and a
		             // calls_free that ticked without a block changing hands
		             // would make the malloc/free delta lie about live blocks.

	if (!gInited)
		os64_heap_init();

	heap_lock();
	report_begin();
	if (counter != NULL)
		(*counter)++;

	if (gCheckAlways)
		heap_verify_locked();

	heap_region_t *r = NULL;
	heap_block_t *b = block_from_user_pointer(ptr, &r, &gFreePointer);

	release_block_locked(r, b, ptr);
	report_end();
	heap_unlock();
}

// Release a live block already validated (or made by the allocator itself)
// in region `r`: the books, the poison, both merges, the give-back. `ptr` is
// what a death names. Under the lock, inside a report transaction.
static void release_block_locked(heap_region_t *r, heap_block_t *b, const void *ptr)
{
	uint64_t payload = block_size(b) - sizeof(heap_block_t);
	gReport.blocks_live--;
	gReport.bytes_live -= payload;
	gReport.live_by_class[heap_class_of(payload)]--;

	// The big case: one allocation, one region, one syscall. No coalescing
	// question exists, no fragmentation is possible, and the memory is back
	// with the kernel before free() returns.
	if (block_flags(b) & HEAP_DEDICATED)
	{
		region_give_back(r);
		return;
	}

	heap_pool_t *p = pool_of(r);
	uint64_t flags = block_flags(b) & HEAP_PREV_FREE;

	block_set(b, block_size(b), flags | HEAP_DIRTY);
	block_poison(b);

	// ── Coalesce forward. The successor's header sits immediately above us,
	// so this costs one load: Knuth's tags at work.
	heap_block_t *next = block_next(b);
	if (block_size(next) != 0 && !block_in_use(next))
	{
		if (!block_canary_ok(next))
			heap_die("the block above this one has a bad canary", ptr,
			         next->canary, HEAP_EXIT_CANARIED);
		free_list_remove((heap_free_t *)next);
		block_set(b, block_size(b) + block_size(next), block_flags(b));
	}

	// ── Coalesce backward, through the predecessor's FOOTER — the other half
	// of the boundary tag, and the reason this merge is O(1) instead of a
	// search. os32 never had this; adjacent free chunks stayed split forever.
	if (block_flags(b) & HEAP_PREV_FREE)
	{
		uint64_t footer = block_prev_footer(b);
		heap_block_t *prev = (heap_block_t *)((char *)b - footer);

		if (footer == 0 || !block_canary_ok(prev) || block_in_use(prev))
			heap_die("the block below this one is not the free block its tag claims",
			         ptr, footer, HEAP_EXIT_CANARIED);

		free_list_remove((heap_free_t *)prev);
		block_set(prev, footer + block_size(b),
		          (block_flags(prev) & (HEAP_PREV_FREE | HEAP_DIRTY)) | HEAP_DIRTY);
		b = prev;
	}

	block_write_footer(b);

	// Tell whatever sits above us that its neighbour is now free — epilogue
	// and frontier header included, because that is precisely where the next
	// pool_carve reads the answer from.
	heap_block_t *above = block_next(b);
	above->size_flags |= HEAP_PREV_FREE;

	free_list_insert((heap_free_t *)b);
	p->live--;

	// ── The give-back. THIS is the payoff of the region ledger, and the thing
	// no brk-based malloc in history could do: when the last live block in a
	// region is freed, the whole region goes home to the kernel — even if it
	// sits in the MIDDLE of the heap, with other regions above and below it.
	// The primordial pool is exempt (HEAP_REGION_KEEP): a malloc/free loop
	// would otherwise map and unmap a megabyte per iteration, and since region
	// addresses are never reused, that churn spends address space for nothing.
	if (p->live == 0 && !(r->flags & HEAP_REGION_KEEP))
	{
		heap_block_t *first = pool_first_block(p);
		uint64_t span = p->frontier - sizeof(heap_pool_t);

		if (b == first && block_size(b) == span)
		{
			free_list_remove((heap_free_t *)b);
			region_give_back(r);
		}
		else
		{
			// Every block accounted for, yet the survivors did not merge into
			// one: that is an allocator bug, not a caller's crime. Say so, and
			// keep the region rather than unmapping something still in use.
			heap_complain("region empty but its free space did not merge", p,
			              block_size(b));
		}
	}
}

void os64_free(void *ptr)
{
	heap_release(ptr, &gReport.calls_free);
}

// ── malloc_aligned ──────────────────────────────────────────────────────────
//
// THE BLOCK IT RETURNS IS AN ORDINARY BLOCK: free, realloc and malloc_size
// take it with no case of their own, because nothing about it differs from a
// block malloc made except where it starts. A small one is carved like this:
// take one block big enough for the request, the alignment and a minimum
// block, whole; put the header where the payload lands aligned, moving it on
// by one alignment if the gap in front could not be a block of its own; make
// that front piece a block and release it through free's own path (which
// merges it with a free neighbour below and keeps every book balanced); trim
// the tail with block_split. A big one is malloc's dedicated block, already
// HEAP_DEDICATED_ALIGN-aligned; a stricter alignment for it is refused.
// Counted as a malloc in the report, refusals included.
static void *aligned_alloc_from(size_t size, size_t alignment, uint64_t caller)
{
	if (!gInited)
		os64_heap_init();

	bool shape_ok = alignment >= HEAP_ALIGN && alignment <= HEAP_ALIGNED_MAX &&
	                (alignment & (alignment - 1)) == 0;
	if (shape_ok && (alignment == HEAP_ALIGN ||
	                 (size >= HEAP_BIG_BYTES && alignment <= HEAP_DEDICATED_ALIGN)))
		return heap_alloc(size, &gReport.calls_malloc, caller);

	heap_lock();
	report_begin();
	gReport.calls_malloc++;
	if (!shape_ok || size >= HEAP_BIG_BYTES)
	{
		report_end();
		heap_unlock();
		return NULL;
	}
	if (gCheckAlways)
		heap_verify_locked();

	uint64_t need = align_up((uint64_t)size + sizeof(heap_block_t), HEAP_ALIGN);
	if (need < HEAP_MIN_BLOCK)
		need = HEAP_MIN_BLOCK;
	// The front gap is a multiple of HEAP_ALIGN below the alignment, or that
	// plus one alignment when it was too small to be a block: always under
	// alignment + HEAP_MIN_BLOCK.
	uint64_t over = need + alignment + HEAP_MIN_BLOCK;

	heap_pool_t  *home = NULL;
	heap_block_t *b = take_block(over, &home);
	if (b == NULL)
	{
		report_end();
		heap_unlock();
		return NULL;
	}

	uint64_t whole = block_size(b);
	uint64_t keep  = block_flags(b) & (HEAP_PREV_FREE | HEAP_DIRTY);
	uintptr_t payload = (uintptr_t)align_up((uint64_t)(uintptr_t)b + sizeof(heap_block_t), alignment);
	uint64_t gap = payload - sizeof(heap_block_t) - (uintptr_t)b;
	if (gap != 0 && gap < HEAP_MIN_BLOCK)
	{
		payload += alignment;
		gap += alignment;
	}

	heap_block_t *front = NULL;
	heap_block_t *aligned = b;
	if (gap != 0)
	{
		// The front piece is live for a moment, so the release below finds
		// an ordinary block; its neighbour above is the aligned block, whose
		// own predecessor is therefore in use until that release says not.
		front = b;
		aligned = (heap_block_t *)(payload - sizeof(heap_block_t));
		block_set(front, gap, keep | HEAP_IN_USE);
		block_set(aligned, whole - gap, (keep & HEAP_DIRTY) | HEAP_IN_USE);
		keep &= HEAP_DIRTY;
	}
	block_split(aligned, need, keep);

	heap_block_t *live[2] = { aligned, front };
	for (int i = 0; i < 2 && live[i] != NULL; i++)
	{
		uint64_t bytes = block_size(live[i]) - sizeof(heap_block_t);
		home->live++;
		gReport.blocks_live++;
		gReport.bytes_live += bytes;
		gReport.live_by_class[heap_class_of(bytes)]++;
	}
	if (front != NULL)
		release_block_locked(&home->region, front, block_payload(front));
	if (gReport.bytes_live > gReport.high_water)
		gReport.high_water = gReport.bytes_live;

	report_end();
	heap_unlock();
	return block_payload(aligned);
}

void *os64_malloc_aligned(size_t size, size_t alignment)
{
	return aligned_alloc_from(size, alignment, (uint64_t)(uintptr_t)__builtin_return_address(0));
}

void *os64_malloc_aligned_from(size_t size, size_t alignment, const void *caller)
{
	return aligned_alloc_from(size, alignment, (uint64_t)(uintptr_t)caller);
}

// ── calloc ──────────────────────────────────────────────────────────────────

static void *calloc_from(size_t count, size_t size, uint64_t caller)
{
	if (!gInited)
		os64_heap_init();

	if (count != 0 && size > (size_t)-1 / count)
	{
		// The multiply would wrap: refuse, don't truncate. And COUNT the
		// refusal (PR #26, round three): malloc and realloc tally their
		// failures, so a calloc that leaves no trace makes /proc's counters
		// go blind at exactly the moment callers start passing absurd sizes.
		heap_lock();
		report_begin();
		gReport.calls_calloc++;
		report_end();
		heap_unlock();
		return NULL;
	}

	size_t total = count * size;
	// The engine counts this attempt as a CALLOC from the first instant —
	// success or failure — inside its own report transaction. No reclassify,
	// no window where a /proc reader sees a public calloc filed under malloc
	// (PR #26, round six: the reclassify pattern's retirement).
	void *p = heap_alloc(total, &gReport.calls_calloc, caller);
	if (p == NULL)
		return NULL;

	// The os64 dividend: memory carved from a region's virgin frontier has
	// never been written by anybody — and the kernel guarantees every page of
	// a fresh region arrives zeroed. So calloc's memset is skipped entirely
	// for first-touch allocations, which is most of what a starting program
	// does. Recycled memory carries its predecessor's bytes (and this heap's
	// 0xA5 poison), so it gets the memset it deserves.
	//
	// Read WITHOUT the lock, deliberately: a LIVE block's DIRTY bit never
	// changes (only its PREV_FREE bit moves, under the lock, when a neighbour
	// changes state), and an aligned 64-bit load is atomic on x86-64 — so the
	// one bit this decision rests on is stable even while the word around it
	// isn't.
	heap_block_t *b = payload_block(p);
	bool dirty = (block_flags(b) & HEAP_DIRTY) != 0;

	// THE CLAIM, AUDITED. Skipping the memset rests entirely on HEAP_DIRTY
	// telling the truth, and a flag that silently lies hands a caller its
	// predecessor's bytes — the worst failure this allocator can have, because
	// it looks like the CALLER's bug. So under HEAPCHECK the claim is checked
	// against the memory itself: if a block calling itself virgin holds so
	// much as one non-zero byte, say so and zero it anyway. The caller
	// committed no crime here (this would be the allocator's own bug), so
	// this complains rather than kills.
	if (gCheckAlways && !dirty)
	{
		for (size_t i = 0; i < total; i++)
			if (((const uint8_t *)p)[i] != 0)
			{
				heap_complain("a block claiming to be untouched was not zero", p, i);
				dirty = true;
				break;
			}
	}

	if (dirty)
		os64_memset(p, 0, total);

	return p;
}

void *os64_calloc(size_t count, size_t size)
{
	return calloc_from(count, size, (uint64_t)(uintptr_t)__builtin_return_address(0));
}

void *os64_calloc_from(size_t count, size_t size, const void *caller)
{
	return calloc_from(count, size, (uint64_t)(uintptr_t)caller);
}

// ── realloc ─────────────────────────────────────────────────────────────────

static void *realloc_from(void *ptr, size_t size, uint64_t caller)
{
	if (ptr == NULL)
	{
		// realloc(NULL, n) IS malloc(n) — but the CALLER called realloc, and
		// public calls count as themselves (PR #26, rounds three through
		// six): the engine tallies calls_realloc directly, in one
		// transaction, success or failure.
		return heap_alloc(size, &gReport.calls_realloc, caller);
	}

	if (size == 0)
	{
		// And realloc(p, 0) is a free wearing realloc's coat — the release
		// engine counts it under realloc's own column the same way.
		heap_release(ptr, &gReport.calls_realloc);
		return NULL;
	}

	if (!gInited)
		os64_heap_init();

	heap_lock();
	report_begin();
	gReport.calls_realloc++;

	heap_region_t *r = NULL;
	heap_block_t *b = block_from_user_pointer(ptr, &r, &gReallocPointer);
	uint64_t old_size = block_size(b);
	uint64_t old_payload = old_size - sizeof(heap_block_t);
	uint64_t need = align_up((uint64_t)size + sizeof(heap_block_t), HEAP_ALIGN);

	if (need < HEAP_MIN_BLOCK)
		need = HEAP_MIN_BLOCK;

	// malloc's overflow guard, which this path was missing until review
	// (PR #26, Codex): a size near SIZE_MAX wraps the header addition to a
	// tiny `need`, and realloc(p, SIZE_MAX) then "succeeds" as a shrink —
	// handing back a non-NULL pointer for a request it did not honor, to a
	// caller about to write past everything. Refuse, original untouched.
	if (need < size)
	{
		report_end();
		heap_unlock();
		return NULL;
	}

	// A dedicated block already owns a whole region; if the request still
	// fits inside it, there is nothing to do at all.
	if ((block_flags(b) & HEAP_DEDICATED) && size <= old_payload)
	{
		report_end();
		heap_unlock();
		return ptr;
	}

	if (!(block_flags(b) & HEAP_DEDICATED))
	{
		if (need <= old_size)
		{
			// Shrink in place, returning the tail to the heap if it is big
			// enough to be a block of its own.
			uint64_t rest = old_size - need;

			if (rest >= HEAP_MIN_BLOCK)
			{
				block_set(b, need, block_flags(b));
				heap_block_t *tail = block_next(b);
				block_set(tail, rest, HEAP_DIRTY);

				// THE TAIL'S NEIGHBOUR MAY ALREADY BE FREE — because b was
				// LIVE, so nothing ever guaranteed the block above it wasn't.
				// (Every OTHER maker of free blocks gets that guarantee
				// structurally: a split parent came off the free list, so its
				// successor was in use by the coalescing invariant; free()
				// merges forward itself.) Skip this merge and the heap holds
				// two adjacent free blocks — legal to every tag check, but
				// first-fit refuses requests their sum could serve, free()'s
				// single forward merge only ever repairs half of it, and when
				// such a pool empties, the give-back check finds the survivors
				// unmerged and complains "region empty but its free space did
				// not merge" while keeping a region that should have gone
				// home. Found 2026-08-16 by exactly that complaint, ~30 times
				// per mallochavoc run.
				heap_block_t *succ = block_next(tail);
				if (block_size(succ) != 0 && !block_in_use(succ))
				{
					if (!block_canary_ok(succ))
						heap_die("the block above this one has a bad canary",
						         ptr, succ->canary, HEAP_EXIT_CANARIED);
					free_list_remove((heap_free_t *)succ);
					block_set(tail, rest + block_size(succ), HEAP_DIRTY);
				}
				// The caller's abandoned bytes get the same paint free() would
				// have given them — a use-after-shrink reads 0xA5, not stale
				// data that works by luck.
				block_poison(tail);
				block_write_footer(tail);

				heap_block_t *after = block_next(tail);
				after->size_flags |= HEAP_PREV_FREE;

				free_list_insert((heap_free_t *)tail);

				gReport.bytes_live -= (old_payload - (need - sizeof(heap_block_t)));
				gReport.live_by_class[heap_class_of(old_payload)]--;
				gReport.live_by_class[heap_class_of(need - sizeof(heap_block_t))]++;
			}
			report_end();
			heap_unlock();
			return ptr;
		}

		// Grow in place if the block above is free and big enough — one load
		// to find out, because the tags put its header exactly there. This is
		// the case a brk heap can only serve at the very top of the heap.
		heap_block_t *next = block_next(b);
		if (block_size(next) != 0 && !block_in_use(next)
		    && old_size + block_size(next) >= need)
		{
			// The one absorption path that skipped the canary (PR #26, round
			// eight): free() checks its merge partner, first-fit checks every
			// block it walks, the shrink path checks its tail's neighbour —
			// and this branch walked a stomped block's list links straight
			// into free_list_remove (an arbitrary write through corrupted
			// prev/next) and then ERASED the evidence with block_set. The
			// os32 silent-skip sin, wearing realloc's coat. Same crime, same
			// sentence as everywhere else.
			if (!block_canary_ok(next))
				heap_die("the block above this one has a bad canary", ptr,
				         next->canary, HEAP_EXIT_CANARIED);
			free_list_remove((heap_free_t *)next);
			// Absorbing a free neighbour means absorbing its poison and its
			// list links: whatever this block was, it is dirty now. (The free
			// list marks its own members, so this is belt to that braces —
			// but a block that swallows dirty memory and still calls itself
			// clean is a lie whether or not anything currently reads it.)
			block_set(b, old_size + block_size(next), block_flags(b) | HEAP_DIRTY);
			block_split(b, need, block_flags(b) & (HEAP_PREV_FREE | HEAP_DIRTY));

			uint64_t new_payload = block_size(b) - sizeof(heap_block_t);
			gReport.bytes_live += (new_payload - old_payload);
			gReport.live_by_class[heap_class_of(old_payload)]--;
			gReport.live_by_class[heap_class_of(new_payload)]++;
			if (gReport.bytes_live > gReport.high_water)
				gReport.high_water = gReport.bytes_live;

			report_end();
			heap_unlock();
			return ptr;
		}
	}

	report_end();
	heap_unlock();

	// The honest fallback: a new block, a copy, and the old one released —
	// both through the engines' INTERNAL door (counter = NULL): this realloc
	// already counted itself at entry, and its private alloc and release are
	// nobody's public calls. The un-counting shuffles this used to do (and
	// the reader-visible windows between them) retired with the reclassify
	// pattern (PR #26, round six).
	void *fresh = heap_alloc(size, NULL, caller);
	if (fresh == NULL)
		return NULL;    // the original is untouched — the caller still owns it

	uint64_t copy = (old_payload < size) ? old_payload : (uint64_t)size;
	os64_memcpy(fresh, ptr, (size_t)copy);
	heap_release(ptr, NULL);

	return fresh;
}

void *os64_realloc(void *ptr, size_t size)
{
	return realloc_from(ptr, size, (uint64_t)(uintptr_t)__builtin_return_address(0));
}

void *os64_realloc_from(void *ptr, size_t size, const void *caller)
{
	return realloc_from(ptr, size, (uint64_t)(uintptr_t)caller);
}
