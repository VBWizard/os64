// Drives yonder's link records (userland/apps/yonder/owl.c) on the host,
// under ASan and UBSan, beside a model written apart from it: an encoder
// that lays each record out byte by byte, and a reader that walks a whole
// stream at once. Every record built and taken back, each field at its
// bound and one past it, every header and payload rule, and a stream of
// every kind cut at every offset and fed in pieces of many sizes, its
// events held to the model's. See tools/test_owl_host.sh.

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../userland/apps/yonder/owl.h"

static unsigned checks, failures;

static void check(bool ok, const char *what)
{
    checks++;
    if (!ok) {
        failures++;
        fprintf(stderr, "FAIL: %s\n", what);
    }
}

// ── The model's encoder ─────────────────────────────────────────────────

typedef struct {
    uint8_t *bytes;
    size_t length, capacity;
} Bytes;

static void grow(Bytes *b, size_t more)
{
    if (b->length + more <= b->capacity) return;
    b->capacity = (b->length + more) * 2 + 64;
    b->bytes = realloc(b->bytes, b->capacity);
    if (!b->bytes) abort();
}

static void m_raw(Bytes *b, const void *p, size_t n)
{
    grow(b, n);
    if (n) memcpy(b->bytes + b->length, p, n);
    b->length += n;
}

static void m_u8(Bytes *b, unsigned v)
{
    uint8_t x = (uint8_t)v;
    m_raw(b, &x, 1);
}

static void m_u16(Bytes *b, unsigned v)
{
    m_u8(b, v & 0xff);
    m_u8(b, (v >> 8) & 0xff);
}

static void m_u32(Bytes *b, uint32_t v)
{
    for (int i = 0; i < 4; i++) m_u8(b, (v >> (8 * i)) & 0xff);
}

static void m_text(Bytes *b, const char *s, size_t n)
{
    m_u32(b, (uint32_t)n);
    m_raw(b, s, n);
}

static void m_header(Bytes *b, unsigned type, uint32_t length)
{
    m_raw(b, "OWL1", 4);
    m_u8(b, type);
    m_u8(b, 0);
    m_u16(b, 0);
    m_u32(b, length);
}

// A record: the header made for the payload the caller built.
static void m_record(Bytes *out, unsigned type, const Bytes *payload)
{
    m_header(out, type, (uint32_t)payload->length);
    m_raw(out, payload->bytes, payload->length);
}

static void m_free(Bytes *b)
{
    free(b->bytes);
    *b = (Bytes){0};
}

// A string of `n` bytes, none of them 0.
static char *filled(size_t n, char c)
{
    char *s = malloc(n + 1);
    if (!s) abort();
    memset(s, c, n);
    s[n] = 0;
    return s;
}

static owl_span_t span(const char *s, size_t n) { return (owl_span_t){(const uint8_t *)s, (uint32_t)n}; }

static bool span_is(owl_span_t s, const char *text, size_t n)
{
    return s.length == n && (n == 0 || memcmp(s.bytes, text, n) == 0);
}

// ── The model's reader ──────────────────────────────────────────────────

typedef struct {
    uint8_t type;
    uint32_t length;
    size_t offset;  // of the payload in the stream
} MRecord;

typedef struct {
    MRecord records[64];
    size_t count;
    owl_rule_t broken;
    bool ended_mid;
} MStream;

static uint32_t m_max(unsigned type)
{
    switch (type) {
    case 1: return 2 + 1 + 1 + 1 + 1 + 4 + 4 + 4 + 255;
    case 2: return 1u << 20;
    case 3: return 4 + 8191 + 4 + 512;
    case 4: return 1 + 1 + 1 + 4 + 8191 + 4 + 8191 + 4 + 512 + 4 + 255 + 4 + 32768;
    case 5: return 4 + 512 + 4 + 512 + 4 + (16u << 20) - (64u << 10);
    case 6: case 7: case 8: return 0;
    case 9: return 1;
    case 10: return 4 + (16u << 20) - (64u << 10);
    case 11: return 4;
    }
    return 0;
}

static MStream m_read(const uint8_t *s, size_t n)
{
    MStream m = {.broken = OWL_OK};
    size_t at = 0;
    while (at < n) {
        if (n - at < 12) { m.ended_mid = true; break; }
        const uint8_t *h = s + at;
        unsigned type = h[4];
        uint32_t length = (uint32_t)h[8] | (uint32_t)h[9] << 8 | (uint32_t)h[10] << 16 | (uint32_t)h[11] << 24;
        if (memcmp(h, "OWL1", 4) != 0) { m.broken = OWL_BAD_MAGIC; break; }
        if (type < 1 || type > 11) { m.broken = OWL_UNKNOWN_TYPE; break; }
        if (h[5]) { m.broken = OWL_HEADER_FLAGS; break; }
        if (h[6] || h[7]) { m.broken = OWL_RESERVED; break; }
        if (length > m_max(type)) { m.broken = OWL_TOO_LONG; break; }
        if (n - at - 12 < length) { m.ended_mid = true; break; }
        m.records[m.count++] = (MRecord){(uint8_t)type, length, at + 12};
        at += 12 + length;
    }
    return m;
}

// ── Driving owl's reader in pieces ──────────────────────────────────────

typedef struct {
    MStream seen;
    uint8_t *payloads[64];
    uint8_t *pending;  // a buffer given for a record that has not finished
} Driven;

// Feeds `s` to a fresh reader in pieces cut at `cuts` (ascending offsets),
// giving a fresh buffer at each NEED, and records what it said.
static Driven drive(const uint8_t *s, size_t n, const size_t *cuts, size_t cut_count, const owl_reader_t *start)
{
    Driven d = {.seen = {.broken = OWL_OK}};
    owl_reader_t r;
    if (start) r = *start;
    else owl_reader_init(&r);
    size_t from = 0;
    for (size_t piece = 0; piece <= cut_count; piece++) {
        size_t to = piece < cut_count ? cuts[piece] : n;
        const uint8_t *at = s + from;
        size_t left = to - from;
        while (true) {
            size_t used;
            owl_event_t e;
            owl_event_kind_t k = owl_take(&r, at, left, &used, &e);
            if (used > left) { check(false, "owl: took more than it was given"); return d; }
            at += used;
            left -= used;
            if (k == OWL_NEED) {
                check(e.length != 0, "owl: an empty record needs no buffer");
                if (d.pending != NULL) {
                    check(false, "owl: one NEED a record");
                    return d;
                }
                d.pending = malloc(e.length);
                if (!d.pending) abort();
                owl_give(&r, d.pending);
                continue;
            }
            if (k == OWL_RECORD) {
                check(e.payload == d.pending, "owl: a record's payload is the buffer given for it");
                if (d.seen.count < 64) {
                    d.seen.records[d.seen.count] = (MRecord){e.type, e.length, 0};
                    d.payloads[d.seen.count] = d.pending;
                } else {
                    free(d.pending);
                }
                d.pending = NULL;
                d.seen.count++;
                continue;
            }
            if (k == OWL_BROKEN) {
                d.seen.broken = e.rule;
                check(used == 0 || r.broken == e.rule, "owl: a broken reader keeps its rule");
                size_t again;
                owl_event_t e2;
                check(owl_take(&r, (const uint8_t *)"OWL1", 4, &again, &e2) == OWL_BROKEN && again == 0 &&
                      e2.rule == e.rule, "owl: a broken reader takes nothing more");
                return d;
            }
            check(k == OWL_MORE && left == 0, "owl: MORE only when every byte was taken");
            break;
        }
        from = to;
    }
    d.seen.ended_mid = owl_take_ended(&r);
    return d;
}

static void driven_free(Driven *d)
{
    for (size_t i = 0; i < d->seen.count && i < 64; i++) free(d->payloads[i]);
    free(d->pending);
}

static bool same_as_model(const Driven *d, const uint8_t *s, const MStream *m)
{
    if (d->seen.count != m->count || d->seen.broken != m->broken || d->seen.ended_mid != m->ended_mid) return false;
    for (size_t i = 0; i < m->count; i++) {
        if (d->seen.records[i].type != m->records[i].type || d->seen.records[i].length != m->records[i].length)
            return false;
        if (m->records[i].length && memcmp(d->payloads[i], s + m->records[i].offset, m->records[i].length) != 0)
            return false;
    }
    return true;
}

// ── Records built and read back ─────────────────────────────────────────

static void build_cases(void)
{
    uint8_t buffer[1u << 16];
    char *name = filled(255, 'n');
    owl_hello_t h = {.version = 1, .role = OWL_ROLE_OPENED, .bits = 7, .cookies = 2, .width = 480, .height = -1,
                     .name = span(name, 255)};
    size_t size = owl_put_hello(buffer, sizeof(buffer), &h);
    check(size == 12 + OWL_HELLO_MAX && size == owl_size_hello(&h), "hello: a name at its bound is the largest HELLO");
    Bytes model = {0}, payload = {0};
    m_u16(&payload, 1); m_u8(&payload, 1); m_u8(&payload, 7); m_u8(&payload, 2); m_u8(&payload, 0);
    m_u32(&payload, 480); m_u32(&payload, 0xffffffffu); m_text(&payload, name, 255);
    m_record(&model, 1, &payload);
    check(model.length == size && memcmp(model.bytes, buffer, size) == 0, "hello: owl lays it out as the model does");
    owl_hello_t back;
    check(owl_parse_hello(buffer + 12, (uint32_t)(size - 12), &back) == OWL_OK && back.version == 1 &&
          back.role == 1 && back.bits == 7 && back.cookies == 2 && back.width == 480 && back.height == -1 &&
          span_is(back.name, name, 255), "hello: read back whole");
    owl_hello_t empty = {.version = 1, .width = -1, .height = -1};
    size = owl_put_hello(buffer, sizeof(buffer), &empty);
    check(size == 12 + 18 && owl_parse_hello(buffer + 12, 18, &back) == OWL_OK && back.name.length == 0,
          "hello: an empty name");
    // The sender refuses what the reader would.
    char *long_name = filled(256, 'n');
    owl_hello_t bad = h;
    bad.name = span(long_name, 256);
    check(owl_put_hello(buffer, sizeof(buffer), &bad) == 0, "hello: a name past its bound is not written");
    bad = h; bad.version = 0;
    check(owl_put_hello(buffer, sizeof(buffer), &bad) == 0, "hello: version 0 is not written");
    bad = h; bad.role = 2;
    check(owl_put_hello(buffer, sizeof(buffer), &bad) == 0, "hello: role 2 is not written");
    bad = h; bad.bits = 16;
    check(owl_put_hello(buffer, sizeof(buffer), &bad) == 0, "hello: an undefined bit is not written");
    bad = h; bad.cookies = 3;
    check(owl_put_hello(buffer, sizeof(buffer), &bad) == 0, "hello: cookie mode 3 is not written");
    bad = h; bad.width = -2;
    check(owl_put_hello(buffer, sizeof(buffer), &bad) == 0, "hello: a width below -1 is not written");
    bad = h; bad.height = -2;
    check(owl_put_hello(buffer, sizeof(buffer), &bad) == 0, "hello: a height below -1 is not written");
    bad = h; bad.name = span("a\0b", 3);
    check(owl_put_hello(buffer, sizeof(buffer), &bad) == 0, "hello: a NUL in the name is not written");
    check(owl_put_hello(buffer, 12 + OWL_HELLO_MAX - 1, &h) == 0 && owl_put_hello(buffer, 12 + OWL_HELLO_MAX, &h) != 0,
          "hello: one byte short of room writes nothing");
    free(long_name);
    m_free(&model); m_free(&payload);

    char *address = filled(8191, 'a'), *origin = filled(512, 'o');
    owl_state_t st = {span(address, 8191), span(origin, 512)};
    size = owl_put_state(buffer, sizeof(buffer), &st);
    m_text(&payload, address, 8191); m_text(&payload, origin, 512);
    m_record(&model, 3, &payload);
    check(size == 12 + OWL_STATE_MAX && model.length == size && memcmp(model.bytes, buffer, size) == 0,
          "state: at its bounds, laid out as the model does");
    owl_state_t sb;
    check(owl_parse_state(buffer + 12, (uint32_t)(size - 12), &sb) == OWL_OK && span_is(sb.address, address, 8191) &&
          span_is(sb.origin, origin, 512), "state: read back whole");
    char *long_address = filled(8192, 'a'), *long_origin = filled(513, 'o');
    check(owl_put_state(buffer, sizeof(buffer), &(owl_state_t){span(long_address, 8192), span(origin, 3)}) == 0 &&
          owl_put_state(buffer, sizeof(buffer), &(owl_state_t){span(address, 3), span(long_origin, 513)}) == 0 &&
          owl_put_state(buffer, sizeof(buffer), &(owl_state_t){span("", 0), span(origin, 3)}) == 0 &&
          owl_put_state(buffer, sizeof(buffer), &(owl_state_t){span(address, 3), span("", 0)}) == 0,
          "state: a field past its bound, or empty, is not written");
    m_free(&model); m_free(&payload);

    char *type = filled(256, 't'), *body = filled(32769, 'b');
    body[0] = body[9] = body[32767] = '\0';
    owl_navigate_t nv = {.bits = 15, .referrer_policy = 7, .address = span(address, 8191), .from = span(address, 8191),
                         .initiator = span(origin, 512), .type = span(type, 255), .body = span(body, 32768)};
    size = owl_put_navigate(buffer, sizeof(buffer), &nv);
    m_u8(&payload, 15); m_u8(&payload, 0); m_u8(&payload, 7);
    m_text(&payload, address, 8191); m_text(&payload, address, 8191);
    m_text(&payload, origin, 512); m_text(&payload, type, 255); m_text(&payload, body, 32768);
    m_record(&model, 4, &payload);
    check(size == 12 + OWL_NAVIGATE_MAX && model.length == size && memcmp(model.bytes, buffer, size) == 0,
          "navigate: a POST at its bounds, laid out as the model does");
    owl_navigate_t nb;
    check(owl_parse_navigate(buffer + 12, (uint32_t)(size - 12), &nb) == OWL_OK && nb.bits == 15 &&
          nb.opener_policy == 0 && nb.referrer_policy == 7 && span_is(nb.address, address, 8191) &&
          span_is(nb.from, address, 8191) && span_is(nb.initiator, origin, 512) && span_is(nb.type, type, 255) &&
          span_is(nb.body, body, 32768), "navigate: read back whole, NULs in the body kept");
    check(owl_put_navigate(buffer, size - 1, &nv) == 0 && owl_put_navigate(buffer, size, &nv) == size,
          "navigate: one byte short of room writes nothing");
    owl_navigate_t npost = nv;
    npost.type = span(type, 256);
    check(owl_put_navigate(buffer, sizeof(buffer), &npost) == 0, "navigate: a type past its bound is not written");
    npost = nv; npost.type = span("a\0b", 3);
    check(owl_put_navigate(buffer, sizeof(buffer), &npost) == 0, "navigate: a NUL in the type is not written");
    npost = nv; npost.body = span(body, 32769);
    check(owl_put_navigate(buffer, sizeof(buffer), &npost) == 0, "navigate: a body past its bound is not written");
    npost = nv; npost.body = (owl_span_t){NULL, 3};
    check(owl_put_navigate(buffer, sizeof(buffer), &npost) == 0, "navigate: a body that is not there is not written");
    npost = nv; npost.type = span("", 0); npost.body = span("", 0);
    size = owl_put_navigate(buffer, sizeof(buffer), &npost);
    check(size != 0 && owl_parse_navigate(buffer + 12, (uint32_t)(size - 12), &nb) == OWL_OK &&
          (nb.bits & OWL_NAVIGATE_POST) && nb.type.length == 0 && nb.body.length == 0,
          "navigate: a POST with nothing to send is a POST still");
    npost = nv; npost.bits = 3; npost.body = span("", 0);
    check(owl_put_navigate(buffer, sizeof(buffer), &npost) == 0, "navigate: a GET with a type is not written");
    npost = nv; npost.bits = 3; npost.type = span("", 0);
    check(owl_put_navigate(buffer, sizeof(buffer), &npost) == 0, "navigate: a GET with a body is not written");
    npost = nv; npost.bits = 8;
    npost.type = span("", 0); npost.body = span("", 0);
    check(owl_put_navigate(buffer, sizeof(buffer), &npost) == 0, "navigate: a downgrade without a POST is not written");
    free(type); free(body);
    owl_navigate_t nfrom = {.address = span("https://b.test/", 15), .from = span("", 0),
                            .initiator = span("https://a.test", 14)};
    size = owl_put_navigate(buffer, sizeof(buffer), &nfrom);
    check(size != 0 && owl_parse_navigate(buffer + 12, (uint32_t)(size - 12), &nb) == OWL_OK && nb.from.length == 0,
          "navigate: an empty from");
    owl_navigate_t nbad = nfrom;
    nbad.bits = 16;
    check(owl_put_navigate(buffer, sizeof(buffer), &nbad) == 0, "navigate: an undefined bit is not written");
    for (unsigned policy = 1; policy <= 4; policy++) {
        nbad = nfrom; nbad.opener_policy = (uint8_t)policy;
        size = owl_put_navigate(buffer, sizeof(buffer), &nbad);
        check(size != 0 && buffer[13] == policy && owl_parse_navigate(buffer + 12, (uint32_t)(size - 12), &nb) == OWL_OK &&
              nb.opener_policy == policy, "navigate: each policy written and read back");
    }
    nbad = nfrom; nbad.opener_policy = 5;
    check(owl_put_navigate(buffer, sizeof(buffer), &nbad) == 0, "navigate: a policy past the four is not written");
    for (unsigned policy = 0; policy < 8; policy++) {
        nbad = nfrom; nbad.referrer_policy = (uint8_t)policy;
        size = owl_put_navigate(buffer, sizeof(buffer), &nbad);
        check(size != 0 && buffer[14] == policy && owl_parse_navigate(buffer + 12, (uint32_t)(size - 12), &nb) == OWL_OK &&
              nb.referrer_policy == policy && nb.opener_policy == 0, "navigate: each referrer policy written and read back");
    }
    buffer[14] = 8;
    check(owl_parse_navigate(buffer + 12, (uint32_t)(size - 12), &nb) == OWL_BAD_VALUE,
          "navigate: a referrer policy past the eight is refused");
    nbad = nfrom; nbad.referrer_policy = 8;
    check(owl_put_navigate(buffer, sizeof(buffer), &nbad) == 0, "navigate: and is not written");
    nbad = nfrom; nbad.initiator = span("", 0);
    check(owl_put_navigate(buffer, sizeof(buffer), &nbad) == 0, "navigate: an empty initiator is not written");
    nbad = nfrom; nbad.from = span(long_address, 8192);
    check(owl_put_navigate(buffer, sizeof(buffer), &nbad) == 0, "navigate: a from past its bound is not written");
    m_free(&model); m_free(&payload);

    static const uint8_t pack[] = {'O', 'C', 'P', '1', 0, 1, 0, 0};
    owl_message_t msg = {span(origin, 512), span("*", 1), {pack, sizeof(pack)}};
    size = owl_put_message_head(buffer, sizeof(buffer), &msg);
    check(size == owl_size_message_head(&msg) && size == 12 + 4 + 512 + 4 + 1 + 4, "message: the head's size");
    memcpy(buffer + size, pack, sizeof(pack));
    m_text(&payload, origin, 512); m_text(&payload, "*", 1); m_text(&payload, (const char *)pack, sizeof(pack));
    m_record(&model, 5, &payload);
    check(model.length == size + sizeof(pack) && memcmp(model.bytes, buffer, model.length) == 0,
          "message: the head and the pack are the model's record");
    owl_message_t mb;
    check(owl_parse_message(buffer + 12, (uint32_t)(model.length - 12), &mb) == OWL_OK &&
          span_is(mb.origin, origin, 512) && span_is(mb.target, "*", 1) && mb.pack.length == sizeof(pack) &&
          memcmp(mb.pack.bytes, pack, sizeof(pack)) == 0, "message: read back, NULs in the pack kept");
    owl_message_t mbad = msg;
    mbad.pack.length = 0;
    check(owl_put_message_head(buffer, sizeof(buffer), &mbad) == 0, "message: an empty pack is not written");
    mbad = msg; mbad.pack.length = OWL_PACK_MAX + 1;
    check(owl_put_message_head(buffer, sizeof(buffer), &mbad) == 0, "message: a pack past its bound is not written");
    mbad = msg; mbad.pack.length = OWL_PACK_MAX;
    check(owl_put_message_head(buffer, sizeof(buffer), &mbad) != 0, "message: a pack at its bound is written");
    mbad = msg; mbad.target = span("", 0);
    check(owl_put_message_head(buffer, sizeof(buffer), &mbad) == 0, "message: an empty target is not written");
    m_free(&model); m_free(&payload);

    for (unsigned type = 0; type < 12; type++) {
        size = owl_put_empty(buffer, sizeof(buffer), (owl_type_t)type);
        bool empty = type == OWL_FOCUS || type == OWL_CLOSE || type == OWL_CLOSING;
        check(empty ? size == 12 && buffer[4] == type && buffer[8] == 0 : size == 0, "empty: only FOCUS, CLOSE, CLOSING");
    }
    uint8_t why;
    size = owl_put_sever(buffer, sizeof(buffer), 1);
    check(size == 13 && owl_parse_sever(buffer + 12, 1, &why) == OWL_OK && why == 1, "sever: read back");
    size = owl_put_sever(buffer, sizeof(buffer), OWL_SEVER_POLICY);
    check(size == 13 && owl_parse_sever(buffer + 12, 1, &why) == OWL_OK && why == 2, "sever: the policy's why");
    check(owl_put_sever(buffer, sizeof(buffer), 3) == 0, "sever: a why this build does not know is not written");

    // A JAR: the head owl writes, the changes laid after it as bytes.
    uint8_t *jar = malloc(12 + OWL_JAR_MAX + 1);
    if (!jar) abort();
    size = owl_put_jar_head(jar, 12 + 1, OWL_JAR_END, 3);
    memcpy(jar + size, "\0\1\2", 3);
    Bytes jp = {0};
    m_u8(&jp, 1); m_raw(&jp, "\0\1\2", 3);
    m_record(&model, 2, &jp);
    check(size == OWL_JAR_HEAD_BYTES && model.length == size + 3 && memcmp(model.bytes, jar, model.length) == 0,
          "jar: the head and the changes are the model's record");
    owl_jar_t jb;
    check(owl_parse_jar(jar + 12, 4, &jb) == OWL_OK && jb.bits == OWL_JAR_END && jb.changes.length == 3 &&
          memcmp(jb.changes.bytes, "\0\1\2", 3) == 0, "jar: read back, NULs in the changes kept");
    size = owl_put_jar_head(jar, 12 + OWL_JAR_MAX, 0, OWL_JAR_CHANGES_MAX);
    check(size == OWL_JAR_HEAD_BYTES && jar[8] == 0 && jar[9] == 0 && jar[10] == 0x10 && jar[11] == 0,
          "jar: the changes at their bound fill the payload's");
    check(owl_put_jar_head(jar, 12 + OWL_JAR_MAX, 0, OWL_JAR_CHANGES_MAX + 1) == 0,
          "jar: changes past their bound are not written");
    check(owl_put_jar_head(jar, 12 + OWL_JAR_MAX, 2, 0) == 0, "jar: an undefined bit is not written");
    check(owl_put_jar_head(jar, OWL_JAR_HEAD_BYTES - 1, 0, 0) == 0, "jar: one byte short of room writes nothing");
    size = owl_put_jar_head(jar, 12 + 1, 0, 0);
    check(size == OWL_JAR_HEAD_BYTES && owl_parse_jar(jar + 12, 1, &jb) == OWL_OK && jb.changes.length == 0,
          "jar: no changes, a bits byte alone");
    free(jar);
    m_free(&model); m_free(&jp);
    check(owl_put_sever(buffer, 12, 0) == 0, "sever: one byte short of room writes nothing");

    // A PORT: the head owl writes (the lane), the pack laid after it.
    size = owl_put_port_head(buffer, sizeof(buffer), 0x80000003u, sizeof(pack));
    memcpy(buffer + size, pack, sizeof(pack));
    m_u32(&payload, 0x80000003u); m_raw(&payload, pack, sizeof(pack));
    m_record(&model, 10, &payload);
    check(size == OWL_PORT_HEAD_BYTES && model.length == size + sizeof(pack) &&
          memcmp(model.bytes, buffer, model.length) == 0, "port: the head and the pack are the model's record");
    owl_port_t pb;
    check(owl_parse_port(buffer + 12, (uint32_t)(model.length - 12), &pb) == OWL_OK && pb.lane == 0x80000003u &&
          pb.pack.length == sizeof(pack) && memcmp(pb.pack.bytes, pack, sizeof(pack)) == 0,
          "port: read back, NULs in the pack kept");
    check(owl_put_port_head(buffer, sizeof(buffer), 0, sizeof(pack)) == 0, "port: lane 0 is not written");
    check(owl_put_port_head(buffer, sizeof(buffer), 2, 0) == 0, "port: an empty pack is not written");
    check(owl_put_port_head(buffer, sizeof(buffer), 2, OWL_PACK_MAX + 1) == 0 &&
          owl_put_port_head(buffer, sizeof(buffer), 2, OWL_PACK_MAX) == OWL_PORT_HEAD_BYTES,
          "port: a pack past its bound is not written, one at it is");
    check(owl_put_port_head(buffer, OWL_PORT_HEAD_BYTES - 1, 2, 1) == 0, "port: one byte short of room writes nothing");
    m_free(&model); m_free(&payload);
    size = owl_put_port_close(buffer, sizeof(buffer), 5);
    m_u32(&payload, 5);
    m_record(&model, 11, &payload);
    uint32_t lane;
    check(size == 16 && model.length == size && memcmp(model.bytes, buffer, size) == 0 &&
          owl_parse_port_close(buffer + 12, 4, &lane) == OWL_OK && lane == 5, "port close: laid out and read back");
    check(owl_put_port_close(buffer, sizeof(buffer), 0) == 0, "port close: lane 0 is not written");
    check(owl_put_port_close(buffer, 15, 5) == 0, "port close: one byte short of room writes nothing");
    m_free(&model); m_free(&payload);

    free(name); free(address); free(origin); free(long_address); free(long_origin);
    check(OWL_START_MAX < 65536 && owl_payload_max(OWL_JAR) == OWL_JAR_MAX && owl_payload_max(0) == 0 &&
          owl_payload_max(OWL_SEVER) == 1 && owl_payload_max(OWL_MESSAGE) == m_max(5),
          "the bounds: the start fits a pipe, a JAR is a mebibyte");
    for (unsigned type = 0; type < 256; type++)
        check(owl_payload_max((uint8_t)type) == m_max(type), "the bounds: each type's maximum is the model's");
    check(strcmp(owl_rule_name(OWL_BAD_MAGIC), "owl bad magic") == 0 && strcmp(owl_rule_name(OWL_TRAILING), "owl trailing") == 0 &&
          strcmp(owl_rule_name((owl_rule_t)99), "owl unknown rule") == 0, "the rules' names");
}

// ── Payload rules ───────────────────────────────────────────────────────

static owl_rule_t parse(unsigned type, const Bytes *p)
{
    owl_hello_t h;
    owl_state_t s;
    owl_navigate_t n;
    owl_message_t m;
    owl_jar_t j;
    owl_port_t port;
    uint32_t lane;
    uint8_t why;
    switch (type) {
    case 1: return owl_parse_hello(p->bytes, (uint32_t)p->length, &h);
    case 2: return owl_parse_jar(p->bytes, (uint32_t)p->length, &j);
    case 3: return owl_parse_state(p->bytes, (uint32_t)p->length, &s);
    case 4: return owl_parse_navigate(p->bytes, (uint32_t)p->length, &n);
    case 5: return owl_parse_message(p->bytes, (uint32_t)p->length, &m);
    case 9: return owl_parse_sever(p->bytes, (uint32_t)p->length, &why);
    case 10: return owl_parse_port(p->bytes, (uint32_t)p->length, &port);
    case 11: return owl_parse_port_close(p->bytes, (uint32_t)p->length, &lane);
    }
    return OWL_OK;
}

// A NAVIGATE's payload up to its strings.
static void navigate_head(Bytes *p, unsigned bits, unsigned opener_policy, unsigned referrer_policy)
{
    *p = (Bytes){0};
    m_u8(p, bits); m_u8(p, opener_policy); m_u8(p, referrer_policy);
}

// A HELLO's payload with one field replaced: `field` names it, `v` is its value.
static void hello_payload(Bytes *p, int field, uint32_t v, const char *name, size_t name_length)
{
    *p = (Bytes){0};
    m_u16(p, field == 0 ? v : 1);
    m_u8(p, field == 1 ? v : 0);
    m_u8(p, field == 2 ? v : 1);
    m_u8(p, field == 3 ? v : 1);
    m_u8(p, field == 4 ? v : 0);
    m_u32(p, field == 5 ? v : 300);
    m_u32(p, field == 6 ? v : 200);
    m_text(p, name, name_length);
}

static void expect(unsigned type, Bytes *p, owl_rule_t rule, const char *what)
{
    owl_rule_t got = parse(type, p);
    if (got != rule) fprintf(stderr, "  %s: %s, wanted %s\n", what, owl_rule_name(got), owl_rule_name(rule));
    check(got == rule, what);
    m_free(p);
}

// The type and the body a GET's NAVIGATE ends with: both empty.
static void m_get(Bytes *b)
{
    m_text(b, "", 0);
    m_text(b, "", 0);
}

static void payload_rule_cases(void)
{
    Bytes p;
    char *name = filled(256, 'n');
    hello_payload(&p, -1, 0, "x", 1); expect(1, &p, OWL_OK, "hello: a plain one");
    hello_payload(&p, 0, 0, "x", 1); expect(1, &p, OWL_BAD_VALUE, "hello: version 0");
    hello_payload(&p, 0, 2, "x", 1); expect(1, &p, OWL_OK, "hello: version 2 is the link's to refuse");
    hello_payload(&p, 1, 1, "x", 1); expect(1, &p, OWL_OK, "hello: role 1");
    hello_payload(&p, 1, 2, "x", 1); expect(1, &p, OWL_BAD_VALUE, "hello: role 2");
    hello_payload(&p, 2, 15, "x", 1); expect(1, &p, OWL_OK, "hello: every defined bit");
    hello_payload(&p, 2, 8, "x", 1); expect(1, &p, OWL_OK, "hello: the JAR bit alone");
    for (unsigned bit = 4; bit < 8; bit++) {
        hello_payload(&p, 2, 1u << bit, "x", 1);
        expect(1, &p, OWL_BAD_BITS, "hello: an undefined bit");
    }
    hello_payload(&p, 3, 2, "x", 1); expect(1, &p, OWL_OK, "hello: cookie mode 2");
    hello_payload(&p, 3, 3, "x", 1); expect(1, &p, OWL_BAD_VALUE, "hello: cookie mode 3");
    hello_payload(&p, 4, 1, "x", 1); expect(1, &p, OWL_BAD_VALUE, "hello: the zero byte set");
    hello_payload(&p, 5, 0xffffffffu, "x", 1); expect(1, &p, OWL_OK, "hello: width -1");
    hello_payload(&p, 5, 0xfffffffeu, "x", 1); expect(1, &p, OWL_BAD_VALUE, "hello: width -2");
    hello_payload(&p, 6, 0xfffffffeu, "x", 1); expect(1, &p, OWL_BAD_VALUE, "hello: height -2");
    hello_payload(&p, 6, 0, "x", 1); expect(1, &p, OWL_OK, "hello: height 0");
    hello_payload(&p, -1, 0, name, 255); expect(1, &p, OWL_OK, "hello: a name at its bound");
    hello_payload(&p, -1, 0, name, 256); expect(1, &p, OWL_FIELD_LONG, "hello: a name past its bound");
    hello_payload(&p, -1, 0, "", 0); expect(1, &p, OWL_OK, "hello: an empty name");
    hello_payload(&p, -1, 0, "a\0b", 3); expect(1, &p, OWL_NUL, "hello: a NUL in the name");
    hello_payload(&p, -1, 0, "x", 1); m_u8(&p, 0); expect(1, &p, OWL_TRAILING, "hello: a byte after the name");
    // Cut at every length short of whole: a field runs past the payload.
    hello_payload(&p, -1, 0, "xyz", 3);
    for (size_t cut = 0; cut < p.length; cut++) {
        Bytes q = {0};
        m_raw(&q, p.bytes, cut);
        expect(1, &q, OWL_SHORT, "hello: cut short");
    }
    m_free(&p);
    // A name length past the bytes left, under its bound.
    p = (Bytes){0};
    m_u16(&p, 1); m_u8(&p, 0); m_u8(&p, 0); m_u8(&p, 0); m_u8(&p, 0); m_u32(&p, 1); m_u32(&p, 1); m_u32(&p, 9);
    m_raw(&p, "abc", 3);
    expect(1, &p, OWL_SHORT, "hello: a name longer than the bytes left");

    char *address = filled(8192, 'a'), *origin = filled(513, 'o');
    p = (Bytes){0}; m_text(&p, address, 8191); m_text(&p, origin, 512); expect(3, &p, OWL_OK, "state: at its bounds");
    p = (Bytes){0}; m_text(&p, address, 8192); m_text(&p, origin, 1); expect(3, &p, OWL_FIELD_LONG, "state: an address past its bound");
    p = (Bytes){0}; m_text(&p, address, 1); m_text(&p, origin, 513); expect(3, &p, OWL_FIELD_LONG, "state: an origin past its bound");
    p = (Bytes){0}; m_text(&p, "", 0); m_text(&p, origin, 1); expect(3, &p, OWL_EMPTY, "state: an empty address");
    p = (Bytes){0}; m_text(&p, address, 1); m_text(&p, "", 0); expect(3, &p, OWL_EMPTY, "state: an empty origin");
    p = (Bytes){0}; m_text(&p, "a\0", 2); m_text(&p, origin, 1); expect(3, &p, OWL_NUL, "state: a NUL in the address");
    p = (Bytes){0}; m_text(&p, address, 1); m_text(&p, "\0o", 2); expect(3, &p, OWL_NUL, "state: a NUL in the origin");
    p = (Bytes){0}; m_text(&p, address, 1); expect(3, &p, OWL_SHORT, "state: no origin");
    p = (Bytes){0}; m_text(&p, address, 1); m_text(&p, origin, 1); m_u8(&p, 1); expect(3, &p, OWL_TRAILING, "state: a byte after");

    for (unsigned bits = 0; bits < 256; bits++) {
        // A downgrade (8) needs a POST (4).
        bool good = bits < 16 && (!(bits & 8) || (bits & 4));
        navigate_head(&p, bits, 0, 0); m_text(&p, address, 1); m_text(&p, "", 0); m_text(&p, origin, 1);
        m_get(&p);
        expect(4, &p, good ? OWL_OK : OWL_BAD_BITS, "navigate: the bits");
    }
    for (unsigned policy = 0; policy < 256; policy++) {
        navigate_head(&p, 0, policy, 0); m_text(&p, address, 1); m_text(&p, "", 0); m_text(&p, origin, 1);
        m_get(&p);
        expect(4, &p, policy <= 4 ? OWL_OK : OWL_BAD_VALUE, "navigate: the policy");
        navigate_head(&p, 0, 0, policy); m_text(&p, address, 1); m_text(&p, "", 0); m_text(&p, origin, 1);
        m_get(&p);
        expect(4, &p, policy < 8 ? OWL_OK : OWL_BAD_VALUE, "navigate: the referrer policy");
    }
    navigate_head(&p, 0, 0, 0); m_text(&p, "", 0); m_text(&p, "", 0); m_text(&p, origin, 1);
    expect(4, &p, OWL_EMPTY, "navigate: an empty address");
    navigate_head(&p, 0, 0, 0); m_text(&p, address, 1); m_text(&p, "", 0); m_text(&p, "", 0);
    expect(4, &p, OWL_EMPTY, "navigate: an empty initiator");
    navigate_head(&p, 0, 0, 0); m_text(&p, address, 1); m_text(&p, address, 8192); m_text(&p, origin, 1);
    expect(4, &p, OWL_FIELD_LONG, "navigate: a from past its bound");
    navigate_head(&p, 0, 0, 0); m_text(&p, address, 8192); m_text(&p, "", 0); m_text(&p, origin, 1);
    expect(4, &p, OWL_FIELD_LONG, "navigate: an address past its bound");
    navigate_head(&p, 0, 0, 0); m_text(&p, address, 1); m_text(&p, "", 0); m_text(&p, origin, 513);
    expect(4, &p, OWL_FIELD_LONG, "navigate: an initiator past its bound");
    navigate_head(&p, 0, 0, 0); m_text(&p, address, 1); m_text(&p, "f\0", 2); m_text(&p, origin, 1);
    expect(4, &p, OWL_NUL, "navigate: a NUL in from");
    navigate_head(&p, 0, 0, 0); m_text(&p, address, 1); m_text(&p, "", 0); m_text(&p, origin, 1);
    m_get(&p); m_u8(&p, 0);
    expect(4, &p, OWL_TRAILING, "navigate: a byte after");
    p = (Bytes){0}; m_u8(&p, 0);
    expect(4, &p, OWL_SHORT, "navigate: no policy");
    p = (Bytes){0}; m_u8(&p, 0); m_u8(&p, 0);
    expect(4, &p, OWL_SHORT, "navigate: no referrer policy");
    static const struct { unsigned bits; size_t type, body; owl_rule_t rule; const char *what; } kSent[] = {
        {4, 255, 32768, OWL_OK, "navigate: a POST at its bounds"},
        {4, 0, 0, OWL_OK, "navigate: a POST with nothing to send"},
        {4, 256, 1, OWL_FIELD_LONG, "navigate: a type past its bound"},
        {4, 1, 32769, OWL_FIELD_LONG, "navigate: a body past its bound"},
        {0, 1, 0, OWL_BAD_VALUE, "navigate: a GET with a type"},
        {0, 0, 1, OWL_BAD_VALUE, "navigate: a GET with a body"},
    };
    char *type = filled(256, 't'), *body = filled(32769, '\0');
    for (size_t i = 0; i < sizeof(kSent) / sizeof(kSent[0]); i++) {
        navigate_head(&p, kSent[i].bits, 0, 0);
        m_text(&p, address, 1); m_text(&p, "", 0); m_text(&p, origin, 1);
        m_text(&p, type, kSent[i].type); m_text(&p, body, kSent[i].body);
        expect(4, &p, kSent[i].rule, kSent[i].what);
    }
    navigate_head(&p, 4, 0, 0); m_text(&p, address, 1); m_text(&p, "", 0); m_text(&p, origin, 1);
    m_text(&p, "t\0", 2); m_text(&p, "", 0);
    expect(4, &p, OWL_NUL, "navigate: a NUL in the type");
    // Every length short of a whole POST, the fields' own lengths included.
    Bytes sent;
    navigate_head(&sent, 4, 0, 0); m_text(&sent, address, 2); m_text(&sent, address, 2); m_text(&sent, origin, 2);
    m_text(&sent, type, 3); m_text(&sent, body, 5);
    for (size_t cut = 0; cut < sent.length; cut++) {
        p = (Bytes){0}; m_raw(&p, sent.bytes, cut);
        expect(4, &p, OWL_SHORT, "navigate: a POST cut short");
    }
    m_free(&sent); free(type); free(body);

    p = (Bytes){0}; m_text(&p, origin, 512); m_text(&p, origin, 512); m_text(&p, "\0\0", 2);
    expect(5, &p, OWL_OK, "message: NULs in a pack are bytes");
    p = (Bytes){0}; m_text(&p, origin, 1); m_text(&p, "*", 1); m_u32(&p, 0);
    expect(5, &p, OWL_EMPTY, "message: an empty pack");
    p = (Bytes){0}; m_text(&p, origin, 1); m_text(&p, "*", 1); m_u32(&p, OWL_PACK_MAX + 1);
    expect(5, &p, OWL_FIELD_LONG, "message: a pack past its bound");
    p = (Bytes){0}; m_text(&p, origin, 1); m_text(&p, "*", 1); m_u32(&p, 5); m_raw(&p, "abcd", 4);
    expect(5, &p, OWL_SHORT, "message: a pack longer than the bytes left");
    p = (Bytes){0}; m_text(&p, "", 0); m_text(&p, "*", 1); m_text(&p, "p", 1);
    expect(5, &p, OWL_EMPTY, "message: an empty origin");
    p = (Bytes){0}; m_text(&p, origin, 1); m_text(&p, "", 0); m_text(&p, "p", 1);
    expect(5, &p, OWL_EMPTY, "message: an empty target");
    p = (Bytes){0}; m_text(&p, origin, 513); m_text(&p, "*", 1); m_text(&p, "p", 1);
    expect(5, &p, OWL_FIELD_LONG, "message: an origin past its bound");
    p = (Bytes){0}; m_text(&p, origin, 1); m_text(&p, origin, 513); m_text(&p, "p", 1);
    expect(5, &p, OWL_FIELD_LONG, "message: a target past its bound");
    p = (Bytes){0}; m_text(&p, origin, 1); m_text(&p, "*\0", 2); m_text(&p, "p", 1);
    expect(5, &p, OWL_NUL, "message: a NUL in the target");
    p = (Bytes){0}; m_text(&p, origin, 1); m_text(&p, "*", 1); m_text(&p, "p", 1); m_u8(&p, 0);
    expect(5, &p, OWL_TRAILING, "message: a byte after the pack");

    p = (Bytes){0}; m_u8(&p, 0); expect(9, &p, OWL_OK, "sever: context ended");
    p = (Bytes){0}; m_u8(&p, 1); expect(9, &p, OWL_OK, "sever: cluster retired");
    p = (Bytes){0}; m_u8(&p, 2); expect(9, &p, OWL_OK, "sever: the policy switched");
    p = (Bytes){0}; m_u8(&p, 3); expect(9, &p, OWL_BAD_VALUE, "sever: a why this build does not know");

    for (unsigned bits = 0; bits < 256; bits++) {
        p = (Bytes){0}; m_u8(&p, bits); m_raw(&p, "\0z", 2);
        expect(2, &p, bits < 2 ? OWL_OK : OWL_BAD_BITS, "jar: the bits");
    }
    p = (Bytes){0}; m_u8(&p, 1); expect(2, &p, OWL_OK, "jar: the end alone, no changes");
    p = (Bytes){0}; expect(2, &p, OWL_SHORT, "jar: no bits");
    p = (Bytes){0}; expect(9, &p, OWL_SHORT, "sever: no why");
    p = (Bytes){0}; m_u8(&p, 0); m_u8(&p, 0); expect(9, &p, OWL_TRAILING, "sever: a byte after");

    p = (Bytes){0}; m_u32(&p, 2); m_u8(&p, 0); expect(10, &p, OWL_OK, "port: a lane and a pack of one byte");
    p = (Bytes){0}; m_u32(&p, 0); m_u8(&p, 0); expect(10, &p, OWL_BAD_VALUE, "port: lane 0");
    p = (Bytes){0}; m_u32(&p, 3); expect(10, &p, OWL_EMPTY, "port: no pack");
    p = (Bytes){0}; m_u8(&p, 2); m_u8(&p, 0); m_u8(&p, 0); expect(10, &p, OWL_SHORT, "port: a lane cut short");
    p = (Bytes){0}; m_u32(&p, 0xffffffffu); m_raw(&p, "\0\0", 2);
    expect(10, &p, OWL_OK, "port: the largest lane; its bit is the page's to check");
    p = (Bytes){0}; m_u32(&p, 7); expect(11, &p, OWL_OK, "port close: a lane");
    p = (Bytes){0}; m_u32(&p, 0); expect(11, &p, OWL_BAD_VALUE, "port close: lane 0");
    p = (Bytes){0}; m_u8(&p, 7); expect(11, &p, OWL_SHORT, "port close: a lane cut short");
    p = (Bytes){0}; m_u32(&p, 7); m_u8(&p, 0); expect(11, &p, OWL_TRAILING, "port close: a byte after");
    free(name); free(address); free(origin);
}

// ── Header rules, through the reader ────────────────────────────────────

static owl_rule_t header_verdict(const uint8_t *h)
{
    Driven d = drive(h, 12, NULL, 0, NULL);
    owl_rule_t rule = d.seen.broken;
    driven_free(&d);
    return rule;
}

static void header_cases(void)
{
    uint8_t h[12];
    Bytes b = {0};
    m_header(&b, 3, 10);
    memcpy(h, b.bytes, 12);
    m_free(&b);
    check(header_verdict(h) == OWL_OK, "header: a good one");
    for (int i = 0; i < 4; i++) {
        uint8_t x[12];
        memcpy(x, h, 12);
        x[i] ^= 0x20;
        check(header_verdict(x) == OWL_BAD_MAGIC, "header: each magic byte");
    }
    for (unsigned type = 0; type < 256; type++) {
        uint8_t x[12];
        memcpy(x, h, 12);
        x[4] = (uint8_t)type;
        x[8] = 0;  // length 0: within every known type's maximum
        bool known = type >= 1 && type <= 11;
        check(header_verdict(x) == (known ? OWL_OK : OWL_UNKNOWN_TYPE), "header: each type");
    }
    for (unsigned bit = 0; bit < 8; bit++) {
        uint8_t x[12];
        memcpy(x, h, 12);
        x[5] = (uint8_t)(1u << bit);
        check(header_verdict(x) == OWL_HEADER_FLAGS, "header: each flag");
    }
    for (int i = 6; i < 8; i++)
        for (unsigned bit = 0; bit < 8; bit++) {
            uint8_t x[12];
            memcpy(x, h, 12);
            x[i] = (uint8_t)(1u << bit);
            check(header_verdict(x) == OWL_RESERVED, "header: each reserved bit");
        }
    // The order a reader meets them: magic, type, flags, reserved, length.
    uint8_t all[12] = {'O', 'W', 'L', '2', 12, 1, 1, 0, 0xff, 0xff, 0xff, 0xff};
    check(header_verdict(all) == OWL_BAD_MAGIC, "header: magic first");
    all[3] = '1';
    check(header_verdict(all) == OWL_UNKNOWN_TYPE, "header: then the type");
    all[4] = 3;
    check(header_verdict(all) == OWL_HEADER_FLAGS, "header: then the flags");
    all[5] = 0;
    check(header_verdict(all) == OWL_RESERVED, "header: then the reserved bytes");
    all[6] = 0;
    check(header_verdict(all) == OWL_TOO_LONG, "header: then the length");
    static const unsigned kTypes[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    for (size_t i = 0; i < sizeof(kTypes) / sizeof(kTypes[0]); i++) {
        uint8_t x[12];
        Bytes at = {0}, past = {0};
        m_header(&at, kTypes[i], m_max(kTypes[i]));
        m_header(&past, kTypes[i], m_max(kTypes[i]) + 1);
        Driven d = drive(at.bytes, 12, NULL, 0, NULL);
        check(d.seen.broken == OWL_OK && d.seen.ended_mid == (m_max(kTypes[i]) != 0) &&
              d.seen.count == (m_max(kTypes[i]) == 0), "header: a length at the type's maximum");
        driven_free(&d);
        memcpy(x, past.bytes, 12);
        check(header_verdict(x) == OWL_TOO_LONG, "header: one past the type's maximum");
        m_free(&at);
        m_free(&past);
    }
}

// ── A stream of every kind, cut everywhere ──────────────────────────────

static void stream_of_every_kind(Bytes *s)
{
    uint8_t buffer[1u << 15];
    owl_hello_t h = {.version = 1, .role = 0, .bits = 1, .cookies = 1, .width = -1, .height = 360,
                     .name = span("signin", 6)};
    m_raw(s, buffer, owl_put_hello(buffer, sizeof(buffer), &h));
    owl_state_t st = {span("https://b.test/x?y#z", 20), span("https://b.test", 14)};
    m_raw(s, buffer, owl_put_state(buffer, sizeof(buffer), &st));
    owl_navigate_t nv = {.bits = 2, .address = span("https://b.test/next", 19), .from = span("https://a.test/", 15),
                         .initiator = span("https://a.test", 14)};
    m_raw(s, buffer, owl_put_navigate(buffer, sizeof(buffer), &nv));
    nv.bits = OWL_NAVIGATE_POST;
    nv.type = span("text/plain", 10);
    nv.body = span("a=\0\1OWL1", 8);
    m_raw(s, buffer, owl_put_navigate(buffer, sizeof(buffer), &nv));
    static uint8_t pack[300];
    for (size_t i = 0; i < sizeof(pack); i++) pack[i] = (uint8_t)(i * 7);
    owl_message_t m = {span("https://a.test", 14), span("null", 4), {pack, sizeof(pack)}};
    m_raw(s, buffer, owl_put_message_head(buffer, sizeof(buffer), &m));
    m_raw(s, pack, sizeof(pack));
    m_raw(s, buffer, owl_put_empty(buffer, sizeof(buffer), OWL_FOCUS));
    m_raw(s, buffer, owl_put_empty(buffer, sizeof(buffer), OWL_CLOSE));
    static uint8_t changes[40];
    for (size_t i = 0; i < sizeof(changes); i++) changes[i] = (uint8_t)(i * 13);
    m_raw(s, buffer, owl_put_jar_head(buffer, sizeof(buffer), OWL_JAR_END, sizeof(changes)));
    m_raw(s, changes, sizeof(changes));
    m_raw(s, buffer, owl_put_port_head(buffer, sizeof(buffer), 6, sizeof(pack)));
    m_raw(s, pack, sizeof(pack));
    m_raw(s, buffer, owl_put_port_close(buffer, sizeof(buffer), 6));
    m_raw(s, buffer, owl_put_sever(buffer, sizeof(buffer), 0));
    m_raw(s, buffer, owl_put_empty(buffer, sizeof(buffer), OWL_CLOSING));
}

static bool drive_matches(const uint8_t *s, size_t n, const size_t *cuts, size_t count, const MStream *model)
{
    Driven d = drive(s, n, cuts, count, NULL);
    bool same = same_as_model(&d, s, model);
    driven_free(&d);
    return same;
}

static void split_cases(void)
{
    Bytes s = {0};
    stream_of_every_kind(&s);
    MStream whole = m_read(s.bytes, s.length);
    check(whole.count == 12 && whole.broken == OWL_OK && !whole.ended_mid, "split: the model reads twelve records");
    check(drive_matches(s.bytes, s.length, NULL, 0, &whole), "split: in one piece, as the model");
    for (size_t at = 0; at <= s.length; at++) {
        size_t cut[1] = {at};
        if (!drive_matches(s.bytes, s.length, cut, 1, &whole)) fprintf(stderr, "  two pieces at %zu\n", at);
        check(drive_matches(s.bytes, s.length, cut, 1, &whole), "split: two pieces at every offset");
    }
    static const size_t kSizes[] = {1, 2, 3, 7, 4093};
    size_t *cuts = malloc(s.length * sizeof(*cuts));
    if (!cuts) abort();
    for (size_t k = 0; k < sizeof(kSizes) / sizeof(kSizes[0]); k++) {
        size_t count = 0;
        for (size_t at = kSizes[k]; at < s.length; at += kSizes[k]) cuts[count++] = at;
        check(drive_matches(s.bytes, s.length, cuts, count, &whole), "split: pieces of one size");
    }
    // Every prefix: whole records, and a record under way exactly where the
    // model says one is.
    for (size_t n = 0; n <= s.length; n++) {
        MStream part = m_read(s.bytes, n);
        size_t cut[1] = {n / 2};
        check(drive_matches(s.bytes, n, cut, 1, &part), "split: every prefix ends where the model's does");
    }
    // A broken header after good records, at every offset of the break.
    for (size_t at = 0; at + 12 <= s.length; at++) {
        Bytes t = {0};
        m_raw(&t, s.bytes, s.length);
        MStream before = m_read(t.bytes, t.length);
        size_t start = 0;
        for (size_t i = 0; i < before.count; i++)
            if (before.records[i].offset - 12 <= at) start = before.records[i].offset - 12;
        t.bytes[start + 3] = 'X';
        MStream broken = m_read(t.bytes, t.length);
        size_t cut[1] = {at};
        check(broken.broken == OWL_BAD_MAGIC && drive_matches(t.bytes, t.length, cut, 1, &broken),
              "split: a broken record stops the stream where the model stops");
        m_free(&t);
    }
    free(cuts);
    m_free(&s);
}

// End-of-file at every offset of each record: under way inside it, not at
// its edges.
static void ended_cases(void)
{
    Bytes s = {0};
    stream_of_every_kind(&s);
    MStream whole = m_read(s.bytes, s.length);
    for (size_t i = 0; i < whole.count; i++) {
        size_t start = whole.records[i].offset - 12, end = whole.records[i].offset + whole.records[i].length;
        for (size_t n = start; n <= end; n++) {
            Driven d = drive(s.bytes, n, NULL, 0, NULL);
            bool inside = n != start && n != end;
            check(d.seen.ended_mid == inside && d.seen.broken == OWL_OK, "ended: under way only inside a record");
            driven_free(&d);
        }
    }
    owl_reader_t fresh;
    owl_reader_init(&fresh);
    check(!owl_take_ended(&fresh), "ended: a fresh reader is at an edge");
    // A broken reader is not "under way": its rule says what happened.
    uint8_t bad[12] = {'X'};
    owl_reader_t r;
    owl_reader_init(&r);
    size_t used;
    owl_event_t e;
    check(owl_take(&r, bad, 12, &used, &e) == OWL_BROKEN && !owl_take_ended(&r), "ended: a broken reader is not under way");
    // NEED repeats until a buffer is given.
    owl_reader_init(&r);
    check(owl_take(&r, s.bytes, s.length, &used, &e) == OWL_NEED && used == 12 &&
          owl_take(&r, s.bytes + 12, s.length - 12, &used, &e) == OWL_NEED && used == 0 && owl_take_ended(&r),
          "ended: a NEED waits for its buffer, and is under way");
    m_free(&s);
}

int main(void)
{
    build_cases();
    payload_rule_cases();
    header_cases();
    split_cases();
    ended_cases();
    printf("owl: %u checks, %u failed\n", checks, failures);
    return failures != 0;
}
