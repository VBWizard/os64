#include "internal.h"

/* THE FOCUS (docs/design/pending/FOCUS.md): HTML's focusing and unfocusing
 * steps, run in the call that asks for them, so a script's focus() and
 * blur() have taken effect when they return. The binding keeps its window
 * document's FOCUSED ELEMENT (`dom->focused`, held), which activeElement
 * and ShadowRoot.activeElement read; the host follows it after the task
 * (the ask, OS64_DOM_ACTIVATE_FOCUS or BLUR, whose performance reads
 * os64_dom_focused), and asks for a person's moves through os64_dom_focus_at.
 *
 * THE ORDER (Chrome 159's, FOCUS.md § 1): moving from A to B, `change` at A
 * when the host says the person edited it (options.commit), `blur` at A
 * (relatedTarget B), `focusout` at A (B), `focus` at B (A), `focusin` at B
 * (A). The focused element is NONE while A's two run and B while B's run,
 * which is what activeElement reads inside them. A listener may move the
 * focus again; the inner steps run whole, and two comparisons decide what
 * is left of the outer: after A's `blur`, a focus that is no longer NONE
 * ABANDONS B (A's `focusout` names no relatedTarget, and B is never
 * focused); after B's `focus`, a focus that is no longer B SKIPS B's
 * `focusin`. Each event is made only when something listens for its kind
 * (d_event_in_task). focus and blur do not bubble, focusin and focusout
 * do; all four are composed FocusEvents with the Modern Web switch on.
 *
 * WHAT IS FOCUSABLE (§ 2, whose table gives each of HTML's kinds and
 * Chrome's answer), cheapest test first: in the window's tree; of a
 * focusable kind; not disabled; not inert; not inside a closed details
 * outside its summary; and being rendered and visible with a box of its
 * own, which the text-style provider answers (dom/text_style.h), or for
 * an area its picture, for canvas fallback its canvas (shown_area). The
 * element a person's press or key named is on screen, so that test is not
 * asked of that element; an element reached from it is asked
 * (d_focusable's `person`).
 *
 * A focused element that leaves the window's tree reads as NONE and is let
 * go when next looked at; the events a removal sends are the fixup's
 * (FOCUS.md § 5). The state bits :focus reads are not written here: they
 * arrive with the cascade's gate for them (§ 6). */

static bool html_named(const os64_html_node_t *node, os64_html_tag_t tag)
{
    return node != NULL && node->kind == OS64_HTML_ELEMENT && node->ns == OS64_HTML_NS_HTML && node->tag == tag;
}

/* An HTML element's contenteditable state (HTML § 6.8.1): 1 for true or
 * plaintext-only, 0 for false, -1 for inherit, which is what a missing
 * attribute and a value of no state are. The attribute is HTMLElement's,
 * so any other element inherits. */
static int editable_state(const os64_html_node_t *node)
{
    if (node->ns != OS64_HTML_NS_HTML) return -1;
    const os64_html_attr_t *a = os64_html_attr_ns(node, NULL, "contenteditable");
    if (a == NULL) return -1;
    if (a->value[0] == '\0' || os64_streq_nocase(a->value, "true") || os64_streq_nocase(a->value, "plaintext-only"))
        return 1;
    return os64_streq_nocase(a->value, "false") ? 0 : -1;
}

/* Whether `node` is editable: the first element up its chain, itself
 * included, whose state is not inherit decides, and a chain that leaves
 * the elements first (the document, a shadow root) is not editable. The
 * chain is the node tree's, so a shadow root's child inherits nothing from
 * the host (Chrome's f16 E6), and the climb is as long as the tree is
 * deep. */
static bool editable(const os64_html_node_t *node)
{
    for (; node != NULL && node->kind == OS64_HTML_ELEMENT; node = node->parent) {
        int state = editable_state(node);
        if (state >= 0) return state == 1;
    }
    return false;
}

/* An editing host (HTML § 6.8.1): contenteditable true or plaintext-only,
 * on an element whose parent is not editable, by its own attribute or one
 * inherited from further up (Chrome's f16 E1 to E11: a `false`
 * between makes a host again, a value of no state inherits). */
static bool editing_host(const os64_html_node_t *node)
{
    return editable_state(node) == 1 && !editable(node->parent);
}

/* A summary that is its details' summary: the details' first summary
 * child in the node tree, which is what toggles it. */
static bool details_summary(const os64_html_node_t *node)
{
    if (!html_named(node->parent, OS64_HTML_TAG_DETAILS)) return false;
    const os64_html_node_t *first = node->parent->first_child;
    while (first != NULL && !html_named(first, OS64_HTML_TAG_SUMMARY)) first = first->next;
    return first == node;
}

/* The focusable kinds (FOCUS.md § 2, Chrome's c07): a control, a link with
 * an address, an iframe, a details' summary, a media element with
 * controls, an element whose tabindex parses, an editing host. */
static bool focusable_kind(const os64_html_node_t *node)
{
    int32_t index;
    const os64_html_attr_t *tabindex = os64_html_attr_ns(node, NULL, "tabindex");
    if (tabindex != NULL && d_parse_integer(tabindex->value, &index)) return true;
    if (node->ns == OS64_HTML_NS_SVG)
        return node->name != NULL && os64_streq(node->name, "a") &&
               (os64_html_attr_ns(node, NULL, "href") != NULL ||
                os64_html_attr_ns(node, "http://www.w3.org/1999/xlink", "href") != NULL);
    if (node->ns != OS64_HTML_NS_HTML) return false;
    switch (node->tag) {
    case OS64_HTML_TAG_INPUT: {
        const os64_html_attr_t *type = os64_html_attr_ns(node, NULL, "type");
        return type == NULL || !os64_streq_nocase(type->value, "hidden");
    }
    case OS64_HTML_TAG_BUTTON: case OS64_HTML_TAG_SELECT: case OS64_HTML_TAG_TEXTAREA:
    case OS64_HTML_TAG_IFRAME:
        return true;
    case OS64_HTML_TAG_A: case OS64_HTML_TAG_AREA: return os64_html_attr_ns(node, NULL, "href") != NULL;
    case OS64_HTML_TAG_SUMMARY: return details_summary(node);
    case OS64_HTML_TAG_AUDIO: case OS64_HTML_TAG_VIDEO: return os64_html_attr_ns(node, NULL, "controls") != NULL;
    default: return editing_host(node);
    }
}

/* Inert (an `inert` ancestor) or hidden by a closed details: the climb
 * both tests take, once, up the FLAT tree, because both are about what is
 * rendered where: an input slotted into a shadow tree is inside the slot's
 * inert wrapper or closed details, which its light ancestors never reach.
 * A node the flat tree does not hold (a host's child assigned to no slot,
 * a slot's fallback while something is assigned) climbs on to its
 * shadow-including parent, so an inert ancestor above it still counts. */
static const os64_html_node_t *shut_away_up(const os64_html_document_t *doc, const os64_html_node_t *node)
{
    const os64_html_node_t *flat = os64_html_flat_parent(doc, node);
    return flat != NULL ? flat : os64_html_shadow_including_parent(node);
}

static bool shut_away(const os64_html_document_t *doc, const os64_html_node_t *node)
{
    for (const os64_html_node_t *below = node, *up = node; up != NULL; below = up, up = shut_away_up(doc, up)) {
        if (up->kind != OS64_HTML_ELEMENT) continue;
        if (up->ns == OS64_HTML_NS_HTML && os64_html_attr_ns(up, NULL, "inert") != NULL) return true;
        if (up != node && html_named(up, OS64_HTML_TAG_DETAILS) && below->parent == up &&
            os64_html_attr_ns(up, NULL, "open") == NULL &&
            !(html_named(below, OS64_HTML_TAG_SUMMARY) && details_summary(below)))
            return true;
    }
    return false;
}

/* Being rendered and visible, as the host's style says: its priming call
 * makes the style current (a layout only when the tree changed since), and
 * one lookup answers. With no provider, or one that cannot answer, nothing
 * is hidden: a host with no style hides nothing. An element that is
 * `display: contents` has no box of its own, so it is not a focusable
 * area, though the provider calls it rendered for innerText's sake, its
 * children having boxes (Chrome's f15 E: neither a press on its child nor
 * a script's focus() focuses a tabindex one). */
static bool shown(os64_dom_t *dom, const os64_html_node_t *node)
{
    if (dom->text_style == NULL || !d_provider_enter(dom)) return true;
    os64_dom_text_style_t facts = {0};
    bool primed = dom->text_style(dom->text_style_opaque, NULL, &facts);
    bool answered = primed && dom->text_style(dom->text_style_opaque, node, &facts);
    d_provider_leave(dom);
    return !answered || (facts.rendered && facts.visible && facts.display != OS64_DOM_TEXT_CONTENTS);
}

/* The node after `n` among `root`'s descendants in tree order: the node
 * tree's, entering no shadow root and reaching no slotted node, which is
 * the order HTML's focus delegate walks (Chrome's f14) and the document's
 * images are found in. */
static const os64_html_node_t *delegate_next(const os64_html_node_t *root, const os64_html_node_t *n)
{
    if (n->first_child != NULL) return n->first_child;
    for (; n != root; n = n->parent)
        if (n->next != NULL) return n->next;
    return NULL;
}

/* The picture an area's shape lies on, as Chrome 159 finds it (f16 A1 to
 * A15): the first `img` of the document, in tree order and outside every
 * shadow tree, whose `usemap` is `#` and the `name` or `id` of the area's
 * nearest `map` ancestor, compared exactly. An `object` carries no map.
 * NULL for none. The walk reads the whole document, so it is made only for
 * an area. */
static const os64_html_node_t *area_image(const os64_html_document_t *doc, const os64_html_node_t *area)
{
    const os64_html_node_t *map = area->parent;
    while (map != NULL && !html_named(map, OS64_HTML_TAG_MAP)) map = map->parent;
    if (map == NULL) return NULL;
    const os64_html_attr_t *name = os64_html_attr_ns(map, NULL, "name"), *id = os64_html_attr_ns(map, NULL, "id");
    const os64_html_node_t *root = doc->document;
    for (const os64_html_node_t *at = delegate_next(root, root); at != NULL; at = delegate_next(root, at)) {
        if (!html_named(at, OS64_HTML_TAG_IMG)) continue;
        const os64_html_attr_t *use = os64_html_attr_ns(at, NULL, "usemap");
        if (use == NULL || use->value[0] != '#' || use->value[1] == '\0') continue;
        if ((name != NULL && os64_streq(use->value + 1, name->value)) ||
            (id != NULL && os64_streq(use->value + 1, id->value)))
            return at;
    }
    return NULL;
}

/* Test 6 of FOCUS.md § 2 for what has no box of its own to ask about. An
 * area is rendered as its shape on its picture, so it is the picture that
 * must be rendered, visible and not inert (f16 A2, A4, A13), wherever the
 * map is (A11). Canvas fallback content is focusable while its canvas is
 * rendered, a canvas the page draws having laid out none of it (f16 F1);
 * its own `visibility` is not read there. Anything else asks shown(). */
static bool shown_area(os64_dom_t *dom, const os64_html_node_t *node)
{
    if (html_named(node, OS64_HTML_TAG_AREA)) {
        const os64_html_node_t *image = area_image(dom->document, node);
        return image != NULL && !shut_away(dom->document, image) && shown(dom, image);
    }
    if (shown(dom, node)) return true;
    for (const os64_html_node_t *up = node->parent; up != NULL && up->kind == OS64_HTML_ELEMENT; up = up->parent)
        if (html_named(up, OS64_HTML_TAG_CANVAS)) return shown(dom, up);
    return false;
}

/* `person` promises that `node` itself is the element a person's press hit
 * or a key's widget stands for, which the host shows: rendered and visible,
 * so shown_area() is not asked. The promise is that node's alone. An element
 * reached FROM it is judged as a script's focus() would judge it: a
 * delegate's candidates, which nobody hit (Chrome's f15 A to C and F), and
 * the ancestors a press climbs to, which may be hidden round a visible
 * child or have no box of their own (f15 D and E). A disabled `fieldset`
 * is still focusable by its `tabindex`, as in Chrome (f16 D9 and D10),
 * though HTML counts it actually disabled. */
bool d_focusable(os64_dom_t *dom, const os64_html_node_t *node, bool person)
{
    return node != NULL && node->kind == OS64_HTML_ELEMENT && d_in_window_tree(dom, node) &&
           focusable_kind(node) && (html_named(node, OS64_HTML_TAG_FIELDSET) || !d_control_disabled(node)) &&
           !shut_away(dom->document, node) && (person || shown_area(dom, node));
}

static const os64_html_node_t *delegate(os64_dom_t *dom, const os64_html_node_t *host);

/* HTML's "get the focusable area" as far as a delegate asks it: what a
 * host's root delegates to when it delegates, as focus() on the host
 * would give it (focus_target), else `node` when it is focusable, else
 * NULL. A host whose root does not delegate gives itself or nothing, so
 * the walk never enters its shadow tree (Chrome's f13 A and C). Nobody
 * hit a candidate, so each is judged as a script's focus() judges it,
 * rendered and visible (d_focusable's `person`). */
static const os64_html_node_t *focusable_area(os64_dom_t *dom, const os64_html_node_t *node)
{
    if (node->kind != OS64_HTML_ELEMENT) return NULL;
    if (node->shadow_root != NULL && (node->shadow_root->shadow & OS64_HTML_SHADOW_DELEGATES_FOCUS) != 0)
        return delegate(dom, node);
    return d_focusable(dom, node, false) ? node : NULL;
}

/* HTML's focus delegate for a shadow host whose root delegates focus; NULL
 * for none, and for a host whose root does not delegate. First the
 * autofocus delegate: the first descendant with an `autofocus` attribute
 * that has a focusable area (Chrome's f13 E and G); then the first
 * descendant that has one. Both walk the root's descendants in tree order
 * (delegate_next), and a nested host answers through its own root only
 * when that delegates too (f13 B, D and F). */
static const os64_html_node_t *delegate(os64_dom_t *dom, const os64_html_node_t *host)
{
    const os64_html_node_t *root = host->shadow_root;
    if (root == NULL || (root->shadow & OS64_HTML_SHADOW_DELEGATES_FOCUS) == 0) return NULL;
    for (const os64_html_node_t *at = delegate_next(root, root); at != NULL; at = delegate_next(root, at)) {
        if (at->kind != OS64_HTML_ELEMENT || os64_html_attr_ns(at, NULL, "autofocus") == NULL) continue;
        const os64_html_node_t *area = focusable_area(dom, at);
        if (area != NULL) return area;
    }
    for (const os64_html_node_t *at = delegate_next(root, root); at != NULL; at = delegate_next(root, at)) {
        const os64_html_node_t *area = focusable_area(dom, at);
        if (area != NULL) return area;
    }
    return NULL;
}

/* The focused element, or NULL: one that has left the window's tree is let
 * go here. */
const os64_html_node_t *d_focus_now(os64_dom_t *dom)
{
    if (dom->focused != NULL && !d_in_window_tree(dom, dom->focused)) {
        os64_html_release(dom->document, dom->focused);
        dom->focused = NULL;
    }
    return dom->focused;
}

static void focus_set(os64_dom_t *dom, const os64_html_node_t *node)
{
    if (node != NULL) os64_html_hold(dom->document, node);
    if (dom->focused != NULL) os64_html_release(dom->document, dom->focused);
    dom->focused = node;
}

/* The host's word on a control the focus is leaving (`leaving`: whether
 * the person changed its value since it took the focus) or taking (the
 * host keeps the value it has now). */
static bool commit(os64_dom_t *dom, const os64_html_node_t *node, bool leaving)
{
    if (dom->options.commit == NULL || !d_provider_enter(dom)) return false;
    bool owed = dom->options.commit(dom->options.host_opaque, node, leaving);
    d_provider_leave(dom);
    return leaving && owed && d_delivery_active(dom);
}

/* The host's ask after the task: it puts its keyboard focus where the
 * focus now is (FOCUS.md § 3). */
static void ask(os64_dom_t *dom, const os64_html_node_t *node, os64_dom_activation_t what)
{
    if (dom->options.activate != NULL && d_provider_enter(dom)) {
        dom->options.activate(dom->options.host_opaque, node, what);
        d_provider_leave(dom);
    }
}

static int fire(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, const char *type, bool bubbles,
                os64_dom_event_kind_t kind, const os64_html_node_t *related, os64_js_outcome_t *outcome)
{
    os64_dom_event_t ev = {.type = type, .bubbles = bubbles, .kind = kind, .related = related};
    bool prevented;
    return d_event_in_task(dom, ctx, node, &ev, &prevented, outcome) < 0 ? -1 : 0;
}

/* The steps' second half, once `old` has been let go: `target` takes the
 * focus, unless the listeners took it out of the tree. */
static int steps_to(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *old,
                    const os64_html_node_t *target, os64_js_outcome_t *outcome)
{
    if (!d_in_window_tree(dom, target)) {
        if (old != NULL) ask(dom, old, OS64_DOM_ACTIVATE_BLUR);
        return 0;
    }
    focus_set(dom, target);
    (void)commit(dom, target, false);
    int result = fire(dom, ctx, target, "focus", false, OS64_DOM_EVENT_FOCUS, old, outcome);
    if (result == 0 && d_focus_now(dom) == target)
        result = fire(dom, ctx, target, "focusin", true, OS64_DOM_EVENT_FOCUS, old, outcome);
    if (d_focus_now(dom) == target) ask(dom, target, OS64_DOM_ACTIVATE_FOCUS);
    return result;
}

/* The steps, for `target` (an element this binding's window tree holds,
 * found focusable by the caller), or NULL to unfocus. 0, or -1 with an
 * exception pending when the binding refused its own storage. Both
 * elements are held from entry to every return: a listener may move the
 * focus, or take either out of the tree and drop the last other hold. */
static int steps(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *target, os64_js_outcome_t *outcome)
{
    const os64_html_node_t *old = d_focus_now(dom);
    if (target == old) return 0;
    if (old != NULL) os64_html_hold(dom->document, old);
    if (target != NULL) os64_html_hold(dom->document, target);
    int result = 0;
    bool moved = false;
    if (old != NULL) {
        focus_set(dom, NULL);
        if (commit(dom, old, true))
            result = fire(dom, ctx, old, "change", true, OS64_DOM_EVENT_PLAIN, NULL, outcome);
        if (result == 0) result = fire(dom, ctx, old, "blur", false, OS64_DOM_EVENT_FOCUS, target, outcome);
        moved = d_focus_now(dom) != NULL;
        if (result == 0)
            result = fire(dom, ctx, old, "focusout", true, OS64_DOM_EVENT_FOCUS, moved ? NULL : target, outcome);
        moved = moved || d_focus_now(dom) != NULL;
        if (!moved && target == NULL) ask(dom, old, OS64_DOM_ACTIVATE_BLUR);
    }
    if (result == 0 && !moved && target != NULL) result = steps_to(dom, ctx, old, target, outcome);
    if (target != NULL) os64_html_release(dom->document, target);
    if (old != NULL) os64_html_release(dom->document, old);
    return result;
}

/* What focus() on `node` focuses: the node, or the element its shadow root
 * delegates to, or NULL for nothing. A focus already inside a delegating
 * host's shadow tree stays where it is. `person` is d_focusable's, for
 * `node` alone: the delegate is judged as a script's focus() would. */
static const os64_html_node_t *focus_target(os64_dom_t *dom, const os64_html_node_t *node, bool person)
{
    if (node == NULL || node->kind != OS64_HTML_ELEMENT) return NULL;
    if (node->shadow_root != NULL && (node->shadow_root->shadow & OS64_HTML_SHADOW_DELEGATES_FOCUS) != 0) {
        const os64_html_node_t *now = d_focus_now(dom);
        if (now != NULL && os64_html_retarget(now, node) == node && now != node) return now;
        return delegate(dom, node);
    }
    return d_focusable(dom, node, person) ? node : NULL;
}

int d_focus_element(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node)
{
    dom = d_owner(dom, node);
    if (!d_delivery_active(dom) || !d_window_document(dom, node)) return 0;
    const os64_html_node_t *target = focus_target(dom, node, false);
    return target != NULL ? steps(dom, ctx, target, NULL) : 0;
}

/* blur() lets the focus go when it stands at `node` or inside its shadow
 * tree, whether or not the root delegates (Chrome's b01 and b02: the
 * focused element retargeted against `node` is `node`); a focus anywhere
 * else stays (b03). */
int d_blur_element(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node)
{
    dom = d_owner(dom, node);
    const os64_html_node_t *now = d_focus_now(dom);
    if (!d_delivery_active(dom) || now == NULL || os64_html_retarget(now, node) != node) return 0;
    return steps(dom, ctx, NULL, NULL);
}

const os64_html_node_t *os64_dom_focused(os64_dom_t *dom)
{
    return dom != NULL && !dom->closed && d_delivery_active(dom) ? d_focus_now(dom) : NULL;
}

os64_js_status_t os64_dom_focus_at(os64_dom_t *dom, const os64_html_node_t *node, os64_dom_focus_how_t how,
                                   bool *ran, os64_js_outcome_t *outcome)
{
    if (ran != NULL) *ran = false;
    if (outcome == NULL) return OS64_JS_BAD_ARGUMENT;
    os64_memset(outcome, 0, sizeof(*outcome));
    if (dom == NULL || (node == NULL && how != OS64_DOM_FOCUS_POINTER) ||
        (node != NULL && !os64_html_owns_node(dom->document, node))) {
        outcome->status = OS64_JS_BAD_ARGUMENT;
        return outcome->status;
    }
    if (dom->closed) {
        outcome->status = OS64_JS_FAILED_RUNTIME;
        return outcome->status;
    }
    if (!d_delivery_active(dom)) return outcome->status;
    const os64_html_node_t *target = NULL, *now = d_focus_now(dom);
    bool blur;
    if (how == OS64_DOM_FOCUS_POINTER) {
        /* Chrome's p04: the press focuses what holds the point, a span's
         * tabindex box; with nothing focusable there, the focus goes. The
         * hit named `node` alone: an ancestor is judged rendered and visible
         * as a script's focus() would judge it (f15 D and E). */
        for (const os64_html_node_t *at = node; at != NULL && target == NULL;
             at = os64_html_flat_parent(dom->document, at))
            target = focus_target(dom, at, at == node);
        blur = target == NULL;
    } else {
        blur = how == OS64_DOM_FOCUS_LET_GO;
        if (!blur) target = focus_target(dom, node, true);
    }
    /* Nothing to change costs no task: a key to nothing focusable is one. */
    if (how == OS64_DOM_FOCUS_LET_GO ? now != node : blur ? now == NULL : target == NULL || target == now)
        return outcome->status;
    os64_js_outcome_t begin;
    if (os64_js_realm_task_begin(dom->realm, OS64_JS_ABI_ID, blur ? "blur" : "focus", &begin) != OS64_JS_OK) {
        *outcome = begin;
        return outcome->status;
    }
    if (ran != NULL) *ran = true;
    os64_js_outcome_t access;
    JSContext *ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &access);
    if (ctx != NULL && steps(dom, ctx, target, outcome) < 0 && JS_HasException(ctx)) {
        JSValue error = JS_GetException(ctx);
        if (d_exception_catchable(ctx)) d_report(dom, ctx, error);
        JS_FreeValue(ctx, error);
    }
    return d_task_finish(dom, outcome);
}

/* `node` is the element the person left the keyboard at, which the host's
 * widget stood for on screen, so d_focusable's `person` holds for it. */
bool os64_dom_focus_adopt(os64_dom_t *dom, const os64_html_node_t *node)
{
    if (dom == NULL || dom->closed || node == NULL || !d_delivery_active(dom) ||
        !os64_html_owns_node(dom->document, node) || !d_focusable(dom, node, true))
        return false;
    focus_set(dom, node);
    return true;
}

void d_focus_drain(os64_dom_t *dom)
{
    if (dom->focused != NULL) os64_html_release(dom->document, dom->focused);
    dom->focused = NULL;
}
