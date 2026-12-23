#include "internal.h"

typedef struct {
    char *out;
    size_t cap, length;
    bool scripting;
} SWriter;
static void bytes(SWriter *w, const char *s, size_t len)
{
    size_t room = w->cap && w->length < w->cap - 1 ? w->cap - 1 - w->length : 0;
    size_t copy = len < room ? len : room;
    for (size_t i = 0; i < copy; i++)
        w->out[w->length + i] = s[i];
    w->length = len > SIZE_MAX - w->length ? SIZE_MAX : w->length + len;
}
static void literal(SWriter *w, const char *s)
{
    bytes(w, s, h_len(s));
}
static bool html(const HNode *n)
{
    return n && n->kind == OS64_HTML_ELEMENT && n->ns == OS64_HTML_NS_HTML;
}
static bool is_void(const HNode *n)
{
    return html(n) && h_in(n->name, "area base basefont bgsound br col embed frame hr img input "
                                  "keygen link meta param source track wbr");
}
static bool raw_parent(const HNode *n, bool scripting)
{
    return html(n) && (h_in(n->name, "style script xmp iframe noembed noframes plaintext") ||
                       (scripting && h_eq(n->name, "noscript")));
}
static void escaped(SWriter *w, const char *s, size_t len, bool attribute)
{
    size_t start = 0;
    for (size_t i = 0; i < len; i++) {
        const char *replacement = NULL;
        size_t take = 1;
        if (s[i] == '&')
            replacement = "&amp;";
        else if (s[i] == '<')
            replacement = "&lt;";
        else if (s[i] == '>')
            replacement = "&gt;";
        else if (attribute && s[i] == '"')
            replacement = "&quot;";
        else if ((unsigned char)s[i] == 0xc2 && i + 1 < len && (unsigned char)s[i + 1] == 0xa0) {
            replacement = "&nbsp;";
            take = 2;
        }
        if (replacement) {
            bytes(w, s + start, i - start);
            literal(w, replacement);
            i += take - 1;
            start = i + 1;
        }
    }
    if (len > start)
        bytes(w, s + start, len - start);
}
static const HNode *children(const HNode *n)
{
    if (is_void(n))
        return NULL;
    return html(n) && h_eq(n->name, "template") && n->template_contents
               ? n->template_contents : n->first_child;
}
/* An element's tag name as HTML's serialization writes it: the local name
 * in the HTML, SVG and MathML namespaces, the qualified name (prefix ':'
 * local name) in any other or none. A node of an XML document's arena keeps
 * its prefix whatever its namespace: the standard serializes such a
 * document as XML, which keeps prefixes, and this HTML serializer stands in
 * for that one (DEBTS.md, script-visible XML documents). A doctype is its
 * name. */
static void qualified(SWriter *w, const HNode *n)
{
    bool known = n->kind == OS64_HTML_ELEMENT && !n->xml_document &&
                 (n->ns == OS64_HTML_NS_HTML || n->ns == OS64_HTML_NS_SVG || n->ns == OS64_HTML_NS_MATHML);
    if (n->prefix && !known) {
        literal(w, n->prefix);
        literal(w, ":");
    }
    literal(w, n->name);
}
static bool open_node(SWriter *w, const HNode *n)
{
    switch (n->kind) {
    case OS64_HTML_ELEMENT:
        literal(w, "<");
        qualified(w, n);
        for (const HAttr *a = n->attrs; a; a = a->next) {
            literal(w, " ");
            /* Records already retain namespace-adjusted qualified spelling. */
            literal(w, a->name);
            literal(w, "=\"");
            escaped(w, a->value, h_len(a->value), true);
            literal(w, "\"");
        }
        literal(w, ">");
        return !is_void(n);
    case OS64_HTML_TEXT:
        if (raw_parent(n->parent, w->scripting))
            bytes(w, n->text, n->text_len);
        else
            escaped(w, n->text, n->text_len, false);
        return false;
    case OS64_HTML_PI:
        literal(w, "<?");
        literal(w, n->name);
        literal(w, " ");
        bytes(w, n->text, n->text_len);
        literal(w, ">");
        return false;
    case OS64_HTML_COMMENT:
        literal(w, "<!--");
        bytes(w, n->text, n->text_len);
        literal(w, "-->");
        return false;
    case OS64_HTML_DOCTYPE:
        literal(w, "<!DOCTYPE ");
        qualified(w, n);
        literal(w, ">");
        return false;
    case OS64_HTML_DOCUMENT:
    case OS64_HTML_FRAGMENT:
        return true;
    }
    return false;
}
static void close_node(SWriter *w, const HNode *n)
{
    if (n->kind == OS64_HTML_ELEMENT && !is_void(n)) {
        literal(w, "</");
        qualified(w, n);
        literal(w, ">");
    }
}
static const HNode *above(const HNode *n)
{
    return n->kind == OS64_HTML_FRAGMENT && !n->parent ? (const HNode *)*h_word(n) : n->parent;
}
/* Whether `host`'s shadow root is written (getHTML's options, html.h). */
static bool picked(const HNode *host, const os64_html_shadow_pick_t *pick)
{
    const HNode *root = host->shadow_root;
    if (!pick || !root)
        return false;
    if (pick->serializable && (root->shadow & OS64_HTML_SHADOW_SERIALIZABLE))
        return true;
    size_t low = 0, high = pick->count;
    while (low < high) {
        size_t mid = low + (high - low) / 2;
        if (pick->roots[mid] == root)
            return true;
        if ((uintptr_t)pick->roots[mid] < (uintptr_t)root)
            low = mid + 1;
        else
            high = mid;
    }
    return false;
}
/* A picked root is written as the template that would make it again, its
 * attributes in the standard's order. */
static void open_root(SWriter *w, const HNode *root)
{
    literal(w, root->shadow & OS64_HTML_SHADOW_OPEN ? "<template shadowrootmode=\"open\""
                                                    : "<template shadowrootmode=\"closed\"");
    if (root->shadow & OS64_HTML_SHADOW_DELEGATES_FOCUS)
        literal(w, " shadowrootdelegatesfocus=\"\"");
    if (root->shadow & OS64_HTML_SHADOW_SERIALIZABLE)
        literal(w, " shadowrootserializable=\"\"");
    if (root->shadow & OS64_HTML_SHADOW_CLONABLE)
        literal(w, " shadowrootclonable=\"\"");
    literal(w, ">");
}
/* The host when `n` is a root being written as a template: never the node
 * the walk began at, and never without a pick, so innerHTML's walk asks
 * nothing more of a node than it did. */
static const HNode *written_root(const HNode *n, const HNode *top, const os64_html_shadow_pick_t *pick)
{
    return pick && n != top && n->kind == OS64_HTML_FRAGMENT ? os64_html_shadow_host(n) : NULL;
}
static void close_node_or_root(SWriter *w, const HNode *n, const HNode *host)
{
    if (host)
        literal(w, "</template>");
    else
        close_node(w, n);
}
size_t os64_html_serialize(const os64_html_node_t *node, bool children_only,
                           bool scripting, char *out, size_t cap)
{
    return os64_html_serialize_with(node, children_only, scripting, NULL, out, cap);
}
/* One walk for both: a picked host's root comes before the host's children,
 * as a node whose next is the host's first child and whose parent is the
 * host, so leaving it goes on to them, or closes the host. */
size_t os64_html_serialize_with(const os64_html_node_t *node, bool children_only, bool scripting,
                                const os64_html_shadow_pick_t *pick, char *out, size_t cap)
{
    SWriter w = {out, out ? cap : 0, 0, scripting};
    if (node && ! (children_only && is_void(node))) {
        const HNode *root = node;
        if (children_only && html(root) && h_eq(root->name, "template") && root->template_contents)
            root = root->template_contents;
        const HNode *n = !children_only ? root : picked(root, pick) ? root->shadow_root : root->first_child;
        while (n) {
            const HNode *host = written_root(n, root, pick);
            bool descend;
            if (host) {
                open_root(&w, n);
                descend = true;
            } else
                descend = open_node(&w, n);
            const HNode *child = !descend ? NULL : host ? n->first_child
                                 : picked(n, pick) ? n->shadow_root : children(n);
            if (child) {
                n = child;
                continue;
            }
            if (descend)
                close_node_or_root(&w, n, host);
            for (;;) {
                host = written_root(n, root, pick);
                if (n == root || (host ? host->first_child : n->next))
                    break;
                n = above(n);
                if (!n || (children_only && n == root))
                    break;
                close_node_or_root(&w, n, written_root(n, root, pick));
            }
            if (!n || n == root)
                break;
            n = host ? host->first_child : n->next;
        }
    }
    if (w.cap)
        w.out[w.length < w.cap ? w.length : w.cap - 1] = 0;
    return w.length;
}
