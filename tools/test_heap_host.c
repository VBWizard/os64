// test_heap_host.c — HOST-side unit test for libos64's heap (heap.c).
//
// The allocator is pure computation over memory it gets from exactly three
// functions (os64_map, os64_unmap, os64_heap_publish) plus a handful of
// reporting calls — so it can be compiled with the host's gcc, given host
// memory to carve, and exercised in milliseconds. That matters more here than
// anywhere else in the tree: a boundary-tag allocator's interesting cases are
// SPLIT, MERGE-FORWARD, MERGE-BACKWARD, MERGE-BOTH and give-back, and finding
// out which one broke by rebooting a kernel is how weeks disappear.
//
// The deaths are testable too: the os64_exit stub longjmps back into the
// harness with the exit code, so "a double free kills the program with
// 0xF12EEBAD" is an assertion here rather than a hope.
//
// Build & run:
//   gcc -g -I userland/libos64/include -I abi/include
//       userland/libos64/heap.c userland/libos64/fmt.c userland/libos64/str.c
//       tools/test_heap_host.c -o /tmp/os64_heap_test    (one line)
//   /tmp/os64_heap_test
//
// (The real thing then gets proven in the OS by /bin/malloctest, which runs
// the same shapes at ring 3 on real regions from the real kernel.)

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <setjmp.h>
#include <stdbool.h>

#define OS64_HEAP_SOURCE   // the heap's own doors, the `_from` ones too (os64/mem.h)
#include "os64/heap.h"
#include "os64/mem.h"

// ── The stubs: os64's world, faked just enough ──────────────────────────────

#define FAKE_REGION_MAX 64
static struct { void *base; size_t len; } gFake[FAKE_REGION_MAX];
static int gFakeCount;
static int gMapCalls, gUnmapCalls;

void *os64_map(size_t len)
{
    // The kernel's contract, honoured: page-rounded and ZEROED.
    len = (len + 4095) & ~(size_t)4095;
    void *p = aligned_alloc(4096, len);
    if (p == NULL)
        return NULL;
    memset(p, 0, len);

    gFake[gFakeCount].base = p;
    gFake[gFakeCount].len = len;
    gFakeCount++;
    gMapCalls++;
    return p;
}

int64_t os64_unmap(void *base)
{
    for (int i = 0; i < gFakeCount; i++)
        if (gFake[i].base == base)
        {
            // Poison before release: anything still pointing in here should
            // read obvious garbage, exactly as the never-reused region VAs do
            // in the real OS.
            memset(base, 0xDD, gFake[i].len);
            free(base);
            gFake[i] = gFake[--gFakeCount];
            gUnmapCalls++;
            return 0;
        }
    fprintf(stderr, "STUB: unmap of an address that was never mapped: %p\n", base);
    exit(2);
}

static const os64_heap_report_t *gReport;
int64_t os64_heap_publish(const os64_heap_report_t *report)
{
    gReport = report;
    return 0;
}

static char gDiagnostic[512];
static size_t gDiagnosticLength;

long os64_write(int handle, const void *buf, size_t len)
{
    if (handle == 2) {
        size_t count = len;
        if (count > sizeof(gDiagnostic) - 1 - gDiagnosticLength)
            count = sizeof(gDiagnostic) - 1 - gDiagnosticLength;
        memcpy(gDiagnostic + gDiagnosticLength, buf, count);
        gDiagnosticLength += count;
        gDiagnostic[gDiagnosticLength] = '\0';
    }
    fwrite(buf, 1, len, stdout);
    return (long)len;
}

void os64_serial_log(const char *s) { (void)s; }
void os64_yield(void) { }
// Straight through to the host's environment, so `HEAPCHECK=1 ./os64_heap_test`
// exercises the verify-every-call mode exactly as `export HEAPCHECK=1` does
// inside the OS.
const char *os64_getenv(const char *key) { return getenv(key); }

// The death hook: heap_die calls os64_exit, and the harness catches it.
static jmp_buf gDeathLanding;
static int gExpectingDeath;
static int32_t gDeathCode;

void os64_exit(int32_t code)
{
    if (gExpectingDeath)
    {
        gDeathCode = code;
        longjmp(gDeathLanding, 1);
    }
    fprintf(stderr, "UNEXPECTED os64_exit(0x%X)\n", (unsigned)code);
    exit(3);
}

// ── Test scaffolding ────────────────────────────────────────────────────────

static int gFailures, gChecks;

#define CHECK(cond, ...) do {                                   \
        gChecks++;                                              \
        if (!(cond)) {                                          \
            gFailures++;                                        \
            printf("  FAIL %s:%d: ", __func__, __LINE__);       \
            printf(__VA_ARGS__);                                \
            printf("\n");                                       \
        }                                                       \
    } while (0)

// Run `body` expecting the heap to kill the program with `code`.
#define EXPECT_DEATH(code, body) do {                                   \
        gChecks++;                                                      \
        gExpectingDeath = 1;                                            \
        gDeathCode = 0;                                                 \
        gDiagnosticLength = 0;                                         \
        gDiagnostic[0] = '\0';                                        \
        if (setjmp(gDeathLanding) == 0) {                               \
            body;                                                       \
            gFailures++;                                                \
            printf("  FAIL %s:%d: expected death 0x%X, survived\n",     \
                   __func__, __LINE__, (unsigned)(code));               \
        } else if ((uint32_t)gDeathCode != (uint32_t)(code)) {          \
            gFailures++;                                                \
            printf("  FAIL %s:%d: died 0x%X, expected 0x%X\n",          \
                   __func__, __LINE__, (unsigned)gDeathCode,            \
                   (unsigned)(code));                                   \
        }                                                               \
        gExpectingDeath = 0;                                            \
    } while (0)

// THE FRONTIER TAG. Runs first, on a virgin heap, so both blocks below are
// carved straight off a pool's frontier — the path that used to guess its
// PREV_FREE bit by reading the 8 bytes underneath it. In an IN-USE block
// those bytes are the program's data, so a program whose last word spells a
// plausible block size could hand itself a boundary tag that lies. Here the
// data spells 64 on purpose. (Found on the real OS by malloctest's churn
// mode, minutes after the 20,000-round soak below had passed clean.)
static void t_frontier_tag(void)
{
    uint64_t *first = os64_malloc(64);
    CHECK(first != NULL, "malloc returned NULL");
    for (int i = 0; i < 8; i++)
        first[i] = 64;                      // every word a plausible footer

    uint8_t *second = os64_malloc(64);
    CHECK(second != NULL, "malloc returned NULL");
    CHECK((uint8_t *)first + 80 == second,
          "expected the second block carved directly above the first");

    CHECK(os64_heap_verify() == 0, "a lying tag survived the carve");

    // The free that used to walk backwards into live data.
    os64_free(second);
    for (int i = 0; i < 8; i++)
        CHECK(first[i] == 64, "word %d of the live block was eaten by a merge", i);

    CHECK(os64_heap_verify() == 0, "heap does not verify after the free");
    os64_free(first);
}

static void t_basics(void)
{
    os64_heap_init();
    CHECK(gReport != NULL, "the report was never published");
    CHECK(gReport->magic == OS64_HEAP_REPORT_MAGIC, "report magic wrong");
    CHECK(gReport->version == OS64_HEAP_REPORT_VERSION, "report version wrong");
    CHECK((gReport->generation & 1) == 0, "generation left odd (torn)");

    void *a = os64_malloc(1);
    void *b = os64_malloc(100);
    void *c = os64_malloc(1000);
    CHECK(a && b && c, "malloc returned NULL for a small request");
    CHECK(((uintptr_t)a % 16) == 0 && ((uintptr_t)b % 16) == 0
          && ((uintptr_t)c % 16) == 0, "payload not 16-byte aligned");
    CHECK(a != b && b != c, "malloc handed out the same block twice");

    memset(a, 0x11, 1);
    memset(b, 0x22, 100);
    memset(c, 0x33, 1000);

    CHECK(gReport->blocks_live == 3, "blocks_live = %lu, want 3",
          (unsigned long)gReport->blocks_live);
    CHECK(os64_heap_verify() == 0, "heap does not verify after three mallocs");

    // The in-process copy (MEMORY_CENSUS.md): the same figures the kernel
    // renders, never torn, and keeping the report's own identity.
    os64_heap_report_t copy;
    os64_heap_report_copy(&copy);
    CHECK(copy.magic == OS64_HEAP_REPORT_MAGIC && (copy.generation & 1) == 0,
          "the copy is a report, at an even generation");
    CHECK(copy.blocks_live == 3 && copy.bytes_live == gReport->bytes_live,
          "the copy's live figures are the report's (%lu blocks)", (unsigned long)copy.blocks_live);
    CHECK(copy.bytes_mapped == copy.bytes_live + copy.bytes_free + copy.bytes_overhead + copy.bytes_virgin,
          "the copy keeps the audit identity");
    os64_heap_report_copy(NULL);

    os64_free(a); os64_free(b); os64_free(c);
    CHECK(gReport->blocks_live == 0, "blocks_live = %lu after freeing all",
          (unsigned long)gReport->blocks_live);
    CHECK(gReport->bytes_live == 0, "bytes_live = %lu after freeing all",
          (unsigned long)gReport->bytes_live);
    CHECK(os64_heap_verify() == 0, "heap does not verify after the frees");

    // malloc(0) is a real block, and freeing it is not a special case.
    void *z = os64_malloc(0);
    CHECK(z != NULL, "malloc(0) returned NULL");
    os64_free(z);
    os64_free(NULL);                 // must be a no-op, not a crime
}

static void t_recycle_and_coalesce(void)
{
    // Three neighbours; free the outer two, then the middle one, and the
    // whole span must come back as ONE block — the merge-both case, which is
    // the one os32's allocator never had.
    void *a = os64_malloc(200);
    void *b = os64_malloc(200);
    void *c = os64_malloc(200);
    void *guard = os64_malloc(200);   // keeps the trio away from the frontier
    CHECK(a && b && c && guard, "setup allocation failed");

    uint64_t free_before = gReport->bytes_free;
    os64_free(a);
    os64_free(c);
    CHECK(gReport->blocks_free >= 2, "two frees did not produce two free blocks");

    os64_free(b);
    CHECK(os64_heap_verify() == 0, "heap does not verify after merge-both");

    // The merged block must be big enough to serve all three at once, which
    // proves they actually joined rather than merely being adjacent.
    void *big = os64_malloc(600);
    CHECK(big == a, "the merged block was not reused for the combined request");
    os64_free(big);
    os64_free(guard);
    (void)free_before;

    // Exact recycling: free then re-malloc the same size gets the same block.
    void *p1 = os64_malloc(128);
    os64_free(p1);
    void *p2 = os64_malloc(128);
    CHECK(p1 == p2, "a freed block was not reused for an identical request");
    os64_free(p2);
}

static void t_calloc(void)
{
    // Fresh from the frontier: the pages are kernel-zeroed and nobody has
    // written to them, so calloc must return zeroes without a memset.
    uint8_t *p = os64_calloc(64, 4);
    CHECK(p != NULL, "calloc returned NULL");
    int nonzero = 0;
    for (int i = 0; i < 64 * 4; i++)
        if (p[i] != 0)
            nonzero++;
    CHECK(nonzero == 0, "calloc of fresh memory returned %d non-zero bytes", nonzero);

    memset(p, 0xEE, 64 * 4);
    os64_free(p);

    // Recycled: the block now holds poison, so calloc has to zero it.
    uint8_t *q = os64_calloc(64, 4);
    CHECK(q == p, "expected the recycled block");
    nonzero = 0;
    for (int i = 0; i < 64 * 4; i++)
        if (q[i] != 0)
            nonzero++;
    CHECK(nonzero == 0, "calloc of recycled memory returned %d non-zero bytes", nonzero);
    os64_free(q);

    // PR #26 round three: FAILED calls must count, and count as THEMSELVES —
    // malloc and realloc tally their failures, so calloc's refusals must not
    // vanish (overflow path) or masquerade as malloc calls (internal-malloc
    // failure path). Realloc's fallback had the sibling disease: its failed
    // internal malloc leaked into the public malloc column.
    {
        uint64_t cc = gReport->calls_calloc;
        uint64_t cm = gReport->calls_malloc;
        uint64_t cr = gReport->calls_realloc;

        // PR #26 round four: malloc's own overflow refusal was the last
        // uncounted exit — found by the reviewer applying round three's
        // commit message to round three's blind spot.
        CHECK(os64_malloc(SIZE_MAX) == NULL, "malloc(SIZE_MAX) was not refused");
        CHECK(gReport->calls_malloc == cm + 1,
              "the overflow-refused malloc did not count (%lu, want %lu)",
              (unsigned long)gReport->calls_malloc, (unsigned long)(cm + 1));
        cm = gReport->calls_malloc;   // rebase for the calloc checks below

        CHECK(os64_calloc((size_t)-1 / 2, 4) == NULL, "calloc overflow not refused");
        CHECK(os64_calloc(1, SIZE_MAX - 5000) == NULL, "calloc of a huge size not refused");
        CHECK(gReport->calls_calloc == cc + 2,
              "failed callocs did not count as callocs (%lu, want %lu)",
              (unsigned long)gReport->calls_calloc, (unsigned long)(cc + 2));
        CHECK(gReport->calls_malloc == cm,
              "a failed calloc leaked into the malloc column (%lu, want %lu)",
              (unsigned long)gReport->calls_malloc, (unsigned long)cm);

        char *rk = os64_malloc(64);            // cm+1, legitimately
        CHECK(rk != NULL, "setup allocation failed");
        CHECK(os64_realloc(rk, SIZE_MAX - 5000) == NULL,
              "realloc's failing fallback was not refused");
        CHECK(gReport->calls_realloc == cr + 1,
              "the failed realloc did not count as a realloc");
        CHECK(gReport->calls_malloc == cm + 1,
              "a failed realloc fallback leaked into the malloc column (%lu, want %lu)",
              (unsigned long)gReport->calls_malloc, (unsigned long)(cm + 1));
        os64_free(rk);

        // PR #26 round five: the realloc EDGES count as realloc too —
        // realloc(NULL,n) is malloc in realloc's coat, realloc(p,0) is free
        // in the same coat, and both were walking straight past the tally.
        cr = gReport->calls_realloc;
        cm = gReport->calls_malloc;
        uint64_t cf = gReport->calls_free;
        void *edge = os64_realloc(NULL, 32);
        CHECK(edge != NULL, "realloc(NULL, 32) failed");
        CHECK(gReport->calls_realloc == cr + 1 && gReport->calls_malloc == cm,
              "realloc(NULL,n) did not count as exactly one realloc");
        CHECK(os64_realloc(edge, 0) == NULL, "realloc(p, 0) should free and return NULL");
        CHECK(gReport->calls_realloc == cr + 2 && gReport->calls_free == cf,
              "realloc(p,0) did not count as exactly one realloc");
    }
}

// CALLOC MUST NEVER HAND BACK A PREDECESSOR'S BYTES — the regression for the
// bug Chris's own malloc test found, hours after the heap shipped.
//
// The recipe needs a CLEAN block (carved from virgin frontier, never freed)
// that grows in place over a freed neighbour and then splits: the leftover
// used to inherit the parent's "clean" flag while its memory came from the
// poisoned neighbour, and the next calloc trusted the flag. The free list is
// drained first so the two blocks below really are virgin carvings wherever
// this test runs in the suite.
static void t_calloc_never_leaks_predecessor(void)
{
    void *drain[64];
    int drained = 0;

    while (gReport->blocks_free > 0 && drained < 64)
    {
        size_t take = (size_t)gReport->largest_free;
        drain[drained] = os64_malloc(take);
        if (drain[drained] == NULL)
            break;
        drained++;
    }
    CHECK(gReport->blocks_free == 0, "could not drain the free list (%lu left)",
          (unsigned long)gReport->blocks_free);

    char *a = os64_malloc(100);      // virgin carve: CLEAN, never freed
    char *b = os64_malloc(1000);     // virgin carve: CLEAN
    CHECK(a && b, "setup allocation failed");
    memset(a, 0x11, 100);
    memset(b, 0x22, 1000);
    os64_free(b);                    // now free, poisoned 0xA5

    a = os64_realloc(a, 300);        // absorbs b, splits — who owns the tail?
    CHECK(a != NULL, "realloc failed");

    uint8_t *c = os64_calloc(1, 400);   // lands in that leftover
    CHECK(c != NULL, "calloc failed");
    int nonzero = 0;
    for (int i = 0; i < 400; i++)
        if (c[i] != 0)
            nonzero++;
    CHECK(nonzero == 0, "calloc returned %d bytes of somebody else's data", nonzero);

    os64_free(c);
    os64_free(a);
    while (drained > 0)
        os64_free(drain[--drained]);
}

static void t_poison(void)
{
    uint8_t *p = os64_malloc(256);
    memset(p, 0x77, 256);
    os64_free(p);

    // The body — past the two list links the allocator reuses — must now
    // read as poison. This is the tripwire that turns a use-after-free from
    // "worked by luck" into "obviously wrong data".
    int poisoned = 0;
    for (int i = 16; i < 200; i++)
        if (p[i] == 0xA5)
            poisoned++;
    CHECK(poisoned == 200 - 16, "freed body not poisoned (%d of %d bytes)",
          poisoned, 200 - 16);
}

static void t_realloc(void)
{
    char *p = os64_malloc(100);
    memset(p, 'A', 100);

    // Grow in place: the block above is free (nothing else has been allocated
    // since), so the tags let it absorb without a copy.
    char *g = os64_realloc(p, 200);
    CHECK(g == p, "realloc did not grow in place when it could");
    int intact = 1;
    for (int i = 0; i < 100; i++)
        if (g[i] != 'A')
            intact = 0;
    CHECK(intact, "realloc lost the original bytes while growing");

    // Shrink always happens in place.
    char *s = os64_realloc(g, 48);
    CHECK(s == g, "realloc moved the block while shrinking");

    // Forced copy: block the successor first, then ask for far more.
    char *blocker = os64_malloc(64);
    char *moved = os64_realloc(s, 4096);
    CHECK(moved != NULL, "realloc copy path returned NULL");
    intact = 1;
    for (int i = 0; i < 48; i++)
        if (moved[i] != 'A')
            intact = 0;
    CHECK(intact, "realloc copy path lost the original bytes");

    void *from_null = os64_realloc(NULL, 32);
    CHECK(from_null != NULL, "realloc(NULL, n) should malloc");

    // Overflow: a size that wraps the header addition must be REFUSED, not
    // quietly served (PR #26, Codex's catch): realloc(p, SIZE_MAX) wrapped
    // to need=48 and "succeeded" as an in-place shrink — a non-NULL answer
    // to a request the heap did not honor.
    char *keep = os64_malloc(64);
    memset(keep, 'K', 64);
    CHECK(os64_realloc(keep, SIZE_MAX) == NULL, "realloc(p, SIZE_MAX) was not refused");
    CHECK(keep[0] == 'K' && keep[63] == 'K', "a refused realloc damaged the original");
    os64_free(keep);

    CHECK(os64_realloc(moved, 0) == NULL, "realloc(p, 0) should free and return NULL");
    os64_free(from_null);
    os64_free(blocker);
    CHECK(os64_heap_verify() == 0, "heap does not verify after the realloc battery");
}

// SHRINK MUST COALESCE ITS TAIL — the regression for the bug mallochavoc's
// give-back complaints exposed (2026-08-16, ~30 "region empty but its free
// space did not merge" lines per run). realloc's shrink is the ONE maker of
// free blocks whose successor's state is not structurally guaranteed: the
// shrinking block was LIVE, so the block above it may be free, and the first
// version inserted the tail right against it. Two adjacent free blocks pass
// every tag check — honest sizes, honest canaries, consistent bits — which is
// also why the verifier grew an adjacent-free tripwire in the same fix. This
// test fails against the old code twice over: the verifier now names the
// crime, and the combined-request malloc lands elsewhere.
static void t_shrink_coalesce(void)
{
    // A live block with a FREE successor: a, b, guard — then free b.
    char *a = os64_malloc(4096);
    char *b = os64_malloc(256);
    char *guard = os64_malloc(64);       // keeps b away from the frontier
    CHECK(a && b && guard, "setup allocation failed");
    os64_free(b);

    uint64_t free_blocks_before = gReport->blocks_free;

    // Shrink a in place: the tail lands directly against free b and must
    // absorb it — one free block afterwards, not two.
    char *s = os64_realloc(a, 64);
    CHECK(s == a, "realloc moved the block while shrinking");
    CHECK(gReport->blocks_free == free_blocks_before,
          "shrink left %lu free blocks, want %lu (tail did not absorb its free neighbour)",
          (unsigned long)gReport->blocks_free, (unsigned long)free_blocks_before);
    CHECK(os64_heap_verify() == 0, "adjacent free blocks after a shrink");

    // The abandoned bytes read as poison, exactly as free() would have left
    // them — a use-after-shrink must not find its old data intact.
    int poisoned = 1;
    for (int i = 96; i < 200; i++)          // past the tail's header and links
        if ((uint8_t)a[i] != 0xA5)
            poisoned = 0;
    CHECK(poisoned, "the shrink's tail was not poisoned");

    // And the merged block serves a request neither piece could alone:
    // a's old span (4112) minus its kept 80 plus b's 272 = 4304 bytes of
    // block. The payload lands just past the kept block's header+payload.
    char *big = os64_malloc(4200);
    CHECK(big == a + 80, "the merged tail was not reused for the combined request");

    os64_free(big);
    os64_free(guard);
    os64_free(a);
    CHECK(os64_heap_verify() == 0, "heap does not verify after the cleanup");
}

static void t_big_and_giveback(void)
{
    uint64_t regions_before = gReport->regions;
    uint64_t unmaps_before  = gReport->calls_unmap;

    // PR #26 round two: sizes that survive malloc's size+header guard but
    // wrap the DEDICATED-REGION addition must be refused, not served one
    // page for a request of nearly 2^64. And realloc's fallback rides
    // malloc, so it must refuse the same sizes with the original intact.
    CHECK(os64_malloc(SIZE_MAX - 31) == NULL, "malloc(SIZE_MAX-31) was not refused");
    CHECK(os64_malloc(SIZE_MAX - 64) == NULL, "malloc(SIZE_MAX-64) was not refused");
    CHECK(os64_malloc(SIZE_MAX - 5000) == NULL, "malloc(SIZE_MAX-5000) was not refused");
    {
        char *keep = os64_malloc(64);
        memset(keep, 'K', 64);
        CHECK(os64_realloc(keep, SIZE_MAX - 31) == NULL,
              "realloc(p, SIZE_MAX-31) was not refused");
        CHECK(keep[0] == 'K' && keep[63] == 'K',
              "a refused realloc damaged the original");
        os64_free(keep);
    }

    // At or above the threshold: its own region, and its free is one unmap.
    void *big = os64_malloc(256 * 1024);
    CHECK(big != NULL, "big malloc returned NULL");
    CHECK(gReport->region_dedicated == 1, "big allocation did not get its own region");
    CHECK(gReport->regions == regions_before + 1, "region count did not grow");
    memset(big, 0x5A, 256 * 1024);

    os64_free(big);
    CHECK(gReport->region_dedicated == 0, "dedicated region survived its free");
    CHECK(gReport->calls_unmap == unmaps_before + 1,
          "freeing a big block did not give the region back");
    CHECK(gReport->regions == regions_before, "region count did not return");

    // Force a SECOND pool by exhausting the first, then empty it: the extra
    // pool must go home to the kernel. (The primordial pool is kept on
    // purpose — see HEAP_REGION_KEEP.)
    enum { N = 40 };
    void *chunk[N];
    for (int i = 0; i < N; i++)
    {
        chunk[i] = os64_malloc(64 * 1024);   // just under the big threshold
        CHECK(chunk[i] != NULL, "pool-filling allocation %d failed", i);
    }
    CHECK(gReport->region_pools >= 2, "40 x 64KB did not force a second pool");

    uint64_t pools_peak = gReport->region_pools;
    for (int i = 0; i < N; i++)
        os64_free(chunk[i]);

    CHECK(gReport->region_pools < pools_peak,
          "no pool was given back after everything in it was freed");
    CHECK(gReport->region_pools >= 1, "the primordial pool was given away");
    CHECK(os64_heap_verify() == 0, "heap does not verify after the give-back");
}

static void t_malloc_size(void)
{
    CHECK(os64_malloc_size(NULL) == 0, "NULL size is not zero");
    const size_t requests[] = {0, 1, 31, 32, 300, 5000, 128 * 1024};
    for (size_t i = 0; i < sizeof(requests) / sizeof(requests[0]); i++) {
        uint64_t live = gReport->bytes_live;
        void *p = os64_malloc(requests[i]);
        CHECK(p != NULL, "size-query allocation failed");
        if (!p) continue;
        os64_heap_report_t before = *gReport;
        size_t capacity = os64_malloc_size(p);
        CHECK(capacity >= requests[i] && capacity > 0, "capacity underreports request");
        CHECK(capacity == gReport->bytes_live - live, "query disagrees with heap accounting");
        CHECK(memcmp(&before, gReport, sizeof(before)) == 0, "query changed heap report");
        memset(p, 0x5A, capacity);
        CHECK(os64_realloc(p, SIZE_MAX) == NULL, "oversized realloc succeeded");
        CHECK(os64_malloc_size(p) == capacity, "failed realloc changed capacity");
        CHECK(((unsigned char *)p)[capacity - 1] == 0x5A, "query capacity exceeds writable payload");
        os64_free(p);
    }
    void *p = os64_calloc(1, 512);
    CHECK(p != NULL && os64_malloc_size(p) >= 512, "calloc size missing");
    p = os64_realloc(p, 4096);
    CHECK(p != NULL && os64_malloc_size(p) >= 4096, "grown size missing");
    p = os64_realloc(p, 64);
    CHECK(p != NULL && os64_malloc_size(p) >= 64, "shrunk size missing");
    os64_free(p);
}

static void t_crimes(void)
{
    // Double free: named as such, and fatal.
    void *p = os64_malloc(64);
    os64_free(p);
    EXPECT_DEATH(0xF12EEBAD, os64_free(p));
    CHECK(strstr(gDiagnostic, "free of a block that is already free (double free)") != NULL,
          "double free was not named: %s", gDiagnostic);
    EXPECT_DEATH(0xF12EEBAD, (void)os64_realloc(p, 128));
    CHECK(strstr(gDiagnostic, "realloc of a freed block (use after free)") != NULL,
          "freed realloc was not named: %s", gDiagnostic);
    EXPECT_DEATH(0xF12EEBAD, (void)os64_malloc_size(p));
    CHECK(strstr(gDiagnostic, "size query on a freed block (use after free)") != NULL,
          "freed size query was not named: %s", gDiagnostic);

    // A pointer this heap never handed out.
    int stack_object = 0;
    EXPECT_DEATH(0xF12EEBAD, os64_free(&stack_object));
    CHECK(strstr(gDiagnostic, "free of a pointer this heap never handed out") != NULL,
          "wild free was not named: %s", gDiagnostic);
    EXPECT_DEATH(0xF12EEBAD, (void)os64_realloc(&stack_object, 128));
    CHECK(strstr(gDiagnostic, "realloc of a pointer this heap never handed out") != NULL,
          "wild realloc was not named: %s", gDiagnostic);
    EXPECT_DEATH(0xF12EEBAD, (void)os64_malloc_size(&stack_object));
    CHECK(strstr(gDiagnostic, "size query on a pointer this heap never handed out") != NULL,
          "wild size query was not named: %s", gDiagnostic);

    // Misaligned: inside a region, but not on a payload boundary.
    void *q = os64_malloc(64);
    EXPECT_DEATH(0xF12EEBAD, os64_free((char *)q + 1));
    CHECK(strstr(gDiagnostic, "free of a misaligned pointer") != NULL,
          "misaligned free was not named: %s", gDiagnostic);
    EXPECT_DEATH(0xF12EEBAD, (void)os64_realloc((char *)q + 1, 128));
    CHECK(strstr(gDiagnostic, "realloc of a misaligned pointer") != NULL,
          "misaligned realloc was not named: %s", gDiagnostic);
    EXPECT_DEATH(0xF12EEBAD, (void)os64_malloc_size((char *)q + 1));
    CHECK(strstr(gDiagnostic, "size query on a misaligned pointer") != NULL,
          "misaligned size query was not named: %s", gDiagnostic);
    os64_free(q);

    // The stomp: run off the end of one block into the next block's header,
    // then free the overflower. The canary is address- and size-tied, so the
    // clobbered header cannot possibly validate.
    char *a = os64_malloc(64);
    char *b = os64_malloc(64);
    CHECK(b > a, "expected b above a");
    memset(a, 0xCC, 64 + 32);            // 32 bytes past the end: into b's header
    EXPECT_DEATH(0xCA9A12ED, os64_free(a));
    (void)b;

    // Round nine's crime: flip ONLY the dedicated bit. The canary is
    // role-tied now, so a forged HEAP_DEDICATED — which once sent free()
    // down the dedicated branch and unmapped the whole POOL out from under
    // every live neighbour — fails authentication like any other stomp.
    {
        char *solo = os64_malloc(64);
        ((uint64_t *)(solo - 16))[0] ^= 0x8;   // the one-bit forgery
        EXPECT_DEATH(0xCA9A12ED, os64_free(solo));
    }

    // Round eight's crime, deliberately LAST among the mallocs: realloc's
    // grow-in-place absorbing a STOMPED free neighbour — the one absorption
    // path that skipped the canary and would have walked corrupted list
    // links into free_list_remove. The stomped block stays ON the free list
    // after the death (the longjmp exits before removal), poisoning every
    // later malloc's first-fit walk — which is why no allocation may follow.
    {
        char *g1 = os64_malloc(64);
        char *g2 = os64_malloc(64);
        CHECK(g2 == g1 + 80, "expected g2 carved directly above g1");
        os64_free(g2);                 // a free neighbour, ripe for absorption
        memset(g1 + 64, 0xCC, 16);     // overrun g1: g2's header is now garbage
        EXPECT_DEATH(0xCA9A12ED, os64_realloc(g1, 96));
    }

    // NOTE for whoever reads this output: the complaints printed by this
    // function are the POINT, and so is the "books do not balance" line from
    // the verify below. Each EXPECT_DEATH longjmps out of the middle of a
    // free(), skipping the accounting that would have finished it — in a real
    // process the program is simply gone at that instant, so nobody is left
    // to disagree with the numbers. In here, the auditor is.
    //
    // The heap is now genuinely corrupt — which makes this the only moment
    // the VERIFIER can be tested against the disease it exists to diagnose.
    // It must REPORT, not crash: a clobbered header's size field is a wild
    // number, and stepping by it walks off the region. (It did, the first
    // time HEAPCHECK=1 ran over this very test.)
    CHECK(os64_heap_verify() > 0, "the verifier found nothing wrong with a stomped heap");
}

// The test that actually finds allocator bugs: thousands of allocations and
// frees in an unpredictable order, every block stamped with a pattern derived
// from its own identity and checked on the way out. A split that hands back
// overlapping memory, a merge that swallows a live neighbour, or a footer
// written one word wide all show up here as a stamp that doesn't match —
// long before they would show up in the OS as a mystery.
// os64_malloc_aligned: every power of two it promises, sizes around the
// minimum block, a page and the dedicated threshold, the refusals, and the
// rule that matters most: the block is ORDINARY, so free, realloc and
// malloc_size take it, and the books come back exactly where they were.
static void t_aligned(void)
{
    static const size_t bad[] = { 0, 1, 8, 24, 3, 48, 8192, 1u << 20 };
    uint64_t refused0 = gReport->calls_malloc;
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
        CHECK(os64_malloc_aligned(100, bad[i]) == NULL, "alignment %zu accepted", bad[i]);
    CHECK(gReport->calls_malloc - refused0 == sizeof(bad) / sizeof(bad[0]),
          "refusals are calls too: %lu counted for %zu",
          (unsigned long)(gReport->calls_malloc - refused0), sizeof(bad) / sizeof(bad[0]));

    uint64_t live0 = gReport->blocks_live, bytes0 = gReport->bytes_live;
    uint64_t calls0 = gReport->calls_malloc;

    static const size_t sizes[] = { 0, 1, 31, 32, 33, 47, 48, 100, 1000, 4095, 4096, 4097,
                                    70000, 131071 - 16, 131071 };
    enum { N = 9 * (sizeof(sizes) / sizeof(sizes[0])) };
    static struct { uint8_t *p; size_t len; uint8_t stamp; } blk[N];
    int n = 0;
    for (size_t a = 16; a <= 4096; a *= 2)
        for (size_t s = 0; s < sizeof(sizes) / sizeof(sizes[0]); s++)
        {
            uint8_t *p = os64_malloc_aligned(sizes[s], a);
            CHECK(p != NULL, "malloc_aligned(%zu, %zu) returned NULL", sizes[s], a);
            if (p == NULL)
                continue;
            CHECK(((uintptr_t)p & (a - 1)) == 0, "malloc_aligned(%zu, %zu) = %p, not aligned",
                  sizes[s], a, (void *)p);
            CHECK(os64_malloc_size(p) >= sizes[s], "malloc_aligned(%zu, %zu) holds only %zu",
                  sizes[s], a, os64_malloc_size(p));
            blk[n].p = p;
            blk[n].len = sizes[s];
            blk[n].stamp = (uint8_t)(0x40 + n);
            memset(p, blk[n].stamp, sizes[s]);
            n++;
            CHECK(os64_heap_verify() == 0, "heap does not verify after malloc_aligned(%zu, %zu)",
                  sizes[s], a);
        }
    CHECK(gReport->calls_malloc - calls0 == (uint64_t)n, "%lu mallocs counted for %d calls",
          (unsigned long)(gReport->calls_malloc - calls0), n);

    // Free every other block first, so the rest are freed beside free
    // neighbours (both merges), and check every stamp on the way.
    for (int pass = 0; pass < 2; pass++)
        for (int i = pass; i < n; i += 2)
        {
            int bad_bytes = 0;
            for (size_t k = 0; k < blk[i].len; k++)
                if (blk[i].p[k] != blk[i].stamp)
                    bad_bytes++;
            CHECK(bad_bytes == 0, "block %d lost %d bytes to a neighbour", i, bad_bytes);
            os64_free(blk[i].p);
            CHECK(os64_heap_verify() == 0, "heap does not verify after freeing block %d", i);
        }
    CHECK(gReport->blocks_live == live0 && gReport->bytes_live == bytes0,
          "the books moved: %lu blocks / %lu bytes live, were %lu / %lu",
          (unsigned long)gReport->blocks_live, (unsigned long)gReport->bytes_live,
          (unsigned long)live0, (unsigned long)bytes0);

    // The dedicated threshold: up to 64 is the region's own layout, above
    // it is refused, never offset.
    for (size_t a = 16; a <= 4096; a *= 2)
    {
        uint8_t *p = os64_malloc_aligned(200 * 1024, a);
        if (a <= 64)
        {
            CHECK(p != NULL && ((uintptr_t)p & 63) == 0, "big block at %zu: %p", a, (void *)p);
            if (p != NULL)
            {
                memset(p, 0x5A, 200 * 1024);
                os64_free(p);
            }
        }
        else
            CHECK(p == NULL, "a big block with alignment %zu was not refused", a);
    }

    // realloc of an aligned block: content kept both ways, 16-aligned after.
    uint8_t *r = os64_malloc_aligned(300, 256);
    CHECK(r != NULL && ((uintptr_t)r & 255) == 0, "malloc_aligned(300, 256) = %p", (void *)r);
    for (int k = 0; k < 300; k++)
        r[k] = (uint8_t)k;
    r = os64_realloc(r, 5000);
    CHECK(r != NULL && ((uintptr_t)r & 15) == 0, "grown realloc = %p", (void *)r);
    int lost = 0;
    for (int k = 0; k < 300; k++)
        lost += r[k] != (uint8_t)k;
    CHECK(lost == 0, "realloc grow lost %d bytes", lost);
    r = os64_realloc(r, 40);
    lost = 0;
    for (int k = 0; k < 40; k++)
        lost += r[k] != (uint8_t)k;
    CHECK(lost == 0, "realloc shrink lost %d bytes", lost);
    os64_free(r);

    CHECK(os64_heap_verify() == 0, "heap does not verify after the aligned tests");
    CHECK(gReport->blocks_live == live0 && gReport->bytes_live == bytes0,
          "the aligned tests left %lu blocks live, were %lu",
          (unsigned long)gReport->blocks_live, (unsigned long)live0);
}

// The soak again, with aligned blocks and reallocs mixed in, so every one of
// their neighbours' shapes meets every other.
static void t_aligned_soak(void)
{
    enum { SLOTS = 192, ROUNDS = 30000 };
    static struct { uint8_t *p; size_t len; uint8_t stamp; } slot[SLOTS];
    uint32_t rng = 0xA11C0DE5;

    for (int round = 0; round < ROUNDS; round++)
    {
        rng = rng * 1664525u + 1013904223u;
        int i = (int)((rng >> 8) % SLOTS);

        if (slot[i].p != NULL)
        {
            int bad = 0;
            for (size_t k = 0; k < slot[i].len; k++)
                bad += slot[i].p[k] != slot[i].stamp;
            if (bad)
            {
                CHECK(0, "round %d: block %d (%zu bytes) had %d stomped bytes",
                      round, i, slot[i].len, bad);
                return;
            }
            rng = rng * 1664525u + 1013904223u;
            if ((rng >> 8) % 4 == 0)
            {
                size_t len = (size_t)(1 + (rng >> 12) % 3000);
                uint8_t *q = os64_realloc(slot[i].p, len);
                CHECK(q != NULL, "round %d: realloc(%zu) returned NULL", round, len);
                if (q == NULL)
                    return;
                slot[i].p = q;
                slot[i].len = len;
                memset(q, slot[i].stamp, len);
            }
            else
            {
                os64_free(slot[i].p);
                slot[i].p = NULL;
            }
            continue;
        }

        rng = rng * 1664525u + 1013904223u;
        size_t len = ((rng >> 8) % 120 == 0) ? (size_t)(140 * 1024 + (rng % 8192))
                                             : (size_t)(1 + (rng >> 4) % 2000);
        size_t a = (size_t)16 << ((rng >> 20) % 9);          // 16 .. 4096
        if (len >= 128 * 1024 && a > 64)
            a = 64;
        if (!((rng >> 28) & 1))
            a = 16;                      // plain malloc's promise
        uint8_t *p = a > 16 ? os64_malloc_aligned(len, a) : os64_malloc(len);
        if (p == NULL || ((uintptr_t)p & (a - 1)) != 0)
        {
            CHECK(0, "round %d: allocation of %zu at %zu gave %p", round, len, a, (void *)p);
            return;
        }
        slot[i].p = p;
        slot[i].len = len;
        slot[i].stamp = (uint8_t)(i ^ round ^ 0x5C);
        memset(p, slot[i].stamp, len);

        if ((round % 1500) == 0)
            CHECK(os64_heap_verify() == 0, "round %d: heap does not verify", round);
    }

    for (int i = 0; i < SLOTS; i++)
        if (slot[i].p != NULL)
            os64_free(slot[i].p);

    CHECK(os64_heap_verify() == 0, "heap does not verify after the aligned soak");
    CHECK(gReport->blocks_live == 0 && gReport->bytes_live == 0,
          "aligned soak left %lu blocks / %lu bytes live",
          (unsigned long)gReport->blocks_live, (unsigned long)gReport->bytes_live);
    CHECK(gReport->regions == 1, "aligned soak left %lu regions mapped, want 1",
          (unsigned long)gReport->regions);
}

static void t_soak(void)
{
    enum { SLOTS = 256, ROUNDS = 20000 };
    static struct { uint8_t *p; size_t len; uint8_t stamp; } slot[SLOTS];
    uint32_t rng = 0x05CA9A12;          // fixed seed: a failure is reproducible

    for (int round = 0; round < ROUNDS; round++)
    {
        rng = rng * 1664525u + 1013904223u;         // Knuth's LCG, fittingly
        int i = (int)((rng >> 8) % SLOTS);

        if (slot[i].p != NULL)
        {
            // Verify the stamp survived its neighbours, then release.
            int bad = 0;
            for (size_t k = 0; k < slot[i].len; k++)
                if (slot[i].p[k] != slot[i].stamp)
                    bad++;
            if (bad)
            {
                CHECK(0, "round %d: block %d (%zu bytes) had %d stomped bytes",
                      round, i, slot[i].len, bad);
                return;
            }
            os64_free(slot[i].p);
            slot[i].p = NULL;
            continue;
        }

        rng = rng * 1664525u + 1013904223u;
        // Mostly small, occasionally over the big-region threshold — so the
        // dedicated-region path gets soaked alongside the carving path.
        size_t len = ((rng >> 8) % 100 == 0)
            ? (size_t)(150 * 1024 + (rng % 4096))
            : (size_t)(1 + (rng >> 4) % 900);

        uint8_t *p = os64_malloc(len);
        if (p == NULL)
        {
            CHECK(0, "round %d: malloc(%zu) returned NULL", round, len);
            return;
        }
        slot[i].p = p;
        slot[i].len = len;
        slot[i].stamp = (uint8_t)(i ^ round);
        memset(p, slot[i].stamp, len);

        if ((round % 2000) == 0)
            CHECK(os64_heap_verify() == 0, "round %d: heap does not verify", round);
    }

    for (int i = 0; i < SLOTS; i++)
        if (slot[i].p != NULL)
            os64_free(slot[i].p);

    CHECK(os64_heap_verify() == 0, "heap does not verify after the soak");
    CHECK(gReport->blocks_live == 0, "soak left %lu blocks live",
          (unsigned long)gReport->blocks_live);
    CHECK(gReport->bytes_live == 0, "soak left %lu bytes live",
          (unsigned long)gReport->bytes_live);
    // Everything is free, so all but the primordial pool should have gone
    // home — the give-back working under churn rather than in a set piece.
    CHECK(gReport->regions == 1, "soak left %lu regions mapped, want 1",
          (unsigned long)gReport->regions);
    printf("  soak: %lu mallocs, %lu frees, %lu regions taken, %lu given back\n",
           (unsigned long)gReport->calls_malloc, (unsigned long)gReport->calls_free,
           (unsigned long)gReport->calls_map, (unsigned long)gReport->calls_unmap);
}

// WHO MAPS (os64/heap.h): the rows the report names, and the row booked to
// `caller`, or NULL.
static const os64_heap_caller_t *rows(void)
{
    return (const os64_heap_caller_t *)(uintptr_t)gReport->rows_at;
}
static const os64_heap_caller_t *row_of(uint64_t caller)
{
    for (uint64_t i = 0; i < gReport->rows_used; i++)
        if (rows()[i].caller == caller)
            return &rows()[i];
    return NULL;
}

static void *__attribute__((noinline)) big_site_a(void) { return os64_malloc(200 * 1024); }
static void *__attribute__((noinline)) big_site_b(void) { return os64_calloc(1, 300 * 1024); }
static void *__attribute__((noinline)) wrapper(size_t n) { return os64_malloc_from(n, __builtin_return_address(0)); }
static void *__attribute__((noinline)) wrapped_a(void) { return wrapper(150 * 1024); }
static void *__attribute__((noinline)) wrapped_b(void) { return wrapper(160 * 1024); }
// Past a pool's size, so the block cannot grow in place.
static void *__attribute__((noinline)) grow_site(void *p) { return os64_realloc(p, 2 * 1024 * 1024); }

static void t_callers(void)
{
    CHECK(gReport->extensions == OS64_HEAP_REPORT_ROWS, "the report does not say it carries the rows' array alone");
    CHECK(gReport->rows_at != 0 && gReport->rows_cap == 512 && gReport->rows_used >= 2 &&
          gReport->callers_used == 0, "the rows' array is not named, or the old block was written");
    CHECK(rows()[OS64_HEAP_ROW_POOLS].caller == OS64_HEAP_CALLER_POOLS && rows()[OS64_HEAP_ROW_POOLS].taken >= 1,
          "the heap's own pools are not booked to their row");
    CHECK(rows()[OS64_HEAP_ROW_OTHERS].caller == OS64_HEAP_CALLER_OTHERS, "OTHERS is not the second row");
    uint64_t used = gReport->rows_used;

    // Each call site its own row, and each region its row's: taken, then
    // given back, the bytes alike both ways.
    void *a = big_site_a(), *b = big_site_b();
    CHECK(gReport->rows_used == used + 2, "two call sites made %llu rows", (unsigned long long)(gReport->rows_used - used));
    const os64_heap_caller_t *ra = &rows()[used], *rb = &rows()[used + 1];
    CHECK(ra->caller != rb->caller && ra->caller > OS64_HEAP_CALLER_OTHERS && rb->caller > OS64_HEAP_CALLER_OTHERS,
          "two call sites share a caller");
    CHECK(ra->caller - (uint64_t)(uintptr_t)big_site_a < 256 && rb->caller - (uint64_t)(uintptr_t)big_site_b < 256,
          "a row's caller is not inside the function that asked");
    CHECK(ra->taken == 1 && ra->given == 0 && ra->bytes_taken >= 200 * 1024, "a region taken was not booked");
    os64_free(a);
    os64_free(b);
    CHECK(ra->given == 1 && ra->bytes_given == ra->bytes_taken && rb->given == 1 && rb->bytes_given == rb->bytes_taken,
          "a region given back was not booked to its own row");
    a = big_site_a();
    CHECK(gReport->rows_used == used + 2 && ra->taken == 2, "a caller seen before made a row again");
    os64_free(a);

    // Through a wrapper, each of its callers is named, not the wrapper.
    used = gReport->rows_used;
    void *w1 = wrapped_a(), *w2 = wrapped_b();
    CHECK(gReport->rows_used == used + 2 &&
          rows()[used].caller - (uint64_t)(uintptr_t)wrapped_a < 256 &&
          rows()[used + 1].caller - (uint64_t)(uintptr_t)wrapped_b < 256,
          "a wrapper's regions are booked to the wrapper, not to its callers");
    os64_free(w1);
    os64_free(w2);

    // A realloc that moves to a region of its own books it to realloc's caller.
    used = gReport->rows_used;
    void *g = grow_site(os64_malloc(64));
    CHECK(g != NULL && gReport->rows_used == used + 1 &&
          rows()[used].caller - (uint64_t)(uintptr_t)grow_site < 256,
          "a realloc's new region is not booked to realloc's caller");
    os64_free(g);

    // The rows fill, never move, and each caller finds its own through the
    // index, whatever slot its address hashes to, once all are made.
    uint64_t first = rows()[2].caller, first_taken = rows()[2].taken;
    uint64_t made = 0;
    for (uint64_t i = 0; gReport->rows_used < gReport->rows_cap; i++, made++)
        os64_free(os64_malloc_from(130 * 1024, (const void *)(uintptr_t)(0x100000 + i * 1024 * 16)));
    CHECK(gReport->rows_used == gReport->rows_cap, "the rows did not fill");
    bool found = true;
    for (uint64_t i = 0; i < made; i++) {
        const os64_heap_caller_t *r = row_of(0x100000 + i * 1024 * 16);
        found = found && r != NULL && r->taken == 1 && r->given == 1;
    }
    CHECK(found, "a caller's row is not its own once the rows are full");
    for (uint64_t i = 0; i < made; i++)
        os64_free(os64_malloc_from(130 * 1024, (const void *)(uintptr_t)(0x100000 + i * 1024 * 16)));
    CHECK(gReport->rows_used == gReport->rows_cap && row_of(0x100000)->taken == 2 &&
          row_of(0x100000 + (made - 1) * 1024 * 16)->taken == 2,
          "a caller with a row made another, or lost its own");

    // Past the rows, OTHERS, and the callers that found no row counted
    // once each, then saturated.
    CHECK(gReport->unrowed == 0, "unrowed callers counted before the rows were full");
    for (int i = 0; i < 5; i++)
        os64_free(os64_malloc_from(130 * 1024, (const void *)(uintptr_t)(0x9000000 + i * 16)));
    os64_free(os64_malloc_from(130 * 1024, (const void *)(uintptr_t)0x9000000));
    const os64_heap_caller_t *others = &rows()[OS64_HEAP_ROW_OTHERS];
    CHECK(others->taken == 6 && others->given == 6 && gReport->unrowed == 5,
          "callers past the rows are not booked to OTHERS, each counted once (taken %lu, unrowed %lu)",
          (unsigned long)others->taken, (unsigned long)gReport->unrowed);
    for (uint64_t i = 0; i < OS64_HEAP_UNROWED_MAX + 40; i++)
        os64_free(os64_malloc_from(130 * 1024, (const void *)(uintptr_t)(0xA000000 + i * 16)));
    CHECK(gReport->unrowed == OS64_HEAP_UNROWED_MAX, "the unrowed count did not saturate at its most (%lu)",
          (unsigned long)gReport->unrowed);
    CHECK(rows()[2].caller == first && rows()[2].taken == first_taken, "a row moved");
    a = big_site_a();
    CHECK(ra->taken == 3, "a caller with a row went to OTHERS once the table filled");
    os64_free(a);
    CHECK((gReport->generation & 1) == 0, "the report was left mid-transaction");
    CHECK(os64_heap_verify() == 0, "heap does not verify after the callers' regions");

    // The in-process door: the rows and the count, as they stand, a short
    // buffer taking the first and the answer the whole count.
    static os64_heap_caller_t copy[600];
    uint64_t unrowed = 0;
    CHECK(os64_heap_rows_copy(copy, 600, &unrowed) == gReport->rows_used &&
          memcmp(copy, rows(), (size_t)gReport->rows_used * sizeof(copy[0])) == 0 &&
          unrowed == OS64_HEAP_UNROWED_MAX, "the rows' copy is not the rows and the count");
    memset(copy, 0xEE, sizeof(copy));
    CHECK(os64_heap_rows_copy(copy, 3, NULL) == gReport->rows_used && memcmp(copy, rows(), 3 * sizeof(copy[0])) == 0 &&
          ((unsigned char *)&copy[3])[0] == 0xEE, "a short rows' copy wrote past its count");
    CHECK(os64_heap_rows_copy(NULL, 0, NULL) == gReport->rows_used, "the rows' count alone is wrong");

    // The plain copy keeps the version-1 size a program built before the
    // rows passes (os64/mem.h): nothing past it is written, and the copy
    // says it carries no extension. The sized copy hands over the rows.
    static unsigned char buf[sizeof(os64_heap_report_t) + 64];
    memset(buf, 0xEE, sizeof(buf));
    os64_heap_report_copy((os64_heap_report_t *)buf);
    bool untouched = true;
    for (size_t i = OS64_HEAP_REPORT_V1_BYTES; i < sizeof(buf); i++)
        untouched = untouched && buf[i] == 0xEE;
    CHECK(untouched, "the plain copy wrote past the version-1 bytes");
    CHECK(((os64_heap_report_t *)buf)->extensions == 0, "the plain copy says it carries an extension");
    os64_heap_report_t whole;
    CHECK(os64_heap_report_copy_sized(&whole, sizeof(whole)) == sizeof(whole) &&
          whole.extensions == OS64_HEAP_REPORT_ROWS && whole.rows_used == gReport->rows_used &&
          whole.unrowed == gReport->unrowed, "the sized copy does not carry the rows' fields");
    memset(buf, 0xEE, sizeof(buf));
    CHECK(os64_heap_report_copy_sized((os64_heap_report_t *)buf, OS64_HEAP_REPORT_V1_BYTES) == OS64_HEAP_REPORT_V1_BYTES &&
          ((os64_heap_report_t *)buf)->extensions == 0 && buf[OS64_HEAP_REPORT_V1_BYTES] == 0xEE,
          "a short sized copy wrote past its size or kept the extension bit");
    memset(buf, 0xEE, sizeof(buf));
    CHECK(os64_heap_report_copy_sized((os64_heap_report_t *)buf, 0) == 0 && buf[0] == 0xEE && buf[12] == 0xEE &&
          os64_heap_report_copy_sized((os64_heap_report_t *)buf, 8) == 8 && buf[8] == 0xEE && buf[12] == 0xEE,
          "a copy too short to reach the extensions word wrote past its size");
}

int main(void)
{
    printf("libos64 heap — host tests\n");
    t_frontier_tag();   // first: it needs a virgin heap to carve at the frontier
    t_basics();
    t_malloc_size();
    t_recycle_and_coalesce();
    t_calloc();
    t_calloc_never_leaks_predecessor();
    t_poison();
    t_realloc();
    t_shrink_coalesce();
    t_big_and_giveback();
    t_callers();
    t_aligned();
    t_soak();
    t_aligned_soak();
    t_crimes();     // last: it leaves the heap deliberately corrupted

    printf("%d checks, %d failures\n", gChecks, gFailures);
    return gFailures != 0;
}
