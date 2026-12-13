// test_fetch_pipe_host — the fetch pipe's ring with its two sides on two
// threads (userland/apps/yonder/fetch_pipe.c; kit FETCH_RING_DESIGN_STATE.md),
// driven by tools/test_fetch_pipe_host.sh under ThreadSanitizer and under
// ASan/UBSan:
//  1  A WRITER AND A READER at once, megabytes in random spans and random
//     borrows, the reader now quick and now slow: every byte arrives in
//     order, the ring grows from its birth, and it never holds more than
//     the window.
//  2  A GROW WHILE A SPAN IS BORROWED: the old buffer is retired, the span
//     still reads its bytes (ASan would see a freed one), and the give-back
//     frees it.
//  3  A SECOND GROW ASKED WHILE A RETIRED BUFFER'S SPAN IS STILL BORROWED:
//     the writer waits, and goes on once the span is given back.
//  4  A RELEASE WITH A SPAN BORROWED: the writer lets go while the reader
//     holds a span; the span stays good until the reader's own release.
//  5  THE BIRTH follows a small Content-Length, a byte past it at least.
//  6  THE FIRST GROW, from the body's length: a reader that keeps up never
//     grows the ring; one that lags, with a length, grows it once, to the
//     rest of the body, copying no more than the 64 KiB birth, and the
//     lend for the read that finds the end needs no grow, even when the
//     rest was a multiple of 4 KiB; with a length the body outruns, it
//     grows four times past it; with none, four times at each grow. The
//     counts say which bodies had a length.
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "fetch_pipe.h"

static unsigned s_checks, s_failed;
#define CHECK(cond, ...)                                                                                       \
    do {                                                                                                       \
        __atomic_add_fetch(&s_checks, 1, __ATOMIC_RELAXED);                                                    \
        if (!(cond)) {                                                                                         \
            __atomic_add_fetch(&s_failed, 1, __ATOMIC_RELAXED);                                                \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                        \
            printf(__VA_ARGS__);                                                                               \
            printf("\n");                                                                                      \
        }                                                                                                      \
    } while (0)

static long live;
void *os64_malloc(size_t size)
{
    void *at = malloc(size != 0 ? size : 1);
    if (at != NULL)
        __atomic_add_fetch(&live, 1, __ATOMIC_RELAXED);
    return at;
}
void *os64_calloc(size_t count, size_t size)
{
    void *at = os64_malloc(count * size);
    if (at != NULL)
        memset(at, 0, count * size);
    return at;
}
void os64_free(void *ptr)
{
    if (ptr != NULL)
        __atomic_sub_fetch(&live, 1, __ATOMIC_RELAXED);
    free(ptr);
}
void os64_yield(void)
{
    sched_yield();
}
static unsigned s_sleeps;
int64_t os64_sleep(uint64_t ms)
{
    __atomic_add_fetch(&s_sleeps, 1, __ATOMIC_RELAXED);
    usleep((useconds_t)(ms * 1000));
    return 0;
}

static uint8_t byte_at(uint64_t i)
{
    return (uint8_t)(i * 131 + (i >> 9));
}

// `n` bytes from count `from` put as the writer does. False when nothing
// was lent.
static bool put(yonder_fetch_pipe_t *p, uint64_t from, size_t n)
{
    while (n > 0) {
        size_t room;
        uint8_t *at = yonder_fetch_pipe_lend(p, &room, NULL, NULL);
        if (at == NULL)
            return false;
        size_t step = room < n ? room : n;
        for (size_t k = 0; k < step; k++)
            at[k] = byte_at(from + k);
        yonder_fetch_pipe_commit(p, step);
        from += step;
        n -= step;
    }
    return true;
}

static void no_ring(void *ctx)
{
    (void)ctx;
}

// ---------------------------------------------------------------- case 1

#define TOTAL ((uint64_t)40 * 1024 * 1024)

typedef struct {
    yonder_fetch_pipe_t *p;
    uint64_t seed;
} side_t;

static uint64_t rnd(uint64_t *s)
{
    *s ^= *s << 13;
    *s ^= *s >> 7;
    *s ^= *s << 17;
    return *s;
}

static void *writer(void *arg)
{
    side_t *w = arg;
    uint64_t at = 0;
    while (at < TOTAL) {
        size_t n = (size_t)(rnd(&w->seed) % 70000) + 1;
        if (n > TOTAL - at)
            n = (size_t)(TOTAL - at);
        if (!put(w->p, at, n))
            break;
        at += n;
    }
    yonder_fetch_pipe_end(w->p, at == TOTAL);
    yonder_fetch_pipe_release(w->p);
    return NULL;
}

static void two_threads(void)
{
    yonder_fetch_pipe_t *p = yonder_fetch_pipe_new(no_ring, NULL);
    side_t w = {p, 0x1234567u};
    pthread_t t;
    pthread_create(&t, NULL, writer, &w);
    uint64_t got = 0, seed = 0x9876543u, most = 0;
    int bad = 0;
    for (;;) {
        size_t n;
        const uint8_t *bytes = yonder_fetch_pipe_borrow(p, (size_t)(rnd(&seed) % YONDER_FETCH_PIPE_CHUNK_MAX) + 1, &n);
        if (bytes == NULL) {
            yonder_fetch_pipe_state_t st;
            yonder_fetch_pipe_look(p, &st);
            if (st.ended && st.unread == 0)
                break;
            sched_yield();
            continue;
        }
        size_t take = (size_t)(rnd(&seed) % n) + 1;
        for (size_t k = 0; k < take; k++)
            bad += bytes[k] != byte_at(got + k);
        yonder_fetch_pipe_give_back(p, take);
        got += take;
        yonder_fetch_pipe_state_t st;
        yonder_fetch_pipe_look(p, &st);
        if (st.unread > most)
            most = st.unread;
        // Now and then slow, so the writer fills the ring and grows it.
        if (rnd(&seed) % 4000 == 0)
            usleep(20 * 1000);
    }
    pthread_join(t, NULL);
    yonder_fetch_pipe_counts_t c;
    yonder_fetch_pipe_counts(p, &c);
    yonder_fetch_pipe_state_t st;
    yonder_fetch_pipe_look(p, &st);
    CHECK(bad == 0 && got == TOTAL && st.ok, "two threads: every byte in order (%d wrong, %llu of %llu)", bad,
          (unsigned long long)got, (unsigned long long)TOTAL);
    CHECK(c.allocations > 1 && c.big == 0 && most <= YONDER_FETCH_PIPE_WINDOW,
          "two threads: the ring grew (%u allocations), no piece of 128 KiB, never past the window (%llu)",
          c.allocations, (unsigned long long)most);
    yonder_fetch_pipe_release(p);
}

// ---------------------------------------------------------------- cases 2 to 5

static void grow_while_borrowed(void)
{
    yonder_fetch_pipe_t *p = yonder_fetch_pipe_new(no_ring, NULL);
    yonder_fetch_pipe_expect(p, 4000);              // born at 4 KiB
    CHECK(put(p, 0, 4096), "the birth: 4 KiB filled");
    size_t n;
    const uint8_t *span = yonder_fetch_pipe_borrow(p, 100, &n);
    CHECK(span != NULL && n == 100, "a span borrowed");
    CHECK(put(p, 4096, 4096), "a full ring grows under a borrowed span");
    int bad = 0;
    for (size_t k = 0; k < n; k++)
        bad += span[k] != byte_at(k);
    CHECK(bad == 0, "the borrowed span still reads its bytes in the retired buffer");
    yonder_fetch_pipe_give_back(p, n);
    uint64_t got = n;
    const uint8_t *b;
    while ((b = yonder_fetch_pipe_borrow(p, 1000, &n)) != NULL) {
        for (size_t k = 0; k < n; k++)
            bad += b[k] != byte_at(got + k);
        yonder_fetch_pipe_give_back(p, n);
        got += n;
    }
    yonder_fetch_pipe_counts_t c;
    yonder_fetch_pipe_counts(p, &c);
    CHECK(bad == 0 && got == 8192 && c.allocations == 2 && c.copied == 4096,
          "after the grow every byte in order (%llu), two allocations, the unread copied once",
          (unsigned long long)got);
    yonder_fetch_pipe_release(p);
    yonder_fetch_pipe_release(p);
}

typedef struct {
    yonder_fetch_pipe_t *p;
    int done;
} filler_t;

static void *fill_twice(void *arg)
{
    filler_t *f = arg;
    // Beside the 4 KiB the ring was born full of: 12 KiB fill the first
    // grow's 16 KiB (four times, made under the borrow), and the last 4 KiB
    // need a second grow while the first's buffer is retired.
    bool ok = put(f->p, 0, 16384);
    __atomic_store_n(&f->done, ok ? 1 : -1, __ATOMIC_RELEASE);
    return NULL;
}

static void second_grow_waits(void)
{
    yonder_fetch_pipe_t *p = yonder_fetch_pipe_new(no_ring, NULL);
    yonder_fetch_pipe_expect(p, 4000);
    CHECK(put(p, 0, 4096), "born full");
    size_t n;
    const uint8_t *span = yonder_fetch_pipe_borrow(p, 10, &n);
    CHECK(span != NULL && n == 10, "a span borrowed in the first buffer");
    filler_t f = {p, 0};
    // The thread puts from count 0 again: only the counts matter here, and
    // nothing reads the bytes past the borrowed span until the end.
    pthread_t t;
    pthread_create(&t, NULL, fill_twice, &f);
    usleep(150 * 1000);
    CHECK(__atomic_load_n(&f.done, __ATOMIC_ACQUIRE) == 0,
          "a second grow while the first's buffer is retired and borrowed: the writer waits");
    yonder_fetch_pipe_give_back(p, n);
    // Nothing read for a while: the writer, its wait over, finds the ring
    // full and grows it, rather than finding room the reader made.
    usleep(100 * 1000);
    // Read on so the writer can finish.
    for (int i = 0; i < 2000 && __atomic_load_n(&f.done, __ATOMIC_ACQUIRE) == 0; i++) {
        const uint8_t *b = yonder_fetch_pipe_borrow(p, 4096, &n);
        if (b != NULL)
            yonder_fetch_pipe_give_back(p, n);
        else
            usleep(1000);
    }
    pthread_join(t, NULL);
    yonder_fetch_pipe_counts_t c;
    yonder_fetch_pipe_counts(p, &c);
    CHECK(f.done == 1 && c.allocations >= 3, "once the span is back the writer grows again and finishes (%u)",
          c.allocations);
    yonder_fetch_pipe_release(p);
    yonder_fetch_pipe_release(p);
}

static void release_with_a_span(void)
{
    yonder_fetch_pipe_t *p = yonder_fetch_pipe_new(no_ring, NULL);
    CHECK(put(p, 0, 1000), "some bytes");
    yonder_fetch_pipe_end(p, true);
    size_t n;
    const uint8_t *span = yonder_fetch_pipe_borrow(p, 1000, &n);
    yonder_fetch_pipe_release(p);                    // the writer's side
    int bad = 0;
    for (size_t k = 0; span != NULL && k < n; k++)
        bad += span[k] != byte_at(k);
    CHECK(span != NULL && n == 1000 && bad == 0, "the writer let go: the borrowed span still reads");
    yonder_fetch_pipe_give_back(p, n);
    yonder_fetch_pipe_release(p);                    // the reader's: frees it all
}

static void birth_follows_the_length(void)
{
    yonder_fetch_pipe_t *p = yonder_fetch_pipe_new(no_ring, NULL);
    yonder_fetch_pipe_expect(p, 300);
    size_t room;
    CHECK(yonder_fetch_pipe_lend(p, &room, NULL, NULL) != NULL && room == 4096,
          "a 300-byte body: a ring of the floor, 4 KiB (%zu)", room);
    yonder_fetch_pipe_release(p);
    yonder_fetch_pipe_release(p);
    p = yonder_fetch_pipe_new(no_ring, NULL);
    yonder_fetch_pipe_expect(p, 8192);
    CHECK(yonder_fetch_pipe_lend(p, &room, NULL, NULL) != NULL && room == 16384,
          "an 8,192-byte body: past it, 16 KiB, so the read at its end has room (%zu)", room);
    yonder_fetch_pipe_release(p);
    yonder_fetch_pipe_release(p);
    p = yonder_fetch_pipe_new(no_ring, NULL);
    yonder_fetch_pipe_expect(p, 20000);
    CHECK(yonder_fetch_pipe_lend(p, &room, NULL, NULL) != NULL && room == 32768, "a 20,000-byte body: 32 KiB (%zu)",
          room);
    yonder_fetch_pipe_release(p);
    yonder_fetch_pipe_release(p);
    p = yonder_fetch_pipe_new(no_ring, NULL);
    yonder_fetch_pipe_expect(p, -1);
    CHECK(yonder_fetch_pipe_lend(p, &room, NULL, NULL) != NULL && room == 65536, "no length: 64 KiB (%zu)", room);
    yonder_fetch_pipe_release(p);
    yonder_fetch_pipe_release(p);
}

// Take everything unread, checking each byte against its count.
static uint64_t drain(yonder_fetch_pipe_t *p, uint64_t from)
{
    for (;;) {
        size_t n;
        const uint8_t *at = yonder_fetch_pipe_borrow(p, (size_t)1 << 20, &n);
        if (at == NULL || n == 0)
            return from;
        size_t bad = 0;
        for (size_t k = 0; k < n; k++)
            bad += at[k] != byte_at(from + k);
        CHECK(bad == 0, "drain: %zu bytes wrong from %llu", bad, (unsigned long long)from);
        yonder_fetch_pipe_give_back(p, n);
        from += n;
    }
}

static yonder_fetch_pipe_counts_t lagging(int64_t length, size_t total)
{
    yonder_fetch_pipe_t *p = yonder_fetch_pipe_new(no_ring, NULL);
    yonder_fetch_pipe_expect(p, length);
    CHECK(put(p, 0, total), "lagging: the writer puts %zu bytes with nothing read", total);
    // The lend before the read that finds the end, as stream_body makes it.
    size_t room;
    CHECK(yonder_fetch_pipe_lend(p, &room, NULL, NULL) != NULL && room > 0, "lagging: room for the read at the end");
    yonder_fetch_pipe_end(p, true);
    CHECK(drain(p, 0) == total, "lagging: every byte arrives");
    yonder_fetch_pipe_counts_t c;
    yonder_fetch_pipe_counts(p, &c);
    yonder_fetch_pipe_release(p);
    yonder_fetch_pipe_release(p);
    return c;
}

static void first_grow(void)
{
    // A reader that keeps up: half the ring at a time, all of it read.
    yonder_fetch_pipe_t *p = yonder_fetch_pipe_new(no_ring, NULL);
    yonder_fetch_pipe_expect(p, 4 << 20);
    uint64_t at = 0, read = 0;
    while (at < (4u << 20)) {
        CHECK(put(p, at, 32768), "keeps up: put");
        at += 32768;
        read = drain(p, read);
    }
    yonder_fetch_pipe_counts_t c;
    yonder_fetch_pipe_counts(p, &c);
    CHECK(read == at && c.grows == 0 && c.allocations == 1 && c.copied == 0 && c.length,
          "keeps up: 4 MiB through the 64 KiB birth, %u grows, %llu copied", c.grows, (unsigned long long)c.copied);
    yonder_fetch_pipe_release(p);
    yonder_fetch_pipe_release(p);

    c = lagging(1000000, 1000000);
    CHECK(c.grows == 1 && c.copied <= 65536 && c.allocations == 2 && c.length,
          "lags with a length: %u grows (one), %llu copied (at most the birth)", c.grows, (unsigned long long)c.copied);
    c = lagging(100 * 1024, 100 * 1024);
    CHECK(c.grows == 1 && c.copied == 65536,
          "lags with a length a multiple of 4 KiB: still one grow, the read at the end needing none (%u grows, %llu "
          "copied)", c.grows, (unsigned long long)c.copied);
    c = lagging(100 * 1024, 300 * 1024);
    CHECK(c.grows == 2 && c.copied == 65536 + 106496,
          "lags past a length the body outran: the jump to it, then four times (%u grows, %llu copied)", c.grows,
          (unsigned long long)c.copied);
    c = lagging(-1, 300 * 1024);
    CHECK(c.grows == 2 && c.copied == 65536 + 262144 && !c.length,
          "lags with no length: four times at a grow (%u grows, %llu copied)", c.grows, (unsigned long long)c.copied);
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    grow_while_borrowed();
    second_grow_waits();
    release_with_a_span();
    birth_follows_the_length();
    first_grow();
    two_threads();
    CHECK(live == 0, "nothing leaked (%ld blocks live)", live);
    printf("%s fetch pipe: %u checks, %u failed\n", s_failed ? "FAIL" : "PASS", s_checks, s_failed);
    return s_failed != 0;
}
