// test_yonder_fetch_job_host.c — yonder's fetch job (yonder/fetch_job.c) on
// the host, under the sanitizers, against libfetch's contract faked
// (tools/test_fetch_fake.inc) with the real origin.c and the real cookie jar:
// a case per rule the job applies in order, asserting WHICH requests went
// out (the preflight or none, the Origin, the cookies) and what the page is
// handed back, then every allocation failed in turn.

#define _DEFAULT_SOURCE

#include <pthread.h>
#include <sched.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "fetch_job.h"
#include "fetch_pipe.h"
#include "net_record.h"
#include "os64/date.h"
#include "os64/mem.h"
#include "os64/str.h"

// ── The heap, the clocks, the console ───────────────────────────────────

// fail_at: the allocation that fails first; with fail_once, the only one.
// The counts are atomic: the streamed cases run a job on a thread of its
// own beside the pipe's reader.
static size_t allocations, fail_at, live;
static bool fail_once;

static bool allocation_fails(void)
{
    size_t n = __atomic_add_fetch(&allocations, 1, __ATOMIC_RELAXED);
    return fail_at != 0 && (fail_once ? n == fail_at : n >= fail_at);
}

void *os64_malloc(size_t size)
{
    if (allocation_fails())
        return NULL;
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

void *os64_realloc(void *ptr, size_t size)
{
    if (allocation_fails())
        return NULL;
    void *at = realloc(ptr, size != 0 ? size : 1);
    if (at != NULL && ptr == NULL)
        __atomic_add_fetch(&live, 1, __ATOMIC_RELAXED);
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

// A pipe's writer waiting for room (fetch_pipe.h), counted.
static unsigned sleeps;
int64_t os64_sleep(uint64_t ms)
{
    __atomic_add_fetch(&sleeps, 1, __ATOMIC_RELAXED);
    usleep((useconds_t)(ms * 1000));
    return 0;
}

// libos64's file calls (os64_write among them) over POSIX, for libway's
// cache against a real temporary directory (http_cache_cases).
#include "test_os64_files.inc"

// The wall clock, which a case moves to make a kept reply stale.
static int64_t s_epoch = 1792600000;
int64_t os64_time(os64_time_t *t)
{
    memset(t, 0, sizeof(*t));
    t->epoch = s_epoch;
    return 0;
}

static uint64_t clock_ms = 1000;
uint64_t yonder_now_ms(void)
{
    return clock_ms;
}

// The microsecond clock the job times itself by: each read a step on, so
// a fetch that read it at its start and its end took exactly one step.
static int64_t clock_us = 5000000;
#define CLOCK_US_STEP 1500
int64_t os64_micros(void)
{
    return clock_us += CLOCK_US_STEP;
}

#include "test_fetch_fake.inc"

static int checks, failures;

static void expect(const char *name, bool ok, const char *detail)
{
    checks++;
    if (!ok) {
        failures++;
        fprintf(stderr, "FAIL %s%s%s\n", name, detail != NULL ? ": " : "", detail != NULL ? detail : "");
    }
}

static void expect_text(const char *name, const char *got, const char *want)
{
    if (got == NULL)
        got = "(null)";
    char detail[1200];
    snprintf(detail, sizeof(detail), "got \"%s\", want \"%s\"", got, want);
    expect(name, strcmp(got, want) == 0, detail);
}

// ── A request ───────────────────────────────────────────────────────────

static way_jar_t *jar;
static way_preflight_t *cache;
// The browser's HTTP cache, NULL but in the cases that open one.
static way_cache_t *http_cache;
static bool cancel_now;

static bool cancel_cb(void *ctx)
{
    (void)ctx;
    return cancel_now;
}

typedef struct {
    const char *page, *url, *method, *headers, *body;
    way_mode_t mode;
    way_credentials_t credentials;
    way_redirect_t redirect;
    way_policy_t policy;
    bool flag;
    uint64_t max_body;
    const way_identity_t *identity;     // the agent's preset lines, NULL for none
    way_cache_mode_t cache_mode;        // how the request uses http_cache
    bool module;                        // a module script's fetch
    bool script;                        // any module's: the request is for a script
    bool classic;                       // a classic script's CORS request
    bool beacon;                        // navigator.sendBeacon's
    bool worker;                        // a worker's script asks (the job's token)
    bool style;                         // native stylesheet response, never script delivery
    bool media;                         // a media element's, a <video>'s with `video`
    bool video, range_whole;
    yonder_net_tap_t *tap;              // the record's tap, the job's to let go; NULL for none
} Ask;

static yonder_fetch_job_t *job_of(const Ask *a)
{
    yonder_fetch_job_t *j = os64_calloc(1, sizeof(*j));
    if (j == NULL) {
        yonder_net_tap_done(a->tap);
        return NULL;
    }
    j->kind = YONDER_JOB_FETCH;
    j->tap = a->tap;
    j->agent = "yonder-test";
    j->identity = a->identity;
    j->url = os64_malloc(strlen(a->url) + 1);
    const char *h = a->headers != NULL ? a->headers : "";
    j->headers = os64_malloc(strlen(h) + 1);
    if (j->url == NULL || j->headers == NULL) {
        yonder_fetch_release(j, NULL);
        return NULL;
    }
    strcpy(j->url, a->url);
    strcpy(j->headers, h);
    j->headers_len = strlen(h);
    if (a->body != NULL) {
        j->body = os64_malloc(strlen(a->body) + 1);
        if (j->body == NULL) {
            yonder_fetch_release(j, NULL);
            return NULL;
        }
        memcpy(j->body, a->body, strlen(a->body));
        j->body_len = strlen(a->body);
    }
    way_origin_of(a->page, 77, &j->request.origin);
    j->request.mode = a->mode;
    j->request.credentials = a->credentials;
    j->request.redirect = a->redirect;
    j->request.policy = a->policy;
    j->request.preflight_flag = a->flag;
    snprintf(j->request.method, sizeof(j->request.method), "%s", a->method != NULL ? a->method : "GET");
    way_method_normalize(j->request.method);
    snprintf(j->referrer, sizeof(j->referrer), "%s", a->page);
    j->max_body = a->max_body;
    j->jar = jar;
    j->preflight = cache;
    j->cache = http_cache;
    j->cache_mode = a->cache_mode;
    j->module = a->module;
    j->script = a->script;
    j->classic = a->classic;
    j->beacon = a->beacon;
    j->video = a->video;
    j->range_whole = a->range_whole;
    j->worker = a->worker ? 5 : 0;
    return j;
}

// The job run, as the pool would; the job is released, the product kept.
static yonder_fetched_t *run(const Ask *a)
{
    yonder_fetch_job_t *j = job_of(a);
    if (j == NULL)
        return NULL;
    void *out = NULL;
    if (a->style)
        yonder_fetch_style_run(j, cancel_cb, NULL, &out);
    else if (a->media)
        yonder_fetch_media_run(j, cancel_cb, NULL, &out);
    else
        yonder_fetch_run(j, cancel_cb, NULL, &out);
    yonder_fetch_release(j, NULL);
    return out;
}

static void fresh(void)
{
    fake_fetch_reset();
    way_jar_free(jar);
    way_preflight_free(cache);
    jar = way_jar_new();
    cache = way_preflight_new();
    cancel_now = false;
    clock_ms = 1000;
}

static void seed_cookie(const char *url, const char *cookie)
{
    os64_url_t u;
    os64_url_parse(url, &u);
    way_jar_hear(jar, &u, strncmp(url, "https", 5) == 0, cookie, strlen(cookie), 1792600000);
}

static const char *cookies_for(const char *url)
{
    static char out[512];
    os64_url_t u;
    os64_url_parse(url, &u);
    out[0] = '\0';
    way_jar_cookies(jar, &u, strncmp(url, "https", 5) == 0, 1792600000, out, sizeof(out), NULL);
    return out;
}

static const char *field(int i, const char *name)
{
    static char out[2048];
    return fake_field(i, name, out, sizeof(out));
}

static bool has_line(const yonder_fetched_t *g, const char *line)
{
    return g->headers != NULL && strstr(g->headers, line) != NULL;
}

// ── The cases ───────────────────────────────────────────────────────────

static void same_origin(void)
{
    fresh();
    seed_cookie("https://a.test/", "sid=1");
    fake_answer(NULL, "https://a.test/api", 200, "Content-Type: text/plain\r\nX-Mine: 1\r\nSet-Cookie: next=2\r\n",
                "hello");
    yonder_fetched_t *g = run(&(Ask){"https://a.test/page", "https://a.test/api#frag"});
    expect("basic: ok", g != NULL && g->ok && g->type == WAY_TYPE_BASIC && g->status == 200, g ? g->why : NULL);
    expect("basic: one request, no preflight", nfake_requests == 1 && !strcmp(fake_requests[0].method, "GET"), NULL);
    expect_text("basic: a GET carries no Origin", field(0, "Origin"), "");
    expect_text("basic: same-origin credentials send the cookie", field(0, "Cookie"), "sid=1");
    expect_text("basic: the Referer is the page", field(0, "Referer"), "https://a.test/page");
    expect_text("basic: Accept defaults to */*", fake_requests[0].accept, "*/*");
    expect("basic: Set-Cookie heard", strstr(cookies_for("https://a.test/"), "next=2") != NULL, NULL);
    expect("basic: every header but Set-Cookie", has_line(g, "X-Mine: 1\r\n") && !has_line(g, "Set-Cookie"), g->headers);
    expect("basic: the body", g->has_body && g->body_len == 5 && !memcmp(g->body, "hello", 5), NULL);
    expect_text("basic: the URL without its fragment", g->url, "https://a.test/api");
    expect("basic: not redirected", !g->redirected && g->hops == 0, NULL);
    expect("basic: timed from the job's start to its answer", g->elapsed_us == CLOCK_US_STEP, NULL);
    yonder_fetched_free(g);

    fresh();
    fake_answer(NULL, "https://a.test/api", 200, "", "x");
    g = run(&(Ask){"https://a.test/page", "https://a.test/api", "POST", "Content-Type: text/plain\r\n", "body"});
    expect_text("basic: a POST carries Origin", field(0, "Origin"), "https://a.test");
    expect("basic: the body went", fake_requests[0].body_len == 4 && !strcmp(fake_requests[0].body, "body"), NULL);
    expect_text("basic: Content-Type as a body header", fake_requests[0].body_headers, "Content-Type: text/plain\r\n");
    yonder_fetched_free(g);

    fresh();
    seed_cookie("https://a.test/", "sid=1");
    fake_answer(NULL, "https://a.test/api", 200, "Set-Cookie: no=1\r\n", "x");
    g = run(&(Ask){"https://a.test/page", "https://a.test/api", .credentials = WAY_CREDENTIALS_OMIT});
    expect_text("omit: no cookie", field(0, "Cookie"), "");
    expect("omit: Set-Cookie not heard", strstr(cookies_for("https://a.test/"), "no=1") == NULL, NULL);
    yonder_fetched_free(g);
}

static void cross_origin(void)
{
    fresh();
    seed_cookie("https://b.test/", "theirs=1");
    fake_answer(NULL, "https://b.test/api", 200, "Content-Type: text/plain\r\nX-Secret: 1\r\nSet-Cookie: heard=1\r\n", "data");
    yonder_fetched_t *g = run(&(Ask){"https://a.test/page", "https://b.test/api"});
    expect("cors: no ACAO is a network error", g != NULL && !g->ok && g->type == WAY_TYPE_ERROR, NULL);
    expect_text("cors: Origin sent", field(0, "Origin"), "https://a.test");
    expect_text("cors: same-origin credentials send no cookie across", field(0, "Cookie"), "");
    expect("cors: nor hear one", strstr(cookies_for("https://b.test/"), "heard=1") == NULL, NULL);
    expect("cors: the body was never read", fake_reads == 0, NULL);
    yonder_fetched_free(g);

    fresh();
    fake_answer(NULL, "https://b.test/api", 200,
                "Access-Control-Allow-Origin: *\r\nContent-Type: text/plain\r\nX-Secret: 1\r\nX-Shown: 2\r\n"
                "Access-Control-Expose-Headers: X-Shown\r\n", "data");
    g = run(&(Ask){"https://a.test/page", "https://b.test/api"});
    expect("cors: * reads", g != NULL && g->ok && g->type == WAY_TYPE_CORS, g ? g->why : NULL);
    expect("cors: safelisted and exposed only", has_line(g, "Content-Type: text/plain\r\n") &&
           has_line(g, "X-Shown: 2\r\n") && !has_line(g, "X-Secret"), g->headers);
    yonder_fetched_free(g);

    // include: cookies go, the answer must name the origin and say true.
    fresh();
    seed_cookie("https://b.test/", "theirs=1");
    fake_answer(NULL, "https://b.test/api", 200,
                "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Credentials: true\r\n"
                "Set-Cookie: fresh=1\r\n", "ok");
    g = run(&(Ask){"https://a.test/page", "https://b.test/api", .credentials = WAY_CREDENTIALS_INCLUDE});
    expect("include: ok", g != NULL && g->ok && g->type == WAY_TYPE_CORS, g ? g->why : NULL);
    expect_text("include: the cookie went", field(0, "Cookie"), "theirs=1");
    expect("include: the cookie was heard", strstr(cookies_for("https://b.test/"), "fresh=1") != NULL, NULL);
    yonder_fetched_free(g);

    // C: credentials included, the CORS check fails, and the cookie is in
    // the jar nevertheless (§ 4.7 hears before § 4.4 checks).
    fresh();
    fake_answer(NULL, "https://b.test/api", 200, "Access-Control-Allow-Origin: *\r\nSet-Cookie: kept=1\r\n", "no");
    g = run(&(Ask){"https://a.test/page", "https://b.test/api", .credentials = WAY_CREDENTIALS_INCLUDE});
    expect("C: * under include fails", g != NULL && !g->ok, NULL);
    expect("C: and the cookie was heard first", strstr(cookies_for("https://b.test/"), "kept=1") != NULL, NULL);
    yonder_fetched_free(g);
}

// A preflight granted on one hop, a redirect that taints the request, and a
// later hop whose preflight fails: the network error clears the FIRST
// hop's grant, cached under the request origin as it was then
// (https://a.test), though the request origin is "null" by the end.
static void preflight_cleared_across_a_taint(void)
{
    fresh();
    fake_answer("OPTIONS", "https://b.test/api", 204,
                "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Methods: PUT\r\n"
                "Access-Control-Max-Age: 600\r\n", NULL);
    fake_answer("PUT", "https://b.test/api", 307,
                "Location: https://c.test/x\r\nAccess-Control-Allow-Origin: https://a.test\r\n", NULL);
    fake_answer("OPTIONS", "https://c.test/x", 204, "X-No-Grant: 1\r\n", NULL);
    yonder_fetched_t *g = run(&(Ask){"https://a.test/page", "https://b.test/api", "PUT", NULL, "x"});
    expect("taint: the chain ends in a network error", g != NULL && !g->ok, g ? g->why : NULL);
    expect("taint: it went b's OPTIONS, b's PUT, c's OPTIONS", nfake_requests == 3 &&
           !strcmp(fake_requests[2].method, "OPTIONS") && !strcmp(fake_requests[2].url, "https://c.test/x"), NULL);
    expect_text("taint: c's preflight carried the tainted origin", field(2, "Origin"), "null");
    expect("taint: b's grant is cleared too", way_preflight_count(cache) == 0, NULL);
    yonder_fetched_free(g);
}

static void preflights(void)
{
    fresh();
    fake_answer("OPTIONS", "https://b.test/api", 204,
                "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Methods: PUT\r\n"
                "Access-Control-Allow-Headers: x-foo\r\nAccess-Control-Max-Age: 60\r\nSet-Cookie: pre=1\r\n", NULL);
    fake_answer("PUT", "https://b.test/api", 200, "Access-Control-Allow-Origin: https://a.test\r\n", "done");
    seed_cookie("https://b.test/", "theirs=1");
    Ask put = {"https://a.test/page", "https://b.test/api", "PUT", "X-Foo: 1\r\nContent-Type: application/json\r\n",
               "{}", .credentials = WAY_CREDENTIALS_INCLUDE};
    // include needs Allow-Credentials on the preflight too; not given here.
    yonder_fetched_t *g = run(&put);
    expect("preflight: include without Allow-Credentials fails", g != NULL && !g->ok, NULL);
    expect("preflight: and the PUT never went", nfake_requests == 1 && !strcmp(fake_requests[0].method, "OPTIONS"), NULL);
    yonder_fetched_free(g);

    fresh();
    fake_answer("OPTIONS", "https://b.test/api", 204,
                "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Methods: PUT\r\n"
                "Access-Control-Allow-Headers: x-foo, content-type\r\nAccess-Control-Max-Age: 60\r\nSet-Cookie: pre=1\r\n", NULL);
    fake_answer("PUT", "https://b.test/api", 200, "Access-Control-Allow-Origin: https://a.test\r\n", "done");
    seed_cookie("https://b.test/", "theirs=1");
    put.credentials = WAY_CREDENTIALS_SAME_ORIGIN;
    g = run(&put);
    expect("preflight: ok", g != NULL && g->ok, g ? g->why : NULL);
    expect("preflight: OPTIONS then PUT", nfake_requests == 2 && !strcmp(fake_requests[0].method, "OPTIONS") &&
           !strcmp(fake_requests[1].method, "PUT"), NULL);
    expect_text("preflight: Access-Control-Request-Method", field(0, "Access-Control-Request-Method"), "PUT");
    expect_text("preflight: Access-Control-Request-Headers", field(0, "Access-Control-Request-Headers"), "content-type,x-foo");
    expect_text("preflight: its Origin", field(0, "Origin"), "https://a.test");
    expect_text("preflight: no cookie", field(0, "Cookie"), "");
    expect_text("preflight: its Accept", fake_requests[0].accept, "*/*");
    expect("preflight: no body, no X-Foo", fake_requests[0].body_len == 0 && !strcmp(field(0, "X-Foo"), ""), NULL);
    expect("preflight: its Set-Cookie not heard", strstr(cookies_for("https://b.test/"), "pre=1") == NULL, NULL);
    expect_text("preflight: the PUT's Origin", field(1, "Origin"), "https://a.test");
    expect_text("preflight: the PUT's X-Foo", field(1, "X-Foo"), "1");
    yonder_fetched_free(g);
    // A second time, inside Max-Age: the cache answers.
    g = run(&put);
    expect("preflight: cached", g != NULL && g->ok && nfake_requests == 3 && !strcmp(fake_requests[2].method, "PUT"), NULL);
    yonder_fetched_free(g);
    // Past it: asked again.
    clock_ms += 60000;
    g = run(&put);
    expect("preflight: expired", g != NULL && g->ok && nfake_requests == 5 && !strcmp(fake_requests[3].method, "OPTIONS"), NULL);
    yonder_fetched_free(g);
    // The actual request failing its CORS check clears the grants.
    fake_answers[1].headers = "";
    g = run(&put);
    expect("preflight: a failed request", g != NULL && !g->ok, NULL);
    expect("preflight: clears the grants", way_preflight_count(cache) == 0, NULL);
    yonder_fetched_free(g);

    // A preflight answered with a redirect is not ok.
    fresh();
    fake_answer("OPTIONS", "https://b.test/api", 302, "Location: https://b.test/x\r\nAccess-Control-Allow-Origin: *\r\n"
                "Access-Control-Allow-Methods: PUT\r\n", NULL);
    put.headers = "";
    g = run(&put);
    expect("preflight: a redirect fails it", g != NULL && !g->ok && nfake_requests == 1, NULL);
    yonder_fetched_free(g);

    // XHR's upload listener: the flag preflights a simple GET.
    fresh();
    fake_answer("OPTIONS", "https://b.test/api", 200, "Access-Control-Allow-Origin: https://a.test\r\n", NULL);
    fake_answer("GET", "https://b.test/api", 200, "Access-Control-Allow-Origin: https://a.test\r\n", "x");
    g = run(&(Ask){"https://a.test/page", "https://b.test/api", .flag = true});
    expect("preflight: the flag", g != NULL && g->ok && nfake_requests == 2 && !strcmp(fake_requests[0].method, "OPTIONS"), g ? g->why : NULL);
    yonder_fetched_free(g);
}

// ── The network record: what the job's tap hears ────────────────────────

#define NET_FILES 8
static struct {
    uint32_t number;
    char text[24 * 1024];
} net_files[NET_FILES];
static int nnet_files;
static char net_index[8192];

static int64_t net_message(void *ctx, uint32_t number, const char *text, size_t len)
{
    (void)ctx;
    int at = 0;
    while (at < nnet_files && net_files[at].number != number)
        at++;
    if (at == NET_FILES)
        return -1;
    if (at == nnet_files)
        nnet_files++;
    net_files[at].number = number;
    snprintf(net_files[at].text, sizeof(net_files[at].text), "%.*s", (int)len, text);
    return 0;
}

static int64_t net_index_write(void *ctx, const char *text, size_t len)
{
    (void)ctx;
    snprintf(net_index, sizeof(net_index), "%.*s", (int)len, text);
    return 0;
}

static const char *net_file(uint32_t number)
{
    for (int i = 0; i < nnet_files; i++)
        if (net_files[i].number == number)
            return net_files[i].text;
    return "";
}

// The page cancels once the first piece is read.
static void net_cancel_after_first(size_t at)
{
    if (at > 0)
        cancel_now = true;
}

// A preflighted PUT is two messages, the preflight's first, marked for the
// request it was asked for; a redirected GET is a message a hop, each its
// own request and answer; a cancelled request is one message, cancelled.
static void net_record_messages(void)
{
    memset(net_files, 0, sizeof(net_files));
    nnet_files = 0;
    net_index[0] = '\0';
    yonder_net_t *net = yonder_net_new(os64_micros(), os64_micros);
    expect("net: made", net != NULL, NULL);
    if (net == NULL)
        return;

    fresh();
    fake_answer("OPTIONS", "https://b.test/api", 204,
                "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Methods: PUT\r\n"
                "Access-Control-Allow-Headers: content-type\r\n", NULL);
    fake_answer("PUT", "https://b.test/api", 200,
                "Access-Control-Allow-Origin: https://a.test\r\nSet-Cookie: sid=...\r\n", "{\"done\":1}");
    yonder_net_tap_t *put_tap = yonder_net_tap(net, YONDER_NET_FETCH, NULL);
    yonder_fetched_t *g = run(&(Ask){"https://a.test/page", "https://b.test/api", "PUT",
                                     "Content-Type: application/json\r\n", "{\"a\":1}", .tap = put_tap});
    expect("net: the PUT went", g != NULL && g->ok && nfake_requests == 2, g ? g->why : NULL);
    yonder_fetched_free(g);

    fresh();
    fake_answer(NULL, "https://a.test/r", 302, "Location: https://a.test/final\r\n", NULL);
    fake_answer(NULL, "https://a.test/final", 200, "Content-Type: text/plain\r\n", "end");
    g = run(&(Ask){"https://a.test/page", "https://a.test/r", .tap = yonder_net_tap(net, YONDER_NET_XHR, NULL)});
    expect("net: the redirect went", g != NULL && g->ok && g->redirected, g ? g->why : NULL);
    yonder_fetched_free(g);

    fresh();
    fake_answer(NULL, "https://a.test/gone", 200, "", "abcdefgh")->piece = 4;
    fake_read_hook = net_cancel_after_first;
    g = run(&(Ask){"https://a.test/page", "https://a.test/gone", .tap = yonder_net_tap(net, YONDER_NET_FETCH, NULL)});
    expect("net: the cancelled one failed", g != NULL && !g->ok, NULL);
    yonder_fetched_free(g);
    cancel_now = false;

    yonder_net_writer_t writer = {net_message, net_index_write, NULL};
    yonder_net_flush(net, &writer, true);
    yonder_net_counts_t counts;
    yonder_net_counts(net, &counts);
    expect("net: five messages asked and kept", counts.asked == 5 && counts.kept == 5, NULL);

    const char *pre = net_file(1), *put = net_file(2), *hop1 = net_file(3), *hop2 = net_file(4), *gone = net_file(5);
    expect("net: 1 is the preflight, for a fetch", strstr(pre, "asked by: preflight, for a fetch\n") != NULL, pre);
    expect("net: its OPTIONS", strstr(pre, "method: OPTIONS\n") != NULL, pre);
    expect("net: its Access-Control-Request-Method went",
           strstr(pre, "> Access-Control-Request-Method: PUT\n") != NULL, pre);
    expect("net: 2 is the PUT, after its preflight",
           strstr(put, "asked by: fetch\n") != NULL && strstr(put, "after: the preflight in message 1\n") != NULL, put);
    expect("net: its body went whole", strstr(put, ">| {\"a\":1}\n") != NULL, put);
    expect("net: its Set-Cookie came", strstr(put, "< Set-Cookie: sid=...\n") != NULL, put);
    expect("net: and its answer's body", strstr(put, "<| {\"done\":1}\n") != NULL, put);
    expect("net: 3 is the first hop, redirected", strstr(hop1, "asked by: xhr\n") != NULL &&
           strstr(hop1, "< status: 302") != NULL &&
           strstr(hop1, " ms, a redirect, handed back to its asker to follow or refuse\n") != NULL, hop1);
    expect("net: 4 is the hop it led to", strstr(hop2, "address: https://a.test/final\n") != NULL &&
           strstr(hop2, "after: message 3, which redirected it (redirect 1)\n") != NULL && strstr(hop2, "<| end\n") != NULL, hop2);
    expect("net: 5 was cancelled", strstr(gone, "cancelled") != NULL, gone);
    expect("net: the index rows", strstr(net_index, "1\tpreflight fetch\tOPTIONS\thttps://b.test/api\t") != NULL &&
           strstr(net_index, "\n# kept 5 of 5;") != NULL, net_index);
    yonder_net_drop(net);
}

static void redirects(void)
{
    // Same origin to another: the Authorization goes, tainting is cors, the
    // Origin is the page's (the hop came FROM the page's own origin).
    fresh();
    seed_cookie("https://a.test/", "sid=1");
    seed_cookie("https://b.test/", "theirs=1");
    fake_answer(NULL, "https://a.test/r", 302, "Location: https://b.test/final\r\n", NULL);
    fake_answer(NULL, "https://b.test/final", 200, "Access-Control-Allow-Origin: https://a.test\r\n", "end");
    yonder_fetched_t *g = run(&(Ask){"https://a.test/page", "https://a.test/r", "GET", "Authorization: token\r\n"});
    expect("redirect: ok", g != NULL && g->ok && g->type == WAY_TYPE_CORS && g->redirected && g->hops == 1, g ? g->why : NULL);
    expect_text("redirect: hop 1 had Authorization", field(0, "Authorization"), "token");
    expect_text("redirect: and the cookie", field(0, "Cookie"), "sid=1");
    expect_text("redirect: hop 2 lost Authorization", field(1, "Authorization"), "");
    expect_text("redirect: and sent no cookie", field(1, "Cookie"), "");
    expect_text("redirect: its Origin", field(1, "Origin"), "https://a.test");
    expect_text("redirect: the final URL", g->url, "https://b.test/final");
    yonder_fetched_free(g);

    // Another origin to a third: Origin: null, and the answer must allow null.
    fresh();
    fake_answer(NULL, "https://b.test/r", 302, "Location: https://c.test/final\r\nAccess-Control-Allow-Origin: *\r\n", NULL);
    fake_answer(NULL, "https://c.test/final", 200, "Access-Control-Allow-Origin: https://a.test\r\n", "end");
    g = run(&(Ask){"https://a.test/page", "https://b.test/r"});
    expect_text("redirect: tainted Origin", field(1, "Origin"), "null");
    expect("redirect: the page's origin no longer matches", g != NULL && !g->ok, NULL);
    yonder_fetched_free(g);
    fresh();
    fake_answer(NULL, "https://b.test/r", 302, "Location: https://b.test/final\r\n", NULL);
    fake_answer(NULL, "https://b.test/final", 200, "Access-Control-Allow-Origin: *\r\n", "end");
    g = run(&(Ask){"https://a.test/page", "https://b.test/r"});
    expect("redirect: a cross-origin redirect without ACAO fails", g != NULL && !g->ok && nfake_requests == 1, NULL);
    yonder_fetched_free(g);

    // 303 makes a GET of a POST, without its body or body headers.
    fresh();
    fake_answer(NULL, "https://a.test/form", 303, "Location: /done\r\n", NULL);
    fake_answer(NULL, "https://a.test/done", 200, "", "done");
    g = run(&(Ask){"https://a.test/page", "https://a.test/form", "POST", "Content-Type: text/plain\r\nX-Keep: 1\r\n", "data"});
    expect("303: ok", g != NULL && g->ok, g ? g->why : NULL);
    expect("303: a GET with no body", !strcmp(fake_requests[1].method, "GET") && fake_requests[1].body_len == 0 &&
           fake_requests[1].body_headers[0] == '\0' && !strcmp(field(1, "X-Keep"), "1"), NULL);
    yonder_fetched_free(g);
    // 307 replays it.
    fresh();
    fake_answer(NULL, "https://a.test/form", 307, "Location: /again\r\n", NULL);
    fake_answer(NULL, "https://a.test/again", 200, "", "done");
    g = run(&(Ask){"https://a.test/page", "https://a.test/form", "POST", "Content-Type: text/plain\r\n", "data"});
    expect("307: the POST again", g != NULL && g->ok && !strcmp(fake_requests[1].method, "POST") &&
           fake_requests[1].body_len == 4, NULL);
    yonder_fetched_free(g);

    // Modes.
    fresh();
    fake_answer(NULL, "https://a.test/r", 302, "Location: /x\r\n", "courtesy");
    g = run(&(Ask){"https://a.test/page", "https://a.test/r", .redirect = WAY_REDIRECT_ERROR});
    expect("redirect error", g != NULL && !g->ok && nfake_requests == 1, NULL);
    yonder_fetched_free(g);
    fresh();
    fake_answer(NULL, "https://a.test/r", 302, "Location: /x\r\nX-A: 1\r\n", "courtesy");
    g = run(&(Ask){"https://a.test/page", "https://a.test/r", .redirect = WAY_REDIRECT_MANUAL});
    expect("redirect manual: opaqueredirect", g != NULL && g->ok && g->type == WAY_TYPE_OPAQUEREDIRECT &&
           g->status == 0 && !g->has_body && (g->headers == NULL || g->headers_len == 0) && nfake_requests == 1, NULL);
    expect_text("redirect manual: keeps its URL", g->url, "https://a.test/r");
    yonder_fetched_free(g);

    // The limits.
    fresh();
    static char urls[22][64], locs[22][96];
    for (int i = 0; i <= 21; i++) {
        snprintf(urls[i], sizeof(urls[i]), "https://a.test/%d", i);
        snprintf(locs[i], sizeof(locs[i]), "Location: /%d\r\n", i + 1);
        fake_answer(NULL, urls[i], i == 20 ? 200 : 302, i == 20 ? "" : locs[i], "x");
    }
    g = run(&(Ask){"https://a.test/page", "https://a.test/0"});
    expect("20 redirects", g != NULL && g->ok && g->hops == 20, g ? g->why : NULL);
    yonder_fetched_free(g);
    fake_answers[20].status = 302;
    fake_answers[20].headers = locs[20];
    g = run(&(Ask){"https://a.test/page", "https://a.test/0"});
    expect("the 21st", g != NULL && !g->ok, NULL);
    yonder_fetched_free(g);
    fresh();
    fake_answer(NULL, "https://a.test/r", 302, "Location: http://a.test/plain\r\n", NULL);
    g = run(&(Ask){"http://a.test/page", "https://a.test/r", .mode = WAY_MODE_NO_CORS});
    expect("a downgrade is refused, even from an http page", g != NULL && !g->ok && nfake_requests == 1, NULL);
    yonder_fetched_free(g);
    fresh();
    fake_answer(NULL, "https://a.test/r", 301, "", "moved, nowhere");
    g = run(&(Ask){"https://a.test/page", "https://a.test/r"});
    expect("a redirect with no Location is final", g != NULL && g->ok && g->status == 301 && g->body_len == 14, NULL);
    yonder_fetched_free(g);
}

static void opaque_and_refusals(void)
{
    fresh();
    seed_cookie("https://b.test/", "theirs=1");
    fake_answer(NULL, "https://b.test/pixel", 200, "X-A: 1\r\nSet-Cookie: track=1\r\n", "secret");
    yonder_fetched_t *g = run(&(Ask){"https://a.test/page", "https://b.test/pixel", .mode = WAY_MODE_NO_CORS,
                                     .credentials = WAY_CREDENTIALS_INCLUDE});
    expect("opaque", g != NULL && g->ok && g->type == WAY_TYPE_OPAQUE && g->status == 0 && !g->has_body &&
           g->headers_len == 0 && g->url[0] == '\0' && !g->redirected, NULL);
    expect("opaque: the body never read", fake_reads == 0, NULL);
    expect_text("opaque: include sends the cookie", field(0, "Cookie"), "theirs=1");
    expect_text("opaque: a GET in no-cors has no Origin", field(0, "Origin"), "");
    yonder_fetched_free(g);

    fresh();
    g = run(&(Ask){"https://a.test/page", "http://b.test/api"});
    expect("mixed content", g != NULL && !g->ok && g->mixed && nfake_requests == 0, NULL);
    yonder_fetched_free(g);
    fresh();
    g = run(&(Ask){"https://a.test/page", "https://b.test:25/"});
    expect("a bad port", g != NULL && !g->ok && !g->mixed && nfake_requests == 0, NULL);
    yonder_fetched_free(g);
    fresh();
    g = run(&(Ask){"https://a.test/page", "https://b.test/", .mode = WAY_MODE_SAME_ORIGIN});
    expect("same-origin mode", g != NULL && !g->ok && nfake_requests == 0, NULL);
    yonder_fetched_free(g);
    fresh();
    g = run(&(Ask){"https://a.test/page", "file:///etc/passwd"});
    expect("file:", g != NULL && !g->ok && nfake_requests == 0, NULL);
    yonder_fetched_free(g);
    fresh();
    cancel_now = true;
    fake_answer(NULL, "https://a.test/x", 200, "", "x");
    g = run(&(Ask){"https://a.test/page", "https://a.test/x"});
    expect("cancelled", g != NULL && !g->ok, NULL);
    yonder_fetched_free(g);
}

static void data_and_limits(void)
{
    fresh();
    yonder_fetched_t *g = run(&(Ask){"https://a.test/page", "data:text/plain;base64,aGVsbG8=#x"});
    expect("data: base64", g != NULL && g->ok && g->type == WAY_TYPE_BASIC && g->status == 200 && g->body_len == 5 &&
           !memcmp(g->body, "hello", 5) && nfake_requests == 0, NULL);
    expect("data: its type", has_line(g, "Content-Type: text/plain\r\n"), g ? g->headers : NULL);
    yonder_fetched_free(g);
    g = run(&(Ask){"https://a.test/page", "data:,a%20b"});
    expect("data: percent-decoded, US-ASCII text", g != NULL && g->ok && g->body_len == 3 && !memcmp(g->body, "a b", 3) &&
           has_line(g, "Content-Type: text/plain;charset=US-ASCII\r\n"), g ? g->headers : NULL);
    yonder_fetched_free(g);
    g = run(&(Ask){"https://a.test/page", "data:;charset=utf-8,x"});
    expect("data: a bare parameter list is text/plain's", g != NULL && g->ok &&
           has_line(g, "Content-Type: text/plain;charset=utf-8\r\n"), g ? g->headers : NULL);
    yonder_fetched_free(g);
    g = run(&(Ask){"https://a.test/page", "data:text/plain;base64,a"});
    expect("data: bad base64", g != NULL && !g->ok, NULL);
    yonder_fetched_free(g);
    // The type is the MIME type serialized whole: every parameter kept.
    g = run(&(Ask){"https://a.test/page", "data:Text/Plain;foo=bar;Q=\"a b\";base64,aGk="});
    expect("data: every parameter kept", g != NULL && g->ok && has_line(g, "Content-Type: text/plain;foo=bar;q=\"a b\"\r\n"),
           g ? g->headers : NULL);
    yonder_fetched_free(g);
    // Fetch's data: URL processor: ";" then zero or more U+0020 SPACE, then
    // "base64" in any case. Spaces only: after a tab the body is not base64.
    g = run(&(Ask){"https://a.test/page", "data:text/plain;  BASE64,aGk="});
    expect("data: spaces before base64", g != NULL && g->ok && g->body_len == 2 && !memcmp(g->body, "hi", 2), NULL);
    yonder_fetched_free(g);
    g = run(&(Ask){"https://a.test/page", "data:text/plain;\tbase64,aGk="});
    expect("data: a tab before base64 is not the marker", g != NULL && g->ok && g->body_len == 4 &&
           !memcmp(g->body, "aGk=", 4), NULL);
    yonder_fetched_free(g);
    g = run(&(Ask){"https://a.test/page", "data:no-comma"});
    expect("data: no comma", g != NULL && !g->ok, NULL);
    yonder_fetched_free(g);
    // A: a data: body past the cap is a network error, never an allocation
    // the size of what the script wrote.
    g = run(&(Ask){"https://a.test/page", "data:,0123456789", .max_body = 9});
    expect("A: data past the cap", g != NULL && !g->ok, NULL);
    yonder_fetched_free(g);
    g = run(&(Ask){"https://a.test/page", "data:,012345678", .max_body = 9});
    expect("A: data at the cap", g != NULL && g->ok && g->body_len == 9, NULL);
    yonder_fetched_free(g);
    size_t big = YONDER_FETCH_DATA_URL_MAX + 1;
    char *huge = malloc(big + 1);
    memcpy(huge, "data:,", 6);
    memset(huge + 6, 'a', big - 6);
    huge[big] = '\0';
    uint8_t *body;
    size_t len;
    char type[64];
    size_t before = allocations;
    expect("A: data text past its own cap", !yonder_fetch_data_url(huge, YONDER_FETCH_BODY_MAX, &body, &len, type, sizeof(type)) &&
           allocations == before, NULL);
    free(huge);

    // The body's cap on the wire, and the head's.
    fresh();
    fake_answer(NULL, "https://a.test/big", 200, "", "0123456789");
    g = run(&(Ask){"https://a.test/page", "https://a.test/big", .max_body = 9});
    expect("a body past the cap", g != NULL && !g->ok, NULL);
    yonder_fetched_free(g);
    g = run(&(Ask){"https://a.test/page", "https://a.test/big", .max_body = 10});
    expect("a body at the cap", g != NULL && g->ok && g->body_len == 10, NULL);
    yonder_fetched_free(g);
    static char head[YONDER_FETCH_HEAD_MAX + 64];
    size_t at = 0;
    while (at + 40 < sizeof(head))
        at += (size_t)snprintf(head + at, sizeof(head) - at, "X-Padding-%05zu: 0123456789\r\n", at);
    fresh();
    fake_answer(NULL, "https://a.test/fat", 200, head, "x");
    g = run(&(Ask){"https://a.test/page", "https://a.test/fat"});
    expect("a head past 64 KiB", g != NULL && !g->ok && strstr(g->why, "64 KiB") != NULL, g ? g->why : NULL);
    yonder_fetched_free(g);

    // HEAD, 204: no body.
    fresh();
    fake_answer(NULL, "https://a.test/h", 200, "Content-Length: 40\r\n", "would be ignored");
    g = run(&(Ask){"https://a.test/page", "https://a.test/h", "HEAD"});
    expect("HEAD: no body", g != NULL && g->ok && !g->has_body && g->body_len == 0, NULL);
    yonder_fetched_free(g);
    fake_answer(NULL, "https://a.test/n", 204, "", NULL);
    g = run(&(Ask){"https://a.test/page", "https://a.test/n"});
    expect("204: no body", g != NULL && g->ok && !g->has_body, NULL);
    yonder_fetched_free(g);

    // An unreadable ACAO line.
    fresh();
    fake_answer(NULL, "https://b.test/u", 200, "Access-Control-Allow-Origin: *\r\n", "x")->omitted =
        "Access-Control-Allow-Origin\r\n";
    g = run(&(Ask){"https://a.test/page", "https://b.test/u"});
    expect("an unreadable ACAO fails", g != NULL && !g->ok, NULL);
    yonder_fetched_free(g);
}

static void fields(void)
{
    fresh();
    fake_answer(NULL, "https://a.test/x", 206, "", "ab");
    yonder_fetched_t *g = run(&(Ask){"https://a.test/page", "https://a.test/x", "GET",
                                     "accept: application/json\r\nAccept: text/plain\r\nRange: bytes=0-1\r\n"
                                     "Cookie: forged=1\r\nOrigin: https://evil.test\r\nX-Kept: yes\r\n"});
    expect("fields: ok", g != NULL && g->ok, g ? g->why : NULL);
    expect_text("fields: Accept joined", fake_requests[0].accept, "application/json, text/plain");
    yonder_fetched_free(g);
    // An Accept the page set EMPTY is in the list, so Fetch's */* default
    // does not apply: it goes empty, and joins as "get" joins with another.
    g = run(&(Ask){"https://a.test/page", "https://a.test/x", "GET", "Accept: \r\n"});
    expect("fields: an empty Accept goes empty", g != NULL && g->ok && fake_requests[1].accept_given &&
           fake_requests[1].accept[0] == '\0', fake_requests[1].accept);
    yonder_fetched_free(g);
    g = run(&(Ask){"https://a.test/page", "https://a.test/x", "GET", "Accept: \r\nAccept: a/b\r\n"});
    expect_text("fields: an empty Accept joins", fake_requests[2].accept, ", a/b");
    yonder_fetched_free(g);
    g = run(&(Ask){"https://a.test/page", "https://a.test/x", "GET", "X-Other: 1\r\n"});
    expect_text("fields: no Accept is */*", fake_requests[3].accept, "*/*");
    expect("fields: a Range asks for identity", fake_requests[0].identity, NULL);
    expect("fields: a forbidden header never goes", strstr(fake_requests[0].extra, "forged") == NULL &&
           strstr(fake_requests[0].extra, "evil") == NULL, fake_requests[0].extra);
    expect_text("fields: the rest go", field(0, "X-Kept"), "yes");
    yonder_fetched_free(g);
    // The Referer follows the policy.
    fresh();
    fake_answer(NULL, "https://b.test/x", 200, "Access-Control-Allow-Origin: *\r\n", "x");
    g = run(&(Ask){"https://a.test/page?q=1", "https://b.test/x"});
    expect_text("referer: the origin across origins", field(0, "Referer"), "https://a.test/");
    yonder_fetched_free(g);
    g = run(&(Ask){"https://a.test/page", "https://b.test/x", .policy = WAY_POLICY_NO_REFERRER});
    expect_text("referer: none", field(1, "Referer"), "");
    yonder_fetched_free(g);

    // A redirect's word is the next hop's, for the Referer and for the
    // Origin of a request that is not cors alike.
    fresh();
    fake_answer(NULL, "https://a.test/r", 302, "Location: /s\r\nReferrer-Policy: origin\r\n", NULL);
    fake_answer(NULL, "https://a.test/s", 307, "Location: /t\r\nReferrer-Policy: no-referrer\r\n", NULL);
    fake_answer(NULL, "https://a.test/t", 200, "", "x");
    g = run(&(Ask){"https://a.test/page", "https://a.test/r"});
    expect_text("referer: the first hop's", field(0, "Referer"), "https://a.test/page");
    expect_text("referer: a redirect's word", field(1, "Referer"), "https://a.test/");
    expect_text("referer: and the next's", field(2, "Referer"), "");
    yonder_fetched_free(g);
    fresh();
    fake_answer(NULL, "https://a.test/r", 307, "Location: https://b.test/s\r\nReferrer-Policy: no-referrer\r\n", NULL);
    fake_answer(NULL, "https://b.test/s", 200, "", "x");
    g = run(&(Ask){"https://a.test/page", "https://a.test/r", "POST", .body = "x", .mode = WAY_MODE_NO_CORS});
    expect_text("origin: under the request's policy", field(0, "Origin"), "https://a.test");
    expect_text("origin: off the origin asked names none", field(1, "Origin"), "null");
    yonder_fetched_free(g);
    // On the origin asked, the redirect's word is the next hop's policy.
    fresh();
    fake_answer(NULL, "https://a.test/r", 307, "Location: /s\r\nReferrer-Policy: no-referrer\r\n", NULL);
    fake_answer(NULL, "https://a.test/s", 200, "", "x");
    g = run(&(Ask){"https://a.test/page", "https://a.test/r", "POST", .body = "x", .mode = WAY_MODE_NO_CORS});
    expect_text("origin: a redirect's no-referrer names none", field(1, "Origin"), "null");
    yonder_fetched_free(g);

    // A preflight carries the line its request will, and its answer's word
    // is not the request's.
    fresh();
    fake_answer("OPTIONS", "https://b.test/api", 204,
                "Access-Control-Allow-Origin: *\r\nAccess-Control-Allow-Methods: PUT\r\nReferrer-Policy: no-referrer\r\n", NULL);
    fake_answer("PUT", "https://b.test/api", 200, "Access-Control-Allow-Origin: *\r\n", "x");
    g = run(&(Ask){"https://a.test/page", "https://b.test/api", "PUT", .policy = WAY_POLICY_UNSAFE_URL});
    expect_text("referer: a preflight's", field(0, "Referer"), "https://a.test/page");
    expect_text("referer: its answer's word is nobody's", field(1, "Referer"), "https://a.test/page");
    yonder_fetched_free(g);
}

// ── Every allocation failed in turn ─────────────────────────────────────

static void sweep(void)
{
    size_t n;
    for (n = 1; n < 400; n++) {
        fresh();
        fake_answer("OPTIONS", "https://b.test/api", 204,
                    "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Methods: PUT\r\n", NULL);
        fake_answer("PUT", "https://b.test/api", 302, "Location: /final\r\nAccess-Control-Allow-Origin: https://a.test\r\n", NULL);
        fake_answer(NULL, "https://b.test/final", 200, "Access-Control-Allow-Origin: https://a.test\r\nX-A: 1\r\n", "end");
        size_t base = live;
        allocations = 0;
        fail_at = n;
        yonder_fetched_t *g = run(&(Ask){"https://a.test/page", "https://b.test/api", "PUT", NULL, "x"});
        fail_at = 0;
        char name[64];
        snprintf(name, sizeof(name), "sweep %zu: ok or a network error", n);
        expect(name, g == NULL || g->ok || g->type == WAY_TYPE_ERROR, NULL);
        snprintf(name, sizeof(name), "sweep %zu: a whole answer when ok", n);
        expect(name, g == NULL || !g->ok || (g->body_len == 3 && g->url != NULL && g->headers != NULL), NULL);
        // A request that ended in a network error leaves no grant its
        // preflight stored ("clear cache entries using request"), whichever
        // allocation failed: the cache is security state.
        snprintf(name, sizeof(name), "sweep %zu: a failure leaves no preflight grant", n);
        expect(name, (g != NULL && g->ok) || way_preflight_count(cache) == 0, NULL);
        yonder_fetched_free(g);
        snprintf(name, sizeof(name), "sweep %zu: nothing leaked", n);
        expect(name, live == base, NULL);
        if (allocations < n)
            break;
    }
    expect("sweep reached the end", n < 400, NULL);
}

// Each allocation failed ALONE, in a request whose preflight is granted and
// whose answer then fails the CORS check: whichever one failed (the copy of
// a preflighted URL among them), the network error clears every grant the
// preflight stored.
static void sweep_once(void)
{
    size_t n;
    for (n = 1; n < 400; n++) {
        fresh();
        fake_answer("OPTIONS", "https://b.test/api", 204,
                    "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Methods: PUT\r\n"
                    "Access-Control-Max-Age: 600\r\n", NULL);
        fake_answer("PUT", "https://b.test/api", 200, "X-No-Grant: 1\r\n", "end");
        size_t base = live;
        allocations = 0;
        fail_at = n;
        fail_once = true;
        yonder_fetched_t *g = run(&(Ask){"https://a.test/page", "https://b.test/api", "PUT", NULL, "x"});
        fail_at = 0;
        fail_once = false;
        char name[80];
        snprintf(name, sizeof(name), "sweep once %zu: a network error", n);
        expect(name, g == NULL || !g->ok, NULL);
        snprintf(name, sizeof(name), "sweep once %zu: no preflight grant left", n);
        expect(name, way_preflight_count(cache) == 0, NULL);
        yonder_fetched_free(g);
        snprintf(name, sizeof(name), "sweep once %zu: nothing leaked", n);
        expect(name, live == base, NULL);
        if (allocations < n)
            break;
    }
    expect("sweep once reached the end", n < 400, NULL);
}

// ── Who is asking ───────────────────────────────────────────────────────

static const way_identity_t kWho = {.hints = "sec-ch-ua: \"Fixture\";v=\"1\"\r\n", .language = "en-US,en;q=0.9",
                                    .priority = {[WAY_DEST_EMPTY] = "u=4", [WAY_DEST_BEACON] = "u=6"}};

static void who_is_asking(void)
{
    // fetch() to its own origin: cors, empty, the preset's lines with it.
    fresh();
    fake_answer(NULL, "https://a.test/api", 200, "", "x");
    yonder_fetched_t *g = run(&(Ask){"https://a.test/page", "https://a.test/api", .identity = &kWho});
    expect("who: ok", g != NULL && g->ok, g ? g->why : NULL);
    expect_text("who: same-origin site", field(0, "Sec-Fetch-Site"), "same-origin");
    expect_text("who: cors mode", field(0, "Sec-Fetch-Mode"), "cors");
    expect_text("who: empty dest", field(0, "Sec-Fetch-Dest"), "empty");
    expect_text("who: no user on a script's request", field(0, "Sec-Fetch-User"), "");
    expect_text("who: no upgrade on a script's request", field(0, "Upgrade-Insecure-Requests"), "");
    expect_text("who: the preset's hints", field(0, "sec-ch-ua"), "\"Fixture\";v=\"1\"");
    expect_text("who: the preset's language", field(0, "Accept-Language"), "en-US,en;q=0.9");
    expect_text("who: the preset's priority for an empty destination", field(0, "Priority"), "u=4");
    yonder_fetched_free(g);

    // A module's request is for a script.
    fresh();
    fake_answer(NULL, "https://a.test/m.js", 200, "", "x");
    g = run(&(Ask){"https://a.test/page", "https://a.test/m.js", .identity = &kWho, .script = true});
    expect_text("who: a module's dest", field(0, "Sec-Fetch-Dest"), "script");
    expect_text("who: a module's mode", field(0, "Sec-Fetch-Mode"), "cors");
    expect_text("who: and no empty destination's priority", field(0, "Priority"), "");
    yonder_fetched_free(g);

    // A beacon's destination is said as empty, and its priority is a row of
    // its own; its preflight's is the empty destination's, as Firefox 161's.
    // An answer longer than it reads is no failure.
    fresh();
    fake_answer("OPTIONS", "https://b.test/b", 204,
                "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Headers: content-type\r\n", NULL);
    fake_answer("POST", "https://b.test/b", 200, "Access-Control-Allow-Origin: https://a.test\r\n", "a long answer");
    g = run(&(Ask){"https://a.test/page", "https://b.test/b", "POST", "Content-Type: application/json\r\n", "{}",
                   .identity = &kWho, .beacon = true, .max_body = 4});
    expect("who: a beacon answered at length", g != NULL && g->ok && g->status == 200 && nfake_requests == 2,
           g ? g->why : NULL);
    expect("who: whose body is said to be lost", g != NULL && g->body_lost && g->body == NULL && g->body_len == 0, NULL);
    expect_text("who: a beacon's preflight's dest", field(0, "Sec-Fetch-Dest"), "empty");
    expect_text("who: a beacon's preflight's priority", field(0, "Priority"), "u=4");
    expect_text("who: a beacon's dest", field(1, "Sec-Fetch-Dest"), "empty");
    expect_text("who: a beacon's priority", field(1, "Priority"), "u=6");
    yonder_fetched_free(g);
    g = run(&(Ask){"https://a.test/page", "https://b.test/b", "POST", "Content-Type: application/json\r\n", "{}",
                   .identity = &kWho, .max_body = 4});
    expect("who: a fetch answered at length fails", g != NULL && !g->ok, NULL);
    yonder_fetched_free(g);

    // The modes a page may name.
    fresh();
    fake_answer(NULL, "https://a.test/api", 200, "", "x");
    g = run(&(Ask){"https://a.test/page", "https://a.test/api", .mode = WAY_MODE_SAME_ORIGIN});
    expect_text("who: same-origin mode", field(0, "Sec-Fetch-Mode"), "same-origin");
    yonder_fetched_free(g);
    fake_answer(NULL, "https://b.test/pixel", 200, "", "x");
    g = run(&(Ask){"https://a.test/page", "https://b.test/pixel", .mode = WAY_MODE_NO_CORS});
    expect_text("who: no-cors mode", field(1, "Sec-Fetch-Mode"), "no-cors");
    expect_text("who: and cross-site", field(1, "Sec-Fetch-Site"), "cross-site");
    yonder_fetched_free(g);

    // A preflight carries cors and empty, the request's site, the
    // language, and no client hints; the request after it carries them.
    fresh();
    fake_answer("OPTIONS", "https://b.test/api", 204,
                "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Methods: PUT\r\n"
                "Access-Control-Allow-Headers: x-w1\r\n", NULL);
    fake_answer("PUT", "https://b.test/api", 200, "Access-Control-Allow-Origin: https://a.test\r\n", "done");
    g = run(&(Ask){"https://a.test/page", "https://b.test/api", "PUT", "X-W1: 1\r\n", .identity = &kWho});
    expect("who: the preflighted PUT", g != NULL && g->ok && nfake_requests == 2 &&
           !strcmp(fake_requests[0].method, "OPTIONS"), g ? g->why : NULL);
    expect_text("who: preflight mode", field(0, "Sec-Fetch-Mode"), "cors");
    expect_text("who: preflight dest", field(0, "Sec-Fetch-Dest"), "empty");
    expect_text("who: preflight site", field(0, "Sec-Fetch-Site"), "cross-site");
    expect_text("who: preflight language", field(0, "Accept-Language"), "en-US,en;q=0.9");
    expect_text("who: no hints with a preflight", field(0, "sec-ch-ua"), "");
    expect_text("who: a preflight's priority", field(0, "Priority"), "u=4");
    expect_text("who: the request after it has them", field(1, "sec-ch-ua"), "\"Fixture\";v=\"1\"");
    expect_text("who: and its site", field(1, "Sec-Fetch-Site"), "cross-site");
    yonder_fetched_free(g);

    // Asked by a worker: no hints on a request, on its preflight or on
    // either hop of a redirect that leaves the origin, where the page's
    // has them on both; the site, the mode, the language and the priority
    // are what the page's request says.
    fresh();
    fake_answer(NULL, "https://a.test/api", 200, "", "x");
    g = run(&(Ask){"https://a.test/w.js", "https://a.test/api", .identity = &kWho, .worker = true});
    expect("who: a worker's fetch", g != NULL && g->ok, g ? g->why : NULL);
    expect_text("who: a worker's fetch has no hints", field(0, "sec-ch-ua"), "");
    expect_text("who: a worker's fetch has the site", field(0, "Sec-Fetch-Site"), "same-origin");
    expect_text("who: a worker's fetch has the mode", field(0, "Sec-Fetch-Mode"), "cors");
    expect_text("who: a worker's fetch has the language", field(0, "Accept-Language"), "en-US,en;q=0.9");
    expect_text("who: a worker's fetch has the priority", field(0, "Priority"), "u=4");
    yonder_fetched_free(g);
    fresh();
    fake_answer("OPTIONS", "https://b.test/api", 204,
                "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Methods: PUT\r\n"
                "Access-Control-Allow-Headers: x-w1\r\n", NULL);
    fake_answer("PUT", "https://b.test/api", 200, "Access-Control-Allow-Origin: https://a.test\r\n", "done");
    g = run(&(Ask){"https://a.test/w.js", "https://b.test/api", "PUT", "X-W1: 1\r\n", .identity = &kWho,
                   .worker = true});
    expect("who: a worker's preflighted PUT", g != NULL && g->ok && nfake_requests == 2, g ? g->why : NULL);
    expect_text("who: no hints with a worker's preflight", field(0, "sec-ch-ua"), "");
    expect_text("who: nor with the PUT after it", field(1, "sec-ch-ua"), "");
    expect_text("who: the PUT's site", field(1, "Sec-Fetch-Site"), "cross-site");
    yonder_fetched_free(g);
    for (int worker = 0; worker < 2; worker++) {
        fresh();
        fake_answer(NULL, "https://a.test/r", 302, "Location: https://b.test/final\r\n", NULL);
        fake_answer(NULL, "https://b.test/final", 200, "Access-Control-Allow-Origin: *\r\n", "end");
        g = run(&(Ask){"https://a.test/w.js", "https://a.test/r", .identity = &kWho, .worker = worker != 0});
        const char *hints = worker ? "" : "\"Fixture\";v=\"1\"";
        expect("who: a redirect to another origin", g != NULL && g->ok && nfake_requests == 2, g ? g->why : NULL);
        expect_text(worker ? "who: a worker's redirect, no hints" : "who: a page's redirect, its hints",
                    field(0, "sec-ch-ua"), hints);
        expect_text(worker ? "who: nor on the hop that leaves" : "who: and on the hop that leaves",
                    field(1, "sec-ch-ua"), hints);
        expect_text("who: the hop that leaves is cross-site", field(1, "Sec-Fetch-Site"), "cross-site");
        yonder_fetched_free(g);
    }

    // A redirect to another site: that hop, and the URL list after it.
    fresh();
    fake_answer(NULL, "https://a.test/r", 302, "Location: https://b.test/final\r\n", NULL);
    fake_answer(NULL, "https://b.test/final", 302,
                "Access-Control-Allow-Origin: *\r\nLocation: https://a.test/back\r\n", NULL);
    fake_answer(NULL, "https://a.test/back", 200, "Access-Control-Allow-Origin: *\r\n", "end");
    g = run(&(Ask){"https://a.test/page", "https://a.test/r"});
    expect("who: the redirects followed", g != NULL && g->ok && nfake_requests == 3, g ? g->why : NULL);
    expect_text("who: the first hop is same-origin", field(0, "Sec-Fetch-Site"), "same-origin");
    expect_text("who: the hop that leaves is cross-site", field(1, "Sec-Fetch-Site"), "cross-site");
    expect_text("who: and back on the origin it stays so", field(2, "Sec-Fetch-Site"), "cross-site");
    yonder_fetched_free(g);

    // Plain http hears none of the metadata or the hints.
    fresh();
    fake_answer(NULL, "http://a.test/api", 200, "", "x");
    g = run(&(Ask){"http://a.test/page", "http://a.test/api", .identity = &kWho});
    expect_text("who: plain http, no site", field(0, "Sec-Fetch-Site"), "");
    expect_text("who: plain http, no hints", field(0, "sec-ch-ua"), "");
    expect_text("who: plain http, the language", field(0, "Accept-Language"), "en-US,en;q=0.9");
    yonder_fetched_free(g);

    // A page's own Priority goes alone, as its Accept-Language does: the
    // preset's beside it would be a duplicate, which libfetch refuses.
    fresh();
    fake_answer(NULL, "https://a.test/api", 200, "", "x");
    g = run(&(Ask){"https://a.test/page", "https://a.test/api", "GET", "Priority: u=1\r\n", .identity = &kWho});
    expect("who: a page's Priority", g != NULL && g->ok, g ? g->why : NULL);
    expect_text("who: the page's Priority goes", field(0, "Priority"), "u=1");
    expect("who: and the preset's does not", strstr(fake_requests[0].fields, "Priority") == NULL,
           fake_requests[0].fields);
    yonder_fetched_free(g);

    // With a preflight: it carries none of the page's lines, so the
    // preset's Accept-Language and Priority go with it; the request after
    // it carries the page's alone.
    fresh();
    fake_answer("OPTIONS", "https://b.test/api", 204,
                "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Methods: PUT\r\n"
                "Access-Control-Allow-Headers: priority\r\n", NULL);
    fake_answer("PUT", "https://b.test/api", 200, "Access-Control-Allow-Origin: https://a.test\r\n", "done");
    g = run(&(Ask){"https://a.test/page", "https://b.test/api", "PUT",
                   "Accept-Language: fr\r\nPriority: u=1\r\n", .identity = &kWho});
    expect("who: a preflighted request with the page's own lines", g != NULL && g->ok && nfake_requests == 2,
           g ? g->why : NULL);
    expect_text("who: the preflight's language is the preset's", field(0, "Accept-Language"), "en-US,en;q=0.9");
    expect_text("who: the preflight's priority is the preset's", field(0, "Priority"), "u=4");
    expect_text("who: the request's language is the page's", field(1, "Accept-Language"), "fr");
    expect_text("who: the request's priority is the page's", field(1, "Priority"), "u=1");
    expect("who: and the preset's lines are not beside them",
           strstr(fake_requests[1].fields, "Accept-Language") == NULL &&
           strstr(fake_requests[1].fields, "Priority") == NULL, fake_requests[1].fields);
    yonder_fetched_free(g);

    // A page's own Accept-Language goes alone; a page cannot write the
    // browser's lines, nor a Sec- or Proxy- header of any name.
    fresh();
    fake_answer(NULL, "https://a.test/api", 200, "", "x");
    g = run(&(Ask){"https://a.test/page", "https://a.test/api", "GET",
                   "accept-language: fr\r\nSec-Fetch-User: ?1\r\nSec-Fetch-Site: none\r\nsec-ch-ua: forged\r\n"
                   "Upgrade-Insecure-Requests: 1\r\nProxy-Thing: x\r\nSec-Anything: x\r\n",
                   .identity = &kWho});
    expect("who: a page's headers", g != NULL && g->ok, g ? g->why : NULL);
    expect_text("who: the page's language", field(0, "accept-language"), "fr");
    expect("who: and only the page's", strstr(fake_requests[0].fields, "Accept-Language") == NULL,
           fake_requests[0].fields);
    expect("who: no forged Sec- or Proxy- line goes",
           strstr(fake_requests[0].extra, "Sec-") == NULL && strstr(fake_requests[0].extra, "sec-") == NULL &&
           strstr(fake_requests[0].extra, "Proxy-") == NULL, fake_requests[0].extra);
    expect_text("who: the browser's site stands", field(0, "Sec-Fetch-Site"), "same-origin");
    expect_text("who: no user from a script", field(0, "Sec-Fetch-User"), "");
    expect_text("who: the browser's hints stand", field(0, "sec-ch-ua"), "\"Fixture\";v=\"1\"");
    yonder_fetched_free(g);
}

// ── How it asks: the preset's order, Connection line and fetch Accept ───

static const way_identity_t kAsks = {
    .keep_alive = true, .accept = {[WAY_DEST_EMPTY] = "*/*;q=0.9"},
    .order = {[WAY_ORDER_NO_CORS] = "Accept", [WAY_ORDER_CORS] = "Origin, Accept",
              [WAY_ORDER_PREFLIGHT] = "Access-Control-Request-Method, Accept"},
};

static void how_it_asks(void)
{
    // A preflighted request: the preflight in the preset's preflight
    // order, the request in its cors order, both saying keep-alive; the
    // preset's fetch Accept stands in for Fetch's `*/*` on the request.
    fresh();
    fake_answer("OPTIONS", "https://b.test/api", 204,
                "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Methods: PUT\r\n", NULL);
    fake_answer("PUT", "https://b.test/api", 200, "Access-Control-Allow-Origin: https://a.test\r\n", "done");
    yonder_fetched_t *g = run(&(Ask){"https://a.test/page", "https://b.test/api", "PUT", .identity = &kAsks});
    expect("asks: the preflighted PUT", g != NULL && g->ok && nfake_requests == 2, g ? g->why : NULL);
    expect_text("asks: the preflight's order", fake_requests[0].order, "Access-Control-Request-Method, Accept");
    expect_text("asks: the request's order", fake_requests[1].order, "Origin, Accept");
    expect("asks: both say keep-alive", fake_requests[0].keep_alive && fake_requests[1].keep_alive, NULL);
    expect_text("asks: a preflight's Accept is Fetch's own", fake_requests[0].accept, "*/*");
    expect_text("asks: the request's is the preset's", fake_requests[1].accept, "*/*;q=0.9");
    yonder_fetched_free(g);

    // no-cors takes the no-cors order; a page's own Accept stands.
    fresh();
    fake_answer(NULL, "https://b.test/pixel", 200, "", "x");
    g = run(&(Ask){"https://a.test/page", "https://b.test/pixel", "GET", "Accept: text/x-page\r\n",
                   .mode = WAY_MODE_NO_CORS, .identity = &kAsks});
    expect("asks: a no-cors fetch", g != NULL && g->ok, g ? g->why : NULL);
    expect_text("asks: its order", fake_requests[0].order, "Accept");
    expect_text("asks: the page's Accept stands", fake_requests[0].accept, "text/x-page");
    yonder_fetched_free(g);

    // No preset: no order, no Connection line, Fetch's `*/*`.
    fresh();
    fake_answer(NULL, "https://a.test/api", 200, "", "x");
    g = run(&(Ask){"https://a.test/page", "https://a.test/api"});
    expect("asks: no preset", g != NULL && g->ok && fake_requests[0].order[0] == '\0' &&
                                  !fake_requests[0].keep_alive, g ? g->why : NULL);
    expect_text("asks: and Fetch's own Accept", fake_requests[0].accept, "*/*");
    yonder_fetched_free(g);
}

// A script's request gets the Cookie line a page's own hop gets
// (WAY_COOKIE_LINE_MAX), the newest cookies when they do not all fit, and
// the product says how many were left out, and for which host.
static void cookie_room(void)
{
    static char line[16384];
    char cookie[300], value[241];
    memset(value, 'v', sizeof(value) - 1);
    value[sizeof(value) - 1] = '\0';
    for (int many = 0; many < 2; many++) {
        fresh();
        int n = many ? 40 : 12;                 // 10 KB, or 3 KB
        for (int i = 0; i < n; i++) {
            snprintf(cookie, sizeof(cookie), "pre%02d=%s; Path=/", i, value);
            seed_cookie("https://a.test/", cookie);
        }
        seed_cookie("https://a.test/", "user_session=SESSION; Path=/; Secure; HttpOnly");
        fake_answer(NULL, "https://a.test/api", 200, "", "x");
        yonder_fetched_t *g = run(&(Ask){"https://a.test/page", "https://a.test/api"});
        const char *sent = fake_field(0, "Cookie", line, sizeof(line));
        expect(many ? "cookie room: past it, the login goes and the rest is counted"
                    : "cookie room: 3 KB and the login go whole",
               g != NULL && g->ok && strstr(sent, "user_session=SESSION") != NULL &&
                   (strstr(sent, "pre00=") != NULL) == !many && strlen(sent) + 11 <= WAY_COOKIE_LINE_MAX &&
                   g->cookies_short.left == (many ? 8 : 0) &&
                   strcmp(g->cookies_short.host, many ? "a.test" : "") == 0,
               g != NULL ? g->cookies_short.host : NULL);
        yonder_fetched_free(g);
    }
}

static void native_images(void)
{
    for(unsigned cors=0;cors<3;++cors) {
        fresh();
        fake_answer(NULL,"https://b.test/pixel",200,cors==1?"Access-Control-Allow-Origin: https://a.test\r\n":"","pixels");
        yonder_fetch_job_t *j=job_of(&(Ask){"https://a.test/page","https://b.test/pixel",
            .mode=cors?WAY_MODE_CORS:WAY_MODE_NO_CORS});
        void *out=NULL;yonder_fetch_image_run(j,cancel_cb,NULL,&out);yonder_fetched_t *g=out;
        expect("native images: CORS refusal remains a refusal",g&&g->ok==(cors!=2),g?g->why:NULL);
        if(g&&g->ok)expect("native images: retained pixels carry the taint verdict",
            g->has_body&&g->body_len==6&&!memcmp(g->body,"pixels",6)&&
            g->type==(cors?WAY_TYPE_CORS:WAY_TYPE_OPAQUE),NULL);
        yonder_fetch_release(j,g);
    }
    fresh();fake_answer(NULL,"https://a.test/start",302,"Location: https://b.test/pixel\r\n","");
    fake_answer(NULL,"https://b.test/pixel",200,"","pixels");
    yonder_fetch_job_t *j=job_of(&(Ask){"https://a.test/page","https://a.test/start",.mode=WAY_MODE_NO_CORS});
    void *out=NULL;yonder_fetch_image_run(j,cancel_cb,NULL,&out);yonder_fetched_t *g=out;
    expect("native images: redirect taints even a same-origin starting URL",g&&g->ok&&g->type==WAY_TYPE_OPAQUE&&g->body_len==6,NULL);
    yonder_fetch_release(j,g);
}

// SCRIPT_CACHE.md § 2-6: a script's request through the HTTP cache, a real
// one in a temporary directory. A module is a cors GET with same-origin
// credentials; from another host, it sends none.
static const char *kModule = "export const x = 1;";
#define MODULE_HEAD "Content-Type: text/javascript\r\nAccess-Control-Allow-Origin: *\r\n"

static bool cache_holds_text(const char *dir, const char *text)
{
    char cmd[1200];
    snprintf(cmd, sizeof(cmd), "grep -rqF '%s' '%s'", text, dir);
    return system(cmd) == 0;
}

static bool never_cancelled(void *ctx)
{
    (void)ctx;
    return false;
}

// A blob kept where a module's record says, as yonder's keep job keeps one.
static bool keep_where(const yonder_bytecode_t *where, const char *blob)
{
    yonder_bytecode_job_t *k = os64_calloc(1, sizeof(*k));
    if (k == NULL)
        return false;
    k->cache = http_cache;
    k->blob = os64_malloc(strlen(blob));
    k->length = strlen(blob);
    memcpy(k->blob, blob, k->length);
    snprintf(k->partition, sizeof(k->partition), "%s", where->partition);
    k->credentials = where->credentials;
    snprintf(k->url, sizeof(k->url), "%s", where->url);
    snprintf(k->tag, sizeof(k->tag), "%s", where->tag);
    bool kept = yonder_bytecode_keep_run(k, never_cancelled, NULL, NULL) == 1;
    yonder_bytecode_keep_release(k, NULL);
    return kept;
}

static bool blob_is(const yonder_fetched_t *g, const char *blob)
{
    return g != NULL && g->bytecode != NULL && g->bytecode->blob != NULL && g->bytecode->length == strlen(blob) &&
           memcmp(g->bytecode->blob, blob, g->bytecode->length) == 0;
}

// A module's compiled form (BYTECODE_CACHE.md § 9): read beside the entry
// that holds its body, under the module tag of that body, for a module's
// fetch alone.
static void module_bytecode_cases(const char *page)
{
    char tag[WAY_COMPANION_TAG_MAX];
    yonder_module_bytecode_tag((const uint8_t *)kModule, strlen(kModule), tag, sizeof(tag));
    fake_answer_t *a = fake_answer(NULL, "https://cdn.test/bc.js", 200,
                                   MODULE_HEAD "Cache-Control: max-age=60\r\nETag: \"b1\"\r\n", kModule);
    yonder_fetched_t *g = run(&(Ask){page, "https://cdn.test/bc.js", .module = true});
    bool where = g != NULL && g->ok && g->served == WAY_SERVED_NETWORK && g->bytecode != NULL &&
                 g->bytecode->blob == NULL && !strcmp(g->bytecode->partition, "https a.test") &&
                 !strcmp(g->bytecode->url, "https://cdn.test/bc.js") && !strcmp(g->bytecode->tag, tag);
    expect("bytecode: a module's answer the cache now holds says where its compile is kept, with no blob yet",
           where, g ? g->why : NULL);
    expect("bytecode: a blob is kept where it says", where && keep_where(g->bytecode, "compiled"), NULL);
    yonder_fetched_free(g);
    g = run(&(Ask){page, "https://cdn.test/bc.js", .module = true});
    expect("bytecode: the kept answer brings the blob kept for its body",
           g != NULL && g->served == WAY_SERVED_KEPT && blob_is(g, "compiled"), g ? g->why : NULL);
    yonder_fetched_free(g);
    g = run(&(Ask){page, "https://cdn.test/bc.js"});
    expect("bytecode: a fetch that is no script's brings none", g != NULL && g->ok && g->bytecode == NULL, NULL);
    yonder_fetched_free(g);
    // A classic script's says where the entry is, its tag and blob left for
    // its own job, which has the decoded text.
    g = run(&(Ask){page, "https://cdn.test/bc.js", .script = true, .classic = true});
    expect("bytecode: a classic script's names the entry, and no tag or blob",
           g != NULL && g->served == WAY_SERVED_KEPT && g->bytecode != NULL && g->bytecode->blob == NULL &&
               g->bytecode->tag[0] == '\0' && !strcmp(g->bytecode->partition, "https a.test") &&
               !strcmp(g->bytecode->url, "https://cdn.test/bc.js"), g ? g->why : NULL);
    yonder_fetched_free(g);
    g = run(&(Ask){page, "https://cdn.test/bc.js", .module = true, .cache_mode = WAY_CACHE_NO_STORE});
    expect("bytecode: nor does an answer the cache is not asked about", g != NULL && g->ok && g->bytecode == NULL,
           NULL);
    yonder_fetched_free(g);
    fake_answer(NULL, "https://cdn.test/unkept.js", 200, MODULE_HEAD "Cache-Control: no-store\r\n", kModule);
    g = run(&(Ask){page, "https://cdn.test/unkept.js", .module = true});
    expect("bytecode: nor an answer the cache was asked to keep and did not",
           g != NULL && g->ok && g->served == WAY_SERVED_NETWORK && g->bytecode == NULL, NULL);
    yonder_fetched_free(g);

    // Confirmed by a 304, the same body: the same blob.
    s_epoch += 120;
    a->status = 304;
    a->reason = "Not Modified";
    a->headers = "ETag: \"b1\"\r\nCache-Control: max-age=60\r\n";
    a->body = NULL;
    g = run(&(Ask){page, "https://cdn.test/bc.js", .module = true});
    expect("bytecode: a confirmed answer brings its body's blob",
           g != NULL && g->served == WAY_SERVED_CONFIRMED && blob_is(g, "compiled"), g ? g->why : NULL);
    yonder_fetched_free(g);

    // A new body: its own tag, and no blob until one is kept for it.
    s_epoch += 120;
    a->status = 200;
    a->reason = "OK";
    a->headers = MODULE_HEAD "Cache-Control: max-age=60\r\n";
    a->body = "export const changed = 1;";
    g = run(&(Ask){page, "https://cdn.test/bc.js", .module = true});
    expect("bytecode: a new body is not offered the old body's blob",
           g != NULL && g->served == WAY_SERVED_NETWORK && g->bytecode != NULL && g->bytecode->blob == NULL &&
               strcmp(g->bytecode->tag, tag) != 0, g ? g->why : NULL);
    yonder_fetched_free(g);

    // An anonymous module's entry is keyed without credentials, and so is
    // where its compile is kept.
    fake_answer(NULL, "https://cdn.test/anon.js", 200, MODULE_HEAD "Cache-Control: max-age=600\r\n", kModule);
    g = run(&(Ask){page, "https://cdn.test/anon.js", .module = true, .credentials = WAY_CREDENTIALS_OMIT});
    expect("bytecode: an anonymous module's record says so",
           g != NULL && g->bytecode != NULL && !g->bytecode->credentials && keep_where(g->bytecode, "anon"),
           g ? g->why : NULL);
    yonder_fetched_free(g);
    g = run(&(Ask){page, "https://cdn.test/anon.js", .module = true, .credentials = WAY_CREDENTIALS_OMIT});
    expect("bytecode: and its blob is read back under that key", g != NULL && blob_is(g, "anon"), NULL);
    yonder_fetched_free(g);
}

// A module's fetch through the cache with each allocation failed in turn,
// three ways: a miss that stores, a kept answer that brings its blob, and a
// stale one a 304 confirms. Whatever failed, the answer is whole or a
// network error, a record it brings is whole, and nothing leaks.
typedef enum { SWEEP_STORE, SWEEP_KEPT, SWEEP_CONFIRMED } CacheSweep;

static void cache_sweep(const char *page, CacheSweep how)
{
    static const char *const kName[] = {"store", "kept", "confirmed"};
    size_t n;
    for (n = 1; n < 2000; n++) {
        fresh();
        char url[64];
        snprintf(url, sizeof(url), "https://cdn.test/sweep-%d-%zu.js", (int)how, how == SWEEP_STORE ? n : 0);
        fake_answer_t *a = fake_answer(NULL, url, 200, MODULE_HEAD "Cache-Control: max-age=60\r\nETag: \"s\"\r\n",
                                       kModule);
        // A failed refresh can evict the entry. Seed it anew so every
        // refusal index still exercises the intended cache path.
        if (how != SWEEP_STORE) {
            yonder_fetched_t *g = run(&(Ask){page, url, .module = true, .cache_mode = WAY_CACHE_RELOAD});
            if (g == NULL || g->bytecode == NULL || !keep_where(g->bytecode, "swept")) {
                expect("cache sweep: its entry and blob are planted", false, kName[how]);
                yonder_fetched_free(g);
                return;
            }
            yonder_fetched_free(g);
        }
        if (how == SWEEP_CONFIRMED) {
            s_epoch += 120;
            a->status = 304;
            a->reason = "Not Modified";
            a->headers = "ETag: \"s\"\r\nVary: X-Test\r\nCache-Control: max-age=60\r\n";
            a->body = NULL;
        }
        size_t base = live;
        allocations = 0;
        fail_at = n;
        yonder_fetched_t *g = run(&(Ask){page, url, .module = true});
        fail_at = 0;
        size_t spent = allocations;
        if (how == SWEEP_CONFIRMED && g != NULL && g->ok && g->served == WAY_SERVED_CONFIRMED) {
            yonder_fetched_t *probe = run(&(Ask){page, url, .headers = "X-Test: different\r\n",
                                                .cache_mode = WAY_CACHE_ONLY_IF_CACHED});
            expect("cache sweep: confirmed Vary is replaced or the entry is evicted", probe && !probe->ok, NULL);
            yonder_fetched_free(probe);
        }
        char name[96];
        snprintf(name, sizeof(name), "cache sweep %s %zu: whole or a network error", kName[how], n);
        expect(name, g == NULL || (g->ok ? g->body_len == strlen(kModule) : g->type == WAY_TYPE_ERROR), NULL);
        snprintf(name, sizeof(name), "cache sweep %s %zu: a record it brings is whole", kName[how], n);
        expect(name, g == NULL || g->bytecode == NULL ||
                         (g->bytecode->tag[0] != '\0' &&
                          (g->bytecode->blob == NULL ||
                           (g->bytecode->length == 5 && memcmp(g->bytecode->blob, "swept", 5) == 0))), NULL);
        yonder_fetched_free(g);
        snprintf(name, sizeof(name), "cache sweep %s %zu: nothing leaked", kName[how], n);
        expect(name, live == base, NULL);
        if (spent < n)
            break;
    }
    char name[64];
    snprintf(name, sizeof(name), "cache sweep %s reached the end", kName[how]);
    expect(name, n < 2000, NULL);
}

// Revalidation can replace the variation rule, omit it, or make it
// impossible for this client to record. Probe reuse with only-if-cached
// so a miss cannot be hidden by another successful network response.
static void cache_revalidation_vary(const char *page)
{
    const char *initial[] = {"", "Vary: X-Old\r\n", "Vary: X-Test\r\n",
                             "Vary: X-Test\r\n", ""};
    const char *updated[] = {"Vary: X-Test\r\n", "Vary: X-Test\r\n", "",
                             "Vary: \r\n", "Vary: User-Agent\r\n"};
    for (size_t i = 0; i < sizeof(initial) / sizeof(initial[0]); i++) {
        fresh();
        char url[100], head[300];
        snprintf(url, sizeof(url), "https://a.test/revary-%zu", i);
        snprintf(head, sizeof(head), "%sCache-Control: max-age=60\r\nETag: \"v\"\r\n", initial[i]);
        fake_answer_t *a = fake_answer(NULL, url, 200, head, "body");
        const char *original = "X-Test: one\r\nX-Old: one\r\n";
        yonder_fetched_free(run(&(Ask){page, url, .headers = original}));
        s_epoch += 120;
        snprintf(head, sizeof(head), "%sCache-Control: max-age=600\r\n", updated[i]);
        a->status = 304;
        a->body = NULL;
        yonder_fetched_t *g = run(&(Ask){page, url, .headers = original});
        expect("vary update: confirmation serves the stored body", g && g->ok &&
               g->served == WAY_SERVED_CONFIRMED && g->body_len == 4, g ? g->why : NULL);
        yonder_fetched_free(g);
        g = run(&(Ask){page, url, .headers = original, .cache_mode = WAY_CACHE_ONLY_IF_CACHED});
        expect("vary update: known values remain reusable, unknown values evict",
               g && g->ok == (i != 4), NULL);
        yonder_fetched_free(g);
        g = run(&(Ask){page, url, .headers = "X-Test: two\r\nX-Old: one\r\n",
                       .cache_mode = WAY_CACHE_ONLY_IF_CACHED});
        expect("vary update: changed values miss unless Vary was emptied",
               g && g->ok == (i == 3), NULL);
        yonder_fetched_free(g);
        if (i == 1) {
            g = run(&(Ask){page, url, .headers = "X-Test: one\r\nX-Old: two\r\n",
                           .cache_mode = WAY_CACHE_ONLY_IF_CACHED});
            expect("vary update: replaced field no longer selects the response", g && g->ok, NULL);
            yonder_fetched_free(g);
        }
    }
}

// Seed GETs at both ends of a redirect. A rewritten POST invalidates its
// source; a preserved POST also invalidates the destination it changes.
static void cache_unsafe_redirects(const char *page)
{
    const int statuses[] = {301, 302, 303, 307, 308, 500};
    for (size_t i = 0; i < sizeof(statuses) / sizeof(statuses[0]); i++) {
        fresh();
        char source[100], target[100], head[150];
        snprintf(source, sizeof(source), "https://a.test/unsafe-%d", statuses[i]);
        snprintf(target, sizeof(target), "https://a.test/target-%d", statuses[i]);
        const char *kept = "Cache-Control: max-age=600\r\n";
        fake_answer("GET", source, 200, kept, "old source");
        fake_answer("GET", target, 200, kept, "old target");
        yonder_fetched_free(run(&(Ask){page, source}));
        yonder_fetched_free(run(&(Ask){page, target}));
        snprintf(head, sizeof(head), "Location: %s\r\n", target);
        fake_answer("POST", source, statuses[i], head, NULL);
        fake_answer("POST", target, 200, "", "changed");
        yonder_fetched_t *g = run(&(Ask){page, source, "POST", "Content-Type: text/plain\r\n", "x"});
        expect("unsafe redirect: response arrives", g && g->ok, g ? g->why : NULL);
        yonder_fetched_free(g);
        g = run(&(Ask){page, source, .cache_mode = WAY_CACHE_ONLY_IF_CACHED});
        expect("unsafe redirect: successful hop invalidates its source, failure does not",
               g && g->ok == (statuses[i] == 500), NULL);
        yonder_fetched_free(g);
        g = run(&(Ask){page, target, .cache_mode = WAY_CACHE_ONLY_IF_CACHED});
        expect("unsafe redirect: destination evicted only when its hop is unsafe",
               g && g->ok == (statuses[i] != 307 && statuses[i] != 308), NULL);
        yonder_fetched_free(g);
    }
}

// ── A body that streams (fetch_pipe.h) ──────────────────────────────────

static unsigned rings;
static void count_ring(void *ctx)
{
    (void)ctx;
    __atomic_add_fetch(&rings, 1, __ATOMIC_RELAXED);
}

// The job of `a` with a pipe, whose reading side the case holds (`*pipe`).
static yonder_fetch_job_t *piped_job(const Ask *a, yonder_fetch_pipe_t **pipe)
{
    yonder_fetch_job_t *j = job_of(a);
    *pipe = j != NULL ? yonder_fetch_pipe_new(count_ring, NULL) : NULL;
    if (j != NULL && *pipe == NULL) {
        yonder_fetch_release(j, NULL);
        return NULL;
    }
    if (j != NULL)
        j->pipe = *pipe;
    return j;
}

// The job of `a`, run here with a pipe: the product, and the pipe (its
// reading side the case's).
static yonder_fetched_t *run_piped(const Ask *a, yonder_fetch_pipe_t **pipe)
{
    yonder_fetch_job_t *j = piped_job(a, pipe);
    if (j == NULL)
        return NULL;
    void *out = NULL;
    if (a->media)
        yonder_fetch_media_run(j, cancel_cb, NULL, &out);
    else
        yonder_fetch_run(j, cancel_cb, NULL, &out);
    yonder_fetch_release(j, NULL);
    return out;
}

// Every unread byte, borrowed `step` at a time, appended to `out` (`*len`
// so far; what passes `cap` is counted, not kept).
static void drain(yonder_fetch_pipe_t *pipe, size_t step, char *out, size_t *len, size_t cap)
{
    const uint8_t *bytes;
    size_t n;
    while ((bytes = yonder_fetch_pipe_borrow(pipe, step, &n)) != NULL) {
        if (*len + n <= cap)
            memcpy(out + *len, bytes, n);
        *len += n;
        yonder_fetch_pipe_give_back(pipe, n);
    }
}

// `n` bytes put into the pipe as the writer does: lent space, filled, a
// commit for each span (the ring may wrap). False when nothing was lent.
static bool put(yonder_fetch_pipe_t *pipe, const char *bytes, size_t n)
{
    while (n > 0) {
        size_t room;
        uint8_t *at = yonder_fetch_pipe_lend(pipe, &room, NULL, NULL);
        if (at == NULL)
            return false;
        size_t step = room < n ? room : n;
        memcpy(at, bytes, step);
        yonder_fetch_pipe_commit(pipe, step);
        bytes += step;
        n -= step;
    }
    return true;
}

// A borrow of up to `max`, copied to `out` and given back: its length.
static size_t take(yonder_fetch_pipe_t *pipe, size_t max, char *out)
{
    size_t n;
    const uint8_t *bytes = yonder_fetch_pipe_borrow(pipe, max, &n);
    if (bytes != NULL)
        memcpy(out, bytes, n);
    yonder_fetch_pipe_give_back(pipe, n);
    return n;
}

// The pipe on its own: what rings, what a take hands over, and a side
// left alone.
static void pipe_cases(void)
{
    size_t base = live;
    rings = 0;
    yonder_fetch_pipe_t *p = yonder_fetch_pipe_new(count_ring, NULL);
    yonder_fetched_t head = {.ok = true, .type = WAY_TYPE_BASIC, .status = 200, .url = "https://a.test/x",
                             .headers = "A: 1\r\n", .headers_len = 6, .has_body = true};
    yonder_fetch_pipe_state_t st;
    yonder_fetch_pipe_look(p, &st);
    expect("pipe: nothing yet", p != NULL && !st.headed && st.unread == 0 && !st.ended &&
           yonder_fetch_pipe_headed(p) == NULL, NULL);
    expect("pipe: the head rings", yonder_fetch_pipe_head(p, &head) && rings == 1, NULL);
    const yonder_fetched_t *h = yonder_fetch_pipe_headed(p);
    expect("pipe: the head is a copy", h != NULL && h != &head && h->status == 200 && h->url != head.url &&
           !strcmp(h->url, "https://a.test/x") && h->headers_len == 6 && !strcmp(h->headers, "A: 1\r\n") &&
           h->body == NULL, NULL);
    yonder_fetch_pipe_look(p, &st);
    expect("pipe: a piece nobody asked for does not ring", put(p, "ab", 2) && rings == 1, NULL);
    yonder_fetch_pipe_ask(p);
    expect("pipe: a piece asked for rings", put(p, "cd", 2) && rings == 2, NULL);
    expect("pipe: once until the reader looks", put(p, "ef", 2) && rings == 2, NULL);
    yonder_fetch_pipe_look(p, &st);
    expect("pipe: the bytes wait unread", st.headed && st.unread == 6 && !st.ended, NULL);
    char got[128];
    size_t n = take(p, 3, got);
    expect("pipe: a borrow hands the oldest, at most what is asked", n == 3 && !memcmp(got, "abc", 3), NULL);
    expect("pipe: a borrow clears the ask", put(p, "gh", 2) && rings == 2, NULL);
    // The page asks again while it is being handed a piece (its read
    // resolves, and it reads again, inside the task the piece runs): the
    // ask stands after the give-back, and the next bytes ring.
    yonder_fetch_pipe_look(p, &st);
    size_t held;
    const uint8_t *span = yonder_fetch_pipe_borrow(p, 1, &held);
    yonder_fetch_pipe_ask(p);
    yonder_fetch_pipe_give_back(p, held);
    expect("pipe: an ask made while a piece is handed stands", span != NULL && put(p, "ij", 2) && rings == 3, NULL);
    yonder_fetch_pipe_look(p, &st);
    yonder_fetch_pipe_end(p, true);
    expect("pipe: the end rings", rings == 4, NULL);
    n = take(p, 100, got);
    expect("pipe: the rest, oldest first", n == 6 && !memcmp(got, "efghij", 6), NULL);
    yonder_fetch_pipe_look(p, &st);
    size_t none;
    expect("pipe: ended whole, nothing unread", st.ended && st.ok && st.unread == 0 &&
           yonder_fetch_pipe_borrow(p, 100, &none) == NULL && none == 0, NULL);
    yonder_fetch_pipe_counts_t c;
    yonder_fetch_pipe_counts(p, &c);
    expect("pipe: counted: 10 bytes in 3 pieces, one allocation (the ring), nothing copied, nothing big",
           c.bytes == 10 && c.pieces == 3 && c.allocations == 1 && c.copied == 0 && c.big == 0, NULL);
    yonder_fetch_pipe_release(p);
    size_t room;
    expect("pipe: a writer alone is lent nothing, and waits for no room",
           yonder_fetch_pipe_lend(p, &room, NULL, NULL) == NULL && room == 0, NULL);
    yonder_fetch_pipe_release(p);
    expect("pipe: the last side frees it", live == base, NULL);
}

// A job on a thread of its own, as a pool worker runs it.
typedef struct {
    yonder_fetch_job_t *job;
    void *got;
} Runner;

static void *runner(void *arg)
{
    Runner *r = arg;
    yonder_fetch_run(r->job, cancel_cb, NULL, &r->got);
    return NULL;
}

// Looks until the writer has filled the window (or ended), up to ten
// seconds of real time.
static bool window_full(yonder_fetch_pipe_t *pipe, yonder_fetch_pipe_state_t *st)
{
    for (int i = 0; i < 10000; i++) {
        yonder_fetch_pipe_look(pipe, st);
        if (st->unread >= YONDER_FETCH_PIPE_WINDOW || st->ended)
            return st->unread >= YONDER_FETCH_PIPE_WINDOW;
        usleep(1000);
    }
    return false;
}

static void streamed_cases(void)
{
    // In pieces, run here: the head, every byte and the end go down the
    // pipe; the product says how it went and keeps no copy (no cache asks).
    fresh();
    size_t base = live;
    fake_answer(NULL, "https://a.test/s", 200, "Content-Type: text/plain\r\n", "abcdefghij")->piece = 4;
    yonder_fetch_pipe_t *pipe;
    rings = 0;
    yonder_fetched_t *g = run_piped(&(Ask){"https://a.test/page", "https://a.test/s"}, &pipe);
    yonder_fetch_pipe_state_t st;
    yonder_fetch_pipe_look(pipe, &st);
    const yonder_fetched_t *h = yonder_fetch_pipe_headed(pipe);
    expect("streamed: the head went down the pipe", h != NULL && h->status == 200 && h->type == WAY_TYPE_BASIC &&
           strstr(h->headers, "Content-Type: text/plain\r\n") != NULL && !strcmp(h->url, "https://a.test/s"), NULL);
    expect("streamed: every byte, and the end", st.unread == 10 && st.ended && st.ok, NULL);
    char text[64];
    size_t len = 0;
    drain(pipe, 7, text, &len, sizeof(text));
    expect("streamed: the bytes as they were", len == 10 && !memcmp(text, "abcdefghij", 10), NULL);
    expect("streamed: the product says so, and keeps no copy",
           g != NULL && g->ok && g->streamed && g->body == NULL && g->body_len == 10, g ? g->why : NULL);
    expect("streamed: the head and the end rang, once (nobody looked between)", rings == 1, NULL);
    yonder_fetched_free(g);
    yonder_fetch_pipe_release(pipe);
    expect("streamed: nothing leaked", live == base, NULL);

    // A body that breaks part way: what came, then an end that says so.
    fresh();
    fake_answer_t *broke = fake_answer(NULL, "https://a.test/b", 200, "", "abcdefghij");
    broke->piece = 4;
    broke->cut = 6;
    g = run_piped(&(Ask){"https://a.test/page", "https://a.test/b"}, &pipe);
    yonder_fetch_pipe_look(pipe, &st);
    expect("streamed: a break part way ends the pipe badly", st.headed && st.ended && !st.ok && st.unread == 6, NULL);
    expect("streamed: and is a network error, with its reason", g != NULL && !g->ok && g->why[0] != '\0', NULL);
    yonder_fetched_free(g);
    yonder_fetch_pipe_release(pipe);

    // A body that is no body (a 204) and a network error before the head
    // put nothing down the pipe: those answers are whole.
    fresh();
    fake_answer(NULL, "https://a.test/n", 204, "", NULL);
    g = run_piped(&(Ask){"https://a.test/page", "https://a.test/n"}, &pipe);
    expect("streamed: a null body answers whole", g != NULL && g->ok && !g->has_body && !g->streamed &&
           yonder_fetch_pipe_headed(pipe) == NULL, NULL);
    yonder_fetched_free(g);
    yonder_fetch_pipe_release(pipe);
    g = run_piped(&(Ask){"https://a.test/page", "https://a.test/none"}, &pipe);
    expect("streamed: a network error before the head answers whole", g != NULL && !g->ok &&
           yonder_fetch_pipe_headed(pipe) == NULL, NULL);
    yonder_fetched_free(g);
    yonder_fetch_pipe_release(pipe);

    // A body past max_body streams on: the cap is not a streamed body's.
    fresh();
    fake_answer(NULL, "https://a.test/l", 200, "", "0123456789abcdef");
    g = run_piped(&(Ask){"https://a.test/page", "https://a.test/l", .max_body = 8}, &pipe);
    len = 0;
    drain(pipe, 100, text, &len, sizeof(text));
    expect("streamed: a body past max_body streams whole", g != NULL && g->ok && g->body_len == 16 && len == 16 &&
           !memcmp(text, "0123456789abcdef", 16), g ? g->why : NULL);
    yonder_fetched_free(g);
    yonder_fetch_pipe_release(pipe);

    // BACKPRESSURE, on a thread of its own: a body past the window fills it
    // and waits there, reading no further, until the reader takes; then it
    // runs to its end, every byte in order.
    fresh();
    base = live;
    size_t big_len = YONDER_FETCH_PIPE_WINDOW + 4 * 1024 * 1024;
    char *big = malloc(big_len);
    if (big == NULL)
        abort();
    for (size_t i = 0; i < big_len; i++)
        big[i] = (char)('a' + (i * 7 + i / 4096) % 26);
    fake_answer_t *a = fake_answer(NULL, "https://a.test/big", 200, "", big);
    a->body_len = big_len;
    Runner r = {piped_job(&(Ask){"https://a.test/page", "https://a.test/big"}, &pipe), NULL};
    sleeps = 0;
    pthread_t thread;
    if (r.job == NULL || pthread_create(&thread, NULL, runner, &r) != 0)
        abort();
    bool full = window_full(pipe, &st);
    usleep(100 * 1000);
    yonder_fetch_pipe_state_t later;
    yonder_fetch_pipe_look(pipe, &later);
    expect("backpressure: the writer fills the window and waits there",
           full && !later.ended && later.unread == st.unread && later.unread < YONDER_FETCH_PIPE_WINDOW + YONDER_FETCH_PIECE &&
           __atomic_load_n(&sleeps, __ATOMIC_RELAXED) > 0, NULL);
    size_t at = 0;
    bool same = true;
    for (int spins = 0; spins < 100000; spins++) {
        size_t n;
        const uint8_t *bytes = yonder_fetch_pipe_borrow(pipe, YONDER_FETCH_PIPE_CHUNK_MAX, &n);
        if (bytes != NULL) {
            same = same && at + n <= big_len && !memcmp(bytes, big + at, n);
            at += n;
            yonder_fetch_pipe_give_back(pipe, n);
            continue;
        }
        yonder_fetch_pipe_look(pipe, &st);
        if (st.ended && st.unread == 0)
            break;
        usleep(1000);
    }
    pthread_join(thread, NULL);
    yonder_fetched_t *got = r.got;
    expect("backpressure: once taken, every byte in order, and a whole end",
           same && at == big_len && st.ended && st.ok && got != NULL && got->ok && got->body_len == big_len, NULL);
    yonder_fetched_free(got);
    yonder_fetch_release(r.job, NULL);
    yonder_fetch_pipe_release(pipe);
    expect("backpressure: nothing leaked", live == base, NULL);

    // The reader lets go while the writer waits: the writer stops, as a
    // cancelled job does.
    fresh();
    a = fake_answer(NULL, "https://a.test/big", 200, "", big);
    a->body_len = big_len;
    r = (Runner){piped_job(&(Ask){"https://a.test/page", "https://a.test/big"}, &pipe), NULL};
    if (r.job == NULL || pthread_create(&thread, NULL, runner, &r) != 0)
        abort();
    full = window_full(pipe, &st);
    yonder_fetch_pipe_release(pipe);
    pthread_join(thread, NULL);
    got = r.got;
    expect("backpressure: a writer whose reader went stops waiting, and fails",
           full && got != NULL && !got->ok && got->body_len < big_len, NULL);
    yonder_fetched_free(got);
    yonder_fetch_release(r.job, NULL);
    expect("backpressure: the job's release frees the pipe", live == base, NULL);
    free(big);

    // Every allocation failed in turn: the answer is whole and ok, or a
    // network error; a pipe that has the head has its end, and says what
    // the product says; nothing leaks.
    size_t n;
    for (n = 1; n < 400; n++) {
        fresh();
        fake_answer(NULL, "https://a.test/s", 200, "Content-Type: text/plain\r\n", "abcdefghij")->piece = 4;
        base = live;
        allocations = 0;
        fail_at = n;
        g = run_piped(&(Ask){"https://a.test/page", "https://a.test/s"}, &pipe);
        fail_at = 0;
        char name[80];
        if (pipe != NULL) {
            yonder_fetch_pipe_look(pipe, &st);
            len = 0;
            drain(pipe, 100, text, &len, sizeof(text));
            snprintf(name, sizeof(name), "streamed sweep %zu: a head has its end, as the product says", n);
            expect(name, !st.headed || (st.ended && g != NULL && st.ok == g->ok), NULL);
            snprintf(name, sizeof(name), "streamed sweep %zu: a whole end has every byte", n);
            expect(name, !st.ended || !st.ok || (len == 10 && !memcmp(text, "abcdefghij", 10)), NULL);
        }
        yonder_fetched_free(g);
        yonder_fetch_pipe_release(pipe);
        snprintf(name, sizeof(name), "streamed sweep %zu: nothing leaked", n);
        expect(name, live == base, NULL);
        if (allocations < n)
            break;
    }
    expect("streamed sweep reached the end", n < 400, NULL);
}

// A streamed body and the cache: a body under max_body is kept and served
// after; one past it is not kept, and what was kept for the address goes.
static void streamed_cache_cases(const char *page)
{
    fresh();
    fake_answer(NULL, "https://cdn.test/kept.txt", 200, "Cache-Control: max-age=600\r\nAccess-Control-Allow-Origin: *\r\n",
                "kept body")->piece = 3;
    yonder_fetch_pipe_t *pipe;
    yonder_fetched_t *g = run_piped(&(Ask){page, "https://cdn.test/kept.txt"}, &pipe);
    expect("streamed cache: a streamed body is kept for the cache",
           g != NULL && g->ok && g->streamed && g->body != NULL && g->body_len == 9 && !memcmp(g->body, "kept body", 9),
           g ? g->why : NULL);
    yonder_fetched_free(g);
    yonder_fetch_pipe_release(pipe);
    g = run(&(Ask){page, "https://cdn.test/kept.txt"});
    expect("streamed cache: and served from it after", g != NULL && g->ok && g->served == WAY_SERVED_KEPT &&
           g->body_len == 9 && !memcmp(g->body, "kept body", 9), g ? g->why : NULL);
    yonder_fetched_free(g);
    fresh();
    fake_answer(NULL, "https://cdn.test/kept.txt", 200, "Cache-Control: max-age=600\r\nAccess-Control-Allow-Origin: *\r\n",
                "a body past the cap");
    g = run_piped(&(Ask){page, "https://cdn.test/kept.txt", .max_body = 8, .cache_mode = WAY_CACHE_RELOAD}, &pipe);
    expect("streamed cache: a body past max_body keeps no copy", g != NULL && g->ok && g->body == NULL &&
           g->body_len == 19, g ? g->why : NULL);
    yonder_fetched_free(g);
    yonder_fetch_pipe_release(pipe);
    int before = nfake_requests;
    g = run(&(Ask){page, "https://cdn.test/kept.txt"});
    expect("streamed cache: and the old copy went with it", g != NULL && g->served == WAY_SERVED_NETWORK &&
           nfake_requests == before + 1, NULL);
    yonder_fetched_free(g);

    // An unsafe method's answer invalidates the address before its head is
    // published: the page may ask again before the body ends, and a body
    // that then breaks leaves the request a network error.
    fresh();
    fake_answer("GET", "https://a.test/item", 200, "Cache-Control: max-age=600\r\n", "old");
    fake_answer_t *posted = fake_answer("POST", "https://a.test/item", 200, "", "updated, then broken");
    posted->piece = 4;
    posted->cut = 8;
    yonder_fetched_free(run(&(Ask){page, "https://a.test/item"}));
    g = run(&(Ask){page, "https://a.test/item"});
    expect("streamed cache: the GET is kept", g != NULL && g->served == WAY_SERVED_KEPT, g ? g->why : NULL);
    yonder_fetched_free(g);
    g = run_piped(&(Ask){page, "https://a.test/item", "POST", NULL, "x"}, &pipe);
    expect("streamed cache: the POST's body broke part way", g != NULL && !g->ok && g->streamed,
           g ? g->why : NULL);
    yonder_fetched_free(g);
    yonder_fetch_pipe_release(pipe);
    before = nfake_requests;
    g = run(&(Ask){page, "https://a.test/item"});
    expect("streamed cache: the POST's head invalidated the kept GET", g != NULL && g->served == WAY_SERVED_NETWORK &&
           nfake_requests == before + 1, NULL);
    yonder_fetched_free(g);
}

// A media element's first request, whose Range line asks for the whole
// (`bytes=0-`), and the cache: answered from it and kept in it as a plain
// GET is, whether the server answered 200 or with a 206 that is all of it;
// a 206 that is not all of it is never kept, and drops what was.
static void media_cache_cases(const char *page)
{
#define KEPT_FOR "Content-Type: audio/wav\r\nCache-Control: max-age=600\r\n"
    static const struct { const char *name; int32_t status; const char *headers; bool kept; } rows[] = {
        {"a 200", 200, KEPT_FOR, true},
        {"a 206 for all of it", 206, KEPT_FOR "Content-Range: bytes 0-9/10\r\nX-After: 1\r\n", true},
        {"a 206 for its first bytes", 206, KEPT_FOR "Content-Range: bytes 0-9/20\r\n", false},
        {"a 206 for its last bytes", 206, KEPT_FOR "Content-Range: bytes 10-19/20\r\n", false},
        {"a 206 of a length not said", 206, KEPT_FOR "Content-Range: bytes 0-9/*\r\n", false},
        {"a 206 longer than what came", 206, KEPT_FOR "Content-Range: bytes 0-10/11\r\n", false},
        {"a 206 that names no range", 206, KEPT_FOR, false},
    };
    char name[160], url[64];
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
        fresh();
        snprintf(url, sizeof(url), "https://a.test/sound%zu.wav", i);
        fake_answer(NULL, url, rows[i].status, rows[i].headers, "ten bytes.");
        Ask ask = {page, url, .mode = WAY_MODE_NO_CORS, .credentials = WAY_CREDENTIALS_INCLUDE,
                   .headers = "Range: bytes=0-\r\n", .media = true, .video = i % 2 != 0, .range_whole = true};
        yonder_fetch_pipe_t *pipe;
        yonder_fetched_t *g = run_piped(&ask, &pipe);
        snprintf(name, sizeof(name), "media cache: %s is the network's own answer", rows[i].name);
        expect(name, g != NULL && g->ok && g->streamed && g->served == WAY_SERVED_NETWORK &&
                         g->status == rows[i].status && nfake_requests == 1, g ? g->why : NULL);
        yonder_fetched_free(g);
        yonder_fetch_pipe_release(pipe);
        snprintf(name, sizeof(name), "media cache: %s, asked for with its range", rows[i].name);
        expect(name, strstr(fake_requests[0].extra, "Range: bytes=0-\r\n") != NULL && fake_requests[0].identity,
               fake_requests[0].extra);
        snprintf(name, sizeof(name), "media cache: %s, as the element it is for", rows[i].name);
        expect_text(name, field(0, "Sec-Fetch-Dest"), ask.video ? "video" : "audio");

        g = run(&ask);
        snprintf(name, sizeof(name), "media cache: %s is %s", rows[i].name, rows[i].kept ? "kept" : "not kept");
        expect(name, g != NULL && g->ok && nfake_requests == (rows[i].kept ? 1 : 2) &&
                         g->served == (rows[i].kept ? WAY_SERVED_KEPT : WAY_SERVED_NETWORK), g ? g->why : NULL);
        if (rows[i].kept) {
            snprintf(name, sizeof(name), "media cache: %s is served as the whole reply", rows[i].name);
            expect(name, g != NULL && g->status == 200 && g->body_len == 10 && !memcmp(g->body, "ten bytes.", 10) &&
                             has_line(g, "Content-Type: audio/wav\r\n") && strstr(g->headers, "Content-Range") == NULL &&
                             (rows[i].status == 200 || has_line(g, "X-After: 1\r\n")), g ? g->headers : NULL);
        }
        yonder_fetched_free(g);
        // Any other request for the address, with no range, is answered alike.
        g = run(&(Ask){page, url, .credentials = WAY_CREDENTIALS_INCLUDE});
        snprintf(name, sizeof(name), "media cache: %s, to a plain GET after it", rows[i].name);
        expect(name, g != NULL && g->ok &&
                         (g->served == WAY_SERVED_KEPT) == rows[i].kept, g ? g->why : NULL);
        yonder_fetched_free(g);
    }

    // A page's own request with that line is no media element's: a 206 for
    // all of it is not kept.
    fresh();
    fake_answer(NULL, "https://a.test/own.wav", 206, rows[1].headers, "ten bytes.");
    Ask own = {page, "https://a.test/own.wav", .headers = "Range: bytes=0-\r\n"};
    yonder_fetched_free(run(&own));
    yonder_fetched_t *g = run(&own);
    expect("media cache: a page's own bytes=0- is as it was", g != NULL && g->served == WAY_SERVED_NETWORK &&
           nfake_requests == 2, g ? g->why : NULL);
    yonder_fetched_free(g);

    // A stale kept sound is asked about with its validator beside the
    // range; the 304 serves it, and a part instead drops it.
    fresh();
    fake_answer_t *v = fake_answer(NULL, "https://a.test/stale.wav", 200,
                                   "Content-Type: audio/wav\r\nETag: \"s1\"\r\nCache-Control: max-age=0\r\n", "ten bytes.");
    Ask stale = {page, "https://a.test/stale.wav", .mode = WAY_MODE_NO_CORS, .credentials = WAY_CREDENTIALS_INCLUDE,
                 .headers = "Range: bytes=0-\r\n", .media = true, .range_whole = true};
    yonder_fetched_free(run(&stale));
    v->status = 304;
    v->headers = "ETag: \"s1\"\r\nCache-Control: max-age=0\r\n";
    v->body = NULL;
    g = run(&stale);
    expect("media cache: a stale one is asked about, and its 304 serves it whole",
           g != NULL && g->ok && g->served == WAY_SERVED_CONFIRMED && g->status == 200 && g->body_len == 10 &&
               strstr(fake_requests[1].extra, "If-None-Match: \"s1\"\r\n") != NULL &&
               strstr(fake_requests[1].extra, "Range: bytes=0-\r\n") != NULL, g ? g->why : NULL);
    yonder_fetched_free(g);
    v->status = 206;
    v->headers = "Content-Type: audio/wav\r\nETag: \"s2\"\r\nContent-Range: bytes 0-4/20\r\n";
    v->body = "other";
    yonder_fetched_free(run(&stale));
    g = run(&stale);
    expect("media cache: a part of a newer one drops the one that was kept",
           g != NULL && g->served == WAY_SERVED_NETWORK && strstr(fake_requests[3].extra, "If-None-Match") == NULL,
           fake_requests[3].extra);
    yonder_fetched_free(g);
#undef KEPT_FOR
}

static void native_styles(void)
{
    fresh();
    const char *page = "https://a.test/page";
    const char *url = "https://b.test/style.css";
    const char *css = "p { color: blue }";
    fake_answer_t *answer = fake_answer(NULL, url, 200,
        "Content-Type: text/css; charset=utf-8\r\nCache-Control: max-age=60\r\n"
        "ETag: \"style\"\r\nSet-Cookie: private=value\r\n", css);
    Ask ask = {page, url, .mode = WAY_MODE_NO_CORS, .style = true};
    for (int phase = 0; phase < 3; phase++) {
        int before = nfake_requests;
        if (phase == 2) {
            s_epoch += 120;
            answer->status = 304;
            answer->headers = "Cache-Control: max-age=600\r\n";
            answer->body = NULL;
        }
        yonder_fetched_t *g = run(&ask);
        expect("native styles: network, fresh and validated replies retain CSS and opaque verdict",
               g && g->ok && g->status == 200 && g->type == WAY_TYPE_OPAQUE &&
               g->body_len == strlen(css) && !memcmp(g->body, css, strlen(css)) &&
               has_line(g, "Content-Type: text/css; charset=utf-8\r\n") &&
               !has_line(g, "Set-Cookie: private=value\r\n") &&
               g->served == (phase == 0 ? WAY_SERVED_NETWORK : phase == 1 ? WAY_SERVED_KEPT : WAY_SERVED_CONFIRMED),
               g ? g->why : NULL);
        expect("native styles: a fresh reply needs no second request",
               nfake_requests == before + (phase != 1), NULL);
        expect_text("native styles: final URL available to the parser", g ? g->url : NULL, url);
        if (phase == 0) {
            expect_text("native styles: request destination", field(before, "Sec-Fetch-Dest"), "style");
            expect_text("native styles: request Accept", fake_requests[before].accept, "text/css,*/*;q=0.1");
        }
        yonder_fetched_free(g);
    }
    // A script fetch of the same cached reply remains opaque and empty.
    ask.style = false;
    yonder_fetched_t *g = run(&ask);
    expect("native styles: keeping CSS grants no script visibility",
           g && g->ok && g->served == WAY_SERVED_KEPT && g->type == WAY_TYPE_OPAQUE &&
           g->status == 0 && !g->has_body && g->body == NULL && g->headers_len == 0 &&
           g->url && g->url[0] == '\0', g ? g->why : NULL);
    yonder_fetched_free(g);
    ask.style = true;
    ask.mode = WAY_MODE_CORS;
    g = run(&ask);
    expect("native styles: cached or network replies cannot bypass CORS", g && !g->ok, g ? g->why : NULL);
    yonder_fetched_free(g);

    fresh();
    fake_answer(NULL, "https://a.test/start.css", 302, "Location: https://b.test/final.css\r\n", NULL);
    fake_answer(NULL, "https://b.test/final.css", 200, "Content-Type: text/css\r\n", css);
    g = run(&(Ask){page, "https://a.test/start.css", .mode = WAY_MODE_NO_CORS, .style = true});
    expect("native styles: redirected CSS retains the final import base and taint",
           g && g->ok && g->redirected && g->type == WAY_TYPE_OPAQUE &&
           !strcmp(g->url, "https://b.test/final.css"), g ? g->why : NULL);
    yonder_fetched_free(g);
}

static void http_cache_cases(void)
{
    char root[] = "/tmp/fetch_cacheXXXXXX";
    if (mkdtemp(root) == NULL) {
        expect("cache: a temporary directory", false, NULL);
        return;
    }
    char dir[600];
    snprintf(dir, sizeof(dir), "%s/cache", root);
    http_cache = way_cache_open(dir, 16 << 20);
    const char *page = "https://a.test/page";
    char line[256];

    // Kept, then served from the cache with nothing asked; no cookie kept.
    fresh();
    fake_answer(NULL, "https://cdn.test/m.js", 200,
                MODULE_HEAD "Cache-Control: max-age=600\r\nSet-Cookie: sid=secret\r\n", kModule);
    yonder_fetched_t *g = run(&(Ask){page, "https://cdn.test/m.js"});
    expect("cache: a module's first fetch asks the network and keeps the answer",
           g != NULL && g->ok && g->served == WAY_SERVED_NETWORK && nfake_requests == 1, g ? g->why : NULL);
    yonder_fetched_free(g);
    g = run(&(Ask){page, "https://cdn.test/m.js"});
    expect("cache: the next is the kept answer, nothing asked",
           g != NULL && g->ok && g->served == WAY_SERVED_KEPT && nfake_requests == 1 && g->type == WAY_TYPE_CORS &&
               g->body_len == strlen(kModule) && memcmp(g->body, kModule, g->body_len) == 0 &&
               has_line(g, "Content-Type: text/javascript\r\n"), g ? g->why : NULL);
    yonder_fetched_free(g);
    expect("cache: no cookie is kept", !cache_holds_text(dir, "secret"), NULL);

    // A Range request is neither served what is kept nor kept: its answer
    // is a part, and the cache keeps a whole.
    int before = nfake_requests;
    g = run(&(Ask){page, "https://cdn.test/m.js", .headers = "Range: bytes=0-3\r\n"});
    expect("never: a Range request is not served the kept whole",
           g != NULL && g->served == WAY_SERVED_NETWORK && nfake_requests == before + 1, NULL);
    yonder_fetched_free(g);

    // The key: another site's page, and the other credentials, are misses.
    before = nfake_requests;
    g = run(&(Ask){"https://b.test/page", "https://cdn.test/m.js"});
    expect("cache: another site's page asks the network", g != NULL && g->served == WAY_SERVED_NETWORK &&
           nfake_requests == before + 1, NULL);
    yonder_fetched_free(g);
    fake_answer(NULL, "https://a.test/s.js", 200, "Content-Type: text/javascript\r\nCache-Control: max-age=600\r\n",
                kModule);
    yonder_fetched_free(run(&(Ask){page, "https://a.test/s.js"}));
    before = nfake_requests;
    g = run(&(Ask){page, "https://a.test/s.js", .credentials = WAY_CREDENTIALS_OMIT});
    expect("cache: a reply kept for a credentialed request does not answer an anonymous one",
           g != NULL && g->served == WAY_SERVED_NETWORK && nfake_requests == before + 1, NULL);
    yonder_fetched_free(g);

    // A kept reply the live CORS check refuses is a miss, not an error.
    const char refused[] = "Content-Type: text/javascript\r\nAccess-Control-Allow-Origin: https://other.test\r\n";
    way_entry_t e;
    memset(&e, 0, sizeof(e));
    snprintf(e.partition, sizeof(e.partition), "https a.test");
    snprintf(e.url, sizeof(e.url), "https://cdn.test/r.js");
    snprintf(e.final, sizeof(e.final), "https://cdn.test/r.js");
    e.status = 200;
    e.keep.stored = s_epoch;
    e.keep.max_age = 600;
    e.keep.date = e.keep.expires = e.keep.last_modified = -1;
    way_blocks_t refused_blocks = {refused, sizeof(refused) - 1, "", 0, "", 0};
    expect("cache: a reply whose CORS answer is another origin's is planted",
           way_cache_put(http_cache, &e, &refused_blocks, (const uint8_t *)"old", 3), NULL);
    fake_answer(NULL, "https://cdn.test/r.js", 200, MODULE_HEAD, kModule);
    before = nfake_requests;
    g = run(&(Ask){page, "https://cdn.test/r.js"});
    expect("cache: the live CORS check refuses it, and the network answers",
           g != NULL && g->ok && g->served == WAY_SERVED_NETWORK && nfake_requests == before + 1 &&
               g->body_len == strlen(kModule), g ? g->why : NULL);
    yonder_fetched_free(g);

    // Stale: asked about with its validator, below the preflight; the 304,
    // with no CORS header of its own, laid over the kept head and served.
    fake_answer_t *v = fake_answer(NULL, "https://cdn.test/v.js", 200,
                                   MODULE_HEAD "Cache-Control: max-age=60\r\nETag: \"v1\"\r\n", kModule);
    yonder_fetched_free(run(&(Ask){page, "https://cdn.test/v.js"}));
    s_epoch += 120;
    v->status = 304;
    v->reason = "Not Modified";
    v->headers = "ETag: \"v1\"\r\nCache-Control: max-age=600\r\n";
    v->body = NULL;
    before = nfake_requests;
    g = run(&(Ask){page, "https://cdn.test/v.js"});
    expect("cache: a stale reply is asked about with its validator",
           nfake_requests == before + 1 && !strcmp(field(before, "If-None-Match"), "\"v1\"") &&
               strcmp(fake_requests[before].method, "OPTIONS") != 0, NULL);
    expect("cache: its 304 serves the kept body, judged with the kept CORS head",
           g != NULL && g->ok && g->served == WAY_SERVED_CONFIRMED && g->body_len == strlen(kModule) &&
               memcmp(g->body, kModule, g->body_len) == 0, g ? g->why : NULL);
    yonder_fetched_free(g);
    g = run(&(Ask){page, "https://cdn.test/v.js"});
    expect("cache: and its freshness started again", g != NULL && g->served == WAY_SERVED_KEPT &&
           nfake_requests == before + 1, NULL);
    yonder_fetched_free(g);

    // What a worker needs to know of a kept reply (way/cache.h): one that
    // named no policy may name one in its 304, which this job does not read.
    const way_cache_key_t policed = {"https a.test", false, "https://cdn.test/v.js"};
    uint8_t *kept_body = NULL;
    size_t kept_len = 0;
    way_blocks_t kept_blocks;
    bool noted = way_cache_find(http_cache, &policed, &e, &kept_body, &kept_len, &kept_blocks, 1 << 20) &&
                 (e.no_policy = true, way_cache_put(http_cache, &e, &kept_blocks, kept_body, kept_len));
    os64_free(kept_body);
    s_epoch += 1200;
    v->headers = "ETag: \"v1\"\r\nCache-Control: max-age=600\r\n"
                 "Content-Security-Policy: require-trusted-types-for 'script'\r\n";
    g = run(&(Ask){page, "https://cdn.test/v.js"});
    bool confirmed = g != NULL && g->served == WAY_SERVED_CONFIRMED;
    yonder_fetched_free(g);
    kept_body = NULL;
    expect("cache: a reply said to name no policy is not said to once a 304 confirmed it here",
           noted && confirmed &&
               way_cache_find(http_cache, &policed, &e, &kept_body, &kept_len, &kept_blocks, 1 << 20) && !e.no_policy,
           NULL);
    os64_free(kept_body);

    // A page and its worker ask for one address with different hints: a
    // reply kept for one is the other's when its Vary names no hint, and is
    // kept for neither when it does.
    for (int first = 0; first < 2; first++) {
        const char *plain = first ? "https://cdn.test/wk1.js" : "https://cdn.test/wk0.js";
        const char *varied = first ? "https://cdn.test/wv1.js" : "https://cdn.test/wv0.js";
        fake_answer(NULL, plain, 200, MODULE_HEAD "Cache-Control: max-age=600\r\n", kModule);
        fake_answer(NULL, varied, 200, MODULE_HEAD "Vary: sec-ch-ua\r\nCache-Control: max-age=600\r\n", kModule);
        before = nfake_requests;
        yonder_fetched_free(run(&(Ask){page, plain, .identity = &kWho, .worker = first != 0}));
        g = run(&(Ask){page, plain, .identity = &kWho, .worker = first == 0});
        expect("cache: a page and its worker share a kept reply",
               g != NULL && g->served == WAY_SERVED_KEPT && nfake_requests == before + 1, NULL);
        yonder_fetched_free(g);
        before = nfake_requests;
        yonder_fetched_free(run(&(Ask){page, varied, .identity = &kWho, .worker = first != 0}));
        g = run(&(Ask){page, varied, .identity = &kWho, .worker = first == 0});
        expect("cache: one that varies on a hint is asked for by each",
               g != NULL && g->served == WAY_SERVED_NETWORK && nfake_requests == before + 2, NULL);
        yonder_fetched_free(g);
        expect_text("cache: with the hints when the page asks", field(before + first, "sec-ch-ua"),
                    "\"Fixture\";v=\"1\"");
        expect_text("cache: and without when the worker does", field(before + 1 - first, "sec-ch-ua"), "");
    }

    // Vary: on Origin, kept and held to it; on a header the job cannot say,
    // not kept.
    fake_answer(NULL, "https://cdn.test/o.js", 200,
                "Content-Type: text/javascript\r\nAccess-Control-Allow-Origin: https://a.test\r\nVary: Origin\r\n"
                "Cache-Control: max-age=600\r\n", kModule);
    yonder_fetched_free(run(&(Ask){page, "https://cdn.test/o.js"}));
    g = run(&(Ask){page, "https://cdn.test/o.js"});
    expect("cache: a reply that varies on Origin is kept for that origin",
           g != NULL && g->served == WAY_SERVED_KEPT, NULL);
    yonder_fetched_free(g);
    fake_answer(NULL, "https://cdn.test/u.js", 200, MODULE_HEAD "Vary: User-Agent\r\nCache-Control: max-age=600\r\n",
                kModule);
    yonder_fetched_free(run(&(Ask){page, "https://cdn.test/u.js"}));
    g = run(&(Ask){page, "https://cdn.test/u.js"});
    expect("cache: one that varies on what the browser adds is not kept",
           g != NULL && g->served == WAY_SERVED_NETWORK, NULL);
    yonder_fetched_free(g);

    // Codex #425 rd1. An entry way_fetch_whole kept has no head: a script's
    // request does not take it, and the answer it keeps replaces it. Kept
    // first by a script's request, for its key, and put back headless. Same
    // origin, so no CORS check stands in for the missing head.
    fake_answer(NULL, "https://a.test/plain.js", 200, MODULE_HEAD "Cache-Control: max-age=600\r\n", kModule);
    g = run(&(Ask){page, "https://a.test/plain.js"});
    char plain_partition[WAY_PARTITION_MAX];
    snprintf(plain_partition, sizeof(plain_partition), "https a.test");
    bool plain_kept = g != NULL && g->ok && g->served == WAY_SERVED_NETWORK;
    yonder_fetched_free(g);
    way_entry_t plain;
    uint8_t *plain_body = NULL;
    size_t plain_len = 0;
    bool plain_found = false;
    for (int cred = 0; cred < 2 && !plain_found; cred++) {
        const way_cache_key_t k = {plain_partition, cred == 1, "https://a.test/plain.js"};
        plain_found = way_cache_find(http_cache, &k, &plain, &plain_body, &plain_len, NULL, 1 << 20);
    }
    expect("headless: an entry is put back as way_fetch_whole keeps one, with no head",
           plain_kept && plain_found && way_cache_put(http_cache, &plain, NULL, plain_body, plain_len), NULL);
    os64_free(plain_body);
    before = nfake_requests;
    g = run(&(Ask){page, "https://a.test/plain.js"});
    expect("headless: a script's request asks the network over it, and has its headers",
           g != NULL && g->ok && g->served == WAY_SERVED_NETWORK && nfake_requests == before + 1 &&
               has_line(g, "Content-Type: text/javascript\r\n"), g ? g->why : NULL);
    yonder_fetched_free(g);
    g = run(&(Ask){page, "https://a.test/plain.js"});
    expect("headless: and what it kept answers the next", g != NULL && g->served == WAY_SERVED_KEPT &&
           has_line(g, "Content-Type: text/javascript\r\n"), NULL);
    yonder_fetched_free(g);

    // A redirect from a stale entry: the entry's validator stays on its own
    // address, never the hop it is sent on to.
    fake_answer_t *moved = fake_answer(NULL, "https://cdn.test/moved.js", 200,
                                       MODULE_HEAD "Cache-Control: max-age=60\r\nETag: \"m1\"\r\n", kModule);
    yonder_fetched_free(run(&(Ask){page, "https://cdn.test/moved.js"}));
    s_epoch += 120;
    moved->status = 302;
    moved->reason = "Found";
    moved->headers = "Location: https://other.test/moved.js\r\nAccess-Control-Allow-Origin: *\r\n";
    moved->body = NULL;
    fake_answer(NULL, "https://other.test/moved.js", 200, MODULE_HEAD, kModule);
    before = nfake_requests;
    g = run(&(Ask){page, "https://cdn.test/moved.js"});
    int hop = -1;
    for (int i = before; i < nfake_requests; i++)
        if (strcmp(fake_requests[i].url, "https://other.test/moved.js") == 0)
            hop = i;
    expect("redirect: the stale entry's validator goes to its own address",
           !strcmp(field(before, "If-None-Match"), "\"m1\""), NULL);
    expect("redirect: and not to the hop it is sent on to",
           g != NULL && g->ok && g->redirected && hop >= 0 && field(hop, "If-None-Match")[0] == '\0', g ? g->why : NULL);
    yonder_fetched_free(g);

    // A default-mode request with a precondition of the page's own is
    // no-store: the server judges it.
    fake_answer(NULL, "https://a.test/state.json", 200,
                "Content-Type: application/json\r\nCache-Control: max-age=600\r\nETag: \"current\"\r\n", "{}");
    yonder_fetched_free(run(&(Ask){page, "https://a.test/state.json"}));
    before = nfake_requests;
    g = run(&(Ask){page, "https://a.test/state.json", .headers = "If-Match: \"old\"\r\n"});
    expect("preconditions: a request carrying one is not answered from the cache",
           g != NULL && g->served == WAY_SERVED_NETWORK && nfake_requests == before + 1 &&
               !strcmp(field(before, "If-Match"), "\"old\""), g ? g->why : NULL);
    yonder_fetched_free(g);
    g = run(&(Ask){page, "https://a.test/state.json"});
    expect("preconditions: one without is", g != NULL && g->served == WAY_SERVED_KEPT, NULL);
    yonder_fetched_free(g);

    // Codex #425 rd2. A reload whose answer may not be kept drops what was
    // kept, though a reload does not read it.
    fake_answer_t *rl = fake_answer(NULL, "https://a.test/reloaded.json", 200,
                                    "Content-Type: application/json\r\nCache-Control: max-age=600\r\n", "old");
    yonder_fetched_free(run(&(Ask){page, "https://a.test/reloaded.json"}));
    rl->headers = "Content-Type: application/json\r\nCache-Control: no-store\r\n";
    rl->body = "new";
    yonder_fetched_free(run(&(Ask){page, "https://a.test/reloaded.json", .cache_mode = WAY_CACHE_RELOAD}));
    before = nfake_requests;
    g = run(&(Ask){page, "https://a.test/reloaded.json"});
    expect("reload: an answer it may not keep drops the one kept before",
           g != NULL && g->served == WAY_SERVED_NETWORK && nfake_requests == before + 1 && g->body_len == 3 &&
               memcmp(g->body, "new", 3) == 0, g ? g->why : NULL);
    yonder_fetched_free(g);

    // Repeated lines a reply varies on are one list: a request differing in
    // the second is another request.
    fake_answer(NULL, "https://a.test/listed.json", 200,
                "Content-Type: application/json\r\nVary: X-Test\r\nCache-Control: max-age=600\r\n", "{}");
    yonder_fetched_free(run(&(Ask){page, "https://a.test/listed.json", .headers = "X-Test: same\r\nX-Test: one\r\n"}));
    before = nfake_requests;
    g = run(&(Ask){page, "https://a.test/listed.json", .headers = "X-Test: same\r\nX-Test: two\r\n"});
    expect("vary: a request differing in a repeated line is not served the kept reply",
           g != NULL && g->served == WAY_SERVED_NETWORK && nfake_requests == before + 1, g ? g->why : NULL);
    yonder_fetched_free(g);
    g = run(&(Ask){page, "https://a.test/listed.json", .headers = "X-Test: same\r\nX-Test: two\r\n"});
    expect("vary: one sending the same lines is", g != NULL && g->served == WAY_SERVED_KEPT, NULL);
    yonder_fetched_free(g);

    // A successful unsafe request invalidates what was kept for its address.
    fake_answer_t *posted = fake_answer(NULL, "https://a.test/item.json", 200,
                                        "Content-Type: application/json\r\nCache-Control: max-age=600\r\n", "v1");
    yonder_fetched_free(run(&(Ask){page, "https://a.test/item.json"}));
    posted->body = "v2";
    yonder_fetched_free(run(&(Ask){page, "https://a.test/item.json", "POST", "Content-Type: text/plain\r\n", "x"}));
    before = nfake_requests;
    g = run(&(Ask){page, "https://a.test/item.json"});
    expect("unsafe: after a POST that worked, the address's kept reply is gone",
           g != NULL && g->served == WAY_SERVED_NETWORK && nfake_requests == before + 1 && g->body_len == 2 &&
               memcmp(g->body, "v2", 2) == 0, g ? g->why : NULL);
    yonder_fetched_free(g);

    // A request asking no-cache is asked about, however fresh the kept reply.
    fake_answer_t *nc = fake_answer(NULL, "https://a.test/live.json", 200,
                                    "Content-Type: application/json\r\nCache-Control: max-age=600\r\nETag: \"l1\"\r\n",
                                    "old");
    yonder_fetched_free(run(&(Ask){page, "https://a.test/live.json"}));
    nc->headers = "Content-Type: application/json\r\nCache-Control: max-age=600\r\nETag: \"l2\"\r\n";
    nc->body = "new";
    before = nfake_requests;
    g = run(&(Ask){page, "https://a.test/live.json", .headers = "Cache-Control: no-cache\r\n"});
    expect("no-cache: a request asking it reaches the server over a fresh kept reply",
           g != NULL && g->ok && nfake_requests == before + 1 && g->body_len == 3 && memcmp(g->body, "new", 3) == 0 &&
               !strcmp(field(before, "If-None-Match"), "\"l1\""), g ? g->why : NULL);
    yonder_fetched_free(g);
    before = nfake_requests;
    g = run(&(Ask){page, "https://a.test/live.json", .headers = "Pragma: no-cache\r\n"});
    expect("no-cache: and so does one sending Pragma no-cache alone", g != NULL && nfake_requests == before + 1, NULL);
    yonder_fetched_free(g);

    // Codex #425 rd3. A header not sent and one sent empty are two requests
    // to a reply that varies on it.
    fake_answer(NULL, "https://a.test/empty.json", 200,
                "Content-Type: application/json\r\nVary: X-Test\r\nCache-Control: max-age=600\r\n", "{}");
    yonder_fetched_free(run(&(Ask){page, "https://a.test/empty.json"}));
    before = nfake_requests;
    g = run(&(Ask){page, "https://a.test/empty.json", .headers = "X-Test: \r\n"});
    expect("vary: a request sending empty what the kept one did not send is not served it",
           g != NULL && g->served == WAY_SERVED_NETWORK && nfake_requests == before + 1, g ? g->why : NULL);
    yonder_fetched_free(g);

    // A 304 that sends a readable line a kept reply had omitted: the line is
    // the 304's now, and what it exposes is exposed.
    fake_answer_t *ex = fake_answer(NULL, "https://cdn.test/exposed.json", 200,
                                    MODULE_HEAD "Cache-Control: max-age=60\r\nETag: \"x1\"\r\nX-Token: secret\r\n",
                                    "{}");
    ex->omitted = "Access-Control-Expose-Headers\r\n";
    g = run(&(Ask){page, "https://cdn.test/exposed.json"});
    expect("omitted: an expose list too long to read exposes nothing",
           g != NULL && g->ok && !has_line(g, "X-Token: secret\r\n"), g ? g->why : NULL);
    yonder_fetched_free(g);
    s_epoch += 120;
    ex->status = 304;
    ex->reason = "Not Modified";
    ex->headers = "ETag: \"x1\"\r\nCache-Control: max-age=60\r\nAccess-Control-Expose-Headers: X-Token\r\n";
    ex->omitted = NULL;
    ex->body = NULL;
    g = run(&(Ask){page, "https://cdn.test/exposed.json"});
    expect("omitted: a 304 sending it readable exposes what it names",
           g != NULL && g->served == WAY_SERVED_CONFIRMED && has_line(g, "X-Token: secret\r\n"), g ? g->why : NULL);
    yonder_fetched_free(g);
    g = run(&(Ask){page, "https://cdn.test/exposed.json"});
    expect("omitted: and so does the kept reply after it",
           g != NULL && g->served == WAY_SERVED_KEPT && has_line(g, "X-Token: secret\r\n"), g ? g->why : NULL);
    yonder_fetched_free(g);

    // Codex #425 rd4. A 304 repeating the Vary an entry was kept under
    // confirms it, its compiled form beside it kept.
    fake_answer_t *vo = fake_answer(NULL, "https://cdn.test/origin.js", 200,
                                    "Content-Type: text/javascript\r\nAccess-Control-Allow-Origin: https://a.test\r\n"
                                    "Vary: Origin\r\nCache-Control: max-age=60\r\nETag: \"o1\"\r\n", kModule);
    g = run(&(Ask){page, "https://cdn.test/origin.js", .module = true});
    bool vo_kept = g != NULL && g->bytecode != NULL && keep_where(g->bytecode, "origin-blob");
    yonder_fetched_free(g);
    s_epoch += 120;
    vo->status = 304;
    vo->reason = "Not Modified";
    vo->headers = "ETag: \"o1\"\r\nVary: Origin\r\nCache-Control: max-age=600\r\n";
    vo->body = NULL;
    g = run(&(Ask){page, "https://cdn.test/origin.js", .module = true});
    expect("vary: a 304 repeating Vary: Origin confirms the entry, its blob with it",
           vo_kept && g != NULL && g->served == WAY_SERVED_CONFIRMED && blob_is(g, "origin-blob"), g ? g->why : NULL);
    yonder_fetched_free(g);
    before = nfake_requests;
    g = run(&(Ask){page, "https://cdn.test/origin.js", .module = true});
    expect("vary: and it is fresh again", g != NULL && g->served == WAY_SERVED_KEPT && nfake_requests == before &&
           blob_is(g, "origin-blob"), g ? g->why : NULL);
    yonder_fetched_free(g);

    // only-if-cached with no cache: a network error, nothing asked.
    way_cache_t *saved = http_cache;
    http_cache = NULL;
    before = nfake_requests;
    g = run(&(Ask){page, "https://a.test/state.json", .cache_mode = WAY_CACHE_ONLY_IF_CACHED});
    expect("only-if-cached: with no cache, a network error and nothing asked",
           g != NULL && !g->ok && nfake_requests == before, NULL);
    yonder_fetched_free(g);
    http_cache = saved;

    // Vary on what the page sends: a different value is a miss, the kept
    // one's a hit.
    fake_answer(NULL, "https://cdn.test/acc.js", 200, MODULE_HEAD "Vary: Accept\r\nCache-Control: max-age=600\r\n",
                kModule);
    yonder_fetched_free(run(&(Ask){page, "https://cdn.test/acc.js", .headers = "Accept: text/a\r\n"}));
    g = run(&(Ask){page, "https://cdn.test/acc.js", .headers = "Accept: text/b\r\n"});
    expect("cache: a request whose Vary'd value differs is not served the kept reply",
           g != NULL && g->ok && g->served == WAY_SERVED_NETWORK, g ? g->why : NULL);
    yonder_fetched_free(g);
    g = run(&(Ask){page, "https://cdn.test/acc.js", .headers = "Accept: text/b\r\n"});
    expect("cache: one whose value matches is", g != NULL && g->served == WAY_SERVED_KEPT, g ? g->why : NULL);
    yonder_fetched_free(g);

    // The cache modes (SCRIPT_CACHE.md § 5).
    fake_answer_t *m = fake_answer(NULL, "https://cdn.test/n.js", 200,
                                   MODULE_HEAD "Cache-Control: max-age=600\r\nETag: \"n1\"\r\n", kModule);
    yonder_fetched_free(run(&(Ask){page, "https://cdn.test/n.js", .cache_mode = WAY_CACHE_NO_STORE}));
    g = run(&(Ask){page, "https://cdn.test/n.js"});
    expect("modes: no-store keeps nothing", g != NULL && g->served == WAY_SERVED_NETWORK, NULL);
    yonder_fetched_free(g);
    g = run(&(Ask){page, "https://cdn.test/n.js", .cache_mode = WAY_CACHE_NO_STORE});
    expect("modes: and reads nothing", g != NULL && g->served == WAY_SERVED_NETWORK, NULL);
    yonder_fetched_free(g);
    g = run(&(Ask){page, "https://cdn.test/n.js", .cache_mode = WAY_CACHE_RELOAD});
    expect("modes: reload asks the network over a fresh reply", g != NULL && g->served == WAY_SERVED_NETWORK, NULL);
    yonder_fetched_free(g);
    before = nfake_requests;
    m->status = 304;
    m->reason = "Not Modified";
    m->headers = "ETag: \"n1\"\r\n";
    m->body = NULL;
    g = run(&(Ask){page, "https://cdn.test/n.js", .cache_mode = WAY_CACHE_NO_CACHE});
    expect("modes: no-cache asks about even a fresh reply",
           g != NULL && g->served == WAY_SERVED_CONFIRMED && !strcmp(field(before, "If-None-Match"), "\"n1\""),
           g ? g->why : NULL);
    yonder_fetched_free(g);
    s_epoch += 100000;
    before = nfake_requests;
    g = run(&(Ask){page, "https://cdn.test/n.js", .cache_mode = WAY_CACHE_FORCE_CACHE});
    expect("modes: force-cache serves a stale reply without asking",
           g != NULL && g->served == WAY_SERVED_KEPT && nfake_requests == before, NULL);
    yonder_fetched_free(g);
    g = run(&(Ask){page, "https://cdn.test/n.js", .cache_mode = WAY_CACHE_ONLY_IF_CACHED});
    expect("modes: only-if-cached serves it too", g != NULL && g->served == WAY_SERVED_KEPT && nfake_requests == before,
           NULL);
    yonder_fetched_free(g);
    g = run(&(Ask){page, "https://cdn.test/never.js", .cache_mode = WAY_CACHE_ONLY_IF_CACHED});
    expect("modes: and a miss is a network error, nothing asked",
           g != NULL && !g->ok && nfake_requests == before && strstr(g->why, "only-if-cached") != NULL, NULL);
    yonder_fetched_free(g);

    // Never kept: a POST, an opaque answer, an answer reached by a redirect.
    fake_answer(NULL, "https://cdn.test/p", 200, MODULE_HEAD "Cache-Control: max-age=600\r\n", "posted");
    yonder_fetched_free(run(&(Ask){page, "https://cdn.test/p", "POST", "Content-Type: text/plain\r\n", "x"}));
    g = run(&(Ask){page, "https://cdn.test/p", "POST", "Content-Type: text/plain\r\n", "x"});
    expect("never: a POST", g != NULL && g->served == WAY_SERVED_NETWORK, NULL);
    yonder_fetched_free(g);
    fake_answer(NULL, "https://cdn.test/q.js", 200, "Cache-Control: max-age=600\r\n", kModule);
    yonder_fetched_free(run(&(Ask){page, "https://cdn.test/q.js", .mode = WAY_MODE_NO_CORS}));
    g = run(&(Ask){page, "https://cdn.test/q.js", .mode = WAY_MODE_NO_CORS});
    expect("never: an opaque answer", g != NULL && g->type == WAY_TYPE_OPAQUE && g->served == WAY_SERVED_NETWORK,
           NULL);
    yonder_fetched_free(g);
    fake_answer(NULL, "https://cdn.test/from.js", 301,
                "Location: https://cdn.test/to.js\r\nAccess-Control-Allow-Origin: *\r\n", NULL);
    fake_answer(NULL, "https://cdn.test/to.js", 200, MODULE_HEAD "Cache-Control: max-age=600\r\n", kModule);
    g = run(&(Ask){page, "https://cdn.test/from.js"});
    expect("never: a redirected answer arrives", g != NULL && g->ok && g->redirected, g ? g->why : NULL);
    yonder_fetched_free(g);
    g = run(&(Ask){page, "https://cdn.test/from.js"});
    expect("never: an answer reached by a redirect", g != NULL && g->ok && g->served == WAY_SERVED_NETWORK,
           g ? g->why : NULL);
    yonder_fetched_free(g);

    native_styles();
    cache_revalidation_vary(page);
    cache_unsafe_redirects(page);
    fresh();
    module_bytecode_cases(page);
    streamed_cache_cases(page);
    media_cache_cases(page);
    cache_sweep(page, SWEEP_STORE);
    cache_sweep(page, SWEEP_KEPT);
    cache_sweep(page, SWEEP_CONFIRMED);

    way_cache_close(http_cache);
    http_cache = NULL;
    snprintf(line, sizeof(line), "rm -rf '%s'", root);
    if (system(line) != 0)
        expect("cache: the temporary directory is removed", false, root);
}

int main(void)
{
    cookie_room();
    who_is_asking();
    how_it_asks();
    same_origin();
    cross_origin();
    preflights();
    preflight_cleared_across_a_taint();
    redirects();
    net_record_messages();
    opaque_and_refusals();
    native_images();
    data_and_limits();
    fields();
    sweep();
    sweep_once();
    pipe_cases();
    streamed_cases();
    http_cache_cases();
    way_jar_free(jar);
    way_preflight_free(cache);
    expect("nothing leaked", live == 0, NULL);
    printf("fetch job: %d checks, %d failed\n", checks, failures);
    return failures != 0 ? 1 : 0;
}
