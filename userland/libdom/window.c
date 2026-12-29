#include "internal.h"
#include "os64/fmt.h"
#include "os64/url.h"

/* What a script may ask of the page around it: location and history (asks
 * the host performs after the task), the old web's window.status, element and
 * form actions, and HTML's script-element flags. LIBDOM.md § Asks. */

static const char *page_url(const os64_dom_t *dom)
{
    return dom->url != NULL ? dom->url : "about:blank";
}

const char *d_fallback_base(const os64_dom_t *dom)
{
    return dom->base_url != NULL ? dom->base_url : dom->url;
}

/* The fallback base, about:blank for none: what a script's reference is
 * resolved against before the document's `<base href>`. */
static const char *page_base(const os64_dom_t *dom)
{
    const char *base = d_fallback_base(dom);
    return base != NULL ? base : "about:blank";
}

/* WHO ASKS decides where a navigation goes. A document asking to navigate
 * itself, in a browsing context with no parent, uses its binding's own
 * queue (os64_dom_take_navigation), which carries what a request through
 * the cluster's door has no place for: the link, the form, the history
 * delta. A location or history call asks as the script that made it, so it
 * is the document's own only when the entry and the incumbent settings are
 * both this binding. Any other ask on a binding with a context goes through
 * the door (context_navigate) or, where the door has no action for it, is
 * not made. A binding with no context has its own queue alone. A link or a
 * form asks as its own document whatever the script: d_follow. */
static bool asks_for_itself(os64_dom_t *dom)
{
    const DBrowsingContext *context = dom->browsing_context;
    if (!context) return true;
    if (context->parent) return false;
    return d_settings_binding(dom, OS64_JS_SETTINGS_ENTRY) == dom &&
        d_settings_binding(dom, OS64_JS_SETTINGS_INCUMBENT) == dom;
}

/* What the queue's ask holds, let go: it is an empty NONE after. */
static void navigation_clear(os64_dom_t *dom)
{
    os64_dom_blob_release(dom->navigation.blob);
    os64_page_link_ask_free(dom->navigation.link);
    os64_page_form_ask_free(dom->navigation.form);
    if (dom->navigation.node != NULL) os64_html_release(dom->document, dom->navigation.node);
    dom->navigation.kind = OS64_DOM_NAVIGATE_NONE;
    dom->navigation.node = NULL;
    dom->navigation.delta = 0;
    dom->navigation.user_activated = false;
    dom->navigation.url[0] = '\0';
    dom->navigation.link = NULL;
    dom->navigation.form = NULL;
    dom->navigation.blob = NULL;
}

void d_navigate(os64_dom_t *dom, os64_dom_navigation_kind_t kind, const char *url, int32_t delta)
{
    /* Clearing an owed ask lets go of all it holds even after departure. A
     * document being left asks for no other (HTML § 7.4.2.2, navigate's
     * unload counter). */
    if (kind != OS64_DOM_NAVIGATE_NONE && (!d_delivery_active(dom) || !asks_for_itself(dom) || dom->leaving)) return;
    /* An ask of a root's own replaces the request waiting on its context
     * (context_navigate's), as it replaces an earlier ask of its own
     * (d_navigation_cancel; dom/frames.h § NAVIGATION). */
    if (kind != OS64_DOM_NAVIGATE_NONE) d_navigation_cancel(dom->browsing_context);
    /* The last ask of a task wins, as the last location= does in a browser;
     * but with the Modern Web switch on, history.go()s add up, as HTML
     * queues each traversal after the one before it: go(-2) then go(-1) is
     * three back. */
    if (kind == OS64_DOM_NAVIGATE_HISTORY && dom->navigation.kind == OS64_DOM_NAVIGATE_HISTORY &&
        dom->options.modern) {
        int64_t sum = (int64_t)dom->navigation.delta + delta;
        dom->navigation.delta = sum > INT32_MAX ? INT32_MAX : sum < INT32_MIN ? INT32_MIN : (int32_t)sum;
        return;
    }
    /* A blob: address's entry is taken now, inside the call that asked
     * (BLOB_URLS.md § 1.3): the host acts on the ask only after the task,
     * when the page may have revoked it. */
    os64_dom_blob_t *blob = NULL;
    if ((kind == OS64_DOM_NAVIGATE_URL || kind == OS64_DOM_NAVIGATE_REPLACE) && url != NULL)
        blob = d_blob_url_take(dom, url);
    navigation_clear(dom);
    dom->navigation.kind = kind;
    dom->navigation.blob = blob;
    dom->navigation.delta = delta;
    os64_strcopy(dom->navigation.from, sizeof(dom->navigation.from), page_url(dom));
    dom->navigation.referrer_policy = dom->asked_noreferrer ? WAY_POLICY_NO_REFERRER : dom->referrer_policy;
    os64_strcopy(dom->navigation.url, sizeof(dom->navigation.url), url != NULL ? url : "");
}

/* A LINK FOLLOWED OR A FORM SENT is read here whole (os64_dom_follow_t),
 * where HTML reads it, so nothing the page does to the element afterwards
 * reaches the navigation. The host is offered it first, since only the host
 * knows what windows there are for its target to name; one it leaves is the
 * document's own. */
void d_follow(os64_dom_t *dom, os64_dom_navigation_kind_t kind, const os64_html_node_t *node,
              const os64_html_node_t *submitter, bool native)
{
    if (!d_delivery_active(dom) || dom->leaving) return;
    DBrowsingContext *context = dom->browsing_context;
    bool parented = context != NULL && context->parent != NULL;
    if (parented && dom->options.follow == NULL) return;
    os64_dom_follow_t ask = {.kind = kind, .user_activated = native};
    if (kind == OS64_DOM_NAVIGATE_FOLLOW) {
        ask.link = os64_page_link_ask(dom->document, d_fallback_base(dom), page_url(dom), node);
        if (ask.link != NULL && ask.link->href.url != NULL) ask.blob = d_blob_url_take(dom, ask.link->href.url);
    } else {
        /* submit() has validated a submitter's submission, with the Modern
         * Web switch on, before its submit event: HTML does so once. */
        ask.form = os64_page_form_ask(dom->document, d_fallback_base(dom), page_url(dom), dom->state, node,
                                      submitter, dom->options.modern);
    }
    if (dom->options.follow != NULL && d_provider_enter(dom)) {
        bool taken = dom->options.follow(dom->options.host_opaque, &ask);
        d_provider_leave(dom);
        if (taken) return;
    }
    if (parented) {
        os64_dom_blob_release(ask.blob);
        os64_page_link_ask_free(ask.link);
        os64_page_form_ask_free(ask.form);
        return;
    }
    /* As d_navigate's: it replaces what waited before it. */
    d_navigation_cancel(context);
    navigation_clear(dom);
    dom->navigation.kind = kind;
    dom->navigation.user_activated = native;
    dom->navigation.link = ask.link;
    dom->navigation.form = ask.form;
    dom->navigation.blob = ask.blob;
    os64_strcopy(dom->navigation.from, sizeof(dom->navigation.from), page_url(dom));
    dom->navigation.referrer_policy = dom->referrer_policy;
    if (ask.form != NULL && ask.form->invalid != NULL) {
        dom->navigation.node = ask.form->invalid;
        os64_html_hold(dom->document, dom->navigation.node);
    }
}

bool os64_dom_take_navigation(os64_dom_t *dom, os64_dom_navigation_t *ask)
{
    if (ask != NULL) os64_memset(ask, 0, sizeof(*ask));
    if (dom == NULL || ask == NULL || dom->navigation.kind == OS64_DOM_NAVIGATE_NONE) return false;
    /* An ask recorded before the binding's context was made is the binding's
     * own only if that context has no parent (asks_for_itself). */
    if ((dom->browsing_context && dom->browsing_context->parent) || !d_delivery_active(dom)) {
        navigation_clear(dom);
        return false;
    }
    ask->kind = dom->navigation.kind;
    ask->user_activated = dom->navigation.user_activated;
    ask->node = dom->navigation.node;   /* the hold on it the taker's now, as all the rest is */
    ask->delta = dom->navigation.delta;
    os64_strcopy(ask->url, sizeof(ask->url), dom->navigation.url);
    ask->link = dom->navigation.link;
    ask->form = dom->navigation.form;
    ask->blob = dom->navigation.blob;
    os64_strcopy(ask->from, sizeof(ask->from), dom->navigation.from);
    ask->referrer_policy = dom->navigation.referrer_policy;
    os64_memset(&dom->navigation, 0, sizeof(dom->navigation));
    return true;
}

bool os64_dom_take_report(os64_dom_t *dom, os64_js_outcome_t *outcome)
{
    if (outcome != NULL) os64_memset(outcome, 0, sizeof(*outcome));
    if (dom == NULL || outcome == NULL || dom->report.status == OS64_JS_OK) return false;
    *outcome = dom->report;
    os64_memset(&dom->report, 0, sizeof(dom->report));
    return true;
}

/* One rule for every address on a page: libpage resolves a script's exactly
 * as it resolves a link's, so the two cannot drift apart. */
bool os64_dom_resolve(const os64_html_document_t *document, const char *document_url,
                      const char *reference, char *out, size_t cap)
{
    return os64_page_resolve_in(document, document_url, reference, out, cap);
}

/* A reference resolved against the page, as a link's href is: against its
 * base, the fallback base (d_fallback_base) moved by a `<base href>`. An
 * absolute reference needs no base, so about:blank still reaches one. */
static bool resolve(os64_dom_t *dom, const char *reference, char *out, size_t cap)
{
    return os64_dom_resolve(dom->document, page_base(dom), reference, out, cap);
}

enum {
    L_HREF, L_PROTOCOL, L_HOST, L_HOSTNAME, L_PORT, L_PATHNAME, L_SEARCH, L_HASH, L_ORIGIN,
    L_ASSIGN, L_REPLACE, L_RELOAD, L_TO_STRING,
    H_BACK, H_FORWARD, H_GO, H_LENGTH, W_STATUS, W_DEFAULT_STATUS, W_WRITE, W_WRITELN, W_OPEN, W_CLOSE
};

/* The window's document.write is the host's parser taking the text
 * (LIBDOM.md § document.write): the binding joins the arguments, the
 * host's `write` answers libhtml's status, and that answer is all the
 * binding knows of parsing. A refusal of the parse is the page's and not
 * the script's; only "there is no insertion point" throws, for a document
 * the host does not reopen. A document of its own has a parser of its own
 * (implementation.c, THE WRITER). Another binding's window document is
 * opened, written and closed through ITS host, which is the one with a
 * parser for it, when that host reopens documents (THE WINDOW'S DOCUMENT
 * REOPENED, below); without one, the call is refused. */
#define WRITE_ENDED "document.write after the parse has ended would replace the document, which this browser does not do"
#define WRITE_FOREIGN "another window's document is opened, written and closed by that window's own methods"
#define OPEN_ORIGIN "The document to open is not of the origin of the script that opens it"

/* A document of its own (implementation.c) as `this`: it has no window,
 * so no parser of the page's and no location. */
static bool windowless(os64_dom_t *dom, JSValueConst self)
{
    DValue *entry = JS_GetOpaque(self, dom->node_class);
    return entry != NULL && entry->node != NULL && entry->node->kind == OS64_HTML_DOCUMENT &&
           !d_window_document(dom, entry->node);
}

/* open, write and close's `this`: a document of its own, or NULL for the
 * window's document and any other receiver; *window is the binding whose
 * window document it is (`dom` itself for any other receiver). */
static const os64_html_node_t *write_target(os64_dom_t *dom, JSValueConst self, os64_dom_t **window)
{
    *window = dom;
    DValue *entry = JS_GetOpaque(self, dom->node_class);
    const os64_html_node_t *node = entry != NULL ? entry->node : NULL;
    if (node == NULL || node->kind != OS64_HTML_DOCUMENT) return NULL;
    os64_dom_t *owner = d_owner(dom, node);
    if (node != owner->document->document) return node;
    *window = owner;
    return NULL;
}

static int64_t host_write(os64_dom_t *dom, const char *utf8, size_t length)
{
    if (dom->options.write == NULL || !d_provider_enter(dom)) return OS64_HTML_BAD_ARGUMENT;
    int64_t status = dom->options.write(dom->options.host_opaque, utf8, length);
    d_provider_leave(dom);
    return status;
}

/* THE WINDOW'S DOCUMENT REOPENED (IFRAME.md § A frame's document
 * reopened; dom.h's os64_dom_reopen_t is the host's half). With a host
 * that reopens, write() with no insertion point, and open() with no script
 * of the parser running, run HTML's document open steps: the entry
 * settings' origin checked against the document's, then the host makes
 * the new parse and ends the old load (prepare, which may still refuse,
 * nothing changed), then the listeners and handlers of the document and of
 * its window are erased, the document emptied, its address made the entry
 * document's and its readiness "loading", and the host promotes the
 * parse (commit). From then on write() appends to that parse and close()
 * ends it, until its end is reached. A written classic inline script the
 * parse stops at runs inside the call that wrote it (written_settle), and
 * the end reached inside a call fires what the host says it may, there
 * and then (written_end). `window` is the binding whose window document
 * is reopened; the caller may be another binding of the cluster. */
static size_t before_fragment(const char *url);
static char *copy_text(os64_dom_t *dom, const char *text, size_t length);

static os64_dom_insertion_t reopen_insertion(os64_dom_t *window)
{
    const os64_dom_reopen_t *reopen = window->options.reopen;
    if (reopen == NULL || reopen->insertion == NULL || !d_provider_enter(window)) return OS64_DOM_INSERTION_NONE;
    os64_dom_insertion_t at = reopen->insertion(window->options.host_opaque);
    d_provider_leave(window);
    return at;
}

enum { REOPEN_APPEND, REOPEN_RESUME, REOPEN_CLOSE };

/* One of the written parse's verbs, its status; BAD_ARGUMENT with `*out`
 * empty when the host has none, or the binding no longer delivers. */
static int64_t reopen_call(os64_dom_t *window, int verb, const char *utf8, size_t length, os64_dom_written_t *out)
{
    *out = (os64_dom_written_t){0};
    const os64_dom_reopen_t *reopen = window->options.reopen;
    int64_t (*append)(void *, const char *, size_t, os64_dom_written_t *) = reopen != NULL ? reopen->append : NULL;
    int64_t (*resume)(void *, os64_dom_written_t *) = reopen != NULL ? reopen->resume : NULL;
    int64_t (*close)(void *, os64_dom_written_t *) = reopen != NULL ? reopen->close : NULL;
    bool have = verb == REOPEN_APPEND ? append != NULL : verb == REOPEN_RESUME ? resume != NULL : close != NULL;
    if (!have || !d_provider_enter(window)) return OS64_HTML_BAD_ARGUMENT;
    out->window_loading = window->window_loading;
    void *opaque = window->options.host_opaque;
    int64_t status = verb == REOPEN_APPEND ? append(opaque, utf8, length, out)
                   : verb == REOPEN_RESUME ? resume(opaque, out) : close(opaque, out);
    d_provider_leave(window);
    if (status == OS64_HTML_BAD_ARGUMENT) *out = (os64_dom_written_t){0};
    return status;
}

/* An event of the end at `node` (NULL: the window), in the realm of the
 * binding that owns it, which need not be the caller's: an iframe's load
 * is its parent document's. Nothing is fired for a binding that no longer
 * delivers. -1 with an exception pending when the runtime failed under a
 * listener. */
static int written_fire(os64_dom_t *window, const os64_html_node_t *node, const char *type, bool bubbles)
{
    os64_dom_t *owner = node != NULL ? d_owner(window, node) : window;
    if (!d_delivery_active(owner)) return 0;
    os64_js_outcome_t outcome;
    JSContext *ctx = os64_js_realm_context(owner->realm, OS64_JS_ABI_ID, &outcome);
    if (ctx == NULL) return 0;
    JSValue event = d_event_new(owner, ctx, type, bubbles, false, true);
    int result = JS_IsException(event) ? -1 : d_dispatch(owner, ctx, event, node);
    JS_FreeValue(ctx, event);
    return result < 0 ? -1 : 0;
}

/* The readiness moved to `to`, with readystatechange fired at the
 * document as the host's own dispatches fire it (d_readiness_moved); one
 * already there or past it is not moved, and nothing fires. */
static int written_readiness(os64_dom_t *window, os64_dom_readiness_t to)
{
    if (window->readiness >= to) return 0;
    window->readiness = to;
    if (!window->options.modern || !os64_dom_listens(window, "readystatechange")) return 0;
    return written_fire(window, window->document->document, "readystatechange", false);
}

/* The end reached inside the call, in Chrome's order, which is not HTML's
 * "the end": readiness "interactive"; DOMContentLoaded, unless the host
 * holds it (deferred scripts); readiness "complete" whatever is held; then,
 * unless the host holds the load (an async script, a sheet, a frame), the
 * window's load and the frame element's. What the host holds it owes as
 * the frame's tasks, whose dispatches find the readiness already
 * "complete" and move nothing a second time (os64_dom_readiness_after).
 *
 * ONE END, ONE LOAD FOR THE ELEMENT, whatever the window's load listeners
 * do (Chrome 159; the kit's chrome_f34_wload.txt). A listener that
 * reopens the document before the window's load, or ends its binding,
 * ends the sequence (written_goes_on): what is left belongs to a document
 * that is gone, whose own end fires its own events. (Chrome carries the
 * old end on over a document only opened by a DOMContentLoaded or
 * "complete" listener: DEBTS.md.) A listener of the window's load that
 * reopens the document does not take the element's load back: the element
 * hears this end's load after the window's, as HTML's "completely finish
 * loading" follows the window's load, though the document is "loading"
 * again. And a document reopened and ended inside the window's load,
 * dispatched here or by the host (`window_loading`), moves its readiness
 * and fires DOMContentLoaded as any end does, but no load of its own, the
 * window's or the element's, so the element hears one load and not two.
 *
 * The element is held across the window's load,
 * whose listeners may remove it, and hears its load only while still in
 * its window's tree. While it hears that load `written_muted` is up, HTML's
 * iframe load in progress: an open() inside its listener tells the host
 * (open_steps, the commit's `muted`), whose end then names no element, so
 * the reopened document's load never reaches it, inside a call or after
 * (HTML's mute iframe load flag, which is the host's to keep). An open()
 * inside the element's birth load is muted the same way (d_birth_hearing).
 *
 * The host is told, in each verb's `*out` (`window_loading`), whether the
 * call runs inside the window's own load, so that an end it holds is owed
 * as a load nobody hears, not one fired later. */
static bool written_goes_on(const os64_dom_t *window, uint32_t reopened)
{
    return window->reopened == reopened && d_delivery_active(window);
}

static int written_end(os64_dom_t *window, const os64_dom_written_t *w)
{
    uint32_t reopened = window->reopened;
    const os64_html_node_t *document = window->document->document;
    if (written_readiness(window, OS64_DOM_INTERACTIVE) < 0) return -1;
    if (!written_goes_on(window, reopened)) return 0;
    if ((w->end & OS64_DOM_WRITTEN_DOM_LOADED) && written_fire(window, document, "DOMContentLoaded", true) < 0)
        return -1;
    if (!written_goes_on(window, reopened)) return 0;
    if (written_readiness(window, OS64_DOM_COMPLETE) < 0) return -1;
    if (!(w->end & OS64_DOM_WRITTEN_LOAD) || !written_goes_on(window, reopened) || window->window_loading) return 0;
    os64_dom_t *parent = w->element != NULL ? d_owner(window, w->element) : NULL;
    if (parent != NULL) os64_html_hold(parent->document, w->element);
    window->window_loading = true;
    int result = written_fire(window, NULL, "load", false);
    window->window_loading = false;
    if (result == 0 && parent != NULL && d_in_window_tree(parent, w->element)) {
        bool muted = window->written_muted;
        window->written_muted = true;
        result = written_fire(window, w->element, "load", false);
        window->written_muted = muted;
    }
    if (parent != NULL) os64_html_release(parent->document, w->element);
    return result;
}

/* What a written parse's verb answered, carried through: each inline
 * script it stopped at runs here, through the door a verb's connected
 * script takes (d_script_connected: marked started, the host answering
 * RUN, run inside, script_ran), and the parse goes on (resume), until it
 * has nothing more to run inside the call; then its end, if this call
 * reached it. The iframes it inserted hear their birth loads first, before
 * each such script and before the end (d_births_nested), as other browsers
 * fire them at the insertion. A refusal of the parse is the page's, never
 * the script's.
 * -1 with an exception pending when a script or a listener ended the
 * runtime's turn. */
static int written_settle(os64_dom_t *window, int64_t status, os64_dom_written_t *w)
{
    while (status != OS64_HTML_BAD_ARGUMENT && w->inside != NULL) {
        const os64_html_node_t *script = w->inside;
        os64_html_script_taken(script);
        if (d_births_nested(window) < 0 || d_script_connected(window, &script, 1) < 0) return -1;
        status = reopen_call(window, REOPEN_RESUME, NULL, 0, w);
    }
    if (d_births_nested(window) < 0) return -1;
    return status != OS64_HTML_BAD_ARGUMENT && w->end != 0 ? written_end(window, w) : 0;
}

/* The entry settings' binding (HTML's entry document): d_settings_binding's
 * where bindings have origins, NULL when it names none; in a cluster with
 * none, the member whose realm is the entry realm, else `caller`. The
 * caller is the binding of the method called, which is the document's
 * own when a script calls that window's methods from another realm. */
static os64_dom_t *entry_binding(os64_dom_t *caller)
{
    if (caller->binding_origin != NULL) return d_settings_binding(caller, OS64_JS_SETTINGS_ENTRY);
    os64_js_realm_t *realm =
        caller->cluster != NULL ? os64_js_query_settings_realm(&caller->query, OS64_JS_SETTINGS_ENTRY) : NULL;
    for (size_t i = 0; realm != NULL && i < caller->cluster->count; ++i) {
        os64_dom_t *member = caller->cluster->members[i];
        if (member->realm == realm && d_delivery_active(member)) return member;
    }
    return caller;
}

/* The document open steps from the origin check on (HTML § 8.4.1), asked
 * of `window`'s document by a method of `caller`'s, the entry document
 * giving the address when it is another: 1 when the document was left as
 * it is (a script of its parser is running), 0 when it was reopened, -1
 * with an exception thrown. A table with no prepare reopens nothing: InvalidStateError at
 * once, before anything is readied. A refusal before the erase (the
 * origin, no memory, the host's prepare) leaves the document, its
 * listeners and its load as they were. One while emptying it (no memory)
 * is thrown after the commit, which the host is still given: the document
 * is as far as the emptying got, its listeners erased and its address
 * changed if another document gave one; with an element left the host's promote is refused, so no
 * written parse is in hand and a later write() opens again, and with only
 * children that are no element left the parse is promoted and builds
 * after them (html.h, A REOPEN). */
static int open_steps(os64_dom_t *window, os64_dom_t *caller, JSContext *ctx)
{
    /* The two documents' own origins (d_document_origin), the stored ones;
     * a document is of its own origin even when that is opaque, which no
     * compare of two opaque values without a token would say. */
    os64_dom_t *entry = entry_binding(caller);
    way_origin_t mine, theirs;
    d_document_origin(window, &mine);
    if (entry != NULL) d_document_origin(entry, &theirs);
    if (entry != window && (entry == NULL || !way_origin_same(&theirs, &mine))) {
        d_error(ctx, "SecurityError", OPEN_ORIGIN);
        return -1;
    }
    if (reopen_insertion(window) == OS64_DOM_INSERTION_POINT) return 1;
    const os64_dom_reopen_t *reopen = window->options.reopen;
    if (reopen->prepare == NULL || reopen->commit == NULL) {
        d_error(ctx, "InvalidStateError", WRITE_ENDED);
        return -1;
    }
    const os64_html_node_t *document = window->document->document;
    /* The entry document's address without its fragment. A document its own
     * script opens keeps its address and its fallback base, a srcdoc's or an
     * about:blank's inherited one included, as in Chrome 159. */
    char *address = NULL;
    if (entry != window) {
        const char *from = page_url(entry);
        address = copy_text(window, from, before_fragment(from));
        if (address == NULL) {
            d_error(ctx, "QuotaExceededError", "document.open quota exceeded");
            return -1;
        }
    }
    if (d_handlers_erase_ready(window, ctx, document) < 0 || d_reactions_push(caller, ctx) < 0) {
        d_free(window, address);
        return -1;
    }
    int64_t status = OS64_HTML_BAD_ARGUMENT;
    if (d_provider_enter(window)) {
        status = reopen->prepare(window->options.host_opaque);
        d_provider_leave(window);
    }
    if (status != OS64_HTML_OK) {
        d_free(window, address);
        if (d_reactions_pop(caller, ctx) < 0) return -1;
        if (status == OS64_HTML_BAD_ARGUMENT) d_error(ctx, "InvalidStateError", WRITE_ENDED);
        else d_html_error(ctx, status);
        return -1;
    }
    bool failed = false;
    window->reopened++;
    /* A frame's ongoing navigation stops here, as HTML's open steps stop
     * the navigable's loading: the request waiting on its context, and a
     * `src` or `srcdoc` set and not yet followed (the pair a request
     * replacing a set clears: context_navigate). A load the host has
     * already taken ends itself as it prepares the reopen. A top-level
     * window's own ask goes on, as in Chrome 159 (chrome_f315.txt topopen,
     * h3, g3). */
    DBrowsingContext *context = window->browsing_context;
    if (context && context->parent) {
        d_navigation_cancel(context);
        d_frame_unmark(context);
    }
    d_handlers_erase(window, document);
    d_window_handlers_erase(window);
    while (document->first_child != NULL)
        if (d_tree_change(window, ctx, D_REMOVE, document, document->first_child, NULL) < 0) {
            failed = true;
            break;
        }
    if (address != NULL) {
        d_free(window, window->url);
        window->url = address;
        /* The document's fallback base is its own new address: a base it
         * inherited from its creator went with the document it was born as. */
        d_free(window, window->base_url);
        window->base_url = NULL;
    }
    window->readiness = OS64_DOM_LOADING;
    if (d_provider_enter(window)) {
        reopen->commit(window->options.host_opaque, address,
                       window->written_muted || d_birth_hearing(window));
        d_provider_leave(window);
    }
    if (d_reactions_pop(caller, ctx) < 0) failed = true;
    return failed ? -1 : 0;
}

/* document.write's text for `window`'s document (THE WINDOW'S DOCUMENT
 * REOPENED, above): at the insertion point of a running script, through
 * the host's `write`; else at the end of a written parse in hand; else
 * ignored, when the host says writes are held off; else after the open
 * steps. A host that does not reopen keeps the old rule: its `write` or
 * InvalidStateError. The iframes a write inserts hear their birth loads
 * before it returns (d_births_nested; written_settle for a written parse). */
static JSValue window_write(os64_dom_t *window, os64_dom_t *caller, JSContext *ctx, const char *text, size_t length)
{
    os64_dom_insertion_t at = window->options.reopen != NULL ? reopen_insertion(window) : OS64_DOM_INSERTION_POINT;
    if (at == OS64_DOM_INSERTION_POINT) {
        if (host_write(window, text, length) == OS64_HTML_BAD_ARGUMENT)
            return d_error(ctx, "InvalidStateError", WRITE_ENDED);
        return d_births_nested(window) < 0 ? JS_EXCEPTION : JS_UNDEFINED;
    }
    os64_dom_written_t w;
    int64_t status = reopen_call(window, REOPEN_APPEND, text, length, &w);
    if (status == OS64_HTML_BAD_ARGUMENT) {
        if (at == OS64_DOM_INSERTION_NONE_IGNORED) return JS_UNDEFINED;
        if (open_steps(window, caller, ctx) < 0) return JS_EXCEPTION;
        status = reopen_call(window, REOPEN_APPEND, text, length, &w);
    }
    return written_settle(window, status, &w) < 0 ? JS_EXCEPTION : JS_UNDEFINED;
}

/* document.write and writeln on `window`'s document, called in `dom`'s
 * realm, which joins the arguments. A TrustedHTML is its kept text; the
 * check is the caller's (d_trusted_written). */
static JSValue document_write(os64_dom_t *dom, os64_dom_t *window, JSContext *ctx, int argc, JSValueConst *argv,
                              bool line)
{
    DString *parts = argc > 0 ? d_alloc(dom, sizeof(*parts) * (size_t)argc) : NULL;
    if (argc > 0 && parts == NULL) return d_error(ctx, "QuotaExceededError", "document.write quota exceeded");
    size_t length = line ? 1 : 0;
    int done = 0;
    bool ok = true;
    for (; done < argc && ok; done++) {
        ok = d_trusted_string(dom, NULL, ctx, argv[done], D_TRUSTED_HTML, NULL, &parts[done]);
        if (ok && parts[done].length > SIZE_MAX - 1 - length) {
            d_string_free(dom, &parts[done]);
            d_error(ctx, "QuotaExceededError", "document.write quota exceeded");
            ok = false;
        }
        if (ok) length += parts[done].length;
    }
    if (!ok) done--;
    char *text = ok ? d_alloc(dom, length + 1) : NULL;
    if (ok && text == NULL) {
        d_error(ctx, "QuotaExceededError", "document.write quota exceeded");
        ok = false;
    }
    if (ok) {
        size_t at = 0;
        for (int i = 0; i < argc; i++) {
            os64_memcpy(text + at, parts[i].data, parts[i].length);
            at += parts[i].length;
        }
        if (line) text[at++] = '\n';
        text[at] = '\0';
    }
    for (int i = 0; i < done; i++) d_string_free(dom, &parts[i]);
    d_free(dom, parts);
    if (!ok) return JS_EXCEPTION;
    /* A conversion may have retired the window: then it writes nothing,
     * as one retired before the call (window_member). */
    d_owner_t door = d_owner_live(window, ctx);
    if (door.is != D_OWNER_LIVE) {
        d_free(dom, text);
        return door.is == D_OWNER_INERT ? JS_UNDEFINED : JS_EXCEPTION;
    }
    JSValue result = window_write(window, dom, ctx, text, length);
    d_free(dom, text);
    return result;
}

/* An address taken apart for a Location's readers (the page's, or a
 * handle's mirror): one part, L_HREF to L_ORIGIN. The parser drops a
 * fragment and keeps the query in the path; location splits them. */
static JSValue url_part(JSContext *ctx, const char *url, int part)
{
    const char *hash = url;
    while (*hash != '\0' && *hash != '#') hash++;
    if (part == L_HREF) return JS_NewString(ctx, url);
    if (part == L_HASH) return JS_NewString(ctx, hash[0] == '#' && hash[1] != '\0' ? hash : "");
    if (part == L_ORIGIN) {
        /* The ADDRESS's origin, as HTML has location.origin, which is not
         * always the document's (an about:blank frame's inherited one, which
         * storage is kept by: d_document_origin); both are libway's
         * serialization, so where the two origins are one they read alike. */
        char origin[WAY_ORIGIN_TEXT_MAX];
        return JS_NewString(ctx, d_origin(url, origin, sizeof(origin)) ? origin : "null");
    }
    os64_url_t parsed;
    if (os64_url_parse(url, &parsed) != OS64_URL_OK) {
        char scheme[OS64_URL_SCHEME_MAX + 1];
        bool named = os64_url_scheme_of(url, scheme, sizeof(scheme) - 1);
        /* A file: address has no host for the parser, and its path and
         * query are still the address's: what follows "file://" and its
         * host, to the fragment. */
        if (named && os64_streq(scheme, "file") && (part == L_PATHNAME || part == L_SEARCH) &&
            os64_memcmp(url, "file://", 7) == 0) {
            const char *path = url + 7;
            while (path < hash && *path != '/') path++;
            const char *query = path;
            while (query < hash && *query != '?') query++;
            if (part == L_PATHNAME) return JS_NewStringLen(ctx, path, (size_t)(query - path));
            return JS_NewStringLen(ctx, query, hash - query > 1 ? (size_t)(hash - query) : 0);
        }
        if (part == L_PROTOCOL && named) {
            os64_strcopy(scheme + os64_strlen(scheme), 2, ":");
            return JS_NewString(ctx, scheme);
        }
        return JS_NewString(ctx, "");
    }
    const char *query = parsed.path;
    while (*query != '\0' && *query != '?') query++;
    char text[OS64_URL_HOST_MAX + OS64_URL_SCHEME_MAX + 16];
    switch (part) {
    case L_PROTOCOL: os64_snprintf(text, sizeof(text), "%s:", parsed.scheme); break;
    case L_HOSTNAME: return JS_NewString(ctx, parsed.host);
    case L_PORT:
        if (parsed.port == 0) return JS_NewString(ctx, "");
        os64_snprintf(text, sizeof(text), "%u", (unsigned)parsed.port);
        break;
    case L_HOST:
        if (parsed.port != 0)
            os64_snprintf(text, sizeof(text), "%s:%u", parsed.host, (unsigned)parsed.port);
        else os64_snprintf(text, sizeof(text), "%s", parsed.host);
        break;
    case L_PATHNAME: return JS_NewStringLen(ctx, parsed.path, (size_t)(query - parsed.path));
    case L_SEARCH: return JS_NewString(ctx, query[0] == '?' && query[1] != '\0' ? query : "");
    default: return JS_NewString(ctx, "");
    }
    return JS_NewString(ctx, text);
}

static JSValue location_part(os64_dom_t *dom, JSContext *ctx, int part)
{
    return url_part(ctx, page_url(dom), part);
}

static size_t before_fragment(const char *url)
{
    size_t n = 0;
    while (url[n] != '\0' && url[n] != '#') n++;
    return n;
}

static int fragment_navigation(os64_dom_t *dom, JSContext *ctx, const char *url, bool replace);
static bool window_fully_active(os64_dom_t *dom);

/* `name` as the URL parser's fragment state writes it: the fragment
 * percent-encode set (C0 controls, space, `"`, `<`, `>`, backtick, and
 * every byte past ASCII) as %XX. False when it does not fit `cap`. */
static bool fragment_encoded(const char *name, char *out, size_t cap)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t n = 0;
    for (const unsigned char *s = (const unsigned char *)name; *s != '\0'; s++) {
        bool encode = *s <= 0x20 || *s >= 0x7F || *s == '"' || *s == '<' || *s == '>' || *s == '`';
        if (n + (encode ? 3 : 1) >= cap) return false;
        if (!encode) { out[n++] = (char)*s; continue; }
        out[n++] = '%';
        out[n++] = hex[*s >> 4];
        out[n++] = hex[*s & 15];
    }
    out[n] = '\0';
    return true;
}

#include "navigation_authority.inc"

static JSValue ask_url(os64_dom_t *dom, JSContext *ctx, os64_dom_navigation_kind_t kind, JSValueConst value,
                       bool fragment, bool assign)
{
    if (!asks_for_itself(dom))
        return context_navigate(dom, ctx, value, fragment ? D_NAV_HASH :
            kind == OS64_DOM_NAVIGATE_REPLACE ? D_NAV_REPLACE : assign ? D_NAV_ASSIGN : D_NAV_HREF);
    DString text = {0};
    if (!d_string(dom, ctx, value, &text)) return JS_EXCEPTION;
    /* A retired window navigates nowhere, as HTML's navigate does nothing
     * for a document that is not fully active. */
    d_owner_t owner = d_owner_live(dom, ctx);
    if (owner.is != D_OWNER_LIVE) {
        d_string_free(dom, &text);
        return owner.is == D_OWNER_INERT ? JS_UNDEFINED : JS_EXCEPTION;
    }
    char url[OS64_DOM_URL_MAX];
    bool resolved;
    if (fragment) {
        /* hash = names a place in this page: the address with its fragment
         * replaced, which the host reaches without a request (HTML § The
         * Location interface, the hash setter): one leading `#` taken off,
         * the rest parsed in the fragment state, and nothing at all when
         * that is the fragment the address already has (none counting as
         * the empty one). With the Modern Web switch off the name is
         * written as given and always asked for, as before the arc. */
        const char *base = page_url(dom);
        size_t keep = before_fragment(base);
        const char *name = text.data[0] == '#' ? text.data + 1 : text.data;
        char encoded[OS64_DOM_URL_MAX];
        if (dom->options.modern) {
            resolved = fragment_encoded(name, encoded, sizeof(encoded));
            const char *has = base[keep] == '#' ? base + keep + 1 : "";
            if (resolved && os64_strcmp(encoded, has) == 0) {
                d_string_free(dom, &text);
                return JS_UNDEFINED;
            }
        } else {
            resolved = os64_strlen(name) < sizeof(encoded);
            if (resolved) os64_strcopy(encoded, sizeof(encoded), name);
        }
        resolved = resolved && keep + 1 + os64_strlen(encoded) < sizeof(url);
        if (resolved) os64_snprintf(url, sizeof(url), "%.*s#%s", (int)keep, base, encoded);
    } else resolved = resolve(dom, text.data, url, sizeof(url));
    d_string_free(dom, &text);
    if (!resolved) return d_error(ctx, "SyntaxError", "The address cannot be resolved against this page");
    /* Nor does a document being left go anywhere, a fragment of its own
     * included (d_navigate). */
    if (dom->leaving) return JS_UNDEFINED;
    /* An address that differs from the document's only in a fragment it has
     * is HTML's navigation to a fragment, which happens now, inside the
     * script, when the host takes it (fragment_navigation): the same
     * address again replaces the entry rather than adding one. */
    const char *here = page_url(dom);
    size_t keep = before_fragment(url);
    if (url[keep] == '#' && keep == before_fragment(here) && os64_memcmp(url, here, keep) == 0) {
        bool same = os64_strcmp(url, here) == 0;
        int made = fragment_navigation(dom, ctx, url, kind == OS64_DOM_NAVIGATE_REPLACE || same);
        if (made != 0) return made < 0 ? JS_EXCEPTION : JS_UNDEFINED;
    }
    d_navigate(dom, kind, url, 0);
    return JS_UNDEFINED;
}

/* History specifies SecurityError for an inactive associated document,
 * including state and scroll-restoration reads. Exported state values do not
 * depend on that service and retain their ordinary object lifetime. */
static bool history_active(os64_dom_t *dom, JSContext *ctx)
{
    if (d_delivery_active(dom)) return true;
    d_error(ctx, "SecurityError", "The history document is inactive");
    return false;
}

/* The receiver, not the borrowed function's creation realm, owns a Location.
 * Registry identity checks do not execute author code or inspect prototypes. */
static os64_dom_t *location_receiver(os64_dom_t *owner, JSValueConst self)
{
    if (owner->binding_origin) {
        for (size_t i = 0; i < owner->cluster->count; ++i) {
            os64_dom_t *binding = owner->cluster->members[i];
            if (binding->binding_origin && d_same_object(self, binding->location)) return binding;
        }
        return NULL;
    }
    return d_same_object(self, owner->location) ? owner : NULL;
}

static JSValue location_member(os64_dom_t *owner, JSContext *ctx, JSValueConst self,
    JSValueConst value, int member, bool set)
{
    os64_dom_t *relevant = location_receiver(owner, self);
    if (!relevant) return JS_ThrowTypeError(ctx, "Illegal invocation");
    bool cross_origin = (member == L_HREF && set) || member == L_REPLACE;
    if (!d_location_access(relevant, ctx, cross_origin)) return JS_EXCEPTION;
    os64_dom_t *document = relevant;
    DBrowsingContext *context = relevant->browsing_context;
    if (context) {
        document = d_browsing_context_target(context, d_browsing_context_generation(context));
        /* A tombstone has no document. An uncommitted departure still has a
         * target but cannot supply services or be treated as a blank document. */
        if (!document && !context->discarded) return navigation_denied(ctx);
    }
    bool reads_url = !set && (member <= L_ORIGIN || member == L_TO_STRING);
    /* A removed frame's window keeps its document (the discarded context
     * still names it), and its Location reads that document's address, as
     * Chrome's does (kit chrome_f36.txt, k_a: `about:srcdoc`, the src). Only
     * the reads: nothing navigates a discarded context. */
    if (!document && reads_url && context && context->discarded && context->window == relevant)
        document = relevant;
    if (!document) {
        if (reads_url) {
            const char *blank = member == L_HREF || member == L_TO_STRING ? "about:blank" :
                member == L_PROTOCOL ? "about:" : member == L_PATHNAME ? "blank" :
                member == L_ORIGIN ? "null" : "";
            return JS_NewString(ctx, blank);
        }
        /* WebIDL string conversion precedes the null-document algorithm exit.
         * It may throw, but cannot enqueue a navigation on the tombstone. */
        if (set || member == L_ASSIGN || member == L_REPLACE) {
            DString text;
            if (!d_string(relevant, ctx, value, &text)) return JS_EXCEPTION;
            d_string_free(relevant, &text);
        }
        return JS_UNDEFINED;
    }
    /* An act asks who acts too: the incumbent, the navigation's source, must
     * be a binding that may act, so a retired realm's code navigates to no
     * address whether or not the window has a context (context_navigate asks the
     * same of a context's navigation). The access check above asked only an
     * origin, which a retired realm's code may still be compared by. Such
     * code is answered as Chrome 159 answers it: its address converted and
     * neither parsed nor followed, nothing thrown (kit
     * chrome_f36_retired.txt, `hrefset`, `lochash`, `locnav`, `assign`,
     * `sethash`, `search`, and `badhref`, a bad address answering nothing).
     * A reload names no source but the document, and Chrome's reloads for
     * such code (`reload`), so it goes on to the entry's check. An
     * incumbent that is no binding of the page is refused. */
    if (!reads_url && relevant->binding_origin && !origin_settings(relevant, OS64_JS_SETTINGS_INCUMBENT)) {
        if (!d_origin_binding(relevant, OS64_JS_SETTINGS_INCUMBENT)) return navigation_denied(ctx);
        if (member != L_RELOAD) {
            if (set || member == L_ASSIGN || member == L_REPLACE) {
                DString text;
                if (!d_string(relevant, ctx, value, &text)) return JS_EXCEPTION;
                d_string_free(relevant, &text);
            }
            return JS_UNDEFINED;
        }
    }
    if (context && !cross_origin && (reads_url || member == L_RELOAD ||
            (set && member != L_HASH))) {
        /* A read asks only whose code reads, a retired realm's included
         * (d_origin_binding); a reload or a set acts, so its entry must be
         * a binding that may act. */
        os64_dom_t *entry = reads_url ? d_origin_binding(document, OS64_JS_SETTINGS_ENTRY)
                                      : origin_settings(document, OS64_JS_SETTINGS_ENTRY);
        if (!entry || !way_origin_same(entry->binding_origin, document->binding_origin))
            return navigation_denied(ctx);
    }
    if (reads_url) return location_part(document, ctx, member == L_TO_STRING ? L_HREF : member);
    switch (member) {
    case L_HREF: return ask_url(document, ctx, OS64_DOM_NAVIGATE_URL, value, false, false);
    case L_HASH: return ask_url(document, ctx, OS64_DOM_NAVIGATE_URL, value, true, false);
    case L_ASSIGN: return ask_url(document, ctx, OS64_DOM_NAVIGATE_URL, value, false, true);
    case L_REPLACE: return ask_url(document, ctx, OS64_DOM_NAVIGATE_REPLACE, value, false, false);
    case L_RELOAD: {
        if (!asks_for_itself(document))
            return context_navigate(document, ctx, JS_UNDEFINED, D_NAV_RELOAD);
        /* As ask_url: a retired window reloads nothing. */
        d_owner_t owner = d_owner_live(document, ctx);
        if (owner.is == D_OWNER_LIVE)
            d_navigate(document, OS64_DOM_NAVIGATE_RELOAD, page_url(document), 0);
        return owner.is == D_OWNER_THROWN ? JS_EXCEPTION : JS_UNDEFINED;
    }
    default: return JS_UNDEFINED;
    }
}

static JSValue window_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv,
                             int magic, JSValue *data)
{
    os64_dom_t *dom = d_member_callback(ctx, self, &magic, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    bool set = (magic & D_SET) != 0;
    magic &= ~D_SET;
    JSValueConst value = argc > 0 ? argv[0] : JS_UNDEFINED;
    if (magic <= L_TO_STRING) return location_member(dom, ctx, self, value, magic, set);
    if (magic >= H_BACK && magic <= H_LENGTH && (dom = d_receiver_binding(dom, ctx, self, D_RECEIVER_HISTORY)) == NULL)
        return JS_EXCEPTION;
    /* Another binding's window document is that window's host's to open,
     * write and close; window.open, open() with three arguments, is
     * always the caller's own window's. */
    os64_dom_t *window = dom;
    const os64_html_node_t *made = magic >= W_WRITE ? write_target(dom, self, &window) : NULL;
    /* A retired window's document is opened, written and closed by nothing
     * (the owner's door's INERT answer): open() answers the document and
     * the rest undefined, write and writeln still converting what they
     * were given, as Chrome 159 answers a page calling them on a removed
     * frame's kept document (where it writes; DEBTS.md). Nor by anything is
     * one being left (HTML's unload counter), which answers the same. */
    if (made == NULL && magic >= W_WRITE && !(magic == W_OPEN && argc >= 3)) {
        d_owner_t door = d_owner_live(window, ctx);
        if (door.is == D_OWNER_THROWN) return JS_EXCEPTION;
        if (door.is == D_OWNER_INERT || window->leaving) {
            for (int i = 0; magic <= W_WRITELN && i < argc; i++) {
                JSValue given = d_trusted_text(dom, NULL, ctx, argv[i], D_TRUSTED_HTML, NULL);
                JSValue text = JS_ToString(ctx, given);
                JS_FreeValue(ctx, given);
                if (JS_IsException(text)) return text;
                JS_FreeValue(ctx, text);
            }
            return magic == W_OPEN ? JS_DupValue(ctx, self) : JS_UNDEFINED;
        }
    }
    if (window != dom && (window->options.reopen == NULL || (magic == W_OPEN && argc >= 3)))
        return d_error(ctx, "InvalidStateError", WRITE_FOREIGN);
    switch (magic) {
    case H_BACK: case H_FORWARD: case H_GO: {
        int32_t delta = magic == H_BACK ? -1 : 1;
        if (magic == H_GO) {
            delta = 0;
            if (argc > 0 && JS_ToInt32(ctx, &delta, value) < 0) return JS_EXCEPTION;
        }
        if (!history_active(dom, ctx)) return JS_EXCEPTION;
        /* go(0) is a reload, as HTML's traversal makes it. */
        if (delta == 0) d_navigate(dom, OS64_DOM_NAVIGATE_RELOAD, page_url(dom), 0);
        else d_navigate(dom, OS64_DOM_NAVIGATE_HISTORY, NULL, delta);
        return JS_UNDEFINED;
    }
    case H_LENGTH: {
        /* The session's entries are the host's to count once the arc's
         * history is on; a window with no host is one entry. */
        if (!history_active(dom, ctx)) return JS_EXCEPTION;
        uint32_t entries = 1;
        if (dom->options.modern && dom->history_host.length != NULL) {
            if (!d_provider_enter(dom)) { history_active(dom, ctx); return JS_EXCEPTION; }
            entries = dom->history_host.length(dom->history_host.opaque);
            d_provider_leave(dom);
            if (!history_active(dom, ctx)) return JS_EXCEPTION;
        }
        return JS_NewUint32(ctx, entries > 0 ? entries : 1);
    }
    case W_STATUS: {
        /* HTML keeps the string last set, and reads it back; the status
         * line itself stays the browser's, which shows none of it. */
        if (!set) return JS_DupValue(ctx, dom->status->value);
        JSValue text = JS_ToString(ctx, value);
        if (JS_IsException(text)) return text;
        JS_FreeValue(ctx, dom->status->value);
        dom->status->value = text;
        return JS_UNDEFINED;
    }
    case W_DEFAULT_STATUS:
        /* No standard has defaultStatus: the old web assigns it and expects
         * no complaint, and it reads empty. */
        return set ? JS_UNDEFINED : JS_NewString(ctx, "");
    case W_WRITE: case W_WRITELN: {
        /* A Trusted Types sink (TRUSTED_TYPES.md § 3.1, row 9), whose
         * document judges the arguments joined; what it answers is written
         * in their place. The parser is looked at after. */
        bool line = magic == W_WRITELN;
        JSValue judged = d_trusted_written(made != NULL ? d_owner(dom, made) : window, ctx, argc, argv, line);
        if (JS_IsException(judged)) return judged;
        JSValueConst whole = judged;
        if (!JS_IsUndefined(judged)) {
            argc = 1;
            argv = &whole;
        }
        JSValue result = made != NULL ? d_made_write(dom, ctx, made, argc, argv, line)
                                      : document_write(dom, window, ctx, argc, argv, line);
        JS_FreeValue(ctx, judged);
        return result;
    }
    case W_OPEN:
        /* With three arguments, open() is the window's window.open, for a
         * document that is fully active (window_fully_active): a document
         * made by script has no window to open from, and a frame whose
         * iframe left its document is not fully active. */
        if (argc >= 3) {
            if (made != NULL || !window_fully_active(dom))
                return d_error(ctx, "InvalidAccessError", "This document is not fully active");
            return d_window_open(dom, ctx, argc, argv);
        }
        /* The window's open() over a script of its parser that is running
         * answers the document and changes nothing. Otherwise a host that
         * reopens runs the open steps (open_steps), and refuses a document
         * it does not reopen (a page's own, DEBTS.md); a host that does
         * not is asked by an empty write whether there is an insertion
         * point, and without one open() is refused. */
        if (made != NULL) return d_made_open(dom, ctx, made);
        if (window->options.reopen != NULL)
            return open_steps(window, dom, ctx) < 0 ? JS_EXCEPTION : JS_DupValue(ctx, self);
        if (host_write(dom, "", 0) == OS64_HTML_BAD_ARGUMENT)
            return d_error(ctx, "InvalidStateError", WRITE_ENDED);
        return JS_DupValue(ctx, self);
    case W_CLOSE: {
        /* close() acts only on a parser open() created: a document of its
         * own's, or the written parse a host that reopens has in hand. */
        if (made != NULL) return d_made_close(dom, ctx, made);
        os64_dom_written_t w;
        int64_t status = reopen_call(window, REOPEN_CLOSE, NULL, 0, &w);
        return written_settle(window, status, &w) < 0 ? JS_EXCEPTION : JS_UNDEFINED;
    }
    default: return JS_ThrowTypeError(ctx, "Unknown window member");
    }
}

/* location itself: reading answers the object, assigning navigates, on
 * window and on document alike. A document with no window has none: it
 * reads null, and assigning to it is assigning to null's href. Window's
 * accessor has its receiver checked as every window member's is
 * (d_member_callback); Document.prototype's answers for a document of
 * this binding cluster and refuses anything else, as WebIDL refuses a
 * receiver that does not implement the interface, so the setter taken off
 * the prototype cannot navigate the page from a plain object. A document
 * answers for the window of the cluster member that owns it. */
enum { LOCATION_OF_WINDOW, LOCATION_OF_DOCUMENT };
static JSValue location_property(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv,
                                 int magic, JSValue *data)
{
    os64_dom_t *dom = d_member_callback(ctx, self, &magic, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    if ((magic & ~D_SET) == LOCATION_OF_DOCUMENT) {
        DValue *entry = JS_GetOpaque(self, dom->node_class);
        const os64_html_node_t *node = entry != NULL ? entry->node : NULL;
        if (node == NULL || node->kind != OS64_HTML_DOCUMENT || !d_same_cluster(entry->dom, dom))
            return d_throw_receiver(ctx, "Expected a Document receiver");
        // A document no member of the cluster owns is windowless, below.
        os64_dom_t *owner = d_owner(dom, node);
        if (owner != NULL) dom = owner;
    }
    else {
        /* The window's location is its browsing context's: a window
         * navigated away from answers with the window shown now's
         * (core.c d_context_window). */
        dom = d_context_window(dom, ctx, true);
        if (dom == NULL) return JS_EXCEPTION;
    }
    if (windowless(dom, self))
        return magic & D_SET ? JS_ThrowTypeError(ctx, "This document has no location") : JS_NULL;
    if (!d_member_access(dom, ctx, true)) return JS_EXCEPTION;
    if (magic & D_SET) return ask_url(dom, ctx, OS64_DOM_NAVIGATE_URL, argc > 0 ? argv[0] : JS_UNDEFINED, false, false);
    return JS_DupValue(ctx, dom->location->value);
}

static bool html_element(const os64_html_node_t *node, os64_html_tag_t tag)
{
    return node != NULL && node->kind == OS64_HTML_ELEMENT && node->ns == OS64_HTML_NS_HTML && node->tag == tag;
}

static bool type_is(const os64_html_node_t *node, const char *wanted, bool missing)
{
    const os64_html_attr_t *type = os64_html_attr(node, "type");
    if (type == NULL) return missing;
    const char *a = type->value, *b = wanted;
    while (*a != '\0' && *b != '\0' && (*a | 0x20) == *b) { a++; b++; }
    return *a == '\0' && *b == '\0';
}

/* A submit button (HTML § 4.10.2): a button of type submit, or of a type
 * that is neither reset nor button; an input of type submit or image. */
static bool submit_button(const os64_html_node_t *node)
{
    if (html_element(node, OS64_HTML_TAG_BUTTON))
        return type_is(node, "submit", true) || !(type_is(node, "reset", false) || type_is(node, "button", false));
    return html_element(node, OS64_HTML_TAG_INPUT) && (type_is(node, "submit", false) || type_is(node, "image", false));
}

static const os64_html_node_t *tree_root(const os64_html_node_t *node)
{
    while (node->parent != NULL) node = node->parent;
    return node;
}

/* DOM's connected: the shadow-including root is a document, so a node in
 * a shadow tree is connected when its host is. */
bool d_connected(const os64_html_node_t *node)
{
    return os64_html_shadow_including_root(node)->kind == OS64_HTML_DOCUMENT;
}

bool d_in_window_tree(const os64_dom_t *dom, const os64_html_node_t *node)
{
    return os64_html_shadow_including_root(node) == dom->document->document;
}

static bool form_associated(const os64_html_node_t *node)
{
    if (node == NULL || node->kind != OS64_HTML_ELEMENT || node->ns != OS64_HTML_NS_HTML) return false;
    switch (node->tag) {
    case OS64_HTML_TAG_INPUT: case OS64_HTML_TAG_BUTTON: case OS64_HTML_TAG_SELECT:
    case OS64_HTML_TAG_TEXTAREA: case OS64_HTML_TAG_FIELDSET: case OS64_HTML_TAG_OUTPUT:
    case OS64_HTML_TAG_OBJECT:
        return true;
    default:
        return false;
    }
}

/* HTML's form owner (§ 4.10.17.3, "reset the form owner"): the parser's
 * record; else, for a control in a document (any document's, as libpage's
 * node_owner reads it), the form its `form` attribute names by ID, and
 * none for an empty one, since no ID is empty; else the nearest form
 * ancestor, which is a control's in no document whatever the attribute
 * says. libhtml clears a record the moment it stops being true, so a
 * record found is believed. */
const os64_html_node_t *d_form_owner(const os64_html_node_t *node)
{
    if (!form_associated(node)) return NULL;
    if (node->form_owner != NULL) return node->form_owner;
    const os64_html_attr_t *named = os64_html_attr(node, "form");
    if (named != NULL && d_connected(node)) {
        if (named->value[0] == '\0') return NULL;
        const os64_html_node_t *root = tree_root(node);
        for (const os64_html_node_t *at = root; at != NULL;) {
            const os64_html_attr_t *id = at->kind == OS64_HTML_ELEMENT ? os64_html_attr(at, "id") : NULL;
            if (id != NULL && os64_strcmp(id->value, named->value) == 0)
                return html_element(at, OS64_HTML_TAG_FORM) ? at : NULL;
            if (at->first_child != NULL) { at = at->first_child; continue; }
            while (at != root && at->next == NULL) at = at->parent;
            at = at != root ? at->next : NULL;
        }
        return NULL;
    }
    for (const os64_html_node_t *at = node->parent; at != NULL; at = at->parent)
        if (html_element(at, OS64_HTML_TAG_FORM)) return at;
    return NULL;
}

bool d_control_disabled(const os64_html_node_t *node)
{
    if (!form_associated(node) || node->tag == OS64_HTML_TAG_OBJECT || node->tag == OS64_HTML_TAG_OUTPUT)
        return false;
    if (os64_html_attr(node, "disabled") != NULL) return true;
    /* Read the live tree: pointer/click listeners can change fieldsets before
     * activation. A first-legend exemption applies to that fieldset alone;
     * an outer disabled fieldset can still disable the same control. */
    for (const os64_html_node_t *below = node, *up = node->parent; up != NULL;
         below = up, up = up->parent) {
        if (!html_element(up, OS64_HTML_TAG_FIELDSET) || os64_html_attr(up, "disabled") == NULL)
            continue;
        const os64_html_node_t *legend = up->first_child;
        while (legend != NULL && !html_element(legend, OS64_HTML_TAG_LEGEND)) legend = legend->next;
        if (below != legend) return true;
    }
    return false;
}

/* Fire `event` (taken; JS_EXCEPTION when it could not be made), which a
 * script's action raises, inside the script's task. */
static int fire_made(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, JSValue event)
{
    if (JS_IsException(event)) return -1;
    int result = d_dispatch(dom, ctx, event, node);
    JS_FreeValue(ctx, event);
    return result;
}

/* Fire a plain event the browser fires for an element's activation or a
 * form verb: trusted whatever started it, a script's click() or reset()
 * included, as HTML's "fire an event" says and Chrome 159 and Firefox
 * answer (kit frames-f3/click, chrome_c1_submit.txt, firefox_c1_submit.txt,
 * the c1 capture's T6, T7 and T10 rows). */
static int fire(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, const char *type,
                bool bubbles, bool cancelable)
{
    return fire_made(dom, ctx, node, d_event_new(dom, ctx, type, bubbles, cancelable, true));
}

/* What the host performs for an element: a form's reset, which the host
 * carries out on the page's model and widgets. Only for an element of the
 * window's document: a document with no window has no model, so a form's
 * reset there fires its event and resets no control (DEBTS.md § Classic
 * browser scripting). Focus and blur ask through focus.c's steps. */
static void notify(os64_dom_t *dom, const os64_html_node_t *node, os64_dom_activation_t what)
{
    dom = d_owner(dom, node);
    if (dom->options.activate != NULL && d_window_document(dom, node) && d_provider_enter(dom)) {
        dom->options.activate(dom->options.host_opaque, node, what);
        d_provider_leave(dom);
    }
}

/* A form's submission: unless the script called submit() itself, HTML
 * validates the form's constraints (validity.c, with the Modern Web switch
 * on; skipped by the submitter's formnovalidate or the form's novalidate),
 * and stops when they fail, then fires submit at the form (a SubmitEvent
 * whose submitter is the button, null for a submission with none, with the
 * switch on); a submit nobody cancelled becomes the ask. A
 * form in a document with no window, or in no document, cannot navigate,
 * and HTML submits nothing from it, not even the event. */
static int submit(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *form,
                  const os64_html_node_t *submitter, bool event, bool native)
{
    if (!d_delivery_active(dom) || !d_window_document(dom, form) || !d_connected(form)) return 1;
    /* A sandbox without allow-forms: HTML's form submission returns before
     * validating or firing anything. */
    os64_dom_t *document = d_owner(dom, form);
    if (d_sandboxed(document, WAY_SANDBOX_FORMS)) {
        d_sandbox_refused(document, WAY_SANDBOX_FORMS, "a form's submission (the sandbox has no allow-forms)");
        return 1;
    }
    if (!event) {
        d_follow(dom, OS64_DOM_NAVIGATE_SUBMIT, form, submitter, false);
        return 1;
    }
    /* HTML's firing-submission-events flag: a submission asked from inside
     * this form's own invalid or submit listener does nothing, rather than
     * validating and firing again until the engine's stack gives out. */
    os64_dom_t *guard = d_creation_owner(dom, form);
    for (const struct DClicking *at = guard->submitting; at != NULL; at = at->next)
        if (at->node == form) return 1;
    struct DClicking self = {form, guard->submitting};
    guard->submitting = &self;
    bool novalidate = (submitter != NULL && os64_html_attr(submitter, "formnovalidate") != NULL) ||
        os64_html_attr(form, "novalidate") != NULL;
    int valid = novalidate ? 1 : d_form_validate(dom, ctx, form, true);
    int result = valid > 0 ? fire_made(dom, ctx, form, d_submit_event_new(dom, ctx, submitter)) : valid < 0 ? -1 : 1;
    guard->submitting = self.next;
    /* The submit listener can adopt or disconnect the form. */
    dom = d_owner(dom, form);
    if (valid > 0 && result > 0 && d_delivery_active(dom) && d_window_document(dom, form) && d_connected(form))
        d_follow(dom, OS64_DOM_NAVIGATE_SUBMIT, form, submitter, native);
    return result;
}

static int reset(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *form)
{
    int result = fire(dom, ctx, form, "reset", true, true);
    if (result > 0) notify(dom, form, OS64_DOM_ACTIVATE_RESET);
    return result;
}

/* A CLICK'S ACTIVATION (DOM § 2.9, HTML's activation behaviours): which
 * elements have one, and its halves either side of the click's listeners.
 * A link with an href, a button, and an input that is a checkbox, a radio
 * or a button of any kind have one (one that may then do nothing: a button
 * with no form). Before the listeners, a checkbox or radio changes, its
 * state kept (HTML's legacy-pre-activation behaviour), a checkbox's
 * indeterminate flag cleared with it; after them, a cancelled click puts it
 * back (legacy-canceled-activation), and one nobody cancelled runs the
 * activation behaviour: a changed box's input and change, a link
 * followed, a form submitted or reset (not by a disabled button). Both
 * element.click() and script-dispatched clicks of MouseEvent and its heirs
 * come here, as do native pointer clicks. Legacy host clicks retain host defaults.
 * A label's is d_activation_for's, since it depends on the click. */
bool d_activation_has(const os64_html_node_t *node)
{
    if (html_element(node, OS64_HTML_TAG_A) || html_element(node, OS64_HTML_TAG_AREA))
        return os64_html_attr_ns(node, NULL, "href") != NULL;
    if (html_element(node, OS64_HTML_TAG_BUTTON)) return true;
    return html_element(node, OS64_HTML_TAG_INPUT) &&
        (type_is(node, "checkbox", false) || type_is(node, "radio", false) || type_is(node, "submit", false) ||
         type_is(node, "image", false) || type_is(node, "reset", false) || type_is(node, "button", false));
}

/* HTML's interactive content, as Chrome's label activation reads it: a
 * click on any of these inside a label is its own and not the label's
 * (FOCUS.md p09, and a capture of details, audio and video with controls,
 * and img with usemap). Chrome does not count an object with usemap, so
 * neither does this. */
static bool interactive(const os64_html_node_t *node)
{
    if (d_activation_has(node)) return true;
    if (html_element(node, OS64_HTML_TAG_INPUT)) return !type_is(node, "hidden", false);
    if (html_element(node, OS64_HTML_TAG_AUDIO) || html_element(node, OS64_HTML_TAG_VIDEO))
        return os64_html_attr_ns(node, NULL, "controls") != NULL;
    if (html_element(node, OS64_HTML_TAG_IMG)) return os64_html_attr_ns(node, NULL, "usemap") != NULL;
    return html_element(node, OS64_HTML_TAG_SELECT) || html_element(node, OS64_HTML_TAG_TEXTAREA) ||
        html_element(node, OS64_HTML_TAG_IFRAME) || html_element(node, OS64_HTML_TAG_LABEL) ||
        html_element(node, OS64_HTML_TAG_DETAILS);
}

/* Whether `node` has activation behaviour for a click whose target is
 * `target`: d_activation_has's answer, except for a label. A label with a
 * labelled control has one for a click whose target is not inside
 * interactive content within the label (the control itself included, which
 * has its own): it focuses the control and clicks it (Chrome's d05 and
 * p09), with the click the label heard: a person's click is the person's
 * at the control, trusted and activating as theirs, and label.click()'s is
 * the script's (Chrome's p10, click_activate). */
bool d_activation_for(const os64_html_node_t *node, const os64_html_node_t *target)
{
    if (!html_element(node, OS64_HTML_TAG_LABEL)) return d_activation_has(node);
    if (d_label_control(node) == NULL) return false;
    for (const os64_html_node_t *at = target; at != NULL && at != node; at = at->parent)
        if (interactive(at)) return false;
    return true;
}

static int click(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, const DActivation *from);

int d_activation_before(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, DActivation *saved)
{
    bool radio = html_element(node, OS64_HTML_TAG_INPUT) && type_is(node, "radio", false);
    bool checkbox = html_element(node, OS64_HTML_TAG_INPUT) && type_is(node, "checkbox", false);
    *saved = (DActivation){.checkable = (radio || checkbox) && !d_control_disabled(node), .checkbox = checkbox,
                           .origin = JS_UNDEFINED};
    if (!saved->checkable) return 0;
    int64_t status = os64_page_node_checked(d_owner(dom, node)->state, node, &saved->was);
    if (status >= 0) status = os64_page_node_indeterminate(d_owner(dom, node)->state, node, &saved->was_indeterminate);
    if (status >= 0) status = os64_page_node_set_checked(d_owner(dom, node)->state, node, radio ? true : !saved->was);
    if (status >= 0 && checkbox) status = os64_page_node_set_indeterminate(d_owner(dom, node)->state, node, false);
    if (status < 0) { d_page_error(ctx, status); return -1; }
    return 0;
}

int d_activation_after(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, bool canceled,
                       const DActivation *saved)
{
    dom = d_owner(dom, node);
    if (saved->checkable) {
        bool now = false;
        int result = 1;
        if (canceled) {
            int64_t status = os64_page_node_set_checked(d_owner(dom, node)->state, node, saved->was);
            if (status >= 0 && saved->checkbox)
                status = os64_page_node_set_indeterminate(d_owner(dom, node)->state, node, saved->was_indeterminate);
            if (status < 0) { d_page_error(ctx, status); return -1; }
        } else if (os64_page_node_checked(d_owner(dom, node)->state, node, &now) >= 0 && now != saved->was) {
            /* HTML's checkbox and radio activation: input is composed,
             * change is not, and both are trusted (fire's reason). */
            JSValue input = d_event_new(dom, ctx, "input", true, false, true);
            if (!JS_IsException(input)) d_event_set_composed(dom, input);
            result = fire_made(dom, ctx, node, input);
            if (result >= 0) result = fire(dom, ctx, node, "change", true, false);
        }
        return result;
    }
    if (canceled || d_control_disabled(node)) return 0;
    if (html_element(node, OS64_HTML_TAG_LABEL)) {
        const os64_html_node_t *control = d_label_control(node);
        if (control == NULL) return 1;
        os64_html_hold(dom->document, control);
        int result = d_focus_element(dom, ctx, control, D_FOCUS_LABEL) < 0 ? -1 : click(dom, ctx, control, saved);
        os64_html_release(dom->document, control);
        return result;
    }
    if ((html_element(node, OS64_HTML_TAG_A) || html_element(node, OS64_HTML_TAG_AREA)) &&
        os64_html_attr_ns(node, NULL, "href") != NULL) {
        /* HTML's "cannot navigate": a link in a document with no window,
         * and an area that is not in its document, where an a may be. */
        if (d_window_document(dom, node) && (html_element(node, OS64_HTML_TAG_A) || d_connected(node)))
            d_follow(dom, OS64_DOM_NAVIGATE_FOLLOW, node, NULL, saved->native);
        return 1;
    }
    bool button = html_element(node, OS64_HTML_TAG_BUTTON);
    bool input = html_element(node, OS64_HTML_TAG_INPUT);
    const os64_html_node_t *form = d_form_owner(node);
    if (form == NULL || d_control_disabled(node)) return 1;
    if (submit_button(node)) return submit(dom, ctx, form, node, true, saved->native);
    if ((button || input) && type_is(node, "reset", false)) return reset(dom, ctx, form);
    return 1;
}

/* A click at `node`: element.click()'s with `from` NULL, or the one a
 * label's activation forwards to its control, standing for the click the
 * label heard (`from`'s origin, dispatched as that click was: a person's,
 * trusted and in the host's task, is the person's at the control too). With
 * the switch on it is a PointerEvent (d_click_event_new), whose dispatch
 * runs the activation, the element's or, for one with none, its nearest
 * ancestor's. With it off it is a plain Event, which no dispatch
 * activates, so the element's own activation runs here, around it, as
 * before the arc. */
static int click_activate(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, const DActivation *from)
{
    if (dom->ui_prototypes[D_UI_MOUSE] != NULL) {
        JSValue event = d_click_event_new(dom, ctx, node, from != NULL ? from->origin : JS_UNDEFINED);
        if (JS_IsException(event)) return -1;
        int result = from != NULL && from->host != NULL ? d_dispatch_node_task(dom, ctx, event, node, from->host)
                                                        : d_dispatch(dom, ctx, event, node);
        JS_FreeValue(ctx, event);
        return result;
    }
    DActivation saved;
    if (d_activation_before(dom, ctx, node, &saved) < 0) return -1;
    /* A script's synthetic click, untrusted, unlike what its activation fires. */
    int result = fire_made(dom, ctx, node, d_event_new(dom, ctx, "click", true, true, false));
    if (result < 0) return result;
    return d_activation_after(dom, ctx, node, result == 0, &saved);
}

/* HTML's click-in-progress flag: an onclick that clicks its own element
 * returns at once instead of recursing until the engine's stack gives out.
 * A different element may still be clicked from inside the listener. The
 * flag is a link in a chain on the C stack, so every exit clears it. */
static int click(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, const DActivation *from)
{
    if (d_control_disabled(node)) return 1;
    os64_dom_t *guard = d_creation_owner(dom, node);
    for (const struct DClicking *at = guard->clicking; at != NULL; at = at->next)
        if (at->node == node) return 1;
    struct DClicking self = {node, guard->clicking};
    guard->clicking = &self;
    int result = click_activate(dom, ctx, node, from);
    guard->clicking = self.next;
    return result;
}

JSValue d_element_action(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, int action)
{
    int result = 1;
    switch (action) {
    case A_CLICK: result = click(dom, ctx, node, NULL); break;
    case A_FOCUS: result = d_focus_element(dom, ctx, node, D_FOCUS_SCRIPT) < 0 ? -1 : 1; break;
    case A_BLUR: result = d_blur_element(dom, ctx, node) < 0 ? -1 : 1; break;
    case A_SUBMIT: result = submit(dom, ctx, node, NULL, false, false); break;
    case A_REQUEST_SUBMIT: result = submit(dom, ctx, node, NULL, true, false); break;
    case A_RESET: result = reset(dom, ctx, node); break;
    default: return JS_ThrowTypeError(ctx, "Unknown element action");
    }
    return result < 0 ? JS_EXCEPTION : JS_UNDEFINED;
}

static JSValue element_method(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv,
                              int magic, JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    const os64_html_node_t *node = d_node(dom, ctx, self);
    if (node == NULL) return JS_EXCEPTION;
    if (node->kind != OS64_HTML_ELEMENT) return JS_ThrowTypeError(ctx, "Expected an element");
    dom = d_owner(dom, node);
    /* requestSubmit(submitter) (HTML § 4.10.3): a submitter given is a
     * submit button this form owns, and the submission is its. */
    if (magic == A_REQUEST_SUBMIT && argc > 0 && !JS_IsUndefined(argv[0]) && !JS_IsNull(argv[0])) {
        const os64_html_node_t *submitter = d_node(dom, ctx, argv[0]);
        if (submitter == NULL) return JS_EXCEPTION;
        if (!submit_button(submitter)) return JS_ThrowTypeError(ctx, "The submitter is not a submit button");
        if (d_form_owner(submitter) != node)
            return d_error(ctx, "NotFoundError", "The submitter is not this form's");
        return submit(dom, ctx, node, submitter, true, false) < 0 ? JS_EXCEPTION : JS_UNDEFINED;
    }
    if (magic == A_FOCUS) return d_element_focus(dom, ctx, node, argc, argv);
    return d_element_action(dom, ctx, node, magic);
}

/* focus(options) (HTML § 6.6.6): a FocusOptions dictionary, its members
 * read in their order, focusVisible then preventScroll (no scroll is made
 * for the focus here, but its getter runs and may throw). Absent, null or
 * undefined, it is the script's plain focus(). */
JSValue d_element_focus(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, int argc,
                        JSValueConst *argv)
{
    int visible = D_FOCUS_SCRIPT;
    if (argc > 0 && !JS_IsUndefined(argv[0]) && !JS_IsNull(argv[0])) {
        if (!JS_IsObject(argv[0])) return JS_ThrowTypeError(ctx, "FocusOptions must be an object");
        JSValue member = d_dictionary_get(ctx, argv[0], "focusVisible");
        if (JS_IsException(member)) return JS_EXCEPTION;
        if (!JS_IsUndefined(member)) visible = JS_ToBool(ctx, member) ? D_FOCUS_SHOWN : D_FOCUS_HIDDEN;
        JS_FreeValue(ctx, member);
        member = d_dictionary_get(ctx, argv[0], "preventScroll");
        if (JS_IsException(member)) return JS_EXCEPTION;
        if (!JS_IsUndefined(member)) (void)JS_ToBool(ctx, member);
        JS_FreeValue(ctx, member);
    }
    return d_focus_element(dom, ctx, node, visible) < 0 ? JS_EXCEPTION : JS_UNDEFINED;
}

typedef struct { const char *name; int magic, argc; bool accessor, writable; } Member;

static JSValue object_with(os64_dom_t *dom, JSContext *ctx, DValue **slot, const Member *members,
                           size_t count)
{
    /* Over a prototype level of its own, empty but for what the Modern
     * Web's row puts there (d_window_objects_install), so the object's
     * chain has the same levels with the switch on or off. */
    JSValue level = JS_NewObject(ctx);
    if (JS_IsException(level)) return JS_EXCEPTION;
    JSValue object = JS_NewObjectProto(ctx, level);
    JS_FreeValue(ctx, level);
    *slot = d_retain(dom, ctx, object);
    if (*slot == NULL) return JS_EXCEPTION;
    for (size_t i = 0; i < count; i++)
        if ((members[i].accessor ?
             d_accessor(dom, ctx, (*slot)->value, members[i].name, window_member, members[i].magic, members[i].writable) :
             d_method(dom, ctx, (*slot)->value, members[i].name, window_member, members[i].argc, members[i].magic)) < 0)
            return JS_EXCEPTION;
    return JS_UNDEFINED;
}

int d_window_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    static const Member location[] = {
        {"href", L_HREF, 0, true, true}, {"protocol", L_PROTOCOL, 0, true, true},
        {"host", L_HOST, 0, true, true}, {"hostname", L_HOSTNAME, 0, true, true},
        {"port", L_PORT, 0, true, true}, {"pathname", L_PATHNAME, 0, true, true},
        {"search", L_SEARCH, 0, true, true}, {"hash", L_HASH, 0, true, true},
        {"origin", L_ORIGIN, 0, true, false}, {"assign", L_ASSIGN, 1, false, false},
        {"replace", L_REPLACE, 1, false, false}, {"reload", L_RELOAD, 0, false, false},
        {"toString", L_TO_STRING, 0, false, false}
    };
    static const Member history[] = {
        {"back", H_BACK, 0, false, false}, {"forward", H_FORWARD, 0, false, false},
        /* go's delta is optional, so its length is 0 (WebIDL's
         * operations). */
        {"go", H_GO, 0, false, false}, {"length", H_LENGTH, 0, true, false}
    };
    if (JS_IsException(object_with(dom, ctx, &dom->location, location,
                                   sizeof(location) / sizeof(location[0]))) ||
        JS_IsException(object_with(dom, ctx, &dom->history, history,
                                   sizeof(history) / sizeof(history[0]))))
        return -1;
    dom->status = d_retain(dom, ctx, JS_NewString(ctx, ""));
    if (dom->status == NULL) return -1;
    JSValueConst document_prototype = dom->prototypes[D_PROTO_DOCUMENT]->value;
    JSValueConst element_prototype = dom->prototypes[D_PROTO_ELEMENT]->value;
    JSValueConst form_prototype = dom->prototypes[D_PROTO_FORM]->value;
    /* history is a read-only accessor (HTML § Window): an assignment to it
     * is ignored outside strict mode, a TypeError in it. Its getter answers
     * the receiver's retained History object through d_held_getter. */
    if (d_accessor(dom, ctx, global, "location", location_property, LOCATION_OF_WINDOW, true) < 0 ||
        d_accessor(dom, ctx, document_prototype, "location", location_property, LOCATION_OF_DOCUMENT, true) < 0 ||
        d_held_getter(dom, ctx, global, "history", dom->history->value,
                      JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE) < 0 ||
        d_accessor(dom, ctx, global, "status", window_member, W_STATUS, true) < 0 ||
        d_accessor(dom, ctx, global, "defaultStatus", window_member, W_DEFAULT_STATUS, true) < 0 ||
        d_method(dom, ctx, document_prototype, "write", window_member, 0, W_WRITE) < 0 ||
        d_method(dom, ctx, document_prototype, "writeln", window_member, 0, W_WRITELN) < 0 ||
        d_method(dom, ctx, document_prototype, "open", window_member, 0, W_OPEN) < 0 ||
        d_method(dom, ctx, document_prototype, "close", window_member, 0, W_CLOSE) < 0 ||
        /* With the switch on, members.c's rows put these on HTMLElement's,
         * SVGElement's and MathMLElement's prototypes instead. */
        (!dom->options.modern && d_method(dom, ctx, element_prototype, "click", element_method, 0, A_CLICK) < 0) ||
        (!dom->options.modern && d_method(dom, ctx, element_prototype, "focus", element_method, 0, A_FOCUS) < 0) ||
        (!dom->options.modern && d_method(dom, ctx, element_prototype, "blur", element_method, 0, A_BLUR) < 0) ||
        d_method(dom, ctx, form_prototype, "submit", element_method, 0, A_SUBMIT) < 0 ||
        d_method(dom, ctx, form_prototype, "requestSubmit", element_method, 0, A_REQUEST_SUBMIT) < 0)
        return -1;
    /* The private Window's [LegacyUnforgeable] Location accessor retains its
     * PutForwards setter, but cannot be deleted or replaced by an author. */
    if (dom->binding_origin) {
        JSAtom key = JS_NewAtom(ctx, "location");
        if (key == JS_ATOM_NULL) return -1;
        int result = JS_DefineProperty(ctx, global, key, JS_UNDEFINED,
            JS_UNDEFINED, JS_UNDEFINED, JS_PROP_HAS_CONFIGURABLE | JS_PROP_THROW);
        JS_FreeAtom(ctx, key);
        if (result < 0) return -1;
    }
    if (d_method(dom, ctx, form_prototype, "reset", element_method, 0, A_RESET) < 0) return -1;
    return d_classic_install(dom, ctx, global);
}

/* HISTORY (HTML § The History interface; MODERN_WEB.md § Slice 1b): the
 * Modern Web table's row. A state update (pushState, replaceState) changes
 * the address and the state and fires nothing; a fragment navigation and
 * a traversal to an entry of this document are the host's, which fires
 * popstate, then hashchange when the fragment moved, through
 * os64_dom_history_event. */

void os64_dom_set_history(os64_dom_t *dom, const os64_dom_history_t *history)
{
    if (dom == NULL || dom->closed || dom->departure_finishing || dom->departure_finished) return;
    if (history != NULL) dom->history_host = *history;
    else os64_memset(&dom->history_host, 0, sizeof(dom->history_host));
}

bool os64_dom_history_manual(const os64_dom_t *dom)
{
    return dom != NULL && dom->scroll_manual;
}

/* A state's JSON, as the binding writes it: what JSON can carry of a
 * structured clone, and nothing else (dom.h § HISTORY). */
typedef struct {
    os64_dom_t *dom;
    char *text;
    size_t used, cap;
    JSValueConst path[64];      // the objects the walk is inside, for a cycle
} DJson;

static int json_put(DJson *j, JSContext *ctx, const char *s, size_t n)
{
    if (n > OS64_DOM_STATE_MAX - j->used) {
        d_error(ctx, "QuotaExceededError", "A history state may be at most 2 MiB of JSON");
        return -1;
    }
    if (j->used + n + 1 > j->cap) {
        size_t cap = j->cap > 0 ? j->cap : 256;
        while (cap < j->used + n + 1) cap *= 2;
        char *grown = d_alloc(j->dom, cap);
        if (grown == NULL) {
            d_error(ctx, "QuotaExceededError", "No room for a history state");
            return -1;
        }
        if (j->used > 0) os64_memcpy(grown, j->text, j->used);
        d_free(j->dom, j->text);
        j->text = grown;
        j->cap = cap;
    }
    os64_memcpy(j->text + j->used, s, n);
    j->used += n;
    j->text[j->used] = '\0';
    return 0;
}

static int json_puts(DJson *j, JSContext *ctx, const char *s)
{
    return json_put(j, ctx, s, os64_strlen(s));
}

/* A value the engine writes for us: a number's or a string's JSON, which
 * the engine's own JSON.stringify writes for a primitive without running
 * any of the page's code. */
static int json_engine(DJson *j, JSContext *ctx, JSValue text)
{
    if (JS_IsException(text)) return -1;
    size_t length;
    const char *s = JS_ToCStringLen(ctx, &length, text);
    JS_FreeValue(ctx, text);
    if (s == NULL) return -1;
    int result = json_put(j, ctx, s, length);
    JS_FreeCString(ctx, s);
    return result;
}

#define CLONE_REFUSED(what) d_error(ctx, "DataCloneError", what " cannot be kept in a history state")

/* One value; 1 for an `undefined` an object leaves out, as JSON does. */
static int json_value(DJson *j, JSContext *ctx, JSValueConst v, int depth, bool in_array)
{
    if (JS_IsUndefined(v)) return in_array ? json_puts(j, ctx, "null") : 1;
    if (JS_IsNull(v)) return json_puts(j, ctx, "null");
    if (JS_IsBool(v)) return json_puts(j, ctx, JS_ToBool(ctx, v) ? "true" : "false");
    if (JS_IsNumber(v)) {
        double d;
        if (JS_ToFloat64(ctx, &d, v) < 0) return -1;
        union { double d; uint64_t bits; } sign = {d};
        if (!(d == d) || d > 1.7976931348623157e308 || d < -1.7976931348623157e308 ||
            (d == 0 && (sign.bits >> 63) != 0)) {
            CLONE_REFUSED("NaN, an infinity or -0");
            return -1;
        }
        return json_engine(j, ctx, JS_ToString(ctx, v));
    }
    if (JS_IsString(v)) return json_engine(j, ctx, JS_JSONStringify(ctx, v, JS_UNDEFINED, JS_UNDEFINED));
    if (!JS_IsObject(v)) {
        CLONE_REFUSED("A symbol or a BigInt");
        return -1;
    }
    JSClassID id = JS_GetClassID(v);
    bool array = id == j->dom->array_class;
    if (!array && id != j->dom->plain_class) {
        CLONE_REFUSED("Only plain objects and arrays; this object");
        return -1;
    }
    if (depth >= (int)(sizeof(j->path) / sizeof(j->path[0]))) {
        CLONE_REFUSED("An object nested this deep");
        return -1;
    }
    for (int i = 0; i < depth; i++)
        if (JS_VALUE_GET_PTR(j->path[i]) == JS_VALUE_GET_PTR(v)) {
            CLONE_REFUSED("An object that holds itself");
            return -1;
        }
    j->path[depth] = v;
    JSPropertyEnum *props = NULL;
    uint32_t count = 0;
    if (JS_GetOwnPropertyNames(ctx, &props, &count, v, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) < 0) return -1;
    int result = json_puts(j, ctx, array ? "[" : "{");
    if (array && result == 0) {
        /* A clone of an array keeps its holes and its named properties,
         * which JSON cannot carry (it writes a hole as null and leaves a
         * name out): only an array that is its own properties 0 to
         * length - 1 and nothing else is kept. */
        uint32_t length = 0;
        JSValue n = JS_GetPropertyStr(ctx, v, "length");
        result = JS_IsException(n) || JS_ToUint32(ctx, &length, n) < 0 ? -1 : 0;
        JS_FreeValue(ctx, n);
        for (uint32_t i = 0; result == 0 && i < count; i++) {
            JSAtom index = JS_NewAtomUInt32(ctx, i);
            bool listed = index == props[i].atom;
            JS_FreeAtom(ctx, index);
            if (!listed) result = -2;
        }
        if (result == 0 && count != length) result = -2;
        if (result == -2) {
            CLONE_REFUSED("An array with holes or named properties");
            result = -1;
        }
        for (uint32_t i = 0; result == 0 && i < count; i++) {
            if (i > 0) result = json_puts(j, ctx, ",");
            JSValue item = result == 0 ? JS_GetPropertyUint32(ctx, v, i) : JS_UNDEFINED;
            if (JS_IsException(item)) result = -1;
            if (result == 0) result = json_value(j, ctx, item, depth + 1, true);
            JS_FreeValue(ctx, item);
        }
    } else {
        bool first = true;
        for (uint32_t i = 0; result == 0 && i < count; i++) {
            JSValue item = JS_GetProperty(ctx, v, props[i].atom);
            if (JS_IsException(item)) { result = -1; break; }
            if (JS_IsUndefined(item)) continue;
            JSValue key = JS_AtomToString(ctx, props[i].atom);
            result = JS_IsException(key) ? -1 : 0;
            if (result == 0 && !first) result = json_puts(j, ctx, ",");
            if (result == 0) result = json_engine(j, ctx, JS_JSONStringify(ctx, key, JS_UNDEFINED, JS_UNDEFINED));
            JS_FreeValue(ctx, key);
            if (result == 0) result = json_puts(j, ctx, ":");
            if (result == 0) result = json_value(j, ctx, item, depth + 1, false);
            JS_FreeValue(ctx, item);
            first = false;
        }
    }
    JS_FreePropertyEnum(ctx, props, count);
    if (result == 0) result = json_puts(j, ctx, array ? "]" : "}");
    return result < 0 ? -1 : 0;
}

/* HTML's "can have its URL rewritten": the same scheme, host and port
 * (the user and password, which os64's parser refuses, by the text), and
 * outside http and https the same path too; only the query and the
 * fragment may move then. */
static uint16_t port_of(const os64_url_t *u)
{
    if (u->port != 0) return u->port;
    return os64_strcmp(u->scheme, "https") == 0 ? 443 : os64_strcmp(u->scheme, "http") == 0 ? 80 : 0;
}

static size_t before_query(const char *s)
{
    size_t n = 0;
    while (s[n] != '\0' && s[n] != '?' && s[n] != '#') n++;
    return n;
}

static bool rewritable(const char *document, const char *target)
{
    os64_url_t a, b;
    bool pa = os64_url_parse(document, &a) == OS64_URL_OK;
    bool pb = os64_url_parse(target, &b) == OS64_URL_OK;
    if (pa != pb) return false;
    if (pa) {
        if (os64_strcmp(a.scheme, b.scheme) != 0 || os64_strcmp(a.host, b.host) != 0 ||
            port_of(&a) != port_of(&b))
            return false;
        if (os64_strcmp(b.scheme, "http") == 0 || os64_strcmp(b.scheme, "https") == 0) return true;
        size_t n = before_query(a.path);
        return n == before_query(b.path) && os64_memcmp(a.path, b.path, n) == 0;
    }
    size_t n = before_query(document);
    return n == before_query(target) && os64_memcmp(document, target, n) == 0;
}

static char *copy_text(os64_dom_t *dom, const char *text, size_t length)
{
    char *copy = d_alloc(dom, length + 1);
    if (copy != NULL) {
        if (length > 0) os64_memcpy(copy, text, length);
        copy[length] = '\0';
    }
    return copy;
}

/* history.state's value: the current entry's JSON read once (a fresh
 * value, as StructuredDeserialize makes) and the same object every read
 * after, until the entry or its state changes. JS_EXCEPTION when it could
 * not be read; a new reference otherwise. */
static JSValue state_value(os64_dom_t *dom, JSContext *ctx)
{
    if (!dom->entry_state_read) {
        /* Made in the history's own realm, whichever window's member read
         * it first: every read answers this one object. */
        JSValue value = dom->entry_state != NULL
            ? JS_ParseJSON(d_receiver_realm(dom, ctx), dom->entry_state, dom->entry_state_length, "<history state>")
            : JS_NULL;
        if (JS_IsException(value)) return value;
        if (dom->entry_state_value == NULL) {
            if ((dom->entry_state_value = d_retain(dom, ctx, value)) == NULL) return JS_EXCEPTION;
        } else {
            JS_FreeValue(ctx, dom->entry_state_value->value);
            dom->entry_state_value->value = value;
        }
        dom->entry_state_read = true;
    }
    return JS_DupValue(ctx, dom->entry_state_value->value);
}

static JSValue update_state(os64_dom_t *dom, JSContext *ctx, int argc, JSValueConst *argv, bool push)
{
    if (argc < 2) return JS_ThrowTypeError(ctx, "%s needs a state and a title", push ? "pushState" : "replaceState");
    /* WebIDL converts every argument before a step runs: the unused title
     * to a string, the address to one unless it is null or undefined. */
    DString unused = {0}, url = {0};
    if (!d_string(dom, ctx, argv[1], &unused)) return JS_EXCEPTION;
    d_string_free(dom, &unused);
    bool has_url = argc > 2 && !JS_IsUndefined(argv[2]) && !JS_IsNull(argv[2]);
    if (has_url && !d_string(dom, ctx, argv[2], &url)) return JS_EXCEPTION;
    /* An empty address is none (HTML, after whatwg/html#9343): the entry
     * keeps the document's, its fragment included. */
    if (has_url && url.length == 0) {
        d_string_free(dom, &url);
        has_url = false;
    }
    DJson json = {.dom = dom};
    int written = !history_active(dom, ctx) ? -1 : JS_IsUndefined(argv[0]) ? json_puts(&json, ctx, "null")
                                          : json_value(&json, ctx, argv[0], 0, false);
    char target[OS64_DOM_URL_MAX];
    JSValue result = JS_UNDEFINED;
    if (written < 0 || !history_active(dom, ctx)) {
        result = JS_EXCEPTION;
    } else if (has_url && (!resolve(dom, url.data, target, sizeof(target)) || !rewritable(page_url(dom), target))) {
        result = d_error(ctx, "SecurityError", "A history entry's address must be this document's own origin");
    } else {
        if (!has_url) os64_strcopy(target, sizeof(target), page_url(dom));
        bool null_state = os64_strcmp(json.text, "null") == 0;
        char *address = copy_text(dom, target, os64_strlen(target));
        /* history.state is the history's own realm's object, whichever
         * window's member set it (d_receiver_realm). */
        JSValue value = address != NULL
            ? JS_ParseJSON(d_receiver_realm(dom, ctx), json.text, json.used, "<history state>") : JS_EXCEPTION;
        if (address == NULL) d_error(ctx, "QuotaExceededError", "No room for a history entry's address");
        if (!JS_IsException(value) && dom->entry_state_value == NULL) {
            dom->entry_state_value = d_retain(dom, ctx, JS_NULL);
            if (dom->entry_state_value == NULL) {
                JS_FreeValue(ctx, value);
                value = JS_EXCEPTION;
            }
        }
        /* The session has gone on from a document being left: what it does
         * to its own address and state reaches no entry of it. */
        if (!JS_IsException(value) && dom->history_host.update != NULL && !dom->leaving) {
            bool accepted = false;
            if (d_provider_enter(dom)) {
                accepted = dom->history_host.update(dom->history_host.opaque, target, null_state ? NULL : json.text,
                                                    null_state ? 0 : json.used, push);
                d_provider_leave(dom);
            }
            if (!history_active(dom, ctx)) {
                JS_FreeValue(ctx, value);
                value = JS_EXCEPTION;
            } else if (!accepted) {
                JS_FreeValue(ctx, value);
                value = d_error(ctx, "QuotaExceededError", "The browser could not keep another history entry");
            }
        }
        if (JS_IsException(value)) {
            d_free(dom, address);
            result = JS_EXCEPTION;
        } else {
            d_free(dom, dom->url);
            dom->url = address;
            d_free(dom, dom->entry_state);
            dom->entry_state = null_state ? NULL : json.text;
            dom->entry_state_length = null_state ? 0 : json.used;
            if (!null_state) json.text = NULL;
            JS_FreeValue(ctx, dom->entry_state_value->value);
            dom->entry_state_value->value = value;
            dom->entry_state_read = true;
            dom->entry_name++;
        }
    }
    d_free(dom, json.text);
    d_string_free(dom, &url);
    return result;
}

static JSValue history_event(os64_dom_t *dom, JSContext *ctx, void *arg);

/* A fragment navigation a script made (HTML § Navigate to a fragment): the
 * host takes the entry, the document's address and its null state follow,
 * and then — inside the script that asked, before it goes on — `popstate`,
 * because the navigation's "update document for history step application"
 * fires it there and then. The hashchange it owes is the host's to queue
 * (os64_dom_history_t.fragment). 1 when it was made, its popstate
 * dispatched or, when the binding had no room for it, reported, since the
 * navigation the script asked for stands; 0, with nothing changed and
 * nothing fired, when the host could not take it; -1 when it was made and
 * the runtime failed under a listener, or the owner's door threw, with an
 * exception pending. A window the provider retired meanwhile answers 1 with
 * nothing changed and nothing fired: retirement prevents a local commit and
 * fallback navigation even if the host already accepted its entry. */
static int fragment_navigation(os64_dom_t *dom, JSContext *ctx, const char *url, bool replace)
{
    if (!dom->options.modern || dom->history_host.fragment == NULL) return 0;
    char *address = copy_text(dom, url, os64_strlen(url));
    if (address == NULL) return 0;
    bool accepted = false;
    if (d_provider_enter(dom)) {
        accepted = dom->history_host.fragment(dom->history_host.opaque, url, replace);
        d_provider_leave(dom);
    }
    d_owner_t owner = d_owner_live(dom, ctx);
    if (owner.is != D_OWNER_LIVE) {
        d_free(dom, address);
        return owner.is == D_OWNER_INERT ? 1 : -1;
    }
    if (!accepted) {
        d_free(dom, address);
        return 0;
    }
    d_free(dom, dom->url);
    dom->url = address;
    d_free(dom, dom->entry_state);
    dom->entry_state = NULL;
    dom->entry_state_length = 0;
    dom->entry_state_read = false;
    dom->entry_name++;
    if (dom->popstate_prototype == NULL || !os64_dom_listens(dom, "popstate")) return 1;
    os64_dom_history_event_t popstate = {.entry = dom->entry_name};
    JSValue event = history_event(dom, ctx, &popstate);
    int dispatched = JS_IsException(event) ? -1 : d_dispatch(dom, ctx, event, NULL);
    JS_FreeValue(ctx, event);
    if (dispatched >= 0) return 1;
    if (!d_exception_catchable(ctx)) return -1;
    JSValue error = JS_GetException(ctx);
    d_report(dom, ctx, error);
    JS_FreeValue(ctx, error);
    return 1;
}

bool os64_dom_history_moved(os64_dom_t *dom, const char *url, const char *state, size_t length)
{
    if (!d_delivery_active(dom) || url == NULL || (state == NULL && length != 0)) return false;
    char *address = copy_text(dom, url, os64_strlen(url));
    char *kept = state != NULL ? copy_text(dom, state, length) : NULL;
    if (address == NULL || (state != NULL && kept == NULL)) {
        d_free(dom, address);
        d_free(dom, kept);
        return false;
    }
    d_free(dom, dom->url);
    dom->url = address;
    d_free(dom, dom->entry_state);
    dom->entry_state = kept;
    dom->entry_state_length = kept != NULL ? length : 0;
    dom->entry_state_read = false;
    dom->entry_name++;
    return true;
}

uint64_t os64_dom_history_entry(const os64_dom_t *dom)
{
    return dom != NULL ? dom->entry_name : 0;
}

/* A popstate's state: history.state itself while the entry it was owed
 * for is still the current one (the same object, as HTML's event and
 * history.state share one deserialization), else that entry's state read
 * from the JSON it carried. */
static JSValue owed_state(os64_dom_t *dom, JSContext *ctx, const os64_dom_history_event_t *what)
{
    if (what->entry == dom->entry_name) return state_value(dom, ctx);
    if (what->state == NULL) return JS_NULL;
    return JS_ParseJSON(ctx, what->state, what->length, "<history state>");
}

static JSValue history_event(os64_dom_t *dom, JSContext *ctx, void *arg)
{
    const os64_dom_history_event_t *what = arg;
    JSValueConst prototype = what->hashchange ? dom->hashchange_prototype->value : dom->popstate_prototype->value;
    JSValue event = d_event_new_proto(dom, ctx, prototype, what->hashchange ? "hashchange" : "popstate",
                                      false, false, true);
    if (JS_IsException(event)) return event;
    int defined;
    if (what->hashchange) {
        JSValue old_url = JS_NewString(ctx, what->old_url);
        defined = JS_IsException(old_url) ? -1
            : JS_DefinePropertyValueStr(ctx, event, "oldURL", old_url, JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE);
        JSValue new_url = defined < 0 ? JS_EXCEPTION : JS_NewString(ctx, what->new_url);
        if (defined >= 0)
            defined = JS_IsException(new_url) ? -1
                : JS_DefinePropertyValueStr(ctx, event, "newURL", new_url, JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE);
    } else {
        JSValue state = owed_state(dom, ctx, what);
        defined = JS_IsException(state) ? -1
            : JS_DefinePropertyValueStr(ctx, event, "state", state, JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE);
        if (defined >= 0)
            defined = JS_DefinePropertyValueStr(ctx, event, "hasUAVisualTransition", JS_FALSE,
                                                JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE);
    }
    if (defined < 0) {
        JS_FreeValue(ctx, event);
        return JS_EXCEPTION;
    }
    return event;
}

os64_js_status_t os64_dom_history_event(os64_dom_t *dom, const os64_dom_history_event_t *event,
                                        os64_js_outcome_t *outcome)
{
    if (outcome == NULL) return OS64_JS_BAD_ARGUMENT;
    os64_memset(outcome, 0, sizeof(*outcome));
    if (dom == NULL || event == NULL ||
        (event->hashchange ? event->old_url == NULL || event->new_url == NULL
                           : event->state == NULL && event->length != 0)) {
        outcome->status = OS64_JS_BAD_ARGUMENT;
        return outcome->status;
    }
    if (dom->closed) {
        outcome->status = OS64_JS_FAILED_RUNTIME;
        return outcome->status;
    }
    if (!d_delivery_active(dom)) return OS64_JS_OK;
    const char *type = event->hashchange ? "hashchange" : "popstate";
    if (!dom->options.modern || dom->popstate_prototype == NULL || !os64_dom_listens(dom, type))
        return OS64_JS_OK;
    return d_host_dispatch(dom, NULL, NULL, type, history_event, (void *)event, NULL, outcome);
}

enum { HS_PUSH, HS_REPLACE, HS_STATE, HS_RESTORATION };

static JSValue history_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv,
                              int magic, JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    /* The receiver's window's history, whichever window's interface the
     * member was taken from (d_receiver_binding). */
    dom = d_receiver_binding(dom, ctx, self, D_RECEIVER_HISTORY);
    if (dom == NULL) return JS_EXCEPTION;
    bool set = (magic & D_SET) != 0;
    magic &= ~D_SET;
    switch (magic) {
    case HS_PUSH: case HS_REPLACE: return update_state(dom, ctx, argc, argv, magic == HS_PUSH);
    case HS_STATE: return history_active(dom, ctx) ? state_value(dom, ctx) : JS_EXCEPTION;
    case HS_RESTORATION: {
        if (!set) return history_active(dom, ctx) ? JS_NewString(ctx, dom->scroll_manual ? "manual" : "auto") : JS_EXCEPTION;
        /* An enum attribute ignores a word it does not have (WebIDL). */
        const char *word = JS_ToCString(ctx, argc > 0 ? argv[0] : JS_UNDEFINED);
        if (word == NULL) return JS_EXCEPTION;
        if (!history_active(dom, ctx)) { JS_FreeCString(ctx, word); return JS_EXCEPTION; }
        if (os64_strcmp(word, "manual") == 0) dom->scroll_manual = true;
        else if (os64_strcmp(word, "auto") == 0) dom->scroll_manual = false;
        JS_FreeCString(ctx, word);
        return JS_UNDEFINED;
    }
    default: return JS_ThrowTypeError(ctx, "Unknown History member");
    }
}

/* `new PopStateEvent(type, {state, hasUAVisualTransition, ...})` and
 * `new HashChangeEvent(type, {oldURL, newURL, ...})`: an Event, and the
 * members of its own dictionary in WebIDL's order. */
static JSValue history_event_construct(JSContext *ctx, JSValueConst new_target, int argc,
                                       JSValueConst *argv, bool hashchange)
{
    os64_dom_t *dom = d_binding(ctx);
    if (dom == NULL) return JS_EXCEPTION;
    JSValue prototype = JS_GetPropertyStr(ctx, new_target, "prototype");
    if (JS_IsException(prototype)) return prototype;
    JSValueConst own = hashchange ? dom->hashchange_prototype->value : dom->popstate_prototype->value;
    JSValue event = d_event_construct(dom, ctx, argc, argv, JS_IsObject(prototype) ? prototype : own);
    JS_FreeValue(ctx, prototype);
    if (JS_IsException(event)) return event;
    static const char *const kHash[] = {"newURL", "oldURL"};
    static const char *const kPop[] = {"hasUAVisualTransition", "state"};
    const char *const *names = hashchange ? kHash : kPop;
    for (int i = 0; i < 2; i++) {
        JSValue value = argc > 1 && JS_IsObject(argv[1]) ? d_dictionary_get(ctx, argv[1], names[i]) : JS_UNDEFINED;
        if (!JS_IsException(value)) {
            if (hashchange) {
                JSValue text = JS_IsUndefined(value) ? JS_NewString(ctx, "") : JS_ToString(ctx, value);
                JS_FreeValue(ctx, value);
                value = text;
            } else if (i == 0) {
                int flag = JS_ToBool(ctx, value);
                JS_FreeValue(ctx, value);
                value = flag < 0 ? JS_EXCEPTION : JS_NewBool(ctx, flag != 0);
            } else if (JS_IsUndefined(value)) {
                value = JS_NULL;
            }
        }
        if (JS_IsException(value) ||
            JS_DefinePropertyValueStr(ctx, event, names[i], value, JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE) < 0) {
            JS_FreeValue(ctx, event);
            return JS_EXCEPTION;
        }
    }
    return event;
}

static JSValue popstate_construct(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    return history_event_construct(ctx, new_target, argc, argv, false);
}

static JSValue hashchange_construct(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    return history_event_construct(ctx, new_target, argc, argv, true);
}

int d_history_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    JSValue plain = JS_NewObject(ctx), array = JS_NewArray(ctx);
    if (JS_IsException(plain) || JS_IsException(array)) {
        JS_FreeValue(ctx, plain);
        JS_FreeValue(ctx, array);
        return -1;
    }
    dom->plain_class = JS_GetClassID(plain);
    dom->array_class = JS_GetClassID(array);
    JS_FreeValue(ctx, plain);
    JS_FreeValue(ctx, array);
    JSValueConst history = dom->history->value;
    if (d_method(dom, ctx, history, "pushState", history_member, 2, HS_PUSH) < 0 ||
        d_method(dom, ctx, history, "replaceState", history_member, 2, HS_REPLACE) < 0 ||
        d_accessor(dom, ctx, history, "state", history_member, HS_STATE, false) < 0 ||
        d_accessor(dom, ctx, history, "scrollRestoration", history_member, HS_RESTORATION, true) < 0)
        return -1;
    JSValue event_prototype = JS_GetClassProto(ctx, dom->event_class);
    JSValue event = JS_GetPropertyStr(ctx, global, "Event");
    JSValue popstate = JS_NewObjectProto(ctx, event_prototype);
    dom->popstate_prototype = d_retain(dom, ctx, popstate);
    JSValue hashchange = dom->popstate_prototype != NULL ? JS_NewObjectProto(ctx, event_prototype) : JS_EXCEPTION;
    dom->hashchange_prototype = dom->popstate_prototype != NULL ? d_retain(dom, ctx, hashchange) : NULL;
    int result = dom->hashchange_prototype == NULL || JS_IsException(event) ? -1 : 0;
    static const char *const names[] = {"PopStateEvent", "HashChangeEvent"};
    JSCFunction *const constructs[] = {popstate_construct, hashchange_construct};
    for (int i = 0; result == 0 && i < 2; i++) {
        JSValueConst own = i == 0 ? dom->popstate_prototype->value : dom->hashchange_prototype->value;
        JSValue f = d_interface_new(ctx, names[i], 1, constructs[i], own, event);
        if (JS_IsException(f) ||
            JS_DefinePropertyValueStr(ctx, global, names[i], f, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0)
            result = -1;
    }
    JS_FreeValue(ctx, event_prototype);
    JS_FreeValue(ctx, event);
    return result;
}

/* THE WINDOW'S OWN OBJECTS AS THEIR INTERFACES' (0f's P7; HTML's Location,
 * History and Navigator interfaces): the Modern Web table's row, after the
 * history row, reshaping what the classic install made so that the
 * surface without the switch cannot move. The classic install made each
 * object over an empty prototype level of its own, so its chain has the
 * same levels either way; the row makes each level its interface's
 * prototype object. History's members and Navigator's go to it, leaving
 * the objects none of their own; Location's stay on the location
 * ([LegacyUnforgeable]), made unconfigurable, with its own valueOf and
 * Symbol.toPrimitive (HTML's "Location object setup"), and its prototype
 * holds no member. Each interface object is an Illegal constructor. The
 * row also makes what three of Navigator's members answer: `languages`,
 * and the two lists `plugins` and `mimeTypes` with their interfaces,
 * PluginArray and MimeTypeArray, and the interfaces of what the lists can
 * hold, Plugin and MimeType (chrome.c). */

/* WebIDL's names for a member's functions: an operation's its own, an
 * attribute's accessors "get href" and "set href" (WebIDL's operations and
 * attributes). d_method and d_accessor name what they make, so this names
 * what was made some other way, and names the rest again the same; a
 * symbol-keyed property keeps what it has. */
static int name_accessors(JSContext *ctx, JSAtom atom, const JSPropertyDescriptor *desc)
{
    if (!(desc->flags & JS_PROP_GETSET) && !JS_IsFunction(ctx, desc->value)) return 0;
    JSValue key = JS_AtomToValue(ctx, atom);
    if (JS_IsException(key)) return -1;
    bool text = JS_IsString(key);
    JS_FreeValue(ctx, key);
    if (!text) return 0;
    const char *name = JS_AtomToCString(ctx, atom);
    if (name == NULL) return -1;
    int result = 0;
    bool operation = !(desc->flags & JS_PROP_GETSET);
    JSValueConst functions[2] = {operation ? desc->value : desc->getter, operation ? JS_UNDEFINED : desc->setter};
    for (int i = 0; result == 0 && i < 2; i++) {
        if (!JS_IsFunction(ctx, functions[i])) continue;
        char spelled[96];
        os64_snprintf(spelled, sizeof(spelled), "%s%s", operation ? "" : i == 0 ? "get " : "set ", name);
        if (JS_DefinePropertyValueStr(ctx, functions[i], "name", JS_NewString(ctx, spelled), JS_PROP_CONFIGURABLE) < 0)
            result = -1;
    }
    JS_FreeCString(ctx, name);
    return result;
}

int d_idl_members(JSContext *ctx, JSValueConst prototype)
{
    JSPropertyEnum *names;
    uint32_t count;
    if (JS_GetOwnPropertyNames(ctx, &names, &count, prototype, JS_GPN_STRING_MASK) < 0) return -1;
    JSAtom constructor = JS_NewAtom(ctx, "constructor");
    int result = constructor == JS_ATOM_NULL ? -1 : 0;
    for (uint32_t i = 0; result == 0 && i < count; i++) {
        if (names[i].atom == constructor) continue;
        JSPropertyDescriptor desc;
        int has = JS_GetOwnProperty(ctx, &desc, prototype, names[i].atom);
        if (has <= 0) {
            result = has;
            continue;
        }
        bool accessor = (desc.flags & JS_PROP_GETSET) != 0;
        if (name_accessors(ctx, names[i].atom, &desc) < 0 ||
            (!accessor && JS_IsFunction(ctx, desc.value) &&
             JS_DefineProperty(ctx, prototype, names[i].atom, desc.value, JS_UNDEFINED, JS_UNDEFINED,
                               JS_PROP_HAS_ENUMERABLE | JS_PROP_ENUMERABLE) < 0))
            result = -1;
        JS_FreeValue(ctx, desc.value);
        JS_FreeValue(ctx, desc.getter);
        JS_FreeValue(ctx, desc.setter);
    }
    if (constructor != JS_ATOM_NULL) JS_FreeAtom(ctx, constructor);
    JS_FreePropertyEnum(ctx, names, count);
    return result;
}

/* Every own property of `object` moved to `prototype`, as it was but that
 * an operation is enumerable and an attribute's functions are named, as
 * WebIDL makes an interface's members (its operations and attributes). */
static int move_members(JSContext *ctx, JSValueConst object, JSValueConst prototype)
{
    JSPropertyEnum *names;
    uint32_t count;
    if (JS_GetOwnPropertyNames(ctx, &names, &count, object, JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK) < 0)
        return -1;
    int result = 0;
    for (uint32_t i = 0; result == 0 && i < count; i++) {
        JSPropertyDescriptor desc;
        int has = JS_GetOwnProperty(ctx, &desc, object, names[i].atom);
        if (has <= 0) {
            result = has;
            continue;
        }
        int flags = (desc.flags & (JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE)) | JS_PROP_ENUMERABLE |
            JS_PROP_HAS_CONFIGURABLE | JS_PROP_HAS_ENUMERABLE |
            ((desc.flags & JS_PROP_GETSET) ? JS_PROP_HAS_GET | JS_PROP_HAS_SET : JS_PROP_HAS_VALUE | JS_PROP_HAS_WRITABLE);
        if (name_accessors(ctx, names[i].atom, &desc) < 0 ||
            JS_DefineProperty(ctx, prototype, names[i].atom, desc.value, desc.getter, desc.setter, flags) < 0 ||
            JS_DeleteProperty(ctx, object, names[i].atom, 0) < 0)
            result = -1;
        JS_FreeValue(ctx, desc.value);
        JS_FreeValue(ctx, desc.getter);
        JS_FreeValue(ctx, desc.setter);
    }
    JS_FreePropertyEnum(ctx, names, count);
    return result;
}

/* [LegacyUnforgeable]: each own property of `object` unconfigurable, a
 * method unwritable too and enumerable, a member's functions named
 * (WebIDL's operations and attributes). */
static int unforgeable(JSContext *ctx, JSValueConst object)
{
    JSPropertyEnum *names;
    uint32_t count;
    if (JS_GetOwnPropertyNames(ctx, &names, &count, object, JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK) < 0)
        return -1;
    int result = 0;
    for (uint32_t i = 0; result == 0 && i < count; i++) {
        JSPropertyDescriptor desc;
        int has = JS_GetOwnProperty(ctx, &desc, object, names[i].atom);
        if (has <= 0) {
            result = has;
            continue;
        }
        /* valueOf and Symbol.toPrimitive, defined unconfigurable already,
         * are no members: they stay unenumerable, and valueOf, which is
         * Object.prototype's own function, is not renamed. */
        bool member = (desc.flags & JS_PROP_CONFIGURABLE) != 0;
        int flags = JS_PROP_HAS_CONFIGURABLE |
            ((desc.flags & JS_PROP_GETSET) ? 0 : JS_PROP_HAS_WRITABLE |
             (member ? JS_PROP_HAS_ENUMERABLE | JS_PROP_ENUMERABLE : 0));
        if ((member && name_accessors(ctx, names[i].atom, &desc) < 0) ||
            JS_DefineProperty(ctx, object, names[i].atom, JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED, flags) < 0)
            result = -1;
        JS_FreeValue(ctx, desc.value);
        JS_FreeValue(ctx, desc.getter);
        JS_FreeValue(ctx, desc.setter);
    }
    JS_FreePropertyEnum(ctx, names, count);
    return result;
}

/* The interface `name` over a new prototype, defined on window. */
static int interface_over(JSContext *ctx, JSValueConst global, const char *name, JSValue prototype)
{
    JSValue interface = d_interface_new(ctx, name, 0, NULL, prototype, JS_UNDEFINED);
    JS_FreeValue(ctx, prototype);
    if (JS_IsException(interface)) return -1;
    return JS_DefinePropertyValueStr(ctx, global, name, interface, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
}

enum { L_LENGTH, L_ITEM, L_NAMED_ITEM, L_REFRESH };
/* Which of the two lists a member is, beside its kind. */
#define L_PLUGINS 0x100

/* PluginArray and MimeTypeArray (HTML § 8.9.1.6): navigator.plugins and
 * navigator.mimeTypes. HTML fills them with its five PDF viewer entries
 * when the browser has one, which yonder claims under the Chrome agent
 * alone (chrome.c): then they hold those, and otherwise they are empty,
 * length 0 and item() and namedItem() null once their argument is
 * converted. refresh() does nothing. */
static JSValue pdf_list(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                          JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    bool plugins = (magic & L_PLUGINS) != 0;
    magic &= ~L_PLUGINS;
    /* The list it is called on answers, with its own window's entries. */
    dom = d_receiver_binding(dom, ctx, self, plugins ? D_RECEIVER_PLUGINS : D_RECEIVER_MIME_TYPES);
    if (dom == NULL) return JS_EXCEPTION;
    if (magic == L_LENGTH) return JS_NewUint32(ctx, d_pdf_list_length(dom, plugins));
    if (magic == L_REFRESH) return JS_UNDEFINED;
    if (argc < 1) return JS_ThrowTypeError(ctx, "Missing argument");
    if (magic == L_ITEM) {
        uint32_t index;
        if (JS_ToUint32(ctx, &index, argv[0]) < 0) return JS_EXCEPTION;
        return d_pdf_list_item(dom, ctx, plugins, index);
    }
    const char *name = JS_ToCString(ctx, argv[0]);
    if (name == NULL) return JS_EXCEPTION;
    JSValue found = d_pdf_list_named(dom, ctx, plugins, name);
    JS_FreeCString(ctx, name);
    return found;
}

/* One of the two lists and its interface: the members made on the list and
 * moved to its prototype, as the navigator's are, so each is named and
 * placed as WebIDL places it; iterable as an indexed list is. */
static int pdf_list_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global, const char *name, bool plugins,
                            DValue **out)
{
    JSValue prototype = JS_NewObject(ctx);
    if (JS_IsException(prototype)) return -1;
    *out = d_retain(dom, ctx, JS_NewObjectProto(ctx, prototype));
    int flag = plugins ? L_PLUGINS : 0;
    JSValueConst list = *out != NULL ? (*out)->value : JS_UNDEFINED;
    int result = *out == NULL ||
        d_accessor(dom, ctx, list, "length", pdf_list, L_LENGTH | flag, false) < 0 ||
        d_method(dom, ctx, list, "item", pdf_list, 1, L_ITEM | flag) < 0 ||
        d_method(dom, ctx, list, "namedItem", pdf_list, 1, L_NAMED_ITEM | flag) < 0 ||
        (plugins && d_method(dom, ctx, list, "refresh", pdf_list, 0, L_REFRESH | flag) < 0) ||
        move_members(ctx, list, prototype) < 0 || d_iterable(ctx, prototype, false) < 0 ? -1 : 0;
    if (result == 0) result = interface_over(ctx, global, name, JS_DupValue(ctx, prototype));
    JS_FreeValue(ctx, prototype);
    return result;
}

/* navigator.languages: the locale (OS64_JS_LOCALE) and then its language
 * alone, the two tags every agent's Accept-Language sends (yonder's
 * agent.c), as other browsers derive both from one list; a frozen array,
 * the same one every read, since the person's languages never change
 * here. */
int d_languages_install(os64_dom_t *dom, JSContext *ctx)
{
    JSValue array = JS_NewArray(ctx);
    if (JS_IsException(array)) return -1;
    const char *dash = os64_strchr(OS64_JS_LOCALE, '-');
    JSAtom length = JS_NewAtom(ctx, "length");
    int result = length == JS_ATOM_NULL ||
        JS_DefinePropertyValueUint32(ctx, array, 0, JS_NewString(ctx, OS64_JS_LOCALE), JS_PROP_ENUMERABLE) < 0 ||
        (dash != NULL &&
         JS_DefinePropertyValueUint32(ctx, array, 1, JS_NewStringLen(ctx, OS64_JS_LOCALE, (size_t)(dash - OS64_JS_LOCALE)),
                                      JS_PROP_ENUMERABLE) < 0) ||
        JS_DefineProperty(ctx, array, length, JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED, JS_PROP_HAS_WRITABLE) < 0 ||
        JS_PreventExtensions(ctx, array) < 0 ? -1 : 0;
    if (length != JS_ATOM_NULL) JS_FreeAtom(ctx, length);
    if (result < 0) {
        JS_FreeValue(ctx, array);
        return -1;
    }
    dom->languages = d_retain(dom, ctx, array);
    return dom->languages != NULL ? 0 : -1;
}

int d_window_objects_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    JSValueConst location = dom->location->value, history = dom->history->value,
                 navigator = dom->navigator->value;
    /* The location's own valueOf, Object.prototype's, taken before any
     * page ran, and its Symbol.toPrimitive, undefined. */
    JSValue object = JS_GetPropertyStr(ctx, global, "Object");
    JSValue object_prototype = JS_IsException(object) ? JS_EXCEPTION : JS_GetPropertyStr(ctx, object, "prototype");
    JS_FreeValue(ctx, object);
    if (JS_IsException(object_prototype)) return -1;
    JSValue value_of = JS_GetPropertyStr(ctx, object_prototype, "valueOf");
    JS_FreeValue(ctx, object_prototype);
    if (JS_IsException(value_of)) return -1;
    if (JS_DefinePropertyValueStr(ctx, location, "valueOf", value_of, 0) < 0) return -1;
    JSAtom primitive = JS_NewAtom(ctx, "toPrimitive");
    JSValue symbol = JS_GetPropertyStr(ctx, global, "Symbol");
    JSValue key = JS_IsException(symbol) ? JS_EXCEPTION : JS_GetProperty(ctx, symbol, primitive);
    JS_FreeValue(ctx, symbol);
    JS_FreeAtom(ctx, primitive);
    if (JS_IsException(key)) return -1;
    JSAtom key_atom = JS_ValueToAtom(ctx, key);
    JS_FreeValue(ctx, key);
    if (key_atom == JS_ATOM_NULL) return -1;
    int defined = JS_DefinePropertyValue(ctx, location, key_atom, JS_UNDEFINED, 0);
    JS_FreeAtom(ctx, key_atom);
    if (defined < 0 || unforgeable(ctx, location) < 0) return -1;
    /* Each object's own prototype level, which the classic install made
     * empty, becomes its interface's prototype object. */
    static const char *const kNames[3] = {"Location", "History", "Navigator"};
    JSValueConst objects[3] = {location, history, navigator};
    int result = 0;
    for (int i = 0; result == 0 && i < 3; i++) {
        JSValue prototype = JS_GetPrototype(ctx, objects[i]);
        if (JS_IsException(prototype) ||
            (i > 0 && move_members(ctx, objects[i], prototype) < 0) ||
            interface_over(ctx, global, kNames[i], JS_DupValue(ctx, prototype)) < 0)
            result = -1;
        JS_FreeValue(ctx, prototype);
    }
    if (result == 0 && (d_languages_install(dom, ctx) < 0 ||
                        pdf_list_install(dom, ctx, global, "PluginArray", true, &dom->plugins) < 0 ||
                        pdf_list_install(dom, ctx, global, "MimeTypeArray", false, &dom->mime_types) < 0 ||
                        d_chrome_install(dom, ctx, global) < 0))
        result = -1;
    return result;
}

/* NAVIGATOR.USERACTIVATION (HTML § 6.4.3, the UserActivation interface):
 * one object a window, [SameObject], whose two getters ask the host's
 * provider at every read, since the answer moves with time and with other
 * windows' input. The getters answer for the window the object belongs
 * to, and navigator's for the window of the navigator it is called on,
 * whichever window's prototype a page took them from (internal.h § THE
 * RECEIVER'S BINDING). A window that has departed (a removed frame's, a page that has
 * left) answers false and false, as Chrome 159's kept object does (kit
 * frames-f3/click CLICK3_STATE.md, U14): its departure detached the
 * provider, and a binding that no longer delivers is not asked. So does a
 * window with no provider, or one whose provider declines to answer. A
 * worker has the interface object and no navigator member (U1). */
static JSClassID activation_slot;

static JSValue activation_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                                 JSValue *data)
{
    (void)argc, (void)argv;
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    dom = d_receiver_binding(dom, ctx, self, D_RECEIVER_USER_ACTIVATION);
    if (dom == NULL) return JS_EXCEPTION;
    bool active = false, been = false;
    if (dom->user_activation.state != NULL && d_provider_enter(dom)) {
        if (!dom->user_activation.state(dom->user_activation.opaque, &active, &been)) active = been = false;
        d_provider_leave(dom);
    }
    return JS_NewBool(ctx, magic == 1 ? active : been);
}

static JSValue navigator_activation(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                                    JSValue *data)
{
    (void)argc, (void)argv, (void)magic;
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    dom = d_receiver_binding(dom, ctx, self, D_RECEIVER_NAVIGATOR);
    if (dom == NULL) return JS_EXCEPTION;
    return dom->user_activation_object != NULL ? JS_DupValue(ctx, dom->user_activation_object->value)
                                               : JS_UNDEFINED;
}

int d_user_activation_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    static const JSClassDef kClass = {.class_name = "UserActivation"};
    JSClassID id = os64_js_class_id(&activation_slot);
    JSValue prototype;
    if (d_interface_class(dom, ctx, global, id, &kClass, &prototype) < 0 ||
        d_accessor(dom, ctx, prototype, "hasBeenActive", activation_member, 0, false) < 0 ||
        d_accessor(dom, ctx, prototype, "isActive", activation_member, 1, false) < 0)
        return -1;
    if (d_is_worker(dom) || dom->navigator == NULL) return 0;
    dom->user_activation_object = d_retain(dom, ctx, JS_NewObjectClass(ctx, (int)id));
    if (dom->user_activation_object == NULL) return -1;
    /* A member of Navigator.prototype, which the window objects' row made
     * navigator's own prototype level. */
    JSValue navigator_prototype = JS_GetPrototype(ctx, dom->navigator->value);
    if (JS_IsException(navigator_prototype)) return -1;
    int done = d_accessor(dom, ctx, navigator_prototype, "userActivation", navigator_activation, 0, false);
    JS_FreeValue(ctx, navigator_prototype);
    return done;
}

void os64_dom_set_user_activation(os64_dom_t *dom, const os64_dom_user_activation_t *provider)
{
    if (dom == NULL || dom->closed || dom->departure_finishing || dom->departure_finished) return;
    if (provider != NULL)
        dom->user_activation = *provider;
    else
        os64_memset(&dom->user_activation, 0, sizeof(dom->user_activation));
}

/* SCRIPT ELEMENTS. */

static bool ascii_space(unsigned char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\f' || c == '\r';
}

static bool javascript_type(const char *value, size_t length, bool from_language)
{
    /* MIME Sniffing's JavaScript essence strings. language supplies a
     * virtual text/ prefix, so matching it needs no temporary allocation. */
    static const char *const essences[] = {
        "application/ecmascript", "application/javascript",
        "application/x-ecmascript", "application/x-javascript",
        "text/ecmascript", "text/javascript", "text/javascript1.0",
        "text/javascript1.1", "text/javascript1.2", "text/javascript1.3",
        "text/javascript1.4", "text/javascript1.5", "text/jscript",
        "text/livescript", "text/x-ecmascript", "text/x-javascript"
    };
    for (size_t i = 0; i < sizeof(essences) / sizeof(essences[0]); i++) {
        const char *essence = essences[i];
        if (from_language) {
            if (os64_memcmp(essence, "text/", 5) != 0) continue;
            essence += 5;
        }
        if (os64_strlen(essence) != length) continue;
        size_t j = 0;
        for (; j < length; j++) {
            unsigned char c = (unsigned char)value[j];
            if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
            if (c != (unsigned char)essence[j]) break;
        }
        if (j == length) return true;
    }
    return false;
}

/* Whether `length` bytes of `value` are `word` (lowercase letters) in any
 * ASCII case. */
static bool type_named(const char *value, size_t length, const char *word)
{
    if (length != os64_strlen(word)) return false;
    for (size_t i = 0; i < length; i++)
        if ((value[i] | 0x20) != word[i]) return false;
    return true;
}

os64_dom_script_kind_t os64_dom_script_kind(const os64_html_node_t *node)
{
    if (!html_element(node, OS64_HTML_TAG_SCRIPT)) return OS64_DOM_SCRIPT_NONE;
    const os64_html_attr_t *type = os64_html_attr_ns(node, NULL, "type");
    const os64_html_attr_t *language = type == NULL ? os64_html_attr_ns(node, NULL, "language") : NULL;
    const char *value = type != NULL ? type->value : language != NULL ? language->value : NULL;
    if (value == NULL || value[0] == '\0') return OS64_DOM_SCRIPT_CLASSIC;
    size_t length = os64_strlen(value);
    /* `module` and `importmap` are a type as written, in any case: HTML
     * trims a type only to ask whether it is JavaScript's (whatwg/html
     * #13012), so `type=" module "` runs nothing. Only a present type is
     * trimmed. Empty attributes default before trimming, so whitespace-only
     * type and padded language do not default. */
    if (type != NULL) {
        if (type_named(value, length, "module")) return OS64_DOM_SCRIPT_MODULE;
        if (type_named(value, length, "importmap")) return OS64_DOM_SCRIPT_IMPORTMAP;
        while (length != 0 && ascii_space((unsigned char)*value)) { value++; length--; }
        while (length != 0 && ascii_space((unsigned char)value[length - 1])) length--;
    }
    return javascript_type(value, length, type == NULL) ? OS64_DOM_SCRIPT_CLASSIC : OS64_DOM_SCRIPT_NONE;
}

bool os64_dom_javascript_mime(const char *value, size_t length)
{
    if (value == NULL) return false;
    size_t essence = 0;
    while (essence < length && value[essence] != ';') essence++;
    while (essence != 0 && ascii_space((unsigned char)value[essence - 1])) essence--;
    size_t start = 0;
    while (start < essence && ascii_space((unsigned char)value[start])) start++;
    return javascript_type(value + start, essence - start, false);
}

static bool script_marked(const os64_html_node_t *node)
{
    return (node->binding & D_BINDING_STARTED) != 0;
}

/* ALREADY STARTED belongs to node identity: a bit on the node
 * (D_BINDING_STARTED), so it survives adoption and goes with the node. */
int d_script_mark(os64_dom_t *dom, const os64_html_node_t *node)
{
    if (script_marked(node)) return 0;
    if (dom != NULL) d_script_text_started(dom, node);
    os64_html_set_binding(node, (uint8_t)(node->binding | D_BINDING_STARTED));
    return 1;
}

static bool script_empty(const os64_html_node_t *script, bool src);
int os64_dom_script_start(os64_dom_t *dom, const os64_html_node_t *node)
{
    if (node == NULL) return -1;
    if (dom == NULL) return html_element(node, OS64_HTML_TAG_SCRIPT) ? d_script_mark(NULL, node) : -1;
    bool owned = os64_html_owns_node(dom->document, node);
    /* A script element a parser of this document stopped at after a script
     * moved it into another document of the group. HTML's prepare steps
     * mark it started once it has a `src` or text, is connected and is of a
     * script type, and then end at "the parser document is not the
     * element's node document", before they ask whether scripting is on,
     * so no sandbox refuses it. One that fails those tests is left
     * unmarked, as prepare leaves it (script_empty's rule), and answers -1. */
    if (html_element(node, OS64_HTML_TAG_SCRIPT) && os64_html_node_document(node) != dom->document->document &&
        (owned || (dom->cluster != NULL && d_owner(dom, node) != NULL))) {
        if (os64_dom_script_kind(node) == OS64_DOM_SCRIPT_NONE || !d_connected(node) ||
            script_empty(node, os64_html_attr_ns(node, NULL, "src") != NULL))
            return -1;
        (void)d_script_mark(dom, node);
        return 0;
    }
    if (!owned) return -1;
    int marked = d_script_mark(dom, node);
    if (marked != 1 || !d_sandboxed(dom, WAY_SANDBOX_SCRIPTS)) return marked;
    d_sandbox_refused(dom, WAY_SANDBOX_SCRIPTS, "a script (the sandbox has no allow-scripts)");
    return 0;
}

/* Preorder over `root`'s subtree and, as `walk` says, what hangs off it.
 * WALK_CONNECTS: every shadow root, a script in one being one a verb
 * connects with its host. WALK_CLONES: what a deep clone copies, clonable
 * shadow roots and templates' contents, so it walks an original and its
 * clone in step. WALK_ALL: every node a parse made. A fragment it enters
 * comes before its owner's children, and the walk climbs back out of one
 * through its owner. */
typedef enum { WALK_CONNECTS, WALK_CLONES, WALK_ALL } DWalk;
static const os64_html_node_t *subtree_next(const os64_html_node_t *root, const os64_html_node_t *at, DWalk walk)
{
    if (at->shadow_root != NULL && (walk != WALK_CLONES || (at->shadow_root->shadow & OS64_HTML_SHADOW_CLONABLE)))
        return at->shadow_root;
    if (walk != WALK_CONNECTS && at->template_contents != NULL) return at->template_contents;
    if (at->first_child != NULL) return at->first_child;
    while (at != root) {
        if (at->next != NULL) return at->next;
        const os64_html_node_t *owner = os64_html_shadow_host(at);
        if (owner == NULL && walk != WALK_CONNECTS) owner = os64_html_template_host(at);
        if (owner != NULL && owner->first_child != NULL) return owner->first_child;
        at = owner != NULL ? owner : at->parent;
    }
    return NULL;
}

const os64_html_node_t *d_clone_walk_next(const os64_html_node_t *root, const os64_html_node_t *at)
{
    return subtree_next(root, at, WALK_CLONES);
}

const os64_html_node_t *d_made_walk_next(const os64_html_node_t *root, const os64_html_node_t *at)
{
    return subtree_next(root, at, WALK_ALL);
}

int d_script_mark_tree(os64_dom_t *dom, const os64_html_node_t *root, bool templates)
{
    for (const os64_html_node_t *at = root; at != NULL; at = subtree_next(root, at, templates ? WALK_ALL : WALK_CONNECTS))
        if (html_element(at, OS64_HTML_TAG_SCRIPT) && (templates || (at->binding & OS64_HTML_BINDING_CUT) == 0) &&
            d_script_mark(dom, at) < 0)
            return -1;
    return 0;
}

/* HTML's cloning steps copy ALREADY STARTED. clone copies a subtree's shape
 * exactly, so the two are walked in step. */
int d_script_copy_marks(os64_dom_t *dom, const os64_html_node_t *from, const os64_html_node_t *to)
{
    const os64_html_node_t *a = from, *b = to;
    while (a != NULL && b != NULL) {
        if (html_element(a, OS64_HTML_TAG_SCRIPT) && script_marked(a) && d_script_mark(dom, b) < 0)
            return -1;
        const os64_html_node_t *next_a = subtree_next(from, a, WALK_CLONES);
        const os64_html_node_t *next_b = subtree_next(to, b, WALK_CLONES);
        if ((next_a == NULL) != (next_b == NULL)) break;
        a = next_a;
        b = next_b;
    }
    return 0;
}

/* What a verb is about to move that may act once connected, in
 * shadow-including tree order: a fragment's children, or the node's own
 * subtree, a host's shadow tree included. With `scripts`, the scripts of a
 * kind that runs (classic, module, import map), and of every kind where
 * `dom`'s document asks about a script's text (TRUSTED_TYPES.md § 5.10),
 * which is judged before its kind is; with `iframes`, the HTML
 * iframes, for their birth load (d_connected_run). Answers how many there
 * are; at most cap are stored. Whether a script has started, or an iframe
 * is owed its load, is asked once it is connected. */
size_t d_connect_collect(const os64_dom_t *dom, const os64_html_node_t *node, bool scripts, bool iframes,
                         const os64_html_node_t **out, size_t cap)
{
    size_t count = 0;
    bool every = scripts && d_trusted_asks(dom);
    const os64_html_node_t *first = node->kind == OS64_HTML_FRAGMENT ? node->first_child : node;
    for (const os64_html_node_t *top = first; top != NULL;
         top = node->kind == OS64_HTML_FRAGMENT ? top->next : NULL)
        for (const os64_html_node_t *at = top; at != NULL; at = subtree_next(top, at, WALK_CONNECTS))
            if ((every ? html_element(at, OS64_HTML_TAG_SCRIPT)
                       : scripts && os64_dom_script_kind(at) != OS64_DOM_SCRIPT_NONE) ||
                (iframes && d_birth_iframe(at))) {
                if (count < cap) out[count] = at;
                count++;
            }
    return count;
}

/* HTML's "prepare the script element" returns at its step 5, before the
 * mark, for a script with no `src` whose text is empty, whatever its kind:
 * it waits unmarked, and runs if it is filled (d_script_filled) or is
 * connected again with text. */
static bool script_empty(const os64_html_node_t *script, bool src)
{
    if (src) return false;
    for (const os64_html_node_t *n = script->first_child; n != NULL; n = n->next)
        if (n->kind == OS64_HTML_TEXT && n->text_len != 0) return false;
    return true;
}

static bool script_runs(const os64_html_node_t *script)
{
    return os64_dom_script_kind(script) != OS64_DOM_SCRIPT_NONE &&
        !script_empty(script, os64_html_attr_ns(script, NULL, "src") != NULL);
}

bool os64_dom_script_parsed(const os64_html_node_t *node)
{
    if (!html_element(node, OS64_HTML_TAG_SCRIPT)) return false;
    os64_html_script_taken(node);
    if (os64_html_attr_ns(node, NULL, "async") == NULL)
        os64_html_set_binding(node, (uint8_t)(node->binding | D_BINDING_FORCE_ASYNC));
    return script_runs(node);
}

bool os64_dom_script_written(const os64_html_node_t *node)
{
    if (script_runs(node) && d_connected(node)) return true;
    (void)os64_dom_script_parsed(node);
    return false;
}

/* A script its parser has not handed over: it is still being read, its
 * parse ended inside it (OS64_HTML_BINDING_CUT), or the parse is stopped at
 * it and the host has not begun to prepare it (os64_dom_script_parsed),
 * which is when the callbacks of the checkpoint before that run. HTML has
 * nothing but the parser prepare such a script, so being moved, filled or
 * given a `src` runs nothing. */
static bool script_held(const os64_html_node_t *script)
{
    return (script->binding & OS64_HTML_BINDING_CUT) != 0 || os64_html_text_unfinished(script) ||
        os64_html_script_stopped(script);
}

bool d_script_waiting(const os64_html_node_t *node)
{
    return html_element(node, OS64_HTML_TAG_SCRIPT) && !script_marked(node) && d_connected(node) && !script_held(node);
}

int d_script_filled(os64_dom_t *dom, const os64_html_node_t *node)
{
    dom = d_owner(dom, node);
    if (dom == NULL || dom->options.script_connected == NULL || !d_script_waiting(node)) return 0;
    os64_html_hold(dom->document, node);
    int result = d_script_connected(dom, &node, 1);
    os64_html_release(dom->document, node);
    return result;
}

static const char kNoTurn[] = "an inline script a verb connected was to run with no turn open";

typedef struct {
    const char *source, *name;
    size_t length;
} InsideRun;

static JSValue inside_body(JSContext *ctx, void *opaque)
{
    const InsideRun *call = opaque;
    return JS_Eval(ctx, call->source, call->length, call->name, JS_EVAL_TYPE_GLOBAL);
}

static bool inside_sticky(os64_js_status_t status)
{
    return status == OS64_JS_LIMIT || status == OS64_JS_CANCELLED || status == OS64_JS_HOST_FAILURE ||
        status == OS64_JS_FAILED_RUNTIME;
}

/* The host is told how the run ended while the binding still delivers; a
 * binding that stopped delivering tells it nothing, and the host closes
 * what it opened for the run when it ends the document. */
static void inside_told(os64_dom_t *owner, const os64_html_node_t *script, os64_js_status_t status,
                        const char *message)
{
    if (owner->options.script_ran == NULL || !d_provider_enter(owner)) return;
    os64_dom_script_ran_t ran = {status, message};
    owner->options.script_ran(owner->options.host_opaque, script, &ran);
    d_provider_leave(owner);
}

/* THE INNER RUN (docs/design/pending/SCRIPT_INSIDE.md): a classic script
 * with no `src` the host answered RUN for, run now, inside the verb that
 * connected it, as HTML's "prepare the script element" runs one "immediately".
 * It is evaluated in the realm of the document it was connected to (with
 * the cluster's settings, ENTRY is that realm), under the page's script
 * name, inside the turn already open: no task, no microtask checkpoint and
 * no deadline of its own, so the outer script's budget bounds it and its
 * jobs wait for the outer's checkpoint. document.currentScript is the
 * script while it runs and what it was before afterwards. What it throws
 * is the window's error event at once (d_report_named, while currentScript
 * is still the script); a sticky failure is left pending, uncatchable, so
 * the verb throws it and the outer script ends with it, and answers -1.
 * The binding's own state is set back whatever happened to the document:
 * no call into the host or the page is made for that, and the binding is
 * not freed while a call is open (os64_dom_depart_finish asks quiescence).
 * The host hears of the end only while the binding still delivers.
 * `prepared` is the text a default policy answered for the script, or NULL
 * for its own. */
static int run_inside(os64_dom_t *owner, const os64_html_node_t *script, const DScriptPrepared *prepared)
{
    if (!os64_js_turn_open(owner->runtime)) {
        if (owner->options.broken != NULL && d_provider_enter(owner)) {
            owner->options.broken(owner->options.host_opaque, kNoTurn);
            d_provider_leave(owner);
        }
        inside_told(owner, script, OS64_JS_BUSY, "no turn was open to run it");
        return 0;
    }
    JSContext *ctx = os64_js_query_realm_context(&owner->query, owner->realm);
    if (ctx == NULL) {
        inside_told(owner, script, OS64_JS_REALM_RETIRED, "its document's realm is unavailable");
        return 0;
    }
    /* JS_Eval reads text that ends in a NUL, which a text node's does not:
     * the children are copied into one block. The copy is not charged to
     * the binding: it lives for this run alone, the text it copies is the
     * document's and counted there, and the host bounded its length before
     * it answered RUN, so a script as long as the host runs is not refused
     * for the binding's own budget. */
    const os64_html_node_t *own = prepared == NULL ? script->first_child : NULL;
    size_t length = prepared != NULL ? prepared->length : 0;
    for (const os64_html_node_t *n = own; n != NULL; n = n->next)
        if (n->kind == OS64_HTML_TEXT) {
            if (n->text_len > SIZE_MAX - 1 - length) length = SIZE_MAX - 1;
            else length += n->text_len;
        }
    char *source = length < SIZE_MAX - 1 ? os64_malloc(length + 1) : NULL;
    if (source == NULL) {
        inside_told(owner, script, OS64_JS_ADMISSION_REFUSED, "no memory for its text");
        return 0;
    }
    if (prepared != NULL) os64_memcpy(source, prepared->text, length);
    size_t at = 0;
    for (const os64_html_node_t *n = own; n != NULL; n = n->next)
        if (n->kind == OS64_HTML_TEXT) {
            os64_memcpy(source + at, n->text, n->text_len);
            at += n->text_len;
        }
    source[length] = '\0';
    char name[32];
    uint32_t number = d_script_inline(owner, script, name, sizeof(name));

    DScripts before = d_script_enter(owner, number);
    owner->running_script = number;
    const os64_html_node_t *previous = owner->current_script;
    if (previous != NULL) os64_html_hold(owner->document, previous);
    os64_dom_set_current_script(owner, script);

    InsideRun call = {source, name, length};
    JSValue value = JS_UNDEFINED;
    os64_js_status_t status = OS64_JS_OK;
    const char *message = "";
    char text[OS64_JS_MESSAGE_CAP + 1];
    int result = 0;
    if (d_settings(owner, handler)) {
        os64_js_outcome_t out;
        status = os64_js_realm_with_settings(owner->realm, NULL, OS64_JS_ABI_ID, inside_body, &call, &value, &out);
        if (status != OS64_JS_OK && status != OS64_JS_EXCEPTION && inside_sticky(status)) {
            if (!JS_IsException(value)) {
                JS_FreeValue(ctx, value);
                value = JS_ThrowInternalError(ctx, "the script was stopped");
            }
            JS_SetUncatchableException(ctx, true);
        } else if (status != OS64_JS_OK && status != OS64_JS_EXCEPTION) {
            /* Refused before it ran (a realm retired or failed): nothing
             * ran and nothing is pending. */
            message = "its realm refused to run it";
        }
    } else {
        value = inside_body(ctx, &call);
    }
    os64_free(source);
    if (JS_IsException(value)) {
        if (inside_sticky(status) || !d_exception_catchable(ctx)) {
            /* Left pending as the engine made it, so nothing can catch it. */
            if (!inside_sticky(status)) status = os64_js_query_budget(&owner->query);
            if (!inside_sticky(status)) status = OS64_JS_FAILED_RUNTIME;
            message = "the script was stopped";
            result = -1;
        } else {
            JSValue error = JS_GetException(ctx);
            d_error_text(owner, ctx, error, text, sizeof(text));
            status = OS64_JS_EXCEPTION;
            message = text;
            d_report_named(owner, ctx, error, number, "inline script");
            JS_FreeValue(ctx, error);
        }
    } else {
        JS_FreeValue(ctx, value);
    }

    if (previous != NULL && !os64_html_owns_node(owner->document, previous))
        os64_dom_set_current_script(owner, NULL);
    else
        os64_dom_set_current_script(owner, previous);
    if (previous != NULL) os64_html_release(owner->document, previous);
    d_script_leave(owner, &before, false);
    inside_told(owner, script, status, message);
    return result;
}

const char *os64_dom_script_text(const os64_dom_t *dom, const os64_html_node_t *script, size_t *length)
{
    const DScriptPrepared *prepared = dom != NULL ? dom->script_prepared : NULL;
    if (prepared == NULL || prepared->script != script || prepared->text == NULL) return NULL;
    *length = prepared->length;
    return prepared->text;
}

/* script_empty for a script whose text has been judged: the text that would
 * run, `text` when a policy answered one, is what is empty or not. */
static bool judged_empty(const os64_html_node_t *script, const char *text, size_t length)
{
    bool src = os64_html_attr_ns(script, NULL, "src") != NULL;
    return text != NULL ? !src && length == 0 : script_empty(script, src);
}

bool d_script_to_run(const os64_dom_t *dom, const os64_html_node_t *script, const char *text, size_t length)
{
    return os64_dom_script_kind(script) != OS64_DOM_SCRIPT_NONE && !judged_empty(script, text, length) &&
        !dom->closed && os64_html_node_document(script) == dom->document->document && d_connected(script);
}

/* One connected and unstarted script: judged where its document asks about
 * its text (TRUSTED_TYPES.md § 5.10), marked started, and in a window's
 * document handed to the host, and run here when the host answers RUN. A
 * refused one is left unmarked, so connecting it again asks again; but one
 * with a `src` runs what that names, whatever its text was answered.
 *
 * The check may have run a default policy, so all there is to know of the
 * script is read after it: one no longer connected, or of no script type by
 * now, is left alone, one in another document now is prepared in that one,
 * which is not asked again, and one the policy connected again, which that
 * connect marked and ran, runs again here; all as in Chrome
 * (`chrome_hand_during.txt`, `chrome_hand_moves.txt`). What was asked about
 * once runs once for each answer. */
static int script_prepare(os64_dom_t *owner, const os64_html_node_t *script)
{
    char *text;
    size_t length = 0;
    int judged = d_script_judged(owner, script, &text, &length);
    bool src = os64_html_attr_ns(script, NULL, "src") != NULL;
    if (judged < 0 || (judged == 0 && !src)) return judged;
    os64_dom_script_kind_t kind = os64_dom_script_kind(script);
    owner = d_owner(owner, script);
    bool passed = kind == OS64_DOM_SCRIPT_NONE || !d_connected(script) || judged_empty(script, text, length);
    bool windowed = !passed && d_in_window_tree(owner, script), refused = windowed && d_sandboxed(owner, WAY_SANDBOX_SCRIPTS);
    if (!windowed || refused) {
        os64_free(text);
        /* Started and never offered: HTML's "prepare the script element"
         * returns when scripting is disabled for the document. */
        if (!passed && d_script_mark(owner, script) == 1 && refused)
            d_sandbox_refused(owner, WAY_SANDBOX_SCRIPTS, "a script (the sandbox has no allow-scripts)");
        return 0;
    }
    DScriptPrepared prepared = {owner->script_prepared, script, text, length};
    owner->script_prepared = &prepared;
    os64_dom_script_answer_t answer = OS64_DOM_SCRIPT_TAKEN;
    if (owner->options.script_connected != NULL && d_provider_enter(owner)) {
        (void)d_script_mark(owner, script);
        answer = owner->options.script_connected(owner->options.host_opaque, script);
        d_provider_leave(owner);
    }
    /* The host has read the text by now: a script the run connects is
     * prepared with a text of its own. */
    owner->script_prepared = prepared.before;
    int result = 0;
    /* The borrow ends before the run: the inner script is the page's own
     * code, and storage, fetch and a script's end are refused to a binding
     * inside one. */
    if (answer == OS64_DOM_SCRIPT_RUN) {
        if (kind != OS64_DOM_SCRIPT_CLASSIC || src)
            inside_told(owner, script, OS64_JS_BAD_ARGUMENT, "only a classic script with no src runs inside a verb");
        else
            result = run_inside(owner, script, text != NULL ? &prepared : NULL);
    }
    os64_free(text);
    return result;
}

/* Connecting an unstarted executable script to an active window document
 * marks it started and notifies the host, which takes it (to fetch,
 * register or queue) or answers RUN for a classic one with no `src`, which
 * runs here, before the next script of the verb is looked at (run_inside).
 * A script run here can change the tree: each later script is asked about
 * as it stands when its turn comes, so one an earlier script took out of
 * the window's tree is not marked and does not run, and one it moved and
 * ran in its own verb is already marked. Connected to a document with no
 * window, a script's text is judged where that document asks, as in Chrome
 * (`chrome_hand_documents.txt`), and it is marked started and runs nowhere,
 * then or after it is moved into the page (HTML's "prepare the script
 * element": scripting is disabled for it). A script with no `src` and no text is neither marked
 * nor told (script_empty), nor is one its parser holds (script_held), nor
 * one of no script type, though its text is judged where the document asks
 * (script_prepare). */
int d_script_connected(os64_dom_t *dom, const os64_html_node_t *const *scripts, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        const os64_html_node_t *script = scripts[i];
        if (!html_element(script, OS64_HTML_TAG_SCRIPT) || script_marked(script) || script_held(script)) continue;
        os64_dom_t *owner = d_owner(dom, script);
        /* One with no text is asked about too, when it had one no sink took
         * away, and runs what is answered. */
        if (!d_trusted_asks(owner) && script_empty(script, os64_html_attr_ns(script, NULL, "src") != NULL)) continue;
        bool runs = os64_dom_script_kind(script) != OS64_DOM_SCRIPT_NONE;
        if (d_in_window_tree(owner, script) && d_sandboxed(owner, WAY_SANDBOX_SCRIPTS)) {
            if (runs && d_script_mark(owner, script) == 1)
                d_sandbox_refused(owner, WAY_SANDBOX_SCRIPTS, "a script (the sandbox has no allow-scripts)");
        } else if (d_connected(script) && (runs || d_trusted_asks(owner)) && script_prepare(owner, script) < 0) {
            return -1;
        }
    }
    return 0;
}


#include "location_exotic.inc"
#include "window_proxy.inc"
#include "window_open.inc"

void d_exposure_counts(const os64_dom_t *dom, DExposureCounts *out)
{
    DExposureCounts counts = {.window_identity_aliases=dom->window_identity != NULL};
    if (dom->window_proxy_state) {
        DWindowProxy *proxy = dom->window_proxy_state;
        counts.window_proxy_roots = proxy->context->proxy != NULL;
        for (DWindowDescriptor *at = proxy->cache; at; at = at->next)
            counts.window_descriptor_roots += at->parts != NULL;
    }
    if (dom->location_exotic) {
        counts.location_backing_roots = dom->location_exotic->backing != NULL;
        for (DLocationDescriptor *at = dom->location_exotic->cache; at; at = at->next)
            counts.location_descriptor_roots += at->function != NULL;
    }
    const DHandleList *handles = dom->browsing_context ? &dom->browsing_context->handles : &dom->handles;
    for (const DHandle *h = handles->first; h; h = h->next) counts.handles_listed++;
    *out = counts;
}
#include "window_index.inc"
#include "window_names.inc"

void d_window_free(os64_dom_t *dom)
{
    location_exotic_free(dom);
    window_proxy_free(dom);
    navigation_clear(dom);
    d_free(dom, dom->url);
    dom->url = NULL;
    d_free(dom, dom->base_url);
    dom->base_url = NULL;
    d_free(dom, dom->entry_state);
    dom->entry_state = NULL;
}
