// test_slurp_host — os64_slurp (userland/libos64/slurp.c, os64/slurp.h)
// against files it is told about, under ASan/UBSan, by
// tools/test_slurp_host.sh. Each file has its bytes, the size it says when
// asked (which may be wrong, or not given at all), the size of its reads,
// and where a read or a seek fails; the heap counts what is taken, what is
// given back and the largest block asked for, so a case can say how big the
// buffer was. The cases: a small file under a large cap is read into a
// buffer of its size; a file longer than it said grows toward the cap, or is
// TOO_BIG past it; a shorter one is whole at its length; a file that cannot
// say its size is read into a buffer of the cap; a cap of 0 and of SIZE_MAX
// as the header says; a failed read, probe or seek back is IO_ERROR; no
// memory at the first block or at a grow is NO_MEMORY; and every refusal
// hands back nothing and leaks nothing.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "os64/io.h"
#include "os64/mem.h"
#include "os64/slurp.h"
#include "os64/syscall_numbers.h"

static int failures, checks;
#define CHECK(cond, ...)                                                           \
    do {                                                                           \
        checks++;                                                                  \
        if (!(cond)) {                                                             \
            failures++;                                                            \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                            \
            printf(__VA_ARGS__);                                                   \
            printf("\n");                                                          \
        }                                                                          \
    } while (0)

// ── The heap ────────────────────────────────────────────────────────────

static size_t taken, given, largest, calls, fail_call;
void *os64_malloc(size_t n)
{
    if (++calls == fail_call)
        return NULL;
    taken++;
    if (n > largest)
        largest = n;
    return malloc(n);
}
void *os64_realloc(void *p, size_t n)
{
    if (++calls == fail_call)
        return NULL;
    if (p == NULL)
        taken++;
    if (n > largest)
        largest = n;
    return realloc(p, n);
}
void os64_free(void *p)
{
    if (p != NULL)
        given++;
    free(p);
}

// ── The file ────────────────────────────────────────────────────────────

typedef struct {
    const uint8_t *bytes;
    size_t length;          // what is really there
    int64_t says;           // its answer to a seek to the end, -1 for none
    size_t piece;           // the most a read hands back
    size_t fail_read_at;    // a read from here fails (SIZE_MAX: none)
    bool fail_seek_back;    // the seek to the start fails
    bool open, refuse_open;
    size_t at;
    unsigned opens;
} file_t;
static file_t f;

int64_t os64_open(const char *path, const char *mode)
{
    (void)path;
    f.opens++;
    if (f.refuse_open || strcmp(mode, "r") != 0)
        return -1;
    f.open = true;
    f.at = 0;
    return 7;
}
int64_t os64_seek(int32_t h, int64_t offset, int32_t whence)
{
    if (h != 7 || !f.open || offset != 0)
        return -1;
    if (whence == OS64_SEEK_END) {
        if (f.says < 0)
            return -1;
        f.at = (size_t)f.says;
        return f.says;
    }
    if (whence == OS64_SEEK_SET) {
        if (f.fail_seek_back)
            return -1;
        f.at = 0;
        return 0;
    }
    return -1;
}
int64_t os64_read(int32_t h, void *buf, size_t n)
{
    if (h != 7 || !f.open)
        return -1;
    if (f.at >= f.fail_read_at)
        return -1;
    if (f.at >= f.length)
        return 0;
    size_t left = f.length - f.at;
    if (n > left)
        n = left;
    if (n > f.piece)
        n = f.piece;
    if (n > f.fail_read_at - f.at)
        n = f.fail_read_at - f.at;
    memcpy(buf, f.bytes + f.at, n);
    f.at += n;
    return (int64_t)n;
}
int64_t os64_close(int32_t h)
{
    if (h == 7)
        f.open = false;
    return 0;
}

// ── The cases ───────────────────────────────────────────────────────────

static uint8_t text[1 << 20];

// A file of `length` bytes of `text` that says `says`, read in pieces of
// `piece`.
static void file(size_t length, int64_t says, size_t piece)
{
    f = (file_t){.bytes = text, .length = length, .says = says, .piece = piece, .fail_read_at = SIZE_MAX};
    taken = given = largest = calls = fail_call = 0;
}

typedef struct {
    os64_slurp_status_t status;
    uint8_t *out;
    size_t len;
} result_t;

static result_t slurp(size_t cap)
{
    result_t r;
    r.out = (uint8_t *)1;
    r.len = 12345;
    r.status = os64_slurp("/f", cap, &r.out, &r.len);
    return r;
}

// The whole of the file, its terminator, nothing open, and the buffer
// freed after (so a later leak check counts only the call's own).
static bool whole(result_t r, size_t length)
{
    bool ok = r.status == OS64_SLURP_OK && r.out != NULL && r.len == length &&
              memcmp(r.out, text, length) == 0 && r.out[length] == 0 && !f.open;
    os64_free(r.out);
    return ok;
}

// Nothing handed back, nothing left open, nothing leaked.
static bool refused(result_t r, os64_slurp_status_t status)
{
    return r.status == status && r.out == NULL && r.len == 0 && !f.open && taken == given;
}

static void sized(void)
{
    file(300, 300, 64);
    CHECK(whole(slurp(32u << 20), 300) && largest == 301 && taken == 1,
          "a 300-byte file under a 32 MiB cap: one block of its size and the terminator (%zu, %zu blocks)", largest,
          taken);
    CHECK(taken == given, "and given back");
    file(0, 0, 64);
    CHECK(whole(slurp(1u << 20), 0) && largest == 1, "an empty file: a block for the terminator alone (%zu)", largest);
    file(5000, 5000, 4096);
    CHECK(whole(slurp(5000), 5000) && largest == 5001, "a file exactly the cap: whole, at its size (%zu)", largest);
    file(5000, 5000, 1);
    CHECK(whole(slurp(1u << 20), 5000), "read a byte at a time");
}

static void longer(void)
{
    // It grew between the asking and the reading.
    file(9000, 10, 512);
    result_t r = slurp(1u << 20);
    CHECK(whole(r, 9000) && largest <= 16385, "a file longer than it said grows toward the cap and is whole (%zu)",
          largest);
    file(9000, 0, 512);
    CHECK(whole(slurp(1u << 20), 9000), "one that said nothing, and was not empty");
    file(9000, 10, 512);
    CHECK(whole(slurp(9000), 9000) && largest == 9001, "longer than it said, ending exactly at the cap (%zu)",
          largest);
    file(9001, 10, 512);
    CHECK(refused(slurp(9000), OS64_SLURP_TOO_BIG), "longer than it said and past the cap: TOO_BIG");
    file(30, 10, 512);
    CHECK(refused(slurp(20), OS64_SLURP_TOO_BIG), "a small cap, a file grown past it: TOO_BIG");
    file(15, 10, 512);
    CHECK(whole(slurp(20), 15) && largest == 21, "a small cap, a file grown short of it: the cap's buffer (%zu)",
          largest);
}

static void shorter(void)
{
    file(40, 100, 64);
    CHECK(whole(slurp(1u << 20), 40) && largest == 101, "a file shorter than it said: whole at its length (%zu)",
          largest);
}

static void past_the_cap(void)
{
    file(5001, 5001, 4096);
    CHECK(refused(slurp(5000), OS64_SLURP_TOO_BIG) && largest == 5001,
          "a file that says more than the cap and is: TOO_BIG, with a buffer of the cap (%zu)", largest);
    file(4000, 9000, 4096);
    CHECK(whole(slurp(5000), 4000), "one that says more than the cap and is less: whole");
}

static void no_size(void)
{
    file(300, -1, 64);
    CHECK(whole(slurp(70000), 300) && largest == 70001,
          "a file that cannot say its size: a buffer of the cap, as before (%zu)", largest);
    file(70001, -1, 4096);
    CHECK(refused(slurp(70000), OS64_SLURP_TOO_BIG), "and past the cap: TOO_BIG");
}

static void caps(void)
{
    file(0, 0, 64);
    CHECK(whole(slurp(0), 0), "a cap of 0, an empty file: whole");
    file(1, 1, 64);
    CHECK(refused(slurp(0), OS64_SLURP_TOO_BIG), "a cap of 0, a byte: TOO_BIG");
    file(1, -1, 64);
    CHECK(refused(slurp(0), OS64_SLURP_TOO_BIG), "a cap of 0, a byte and no size: TOO_BIG");
    file(10, 10, 64);
    CHECK(refused(slurp(SIZE_MAX), OS64_SLURP_TOO_BIG) && f.opens == 0 && taken == 0,
          "a cap of SIZE_MAX: TOO_BIG before anything is opened or taken");
}

static void errors(void)
{
    file(300, 300, 64);
    f.fail_read_at = 128;
    CHECK(refused(slurp(1u << 20), OS64_SLURP_IO_ERROR), "a read that fails partway: IO_ERROR");
    file(300, 300, 64);
    f.fail_read_at = 300;
    CHECK(refused(slurp(1u << 20), OS64_SLURP_IO_ERROR), "the probe past the size fails: IO_ERROR, not whole");
    file(300, 10, 64);
    f.fail_read_at = 10;
    CHECK(refused(slurp(1u << 20), OS64_SLURP_IO_ERROR), "the probe past a size the file outgrew fails: IO_ERROR");
    file(300, 300, 64);
    f.fail_seek_back = true;
    CHECK(refused(slurp(1u << 20), OS64_SLURP_IO_ERROR) && taken == 0,
          "a file that will not go back to its start: IO_ERROR, nothing taken");
    file(300, 300, 64);
    f.refuse_open = true;
    CHECK(refused(slurp(1u << 20), OS64_SLURP_NO_FILE), "a file that does not open: NO_FILE");
}

static void memory(void)
{
    file(300, 300, 64);
    fail_call = 1;
    CHECK(refused(slurp(1u << 20), OS64_SLURP_NO_MEMORY), "no memory for the first block: NO_MEMORY");
    file(9000, 10, 512);
    fail_call = 2;
    CHECK(refused(slurp(1u << 20), OS64_SLURP_NO_MEMORY) && given == 1,
          "no memory to grow: NO_MEMORY, the first block given back (%zu given)", given);
}

int main(void)
{
    for (size_t i = 0; i < sizeof(text); i++)
        text[i] = (uint8_t)('a' + (i * 7 + i / 13) % 26);
    sized();
    longer();
    shorter();
    past_the_cap();
    no_size();
    caps();
    errors();
    memory();
    printf("%s slurp: %d checks, %d failed\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures != 0;
}
