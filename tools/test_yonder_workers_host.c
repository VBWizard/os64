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

#include "dom/workers.h"
#include "host_bell.h"
#include "os64/js.h"
#include "os64/js_engine.h"
#include "os64/os64.h"
#include "os64/thread.h"
#include "scripts.h"
#include "ticker.h"
#include "tls/tls.h"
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
void os64_yield(void) { sched_yield(); }
bool os64_tls_entropy(void *out, size_t length)
{
    memset(out, 0x5a, length);
    return true;
}
uint64_t yonder_now_us(void) { return now_us(); }
uint64_t yonder_now_ms(void) { return now_us() / 1000u; }
size_t yonder_script_stack_limit(size_t stack) { return stack - (256u << 10); }

// Threads: pthreads made with the stack asked for, and a refusal on ask.
#define MAX_THREADS 32
static struct {
    pthread_t thread;
    bool used;
    int64_t (*fn)(void *);
    void *arg;
} s_threads[MAX_THREADS];
static pthread_mutex_t s_threads_lock = PTHREAD_MUTEX_INITIALIZER;
static int s_thread_refuse;     // the next thread is refused
static uint64_t s_thread_stack; // the stack the last thread asked for

static void *trampoline(void *arg)
{
    int i = (int)(intptr_t)arg;
    s_threads[i].fn(s_threads[i].arg);
    return NULL;
}

int64_t os64_thread_sized(int64_t (*fn)(void *), void *arg, const char *name, uint64_t stack)
{
    check(strcmp(name, "web-worker") == 0, "a worker's thread is named web-worker");
    if (__atomic_exchange_n(&s_thread_refuse, 0, __ATOMIC_ACQ_REL))
        return -1;
    s_thread_stack = stack;
    pthread_mutex_lock(&s_threads_lock);
    int found = -1;
    for (int i = 0; i < MAX_THREADS && found < 0; i++)
        if (!s_threads[i].used)
            found = i;
    if (found >= 0) {
        s_threads[found].used = true;
        s_threads[found].fn = fn;
        s_threads[found].arg = arg;
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, (size_t)stack);
        if (pthread_create(&s_threads[found].thread, &attr, trampoline, (void *)(intptr_t)found) != 0) {
            s_threads[found].used = false;
            found = -1;
        }
        pthread_attr_destroy(&attr);
    }
    pthread_mutex_unlock(&s_threads_lock);
    return found < 0 ? -1 : 100 + found;
}

int64_t os64_thread_join(int32_t handle, int64_t *retval)
{
    if (retval)
        *retval = 0;
    int i = handle - 100;
    bool ok = i >= 0 && i < MAX_THREADS && s_threads[i].used;
    check(ok, "a joined handle names a live thread");
    if (!ok)
        return -1;
    pthread_join(s_threads[i].thread, NULL);
    pthread_mutex_lock(&s_threads_lock);
    s_threads[i].used = false;
    pthread_mutex_unlock(&s_threads_lock);
    return 0;
}

static unsigned threads_alive(void)
{
    pthread_mutex_lock(&s_threads_lock);
    unsigned n = 0;
    for (int i = 0; i < MAX_THREADS; i++)
        n += s_threads[i].used;
    pthread_mutex_unlock(&s_threads_lock);
    return n;
}

// ── libjs and libdom, stood in for ──────────────────────────────────────

typedef enum { RUN_QUIET, RUN_ECHO, RUN_THROW, RUN_CLOSE, RUN_BUDGET, RUN_SPIN } RunMode;

struct os64_js_runtime {
    int cancelled;      // os64_js_cancel's, from the window's thread
    os64_dom_t *dom;
    bool threw;
};

struct os64_dom {
    os64_dom_workers_t provider;
    os64_dom_link_t token;
    os64_js_runtime_t *runtime;
    RunMode mode;
    bool closed;
};

static int s_runtimes, s_doms, s_stores, s_spinning;
static int s_runtime_refuse, s_binding_refuse;
static size_t s_runtime_memory, s_runtime_stack;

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
    return OS64_JS_OK;
}

void os64_js_destroy_report(os64_js_runtime_t *runtime, os64_js_teardown_report_t *report)
{
    if (report != NULL)
        memset(report, 0, sizeof(*report));
    if (runtime == NULL)
        return;
    free(runtime);
    __atomic_sub_fetch(&s_runtimes, 1, __ATOMIC_ACQ_REL);
}

void os64_js_cancel(os64_js_runtime_t *runtime)
{
    __atomic_store_n(&runtime->cancelled, 1, __ATOMIC_RELEASE);
}

size_t os64_js_heap_bytes(const os64_js_runtime_t *runtime)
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
    else if (strcmp(word, "throw") == 0)
        runtime->threw = true;
    else if (strcmp(word, "close") == 0)
        dom->closed = true;
    else if (strcmp(word, "budget") == 0)
        outcome->status = OS64_JS_LIMIT;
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
    os64_dom_t *dom = calloc(1, sizeof(*dom));
    dom->token = settings->link;
    dom->runtime = runtime;
    runtime->dom = dom;
    __atomic_add_fetch(&s_doms, 1, __ATOMIC_ACQ_REL);
    return dom;
}

void os64_dom_set_workers(os64_dom_t *dom, const os64_dom_workers_t *workers) { dom->provider = *workers; }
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
void os64_dom_set_member_miss(os64_dom_t *dom, void (*heard)(void *, const char *, const char *, bool), void *opaque)
{
    (void)dom;
    (void)heard;
    (void)opaque;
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

os64_dom_arrival_t os64_dom_worker_message(os64_dom_t *dom, os64_dom_link_t worker, const uint8_t *pack,
                                           size_t pack_length, os64_dom_arrival_refusal_t *refusal,
                                           os64_js_outcome_t *outcome)
{
    (void)refusal;
    memset(outcome, 0, sizeof(*outcome));
    check(worker == dom->token, "a message reaches the worker it was posted to");
    if (dom->mode == RUN_ECHO) {
        uint8_t *copy = malloc(pack_length);
        memcpy(copy, pack, pack_length);
        os64_dom_link_ask_t ask = {.verb = OS64_DOM_LINK_POST, .pack = copy, .pack_length = pack_length};
        if (dom->provider.link(dom->provider.opaque, dom->token, &ask) != OS64_DOM_LINK_OK)
            free(copy);
    }
    return (os64_dom_arrival_t)0;
}

uint64_t os64_dom_message_next(const os64_dom_t *dom)
{
    (void)dom;
    return UINT64_MAX;
}
bool os64_dom_message_fire(os64_dom_t *dom, os64_js_outcome_t *outcome)
{
    (void)dom;
    (void)outcome;
    return false;
}
uint64_t os64_dom_timer_next(const os64_dom_t *dom)
{
    (void)dom;
    return UINT64_MAX;
}
bool os64_dom_timer_fire(os64_dom_t *dom, uint64_t now, os64_js_outcome_t *outcome)
{
    (void)dom;
    (void)now;
    (void)outcome;
    return false;
}
bool os64_dom_worker_closed(const os64_dom_t *dom) { return dom->closed; }
void os64_dom_drain(os64_dom_t *dom) { (void)dom; }
void os64_dom_free(os64_dom_t *dom)
{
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

// ── The window ──────────────────────────────────────────────────────────

static os64_dom_t *const kOwner = (os64_dom_t *)&s_checks;
static os64_dom_t *const kOther = (os64_dom_t *)&s_failed;

static int s_rings;                     // any thread
static uint64_t s_jobs, s_cancels;      // the window's thread, all below
static int s_fetch_refuse;
static char s_said[16384];              // every line the record was given, one a line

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

static const yonder_workers_env_t kEnv = {NULL, env_ring, env_fetch, env_cancel, env_failed, env_fact, env_missing};

static os64_dom_link_t start(yonder_workers_t *w, os64_dom_t *owner, const char *url)
{
    yonder_worker_spec_t spec = {.owner = owner, .url = url, .name = "n", .name_length = 1,
                                 .agent = "TestAgent/1", .execution_ms = 5000, .console = -1, .blobs = kStore};
    return yonder_workers_start(w, &spec);
}

static void give_script(yonder_workers_t *w, os64_dom_link_t token, const char *word)
{
    yonder_workers_script(w, token, true, strdup(word), strlen(word), "http://test/w.js");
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

static uint8_t *pack_of(uint32_t n)
{
    uint8_t *p = malloc(4);
    memcpy(p, &n, 4);
    return p;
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
            if (yonder_workers_post(w, t, p, 4) == OS64_DOM_LINK_OK)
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
    check(order, "the echoes come back in the order posted");
    check(s_thread_stack == YONDER_WORKER_STACK, "a worker's thread has the stack the bounds give");
    check(__atomic_load_n(&s_runtime_memory, __ATOMIC_RELAXED) == YONDER_WORKER_MEMORY, "a worker's runtime has the memory the bounds give");
    check(__atomic_load_n(&s_runtime_stack, __ATOMIC_RELAXED) == YONDER_WORKER_STACK - (256u << 10), "a worker's runtime limit leaves the headroom");
    yonder_workers_terminate(w, t);
    uint8_t *late = pack_of(9);
    check(yonder_workers_post(w, t, late, 4) == OS64_DOM_LINK_CLOSED, "a post after terminate is refused");
    free(late);   // a refused pack stays the poster's
    expect_end(w, t, false, "a terminated worker ends, not failed");
    check(said("fact worker http://test/echo.js: ran "), "its record line is said at its end");
    check(said("missing global: missingThing x2"), "the names its script missed are said, with their times");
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
    yonder_workers_terminate(w, t);
    expect_end(w, t, false, "terminate() cancels a running task and ends the worker");
    check(__atomic_load_n(&s_spinning, __ATOMIC_ACQUIRE) == 0, "the spin stopped");
}

static void case_refusals(yonder_workers_t *w)
{
    os64_dom_link_t t = start(w, kOwner, "http://test/missing.js");
    yonder_workers_script(w, t, false, NULL, 0, NULL);
    expect_end(w, t, true, "a script that could not be fetched ends the worker FAILED");
    check(said("FAILED worker http://test/missing.js: its script could not be fetched"),
          "its FAILED line says why");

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
    unsigned idle = threads_alive();
    os64_dom_link_t busy[YONDER_WORKERS_LIVE];
    for (unsigned i = 0; i < idle; i++) {
        busy[i] = start(w, kOwner, "http://test/busy.js");
        give_script(w, busy[i], "spin");
    }
    for (int i = 0; i < 20; i++)
        (void)yonder_workers_turn(w);
    check(wait_spinning(w, (int)idle), "the idle threads are reused");
    __atomic_store_n(&s_thread_refuse, 1, __ATOMIC_RELEASE);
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
    check(threads_alive() == YONDER_WORKERS_LIVE, "no thread is made past the bound");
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
// turn frees their records once their threads are done.
static void case_owner_gone(yonder_workers_t *w)
{
    os64_dom_link_t a = start(w, kOther, "http://test/gone-a.js");
    os64_dom_link_t b = start(w, kOther, "http://test/gone-b.js");
    give_script(w, a, "spin");
    give_script(w, b, "echo");
    for (int i = 0; i < 5; i++)
        (void)yonder_workers_turn(w);
    check(wait_spinning(w, 1), "the gone owner's spinner runs");
    check(yonder_workers_post(w, b, pack_of(1), 4) == OS64_DOM_LINK_OK, "a post before the owner goes");
    yonder_workers_owner_gone(w, a);
    yonder_workers_owner_gone(w, b);
    yonder_worker_item_t item;
    check(!yonder_workers_take(w, kOther, &item), "a gone owner hears nothing");
    uint64_t deadline = now_us() + 10u * 1000000u;
    while (yonder_workers_counts(w).live != 0 && now_us() < deadline) {
        (void)yonder_workers_turn(w);
        usleep(200);
    }
    check(yonder_workers_counts(w).live == 0, "the gone owner's workers end");
    check(yonder_workers_next(w, kOther) == UINT64_MAX, "and their records are freed");
}

// The window's leave with workers mid-task: every one told to go, every
// thread joined, nothing left alive.
static void case_leave(void)
{
    yonder_workers_t *w = yonder_workers_new(&kEnv);
    for (int i = 0; i < 6; i++) {
        os64_dom_link_t t = start(w, kOwner, "http://test/leave.js");
        give_script(w, t, i % 2 ? "spin" : "echo");
        if (i % 2 == 0)
            (void)yonder_workers_post(w, t, pack_of(7), 4);
    }
    (void)start(w, kOwner, "http://test/leave-waiting.js");
    for (int i = 0; i < 5; i++)
        (void)yonder_workers_turn(w);
    check(wait_spinning(w, 3), "the spinners run before the leave");
    uint64_t cancels = s_cancels;
    yonder_workers_leave_begin(w);
    check(s_cancels == cancels + 1, "the leave cancels the fetch still out");
    yonder_workers_free(w);
    check(threads_alive() == 0, "the leave joins every thread");
    check(__atomic_load_n(&s_runtimes, __ATOMIC_ACQUIRE) == 0, "no runtime outlives the leave");
    check(__atomic_load_n(&s_doms, __ATOMIC_ACQUIRE) == 0, "no binding outlives the leave");
    check(__atomic_load_n(&s_stores, __ATOMIC_ACQUIRE) == 0, "every hold on the blob store is let go");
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
    yonder_workers_counts_t c = yonder_workers_counts(w);
    check(c.started == c.ended && c.live == 0, "every worker started has ended");
    check(said("fact workers: "), "the workers: line is said");
    yonder_workers_free(w);
    check(threads_alive() == 0, "freeing the workers joins their threads");
    check(__atomic_load_n(&s_runtimes, __ATOMIC_ACQUIRE) == 0, "no runtime is left");
    check(__atomic_load_n(&s_doms, __ATOMIC_ACQUIRE) == 0, "no binding is left");
    check(__atomic_load_n(&s_stores, __ATOMIC_ACQUIRE) == 0, "no hold on the blob store is left");
    check(host_bell_alive() == 0, "every bell is closed");

    case_leave();
    check(host_bell_alive() == 0, "every bell is closed after the leave");
    check(__atomic_load_n(&s_rings, __ATOMIC_ACQUIRE) > 0, "the window was rung");

    printf("yonder workers: %d checks, %d failed\n", s_checks, s_failed);
    return s_failed != 0;
}
