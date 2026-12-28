#include "internal.h"
#include "os64/fmt.h"

void d_fold(char *text)
{
    for (; *text != '\0'; text++)
        if (*text >= 'A' && *text <= 'Z') *text += 'a' - 'A';
}

/* QuickJS emits unmatched UTF-16 surrogates as three-byte UTF-8 sequences.
 * Replace these and embedded NUL before crossing native text contracts. */
/* The copy is booked to d_string's caller (os64/mem.h, the `_from` doors):
 * which binding was handed a string that size is the question. */
bool __attribute__((noinline)) d_string(os64_dom_t *dom, JSContext *ctx, JSValueConst value, DString *out)
{
    const void *caller = __builtin_return_address(0);
    if (!d_context(dom, ctx, OS64_JS_ABI_ID)) return false;
    size_t length;
    const char *source = JS_ToCStringLen(ctx, &length, value);
    if (source == NULL) return false;
    size_t extra = 0;
    for (size_t i = 0; i < length; i++) if (source[i] == '\0') {
        if (extra > SIZE_MAX - 2) { JS_FreeCString(ctx, source); goto quota; }
        extra += 2;
    }
    if (length == SIZE_MAX || extra > SIZE_MAX - length - 1) {
        JS_FreeCString(ctx, source);
        goto quota;
    }
    char *copy = d_alloc_kind_from(dom, length + extra + 1, OS64_DOM_MEM_TEXT, caller);
    if (copy == NULL) { JS_FreeCString(ctx, source); goto quota; }
    size_t n = 0;
    for (size_t i = 0; i < length;) {
        unsigned char c = (unsigned char)source[i];
        if (c == 0) {
            copy[n++] = (char)0xef; copy[n++] = (char)0xbf; copy[n++] = (char)0xbd;
            i++;
        } else if (c == 0xed && i + 2 < length &&
                   (unsigned char)source[i + 1] >= 0xa0 &&
                   (unsigned char)source[i + 1] <= 0xbf) {
            copy[n++] = (char)0xef; copy[n++] = (char)0xbf; copy[n++] = (char)0xbd;
            i += 3;
        } else copy[n++] = source[i++];
    }
    copy[n] = '\0';
    JS_FreeCString(ctx, source);
    out->data = copy;
    out->length = n;
    return true;
quota:
    d_error(ctx, "QuotaExceededError", "DOM string quota exceeded");
    return false;
}

void d_string_free(os64_dom_t *dom, DString *string)
{
    d_free(dom, string->data);
    string->data = NULL;
    string->length = 0;
}

static bool name_space(unsigned char c)
{
    return c == '\t' || c == '\n' || c == '\f' || c == '\r' || c == ' ';
}

static bool name_alpha(unsigned char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

bool d_attribute_name_valid(const char *text)
{
    const unsigned char *at = (const unsigned char *)text;
    if (*at == 0) return false;
    for (; *at != 0; at++)
        if (name_space(*at) || *at == '/' || *at == '=' || *at == '>') return false;
    return true;
}

bool d_element_name_valid(const char *text)
{
    const unsigned char *at = (const unsigned char *)text;
    if (*at == 0) return false;
    if (name_alpha(*at)) {
        for (; *at != 0; at++)
            if (name_space(*at) || *at == '/' || *at == '>') return false;
        return true;
    }
    if (*at != ':' && *at != '_' && *at < 0x80) return false;
    for (at++; *at != 0; at++)
        if (!name_alpha(*at) && !(*at >= '0' && *at <= '9') && *at != '-' &&
            *at != '.' && *at != ':' && *at != '_' && *at < 0x80) return false;
    return true;
}

static const os64_html_node_t *text_next(const os64_html_node_t *root,
                                         const os64_html_node_t *node)
{
    if (node->first_child != NULL) return node->first_child;
    while (node != root) {
        if (node->next != NULL) return node->next;
        node = node->parent;
    }
    return NULL;
}

JSValue d_content_get(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node,
                      int property)
{
    if (!d_context(dom, ctx, OS64_JS_ABI_ID)) return JS_EXCEPTION;
    if (property == D_INNER_HTML || property == D_OUTER_HTML) {
        /* A ShadowRoot's innerHTML is its children's, as an element's is. */
        bool root = property == D_INNER_HTML && os64_html_shadow_host(node) != NULL;
        if (node->kind != OS64_HTML_ELEMENT && !root) return JS_ThrowTypeError(ctx, "HTML requires an element");
        bool scripting = d_scripting(dom, node);
        size_t length = os64_html_serialize(node, property == D_INNER_HTML, scripting, NULL, 0);
        char *buffer = length == SIZE_MAX ? NULL : d_alloc_kind(dom, length + 1, OS64_DOM_MEM_TEXT);
        if (buffer == NULL) return d_error(ctx, "QuotaExceededError", "DOM serialization quota exceeded");
        os64_html_serialize(node, property == D_INNER_HTML, scripting, buffer, length + 1);
        JSValue result = JS_NewStringLen(ctx, buffer, length);
        d_free(dom, buffer);
        return result;
    }
    if (node->kind == OS64_HTML_TEXT || node->kind == OS64_HTML_COMMENT || node->kind == OS64_HTML_PI)
        return JS_NewStringLen(ctx, node->text != NULL ? node->text : "", node->text_len);
    if (property == D_DATA) return JS_ThrowTypeError(ctx, "data requires a character-data node");
    if (property == D_NODE_VALUE || node->kind == OS64_HTML_DOCUMENT || node->kind == OS64_HTML_DOCTYPE)
        return JS_NULL;
    size_t length = 0;
    for (const os64_html_node_t *at = node->first_child; at != NULL; at = text_next(node, at))
        if (at->kind == OS64_HTML_TEXT) {
            if (at->text_len > SIZE_MAX - length) return d_error(ctx, "QuotaExceededError", "DOM text quota exceeded");
            length += at->text_len;
        }
    char *buffer = length == SIZE_MAX ? NULL : d_alloc_kind(dom, length + 1, OS64_DOM_MEM_TEXT);
    if (buffer == NULL) return d_error(ctx, "QuotaExceededError", "DOM text quota exceeded");
    size_t offset = 0;
    for (const os64_html_node_t *at = node->first_child; at != NULL; at = text_next(node, at))
        if (at->kind == OS64_HTML_TEXT) {
            os64_memcpy(buffer + offset, at->text, at->text_len);
            offset += at->text_len;
        }
    buffer[length] = '\0';
    JSValue result = JS_NewStringLen(ctx, buffer, length);
    d_free(dom, buffer);
    return result;
}

/* libhtml retains current-document metadata when children become detached. */
int64_t d_replace_content(os64_dom_t *dom, os64_html_node_t *parent,
                           os64_html_node_t *replacement)
{
    dom = d_owner(dom, parent);
    DNativeVerb verb;
    d_verb_begin(dom, &verb);
    int64_t status = os64_page_node_replace_children(dom->state, parent, replacement);
    d_verb_end(dom, &verb);
    return status;
}

static JSValue outer_html_set(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, JSValueConst value);

JSValue d_content_set(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node,
                      int property, JSValueConst value)
{
    if (!d_context(dom, ctx, OS64_JS_ABI_ID)) return JS_EXCEPTION;
    bool own = property == D_SCRIPT_CONTENT;
    if (own) property = D_TEXT_CONTENT;
    if (property == D_OUTER_HTML) return outer_html_set(dom, ctx, node, value);
    if (property == D_DATA && node->kind != OS64_HTML_TEXT && node->kind != OS64_HTML_COMMENT &&
        node->kind != OS64_HTML_PI)
        return JS_ThrowTypeError(ctx, "data requires a character-data node");
    /* A ShadowRoot's innerHTML parses with its host as the context. */
    const os64_html_node_t *context = property == D_INNER_HTML && os64_html_shadow_host(node) != NULL
        ? os64_html_shadow_host(node) : node;
    if (property == D_INNER_HTML && context->kind != OS64_HTML_ELEMENT)
        return JS_ThrowTypeError(ctx, "innerHTML requires an element");
    DString string = {0};
    /* innerHTML is a Trusted Types sink (TRUSTED_TYPES.md § 3.1, rows 1
     * and 4), an HTML document's with parser options to judge. A script's
     * textContent's is its own member's (elements.c): this function is
     * other members' way to set an element's text too, whose value is a
     * plain string. */
    DHtmlOptions options = {0};
    bool converted;
    if (property == D_INNER_HTML) {
        const DTrustedSink *sink = context != node ? D_SINK_OF("ShadowRoot", "innerHTML", D_SINK_SET, D_EMPTY_NULL)
                                                   : D_SINK_OF("Element", "innerHTML", D_SINK_SET, D_EMPTY_NULL);
        converted = d_trusted_fragment(dom, node, ctx, sink, value, &options, &string);
    } else if (JS_IsNull(value) ||
               (JS_IsUndefined(value) && (property == D_NODE_VALUE || property == D_TEXT_CONTENT))) {
        JSValue empty = JS_NewString(ctx, "");
        converted = !JS_IsException(empty) && d_string(dom, ctx, empty, &string);
        JS_FreeValue(ctx, empty);
    } else {
        converted = d_string(dom, ctx, value, &string);
    }
    if (!converted) return JS_EXCEPTION;
    dom = d_owner(dom, node);
    int64_t status = OS64_HTML_OK;
    if (property == D_NODE_VALUE && node->kind != OS64_HTML_TEXT && node->kind != OS64_HTML_COMMENT &&
        node->kind != OS64_HTML_PI) {
        d_string_free(dom, &string);
        return JS_UNDEFINED;
    }
    if (property == D_INNER_HTML) {
        const os64_html_node_t *parse_context = d_fragment_context(dom, context, &status);
        os64_html_node_t *fragment = parse_context == NULL ? NULL :
            os64_html_parse_fragment(dom->document, parse_context, string.data,
                                               string.length, d_scripting(dom, context), &status);
        const os64_html_node_t *into = node->template_contents != NULL ? node->template_contents : node;
        /* A script innerHTML inserts never runs: it is born started, unless
         * a default policy's parser options run it, as setHTMLUnsafe's do.
         * An iframe it connects hears its birth load before the setter
         * returns. */
        if (fragment != NULL && options.run) {
            d_string_free(dom, &string);
            os64_html_hold(dom->document, fragment);
            d_members_made(fragment);
            int placed = d_tree_change(dom, ctx, D_REPLACE_CHILDREN, into, fragment, NULL);
            os64_html_release(dom->document, fragment);
            return placed == 0 ? JS_UNDEFINED : JS_EXCEPTION;
        }
        if (fragment != NULL && d_script_mark_tree(dom, fragment, true) < 0) status = OS64_HTML_NO_MEMORY;
        else if (fragment != NULL) status = d_replace_content(dom, (os64_html_node_t *)into, fragment);
        if (status >= 0 && fragment != NULL && node->template_contents == NULL && d_births_under(dom, node) < 0) {
            d_string_free(dom, &string);
            return JS_EXCEPTION;
        }
    } else if (node->kind == OS64_HTML_TEXT || node->kind == OS64_HTML_COMMENT || node->kind == OS64_HTML_PI)
        status = os64_page_node_set_text(d_owner(dom, node)->state, (os64_html_node_t *)node, string.data, string.length);
    else if (node->kind == OS64_HTML_ELEMENT || node->kind == OS64_HTML_FRAGMENT) {
        os64_html_node_t *replacement = NULL;
        if (string.length != 0)
            replacement = os64_html_create_text(dom->document, string.data, string.length, &status);
        DScriptGiven given;
        if (own) d_script_give(dom, &given, node, &string);
        if (status == OS64_HTML_OK) status = d_replace_content(dom, (os64_html_node_t *)node, replacement);
        if (own) d_script_given_end(dom, &given);
    }
    d_string_free(dom, &string);
    if (status < 0) return d_html_error(ctx, status);
    /* A connected script's own content, set (d_script_filled answers for a
     * node that is none). */
    return node->first_child != NULL && d_script_filled(dom, node) < 0 ? JS_EXCEPTION : JS_UNDEFINED;
}

/* ── setHTMLUnsafe, its partials, and getHTML (HTML § 8.5) ──────────────
 * members.c's F_HTML rows, on Element, CharacterData and ShadowRoot, after
 * their brand checks. Markup is parsed as innerHTML's is, with a context
 * the member names, except that with shadow trees on a declarative
 * template makes its host's root (libhtml's declarative door), and the
 * parsed fragment goes in by the verb replaceChildren, append, prepend,
 * before, after or replaceWith already is, which makes the records. A
 * script in it never runs, unless the options' `runScripts` says so: then
 * it is a script like one a script made, and the verb runs it. */

/* libhtml asks this for each host a declarative template would give a
 * root: a definition that disables shadows leaves the template as it is.
 * The host is in the parse's own document, so the definition is found by
 * name in the binding's registry, as an autonomous element's is. */
static bool html_refused(void *opaque, const os64_html_node_t *host)
{
    return d_custom_name_disables_shadow(opaque, host);
}

/* (SetHTMLUnsafeOptions or TrustedHTMLParserOptions): undefined, null, a
 * policy's trusted options, known by their brand and read no further, or a
 * dictionary. Any other value is refused in Chrome's words, which for
 * setHTMLUnsafe and parseHTMLUnsafe are its overloads' (Chrome 159: the
 * options page of tools/tt_captures). */
int d_html_options(JSContext *ctx, const char *op, const char *interface, int argc, JSValueConst *argv,
                   DHtmlOptions *into)
{
    JSValueConst options = argc > 1 ? argv[1] : JS_UNDEFINED;
    if (d_trusted_parser_options(options, &into->run)) {
        into->from = D_OPTIONS_TRUSTED;
        return 0;
    }
    if (!JS_IsUndefined(options) && !JS_IsNull(options) && !JS_IsObject(options)) {
        bool overloaded = os64_streq(op, "setHTMLUnsafe") || os64_streq(op, "parseHTMLUnsafe");
        d_failed_to(ctx, op, interface, overloaded && JS_GetErrorDialect(ctx) == JS_ERROR_DIALECT_V8
                    ? "Overload resolution failed."
                    : "The provided value is not of type '(SetHTMLUnsafeOptions or TrustedHTMLParserOptions)'.");
        return -1;
    }
    return d_html_options_value(ctx, options, into->from == D_OPTIONS_READ ? &into->run : NULL);
}

/* SetHTMLUnsafeOptions: undefined, null or an object, its members read in
 * WebIDL's order. `runScripts` goes to `*run`, false when it is absent; a
 * member that has none (parseHTMLUnsafe) passes NULL and it is not read.
 * yonder has no Sanitizer, and handing markup a page asked to have filtered
 * back unfiltered would be worse than refusing it, so a sanitizer of any
 * value is NotSupportedError. 0, or -1 thrown. */
int d_html_options_value(JSContext *ctx, JSValueConst options, bool *run)
{
    if (run != NULL) *run = false;
    if (JS_IsUndefined(options) || JS_IsNull(options)) return 0;
    if (run != NULL) {
        JSValue v = d_dictionary_get(ctx, options, "runScripts");
        int truth = JS_IsException(v) ? -1 : JS_ToBool(ctx, v);
        JS_FreeValue(ctx, v);
        if (truth < 0) return -1;
        *run = truth != 0;
    }
    JSValue sanitizer = d_dictionary_get(ctx, options, "sanitizer");
    if (JS_IsException(sanitizer)) return -1;
    bool given = !JS_IsUndefined(sanitizer);
    JS_FreeValue(ctx, sanitizer);
    if (given) {
        d_error(ctx, "NotSupportedError", "This browser has no Sanitizer to filter the markup with");
        return -1;
    }
    return 0;
}

/* A node's place for a partial that goes beside it: its parent, and the
 * context its markup is parsed in, the parent element or a root's host.
 * 0 with no parent, 1 with one, -1 thrown: a document, a fragment that is
 * no root, and an html element take no markup beside a child. */
static int html_beside(JSContext *ctx, const os64_html_node_t *node, const os64_html_node_t **parent,
                       const os64_html_node_t **context)
{
    *parent = node->parent;
    if (*parent == NULL) return 0;
    *context = (*parent)->kind == OS64_HTML_FRAGMENT ? os64_html_shadow_host(*parent) : *parent;
    if (*context == NULL || (*context)->kind != OS64_HTML_ELEMENT ||
        ((*context)->ns == OS64_HTML_NS_HTML && (*context)->tag == OS64_HTML_TAG_HTML)) {
        d_error(ctx, "HierarchyRequestError", "Markup cannot be inserted here");
        return -1;
    }
    return 1;
}

/* Sorted by address, for os64_html_serialize_with's search. */
static void roots_sort(const os64_html_node_t **v, size_t n)
{
    for (size_t gap = n / 2; gap > 0; gap /= 2)
        for (size_t i = gap; i < n; i++)
            for (size_t j = i; j >= gap && (uintptr_t)v[j - gap] > (uintptr_t)v[j]; j -= gap) {
                const os64_html_node_t *t = v[j];
                v[j] = v[j - gap];
                v[j - gap] = t;
            }
}

/* getHTML(options): GetHTMLOptions' members in WebIDL's order,
 * serializableShadowRoots then shadowRoots, a sequence of ShadowRoot. */
static JSValue get_html(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, int argc, JSValueConst *argv)
{
    JSValueConst options = argc > 0 ? argv[0] : JS_UNDEFINED;
    os64_html_shadow_pick_t pick = {false, NULL, 0};
    const os64_html_node_t **roots = NULL;
    if (!JS_IsUndefined(options) && !JS_IsNull(options)) {
        if (!JS_IsObject(options)) return JS_ThrowTypeError(ctx, "The options are not a GetHTMLOptions dictionary");
        JSValue v = d_dictionary_get(ctx, options, "serializableShadowRoots");
        int serializable = JS_IsException(v) ? -1 : JS_ToBool(ctx, v);
        JS_FreeValue(ctx, v);
        if (serializable < 0) return JS_EXCEPTION;
        pick.serializable = serializable != 0;
        v = d_dictionary_get(ctx, options, "shadowRoots");
        if (JS_IsException(v)) return JS_EXCEPTION;
        if (!JS_IsUndefined(v)) {
            JSValue *items = NULL;
            size_t count = 0;
            int got = JS_IsObject(v) ? d_sequence(dom, ctx, v, D_SEQUENCE_MAX, &items, &count)
                                     : (JS_ThrowTypeError(ctx, "shadowRoots is not a sequence"), -1);
            JS_FreeValue(ctx, v);
            if (got < 0) return JS_EXCEPTION;
            roots = count != 0 ? d_alloc(dom, count * sizeof(*roots)) : NULL;
            if (count != 0 && roots == NULL) {
                d_sequence_free(ctx, items, count);
                return d_error(ctx, "QuotaExceededError", "DOM serialization quota exceeded");
            }
            for (size_t i = 0; i < count; i++) {
                const os64_html_node_t *root =
                    JS_GetOpaque(items[i], dom->node_class) != NULL ? d_node(dom, ctx, items[i]) : NULL;
                if (root == NULL || os64_html_shadow_host(root) == NULL) {
                    d_sequence_free(ctx, items, count);
                    d_free(dom, roots);
                    return JS_HasException(ctx) ? JS_EXCEPTION
                                                : JS_ThrowTypeError(ctx, "shadowRoots holds something that is no ShadowRoot");
                }
                roots[i] = root;
            }
            d_sequence_free(ctx, items, count);
            roots_sort(roots, count);
            pick.roots = roots;
            pick.count = count;
        }
    }
    bool scripting = d_scripting(dom, node);
    size_t length = os64_html_serialize_with(node, true, scripting, &pick, NULL, 0);
    char *buffer = length == SIZE_MAX ? NULL : d_alloc_kind(dom, length + 1, OS64_DOM_MEM_TEXT);
    if (buffer == NULL) {
        d_free(dom, roots);
        return d_error(ctx, "QuotaExceededError", "DOM serialization quota exceeded");
    }
    os64_html_serialize_with(node, true, scripting, &pick, buffer, length + 1);
    d_free(dom, roots);
    JSValue result = JS_NewStringLen(ctx, buffer, length);
    d_free(dom, buffer);
    return result;
}

JSValue d_html_member(os64_dom_t *dom, JSContext *ctx, JSValueConst self, const os64_html_node_t *node, int magic,
                      int argc, JSValueConst *argv)
{
    (void)self;
    if (!d_context(dom, ctx, OS64_JS_ABI_ID)) return JS_EXCEPTION;
    if (magic == D_HTML_GET) return get_html(dom, ctx, node, argc, argv);
    if (argc < 1) return JS_ThrowTypeError(ctx, "1 argument required, but only 0 present.");
    /* The arguments first: converting them runs script, which may move the
     * node, so its parent is read after. */
    DString markup = {0};
    /* Each is a Trusted Types sink (TRUSTED_TYPES.md § 3.1, row 5). Those
     * that go beside a node are named for Node, whatever holds them. */
    static const char *const kOps[] = {
        [D_HTML_SET] = "setHTMLUnsafe", [D_HTML_APPEND] = "appendHTMLUnsafe",
        [D_HTML_PREPEND] = "prependHTMLUnsafe", [D_HTML_BEFORE] = "beforeHTMLUnsafe",
        [D_HTML_AFTER] = "afterHTMLUnsafe", [D_HTML_REPLACE_WITH] = "replaceWithHTMLUnsafe"
    };
    bool beside = magic == D_HTML_BEFORE || magic == D_HTML_AFTER || magic == D_HTML_REPLACE_WITH;
    const char *interface = os64_html_shadow_host(node) != NULL ? "ShadowRoot"
                          : node->kind == OS64_HTML_ELEMENT ? "Element" : "CharacterData";
    char name[40];
    os64_snprintf(name, sizeof(name), "%s %s", beside ? "Node" : interface, kOps[magic]);
    const DTrustedSink sink = {name, interface, kOps[magic], D_SINK_CALL, D_EMPTY_NONE};
    DHtmlOptions options = {.from = D_OPTIONS_READ};
    if (!d_trusted_markup(dom, node, ctx, &sink, argc, argv, &options, &markup)) return JS_EXCEPTION;
    const os64_html_node_t *host = os64_html_shadow_host(node);
    const os64_html_node_t *parent = node, *context = host != NULL ? host : node;
    int place = 1;
    if (beside)
        place = html_beside(ctx, node, &parent, &context);
    else if (magic != D_HTML_SET && host == NULL && node->ns == OS64_HTML_NS_HTML && node->tag == OS64_HTML_TAG_HTML) {
        d_error(ctx, "HierarchyRequestError", "Markup cannot be inserted here");
        place = -1;
    }
    if (place <= 0) {
        d_string_free(dom, &markup);
        return place < 0 ? JS_EXCEPTION : JS_UNDEFINED;
    }
    /* A template's markup is its contents'. */
    if (parent == node && node->template_contents != NULL) parent = node->template_contents;
    /* The conversion may have moved the node to another document: that
     * one's from here, but for the string, the converting binding's. */
    os64_dom_t *converted_by = dom;
    dom = d_owner(dom, node);
    int64_t status = OS64_HTML_OK;
    const os64_html_node_t *parse_context = d_fragment_context(dom, context, &status);
    os64_html_declarative_t declarative = {html_refused, dom};
    os64_html_node_t *fragment = parse_context == NULL ? NULL
        : dom->options.shadow_trees
        ? os64_html_parse_fragment_declarative(dom->document, parse_context, markup.data, markup.length,
                                               d_scripting(dom, context), &declarative, &status)
        : os64_html_parse_fragment(dom->document, parse_context, markup.data, markup.length,
                                   d_scripting(dom, context), &status);
    d_string_free(converted_by, &markup);
    if (fragment == NULL) return d_html_error(ctx, status);
    os64_html_hold(dom->document, fragment);
    int placed = -1;
    /* Without runScripts a script these members insert never runs, inside a
     * root too: it is born started. With it each is as a made one, FORCE
     * ASYNC and all, and waits if the tree it goes into is not the
     * window's. */
    if (options.run) d_members_made(fragment);
    if (!options.run && d_script_mark_tree(dom, fragment, true) < 0)
        d_error(ctx, "QuotaExceededError", "DOM script mark quota exceeded");
    else
        switch (magic) {
        case D_HTML_SET: placed = d_tree_change(dom, ctx, D_REPLACE_CHILDREN, parent, fragment, NULL); break;
        case D_HTML_APPEND: placed = d_tree_change(dom, ctx, D_APPEND, parent, fragment, NULL); break;
        case D_HTML_PREPEND: placed = d_tree_change(dom, ctx, D_INSERT, parent, fragment, parent->first_child); break;
        case D_HTML_BEFORE: placed = d_tree_change(dom, ctx, D_INSERT, parent, fragment, node); break;
        case D_HTML_AFTER: placed = d_tree_change(dom, ctx, D_INSERT, parent, fragment, node->next); break;
        default: placed = d_tree_change(dom, ctx, D_REPLACE, parent, fragment, node); break;
        }
    os64_html_release(dom->document, fragment);
    return placed == 0 ? JS_UNDEFINED : JS_EXCEPTION;
}

/* ── innerText and outerText (HTML § 3.2.7) ─────────────────────────────
 * The getter is the element's text as rendered: inner_text.c's walk over
 * the host's facts per element (os64_dom_set_text_style). With no
 * host to ask, an element outside a window's document, or one the walk
 * finds is not being rendered, the answer is its textContent, which is the
 * standard's for an element not rendered and for a browser without CSS.
 * The setters turn text into Text nodes and a `br` for each line break. */

static void *rendered_grow(void *ctx, void *old, size_t old_size, size_t size)
{
    os64_dom_t *dom = ctx;
    void *block = d_alloc(dom, size);
    if (block == NULL) return NULL;
    if (old != NULL) {
        os64_memcpy(block, old, old_size);
        d_free(dom, old);
    }
    return block;
}

static void rendered_release(void *ctx, void *block)
{
    if (block != NULL) d_free(ctx, block);
}

/* The host's provider, called as every host service is: the binding held
 * across the call, and no answer once the document's host service is
 * inactive (a departure, perhaps one the call itself caused), which the
 * walk takes as "not rendered", the standard's answer for a document no
 * longer shown. */
static bool rendered_facts(void *opaque, const os64_html_node_t *element, os64_dom_text_style_t *out)
{
    os64_dom_t *dom = opaque;
    if (dom->text_style == NULL || !d_provider_enter(dom)) return false;
    bool answered = dom->text_style(dom->text_style_opaque, element, out);
    d_provider_leave(dom);
    return answered && d_delivery_active(dom);
}

static JSValue rendered_text(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node)
{
    if (dom->text_style != NULL && d_in_window_tree(dom, node)) {
        d_inner_text_memory_t memory = {rendered_grow, rendered_release, dom};
        char *text = NULL;
        size_t length = 0;
        d_inner_text_status_t status = d_inner_text(dom->document, node, rendered_facts, dom, &memory, &text,
                                                    &length);
        if (status == D_INNER_TEXT_NO_MEMORY) return d_error(ctx, "QuotaExceededError", "DOM text quota exceeded");
        if (status == D_INNER_TEXT_OK) {
            JSValue result = JS_NewStringLen(ctx, text, length);
            d_free(dom, text);
            return result;
        }
    }
    return d_content_get(dom, ctx, node, D_TEXT_CONTENT);
}

/* ── checkVisibility (CSSOM View § 6.1; MEMBERS.md slice 4a) ──────────────
 * Over the same facts as innerText, one call to make the style current and
 * one an element after it: false for an element not being rendered (its
 * own or an ancestor's `display: none`, a closed details, a host's child
 * no slot takes, detached), for `display: contents` itself, and in a
 * frame whose frame element is not rendered in its parent; with the
 * visibility option for its own `visibility` (inherited, so the element's
 * value is the answer); with the opacity option for an `opacity` of 0 on
 * it or a flat-tree ancestor. `content-visibility` is not read (DEBTS.md),
 * so contentVisibilityAuto changes nothing. */

static const char *const kVisibilityOptions[] = {
    "checkOpacity", "checkVisibilityCSS", "contentVisibilityAuto", "opacityProperty", "visibilityProperty",
};

// The CheckVisibilityOptions dictionary (d_dictionary), its members read in
// order. 0, or -1 with the exception pending.
static int visibility_options(JSContext *ctx, int argc, JSValueConst *argv, bool *opacity, bool *visibility)
{
    *opacity = *visibility = false;
    int given = d_dictionary(ctx, argc, argv, 0);
    if (given <= 0) return given;
    JSValueConst arg = argv[0];
    bool on[sizeof(kVisibilityOptions) / sizeof(kVisibilityOptions[0])];
    for (size_t i = 0; i < sizeof(on) / sizeof(on[0]); i++) {
        JSValue value = d_dictionary_get(ctx, arg, kVisibilityOptions[i]);
        if (JS_IsException(value)) return -1;
        int b = JS_ToBool(ctx, value);
        JS_FreeValue(ctx, value);
        if (b < 0) return -1;
        on[i] = b != 0;
    }
    *opacity = on[0] || on[3];
    *visibility = on[1] || on[4];
    return 0;
}

// A frame's document: whether its frame element is rendered in the
// document holding it (that element alone, through the holder's own
// provider). A document no frame holds is.
static bool frame_rendered(os64_dom_t *dom)
{
    const DBrowsingContext *context = dom->browsing_context;
    if (context == NULL || context->frame_holder == NULL) return true;
    if (!d_frame_link_live(context)) return false;
    os64_dom_text_style_t s;
    return rendered_facts(context->frame_holder, NULL, &s) &&
        rendered_facts(context->frame_holder, context->frame_element, &s) && s.rendered &&
        s.display != OS64_DOM_TEXT_CONTENTS;
}

JSValue d_visibility_member(os64_dom_t *dom, JSContext *ctx, JSValueConst self, const os64_html_node_t *node,
                            int magic, int argc, JSValueConst *argv)
{
    (void)self, (void)magic;
    bool opacity, visibility;
    if (visibility_options(ctx, argc, argv, &opacity, &visibility) < 0) return JS_EXCEPTION;
    if (dom->text_style == NULL || !d_in_window_tree(dom, node) || !frame_rendered(dom)) return JS_FALSE;
    os64_dom_text_style_t s;
    if (!rendered_facts(dom, NULL, &s) || !rendered_facts(dom, node, &s) || !s.rendered ||
        s.display == OS64_DOM_TEXT_CONTENTS)
        return JS_FALSE;
    if (visibility && !s.visible) return JS_FALSE;
    // A shadow root's child goes on to its host.
    for (const os64_html_node_t *at = node; opacity && at != NULL;) {
        if (at->kind != OS64_HTML_ELEMENT) {
            at = os64_html_shadow_host(at);
            continue;
        }
        os64_dom_text_style_t a;
        if (!rendered_facts(dom, at, &a) || a.transparent) return JS_FALSE;
        at = os64_html_flat_parent(dom->document, at);
    }
    return JS_TRUE;
}

/* The standard's "rendered text fragment": a Text node for each run
 * between line breaks that is not empty, and a `br` for each break (CR LF
 * one). NULL in `*out` for no nodes at all. */
static int64_t rendered_fragment(os64_dom_t *dom, const char *text, size_t length, os64_html_node_t **out)
{
    *out = NULL;
    int64_t status = OS64_HTML_OK;
    os64_html_node_t *fragment = NULL;
    for (size_t at = 0; at < length && status >= 0;) {
        if (fragment == NULL) {
            fragment = os64_html_create_fragment(dom->document, &status);
            if (fragment == NULL) break;
        }
        size_t end = at;
        while (end < length && text[end] != '\n' && text[end] != '\r') end++;
        os64_html_node_t *piece = end > at
            ? os64_html_create_text(dom->document, text + at, end - at, &status)
            : os64_html_create_element(dom->document, OS64_HTML_NS_HTML, "br", &status);
        if (piece == NULL) break;
        status = os64_html_insert(dom->document, fragment, piece, NULL);
        if (end == at) at += text[at] == '\r' && at + 1 < length && text[at + 1] == '\n' ? 2 : 1;
        else at = end;
    }
    if (status < 0) return status;
    *out = fragment;
    return OS64_HTML_OK;
}

/* DOM's "merge with the next text node": `node`'s next sibling joins it
 * when both are Text, by replace data (live ranges move as they would for
 * appendData), and is removed. */
static int merge_next_text(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node)
{
    if (node == NULL || node->kind != OS64_HTML_TEXT) return 0;
    const os64_html_node_t *next = node->next;
    if (next == NULL || next->kind != OS64_HTML_TEXT) return 0;
    dom = d_owner(dom, node);
    int64_t status = os64_page_node_replace_data(dom->state, (os64_html_node_t *)node, os64_html_node_length(node), 0,
                                                 next->text, next->text_len);
    if (status < 0) { d_html_error(ctx, status); return -1; }
    return d_tree_change(dom, ctx, D_REMOVE, NULL, next, NULL);
}

/* `node` replaced under `parent` by what `fragment` holds, or by the Text it
 * is, and the text at the two edges joined to the text beside it. */
static int replace_joined(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *parent,
                          const os64_html_node_t *fragment, const os64_html_node_t *node)
{
    /* The neighbours the merges join, held across the replacement. */
    const os64_html_node_t *previous = node->prev, *next = node->next;
    if (previous != NULL) os64_html_hold(dom->document, previous);
    if (next != NULL) os64_html_hold(dom->document, next);
    int result = d_tree_change(dom, ctx, D_REPLACE, parent, fragment, node);
    if (result == 0 && next != NULL && next->parent == parent) result = merge_next_text(dom, ctx, next->prev);
    if (result == 0 && previous != NULL && previous->parent == parent) result = merge_next_text(dom, ctx, previous);
    if (previous != NULL) os64_html_release(dom->document, previous);
    if (next != NULL) os64_html_release(dom->document, next);
    return result;
}

/* outerHTML's setter (HTML § 8.5): the markup parsed as `node`'s parent's
 * contents, in `node`'s place. Under a fragment, a shadow root included,
 * it parses as a body's. The scripts in it are born as innerHTML's.
 * HTML says nothing of the text beside, and Firefox leaves it; Chrome
 * joins it, as outerText does, and so does this (the outer page of
 * tools/tt_captures). */
static JSValue outer_html_set(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, JSValueConst value)
{
    if (node->kind != OS64_HTML_ELEMENT) return JS_ThrowTypeError(ctx, "outerHTML requires an element");
    /* A Trusted Types sink (TRUSTED_TYPES.md § 3.1, row 2).
     * [LegacyNullToEmptyString]: null is "". */
    const DTrustedSink *sink = D_SINK_OF("Element", "outerHTML", D_SINK_SET, D_EMPTY_NULL);
    DHtmlOptions options = {0};
    DString markup = {0};
    if (!d_trusted_fragment(dom, node, ctx, sink, value, &options, &markup)) return JS_EXCEPTION;
    /* The conversion ran the page's script, which may have moved or removed
     * the element: its parent and its owner are read now. The string stays
     * the converting binding's. */
    os64_dom_t *converted_by = dom;
    dom = d_owner(dom, node);
    const os64_html_node_t *parent = node->parent;
    if (parent == NULL || parent->kind == OS64_HTML_DOCUMENT) {
        d_string_free(converted_by, &markup);
        return parent == NULL ? JS_UNDEFINED
            : d_error(ctx, "NoModificationAllowedError",
                      "This element's parent is a Document, which may not be modified.");
    }
    int64_t status = OS64_HTML_OK;
    const os64_html_node_t *context = parent->kind == OS64_HTML_ELEMENT ? d_fragment_context(dom, parent, &status)
                                                                        : d_body_context(dom, &status);
    os64_html_node_t *fragment = context == NULL ? NULL :
        os64_html_parse_fragment(dom->document, context, markup.data, markup.length, d_scripting(dom, parent), &status);
    d_string_free(converted_by, &markup);
    if (fragment == NULL) return d_html_error(ctx, status);
    os64_html_hold(dom->document, fragment);
    if (options.run) d_members_made(fragment);
    int placed = !options.run && d_script_mark_tree(dom, fragment, true) < 0
        ? (d_error(ctx, "QuotaExceededError", "DOM script mark quota exceeded"), -1)
        : replace_joined(dom, ctx, parent, fragment, node);
    os64_html_release(dom->document, fragment);
    return placed < 0 ? JS_EXCEPTION : JS_UNDEFINED;
}

static JSValue rendered_set(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, JSValueConst value,
                            DRenderedMember member)
{
    /* innerText takes a TrustedScript, and a script's own is a Trusted
     * Types sink (TRUSTED_TYPES.md § 3.1, row 15); outerText takes a string.
     * [LegacyNullToEmptyString]: null is "", anything else a string. */
    bool outer = member == D_RENDERED_OUTER, script = member == D_RENDERED_SCRIPT;
    JSValue given = outer ? JS_DupValue(ctx, value)
                          : d_trusted_text(dom, node, ctx, value, D_TRUSTED_SCRIPT, script
                              ? D_SINK_OF("HTMLScriptElement", "innerText", D_SINK_SET, D_EMPTY_NULL) : NULL);
    if (JS_IsException(given)) return given;
    JSValue text = JS_IsNull(given) ? JS_NewString(ctx, "") : JS_ToString(ctx, given);
    JS_FreeValue(ctx, given);
    if (JS_IsException(text)) return text;
    DString string = {0};
    bool converted = d_string(dom, ctx, text, &string);
    JS_FreeValue(ctx, text);
    if (!converted) return JS_EXCEPTION;
    /* The conversion ran the page's script, which may have moved the
     * element into another document: the fragment, the replacement and the
     * merges are that document's, so its owner is found again here (as
     * d_content_set does). The string stays the converting binding's. */
    os64_dom_t *converted_by = dom;
    dom = d_owner(dom, node);
    const os64_html_node_t *parent = node->parent;
    if (outer && parent == NULL) {
        d_string_free(converted_by, &string);
        return d_error(ctx, "NoModificationAllowedError", "outerText needs the element to have a parent");
    }
    os64_html_node_t *fragment = NULL;
    int64_t status = rendered_fragment(dom, string.data, string.length, &fragment);
    /* outerText leaves something in the element's place: an empty Text
     * node when the value made none. */
    if (status >= 0 && outer && fragment == NULL) {
        fragment = os64_html_create_text(dom->document, "", 0, &status);
    }
    if (status >= 0 && !outer) {
        DScriptGiven script_given;
        if (script) d_script_give(dom, &script_given, node, &string);
        int placed = d_tree_change(dom, ctx, D_REPLACE_CHILDREN, node, fragment, NULL);
        if (script) d_script_given_end(dom, &script_given);
        d_string_free(converted_by, &string);
        return placed < 0 ? JS_EXCEPTION : JS_UNDEFINED;
    }
    d_string_free(converted_by, &string);
    if (status < 0) return d_html_error(ctx, status);
    return replace_joined(dom, ctx, parent, fragment, node) < 0 ? JS_EXCEPTION : JS_UNDEFINED;
}

JSValue d_rendered_text_member(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, DRenderedMember member,
                               bool set, JSValueConst value)
{
    dom = d_owner(dom, node);
    return set ? rendered_set(dom, ctx, node, value, member) : rendered_text(dom, ctx, node);
}
