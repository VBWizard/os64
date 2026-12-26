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
 * (FOCUS.md § 5): the removal consumer notes, and the fixup runs at the
 * outermost reactions pop and at the focus step (os64_dom_focus_step),
 * which also lets go of a focused element that stopped being focusable.
 *
 * THE STATE BITS (FOCUS.md § 6) are written here, before the events that
 * report a move, through os64_html_set_state, which libgarb's gate reads:
 * FOCUS and FOCUS_VISIBLE on the focused element, FOCUS on each shadow host
 * it is inside, FOCUS_WITHIN on its flat-tree inclusive ancestors. FOCUS
 * and FOCUS_VISIBLE wait for the window's focus (os64_dom_window_focus);
 * FOCUS_WITHIN does not. A focused iframe holds FOCUS_WITHIN alone. A
 * document with no binding has its bits written by the host through
 * os64_dom_focus_bare, from the window's focus, by the same rules. */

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

/* ── THE STATE BITS ─────────────────────────────────────────────────── */

#define FOCUS_BITS (OS64_HTML_STATE_FOCUS | OS64_HTML_STATE_FOCUS_VISIBLE | OS64_HTML_STATE_FOCUS_WITHIN)

/* Turns `on` on and `off` off at an element, through the door that logs the
 * change for the cascade; one whose bits stand already writes nothing. */
static void bits_write(const os64_html_node_t *node, uint8_t on, uint8_t off)
{
    if (node == NULL || node->kind != OS64_HTML_ELEMENT) return;
    uint8_t state = (uint8_t)((node->state & ~off) | on);
    if (state != node->state)
        (void)os64_html_set_state(os64_html_node_owner(node), (os64_html_node_t *)node, state);
}

/* The shadow host whose tree holds `node`, or NULL in a document's tree. */
static const os64_html_node_t *host_of(const os64_html_node_t *node)
{
    while (node->parent != NULL) node = node->parent;
    return os64_html_shadow_host(node);
}

/* The nearest node that is a flat-tree inclusive ancestor of both, or NULL
 * for none: two climbs to learn the depths, then one in step. */
static const os64_html_node_t *flat_common(const os64_html_document_t *doc, const os64_html_node_t *a,
                                           const os64_html_node_t *b)
{
    size_t da = 0, db = 0;
    for (const os64_html_node_t *at = a; at != NULL; at = os64_html_flat_parent(doc, at)) da++;
    for (const os64_html_node_t *at = b; at != NULL; at = os64_html_flat_parent(doc, at)) db++;
    for (; da > db; da--) a = os64_html_flat_parent(doc, a);
    for (; db > da; db--) b = os64_html_flat_parent(doc, b);
    while (a != b) { a = os64_html_flat_parent(doc, a); b = os64_html_flat_parent(doc, b); }
    return a;
}

/* FOCUS and FOCUS_VISIBLE at `node` and FOCUS at the hosts it is inside, as
 * `on` and the window's focus (`away`) say, FOCUS_VISIBLE as `visible`
 * says; focus_bits takes the binding's own. An iframe takes neither: the
 * focus it stands for is its document's. */
static void own_bits(const os64_html_node_t *node, bool on, bool away, bool visible)
{
    if (node == NULL) return;
    bool lit = on && !away && !html_named(node, OS64_HTML_TAG_IFRAME);
    uint8_t own = lit ? (uint8_t)(OS64_HTML_STATE_FOCUS | (visible ? OS64_HTML_STATE_FOCUS_VISIBLE : 0)) : 0;
    bits_write(node, own, (uint8_t)((OS64_HTML_STATE_FOCUS | OS64_HTML_STATE_FOCUS_VISIBLE) & ~own));
    for (const os64_html_node_t *h = host_of(node); h != NULL; h = host_of(h))
        bits_write(h, lit ? OS64_HTML_STATE_FOCUS : 0, lit ? 0 : OS64_HTML_STATE_FOCUS);
}

static void focus_bits(os64_dom_t *dom, const os64_html_node_t *node, bool on)
{
    own_bits(node, on, dom->focus_window_away, dom->focus_visible);
}

/* The focus bits `x` keeps when `node` is the focused element and its own
 * are `own` (bare_sweep): FOCUS_WITHIN on its flat-tree inclusive
 * ancestors, its own at it, FOCUS at the hosts it is inside while it has. */
static uint8_t bits_wanted(const os64_html_document_t *doc, const os64_html_node_t *x, const os64_html_node_t *node,
                           uint8_t own)
{
    uint8_t want = 0;
    if (node == NULL) return 0;
    if (x == node) want |= own;
    for (const os64_html_node_t *at = node; at != NULL; at = os64_html_flat_parent(doc, at))
        if (at == x) want |= OS64_HTML_STATE_FOCUS_WITHIN;
    for (const os64_html_node_t *h = host_of(node); h != NULL && (own & OS64_HTML_STATE_FOCUS); h = host_of(h))
        if (h == x) want |= OS64_HTML_STATE_FOCUS;
    return want;
}

/* Every focus bit the window's tree holds but bits_wanted keeps, found by
 * descending from the document through the flat children that hold one. */
static void bits_sweep(const os64_html_document_t *doc, const os64_html_node_t *node, uint8_t own)
{
    const os64_html_node_t *root = doc->document, *at = root;
    while (at != NULL) {
        bits_write(at, 0, (uint8_t)(FOCUS_BITS & ~bits_wanted(doc, at, node, own)));
        const os64_html_node_t *next = os64_html_flat_first_child(doc, at);
        while (next != NULL && (next->kind != OS64_HTML_ELEMENT || (next->state & FOCUS_BITS) == 0))
            next = os64_html_flat_next_sibling(doc, next);
        while (next == NULL && at != NULL && at != root) {
            next = os64_html_flat_next_sibling(doc, at);
            while (next != NULL && (next->kind != OS64_HTML_ELEMENT || (next->state & FOCUS_BITS) == 0))
                next = os64_html_flat_next_sibling(doc, next);
            if (next == NULL) at = os64_html_flat_parent(doc, at);
        }
        at = next;
    }
}

/* FOCUS_WITHIN's chain as recorded (dom->focus_chain): every node on it
 * cleared and let go. */
static void chain_clear(os64_dom_t *dom)
{
    for (size_t k = 0; k < dom->focus_chain_n; k++) bits_write(dom->focus_chain[k], 0, OS64_HTML_STATE_FOCUS_WITHIN);
    for (size_t k = 0; k < dom->focus_chain_n; k++) os64_html_release(dom->document, dom->focus_chain[k]);
    dom->focus_chain_n = 0;
    dom->focus_within = NULL;
}

/* Both chain buffers twice as long (16 entries the first time), the chain
 * and the spare's first `spare_n` entries kept; false, nothing changed,
 * when the memory is refused. */
static bool chain_grow(os64_dom_t *dom, size_t spare_n)
{
    size_t cap = dom->focus_chain_cap != 0 ? dom->focus_chain_cap * 2 : 16;
    const os64_html_node_t **chain = d_alloc(dom, cap * sizeof(*chain));
    const os64_html_node_t **spare = d_alloc(dom, cap * sizeof(*spare));
    if (chain == NULL || spare == NULL) {
        d_free(dom, chain);
        d_free(dom, spare);
        return false;
    }
    if (dom->focus_chain_n != 0)
        os64_memcpy(chain, dom->focus_chain, dom->focus_chain_n * sizeof(*chain));
    if (spare_n != 0)
        os64_memcpy(spare, dom->focus_spare, spare_n * sizeof(*spare));
    d_free(dom, dom->focus_chain);
    d_free(dom, dom->focus_spare);
    dom->focus_chain = chain;
    dom->focus_spare = spare;
    dom->focus_chain_cap = cap;
    return true;
}

/* The flat-tree inclusive ancestors of `to` that are elements, foot first,
 * into the spare buffer; false when it could not grow to hold them. */
static bool chain_build(os64_dom_t *dom, const os64_html_node_t *to, size_t *n)
{
    *n = 0;
    for (const os64_html_node_t *at = to; at != NULL; at = os64_html_flat_parent(dom->document, at)) {
        if (at->kind != OS64_HTML_ELEMENT) continue;
        if (*n == dom->focus_chain_cap && !chain_grow(dom, *n)) return false;
        dom->focus_spare[(*n)++] = at;
    }
    return true;
}

/* Every focus bit at `node` and up from it while the climb finds them,
 * then every one the window's tree holds, found by descending from the
 * document through the flat children that hold one, then FOCUS_WITHIN's
 * recorded chain: what a loss writes, when the tree the bits were set
 * along may have changed. The climb takes the shadow-including parent
 * where the flat tree has none, so a chain a removal took out of the tree
 * is cleared too; it runs before the recorded chain is cleared, since it
 * stops at the first element holding no bit. */
static void bits_clear_all(os64_dom_t *dom, const os64_html_node_t *node)
{
    const os64_html_document_t *doc = dom->document;
    for (const os64_html_node_t *at = node; at != NULL;) {
        if (at->kind == OS64_HTML_ELEMENT && (at->state & FOCUS_BITS) == 0) break;
        bits_write(at, 0, FOCUS_BITS);
        const os64_html_node_t *up = os64_html_flat_parent(doc, at);
        at = up != NULL ? up : os64_html_shadow_including_parent(at);
    }
    bits_sweep(doc, NULL, 0);
    chain_clear(dom);
}

/* FOCUS_WITHIN moved to the flat-tree inclusive ancestors of `to`, as the
 * tree stands: set on the new chain, and cleared on the nodes of the
 * RECORDED chain the new one does not hold, so a node the flat tree no
 * longer reaches (a removed slot's wrapper, an ancestor a new shadow root
 * cut off) is cleared all the same. The tail the two chains share keeps
 * its bit untouched (Chrome's e02: the common wrapper matches through the
 * blur), and a node on both is written once. A chain that cannot be
 * recorded for want of memory is not written: no bit stands that the
 * record does not hold. A foot that left the tree takes bits_clear_all
 * first. */
static void within_move(os64_dom_t *dom, const os64_html_node_t *to)
{
    const os64_html_document_t *doc = dom->document;
    if (dom->focus_within != NULL && !d_in_window_tree(dom, dom->focus_within)) bits_clear_all(dom, dom->focus_within);
    size_t n = 0;
    if (to != NULL && !chain_build(dom, to, &n)) n = 0;
    const os64_html_node_t **old = dom->focus_chain, **now = dom->focus_spare;
    size_t i = dom->focus_chain_n, j = n;
    while (i > 0 && j > 0 && old[i - 1] == now[j - 1]) { i--; j--; }
    for (size_t k = 0; k < j; k++) {
        bits_write(now[k], OS64_HTML_STATE_FOCUS_WITHIN, 0);
        os64_html_hold(doc, now[k]);
    }
    for (size_t k = 0; k < i; k++) {
        bool kept = false;
        for (size_t m = 0; m < j && !kept; m++) kept = now[m] == old[k];
        if (!kept) bits_write(old[k], 0, OS64_HTML_STATE_FOCUS_WITHIN);
    }
    for (size_t k = 0; k < i; k++) os64_html_release(doc, old[k]);
    dom->focus_chain = now;
    dom->focus_spare = old;
    dom->focus_chain_n = n;
    dom->focus_within = n > 0 ? now[0] : NULL;
}

/* The bits for the focused element as it stands, after bits_clear_all
 * took a chain that may have held it. */
static void bits_relight(os64_dom_t *dom)
{
    if (dom->focused == NULL) return;
    focus_bits(dom, dom->focused, true);
    within_move(dom, dom->focused);
}

/* An element that takes typing, which a press shows the focus of: a text
 * field (an input in the text, search, url, tel, email, password or number
 * state, which a missing or unknown type is the first of), a textarea, an
 * editing host. */
static bool takes_typing(const os64_html_node_t *node)
{
    if (html_named(node, OS64_HTML_TAG_TEXTAREA)) return true;
    if (html_named(node, OS64_HTML_TAG_INPUT)) {
        static const char *const kNotText[] = {"hidden", "checkbox", "radio", "file", "submit", "image",
                                                "reset", "button", "color", "range", "date", "month",
                                                "week", "time", "datetime-local"};
        const os64_html_attr_t *type = os64_html_attr_ns(node, NULL, "type");
        for (size_t i = 0; type != NULL && i < sizeof(kNotText) / sizeof(kNotText[0]); i++)
            if (os64_streq_nocase(type->value, kNotText[i])) return false;
        return true;
    }
    return node != NULL && node->kind == OS64_HTML_ELEMENT && editing_host(node);
}

/* The focused element, or NULL: one that has left the window's tree is let
 * go here, its bits cleared; while the fixup is owed it is kept for the
 * blur the fixup sends. */
const os64_html_node_t *d_focus_now(os64_dom_t *dom)
{
    if (dom->focused != NULL && !d_in_window_tree(dom, dom->focused)) {
        const os64_html_node_t *gone = dom->focused;
        dom->focused = NULL;
        bits_clear_all(dom, gone);
        if (dom->focus_removed && dom->focus_gone == NULL) dom->focus_gone = gone;
        else os64_html_release(dom->document, gone);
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

/* The four focus events wait for the window's focus (Chrome's j03): a
 * move made without it sends none, and its gain sends them
 * (os64_dom_window_focus). */
static int fire_focus(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, const char *type, bool bubbles,
                      const os64_html_node_t *related, os64_js_outcome_t *outcome)
{
    if (dom->focus_window_away) return 0;
    return fire(dom, ctx, node, type, bubbles, OS64_DOM_EVENT_FOCUS, related, outcome);
}

/* The steps' second half, once `old` has been let go: `target` takes the
 * focus and its bits (step 5, before its events), unless the listeners
 * took it out of the tree. `visible` is FOCUS_VISIBLE's answer for it. */
static int steps_to(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *old,
                    const os64_html_node_t *target, bool visible, os64_js_outcome_t *outcome)
{
    if (!d_in_window_tree(dom, target)) {
        within_move(dom, NULL);
        if (old != NULL) ask(dom, old, OS64_DOM_ACTIVATE_BLUR);
        return 0;
    }
    focus_set(dom, target);
    dom->focus_visible = visible;
    focus_bits(dom, target, true);
    within_move(dom, target);
    (void)commit(dom, target, false);
    int result = fire_focus(dom, ctx, target, "focus", false, old, outcome);
    if (result == 0 && d_focus_now(dom) == target)
        result = fire_focus(dom, ctx, target, "focusin", true, old, outcome);
    if (d_focus_now(dom) == target) ask(dom, target, OS64_DOM_ACTIVATE_FOCUS);
    return result;
}

/* The steps, for `target` (an element this binding's window tree holds,
 * found focusable by the caller), or NULL to unfocus. 0, or -1 with an
 * exception pending when the binding refused its own storage. Both
 * elements are held from entry to every return: a listener may move the
 * focus, or take either out of the tree and drop the last other hold.
 * Step 3 clears `old`'s bits, and FOCUS_WITHIN below the ancestor it
 * shares with `target`, before `old`'s events. */
static int steps(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *target, bool visible,
                 os64_js_outcome_t *outcome)
{
    const os64_html_node_t *old = d_focus_now(dom);
    if (target == old) return 0;
    if (old != NULL) os64_html_hold(dom->document, old);
    if (target != NULL) os64_html_hold(dom->document, target);
    int result = 0;
    bool moved = false;
    if (old != NULL) {
        focus_set(dom, NULL);
        focus_bits(dom, old, false);
        within_move(dom, target != NULL ? flat_common(dom->document, old, target) : NULL);
        if (commit(dom, old, true))
            result = fire(dom, ctx, old, "change", true, OS64_DOM_EVENT_PLAIN, NULL, outcome);
        if (result == 0) result = fire_focus(dom, ctx, old, "blur", false, target, outcome);
        moved = d_focus_now(dom) != NULL;
        if (result == 0) result = fire_focus(dom, ctx, old, "focusout", true, moved ? NULL : target, outcome);
        moved = moved || d_focus_now(dom) != NULL;
        if (!moved && target == NULL) ask(dom, old, OS64_DOM_ACTIVATE_BLUR);
    }
    if (result == 0 && !moved && target != NULL) result = steps_to(dom, ctx, old, target, visible, outcome);
    /* A listener's throw ends the steps with the focus nowhere: the chain
     * the move left behind goes with it. */
    if (d_focus_now(dom) == NULL && dom->focus_within != NULL) within_move(dom, NULL);
    if (target != NULL) os64_html_release(dom->document, target);
    if (old != NULL) os64_html_release(dom->document, old);
    return result;
}

/* The steps for a script's focus() or blur(), or a label's activation,
 * which no person's input made: their focus events carry no
 * sourceCapabilities, even inside a person's move (a listener's focus()),
 * as Chrome 159's carry none (kit frames-f3/click ITEM8_STATE.md, S15). */
static int steps_unprompted(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *target, bool visible)
{
    bool person = dom->focus_person;
    dom->focus_person = false;
    int result = steps(dom, ctx, target, visible, NULL);
    dom->focus_person = person;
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

/* FOCUS_VISIBLE for a script's focus (Chrome's b08 to b13 and b25): the
 * option when it gave one; else shown, unless a person's press made the
 * last focus in this document and no key has come since. A label's
 * activation shows it on a control that takes typing, as the press it
 * stands for would. */
int d_focus_element(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, int visible)
{
    dom = d_owner(dom, node);
    if (!d_delivery_active(dom) || !d_window_document(dom, node)) return 0;
    const os64_html_node_t *target = focus_target(dom, node, false);
    if (target == NULL) return 0;
    bool shown = visible == D_FOCUS_SHOWN || (visible == D_FOCUS_LABEL && takes_typing(target)) ||
                 ((visible == D_FOCUS_SCRIPT || visible == D_FOCUS_LABEL) && !dom->focus_pointer);
    return steps_unprompted(dom, ctx, target, shown);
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
    return steps_unprompted(dom, ctx, NULL, false);
}

const os64_html_node_t *os64_dom_focused(os64_dom_t *dom)
{
    return dom != NULL && !dom->closed && d_delivery_active(dom) ? d_focus_now(dom) : NULL;
}

/* What a host door runs inside the task it opens (in_task). */
typedef struct {
    int (*run)(os64_dom_t *dom, JSContext *ctx, const void *arg, os64_js_outcome_t *outcome);
    const void *arg;
} FocusTask;

/* One task of the page's, `name`, running `task`: a throw from its
 * listeners is reported, as a task's is. `*ran` says it ran. */
static os64_js_status_t in_task(os64_dom_t *dom, const char *name, FocusTask task, bool *ran,
                                os64_js_outcome_t *outcome)
{
    os64_js_outcome_t begin;
    if (os64_js_realm_task_begin(dom->realm, OS64_JS_ABI_ID, name, &begin) != OS64_JS_OK) {
        *outcome = begin;
        return outcome->status;
    }
    if (ran != NULL) *ran = true;
    os64_js_outcome_t access;
    JSContext *ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &access);
    if (ctx != NULL && task.run(dom, ctx, task.arg, outcome) < 0 && JS_HasException(ctx)) {
        JSValue error = JS_GetException(ctx);
        if (d_exception_catchable(ctx)) d_report(dom, ctx, error);
        JS_FreeValue(ctx, error);
    }
    return d_task_finish(dom, outcome);
}

/* A host door's opening checks: false with `outcome` the answer when the
 * door does nothing further. */
static bool door_open(os64_dom_t *dom, bool *ran, os64_js_outcome_t *outcome, bool bad)
{
    if (ran != NULL) *ran = false;
    if (outcome == NULL) return false;
    os64_memset(outcome, 0, sizeof(*outcome));
    if (dom == NULL || bad) {
        outcome->status = OS64_JS_BAD_ARGUMENT;
        return false;
    }
    if (dom->closed) {
        outcome->status = OS64_JS_FAILED_RUNTIME;
        return false;
    }
    return d_delivery_active(dom);
}

typedef struct {
    const os64_html_node_t *target;
    bool visible;
} PersonMove;

static int person_move(os64_dom_t *dom, JSContext *ctx, const void *arg, os64_js_outcome_t *outcome)
{
    const PersonMove *m = arg;
    bool person = dom->focus_person;
    dom->focus_person = true;
    int result = steps(dom, ctx, m->target, m->visible, outcome);
    dom->focus_person = person;
    return result;
}

/* A press that focuses an element marks the document's press flag and a
 * key's move clears it, both before the steps, so a listener's focus()
 * reads the move it is inside. A press that focuses nothing, one that only
 * lets the focus go or one on the element already focused, leaves the
 * flag as it was: what decides a script's ring is how the last focus was
 * made (m10: a press on a button then on the empty page, a script's
 * focus() shows none; a Tab then the same press, it shows one; a press on
 * nothing in a fresh page, it shows one, Chrome's b09). FOCUS_VISIBLE: a
 * key shows it, a press on what takes typing does. */
os64_js_status_t os64_dom_focus_at(os64_dom_t *dom, const os64_html_node_t *node, os64_dom_focus_how_t how,
                                   bool *ran, os64_js_outcome_t *outcome)
{
    if (outcome == NULL) return OS64_JS_BAD_ARGUMENT;
    bool bad = dom != NULL && ((node == NULL && how != OS64_DOM_FOCUS_POINTER) ||
                               (node != NULL && !os64_html_owns_node(dom->document, node)));
    if (!door_open(dom, ran, outcome, bad)) return outcome->status;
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
    if (how == OS64_DOM_FOCUS_POINTER && target != NULL) dom->focus_pointer = true;
    else if (how == OS64_DOM_FOCUS_KEY) dom->focus_pointer = false;
    PersonMove move = {target, how == OS64_DOM_FOCUS_KEY || takes_typing(target)};
    return in_task(dom, blur ? "blur" : "focus", (FocusTask){person_move, &move}, ran, outcome);
}

/* `node` is the element the person left the keyboard at, which the host's
 * widget stood for on screen, so d_focusable's `person` holds for it. Its
 * bits are written as a person's focus of it would write them. */
bool os64_dom_focus_adopt(os64_dom_t *dom, const os64_html_node_t *node)
{
    if (dom == NULL || dom->closed) return false;
    /* What os64_dom_focus_bare wrote before the binding was made goes at
     * its first word, so no bit stands that the binding did not write. */
    if (dom->focused == NULL && dom->focus_within == NULL) bits_clear_all(dom, NULL);
    if (node == NULL || !d_delivery_active(dom) || !os64_html_owns_node(dom->document, node) ||
        !d_focusable(dom, node, true))
        return false;
    const os64_html_node_t *old = d_focus_now(dom);
    if (old != node) focus_bits(dom, old, false);
    focus_set(dom, node);
    dom->focus_visible = takes_typing(node) || !dom->focus_pointer;
    bits_relight(dom);
    return true;
}

/* A key clears the press flag and shows the focus where it stands: a
 * pressed button matches :focus-visible from the first key, a letter or a
 * modifier alone (m10). Written once, on the key that changes it. */
void os64_dom_key_seen(os64_dom_t *dom)
{
    if (dom == NULL || dom->closed) return;
    dom->focus_pointer = false;
    if (dom->focus_visible) return;
    dom->focus_visible = true;
    focus_bits(dom, d_focus_now(dom), true);
}

/* The bits written first, then every other one swept, so a bit that stands
 * is never cleared and set again (each write is a change the cascade
 * restyles for). */
void os64_dom_focus_bare(const os64_html_document_t *doc, const os64_html_node_t *node, bool pointer, bool window)
{
    if (doc == NULL || (node != NULL && (!os64_html_owns_node(doc, node) || node->kind != OS64_HTML_ELEMENT)))
        return;
    bool visible = !pointer || takes_typing(node);
    uint8_t own = 0;
    if (node != NULL) {
        for (const os64_html_node_t *at = node; at != NULL; at = os64_html_flat_parent(doc, at))
            bits_write(at, OS64_HTML_STATE_FOCUS_WITHIN, 0);
        own_bits(node, true, !window, visible);
        own = (uint8_t)(node->state & (OS64_HTML_STATE_FOCUS | OS64_HTML_STATE_FOCUS_VISIBLE));
    }
    bits_sweep(doc, node, own);
}

/* ── THE WINDOW'S FOCUS (os64_dom_window_focus) ─────────────────────── */

/* The focused element's pair for the window's gain (`focus`, `focusin`) or
 * loss (`blur`, `focusout`), no related target. These are the events the
 * gate in fire_focus held back, so they pass it. */
static int window_events(os64_dom_t *dom, JSContext *ctx, const void *arg, os64_js_outcome_t *outcome)
{
    const os64_html_node_t *node = arg;
    bool gain = !dom->focus_window_away;
    int result = fire(dom, ctx, node, gain ? "focus" : "blur", false, OS64_DOM_EVENT_FOCUS, NULL, outcome);
    if (result == 0 && d_focus_now(dom) == node)
        result = fire(dom, ctx, node, gain ? "focusin" : "focusout", true, OS64_DOM_EVENT_FOCUS, NULL, outcome);
    return result;
}

/* FOCUS and FOCUS_VISIBLE are rewritten whether or not the document
 * delivers; with a focused element and a delivering document, its pair is
 * sent in a task: on a gain, Chrome's j04; on a loss, its mirror (the loss
 * is not captured). */
os64_js_status_t os64_dom_window_focus(os64_dom_t *dom, bool has, bool *ran, os64_js_outcome_t *outcome)
{
    if (outcome == NULL) return OS64_JS_BAD_ARGUMENT;
    if (ran != NULL) *ran = false;
    os64_memset(outcome, 0, sizeof(*outcome));
    if (dom == NULL) {
        outcome->status = OS64_JS_BAD_ARGUMENT;
        return outcome->status;
    }
    if (dom->closed || dom->focus_window_away == !has) return outcome->status;
    const os64_html_node_t *node = d_focus_now(dom);
    dom->focus_window_away = !has;
    focus_bits(dom, node, true);
    if (node == NULL || !door_open(dom, ran, outcome, false)) return outcome->status;
    os64_html_hold(dom->document, node);
    os64_js_status_t status = in_task(dom, has ? "focus" : "blur", (FocusTask){window_events, node}, ran, outcome);
    os64_html_release(dom->document, node);
    return status;
}

bool os64_dom_window_has_focus(const os64_dom_t *dom)
{
    return dom != NULL && !dom->focus_window_away;
}

/* ── THE FIXUP (FOCUS.md § 5) ───────────────────────────────────────── */

/* Whether a CHILDREN change took `node` out: it is outside the window's
 * tree, or a removed node is a shadow-including inclusive ancestor of it,
 * which is how a move reads (the record is told with the node already in
 * its new place, the removed run read along `next` as the tree stands). */
static bool taken(os64_dom_t *dom, const os64_html_node_t *node, const os64_html_change_t *change)
{
    if (node == NULL) return false;
    if (!d_in_window_tree(dom, node)) return true;
    for (const os64_html_node_t *at = node; at != NULL; at = os64_html_shadow_including_parent(at)) {
        const os64_html_node_t *run = change->removed;
        for (size_t i = 0; i < change->nremoved && run != NULL; i++, run = run->next)
            if (at == run) return true;
    }
    return false;
}

/* ── AUTOFOCUS (FOCUS.md § 4) ───────────────────────────────────────── */

/* HTML's autofocus insertion steps for the subtree at `root`, shadow
 * trees included: each element with an `autofocus` attribute is appended
 * to the candidates, held, or moved to their end if it is one already,
 * while there is room (D_AUTOFOCUS). The list is the binding's share of
 * its top-level document's: the host makes the shares one list and keeps
 * the top-level document's processed flag (FOCUS.md § 4). */
static void autofocus_take(os64_dom_t *dom, const os64_html_node_t *root)
{
    for (const os64_html_node_t *at = root; at != NULL; at = os64_html_shadow_including_next(root, at)) {
        if (at->kind != OS64_HTML_ELEMENT || os64_html_attr_ns(at, NULL, "autofocus") == NULL) continue;
        size_t k = 0;
        while (k < dom->nautofocus && dom->autofocus[k] != at) k++;
        if (k < dom->nautofocus) {
            os64_memmove(&dom->autofocus[k], &dom->autofocus[k + 1],
                         (dom->nautofocus - k - 1) * sizeof(dom->autofocus[0]));
            dom->autofocus[dom->nautofocus - 1] = at;
        } else if (dom->nautofocus < D_AUTOFOCUS) {
            os64_html_hold(dom->document, at);
            dom->autofocus[dom->nautofocus++] = at;
        }
    }
}

/* An insertion, inside libhtml's listener: each run that comes into the
 * window's tree is taken until the host closes the share (its tree's
 * flush is done, os64_dom_autofocus_close). Setting the attribute
 * on an element already in the tree is no insertion, so it adds nothing,
 * as in other browsers. */
static void autofocus_inserted(os64_dom_t *dom, const os64_html_change_t *change)
{
    if (dom->autofocus_closed || !d_in_window_tree(dom, change->target)) return;
    const os64_html_node_t *n = change->added;
    for (size_t i = 0; i < change->nadded && n != NULL; i++, n = n->next) autofocus_take(dom, n);
}

/* A binding made for a document already parsed in part, or whole (the
 * runtime comes at the page's first need of it): the elements inserted
 * before it with `autofocus` are its first candidates, in tree order,
 * which is the order the parser inserted them. */
void d_focus_gather(os64_dom_t *dom)
{
    if (dom->document != NULL && dom->document->document != NULL) autofocus_take(dom, dom->document->document);
}

/* The candidates let go. */
static void autofocus_empty(os64_dom_t *dom)
{
    for (uint8_t k = 0; k < dom->nautofocus; k++) os64_html_release(dom->document, dom->autofocus[k]);
    dom->nautofocus = 0;
}

/* Owed only where the flush's door is open (door_open), so a share that
 * cannot run its task now is not a reason for the host to ask for frame
 * after frame. */
bool os64_dom_autofocus_owed(const os64_dom_t *dom)
{
    return dom != NULL && !dom->autofocus_closed && dom->nautofocus > 0 && d_delivery_active(dom);
}

void os64_dom_autofocus_drop(os64_dom_t *dom)
{
    if (dom != NULL) autofocus_empty(dom);
}

void os64_dom_autofocus_close(os64_dom_t *dom)
{
    if (dom == NULL) return;
    autofocus_empty(dom);
    dom->autofocus_closed = true;
}

static int autofocus_task(os64_dom_t *dom, JSContext *ctx, const void *arg, os64_js_outcome_t *outcome)
{
    return steps(dom, ctx, arg, !dom->focus_pointer, outcome);
}

/* HTML's flush autofocus candidates, from the host's walk over its
 * top-level document's list, for this binding's share: the host has
 * already asked the questions HTML asks of the top-level document and of
 * the candidate's ancestor documents. The first candidate still in the
 * window's tree with a focusable area (its own, or its shadow root's
 * delegate, as focus() finds it) is found (`*took`), the share emptied,
 * and the candidate focused as a script's focus() focuses, its ring shown
 * unless a press made the last focus; a candidate gone or not focusable is
 * passed over and let go. Whether this document already has a focused
 * element is not asked: HTML asks only the top-level document's. */
os64_js_status_t os64_dom_autofocus_flush(os64_dom_t *dom, bool *took, bool *ran, os64_js_outcome_t *outcome)
{
    if (took != NULL) *took = false;
    if (outcome == NULL) return OS64_JS_BAD_ARGUMENT;
    if (!door_open(dom, ran, outcome, false) || !os64_dom_autofocus_owed(dom)) return outcome->status;
    const os64_html_node_t *target = NULL;
    while (dom->nautofocus > 0 && target == NULL) {
        const os64_html_node_t *at = dom->autofocus[0];
        target = d_in_window_tree(dom, at) ? focus_target(dom, at, false) : NULL;
        if (target != NULL) os64_html_hold(dom->document, target);
        os64_html_release(dom->document, at);
        os64_memmove(&dom->autofocus[0], &dom->autofocus[1], (dom->nautofocus - 1) * sizeof(dom->autofocus[0]));
        dom->nautofocus--;
    }
    if (target == NULL) return outcome->status;
    if (took != NULL) *took = true;
    autofocus_empty(dom);
    os64_js_status_t status = in_task(dom, "focus", (FocusTask){autofocus_task, target}, ran, outcome);
    os64_html_release(dom->document, target);
    return status;
}

/* The mutation consumer, inside libhtml's listener, which may not change
 * the document: it takes an insertion's autofocus candidates, and notes a
 * CHILDREN change that took the focused element, or FOCUS_WITHIN's foot,
 * out of the tree, moved or not, holding the focused element it took (a
 * hold allocates nothing; a release could collect, so the fixup releases
 * it). */
void d_focus_changed(os64_dom_t *dom, const os64_html_change_t *change)
{
    if (change->kind != OS64_HTML_CHANGE_CHILDREN) return;
    if (change->nadded != 0) autofocus_inserted(dom, change);
    if (change->nremoved == 0) return;
    if (dom->focus_taken == NULL && taken(dom, dom->focused, change)) {
        os64_html_hold(dom->document, dom->focused);
        dom->focus_taken = dom->focused;
        dom->focus_removed = true;
    } else if (!dom->focus_removed && taken(dom, dom->focus_within, change)) {
        dom->focus_removed = true;
    }
}

/* What a noted removal owes: the focused element it took (or one moved
 * back in, Chrome's c15), let go with the bits cleared, then its blur and
 * focusout with no related target, inside the task the caller has open. An
 * exception already pending is set aside meanwhile; an uncatchable one
 * stops the events, the bits still written. A moved element back in the
 * tree is let go only while it is still the focus the removal took: a
 * focus made since (the steps let the taken one go then) keeps the focus
 * and its bits. */
void d_focus_fixup(os64_dom_t *dom, JSContext *ctx)
{
    if (!dom->focus_removed) return;
    dom->focus_removed = false;
    const os64_html_node_t *gone = dom->focus_gone, *was = dom->focus_taken;
    dom->focus_gone = dom->focus_taken = NULL;
    if (gone == NULL && dom->focused != NULL && dom->focused == was) {
        gone = dom->focused;
        dom->focused = NULL;
    }
    if (was != NULL) os64_html_release(dom->document, was);
    bits_clear_all(dom, gone);
    bits_relight(dom);
    if (gone == NULL) return;
    bool threw = JS_HasException(ctx);
    if (!threw || d_exception_catchable(ctx)) {
        JSValue pending = threw ? JS_GetException(ctx) : JS_UNDEFINED;
        /* No person's input lets this focus go, whatever task runs it. */
        bool person = dom->focus_person;
        dom->focus_person = false;
        int result = fire_focus(dom, ctx, gone, "blur", false, NULL, NULL);
        if (result == 0) (void)fire_focus(dom, ctx, gone, "focusout", true, NULL, NULL);
        dom->focus_person = person;
        if (dom->focused == NULL) ask(dom, gone, OS64_DOM_ACTIVATE_BLUR);
        if (threw) {
            if (JS_HasException(ctx)) JS_FreeValue(ctx, JS_GetException(ctx));
            JS_Throw(ctx, pending);
        }
    }
    os64_html_release(dom->document, gone);
}

static int fixup_task(os64_dom_t *dom, JSContext *ctx, const void *arg, os64_js_outcome_t *outcome)
{
    (void)arg; (void)outcome;
    d_focus_fixup(dom, ctx);
    return 0;
}

static int focus_lost(os64_dom_t *dom, JSContext *ctx, const void *arg, os64_js_outcome_t *outcome)
{
    (void)arg;
    return steps(dom, ctx, NULL, false, outcome);
}

/* ── THE FOCUS STEP (os64_dom_focus_step) ───────────────────────────── */

/* The host's style generation in `*generation`, and whether the step can
 * key on it: with no style provider nothing the step judges reads style
 * (shown() hides nothing), so 0 keys it; with a provider and no generation
 * there is nothing to key on, and the step judges every time. Style moves
 * without the document (a media query on a resize, a sheet's load, an
 * animation's or a transition's tick: Chrome's m14 blurs at the next
 * rendering update), so the document's version alone cannot key it. */
static bool style_now(os64_dom_t *dom, uint64_t *generation)
{
    *generation = 0;
    if (dom->text_style == NULL) return true;
    if (dom->style_generation == NULL) return false;
    *generation = dom->style_generation(dom->style_generation_opaque);
    return true;
}

/* At the rendering update: a removal no reactions pop answered is answered
 * here, and a focused element that stopped being focusable (disabled,
 * hidden, inert: Chrome's a01 to a03, m14) is let go through the steps,
 * its blur sent then and not before. One that stays has FOCUS_WITHIN
 * recorded again along the flat tree as it stands, which a slot, a slot's
 * name or an ancestor's new shadow root may have changed with no removal
 * of it (within_move: an unchanged chain writes nothing). All of it is
 * judged again only when the document moved beyond its state bits or the
 * style moved (style_now), so a still page, or one where only those bits
 * moved, costs a compare and the host's one number. */
os64_js_status_t os64_dom_focus_step(os64_dom_t *dom, bool *ran, os64_js_outcome_t *outcome)
{
    if (outcome == NULL) return OS64_JS_BAD_ARGUMENT;
    if (!door_open(dom, ran, outcome, false)) return outcome->status;
    if (dom->focus_removed) return in_task(dom, "blur", (FocusTask){fixup_task, NULL}, ran, outcome);
    uint64_t style;
    bool keyed = style_now(dom, &style);
    if (dom->focus_step_judged && os64_html_version_beyond_state(dom->document) == dom->focus_step_version &&
        style == dom->focus_step_style)
        return outcome->status;
    const os64_html_node_t *now = d_focus_now(dom);
    bool keep = now == NULL || d_focusable(dom, now, false);
    /* Read after the asking, which may have made the style current. */
    dom->focus_step_version = os64_html_version_beyond_state(dom->document);
    dom->focus_step_judged = keyed && style_now(dom, &dom->focus_step_style);
    if (keep && now != NULL) within_move(dom, now);
    if (keep) return outcome->status;
    return in_task(dom, "blur", (FocusTask){focus_lost, NULL}, ran, outcome);
}

/* The step's own tests, asked without judging or changing anything: what
 * it would answer or judge again, where its door is open (door_open). A
 * step that judges records what it judged, so this turns false after the
 * update that ran it, and with no element focused the step has nothing to
 * do. The focused element is read as kept, not through d_focus_now, which
 * lets one that left the tree go: its leaving moved the document's
 * version, which is owed by itself. */
bool os64_dom_focus_step_owed(os64_dom_t *dom)
{
    if (dom == NULL || !d_delivery_active(dom)) return false;
    if (dom->focus_removed) return true;
    if (dom->focused == NULL) return false;
    if (os64_html_version_beyond_state(dom->document) != dom->focus_step_version) return true;
    uint64_t style;
    return style_now(dom, &style) && (!dom->focus_step_judged || style != dom->focus_step_style);
}

void d_focus_drain(os64_dom_t *dom)
{
    if (dom->focused != NULL) os64_html_release(dom->document, dom->focused);
    if (dom->focus_gone != NULL) os64_html_release(dom->document, dom->focus_gone);
    if (dom->focus_taken != NULL) os64_html_release(dom->document, dom->focus_taken);
    for (size_t k = 0; k < dom->focus_chain_n; k++) os64_html_release(dom->document, dom->focus_chain[k]);
    d_free(dom, dom->focus_chain);
    d_free(dom, dom->focus_spare);
    dom->focus_chain = dom->focus_spare = NULL;
    dom->focus_chain_n = dom->focus_chain_cap = 0;
    dom->focused = dom->focus_gone = dom->focus_within = dom->focus_taken = NULL;
    dom->focus_removed = false;
    os64_dom_autofocus_close(dom);
}
