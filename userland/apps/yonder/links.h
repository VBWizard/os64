#ifndef YONDER_LINKS_H
#define YONDER_LINKS_H

// links.h: the links between a yonder window and the windows a script
// opened from it, or the window that opened it (WINDOW_OPEN.md § 6 and
// "WO.3a, as built"). Each link is a pair of pipes to another yonder
// process, carrying owl's records (owl.h), with a reader and a writer
// thread a link. No yonder or libdom header: the host suite drives it over
// POSIX pipes and threads (tools/test_yonder_links_host.sh) and its
// mutants break each rule (tools/test_yonder_links_mutants.py).
//
// THREADS. Every function here but links_start_read runs on the page's
// thread, which owns each link's state, mirror, filing and counters and
// the records the reader has handed over. A link's lock guards only what
// the two threads share with the page: the queues between them and their
// flags.
//
// NO SIGPIPE. Each side keeps a READ end of its own outgoing pipe (the
// "copy"), so a write never finds no reader. A write into a peer that is
// gone blocks once the pipe is full instead, and after the link is retired
// the reader frees it by draining the copy. The drain reads only for a
// writer still not done LINKS_DRAIN_MS after the retire, since the peer
// may be reading the same pipe, and never after the peer's CLOSE or SEVER,
// whose sender reads to end-of-file. It only POLLS: the kernel keeps one
// waiting reader a pipe, so a drain parked in the copy could take the
// registration of a peer still parked reading it and leave that peer
// asleep with nothing to wake it.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "owl.h"

#define LINKS_SLOTS 9u              // slot 0: the parent link; 1 to 8: child links
#define LINKS_PROCESSES 8u          // windows asked, or started and not yet reaped, linked or not
#define LINKS_RECEIVE_RECORDS 256u  // a reader holds at this many records the page is not done with
#define LINKS_RECEIVE_BYTES (16u << 20)
#define LINKS_SEND_BYTES (16u << 20) // a POST, NAVIGATE or FOCUS past this answers FULL
#define LINKS_HELLO_MS 10000u       // a child's whole HELLO, from STARTING
#define LINKS_CLOSE_MS 3000u        // a child's end-of-file after CLOSE, or the page's turn kills it
#define LINKS_DRAIN_MS 20u          // a retired link's writer finishes by itself in this, or the drain reads

// A link as libdom holds it: (generation << 4) | (slot + 1), never 0. A
// slot's generation moves when the slot is freed, so a token kept past its
// link names nothing.
typedef uint64_t links_token_t;
#define LINKS_NO_TOKEN ((links_token_t)0)

typedef enum {
    LINKS_FREE = 0,
    LINKS_ASKING,    // admitted; the window starts at the next links_turn
    LINKS_STARTING,  // started; its HELLO has not come
    LINKS_OPEN,
    LINKS_SEVERED,   // the asking context ended or its cluster retired
    LINKS_CLOSED,    // the child is gone, or never started
    LINKS_ORPHANED,  // the parent link, when the opener is gone or broke it
} links_state_t;

// Why a link broke: owl's rules (owl_rule_t, below 32), and the link's own.
typedef enum {
    LINKS_RULE_NONE = 0,
    LINKS_RULE_HELLO_NOT_FIRST = 32, // a record before HELLO
    LINKS_RULE_HELLO_AGAIN,          // a second HELLO
    LINKS_RULE_VERSION,              // a version this build does not speak
    LINKS_RULE_ROLE,                 // a HELLO with the wrong role
    LINKS_RULE_DIRECTION,            // CLOSE to an opener, CLOSING to an opened window
    LINKS_RULE_JAVASCRIPT,           // a NAVIGATE to a javascript: address
    LINKS_RULE_NO_MEMORY,            // a record arrived with no memory to hold it
    LINKS_RULE_PAST_LAST,            // one past the link's own rules
} links_rule_t;

const char *links_rule_name(uint32_t rule);

// How a link ended, for the record.
typedef enum {
    LINKS_END_NONE = 0,
    LINKS_END_EOF,          // the peer closed its end
    LINKS_END_MID_RECORD,   // the peer died while writing a record
    LINKS_END_CLOSING,      // the opened window said it was closing
    LINKS_END_BROKEN,       // a rule: `rule`
    LINKS_END_SEVERED,
    LINKS_END_HELLO_TIMEOUT,
    LINKS_END_KILLED,       // CLOSE, and no end-of-file within LINKS_CLOSE_MS
    LINKS_END_SPAWN_FAILED,
    LINKS_END_WRITE_FAILED,
    LINKS_END_READ_FAILED,
    LINKS_END_NO_MEMORY,    // the window could not be started for want of memory
    LINKS_ENDS,
} links_end_t;

const char *links_end_name(links_end_t end);

// What a message's arrival came to, as the page counts it (libdom's
// os64_dom_arrival_t, less REFUSED, which takes nothing off the link).
typedef enum {
    LINKS_ARRIVAL_MESSAGE,
    LINKS_ARRIVAL_ERROR,
    LINKS_ARRIVAL_MISMATCH,
    LINKS_ARRIVAL_UNHEARD,
    LINKS_ARRIVAL_NO_DOCUMENT,
    LINKS_ARRIVAL_FAILED,
    LINKS_ARRIVALS,
} links_arrival_t;

// What the page gives the links. Every call but `ring` and `pack_free` is
// made on the page's thread.
typedef struct {
    void *opaque;
    // Start a window on these ends as its slots 0, 1 and 2 (-1: /dev/null).
    // Answers its pid, or negative.
    int64_t (*spawn)(void *opaque, int32_t in, int32_t out, int32_t err);
    // End a started window whose pid has not been reaped.
    void (*kill)(void *opaque, int64_t pid);
    // Collect one finished child without waiting: its pid, or 0 for none
    // (os64_reap). A pid that is not a window's goes to `reaped_other`.
    int64_t (*reap)(void *opaque);
    void (*reaped_other)(void *opaque, int64_t pid);
    // The page's bell (BELL_LINKS): any thread.
    void (*ring)(void *opaque);
    // A pack a POST took, freed from the writer's thread or the page's.
    void (*pack_free)(uint8_t *pack);
    // The records that act, from links_turn. `context` is what the link was
    // filed under at its open (NULL for the window, and for the parent link).
    void (*navigate)(void *opaque, links_token_t link, const void *context, const owl_navigate_t *navigate);
    void (*focus)(void *opaque);
    // CLOSE, at an opened window. The window leaves, calling links_leave:
    // the parent link ends once its writer has written what was queued.
    void (*leave)(void *opaque);
    // Deadlines in milliseconds; 0 takes LINKS_HELLO_MS and LINKS_CLOSE_MS.
    uint32_t hello_ms, close_ms;
} links_env_t;

typedef struct links links_t;

// ── The opener ───────────────────────────────────────────────────────────

// A table of links, made at the first open; NULL when out of memory.
links_t *links_make(const links_env_t *env);

typedef struct {
    const void *context;    // the frame context that asked, NULL for the window
    const void *cluster;    // what retires a frame-filed link
    bool popups;            // the setting allows windows
    const char *address;    // absolute, "" for about:blank
    const char *name;       // `name_length` bytes, none for _blank
    size_t name_length;
    int32_t width, height;  // -1: not asked
    bool popup, noopener, noreferrer;
    uint8_t cookies;        // below OWL_COOKIE_MODES
    // The asking document: its address and origin now, and the snapshot a
    // script's own navigation takes (`from`: its referrer, "" when cut).
    const char *document_address, *document_origin;
    const char *from;
    bool activation;
} links_open_ask_t;

typedef enum {
    LINKS_OPENED,        // a new link in ASKING: `*token`
    LINKS_FOUND,         // an open child link of that name: `*token`
    LINKS_UNLINKED,      // a window started with no link (noopener)
    LINKS_REFUSED,       // the counters say why
} links_open_answer_t;

links_open_answer_t links_open(links_t *t, const links_open_ask_t *ask, links_token_t *token);

// ── The opened window ────────────────────────────────────────────────────

// The records an opener wrote before this process ran, read from `in`
// without waiting. `ok` false names why this is an ordinary window. It is
// about 46 KiB: the caller gives it static storage, never a stack frame,
// since a thread's stack is not sized for it.
typedef struct {
    bool ok;
    const char *why;
    owl_hello_t hello;            // spans into the buffers below
    bool has_state;
    owl_state_t state;
    owl_navigate_t navigate;
    uint8_t name[OWL_NAME_MAX];
    uint8_t state_address[OWL_ADDRESS_MAX], state_origin[OWL_ORIGIN_MAX];
    uint8_t address[OWL_ADDRESS_MAX], from[OWL_ADDRESS_MAX], initiator[OWL_ORIGIN_MAX];
    // Bytes read past the start, for the parent link's reader.
    uint8_t rest[4096];
    size_t rest_length;
    uint8_t payload[OWL_NAVIGATE_MAX];
} links_start_t;

void links_start_read(int32_t in, links_start_t *start);

// The table of an opened window whose start was `ok` and linked (no
// noopener bit): the parent link in slot 0 on `in`, `out` and the copy of
// its outgoing pipe, OPEN with the start's STATE as its mirror, its first
// record a HELLO back. NULL, with the ends closed, for a start that is not
// `ok` or is unlinked (an unlinked window makes its table with links_make),
// when out of memory, or when a thread or bell could not be made.
links_t *links_make_opened(const links_env_t *env, const links_start_t *start, int32_t in, int32_t out,
                           int32_t copy);
links_token_t links_parent(const links_t *t);

// ── The verbs ────────────────────────────────────────────────────────────

typedef struct {
    bool closed;
    uint64_t serial;       // moves with the address or the origin
    const char *address;   // "" when closed
    const char *origin;    // serialized, "null" when closed
} links_mirror_t;

// The mirror now: no lock, no allocation, no system call.
void links_state(const links_t *t, links_token_t link, links_mirror_t *out);

typedef enum {
    LINKS_OK,
    LINKS_IS_CLOSED,
    LINKS_IS_FULL,
    // A NAVIGATE to a `javascript:` address, which the peer would answer by
    // breaking the link: nothing is sent and the link is as it was. The page
    // reports a refused navigation, not a closed link.
    LINKS_IS_JAVASCRIPT,
} links_answer_t;

// A record that is not the link's last (a POST, a NAVIGATE, a FOCUS) waits
// behind what is queued only up to LINKS_SEND_BYTES, and answers FULL past
// it or with no memory for it. The record that ends a side's writing
// (CLOSE, SEVER, CLOSING or the end at leaving) is the slot's own and is
// queued whatever the queue holds: a link has one, and a second asks for
// nothing more.
//
// A message: the pack is the link's once this answers LINKS_OK.
links_answer_t links_post(links_t *t, links_token_t link, const char *origin, const char *target, uint8_t *pack,
                          size_t pack_length);
// CLOSE, asked at `now_us` (os64_micros' clock, the page's own reading for
// the pass): a child whose end-of-file has not reached the page the env's
// close_ms later is killed at the first links_turn at or past that
// deadline (links_wake_us).
links_answer_t links_close(links_t *t, links_token_t link, uint64_t now_us);
links_answer_t links_focus(links_t *t, links_token_t link);
links_answer_t links_navigate(links_t *t, links_token_t link, const char *address, bool replace, const char *from,
                              const char *initiator, bool activation);
// window.opener = null: the flag a later document's birth reads.
void links_disown(links_t *t);
bool links_disowned(const links_t *t);

// The page's document now, for each live link's mirror of this window.
// Copies; the STATE leaves at the next links_turn.
void links_document(links_t *t, const char *address, const char *origin);

// Sever the links filed under a context, or under a cluster, that are still
// delivering, a link closing at this side's CLOSE among them: each delivers
// nothing more from then on.
void links_context_ended(links_t *t, const void *context);
void links_cluster_retired(links_t *t, const void *cluster);

// ── The page's turn ──────────────────────────────────────────────────────

// Starts what is asked, takes what the threads handed over, applies the
// records ahead of each link's first MESSAGE, ends links that ended, kills
// a closing child past its deadline at `now_us` (the page's reading of
// os64_micros for the pass) and joins threads that are done.
void links_turn(links_t *t, uint64_t now_us);
// The earliest deadline a links_turn must meet, on os64_micros' clock: a
// closing child's. UINT64_MAX for none; the page sleeps no longer.
uint64_t links_wake_us(const links_t *t);

// The MESSAGE at the head of a slot's records, if one is there.
typedef struct {
    links_token_t link;
    const void *context;
    uint64_t queued_us;    // when its reader took it
    owl_message_t message; // spans valid until links_message_taken
} links_message_t;

bool links_message_peek(const links_t *t, uint32_t slot, links_message_t *out);
// The head MESSAGE done with. What waited behind it (a record that acts,
// or the link's end) is the next links_turn's, and the page's bell is rung
// for it: the reader that queued it may never ring again.
void links_message_taken(links_t *t, uint32_t slot, links_arrival_t arrival);

// ── Children ─────────────────────────────────────────────────────────────

// A pid os64_reap answered: true when it was a window's. Its row is free,
// and no link names it from then on, so a later window that takes the row
// is never killed for a link that is not its own.
bool links_reaped(links_t *t, int64_t pid);
// A window has ended or been killed and its pid is not yet reaped.
bool links_exit_owed(const links_t *t);

// ── Leaving ──────────────────────────────────────────────────────────────

// The window is going: CLOSING on a linked parent link, then each writer
// finishes what it holds and closes its end. A link whose last record is
// on its way already (CLOSE, SEVER) ends after that one.
void links_leave(links_t *t);
// Every writer has finished. The page waits on its bell for this, bounded.
bool links_flushed(links_t *t);

// ── The record ───────────────────────────────────────────────────────────

typedef struct {
    links_state_t state;
    uint64_t generation;
    links_token_t token;
    bool closing;            // CLOSE asked
    const void *context;
    const char *origin;      // the mirror's
    uint64_t out_records, out_bytes, in_records, in_bytes, full;
    uint64_t arrivals[LINKS_ARRIVALS];
    links_end_t end;
    uint32_t rule;
    int64_t pid;
} links_info_t;

void links_info(const links_t *t, uint32_t slot, links_info_t *out);
// What the last link freed from a slot came to, as it was then (its pid
// -1): false when none has been.
bool links_last(const links_t *t, uint32_t slot, links_info_t *out);

typedef struct {
    uint64_t opened, found, unlinked;
    uint64_t refused_popups, refused_limit, refused_name, refused_javascript, refused_memory;
    uint64_t spawn_failed;
    uint32_t live;           // processes not yet reaped
} links_counts_t;

void links_counts(const links_t *t, links_counts_t *out);

// Frees a table whose threads have all been joined (the host suite's).
void links_free(links_t *t);

#endif
