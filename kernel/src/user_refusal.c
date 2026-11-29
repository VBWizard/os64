// user_refusal.c — the user-copy check's refusals, kept (user_refusal.h).

#include "user_refusal.h"

void user_refusal_push(user_refusal_ring_t *ring, const user_refusal_t *r)
{
    __atomic_add_fetch(&ring->total, 1, __ATOMIC_RELAXED);
    __atomic_add_fetch(&ring->since_read, 1, __ATOMIC_RELAXED);
    uint64_t seq = __atomic_fetch_add(&ring->next, 1, __ATOMIC_RELAXED);
    user_refusal_slot_t *s = &ring->slot[seq % USER_REFUSAL_KEEP];
    uint64_t was = __atomic_load_n(&s->stamp, __ATOMIC_RELAXED);
    // A slot another writer holds is left to it, and so is one holding a
    // NEWER record (this writer stalled while the ring went round past it):
    // this refusal is dropped, never written over a later one.
    if ((was & 1) != 0 || was / 2 > seq ||
        !__atomic_compare_exchange_n(&s->stamp, &was, was | 1, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
    {
        __atomic_add_fetch(&ring->dropped, 1, __ATOMIC_RELAXED);
        return;
    }
    // Byte by byte, each store a release: a reader that loads any byte this
    // writer stored then also sees the odd stamp before it, and throws the
    // copy away.
    const uint8_t *from = (const uint8_t *)r;
    uint8_t *to = (uint8_t *)&s->r;
    for (size_t i = 0; i < sizeof(*r); i++)
        __atomic_store_n(&to[i], from[i], __ATOMIC_RELEASE);
    __atomic_store_n(&s->stamp, 2 * (seq + 1), __ATOMIC_RELEASE);
}

size_t user_refusal_snapshot(user_refusal_ring_t *ring, user_refusal_t *out, size_t cap)
{
    uint64_t next = __atomic_load_n(&ring->next, __ATOMIC_ACQUIRE);
    size_t n = 0;
    for (uint64_t back = 1; back <= USER_REFUSAL_KEEP && back <= next && n < cap; back++)
    {
        uint64_t seq = next - back;
        user_refusal_slot_t *s = &ring->slot[seq % USER_REFUSAL_KEEP];
        uint64_t before = __atomic_load_n(&s->stamp, __ATOMIC_ACQUIRE);
        if (before != 2 * (seq + 1))
            continue;   // being written, overwritten since, or dropped
        const uint8_t *from = (const uint8_t *)&s->r;
        uint8_t *to = (uint8_t *)&out[n];
        // Each load an acquire, so the stamp read after them cannot be read
        // before them (user_refusal.h: the two reads of the stamp).
        for (size_t i = 0; i < sizeof(out[n]); i++)
            to[i] = __atomic_load_n(&from[i], __ATOMIC_ACQUIRE);
        if (__atomic_load_n(&s->stamp, __ATOMIC_RELAXED) != before)
            continue;   // a writer took the slot during the copy
        n++;
    }
    return n;
}

void user_refusal_counts(user_refusal_ring_t *ring, uint64_t *total, uint64_t *since_read, uint64_t *dropped)
{
    *total = __atomic_load_n(&ring->total, __ATOMIC_RELAXED);
    *since_read = __atomic_exchange_n(&ring->since_read, 0, __ATOMIC_RELAXED);
    *dropped = __atomic_load_n(&ring->dropped, __ATOMIC_RELAXED);
}

const char *user_refusal_door_name(uint8_t door)
{
    switch (door)
    {
    case USER_REFUSAL_COPY_IN:  return "copy-in";
    case USER_REFUSAL_COPY_OUT: return "copy-out";
    case USER_REFUSAL_STRING:   return "string";
    case USER_REFUSAL_NULL:     return "null";
    }
    return "?";
}

const char *user_refusal_test_name(uint8_t test)
{
    switch (test)
    {
    case USER_REFUSAL_IS_NULL:      return "null pointer";
    case USER_REFUSAL_FIRST_PAGE:   return "first page";
    case USER_REFUSAL_CEILING:      return "above the ceiling or wrapping";
    case USER_REFUSAL_NO_TASK:      return "no task";
    case USER_REFUSAL_SUPERVISOR:   return "present without USER";
    case USER_REFUSAL_NO_MAPPING:   return "no mapping covers it";
    case USER_REFUSAL_NOT_WRITABLE: return "mapping not writable";
    }
    return "?";
}

// ── The line ────────────────────────────────────────────────────────────

typedef struct {
    char *out;
    size_t cap, len;
} line_t;

static void put(line_t *l, char c)
{
    if (l->len + 1 < l->cap)
        l->out[l->len] = c;
    l->len++;
}

static void puts_(line_t *l, const char *s)
{
    while (*s)
        put(l, *s++);
}

static void put_dec(line_t *l, uint64_t v)
{
    char digits[20];
    int n = 0;
    do
        digits[n++] = (char)('0' + v % 10);
    while ((v /= 10) != 0);
    while (n > 0)
        put(l, digits[--n]);
}

static void put_signed(line_t *l, int64_t v)
{
    if (v < 0)
    {
        put(l, '-');
        put_dec(l, (uint64_t)0 - (uint64_t)v);
    }
    else
        put_dec(l, (uint64_t)v);
}

static void put_hex(line_t *l, uint64_t v, int width)
{
    static const char hex[] = "0123456789abcdef";
    puts_(l, "0x");
    for (int shift = (width - 1) * 4; shift >= 0; shift -= 4)
        put(l, hex[(v >> shift) & 0xF]);
}

size_t user_refusal_format(const user_refusal_t *r, const char *name, char *out, size_t cap)
{
    line_t l = {out, cap, 0};
    // 12.345678 s cpu 3 task 41 yonder thread 7 call 54 copy-out write 0x... len 8: no mapping covers it
    put_dec(&l, r->at_us / 1000000);
    put(&l, '.');
    uint64_t frac = r->at_us % 1000000;
    for (uint64_t d = 100000; d != 0; d /= 10)
        put(&l, (char)('0' + (frac / d) % 10));
    puts_(&l, " s cpu ");
    put_dec(&l, r->cpu);
    puts_(&l, " task ");
    put_dec(&l, r->task);
    put(&l, ' ');
    puts_(&l, name);
    puts_(&l, " thread ");
    put_dec(&l, r->thread);
    if (r->owner != r->task)
    {
        puts_(&l, " OF TASK ");
        put_dec(&l, r->owner);
    }
    puts_(&l, " call ");
    put_signed(&l, r->syscall);
    put(&l, ' ');
    puts_(&l, user_refusal_door_name(r->door));
    puts_(&l, r->for_write ? " write " : " read ");
    put_hex(&l, r->addr, 16);
    puts_(&l, " len ");
    put_dec(&l, r->length);
    puts_(&l, ": ");
    puts_(&l, user_refusal_test_name(r->test));
    put(&l, '\n');
    // The walk, when there was one: the page, the entries read, where it
    // stopped, and the second walk's word.
    if (r->walked != 0 || r->second != USER_REFUSAL_SECOND_NONE)
    {
        puts_(&l, "  page ");
        put_hex(&l, r->page, 16);
        puts_(&l, " walk");
        static const char *const level[4] = {"pml4", "pdpt", "pd", "pt"};
        for (int i = 0; i < r->walked && i < 4; i++)
        {
            put(&l, ' ');
            puts_(&l, level[i]);
            put(&l, '=');
            put_hex(&l, r->walk[i], 16);
        }
        puts_(&l, r->walked < 4 ? " (stopped there)" : " (read to the leaf)");
        if (r->second == USER_REFUSAL_SECOND_STILL_NO)
            puts_(&l, "; second walk: still not reachable");
        else if (r->second == USER_REFUSAL_SECOND_REACHABLE)
            puts_(&l, "; second walk: REACHABLE");
        put(&l, '\n');
    }
    if (cap == 0)
        return 0;
    out[l.len < cap ? l.len : cap - 1] = '\0';
    return l.len < cap ? l.len : cap - 1;
}
