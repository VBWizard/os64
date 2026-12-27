/* LIBDOM ON TWO THREADS (WORKERS.md § The oracle): a window's binding and a
 * dedicated worker's, each in a runtime of its own on a thread of its own,
 * under ThreadSanitizer (tools/test_dom_threads_host.sh). The DOM host
 * (test_dom_host.c) proves each binding alone; this proves what two share
 * (WORKERS.md § W1, as built): the class ids, libdom's and libjs's
 * statics, reached from script on both threads at once, the blob store,
 * and a pack made on one thread and read on the other. Packs cross
 * through a queue under a mutex, as yonder's inboxes carry them
 * (apps/yonder/worker.c).
 *
 * A STATIC WRITTEN ONCE is written by whichever case runs first, and every
 * case after it only reads it. So the first WRITE is proved only by a case
 * that runs first in its process: named on the command line, a case runs
 * alone, and the driver script runs `made-together` alone in fresh
 * processes before the whole list, both threads installing their bindings
 * and running SHARED_WORK (which learns the late classes: a DataView, a
 * clone, a stream) at the same moment.
 *
 * A thread checks nothing itself: what it saw is written to its own
 * record and checked on the main thread once it is joined, so the counts
 * below are the main thread's alone. The host functions libdom calls are
 * stand-ins safe from any thread: the allocator counts with atomics, the
 * clocks step with atomics, entropy is a counter. Every one is RELAXED:
 * ThreadSanitizer takes an ordered atomic as an edge between the threads,
 * and both threads allocate all the time, so ordered counters would order
 * nearly every pair of accesses and hide a missing lock. */
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include <sched.h>

#include "os64/js.h"
#include "os64/date.h"
#include "os64/io.h"
#include "os64/proc.h"
#include "os64/geometry_backend.h"
#include "html/html.h"
#include "page/page.h"
#include "dom/dom.h"
#include "dom/workers.h"

/* The worker's thread, as yonder makes it (worker.h YONDER_WORKER_STACK),
 * and its script stack less layout's headroom (scripts.h). */
#define WORKER_STACK ((size_t)4 << 20)
#define WORKER_SCRIPT_STACK (WORKER_STACK - ((size_t)2 << 20))

static unsigned checks, failures;
static void check(bool ok, const char *what)
{
    checks++;
    if (!ok) {
        failures++;
        printf("FAIL: %s\n", what);
    }
}

/* ---- The host functions libdom and the engine call, from any thread. ---- */
static atomic_long s_live;
void *os64_malloc(size_t size)
{
    void *p = malloc(size == 0 ? 1 : size);
    if (p != NULL) atomic_fetch_add_explicit(&s_live, 1, memory_order_relaxed);
    return p;
}
void *os64_calloc(size_t count, size_t size)
{
    void *p = calloc(count == 0 ? 1 : count, size == 0 ? 1 : size);
    if (p != NULL) atomic_fetch_add_explicit(&s_live, 1, memory_order_relaxed);
    return p;
}
void *os64_realloc(void *pointer, size_t size)
{
    if (pointer == NULL) return os64_malloc(size);
    return realloc(pointer, size == 0 ? 1 : size);
}
void os64_free(void *pointer)
{
    if (pointer == NULL) return;
    atomic_fetch_sub_explicit(&s_live, 1, memory_order_relaxed);
    free(pointer);
}
size_t os64_malloc_size(const void *pointer) { return pointer != NULL ? malloc_usable_size((void *)pointer) : 0; }
os64_time_t js_test_clock = {.epoch = 1700000000, .ticks_per_second = 100};
int js_test_clock_failed;
static atomic_ullong s_micros = 10000000;
int64_t os64_micros(void) { return (int64_t)atomic_fetch_add_explicit(&s_micros, 7, memory_order_relaxed); }
int64_t os64_open(const char *path, const char *mode) { (void)path; (void)mode; return -1; }
int64_t os64_read(int32_t handle, void *buf, size_t len) { (void)handle; (void)buf; (void)len; return -1; }
int64_t os64_write(int32_t handle, const void *buf, size_t len) { (void)handle; return fwrite(buf, 1, len, stderr); }
int64_t os64_close(int32_t handle) { (void)handle; return 0; }
void os64_exit(int32_t code) { exit(code); }
const char *os64_getenv(const char *key) { (void)key; return NULL; }
void os64_yield(void) { sched_yield(); }
const os64_geometry_backend_t *os64_freetype_geometry_v1(void) { return NULL; }

static atomic_ullong s_now_ms = 1000;
static uint64_t now_ms(void *opaque) { (void)opaque; return atomic_fetch_add_explicit(&s_now_ms, 1, memory_order_relaxed); }
static uint64_t now_us(void *opaque) { (void)opaque; return atomic_fetch_add_explicit(&s_now_ms, 1, memory_order_relaxed) * 1000; }
/* Never the same bytes twice, from either thread: a blob: URL's UUID is
 * drawn here, and two alike would name one entry twice. */
static atomic_ullong s_entropy;
static bool entropy(void *opaque, uint8_t *out, size_t length)
{
    (void)opaque;
    for (size_t i = 0; i < length; i += 8) {
        uint64_t z = atomic_fetch_add_explicit(&s_entropy, 0x9E3779B97F4A7C15ull, memory_order_relaxed) + 0x9E3779B97F4A7C15ull;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        z ^= z >> 31;
        for (size_t k = 0; k < 8 && i + k < length; k++) out[i + k] = (uint8_t)(z >> (8 * k));
    }
    return true;
}

/* ---- A queue of packs, one direction of the link. ---- */
typedef struct Item { uint8_t *pack; size_t length; struct Item *next; } Item;
typedef struct {
    pthread_mutex_t lock;
    pthread_cond_t ready;
    Item *head, **tail;
    bool closed;
} Queue;
static void queue_init(Queue *q)
{
    pthread_mutex_init(&q->lock, NULL);
    pthread_cond_init(&q->ready, NULL);
    q->head = NULL;
    q->tail = &q->head;
    q->closed = false;
}
static void queue_push(Queue *q, uint8_t *pack, size_t length)
{
    Item *item = malloc(sizeof(*item));
    if (item == NULL) abort();
    *item = (Item){pack, length, NULL};
    pthread_mutex_lock(&q->lock);
    *q->tail = item;
    q->tail = &item->next;
    pthread_cond_signal(&q->ready);
    pthread_mutex_unlock(&q->lock);
}
static void queue_close(Queue *q)
{
    pthread_mutex_lock(&q->lock);
    q->closed = true;
    pthread_cond_broadcast(&q->ready);
    pthread_mutex_unlock(&q->lock);
}
/* The next pack, waiting for one; NULL once the queue is closed and empty. */
static Item *queue_pop(Queue *q)
{
    pthread_mutex_lock(&q->lock);
    while (q->head == NULL && !q->closed) pthread_cond_wait(&q->ready, &q->lock);
    Item *item = q->head;
    if (item != NULL) {
        q->head = item->next;
        if (q->head == NULL) q->tail = &q->head;
    }
    pthread_mutex_unlock(&q->lock);
    return item;
}
static void queue_drain(Queue *q)
{
    for (Item *item = q->head, *next; item != NULL; item = next) {
        next = item->next;
        os64_dom_pack_free(item->pack);
        free(item);
    }
    q->head = NULL;
    q->tail = &q->head;
}

/* ---- One case's pair: the window on the main thread, the worker on its own. ---- */
#define WORKER_LINK ((os64_dom_link_t)7)
typedef struct {
    const char *worker_script;
    os64_dom_blob_store_t *blobs;   /* the window's store; the worker is given a hold */
    Queue to_worker, to_window;
    pthread_t thread;
    bool started;
    /* What the worker's thread saw, read once it is joined. */
    bool made, closed;
    os64_js_status_t script_status, run_status;
    char script_message[256];
    unsigned reports, delivered, refused;
    char report[256];
    /* Set by the main thread to cancel the worker's runtime mid-task: the
     * runtime is published here once made and taken away before it goes. */
    pthread_mutex_t runtime_lock;
    os64_js_runtime_t *runtime;
    bool cancel_after_start;
    pthread_barrier_t *made_together;  /* when set, the worker's binding is made beside the window's */
    pthread_barrier_t *run_together;   /* and when set, its script starts beside the window's */
    unsigned blob_takes;               /* blob: URLs the worker's thread took natively */
} Pair;

static os64_js_config_t config_for(size_t stack)
{
    os64_js_config_t config = {os64_js_default_limits()};
    config.limits.memory_bytes = (size_t)64 << 20;
    config.limits.stack_bytes = stack;
    config.limits.execution_ms = 20000;
    return config;
}

static os64_dom_link_answer_t worker_link(void *opaque, os64_dom_link_t worker, const os64_dom_link_ask_t *ask)
{
    Pair *p = opaque;
    if (worker != WORKER_LINK || ask->verb != OS64_DOM_LINK_POST) return OS64_DOM_LINK_CLOSED;
    queue_push(&p->to_window, ask->pack, ask->pack_length);
    return OS64_DOM_LINK_OK;
}
static void worker_report(void *opaque, os64_dom_link_t worker, const os64_dom_worker_report_t *report)
{
    Pair *p = opaque;
    (void)worker;
    if (p->reports++ == 0) snprintf(p->report, sizeof(p->report), "%s", report->message);
}

/* A blob: URL the worker was sent, taken as yonder's start takes a blob
 * worker script: natively, on this thread, as the worker's origin (the
 * page's), racing the window's revoke. */
static void worker_take_blob(Pair *p, const uint8_t *pack, size_t length)
{
    const char *at = memmem(pack, length, "blob:", 5);
    if (at == NULL) return;
    size_t n = 0;
    while (at + n < (const char *)pack + length && n < 200 && at[n] > ' ' && at[n] < 0x7f) n++;
    char url[256];
    memcpy(url, at, n);
    url[n] = '\0';
    way_origin_t as;
    way_origin_of("https://page.test/w.js", 0, &as);
    os64_dom_blob_t *blob = os64_dom_blob_url_take(p->blobs, url, &as, NULL);
    if (blob != NULL) {
        if (os64_dom_blob_length(blob) > 0 && os64_dom_blob_bytes(blob)[0] == 'x') p->blob_takes++;
        os64_dom_blob_release(blob);
    }
}

static void *worker_main(void *arg)
{
    Pair *p = arg;
    os64_js_config_t config = config_for(WORKER_SCRIPT_STACK);
    os64_js_runtime_t *runtime = NULL;
    os64_js_outcome_t out;
    if (p->made_together != NULL) pthread_barrier_wait(p->made_together);
    if (os64_js_create(&config, OS64_JS_ABI_ID, &runtime, &out) != OS64_JS_OK ||
        os64_js_install_intl(runtime, "en-US", &out) != OS64_JS_OK) {
        if (runtime != NULL) os64_js_destroy(runtime);
        if (p->run_together != NULL) pthread_barrier_wait(p->run_together);
        queue_close(&p->to_window);
        return NULL;
    }
    os64_dom_options_t options = os64_dom_default_options();
    options.modern = true;
    options.url = "https://page.test/w.js";
    options.now_ms = now_ms;
    options.now_us = now_us;
    options.entropy = entropy;
    options.blobs = p->blobs;
    os64_dom_worker_settings_t settings = {&options, "w", 1, WORKER_LINK, true};
    os64_dom_t *dom = os64_dom_create_worker(runtime, &settings, &out);
    p->made = dom != NULL;
    if (p->run_together != NULL) pthread_barrier_wait(p->run_together);
    if (dom != NULL) {
        const os64_dom_workers_t provider = {.opaque = p, .link = worker_link, .report = worker_report};
        os64_dom_set_workers(dom, &provider);
        pthread_mutex_lock(&p->runtime_lock);
        p->runtime = runtime;
        pthread_mutex_unlock(&p->runtime_lock);
        p->script_status = os64_js_run(runtime, p->worker_script, strlen(p->worker_script), "w.js", &out);
        snprintf(p->script_message, sizeof(p->script_message), "%s", out.message);
        p->closed = os64_dom_worker_closed(dom);
        for (Item *item; !p->closed && (item = queue_pop(&p->to_worker)) != NULL;) {
            if (p->blobs != NULL) worker_take_blob(p, item->pack, item->length);
            os64_dom_arrival_refusal_t refusal;
            os64_dom_arrival_t arrival =
                os64_dom_worker_message(dom, WORKER_LINK, item->pack, item->length, &refusal, &out);
            if (arrival == OS64_DOM_ARRIVAL_MESSAGE) p->delivered++;
            else if (arrival == OS64_DOM_ARRIVAL_FAILED) p->run_status = out.status;
            else p->refused++;
            os64_dom_pack_free(item->pack);
            free(item);
            p->closed = os64_dom_worker_closed(dom);
        }
        pthread_mutex_lock(&p->runtime_lock);
        p->runtime = NULL;
        pthread_mutex_unlock(&p->runtime_lock);
        /* The order yonder's serving_end keeps: the binding drained, the
         * runtime destroyed (its last collection finalizes ports, which
         * read the binding), the binding freed. */
        os64_dom_drain(dom);
    }
    os64_js_destroy(runtime);
    os64_dom_free(dom);
    queue_close(&p->to_window);
    return NULL;
}

static os64_dom_link_t window_start(void *opaque, os64_dom_t *source, const char *url, const char *name,
                                    size_t name_length, os64_dom_credentials_t credentials)
{
    Pair *p = opaque;
    (void)source; (void)url; (void)name; (void)name_length; (void)credentials;
    if (p->started) return OS64_DOM_NO_LINK;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, WORKER_STACK);
    p->started = pthread_create(&p->thread, &attr, worker_main, p) == 0;
    pthread_attr_destroy(&attr);
    return p->started ? WORKER_LINK : OS64_DOM_NO_LINK;
}
static os64_dom_link_answer_t window_link(void *opaque, os64_dom_link_t worker, const os64_dom_link_ask_t *ask)
{
    Pair *p = opaque;
    if (worker != WORKER_LINK || ask->verb != OS64_DOM_LINK_POST) return OS64_DOM_LINK_CLOSED;
    queue_push(&p->to_worker, ask->pack, ask->pack_length);
    return OS64_DOM_LINK_OK;
}
static void window_terminate(void *opaque, os64_dom_link_t worker)
{
    Pair *p = opaque;
    (void)worker;
    queue_close(&p->to_worker);
    pthread_mutex_lock(&p->runtime_lock);
    if (p->runtime != NULL) os64_js_cancel(p->runtime);
    pthread_mutex_unlock(&p->runtime_lock);
}
static void window_owner_gone(void *opaque, os64_dom_link_t worker) { window_terminate(opaque, worker); }

typedef struct {
    os64_html_document_t *document;
    os64_page_state_t *state;
    os64_js_runtime_t *runtime;
    os64_dom_t *dom;
} Window;

static const char kPage[] = "<!doctype html><html><head></head><body><p id=a>text</p></body></html>";

static bool window_make(Window *w, Pair *p)
{
    memset(w, 0, sizeof(*w));
    os64_html_options_t html = os64_html_options_default();
    html.charset = "utf-8";
    os64_html_parser_t *parser = os64_html_parser_new(&html);
    if (parser == NULL) return false;
    os64_html_parser_feed(parser, kPage, sizeof(kPage) - 1);
    w->document = os64_html_parser_finish(parser);
    w->state = os64_page_state_create(w->document, 0);
    os64_js_config_t config = config_for((size_t)256 << 10);
    os64_js_outcome_t out;
    if (w->state == NULL || os64_js_create(&config, OS64_JS_ABI_ID, &w->runtime, &out) != OS64_JS_OK ||
        os64_js_install_intl(w->runtime, "en-US", &out) != OS64_JS_OK)
        return false;
    os64_dom_options_t options = os64_dom_default_options();
    options.modern = true;
    options.url = "https://page.test/page.html";
    options.now_ms = now_ms;
    options.now_us = now_us;
    options.entropy = entropy;
    options.blobs = p->blobs;
    w->dom = os64_dom_create(w->runtime, w->document, w->state, &options, &out);
    if (w->dom == NULL) return false;
    const os64_dom_workers_t provider = {.opaque = p, .start = window_start, .link = window_link,
                                         .terminate = window_terminate, .owner_gone = window_owner_gone};
    os64_dom_set_workers(w->dom, &provider);
    return true;
}
static void window_free(Window *w)
{
    if (w->dom != NULL) os64_dom_drain(w->dom);
    if (w->runtime != NULL) os64_js_destroy(w->runtime);
    os64_dom_free(w->dom);
    os64_page_state_free(w->state);
    os64_html_document_free(w->document);
    memset(w, 0, sizeof(*w));
}
static bool window_run(Window *w, const char *source, const char *name)
{
    os64_js_outcome_t out;
    os64_js_status_t status = os64_js_run(w->runtime, source, strlen(source), name, &out);
    if (status != OS64_JS_OK) printf("  %s: status %d: %s\n", name, status, out.message);
    return status == OS64_JS_OK;
}
/* The worker's messages, handed to the window until the worker's thread
 * has ended and its queue is empty; then the thread is joined. Every case
 * posts to the worker from scripts that have run by now, and no handler
 * here posts again, so the window's side of the link is closed first: a
 * worker whose page script failed before its last post ends with the
 * queue instead of waiting for ever. */
static unsigned window_pump(Window *w, Pair *p)
{
    queue_close(&p->to_worker);
    unsigned delivered = 0;
    for (Item *item; (item = queue_pop(&p->to_window)) != NULL;) {
        os64_dom_arrival_refusal_t refusal;
        os64_js_outcome_t out;
        if (os64_dom_worker_message(w->dom, WORKER_LINK, item->pack, item->length, &refusal, &out) ==
            OS64_DOM_ARRIVAL_MESSAGE)
            delivered++;
        os64_dom_pack_free(item->pack);
        free(item);
    }
    if (p->started) pthread_join(p->thread, NULL);
    os64_js_outcome_t out;
    (void)os64_dom_worker_ended(w->dom, WORKER_LINK, false, &out);
    return delivered;
}

static void pair_init(Pair *p, const char *worker_script)
{
    memset(p, 0, sizeof(*p));
    p->worker_script = worker_script;
    queue_init(&p->to_worker);
    queue_init(&p->to_window);
    pthread_mutex_init(&p->runtime_lock, NULL);
}
static void pair_free(Pair *p)
{
    queue_drain(&p->to_worker);
    queue_drain(&p->to_window);
    pthread_mutex_destroy(&p->runtime_lock);
}

#define ASSERT_JS "function assert(x,m){if(!x)throw Error(m||'assertion');}"

/* What both threads run at once: every static a binding shares with
 * another, reached from script. The statics learned once come first in the
 * loop and the Intl formatter, which takes intl's lock every time, last: a
 * thread that takes a lock the other released is ordered after everything
 * the other did before it, so a first write made after either thread's
 * first shared lock can be ordered by it and hidden from ThreadSanitizer. */
#define SHARED_WORK \
    "var te=new TextEncoder(),td=new TextDecoder();" \
    "for(var i=0;i<200;i++){structuredClone({a:[i,new Map([[1,2]]),new Date(i)]});" \
    "var b=te.encode('h\\u00e9llo '+i);" \
    "assert(td.decode(b)==='h\\u00e9llo '+i);assert(td.decode(new DataView(b.buffer))==='h\\u00e9llo '+i);" \
    "new ReadableStream({start:function(c){c.enqueue(i);c.close()}});" \
    "var q=new URLSearchParams('a='+i+'&b=2&a=3');q.set('a','x');assert(q.get('a')==='x');" \
    "crypto.getRandomValues(new Uint8Array(16));" \
    "assert(new Intl.NumberFormat('en-US').format(1234.5+i).indexOf(',')>0);}"

static const char kEveryKind[] = ASSERT_JS
    "function every(){var buf=new ArrayBuffer(8);new Uint8Array(buf).set([1,2,3,4,5,6,7,8]);"
    "var o={u:undefined,n:null,f:false,t:true,i:-7,d:1.5,bi:123n,big:2n**200n,s:'s\\u00e9\\ud83d\\ude00',"
    "ws:new String('w'),wn:new Number(3),wb:new Boolean(true),wbi:Object(5n),date:new Date(86400000),"
    "re:/a+b/gi,buf:buf,view:new Int16Array(buf,2,2),dv:new DataView(buf,1,4),"
    "map:new Map([['k',{x:1}]]),set:new Set([1,'two']),arr:[1,,3],"
    "err:new RangeError('r',{cause:'c'}),dom:new DOMException('m','DataCloneError'),"
    "blob:new Blob(['xyz'],{type:'text/plain'}),file:new File(['f'],'f.txt',{type:'text/plain',lastModified:5})};"
    "o.self=o;o.ref=o.map;if(typeof ImageData==='function')o.img=new ImageData(1,1);return o;}"
    "function same(a,b){var k=Object.keys(a);assert(k.join()===Object.keys(b).join(),'keys');"
    "assert(b.u===undefined&&b.n===null&&b.f===false&&b.t===true&&b.i===-7&&b.d===1.5,'primitives');"
    "assert(b.bi===123n&&b.big===2n**200n&&b.s===a.s,'bigints and text');"
    "assert(b.ws instanceof String&&b.ws.valueOf()==='w'&&b.wn instanceof Number&&b.wn.valueOf()===3,'wrappers');"
    "assert(b.wb instanceof Boolean&&typeof b.wbi==='object'&&b.wbi.valueOf()===5n,'wrappers 2');"
    "assert(b.date instanceof Date&&b.date.getTime()===86400000,'date');"
    "assert(b.re instanceof RegExp&&b.re.source==='a+b'&&b.re.flags==='gi','regexp');"
    "assert(b.buf instanceof ArrayBuffer&&new Uint8Array(b.buf)[7]===8,'buffer');"
    "assert(b.view instanceof Int16Array&&b.view.buffer===b.buf&&b.view.byteOffset===2&&b.view.length===2,'view');"
    "assert(b.dv instanceof DataView&&b.dv.buffer===b.buf&&b.dv.getUint8(0)===2,'dataview');"
    "assert(b.map instanceof Map&&b.map.get('k').x===1&&b.ref===b.map,'map and reference');"
    "assert(b.set instanceof Set&&b.set.has('two')&&b.self===b,'set and cycle');"
    "assert(Array.isArray(b.arr)&&b.arr.length===3&&!(1 in b.arr)&&b.arr[2]===3,'sparse array');"
    "assert(b.err instanceof RangeError&&b.err.message==='r'&&b.err.cause==='c','error');"
    "assert(b.dom instanceof DOMException&&b.dom.name==='DataCloneError'&&b.dom.message==='m','DOMException');"
    "assert(b.blob instanceof Blob&&b.blob.size===3&&b.blob.type==='text/plain','blob');"
    "assert(b.file instanceof File&&b.file.name==='f.txt'&&b.file.lastModified===5,'file');"
    "if(a.img)assert(b.img instanceof ImageData&&b.img.width===1&&b.img.data.length===4,'imagedata');}";

/* Each value crosses to the worker and back; the window compares. */
static void case_round_trip(void)
{
    Pair p;
    pair_init(&p, ASSERT_JS "onmessage=function(e){if(e.data==='end'){close();return}postMessage(e.data)};" SHARED_WORK);
    Window w;
    bool made = window_make(&w, &p);
    check(made, "round trip: the window's binding is made");
    if (made) {
        bool ran = window_run(&w, kEveryKind, "kinds.js");
        ran = ran && window_run(&w, "var got=0,bad='';var w=new Worker('w.js');"
            "w.onmessage=function(e){try{same(every(),e.data);got++}catch(x){bad=bad||String(x)}};"
            "for(var n=0;n<20;n++)w.postMessage(every());w.postMessage('end');", "page.js");
        ran = ran && window_run(&w, ASSERT_JS SHARED_WORK, "shared.js");
        check(ran, "round trip: the window's scripts run beside the worker's");
        unsigned delivered = window_pump(&w, &p);
        check(p.made, "round trip: the worker's binding is made on its thread");
        check(p.script_status == OS64_JS_OK, "round trip: the worker's script runs beside the window's");
        if (p.script_status != OS64_JS_OK) printf("  worker: %s\n", p.script_message);
        check(p.delivered == 21 && p.closed, "round trip: the worker hears every pack and closes on the last");
        check(delivered == 20, "round trip: the window hears every answer");
        check(window_run(&w, ASSERT_JS "assert(got===20,'answers '+got+' '+bad);", "judge.js"),
              "round trip: every kind comes back as it went");
    }
    window_free(&w);
    pair_free(&p);
}

/* The worker's binding made first, then the window's while the worker's
 * script runs; and both made at the same moment, then both scripts started
 * at the same moment, so the statics their first lines learn are first
 * written by both threads with nothing between to order them. */
static void case_made_beside(bool together)
{
    Pair p;
    pair_init(&p, ASSERT_JS SHARED_WORK "postMessage('done')");
    pthread_barrier_t barrier, run;
    if (together) {
        pthread_barrier_init(&barrier, NULL, 2);
        pthread_barrier_init(&run, NULL, 2);
        p.made_together = &barrier;
        p.run_together = &run;
    }
    /* The worker's thread is started here, not by a page's script, so its
     * binding can be made before the window's or beside it. */
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, WORKER_STACK);
    p.started = pthread_create(&p.thread, &attr, worker_main, &p) == 0;
    pthread_attr_destroy(&attr);
    if (together) {
        pthread_barrier_wait(&barrier);
    } else {
        /* The worker's binding is made, and its script about to run,
         * once its runtime is published. */
        for (bool published = false; p.started && !published; sched_yield()) {
            pthread_mutex_lock(&p.runtime_lock);
            published = p.runtime != NULL;
            pthread_mutex_unlock(&p.runtime_lock);
            pthread_mutex_lock(&p.to_window.lock);
            published = published || p.to_window.closed;
            pthread_mutex_unlock(&p.to_window.lock);
        }
    }
    Window w;
    bool made = window_make(&w, &p);
    if (together) pthread_barrier_wait(&run);
    check(made, together ? "made together: the window's binding" : "worker first: the window's binding");
    if (made) {
        /* The window's own Worker object would start a second thread;
         * this case's worker was started by hand, so the window only runs. */
        check(window_run(&w, ASSERT_JS SHARED_WORK, "page.js"),
              together ? "made together: the window's script" : "worker first: the window's script");
        window_pump(&w, &p);
        check(p.made && p.script_status == OS64_JS_OK,
              together ? "made together: the worker's binding and script" : "worker first: the worker's binding and script");
    } else {
        queue_close(&p.to_worker);
        if (p.started) pthread_join(p.thread, NULL);
    }
    window_free(&w);
    pair_free(&p);
    if (together) {
        pthread_barrier_destroy(&barrier);
        pthread_barrier_destroy(&run);
    }
}

/* The window names Blobs and revokes them while the worker's thread takes
 * each URL natively (as yonder's start takes a blob worker script) and the
 * worker's script names and revokes Blobs of its own in the same store. */
static void case_blob_race(void)
{
    Pair p;
    pair_init(&p, ASSERT_JS "onmessage=function(e){if(e.data==='end'){close();return}"
                  "var u=URL.createObjectURL(new Blob(['w'+e.data]));URL.revokeObjectURL(u)};");
    p.blobs = os64_dom_blob_store_new(OS64_DOM_BLOB_STORE_MAX);
    Window w;
    bool made = p.blobs != NULL && window_make(&w, &p);
    check(made, "blob race: the store and the window's binding");
    if (made) {
        bool ran = window_run(&w, "var w=new Worker('w.js');"
            "for(var i=0;i<300;i++){var u=URL.createObjectURL(new Blob(['x'+i]));w.postMessage(u);"
            "if(i%2)URL.revokeObjectURL(u)}w.postMessage('end');", "page.js");
        check(ran, "blob race: the window names and revokes beside the worker's reads");
        window_pump(&w, &p);
        check(p.made && p.script_status == OS64_JS_OK && p.delivered == 301,
              "blob race: the worker hears every URL and names its own");
        check(p.blob_takes > 0, "blob race: the worker's thread took some URLs before their revocation");
        os64_dom_blob_usage_t usage = os64_dom_blob_store_usage(p.blobs);
        check(usage.entries == 150, "blob race: what was revoked is gone, what was not is named");
    }
    window_free(&w);
    os64_dom_blob_store_free(p.blobs);
    pair_free(&p);
}

/* terminate() while the worker's script spins: the runtime is cancelled
 * from the window's thread, and the worker's thread unwinds. */
static void case_terminate_mid_task(void)
{
    Pair p;
    pair_init(&p, "postMessage('spinning');for(;;){}");
    Window w;
    bool made = window_make(&w, &p);
    check(made, "terminate: the window's binding");
    if (made) {
        bool ran = window_run(&w, "var heard=0;var w=new Worker('w.js');w.onmessage=function(){heard++};", "page.js");
        /* Wait for the worker to be spinning, then terminate from script. */
        Item *item = ran ? queue_pop(&p.to_window) : NULL;
        if (item != NULL) {
            os64_dom_arrival_refusal_t refusal;
            os64_js_outcome_t out;
            (void)os64_dom_worker_message(w.dom, WORKER_LINK, item->pack, item->length, &refusal, &out);
            os64_dom_pack_free(item->pack);
            free(item);
        }
        ran = ran && window_run(&w, ASSERT_JS "assert(heard===1);w.terminate();", "stop.js");
        check(ran && item != NULL, "terminate: the page heard the worker, then stopped it");
        window_pump(&w, &p);
        check(p.made && p.script_status == OS64_JS_CANCELLED, "terminate: the spinning script was cancelled");
    }
    window_free(&w);
    pair_free(&p);
}

/* close() inside a handler: the host runs no task after it; the page that
 * departs with the worker still live hands it to owner_gone. */
static void case_close_in_handler(void)
{
    Pair p;
    pair_init(&p, "onmessage=function(e){postMessage('before');close();postMessage('after')};");
    Window w;
    bool made = window_make(&w, &p);
    check(made, "close: the window's binding");
    if (made) {
        bool ran = window_run(&w, "var said=[];var w=new Worker('w.js');w.onmessage=function(e){said.push(e.data)};"
                                  "w.postMessage(1);w.postMessage(2);", "page.js");
        check(ran, "close: the page posts twice");
        window_pump(&w, &p);
        check(p.made && p.closed && p.delivered == 1, "close: the worker runs no task after the one that closed");
    }
    window_free(&w);
    pair_free(&p);
}

/* Recursion past the script stack on the worker's own 4 MiB thread is the
 * engine's stack error, as on a window's (its InternalError, where Chrome
 * throws a RangeError), and not a fault. */
static void case_deep_recursion(void)
{
    Pair p;
    pair_init(&p, ASSERT_JS "var depth=0;function f(){depth++;return f()+1}var threw=false;"
                  "try{f()}catch(e){threw=e instanceof RangeError||e.name==='InternalError'}assert(threw&&depth>1000,'depth '+depth);"
                  "postMessage(depth)");
    Window w;
    bool made = window_make(&w, &p);
    check(made, "recursion: the window's binding");
    if (made) {
        bool ran = window_run(&w, "var w=new Worker('w.js');w.onmessage=function(){};", "page.js");
        unsigned delivered = window_pump(&w, &p);
        check(ran && p.made && p.script_status == OS64_JS_OK && delivered == 1,
              "recursion: the worker's deep recursion is the engine's stack error on its own stack");
        if (p.script_status != OS64_JS_OK) printf("  worker: %s\n", p.script_message);
    }
    window_free(&w);
    pair_free(&p);
}

static void case_worker_first(void) { case_made_beside(false); }
static void case_made_together(void) { case_made_beside(true); }

/* Names kept while both threads install, and read by the main thread
 * while the worker's binding installs (core.c, HOST FUNCTION NAMES). */
static void case_host_names(void)
{
    os64_dom_name_host_functions(true);
    case_made_beside(true);
    os64_dom_name_host_functions(false);
}

/* `dom-threads [case]`: every case in order, or the one named alone. */
int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    static const struct {
        const char *name;
        void (*run)(void);
    } cases[] = {{"round-trip", case_round_trip},
                 {"worker-first", case_worker_first},
                 {"made-together", case_made_together},
                 {"blob-race", case_blob_race},
                 {"terminate-mid-task", case_terminate_mid_task},
                 {"close-in-handler", case_close_in_handler},
                 {"deep-recursion", case_deep_recursion},
                 {"host-names", case_host_names}};
    const char *only = argc > 1 ? argv[1] : NULL;
    size_t ran = 0;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        if (only != NULL && strcmp(only, cases[i].name) != 0) continue;
        ran++;
        long before = atomic_load(&s_live);
        cases[i].run();
        long after = atomic_load(&s_live);
        if (after != before) printf("  case %s leaves %ld blocks\n", cases[i].name, after - before);
    }
    if (ran == 0) {
        printf("DOM threads: no case named %s\n", only);
        return 2;
    }
    long live = atomic_load(&s_live);
    if (live != 0) printf("  %ld blocks still live\n", live);
    check(live == 0, "every block libdom and the engine took is given back");
    printf("DOM threads: %u checks, %u failed\n", checks, failures);
    return failures != 0;
}
