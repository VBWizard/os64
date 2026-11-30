// test_user_refusal_host — the user-copy check's refusal ring and its line
// (kernel/src/user_refusal.c), driven by tools/test_user_refusal_host.sh
// under ThreadSanitizer and ASan/UBSan:
//  1  the last USER_REFUSAL_KEEP kept, most recent first, through a wrap;
//  2  the counts, and the since-last-read count a read clears;
//  3  a slot another writer holds: the refusal is dropped and counted, and
//     a reader leaves a slot being written out;
//  4  the line: every field, the walk's entries and where it stopped, the
//     second walk's word, a cut at the buffer's end;
//  5  writers on four threads and a reader at once: every record read is
//     whole (its fields agree with each other) and none is read twice.
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "user_refusal.h"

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

// A refusal whose every field follows from `k`, so a record read whole
// can be told from one read half written.
static user_refusal_t made(uint64_t k)
{
    user_refusal_t r = {
        .at_us = 1000000 * k + 7, .cpu = k % 8, .task = 100 + k, .thread = 200 + k, .owner = 100 + k,
        .syscall = (int64_t)(k % 90),
        .door = (uint8_t)(k % 4), .test = (uint8_t)(k % 7), .second = (uint8_t)(k % 3), .for_write = k % 2,
        .addr = 0x7000000000ull + k * 16, .length = k * 3, .page = (0x7000000000ull + k * 16) & ~0xFFFull,
        .walked = (uint8_t)(k % 5),
    };
    for (int i = 0; i < 4; i++)
        r.walk[i] = k * 4 + (uint64_t)i;
    snprintf(r.name, sizeof(r.name), "t%llu", (unsigned long long)k);
    return r;
}

static bool whole(const user_refusal_t *r)
{
    uint64_t k = r->task - 100;
    user_refusal_t m = made(k);
    return memcmp(&m, r, sizeof(m)) == 0;
}

static void ring_cases(void)
{
    static user_refusal_ring_t ring;
    memset(&ring, 0, sizeof(ring));
    static user_refusal_t out[USER_REFUSAL_KEEP];
    CHECK(user_refusal_snapshot(&ring, out, USER_REFUSAL_KEEP) == 0, "nothing yet");
    for (uint64_t k = 0; k < 5; k++) {
        user_refusal_t r = made(k);
        user_refusal_push(&ring, &r);
    }
    size_t n = user_refusal_snapshot(&ring, out, USER_REFUSAL_KEEP);
    CHECK(n == 5 && out[0].task == 104 && out[4].task == 100 && whole(&out[2]), "five, most recent first");
    CHECK(user_refusal_snapshot(&ring, out, 2) == 2 && out[0].task == 104 && out[1].task == 103,
          "at most what the reader asks for, the most recent");
    for (uint64_t k = 5; k < 100; k++) {
        user_refusal_t r = made(k);
        user_refusal_push(&ring, &r);
    }
    n = user_refusal_snapshot(&ring, out, USER_REFUSAL_KEEP);
    bool order = n == USER_REFUSAL_KEEP;
    for (size_t i = 0; i < n; i++)
        order = order && out[i].task == 100 + 99 - i && whole(&out[i]);
    CHECK(order, "after a wrap, the last %d kept, most recent first (%zu)", USER_REFUSAL_KEEP, n);
    uint64_t total, since, dropped;
    user_refusal_counts(&ring, &total, &since, &dropped);
    CHECK(total == 100 && since == 100 && dropped == 0, "counted: 100, 100 since last read, none dropped");
    user_refusal_counts(&ring, &total, &since, &dropped);
    CHECK(total == 100 && since == 0, "a read clears the since-last-read count");

    // A slot another writer holds (its stamp odd): the refusal that falls on
    // it is dropped, and the reader leaves that slot out.
    uint64_t next = ring.next;
    user_refusal_slot_t *busy = &ring.slot[next % USER_REFUSAL_KEEP];
    uint64_t was = busy->stamp;
    busy->stamp = was | 1;
    user_refusal_t r = made(100);
    user_refusal_push(&ring, &r);
    user_refusal_counts(&ring, &total, &since, &dropped);
    CHECK(total == 101 && dropped == 1, "a held slot: the refusal is dropped and counted");
    n = user_refusal_snapshot(&ring, out, USER_REFUSAL_KEEP);
    bool skipped = true;
    for (size_t i = 0; i < n; i++)
        skipped = skipped && out[i].task != 100 + 100 && out[i].task != 100 + (next - USER_REFUSAL_KEEP);
    CHECK(skipped && n == USER_REFUSAL_KEEP - 1, "the reader leaves the slot being written out (%zu)", n);
    busy->stamp = was;

    // A writer that stalled between taking sequence 0 and claiming its slot,
    // while the ring went round and sequence 32 was published there: its
    // late claim is dropped, and the newer record stays.
    static user_refusal_ring_t round;
    memset(&round, 0, sizeof(round));
    user_refusal_t newer = made(32);
    round.slot[0].r = newer;
    round.slot[0].stamp = 2 * (32 + 1);
    round.next = 0;                 // the stalled writer's sequence
    user_refusal_t older = made(0);
    user_refusal_push(&round, &older);
    user_refusal_counts(&round, &total, &since, &dropped);
    CHECK(dropped == 1 && round.slot[0].stamp == 2 * (32 + 1) && round.slot[0].r.task == 132,
          "a stalled writer finding a newer record is dropped, not written over it");
}

static void line_cases(void)
{
    user_refusal_t r = {
        .at_us = 12345678, .cpu = 3, .task = 41, .thread = 7, .owner = 41, .syscall = 54, .door = USER_REFUSAL_COPY_OUT,
        .test = USER_REFUSAL_NO_MAPPING, .second = USER_REFUSAL_SECOND_REACHABLE, .for_write = true,
        .addr = 0x7ffdfe0, .length = 8, .page = 0x7ffd000, .walked = 3,
        .walk = {0x1000067, 0x2000067, 0x3000066, 0},
    };
    char line[400];
    size_t n = user_refusal_format(&r, "yonder", line, sizeof(line));
    CHECK(n == strlen(line), "the length is the line's");
    CHECK(strstr(line, "12.345678 s cpu 3 task 41 yonder thread 7 call 54 copy-out write 0x0000000007ffdfe0 len 8: "
                       "no mapping covers it\n") == line,
          "the refusal's line: %s", line);
    CHECK(strstr(line, "  page 0x0000000007ffd000 walk pml4=0x0000000001000067 pdpt=0x0000000002000067 "
                       "pd=0x0000000003000066 (stopped there); second walk: REACHABLE\n") != NULL,
          "the walk's line: the entries read, where it stopped, the second walk");
    r.walked = 4;
    r.second = USER_REFUSAL_SECOND_STILL_NO;
    user_refusal_format(&r, "yonder", line, sizeof(line));
    CHECK(strstr(line, "pt=0x0000000000000000 (read to the leaf); second walk: still not reachable") != NULL,
          "a walk read to the leaf, and a second walk still no");
    r.walked = 0;
    r.second = USER_REFUSAL_SECOND_NONE;
    r.door = USER_REFUSAL_NULL;
    r.test = USER_REFUSAL_IS_NULL;
    r.addr = 0;
    r.syscall = -1;
    user_refusal_format(&r, "a\\x20b", line, sizeof(line));
    CHECK(strstr(line, "task 41 a\\x20b thread 7 call -1 null write 0x0000000000000000 len 8: null pointer\n") != NULL &&
              strstr(line, "walk") == NULL,
          "a NULL refusal: no walk line, the name as handed: %s", line);
    r.owner = 43;
    user_refusal_format(&r, "yonder", line, sizeof(line));
    CHECK(strstr(line, "thread 7 OF TASK 43 call") != NULL, "a thread of another task than the walked one, said: %s",
          line);
    r.owner = 41;
    // The worst case: every number at its widest, a name escaped to four
    // bytes a byte, the walk read to the leaf and a second walk.
    user_refusal_t worst = {
        .at_us = UINT64_MAX, .cpu = UINT64_MAX, .task = UINT64_MAX, .thread = UINT64_MAX, .owner = UINT64_MAX - 1,
        .syscall = INT64_MIN, .door = USER_REFUSAL_COPY_OUT, .test = USER_REFUSAL_CEILING,
        .second = USER_REFUSAL_SECOND_STILL_NO, .for_write = true, .addr = UINT64_MAX, .length = UINT64_MAX,
        .page = UINT64_MAX, .walked = 4, .walk = {UINT64_MAX, UINT64_MAX, UINT64_MAX, UINT64_MAX},
    };
    char escaped[4 * USER_REFUSAL_NAME + 1];
    for (int i = 0; i < 4 * USER_REFUSAL_NAME; i += 4)
        memcpy(escaped + i, "\\x20", 4);
    escaped[4 * USER_REFUSAL_NAME] = '\0';
    char big[USER_REFUSAL_LINE_MAX];
    n = user_refusal_format(&worst, escaped, big, sizeof(big));
    CHECK(n + 1 < sizeof(big) && big[n - 1] == '\n' && strstr(big, "second walk: still not reachable\n") != NULL,
          "the worst case fits USER_REFUSAL_LINE_MAX whole (%zu)", n);
    char small[20];
    n = user_refusal_format(&r, "yonder", small, sizeof(small));
    CHECK(n == sizeof(small) - 1 && small[sizeof(small) - 1] == '\0', "cut at the buffer's end, terminated");
    CHECK(user_refusal_format(&r, "yonder", small, 0) == 0, "no room: nothing written");
    for (uint8_t d = 0; d < 4; d++)
        CHECK(strcmp(user_refusal_door_name(d), "?") != 0, "door %u named", d);
    for (uint8_t t = 0; t < 7; t++)
        CHECK(strcmp(user_refusal_test_name(t), "?") != 0, "test %u named", t);
}

// ---------------------------------------------------------------- threads

static user_refusal_ring_t s_ring;
static uint64_t s_made;

static void *writer(void *arg)
{
    (void)arg;
    for (int i = 0; i < 40000; i++) {
        uint64_t k = __atomic_fetch_add(&s_made, 1, __ATOMIC_RELAXED);
        user_refusal_t r = made(k);
        user_refusal_push(&s_ring, &r);
    }
    return NULL;
}

static void thread_cases(void)
{
    pthread_t t[4];
    for (int i = 0; i < 4; i++)
        pthread_create(&t[i], NULL, writer, NULL);
    static user_refusal_t out[USER_REFUSAL_KEEP];
    int broken = 0, twice = 0, reads = 0;
    while (__atomic_load_n(&s_made, __ATOMIC_RELAXED) < 4 * 40000) {
        size_t n = user_refusal_snapshot(&s_ring, out, USER_REFUSAL_KEEP);
        for (size_t i = 0; i < n; i++) {
            broken += !whole(&out[i]);
            for (size_t j = 0; j < i; j++)
                twice += out[j].task == out[i].task;
        }
        reads++;
    }
    for (int i = 0; i < 4; i++)
        pthread_join(t[i], NULL);
    uint64_t total, since, dropped;
    user_refusal_counts(&s_ring, &total, &since, &dropped);
    CHECK(broken == 0 && twice == 0, "four writers and a reader: %d broken records, %d read twice, in %d reads",
          broken, twice, reads);
    CHECK(total == 4 * 40000, "every refusal counted, kept or dropped (%llu, %llu dropped)",
          (unsigned long long)total, (unsigned long long)dropped);
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    ring_cases();
    line_cases();
    thread_cases();
    printf("%s user refusals: %u checks, %u failed\n", s_failed ? "FAIL" : "PASS", s_checks, s_failed);
    return s_failed != 0;
}
