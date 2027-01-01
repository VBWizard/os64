#include "internal.h"

/* The verbs that change a document (html.h, DOM.md). Each validates
 * everything first and allocates everything second, so the links are only
 * touched by code that cannot fail. */

#define ELEMENT OS64_HTML_ELEMENT
#define TEXT OS64_HTML_TEXT
#define COMMENT OS64_HTML_COMMENT
#define PI OS64_HTML_PI
#define FRAGMENT OS64_HTML_FRAGMENT
#define DOCUMENT OS64_HTML_DOCUMENT
#define DOCTYPE OS64_HTML_DOCTYPE

static void say(int64_t *status, int64_t value)
{
    if (status)
        *status = value;
}

/* The parser charges for the walks it asks of this file (internal.h,
 * d_place); a verb's own are not counted, and it passes no counter. */
static void step(uint64_t *steps)
{
    if (steps)
        ++*steps;
}

/* UTF-8 as the Encoding Standard decodes it, and no NUL: what every string
 * already in the tree is, so that each is also a C string. */
bool d_text_ok(const char *s, size_t n)
{
    const unsigned char *u = (const unsigned char *)s;
    for (size_t i = 0; i < n;) {
        unsigned char lead = u[i++];
        if (lead == 0)
            return false;
        if (lead < 0x80)
            continue;
        unsigned need = lead >= 0xc2 && lead <= 0xdf   ? 1
                        : lead >= 0xe0 && lead <= 0xef ? 2
                        : lead >= 0xf0 && lead <= 0xf4 ? 3
                                                       : 0;
        if (!need || need > n - i)
            return false;
        for (unsigned k = 0; k < need; k++) {
            unsigned char b = u[i++];
            unsigned lo = k == 0 && lead == 0xe0 ? 0xa0 : k == 0 && lead == 0xf0 ? 0x90 : 0x80;
            unsigned hi = k == 0 && lead == 0xed ? 0x9f : k == 0 && lead == 0xf4 ? 0x8f : 0xbf;
            if (b < lo || b > hi)
                return false;
        }
    }
    return true;
}

/* Whether the C string `held` is exactly the `n` bytes at `s`, which hold no
 * NUL (d_text_ok). A held string that is NULL is the empty one. */
static bool same_bytes(const char *held, const char *s, size_t n)
{
    if (!held)
        return n == 0;
    for (size_t i = 0; i < n; i++)
        if (held[i] != s[i])
            return false;
    return held[n] == 0;
}

/* A template's contents hang off the template, and a shadow root off its
 * host, and neither has a parent. Each fragment remembers its owner, which
 * is what makes "is this node above that one" answerable across the
 * boundary. Which of the two it is, the owner says: its
 * `template_contents` or its `shadow_root` is the fragment. */
static HNode *host(const HNode *fragment)
{
    return fragment->kind == FRAGMENT ? (HNode *)*h_word(fragment) : NULL;
}
static HNode *above(const HNode *n)
{
    return n->parent ? n->parent : host(n);
}
static HNode *root_of(HNode *n, uint64_t *steps)
{
    while (n->parent) {
        n = n->parent;
        step(steps);
    }
    return n;
}
/* True of no node, and of a node whose current document belongs to d. */
static bool ours(const HDoc *d, const HNode *n)
{
    return !n || os64_html_owns_node(&d->pub, n);
}
/* Preorder over the tree `root` is the root of, as the DOM counts a tree: a
 * template's contents are no part of it, being a tree of their own. */
static HNode *next_in_tree(HNode *root, HNode *n)
{
    if (n->first_child)
        return n->first_child;
    for (; n != root; n = n->parent)
        if (n->next)
            return n->next;
    return NULL;
}
/* How far below its root a node is, a template's contents counted as the
 * template's children (h_depth_limit). */
static size_t depth_of(const HNode *n, uint64_t *steps)
{
    size_t depth = 0;
    for (;;) {
        step(steps);
        if (n->parent) {
            n = n->parent;
            depth++;
        } else if (host(n))
            n = host(n);
        else
            return depth;
    }
}
/* The fragment `n` owns that a walk of `n`'s subtree enters: its template
 * contents, or its shadow root when `every_root` or the root is clonable
 * (a clone copies a shadow tree only then). */
static HNode *owned(const HNode *n, bool every_root)
{
    if (n->template_contents)
        return n->template_contents;
    if (n->shadow_root && (every_root || (n->shadow_root->shadow & OS64_HTML_SHADOW_CLONABLE)))
        return n->shadow_root;
    return NULL;
}
/* Preorder over `root`'s subtree, a fragment `owned` answers before its
 * owner's children; `depth` follows by the same count as depth_of. No
 * recursion: a document may have been parsed with a `max_depth` no stack
 * could hold. */
static HNode *next_in(HNode *root, HNode *n, size_t *depth, bool every_root)
{
    HNode *own = owned(n, every_root);
    if (own && own->first_child) {
        ++*depth;
        return own->first_child;
    }
    if (n->first_child) {
        ++*depth;
        return n->first_child;
    }
    while (n != root) {
        if (n->next)
            return n->next;
        HNode *parent = n->parent;
        if (parent != root && host(parent)) {
            /* The fragment is done; its owner's own children are next, at
             * the depth the fragment's were. */
            HNode *owner = host(parent);
            if (owner->first_child)
                return owner->first_child;
            n = owner;
        } else
            n = parent;
        --*depth;
    }
    return NULL;
}
/* Lifetime walks include the contents fragment and the shadow root
 * themselves, since callers can hold those identities independently of
 * their owner and its children. An element has at most one of the two: a
 * template is no valid shadow host. */
static HNode *lifetime_next(HNode *root, HNode *n)
{
    if (n->template_contents)
        return n->template_contents;
    if (n->shadow_root)
        return n->shadow_root;
    if (n->first_child)
        return n->first_child;
    while (n != root) {
        if (n->next)
            return n->next;
        HNode *up = above(n);
        if (host(n) && up->first_child)
            return up->first_child;
        n = up;
    }
    return NULL;
}
/* Held units need no polling. Only ready units and units awaiting pins
 * are linked; both queues permit constant-time cancellation on reinsertion. */
#ifdef HTML_RECLAIM_TEST
size_t h_reclaim_visits;
#define RECLAIM_VISIT() (h_reclaim_visits++)
#else
#define RECLAIM_VISIT() ((void)0)
#endif
static void unqueue(HDoc *d, HNode *n)
{
    d = d_lifetime(d);
    HMeta *m = h_meta(n);
    if (!(m->flags & H_NODE_QUEUED))
        return;
    HNode **head = (m->flags & H_NODE_WAIT) ? &d->waiting_nodes : &d->pending_nodes;
    if (m->pending_prev)
        h_meta(m->pending_prev)->pending_next = m->pending_next;
    else
        *head = m->pending_next;
    if (m->pending_next)
        h_meta(m->pending_next)->pending_prev = m->pending_prev;
    m->pending_next = m->pending_prev = NULL;
    m->flags &= ~(H_NODE_QUEUED | H_NODE_WAIT);
}
static void queue(HDoc *d, HNode *n, bool wait)
{
    d = d_lifetime(d);
    HMeta *m = h_meta(n);
    unqueue(d, n);
    HNode **head = wait ? &d->waiting_nodes : &d->pending_nodes;
    m->pending_next = *head;
    if (*head)
        h_meta(*head)->pending_prev = n;
    *head = n;
    m->flags |= H_NODE_QUEUED | (wait ? H_NODE_WAIT : 0);
}
static void unit_changed(HDoc *d, HNode *root)
{
    d = d_lifetime(d);
    HMeta *m = h_meta(root);
    if (!(m->flags & H_NODE_PENDING))
        return;
    if (m->unit_holds) {
        unqueue(d, root);
        m->flags &= ~(H_NODE_FRESH | H_NODE_RETIRED);
    } else if (!(m->flags & H_NODE_QUEUED))
        queue(d, root, false);
}
static HNode *unit_root(const HNode *n)
{
    while (above(n)) {
        RECLAIM_VISIT();
        n = above(n);
    }
    return (HNode *)n;
}
static size_t subtree_holds(HNode *root)
{
    if (h_meta(root)->flags & H_NODE_PENDING)
        return h_meta(root)->unit_holds;
    size_t count = 0;
    for (HNode *n = root; n; n = lifetime_next(root, n)) {
        RECLAIM_VISIT();
        size_t holds = (size_t)h_meta(n)->holds + h_meta(n)->parser_refs;
        if (holds > SIZE_MAX - count)
            d_fatal("libhtml: unit hold count overflow\n");
        count += holds;
    }
    return count;
}
void d_ref(HDoc *d, const HNode *n, bool parser, bool add)
{
    d = d_lifetime(d);
    HMeta *m = h_meta(n);
    uint32_t count = parser ? m->parser_refs : m->holds;
    if (add ? count == (parser ? UINT16_MAX : UINT32_MAX) : !count)
        d_fatal("libhtml: node reference count overflow or underflow\n");
    HNode *root = d->pending_units ? unit_root(n) : NULL;
    HMeta *unit = root ? h_meta(root) : NULL;
    if (unit && (unit->flags & H_NODE_PENDING)) {
        if (add ? unit->unit_holds == SIZE_MAX : !unit->unit_holds)
            d_fatal("libhtml: unit reference count overflow or underflow\n");
        if (add) unit->unit_holds++; else unit->unit_holds--;
        unit_changed(d, root);
    }
    if (parser) {
        if (add) m->parser_refs++; else m->parser_refs--;
    } else {
        if (add) m->holds++; else m->holds--;
    }
}
void d_detached(HDoc *d, HNode *n)
{
    d = d_lifetime(d);
    if (!n || above(n))
        return;
    HMeta *m = h_meta(n);
    if (!(m->flags & H_NODE_PENDING)) {
        m->unit_holds = subtree_holds(n);
        m->flags |= H_NODE_PENDING;
        d->pending_units++;
    }
    m->stamp = d_epoch(d);
    m->flags = (m->flags & ~H_NODE_RETIRED) | H_NODE_FRESH;
    unit_changed(d, n);
}
/* Link accounting happens before pointer changes. A verb may split or join
 * retained units, including across a template's host edge; collection waits
 * until its links and form-owner records have reached a stable boundary. */
void d_unlinking(HDoc *d, HNode *n)
{
    d = d_lifetime(d);
    if (!d->pending_units || !n->parent)
        return;
    HNode *root = unit_root(n);
    HMeta *m = h_meta(root);
    if (m->flags & H_NODE_PENDING) {
        size_t count = subtree_holds(n);
        if (count > m->unit_holds)
            d_fatal("libhtml: unlink unit hold count underflow\n");
        m->unit_holds -= count;
        unit_changed(d, root);
    }
}
void d_linking(HDoc *d, HNode *parent, HNode *n)
{
    d = d_lifetime(d);
    if (!d->pending_units)
        return;
    HNode *root = unit_root(parent);
    HMeta *unit = h_meta(root), *m = h_meta(n);
    if (unit->flags & H_NODE_PENDING) {
        size_t count = subtree_holds(n);
        if (count > SIZE_MAX - unit->unit_holds)
            d_fatal("libhtml: link unit hold count overflow\n");
        unit->unit_holds += count;
        unit_changed(d, root);
    }
    if (m->flags & H_NODE_PENDING) {
        unqueue(d, n);
        m->flags &= ~(H_NODE_PENDING | H_NODE_FRESH | H_NODE_RETIRED);
        m->unit_holds = 0;
        d->pending_units--;
    }
}
/* Form-owner edges are within DOM trees, including separate template trees.
 * Verify both directions before freeing nodes: an incoming external record
 * would otherwise become a dangling pointer. The zero-record gate keeps
 * ordinary fragment churn from walking the document's retained allocations. */
static void assert_records(HDoc *d)
{
    if (!d->records)
        return;
    size_t count = 0;
    for (HDoc *arena = d->group ? d->group->first : d; arena;
         arena = d->group ? arena->group_next : NULL)
    for (HNode *n = arena->live_nodes; n; n = h_meta(n)->live_next)
        if (d_node_document_owner(n) == d && n->form_owner) {
            if (!os64_html_owns_node(&d->pub, n->form_owner) ||
                root_of(n, NULL) != root_of(n->form_owner, NULL))
                d_fatal("libhtml: form-owner record crosses a reclaimed tree edge\n");
            count++;
        }
    if (count != d->records)
        d_fatal("libhtml: form-owner record count mismatch\n");
}
void os64_html_census(const os64_html_document_t *doc, os64_html_census_t *out)
{
    *out = (os64_html_census_t){0};
    if (doc == NULL)
        return;
    HDoc *d = (HDoc *)doc;
    out->templates_kept = d->templates_kept;
    for (HDoc *arena = d->group ? d->group->first : d; arena; arena = d->group ? arena->group_next : NULL) {
        for (HNode *n = arena->live_nodes; n; n = h_meta(n)->live_next) {
            if (d_node_document_owner(n) != d)
                continue;
            bool hosted = false;
            const HNode *r = n;
            while (above(r)) {
                if (!r->parent)
                    hosted = true;
                r = above(r);
            }
            const HMeta *u = h_meta(r);
            size_t *nodes, *elements;
            if (r == (const HNode *)d->pub.document) {
                nodes = hosted ? &out->nodes.hosted : &out->nodes.connected;
                elements = hosted ? &out->elements.hosted : &out->elements.connected;
            } else if (r->kind == DOCUMENT) {
                nodes = &out->nodes.documents;
                elements = &out->elements.documents;
            } else if (u->flags & H_NODE_PENDING) {
                nodes = u->unit_holds ? &out->nodes.held : &out->nodes.pinned;
                elements = u->unit_holds ? &out->elements.held : &out->elements.pinned;
            } else {
                nodes = &out->nodes.unattached;
                elements = &out->elements.unattached;
            }
            ++*nodes;
            if (n->kind == ELEMENT)
                ++*elements;
        }
        for (HNode *f = arena == d ? arena->free_nodes : NULL; f; f = f->next)
            out->free_slots++;
    }
}
static void node_free(HDoc *d, HNode *n)
{
    d = h_meta(n)->allocation_owner;
    HMeta *m = h_meta(n);
    /* The owner of the node's document keeps three counts, and is found
     * through the document node, which is read only for a node one of them
     * counts. That node is still live: d_collect frees a round's other
     * units before its document units, and keeps a document unit that a
     * waiting unit names. */
    HDoc *document = n->form_owner || d_form_input(n) || d_iframe(n) ? d_node_document_owner(n) : NULL;
    if (n->form_owner) {
        if (!document->records)
            d_fatal("libhtml: form-owner record count underflow\n");
        document->records--;
    }
    if (d_form_input(n)) {
        if (!document->form_inputs)
            d_fatal("libhtml: explicit input count underflow\n");
        document->form_inputs--;
    }
    if (d_iframe(n)) {
        if (!document->iframes)
            d_fatal("libhtml: iframe count underflow\n");
        document->iframes--;
    }
    if (n->kind == ELEMENT && (*h_word(n) & H_ATTRS_PRIVATE))
        for (HAttr *a = n->attrs, *next; a; a = next) {
            next = a->next;
            h_free(d, a);
        }
    if ((n->kind == TEXT || n->kind == COMMENT || n->kind == PI) && *h_word(n))
        h_free(d, (char *)n->text);
    if (m->live_prev)
        h_meta(m->live_prev)->live_next = m->live_next;
    else
        d->live_nodes = m->live_next;
    if (m->live_next)
        h_meta(m->live_next)->live_prev = m->live_prev;
    d->pub.node_count--;
    if (m->flags & H_NODE_PACKED)
        h_free(d, n);
    else {
        unsigned char *bytes = (unsigned char *)n;
        for (size_t i = 0; i < sizeof(*n) + sizeof(*m); i++)
            bytes[i] = 0;
        n->next = d->free_nodes;
        d->free_nodes = n;
        h_slot_poison(n);
    }
}
void d_node_free(HDoc *d, HNode *n) { node_free(d, n); }
static void subtree_free(HDoc *d, HNode *root)
{
    for (HDoc *member = d->group ? d->group->first : d; member;
         member = d->group ? member->group_next : NULL) assert_records(member);
    HNode *n = root;
    for (;;) {
        HNode *own = owned(n, true);
        if (own) {
            n = own;
            continue;
        }
        if (n->first_child) {
            n = n->first_child;
            continue;
        }
        bool done = n == root;
        HNode *up = above(n);
        if (host(n) && up->template_contents == n)
            up->template_contents = NULL;
        else if (host(n)) {
            up->shadow_root = NULL;
            h_slots_forget(d_node_document_owner(n), n);
        } else
            h_unlink(d, n);
        node_free(d, n);
        if (done)
            break;
        n = up;
    }
}
/* Whether a waiting unit names `document` as its document node. */
static bool names_waiting(const HDoc *d, const HNode *document)
{
    for (const HNode *w = d->waiting_nodes; w; w = h_meta(w)->pending_next)
        if (h_meta(w)->document == document)
            return true;
    return false;
}
/* A ready unit is judged by the document that owns it (d_retirement_held),
 * which is found through its document node, and that node can be a unit of
 * its own (an abandoned arrival's html element beside its document, core.c,
 * release). So every unit of a round is judged before any is freed; a
 * round's other units are freed before its document units, since freeing a
 * node can read its document node (node_free); and a document unit that a
 * waiting unit names waits too: a unit that waits is judged again at every
 * release. */
void d_collect(HDoc *d)
{
    d = d_lifetime(d);
    while (d->pending_nodes) {
        HNode *doomed = NULL;
        while (d->pending_nodes) {
            RECLAIM_VISIT();
            HNode *n = d->pending_nodes;
            HMeta *m = h_meta(n);
            unqueue(d, n);
            if (above(n) || m->unit_holds)
                d_fatal("libhtml: invalid ready unit\n");
            if (!(m->flags & H_NODE_RETIRED)) {
                /* Pins acquired while held may borrow this unit's current bytes.
                 * Protect them without changing the visible content version. */
                if (!(m->flags & H_NODE_FRESH)) {
                    if (d_epoch(d) == UINT64_MAX)
                        d_fatal("libhtml: subtree retirement version overflow\n");
                    m->stamp = d_epoch(d) + 1;
                }
                m->flags = (m->flags & ~H_NODE_FRESH) | H_NODE_RETIRED;
            }
            if (d_retirement_held(d_node_document_owner(n), m->stamp))
                queue(d, n, true);
            else {
                m->flags &= ~(H_NODE_PENDING | H_NODE_FRESH | H_NODE_RETIRED);
                d->pending_units--;
                m->pending_next = doomed;
                doomed = n;
            }
        }
        HNode *documents = NULL;
        while (doomed) {
            HNode *n = doomed;
            HMeta *m = h_meta(n);
            doomed = m->pending_next;
            m->pending_next = NULL;
            if (n->kind == DOCUMENT) {
                m->pending_next = documents;
                documents = n;
            } else
                subtree_free(d, n);
        }
        while (documents) {
            HNode *n = documents;
            HMeta *m = h_meta(n);
            documents = m->pending_next;
            m->pending_next = NULL;
            if (names_waiting(d, n)) {
                m->flags |= H_NODE_PENDING | H_NODE_RETIRED;
                d->pending_units++;
                queue(d, n, true);
            } else
                subtree_free(d, n);
        }
    }
}
void d_unpin_collect(HDoc *d)
{
    d = d_lifetime(d);
    for (HNode *n = d->waiting_nodes, *next; n; n = next) {
        next = h_meta(n)->pending_next;
        if (!d_retirement_held(d_node_document_owner(n), h_meta(n)->stamp))
            queue(d, n, false);
    }
    d_collect(d);
}
size_t d_pending_bytes(const HDoc *d)
{
    size_t bytes = 0;
    for (HNode *root = d->group ? d->group->first->waiting_nodes : d->waiting_nodes; root; root = h_meta(root)->pending_next)
        for (HNode *n = root; n; n = lifetime_next(root, n))
            bytes += d_owned_bytes(d, n);
    return bytes;
}

/* How far below `root` its deepest node is, every shadow tree counted: a
 * shadow tree renders below its host, so an insertion's depth is bounded
 * through it. A clone that leaves a deep tree behind is held to it too. */
static size_t height_of(HNode *root, uint64_t *steps)
{
    size_t depth = 0, deepest = 0;
    for (HNode *n = root; n; n = next_in(root, n, &depth, true)) {
        step(steps);
        if (depth > deepest)
            deepest = depth;
    }
    return deepest;
}

static bool is_html(const HNode *n, os64_html_tag_t tag)
{
    return n->kind == ELEMENT && n->ns == OS64_HTML_NS_HTML && n->tag == tag;
}
static HNode *child_of_kind(const HNode *parent, os64_html_node_kind_t kind, const HNode *except,
                            uint64_t *steps)
{
    for (HNode *c = parent->first_child; c; c = c->next) {
        step(steps);
        if (c->kind == kind && c != except)
            return c;
    }
    return NULL;
}
static bool kind_follows(const HNode *child, os64_html_node_kind_t kind, uint64_t *steps)
{
    for (const HNode *c = child ? child->next : NULL; c; c = c->next) {
        step(steps);
        if (c->kind == kind)
            return true;
    }
    return false;
}
static bool kind_precedes(const HNode *child, os64_html_node_kind_t kind, uint64_t *steps)
{
    for (const HNode *c = child ? child->prev : NULL; c; c = c->prev) {
        step(steps);
        if (c->kind == kind)
            return true;
    }
    return false;
}

/* Whether `d` has a reopen parser made and neither promoted nor released
 * (its `arrival`, os64_html_parser_for_reopen). Its host is
 * emptying the arena's document for the parse to build again
 * (document.open()'s "replace all with null"), so the document may lose
 * its element until the promote or the release: `landmarks` then names the
 * reopen's own html element, unlinked, as the promote will, and a release
 * seats it (core.c, release). */
static bool reopening(const HDoc *d)
{
    return d->arrival && d->arrival->reopen;
}

/* The DOM Standard's "ensure pre-insertion validity", and with `replacing`
 * its twin inside "replace", where `child` is the node being replaced. Then
 * the rules that are this library's own: an HTML document keeps its
 * `html` element (except while it is reopening, above), and the tree stays as
 * shallow as a parse would keep it. */
static int64_t may_insert(HDoc *d, HNode *parent, HNode *node, HNode *child, bool replacing,
                          uint64_t *steps)
{
    if (!parent || !node || (replacing && !child) || !ours(d, parent) || !d_group_contains(d, h_meta(node)->allocation_owner) ||
        !ours(d, child))
        return OS64_HTML_BAD_ARGUMENT;
    if (parent->kind != DOCUMENT && parent->kind != FRAGMENT && parent->kind != ELEMENT)
        return OS64_HTML_HIERARCHY;
    for (const HNode *a = parent; a; a = above(a)) {
        step(steps);
        if (a == node)
            return OS64_HTML_HIERARCHY;
    }
    if (child && child->parent != parent)
        return OS64_HTML_NOT_FOUND;
    if (node->kind == DOCUMENT)
        return OS64_HTML_HIERARCHY;
    if ((node->kind == TEXT && parent->kind == DOCUMENT) ||
        (node->kind == DOCTYPE && parent->kind != DOCUMENT))
        return OS64_HTML_HIERARCHY;

    const HNode *element = node->kind == ELEMENT ? node : NULL;
    if (parent->kind == DOCUMENT) {
        const HNode *spared = replacing ? child : NULL;
        if (node->kind == FRAGMENT) {
            element = child_of_kind(node, ELEMENT, NULL, steps);
            if (child_of_kind(node, TEXT, NULL, steps) ||
                (element && child_of_kind(node, ELEMENT, element, steps)))
                return OS64_HTML_HIERARCHY;
        }
        if (element) {
            if (child_of_kind(parent, ELEMENT, spared, steps) || kind_follows(child, DOCTYPE, steps) ||
                (!replacing && child && child->kind == DOCTYPE))
                return OS64_HTML_HIERARCHY;
        } else if (node->kind == DOCTYPE) {
            if (child_of_kind(parent, DOCTYPE, spared, steps) ||
                kind_precedes(child, ELEMENT, steps) ||
                (!replacing && !child && child_of_kind(parent, ELEMENT, NULL, steps)))
                return OS64_HTML_HIERARCHY;
        }
    }

    if (!d->pub.is_xml && parent == d->pub.document) {
        if (element && !is_html(element, OS64_HTML_TAG_HTML))
            return OS64_HTML_ROOT_REQUIRED;
        /* Replacing the html element with anything that brings no element. */
        if (replacing && child->kind == ELEMENT && !element && !reopening(d))
            return OS64_HTML_ROOT_REQUIRED;
    }
    HDoc *source = d_node_document_owner(node);
    if (!source->pub.is_xml && node->parent == source->pub.document && node->kind == ELEMENT &&
        parent != source->pub.document && !reopening(source))
        return OS64_HTML_ROOT_REQUIRED;     /* moving the html element out of the document */

    size_t under = depth_of(parent, steps) + 1, limit = h_depth_limit(d);
    for (HNode *c = node->kind == FRAGMENT ? node->first_child : node; c;
         c = node->kind == FRAGMENT ? c->next : NULL) {
        size_t height = height_of(c, steps);
        if (under > limit || height > limit - under)
            return OS64_HTML_TOO_DEEP;
    }
    return OS64_HTML_OK;
}

/* The landmarks consumers start from, by their definitions: the document's
 * element, and its first `head` and `body` children. */
static void landmarks(HDoc *d, uint64_t *steps)
{
    if (d->pub.is_xml) {
        d->pub.html = d->pub.head = d->pub.body = NULL;
        return;
    }
    HNode *html = child_of_kind(d->pub.document, ELEMENT, NULL, steps);
    if (html)
        d->pub.html = html;
    else if (reopening(d))
        d->pub.html = d->arrival->html;
    d->pub.head = d->pub.body = NULL;
    for (HNode *c = d->pub.html->first_child; c; c = c->next) {
        step(steps);
        if (!d->pub.head && is_html(c, OS64_HTML_TAG_HEAD))
            d->pub.head = c;
        if (!d->pub.body && is_html(c, OS64_HTML_TAG_BODY))
            d->pub.body = c;
    }
}
static bool is_landmark_parent(const HDoc *d, const HNode *n)
{
    return n == d->pub.document || n == d->pub.html;
}

/* "Reset the form owner", for the half of a move that takes a node out of
 * its tree: a control and its form that are now in different trees are no
 * longer tied, whichever of the two moved. `moved` is detached already, so
 * it is the root of everything in it.
 *
 * Both walks stay out of template contents. What lies in a template's
 * contents is in the tree those contents are the root of, before the move
 * and after it, so a control and its form in there are parted by nothing
 * that happens to the template. */
static void forget_owner(HDoc *d, HNode *control)
{
    control->form_owner = NULL;
    d->records--;
}
static void split_records(HDoc *d, HNode *moved, HNode *left_behind, uint64_t *steps)
{
    if (!d->records)
        return;
    bool carries_form = false;
    for (HNode *n = moved; n; n = next_in_tree(moved, n)) {
        step(steps);
        if (is_html(n, OS64_HTML_TAG_FORM))
            carries_form = true;
        if (n->form_owner && root_of(n->form_owner, steps) != moved)
            forget_owner(d, n);
    }
    if (!carries_form || !d->records)
        return;
    for (HNode *n = left_behind; n; n = next_in_tree(left_behind, n)) {
        step(steps);
        if (n->form_owner && root_of(n->form_owner, steps) == moved)
            forget_owner(d, n);
    }
}
static void take_out(HDoc *d, HNode *node, uint64_t *steps)
{
    if (!node->parent)
        return;
    HNode *left_behind = root_of(node->parent, steps);
    h_detach(d, node);
    split_records(d, node, left_behind, steps);
}
/* A verb moved a node. A parser still building the document checks each
 * link it makes from then on (internal.h, HDoc.disturbed). */
static void moved(HDoc *d)
{
    d_version_advance(d);
    d->disturbed = true;
}

/* The log owns identity holds without collecting while a verb is midway
 * through its links. Stable reader boundaries and the verbs collect them. */
struct HChange {
    os64_html_change_entry_t entry;
    size_t bytes;
    HChange *prev;              /* the entry before it in the log, for log_merge's unlink */
};
static void log_index_drop(HDoc *d, const HChange *c);
static void log_index_clear(HDoc *d);
struct os64_html_reader {
    HDoc *doc;
    os64_html_reader_t *next;
    uint64_t version;
};
size_t d_retention_readers(const HDoc *d, size_t limit, bool *complete)
{
    const os64_html_reader_t *reader = d->readers;
    size_t seen = 0;
    while (reader && seen < limit) {
        seen++;
        reader = reader->next;
    }
    *complete = reader == NULL;
    return seen;
}
static void log_ref(HDoc *d, const HNode *node, bool add)
{
    if (node) d_ref(d, node, false, add);
}
static void log_refs(HDoc *d, const os64_html_change_entry_t *e, bool add)
{
    log_ref(d, e->target, add);
    log_ref(d, e->previous_sibling, add);
    log_ref(d, e->next_sibling, add);
    for (size_t i = 0; i < e->nadded; ++i) log_ref(d, e->added[i], add);
    for (size_t i = 0; i < e->nremoved; ++i) log_ref(d, e->removed[i], add);
}
/* THE SPARES (HDoc.log_spares): a plain entry, one with no names and no
 * node arrays, is all an HChange and nothing after it, so one the log lets
 * go of serves the next plain change as it is. */
#define LOG_SPARES 32
static bool log_plain(const os64_html_change_entry_t *e)
{
    return e->nadded == 0 && e->nremoved == 0 && !e->attr_name && !e->attr_ns && !e->attr_local;
}
static void log_let_go(HDoc *d, HChange *c)
{
    if (d->log_nspares < LOG_SPARES && log_plain(&c->entry)) {
        c->prev = d->log_spares;
        d->log_spares = c;
        d->log_nspares++;
        return;
    }
    h_free(d, c);
}
static HChange *log_spare_take(HDoc *d)
{
    HChange *c = d->log_spares;
    if (!c) return NULL;
    d->log_spares = c->prev;
    d->log_nspares--;
    // log_change writes every field of the entry but its link.
    c->entry.next = NULL;
    c->prev = NULL;
    return c;
}
static void log_spares_free(HDoc *d)
{
    while (d->log_spares) {
        HChange *c = d->log_spares;
        d->log_spares = c->prev;
        h_free(d, c);
    }
    d->log_nspares = 0;
}
static void log_drop(HDoc *d)
{
    HChange *c = d->log_head;
    if (!c) return;
    log_index_drop(d, c);
    d->log_head = (HChange *)c->entry.next;
    if (d->log_head) {
        d->log_head->prev = NULL;
    } else {
        // An empty log has nothing to index, and the index may grow again.
        d->log_tail = NULL;
        log_index_clear(d);
        d->log_index_broken = false;
    }
    if (d->log_barrier == c) d->log_barrier = NULL;
    if (c->entry.version > d->log_floor) d->log_floor = c->entry.version;
    d->log_bytes -= c->bytes;
    log_refs(d, &c->entry, false);
    log_let_go(d, c);
}
/* A reader whose version is below the floor is LOST: its next read answers
 * -1 whatever the log holds, so it holds nothing back. The entries are kept
 * for the readers that are not lost, and none are kept for none. */
static bool log_reader_lost(const HDoc *d, const os64_html_reader_t *r)
{
    return r->version < d->log_floor;
}
static bool log_any_reader(const HDoc *d)
{
    for (const os64_html_reader_t *r = d->readers; r; r = r->next)
        if (!log_reader_lost(d, r)) return true;
    return false;
}
static void log_prune(HDoc *d)
{
    uint64_t oldest = d->version;
    for (os64_html_reader_t *r = d->readers; r; r = r->next)
        if (!log_reader_lost(d, r) && r->version < oldest) oldest = r->version;
    while (d->log_head && d->log_head->entry.version <= oldest) log_drop(d);
}
static size_t log_limit(const HDoc *d)
{
    return d->log_limited ? d->log_limit : d->budget / 16;
}
static void log_lost(HDoc *d)
{
    while (d->log_head) log_drop(d);
    d->log_floor = d->version;
}
os64_html_reader_t *os64_html_reader_new(os64_html_document_t *doc, uint64_t version)
{
    HDoc *d = (HDoc *)doc;
    if (!d || version > d->version) return NULL;
    int64_t why = OS64_HTML_OK;
    os64_html_reader_t *r = d_alloc(d, sizeof(*r), &why);
    if (!r) return NULL;
    if (!d->readers) d->log_floor = d->version;
    r->doc = d; r->version = version; r->next = d->readers; d->readers = r;
    return r;
}
void os64_html_reader_free(os64_html_reader_t *r)
{
    if (!r) return;
    HDoc *d = r->doc;
    os64_html_reader_t **at = &d->readers;
    while (*at && *at != r) at = &(*at)->next;
    if (!*at) d_fatal("libhtml: change reader is not registered\n");
    *at = r->next;
    h_free(d, r);
    log_prune(d);
    if (!d->readers) log_spares_free(d);
    d_collect(d);
}
int64_t os64_html_changes(os64_html_reader_t *r, const os64_html_change_entry_t **out)
{
    if (out) *out = NULL;
    if (!r || !out) return -1;
    HDoc *d = r->doc;
    log_prune(d);
    int64_t count = 0;
    if (r->version < d->log_floor) count = -1;
    else for (HChange *c = d->log_head; c; c = (HChange *)c->entry.next) {
        if (c->entry.version <= r->version) continue;
        if (!*out) *out = &c->entry;
        ++count;
    }
    r->version = d->version;
    d_collect(d);
    return count;
}
void os64_html_changes_limit(os64_html_document_t *doc, size_t bytes)
{
    HDoc *d = (HDoc *)doc;
    if (!d) return;
    d->log_limited = true; d->log_limit = bytes;
    while (d->log_head && d->log_bytes > bytes) log_drop(d);
    d_collect(d);
}
size_t os64_html_changes_bytes(const os64_html_document_t *doc)
{
    return doc ? ((const HDoc *)doc)->log_bytes : 0;
}

/* WHO HOLDS THE DETACHED (os64_html_holders): the held units' roots,
 * sorted, each with what is counted against it. */
typedef struct {
    const HNode *root;
    size_t log_refs, nodes, elements;
    bool marked;
} HolderUnit;

static void holder_units_sort(HolderUnit *u, size_t n)
{
    for (size_t gap = n / 2; gap > 0; gap /= 2)
        for (size_t i = gap; i < n; i++)
            for (size_t j = i; j >= gap && (uintptr_t)u[j - gap].root > (uintptr_t)u[j].root; j -= gap) {
                HolderUnit t = u[j];
                u[j] = u[j - gap];
                u[j - gap] = t;
            }
}

/* The held unit whose root `node`'s unit root is, or NULL: one of `d`'s
 * nodes in a detached unit something holds. */
static HolderUnit *holder_unit_of(const HDoc *d, HolderUnit *u, size_t n, const HNode *node)
{
    if (node == NULL || d_node_document_owner(node) != d)
        return NULL;
    const HNode *r = node;
    while (above(r))
        r = above(r);
    size_t lo = 0, hi = n;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if ((uintptr_t)u[mid].root < (uintptr_t)r)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo < n && u[lo].root == r ? &u[lo] : NULL;
}

static void holder_log_ref(const HDoc *d, HolderUnit *u, size_t n, const HNode *node)
{
    HolderUnit *unit = holder_unit_of(d, u, n, node);
    if (unit != NULL)
        unit->log_refs++;
}

void os64_html_holders(const os64_html_document_t *doc, const os64_html_node_t *const *marked, size_t nmarked,
                       os64_html_holders_t *out)
{
    *out = (os64_html_holders_t){0};
    if (doc == NULL)
        return;
    const HDoc *d = (const HDoc *)doc;
    for (const os64_html_reader_t *r = d->readers; r; r = r->next) {
        out->readers++;
        if (log_reader_lost(d, r))
            out->lost_readers++;
        else if (d->version - r->version > out->oldest_lag)
            out->oldest_lag = d->version - r->version;
    }
    for (const HChange *c = d->log_head; c; c = (const HChange *)c->entry.next)
        out->log_entries++;
    out->log_bytes = d->log_bytes;
    // The held units' roots first: a unit's root is detached (nothing
    // above it), not a document, and its unit holds something.
    size_t n = 0;
    for (const HDoc *arena = d->group ? d->group->first : d; arena; arena = d->group ? arena->group_next : NULL)
        for (const HNode *x = arena->live_nodes; x; x = h_meta(x)->live_next)
            if (d_node_document_owner(x) == d && !above(x) && x->kind != DOCUMENT &&
                (h_meta(x)->flags & H_NODE_PENDING) && h_meta(x)->unit_holds)
                n++;
    if (n == 0)
        return;
    HolderUnit *u = os64_malloc(n * sizeof(*u));
    if (u == NULL) {
        out->short_of_memory = true;
        return;
    }
    size_t k = 0;
    for (const HDoc *arena = d->group ? d->group->first : d; arena; arena = d->group ? arena->group_next : NULL)
        for (const HNode *x = arena->live_nodes; x && k < n; x = h_meta(x)->live_next)
            if (d_node_document_owner(x) == d && !above(x) && x->kind != DOCUMENT &&
                (h_meta(x)->flags & H_NODE_PENDING) && h_meta(x)->unit_holds)
                u[k++] = (HolderUnit){x, 0, 0, 0, false};
    holder_units_sort(u, k);
    for (const HDoc *arena = d->group ? d->group->first : d; arena; arena = d->group ? arena->group_next : NULL)
        for (const HNode *x = arena->live_nodes; x; x = h_meta(x)->live_next) {
            HolderUnit *unit = holder_unit_of(d, u, k, x);
            if (unit != NULL) {
                unit->nodes++;
                unit->elements += x->kind == ELEMENT;
            }
        }
    // Each reference the log keeps, as log_refs takes them.
    for (const HChange *c = d->log_head; c; c = (const HChange *)c->entry.next) {
        const os64_html_change_entry_t *e = &c->entry;
        holder_log_ref(d, u, k, e->target);
        holder_log_ref(d, u, k, e->previous_sibling);
        holder_log_ref(d, u, k, e->next_sibling);
        for (size_t i = 0; i < e->nadded; ++i)
            holder_log_ref(d, u, k, e->added[i]);
        for (size_t i = 0; i < e->nremoved; ++i)
            holder_log_ref(d, u, k, e->removed[i]);
    }
    for (size_t i = 0; i < nmarked; i++) {
        HolderUnit *unit = holder_unit_of(d, u, k, marked[i]);
        if (unit != NULL)
            unit->marked = true;
    }
    for (size_t i = 0; i < k; i++) {
        os64_html_holders_part_t *part = u[i].marked ? &out->marked
                                         : u[i].log_refs >= h_meta(u[i].root)->unit_holds ? &out->log_only
                                                                                          : &out->other;
        part->units++;
        part->nodes += u[i].nodes;
        part->elements += u[i].elements;
    }
    os64_free(u);
}
static char *log_string(char **at, const char *s)
{
    if (!s) return NULL;
    size_t n = h_len(s) + 1;
    char *result = *at;
    for (size_t i = 0; i < n; ++i) result[i] = s[i];
    *at += n;
    return result;
}
/* MERGING. An attribute set again, a text replaced again, or the same state
 * bits moved again, says nothing a reader of invalidations needs the first
 * entry for: the entry already in the log for the same target (and, for an
 * attribute, the same name; for a state, the same `state_moved`) is
 * superseded by an entry at the tail with the new version. It is
 * sound because an entry carries no value (the log keeps no old value, text
 * or state), so no reader of the log can see an intermediate one: the newest
 * entry says everything the earlier one did. What must hear every change
 * in order (mutation records) hears it from the synchronous listener
 * (os64_html_observe), which merging never touches. A
 * reader that had read the old entry reads the same change once more; a
 * reader behind it reads one entry where there were two. The versions stay
 * in order, which is what os64_html_changes walks by. An entry at or before
 * the newest CHILDREN entry keeps its place, so that a change to a node
 * and the move of that node are read in the order they were made. So a
 * page that writes one attribute sixty times a second, or that the pointer
 * crosses back and forth, with nobody reading, holds one entry for each
 * thing that changed, and what grows the log to its cap is structural
 * changes, or as many elements changed as fill it. The entry is found
 * through an index of the entries after the barrier (HDoc.log_index) and
 * unlinked through its `prev`, so a merge costs a probe and not a walk of
 * the log. */
static bool log_merges(os64_html_change_kind_t kind)
{
    return kind == OS64_HTML_CHANGE_ATTR || kind == OS64_HTML_CHANGE_TEXT || kind == OS64_HTML_CHANGE_STATE;
}
static bool log_same(const os64_html_change_entry_t *e, const os64_html_change_t *c)
{
    if (e->kind != c->kind || e->target != c->target) return false;
    if (c->kind == OS64_HTML_CHANGE_TEXT) return true;
    if (c->kind == OS64_HTML_CHANGE_STATE) return e->state_moved == c->state_moved;
    const char *a[] = {e->attr_name, e->attr_ns, e->attr_local}, *b[] = {c->attr_name, c->attr_ns, c->attr_local};
    for (size_t i = 0; i < H_ARRAY(a); ++i) {
        if ((a[i] == NULL) != (b[i] == NULL)) return false;
        if (a[i] && !h_eq(a[i], b[i])) return false;
    }
    return true;
}
/* THE INDEX of the entries after the barrier (HDoc.log_index), so that a
 * merge costs a probe and not a walk of the log. */
#define LOG_GONE ((HChange *)1)
static size_t log_key(const HNode *target, const char *name)
{
    uint64_t h = (uint64_t)(uintptr_t)target * 0x9E3779B97F4A7C15ull;
    for (; name && *name; name++) h = (h ^ (unsigned char)*name) * 0x100000001B3ull;
    return (size_t)(h ^ (h >> 29));
}
static size_t log_entry_key(const HChange *c)
{
    return log_key(c->entry.target, c->entry.kind == OS64_HTML_CHANGE_ATTR ? c->entry.attr_name : NULL);
}
static void log_index_drop(HDoc *d, const HChange *c)
{
    if (d->log_index_used == 0 || !log_merges(c->entry.kind)) return;
    size_t mask = d->log_index_cap - 1;
    for (size_t i = log_entry_key(c) & mask; d->log_index[i] != NULL; i = (i + 1) & mask)
        if (d->log_index[i] == c) { d->log_index[i] = LOG_GONE; return; }
}
/* Every entry before a CHILDREN entry keeps its place, so none is in the
 * index any longer. */
static void log_index_clear(HDoc *d)
{
    for (size_t i = 0; d->log_index_used != 0 && i < d->log_index_cap; i++) d->log_index[i] = NULL;
    d->log_index_used = 0;
}
static bool log_index_grow(HDoc *d)
{
    size_t live = 0;
    for (size_t i = 0; i < d->log_index_cap; i++) live += d->log_index[i] != NULL && d->log_index[i] != LOG_GONE;
    size_t cap = 64;
    while (cap < 4 * (live + 1)) cap *= 2;
    int64_t why = OS64_HTML_OK;
    HChange **grown = d_alloc(d, cap * sizeof(*grown), &why);
    if (!grown) return false;
    for (size_t i = 0; i < cap; i++) grown[i] = NULL;
    for (size_t i = 0; i < d->log_index_cap; i++) {
        HChange *c = d->log_index[i];
        if (c == NULL || c == LOG_GONE) continue;
        size_t at = log_entry_key(c) & (cap - 1);
        while (grown[at]) at = (at + 1) & (cap - 1);
        grown[at] = c;
    }
    if (d->log_index) h_free(d, d->log_index);
    d->log_index = grown; d->log_index_cap = cap; d->log_index_used = live;
    return true;
}
static void log_index_put(HDoc *d, HChange *c)
{
    if (d->log_index_broken) return;
    if ((d->log_index_used + 1) * 2 > d->log_index_cap && !log_index_grow(d)) {
        d->log_index_broken = true;
        return;
    }
    size_t mask = d->log_index_cap - 1, i = log_entry_key(c) & mask;
    while (d->log_index[i] != NULL && d->log_index[i] != LOG_GONE) i = (i + 1) & mask;
    if (d->log_index[i] == NULL) d->log_index_used++;
    d->log_index[i] = c;
}
/* The entry after the barrier a change takes the place of, or NULL: by the
 * index, or by walking the log when the index could not grow. */
static HChange *log_find(HDoc *d, const os64_html_change_t *c)
{
    if (!d->log_index_broken) {
        if (d->log_index_used == 0) return NULL;
        size_t mask = d->log_index_cap - 1;
        size_t i = log_key(c->target, c->kind == OS64_HTML_CHANGE_ATTR ? c->attr_name : NULL) & mask;
        for (; d->log_index[i] != NULL; i = (i + 1) & mask)
            if (d->log_index[i] != LOG_GONE && log_same(&d->log_index[i]->entry, c)) return d->log_index[i];
        return NULL;
    }
    HChange *at = d->log_barrier ? (HChange *)d->log_barrier->entry.next : d->log_head;
    for (; at && !log_same(&at->entry, c); at = (HChange *)at->entry.next) {}
    return at;
}
static void log_merge(HDoc *d, const os64_html_change_t *c)
{
    if (!log_merges(c->kind)) return;
    HChange *at = log_find(d, c);
    if (!at) return;
    log_index_drop(d, at);
    HChange *prev = at->prev, *next = (HChange *)at->entry.next;
    if (prev) prev->entry.next = next ? &next->entry : NULL; else d->log_head = next;
    if (next) next->prev = prev; else d->log_tail = prev;
    d->log_bytes -= at->bytes;
    log_refs(d, &at->entry, false);
    log_let_go(d, at);
}
static void log_change(HDoc *d, const os64_html_change_t *c)
{
    if (!d->readers) return;
    // Only lost readers: the change is kept for nobody, and the floor rises
    // past it, so they stay lost and a reader made later starts after it.
    if (!log_any_reader(d)) {
        log_lost(d);
        return;
    }
    log_prune(d);
    /* Parser text often arrives one character at a time. A text entry holds
     * its target, without a value, so a matching tail is already in order
     * and owns the right reference. Readers advance by version. */
    HChange *tail = d->log_tail;
    if (c->kind == OS64_HTML_CHANGE_TEXT && tail && tail->entry.kind == c->kind &&
        tail->entry.target == c->target) {
        tail->entry.version = d->version;
        return;
    }
    log_merge(d, c);
    size_t cap = log_limit(d), bytes = sizeof(HChange);
    if (c->nadded > (SIZE_MAX - bytes) / sizeof(HNode *)) { log_lost(d); return; }
    bytes += c->nadded * sizeof(HNode *);
    if (c->nremoved > (SIZE_MAX - bytes) / sizeof(HNode *)) { log_lost(d); return; }
    bytes += c->nremoved * sizeof(HNode *);
    const char *names[] = {c->attr_name, c->attr_ns, c->attr_local};
    for (size_t i = 0; i < H_ARRAY(names); ++i) if (names[i]) {
        size_t n = h_len(names[i]) + 1;
        if (n > SIZE_MAX - bytes) { log_lost(d); return; }
        bytes += n;
    }
    if (bytes > cap) { log_lost(d); return; }
    while (d->log_head && bytes > cap - d->log_bytes) log_drop(d);
    HChange *copy = bytes == sizeof(HChange) ? log_spare_take(d) : NULL;
    if (!copy) {
        int64_t why = OS64_HTML_OK;
        size_t before = d->pub.arena_bytes;
        copy = d_alloc(d, bytes, &why);
        if (!copy) { log_lost(d); return; }
        copy->bytes = d->pub.arena_bytes - before;
    }
    /* Include the allocator's header in the cap, without duplicating its
     * private layout. A refused log never refuses the mutation itself. */
    while (d->log_head && copy->bytes > cap - d->log_bytes) log_drop(d);
    if (copy->bytes > cap) { h_free(d, copy); log_lost(d); return; }
    os64_html_change_entry_t *e = &copy->entry;
    e->version = d->version; e->kind = c->kind; e->target = c->target; e->state_moved = c->state_moved;
    e->previous_sibling = c->previous_sibling; e->next_sibling = c->next_sibling;
    e->nadded = c->nadded; e->nremoved = c->nremoved;
    const HNode **nodes = (const HNode **)(copy + 1);
    e->added = nodes;
    const HNode *node = c->added;
    for (size_t i = 0; i < c->nadded; ++i) { nodes[i] = node; node = node->next; }
    nodes += c->nadded; e->removed = nodes; node = c->removed;
    for (size_t i = 0; i < c->nremoved; ++i) { nodes[i] = node; node = node->next; }
    char *strings = (char *)(nodes + c->nremoved);
    e->attr_name = log_string(&strings, c->attr_name);
    e->attr_ns = log_string(&strings, c->attr_ns);
    e->attr_local = log_string(&strings, c->attr_local);
    log_refs(d, e, true);
    copy->prev = d->log_tail;
    if (d->log_tail) d->log_tail->entry.next = e; else d->log_head = copy;
    d->log_tail = copy; d->log_bytes += copy->bytes;
    if (c->kind == OS64_HTML_CHANGE_CHILDREN) {
        d->log_barrier = copy;
        log_index_clear(d);
    } else if (log_merges(c->kind)) {
        log_index_put(d, copy);
    }
}

/* ── The listener (html.h, THE LISTENER) ─────────────────────────────── */

void os64_html_observe(os64_html_document_t *doc,
                       void (*changed)(void *opaque, const os64_html_change_t *change), void *opaque)
{
    HDoc *d = (HDoc *)doc;
    if (!d)
        return;
    d->changed = changed;
    d->changed_opaque = changed ? opaque : NULL;
}
/* Whether a change is worth describing: a listener or a reader wants it,
 * or the document has shadow trees, whose slot marking reads every
 * change (shadow.c). */
static bool telling(const HDoc *d)
{
    return d->changed || d->readers || d->shadows;
}
static void tell(HDoc *d, os64_html_change_t *c, bool log)
{
    c->version = d->version;
    c->parsed = d->parser_tells;
    h_slots_note(d, c);
    if (log) log_change(d, c);
    if (d->changed) d->changed(d->changed_opaque, c);
}
/* The standard's insert names the sibling before the reference child as it
 * stood before anything moved, and the node's own place in the parent it is
 * leaving. A fragment's children are counted here, while they are still
 * its own. */
void d_seen(const HDoc *d, HNode *parent, HNode *node, HNode *before, HSeen *seen)
{
    *seen = (HSeen){0};
    if (!telling(d) && !(node->kind == FRAGMENT && telling(d_node_document_owner(node))))
        return;
    seen->previous = before ? before->prev : parent->last_child;
    if (node->kind == FRAGMENT) {
        seen->first = node->first_child;
        for (HNode *c = seen->first; c; c = c->next)
            seen->count++;
    } else if (node->parent) {
        seen->from = node->parent;
        seen->from_prev = node->prev;
        seen->from_next = node->next;
    }
}
void d_tell_removed(HDoc *d, HNode *parent, HNode *node, HNode *prev, HNode *next, bool log)
{
    if (!telling(d))
        return;
    os64_html_change_t c = {.kind = OS64_HTML_CHANGE_CHILDREN, .target = parent, .removed = node,
                            .nremoved = 1, .previous_sibling = prev, .next_sibling = next};
    tell(d, &c, log);
}
/* The fragment's record, or the moved node's removal, comes before the
 * parent's, as the standard queues them. */
void d_tell_placed(HDoc *d, HNode *parent, HNode *node, HNode *before, HNode *replaced,
                   const HSeen *seen, bool log)
{
    if (!telling(d) && !(node->kind == FRAGMENT && telling(d_node_document_owner(node))))
        return;
    HNode *added = node;
    size_t nadded = 1;
    if (node->kind == FRAGMENT) {
        added = seen->first;
        nadded = seen->count;
        if (nadded) {
            os64_html_change_t drained = {.kind = OS64_HTML_CHANGE_CHILDREN, .target = node,
                                          .removed = added, .nremoved = nadded};
            tell(d_node_document_owner(node), &drained, log);
        }
    } else if (seen->from)
        d_tell_removed(d, seen->from, node, seen->from_prev, seen->from_next, log);
    os64_html_change_t c = {.kind = OS64_HTML_CHANGE_CHILDREN, .target = parent,
                            .added = nadded ? added : NULL, .nadded = nadded,
                            .removed = replaced, .nremoved = replaced != NULL,
                            .previous_sibling = seen->previous, .next_sibling = before,
                            .adopted_from = nadded ? seen->adopted_from : NULL};
    tell(d, &c, log);
}
HNode *d_adopted_from(const HNode *was, const HNode *parent)
{
    return was != os64_html_node_document(parent) ? (HNode *)was : NULL;
}
void d_tell_text(HDoc *d, HNode *node, const char *old, size_t old_len, bool log)
{
    if (!telling(d))
        return;
    os64_html_change_t c = {.kind = OS64_HTML_CHANGE_TEXT, .target = node, .text_old = old,
                            .text_old_len = old_len};
    tell(d, &c, log);
}
/* An attribute's local name is its qualified name past the prefix, and a
 * prefix only a namespaced attribute has: `foo:bar` in no namespace is all
 * local name. */
static void tell_attr(HDoc *d, HNode *e, const char *name, const char *ns, const char *old,
                      size_t old_len, bool log)
{
    if (!telling(d))
        return;
    const char *local = name;
    for (const char *c = name; ns && *c; c++)
        if (*c == ':') {
            local = c + 1;
            break;
        }
    os64_html_change_t c = {.kind = OS64_HTML_CHANGE_ATTR, .target = e, .attr_name = name,
                            .attr_ns = ns, .attr_local = local, .attr_old = old,
                            .attr_old_len = old_len};
    tell(d, &c, log);
}

static void place(HDoc *d, HNode *parent, HNode *node, HNode *before)
{
    bool touched = is_landmark_parent(d, parent) || (node->parent && is_landmark_parent(d, node->parent));
    if (node->kind == FRAGMENT) {
        for (HNode *c; (c = node->first_child) != NULL;) {
            HDoc *source = d_node_document_owner(c);
            take_out(source, c, NULL);
            if (source != d) {
                /* Validated with the whole fragment before commit. The child
                 * is detached, so adoption publishes metadata without another
                 * removal record or a collection point. */
                int64_t status = os64_html_adopt(&d->pub, (HNode *)os64_html_node_document(parent), c);
                if (status) d_fatal("libhtml: prevalidated fragment child adoption failed\n");
            }
            h_attach(d, parent, before, c);
        }
    } else {
        /* h_attach's order, with take_out's form-owner split between the
         * range step and the link: the ranges move with the node still in
         * place (DOM's insert, step 5). */
        if (d->ranges)
            d_ranges_linking(d, parent, before);
        take_out(d, node, NULL);
        h_link(d, parent, before, node);
    }
    if (touched)
        landmarks(d, NULL);
}

int64_t os64_html_may_insert(const os64_html_document_t *doc, const HNode *parent, const HNode *node)
{
    HDoc *d = (HDoc *)doc;
    return d ? may_insert(d, (HNode *)parent, (HNode *)node, NULL, false, NULL) : OS64_HTML_BAD_ARGUMENT;
}

int64_t os64_html_validate_insert(const os64_html_document_t *doc, const HNode *parent,
                                  const HNode *node, const HNode *reference, bool replacing)
{
    return doc ? may_insert((HDoc *)doc, (HNode *)parent, (HNode *)node,
                            (HNode *)reference, replacing, NULL) : OS64_HTML_BAD_ARGUMENT;
}

int64_t os64_html_insert(os64_html_document_t *doc, HNode *parent, HNode *node, HNode *before)
{
    HDoc *d = (HDoc *)doc;
    if (!d)
        return OS64_HTML_BAD_ARGUMENT;
    int64_t verdict = may_insert(d, parent, node, before, false, NULL);
    if (verdict)
        return verdict;
    const HNode *was = os64_html_node_document(node);
    /* Within one arena, place keeps removal/insertion notifications at one
     * revision; h_link updates the node document while preserving identity.
     * A foreign arena needs its source services before destination insertion. */
    if (node->kind != FRAGMENT && d_node_document_owner(node) != d) {
        verdict = os64_html_adopt(doc, (HNode *)os64_html_node_document(parent), node);
        if (verdict) return verdict;
    }
    /* The version is every snapshot's signal to rebuild, so it moves when a
     * reader could see a difference and stays when none could. An empty
     * fragment brings nothing. A node put where it already sits is still
     * taken out and put back, which parts a control from a form outside
     * what moved; if that parted nobody, nothing is different. */
    if (node->kind == FRAGMENT && !node->first_child) {
        /* Insertion consumes the children, not the fragment itself. An empty
         * fragment keeps its node document and does not change a revision. */
        d_detached(d, node);
        h_meta(node)->flags &= ~H_NODE_FRESH;
        d_collect(d);
        return OS64_HTML_OK;
    }
    if (before == node)
        before = node->next;
    bool stays = node->parent == parent && node->next == before;
    size_t records = d->records;
    HSeen seen;
    d_seen(d, parent, node, before, &seen);
    seen.adopted_from = d_adopted_from(was, parent);
    place(d, parent, node, before);
    if (!stays || d->records != records)
        moved(d);
    d_tell_placed(d, parent, node, before, NULL, &seen, !stays || d->records != records);
    if (node->kind == FRAGMENT) d_detached(d, node);
    d_collect(d);
    return OS64_HTML_OK;
}

int64_t os64_html_replace(os64_html_document_t *doc, HNode *parent, HNode *node, HNode *old)
{
    HDoc *d = (HDoc *)doc;
    if (!d)
        return OS64_HTML_BAD_ARGUMENT;
    int64_t verdict = may_insert(d, parent, node, old, true, NULL);
    if (verdict)
        return verdict;
    const HNode *was = os64_html_node_document(node);
    /* Within one arena, place keeps removal/insertion notifications at one
     * revision; h_link updates the node document while preserving identity.
     * A foreign arena needs its source services before destination insertion. */
    if (node->kind != FRAGMENT && d_node_document_owner(node) != d) {
        verdict = os64_html_adopt(doc, (HNode *)os64_html_node_document(parent), node);
        if (verdict) return verdict;
    }
    /* The standard's replace adopts the node, which takes it out of its own
     * parent, BEFORE it takes `old` out (DOM § 4.2.3, WPT's
     * MutationObserver-childList): so the node's removal names the siblings
     * it had with `old` still there, and the parent's record names `old`'s,
     * read before anything moved (the node itself, when it stood just
     * before `old`). A node replaced by itself is therefore two records: it
     * leaves, and by the time `old` would be taken out it has no parent, so
     * it comes back as an insertion with nothing removed. Nothing moves. */
    if (node == old) {
        HSeen seen;
        d_seen(d, parent, node, old->next, &seen);
        seen.previous = old->prev;
        /* The node left and came back, so a live range follows the steps
         * of both (RANGE.md § 4) though no pointer moves: a boundary inside
         * it collapses to the parent. With the node still linked, its own
         * index is the one its next sibling would have had once it left. */
        if (d->ranges) {
            d_ranges_unlinking(d, node);
            d_ranges_linking(d, parent, node);
        }
        d_tell_placed(d, parent, node, old->next, NULL, &seen, false);
        return OS64_HTML_OK;
    }
    HNode *before = old->next;
    if (before == node)
        before = node->next;
    HSeen seen;
    d_seen(d, parent, node, before, &seen);
    seen.previous = old->prev;
    seen.adopted_from = d_adopted_from(was, parent);
    moved(d);
    /* The node out first, then `old`, as the comment above says: place()
     * then finds the node parentless, so its old parent's landmarks are
     * asked here. */
    bool touched = is_landmark_parent(d, parent) || (node->parent && is_landmark_parent(d, node->parent));
    take_out(d, node, NULL);
    take_out(d, old, NULL);
    place(d, parent, node, before);
    if (touched)
        landmarks(d, NULL);
    d_tell_placed(d, parent, node, before, old, &seen, true);
    d_detached(d, old);
    if (node->kind == FRAGMENT) d_detached(d, node);
    d_collect(d);
    return OS64_HTML_OK;
}

int64_t os64_html_remove(os64_html_document_t *doc, HNode *node)
{
    HDoc *d = (HDoc *)doc;
    if (!d || !node || !ours(d, node))
        return OS64_HTML_BAD_ARGUMENT;
    if (!node->parent)
        return OS64_HTML_OK;
    if (!d->pub.is_xml && node->parent == d->pub.document && node->kind == ELEMENT && !reopening(d))
        return OS64_HTML_ROOT_REQUIRED;
    bool touched = is_landmark_parent(d, node->parent);
    HNode *parent = node->parent, *prev = node->prev, *next = node->next;
    moved(d);
    take_out(d, node, NULL);
    if (touched)
        landmarks(d, NULL);
    d_tell_removed(d, parent, node, prev, next, true);
    d_detached(d, node);
    d_collect(d);
    return OS64_HTML_OK;
}

/* Document's private word names its associated inert template document.
 * An inert document names itself, so nested templates reuse its realm. The
 * binding supplies these records before exposing template ownerDocument. */
static HNode *template_document(HNode *document)
{
    return *h_word(document) ? (HNode *)*h_word(document) : document;
}
static HNode *document_at(HNode *root, HNode *n, HNode *document)
{
    if (n == root) return document;
    HNode *parent = above(n);
    HNode *owner = (HNode *)os64_html_node_document(parent);
    return parent->template_contents == n ? template_document(owner) : owner;
}
void d_document_walk(HNode *root, HNode *document)
{
    for (HNode *n = root; n; n = lifetime_next(root, n)) {
        h_meta(n)->document = document_at(root, n, document);
        n->xml_document = h_meta(n)->document->xml_document;
    }
}
int64_t os64_html_document_templates(os64_html_document_t *doc, HNode *document, HNode *inert)
{
    HDoc *d = (HDoc *)doc;
    if (!d || !document || !inert || document == inert || document->kind != DOCUMENT ||
        inert->kind != DOCUMENT || !ours(d, document) || !ours(d, inert) ||
        (*h_word(document) && *h_word(document) != (size_t)inert) ||
        (*h_word(inert) && *h_word(inert) != (size_t)inert)) return OS64_HTML_BAD_ARGUMENT;
    if (*h_word(document)) return OS64_HTML_OK;
    *h_word(document) = (size_t)inert;
    *h_word(inert) = (size_t)inert;
    inert->xml_document = document->xml_document;
    for (HDoc *arena = d->group ? d->group->first : d; arena;
         arena = d->group ? arena->group_next : NULL)
        for (HNode *n = arena->live_nodes; n; n = h_meta(n)->live_next)
            /* An open declarative template's contents are its host's
             * shadow root, which is in the host's document, not inert. */
            if (n->template_contents && !h_declarative_template(n) && os64_html_node_document(n) == document)
                d_document_walk(n->template_contents, inert);
    /* Installing this ownership association changes no rendered tree, style
     * or control state. Do not invalidate a model built before DOM binding. */
    return OS64_HTML_OK;
}

int64_t os64_html_may_adopt(const os64_html_document_t *destination, const HNode *document, const HNode *node)
{
    HDoc *to = (HDoc *)destination;
    if (!to || !document || document->kind != DOCUMENT || !ours(to, document) || !node ||
        !d_group_contains(to, h_meta(node)->allocation_owner)) return OS64_HTML_BAD_ARGUMENT;
    if (node->kind == DOCUMENT || os64_html_shadow_host(node))
        return OS64_HTML_HIERARCHY;
    HDoc *from = d_node_document_owner(node);
    if (!from->pub.is_xml && node->parent == from->pub.document && node->kind == ELEMENT && !reopening(from))
        return OS64_HTML_ROOT_REQUIRED;
    if (height_of((HNode *)node, NULL) > h_depth_limit(to)) return OS64_HTML_TOO_DEEP;
    return OS64_HTML_OK;
}

/* Whether a pin of `from` may be borrowing something `node` takes with it
 * when it leaves: a pin reads its document's tree, shadow trees included,
 * and its landmarks, whose html element a document with no element can
 * name while it is unlinked. So a lone node that never had a parent, hangs off no host,
 * is no landmark and carries nothing was never anything a pin could read:
 * the node a parser makes for a parent in another member, or one a script
 * makes and appends there. Anything that carries a child may carry one that
 * was in the tree, whatever its own past, and is a departure (DEBTS § the
 * script-built subtree). A template's contents are such a carrier only when
 * they hold a child: no pin reads template contents, and a template is born
 * with its contents empty, so empty ones are nothing a pin can name, while
 * full ones may hold a node moved there out of the tree. A shadow root is
 * a departure whatever it holds: only a script attaches one, after the host
 * exists, so it is on none of the paths a lone node takes. Asked before
 * the node leaves its place, or once it has left a fragment, whose
 * children carry H_NODE_LINKED. */
static bool may_be_borrowed(const HDoc *from, const HNode *node)
{
    return node->parent || host(node) || node == from->pub.html || node == from->pub.head ||
           node == from->pub.body || node->first_child || node->shadow_root ||
           (node->template_contents && node->template_contents->first_child) ||
           (h_meta(node)->flags & H_NODE_LINKED);
}
int64_t os64_html_adopt(os64_html_document_t *destination, HNode *document, HNode *node)
{
    int64_t verdict = os64_html_may_adopt(destination, document, node);
    if (verdict) return verdict;
    HDoc *to = (HDoc *)destination, *from = d_node_document_owner(node);
    /* Every pin `from` holds may be borrowing what is now `to`'s: they hold
     * every member's retirements from here on (d_left, d_retirement_held).
     * Recorded before the removal below, so a removal it refuses leaves it
     * recorded, which holds more and never less. */
    if (from != to && h_meta(node)->document != document && may_be_borrowed(from, node)) d_left(from);
    /* The transaction's hold protects an unwrapped subtree through removal
     * and observer log cleanup; it is not a new wrapper reference. */
    os64_html_hold(&from->pub, node);
    int64_t result = os64_html_remove(&from->pub, node);
    if (result != OS64_HTML_OK) {
        os64_html_release(&from->pub, node);
        return result;
    }
    if (h_meta(node)->document != document) {
        for (HNode *n = node; n; n = lifetime_next(node, n)) {
            HDoc *old = d_node_document_owner(n);
            if (n->shadow_root) h_slots_forget(old, n->shadow_root);
            if (old != to) {
                if (n->form_owner) { old->records--; to->records++; }
                if (d_form_input(n)) { old->form_inputs--; to->form_inputs++; }
                if (d_iframe(n)) { old->iframes--; to->iframes++; }
            }
            h_meta(n)->document = document_at(node, n, document);
            n->xml_document = h_meta(n)->document->xml_document;
        }
        if (from != to) d_ranges_adopted(from, to);
        /* Existing node serials belong to their allocation arenas. Slot
         * caches also key by node identity, so no serial is reassigned. */
        d_shadows_arrived(to, node);
        moved(from);
        if (from != to) moved(to);
    }
    /* Drop the transaction hold without collecting: insertion still needs
     * this identity, and explicit adoption hands the detached result back.
     * Its caller must hold it across subsequent mutations, like a new node. */
    HDoc *arena = h_meta(node)->allocation_owner;
    d_ref(arena, node, false, false);
    arena->held--;
    return OS64_HTML_OK;
}

/* ── What the parser asks (internal.h) ───────────────────────────────────
 *
 * While the tree is the one a parser built, the parser's own algorithm keeps
 * its links sound. Once a verb has moved something under it, the rules that
 * bind a verb bind the parser's links too, and these are how it asks. */

/* Whether linking or unlinking `node` under `parent` can change which
 * elements the landmarks name. */
static bool is_landmark(const HDoc *d, const HNode *parent, const HNode *node)
{
    return node->kind == ELEMENT && is_landmark_parent(d, parent);
}
int64_t d_may_insert(HDoc *d, HNode *parent, HNode *node, HNode *before, uint64_t *steps)
{
    return may_insert(d, parent, node, before, false, steps);
}
int64_t d_place(HDoc *d, HNode *parent, HNode *node, HNode *before, uint64_t *steps)
{
    int64_t verdict = may_insert(d, parent, node, before, false, steps);
    if (verdict)
        return verdict;
    bool touched = is_landmark(d, parent, node) ||
                   (node->parent && is_landmark(d, node->parent, node));
    h_attach(d, parent, before, node);
    if (touched)
        landmarks(d, steps);
    return OS64_HTML_OK;
}
HNode *d_root(HNode *n, uint64_t *steps)
{
    return root_of(n, steps);
}
/* The parser's moves are judged by where things end up, since it gets a
 * subtree to its place in several links and builds part of it aside on the
 * way. Moving a node about inside one tree, as the adoption agency does, has
 * never parted a control from its form. When `moved` has ended in another
 * tree than `old_root`, the one it began in, each control in it and each
 * control it left behind is asked whether its form is still in its tree. */
void d_parted(HDoc *d, HNode *moved, HNode *old_root, uint64_t *steps)
{
    HNode *new_root = root_of(moved, steps);
    if (!d->records || new_root == old_root)
        return;
    bool carries_form = false;
    for (HNode *n = moved; n; n = next_in_tree(moved, n)) {
        step(steps);
        if (is_html(n, OS64_HTML_TAG_FORM))
            carries_form = true;
        if (n->form_owner && root_of(n->form_owner, steps) != new_root)
            forget_owner(d, n);
    }
    if (!carries_form || !d->records)
        return;
    for (HNode *n = old_root; n; n = next_in_tree(old_root, n)) {
        step(steps);
        if (n->form_owner && root_of(n->form_owner, steps) != old_root)
            forget_owner(d, n);
    }
}
void d_unlink(HDoc *d, HNode *node, uint64_t *steps)
{
    if (!node->parent)
        return;
    bool touched = is_landmark(d, node->parent, node);
    take_out(d, node, steps);
    if (touched)
        landmarks(d, steps);
}
/* What a finished document promises: it has its `html` element. A parse
 * that ended before it seated one is given the one its parser reserved
 * for it: the embedded pair's, an arrival's own, or a reopen's own when a
 * reopen is let go from a document its host emptied (release). No control
 * has a form owner yet: the parser ties none before the document has its
 * element. */
void d_seat_html(HDoc *d, HNode *document, HNode *html)
{
    if (child_of_kind(document, ELEMENT, NULL, NULL))
        return;
    HSeen seen;
    d_seen(d, document, html, NULL, &seen);
    h_attach(d, document, NULL, html);
    d_version_advance(d);
    if (d->disturbed)
        landmarks(d, NULL);
    d_tell_placed(d, document, html, NULL, NULL, &seen, true);
}

/* THE PROMOTE (html.h). Whether `p` is `doc`'s arrival or reopen parser,
 * not yet promoted, and neither fed nor ended, in an arena whose own parser
 * is closed. Reads only. Being the arena's `arrival` is the whole of the
 * parser's kind test: the constructors set it on a second parser that is
 * never `made`, and the promote clears it. An arrival is only made in an
 * arena whose parser is closed, and a parser is never opened in an arena
 * after; a reopen may be made while it is open, so the test is asked here.
 * Input is the whole of the begun test: a write needs a script, and work,
 * errors and a refusal all come of input. A reopen also needs the document
 * emptied of its element: the parse builds under its own `html`, which a
 * document that keeps another could never link, and the promote would name
 * that unlinked element the document's. */
int64_t os64_html_document_may_promote(const os64_html_document_t *doc, const os64_html_parser_t *p)
{
    const HDoc *d = (const HDoc *)doc;
    if (!d || !p || d->arrival != p || d->parser || p->status->input_bytes || p->ended)
        return OS64_HTML_BAD_ARGUMENT;
    if (p->reopen && child_of_kind((const HNode *)d->pub.document, ELEMENT, NULL, NULL))
        return OS64_HTML_BAD_ARGUMENT;
    return OS64_HTML_OK;
}
/* The arrival's document becomes the arena's and its parser the arena's
 * parser; a reopen's document already is, and its parser becomes the
 * arena's. The status moves: what the arena block said of the document it
 * held is replaced by the parser's (nothing yet, as the test above
 * requires), and the block's own goes. The document left behind by an
 * arrival keeps its mode on its own node, where a made document's is read;
 * a reopen leaves no document behind, and its node's mode is the new
 * parse's, so nothing is written there. A reopen keeps the arena's
 * charsets: document.open() does not change a document's encoding, and
 * written text has none. No node moves, so no listener is told; the log is
 * emptied after the version moves, so every reader rebuilds from the
 * document the arena now has. */
int64_t os64_html_document_promote(os64_html_document_t *doc, os64_html_parser_t *p)
{
    int64_t verdict = os64_html_document_may_promote(doc, p);
    if (verdict != OS64_HTML_OK)
        return verdict;
    HDoc *d = (HDoc *)doc;
    os64_html_document_t *block = p->status;
    if (!p->reopen)
        d->pub.document->quirks = (uint8_t)d->pub.quirks;
    d->pub.document = p->root;
    d->pub.html = p->html;
    d->pub.head = block->head;
    d->pub.body = block->body;
    d->pub.quirks = block->quirks;
    d->pub.refusal = block->refusal;
    d->pub.truncated = block->truncated;
    if (!p->reopen) {
        d->pub.charset = block->charset;
        d->pub.charset_unsupported = block->charset_unsupported;
        d->pub.charset_late_meta = block->charset_late_meta;
        d->srcdoc = p->opt.srcdoc;
    }
    d->pub.input_bytes = block->input_bytes;
    d->pub.work = block->work;
    d->pub.parse_errors = block->parse_errors;
    for (size_t i = 0; i < H_ARRAY(d->pub.first_errors); i++)
        d->pub.first_errors[i] = block->first_errors[i];
    p->status = &d->pub;
    h_free(d, block);
    /* What an emptying left in a reopened document (no element: the test
     * above) binds the parse that builds it again: it checks each link, as
     * after a verb, so what it links under the document goes after what was
     * left and it never links a second doctype. A guard: the emptying is
     * made of verbs, which set `disturbed` (moved()) when they move a node,
     * and so does a verb that put a child there since, so this line holds
     * the rule for a reopened document holding children that no verb left
     * behind, a state no verb reaches. */
    if (p->reopen && d->pub.document->first_child)
        d->disturbed = true;
    d->writers--;
    d->arrival = NULL;
    d->parser = p;
    d_version_advance(d);
    log_lost(d);
    d->iframe_placed++;
    return OS64_HTML_OK;
}

/* ── New nodes ───────────────────────────────────────────────────────── */

static HNode *node_new(HDoc *d, os64_html_node_kind_t kind, int64_t *why)
{
    return d_node_new(d, kind, why);
}
/* A text buffer on the ledger, so that replacing it later can retire it. */
static char *bytes_new(HDoc *d, const char *s, size_t len, int64_t *why)
{
    if (len > SIZE_MAX - 64) {
        *why = OS64_HTML_ARENA_EXHAUSTED;
        return NULL;
    }
    char *out = d_alloc(d, len + 1, why);
    if (out)
        for (size_t i = 0; i < len; i++)
            out[i] = s[i];
    return out;
}
static HNode *contents_new(HDoc *d, HNode *template, int64_t *why)
{
    HNode *fragment = node_new(d, FRAGMENT, why);
    if (fragment) {
        *h_word(fragment) = (size_t)template;
        template->template_contents = fragment;
        h_meta(fragment)->document = template_document((HNode *)os64_html_node_document(template));
    }
    return fragment;
}
/* `root`, a FRAGMENT nobody owns, becomes `host`'s shadow root, however it
 * was made (attached, a clonable host's copy, a declarative template's):
 * from now every change to the document is described, for slot marking,
 * and the root's first assignment is one to report. */
void d_shadow_link(HDoc *d, HNode *host, HNode *root, uint8_t options)
{
    *h_word(root) = (size_t)host;
    root->shadow = options;
    host->shadow_root = root;
    h_meta(root)->document = (HNode *)os64_html_node_document(host);
    root->xml_document = host->xml_document;
    d->shadows = true;
    h_slots_mark(d, root);
}
void d_shadow_attached(HDoc *d, HNode *host)
{
    os64_html_change_t change = {.kind = OS64_HTML_CHANGE_CHILDREN, .target = host, .version = d->version};
    log_change(d, &change);
}
/* The shadow roots in `root`'s subtree have just become `d`'s (adopted, or
 * a fragment parse's copy handed over): `d` has shadow roots, and each
 * root's first assignment is one to report. */
void d_shadows_arrived(HDoc *d, HNode *root)
{
    for (HNode *n = root; n; n = lifetime_next(root, n))
        if (n->shadow_root) {
            d->shadows = true;
            h_slots_mark(d, n->shadow_root);
        }
}
static HNode *shadow_new(HDoc *d, HNode *host, uint8_t options, int64_t *why)
{
    HNode *root = node_new(d, FRAGMENT, why);
    if (root)
        d_shadow_link(d, host, root, options);
    return root;
}

os64_html_node_t *os64_html_create_element(os64_html_document_t *doc, os64_html_ns_t ns,
                                           const char *name, int64_t *status)
{
    HDoc *d = (HDoc *)doc;
    int64_t why = OS64_HTML_OK;
    size_t len = h_len(name);
    if (!d || !len || (ns != OS64_HTML_NS_HTML && ns != OS64_HTML_NS_SVG && ns != OS64_HTML_NS_MATHML)) {
        say(status, OS64_HTML_BAD_ARGUMENT);
        return NULL;
    }
    if (!d_text_ok(name, len)) {
        say(status, OS64_HTML_BAD_TEXT);
        return NULL;
    }
    HNode *n = node_new(d, ELEMENT, &why);
    char *copy = n ? d_permanent(d, len + 1, &why) : NULL;
    if (copy) {
        for (size_t i = 0; i < len; i++)
            copy[i] = name[i];
        n->name = copy;
        n->ns = ns;
        if (ns == OS64_HTML_NS_HTML)
            n->tag = os64_html_tag_from_name(copy);
        d->iframes += d_iframe(n);
        if (is_html(n, OS64_HTML_TAG_TEMPLATE) && !contents_new(d, n, &why))
            copy = NULL;
    }
    say(status, why);
    return copy ? n : NULL;
}

static HNode *data_new(os64_html_document_t *doc, os64_html_node_kind_t kind, const char *utf8,
                       size_t len, int64_t *status)
{
    HDoc *d = (HDoc *)doc;
    int64_t why = OS64_HTML_OK;
    if (!d || (!utf8 && len)) {
        say(status, OS64_HTML_BAD_ARGUMENT);
        return NULL;
    }
    if (!d_text_ok(utf8, len)) {
        say(status, OS64_HTML_BAD_TEXT);
        return NULL;
    }
    char *bytes = bytes_new(d, utf8, len, &why);
    HNode *n = bytes ? node_new(d, kind, &why) : NULL;
    if (n) {
        n->text = bytes;
        n->text_len = len;
        *h_word(n) = len + 1;
    } else
        h_free(d, bytes);
    say(status, why);
    return n;
}
os64_html_node_t *os64_html_create_text(os64_html_document_t *doc, const char *utf8, size_t len,
                                        int64_t *status)
{
    return data_new(doc, TEXT, utf8, len, status);
}
os64_html_node_t *os64_html_create_comment(os64_html_document_t *doc, const char *utf8, size_t len,
                                           int64_t *status)
{
    return data_new(doc, COMMENT, utf8, len, status);
}
os64_html_node_t *os64_html_create_cdata(os64_html_document_t *doc, const char *utf8, size_t len,
                                         int64_t *status)
{
    HNode *n = data_new(doc, TEXT, utf8, len, status);
    if (n)
        n->cdata = true;
    return n;
}
/* A string copied into the document's permanent chunks, as names are kept. */
static const char *name_copy(HDoc *d, const char *s, int64_t *why)
{
    size_t len = h_len(s);
    char *copy = d_permanent(d, len + 1, why);
    if (copy)
        for (size_t i = 0; i <= len; i++)
            copy[i] = s[i];
    return copy;
}
os64_html_node_t *os64_html_create_pi(os64_html_document_t *doc, const char *target, const char *utf8,
                                      size_t len, int64_t *status)
{
    HDoc *d = (HDoc *)doc;
    if (!d || !target || !*target) {
        say(status, OS64_HTML_BAD_ARGUMENT);
        return NULL;
    }
    if (!d_text_ok(target, h_len(target))) {
        say(status, OS64_HTML_BAD_TEXT);
        return NULL;
    }
    int64_t why = OS64_HTML_OK;
    HNode *n = data_new(doc, PI, utf8, len, &why);
    if (n && !(n->name = name_copy(d, target, &why)))
        n = NULL;
    say(status, why);
    return n;
}
os64_html_node_t *os64_html_create_element_ns(os64_html_document_t *doc, const char *namespace_uri,
                                              const char *prefix, const char *local, int64_t *status)
{
    HDoc *d = (HDoc *)doc;
    if (!d || !local || !*local || (prefix && !*prefix)) {
        say(status, OS64_HTML_BAD_ARGUMENT);
        return NULL;
    }
    if (!d_text_ok(local, h_len(local)) || (prefix && !d_text_ok(prefix, h_len(prefix))) ||
        (namespace_uri && !d_text_ok(namespace_uri, h_len(namespace_uri)))) {
        say(status, OS64_HTML_BAD_TEXT);
        return NULL;
    }
    os64_html_ns_t ns = !namespace_uri                                          ? OS64_HTML_NS_NONE
                      : h_eq(namespace_uri, "http://www.w3.org/1999/xhtml")       ? OS64_HTML_NS_HTML
                      : h_eq(namespace_uri, "http://www.w3.org/2000/svg")         ? OS64_HTML_NS_SVG
                      : h_eq(namespace_uri, "http://www.w3.org/1998/Math/MathML") ? OS64_HTML_NS_MATHML
                                                                                 : OS64_HTML_NS_OTHER;
    int64_t why = OS64_HTML_OK;
    HNode *n = ns == OS64_HTML_NS_HTML || ns == OS64_HTML_NS_SVG || ns == OS64_HTML_NS_MATHML
                   ? os64_html_create_element(doc, ns, local, &why) : node_new(d, ELEMENT, &why);
    if (n && ns != OS64_HTML_NS_HTML && ns != OS64_HTML_NS_SVG && ns != OS64_HTML_NS_MATHML) {
        n->ns = ns;
        if (!(n->name = name_copy(d, local, &why)) ||
            (ns == OS64_HTML_NS_OTHER && !(n->namespace_uri = name_copy(d, namespace_uri, &why))))
            n = NULL;
    }
    if (n && prefix && !(n->prefix = name_copy(d, prefix, &why)))
        n = NULL;
    say(status, why);
    return n;
}
os64_html_node_t *os64_html_create_fragment(os64_html_document_t *doc, int64_t *status)
{
    HDoc *d = (HDoc *)doc;
    int64_t why = d ? OS64_HTML_OK : OS64_HTML_BAD_ARGUMENT;
    HNode *n = d ? node_new(d, FRAGMENT, &why) : NULL;
    say(status, why);
    return n;
}
int64_t os64_html_document_keep(os64_html_document_t *doc, HNode *document)
{
    HDoc *d = (HDoc *)doc;
    if (!d || !document || document->kind != DOCUMENT || !ours(d, document))
        return OS64_HTML_BAD_ARGUMENT;
    /* Additional Document roots can be named by detached nodes and template
     * associations. Retain their identity until arena teardown; removing a
     * child still makes that child an ordinary reclaimable detached unit. */
    HMeta *m = h_meta(document);
    if (m->flags & H_NODE_PENDING) {
        unqueue(d, document);
        m->flags &= ~(H_NODE_PENDING | H_NODE_FRESH | H_NODE_RETIRED);
        m->unit_holds = 0;
        d_lifetime(d)->pending_units--;
    }
    return OS64_HTML_OK;
}

os64_html_node_t *os64_html_create_document(os64_html_document_t *doc, int64_t *status)
{
    HDoc *d = (HDoc *)doc;
    int64_t why = d ? OS64_HTML_OK : OS64_HTML_BAD_ARGUMENT;
    HNode *n = d ? node_new(d, DOCUMENT, &why) : NULL;
    say(status, why);
    return n;
}
/* A string of the doctype's in a permanent chunk, as the parser keeps the
 * ones it reads: a doctype's strings are never replaced. */
static bool doctype_string(HDoc *d, const char *s, const char **out, int64_t *why)
{
    size_t len = h_len(s);
    char *copy = d_permanent(d, len + 1, why);
    if (!copy)
        return false;
    for (size_t i = 0; i < len; i++)
        copy[i] = s[i];
    *out = copy;
    return true;
}
os64_html_node_t *os64_html_create_doctype(os64_html_document_t *doc, const char *name,
                                           const char *public_id, const char *system_id,
                                           int64_t *status)
{
    HDoc *d = (HDoc *)doc;
    int64_t why = OS64_HTML_OK;
    if (!d || !name || !public_id || !system_id) {
        say(status, OS64_HTML_BAD_ARGUMENT);
        return NULL;
    }
    if (!d_text_ok(name, h_len(name)) || !d_text_ok(public_id, h_len(public_id)) ||
        !d_text_ok(system_id, h_len(system_id))) {
        say(status, OS64_HTML_BAD_TEXT);
        return NULL;
    }
    const char *strings[3] = {NULL, NULL, NULL};
    bool copied = doctype_string(d, name, &strings[0], &why) &&
                  doctype_string(d, public_id, &strings[1], &why) &&
                  doctype_string(d, system_id, &strings[2], &why);
    HNode *n = copied ? node_new(d, DOCTYPE, &why) : NULL;
    if (n) {
        n->name = strings[0];
        n->public_id = strings[1];
        n->system_id = strings[2];
    }
    say(status, why);
    return n;
}

/* ── Attributes ──────────────────────────────────────────────────────────
 *
 * The parser's clones share one list of attribute records (a formatting
 * element reopened in every paragraph is many elements and one list), and
 * those records lie in permanent chunks. So an element's list is copied
 * the first time a verb changes it, each record into a block of its own;
 * from then on a record of that element can be replaced and retired
 * without touching any other element. */

/* Record strings, including a nonstandard namespace URI, share its lifetime. */
static HAttr *attr_new(HDoc *d, const char *name, const char *value, size_t value_len,
                       const char *ns, int64_t *why)
{
    size_t name_len = h_len(name), ns_len = h_len(ns), size = sizeof(HAttr);
    size_t lengths[] = {value_len, name_len, ns_len};
    for (size_t i = 0; i < 3; ++i) {
        if (lengths[i] >= SIZE_MAX - size) {
            *why = OS64_HTML_ARENA_EXHAUSTED;
            return NULL;
        }
        size += lengths[i] + 1;
    }
    HAttr *a = d_alloc(d, size, why);
    if (!a)
        return NULL;
    char *v = (char *)(a + 1), *n = v + value_len + 1, *uri = n + name_len + 1;
    for (size_t i = 0; i < value_len; ++i)
        v[i] = value[i];
    for (size_t i = 0; i < name_len; ++i)
        n[i] = name[i];
    for (size_t i = 0; i < ns_len; ++i)
        uri[i] = ns[i];
    a->value = v;
    a->name = n;
    a->ns = ns ? uri : NULL;
    return a;
}
/* Frees a list of blocks nothing has seen yet. */
static void attrs_discard(HDoc *d, HAttr *list)
{
    while (list) {
        HAttr *next = list->next;
        h_free(d, list);
        list = next;
    }
}
/* A list of blocks equal to `from`. With `alias` a copy points at the
 * original's strings, which is right exactly when those lie in permanent
 * chunks and so outlive every record. Inline fragment payloads are copied. */
static bool attrs_copy(HDoc *d, const HAttr *from, bool alias, HAttr **out, int64_t *why)
{
    HAttr *head = NULL, **tail = &head;
    for (const HAttr *a = from; a; a = a->next) {
        HAttr *copy;
        if (alias) {
            copy = d_alloc(d, sizeof(*copy), why);
            if (copy)
                *copy = *a;
        } else
            copy = attr_new(d, a->name, a->value, h_len(a->value), a->ns, why);
        if (!copy) {
            attrs_discard(d, head);
            return false;
        }
        copy->next = NULL;
        *tail = copy;
        tail = &copy->next;
    }
    *out = head;
    return true;
}
static int64_t attrs_own(HDoc *d, HNode *e)
{
    if (*h_word(e) & H_ATTRS_PRIVATE)
        return OS64_HTML_OK;
    int64_t why = OS64_HTML_OK;
    HAttr *own = NULL;
    if (!attrs_copy(d, e->attrs, !(*h_word(e) & H_ATTRS_INLINE), &own, &why))
        return why;
    e->attrs = own;
    *h_word(e) |= H_ATTRS_PRIVATE;
    return OS64_HTML_OK;
}
static HAttr **attr_slot(HNode *e, const char *name)
{
    HAttr **slot = &e->attrs;
    while (*slot && !h_eq((*slot)->name, name))
        slot = &(*slot)->next;
    return slot;
}
/* Whether `a` is the record a change addresses: by qualified name, or with
 * by_ns by namespace and local name. */
static bool change_finds(const HAttr *a, const os64_html_attr_change_t *c)
{
    if (!c->by_ns)
        return h_eq(a->name, c->name);
    return h_eq(a->ns, c->ns) && h_eq(h_local_name(a->name, a->ns), h_local_name(c->name, c->ns));
}
static HAttr **change_slot(HNode *e, const os64_html_attr_change_t *c)
{
    HAttr **slot = &e->attrs;
    while (*slot && !change_finds(*slot, c))
        slot = &(*slot)->next;
    return slot;
}
/* The namespace a change touches on the list `had`: its own when by
 * namespace, else the namespace of the record its qualified name finds,
 * none for a new record. */
static const char *change_touches(const HAttr *had, const os64_html_attr_change_t *c)
{
    if (c->by_ns)
        return c->ns;
    for (const HAttr *a = had; a; a = a->next)
        if (h_eq(a->name, c->name))
            return a->ns;
    return NULL;
}
/* Whether two changes of a batch address the same record, as tell_attrs
 * replays the batch for its listener report: two by namespace that agree
 * on namespace and local name, or otherwise the same qualified name. That
 * is by name, not by record: on an element holding two attributes of one
 * qualified name, a batch that removes one by name and sets the name again
 * (or mixes a change by name with one by namespace on that name) is
 * reported against the wrong record. No caller builds such a batch;
 * DEBTS.md books it. */
static bool same_target(const os64_html_attr_change_t *a, const os64_html_attr_change_t *b)
{
    if (a->by_ns != b->by_ns || !a->by_ns)
        return h_eq(a->name, b->name);
    return h_eq(a->ns, b->ns) && h_eq(h_local_name(a->name, a->ns), h_local_name(b->name, b->ns));
}
/* Private records are replaced and retired independently; inline records
 * expire with their node. Clones copy either kind instead of sharing it. */
bool d_attrs_inherit(HDoc *d, const HNode *from, HNode *to, int64_t *why)
{
    if (!(*h_word(from) & (H_ATTRS_PRIVATE | H_ATTRS_INLINE))) {
        to->attrs = from->attrs;
        return true;
    }
    if (!attrs_copy(d, from->attrs, false, &to->attrs, why))
        return false;
    *h_word(to) |= H_ATTRS_PRIVATE;
    return true;
}
/* A second `html` or `body` tag gives the element the attributes it lacks.
 * A record goes on the end of the element's own list, as a verb would put
 * it, so no clone that shares the parser's list gains it. */
int64_t d_attr_add(HDoc *d, HNode *e, const HAttr *a)
{
    int64_t why = OS64_HTML_OK;
    HAttr *fresh = attr_new(d, a->name, a->value, h_len(a->value), a->ns, &why);
    if (!fresh)
        return why;
    why = attrs_own(d, e);
    if (why) {
        h_free(d, fresh);
        return why;
    }
    HAttr **slot = &e->attrs;
    while (*slot)
        slot = &(*slot)->next;
    *slot = fresh;
    tell_attr(d, e, fresh->name, fresh->ns, NULL, 0, true);
    return OS64_HTML_OK;
}
/* A listed control was given a `form` attribute, or a new value for one:
 * its record is void. Taking the attribute away needs no such step, since a
 * control that has the attribute has no record: the parser makes none for
 * it, and giving it the attribute here clears one. */
static void form_attr_set(HDoc *d, HNode *e, const char *name)
{
    if (e->form_owner && h_eq(name, "form") && e->ns == OS64_HTML_NS_HTML &&
        h_in(e->name, "button fieldset input object output select textarea"))
        forget_owner(d, e);
}

/* THE NAVIGATE MARK: an HTML iframe must navigate again, its `srcdoc` set,
 * to any value, or removed, or its `src` so while it has no `srcdoc`
 * (os64_html_iframe_navigate_marked). Past its turn, or with none owed, the
 * frame navigates away from the about:blank it was born with, so the born
 * fact ends (os64_html_iframe_born); before its turn the turn judges the
 * attributes as they then stand. A caller tests d_iframe first, so
 * another element pays its three compares and no name compare; nothing
 * allocates. */
static void iframe_navigate_mark(HDoc *d, HNode *e)
{
    if (!(*h_word(e) & H_IFRAME_BIRTH))
        *h_word(e) &= ~H_IFRAME_BORN;
    *h_word(e) |= H_IFRAME_NAVIGATE;
    d->iframe_navigate++;
}
/* Whether the iframe `e` has a `srcdoc` in no namespace as its list stands. */
static bool iframe_has_srcdoc(const HNode *e)
{
    for (const HAttr *a = e->attrs; a; a = a->next)
        if (!a->ns && h_eq(a->name, "srcdoc"))
            return true;
    return false;
}
/* Whether a verb that set or removed `name`, of namespace `ns`, on the
 * iframe `e`, whose list is now as the verb left it, navigates it: its
 * `srcdoc`, or its `src` with no `srcdoc` left. */
static bool iframe_navigates(const HNode *e, const char *name, const char *ns)
{
    return !ns && (h_eq(name, "srcdoc") || (h_eq(name, "src") && !iframe_has_srcdoc(e)));
}
/* Whether a batch for an iframe, whose list was `had`, sets `name` in no
 * namespace or removes the one it had. A change by qualified name touches
 * the record that name finds first, which may be in a namespace
 * (change_touches), and every change is judged against `had`, not the list
 * as the batch's earlier changes left it: so after a change that removes a
 * namespaced `src`, a set by name still finds it here, and the `src` in no
 * namespace that the set makes goes unmarked (DEBTS.md). */
static bool iframe_attr_touched(const HAttr *had, const os64_html_attr_change_t *changes, size_t count,
                                const char *name)
{
    for (size_t i = 0; i < count; i++) {
        const os64_html_attr_change_t *c = &changes[i];
        if (!h_eq(c->by_ns ? h_local_name(c->name, c->ns) : c->name, name) || change_touches(had, c))
            continue;
        if (!c->remove)
            return true;
        for (const HAttr *a = had; a; a = a->next)
            if (change_finds(a, c))
                return true;
    }
    return false;
}
/* At a batch's end: mark `e` if it is an iframe the batch set or removed
 * the `srcdoc` of, or the `src` of while leaving it no `srcdoc`, `had`
 * being its list before the batch and its own list the batch's result. */
static void iframe_navigate_note(HDoc *d, HNode *e, const HAttr *had, const os64_html_attr_change_t *changes,
                                 size_t count)
{
    if (d_iframe(e) && (iframe_attr_touched(had, changes, count, "srcdoc") ||
                        (iframe_attr_touched(had, changes, count, "src") && !iframe_has_srcdoc(e))))
        iframe_navigate_mark(d, e);
}

static bool attrs_equal(const HAttr *a, const HAttr *b)
{
    for (; a && b; a = a->next, b = b->next)
        if (!h_eq(a->name, b->name) || !h_eq(a->value, b->value) || !h_eq(a->ns, b->ns))
            return false;
    return !a && !b;
}

/* One record for each change as it was applied, in order, to `had`, the
 * list the element had before: a set is told whether or not it changed the
 * value, a remove only when there was something to remove. A set keeps the
 * qualified name and namespace of a record it replaces; a new one, and a
 * record removed and set again, comes back as os64_html_set_attrs builds it: the
 * change's name, in its namespace when by namespace and in none when not. */
static void tell_attrs(HDoc *d, HNode *e, const HAttr *had,
                       const os64_html_attr_change_t *changes, size_t count, bool log)
{
    if (!telling(d))
        return;
    for (size_t i = 0; i < count; i++) {
        const os64_html_attr_change_t *c = &changes[i];
        const HAttr *a = had;
        while (a && !change_finds(a, c))
            a = a->next;
        const char *name = a ? a->name : c->name, *ns = a ? a->ns : c->by_ns ? c->ns : NULL;
        const char *value = a ? a->value : NULL;
        size_t len = a ? h_len(a->value) : 0;
        for (size_t j = 0; j < i; j++) {
            if (!same_target(&changes[j], c))
                continue;
            if (changes[j].remove) {
                name = c->name;
                ns = c->by_ns ? c->ns : NULL;
                value = NULL;
                len = 0;
            } else {
                value = changes[j].value ? changes[j].value : "";
                len = changes[j].value_len;
            }
        }
        if (!c->remove || value)
            tell_attr(d, e, name, ns, value, len, log);
    }
}

int64_t os64_html_set_attrs(os64_html_document_t *doc, HNode *e,
                            const os64_html_attr_change_t *changes, size_t count)
{
    HDoc *d = (HDoc *)doc;
    if (!d || !e || !ours(d, e) || e->kind != ELEMENT || (!changes && count))
        return OS64_HTML_BAD_ARGUMENT;
    bool effective = false;
    for (size_t i = 0; i < count; i++) {
        const os64_html_attr_change_t *c = &changes[i];
        if (!c->name || !*c->name || (!c->remove && !c->value && c->value_len))
            return OS64_HTML_BAD_ARGUMENT;
        if (!d_text_ok(c->name, h_len(c->name)) ||
            (!c->remove && !d_text_ok(c->value, c->value_len)) ||
            (c->by_ns && c->ns && !d_text_ok(c->ns, h_len(c->ns))))
            return OS64_HTML_BAD_TEXT;
        const HAttr *a = *change_slot(e, c);
        effective |= c->remove ? a != NULL : !a || !same_bytes(a->value, c->value, c->value_len);
    }
    if (!effective) {
        /* A set to the value it has marks too: HTML navigates the frame
         * again. */
        iframe_navigate_note(d, e, e->attrs, changes, count);
        tell_attrs(d, e, e->attrs, changes, count, false);
        return OS64_HTML_OK;
    }
    size_t peak = d->pub.peak_arena_bytes;
    int64_t why = OS64_HTML_OK;
    HNode prospective = {0};
    if (!attrs_copy(d, e->attrs, false, &prospective.attrs, &why)) {
        d->pub.peak_arena_bytes = peak;
        return why;
    }
    for (size_t i = 0; i < count; i++) {
        const os64_html_attr_change_t *c = &changes[i];
        HAttr **slot = change_slot(&prospective, c), *old = *slot;
        if (c->remove) {
            if (old) {
                *slot = old->next;
                h_free(d, old);
            }
        } else if (!old || !same_bytes(old->value, c->value, c->value_len)) {
            HAttr *fresh = attr_new(d, old ? old->name : c->name, c->value, c->value_len,
                                    old ? old->ns : c->by_ns ? c->ns : NULL, &why);
            if (!fresh) {
                attrs_discard(d, prospective.attrs);
                d->pub.peak_arena_bytes = peak;
                return why;
            }
            fresh->next = old ? old->next : NULL;
            *slot = fresh;
            h_free(d, old);
        }
    }
    if (attrs_equal(e->attrs, prospective.attrs)) {
        attrs_discard(d, prospective.attrs);
        d->pub.peak_arena_bytes = peak;
        iframe_navigate_note(d, e, e->attrs, changes, count);
        tell_attrs(d, e, e->attrs, changes, count, false);
        return OS64_HTML_OK;
    }
    HAttr *old = e->attrs;
    bool private = (*h_word(e) & H_ATTRS_PRIVATE) != 0;
    bool form_input = d_form_input(e);
    e->attrs = prospective.attrs;
    d->form_inputs = d->form_inputs - form_input + d_form_input(e);
    *h_word(e) |= H_ATTRS_PRIVATE;
    d_version_advance(d);
    /* HTML's `form` attribute is the one in no namespace, and the namespace
     * a change touches is the record's it finds (a qualified name may find a
     * namespaced one), a new record by name being in none. */
    for (size_t i = 0; i < count; i++)
        if (!changes[i].remove && !change_touches(old, &changes[i]))
            form_attr_set(d, e, changes[i].name);
    iframe_navigate_note(d, e, old, changes, count);
    tell_attrs(d, e, old, changes, count, true);
    if (private)
        while (old) {
            HAttr *next = old->next;
            d_retire(d, old);
            old = next;
        }
    return OS64_HTML_OK;
}

int64_t os64_html_set_attr(os64_html_document_t *doc, HNode *e, const char *name,
                           const char *value, size_t value_len)
{
    HDoc *d = (HDoc *)doc;
    if (!d || !e || !ours(d, e) || e->kind != ELEMENT || !name || !*name || (!value && value_len))
        return OS64_HTML_BAD_ARGUMENT;
    if (!d_text_ok(name, h_len(name)) || !d_text_ok(value, value_len))
        return OS64_HTML_BAD_TEXT;
    const HAttr *existing = *attr_slot(e, name);
    /* The value it has already: no string a reader holds is replaced, and
     * the version stays. A control with a `form` attribute has no record to
     * void. The listener is told all the same, as the standard tells. */
    /* A set marks an iframe it navigates whether or not it changes the
     * value, as in os64_html_set_attrs; a set by qualified name keeps the
     * namespace of the record it finds, and a new record is in none. */
    if (existing && same_bytes(existing->value, value, value_len)) {
        if (d_iframe(e) && iframe_navigates(e, name, existing->ns))
            iframe_navigate_mark(d, e);
        tell_attr(d, e, name, existing->ns, existing->value, h_len(existing->value), false);
        return OS64_HTML_OK;
    }
    /* The new record first, so that a failure after it has one block to give
     * back and a failure before it has none. */
    int64_t why = OS64_HTML_OK;
    HAttr *fresh = attr_new(d, name, value, value_len, existing ? existing->ns : NULL, &why);
    if (!fresh)
        return why;
    why = attrs_own(d, e);
    if (why) {
        h_free(d, fresh);
        return why;
    }
    HAttr **slot = attr_slot(e, name), *old = *slot;
    bool form_input = d_form_input(e);
    d_version_advance(d);
    fresh->next = old ? old->next : NULL;
    *slot = fresh;
    d->form_inputs = d->form_inputs - form_input + d_form_input(e);
    /* A set keeps the namespace of the record it replaces: HTML's `form`
     * attribute is the one in none. */
    if (!fresh->ns)
        form_attr_set(d, e, name);
    if (d_iframe(e) && iframe_navigates(e, name, fresh->ns))
        iframe_navigate_mark(d, e);
    tell_attr(d, e, name, fresh->ns, old ? old->value : NULL, old ? h_len(old->value) : 0, true);
    d_retire(d, old);
    return OS64_HTML_OK;
}

int64_t os64_html_remove_attr(os64_html_document_t *doc, HNode *e, const char *name)
{
    HDoc *d = (HDoc *)doc;
    if (!d || !e || !ours(d, e) || e->kind != ELEMENT || !name)
        return OS64_HTML_BAD_ARGUMENT;
    if (!*attr_slot(e, name))
        return OS64_HTML_OK;
    int64_t why = attrs_own(d, e);
    if (why)
        return why;
    HAttr **slot = attr_slot(e, name), *old = *slot;
    bool form_input = d_form_input(e);
    d_version_advance(d);
    *slot = old->next;
    d->form_inputs = d->form_inputs - form_input + d_form_input(e);
    if (d_iframe(e) && iframe_navigates(e, name, old->ns))
        iframe_navigate_mark(d, e);
    tell_attr(d, e, name, old->ns, old->value, h_len(old->value), true);
    d_retire(d, old);
    return OS64_HTML_OK;
}

static int64_t put_text(HDoc *d, HNode *n, const char *utf8, size_t len);

static void copy_bytes(char *to, const char *from, size_t n)
{
    for (size_t i = 0; i < n; i++)
        to[i] = from[i];
}

int64_t os64_html_set_text(os64_html_document_t *doc, HNode *n, const char *utf8, size_t len)
{
    HDoc *d = (HDoc *)doc;
    if (!d || !n || !ours(d, n) || (n->kind != TEXT && n->kind != COMMENT && n->kind != PI) ||
        (!utf8 && len))
        return OS64_HTML_BAD_ARGUMENT;
    if (!d_text_ok(utf8, len))
        return OS64_HTML_BAD_TEXT;
    /* Replace data of the whole length (RANGE.md § 4): a range's offset into
     * the node collapses to 0 even when the text is the same. */
    uint32_t was_units = d->ranges ? h_utf16_length(n->text, n->text_len) : 0;
    /* The text it has already: as in set_attr, nothing is replaced, and the
     * listener is told. */
    if (same_bytes(n->text, utf8, len)) {
        d_tell_text(d, n, n->text, n->text_len, false);
        if (d->ranges)
            d_ranges_replaced(d, n, 0, was_units, was_units);
        return OS64_HTML_OK;
    }
    /* Counted before put_text, which may retire the buffer `utf8` lies in
     * (a caller may pass the node's own text). */
    uint32_t units = d->ranges ? h_utf16_length(utf8, len) : 0;
    int64_t why = put_text(d, n, utf8, len);
    if (why == OS64_HTML_OK && d->ranges)
        d_ranges_replaced(d, n, 0, was_units, units);
    return why;
}

/* `n`'s data becomes `len` bytes of `utf8` (already judged by d_text_ok),
 * the version moved and the change told and logged. */
static void install_text(HDoc *d, HNode *n, char *bytes, size_t len);

static int64_t put_text(HDoc *d, HNode *n, const char *utf8, size_t len)
{
    int64_t why = OS64_HTML_OK;
    char *bytes = bytes_new(d, utf8, len, &why);
    if (!bytes)
        return why;
    install_text(d, n, bytes, len);
    return OS64_HTML_OK;
}

/* `bytes` (from bytes_new, `len` long) become `n`'s text; nothing here can
 * fail, which is what lets split_text allocate first and commit last. */
static void install_text(HDoc *d, HNode *n, char *bytes, size_t len)
{
    /* A buffer with no capacity recorded is a literal or lies in a permanent
     * chunk: it is left where it is and goes with the document. */
    const char *was = n->text;
    size_t was_len = n->text_len;
    char *old = *h_word(n) ? (char *)n->text : NULL;
    d_version_advance(d);
    n->text = bytes;
    n->text_len = len;
    *h_word(n) = len + 1;
    d_tell_text(d, n, was, was_len, true);
    d_retire(d, old);
}

static bool data_node(const HNode *n)
{
    return n->kind == TEXT || n->kind == COMMENT || n->kind == PI;
}

int64_t os64_html_replace_data(os64_html_document_t *doc, HNode *n, uint32_t offset, uint32_t count,
                               const char *utf8, size_t len)
{
    HDoc *d = (HDoc *)doc;
    if (!d || !n || !ours(d, n) || !data_node(n) || (!utf8 && len))
        return OS64_HTML_BAD_ARGUMENT;
    if (!d_text_ok(utf8, len))
        return OS64_HTML_BAD_TEXT;
    uint32_t units = h_utf16_length(n->text, n->text_len);
    if (offset > units)
        return OS64_HTML_INDEX_SIZE;
    if (count > units - offset)
        count = units - offset;
    size_t from = h_utf16_byte(n->text, n->text_len, offset);
    size_t to = h_utf16_byte(n->text, n->text_len, offset + count);
    /* The snapped units: what the range steps are told was replaced. */
    offset = h_utf16_length(n->text, from);
    count = h_utf16_length(n->text + from, to - from);
    size_t total = from + len + (n->text_len - to);
    if (total < from + len)
        return OS64_HTML_TOO_LARGE;
    int64_t why = OS64_HTML_OK;
    char *joined = d_alloc(d, total ? total : 1, &why);
    if (!joined)
        return why;
    if (from)
        copy_bytes(joined, n->text, from);
    if (len)
        copy_bytes(joined + from, utf8, len);
    if (n->text_len - to)
        copy_bytes(joined + from + len, n->text + to, n->text_len - to);
    /* Counted before put_text, which may retire the buffer `utf8` lies in
     * (a caller may pass the node's own text). */
    uint32_t added = d->ranges ? h_utf16_length(utf8, len) : 0;
    why = put_text(d, n, joined, total);
    h_free(d, joined);
    if (why == OS64_HTML_OK && d->ranges)
        d_ranges_replaced(d, n, offset, count, added);
    return why;
}

int64_t os64_html_split_text(os64_html_document_t *doc, HNode *n, uint32_t offset, HNode **out)
{
    HDoc *d = (HDoc *)doc;
    if (out)
        *out = NULL;
    if (!d || !n || !ours(d, n) || n->kind != TEXT || !out)
        return OS64_HTML_BAD_ARGUMENT;
    uint32_t units = h_utf16_length(n->text, n->text_len);
    if (offset > units)
        return OS64_HTML_INDEX_SIZE;
    size_t from = h_utf16_byte(n->text, n->text_len, offset);
    offset = h_utf16_length(n->text, from);
    /* Everything that can fail comes before anything changes: the kept text
     * and the new node are allocated first, so a failure leaves the tree
     * and its ranges as they were (an unlinked new node is collected), and
     * the truncation at the end cannot fail. */
    int64_t why = OS64_HTML_OK;
    char *kept = bytes_new(d, n->text, from, &why);
    if (!kept)
        return why;
    HNode *tail = os64_html_create_text(doc, n->text + from, n->text_len - from, &why);
    if (!tail) {
        h_free(d, kept);
        return why;
    }
    /* A CDATA section's tail is one too, as other browsers make it (the
     * standard says "a new Text node"). */
    tail->cdata = n->cdata;
    /* DOM § 4.11: insert the new node, move the ranges, then truncate. */
    if (n->parent) {
        why = os64_html_insert(doc, n->parent, tail, n->next);
        if (why != OS64_HTML_OK) {
            h_free(d, kept);
            return why;
        }
        if (d->ranges)
            d_ranges_split(d, n, tail, offset);
    }
    install_text(d, n, kept, from);
    if (d->ranges)
        d_ranges_replaced(d, n, offset, units - offset, 0);
    *out = tail;
    return OS64_HTML_OK;
}

/* DOM's "exclusive Text node": a Text node that is no CDATA section. */
static bool exclusive_text(const HNode *n)
{
    return n && n->kind == TEXT && !n->cdata;
}

/* The node after `x` in `root`'s tree order, not entering a template's
 * contents or a shadow root, skipping `x`'s children when `children` is
 * false. */
static HNode *normalize_next(HNode *x, const HNode *root, bool children)
{
    if (children && x->first_child)
        return x->first_child;
    while (x != root && !x->next)
        x = x->parent;
    return x == root ? NULL : x->next;
}

int64_t os64_html_normalize(os64_html_document_t *doc, HNode *node)
{
    HDoc *d = (HDoc *)doc;
    if (!d || !node || !ours(d, node))
        return OS64_HTML_BAD_ARGUMENT;
    for (HNode *x = node->first_child ? node->first_child : NULL; x;) {
        if (!exclusive_text(x)) {
            x = normalize_next(x, node, true);
            continue;
        }
        uint32_t length = h_utf16_length(x->text, x->text_len);
        if (length == 0) {
            HNode *next = normalize_next(x, node, false);
            int64_t why = os64_html_remove(doc, x);
            if (why != OS64_HTML_OK)
                return why;
            x = next;
            continue;
        }
        /* The contiguous Text siblings' data, appended to x in one replace —
         * made even when they are all empty, as the standard makes it, since
         * their ranges move into x and they go all the same. */
        if (exclusive_text(x->next)) {
            size_t more = 0;
            for (HNode *s = x->next; exclusive_text(s); s = s->next)
                more += s->text_len;
            int64_t why = OS64_HTML_OK;
            char *data = d_alloc(d, more ? more : 1, &why);
            if (!data)
                return why;
            size_t at = 0;
            for (HNode *s = x->next; exclusive_text(s); s = s->next) {
                copy_bytes(data + at, s->text, s->text_len);
                at += s->text_len;
            }
            why = os64_html_replace_data(doc, x, length, 0, data, more);
            h_free(d, data);
            if (why != OS64_HTML_OK)
                return why;
            for (HNode *s = x->next; exclusive_text(s); s = s->next) {
                if (d->ranges)
                    d_ranges_merged(d, x, s, length);
                length += h_utf16_length(s->text, s->text_len);
            }
            while (exclusive_text(x->next)) {
                why = os64_html_remove(doc, x->next);
                if (why != OS64_HTML_OK)
                    return why;
            }
        }
        x = normalize_next(x, node, false);
    }
    return OS64_HTML_OK;
}

/* ── Custom state (html.h, CUSTOM STATE) ─────────────────────────────── */

int64_t os64_html_set_ce(os64_html_document_t *doc, HNode *e, os64_html_ce_t ce)
{
    HDoc *d = (HDoc *)doc;
    if (!d || !e || !ours(d, e) || e->kind != ELEMENT || (unsigned)ce > OS64_HTML_CE_FAILED)
        return OS64_HTML_BAD_ARGUMENT;
    if (e->ce != ce) {
        d_version_advance(d);
        e->ce = (uint8_t)ce;
        os64_html_change_t change = {.kind = OS64_HTML_CHANGE_STATE, .target = e};
        log_change(d, &change);
    }
    return OS64_HTML_OK;
}

int64_t os64_html_set_state(os64_html_document_t *doc, HNode *e, uint8_t state)
{
    HDoc *d = (HDoc *)doc;
    if (!d || !e || !ours(d, e) || e->kind != ELEMENT || (state & ~OS64_HTML_STATE_ALL) != 0)
        return OS64_HTML_BAD_ARGUMENT;
    if (e->state != state) {
        d_version_advance(d);
        uint8_t moved = (uint8_t)(e->state ^ state);
        if ((moved & ~OS64_HTML_STATE_USER_ACTION) == 0) d->state_moves++;
        e->state = state;
        os64_html_change_t change = {.kind = OS64_HTML_CHANGE_STATE, .target = e, .state_moved = moved};
        log_change(d, &change);
    }
    return OS64_HTML_OK;
}

int64_t os64_html_touch(os64_html_document_t *doc, HNode *node)
{
    HDoc *d = (HDoc *)doc;
    if (!d || !node || !ours(d, node))
        return OS64_HTML_BAD_ARGUMENT;
    d_version_advance(d);
    os64_html_change_t change = {.kind = OS64_HTML_CHANGE_STATE, .target = node};
    log_change(d, &change);
    return OS64_HTML_OK;
}

bool os64_html_custom_name(const char *name)
{
    static const char *const kReserved[] = {"annotation-xml", "color-profile", "font-face",
                                            "font-face-src", "font-face-uri", "font-face-format",
                                            "font-face-name", "missing-glyph"};
    if (!name || name[0] < 'a' || name[0] > 'z')
        return false;
    bool hyphen = false;
    for (const unsigned char *c = (const unsigned char *)name; *c; c++) {
        hyphen = hyphen || *c == '-';
        if (!(*c >= 0x80 || (*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '-' ||
              *c == '.' || *c == '_'))
            return false;
    }
    for (size_t i = 0; hyphen && i < H_ARRAY(kReserved); i++)
        if (h_eq(name, kReserved[i]))
            return false;
    return hyphen;
}

/* DOM's valid shadow host name: a valid custom element name, or one of
 * the HTML elements its list names. */
bool os64_html_valid_shadow_host(const os64_html_node_t *e)
{
    static const os64_html_tag_t kHosts[] = {
        OS64_HTML_TAG_ARTICLE, OS64_HTML_TAG_ASIDE, OS64_HTML_TAG_BLOCKQUOTE, OS64_HTML_TAG_BODY,
        OS64_HTML_TAG_DIV, OS64_HTML_TAG_FOOTER, OS64_HTML_TAG_H1, OS64_HTML_TAG_H2,
        OS64_HTML_TAG_H3, OS64_HTML_TAG_H4, OS64_HTML_TAG_H5, OS64_HTML_TAG_H6,
        OS64_HTML_TAG_HEADER, OS64_HTML_TAG_MAIN, OS64_HTML_TAG_NAV, OS64_HTML_TAG_P,
        OS64_HTML_TAG_SECTION, OS64_HTML_TAG_SPAN};
    if (!e || e->kind != ELEMENT || e->ns != OS64_HTML_NS_HTML)
        return false;
    for (size_t i = 0; i < H_ARRAY(kHosts); i++)
        if (e->tag == kHosts[i])
            return true;
    return os64_html_custom_name(e->name);
}

os64_html_node_t *os64_html_attach_shadow(os64_html_document_t *doc, os64_html_node_t *host,
                                          uint8_t options, int64_t *status)
{
    HDoc *d = (HDoc *)doc;
    uint8_t mode = options & (OS64_HTML_SHADOW_OPEN | OS64_HTML_SHADOW_CLOSED);
    uint8_t known = OS64_HTML_SHADOW_OPEN | OS64_HTML_SHADOW_CLOSED | OS64_HTML_SHADOW_DELEGATES_FOCUS |
                    OS64_HTML_SHADOW_CLONABLE | OS64_HTML_SHADOW_SERIALIZABLE;
    if (!d || !host || !ours(d, host) || host->kind != ELEMENT ||
        (mode != OS64_HTML_SHADOW_OPEN && mode != OS64_HTML_SHADOW_CLOSED) || (options & ~known)) {
        say(status, OS64_HTML_BAD_ARGUMENT);
        return NULL;
    }
    if (!os64_html_valid_shadow_host(host) || host->shadow_root) {
        say(status, OS64_HTML_NOT_SUPPORTED);
        return NULL;
    }
    int64_t why = OS64_HTML_OK;
    HNode *root = shadow_new(d, host, options, &why);
    if (root) {
        d_version_advance(d);
        d_shadow_attached(d, host);
    }
    say(status, why);
    return root;
}

bool os64_html_shadow_declarative(const os64_html_node_t *root)
{
    return os64_html_shadow_host(root) && (root->shadow & OS64_HTML_SHADOW_DECLARATIVE);
}

void os64_html_shadow_undeclare(os64_html_document_t *doc, os64_html_node_t *root)
{
    if (doc && os64_html_shadow_host(root) && ours((HDoc *)doc, root))
        root->shadow &= (uint8_t)~OS64_HTML_SHADOW_DECLARATIVE;
}

const os64_html_node_t *os64_html_shadow_host(const os64_html_node_t *n)
{
    const HNode *owner = n && n->kind == FRAGMENT ? host(n) : NULL;
    return owner && owner->shadow_root == n ? owner : NULL;
}

const os64_html_node_t *os64_html_template_host(const os64_html_node_t *n)
{
    const HNode *owner = n && n->kind == FRAGMENT ? host(n) : NULL;
    return owner && owner->template_contents == n ? owner : NULL;
}

const os64_html_node_t *os64_html_shadow_including_parent(const os64_html_node_t *n)
{
    return !n ? NULL : n->parent ? n->parent : os64_html_shadow_host(n);
}

const os64_html_node_t *os64_html_shadow_including_root(const os64_html_node_t *n)
{
    for (const os64_html_node_t *up = os64_html_shadow_including_parent(n); up;
         up = os64_html_shadow_including_parent(n))
        n = up;
    return n;
}

const os64_html_node_t *os64_html_retarget(const os64_html_node_t *a, const os64_html_node_t *b)
{
    for (;;) {
        const os64_html_node_t *root = a;
        while (root && root->parent)
            root = root->parent;
        const os64_html_node_t *host = os64_html_shadow_host(root);
        if (!host)
            return a;
        for (const os64_html_node_t *at = b; at; at = os64_html_shadow_including_parent(at))
            if (at == root)
                return a;
        a = host;
    }
}

const os64_html_node_t *os64_html_shadow_including_next(const os64_html_node_t *root,
                                                        const os64_html_node_t *n)
{
    if (!root || !n)
        return NULL;
    if (n->shadow_root)
        return n->shadow_root;
    if (n->first_child)
        return n->first_child;
    while (n != root) {
        if (n->next)
            return n->next;
        /* A shadow tree is done: its host's own children come next. */
        const os64_html_node_t *owner = os64_html_shadow_host(n);
        if (owner) {
            if (owner->first_child)
                return owner->first_child;
            n = owner;
        } else
            n = n->parent;
    }
    return NULL;
}

/* ── Clone ───────────────────────────────────────────────────────────── */

/* Names in permanent document chunks may be shared. Packed fragment names
 * and foreign names are copied so reclaiming their source cannot dangle a clone. */
static bool string_for(HDoc *d, bool foreign, const char *from, const char **out, int64_t *why)
{
    *out = from;
    if (!foreign || !from)
        return true;
    size_t len = h_len(from);
    char *copy = d_permanent(d, len + 1, why);
    if (!copy)
        return false;
    for (size_t i = 0; i < len; i++)
        copy[i] = from[i];
    *out = copy;
    return true;
}
static HNode *clone_one(HDoc *d, const HNode *from, bool foreign, int64_t *why)
{
    if (from->kind == TEXT || from->kind == COMMENT || from->kind == PI) {
        char *bytes = bytes_new(d, from->text, from->text_len, why);
        HNode *n = bytes ? node_new(d, from->kind, why) : NULL;
        if (!n) {
            h_free(d, bytes);
            return NULL;
        }
        if (from->kind == PI && !string_for(d, foreign, from->name, &n->name, why)) {
            h_free(d, bytes);
            return NULL;
        }
        n->text = bytes;
        n->text_len = from->text_len;
        *h_word(n) = from->text_len + 1;
        n->cdata = from->cdata;
        return n;
    }
    HNode *n = node_new(d, from->kind, why);
    if (!n)
        return NULL;
    n->ns = from->ns;
    n->tag = from->tag;
    /* With the tag, before a copy below can fail: a reclaim uncounts it. */
    d->iframes += d_iframe(n);
    bool copy_strings = foreign || (from->kind == ELEMENT && (*h_word(from) & H_ATTRS_INLINE));
    if (!string_for(d, copy_strings, from->name, &n->name, why) ||
        !string_for(d, copy_strings, from->prefix, &n->prefix, why) ||
        !string_for(d, copy_strings, from->namespace_uri, &n->namespace_uri, why) ||
        !string_for(d, copy_strings, from->public_id, &n->public_id, why) ||
        !string_for(d, copy_strings, from->system_id, &n->system_id, why))
        return NULL;
    if (from->kind == ELEMENT) {
        /* Permanent parser lists can be shared inside their document;
         * private and inline lists need a copy. */
        if (foreign) {
            if (!attrs_copy(d, from->attrs, false, &n->attrs, why))
                return NULL;
            *h_word(n) |= H_ATTRS_PRIVATE;
        } else if (!d_attrs_inherit(d, from, n, why))
            return NULL;
        d->form_inputs += d_form_input(n);
        if (from->template_contents && !contents_new(d, n, why))
            return NULL;
        /* DOM's clone gives a clonable host's copy a root of its own with
         * the same options; os64_html_clone fills it. */
        if (from->shadow_root && (from->shadow_root->shadow & OS64_HTML_SHADOW_CLONABLE) &&
            !shadow_new(d, n, from->shadow_root->shadow, why))
            return NULL;
    }
    return n;
}

os64_html_node_t *os64_html_clone(os64_html_document_t *doc, const os64_html_node_t *node,
                                  bool deep, int64_t *status)
{
    HDoc *d = (HDoc *)doc;
    int64_t why = OS64_HTML_OK;
    if (!d || !node || node->kind == DOCUMENT) {
        say(status, OS64_HTML_BAD_ARGUMENT);
        return NULL;
    }
    /* DOM refuses to clone a shadow root; its host's clone may copy it. */
    if (os64_html_shadow_host(node)) {
        say(status, OS64_HTML_NOT_SUPPORTED);
        return NULL;
    }
    /* A subtree is of one document throughout: nothing puts one document's
     * node under another's. */
    HNode *root = (HNode *)node;
    bool foreign = !ours(d, root);
    /* A shallow clone of a clonable host copies its shadow tree, so it is
     * held to the limit as a deep one is (height_of counts the host's own
     * children too, which only makes the check stricter). */
    bool copies_tree = deep || (root->shadow_root && (root->shadow_root->shadow & OS64_HTML_SHADOW_CLONABLE));
    if (copies_tree && foreign && height_of(root, NULL) > h_depth_limit(d)) {
        say(status, OS64_HTML_TOO_DEEP);
        return NULL;
    }
    HNode *copy = clone_one(d, root, foreign, &why);
    size_t depth = 0;
    /* `at` and `mirror` walk the original and the copy in step: the copy of
     * a node's parent is found by climbing both until the original's side
     * reaches that parent, or the owner whose template contents or clonable
     * shadow root it is (clone_one gave the copy its own). */
    HNode *at = root, *mirror = copy;
    for (HNode *n = deep && copy ? next_in(root, root, &depth, false) : NULL; n;
         n = next_in(root, n, &depth, false)) {
        HNode *made = clone_one(d, n, foreign, &why);
        if (!made) {
            copy = NULL;
            break;
        }
        while (at != n->parent && at->template_contents != n->parent && at->shadow_root != n->parent) {
            HNode *up = at->parent ? at->parent : host(at);
            mirror = mirror->parent ? mirror->parent : host(mirror);
            at = up;
        }
        h_attach(d, at == n->parent ? mirror : at->template_contents == n->parent ? mirror->template_contents
                                                                                   : mirror->shadow_root,
                 NULL, made);
        at = n;
        mirror = made;
    }
    /* DOM copies a clonable shadow tree whether or not the clone is deep:
     * a shallow clone of a host still gets its root's children. */
    for (HNode *c = !deep && copy && copy->shadow_root ? root->shadow_root->first_child : NULL; c;
         c = c->next) {
        HNode *kid = os64_html_clone(doc, c, true, &why);
        if (!kid) {
            copy = NULL;
            break;
        }
        h_attach(d, copy->shadow_root, NULL, kid);
    }
    say(status, why);
    return copy;
}
