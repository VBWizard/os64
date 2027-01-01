#ifndef YONDER_SCRIPTS_H
#define YONDER_SCRIPTS_H
#include <dom/canvas.h>
#include <dom/media.h>
#include <dom/fullscreen.h>
#include <dom/pointer.h>
#include <os64/js_engine.h>

// A page's SCRIPT HOST (DOM_D7.md § The script host of a page): its runtime
// and binding, made at the page's first need of script (with `frames` on,
// in a cluster the document and its state join then), and the lists HTML's
// script order needs: the parser-blocking script the parse is stopped at,
// the `defer` scripts in document order (a parser-inserted module among
// them), and the scripts READY to run — an `async` one whose source has
// landed, one a script connected that libdom did not run inside the verb,
// a module whose whole graph is compiled (its document's module map,
// modules.h). Every list holds NODES, each with a hold; the engine values
// are libdom's. A classic inline script a verb connected is on none of
// them: libdom runs it inside the verb, and the host keeps an item for its
// record only while it runs.
//
// One task per call: a script, a timer or one event. The host reports each
// task's outcome; a sticky one (a script that ran out its time, or memory)
// retires the runtime, and the page goes on without script.

#include <dom/dom.h>
#include <dom/frames.h>
#include <dom/pointer.h>
#include <dom/windows.h>

#include "diag.h"
#include "load_order.h"
#include "slow_task.h"
#include "census.h"
#include "script_job.h"
#include "storage.h"
#include "worker.h"

typedef struct yonder_scripts yonder_scripts_t;
bool yonder_scripts_finalization_pending(const yonder_scripts_t *);
// Try one cleanup; idle permits consecutive cleanup when no ordinary task is
// ready. Otherwise alternate sources. Each cleanup includes its checkpoint.
bool yonder_scripts_finalization_fire(yonder_scripts_t *, bool idle, os64_js_outcome_t *);
bool yonder_scripts_images_pending(const yonder_scripts_t *);
// Has the provider asked about every image the page's scripts hold, its
// frames' included (os64_dom_images_read).
void yonder_scripts_images_read(const yonder_scripts_t *);
bool yonder_scripts_image_fire(yonder_scripts_t *,os64_js_outcome_t *);
// The page's media elements (dom/media.h): the turn that brings them up to
// date with their sound (no script; true when a task waits), whether one
// of their tasks waits, and one run as a task.
bool yonder_scripts_media_turn(yonder_scripts_t *scripts);
// When that turn is next owed with no news from a session
// (os64_dom_media_next); UINT64_MAX for none.
uint64_t yonder_scripts_media_next(const yonder_scripts_t *scripts);
bool yonder_scripts_media_pending(const yonder_scripts_t *scripts);
bool yonder_scripts_media_fire(yonder_scripts_t *scripts, os64_js_outcome_t *outcome);
// What the page asked of Media Source Extensions and was told (dom/media.h's
// os64_dom_mse_counts); false, zeroed, with no binding or no MediaSource.
bool yonder_scripts_mse_counts(const yonder_scripts_t *scripts, os64_dom_mse_counts_t *out);
// An audio element's controls (player.h): its view, and the person's use
// of them done as script's would be (os64_dom_media_view, _control). A
// control's play is a task, counted and judged as an event's is.
bool yonder_scripts_media_view(yonder_scripts_t *scripts, const os64_html_node_t *node,
                               os64_dom_media_view_t *out);
os64_js_status_t yonder_scripts_media_control(yonder_scripts_t *scripts, const os64_html_node_t *node,
                                              os64_dom_media_control_t what, double value,
                                              os64_js_outcome_t *out);
// The page's media session (AUDIO_YONDER.md § Y.6): what it says of its
// sound (stopped, wanting nothing, while it has no binding or its binding
// was retired; false only when its binding cannot answer now), and a media key's press done as a
// task, counted and judged as an event's is (os64_dom_media_session_state,
// _action).
bool yonder_scripts_media_session(yonder_scripts_t *scripts, os64_dom_media_session_t *out);
os64_js_status_t yonder_scripts_media_session_action(yonder_scripts_t *scripts,
                                                     os64_dom_media_session_action_t action,
                                                     os64_js_outcome_t *out);
// Whether the person has interacted with this document's window (HTML's
// sticky activation: a key, a press or a click that reached it, or a
// window whose notification reaches it), which a media element needs
// before it may make sound (AUDIO_YONDER.md § Autoplay) and
// navigator.userActivation's hasBeenActive answers.
bool yonder_scripts_activated(const yonder_scripts_t *scripts);
// This document's window counts as interacted with from now on, and no
// other window: for a window the person's input reached by way of
// something else, as a press in a frame reaches the frame's ancestors.
void yonder_scripts_activate(yonder_scripts_t *scripts);
// The activation notification for input that reached this document's
// window now, as Chrome 159 spreads it: the window, every window above it,
// and every live window of the page whose origin is the same as its own
// (an opaque origin matches only itself) count as interacted with from now
// on. HTML's own notification reaches the same-origin windows below the
// document alone, not its siblings or theirs. For the person's
// input that reaches the page by way of yonder rather than an event: a
// media key the page acts on, or a sound's own page, which the person
// navigated to (AUDIO_YONDER.md § The media document).
void yonder_scripts_activation_notify(yonder_scripts_t *scripts);
// The same-origin half of the notification, for input that reached a
// window with no host of its own (a frame whose document has no script to
// hear it): `top`, the page's root host, and every live frame host of the
// page whose origin is `origin` count as interacted with from now on.
// The windows above the one the input reached are the caller's to mark.
void yonder_scripts_activation_notify_origin(yonder_scripts_t *top, const way_origin_t *origin);
// This document's window counts as interacted with since `at_us`
// (yonder_now_us's clock), as if the person's activating input had
// reached it then, and no other window: for a host made
// after that input reached its page, a frame's member made by the press
// that touched its frame, or later.
void yonder_scripts_activate_since(yonder_scripts_t *scripts, int64_t at_us);
// HTML's transient activation, which the Fullscreen API needs: true once
// when the person's last activating input reached this document's window,
// itself or by notification, within YONDER_ACTIVATION_US of `now_us`,
// which it then uses up in every window
// of the page (HTML's consume user activation: the next ask, from any of
// them, needs another input). The sticky activation above is untouched.
#define YONDER_ACTIVATION_US 5000000
bool yonder_scripts_activation_consume(yonder_scripts_t *scripts, int64_t now_us);
// The same question asked without using the activation up, as HTML's
// navigation and navigator.userActivation's isActive ask it: true when the
// person's last activating input reached this document's window, itself or
// by notification, within YONDER_ACTIVATION_US. The clock is read only when an
// input has reached it since the last use.
bool yonder_scripts_activation_transient(const yonder_scripts_t *scripts);
// The person answered No to a window this top document asked for
// (WINDOW_OPEN.md § 4): from then on it gets one only for a press. The
// mark is the document's, so it goes with the host.
void yonder_scripts_say_no(yonder_scripts_t *scripts);
bool yonder_scripts_said_no(const yonder_scripts_t *scripts);
// The Fullscreen API's host answers (dom/fullscreen.h), and its element.
void yonder_scripts_fullscreen_settled(yonder_scripts_t *scripts, bool entered);
void yonder_scripts_fullscreen_exit(yonder_scripts_t *scripts);
const os64_html_node_t *yonder_scripts_fullscreen_element(const yonder_scripts_t *scripts);
// The controls' own request for `node` (dom/fullscreen.h's
// os64_dom_fullscreen_request), and whether one could be had for it.
os64_js_status_t yonder_scripts_fullscreen_request(yonder_scripts_t *scripts, const os64_html_node_t *node,
                                                   os64_js_outcome_t *out);
bool yonder_scripts_fullscreen_allowed(const yonder_scripts_t *scripts, const os64_html_node_t *node);
// A `link` or `style` element's sheet, judged by the window: `load` (or
// `error` when `failed`) owed to the element, fired as a task of its own
// and never inside the call that owed it; the node is held until then, and
// fired at even if it has left the document. False when it was not kept
// (no host, no memory, or a page whose scripts are finished): the window
// counts the element as not told. The window owes each element once per
// sheet: per address it asked for, or for a `style`, per text.
bool yonder_scripts_owe(yonder_scripts_t *, const os64_html_node_t *, bool failed);
// A document-owned resource may invalidate a queued completion before its
// task runs. The guard and context remain alive until this host is freed.
bool yonder_scripts_owe_guarded(yonder_scripts_t *, const os64_html_node_t *, bool failed,
                                bool (*valid)(void *), void *ctx);
bool yonder_scripts_owed_pending(const yonder_scripts_t *);
// The owed events, oldest first, until one is heard: true when a task ran
// (a listener heard one, or the runtime one needed could not be made), and
// `*out` is that task's outcome.
bool yonder_scripts_owed_fire(yonder_scripts_t *, os64_js_outcome_t *);
bool yonder_scripts_canvas_bitmap(yonder_scripts_t *, const os64_html_node_t *, canvas_bitmap_t *);
void yonder_scripts_canvas_visit_damage(yonder_scripts_t *,os64_dom_canvas_damage_fn,void *);
// os64_dom_canvas_touches for the host's cluster: what a visit is owed by.
uint64_t yonder_scripts_canvas_touches(const yonder_scripts_t *);
void yonder_scripts_canvas_painted(yonder_scripts_t *, const os64_html_node_t *);

typedef struct {
    // Native host opt-in for the composed callback and browser job policy.
    // Normal Yonder configuration leaves this false pending F4 acceptance.
    bool browser_jobs;
    // The page's document runs in a cluster of its own (yonder.conf's
    // `frames`; IFRAME.md § The Page tree): the runtime, the cluster, the
    // binding and its root context are made at the first need, the window is
    // the context's proxy, and the cluster's browser-job policy and
    // composed callback settings are on whatever `browser_jobs` says. The
    // document and state are the cluster's once admitted, and go to
    // yonder_scripts_document_free, never to their own frees.
    bool frames;
    // With `frames`: the host's hook (frames.h, os64_dom_frames_wanted),
    // given `opaque`, set once the root context is made. NULL sets none.
    os64_dom_frame_wanted_fn frame_wanted;
    // With `frames`: THE NAVIGATION POLICY's question of the window
    // (dom/frames.h § NAVIGATION; scripts.c § The navigation policy), given
    // `opaque` and asked under libdom's provider loans, so it may publish
    // nothing and run no script: whether the document of `target` (the root
    // host or a member) has completely loaded, which a navigation of it
    // that no activation asks for replaces while it has not. NULL answers
    // loaded.
    bool (*navigation_loaded)(void *opaque, const yonder_scripts_t *target);
    // With `frames`, asked as navigation_loaded is: the record of the
    // document of `source` (the root host or a member) as it asks, which
    // the navigation it asks is performed from whatever becomes of
    // `source` before then: the address its Referer is sent from (empty
    // for none), origin, document base URL and encryption (`out`'s
    // source_url, source_origin, source_base,
    // source_encrypted). False when an address does not fit. NULL
    // answers the host's own `url` and origin, its `url` the base, and
    // not encrypted.
    bool (*navigation_source)(void *opaque, const yonder_scripts_t *source, os64_dom_frame_nav_snapshot_t *out);
    // With `frames`, asked as navigation_loaded is: the policy accepted an
    // ask to navigate the document of `target` to `url` (NULL: a reload), so
    // an older ask the window itself holds for it is over, unless the two
    // can both be performed. NULL is a window that holds none.
    void (*navigation_accepted)(void *opaque, const yonder_scripts_t *target, const char *url);
    // A link followed or a form sent in the document of `source` (the root
    // host or a member), given `opaque`: libdom's `follow` option (dom.h),
    // whose rules are this one's.
    bool (*follow)(void *opaque, const yonder_scripts_t *source, const os64_dom_follow_t *ask);
    const char *url;                // the page's address: names, location, a src's base
    uint64_t execution_ms;          // each task's budget (Settings' script time limit)
    size_t memory_bytes;            // the page's script heap (yonder.conf's script_memory_mb); 0: libjs's own
    size_t dom_bytes;               // libdom's share of the page's document side (page_memory_mb); 0: libdom's own
    uint64_t serial;                // names the page to its jobs (yonder_scripts_document_serial)
    void (*alert)(void *opaque, const char *utf8, size_t length);
    // A `src` script's fetch, for any address but a data: one, whose source
    // is read in place: the host submits it and answers its job id, 0
    // when it could not; the source comes back through yonder_scripts_fetched.
    // `said` is what the element's crossorigin and referrerpolicy say.
    uint64_t (*fetch)(void *opaque, uint64_t serial, uint32_t token, const char *url,
                      const char *fallback, const os64_dom_script_options_t *said);
    void (*cancel)(void *opaque, uint64_t job);
    // A `src` script or a module compiled from its source, whose body the
    // cache holds: its blob (libjs's, taken) to be kept where `where` says
    // (BYTECODE_CACHE.md). NULL keeps nothing.
    void (*keep_bytecode)(void *opaque, const yonder_bytecode_t *where, uint8_t *blob, size_t length);
    // A module's fetch for the page's record `diag` (yonder_modules_net_t's
    // `kept`, which this hands on with the record). NULL keeps nothing.
    void (*kept_module)(void *opaque, yonder_diag_t *diag, uint32_t token, const char *url, const char *final,
                        const char *source, size_t length);
    void (*activate)(void *opaque, const os64_html_node_t *node, os64_dom_activation_t what);
    // document.write: the stream's parser takes the text (os64_html_parser_
    // write) and answers its status. Asked only while the script the parse
    // is stopped at runs; any other write is OS64_HTML_BAD_ARGUMENT without
    // asking.
    int64_t (*write)(void *opaque, const char *utf8, size_t length);
    // The document reopened (dom.h's os64_dom_reopen_t, given `opaque`):
    // the parse and the load behind open(), write() and close() once no
    // script of the document's parse is running. Its `insertion` is not
    // asked: the host answers that from its own state. A root's document is
    // never reopened, so the binding of a root is given only that answer,
    // and the rest of this table is a frame's. NULL: the document
    // is never reopened and the binding gets no table (libdom's rule
    // without one: open() and write() with no insertion point throw
    // InvalidStateError, and no write is ignored).
    const os64_dom_reopen_t *reopen;
    uint64_t (*now_ms)(void *opaque);
    // The page's current-layout provider (DOM.md § Geometry), given
    // `opaque`: it answers from a layout of the page as far as it has been
    // built, at the view's size. NULL: a script's measurement throws.
    os64_dom_geometry_provider_t geometry;
    os64_dom_svg_hit_provider_t svg_hit;
    // getBBox's measure provider (dom.h), given `opaque`. NULL: getBBox
    // throws InvalidStateError.
    os64_dom_svg_measure_provider_t svg_measure;
    // elementFromPoint's hit provider (dom.h), given `opaque`. NULL: every
    // point answers null.
    os64_dom_hit_provider_t hit;
    // A range's text rects (dom.h), given `opaque`. NULL: a range's text
    // adds no rect.
    os64_dom_text_rects_provider_t text_rects;
    // The intersection observations' batch (INTERSECTION_OBSERVER.md),
    // given `opaque`: answered only from a layout already current, false
    // when there is none. NULL: the page's observers never observe.
    os64_dom_intersections_provider_t intersections;
    // The resize observations' batch (§ 11), given `opaque`: it may lay
    // the page out, as a script's geometry read does. NULL: the page's
    // resize observers never report.
    os64_dom_resizes_provider_t resizes;
    void *opaque;
    // The window's view, the computed style's provider (given `opaque`)
    // and the session's history, for the Modern Web arc's surface
    // (MODERN_WEB.md § Slice 1b; dom.h): installed in the binding when it
    // is made. The view's and the history's carry their own opaque. Zeroed,
    // a page's view reads as zeros and its history is its own.
    os64_dom_view_provider_t view;
    os64_dom_computed_provider_t computed;
    // innerText's facts (given `opaque`); zeroed, innerText is textContent.
    // The generation of the style they come from (given `opaque`), which
    // keys the focus step; zeroed, the step judges every time it runs.
    os64_dom_text_style_provider_t text_style;
    os64_dom_style_generation_t style_generation;
    os64_dom_image_provider_t images;
    os64_dom_draw_image_fn draw_image_observer;
    // The media elements' host (dom/media.h), with its own opaque; zeroed,
    // a media element plays nothing.
    os64_dom_media_provider_t media;
    // The Fullscreen API's host (dom/fullscreen.h), with its own opaque,
    // given to the page's own document alone (a frame's document has none,
    // so is never allowed full screen); zeroed, neither is the page's.
    os64_dom_fullscreen_provider_t fullscreen;
    os64_dom_text_provider_t canvas_text;
    os64_dom_history_t history;
    // The page's CSS animations as its scripts see them (CSSAnimation and
    // the CSS animation events; dom.h), with their own opaque, which a
    // frame's member is given as its frame's document. Zeroed,
    // getAnimations answers the page's script animations alone.
    os64_dom_css_animations_t css_animations;
    // The page's record (diag.h), borrowed for the host's life: a global
    // the page reached for and did not find, a module that failed (or, with
    // `modern` off, a module script or an import map at all) are written
    // there as they happen. NULL keeps no record.
    yonder_diag_t *diag;
    // The page arrived encrypted (way_head_t.encrypted): what its scripts
    // may do with Secure cookies.
    bool encrypted;
    // The document's sandbox word (os64_dom_options_t.sandbox): a root's is
    // what its response's Content-Security-Policy refuses (0 when it sent
    // no sandbox); a frame's member takes its document's
    // (yonder_frame_document_t.sandbox).
    uint32_t sandbox;
    // The policies the document was born with and the status it came with
    // (os64_dom_options_t.policies, referrer_policy and response_status): a
    // root's are its response's, or a file's read, a frame's member takes
    // its document's
    // (yonder_frame_document_t), `policies_asked` with them. Borrowed for
    // the call: the host holds the list for the binding it makes later.
    struct way_csp_list *policies;
    way_policy_t referrer_policy;
    bool policies_asked;
    uint16_t response_status;
    // A root's document may not hear `unload`: its response's
    // Permissions-Policy does not allow it, under an agent that asks
    // (way_permissions_unload). Each listener it adds is then said in the
    // record, and the host that dispatches the event leaves it out.
    bool unload_refused;
    // A root's own opaque origin when `sandbox` refuses it one: the host
    // token its page minted with the word (dom/frames.h,
    // os64_dom_host_opaque_origin), which its requests carry before its
    // binding is made and its binding is made with, so the page is one
    // origin throughout (frames_origin, yonder_scripts_requester). Id 0
    // (none given) leaves the binding a fresh token of its cluster and the
    // requests before it an opaque origin equal to nothing. Read for a root
    // alone.
    way_origin_t sandbox_origin;
    // The Modern Web arc's surface (os64_dom_options_t.modern), as the
    // page's navigation found the switch.
    bool modern;
    // Shadow trees' surface (os64_dom_options_t.shadow_trees), which takes
    // `modern` too.
    bool shadow_trees;
    // DOM Range's surface (os64_dom_options_t.ranges), which takes `modern`
    // too.
    bool ranges;
    // Media Source Extensions (os64_dom_options_t.media_source), with
    // `modern`, and the fed source's host installed with them.
    bool media_source;
    const os64_dom_web_audio_provider_t *web_audio;
    const os64_dom_audio_live_t *audio_live;
    const os64_dom_audio_graph_t *audio_graph;
    uint8_t *task_marker;
    struct os64_js_task_metrics *task_metrics;
    void (*task_phase)(bool finishing);
    void (*audio_render_observer)(void *handle, int status);
    os64_dom_audio_source_duration_fn audio_source_duration;
    const os64_dom_audio_decode_t *audio_decode;
    const os64_dom_bitmap_decode_t *bitmap_decode;
    os64_dom_fed_provider_t fed;
    // Where the page's localStorage and sessionStorage are kept (storage.h),
    // borrowed for the host's life; NULL keeps them for the page's life.
    yonder_storage_t *storage;
    // The page's navigation timing as far as it has gone, copied; later
    // milestones arrive by yonder_scripts_mark. NULL: its origin is the
    // host's creation.
    const os64_dom_timing_t *timing;
    // The display the page is told it is on (`screen`), in device pixels,
    // and the window's zoom in thousandths as it stands when asked
    // (devicePixelRatio), given `opaque`; NULL is 1000.
    os64_dom_screen_t screen;
    uint32_t (*zoom)(void *opaque);
    // The machine's installed memory in bytes, for navigator.deviceMemory
    // under the Chrome agent (os64_dom_options_t's memory); 0, not known.
    uint64_t memory;
    // A script's requests, fetch() and XMLHttpRequest's (dom.h § A
    // SCRIPT'S REQUESTS), given `opaque`. `request` submits the page
    // `serial`'s request `token` and answers its job id (cancelled through
    // `cancel`), 0 when it could not be begun; its answer comes back through
    // yonder_scripts_answered. `run` runs a synchronous XMLHttpRequest's to
    // its end on this thread, filling `*response`, which `release` frees.
    // `more` is the binding asking for the next bytes of job `id`'s
    // streamed body (os64_dom_network_t's more), which come back through
    // yonder_scripts_piece. `leave` is the page's end for a request that
    // outlives it (os64_dom_network_t's leave): job `id` goes on, its answer
    // no page's; NULL cancels it. A beacon's token is 0, and nothing is told
    // its answer. A NULL `request`: every request is a network error.
    uint64_t (*request)(void *opaque, uint64_t serial, uint32_t token, const os64_dom_request_t *request);
    bool (*run)(void *opaque, uint64_t serial, const os64_dom_request_t *request, bool (*stop)(void *stop_ctx),
                void *stop_ctx, os64_dom_response_t *response);
    void (*release)(void *opaque, os64_dom_response_t *response);
    void (*more)(void *opaque, uint64_t id);
    void (*leave)(void *opaque, uint64_t id);
    // The document's own request, for P1-Da's members (os64_dom_options_t):
    // the Referer it carried ("" or NULL for none), copied; and its
    // response's Last-Modified, epoch seconds, 0 for none (which a zeroed
    // options struct says; no server dates a page to 1970).
    const char *referrer;
    int64_t last_modified;
    // The window's word on the focus, given `opaque`
    // (os64_dom_options_t.focus): the element of this page's document the
    // focus is inside when the binding's own focus names none (a frame's
    // element), or NULL, and whether the page has the focus (yonder's:
    // whether it is on the focus chain). NULL: neither has it.
    bool (*focus)(void *opaque, const os64_html_node_t **focused);
    // Whether `change` is owed as the focus leaves `node` (`leaving`), or
    // the value to judge it by, kept as the focus takes `node`
    // (os64_dom_options_t.commit). NULL: never owed.
    bool (*commit)(void *opaque, const os64_html_node_t *node, bool leaving);
    // The JS ledger (yonder.conf's `ledger`, os64_js_ledger_*): started on
    // the runtime when it is made, with a profile sampled every
    // ledger_sample_ticks of its clock when asked.
    bool ledger, ledger_profile;
    uint64_t ledger_sample_ticks;
    // The timers keep the site that set them (os64_dom_timer_sites), for
    // the record's timers by site (yonder_scripts_timer_site).
    bool timer_sites;
    // The windows a script opens (dom/windows.h), with the provider's own
    // opaque, given to the host's binding and to each frame member's.
    // Zeroed, window.open answers null for a new window.
    os64_dom_windows_t windows;
    // The workers a script starts (dom/workers.h), with the provider's own
    // opaque, given to the host's binding and to each frame member's.
    // Zeroed, a Worker hears `error` and nothing else.
    os64_dom_workers_t workers;
    // A window a script's window.open started (WINDOW_OPEN.md § 6), asked
    // with `opaque` at each top document's runtime, before any author
    // script: true for such a window, with its parent link
    // (OS64_DOM_NO_LINK when it has none) and os64_dom_window_opened's
    // flags. NULL, or false: an ordinary window.
    bool (*opened)(void *opaque, os64_dom_link_t *parent, uint32_t *flags);
    // The window's name carried from its last document (yonder.c § The
    // window's name), TAKEN with `opaque` once a top document's runtime has
    // its binding (and, with `frames`, its root context), before any author
    // script: the bytes, `*length` of them, become the caller's to
    // os64_free, and the window holds none until the document's retire
    // gives the name back (yonder_scripts_window_name). NULL is "". A
    // document whose runtime never gets that far takes nothing.
    char *(*window_name_take)(void *opaque, size_t *length);
    // A root host's retire is beginning, its cluster and every frame
    // context in it going with it, given `opaque` and the root host: the
    // links filed under its frames are severed then, whatever becomes of
    // each frame's own ending, and the binding is still whole, so the
    // window's name can be read back (yonder_scripts_window_name). NULL
    // tells nothing.
    void (*retiring)(void *opaque, const yonder_scripts_t *root);
    // The element of this page's document the window's keyboard focus
    // stands for, or NULL, asked with `opaque` (a frame's member asks with
    // its own document) when the document's binding is made, which takes
    // it with no events (os64_dom_focus_adopt): a binding made after the
    // person focused a field knows where the focus is. NULL asks nothing.
    const os64_html_node_t *(*keyboard_at)(void *opaque);
    // The window's word on whether this page's document has the system's
    // focus, asked with `opaque` as keyboard_at is, when the document's
    // binding is made and before keyboard_at: a binding born while the
    // window is without the focus is
    // told so before it takes the keyboard's element
    // (os64_dom_window_focus), so it lights no :focus and sends no focus
    // events until the word comes. NULL: born holding it.
    bool (*window_word)(void *opaque);
    // A frame's javascript: address (yonder_scripts_address_string) ran,
    // or was skipped in its turn: `host` is the document's host that ran
    // it, `token` the one its queueing gave, `result` what the run left
    // (os64_js_string_result_t; NONE for a run that threw, failed, or never
    // began). Called with `opaque` once the task is over, script off the
    // stack; it may only store: a GIVEN text it keeps is taken by setting
    // `result->text` to NULL, and whatever is left there is freed after.
    // NULL hears nothing.
    void (*address_string)(void *opaque, const yonder_scripts_t *host, uint32_t token,
                           os64_js_string_result_t *result);
} yonder_scripts_options_t;

// Where every realm's console writes (os64_js_install_output's handle),
// for the hosts made from now on: 1 unless this is called. libjs ends a
// page's scripts at a write that fails, so the handle must take writes.
void yonder_scripts_console(int32_t handle);
// That handle, which a worker's console writes to as well.
int32_t yonder_scripts_console_handle(void);

// The script engine's stack, out of yonder's window thread's `stack` bytes
// (SCRIPT_STACK.md § 5): what is left above layout's headroom, which shares
// the thread, clamped to [YONDER_SCRIPT_STACK_MIN, YONDER_SCRIPT_STACK_MAX].
// A stack too small for the headroom and the least, the default 1 MiB or one
// whose size could not be read (0), gives the least: DOM_D10.md's 128 KiB.
#define YONDER_SCRIPT_STACK_MIN ((size_t)128 * 1024)
#define YONDER_SCRIPT_STACK_MAX ((size_t)8 * 1024 * 1024)
#define YONDER_SCRIPT_HEADROOM ((size_t)2 * 1024 * 1024)
size_t yonder_script_stack_limit(size_t stack);

// A host for `doc`, whose control state is `state` (which must outlive it).
// No runtime yet. NULL on no memory.
yonder_scripts_t *yonder_scripts_new(os64_html_document_t *doc, os64_page_state_t *state,
                                     const yonder_scripts_options_t *options);
// Where a page's document and its control state go when the page does, in
// place of os64_page_state_free and os64_html_document_free: freed, state
// first, when no cluster holds them; else handed to the cluster that does,
// which is freed once the host has gone too and no tree that may read its
// effects stands. Every model that borrows the state and every hold on the
// document must be gone first. Either may be NULL.
void yonder_scripts_document_free(os64_html_document_t *doc, os64_page_state_t *state);
// The page's root browsing context with `frames` on, NULL otherwise or
// once the host is retired.
os64_dom_context_t *yonder_scripts_context(const yonder_scripts_t *scripts);
// The page's binding while its runtime lives, NULL before and after.
os64_dom_t *yonder_scripts_binding(const yonder_scripts_t *scripts);

// A FRAME'S HOST (`frames`; IFRAME.md § The Page tree): a touched frame's
// binding and context in its root's cluster, borrowing the root host's
// runtime, and the member host its document's tasks run through
// (yonder_frame_member). Its Page owns it and frees it (yonder_frame_free)
// once yonder_frame_depart has answered true; the root's retire ends every
// one of its frames first, whatever the caller (scripts.c, children_end).
typedef struct yonder_frame yonder_frame_t;
typedef enum {
    YONDER_FRAME_ADMITTED,
    YONDER_FRAME_LIMIT,     // the cluster has made its 65 windows, discarded ones counted
    YONDER_FRAME_MEMORY,    // the page's script heap has less room than a window's admission asks
    YONDER_FRAME_FAILED     // anything else: no memory, the runtime, the door
} yonder_frame_why_t;
typedef struct {
    yonder_frame_t *frame;  // ADMITTED alone
    yonder_frame_why_t why;
    // The document and state are the cluster's from now on, admitted or
    // not: never freed by their own frees nor yonder_scripts_document_free.
    bool consumed;
} yonder_frame_admission_t;
// What a frame's document is to the window, which its member host acts
// for: the window's providers are given the document as their opaque, as a
// root's are given the page's.
typedef struct {
    uint64_t serial;        // the frame Page's: the document's serial, and the window's when it is admitted
    const char *name;       // read at admission: the frame's name, which its context is given; NULL for none
    // Read at admission (yonder_frame_admit): the document is the frame's
    // born about:blank and its window may be kept for the frame's first
    // same-origin document (os64_dom_context_create_initial).
    bool initial;
    const char *referrer;   // document.referrer, copied, as the host judged it; NULL for none
    // HTML's fallback base URL when the document takes its creator's (an
    // about:blank document of its parent's origin, or the base a script
    // that asked for an about:blank had at its ask), or the replaced
    // document's when a javascript: address made it, copied: what its
    // scripts and its binding resolve relative references against before
    // its own `<base href>`, as the host read it now. NULL: its address.
    const char *base;
    // Its cookies are of the address its holder's are of, though it is
    // bound with an origin of its own rather than inheriting its holder's:
    // an about:blank a script asked for, of the asker's origin, which may
    // be the holder's (the holder's own ask) or another, or the document a
    // javascript: address made of a srcdoc one. The host's cookie
    // door gives such a document none while its origin is not that
    // address's.
    bool cookies_of_holder;
    bool encrypted;         // it arrived encrypted: what its scripts may do with Secure cookies
    bool parsed;            // its parse is over: its readiness starts "interactive", not "loading"
    bool loaded;            // its load has begun, or it was aborted: its readiness starts "complete"
    int64_t last_modified;  // its response's Last-Modified, epoch seconds; 0 for none
    // Its sandbox word (way/sandbox.h; IFRAME.md § Sandbox), which the
    // member's binding is made with (os64_dom_options_t.sandbox) and a
    // kept window's arrival carries; 0 for none.
    uint32_t sandbox;
    // The policies it was born with, borrowed (the member holds its own),
    // the referrer policy among them, and the status a violation says it
    // came with (os64_dom_options_t's `response_status`); and whether the
    // window it shows in showed one before, made no binding of, whose
    // policies required
    // (os64_dom_options_t.policies_asked).
    struct way_csp_list *policies;
    way_policy_t referrer_policy;
    bool policies_asked;
    uint16_t response_status;
    // Its navigation timing as far as it has gone, copied at admission and
    // at a renew: its origin is when the navigation that made it began, so
    // a window made late reads the clock one made at once reads; later
    // milestones arrive by yonder_scripts_mark. NULL: begun now (a renew
    // keeps the window's origin and clears the milestones).
    const os64_dom_timing_t *timing;
} yonder_frame_document_t;
// Admits `doc` and `state` (the frame's document, at `url`, and its state,
// with whatever borrows them; a document still being parsed may be one) as
// the frame of `element`, in the document of `holder`'s binding (NULL: the
// root's own), its member host acting for `document`. Its origin is
// `origin`, a new opaque one of the cluster's for an opaque `origin`, and
// with NULL its holder's (an about:blank document's). Its context is
// initial when `document->initial` says so. Made from the host's
// hook (yonder_scripts_options_t.frame_wanted), with script on the stack,
// as libdom allows a child to be.
yonder_frame_admission_t yonder_frame_admit(yonder_scripts_t *root, yonder_frame_t *holder, os64_html_document_t *doc,
                                            os64_page_state_t *state, const os64_html_node_t *element,
                                            const char *url, const way_origin_t *origin,
                                            const yonder_frame_document_t *document);
// The admitted frame navigates: `doc` and `state` (as admit's, `url`,
// `origin` and `document` too) become its document, through a binding made for them that
// replaces the frame's in its context (frames.h, os64_dom_context_replace),
// the window object the same, the old binding finished. `frame` is the
// frame itself when that worked. Refused by the cluster (its windows
// spent, no memory, the runtime), the candidate binding, if one was made,
// is departed and the frame's context discarded and its binding finished as far as the
// runtime allows; refused before anything is made (a dead root, or the
// frame or its holder no longer LIVE), nothing is touched. Either way the
// caller's yonder_frame_depart does what is left and says whether the
// host may be freed, and `consumed` says whether the document and state
// are the cluster's even so. Called with the engine idle, never with
// script on the stack.
yonder_frame_admission_t yonder_frame_navigate(yonder_frame_t *frame, yonder_frame_t *holder, os64_html_document_t *doc,
                                               os64_page_state_t *state, const char *url, const way_origin_t *origin,
                                               const yonder_frame_document_t *document);
// THE KEEP (frames.h): the admitted frame's next document, of `origin`
// (NULL in yonder_frame_keeps and in the arrival's record: a document
// that inherits, a srcdoc one, of the origin the born about:blank was
// bound with, its holder's), in
// the window its born about:blank was shown in, which `document->initial`
// at its admission allowed. yonder_frame_keeps says whether the frame
// would (live, its member serving, and os64_dom_context_keeps). The
// prepare asks libdom for the record (NULL, with nothing changed, when it
// refuses); the caller makes the arrival parser in the frame's arena
// (os64_html_parser_for_arrival) and hands both to yonder_frame_keep,
// which commits them (false: the commit refused, the record and the
// parser still the caller's, to abandon and destroy). Then, before any
// script can run, yonder_frame_renew renews the member for the document
// at `url`: `document`'s facts, its serial the document's from now on,
// the window serial unchanged, its cookies its own address's unless it
// `inherits` (a srcdoc document), when they stay its holder's. Called
// with the engine idle, never with script on the stack.
bool yonder_frame_keeps(const yonder_frame_t *frame, const way_origin_t *origin);
os64_dom_keep_t *yonder_frame_keep_prepare(yonder_frame_t *frame, const os64_dom_keep_arrival_t *arrival);
bool yonder_frame_keep(yonder_frame_t *frame, os64_dom_keep_t *keep, os64_html_parser_t *arrival);
void yonder_frame_renew(yonder_frame_t *frame, const char *url, bool inherits, const yonder_frame_document_t *document);
// Whether the frame's context reads removed (its element, or one above it,
// left or moved in its holder's document) while it is still to be discarded.
bool yonder_frame_removed(const yonder_frame_t *frame);
// Whether the frame's turns may run its work now: live, its root host and
// its member host alive, its context active as admitted and not read
// removed (a removed context reads active until its discard).
bool yonder_frame_serves(const yonder_frame_t *frame);
// The root host the frame was admitted under, while the frame is held.
yonder_scripts_t *yonder_frame_root(const yonder_frame_t *frame);
// The frame's next timer, posted message and animation frame, as the
// root's host reads its own (yonder_scripts_timer_next ...): UINT64_MAX
// for none, and for a frame not served. A timer's 0 is custom element
// reactions owed, run in a timer's place. They say when, and
// yonder_frame_task_due which runs first.
uint64_t yonder_frame_timer_next(const yonder_frame_t *frame);
uint64_t yonder_frame_message_next(const yonder_frame_t *frame);
uint64_t yonder_frame_animation_next(const yonder_frame_t *frame);
// yonder_scripts_task_due for a frame; NONE for one not served.
os64_dom_task_t yonder_frame_task_due(const yonder_frame_t *frame, uint64_t now, uint64_t *number);
// Both halves of the frame's rendering step in one ask: when its animation
// frame callbacks are due (yonder_frame_animation_next's answer), and in
// `*step` when its Web Animations update step is, as the root's host reads
// its own (yonder_scripts_web_animations_next). UINT64_MAX for none, and
// both for a frame not served.
uint64_t yonder_frame_rendering_next(const yonder_frame_t *frame, uint64_t *step);
// A ready script, picture or sheet event or media task makes a served frame
// runnable now. Otherwise return the earlier timer or message, UINT64_MAX if
// idle or the frame is no longer served.
uint64_t yonder_frame_task_next(const yonder_frame_t *frame);
// The source of the frame's last message task, by its kind.
const char *yonder_frame_message_kind(const yonder_frame_t *frame);
// One task of the frame's, run through its member as the root host's fires
// run its own: true when one ran, `out` its outcome, which is the root's
// (one runtime): a sticky one retires the root, and its frames with it.
// The member's per-task records and the root's start again first, since a
// frame's task may report through the root's binding. Nothing runs for a
// frame not served.
bool yonder_frame_timer_fire(yonder_frame_t *frame, uint64_t now, os64_js_outcome_t *out);
bool yonder_frame_message_fire(yonder_frame_t *frame, uint64_t before, os64_js_outcome_t *out);
// A message another window's link brought, run as yonder_scripts_window_message
// runs one in the frame's member.
bool yonder_frame_window_message(yonder_frame_t *frame, os64_dom_link_t link,
                                 const os64_dom_window_message_t *message, os64_dom_arrival_t *arrival,
                                 os64_dom_arrival_refusal_t *refusal, os64_js_outcome_t *out);
// A worker's item, run as yonder_scripts_worker_item runs one in the
// frame's member.
bool yonder_frame_worker_item(yonder_frame_t *frame, yonder_worker_item_t *item, os64_js_outcome_t *out);
bool yonder_frame_animation_fire(yonder_frame_t *frame, uint64_t now, uint64_t frame_us, os64_js_outcome_t *out);
bool yonder_frame_web_animations_update(yonder_frame_t *frame, uint64_t now, uint64_t frame_us,
                                        os64_js_outcome_t *out);
// The `load` or `error` of one picture in the frame's document, and the
// decode() promises it settles, as yonder_scripts_image_fire runs a root's.
bool yonder_frame_image_fire(yonder_frame_t *frame, os64_js_outcome_t *out);
bool yonder_frame_media_fire(yonder_frame_t *frame, os64_js_outcome_t *out);
// The sheets' `load` and `error` owed the frame's elements, as
// yonder_scripts_owed_fire runs a root's: true when one ran (it was heard,
// or its dispatch failed).
bool yonder_frame_owed_fire(yonder_frame_t *frame, os64_js_outcome_t *out);
// The reactions and mutation records the agent is owed
// (yonder_scripts_reactions_run), run as those fires run a task.
bool yonder_frame_reactions_fire(yonder_frame_t *frame, os64_js_outcome_t *out);
// The birth loads the frame's document is owed (yonder_scripts_births),
// run as those fires run a task.
bool yonder_frame_births_fire(yonder_frame_t *frame, os64_js_outcome_t *out);
// One of the view's events for the frame's document (os64_dom_view_step on
// its member's binding: the root's door, yonder_scripts_view_step, refuses
// a member), run as those fires run a task. It stamps the member's view
// clock as the root's door stamps the root's, so yonder_scripts_view_due
// paces a frame's view steps as it paces the root's.
bool yonder_frame_view_step(yonder_frame_t *frame, os64_js_outcome_t *out);
// A ready script of the frame's document (yonder_scripts_step), one a
// script connected (yonder_scripts_step_connected), or the one its parse
// waits for (yonder_scripts_run_blocking), as those fires run one.
bool yonder_frame_script_fire(yonder_frame_t *frame, os64_js_outcome_t *out);
bool yonder_frame_connected_fire(yonder_frame_t *frame, os64_js_outcome_t *out);
bool yonder_frame_blocking_fire(yonder_frame_t *frame, os64_js_outcome_t *out);
// `event` dispatched at `node` of the frame's document as a task of the
// frame's, moving its readiness as yonder_scripts_dispatch moves a root's:
// true when the frame heard it, which is when it is counted and judged.
bool yonder_frame_dispatch_fire(yonder_frame_t *frame, const os64_html_node_t *node, const os64_dom_event_t *event,
                                os64_js_outcome_t *out);
// The frame's document parsed (yonder_scripts_interactive), and its next
// deferred script (yonder_scripts_step_deferred), as those fires run one.
bool yonder_frame_interactive_fire(yonder_frame_t *frame, os64_js_outcome_t *out);
bool yonder_frame_deferred_fire(yonder_frame_t *frame, os64_js_outcome_t *out);
// The readystatechange the frame's document's abort fired
// (yonder_scripts_abort), dispatched at that document as a task of the
// frame's, on a modern page alone, as a readiness's move fires it
// (os64_dom_readiness_after leaves "complete" where it is, so nothing
// moves twice). True when the frame heard it.
bool yonder_frame_aborted_fire(yonder_frame_t *frame, os64_js_outcome_t *out);
// A FRAGMENT NAVIGATION of the frame's document to `url`, told to its
// binding (os64_dom_history_moved: its address, a null state) before the
// window moves anything of its own: false, nothing changed, when the frame
// serves no task or there was no memory. Its event follows as a task of
// the frame's (yonder_frame_history_fire), true when the frame heard it
// (a listener for the event), which is when it is counted and judged.
bool yonder_frame_fragment(yonder_frame_t *frame, const char *url);
bool yonder_frame_history_fire(yonder_frame_t *frame, const os64_dom_history_event_t *event, os64_js_outcome_t *out);
// A person's input in the frame's document, as a task of the frame's: the
// member's activation noted whether or not anything hears it (a key, a
// press, a click: yonder_scripts_dispatch's rule), then `event` dispatched
// at `node` as yonder_frame_dispatch_fire dispatches it, `*prevented`
// saying whether a listener cancelled it. True when the frame heard it.
bool yonder_frame_input_fire(yonder_frame_t *frame, const os64_html_node_t *node, const os64_dom_event_t *event,
                             bool *prevented, os64_js_outcome_t *out);
// A person's submission of `form` by `submitter` in the frame's document,
// validated by its member as yonder_scripts_form_validate validates a
// root's, as a task of the frame's. False, `valid` true and nothing run,
// for a frame not served or a validation that ran no task.
bool yonder_frame_form_validate(yonder_frame_t *frame, const os64_html_node_t *form,
                                const os64_html_node_t *submitter, bool *valid, os64_js_outcome_t *out);
// A pointer sample in the frame's document, through its member's own
// pointer state (yonder_scripts_pointer, `*ran` its answer). False, with
// nothing run, for a frame not served.
bool yonder_frame_pointer_fire(yonder_frame_t *frame, const os64_dom_pointer_sample_t *sample,
                               os64_dom_pointer_default_t action, void *opaque, bool *ran, os64_js_outcome_t *out);
// The frame's MEMBER HOST: a yonder_scripts_t for the frame's current
// document, whose per-task records (yonder_scripts_task_address,
// yonder_scripts_task_us, yonder_scripts_written) are its tasks', whose
// record is its root's, and which reads alive while it and its root are.
// It has no runtime or blob store of its own: the readers of the runtime's
// facts (yonder_scripts_heap_bytes, yonder_scripts_collector, the ledger's
// ...), of the blob store, the budget and the task count answer the root's
// (once its root is freed, the runtime's facts and the blob store answer
// none). A door of the
// runtime's or of the page on screen's loop (yonder_scripts_census,
// yonder_scripts_idle_before, yonder_scripts_view_step ...) refuses it.
// NULL for NULL; a new one when a navigation replaces the frame's binding.
yonder_scripts_t *yonder_frame_member(const yonder_frame_t *frame);
// One step of the frame's departure: its context discarded (and with it
// its frames' contexts), then its binding finished. True once its storage
// may be freed; false asks again at a later safe moment. NULL is true.
// `removed`: the frame's element, or an ancestor frame's, left its
// document (os64_dom_context_discard's word), false for any other reason
// it goes (the document holding it replaced, a refused commit).
bool yonder_frame_depart(yonder_frame_t *frame, bool removed);
// The frame's binding while it is live, NULL after; its context always.
os64_dom_t *yonder_frame_binding(const yonder_frame_t *frame);
os64_dom_context_t *yonder_frame_context(const yonder_frame_t *frame);
// Frees a frame whose departure has answered true (anything else ends the
// program: storage a live binding's providers name). NULL is a no-op.
void yonder_frame_free(yonder_frame_t *frame);
// A navigation the policy accepted (scripts.c § The navigation policy), as
// the frames' turn takes it: what was asked and the address it resolved
// to, whether libdom made it a replacement (the target not yet loaded and
// no activation, or `replace()`), the source's transient activation when
// it asked, the asking document's address (`from`, the Referer),
// origin (the initiator), document base URL (`base`) and encryption as
// they were at the ask, which an about:blank it asks for is made of, and
// when the ask was made on yonder's clock (`asked_us`, where its
// navigation's time origin is), and the blob: entry libdom took at the ask
// for a blob: address (`blob`, frames.h's request.blob), a hold of this
// copy's own that its taker releases (NULL for none), the asking
// document's policies then (`policies`, held as the blob is, and
// `referrer_policy`), which a document made of the asker's takes, the
// referrer policy the request itself goes under (`request_policy`), and
// the source's sandbox word (`sandbox`, the request's `restrictions`). It
// names no window
// of the source's: a request outlives its source (frames.h § NAVIGATION),
// which may have been removed, replaced or navigated since.
typedef struct {
    os64_dom_frame_nav_action_t action;
    bool replace, activated, encrypted;
    char url[OS64_DOM_URL_MAX];
    char from[OS64_DOM_URL_MAX];
    char base[OS64_DOM_URL_MAX];
    way_origin_t origin;
    uint64_t asked_us;
    os64_dom_blob_t *blob;
    struct way_csp_list *policies;
    way_policy_t referrer_policy, request_policy;
    uint32_t sandbox;
} yonder_navigation_t;
// Whether root host `root`'s policy accepted an ask since the mark was
// last cleared, which the frames' turn does before it takes them: a field
// read, so a root nobody asked costs that turn one compare. NULL: false.
bool yonder_scripts_navigations_owed(const yonder_scripts_t *root);
void yonder_scripts_navigations_clear(yonder_scripts_t *root);
// Takes `context`'s accepted navigation (frames.h,
// os64_dom_context_navigation_dispatch, which asks the policy again and
// every generation again) into `*out`: true when there was one still good.
// `root` is the page's root host, `context` its own or a frame's. With the
// engine idle, as the dispatch needs.
bool yonder_scripts_navigation_take(yonder_scripts_t *root, os64_dom_context_t *context, yonder_navigation_t *out);
// The root's cluster's count of contexts marked removed (frames.h,
// os64_dom_cluster_frames_removed); 0 with no runtime. A host that saw the
// same number last time has no removed frame to look for.
uint64_t yonder_scripts_frames_removed(const yonder_scripts_t *scripts);
// The root's cluster's count of acts answered quietly because a window had
// retired (frames.h, os64_dom_cluster_quiet_acts); 0 with no runtime.
uint64_t yonder_scripts_quiet_acts(const yonder_scripts_t *scripts);
// A frame's finish said the runtime failed: the root is to be retired
// (yonder_scripts_depart) at the window's next safe moment.
bool yonder_scripts_frames_failed(const yonder_scripts_t *scripts);
// Frames whose root retired before they finished, since the program
// started (children_end): left to the cluster's drain. `busy`, when not
// NULL, takes how many of them were left because a call answered BUSY
// (the rest because the runtime had failed).
size_t yonder_scripts_frames_left(size_t *busy);
// The binding's layout counts; after retirement, the last ones it had.
os64_dom_geometry_stats_t yonder_scripts_geometry_stats(yonder_scripts_t *scripts, bool reset);
// Session count of reclaimed teardown leaks, including owners already freed.
// Owner-thread only. Fixtures require zero except deliberate leak probes.
size_t yonder_scripts_teardown_leaks(void);
// Drops the lists, drains the binding, destroys the runtime (reporting and
// reclaiming a leak, DOM_D8.md; other engine invariant violations stay
// fatal), frees the binding's records and releases every hold, in DOM.md's
// teardown order. Cancels the fetches still out. NULL is a no-op. A
// cluster's binding (`frames`) is freed with its cluster, which waits for
// the page's yonder_scripts_document_free.
void yonder_scripts_free(yonder_scripts_t *scripts);

// The parser stopped at `script`. What the stream does next: RESUME at
// once (a script that does not run, a `defer`/`async` one whose fetch has
// been started, or a module, whose graph is begun), or BLOCK: the parse
// waits for this script, which runs
// once yonder_scripts_blocking_ready says its source is in hand (an inline
// script's is already, an import map's too; a `src` script's comes with
// its fetch, or out of its data: address as it is prepared).
typedef enum { YONDER_STOP_RESUME, YONDER_STOP_BLOCK } yonder_stop_t;
yonder_stop_t yonder_scripts_parser_stop(yonder_scripts_t *scripts, os64_html_node_t *script);
// Whether the script the parse is stopped at can run now: its source is in
// hand, or its fetch failed (it is then skipped).
bool yonder_scripts_blocking_ready(const yonder_scripts_t *scripts);
// Whether the parse waits at a script of this host's that has not run.
bool yonder_scripts_blocked(const yonder_scripts_t *scripts);
// A root's runtime and binding made now, as its first need of script makes
// them (a frame's first script joins the root's context): false when they
// could not be, the host retired as a run's failure retires it, with why
// in `outcome` for the caller to say as a task's failure is said (status
// OK when the host was already dead).
bool yonder_scripts_bind(yonder_scripts_t *scripts, os64_js_outcome_t *outcome);
// Runs the script the parse is stopped at (one task), the one task whose
// document.write reaches the parser. False when there is none to run; a
// failed fetch is said in the outcome and runs nothing.
bool yonder_scripts_run_blocking(yonder_scripts_t *scripts, os64_js_outcome_t *outcome);

// The document's parse is over: its readiness goes from "loading" to
// "interactive", in the host's mirror and in its binding, with
// readystatechange fired on a modern page (os64_dom_interactive). True when
// something heard it, which is when it is counted as a task and judged. One
// past "loading" moves nothing. `heard` asks beforehand, and moves nothing.
bool yonder_scripts_interactive(yonder_scripts_t *scripts, os64_js_outcome_t *outcome);
bool yonder_scripts_interactive_heard(const yonder_scripts_t *scripts);
// The host's document ABORTED (a navigation of its frame started, as in
// Chrome 159: yonder.c frame_abort): what waits for its parse is released
// and never runs (the script the parse is stopped at, and every `defer`
// script and deferred module, fetching or ready: no parse goes on and none
// ends), and its readiness is "complete" (yonder_scripts_complete). An
// async script, a script-inserted one, an async module, the timers and
// the messages are untouched and run on, and a script prepared from now on
// is fetched and run as before. True when the readiness moved.
bool yonder_scripts_abort(yonder_scripts_t *scripts);
// The host's document reads "complete" from now on, in the host's mirror
// and in its binding (os64_dom_abort), with nothing fired: true when it
// moved. One already "complete", or a host that serves no more, moves
// nothing.
bool yonder_scripts_complete(yonder_scripts_t *scripts);
// Whether a script of the host is running now: an item run_item runs, or
// one libdom runs inside a verb. What the frames' tripwire asks
// (yonder.c s_frames_abort_inside): a document is never aborted under its
// own script.
bool yonder_scripts_running(const yonder_scripts_t *scripts);
// What the document's load still waits for (load_order.h): the next `defer`
// script or deferred module, in document order, which DOMContentLoaded waits
// for; and the scripts that run as they land, which `load` waits for: an
// `async` one, a module so marked, and what a script connected with a `src`
// or as a module, but the one running. NONE for a host that is dead.
// async_runs counts those that have run or been failed.
load_script_t yonder_scripts_deferred(const yonder_scripts_t *scripts);
load_script_t yonder_scripts_async(const yonder_scripts_t *scripts);
uint32_t yonder_scripts_async_runs(const yonder_scripts_t *scripts);
// For a record. async_waits: how many of those `load` waits for, and one of
// them, by its name: the first still out, or the first in hand (`out` says
// which). async_last: the last that ran, or was failed, before `load` began,
// and when, on the navigation timing's clock. The names are the host's,
// NULL for none.
const char *yonder_scripts_async_waits(const yonder_scripts_t *scripts, uint32_t *count, bool *out);
const char *yonder_scripts_async_last(const yonder_scripts_t *scripts, uint64_t *at_us);
// The next deferred script run, or failed, as one task: the load's order
// says when. False when none is in hand.
bool yonder_scripts_step_deferred(yonder_scripts_t *scripts, os64_js_outcome_t *outcome);

// One ready script, if there is one: an async or connected script whose
// source is in hand. False when nothing is ready (a fetch may still be out).
bool yonder_scripts_step(yonder_scripts_t *scripts, os64_js_outcome_t *outcome);
bool yonder_scripts_pending(const yonder_scripts_t *scripts);
// Whether a script of the page is still being fetched: a `src` script, or
// a module script whose graph is not all in.
bool yonder_scripts_fetching(const yonder_scripts_t *scripts);
// A script a verb connected with no `src` that libdom did not run inside
// the verb: an import map, or a classic script too long to run, which is
// failed in its place. Run before the parse goes on, ahead of any async
// script that landed first. False when none waits.
bool yonder_scripts_step_connected(yonder_scripts_t *scripts, os64_js_outcome_t *outcome);
bool yonder_scripts_connected_pending(const yonder_scripts_t *scripts);
// A connected script QUEUED (the finished-document fixtures queue a static
// page's this way; libdom's notice queues every kind but a classic inline
// script, which it runs inside the verb, SCRIPT_INSIDE.md): a classic
// inline one is ready at once, and so is an import map, a `src` one is
// fetched (one at a data: address is ready at once), and a module is prepared as a parser's would be, but runs when
// its graph is ready.
void yonder_scripts_connected(yonder_scripts_t *scripts, const os64_html_node_t *script);
// The record's key for a script: `script <address>` for a `src` script's
// whole address, else `script <name>`, with ` in <frame_url>` when a frame
// ran it (frame_url non-NULL) and the name is not the frame's own address
// or that and a fragment. A script run as a task and one run inside a verb
// are keyed by it alike.
void yonder_scripts_record_key(const char *name, const char *address, const char *frame_url,
                               char *out, size_t cap);
// The page's `<link rel=modulepreload>` elements (HTML § Link type
// "modulepreload"): each one's module, with its imports, begun in the page's
// module map, where a module script or an import finds it fetched once; it
// runs nothing. It walks the whole tree, so it may be asked again as the
// parse goes on: a link it saw already names a module the map holds, and
// begins nothing again. With the Modern Web surface only, which runs
// modules.
void yonder_scripts_preload(yonder_scripts_t *scripts);
// A `javascript:` link followed (HTML § 7.4.2.3.3): the address after its
// scheme, then `#` and the fragment when it has one, as the address spells
// it (libpage's os64_page_request_t), percent-decoded and read as UTF-8, is
// queued as a classic script of the page's, ready now and run as one task
// in its turn, named `javascript:#inline-<n>` on the page's record. A
// string it evaluates to is not made the page (DECLINED.md). False, and
// nothing queued, when the host is retired, the code is longer than a
// script may be, the page has run out of scripts, or memory ran out. True
// with nothing queued when the document's sandbox refuses scripts
// (WAY_SANDBOX_SCRIPTS), which a FAILED "sandbox" line says.
bool yonder_scripts_address(yonder_scripts_t *scripts, const char *url, const char *fragment);
// A FRAME navigated to a `javascript:` address (HTML's "navigate to a
// javascript: URL"): `url` whole, its fragment in it, decoded and queued
// as a link's code is, in this host's document, its completion value
// handed to options.address_string once it has run. QUEUED with
// `*token` (from 1); REFUSED, nothing queued, when the document's sandbox
// refuses scripts (a FAILED "sandbox" line says so); FAILED, nothing
// queued, when the host is retired, the code is longer than a script may
// be, the page has run out of scripts, or memory ran out.
typedef enum { YONDER_ADDRESS_QUEUED, YONDER_ADDRESS_REFUSED, YONDER_ADDRESS_FAILED } yonder_address_queue_t;
yonder_address_queue_t yonder_scripts_address_string(yonder_scripts_t *scripts, const char *url, uint32_t *token);
// Whether the address queued as `token` waits to run: false once it has
// run, been cancelled, or gone with a retired host.
bool yonder_scripts_address_waiting(const yonder_scripts_t *scripts, uint32_t token);
// Whether the address queued as `token` is the task running now: asked by
// what its own code calls.
bool yonder_scripts_address_running(const yonder_scripts_t *scripts, uint32_t token);
// The address queued as `token` never runs, if it waits: a navigation of
// its frame began first. It hears nothing (options.address_string).
void yonder_scripts_address_cancel(yonder_scripts_t *scripts, uint32_t token);
// A fetch came back: `source` is UTF-8 and borrowed, NULL when it failed;
// `final_url` the response's address after its redirects (NULL or empty:
// the address asked for), which the script is named by from then on, and
// muted by when its element asked without CORS. `bytecode`, when the cache
// holds the script's body, is TAKEN (freed whatever becomes of the script):
// the compiled form read beside it, and where a compile's is kept.
void yonder_scripts_fetched(yonder_scripts_t *scripts, uint32_t token, const char *source,
                            size_t length, const char *final_url, yonder_bytecode_t *bytecode);

// One event at `node`, or at window (NULL), as os64_dom_dispatch. A page
// whose script never ran makes its runtime here if an element carries an
// on<type> attribute for this event (a page may be all handlers); otherwise
// nothing hears.
// One native pointer sample is one script task, including compatibility events.
os64_js_status_t yonder_scripts_pointer(yonder_scripts_t *, const os64_dom_pointer_sample_t *,
                                        os64_dom_pointer_default_t, void *, bool *ran, os64_js_outcome_t *);
void yonder_scripts_pointer_cancel(yonder_scripts_t *);
bool yonder_scripts_pointer_active(const yonder_scripts_t *);
// The press in the document inside `frame`, an <iframe> of the page's, as
// `:active` in the page (os64_dom_pointer_frame_press): `down` false ends
// it, whatever `frame` is. No task, since no script runs.
void yonder_scripts_frame_press(yonder_scripts_t *, const os64_html_node_t *frame, bool down);
// libdom's answer to whether a press at `node` is a disabled form control's
// or inside one (os64_dom_pointer_press_disabled), in *disabled; false when
// the page has no live binding to ask.
bool yonder_scripts_press_disabled(const yonder_scripts_t *, const os64_html_node_t *node, bool *disabled);

os64_js_status_t yonder_scripts_dispatch(yonder_scripts_t *scripts, const os64_html_node_t *node,
                                         const os64_dom_event_t *event, bool *prevented,
                                         os64_js_outcome_t *outcome);
// A person's move of the focus in the page's document, `how` at `node`
// (os64_dom_focus_at), as a task of the page's: true when one ran, which is
// when it is counted and judged.
// A page with no runtime makes one only for an on<type> attribute naming
// focus, blur or change. yonder_frame_focus_fire is the same in a frame's
// document, as a task of the frame's.
bool yonder_scripts_focus(yonder_scripts_t *scripts, const os64_html_node_t *node, os64_dom_focus_how_t how,
                          os64_js_outcome_t *outcome);
bool yonder_frame_focus_fire(yonder_frame_t *frame, const os64_html_node_t *node, os64_dom_focus_how_t how,
                             os64_js_outcome_t *outcome);
// The page's focused element (os64_dom_focused), or NULL; false when the
// page has no live runtime, which keeps no focus to follow.
bool yonder_scripts_focused(const yonder_scripts_t *scripts, const os64_html_node_t **focused);
// The window's word on whether the page's document has the focus
// (os64_dom_window_focus): true when the change ran a task, its focused
// element's focus and focusin or blur and focusout, which is then counted
// and judged. yonder_frame_window_focus is the same in a frame's document.
bool yonder_scripts_window_focus(yonder_scripts_t *scripts, bool has, os64_js_outcome_t *outcome);
bool yonder_frame_window_focus(yonder_frame_t *frame, bool has, os64_js_outcome_t *outcome);
// The window's word as the page's binding holds it
// (os64_dom_window_has_focus); false with no live runtime.
bool yonder_scripts_window_has(const yonder_scripts_t *scripts);
// The focus's part of the rendering update (os64_dom_focus_step): true
// when it let the focused element go in a task, counted and judged as a
// task is. yonder_frame_focus_step is the same in a frame's document.
bool yonder_scripts_focus_step(yonder_scripts_t *scripts, os64_js_outcome_t *outcome);
bool yonder_frame_focus_step(yonder_frame_t *frame, os64_js_outcome_t *outcome);
// Whether that step has work for the next frame (os64_dom_focus_step_owed);
// false with no live runtime.
bool yonder_scripts_focus_step_owed(yonder_scripts_t *scripts);
// AUTOFOCUS (os64_dom_autofocus_flush, FOCUS.md § 4): whether a binding
// this host makes hears autofocus candidates at all (libdom's mutation
// listener, which a binding has under the Modern Web or with frames on);
// whether the document's share holds candidates, is open and can run its
// task now; the flush of
// the share, `*took` set when it found a candidate to focus, true when it
// focused one in a task, counted and judged as a task is; and the share
// dropped (emptied, left open) or closed (emptied, taking no more).
// yonder_frame_autofocus_flush is the flush in a frame's document.
bool yonder_scripts_autofocus_kept(const yonder_scripts_t *scripts);
bool yonder_scripts_autofocus_owed(const yonder_scripts_t *scripts);
bool yonder_scripts_autofocus_flush(yonder_scripts_t *scripts, bool *took, os64_js_outcome_t *outcome);
bool yonder_frame_autofocus_flush(yonder_frame_t *frame, bool *took, os64_js_outcome_t *outcome);
void yonder_scripts_autofocus_drop(yonder_scripts_t *scripts);
void yonder_scripts_autofocus_close(yonder_scripts_t *scripts);
// A key the window took for the page (os64_dom_key_seen): this document's
// press flag cleared. Each document keeps its own; the window tells each.
void yonder_scripts_key_seen(yonder_scripts_t *scripts);
// Whether `type` could be heard. Before the page has a runtime, whether an
// on<type> attribute in the document names it, looked at once per tree
// version.
bool yonder_scripts_listens(yonder_scripts_t *scripts, const char *type);
// A person's submission of `form` by `submitter`, validated by the page as
// os64_dom_form_validate does, before its submit event. A page whose script
// never ran makes its runtime here if an element carries an oninvalid or an
// onsubmit attribute; a page with no runtime otherwise leaves `valid` true, and the
// model's own validation in the submission decides. True when a task ran
// (or the runtime it needed could not be made), and `outcome` says how.
bool yonder_scripts_form_validate(yonder_scripts_t *scripts, const os64_html_node_t *form,
                                  const os64_html_node_t *submitter, bool *valid, os64_js_outcome_t *outcome);
// The sentence the page's last report gave for `node`
// (os64_dom_report_message); false when it was not of `node`.
bool yonder_scripts_report_message(const yonder_scripts_t *scripts, const os64_html_node_t *node, char *out,
                                   size_t cap);
// The last thing the page's scripts said on the status line, kept so the
// page's arrival, which writes the status line, can say it again. NULL when
// nothing was said.
void yonder_scripts_set_note(yonder_scripts_t *scripts, const char *line);
const char *yonder_scripts_note(const yonder_scripts_t *scripts);
uint64_t yonder_scripts_timer_next(const yonder_scripts_t *scripts);
// Which of the page's own queued tasks is first at `now`, and its number
// (os64_dom_task_due); NONE for a host with no page to run one in.
os64_dom_task_t yonder_scripts_task_due(const yonder_scripts_t *scripts, uint64_t now, uint64_t *number);
bool yonder_scripts_timer_fire(yonder_scripts_t *scripts, uint64_t now, os64_js_outcome_t *outcome);
// The site that set the timer the last fire ran (os64_dom_timer_site): NULL
// without timer_sites, or when it ran none or one whose site is not known.
const char *yonder_scripts_timer_site(const yonder_scripts_t *scripts);
// The page's timer list now and what keeping it in order has cost
// (os64_dom_timer_counts); zeroed with no binding.
void yonder_scripts_timer_counts(const yonder_scripts_t *scripts, os64_dom_timer_counts_t *out);
// The values the binding holds for the engine now (os64_dom_registry_count).
size_t yonder_scripts_held(const yonder_scripts_t *scripts);
// The records the binding's every-turn checks have visited since it was
// made (os64_dom_checks_visited); 0 with no binding.
uint64_t yonder_scripts_checks_visited(const yonder_scripts_t *scripts);
// One rendering opportunity's ordered callback batch, its timestamp the
// frame's time (`frame_us`, os64_micros' clock); the host owns visibility,
// pacing and the rendering step after it (os64_dom_animation_fire).
uint64_t yonder_scripts_animation_next(const yonder_scripts_t *scripts);
bool yonder_scripts_animation_fire(yonder_scripts_t *scripts, uint64_t now, uint64_t frame_us,
                                   os64_js_outcome_t *outcome);
// Web Animations' update step (os64_dom_web_animations_update), run on the
// rendering step before the frame callbacks, as HTML orders them, and
// sampled at the same frame's time.
uint64_t yonder_scripts_web_animations_next(const yonder_scripts_t *scripts);
bool yonder_scripts_web_animations_update(yonder_scripts_t *scripts, uint64_t now, uint64_t frame_us,
                                          os64_js_outcome_t *outcome);
// The page's script effects on `node` for a layout (os64_dom_script_effects;
// none once the scripts are dead), and how long they live. A tree keeps the
// effects it was laid out with for its ticks, its paints and its computed
// styles (WEB_ANIMATIONS.md § 2), so the host tells the page's scripts of
// each tree laid out with them (tree_made, with the generation it is laid
// out at) and of each tree that goes, whichever page's it was (tree_gone):
// what the binding buried before the oldest generation of the page's trees
// still standing is freed then. A dead page's trees keep reading what they
// were laid out with: the drained binding stays until the last of them
// goes, past yonder_scripts_free when a tree outlives the scripts. A
// frame's member answers for its frame's trees as a page's scripts do for
// the page's, and the page's cluster, which holds the member's binding,
// stays until the last of them goes too. The scripts follow a few trees;
// past that nothing buried is freed, nor the binding.
struct garb_effect;
int32_t yonder_scripts_effects(yonder_scripts_t *scripts, const os64_html_node_t *node,
                               const struct garb_effect *const **out);
void yonder_scripts_tree_made(yonder_scripts_t *scripts, const void *tree);
void yonder_scripts_tree_gone(const void *tree);
// Custom element reactions and mutation records the parser's insertions
// left owed (os64_dom_reactions_run): whether any are, and running them as one task,
// true when it ran. The first failure of the constructor `name` defines,
// for the census (os64_dom_custom_failure).
bool yonder_scripts_reactions_owed(const yonder_scripts_t *scripts);
bool yonder_scripts_reactions_run(yonder_scripts_t *scripts, os64_js_outcome_t *outcome);
// THE BORN BLANKS' LOADS (frames.h, os64_dom_births), with `frames` on:
// due when an iframe was placed in the document since they were last
// turned, and turned at each stop of the document's parser before any
// script of its window runs (the root's parser calls, a frame's turn):
// true when a load was dispatched, which runs as one task, counted and
// judged. A page with no binding makes its runtime for them only when an
// `onload` attribute could hear one, and otherwise takes the debts unheard.
bool yonder_scripts_births_due(const yonder_scripts_t *scripts);
bool yonder_scripts_births(yonder_scripts_t *scripts, os64_js_outcome_t *outcome);
bool yonder_scripts_custom_failure(const yonder_scripts_t *scripts, const char *name, char *out, size_t cap);
// The page's posted messages and the binding's own tasks on their queue
// (os64_dom_message_next/_fire_until/_kind): when the oldest was queued, on
// yonder_now_ms' clock (UINT64_MAX for none), the oldest run as one task
// (false when nothing ran; past one nobody hears, none numbered after
// `before`, the first of what the loop holds for the page), and the source of the task the last fire ran,
// for the record ("message" before any).
uint64_t yonder_scripts_message_next(const yonder_scripts_t *scripts);
bool yonder_scripts_message_fire(yonder_scripts_t *scripts, uint64_t before, os64_js_outcome_t *outcome);
const char *yonder_scripts_message_kind(const yonder_scripts_t *scripts);
// A message another window's link brought (os64_dom_window_message), run
// now as one task of the host's document and judged as a message's task
// is: true when a task ran, `*arrival` what the arrival came to and
// `*refusal` (when not NULL) why, as os64_dom_window_message fills it. A
// host with no binding answers NO_DOCUMENT and leaves `*refusal` as it
// was; one whose engine is not idle, REFUSED, which leaves the message for
// a later turn.
bool yonder_scripts_window_message(yonder_scripts_t *scripts, os64_dom_link_t link,
                                   const os64_dom_window_message_t *message, os64_dom_arrival_t *arrival,
                                   os64_dom_arrival_refusal_t *refusal, os64_js_outcome_t *out);
// What one of the document's workers sent it (worker.h's items: a message,
// an error its global did not cancel, its end), run now as one task of
// the host's document and judged as a message's task is; an error the
// document does not cancel either is a FAILED line on its record. True
// when a task ran; a message nobody hears, or a host with no binding,
// runs none. A message's `unread` and `lane_broken` are set from its
// arrival, for the caller's yonder_workers_ran.
bool yonder_scripts_worker_item(yonder_scripts_t *scripts, yonder_worker_item_t *item, os64_js_outcome_t *out);
// The page's idle callbacks (os64_dom_idle_next/_run): when one may run,
// on yonder_now_ms' clock (0: now; UINT64_MAX: none), and one run as one
// task, which the binding refuses while the page has a task of its own
// due. False when nothing ran.
uint64_t yonder_scripts_idle_next(const yonder_scripts_t *scripts);
bool yonder_scripts_idle_run(yonder_scripts_t *scripts, os64_js_outcome_t *outcome);
// _before: bounded by the host's rendering deadline, and by its next frame
// should a callback ask for one (os64_dom_idle_before).
bool yonder_scripts_idle_before(yonder_scripts_t *scripts, uint64_t render_due, uint64_t next_frame,
                                os64_js_outcome_t *outcome);
// The answer to the page's request `token` (os64_dom_fetched), as one
// task. False when nothing ran: the runtime is gone, or never was, or the
// answer was a module's (YONDER_MODULE_TOKEN), which the document's module
// map compiles without a task. `bytecode`, a module's compiled form when the
// cache holds its body (fetch_job.h), is TAKEN, and freed for any other.
bool yonder_scripts_answered(yonder_scripts_t *scripts, uint32_t token, const os64_dom_response_t *response,
                             yonder_bytecode_t *bytecode, os64_js_outcome_t *outcome);
// A streamed answer to the page's request `token`, a task each: its head
// (os64_dom_fetch_head), a piece of its body (os64_dom_fetch_body), its
// end (os64_dom_fetch_end). False when nothing ran: the runtime is gone,
// or never was, or nothing waits on the token.
bool yonder_scripts_head(yonder_scripts_t *scripts, uint32_t token, const os64_dom_response_t *head,
                         os64_js_outcome_t *outcome);
bool yonder_scripts_piece(yonder_scripts_t *scripts, uint32_t token, const uint8_t *bytes, size_t length,
                          os64_js_outcome_t *outcome);
bool yonder_scripts_end(yonder_scripts_t *scripts, uint32_t token, bool ok, os64_js_outcome_t *outcome);
// The navigation the last task asked for; what it holds is the taker's to
// give back (os64_dom_navigation_t).
bool yonder_scripts_take_navigation(yonder_scripts_t *scripts, os64_dom_navigation_t *ask);
// The page's blob URL store (BLOB_URLS.md): what its doors take a blob:
// address's entry from; NULL for none (no scripts host, or no memory).
os64_dom_blob_store_t *yonder_scripts_blobs(const yonder_scripts_t *scripts);
// A blob: address's entry taken for `scripts`' DOCUMENT (BLOB_URLS.md § 6):
// from its tree's store, as the document's origin, so it finds only an
// entry of that origin (os64_dom_blob_url_take, whose `answer` this
// passes on). As its binding's blob origin once it has one
// (os64_dom_blob_origin), and as that same origin after the binding is
// retired; else as the origin its requests are made from
// (yonder_scripts_requester, or its address's): a document with no binding
// yet has named no URL. NULL for no host, no store, no entry, another
// origin's.
os64_dom_blob_t *yonder_scripts_blob_take(yonder_scripts_t *scripts, const char *url,
                                          os64_dom_blob_answer_t *answer);
// A new task budget, from the next task on, and the budget tasks have.
void yonder_scripts_set_execution_ms(yonder_scripts_t *scripts, uint64_t ms);
uint64_t yonder_scripts_execution_ms(const yonder_scripts_t *scripts);
// The script heap a page's runtime is (or will be) made with, in bytes.
size_t yonder_scripts_memory_bytes(const yonder_scripts_t *scripts);
// The most that heap has held, in bytes: the live runtime's, or the one
// retired's as it went; 0 before any script ran.
size_t yonder_scripts_heap_peak(const yonder_scripts_t *scripts);
// What that heap holds now, in bytes: the live runtime's; 0 with none.
size_t yonder_scripts_heap_bytes(const yonder_scripts_t *scripts);
// What the binding's node wrappers hold (os64_dom_wrappers): their counts,
// and the nodes not in the document into `out` (up to `cap`), how many
// there were answered; all 0 with no binding.
size_t yonder_scripts_wrappers(const yonder_scripts_t *scripts, const os64_html_node_t **out, size_t cap,
                               os64_dom_wrappers_t *counts);
// The script side of a memory census (MEMORY_CENSUS.md § 3): its owners —
// the binding's records (`dom`), canvas bitmaps, the bodies kept outside
// the heap, and the heap itself (`script`) — added to `sheet`; with
// `detail`, the binding's kinds and the heap's own census too, its walk
// timed into `sheet->cost_us`. Nothing for NULL or before a runtime.
void yonder_scripts_census(yonder_scripts_t *scripts, yonder_census_sheet_t *sheet, bool detail);
// False once a sticky outcome retired the runtime: nothing runs again.
bool yonder_scripts_alive(const yonder_scripts_t *scripts);
// The JS ledger on this page's runtime (os64_js_ledger_*), each nothing
// while the ledger is off or there is no runtime. libjs opens its own frame
// for every call into the runtime, so running answers whether the page's
// script runs now; a layout made then is one script forced, a frame of its
// own (begin and end around the layout, inside that call). Reset zeroes
// it; the getter answers the runtime to read, NULL while off.
bool yonder_scripts_ledger_running(const yonder_scripts_t *s);
void yonder_scripts_ledger_layout(yonder_scripts_t *s, bool begin);
void yonder_scripts_ledger_reset(yonder_scripts_t *s);
const os64_js_runtime_t *yonder_scripts_ledger(const yonder_scripts_t *s);
// Paired readings need the same instrumented runtime. A zero identity
// means the runtime or its execution marker was unavailable.
yonder_slow_counters_t yonder_scripts_slow_counters(const yonder_scripts_t *);
// What the runtime's collector has cost since it was made
// (os64_js_collector), with or without the ledger; zeroed with no runtime.
void yonder_scripts_collector(const yonder_scripts_t *s, os64_js_collector_t *out);
// The whole address of the `src` script the last task ran, which a task's
// source name (OS64_JS_SOURCE_NAME_CAP) may cut short; NULL when the task
// was an inline script, an event or a timer. Good until the host is freed.
const char *yonder_scripts_task_address(const yonder_scripts_t *scripts);
// A failure as its FAILED line says it: `message`, then where the first
// frame of its stack that names a place is (libdom's os64_dom_stack_frame):
// `TypeError: x is undefined, at f 12:5`. A place in `own`, the failing
// task's script's address (NULL for an inline script, an event or a
// timer), is its line and column; in another script, that script's
// address before them; in one of the page's classic inline scripts,
// `inline`; and anywhere else, the engine's own name for it. A script's
// own code and an anonymous function have no name there. `scripts`, the
// page's host, says which script a classic script's file is, and may be
// NULL where only modules, which are compiled under their address, can
// have failed.
// `message` alone when the stack names no place, which a DOMException's
// and a thrown primitive's never do; cut short at `cap`.
void yonder_scripts_failure(const yonder_scripts_t *scripts, const char *own, const char *message,
                            const char *stack, char *out, size_t cap);
// How long the engine took to evaluate the script the last task ran
// (compiling it, or reading its kept bytecode, included), in microseconds;
// -1 when the last task was an event or a timer, or ran no script.
int64_t yonder_scripts_task_us(const yonder_scripts_t *scripts);
// Whether that script was run from its kept bytecode (BYTECODE_CACHE.md)
// rather than compiled; false whenever task_us is -1.
bool yonder_scripts_task_from_bytecode(const yonder_scripts_t *scripts);
// The record the host was given (options.diag).
yonder_diag_t *yonder_scripts_diag(const yonder_scripts_t *scripts);
// The serials a job carries back to its host. The DOCUMENT's is carried by
// what the document owns (a script item's fetch, a module's), the WINDOW's
// by what the window owns (a script's requests, the providers installed
// with its binding). They differ once a frame has kept its window for its
// next document (yonder_frame_keep), which gives the host that document's
// serial; until then they are the same.
uint64_t yonder_scripts_document_serial(const yonder_scripts_t *scripts);
uint64_t yonder_scripts_window_serial(const yonder_scripts_t *scripts);
// How many tasks this host has run: the audit's count.
uint64_t yonder_scripts_tasks(const yonder_scripts_t *scripts);
// How many bytes the last task handed to document.write: the audit's too.
uint64_t yonder_scripts_written(const yonder_scripts_t *scripts);

// The page's agent: the provider every binding of this page reads it from
// (os64_dom_set_user_agent), its own now and each frame's as it is bound.
void yonder_scripts_set_user_agent(yonder_scripts_t *scripts, const char *(*provider)(void *), void *opaque);
// The agent the provider answers changed (CHROME_LIKE.md § 4): every live
// binding of this page, its own and each frame's, reads it again now. A
// root's call; a frame's host is refused.
void yonder_scripts_agent_changed(yonder_scripts_t *scripts);
// document.cookie's provider (os64_dom_set_cookies), copied, for the
// binding made now or later. NULL: the document is cookie-averse.
void yonder_scripts_set_cookies(yonder_scripts_t *scripts, const os64_dom_cookies_t *cookies);
// The address the page's scripts run at (the options' url, until the
// session moves the document; only its start when it is longer than
// OS64_DOM_URL_MAX), and whether the page arrived encrypted (the options'
// encrypted).
const char *yonder_scripts_url(const yonder_scripts_t *scripts);
bool yonder_scripts_encrypted(const yonder_scripts_t *scripts);
// What a request the page makes names as its Referer: that address, or
// NULL when it was longer than the host keeps (OS64_DOM_URL_MAX) and so
// holds only its start — a cut address would name a page that is not this
// one, so such a request names none — and NULL for a document whose
// sandbox refuses it an origin, whose requests name none (Fetch's
// referrer for an opaque origin, as Chrome 159 sends).
const char *yonder_scripts_referrer(const yonder_scripts_t *scripts);

// THE SANDBOX'S NAVIGATION RULE (HTML's "allowed by sandboxing to
// navigate"; IFRAME.md § Sandbox): whether a document whose sandbox word is
// `word` may navigate or close a browsing context standing in relation `to`
// to its own, `activated` its transient activation. The rule is said here
// once: a door a script moves or ends a context through asks it rather
// than saying the rule again (IFRAME.md § Sandbox names them). A word
// of 0 lets everything through to the rest of that door's verdict; a
// sandboxed word lets through its own context, the contexts under it and a
// window its own context opened (HTML's "one permitted sandboxed
// navigator"), its top only with `allow-top-navigation`, or with
// `allow-top-navigation-by-user-activation` and the activation, and
// nothing else.
typedef enum {
    YONDER_NAV_SELF,        // the source's own context
    YONDER_NAV_DESCENDANT,  // a context under it
    YONDER_NAV_TOP,         // the top of its own window, above it
    YONDER_NAV_OPENED,      // a window its own context opened
    YONDER_NAV_OTHER,       // anything else: a frame not under it, another window
} yonder_nav_to_t;
bool yonder_sandbox_lets_navigate(uint32_t word, yonder_nav_to_t to, bool activated);

// WHO MAY NAVIGATE WHOM within one page (scripts.c § The navigation policy
// has the rule): a document whose sandbox word is `word`, whose transient
// activation is `activated`, navigating a context standing in relation `to`
// to its own, `familiar` when the target's document or one above it is of
// the asking document's origin. A script's location and a link or a form a
// person or a script follows are judged by it alike.
typedef enum {
    YONDER_NAV_ALLOWED,
    YONDER_NAV_SANDBOXED,       // the sandbox's gate refuses it
    YONDER_NAV_TOP_UNACTIVATED, // the page round it, of another origin, without the person's activation
    YONDER_NAV_NOT_FAMILIAR,    // any other context the source is not familiar with
} yonder_nav_verdict_t;
yonder_nav_verdict_t yonder_may_navigate(uint32_t word, yonder_nav_to_t to, bool activated, bool familiar);
// What the record says of a refusal; "" for YONDER_NAV_ALLOWED.
const char *yonder_nav_refusal(yonder_nav_verdict_t verdict);

// Who a frame's document asks as, for a member host: its frame's origin as
// bound (an about:blank or srcdoc document's the one it inherited) in
// `origin` when that is not NULL, and in `address` the address its
// document.cookie is of (its own, or an about:blank or srcdoc document's
// the address of the document it inherits from). A root whose sandbox
// refuses it an origin (its response's) answers too: its binding's opaque
// origin (one equal to nothing before its binding is made), and its own
// address. False, both untouched, for any other host, which asks as its
// address says.
bool yonder_scripts_requester(const yonder_scripts_t *scripts, way_origin_t *origin, const char **address);
// With `frames`: the origin `scripts`' binding was made with, an opaque one
// carrying its cluster's identity, so it is the same origin as the
// binding's own. False, `origin` untouched, for a host with no binding or
// one made without `frames`.
bool yonder_scripts_origin(const yonder_scripts_t *scripts, way_origin_t *origin);
// The page's own document.referrer (the options' referrer, kept): what a
// Reload of the page keeps for the page that replaces it. "" for none.
const char *yonder_scripts_document_referrer(const yonder_scripts_t *scripts);

// THE SESSION'S HALF (MODERN_WEB.md § Slice 1b). The document's address
// moved (a state update, a fragment navigation, a traversal): what a
// script's name and a `src` resolve against from now on. NULL is a no-op.
void yonder_scripts_set_url(yonder_scripts_t *scripts, const char *url);
// The session is moving the document to another of its entries without a
// fetch, or a page arriving is given its entry's state: its address and
// its state (JSON, NULL for none), told to the binding
// (os64_dom_history_moved), or kept for it until the first task makes it,
// and taken as the address. False, with nothing taken, when there was no
// room to keep them; the caller moves the window only on true. True for
// NULL scripts, which have nothing to tell.
bool yonder_scripts_history_moved(yonder_scripts_t *scripts, const char *url, const char *state,
                                  size_t length);
// The binding's name for the document's current entry (os64_dom_history_
// entry), which an owed popstate carries; 0 with no binding.
uint64_t yonder_scripts_history_entry(const yonder_scripts_t *scripts);
// popstate or hashchange as it was owed, as one task (os64_dom_history_
// event). False when nothing ran: no binding, a dead one, or nothing that
// could hear it; the outcome is judged as a task's.
bool yonder_scripts_history_event(yonder_scripts_t *scripts, const os64_dom_history_event_t *event,
                                  os64_js_outcome_t *outcome);
// The view's events, one task a call (os64_dom_view_step). False when
// nothing ran.
bool yonder_scripts_view_step(yonder_scripts_t *scripts, os64_js_outcome_t *outcome);
// Whether the view's events have gone unasked for a rendering opportunity
// (YONDER_SCRIPTS_VIEW_CADENCE_MS on yonder_now_ms' clock): a page whose
// tasks keep coming (a message that posts another) still has its resize,
// scroll and media events run, as HTML's event loop updates the rendering
// between tasks.
// A frame's view steps are paced by the same question, asked of its member.
// `now` is the asker's time on that clock (a pass's reading), so asking
// reads no clock: a pass asks it of every frame it judges.
#define YONDER_SCRIPTS_VIEW_CADENCE_MS 16
bool yonder_scripts_view_due(const yonder_scripts_t *scripts, uint64_t now);
// When the view's events fall due again on yonder_now_ms' clock: the
// schedule's wake for a frame's owed view step. YONDER_NEVER's value,
// UINT64_MAX, for a host with none.
uint64_t yonder_scripts_view_due_at(const yonder_scripts_t *scripts);
// Whether the view's step has something to tell (os64_dom_view_owed): what
// moved, a scrollIntoView promise or a full screen event, so the loop
// offers the root's step as a deadline.
bool yonder_scripts_view_owed(const yonder_scripts_t *scripts);
// INTERSECTION OBSERVATIONS (INTERSECTION_OBSERVER.md; dom.h): how many
// targets the page observes and whether one waits for its first
// observation; the step, which runs no script, true when entries wait;
// and the delivery task, one a call, false when none ran (its outcome
// judged as a task's).
size_t yonder_scripts_intersections_observed(const yonder_scripts_t *scripts);
bool yonder_scripts_intersections_owed(const yonder_scripts_t *scripts);
// When a target passed over for its observer's delay may be observed, on
// yonder_now_ms' clock: the schedule's wake for it. YONDER_NEVER's value,
// UINT64_MAX, for none.
uint64_t yonder_scripts_intersections_next(const yonder_scripts_t *scripts);
bool yonder_scripts_intersections_update(yonder_scripts_t *scripts);
bool yonder_scripts_intersections_due(const yonder_scripts_t *scripts);
bool yonder_scripts_intersections_fire(yonder_scripts_t *scripts, os64_js_outcome_t *outcome);
// RESIZE OBSERVATIONS (§ 11; dom.h): how many targets, whether a report is
// owed (a target's first, one the last step's loop passed over, or what
// the last step left undone), and
// the step, one task, false when none ran (its outcome judged as a task's).
size_t yonder_scripts_resizes_observed(const yonder_scripts_t *scripts);
bool yonder_scripts_resizes_owed(const yonder_scripts_t *scripts);
bool yonder_scripts_resizes_step(yonder_scripts_t *scripts, os64_js_outcome_t *outcome);
// The bytes the page keeps outside its script heap (its responses' and its
// Blobs'), and how many responses failed because their bytes could not be
// kept (dom.h, XHR_BYTES.md); zeros once the page's scripts are gone.
void yonder_scripts_body_stats(const yonder_scripts_t *scripts, size_t *held, uint64_t *refused);
// Whether the page asked to keep its own scroll across its entries
// (history.scrollRestoration = "manual").
bool yonder_scripts_scroll_manual(const yonder_scripts_t *scripts);
// A milestone of the page's navigation timing reached at `now_us`
// (os64_micros' clock), for performance.timing and the navigation entry.
void yonder_scripts_mark(yonder_scripts_t *scripts, os64_dom_milestone_t which, uint64_t now_us);
// The page's navigation timing as far as its milestones have been told it;
// NULL for no host.
const os64_dom_timing_t *yonder_scripts_timing(const yonder_scripts_t *scripts);
// The constructed sheets `root` has adopted (os64_dom_adopted); none for no
// host.
size_t yonder_scripts_adopted(const yonder_scripts_t *scripts, const os64_html_node_t *root,
                              os64_dom_adopted_sheet_t *out, size_t cap);
// What a `style` element's sheet says once a script changed its rules
// (os64_dom_sheet_text): true with its key, generation and joined text, or
// a NULL text when libdom could not join it; false while no script changed
// them, and for no host.
bool yonder_scripts_sheet_text(const yonder_scripts_t *scripts, const os64_html_node_t *node,
                               os64_dom_adopted_sheet_t *out);
// Whether a script turned a `style`'s or `link`'s sheet off
// (os64_dom_sheet_disabled); false for no host.
bool yonder_scripts_sheet_disabled(const yonder_scripts_t *scripts, const os64_html_node_t *node);
// The document's version when a link's `disabled` attribute was last taken
// off (os64_dom_link_enabled); 0 for no host.
uint64_t yonder_scripts_link_enabled(const yonder_scripts_t *scripts, const os64_html_node_t *link);
// The page's storage (dom.h § Web storage): every task the host runs ends
// with os64_dom_storage_settle, which commits what is due; `due` is when
// the next commit is (UINT64_MAX for none, yonder_now_ms' clock), and
// `settle` commits it when no task has. A page's host answers for its
// frames' too: the members whose storage a task touched, whichever realm's
// task, are kept on its list until a settle finds nothing pending
// (scripts.c Scripts.storage_owed), so neither call walks every frame. `forget` drops the page's maps and its frames', and the changes
// none has committed: "Clear page storage". What is left is
// committed as the runtime is retired (yonder_scripts_depart, or the
// host's teardown), the last of the page's commits.
uint64_t yonder_scripts_storage_due(const yonder_scripts_t *scripts);
void yonder_scripts_storage_settle(yonder_scripts_t *scripts);
// THE PAGE IS BEING LEFT, before it departs (yonder.c § Leaving a page): its
// binding closes what HTML's unload counter closes and its requests outlive
// it (os64_dom_leaving), and what it may hear from then on is what the
// caller dispatches. True when it has a binding to hear anything; a page
// that never ran a script gets one here only for a handler attribute the
// leaving's events run. False, and nothing done, for a dead host, none, and
// a page that would hear nothing. A root's.
bool yonder_scripts_leave(yonder_scripts_t *scripts);
// Whether yonder_scripts_leave answered true for this host.
bool yonder_scripts_leaving(const yonder_scripts_t *scripts);
// document.hidden from now on (os64_dom_set_hidden), for a page being left.
void yonder_scripts_hide(yonder_scripts_t *scripts);
// The budget of each task from here to the departure, in place of the
// page's own (yonder_scripts_execution_ms answers it): what is left of the
// time a page's leaving may take. `ms` is 1 or more.
void yonder_scripts_leave_limit(yonder_scripts_t *scripts, uint64_t ms);
// Whether the page's Permissions-Policy keeps `unload` from it (the
// options' unload_refused).
bool yonder_scripts_unload_refused(const yonder_scripts_t *scripts);
// How many listeners the host's dispatches have called on this page
// (os64_dom_listener_calls); 0 with no binding.
uint64_t yonder_scripts_listener_calls(const yonder_scripts_t *scripts);
// THE PAGE DEPARTS (HTML's unload, yonder.c's page_departs): its runtime
// is retired at once, as a runtime that failed is. Its queued scripts,
// timers and handlers never run, the fetches for its scripts are let go,
// it asks the window nothing more, and its storage makes its last commit
// now. The host stays, dead, until the page is freed. Idempotent.
void yonder_scripts_depart(yonder_scripts_t *scripts);
void yonder_scripts_storage_forget(yonder_scripts_t *scripts);
// The window's name as a top document's binding holds it, `*length` bytes
// (they may hold NULs), borrowed until the binding changes it or ends; ""
// for one that took it and holds no name now (its context gone); NULL,
// length 0, for a host whose binding never took the window's name (the
// options' window_name_take), a member, or none. The windows provider reads
// it in `retiring`, the binding still alive (yonder.c § The window's name).
const char *yonder_scripts_window_name(const yonder_scripts_t *scripts, size_t *length);

#endif
