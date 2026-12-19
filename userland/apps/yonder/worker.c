// worker.c: a window's dedicated workers (worker.h; WORKERS.md § Threads,
// and the design state's tables, which § W1, as built carries).

#include "worker.h"

#include "dom/workers.h"
#include "links.h"
#include "os64/bell.h"
#include "os64/js.h"
#include "os64/js_engine.h"
#include "os64/lock.h"
#include "os64/os64.h"
#include "os64/thread.h"
#include "scripts.h"
#include "ticker.h"
#include "tls/tls.h"

// A worker's name in its lines and its console's prefix: its address,
// as a script's is.
#define WORKER_KEY_MAX (OS64_DOM_URL_MAX + 8)
// The names a worker's script missed, kept on its thread and folded into
// its page's census with its end.
#define WORKER_MISSES 32u
#define WORKER_MISS_NAME 96u
#define WORKER_SENTENCE 192u
// A worker's token: a serial above four low bits of 15, which no link to
// another window has (links.c names its slots 1 to LINKS_SLOTS there), so
// a token the window's providers are handed names one or the other.
#define WORKER_TOKEN_LOW 15u
_Static_assert(LINKS_SLOTS < WORKER_TOKEN_LOW, "a link's token never has a worker's low bits");

typedef enum { W_WAITING, W_STARTING, W_RUNNING, W_CLOSING, W_ENDED } WState;

// An item on an inbox. A NOTE is a FAILED line a worker's binding told
// (options.failed), which its page's record takes in order with the rest.
enum { ITEM_NOTE = YONDER_WORKER_ITEM_END + 1 };

typedef struct {
    int kind;
    uint64_t queued_ms;
    uint8_t *pack;
    size_t length;
    char *message, *filename;   // an ERROR's; a NOTE's line is its message
    uint32_t line, column;
} Item;

// A ring of items, doubling under its record's lock (an allocation that
// lock is held across), with the bytes it holds tallied against
// YONDER_WORKER_INBOX_BYTES.
typedef struct {
    Item *slots;
    uint32_t cap, head, count;
    size_t bytes, peak;
} Inbox;

typedef struct Miss {
    char kind[8];
    char name[WORKER_MISS_NAME];
    uint32_t times;
} Miss;

typedef struct Record Record;
typedef struct WThread WThread;

struct Record {
    Record *next;               // the window's list, oldest first
    yonder_workers_t *w;
    os64_lock_t lock;
    // Written once at the start, read by both threads after.
    os64_dom_link_t token;
    char *url, *name, *agent;
    size_t name_length;
    os64_dom_credentials_t credentials;
    uint64_t memory, execution_ms;
    int32_t console;
    os64_dom_blob_store_t *blobs;
    char key[WORKER_KEY_MAX];   // "worker <address>"
    // The window's alone.
    os64_dom_t *owner;          // NULL once its document is gone
    uint64_t job;               // its script's fetch while WAITING
    bool script_ready, waited, given;
    WThread *thread;
    // The script, the window's until a thread is given the record, then
    // read by that thread alone.
    char *source, *final_url;
    size_t length;
    // Under the lock.
    WState state;
    Inbox inbox[2];             // [0] to the worker, [1] to the page
    bool page_closed;           // the page hears nothing more: an append is freed
    os64_bell_t *bell;          // the serving thread's, while it serves
    os64_js_runtime_t *runtime; // published while RUNNING
    // Its thread is waiting for work, with its next timer or message due
    // at `parked_due` (UINT64_MAX for none): yonder_workers_quiet's.
    bool parked;
    uint64_t parked_due;
    yonder_worker_end_t end;
    char why[WORKER_SENTENCE];
    uint64_t ended_ms;
    yonder_worker_numbers_t numbers;
    uint32_t broken;
    char broken_first[WORKER_SENTENCE];
    Miss misses[WORKER_MISSES];
    uint32_t nmisses;
};

struct WThread {
    yonder_workers_t *w;
    int64_t handle;             // negative: none made
    os64_bell_t bell;
    os64_lock_t lock;           // guards slot and leaving
    Record *slot;
    bool leaving;
    Record *serving;            // the window's view: the record it gave
};

struct yonder_workers {
    yonder_workers_env_t env;
    Record *records;
    uint64_t serial;
    WThread threads[YONDER_WORKERS_LIVE];
    uint32_t nthreads;
    yonder_workers_counts_t counts;
};

static uint64_t now_ms(void *opaque)
{
    (void)opaque;
    return yonder_now_ms();
}

static uint64_t now_us(void *opaque)
{
    (void)opaque;
    return yonder_now_us();
}

static bool entropy(void *opaque, uint8_t *out, size_t length)
{
    (void)opaque;
    return os64_tls_entropy(out, length);
}

static char *copy_span(const char *text, size_t length)
{
    char *copy = os64_malloc(length + 1);
    if (copy != NULL) {
        os64_memcpy(copy, text, length);
        copy[length] = '\0';
    }
    return copy;
}

static char *copy_text(const char *text)
{
    return text != NULL ? copy_span(text, os64_strlen(text)) : NULL;
}

// ── Inboxes ─────────────────────────────────────────────────────────────

static size_t item_bytes(const Item *it)
{
    size_t bytes = YONDER_WORKER_ITEM_BYTES + it->length;
    if (it->message != NULL)
        bytes += os64_strlen(it->message);
    if (it->filename != NULL)
        bytes += os64_strlen(it->filename);
    return bytes;
}

static void item_release(Item *it)
{
    os64_dom_pack_free(it->pack);
    os64_free(it->message);
    os64_free(it->filename);
    os64_memset(it, 0, sizeof(*it));
}

// Under the record's lock. 1 appended (the inbox owns the item's
// storage now), 0 past the bound, -1 no memory for the ring; on 0 and -1
// the caller still owns it.
static int inbox_append(Inbox *b, const Item *it)
{
    size_t bytes = item_bytes(it);
    if (bytes > YONDER_WORKER_INBOX_BYTES - b->bytes)
        return 0;
    if (b->count == b->cap) {
        uint32_t cap = b->cap != 0 ? b->cap * 2 : YONDER_WORKER_INBOX_SLOTS;
        Item *slots = os64_calloc(cap, sizeof(*slots));
        if (slots == NULL)
            return -1;
        for (uint32_t i = 0; i < b->count; i++)
            slots[i] = b->slots[(b->head + i) % b->cap];
        os64_free(b->slots);
        b->slots = slots;
        b->cap = cap;
        b->head = 0;
    }
    b->slots[(b->head + b->count) % b->cap] = *it;
    b->count++;
    b->bytes += bytes;
    if (b->bytes > b->peak)
        b->peak = b->bytes;
    return 1;
}

// Under the record's lock: the head, taken.
static bool inbox_take(Inbox *b, Item *out)
{
    if (b->count == 0)
        return false;
    *out = b->slots[b->head];
    os64_memset(&b->slots[b->head], 0, sizeof(*out));
    b->head = (b->head + 1) % b->cap;
    b->count--;
    b->bytes -= item_bytes(out);
    return true;
}

// Under the record's lock: every item freed.
static void inbox_drop(Inbox *b)
{
    Item it;
    while (inbox_take(b, &it))
        item_release(&it);
}

static void inbox_free(Inbox *b)
{
    inbox_drop(b);
    os64_free(b->slots);
    os64_memset(b, 0, sizeof(*b));
}

// ── Records ─────────────────────────────────────────────────────────────

static Record *record_find(const yonder_workers_t *w, os64_dom_link_t token)
{
    for (Record *r = w->records; r != NULL && token != OS64_DOM_NO_LINK; r = r->next)
        if (r->token == token)
            return r;
    return NULL;
}

// Under the record's lock: CLOSING for `end`, the first reason kept, the
// runtime cancelled and the serving thread rung, so a task under way
// unwinds and no task starts again. False when it was closing already.
static bool record_close(Record *r, yonder_worker_end_t end, const char *why)
{
    if (r->state >= W_CLOSING)
        return false;
    r->state = W_CLOSING;
    r->end = end;
    if (why != NULL)
        os64_strcopy(r->why, sizeof(r->why), why);
    if (r->runtime != NULL)
        os64_js_cancel(r->runtime);
    if (r->bell != NULL)
        (void)os64_bell_ring(r->bell);
    return true;
}

// The window's end of a record no thread was given: ENDED now, its fetch
// cancelled, its worker inbox freed here.
static void record_end_waiting(Record *r, yonder_worker_end_t end, const char *why)
{
    if (r->job != 0 && r->w->env.cancel != NULL)
        r->w->env.cancel(r->w->env.opaque, r->job);
    r->job = 0;
    os64_lock_acquire(&r->lock);
    (void)record_close(r, end, why);
    inbox_drop(&r->inbox[0]);
    r->state = W_ENDED;
    r->ended_ms = yonder_now_ms();
    os64_lock_release(&r->lock);
}

static void record_unlist(yonder_workers_t *w, Record *r)
{
    for (Record **at = &w->records; *at != NULL; at = &(*at)->next)
        if (*at == r) {
            *at = r->next;
            break;
        }
    r->next = NULL;
}

// A record the window has taken the end of, or whose owner is gone and
// which has ended: off the list and freed, its hold on the store let go.
static void record_free(yonder_workers_t *w, Record *r)
{
    record_unlist(w, r);
    // ENDED: its thread is done with it, and idle again.
    if (r->thread != NULL) {
        r->thread->serving = NULL;
        w->counts.live--;
    }
    inbox_free(&r->inbox[0]);
    inbox_free(&r->inbox[1]);
    os64_dom_blob_store_free(r->blobs);
    os64_free(r->url);
    os64_free(r->name);
    os64_free(r->agent);
    os64_free(r->source);
    os64_free(r->final_url);
    os64_free(r);
}

// The window's `workers:` line (WORKERS.md § The record and the replay),
// on `owner`'s record as it stands now.
static void counts_said(yonder_workers_t *w, os64_dom_t *owner)
{
    if (w->env.fact == NULL || owner == NULL)
        return;
    const yonder_workers_counts_t *c = &w->counts;
    char line[160];
    os64_snprintf(line, sizeof(line),
                  "%lu started, %lu ended, %lu terminated, %lu failed, at most %lu at once, %lu waited for one to end",
                  (unsigned long)c->started, (unsigned long)c->ended, (unsigned long)c->terminated,
                  (unsigned long)c->failed, (unsigned long)c->live_peak, (unsigned long)c->waited);
    w->env.fact(w->env.opaque, owner, "workers", line);
}

yonder_workers_t *yonder_workers_new(const yonder_workers_env_t *env)
{
    if (env == NULL || env->ring == NULL)
        return NULL;
    yonder_workers_t *w = os64_calloc(1, sizeof(*w));
    if (w == NULL)
        return NULL;
    w->env = *env;
    for (uint32_t i = 0; i < YONDER_WORKERS_LIVE; i++) {
        w->threads[i].w = w;
        w->threads[i].handle = -1;
        w->threads[i].bell = (os64_bell_t)OS64_BELL_NONE;
    }
    return w;
}

os64_dom_link_t yonder_workers_start(yonder_workers_t *w, const yonder_worker_spec_t *spec)
{
    if (w == NULL || spec == NULL || spec->owner == NULL || spec->url == NULL)
        return OS64_DOM_NO_LINK;
    Record *r = os64_calloc(1, sizeof(*r));
    if (r == NULL)
        return OS64_DOM_NO_LINK;
    r->w = w;
    r->url = copy_text(spec->url);
    r->name = copy_span(spec->name != NULL ? spec->name : "", spec->name != NULL ? spec->name_length : 0);
    r->agent = spec->agent != NULL ? copy_text(spec->agent) : NULL;
    if (r->url == NULL || r->name == NULL || (spec->agent != NULL && r->agent == NULL)) {
        os64_free(r->url);
        os64_free(r->name);
        os64_free(r->agent);
        os64_free(r);
        return OS64_DOM_NO_LINK;
    }
    r->name_length = spec->name != NULL ? spec->name_length : 0;
    r->credentials = spec->credentials;
    r->memory = spec->memory;
    r->execution_ms = spec->execution_ms;
    r->console = spec->console;
    r->blobs = spec->blobs != NULL ? os64_dom_blob_store_hold(spec->blobs) : NULL;
    os64_snprintf(r->key, sizeof(r->key), "worker %s", r->url);
    r->owner = spec->owner;
    r->token = (os64_dom_link_t)(++w->serial << 4) | WORKER_TOKEN_LOW;
    r->state = W_WAITING;
    // Its script is asked for on the pool, which answers at the window's
    // next completions (yonder_workers_script), never inside this call.
    r->job = w->env.fetch != NULL ? w->env.fetch(w->env.opaque, r->owner, r->token, r->url, r->credentials) : 0;
    if (r->job == 0) {
        record_free(w, r);
        return OS64_DOM_NO_LINK;
    }
    Record **at = &w->records;
    while (*at != NULL)
        at = &(*at)->next;
    *at = r;
    w->counts.started++;
    counts_said(w, r->owner);
    return r->token;
}

void yonder_workers_script(yonder_workers_t *w, os64_dom_link_t token, bool ok, char *source, size_t length,
                           const char *final_url)
{
    Record *r = w != NULL ? record_find(w, token) : NULL;
    // script_ready first: a record with no script was given no thread, so
    // its state is the window's alone and read here without the lock.
    if (r == NULL || r->script_ready || r->state != W_WAITING) {
        os64_free(source);
        return;
    }
    r->job = 0;
    char *final = ok ? copy_text(final_url != NULL ? final_url : r->url) : NULL;
    if (!ok || source == NULL || final == NULL) {
        os64_free(source);
        os64_free(final);
        record_end_waiting(r, YONDER_WORKER_END_FAILED,
                           ok ? "no memory for its script" : "its script could not be fetched");
        w->env.ring(w->env.opaque);
        return;
    }
    r->source = source;
    r->length = length;
    r->final_url = final;
    r->script_ready = true;
    w->env.ring(w->env.opaque);
}

os64_dom_link_answer_t yonder_workers_post(yonder_workers_t *w, os64_dom_link_t token, uint8_t *pack,
                                           size_t length)
{
    Record *r = w != NULL ? record_find(w, token) : NULL;
    if (r == NULL)
        return OS64_DOM_LINK_CLOSED;
    Item it = {.kind = YONDER_WORKER_ITEM_MESSAGE, .queued_ms = yonder_now_ms(), .pack = pack, .length = length};
    os64_lock_acquire(&r->lock);
    int appended = r->state < W_CLOSING ? inbox_append(&r->inbox[0], &it) : -2;
    if (appended == 0)
        (void)record_close(r, YONDER_WORKER_END_FAILED, "its inbox passed 256 MiB");
    else if (appended > 0 && r->bell != NULL)
        (void)os64_bell_ring(r->bell);
    bool waiting = appended == 0 && r->thread == NULL;
    os64_lock_release(&r->lock);
    // A WAITING record the bound ended has no thread to end it.
    if (waiting) {
        record_end_waiting(r, YONDER_WORKER_END_FAILED, NULL);
        w->env.ring(w->env.opaque);
    }
    return appended > 0 ? OS64_DOM_LINK_OK : OS64_DOM_LINK_CLOSED;
}

// terminate() and an owner gone alike: CLOSING, the page's inbox dropped
// so nothing more of the worker's is heard, and a record no thread holds
// ended at once.
static Record *record_stop(yonder_workers_t *w, os64_dom_link_t token)
{
    Record *r = w != NULL ? record_find(w, token) : NULL;
    if (r == NULL)
        return NULL;
    os64_lock_acquire(&r->lock);
    (void)record_close(r, YONDER_WORKER_END_TERMINATED, NULL);
    inbox_drop(&r->inbox[1]);
    r->page_closed = true;
    bool waiting = r->state != W_ENDED && r->thread == NULL;
    os64_lock_release(&r->lock);
    if (waiting)
        record_end_waiting(r, YONDER_WORKER_END_TERMINATED, NULL);
    return r;
}

void yonder_workers_terminate(yonder_workers_t *w, os64_dom_link_t token)
{
    (void)record_stop(w, token);
}

void yonder_workers_owner_gone(yonder_workers_t *w, os64_dom_link_t token)
{
    Record *r = record_stop(w, token);
    if (r == NULL)
        return;
    r->owner = NULL;
    // Called from inside the owner's binding as it goes: the turn frees
    // what ended, never this call.
    w->env.ring(w->env.opaque);
}

// ── The worker's thread ─────────────────────────────────────────────────

// What a serving thread keeps for the record it serves: written by it
// alone, stored into the record at the end.
typedef struct {
    Record *r;
    os64_dom_t *dom;
    Miss misses[WORKER_MISSES];
    uint32_t nmisses;
    yonder_worker_numbers_t numbers;
} Serving;

// The worker's side of the link: its POSTs onto the page's inbox, which
// is bounded as the worker's is.
static os64_dom_link_answer_t serving_link(void *opaque, os64_dom_link_t worker, const os64_dom_link_ask_t *ask)
{
    Serving *s = opaque;
    Record *r = s->r;
    if (worker != r->token || ask->verb != OS64_DOM_LINK_POST)
        return OS64_DOM_LINK_CLOSED;
    Item it = {.kind = YONDER_WORKER_ITEM_MESSAGE, .queued_ms = yonder_now_ms(), .pack = ask->pack,
               .length = ask->pack_length};
    os64_lock_acquire(&r->lock);
    int appended = r->page_closed ? -2 : inbox_append(&r->inbox[1], &it);
    if (appended == 0)
        (void)record_close(r, YONDER_WORKER_END_FAILED, "its page's inbox passed 256 MiB");
    os64_lock_release(&r->lock);
    if (appended > 0)
        r->w->env.ring(r->w->env.opaque);
    // The poster frees a pack not taken; a closed page takes it and frees
    // it here, as a message nobody hears.
    if (appended == -2) {
        os64_dom_pack_free(ask->pack);
        return OS64_DOM_LINK_OK;
    }
    return appended > 0 ? OS64_DOM_LINK_OK : OS64_DOM_LINK_CLOSED;
}

// An item with text onto the page's inbox: the strings made before the
// lock, freed here when it is not taken.
static void serving_tell(Record *r, int kind, const char *message, const char *filename, uint32_t line,
                         uint32_t column)
{
    Item it = {.kind = kind, .queued_ms = yonder_now_ms(), .message = copy_text(message),
               .filename = filename != NULL ? copy_text(filename) : NULL, .line = line, .column = column};
    if (it.message == NULL || (filename != NULL && it.filename == NULL)) {
        item_release(&it);
        return;
    }
    os64_lock_acquire(&r->lock);
    int appended = r->page_closed ? -2 : inbox_append(&r->inbox[1], &it);
    if (appended == 0)
        (void)record_close(r, YONDER_WORKER_END_FAILED, "its page's inbox passed 256 MiB");
    os64_lock_release(&r->lock);
    if (appended > 0)
        r->w->env.ring(r->w->env.opaque);
    else
        item_release(&it);
}

// An error the worker's global did not cancel: its owner's to hear.
static void serving_report(void *opaque, os64_dom_link_t worker, const os64_dom_worker_report_t *report)
{
    Serving *s = opaque;
    if (worker == s->r->token)
        serving_tell(s->r, YONDER_WORKER_ITEM_ERROR, report->message, report->filename, report->line,
                     report->column);
}

// A failure the binding told beyond the task's own (a rejection nothing
// handled, an error a listener threw): a FAILED line of the worker's.
static void serving_failed(void *opaque, const char *task, const char *message, const char *stack)
{
    (void)task;
    (void)stack;
    Serving *s = opaque;
    serving_tell(s->r, ITEM_NOTE, message, NULL, 0, 0);
}

static void serving_broken(void *opaque, const char *sentence)
{
    Serving *s = opaque;
    Record *r = s->r;
    os64_lock_acquire(&r->lock);
    if (r->broken++ == 0)
        os64_strcopy(r->broken_first, sizeof(r->broken_first), sentence);
    os64_lock_release(&r->lock);
}

static void serving_miss(Serving *s, const char *kind, const char *name)
{
    for (uint32_t i = 0; i < s->nmisses; i++)
        if (os64_streq(s->misses[i].kind, kind) && os64_streq(s->misses[i].name, name)) {
            s->misses[i].times++;
            return;
        }
    if (s->nmisses == WORKER_MISSES || os64_strlen(name) >= WORKER_MISS_NAME)
        return;
    Miss *m = &s->misses[s->nmisses++];
    os64_strcopy(m->kind, sizeof(m->kind), kind);
    os64_strcopy(m->name, sizeof(m->name), name);
    m->times = 1;
}

static void serving_global_miss(void *opaque, const char *name)
{
    serving_miss(opaque, "global", name);
}

static void serving_member_miss(void *opaque, const char *interface, const char *name, bool statics)
{
    char line[WORKER_MISS_NAME];
    int n = os64_snprintf(line, sizeof(line), "%s%s%s", interface, statics ? "::" : ".", name);
    if (n > 0 && (size_t)n < sizeof(line))
        serving_miss(opaque, "member", line);
}

static const char *serving_agent(void *opaque)
{
    Serving *s = opaque;
    return s->r->agent;
}

static bool sticky(os64_js_status_t status)
{
    return status == OS64_JS_LIMIT || status == OS64_JS_CANCELLED || status == OS64_JS_HOST_FAILURE ||
           status == OS64_JS_FAILED_RUNTIME;
}

// A task's outcome, read: its numbers counted, and a sticky one, or the
// worker's own close(), ends the worker. False when the worker is ending.
static bool serving_judged(Serving *s, const os64_js_outcome_t *out, int64_t began)
{
    Record *r = s->r;
    int64_t ended = os64_micros();
    s->numbers.tasks++;
    if (began >= 0 && ended >= began)
        s->numbers.task_us += (uint64_t)(ended - began);
    os64_lock_acquire(&r->lock);
    // The engine's own high-water mark, which a task's garbage, freed
    // before it ends, has raised too.
    if (r->runtime != NULL)
        s->numbers.heap_peak = os64_js_heap_peak(r->runtime);
    if (out->status == OS64_JS_CANCELLED)
        (void)record_close(r, YONDER_WORKER_END_TERMINATED, NULL);
    else if (out->status == OS64_JS_LIMIT)
        (void)record_close(r, YONDER_WORKER_END_FAILED, "over its budget");
    else if (sticky(out->status))
        (void)record_close(r, YONDER_WORKER_END_FAILED, "its runtime failed");
    else if (os64_dom_worker_closed(s->dom))
        (void)record_close(r, YONDER_WORKER_END_CLOSED, NULL);
    bool going = r->state >= W_CLOSING;
    os64_lock_release(&r->lock);
    return !going;
}

// A script that threw leaves the jobs it queued before it threw: drained
// here, as the page's are (scripts.c's drain_after_exception).
static void drain_after_exception(os64_js_runtime_t *runtime, os64_js_outcome_t *out)
{
    os64_js_outcome_t jobs = *out;
    while (jobs.jobs_pending) {
        os64_js_status_t r = os64_js_drain_jobs(runtime, UINT64_MAX, &jobs);
        if (sticky(r)) {
            *out = jobs;
            return;
        }
        if (r != OS64_JS_OK && r != OS64_JS_MORE_JOBS && r != OS64_JS_EXCEPTION && r != OS64_JS_UNHANDLED_REJECTION)
            return;
    }
}

// The worker's script, run as a classic script in its global: named as
// the binding names a script (its failures muted by its response, as a
// page's), what it left owed settled after (the global's error event and
// unhandledrejection).
static bool serving_script(Serving *s, os64_js_runtime_t *runtime)
{
    Record *r = s->r;
    char name[32];
    if (!os64_dom_script_name(s->dom, r->final_url, name, sizeof(name)))
        os64_strcopy(name, sizeof(name), "worker");
    os64_js_outcome_t out;
    int64_t began = os64_micros();
    os64_js_run(runtime, r->source, r->length, name, &out);
    if (out.status == OS64_JS_EXCEPTION && out.jobs_pending)
        drain_after_exception(runtime, &out);
    (void)os64_dom_script_ended(s->dom, name, &out);
    os64_free(r->source);
    r->source = NULL;
    return serving_judged(s, &out, began);
}

// The worker's runtime, made on its own thread: the page's deadline, the
// stack this thread was made with less layout's headroom as a page's, the
// memory WORKERS.md § Bounds gives, the console in line mode with the
// worker's prefix, and Intl. NULL with `why` written on a refusal.
static os64_js_runtime_t *serving_runtime(Record *r, const char **why)
{
    os64_js_config_t config = {os64_js_default_limits()};
    config.limits.stack_bytes = yonder_script_stack_limit((size_t)YONDER_WORKER_STACK);
    config.limits.source_bytes = SCRIPT_SOURCE_MAX;
    config.limits.memory_bytes = YONDER_WORKER_MEMORY;
    config.limits.execution_ms = r->execution_ms;
    config.limits.jobs_per_turn = (uint64_t)1 << 20;
    os64_js_runtime_t *runtime = NULL;
    os64_js_outcome_t out;
    if (os64_js_create_with_teardown(&config, OS64_JS_TEARDOWN_RECLAIM, OS64_JS_ABI_ID, &runtime, &out) !=
        OS64_JS_OK) {
        *why = "no memory for its runtime";
        return NULL;
    }
    char prefix[64];
    os64_snprintf(prefix, sizeof(prefix), "[worker %.*s] ", 48,
                  r->name_length != 0 ? r->name : r->url);
    if (os64_js_install_output_lines(runtime, r->console, OS64_JS_OUTPUT_CONSOLE, prefix, &out) != OS64_JS_OK ||
        os64_js_install_intl(runtime, OS64_JS_LOCALE, &out) != OS64_JS_OK) {
        os64_js_destroy_report(runtime, NULL);
        *why = "no memory for its runtime";
        return NULL;
    }
    return runtime;
}

// The worker's binding: its script's final address, the agent it was
// born under, the clock, the page's blob store, and its providers, whose
// opaque is `s`.
static os64_dom_t *serving_binding(Serving *s, os64_js_runtime_t *runtime)
{
    Record *r = s->r;
    os64_dom_options_t options = os64_dom_default_options();
    options.modern = true;
    options.url = r->final_url;
    options.now_ms = now_ms;
    options.now_us = now_us;
    options.entropy = entropy;
    options.memory = r->memory;
    options.broken = serving_broken;
    options.refused = serving_broken;
    options.failed = serving_failed;
    options.host_opaque = s;
    options.blobs = r->blobs;
    os64_dom_worker_settings_t settings = {&options, r->name, r->name_length, r->token};
    os64_js_outcome_t out;
    os64_dom_t *dom = os64_dom_create_worker(runtime, &settings, &out);
    if (dom == NULL)
        return NULL;
    const os64_dom_workers_t provider = {.opaque = s, .link = serving_link, .report = serving_report};
    os64_dom_set_workers(dom, &provider);
    if (r->agent != NULL)
        os64_dom_set_user_agent(dom, serving_agent, s);
    os64_dom_set_global_miss(dom, serving_global_miss, s);
    os64_dom_set_member_miss(dom, serving_member_miss, s);
    return dom;
}

// One task, in order: a message from the page, a message of the worker's
// own queue (a port's), a due timer. False when none ran.
static bool serving_task(Serving *s, bool *going)
{
    Record *r = s->r;
    os64_js_outcome_t out;
    os64_memset(&out, 0, sizeof(out));
    Item it;
    os64_lock_acquire(&r->lock);
    r->parked = false;
    bool took = r->state < W_CLOSING && inbox_take(&r->inbox[0], &it);
    os64_lock_release(&r->lock);
    int64_t began = os64_micros();
    if (took) {
        os64_dom_arrival_refusal_t refusal;
        (void)os64_dom_worker_message(s->dom, r->token, it.pack, it.length, &refusal, &out);
        item_release(&it);
        *going = !serving_judged(s, &out, began);
        return true;
    }
    uint64_t now = yonder_now_ms();
    if (os64_dom_message_next(s->dom) <= now && os64_dom_message_fire(s->dom, &out)) {
        *going = !serving_judged(s, &out, began);
        return true;
    }
    if (os64_dom_timer_next(s->dom) <= now && os64_dom_timer_fire(s->dom, now, &out)) {
        *going = !serving_judged(s, &out, began);
        return true;
    }
    return false;
}

// When the binding's next timer or message is due: UINT64_MAX for none.
static uint64_t serving_due(const Serving *s)
{
    uint64_t due = os64_dom_timer_next(s->dom), message = os64_dom_message_next(s->dom);
    return message < due ? message : due;
}

// How long the thread may sleep before `due`.
static uint64_t serving_patience(uint64_t due)
{
    if (due == UINT64_MAX)
        return OS64_WAIT_FOREVER;
    uint64_t now = yonder_now_ms();
    return due > now ? due - now : 0;
}

// The end: the binding drained, the runtime taken back under the lock and
// freed outside it, then the binding freed, as a page's are (scripts.c):
// the runtime's last collection finalizes the binding's objects, a
// MessagePort's among them, and they read the binding. Then the worker's inbox dropped, the facts stored, the
// bell taken back and ENDED written last: the lock's release after it is
// this thread's last touch of the record.
static void serving_end(WThread *t, Serving *s, const char *why)
{
    Record *r = s->r;
    if (s->dom != NULL)
        os64_dom_drain(s->dom);
    os64_lock_acquire(&r->lock);
    os64_js_runtime_t *runtime = r->runtime;
    r->runtime = NULL;
    if (why != NULL)
        (void)record_close(r, YONDER_WORKER_END_FAILED, why);
    else
        (void)record_close(r, YONDER_WORKER_END_TERMINATED, NULL);
    os64_lock_release(&r->lock);
    os64_js_destroy_report(runtime, NULL);
    if (s->dom != NULL) {
        os64_dom_free(s->dom);
        s->dom = NULL;
    }
    os64_free(r->source);
    r->source = NULL;
    yonder_workers_t *w = t->w;
    os64_lock_acquire(&r->lock);
    inbox_drop(&r->inbox[0]);
    r->bell = NULL;
    s->numbers.inbox_peak[0] = r->inbox[0].peak;
    s->numbers.inbox_peak[1] = r->inbox[1].peak;
    r->numbers = s->numbers;
    os64_memcpy(r->misses, s->misses, sizeof(r->misses));
    r->nmisses = s->nmisses;
    r->ended_ms = yonder_now_ms();
    r->state = W_ENDED;
    os64_lock_release(&r->lock);
    w->env.ring(w->env.opaque);
}

static void serve(WThread *t, Record *r)
{
    Serving s = {.r = r};
    os64_lock_acquire(&r->lock);
    bool going = r->state >= W_CLOSING;
    os64_lock_release(&r->lock);
    if (going) {
        serving_end(t, &s, NULL);
        return;
    }
    const char *why = NULL;
    os64_js_runtime_t *runtime = serving_runtime(r, &why);
    if (runtime == NULL) {
        serving_end(t, &s, why);
        return;
    }
    os64_lock_acquire(&r->lock);
    going = r->state >= W_CLOSING;
    if (!going) {
        r->runtime = runtime;
        r->state = W_RUNNING;
    }
    os64_lock_release(&r->lock);
    if (going) {
        os64_js_destroy_report(runtime, NULL);
        serving_end(t, &s, NULL);
        return;
    }
    s.dom = serving_binding(&s, runtime);
    if (s.dom == NULL) {
        serving_end(t, &s, "no memory for its binding");
        return;
    }
    going = !serving_script(&s, runtime);
    while (!going) {
        if (serving_task(&s, &going))
            continue;
        uint64_t due = serving_due(&s);
        os64_lock_acquire(&r->lock);
        going = r->state >= W_CLOSING;
        bool more = r->inbox[0].count != 0;
        r->parked = !going && !more;
        r->parked_due = due;
        os64_lock_release(&r->lock);
        if (!going && !more)
            (void)os64_bell_wait(&t->bell, serving_patience(due));
    }
    serving_end(t, &s, NULL);
}

static int64_t worker_thread(void *arg)
{
    WThread *t = arg;
    for (;;) {
        os64_lock_acquire(&t->lock);
        Record *r = t->slot;
        t->slot = NULL;
        bool leaving = t->leaving;
        os64_lock_release(&t->lock);
        if (r != NULL) {
            serve(t, r);
            continue;
        }
        if (leaving)
            return 0;
        (void)os64_bell_wait(&t->bell, OS64_WAIT_FOREVER);
    }
}

// ── The window's turn ───────────────────────────────────────────────────

// A thread with nothing to serve, made if none is idle and the window has
// fewer than YONDER_WORKERS_LIVE; NULL for none.
static WThread *thread_for(yonder_workers_t *w, const char **why)
{
    for (uint32_t i = 0; i < w->nthreads; i++)
        if (w->threads[i].serving == NULL)
            return &w->threads[i];
    if (w->nthreads == YONDER_WORKERS_LIVE)
        return NULL;
    WThread *t = &w->threads[w->nthreads];
    if (os64_bell_make(&t->bell) < 0) {
        *why = "no handle for its thread's bell";
        return NULL;
    }
    t->handle = os64_thread_sized(worker_thread, t, "web-worker", YONDER_WORKER_STACK);
    if (t->handle < 0) {
        os64_bell_close(&t->bell);
        *why = "no memory for its thread";
        return NULL;
    }
    w->nthreads++;
    return t;
}

bool yonder_workers_turn(yonder_workers_t *w)
{
    if (w == NULL)
        return false;
    bool more = false;
    // Threads whose records have ended are idle again.
    for (uint32_t i = 0; i < w->nthreads; i++) {
        WThread *t = &w->threads[i];
        if (t->serving == NULL)
            continue;
        os64_lock_acquire(&t->serving->lock);
        bool ended = t->serving->state == W_ENDED;
        os64_lock_release(&t->serving->lock);
        if (ended) {
            t->serving->thread = NULL;
            t->serving = NULL;
            w->counts.live--;
        }
    }
    // Records with their scripts, oldest first, given threads.
    for (Record *r = w->records; r != NULL; r = r->next) {
        // `given` and script_ready first: a record not given a thread is
        // written by the window alone, so its state is read here without
        // the lock, and a given one's never is.
        if (r->given || !r->script_ready || r->state != W_WAITING)
            continue;
        if (w->counts.live == YONDER_WORKERS_LIVE) {
            more = true;
            if (!r->waited) {
                r->waited = true;
                w->counts.waited++;
            }
            continue;
        }
        const char *why = NULL;
        WThread *t = thread_for(w, &why);
        if (t == NULL) {
            if (why != NULL) {
                record_end_waiting(r, YONDER_WORKER_END_FAILED, why);
                w->env.ring(w->env.opaque);
            }
            continue;
        }
        os64_lock_acquire(&r->lock);
        bool given = r->state == W_WAITING;
        if (given) {
            r->state = W_STARTING;
            r->bell = &t->bell;
        }
        os64_lock_release(&r->lock);
        if (!given)
            continue;
        r->given = true;
        r->thread = t;
        t->serving = r;
        if (++w->counts.live > w->counts.live_peak)
            w->counts.live_peak = w->counts.live;
        os64_lock_acquire(&t->lock);
        t->slot = r;
        os64_lock_release(&t->lock);
        (void)os64_bell_ring(&t->bell);
    }
    // A gone owner's records, freed once ended and no thread holds them.
    for (Record *r = w->records, *next; r != NULL; r = next) {
        next = r->next;
        if (r->owner != NULL || r->thread != NULL)
            continue;
        os64_lock_acquire(&r->lock);
        bool ended = r->state == W_ENDED;
        os64_lock_release(&r->lock);
        if (ended) {
            w->counts.ended++;
            w->counts.terminated += r->end == YONDER_WORKER_END_TERMINATED;
            w->counts.failed += r->end == YONDER_WORKER_END_FAILED;
            record_free(w, r);
        }
    }
    return more;
}

// ── What the owner hears ────────────────────────────────────────────────

// When `r`'s next item for its owner was queued: its page inbox's head,
// else its end once ENDED.
static uint64_t record_next(Record *r)
{
    uint64_t next = UINT64_MAX;
    os64_lock_acquire(&r->lock);
    if (r->inbox[1].count != 0)
        next = r->inbox[1].slots[r->inbox[1].head].queued_ms;
    else if (r->state == W_ENDED)
        next = r->ended_ms;
    os64_lock_release(&r->lock);
    return next;
}

uint64_t yonder_workers_next(const yonder_workers_t *w, const os64_dom_t *owner)
{
    uint64_t first = UINT64_MAX;
    for (Record *r = w != NULL ? w->records : NULL; r != NULL && owner != NULL; r = r->next) {
        if (r->owner != owner)
            continue;
        uint64_t next = record_next(r);
        if (next < first)
            first = next;
    }
    return first;
}

// The record's lines, with its end: its numbers, its failure, the first
// rule its binding found broken, and the names its script missed.
static void record_said(yonder_workers_t *w, Record *r)
{
    const yonder_workers_env_t *e = &w->env;
    char line[160];
    os64_snprintf(line, sizeof(line), "ran %lu tasks in %lu ms, heap peak %lu MiB, inboxes peak %lu and %lu KiB",
                  (unsigned long)r->numbers.tasks, (unsigned long)(r->numbers.task_us / 1000),
                  (unsigned long)(r->numbers.heap_peak >> 20), (unsigned long)(r->numbers.inbox_peak[0] >> 10),
                  (unsigned long)(r->numbers.inbox_peak[1] >> 10));
    if (e->fact != NULL)
        e->fact(e->opaque, r->owner, r->key, line);
    if (r->end == YONDER_WORKER_END_FAILED && e->failed != NULL)
        e->failed(e->opaque, r->owner, r->key, r->why[0] != '\0' ? r->why : "it failed");
    if (r->broken != 0 && e->failed != NULL)
        e->failed(e->opaque, r->owner, r->key, r->broken_first);
    for (uint32_t i = 0; i < r->nmisses && e->missing != NULL; i++)
        e->missing(e->opaque, r->owner, r->misses[i].kind, r->misses[i].name, r->misses[i].times);
}

bool yonder_workers_take(yonder_workers_t *w, const os64_dom_t *owner, yonder_worker_item_t *item)
{
    os64_memset(item, 0, sizeof(*item));
    for (;;) {
        Record *r = NULL;
        uint64_t first = UINT64_MAX;
        for (Record *at = w != NULL ? w->records : NULL; at != NULL && owner != NULL; at = at->next) {
            if (at->owner != owner)
                continue;
            uint64_t next = record_next(at);
            if (next < first) {
                first = next;
                r = at;
            }
        }
        if (r == NULL)
            return false;
        Item it;
        os64_lock_acquire(&r->lock);
        bool took = inbox_take(&r->inbox[1], &it);
        bool ended = !took && r->state == W_ENDED;
        os64_lock_release(&r->lock);
        if (took && it.kind == ITEM_NOTE) {
            if (w->env.failed != NULL)
                w->env.failed(w->env.opaque, r->owner, r->key, it.message);
            item_release(&it);
            continue;
        }
        if (took) {
            item->kind = (yonder_worker_item_kind_t)it.kind;
            item->token = r->token;
            item->pack = it.pack;
            item->length = it.length;
            item->report = (os64_dom_worker_report_t){it.message, it.filename, it.line, it.column};
            if (it.kind == YONDER_WORKER_ITEM_ERROR)
                item->key = copy_text(r->key);
            return true;
        }
        if (!ended)
            return false;
        item->kind = YONDER_WORKER_ITEM_END;
        item->token = r->token;
        item->failed = r->end == YONDER_WORKER_END_FAILED;
        w->counts.ended++;
        w->counts.terminated += r->end == YONDER_WORKER_END_TERMINATED;
        w->counts.failed += r->end == YONDER_WORKER_END_FAILED;
        record_said(w, r);
        counts_said(w, r->owner);
        record_free(w, r);
        return true;
    }
}

void yonder_workers_item_free(yonder_worker_item_t *item)
{
    os64_dom_pack_free(item->pack);
    os64_free((char *)item->report.message);
    os64_free((char *)item->report.filename);
    os64_free(item->key);
    os64_memset(item, 0, sizeof(*item));
}

bool yonder_workers_quiet(yonder_workers_t *w, uint64_t now)
{
    bool quiet = true;
    for (Record *r = w != NULL ? w->records : NULL; r != NULL; r = r->next) {
        // A script in hand waits for the turn to give it a thread, unless
        // the bound holds it until another worker ends.
        if (!r->given) {
            if (r->script_ready && r->state == W_WAITING && w->counts.live < YONDER_WORKERS_LIVE)
                quiet = false;
            continue;
        }
        os64_lock_acquire(&r->lock);
        bool due = r->parked && r->inbox[0].count == 0 && r->parked_due <= now;
        if (r->state != W_ENDED && !(r->parked && r->inbox[0].count == 0 && !due))
            quiet = false;
        if (due && r->bell != NULL)
            (void)os64_bell_ring(r->bell);
        os64_lock_release(&r->lock);
    }
    return quiet;
}

yonder_workers_counts_t yonder_workers_counts(const yonder_workers_t *w)
{
    return w != NULL ? w->counts : (yonder_workers_counts_t){0};
}

// ── The window's leave ──────────────────────────────────────────────────

void yonder_workers_leave_begin(yonder_workers_t *w)
{
    if (w == NULL)
        return;
    for (Record *r = w->records; r != NULL; r = r->next) {
        if (r->job != 0 && w->env.cancel != NULL)
            w->env.cancel(w->env.opaque, r->job);
        r->job = 0;
        os64_lock_acquire(&r->lock);
        (void)record_close(r, YONDER_WORKER_END_TERMINATED, NULL);
        inbox_drop(&r->inbox[1]);
        r->page_closed = true;
        os64_lock_release(&r->lock);
        r->owner = NULL;
    }
    for (uint32_t i = 0; i < w->nthreads; i++) {
        WThread *t = &w->threads[i];
        os64_lock_acquire(&t->lock);
        t->leaving = true;
        os64_lock_release(&t->lock);
        (void)os64_bell_ring(&t->bell);
    }
}

void yonder_workers_free(yonder_workers_t *w)
{
    if (w == NULL)
        return;
    yonder_workers_leave_begin(w);
    // A join reads the thread's handle and leaves it open: each is closed
    // here.
    for (uint32_t i = 0; i < w->nthreads; i++) {
        WThread *t = &w->threads[i];
        (void)os64_thread_join((int32_t)t->handle, NULL);
        (void)os64_close((int32_t)t->handle);
        os64_bell_close(&t->bell);
    }
    while (w->records != NULL)
        record_free(w, w->records);
    os64_free(w);
}
