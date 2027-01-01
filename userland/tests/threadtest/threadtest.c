// threadtest — proof that os64 can run more than one thing at once inside
// one program. The first ring-3 threads this OS has ever had (2026-08-02).
//
// Three threads, each handed a different argument, each returning a value
// derived from it, all joined and checked. That covers the whole contract:
// creation, argument passing, independent execution, return values, and
// the wait. It also proves the threads genuinely SHARE the address space —
// they all increment one global, and the total has to add up.
//
// Then the stack a thread asks for (os64_thread_sized, WORKERS.md § The
// thread's stack): a sized thread's /proc/self/maps row, [stack:<tid>], is
// the size asked, rounded up to a page, and the stack is that deep (a
// recursion through 3.3 MB of a 4 MiB one returns, where 1 MiB would die in
// its guard); both limits are given, 1 MiB (the default asked by its
// number) and 16 MiB; 0 is the default 1 MiB; a byte past the limit and a
// byte under the default make no thread, and its function never runs.
//
// Exit codes: 0x1H2EAD00 success, and a distinct code per failed step.

#include "os64/os64.h"

#define THREADTEST_OK          0x1B2EAD00
#define THREADTEST_NO_START    0x1B2EAD01
#define THREADTEST_BAD_JOIN    0x1B2EAD02
#define THREADTEST_BAD_VALUE   0x1B2EAD03
#define THREADTEST_BAD_SHARE   0x1B2EAD04
#define THREADTEST_SIZED_START 0x1B2EAD05   // a size the rule takes made no thread
#define THREADTEST_SIZED_ROW   0x1B2EAD06   // its maps row is not the size asked
#define THREADTEST_SIZED_TAKEN 0x1B2EAD07   // a size the rule refuses made a thread
#define THREADTEST_LIMIT_START 0x1B2EAD08   // the limit itself made no thread (see sized_cases)

#define THREADS 3

#define MIB        ((uint64_t)1024 * 1024)
#define PAGE       ((uint64_t)4096)
#define STACK_MAX  (16 * MIB)        // the kernel's THREAD_USER_STACK_MAX
#define FRAME      4096
#define DEPTH      800               // 800 frames of 4 KiB: 3.3 MB, past 1 MiB, inside 4 MiB

// Shared, on purpose: threads share everything, and this is the cheapest
// possible demonstration. Each thread adds its own number exactly once, so
// the total is knowable — no lock needed because no two threads touch the
// same slot (the day they do, os64 will need locks, and that is the
// deliberate v1 debt).
static volatile int64_t shared_slots[THREADS];

static int64_t worker(void *arg)
{
    int64_t n = (int64_t)arg;

    // Burn a little so the threads genuinely overlap rather than each
    // finishing before the next is even created.
    for (volatile int64_t i = 0; i < 2000000; i++)
        ;

    shared_slots[n] = n + 1;      // our slot, ours alone
    return n * 100;               // the answer we'll be asked for
}

static bool hex_word(const char **text, uintptr_t *value)
{
    const char *p = *text;
    unsigned digits = 0;
    *value = 0;
    for (;; p++) {
        unsigned c = (unsigned char)*p, n;
        if (c >= '0' && c <= '9') n = c - '0';
        else if (c >= 'a' && c <= 'f') n = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') n = c - 'A' + 10;
        else break;
        if (++digits > 16)
            return false;
        *value = *value * 16 + n;
    }
    *text = p;
    return digits != 0;
}

// The size of the calling thread's stack, from its /proc/self/maps row: the
// [stack:<tid>] one whose bounds hold a local (stacktest's reader). 0 when
// there is none. The sized threads run one at a time, each joined before
// the next starts, so one static buffer serves them all.
static uint64_t own_stack(void)
{
    static char maps[32768];
    int64_t handle = os64_open("/proc/self/maps", "r");
    if (handle < 0)
        return 0;
    size_t length = 0;
    while (length < sizeof(maps) - 1) {
        int64_t got = os64_read((int32_t)handle, maps + length, sizeof(maps) - 1 - length);
        if (got <= 0)
            break;
        length += (size_t)got;
    }
    os64_close((int32_t)handle);
    maps[length] = '\0';
    uintptr_t here = (uintptr_t)&handle;
    for (const char *line = maps; *line != '\0';) {
        const char *end = os64_strchr(line, '\n');
        const char *p = line;
        uintptr_t low, high;
        if (hex_word(&p, &low) && *p++ == '-' && hex_word(&p, &high) && here >= low && here < high) {
            const char *label = os64_strchr(p, '[');
            if (label != NULL && (end == NULL || label < end) && os64_memcmp(label, "[stack:", 7) == 0)
                return high - low;
            return 0;
        }
        if (end == NULL)
            break;
        line = end + 1;
    }
    return 0;
}

// Each frame holds a page and writes every byte of it, so the depth is real
// stack, not one the compiler folded away.
static uint64_t deep(int n)
{
    volatile uint8_t page[FRAME];
    for (int i = 0; i < FRAME; i++)
        page[i] = (uint8_t)(n + i);
    uint64_t below = n > 0 ? deep(n - 1) : 0;
    return below + page[n % FRAME];
}

// A sized thread: recurse when asked to, then answer the size of the stack
// it is running on.
static int64_t sized(void *arg)
{
    if (arg != NULL)
        (void)deep(DEPTH);       // on a 1 MiB stack this dies in the guard: exit 139
    return (int64_t)own_stack();
}

// Set by a thread that ran; a refused size must leave it clear.
static volatile int s_refused_ran;

static int64_t never_runs(void *arg)
{
    (void)arg;
    s_refused_ran = 1;
    return 0;
}

// One size the rule takes: the thread starts, and its stack is `expect`.
static int sized_case(uint64_t asked, uint64_t expect, bool recurse)
{
    int64_t handle = os64_thread_sized(sized, recurse ? (void *)1 : NULL, "threadtest-sized", asked);
    if (handle < 0) {
        os64_printf("threadtest: a %lu-byte stack made no thread (%ld)\n",
                    (unsigned long)asked, (long)handle);
        return THREADTEST_SIZED_START;
    }
    int64_t got = 0;
    if (os64_thread_join((int32_t)handle, &got) < 0) {
        os64_printf("threadtest: join of the %lu-byte thread failed\n", (unsigned long)asked);
        return THREADTEST_BAD_JOIN;
    }
    os64_close((int32_t)handle);
    if ((uint64_t)got != expect) {
        os64_printf("threadtest: asked for a %lu-byte stack, its row is %ld bytes, expected %lu\n",
                    (unsigned long)asked, (long)got, (unsigned long)expect);
        return THREADTEST_SIZED_ROW;
    }
    return 0;
}

// One size the rule refuses: no handle, and the function never ran.
static int refused_case(uint64_t asked)
{
    s_refused_ran = 0;
    int64_t handle = os64_thread_sized(never_runs, NULL, NULL, asked);
    if (handle >= 0) {
        int64_t ignored = 0;
        (void)os64_thread_join((int32_t)handle, &ignored);
        os64_close((int32_t)handle);
    }
    if (handle >= 0 || s_refused_ran) {
        os64_printf("threadtest: a %lu-byte stack was taken (handle %ld, ran %d); the rule refuses it\n",
                    (unsigned long)asked, (long)handle, s_refused_ran);
        return THREADTEST_SIZED_TAKEN;
    }
    return 0;
}

static int sized_cases(void)
{
    int failed;
    if ((failed = sized_case(4 * MIB, 4 * MIB, true)) != 0)           // as yonder's workers ask
        return failed;
    if ((failed = sized_case(2 * MIB + 1, 2 * MIB + PAGE, false)) != 0)  // rounded up to a page
        return failed;
    if ((failed = sized_case(0, MIB, false)) != 0)                     // 0 is the default
        return failed;
    if ((failed = sized_case(MIB, MIB, false)) != 0)                   // so is the default asked by its number
        return failed;
    if ((failed = refused_case(STACK_MAX + 1)) != 0)                   // a byte past the limit
        return failed;
    if ((failed = refused_case(MIB - 1)) != 0)                         // a byte under the default
        return failed;
    // The limit itself is given: the case that tells a bound written `>=`
    // from `>`. It needs one free contiguous run of 16 MiB, which a correct
    // kernel refuses on a machine with none, so its failure has a code of
    // its own and says both things it can mean.
    failed = sized_case(STACK_MAX, STACK_MAX, false);
    if (failed == THREADTEST_SIZED_START) {
        os64_printf("threadtest: the 16 MiB limit made no thread: the kernel's bound refuses its own "
                    "limit, or no 16 MiB run of frames was free (/sys/memory/frames says which)\n");
        return THREADTEST_LIMIT_START;
    }
    return failed;
}

int main(int argc, char **argv)
{
    (void)argc; (void)argv;

    int64_t handles[THREADS];
    for (int64_t i = 0; i < THREADS; i++)
    {
        handles[i] = os64_thread(worker, (void *)i);
        if (handles[i] < 0)
        {
            os64_printf("threadtest: could not start thread %ld\n", i);
            return THREADTEST_NO_START;
        }
    }

    int64_t total = 0;
    for (int64_t i = 0; i < THREADS; i++)
    {
        int64_t answer = -1;
        if (os64_thread_join((int32_t)handles[i], &answer) < 0)
        {
            os64_printf("threadtest: join of thread %ld failed\n", i);
            return THREADTEST_BAD_JOIN;
        }
        if (answer != i * 100)
        {
            os64_printf("threadtest: thread %ld returned %ld, expected %ld\n",
                        i, answer, i * 100);
            return THREADTEST_BAD_VALUE;
        }
        os64_close((int32_t)handles[i]);
        total += answer;
    }

    // The shared-memory half: every thread wrote its own slot in OUR
    // address space, and we can read all of them.
    int64_t sum = 0;
    for (int64_t i = 0; i < THREADS; i++)
        sum += shared_slots[i];
    if (sum != (THREADS * (THREADS + 1)) / 2)
    {
        os64_printf("threadtest: shared memory sum %ld, expected %d\n",
                    sum, (THREADS * (THREADS + 1)) / 2);
        return THREADTEST_BAD_SHARE;
    }

    int failed = sized_cases();
    if (failed != 0)
        return failed;

    // Silent on success, on purpose: this runs on every boot as a kernel
    // test, and a passing test that narrates itself is just noise on the
    // boot screen. The framework prints the verdict; the failure paths
    // above stay chatty, because a FAILING test should say exactly what it
    // saw before its exit code has to speak for it.
    (void)total;
    return THREADTEST_OK;
}
