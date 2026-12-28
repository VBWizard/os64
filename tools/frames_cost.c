/* frames_cost: what yonder.conf's `frames = on` costs a script, measured on
 * the host. A measuring tool, not a suite: it passes nothing and fails
 * nothing; tools/frames_cost.sh builds it and prints a table.
 *
 * It opens one small page the way yonder does in each MODE, runs the
 * shared setup script (tools/frames_cost.js), then times ROUNDS calls of
 * one part's `<part>Round()`, each followed by the page's timers on a fake
 * clock, and prints the median round. The modes are the steps between the
 * switch's two ends, so a difference can be put on the step that makes it:
 *
 *   none      the document and its page state, no runtime (a page with no
 *             script with the switch off)
 *   off       the switch off: a standalone binding, no browser jobs
 *   jobs      a standalone binding with the browser-job policy
 *   noorigin  the switch's cluster, a binding with no origin
 *   noroot    the cluster and the binding's origin, no root context (so no
 *             window proxy: the origin's own costs)
 *   on        the switch on: cluster, origin, root context and its proxy,
 *             the host's hook (`wanted`), so a frame script touches gets a
 *             context, and the host's frame turn after each round: the
 *             placement stamp compared, the document walked when it moved
 *             (frames_follow)
 *
 * --start opens a page as yonder starts one: its document, state and model,
 * then the runtime in MODE only at the first need, which for a file is a
 * script element in it (START_NEED=1 makes one regardless), so a page with
 * no script makes no runtime in any mode; with the switch on, the document
 * and state then join their cluster with the model borrowing them. Its
 * extra mode `eager` makes `on`'s runtime before the model, for every page.
 * It prints the runtimes it made.
 *
 * Every binding gets a census hook, as yonder's does on every page
 * (scripts.c installs one whenever the page has a record, which is every
 * navigation). The heap is the host's malloc behind os64's allocator names,
 * the clock CLOCK_MONOTONIC: a host time is a ratio and a place to look,
 * never a time on the P5.
 *
 * CSP in the environment is the page's Content-Security-Policy line, as its
 * response would send it (way/csp.h): what a policy costs a part.
 *
 *   frames_cost MODE PARTS.js PART [ROUNDS]
 *   frames_cost MODE --start PAGE.html [PAGES]   (a page's start, by step)
 */
#include <dom/dom.h>
#include <dom/frames.h>
#include <html/html.h>
#include <page/page.h>
#include <way/csp.h>
#include <way/origin.h>
#include <os64/js.h>
#include <os64/js_engine.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <stdint.h>
#include "os64/date.h"

/* tools/test_js_port_calendar.c reads the wall clock from here. */
os64_time_t js_test_clock = {.epoch = 1700000000, .ticks_into_second = 37, .ticks_per_second = 100};
int js_test_clock_failed;

/* os64's allocator, file and clock entry points, answered by the host. The
 * allocator counts live bytes so --start can say what a page holds. */
static size_t live_bytes, peak_bytes;
/* Calls of os64_malloc and of os64_micros, so a round can say how many of
 * each it made (the clock is a system call on os64, a vDSO read here).
 * os64_malloc is below the engine's slab, which serves blocks of 512 bytes
 * or less from 4 KiB arenas: the count is arenas, the engine's larger
 * blocks and the host's own allocations, not the engine's small ones. */
static uint64_t allocations, clock_reads;
/* A host* part's dispatches a round. */
#define HOST_DISPATCHES 2000
typedef struct { size_t size; size_t pad; } Hdr;
void *os64_malloc(size_t n)
{
    allocations++;
    Hdr *h = malloc(sizeof(Hdr) + n);
    if (!h) return NULL;
    h->size = n;
    live_bytes += n;
    if (live_bytes > peak_bytes) peak_bytes = live_bytes;
    return h + 1;
}
void *os64_malloc_from(size_t n, const void *caller) { (void)caller; return os64_malloc(n); }
size_t os64_malloc_size(const void *p) { return p ? ((const Hdr *)p)[-1].size : 0; }
void os64_free(void *p)
{
    if (!p) return;
    live_bytes -= os64_malloc_size(p);
    free((Hdr *)p - 1);
}
void *os64_realloc(void *p, size_t n)
{
    if (!p) return os64_malloc(n);
    if (!n) { os64_free(p); return NULL; }
    void *q = os64_malloc(n);
    if (!q) return NULL;
    size_t o = os64_malloc_size(p);
    memcpy(q, p, o < n ? o : n);
    os64_free(p);
    return q;
}
void *os64_calloc(size_t c, size_t s)
{
    if (s && c > SIZE_MAX / s) return NULL;
    void *p = os64_malloc(c * s);
    if (p) memset(p, 0, c * s);
    return p;
}
const char *os64_getenv(const char *key) { return getenv(key); }
int64_t os64_write(int32_t fd, const void *data, size_t n) { (void)fd; (void)data; return (int64_t)n; }
void os64_exit(int32_t status) { exit(status); }
int64_t os64_open(const char *path, const char *mode) { (void)path; (void)mode; return -1; }
int64_t os64_read(int32_t h, void *b, size_t s) { (void)h; (void)b; (void)s; return -1; }
int64_t os64_close(int32_t h) { (void)h; return 0; }
void os64_yield(void) {}
static uint64_t mono_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}
int64_t os64_micros(void) { clock_reads++; return (int64_t)(mono_ns() / 1000); }
/* The page's clock: timers fire by moving it, never by waiting. */
static uint64_t fake_ms;
static uint64_t now_ms(void *o) { (void)o; return fake_ms; }
static uint64_t now_us(void *o) { (void)o; return fake_ms * 1000; }

static const char page_html[] =
    "<!doctype html><html><head><title>bench</title></head><body>"
    "<h1>JavaScript in a page</h1><p>text</p><pre id=out></pre><div id=work></div>"
    "<div id=named style=\"display: none\"></div></body></html>";

static char *read_file(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(2); }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)n + 1);
    if (!b || fread(b, 1, (size_t)n, f) != (size_t)n) exit(2);
    b[n] = 0;
    fclose(f);
    *len = (size_t)n;
    return b;
}

typedef struct {
    os64_js_runtime_t *rt;
    os64_dom_cluster_t *cluster;
    os64_dom_t *dom;
    os64_dom_context_t *context;
    os64_html_document_t *doc;
    os64_page_state_t *state;
    bool consumed;
} Page;

static size_t misses_heard;
static void heard(void *opaque, const char *name) { (void)opaque; (void)name; misses_heard++; }

/* THE HOST'S HOOK in `on` mode, as yonder's frames switch sets one: a frame
 * script touches gets a same-origin child showing a small document, named
 * by its iframe's name attribute, so a part can have live frames. */
static const char child_html[] = "<!doctype html><html><head><title>child</title></head><body></body></html>";
static size_t frames_made;
/* The frames' bindings, in the order they were made, for their timers
 * (drain_timers); a cluster makes at most 64 frames. */
static os64_dom_t *frame_bindings[64];
static void wanted(void *opaque, os64_dom_t *holder, const os64_html_node_t *element)
{
    Page *p = opaque;
    if (holder != p->dom) return;
    os64_html_options_t ho = os64_html_options_default();
    ho.charset = "utf-8";
    os64_html_parser_t *parser = os64_html_parser_new(&ho);
    os64_html_parser_feed(parser, child_html, sizeof(child_html) - 1);
    os64_html_document_t *doc = os64_html_parser_finish(parser);
    os64_page_state_t *state = os64_page_state_create(doc, 0);
    os64_dom_options_t o = os64_dom_default_options();
    o.url = "https://a.test/child";
    o.modern = true;
    o.now_ms = now_ms;
    o.now_us = now_us;
    os64_dom_installation_t installation = {.engine_headroom = OS64_DOM_CHILD_ENGINE_HEADROOM};
    installation.now_ms = fake_ms;
    installation.now_us = fake_ms * 1000;
    for (unsigned i = 0; i < OS64_DOM_TIMING_COUNT; ++i) installation.timing.at[i] = OS64_DOM_TIMING_NOT_YET;
    way_origin_t origin;
    way_origin_of("https://a.test/", 0, &origin);
    os64_js_outcome_t out;
    os64_dom_child_t child = os64_dom_create_child_with_origin(p->cluster, doc, state, &o, &installation, &origin,
        &out);
    if (!child.consumed) {
        os64_page_state_free(state);
        os64_html_document_free(doc);
    }
    if (child.state != OS64_DOM_CHILD_ACTIVE) return;
    const os64_html_attr_t *name = os64_html_attr(element, "name");
    if (os64_dom_context_create(p->cluster, p->context, child.binding, element, name ? name->value : "", &out).context &&
        frames_made < sizeof(frame_bindings) / sizeof(frame_bindings[0]))
        frame_bindings[frames_made++] = child.binding;
}
/* THE HOST'S FRAME TURN in `on` mode, as yonder's frames switch keeps one
 * (yonder.c, frames_turn): once a round (yonder turns once a pass) it
 * compares the document's placement stamp (os64_html_iframe_placed) with
 * the one it saw last, and only when it moved walks the document for its
 * connected iframes. */
static uint64_t frames_stamp;
static size_t frames_walks, frames_found;
static void frames_follow(Page *p, const char *mode)
{
    if (strcmp(mode, "on") && strcmp(mode, "eager")) return;
    uint64_t stamp = os64_html_iframe_placed(p->doc);
    if (stamp == frames_stamp) return;
    frames_stamp = stamp;
    frames_walks++;
    const os64_html_node_t *root = p->doc->document;
    for (const os64_html_node_t *n = root; n; n = os64_html_shadow_including_next(root, n))
        frames_found += n->kind == OS64_HTML_ELEMENT && n->ns == OS64_HTML_NS_HTML && n->tag == OS64_HTML_TAG_IFRAME;
}
/* --start's steps, summed over the pages opened. */
static double t_runtime, t_output, t_intl, t_cluster, t_dom, t_context;

/* Runtimes made, for --start's count. */
static unsigned runtimes_made;

static void open_document(Page *p, const char *html, size_t html_len)
{
    memset(p, 0, sizeof(*p));
    os64_html_options_t ho = os64_html_options_default();
    ho.charset = "utf-8";
    os64_html_parser_t *parser = os64_html_parser_new(&ho);
    os64_html_parser_feed(parser, html, html_len);
    p->doc = os64_html_parser_finish(parser);
    p->state = os64_page_state_create(p->doc, 0);
}

/* The page's runtime and binding in MODE (`eager` is `on`'s steps). */
static int open_runtime(Page *p, const char *mode)
{
    bool off = !strcmp(mode, "off"), jobs = !strcmp(mode, "jobs"), noorigin = !strcmp(mode, "noorigin"),
         noroot = !strcmp(mode, "noroot"), on = !strcmp(mode, "on") || !strcmp(mode, "eager");
    if (!off && !jobs && !noorigin && !noroot && !on) { fprintf(stderr, "unknown mode %s\n", mode); return -1; }
    os64_js_config_t config = {os64_js_default_limits()};
    config.limits.stack_bytes = 1024 * 1024;
    config.limits.memory_bytes = (size_t)512 << 20;
    config.limits.execution_ms = 600000;
    config.limits.jobs_per_turn = (uint64_t)1 << 20;
    os64_js_outcome_t out;
    uint64_t t0 = mono_ns();
    if (os64_js_create_with_teardown(&config, OS64_JS_TEARDOWN_RECLAIM, OS64_JS_ABI_ID, &p->rt, &out) != OS64_JS_OK) {
        fprintf(stderr, "runtime: %s\n", out.message);
        return -1;
    }
    runtimes_made++;
    uint64_t t1 = mono_ns();
    /* yonder installs output and Intl before a browser-jobs binding or a
     * cluster opens its installation task (scripts.c ensure_runtime). */
    if (os64_js_install_output(p->rt, 1, OS64_JS_OUTPUT_CONSOLE, &out) != OS64_JS_OK) return -1;
    uint64_t t2 = mono_ns();
    if (!getenv("NOINTL") && os64_js_install_intl(p->rt, "en-US", &out) != OS64_JS_OK) {
        fprintf(stderr, "intl: %s\n", out.message);
        return -1;
    }
    uint64_t t3 = mono_ns();
    os64_dom_options_t o = os64_dom_default_options();
    o.url = "https://a.test/page";
    o.modern = true;
    o.shadow_trees = true;
    o.ranges = true;
    o.now_ms = now_ms;
    o.now_us = now_us;
    const char *sent = getenv("CSP");
    if (sent) o.policies = way_csp_hear(NULL, "Content-Security-Policy", 23, sent, strlen(sent));
    uint64_t t4 = t3, t5;
    if (off || jobs) {
        p->dom = os64_dom_create_with_audio_renderer(p->rt, p->doc, p->state, &o, jobs, NULL, NULL, &out);
        t5 = t4 = mono_ns();
    } else {
        const os64_dom_cluster_limits_t lim = {SIZE_MAX, SIZE_MAX, SIZE_MAX, SIZE_MAX, SIZE_MAX};
        p->cluster = os64_dom_cluster_create_with_browser_jobs(p->rt, &lim, &out);
        if (!p->cluster) { fprintf(stderr, "cluster: %s\n", out.message); return -1; }
        t4 = mono_ns();
        os64_js_realm_t *realm = os64_js_primary_realm(p->rt, OS64_JS_ABI_ID, &out);
        way_origin_t origin;
        way_origin_of("https://a.test/", 0, &origin);
        os64_dom_admission_t a = noorigin
            ? os64_dom_create_in_realm(p->cluster, realm, p->doc, p->state, &o, &out)
            : os64_dom_create_in_realm_with_origin(p->cluster, realm, p->doc, p->state, &o, &origin, &out);
        p->dom = a.binding;
        p->consumed = a.consumed;
        t5 = mono_ns();
        if (!p->dom) { fprintf(stderr, "dom: %s\n", out.message); return -1; }
        if (on) {
            os64_dom_context_result_t r = os64_dom_context_create(p->cluster, NULL, p->dom, NULL, "", &out);
            if (!r.context) { fprintf(stderr, "context: %s\n", out.message); return -1; }
            p->context = r.context;
            if (os64_dom_frames_wanted(p->cluster, wanted, p, &out) != OS64_JS_OK) {
                fprintf(stderr, "hook: %s\n", out.message);
                return -1;
            }
        }
    }
    uint64_t t6 = mono_ns();
    if (!p->dom) { fprintf(stderr, "dom: %s\n", out.message); return -1; }
    os64_dom_set_global_miss(p->dom, heard, NULL);
    t_runtime += (t1 - t0) / 1e6;
    t_output += (t2 - t1) / 1e6;
    t_intl += (t3 - t2) / 1e6;
    t_cluster += p->cluster ? (t4 - t3) / 1e6 : 0;
    t_dom += (p->cluster ? t5 - t4 : t4 - t3) / 1e6;
    t_context += (t6 - t5) / 1e6;
    return 0;
}

static int open_page(Page *p, const char *mode, const char *html, size_t html_len)
{
    open_document(p, html, html_len);
    return !strcmp(mode, "none") ? 0 : open_runtime(p, mode);
}

/* Whether the page holds a script element, the first need --start's page
 * can have (yonder's other needs are a person's or a timer's). */
static bool page_has_script(const os64_html_document_t *doc)
{
    for (const os64_html_node_t *n = doc->document; n; ) {
        if (os64_dom_script_kind(n) != OS64_DOM_SCRIPT_NONE) return true;
        if (n->first_child) { n = n->first_child; continue; }
        while (n && !n->next) n = n->parent;
        if (n) n = n->next;
    }
    return false;
}

static void close_page(Page *p)
{
    if (p->cluster) {
        os64_dom_cluster_drain(p->cluster);
        os64_js_destroy(p->rt);
        os64_dom_cluster_free(p->cluster);
    } else if (p->rt) {
        os64_dom_drain(p->dom);
        os64_js_destroy(p->rt);
        os64_dom_free(p->dom);
        os64_page_state_free(p->state);
        os64_html_document_free(p->doc);
        return;
    }
    if (!p->consumed) {
        os64_page_state_free(p->state);
        os64_html_document_free(p->doc);
    }
}

static int run(Page *p, const char *src, const char *name)
{
    os64_js_outcome_t out;
    if (os64_js_run(p->rt, src, strlen(src), name, &out) != OS64_JS_OK) {
        fprintf(stderr, "%s: status %d %s\n%s\n", name, out.status, out.message, out.stack_trace);
        return -1;
    }
    return 0;
}

/* The page's timers and its frames', the earliest first, each fired on its
 * own binding as yonder's turns fire it, the clock moved to it. */
static void drain_timers(Page *p)
{
    os64_js_outcome_t out;
    for (;;) {
        os64_dom_t *dom = p->dom;
        uint64_t next = os64_dom_timer_next(dom);
        for (size_t i = 0; i < frames_made; i++) {
            uint64_t at = os64_dom_timer_next(frame_bindings[i]);
            if (at < next) { next = at; dom = frame_bindings[i]; }
        }
        if (next == UINT64_MAX) break;
        if (next > fake_ms) fake_ms = next;
        if (!os64_dom_timer_fire(dom, fake_ms, &out)) break;
        if (out.status != OS64_JS_OK) { fprintf(stderr, "timer: %d %s\n", out.status, out.message); break; }
    }
}

static int start(const char *mode, const char *path, int pages)
{
    size_t len;
    char *html = read_file(path, &len);
    double total = 0;
    size_t peak = 0, held = 0;
    runtimes_made = 0;
    bool eager = !strcmp(mode, "eager");
    for (int i = 0; i < pages; i++) {
        Page p;
        size_t base = live_bytes;
        peak_bytes = live_bytes;
        uint64_t t0 = mono_ns();
        /* yonder's start: the document, its state and the page's model,
         * and the runtime at the first need, which in either mode comes
         * after the model (scripts.c ensure_runtime); `eager` makes it
         * before the model, as the switch did before the runtime was made
         * at first need. */
        open_document(&p, html, len);
        if (eager && open_runtime(&p, mode) < 0) return 1;
        os64_page_t *model = os64_page_build(p.doc, "https://a.test/page", NULL, p.state);
        if (!model) { fprintf(stderr, "model\n"); return 1; }
        if (!eager && strcmp(mode, "none") && (getenv("START_NEED") || page_has_script(p.doc)) &&
            open_runtime(&p, mode) < 0) return 1;
        total += (mono_ns() - t0) / 1e6;
        if (peak_bytes - base > peak) peak = peak_bytes - base;
        held = live_bytes - base;
        /* Models first: a state group refuses to be freed while one borrows. */
        os64_page_free(model);
        close_page(&p);
    }
    printf("START %s: %.3f ms a page (runtime %.3f output %.3f intl %.3f cluster %.3f binding %.3f context %.3f); "
           "held after start %zu bytes, peak %zu; runtimes made %u\n", mode, total / pages, t_runtime / pages,
           t_output / pages, t_intl / pages, t_cluster / pages, t_dom / pages, t_context / pages, held, peak,
           runtimes_made);
    free(html);
    return 0;
}

static int compare(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y;
}

int main(int argc, char **argv)
{
    if (argc < 4) {
        fprintf(stderr, "usage: frames_cost MODE PARTS.js PART [ROUNDS] | frames_cost MODE --start PAGE.html [PAGES]\n");
        return 2;
    }
    const char *mode = argv[1];
    if (!strcmp(argv[2], "--start")) return start(mode, argv[3], argc > 4 ? atoi(argv[4]) : 20);
    size_t slen;
    char *setup = read_file(argv[2], &slen);
    const char *part = argv[3];
    int rounds = argc > 4 ? atoi(argv[4]) : 7;
    if (rounds < 1) rounds = 1;
    Page p;
    if (open_page(&p, mode, page_html, sizeof(page_html) - 1) < 0) return 1;
    if (run(&p, setup, argv[2]) < 0) return 1;
    drain_timers(&p);
    char call[256];
    snprintf(call, sizeof(call), "prepare_%s()", part);
    if (run(&p, call, "prepare") < 0) return 1;
    drain_timers(&p);
    frames_follow(&p, mode);
    double *t = calloc((size_t)rounds, sizeof(double));
    double sum = 0;
    snprintf(call, sizeof(call), "%sRound()", part);
    /* A part named host*: the round is the host's own dispatches of `ping`
     * at window (os64_dom_dispatch, one task each, the way a click reaches
     * a listener), the part's prepare having added the listeners. */
    bool host = !strncmp(part, "host", 4);
    const os64_dom_event_t ping = {.type = "ping"};
    uint64_t allocations_before = allocations, clock_reads_before = clock_reads;
    for (int r = 0; r < rounds; r++) {
        uint64_t t0 = mono_ns();
        if (host) {
            for (int i = 0; i < HOST_DISPATCHES; i++) {
                os64_js_outcome_t out;
                bool prevented;
                if (os64_dom_dispatch(p.dom, NULL, &ping, &prevented, &out) != OS64_JS_OK) {
                    fprintf(stderr, "%s: dispatch %d %s\n", part, out.status, out.message);
                    return 1;
                }
            }
        } else if (run(&p, call, part) < 0) return 1;
        drain_timers(&p);
        frames_follow(&p, mode);
        t[r] = (mono_ns() - t0) / 1e6;
        sum += t[r];
    }
    qsort(t, (size_t)rounds, sizeof(double), compare);
    printf("RESULT %s %s %.2f (median round %.3f) heard %zu frames %zu walks %zu (iframes seen %zu); a round: allocations %llu, "
           "clock reads %llu\n", mode, part, sum, t[rounds / 2], misses_heard, frames_made,
           frames_walks, frames_found,
           (unsigned long long)((allocations - allocations_before) / (uint64_t)rounds),
           (unsigned long long)((clock_reads - clock_reads_before) / (uint64_t)rounds));
    free(t);
    close_page(&p);
    free(setup);
    return 0;
}
