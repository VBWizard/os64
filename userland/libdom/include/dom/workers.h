#ifndef OS64_DOM_WORKERS_H
#define OS64_DOM_WORKERS_H

#include <dom/dom.h>
#include <dom/windows.h>

#pragma GCC visibility push(default)

/* A PAGE'S DEDICATED WORKERS (WORKERS.md; its § W1, as built, is this
 * header's record). A worker is a thread of the host's with a runtime of
 * its own, whose binding is made here with no document. A worker is a
 * link, as another window is (dom/windows.h): the host names it with a
 * token, libdom hands it packs, and the host hands each back to the other
 * side's binding from its own loop. */

/* A DEDICATED WORKER'S BINDING (WORKERS.md § The binding), made on the
 * worker's thread in its own runtime, which holds no other binding: no
 * document, no cluster, the browser's job and report policy. `options` are
 * the page's with `modern` set (a worker is a Modern Web surface) and `url`
 * the worker script's final URL, the global's base. A worker has no
 * document, so the hooks that answer for one are not called: alert,
 * script_connected, script_ran, activate, write, timing, screen, zoom,
 * readiness, referrer, last_modified and focus. The other hooks (the
 * clocks, broken, refused, failed, entropy) are called on the worker's
 * thread, with host_opaque; memory and the blob store are read there. The
 * global gets the worker floor (events, timers) and the modern rows
 * exposed to workers. Its requests (fetch, XMLHttpRequest) go to the
 * network the host sets on it (os64_dom_set_network), called on the
 * worker's thread, as a page's are. `name` is the worker's (`new Worker`'s option),
 * `name_length` bytes, copied. `link` is the worker's token, which its
 * posts and its reports name to the provider (os64_dom_set_workers on
 * this binding). `secure` is whether the worker is a secure context, which
 * is its owner's answer (os64_dom_secure_context) when `new Worker` made
 * it, whatever its own address says: a blob: or data: script's says
 * nothing of who made it. */
typedef struct {
    const os64_dom_options_t *options;
    const char *name;
    size_t name_length;
    os64_dom_link_t link;
    bool secure;
} os64_dom_worker_settings_t;
os64_dom_t *os64_dom_create_worker(os64_js_runtime_t *, const os64_dom_worker_settings_t *, os64_js_outcome_t *);

/* Whether the worker's script has called close(): the host runs no task
 * of it after the one that called. False for a window's binding. */
bool os64_dom_worker_closed(const os64_dom_t *);

/* Whether the binding's global is a secure context, as its script's
 * isSecureContext answers: what a host asks of the owner for the worker's
 * settings, on the owner's thread. */
bool os64_dom_secure_context(const os64_dom_t *);

/* `new Worker`'s credentials option (HTML's RequestCredentials), for the
 * fetch of the script. */
typedef enum {
    OS64_DOM_CREDENTIALS_SAME_ORIGIN,
    OS64_DOM_CREDENTIALS_OMIT,
    OS64_DOM_CREDENTIALS_INCLUDE,
} os64_dom_credentials_t;

/* An error a worker's global did not cancel, as its ErrorEvent read:
 * "Uncaught ..." and where it was made. Borrowed for the call. */
typedef struct {
    const char *message;
    const char *filename;
    uint32_t line, column;
} os64_dom_worker_report_t;

/* A script importScripts asked for, as the host had it: its source,
 * decoded, `length` bytes and NUL-terminated; its address after its
 * redirects, which its errors name; and whether it came from off the
 * worker's origin, whose errors the worker is told nothing of (HTML's
 * muted errors). Borrowed until the provider's import_release. */
typedef struct {
    const char *source;
    size_t length;
    const char *url;
    bool muted;
} os64_dom_import_t;

/* THE PROVIDER, one type for both sides; each side calls the verbs that
 * are its own, on the thread that runs its binding. */
typedef struct {
    void *opaque;
    /* The owner's side, `new Worker`: `source` the binding whose realm
     * ran the constructor, which owns the worker; `url` absolute, already
     * of the owner's origin or a blob: or data: URL; `name` `name_length`
     * bytes. Answers the worker's token, or OS64_DOM_NO_LINK when no
     * worker can be started, which the object hears as the `error` of a
     * script that could not be fetched. The worker's messages, errors and
     * end come back through os64_dom_worker_message, _error and _ended on
     * `source`. */
    os64_dom_link_t (*start)(void *opaque, os64_dom_t *source, const char *url, const char *name,
                             size_t name_length, os64_dom_credentials_t credentials);
    /* Both sides: OS64_DOM_LINK_POST to the other (`origin` and
     * `target_origin` NULL), the pack's ownership passing to the host when
     * the answer is OK, and the lane verbs, as a window's link has them
     * (dom/windows.h, A MESSAGEPORT CROSSES A LINK ON A LANE): LANE, a new
     * lane whose low bit is the asking side's role, 0 the owner and 1 the
     * worker; PORT_POST, a port's message on a lane; PORT_CLOSE. A POST or
     * PORT_POST's `follow` is queued behind it, all of it taken or none.
     * CLOSED: not taken, because the worker has ended or is ending, or the
     * host had no memory to queue it: nothing done, and nothing thrown.
     * A PORT_CLOSE with no memory to queue it is FULL instead, and stays
     * owed. What comes back on a lane the host hands to
     * os64_dom_port_message and os64_dom_port_closed, and the closes owed
     * it tells by os64_dom_lanes_settle, on the thread of the side that
     * holds the lane. A runtime keys its lanes by (link, lane) whatever
     * the link's kind, so a worker's token is never one of the window
     * links' in the same runtime. A lane's verb may be asked through the
     * provider of any member of the runtime (the binding's own, else the
     * first member's that has one), so every member's must answer for
     * every worker link of the runtime. */
    os64_dom_link_answer_t (*link)(void *opaque, os64_dom_link_t worker, const os64_dom_link_ask_t *ask);
    /* The owner's side, terminate(): once a worker. */
    void (*terminate)(void *opaque, os64_dom_link_t worker);
    /* The owner's side: its document departed, or its binding was drained,
     * with `worker` not yet handed back its end. The host ends the worker
     * as terminate() does and never names this binding for it again (no
     * message, error or end). Called while the binding is going, so it
     * calls nothing of libdom's. Once a worker, a terminated one too. */
    void (*owner_gone)(void *opaque, os64_dom_link_t worker);
    /* The worker's side: an error its global did not cancel. */
    void (*report)(void *opaque, os64_dom_link_t worker, const os64_dom_worker_report_t *report);
    /* The worker's side, importScripts: the script at `url` (absolute,
     * as the binding parsed it), fetched as HTML's classic worker-imported
     * script is (destination script, mode no-cors), run to its end before
     * this returns. It asks `stop(stop_ctx)` between its waits and gives
     * up when it says yes: the binding checks the script task's budget, as
     * a synchronous XMLHttpRequest's run does. Fills `*script`, the host's
     * until import_release; false when it could not be had (a network
     * error, a response whose type the host does not take for a script,
     * stopped), which the script hears as a NetworkError. NULL: every
     * importScripts with a URL fails so. */
    bool (*import)(void *opaque, const char *url, bool (*stop)(void *stop_ctx), void *stop_ctx,
                   os64_dom_import_t *script);
    void (*import_release)(void *opaque, os64_dom_import_t *script);
} os64_dom_workers_t;

/* The provider, copied; NULL takes it away. With none, `new Worker`
 * makes an object that hears `error` and nothing else, and a worker's
 * postMessage goes nowhere. */
void os64_dom_set_workers(os64_dom_t *dom, const os64_dom_workers_t *workers);

/* What the host hands back, each run NOW as one task of `dom`, between
 * tasks, on its thread: the owner for `worker`'s messages, errors and end
 * (the binding `start` was given), or the worker's own binding for its
 * owner's messages (`worker` its own link). The bytes are borrowed. A
 * message fires `message` (or `messageerror`) at the Worker object or the
 * worker's global, with origin "" and no source; at an object whose
 * worker was terminated, or whose end was taken, it is dropped
 * (UNHEARD). Each port the pack carries opens its lane here; when
 * `refusal->unread` says the pack was never unpacked, the host closes the
 * lanes it names (os64_dom_pack_lanes, with the sender's role) so the
 * sender's ends do not wait for ever, and `refusal->lane` says the pack
 * broke a lane's rule. REFUSED, with `unread` false, asks to be asked
 * again; a host that drops the pack instead closes its lanes as an
 * unread one's. */
os64_dom_arrival_t os64_dom_worker_message(os64_dom_t *dom, os64_dom_link_t worker, const uint8_t *pack,
                                           size_t pack_length, os64_dom_arrival_refusal_t *refusal,
                                           os64_js_outcome_t *outcome);
/* The worker's report, an ErrorEvent at the Worker object (error null),
 * and when nothing cancelled it there the same values at the owner's
 * global. `unhandled` (may be NULL) says whether it reached the object
 * and neither cancelled it: HTML's report then goes to the console, and
 * the host's record. OS64_JS_OK when it fired or was dropped;
 * BAD_ARGUMENT for a missing argument or a call inside a task. */
os64_js_status_t os64_dom_worker_error(os64_dom_t *dom, os64_dom_link_t worker, const os64_dom_worker_report_t *report,
                                       bool *unhandled, os64_js_outcome_t *outcome);
/* The worker has ended and its token names nothing now: `failed` (its
 * script could not be fetched or run, or the host ended it for a failure
 * of its own, such as a task over its budget) fires a plain `error` at the
 * object first. The object is let go of, and no message reaches it
 * after; the lanes of its link end here without a word, as they did at
 * terminate(). */
os64_js_status_t os64_dom_worker_ended(os64_dom_t *dom, os64_dom_link_t worker, bool failed,
                                       os64_js_outcome_t *outcome);

#pragma GCC visibility pop

#endif
