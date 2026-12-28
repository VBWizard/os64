/* The document's referrer policy (W3C Referrer Policy §§ 3, 4.1): the word it
 * was born with, then the last a `<meta name=referrer>` said. What a request
 * sends under it is libway's (way/origin.h, way_referrer_for). */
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

/* `policy`, or the last word a meta under `root` says. */
static way_policy_t metas_under(const os64_html_node_t *root, way_policy_t policy)
{
    for (const os64_html_node_t *at = root; at != NULL; at = d_walk_next(root, at))
        policy = way_policy_or(meta_word(at), policy);
    return policy;
}

way_policy_t os64_dom_tree_referrer_policy(const os64_html_document_t *document, way_policy_t born)
{
    return metas_under(document != NULL ? document->document : NULL, way_policy_or(born, WAY_POLICY_UNSAID));
}

way_policy_t os64_dom_referrer_policy(const os64_dom_t *dom)
{
    return dom != NULL ? dom->referrer_policy : WAY_POLICY_UNSAID;
}

static void heard(os64_dom_t *dom, way_policy_t policy)
{
    way_policy_t was = dom->referrer_policy;
    if (policy == was) return;
    dom->referrer_policy = policy;
    d_frame_policies_note(dom, dom->policies, was);
}

void d_referrer_metas_first(os64_dom_t *dom)
{
    heard(dom, metas_under(dom->document->document, dom->referrer_policy));
}

/* A meta put in the document, by a verb or by its parser, and one there whose
 * `name` or `content` is set, is read before the verb returns. One taken out
 * takes nothing back. */
void d_referrer_changed(os64_dom_t *dom, const os64_html_change_t *change)
{
    if (change->kind == OS64_HTML_CHANGE_ATTR) {
        if (change->target->tag == OS64_HTML_TAG_META && change->attr_ns == NULL &&
            (os64_streq(change->attr_name, "content") || os64_streq(change->attr_name, "name")) &&
            d_in_window_tree(dom, change->target))
            heard(dom, way_policy_or(meta_word(change->target), dom->referrer_policy));
        return;
    }
    if (change->kind != OS64_HTML_CHANGE_CHILDREN) return;
    way_policy_t policy = WAY_POLICY_UNSAID;
    const os64_html_node_t *at = change->added;
    for (size_t i = 0; i < change->nadded && at != NULL; i++, at = at->next)
        for (const os64_html_node_t *node = at; node != NULL; node = d_walk_next(at, node)) {
            way_policy_t word = meta_word(node);
            if (word != WAY_POLICY_UNSAID) policy = word;
        }
    if (policy != WAY_POLICY_UNSAID && d_in_window_tree(dom, change->target)) heard(dom, policy);
}
