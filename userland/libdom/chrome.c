#include "internal.h"
#include "os64/fmt.h"

/* THE CHROME AGENT'S OWN MEMBERS (CHROME_LIKE.md § 4): what a script is
 * shown under Chrome's agent alone, made to match Chrome's: the objects
 * and members other browsers lack, a PDF viewer's plugins, which yonder
 * claims only where it must look like Chrome, having no viewer to show,
 * and how a native function prints. They are there while the binding's
 * agent (dom->agent) is Chrome's (way_chrome_major) and the Modern Web's
 * window objects row has made Navigator an interface (a dedicated
 * worker's, its scope row WorkerNavigator), and absent otherwise; the ones
 * Chrome gives a secure context alone are there in one alone
 * (d_secure_context). The host sets its agent after the binding is made
 * and again whenever it changes (d_agent_changed), and each time they are
 * put in place, taken away, or taken away and put back for another major,
 * so chrome_major always names the major whose members are installed. A
 * member a page kept hold of answers only while they are (chrome_shown). */

enum { CH_DEVICE_MEMORY, CH_DO_NOT_TRACK, CH_USER_AGENT_DATA, CH_NAVIGATOR };
static const char *const kNavigator[CH_NAVIGATOR] = {"deviceMemory", "doNotTrack", "userAgentData"};
/* The ones Chrome gives a secure context alone ([SecureContext] in Device
 * Memory and in User-Agent Client Hints): a page or a worker that is none
 * has neither. */
static const bool kNavigatorSecure[CH_NAVIGATOR] = {true, false, true};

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

/* THE BINDING'S OWN WORDS UNDER THE CHROME AGENT (CHROME_LIKE.md § 5,
 * CL.11): Blink's for a member's refused receiver and for an interface
 * with no constructor, keyed on the realm's error dialect, which follows
 * the agent. */
JSValue d_throw_receiver(JSContext *ctx, const char *own)
{
    return JS_ThrowTypeError(ctx, "%s", JS_GetErrorDialect(ctx) == JS_ERROR_DIALECT_V8 ? "Illegal invocation" : own);
}

JSValue d_throw_illegal_constructor(JSContext *ctx, const char *name)
{
    if (JS_GetErrorDialect(ctx) != JS_ERROR_DIALECT_V8) return JS_ThrowTypeError(ctx, "Illegal constructor");
    return JS_ThrowTypeError(ctx, "Failed to construct '%s': Illegal constructor", name);
}

/* Whether Chrome's members are installed: a member of theirs a page kept
 * hold of refuses as Blink refuses a member called on what is not its
 * object, since under another agent there is none. */
static bool chrome_shown(const os64_dom_t *dom, JSContext *ctx)
{
    if (dom->chrome_major != 0) return true;
    JS_ThrowTypeError(ctx, "Illegal invocation");
    return false;
}

/* What a definition answered, as putting Chrome's members in place takes
 * it. Where a property cannot be replaced the engine refuses a definition
 * and throws nothing, and a page can bring that about under another
 * agent, by defining one of their names for itself or freezing an object
 * they go on. The install fails by a refusal as by a throw, or the page
 * would be left with some of them. 0, or -1 with an exception pending. */
static int defined(JSContext *ctx, int answer)
{
    if (answer > 0) return 0;
    if (answer == 0) JS_ThrowTypeError(ctx, "Cannot redefine property");
    return -1;
}

static JSValue chrome_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                             JSValue *data)
{
    (void)argc;
    (void)argv;
    os64_dom_t *dom = d_member_callback(ctx, self, &magic, data, OS64_JS_ABI_ID);
    /* The navigator it is called on answers, from its own window, while
     * that window has Chrome's members. */
    if (dom != NULL) dom = d_receiver_binding(dom, ctx, self, D_RECEIVER_NAVIGATOR);
    if (dom == NULL || !chrome_shown(dom, ctx)) return JS_EXCEPTION;
    switch (magic) {
    case CH_DEVICE_MEMORY: return JS_NewInt32(ctx, device_memory(dom->options.memory));
    case CH_USER_AGENT_DATA: return JS_DupValue(ctx, dom->ua_data->value);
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

/* Each object's opaque is the entry its binding holds it by (pdf_make),
 * which names that binding. A member answers for the object it is called
 * on, from that object's own binding: the member may be another window's,
 * borrowed from its interface, and the plugin or MIME type it answers
 * with must be the receiver's window's. An entry is freed with its
 * binding, after the engine is gone, so no script meets a stale one. */
static JSClassID plugin_slot, mime_type_slot;

enum { P_NAME, P_DESCRIPTION, P_FILENAME, P_LENGTH, P_ITEM, P_NAMED_ITEM,
       M_TYPE, M_DESCRIPTION, M_SUFFIXES, M_ENABLED_PLUGIN };

static JSValue pdf_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                          JSValue *data)
{
    if (d_member_callback(ctx, self, &magic, data, OS64_JS_ABI_ID) == NULL) return JS_EXCEPTION;
    bool of_type = magic >= M_TYPE;
    const DValue *held = JS_GetOpaque(self, os64_js_class_id(of_type ? &mime_type_slot : &plugin_slot));
    if (held == NULL) return JS_ThrowTypeError(ctx, of_type ? "Expected a MimeType" : "Expected a Plugin");
    const os64_dom_t *owner = held->dom;
    size_t plugin = 0, type = 0;
    for (size_t p = 0; p < D_PDF_PLUGINS; p++) {
        if (owner->pdf_plugins[p] == held) plugin = p;
        for (size_t t = 0; t < D_PDF_TYPES; t++)
            if (owner->pdf_types[p][t] == held) {
                plugin = p;
                type = t;
            }
    }
    switch (magic) {
    case M_TYPE: return JS_NewString(ctx, kPdfTypes[type]);
    case M_DESCRIPTION: return JS_NewString(ctx, PDF_DESCRIPTION);
    case M_SUFFIXES: return JS_NewString(ctx, "pdf");
    case M_ENABLED_PLUGIN: return JS_DupValue(ctx, owner->pdf_plugins[plugin]->value);
    case P_NAME: return JS_NewString(ctx, kPdfPlugins[plugin]);
    case P_DESCRIPTION: return JS_NewString(ctx, PDF_DESCRIPTION);
    case P_FILENAME: return JS_NewString(ctx, "internal-pdf-viewer");
    case P_LENGTH: return JS_NewInt32(ctx, D_PDF_TYPES);
    }
    if (argc < 1) return JS_ThrowTypeError(ctx, "Missing argument");
    const DValue *found = NULL;
    if (magic == P_ITEM) {
        uint32_t index;
        if (JS_ToUint32(ctx, &index, argv[0]) < 0) return JS_EXCEPTION;
        if (index < D_PDF_TYPES) found = owner->pdf_types[plugin][index];
    } else {
        const char *name = JS_ToCString(ctx, argv[0]);
        if (name == NULL) return JS_EXCEPTION;
        for (int t = 0; t < D_PDF_TYPES; t++)
            if (os64_streq(name, kPdfTypes[t])) found = owner->pdf_types[plugin][t];
        JS_FreeCString(ctx, name);
    }
    return found != NULL ? JS_DupValue(ctx, found->value) : JS_NULL;
}

static int pdf_interfaces_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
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
    if (defined(ctx, JS_DefinePropertyValueUint32(ctx, list, index, JS_DupValue(ctx, value),
                                                  JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE)) < 0)
        return -1;
    return defined(ctx, JS_DefinePropertyValueStr(ctx, list, name, JS_DupValue(ctx, value), JS_PROP_CONFIGURABLE));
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
 * attempt left empty is made by the next, and each type is hung on its
 * plugin every time, so one a failed attempt left unhung is too. */
static int pdf_make(os64_dom_t *dom, JSContext *ctx)
{
    int plugin_id = (int)os64_js_class_id(&plugin_slot), type_id = (int)os64_js_class_id(&mime_type_slot);
    for (int p = 0; p < D_PDF_PLUGINS; p++) {
        if (dom->pdf_plugins[p] == NULL) {
            JSValue plugin = JS_NewObjectClass(ctx, plugin_id);
            dom->pdf_plugins[p] = d_retain(dom, ctx, plugin);
            if (dom->pdf_plugins[p] == NULL) return -1;
            JS_SetOpaque(plugin, dom->pdf_plugins[p]);
        }
        for (int t = 0; t < D_PDF_TYPES; t++) {
            if (dom->pdf_types[p][t] == NULL) {
                JSValue type = JS_NewObjectClass(ctx, type_id);
                dom->pdf_types[p][t] = d_retain(dom, ctx, type);
                if (dom->pdf_types[p][t] == NULL) return -1;
                JS_SetOpaque(type, dom->pdf_types[p][t]);
            }
            if (entry(ctx, dom->pdf_plugins[p]->value, (uint32_t)t, kPdfTypes[t], dom->pdf_types[p][t]->value) < 0)
                return -1;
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

/* WINDOW.CHROME (CHROME_LIKE.md § 5, CL.4): the object Chrome gives every
 * page, a plain object on the global with three members.
 *
 * loadTimes() and csi() are Chrome's old page-timing calls: unnamed
 * functions that can be constructed and so carry a prototype, each call
 * answering a new object of the navigation's timing, read from what
 * performance reads:
 * loadTimes() in seconds since the epoch, csi() in milliseconds, each time
 * cut to the whole millisecond and a milestone not yet reached 0. A paint
 * is not recorded here (performance has no paint entries), so the first
 * paint reads 0. A navigation that was no reload or traversal is Chrome's
 * "Other", as one from a typed address is: the host's timing does not
 * tell a link from an address. What they say of the connection is
 * nextHopProtocol's answer (d_next_hop_protocol), negotiated by ALPN where
 * the page came over TLS.
 *
 * app is what Chrome's extension system gives a page that is no installed
 * app: isInstalled false, getIsInstalled() false, getDetails() null,
 * runningState() "cannot_run", installState(callback) "not_installed" to
 * the callback in a task of its own, the window its `this`, called as a
 * timeout the page had set is (d_timer_page), and the two enumerations.
 * Its methods are named, of length 0 and no constructors; a call with
 * arguments their signature does not take is refused as Chrome refuses
 * it. */
enum { W_LOAD_TIMES, W_CSI, A_GET_DETAILS, A_GET_IS_INSTALLED, A_INSTALL_STATE, A_RUNNING_STATE };
static const char *const kAppMethods[] = {"getDetails", "getIsInstalled", "installState", "runningState"};
static const char *const kAppSignatures[] = {"", "", "function callback", ""};

/* A data property as V8 makes one: writable, enumerable, configurable.
 * `value` is taken, an exception included; 0, or -1 with an exception
 * pending. */
static int put(JSContext *ctx, JSValueConst object, const char *name, JSValue value)
{
    if (JS_IsException(value)) return -1;
    return defined(ctx, JS_DefinePropertyValueStr(ctx, object, name, value, JS_PROP_C_W_E));
}

static bool page_is(const os64_dom_t *dom, const char *scheme)
{
    size_t length = os64_strlen(scheme);
    return dom->url != NULL && os64_strlen(dom->url) >= length && os64_memcmp(dom->url, scheme, length) == 0;
}

static JSValue load_times(os64_dom_t *dom, JSContext *ctx, bool csi)
{
    double origin, at[OS64_DOM_TIMING_COUNT], now;
    os64_dom_navigation_type_t type;
    d_performance_milestones(dom, &origin, at, &now, &type);
    int64_t start = (int64_t)origin;
    /* A milestone as Chrome's timings cut it: whole milliseconds since the
     * epoch, 0 for one not reached. */
#define EPOCH_MS(i) (at[i] >= 0 ? (double)(int64_t)(origin + at[i]) : 0.0)
    /* Defined one at a time, in the order Chrome's object lists them,
     * stopping at the first that fails. */
    JSValue object = JS_NewObject(ctx);
    if (JS_IsException(object)) return object;
    if (csi) {
        int transition = type == OS64_DOM_NAVIGATE_RELOADED ? 16 : type == OS64_DOM_NAVIGATE_TRAVERSED ? 6 : 15;
        if (put(ctx, object, "startE", JS_NewFloat64(ctx, (double)start)) < 0 ||
            put(ctx, object, "onloadT", JS_NewFloat64(ctx, EPOCH_MS(OS64_DOM_TIMING_DOM_CONTENT_LOADED_END))) < 0 ||
            put(ctx, object, "pageT", JS_NewFloat64(ctx, now)) < 0 ||
            put(ctx, object, "tran", JS_NewInt32(ctx, transition)) < 0)
            goto failed;
        return object;
    }
    const char *protocol = d_next_hop_protocol(dom), *named = *protocol != '\0' ? protocol : "unknown";
    bool tls = page_is(dom, "https:");
    const char *navigation = type == OS64_DOM_NAVIGATE_RELOADED ? "Reload"
                             : type == OS64_DOM_NAVIGATE_TRAVERSED ? "BackForward" : "Other";
    if (put(ctx, object, "requestTime", JS_NewFloat64(ctx, (double)start / 1000)) < 0 ||
        put(ctx, object, "startLoadTime", JS_NewFloat64(ctx, (double)start / 1000)) < 0 ||
        put(ctx, object, "commitLoadTime", JS_NewFloat64(ctx, EPOCH_MS(OS64_DOM_TIMING_RESPONSE_START) / 1000)) < 0 ||
        put(ctx, object, "finishDocumentLoadTime",
            JS_NewFloat64(ctx, EPOCH_MS(OS64_DOM_TIMING_DOM_CONTENT_LOADED_END) / 1000)) < 0 ||
        put(ctx, object, "finishLoadTime", JS_NewFloat64(ctx, EPOCH_MS(OS64_DOM_TIMING_LOAD_END) / 1000)) < 0 ||
        put(ctx, object, "firstPaintTime", JS_NewFloat64(ctx, 0)) < 0 ||
        put(ctx, object, "firstPaintAfterLoadTime", JS_NewFloat64(ctx, 0)) < 0 ||
        put(ctx, object, "navigationType", JS_NewString(ctx, navigation)) < 0 ||
        put(ctx, object, "wasFetchedViaSpdy", JS_FALSE) < 0 ||
        put(ctx, object, "wasNpnNegotiated", JS_NewBool(ctx, tls)) < 0 ||
        put(ctx, object, "npnNegotiatedProtocol", JS_NewString(ctx, tls ? named : "unknown")) < 0 ||
        put(ctx, object, "wasAlternateProtocolAvailable", JS_FALSE) < 0 ||
        put(ctx, object, "connectionInfo", JS_NewString(ctx, named)) < 0)
        goto failed;
    return object;
failed:
    JS_FreeValue(ctx, object);
    return JS_EXCEPTION;
}
#undef EPOCH_MS

static JSValue chrome_call(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                           JSValue *data)
{
    os64_dom_t *dom = d_member_callback(ctx, self, &magic, data, OS64_JS_ABI_ID);
    if (dom == NULL || !chrome_shown(dom, ctx)) return JS_EXCEPTION;
    if (magic == W_LOAD_TIMES || magic == W_CSI) return load_times(dom, ctx, magic == W_CSI);
    int method = magic - A_GET_DETAILS;
    bool callback = magic == A_INSTALL_STATE;
    if (argc > (callback ? 1 : 0) || (callback && (argc < 1 || !JS_IsFunction(ctx, argv[0]))))
        return JS_ThrowTypeError(ctx, "Error in invocation of app.%s(%s): No matching signature.",
                                 kAppMethods[method], kAppSignatures[method]);
    switch (magic) {
    case A_GET_DETAILS: return JS_NULL;
    case A_GET_IS_INSTALLED: return JS_FALSE;
    case A_RUNNING_STATE: return JS_NewString(ctx, "cannot_run");
    }
    JSValue state = JS_NewString(ctx, "not_installed");
    // A retired window's callback is never called.
    d_owner_t queued = {D_OWNER_THROWN};
    if (!JS_IsException(state)) queued = d_timer_page(dom, ctx, argv[0], state);
    JS_FreeValue(ctx, state);
    return queued.is == D_OWNER_THROWN ? JS_EXCEPTION : JS_UNDEFINED;
}

/* A function of window.chrome's: loadTimes and csi unnamed, with a
 * prototype; app's named and no constructor. */
static JSValue chrome_function(os64_dom_t *dom, JSContext *ctx, int magic, const char *name)
{
    JSValue function = JS_NewCFunctionDataOwnRealm(ctx, chrome_call, 0, magic, 1, &dom->anchor->value);
    if (JS_IsException(function)) return function;
    if (name != NULL) {
        if (d_function_name(ctx, function, "", name) < 0) goto failed;
        return function;
    }
    JSValue prototype = JS_NewObject(ctx);
    if (JS_IsException(prototype)) goto failed;
    JS_SetConstructorBit(ctx, function, 1);
    if (JS_DefinePropertyValueStr(ctx, prototype, "constructor", JS_DupValue(ctx, function),
                                  JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, prototype);
        goto failed;
    }
    /* Taken by the definition, which frees it if it fails. */
    if (JS_DefinePropertyValueStr(ctx, function, "prototype", prototype, JS_PROP_WRITABLE) < 0) goto failed;
    return function;
failed:
    JS_FreeValue(ctx, function);
    return JS_EXCEPTION;
}

static JSValue enumeration(JSContext *ctx, const char *const *keys, const char *const *values)
{
    JSValue object = JS_NewObject(ctx);
    for (int i = 0; i < 3 && !JS_IsException(object); i++)
        if (put(ctx, object, keys[i], JS_NewString(ctx, values[i])) < 0) {
            JS_FreeValue(ctx, object);
            return JS_EXCEPTION;
        }
    return object;
}

static JSValue chrome_object(os64_dom_t *dom, JSContext *ctx)
{
    static const char *const kInstallKeys[] = {"DISABLED", "INSTALLED", "NOT_INSTALLED"};
    static const char *const kInstallValues[] = {"disabled", "installed", "not_installed"};
    static const char *const kRunningKeys[] = {"CANNOT_RUN", "READY_TO_RUN", "RUNNING"};
    static const char *const kRunningValues[] = {"cannot_run", "ready_to_run", "running"};
    JSValue chrome = JS_NewObject(ctx), app = JS_NewObject(ctx);
    if (JS_IsException(chrome) || JS_IsException(app) ||
        put(ctx, chrome, "loadTimes", chrome_function(dom, ctx, W_LOAD_TIMES, NULL)) < 0 ||
        put(ctx, chrome, "csi", chrome_function(dom, ctx, W_CSI, NULL)) < 0 ||
        put(ctx, app, "isInstalled", JS_FALSE) < 0)
        goto failed;
    for (int i = 0; i < 4; i++)
        if (put(ctx, app, kAppMethods[i], chrome_function(dom, ctx, A_GET_DETAILS + i, kAppMethods[i])) < 0) goto failed;
    if (put(ctx, app, "InstallState", enumeration(ctx, kInstallKeys, kInstallValues)) < 0 ||
        put(ctx, app, "RunningState", enumeration(ctx, kRunningKeys, kRunningValues)) < 0)
        goto failed;
    if (put(ctx, chrome, "app", app) < 0) {
        JS_FreeValue(ctx, chrome);
        return JS_EXCEPTION;
    }
    return chrome;
failed:
    JS_FreeValue(ctx, app);
    JS_FreeValue(ctx, chrome);
    return JS_EXCEPTION;
}

/* NAVIGATOR.USERAGENTDATA (User-Agent Client Hints; CHROME_LIKE.md § 5,
 * CL.5): Chrome's NavigatorUAData, a [SecureContext] member of Navigator,
 * so a page that is no secure context has the interface and not the
 * member, as in Chrome. Its brands are Chromium's list for the agent's
 * major version (way_chrome_brands), the list the Chrome preset's
 * sec-ch-ua sends; `brands` is one frozen list while the agent's major
 * stays the same, while toJSON() and getHighEntropyValues() make theirs
 * anew each call. What it says of the platform is what Chrome 158 on
 * Windows says, the one Chrome yonder presents: not mobile, "Windows",
 * and the high-entropy values the reference capture gives for an x64
 * Windows desktop not under WOW64, with the browser's own full version.
 * getHighEntropyValues() answers in a task of its own, the requested hints
 * beside the three it always gives, keyed in a dictionary's order (by
 * name); a hints argument that is no sequence of strings rejects. */
static JSClassID ua_data_slot;
enum { U_BRANDS, U_MOBILE, U_PLATFORM, U_HIGH_ENTROPY, U_TO_JSON };

/* The full version of each Chrome release whose build the reference
 * capture names; another major version reads "<major>.0.0.0". */
static const struct { unsigned major; const char *build; } kChromeBuilds[] = {{158, "8127.108"}};

/* The hints getHighEntropyValues() knows, in the order a dictionary's
 * members are converted: by name. brands, mobile and platform are always
 * given. */
enum { H_ARCHITECTURE, H_BITNESS, H_BRANDS, H_FORM_FACTORS, H_FULL_VERSION_LIST, H_MOBILE, H_MODEL, H_PLATFORM,
       H_PLATFORM_VERSION, H_UA_FULL_VERSION, H_WOW64, H_COUNT };
static const char *const kHints[H_COUNT] = {"architecture", "bitness", "brands", "formFactors", "fullVersionList",
                                            "mobile", "model", "platform", "platformVersion", "uaFullVersion",
                                            "wow64"};

static void full_version(unsigned major, char *out, size_t cap)
{
    for (size_t i = 0; i < sizeof(kChromeBuilds) / sizeof(kChromeBuilds[0]); i++)
        if (kChromeBuilds[i].major == major) {
            os64_snprintf(out, cap, "%u.0.%s", major, kChromeBuilds[i].build);
            return;
        }
    os64_snprintf(out, cap, "%u.0.0.0", major);
}

/* The brands as NavigatorUABrandVersion dictionaries, new objects in a new
 * array, frozen when `frozen`: their major versions, or with `full` the
 * full version list's, Chrome's two brands at the browser's full version
 * and the made-up one at "<version>.0.0.0". */
static JSValue brand_list(JSContext *ctx, unsigned major, bool full, bool frozen)
{
    way_brand_t brands[WAY_CHROME_BRANDS];
    way_chrome_brands(major, brands);
    JSValue entries[WAY_CHROME_BRANDS];
    size_t made = 0;
    JSValue list = JS_EXCEPTION;
    for (; made < WAY_CHROME_BRANDS; made++) {
        char version[32];
        bool chrome = os64_streq(brands[made].brand, "Chromium") || os64_streq(brands[made].brand, "Google Chrome");
        if (full && chrome) full_version(major, version, sizeof(version));
        else os64_snprintf(version, sizeof(version), full ? "%u.0.0.0" : "%u", brands[made].version);
        entries[made] = JS_NewObject(ctx);
        if (JS_IsException(entries[made]) || put(ctx, entries[made], "brand", JS_NewString(ctx, brands[made].brand)) < 0 ||
            put(ctx, entries[made], "version", JS_NewString(ctx, version)) < 0) {
            made++;
            goto done;
        }
    }
    if (frozen) list = d_frozen_array(ctx, entries, made);
    else {
        list = JS_NewArray(ctx);
        for (size_t i = 0; i < made && !JS_IsException(list); i++)
            if (JS_DefinePropertyValueUint32(ctx, list, (uint32_t)i, JS_DupValue(ctx, entries[i]), JS_PROP_C_W_E) < 0) {
                JS_FreeValue(ctx, list);
                list = JS_EXCEPTION;
            }
    }
done:
    for (size_t i = 0; i < made; i++) JS_FreeValue(ctx, entries[i]);
    return list;
}

/* One hint's value, a new reference. */
static JSValue hint_value(os64_dom_t *dom, JSContext *ctx, int hint)
{
    char version[32];
    switch (hint) {
    case H_ARCHITECTURE: return JS_NewString(ctx, "x86");
    case H_BITNESS: return JS_NewString(ctx, "64");
    case H_BRANDS: return brand_list(ctx, dom->chrome_major, false, false);
    case H_FORM_FACTORS: {
        JSValue list = JS_NewArray(ctx);
        if (!JS_IsException(list) &&
            JS_DefinePropertyValueUint32(ctx, list, 0, JS_NewString(ctx, "Desktop"), JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, list);
            return JS_EXCEPTION;
        }
        return list;
    }
    case H_FULL_VERSION_LIST: return brand_list(ctx, dom->chrome_major, true, false);
    case H_MOBILE: return JS_FALSE;
    case H_MODEL: return JS_NewString(ctx, "");
    case H_PLATFORM: return JS_NewString(ctx, "Windows");
    case H_PLATFORM_VERSION: return JS_NewString(ctx, "10.0.0");
    case H_UA_FULL_VERSION:
        full_version(dom->chrome_major, version, sizeof(version));
        return JS_NewString(ctx, version);
    default: return JS_FALSE;
    }
}

/* The UADataValues dictionary for the hints marked in `wanted`, or toJSON's
 * three. */
static JSValue ua_values(os64_dom_t *dom, JSContext *ctx, const bool wanted[H_COUNT])
{
    JSValue values = JS_NewObject(ctx);
    for (int h = 0; h < H_COUNT && !JS_IsException(values); h++)
        if (wanted[h] && put(ctx, values, kHints[h], hint_value(dom, ctx, h)) < 0) {
            JS_FreeValue(ctx, values);
            return JS_EXCEPTION;
        }
    return values;
}

static JSValue ua_resolve(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic, JSValue *data)
{
    (void)self; (void)argc; (void)argv; (void)magic;
    return JS_Call(ctx, data[0], JS_UNDEFINED, 1, (JSValueConst *)&data[1]);
}

/* The hints asked for: `hints` converted as sequence<DOMString> and each
 * known name marked. -1 with an exception pending. */
static int hints_read(os64_dom_t *dom, JSContext *ctx, int argc, JSValueConst *argv, bool wanted[H_COUNT])
{
    if (argc < 1) {
        JS_ThrowTypeError(ctx, "getHighEntropyValues needs its hints");
        return -1;
    }
    JSValue *items;
    size_t count;
    if (d_sequence(dom, ctx, argv[0], D_SEQUENCE_MAX, &items, &count) < 0) return -1;
    int result = 0;
    for (size_t i = 0; i < count && result == 0; i++) {
        const char *name = JS_ToCString(ctx, items[i]);
        if (name == NULL) {
            result = -1;
            break;
        }
        for (int h = 0; h < H_COUNT; h++)
            if (os64_streq(name, kHints[h])) wanted[h] = true;
        JS_FreeCString(ctx, name);
    }
    d_sequence_free(ctx, items, count);
    return result;
}

/* getHighEntropyValues called through `dom`'s function on `owner`'s
 * object: the values, the promise and the task that settles it are the
 * object's window's (a departed one's promise is never settled); hints
 * that do not convert are refused before the steps, the function's
 * (d_object_realm says why). */
static JSValue high_entropy_values(os64_dom_t *dom, os64_dom_t *owner, JSContext *ctx, int argc, JSValueConst *argv)
{
    JSContext *made = d_receiver_realm(owner, ctx);
    bool wanted[H_COUNT] = {0};
    wanted[H_BRANDS] = wanted[H_MOBILE] = wanted[H_PLATFORM] = true;
    if (hints_read(dom, ctx, argc, argv, wanted) < 0) return d_promise_settled(ctx, JS_EXCEPTION);
    JSValue resolving[2];
    JSValue promise = JS_NewPromiseCapability(made, resolving);
    if (JS_IsException(promise)) return promise;
    if (!d_delivery_active(owner)) {
        /* A departed window's answer has no task to come in: its promise
         * is handed back and never settles, as Chrome 159's does (frames-f3
         * kit chrome_f36b_e.txt, `G getHighEntropyValues`). */
        JS_FreeValue(ctx, resolving[0]);
        JS_FreeValue(ctx, resolving[1]);
        return promise;
    }
    JSValue data[2] = {resolving[0], ua_values(owner, made, wanted)};
    JSValue answer = JS_IsException(data[1]) ? JS_EXCEPTION : JS_NewCFunctionData(made, ua_resolve, 0, 0, 2, data);
    JS_FreeValue(ctx, resolving[0]);
    JS_FreeValue(ctx, resolving[1]);
    JS_FreeValue(ctx, data[1]);
    if (JS_IsException(answer)) {
        JS_FreeValue(ctx, promise);
        return JS_EXCEPTION;
    }
    // A window departed while its values were made never settles, as above.
    uint32_t timer;
    if (d_timer_add(owner, made, answer, 0, &timer).is == D_OWNER_THROWN) {
        JS_FreeValue(ctx, promise);
        return JS_EXCEPTION;
    }
    return promise;
}

static JSValue ua_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic, JSValue *data)
{
    os64_dom_t *dom = d_member_callback(ctx, self, &magic, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    /* The object's opaque is the binding whose navigator's it is
     * (ua_show). A member answers for the object it is called on, from
     * that binding: the member may be another window's, borrowed from its
     * interface, and each window's brands are a list of its own. */
    os64_dom_t *owner = JS_GetOpaque(self, os64_js_class_id(&ua_data_slot));
    if (owner == NULL || !chrome_shown(owner, ctx)) {
        if (owner == NULL) JS_ThrowTypeError(ctx, "Expected a NavigatorUAData");
        return magic == U_HIGH_ENTROPY ? d_promise_settled(ctx, JS_EXCEPTION) : JS_EXCEPTION;
    }
    bool wanted[H_COUNT] = {0};
    switch (magic) {
    case U_BRANDS: return JS_DupValue(ctx, owner->ua_brands->value);
    case U_MOBILE: return JS_FALSE;
    case U_PLATFORM: return JS_NewString(ctx, "Windows");
    case U_HIGH_ENTROPY: return high_entropy_values(dom, owner, ctx, argc, argv);
    default:
        wanted[H_BRANDS] = wanted[H_MOBILE] = wanted[H_PLATFORM] = true;
        return ua_values(owner, ctx, wanted);
    }
}

/* The frozen brands for Chrome `major`: made the first time they are
 * shown, and made again when they were made for another major. */
static int ua_brands_for(os64_dom_t *dom, JSContext *ctx, unsigned major)
{
    if (dom->ua_brands != NULL && dom->ua_brands_major == major) return 0;
    JSValue list = brand_list(ctx, major, false, true);
    if (JS_IsException(list)) return -1;
    if (dom->ua_brands == NULL) {
        if ((dom->ua_brands = d_retain(dom, ctx, list)) == NULL) return -1;
    } else {
        JSValue old = dom->ua_brands->value;
        dom->ua_brands->value = list;
        JS_FreeValue(ctx, old);
    }
    dom->ua_brands_major = major;
    return 0;
}

/* NavigatorUAData's interface and the navigator's one instance, made the
 * first time they are shown; the interface object is put on the global
 * each time. The two are kept together or not at all, the instance being
 * made over the prototype its interface answers with: an attempt that
 * fails keeps neither, and the next makes both again. */
static int ua_show(os64_dom_t *dom, JSContext *ctx, JSValueConst global, unsigned major)
{
    static const JSClassDef ua_class = {.class_name = "NavigatorUAData"};
    if (ua_brands_for(dom, ctx, major) < 0) return -1;
    if (dom->ua_interface == NULL) {
        static const char *const kAttributes[] = {"brands", "mobile", "platform"};
        JSValue prototype;
        JSValue made = d_interface_made(dom, ctx, os64_js_class_id(&ua_data_slot), &ua_class, &prototype);
        bool whole = !JS_IsException(made);
        for (int i = 0; i < 3 && whole; i++)
            whole = d_accessor(dom, ctx, prototype, kAttributes[i], ua_member, U_BRANDS + i, false) >= 0;
        whole = whole && d_method(dom, ctx, prototype, "getHighEntropyValues", ua_member, 1, U_HIGH_ENTROPY) >= 0 &&
                d_method(dom, ctx, prototype, "toJSON", ua_member, 0, U_TO_JSON) >= 0 &&
                d_idl_members(ctx, prototype) >= 0;
        DValue *data = whole ? d_retain(dom, ctx, JS_NewObjectClass(ctx, (int)os64_js_class_id(&ua_data_slot))) : NULL;
        if (data == NULL) {
            JS_FreeValue(ctx, made);
            return -1;
        }
        JS_SetOpaque(data->value, dom);
        DValue *interface = d_retain(dom, ctx, made);
        if (interface == NULL) return -1;
        dom->ua_data = data;
        dom->ua_interface = interface;
    }
    return defined(ctx, JS_DefinePropertyValueStr(ctx, global, "NavigatorUAData",
                                                  JS_DupValue(ctx, dom->ua_interface->value),
                                                  JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE));
}

/* FUNCTION.PROTOTYPE.TOSTRING AS V8 PRINTS (CHROME_LIKE.md § 5, CL.7): a
 * native function on one line, "function push() { [native code] }", where
 * the engine prints three; a bound function and a proxy as "function () {
 * [native code] }", with no name; anything else, a script's function above
 * all, exactly as the engine prints it. The engine's own toString does the
 * printing and this one changes only the native form's ending, so a
 * script's source text is never touched: no source the engine accepts
 * ends as that form does. It is put over the realm's
 * Function.prototype.toString and is native itself: named toString, of
 * length 0, writable and configurable as the engine's is. It holds the
 * engine's (data[1]) and prints as it does while Chrome's members are not
 * installed, and once the binding is closed: it is an ECMAScript built-in,
 * which answers whatever state the binding is in, so it never asks the
 * binding's door (d_context) and of the binding reads only what it holds.
 * The engine's toString it calls reads the printed function's `name` as
 * the page left it, through a getter if the page put one there. A bound
 * function and a proxy are told by their classes, since the engine's
 * class numbers are its own (learn_function_classes). */
static const char kEngineNative[] = "() {\n    [native code]\n}";
static const char kChromeNative[] = "() { [native code] }";

static int learn_function_classes(os64_dom_t *dom, JSContext *ctx);

static JSValue to_string(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic, JSValue *data)
{
    (void)argc;
    (void)argv;
    (void)magic;
    JSClassID anchor;
    os64_dom_t *dom = JS_GetAnyOpaque(data[0], &anchor);
    if (d_closed(dom) || dom->chrome_major == 0) return JS_Call(ctx, data[1], self, 0, NULL);
    if (!JS_IsFunction(ctx, self))
        return JS_ThrowTypeError(ctx, "Function.prototype.toString requires that 'this' be a Function");
    if (learn_function_classes(dom, ctx) < 0) return JS_EXCEPTION;
    JSClassID id = JS_GetClassID(self);
    if (id == dom->bound_class || id == dom->proxy_class) return JS_NewString(ctx, "function () { [native code] }");
    JSValue text = JS_Call(ctx, data[1], self, 0, NULL);
    if (JS_IsException(text)) return text;
    size_t length;
    const char *printed = JS_ToCStringLen(ctx, &length, text);
    if (printed == NULL) {
        JS_FreeValue(ctx, text);
        return JS_EXCEPTION;
    }
    size_t tail = sizeof(kEngineNative) - 1;
    if (length < tail || os64_memcmp(printed + length - tail, kEngineNative, tail) != 0) {
        JS_FreeCString(ctx, printed);
        return text;
    }
    size_t head = length - tail;
    JS_FreeValue(ctx, text);
    char *line = js_malloc(ctx, head + sizeof(kChromeNative));
    if (line != NULL) {
        os64_memcpy(line, printed, head);
        os64_memcpy(line + head, kChromeNative, sizeof(kChromeNative));
        text = JS_NewStringLen(ctx, line, head + sizeof(kChromeNative) - 1);
        js_free(ctx, line);
    } else text = JS_EXCEPTION;
    JS_FreeCString(ctx, printed);
    return text;
}

/* Whether Function.prototype's own toString is, as a data property, the
 * function `held` holds. Read without a getter, so no page's code runs
 * while the agent changes. */
static bool to_string_is(os64_dom_t *dom, JSContext *ctx, const DValue *held)
{
    JSAtom atom = JS_NewAtom(ctx, "toString");
    if (atom == JS_ATOM_NULL) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return false;
    }
    JSPropertyDescriptor desc;
    int found = JS_GetOwnProperty(ctx, &desc, dom->fn_prototype->value, atom);
    JS_FreeAtom(ctx, atom);
    if (found < 0) JS_FreeValue(ctx, JS_GetException(ctx));
    if (found <= 0) return false;
    bool is = (desc.flags & JS_PROP_GETSET) == 0 && d_same_object(desc.value, held);
    JS_FreeValue(ctx, desc.value);
    JS_FreeValue(ctx, desc.getter);
    JS_FreeValue(ctx, desc.setter);
    return is;
}

/* Chrome's toString over the engine's, made the first time. One a page
 * put there in the engine's place is left. */
static int to_string_show(os64_dom_t *dom, JSContext *ctx)
{
    if (!to_string_is(dom, ctx, dom->to_string_engine)) return 0;
    JSValueConst prototype = dom->fn_prototype->value;
    if (dom->to_string_chrome != NULL)
        return defined(ctx, JS_DefinePropertyValueStr(ctx, prototype, "toString",
                                                      JS_DupValue(ctx, dom->to_string_chrome->value),
                                                      JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE));
    if (defined(ctx, d_language_method_held(dom, ctx, prototype, "toString", to_string, 0, 0,
                                            dom->to_string_engine->value)) < 0)
        return -1;
    return (dom->to_string_chrome = d_retain(dom, ctx, JS_GetPropertyStr(ctx, prototype, "toString"))) == NULL ? -1 : 0;
}

/* The engine's toString back, unless the page has put another of its own
 * over Chrome's. */
static void to_string_gone(os64_dom_t *dom, JSContext *ctx)
{
    if (dom->to_string_chrome == NULL || !to_string_is(dom, ctx, dom->to_string_chrome)) return;
    if (JS_DefinePropertyValueStr(ctx, dom->fn_prototype->value, "toString",
                                  JS_DupValue(ctx, dom->to_string_engine->value),
                                  JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0)
        JS_FreeValue(ctx, JS_GetException(ctx));
}

/* Window Management's screen.isExtended, [SecureContext] in Chrome:
 * false, since os64 shows its desktop on one display. */
static JSValue extended_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                               JSValue *data)
{
    (void)argc;
    (void)argv;
    os64_dom_t *dom = d_member_callback(ctx, self, &magic, data, OS64_JS_ABI_ID);
    /* The screen it is called on answers, as a navigator does
     * (chrome_member). */
    if (dom != NULL) dom = d_receiver_binding(dom, ctx, self, D_RECEIVER_SCREEN);
    if (dom == NULL || !chrome_shown(dom, ctx)) return JS_EXCEPTION;
    return JS_FALSE;
}

/* Screen.prototype gains isExtended (`show`) or loses it; a binding with
 * no Screen has nothing to change. */
static int screen_extended(os64_dom_t *dom, JSContext *ctx, bool show)
{
    if (dom->screen == NULL) return 0;
    JSValue prototype = JS_GetPrototype(ctx, dom->screen->value);
    if (JS_IsException(prototype)) return -1;
    int done = 0;
    if (show) {
        done = defined(ctx, d_accessor(dom, ctx, prototype, "isExtended", extended_member, 0, false));
    } else {
        JSAtom atom = JS_NewAtom(ctx, "isExtended");
        if (atom != JS_ATOM_NULL) {
            JS_DeleteProperty(ctx, prototype, atom, 0);
            JS_FreeAtom(ctx, atom);
        }
    }
    JS_FreeValue(ctx, prototype);
    return done;
}

/* Every one of Chrome's members away, whichever of them are there, the
 * engine's error dialect its default first. */
static void take_away(os64_dom_t *dom, JSContext *ctx, JSValueConst prototype)
{
    (void)JS_SetErrorDialect(ctx, JS_ERROR_DIALECT_DEFAULT);
    for (int i = 0; i < CH_NAVIGATOR; i++) {
        JSAtom atom = JS_NewAtom(ctx, kNavigator[i]);
        if (atom == JS_ATOM_NULL) continue;
        JS_DeleteProperty(ctx, prototype, atom, 0);
        JS_FreeAtom(ctx, atom);
    }
    dom->pdf_shown = false;
    for (int p = 0; dom->plugins != NULL && p < D_PDF_PLUGINS; p++)
        entry_gone(ctx, dom->plugins->value, (uint32_t)p, kPdfPlugins[p]);
    for (int t = 0; dom->mime_types != NULL && t < D_PDF_TYPES; t++)
        entry_gone(ctx, dom->mime_types->value, (uint32_t)t, kPdfTypes[t]);
    JSValue global = d_binding_global(dom, ctx);
    /* A worker's global was never given `chrome`: one there is the page's. */
    static const char *const kGlobals[] = {"NavigatorUAData", "chrome"};
    for (int i = 0; i < (d_is_worker(dom) ? 1 : 2); i++) {
        JSAtom atom = JS_NewAtom(ctx, kGlobals[i]);
        if (atom == JS_ATOM_NULL) continue;
        JS_DeleteProperty(ctx, global, atom, 0);
        JS_FreeAtom(ctx, atom);
    }
    JS_FreeValue(ctx, global);
    to_string_gone(dom, ctx);
    (void)screen_extended(dom, ctx, false);
}

/* All of Chrome `major`'s members in place, the engine's error dialect
 * V8's last (CHROME_LIKE.md § 4); -1, with an exception pending, when one
 * could not be. Each member on a prototype a page can reach is made as
 * WebIDL has an attribute, named and placed, by the call that defines it,
 * so what a page keeps on that prototype is not touched. A dedicated
 * worker is given what Chrome's has (the kit's capture, WORKERS.md § W1,
 * as built): NavigatorUAData, WorkerNavigator's deviceMemory and
 * userAgentData, the native functions' form and V8's words; no
 * doNotTrack, no PDF viewer, no screen and no `chrome`. */
static int put_in_place(os64_dom_t *dom, JSContext *ctx, JSValueConst prototype, unsigned major)
{
    bool worker = d_is_worker(dom);
    JSValue global = d_binding_global(dom, ctx);
    int placed = ua_show(dom, ctx, global, major);
    for (int i = 0; i < CH_NAVIGATOR && placed == 0; i++)
        if ((!kNavigatorSecure[i] || d_secure_context(dom)) && !(worker && i == CH_DO_NOT_TRACK))
            placed = defined(ctx, d_accessor(dom, ctx, prototype, kNavigator[i], chrome_member, i, false));
    if (placed == 0 && !worker) placed = pdf_show(dom, ctx);
    if (placed == 0 && !worker && d_secure_context(dom)) placed = screen_extended(dom, ctx, true);
    if (placed == 0 && !worker) placed = put(ctx, global, "chrome", chrome_object(dom, ctx));
    if (placed == 0) placed = to_string_show(dom, ctx);
    if (placed == 0) placed = JS_SetErrorDialect(ctx, JS_ERROR_DIALECT_V8);
    JS_FreeValue(ctx, global);
    return placed;
}

/* The binding's members brought to its agent (d_agent_changed). A change
 * is the agent's major against the one installed, so one Chrome to
 * another is a change: the old major's members go before the new one's
 * come. chrome_major is written only once the members match it. */
void d_chrome_agent(os64_dom_t *dom)
{
    unsigned major = way_chrome_major(dom->agent);
    /* Before the install has taken the engine's functions (a binding
     * without the Modern Web's objects never does) there is nothing to
     * bring. */
    if (major == dom->chrome_major || dom->fn_proxy == NULL) return;
    os64_js_outcome_t outcome;
    JSContext *ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &outcome);
    if (ctx == NULL) return;
    JSValue prototype = JS_GetPrototype(ctx, dom->navigator->value);
    if (JS_IsException(prototype)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return;
    }
    if (dom->chrome_major != 0) {
        take_away(dom, ctx, prototype);
        dom->chrome_major = 0;
    }
    /* A binding that cannot put them all in place (its memory spent, or
     * a definition refused: one of their names held by a property of the
     * page's that cannot be replaced, or an object they go on frozen) has
     * none of them, rather than some. */
    if (major != 0) {
        if (put_in_place(dom, ctx, prototype, major) == 0) dom->chrome_major = major;
        else {
            JS_FreeValue(ctx, JS_GetException(ctx));
            take_away(dom, ctx, prototype);
        }
    }
    JS_FreeValue(ctx, prototype);
}

/* A function no page can reach, for learning the classes of a bound
 * function and a proxy from: bind reads its target's name and length,
 * which on this one are its own, so no page's code runs while they are
 * learned. */
static JSValue class_probe(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)ctx; (void)self; (void)argc; (void)argv;
    return JS_UNDEFINED;
}

/* The classes of a bound function and a proxy, from one of each made with
 * the bind and Proxy taken at the install. Learned at Chrome's toString's
 * first call, inside the call's task, and not at the install: an engine
 * call outside a task whose allocation the engine refused would be the
 * runtime's failure, where a refused binding creation must leave it
 * usable (learn_classes in clone.c holds the same rule). -1 with an
 * exception pending. */
static int learn_function_classes(os64_dom_t *dom, JSContext *ctx)
{
    if (dom->fn_classes) return 0;
    JSValue probe = JS_NewCFunction(ctx, class_probe, "", 0);
    JSValue handler = JS_NewObject(ctx);
    JSValue bound = JS_EXCEPTION, proxy = JS_EXCEPTION;
    if (!JS_IsException(probe) && !JS_IsException(handler)) {
        bound = JS_Call(ctx, dom->fn_bind->value, probe, 0, NULL);
        JSValueConst args[2] = {probe, handler};
        if (!JS_IsException(bound)) proxy = JS_CallConstructor(ctx, dom->fn_proxy->value, 2, args);
    }
    int learned = JS_IsException(bound) || JS_IsException(proxy) ? -1 : 0;
    if (learned == 0) {
        dom->bound_class = JS_GetClassID(bound);
        dom->proxy_class = JS_GetClassID(proxy);
        dom->fn_classes = true;
    }
    JS_FreeValue(ctx, bound);
    JS_FreeValue(ctx, proxy);
    JS_FreeValue(ctx, handler);
    JS_FreeValue(ctx, probe);
    return learned;
}

/* What the Modern Web's window objects row installs for the Chrome agent,
 * whatever the agent: HTML's Plugin and MimeType interfaces, every
 * agent's; and Function.prototype, its toString and bind, and Proxy, taken
 * here, before any page runs, so Chrome's toString finds the engine's own
 * whatever a page has put in their places by the time the agent is set. */
int d_chrome_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    if (pdf_interfaces_install(dom, ctx, global) < 0) return -1;
    return d_chrome_worker_install(dom, ctx, global);
}

/* What a dedicated worker's global is given for the Chrome agent: the
 * engine's functions alone, a worker having no PDF viewer. */
int d_chrome_worker_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    JSValue function = JS_GetPropertyStr(ctx, global, "Function");
    if (JS_IsException(function)) return -1;
    dom->fn_prototype = d_retain(dom, ctx, JS_GetPropertyStr(ctx, function, "prototype"));
    JS_FreeValue(ctx, function);
    if (dom->fn_prototype == NULL ||
        (dom->to_string_engine = d_intrinsic(dom, ctx, dom->fn_prototype->value, "toString")) == NULL ||
        (dom->fn_bind = d_intrinsic(dom, ctx, dom->fn_prototype->value, "bind")) == NULL ||
        (dom->fn_proxy = d_intrinsic(dom, ctx, global, "Proxy")) == NULL)
        return -1;
    return 0;
}
