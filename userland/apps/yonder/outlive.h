#ifndef YONDER_OUTLIVE_H
#define YONDER_OUTLIVE_H

// THE REQUESTS THAT OUTLIVE THEIR PAGE: navigator.sendBeacon's, a fetch()
// that asked for `keepalive`, and what a page's scripts ask for, pictures
// included, as it is left. Each goes on when its page departs, and for a
// bounded time when yonder's window has closed.
//
// They have threads of their own because the window's pool (os64/work.h)
// cancels every job it holds when it is destroyed, which is how yonder
// leaves at once however many fetches are out: a request that must finish
// cannot be one of its jobs.
//
// THE BUDGET (Fetch § keepalive): the bodies one document has out at a time
// come to at most OS64_DOM_OUTLIVING_MAX bytes (dom.h), so a page being
// left cannot keep the machine's network busy. A request holds its bytes
// from its submit until it is reaped or cancelled. The next document starts
// with a budget of its own, as in Chrome 159.
//
// One thread owns the lane: every call here is the window thread's, and so
// is `release`; `run` and `ring` are called on the lane's own. Pure over
// os64/lock.h, os64/thread.h and the clock: tools/test_outlive_host.sh.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct yonder_outlive yonder_outlive_t;

// Requests on the wire at once, and those the lane holds, waiting or not:
// a submit past it is refused.
#define YONDER_OUTLIVE_THREADS 8
#define YONDER_OUTLIVE_MAX 256
// How much is read of an answer nobody is given: a small one read whole
// leaves its connection fit for another request.
#define YONDER_OUTLIVE_ANSWER_MAX ((uint64_t)16 * 1024)
// Set in each id the lane gives, and in none of a pool's.
#define YONDER_OUTLIVE_ID ((uint64_t)1 << 63)

typedef struct {
    // As os64/work.h's: runs a job, polling `cancelled` between bounded
    // steps, and leaves its product in *out.
    int64_t (*run)(void *job, bool (*cancelled)(void *ctx), void *ctx, void **out);
    // Lets a job and its product go (NULL for a job that never ran). On the
    // window thread.
    void (*release)(void *job, void *product);
    // From a lane's thread: a job is ready to reap. NULL rings nobody.
    void (*ring)(void);
} yonder_outlive_ops_t;

// NULL on no memory. No thread is started before a request needs one.
yonder_outlive_t *yonder_outlive_new(const yonder_outlive_ops_t *ops);
// Takes `job`, whose body is `bytes` long, for the document `owner`, and
// answers its id; 0 refuses it, the caller keeping it: past the document's
// budget, a full lane, or no memory or thread.
uint64_t yonder_outlive_submit(yonder_outlive_t *lane, void *job, size_t bytes, uint64_t owner);
// The page ended the request itself (an abort): it is given up as soon as
// its run looks, and never reaped. An id not out is ignored.
void yonder_outlive_cancel(yonder_outlive_t *lane, uint64_t id);
// The next finished job, in the order they finished, the caller's from
// here with its product; false for none.
bool yonder_outlive_reap(yonder_outlive_t *lane, uint64_t *id, void **job, void **product);
// How many requests are out or waiting to be reaped, less those cancelled.
unsigned yonder_outlive_out(const yonder_outlive_t *lane);
// The program is leaving: what is out is given until `until_us` (on
// os64_micros' clock) to finish, then cancelled; the threads are joined and
// the lane, with every job and product left in it, is let go. It returns
// as soon as nothing is out. NULL is harmless.
void yonder_outlive_finish(yonder_outlive_t *lane, int64_t until_us);

#endif
