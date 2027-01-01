#ifndef YONDER_FETCH_PIPE_H
#define YONDER_FETCH_PIPE_H

// A script's request's answer AS IT ARRIVES (STREAMS.md § 5, S3). The
// fetch job, on a thread that is not the reader's, writes the head and then
// reads the body's bytes off the wire straight into the pipe's ring; the reader takes them out
// and hands them to its binding (dom.h's os64_dom_fetch_head, _body, _end)
// as the script asks for them. The reader is the window for a page's
// request, and the serving thread for a dedicated worker's (worker.h). The job's product (fetch_job.h)
// still says how the request ended, as it does for a whole answer.
//
// BACKPRESSURE: the writer holds off its next read off the wire while
// YONDER_FETCH_PIPE_WINDOW bytes wait unread, so a body nobody reads stops
// there. A body smaller than that never makes the job wait: it ends when
// the body is off the wire, read or not, and once the body has ended its
// reader hands over whatever is left, asked for or not (yonder.c once the
// window reaps the job, worker.c once the pipe says it ended), so unread
// bytes stay here only a few turns past the job that answered for them.
//
// Two sides hold the pipe, the writer and the reader, and each lets go of
// it once (yonder_fetch_pipe_release). A side alone in it knows the other
// has gone: a writer whose reader went writes nothing more, and stops
// waiting for room.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "dom/dom.h"
#include "fetch_job.h"

// The unread bytes the writer will hold before it waits for the reader,
// and the most one borrow hands the reader (one page's chunk): 64 KiB,
// under the heap's mapping threshold (an allocation of 128 KB or more is a
// map and an unmap under the heap's lock), and the order of the chunks
// other browsers hand a page.
#define YONDER_FETCH_PIPE_WINDOW ((size_t)16 * 1024 * 1024)
#define YONDER_FETCH_PIPE_CHUNK_MAX ((size_t)64 * 1024)

// A new pipe, held by both sides, whose writer calls `ring(ctx)` when the
// reader has something new to look at: the head, the end, or a piece the
// reader asked for. NULL `ring` never rings. NULL on no memory.
yonder_fetch_pipe_t *yonder_fetch_pipe_new(void (*ring)(void *ctx), void *ctx);
// One side lets go; the last frees the pipe and what it holds.
void yonder_fetch_pipe_release(yonder_fetch_pipe_t *pipe);

// ── The writer (the fetch job) ──────────────────────────────────────────

// The head, copied (its type, status, status text, URL, redirect flag,
// header block; no bytes): the reader may hand it to the page from now
// on. False on no memory, when nothing was published.
bool yonder_fetch_pipe_head(yonder_fetch_pipe_t *pipe, const yonder_fetched_t *head);
// The body's length, when the head says it (-1 when it does not, which is
// also the answer for a coded body: its Content-Length is the coded bytes',
// not the decoded ones the ring holds): a body under 64 KiB has a ring
// just past its own size, and a longer one's ring grows once, to the rest
// of the body (fetch_pipe.c § GROWTH). Before the first lend.
void yonder_fetch_pipe_expect(yonder_fetch_pipe_t *pipe, int64_t length);
// Free space for the body's next bytes, read off the wire straight into it
// and then committed: its start, and its length in `*length`. It waits
// while YONDER_FETCH_PIPE_WINDOW bytes wait unread, and grows the ring
// below that. NULL when the reader has gone, `cancelled(ctx)` says so
// (NULL asks nothing), or there was no memory.
uint8_t *yonder_fetch_pipe_lend(yonder_fetch_pipe_t *pipe, size_t *length, bool (*cancelled)(void *ctx), void *ctx);
// `length` bytes of the lent space hold the body's next bytes.
void yonder_fetch_pipe_commit(yonder_fetch_pipe_t *pipe, size_t length);
// The body's end: whole (`ok`), or a network error part way.
void yonder_fetch_pipe_end(yonder_fetch_pipe_t *pipe, bool ok);

// ── The reader (the window, or a worker's thread) ──────────────────────────

typedef struct {
    bool headed;                // the head is published (yonder_fetch_pipe_headed)
    size_t unread;              // bytes written and not yet taken
    bool ended, ok;             // the end, and whether the body ended whole
    // The writer has let go: nothing more comes. A writer lets go after
    // its end, or without one when its job was released unreaped (the
    // pool destroyed), which leaves a body that never ends.
    bool alone;
} yonder_fetch_pipe_state_t;

// What the pipe holds now. Looking clears the ring: the writer's next
// news rings the reader again.
void yonder_fetch_pipe_look(yonder_fetch_pipe_t *pipe, yonder_fetch_pipe_state_t *out);
// The head, once published (it does not change after), else NULL.
const yonder_fetched_t *yonder_fetch_pipe_headed(yonder_fetch_pipe_t *pipe);
// The script asks for more: the writer's next piece rings the reader.
void yonder_fetch_pipe_ask(yonder_fetch_pipe_t *pipe);
// What the body has cost inside the pipe, for the page's record: the bytes
// and pieces handed to the reader, the allocations the pipe made for the
// body (the ring's birth and its grows) and the grows alone, the bytes it
// copied (a grow's), the pieces of 128 KiB or more (each would become a
// page's chunk the engine's allocator maps and unmaps), and whether the
// body came with a length the ring could use (yonder_fetch_pipe_expect).
typedef struct {
    uint64_t bytes;
    uint32_t pieces;
    uint32_t allocations;
    uint32_t grows;
    uint64_t copied;
    uint32_t big;
    bool length;
} yonder_fetch_pipe_counts_t;
void yonder_fetch_pipe_counts(yonder_fetch_pipe_t *pipe, yonder_fetch_pipe_counts_t *out);
// The oldest unread bytes, at most `max`, in place: their start, and their
// length in `*length` (0, NULL, for none). They stay the reader's to copy
// until it gives them back; one borrow at a time. A borrow of bytes clears
// the ask, so an ask made while they are handed over stands.
const uint8_t *yonder_fetch_pipe_borrow(yonder_fetch_pipe_t *pipe, size_t max, size_t *length);
// The borrowed bytes' first `length` are taken (the rest stay unread).
void yonder_fetch_pipe_give_back(yonder_fetch_pipe_t *pipe, size_t length);

// A job's answer, or a pipe's head, as a binding reads it (dom.h's
// os64_dom_response_t), borrowed from `got`; NULL is a network error. A
// network error's reason stays in `got`, for the page's record: the
// binding is handed none.
void yonder_fetched_response(const yonder_fetched_t *got, os64_dom_response_t *out);

#endif
