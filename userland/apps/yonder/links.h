#ifndef YONDER_LINKS_H
#define YONDER_LINKS_H

// links.h: the links between a yonder window and the windows a script
// opened from it, or the window that opened it (WINDOW_OPEN.md § 6,
// "WO.3a, as built" and, for the lanes a MessagePort crosses on, "WO.6,
// as built"). Each link is a pair of pipes to another yonder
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
#define LINKS_SEND_BYTES (16u << 20) // a POST, PORT, NAVIGATE or FOCUS past this answers FULL
#define LINKS_HELLO_MS 10000u       // a child's whole HELLO, from STARTING
#define LINKS_CLOSE_MS 3000u        // a child's end-of-file after CLOSE, or the page's turn kills it
#define LINKS_DRAIN_MS 20u          // a retired link's writer finishes by itself in this, or the drain reads
#define LINKS_TELL_MS 250u          // a link is told the jar's changes at most this often from the turn
#define LINKS_LATER_MS 10u          // a PORT the page answered LATER is asked again this much later
#define LINKS_JAR_MS 2000u          // an opened window's first load waits at most this for the opener's first JAR
// The most changes one JAR carries, in bytes: the face's longest change
// must fit in it, or a cursor could stall behind that change. A tell longer
// than this goes as several JARs.
#define LINKS_JAR_CAP (64u << 10)

// A link as libdom holds it: (generation << 4) | (slot + 1), never 0. A
// slot's generation moves when the slot is freed, so a token kept past its
// link names nothing.
typedef uint64_t links_token_t;
#define LINKS_NO_TOKEN ((links_token_t)0)

typedef enum {
    LINKS_FREE = 0,
    LINKS_ASKING,    // admitted; the window starts at the next links_turn, or,
                     // held for the person's answer, after links_answer's Yes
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
    LINKS_RULE_NO_MEMORY,            // a record arrived, or a lane's close was owed, with no memory to hold it
    LINKS_RULE_POLICY,               // a NAVIGATE past the start carrying an opener policy
    LINKS_RULE_JAR,                  // a JAR whose changes break the jar's format
    LINKS_RULE_LANE,                 // a pack introducing a lane against the lane's rules (links_break)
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

// What one applied JAR did, as the jar counts it: its changes set or
// replaced, removed, changing nothing, and dropped (a jar refusing
// cookies, a set already past its expiry with nothing to remove, no
// memory).
typedef struct {
    uint32_t set, removed, same, dropped;
} links_jar_applied_t;

// THE WINDOW'S COOKIE JAR, as the links tell it and apply what they are
// told (WINDOW_OPEN.md § 8; libway's way_jar_watch and its neighbours,
// which these stand for so this file needs no libway header). Every call
// but `changes` is made on the page's thread, and none with a link's lock
// held.
typedef struct {
    // A link exists: start stamping changes. False when the window's
    // cookies are off or on no memory: the links then tell nothing, and
    // the next link asks again.
    bool (*watch)(void *opaque);
    // No link is told any more.
    void (*unwatch)(void *opaque);
    // The latest stamp, read without a lock.
    uint64_t (*tells)(void *opaque);
    // The changes stamped after `after`, those that came from link `skip`
    // left out, into `out`, at most `cap` bytes; `*through` is the stamp
    // they cover through (at `after` when nothing could be told).
    size_t (*tell)(void *opaque, uint64_t after, uint8_t skip, uint8_t *out, size_t cap, uint64_t *through);
    // How many changes the bytes hold, or -1 when they break the format. It
    // reads only its arguments: the reader thread checks each JAR with it.
    int32_t (*changes)(const uint8_t *bytes, size_t length);
    // A JAR's changes, from link `from` (slot + 1). False for bytes that
    // break the format, with nothing changed.
    bool (*apply)(void *opaque, const uint8_t *bytes, size_t length, uint8_t from, links_jar_applied_t *counts);
    // Every link still told has heard through `oldest`.
    void (*told)(void *opaque, uint64_t oldest);
} links_jar_t;

// A port's message on a lane, as the page hands it over (libdom's
// os64_dom_port_record_t, which this stands for so this file needs no
// libdom header): the pack is the link's once the call that carries it
// answers LINKS_OK.
typedef struct {
    uint32_t lane;
    uint8_t *pack;
    size_t pack_length;
} links_port_record_t;

// What a PORT came to, as the page answers it (links_env_t's `port`).
typedef enum {
    LINKS_PORT_HEARD,      // a runtime held its lane: queued, relayed, or dropped by the lane's rules
    LINKS_PORT_NO_LANE,    // no runtime of the window held its lane
    LINKS_PORT_FULL,       // relayed onto a link that had no room: dropped
    LINKS_PORT_BROKEN,     // its pack broke a lane's rule: the link breaks (LINKS_RULE_LANE)
    LINKS_PORT_LOST,       // a lane it opened could not be closed back for want of memory: the link breaks (LINKS_RULE_NO_MEMORY)
    LINKS_PORT_LATER,      // not now: it stays at the head, asked again LINKS_LATER_MS later
} links_port_taken_t;

// What the page gives the links. Every call but `ring`, `number` and
// `pack_free` is made on the page's thread.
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
    // The next number of the page's queued tasks (os64_dom_task_number),
    // which each record takes as its reader hands it over: any thread.
    uint64_t (*number)(void);
    // A pack a POST took, freed from the writer's thread or the page's.
    void (*pack_free)(uint8_t *pack);
    // The records that act, from links_turn. `context` is what the link was
    // filed under at its open (NULL for the window, and for the parent link).
    void (*navigate)(void *opaque, links_token_t link, const void *context, const owl_navigate_t *navigate);
    void (*focus)(void *opaque);
    // CLOSE, at an opened window. The window leaves, calling links_leave:
    // the parent link ends once its writer has written what was queued.
    void (*leave)(void *opaque);
    // A PORT the other window sent, from links_turn in its order among the
    // link's records: queued at its port, not run (a port's message is a
    // task of the page's queue), so the turn applies what follows it
    // without waiting for a task. NULL: no runtime holds a lane.
    links_port_taken_t (*port)(void *opaque, links_token_t link, const owl_port_t *port);
    // A PORT_CLOSE the other window sent, likewise: true when a runtime of
    // this window held the lane. NULL: none does.
    bool (*port_closed)(void *opaque, links_token_t link, uint32_t lane);
    // The link delivers nothing more (closed, severed, orphaned, broken):
    // once a link, from the links_turn that first finds it so. The lanes
    // on it end there, unsaid. NULL: nothing to tell.
    void (*ended)(void *opaque, links_token_t link);
    // Deadlines in milliseconds; 0 takes LINKS_HELLO_MS and LINKS_CLOSE_MS.
    uint32_t hello_ms, close_ms;
    // The jar; NULL for a window whose links carry no cookies.
    const links_jar_t *jar;
} links_env_t;

typedef struct links links_t;

// ── The opener ───────────────────────────────────────────────────────────

// A table of links, made at the first open; NULL when out of memory.
links_t *links_make(const links_env_t *env);

// The window's `popups` setting (WINDOW_OPEN.md § 4).
typedef enum {
    LINKS_POPUPS_OFF,    // every open refused (yonder follows a link or form aimed at a new window in place)
    LINKS_POPUPS_ALLOW,  // opened, but a top document not yet used is asked about
    LINKS_POPUPS_ASK,    // each window asked about, but for the person's own press
} links_popups_t;

// What a form's POST sends with its navigation, borrowed for the call: a
// NULL one is a GET. `type` within OWL_CONTENT_TYPE_MAX and `body` within
// OWL_BODY_MAX, or the navigation is refused as one that does not fit.
typedef struct {
    const char *type;      // its Content-Type
    const uint8_t *body;   // `body_length` bytes
    size_t body_length;
    bool downgrade;        // the form's document came encrypted and its address is not
} links_sent_t;

typedef struct {
    const void *context;    // what the link is filed under and never read through: NULL for the window,
                            // a frame's context, or what stands for a frame that has none
    const void *cluster;   // what retires a frame-filed link
    links_popups_t popups;
    const char *address;    // absolute, "" for about:blank
    const links_sent_t *sent;  // a form's POST to `address`, NULL for a GET
    const char *name;       // `name_length` bytes, none for _blank
    size_t name_length;
    bool own_only;          // the name finds a window this context opened and no other: its sandbox may
                            // navigate no other, or a script is to hold the link
    int32_t width, height;  // -1: not asked
    bool popup, noopener, noreferrer;
    uint8_t cookies;        // below OWL_COOKIE_MODES
    // The asking document: its address and origin now, and the snapshot a
    // script's own navigation takes (`from`: the address its Referer is made
    // of, "" for none; `from_policy`, the referrer policy the load goes
    // under, as NAVIGATE carries it: owl.h).
    const char *document_address, *document_origin;
    const char *from;
    uint8_t from_policy;
    // `activation`: the asking document's transient activation (a press in
    // the last moments). `pressed`: the person's own press of a link or a
    // form, never asked about. `touched`: the top document has been used
    // (sticky activation). `said_no`: the person answered No to a window
    // this top document asked for. `question_up`: a question is on the
    // window's bar, or owed to it.
    bool activation, pressed, touched, said_no, question_up;
    // The policy the new window's first, blank document starts from, as
    // the start's NAVIGATE carries it (owl.h): 0 for none, else 1 to
    // OWL_OPENER_POLICIES.
    uint8_t opener_policy;
} links_open_ask_t;

typedef enum {
    LINKS_OPENED,          // a new link in ASKING: `*token`
    LINKS_FOUND,           // an open child link of that name: `*token`
    LINKS_UNLINKED,        // a window started with no link (noopener)
    LINKS_REFUSED,         // the counters say why
    LINKS_ASKED,           // a new link in ASKING held for the person's answer: `*token`
    LINKS_ASKED_UNLINKED,  // a window with no link held for the answer: `*token` names the
                           // question, and is never given to a page
} links_open_answer_t;

// Admission (WINDOW_OPEN.md § 4), in this order: a javascript: address is
// refused; a name an open child holds is FOUND, and refused where its link
// cannot be sent the address; `off` refuses; past the
// limit, or a name too long, refuses; a person's own press starts; a top
// document the person said No to is refused without transient activation;
// then an ask under `ask`, or under `allow` from an untouched top
// document, is ASKED, or refused while another question is up; anything
// else starts.
links_open_answer_t links_open(links_t *t, const links_open_ask_t *ask, links_token_t *token);
// Whether links_open would find a window by the ask's name: one still open,
// opened linked by that name for a document of the asker's origin, and,
// where that origin is opaque or the ask is `own_only`, by the same
// context. Reads those four of the ask, and changes nothing.
bool links_named(const links_t *t, const links_open_ask_t *ask);

typedef enum {
    LINKS_SAY_NO,        // the person's No: nothing starts
    LINKS_SAY_YES,       // the person's Yes
    LINKS_SAY_WITHDRAW,  // the question went without an answer (counted as withdrawn)
} links_say_t;

typedef enum {
    LINKS_ANSWER_NONE,      // no question is held under that token
    LINKS_ANSWER_CLOSED,    // No or withdrawn: the slot is free, nothing started
    LINKS_ANSWER_STARTING,  // Yes to a linked window: it starts at the next links_turn
    LINKS_ANSWER_STARTED,   // Yes to an unlinked window: started now
    LINKS_ANSWER_FAILED,    // Yes to an unlinked window whose spawn failed (counted)
} links_answer_kind_t;

// The answer to the question `token` names (LINKS_ASKED or
// LINKS_ASKED_UNLINKED).
links_answer_kind_t links_answer(links_t *t, links_token_t token, links_say_t say);
// True while `token` names a question still waiting for its answer: false
// once the slot has gone (closed, its context ended, the window leaving).
bool links_asking(const links_t *t, links_token_t token);

// ── The opened window ────────────────────────────────────────────────────

// The records an opener wrote before this process ran, read from `in`
// without waiting. `ok` false names why this is an ordinary window, and
// `other_version` says when the why is a HELLO of another OWL_VERSION:
// another build of yonder opened this window. It is
// about 80 KiB: the caller gives it static storage, never a stack frame,
// since a thread's stack is not sized for it.
typedef struct {
    bool ok;
    bool other_version;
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
    // The record being read. NAVIGATE is the last, so its type and body
    // are left here and not copied.
    uint8_t payload[OWL_NAVIGATE_MAX];
} links_start_t;

void links_start_read(int32_t in, links_start_t *start);

// The table of an opened window whose start was `ok` and linked (no
// noopener bit): the parent link in slot 0 on `in`, `out` and the copy of
// its outgoing pipe, OPEN with the start's STATE as its mirror, its first
// record a HELLO back. NULL, with the ends closed, for a start that is not
// `ok` or is unlinked (an unlinked window makes its table with links_make),
// when out of memory, or when a thread or bell could not be made. A start
// of `other_version` is answered with this build's HELLO before the ends
// close, so an opener of another version can say why the link broke.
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
// THE JAR'S CHANGES GO AHEAD (WINDOW_OPEN.md § WO.4b, as built). A link is
// told what the jar has changed since its cursor at the turn, at most once
// in LINKS_TELL_MS, and at once ahead of a POST, a NAVIGATE and each
// record that ends a side's writing, so a message is never read before
// the cookies set ahead of it. A JAR is held to the bound as a POST is:
// when one does not fit, the cursor stays after the last JAR queued, and
// the POST or NAVIGATE behind it answers FULL. The JAR ahead of a record
// that ends a side's writing is queued whatever the queue holds, as that
// record is. When the opener tells the link its jar, HELLO says a tell
// follows the start, whether or not the jar has anything stamped yet: a
// cookie set after the open and before the tell is written is in it. That
// tell is the first the link writes after the start's records, from stamp
// 0, and the JAR that completes it is marked OWL_JAR_END (an empty one if
// nothing was left to tell). A JAR's changes are checked whole as the
// reader takes it, and a JAR that breaks the jar's format breaks the link.
// A JAR is applied when the turn reaches it, ahead of any MESSAGE behind it.
//
// A message: the pack is the link's once this answers LINKS_OK, and so is
// each of `follow`'s, a PORT queued behind it (the messages waiting on a
// port the message carries, WINDOW_OPEN.md § WO.6, as built): the whole
// is held to the bound together, and taken or refused whole.
links_answer_t links_post(links_t *t, links_token_t link, const char *origin, const char *target, uint8_t *pack,
                          size_t pack_length, const links_port_record_t *follow, size_t follow_count);
// A lane for a port to cross on (WINDOW_OPEN.md § WO.6, as built): never
// 0, never given twice on one link, its low bit this side's role
// (OWL_ROLE_*). The counter is the link's, so a page's navigation, which
// retires its runtime and not the link, never repeats one. A window not
// yet started has none to give: answers LINKS_IS_CLOSED, `*lane` 0.
links_answer_t links_lane(links_t *t, links_token_t link, uint32_t *lane);
// A port's message on `lane`, and `follow` behind it, as links_post takes
// its pack and its follow.
links_answer_t links_port_post(links_t *t, links_token_t link, uint32_t lane, uint8_t *pack, size_t pack_length,
                               const links_port_record_t *follow, size_t follow_count);
// `lane` ended at this side. Held to no bound, as the record that ends a
// side's writing is not: a lane left open holds the other window's port
// until its document goes. FULL only when no node could be had.
links_answer_t links_port_close(links_t *t, links_token_t link, uint32_t lane);
// The page found a record of `link` against a rule only it can check (a
// lane: LINKS_RULE_LANE): the link breaks as it would at a reader's rule,
// delivering nothing from now on.
void links_break(links_t *t, links_token_t link, uint32_t rule);
// CLOSE, asked at `now_us` (os64_micros' clock, the page's own reading for
// the pass): a child whose end-of-file has not reached the page the env's
// close_ms later is killed at the first links_turn at or past that
// deadline (links_wake_us).
links_answer_t links_close(links_t *t, links_token_t link, uint64_t now_us);
links_answer_t links_focus(links_t *t, links_token_t link);
// `from`, `from_policy`: links_open_ask_t's. `sent`: a form's POST, copied
// into the record; NULL for a GET. For a window not started yet this is its
// first navigation, in place of the one asked before it, that one's body and
// all.
links_answer_t links_navigate(links_t *t, links_token_t link, const char *address, bool replace, const char *from,
                              uint8_t from_policy, const char *initiator, bool activation, const links_sent_t *sent);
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
// The top-level document's opener policy switched (way_coop_switch): every
// link of the window still delivering, its parent link too, is told the
// jar's changes and severed (OWL_SEVER_POLICY), a link closing at this
// side's CLOSE among them (it was told at its CLOSE, and writes no SEVER).
// Answers how many were, and counts them (`severed_by_policy`).
uint32_t links_policy_sever(links_t *t);

// Every link the jar is told over hears what it has not, whatever the pace
// says: the face calls it before it writes the cookie file, after the
// turn has applied what the links brought (jar.h § THE ORDER AROUND A
// SAVE). A link with no room is passed over, and counted all the same:
// answers how many links the jar is told over.
uint32_t links_tell_all(links_t *t);

// THE OPENED WINDOW'S FIRST LOAD WAITS for the opener's first tell when
// HELLO says one follows, and never longer than LINKS_JAR_MS from the
// start: the window runs its turn meanwhile and only that load waits. The
// wait ends at the parent link's JAR marked OWL_JAR_END, at the link's end,
// or at the deadline, each answered once and counted (links_counts_t). A
// NAVIGATE from the parent link applied while it waits (window.open(url)
// and then w.location) supersedes the held load, which never began, as a
// later navigation cancels an earlier one: the answer says not to make it,
// and it wins over an END applied in the same turn. So does a navigation
// the window begins itself while it waits (an address typed, a favourite),
// told by links_hold_supersede.
typedef enum {
    LINKS_HOLD_NONE,       // nothing waits: never held, or the end already answered
    LINKS_HOLD_WAITING,    // the first load waits
    LINKS_HOLD_END,        // ends now: the opener's first tell is in the jar
    LINKS_HOLD_ENDED,      // ends now: the parent link ended first
    LINKS_HOLD_LATE,       // ends now: LINKS_JAR_MS passed first
    LINKS_HOLD_SUPERSEDED, // ends now, the load not made: another navigation came first
} links_hold_t;
links_hold_t links_hold(links_t *t, uint64_t now_us);
// A top-level navigation begins in the window: while the first load waits,
// it is superseded. Nothing once the hold has been answered.
void links_hold_supersede(links_t *t);

// ── The page's turn ──────────────────────────────────────────────────────

// Starts what is asked, takes what the threads handed over, applies the
// records ahead of each link's first MESSAGE (a PORT through the env's
// `port`, which may hold it for a later turn), ends links that ended and
// tells each once (`ended`), kills a closing child past its deadline at
// `now_us` (the page's reading of os64_micros for the pass) and joins
// threads that are done.
void links_turn(links_t *t, uint64_t now_us);
// The earliest deadline a links_turn must meet, on os64_micros' clock: a
// closing child's, a link's next tell when the jar has changed since its
// last, a PORT the page answered LATER, or the first load's hold.
// UINT64_MAX for none; the page sleeps no longer.
uint64_t links_wake_us(const links_t *t);

// The MESSAGE at the head of a slot's records, if one is there.
typedef struct {
    links_token_t link;
    const void *context;
    uint64_t queued_us;    // when its reader took it
    uint64_t number;       // and its place then among the page's queued tasks (env.number)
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
    bool question;           // held for the person's answer
    bool unlinked;           // a window with no link, held while asked
    const void *context;
    const char *origin;      // the mirror's
    uint64_t out_records, out_bytes, in_records, in_bytes, full;
    uint64_t arrivals[LINKS_ARRIVALS];
    // The jar's changes and the JARs carrying them, told and heard; of the
    // heard, the changes that changed nothing and those dropped, and the
    // JARs refused as breaking the format. Counts only: never a cookie.
    uint64_t jar_told_changes, jar_told_records, jar_heard_changes, jar_heard_records;
    uint64_t jar_same, jar_dropped, jar_refused;
    // Lanes this side gave; PORT_CLOSEs told and heard; PORTs queued and
    // taken; PORTs and PORT_CLOSEs for a lane no runtime held; relays
    // dropped at FULL; PORTs the page answered LATER, each time.
    uint64_t lanes_opened, lanes_closed, port_out, port_in, port_no_lane, port_full, port_later;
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
    // `refused_full`: a window found by its name whose link could take no
    // more (its room full, or no memory), so the address was not sent.
    uint64_t refused_popups, refused_limit, refused_name, refused_javascript, refused_memory, refused_full;
    // Questions: asked, answered, gone unanswered (closed, their context
    // ended, the window left, the bar taken), and asks refused while one
    // was up or by a top document the person said No to.
    uint64_t asked, answered_yes, answered_no, withdrawn, refused_busy, refused_after_no;
    uint64_t spawn_failed;
    uint64_t severed_by_policy;  // links links_policy_sever severed
    // How the first load's hold ended (links_hold).
    uint64_t hold_end, hold_ended, hold_late, hold_superseded;
    // Links broken by a HELLO of another OWL_VERSION: another build of
    // yonder at the other end.
    uint64_t other_version;
    uint32_t live;           // processes not yet reaped
} links_counts_t;

void links_counts(const links_t *t, links_counts_t *out);

// Frees a table whose threads have all been joined (the host suite's). A
// jar it watches is unwatched, so the jar must still be there.
void links_free(links_t *t);

#endif
