#ifndef OS64_DOM_FRAMES_H
#define OS64_DOM_FRAMES_H

#include <dom/dom.h>
#include <html/html.h>
#include <way/origin.h>

#pragma GCC visibility push(default)

/* THE FRONT DOOR (IFRAME.md § The cluster and the window proxy): what a host
 * calls to give a cluster's documents windows that know each other.
 *
 * A browsing context is a stable identity inside one cluster, with one window
 * proxy that stays the same object as documents replace each other in it. The
 * cluster owns every record. A record lives until os64_dom_cluster_free,
 * discarded or not, so a pointer the host keeps is valid until then and not
 * after it. These calls run on the cluster's owner thread. A call that
 * replaces, discards, makes a root, dispatches a navigation or sets a policy
 * or hook needs the engine idle: it refuses BUSY while a task, a job, a DOM
 * walk or a provider loan is under way anywhere in the cluster, and changes
 * nothing. A frame removed by
 * its own script is therefore discarded by the host at its next safe point,
 * not from inside the task. A CHILD may be made with script on the stack
 * (os64_dom_frames_wanted says when the host is asked to). */
typedef struct os64_dom_context os64_dom_context_t;

/* ORIGINS. A binding made through this header carries an immutable origin
 * that every cross-origin check reads. That origin is separate from the
 * document's URL and base. A tuple origin must be canonical (the one
 * way_origin_of makes). An opaque origin is a token this cluster issued, or
 * a host token (os64_dom_host_opaque_origin, below): equal tokens are one
 * origin and distinct tokens are two. A cluster's token is this cluster's
 * alone and carries no mark that says so, so a token from another cluster
 * is a misuse the call cannot detect. Copying a token is how an
 * inherited origin is spelled. False when the cluster is poisoned, drained or
 * out of tokens; *out is unchanged then. The token carries no file mark
 * (way_origin_t's `file`). */
bool os64_dom_cluster_opaque_origin(os64_dom_cluster_t *, way_origin_t *out);
/* A token for the opaque origin `of` names, one way_origin_of made from an
 * address: it keeps `of`'s file mark, which decides whether the document
 * bound with it has storage (a file document's opaque origin does, every
 * other opaque origin's does not). `of` may be `out`. False as above, and
 * for a NULL `of`. */
bool os64_dom_cluster_opaque_origin_for(os64_dom_cluster_t *, const way_origin_t *of, way_origin_t *out);
/* A HOST TOKEN: an opaque origin for a document whose origin must be one
 * identity before any cluster or binding exists for it, as a page its
 * response sandboxes is, whose requests begin before its first script
 * runs. Issued process-wide and atomically from the ids with
 * OS64_DOM_HOST_TOKEN_BIT set, which no cluster issues (a cluster's own stop
 * below it), so it equals no other document's origin; any cluster takes it
 * as a binding's origin as it takes its own tokens. No file mark. False
 * once the space is spent; *out is unchanged then. Any thread. */
#define OS64_DOM_HOST_TOKEN_BIT ((uint64_t)1 << 63)
bool os64_dom_host_opaque_origin(way_origin_t *out);

/* os64_dom_create_in_realm with an origin: the ROOT document's binding. Same
 * ownership contract: refusal before `consumed` leaves document and state with
 * the caller; once consumed, even a NULL binding is the cluster's. An invalid
 * origin is BAD_ARGUMENT and consumes nothing; an outcome an enclosing call
 * is using is refused first and never written. The origin is copied before
 * installation, and nothing can change it later. Make the binding's context
 * (os64_dom_context_create) before any author script runs in its realm. */
os64_dom_admission_t os64_dom_create_in_realm_with_origin(os64_dom_cluster_t *,
    os64_js_realm_t *, os64_html_document_t *, os64_page_state_t *,
    const os64_dom_options_t *, const way_origin_t *, os64_js_outcome_t *);

/* The same, with Web Audio: the tables os64_dom_create_with_audio_renderer
 * takes, under its rules (a provider needs both sample hooks; a live renderer
 * needs a provider and all of its own hooks; both must outlive the binding).
 * AudioBuffer is installed when the provider is given, and AudioContext when
 * the live renderer is too. A table that breaks the rules is BAD_ARGUMENT
 * and consumes nothing, as an invalid origin is. */
os64_dom_admission_t os64_dom_create_in_realm_with_origin_and_audio(os64_dom_cluster_t *,
    os64_js_realm_t *, os64_html_document_t *, os64_page_state_t *,
    const os64_dom_options_t *, const way_origin_t *,
    const os64_dom_web_audio_provider_t *, const os64_dom_audio_live_t *, os64_js_outcome_t *);

/* os64_dom_create_child with an origin: a frame's document, or a candidate
 * that replaces one. Same states and ownership as os64_dom_create_child, and
 * a NULL origin is BAD_ARGUMENT; it also refuses BUSY while the cluster
 * recovers from a failure. CHILD_ACTIVE is a binding nothing shows yet: give
 * it to os64_dom_context_create or os64_dom_context_replace before any author
 * script runs in it. */
os64_dom_child_t os64_dom_create_child_with_origin(os64_dom_cluster_t *,
    os64_html_document_t *, os64_page_state_t *, const os64_dom_options_t *,
    const os64_dom_installation_t *, const way_origin_t *, os64_js_outcome_t *);

/* Same staging contract, with sample admission available during the
 * child's Web Audio installation. The provider lifetime follows dom.h. */
os64_dom_child_t os64_dom_create_child_with_origin_and_audio(os64_dom_cluster_t *,
    os64_html_document_t *, os64_page_state_t *, const os64_dom_options_t *,
    const os64_dom_installation_t *, const way_origin_t *, const os64_dom_web_audio_provider_t *,
    os64_js_outcome_t *);

/* What os64_dom_context_create did with the binding it was given.
 * context != NULL: published, and `consumed` is true.
 * context == NULL, consumed false: refused before anything changed. The
 *   binding is as it was, and the caller may retry or depart it.
 * context == NULL, consumed true: the record was made, but the window identity
 *   could not be, so the call discarded the record. The binding is departed
 *   (finish it with os64_dom_depart_finish, and never reuse it). The discarded
 *   record stays charged until root teardown. An outcome of FAILED_RUNTIME
 *   means root teardown. */
typedef struct {
    os64_dom_context_t *context;
    bool consumed;
} os64_dom_context_result_t;

/* Makes a context showing `initial`, makes its window proxy, and makes that
 * proxy the realm's global `this` (and `window`, `self`, `frames`,
 * `globalThis`, `document.defaultView`), in one call.
 *   ROOT: parent and frame_element NULL. Needs the engine idle.
 *   CHILD: legal inside a running task, outside the hook as well as in it; it
 *     refuses BUSY only for an outcome an enclosing call is using, a cluster
 *     that is recovering, a provider loan, or a member's departure finish.
 *     parent is a published, undiscarded context whose active binding can
 *     take work, and frame_element is an HTML `iframe` element connected
 *     (shadow-including) in that binding's document that holds no other live
 *     context. That binding is the HOLDER: the context keeps the element, with
 *     a hold on its node, and the holder as its frame element, until it is
 *     discarded or the holder finishes departing. The child is placed among
 *     the parent's children AT CREATION, in its element's shadow-including
 *     tree order, and is not moved after (os64_dom_context_child reads that
 *     order). What script's frames.length, frames[i] and named access count
 *     depends on the hook (os64_dom_frames_wanted):
 *     - With none, they count these children. By HTML a moved iframe is a
 *       removed one, and its discard and any new context are the host's:
 *       until the host discards it, a moved or removed frame keeps its record,
 *       its index and its count, though its contentWindow reads null, and an
 *       element put back meanwhile finds its old context.
 *     - With one, they count what HTML counts, the iframes of the holder
 *       document's tree in tree order, whether a context holds them yet or
 *       not; an iframe in a shadow tree is none of them (its contentWindow
 *       still answers). A frame whose iframe is removed from the holder's
 *       document, or moved within it, is gone for script at once: its
 *       window reads closed, it is counted no more, its iframe holds no live
 *       context, and the iframe put back, in the same task or later, is a
 *       new frame offered to the hook. Every frame inside it goes with it:
 *       their windows read closed and the iframes of their documents are
 *       offered to no hook. A frame whose iframe is out of the holder's
 *       document when a hook is set reads so from then on (one moved within
 *       the document while there was no hook is not seen). The discard is
 *       still the host's, at the end of the task, since it needs the engine
 *       idle; until then each record, its hold on the element and its place
 *       in os64_dom_context_child stay.
 * `initial` is an active, origin-bearing member of this cluster, in no context.
 * That no author script has run in it is the HOST'S precondition: the one
 * symptom the call checks is a globalThis that is no longer the one installed
 * with the binding, which it refuses. `name` is the initial target name: for a
 * child its element's `name` attribute as the frame was born, which a host
 * that makes the context later has kept (NULL reads as ""), of
 * any length the cluster's budget takes (a root's carried name is given
 * after, by os64_dom_window_name_set, since it may hold NULs). Changing the
 * attribute afterwards does not rename the context. Generation starts at 1,
 * and the context is not initial (os64_dom_context_create_initial).
 * Refusals: BUSY, BAD_ARGUMENT, FAILED_RUNTIME (a failed runtime, or a
 * poisoned or drained cluster), REALM_LIMIT (65 contexts made in this cluster,
 * discarded ones included), ADMISSION_REFUSED (native quota, the record's and
 * its name's, or no memory for them). A cluster with
 * any member made without an origin, or made without the composed callback
 * settings (os64_dom_cluster_create_with_stream_callback_settings, or a
 * constructor built on it such as ..._with_browser_jobs), is refused
 * BAD_ARGUMENT: the first would be a window every realm may enter, the second
 * one no realm may. */
os64_dom_context_result_t os64_dom_context_create(os64_dom_cluster_t *,
    os64_dom_context_t *parent, os64_dom_t *initial,
    const os64_html_node_t *frame_element, const char *name, os64_js_outcome_t *);

/* A frame navigates: `candidate` (CHILD_ACTIVE, origin-bearing, in no context,
 * no author script run: the host's precondition, of which a changed globalThis
 * is the one symptom refused) becomes the context's document, `expected`
 * naming the generation the host last read. In one call it checks everything
 * publication needs, makes the candidate's window identity the context's
 * proxy, and publishes: the proxy is the same object and now forwards to the
 * candidate. The generation rises by one. The outgoing binding and every
 * descendant context's binding are departed, and those descendants are
 * discarded, their frame elements released. The host finishes each departed
 * binding (os64_dom_depart_finish) before releasing its provider storage. The
 * context keeps its target name whatever the candidate's origin, a root's as
 * a child's (dom/windows.h § THE WINDOW'S NAME), and a child keeps its frame
 * element.
 * Refusal (BUSY, BAD_ARGUMENT for a stale generation, a discarded context or
 * an unfit candidate, ADMISSION_REFUSED for an exhausted generation) changes
 * nothing. The candidate stays as it was and the caller may retry or depart
 * it. Should the identity step fail (engine or native allocation), the
 * candidate and the context stay as they were, and the outcome is
 * FAILED_RUNTIME when the runtime did not survive, ADMISSION_REFUSED when it
 * did. */
os64_js_status_t os64_dom_context_replace(os64_dom_context_t *, uint64_t expected,
    os64_dom_t *candidate, os64_js_outcome_t *);

/* The frame is gone (its element left the document, or the host tears the page
 * down): the context and every descendant are discarded, their active bindings
 * departed, their frame elements released, and their generations rise by one.
 * A kept proxy answers as a closed, detached window. The record stays a
 * tombstone until root teardown. Refusal (BUSY, BAD_ARGUMENT for a stale
 * generation or an already discarded context, ADMISSION_REFUSED for an
 * exhausted generation in the subtree) changes nothing.
 * `removed` is the host's word that the frame's element, or an ancestor
 * frame's, left its document: the discarded realms then retire as REMOVED,
 * whose promise jobs keep running until the cluster drains (Chrome's
 * answer; IFRAME.md § A retired realm). False for every other reason a
 * context goes (a navigation refused its candidate, the document holding
 * the frame was replaced, the page is going): those realms retire as a
 * navigated-away document's do, and the promise jobs they own stop (libjs
 * runtime.c, job_eligible's table). */
os64_js_status_t os64_dom_context_discard(os64_dom_context_t *, uint64_t expected, bool removed,
    os64_js_outcome_t *);

/* A FRAME'S FIRST DOCUMENT IN THE WINDOW IT WAS BORN WITH (HTML reuses the
 * Window of a frame's initial about:blank for its first same-origin
 * document). The host says which contexts may do it: an INITIAL context is
 * one whose binding shows the frame's born about:blank, made by
 * os64_dom_context_create_initial, which is os64_dom_context_create for a
 * CHILD (a root is refused BAD_ARGUMENT) under the same rules and results.
 * A context os64_dom_context_create makes is not initial. A commit through
 * the context (a replace or a keep) and its discard end it, and nothing
 * sets it again. */
os64_dom_context_result_t os64_dom_context_create_initial(os64_dom_cluster_t *,
    os64_dom_context_t *parent, os64_dom_t *binding,
    const os64_html_node_t *frame_element, const char *name, os64_js_outcome_t *);

/* What the arriving document carries that its window answers from: its
 * address (copied; required), its referrer (copied; NULL or "" for none),
 * its origin (required, read only to judge the keep), its Last-Modified
 * (OS64_DOM_NO_DATE for none), its fallback base when that is not its
 * address (copied; NULL for its address: dom.h's options.base_url), its
 * navigation timing as options.timing will give it (copied at the prepare,
 * the window's sample of it from the commit when its origin is the
 * window's or becomes it; NULL keeps the window's clock and gives no
 * milestone), its sandbox word (os64_dom_options_t's `sandbox`) and its
 * policies (its `policies`, borrowed: the prepare takes a hold, and its
 * `referrer_policy`, as the options' of the same name) with its
 * `response_status`, which the window takes at the commit and never
 * before. The prepare refuses a word lacking a bit of the parent
 * document's, and a word refusing an origin with a tuple origin
 * (BAD_ARGUMENT). */
typedef struct {
    const char *url;
    const char *referrer;
    const way_origin_t *origin;
    int64_t last_modified;
    const char *base_url;
    const os64_dom_timing_t *timing;
    uint32_t sandbox;
    struct way_csp_list *policies;
    way_policy_t referrer_policy;
    uint16_t response_status;
} os64_dom_keep_arrival_t;

/* Whether `context` at generation `expected` would keep its window for a
 * document of origin `arriving`: an initial context, not discarded and not
 * removed (os64_dom_context_removed), whose active binding is still its
 * window, can take work and has that origin (way_origin_same: an opaque
 * origin is the same only as its own token). Pure, and it reserves
 * nothing: the prepare asks it again. */
bool os64_dom_context_keeps(const os64_dom_context_t *, uint64_t expected, const way_origin_t *arriving);

/* THE KEEP, in three calls, because the host's own fallible step, the
 * arrival parser (os64_html_parser_for_arrival in `binding`'s arena), comes
 * between libdom's checks and its commit.
 *
 * PREPARE checks what the commit needs and makes what it will use, and
 * changes nothing script can see. NULL on refusal, with nothing made:
 *   - BUSY: the engine or the cluster is not quiescent
 *     (os64_dom_context_replace's test), or the binding is not at rest (a
 *     script, an event, a timer, frame or idle callback, or a report under
 *     way, an installation or a name listing in progress, a fullscreen
 *     element or request, a Web Animation it holds, or a CSS animation its
 *     last animation step saw);
 *   - BAD_ARGUMENT: os64_dom_context_keeps says no, `binding` is not the
 *     context's active binding, or the arrival lacks its address or origin;
 *   - ADMISSION_REFUSED: an exhausted generation here or in a descendant
 *     context, or no memory; FAILED_RUNTIME: a failed runtime.
 * A refused keep leaves the host the replace it would otherwise make.
 *
 * COMMIT takes the arrival parser, not yet fed nor ended. It refuses BUSY
 * when the cluster is no longer quiescent, and BAD_ARGUMENT when the
 * generation moved, the binding is no longer the context's, the arena would
 * not promote the parser (os64_html_document_may_promote) or the binding
 * started a request since the prepare; the record is then still the
 * caller's, to commit again or abandon. On OK the record is consumed and,
 * with no event fired and no script run:
 *   - the arena's document is the arrival's, and the parser is the arena's
 *     own, fed and finished by the host (os64_html_document_promote);
 *   - the generation rises by one and the context is no longer initial;
 *     every descendant context is discarded and its binding departed, which
 *     the host finishes as after a replace;
 *   - the window, its global, its proxy and every object script took from
 *     them stay, and answer for the new document: its address, referrer,
 *     fallback base and Last-Modified, readyState "loading", a new
 *     navigation timing entry, a
 *     new Selection, a history state of null, and frames and named access
 *     read from the new document;
 *   - an arrival whose timing has an origin that is not the window's
 *     (CLOCKS.md § 5: a navigation begun after the window was made) gives
 *     the window that origin: window.performance, in a window that has
 *     one, is a new Performance,
 *     with new `timing` and `navigation` objects and no marks or measures,
 *     every time a script reads from then on is on the new origin
 *     (document.timeline's among them, which starts again there), and an
 *     old Performance a script still holds reads the window's clock too
 *     (DEBTS.md § Clocks). One whose origin is the window's keeps its
 *     Performance;
 *   - the document left behind stays in the arena with its nodes, a
 *     document with no window, answering as one createHTMLDocument made does
 *     (defaultView null, readyState "complete", getSelection() null, its
 *     compatMode as before); its scripts never run and its media elements
 *     are paused and let go;
 *   - each of the binding's requests in flight is cancelled with its
 *     producer, whose later answers for it are discarded, and fails in a
 *     task of its own on the window's message queue (os64_dom_message_fire),
 *     in the order the requests were made: a fetch rejects as on a network
 *     error, and an XMLHttpRequest takes its abort steps (readystatechange
 *     at DONE with status 0, then abort and loadend).
 *
 * ABANDON frees what the prepare made; NULL is ignored. */
typedef struct os64_dom_keep os64_dom_keep_t;
os64_dom_keep_t *os64_dom_context_keep_prepare(os64_dom_context_t *, uint64_t expected, os64_dom_t *binding,
    const os64_dom_keep_arrival_t *, os64_js_outcome_t *);
os64_js_status_t os64_dom_context_keep_commit(os64_dom_keep_t *, os64_html_parser_t *arrival,
    os64_js_outcome_t *);
void os64_dom_context_keep_abandon(os64_dom_keep_t *);

/* THE HOST'S HOOK. A script asked an iframe for its contentWindow or
 * contentDocument, or read the frame that frames[i] or a name finds (with a
 * hook those count iframes, os64_dom_context_create says how); the element
 * is connected (shadow-including) in a document whose binding is the
 * active one of a context not removed, and it holds no live context. libdom
 * calls `wanted` from that read, with script on the stack, at most once per
 * element per read. A has-check, a delete, a key listing and `length` ask
 * nothing; but enumerating the window (for-in, Object.keys) reads each
 * listed index back for its enumerable bit, and that read asks as a value
 * read does, once for each frame no context holds (DEBTS.md).
 * Inside the call the host may make a child binding
 * (os64_dom_create_child_with_origin) and its context (os64_dom_context_create)
 * for `element` or for any other connected iframe of an active document in
 * the cluster: whether a first touch brings one frame into being or several
 * is the host's policy. On return the getter looks again: a context made for
 * `element` answers, none answers null. Replace, discard, root creation,
 * navigation dispatch, os64_dom_depart_finish and a policy or hook change
 * refuse BUSY here. The
 * host runs no author script and mutates no document from inside the call:
 * nothing checks this, and a verb would bypass libdom's mutation records and
 * reactions while the script's own walks are under way. A call that returns
 * with no live context for `element` (the host made none, or a creation
 * failed, which may have consumed the binding, whose realm slot is then
 * kept until root teardown) is a REFUSAL, and libdom remembers it on the
 * element: no read asks for that iframe again until it is removed or moved,
 * so the host keeps no list of its own. Meanwhile its contentWindow reads
 * null and frames[i] reads nothing at its place, though frames.length
 * counts it.
 * `holder` (the binding whose document holds the element) and `element` are
 * borrowed for the call. Set, or clear with NULL, with the engine idle;
 * refusal (BUSY) keeps the previous hook. The opaque storage lives until a
 * later successful change or root teardown. */
typedef void (*os64_dom_frame_wanted_fn)(void *opaque, os64_dom_t *holder,
    const os64_html_node_t *element);
os64_js_status_t os64_dom_frames_wanted(os64_dom_cluster_t *, os64_dom_frame_wanted_fn,
    void *opaque, os64_js_outcome_t *);

/* THE BORN BLANK'S LOAD (IFRAME.md § The born blank's load; html.h § THE
 * BIRTH LOAD is the debt). An iframe connected with no address hears a
 * `load` at its insertion, as other browsers fire it for the about:blank
 * document it is born with: libdom fires it after a verb's move and inside
 * a written parse's write() and close(), and makes no window for it; while
 * such a list is turned, the hook is not offered an iframe whose turn has
 * not come (a script or listener earlier in it reads its `contentWindow`
 * null, as in other browsers, whose iframe gets its window at its own
 * turn), and is offered it again once that turn has passed. The
 * document's own parser inserts outside libdom, so the HOST calls this at
 * each of its parser's stops, before any script of the binding's window
 * runs (the next parser-inserted script, the end of a parse slice, any
 * task): every owed iframe of the binding's document, in tree order, has
 * its debt taken, and hears its load, one task each, when its attributes
 * as they stand then still keep the born document (html.h § THE BIRTH
 * LOAD), the cluster has a hook and something could hear it (the
 * binding's window active; a
 * `load` listener or handler property in any member, or the iframe's own
 * `onload` attribute; fewer than Chrome's 43 birth loads under way). A
 * listener sees later siblings the parse inserted before the stop, where
 * Chrome stops the parse at the iframe (DIVERGENCES.md). True when a load
 * was dispatched; `outcome` folds each task's. Owner thread, with the
 * engine idle; with no memory to list the iframes, every debt is taken and
 * nothing is dispatched. */
bool os64_dom_births(os64_dom_t *, os64_js_outcome_t *outcome);

/* THE ACT (CLOCKS.md § 5): a frame's navigation begins at the script's act
 * that asked for it. While the cluster has a hook, libdom keeps, on the
 * record of an iframe's wrapper in `holder`, the instant (the host's now_us
 * clock) a script last connected that iframe to `holder`'s document or set
 * or removed the `srcdoc` of it connected, or its `src` while it had no
 * `srcdoc`; this answers that
 * instant and forgets it, and answers 0 when it heard none since it was last asked: an
 * iframe with no wrapper at the act (the parser's, markup's) or whose
 * wrapper has been collected since, an act made with no hook, a holder
 * that is NULL or closed. A host asks it when it births a frame for the
 * iframe or follows its navigate mark (os64_html_iframe_navigate_marked), and an
 * answer of 0 is a navigation that begins when the host starts it. Owner
 * thread, any engine state, allocation-free. */
uint64_t os64_dom_frame_act_take(os64_dom_t *holder, const os64_html_node_t *element);

/* A FRAME'S POLICIES (TRUSTED_TYPES.md § 5.3). HTML gives an iframe's born
 * about:blank the policies its document has as it is inserted, and the
 * local document its address asks for the ones it has at the ask, both
 * inside the script's call; the host meets the frame later, when a `<meta>`
 * may have added more. libdom remembers, by whatever door the iframe or its
 * address arrived. This hands the host those policies in `*policies`, a
 * hold it releases (NULL for none), and the referrer policy beside them in
 * `*referrer`: with `born` the insertion's, else the last ask's. False,
 * `*policies` NULL and `*referrer` WAY_POLICY_UNSAID, when they are the ones
 * the document has now (os64_dom_policies, os64_dom_referrer_policy), which
 * is also the answer when there was no memory to remember. Each is handed
 * out once. Owner thread, any engine state, allocation-free. */
bool os64_dom_frame_policies_take(os64_dom_t *holder, const os64_html_node_t *element, bool born,
                                  struct way_csp_list **policies, way_policy_t *referrer);

/* Whether the iframe `element` has no window yet because the insertion under
 * way has not come to its turn (html.h's birth load): the hook is not asked
 * for it, and a host that walks the iframes while a script runs passes it
 * over for the same reason. False for a NULL holder and one in no cluster.
 * Owner thread, any engine state. */
bool os64_dom_frame_unturned(const os64_dom_t *holder, const os64_html_node_t *element);

/* A FRAME'S BLOB ADDRESS (BLOB_URLS.md § 1.3, IFRAME.md § data: and blob:
 * frames). HTML takes the entry a blob: src names where the iframe is
 * connected with it or given it while connected, inside the script's call,
 * so an address revoked later in that script still loads. While the
 * cluster has a hook, libdom takes it then, by whatever door the src
 * arrived (a script's src or setAttribute, an element inserted, markup a
 * script writes), as the blob origin of `holder`'s document
 * (os64_dom_blob_origin), and keeps it for the iframe until the host takes
 * it here, its src or srcdoc changes, the iframe leaves the document, the
 * hook refuses it, a navigation of the frame or a document.open() in it
 * unmarks the src, `holder`'s document is replaced by a kept window's
 * arrival, or `holder` departs or closes. This hands the host that
 * entry, a reference it releases, when it is the one `url` names (fragment
 * apart), and lets it go and answers NULL when it is another; NULL too when
 * libdom keeps none for the iframe: no blob: src, none found then, a
 * srcdoc, or `holder` past WAY_FRAME_TREE_MAX kept entries or out of
 * memory for one. A host answered NULL takes the address itself, late.
 * Owner thread, any engine state, allocation-free. */
os64_dom_blob_t *os64_dom_frame_blob_take(os64_dom_t *holder, const os64_html_node_t *element, const char *url);

/* READERS: allocation-free, owner thread, no membership check (a pointer from
 * this cluster, before os64_dom_cluster_free). NULL in, NULL or 0 out. */
uint64_t os64_dom_context_generation(const os64_dom_context_t *);
/* The active binding while `expected` is the generation and that binding can
 * still take work, else NULL. Borrowed: read it again after anything that may
 * run script or publish. */
os64_dom_t *os64_dom_context_active(const os64_dom_context_t *, uint64_t expected);
/* Whether the context's frame element, or the element of a frame above it,
 * was removed or moved while the cluster had a hook (os64_dom_frames_wanted),
 * from that moment on, discarded or not. Such a context still answers
 * os64_dom_context_active until its discard, so a host that runs a child's
 * work asks this first; the discard is the host's (os64_dom_context_discard). */
bool os64_dom_context_removed(const os64_dom_context_t *);
/* How many of the cluster's contexts have been marked removed, ever: it rises
 * by one for each, so a host that saw the same number last time has no
 * context to look for, and one that sees it rise asks
 * os64_dom_context_removed of the contexts it holds. */
uint64_t os64_dom_cluster_frames_removed(const os64_dom_cluster_t *);
/* How many acts the cluster has answered quietly because a window had
 * retired, ever: every quiet answer the owner's door gave (a removed or
 * navigated window's member answering its inert row: 0, null, "", an
 * object, or Chrome's own throw), and every callback made in a retired
 * realm that a registration refused without a word (a listener's add
 * included). A removal (removeEventListener and its kin, a handler set to
 * null), a read that asks no door, and a member that goes on as a live
 * window's (an observer made, a walk, a microtask queued for a live
 * window) are not counted. A host's reading shows it when it is not 0. */
uint64_t os64_dom_cluster_quiet_acts(const os64_dom_cluster_t *);
/* The parent (NULL at a root). A discarded context keeps the parent it had. */
os64_dom_context_t *os64_dom_context_parent(const os64_dom_context_t *);
os64_dom_context_t *os64_dom_context_top(const os64_dom_context_t *);
/* The index'th undiscarded child, in the order the children were placed at
 * creation (their frame elements' tree order then); NULL past the end and
 * for a discarded context. */
os64_dom_context_t *os64_dom_context_child(const os64_dom_context_t *, size_t index);
/* The frame element and, through `holder` when it is not NULL, the binding
 * whose document holds it. Both are NULL at a root and once the link is
 * released: at discard, at the holder's departure finish, and at cluster
 * teardown. Script's answers stop earlier, when the holder departs or the
 * element leaves the holder's document (with a hook, for good: put back, it
 * is a new frame). */
const os64_html_node_t *os64_dom_context_frame_element(const os64_dom_context_t *,
    os64_dom_t **holder);

/* NAVIGATION. A script's ask to navigate a context (location.href =, assign,
 * replace, hash, reload, from any document with authority to ask) becomes a
 * request recording its source, its entry (whose base resolved the URL), its
 * target and each one's generation. A cluster with no policy refuses every
 * ask. Policy is not property access: a cross-origin document that may set
 * `location.href` is still asked of the policy. One asker is not a request:
 * a document asking to navigate itself in a context with no parent (the
 * entry and incumbent both its own binding, or a link or form of its own)
 * asks through its binding's own queue, os64_dom_take_navigation, as a
 * binding outside a cluster does. A framed document's links, forms and
 * history calls, and a history call that another document makes, are not
 * made. */
typedef enum {
    OS64_DOM_FRAME_NAV_HREF, OS64_DOM_FRAME_NAV_ASSIGN, OS64_DOM_FRAME_NAV_REPLACE,
    OS64_DOM_FRAME_NAV_HASH, OS64_DOM_FRAME_NAV_RELOAD
} os64_dom_frame_nav_action_t;
typedef enum { OS64_DOM_FRAME_NAV_ENQUEUE, OS64_DOM_FRAME_NAV_DISPATCH } os64_dom_frame_nav_phase_t;
/* The host's record of the ask, filled by its `snapshot`: besides the
 * activation and the policy's inputs, what a navigation needs of its source
 * when it is performed, its address for the Referer (`source_url`, empty
 * for none), its
 * origin (the initiator), and its document base URL and encryption
 * (`source_base`, `source_encrypted`: what an about:blank the source asks
 * for is made of). A request depends on its source at the ask and not
 * after (A REQUEST OUTLIVES ITS SOURCE, below), so whatever the perform needs
 * of the source travels here. The host's `snapshot` writes every field but
 * `restrictions`, which the binding writes after it: the source document's
 * sandbox word (way/sandbox.h,
 * os64_dom_options_t's `sandbox`). libdom reads the activation and
 * `target_loaded` (the navigation authority's policy); the host reads the
 * `source_` fields back out of the request when it performs it (yonder
 * scripts.c `navigation_consume`); judging a navigation by `restrictions`
 * is the host's (IFRAME.md § Sandbox). */
typedef struct {
    bool transient_activation, target_loaded, source_encrypted;
    uint64_t restrictions;
    char source_url[OS64_DOM_URL_MAX];
    char source_base[OS64_DOM_URL_MAX];
    way_origin_t source_origin;
} os64_dom_frame_nav_snapshot_t;
/* Holds no JS values. At the ask it names the source, the entry and the
 * target with each one's context and generation. A REQUEST OUTLIVES ITS
 * SOURCE: once asked, only its target can void it (a later ask of the same
 * target, or the target's own departure), so what the dispatch hands the host
 * names the target alone, `source`, `entry` and their contexts NULL, and
 * what the perform needs of the source is the snapshot's. HTML judges a
 * navigation at its ask and starts it then; a source removed, replaced or
 * navigated after it voids nothing. `asked_us` is when the ask was
 * accepted on the host's now_us clock, the navigation's time origin
 * (CLOCKS.md § 5); 0 while the policy judges it at enqueue. `blob` is the
 * entry `url` names when it is a blob: address the take found at the
 * accepted ask, taken as the source's blob origin, else NULL: the request
 * holds it until a later ask replaces it, the ask is cancelled or the
 * context's request is freed, and lends it to `consume` for that call (a
 * host that keeps it takes a hold of its own). `policies` is the source
 * document's as it stood then (os64_dom_policies; NULL for none), held and
 * lent as `blob` is; for an about:srcdoc address, a srcdoc document's
 * reload among them, those of the document holding the iframe.
 * `referrer_policy` is that same document's at the ask, which a local
 * document of the source's is born with, and `request_policy` what the
 * request goes under: the source's own then, or no-referrer for open()'s
 * `noreferrer`. */
typedef struct {
    os64_dom_t *source, *entry, *target;
    os64_dom_context_t *source_context, *entry_context, *target_context;
    uint64_t source_generation, entry_generation, target_generation, policy_generation;
    os64_dom_frame_nav_action_t action;
    os64_dom_navigation_kind_t kind;
    os64_dom_frame_nav_snapshot_t snapshot;
    char url[OS64_DOM_URL_MAX];
    uint64_t asked_us;
    os64_dom_blob_t *blob;
    struct way_csp_list *policies;
    way_policy_t referrer_policy, request_policy;
} os64_dom_frame_nav_request_t;
/* `snapshot` fills the activation, the policy inputs and the source's record
 * for an ask; `allow` answers it at enqueue and again at dispatch, when the
 * request it is given names no source (A REQUEST OUTLIVES ITS SOURCE). Both
 * run under provider loans, so a publication call made from inside them
 * refuses BUSY. */
typedef struct {
    void *opaque;
    bool (*snapshot)(void *, os64_dom_t *source, os64_dom_t *target,
        os64_dom_frame_nav_snapshot_t *);
    bool (*allow)(void *, const os64_dom_frame_nav_request_t *, os64_dom_frame_nav_phase_t);
} os64_dom_frame_nav_policy_t;
/* Sets (or with NULL revokes) the cluster's policy, copied. Engine idle. Each
 * change invalidates every request already queued. The opaque storage must
 * live until a later successful change or root teardown. Refusal (BUSY,
 * BAD_ARGUMENT for a policy missing a function, ADMISSION_REFUSED) leaves the
 * previous policy in force. */
os64_js_status_t os64_dom_frames_navigation_policy(os64_dom_cluster_t *,
    const os64_dom_frame_nav_policy_t *, os64_js_outcome_t *);
/* Takes the context's last accepted request, if any. Needs the engine idle:
 * refused BUSY on entry, the request stays queued. It checks the policy's
 * generation and the target's again (the source's and the entry's are the
 * ask's, and are not), asks the policy again, and hands the request, naming
 * the target alone, to `consume`, borrowed for that call only. False with
 * outcome OK when there was none. False with BAD_ARGUMENT when its target
 * moved on, the policy changed or refused it (it is gone either way). An
 * asynchronous loader carries the target's generation and checks it again
 * before it replaces the document. */
bool os64_dom_context_navigation_dispatch(os64_dom_context_t *,
    void (*consume)(void *, const os64_dom_frame_nav_request_t *), void *,
    os64_js_outcome_t *);
/* FOR ONE CONTEXT ONE NAVIGATION WAITS, THE LAST ASKED, whichever door it
 * came through. An accepted ask lets go of what waited at the context's
 * other doors: a root's own ask in its binding's queue
 * (os64_dom_take_navigation), or an iframe's navigate mark
 * (os64_html_iframe_navigate_marked: a `srcdoc` or `src` set). A root's own
 * ask, and a link or form of its own, let go of the context's request. A
 * host that follows a navigate mark asks this call to let go of the frame's request: a mark still set
 * was made after it, or the request's ask would have cleared it. NULL
 * does nothing. */
void os64_dom_context_navigation_cancel(os64_dom_context_t *);
/* The host itself holds an ask for this context, a link followed or a form
 * sent into it that it took (dom/dom.h, `follow`): whatever waited at the
 * context's doors is let go, as an accepted ask of the binding's lets it
 * go. The host lets its own go when a later ask that leaves the document is
 * accepted at enqueue, for a mark it finds set, and when it takes such an
 * ask of a root's own. NULL does nothing. */
void os64_dom_context_navigation_held(os64_dom_context_t *);
/* Whether an ask waits at the binding, its own or its context's, that takes
 * its window to another document: not a place in this one, code of its own,
 * a step in its history, a download, or a form that is sent nowhere (a
 * dialog's, one that failed its checks). A link or a form that waits here
 * is one the host left to go in its own window whatever its target says:
 * one it opens another window for it takes as it acts (`follow`).
 * A link to a place in the document, followed after such an ask, leaves the
 * document no less (`<a href="#" onclick="location='/next'">` goes to /next
 * in Chrome 159 and Firefox), so a host asks this before it lets one
 * replace the other. */
bool os64_dom_navigation_leaves(const os64_dom_t *);

#pragma GCC visibility pop
#endif
