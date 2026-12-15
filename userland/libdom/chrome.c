#include "internal.h"

/* THE CHROME AGENT'S OWN MEMBERS (CHROME_LIKE.md § 4): what a script is
 * shown under Chrome's agent alone, made to match Chrome's: members other
 * browsers lack, and a PDF viewer's plugins, which yonder claims only
 * where it must look like Chrome, having no viewer to show. They are
 * there while the agent the host sets is Chrome's (way_chrome_major) and
 * the Modern Web's window objects row has made Navigator an interface,
 * and absent otherwise. The host sets its agent after the binding is made
 * (os64_dom_set_user_agent), so they are put in place then, and taken
 * away when an agent that is not Chrome's is set. */

enum { CH_DEVICE_MEMORY, CH_DO_NOT_TRACK, CH_NAVIGATOR };
static const char *const kNavigator[CH_NAVIGATOR] = {"deviceMemory", "doNotTrack"};

/* Device Memory's approximation as Chrome makes it: the machine's memory in
 * whole MiB to the nearer power of two, the lower when it is halfway, in
 * GiB, held between the bounds Chrome keeps on a desktop, 2 and 32. A
 * machine whose memory is not known is told the least. */
static int32_t device_memory(uint64_t bytes)
{
    uint64_t mib = bytes >> 20;
    if (mib == 0) return 2;
    uint64_t lower = 1;
    while (lower <= mib / 2) lower <<= 1;
    uint64_t upper = lower << 1;
    uint64_t nearer = mib - lower <= upper - mib ? lower : upper;
    if (nearer < 2 * 1024) return 2;
    if (nearer > 32 * 1024) return 32;
    return (int32_t)(nearer / 1024);
}

static JSValue chrome_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                             JSValue *data)
{
    (void)argc;
    (void)argv;
    os64_dom_t *dom = d_member_callback(ctx, self, &magic, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    if (!JS_IsObject(self) || JS_VALUE_GET_PTR(self) != JS_VALUE_GET_PTR(dom->navigator->value))
        return JS_ThrowTypeError(ctx, "Navigator member requires navigator");
    switch (magic) {
    case CH_DEVICE_MEMORY: return JS_NewInt32(ctx, device_memory(dom->options.memory));
    /* Do Not Track: null while the person has not asked sites not to
     * track them, which nothing here can ask. */
    default: return JS_NULL;
    }
}

/* HTML'S PDF VIEWER PLUGINS (§ 8.9.1.6), which a browser that shows PDFs
 * lists in navigator.plugins and navigator.mimeTypes, as Chrome lists them
 * (CHROME_LIKE.md § 5, CL.3): five plugins of one description and file
 * name, each with the same two MIME types of its own, and mimeTypes the
 * first plugin's two. A plugin's MIME type answers enabledPlugin with that
 * plugin. The lists are platform objects with indexed and named
 * properties, kept here as data properties of the lists: an entry at its
 * index is enumerable, one by its name is not
 * ([LegacyUnenumerableNamedProperties]), neither is writable, both are
 * configurable. The objects are made the first time they are shown and
 * kept for the binding's life. */
static const char *const kPdfPlugins[D_PDF_PLUGINS] = {
    "PDF Viewer", "Chrome PDF Viewer", "Chromium PDF Viewer", "Microsoft Edge PDF Viewer", "WebKit built-in PDF"};
static const char *const kPdfTypes[D_PDF_TYPES] = {"application/pdf", "text/pdf"};
#define PDF_DESCRIPTION "Portable Document Format"

static JSClassID plugin_slot, mime_type_slot;
/* Each object's opaque is its mark: which plugin, or which plugin's which
 * MIME type. */
static const char kPluginMarks[D_PDF_PLUGINS];
static const char kTypeMarks[D_PDF_PLUGINS][D_PDF_TYPES];

enum { P_NAME, P_DESCRIPTION, P_FILENAME, P_LENGTH, P_ITEM, P_NAMED_ITEM,
       M_TYPE, M_DESCRIPTION, M_SUFFIXES, M_ENABLED_PLUGIN };

static JSValue pdf_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                          JSValue *data)
{
    os64_dom_t *dom = d_member_callback(ctx, self, &magic, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    if (magic >= M_TYPE) {
        const char *mark = JS_GetOpaque(self, os64_js_class_id(&mime_type_slot));
        if (mark == NULL) return JS_ThrowTypeError(ctx, "Expected a MimeType");
        size_t at = (size_t)(mark - &kTypeMarks[0][0]);
        switch (magic) {
        case M_TYPE: return JS_NewString(ctx, kPdfTypes[at % D_PDF_TYPES]);
        case M_DESCRIPTION: return JS_NewString(ctx, PDF_DESCRIPTION);
        case M_SUFFIXES: return JS_NewString(ctx, "pdf");
        default: {
            DValue *plugin = dom->pdf_plugins[at / D_PDF_TYPES];
            return plugin != NULL ? JS_DupValue(ctx, plugin->value) : JS_NULL;
        }
        }
    }
    const char *mark = JS_GetOpaque(self, os64_js_class_id(&plugin_slot));
    if (mark == NULL) return JS_ThrowTypeError(ctx, "Expected a Plugin");
    size_t plugin = (size_t)(mark - kPluginMarks);
    switch (magic) {
    case P_NAME: return JS_NewString(ctx, kPdfPlugins[plugin]);
    case P_DESCRIPTION: return JS_NewString(ctx, PDF_DESCRIPTION);
    case P_FILENAME: return JS_NewString(ctx, "internal-pdf-viewer");
    case P_LENGTH: return JS_NewInt32(ctx, D_PDF_TYPES);
    }
    if (argc < 1) return JS_ThrowTypeError(ctx, "Missing argument");
    DValue *found = NULL;
    if (magic == P_ITEM) {
        uint32_t index;
        if (JS_ToUint32(ctx, &index, argv[0]) < 0) return JS_EXCEPTION;
        if (index < D_PDF_TYPES) found = dom->pdf_types[plugin][index];
    } else {
        const char *name = JS_ToCString(ctx, argv[0]);
        if (name == NULL) return JS_EXCEPTION;
        for (int t = 0; t < D_PDF_TYPES; t++)
            if (os64_streq(name, kPdfTypes[t])) found = dom->pdf_types[plugin][t];
        JS_FreeCString(ctx, name);
    }
    return found != NULL ? JS_DupValue(ctx, found->value) : JS_NULL;
}

int d_pdf_interfaces_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    static const JSClassDef plugin_class = {.class_name = "Plugin"}, mime_type_class = {.class_name = "MimeType"};
    static const char *const kPluginAttributes[] = {"name", "description", "filename", "length"};
    static const char *const kTypeAttributes[] = {"type", "description", "suffixes", "enabledPlugin"};
    JSValue plugin, mime_type;
    if (d_interface_class(dom, ctx, global, os64_js_class_id(&plugin_slot), &plugin_class, &plugin) < 0 ||
        d_interface_class(dom, ctx, global, os64_js_class_id(&mime_type_slot), &mime_type_class, &mime_type) < 0)
        return -1;
    for (int i = 0; i < 4; i++)
        if (d_accessor(dom, ctx, plugin, kPluginAttributes[i], pdf_member, P_NAME + i, false) < 0 ||
            d_accessor(dom, ctx, mime_type, kTypeAttributes[i], pdf_member, M_TYPE + i, false) < 0)
            return -1;
    if (d_method(dom, ctx, plugin, "item", pdf_member, 1, P_ITEM) < 0 ||
        d_method(dom, ctx, plugin, "namedItem", pdf_member, 1, P_NAMED_ITEM) < 0 ||
        d_iterable(ctx, plugin, false) < 0)
        return -1;
    return d_idl_members(ctx, plugin) < 0 || d_idl_members(ctx, mime_type) < 0 ? -1 : 0;
}

static int entry(JSContext *ctx, JSValueConst list, uint32_t index, const char *name, JSValueConst value)
{
    if (JS_DefinePropertyValueUint32(ctx, list, index, JS_DupValue(ctx, value),
                                     JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE) < 0)
        return -1;
    return JS_DefinePropertyValueStr(ctx, list, name, JS_DupValue(ctx, value), JS_PROP_CONFIGURABLE);
}

static void entry_gone(JSContext *ctx, JSValueConst list, uint32_t index, const char *name)
{
    JSAtom atoms[2] = {JS_NewAtomUInt32(ctx, index), JS_NewAtom(ctx, name)};
    for (int i = 0; i < 2; i++) {
        if (atoms[i] == JS_ATOM_NULL) continue;
        JS_DeleteProperty(ctx, list, atoms[i], 0);
        JS_FreeAtom(ctx, atoms[i]);
    }
}

/* The plugins and their MIME types, each made once: a slot a failed
 * attempt left empty is made by the next. */
static int pdf_make(os64_dom_t *dom, JSContext *ctx)
{
    int plugin_id = (int)os64_js_class_id(&plugin_slot), type_id = (int)os64_js_class_id(&mime_type_slot);
    for (int p = 0; p < D_PDF_PLUGINS; p++) {
        if (dom->pdf_plugins[p] == NULL) {
            JSValue plugin = JS_NewObjectClass(ctx, plugin_id);
            dom->pdf_plugins[p] = d_retain(dom, ctx, plugin);
            if (dom->pdf_plugins[p] == NULL) return -1;
            JS_SetOpaque(plugin, (void *)&kPluginMarks[p]);
        }
        for (int t = 0; t < D_PDF_TYPES; t++) {
            if (dom->pdf_types[p][t] != NULL) continue;
            JSValue type = JS_NewObjectClass(ctx, type_id);
            dom->pdf_types[p][t] = d_retain(dom, ctx, type);
            if (dom->pdf_types[p][t] == NULL) return -1;
            JS_SetOpaque(type, (void *)&kTypeMarks[p][t]);
            if (entry(ctx, dom->pdf_plugins[p]->value, (uint32_t)t, kPdfTypes[t], type) < 0) return -1;
        }
    }
    return 0;
}

static int pdf_show(os64_dom_t *dom, JSContext *ctx)
{
    if (pdf_make(dom, ctx) < 0) return -1;
    for (int p = 0; p < D_PDF_PLUGINS; p++)
        if (entry(ctx, dom->plugins->value, (uint32_t)p, kPdfPlugins[p], dom->pdf_plugins[p]->value) < 0)
            return -1;
    for (int t = 0; t < D_PDF_TYPES; t++)
        if (entry(ctx, dom->mime_types->value, (uint32_t)t, kPdfTypes[t], dom->pdf_types[0][t]->value) < 0)
            return -1;
    dom->pdf_shown = true;
    return 0;
}

uint32_t d_pdf_list_length(const os64_dom_t *dom, bool plugins)
{
    return !dom->pdf_shown ? 0 : plugins ? D_PDF_PLUGINS : D_PDF_TYPES;
}

JSValue d_pdf_list_item(os64_dom_t *dom, JSContext *ctx, bool plugins, uint32_t index)
{
    if (index >= d_pdf_list_length(dom, plugins)) return JS_NULL;
    return JS_DupValue(ctx, (plugins ? dom->pdf_plugins[index] : dom->pdf_types[0][index])->value);
}

JSValue d_pdf_list_named(os64_dom_t *dom, JSContext *ctx, bool plugins, const char *name)
{
    uint32_t n = d_pdf_list_length(dom, plugins);
    for (uint32_t i = 0; i < n; i++)
        if (os64_streq(name, plugins ? kPdfPlugins[i] : kPdfTypes[i])) return d_pdf_list_item(dom, ctx, plugins, i);
    return JS_NULL;
}

static void take_away(os64_dom_t *dom, JSContext *ctx, JSValueConst prototype)
{
    for (int i = 0; i < CH_NAVIGATOR; i++) {
        JSAtom atom = JS_NewAtom(ctx, kNavigator[i]);
        if (atom == JS_ATOM_NULL) continue;
        JS_DeleteProperty(ctx, prototype, atom, 0);
        JS_FreeAtom(ctx, atom);
    }
    dom->pdf_shown = false;
    for (int p = 0; p < D_PDF_PLUGINS; p++) entry_gone(ctx, dom->plugins->value, (uint32_t)p, kPdfPlugins[p]);
    for (int t = 0; t < D_PDF_TYPES; t++) entry_gone(ctx, dom->mime_types->value, (uint32_t)t, kPdfTypes[t]);
}

static int put_in_place(os64_dom_t *dom, JSContext *ctx, JSValueConst prototype)
{
    for (int i = 0; i < CH_NAVIGATOR; i++)
        if (d_accessor(dom, ctx, prototype, kNavigator[i], chrome_member, i, false) < 0) return -1;
    return d_idl_members(ctx, prototype) < 0 ? -1 : pdf_show(dom, ctx);
}

void d_chrome_agent(os64_dom_t *dom)
{
    unsigned major = 0;
    if (dom->user_agent != NULL && d_provider_enter(dom)) {
        major = way_chrome_major(dom->user_agent(dom->user_agent_opaque));
        d_provider_leave(dom);
    }
    bool was = dom->chrome_major != 0;
    dom->chrome_major = major;
    if ((major != 0) == was || dom->plugins == NULL) return;
    os64_js_outcome_t outcome;
    JSContext *ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &outcome);
    if (ctx == NULL) return;
    JSValue prototype = JS_GetPrototype(ctx, dom->navigator->value);
    if (JS_IsException(prototype)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return;
    }
    /* A binding that cannot make them (its memory spent) has none of
     * them, rather than some. */
    if (major == 0 || put_in_place(dom, ctx, prototype) < 0) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        take_away(dom, ctx, prototype);
    }
    JS_FreeValue(ctx, prototype);
}
