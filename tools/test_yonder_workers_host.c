// Drive yonder's dedicated workers (userland/apps/yonder/worker.c) on the
// host: the window's side on this thread, the workers on real threads of
// their own, under ASan and UBSan and then ThreadSanitizer
// (tools/test_yonder_workers_host.sh).
//
// Beneath worker.c, libjs and libdom are stand-ins: a worker's "script" is
// one word saying what its run does (echo what it is sent, throw, close
// itself, run over its budget, spin until it is cancelled), so every path a
// worker can end by is reached without an engine. What is proved is
// worker.c's own: its records' states, its inboxes, its threads, the end
// it writes and the lines it says, and that the window and a worker never
// touch the same memory unordered.
#define _GNU_SOURCE
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "bitmap_decode.h"
#include "dom/workers.h"
#include "fetch_pipe.h"
#include "host_bell.h"
#include "host_thread.h"
#include "os64/js.h"
#include "os64/js_engine.h"
#include "os64/os64.h"
#include "os64/thread.h"
#include "scripts.h"
#include "ticker.h"
#include "tls/tls.h"
#include "way/csp.h"
#include "worker.h"

static int s_checks, s_failed;
static void check(bool ok, const char *what)
{
    __atomic_add_fetch(&s_checks, 1, __ATOMIC_RELAXED);
    if (!ok) {
        __atomic_add_fetch(&s_failed, 1, __ATOMIC_RELAXED);
        fprintf(stderr, "FAIL: %s\n", what);
    }
}

static uint64_t now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

// ── libos64 and yonder, beneath ─────────────────────────────────────────

void *os64_malloc(size_t n) { return malloc(n); }
void *os64_calloc(size_t n, size_t size) { return calloc(n, size); }
void os64_free(void *p) { free(p); }
void *os64_memset(void *d, int c, size_t n) { return memset(d, c, n); }
void *os64_memcpy(void *d, const void *s, size_t n) { return n ? memcpy(d, s, n) : d; }
void *os64_memmove(void *d, const void *s, size_t n) { return n ? memmove(d, s, n) : d; }
int os64_memcmp(const void *a, const void *b, size_t n) { return n ? memcmp(a, b, n) : 0; }
size_t os64_strlen(const char *s) { return strlen(s); }
bool os64_streq(const char *a, const char *b) { return strcmp(a, b) == 0; }
size_t os64_strcopy(char *dst, size_t cap, const char *src)
{
    size_t n = strlen(src);
    if (cap != 0) {
        size_t k = n < cap - 1 ? n : cap - 1;
        memcpy(dst, src, k);
        dst[k] = '\0';
    }
    return n;
}
int32_t os64_snprintf(char *out, size_t cap, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(out, cap, fmt, ap);
    va_end(ap);
    return n;
}
int64_t os64_micros(void) { return (int64_t)now_us(); }
int64_t os64_sleep(uint64_t ms)
{
    usleep((useconds_t)(ms * 1000u));
    return 0;
}
void os64_yield(void) { sched_yield(); }
int64_t os64_close(int32_t handle)
{
    check(host_thread_close(handle), "a closed handle is a worker's thread");
    return 0;
}
bool os64_tls_entropy(void *out, size_t length)
{
    memset(out, 0x5a, length);
    return true;
}
uint64_t yonder_now_us(void) { return now_us(); }
// The reads made on threads other than the one that marked itself the
// window's (case_order).
static __thread bool t_window;
static unsigned s_thread_reads;
uint64_t yonder_now_ms(void)
{
    if (!t_window)
        __atomic_add_fetch(&s_thread_reads, 1, __ATOMIC_RELAXED);
    return now_us() / 1000u;
}
size_t yonder_script_stack_limit(size_t stack) { return stack - (256u << 10); }

// ── libjs and libdom, stood in for ──────────────────────────────────────

typedef enum { RUN_QUIET, RUN_ECHO, RUN_THROW, RUN_CLOSE, RUN_BUDGET, RUN_SPIN, RUN_FETCH, RUN_PORT, RUN_ORDER } RunMode;

// A "fetch" worker's requests: their binding tokens, 1 to FETCHES.
#define FETCHES 3u

struct os64_js_runtime {
    int cancelled;      // os64_js_cancel's, from the window's thread
    os64_dom_t *dom;
    bool threw;
};

struct os64_dom {
    os64_dom_workers_t provider;
    os64_dom_network_t network;
    os64_dom_link_t token;
    os64_js_runtime_t *runtime;     // NULL once the runtime is destroyed
    RunMode mode;
    bool closed;
    uint64_t ids[FETCHES + 1];      // a "fetch" worker's: each request's id from start, by token
    uint32_t waiting;               // the tokens whose answers are owed, a bit each
    uint32_t own;                   // a "port" worker's lane, given by its link
    uint32_t owed;                  // a lane whose close it owes, 0 for none
    bool revoked;                   // its blob URLs revoked (os64_dom_blob_revoke_own)
    uint64_t timer;                 // an "order" worker's queued timer, by its number; 0 for none
    bool deaf;                      // a "deaf" worker's: a message nobody hears is queued at each news
    uint64_t unheard;               // that message, by its number; 0 for none
};

// How far case_order's page has come, for its worker to wait on.
static int s_order;
static void order_wait(int step)
{
    uint64_t deadline = now_us() + 10u * 1000000u;
    while (__atomic_load_n(&s_order, __ATOMIC_ACQUIRE) < step && now_us() < deadline)
        usleep(200);
}

static int s_runtimes, s_doms, s_stores, s_spinning;
static int s_echoed;    // echoes an "echo" worker has posted back
static int s_runtime_refuse, s_binding_refuse;
static size_t s_runtime_memory, s_runtime_stack;
// Counts that only grow: runtimes and bindings made, and messages a binding
// was handed.
static int s_runtimes_made, s_doms_made, s_delivered;

// Where a worker's thread is kept until the case lets it go, so that the
// window's side acts while the thread is exactly there: before its
// function (host_thread_hold), its runtime made and not yet looked at, its
// script at its end, or about to take its next task.
typedef enum { HOLD_NOWHERE, HOLD_BIRTH, HOLD_RUNTIME, HOLD_SCRIPT, HOLD_TASK } HoldPlace;
static int s_hold;      // the HoldPlace in force
static int s_held;      // threads hold_here keeps now

static void hold_here(HoldPlace place)
{
    if (__atomic_load_n(&s_hold, __ATOMIC_ACQUIRE) != (int)place)
        return;
    __atomic_add_fetch(&s_held, 1, __ATOMIC_ACQ_REL);
    while (__atomic_load_n(&s_hold, __ATOMIC_ACQUIRE) == (int)place)
        usleep(200);
    __atomic_sub_fetch(&s_held, 1, __ATOMIC_ACQ_REL);
}

static void hold_at(HoldPlace place)
{
    host_thread_hold(place == HOLD_BIRTH);
    __atomic_store_n(&s_hold, (int)place, __ATOMIC_RELEASE);
}

os64_js_status_t os64_js_create_with_teardown(const os64_js_config_t *config, os64_js_teardown_policy_t policy,
                                              const char *caller_abi, os64_js_runtime_t **out,
                                              os64_js_outcome_t *outcome)
{
    (void)policy;
    (void)caller_abi;
    memset(outcome, 0, sizeof(*outcome));
    *out = NULL;
    if (__atomic_exchange_n(&s_runtime_refuse, 0, __ATOMIC_ACQ_REL))
        return OS64_JS_HOST_FAILURE;
    __atomic_store_n(&s_runtime_memory, config->limits.memory_bytes, __ATOMIC_RELAXED);
    __atomic_store_n(&s_runtime_stack, config->limits.stack_bytes, __ATOMIC_RELAXED);
    *out = calloc(1, sizeof(**out));
    __atomic_add_fetch(&s_runtimes, 1, __ATOMIC_ACQ_REL);
    __atomic_add_fetch(&s_runtimes_made, 1, __ATOMIC_ACQ_REL);
    hold_here(HOLD_RUNTIME);
    return OS64_JS_OK;
}

void os64_js_destroy_report(os64_js_runtime_t *runtime, os64_js_teardown_report_t *report)
{
    if (report != NULL)
        memset(report, 0, sizeof(*report));
    if (runtime == NULL)
        return;
    if (runtime->dom != NULL)
        runtime->dom->runtime = NULL;
    free(runtime);
    __atomic_sub_fetch(&s_runtimes, 1, __ATOMIC_ACQ_REL);
}

void os64_js_cancel(os64_js_runtime_t *runtime)
{
    __atomic_store_n(&runtime->cancelled, 1, __ATOMIC_RELEASE);
}

size_t os64_js_heap_peak(const os64_js_runtime_t *runtime)
{
    (void)runtime;
    return (size_t)3 << 20;
}

os64_js_status_t os64_js_install_output_lines(os64_js_runtime_t *runtime, int32_t handle, uint32_t names,
                                              const char *prefix, os64_js_outcome_t *outcome)
{
    (void)runtime;
    (void)handle;
    (void)names;
    check(strncmp(prefix, "[worker ", 8) == 0, "a worker's console lines carry its prefix");
    memset(outcome, 0, sizeof(*outcome));
    return OS64_JS_OK;
}

os64_js_status_t os64_js_install_intl(os64_js_runtime_t *runtime, const char *locale, os64_js_outcome_t *outcome)
{
    (void)runtime;
    (void)locale;
    memset(outcome, 0, sizeof(*outcome));
    return OS64_JS_OK;
}

os64_js_status_t os64_js_drain_jobs(os64_js_runtime_t *runtime, uint64_t slice_jobs, os64_js_outcome_t *outcome)
{
    (void)runtime;
    (void)slice_jobs;
    memset(outcome, 0, sizeof(*outcome));
    return OS64_JS_OK;
}

// What the stand-in's binding tells its page: a line, as a message.
static void tell_page(os64_dom_t *dom, const char *fmt, ...)
{
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    uint8_t *pack = malloc((size_t)n);
    memcpy(pack, line, (size_t)n);
    os64_dom_link_ask_t ask = {.verb = OS64_DOM_LINK_POST, .pack = pack, .pack_length = (size_t)n};
    if (dom->provider.link(dom->provider.opaque, dom->token, &ask) != OS64_DOM_LINK_OK)
        free(pack);
}

static os64_dom_request_t request_of(const char *url, const char *body)
{
    return (os64_dom_request_t){.url = url, .method = "POST", .headers = "x-a: 1\r\n", .headers_length = 8,
                                .body = body, .body_length = body != NULL ? strlen(body) : 0,
                                .referrer = "http://test/w.js"};
}

// "fetch": FETCHES requests out, each answered later as a task.
static void fetch_start(os64_dom_t *dom)
{
    dom->mode = RUN_FETCH;
    for (uint32_t token = 1; token <= FETCHES; token++) {
        char url[32];
        snprintf(url, sizeof(url), "http://test/r%u", token);
        os64_dom_request_t q = request_of(url, "body");
        dom->ids[token] = dom->network.start(dom->network.opaque, &q, token);
        check(dom->ids[token] != 0, "a worker's request is started");
        dom->waiting |= 1u << token;
    }
}

// The task's stop, as libdom's: the runtime cancelled.
static bool stand_in_stop(void *ctx)
{
    os64_dom_t *dom = ctx;
    return __atomic_load_n(&dom->runtime->cancelled, __ATOMIC_ACQUIRE) != 0;
}

// "sync": one synchronous request, its answer told.
static void fetch_sync(os64_dom_t *dom)
{
    os64_dom_request_t q = request_of("http://test/sync", NULL);
    os64_dom_response_t response;
    bool ran = dom->network.run(dom->network.opaque, &q, stand_in_stop, dom, &response);
    if (!ran) {
        tell_page(dom, "S:0");
        return;
    }
    tell_page(dom, "S:1:%d:%.*s", (int)response.status, (int)response.body_length,
              response.body != NULL ? (const char *)response.body : "");
    dom->network.release(dom->network.opaque, &response);
}

// "import": one script imported, what came told.
static void fetch_import(os64_dom_t *dom)
{
    os64_dom_import_t script;
    if (!dom->provider.import(dom->provider.opaque, "http://test/i.js", stand_in_stop, dom, &script)) {
        tell_page(dom, "I:0");
        return;
    }
    tell_page(dom, "I:1:%.*s:%s:%d", (int)script.length, script.source, script.url, script.muted);
    dom->provider.import_release(dom->provider.opaque, &script);
}

// The script is one word: what its run does.
os64_js_status_t os64_js_run(os64_js_runtime_t *runtime, const void *source, size_t length, const char *name,
                             os64_js_outcome_t *outcome)
{
    (void)name;
    memset(outcome, 0, sizeof(*outcome));
    char word[16] = {0};
    memcpy(word, source, length < sizeof(word) - 1 ? length : sizeof(word) - 1);
    os64_dom_t *dom = runtime->dom;
    if (strcmp(word, "echo") == 0)
        dom->mode = RUN_ECHO;
    else if (strcmp(word, "hold") == 0) {
        // An echo whose script is kept at its end, and hears no cancel there.
        dom->mode = RUN_ECHO;
        hold_here(HOLD_SCRIPT);
    } else if (strcmp(word, "throw") == 0)
        runtime->threw = true;
    else if (strcmp(word, "close") == 0)
        dom->closed = true;
    else if (strcmp(word, "budget") == 0)
        outcome->status = OS64_JS_LIMIT;
    else if (strcmp(word, "fetch") == 0)
        fetch_start(dom);
    else if (strcmp(word, "order") == 0) {
        fetch_start(dom);
        dom->mode = RUN_ORDER;
    } else if (strcmp(word, "deaf") == 0) {
        fetch_start(dom);
        dom->deaf = true;
    } else if (strcmp(word, "sync") == 0)
        fetch_sync(dom);
    else if (strcmp(word, "import") == 0)
        fetch_import(dom);
    else if (strcmp(word, "port") == 0)
        dom->mode = RUN_PORT;
    else if (strcmp(word, "spin") == 0) {
        __atomic_add_fetch(&s_spinning, 1, __ATOMIC_ACQ_REL);
        while (!__atomic_load_n(&runtime->cancelled, __ATOMIC_ACQUIRE))
            usleep(200);
        __atomic_sub_fetch(&s_spinning, 1, __ATOMIC_ACQ_REL);
        outcome->status = OS64_JS_CANCELLED;
    }
    outcome->status = outcome->status != OS64_JS_OK ? outcome->status
                      : runtime->threw              ? OS64_JS_EXCEPTION
                                                    : OS64_JS_OK;
    return outcome->status;
}

os64_dom_t *os64_dom_create_worker(os64_js_runtime_t *runtime, const os64_dom_worker_settings_t *settings,
                                   os64_js_outcome_t *outcome)
{
    memset(outcome, 0, sizeof(*outcome));
    if (__atomic_exchange_n(&s_binding_refuse, 0, __ATOMIC_ACQ_REL))
        return NULL;
    check(settings->options->modern, "a worker's binding is modern");
    check(settings->options->referrer_policy ==
              (strcmp(settings->options->url, "http://test/w.js") == 0 ? WAY_POLICY_ORIGIN : WAY_POLICY_UNSAID),
          "a worker's binding has its script's response's referrer policy");
    os64_dom_t *dom = calloc(1, sizeof(*dom));
    dom->token = settings->link;
    dom->runtime = runtime;
    runtime->dom = dom;
    __atomic_add_fetch(&s_doms, 1, __ATOMIC_ACQ_REL);
    __atomic_add_fetch(&s_doms_made, 1, __ATOMIC_ACQ_REL);
    return dom;
}

void os64_dom_set_workers(os64_dom_t *dom, const os64_dom_workers_t *workers) { dom->provider = *workers; }
void os64_dom_set_network(os64_dom_t *dom, const os64_dom_network_t *network) { dom->network = *network; }
/* A worker's pictures are the scripts host's to test. */
const os64_dom_bitmap_decode_t yonder_bitmap_decode_here_ops;
void os64_dom_set_bitmap_decode(os64_dom_t *dom, const os64_dom_bitmap_decode_t *provider) { (void)dom, (void)provider; }
void os64_dom_set_images(os64_dom_t *dom, const os64_dom_image_provider_t *provider) { (void)dom, (void)provider; }
void yonder_bitmap_refusal(char *out, size_t cap, uint32_t width, uint32_t height, const char *why)
{
    (void)width, (void)height, (void)why;
    if (cap != 0) out[0] = 0;
}

bool os64_dom_fetch_waiting(const os64_dom_t *dom, uint32_t token)
{
    return token <= FETCHES && (dom->waiting & (1u << token)) != 0;
}

// Each answer step, a task, told to the page.
os64_js_status_t os64_dom_fetched(os64_dom_t *dom, uint32_t token, const os64_dom_response_t *response,
                                  os64_js_outcome_t *outcome)
{
    memset(outcome, 0, sizeof(*outcome));
    dom->waiting &= ~(1u << token);
    tell_page(dom, "W%u:%d:%d:%.*s", token, response->ok, (int)response->status, (int)response->body_length,
              response->body != NULL ? (const char *)response->body : "");
    return OS64_JS_OK;
}

os64_js_status_t os64_dom_fetch_head(os64_dom_t *dom, uint32_t token, const os64_dom_response_t *head,
                                     os64_js_outcome_t *outcome)
{
    memset(outcome, 0, sizeof(*outcome));
    tell_page(dom, "H%u:%d:%s", token, (int)head->status, head->url);
    if (dom->deaf)
        dom->unheard = os64_dom_task_number();
    dom->network.more(dom->network.opaque, dom->ids[token]);
    return OS64_JS_OK;
}

os64_js_status_t os64_dom_fetch_body(os64_dom_t *dom, uint32_t token, const void *bytes, size_t length,
                                     os64_js_outcome_t *outcome)
{
    memset(outcome, 0, sizeof(*outcome));
    tell_page(dom, "P%u:%.*s", token, (int)length, (const char *)bytes);
    if (dom->deaf)
        dom->unheard = os64_dom_task_number();
    dom->network.more(dom->network.opaque, dom->ids[token]);
    return OS64_JS_OK;
}

os64_js_status_t os64_dom_fetch_end(os64_dom_t *dom, uint32_t token, bool ok, os64_js_outcome_t *outcome)
{
    memset(outcome, 0, sizeof(*outcome));
    dom->waiting &= ~(1u << token);
    tell_page(dom, "E%u:%d", token, ok);
    return OS64_JS_OK;
}

os64_dom_blob_t *os64_dom_blob_hold(os64_dom_blob_t *blob) { return blob; }
void os64_dom_blob_release(os64_dom_blob_t *blob) { (void)blob; }

// fetch_job.c's, which this build does not link.
void yonder_fetched_free(yonder_fetched_t *got)
{
    if (got == NULL)
        return;
    free(got->url);
    free(got->headers);
    free(got->body);
    free(got);
}
void os64_dom_set_user_agent(os64_dom_t *dom, const char *(*provider)(void *opaque), void *opaque)
{
    (void)dom;
    check(strcmp(provider(opaque), "TestAgent/1") == 0, "a worker keeps the agent it was born under");
}
void os64_dom_set_global_miss(os64_dom_t *dom, void (*heard)(void *, const char *), void *opaque)
{
    (void)dom;
    heard(opaque, "missingThing");
    heard(opaque, "missingThing");
}
// A member a platform object lacked, a constructor's, and two the window's
// census leaves out: a name a page made up and `then`.
void os64_dom_set_member_miss(os64_dom_t *dom, void (*heard)(void *, const char *, const char *, bool), void *opaque)
{
    (void)dom;
    heard(opaque, "WorkerNavigator", "connection", false);
    heard(opaque, "URL", "zzStatic", true);
    heard(opaque, "WorkerNavigator", "_mine", false);
    heard(opaque, "WorkerLocation", "then", false);
}

bool os64_dom_script_name(os64_dom_t *dom, const char *address, char *out, size_t cap)
{
    (void)dom;
    (void)address;
    snprintf(out, cap, "w.js");
    return true;
}

// An error the stand-in's global did not cancel goes to the provider, as
// libdom's binding sends it.
bool os64_dom_script_ended(os64_dom_t *dom, const char *name, os64_js_outcome_t *outcome)
{
    (void)name;
    if (dom->runtime->threw) {
        os64_dom_worker_report_t report = {"Uncaught Error: boom", "http://test/w.js", 3, 7};
        dom->provider.report(dom->provider.opaque, dom->token, &report);
        dom->runtime->threw = false;
    }
    (void)outcome;
    return true;
}

static uint8_t *pack_of(uint32_t n)
{
    uint8_t *p = malloc(4);
    memcpy(p, &n, 4);
    return p;
}

// A "port" worker's side of its link: libdom's asks, as its binding makes
// them.
static uint32_t port_lane(os64_dom_t *dom)
{
    uint32_t lane = 0;
    os64_dom_link_ask_t ask = {.verb = OS64_DOM_LINK_LANE, .new_lane = &lane};
    return dom->provider.link(dom->provider.opaque, dom->token, &ask) == OS64_DOM_LINK_OK ? lane : 0;
}

static void port_post(os64_dom_t *dom, os64_dom_link_verb_t verb, uint32_t lane, uint32_t n,
                      const os64_dom_port_record_t *follow, size_t follow_count)
{
    os64_dom_link_ask_t ask = {.verb = verb, .lane = lane, .pack = pack_of(n), .pack_length = 4,
                               .follow = follow, .follow_count = follow_count};
    if (dom->provider.link(dom->provider.opaque, dom->token, &ask) != OS64_DOM_LINK_OK) {
        free(ask.pack);
        for (size_t i = 0; i < follow_count; i++)
            free(follow[i].pack);
    }
}

// A "port" worker's message, by its number: one naming a lane (1000 + the
// lane, PORT_PACKS) opens it and answers with a lane of its own, a record
// following on it; 1500 and above are heard by nobody, so their lanes go
// back unread; 55 sends a lane the page will not read, 77 a record on a
// lane whose pack the page drops, 88 closes its own port, whose close it
// then owes, 99 sends a record on its lane and then a plain message 3, 44
// sends PORT_BURST records on its lane and then a message 4, 33 sends a
// record the page refuses (records 1800 to 1899 are refused on either
// side), and 66 is a pack that broke a lane's rule.
#define PORT_BURST 40u
static void port_message(os64_dom_t *dom, uint32_t n, os64_dom_arrival_refusal_t *refusal)
{
    refusal->unread = n >= 1500 && n < 2000;
    refusal->lane = n == 66;
    if (n >= 1000 && n < 1500) {
        dom->own = port_lane(dom);
        os64_dom_port_record_t follow[1] = {{dom->own, pack_of(21), 4}};
        port_post(dom, OS64_DOM_LINK_POST, 0, 1000 + dom->own, follow, 1);
    } else if (n == 55) {
        port_post(dom, OS64_DOM_LINK_POST, 0, 1005, NULL, 0);
    } else if (n == 77) {
        port_post(dom, OS64_DOM_LINK_PORT_POST, dom->own, 1607, NULL, 0);
    } else if (n == 88) {
        dom->owed = dom->own;
    } else if (n == 99) {
        port_post(dom, OS64_DOM_LINK_PORT_POST, dom->own, 1699, NULL, 0);
        port_post(dom, OS64_DOM_LINK_POST, 0, 3, NULL, 0);
    } else if (n == 44) {
        for (uint32_t i = 0; i < PORT_BURST; i++)
            port_post(dom, OS64_DOM_LINK_PORT_POST, dom->own, 500 + i, NULL, 0);
        port_post(dom, OS64_DOM_LINK_POST, 0, 4, NULL, 0);
    } else if (n == 33) {
        port_post(dom, OS64_DOM_LINK_PORT_POST, dom->own, 1801, NULL, 0);
    }
}

os64_dom_arrival_t os64_dom_worker_message(os64_dom_t *dom, os64_dom_link_t worker, const uint8_t *pack,
                                           size_t pack_length, os64_dom_arrival_refusal_t *refusal,
                                           os64_js_outcome_t *outcome)
{
    memset(refusal, 0, sizeof(*refusal));
    memset(outcome, 0, sizeof(*outcome));
    check(worker == dom->token, "a message reaches the worker it was posted to");
    __atomic_add_fetch(&s_delivered, 1, __ATOMIC_ACQ_REL);
    if (dom->mode == RUN_PORT && pack_length == 4) {
        uint32_t n;
        memcpy(&n, pack, 4);
        port_message(dom, n, refusal);
    }
    // An "order" worker's first message sets a timer between the page's
    // second and its third.
    if (dom->mode == RUN_ORDER && pack_length == 4) {
        uint32_t m;
        memcpy(&m, pack, 4);
        tell_page(dom, "M%u", m);
        if (m == 1) {
            order_wait(1);
            dom->timer = os64_dom_task_number();
            __atomic_store_n(&s_order, 2, __ATOMIC_RELEASE);
            order_wait(3);
        }
    }
    // A "fetch" worker sent 100 + n cancels its request n.
    uint32_t n = 0;
    if (dom->mode == RUN_FETCH && pack_length == 4 && (memcpy(&n, pack, 4), n > 100 && n - 100 <= FETCHES)) {
        dom->waiting &= ~(1u << (n - 100));
        dom->network.cancel(dom->network.opaque, dom->ids[n - 100]);
    }
    if (dom->mode == RUN_ECHO) {
        uint8_t *copy = malloc(pack_length);
        memcpy(copy, pack, pack_length);
        os64_dom_link_ask_t ask = {.verb = OS64_DOM_LINK_POST, .pack = copy, .pack_length = pack_length};
        if (dom->provider.link(dom->provider.opaque, dom->token, &ask) != OS64_DOM_LINK_OK)
            free(copy);
        else
            __atomic_add_fetch(&s_echoed, 1, __ATOMIC_ACQ_REL);
    }
    return (os64_dom_arrival_t)0;
}

uint64_t os64_dom_message_next(const os64_dom_t *dom)
{
    return dom->unheard != 0 ? 0 : UINT64_MAX;
}
bool os64_dom_message_fire_until(os64_dom_t *dom, uint64_t before, os64_js_outcome_t *outcome)
{
    dom->unheard = 0;
    (void)before;
    (void)outcome;
    return false;
}
uint64_t os64_dom_timer_next(const os64_dom_t *dom)
{
    return dom->timer != 0 ? 0 : UINT64_MAX;
}
bool os64_dom_timer_fire(os64_dom_t *dom, uint64_t now, os64_js_outcome_t *outcome)
{
    (void)now;
    memset(outcome, 0, sizeof(*outcome));
    if (dom->timer == 0)
        return false;
    dom->timer = 0;
    tell_page(dom, "T");
    return true;
}
os64_dom_task_t os64_dom_task_due(os64_dom_t *dom, uint64_t now, uint64_t *number)
{
    (void)now;
    *number = dom->unheard != 0 ? dom->unheard : dom->timer != 0 ? dom->timer : UINT64_MAX;
    if (dom->unheard != 0)
        return OS64_DOM_TASK_MESSAGE;
    return dom->timer != 0 ? OS64_DOM_TASK_TIMER : OS64_DOM_TASK_NONE;
}
bool os64_dom_worker_closed(const os64_dom_t *dom) { return dom->closed; }
void os64_dom_drain(os64_dom_t *dom) { (void)dom; }
// The runtime's last collection finalizes the binding's objects, which read
// the binding, so it is destroyed before the binding is freed.
void os64_dom_free(os64_dom_t *dom)
{
    check(dom->runtime == NULL, "a worker's binding is freed after its runtime");
    check(dom->revoked, "a worker's blob URLs are revoked before its binding is freed");
    free(dom);
    __atomic_sub_fetch(&s_doms, 1, __ATOMIC_ACQ_REL);
}
void os64_dom_pack_free(uint8_t *pack) { free(pack); }

static os64_dom_blob_store_t *const kStore = (os64_dom_blob_store_t *)&s_stores;
os64_dom_blob_store_t *os64_dom_blob_store_hold(os64_dom_blob_store_t *store)
{
    __atomic_add_fetch(&s_stores, 1, __ATOMIC_ACQ_REL);
    return store;
}
void os64_dom_blob_store_free(os64_dom_blob_store_t *store)
{
    if (store != NULL)
        __atomic_sub_fetch(&s_stores, 1, __ATOMIC_ACQ_REL);
}
// A worker's binding names its blob URLs as its token (a stand-in for an
// opaque identity: the window must pass on what the binding says), and
// revokes them at its end while the record still holds the store.
#define BLOB_AS_ID(token) (0x5000u + (uint64_t)(token))
bool os64_dom_blob_origin(os64_dom_t *dom, way_origin_t *out)
{
    *out = (way_origin_t){.opaque = true, .id = BLOB_AS_ID(dom->token)};
    return true;
}
void os64_dom_blob_revoke_own(os64_dom_t *dom)
{
    check(!dom->revoked && __atomic_load_n(&s_stores, __ATOMIC_ACQUIRE) > 0,
          "a worker's blob URLs are revoked once, while the store is held");
    dom->revoked = true;
}

// ── The window ──────────────────────────────────────────────────────────

static os64_dom_t *const kOwner = (os64_dom_t *)&s_checks;
static os64_dom_t *const kOther = (os64_dom_t *)&s_failed;

// ── The lanes' calls, stood in for ──────────────────────────────────────
//
// A pack naming a lane is the number 1000 + the lane (below 2000); a lane
// whose low bit is not its sender's role breaks the lane's rule. What each
// side's runtime is handed is written down, one "lane:number;" or
// "C:lane;" each: the owner's on the window's thread, the worker's on its
// own under a lock, both read by the window.
static char s_owner_heard[512];
static char s_worker_heard[512];
static pthread_mutex_t s_worker_heard_lock = PTHREAD_MUTEX_INITIALIZER;

static void heard_vadd(char *heard, size_t cap, const char *fmt, va_list ap)
{
    size_t at = strlen(heard);
    vsnprintf(heard + at, cap - at, fmt, ap);
}

static void owner_heard_add(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    heard_vadd(s_owner_heard, sizeof(s_owner_heard), fmt, ap);
    va_end(ap);
}

static void worker_heard_add(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    pthread_mutex_lock(&s_worker_heard_lock);
    heard_vadd(s_worker_heard, sizeof(s_worker_heard), fmt, ap);
    pthread_mutex_unlock(&s_worker_heard_lock);
    va_end(ap);
}

static bool worker_heard(const char *want)
{
    pthread_mutex_lock(&s_worker_heard_lock);
    bool found = strstr(s_worker_heard, want) != NULL;
    pthread_mutex_unlock(&s_worker_heard_lock);
    return found;
}

os64_dom_pack_lanes_t os64_dom_pack_lanes(const uint8_t *pack, size_t pack_length, uint8_t introducer,
                                          void (*each)(void *opaque, uint32_t lane), void *opaque)
{
    uint32_t n = 0;
    if (pack_length != 4)
        return OS64_DOM_PACK_LANES_BROKEN;
    memcpy(&n, pack, 4);
    if (n < 1000 || n >= 2000)
        return OS64_DOM_PACK_LANES_OK;
    if (((n - 1000) & 1u) != introducer)
        return OS64_DOM_PACK_LANES_RULE;
    each(opaque, n - 1000);
    return OS64_DOM_PACK_LANES_OK;
}

// A record on a lane. The owner's drops a pack from 1600 up (its lanes
// go back) and breaks on 2001; the worker's breaks on 2001 and answers
// any other below 1000 with that number + 100 on the same lane.
os64_dom_port_arrival_t os64_dom_port_message(os64_dom_t *dom, os64_dom_link_t link, uint32_t lane,
                                              uint8_t introducer, const uint8_t *pack, size_t pack_length,
                                              bool *full, os64_js_outcome_t *outcome)
{
    (void)link;
    (void)full;
    (void)outcome;
    uint32_t n = 0;
    if (pack_length == 4)
        memcpy(&n, pack, 4);
    if (dom == kOwner) {
        check(introducer == 1, "the owner reads a worker's records as the worker's role");
        owner_heard_add("%u:%u;", lane, n);
        return n == 2001                ? OS64_DOM_PORT_BROKEN
               : n >= 1800 && n < 1900  ? OS64_DOM_PORT_REFUSED
               : n >= 1600 && n < 2000  ? OS64_DOM_PORT_DROPPED
                                        : OS64_DOM_PORT_DELIVERED;
    }
    check(introducer == 0, "a worker reads its owner's records as the owner's role");
    worker_heard_add("%u:%u;", lane, n);
    if (n == 2001)
        return OS64_DOM_PORT_BROKEN;
    if (n >= 1800 && n < 1900)
        return OS64_DOM_PORT_REFUSED;
    if (n < 1000)
        port_post(dom, OS64_DOM_LINK_PORT_POST, lane, n + 100, NULL, 0);
    return OS64_DOM_PORT_DELIVERED;
}

bool os64_dom_port_closed(os64_dom_t *dom, os64_dom_link_t link, uint32_t lane)
{
    (void)link;
    if (dom == kOwner)
        owner_heard_add("C:%u;", lane);
    else
        worker_heard_add("C:%u;", lane);
    return true;
}

// Asked before each task, which is where HOLD_TASK keeps a thread.
size_t os64_dom_lanes_owed(const os64_dom_t *dom)
{
    hold_here(HOLD_TASK);
    return dom->owed != 0;
}

void os64_dom_lanes_settle(os64_dom_t *dom)
{
    os64_dom_link_ask_t ask = {.verb = OS64_DOM_LINK_PORT_CLOSE, .lane = dom->owed};
    if (dom->owed != 0 && dom->provider.link(dom->provider.opaque, dom->token, &ask) != OS64_DOM_LINK_FULL)
        dom->owed = 0;
}

static int s_rings;                     // any thread
static uint64_t s_jobs, s_cancels;      // the window's thread, all below
static int s_fetch_refuse;
static char s_said[32768];              // every line the record was given, one a line

static void env_ring(void *opaque)
{
    (void)opaque;
    __atomic_add_fetch(&s_rings, 1, __ATOMIC_ACQ_REL);
}
static uint64_t env_fetch(void *opaque, os64_dom_t *owner, os64_dom_link_t token, const char *url,
                          os64_dom_credentials_t credentials)
{
    (void)opaque;
    (void)owner;
    (void)token;
    (void)url;
    (void)credentials;
    if (s_fetch_refuse) {
        s_fetch_refuse = 0;
        return 0;
    }
    return ++s_jobs;
}
static void env_cancel(void *opaque, uint64_t job)
{
    (void)opaque;
    (void)job;
    s_cancels++;
}
static void say(const char *kind, const char *key, const char *text)
{
    size_t at = strlen(s_said);
    snprintf(s_said + at, sizeof(s_said) - at, "%s %s: %s\n", kind, key, text);
}
static void env_failed(void *opaque, os64_dom_t *owner, const char *key, const char *message)
{
    (void)opaque;
    (void)owner;
    say("FAILED", key, message);
}
static void env_fact(void *opaque, os64_dom_t *owner, const char *key, const char *value)
{
    (void)opaque;
    (void)owner;
    say("fact", key, value);
}
static void env_missing(void *opaque, os64_dom_t *owner, const char *kind, const char *name, uint32_t times)
{
    (void)opaque;
    (void)owner;
    char line[96];
    snprintf(line, sizeof(line), "%s x%u", name, times);
    say("missing", kind, line);
}

// A worker's request as the window was handed it, and what it holds of
// the job's: the writer side of its pipe.
typedef struct {
    os64_dom_link_t token;
    uint64_t relay, job;
    bool import;
    uint64_t blob_as;               // an import's: the id it takes blob: entries as
    way_policy_t policy;            // an import's: what it names its worker under
    char url[64], referrer[64], worker_url[64], method[8], body[16], headers[16];
    yonder_fetch_pipe_t *pipe;
} Asked;
static Asked s_asked[64];
static unsigned s_nasked;
static bool s_pool_gone;

static uint64_t env_request(void *opaque, os64_dom_t *owner, os64_dom_link_t token, uint64_t relay,
                            const char *worker_url, const os64_dom_request_t *q, yonder_fetch_pipe_t *pipe)
{
    (void)opaque;
    (void)owner;
    if (s_pool_gone || s_nasked == sizeof(s_asked) / sizeof(s_asked[0])) {
        yonder_fetch_pipe_release(pipe);
        return 0;
    }
    Asked *a = &s_asked[s_nasked++];
    *a = (Asked){.token = token, .relay = relay, .job = ++s_jobs, .pipe = pipe};
    snprintf(a->url, sizeof(a->url), "%s", q->url);
    snprintf(a->referrer, sizeof(a->referrer), "%s", q->referrer);
    snprintf(a->worker_url, sizeof(a->worker_url), "%s", worker_url);
    snprintf(a->method, sizeof(a->method), "%s", q->method);
    snprintf(a->body, sizeof(a->body), "%.*s", (int)q->body_length, q->body != NULL ? (const char *)q->body : "");
    snprintf(a->headers, sizeof(a->headers), "%.*s", (int)q->headers_length, q->headers);
    return a->job;
}

static uint64_t env_import(void *opaque, os64_dom_t *owner, os64_dom_link_t token, uint64_t relay,
                           const char *worker_url, way_policy_t policy, const way_origin_t *blob_as, const char *url)
{
    (void)opaque;
    (void)owner;
    if (s_pool_gone || s_nasked == sizeof(s_asked) / sizeof(s_asked[0]))
        return 0;
    Asked *a = &s_asked[s_nasked++];
    *a = (Asked){.token = token, .relay = relay, .job = ++s_jobs, .import = true, .policy = policy,
                 .blob_as = blob_as != NULL && blob_as->opaque ? blob_as->id : 0};
    snprintf(a->url, sizeof(a->url), "%s", url);
    snprintf(a->worker_url, sizeof(a->worker_url), "%s", worker_url);
    return a->job;
}

static const yonder_workers_env_t kEnv = {.ring = env_ring, .fetch = env_fetch, .cancel = env_cancel,
                                          .failed = env_failed, .fact = env_fact, .missing = env_missing,
                                          .request = env_request, .import = env_import};

static os64_dom_link_t start(yonder_workers_t *w, os64_dom_t *owner, const char *url)
{
    yonder_worker_spec_t spec = {.owner = owner, .url = url, .name = "n", .name_length = 1,
                                 .agent = "TestAgent/1", .execution_ms = 5000, .console = -1, .blobs = kStore};
    return yonder_workers_start(w, &spec);
}

static void give_script(yonder_workers_t *w, os64_dom_link_t token, const char *word)
{
    yonder_workers_script(w, token, true, strdup(word), strlen(word), "http://test/w.js", NULL, WAY_POLICY_ORIGIN);
}

// The owner's link, as libdom's provider asks it: a POST (with the
// records that follow it), a PORT_POST, a PORT_CLOSE, a lane.
static os64_dom_link_answer_t post_with(yonder_workers_t *w, os64_dom_link_t t, os64_dom_link_verb_t verb,
                                        uint32_t lane, uint8_t *pack, size_t length,
                                        const os64_dom_port_record_t *follow, size_t follow_count)
{
    os64_dom_link_ask_t ask = {.verb = verb, .lane = lane, .pack = pack, .pack_length = length,
                               .follow = follow, .follow_count = follow_count};
    return yonder_workers_link(w, t, &ask);
}

static os64_dom_link_answer_t post(yonder_workers_t *w, os64_dom_link_t t, uint8_t *pack, size_t length)
{
    return post_with(w, t, OS64_DOM_LINK_POST, 0, pack, length, NULL, 0);
}

static uint32_t owner_lane(yonder_workers_t *w, os64_dom_link_t t)
{
    uint32_t lane = 0;
    os64_dom_link_ask_t ask = {.verb = OS64_DOM_LINK_LANE, .new_lane = &lane};
    return yonder_workers_link(w, t, &ask) == OS64_DOM_LINK_OK ? lane : 0;
}

// The window's loop, until `owner` has an item or the deadline passes: the
// turn, then a take.
static bool next_item(yonder_workers_t *w, os64_dom_t *owner, yonder_worker_item_t *item)
{
    uint64_t deadline = now_us() + 10u * 1000000u;
    while (now_us() < deadline) {
        (void)yonder_workers_turn(w);
        if (yonder_workers_take(w, owner, item))
            return true;
        usleep(200);
    }
    memset(item, 0, sizeof(*item));
    return false;
}

// The window's loop, until `n` workers are spinning.
static bool wait_spinning(yonder_workers_t *w, int n)
{
    uint64_t deadline = now_us() + 10u * 1000000u;
    while (now_us() < deadline) {
        (void)yonder_workers_turn(w);
        if (__atomic_load_n(&s_spinning, __ATOMIC_ACQUIRE) == n)
            return true;
        usleep(200);
    }
    return false;
}

static bool expect_end(yonder_workers_t *w, os64_dom_link_t token, bool failed, const char *what)
{
    yonder_worker_item_t item;
    bool got = next_item(w, kOwner, &item);
    bool ok = got && item.kind == YONDER_WORKER_ITEM_END && item.token == token && item.failed == failed;
    check(ok, what);
    yonder_workers_item_free(&item);
    return ok;
}

static bool said(const char *text) { return strstr(s_said, text) != NULL; }

// How many times `text` occurs in `in`.
static unsigned heard_count(const char *in, const char *text)
{
    unsigned n = 0;
    for (const char *at = strstr(in, text); at != NULL; at = strstr(at + 1, text))
        n++;
    return n;
}

// The window's loop, until `n` requests have been handed it.
static bool wait_asked(yonder_workers_t *w, unsigned n)
{
    uint64_t deadline = now_us() + 10u * 1000000u;
    while (now_us() < deadline) {
        (void)yonder_workers_turn(w);
        if (s_nasked >= n)
            return true;
        usleep(200);
    }
    return false;
}

// The window's loop until `owner` hears a message, which is checked
// against `want`: true when it was that.
static bool hear(yonder_workers_t *w, os64_dom_t *owner, const char *want)
{
    yonder_worker_item_t item;
    bool got = next_item(w, owner, &item);
    bool ok = got && item.kind == YONDER_WORKER_ITEM_MESSAGE && item.length == strlen(want) &&
              memcmp(item.pack, want, item.length) == 0;
    if (!ok)
        fprintf(stderr, "heard %.*s, wanted %s\n", got && item.pack != NULL ? (int)item.length : 4,
                got && item.pack != NULL ? (const char *)item.pack : "none", want);
    yonder_workers_item_free(&item);
    return ok;
}

static yonder_fetched_t *fetched(int32_t status, const char *url, const char *body)
{
    yonder_fetched_t *got = calloc(1, sizeof(*got));
    got->ok = true;
    got->status = status;
    got->url = strdup(url);
    got->headers = strdup("");
    got->has_body = true;
    got->body = (uint8_t *)strdup(body);
    got->body_len = strlen(body);
    return got;
}

// The job's half of a streamed answer, on the window's thread here as on a
// pool thread there: the head, the body in two pieces, the end, and the
// writer side let go.
static void stream(yonder_fetch_pipe_t *pipe, const char *url, const char *body, bool ok)
{
    yonder_fetched_t head = {.ok = true, .status = 200, .url = (char *)url, .headers = "", .has_body = true};
    check(yonder_fetch_pipe_head(pipe, &head), "the head goes down the pipe");
    for (size_t at = 0, len = strlen(body); at < len;) {
        size_t room = 0;
        uint8_t *space = yonder_fetch_pipe_lend(pipe, &room, NULL, NULL);
        if (space == NULL)
            break;
        size_t n = len - at < 2 ? len - at : 2;
        n = n < room ? n : room;
        memcpy(space, body + at, n);
        yonder_fetch_pipe_commit(pipe, n);
        at += n;
    }
    yonder_fetch_pipe_end(pipe, ok);
    yonder_fetch_pipe_release(pipe);
}

// ── The cases ───────────────────────────────────────────────────────────

// Messages each way, in order, while both sides run: the worker echoes
// each, and the page reads them back as they come.
static void case_echo(yonder_workers_t *w)
{
    os64_dom_link_t t = start(w, kOwner, "http://test/echo.js");
    check(t != OS64_DOM_NO_LINK && (t & 15u) == 15u, "a worker's token ends in 15");
    give_script(w, t, "echo");
    const uint32_t N = 2000;
    uint32_t posted = 0, heard = 0;
    bool order = true;
    uint64_t deadline = now_us() + 20u * 1000000u;
    while (heard < N && now_us() < deadline) {
        if (posted < N) {
            uint8_t *p = pack_of(posted);
            if (post(w, t, p, 4) == OS64_DOM_LINK_OK)
                posted++;
            else
                free(p);
        }
        (void)yonder_workers_turn(w);
        yonder_worker_item_t item;
        while (yonder_workers_take(w, kOwner, &item)) {
            uint32_t n = 0;
            if (item.kind == YONDER_WORKER_ITEM_MESSAGE && item.length == 4)
                memcpy(&n, item.pack, 4);
            order = order && item.kind == YONDER_WORKER_ITEM_MESSAGE && n == heard;
            heard++;
            yonder_workers_item_free(&item);
        }
    }
    check(heard == N, "every message posted is echoed");
    // A ring left from a post may wake the parked thread once more, so
    // quiet is asked until it is reached, as a harness asks.
    uint64_t until = now_us() + 10u * 1000000u;
    bool quiet = false;
    while (!(quiet = yonder_workers_quiet(w, now_us() / 1000u)) && now_us() < until)
        usleep(200);
    check(quiet, "an echo worker with nothing in hand comes to rest");
    check(order, "the echoes come back in the order posted");
    check(host_thread_last_stack() == YONDER_WORKER_STACK, "a worker's thread has the stack the bounds give");
    check(strcmp(host_thread_last_name(), "web-worker") == 0, "a worker's thread is named web-worker");
    check(__atomic_load_n(&s_runtime_memory, __ATOMIC_RELAXED) == YONDER_WORKER_MEMORY, "a worker's runtime has the memory the bounds give");
    check(__atomic_load_n(&s_runtime_stack, __ATOMIC_RELAXED) == YONDER_WORKER_STACK - (256u << 10), "a worker's runtime limit leaves the headroom");
    yonder_workers_terminate(w, t);
    uint8_t *late = pack_of(9);
    check(post(w, t, late, 4) == OS64_DOM_LINK_CLOSED, "a post after terminate is refused");
    free(late);   // a refused pack stays the poster's
    expect_end(w, t, false, "a terminated worker ends, not failed");
    check(said("fact worker http://test/echo.js: ran "), "its record line is said at its end");
    check(said("missing worker-global: missingThing x2"),
          "the names its script missed are said, with their times, the worker's realm in their kind");
    check(said("missing worker-member: WorkerNavigator.connection x1") &&
              said("missing worker-member: URL::zzStatic x1"),
          "a member its script missed is said as the window's are named, the worker's realm in its kind");
    check(!said("_mine") && !said(".then"), "a member the window's census leaves out, a worker's leaves out too");
}

// An uncaught error is the owner's to hear, with where it was made and the
// record key for the line an unhandled one writes; the worker runs on.
static void case_throw(yonder_workers_t *w)
{
    os64_dom_link_t t = start(w, kOwner, "http://test/throw.js");
    give_script(w, t, "throw");
    yonder_worker_item_t item;
    bool got = next_item(w, kOwner, &item);
    check(got && item.kind == YONDER_WORKER_ITEM_ERROR && item.token == t, "an uncaught error reaches the owner");
    check(got && item.report.message && strcmp(item.report.message, "Uncaught Error: boom") == 0,
          "its message is the error's");
    check(got && item.report.line == 3 && item.report.column == 7, "its place is the error's");
    check(got && item.key && strcmp(item.key, "worker http://test/throw.js") == 0, "it carries the record key");
    yonder_workers_item_free(&item);
    yonder_workers_terminate(w, t);
    expect_end(w, t, false, "a worker that threw ends when terminated, not failed");
}

static void case_close(yonder_workers_t *w)
{
    os64_dom_link_t t = start(w, kOwner, "http://test/close.js");
    give_script(w, t, "close");
    check(!yonder_workers_quiet(w, now_us() / 1000u), "a script in hand waiting for a thread is not quiet");
    check(yonder_workers_state(w, now_us() / 1000u) == YONDER_WORKERS_OWED,
          "a script in hand waiting for a thread waits on the window");
    expect_end(w, t, false, "a worker's own close() ends it, not failed");
}

static void case_budget(yonder_workers_t *w)
{
    os64_dom_link_t t = start(w, kOwner, "http://test/budget.js");
    give_script(w, t, "budget");
    expect_end(w, t, true, "a task over its budget ends the worker FAILED");
    check(said("FAILED worker http://test/budget.js: over its budget"), "its FAILED line says over its budget");
}

// terminate() reaches a worker in the middle of a task, through its
// runtime's cancel.
static void case_spin_terminate(yonder_workers_t *w)
{
    os64_dom_link_t t = start(w, kOwner, "http://test/spin.js");
    give_script(w, t, "spin");
    check(wait_spinning(w, 1), "a spinning worker runs");
    check(!yonder_workers_quiet(w, now_us() / 1000u), "a worker mid-task is not quiet");
    check(yonder_workers_state(w, now_us() / 1000u) == YONDER_WORKERS_RUNNING, "a worker mid-task runs");
    yonder_workers_terminate(w, t);
    expect_end(w, t, false, "terminate() cancels a running task and ends the worker");
    check(__atomic_load_n(&s_spinning, __ATOMIC_ACQUIRE) == 0, "the spin stopped");
}

static void case_refusals(yonder_workers_t *w)
{
    os64_dom_link_t t = start(w, kOwner, "http://test/missing.js");
    yonder_workers_script(w, t, false, NULL, 0, NULL, NULL, WAY_POLICY_UNSAID);
    expect_end(w, t, true, "a script that could not be fetched ends the worker FAILED");
    check(said("FAILED worker http://test/missing.js: its script could not be fetched"),
          "its FAILED line says why");

    // A policy line too long to keep (TRUSTED_TYPES.md 5.2): an enforced one
    // is not known, so the worker does not start; a report-only one asks
    // for nothing the script would notice.
    static const char kEnforced[] = "Content-Security-Policy", kReport[] = "Content-Security-Policy-Report-Only";
    t = start(w, kOwner, "http://test/longpolicy.js");
    yonder_workers_script(w, t, true, strdup("quiet"), 5, "http://test/longpolicy.js",
                          way_csp_hear(NULL, kEnforced, sizeof(kEnforced) - 1, NULL, 0), WAY_POLICY_UNSAID);
    expect_end(w, t, true, "a script whose response's policy could not be kept ends the worker FAILED");
    check(said("FAILED worker http://test/longpolicy.js: its response's Content-Security-Policy could not be kept whole"),
          "its FAILED line names the policy");
    t = start(w, kOwner, "http://test/longreport.js");
    yonder_workers_script(w, t, true, strdup("spin"), 4, "http://test/longreport.js",
                          way_csp_hear(NULL, kReport, sizeof(kReport) - 1, NULL, 0), WAY_POLICY_UNSAID);
    check(wait_spinning(w, 1), "a report-only one that could not be kept stops nothing");
    yonder_workers_terminate(w, t);
    expect_end(w, t, false, "and its worker ends when it is told to");

    s_fetch_refuse = 1;
    check(start(w, kOwner, "http://test/nofetch.js") == OS64_DOM_NO_LINK, "a fetch that cannot begin is no link");

    __atomic_store_n(&s_runtime_refuse, 1, __ATOMIC_RELEASE);
    t = start(w, kOwner, "http://test/nort.js");
    give_script(w, t, "quiet");
    expect_end(w, t, true, "a runtime refused ends the worker FAILED");
    check(said("FAILED worker http://test/nort.js: no memory for its runtime"), "and says so");

    __atomic_store_n(&s_binding_refuse, 1, __ATOMIC_RELEASE);
    t = start(w, kOwner, "http://test/nodom.js");
    give_script(w, t, "quiet");
    expect_end(w, t, true, "a binding refused ends the worker FAILED");
    check(said("FAILED worker http://test/nodom.js: no memory for its binding"), "and says so");

    // Every thread so far is idle, so the refusal needs them all taken.
    unsigned idle = host_thread_alive();
    os64_dom_link_t busy[YONDER_WORKERS_LIVE];
    for (unsigned i = 0; i < idle; i++) {
        busy[i] = start(w, kOwner, "http://test/busy.js");
        give_script(w, busy[i], "spin");
    }
    for (int i = 0; i < 20; i++)
        (void)yonder_workers_turn(w);
    check(wait_spinning(w, (int)idle), "the idle threads are reused");
    host_thread_refuse_next();
    t = start(w, kOwner, "http://test/nothread.js");
    give_script(w, t, "quiet");
    expect_end(w, t, true, "a thread refused ends the worker FAILED");
    check(said("FAILED worker http://test/nothread.js: no memory for its thread"), "and says so");
    for (unsigned i = 0; i < idle; i++)
        yonder_workers_terminate(w, busy[i]);
    for (unsigned i = 0; i < idle; i++) {
        yonder_worker_item_t item;
        bool got = next_item(w, kOwner, &item);
        check(got && item.kind == YONDER_WORKER_ITEM_END, "each busy worker ends");
        yonder_workers_item_free(&item);
    }
}

// The bound: a worker past YONDER_WORKERS_LIVE waits for one to end, and
// is given its thread the turn after.
static void case_bound(yonder_workers_t *w)
{
    os64_dom_link_t t[YONDER_WORKERS_LIVE + 1];
    for (unsigned i = 0; i <= YONDER_WORKERS_LIVE; i++) {
        t[i] = start(w, kOwner, "http://test/bound.js");
        give_script(w, t[i], "spin");
    }
    bool more = false;
    for (int i = 0; i < 5; i++)
        more = yonder_workers_turn(w);
    check(more, "the turn says a record waits for a thread");
    check(wait_spinning(w, (int)YONDER_WORKERS_LIVE), "the bound's workers run");
    usleep(20000);
    check(__atomic_load_n(&s_spinning, __ATOMIC_ACQUIRE) == (int)YONDER_WORKERS_LIVE, "the one past it waits");
    check(yonder_workers_counts(w).waited >= 1, "the wait is counted");
    check(host_thread_alive() == YONDER_WORKERS_LIVE, "no thread is made past the bound");
    yonder_workers_terminate(w, t[0]);
    expect_end(w, t[0], false, "the first ends");
    check(wait_spinning(w, (int)YONDER_WORKERS_LIVE), "the waiting worker runs once one has ended");
    for (unsigned i = 1; i <= YONDER_WORKERS_LIVE; i++)
        yonder_workers_terminate(w, t[i]);
    for (unsigned i = 1; i <= YONDER_WORKERS_LIVE; i++) {
        yonder_worker_item_t item;
        bool got = next_item(w, kOwner, &item);
        check(got && item.kind == YONDER_WORKER_ITEM_END, "each ends");
        yonder_workers_item_free(&item);
    }
}

// An owner gone: its workers stop, nothing more of theirs is heard, and the
// turn frees their records once their threads are done. Both workers are
// running and the echo has answered once before the owner goes, and a
// second echo waits unheard in the owner's inbox: every step runs on every
// run, so the count is one number, and what is dropped is a real message.
static void case_owner_gone(yonder_workers_t *w)
{
    os64_dom_link_t a = start(w, kOther, "http://test/gone-a.js");
    os64_dom_link_t b = start(w, kOther, "http://test/gone-b.js");
    give_script(w, a, "spin");
    give_script(w, b, "echo");
    for (int i = 0; i < 5; i++)
        (void)yonder_workers_turn(w);
    check(wait_spinning(w, 1), "the gone owner's spinner runs");
    check(post(w, b, pack_of(1), 4) == OS64_DOM_LINK_OK, "a post before the owner goes");
    yonder_worker_item_t item;
    uint32_t n = 0;
    bool got = next_item(w, kOther, &item);
    if (got && item.kind == YONDER_WORKER_ITEM_MESSAGE && item.length == 4)
        memcpy(&n, item.pack, 4);
    yonder_workers_item_free(&item);
    check(got && n == 1, "the owner hears the echo before it goes");
    int echoed = __atomic_load_n(&s_echoed, __ATOMIC_ACQUIRE);
    check(post(w, b, pack_of(2), 4) == OS64_DOM_LINK_OK, "a second post before the owner goes");
    uint64_t deadline = now_us() + 10u * 1000000u;
    while (__atomic_load_n(&s_echoed, __ATOMIC_ACQUIRE) == echoed && now_us() < deadline)
        usleep(200);
    check(__atomic_load_n(&s_echoed, __ATOMIC_ACQUIRE) == echoed + 1, "its echo waits for the owner");
    yonder_workers_owner_gone(w, a);
    yonder_workers_owner_gone(w, b);
    check(!yonder_workers_take(w, kOther, &item), "a gone owner hears nothing");
    deadline = now_us() + 10u * 1000000u;
    while (yonder_workers_counts(w).live != 0 && now_us() < deadline) {
        (void)yonder_workers_turn(w);
        usleep(200);
    }
    check(yonder_workers_counts(w).live == 0, "the gone owner's workers end");
    check(!yonder_workers_take(w, kOther, &item), "nor once they have ended");
    uint64_t number = 0;
    check(yonder_workers_next(w, kOther, &number) == UINT64_MAX && number == UINT64_MAX, "and their records are freed");
}

// A worker's requests (WORKERS.md § Fetch): each reaches the window with
// what the worker asked, a whole answer and a streamed one each reach the
// worker's binding as tasks, a cancel reaches the job, and a request out
// when the worker ends is cancelled.
static void case_fetch(yonder_workers_t *w)
{
    s_nasked = 0;
    os64_dom_link_t t = start(w, kOwner, "http://test/fetch.js");
    give_script(w, t, "fetch");
    check(wait_asked(w, FETCHES), "a worker's requests reach the window");
    Asked *a = s_asked;
    check(a[0].token == t && strcmp(a[0].url, "http://test/r1") == 0 && strcmp(a[0].method, "POST") == 0 &&
          strcmp(a[0].body, "body") == 0 && strcmp(a[0].headers, "x-a: 1\r\n") == 0,
          "a request's address, method, headers and body are the worker's");
    check(strcmp(a[0].referrer, "http://test/w.js") == 0 && strcmp(a[0].worker_url, "http://test/w.js") == 0,
          "it names the worker's address as referrer, and the worker's own");
    check(a[0].pipe != NULL && a[1].relay != a[0].relay, "each streams into a pipe of its own");
    // The first answered whole: its pipe's writer let go, as the job's
    // release does, and nothing went down it.
    yonder_fetch_pipe_release(a[0].pipe);
    yonder_workers_reaped(w, t, a[0].relay, false, fetched(200, "http://test/r1", "one"));
    check(hear(w, kOwner, "W1:1:200:one"), "a whole answer reaches the worker as a task");
    // The second streamed, then reaped with its head down the pipe.
    stream(a[1].pipe, "http://test/r2", "abcde", true);
    yonder_workers_reaped(w, t, a[1].relay, true, NULL);
    check(hear(w, kOwner, "H2:200:http://test/r2"), "a streamed answer's head reaches the worker");
    char want[32] = "P2:", heard_body[16] = "";
    for (int i = 0; i < 6 && strlen(heard_body) < 5; i++) {
        yonder_worker_item_t item;
        if (!next_item(w, kOwner, &item))
            break;
        if (item.length > 3 && memcmp(item.pack, "P2:", 3) == 0)
            strncat(heard_body, (const char *)item.pack + 3, item.length - 3);
        yonder_workers_item_free(&item);
    }
    strcat(want, "abcde");
    check(strcmp(heard_body, "abcde") == 0, "its body reaches the worker in order, piece by piece");
    check(hear(w, kOwner, "E2:1"), "and its end, whole");
    // The third cancelled by the worker: the job is cancelled at the turn.
    uint64_t cancels = s_cancels;
    check(post(w, t, pack_of(103), 4) == OS64_DOM_LINK_OK, "the page asks for a cancel");
    uint64_t deadline = now_us() + 10u * 1000000u;
    while (s_cancels == cancels && now_us() < deadline) {
        (void)yonder_workers_turn(w);
        usleep(200);
    }
    check(s_cancels == cancels + 1, "a request the worker cancels has its job cancelled");
    yonder_fetch_pipe_release(a[2].pipe);
    // A late answer for it, had its job been reaped first, is dropped.
    yonder_workers_reaped(w, t, a[2].relay, false, fetched(200, "http://test/r3", "late"));
    yonder_workers_terminate(w, t);
    expect_end(w, t, false, "a worker with its requests answered ends");
}

// The order of a worker's queued tasks: the page's messages and the
// worker's own timer as they were queued, and a request's news ahead of the
// timer once, not twice. Then numbers from every thread at once: two
// echoing workers' and this one's, each inbox's rising along it.
static void case_order(yonder_workers_t *w)
{
    s_nasked = 0;
    s_order = 0;
    os64_dom_link_t t = start(w, kOwner, "http://test/order.js");
    give_script(w, t, "order");
    check(wait_asked(w, FETCHES), "an ordered worker's requests reach the window");
    check(post(w, t, pack_of(1), 4) == OS64_DOM_LINK_OK && post(w, t, pack_of(2), 4) == OS64_DOM_LINK_OK,
          "two messages are posted before the worker's timer");
    __atomic_store_n(&s_order, 1, __ATOMIC_RELEASE);
    order_wait(2);
    check(post(w, t, pack_of(3), 4) == OS64_DOM_LINK_OK, "and one after it");
    for (unsigned i = 0; i < FETCHES && i < s_nasked; i++) {
        yonder_fetch_pipe_release(s_asked[i].pipe);
        yonder_workers_reaped(w, t, s_asked[i].relay, false, fetched(200, s_asked[i].url, "a"));
    }
    __atomic_store_n(&s_order, 3, __ATOMIC_RELEASE);
    check(hear(w, kOwner, "M1") && hear(w, kOwner, "M2"), "the messages posted before the timer run before it");
    check(hear(w, kOwner, "W1:1:200:a") && hear(w, kOwner, "T"), "one request's news, then the timer, not a second's");
    check(hear(w, kOwner, "M3"), "and the message posted after the timer runs after it");
    check(hear(w, kOwner, "W2:1:200:a") && hear(w, kOwner, "W3:1:200:a"), "then the rest of the news");
    yonder_workers_terminate(w, t);
    expect_end(w, t, false, "the ordered worker ends");

    os64_dom_link_t both[2] = {start(w, kOwner, "http://test/echo-a.js"), start(w, kOther, "http://test/echo-b.js")};
    os64_dom_t *owners[2] = {kOwner, kOther};
    give_script(w, both[0], "echo");
    give_script(w, both[1], "echo");
    const uint32_t N = 1000;
    uint32_t posted = 0, heard[2] = {0, 0};
    uint64_t last[2] = {0, 0}, mine = 0;
    bool rising = true;
    uint64_t deadline = now_us() + 20u * 1000000u;
    t_window = true;
    unsigned reads = __atomic_load_n(&s_thread_reads, __ATOMIC_RELAXED);
    while (heard[0] + heard[1] < 2 * N && now_us() < deadline) {
        if (posted < N) {
            for (int i = 0; i < 2; i++)
                check(post(w, both[i], pack_of(posted), 4) == OS64_DOM_LINK_OK, "an echo is asked for");
            posted++;
        }
        (void)yonder_workers_turn(w);
        for (int i = 0; i < 2; i++) {
            uint64_t before = os64_dom_task_number(), number;
            uint64_t at_ms = yonder_workers_next(w, owners[i], &number);
            yonder_worker_item_t item;
            rising = rising && before > mine && (number != UINT64_MAX) == (at_ms != UINT64_MAX);
            mine = before;
            if (number == UINT64_MAX || !yonder_workers_take(w, owners[i], &item))
                continue;
            rising = rising && number > last[i];
            last[i] = number;
            heard[i]++;
            yonder_workers_item_free(&item);
        }
    }
    check(heard[0] == N && heard[1] == N, "both workers' echoes are heard");
    reads = __atomic_load_n(&s_thread_reads, __ATOMIC_RELAXED) - reads;
    if (reads > 2 * N)
        fprintf(stderr, "the echoing workers read the clock %u times for %u messages\n", reads, 2 * N);
    check(reads <= 2 * N,
          "a worker with no timer set reads the clock for the answer it sends, and not to take a message");
    check(rising, "numbers taken on three threads at once rise on each and along each inbox");
    uint64_t before = os64_dom_task_number(), number = UINT64_MAX;
    for (int i = 0; i < 2; i++)
        yonder_workers_terminate(w, both[i]);
    deadline = now_us() + 10u * 1000000u;
    while (yonder_workers_next(w, kOwner, &number) == UINT64_MAX && now_us() < deadline) {
        (void)yonder_workers_turn(w);
        usleep(200);
    }
    check(number > before && number != UINT64_MAX, "a worker's end is queued behind what was queued before it ended");
    expect_end(w, both[0], false, "the first echoing worker ends");
    yonder_worker_item_t item;
    check(next_item(w, kOther, &item) && item.kind == YONDER_WORKER_ITEM_END && item.token == both[1],
          "and the second");
    yonder_workers_item_free(&item);
}

// News that waited for the worker's own queue, whose one message nobody
// hears: with that dropped and no task run, the thread looks for the news
// again. The whole body is in the pipe before the thread takes the head: the
// bell its writer rang is one wait's to end, and it takes the head, the body
// and the end, with a dropped message after each of the first two.
static void case_news_passed(yonder_workers_t *w)
{
    s_nasked = 0;
    os64_dom_link_t t = start(w, kOwner, "http://test/deaf.js");
    give_script(w, t, "deaf");
    check(wait_asked(w, FETCHES), "a deaf worker's requests reach the window");
    __atomic_store_n(&s_hold, HOLD_TASK, __ATOMIC_RELEASE);
    check(post(w, t, pack_of(1), 4) == OS64_DOM_LINK_OK, "it is woken");
    uint64_t deadline = now_us() + 10u * 1000000u;
    while (__atomic_load_n(&s_held, __ATOMIC_ACQUIRE) != 1 && now_us() < deadline)
        usleep(200);
    check(__atomic_load_n(&s_held, __ATOMIC_ACQUIRE) == 1, "and kept before a task");
    stream(s_asked[1].pipe, "http://test/r2", "abc", true);
    __atomic_store_n(&s_hold, HOLD_NOWHERE, __ATOMIC_RELEASE);
    check(hear(w, kOwner, "H2:200:http://test/r2"), "the head is its first news");
    check(hear(w, kOwner, "P2:abc") && hear(w, kOwner, "E2:1"),
          "and the rest comes though its queue ran nothing in between");
    yonder_workers_reaped(w, t, s_asked[1].relay, true, NULL);
    for (unsigned i = 0; i < FETCHES; i += 2) {
        yonder_fetch_pipe_release(s_asked[i].pipe);
        yonder_workers_reaped(w, t, s_asked[i].relay, false, fetched(200, s_asked[i].url, "a"));
        char want[16];
        snprintf(want, sizeof(want), "W%u:1:200:a", i + 1);
        check(hear(w, kOwner, want), "the others are answered whole");
    }
    yonder_workers_terminate(w, t);
    expect_end(w, t, false, "the deaf worker ends");
}

// A synchronous request: the worker waits inside its task for the answer;
// one never answered is given up when the worker is terminated, and its
// job cancelled.
static void case_sync(yonder_workers_t *w)
{
    s_nasked = 0;
    os64_dom_link_t t = start(w, kOwner, "http://test/sync.js");
    give_script(w, t, "sync");
    check(wait_asked(w, 1), "a synchronous request reaches the window");
    check(s_asked[0].pipe == NULL && strcmp(s_asked[0].url, "http://test/sync") == 0,
          "it is answered whole, with no pipe");
    check(!yonder_workers_quiet(w, now_us() / 1000u), "a worker waiting on its request is not quiet");
    // Its thread says it waits once its deadline has let it.
    uint64_t until = now_us() + 10u * 1000000u;
    while (yonder_workers_state(w, now_us() / 1000u) != YONDER_WORKERS_OWED && now_us() < until)
        usleep(200);
    check(yonder_workers_state(w, now_us() / 1000u) == YONDER_WORKERS_OWED,
          "a worker waiting on its synchronous request waits on the window, and does not run");
    yonder_workers_reaped(w, t, s_asked[0].relay, false, fetched(200, "http://test/sync", "sync"));
    check(hear(w, kOwner, "S:1:200:sync"), "the synchronous answer is the task's own");
    yonder_workers_terminate(w, t);
    expect_end(w, t, false, "the synchronous worker ends");

    s_nasked = 0;
    t = start(w, kOwner, "http://test/sync2.js");
    give_script(w, t, "sync");
    check(wait_asked(w, 1), "a second synchronous request reaches the window");
    uint64_t cancels = s_cancels;
    yonder_workers_terminate(w, t);
    expect_end(w, t, false, "a worker waiting on its request is terminated");
    check(s_cancels == cancels + 1, "the request it waited on has its job cancelled");
}

// importScripts: the script asked for, and what came, muted or not.
static void case_import(yonder_workers_t *w)
{
    s_nasked = 0;
    os64_dom_link_t t = start(w, kOwner, "http://test/import.js");
    give_script(w, t, "import");
    check(wait_asked(w, 1), "an import reaches the window");
    check(s_asked[0].import && strcmp(s_asked[0].url, "http://test/i.js") == 0 &&
          strcmp(s_asked[0].worker_url, "http://test/w.js") == 0, "it names the script and the worker");
    check(s_asked[0].policy == WAY_POLICY_ORIGIN, "under the policy the worker's own response said");
    check(s_asked[0].blob_as == BLOB_AS_ID(t),
          "it takes a blob: entry as the origin the worker's binding names its URLs as");
    yonder_workers_imported(w, t, s_asked[0].relay, true, strdup("x=1"), 3, "http://other/i.js", true);
    check(hear(w, kOwner, "I:1:x=1:http://other/i.js:1"), "the imported script reaches the worker, muted");
    yonder_workers_terminate(w, t);
    expect_end(w, t, false, "the importing worker ends");

    s_nasked = 0;
    t = start(w, kOwner, "http://test/import2.js");
    give_script(w, t, "import");
    check(wait_asked(w, 1), "a second import reaches the window");
    yonder_workers_imported(w, t, s_asked[0].relay, false, NULL, 0, NULL, false);
    check(hear(w, kOwner, "I:0"), "a script that could not be had fails the import");
    yonder_workers_terminate(w, t);
    expect_end(w, t, false, "it ends");
}

// The window's pool broken: each request out answers as a network error,
// and one asked after answers so at the turn.
static void case_orphaned(yonder_workers_t *w)
{
    s_nasked = 0;
    os64_dom_link_t t = start(w, kOwner, "http://test/orphan.js");
    give_script(w, t, "fetch");
    check(wait_asked(w, FETCHES), "the requests are out");
    // The pool's destroy releases each job, its pipe's writer side with it.
    for (unsigned i = 0; i < FETCHES; i++)
        yonder_fetch_pipe_release(s_asked[i].pipe);
    s_pool_gone = true;
    yonder_workers_orphaned(w);
    // Separate requests' answers keep no order among themselves.
    uint32_t heard = 0;
    for (unsigned i = 1; i <= FETCHES; i++) {
        yonder_worker_item_t item;
        unsigned n = 0;
        char tail[8] = "";
        if (next_item(w, kOwner, &item) && item.kind == YONDER_WORKER_ITEM_MESSAGE && item.length < 16) {
            char line[16];
            memcpy(line, item.pack, item.length);
            line[item.length] = '\0';
            if (sscanf(line, "W%u:%7s", &n, tail) == 2 && strcmp(tail, "0:0:") == 0 && n >= 1 && n <= FETCHES)
                heard |= 1u << n;
        }
        yonder_workers_item_free(&item);
    }
    bool each = heard == (((1u << FETCHES) - 1u) << 1);
    check(each, "each request out answers as a network error");
    yonder_workers_terminate(w, t);
    expect_end(w, t, false, "its worker ends");
    // A worker whose requests are asked after: the window can make no job.
    s_nasked = 0;
    t = start(w, kOwner, "http://test/orphan2.js");
    give_script(w, t, "fetch");
    each = true;
    for (unsigned i = 1; i <= FETCHES; i++) {
        char want[16];
        snprintf(want, sizeof(want), "W%u:0:0:", i);
        each = hear(w, kOwner, want) && each;
    }
    check(each, "a request asked with no pool answers as a network error");
    check(s_nasked == 0, "and no job is made for it");
    yonder_workers_terminate(w, t);
    expect_end(w, t, false, "that worker ends too");
    s_pool_gone = false;
}

// The window's loop until the owner's runtime has been handed `want`
// (s_owner_heard): each item taken on the way freed as read.
static bool owner_hears(yonder_workers_t *w, const char *want)
{
    uint64_t deadline = now_us() + 10u * 1000000u;
    while (now_us() < deadline) {
        (void)yonder_workers_turn(w);
        yonder_worker_item_t item;
        while (yonder_workers_take(w, kOwner, &item))
            yonder_workers_item_free(&item);
        if (strstr(s_owner_heard, want) != NULL)
            return true;
        usleep(200);
    }
    fprintf(stderr, "the owner heard %s, wanted %s\n", s_owner_heard, want);
    return false;
}

// The window's loop until the worker's runtime has been handed `want`.
static bool worker_hears(yonder_workers_t *w, const char *want)
{
    uint64_t deadline = now_us() + 10u * 1000000u;
    while (now_us() < deadline) {
        (void)yonder_workers_turn(w);
        if (worker_heard(want))
            return true;
        usleep(200);
    }
    fprintf(stderr, "the worker heard %s, wanted %s\n", s_worker_heard, want);
    return false;
}

// A MessagePort's lanes on a worker's link (WORKERS.md § W3, as built):
// the owner's lane and the worker's, the records that follow a POST, each
// side's records in order, closes each way, the lanes of a pack nobody
// read closed back from either side, a close the worker owes, a record
// the owner drops, the rule a pack breaks, and the bound over a POST and
// what follows it together.
static void case_ports(yonder_workers_t *w)
{
    s_owner_heard[0] = '\0';
    os64_dom_link_t t = start(w, kOwner, "http://test/port.js");
    uint32_t lane = owner_lane(w, t);
    check(lane == 2, "the owner's first lane is (1 << 1) | its role, 0");
    // A port and two messages waiting behind it, sent before the worker's
    // script has come: they wait on its inbox, in order.
    os64_dom_port_record_t follow[2] = {{lane, pack_of(11), 4}, {lane, pack_of(12), 4}};
    check(post_with(w, t, OS64_DOM_LINK_POST, 0, pack_of(1000 + lane), 4, follow, 2) == OS64_DOM_LINK_OK,
          "a POST and the records following it are taken together");
    check(post_with(w, t, OS64_DOM_LINK_PORT_POST, lane, pack_of(13), 4, NULL, 0) == OS64_DOM_LINK_OK,
          "a record on the owner's lane is taken");
    give_script(w, t, "port");
    check(owner_hears(w, "2:113;") && strcmp(s_owner_heard, "3:21;2:111;2:112;2:113;") == 0,
          "the worker's lane (1 << 1) | 1, its record following its POST, and its answers, in order");
    check(worker_heard("2:11;2:12;2:13;"), "the worker's runtime is handed the owner's records in order");

    check(post_with(w, t, OS64_DOM_LINK_PORT_CLOSE, lane, NULL, 0, NULL, 0) == OS64_DOM_LINK_OK,
          "the owner's close is taken");
    check(worker_hears(w, "C:2;"), "the worker's runtime is handed the owner's close");

    check(post(w, t, pack_of(1504), 4) == OS64_DOM_LINK_OK, "a message the worker will not hear");
    check(owner_hears(w, "C:504;"), "the lane of a pack the worker never read is closed back to the owner");

    check(post(w, t, pack_of(55), 4) == OS64_DOM_LINK_OK, "the worker sends a lane");
    yonder_worker_item_t item;
    bool got = next_item(w, kOwner, &item);
    check(got && item.kind == YONDER_WORKER_ITEM_MESSAGE && item.unread, "a message is taken unread");
    yonder_workers_ran(w, &item);
    yonder_workers_item_free(&item);
    check(worker_hears(w, "C:5;"), "the lane of a message the owner never read is closed back to the worker");

    check(post(w, t, pack_of(88), 4) == OS64_DOM_LINK_OK, "the worker closes its own port");
    check(owner_hears(w, "C:3;"), "the close the worker owes is settled to the owner");

    check(post(w, t, pack_of(77), 4) == OS64_DOM_LINK_OK, "the worker sends a record the owner drops");
    check(owner_hears(w, "3:1607;") && worker_hears(w, "C:607;"),
          "the lanes of a record the owner dropped are closed back to the worker");

    // A record and a message behind it: the take hands the record on and
    // stops, so the message is judged by its own time at the next.
    check(post(w, t, pack_of(99), 4) == OS64_DOM_LINK_OK, "the worker sends a record, then a message");
    uint64_t until = now_us() + 10u * 1000000u;
    while (!yonder_workers_quiet(w, now_us() / 1000u) && now_us() < until) {
        (void)yonder_workers_turn(w);
        usleep(200);
    }
    check(!yonder_workers_take(w, kOwner, &item) && strstr(s_owner_heard, "3:1699;") != NULL,
          "a take that hands on a record stops before the message behind it");
    got = yonder_workers_take(w, kOwner, &item);
    uint32_t said3 = 0;
    if (got && item.length == 4)
        memcpy(&said3, item.pack, 4);
    check(got && item.kind == YONDER_WORKER_ITEM_MESSAGE && said3 == 3, "the next take is the message");
    yonder_workers_ran(w, &item);
    yonder_workers_item_free(&item);
    check(worker_hears(w, "C:699;"), "the dropped record's lanes are closed back");

    // A close back toward the page rings the window.
    __atomic_store_n(&s_rings, 0, __ATOMIC_RELEASE);
    check(post(w, t, pack_of(1506), 4) == OS64_DOM_LINK_OK, "another message the worker will not hear");
    until = now_us() + 10u * 1000000u;
    while (__atomic_load_n(&s_rings, __ATOMIC_ACQUIRE) == 0 && now_us() < until)
        usleep(200);
    check(__atomic_load_n(&s_rings, __ATOMIC_ACQUIRE) > 0, "a close back toward the page rings the window");
    check(owner_hears(w, "C:506;"), "and the owner is handed it");

    // A burst of records: a take hands on a bounded number and lets the
    // loop turn, and the message behind them is the take after.
    check(post(w, t, pack_of(44), 4) == OS64_DOM_LINK_OK, "the worker sends a burst of records, then a message");
    until = now_us() + 10u * 1000000u;
    while (!yonder_workers_quiet(w, now_us() / 1000u) && now_us() < until) {
        (void)yonder_workers_turn(w);
        usleep(200);
    }
    s_owner_heard[0] = '\0';
    check(!yonder_workers_take(w, kOwner, &item) && heard_count(s_owner_heard, "3:5") == 32,
          "a take hands on 32 records and answers nothing");
    check(!yonder_workers_take(w, kOwner, &item) && heard_count(s_owner_heard, "3:5") == PORT_BURST,
          "the next hands on the rest");
    got = yonder_workers_take(w, kOwner, &item);
    uint32_t said4 = 0;
    if (got && item.length == 4)
        memcpy(&said4, item.pack, 4);
    check(got && item.kind == YONDER_WORKER_ITEM_MESSAGE && said4 == 4, "and the message behind them is the next");
    yonder_workers_ran(w, &item);
    yonder_workers_item_free(&item);

    // A record refused between tasks, on either side: dropped, its lanes
    // closed back, and the first refusal a side meets written on the
    // record, the worker running on.
    const char *refused = "FAILED worker http://test/port.js: a MessagePort's message was refused between tasks "
                          "and dropped";
    check(post(w, t, pack_of(33), 4) == OS64_DOM_LINK_OK, "the worker sends a record the page refuses");
    check(owner_hears(w, "3:1801;") && worker_hears(w, "C:801;"), "its lane is closed back to the worker");
    check(heard_count(s_said, refused) == 1, "the page's refusal is written on the record");
    check(post(w, t, pack_of(33), 4) == OS64_DOM_LINK_OK && owner_hears(w, "3:1801;3:1801;"),
          "a second refusal on the page's side");
    check(post_with(w, t, OS64_DOM_LINK_PORT_POST, lane, pack_of(1802), 4, NULL, 0) == OS64_DOM_LINK_OK,
          "a record the worker refuses");
    check(owner_hears(w, "C:802;"), "its lane is closed back to the page");
    check(heard_count(s_said, refused) == 2, "the worker's side writes its own first refusal, once each side");

    check(post_with(w, t, OS64_DOM_LINK_PORT_POST, lane, pack_of(2001), 4, NULL, 0) == OS64_DOM_LINK_OK,
          "a record that breaks a lane's rule");
    expect_end(w, t, true, "a record that breaks a lane's rule fails the worker");
    check(said("FAILED worker http://test/port.js: a MessagePort's record broke a lane's rule"),
          "the failure is named on the record");
    check(said("fact worker http://test/port.js: ports: 2 lanes given, records 5 to the worker and 48 to the page, "
               "closes 6 and 4, dropped 1 and 4"),
          "its record line counts its lanes, records, closes and drops");

    // An unread pack whose lane has the wrong role's bit breaks the rule.
    os64_dom_link_t t2 = start(w, kOwner, "http://test/port-rule.js");
    give_script(w, t2, "port");
    check(post(w, t2, pack_of(1505), 4) == OS64_DOM_LINK_OK, "an unread pack naming the worker's role's lane");
    expect_end(w, t2, true, "closing back a lane of the wrong role fails the worker");
    check(owner_lane(w, t2) == 0, "an ended worker gives no lane");

    // The bound weighs a POST and what follows it together: past it,
    // none is taken and the worker fails.
    os64_dom_link_t t3 = start(w, kOwner, "http://test/port-bound.js");
    uint8_t *a = pack_of(1), *b = pack_of(2);
    os64_dom_port_record_t big[1] = {{2, b, YONDER_WORKER_INBOX_BYTES}};
    check(post_with(w, t3, OS64_DOM_LINK_POST, 0, a, 4, big, 1) == OS64_DOM_LINK_CLOSED,
          "a POST whose records pass the bound is refused whole");
    free(a);   // a refused POST's packs stay the poster's
    free(b);
    expect_end(w, t3, true, "the bound fails a worker still waiting for its script");

    // The arrival says the pack broke a lane's rule: on the worker's side
    // and on the window's, the worker fails.
    os64_dom_link_t t4 = start(w, kOwner, "http://test/port-lane.js");
    give_script(w, t4, "port");
    check(post(w, t4, pack_of(66), 4) == OS64_DOM_LINK_OK, "a message whose pack broke a lane's rule");
    expect_end(w, t4, true, "the worker's runtime saying so fails the worker");
    os64_dom_link_t t5 = start(w, kOwner, "http://test/port-owner.js");
    give_script(w, t5, "port");
    check(post(w, t5, pack_of(55), 4) == OS64_DOM_LINK_OK, "the worker sends a message");
    got = next_item(w, kOwner, &item);
    check(got && item.kind == YONDER_WORKER_ITEM_MESSAGE, "the owner takes it");
    item.lane_broken = true;   // as the runner writes an arrival's refusal.lane
    yonder_workers_ran(w, &item);
    yonder_workers_item_free(&item);
    expect_end(w, t5, true, "the owner's runtime saying so fails the worker");
}

// The window's leave with workers mid-task: every one told to go, every
// thread joined, nothing left alive.
static void case_leave(void)
{
    yonder_workers_t *w = yonder_workers_new(&kEnv);
    int echoed = __atomic_load_n(&s_echoed, __ATOMIC_ACQUIRE);
    for (int i = 0; i < 6; i++) {
        os64_dom_link_t t = start(w, kOwner, "http://test/leave.js");
        give_script(w, t, i % 2 ? "spin" : "echo");
        if (i % 2 == 0)
            (void)post(w, t, pack_of(7), 4);
    }
    (void)start(w, kOwner, "http://test/leave-waiting.js");
    for (int i = 0; i < 5; i++)
        (void)yonder_workers_turn(w);
    check(wait_spinning(w, 3), "the spinners run before the leave");
    // A worker makes checks of its own on its thread, and one told to go
    // before it has started makes none of them, so the leave waits for the
    // echoes too: the suite's count is then the same on every run.
    uint64_t deadline = now_us() + 10u * 1000000u;
    while (__atomic_load_n(&s_echoed, __ATOMIC_ACQUIRE) < echoed + 3 && now_us() < deadline) {
        (void)yonder_workers_turn(w);
        usleep(200);
    }
    check(__atomic_load_n(&s_echoed, __ATOMIC_ACQUIRE) == echoed + 3, "the echoes are answered before the leave");
    uint64_t cancels = s_cancels;
    yonder_workers_leave_begin(w);
    check(s_cancels == cancels + 1, "the leave cancels the fetch still out");
    yonder_workers_free(w);
    check(host_thread_alive() == 0, "the leave joins and closes every thread");
    check(__atomic_load_n(&s_runtimes, __ATOMIC_ACQUIRE) == 0, "no runtime outlives the leave");
    check(__atomic_load_n(&s_doms, __ATOMIC_ACQUIRE) == 0, "no binding outlives the leave");
    check(__atomic_load_n(&s_stores, __ATOMIC_ACQUIRE) == 0, "every hold on the blob store is let go");
}

// A worker that has not got going when its page goes, as after a page
// closed right behind its `new Worker` and a post: its thread is kept at
// `place` with a message queued and not taken, the window leaves (`leaving`)
// or the owner alone goes, and only then does the thread run on. It goes no
// further than the next place it looks: no runtime for one not started, no
// binding for one still making its runtime, and the message is dropped, not
// delivered.
static void case_gone_early(HoldPlace place, bool leaving)
{
    yonder_workers_t *w = yonder_workers_new(&kEnv);
    int runtimes = __atomic_load_n(&s_runtimes_made, __ATOMIC_ACQUIRE);
    int doms = __atomic_load_n(&s_doms_made, __ATOMIC_ACQUIRE);
    int delivered = __atomic_load_n(&s_delivered, __ATOMIC_ACQUIRE);
    hold_at(place);
    os64_dom_link_t t = start(w, kOther, "http://test/early.js");
    give_script(w, t, "hold");
    check(post(w, t, pack_of(7), 4) == OS64_DOM_LINK_OK, "a post to a worker not yet going is queued");
    (void)yonder_workers_turn(w);
    check(host_thread_alive() == 1 && yonder_workers_counts(w).live == 1, "it has been given a thread");
    uint64_t deadline = now_us() + 10u * 1000000u;
    while (place != HOLD_BIRTH && __atomic_load_n(&s_held, __ATOMIC_ACQUIRE) == 0 && now_us() < deadline)
        usleep(200);
    check(__atomic_load_n(&s_held, __ATOMIC_ACQUIRE) == (place != HOLD_BIRTH), "its thread is where it is kept");
    if (leaving)
        yonder_workers_leave_begin(w);
    else
        yonder_workers_owner_gone(w, t);
    hold_at(HOLD_NOWHERE);
    if (!leaving) {
        deadline = now_us() + 10u * 1000000u;
        while (yonder_workers_counts(w).live != 0 && now_us() < deadline) {
            (void)yonder_workers_turn(w);
            usleep(200);
        }
        yonder_workers_counts_t c = yonder_workers_counts(w);
        check(c.live == 0 && c.ended == 1 && c.terminated == 1, "a worker its owner left early ends, terminated");
    }
    yonder_workers_free(w);
    check(host_thread_alive() == 0 && host_bell_alive() == 0, "its thread and bell are closed");
    check(__atomic_load_n(&s_runtimes_made, __ATOMIC_ACQUIRE) == runtimes + (place != HOLD_BIRTH),
          "a worker not started when its page went makes no runtime");
    check(__atomic_load_n(&s_doms_made, __ATOMIC_ACQUIRE) == doms + (place >= HOLD_SCRIPT),
          "nor one still making its runtime a binding");
    check(__atomic_load_n(&s_delivered, __ATOMIC_ACQUIRE) == delivered, "a message not taken when its page went is dropped");
    check(__atomic_load_n(&s_runtimes, __ATOMIC_ACQUIRE) == 0 && __atomic_load_n(&s_doms, __ATOMIC_ACQUIRE) == 0 &&
              __atomic_load_n(&s_stores, __ATOMIC_ACQUIRE) == 0,
          "and nothing of its is left");
}

int main(void)
{
    yonder_workers_env_t no_ring = kEnv;
    no_ring.ring = NULL;
    check(yonder_workers_new(&no_ring) == NULL, "workers need a ring");

    yonder_workers_t *w = yonder_workers_new(&kEnv);
    case_echo(w);
    case_throw(w);
    case_close(w);
    case_budget(w);
    case_spin_terminate(w);
    case_refusals(w);
    case_bound(w);
    case_owner_gone(w);
    case_fetch(w);
    case_order(w);
    case_news_passed(w);
    case_sync(w);
    case_import(w);
    case_orphaned(w);
    case_ports(w);
    yonder_workers_counts_t c = yonder_workers_counts(w);
    check(c.started == c.ended && c.live == 0, "every worker started has ended");
    check(said("fact workers: "), "the workers: line is said");
    yonder_workers_free(w);
    check(host_thread_alive() == 0, "freeing the workers joins and closes their threads");
    check(__atomic_load_n(&s_runtimes, __ATOMIC_ACQUIRE) == 0, "no runtime is left");
    check(__atomic_load_n(&s_doms, __ATOMIC_ACQUIRE) == 0, "no binding is left");
    check(__atomic_load_n(&s_stores, __ATOMIC_ACQUIRE) == 0, "no hold on the blob store is left");
    check(host_bell_alive() == 0, "every bell is closed");

    case_leave();
    check(host_bell_alive() == 0, "every bell is closed after the leave");
    for (HoldPlace place = HOLD_BIRTH; place <= HOLD_TASK; place++) {
        case_gone_early(place, true);
        case_gone_early(place, false);
    }
    check(__atomic_load_n(&s_rings, __ATOMIC_ACQUIRE) > 0, "the window was rung");

    printf("yonder workers: %d checks, %d failed\n", s_checks, s_failed);
    return s_failed != 0;
}
