/* state_chain.c — a state bit along a flat-tree chain, and the record of
 * the nodes it was written on (internal.h's DStateChain; FOCUS.md § 6,
 * HOVER.md).
 *
 * FOCUS_WITHIN, HOVER and ACTIVE each stand on an element and its flat-tree
 * ancestors. The tree can change under a chain that stands (a slot removed,
 * an ancestor given a shadow root, a node adopted by another document), so
 * the nodes written are recorded and held, and what a move clears is the
 * record's, never what climbing the tree as it stands would find. */

#include "internal.h"

void d_state_write(const os64_html_node_t *node, uint8_t on, uint8_t off)
{
    if (node == NULL || node->kind != OS64_HTML_ELEMENT) return;
    uint8_t state = (uint8_t)((node->state & ~off) | on);
    if (state != node->state)
        (void)os64_html_set_state(os64_html_node_owner(node), (os64_html_node_t *)node, state);
}

/* A binding's storage is counted against it; a record a host holds for a
 * document with no binding (`dom` NULL) is the process's. */
static void *room(os64_dom_t *dom, size_t size)
{
    return dom != NULL ? d_alloc(dom, size) : os64_malloc(size);
}
static void unroom(os64_dom_t *dom, void *ptr)
{
    if (dom != NULL) d_free(dom, ptr);
    else os64_free(ptr);
}

/* Both buffers twice as long (16 entries the first time), the record and
 * the spare's first `spare_n` entries kept; false, nothing changed, when
 * the memory is refused. */
static bool grow(os64_dom_t *dom, DStateChain *c, size_t spare_n)
{
    size_t cap = c->cap != 0 ? c->cap * 2 : 16;
    const os64_html_node_t **nodes = room(dom, cap * sizeof(*nodes));
    const os64_html_node_t **spare = room(dom, cap * sizeof(*spare));
    if (nodes == NULL || spare == NULL) {
        unroom(dom, nodes);
        unroom(dom, spare);
        return false;
    }
    if (c->n != 0) os64_memcpy(nodes, c->nodes, c->n * sizeof(*nodes));
    if (spare_n != 0) os64_memcpy(spare, c->spare, spare_n * sizeof(*spare));
    unroom(dom, c->nodes);
    unroom(dom, c->spare);
    c->nodes = nodes;
    c->spare = spare;
    c->cap = cap;
    return true;
}

/* `node` added to the spare buffer; false when it could not grow. */
static bool push(os64_dom_t *dom, DStateChain *c, const os64_html_node_t *node, size_t *n)
{
    if (*n == c->cap && !grow(dom, c, *n)) return false;
    c->spare[(*n)++] = node;
    return true;
}
static bool in_spare(const DStateChain *c, const os64_html_node_t *node, size_t n)
{
    for (size_t k = 0; k < n; k++)
        if (c->spare[k] == node) return true;
    return false;
}

/* The flat-tree inclusive ancestors of `to` that are elements, foot first,
 * into the spare buffer, each `<label>` followed by its labelled control
 * where the record wants them; no node twice (a control can be inside its
 * label or, named by `for`, around it). False when it could not grow. */
static bool build(os64_dom_t *dom, const os64_html_document_t *doc, DStateChain *c, const os64_html_node_t *to,
                  size_t *n, size_t *controls)
{
    *n = *controls = 0;
    for (const os64_html_node_t *at = to; at != NULL; at = os64_html_flat_parent(doc, at)) {
        if (at->kind != OS64_HTML_ELEMENT || (*controls != 0 && in_spare(c, at, *n))) continue;
        if (!push(dom, c, at, n)) return false;
        const os64_html_node_t *control = c->labels ? d_label_control(at) : NULL;
        if (control == NULL || in_spare(c, control, *n)) continue;
        if (!push(dom, c, control, n)) return false;
        (*controls)++;
    }
    return true;
}

void d_state_chain_move(os64_dom_t *dom, const os64_html_document_t *doc, DStateChain *c,
                        const os64_html_node_t *to)
{
    uint64_t version = os64_html_version_beyond_state(doc);
    if (c->n != 0 ? d_state_chain_foot(c) == to && c->version == version : to == NULL) return;
    size_t n = 0, controls = 0;
    if (to != NULL && !build(dom, doc, c, to, &n, &controls)) n = controls = 0;
    const os64_html_node_t **old = c->nodes, **now = c->spare;
    size_t i = c->n, j = n;
    while (i > 0 && j > 0 && old[i - 1] == now[j - 1]) { i--; j--; }
    for (size_t k = 0; k < j; k++) {
        d_state_write(now[k], c->bit, 0);
        os64_html_hold(doc, now[k]);
    }
    for (size_t k = 0; k < i; k++) {
        bool kept = false;
        for (size_t m = 0; m < j && !kept; m++) kept = now[m] == old[k];
        if (!kept) d_state_write(old[k], 0, c->bit);
    }
    for (size_t k = 0; k < i; k++) os64_html_release(doc, old[k]);
    c->nodes = now;
    c->spare = old;
    c->n = n;
    c->controls = controls;
    c->version = version;
}

void d_state_chain_clear(const os64_html_document_t *doc, DStateChain *c)
{
    for (size_t k = 0; k < c->n; k++) d_state_write(c->nodes[k], 0, c->bit);
    for (size_t k = 0; k < c->n; k++) os64_html_release(doc, c->nodes[k]);
    c->n = c->controls = 0;
}

void d_state_chain_free(os64_dom_t *dom, const os64_html_document_t *doc, DStateChain *c)
{
    for (size_t k = 0; k < c->n; k++) os64_html_release(doc, c->nodes[k]);
    unroom(dom, c->nodes);
    unroom(dom, c->spare);
    c->nodes = c->spare = NULL;
    c->n = c->cap = c->controls = 0;
}

/* ── A DOCUMENT NO BINDING'S POINTER WRITES (dom/pointer.h) ─────────── */

struct os64_dom_pointer_bare {
    const os64_html_document_t *doc;
    DStateChain hover, active;
};

os64_dom_pointer_bare_t *os64_dom_pointer_bare_new(const os64_html_document_t *doc)
{
    os64_dom_pointer_bare_t *b = doc != NULL ? os64_malloc(sizeof(*b)) : NULL;
    if (b == NULL) return NULL;
    os64_memset(b, 0, sizeof(*b));
    b->doc = doc;
    b->hover = (DStateChain)D_HOVER_CHAIN;
    b->active = (DStateChain)D_ACTIVE_CHAIN;
    return b;
}

static void bare_move(os64_dom_pointer_bare_t *b, DStateChain *c, const os64_html_node_t *node)
{
    if (node != NULL && !os64_html_owns_node(b->doc, node)) return;
    d_state_chain_move(NULL, b->doc, c, node);
}
void os64_dom_pointer_bare_hover(os64_dom_pointer_bare_t *b, const os64_html_node_t *node)
{
    if (b != NULL) bare_move(b, &b->hover, node);
}
void os64_dom_pointer_bare_press(os64_dom_pointer_bare_t *b, const os64_html_node_t *node)
{
    if (b != NULL) bare_move(b, &b->active, node);
}
void os64_dom_pointer_bare_free(os64_dom_pointer_bare_t *b)
{
    if (b == NULL) return;
    d_state_chain_clear(b->doc, &b->hover);
    d_state_chain_clear(b->doc, &b->active);
    d_state_chain_free(NULL, b->doc, &b->hover);
    d_state_chain_free(NULL, b->doc, &b->active);
    os64_free(b);
}
