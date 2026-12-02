// test_fetch_ring_host — the fetch pipe's byte ring (userland/apps/yonder/
// fetch_ring.c) against a model, a plain array of every byte ever put.
// Random puts, takes and grows, at random sizes, through many wraps: every
// byte taken must be the model's next, the spans must stay inside the
// buffer and never cross the other side, and a grow must keep every unread
// byte at its count's place. Driven by tools/test_fetch_ring_host.sh.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fetch_ring.h"

static unsigned s_checks, s_failed;
#define CHECK(cond, ...)                                                                                       \
    do {                                                                                                       \
        s_checks++;                                                                                            \
        if (!(cond)) {                                                                                         \
            s_failed++;                                                                                        \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                        \
            printf(__VA_ARGS__);                                                                               \
            printf("\n");                                                                                      \
        }                                                                                                      \
    } while (0)

static uint64_t s_seed = 0x9e3779b97f4a7c15ull;
static uint64_t rnd(void)
{
    s_seed ^= s_seed << 13;
    s_seed ^= s_seed >> 7;
    s_seed ^= s_seed << 17;
    return s_seed;
}

// The byte at count i, as the writer puts it.
static uint8_t byte_at(uint64_t i)
{
    return (uint8_t)(i * 131 + (i >> 8));
}

static void fixed_cases(void)
{
    yonder_fetch_ring_t g = {0};
    size_t at;
    CHECK(yonder_fetch_ring_free_span(&g, &at) == 0 && yonder_fetch_ring_unread_span(&g, 99, &at) == 0,
          "no buffer: no span either way");
    g.cap = 8;
    CHECK(yonder_fetch_ring_free_span(&g, &at) == 8 && at == 0, "empty: the whole buffer is free");
    yonder_fetch_ring_put(&g, 6);
    CHECK(yonder_fetch_ring_free_span(&g, &at) == 2 && at == 6, "the writer's span runs to the end");
    CHECK(yonder_fetch_ring_unread_span(&g, 99, &at) == 6 && at == 0, "the reader's span is what was put");
    CHECK(yonder_fetch_ring_unread_span(&g, 4, &at) == 4, "at most what the reader asks for");
    yonder_fetch_ring_take(&g, 5);
    yonder_fetch_ring_put(&g, 2);
    CHECK(yonder_fetch_ring_free_span(&g, &at) == 5 && at == 0, "after the wrap, free up to the reader (5 of 8)");
    CHECK(yonder_fetch_ring_unread_span(&g, 99, &at) == 3 && at == 5, "unread to the end only, a wrap left");
    yonder_fetch_ring_take(&g, 3);
    CHECK(yonder_fetch_ring_unread(&g) == 0 && yonder_fetch_ring_unread_span(&g, 99, &at) == 0,
          "all taken: nothing unread");
    yonder_fetch_ring_put(&g, 8);
    CHECK(yonder_fetch_ring_free_span(&g, &at) == 0, "full: no free span");
    // A grow from 8 to 16 with the unread bytes counted 8 to 16, which sit
    // at 0..7 in the old buffer and go to 8..15 in the new.
    yonder_fetch_ring_move_t m[3];
    int n = yonder_fetch_ring_grow_plan(&g, g.r, 16, m);
    CHECK(n == 1 && m[0].from == 0 && m[0].to == 8 && m[0].len == 8, "a grow puts each byte at its count's place");
    // A grow that is not a doubling, where the new buffer wraps where the
    // old one does not: 8 to 12, the unread counted 5 to 13.
    g = (yonder_fetch_ring_t){.r = 5, .w = 13, .cap = 8};
    n = yonder_fetch_ring_grow_plan(&g, g.r, 12, m);
    CHECK(n == 3 && m[0].from == 5 && m[0].to == 5 && m[0].len == 3 && m[1].from == 0 && m[1].to == 8 &&
              m[1].len == 4 && m[2].from == 4 && m[2].to == 0 && m[2].len == 1,
          "a grow to 12 wraps at the new end: three moves");
}

// The size a full ring grows to (yonder_fetch_ring_grow_size).
static void grow_sizes(void)
{
    const size_t win = 16u << 20;
    yonder_fetch_ring_t g = {.r = 0, .w = 65536, .cap = 65536};
    CHECK(yonder_fetch_ring_grow_size(&g, -1, win) == 262144, "no length: four times (%zu)",
          yonder_fetch_ring_grow_size(&g, -1, win));
    CHECK(yonder_fetch_ring_grow_size(&g, 1000000, win) == 1003520,
          "a length: the room for the rest of the body, to 4 KiB (%zu)", yonder_fetch_ring_grow_size(&g, 1000000, win));
    g.r = 40000;
    g.w = 40000 + 65536;
    CHECK(yonder_fetch_ring_grow_size(&g, 1000000, win) == 962560,
          "what the reader has taken is not room it needs: length - taken (%zu)",
          yonder_fetch_ring_grow_size(&g, 1000000, win));
    CHECK(yonder_fetch_ring_grow_size(&g, 100000, win) == 262144,
          "a length no more than the ring holds (the body outran it): four times");
    CHECK(yonder_fetch_ring_grow_size(&g, 40000 + 65535, win) == 262144, "a byte less than the ring: four times");
    CHECK(yonder_fetch_ring_grow_size(&g, 40000 + 65536, win) == 69632,
          "exactly the ring (the body is in, the read that finds its end needs a byte): the next 4 KiB");
    g = (yonder_fetch_ring_t){.r = 0, .w = 65536, .cap = 65536};
    CHECK(yonder_fetch_ring_grow_size(&g, 102400, win) == 106496,
          "a rest of 100 KiB: a byte past it, so its last byte leaves room (%zu)",
          yonder_fetch_ring_grow_size(&g, 102400, win));
    CHECK(yonder_fetch_ring_grow_size(&g, (int64_t)1 << 40, win) == win, "a length past the window: the window");
    g = (yonder_fetch_ring_t){.r = 0, .w = 2u << 20, .cap = 2u << 20};
    CHECK(yonder_fetch_ring_grow_size(&g, -1, win) == 8u << 20, "2 MiB, no length: 8 MiB, under the window (%zu)",
          yonder_fetch_ring_grow_size(&g, -1, win));
    g = (yonder_fetch_ring_t){.r = 0, .w = 4u << 20, .cap = 4u << 20};
    CHECK(yonder_fetch_ring_grow_size(&g, -1, win) == win, "a quarter of the window, four times: the window");
    g = (yonder_fetch_ring_t){.r = 0, .w = (4u << 20) + 4096, .cap = (4u << 20) + 4096};
    CHECK(yonder_fetch_ring_grow_size(&g, -1, win) == win, "past a quarter of the window: held to the window (%zu)",
          yonder_fetch_ring_grow_size(&g, -1, win));
    g = (yonder_fetch_ring_t){.r = 0, .w = 12u << 20, .cap = 12u << 20};
    CHECK(yonder_fetch_ring_grow_size(&g, -1, win) == win, "four times past the window stops at it");
    // A lagging body with no length whose ring must reach 4 MiB, each grow
    // copying the full ring (a site's largest: six grows and 4,128,768
    // bytes copied while the ring doubled).
    size_t ring = 65536, grows = 0;
    uint64_t copied = 0;
    while (ring < (4u << 20)) {
        g = (yonder_fetch_ring_t){.r = 0, .w = ring, .cap = ring};
        copied += ring;
        ring = yonder_fetch_ring_grow_size(&g, -1, win);
        grows++;
    }
    CHECK(ring == 4u << 20 && grows == 3 && copied == 65536 + 262144 + 1048576,
          "64 KiB to 4 MiB with no length: %zu grows, %llu bytes copied", grows, (unsigned long long)copied);
}

// One random run: a buffer of `cap0`, grown until it reaches `max_cap`.
static void random_run(size_t cap0, size_t max_cap, int steps)
{
    yonder_fetch_ring_t g = {.cap = cap0};
    uint8_t *buf = malloc(cap0);
    uint64_t put = 0, taken = 0;
    for (int s = 0; s < steps; s++) {
        uint64_t what = rnd() % 10;
        size_t at;
        if (what < 4) {
            size_t span = yonder_fetch_ring_free_span(&g, &at);
            CHECK(at < g.cap || span == 0, "the free span starts inside the buffer");
            CHECK(at + span <= g.cap, "the free span ends inside the buffer");
            CHECK(span <= g.cap - yonder_fetch_ring_unread(&g), "the free span never reaches unread bytes");
            size_t n = span != 0 ? (size_t)(rnd() % span) + 1 : 0;
            for (size_t k = 0; k < n; k++)
                buf[at + k] = byte_at(put + k);
            yonder_fetch_ring_put(&g, n);
            put += n;
        } else if (what < 8) {
            size_t max = (size_t)(rnd() % (g.cap + 3)) + 1;
            size_t span = yonder_fetch_ring_unread_span(&g, max, &at);
            CHECK(span <= max && at + span <= g.cap, "the unread span is inside the buffer and the ask");
            CHECK(span <= yonder_fetch_ring_unread(&g), "the unread span never passes the writer");
            size_t n = span != 0 ? (size_t)(rnd() % span) + 1 : 0;
            int bad = 0;
            for (size_t k = 0; k < n; k++)
                bad += buf[at + k] != byte_at(taken + k);
            CHECK(bad == 0, "every byte taken is the model's next (%d wrong at count %llu)", bad,
                  (unsigned long long)taken);
            yonder_fetch_ring_take(&g, n);
            taken += n;
        } else if (g.cap < max_cap && (what == 9 || yonder_fetch_ring_unread(&g) == g.cap)) {
            // A grow, its copy made from a reader place a little behind the
            // true one (bytes taken while it copied are copied for nothing).
            uint64_t from = g.r - (g.r > 0 && rnd() % 2 ? rnd() % (g.r < 5 ? g.r : 5) : 0);
            if (g.w - from > g.cap)
                from = g.r;
            // Four times or twice, as the pipe grows with no length and
            // with one; now and then by a half, where the new buffer can
            // wrap inside an old span.
            uint64_t kind = rnd() % 3;
            size_t new_cap = kind == 0 ? g.cap + g.cap / 2 : kind == 1 ? g.cap * 2 : g.cap * 4;
            uint8_t *bigger = malloc(new_cap);
            memset(bigger, 0xEE, new_cap);
            yonder_fetch_ring_move_t m[3];
            int moves = yonder_fetch_ring_grow_plan(&g, from, new_cap, m);
            size_t total = 0;
            for (int k = 0; k < moves; k++) {
                CHECK(m[k].from + m[k].len <= g.cap && m[k].to + m[k].len <= new_cap, "a move stays inside");
                memcpy(bigger + m[k].to, buf + m[k].from, m[k].len);
                total += m[k].len;
            }
            CHECK(moves <= 3 && total == (size_t)(g.w - from), "a grow moves every byte from its start, in three moves at most");
            free(buf);
            buf = bigger;
            g.cap = new_cap;
        }
        CHECK(g.r <= g.w && g.w - g.r <= g.cap, "the counts hold: read <= written <= read + cap");
    }
    // Drain: everything put comes out, in order.
    for (;;) {
        size_t at, span = yonder_fetch_ring_unread_span(&g, (size_t)-1, &at);
        if (span == 0)
            break;
        int bad = 0;
        for (size_t k = 0; k < span; k++)
            bad += buf[at + k] != byte_at(taken + k);
        CHECK(bad == 0, "the drain's bytes are the model's");
        yonder_fetch_ring_take(&g, span);
        taken += span;
    }
    CHECK(taken == put, "every byte put was taken (%llu of %llu)", (unsigned long long)taken, (unsigned long long)put);
    free(buf);
}

int main(void)
{
    fixed_cases();
    grow_sizes();
    for (int run = 0; run < 400; run++)
        random_run((size_t)1 << (rnd() % 5 + 1), (size_t)1 << (rnd() % 4 + 6), 4000);
    random_run(4096, 65536, 200000);
    printf("%s fetch ring: %u checks, %u failed\n", s_failed ? "FAIL" : "PASS", s_checks, s_failed);
    return s_failed != 0;
}
