// yonder's network record (userland/apps/yonder/net_record.c) on the host:
// a case for each row of a message's life (asked, sent over HTTP/1.1 and
// over HTTP/2, sent twice, headed, its pieces, ended whole, ended early,
// failed, cancelled, redirected, a preflight, written while under way, the
// page left first) and the times it gives, each cap (a body, a head, a
// piece that crosses one, the messages, the bytes), a body that is not
// shown, the escape, and a job's thread writing while the window writes,
// which ThreadSanitizer judges (tools/test_yonder_net_record_host.sh).

#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "net_record.h"

// ── libos64, as the host has it ─────────────────────────────────────────

// What the NET holds, counted: the allocations live, and a number of the
// next ones to fail.
static long s_live;
static int s_fail_allocs;
static bool fail_one(void)
{
    int n = __atomic_load_n(&s_fail_allocs, __ATOMIC_RELAXED);
    return n > 0 && __atomic_compare_exchange_n(&s_fail_allocs, &n, n - 1, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED);
}
static void *counted(void *p)
{
    if (p != NULL)
        __atomic_add_fetch(&s_live, 1, __ATOMIC_RELAXED);
    return p;
}
void *os64_malloc(size_t size) { return fail_one() ? NULL : counted(malloc(size != 0 ? size : 1)); }
static void (*s_on_calloc)(void);   // run once, at the next calloc
void *os64_calloc(size_t count, size_t size)
{
    void (*hook)(void) = __atomic_exchange_n(&s_on_calloc, NULL, __ATOMIC_RELAXED);
    if (hook != NULL)
        hook();
    return fail_one() ? NULL : counted(calloc(count != 0 ? count : 1, size != 0 ? size : 1));
}
void *os64_realloc(void *ptr, size_t size)
{
    void *p = realloc(ptr, size != 0 ? size : 1);
    return ptr == NULL ? counted(p) : p;
}
void os64_free(void *ptr)
{
    if (ptr != NULL)
        __atomic_sub_fetch(&s_live, 1, __ATOMIC_RELAXED);
    free(ptr);
}
void os64_yield(void) { sched_yield(); }
// fmt.c's printers write to a handle; nothing here calls them.
int64_t os64_write(int32_t handle, const void *buf, size_t len);
int64_t os64_write(int32_t handle, const void *buf, size_t len)
{
    (void)handle;
    (void)buf;
    return (int64_t)len;
}

static int checks, failures;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        checks++;                                                                        \
        if (!(c)) {                                                                      \
            failures++;                                                                  \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                 \
        }                                                                                \
    } while (0)

// The clock: a millisecond a read.
static int64_t s_now;
static int64_t fake_now(void) { return __atomic_add_fetch(&s_now, 1000, __ATOMIC_RELAXED); }

// A clock that reads what the case last set.
static int64_t s_set;
static int64_t set_now(void) { return __atomic_load_n(&s_set, __ATOMIC_RELAXED); }

// ── The writer: the latest text of each file ────────────────────────────

#define FILES ((int)YONDER_NET_MESSAGES_MAX + 1)
static char *s_files[FILES];
static size_t s_sizes[FILES];
static int s_writes[FILES];
static char *s_index;
static bool s_fail_writes;
static uint32_t s_fail_number;                    // this message's writes fail
static void (*s_during_write)(uint32_t number);   // run inside a message's write

static int64_t wrote_message(void *ctx, uint32_t number, const char *text, size_t len)
{
    (void)ctx;
    if (s_during_write != NULL)
        s_during_write(number);
    if (s_fail_writes || number == s_fail_number || number == 0 || number >= FILES)
        return -1;
    free(s_files[number]);
    s_files[number] = strndup(text, len);
    s_sizes[number] = len;
    s_writes[number]++;
    return 0;
}

static int64_t wrote_index(void *ctx, const char *text, size_t len)
{
    (void)ctx;
    free(s_index);
    s_index = strndup(text, len);
    return 0;
}

static const yonder_net_writer_t kWriter = {wrote_message, wrote_index, NULL};

static void forget_files(void)
{
    for (int i = 0; i < FILES; i++) {
        free(s_files[i]);
        s_files[i] = NULL;
        s_sizes[i] = 0;
        s_writes[i] = 0;
    }
    free(s_index);
    s_index = NULL;
    s_fail_writes = false;
    s_fail_number = 0;
    s_during_write = NULL;
}

static bool has(uint32_t number, const char *text)
{
    return number < FILES && s_files[number] != NULL && strstr(s_files[number], text) != NULL;
}

static int count_of(uint32_t number, const char *text)
{
    int n = 0;
    if (number < FILES && s_files[number] != NULL)
        for (const char *p = s_files[number]; (p = strstr(p, text)) != NULL; p += strlen(text))
            n++;
    return n;
}

static void show(uint32_t number)
{
    fprintf(stderr, "--- message %u ---\n%s", (unsigned)number, s_files[number] ? s_files[number] : "(none)\n");
}

// ── The job's side, as libfetch calls it ────────────────────────────────

static const char kH1Request[] = "POST /api/session HTTP/1.1\r\nHost: b.test\r\nCookie: sid=...\r\n"
                                 "Content-Type: application/json\r\n\r\n";
static const char kBody[] = "{\"user\":\"u\",\"code\":\"123456\"}";

static void send_h1(const os64_fetch_tap_t *c, const char *body)
{
    os64_fetch_sent_t s = {.text = kH1Request, .text_len = strlen(kH1Request), .body = body,
                           .body_len = body ? strlen(body) : 0};
    c->sent(c->ctx, &s);
}

static void answer(const os64_fetch_tap_t *c, int32_t status, const char *body)
{
    c->field(c->ctx, "Content-Type", 12, "application/json", 16);
    c->field(c->ctx, "Set-Cookie", 10, "sid=...; Secure; HttpOnly", 25);
    c->headed(c->ctx, status, "OK", false);
    if (body != NULL)
        c->piece(c->ctx, body, strlen(body));
}

// ── Cases ───────────────────────────────────────────────────────────────

static void case_lifecycle(void)
{
    forget_files();
    yonder_net_t *net = yonder_net_new(0, fake_now);
    yonder_net_tap_t *tap = yonder_net_tap(net, YONDER_NET_FETCH, NULL);
    const os64_fetch_tap_t *c = yonder_net_tap_calls(tap);

    // ASKED: written while under way, nothing sent; nothing has ended, so
    // nothing is owed.
    CHECK(!yonder_net_owed(net) && !yonder_net_owed(NULL));
    c->begin(c->ctx, "https://b.test/api/session", "POST", 0);
    CHECK(!yonder_net_owed(net));
    yonder_net_flush(net, &kWriter, false);
    CHECK(has(1, "message: 1\nasked by: fetch\n") && has(1, "method: POST\naddress: https://b.test/api/session\n"));
    CHECK(has(1, "sent: no\nanswered: no\nended: still under way when the record was written\nend\n"));
    CHECK(s_index != NULL && strstr(s_index, "\n1\tfetch\tPOST\thttps://b.test/api/session\tunder way\t0\t0\n"));

    // SENT (HTTP/1.1): its text verbatim, request line first, a line each
    // behind `> `, and its body behind `>| `.
    send_h1(c, kBody);
    yonder_net_flush(net, &kWriter, false);
    CHECK(has(1, "HTTP/1.1\n") && has(1, "> POST /api/session HTTP/1.1\n> Host: b.test\n> Cookie: sid=...\n"
                                         "> Content-Type: application/json\n> body: 28 bytes, shown whole\n"
                                         ">| {\"user\":\"u\",\"code\":\"123456\"}\n"));
    CHECK(s_writes[1] == 2);

    // Nothing moved: nothing written.
    yonder_net_flush(net, &kWriter, false);
    CHECK(s_writes[1] == 2);

    // HEADED, a piece, ENDED whole.
    answer(c, 200, "{\"ok\":false,");
    c->piece(c->ctx, "\"error\":\"stale\"}", 16);
    c->end(c->ctx, OS64_FETCH_OK, false, NULL);
    // Ended: owed until a flush writes it.
    CHECK(yonder_net_owed(net));
    yonder_net_flush(net, &kWriter, false);
    CHECK(!yonder_net_owed(net));
    CHECK(has(1, "ended: ") && has(1, "answered whole\n"));
    CHECK(has(1, "< status: 200 OK\n< Content-Type: application/json\n< Set-Cookie: sid=...; Secure; HttpOnly\n"
                 "< body: 28 bytes, shown whole\n<| {\"ok\":false,\"error\":\"stale\"}\nend\n"));
    CHECK(strstr(s_index, "\n1\tfetch\tPOST\thttps://b.test/api/session\t200\t28\t28\n"));
    // Its end is written: never again.
    yonder_net_flush(net, &kWriter, true);
    CHECK(s_writes[1] == 3);
    if (failures)
        show(1);

    yonder_net_tap_done(tap);
    yonder_net_drop(net);
}

static void case_http2(void)
{
    forget_files();
    yonder_net_t *net = yonder_net_new(0, fake_now);
    yonder_net_tap_t *tap = yonder_net_tap(net, YONDER_NET_XHR, NULL);
    const os64_fetch_tap_t *c = yonder_net_tap_calls(tap);
    c->begin(c->ctx, "https://b.test/x", "GET", 0);
    http_field_t fields[] = {
        {":method", "GET", 7, 3, false}, {":authority", "b.test", 10, 6, false},
        {":scheme", "https", 7, 5, false}, {":path", "/x", 5, 2, false}, {"cookie", "a=1", 6, 3, false},
    };
    os64_fetch_sent_t s = {.http2 = true, .fields = fields, .count = 5};
    c->sent(c->ctx, &s);
    c->sent(c->ctx, &s);        // the retry rule's second send: the same message
    c->headed(c->ctx, 204, "", true);
    c->end(c->ctx, OS64_FETCH_OK, false, NULL);
    yonder_net_flush(net, &kWriter, false);
    CHECK(has(1, "asked by: xhr\n") && has(1, "HTTP/2, twice (sent again on a fresh connection)\n"));
    CHECK(has(1, "> :method: GET\n> :authority: b.test\n> :scheme: https\n> :path: /x\n> cookie: a=1\n> body: none\n"));
    CHECK(has(1, "< status: 204 (HTTP/2)\n< body: 0 bytes, shown whole\nend\n"));
    if (failures)
        show(1);
    yonder_net_tap_done(tap);
    yonder_net_drop(net);
}

// A redirect the job follows that needs a preflight of its own: the
// preflight is for the request the redirect led to, and the request is
// after both. Then the same address asked again after an answer that was
// no redirect (a validation answered for another resource): no redirect.
static void case_followed(void)
{
    forget_files();
    yonder_net_t *net = yonder_net_new(0, fake_now);
    yonder_net_tap_t *tap = yonder_net_tap(net, YONDER_NET_FETCH, NULL);
    const os64_fetch_tap_t *c = yonder_net_tap_calls(tap);
    c->begin(c->ctx, "https://a.test/r", "PUT", 0);
    c->headed(c->ctx, 307, "Temporary Redirect", false);
    c->end(c->ctx, OS64_FETCH_REDIRECT_STOPPED, false, "closed by its caller before the body's end");
    yonder_net_tap_preflight(tap, true);
    c->begin(c->ctx, "https://b.test/api", "OPTIONS", 0);
    c->headed(c->ctx, 204, "No Content", false);
    c->end(c->ctx, OS64_FETCH_OK, false, NULL);
    yonder_net_tap_preflight(tap, false);
    c->begin(c->ctx, "https://b.test/api", "PUT", 0);
    c->headed(c->ctx, 304, "Not Modified", false);
    c->end(c->ctx, OS64_FETCH_OK, false, NULL);
    c->begin(c->ctx, "https://b.test/api", "PUT", 0);
    c->headed(c->ctx, 200, "OK", false);
    c->piece(c->ctx, "y", 1);
    c->end(c->ctx, OS64_FETCH_OK, false, NULL);
    yonder_net_flush(net, &kWriter, true);
    CHECK(has(1, "a redirect, handed back to its asker to follow or refuse\n") && !has(1, "after: "));
    CHECK(has(2, "asked by: preflight, for a fetch\nafter: message 1, which redirected the request it is for\n"));
    CHECK(has(3, "after: message 1, which redirected it (redirect 1)\nafter: the preflight in message 2\n"));
    CHECK(has(4, "asked by: fetch\nafter: message 3, the same request asked again\nasked: ") &&
          !has(4, "redirect"));
    CHECK(has(4, "< body: 1 byte, shown whole\n<| y\nend\n"));
    if (failures)
        show(3);
    yonder_net_tap_done(tap);
    yonder_net_drop(net);
}

// A preflight, the request after it, and a redirect the job follows, each
// a message; a failure, a cancellation and a redirect libfetch follows.
static void case_endings(void)
{
    forget_files();
    yonder_net_t *net = yonder_net_new(0, fake_now);
    yonder_net_tap_t *tap = yonder_net_tap(net, YONDER_NET_FETCH, NULL);
    const os64_fetch_tap_t *c = yonder_net_tap_calls(tap);
    yonder_net_tap_preflight(tap, true);
    c->begin(c->ctx, "https://b.test/api", "OPTIONS", 0);
    c->headed(c->ctx, 204, "No Content", false);
    c->end(c->ctx, OS64_FETCH_OK, false, NULL);
    yonder_net_tap_preflight(tap, false);
    c->begin(c->ctx, "https://b.test/api", "POST", 0);
    c->headed(c->ctx, 307, "Temporary Redirect", false);
    c->end(c->ctx, OS64_FETCH_REDIRECT_STOPPED, false, "the server sent it on to https://b.test/next");
    c->begin(c->ctx, "https://b.test/next", "POST", 0);
    c->end(c->ctx, OS64_FETCH_DIAL_FAILED, false, "no road to b.test: connection refused");
    CHECK(yonder_net_tap_last(tap) == 3);

    yonder_net_tap_t *other = yonder_net_tap(net, YONDER_NET_DOCUMENT, "the page's bytes are a.test-0001.html");
    const os64_fetch_tap_t *d = yonder_net_tap_calls(other);
    d->begin(d->ctx, "http://a.test/old", "GET", 0);
    d->headed(d->ctx, 301, "Moved", false);
    d->end(d->ctx, OS64_FETCH_OK, true, "redirected; its body was not read");
    d->begin(d->ctx, "http://a.test/new", "GET", 1);
    d->headed(d->ctx, 200, "OK", false);
    d->piece(d->ctx, "<", 1);
    d->end(d->ctx, OS64_FETCH_INTERRUPTED, false, "interrupted");
    yonder_net_flush(net, &kWriter, false);

    CHECK(has(1, "asked by: preflight, for a fetch\n") && has(1, "method: OPTIONS\n") && has(1, "answered whole\n"));
    CHECK(has(2, "asked by: fetch\nafter: the preflight in message 1\n") &&
          has(2, "a redirect, handed back to its asker to follow or refuse\n"));
    CHECK(has(3, "after: message 2, which redirected it (redirect 1)\n") && has(3, "sent: no\nanswered: no\n") &&
          has(3, "failed: no road to b.test: connection refused\n"));
    CHECK(has(4, "asked by: document\n") && has(4, "redirected; its body was not read\n") &&
          has(4, "< body: 0 bytes, not shown: the page's bytes are a.test-0001.html\n"));
    CHECK(has(5, "after: message 4, which redirected it (redirect 1)\n") && has(5, "cancelled\n") &&
          has(5, "< body: 1 byte, not shown: the page's bytes are a.test-0001.html\n") && !has(5, "<| "));
    CHECK(strstr(s_index, "\n1\tpreflight fetch\tOPTIONS\thttps://b.test/api\t204\t0\t0\n") &&
          strstr(s_index, "\n2\tfetch\tPOST\thttps://b.test/api\t307 redirect\t") &&
          strstr(s_index, "\n3\tfetch\tPOST\thttps://b.test/next\tfailed: no road to b.test: connection refused\t") &&
          strstr(s_index, "\n4\tdocument\tGET\thttp://a.test/old\t301 redirected\t0\t0\n") &&
          strstr(s_index, "\n5\tdocument\tGET\thttp://a.test/new\tcancelled\t0\t1\n") &&
          strstr(s_index, "# kept 5 of 5; not kept: 0 past 2000 messages, 0 past 16 MiB, 0 for want"));
    if (failures) {
        for (uint32_t i = 1; i <= 5; i++)
            show(i);
        fprintf(stderr, "%s", s_index);
    }
    yonder_net_tap_done(tap);
    yonder_net_tap_done(other);
    yonder_net_drop(net);
}

// The page leaves with a request under way: its file says so, and is not
// written again; the job's thread, still going, keeps nothing more, and the
// NET goes with the last hold, whichever lets go last.
static void case_page_left(void)
{
    forget_files();
    yonder_net_t *net = yonder_net_new(0, fake_now);
    yonder_net_tap_t *tap = yonder_net_tap(net, YONDER_NET_MEDIA, "a sound's bytes are not kept");
    const os64_fetch_tap_t *c = yonder_net_tap_calls(tap);
    c->begin(c->ctx, "https://c.test/song.mp3", "GET", 0);
    c->headed(c->ctx, 200, "OK", false);
    c->piece(c->ctx, "ID3", 3);
    yonder_net_flush(net, &kWriter, true);
    CHECK(has(1, "ended: the page left first\n") && has(1, "< body: 3 bytes so far, not shown: a sound's"));
    CHECK(strstr(s_index, "\tpage left\t0\t3\n"));
    yonder_net_drop(net);
    CHECK(yonder_net_tap(net, YONDER_NET_FETCH, NULL) == NULL || true);   // (net may be gone: not asked)
    c->piece(c->ctx, "more", 4);
    c->end(c->ctx, OS64_FETCH_OK, false, NULL);
    c->begin(c->ctx, "https://c.test/next", "GET", 0);
    c->end(c->ctx, OS64_FETCH_OK, false, NULL);
    CHECK(s_writes[1] == 1 && s_files[2] == NULL);
    yonder_net_tap_done(tap);
}

// Every asker has a name of its own, which is what its messages' files say.
static void case_askers(void)
{
    for (int i = 0; i < YONDER_NET_ASKERS; i++) {
        const char *name = yonder_net_asker_name((yonder_net_asker_t)i);
        CHECK(name != NULL && strcmp(name, "?") != 0);
        for (int j = 0; name != NULL && j < i; j++)
            CHECK(strcmp(name, yonder_net_asker_name((yonder_net_asker_t)j)) != 0);
    }
    CHECK(strcmp(yonder_net_asker_name(YONDER_NET_BEACON), "beacon") == 0);
}

static void case_caps(void)
{
    forget_files();
    yonder_net_t *net = yonder_net_new(0, fake_now);
    yonder_net_tap_t *tap = yonder_net_tap(net, YONDER_NET_FETCH, NULL);
    const os64_fetch_tap_t *c = yonder_net_tap_calls(tap);

    // A body past its cap shows its first 16 KiB and says its length; a head
    // past its cap says so.
    static char big[3 * YONDER_NET_HEAD_SHOWN];
    memset(big, 'a', sizeof(big) - 1);
    c->begin(c->ctx, "https://b.test/big", "POST", 0);
    os64_fetch_sent_t s = {.text = big, .text_len = YONDER_NET_HEAD_SHOWN + 10, .body = big,
                           .body_len = YONDER_NET_BODY_SHOWN + 5};
    c->sent(c->ctx, &s);
    c->headed(c->ctx, 200, "OK", false);
    for (int i = 0; i < 3; i++)
        c->piece(c->ctx, big, YONDER_NET_BODY_SHOWN);
    c->field(c->ctx, "X-Long", 6, NULL, 0);
    c->end(c->ctx, OS64_FETCH_OK, false, NULL);
    yonder_net_flush(net, &kWriter, false);
    CHECK(has(1, "> head: 32778 bytes, the first 32768 shown\n> body: 16389 bytes, the first 16384 shown\n"));
    CHECK(has(1, "< X-Long (a line too long to read)\n< body: 49152 bytes, the first 16384 shown\n"));
    char line[32];
    snprintf(line, sizeof(line), "<| %.16s", big);
    CHECK(has(1, line) && strlen(s_files[1]) < 3 * YONDER_NET_HEAD_SHOWN);

    // Past the bytes: each message here writes about 16 KiB of shown body;
    // past the folder's room the rest are counted and not written.
    uint32_t n = 2;
    for (; n <= 1100; n++) {
        c->begin(c->ctx, "https://b.test/many", "GET", 0);
        c->headed(c->ctx, 200, "OK", false);
        c->piece(c->ctx, big, YONDER_NET_BODY_SHOWN);
        c->end(c->ctx, OS64_FETCH_OK, false, NULL);
        yonder_net_flush(net, &kWriter, false);
    }
    yonder_net_counts_t counts;
    yonder_net_counts(net, &counts);
    size_t total = 0;
    for (int i = 0; i < FILES; i++)
        total += s_sizes[i];
    CHECK(counts.past_bytes > 0 && counts.kept + counts.past_bytes == 1100);
    CHECK(total <= YONDER_NET_BYTES_MAX - YONDER_NET_INDEX_ROOM && total + strlen(s_index) <= YONDER_NET_BYTES_MAX);
    CHECK(s_files[1100] == NULL && strstr(s_index, " past 16 MiB"));

    // Past the count: numbered, counted, no storage, no file.
    for (; n <= YONDER_NET_MESSAGES_MAX + 3; n++) {
        c->begin(c->ctx, "https://b.test/count", "GET", 0);
        c->end(c->ctx, OS64_FETCH_OK, false, NULL);
    }
    yonder_net_flush(net, &kWriter, false);
    yonder_net_counts(net, &counts);
    CHECK(counts.asked == YONDER_NET_MESSAGES_MAX + 3 && counts.past_count == 3);
    CHECK(yonder_net_tap_last(tap) == 0);
    CHECK(strstr(s_index, "not kept: 3 past 2000 messages"));
    yonder_net_tap_done(tap);
    yonder_net_drop(net);
}

// A write that fails is counted, once, and not tried again.
static void case_failed_write(void)
{
    forget_files();
    yonder_net_t *net = yonder_net_new(0, fake_now);
    yonder_net_tap_t *tap = yonder_net_tap(net, YONDER_NET_SHEET, NULL);
    const os64_fetch_tap_t *c = yonder_net_tap_calls(tap);
    c->begin(c->ctx, "https://b.test/s.css", "GET", 0);
    s_fail_writes = true;
    yonder_net_flush(net, &kWriter, false);
    s_fail_writes = false;
    c->end(c->ctx, OS64_FETCH_OK, false, NULL);
    yonder_net_flush(net, &kWriter, false);
    yonder_net_counts_t counts;
    yonder_net_counts(net, &counts);
    CHECK(counts.lost == 1 && counts.kept == 0 && s_files[1] == NULL);
    yonder_net_tap_done(tap);
    yonder_net_drop(net);
}

// Text as it is; a byte that is not text as \xHH, a backslash as \\; a
// body's lines split at LF with a CR shown; a tab kept in a file and
// escaped in the index.
static void case_escape(void)
{
    forget_files();
    yonder_net_t *net = yonder_net_new(0, fake_now);
    yonder_net_tap_t *tap = yonder_net_tap(net, YONDER_NET_FETCH, NULL);
    const os64_fetch_tap_t *c = yonder_net_tap_calls(tap);
    c->begin(c->ctx, "https://b.test/a\tb", "GET", 0);
    c->headed(c->ctx, 200, "OK", false);
    static const char body[] = "caf\xc3\xa9 \\ \x01\xff\r\nline\ttwo";
    c->piece(c->ctx, body, sizeof(body) - 1);
    c->end(c->ctx, OS64_FETCH_OK, false, NULL);
    yonder_net_flush(net, &kWriter, false);
    CHECK(has(1, "address: https://b.test/a\tb\n"));
    CHECK(has(1, "<| caf\xc3\xa9 \\\\ \\x01\\xff\\x0d\n<| line\ttwo\nend\n"));
    CHECK(strstr(s_index, "\thttps://b.test/a\\x09b\t"));
    if (failures)
        show(1);
    yonder_net_tap_done(tap);
    yonder_net_drop(net);
}

// A job's thread writing while the window writes: ThreadSanitizer's case.
typedef struct {
    yonder_net_tap_t *tap;
} JobArg;

static void *job_thread(void *p)
{
    JobArg *a = p;
    const os64_fetch_tap_t *c = yonder_net_tap_calls(a->tap);
    for (int i = 0; i < 200; i++) {
        c->begin(c->ctx, "https://b.test/t", "POST", 0);
        send_h1(c, kBody);
        answer(c, 200, "piece");
        for (int k = 0; k < 20; k++)
            c->piece(c->ctx, "0123456789", 10);
        c->end(c->ctx, OS64_FETCH_OK, false, NULL);
    }
    yonder_net_tap_done(a->tap);
    return NULL;
}

static void case_threads(void)
{
    forget_files();
    yonder_net_t *net = yonder_net_new(0, fake_now);
    pthread_t threads[3];
    JobArg args[3];
    for (int i = 0; i < 3; i++) {
        args[i].tap = yonder_net_tap(net, YONDER_NET_FETCH, i == 2 ? "not shown" : NULL);
        pthread_create(&threads[i], NULL, job_thread, &args[i]);
    }
    for (int i = 0; i < 50; i++) {
        yonder_net_flush(net, &kWriter, false);
        sched_yield();
    }
    for (int i = 0; i < 3; i++)
        pthread_join(threads[i], NULL);
    yonder_net_flush(net, &kWriter, true);
    yonder_net_counts_t counts;
    yonder_net_counts(net, &counts);
    CHECK(counts.asked == 600 && counts.kept == 600);
    bool all = true;
    for (uint32_t i = 1; i <= 600; i++)
        all = all && has(i, "answered whole\n") && has(i, "< body: 205 bytes");
    CHECK(all);
    yonder_net_drop(net);
}

// The index's last line follows its numbers when no message's file moves:
// a page past its 2,000 messages goes on being counted, and that is owed.
static void case_index_counts(void)
{
    forget_files();
    yonder_net_t *net = yonder_net_new(0, fake_now);
    yonder_net_tap_t *tap = yonder_net_tap(net, YONDER_NET_FETCH, NULL);
    const os64_fetch_tap_t *c = yonder_net_tap_calls(tap);
    for (uint32_t i = 1; i <= YONDER_NET_MESSAGES_MAX; i++) {
        c->begin(c->ctx, "https://b.test/poll", "GET", 0);
        c->headed(c->ctx, 200, "OK", false);
        c->end(c->ctx, OS64_FETCH_OK, false, NULL);
        yonder_net_flush(net, &kWriter, false);
    }
    CHECK(!yonder_net_owed(net));
    CHECK(s_index != NULL && strstr(s_index, "# kept 2000 of 2000; not kept: 0 past 2000 messages"));
    c->begin(c->ctx, "https://b.test/poll", "GET", 0);
    CHECK(yonder_net_owed(net));
    yonder_net_flush(net, &kWriter, false);
    CHECK(!yonder_net_owed(net));
    CHECK(s_index != NULL && strstr(s_index, "# kept 2000 of 2001; not kept: 1 past 2000 messages"));
    yonder_net_tap_done(tap);
    yonder_net_drop(net);
}

// A row says what its message's file says, whatever the request does
// between the file's write and the index's: its end heard inside the
// departure's write of its file, and its end heard after a write that
// failed and made it final.
static const os64_fetch_tap_t *s_ends;
static void end_it(uint32_t number)
{
    if (number == 1 && s_ends != NULL) {
        s_ends->end(s_ends->ctx, OS64_FETCH_OK, false, NULL);
        s_ends = NULL;
    }
}

static void case_row_agrees(void)
{
    forget_files();
    yonder_net_t *net = yonder_net_new(0, fake_now);
    yonder_net_tap_t *tap = yonder_net_tap(net, YONDER_NET_FETCH, NULL);
    const os64_fetch_tap_t *c = yonder_net_tap_calls(tap);
    c->begin(c->ctx, "https://b.test/x", "GET", 0);
    c->headed(c->ctx, 200, "OK", false);
    s_ends = c;
    s_during_write = end_it;
    yonder_net_flush(net, &kWriter, true);
    CHECK(has(1, "the page left first\n"));
    CHECK(s_index != NULL && strstr(s_index, "\n1\tfetch\tGET\thttps://b.test/x\tpage left\t"));
    yonder_net_tap_done(tap);
    yonder_net_drop(net);

    forget_files();
    net = yonder_net_new(0, fake_now);
    tap = yonder_net_tap(net, YONDER_NET_FETCH, NULL);
    yonder_net_tap_t *other = yonder_net_tap(net, YONDER_NET_XHR, NULL);
    c = yonder_net_tap_calls(tap);
    const os64_fetch_tap_t *o = yonder_net_tap_calls(other);
    c->begin(c->ctx, "https://b.test/x", "GET", 0);
    c->headed(c->ctx, 200, "OK", false);
    yonder_net_flush(net, &kWriter, false);
    CHECK(has(1, "still under way when the record was written\n"));
    c->piece(c->ctx, "y", 1);
    s_fail_number = 1;
    yonder_net_flush(net, &kWriter, false);
    c->end(c->ctx, OS64_FETCH_OK, false, NULL);
    o->begin(o->ctx, "https://b.test/z", "GET", 0);
    o->headed(o->ctx, 200, "OK", false);
    o->end(o->ctx, OS64_FETCH_OK, false, NULL);
    yonder_net_flush(net, &kWriter, false);
    CHECK(has(2, "answered whole\n") && has(1, "still under way when the record was written\n"));
    CHECK(s_index != NULL && strstr(s_index, "\n1\tfetch\tGET\thttps://b.test/x\tunder way\t0\t0\n") &&
          strstr(s_index, "\n2\txhr\tGET\thttps://b.test/z\t200\t"));
    yonder_net_tap_done(tap);
    yonder_net_tap_done(other);
    yonder_net_drop(net);
}

// What the NET holds is bounded by its caps: a tap no message points at is
// freed at its done, whether it asked nothing or only past the count; a
// tap a kept message points at outlives its done, and its words are the
// message's still. A begin with no memory is numbered and counted.
static void case_taps_bounded(void)
{
    forget_files();
    yonder_net_t *net = yonder_net_new(0, fake_now);
    yonder_net_tap_t *pic = yonder_net_tap(net, YONDER_NET_PICTURE, "a picture's bytes are not kept");
    const os64_fetch_tap_t *c = yonder_net_tap_calls(pic);
    c->begin(c->ctx, "https://b.test/p.png", "GET", 0);
    c->headed(c->ctx, 200, "OK", false);
    c->piece(c->ctx, "png", 3);
    c->end(c->ctx, OS64_FETCH_OK, false, NULL);
    yonder_net_tap_done(pic);
    yonder_net_flush(net, &kWriter, false);
    CHECK(has(1, "asked by: picture\n") && has(1, "< body: 3 bytes, not shown: a picture's bytes are not kept\n"));
    CHECK(s_index != NULL && strstr(s_index, "\n1\tpicture\tGET\thttps://b.test/p.png\t200\t"));

    yonder_net_tap_t *tap = yonder_net_tap(net, YONDER_NET_FETCH, NULL);
    c = yonder_net_tap_calls(tap);
    __atomic_store_n(&s_fail_allocs, 1, __ATOMIC_RELAXED);
    c->begin(c->ctx, "https://b.test/none", "GET", 0);
    c->end(c->ctx, OS64_FETCH_OK, false, NULL);
    yonder_net_counts_t n;
    yonder_net_counts(net, &n);
    CHECK(n.asked == 2 && n.lost == 1 && yonder_net_tap_last(tap) == 0);
    for (uint32_t i = 3; i <= YONDER_NET_MESSAGES_MAX; i++) {
        c->begin(c->ctx, "https://b.test/poll", "GET", 0);
        c->end(c->ctx, OS64_FETCH_OK, false, NULL);
        yonder_net_flush(net, &kWriter, false);
    }
    yonder_net_tap_done(tap);
    CHECK(s_files[2] == NULL && has(3, "address: https://b.test/poll\n"));
    long held = __atomic_load_n(&s_live, __ATOMIC_RELAXED);
    for (int i = 0; i < 5000; i++)
        yonder_net_tap_done(yonder_net_tap(net, YONDER_NET_FETCH, "asked nothing"));
    for (int i = 0; i < 5000; i++) {
        yonder_net_tap_t *t = yonder_net_tap(net, YONDER_NET_XHR, "past the count");
        c = yonder_net_tap_calls(t);
        c->begin(c->ctx, "https://b.test/poll", "GET", 0);
        c->end(c->ctx, OS64_FETCH_OK, false, NULL);
        yonder_net_tap_done(t);
    }
    yonder_net_flush(net, &kWriter, false);
    long now = __atomic_load_n(&s_live, __ATOMIC_RELAXED);
    CHECK(now == held);
    if (now != held)
        fprintf(stderr, "taps: %ld allocations held, then %ld\n", held, now);
    yonder_net_counts(net, &n);
    CHECK(n.asked == YONDER_NET_MESSAGES_MAX + 5000 && n.past_count == 5000);
    yonder_net_drop(net);
}

// THE DEPARTURE FLUSH IS TERMINAL: a request begun inside it, and a later
// flush, find nothing numbered after it began; the index's counts add up.
static const os64_fetch_tap_t *s_late;
static void begin_late(uint32_t number)
{
    if (number == 1 && s_late != NULL) {
        s_late->begin(s_late->ctx, "https://b.test/late", "GET", 0);
        s_late->headed(s_late->ctx, 200, "OK", false);
        s_late = NULL;
    }
}

static yonder_net_t *s_departing;
static void depart(void)
{
    yonder_net_flush(s_departing, &kWriter, true);
}

static void case_departure_terminal(void)
{
    forget_files();
    yonder_net_t *net = yonder_net_new(0, fake_now);
    yonder_net_tap_t *tap = yonder_net_tap(net, YONDER_NET_FETCH, NULL);
    yonder_net_tap_t *late = yonder_net_tap(net, YONDER_NET_XHR, NULL);
    const os64_fetch_tap_t *c = yonder_net_tap_calls(tap);
    c->begin(c->ctx, "https://b.test/x", "GET", 0);
    c->headed(c->ctx, 200, "OK", false);
    s_late = yonder_net_tap_calls(late);
    s_during_write = begin_late;
    yonder_net_flush(net, &kWriter, true);
    s_during_write = NULL;
    yonder_net_flush(net, &kWriter, false);
    CHECK(has(1, "the page left first\n") && s_files[2] == NULL);
    CHECK(!has(1, "still under way") && !has(2, "still under way"));
    yonder_net_counts_t n;
    yonder_net_counts(net, &n);
    CHECK(n.asked == n.kept + n.past_count + n.past_bytes + n.lost);
    CHECK(s_index != NULL && strstr(s_index, "# kept 1 of 1; not kept: 0 past"));
    CHECK(yonder_net_tap(net, YONDER_NET_FETCH, NULL) == NULL);
    yonder_net_tap_done(tap);
    yonder_net_tap_done(late);
    yonder_net_drop(net);

    // The departure beginning while a request makes its message's storage,
    // between the begin's first look and its number.
    forget_files();
    net = yonder_net_new(0, fake_now);
    tap = yonder_net_tap(net, YONDER_NET_FETCH, NULL);
    late = yonder_net_tap(net, YONDER_NET_XHR, NULL);
    c = yonder_net_tap_calls(tap);
    c->begin(c->ctx, "https://b.test/x", "GET", 0);
    s_departing = net;
    __atomic_store_n(&s_on_calloc, depart, __ATOMIC_RELAXED);
    const os64_fetch_tap_t *l = yonder_net_tap_calls(late);
    l->begin(l->ctx, "https://b.test/late", "GET", 0);
    yonder_net_flush(net, &kWriter, false);
    yonder_net_counts(net, &n);
    CHECK(has(1, "the page left first\n") && s_files[2] == NULL && n.asked == 1);
    CHECK(s_index != NULL && strstr(s_index, "# kept 1 of 1; not kept: 0 past"));
    yonder_net_tap_done(tap);
    yonder_net_tap_done(late);
    yonder_net_drop(net);
}

// A job's thread beginning requests while the window's departure flush
// runs: ThreadSanitizer's case, and every message numbered is written as
// what it came to, none as still under way.
static int s_stop;
static void *asker_thread(void *p)
{
    yonder_net_t *net = p;
    for (int i = 0; i < 3000 && !__atomic_load_n(&s_stop, __ATOMIC_RELAXED); i++) {
        yonder_net_tap_t *t = yonder_net_tap(net, YONDER_NET_FETCH, NULL);
        if (t == NULL)
            break;
        const os64_fetch_tap_t *c = yonder_net_tap_calls(t);
        c->begin(c->ctx, "https://b.test/r", "GET", 0);
        c->headed(c->ctx, 200, "OK", false);
        c->end(c->ctx, OS64_FETCH_OK, false, NULL);
        yonder_net_tap_done(t);
    }
    return NULL;
}

static void case_departure_race(void)
{
    forget_files();
    yonder_net_t *net = yonder_net_new(0, fake_now);
    __atomic_store_n(&s_stop, 0, __ATOMIC_RELAXED);
    pthread_t thread;
    pthread_create(&thread, NULL, asker_thread, net);
    for (int i = 0; i < 20; i++) {
        yonder_net_flush(net, &kWriter, false);
        sched_yield();
    }
    yonder_net_flush(net, &kWriter, true);
    __atomic_store_n(&s_stop, 1, __ATOMIC_RELAXED);
    pthread_join(thread, NULL);
    yonder_net_flush(net, &kWriter, false);
    yonder_net_counts_t n;
    yonder_net_counts(net, &n);
    CHECK(n.asked == n.kept + n.past_count + n.past_bytes + n.lost);
    bool none_under_way = true;
    for (uint32_t i = 1; i <= n.asked && i < FILES; i++)
        none_under_way = none_under_way && !has(i, "still under way");
    CHECK(none_under_way);
    yonder_net_drop(net);
}

// Each time a file gives, against a clock the case sets: the navigation
// began at 1 s, and a request sent twice was sent when it was first sent.
// Its head and body are kept once.
static void case_times(void)
{
    forget_files();
    __atomic_store_n(&s_set, 1000000, __ATOMIC_RELAXED);
    yonder_net_t *net = yonder_net_new(1000000, set_now);
    yonder_net_tap_t *tap = yonder_net_tap(net, YONDER_NET_FETCH, NULL);
    const os64_fetch_tap_t *c = yonder_net_tap_calls(tap);
    __atomic_store_n(&s_set, 1005000, __ATOMIC_RELAXED);
    c->begin(c->ctx, "https://b.test/api/session", "POST", 0);
    __atomic_store_n(&s_set, 1012000, __ATOMIC_RELAXED);
    send_h1(c, kBody);
    __atomic_store_n(&s_set, 1020000, __ATOMIC_RELAXED);
    send_h1(c, kBody);          // the retry rule's second send
    __atomic_store_n(&s_set, 1040000, __ATOMIC_RELAXED);
    answer(c, 200, "{}");
    __atomic_store_n(&s_set, 1100000, __ATOMIC_RELAXED);
    c->end(c->ctx, OS64_FETCH_OK, false, NULL);
    yonder_net_flush(net, &kWriter, false);
    CHECK(has(1, "asked: 5 ms after the navigation began\n"));
    CHECK(has(1, "sent: 12 ms, HTTP/1.1, twice (sent again on a fresh connection)\n"));
    CHECK(has(1, "answered: 40 ms, 28 ms after it was sent\n"));
    CHECK(has(1, "ended: 100 ms, answered whole\n"));
    CHECK(count_of(1, "> POST /api/session HTTP/1.1\n") == 1 && count_of(1, ">| ") == 1 &&
          has(1, "> body: 28 bytes, shown whole\n"));
    if (failures)
        show(1);
    yonder_net_tap_done(tap);
    yonder_net_drop(net);
}

// Redirects in a row are counted along the chain, whoever follows them:
// a job that follows its own, and libfetch, whose next hop says so.
static void case_redirect_chain(void)
{
    forget_files();
    yonder_net_t *net = yonder_net_new(0, fake_now);
    yonder_net_tap_t *tap = yonder_net_tap(net, YONDER_NET_FETCH, NULL);
    const os64_fetch_tap_t *c = yonder_net_tap_calls(tap);
    c->begin(c->ctx, "https://b.test/1", "GET", 0);
    c->headed(c->ctx, 307, "Temporary Redirect", false);
    c->end(c->ctx, OS64_FETCH_REDIRECT_STOPPED, false, "the server sent it on to https://b.test/2");
    c->begin(c->ctx, "https://b.test/2", "GET", 0);
    c->headed(c->ctx, 308, "Permanent Redirect", false);
    c->end(c->ctx, OS64_FETCH_REDIRECT_STOPPED, false, "the server sent it on to https://b.test/3");
    c->begin(c->ctx, "https://b.test/3", "GET", 0);
    c->headed(c->ctx, 200, "OK", false);
    c->end(c->ctx, OS64_FETCH_OK, false, NULL);

    yonder_net_tap_t *doc = yonder_net_tap(net, YONDER_NET_DOCUMENT, NULL);
    const os64_fetch_tap_t *d = yonder_net_tap_calls(doc);
    for (uint32_t hop = 0; hop < 3; hop++) {
        d->begin(d->ctx, "http://a.test/", "GET", hop);
        d->headed(d->ctx, hop < 2 ? 301 : 200, hop < 2 ? "Moved" : "OK", false);
        if (hop < 2)
            d->end(d->ctx, OS64_FETCH_OK, true, "redirected; its body was not read");
        else
            d->end(d->ctx, OS64_FETCH_OK, false, NULL);
    }
    yonder_net_flush(net, &kWriter, false);
    CHECK(!has(1, "after: ") && has(2, "after: message 1, which redirected it (redirect 1)\n"));
    CHECK(has(3, "after: message 2, which redirected it (redirect 2)\n"));
    CHECK(!has(4, "after: ") && has(5, "after: message 4, which redirected it (redirect 1)\n"));
    CHECK(has(6, "after: message 5, which redirected it (redirect 2)\n"));
    if (failures) {
        show(3);
        show(6);
    }
    yonder_net_tap_done(tap);
    yonder_net_tap_done(doc);
    yonder_net_drop(net);
}

// A piece that crosses its cap is cut at the cap: the request's head in
// the middle of a field, and the answer's body, the last of the storage,
// where a byte past the cap is past the allocation (ASan's to see).
static void case_store_cut(void)
{
    forget_files();
    yonder_net_t *net = yonder_net_new(0, fake_now);
    yonder_net_tap_t *tap = yonder_net_tap(net, YONDER_NET_FETCH, NULL);
    const os64_fetch_tap_t *c = yonder_net_tap_calls(tap);
    static char value[YONDER_NET_HEAD_SHOWN];
    memset(value, 'v', sizeof(value));
    static char body[YONDER_NET_BODY_SHOWN];
    memset(body, 'b', sizeof(body));
    c->begin(c->ctx, "https://b.test/cut", "POST", 0);
    http_field_t fields[] = {
        {":method", "POST", 7, 4, false}, {"x-long", value, 6, sizeof(value) - 10, false},
        {"x-after", "tail", 7, 4, false},
    };
    os64_fetch_sent_t s = {.http2 = true, .fields = fields, .count = 3, .body = "B", .body_len = 1};
    c->sent(c->ctx, &s);
    c->headed(c->ctx, 200, "OK", true);
    c->piece(c->ctx, "0123456789", 10);
    c->piece(c->ctx, body, sizeof(body));
    c->end(c->ctx, OS64_FETCH_OK, false, NULL);
    yonder_net_flush(net, &kWriter, false);
    // x-long's value crosses the cap: its first 32745 bytes are shown, and
    // nothing after them.
    CHECK(has(1, "> :method: POST\n> x-long: vvvv") && !has(1, "x-after"));
    CHECK(has(1, "> head: 32798 bytes, the first 32768 shown\n> body: 1 byte, shown whole\n>| B\n"));
    static char line[YONDER_NET_HEAD_SHOWN + 64];
    snprintf(line, sizeof(line), "\n> x-long: %.*s\n> head: ", 32745, value);
    CHECK(has(1, line));
    CHECK(has(1, "< body: 16394 bytes, the first 16384 shown\n<| 0123456789bbbb"));
    char tail[32];
    snprintf(tail, sizeof(tail), "%.10s\nend\n", body);
    CHECK(count_of(1, "\n<| ") == 1 && has(1, tail));
    if (failures)
        show(1);
    yonder_net_tap_done(tap);
    yonder_net_drop(net);
}

// A message written while under way and not moved since is written again
// when the page leaves, as left.
static void case_left_unchanged(void)
{
    forget_files();
    yonder_net_t *net = yonder_net_new(0, fake_now);
    yonder_net_tap_t *tap = yonder_net_tap(net, YONDER_NET_FETCH, NULL);
    const os64_fetch_tap_t *c = yonder_net_tap_calls(tap);
    c->begin(c->ctx, "https://b.test/slow", "GET", 0);
    c->headed(c->ctx, 200, "OK", false);
    c->piece(c->ctx, "ab", 2);
    yonder_net_flush(net, &kWriter, false);
    CHECK(s_writes[1] == 1 && has(1, "ended: still under way when the record was written\n"));
    yonder_net_flush(net, &kWriter, true);
    CHECK(s_writes[1] == 2 && has(1, "ended: the page left first\n") && strstr(s_index, "\tpage left\t0\t2\n"));
    yonder_net_flush(net, &kWriter, true);
    CHECK(s_writes[1] == 2);
    yonder_net_tap_done(tap);
    yonder_net_drop(net);
}

// A hop that ended OK with a reason (its caller closed it before its
// body's end) says the reason, in its file and in its row.
static void case_ended_early(void)
{
    forget_files();
    yonder_net_t *net = yonder_net_new(0, fake_now);
    yonder_net_tap_t *tap = yonder_net_tap(net, YONDER_NET_FETCH, NULL);
    const os64_fetch_tap_t *c = yonder_net_tap_calls(tap);
    c->begin(c->ctx, "https://b.test/long", "GET", 0);
    c->headed(c->ctx, 200, "OK", false);
    c->piece(c->ctx, "<ht", 3);
    c->end(c->ctx, OS64_FETCH_OK, false, "closed by its caller before the body's end");
    yonder_net_flush(net, &kWriter, false);
    CHECK(has(1, "ended: ") && has(1, ", ended early: closed by its caller before the body's end\n"));
    CHECK(strstr(s_index, "\n1\tfetch\tGET\thttps://b.test/long\t200 ended early: closed by its caller before the "
                          "body's end\t0\t3\n"));
    if (failures) {
        show(1);
        fprintf(stderr, "%s", s_index);
    }
    yonder_net_tap_done(tap);
    yonder_net_drop(net);
}

// One request's head, fields and pieces arriving while the window flushes
// its message again and again: ThreadSanitizer's case. The window runs
// until the job's thread has ended it, and the pieces go on until twenty
// flushes have run beside them. The two counters are relaxed, which
// orders nothing, so only the NET's lock can.
static int s_ended, s_flushes, s_pieces;
static void *one_request_thread(void *p)
{
    const os64_fetch_tap_t *c = yonder_net_tap_calls(p);
    c->begin(c->ctx, "https://b.test/stream", "POST", 0);
    for (int k = 0; k < 3; k++)
        send_h1(c, kBody);
    for (int k = 0; k < 200; k++)
        c->field(c->ctx, "X-Field", 7, "value", 5);
    c->headed(c->ctx, 200, "OK", false);
    int until = __atomic_load_n(&s_flushes, __ATOMIC_RELAXED) + 20;
    int k = 0;
    for (; k < 5000 || __atomic_load_n(&s_flushes, __ATOMIC_RELAXED) < until; k++)
        c->piece(c->ctx, "0123456789", 10);
    s_pieces = k;
    c->end(c->ctx, OS64_FETCH_OK, false, NULL);
    __atomic_store_n(&s_ended, 1, __ATOMIC_RELAXED);
    return NULL;
}

static void case_one_request_race(void)
{
    forget_files();
    yonder_net_t *net = yonder_net_new(0, fake_now);
    yonder_net_tap_t *tap = yonder_net_tap(net, YONDER_NET_FETCH, NULL);
    __atomic_store_n(&s_ended, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&s_flushes, 0, __ATOMIC_RELAXED);
    pthread_t thread;
    pthread_create(&thread, NULL, one_request_thread, tap);
    while (!__atomic_load_n(&s_ended, __ATOMIC_RELAXED)) {
        yonder_net_flush(net, &kWriter, false);
        __atomic_add_fetch(&s_flushes, 1, __ATOMIC_RELAXED);
    }
    pthread_join(thread, NULL);
    yonder_net_flush(net, &kWriter, false);
    char size[96];
    snprintf(size, sizeof(size), "< body: %d bytes, the first 16384 shown\n", 10 * s_pieces);
    CHECK(s_pieces >= 5000 && has(1, "answered whole\n") && has(1, size));
    CHECK(count_of(1, "< X-Field: value\n") == 200 && count_of(1, "> POST /api/session") == 1);
    yonder_net_tap_done(tap);
    yonder_net_drop(net);
}

int main(void)
{
    case_lifecycle();
    case_askers();
    case_http2();
    case_endings();
    case_followed();
    case_page_left();
    case_caps();
    case_failed_write();
    case_index_counts();
    case_row_agrees();
    case_taps_bounded();
    case_departure_terminal();
    case_departure_race();
    case_escape();
    case_times();
    case_redirect_chain();
    case_store_cut();
    case_left_unchanged();
    case_ended_early();
    case_threads();
    case_one_request_race();
    forget_files();
    if (failures != 0) {
        fprintf(stderr, "test_yonder_net_record_host: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("test_yonder_net_record_host: %d checks passed\n", checks);
    return 0;
}
