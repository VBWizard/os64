#include "internal.h"

static void hold(os64_dom_t *dom, const os64_html_node_t **slot, const os64_html_node_t *node)
{
    if (*slot == node) return;
    if (node) os64_html_hold(dom->document, node);
    if (*slot) os64_html_release(dom->document, *slot);
    *slot = node;
}
static bool connected(os64_dom_t *dom, const os64_html_node_t *node)
{
    return node && d_window_document(dom, node) && d_connected(node);
}
/* :hover's record asked to stand at `node`, and :active's (HOVER.md). Each
 * is written before the first event of what moved it, so a listener for a
 * boundary, a press or a release reads the state after it, as in Chrome 159
 * (kit frames-f3/click reports/chrome-h1m2-20261225-160549). */
static void hover_to(os64_dom_t *dom, const os64_html_node_t *node)
{
    hold(dom, &dom->pointer.hover_at, node);
    d_state_chain_move(dom, dom->document, &dom->pointer.hover, node);
}
static void active_to(os64_dom_t *dom, const os64_html_node_t *node)
{
    hold(dom, &dom->pointer.active_at, node);
    d_state_chain_move(dom, dom->document, &dom->pointer.active, node);
}
void d_pointer_fixup(os64_dom_t *dom)
{
    DPointer *p = &dom->pointer;
    if (!p->state_owed) return;
    p->state_owed = false;
    d_state_chain_move(dom, dom->document, &p->hover, p->hover_at);
    d_state_chain_move(dom, dom->document, &p->active, p->active_at);
}
static void changed(os64_dom_t *dom, const os64_html_change_t *record)
{
    DPointer *p = &dom->pointer;
    // A removed previous target falls back along its old event ancestry.
    // CHILDREN supplies the old parent while the detached subtree is alive.
    // A shadow root it was removed from is no pointer's node (up, below):
    // the fallback is its host. The hit falls back the same way, so a move
    // whose hit a listener took out before its boundary walk (its
    // pointerrawupdate's) goes on at the parent, as Chrome 159's does
    // (kit frames-f3/click reports/chrome-c2r-20261225-130415, phase raw).
    if (record->kind == OS64_HTML_CHANGE_CHILDREN && record->nremoved) {
        const os64_html_node_t *parent = record->target;
        while (parent && !connected(dom, parent)) parent = os64_html_shadow_including_parent(parent);
        if (os64_html_shadow_host(parent) != NULL) parent = os64_html_shadow_host(parent);
        if (p->physical && !connected(dom, p->physical)) hold(dom, &p->physical, parent);
        if (p->effective && !connected(dom, p->effective)) {
            hold(dom, &p->effective, parent); p->over_owed = true;
        }
        if (p->legacy && !connected(dom, p->legacy)) {
            hold(dom, &p->legacy, parent); p->mouse_over_owed = true;
        }
        // The records' bits are written at the fixup: this listener may not
        // change the document. A labelled control is on a record without
        // being above its foot, so one held there may be what was removed.
        if (p->hover_at && !connected(dom, p->hover_at)) {
            hold(dom, &p->hover_at, parent); p->state_owed = true;
        }
        if (p->active_at && !connected(dom, p->active_at)) {
            hold(dom, &p->active_at, parent); p->state_owed = true;
        }
        if (p->hover.controls || p->active.controls) p->state_owed = true;
    }
    if (p->pending && !connected(dom, p->pending)) hold(dom, &p->pending, NULL);
    if (p->capture && !connected(dom, p->capture)) hold(dom, &p->capture, dom->document->document);
    for (int i = 0; i < 3; i++)
        if (p->down[i] && !connected(dom, p->down[i])) hold(dom, &p->down[i], NULL);
}
static JSValue capture_method(JSContext *ctx, JSValueConst self, int argc,
                               JSValueConst *argv, int magic, JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (!dom) return JS_EXCEPTION;
    const os64_html_node_t *node = d_node(dom, ctx, self);
    if (!node) return JS_EXCEPTION;
    if (node->kind != OS64_HTML_ELEMENT) return JS_ThrowTypeError(ctx, "Expected an Element");
    if (argc < 1) return JS_ThrowTypeError(ctx, "Pointer capture needs an ID");
    int32_t id;
    if (JS_ToInt32(ctx, &id, argv[0]) < 0) return JS_EXCEPTION;
    dom = d_owner(dom, node);
    DPointer *p = &dom->pointer;
    if (magic == 2) return JS_NewBool(ctx, d_delivery_active(dom) && id == 1 && p->available && p->pending == node);
    if (!d_delivery_active(dom)) {
        if (magic != 1) return d_error(ctx, "NotFoundError", "Unknown active pointer");
        if (p->pending == node) hold(dom, &p->pending, NULL);
        return JS_UNDEFINED;
    }
    if (id != 1 || !p->available) return d_error(ctx, "NotFoundError", "Unknown active pointer");
    if (magic == 0) {
        if (!connected(dom, node)) return d_error(ctx, "InvalidStateError", "Capture needs a connected element");
        if (p->buttons && !p->draining && !p->canceling) hold(dom, &p->pending, node);
    } else if (p->pending == node) hold(dom, &p->pending, NULL);
    return JS_UNDEFINED;
}
void d_pointer_drain(os64_dom_t *dom)
{
    DPointer *p = &dom->pointer;
    hold(dom, &p->physical, NULL); hold(dom, &p->effective, NULL); hold(dom, &p->legacy, NULL);
    hold(dom, &p->pending, NULL); hold(dom, &p->capture, NULL);
    for (int i = 0; i < 3; i++) hold(dom, &p->down[i], NULL);
    p->buttons = 0; p->available = p->cancel_owed = p->suppress = false;
    p->over_owed = p->mouse_over_owed = p->state_owed = false;
    hold(dom, &p->hover_at, NULL); hold(dom, &p->active_at, NULL);
    d_state_chain_clear(dom->document, &p->hover);
    d_state_chain_clear(dom->document, &p->active);
    d_state_chain_free(dom, dom->document, &p->hover);
    d_state_chain_free(dom, dom->document, &p->active);
}
void os64_dom_pointer_frame_press(os64_dom_t *dom, const os64_html_node_t *frame, bool down)
{
    if (!dom || dom->closed || !dom->options.modern) return;
    if (!down) active_to(dom, NULL);
    else if (d_delivery_active(dom) && frame && os64_html_owns_node(dom->document, frame) && connected(dom, frame))
        active_to(dom, frame);
}
void os64_dom_pointer_cancel(os64_dom_t *dom)
{
    if (d_delivery_active(dom) && (dom->pointer.buttons || dom->pointer.capture || dom->pointer.pending))
        dom->pointer.cancel_owed = true;
}
bool os64_dom_pointer_active(const os64_dom_t *dom)
{
    return d_delivery_active(dom) && (dom->pointer.buttons || dom->pointer.draining);
}
typedef struct {
    os64_dom_t *dom;
    JSContext *ctx;
    os64_js_outcome_t *out;
    os64_dom_event_t event;
    /* What the sample did, which decides a boundary event's button
     * (emit_button). */
    os64_dom_pointer_action_t cause;
    os64_dom_pointer_default_t action;
    void *opaque;
    bool failed;
} Packet;
static bool is_type(const char *type, const char *const *types, size_t count)
{
    for (size_t i = 0; i < count; i++)
        if (os64_streq(type, types[i])) return true;
    return false;
}
static bool boundary_type(const char *type)
{
    static const char *const kBoundary[] = {"pointerover", "pointerout", "pointerenter", "pointerleave",
                                            "mouseover", "mouseout", "mouseenter", "mouseleave"};
    return is_type(type, kBoundary, sizeof(kBoundary) / sizeof(kBoundary[0]));
}
/* The button an event of `type` reports for sample `s`, which `cause`
 * made, -1 for none (which reads it plus one, and MouseEvent's button
 * reads -1 as 0: event.c ui_member). Chrome 159's answers (kit
 * frames-f3/click, the c1 and c2 captures' button and which rows): a
 * boundary event a press or a release made reports that sample's button,
 * in both families; one any other sample made (a move, a cancel, a re-hit
 * under a still pointer) reports none in the pointer family
 * and the held button in the mouse family, the lowest of primary,
 * auxiliary and secondary, or none, as mousemove does; pointermove and
 * pointerrawupdate report the button their sample changed (a chord), else
 * none; gotpointercapture
 * none; a press, a release and what they make, the sample's own. */
static int32_t emit_button(const char *type, const os64_dom_event_t *s, os64_dom_pointer_action_t cause)
{
    int32_t held = s->buttons & 1 ? 0 : s->buttons & 4 ? 1 : s->buttons & 2 ? 2 : -1;
    if (boundary_type(type)) {
        if (cause == OS64_DOM_POINTER_DOWN || cause == OS64_DOM_POINTER_UP) return s->button;
        return type[0] == 'p' ? -1 : held;
    }
    if (os64_streq(type, "mousemove")) return held;
    if (os64_streq(type, "gotpointercapture")) return -1;
    return s->button;
}
/* A press at a disabled form control (HTML § 4.10.18.5) is no mouse press:
 * a node that is one, or has one among its ancestors as a pointer climbs
 * (up, below), hears no mousedown, mouseup, click or auxclick, as in
 * Chrome 159 (kit frames-f3/click CLICK2_STATE.md § B13, the kind-*
 * rows). A disabled fieldset is no such control: it and what it holds
 * outside a control hear every event, and a control it disables is
 * d_control_disabled's. */
static const os64_html_node_t *up(const os64_dom_t *dom, const os64_html_node_t *node);
static bool disabled_press(const os64_dom_t *dom, const os64_html_node_t *node)
{
    for (; node != NULL; node = up(dom, node))
        if (node->kind == OS64_HTML_ELEMENT && node->tag != OS64_HTML_TAG_FIELDSET && d_control_disabled(node))
            return true;
    return false;
}
bool os64_dom_pointer_press_disabled(const os64_dom_t *dom, const os64_html_node_t *node)
{
    return dom && node && !dom->closed && os64_html_owns_node(dom->document, node) && disabled_press(dom, node);
}
static bool emit(Packet *q, const char *type, const os64_html_node_t *node,
                  const os64_html_node_t *related, bool pointer, bool bubbles, bool cancelable,
                  bool native_default, bool *prevented)
{
    os64_dom_t *dom = q->dom;
    if (q->failed || !d_delivery_active(dom) || dom->navigation.kind != OS64_DOM_NAVIGATE_NONE) return false;
    if (prevented) *prevented = false;
    /* A boundary event whose target a listener took out of the document is
     * not sent (Chrome 159, CLICK2_STATE.md § B7): its path no longer
     * reaches the page. boundary()'s paths stay held, so the walk goes on
     * over nodes still alive. */
    if (node && boundary_type(type) && !connected(dom, node))
        return d_delivery_active(dom) && (!dom->pointer.cancel_owed || dom->pointer.canceling);
    /* A move whose target a listener took out during the walk before it
     * is not sent either, though the host's default still runs (Chrome
     * 159: reports/chrome-c2r-20261225-130415, phase ovr). */
    static const char *const kPress[] = {"mousedown", "mouseup", "click", "auxclick"};
    static const char *const kMove[] = {"pointermove", "mousemove"};
    bool dispatched = !(is_type(type, kPress, sizeof(kPress) / sizeof(kPress[0])) && disabled_press(dom, node)) &&
                      !(node && is_type(type, kMove, sizeof(kMove) / sizeof(kMove[0])) && !connected(dom, node));
    os64_dom_event_t e = q->event;
    e.type = type; e.kind = pointer ? OS64_DOM_EVENT_POINTER : OS64_DOM_EVENT_MOUSE;
    e.bubbles = bubbles; e.cancelable = cancelable; e.related = related;
    e.pointer_id = 1; e.pointer_type = "mouse"; e.is_primary = true;
    /* PE3 4.2.7 preserves the last sample on cancellation, including pressure.
     * pointerup instead has no pressed buttons and reports zero. */
    e.pressure = os64_streq(type, "pointercancel") ? q->dom->pointer.last.pressure : e.buttons ? 0.5 : 0;
    e.detail = !pointer && (os64_streq(type, "mousedown") || os64_streq(type, "mouseup")) ? 1 : 0;
    e.button = emit_button(type, &q->event, q->cause);
    if (os64_streq(type, "click") || os64_streq(type, "auxclick")) {
        e.is_primary = false; e.pressure = 0; e.detail = 1;
    }
    if (node) os64_html_hold(dom->document, node);
    if (related) os64_html_hold(dom->document, related);
    bool canceled = false;
    /* A disabled press's mouse events are not sent, but the host's default
     * for its press and release still runs (it moves the focus off the
     * focused element); a click it would have made activates nothing. */
    int result = dispatched ? d_event_in_task(dom, q->ctx, node, &e, &canceled, q->out) : 0;
    if (!dispatched && (os64_streq(type, "click") || os64_streq(type, "auxclick"))) native_default = false;
    if (result < 0) {
        JSValue error = JS_GetException(q->ctx);
        if (d_exception_catchable(q->ctx)) d_report(dom, q->ctx, error);
        JS_FreeValue(q->ctx, error);
        q->failed = true;
    }
    if (dispatched) d_task_settle(dom, q->out);
    if (q->out->status != OS64_JS_OK && q->out->status != OS64_JS_EXCEPTION &&
        q->out->status != OS64_JS_UNHANDLED_REJECTION) q->failed = true;
    if (!q->failed && dom->navigation.kind == OS64_DOM_NAVIGATE_NONE &&
        native_default && q->action && d_provider_enter(dom)) {
        if (!q->action(q->opaque, node, &e, canceled)) q->failed = true;
        d_provider_leave(dom);
    }
    if (related) os64_html_release(dom->document, related);
    if (node) os64_html_release(dom->document, node);
    if (prevented) *prevented = canceled;
    return !q->failed && d_delivery_active(dom) && dom->navigation.kind == OS64_DOM_NAVIGATE_NONE &&
           (!dom->pointer.cancel_owed || dom->pointer.canceling);
}
/* A pointer's ancestor: as a composed event's path climbs (d_event_parent),
 * a slotted node's slot, but past a shadow root to its host. A root is no
 * element and nothing a pointer is over, so no boundary chain, kept
 * fallback or click's common ancestor may land on one (the flat tree's
 * parent, as other browsers take it). */
static const os64_html_node_t *up(const os64_dom_t *dom, const os64_html_node_t *node)
{
    const os64_html_node_t *parent = d_event_parent(dom, node, true, NULL);
    const os64_html_node_t *host = os64_html_shadow_host(parent);
    return host != NULL ? host : parent;
}

/* Snapshot ancestor paths before boundary listeners can detach or reparent
 * them. These holds are independent of capture and event-object lifetimes.
 * An ancestor is up's. */
typedef struct { const os64_html_node_t **nodes; size_t count; } Path;
static bool path_make(os64_dom_t *dom, const os64_html_node_t *node, Path *path)
{
    size_t n = 0;
    for (const os64_html_node_t *at = node; at; at = up(dom, at)) n++;
    path->count = 0; path->nodes = n ? d_alloc(dom, n * sizeof(*path->nodes)) : NULL;
    if (n && !path->nodes) return false;
    for (; node; node = up(dom, node)) {
        os64_html_hold(dom->document, node);
        path->nodes[path->count++] = node;
    }
    return true;
}
static void path_drop(os64_dom_t *dom, Path *p)
{
    for (size_t i = 0; i < p->count; i++) os64_html_release(dom->document, p->nodes[i]);
    d_free(dom, p->nodes);
}
/* Whether a boundary chain sends enter and leave at `node`: an element, or
 * the document, which a chain reaches only on entering the page from
 * nowhere or leaving it for nowhere, a walk to a node a listener removed
 * included (the common-ancestor trim keeps it out of every move within the
 * page), as Chrome 159 sends them (CLICK2_STATE.md §§ B1, B2; the removed
 * node's case: reports/chrome-c2r-20261225-130415, phase ovr). */
static bool enters(const os64_html_node_t *node)
{
    return node->kind == OS64_HTML_ELEMENT || node->kind == OS64_HTML_DOCUMENT;
}
static bool boundary(Packet *q, const os64_html_node_t **slot, const os64_html_node_t *target, bool pointer)
{
    bool *owed = pointer ? &q->dom->pointer.over_owed : &q->dom->pointer.mouse_over_owed;
    bool again = *owed; *owed = false;
    if (pointer) hover_to(q->dom, target);
    /* The over owed since the node under the pointer was taken out: from
     * the fallback to itself, so its relatedTarget is the fallback (B6). */
    if (*slot == target) return !again || !target ||
        emit(q, pointer ? "pointerover" : "mouseover", target, target, pointer, true, true, false, NULL);
    const os64_html_node_t *old = *slot;
    Path a = {0}, b = {0};
    bool ok = path_make(q->dom, old, &a) && path_make(q->dom, target, &b);
    if (!ok) {
        q->failed = true;
        q->out->status = OS64_JS_LIMIT;
        q->out->limit = OS64_JS_LIMIT_MEMORY;
        os64_strcopy(q->out->message, sizeof(q->out->message), "No room for pointer boundary paths");
    }
    size_t na = a.count, nb = b.count;
    while (na && nb && a.nodes[na - 1] == b.nodes[nb - 1]) { na--; nb--; }
    if (ok && old) ok = emit(q, pointer ? "pointerout" : "mouseout", old, target, pointer, true, true, false, NULL);
    for (size_t i = 0; ok && i < na; i++)
        if (enters(a.nodes[i]))
            ok = emit(q, pointer ? "pointerleave" : "mouseleave", a.nodes[i], target, pointer, false, false, false, NULL);
    if (ok && target) ok = emit(q, pointer ? "pointerover" : "mouseover", target, old, pointer, true, true, false, NULL);
    for (size_t i = nb; ok && i > 0; i--)
        if (enters(b.nodes[i - 1]))
            ok = emit(q, pointer ? "pointerenter" : "mouseenter", b.nodes[i - 1], old, pointer, false, false, false, NULL);
    /* The slot keeps the target, or, if a listener took it out, its nearest
     * ancestor still in the page, which owes an over. The slot is this
     * walk's to set: a removal during it (changed) may have put a fallback
     * there and owed an over for a node the walk then left behind, so the
     * debt is decided here, by what the slot keeps. */
    const os64_html_node_t *kept = target;
    if (kept && !connected(q->dom, kept)) {
        kept = NULL;
        for (size_t i = 1; i < b.count; i++)
            if (connected(q->dom, b.nodes[i])) { kept = b.nodes[i]; break; }
    }
    *owed = kept != target;
    hold(q->dom, slot, kept);
    if (pointer) hover_to(q->dom, kept);
    path_drop(q->dom, &a); path_drop(q->dom, &b);
    return ok;
}
static bool capture_pending(Packet *q)
{
    DPointer *p = &q->dom->pointer;
    if (p->capture == p->pending) return true;
    // Listeners may change pending capture. Finish this transition against
    // its held snapshot; their requests belong to the next processing pass.
    const os64_html_node_t *next = NULL;
    hold(q->dom, &next, p->pending);
    bool ok = !p->capture || emit(q, "lostpointercapture", p->capture, NULL, true, true, false, false, NULL);
    if (ok && next && !connected(q->dom, next)) hold(q->dom, &next, NULL);
    if (ok && next) ok = emit(q, "gotpointercapture", next, NULL, true, true, false, false, NULL);
    // Removal inside gotpointercapture happened before next became current,
    // so apply the mutation consumer's document fallback here as well.
    if (ok) hold(q->dom, &p->capture, next && !connected(q->dom, next) ? q->dom->document->document : next);
    hold(q->dom, &next, NULL);
    return ok;
}
static void cancel(Packet *q)
{
    DPointer *p = &q->dom->pointer;
    p->canceling = true; p->cancel_owed = false; p->draining = true;
    q->event = p->last;
    q->event.buttons = 0;
    q->cause = OS64_DOM_POINTER_CANCEL;
    /* A cancel is no input the person made: its events are stamped now,
     * not at the last sample's instant. */
    q->event.at_us = 0;
    const os64_html_node_t *target = p->capture ? p->capture : p->effective;
    active_to(q->dom, NULL);
    emit(q, "pointercancel", target, NULL, true, true, false, false, NULL);
    if (!p->suppress) emit(q, "mouseup", NULL, NULL, false, true, true, false, NULL);
    hold(q->dom, &p->pending, NULL);
    capture_pending(q);
    boundary(q, &p->effective, NULL, true);
    boundary(q, &p->legacy, NULL, false);
    d_pointer_drain(q->dom);
    p->canceling = false;
}
/* Whether a move sends pointerrawupdate: in a secure context, as Pointer
 * Events makes it [SecureContext], and only to a page that listens for it,
 * so a page that does not makes no event for it. */
static bool rawupdate_heard(os64_dom_t *dom)
{
    return d_secure_context(dom) && os64_dom_listens(dom, "pointerrawupdate");
}
/* The nearest node both climb through, by up. */
static const os64_html_node_t *common(os64_dom_t *dom, const os64_html_node_t *a, const os64_html_node_t *b)
{
    for (; a; a = up(dom, a))
        for (const os64_html_node_t *n = b; n; n = up(dom, n))
            if (a == n) return a;
    return NULL;
}
os64_js_status_t os64_dom_pointer_dispatch(os64_dom_t *dom, const os64_dom_pointer_sample_t *s,
                                            os64_dom_pointer_default_t action, void *opaque,
                                            bool *ran, os64_js_outcome_t *out)
{
    if (ran) *ran = false;
    if (!out) return OS64_JS_BAD_ARGUMENT;
    os64_memset(out, 0, sizeof(*out));
    if (!dom || !s || (s->hit && !os64_html_owns_node(dom->document, s->hit)))
        return out->status = OS64_JS_BAD_ARGUMENT;
    DPointer *p = &dom->pointer;
    if (dom->closed || p->running) return out->status = OS64_JS_FAILED_RUNTIME;
    if (!d_delivery_active(dom)) return OS64_JS_OK;
    if (d_provider_busy(dom)) return out->status = OS64_JS_BUSY;
    if (!dom->options.modern) return OS64_JS_OK;
    /* A node the host took out since (the parser, a frame's own steps) is
     * off the records before the sample's first event, as one a script took
     * out is at its call's end (custom.c, focus_fixups). */
    d_pointer_fixup(dom);
    /* Every sample moves the last position, the unheard ones too, so the
     * next move's movement is measured from where the pointer was. */
    p->movement_x = p->seen ? s->event.screen_x - p->seen_x : 0;
    p->movement_y = p->seen ? s->event.screen_y - p->seen_y : 0;
    p->seen_x = s->event.screen_x;
    p->seen_y = s->event.screen_y;
    p->seen = true;
    bool hover = s->action == OS64_DOM_POINTER_MOVE || s->action == OS64_DOM_POINTER_BOUNDARY;
    if (hover && !p->buttons && !s->event.buttons && !p->capture && !p->pending &&
        !p->draining && !p->cancel_owed) {
        bool heard = false;
        const char *types[] = {"pointermove", "pointerover", "pointerout", "pointerenter", "pointerleave",
                               "mousemove", "mouseover", "mouseout", "mouseenter", "mouseleave"};
        for (size_t i = 0; i < sizeof(types)/sizeof(types[0]) && !heard; i++) heard = os64_dom_listens(dom, types[i]);
        heard = heard || rawupdate_heard(dom);
        if (!heard) {
            const os64_html_node_t *hit = connected(dom, s->hit) ? s->hit : NULL;
            p->available = true;
            hold(dom, &p->physical, hit); hold(dom, &p->effective, hit); hold(dom, &p->legacy, hit);
            hover_to(dom, hit);
            /* An over owed since a removal is the sample's that follows
             * it: unheard here, it is not sent to a listener added later. */
            p->over_owed = p->mouse_over_owed = false;
            p->last = s->event;
            p->last.type = NULL; p->last.key = NULL; p->last.pointer_type = NULL; p->last.related = NULL;
            if (action && s->action == OS64_DOM_POINTER_MOVE && d_provider_enter(dom)) {
                os64_dom_event_t event = s->event;
                event.type = "mousemove"; event.kind = OS64_DOM_EVENT_MOUSE; event.button = 0;
                /* The callback can mutate the tree and release pointer state.
                 * Its borrowed hit must survive those mutations. */
                if (hit) os64_html_hold(dom->document, hit);
                bool accepted = action(opaque, hit, &event, false);
                if (hit) os64_html_release(dom->document, hit);
                d_provider_leave(dom);
                if (!accepted || !d_delivery_active(dom)) {
                    d_pointer_drain(dom); p->draining = !accepted;
                }
            }
            return OS64_JS_OK;
        }
    }
    if (ran) *ran = true;
    if (os64_js_realm_task_begin(dom->realm, OS64_JS_ABI_ID, "pointer input", out) != OS64_JS_OK) {
        d_pointer_drain(dom); p->draining = true; return out->status;
    }
    p->running = true;
    os64_js_outcome_t access;
    Packet q = {.dom = dom, .ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &access),
                .out = out, .event = s->event, .cause = s->action, .action = action, .opaque = opaque};
    const os64_html_node_t *target = NULL;
    bool captured = false;
    if (!q.ctx) { d_outcome_fold(out, &access); q.failed = true; goto done; }
    if (p->cancel_owed || s->action == OS64_DOM_POINTER_CANCEL) {
        if (p->available && (p->buttons || p->capture || p->pending)) cancel(&q);
        if (s->action == OS64_DOM_POINTER_CANCEL) goto done;
        q.event = s->event;
        q.cause = s->action;
    }
    if (p->draining) {
        if (s->action != OS64_DOM_POINTER_BOUNDARY && s->event.buttons == 0) p->draining = false;
        goto done;
    }
    p->available = true;
    uint16_t previous = p->buttons;
    p->buttons = s->event.buttons;
    p->last = s->event;
    p->last.pressure = s->event.buttons ? 0.5 : 0;
    /* last carries value fields; borrowed caller strings/nodes must not persist. */
    p->last.type = NULL; p->last.related = NULL; p->last.key = NULL; p->last.pointer_type = NULL;
    hold(dom, &p->physical, connected(dom, s->hit) ? s->hit : NULL);
    /* A move's pointerrawupdate comes first, before capture changes hands
     * and before the move's boundary events, when the page listens: at the
     * capture target as the page last set or released it (pending, which
     * capture_pending below makes the capture), else the hit (Chrome 159,
     * CLICK2_STATE.md § B14: in the c2 capture's `capture` phase it
     * reaches the target asked for ahead of gotpointercapture). */
    if (s->action == OS64_DOM_POINTER_MOVE && rawupdate_heard(dom)) {
        const os64_html_node_t *raw = p->pending ? p->pending : p->physical;
        if (raw && !emit(&q, "pointerrawupdate", raw, NULL, true, true, false, false, NULL)) goto done;
    }
    if (!capture_pending(&q)) goto done;
    target = p->capture ? p->capture : p->physical;
    captured = p->capture != NULL;
    if (target) os64_html_hold(dom->document, target);
    if (!boundary(&q, &p->effective, target, true) || !boundary(&q, &p->legacy, target, false)) goto done;
    if (s->action == OS64_DOM_POINTER_BOUNDARY) goto done;
    int button = s->event.button;
    bool down = s->action == OS64_DOM_POINTER_DOWN, up = s->action == OS64_DOM_POINTER_UP;
    if (down && button >= 0 && button < 3) hold(dom, &p->down[button], target);
    const char *type = down && !previous ? "pointerdown" : up && !p->buttons ? "pointerup" : "pointermove";
    bool prevented = false;
    /* :active stands at what the first button pressed, wherever the pointer
     * goes, until the last one is up; preventDefault() and a disabled
     * control change nothing of it (active_to's capture, phases pd, md,
     * disabled and held-drag). A target a boundary's listener took out
     * leaves it to the node the boundary fell back to. */
    if (down && !previous) active_to(dom, connected(dom, target) ? target : p->effective);
    else if (!p->buttons) active_to(dom, NULL);
    if (emit(&q, type, target, NULL, true, true, true, false, &prevented)) {
        if (down && !previous && prevented) p->suppress = true;
        if (!p->suppress) emit(&q, down ? "mousedown" : up ? "mouseup" : "mousemove",
                              target, NULL, false, true, true, true, NULL);
        if (up && !p->buttons) {
            /* lostpointercapture and the click still go to the capture's
             * target, which :hover has left for what the pointer is over
             * (Chrome 159, kit reports/chrome-c2-20261225-112010, phase
             * capture, and chrome-h1a-20261225-160536, phase captured). */
            if (captured && d_delivery_active(dom)) hover_to(dom, p->physical);
            hold(dom, &p->pending, NULL);
            capture_pending(&q);
        }
        if (up && button >= 0 && button < 3 && p->down[button] && connected(dom, target)) {
            /* Capture was in force for this release, even after implicit release. */
            const os64_html_node_t *activate = captured ? target : common(dom, p->down[button], target);
            if (activate && connected(dom, activate))
                emit(&q, button == 0 ? "click" : "auxclick", activate, NULL, true, true, true, true, NULL);
            hold(dom, &p->down[button], NULL);
        }
        if (up && !p->buttons) {
            p->suppress = false;
            boundary(&q, &p->effective, p->physical, true);
            boundary(&q, &p->legacy, p->physical, false);
        }
    }
done:
    if (p->cancel_owed && !q.failed && d_delivery_active(dom) && dom->navigation.kind == OS64_DOM_NAVIGATE_NONE) cancel(&q);
    if (target) os64_html_release(dom->document, target);
    if (q.failed || !d_delivery_active(dom) || dom->navigation.kind != OS64_DOM_NAVIGATE_NONE) {
        bool drain = p->buttons != 0 || p->draining || s->event.buttons != 0;
        d_pointer_drain(dom); p->draining = drain;
    }
    d_task_finish(dom, out);
    p->running = false;
    return out->status;
}
int d_pointer_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    (void)global;
    const char *names[] = {"setPointerCapture", "releasePointerCapture", "hasPointerCapture"};
    for (int i = 0; i < 3; i++)
        if (d_method(dom, ctx, dom->prototypes[D_PROTO_ELEMENT]->value, names[i], capture_method, 1, i) < 0) return -1;
    d_mutation_register(dom, &dom->pointer.mutations, changed);
    return 0;
}
