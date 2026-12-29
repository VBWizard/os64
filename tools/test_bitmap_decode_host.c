// bitmap_decode.c over the real work pool (work.c, whose threads and pipes are
// test_work_host.c's), with a decoder the cases control: what a decode is
// charged, who waits, and who owns what when a page lets go. What a real
// decoder takes against its figure is test_image_memory_host.c's.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <os64/os64.h>

// The files' bytes that are alive, whatever the decoder says of them: it
// allocates nothing else through os64_malloc.
static void *file_malloc(size_t n);
static void file_free(void *p);
#define os64_malloc file_malloc
#define os64_free file_free
#include "../userland/apps/yonder/bitmap_decode.c"
#undef os64_malloc
#undef os64_free

#define LOAD(p) __atomic_load_n((p), __ATOMIC_ACQUIRE)
#define STORE(p, v) __atomic_store_n((p), (v), __ATOMIC_RELEASE)

static pthread_mutex_t s_files_lock = PTHREAD_MUTEX_INITIALIZER;
static struct { void *at; size_t length; } s_files[MAX_JOBS + 1];
static size_t s_alive;

// On the window's thread, which alone raises both: read in this order, a
// worker's freeing between the two cannot make a count that covers its bytes
// look short.
static void covered(void)
{
    size_t counted = LOAD(&s_decoder.inputs), alive = LOAD(&s_alive);
    assert(alive <= counted && counted <= BUDGET);
}
static void *file_malloc(size_t n)
{
    void *p = os64_calloc(1, n);
    assert(p != NULL);
    pthread_mutex_lock(&s_files_lock);
    int i = 0;
    while (s_files[i].at != NULL) i++;
    s_files[i].at = p;
    s_files[i].length = n;
    __atomic_add_fetch(&s_alive, n, __ATOMIC_ACQ_REL);
    pthread_mutex_unlock(&s_files_lock);
    // A web worker's file is in none of the window's counts, and its cases
    // run when the window's pool has gone.
    if (s_decoder.pool != NULL) covered();
    return p;
}
static void file_free(void *p)
{
    size_t length = 0;
    pthread_mutex_lock(&s_files_lock);
    for (int i = 0; p != NULL && i <= MAX_JOBS; i++)
        if (s_files[i].at == p) {
            length = s_files[i].length;
            s_files[i].at = NULL;
        }
    pthread_mutex_unlock(&s_files_lock);
    os64_free(p);
    __atomic_sub_fetch(&s_alive, length, __ATOMIC_ACQ_REL);
}

// A file is one of these and any bytes after it. A decode takes one pixel for
// its picture and says the rest of `memory` by being asked for it.
typedef struct {
    size_t memory;          // the figure, 0 for a file its header refuses
    int number;
    bool held;              // the decode waits for s_open[number]
    bool broken, damaged;
} file_t;

static int s_started[64], s_ended[64], s_open[64];
static size_t s_running, s_peak;    // the figures of the decodes under way

void *os64_malloc(size_t n) { return os64_calloc(1, n); }
void *os64_memcpy(void *d, const void *s, size_t n) { return memcpy(d, s, n); }

os64_image_status_t os64_image_decode_memory(const uint8_t *data, size_t len, size_t *memory)
{
    file_t f;
    assert(len >= sizeof(f));
    memcpy(&f, data, sizeof(f));
    *memory = f.memory;
    return f.memory != 0 ? OS64_IMAGE_OK : OS64_IMAGE_UNKNOWN_FORMAT;
}
os64_image_status_t os64_image_decode_within(const uint8_t *data, size_t len, size_t memory, os64_image_t *out,
                                             os64_image_told_t *told)
{
    file_t f;
    memcpy(&f, data, sizeof(f));
    memset(out, 0, sizeof(*out));
    memset(told, 0, sizeof(*told));
    assert(f.memory != 0 && memory == f.memory);
    size_t now = __atomic_add_fetch(&s_running, len + memory, __ATOMIC_ACQ_REL), peak = LOAD(&s_peak);
    while (now > peak && !__atomic_compare_exchange_n(&s_peak, &peak, now, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {}
    STORE(&s_started[f.number], 1);
    while (f.held && !LOAD(&s_open[f.number])) usleep(500);
    if (!f.broken) {
        out->pixels = os64_malloc(sizeof(uint32_t));
        assert(out->pixels != NULL);
        out->pixels[0] = (uint32_t)f.number;
        out->width = out->height = 1;
        told->why = f.damaged ? "it breaks off" : NULL;
    }
    __atomic_sub_fetch(&s_running, len + memory, __ATOMIC_ACQ_REL);
    STORE(&s_ended[f.number], 1);
    return f.broken ? OS64_IMAGE_MALFORMED : OS64_IMAGE_OK;
}
void os64_image_free(os64_image_t *image)
{
    os64_free(image->pixels);
    memset(image, 0, sizeof(*image));
}

static uint8_t *s_room;             // the largest file a case hands over
static uint64_t s_owner;
static const os64_dom_bitmap_decode_t *const ops = &yonder_bitmap_decode_ops;

static Decode *give(file_t f, size_t length)
{
    memcpy(s_room, &f, sizeof(f));
    return ops->submit(&s_owner, s_room, length);
}
static void until(const int *p)
{
    for (int i = 0; !LOAD(p) && i < 10000; i++) usleep(1000);
    assert(LOAD(p));
}
static int answer(Decode *d, uint32_t *pixel)
{
    draw2d_surface_t s;
    for (int i = 0; i < 10000; i++) {
        int got = ops->poll(d, &s);
        if (got == 1) {
            assert(s.width == 1 && s.height == 1);
            memcpy(pixel, s.pixels, sizeof(*pixel));
        }
        if (got != 0) return got;
        usleep(1000);
    }
    abort();
}
static void picture(Decode *d, int number)
{
    uint32_t pixel = 0;
    assert(d != NULL && answer(d, &pixel) == 1 && pixel == (uint32_t)number);
}
static void none(Decode *d)
{
    uint32_t pixel;
    assert(d != NULL && answer(d, &pixel) == -1);
}
static bool stays_put(const int *p)
{
    usleep(200000);
    return !LOAD(p);
}

// Every job disposed of, which a worker may do a little after its release.
static void settled(void)
{
    for (int i = 0; LOAD(&s_decoder.jobs) != 0 && i < 10000; i++) usleep(1000);
    assert(LOAD(&s_decoder.jobs) == 0 && LOAD(&s_decoder.inputs) == 0 && LOAD(&s_alive) == 0);
}

enum { HEAD = sizeof(file_t) };
#define ALONE (BUDGET - sizeof(Decode) - HEAD)

static void at_the_budget(void)
{
    Decode *d = give((file_t){.memory = ALONE, .number = 1}, HEAD);
    picture(d, 1);
    ops->release(d);
    // One byte more is no picture, and no decoder is asked.
    d = give((file_t){.memory = ALONE + 1, .number = 2}, HEAD);
    none(d);
    ops->release(d);
    d = give((file_t){.memory = SIZE_MAX, .number = 2}, HEAD);
    none(d);
    ops->release(d);
    // The file's own bytes are charged with the rest.
    d = give((file_t){.memory = ALONE - 4096, .number = 3}, HEAD + 4096);
    picture(d, 3);
    ops->release(d);
    d = give((file_t){.memory = ALONE - 4096, .number = 2}, HEAD + 4097);
    none(d);
    ops->release(d);
    d = give((file_t){.memory = 0, .number = 2}, HEAD);
    none(d);
    ops->release(d);
    assert(!s_started[2]);
}

static void two_at_once(void)
{
    // Two that fill it exactly run together.
    size_t half = BUDGET / 2 - sizeof(Decode) - HEAD;
    Decode *a = give((file_t){.memory = half, .number = 10, .held = true}, HEAD);
    Decode *b = give((file_t){.memory = half, .number = 11, .held = true}, HEAD);
    until(&s_started[10]);
    until(&s_started[11]);
    STORE(&s_open[10], 1);
    STORE(&s_open[11], 1);
    picture(a, 10);
    picture(b, 11);
    ops->release(a);
    ops->release(b);

    // Two photographs whose sum crosses it: the second waits for the first,
    // past its end, and while the window reads its picture.
    size_t input = 90u << 20, memory = 120u << 20;
    STORE(&s_peak, 0);
    a = give((file_t){.memory = memory, .number = 12, .held = true}, input);
    b = give((file_t){.memory = memory, .number = 13}, input);
    until(&s_started[12]);
    assert(stays_put(&s_started[13]));
    STORE(&s_open[12], 1);
    until(&s_ended[12]);
    draw2d_surface_t s;
    assert(ops->poll(b, &s) == 0 && stays_put(&s_started[13]));
    picture(a, 12);
    assert(ops->poll(b, &s) == 0 && stays_put(&s_started[13]));
    picture(a, 12);
    ops->release(a);
    picture(b, 13);
    assert(LOAD(&s_peak) == input + memory);
    ops->release(b);
    settled();
}

static void waiting_files(void)
{
    // Their bytes are held to the same figure together.
    size_t input = 100u << 20;
    Decode *a = give((file_t){.memory = 1u << 20, .number = 20, .held = true}, input);
    Decode *b = give((file_t){.memory = 1u << 20, .number = 21, .held = true}, input);
    assert(a != NULL && b != NULL);
    assert(give((file_t){.memory = 1u << 20, .number = 22}, input) == NULL);
    Decode *c = give((file_t){.memory = 1u << 20, .number = 22}, (56u << 20));
    assert(c != NULL && give((file_t){.memory = 1, .number = 23}, HEAD) == NULL);
    STORE(&s_open[20], 1);
    picture(a, 20);
    ops->release(a);
    Decode *d = give((file_t){.memory = 1, .number = 23}, input);
    STORE(&s_open[21], 1);
    picture(b, 21);
    ops->release(b);
    picture(c, 22);
    ops->release(c);
    picture(d, 23);
    ops->release(d);
    settled();
}

// A page that leaves with its files queued, its workers busy: what it held is
// charged until a worker has come to each, and the next page's files are
// refused while there is no room beside them.
static void page_leaves_waiting(void)
{
    size_t input = 50u << 20;
    Decode *busy[WORKERS];
    for (int i = 0; i < WORKERS; i++) {
        busy[i] = give((file_t){.memory = 1, .number = 24 + i, .held = true}, HEAD);
        until(&s_started[24 + i]);
    }
    int taken = 0;
    for (int page = 0; page < 4; page++) {
        Decode *queued[2];
        for (int i = 0; i < 2; i++) queued[i] = give((file_t){.memory = 1, .number = 26}, input);
        for (int i = 0; i < 2; i++)
            if (queued[i] != NULL) {
                taken++;
                ops->release(queued[i]);
            }
        covered();
    }
    assert(taken == 5 && LOAD(&s_alive) == 5 * input + WORKERS * HEAD);
    assert(LOAD(&s_decoder.jobs) == 5 + WORKERS);
    // The count of jobs is held the same way.
    int small = 0;
    for (Decode *d; (d = give((file_t){.memory = 1, .number = 26}, HEAD)) != NULL; small++) ops->release(d);
    assert(small == MAX_JOBS - 5 - WORKERS);
    for (int i = 0; i < WORKERS; i++) {
        STORE(&s_open[24 + i], 1);
        picture(busy[i], 24 + i);
        ops->release(busy[i]);
    }
    settled();
    assert(!LOAD(&s_started[26]));
    Decode *next = give((file_t){.memory = 1, .number = 27}, input);
    picture(next, 27);
    ops->release(next);
    settled();
}

// One that leaves in the middle of a decode, and one that never takes its
// picture: neither's memory is lent before it is back.
static void page_leaves_decoding(void)
{
    size_t input = 100u << 20, memory = ALONE - input;
    Decode *runs = give((file_t){.memory = memory, .number = 28, .held = true}, input);
    until(&s_started[28]);
    ops->release(runs);
    covered();
    assert(LOAD(&s_decoder.jobs) == 1 && LOAD(&s_alive) == input);
    Decode *next = give((file_t){.memory = memory, .number = 29}, input);
    assert(next != NULL && stays_put(&s_started[29]));
    STORE(&s_open[28], 1);
    picture(next, 29);

    Decode *after = give((file_t){.memory = memory, .number = 33}, input);
    draw2d_surface_t s;
    assert(after != NULL && ops->poll(after, &s) == 0 && stays_put(&s_started[33]));
    ops->release(next);
    until(&s_ended[33]);
    Decode *last = give((file_t){.memory = memory, .number = 34}, input);
    assert(last != NULL && stays_put(&s_started[34]));
    ops->release(after);
    picture(last, 34);
    ops->release(last);
    settled();
}

static void answers(void)
{
    Decode *broken = give((file_t){.memory = 1, .number = 30, .broken = true}, HEAD);
    Decode *damaged = give((file_t){.memory = 1, .number = 31, .damaged = true}, HEAD);
    none(broken);
    none(damaged);
    none(broken);
    ops->release(broken);
    ops->release(damaged);
    settled();
    Decode *many[MAX_JOBS];
    for (int i = 0; i < MAX_JOBS; i++) many[i] = give((file_t){.memory = 1, .number = 32}, HEAD);
    assert(give((file_t){.memory = 1, .number = 32}, HEAD) == NULL);
    for (int i = MAX_JOBS; i-- > 0;) {
        picture(many[i], 32);
        ops->release(many[i]);
    }
}

// Let go of while waiting, while running, when finished and not taken, and
// when taken: the test's own allocations and the sanitizer count the rest.
static void let_go_of(void)
{
    Decode *runs = give((file_t){.memory = ALONE, .number = 40, .held = true}, HEAD);
    Decode *waits = give((file_t){.memory = ALONE, .number = 41}, HEAD);
    until(&s_started[40]);
    ops->release(waits);
    ops->release(runs);
    STORE(&s_open[40], 1);
    Decode *next = give((file_t){.memory = ALONE, .number = 42}, HEAD);
    until(&s_ended[42]);
    assert(!s_started[41]);
    ops->release(next);
    next = give((file_t){.memory = ALONE, .number = 43}, HEAD);
    picture(next, 43);
    ops->release(next);
    // One that the window still holds when it leaves.
    next = give((file_t){.memory = 1, .number = 44}, HEAD);
    until(&s_ended[44]);
    yonder_bitmap_decode_shutdown();
    ops->release(next);
    settled();
}

// A web worker's: no pool, decoded when asked for, under the same limit.
static void in_a_worker(void)
{
    const os64_dom_bitmap_decode_t *here = &yonder_bitmap_decode_here_ops;
    const struct { file_t file; size_t length; int answer; } files[] = {
        {{.memory = ALONE, .number = 50}, HEAD, 1},
        {{.memory = ALONE - 4096, .number = 51}, HEAD + 4096, 1},
        {{.memory = ALONE - 4096, .number = 52}, HEAD + 4097, -1},
        {{.memory = 0, .number = 52}, HEAD, -1},
        {{.memory = 1, .number = 53, .broken = true}, HEAD, -1},
        {{.memory = 1, .number = 54, .damaged = true}, HEAD, -1},
    };
    for (size_t i = 0; i < sizeof(files) / sizeof(*files); i++) {
        memcpy(s_room, &files[i].file, sizeof(file_t));
        void *d = here->submit(&s_owner, s_room, files[i].length);
        draw2d_surface_t s = {0};
        assert(d != NULL && !s_started[files[i].file.number]);
        assert(s_decoder.jobs == 0 && s_decoder.inputs == 0);
        assert(here->poll(d, &s) == files[i].answer && here->poll(d, &s) == files[i].answer);
        assert((s.pixels != NULL) == (files[i].answer == 1));
        here->release(d);
    }
    assert(!s_started[52]);
    memcpy(s_room, &files[0].file, sizeof(file_t));
    here->release(here->submit(&s_owner, s_room, HEAD));
    settled();
}

int main(void)
{
    alarm(60);
    s_room = calloc(1, 100u << 20);
    assert(s_room != NULL);
    yonder_bitmap_decode_init(77, 4);
    at_the_budget();
    two_at_once();
    waiting_files();
    page_leaves_waiting();
    page_leaves_decoding();
    answers();
    let_go_of();
    in_a_worker();
    free(s_room);
    puts("bitmap decode: budget, order, queued files, answers, ownership and a worker's PASS");
}
