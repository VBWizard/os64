/* What a document's `<meta>` elements say of its policies: its
 * Content-Security-Policy (trusted_check.c holds the document to it), and its
 * referrer policy (W3C Referrer Policy §§ 3, 4.1), the word it was born with
 * and then the last a `<meta name=referrer>` said. What a request sends under
 * that one is libway's (way/origin.h, way_referrer_for).
 *
 * The metas are heard one at a time, in document order, since an iframe is
 * under the ones before it and not the ones after (d_frame_policies_note). */
#include "internal.h"

/* The word `node`, a `<meta name=referrer content>`, says: WAY_POLICY_UNSAID
 * for any other node and for a content that is no word. */
static way_policy_t meta_word(const os64_html_node_t *node)
{
    if (node->kind != OS64_HTML_ELEMENT || node->ns != OS64_HTML_NS_HTML || node->tag != OS64_HTML_TAG_META)
        return WAY_POLICY_UNSAID;
    const os64_html_attr_t *name = os64_html_attr_ns(node, NULL, "name");
    if (name == NULL || !os64_streq_nocase(name->value, "referrer")) return WAY_POLICY_UNSAID;
    const os64_html_attr_t *content = os64_html_attr_ns(node, NULL, "content");
    return way_policy_written(WAY_POLICY_WRITER_META, content != NULL ? content->value : NULL);
}

way_policy_t os64_dom_tree_referrer_policy(const os64_html_document_t *document, way_policy_t born)
{
    const os64_html_node_t *root = document != NULL ? document->document : NULL;
    way_policy_t policy = way_policy_or(born, WAY_POLICY_UNSAID);
    for (const os64_html_node_t *at = root; at != NULL; at = d_walk_next(root, at))
        policy = way_policy_or(meta_word(at), policy);
    return policy;
}

way_policy_t os64_dom_referrer_policy(const os64_dom_t *dom)
{
    return dom != NULL ? dom->referrer_policy : WAY_POLICY_UNSAID;
}

/* `put` and `end` are d_frame_policies_note's. */
static void word_heard(os64_dom_t *dom, const os64_html_node_t *meta, const os64_html_node_t *put,
                       const os64_html_node_t *end)
{
    way_policy_t was = dom->referrer_policy;
    dom->referrer_policy = way_policy_or(meta_word(meta), was);
    if (dom->referrer_policy != was) d_frame_policies_note(dom, dom->policies, was, put, end);
}

void d_metas_first(os64_dom_t *dom)
{
    const os64_html_node_t *root = dom->document->document;
    for (const os64_html_node_t *at = root; at != NULL; at = d_walk_next(root, at)) {
        if (at->tag != OS64_HTML_TAG_META) continue;
        d_csp_meta_heard(dom, at, at, NULL);
        word_heard(dom, at, at, NULL);
    }
}

/* Whether `node` is in the document tree itself: a meta in a shadow tree says
 * nothing (HTML's "in a document tree"). */
static bool in_document_tree(const os64_dom_t *dom, const os64_html_node_t *node)
{
    while (node->parent != NULL) node = node->parent;
    return node == dom->document->document;
}

/* A meta put in the document, by a verb or by its parser, and one there whose
 * attribute is set, is read before the verb returns. One taken out takes
 * nothing back, and one put in again is read again. */
void d_metas_changed(os64_dom_t *dom, const os64_html_change_t *change)
{
    if (change->kind == OS64_HTML_CHANGE_ATTR) {
        if (change->target->tag != OS64_HTML_TAG_META || change->attr_ns != NULL ||
            !in_document_tree(dom, change->target)) return;
        bool content = os64_streq(change->attr_name, "content");
        if (content || os64_streq(change->attr_name, "http-equiv"))
            d_csp_meta_heard(dom, change->target, NULL, NULL);
        if (content || os64_streq(change->attr_name, "name")) word_heard(dom, change->target, NULL, NULL);
        return;
    }
    if (change->kind != OS64_HTML_CHANGE_CHILDREN) return;
    /* The first node after all that was put in. */
    const os64_html_node_t *end = change->nadded > 0 ? change->added : NULL;
    for (size_t i = 1; i < change->nadded && end != NULL; i++) end = end->next;
    while (end != NULL && end->next == NULL) end = end->parent;
    if (end != NULL) end = end->next;
    const os64_html_node_t *root = change->added;
    for (size_t i = 0; i < change->nadded && root != NULL; i++, root = root->next)
        for (const os64_html_node_t *at = root; at != NULL; at = d_walk_next(root, at)) {
            if (at->tag != OS64_HTML_TAG_META) continue;
            if (!in_document_tree(dom, change->target)) return;
            d_csp_meta_heard(dom, at, at, end);
            word_heard(dom, at, at, end);
        }
}
