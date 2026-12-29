#include "internal.h"
#include "os64/fmt.h"

/* The classic page surface is backed by the same tree and control state as
 * verbs and layout. Named lookup stays live instead of installing aliases
 * that survive the element which supplied their name. */
static const os64_html_node_t *next_node(const os64_html_node_t *node, const os64_html_node_t *root)
{
    if (node->first_child != NULL) return node->first_child;
    while (node != root && node->next == NULL) node = node->parent;
    return node != root ? node->next : NULL;
}

static bool contains(const char *text, const char *word)
{
    size_t len = os64_strlen(word);
    for (; *text; text++) {
        size_t i = 0;
        while (i < len && text[i] && text[i] == word[i]) i++;
        if (i == len) return true;
    }
    return false;
}

/* The tree a form's controls and a document's names are looked for in:
 * the document the node is connected to (any document, d_connected), else
 * the node's own subtree. */
static const os64_html_node_t *dom_root(const os64_html_node_t *node)
{
    const os64_html_node_t *root = node;
    while (root->parent != NULL) root = root->parent;
    return root->kind == OS64_HTML_DOCUMENT ? root : node;
}

bool d_named_match(const os64_html_node_t *node, const char *name)
{
    if (node->kind != OS64_HTML_ELEMENT || node->ns != OS64_HTML_NS_HTML || *name == '\0') return false;
    const os64_html_attr_t *id = os64_html_attr_ns(node, NULL, "id"), *named = os64_html_attr_ns(node, NULL, "name");
    return (id != NULL && os64_streq(id->value, name)) || (named != NULL && os64_streq(named->value, name));
}

bool d_listed(const os64_html_node_t *node)
{
    if (node->kind != OS64_HTML_ELEMENT || node->ns != OS64_HTML_NS_HTML) return false;
    switch (node->tag) {
    case OS64_HTML_TAG_BUTTON: case OS64_HTML_TAG_FIELDSET: case OS64_HTML_TAG_INPUT: case OS64_HTML_TAG_OBJECT:
    case OS64_HTML_TAG_OUTPUT: case OS64_HTML_TAG_SELECT: case OS64_HTML_TAG_TEXTAREA:
        return true;
    default: return false;
    }
}

static bool image_button(const os64_html_node_t *node)
{
    const os64_html_attr_t *type = node->tag == OS64_HTML_TAG_INPUT ? os64_html_attr(node, "type") : NULL;
    return type != NULL && os64_streq_nocase(type->value, "image");
}

bool d_classic_match(const os64_html_node_t *root,
                      const os64_html_node_t *node, unsigned kind)
{
    if (node->kind != OS64_HTML_ELEMENT || node->ns != OS64_HTML_NS_HTML) return false;
    switch (kind) {
    case D_QUERY_IMAGES: return node->tag == OS64_HTML_TAG_IMG;
    case D_QUERY_FORMS: return node->tag == OS64_HTML_TAG_FORM;
    case D_QUERY_LINKS:
        return (node->tag == OS64_HTML_TAG_A || node->tag == OS64_HTML_TAG_AREA) && os64_html_attr_ns(node, NULL, "href") != NULL;
    case D_QUERY_SCRIPTS: return node->tag == OS64_HTML_TAG_SCRIPT;
    case D_QUERY_DOCUMENT_NAMES:
        return node->tag == OS64_HTML_TAG_FORM || node->tag == OS64_HTML_TAG_IMG;
    case D_QUERY_CONTROLS:
        /* A form's listed elements (HTML § 4.10.2) it owns, but an image
         * button, which a form's `elements` leaves out and a fieldset's
         * does not. */
        return d_listed(node) && !image_button(node) && d_form_owner(node) == root;
    case D_QUERY_FIELDSET: return d_listed(node);
    default: return true;
    }
}

JSValue d_classic_collection(os64_dom_t *dom, JSContext *ctx,
                              const os64_html_node_t *node, unsigned kind)
{
    DValue *entry = d_find(dom, node);
    DValueMore *more = d_more(dom, ctx, entry);
    if (more == NULL) return JS_EXCEPTION;
    DQuery **slot = kind == D_QUERY_IMAGES ? &more->images : kind == D_QUERY_FORMS ? &more->forms :
                    kind == D_QUERY_LINKS ? &more->links : kind == D_QUERY_SCRIPTS ? &more->scripts :
                    &more->elements;
    if (*slot != NULL) return JS_DupValue(ctx, (*slot)->entry->value);
    const os64_html_node_t *root = kind == D_QUERY_CONTROLS ? dom_root(node) : node;
    JSValue value = d_special_collection(dom, ctx, root, kind, NULL, entry);
    if (!JS_IsException(value)) {
        *slot = JS_GetOpaque(value, dom->collection_class);
        // The search covers the document so controls with form= participate.
        // Its owner remains separate from the traversal root.
        if (kind == D_QUERY_CONTROLS) (*slot)->owner = node;
        // With the modern switch on, an HTMLFormControlsCollection.
        if (kind == D_QUERY_CONTROLS && dom->controls_prototype != NULL &&
            JS_SetPrototype(ctx, value, dom->controls_prototype->value) < 0) {
            JS_FreeValue(ctx, value);
            return JS_EXCEPTION;
        }
    }
    return value;
}

const os64_html_node_t *d_form_control(const os64_html_node_t *form, uint32_t index, uint32_t *count)
{
    const os64_html_node_t *search = dom_root(form), *found = NULL;
    uint32_t seen = 0;
    for (const os64_html_node_t *at = search; at != NULL; at = next_node(at, search))
        if (d_classic_match(form, at, D_QUERY_CONTROLS)) {
            if (seen == index) found = at;
            seen++;
            if (found != NULL && count == NULL) break;
        }
    if (count != NULL) *count = seen;
    return found;
}

static int named_property(JSContext *ctx, JSPropertyDescriptor *desc, JSValueConst object, JSAtom atom)
{
    JSClassID id;
    DValue *entry = JS_GetAnyOpaque(object, &id);
    if (entry == NULL || !d_context(entry->dom, ctx, OS64_JS_ABI_ID)) return -1;
    const os64_html_node_t *root = entry->node;
    unsigned kind;
    if (root->kind == OS64_HTML_DOCUMENT) kind = D_QUERY_DOCUMENT_NAMES;
    else if (root->tag == OS64_HTML_TAG_FORM && root->ns == OS64_HTML_NS_HTML) kind = D_QUERY_CONTROLS;
    else return 0;
    /* A form's indexed getter (HTML § 4.10.3), with the modern switch on:
     * form[i] is its `elements`' i-th, asked before its prototype is, as
     * WebIDL asks an index. */
    uint32_t index;
    int numeric = kind == D_QUERY_CONTROLS && entry->dom->controls_prototype != NULL
        ? d_index_key(ctx, atom, &index) : 0;
    if (numeric < 0) return -1;
    if (numeric) {
        const os64_html_node_t *found = d_form_control(root, index, NULL);
        if (found == NULL) return 0;
        if (desc != NULL) {
            JSValue value = d_wrap(entry->dom, ctx, found);
            if (JS_IsException(value)) return -1;
            *desc = (JSPropertyDescriptor){.flags = JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE,
                .value = value, .getter = JS_UNDEFINED, .setter = JS_UNDEFINED};
        }
        return 1;
    }
    /* A form is [LegacyOverrideBuiltIns] with the modern switch on: a
     * control's name hides the prototype's member of that name (an input
     * named `submit` is form.submit), as every browser has it. */
    if (!(kind == D_QUERY_CONTROLS && entry->dom->controls_prototype != NULL)) {
        JSValue prototype = JS_GetPrototype(ctx, object);
        if (JS_IsException(prototype)) return -1;
        int reserved = JS_IsNull(prototype) ? 0 : JS_HasProperty(ctx, prototype, atom);
        JS_FreeValue(ctx, prototype);
        if (reserved != 0) return reserved < 0 ? -1 : 0;
    }
    JSValue key = JS_AtomToValue(ctx, atom);
    if (JS_IsException(key)) return -1;
    if (!JS_IsString(key)) { JS_FreeValue(ctx, key); return 0; }
    const char *name = JS_ToCString(ctx, key);
    JS_FreeValue(ctx, key);
    if (name == NULL) return -1;
    const os64_html_node_t *search = dom_root(root);
    const os64_html_node_t *first = NULL;
    size_t count = 0;
    for (const os64_html_node_t *at = search->first_child; at != NULL; at = next_node(at, search))
        if (d_classic_match(root, at, kind) && d_named_match(at, name)) {
            if (first == NULL) first = at;
            count++;
        }
    if (count == 0) { JS_FreeCString(ctx, name); return 0; }
    JSValue value = JS_UNDEFINED;
    if (desc != NULL) {
        if (count == 1) value = d_wrap(entry->dom, ctx, first);
        else if (kind == D_QUERY_CONTROLS) value = d_radio_list(entry->dom, ctx, root, name);
        else {
            value = d_special_collection(entry->dom, ctx, search, kind, name, NULL);
            if (!JS_IsException(value)) ((DQuery *)JS_GetOpaque(value, entry->dom->collection_class))->owner = root;
        }
    }
    JS_FreeCString(ctx, name);
    if (JS_IsException(value)) return -1;
    if (desc != NULL) *desc = (JSPropertyDescriptor){.flags = JS_PROP_CONFIGURABLE,
        .value = value, .getter = JS_UNDEFINED, .setter = JS_UNDEFINED};
    return 1;
}

/* A form whose indices and names are its controls': the modern switch's
 * (HTML § 4.10.3, a legacy platform object with no setter). */
static DValue *modern_form(JSValueConst object)
{
    JSClassID id;
    DValue *entry = JS_GetAnyOpaque(object, &id);
    return entry != NULL && entry->node != NULL && entry->node->kind == OS64_HTML_ELEMENT &&
                   entry->node->ns == OS64_HTML_NS_HTML && entry->node->tag == OS64_HTML_TAG_FORM &&
                   entry->dom->controls_prototype != NULL ? entry : NULL;
}

/* A form's own names: its controls' indices, then each id and name they
 * carry, once, not enumerable ([LegacyUnenumerableNamedProperties]). Any
 * other node has none of its own here. The engine lists an object's
 * ordinary keys beside these and does not merge them, so a name the form
 * already has as one (an expando made before the control came) is left
 * to the engine's list. */
static int node_names(JSContext *ctx, JSPropertyEnum **table, uint32_t *length, JSValueConst object)
{
    *table = NULL;
    *length = 0;
    DValue *entry = modern_form(object);
    /* The ask below, for the ordinary keys alone. */
    if (entry != NULL && entry->dom->listing_names) return 0;
    if (entry == NULL || !d_context(entry->dom, ctx, OS64_JS_ABI_ID)) return entry == NULL ? 0 : -1;
    uint32_t count = 0;
    (void)d_form_control(entry->node, UINT32_MAX, &count);
    if (count > (UINT32_MAX - 1) / 3 || (size_t)count * 3 > SIZE_MAX / sizeof(JSPropertyEnum)) {
        d_error(ctx, "QuotaExceededError", "Too many form controls");
        return -1;
    }
    JSPropertyEnum *own = NULL;
    uint32_t own_count = 0;
    entry->dom->listing_names = true;
    int listed = JS_GetOwnPropertyNames(ctx, &own, &own_count, object, JS_GPN_STRING_MASK);
    entry->dom->listing_names = false;
    if (listed < 0) return -1;
    JSPropertyEnum *entries = count != 0 ? js_malloc(ctx, (size_t)count * 3 * sizeof(*entries)) : NULL;
    uint32_t n = 0;
    if (count != 0 && entries == NULL) goto fail;
    for (uint32_t i = 0; i < count; i++) {
        entries[n].is_enumerable = true;
        entries[n].atom = JS_NewAtomUInt32(ctx, i);
        if (entries[n].atom == JS_ATOM_NULL) goto fail;
        n++;
    }
    for (uint32_t i = 0; i < count; i++) {
        const os64_html_node_t *control = d_form_control(entry->node, i, NULL);
        const char *const names[] = {"id", "name"};
        for (int k = 0; control != NULL && k < 2; k++) {
            const os64_html_attr_t *attr = os64_html_attr(control, names[k]);
            if (attr == NULL || attr->value[0] == '\0') continue;
            JSAtom atom = JS_NewAtom(ctx, attr->value);
            if (atom == JS_ATOM_NULL) goto fail;
            /* A name an index spells (`name=0`) is that index's key. */
            bool seen = false;
            for (uint32_t s = 0; s < n && !seen; s++) seen = entries[s].atom == atom;
            for (uint32_t s = 0; s < own_count && !seen; s++) seen = own[s].atom == atom;
            if (seen) {
                JS_FreeAtom(ctx, atom);
                continue;
            }
            entries[n].is_enumerable = false;
            entries[n].atom = atom;
            n++;
        }
    }
    JS_FreePropertyEnum(ctx, own, own_count);
    *table = entries;
    *length = n;
    return 0;
fail:
    while (n != 0) JS_FreeAtom(ctx, entries[--n].atom);
    js_free(ctx, entries);
    JS_FreePropertyEnum(ctx, own, own_count);
    return -1;
}

/* A form's index or name is not a node's to redefine or delete: refused,
 * as a nonextensible object refuses one (a TypeError where the caller
 * asked for one); anything else is an ordinary property. A form has no
 * indexed setter, so any index at all is refused a definition, one it has
 * no control for yet included (WebIDL § 3.9.3), or a property defined
 * there would shadow its control once it had one; only one it has is
 * refused a delete. */
static int node_define(JSContext *ctx, JSValueConst object, JSAtom atom, JSValueConst value, JSValueConst getter,
                       JSValueConst setter, int flags)
{
    DValue *entry = modern_form(object);
    uint32_t index;
    int numeric = entry != NULL ? d_index_key(ctx, atom, &index) : 0;
    int named = numeric == 0 && entry != NULL ? named_property(ctx, NULL, object, atom) : 0;
    if (numeric < 0 || named < 0) return -1;
    return JS_DefineProperty(ctx, numeric || named ? entry->dom->index_guard->value : object, atom, value, getter,
                             setter, flags | JS_PROP_NO_EXOTIC);
}

static int node_delete(JSContext *ctx, JSValueConst object, JSAtom atom)
{
    int named = modern_form(object) != NULL ? named_property(ctx, NULL, object, atom) : 0;
    return named < 0 ? -1 : !named;
}

JSClassExoticMethods d_node_exotic = {
    .get_own_property = named_property, .get_own_property_names = node_names,
    .define_own_property = node_define, .delete_property = node_delete,
};

/* The navigator's members run from C_USER_AGENT to C_JAVA_ENABLED, one
 * range, which the getter's brand check covers. */
enum { C_IMAGES, C_FORMS, C_ELEMENTS, C_STYLE, C_TITLE, C_NAME, C_SRC, C_WIDTH, C_HEIGHT,
       C_CAPTURE, C_IMAGE, C_NAVIGATOR, C_USER_AGENT, C_APP_NAME, C_APP_VERSION, C_PLATFORM,
       C_APP_CODE_NAME, C_PRODUCT, C_PRODUCT_SUB, C_VENDOR, C_VENDOR_SUB, C_LANGUAGE, C_LANGUAGES, C_ON_LINE,
       C_COOKIE_ENABLED, C_HARDWARE_CONCURRENCY, C_MAX_TOUCH_POINTS, C_PDF_VIEWER, C_PLUGINS, C_MIME_TYPES,
       C_WEBDRIVER, C_JAVA_ENABLED, C_CURRENT_EVENT, C_LEGACY_ARGUMENTS, C_LEGACY_CALLER, C_LEGACY_ARGUMENTS_SET,
       C_LEGACY_CALLER_SET, C_COOKIE };

/* The room a document.cookie read starts with, doubled until the whole
 * answer fits: a page's cookies are rarely more, and a jar may hold far more
 * (thousands of 4096-byte cookies, RFC 6265 § 6.1), which only the DOM's
 * own allocation budget bounds. */
#define COOKIE_READ_FIRST (16 * 1024)

/* The members that say the agent read the binding's copy of it
 * (d_agent_changed), through the owner's door: a retired window's
 * userAgent and appVersion answer their rows (""), and the members derived
 * from the agent answer from it, as Chrome 159's do there (going on, so
 * only the two rows are quiet acts). Constant Navigator members read
 * nothing. */
static JSValue agent_member(os64_dom_t *dom, JSContext *ctx, int magic)
{
    d_owner_t owner = d_owner_look(dom, ctx);
    if (owner.is == D_OWNER_THROWN) return JS_EXCEPTION;
    if (owner.is == D_OWNER_INERT && (magic == C_USER_AGENT || magic == C_APP_VERSION)) {
        d_quiet_act(dom);
        return d_inert(ctx, magic == C_USER_AGENT ? D_INERT_NAVIGATOR_USERAGENT : D_INERT_NAVIGATOR_APPVERSION);
    }
    const char *agent = dom->agent != NULL ? dom->agent : "yonder/1.0 (os64)";
    const char *text = agent;
    switch (magic) {
    case C_APP_VERSION: {
        const char *slash = os64_strchr(agent, '/');
        text = slash != NULL ? slash + 1 : "";
        break;
    }
    case C_PLATFORM:
        text = contains(agent,"Windows") || contains(agent,"Win98") ? "Win32" :
            contains(agent,"iPhone") ? "iPhone" : contains(agent,"Macintosh") ? "MacIntel" : "OS64 x86_64";
        break;
    case C_PRODUCT_SUB:
        /* HTML's compatibility mode follows the browser identity the host
         * supplies: Chrome (way_chrome_major), WebKit, or the Gecko-shaped
         * fallback. */
        text = way_chrome_major(agent) != 0 || contains(agent,"Safari/") ? "20030107" : "20100101";
        break;
    case C_VENDOR:
        text = way_chrome_major(agent) != 0 ? "Google Inc." : contains(agent,"Safari/") ? "Apple Computer, Inc." : "";
        break;
    }
    return JS_NewString(ctx, text);
}

static JSValue classic(JSContext *ctx, JSValueConst self, int argc,
                        JSValueConst *argv, int magic, JSValue *data)
{
    os64_dom_t *dom = d_member_callback(ctx, self, &magic, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    bool set = (magic & D_SET) != 0;
    magic &= ~D_SET;
    if (magic == C_CAPTURE) return JS_UNDEFINED; // event propagation is already enabled
    if (magic == C_COOKIE) {
        const os64_html_node_t *node = d_node(dom, ctx, self);
        if (node == NULL) return JS_EXCEPTION;
        dom = d_owner(dom, node);
        if (node->kind != OS64_HTML_DOCUMENT) return JS_ThrowTypeError(ctx, "cookie requires a document");
        /* A document with no window is cookie-averse (HTML § 3.1.3). */
        if (!d_window_document(dom, node)) return set ? JS_UNDEFINED : JS_NewString(ctx, "");
        /* Then an opaque origin throws, both ways (HTML § 3.1.3), except a
         * file document's, which other browsers answer without throwing
         * (d_document_storage_refused). Past it, a host that gives no
         * provider reads "" and drops an assignment, and so does a retired
         * window's document, as Chrome's does. */
        if (d_document_storage_refused(dom))
            return d_error(ctx, "SecurityError", "Access is denied for this document");
        d_owner_t owner;
        if (set) {
            DString text = {0};
            if (!d_string(dom, ctx, argc > 0 ? argv[0] : JS_UNDEFINED, &text)) return JS_EXCEPTION;
            if ((owner = d_owner_borrow(dom, ctx)).is != D_OWNER_LIVE) {
                d_string_free(dom, &text);
                return d_owner_refusal(ctx, owner, D_INERT_DOCUMENT_SET_COOKIE);
            }
            if (dom->cookies.set != NULL) dom->cookies.set(dom->cookies.opaque, text.data, text.length);
            d_provider_leave(dom);
            d_string_free(dom, &text);
            return JS_UNDEFINED;
        }
        if ((owner = d_owner_live(dom, ctx)).is != D_OWNER_LIVE) return d_owner_refusal(ctx, owner, D_INERT_DOCUMENT_COOKIE);
        if (dom->cookies.get == NULL) return JS_NewString(ctx, "");
        for (size_t cap = COOKIE_READ_FIRST; cap != 0 && cap <= SIZE_MAX / 2; cap *= 2) {
            char *buffer = d_alloc(dom, cap);
            if (buffer == NULL) return d_error(ctx, "QuotaExceededError", "DOM cookie quota exceeded");
            bool whole = true;
            if ((owner = d_owner_borrow(dom, ctx)).is != D_OWNER_LIVE) {
                d_free(dom, buffer);
                return d_owner_refusal(ctx, owner, D_INERT_DOCUMENT_COOKIE);
            }
            size_t n = dom->cookies.get(dom->cookies.opaque, buffer, cap, &whole);
            d_provider_leave(dom);
            if ((owner = d_owner_live(dom, ctx)).is != D_OWNER_LIVE) {
                d_free(dom, buffer);
                return d_owner_refusal(ctx, owner, D_INERT_DOCUMENT_COOKIE);
            }
            if (!whole) {
                d_free(dom, buffer);
                continue;
            }
            JSValue result = JS_NewStringLen(ctx, buffer, n < cap ? n : cap - 1);
            d_free(dom, buffer);
            return result;
        }
        return d_error(ctx, "QuotaExceededError", "DOM cookie quota exceeded");
    }
    if (magic == C_NAVIGATOR) return JS_DupValue(ctx, dom->navigator->value);
    if (magic >= C_LEGACY_ARGUMENTS && magic <= C_LEGACY_CALLER_SET) {
        bool arguments = magic == C_LEGACY_ARGUMENTS || magic == C_LEGACY_ARGUMENTS_SET;
        os64_js_outcome_t out;
        if (os64_js_check_budget(dom->runtime,OS64_JS_ABI_ID,&out) != OS64_JS_OK)
            return d_error(ctx,"InvalidStateError",arguments ? "Legacy arguments requires a live budget"
                                                             : "Legacy caller requires a live budget");
        JSValue value = arguments ? JS_GetLegacyFunctionArguments(ctx,self) : JS_GetLegacyFunctionCaller(ctx,self);
        if (JS_IsException(value)) return value;
        if (os64_js_check_budget(dom->runtime,OS64_JS_ABI_ID,&out) != OS64_JS_OK) {
            JS_FreeValue(ctx,value);
            return d_error(ctx,"InvalidStateError",arguments ? "Legacy arguments exceeded the script budget"
                                                             : "Legacy caller exceeded the script budget");
        }
        /* The setter changes nothing, as a browser's does: it refuses what
         * the getter refuses and takes the assignment of a sloppy function. */
        if (magic == C_LEGACY_ARGUMENTS_SET || magic == C_LEGACY_CALLER_SET) {
            JS_FreeValue(ctx,value);
            return JS_UNDEFINED;
        }
        return value;
    }
    if (magic == C_CURRENT_EVENT) return dom->current_event != NULL ? JS_DupValue(ctx,dom->current_event->value) : JS_UNDEFINED;
    if (magic >= C_USER_AGENT && magic <= C_JAVA_ENABLED) {
        /* The navigator it is called on answers, from its own window. */
        dom = d_receiver_binding(dom, ctx, self, D_RECEIVER_NAVIGATOR);
        if (dom == NULL) return JS_EXCEPTION;
        switch (magic) {
        case C_USER_AGENT: case C_APP_VERSION: case C_PLATFORM: case C_PRODUCT_SUB: case C_VENDOR:
            return agent_member(dom, ctx, magic);
        case C_APP_NAME: return JS_NewString(ctx, "Netscape");
        /* HTML § 8.9.1.1's fixed compatibility strings. */
        case C_APP_CODE_NAME: return JS_NewString(ctx, "Mozilla");
        case C_PRODUCT: return JS_NewString(ctx, "Gecko");
        case C_VENDOR_SUB: return JS_NewString(ctx, "");
        case C_LANGUAGE: return JS_NewString(ctx, OS64_JS_LOCALE);
        case C_LANGUAGES: return JS_DupValue(ctx, dom->languages->value);
        /* Nothing tells a page the network went away, so it never has. */
        case C_ON_LINE: return JS_TRUE;
        case C_COOKIE_ENABLED: {
            d_owner_t owner = d_owner_borrow(dom, ctx);
            if (owner.is != D_OWNER_LIVE) return d_owner_refusal(ctx, owner, D_INERT_NAVIGATOR_COOKIEENABLED);
            bool enabled = dom->cookies.get != NULL &&
                (dom->cookies.enabled == NULL || dom->cookies.enabled(dom->cookies.opaque));
            d_provider_leave(dom);
            // A window its host retired while asked answers its row.
            if ((owner = d_owner_live(dom, ctx)).is != D_OWNER_LIVE)
                return d_owner_refusal(ctx, owner, D_INERT_NAVIGATOR_COOKIEENABLED);
            return JS_NewBool(ctx, enabled);
        }
        /* A page sizes a pool of workers by it, so it is a middling
         * machine's count rather than this one's: a window runs only so
         * many workers at once (WORKERS.md § Bounds). */
        case C_HARDWARE_CONCURRENCY: return JS_NewInt32(ctx, 4);
        /* Pointer Events: a mouse, no touch screen. */
        case C_MAX_TOUCH_POINTS: return JS_NewInt32(ctx, 0);
        /* HTML's "PDF viewer supported" (§ 8.9.1.6), which yonder claims
         * under the Chrome agent alone (chrome.c). */
        case C_PDF_VIEWER: return JS_NewBool(ctx, dom->pdf_shown);
        case C_JAVA_ENABLED: return JS_FALSE;
        /* WebDriver's NavigatorAutomationInformation: true while a remote
         * end drives the browser, and nothing here can drive it. A page reads
         * an absent attribute as one somebody removed. */
        case C_WEBDRIVER: return JS_FALSE;
        case C_PLUGINS: return JS_DupValue(ctx, dom->plugins->value);
        default: return JS_DupValue(ctx, dom->mime_types->value);
        }
    }
    if (magic == C_IMAGE) {
        uint32_t width = 0, height = 0;
        if ((argc > 0 && JS_ToUint32(ctx, &width, argv[0]) < 0) ||
            (argc > 1 && JS_ToUint32(ctx, &height, argv[1]) < 0)) return JS_EXCEPTION;
        int64_t status;
        os64_html_node_t *node = os64_html_create_element(dom->document, OS64_HTML_NS_HTML, "img", &status);
        if (node == NULL) return d_html_error(ctx, status);
        JSValue value = d_wrap(dom, ctx, node);
        if (JS_IsException(value)) return value;
        char number[16];
        for (int i = 0; i < argc && i < 2; i++) {
            os64_snprintf(number,sizeof(number),"%u",i == 0 ? width : height);
            status = d_set_attr(dom,node,i == 0 ? "width" : "height",number,os64_strlen(number),false);
            if (status != OS64_HTML_OK) { JS_FreeValue(ctx,value); return d_page_error(ctx,status); }
        }
        return value;
    }
    const os64_html_node_t *node = d_node(dom, ctx, self);
    if (node == NULL) return JS_EXCEPTION;
    dom = d_owner(dom, node);
    if (magic == C_IMAGES || magic == C_FORMS) {
        if (node->kind != OS64_HTML_DOCUMENT) return JS_ThrowTypeError(ctx,"Expected a document");
        return d_classic_collection(dom,ctx,node,magic == C_IMAGES ? D_QUERY_IMAGES : D_QUERY_FORMS);
    }
    if (magic == C_ELEMENTS) {
        if (node->tag != OS64_HTML_TAG_FORM) return JS_ThrowTypeError(ctx,"Expected a form");
        return d_classic_collection(dom,ctx,node,D_QUERY_CONTROLS);
    }
    if (node->kind != OS64_HTML_ELEMENT) return JS_ThrowTypeError(ctx,"Expected an element");
    if (magic == C_STYLE && set) {
        /* [PutForwards=cssText] (CSSOM § 6.7.1): assigning `style` sets
         * its declaration block's text. */
        JSValue style = d_style(dom,ctx,self);
        if (JS_IsException(style)) return style;
        int put = JS_SetPropertyStr(ctx,style,"cssText",JS_DupValue(ctx,argc > 0 ? argv[0] : JS_UNDEFINED));
        JS_FreeValue(ctx,style);
        return put < 0 ? JS_EXCEPTION : JS_UNDEFINED;
    }
    if (magic == C_STYLE) return d_style(dom,ctx,self);
    if ((magic == C_SRC || magic == C_WIDTH || magic == C_HEIGHT) &&
        (node->ns != OS64_HTML_NS_HTML || node->tag != OS64_HTML_TAG_IMG))
        return JS_ThrowTypeError(ctx,"Image property requires an HTML image");
    const char *name = magic == C_TITLE ? "title" : magic == C_NAME ? "name" : magic == C_SRC ? "src" :
                       magic == C_WIDTH ? "width" : "height";
    if (set) {
        DString text = {0};
        if (magic == C_WIDTH || magic == C_HEIGHT) {
            uint32_t number;
            if (argc < 1 || JS_ToUint32(ctx,&number,argv[0]) < 0) return JS_EXCEPTION;
            char digits[16];os64_snprintf(digits,sizeof(digits),"%u",number);
            int64_t status = d_set_attr(dom,node,name,digits,os64_strlen(digits),false);
            return status == OS64_HTML_OK ? JS_UNDEFINED : d_page_error(ctx,status);
        }
        if (!d_string(dom,ctx,argc > 0 ? argv[0] : JS_UNDEFINED,&text)) return JS_EXCEPTION;
        int64_t status = d_set_attr(dom,node,name,text.data,text.length,false);
        d_string_free(dom,&text);
        return status == OS64_HTML_OK ? JS_UNDEFINED : d_page_error(ctx,status);
    }
    const os64_html_attr_t *attr = os64_html_attr(node,name);
    const char *text = attr != NULL ? attr->value : "";
    if (magic == C_SRC && attr != NULL) {
        char absolute[OS64_DOM_URL_MAX];
        if (os64_dom_resolve(dom->document,d_fallback_base(dom),text,absolute,sizeof(absolute)))
            return JS_NewString(ctx,absolute);
    }
    if (magic == C_WIDTH || magic == C_HEIGHT) {
        return d_image_dimension(dom,ctx,node,magic == C_HEIGHT);
    }
    return JS_NewString(ctx,text);
}

void os64_dom_set_user_agent(os64_dom_t *dom, const char *(*provider)(void *), void *opaque)
{
    if (dom == NULL || dom->closed || dom->departure_finishing || dom->departure_finished) return;
    dom->user_agent = provider;
    dom->user_agent_opaque = opaque;
    d_agent_changed(dom);
}

/* THE BINDING'S AGENT (CHROME_LIKE.md § 4) is one state: the provider's
 * text when the host last set it, copied here, which every member that
 * says the agent reads, and everything else that follows the agent is
 * brought to it in this call, so no read answers for the agent before
 * (Chrome's members stay as they were only when the realm cannot be
 * entered, d_chrome_agent). A provider that cannot be asked (the
 * document's services inactive), or a copy the binding's budget refuses,
 * leaves yonder's own. */
void d_agent_changed(os64_dom_t *dom)
{
    char *copy = NULL;
    if (dom->user_agent != NULL && d_provider_enter(dom)) {
        const char *agent = dom->user_agent(dom->user_agent_opaque);
        size_t length = agent != NULL ? os64_strlen(agent) : 0;
        if (agent != NULL && (copy = d_alloc(dom, length + 1)) != NULL) os64_memcpy(copy, agent, length + 1);
        d_provider_leave(dom);
    }
    d_free(dom, dom->agent);
    dom->agent = copy;
    d_chrome_agent(dom);
}

void os64_dom_set_cookies(os64_dom_t *dom, const os64_dom_cookies_t *cookies)
{
    if (dom == NULL || dom->closed || dom->departure_finishing || dom->departure_finished) return;
    if (cookies != NULL) dom->cookies = *cookies;
    else os64_memset(&dom->cookies, 0, sizeof(dom->cookies));
}

static void global_miss(void *opaque, const char *name)
{
    os64_dom_t *dom = opaque;
    if (dom->global_miss != NULL && d_provider_enter(dom)) {
        dom->global_miss(dom->global_miss_opaque, name);
        d_provider_leave(dom);
    }
}

int d_global_miss_heard(os64_dom_t *dom, JSContext *ctx, JSAtom name)
{
    if (dom->global_miss == NULL) return 0;
    JSValue value = JS_AtomToValue(ctx, name);
    if (JS_IsException(value)) return -1;
    int result = 0;
    if (JS_IsString(value)) {
        const char *text = JS_ToCString(ctx, value);
        if (text != NULL) global_miss(dom, text);
        else result = -1;
        JS_FreeCString(ctx, text);
    }
    JS_FreeValue(ctx, value);
    return result;
}

bool d_census_script_listens(const os64_dom_t *any, JSContext *ctx)
{
    JSContext *script = JS_GetNearestScriptContext(ctx);
    if (script == NULL) return true;
    if (any->cluster == NULL) return script == any->own_context && any->global_miss != NULL;
    for (size_t i = 0; i < any->cluster->count; i++) {
        const os64_dom_t *member = any->cluster->members[i];
        if (member->own_context == script) return member->global_miss != NULL;
    }
    return false;
}

void os64_dom_set_global_miss(os64_dom_t *dom, void (*heard)(void *opaque, const char *name),
                              void *opaque)
{
    if (dom == NULL || dom->closed || (heard != NULL && !d_delivery_active(dom))) return;
    /* Failed realms cannot lend a context. Clear the native route before
     * querying it; any remaining engine trampoline sees no host callback,
     * and its DOM shell stays alive through engine destruction. */
    if (heard == NULL) {
        dom->global_miss = NULL;
        dom->global_miss_opaque = NULL;
    }
    os64_js_outcome_t outcome;
    JSContext *ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &outcome);
    if (ctx != NULL) {
        dom->global_miss = heard;
        dom->global_miss_opaque = heard != NULL ? opaque : NULL;
        JS_SetGlobalMissHandler(ctx, heard != NULL ? global_miss : NULL, heard != NULL ? dom : NULL);
    }
}

/* THE MEMBER CENSUS (os64_dom_set_member_miss, os64_dom_set_member_asked,
 * os64_dom_set_member_listed). The engine hears a lookup's miss, a page's
 * question that found a name missing, and a page's listing, each through a
 * handler of its own, on an object libdom marked (JS_SetMemberMissHeard,
 * libjs patches 0052 and 0063) and gives the object back, or for an
 * instance of a prototype marked for its instances (THE INSTANCES, below)
 * that prototype; this table says which interface it is heard as. libjs
 * marks each module's import.meta, which is in no table (census_named).
 * The engine hands each hearing to the handlers of the realm that MADE the
 * object (patch 0064), whichever window's script asked, so a frame reading
 * `parent.navigator.x` is heard in the parent's table, and the table holds
 * only objects this binding's own realm made (census_add). A question or a
 * listing whose maker has no handler for it is handed to the asking
 * script's realm instead (patch 0064's js_census_hearer): that is how a
 * window proxy made by a window with no census reaches this handler, and a
 * proxy is answered for the window it names (below). Any other object of
 * another realm handed here is in no entry of this table, so it is heard
 * for nothing, save the corner DEBTS.md books (an entry whose object the
 * page let go, at whose address another realm's object, still marked from
 * that realm's own census, was made). The table is made when the hook is
 * installed and holds no reference. An entry whose object the page let go
 * is otherwise asked for only if an object this realm made at its address
 * is marked: one starts unmarked, and this binding marks only as it makes a
 * new table, which replaces the whole of the old one. An import.meta made
 * at such an address is the exception (DEBTS.md): it is heard by the gone
 * object's name.
 * A question or listing about the global or an entry is heard only for an
 * asker that may reach it (census_asker_may).
 * A window proxy is marked from birth (d_window_proxy) and is no entry: a
 * question or listing that reaches it is about the window it names now,
 * which census_proxy_window answers whichever realm's handler it arrived
 * at, since the realm that made a context's proxy need not be the window
 * it names. */
typedef struct DCensus {
    const void *object;
    char *name;
    bool statics;
} DCensus;

void d_member_census_free(os64_dom_t *dom)
{
    for (uint32_t i = 0; i < dom->census_count; i++) d_free(dom, dom->census[i].name);
    d_free(dom, dom->census);
    dom->census = NULL;
    dom->census_count = 0;
}

void d_member_census_detach(os64_dom_t *dom)
{
    dom->global_miss = NULL;
    dom->global_miss_opaque = NULL;
    dom->member_miss = NULL;
    dom->member_miss_opaque = NULL;
    dom->member_listed = NULL;
    dom->member_listed_opaque = NULL;
    dom->global_asked = NULL;
    dom->global_asked_opaque = NULL;
    dom->member_asked = NULL;
    dom->member_asked_opaque = NULL;
    d_member_census_free(dom);
}

/* The table's entry for `object`, NULL for an object it does not hold. */
static const DCensus *census_find(const os64_dom_t *dom, JSValueConst object)
{
    const void *at = JS_VALUE_GET_PTR(object);
    uint32_t low = 0, high = dom->census_count;
    while (low < high) {
        uint32_t mid = low + (high - low) / 2;
        if ((uintptr_t)dom->census[mid].object < (uintptr_t)at) low = mid + 1;
        else high = mid;
    }
    return low < dom->census_count && dom->census[low].object == at ? &dom->census[low] : NULL;
}

/* What a marked object is heard as: its entry in the table, or, for a
 * module's import.meta, `import.meta`. libjs makes and marks one for each
 * module it compiles, so they are in no table: a marked object of this
 * realm's that is no entry, no window proxy and has no prototype is one. A
 * page that gives its import.meta a prototype is heard no more. */
static const DCensus *census_named(const os64_dom_t *dom, JSValueConst object)
{
    static const DCensus kImportMeta = {NULL, "import.meta", false};
    const DCensus *entry = census_find(dom, object);
    if (entry != NULL || dom->census == NULL) return entry;
    os64_js_outcome_t outcome;
    JSContext *ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &outcome);
    if (ctx == NULL || JS_GetObjectRealm(ctx, object) != ctx || d_window_proxy_target(object) != NULL) return NULL;
    JSValue prototype = JS_GetPrototype(ctx, object);
    bool none = JS_IsNull(prototype);
    JS_FreeValue(ctx, prototype);
    return none ? &kImportMeta : NULL;
}

static void global_asked(void *opaque, const char *name);

static void member_miss(void *opaque, JSValueConst object, const char *name)
{
    os64_dom_t *dom = opaque;
    const DCensus *entry = census_named(dom, object);
    if (entry == NULL) return;
    if (dom->member_miss != NULL && d_provider_enter(dom)) {
        dom->member_miss(dom->member_miss_opaque, entry->name, name, entry->statics);
        d_provider_leave(dom);
    }
}

/* Whether the asker (the current settings: the asking script's window, or
 * another window's when its builtin asked, a window of the script's own
 * origin, since only such a window lets a script reach its builtins) is of
 * `dom`'s origin: false
 * for a window with no origin, and for an asker that cannot be named (no
 * settings asking, or none of the cluster's windows that are not closed:
 * a removed frame's window still names its code's asker). */
static bool census_asker_of_origin(os64_dom_t *dom)
{
    if (dom->binding_origin == NULL) return false;
    os64_dom_t *source = d_origin_binding(dom, OS64_JS_SETTINGS_CURRENT);
    return source != NULL && way_origin_same(dom->binding_origin, source->binding_origin);
}

/* Whether a question or listing about `dom`'s global or one of its table's
 * objects is heard for the script asking: always for a window with no
 * origin, which grants every window access (member_access), or in no
 * cluster, which has no windows to name an asker among (d_origin_binding)
 * and no window of another origin; otherwise only for an asker of its
 * origin (census_asker_of_origin), so an asker that cannot be named is not
 * heard. Another origin may still reach such an object, the guarded
 * Location, whose listing for it is the cross-origin names, no fact about
 * the window. */
static bool census_asker_may(os64_dom_t *dom)
{
    return dom->binding_origin == NULL || dom->cluster == NULL || census_asker_of_origin(dom);
}

/* The window a marked window proxy names, when its census is on and the
 * script asking may reach it: the context's current window, its global-miss
 * hook set, of the asking settings' origin. NULL for a context with no
 * window, a window with its global-miss hook cleared or with no origin, no
 * settings asking, or another origin: a cross-origin window's question is
 * refused before it has an answer, and its listing is of its cross-origin
 * names, no fact about the window. */
static os64_dom_t *census_proxy_window(os64_dom_t *target)
{
    return target != NULL && target->global_miss != NULL && census_asker_of_origin(target) ? target : NULL;
}

/* A page's question about a watched object that found a name missing
 * (os64_dom_set_member_asked), named as member_miss names a lookup's, heard
 * only for an asker census_asker_may admits. A question about a window
 * proxy is a question about that window's global, told to its own global
 * ask hook (global_asked) when census_proxy_window names the window. */
static void member_asked(void *opaque, JSValueConst object, const char *name)
{
    os64_dom_t *dom = opaque;
    os64_dom_t *target = d_window_proxy_target(object);
    if (target != NULL) {
        target = census_proxy_window(target);
        if (target != NULL) global_asked(target, name);
        return;
    }
    const DCensus *entry = census_named(dom, object);
    if (entry == NULL || !census_asker_may(dom)) return;
    if (dom->member_asked != NULL && d_provider_enter(dom)) {
        dom->member_asked(dom->member_asked_opaque, entry->name, name, entry->statics);
        d_provider_leave(dom);
    }
}

/* A page's listing of the own names of the global object or a watched one
 * (os64_dom_set_member_listed): the engine hands over the global object,
 * which is heard as `Window`, or a marked one, which is heard as the table
 * says, each only for an asker census_asker_may admits; or a window proxy,
 * heard as `Window` by the window census_proxy_window names. */
static void member_listed(void *opaque, JSValueConst object)
{
    os64_dom_t *dom = opaque;
    const char *name = "Window";
    bool statics = false;
    os64_dom_t *target = d_window_proxy_target(object);
    if (target != NULL) {
        dom = census_proxy_window(target);
        if (dom == NULL) return;
    }
    else {
        if (dom->window == NULL || JS_VALUE_GET_PTR(object) != JS_VALUE_GET_PTR(dom->window->value)) {
            const DCensus *entry = census_named(dom, object);
            if (entry == NULL) return;
            name = entry->name;
            statics = entry->statics;
        }
        if (!census_asker_may(dom)) return;
    }
    if (dom->member_listed != NULL && d_provider_enter(dom)) {
        dom->member_listed(dom->member_listed_opaque, name, statics);
        d_provider_leave(dom);
    }
}

int d_member_miss_heard(os64_dom_t *dom, JSContext *ctx, JSValueConst object, JSAtom name)
{
    if (dom->member_miss == NULL || dom->global_miss == NULL) return 0;
    JSValue value = JS_AtomToValue(ctx, name);
    if (JS_IsException(value)) return -1;
    int result = 0;
    if (JS_IsString(value)) {
        const char *text = JS_ToCString(ctx, value);
        if (text == NULL) result = -1;
        else {
            /* A name of digits alone is taken for an index, which the
             * engine does not hear. */
            const char *at = text;
            while (*at >= '0' && *at <= '9') at++;
            if (*at != '\0' || at == text) member_miss(dom, object, text);
        }
        JS_FreeCString(ctx, text);
    }
    JS_FreeValue(ctx, value);
    return result;
}

/* `object` into the table at `*n` as `name`, and marked, when this realm
 * made it: the engine hands an object's hearings to the realm that made it,
 * so another window's object hung on this window before its census began
 * is that window's to name, and an entry for it here would never be asked
 * for. False on no memory. */
static bool census_add(os64_dom_t *dom, JSContext *ctx, DCensus *table, uint32_t *n, JSValueConst object,
                       const char *name, bool statics)
{
    if (JS_GetObjectRealm(ctx, object) != ctx) return true;
    size_t length = os64_strlen(name);
    char *copy = d_alloc(dom, length + 1);
    if (copy == NULL) return false;
    os64_memcpy(copy, name, length + 1);
    table[(*n)++] = (DCensus){JS_VALUE_GET_PTR(object), copy, statics};
    JS_SetMemberMissHeard(object, true);
    return true;
}

/* THE INSTANCES. A watched constructor's prototype is also marked for its
 * instances (JS_SetMemberInstancesHeard, libjs patch 0064), so what a 2D
 * context, a DOMPoint or a URL lacks is heard as its interface, unless
 * census_instances_heard says no. The roots it asks about are the
 * prototypes of window's own interfaces of those names, met by address. */
static const char *const kNodeOrEvent[] = {"Node", "Event"};
static const char *const kStyle[] = {"CSSStyleDeclaration"};
static const char *const kNamedProperties[] = {"Storage", "DOMStringMap", "HTMLCollection", "HTMLAllCollection",
                                               "NamedNodeMap", "PluginArray", "MimeTypeArray", "Plugin", "Window"};
#define CENSUS_COUNT(array) (sizeof(array) / sizeof((array)[0]))
typedef struct DCensusRoots {
    const void *node_or_event[CENSUS_COUNT(kNodeOrEvent)];
    const void *style[CENSUS_COUNT(kStyle)];
    const void *named[CENSUS_COUNT(kNamedProperties)];
} DCensusRoots;

/* The prototype of window's own interface `name`, by address, NULL when
 * window has none: taken as data properties, so no getter runs. */
static const void *census_root(JSContext *ctx, JSValueConst global, JSAtom prototype, const char *name)
{
    const void *root = NULL;
    JSAtom atom = JS_NewAtom(ctx, name);
    if (atom == JS_ATOM_NULL) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return NULL;
    }
    JSPropertyDescriptor desc;
    int found = JS_GetOwnProperty(ctx, &desc, global, atom);
    JS_FreeAtom(ctx, atom);
    if (found < 0) JS_FreeValue(ctx, JS_GetException(ctx));
    if (found <= 0) return NULL;
    JSValue constructor = (desc.flags & JS_PROP_GETSET) == 0 ? desc.value : JS_UNDEFINED;
    JS_FreeValue(ctx, desc.getter);
    JS_FreeValue(ctx, desc.setter);
    JSPropertyDescriptor proto;
    found = JS_IsObject(constructor) ? JS_GetOwnProperty(ctx, &proto, constructor, prototype) : 0;
    if (found < 0) JS_FreeValue(ctx, JS_GetException(ctx));
    if (found > 0) {
        if ((proto.flags & JS_PROP_GETSET) == 0 && JS_IsObject(proto.value)) root = JS_VALUE_GET_PTR(proto.value);
        JS_FreeValue(ctx, proto.value);
        JS_FreeValue(ctx, proto.getter);
        JS_FreeValue(ctx, proto.setter);
    }
    JS_FreeValue(ctx, constructor);
    return root;
}

static void census_roots(JSContext *ctx, JSValueConst global, JSAtom prototype, DCensusRoots *roots)
{
    for (size_t i = 0; i < CENSUS_COUNT(kNodeOrEvent); i++)
        roots->node_or_event[i] = census_root(ctx, global, prototype, kNodeOrEvent[i]);
    for (size_t i = 0; i < CENSUS_COUNT(kStyle); i++)
        roots->style[i] = census_root(ctx, global, prototype, kStyle[i]);
    for (size_t i = 0; i < CENSUS_COUNT(kNamedProperties); i++)
        roots->named[i] = census_root(ctx, global, prototype, kNamedProperties[i]);
}

/* Whether `object`, or an object on its prototype chain, is one of
 * `roots`, by JS_GetPrototype, which runs no page code on the chains there
 * before a page runs, when the census is made (os64_dom_set_member_miss). */
static bool census_chain_reaches(JSContext *ctx, JSValueConst object, const void *const *roots, size_t count)
{
    JSValue at = JS_DupValue(ctx, object);
    bool reached = false;
    while (!reached && JS_IsObject(at)) {
        for (size_t i = 0; i < count; i++)
            if (roots[i] != NULL && roots[i] == JS_VALUE_GET_PTR(at)) reached = true;
        JSValue next = JS_GetPrototype(ctx, at);
        JS_FreeValue(ctx, at);
        at = next;
    }
    if (JS_IsException(at)) JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeValue(ctx, at);
    return reached;
}

/* Whether `prototype`'s instances are heard as its interface. Each no is
 * one family, on a line of its own. */
static bool census_instances_heard(JSContext *ctx, JSValueConst prototype, const DCensusRoots *roots)
{
    /* The language's own (an array, a promise, an error): a page's data. */
    if (JS_IsLanguagePrototype(ctx, prototype)) return false;
    /* A node or an event: a page hangs names of its own on them as freely
     * as on its own objects. */
    if (census_chain_reaches(ctx, prototype, roots->node_or_event, CENSUS_COUNT(roots->node_or_event))) return false;
    /* A style declaration: what it lacks is a CSS property's name, a gap
     * in the style engine and not a member of the platform's objects. */
    if (census_chain_reaches(ctx, prototype, roots->style, CENSUS_COUNT(roots->style))) return false;
    /* An interface with named properties: it answers names from data (a
     * collection's ids, storage's keys), so a missing name is a missing
     * datum. */
    if (census_chain_reaches(ctx, prototype, roots->named, CENSUS_COUNT(roots->named))) return false;
    return true;
}

/* Each constructor on window (a data property whose value is a
 * constructor: the platform's interfaces and the language's own, as there
 * are no others before a page runs) and its prototype, the prototype marked
 * for its instances as census_instances_heard says, then those of the six
 * objects a page asks most of that window has. -1 on no memory or a failed
 * read of window's names. */
static int census_make(os64_dom_t *dom, JSContext *ctx)
{
    static const char *const kObjects[] = {"Navigator", "Screen", "Performance", "History", "Location", "Document"};
    JSAtom prototype = JS_NewAtom(ctx, "prototype");
    if (prototype == JS_ATOM_NULL) return -1;
    JSValue global = JS_GetGlobalObject(ctx);
    JSPropertyEnum *own = NULL;
    uint32_t own_count = 0;
    if (JS_GetOwnPropertyNames(ctx, &own, &own_count, global, JS_GPN_STRING_MASK) < 0) {
        JS_FreeValue(ctx, global);
        JS_FreeAtom(ctx, prototype);
        return -1;
    }
    size_t room = (size_t)own_count * 2 + sizeof(kObjects) / sizeof(kObjects[0]);
    DCensusRoots roots;
    census_roots(ctx, global, prototype, &roots);
    DCensus *table = d_alloc(dom, room * sizeof(*table));
    uint32_t n = 0;
    bool fine = table != NULL;
    for (uint32_t i = 0; fine && i < own_count; i++) {
        JSPropertyDescriptor desc;
        int found = JS_GetOwnProperty(ctx, &desc, global, own[i].atom);
        if (found < 0) {
            JS_FreeValue(ctx, JS_GetException(ctx));
            continue;
        }
        if (found == 0) continue;
        JSValue constructor = (desc.flags & JS_PROP_GETSET) == 0 ? desc.value : JS_UNDEFINED;
        JS_FreeValue(ctx, desc.getter);
        JS_FreeValue(ctx, desc.setter);
        if (JS_IsConstructor(ctx, constructor)) {
            const char *name = JS_AtomToCString(ctx, own[i].atom);
            JSPropertyDescriptor proto;
            int has = name != NULL ? JS_GetOwnProperty(ctx, &proto, constructor, prototype) : -1;
            if (has < 0) JS_FreeValue(ctx, JS_GetException(ctx));
            if (name != NULL) fine = census_add(dom, ctx, table, &n, constructor, name, true);
            if (has > 0) {
                if (fine && (proto.flags & JS_PROP_GETSET) == 0 && JS_IsObject(proto.value)) {
                    fine = census_add(dom, ctx, table, &n, proto.value, name, false);
                    if (fine && JS_GetObjectRealm(ctx, proto.value) == ctx)
                        JS_SetMemberInstancesHeard(proto.value, census_instances_heard(ctx, proto.value, &roots));
                }
                JS_FreeValue(ctx, proto.value);
                JS_FreeValue(ctx, proto.getter);
                JS_FreeValue(ctx, proto.setter);
            }
            JS_FreeCString(ctx, name);
        }
        JS_FreeValue(ctx, constructor);
    }
    JS_FreePropertyEnum(ctx, own, own_count);
    JS_FreeValue(ctx, global);
    /* The six are the binding's own, the objects window's getters answer,
     * taken where it keeps them and not through the getters: a framed
     * window's members answer only inside a settings scope, and a read
     * that missed would be the global census's to hear. A classic window
     * has no screen and no performance. A framed window's location is an
     * object that forwards its lookups, whose misses the engine does not
     * hear: its entry is the one its own forward asks (location_get). A
     * page's question or listing is asked of it, and the engine hears
     * those on it as on any marked object. */
    const DValue *held[] = {dom->navigator, dom->screen, dom->performance, dom->history, dom->location};
    for (size_t i = 0; fine && i < sizeof(held) / sizeof(held[0]); i++) {
        /* A worker's navigator is a WorkerNavigator. */
        const char *name = i == 0 && d_is_worker(dom) ? "WorkerNavigator" : kObjects[i];
        if (held[i] != NULL && JS_IsObject(held[i]->value))
            fine = census_add(dom, ctx, table, &n, held[i]->value, name, false);
    }
    if (fine && dom->document != NULL) {
        JSValue document = d_wrap(dom, ctx, dom->document->document);
        if (JS_IsException(document)) {
            JS_FreeValue(ctx, JS_GetException(ctx));
            fine = false;
        }
        else if (JS_IsObject(document)) fine = census_add(dom, ctx, table, &n, document, kObjects[5], false);
        JS_FreeValue(ctx, document);
    }
    JS_FreeAtom(ctx, prototype);
    /* By address, for member_miss's search, an insertion sort, which keeps
     * the order names were met in: an object window names twice (an
     * alias, `webkitURL` beside `URL`) keeps the first. */
    for (uint32_t i = 1; fine && i < n; i++) {
        DCensus entry = table[i];
        uint32_t k = i;
        for (; k > 0 && (uintptr_t)table[k - 1].object > (uintptr_t)entry.object; k--) table[k] = table[k - 1];
        table[k] = entry;
    }
    uint32_t kept = 0;
    for (uint32_t i = 0; fine && i < n; i++) {
        if (kept != 0 && table[kept - 1].object == table[i].object) d_free(dom, table[i].name);
        else table[kept++] = table[i];
    }
    if (fine) n = kept;
    if (!fine) {
        for (uint32_t i = 0; i < n; i++) d_free(dom, table[i].name);
        d_free(dom, table);
        return -1;
    }
    dom->census = table;
    dom->census_count = n;
    return 0;
}

/* A KEPT WINDOW'S NEW DOCUMENT (window_keep.inc) is the Document instance
 * window's getter answers from then on, a new object the table does not
 * hold. The room is made beforehand: a table one entry longer than the one
 * in place, and the name, both NULL when there is no table. The mark
 * wraps the window's document and puts it in its place by address, taking
 * the room; with no room, or a table that has changed since the room was
 * made (*room_count says for which length it was made), or a wrapper that
 * cannot be made, the room is freed and the document goes unmarked: the
 * census is the host's record, and a mark it lacks costs a miss it does
 * not hear. */
int d_census_room(os64_dom_t *dom, struct DCensus **room, char **name, uint32_t *room_count)
{
    *room = NULL;
    *name = NULL;
    *room_count = dom->census_count;
    if (dom->census == NULL) return 0;
    static const char kDocument[] = "Document";
    *room = d_alloc(dom, ((size_t)dom->census_count + 1) * sizeof(**room));
    *name = d_alloc(dom, sizeof(kDocument));
    if (*room == NULL || *name == NULL) {
        d_census_room_free(dom, *room, *name);
        *room = NULL;
        *name = NULL;
        return -1;
    }
    os64_memcpy(*name, kDocument, sizeof(kDocument));
    return 0;
}

void d_census_room_free(os64_dom_t *dom, struct DCensus *room, char *name)
{
    d_free(dom, room);
    d_free(dom, name);
}

void d_census_mark_document(os64_dom_t *dom, JSContext *ctx, struct DCensus *room, char *name, uint32_t room_count)
{
    JSValue document = room != NULL && dom->census != NULL && dom->census_count == room_count
        ? d_wrap(dom, ctx, dom->document->document) : JS_UNDEFINED;
    if (JS_IsException(document)) JS_FreeValue(ctx, JS_GetException(ctx));
    if (!JS_IsObject(document) || JS_GetObjectRealm(ctx, document) != ctx ||
        census_find(dom, document) != NULL) {
        JS_FreeValue(ctx, document);
        d_census_room_free(dom, room, name);
        return;
    }
    const void *at = JS_VALUE_GET_PTR(document);
    uint32_t k = 0;
    while (k < dom->census_count && (uintptr_t)dom->census[k].object < (uintptr_t)at) {
        room[k] = dom->census[k];
        k++;
    }
    room[k] = (DCensus){at, name, false};
    for (uint32_t i = k; i < dom->census_count; i++) room[i + 1] = dom->census[i];
    d_free(dom, dom->census);
    dom->census = room;
    dom->census_count++;
    JS_SetMemberMissHeard(document, true);
    JS_FreeValue(ctx, document);
}

void os64_dom_set_member_miss(os64_dom_t *dom,
                              void (*heard)(void *opaque, const char *interface, const char *name, bool statics),
                              void *opaque)
{
    if (dom == NULL || dom->closed || (heard != NULL && !d_delivery_active(dom))) return;
    /* As the global hook's: the native route is cleared before the context
     * is asked for, which a failed realm cannot lend. */
    if (heard == NULL) {
        dom->member_miss = NULL;
        dom->member_miss_opaque = NULL;
    }
    os64_js_outcome_t outcome;
    JSContext *ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &outcome);
    if (ctx == NULL) return;
    JS_SetMemberMissHandler(ctx, NULL, NULL);
    d_member_census_free(dom);
    if (heard == NULL) return;
    if (census_make(dom, ctx) < 0) return;
    dom->member_miss = heard;
    dom->member_miss_opaque = opaque;
    JS_SetMemberMissHandler(ctx, member_miss, dom);
}

void os64_dom_set_member_listed(os64_dom_t *dom, void (*heard)(void *opaque, const char *interface, bool statics),
                                void *opaque)
{
    if (dom == NULL || dom->closed || (heard != NULL && !d_delivery_active(dom))) return;
    /* As the global hook's: the native route is cleared before the context
     * is asked for, which a failed realm cannot lend. */
    if (heard == NULL) {
        dom->member_listed = NULL;
        dom->member_listed_opaque = NULL;
    }
    os64_js_outcome_t outcome;
    JSContext *ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &outcome);
    if (ctx == NULL) return;
    dom->member_listed = heard;
    dom->member_listed_opaque = heard != NULL ? opaque : NULL;
    JS_SetMemberListHandler(ctx, heard != NULL ? member_listed : NULL, heard != NULL ? dom : NULL);
}

/* A page's question about the global object that found a name missing
 * (os64_dom_set_global_asked). */
static void global_asked(void *opaque, const char *name)
{
    os64_dom_t *dom = opaque;
    if (dom->global_asked != NULL && d_provider_enter(dom)) {
        dom->global_asked(dom->global_asked_opaque, name);
        d_provider_leave(dom);
    }
}

void os64_dom_set_global_asked(os64_dom_t *dom, void (*heard)(void *opaque, const char *name), void *opaque)
{
    if (dom == NULL || dom->closed || (heard != NULL && !d_delivery_active(dom))) return;
    /* As the global hook's: the native route is cleared before the context
     * is asked for, which a failed realm cannot lend. */
    if (heard == NULL) {
        dom->global_asked = NULL;
        dom->global_asked_opaque = NULL;
    }
    os64_js_outcome_t outcome;
    JSContext *ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &outcome);
    if (ctx == NULL) return;
    dom->global_asked = heard;
    dom->global_asked_opaque = heard != NULL ? opaque : NULL;
    JS_SetGlobalAskHandler(ctx, heard != NULL ? global_asked : NULL, heard != NULL ? dom : NULL);
}

void os64_dom_set_member_asked(os64_dom_t *dom,
                               void (*heard)(void *opaque, const char *interface, const char *name, bool statics),
                               void *opaque)
{
    if (dom == NULL || dom->closed || (heard != NULL && !d_delivery_active(dom))) return;
    /* As the global hook's: the native route is cleared before the context
     * is asked for, which a failed realm cannot lend. */
    if (heard == NULL) {
        dom->member_asked = NULL;
        dom->member_asked_opaque = NULL;
    }
    os64_js_outcome_t outcome;
    JSContext *ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &outcome);
    if (ctx == NULL) return;
    dom->member_asked = heard;
    dom->member_asked_opaque = heard != NULL ? opaque : NULL;
    JS_SetMemberAskHandler(ctx, heard != NULL ? member_asked : NULL, heard != NULL ? dom : NULL);
}

/* An interface object: there to be named, never to be called. Under V8's
 * error dialect a construction names the interface, as Blink's binding
 * does: its own name, held as the function's data, whatever the new
 * target is or the page has made `name` since. A call is plain "Illegal
 * constructor", as Blink's is for an interface that has no constructor
 * there (an HTML element's has one in Blink: DEBTS.md); the engine passes
 * a construction's new target as `self`, so a call whose receiver is a
 * constructor is read as one. */
static JSValue illegal_constructor(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                                   JSValue *data)
{
    (void)argc; (void)argv; (void)magic;
    if (JS_GetErrorDialect(ctx) != JS_ERROR_DIALECT_V8 || !JS_IsConstructor(ctx, self))
        return JS_ThrowTypeError(ctx, "Illegal constructor");
    const char *name = JS_ToCString(ctx, data[0]);
    if (name == NULL) return JS_EXCEPTION;
    d_throw_illegal_constructor(ctx, name);
    JS_FreeCString(ctx, name);
    return JS_EXCEPTION;
}

/* Made in its own realm (JS_NewCFunctionDataOwnRealm), so the TypeError it
 * throws is its window's, in its window's dialect, whichever window calls
 * it, as Chrome's is. */
static JSValue illegal_interface(JSContext *ctx, const char *name)
{
    JSValue held = JS_NewString(ctx, name);
    if (JS_IsException(held)) return held;
    JSValue f = JS_NewCFunctionDataOwnRealm(ctx, illegal_constructor, 0, 0, 1, (JSValueConst *)&held);
    if (!JS_IsException(f) &&
        (!JS_SetConstructorBit(ctx, f, true) ||
         JS_DefinePropertyValueStr(ctx, f, "name", JS_DupValue(ctx, held), JS_PROP_CONFIGURABLE) < 0)) {
        JS_FreeValue(ctx, f);
        f = JS_EXCEPTION;
    }
    JS_FreeValue(ctx, held);
    return f;
}

/* `new DocumentFragment()` (DOM § 4.7): an empty fragment of the window's
 * document. Made as a JS_CFUNC_constructor, so the engine refuses every
 * call that is not a construct call before this runs (WebIDL: an
 * interface's constructor is never just called), whatever `this` the
 * caller chose; a function made that way carries no data, so it finds its
 * binding through its context (d_binding). The fragment's prototype is
 * new.target's `prototype`, so `class F extends DocumentFragment` makes an
 * F, and DocumentFragment's when that is not an object (WebIDL's "get
 * prototype from constructor"; there is one realm), read before the
 * fragment is made, since reading it may run a page's getter. */
static JSValue fragment_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    (void)argc; (void)argv;
    os64_dom_t *dom = d_binding(ctx);
    if (dom == NULL) return JS_EXCEPTION;
    JSValue prototype = JS_GetPropertyStr(ctx, new_target, "prototype");
    if (JS_IsException(prototype)) return JS_EXCEPTION;
    int64_t status;
    os64_html_node_t *fragment = os64_html_create_fragment(dom->document, &status);
    JSValue made = fragment != NULL ? d_wrap_constructed(dom, ctx, fragment, prototype)
                                    : d_html_error(ctx, status);
    JS_FreeValue(ctx, prototype);
    return made;
}

/* `new Text(data)` and `new Comment(data)` (DOM § 4.11, § 4.14): a node of
 * the window's document holding `data`, "" when it is undefined. As the
 * fragment's constructor, a construct call only, its prototype read from
 * new.target first, and the argument converted after (WebIDL converts in
 * that order, and either may run a page's script). `magic` is the kind. */
static JSValue character_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv,
                                     int magic)
{
    os64_dom_t *dom = d_binding(ctx);
    if (dom == NULL) return JS_EXCEPTION;
    JSValue prototype = JS_GetPropertyStr(ctx, new_target, "prototype");
    if (JS_IsException(prototype)) return JS_EXCEPTION;
    DString data = {0};
    if (argc > 0 && !JS_IsUndefined(argv[0]) && !d_string(dom, ctx, argv[0], &data)) {
        JS_FreeValue(ctx, prototype);
        return JS_EXCEPTION;
    }
    int64_t status;
    const char *text = data.data != NULL ? data.data : "";
    os64_html_node_t *node = magic == D_PROTO_TEXT
        ? os64_html_create_text(dom->document, text, data.length, &status)
        : os64_html_create_comment(dom->document, text, data.length, &status);
    d_string_free(dom, &data);
    JSValue made = node != NULL ? d_wrap_constructed(dom, ctx, node, prototype) : d_html_error(ctx, status);
    JS_FreeValue(ctx, prototype);
    return made;
}

/* An interface object's [[Prototype]] set to its parent interface's. The
 * engine's JS_SetPrototype takes its reference to the new prototype before
 * it copies a shape the object shares, and keeps it when that copy runs out
 * of memory, which leaves the parent alive past the runtime. Giving the
 * object a shape of its own first (`length`'s flags changed and changed
 * back, either of which fails cleanly) leaves the set nothing to
 * allocate. `length` is the interface's: its constructor's required
 * arguments, 0 for one that constructs nothing. */
static int interface_parent(JSContext *ctx, JSValueConst f, JSValueConst parent, int length)
{
    if (JS_DefinePropertyValueStr(ctx, f, "length", JS_NewInt32(ctx, length),
                                  JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE) < 0 ||
        JS_DefinePropertyValueStr(ctx, f, "length", JS_NewInt32(ctx, length), JS_PROP_CONFIGURABLE) < 0)
        return -1;
    return JS_SetPrototype(ctx, f, parent) < 0 ? -1 : 0;
}

/* Node's constants (DOM § 4.4), on the interface object and its prototype,
 * as WebIDL puts every constant: what `n.nodeType === Node.ELEMENT_NODE`
 * reads. */
static int node_constants(JSContext *ctx, JSValueConst target)
{
    static const struct { const char *name; int value; } kConstants[] = {
        {"ELEMENT_NODE", 1}, {"ATTRIBUTE_NODE", 2}, {"TEXT_NODE", 3}, {"CDATA_SECTION_NODE", 4},
        {"ENTITY_REFERENCE_NODE", 5}, {"ENTITY_NODE", 6}, {"PROCESSING_INSTRUCTION_NODE", 7},
        {"COMMENT_NODE", 8}, {"DOCUMENT_NODE", 9}, {"DOCUMENT_TYPE_NODE", 10},
        {"DOCUMENT_FRAGMENT_NODE", 11}, {"NOTATION_NODE", 12},
        {"DOCUMENT_POSITION_DISCONNECTED", 0x01}, {"DOCUMENT_POSITION_PRECEDING", 0x02},
        {"DOCUMENT_POSITION_FOLLOWING", 0x04}, {"DOCUMENT_POSITION_CONTAINS", 0x08},
        {"DOCUMENT_POSITION_CONTAINED_BY", 0x10}, {"DOCUMENT_POSITION_IMPLEMENTATION_SPECIFIC", 0x20},
    };
    for (unsigned i = 0; i < sizeof(kConstants) / sizeof(kConstants[0]); i++)
        if (JS_DefinePropertyValueStr(ctx, target, kConstants[i].name, JS_NewInt32(ctx, kConstants[i].value),
                                      JS_PROP_ENUMERABLE) < 0)
            return -1;
    return 0;
}

JSAtom d_string_tag_key(JSContext *ctx)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue symbol = JS_GetPropertyStr(ctx, global, "Symbol");
    JSValue tag = JS_GetPropertyStr(ctx, symbol, "toStringTag");
    JS_FreeValue(ctx, global);
    JS_FreeValue(ctx, symbol);
    JSAtom key = JS_IsSymbol(tag) ? JS_ValueToAtom(ctx, tag) : JS_ATOM_NULL;
    JS_FreeValue(ctx, tag);
    return key;
}

/* An interface prototype object's own `[Symbol.toStringTag]`: its
 * interface's name, configurable and neither writable nor enumerable, as
 * WebIDL § 3.7.3 has it. Object.prototype.toString reads it, so
 * `String(document.body)` is "[object HTMLElement]". */
static int string_tag(JSContext *ctx, JSValueConst prototype, JSAtom key, const char *name)
{
    JSValue text = JS_NewString(ctx, name);
    if (JS_IsException(text)) return -1;
    return JS_DefinePropertyValue(ctx, prototype, key, text, JS_PROP_CONFIGURABLE) < 0 ? -1 : 0;
}

/* The interface objects for the prototypes the binding has (WebIDL § 3.7):
 * `Element.prototype` is what every element inherits, so `el instanceof
 * Element` holds and a page may patch the prototype, as the Wayback
 * Machine's player does. One interface per prototype: an interface with no
 * prototype of its own here is not installed, since aliasing
 * it to a broader one would make `instanceof` lie, and the census says what
 * is missing (INTERFACES_FORMS.md). Each prototype's `constructor` is its
 * interface, and each interface object inherits its parent's
 * (`Object.getPrototypeOf(HTMLElement) === Element`), as its prototype
 * inherits its parent prototype (d_proto_parent); Node's is
 * Function.prototype. An interface whose standard gives it a constructor
 * the binding can honour constructs (DocumentFragment, Text, Comment,
 * Document, which makes an XML-kind document, implementation.c, and
 * HTMLElement for a custom element's definition, custom.c); the rest are
 * Illegal constructors, as WebIDL makes an interface without one. Node's constants come with Node, and each
 * prototype's Symbol.toStringTag with its interface. NamedNodeMap, whose
 * objects are no nodes, comes after them, over attr.c's prototype. The
 * Modern Web table's row (modern.c), so all of it exists only while
 * options.modern is set. */
int d_interfaces_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    static const struct { const char *name; unsigned proto; } kInterfaces[] = {
        {"Node", D_PROTO_NODE}, {"CharacterData", D_PROTO_CHARACTER_DATA},
        {"Text", D_PROTO_TEXT}, {"Comment", D_PROTO_COMMENT},
        {"DocumentFragment", D_PROTO_FRAGMENT}, {"Document", D_PROTO_DOCUMENT},
        {"DocumentType", D_PROTO_DOCTYPE}, {"Attr", D_PROTO_ATTR},
        {"Element", D_PROTO_ELEMENT}, {"SVGElement", D_PROTO_SVG}, {"MathMLElement", D_PROTO_MATHML},
        {"HTMLElement", D_PROTO_HTML_ELEMENT},
        {"HTMLFormElement", D_PROTO_FORM}, {"HTMLInputElement", D_PROTO_INPUT},
        {"HTMLTextAreaElement", D_PROTO_TEXTAREA}, {"HTMLSelectElement", D_PROTO_SELECT},
        {"HTMLOptionElement", D_PROTO_OPTION}, {"HTMLOptGroupElement", D_PROTO_OPTGROUP},
        {"HTMLTemplateElement", D_PROTO_TEMPLATE},
        {"HTMLButtonElement", D_PROTO_BUTTON}, {"HTMLImageElement", D_PROTO_IMAGE},
        {"HTMLScriptElement", D_PROTO_SCRIPT}, {"HTMLAnchorElement", D_PROTO_ANCHOR},
        {"HTMLLinkElement", D_PROTO_LINK}, {"HTMLLabelElement", D_PROTO_LABEL},
        {"HTMLFieldSetElement", D_PROTO_FIELDSET}, {"HTMLLegendElement", D_PROTO_LEGEND},
        {"HTMLOutputElement", D_PROTO_OUTPUT}, {"HTMLStyleElement", D_PROTO_STYLE},
        {"HTMLMetaElement", D_PROTO_META}, {"HTMLCanvasElement", D_PROTO_CANVAS},
        {"HTMLUnknownElement", D_PROTO_UNKNOWN}, {"HTMLTimeElement", D_PROTO_TIME},
        {"HTMLDivElement", D_PROTO_DIV}, {"HTMLBodyElement", D_PROTO_BODY},
        {"HTMLOListElement", D_PROTO_OLIST}, {"HTMLHeadElement", D_PROTO_HEAD},
        {"HTMLDataElement", D_PROTO_DATA}, {"HTMLLIElement", D_PROTO_LI}, {"HTMLAreaElement", D_PROTO_AREA},
        {"HTMLBaseElement", D_PROTO_BASE}, {"HTMLMapElement", D_PROTO_MAP}, {"HTMLModElement", D_PROTO_MOD},
        {"HTMLQuoteElement", D_PROTO_QUOTE}, {"HTMLTableCellElement", D_PROTO_TABLE_CELL},
        {"HTMLTableColElement", D_PROTO_TABLE_COL}, {"HTMLTableElement", D_PROTO_TABLE},
        {"HTMLTableRowElement", D_PROTO_TABLE_ROW}, {"HTMLTableSectionElement", D_PROTO_TABLE_SECTION},
        {"HTMLUListElement", D_PROTO_ULIST}, {"HTMLBRElement", D_PROTO_BR}, {"HTMLDListElement", D_PROTO_DLIST},
        {"HTMLDirectoryElement", D_PROTO_DIRECTORY}, {"HTMLFontElement", D_PROTO_FONT},
        {"HTMLHRElement", D_PROTO_HR}, {"HTMLHeadingElement", D_PROTO_HEADING},
        {"HTMLHtmlElement", D_PROTO_HTML}, {"HTMLMenuElement", D_PROTO_MENU},
        {"HTMLParagraphElement", D_PROTO_PARAGRAPH}, {"HTMLPreElement", D_PROTO_PRE},
        {"HTMLSpanElement", D_PROTO_SPAN}, {"HTMLTableCaptionElement", D_PROTO_TABLE_CAPTION},
        {"HTMLTitleElement", D_PROTO_TITLE},
        {"HTMLSourceElement", D_PROTO_SOURCE},
    };
    /* HTMLIFrameElement's is the frames row's (frames.c), with its members:
     * IFRAME.md's HTMLIFrameElement is one row. HTMLObjectElement's and
     * HTMLEmbedElement's are the embedded content row's (frames.c),
     * HTMLFrameElement's and HTMLFrameSetElement's the frameset row's
     * (frames.c), and HTMLMediaElement's, HTMLAudioElement's and
     * HTMLVideoElement's the media row's (media.c, video.c), for the same
     * reason. */
    _Static_assert(sizeof(kInterfaces) / sizeof(kInterfaces[0]) == D_PROTO_COUNT - 8,
                   "an interface object for each of the binding's prototypes but the frames, embedded, frameset "
                   "and media rows'");
    /* Each interface object made so far, by prototype kind, borrowed from
     * the global that holds it; the table names a parent before its
     * children. */
    JSValue made[D_PROTO_COUNT];
    for (unsigned k = 0; k < D_PROTO_COUNT; k++) made[k] = JS_UNDEFINED;
    JSAtom tag = d_string_tag_key(ctx);
    if (tag == JS_ATOM_NULL) return -1;
    int result = 0;
    for (unsigned i = 0; result == 0 && i < sizeof(kInterfaces) / sizeof(kInterfaces[0]); i++) {
        unsigned proto = kInterfaces[i].proto;
        JSValueConst prototype = dom->prototypes[proto]->value;
        int parent = d_proto_parent((int)proto);
        result = -1;
        if (parent >= 0 && JS_IsUndefined(made[parent])) break;
        JSValue f = proto == D_PROTO_FRAGMENT
            ? JS_NewCFunction2(ctx, fragment_constructor, kInterfaces[i].name, 0, JS_CFUNC_constructor, 0)
            : proto == D_PROTO_HTML_ELEMENT
            ? JS_NewCFunction2(ctx, d_html_element_constructor, kInterfaces[i].name, 0, JS_CFUNC_constructor, 0)
            : proto == D_PROTO_DOCUMENT
            ? JS_NewCFunction2(ctx, d_document_constructor, kInterfaces[i].name, 0, JS_CFUNC_constructor, 0)
            : proto == D_PROTO_TEXT || proto == D_PROTO_COMMENT
            ? JS_NewCFunctionMagic(ctx, character_constructor, kInterfaces[i].name, 0, JS_CFUNC_constructor_magic,
                                   (int)proto)
            : illegal_interface(ctx, kInterfaces[i].name);
        if (JS_IsException(f)) break;
        if (JS_SetConstructor(ctx, f, prototype) < 0 ||
            string_tag(ctx, prototype, tag, kInterfaces[i].name) < 0 ||
            (parent >= 0 && interface_parent(ctx, f, made[parent], 0) < 0) ||
            (proto == D_PROTO_NODE && (node_constants(ctx, f) < 0 || node_constants(ctx, prototype) < 0))) {
            JS_FreeValue(ctx, f);
            break;
        }
        made[proto] = f;
        if (JS_DefinePropertyValueStr(ctx, global, kInterfaces[i].name, f,
                                      JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0)
            break;
        result = 0;
    }
    JS_FreeAtom(ctx, tag);
    if (result < 0) return -1;
    /* NamedNodeMap's objects are no nodes, so its prototype is attr.c's. */
    JSValue map = d_attr_map_interface(dom, ctx);
    if (JS_IsException(map)) return -1;
    if (JS_DefinePropertyValueStr(ctx, global, "NamedNodeMap", map, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0)
        return -1;
    /* The lists the nodes hand out, each over the prototype its objects
     * already have (0f's P1b): a NodeList's (collection.c's static list
     * prototype, which childNodes and getElementsByName have too), an
     * HTMLCollection's (every other live collection), classList's and
     * relList's DOMTokenList, dataset's DOMStringMap, document.all's
     * HTMLAllCollection (all.c). None constructs. */
    JSValue collection = JS_GetClassProto(ctx, dom->collection_class);
    JSValue tokens = JS_GetClassProto(ctx, dom->token_class);
    JSValue strings = JS_GetClassProto(ctx, dom->map_class);
    JSValue all = JS_GetClassProto(ctx, d_all_class());
    const struct { const char *name; JSValueConst prototype; } kLists[] = {
        {"NodeList", dom->static_list->value}, {"HTMLCollection", collection},
        {"DOMTokenList", tokens}, {"DOMStringMap", strings}, {"HTMLAllCollection", all},
    };
    for (size_t i = 0; result == 0 && i < sizeof(kLists) / sizeof(kLists[0]); i++) {
        JSValue f = d_interface_new(ctx, kLists[i].name, 0, NULL, kLists[i].prototype, JS_UNDEFINED);
        if (JS_IsException(f) ||
            JS_DefinePropertyValueStr(ctx, global, kLists[i].name, f, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0)
            result = -1;
    }
    JS_FreeValue(ctx, collection);
    JS_FreeValue(ctx, tokens);
    JS_FreeValue(ctx, strings);
    JS_FreeValue(ctx, all);
    return result;
}

JSValue d_interface_tagged(JSContext *ctx, JSAtom tag, const char *name, int length, JSCFunction *constructor,
                           JSValueConst prototype, JSValueConst parent)
{
    JSValue f = constructor != NULL
        ? JS_NewCFunction2(ctx, constructor, name, length, JS_CFUNC_constructor, 0)
        : illegal_interface(ctx, name);
    if (JS_IsException(f)) return f;
    if (JS_SetConstructor(ctx, f, prototype) >= 0 && string_tag(ctx, prototype, tag, name) >= 0 &&
        (!JS_IsObject(parent) || interface_parent(ctx, f, parent, constructor != NULL ? length : 0) >= 0))
        return f;
    JS_FreeValue(ctx, f);
    return JS_EXCEPTION;
}

JSValue d_interface_new(JSContext *ctx, const char *name, int length, JSCFunction *constructor,
                        JSValueConst prototype, JSValueConst parent)
{
    JSAtom tag = d_string_tag_key(ctx);
    if (tag == JS_ATOM_NULL) return JS_EXCEPTION;
    JSValue f = d_interface_tagged(ctx, tag, name, length, constructor, prototype, parent);
    JS_FreeAtom(ctx, tag);
    return f;
}

JSValue d_interface_made(os64_dom_t *dom, JSContext *ctx, JSClassID id, const JSClassDef *definition, JSValue *out)
{
    if (!JS_IsRegisteredClass(dom->engine, id) && JS_NewClass(dom->engine, id, definition) < 0) return JS_EXCEPTION;
    JSValue prototype = JS_NewObject(ctx);
    DValue *held = d_retain(dom, ctx, prototype);
    if (held == NULL) return JS_EXCEPTION;
    JS_SetClassProto(ctx, id, JS_DupValue(ctx, prototype));
    *out = held->value;
    return d_interface_new(ctx, definition->class_name, 0, NULL, prototype, JS_UNDEFINED);
}

int d_interface_class(os64_dom_t *dom, JSContext *ctx, JSValueConst global, JSClassID id,
                      const JSClassDef *definition, JSValue *out)
{
    JSValue f = d_interface_made(dom, ctx, id, definition, out);
    if (JS_IsException(f) ||
        JS_DefinePropertyValueStr(ctx, global, definition->class_name, f, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0)
        return -1;
    return 0;
}

int d_worker_navigator_install(os64_dom_t *dom, JSContext *ctx, JSValueConst prototype)
{
    /* What Chrome's WorkerNavigator has of the window's Navigator (the
     * kit's capture, WORKERS.md § W1, as built), each the window's own
     * getter, which answers from the navigator it is called on. */
    static const struct { const char *name; int magic; } kMembers[] = {
        {"appCodeName", C_APP_CODE_NAME}, {"appName", C_APP_NAME}, {"appVersion", C_APP_VERSION},
        {"hardwareConcurrency", C_HARDWARE_CONCURRENCY}, {"language", C_LANGUAGE}, {"languages", C_LANGUAGES},
        {"onLine", C_ON_LINE}, {"platform", C_PLATFORM}, {"product", C_PRODUCT}, {"userAgent", C_USER_AGENT},
    };
    for (size_t i = 0; i < sizeof(kMembers) / sizeof(kMembers[0]); i++)
        if (d_accessor(dom, ctx, prototype, kMembers[i].name, classic, kMembers[i].magic, false) < 0) return -1;
    return 0;
}

int d_classic_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    if (d_style_install(dom, ctx) < 0) return -1;
    /* Over a prototype level of its own, which the Modern Web's row makes
     * Navigator.prototype (window.c's d_window_objects_install). */
    JSValue level = JS_NewObject(ctx);
    if (JS_IsException(level)) return -1;
    JSValue object = JS_NewObjectProto(ctx, level);
    JS_FreeValue(ctx, level);
    dom->navigator = d_retain(dom,ctx,object);
    if (dom->navigator == NULL) return -1;
    const char *names[] = {"userAgent","appName","appVersion","platform"};
    for (unsigned i = 0; i < 4; i++)
        if (d_accessor(dom,ctx,object,names[i],classic,C_USER_AGENT + (int)i,false) < 0) return -1;
    /* The rest of HTML's Navigator is the Modern Web's: the window objects
     * row moves these to Navigator.prototype with the four above, and
     * makes the lists `plugins` and `mimeTypes` and `languages` read. */
    if (dom->options.modern) {
        static const char *const kModern[] = {"appCodeName", "product", "productSub", "vendor", "vendorSub",
            "language", "languages", "onLine", "cookieEnabled", "hardwareConcurrency", "maxTouchPoints",
            "pdfViewerEnabled", "plugins", "mimeTypes", "webdriver"};
        _Static_assert(sizeof(kModern) / sizeof(kModern[0]) == C_JAVA_ENABLED - C_APP_CODE_NAME,
                       "a name for each Modern Web navigator attribute");
        for (unsigned i = 0; i < sizeof(kModern) / sizeof(kModern[0]); i++)
            if (d_accessor(dom,ctx,object,kModern[i],classic,C_APP_CODE_NAME + (int)i,false) < 0) return -1;
        if (d_method(dom,ctx,object,"javaEnabled",classic,0,C_JAVA_ENABLED) < 0) return -1;
    }
    if (d_accessor(dom,ctx,global,"navigator",classic,C_NAVIGATOR,false) < 0 ||
        d_accessor(dom,ctx,global,"event",classic,C_CURRENT_EVENT,false) < 0) return -1;
    JSValueConst doc = dom->prototypes[D_PROTO_DOCUMENT]->value;
    JSValueConst el = dom->prototypes[D_PROTO_ELEMENT]->value;
    JSValueConst form = dom->prototypes[D_PROTO_FORM]->value;
    JSValueConst image = dom->prototypes[D_PROTO_IMAGE]->value;
    if (d_accessor(dom,ctx,doc,"images",classic,C_IMAGES,false) < 0 ||
        d_accessor(dom,ctx,doc,"forms",classic,C_FORMS,false) < 0 ||
        d_accessor(dom,ctx,form,"elements",classic,C_ELEMENTS,false) < 0 ||
        /* `style`'s setter forwards to cssText with the Modern Web switch
         * on; off, it is the getter alone it always was. */
        d_accessor(dom,ctx,el,"style",classic,C_STYLE,dom->options.modern) < 0 ||
        d_accessor(dom,ctx,dom->prototypes[D_PROTO_HTML_ELEMENT]->value,"title",classic,C_TITLE,true) < 0 ||
        d_accessor(dom,ctx,doc,"cookie",classic,C_COOKIE,true) < 0 ||
        d_accessor(dom,ctx,image,"src",classic,C_SRC,true) < 0 ||
        d_accessor(dom,ctx,image,"width",classic,C_WIDTH,true) < 0 ||
        d_accessor(dom,ctx,image,"height",classic,C_HEIGHT,true) < 0 ||
        d_method(dom,ctx,doc,"captureEvents",classic,0,C_CAPTURE) < 0 ||
        d_method(dom,ctx,doc,"releaseEvents",classic,0,C_CAPTURE) < 0 ||
        d_implementation_classic(dom,ctx) < 0 || d_attr_classic(dom,ctx) < 0 || d_all_install(dom,ctx) < 0) return -1;
    const unsigned named_kinds[] = {D_PROTO_IMAGE,D_PROTO_FORM,D_PROTO_INPUT,
        D_PROTO_TEXTAREA,D_PROTO_SELECT,D_PROTO_BUTTON};
    for (unsigned i = 0; i < sizeof(named_kinds)/sizeof(named_kinds[0]); i++)
        if (d_accessor(dom,ctx,dom->prototypes[named_kinds[i]]->value,
                       "name",classic,C_NAME,true) < 0) return -1;
    JSValue constructor = JS_NewCFunctionDataOwnRealm(ctx,classic,0,C_IMAGE,1,&dom->anchor->value);
    if (JS_IsException(constructor)) return -1;
    if (d_function_name(ctx,constructor,"","Image") < 0) {
        JS_FreeValue(ctx,constructor);return -1;
    }
    if (!JS_SetConstructorBit(ctx,constructor,true) || JS_SetConstructor(ctx,constructor,image) < 0) {
        JS_FreeValue(ctx,constructor);return -1;
    }
    if (JS_DefinePropertyValueStr(ctx,global,"Image",constructor,JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0) return -1;
    JSValue function = JS_GetPropertyStr(ctx,global,"Function");
    if (JS_IsException(function)) return -1;
    JSValue function_prototype = JS_GetPropertyStr(ctx,function,"prototype");
    JS_FreeValue(ctx,function);
    if (JS_IsException(function_prototype)) return -1;
    /* A sloppy function's `arguments` and `caller`, an accessor pair on
     * Function.prototype as Chrome keeps them (the engine's legacy helpers
     * say which function and frame, and refuse the rest). */
    static const struct { const char *name; int get, set; } kLegacy[] = {
        {"arguments", C_LEGACY_ARGUMENTS, C_LEGACY_ARGUMENTS_SET},
        {"caller", C_LEGACY_CALLER, C_LEGACY_CALLER_SET}};
    int installed = 0;
    for (size_t i = 0; i < sizeof(kLegacy)/sizeof(kLegacy[0]) && installed >= 0; i++) {
        JSAtom legacy_name = JS_NewAtom(ctx,kLegacy[i].name);
        if (legacy_name == JS_ATOM_NULL) { installed = -1;break; }
        JSValue get = JS_NewCFunctionDataOwnRealm(ctx,classic,0,kLegacy[i].get,1,&dom->anchor->value);
        JSValue set = JS_IsException(get) ? JS_EXCEPTION
            : JS_NewCFunctionDataOwnRealm(ctx,classic,1,kLegacy[i].set,1,&dom->anchor->value);
        if (JS_IsException(get) || JS_IsException(set) ||
            d_function_name(ctx,get,"get ",kLegacy[i].name) < 0 ||
            d_function_name(ctx,set,"set ",kLegacy[i].name) < 0) {
            JS_FreeValue(ctx,get);
            JS_FreeValue(ctx,set);
            installed = -1;
        } else {
            installed = JS_DefinePropertyGetSet(ctx,function_prototype,legacy_name,get,set,JS_PROP_CONFIGURABLE);
        }
        JS_FreeAtom(ctx,legacy_name);
    }
    JS_FreeValue(ctx,function_prototype);
    /* RegExp's legacy statics (RegExp.$1, lastMatch and the rest), which
     * every browser keeps per realm. */
    if (installed < 0 || JS_InstallLegacyRegExpStatics(ctx) < 0) return -1;
    JSValue event = JS_GetPropertyStr(ctx,global,"Event");
    if (JS_IsException(event)) return -1;
    int result = JS_DefinePropertyValueStr(ctx,event,"MOUSEMOVE",JS_NewInt32(ctx,16),JS_PROP_ENUMERABLE);
    JS_FreeValue(ctx,event);
    return result;
}

int d_string_tag(JSContext *ctx, JSValueConst object, const char *name)
{
    JSAtom key = d_string_tag_key(ctx);
    if (key == JS_ATOM_NULL) return -1;
    int result = string_tag(ctx, object, key, name);
    JS_FreeAtom(ctx, key);
    return result;
}
