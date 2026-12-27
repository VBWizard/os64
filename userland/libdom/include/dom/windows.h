#ifndef OS64_DOM_WINDOWS_H
#define OS64_DOM_WINDOWS_H

#include <dom/dom.h>
#include <dom/frames.h>
#include <way/origin.h>

#pragma GCC visibility push(default)

/* WINDOWS A SCRIPT OPENS (WINDOW_OPEN.md; § WO.2, as built, is this
 * header's record). `window.open` asks the host for a window; the window
 * is another program, so what a page holds of it is a HANDLE: a "Window"
 * with the cross-origin shape whatever the two origins are, through which
 * the page reads `closed` and `location`, and calls `close`, `focus` and
 * `postMessage`. libdom keeps no state of a link: the host names each with
 * a token, and libdom asks the host about it when a page reads.
 *
 * THREADS. libdom calls the provider on the page's thread, from inside a
 * member a script called, a frames.h call that ends a frame context, or a
 * host call below that tells a lane's records (a settle, a relay, a
 * runtime retiring), under a provider loan: a provider must not call into libdom or enter the
 * engine (a call it makes refuses). `named` is the exception: it is under
 * no loan, and may admit frames as the frame hook may. The
 * host's calls into libdom below are made from its page loop with the
 * engine idle, as os64_dom_message_fire is, and refuse inside a task or a
 * provider loan. */

/* A link as the host names it: opaque to libdom, never 0. The host packs a
 * slot and its generation in it (WINDOW_OPEN.md § 6), so a token kept past
 * its link names nothing whatever now holds the slot. */
typedef uint64_t os64_dom_link_t;
#define OS64_DOM_NO_LINK ((os64_dom_link_t)0)

/* What `window.open` asked for beyond the address and the name. */
typedef struct {
    int32_t width, height;     /* "width"/"innerwidth", "height"/"innerheight"; -1 not asked */
    bool popup;                /* HTML's "check if a popup window is requested" */
    bool noopener, noreferrer; /* noreferrer has already set noopener */
} os64_dom_window_features_t;

/* The mirror of a link, as the host holds it now. */
typedef struct {
    bool closed;               /* the link is not live (closed, severed, orphaned, a stale token) */
    uint64_t serial;           /* moves whenever `address` or `origin` changes */
    const char *address;       /* borrowed until the call returns; "" when closed */
    way_origin_t origin;       /* that document's origin. A new window's initial about:blank has
                                * its creator's, which may be an opaque one of the reader's own
                                * cluster; any other opaque origin has id 0, the same as nothing */
} os64_dom_window_state_t;

typedef enum {
    OS64_DOM_LINK_POST,        /* a message: origin, target_origin, pack, and `follow` */
    OS64_DOM_LINK_CLOSE,       /* w.close() on a child link */
    OS64_DOM_LINK_FOCUS,       /* w.focus() */
    OS64_DOM_LINK_NAVIGATE,    /* w.location = ..., href, replace(), assign() */
    OS64_DOM_LINK_DISOWN,      /* window.opener = null in the opened window */
    OS64_DOM_LINK_LANE,        /* a new lane for a port to cross on: `*new_lane` */
    OS64_DOM_LINK_PORT_POST,   /* a port's message on `lane`: pack, and `follow` */
    OS64_DOM_LINK_PORT_CLOSE,  /* `lane` ended at this side */
} os64_dom_link_verb_t;

/* A MESSAGEPORT CROSSES A LINK ON A LANE (WINDOW_OPEN.md § WO.6, as built).
 * A lane is a number the HOST gives, unique on its link for the link's
 * life and never 0, whose low bit is the role of the side that asked for
 * it (0 the opener, 1 the opened window; on a worker's link, dom/workers.h,
 * 0 the owner, 1 the worker), so the two sides never give the same one. A
 * pack names the lane of each port it carries in its transfer slot; from
 * then on what either end of the pair posts goes on that lane
 * (PORT_POST), and the end that is closed, given up or whose document goes
 * says so once (PORT_CLOSE). A port's message waiting for it when it
 * crosses goes behind the record that names its lane, in the same ask:
 * `follow`, each a PORT_POST of its own. */
typedef struct {
    uint32_t lane;
    uint8_t *pack;
    size_t pack_length;
} os64_dom_port_record_t;

typedef struct {
    os64_dom_link_verb_t verb;
    /* NAVIGATE and CLOSE: the document asking (the incumbent), whose
     * initiator the host snapshots now for a NAVIGATE and whose sandbox it
     * holds either verb to. Borrowed. */
    os64_dom_t *source;
    /* POST: both serialized, borrowed. The pack's ownership passes to the
     * host when the answer is OK and stays libdom's otherwise; so does
     * each of `follow`'s, which the host queues behind the pack, the whole
     * ask held to the link's bound together: all of it is taken, or none. */
    const char *origin, *target_origin;
    uint8_t *pack;
    size_t pack_length;
    const os64_dom_port_record_t *follow;
    size_t follow_count;
    /* NAVIGATE: absolute, resolved against the entry document. Borrowed. */
    const char *address;
    bool replace;
    /* PORT_POST, PORT_CLOSE: the lane. LANE: where the host writes the new
     * one, left 0 when it gives none (the link is not live, or has given
     * every lane it has). */
    uint32_t lane;
    uint32_t *new_lane;
} os64_dom_link_ask_t;

typedef enum {
    OS64_DOM_LINK_OK,
    OS64_DOM_LINK_CLOSED,      /* the link is not live: nothing done */
    OS64_DOM_LINK_FULL,        /* POST, PORT_POST: the link's send queue would overflow; PORT_CLOSE: no
                                * memory to queue it, so it is asked again later */
    OS64_DOM_LINK_REFUSED,     /* NAVIGATE, CLOSE: the source may not move or end that window (its
                                * sandbox): nothing done, and a NAVIGATE throws SecurityError */
} os64_dom_link_answer_t;

typedef struct {
    void *opaque;
    /* window.open for a new window or for a name `named` answered no context
     * for. The host finds an open child link named `name` that a document of
     * `source`'s origin opened, one of `context`'s own where that origin is
     * opaque or `source`'s sandbox lets it navigate no other, and otherwise
     * admits, asks or refuses. It takes `source`'s initiator
     * snapshot inside this call, which is the moment the script called.
     * `context` is the frame's context that files the link, NULL for the
     * window's own (top-level) links. `address` is absolute, or "" for
     * about:blank; `name` is `name_length` bytes, none for _blank. Answers
     * the link, or OS64_DOM_NO_LINK for a refusal AND for a window started
     * unlinked (noopener): the host's record tells the two apart. */
    os64_dom_link_t (*open)(void *opaque, os64_dom_t *source, os64_dom_context_t *context,
                            const char *address, const char *name, size_t name_length,
                            const os64_dom_window_features_t *features);
    os64_dom_link_answer_t (*link)(void *opaque, os64_dom_link_t link, const os64_dom_link_ask_t *ask);
    /* The mirror now. A read of the host's table: no allocation, no lock,
     * no clock, no system call, since a page may poll it on a timer. */
    void (*state)(void *opaque, os64_dom_link_t link, os64_dom_window_state_t *out);
    /* A frame context that asked for a window has ended (its element left
     * the page, or the page above it navigated): once per such context,
     * whatever `open` answered it, and for one the host marked
     * (os64_dom_context_asked_window). The host severs the links filed under
     * it, and ends whatever it holds for a window asked unlinked. Never for
     * a root context. */
    void (*context_ended)(void *opaque, os64_dom_context_t *context);
    /* window.close() in a window the host said a script opened, asked by
     * `source` (the incumbent: the window's own document, or a frame's
     * under it). True when the window closes; false refuses (the source's
     * sandbox), and the window's `closed` stays false. */
    bool (*close_self)(void *opaque, os64_dom_t *source);
    /* THE NAME A SCRIPT GAVE window.open in `asker`'s window, no keyword
     * and `length` bytes (they may hold NULs): the context of the asker's
     * own window tree that has it and that the asker may navigate, or NULL
     * for none, when `open` is asked. The host's to find, since a frame no
     * script has touched has no context: one found is given its context
     * here. Script is on the stack, as at the frame hook (frames.h), and no
     * provider loan is, so the host may admit a frame. */
    os64_dom_context_t *(*named)(void *opaque, os64_dom_t *asker, const char *name, size_t length);
} os64_dom_windows_t;

/* The provider, copied; NULL takes it away. With no provider, or no
 * `open`, window.open still navigates the windows its keywords name and
 * answers null for a new window, asking nothing; with no `named`, a name
 * is a new window's. */
void os64_dom_set_windows(os64_dom_t *dom, const os64_dom_windows_t *windows);

/* At a top document's birth in a window the host started for a script,
 * BEFORE any author script runs, whatever became of the link: `parent`
 * the parent link (OS64_DOM_NO_LINK if none: noopener, orphaned), and the
 * flags. OS64_JS_BAD_ARGUMENT for a document that is not a top one, or
 * not delivering, and inside a task or a provider loan. */
#define OS64_DOM_OPENED_BY_SCRIPT 1u   /* window.close() may close it */
#define OS64_DOM_OPENED_POPUP     2u   /* the BarProps read visible false */
#define OS64_DOM_OPENED_DISOWNED  4u   /* `opener` reads null; the link still carries messages */
os64_js_status_t os64_dom_window_opened(os64_dom_t *top, os64_dom_link_t parent, uint32_t flags,
                                        os64_js_outcome_t *outcome);

/* THE WINDOW'S NAME (window.name). A binding in a context reads and writes
 * its context's name, which outlives the context's documents; a binding in
 * no cluster (a window with no frames) keeps the name itself, and one in a
 * cluster with no context yet has none. A document's name is all libdom
 * knows: carrying a top-level window's name to its next document, which
 * yonder gives a cluster of its own, and clearing it where a navigation
 * changes browsing context group, are the host's.
 * os64_dom_window_name: the bytes and their length (they may hold NULs),
 * borrowed until the next rename or the binding's end; NULL, length 0, for
 * a binding that holds no window's name (no context yet, a discarded one,
 * or not its context's active document).
 * os64_dom_window_name_set: the name as a host gives it, the store the
 * binding uses. BAD_ARGUMENT for a binding that holds no window's name, or
 * one no longer its context's delivering document; ADMISSION_REFUSED when
 * the budget (the cluster's, or a frameless binding's own) or the memory
 * cannot take it, the old name kept. */
const char *os64_dom_window_name(const os64_dom_t *dom, size_t *length);
os64_js_status_t os64_dom_window_name_set(os64_dom_t *dom, const char *name, size_t length);
/* The host opened, or asked the person for, a window for this frame context
 * itself: a link or a form the frame aimed at one, which reaches the host
 * past `open`. The context's end is then told by `context_ended`, as it is
 * for one `open` was called for. A root's context is told of nothing
 * (`open`'s NULL), and NULL does nothing. */
void os64_dom_context_asked_window(os64_dom_context_t *);

/* A message the host has taken off a link, run NOW as one task of `dom`,
 * the document now in the context the link belongs to (the host resolves
 * it: its page's binding for a window-filed link, os64_dom_context_active
 * for a frame-filed one). The bytes are borrowed for the call. */
typedef struct {
    const char *origin;          /* the sender's, serialized: event.origin */
    const char *target_origin;   /* "*" or a serialized origin */
    const uint8_t *pack;
    size_t pack_length;
    /* The low bit of every lane the sender gives: its role, 0 the opener,
     * 1 the opened window. */
    uint8_t introducer;
} os64_dom_window_message_t;

typedef enum {
    OS64_DOM_ARRIVAL_MESSAGE,     /* `message` fired */
    OS64_DOM_ARRIVAL_ERROR,       /* `messageerror` fired: `refusal` says why */
    OS64_DOM_ARRIVAL_MISMATCH,    /* the target origin is not the document's: dropped */
    OS64_DOM_ARRIVAL_UNHEARD,     /* nothing listens: dropped, the engine not entered */
    OS64_DOM_ARRIVAL_NO_DOCUMENT, /* `dom` NULL, not delivering, or with no provider */
    OS64_DOM_ARRIVAL_FAILED,      /* the task failed: `outcome` says how */
    OS64_DOM_ARRIVAL_REFUSED,     /* inside a task or a provider loan, or a field NULL: nothing done */
} os64_dom_arrival_t;

typedef struct {
    uint32_t rule;   /* the unpack rule broken (libdom's clone pack rules), 0 when the read threw */
    size_t at;       /* the offset of the field that broke it */
    /* The pack broke a lane's rule (a lane 0, of the wrong introducer, or
     * one already live on the link): the peer is not one to keep talking
     * to, and the host breaks the link. */
    bool lane;
    /* The pack was never unpacked (a drop before it, or a task that failed
     * first): no lane it names was opened here, and the host closes each
     * (os64_dom_pack_lanes) so the sender's ends do not wait for ever. */
    bool unread;
} os64_dom_arrival_refusal_t;

os64_dom_arrival_t os64_dom_window_message(os64_dom_t *dom, os64_dom_link_t link,
                                           const os64_dom_window_message_t *message,
                                           os64_dom_arrival_refusal_t *refusal,
                                           os64_js_outcome_t *outcome);

/* A pack the host took with OS64_DOM_LINK_OK, freed from any thread. */
void os64_dom_pack_free(uint8_t *pack);

/* THE LANES (WINDOW_OPEN.md § WO.6, as built; a worker's link's, WORKERS.md
 * § W3, as built). Each runtime keeps the lanes its documents' ports hold:
 * the cluster's, or a binding's of its own without one (a worker's),
 * reached through any of its bindings. Each lane is told to the host
 * through the provider of its link's kind: the windows provider's `link`,
 * or the workers provider's. The host's calls below are made from its page
 * loop with the engine idle, as the message calls are, and for a worker's
 * binding from the worker's loop on its thread; each answers nothing for a
 * binding that is NULL. */

/* At most this many lanes a link carries in one runtime: a post that would
 * open more refuses with DataCloneError, and a lane arriving past it is
 * closed and its port arrives with no partner. */
#define OS64_DOM_LANES_MAX 64u

typedef enum {
    OS64_DOM_PORT_DELIVERED,   /* queued for the port, or for where it is going */
    OS64_DOM_PORT_ERROR,       /* the bytes made no record: a messageerror is queued for the port */
    OS64_DOM_PORT_RELAYED,     /* passed on along the lane its port is paired with, on another link */
    OS64_DOM_PORT_DROPPED,     /* the lane closes here, its port's document is gone (and the port
                                * is not in flight to another), there was no memory, or a relay
                                * found its link full or the message carrying a port: nothing
                                * queued */
    OS64_DOM_PORT_NO_LANE,     /* no such lane in this runtime: the host asks the other, or counts it */
    OS64_DOM_PORT_BROKEN,      /* the pack broke a lane's rule: the host breaks the link */
    OS64_DOM_PORT_REFUSED,     /* inside a task or a provider loan, or a field NULL: nothing done */
} os64_dom_port_arrival_t;

/* A PORT_POST from `link` on `lane`, the pack borrowed for the call. A
 * message for a lane known here is unpacked now (a port it carries opens
 * its lane here) and queued at the port, which runs it as its own message
 * as the page's queue reaches it. `full` is set when a relay found its
 * link full. For REFUSED nothing was done, and the host asks again later.
 * For any other answer but DELIVERED and RELAYED no lane the pack names was
 * opened here, and once the host gives the record up it closes them
 * (os64_dom_pack_lanes); for BROKEN it breaks the link instead. */
os64_dom_port_arrival_t os64_dom_port_message(os64_dom_t *dom, os64_dom_link_t link, uint32_t lane,
                                              uint8_t introducer, const uint8_t *pack, size_t pack_length,
                                              bool *full, os64_js_outcome_t *outcome);
/* A PORT_CLOSE from `link`: the lane ends here, and nothing is said back.
 * False for a lane this runtime does not hold. */
bool os64_dom_port_closed(os64_dom_t *dom, os64_dom_link_t link, uint32_t lane);
/* The link delivers nothing more: every lane it carried in this runtime
 * ends, and nothing is said on it. */
void os64_dom_link_ended(os64_dom_t *dom, os64_dom_link_t link);
/* How many lanes this runtime owes the link a PORT_CLOSE for: their ends
 * were closed, given up or departed, which can happen in a collection,
 * where no host may be called. A read of one number. */
size_t os64_dom_lanes_owed(const os64_dom_t *dom);
/* The PORT_CLOSEs owed, asked now, each of the provider of its lane's
 * kind (a window's link's or a worker's). A lane whose close the host
 * answers FULL stays owed, and every one of a kind does while that kind's
 * provider cannot be entered (its document departed, its cluster
 * poisoned or recovering): the drain or a later settle tells them. */
void os64_dom_lanes_settle(os64_dom_t *dom);
/* How many lanes of `link` this runtime holds, for the host's record. */
size_t os64_dom_lanes_live(const os64_dom_t *dom, os64_dom_link_t link);

/* The lanes a pack introduces, read from its bytes alone (no runtime): each
 * given to `each` in transfer-list order. OS64_DOM_PACK_LANES_OK when the
 * transfer slots read whole; _BROKEN when they did not (the lanes before
 * the break were given); _RULE when a lane is 0 or does not carry
 * `introducer`, which breaks the link. */
typedef enum {
    OS64_DOM_PACK_LANES_OK,
    OS64_DOM_PACK_LANES_BROKEN,
    OS64_DOM_PACK_LANES_RULE,
} os64_dom_pack_lanes_t;
os64_dom_pack_lanes_t os64_dom_pack_lanes(const uint8_t *pack, size_t pack_length, uint8_t introducer,
                                          void (*each)(void *opaque, uint32_t lane), void *opaque);

#pragma GCC visibility pop

#endif
