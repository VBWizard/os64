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
 * member a script called or a frames.h call that ends a frame context,
 * under a provider loan: a provider must not call into libdom or enter the
 * engine (a call it makes refuses). The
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
    OS64_DOM_LINK_POST,        /* a message: origin, target_origin, pack */
    OS64_DOM_LINK_CLOSE,       /* w.close() on a child link */
    OS64_DOM_LINK_FOCUS,       /* w.focus() */
    OS64_DOM_LINK_NAVIGATE,    /* w.location = ..., href, replace(), assign() */
    OS64_DOM_LINK_DISOWN,      /* window.opener = null in the opened window */
} os64_dom_link_verb_t;

typedef struct {
    os64_dom_link_verb_t verb;
    /* NAVIGATE: the document whose initiator the host snapshots now (the
     * incumbent). Borrowed. */
    os64_dom_t *source;
    /* POST: both serialized, borrowed. The pack's ownership passes to the
     * host when the answer is OK and stays libdom's otherwise. */
    const char *origin, *target_origin;
    uint8_t *pack;
    size_t pack_length;
    /* NAVIGATE: absolute, resolved against the entry document. Borrowed. */
    const char *address;
    bool replace;
} os64_dom_link_ask_t;

typedef enum {
    OS64_DOM_LINK_OK,
    OS64_DOM_LINK_CLOSED,      /* the link is not live: nothing done */
    OS64_DOM_LINK_FULL,        /* POST: the link's send queue would overflow */
} os64_dom_link_answer_t;

typedef struct {
    void *opaque;
    /* window.open for a new window or for a name libdom did not find among
     * the window's own frames. The host finds an open child link of
     * `context` named `name` whose opener document's origin is `source`'s,
     * and otherwise admits, asks or refuses. It takes `source`'s initiator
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
     * whatever `open` answered it. The host severs the links filed under
     * it, and ends whatever it holds for a window asked unlinked. Never for
     * a root context. */
    void (*context_ended)(void *opaque, os64_dom_context_t *context);
    /* window.close() in a window the host said a script opened. */
    void (*close_self)(void *opaque);
} os64_dom_windows_t;

/* The provider, copied; NULL takes it away. With no provider, or no
 * `open`, window.open still navigates the window's own contexts and
 * answers null for a new window, asking nothing. */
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

/* A message the host has taken off a link, run NOW as one task of `dom`,
 * the document now in the context the link belongs to (the host resolves
 * it: its page's binding for a window-filed link, os64_dom_context_active
 * for a frame-filed one). The bytes are borrowed for the call. */
typedef struct {
    const char *origin;          /* the sender's, serialized: event.origin */
    const char *target_origin;   /* "*" or a serialized origin */
    const uint8_t *pack;
    size_t pack_length;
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
} os64_dom_arrival_refusal_t;

os64_dom_arrival_t os64_dom_window_message(os64_dom_t *dom, os64_dom_link_t link,
                                           const os64_dom_window_message_t *message,
                                           os64_dom_arrival_refusal_t *refusal,
                                           os64_js_outcome_t *outcome);

/* A pack the host took with OS64_DOM_LINK_OK, freed from any thread. */
void os64_dom_pack_free(uint8_t *pack);

#pragma GCC visibility pop

#endif
