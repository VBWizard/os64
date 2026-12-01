// rangecheck — what a syscall takes as a user buffer (MAPPING_LIST.md
// § The walk): the kernel checks every page of a range before it copies,
// asking the page table first and the list of mappings only for a page not
// there yet.
//
//   1. a buffer on this thread's stack, which no mapping covers, is taken:
//      only the page table can vouch for it (and pages_by_table grows,
//      though the fixture's own reads add to that too);
//   2. two pages at the end of a fresh megabyte from map(), none of it
//      touched, are taken for a read into them, through the mapping;
//   3. this thread's KERNEL stack, a supervisor page in the program's own
//      half of the address space, is refused both ways: read() into it and
//      write() out of it answer -2 and copy nothing;
//   4. a read() into this program's own text, present and read-only, is
//      refused;
//   5. a read() into the exit window, present, read-only and covered by no
//      mapping, is refused;
//   6. a read() into a wild address and into NULL are refused;
//   7. /sys/memory/usercopy lists each refusal of steps 3 to 6 for this
//      task, most recent first, by the test that failed: present without
//      USER (both ways), mapping not writable, no mapping covers it (the
//      exit window and the wild address, with the walk read again and still
//      not reachable), a NULL pointer; and its moved mid-check line.
//
// Exit codes: 0x3C4E0000 success, 0x3C4E00NN the step that failed.

#include "os64/os64.h"
#include "os64/fmt.h"
#include "os64/io.h"
#include "os64/mem.h"
#include "os64/str.h"
#include "os64/proc.h"

#define FAIL(step) return (int)(0x3C4E0000u | (step))
#define REFUSED (-2)
#define EXIT_WINDOW 0x6f110000ull   // TASK_EXIT_TRAMPOLINE_VIRT

static char s_text[16384];

static int64_t slurp(const char *path)
{
    int64_t h = os64_open(path, "r");
    if (h < 0)
        return -1;
    int64_t have = 0, n;
    while (have < (int64_t)sizeof(s_text) - 1 && (n = os64_read((int32_t)h, s_text + have, sizeof(s_text) - 1 - have)) > 0)
        have += n;
    os64_close((int32_t)h);
    s_text[have] = 0;
    return have;
}

// Whether `word` occurs in `text`.
static bool has(const char *text, const char *word)
{
    size_t k = os64_strlen(word);
    for (; *text; text++)
        if (os64_memcmp(text, word, k) == 0)
            return true;
    return false;
}

// The first line of `text` that holds `word`, or NULL.
static const char *line_with(const char *text, const char *word)
{
    size_t k = os64_strlen(word);
    for (const char *line = text; line && *line;) {
        const char *end = os64_strchr(line, '\n');
        for (const char *c = line; *c && c != end; c++)
            if (os64_memcmp(c, word, k) == 0)
                return line;
        line = end ? end + 1 : NULL;
    }
    return NULL;
}

// pages_by_table's total, or -1.
static int64_t by_table(void)
{
    if (slurp("/proc/self/status") <= 0)
        return -1;
    const char *l = line_with(s_text, "pages_by_table\t");
    return l ? (int64_t)os64_atou(l + 15) : -1;
}

// A read of /proc/self/status into `dst`: what read() answered.
static int64_t read_into(void *dst, uint64_t len)
{
    int64_t h = os64_open("/proc/self/status", "r");
    if (h < 0)
        return -100;
    int64_t got = os64_read((int32_t)h, dst, len);
    os64_close((int32_t)h);
    return got;
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    // 1. A stack buffer: the page table's answer.
    char local[256];
    int64_t before = by_table();
    if (before < 0 || read_into(local, sizeof(local)) <= 0)
        FAIL(1);
    int64_t after = by_table();
    if (after <= before) {
        os64_printf("rangecheck: a read into the stack did not count pages_by_table (%ld, %ld)\n", (long)before,
                    (long)after);
        FAIL(1);
    }

    // 2. A fresh megabyte, untouched: its mapping vouches for it.
    uint8_t *fresh = os64_map(1u << 20);
    if (fresh == NULL)
        FAIL(2);
    int64_t got = read_into(fresh + (1u << 20) - 8192, 8192);
    if (got <= 0) {
        os64_printf("rangecheck: a read into a fresh mapping answered %ld\n", (long)got);
        FAIL(2);
    }
    os64_unmap(fresh);

    // 3. This thread's kernel stack, from /proc/self/maps: its lowest page,
    //    the deepest and least likely to be in use, both ways.
    if (slurp("/proc/self/maps") <= 0)
        FAIL(3);
    const char *row = line_with(s_text, "[kstack:");
    uint64_t lo = 0, hi = 0;
    if (row == NULL || !os64_parse_range(row, &lo, &hi) || hi <= lo) {
        os64_printf("rangecheck: no [kstack] row in /proc/self/maps\n");
        FAIL(3);
    }
    got = read_into((void *)(uintptr_t)lo, 64);
    if (got != REFUSED) {
        os64_printf("rangecheck: read() into the kernel stack at %p answered %ld\n", (void *)(uintptr_t)lo, (long)got);
        FAIL(3);
    }
    int32_t ends[2];
    if (os64_pipe(ends) < 0)
        FAIL(3);
    got = os64_write(ends[1], (const void *)(uintptr_t)lo, 64);
    os64_close(ends[0]);
    os64_close(ends[1]);
    if (got != REFUSED) {
        os64_printf("rangecheck: write() out of the kernel stack at %p answered %ld\n", (void *)(uintptr_t)lo, (long)got);
        FAIL(3);
    }

    // 4. Its own text.
    got = read_into((void *)(uintptr_t)&main, 64);
    if (got != REFUSED) {
        os64_printf("rangecheck: read() into the program's text answered %ld\n", (long)got);
        FAIL(4);
    }

    // 5. The exit window: no mapping, present, read-only.
    got = read_into((void *)(uintptr_t)EXIT_WINDOW, 64);
    if (got != REFUSED) {
        os64_printf("rangecheck: read() into the exit window answered %ld\n", (long)got);
        FAIL(5);
    }
    // 6. A wild address, in no mapping and no page table, and NULL.
    got = read_into((void *)(uintptr_t)0x500000000000ull, 64);
    if (got != REFUSED) {
        os64_printf("rangecheck: read() into a wild address answered %ld\n", (long)got);
        FAIL(6);
    }
    got = read_into(NULL, 64);
    if (got != REFUSED) {
        os64_printf("rangecheck: read() into NULL answered %ld\n", (long)got);
        FAIL(6);
    }

    // 7. Each refusal kept, for this task, by the test that failed.
    if (slurp("/sys/memory/usercopy") <= 0)
        FAIL(7);
    char me[32];
    os64_snprintf(me, sizeof(me), " task %ld ", (long)os64_taskid());
    static const char *const want[] = {
        "copy-out write", "present without USER",   // read() into the kernel stack
        "copy-in read", "present without USER",     // write() out of it
        "copy-out write", "mapping not writable",   // read() into the text
        "copy-out write", "no mapping covers it",   // read() into the exit window, and the wild address
        "null write", "null pointer",               // read() into NULL
    };
    for (size_t i = 0; i < sizeof(want) / sizeof(want[0]); i += 2) {
        bool found = false;
        for (const char *line = s_text; line && *line && !found;) {
            const char *end = os64_strchr(line, '\n');
            size_t n = end ? (size_t)(end - line) : os64_strlen(line);
            char row[400];
            if (n >= sizeof(row))
                n = sizeof(row) - 1;
            os64_memcpy(row, line, n);
            row[n] = 0;
            found = has(row, me) && has(row, want[i]) && has(row, want[i + 1]);
            line = end ? end + 1 : NULL;
        }
        if (!found) {
            os64_printf("rangecheck: /sys/memory/usercopy has no %s refusal (%s) for this task:\n%s\n", want[i + 1],
                        want[i], s_text);
            FAIL(7);
        }
    }
    // The check's task read two ways, counted where they differ (USER_COPY.md
    // § Which task the check walks): the line is there, whatever its count.
    if (!has(s_text, "moved mid-check: ")) {
        os64_printf("rangecheck: no moved mid-check line:\n%s\n", s_text);
        FAIL(7);
    }
    if (!has(s_text, "second walk: still not reachable")) {
        os64_printf("rangecheck: no refusal there was read again:\n%s\n", s_text);
        FAIL(7);
    }
    os64_printf("rangecheck: a stack buffer and a fresh mapping taken; a kernel stack (both ways), "
                "text, the exit window, a wild address and NULL refused, and each kept in /sys/memory/usercopy\n");
    return (int)0x3C4E0000u;
}
