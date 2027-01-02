// worker.c: a window's dedicated workers (worker.h; WORKERS.md § Threads,
// and the design state's tables, which § W1, as built carries).

#include "worker.h"

#include "bitmap_decode.h"
#include "dom/workers.h"
#include "fetch_pipe.h"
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
// A PORT is a MessagePort's message on a lane of the worker's link (its
// pack), a PORT_CLOSE that lane's close (no pack): each side takes them
// from its inbox in order with its messages, outside any task, so a PORT
// never comes before the message that opened its lane (WORKERS.md § W3,
// as built).
enum { ITEM_NOTE = YONDER_WORKER_ITEM_END + 1, ITEM_PORT, ITEM_PORT_CLOSE };

typedef struct {
    int kind;
    uint64_t queued_ms;
    // Its place among its reader's queued tasks (os64_dom_task_number), had
    // as it is put on the inbox.
    uint64_t number;
    uint8_t *pack;
    size_t length;
    char *message, *filename;   // an ERROR's; a NOTE's line is its message
    uint32_t line, column;
    uint32_t lane;              // a PORT's or a PORT_CLOSE's
} Item;

// A ring of items, doubling under its record's lock (an allocation that
// lock is held across), with the bytes it holds tallied against
// YONDER_WORKER_INBOX_BYTES beside its direction's queue's (`beside`: the
// requests' for the page's inbox, the answers' for the worker's).
typedef struct {
    Item *slots;
    uint32_t cap, head, count;
    size_t bytes, beside, peak;
} Inbox;

// A worker's request on its way to the window, on its record's queue.
// One allocation: a FETCH's strings and body, or an IMPORT's address,
// follow it.
enum { REQUEST_FETCH, REQUEST_CANCEL, REQUEST_IMPORT };
typedef struct Request {
    struct Request *next;
    int kind;
    uint64_t relay;
    os64_dom_request_t q;           // a FETCH's, its blob entry held
    yonder_fetch_pipe_t *pipe;      // a FETCH's writer side; NULL for one answered whole
    const char *url;                // an IMPORT's
    size_t bytes;                   // its tally
} Request;

// An answer on its way to the worker, on its record's queue: a request's
// whole answer (`got`, NULL for a network error), or importScripts'.
typedef struct Answer {
    struct Answer *next;
    uint64_t relay;
    yonder_fetched_t *got;
    bool script, ok, muted;
    char *source, *url;             // a script's
    size_t length;
    size_t bytes;                   // its tally
} Answer;

// The window's entry for a worker's request whose job is out.
typedef struct Out {
    struct Out *next;
    uint64_t relay, job;
    bool import;
} Out;

typedef struct Miss {
    char kind[16];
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
    // What the binding is held to (way/csp.h): the window's until the
    // serving thread is given the record, that thread's until it ends.
    way_csp_list_t *policies;
    // Its script's response's Referrer-Policy, written with the script,
    // read by both threads after.
    way_policy_t policy;
    bool secure;                // the owner's answer at `new Worker`
    // The origin the worker's binding names and takes blob URLs as
    // (os64_dom_blob_origin), written by the serving thread when the
    // binding is made, before it posts any request, and read by the window
    // at each importScripts request it submits (request_submit). An opaque
    // one equal to nothing until then.
    way_origin_t blob_origin;
    char key[WORKER_KEY_MAX];   // "worker <address>"
    // The lanes each side has given on the link (OS64_DOM_LINK_LANE),
    // each count written by its own side's thread alone: [0] the window's
    // (the owner's), [1] the serving thread's. Read by the window at the
    // end, once ENDED.
    uint32_t lanes_given[2];
    // Whether a lane's record refused between tasks has been told on the
    // page's record, each written by its own side's thread alone: [0] the
    // serving thread's, [1] the window's.
    bool refused_told[2];
    // The window's alone.
    os64_dom_t *owner;          // NULL once its document is gone
    uint64_t job;               // its script's fetch while WAITING
    bool script_ready, waited, given;
    WThread *thread;
    Out *outs;                  // its requests out on the pool
    // The script, the window's until a thread is given the record, then
    // read by that thread alone; its address, unchanged once the script
    // came, is read by both after.
    char *source, *final_url;
    size_t length;
    // Under the lock.
    WState state;
    Inbox inbox[2];             // [0] to the worker, [1] to the page
    // The worker's requests for the window and their answers, oldest
    // first: the requests' bytes are inbox[1]'s `beside`, the answers'
    // inbox[0]'s.
    Request *requests, **requests_tail;
    Answer *answers, **answers_tail;
    // Its lanes' records queued: PORTs and PORT_CLOSEs, [0] to the
    // worker, [1] to the page.
    uint64_t port_records[2], port_closes[2];
    // Its lanes' records the receiving runtime did not take (a closed
    // port's, a refusal, a relay's full link, no memory): [0] the
    // worker's, [1] the page's.
    uint64_t port_drops[2];
    bool page_closed;           // the page hears nothing more: an append is freed
    os64_bell_t *bell;          // the serving thread's, while it serves
    os64_js_runtime_t *runtime; // published while RUNNING
    // Its thread is waiting for work, with its next timer or message due
    // at `parked_due` (UINT64_MAX for none): yonder_workers_state's.
    bool parked;
    uint64_t parked_due;
    // The relay its thread waits on inside relay_wait, a synchronous
    // request's or an import's, from when its deadline first let it wait
    // until it leaves; 0 when it is not waiting there:
    // yonder_workers_state's.
    uint64_t relay_waiting;
    yonder_worker_end_t end;
    char why[WORKER_SENTENCE];
    uint64_t ended_ms, ended_number;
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
    // A request's pipe rang since the thread last began to look for a
    // task: news no queue shows, so yonder_workers_state reads it.
    bool rang;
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

// Under the record's lock: the ring doubled until `more` items fit
// beside those it holds. False for no memory, with every item still in
// it (the ring perhaps grown).
static bool inbox_room(Inbox *b, size_t more)
{
    while (more > (size_t)(b->cap - b->count)) {
        if (b->cap > UINT32_MAX / 2)
            return false;
        uint32_t cap = b->cap != 0 ? b->cap * 2 : YONDER_WORKER_INBOX_SLOTS;
        Item *slots = os64_calloc(cap, sizeof(*slots));
        if (slots == NULL)
            return false;
        for (uint32_t i = 0; i < b->count; i++)
            slots[i] = b->slots[(b->head + i) % b->cap];
        os64_free(b->slots);
        b->slots = slots;
        b->cap = cap;
        b->head = 0;
    }
    return true;
}

// Under the record's lock, with room made for it: `it` at the tail, numbered
// there, so an inbox's numbers rise along it.
static void inbox_put(Inbox *b, const Item *it)
{
    Item *slot = &b->slots[(b->head + b->count) % b->cap];
    *slot = *it;
    slot->number = os64_dom_task_number();
    b->count++;
    b->bytes += item_bytes(it);
    if (b->bytes + b->beside > b->peak)
        b->peak = b->bytes + b->beside;
}

// Under the record's lock. 1 appended (the inbox owns the item's
// storage now), 0 past the bound, -1 no memory for the ring; on 0 and -1
// the caller still owns it.
static int inbox_append(Inbox *b, const Item *it)
{
    if (item_bytes(it) > YONDER_WORKER_INBOX_BYTES - b->bytes - b->beside)
        return 0;
    if (!inbox_room(b, 1))
        return -1;
    inbox_put(b, it);
    return 1;
}

// Under the record's lock: what a link's ask carries, appended as
// inbox_append appends one item. A POST's message or a PORT_POST's record
// and every record that follows it (`follow`, each a PORT on its lane) go
// on together, bounded together, or none of them does; a PORT_CLOSE is
// one item with no pack. On 1 the inbox owns every pack.
static int inbox_append_ask(Inbox *b, const os64_dom_link_ask_t *ask, uint64_t queued_ms)
{
    bool closing = ask->verb == OS64_DOM_LINK_PORT_CLOSE;
    size_t follow = closing ? 0 : ask->follow_count;
    size_t room = YONDER_WORKER_INBOX_BYTES - b->bytes - b->beside;
    size_t bytes = YONDER_WORKER_ITEM_BYTES + (closing ? 0 : ask->pack_length);
    for (size_t i = 0; i < follow && bytes <= room; i++)
        bytes += YONDER_WORKER_ITEM_BYTES + (ask->follow[i].pack_length < room ? ask->follow[i].pack_length : room);
    if (bytes > room)
        return 0;
    if (!inbox_room(b, 1 + follow))
        return -1;
    Item first = {.kind = ask->verb == OS64_DOM_LINK_POST ? YONDER_WORKER_ITEM_MESSAGE
                          : closing                       ? ITEM_PORT_CLOSE
                                                          : ITEM_PORT,
                  .queued_ms = queued_ms, .lane = ask->lane};
    if (!closing) {
        first.pack = ask->pack;
        first.length = ask->pack_length;
    }
    inbox_put(b, &first);
    for (size_t i = 0; i < follow; i++) {
        Item it = {.kind = ITEM_PORT, .queued_ms = queued_ms, .pack = ask->follow[i].pack,
                   .length = ask->follow[i].pack_length, .lane = ask->follow[i].lane};
        inbox_put(b, &it);
    }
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

// ── A worker's requests and their answers ───────────────────────────────

// Under the record's lock: `bytes` more on `b`'s direction's queue, when
// its bound has room for them.
static bool beside_add(Inbox *b, size_t bytes)
{
    if (bytes > YONDER_WORKER_INBOX_BYTES - b->bytes - b->beside)
        return false;
    b->beside += bytes;
    if (b->bytes + b->beside > b->peak)
        b->peak = b->bytes + b->beside;
    return true;
}

static void request_free(Request *q)
{
    if (q == NULL)
        return;
    yonder_fetch_pipe_release(q->pipe);
    os64_dom_blob_release(q->q.blob);
    os64_free(q);
}

static void requests_free(Request *list)
{
    while (list != NULL) {
        Request *next = list->next;
        request_free(list);
        list = next;
    }
}

// Under the record's lock: `q` at the end of the request queue, false
// when the page direction's bound has no room for it.
static bool request_append(Record *r, Request *q)
{
    if (!beside_add(&r->inbox[1], q->bytes))
        return false;
    q->next = NULL;
    *r->requests_tail = q;
    r->requests_tail = &q->next;
    return true;
}

// Under the record's lock: the whole request queue, taken.
static Request *requests_take(Record *r)
{
    Request *list = r->requests;
    r->requests = NULL;
    r->requests_tail = &r->requests;
    r->inbox[1].beside = 0;
    return list;
}

static void answer_free(Answer *a)
{
    if (a == NULL)
        return;
    yonder_fetched_free(a->got);
    os64_free(a->source);
    os64_free(a->url);
    os64_free(a);
}

static void answers_free(Answer *list)
{
    while (list != NULL) {
        Answer *next = list->next;
        answer_free(list);
        list = next;
    }
}

// Under the record's lock: `a` at the end of the answer queue, false when
// the worker direction's bound has no room for it.
static bool answer_append(Record *r, Answer *a)
{
    if (!beside_add(&r->inbox[0], a->bytes))
        return false;
    a->next = NULL;
    *r->answers_tail = a;
    r->answers_tail = &a->next;
    return true;
}

// Whether relay `relay`'s answer is queued, under the record's lock.
static bool answer_held(const Record *r, uint64_t relay)
{
    for (const Answer *a = r->answers; a != NULL; a = a->next)
        if (a->relay == relay)
            return true;
    return false;
}

// Under the record's lock: the oldest answer for `relay`, or the oldest of
// all for 0, taken.
static Answer *answer_take(Record *r, uint64_t relay)
{
    for (Answer **at = &r->answers; *at != NULL; at = &(*at)->next) {
        Answer *a = *at;
        if (relay != 0 && a->relay != relay)
            continue;
        *at = a->next;
        if (r->answers_tail == &a->next)
            r->answers_tail = at;
        r->inbox[0].beside -= a->bytes;
        a->next = NULL;
        return a;
    }
    return NULL;
}

// Under the record's lock: the whole answer queue, taken.
static Answer *answers_take(Record *r)
{
    Answer *list = r->answers;
    r->answers = NULL;
    r->answers_tail = &r->answers;
    r->inbox[0].beside = 0;
    return list;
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
    r->ended_number = os64_dom_task_number();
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

// The record's requests out cancelled and their entries freed: a
// cancelled job is released by the pool and never reaped.
static void outs_cancel(yonder_workers_t *w, Record *r)
{
    while (r->outs != NULL) {
        Out *o = r->outs;
        r->outs = o->next;
        if (w->env.cancel != NULL)
            w->env.cancel(w->env.opaque, o->job);
        os64_free(o);
    }
}

// A record the window has taken the end of, or whose owner is gone and
// which has ended: off the list and freed, its hold on the store let go,
// its requests still queued dropped and those out cancelled.
static void record_free(yonder_workers_t *w, Record *r)
{
    record_unlist(w, r);
    outs_cancel(w, r);
    requests_free(requests_take(r));
    answers_free(answers_take(r));
    // ENDED: its thread is done with it, and idle again.
    if (r->thread != NULL) {
        r->thread->serving = NULL;
        w->counts.live--;
    }
    inbox_free(&r->inbox[0]);
    inbox_free(&r->inbox[1]);
    os64_dom_blob_store_free(r->blobs);
    way_csp_release(r->policies);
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
    r->blob_origin = (way_origin_t){.opaque = true};
    r->url = copy_text(spec->url);
    r->name = copy_span(spec->name != NULL ? spec->name : "", spec->name != NULL ? spec->name_length : 0);
    r->agent = spec->agent != NULL ? copy_text(spec->agent) : NULL;
    bool copied = way_csp_copy(spec->policies, &r->policies);
    if (r->url == NULL || r->name == NULL || (spec->agent != NULL && r->agent == NULL) || !copied) {
        way_csp_release(r->policies);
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
    r->secure = spec->secure;
    r->blobs = spec->blobs != NULL ? os64_dom_blob_store_hold(spec->blobs) : NULL;
    os64_snprintf(r->key, sizeof(r->key), "worker %s", r->url);
    r->owner = spec->owner;
    r->requests_tail = &r->requests;
    r->answers_tail = &r->answers;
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
                           const char *final_url, way_csp_list_t *policies, way_policy_t policy)
{
    Record *r = w != NULL ? record_find(w, token) : NULL;
    // script_ready first: a record with no script was given no thread, so
    // its state is the window's alone and read here without the lock.
    if (r == NULL || r->script_ready || r->state != W_WAITING) {
        os64_free(source);
        way_csp_release(policies);
        return;
    }
    r->job = 0;
    char *final = ok ? copy_text(final_url != NULL ? final_url : r->url) : NULL;
    bool unread = way_csp_closed(policies);
    if (!ok || source == NULL || final == NULL || unread) {
        os64_free(source);
        os64_free(final);
        way_csp_release(policies);
        record_end_waiting(r, YONDER_WORKER_END_FAILED,
                           !ok ? "its script could not be fetched"
                               : unread ? "its response's Content-Security-Policy could not be kept whole"
                                        : "no memory for its script");
        w->env.ring(w->env.opaque);
        return;
    }
    r->source = source;
    r->length = length;
    r->final_url = final;
    if (policies != NULL) {
        way_csp_release(r->policies);
        r->policies = policies;
    }
    r->policy = policy;
    r->script_ready = true;
    w->env.ring(w->env.opaque);
}

// The window's end of a record for a failure it found: CLOSING, and a
// WAITING record, which has no thread to end it, ended here.
static void record_fail(yonder_workers_t *w, Record *r, const char *why)
{
    os64_lock_acquire(&r->lock);
    (void)record_close(r, YONDER_WORKER_END_FAILED, why);
    bool waiting = r->state != W_ENDED && r->thread == NULL;
    os64_lock_release(&r->lock);
    if (waiting) {
        record_end_waiting(r, YONDER_WORKER_END_FAILED, NULL);
        w->env.ring(w->env.opaque);
    }
}

typedef struct {
    Record *r;
    int side;                   // the inbox the closes go on: back toward the pack's sender
    bool queued;                // a close went on it
    bool over;                  // a close met the inbox's bound
} CloseBack;

static void close_back_one(void *opaque, uint32_t lane)
{
    CloseBack *c = opaque;
    Record *r = c->r;
    Item it = {.kind = ITEM_PORT_CLOSE, .queued_ms = yonder_now_ms(), .lane = lane};
    os64_lock_acquire(&r->lock);
    bool open = c->side == 0 ? r->state < W_CLOSING : !r->page_closed;
    int appended = open ? inbox_append(&r->inbox[c->side], &it) : -2;
    if (appended > 0) {
        r->port_closes[c->side]++;
        c->queued = true;
        if (c->side == 0 && r->bell != NULL)
            (void)os64_bell_ring(r->bell);
    }
    c->over = c->over || appended == 0;
    os64_lock_release(&r->lock);
}

// The rule a lane's record broke, the worker's FAILED line.
#define WORKER_LANE_RULE "a MessagePort's record broke a lane's rule"
// A lane's record refused between tasks and dropped: a FAILED line on the
// page's record, the worker running on.
#define WORKER_PORT_REFUSED "a MessagePort's message was refused between tasks and dropped"

// A lane's record the receiving runtime did not take, counted for the
// record's ports: line. `side` is the receiver: 0 the worker, 1 the page.
static void port_dropped(Record *r, int side)
{
    os64_lock_acquire(&r->lock);
    r->port_drops[side]++;
    os64_lock_release(&r->lock);
}

// A pack from the other side that no runtime unpacked (a MESSAGE nobody
// heard, a PORT dropped): each lane it opens closed back onto inbox
// `side`, so the ports at the sender's end do not wait for ever, and the
// window rung for a close toward the page. `introducer` is the sender's
// role. NULL, or why the caller fails the worker: a lane that breaks the
// lane's rule (the two sides are one libdom), or a close past the inbox's
// bound, as any item past it does. A close toward a side that is closed
// is not queued, since that side is ending; one with no memory for the
// ring is not either, and its far port is held until the link ends.
static const char *close_back(Record *r, int side, const uint8_t *pack, size_t length, uint8_t introducer)
{
    CloseBack c = {r, side, false, false};
    bool rule = os64_dom_pack_lanes(pack, length, introducer, close_back_one, &c) == OS64_DOM_PACK_LANES_RULE;
    if (side == 1 && c.queued)
        r->w->env.ring(r->w->env.opaque);
    if (rule)
        return WORKER_LANE_RULE;
    if (c.over)
        return side == 0 ? "its inbox passed 256 MiB" : "its page's inbox passed 256 MiB";
    return NULL;
}

os64_dom_link_answer_t yonder_workers_link(yonder_workers_t *w, os64_dom_link_t token, const os64_dom_link_ask_t *ask)
{
    Record *r = w != NULL && ask != NULL ? record_find(w, token) : NULL;
    if (r == NULL)
        return OS64_DOM_LINK_CLOSED;
    if (ask->verb == OS64_DOM_LINK_LANE) {
        // The count is the window's alone and needs no lock; the lock is
        // for the state. A closing record's posts go nowhere, and a
        // refused lane makes its post go nowhere too.
        os64_lock_acquire(&r->lock);
        bool open = r->state < W_CLOSING;
        os64_lock_release(&r->lock);
        if (!open || ask->new_lane == NULL || r->lanes_given[0] >= UINT32_MAX >> 1)
            return OS64_DOM_LINK_CLOSED;
        *ask->new_lane = (++r->lanes_given[0] << 1) | 0;
        return OS64_DOM_LINK_OK;
    }
    if (ask->verb != OS64_DOM_LINK_POST && ask->verb != OS64_DOM_LINK_PORT_POST &&
        ask->verb != OS64_DOM_LINK_PORT_CLOSE)
        return OS64_DOM_LINK_CLOSED;
    os64_lock_acquire(&r->lock);
    int appended = r->state < W_CLOSING ? inbox_append_ask(&r->inbox[0], ask, yonder_now_ms()) : -2;
    if (appended > 0) {
        r->port_records[0] += ask->verb == OS64_DOM_LINK_PORT_POST;
        r->port_closes[0] += ask->verb == OS64_DOM_LINK_PORT_CLOSE;
        if (ask->verb != OS64_DOM_LINK_PORT_CLOSE)
            r->port_records[0] += ask->follow_count;
        if (r->bell != NULL)
            (void)os64_bell_ring(r->bell);
    }
    os64_lock_release(&r->lock);
    if (appended == 0)
        record_fail(w, r, "its inbox passed 256 MiB");
    // A close nothing could queue stays owed, and the window's next settle
    // asks again; any other refusal ends the lane, the worker going.
    if (appended == -1 && ask->verb == OS64_DOM_LINK_PORT_CLOSE)
        return OS64_DOM_LINK_FULL;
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

// A request of the worker's whose body streams (fetch(), an asynchronous
// XMLHttpRequest), its thread's alone: from the binding's start until its
// end is handed over, the binding cancels it, or the worker ends.
typedef struct Relay {
    struct Relay *next;
    uint64_t id;
    uint32_t token;             // the binding's
    yonder_fetch_pipe_t *pipe;  // the reader side
    bool head_given;            // the binding has been handed the head
    bool asked;                 // the binding asked for more and has not been given it
    // A step is running a task for it, which can cancel it: the cancel
    // marks it `cancelled`, and the step lets it go once it returns.
    bool busy, cancelled;
} Relay;

// What a serving thread keeps for the record it serves: written by it
// alone, stored into the record at the end.
typedef struct {
    Record *r;
    WThread *t;
    os64_dom_t *dom;
    Relay *relays;              // oldest first; a stepped one goes to the end
    uint64_t relays_made;       // the last id given to a request
    yonder_fetched_t *sync_got; // a synchronous request's answer, until its release
    Miss misses[WORKER_MISSES];
    uint32_t nmisses;
    yonder_worker_numbers_t numbers;
    bool relayed;               // the last task was a request's news (serving_task)
} Serving;

// The worker's side of the link: its POSTs, its lanes' records and their
// closes onto the page's inbox, which is bounded as the worker's is, and
// its lanes from its own count.
static os64_dom_link_answer_t serving_link(void *opaque, os64_dom_link_t worker, const os64_dom_link_ask_t *ask)
{
    Serving *s = opaque;
    Record *r = s->r;
    if (worker != r->token)
        return OS64_DOM_LINK_CLOSED;
    if (ask->verb == OS64_DOM_LINK_LANE) {
        // This thread's count alone; a page that hears nothing more is
        // given no lane, and the post that asked goes nowhere.
        os64_lock_acquire(&r->lock);
        bool open = !r->page_closed;
        os64_lock_release(&r->lock);
        if (!open || ask->new_lane == NULL || r->lanes_given[1] >= UINT32_MAX >> 1)
            return OS64_DOM_LINK_CLOSED;
        *ask->new_lane = (++r->lanes_given[1] << 1) | 1;
        return OS64_DOM_LINK_OK;
    }
    if (ask->verb != OS64_DOM_LINK_POST && ask->verb != OS64_DOM_LINK_PORT_POST &&
        ask->verb != OS64_DOM_LINK_PORT_CLOSE)
        return OS64_DOM_LINK_CLOSED;
    os64_lock_acquire(&r->lock);
    int appended = r->page_closed ? -2 : inbox_append_ask(&r->inbox[1], ask, yonder_now_ms());
    if (appended == 0)
        (void)record_close(r, YONDER_WORKER_END_FAILED, "its page's inbox passed 256 MiB");
    if (appended > 0) {
        r->port_records[1] += ask->verb == OS64_DOM_LINK_PORT_POST;
        r->port_closes[1] += ask->verb == OS64_DOM_LINK_PORT_CLOSE;
        if (ask->verb != OS64_DOM_LINK_PORT_CLOSE)
            r->port_records[1] += ask->follow_count;
    }
    os64_lock_release(&r->lock);
    if (appended > 0)
        r->w->env.ring(r->w->env.opaque);
    // The poster frees what is not taken; a closed page takes it all and
    // frees it here, as a message nobody hears.
    if (appended == -2) {
        if (ask->verb != OS64_DOM_LINK_PORT_CLOSE) {
            os64_dom_pack_free(ask->pack);
            for (size_t i = 0; i < ask->follow_count; i++)
                os64_dom_pack_free(ask->follow[i].pack);
        }
        return OS64_DOM_LINK_OK;
    }
    // A close nothing could queue stays owed, asked again at the next
    // settle.
    if (appended == -1 && ask->verb == OS64_DOM_LINK_PORT_CLOSE)
        return OS64_DOM_LINK_FULL;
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

// An image bitmap this browser would not make, a FAILED line of the
// worker's.
static void serving_bitmap_refused(void *opaque, uint32_t width, uint32_t height, const char *why)
{
    Serving *s = opaque;
    char reason[192], said[224];
    yonder_bitmap_refusal(reason, sizeof(reason), width, height, why);
    os64_snprintf(said, sizeof(said), "image bitmap: %s", reason);
    serving_tell(s->r, ITEM_NOTE, said, NULL, 0, 0);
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

// The census's lines for a worker's realm: the window's two kinds with the
// realm in the word (`worker-global`, `worker-member`), so a record tells
// a name its worker missed from one its window did; a member line is
// filtered as the window's is (yonder_diag_member_counted).
static void serving_global_miss(void *opaque, const char *name)
{
    serving_miss(opaque, "worker-global", name);
}

static void serving_member_miss(void *opaque, const char *interface, const char *name, bool statics)
{
    if (!yonder_diag_member_counted(name))
        return;
    char line[WORKER_MISS_NAME];
    int n = os64_snprintf(line, sizeof(line), "%s%s%s", interface, statics ? "::" : ".", name);
    if (n > 0 && (size_t)n < sizeof(line))
        serving_miss(opaque, "worker-member", line);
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

// ── A worker's requests (its thread's side) ────────────────────────────

// How long the nested wait sleeps between asking whether to give up.
#define RELAY_WAIT_MS 50u

// A pipe's writer, on a pool thread: the serving thread's bell.
static void relay_ring(void *ctx)
{
    WThread *t = ctx;
    __atomic_store_n(&t->rang, true, __ATOMIC_RELEASE);
    (void)os64_bell_ring(&t->bell);
}

// Copies `text` (NULL as "") into `*at`, which moves past it.
static const char *pack_text(char **at, const char *text, size_t length)
{
    char *copy = *at;
    if (length != 0)
        os64_memcpy(copy, text, length);
    copy[length] = '\0';
    *at += length + 1;
    return copy;
}

// A request onto the record's queue for the window, which is rung: a FETCH
// copied from `q` (its blob entry held) with `pipe`'s writer side, which
// this takes in every case; an IMPORT of `url`; a CANCEL. False when it is
// not queued: no memory, the worker closing, or the page direction's
// bound full.
static bool request_send(Serving *s, int kind, uint64_t relay, const os64_dom_request_t *q,
                         yonder_fetch_pipe_t *pipe, const char *url)
{
    Record *r = s->r;
    size_t url_len = 0, method_len = 0, headers_len = 0, body_len = 0, referrer_len = 0, extra = 0;
    if (kind == REQUEST_FETCH) {
        url_len = q->url != NULL ? os64_strlen(q->url) : 0;
        method_len = q->method != NULL ? os64_strlen(q->method) : 0;
        headers_len = q->headers != NULL ? q->headers_length : 0;
        body_len = q->body != NULL ? q->body_length : 0;
        referrer_len = q->referrer != NULL ? os64_strlen(q->referrer) : 0;
        extra = url_len + method_len + headers_len + body_len + referrer_len + 4;
    } else if (kind == REQUEST_IMPORT) {
        url_len = os64_strlen(url);
        extra = url_len + 1;
    }
    Request *rq = os64_calloc(1, sizeof(*rq) + extra);
    if (rq == NULL) {
        yonder_fetch_pipe_release(pipe);
        return false;
    }
    *rq = (Request){.kind = kind, .relay = relay, .pipe = pipe, .bytes = YONDER_WORKER_ITEM_BYTES + extra};
    char *at = (char *)(rq + 1);
    if (kind == REQUEST_FETCH) {
        rq->q = *q;
        rq->q.url = pack_text(&at, q->url, url_len);
        rq->q.method = pack_text(&at, q->method, method_len);
        rq->q.headers = pack_text(&at, q->headers, headers_len);
        rq->q.headers_length = headers_len;
        rq->q.referrer = pack_text(&at, q->referrer, referrer_len);
        if (q->body != NULL) {
            os64_memcpy(at, q->body, body_len);
            rq->q.body = at;
        }
        rq->q.blob = os64_dom_blob_hold(q->blob);
    } else if (kind == REQUEST_IMPORT) {
        rq->url = pack_text(&at, url, url_len);
    }
    os64_lock_acquire(&r->lock);
    bool queued = r->state < W_CLOSING && request_append(r, rq);
    os64_lock_release(&r->lock);
    if (!queued) {
        request_free(rq);
        return false;
    }
    r->w->env.ring(r->w->env.opaque);
    return true;
}

static Relay *relay_find(const Serving *s, uint64_t id)
{
    for (Relay *e = s->relays; e != NULL; e = e->next)
        if (e->id == id)
            return e;
    return NULL;
}

static void relay_unlink(Serving *s, Relay *e)
{
    for (Relay **at = &s->relays; *at != NULL; at = &(*at)->next)
        if (*at == e) {
            *at = e->next;
            break;
        }
    e->next = NULL;
}

// The relay done with: its reader side let go.
static void relay_free(Serving *s, Relay *e)
{
    relay_unlink(s, e);
    yonder_fetch_pipe_release(e->pipe);
    os64_free(e);
}

// To the end of the list, so each streaming request has its turn.
static void relay_rotate(Serving *s, Relay *e)
{
    relay_unlink(s, e);
    Relay **at = &s->relays;
    while (*at != NULL)
        at = &(*at)->next;
    *at = e;
}

// The binding's network provider (dom.h's os64_dom_network_t), on the
// serving thread. start: the relay, its pipe and its request; its id, or
// 0, which the binding makes a network error.
static uint64_t relay_start(void *opaque, const os64_dom_request_t *q, uint32_t token)
{
    Serving *s = opaque;
    Relay *e = os64_calloc(1, sizeof(*e));
    yonder_fetch_pipe_t *pipe = e != NULL ? yonder_fetch_pipe_new(relay_ring, s->t) : NULL;
    if (pipe == NULL) {
        os64_free(e);
        return 0;
    }
    *e = (Relay){.id = ++s->relays_made, .token = token, .pipe = pipe};
    if (!request_send(s, REQUEST_FETCH, e->id, q, pipe, NULL)) {
        yonder_fetch_pipe_release(pipe);
        os64_free(e);
        return 0;
    }
    Relay **at = &s->relays;
    while (*at != NULL)
        at = &(*at)->next;
    *at = e;
    return e->id;
}

static void relay_cancel(void *opaque, uint64_t id)
{
    Serving *s = opaque;
    Relay *e = relay_find(s, id);
    if (e == NULL || e->cancelled)
        return;
    if (e->busy)
        e->cancelled = true;
    else
        relay_free(s, e);
    (void)request_send(s, REQUEST_CANCEL, id, NULL, NULL, NULL);
}

static void relay_more(void *opaque, uint64_t id)
{
    Serving *s = opaque;
    Relay *e = relay_find(s, id);
    if (e == NULL || e->cancelled)
        return;
    e->asked = true;
    yonder_fetch_pipe_ask(e->pipe);
}

// THE NESTED WAIT (WORKERS.md § Fetch): inside the task that asked, the
// serving thread waits on its bell for request `relay`'s answer, taking
// nothing else. Before each wait it asks `stop` (the task's deadline, and
// libjs's cancel, which a terminate pulls) and whether the worker is
// closing; either cancels the request, and the answer is NULL.
static Answer *relay_wait(Serving *s, uint64_t relay, bool (*stop)(void *stop_ctx), void *stop_ctx)
{
    Record *r = s->r;
    // `relay_waiting` is said once `stop` has first let the thread wait and
    // held across the polls, so a harness reading it sees one wait and not
    // a run between each poll; it is unsaid on every way out. A poll that
    // finds the deadline passed runs on while it still says it waits.
    for (;;) {
        os64_lock_acquire(&r->lock);
        Answer *a = answer_take(r, relay);
        bool going = r->state >= W_CLOSING;
        if (a != NULL || going)
            r->relay_waiting = 0;
        os64_lock_release(&r->lock);
        if (a != NULL)
            return a;
        bool stopped = going || (stop != NULL && stop(stop_ctx));
        os64_lock_acquire(&r->lock);
        r->relay_waiting = stopped ? 0 : relay;
        os64_lock_release(&r->lock);
        if (stopped) {
            (void)request_send(s, REQUEST_CANCEL, relay, NULL, NULL, NULL);
            return NULL;
        }
        (void)os64_bell_wait(&s->t->bell, RELAY_WAIT_MS);
    }
}

// run: a synchronous request, answered whole, the answer kept until its
// release.
static bool relay_run(void *opaque, const os64_dom_request_t *q, bool (*stop)(void *stop_ctx), void *stop_ctx,
                      os64_dom_response_t *out)
{
    Serving *s = opaque;
    uint64_t relay = ++s->relays_made;
    if (!request_send(s, REQUEST_FETCH, relay, q, NULL, NULL))
        return false;
    Answer *a = relay_wait(s, relay, stop, stop_ctx);
    if (a == NULL)
        return false;
    s->sync_got = a->got;
    a->got = NULL;
    answer_free(a);
    yonder_fetched_response(s->sync_got, out);
    return true;
}

static void relay_release(void *opaque, os64_dom_response_t *response)
{
    Serving *s = opaque;
    (void)response;
    yonder_fetched_free(s->sync_got);
    s->sync_got = NULL;
}

// importScripts' host verb (dom/workers.h): the script, waited for.
static bool relay_import(void *opaque, const char *url, bool (*stop)(void *stop_ctx), void *stop_ctx,
                         os64_dom_import_t *script)
{
    Serving *s = opaque;
    uint64_t relay = ++s->relays_made;
    if (!request_send(s, REQUEST_IMPORT, relay, NULL, NULL, url))
        return false;
    Answer *a = relay_wait(s, relay, stop, stop_ctx);
    if (a == NULL || !a->script || !a->ok || a->source == NULL || a->url == NULL) {
        answer_free(a);
        return false;
    }
    *script = (os64_dom_import_t){.source = a->source, .length = a->length, .url = a->url, .muted = a->muted};
    a->source = a->url = NULL;
    answer_free(a);
    return true;
}

static void relay_import_release(void *opaque, os64_dom_import_t *script)
{
    (void)opaque;
    os64_free((char *)script->source);
    os64_free((char *)script->url);
    os64_memset(script, 0, sizeof(*script));
}

// One request's news handed to the binding as a task, as the window hands
// a page's (yonder.c's bodies_turn): a whole answer, or a streamed body's
// head, a piece (asked for, or every piece once the body has ended), its
// end once every byte was taken. A request the binding waits on no more
// is let go with no task. False when no task ran.
static bool relay_step(Serving *s, bool *going)
{
    Record *r = s->r;
    os64_js_outcome_t out;
    os64_memset(&out, 0, sizeof(out));
    for (;;) {
        os64_lock_acquire(&r->lock);
        Answer *a = answer_take(r, 0);
        os64_lock_release(&r->lock);
        if (a == NULL)
            break;
        // An answer for a request done with (cancelled, a synchronous one
        // given up on, or one whose head came down its pipe, which says how
        // it ends) is dropped.
        Relay *e = a->script ? NULL : relay_find(s, a->relay);
        if (e == NULL || e->head_given || !os64_dom_fetch_waiting(s->dom, e->token)) {
            if (e != NULL && !e->head_given)
                relay_free(s, e);
            answer_free(a);
            continue;
        }
        int64_t began = os64_micros();
        os64_dom_response_t response;
        yonder_fetched_response(a->got, &response);
        e->busy = true;
        (void)os64_dom_fetched(s->dom, e->token, &response, &out);
        relay_free(s, e);
        answer_free(a);
        *going = !serving_judged(s, &out, began);
        return true;
    }
    for (Relay *e = s->relays, *next; e != NULL; e = next) {
        next = e->next;
        yonder_fetch_pipe_state_t st;
        yonder_fetch_pipe_look(e->pipe, &st);
        bool finished = st.ended || st.alone;
        bool head = st.headed && !e->head_given;
        bool piece = e->head_given && (e->asked || finished) && st.unread != 0;
        bool end = e->head_given && st.unread == 0 && finished;
        if (!head && !piece && !end)
            continue;
        if (!os64_dom_fetch_waiting(s->dom, e->token)) {
            relay_free(s, e);
            continue;
        }
        int64_t began = os64_micros();
        bool done = false;
        e->busy = true;
        if (head) {
            e->head_given = true;
            os64_dom_response_t response;
            yonder_fetched_response(yonder_fetch_pipe_headed(e->pipe), &response);
            (void)os64_dom_fetch_head(s->dom, e->token, &response, &out);
        } else if (piece) {
            size_t n = 0;
            const uint8_t *bytes = yonder_fetch_pipe_borrow(e->pipe, YONDER_FETCH_PIPE_CHUNK_MAX, &n);
            if (bytes == NULL) {
                (void)os64_dom_fetch_end(s->dom, e->token, false, &out);
                done = true;
            } else {
                e->asked = false;
                (void)os64_dom_fetch_body(s->dom, e->token, bytes, n, &out);
                yonder_fetch_pipe_give_back(e->pipe, n);
            }
        } else {
            // A writer gone with no end left a body that never ended.
            (void)os64_dom_fetch_end(s->dom, e->token, st.ended && st.ok, &out);
            done = true;
        }
        e->busy = false;
        if (done || e->cancelled)
            relay_free(s, e);
        else
            relay_rotate(s, e);
        *going = !serving_judged(s, &out, began);
        return true;
    }
    return false;
}

// Every request still out let go, at the worker's end.
static void relays_free(Serving *s)
{
    while (s->relays != NULL)
        relay_free(s, s->relays);
    yonder_fetched_free(s->sync_got);
    s->sync_got = NULL;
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

// The worker's binding: its script's final address, its owner's secure
// context, the agent it was born under, the clock, the page's blob store,
// and its providers (the link, the network and importScripts), whose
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
    options.policies = r->policies;
    options.referrer_policy = r->policy;
    os64_dom_worker_settings_t settings = {&options, r->name, r->name_length, r->token, r->secure};
    os64_js_outcome_t out;
    os64_dom_t *dom = os64_dom_create_worker(runtime, &settings, &out);
    if (dom == NULL)
        return NULL;
    (void)os64_dom_blob_origin(dom, &r->blob_origin);
    const os64_dom_workers_t provider = {.opaque = s, .link = serving_link, .report = serving_report,
                                         .import = relay_import, .import_release = relay_import_release};
    os64_dom_set_workers(dom, &provider);
    const os64_dom_network_t network = {.start = relay_start, .cancel = relay_cancel, .run = relay_run,
                                        .release = relay_release, .opaque = s, .more = relay_more};
    os64_dom_set_network(dom, &network);
    os64_dom_set_bitmap_decode(dom, &yonder_bitmap_decode_here_ops);
    // A worker has no image elements: nothing is lent to it.
    const os64_dom_image_provider_t images = {.opaque = s, .bitmap_refused = serving_bitmap_refused};
    os64_dom_set_images(dom, &images);
    if (r->agent != NULL)
        os64_dom_set_user_agent(dom, serving_agent, s);
    os64_dom_set_global_miss(dom, serving_global_miss, s);
    os64_dom_set_member_miss(dom, serving_member_miss, s);
    return dom;
}

// The serving thread's end of a record for a failure it found: CLOSING,
// which its loop reads before the next task.
static void serving_fail(Record *r, const char *why)
{
    os64_lock_acquire(&r->lock);
    (void)record_close(r, YONDER_WORKER_END_FAILED, why);
    os64_lock_release(&r->lock);
}

// A record of the page's on a lane, taken outside any task: queued at the
// port that holds the lane (which runs it as its own message), relayed to
// the lane it is paired with, or dropped, its pack's lanes closed back. A
// pack that breaks a lane's rule fails the worker, as does a close back
// past the page's inbox's bound (close_back). REFUSED, which a call
// made between tasks is not answered, is taken as a drop rather than
// left at the head, which would leave the loop asking again for ever.
// Every drop is counted on the record, and the first REFUSED is told on
// it, since it is a message nobody should have lost. False when the
// worker failed.
static bool serving_port(Serving *s, const Item *it)
{
    Record *r = s->r;
    if (it->kind == ITEM_PORT_CLOSE) {
        (void)os64_dom_port_closed(s->dom, r->token, it->lane);
        return true;
    }
    os64_dom_port_arrival_t a =
        os64_dom_port_message(s->dom, r->token, it->lane, 0, it->pack, it->length, NULL, NULL);
    if (a == OS64_DOM_PORT_DELIVERED || a == OS64_DOM_PORT_RELAYED)
        return true;
    if (a != OS64_DOM_PORT_BROKEN)
        port_dropped(r, 0);
    if (a == OS64_DOM_PORT_REFUSED && !r->refused_told[0]) {
        r->refused_told[0] = true;
        serving_tell(r, ITEM_NOTE, WORKER_PORT_REFUSED, NULL, 0, 0);
    }
    const char *why = a == OS64_DOM_PORT_BROKEN ? WORKER_LANE_RULE : close_back(r, 1, it->pack, it->length, 0);
    if (why == NULL)
        return true;
    serving_fail(r, why);
    return false;
}

// One task: what the page sent (a message, or a record on a lane, which is
// no task), a message of the worker's own queue (a port's) or a timer,
// whichever was queued first (os64_dom_task_due), so neither a page nor a
// worker that posts without end holds a timer. A request's news, which has
// no number, goes ahead of the worker's own queue, but not twice running
// while that queue has a task, so a body that keeps coming holds no timer
// either. False when it took nothing.
static bool serving_task(Serving *s, bool *going)
{
    Record *r = s->r;
    os64_js_outcome_t out;
    os64_memset(&out, 0, sizeof(out));
    Item it;
    os64_lock_acquire(&r->lock);
    r->parked = false;
    __atomic_store_n(&s->t->rang, false, __ATOMIC_RELEASE);
    os64_lock_release(&r->lock);
    // The time is asked for only where a timer may have come due by it: a
    // read is a system call, and most passes take a message with no timer
    // set.
    uint64_t now = os64_dom_timer_next(s->dom) != UINT64_MAX ? yonder_now_ms() : 0, number;
    os64_dom_task_t own = os64_dom_task_due(s->dom, now, &number);
    os64_lock_acquire(&r->lock);
    bool open = r->state < W_CLOSING;
    Inbox *sent = &r->inbox[0];
    uint64_t next = open && sent->count != 0 ? sent->slots[sent->head].number : UINT64_MAX;
    bool took = next < number && inbox_take(sent, &it);
    os64_lock_release(&r->lock);
    if (took && it.kind != YONDER_WORKER_ITEM_MESSAGE) {
        *going = !serving_port(s, &it);
        item_release(&it);
        return true;
    }
    int64_t began = os64_micros();
    if (took) {
        os64_dom_arrival_refusal_t refusal;
        os64_dom_arrival_t arrival = os64_dom_worker_message(s->dom, r->token, it.pack, it.length, &refusal, &out);
        // A refusal asks to be asked again; the message is dropped instead,
        // as the owner's runner drops one, so its lanes close back.
        bool unread = refusal.unread || arrival == OS64_DOM_ARRIVAL_REFUSED;
        const char *why = refusal.lane ? WORKER_LANE_RULE
                          : unread     ? close_back(r, 1, it.pack, it.length, 0)
                                       : NULL;
        bool broke = why != NULL;
        if (broke)
            serving_fail(r, why);
        item_release(&it);
        *going = !serving_judged(s, &out, began) || broke;
        return true;
    }
    bool passed = s->relayed && own != OS64_DOM_TASK_NONE;  // the news waits for one of its tasks
    s->relayed = open && !passed && relay_step(s, going);
    if (s->relayed)
        return true;
    if (own == OS64_DOM_TASK_NONE)
        return false;
    // The queue drops messages nobody hears, up to the next of the others.
    // With no task run the thread looks again before it parks (serving_due),
    // but for the news that waited, which it is told of here.
    if (!(own == OS64_DOM_TASK_MESSAGE ? os64_dom_message_fire_until(s->dom, next, &out)
                                       : os64_dom_timer_fire(s->dom, now, &out)))
        return passed;
    *going = !serving_judged(s, &out, began);
    return true;
}

// How long an owed close waits to be asked again.
#define SERVING_LANES_RETRY_MS 100u

// When the binding's next timer or message is due, or an owed close's
// retry: UINT64_MAX for none.
static uint64_t serving_due(const Serving *s)
{
    uint64_t due = os64_dom_timer_next(s->dom), message = os64_dom_message_next(s->dom);
    if (message < due)
        due = message;
    // A close the settle could not queue for want of memory stays owed,
    // and is asked again this long after, as the window asks again for its
    // runtimes'.
    if (os64_dom_lanes_owed(s->dom) != 0) {
        uint64_t retry = yonder_now_ms() + SERVING_LANES_RETRY_MS;
        if (retry < due)
            due = retry;
    }
    return due;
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
// MessagePort's among them, and they read the binding, which may cancel
// its requests. Then every request's reader side let go and the answers
// dropped (none is queued once the record is closing), the worker's inbox
// dropped, the facts stored, the bell taken back and ENDED written last:
// the lock's release after it is this thread's last touch of the record.
// The request queue is the window's to drop.
static void serving_end(WThread *t, Serving *s, const char *why)
{
    Record *r = s->r;
    // The worker's end is its global's: the blob URLs it named go with it
    // (BLOB_URLS.md § 6), while the record still holds the store.
    if (s->dom != NULL) {
        os64_dom_drain(s->dom);
        os64_dom_blob_revoke_own(s->dom);
    }
    os64_lock_acquire(&r->lock);
    os64_js_runtime_t *runtime = r->runtime;
    r->runtime = NULL;
    if (why != NULL)
        (void)record_close(r, YONDER_WORKER_END_FAILED, why);
    else
        (void)record_close(r, YONDER_WORKER_END_TERMINATED, NULL);
    Answer *answers = answers_take(r);
    os64_lock_release(&r->lock);
    os64_js_destroy_report(runtime, NULL);
    if (s->dom != NULL) {
        os64_dom_free(s->dom);
        s->dom = NULL;
    }
    relays_free(s);
    answers_free(answers);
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
    r->ended_number = os64_dom_task_number();
    r->state = W_ENDED;
    os64_lock_release(&r->lock);
    w->env.ring(w->env.opaque);
}

static void serve(WThread *t, Record *r)
{
    Serving s = {.r = r, .t = t};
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
        // The closes the worker's lanes owe, told after every task and
        // before the thread parks.
        if (os64_dom_lanes_owed(s.dom) != 0)
            os64_dom_lanes_settle(s.dom);
        if (serving_task(&s, &going))
            continue;
        uint64_t due = serving_due(&s);
        os64_lock_acquire(&r->lock);
        going = r->state >= W_CLOSING;
        bool more = r->inbox[0].count != 0 || r->answers != NULL ||
                    __atomic_load_n(&t->rang, __ATOMIC_ACQUIRE);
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

// ── A worker's requests (the window's side) ────────────────────────────

static Out *out_take(Record *r, uint64_t relay)
{
    for (Out **at = &r->outs; *at != NULL; at = &(*at)->next)
        if ((*at)->relay == relay) {
            Out *o = *at;
            *at = o->next;
            return o;
        }
    return NULL;
}

static size_t fetched_bytes(const yonder_fetched_t *got)
{
    if (got == NULL)
        return 0;
    return (got->url != NULL ? os64_strlen(got->url) : 0) + got->headers_len + got->body_len;
}

// `a` onto the record's answer queue and its thread rung; freed instead
// once the record is closing. An answer past the worker direction's bound
// is a network error instead, which the worker's script can catch, with
// its FAILED line; if the bound has no room even for that, the worker
// ends as a failure, as a message past it ends it.
static void answer_give(yonder_workers_t *w, Record *r, Answer *a)
{
    a->bytes = YONDER_WORKER_ITEM_BYTES + fetched_bytes(a->got) + a->length +
               (a->url != NULL ? os64_strlen(a->url) : 0);
    os64_lock_acquire(&r->lock);
    bool open = r->state < W_CLOSING, given = open && answer_append(r, a), refused = open && !given;
    if (refused) {
        yonder_fetched_free(a->got);
        os64_free(a->source);
        os64_free(a->url);
        Answer failed = {.relay = a->relay, .script = a->script, .bytes = YONDER_WORKER_ITEM_BYTES};
        *a = failed;
        given = answer_append(r, a);
        if (!given)
            (void)record_close(r, YONDER_WORKER_END_FAILED, "its inbox passed 256 MiB");
    }
    if (given && r->bell != NULL)
        (void)os64_bell_ring(r->bell);
    os64_lock_release(&r->lock);
    if (refused && given && w->env.failed != NULL)
        w->env.failed(w->env.opaque, r->owner, r->key, "a response passed its inbox's 256 MiB: a network error instead");
    if (!given)
        answer_free(a);
}

// A request that will not be run, answered as a network error (an
// importScripts' as a script that could not be had); with no memory for
// the answer, nothing is answered: a nested wait ends at the task's stop
// or the worker's close, and a fetch's promise never settles.
static void answer_failed(yonder_workers_t *w, Record *r, uint64_t relay, bool script)
{
    Answer *a = os64_calloc(1, sizeof(*a));
    if (a == NULL)
        return;
    a->relay = relay;
    a->script = script;
    answer_give(w, r, a);
}

void yonder_workers_reaped(yonder_workers_t *w, os64_dom_link_t token, uint64_t relay, bool headed,
                           yonder_fetched_t *got)
{
    Record *r = w != NULL ? record_find(w, token) : NULL;
    Out *o = r != NULL ? out_take(r, relay) : NULL;
    bool answers = o != NULL && !headed;
    os64_free(o);
    Answer *a = answers ? os64_calloc(1, sizeof(*a)) : NULL;
    if (a == NULL) {
        yonder_fetched_free(got);
        // No memory for the answer: the request is a network error, if
        // anything can be said.
        if (answers)
            answer_failed(w, r, relay, false);
        return;
    }
    a->relay = relay;
    a->got = got;
    answer_give(w, r, a);
}

void yonder_workers_imported(yonder_workers_t *w, os64_dom_link_t token, uint64_t relay, bool ok,
                             char *source, size_t length, const char *url, bool muted)
{
    Record *r = w != NULL ? record_find(w, token) : NULL;
    Out *o = r != NULL ? out_take(r, relay) : NULL;
    Answer *a = o != NULL ? os64_calloc(1, sizeof(*a)) : NULL;
    char *final = a != NULL && ok ? copy_text(url) : NULL;
    os64_free(o);
    if (a == NULL || (ok && (source == NULL || final == NULL))) {
        os64_free(source);
        os64_free(final);
        if (a != NULL) {
            a->relay = relay;
            a->script = true;
            answer_give(w, r, a);
        }
        return;
    }
    *a = (Answer){.relay = relay, .script = true, .ok = ok, .muted = muted,
                  .source = ok ? source : NULL, .length = ok ? length : 0, .url = final};
    if (!ok)
        os64_free(source);
    answer_give(w, r, a);
}

void yonder_workers_orphaned(yonder_workers_t *w)
{
    for (Record *r = w != NULL ? w->records : NULL; r != NULL; r = r->next) {
        // A script being fetched: the record never had a thread.
        if (r->job != 0 && !r->script_ready && r->state == W_WAITING) {
            r->job = 0;
            record_end_waiting(r, YONDER_WORKER_END_FAILED, "its script's fetch stopped with the window's workers");
            w->env.ring(w->env.opaque);
        }
        while (r->outs != NULL) {
            Out *o = r->outs;
            r->outs = o->next;
            answer_failed(w, r, o->relay, o->import);
            os64_free(o);
        }
    }
}

// Whether a CANCEL for `relay` follows `q` in its list: the two are
// dropped together, and nothing is submitted.
static bool request_cancelled_later(const Request *q)
{
    for (const Request *at = q->next; at != NULL; at = at->next)
        if (at->kind == REQUEST_CANCEL && at->relay == q->relay)
            return true;
    return false;
}

// One request off the record's queue, as its kind says: a FETCH or an
// IMPORT made a job (its pipe's writer side passed to the job), a CANCEL
// its job cancelled. One the window cannot begin answers as a network
// error.
static void request_submit(yonder_workers_t *w, Record *r, Request *q)
{
    const yonder_workers_env_t *e = &w->env;
    if (q->kind == REQUEST_CANCEL) {
        Out *o = out_take(r, q->relay);
        if (o != NULL && e->cancel != NULL)
            e->cancel(e->opaque, o->job);
        os64_free(o);
        return;
    }
    if (request_cancelled_later(q))
        return;
    bool import = q->kind == REQUEST_IMPORT;
    Out *o = os64_calloc(1, sizeof(*o));
    uint64_t job = 0;
    if (o != NULL && import && e->import != NULL)
        job = e->import(e->opaque, r->owner, r->token, q->relay, r->final_url, r->policy, &r->blob_origin, q->url);
    else if (o != NULL && !import && e->request != NULL)
        job = e->request(e->opaque, r->owner, r->token, q->relay, r->final_url, &q->q, q->pipe);
    else
        yonder_fetch_pipe_release(q->pipe);
    q->pipe = NULL;
    if (job == 0) {
        os64_free(o);
        answer_failed(w, r, q->relay, import);
        return;
    }
    *o = (Out){.next = r->outs, .relay = q->relay, .job = job, .import = import};
    r->outs = o;
}

// The record's requests, all of them: submitted while it runs, dropped
// with its jobs cancelled once it is closing. The window is the one that
// drops the queue, so a request queued as the worker ends is never left.
static void requests_turn(yonder_workers_t *w, Record *r)
{
    os64_lock_acquire(&r->lock);
    Request *list = requests_take(r);
    bool closing = r->state >= W_CLOSING;
    os64_lock_release(&r->lock);
    if (closing) {
        requests_free(list);
        outs_cancel(w, r);
        return;
    }
    for (Request *q = list; q != NULL; q = q->next)
        request_submit(w, r, q);
    requests_free(list);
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
    // The workers' requests, submitted or dropped.
    for (Record *r = w->records; r != NULL; r = r->next)
        if (r->given)
            requests_turn(w, r);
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

// `r`'s next item for its owner, its page inbox's head, else its end once
// ENDED: its number (UINT64_MAX for none), and when it was queued.
static uint64_t record_next(Record *r, uint64_t *queued_ms)
{
    uint64_t number = UINT64_MAX;
    os64_lock_acquire(&r->lock);
    if (r->inbox[1].count != 0) {
        const Item *head = &r->inbox[1].slots[r->inbox[1].head];
        number = head->number;
        *queued_ms = head->queued_ms;
    } else if (r->state == W_ENDED) {
        number = r->ended_number;
        *queued_ms = r->ended_ms;
    }
    os64_lock_release(&r->lock);
    return number;
}

// The record of `owner`'s whose next item was queued first, with that
// item's number and time; NULL, and UINT64_MAX for both, for none.
static Record *record_first(const yonder_workers_t *w, const os64_dom_t *owner, uint64_t *number, uint64_t *queued_ms)
{
    Record *first = NULL;
    *number = *queued_ms = UINT64_MAX;
    for (Record *r = w != NULL ? w->records : NULL; r != NULL && owner != NULL; r = r->next) {
        uint64_t at = 0, next = r->owner == owner ? record_next(r, &at) : UINT64_MAX;
        if (next < *number) {
            *number = next;
            *queued_ms = at;
            first = r;
        }
    }
    return first;
}

uint64_t yonder_workers_next(const yonder_workers_t *w, const os64_dom_t *owner, uint64_t *number)
{
    uint64_t queued_ms;
    (void)record_first(w, owner, number, &queued_ms);
    return queued_ms;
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
    if (e->fact != NULL && (r->lanes_given[0] | r->lanes_given[1]) != 0) {
        os64_snprintf(line, sizeof(line),
                      "ports: %lu lanes given, records %lu to the worker and %lu to the page, closes %lu and %lu, "
                      "dropped %lu and %lu",
                      (unsigned long)r->lanes_given[0] + r->lanes_given[1], (unsigned long)r->port_records[0],
                      (unsigned long)r->port_records[1], (unsigned long)r->port_closes[0],
                      (unsigned long)r->port_closes[1], (unsigned long)r->port_drops[0],
                      (unsigned long)r->port_drops[1]);
        e->fact(e->opaque, r->owner, r->key, line);
    }
    if (r->end == YONDER_WORKER_END_FAILED && e->failed != NULL)
        e->failed(e->opaque, r->owner, r->key, r->why[0] != '\0' ? r->why : "it failed");
    if (r->broken != 0 && e->failed != NULL)
        e->failed(e->opaque, r->owner, r->key, r->broken_first);
    for (uint32_t i = 0; i < r->nmisses && e->missing != NULL; i++)
        e->missing(e->opaque, r->owner, r->misses[i].kind, r->misses[i].name, r->misses[i].times);
}

// A record of the worker's on a lane, taken by its owner between tasks:
// serving_port's rules, against the owner's runtime, with the closes back
// onto the worker's inbox. A relay that found its window's link full is a
// drop too: a relayed pack names no lane to close back, so it is counted
// and nothing more (DEBTS.md).
static void owner_port(yonder_workers_t *w, Record *r, const Item *it)
{
    if (it->kind == ITEM_PORT_CLOSE) {
        (void)os64_dom_port_closed(r->owner, r->token, it->lane);
        return;
    }
    os64_dom_port_arrival_t a =
        os64_dom_port_message(r->owner, r->token, it->lane, 1, it->pack, it->length, NULL, NULL);
    if (a == OS64_DOM_PORT_DELIVERED || a == OS64_DOM_PORT_RELAYED)
        return;
    if (a != OS64_DOM_PORT_BROKEN)
        port_dropped(r, 1);
    if (a == OS64_DOM_PORT_REFUSED && !r->refused_told[1] && w->env.failed != NULL) {
        r->refused_told[1] = true;
        w->env.failed(w->env.opaque, r->owner, r->key, WORKER_PORT_REFUSED);
    }
    const char *why = a == OS64_DOM_PORT_BROKEN ? WORKER_LANE_RULE : close_back(r, 0, it->pack, it->length, 1);
    if (why != NULL)
        record_fail(w, r, why);
}

// A MESSAGE item the owner took and ran: a pack that broke a lane's rule
// fails the worker; one never unpacked has its lanes closed back onto the
// worker's inbox.
void yonder_workers_ran(yonder_workers_t *w, const yonder_worker_item_t *item)
{
    Record *r = w != NULL && item->kind == YONDER_WORKER_ITEM_MESSAGE && (item->unread || item->lane_broken)
                    ? record_find(w, item->token)
                    : NULL;
    const char *why = r == NULL         ? NULL
                      : item->lane_broken ? WORKER_LANE_RULE
                                          : close_back(r, 0, item->pack, item->length, 1);
    if (why != NULL)
        record_fail(w, r, why);
}

// The most records a take hands on (NOTEs, lanes' records) before it
// answers false and lets the page's loop turn.
#define TAKE_HANDED_MAX 32u

bool yonder_workers_take(yonder_workers_t *w, const os64_dom_t *owner, yonder_worker_item_t *item)
{
    os64_memset(item, 0, sizeof(*item));
    // Once something that is no task has been handed on (a NOTE, a lane's
    // record), the take stops before the next task item: the caller judged
    // only the first item's number against the document's timers and
    // messages, and the next must be judged by its own. It also stops
    // after TAKE_HANDED_MAX of them, so a burst over a port holds the
    // page's loop no longer than the caller goes on asking (queued_task).
    unsigned handed = 0;
    for (;;) {
        if (handed >= TAKE_HANDED_MAX)
            return false;
        uint64_t number, queued_ms;
        Record *r = record_first(w, owner, &number, &queued_ms);
        if (r == NULL)
            return false;
        Item it;
        os64_lock_acquire(&r->lock);
        Inbox *b = &r->inbox[1];
        int head = b->count != 0 ? b->slots[b->head].kind : -1;
        bool task = head != ITEM_NOTE && head != ITEM_PORT && head != ITEM_PORT_CLOSE;
        bool took = !(handed != 0 && task) && inbox_take(b, &it);
        bool ended = handed == 0 && !took && r->state == W_ENDED;
        os64_lock_release(&r->lock);
        if (took && it.kind == ITEM_NOTE) {
            if (w->env.failed != NULL)
                w->env.failed(w->env.opaque, r->owner, r->key, it.message);
            item_release(&it);
            handed++;
            continue;
        }
        if (took && (it.kind == ITEM_PORT || it.kind == ITEM_PORT_CLOSE)) {
            owner_port(w, r, &it);
            item_release(&it);
            handed++;
            continue;
        }
        if (took) {
            item->kind = (yonder_worker_item_kind_t)it.kind;
            item->token = r->token;
            item->pack = it.pack;
            item->length = it.length;
            item->report = (os64_dom_worker_report_t){it.message, it.filename, it.line, it.column};
            item->unread = it.kind == YONDER_WORKER_ITEM_MESSAGE;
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

yonder_workers_state_t yonder_workers_state(yonder_workers_t *w, uint64_t now)
{
    bool running = false, owed = false;
    for (Record *r = w != NULL ? w->records : NULL; r != NULL; r = r->next) {
        // A script in hand waits for the turn to give it a thread, unless
        // the bound holds it until another worker ends.
        if (!r->given) {
            if (r->script_ready && r->state == W_WAITING && w->counts.live < YONDER_WORKERS_LIVE)
                owed = true;
            continue;
        }
        os64_lock_acquire(&r->lock);
        bool idle = r->parked && r->inbox[0].count == 0 && r->answers == NULL &&
                    !(r->thread != NULL && __atomic_load_n(&r->thread->rang, __ATOMIC_ACQUIRE));
        bool due = idle && r->parked_due <= now;
        // Its thread inside relay_wait with that relay's answer not yet
        // here: what wakes it is the window's answer, or its own deadline.
        bool waiting = r->relay_waiting != 0 && !answer_held(r, r->relay_waiting);
        // A closing worker's thread is on its way to ENDED, whatever it was
        // doing when the close rang it: parked and waiting say only what
        // it was doing before it woke.
        bool closing = r->state == W_CLOSING;
        if (r->state != W_ENDED && (closing || (!(idle && !due) && !waiting)))
            running = true;
        else if (waiting || r->requests != NULL)
            owed = true;
        if (due && r->bell != NULL)
            (void)os64_bell_ring(r->bell);
        os64_lock_release(&r->lock);
    }
    return running ? YONDER_WORKERS_RUNNING : owed ? YONDER_WORKERS_OWED : YONDER_WORKERS_AT_REST;
}

bool yonder_workers_quiet(yonder_workers_t *w, uint64_t now)
{
    return yonder_workers_state(w, now) == YONDER_WORKERS_AT_REST;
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
        outs_cancel(w, r);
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
