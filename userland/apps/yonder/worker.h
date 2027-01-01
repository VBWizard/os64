#ifndef YONDER_WORKER_H
#define YONDER_WORKER_H

// worker.h: a window's dedicated workers (WORKERS.md § Threads, § W1, as
// built). Each worker is a RECORD the window makes when a page's script
// calls `new Worker`, served by a THREAD of the window's own, which makes
// the worker's runtime and binding, runs its script and its tasks, and
// frees both before it gives the record back. Messages cross as packs in
// two INBOXES a record, one a direction.
//
// A WORKER'S REQUESTS (WORKERS.md § Fetch). Its binding's network
// provider and importScripts are the serving thread's RELAYS: a request
// goes on the record's request queue, which the window's turn drains into
// jobs built as the page's, less the client hints (env.request,
// env.import), and its answer comes back on the record's answer queue,
// taken by the worker's loop, or by its nested wait for a synchronous
// request. A body from the network streams through a fetch pipe
// (fetch_pipe.h) whose reader is the serving thread and whose writer rings
// that thread's bell, which lives until the thread's join, after the
// pool's: no job outlives it. The window keeps an entry for each request
// out (its job), so a cancel, a closing record and a broken pool reach the
// job. Each queue's bytes count against its direction's inbox bound.
//
// THREADS. Every function here runs on the window's thread; the worker
// threads are this file's own. What the two share is in the record, under
// the record's lock: its state, its inboxes, its request and answer
// queues and their tallies, the serving thread's bell, the worker's runtime (what a terminate cancels through)
// and the end's facts. Held for work that waits on nothing and takes no
// lock the window holds: never across a pack, an unpack, a fetch, a wait,
// an engine entry or a join. The one allocation made under it is an inbox
// ring's doubling.
//
// A RECORD'S STATES (the design state's § 1), written under its lock and
// never backwards: WAITING (made; its script's fetch out) -> STARTING (a
// thread was given it) -> RUNNING (its runtime is published) -> CLOSING
// (terminate, close(), a failure, its document's departure, the window's
// leave: no task starts again) -> ENDED (its thread has freed everything
// of the worker's, or the window ended it before any thread saw it). The
// window frees a record when no thread can touch it again: once it has
// ended and its owner has taken the end or is gone, or at the leave, once
// every thread is joined.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "dom/dom.h"
#include "dom/workers.h"
#include "fetch_job.h"
#include "way/csp.h"

// The bounds (WORKERS.md § Bounds, ruled as constants, each in one place):
// - the workers of one window alive together, so also the most threads it
//   makes: a page sizes a farm by hardwareConcurrency, which answers 4, and
//   the libraries beside it keep workers of their own. A worker past it
//   waits for one to end;
// - a worker runtime's memory limit, libjs's standalone default: a limit,
//   not a reservation;
// - a worker thread's stack, real memory from its making to its join;
// - an inbox's bytes, a direction: packs are bytes no engine's limit
//   counts, so a side posting faster than the other reads would otherwise
//   grow the process without end. Each item counts its pack and
//   YONDER_WORKER_ITEM_BYTES for its slot and allocation; an append past
//   the bound ends the worker as a failure instead.
#define YONDER_WORKERS_LIVE 16u
#define YONDER_WORKER_MEMORY ((size_t)64 << 20)
#define YONDER_WORKER_STACK ((uint64_t)4 << 20)
#define YONDER_WORKER_INBOX_BYTES ((size_t)256 << 20)
#define YONDER_WORKER_ITEM_BYTES 64u
#define YONDER_WORKER_INBOX_SLOTS 64u

typedef struct yonder_workers yonder_workers_t;

// What a worker is made with: copied by yonder_workers_start, so nothing
// here need outlive the call.
typedef struct {
    os64_dom_t *owner;                  // the binding that ran `new Worker`
    const char *url;                    // resolved
    const char *name;
    size_t name_length;
    os64_dom_credentials_t credentials;
    const char *agent;                  // the agent's text at the start; NULL for yonder's own
    uint64_t memory;                    // the machine's, for navigator.deviceMemory
    uint64_t execution_ms;              // the page's task deadline
    int32_t console;                    // the handle the page's console lines go to
    os64_dom_blob_store_t *blobs;       // the owner's store, held for the record's life; NULL for none
    // The policies a data: or blob: worker is held to, its owner's as they
    // stand, copied for its thread; NULL for none, and for a worker whose
    // own response names them.
    const way_csp_list_t *policies;
    bool secure;                        // whether the owner is a secure context, and so the worker
} yonder_worker_spec_t;

// Why a worker ended: the first reason seen is kept. A worker that never
// closes lives as long as its document.
typedef enum {
    YONDER_WORKER_END_NONE,
    YONDER_WORKER_END_CLOSED,           // its own close()
    YONDER_WORKER_END_TERMINATED,       // terminate(), its document's departure, or the window's leave
    YONDER_WORKER_END_FAILED,           // a failure, which its FAILED line names
} yonder_worker_end_t;

// A worker's numbers, for its record line.
typedef struct {
    uint64_t tasks;                     // tasks run, its script's included
    uint64_t task_us;                   // their time
    size_t heap_peak;                   // the runtime's heap at its highest
    size_t inbox_peak[2];               // each inbox's tally at its highest: [0] to the worker, [1] to the page
} yonder_worker_numbers_t;

// What the window gives the workers. Every call is made on the window's
// thread but `ring`, and none with a record's lock held.
typedef struct {
    void *opaque;
    // The window's bell for the workers (BELL_WORKERS): any thread.
    void (*ring)(void *opaque);
    // Submit `token`'s script fetch (destination worker, `credentials`
    // applied) for `owner`'s page: the job, or 0 when it could not be
    // begun. The answer comes back through yonder_workers_script.
    uint64_t (*fetch)(void *opaque, os64_dom_t *owner, os64_dom_link_t token, const char *url,
                      os64_dom_credentials_t credentials);
    void (*cancel)(void *opaque, uint64_t job);
    // `owner`'s page record (diag.h): a FAILED line under `key` ("worker
    // <address>"), a fact, and a name the worker's script missed, with the
    // times it did.
    void (*failed)(void *opaque, os64_dom_t *owner, const char *key, const char *message);
    void (*fact)(void *opaque, os64_dom_t *owner, const char *key, const char *value);
    void (*missing)(void *opaque, os64_dom_t *owner, const char *kind, const char *name, uint32_t times);
    // A worker's request (its binding's, `q`), submitted as `owner`'s page
    // submits its own but for the client hints, which a worker's goes
    // without, made from the worker's origin (its address, `worker_url`):
    // the job, which names the worker's `token` and its `relay` for the
    // reap (yonder_workers_reaped), or 0 when it could not be begun.
    // `pipe` is the writer side its body streams into, NULL for one
    // answered whole (a synchronous request); the call takes it, and lets
    // it go when it makes no job.
    uint64_t (*request)(void *opaque, os64_dom_t *owner, os64_dom_link_t token, uint64_t relay,
                        const char *worker_url, const os64_dom_request_t *q, yonder_fetch_pipe_t *pipe);
    // importScripts' fetch of `url` (a classic script: destination script,
    // no-cors) for the worker at `worker_url`, whose binding takes a blob:
    // address's entry as `blob_as` (os64_dom_blob_origin): the job,
    // answered by yonder_workers_imported, or 0. It names the worker under
    // `policy`, the worker's own.
    uint64_t (*import)(void *opaque, os64_dom_t *owner, os64_dom_link_t token, uint64_t relay,
                       const char *worker_url, way_policy_t policy, const way_origin_t *blob_as, const char *url);
} yonder_workers_env_t;

// NULL on no memory, or for an `env` with no `ring`. The workers hold
// nothing of the window's but `env`.
yonder_workers_t *yonder_workers_new(const yonder_workers_env_t *env);

// libdom's start (os64_dom_workers_t): a record WAITING and its fetch
// submitted. The token, (serial << 4) | 15, or OS64_DOM_NO_LINK when the
// record or its fetch could not be made.
os64_dom_link_t yonder_workers_start(yonder_workers_t *w, const yonder_worker_spec_t *spec);

// The script's fetch answered: `source` (UTF-8, `length` bytes, the
// record's from now on, NULL when `ok` is false) and the URL it came from
// after redirects. `policies` is what its response asked for (way/csp.h),
// NULL for none and for an address with no response; the hold is the
// record's from now on. A refusal, or a list that is closed, since what the
// worker is to be held to is then unknown, ends a WAITING record as a
// failure, with no thread made for it. `policy` is the response's
// Referrer-Policy, WAY_POLICY_UNSAID for none: the worker's from then on,
// its owner's word having no part in it (Chrome 159).
void yonder_workers_script(yonder_workers_t *w, os64_dom_link_t token, bool ok, char *source, size_t length,
                           const char *final_url, way_csp_list_t *policies, way_policy_t policy);

// A worker's request's job, reaped: its answer `got`, taken (NULL for a
// job that made none, a network error). One whose head went down its pipe
// (`headed`) is carried the rest of the way there, and `got` is freed.
void yonder_workers_reaped(yonder_workers_t *w, os64_dom_link_t token, uint64_t relay, bool headed,
                           yonder_fetched_t *got);
// importScripts' job, reaped: `source` (UTF-8, `length` bytes, taken;
// NULL when `ok` is false), the URL it came from, and whether it is muted.
void yonder_workers_imported(yonder_workers_t *w, os64_dom_link_t token, uint64_t relay, bool ok,
                             char *source, size_t length, const char *url, bool muted);
// The window's pool broke and was destroyed: no job of a worker's will be
// reaped. Each request out answers as a network error, and each script
// still being fetched ends its worker as a failure. What is queued after
// this answers so at the turn (env.request and env.import make nothing).
void yonder_workers_orphaned(yonder_workers_t *w);

// The owner's side of libdom's provider: its link's asks (a POST with the
// records that follow it, a lane, a PORT_POST, a PORT_CLOSE; each pack the
// workers' when the answer is OK), terminate(), and the owner gone. A lane
// is (count << 1) | 0, the worker's own (count << 1) | 1.
os64_dom_link_answer_t yonder_workers_link(yonder_workers_t *w, os64_dom_link_t token,
                                           const os64_dom_link_ask_t *ask);
void yonder_workers_terminate(yonder_workers_t *w, os64_dom_link_t token);
void yonder_workers_owner_gone(yonder_workers_t *w, os64_dom_link_t token);

// The window's turn, each pass of its loop: the workers' requests
// submitted, and a closing record's dropped and its jobs cancelled;
// threads given to records whose scripts are in hand, up to
// YONDER_WORKERS_LIVE; and the records of a gone owner freed once ended. True when a record waits for a thread: a
// worker's end rings BELL_WORKERS, and the turn after gives it one.
bool yonder_workers_turn(yonder_workers_t *w);

// What a worker sends its owner, in order: its messages, its errors, and
// last its end.
typedef enum {
    YONDER_WORKER_ITEM_MESSAGE,
    YONDER_WORKER_ITEM_ERROR,
    YONDER_WORKER_ITEM_END,
} yonder_worker_item_kind_t;

typedef struct {
    yonder_worker_item_kind_t kind;
    os64_dom_link_t token;
    uint8_t *pack;                      // a MESSAGE's
    size_t length;
    os64_dom_worker_report_t report;    // an ERROR's, its strings the item's
    // An ERROR's: the worker's name on its page's record ("worker
    // <address>"), the item's, for the line an error nobody handled
    // writes; NULL without memory for it.
    char *key;
    bool failed;                        // an END's: it ended FAILED, and error fires at the Worker
    // A MESSAGE's: its pack was not unpacked. True as taken; the runner
    // writes over it whether the arrival unpacked it.
    bool unread;
    // A MESSAGE's: its pack broke a lane's rule (the arrival's
    // `refusal.lane`). The runner writes it.
    bool lane_broken;
} yonder_worker_item_t;

// When `owner`'s oldest item was queued, on yonder_now_ms's clock, or
// UINT64_MAX when it has none; and in `*number`, that item's place among the
// owner's queued tasks (os64_dom_task_number), which says whether it runs
// before the document's own (UINT64_MAX for none).
uint64_t yonder_workers_next(const yonder_workers_t *w, const os64_dom_t *owner, uint64_t *number);
// `owner`'s oldest item, taken: the caller runs it as a task of the owner,
// hands it to yonder_workers_ran, and frees it with
// yonder_workers_item_free. An END frees its record. The records of the
// worker's lanes on the way are no tasks: the take hands each to the
// owner's runtime (os64_dom_port_message, os64_dom_port_closed), so it is
// called between the owner's tasks, and only when its document can run
// one. Once it has handed on anything that is no task (a lane's record, a
// failure's line for the record), it stops before the next task item and
// answers false, so that item is judged against the document's timers by
// its own number; and it hands on a bounded number before answering false,
// so a burst of them does not hold the page's loop.
bool yonder_workers_take(yonder_workers_t *w, const os64_dom_t *owner, yonder_worker_item_t *item);
// What a MESSAGE the owner ran leaves to do: a pack that broke a lane's
// rule fails the worker; one nobody unpacked (`unread`) has its lanes
// closed back toward the worker. Nothing for any other item.
void yonder_workers_ran(yonder_workers_t *w, const yonder_worker_item_t *item);
void yonder_workers_item_free(yonder_worker_item_t *item);

// Where the workers stand at `now` (yonder_now_ms's clock), for a harness
// that moves its own clock. A parked worker whose timer `now` has reached
// is rung, so it runs.
typedef enum {
    // Every worker at rest, and nothing waits on the window: none mid-task
    // or closing, holding a message, an answer or a request's news, or due
    // a timer, no request waiting for the turn, and no script in hand that
    // the turn would give a thread.
    YONDER_WORKERS_AT_REST,
    // None running, and one waits on the window: a request for the turn to
    // take, a script in hand for it to give a thread, or a synchronous
    // request or import waiting on the window's answer. That last thread
    // also polls its deadlines (the task's budget, a request's timeout),
    // and runs on without the window when one passes.
    YONDER_WORKERS_OWED,
    // A worker runs: neither at rest nor waiting on the window, or closing,
    // its thread on its way to its end. What it does next depends on how
    // its thread is run, so a harness that wants the same record each run
    // takes no turn until this changes.
    YONDER_WORKERS_RUNNING,
} yonder_workers_state_t;
yonder_workers_state_t yonder_workers_state(yonder_workers_t *w, uint64_t now);
// yonder_workers_state is YONDER_WORKERS_AT_REST: nothing left for a worker
// to do, nor for the window to do for one.
bool yonder_workers_quiet(yonder_workers_t *w, uint64_t now);

// How many the window has had, for the record's fact line.
typedef struct {
    uint64_t started, ended, terminated, failed, waited;
    uint32_t live, live_peak;
} yonder_workers_counts_t;

yonder_workers_counts_t yonder_workers_counts(const yonder_workers_t *w);

// The window's leave, in two halves (the design state's § 2): first every
// record CLOSING, its jobs cancelled, every runtime cancelled, every thread told to leave and
// rung, so they unwind while the rest of the leave works; then, with
// nothing of the window's held that a worker thread takes, each thread
// joined, its bell closed, and every record and the workers freed.
void yonder_workers_leave_begin(yonder_workers_t *w);
void yonder_workers_free(yonder_workers_t *w);

#endif
