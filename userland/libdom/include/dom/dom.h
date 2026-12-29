#ifndef OS64_DOM_H
#define OS64_DOM_H

#include <html/html.h>
#include <page/page.h>
#include <os64/js.h>
#include <os64/geometry_backend.h>
#include <os64/url.h>
#include <way/origin.h>
#include <dom/text_style.h>
#include <dom/web_audio.h>

typedef struct os64_dom os64_dom_t;

#define OS64_DOM_DEFAULT_MAX_BYTES ((size_t)8 * 1024 * 1024)
/* Four times libjs's default script heap (os64_js_default_limits, 64 MiB):
 * eight 25 MiB downloads at once, with room to keep what they made
 * (XHR_BYTES.md § 4). */
#define OS64_DOM_DEFAULT_MAX_BODY_BYTES ((size_t)256 * 1024 * 1024)
/* The longest address a navigation ask carries: os64_url_absolute's. */
#define OS64_DOM_URL_MAX OS64_URL_REF_MAX
/* Live timers per page; one more throws QuotaExceededError. */
#define OS64_DOM_TIMERS_MAX 4096

/* The screen a page is told it is on (CSSOM View § The Screen interface),
 * in device pixels: the whole display, and what of it a window may take,
 * its size and where it begins on the display (Chrome's availLeft and
 * availTop). A page reads them in CSS pixels at its zoom. */
typedef struct {
    int32_t width, height, avail_width, avail_height;
    uint32_t color_depth;
    int32_t avail_left, avail_top;
} os64_dom_screen_t;

/* A page's navigation timing (Navigation Timing; performance.timing and the
 * `navigation` entry), as far as it has gone. The time origin is when the
 * navigation began: `origin_us` on the host's now_us clock and
 * `origin_epoch_us` on the wall clock, microseconds since the Unix epoch.
 * Each milestone is microseconds after the origin, OS64_DOM_TIMING_NOT_YET
 * until it has happened; `type` is how the navigation came about and
 * `redirects` Navigation Timing's redirectCount: the redirects it followed
 * when every one stayed on the origin, 0 when there were none or one did
 * not. */
#define OS64_DOM_TIMING_NOT_YET UINT64_MAX
typedef enum {
    OS64_DOM_TIMING_FETCH_START = 0,
    OS64_DOM_TIMING_RESPONSE_START,
    OS64_DOM_TIMING_RESPONSE_END,
    OS64_DOM_TIMING_DOM_LOADING,
    OS64_DOM_TIMING_DOM_INTERACTIVE,
    OS64_DOM_TIMING_DOM_CONTENT_LOADED_START,
    OS64_DOM_TIMING_DOM_CONTENT_LOADED_END,
    OS64_DOM_TIMING_DOM_COMPLETE,
    OS64_DOM_TIMING_LOAD_START,
    OS64_DOM_TIMING_LOAD_END,
    /* The page before's `unload` event, for a page that may be told of it
     * (HTML's "unload a document"): not yet, for good, when that page had
     * no listener for it, was of another origin, or was left for a page
     * its redirects reached by another. */
    OS64_DOM_TIMING_UNLOAD_START,
    OS64_DOM_TIMING_UNLOAD_END,
    OS64_DOM_TIMING_COUNT
} os64_dom_milestone_t;
typedef enum {
    OS64_DOM_NAVIGATE = 0,       /* a link, an address, a form, a script's location = */
    OS64_DOM_NAVIGATE_RELOADED,  /* Reload, or location.reload() */
    OS64_DOM_NAVIGATE_TRAVERSED  /* back or forward through the history */
} os64_dom_navigation_type_t;
typedef struct {
    uint64_t origin_us;
    int64_t origin_epoch_us;
    uint64_t at[OS64_DOM_TIMING_COUNT];
    os64_dom_navigation_type_t type;
    uint32_t redirects;
} os64_dom_timing_t;

/* A document's readiness (HTML § Current document readiness), what
 * document.readyState reads. */
typedef enum {
    OS64_DOM_LOADING = 0,
    OS64_DOM_INTERACTIVE,
    OS64_DOM_COMPLETE
} os64_dom_readiness_t;

/* Last-Modified's absence (os64_dom_options_t.last_modified). */
#define OS64_DOM_NO_DATE INT64_MIN

/* What a script asked the host to do to a node, after its task. These reach
 * widgets and the model, which a script's task must not. FOCUS and BLUR
 * follow the binding's own focus (os64_dom_focused), which has already
 * moved: the host puts its keyboard focus where that now is. */
typedef enum {
    OS64_DOM_ACTIVATE_FOCUS = 1,
    OS64_DOM_ACTIVATE_BLUR,
    OS64_DOM_ACTIVATE_RESET,    /* a form whose reset event was not cancelled */
    /* A control whose constraint problem is reported to the person
     * (reportValidity, or a submission constraint validation stopped):
     * focus it and say os64_dom_report_message's sentence. */
    OS64_DOM_ACTIVATE_REPORT
} os64_dom_activation_t;

/* The host's answer to a script a verb connected (options.script_connected).
 * TAKEN: the host has it, to fetch, register, queue or refuse. RUN: a
 * classic script with no `src`, which the binding runs at once, inside the
 * verb (docs/design/pending/SCRIPT_INSIDE.md); RUN for any other script
 * runs nothing, and script_ran says so with BAD_ARGUMENT. */
typedef enum {
    OS64_DOM_SCRIPT_TAKEN = 0,
    OS64_DOM_SCRIPT_RUN
} os64_dom_script_answer_t;

/* How a script the binding ran inside a verb ended (options.script_ran):
 * OK; EXCEPTION, which the binding has reported as the window's error
 * event; or a sticky status (LIMIT, CANCELLED, HOST_FAILURE,
 * FAILED_RUNTIME), which ends the script that connected it as well; any
 * other status means the script did not run. `message` says what it threw,
 * or why it did not run, and is "" when it ran: borrowed for the call. */
typedef struct {
    os64_js_status_t status;
    const char *message;
} os64_dom_script_ran_t;

/* THE WINDOW'S DOCUMENT REOPENED (docs/design/pending/IFRAME.md § A
 * frame's document reopened): the host's half of open(), write() and
 * close() on a window's document once its own parse is not running a
 * script, which builds the document again in the same node, as HTML's
 * document open steps do. The binding asks; the host owns the parser and
 * the load.
 *
 * insertion: the question write() and open() ask first. POINT: a script
 * the document's parser stopped at, or one it wrote, is running, so a
 * write goes in at its insertion point (options.write) and open() answers
 * the document unchanged. NONE_IGNORED: none, and a script that holds
 * writes off is running (HTML's ignore-destructive-writes counter: a
 * script from a file, or a module, of this document), so a
 * write is ignored; open() takes it as NONE. NONE: none.
 *
 * prepare: open()'s first change, made before anything of the document
 * changes: the host makes the parse that builds it again (libhtml's
 * reopen parser, html.h § A REOPEN) and ends the load in hand, whatever
 * state it is in. OK, or a refusal that leaves everything as it was:
 * BAD_ARGUMENT for a document the host does not reopen (open() throws
 * InvalidStateError), another libhtml status for a limit (thrown as the
 * binding throws that status). NULL, or commit NULL: the document is
 * never reopened, so open() and a write that finds no insertion point
 * throw InvalidStateError before anything is readied (a write the
 * insertion answers NONE_IGNORED is still ignored).
 * commit: after the binding has erased the listeners and emptied the
 * document, its address `url` from now on (copied), or NULL when its own
 * script opened it: it keeps its address, its fallback base and what goes
 * with them. The host promotes
 * the parse, which is the document's from then on. `muted`: the frame
 * element is hearing a load the binding fires for this document's end, or
 * its birth load (frames.h § THE BORN BLANK'S LOAD) (HTML's iframe load in
 * progress), so the reopened document's loads must
 * never reach it (HTML's mute iframe load flag, which the host keeps until
 * the next document commits; the element names none of its ends). It
 * answers nothing:
 * an emptying that failed (no memory) is thrown by open() after it, and
 * a host whose promote libhtml refuses (an element left) lets the parse
 * go, so the document has none in hand and a later write opens again.
 *
 * append, resume and close: the parse made by prepare, its input text
 * appended (`length` bytes of UTF-8, borrowed for the call), going on
 * after a script the binding ran, and its input ended. Each answers
 * libhtml's status, BAD_ARGUMENT when no such parse is in hand (the
 * document was not reopened, or its parse is over), and what to do now
 * in `*out`: `inside`, a classic script with no `src` the parse wrote and
 * stopped at, which the binding runs inside the call (its connection
 * told through options.script_connected, which the host answers RUN for
 * it) and then calls resume; `end`, the end reached inside the call, and
 * what of it fires now (OS64_DOM_WRITTEN_*: the readiness moves to
 * interactive then complete in either case; DOMContentLoaded unless
 * deferred scripts hold it; the window's load, then `element`'s load in
 * the binding that owns it (NULL: no element hears one, as for a muted
 * document), unless something holds the load). What is
 * held is the host's to fire later, as the frame's tasks; a later
 * dispatch that would move the readiness where it already is moves
 * nothing (os64_dom_readiness_after). `window_loading` is the binding's,
 * set before the call: the call runs inside the window's own `load`
 * (dispatched by the binding's end or by the host), where an end fires no
 * load of its own, the window's or the element's (Chrome 159), so a load
 * the host holds must be owed as one nobody hears.
 *
 * Each is called on the owner thread inside the script's task, with
 * `host_opaque`, and must not enter JS. The table lives as long as the
 * binding. With none, the window's document is never reopened: open()
 * and write() find an insertion point by an empty write and throw
 * InvalidStateError without one, and close() does nothing. */
typedef enum {
    OS64_DOM_INSERTION_NONE = 0,
    OS64_DOM_INSERTION_POINT,
    OS64_DOM_INSERTION_NONE_IGNORED
} os64_dom_insertion_t;
/* Whether a frame's document is held by a secure context
 * (os64_dom_options_t's `holder`). */
typedef enum {
    OS64_DOM_HOLDER_NONE = 0,       /* no frame holds the document */
    OS64_DOM_HOLDER_SECURE,
    OS64_DOM_HOLDER_INSECURE
} os64_dom_holder_t;
enum {
    OS64_DOM_WRITTEN_ENDED = 1,
    OS64_DOM_WRITTEN_DOM_LOADED = 2,
    OS64_DOM_WRITTEN_LOAD = 4
};
typedef struct {
    const os64_html_node_t *inside;
    uint8_t end;
    const os64_html_node_t *element;
    bool window_loading;
} os64_dom_written_t;
typedef struct {
    os64_dom_insertion_t (*insertion)(void *opaque);
    int64_t (*prepare)(void *opaque);
    void (*commit)(void *opaque, const char *url, bool muted);
    int64_t (*append)(void *opaque, const char *utf8, size_t length, os64_dom_written_t *out);
    int64_t (*resume)(void *opaque, os64_dom_written_t *out);
    int64_t (*close)(void *opaque, os64_dom_written_t *out);
} os64_dom_reopen_t;

struct os64_dom_follow;
typedef struct {
    /* Covers binding-owned records, strings and live-query storage, including
     * staged allocations. Engine, document and control-state budgets remain
     * separately enforced by their owning libraries. Zero is a literal cap. */
    size_t max_bytes;
    /* The bytes the page keeps outside the engine's heap, in the process's
     * memory (XHR_BYTES.md): an XMLHttpRequest's body and the Blobs and
     * ArrayBuffers made over it, and the Blobs the page makes. A response
     * whose bytes would pass it fails as a network error and the page goes
     * on; a responseText read while LOADING, which joins what has come so
     * far, and a Blob the page makes throw QuotaExceededError instead, and
     * the response goes on arriving. Zero is a literal cap (an empty body
     * passes it). */
    size_t max_body_bytes;
    bool scripting;
    /* The Modern Web arc's surface (MODERN_WEB.md § The rules that keep the
     * other 99% safe): set, every row of modern.c's table installs its
     * globals at creation; clear, none of the names the table installs
     * exists on window, so a page's feature detection takes the path it
     * takes where they are missing. What goes is the table's names and
     * what its rows put on them (each prototype's `constructor` and
     * Symbol.toStringTag, Node's constants); the prototype chain's levels,
     * which the arc corrected (HTMLElement's prototype between Element's
     * and the HTML elements'), are the same either way. */
    bool modern;
    /* Shadow trees (docs/design/pending/SHADOW_DOM.md § 7), with `modern`:
     * set, Element's attachShadow, shadowRoot, slot and assignedSlot,
     * Text's assignedSlot, ShadowRoot and HTMLSlotElement on window,
     * getRootNode's `composed`, Event's `composed`, CSSStyleSheet's
     * constructor with replace and replaceSync, and adoptedStyleSheets on
     * the document and a shadow root exist (SHADOW_DOM.md § 12, D4b);
     * clear, none of them does, so a page that tests for one takes its
     * fallback. One
     * switch, because a page decides once from several names together.
     * Clear in the defaults. */
    bool shadow_trees;
    /* DOM Range (docs/design/pending/RANGE.md § 2), with `modern`: set,
     * AbstractRange, Range and StaticRange on window and the document's
     * createRange exist, and the page Selection is a model with the
     * Selection API's members (RANGE.md § 9); clear, none of them does and the
     * Selection is the fixed empty one (selection.c), so a page that tests
     * `typeof document.createRange` takes its fallback rather than meeting
     * a Range with members missing. One switch for the same reason as
     * shadow trees'. Clear in the defaults. */
    bool ranges;
    /* Media Source Extensions (docs/design/pending/MSE_DOM.md), with
     * `modern`: set, MediaSource, SourceBuffer, SourceBufferList and
     * VideoPlaybackQuality on window, createObjectURL taking a MediaSource,
     * and a video's getVideoPlaybackQuality exist; clear, none of them
     * does, so a page's feature test takes the fallback it takes in a
     * browser without MSE. Set it only for a host that installs a fed
     * source (dom/media.h, os64_dom_set_fed). Clear in the defaults. */
    bool media_source;
    /* The UTF-8 message is borrowed during this owner-thread call. The host
     * copies it if needed and must not enter JS or a nested event loop here. */
    void (*alert)(void *opaque, const char *utf8, size_t length);
    void *alert_opaque;
    /* The page's address, copied: location reads it, and relative
     * references resolve against it unless `base_url` is given. NULL reads
     * as about:blank and, with no `base_url`, resolves only absolute
     * references. */
    const char *url;
    /* HTML's fallback base URL when it is not `url`, copied: a document
     * that inherits its creator's base (an about:blank or about:srcdoc
     * frame's) resolves its relative references against this, before its
     * own `<base href>`, as the host computed it when the binding was
     * made; location and the document's URL still read `url`. NULL: `url`
     * is the fallback. */
    const char *base_url;
    /* The host's millisecond clock, for timers and timeStamp. NULL is a clock
     * that reads zero. */
    uint64_t (*now_ms)(void *opaque);
    /* Notices, each on the owner thread from inside a script's task. The
     * host records them and acts after the task; it must not enter JS here.
     * script_connected: a verb connected a script element of a kind that
     * runs (os64_dom_script_kind: classic, module or import map), or filled
     * a connected one (a child put into it, a `src` given it), that had not
     * started and has a `src` or text, which the binding has now marked
     * started (NULL: nothing is marked and nothing is told). HTML returns
     * before that mark for a script with neither, which waits unmarked to
     * be filled or connected again; so does one whose text the document's
     * policies refuse (TRUSTED_TYPES.md). The answer is RUN for a classic script
     * with no `src` the host wants run: the binding runs its text in the
     * realm of the document it was connected to, inside the verb, under the open
     * turn's budget, with document.currentScript set to it, and reports
     * what it throws as the window's error event at once.
     * script_ran: after each RUN, how the script ended, while the binding
     * still delivers (a host whose binding stopped delivering mid-run hears
     * nothing, and closes what it opened for the run when it ends). Runs
     * nest (a script run inside a verb can connect another), so the calls
     * pair as a stack: each script_ran is for the newest RUN not yet told.
     * NULL is a host that keeps no record of them.
     * activate: an ask that reaches widgets.
     * follow: a link followed or a form sent (os64_dom_follow_t, below),
     * offered as it happens, for the host to aim: true, and the host owns
     * the record's link, form and blob and what becomes of them; false, and
     * it is a navigation of the document's own window, which the binding
     * keeps for os64_dom_take_navigation when that window has no parent and
     * drops when it has one. NULL is a host that aims nothing.
     * All pass borrowed nodes; the host holds what it keeps. */
    os64_dom_script_answer_t (*script_connected)(void *opaque, const os64_html_node_t *script);
    void (*script_ran)(void *opaque, const os64_html_node_t *script, const os64_dom_script_ran_t *ran);
    void (*activate)(void *opaque, const os64_html_node_t *node, os64_dom_activation_t what);
    bool (*follow)(void *opaque, const struct os64_dom_follow *ask);
    /* document.write's text, `length` bytes of UTF-8 borrowed for the call,
     * for the host to hand to its parser (os64_html_parser_write): it answers
     * libhtml's status. OS64_HTML_BAD_ARGUMENT means there is no insertion
     * point, and the script gets InvalidStateError; anything else is not the
     * script's business. An empty write asks without writing (open(), for
     * a host with no `reopen`). NULL is a host with no parser: every write
     * is BAD_ARGUMENT.
     * reopen: the window's document reopened (os64_dom_reopen_t, above);
     * NULL for a host that never reopens it. */
    int64_t (*write)(void *opaque, const char *utf8, size_t length);
    const os64_dom_reopen_t *reopen;
    /* The host's microsecond clock, monotonic: performance.now() reads it
     * against the timing's origin. NULL reads now_ms's milliseconds. */
    uint64_t (*now_us)(void *opaque);
    /* The page's navigation timing as it stands, written into `out`, asked
     * as the binding is made (for the clock's origin) and whenever a script
     * reads it. It must not enter JS. NULL: the origin is the binding's
     * creation and no milestone has happened. */
    void (*timing)(void *opaque, os64_dom_timing_t *out);
    /* What `screen` reports, copied at creation. */
    os64_dom_screen_t screen;
    /* The machine's installed memory in bytes, which navigator.deviceMemory
     * approximates under the Chrome agent (chrome.c); 0, not known, answers
     * the least Chrome reports. */
    uint64_t memory;
    /* The page's zoom in thousandths, asked when devicePixelRatio is read:
     * a page zoomed to 125% is told 1.25, as Chrome tells it. NULL is
     * 1000. It must not enter JS. */
    uint32_t (*zoom)(void *opaque);
    /* A rule the binding keeps was found broken, `sentence` (static text)
     * naming it: an Attr's attribute left its element by a verb outside
     * the binding (attr.c's backstop), or a script answered RUN met no
     * open turn to run in, and did not run (window.c's run_inside). On the
     * owner thread; the host records it and must not enter JS. NULL: no
     * one is told, and the binding carries on as the sentence says. */
    void (*broken)(void *opaque, const char *sentence);
    /* What a script asked was not done, `sentence` (static text) saying so.
     * A limit of the page's cut short what it wrote into a document of its
     * own: the parse was refused, the write that met the refusal threw,
     * and what the parse had built stays (implementation.c, THE WRITER);
     * the binding of the document's arena tells it. Or window.open gave
     * code to a window of another origin, where it does not run and throws
     * nothing (window_open.inc); the asking document's binding tells it.
     * On the owner thread, inside a script's
     * task; the host records it and must not enter JS. NULL: no one is
     * told but by the throw. */
    void (*refused)(void *opaque, const char *sentence);
    /* The document's sandbox refused something it asked, `sentence`
     * (static text) naming the door: a form's submission, a modal dialog,
     * document.domain's setter, a script of its own. Told at most once per
     * door per document, so a sandboxed page that asks a thousand times
     * costs one line, and asking again after the first allocates and
     * formats nothing. On the owner thread; the host records it and must
     * not enter JS, and a call back into the binding from it is refused as
     * re-entrant (BUSY); a retired binding tells nothing. NULL: the refusal
     * is all anyone is told. */
    void (*sandbox_refused)(void *opaque, const char *sentence);
    /* Not NULL for a document that may not hear `unload` (its
     * Permissions-Policy does not allow it, under an agent that asks):
     * called at each `unload` listener and handler the page gives its
     * window, which is when Chrome 159 says so on its console. The host is
     * what dispatches the event, so the host is what does not. On the owner
     * thread, inside a script's task; it must not enter JS. */
    void (*unload_refused)(void *opaque);
    /* A failure of the task being run past the one its outcome carries: an
     * unhandled rejection (`message` begins "unhandled rejection: "), or
     * an error the binding caught and reported itself (a listener's), of a
     * task whose outcome already holds a failure, which the host records
     * as it records the outcome's, under `task`, the task's source name.
     * A task's first sixteen such rejections are told one by one, the rest as
     * one line as the task closes, `and <n> more unhandled rejections`:
     * a page can leave hundreds of thousands in one task, and what each
     * costs the host must not be its to size (report.c's
     * D_REJECTIONS_TOLD). On the owner thread, between a task's calls or
     * as it closes; it must not enter JS. NULL: only the outcome's
     * failure is known. `stack` is the failure's as an outcome's
     * stack_trace is, "" when it has none. */
    void (*failed)(void *opaque, const char *task, const char *message, const char *stack);
    /* crypto.getRandomValues' and randomUUID's randomness: `length` bytes
     * (never more than 65,536) written into `out` from the host's
     * cryptographically strong source, true when every one was. False is
     * a refusal the page is thrown as an OperationError; what the hook
     * wrote then is never handed to the page. On the owner thread, inside
     * a script's task; it must not enter JS. NULL refuses every ask. */
    bool (*entropy)(void *opaque, uint8_t *out, size_t length);
    /* P1-Da, the document's state (WINDOW_DOCUMENT.md § P1-Da). Each is
     * the window's document's; a document of its own answers what HTML
     * gives a document with no browsing context.
     * readiness: what the document's readiness is as the binding is made;
     * from then on the host moves it: the parse's end
     * (os64_dom_interactive), load's dispatch (os64_dom_readiness_after)
     * and an abort (os64_dom_abort).
     * A binding made during the parse
     * is LOADING, the zero value; one made after the page's load, COMPLETE.
     * referrer: document.referrer, the Referer the document's own request
     * carried (NULL or "" for none), copied.
     * last_modified: the response's Last-Modified, seconds since the Unix
     * epoch, OS64_DOM_NO_DATE when it said none (document.lastModified
     * then reads the time it is asked, as HTML says).
     * focus: the window's word on the focus, asked at every read of
     * hasFocus() and of an activeElement the binding's own focus does not
     * answer (os64_dom_focused, docs/design/pending/FOCUS.md): an element
     * in the window's document, or NULL, into *focused (borrowed for the
     * call; a frame's element when the focus is inside that frame),
     * answering whether the document has the system's focus. On the owner
     * thread, inside a script's task; it must not enter JS. NULL: neither
     * has the document.
     * commit: the focus is leaving `node` (`leaving`), and the answer is
     * whether the person changed its value since it took the focus, which
     * HTML's `change` is owed for (the host keeps the value it has now); or
     * the focus is taking `node`, and the host keeps the value it has. On
     * the owner thread, inside the focus's task; it must not enter JS.
     * NULL: no `change` is ever owed. */
    os64_dom_readiness_t readiness;
    const char *referrer;
    int64_t last_modified;
    bool (*focus)(void *opaque, const os64_html_node_t **focused);
    bool (*commit)(void *opaque, const os64_html_node_t *node, bool leaving);
    void *host_opaque;
    /* The page's blob URL store (BLOB_URLS.md), the host's, living as long
     * as the binding may name, take or revoke through it: while its scripts
     * run. A binding kept past that (for a tree that still stands) may
     * outlive the store, as it only releases the entries its objects hold,
     * and an entry outlives its store. NULL: URL.createObjectURL refuses,
     * as a page with no store has nowhere to name a Blob. */
    struct os64_dom_blob_store *blobs;
    /* The document's sandboxing flag set (way/sandbox.h; IFRAME.md
     * § Sandbox): 0, the default, is a document no sandbox touches. A set
     * bit is a thing it is refused, and what libdom refuses is the doors
     * IFRAME.md's as-built text lists. A frame's word may not lack a bit
     * its parent's has (os64_dom_context_create and its siblings refuse
     * one that does), and a word with WAY_SANDBOX_ORIGIN set is refused
     * with a tuple origin or none (BAD_ARGUMENT). A worker is made with 0. */
    uint32_t sandbox;
    /* The policies the document is born with (way/csp.h): its response's,
     * or the list it inherits (TRUSTED_TYPES.md § 5.3). BORROWED for the
     * call: the binding takes a hold of its own, and os64_dom_policies
     * answers what its document has from then on. NULL, the default, for
     * none. `policies_asked` says the window showed a document before this
     * one, never bound, whose list required Trusted Types: its default
     * policy is asked from the start, as a kept window's is. */
    struct way_csp_list *policies;
    bool policies_asked;
    /* The referrer policy it is born with: its response's word, or the one
     * it inherits; the default policy for 0 and for WAY_POLICY_UNSAID. What
     * it is from then on is os64_dom_referrer_policy's answer. */
    way_policy_t referrer_policy;
    /* The status a violation of a policy says the document came with: its
     * response's, or whatever else the host gives a document that had none;
     * 0, the default, for no status. */
    uint16_t response_status;
    /* For a frame's document: whether the document that holds the frame is
     * a secure context (os64_dom_secure_context). Said before the binding
     * is made, since what a secure context has is installed once; read for
     * an about: document of an opaque origin (a sandboxed srcdoc frame's),
     * whose own address and origin cannot say whose page it is in. NONE,
     * the default, is a document no frame holds, judged by its address,
     * which counts about:blank and about:srcdoc secure: a host that makes
     * a frame's binding says one of the other two. */
    os64_dom_holder_t holder;
} os64_dom_options_t;

static inline os64_dom_options_t os64_dom_default_options(void)
{
    const os64_dom_options_t options = {
        .max_bytes = OS64_DOM_DEFAULT_MAX_BYTES, .max_body_bytes = OS64_DOM_DEFAULT_MAX_BODY_BYTES,
        .scripting = true, .modern = true,
        .screen = {1024, 768, 1024, 768, 24}, .last_modified = OS64_DOM_NO_DATE
    };
    return options;
}

/* Which interface a host event is, with the Modern Web switch on: an
 * Event, a MouseEvent, a KeyboardEvent, a FocusEvent, an InputEvent (a
 * person's edit of a text control), a SubmitEvent, a PointerEvent or a
 * PageTransitionEvent (pageshow's and pagehide's, `persisted` false: no
 * page is kept to be shown again). With it off every one is
 * an Event, MOUSE and KEY carrying their fields as data properties. */
typedef enum {
    OS64_DOM_EVENT_PLAIN = 0,
    OS64_DOM_EVENT_MOUSE,
    OS64_DOM_EVENT_KEY,
    OS64_DOM_EVENT_FOCUS,
    OS64_DOM_EVENT_INPUT,
    OS64_DOM_EVENT_SUBMIT,
    OS64_DOM_EVENT_POINTER,
    OS64_DOM_EVENT_PAGE
} os64_dom_event_kind_t;

/* An event the host dispatches. Strings are borrowed for the call. Mouse
 * fields are read for MOUSE and POINTER, key fields for KEY. related is the other node:
 * mouseover's and mouseout's, a focus change's (the node losing focus for
 * focus, the one gaining it for blur), a submission's submitter; or NULL.
 * detail is UIEvent's: a mouse button's click count, 0 for any other
 * event. buttons is MouseEvent's: the buttons held, a bit each (1 the
 * primary). */
typedef struct {
    const char *type;
    bool bubbles, cancelable;
    os64_dom_event_kind_t kind;
    double client_x, client_y, screen_x, screen_y;
    int32_t button;
    int32_t detail;
    uint16_t buttons;
    const os64_html_node_t *related;
    const char *key;
    uint32_t key_code, char_code;
    bool shift, ctrl, alt, meta;
    // Optional CSS-page coordinates captured with the event, before callbacks.
    bool page_coordinates;
    double page_x, page_y;
    /* MOUSE and POINTER: a click no pointer placed (a key's), whose
     * offsetX and offsetY read 0, as Chrome's do. Its client, screen and
     * page coordinates are the host's to give: Chrome's are 0, 0 and the
     * view's scroll. */
    bool positionless;
    /* KEY: the key is held and this down is its repeat. */
    bool repeat;
    /* INPUT: the edit's inputType (Input Events § 4.1); NULL reads "". */
    const char *input_type;
    /* POINTER adds identity and pressure to the mouse coordinate record. */
    int32_t pointer_id;
    const char *pointer_type;
    bool is_primary;
    double pressure;
    /* When the occurrence the event signals happened, on the host's now_us
     * clock: a person's input when the host took it, a load event the
     * instant its milestone was marked. Its timeStamp is that instant on
     * the receiving document's timeline (DOM § 2.5). 0: made now. */
    uint64_t at_us;
} os64_dom_event_t;

typedef enum {
    OS64_DOM_NAVIGATE_NONE = 0,
    OS64_DOM_NAVIGATE_URL,       /* location.href =, assign(), hash = */
    OS64_DOM_NAVIGATE_REPLACE,   /* location.replace() */
    OS64_DOM_NAVIGATE_RELOAD,
    OS64_DOM_NAVIGATE_HISTORY,   /* history.back/forward/go: delta */
    OS64_DOM_NAVIGATE_FOLLOW,    /* an uncanceled link activation: link */
    OS64_DOM_NAVIGATE_SUBMIT     /* form.submit(), or a submission whose submit
                                  * event was not cancelled: form */
} os64_dom_navigation_kind_t;

/* A LINK FOLLOWED OR A FORM SENT (kind FOLLOW or SUBMIT), what it said read
 * whole where HTML reads it: once its click's, or its submission's,
 * listeners have run. Chrome 159 follows that whatever the page then does to
 * the element, or with it. `link` is a FOLLOW's and `form` a SUBMIT's, its
 * entry list encoded and its submitter's part in it; either is NULL when
 * there was no memory to read it, and then nothing is to be followed.
 * `blob` is the entry a blob: address named, taken with the read
 * (BLOB_URLS.md § 1.3), held; NULL for any other address.
 * `user_activated`: the default of a trusted native click, not a script's
 * request. */
typedef struct os64_dom_follow {
    os64_dom_navigation_kind_t kind;
    bool user_activated;
    os64_page_link_ask_t *link;
    os64_page_form_ask_t *form;
    struct os64_dom_blob *blob;
} os64_dom_follow_t;

/* The last script navigation request or native activation. `link`, `form`
 * and `blob` are os64_dom_follow_t's; no node of the page's is carried but
 * one, so a link or a form taken out and collected is still followed.
 * The taker owns all it is given: os64_page_link_ask_free,
 * os64_page_form_ask_free, os64_dom_blob_release. `node` is that one node,
 * the control `form->invalid` names, HELD (os64_html_release), or NULL.
 * `url` is the address assigned, and `blob` its entry when it is a blob:
 * one, taken inside the call as the standard parses it, so a page that
 * assigns and revokes on the next line still navigates; empty for a FOLLOW
 * and a SUBMIT. `from` is the document's address and `referrer_policy` what
 * the request goes under, both as they stood at the ask: the policy is the
 * document's, or no-referrer for open()'s `noreferrer`, and a FOLLOW's
 * `link` may name another, which outranks it. A SUBMIT goes from the
 * document as it stands when the form is sent on its way, which is after the
 * task that asked (Chrome 159). */
typedef struct {
    os64_dom_navigation_kind_t kind;
    const os64_html_node_t *node;
    int32_t delta;
    bool user_activated; /* os64_dom_follow_t's */
    char url[OS64_DOM_URL_MAX];
    os64_page_link_ask_t *link;
    os64_page_form_ask_t *form;
    struct os64_dom_blob *blob;
    char from[OS64_DOM_URL_MAX];
    way_policy_t referrer_policy;
} os64_dom_navigation_t;

typedef enum {
    OS64_DOM_SCRIPT_NONE = 0,   /* not a script element, or a type nothing runs */
    OS64_DOM_SCRIPT_CLASSIC,
    OS64_DOM_SCRIPT_MODULE,     /* the host runs it as a module (yonder's modules.c) */
    OS64_DOM_SCRIPT_IMPORTMAP   /* the host registers it (yonder's importmap.c) */
} os64_dom_script_kind_t;

/* What a geometry read will take from the snapshot, which the binding sets
 * before it calls the provider (`need`): BOXES, the offset and client
 * members and offset_parent, which no transform and no paint-only style
 * moves; REACH, the scroll members as well, which a transform's reach can
 * move; ALL, any member (the rectangles see through transforms); LAYER,
 * the BOXES members and the layer origin, the one member a provider fills
 * only when asked. A provider may make current only what the need reads,
 * or ignore it and make everything current. */
typedef enum {
    OS64_DOM_NEED_ALL = 0,
    OS64_DOM_NEED_BOXES,
    OS64_DOM_NEED_REACH,
    OS64_DOM_NEED_LAYER
} os64_dom_geometry_need_t;

/* Numeric snapshot in CSS pixels. Offset/client members are integer pixels;
 * rect members can be fractional after device-pixel layout is unzoomed.
 * offset_parent is borrowed from the provider's live document. */
typedef struct {
    os64_dom_geometry_need_t need;  /* in: what the read takes */
    double x, y, width, height;
    int32_t offset_left, offset_top, offset_width, offset_height;
    int32_t client_left, client_top, client_width, client_height;
    const os64_html_node_t *offset_parent;
    uint64_t layouts, elapsed_us;
    int32_t scroll_left, scroll_top;
    /* scrollWidth and scrollHeight (CSSOM View § 7): the element's scrolling
     * area, the page's for the element whose scroll is the view's (the
     * root in no-quirks mode, the body in quirks mode when it is not
     * potentially scrollable); 0 for an element with no box. scroll_left
     * and scroll_top read by the same rule. */
    int32_t scroll_width, scroll_height;
    /* Whether the element has a layout box (a border-box fragment) in the
     * provider's layout: what getClientRects answers an empty list without
     * (CSSOM View § 6.1), since a box can be empty and still be one. */
    bool boxed;
    /* The first box's own left and top border widths, which an inline has
     * too (client_left and client_top read 0 for one): a mouse event's
     * offsetX and offsetY are measured from the padding edge they make. */
    int32_t border_left, border_top;
    /* The first box's border edge where layout puts it, ignoring
     * transforms but moved by its containers' scrolls, against the view's
     * corner (the page position less the view's scroll; a fixed box's
     * place in the view): an img's x and y (CSSOM View § 9), as Chrome
     * answers them. */
    int32_t layout_x, layout_y;
    /* The layer origin, for NEED_LAYER alone (0 otherwise): the border
     * edge, in page coordinates (a fixed box's place in the view plus the
     * view's scroll), ignoring transforms but moved by its containers'
     * scrolls, of the element's first box if it is positioned, else of its
     * nearest positioned flat ancestor's, else the page origin. A mouse
     * event's layerX and layerY are its client position less it, as
     * Chrome measures them. */
    int32_t layer_x, layer_y;
} os64_dom_geometry_t;

typedef bool (*os64_dom_geometry_provider_t)(void *opaque,
    const os64_html_node_t *node, os64_dom_geometry_t *out);

typedef struct { uint64_t layouts, elapsed_us; } os64_dom_geometry_stats_t;

#pragma GCC visibility push(default)

/* Installs one document into a fresh, idle runtime before evaluation. All
 * three handles are borrowed; state must belong to document. NULL options
 * select the defaults; outcome is required. No runtime/context opaque slot
 * is used. Console output is granted separately by os64_js_install_output.
 * The binding becomes the runtime's script host (libjs CONTRACT.md § A
 * script host) until os64_dom_drain: from then on no os64_js_run judges an
 * unhandled rejection, and a host that runs a script itself names it with
 * os64_dom_script_name and follows it with os64_dom_script_ended, which
 * judges.
 *
 * NULL reports failure in outcome. Registration may have published engine
 * objects: destroy that runtime without further evaluation before retrying
 * with a new one. Failed construction clears native opaque pointers and
 * releases its retained engine values before freeing its native storage.
 * This idle installer cannot distinguish engine-cap exhaustion from host
 * allocation failure; evaluation's sticky-limit classification is separate.
 *
 * Native document/control/binding quota refusals throw QuotaExceededError.
 * Invalid tree placement throws HierarchyRequestError; a child/reference
 * mismatch throws NotFoundError; invalid names throw InvalidCharacterError.
 * Wrong receivers and native argument/text errors throw TypeError. During
 * evaluation, engine exhaustion follows libjs's sticky LIMIT/MEMORY contract,
 * not a resumable DOM exception. Retired bindings throw InvalidStateError.
 *
 * Wrappers hold their native nodes and retain identity and expandos through
 * detach/reinsert and GC. Collection roots and cached answers also hold nodes;
 * successful refresh releases the previous answer after holding its successor.
 * Collections are live objects exposing length, item(index) and indexed
 * access. Child collections omit template contents; innerHTML uses them.
 * Strings replace NUL and lone UTF-16 surrogates with U+FFFD. HTML names are
 * ASCII-folded where their DOM operation requires it.
 * Supported properties/methods live on kind-specific prototype chains;
 * a property absent from a node's chain reads undefined and is absent from in.
 *
 * Content setters stage detached replacements and preflight their insertion
 * before removing current children. A refusal preserves visible children;
 * detached staging remains document-owned until reclamation. Tree methods
 * prepare their return wrappers before making a visible change. Cloning
 * preserves INPUT current value/checkedness and dirty flags, and TEXTAREA
 * current value/dirty flag; other controls initialize from cloned markup. */
os64_dom_t *os64_dom_create(os64_js_runtime_t *runtime,
                            os64_html_document_t *document,
                            os64_page_state_t *state,
                            const os64_dom_options_t *options,
                            os64_js_outcome_t *outcome);

/* Explicit clusters own admitted document/state pairs through root teardown.
 * Create and admit while the runtime is idle, before exposing the new realm.
 * Admission refusal leaves ownership with the caller. Once consumed is true,
 * even a NULL binding belongs to the cluster: failure poisons the cluster,
 * drains it and requires engine destruction. Never free a member separately.
 * Drain the cluster, destroy the runtime, release layout borrowers, then free
 * the cluster. Provider opaque storage must survive through drain. */
typedef struct os64_dom_cluster os64_dom_cluster_t;
typedef struct {
    size_t html_bytes, page_bytes, dom_bytes, kept_bytes, canvas_bytes;
} os64_dom_cluster_limits_t;
typedef struct {
    os64_dom_t *binding;
    bool consumed;
} os64_dom_admission_t;
os64_dom_cluster_t *os64_dom_cluster_create(os64_js_runtime_t *,
    const os64_dom_cluster_limits_t *, os64_js_outcome_t *);
/* Paired native opt-in: creates a runtime with the DOM preparation policy.
 * The caller owns the returned runtime; drain cluster, destroy runtime, then
 * free cluster. On failure neither handle is published. Other constructors
 * do not select this policy. Raw/checked settings and
 * unsupported engine scopes retain global fallback. Any Streams record or
 * private Streams bridge use in the cluster requires root cleanup; interface
 * installation alone is permitted. Yonder does not select this policy. */
os64_dom_cluster_t *os64_dom_cluster_create_with_recovery(const os64_js_config_t *,
    os64_js_teardown_policy_t, const char *caller_abi,
    const os64_dom_cluster_limits_t *, os64_js_runtime_t **, os64_js_outcome_t *);
/* Requires the paired DOM recovery policy; a custom libjs policy cannot
 * certify DOM provider cleanup. Close the failed task before calling.
 * Preparation pauses cluster activity,
 * contains affected bindings and waits for native/provider/layout borrowers.
 * BUSY grants no permission to release provider opaque storage; retry after
 * the borrowers release. OK commits the generation and permits independent
 * healthy tasks and affected provider release. Failure requires root cleanup
 * after native borrowers unwind. Final storage settlement must succeed;
 * negative provider status or serialization OOM requires root cleanup.
 * Retained backing/slots are not reclaimed. Use this coordinator to publish
 * DOM activity after preparation, including separately prepared generations. */
os64_js_status_t os64_dom_cluster_recover(os64_dom_cluster_t *, const char *caller_abi,
    os64_js_outcome_t *);

typedef enum {
    OS64_DOM_RECOVERY_ROOT_REQUIRED,
    OS64_DOM_RECOVERY_WAIT,
    OS64_DOM_RECOVERY_READY
} os64_dom_recovery_action_t;
typedef struct {
    os64_dom_recovery_action_t action;
    os64_js_status_t status; /* recovery admission, separate from the failed task */
    os64_js_limit_t limit;
    int64_t host_error;
    uint64_t generation; /* requested failure episode */
} os64_dom_recovery_result_t;
/* Host routing for LIMIT/CANCELLED/HOST_FAILURE/FAILED_RUNTIME task results.
 * Requires the paired DOM recovery policy to return WAIT or READY.
 * The original result remains unchanged. Observe
 * its generation with os64_js_recovery_inspect and retain that generation
 * through WAIT/retry. Close/unwind the failed task before recovery can finish.
 * WAIT parks cluster dispatch until native unwind/loan release; do not drain
 * queued engine jobs to manufacture admission. ROOT_REQUIRED needs root
 * cleanup after borrowers unwind. READY certifies affected DOM provider release
 * and permits independent tasks through normal admission, never continuation
 * of the failed task. Stale generations and nonterminal task results refuse.
 * Observed global health overrides the execution candidate, including after
 * a new failure episode.
 * The result is returned by value; input diagnostics are not modified or retained. */
os64_dom_recovery_result_t os64_dom_cluster_resolve_failure(os64_dom_cluster_t *,
    const char *caller_abi, uint64_t generation, const os64_js_outcome_t *failed_task);

/* Native opt-in timer callback settings, configured before runtime execution.
 * Enables host root scopes and conversion-time timer capture. Promise jobs and
 * other callback kinds require their own preparation; absent settings refuse
 * timer registration. No origin gates or iframe publication are enabled.
 * Failure may leave host settings enabled; destroy the failed runtime. */
os64_dom_cluster_t *os64_dom_cluster_create_with_timer_settings(os64_js_runtime_t *,
    const os64_dom_cluster_limits_t *, os64_js_outcome_t *);
/* Extends the timer opt-in to addEventListener callback interfaces, including
 * object listeners and handleEvent lookup. HTML on-event handler slots, other
 * callback families and Promise preparation retain their separate contracts. */
os64_dom_cluster_t *os64_dom_cluster_create_with_listener_settings(os64_js_runtime_t *,
    const os64_dom_cluster_limits_t *, os64_js_outcome_t *);
/* Extends listener/timer settings to animation frames, idle callbacks and
 * queueMicrotask. Promise reactions and HTML handler slots remain separate. */
os64_dom_cluster_t *os64_dom_cluster_create_with_scheduled_settings(os64_js_runtime_t *,
    const os64_dom_cluster_limits_t *, os64_js_outcome_t *);
/* Extends scheduled settings to HTML handler properties, named handlers and
 * lazy inline attributes. Promise preparation and origin gates remain separate. */
os64_dom_cluster_t *os64_dom_cluster_create_with_handler_settings(os64_js_runtime_t *,
    const os64_dom_cluster_limits_t *, os64_js_outcome_t *);
/* Extends handler settings to Mutation/Resize/Intersection/PerformanceObserver
 * callbacks. Custom elements, Promise preparation and origin gates remain separate. */
os64_dom_cluster_t *os64_dom_cluster_create_with_observer_settings(os64_js_runtime_t *,
    const os64_dom_cluster_limits_t *, os64_js_outcome_t *);
/* Extends observer settings to custom-element constructors and lifecycle
 * callbacks. Promise preparation and origin gates retain their separate contracts. */
os64_dom_cluster_t *os64_dom_cluster_create_with_custom_settings(os64_js_runtime_t *,
    const os64_dom_cluster_limits_t *, os64_js_outcome_t *);
/* Extends custom settings to Promise reactions/thenables and exact active-script
 * restoration. Pre-member security checks and origin gates remain separate. */
os64_dom_cluster_t *os64_dom_cluster_create_with_promise_settings(os64_js_runtime_t *,
    const os64_dom_cluster_limits_t *, os64_js_outcome_t *);
/* Extends Promise settings to registry cleanup callbacks. Cleanup uses the
 * engine queue; browser task-source scheduling remains a host responsibility. */
os64_dom_cluster_t *os64_dom_cluster_create_with_finalization_settings(os64_js_runtime_t *,
    const os64_dom_cluster_limits_t *, os64_js_outcome_t *);
/* Extends finalization settings to null-record import() using the current
 * document's live base URL. The import captures it after argument conversion. */
os64_dom_cluster_t *os64_dom_cluster_create_with_import_settings(os64_js_runtime_t *,
    const os64_dom_cluster_limits_t *, os64_js_outcome_t *);
/* Extends import settings to checked current/incumbent queries from custom
 * Promise capabilities in empty-handler jobs, without inventing job entry. */
os64_dom_cluster_t *os64_dom_cluster_create_with_neutral_promise_settings(os64_js_runtime_t *,
    const os64_dom_cluster_limits_t *, os64_js_outcome_t *);
/* Extends neutral Promise settings to synchronous NodeFilter and pair-iterable
 * forEach conversion/invocation, including NodeFilter lookup/return coercion. */
os64_dom_cluster_t *os64_dom_cluster_create_with_synchronous_settings(os64_js_runtime_t *,
    const os64_dom_cluster_limits_t *, os64_js_outcome_t *);
/* Extends synchronous settings to Streams callback dictionaries and return
 * conversion, with explicitly prepared self-hosted implementation code. */
os64_dom_cluster_t *os64_dom_cluster_create_with_stream_callback_settings(os64_js_runtime_t *,
    const os64_dom_cluster_limits_t *, os64_js_outcome_t *);
/* Extends Streams settings with host-delivered FinalizationRegistry tasks.
 * The host polls os64_js_finalization_task_pending and dispatches one with
 * os64_js_run_finalization_task between ordinary tasks. Existing constructors
 * retain their scheduling policy. This does not enable frame publication. */
os64_dom_cluster_t *os64_dom_cluster_create_with_finalization_tasks(os64_js_runtime_t *,
    const os64_dom_cluster_limits_t *, os64_js_outcome_t *);
/* Browser job/report policy with the composed callback settings. Standalone
 * creation keeps document/state ownership with its caller, like os64_dom_create.
 * Install facilities requiring an unused realm before constructing the binding.
 * Hosts select deferred cleanup between tasks. Neither enables frame exposure. */
os64_dom_t *os64_dom_create_with_browser_jobs(os64_js_runtime_t *,
    os64_html_document_t *, os64_page_state_t *, const os64_dom_options_t *, os64_js_outcome_t *);

/* Standalone Window creation with an optional Web Audio provider. Its table
 * is copied. Its opaque state must outlive the engine, since a transferred
 * channel buffer can release its storage during teardown. */
os64_dom_t *os64_dom_create_with_web_audio(os64_js_runtime_t *, os64_html_document_t *,
    os64_page_state_t *, const os64_dom_options_t *, bool browser_jobs,
    const os64_dom_web_audio_provider_t *, os64_js_outcome_t *);
/* The optional live renderer table must outlive the binding. */
os64_dom_t *os64_dom_create_with_audio_renderer(os64_js_runtime_t *, os64_html_document_t *,
    os64_page_state_t *, const os64_dom_options_t *, bool browser_jobs,
    const os64_dom_web_audio_provider_t *, const os64_dom_audio_live_t *, os64_js_outcome_t *);
void os64_dom_set_audio_graph(os64_dom_t *, const os64_dom_audio_graph_t *);
// Window diagnostic hook. Snapshot the selected graph transition before
// script can retire the context. The handle is borrowed for this call.
void os64_dom_set_audio_render_observer(os64_dom_t *, void (*observer)(void *handle, int status));
void os64_dom_set_audio_decode(os64_dom_t *, const os64_dom_audio_decode_t *);
void os64_dom_set_audio_source_duration(os64_dom_t *, os64_dom_audio_source_duration_fn);
/* Host task selection: one cleanup, DOM reports and microtasks share its
 * budget. False for absent work, inactive binding or reentrant BUSY. A cluster
 * driver settles member reports; this call does not choose a registry owner. */
bool os64_dom_finalization_task_pending(const os64_dom_t *);
bool os64_dom_finalization_task_fire(os64_dom_t *, os64_js_outcome_t *);
os64_dom_cluster_t *os64_dom_cluster_create_with_browser_jobs(os64_js_runtime_t *,
    const os64_dom_cluster_limits_t *, os64_js_outcome_t *);
os64_dom_admission_t os64_dom_create_in_realm(os64_dom_cluster_t *, os64_js_realm_t *,
    os64_html_document_t *, os64_page_state_t *, const os64_dom_options_t *, os64_js_outcome_t *);

/* Admission allowance for the installed DOM interfaces, including shadow
 * trees and ranges, and a birth of console and Intl, plus sibling work.
 * Validated under the 64 MiB engine cap with both allocator profiles; this
 * check does not reserve heap storage. */
#define OS64_DOM_CHILD_ENGINE_HEADROOM (8u * 1024u * 1024u)

/* Fresh private child installation. The host supplies measured engine peak
 * plus sibling headroom, and a copied creation-time snapshot in its clock
 * domains. Setup does not call option providers. Timing offsets use
 * OS64_DOM_TIMING_NOT_YET for milestones that have not happened.
 * A nested installation borrows the parent's task budget and preserves its
 * queued jobs. Use an outcome distinct from the enclosing engine call.
 * CHILD_REFUSED leaves document/state ownership with the caller. Once consumed is
 * true, the cluster retains the binding shell and backing, including failure;
 * only CHILD_ACTIVE publishes a usable child. CHILD_FAILED leaves siblings usable;
 * CHILD_RUNTIME_FAILED requires root teardown after executing stacks unwind.
 * Failed consumed slots and native charges are retained until root teardown.
 * `birth` is what the host gives a window's realm, installed in it before
 * the binding is (zeroed, nothing). One the engine would refuse (names it
 * does not know, a negative handle, an empty locale) is BAD_ARGUMENT before
 * anything is consumed; an install refused inside setup fails the child as
 * any setup failure does. */
typedef struct {
    /* OS64_JS_OUTPUT_* names written to output_handle (os64_js_install_output);
     * 0 installs no output. */
    uint32_t output_names;
    int32_t output_handle;
    /* Intl's default locale (os64_js_install_intl); NULL installs no Intl. */
    const char *locale;
} os64_dom_realm_birth_t;
typedef struct {
    size_t engine_headroom;
    uint64_t now_ms, now_us;
    os64_dom_timing_t timing;
    os64_dom_realm_birth_t birth;
} os64_dom_installation_t;
typedef enum {
    OS64_DOM_CHILD_REFUSED = 0,
    OS64_DOM_CHILD_ACTIVE,
    OS64_DOM_CHILD_FAILED,
    OS64_DOM_CHILD_RUNTIME_FAILED
} os64_dom_child_state_t;
typedef struct {
    os64_dom_child_state_t state;
    os64_dom_t *binding;
    os64_js_realm_t *realm;
    bool consumed;
} os64_dom_child_t;
os64_dom_child_t os64_dom_create_child(os64_dom_cluster_t *, os64_html_document_t *,
    os64_page_state_t *, const os64_dom_options_t *, const os64_dom_installation_t *,
    os64_js_outcome_t *);
void os64_dom_cluster_drain(os64_dom_cluster_t *);
void os64_dom_cluster_free(os64_dom_cluster_t *);
os64_dom_cluster_limits_t os64_dom_cluster_bytes(const os64_dom_cluster_t *);

/* The policies of the document this binding shows, as they stand now
 * (options.policies, then what its `<meta>` elements add): what a document
 * that inherits its list is given. Borrowed until a task next runs or the
 * binding goes; NULL for none. */
struct way_csp_list *os64_dom_policies(const os64_dom_t *);
/* The same for a document with no binding: `list`, whose hold is consumed,
 * with the policies of the `<meta>` elements in its head as it stands. The
 * answer's hold is the caller's; NULL for none. */
struct way_csp_list *os64_dom_head_policies(const os64_html_document_t *document, struct way_csp_list *list);

/* The referrer policy of the document this binding shows, as it stands now:
 * options.referrer_policy, then the last word a `<meta name=referrer>` in
 * it said. Its requests go under it unless the element or the call says a
 * word of its own; WAY_POLICY_UNSAID for no binding, and never otherwise. */
way_policy_t os64_dom_referrer_policy(const os64_dom_t *);
/* The same for a document with no binding, born with the policy `born`: a
 * walk of the whole document. The default policy at the least. */
way_policy_t os64_dom_tree_referrer_policy(const os64_html_document_t *document, way_policy_t born);

/* Owner-thread document departure. Mark is allocation-free and idempotent;
 * it stops new activity, including when called from a native callback, but
 * does not release records beneath the executing stack. Use a separate
 * outcome from the enclosing engine call.
 * Finish requires a marked binding and returns BUSY until engine tasks/jobs,
 * DOM dispatch/reaction walks and provider loans across the cluster unwind.
 * It commits storage once, cancels owned requests and queued deliveries, and
 * detaches host providers. Only OK permits freeing their opaque storage.
 * Exported objects, document/state ownership and layout borrows survive;
 * finish is not drain or free. Repeated finish is harmless. FAILED_RUNTIME
 * requires the root teardown path after its executing stacks unwind; it is
 * not evidence that teardown is already safe. */
os64_js_status_t os64_dom_depart(os64_dom_t *, os64_js_outcome_t *);
os64_js_status_t os64_dom_depart_finish(os64_dom_t *, os64_js_outcome_t *);

/* Owner-thread browser identity provider: read once by this call and its
 * text copied, which is the binding's agent until the next call. Call it
 * again whenever the agent the provider answers changes, and every member
 * that follows the agent changes with it. NULL restores the native Yonder
 * identity; install/replace outside callbacks. */
void os64_dom_set_user_agent(os64_dom_t *dom, const char *(*provider)(void *opaque), void *opaque);

/* Owner-thread provider for navigator.userActivation (HTML § 6.4.3):
 * `state` writes the window's transient activation (`active`) and its
 * sticky one (`been`) and returns true, or returns false to answer false
 * for both. It is asked at every read of isActive or hasBeenActive, from
 * inside a script, so it answers from what the host already holds. No
 * provider, a NULL `state`, or a window whose document no longer delivers
 * answers false for both. The struct is copied; NULL removes the
 * provider; install/replace outside callbacks. */
typedef struct {
    void *opaque;
    bool (*state)(void *opaque, bool *active, bool *been);
} os64_dom_user_activation_t;
void os64_dom_set_user_activation(os64_dom_t *dom, const os64_dom_user_activation_t *provider);

/* Owner-thread cookie provider for document.cookie (HTML § Cookies): `get`
 * writes the cookie-string the page's script may read into `out`, at most
 * `cap` bytes with the NUL, answers the length written, and sets `*whole`
 * false when more did not fit — the read then asks again with more room;
 * `set` hears one string a script assigned, as a Set-Cookie value. With no
 * provider a document reads "" and an assignment does nothing. Neither is
 * asked for a document of an opaque origin, which throws a SecurityError
 * both ways, a file document's excepted (it reads as the provider says, as
 * other browsers answer it). `enabled` answers whether the browser keeps cookies at all,
 * which is navigator.cookieEnabled: a provider whose jar refuses every
 * cookie answers false. NULL means it does whenever there is a provider.
 * The callbacks must not enter JS.
 * NULL removes it; install outside callbacks. */
typedef struct {
    size_t (*get)(void *opaque, char *out, size_t cap, bool *whole);
    void (*set)(void *opaque, const char *text, size_t length);
    void *opaque;
    bool (*enabled)(void *opaque);
} os64_dom_cookies_t;
void os64_dom_set_cookies(os64_dom_t *dom, const os64_dom_cookies_t *cookies);

/* WEB STORAGE (HTML § 12.2): localStorage and sessionStorage, each a map
 * of strings per origin, the page's origin being its document's (the
 * origin it was bound with, which an about:blank frame inherits from its
 * parent, else its address's scheme, host and port), serialized. libdom
 * holds the map a page sees; where an area is KEPT
 * is the host's, through a provider per area, and the store is the shared
 * state, not any one page's copy of it: another window on the same origin
 * may change it at any time. So the binding reads the store when a task
 * first touches the area and the store has moved since it last read it,
 * and hands back only what this page changed, never its whole map; the
 * host merges that onto the store as it then stands
 * (os64_dom_storage_merge). A page whose origin is opaque is refused both
 * areas (SecurityError), except a file's (way_origin_t's `file`, which an
 * about:blank frame of a file inherits), which, like an area with no
 * provider, keeps its map for its own life and nowhere else.
 *
 * ONE STORE PER CLUSTER. A cluster's same-origin documents share each area:
 * one map, which every member's Storage is a view of, so a frame's write is
 * read by its page in the same task. A provider stays the binding's, and
 * each call goes through the member making it: the first touch in a task
 * asks through the touching member, a settle commits through the settling
 * one, and one settle commits every member's changes. A host gives every
 * member of a cluster a provider reaching the same store for each origin;
 * a member with none asks and commits nothing, and the area's changes wait
 * for a member that has one (os64_dom_storage_due answers UINT64_MAX for a
 * member with none). os64_dom_storage_forget forgets the areas for every
 * member viewing them. A Storage whose window has gone (closed, its frame
 * removed, its document replaced) refuses with a SecurityError from that
 * moment; what it changed stays for another member's settle or its own
 * binding's drain. A write that changes an area tells the cluster's other
 * windows of the area's origin that listen for `storage`: as the writer's
 * task closes (os64_dom_script_ended, or any task libdom opens), each is
 * given a task of its own (os64_dom_message_fire) that fires the event.
 *
 * Strings keep every code unit a script gave them, a lone surrogate and
 * U+0000 included, as WTF-8; the store is bytes the host moves and does
 * not read. Browsers keep them so, WPT's webstorage holds a binding to it,
 * and pages that pack binary into UTF-16 strings (LZ-string's compressors)
 * read back garbage from a store that replaced them. An area holds at most OS64_DOM_STORAGE_QUOTA bytes, counted as
 * the standard's quota counts them: the UTF-16 code units of every key and
 * value, two bytes each, and at most 65536 keys. A setItem that would pass
 * either throws QuotaExceededError and changes nothing. */
#define OS64_DOM_STORAGE_QUOTA ((size_t)5 * 1024 * 1024)
/* Changes are handed over at most this often, and once more as the
 * binding is drained (os64_dom_drain); sooner when the
 * changes not yet handed over would pass the quota or the keys' cap. */
#define OS64_DOM_STORAGE_COMMIT_MS 1000
typedef enum {
    OS64_DOM_STORAGE_LOCAL = 0,
    OS64_DOM_STORAGE_SESSION,
    OS64_DOM_STORAGE_AREAS
} os64_dom_storage_area_t;
typedef enum {
    OS64_DOM_STORAGE_OK = 0,
    /* The store and the changes together would pass the quota: nothing was
     * kept, and the page sees the store again. */
    OS64_DOM_STORAGE_FULL = -1,
    /* The store could not be read or written: the page's area keeps its
     * map for the page's life from here, and asks the provider nothing
     * more. */
    OS64_DOM_STORAGE_FAILED = -2
} os64_dom_storage_status_t;
/* A provider, all on the owner thread, none entering JS; `origin` is the
 * serialized origin ("https://example.com"), borrowed for the call.
 * identity: a value that changes whenever the store does (yonder's: the
 * file's size and modification time), 0 for no store; asked at the first
 * touch in each task, and a value other than the one the binding last
 * loaded means the store moved and is loaded again.
 * load: the store's image, written into `out` when it fits in `cap`;
 * answers its length either way (0 for none), negative when it cannot be
 * read or is not an image (an empty file is not one). The binding asks
 * again with room when it did not fit, a few times; a store still
 * outgrowing its room is read at the next task.
 * commit: this page's changes since its last commit (a change list in
 * os64_dom_storage_merge's format), merged onto the store as it stands.
 * Calls hold provider loans. A callback may mark retirement, but must keep
 * opaque storage valid through the call; normal reads/settlement then stop.
 * Final native cleanup can still commit changes owed before retirement. */
typedef struct {
    uint64_t (*identity)(void *opaque, const char *origin);
    int64_t (*load)(void *opaque, const char *origin, void *out, size_t cap);
    os64_dom_storage_status_t (*commit)(void *opaque, const char *origin, const void *changes,
                                        size_t length);
    void *opaque;
} os64_dom_storage_t;
/* Copied; NULL removes the area's provider. Install before the first
 * script or outside callbacks: an area already touched keeps what it has
 * and reads the store at its next touch. Changes while the cluster has a
 * provider loan are ignored; inactive documents accept removal only. */
void os64_dom_set_storage(os64_dom_t *dom, os64_dom_storage_area_t area,
                          const os64_dom_storage_t *storage);
/* Between tasks: the task that just ran is over, so the next touch asks the
 * provider again, and an area with changes commits them when they are due:
 * at once when the area has not committed for OS64_DOM_STORAGE_COMMIT_MS
 * of the host's now_ms (or ever), else that long after its last commit.
 * Inactive documents and calls during provider loans do no work.
 * os64_dom_drain makes a final attempt for what is left, due or not, and
 * detaches storage providers. Serialization failure at that final attempt
 * drops the owed changes; ordinary allocation failure waits for a retry.
 * A host that never settles asks once per area and commits at drain. */
void os64_dom_storage_settle(os64_dom_t *dom);
/* When the next commit is due on the now_ms clock: UINT64_MAX with nothing
 * to commit or the document is inactive. */
uint64_t os64_dom_storage_due(const os64_dom_t *dom);
/* Forgets both areas' maps and their changes not yet committed, so their
 * next touch reads the store as it is: "Clear page storage" while a page
 * is open. Owner thread, outside callbacks; ignored for inactive documents
 * or while the cluster has a provider loan. */
void os64_dom_storage_forget(os64_dom_t *dom);

/* THE STORE'S BYTES, libdom's format and the host's to move: an image is a
 * store's whole content, a change list is a commit's. Both are
 * "os64 storage 1\n" and then records, `+<key bytes> <value bytes>\n`
 * followed by the key, the value and "\n" for a set, `-<key bytes>\n`, the
 * key and "\n" for a removal (an image holds only sets). The merge applies
 * a change list to an image (NULL with length 0 for no store; anything
 * else, an empty file's bytes included, must be in the format) as it stands
 * and answers the new image in `*out` (os64_malloc'd; the caller frees it
 * with os64_free; NULL, length 0, for an image with nothing in it):
 * OS64_DOM_STORAGE_FULL when the result would hold more than the quota and
 * more than the image did, OS64_DOM_STORAGE_FAILED when either input is not
 * in the format or there was no memory. *out is NULL on any refusal. */
os64_dom_storage_status_t os64_dom_storage_merge(const void *image, size_t image_length,
                                                 const void *changes, size_t changes_length,
                                                 void **out, size_t *out_length);
/* Each record of an image or a change list, in order: `value` is NULL for a
 * removal. `each` answers false to stop. False when the bytes are not in
 * the format. */
bool os64_dom_storage_walk(const void *bytes, size_t length,
                           bool (*each)(void *opaque, const char *key, size_t key_length,
                                        const char *value, size_t value_length),
                           void *opaque);

/* Owner-thread census hook (YONDER_DIAGNOSTICS.md): `heard` is told each
 * name a lookup on window did not find, before the lookup answers as it
 * always does, so what the page sees is unchanged. The name is borrowed
 * for the call; `heard` must not enter JS. NULL stops it. Install outside
 * callbacks. Inactive documents neither call the hook nor accept a new one;
 * NULL can still clear it while the binding remains open. Every census hook
 * of a window hears that window and its objects, whichever same-origin
 * window's script reached them, while the census is on in each of three
 * windows: the one reached; the one whose script reaches; and the one the
 * act runs in, which is the script's own unless a builtin of another window
 * does it (`parent.Object.keys(parent.navigator)` runs in the parent). So a
 * script calling a builtin of a third window whose census is off is not
 * heard. A question and a listing are heard only when a script made them;
 * a read with no script running, a host's own, needs the first and the
 * third. A script of another origin is heard for nothing, whatever it
 * reaches. */
void os64_dom_set_global_miss(os64_dom_t *dom, void (*heard)(void *opaque, const char *name),
                              void *opaque);

/* The same census for members (YONDER_DIAGNOSTICS.md): `heard` is told each
 * name a lookup did not find on navigator, screen, performance, history,
 * location or the document, or on a constructor of the window or its
 * prototype, with the name of the interface (`Navigator`, the constructor's
 * name on window) and whether the object was the constructor itself
 * (`statics`). The objects are those there when it is installed, which is
 * before a page's scripts, and each module's import.meta, made whenever its
 * module is compiled and heard as `import.meta`. An instance of a platform interface (an object
 * whose immediate prototype is such a constructor's) is heard as that
 * interface, except a node, an event, a style declaration, an instance of
 * an interface with named properties, and the language's own. A page's own
 * objects, any other object whose prototype chain merely passes through
 * one of these, and a lookup that starts at one of them for another
 * receiver (a forward, `super`) are not heard, save one that begins at an
 * exotic prototype for a receiver whose plain chain reaches it without the
 * name, which the engine hears as that receiver's (libjs CONTRACT.md).
 * The answer the page gets is unchanged; the names are borrowed for the
 * call, and `heard` must not enter JS. It is heard only while a global-miss
 * hook is set (os64_dom_set_global_miss). NULL stops it. Install outside
 * callbacks, after the global-miss hook. */
void os64_dom_set_member_miss(os64_dom_t *dom,
                              void (*heard)(void *opaque, const char *interface, const char *name, bool statics),
                              void *opaque);

/* The census of what a page ASKS (YONDER_DIAGNOSTICS.md), kept apart from
 * the lookups the global-miss hook hears so a host can tell a question from
 * a read: `heard` is told each name a page's question about window found
 * missing, once the question has its answer, which is unchanged: `in` and
 * Reflect.has answering no, and hasOwnProperty, Object.hasOwn, a descriptor
 * query or propertyIsEnumerable answering no for a name nothing on window's
 * prototype chain has, asked through window's proxy (`window`, `frames[0]`,
 * `parent`) by any same-origin window's script. A chain a page's Proxy
 * answers for is not heard. The name is borrowed for
 * the call; `heard` must not enter JS. It is heard only while a global-miss
 * hook is set. NULL stops it. Install outside callbacks; an inactive
 * document does not accept a new one, and NULL can still clear it while
 * the binding remains open. */
void os64_dom_set_global_asked(os64_dom_t *dom, void (*heard)(void *opaque, const char *name), void *opaque);

/* The same census of questions for the objects the member census watches,
 * on the global ask hook's terms: `heard` is told each name a page's
 * question about one of them found missing, with the interface and
 * `statics` named as the member-miss hook names them, an instance it hears
 * as its interface among them. A page's own object (a Proxy over a watched
 * one among them), and any other object whose chain merely passes through
 * a watched one, is not heard. It names the objects as the
 * member census does, so it hears them only while that hook is
 * installed, and only while a global-miss hook is set. NULL stops it.
 * Install outside callbacks. */
void os64_dom_set_member_asked(os64_dom_t *dom,
                               void (*heard)(void *opaque, const char *interface, const char *name, bool statics),
                               void *opaque);

/* The census of what a page LISTS (YONDER_DIAGNOSTICS.md): `heard` is told
 * each time the language lists the own names of window (`Window`) or of an
 * object the member census watches (named as that census names it) for a
 * page's script: Object.keys, values, entries, getOwnPropertyNames and
 * getOwnPropertyDescriptors, Reflect.ownKeys, for-in, a spread,
 * Object.assign, JSON.stringify, and a serialization libdom makes with the
 * language's JSON for a page's call (Response.json), which lists as
 * JSON.stringify does. A script libdom runs in the page's window for its
 * own implementation counts as the page's. Not heard: a listing of symbols
 * alone, libdom's own enumerations (JS_GetOwnPropertyNames), an instance's
 * listing, a listing of window by a script of another origin (which gets
 * only the names any
 * origin may reach), and a builtin called with no script on the stack (one
 * a page gave a promise or a timer as its callback), which the engine
 * cannot tell from libdom's own call. Who asks is judged the same way for
 * the questions the two ask hooks hear. It names the
 * watched objects as the member census does, so it hears them only
 * while that hook is installed, and window only while a global-miss hook
 * is set. The name is borrowed for the call, and `heard` must not enter
 * JS. NULL stops it. Install outside callbacks, after the global-miss
 * hook. */
void os64_dom_set_member_listed(os64_dom_t *dom, void (*heard)(void *opaque, const char *interface, bool statics),
                                void *opaque);

/* Install/replace the native provider outside script callbacks. A provider
 * ensures a current layout, copies a snapshot and records attempted layouts
 * and elapsed work even on refusal. It must not enter JS or pump events.
 * NULL removes it; subsequent HTML geometry reads refuse. Non-HTML elements
 * return zero snapshots without a provider. Existing options ABI is unchanged.
 * Browser owners install this before their first script. */
void os64_dom_set_geometry(os64_dom_t *dom, os64_dom_geometry_provider_t provider,
                            void *opaque);
/* Owner-thread counters for forced native layouts and elapsed time. Reset at
 * the start of a host task; records survive script exceptions/failed reads. */
os64_dom_geometry_stats_t os64_dom_geometry_stats(os64_dom_t *dom, bool reset);
/* Names for the JS ledger's callee rows (os64_js_ledger_callee, libjs):
 * while a host keeps names on, every member a binding installs through its
 * method and accessor helpers is named by the C function and magic it is
 * made with, as "appendChild", "get offsetWidth", "set innerHTML". Turn it on
 * before the bindings to be measured are made. One table serves every
 * binding in the process; call on the owner thread. NULL for a key no
 * installed member has. */
void os64_dom_name_host_functions(bool keep);
const char *os64_dom_host_function_name(const void *function, int magic);

/* THE VIEW (CSSOM View § Extensions to the Window interface; MODERN_WEB.md
 * § Slice 1b): what the window shows the page through, in CSS pixels. All
 * of it is the Modern Web arc's surface: with options.modern clear none of
 * the names exists and nothing below dispatches. */
typedef struct {
    /* The viewport: innerWidth and innerHeight, and the width and height a
     * media query reads. */
    int32_t width, height;
    /* The window's frame: outerWidth and outerHeight. */
    int32_t outer_width, outer_height;
    /* Where the page is scrolled to: scrollX and scrollY. */
    double scroll_x, scroll_y;
    /* What prefers-color-scheme and prefers-reduced-motion answer. */
    bool dark, reduced_motion;
} os64_dom_view_t;

/* Where scrollIntoView puts an edge of the element in what holds it, on
 * one axis (CSSOM View's ScrollLogicalPosition). The block axis is the
 * vertical one and the inline axis the horizontal, as a host that lays out
 * horizontal-tb left to right has them. */
typedef enum {
    OS64_DOM_ALIGN_START,
    OS64_DOM_ALIGN_CENTER,
    OS64_DOM_ALIGN_END,
    OS64_DOM_ALIGN_NEAREST
} os64_dom_align_t;

/* scrollIntoView's options (ScrollIntoViewOptions), converted: `block` and
 * `inline_axis` are os64_dom_align_t; `nearest` is `container: "nearest"`.
 * `behavior` is not here: every scroll is made at once. */
typedef struct {
    uint8_t block, inline_axis;
    bool nearest;
} os64_dom_reveal_t;

typedef struct {
    /* The view as it is now: no layout, but for a view `told_by_reads`. */
    void (*read)(void *opaque, os64_dom_view_t *out);
    /* scrollTo's door: the page's layout made current, then the view
     * scrolled to (x, y), clamped as the host clamps any scroll; what the
     * layout cost goes in `cost`, which the binding adds to its geometry
     * counts (os64_dom_geometry_stats). False when no current layout could
     * be made: the script sees InvalidStateError. */
    bool (*scroll)(void *opaque, double x, double y, os64_dom_geometry_stats_t *cost);
    void *opaque;
    /* An element's own scroll (CSSOM View § 7, "scroll an element"): the
     * page's layout made current, then the scroll container `element`
     * makes scrolled to (x, y) CSS pixels or, when `by`, by (x, y) from
     * where it stands, clamped to what it can scroll, an axis given as NaN
     * left where it is; an element that makes none is left alone and
     * answers true. `by` is the host's sum because the geometry's
     * scrollLeft and scrollTop are whole CSS pixels and the host's position
     * need not be: a sum made from them would move a box at a fractional
     * zoom when asked to move it by 0. False when no current layout could
     * be made. NULL: elements scroll nothing. The binding has answered the
     * elements whose scroll is the view's before asking. */
    bool (*scroll_element)(void *opaque, const os64_html_node_t *element, double x, double y, bool by,
                           os64_dom_geometry_stats_t *cost);
    /* When set, a script's read of innerWidth or innerHeight before
     * os64_dom_view_step first runs is what the page was told: the step
     * compares that axis against what was read, so a size the page read is
     * not announced by a `resize`, and a size the view then leaves is; an
     * axis it never read is taken by the step with no event. Once the step
     * has run, it compares with its own last run and a read records
     * nothing, so a read never swallows a `resize`. Such a view is not
     * read by os64_dom_set_view, only by a script's read, a step or
     * os64_dom_view_owed, so its `read` may lay out to answer. A
     * frame's host sets it, since a frame's first answers may come before
     * its box is known, and its view is its box in its parent's current
     * layout. */
    bool told_by_reads;
    /* Where the window is on the display: its frame's corner, in the
     * device pixels outerWidth is in, which screenX and screenY (and
     * their old names screenLeft and screenTop) read. Asked at each read,
     * so a window moved since answers where it is now. NULL: 0 and 0. */
    void (*position)(void *opaque, int32_t *x, int32_t *y);
    /* scrollIntoView's door (CSSOM View § 7, "scroll an element into
     * view"): the page's layout made current, then every scroll container
     * `element` is scrolled inside, innermost first, and the view, each
     * moved at once to show it as `how` aligns it, each moved where the
     * ones inside left it; a box that is fixed moves no view. A frame's
     * host goes on to show the frame's box, the element's rectangle in it,
     * in the documents above it, to the window's, across origins as the
     * standard's walk does. `how->nearest` stops at the nearest container
     * (the view, when there is none). The promise settles at the view step
     * `step_owed` asks for, whether or not anything moved. The binding asks
     * only for an element in its window's tree; one
     * with no box (which the layout is needed to know) moves nothing and
     * answers true. False when no current layout could be made. NULL: the
     * view alone is scrolled, by `scroll`, to show the element's
     * rectangle. */
    bool (*reveal)(void *opaque, const os64_html_node_t *element, const os64_dom_reveal_t *how,
                   os64_dom_geometry_stats_t *cost);
    /* A view step is owed whatever the view does: a scrollIntoView promise
     * was kept, whatever its target (one outside the window's tree asks
     * `reveal` nothing), or a fullscreen event or promise was queued.
     * Called while the script that made it runs, or from the host's own
     * call that did (dom/fullscreen.h); the host offers os64_dom_view_step
     * for this binding after it, and does not enter JS here. NULL: the
     * host asks os64_dom_view_owed. */
    void (*step_owed)(void *opaque);
    /* Asked before `read` when a script asks where the page is scrolled to:
     * scrollX, scrollY and their old names, and a scroll counted from there
     * (scrollBy, a scrollTo naming one axis). A layout that makes the page
     * shorter scrolls it back, so a host that owes one it has put off lays
     * the page out here; what it cost goes in `cost`, as scroll's does. The
     * view's other members ask for no layout. NULL: `read` answers as the
     * page stands. */
    void (*scroll_current)(void *opaque, os64_dom_geometry_stats_t *cost);
} os64_dom_view_provider_t;
/* Copied; NULL removes it, after which the view reads as zeros and a
 * scroll moves nothing. The callbacks are owner-thread and must not enter
 * JS or pump events. The view is read once now, so the first
 * os64_dom_view_step compares against the view as it stood here. Install
 * outside callbacks. */
void os64_dom_set_view(os64_dom_t *dom, const os64_dom_view_provider_t *view);
/* THE VIEW'S EVENTS (HTML § Update the rendering, the steps CSSOM View
 * adds), at most ONE per call, as one task: `resize` at window when the
 * view's size moved since the last step; else `scroll` at the document,
 * bubbling to window, when the scroll moved; else every scrollIntoView
 * promise made since the last step resolved, in call order, with
 * `{interrupted: false}` (os64_dom_view_owed); else `change` at the first
 * MediaQueryList, in the order the page made them, whose `matches` moved,
 * as a MediaQueryListEvent. A change nothing could hear is noted and
 * passed over without a task. True when one ran, its outcome filled;
 * false when nothing was owed, the binding has no view, or modern is off.
 * Owner thread, between tasks: the host calls it until it answers false. */
bool os64_dom_view_step(os64_dom_t *dom, os64_js_outcome_t *outcome);
/* Whether a view step has something to tell now: a view that moved since
 * the last step where something hears it, a media list to judge again, a
 * scrollIntoView promise, or a fullscreen event or promise. A host that
 * steps at a cadence, one event a step, offers the next step while this is
 * true, so what the last one left is told on an otherwise idle page. Reads
 * the view unless nothing on the page would hear it. Owner thread; it runs
 * no script and moves nothing the page is told by, so a host may ask while
 * a script runs, for an answer that script may still change. */
bool os64_dom_view_owed(os64_dom_t *dom);

/* GETCOMPUTEDSTYLE (CSSOM § getComputedStyle): the provider writes an
 * element's resolved style, one text per property of libgarb's table
 * (garb_prop_t is `prop`; the table is the list, and a declaration's
 * length, order and names are the table's), each as CSSOM serialises it.
 * The binding asks for the whole element at every read, so a declaration a
 * script holds is live; an element not in the document, and a
 * pseudo-element, answer an empty declaration without asking. */
typedef struct os64_dom_computed os64_dom_computed_t;
/* The provider makes the element's style current (a layout, when it was
 * stale), puts every property it knows, and answers true; an element with
 * no style puts nothing and answers true. False when no current style could
 * be made: the script sees InvalidStateError. Must not enter JS or pump
 * events. */
typedef bool (*os64_dom_computed_provider_t)(void *opaque, const os64_html_node_t *element,
                                            os64_dom_computed_t *out);
/* The provider's pen: property `prop` is `length` bytes of UTF-8 `value`,
 * copied. A property not put reads "". False when the binding could not
 * keep it (its budget), which the provider answers as its own false. */
bool os64_dom_computed_put(os64_dom_computed_t *out, int32_t prop, const char *value, size_t length);
/* Synchronous SVG fill query in element-local user units. The provider resolves
 * fresh geometry/fill-rule after argument coercion, ignoring visual effects.
 * No script or I/O runs in the callback. Temporary storage uses memory; poll
 * cancelled during bounded work. Clear inside on refusal and report layout
 * costs even on failure. Borrowed nodes and callbacks expire on return. */
typedef os64_geometry_status_t (*os64_dom_svg_hit_provider_t)(void *,
    const os64_html_node_t *, double x, double y, const os64_geometry_memory_t *,
    bool (*cancelled)(void *), void *, bool *inside, os64_dom_geometry_stats_t *cost);
void os64_dom_set_svg_hit(os64_dom_t *, os64_dom_svg_hit_provider_t, void *);
/* getBBox's (SVG 2 § 5.4.1): the element's bounding box in its own user
 * space, its geometry with no stroke, from the layout its drawing is made
 * from (laid out first when stale). An element that is display: none, or
 * under one, detached, or under no laid-out svg is answered OK with the
 * box all zeros, as other browsers answer it; the binding answers zeros
 * without asking for an element of a document whose window has gone (its
 * frame removed, even in the task that removed it). Memory, cancellation,
 * cost, borrowing and refusals as the fill query's; the binding throws
 * QuotaExceededError for LIMIT and NO_MEMORY, InvalidStateError for the
 * rest. getComputedTextLength (SVG 2 § 11.10.2) is the same answer's
 * `length`: a text's, tspan's or link-in-text's advance with letter-spacing
 * and without positions, 0 for anything else and wherever the box is
 * zeros. The per-character members (SVG 2 § 11.10.2) are the same
 * provider asked another `ask`: an element's characters are the UTF-16
 * units of what its text's white space leaves, counted under it and
 * placed in its text's user space, every unit of a cluster answering the
 * cluster's place; `chars` is their count, 0 for anything else and for a
 * text the provider does not lay out. For CHAR and SUBSTRING
 * an `index` at or past `chars` is answered `none`, and nothing else; the
 * binding throws IndexSizeError for it. getCTM and getScreenCTM (SVG 2
 * § 5.4.1) are `matrix`, a, b, c, d, e, f, as Chrome composes them: CTM the
 * transforms from the element's own up to its nearest svg, which counts
 * its own placement (transform, x and y, viewBox mapping), the outermost
 * svg its viewBox mapping alone, or up to a symbol not instanced, which
 * counts nothing; SCREEN the same taken through every svg to the
 * outermost one's content box and placed in the document's viewport, CSS
 * pixels, the outermost svg's own CSS transform, its HTML ancestors' and
 * every scroll in. A use's x and y count in
 * neither, a tspan or link inside a text answers its text's, an element
 * Chrome does not lay out (display: none, which a g and a marker are laid
 * out through, or under one not laid out) counts no transform or viewBox
 * of its own (an svg still its x and y), and what is detached or under no
 * laid-out outermost svg is identity. `matrix` is identity in every
 * answer that is not a matrix's, and the binding answers identity where it
 * answers zeros (a retired window).
 *
 * getTotalLength, getPointAtLength and isPointInStroke (SVG 2's
 * SVGGeometryElement) are asked of a shape or a path, in its own user
 * space. LENGTH and POINT_AT need no box: a path answers them from its `d`
 * whether or not it is drawn, laid out or in the document, so a page that
 * asks them of a path it is building makes no layout. A shape outside the
 * document is answered `none` for both, and the binding throws
 * InvalidStateError for it as it does for either element of a retired
 * window; one with a size the provider cannot resolve is an ENGINE_ERROR,
 * an InvalidStateError in other words. POINT_AT's distance is
 * the query's `x` and its point `start`, held to the outline's two ends;
 * an outline with nothing in it is `empty`, which the binding throws
 * InvalidStateError for, and its LENGTH is 0. STROKE is whether the stroke
 * the element's style describes covers (x, y), painted or not (`stroke:
 * none` answers the same): dashes, caps, joins and vector-effect in, and
 * `inside` false for an element with no style to read and for a stroke
 * the provider cannot outline (DEBTS.md names them). */
typedef enum {
    OS64_DOM_SVG_BOX,       // the box and `length`
    OS64_DOM_SVG_COUNT,     // `chars` alone
    OS64_DOM_SVG_CHAR,      // character `index`: `start`, `end` and the box as its extent
    OS64_DOM_SVG_SUBSTRING, // `length`: the advances of `count` characters from `index`, clamped at
                            // the end, a cluster counted once and an advance that goes back as 0
    OS64_DOM_SVG_AT,        // `at`: the first character whose extent holds (x, y), -1 for none
    OS64_DOM_SVG_CTM,       // `matrix`: getCTM's
    OS64_DOM_SVG_SCREEN,    // `matrix`: getScreenCTM's
    OS64_DOM_SVG_LENGTH,    // `length`: the outline's; `none` for a shape outside the document
    OS64_DOM_SVG_POINT_AT,  // `start`: the point `x` along the outline; `none` as LENGTH's, or `empty`
    OS64_DOM_SVG_STROKE,    // `inside`: whether the stroke covers (x, y)
} os64_dom_svg_ask_t;
typedef struct {
    os64_dom_svg_ask_t ask;
    uint32_t index, count;
    double x, y;
} os64_dom_svg_query_t;
typedef struct {
    double x, y, width, height, length;
    double start[2], end[2];
    uint32_t chars;
    bool none;
    int32_t at;
    double matrix[6];
    bool empty, inside;
} os64_dom_svg_answer_t;
typedef os64_geometry_status_t (*os64_dom_svg_measure_provider_t)(void *, const os64_html_node_t *,
    const os64_dom_svg_query_t *, const os64_geometry_memory_t *, bool (*cancelled)(void *), void *,
    os64_dom_svg_answer_t *, os64_dom_geometry_stats_t *cost);
void os64_dom_set_svg_measure(os64_dom_t *, os64_dom_svg_measure_provider_t, void *);
/* elementFromPoint's and elementsFromPoint's (CSSOM View § 5.1; RANGE.md
 * § 8): the elements under (x, y), CSS pixels in the viewport of the page's
 * document, topmost first: the one the pointer's hit test finds there (a
 * hit on text answers the element holding it in the flat tree, one over an
 * image map's region its area), then that element's flat-tree ancestors; a
 * point inside the viewport on bare canvas answers the root element. Up to
 * `cap` into `out`; the count there is, which past `cap` means the rest
 * were cut. 0 for a point outside the viewport or a document not laid out.
 * The provider makes the layout current, records attempted layouts and
 * elapsed work in `cost` even on refusal, and must not enter JS. Borrowed
 * nodes expire on return. */
typedef size_t (*os64_dom_hit_provider_t)(void *opaque, double x, double y, const os64_html_node_t **out,
                                          size_t cap, os64_dom_geometry_stats_t *cost);
void os64_dom_set_hit(os64_dom_t *dom, os64_dom_hit_provider_t provider, void *opaque);
/* A range's text rects (CSSOM View § 6.1's Range.getClientRects; RANGE.md
 * § 7): for bytes [from, to) of Text node `node`'s data, one rect per
 * laid-out piece of the node's text that the bytes reach, measured over
 * the white-space-processed text, in CSS pixels of the viewport of the
 * page's document: x, y, width, height into `out[4*i]`, up to `cap` rects;
 * the count there is. `from == to` asks for the zero-width rect at that
 * point. 0 for a node with no laid-out text. The same contract as the
 * geometry provider: a current layout, no JS, cost recorded. */
typedef size_t (*os64_dom_text_rects_provider_t)(void *opaque, const os64_html_node_t *node, size_t from,
                                                 size_t to, double *out, size_t cap,
                                                 os64_dom_geometry_stats_t *cost);
void os64_dom_set_text_rects(os64_dom_t *dom, os64_dom_text_rects_provider_t provider, void *opaque);

/* What making the style current cost, added to os64_dom_geometry_stats. */
void os64_dom_computed_cost(os64_dom_computed_t *out, uint64_t layouts, uint64_t elapsed_us);
/* NULL removes it; a declaration's read then throws InvalidStateError for
 * an element in the document, and reads "" for a pseudo-element or an
 * element outside it. Install outside callbacks. */
void os64_dom_set_computed(os64_dom_t *dom, os64_dom_computed_provider_t provider, void *opaque);

/* INNERTEXT'S FACTS (HTML § 3.2.7; dom/text_style.h): a few facts about an
 * element's style, which innerText's walk asks of every element it passes
 * and checkVisibility of the element and, for opacity, its flat-tree
 * ancestors. getComputedStyle's provider would answer, but writes every
 * property as text; this one writes a few numbers. NULL removes it:
 * innerText then answers textContent, as a browser without CSS does, and
 * checkVisibility false. Install outside callbacks. */
void os64_dom_set_text_style(os64_dom_t *dom, os64_dom_text_style_provider_t provider, void *opaque);

/* The generation of the style those facts come from (dom/text_style.h),
 * which keys the focus step: with one, a step finding neither the
 * document nor the style moved asks the host nothing; with none, a step
 * judges the focused element every time it runs. NULL removes it. Install
 * outside callbacks. */
void os64_dom_set_style_generation(os64_dom_t *dom, os64_dom_style_generation_t generation, void *opaque);

/* HISTORY (HTML § The History interface; MODERN_WEB.md § Slice 1b): the
 * session's entries are the host's, and a script reaches them through
 * these. The state a script leaves with an entry is JSON text: what JSON
 * can carry of a structured clone (null, booleans, finite numbers but -0,
 * strings, arrays without holes and plain objects of them; `undefined` in
 * an object is left out, as JSON leaves it, and in an array it is null),
 * anything else a DataCloneError, and at most OS64_DOM_STATE_MAX bytes, a
 * QuotaExceededError past that.
 *
 * TWO MEBIBYTES, because sites keep real data there: a photo site's search
 * page leaves the list of every photo it has loaded with the entry (about
 * 125 KiB after one click, measured in Firefox), and a script whose
 * pushState throws stops in the middle of the click it was handling. The
 * limit is what bounds a session's history: WAY_HISTORY_MAX entries of it.
 * Other browsers allow more (Firefox 16 MiB): DIVERGENCES. */
#define OS64_DOM_STATE_MAX ((size_t)2 * 1024 * 1024)
typedef struct {
    /* pushState (push) or replaceState: the session's current entry
     * becomes `url` (absolute, and a URL the document may rewrite its own
     * to, which the binding has checked) with `state`, `length` bytes of
     * JSON (NULL for null; copied), and when `push` the entry that was
     * current stays behind it. No event, whatever the fragment did. False
     * when the host could not (no memory): QuotaExceededError, and nothing
     * changed. If the callback retires the document, the binding refuses
     * local completion with SecurityError, irrespective of this result. */
    bool (*update)(void *opaque, const char *url, const char *state, size_t length, bool push);
    /* A fragment navigation the document's script asked for (location.hash
     * =, or an address that differs from the document's only in its
     * fragment): the host adds the entry `url` (replaces the current one
     * when `replace`), scrolls to its fragment, and owes hashchange when
     * the fragment moved (os64_dom_history_event). On true the binding
     * makes `url` the active document's address and null its state, and fires
     * popstate itself, inside the script that asked (HTML § Navigate to a
     * fragment, whose "update document for history step application"
     * fires it then and there). False when the host could not: nothing
     * changed, and the binding asks for the address as a navigation
     * instead (os64_dom_take_navigation). Retirement during the callback
     * prevents local completion and fallback navigation. */
    bool (*fragment)(void *opaque, const char *url, bool replace);
    /* history.length: the entries in the session. */
    uint32_t (*length)(void *opaque);
    void *opaque;
} os64_dom_history_t;
/* Copied; NULL removes it, after which an active document's pushState and
 * replaceState change only the document's own address and state, a fragment
 * navigation is an ask (os64_dom_take_navigation), and history.length reads 1. The
 * callbacks are owner-thread, inside a script's task: they must not enter
 * JS. Install outside callbacks. A callback may mark retirement; its opaque
 * storage must remain valid until the provider loan has ended. */
void os64_dom_set_history(os64_dom_t *dom, const os64_dom_history_t *history);
/* The session moved to another entry of this document without a fetch: a
 * traversal (Back, Forward, history.go) or a fragment navigation the host
 * began (a link to `#x`). The document's address becomes `url`, its state
 * `length` bytes of the JSON the host kept (NULL for null), read the next
 * time history.state is. Nothing is dispatched: the host follows with
 * os64_dom_history_event. False on an inactive document or no memory, with
 * nothing changed; it is the step of a move that can fail, so a host calls
 * it before its own entries move and moves them only on true, or the window
 * would show one address while the page's scripts read another. Owner thread,
 * outside JS. */
bool os64_dom_history_moved(os64_dom_t *dom, const char *url, const char *state, size_t length);
/* The document's current entry and its state, named: a new name at every
 * state update, fragment navigation and move. A host takes it when it owes
 * a popstate, so the event knows whether its entry is still the current
 * one. 0 for a NULL binding. */
uint64_t os64_dom_history_entry(const os64_dom_t *dom);
/* One of the history's events as the host OWED it: what it carries is
 * captured then, not read when it runs, since other moves may come
 * between. */
typedef struct {
    bool hashchange;
    /* hashchange: the document's address before and after the move it was
     * owed for. */
    const char *old_url, *new_url;
    /* popstate: the state of the entry it was owed for, `length` bytes of
     * NUL-terminated JSON (NULL for null), and that entry's name
     * (os64_dom_history_entry) when it was owed. While that entry is still
     * the current one the event's state is history.state itself; after,
     * it is read from this JSON. */
    const char *state;
    size_t length;
    uint64_t entry;
} os64_dom_history_event_t;
/* `popstate` or `hashchange` at window, as one task. OK with nothing run
 * when the document is retired, modern is off or nothing could hear it;
 * BAD_ARGUMENT for a hashchange without both addresses, or a length with no state. */
os64_js_status_t os64_dom_history_event(os64_dom_t *dom, const os64_dom_history_event_t *event,
                                        os64_js_outcome_t *outcome);
/* Whether the page set history.scrollRestoration to "manual": the host
 * then leaves the scroll where it is when it traverses to another entry
 * of this document. */
bool os64_dom_history_manual(const os64_dom_t *dom);

/* Owner-thread only, outside JS callbacks. Idempotent; NULL is a no-op.
 * Drain closes bindings and releases C-retained JS values even when libjs
 * has entered a sticky failed state. It first commits each storage area's
 * changes to its provider, the last of a page's commits. Native
 * records remain alive through engine finalizers; os64_dom_free releases
 * their native node holds.
 * The required order is drain, os64_js_destroy (or destroy_report), then
 * os64_dom_free, followed by model/state/document teardown. */
void os64_dom_drain(os64_dom_t *dom);
void os64_dom_free(os64_dom_t *dom);

/* Native bytes remain measurable after drain. Registry count is the number
 * of C-retained engine values; it becomes zero on drain. NULL answers zero. */
size_t os64_dom_bytes(const os64_dom_t *dom);
size_t os64_dom_registry_count(const os64_dom_t *dom);
/* The records a host's every-turn checks have visited since the binding was
 * made: the wrapped image elements os64_dom_image_event polled and the
 * canvases os64_dom_canvas_visit_damage looked at (canvas.h). A host
 * subtracts two readings for a span. NULL answers zero. */
uint64_t os64_dom_checks_visited(const os64_dom_t *dom);
/* WHAT THE WRAPPERS OF NODES HOLD, for a census of who holds the detached
 * (yonder's record): of the node wrappers on this binding's own registry
 * (in a cluster, another member's wrappers are on that member's),
 * those whose node is in the document's tree, a shadow tree included
 * (`connected`), and the rest (`elsewhere`: detached, a template's
 * contents, another document's), and of the rest how many only the
 * registry references (`elsewhere_only_ours`: the object's reference
 * count is 1, so no script, no other engine value and none of the
 * binding's own holders, a view or a queued record, holds it). The
 * nodes of the rest go to `out`, up to `cap` of them; the answer is how
 * many there were. Each wrapper holds its node (os64_html_hold) for as
 * long as it is on the registry.
 * Also the live collections' records: `collections`, of which
 * `collections_script` are the script's (made for one call, not kept by
 * a record), and `collections_dead`, the script's whose objects are gone
 * and that wait to be freed with their holds. */
typedef struct {
    size_t wrappers, connected, elsewhere, elsewhere_only_ours;
    size_t collections, collections_script, collections_dead;
} os64_dom_wrappers_t;
size_t os64_dom_wrappers(const os64_dom_t *dom, const os64_html_node_t **out, size_t cap, os64_dom_wrappers_t *counts);
/* WHAT os64_dom_bytes HOLDS, by kind (MEMORY_CENSUS.md § 4): every block
 * the binding charges carries the kind of thing it was made for, and these
 * are the live bytes, live blocks and blocks ever made of each. The kinds
 * sum to os64_dom_bytes. `other` is what no kind claims, counted like the
 * rest so the unclaimed share is itself a number. */
typedef enum {
    OS64_DOM_MEM_OTHER,
    OS64_DOM_MEM_WRAPPER,     /* a node wrapper's record (its object is the engine's) */
    OS64_DOM_MEM_RETAINED,    /* any other value the binding holds for script */
    OS64_DOM_MEM_EXTRA,       /* the rarely needed half of a wrapper's or value's record */
    OS64_DOM_MEM_LISTENER,    /* event listeners */
    OS64_DOM_MEM_ATTR,        /* Attr records and attribute maps */
    OS64_DOM_MEM_COLLECTION,  /* live collections and their snapshots */
    OS64_DOM_MEM_MUTATION,    /* mutation observers, registrations and records */
    OS64_DOM_MEM_INTERSECTION,/* intersection observers, targets and entries */
    OS64_DOM_MEM_RESIZE,      /* resize observers */
    OS64_DOM_MEM_CUSTOM,      /* custom element definitions and reactions */
    OS64_DOM_MEM_RANGE,       /* live ranges */
    OS64_DOM_MEM_TIMER,       /* timers */
    OS64_DOM_MEM_URL,         /* URL and URLSearchParams state */
    OS64_DOM_MEM_TEXT,        /* text the binding copies out: content, encodings */
    OS64_DOM_MEM_AUDIO_SAMPLES,
    OS64_DOM_MEM_NAMES,       /* the Window's name index */
    OS64_DOM_MEM_KINDS
} os64_dom_mem_kind_t;
typedef struct {
    size_t bytes, blocks;
    uint64_t made;
} os64_dom_mem_t;
/* The kind's name as the census prints it ("wrapper"); "?" past the enum. */
const char *os64_dom_mem_kind_name(os64_dom_mem_kind_t kind);
/* One kind's counters; all zero for NULL or a kind past the enum. */
os64_dom_mem_t os64_dom_memory(const os64_dom_t *dom, os64_dom_mem_kind_t kind);
/* Canvas bitmaps, which the binding keeps apart from os64_dom_bytes under
 * their own cap. NULL answers zero. */
size_t os64_dom_canvas_bytes(const os64_dom_t *dom);
/* The bytes the page keeps outside the engine now (responses' and Blobs'),
 * against max_body_bytes, and how many responses failed since the binding
 * was made because their bytes could not be kept: past that bound, or the
 * process had no memory. NULL answers zero. */
void os64_dom_body_stats(const os64_dom_t *dom, size_t *held, uint64_t *refused);

/* EVENTS. The host dispatches at a node, or at window when node is NULL
 * (`load`, whose target reads as the document). One TASK: libdom opens it,
 * builds the Event, runs each listener as one os64_js_call followed by a
 * microtask checkpoint, settles what they left owed (window's error and
 * rejection events, as os64_dom_script_ended says), and closes it. A
 * listener that throws is reported and the next one runs; a sticky failure
 * ends the dispatch. The outcome is the task's: its first exception or
 * unhandled rejection (the rejections after it told to options.failed), else a reported error
 * from a nested dispatch, else OK; a sticky status means the runtime is
 * finished with. *prevented answers whether the default action is cancelled.
 * Owner thread, between tasks. Costs no engine entry when listens() says no.
 * A dispatch that moves the document's readiness (os64_dom_readiness_after)
 * moves it first, whether or not anything listens to the event itself, and
 * with the Modern Web switch on fires readystatechange at the document as
 * a task of its own just before it, the two outcomes folded into one (the
 * first failure, a sticky one over one that is not); a sticky outcome of
 * readystatechange's ends the dispatch there. */
os64_js_status_t os64_dom_dispatch(os64_dom_t *dom, const os64_html_node_t *node,
                                   const os64_dom_event_t *event, bool *prevented,
                                   os64_js_outcome_t *outcome);
/* The rule a dispatch folds two outcomes into one by, for a host that runs
 * a dispatch inside a task of its own (a script element's load, after the
 * script ran): `from` replaces `into` when `into` is OK, or when `from` is
 * sticky and `into` is not; an OK or MORE_JOBS `from` changes nothing. */
void os64_dom_outcome_fold(os64_js_outcome_t *into, const os64_js_outcome_t *from);
/* THE FOCUS (docs/design/pending/FOCUS.md): the element focused in the
 * binding's window document, or NULL for none (borrowed; NULL for a NULL
 * or closed binding too). A script's focus() and blur() move it in the
 * call; the host follows it after the task (the FOCUS and BLUR asks). */
const os64_html_node_t *os64_dom_focused(os64_dom_t *dom);
/* How a person moved the focus (os64_dom_focus_at). KEY: to `node` itself,
 * as Tab or a widget taking the focus does (a focusable element of the
 * window's document, or the element a shadow root that delegates focus
 * gives it to). LET_GO: away from `node`, if it is the one focused, as the
 * window's view taking the focus from a widget does. POINTER: a primary
 * press nobody cancelled at `node`, which focuses its nearest focusable
 * inclusive ancestor in the flat tree, or, with none, lets the focused
 * element go; `node` may be NULL, a press on no element. The host names
 * an element it shows (its hit, or a shown widget's element), so `node`
 * is not asked whether it is rendered and visible; an ancestor the press
 * climbs to and a shadow root's delegate are asked. */
typedef enum {
    OS64_DOM_FOCUS_KEY,
    OS64_DOM_FOCUS_LET_GO,
    OS64_DOM_FOCUS_POINTER
} os64_dom_focus_how_t;
/* A person's move of the focus, `how` at `node`, as one task of the
 * page's. The steps are HTML's, with `change`, `blur`, `focusout`, `focus`
 * and `focusin` in Chrome's order. A move that changes nothing runs no
 * task. `*ran` says whether one ran, which is when `outcome` is the
 * task's. */
os64_js_status_t os64_dom_focus_at(os64_dom_t *dom, const os64_html_node_t *node, os64_dom_focus_how_t how,
                                   bool *ran, os64_js_outcome_t *outcome);
/* The window's focus already stands at `node` (an element of the binding's
 * window document a person could focus): the binding takes it as its
 * focused element with no events, no task and no ask, so a binding made
 * after the person focused a field answers activeElement with it. It asks
 * no `commit`: the value a field's `change` is judged against is the one
 * the host kept when its focus reached the field. True when it took it;
 * false leaves the binding's focus as it was. A binding's first word on
 * the focus clears the bits os64_dom_focus_bare wrote, whatever it
 * answers. */
bool os64_dom_focus_adopt(os64_dom_t *dom, const os64_html_node_t *node);
/* A key the window took for the page (a keydown, a modifier alone, typing
 * into a widget; not one typed into the window's own controls): the
 * binding's document's last focus is no longer a press's, so its focused
 * element shows its ring from this key and a script's focus() there shows
 * one (`:focus-visible`, FOCUS.md § 6). Each document keeps its own. */
void os64_dom_key_seen(os64_dom_t *dom);
/* The window's word on whether the binding's document has the system's
 * focus (the window holds it and the keyboard is in this document), true
 * until the host says otherwise; a host tells a binding born without it
 * before anything is focused there, which runs no task. Without it the
 * focused element keeps `:focus-within` and loses `:focus` and
 * `:focus-visible`, and the focus events wait: a change sends the focused
 * element's `focus` and `focusin` (a gain) or `blur` and `focusout` (a
 * loss) as one task, `*ran` saying whether one ran. hasFocus() does not
 * read it: it is the host's `focus` answer, which the host keeps to the
 * same word. */
os64_js_status_t os64_dom_window_focus(os64_dom_t *dom, bool has, bool *ran, os64_js_outcome_t *outcome);
/* The window's word as the binding holds it (os64_dom_window_focus's
 * last, true before any), so a host can tell a word that would change
 * nothing without beginning a task for it. False for no binding. */
bool os64_dom_window_has_focus(const os64_dom_t *dom);
/* A document with no binding, whose focus is the window's alone: its
 * focus state bits written for `node` (NULL: no element) as a person's
 * focus of it writes them, `:focus` and `:focus-visible` only while
 * `window` (the window's word, as os64_dom_window_focus takes it), and
 * `:focus-visible` when `pointer` is false or the element takes typing.
 * `pointer` is the host's press flag as a binding keeps its own: true when
 * the last focus was made by a press that focused an element and no key
 * the page has came since, so a key lights the ring on a pressed button.
 * Every other focus bit in the document's tree is cleared; one that stands
 * already is not written again. A binding
 * made for the document later starts from none of them
 * (os64_dom_focus_adopt). */
void os64_dom_focus_bare(const os64_html_document_t *doc, const os64_html_node_t *node, bool pointer, bool window);
/* The focus's part of the rendering update, after the frame callbacks: a
 * focused element that is no longer focusable (made disabled, hidden or
 * inert) is let go with its `blur` and `focusout`, and a removal no
 * script's verb answered is answered, as one task (`*ran`); one that stays
 * has :focus-within recorded again along the flat tree as it stands. It
 * judges again only when the document moved beyond its state bits or the
 * style generation moved (os64_dom_set_style_generation). */
os64_js_status_t os64_dom_focus_step(os64_dom_t *dom, bool *ran, os64_js_outcome_t *outcome);
/* Whether the focus step has work for the next rendering update: a removal
 * to answer, or a focused element whose document or style moved since the
 * step last judged it, in a binding that can run a task now. The host asks
 * for the display's next frame while it does, since a page whose focused
 * field a timer disables may ask for none otherwise. */
bool os64_dom_focus_step_owed(os64_dom_t *dom);
/* AUTOFOCUS (HTML's autofocus candidates, FOCUS.md § 4): the binding
 * keeps the elements inserted into its window document with an
 * `autofocus` attribute, in order: its share of its top-level document's
 * list, which the host makes one with the other documents' and whose
 * processed flag the host keeps. Owed: some are waiting, the share is
 * open and the binding can run a task now; the host asks for the
 * display's next frame while one is owed, since nothing else may. The
 * flush, at the rendering update, comes after the host has
 * asked HTML's questions of the top-level document and of this document's
 * ancestors: the first candidate still in the tree that can be focused is
 * found (`*took`, which is the host's word to set its processed flag),
 * the share emptied, and the candidate focused as a script's focus()
 * focuses it, in a task (`*ran`); one gone or not focusable is passed
 * over. DROP empties the share and leaves it open (this tree's flush may
 * not take it: a document of another origin above it, a target element);
 * CLOSE empties it and takes no more (the tree's flush is done). */
bool os64_dom_autofocus_owed(const os64_dom_t *dom);
os64_js_status_t os64_dom_autofocus_flush(os64_dom_t *dom, bool *took, bool *ran, os64_js_outcome_t *outcome);
void os64_dom_autofocus_drop(os64_dom_t *dom);
void os64_dom_autofocus_close(os64_dom_t *dom);
/* How many listeners and event handlers the host's dispatches have called
 * since the binding was made: read before and after a dispatch, it says
 * whether anything heard it, where os64_dom_listens says only that
 * something on the page listens for the type. 0 for NULL. */
uint64_t os64_dom_listener_calls(const os64_dom_t *dom);
/* A person's submission of `form`, by `submitter` (a submit button, or NULL
 * for none), as one task: HTML's interactive constraint validation (§
 * 4.10.21.3, the form submission algorithm), which the host asks BEFORE it
 * fires submit. Unless
 * the submitter's formnovalidate or the form's novalidate says not to, each
 * invalid control the form owns gets an `invalid` event, and the first
 * whose event nobody cancelled is reported (OS64_DOM_ACTIVATE_REPORT).
 * `valid` false means the host submits nothing. With the Modern Web switch
 * off, or with validation skipped, it is true and no task runs (`ran`
 * false): with the switch off the model judges the submission alone, and
 * a submission novalidate or formnovalidate skips is judged by nobody.
 * Owner thread, between tasks. */
os64_js_status_t os64_dom_form_validate(os64_dom_t *dom, const os64_html_node_t *form,
                                        const os64_html_node_t *submitter, bool *valid, bool *ran,
                                        os64_js_outcome_t *outcome);
/* The sentence the last report (OS64_DOM_ACTIVATE_REPORT) gave for `node`,
 * into `out` (truncated to `cap`, terminated): the control's validation
 * message, judged with the page's engine, which a pattern needs. False,
 * and `out` empty, when the last report was not of `node`. */
bool os64_dom_report_message(const os64_dom_t *dom, const os64_html_node_t *node, char *out, size_t cap);
/* HTML's readiness as a dispatch of the host's leaves it: load at window
 * (node NULL) moves it to COMPLETE; anything else leaves `now` as it is.
 * Pure, and the one copy of the rule: os64_dom_dispatch moves the binding's
 * readiness by it, and a host that makes its binding late (a page's first
 * script after its load) keeps the readiness it hands over by it. */
os64_dom_readiness_t os64_dom_readiness_after(os64_dom_readiness_t now, const os64_html_node_t *node,
                                              const char *type);
/* The window's document has been parsed: LOADING moves to INTERACTIVE, and
 * with the Modern Web switch on readystatechange fires at the document, as
 * one task whose outcome is `outcome`. It is a call of its own and no
 * dispatch's, because the document's deferred scripts run after it and
 * before DOMContentLoaded. True when the readiness moved; one past LOADING
 * moves nothing. Owner thread, between tasks. */
bool os64_dom_interactive(os64_dom_t *dom, os64_js_outcome_t *outcome);
/* The window's document ABORTED (HTML's "abort a document", as Chrome 159
 * makes it: the frames-f3 kit's chrome_f315.txt): its readiness moves to
 * COMPLETE and its navigation timing entry counts as queued, so a
 * buffered observe() made later is handed it, while an observer already
 * registered is told nothing (rows kp, kp2). Fires nothing: the
 * readystatechange the move owes is the host's to dispatch, as an event
 * at the document that finds the readiness already moved. True when the
 * readiness moved; one already COMPLETE moves nothing. Asks no delivery
 * state, since the readiness is the document's: a departed binding moves
 * too. Owner thread, outside JS callbacks. */
bool os64_dom_abort(os64_dom_t *dom);
/* THE WINDOW'S DOCUMENT IS BEING LEFT (HTML § 7.4.6.4, "unload a document"):
 * from this call to its retirement its listeners hear pagehide,
 * visibilitychange and unload, which the host dispatches, and what HTML's
 * unload counter closes is closed (Chrome 159, the frames-f3 kit's
 * workerscope/leave/c1.txt): alert, confirm and prompt answer at once and
 * show nothing; window.open answers null; a synchronous XMLHttpRequest is a
 * NetworkError, not sent; document.open, write and close, and every ask for
 * a navigation of this window (location, history, a link, a form) do
 * nothing; pushState and replaceState change this document alone, the
 * session having gone on. A request that does start outlives its page
 * (os64_dom_request_t.outlives), whatever its kind: the page has no other
 * way to send anything from here. Owner thread, outside JS callbacks. */
void os64_dom_leaving(os64_dom_t *dom);
/* What document.visibilityState ("visible" or "hidden") and hidden answer
 * from now on, for the window's document. Fires nothing: visibilitychange,
 * at the document, is the host's to dispatch. Owner thread, outside JS
 * callbacks. */
void os64_dom_set_hidden(os64_dom_t *dom, bool hidden);
/* document.currentScript (HTML § Document.currentScript): the classic script
 * element the host is about to run, set before it runs and set back to
 * NULL after it and the microtask checkpoint that ends its run. A script
 * the binding runs inside a verb (options.script_connected) is set and set
 * back by the binding, to whatever was current before it. The binding
 * holds the node while it is set. A node that
 * is not of the binding's arena, or not an element, sets nothing. Owner
 * thread, outside JS callbacks. */
void os64_dom_set_current_script(os64_dom_t *dom, const os64_html_node_t *script);
/* Whether anything on the page could hear `type`: a listener, a handler
 * property, or an on<type> content attribute in the document. O(1) unless the
 * tree moved since the last answer, when the attributes are counted again.
 * The types counted are the binding's event kinds (libdom's internal.h
 * names them and who fires each); any other type is not counted and
 * answers true. animationstart, animationend, animationiteration and
 * transitionend answer for their legacy webkit twins too
 * (webkitAnimationStart and the rest): a trusted event of one is heard by
 * its twin's name where nothing hears it by its own, so the twin's
 * listener makes it worth making. */
bool os64_dom_listens(os64_dom_t *dom, const char *type);
/* A set of the event types os64_dom_listens counts, a bit each: GCC's
 * 128-bit integer, so `&` and `|` and a test against 0 work on it as on
 * any integer. */
__extension__ typedef unsigned __int128 os64_dom_handler_mask_t;
/* Which event types the document's on<type> content attributes name, each
 * counted where it is a handler (a window-only one, popstate's say, on a
 * body alone), as a mask os64_dom_handler_bit reads: the walk
 * os64_dom_listens counts with.
 * It needs no runtime, so a host can ask before making one. It knows no
 * binding, so it names the Modern Web arc's types whatever the switch
 * says; os64_dom_listens counts them only with the switch on. */
os64_dom_handler_mask_t os64_dom_handler_attributes(const os64_html_document_t *doc);
/* The bit for `type` in that mask; 0 for a type no attribute can name
 * (DOMContentLoaded; readystatechange, visibilitychange and
 * prerenderingchange, whose handlers are the document's IDL properties
 * alone; or one outside the types os64_dom_listens counts). */
os64_dom_handler_mask_t os64_dom_handler_bit(const char *type);

/* THE ORDER OF THE QUEUED TASKS (MODERN_WEB.md § The order of the
 * queued tasks): a page's messages and its timers run in the order they
 * were queued, as other browsers run them, and no clock says which was
 * first, since two can share its reading. Each queued task has a number: a
 * message as it joins its window's queue, a timer without a delay as it is
 * set, one with a delay at the first look after it fell due, so behind
 * whatever was queued while it waited. A page that queues without end
 * therefore holds no timer for long: what it queues next is numbered behind
 * it.
 *
 * task_number gives the next number, one count for the whole program, from
 * any thread: a host numbers with it what it queues for a page itself (a
 * worker's message, another window's), as it queues it. task_due is the look:
 * which of the binding's own the host should fire next (message_fire's or
 * timer_fire's), and its number, to hold against the host's own queues: the
 * lowest runs. Custom element reactions owed (below) are a TIMER of number 0.
 * NONE's number is UINT64_MAX. Owner thread, between tasks. */
typedef enum { OS64_DOM_TASK_NONE, OS64_DOM_TASK_MESSAGE, OS64_DOM_TASK_TIMER } os64_dom_task_t;
uint64_t os64_dom_task_number(void);
os64_dom_task_t os64_dom_task_due(os64_dom_t *dom, uint64_t now, uint64_t *number);

/* TIMERS, in the host's clock (options.now_ms). next answers when one is next
 * due, a time gone by for one queued already, or UINT64_MAX with none; which
 * runs first is task_due's to say (above). fire runs AT MOST ONE timer, the
 * first queued once those due by now are, as one task, and answers whether
 * it ran one (outcome filled). An interval is re-armed before its callback,
 * so a callback that clears it wins. Custom element reactions owed (below)
 * come first: next answers 0 while any are, and fire runs them as its one
 * task. */
uint64_t os64_dom_timer_next(const os64_dom_t *dom);
bool os64_dom_timer_fire(os64_dom_t *dom, uint64_t now, os64_js_outcome_t *outcome);
/* Timers by where they were set, for the host's record of what each costs.
 * With the sites on, setTimeout and setInterval remember the function that
 * called them, by its name and where it was defined (a script's address,
 * or "the page" for an inline script's, or the engine's own name for code
 * that has neither, such as eval's; a native caller is "[native]"; then the
 * line and column): the first OS64_DOM_TIMER_SITES distinct ones each by
 * itself, any after them as one past the table. Off (the default) they
 * remember nothing and cost nothing. os64_dom_timer_site says the site of
 * the timer os64_dom_timer_fire ran last, as text that lives until the
 * sites are turned off or the table is let go (the dom freed, or its
 * timers dropped at departure, which leaves the sites off): NULL when the
 * last fire ran no timer (reactions, or nothing due), or ran one set while
 * the sites were off, or one the binding set for itself. Owner thread,
 * between tasks. */
#define OS64_DOM_TIMER_SITES 64
#define OS64_DOM_TIMER_SITE_TEXT 200
bool os64_dom_timer_sites(os64_dom_t *dom, bool on);
const char *os64_dom_timer_site(const os64_dom_t *dom);
/* The timers live now, and the timers armed while the sites were on (each
 * set, and each interval's re-arm before its callback) with the entries of
 * the due-ordered list those arms walked past to find their place: what
 * keeping the list in order costs as it grows. Zeroed for NULL. */
typedef struct {
    uint64_t live, arms, walked;
} os64_dom_timer_counts_t;
void os64_dom_timer_counts(const os64_dom_t *dom, os64_dom_timer_counts_t *out);

/* CUSTOM ELEMENT REACTIONS AND MUTATION RECORDS OWED
 * (docs/design/pending/CUSTOM_ELEMENTS.md, decision 6). A change made
 * between tasks, which is the parser's, can queue reactions (an element it
 * inserts, upgraded) and mutation records (an observer on the document) with
 * no microtask checkpoint coming to deliver them. They are OWED until the
 * host runs them: os64_dom_reactions_run runs both, the reactions first, as
 * one task named "custom element reactions" and answers whether it ran one
 * (outcome filled), false when none were owed. The host calls it at a
 * script's end tag, before the script is
 * prepared (HTML's checkpoint there), so a script sees the elements above
 * it upgraded and an observer can change what the script is. While any are
 * owed, os64_dom_timer_next answers 0 and os64_dom_timer_fire runs them as
 * its task: the backstop for a change no parser call made. Owner thread,
 * between tasks. */
bool os64_dom_reactions_owed(const os64_dom_t *dom);
bool os64_dom_reactions_run(os64_dom_t *dom, os64_js_outcome_t *outcome);
/* The first failure of the constructor `name` defines (its exception's
 * name and message, as the page's record says it), into out; false when
 * that name has no definition or its constructor has not failed. For the
 * host's census of FAILED elements. */
bool os64_dom_custom_failure(const os64_dom_t *dom, const char *name, char *out, size_t cap);
/* Whether the custom element definition `host`'s name has in `dom`'s
 * registry disables shadow roots (its disabledFeatures lists "shadow"),
 * as attachShadow refuses: what a document parse's declarative policy
 * asks (os64_html_declarative_t), the template on such a host then an
 * ordinary one. False for a NULL `dom`, for a host outside `dom`'s
 * document, and for a host no definition names. */
bool os64_dom_disables_shadow(os64_dom_t *dom, const os64_html_node_t *host);

/* A constructed sheet a tree has adopted (SHADOW_DOM.md § 12, D4b), or a
 * sheet whose rules a script changed: its key, the same for the sheet's
 * life and never another sheet's; its generation, which moves each time
 * its text or its rules change; and its text, valid until the sheet's next
 * change or the binding's free. A NULL text (length 0) is a sheet whose
 * rules a script changed and whose joined text could not be made for want
 * of memory: the host leaves the sheet out, as one it has no memory for,
 * and asks again at its next rebuild. No version moves for it; a sheet
 * left out waits for whatever next makes the host rebuild. `disabled` is the
 * sheet's disabled flag (CSSOM § 6.1): set, the sheet applies nowhere,
 * whatever another sheet with the same text does. An element's sheet no
 * script changed the rules of has os64_dom_sheet_disabled for it. */
typedef struct {
    uint64_t key, generation;
    const char *text;
    size_t length;
    bool disabled;
} os64_dom_adopted_sheet_t;
/* The sheets `root` — the document node or a shadow root — has adopted, in
 * the order its adoptedStyleSheets holds them: writes at most `cap` and
 * answers how many there are. A sheet whose rules a script has changed
 * (insertRule, deleteRule, a rule's selectorText or style) gives its rules'
 * texts joined, made here when they changed since last asked, or a NULL
 * text when they cannot be made, never the text it had before; an
 * unchanged sheet gives the text replace gave it ("" when empty, never
 * NULL). A change to a sheet a host reads (adopted by the document node or
 * a shadow root connected to it) moves the document's version
 * (os64_html_touch at the root), which is when to ask again; a made
 * document's adoptions move nothing, since no host reads them. */
size_t os64_dom_adopted(const os64_dom_t *dom, const os64_html_node_t *root, os64_dom_adopted_sheet_t *out,
                        size_t cap);
/* What a `style` element's sheet says once a script has changed its rules
 * (SHEET_RULES.md § 5): its key and generation as an adopted sheet's are,
 * and its rules' texts joined, which the host reads in place of the
 * element's text, or a NULL text when they cannot be made (never the
 * element's own text, which is what the sheet said before). False while no
 * script has changed them: the element's own text is the sheet then. A
 * change to a sheet a host reads (the element in the document or a shadow
 * tree connected to it) moves the document's version, which is when to ask
 * again; a made document's sheet moves nothing. For an
 * element whose `sheet` no script has read since its sheet was last made,
 * the answer costs one load of the node, so the host may ask for every
 * `style` at every rebuild. */
bool os64_dom_sheet_text(const os64_dom_t *dom, const os64_html_node_t *node, os64_dom_adopted_sheet_t *out);
/* Whether a `style` or `link` element's sheet has its disabled flag set
 * (CSSOM § 6.1): the host leaves the sheet, and every sheet it imports, out
 * of the cascade, and keeps what it fetched and parsed. Setting or clearing
 * the flag of a sheet a host reads moves the document's version, which is
 * when to ask again. A link's `disabled` ATTRIBUTE is another thing: a link
 * with it names no sheet. It costs what os64_dom_sheet_text costs. */
bool os64_dom_sheet_disabled(const os64_dom_t *dom, const os64_html_node_t *node);
/* The document's version when `link`'s `disabled` attribute was last taken
 * off, 0 if it never was: a host that asked for the link's sheet before
 * that version asks for it again, as HTML does, and tells the link again.
 * With no memory to keep it the link reads as never enabled. */
uint64_t os64_dom_link_enabled(const os64_dom_t *dom, const os64_html_node_t *link);
/* How many nodes define's searches for elements to upgrade have visited,
 * so the page's record says what defining cost. */
uint64_t os64_dom_custom_visits(const os64_dom_t *dom);

/* POSTED MESSAGES (HTML § 9.3.3; MODERN_WEB.md § P2b): what the page's
 * window.postMessage queued, one task each, oldest first, and the
 * binding's own tasks that ride the same queue (a FileReader's read,
 * BLOB_URLS.md decision 10). next answers when the oldest was queued on
 * the host's clock (options.now_ms), or UINT64_MAX with none: how long it
 * has waited, not its turn, which os64_dom_task_due says. fire runs AT MOST
 * ONE as one task, a `message` (or `messageerror`) at window or the binding's
 * own task, and answers whether it ran one (outcome filled). A message
 * whose targetOrigin the document does not have, or that nothing could
 * hear, is dropped without a task, and the next is tried, unless a timer
 * was queued before it (whose task may add a listener for it): then fire
 * answers false and leaves it. fire_until tries none past one dropped that
 * is numbered after `before` either: the first of what the host itself holds
 * for the page, whose task may add the listener too (UINT64_MAX for none).
 * A message a message's task posts is queued behind it. kind names the
 * source of the task the last fire ran, for the host's record ("message",
 * "file reading"), NULL before any. Owner thread, between tasks. */
uint64_t os64_dom_message_next(const os64_dom_t *dom);
bool os64_dom_message_fire(os64_dom_t *dom, os64_js_outcome_t *outcome);
bool os64_dom_message_fire_until(os64_dom_t *dom, uint64_t before, os64_js_outcome_t *outcome);
const char *os64_dom_message_kind(const os64_dom_t *dom);

/* A FRAME'S TIME, for the two frame steps below: the instant the host's frame
 * is for (its display's blank) on the host's microsecond clock (now_us).
 * One later than the clock reads now is taken as now, so a frame's time
 * never passes what performance.now() reads inside it, and one before the
 * document's time origin is taken as the origin; OS64_DOM_FRAME_NOW asks
 * for the clock now. The document timeline never goes back: a frame
 * earlier than the time it holds (a script read it first) keeps that time,
 * and the callbacks' timestamp is the timeline's. That the host's frames
 * never go back is the host's to keep. */
#define OS64_DOM_FRAME_NOW UINT64_MAX

/* Animation callbacks: next is when the oldest waiting request was made, on
 * the host's millisecond clock (UINT64_MAX when empty): a request is ready
 * for the host's next frame, and the host paces, one batch to a frame of
 * its display. fire runs one due snapshot in request order, with one shared
 * timestamp — the document timeline's time at the frame (`frame_us`,
 * above) — and runtime budget, checkpointing after each callback. Requests
 * made during it wait for another frame, ready from the batch's end;
 * cancellations apply immediately. A late or long batch makes one
 * successor ready, never a debt of missed frames. The host calls between
 * tasks on its rendering step, suppresses frames while covered, and
 * presents once after the batch, yielding to input before another. */
uint64_t os64_dom_animation_next(const os64_dom_t *dom);
bool os64_dom_animation_fire(os64_dom_t *dom, uint64_t now, uint64_t frame_us, os64_js_outcome_t *outcome);

/* WEB ANIMATIONS (Web Animations 1; WEB_ANIMATIONS.md). The update step is
 * HTML's "update animations and send events": it samples the document
 * timeline's time at the frame's (`frame_us`, above), runs each animation's pending play and pause tasks,
 * updates their finished states, brings each CSSAnimation the style's
 * changes and cancels one whose CSS animation went, works out the CSS
 * animation events owed (os64_dom_set_css_animations), removes the
 * filling animations later ones replace (Web Animations 1 § 5.5),
 * dispatches the playback and CSS animation events queued since the last
 * step in the order they happened, as one task, and lets go of the
 * animations that can change nothing more. next answers when a step is due
 * on the host's clock, which paces one step to a frame of its display: at
 * once while a script animation or CSSAnimation has work (a pending task, running, an event, a script that read the
 * timeline, something to let go of, one that finished since the last look
 * for replaced ones), or the host's CSS animations moved while a
 * CSSAnimation or a CSS animation event's listener cares, or such a
 * listener came or went; else when a listened-for CSS animation next
 * crosses a boundary — or UINT64_MAX for none of these. The host runs it
 * on its rendering step, before the frame callbacks; update answers
 * whether it ran (outcome filled). Owner thread, between tasks. */
uint64_t os64_dom_web_animations_next(os64_dom_t *dom);
bool os64_dom_web_animations_update(os64_dom_t *dom, uint64_t now, uint64_t frame_us,
                                    os64_js_outcome_t *outcome);

/* What libflow reads (its env's script_effects, flow.h): the effects whose
 * target is `node` in composite order, `*out` pointing at their count of
 * them, 0 with `*out` NULL for none. The array is the binding's, good
 * until the next call; each effect (garb/timing.h) until the host
 * releases its generation. A layout tree keeps effects past the call, so
 * a host MARKS each tree it builds with the generation current then
 * (effects_mark answers it) and RELEASES, whenever trees go, everything
 * buried before the oldest generation still held: the keyframes of an
 * effect that was collected, or that setKeyframes gave new ones, are freed
 * by release, and remaining data at native binding/cluster free. Explicit
 * clusters share generations and retain retired data until the oldest borrowing
 * host advances. Release with UINT64_MAX when that host has no trees left;
 * all hosts must release their trees before cluster_free. */
struct garb_effect;
int32_t os64_dom_script_effects(os64_dom_t *dom, const os64_html_node_t *node,
                                const struct garb_effect *const **out);
uint64_t os64_dom_effects_mark(os64_dom_t *dom);
void os64_dom_effects_release(os64_dom_t *dom, uint64_t oldest);
/* Whether the binding holds any effect a tree may still read — after
 * os64_dom_drain, every one is buried: a host that frees the binding while
 * such a tree stands must keep it (drained, its engine gone) until the
 * tree goes. */
bool os64_dom_effects_held(const os64_dom_t *dom);

/* CSS ANIMATIONS as a script sees them (CSSAnimation and the CSS animation
 * events; WEB_ANIMATIONS.md § 3): the host keeps them, and answers for
 * every one the document's style names, a canceled or finished one
 * included. Each has an id, the same while it lives and never 0; its
 * element; its animation-name (good until the next count);
 * its clock on now_ms's — while `paused` the local time it holds, else
 * the time its local time was 0 at and its rate (local time = (now -
 * start_ms) * rate), and a `canceled` one applies nothing;
 * animation-play-state as its style gives it; and its timing as its style
 * gives it, `direction` and `fill` garb/timing.h's garb_direction_t and
 * garb_fill_t. */
typedef struct {
    uint64_t id;
    const os64_html_node_t *element;
    const char *name;
    size_t name_len;
    bool paused, canceled;
    double start_ms, hold_ms, rate;
    bool style_paused;
    double duration_ms, delay_ms, iterations;
    int32_t direction, fill;
} os64_dom_css_animation_t;
/* A CSS transition as its events see it (TRANSITIONS.md §§ 7, 8): an id,
 * the same while it lives, never 0, and above every id the host listed
 * before it was made for the same document (the first step that hears a
 * listener tells the records a step listed from those made since by it);
 * its element; its longhand's name (good until the next count); its state
 * as recorded, so a running one past its end still says RUNNING and its
 * clock tells; whether the host has settled it (a frame's time passed its
 * end or its cancel and the frame's step listed it so, or no step was owed
 * that frame, as none is while nobody listens; a listener that comes after
 * hears nothing of it), after which it goes at the host's next layout;
 * when the style change event that made it was; whether that
 * event made it finished (the host's animations off: it ran at once);
 * whether it has a start (none while pending, nor for one cancelled then)
 * and its clock as an animation's is given, which its CSSTransition may
 * have driven (local time = (now - start_ms) * rate, or hold_ms while
 * `paused`); its delay, its active duration, its timing function as the
 * computed style writes it (`easing` has room for the longest, a
 * `cubic-bezier()` whose y controls the parser held to GARB_EASING_Y_MAX,
 * each number written to six significant digits and twenty decimals at
 * most (garb_css_number); `linear()` is not read), and when it was
 * cancelled. Every time is on now_ms's clock. */
enum { OS64_DOM_TRANSITION_PENDING, OS64_DOM_TRANSITION_RUNNING, OS64_DOM_TRANSITION_FINISHED,
       OS64_DOM_TRANSITION_CANCELLED };
typedef struct {
    uint64_t id;
    const os64_html_node_t *element;
    const char *property;
    size_t property_len;
    int32_t state;
    bool settled, born_finished, started, paused;
    double made_ms, start_ms, hold_ms, rate, delay_ms, active_ms, cancel_ms;
    char easing[160];
} os64_dom_css_transition_t;
typedef struct {
    /* How many there are, in composite order, the style made current first
     * when `current` (a script asked: getAnimations); else as the page
     * shows them. */
    int32_t (*count)(void *opaque, bool current);
    /* The i'th of them as count last answered; false past them. */
    bool (*at)(void *opaque, int32_t i, os64_dom_css_animation_t *out);
    /* A script drives `id` from now on: its clock is the one given (as
     * `at` reads it), shown at once, and animation-play-state no longer
     * moves it — the binding answers that property's changes itself. A
     * transition's id is driven by its CSSTransition, and its cancel
     * gives, in start_ms and hold_ms, when it was made and the local time
     * reached then (TRANSITIONS.md § 7, A script's CSSTransition). False
     * when no animation has that id. */
    bool (*drive)(void *opaque, uint64_t id, bool paused, bool canceled, double start_ms, double hold_ms,
                  double rate);
    /* A number that moves whenever what count and at answer may have
     * changed other than by drive (a layout the page shows). */
    uint64_t (*version)(void *opaque);
    void *opaque;
    /* The CSS transitions as the page shows them, for their events
     * (TRANSITIONS.md § 8), in composite order (the element's tree order,
     * then the style change event that made each, then the longhand's
     * name); NULL for none. version moves with them as with the
     * animations, but for a pending one's start, which the frame gives in
     * place: the binding looks again at the next step while one is pending. */
    int32_t (*transitions)(void *opaque);
    bool (*transition_at)(void *opaque, int32_t i, os64_dom_css_transition_t *out);
} os64_dom_css_animations_t;
/* Copied; NULL removes it, after which active getAnimations queries answer
 * script animations alone and no CSS animation event fires. A CSS snapshot
 * holds a provider loan from count through record consumption; drive/version
 * calls also hold loans. Replacement while a provider is borrowed is ignored.
 * Callbacks are owner-thread and must not enter JS. Version may be queried
 * outside a script task by the native scheduler. Inactive getAnimations and
 * timeline-scheduling methods refuse with InvalidStateError; exported object
 * identity and pure retained effect/time data remain available. */
void os64_dom_set_css_animations(os64_dom_t *dom, const os64_dom_css_animations_t *css);
/* A tripwire: how many CSS transitions went from the host's list while
 * the step that last listed them saw them before or in their active
 * interval. The host keeps a record until a step has listed it
 * finished or cancelled (TRANSITIONS.md § 8), so the expected number is 0;
 * each one counted was sent its cancel at the step that found it gone. */
uint64_t os64_dom_transitions_unlisted(const os64_dom_t *dom);

/* INTERSECTION OBSERVATIONS (Intersection Observer § 3.2.8, run from HTML's
 * "update the rendering"; INTERSECTION_OBSERVER.md). The binding keeps the
 * observers and does the standard's arithmetic; the host answers the
 * geometry in one batch per measurement document, from its current layout.
 * An explicit root selects its current document; an implicit-root pair is
 * measured by the target's document, which may be a frame's, whoever made
 * the observer, when that document is under the observer's top-level
 * browsing context; a target in another window intersects nothing. Every rectangle is left, top, right, bottom in CSS pixels in the
 * viewport's coordinates: getBoundingClientRect's space. */
typedef struct {
    /* In: an element of the binding's document, and the observer's root:
     * NULL for the viewport (the implicit root, or the document as root),
     * else an element. */
    const os64_html_node_t *target, *root;
    /* In: the root is the implicit root (`root` is then NULL), the top
     * document's viewport, which a host with frames may give below. */
    bool implicit;
    /* Out. `boxed`: the target is in the document and has a box; when
     * false, nothing below is read. */
    bool boxed;
    /* The root is NULL, or the root element is on the target's
     * containing-block chain (the standard's "descendant of the
     * intersection root in the containing block chain"). */
    bool contained;
    /* The target's bounding box: the union of its boxes, as
     * getBoundingClientRect's. */
    double rect[4];
    /* What clips the target from the boxes on its containing-block chain
     * up to the root, the root's own clip left out (to the viewport for a
     * NULL root): the meet of each one's padding box that clips its
     * content, on the axes it clips. An axis nothing clips reaches
     * OS64_DOM_UNCLIPPED either way. */
    double clip[4];
    /* The root element's: whether it has a box, and its intersection
     * rectangle, its padding box when it clips its content and its
     * bounding box when it does not. Unread for a NULL root, whose
     * rectangle is the viewport the view provider reads. */
    bool root_boxed;
    double root_rect[4];
    /* For an implicit root, read when `root_given`: `root_rect` is the top
     * document's viewport in this document's coordinates, and `clip`
     * reaches the frames above it, so the arithmetic meets the target with
     * the window; `root_bounds` is that viewport in the top document's own
     * coordinates, which rootBounds reports. `root_foreign`: the target's
     * document is not same-origin-domain with the top document, and
     * rootBounds is null and rootMargin is not applied (Intersection
     * Observer § 3.2.8). Left false, the arithmetic is the binding's own
     * viewport, as for a document root. */
    bool root_given, root_foreign;
    double root_bounds[4];
} os64_dom_intersection_t;
#define OS64_DOM_UNCLIPPED 1e18
/* Fills in each item's answers; false when it could not (no current
 * layout, no memory), and the binding's step then observes nothing, or
 * nothing measured by this document (os64_dom_intersections_update says
 * which), and is owed again. Owner thread; must not enter JS or pump events; `cost`
 * as the geometry provider's. */
typedef bool (*os64_dom_intersections_provider_t)(void *opaque, os64_dom_intersection_t *items, size_t count,
                                                 os64_dom_geometry_stats_t *cost);
/* Install/replace outside callbacks; NULL removes this document's provider.
 * A step needing its measurements then waits without updating observations. */
void os64_dom_set_intersections(os64_dom_t *dom, os64_dom_intersections_provider_t provider, void *opaque);
/* How many targets the page's observers observe: 0, and the host need not
 * watch for movement at all. */
size_t os64_dom_intersections_observed(const os64_dom_t *dom);
/* How many targets the intersection and resize observers of `dom`'s
 * cluster's frames observe: the members whose browsing context has a
 * parent, until a member's departure finishes or it is drained (its
 * targets then go at once). 0 outside a cluster. A host with frames steps the frames'
 * observers only while it is not 0: a top document's own observers,
 * whatever their targets, are stepped with the top document and count
 * nothing here. One read, no walk. */
size_t os64_dom_frames_observing(const os64_dom_t *dom);
/* Whether a step is owed whether or not anything moved: a target waits for
 * its first observation, or the last step passed one over for its
 * observer's `delay` and that delay has run (options.now_ms's clock), or a
 * required provider or batch allocation refused, or a refusing member's
 * pairs were passed over (os64_dom_intersections_update), or a member's
 * binding finished its departure or was drained and a target in its
 * document is owed its final report. And
 * when that delay runs out, for the host to wake at; UINT64_MAX for none.
 * Inactive observer documents and inactive explicit-root documents owe no
 * measurements, nor does an implicit-root target whose document is only
 * inactive; retained registrations can resume after root adoption. */
bool os64_dom_intersections_owed(const os64_dom_t *dom);
uint64_t os64_dom_intersections_next(const os64_dom_t *dom);
/* THE UPDATE INTERSECTION OBSERVATIONS STEPS: the host calls it in its
 * rendering step, after the animation frame callbacks and the layout they
 * asked for, when something an observation reads may have moved (a
 * layout, a scroll, a resize) or one is owed. A cluster host must step an
 * observer when its explicit root's document changes geometry too. It asks
 * each required provider once and queues an entry for each target whose threshold index or
 * intersecting state changed; it runs no script. True when the delivery
 * task is due after it, the first step the DOM budget refuses its batch
 * among them (the task reports the observations lost); false when nothing
 * is, when a required provider is absent or refused (no observation changes
 * and the step stays owed), and when the budget refuses the batch again
 * before a step has had one. Another member's refusal refuses the step
 * only for that member's first two refusals in a row: from its third, its
 * pairs are passed over, left as they were and owed, and the rest are
 * observed, so each frame that never answers holds the others for two
 * steps, and the step stays owed, asking it again each time, while it
 * refuses. The binding's own document's refusal always refuses the step
 * and counts toward no member's two. An implicit-root target whose
 * document is only inactive is left as it was; one whose document's
 * binding finished its departure or was drained (its frame removed) is
 * reported not intersecting once, unless that is what it last reported,
 * and the step is owed until the update that commits it. */
bool os64_dom_intersections_update(os64_dom_t *dom);
/* RESIZE OBSERVATIONS (Resize Observer 1; INTERSECTION_OBSERVER.md § 11):
 * the binding keeps the observers; each target's current-document provider
 * answers its batch in one call from a layout it makes current, in CSS pixels
 * but for `device`. Unlike the intersection batch, this provider MAY lay the page
 * out: its second round must see what the first round's callbacks changed. */
typedef struct {
    /* In: an element of the binding's document. */
    const os64_html_node_t *target;
    /* Out. `boxed`: it is in the document and has a box; false, and the
     * rest is unread (every size 0). Width then height: the border box,
     * the content box, the content box in whole device pixels, and the
     * padding's left and top (the content rect's place). */
    bool boxed;
    double border[2], content[2], device[2], padding[2];
} os64_dom_resize_t;
typedef bool (*os64_dom_resizes_provider_t)(void *opaque, os64_dom_resize_t *items, size_t count,
                                           os64_dom_geometry_stats_t *cost);
void os64_dom_set_resizes(os64_dom_t *dom, os64_dom_resizes_provider_t provider, void *opaque);
/* How many targets the page's resize observers observe, and whether a step
 * is owed whether or not anything was laid out: a target waits for its
 * first report, the last step's loop passed one over (its loop error),
 * which the next step reports, or the last step left work undone (the
 * provider refused or a refusing member's targets were passed over, or a
 * callback's entries could not be made), so what it did not measure or
 * deliver waits for the next, or a member's binding finished its departure
 * or was drained and a target in its document is owed its final 0 by 0.
 * Inactive observer or target documents owe no measurements otherwise.
 * Registrations remain intact so
 * adopting a target into an active document can make it eligible again. */
size_t os64_dom_resizes_observed(const os64_dom_t *dom);
bool os64_dom_resizes_owed(const os64_dom_t *dom);
/* THE RESIZE STEP, the standard's loop as ONE task: gather what moved,
 * broadcast it to the callbacks, ask the provider again, gather deeper,
 * until nothing is active; then the loop error, an ErrorEvent at window,
 * when an observation was passed over. The host calls it in its rendering
 * step after the animation frame callbacks and before the intersection
 * step, when a target document was laid out since the last or one is owed.
 * A cluster host must also step observers whose targets changed in a sibling.
 * A target whose document's binding has finished its departure or been
 * drained (its frame removed) has no box: it reports 0 by 0, once, as one
 * that lost its box, and the step is owed until it has. One whose document
 * is only inactive, or is no member's, is left as it was, and measured
 * again once it is in an active document.
 * True when a task ran, its outcome filled; false when nothing had moved,
 * or a required provider is absent or refused. Another member's refusal
 * refuses the step only for that member's first two refusals in a row;
 * from its third, its targets are passed over, their sizes kept and owed,
 * and the rest are reported. The binding's own document's refusal always
 * refuses the step and counts toward no member's two. */
bool os64_dom_resizes_step(os64_dom_t *dom, os64_js_outcome_t *outcome);
/* "NOTIFY INTERSECTION OBSERVERS": whether its task is queued, and the
 * task: each observer with entries, in the order the page made them,
 * handed them; true when it ran, its outcome filled. Owner thread, between
 * tasks. */
bool os64_dom_intersections_due(const os64_dom_t *dom);
bool os64_dom_intersections_fire(os64_dom_t *dom, os64_js_outcome_t *outcome);

/* IDLE CALLBACKS (W3C requestIdleCallback; MODERN_WEB.md § P2b): the host
 * says when its loop is idle, and the binding runs the page's idle
 * callbacks then. next answers when one may run on the host's clock: 0
 * when one may run now, a later time when the only ones waiting were asked
 * for by an idle callback (the next idle period starts no sooner, so a
 * callback that asks for itself again runs once in each period, not once
 * a turn), UINT64_MAX with none. run is the host saying it has nothing of
 * its own to do: when the page has no timer due and no message queued, it
 * starts an idle period if none is open and one may start, and runs AT MOST
 * ONE idle callback as one task, answering whether it ran one (outcome
 * filled). A callback's {timeout} is a timer of the page's, run by
 * os64_dom_timer_fire. Owner thread, between tasks. */
uint64_t os64_dom_idle_next(const os64_dom_t *dom);
bool os64_dom_idle_run(os64_dom_t *dom, os64_js_outcome_t *outcome);
/* As idle_run, with a host rendering deadline in monotonic milliseconds.
 * The grant and IdleDeadline.timeRemaining stop at that deadline. UINT64_MAX
 * leaves the grant bounded by timers, pending frames and its 50 ms period.
 * `next_frame` is when the host's next frame comes, should one be asked for
 * now: a callback that asks for an animation frame during the grant ends it
 * there (HTML's next rendering deadline); UINT64_MAX, when the host cannot
 * say, ends it at the request. */
bool os64_dom_idle_before(os64_dom_t *dom, uint64_t render_due, uint64_t next_frame,
                          os64_js_outcome_t *outcome);

/* A script navigation request or native activation since the last take: the last
 * ask wins, but with the Modern Web switch on history.go()s in a row add
 * up to one delta (OS64_DOM_NAVIGATE_HISTORY), as HTML runs each after the
 * one before it. False when there is none or the document is inactive;
 * taking from an inactive document discards the owed ask and its node holds.
 * A binding in a browsing context keeps here only the asks it makes of
 * itself in a context with no parent (frames.h § NAVIGATION); a framed
 * binding's are discarded the same way. */
bool os64_dom_take_navigation(os64_dom_t *dom, os64_dom_navigation_t *ask);
/* An error a nested dispatch or a handler compile reported inside a task the
 * host did not open through libdom (a script run with os64_js_run). The
 * first one is kept until taken here or consumed when a DOM task closes,
 * including os64_dom_script_ended: the outcome when that is OK, else a line
 * told to this binding's options.failed. A cluster task closes reports from
 * its members; settle a directly run script before opening another task.
 * False when there is none. */
bool os64_dom_take_report(os64_dom_t *dom, os64_js_outcome_t *outcome);
/* A script the host is about to run with os64_js_run is compiled under the
 * name this writes to `out` (`os64-script:<n>`, the binding's, with its
 * place in the cluster before `n` when it is not the first), never its
 * address: `address` is the script's own, where its response came from
 * after any redirects (HTML mutes a script by its response), NULL for an
 * inline one, which is the page's. The name is how the binding knows a script's code wherever
 * it runs later (a listener it added, a promise it rejected), so it is
 * how HTML's muted errors are decided: a script from another origin than
 * the page's tells the page "Script error." for anything it throws or
 * reports, and its rejections fire no event, not even rejectionhandled
 * when a handler reaches one later. The record keeps them whole. One whose
 * options say it was fetched with CORS (os64_dom_script_name_as) tells the
 * page everything, its server having let the page read it. False
 * for a missing argument, a drained binding, or `cap` too small. */
bool os64_dom_script_name(os64_dom_t *dom, const char *address, char *out, size_t cap);
/* What a host puts between a document's address and a number to name an
 * inline module, which the engine finds by name and so needs one of its
 * own. An error made in a file so named is said to be in the document's. */
#define OS64_DOM_INLINE_MARK "#inline-"
/* HTML's script fetch options, what a script says of how it and the modules
 * it imports are asked for: their credentials mode and referrer policy.
 * `cors` says its element has a crossorigin attribute, so a classic script
 * is HTML's CORS request: its errors are the page's to read, and its
 * address its imports' to resolve against and to name; without it another
 * site's script has none of the three. `policy` is
 * WAY_POLICY_UNSAID for a script that says none: its imports go under the
 * document's. */
typedef struct {
    way_credentials_t credentials;
    way_policy_t policy;
    bool cors;
} os64_dom_script_options_t;
#define OS64_DOM_SCRIPT_SAYS_NOTHING ((os64_dom_script_options_t){.policy = WAY_POLICY_UNSAID})
/* What an element's crossorigin and referrerpolicy attributes say, a
 * script's or a link's; an unknown referrerpolicy says none. */
void os64_dom_script_options(const os64_html_node_t *element, os64_dom_script_options_t *options);
/* os64_dom_script_name for a script with options of its own (NULL: none). */
bool os64_dom_script_name_as(os64_dom_t *dom, const char *address, const os64_dom_script_options_t *options,
                             char *out, size_t cap);
/* What an import() in the classic script the engine knows by `name` is
 * asked with, `options` filled, and what its base URL and its referrer are:
 *   DOCUMENT: the document's base URL is both: an inline script, and code
 *     with no script of the binding's (a handler attribute's).
 *   ADDRESS: *address, the script's own, is both.
 *   NONE: neither: another site's script, fetched without CORS, whose
 *     relative imports resolve to nothing (HTML gives it about:blank).
 *   TIMER: the document's base URL, and no referrer: a string timer's.
 * *address is borrowed while the binding lives, NULL but for ADDRESS. */
typedef enum {
    OS64_DOM_IMPORT_DOCUMENT = 0,
    OS64_DOM_IMPORT_ADDRESS,
    OS64_DOM_IMPORT_NONE,
    OS64_DOM_IMPORT_TIMER,
} os64_dom_imports_t;
os64_dom_imports_t os64_dom_script_imports(const os64_dom_t *dom, const char *name,
                                           os64_dom_script_options_t *options, const char **address);
/* The inverse: the address a name os64_dom_script_name gave was given for,
 * by this binding or another of its cluster's, borrowed while that binding
 * lives; NULL for an inline script's name (the page's) and for any name no
 * binding of them gave. */
const char *os64_dom_script_address(const os64_dom_t *dom, const char *name);
/* The first frame of an engine stack text (an outcome's stack_trace, the
 * frames os64_js_error_stack writes) that names a place in a script, as
 * the engine writes a frame a line, ending it with a newline: "    at f
 * (file:line:col)", or "    at file:line:col" for a script that did not
 * compile. The place is read from the line's end, and the writer never
 * ends a line with a function's name or lets one break a line
 * (os64_js_error_stack's form), so a name the page gave a function cannot
 * move it. A native frame names no place, nor does the second form in a
 * file the engine or the binding names in angle brackets (JSON text, or
 * eval'd source, that did not parse), and a last line with no newline was
 * cut short: each is passed over. `file` and
 * `function` point into `stack`, with their lengths; `function` is NULL
 * for the second form, and for a name the engine wrote in angle brackets:
 * an anonymous function's, a script's own code's. The file of a classic
 * script run through the binding is its name for it
 * (os64_dom_script_name), which os64_dom_frame_script reads back. False
 * when no frame names a place. */
typedef struct {
    const char *function, *file;
    size_t function_length, file_length;
    uint32_t line, column;
} os64_dom_frame_t;
bool os64_dom_stack_frame(const char *stack, os64_dom_frame_t *frame);
/* The file the binding's own script, the Streams standard (streams.js),
 * runs under: a frame naming it is a throw inside the browser's code, not
 * the page's, whoever is at fault (STREAMS.md § 4, rule 4). */
#define OS64_DOM_STREAMS_SCRIPT "os64-streams"
/* The script a frame's file names, when it is one of the binding's names:
 * its address, as os64_dom_script_address reads one. The page's own name,
 * its inline scripts', is NULL with *page true; any other file, and one of
 * another site's scripts the binding keeps no address for, NULL with
 * *page false. */
const char *os64_dom_frame_script(const os64_dom_t *dom, const os64_dom_frame_t *frame, bool *page);
/* After that script ran (and drained): what it left owed, settled as one
 * task named `name`, the host's own name for it (MODERN_WEB.md § P2a). The
 * window's error event for each exception it threw, said to come from its
 * address; an unhandledrejection for each rejection it left unhandled; and
 * what those events' listeners leave in turn. The failures are folded into
 * `outcome` after the script's own: a rejection no listener cancelled is
 * an UNHANDLED_REJECTION whose message begins "unhandled rejection: ", and
 * those past the outcome's first failure are told to options.failed. No
 * engine entry when nothing is owed. False for a missing argument or a
 * drained binding, or reentry from a borrowed provider. In a cluster, report
 * settlement visits its members under one budget, using an active member
 * as the driver if the original service owner retired. Error events and
 * diagnostic providers retain their own binding identities. */
bool os64_dom_script_ended(os64_dom_t *dom, const char *name, os64_js_outcome_t *outcome);

/* SCRIPT ELEMENTS. kind follows HTML's "prepare the script element" type
 * rules (type, else language, the sixteen JavaScript MIME essences, module,
 * importmap);
 * it reads attributes only and works without a binding. start marks a script
 * ALREADY STARTED: 1 when it was not, 0 when it was, -1 for a node its
 * document does not own. With no binding made yet (NULL) it is the mark
 * alone, for a script element of the page's own: whether a sandbox refuses
 * it is then the host's to ask. A host starts each script as it takes it, so
 * nothing a script does to it before it runs prepares it again. A SCRIPT ELEMENT OF ANOTHER DOCUMENT of
 * the binding's lifetime group is for a parser of the binding's document
 * handing over the script it stopped at, which a script had moved there:
 * start marks it and answers 0 and does nothing else (no fetch, no run,
 * no event, no sandbox question), as HTML's prepare steps end there. The
 * mark is the node's, so that script never runs wherever it is moved
 * next. One HTML's prepare leaves unmarked (no `src` and no text, not
 * connected, or of no script type) is left unmarked and answers -1. A
 * script parsed by innerHTML, or copied from a started one, is born
 * started; a started script never runs again wherever it moves.
 * In a document whose sandbox refuses it scripts (options.sandbox has
 * WAY_SANDBOX_SCRIPTS) start marks the script, answers 0 and tells the
 * host's sandbox_refused once. A host MUST NOT run a script it was answered
 * 0 for, classic, module or import map: the script is over, and a parser
 * it would have blocked goes on with the parse at once. */
os64_dom_script_kind_t os64_dom_script_kind(const os64_html_node_t *node);
int os64_dom_script_start(os64_dom_t *dom, const os64_html_node_t *node);
/* The first of HTML's prepare steps for a script a page's parser has read
 * to its end, asked by the host before it does anything else with one, but
 * after the reactions the parse left owed (os64_dom_reactions_run): the
 * parser holds the script no longer (os64_html_script_taken), and with no
 * `async` attribute its `async` reads true from here, as in other
 * browsers. False when it has no `src` and no text, or is of no script
 * type: the host then does nothing with it and never marks it, and it runs
 * if a script fills it, or connects it again, later. It needs no
 * binding, so a host that has made none yet asks it too. */
bool os64_dom_script_parsed(const os64_html_node_t *node);
/* The same step for a script a write read to its end, asked while the
 * writer still runs, so before any reaction that write left owed. True
 * when it has something to run and is connected: it is left as it is, for
 * the host to ask about when its turn comes. False otherwise: it has been
 * through os64_dom_script_parsed, as HTML prepares it inside the write, and
 * the host passes it by there (os64_html_parser_pass), so that filled or
 * connected next it runs as any script a script fills or connects. */
bool os64_dom_script_written(const os64_html_node_t *node);
/* The text to run `script` with, asked inside options.script_connected:
 * NULL for its own child text, or the text the document's default policy
 * answered for it (TRUSTED_TYPES.md § 5.10), `*length` bytes ending in a NUL
 * and borrowed for the call. */
const char *os64_dom_script_text(const os64_dom_t *dom, const os64_html_node_t *script, size_t *length);
/* Whether the document asks about `script`'s text before it runs: asked by a
 * host whose parser hands a script over, before it is started, since what
 * changed it while it was read may have been a script. */
bool os64_dom_script_asks(const os64_dom_t *dom, const os64_html_node_t *script);
/* Asked before code the host holds as text runs in this document, as one
 * task: with `script` NULL a `javascript:` address's (`source`, decoded;
 * TRUSTED_TYPES.md § 5.6), else the text of a script the document's parser
 * handed over and os64_dom_script_asks was true for. The answer is whether
 * it runs. Such a script is left unstarted whatever the answer, unless what
 * the policy did started it; the answer is false as well when it is no
 * longer connected in this document or no longer of a script type, and the
 * host reads again its `src` and its kind, then starts it.
 * `*text` is what runs instead, os64_malloc'd and the caller's, `*length`
 * bytes ending in a NUL, or NULL for the source as it was. False when the
 * document's policies refuse it, its default policy throws, or the task
 * could not run (`outcome` says which); true at once, with no task, for a
 * document that asks nothing. Owner thread, between tasks. */
bool os64_dom_source_judged(os64_dom_t *dom, const os64_html_node_t *script, const char *source,
                            size_t source_length, char **text, size_t *length, os64_js_outcome_t *outcome);
/* Whether a Content-Type value (`length` bytes) names JavaScript: its
 * essence, before any `;` and without the white space around it, in any
 * case, is one of the same sixteen essences a script's type is judged by.
 * HTML fetches a module script only with such a type. */
bool os64_dom_javascript_mime(const char *value, size_t length);

/* IMPORT MAPS (HTML § 8.1.5.3; MODERN_WEB.md § Import maps, as built). An
 * import map script's text, `length` bytes NUL-terminated, parsed as JSON
 * as one task named `name`: HTML's "parse an import map string" up to normalizing,
 * which the host does. The walk is handed every entry of "imports" (scope
 * NULL) and of each scope (its key as written), in the JSON's order, the
 * value when it is a string and NULL when it is anything else; a key, or
 * a string, holding a NUL is passed over and a NUL value is NULL. An entry
 * the walk cannot keep (false) fails the parse with a RangeError. What
 * the parse throws (JSON.parse's own error for the JSON; a TypeError for a
 * top-level value that is no object, an "imports", "scopes" or "integrity"
 * that is none, or a scope that is none; each thrown before any entry is
 * walked) is reported at the window as a task's exception is, and is the
 * outcome: the host registers nothing then. Integrity's entries are not
 * walked. The visitor table is copied for the walk. Retirement stops later
 * entries and returns REALM_RETIRED, including when the last visited entry
 * was accepted; the host must discard that partial result. Provider-reentrant
 * entry is refused, and so is a document whose sandbox refuses it scripts
 * (BAD_ARGUMENT: os64_dom_script_start answered 0 for the element). Owner
 * thread, between tasks. */
typedef struct {
    void *opaque;
    bool (*entry)(void *opaque, const char *scope, const char *key, const char *value);
} os64_dom_import_map_walk_t;
os64_js_status_t os64_dom_import_map(os64_dom_t *dom, const char *name, const char *text, size_t length,
                                     const os64_dom_import_map_walk_t *walk, os64_js_outcome_t *outcome);

/* A reference a script names, resolved exactly as a link in the document
 * would be: os64_page_resolve_in, so the input cleaning, the `<base href>`
 * as the tree stands NOW, the fallbacks and the canonical spelling are
 * libpage's, not a copy of them. False when it will not resolve or does
 * not fit in cap. Works without a binding. */
bool os64_dom_resolve(const os64_html_document_t *document, const char *document_url,
                      const char *reference, char *out, size_t cap);

/* BLOB URLS (BLOB_URLS.md): a page's store of the Blobs it named with
 * URL.createObjectURL, from which the host's doors answer a request for a
 * `blob:` address. The host makes one store per page and hands it to the
 * page's binding in its options and to each of the page's workers'
 * (WORKERS.md); each binding names and revokes entries in it from its own
 * thread, under the store's lock, and the host takes them. An ENTRY is the Blob's bytes and type, copied
 * out of the engine when it was named and never changed after, so any
 * thread may read them in place while it holds a reference. References
 * are counted with atomics: a take (owner thread, under the store's lock)
 * or a hold adds one, a release drops one on any thread, and the last
 * release frees the entry. A revocation, or the store's free, drops the
 * store's own reference: what a request already holds outlives both.
 *
 * os64_dom_blob_store_new: `max` is the bytes the store may hold named at
 * once, each entry counted whole (its URL and type beside the Blob's
 * bytes), 0 for OS64_DOM_BLOB_STORE_MAX; NULL without memory. The maker
 * holds it; os64_dom_blob_store_hold adds a holder (the host's, for each
 * worker given the store, which may outlive the page), and
 * os64_dom_blob_store_free lets one go: the last frees the store, so
 * whichever of the page and its workers ends second frees it.
 * os64_dom_blob_url_take: the entry `url` names in this store (its
 * fragment ignored), taken AS the origin `as`, a reference taken; NULL when
 * it names none (never made, revoked, another page's, not a blob: address)
 * and when its entry is of another origin than `as` (way_origin_same: an
 * opaque one is found only by its own identity), which `*answer`, when not
 * NULL, tells apart. A NULL `as` finds nothing. The standard takes it where
 * it parses the URL; BLOB_URLS.md § 1.3 says where each door does, and
 * § 6 the origin each asks as.
 * os64_dom_blob_origin: the origin `dom`'s document names and takes blob
 * URLs as: its document's origin, except an opaque one with no identity
 * (way_origin_of's, as a standalone binding of a file: or data: address
 * has), which is given a host token of its own the first time it is asked
 * (frames.h, os64_dom_host_opaque_origin), so the binding finds the URLs it
 * made and nobody else does. A host taking for a document with a binding
 * asks as this. False, *out unchanged, for a NULL `dom` or no token left.
 * os64_dom_blob_revoke_own: every entry `dom` named, revoked as
 * revokeObjectURL revokes one (a holder keeps what it took): what the
 * WINDOW's end does (BLOB_URLS.md § 6's owner rule), which libdom sees for
 * a frame's window, and its descendants', when the frame's context shows
 * another window or the frame is removed. A window whose end libdom cannot
 * see is the host's to revoke, while it still holds the store: a worker's
 * binding at the worker's end, and a frame's descendants it discards ahead
 * of that frame's next document. A binding that named nothing walks
 * nothing.
 * os64_dom_blob_store_usage: the bytes (counted as the bound counts
 * them) and entries named now, and
 * how many times createObjectURL was refused because naming the Blob
 * would have taken the store past its bound (the page's record says so:
 * other browsers do not throw there, so a page with no catch stops
 * without a word of its own). */
#define OS64_DOM_BLOB_STORE_MAX ((size_t)256 << 20)
typedef struct os64_dom_blob_store os64_dom_blob_store_t;
typedef struct os64_dom_blob os64_dom_blob_t;
os64_dom_blob_store_t *os64_dom_blob_store_new(size_t max);
os64_dom_blob_store_t *os64_dom_blob_store_hold(os64_dom_blob_store_t *store);
void os64_dom_blob_store_free(os64_dom_blob_store_t *store);
typedef enum {
    OS64_DOM_BLOB_FOUND = 0,
    OS64_DOM_BLOB_NONE,   /* no entry: never made, revoked, not a blob: address */
    OS64_DOM_BLOB_OTHER,  /* an entry of another origin than the taker's */
} os64_dom_blob_answer_t;
os64_dom_blob_t *os64_dom_blob_url_take(os64_dom_blob_store_t *store, const char *url, const way_origin_t *as,
                                        os64_dom_blob_answer_t *answer);
bool os64_dom_blob_origin(os64_dom_t *dom, way_origin_t *out);
void os64_dom_blob_revoke_own(os64_dom_t *dom);
os64_dom_blob_t *os64_dom_blob_hold(os64_dom_blob_t *blob);
void os64_dom_blob_release(os64_dom_blob_t *blob);
const uint8_t *os64_dom_blob_bytes(const os64_dom_blob_t *blob);
size_t os64_dom_blob_length(const os64_dom_blob_t *blob);
const char *os64_dom_blob_type(const os64_dom_blob_t *blob);
typedef struct {
    size_t bytes, entries, refused;
} os64_dom_blob_usage_t;
os64_dom_blob_usage_t os64_dom_blob_store_usage(os64_dom_blob_store_t *store);

/* A SCRIPT'S REQUESTS (MODERN_WEB.md § Slice 2): fetch() and
 * XMLHttpRequest build a request; the HOST runs it, and every judgement
 * the Fetch standard makes of it (the origin rules, CORS, the cookies, the
 * redirects) is the host's (yonder's fetch job, over libway's origin.c).
 * The page's origin is the host's too: the binding never says what it is.
 * What comes back is already filtered for the page.
 *
 * The request, borrowed for the call: its URL (absolute, as the binding
 * parsed it), its normalized method, its author headers as a header block
 * (way/origin.h), its body bytes (NULL for none), its mode, credentials
 * mode, redirect mode and referrer policy, whether an upload listener asks
 * for a preflight, the address its Referer names ("" for none), its cache
 * mode, which API made it, and whether it outlives the page. */
typedef enum {
    OS64_DOM_BY_FETCH = 0, OS64_DOM_BY_XHR, OS64_DOM_BY_MODULE,
    OS64_DOM_BY_BEACON  /* navigator.sendBeacon's, whose answer nobody takes */
} os64_dom_initiator_t;
/* The body bytes a document may have out in requests that outlive it, all
 * of them together (Fetch's 64 KiB): the host counts them, from a request's
 * start to its end, and refuses to start one that does not fit. */
#define OS64_DOM_OUTLIVING_MAX ((size_t)64 * 1024)
typedef struct {
    const char *url;
    const char *method;
    const char *headers;
    size_t headers_length;
    const void *body;
    size_t body_length;
    way_mode_t mode;
    way_credentials_t credentials;
    way_redirect_t redirect;
    way_policy_t policy;
    bool preflight;
    const char *referrer;
    // Fetch's cache mode, by its place in the API's list — default,
    // no-store, reload, no-cache, force-cache, only-if-cached — which is
    // way_cache_mode_t's order; zero, default, for a request that names none.
    uint8_t cache;
    // A blob: URL's entry, taken where the standard parses the URL (the
    // Request constructor, fetch(), xhr.open()), borrowed for the call: a
    // host that keeps it holds it (os64_dom_blob_hold). NULL for any other
    // address, and for a blob: URL that named nothing then.
    os64_dom_blob_t *blob;
    // fetch() or XMLHttpRequest, for the host's record of what the page
    // asked, which run alike; a beacon, asked for with token 0; or the
    // host's own for a module script, which
    // goes out as a script's request and names the referrer it is given.
    uint8_t initiator;
    // A beacon, a fetch() that said `keepalive`, or any request made while
    // its document is being left (os64_dom_leaving): it goes on when its
    // page has gone (the network's `leave`), and its body is counted
    // against OS64_DOM_OUTLIVING_MAX.
    bool outlives;
} os64_dom_request_t;
/* The answer, borrowed for the call: `ok` false is a network error, which
 * carries nothing else (Fetch: a network error tells the page nothing; the
 * host keeps its reason for its own record); else the response's type,
 * status and status text, URL ("" for an opaque one), whether it was
 * redirected, its filtered header block, and its body (has_body false: a
 * null body). */
typedef struct {
    bool ok;
    way_type_t type;
    int32_t status;
    const char *status_text;
    const char *url;
    bool redirected;
    const char *headers;
    size_t headers_length;
    bool has_body;
    const void *body;
    size_t body_length;
} os64_dom_response_t;
/* The host's network, all on the owner thread, none entering JS.
 * start: begin `request` for the binding's request `token`, answering an id
 * for cancel, or 0 when it could not be begun (the request fails as a
 * network error); its answer comes back through os64_dom_fetched, or in
 * pieces (os64_dom_fetch_head, below). Token 0 is a beacon's: the id says it
 * will be sent, and the binding never hears of it again.
 * cancel: the id's answer is no longer wanted (a fetch aborted, an XHR's
 * abort(), a body's stream cancelled, a page leaving); a cancelled request
 * should stop producing answers, including the rest of a body. Late payloads
 * already in flight remain the host's to release; they cannot revive a token.
 * leave: the page is leaving and the id's request `outlives` it: its answer
 * is no longer wanted, as after a cancel, and the request goes on. NULL
 * cancels it.
 * run: a synchronous XMLHttpRequest's request, run to its end before this
 * returns, filling `*response`, which stays the host's until `release`;
 * false when it could not be run, which the page sees as a network error.
 * The run asks `stop(stop_ctx)` between its waits and gives up when it says
 * yes: the binding checks document activity and the script task's budget
 * (the task's deadline and libjs's cancel).
 * more: the binding wants the next bytes of the id's body (a streamed
 * answer's, below): a reader waits on it. It is called from inside a
 * task, so the host answers later, never inside the call: a piece through
 * os64_dom_fetch_body once it has one, and the binding asks again when it
 * wants another. Pieces nobody asked for are the host's to send too (the
 * streamed answer below). NULL leaves the host to deliver as it pleases.
 * With no network, an active document's request is a network error. Copied;
 * NULL removes the installed table. Each accepted request retains its
 * producer's callbacks/opaque until completion or cancellation; a synchronous
 * response retains its original release through the call. Replacing/clearing
 * the installed table does not release those outstanding producer lifetimes.
 * Installing a non-NULL table on an inactive document is ignored. */
typedef struct {
    uint64_t (*start)(void *opaque, const os64_dom_request_t *request, uint32_t token);
    void (*cancel)(void *opaque, uint64_t id);
    bool (*run)(void *opaque, const os64_dom_request_t *request, bool (*stop)(void *stop_ctx), void *stop_ctx,
                os64_dom_response_t *response);
    void (*release)(void *opaque, os64_dom_response_t *response);
    void *opaque;
    void (*more)(void *opaque, uint64_t id);
    void (*leave)(void *opaque, uint64_t id);
} os64_dom_network_t;
void os64_dom_set_network(os64_dom_t *dom, const os64_dom_network_t *network);
/* The answer to request `token`, as ONE TASK: the bytes are copied into the
 * runtime's memory (a body the runtime has no room for is the runtime's
 * memory limit, as any allocation a script makes is), the fetch's promise
 * is settled or the XMLHttpRequest's events fire, and the microtasks run.
 * An answer for an unknown token or an inactive document is discarded before
 * engine entry; delivery during a provider callback is also discarded. The
 * host keeps ownership of these borrowed response buffers on every path.
 * A closed binding reports FAILED_RUNTIME. Otherwise the outcome is the
 * task's, as os64_dom_dispatch's is. */
os64_js_status_t os64_dom_fetched(os64_dom_t *dom, uint32_t token, const os64_dom_response_t *response,
                                  os64_js_outcome_t *outcome);
/* A STREAMED ANSWER (STREAMS.md § 5, S3): the answer in pieces, each ONE
 * TASK as os64_dom_fetched's is, in this order. First the head: the
 * response with no bytes (`body` is not read), which settles the fetch's
 * promise with a Response whose body is a stream, or takes an
 * XMLHttpRequest to HEADERS_RECEIVED. A head that is a network error, or
 * has a null body, is the whole answer. Then the body's bytes as they
 * arrive, a piece at a time (none of zero length), into the runtime's
 * memory, which is their cap as it is a whole body's; then its end, `ok`
 * false for a network error part way. The host delivers a piece when the
 * binding asks (the network's `more`) and may deliver the rest unasked,
 * which the body's stream queues. A piece or an end for a token whose head
 * never came, or that nothing waits on, does nothing. */
os64_js_status_t os64_dom_fetch_head(os64_dom_t *dom, uint32_t token, const os64_dom_response_t *head,
                                     os64_js_outcome_t *outcome);
os64_js_status_t os64_dom_fetch_body(os64_dom_t *dom, uint32_t token, const void *bytes, size_t length,
                                     os64_js_outcome_t *outcome);
os64_js_status_t os64_dom_fetch_end(os64_dom_t *dom, uint32_t token, bool ok, os64_js_outcome_t *outcome);
/* How many requests the binding owns, including ineligible work awaiting
 * native cleanup. Binding/cluster drain cancels these through their original
 * producer and forgets them. */
size_t os64_dom_fetches_pending(const os64_dom_t *dom);
/* Whether request `token` is out on an active binding. Delivery still requires
 * a quiescent provider boundary and an admissible engine task. */
bool os64_dom_fetch_waiting(const os64_dom_t *dom, uint32_t token);

#pragma GCC visibility pop
#endif
