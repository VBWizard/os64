#ifndef YONDER_PAGE_KEEPER_H
#define YONDER_PAGE_KEEPER_H

// THE LANE: what keep_pages keeps of a page (diag.h) is written to the disk
// by a thread of its own, so the window does not wait for the writes. The
// window hands over a copy of each thing kept, in the order it came, and
// the lane writes them one at a time in that order.
//
// What holds however the two threads run:
// - a resource's file is on the disk before the page's index names it, and
//   the index holds the lines in the order they were handed over;
// - a page one of whose steps failed has nothing more written, so what is
//   kept of it never looks whole;
// - the state a page is read in (yonder_kept_page_state) says what IS on
//   the disk, never what was asked for.
// The index is written whole once for each run of one page's jobs, so a
// burst of them costs a few index writes and not one each.
//
// THE BUDGET: what the lane holds comes to at most YONDER_PAGE_KEEPER_BYTES.
// Something that would pass it waits for the disk first, on the window's
// thread: a kept page is never cut short to save time. One thing larger
// than the budget is taken alone.
//
// Every call here is the window thread's; the two ops are called on the
// lane's own thread, which exists only while something waits to be written.
// Pure over os64/lock.h, os64/thread.h and the ops:
// tools/test_page_keeper_host.sh.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct yonder_page_keeper yonder_page_keeper_t;
typedef struct yonder_kept_page yonder_kept_page_t;
typedef struct yonder_kept_job yonder_kept_job_t;

#define YONDER_PAGE_KEEPER_BYTES ((size_t)64 << 20)

// Why a page is not whole, as its record says it.
#define YONDER_KEPT_FAILED_STEP "a step of keeping the page failed"
#define YONDER_KEPT_NO_MEMORY "no memory to keep a piece of the page"
#define YONDER_KEPT_NO_THREAD "no thread to write the page"
#define YONDER_KEPT_TOO_LARGE "the page is larger than is kept"

typedef struct {
    // Writes the file whole or not at all; `fresh` fails when something is
    // at `path` already.
    bool (*write)(const char *path, const void *bytes, size_t n, bool fresh);
    // Some page's state may have moved. NULL rings nobody.
    void (*ring)(void);
} yonder_page_keeper_ops_t;

// NULL on no memory. No thread is started before something is kept.
yonder_page_keeper_t *yonder_page_keeper_new(const yonder_page_keeper_ops_t *ops);
// Jobs handed over and not done with.
unsigned yonder_page_keeper_out(const yonder_page_keeper_t *lane);
// How many times the budget made the window wait.
unsigned yonder_page_keeper_waits(const yonder_page_keeper_t *lane);
// Joins the lane's thread if it has ended.
void yonder_page_keeper_reap(yonder_page_keeper_t *lane);
// Returns once everything handed over is written or let go.
void yonder_page_keeper_wait(yonder_page_keeper_t *lane);
// The lane let go, once everything handed over is done with. Every page
// has been dropped by then. NULL is harmless.
void yonder_page_keeper_free(yonder_page_keeper_t *lane);

// One page to keep: its bytes go to `html`, its resources and their index
// into `folder`, which is there. `header` begins the index, and outlives
// the page. It is the caller's until dropped, and its jobs' after that.
// NULL on no memory.
yonder_kept_page_t *yonder_kept_page_new(yonder_page_keeper_t *lane, const char *folder, const char *html,
                                         const char *header);
// The caller is done with the page; what was handed over is still written.
// NULL is harmless.
void yonder_kept_page_drop(yonder_kept_page_t *page);

typedef struct {
    uint32_t lines;             // what the index on the disk holds
    bool bytes;                 // the page's own bytes are on the disk
    const char *failed;         // why the page is not whole, NULL while nothing failed
    unsigned out;               // its jobs not done with
} yonder_kept_state_t;
void yonder_kept_page_state(const yonder_kept_page_t *page, yonder_kept_state_t *out);
// A step of the caller's own failed: what waits of the page is let go. The
// first reason given stands.
void yonder_kept_page_fail(yonder_kept_page_t *page, const char *why);

// The page's own bytes, taken from the caller whatever the answer (they are
// os64_malloc's; NULL for a page of none). False when the page has failed.
bool yonder_kept_page_bytes(yonder_kept_page_t *page, char *bytes, size_t n);
// One resource: a copy of `bytes` for the file `file` in the page's folder,
// or no file when `bytes` is NULL, and room for its line in the index,
// `line` characters and a NUL, which the caller writes. NULL when the page
// has failed, no memory for the job being one way it fails.
yonder_kept_job_t *yonder_kept_job_new(yonder_kept_page_t *page, const char *file, size_t line, const void *bytes,
                                       size_t n);
char *yonder_kept_job_line(yonder_kept_job_t *job);
// Hands the job over. False when it could not be: the page has then failed
// and the job is gone.
bool yonder_kept_job_submit(yonder_kept_job_t *job);

#endif
