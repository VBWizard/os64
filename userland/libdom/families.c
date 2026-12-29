#include "internal.h"

/* THE FAMILIES (LIBDOM.md § The families): interfaces a realm names
 * from its install but makes only when a page first touches one of their
 * names. Each name is a host autoinit on the global (libjs patch 0070,
 * JS_DefineAutoInitHostProperty): it costs a property slot and nothing
 * else until something asks for its value, and then the family is made
 * whole, every interface object and prototype of it, and the name is
 * answered with its interface object. A second name finds the family made.
 * The table is generated from Chrome 159's captures (family_tables.inc,
 * tools/gen_family_tables.py), so an interface's parent, constructor
 * length and members are Chrome's, and so is which of them a dedicated
 * worker has. A row can also be a namespace, a plain object of constants
 * (GPUBufferUsage).
 *
 * WebGPU's names are [SecureContext]: a realm that is not one has none of
 * them, and its family is GPUCanvasContext alone, since a canvas there
 * still gives that context, as Chrome's does (row_named_here, row_made).
 *
 * The state, per binding and family:
 *
 * | State    | Entered by                 | What exists                          | A touch of a name             |
 * |----------|----------------------------|--------------------------------------|-------------------------------|
 * | UNMADE   | the install                | the names, as autoinits              | makes the family (MADE), or a |
 * |          |                            |                                      | refusal leaves it UNMADE, the |
 * |          |                            |                                      | name an autoinit, and throws  |
 * | MADE     | the first touch, or        | its interfaces, held by `made`       | its interface object          |
 * |          | d_family_make (an API that |                                      |                               |
 * |          | needs one of its objects)  |                                      |                               |
 * | DETACHED | the realm retired, or the  | as before; drain releases `made`     | undefined, made for good      |
 * |          | binding drained            |                                      |                               |
 *
 * DETACHED is Chrome's: a window removed from its frame, or navigated
 * away from, reads `undefined` for an interface it never touched (a data
 * property, writable and configurable), and keeps one it did touch
 * (tools/gpu_captures/detached_chrome159.txt). Each name answers for
 * itself there, family made or not. After a drain the binding's values are
 * released, so answering anything else would use them.
 *
 * A family's record (DFamily) is in the binding, and the engine points at
 * it from every name not yet touched. That is sound because the binding is
 * freed after the engine (dom.h: drain, then os64_js_destroy, then
 * os64_dom_free), and every such name goes with the engine; the engine
 * never reads the record but to call its init. */

typedef enum {
    D_FAMILY_METHOD, D_FAMILY_GETTER, D_FAMILY_GETSET, D_FAMILY_CONSTANT, D_FAMILY_STATIC_CONSTANT,
    D_FAMILY_STATIC_METHOD, D_FAMILY_STATIC_GETTER,
    /* An event handler attribute, on<type>, of an interface whose objects
     * exist here. */
    D_FAMILY_HANDLER,
    /* The named method, already defined, as Symbol.iterator too: the last
     * of a row's members. */
    D_FAMILY_ITERATOR
} DFamilyMemberKind;
typedef struct {
    const char *name;
    DFamilyMemberKind kind;
    int length;
    double value;          /* a constant's */
    bool workers;          /* a dedicated worker's interface has it too */
} DFamilyMember;
typedef struct {
    const char *name, *parent;   /* parent: a row above, an interface every realm has, or NULL */
    int length;
    bool constructs;
    bool namespace;              /* a plain object of its constants, no interface */
    DFamilyId family;
    bool workers;                /* a dedicated worker's global names it too */
    int first, count;            /* its members in kFamilyMembers */
} DFamilyInterface;
#include "family_tables.inc"

#define FAMILY_ROWS ((int)(sizeof(kFamilyInterfaces) / sizeof(kFamilyInterfaces[0])))

/* The members a family's interfaces answer for, each with its body. An
 * event handler attribute (D_FAMILY_HANDLER) needs none: event.c's serves
 * every type. Any other member is called on an object that cannot exist
 * here (no WebGL context, no GPU device), so its receiver is refused as
 * Chrome refuses a member called on what is not its object. */
#define VALUE_MEMBER(member, kind) ((member) | ((kind) << D_TRUSTED_KIND_SHIFT))
static const struct {
    const char *interface, *member;
    JSCFunctionData *fn;
    int magic;
} kBodies[] = {
    {"WebGLContextEvent", "statusMessage", d_webgl_context_event_member, 0},
    {"TrustedHTML", "toJSON", d_trusted_member, VALUE_MEMBER(D_TRUSTED_M_TO_JSON, D_TRUSTED_HTML)},
    {"TrustedHTML", "toString", d_trusted_member, VALUE_MEMBER(D_TRUSTED_M_TO_STRING, D_TRUSTED_HTML)},
    {"TrustedScript", "toJSON", d_trusted_member, VALUE_MEMBER(D_TRUSTED_M_TO_JSON, D_TRUSTED_SCRIPT)},
    {"TrustedScript", "toString", d_trusted_member, VALUE_MEMBER(D_TRUSTED_M_TO_STRING, D_TRUSTED_SCRIPT)},
    {"TrustedScriptURL", "toJSON", d_trusted_member, VALUE_MEMBER(D_TRUSTED_M_TO_JSON, D_TRUSTED_SCRIPT_URL)},
    {"TrustedScriptURL", "toString", d_trusted_member, VALUE_MEMBER(D_TRUSTED_M_TO_STRING, D_TRUSTED_SCRIPT_URL)},
    {"TrustedTypePolicy", "name", d_trusted_member, D_TRUSTED_M_NAME},
    {"TrustedTypePolicy", "createHTML", d_trusted_member, D_TRUSTED_M_CREATE_HTML},
    {"TrustedTypePolicy", "createScript", d_trusted_member, D_TRUSTED_M_CREATE_SCRIPT},
    {"TrustedTypePolicy", "createScriptURL", d_trusted_member, D_TRUSTED_M_CREATE_SCRIPT_URL},
    {"TrustedTypePolicy", "createParserOptions", d_trusted_member, D_TRUSTED_M_CREATE_PARSER_OPTIONS},
    {"TrustedTypePolicyFactory", "emptyHTML", d_trusted_member, D_TRUSTED_M_EMPTY_HTML},
    {"TrustedTypePolicyFactory", "emptyScript", d_trusted_member, D_TRUSTED_M_EMPTY_SCRIPT},
    {"TrustedTypePolicyFactory", "defaultPolicy", d_trusted_member, D_TRUSTED_M_DEFAULT_POLICY},
    {"TrustedTypePolicyFactory", "createPolicy", d_trusted_member, D_TRUSTED_M_CREATE_POLICY},
    {"TrustedTypePolicyFactory", "getAttributeType", d_trusted_member, D_TRUSTED_M_GET_ATTRIBUTE_TYPE},
    {"TrustedTypePolicyFactory", "getPropertyType", d_trusted_member, D_TRUSTED_M_GET_PROPERTY_TYPE},
    {"TrustedTypePolicyFactory", "getTypeMapping", d_trusted_member, D_TRUSTED_M_GET_TYPE_MAPPING},
    {"TrustedTypePolicyFactory", "isHTML", d_trusted_member, D_TRUSTED_M_IS_HTML},
    {"TrustedTypePolicyFactory", "isScript", d_trusted_member, D_TRUSTED_M_IS_SCRIPT},
    {"TrustedTypePolicyFactory", "isScriptURL", d_trusted_member, D_TRUSTED_M_IS_SCRIPT_URL},
    {"SecurityPolicyViolationEvent", "documentURI", d_spve_member, D_SPVE_DOCUMENT_URI},
    {"SecurityPolicyViolationEvent", "referrer", d_spve_member, D_SPVE_REFERRER},
    {"SecurityPolicyViolationEvent", "blockedURI", d_spve_member, D_SPVE_BLOCKED_URI},
    {"SecurityPolicyViolationEvent", "violatedDirective", d_spve_member, D_SPVE_VIOLATED_DIRECTIVE},
    {"SecurityPolicyViolationEvent", "effectiveDirective", d_spve_member, D_SPVE_EFFECTIVE_DIRECTIVE},
    {"SecurityPolicyViolationEvent", "originalPolicy", d_spve_member, D_SPVE_ORIGINAL_POLICY},
    {"SecurityPolicyViolationEvent", "disposition", d_spve_member, D_SPVE_DISPOSITION},
    {"SecurityPolicyViolationEvent", "sourceFile", d_spve_member, D_SPVE_SOURCE_FILE},
    {"SecurityPolicyViolationEvent", "statusCode", d_spve_member, D_SPVE_STATUS_CODE},
    {"SecurityPolicyViolationEvent", "lineNumber", d_spve_member, D_SPVE_LINE_NUMBER},
    {"SecurityPolicyViolationEvent", "columnNumber", d_spve_member, D_SPVE_COLUMN_NUMBER},
    {"SecurityPolicyViolationEvent", "sample", d_spve_member, D_SPVE_SAMPLE},
    {"GPU", "requestAdapter", d_gpu_member, D_GPU_REQUEST_ADAPTER},
    {"GPU", "getPreferredCanvasFormat", d_gpu_member, D_GPU_FORMAT},
    {"GPU", "wgslLanguageFeatures", d_gpu_member, D_GPU_FEATURES},
    {"WGSLLanguageFeatures", "size", d_gpu_set_member, D_GPU_SET_SIZE},
    {"WGSLLanguageFeatures", "has", d_gpu_set_member, D_GPU_SET_HAS},
    {"WGSLLanguageFeatures", "forEach", d_gpu_set_member, D_GPU_SET_FOR_EACH},
    {"WGSLLanguageFeatures", "keys", d_gpu_set_member, D_GPU_SET_KEYS},
    {"WGSLLanguageFeatures", "values", d_gpu_set_member, D_GPU_SET_VALUES},
    {"WGSLLanguageFeatures", "entries", d_gpu_set_member, D_GPU_SET_ENTRIES},
    {"GPUError", "message", d_gpu_error_member, D_GPU_ERROR_MESSAGE},
    {"GPUPipelineError", "reason", d_gpu_error_member, D_GPU_PIPELINE_REASON},
    {"GPUUncapturedErrorEvent", "error", d_gpu_error_event_member, 0},
    {"GPUCanvasContext", "canvas", d_gpu_context_member, D_GPU_CONTEXT_CANVAS},
    {"GPUCanvasContext", "configure", d_gpu_context_member, D_GPU_CONTEXT_CONFIGURE},
    {"GPUCanvasContext", "unconfigure", d_gpu_context_member, D_GPU_CONTEXT_UNCONFIGURE},
    {"GPUCanvasContext", "getConfiguration", d_gpu_context_member, D_GPU_CONTEXT_CONFIGURATION},
    {"GPUCanvasContext", "getCurrentTexture", d_gpu_context_member, D_GPU_CONTEXT_TEXTURE},
    {"Notification", "permission", d_notification_static, D_NOTE_PERMISSION},
    {"Notification", "maxActions", d_notification_static, D_NOTE_MAX_ACTIONS},
    {"Notification", "requestPermission", d_notification_static, D_NOTE_REQUEST},
    {"Notification", "title", d_notification_member, D_NOTE_TITLE},
    {"Notification", "dir", d_notification_member, D_NOTE_DIR},
    {"Notification", "lang", d_notification_member, D_NOTE_LANG},
    {"Notification", "body", d_notification_member, D_NOTE_BODY},
    {"Notification", "tag", d_notification_member, D_NOTE_TAG},
    {"Notification", "icon", d_notification_member, D_NOTE_ICON},
    {"Notification", "badge", d_notification_member, D_NOTE_BADGE},
    {"Notification", "image", d_notification_member, D_NOTE_IMAGE},
    {"Notification", "vibrate", d_notification_member, D_NOTE_VIBRATE},
    {"Notification", "timestamp", d_notification_member, D_NOTE_TIMESTAMP},
    {"Notification", "renotify", d_notification_member, D_NOTE_RENOTIFY},
    {"Notification", "silent", d_notification_member, D_NOTE_SILENT},
    {"Notification", "requireInteraction", d_notification_member, D_NOTE_INTERACTION},
    {"Notification", "data", d_notification_member, D_NOTE_DATA},
    {"Notification", "actions", d_notification_member, D_NOTE_ACTIONS},
    {"Notification", "close", d_notification_member, D_NOTE_CLOSE},
};

/* The refused members that answer a promise, which WebIDL rejects where
 * another member throws; a member's magic is its row here. */
static const struct {
    const char *interface, *member;
    bool getter;
} kPromised[] = {
    {"GPUAdapter", "requestDevice", false},
    {"GPUBuffer", "mapAsync", false},
    {"GPUDevice", "createComputePipelineAsync", false},
    {"GPUDevice", "createRenderPipelineAsync", false},
    {"GPUDevice", "lost", true},
    {"GPUDevice", "popErrorScope", false},
    {"GPUQueue", "onSubmittedWorkDone", false},
    {"GPUShaderModule", "getCompilationInfo", false},
};

static JSValue refused_promise(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                               JSValue *data)
{
    (void)self; (void)argc; (void)argv;
    if (d_callback(ctx, data, OS64_JS_ABI_ID) == NULL) return JS_EXCEPTION;
    if (kPromised[magic].getter && JS_GetErrorDialect(ctx) == JS_ERROR_DIALECT_V8)
        JS_ThrowTypeError(ctx, "Failed to read the '%s' property from '%s': Illegal invocation",
                          kPromised[magic].member, kPromised[magic].interface);
    else
        d_failed_to(ctx, kPromised[magic].member, kPromised[magic].interface, "Illegal invocation");
    return d_promise_settled(ctx, JS_EXCEPTION);
}

static JSValue refused_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                              JSValue *data)
{
    (void)self; (void)argc; (void)argv; (void)magic;
    if (d_callback(ctx, data, OS64_JS_ABI_ID) == NULL) return JS_EXCEPTION;
    return d_throw_receiver(ctx, "Illegal invocation");
}

static int row_named(const char *name)
{
    for (int row = 0; row < FAMILY_ROWS; row++)
        if (os64_strcmp(kFamilyInterfaces[row].name, name) == 0) return row;
    return -1;
}

/* Whether `dom`'s global names row's interface: a dedicated worker's
 * names only the rows the capture gives a worker, and WebGPU's are a
 * secure context's. */
static bool row_named_here(const os64_dom_t *dom, int row)
{
    return (!d_is_worker(dom) || kFamilyInterfaces[row].workers) &&
           (kFamilyInterfaces[row].family != D_FAMILY_WEBGPU || dom->family_secure);
}

/* Whether `dom`'s family makes the row: what its global names, and the
 * interface of a canvas's 'webgpu' context, which any realm can have. */
static bool row_made(const os64_dom_t *dom, int row)
{
    return row_named_here(dom, row) || os64_strcmp(kFamilyInterfaces[row].name, "GPUCanvasContext") == 0;
}

static JSCFunction *constructor_of(const char *name)
{
    static const struct { const char *name; JSCFunction *construct; } constructors[] = {
        {"WebGLContextEvent", d_webgl_context_event_construct},
        {"SecurityPolicyViolationEvent", d_spve_construct},
        {"GPUValidationError", d_gpu_validation_error},
        {"GPUOutOfMemoryError", d_gpu_memory_error},
        {"GPUInternalError", d_gpu_internal_error},
        {"GPUPipelineError", d_gpu_pipeline_error},
        {"GPUUncapturedErrorEvent", d_gpu_error_event_construct},
        {"Notification", d_notification_construct},
    };
    for (size_t i = 0; i < sizeof(constructors) / sizeof(constructors[0]); i++)
        if (os64_strcmp(constructors[i].name, name) == 0) return constructors[i].construct;
    return NULL;
}

/* The interface of `name` a family inherits from outside every family, held
 * from the install; NULL for a row's name. */
static const DValue *outside_parent(const os64_dom_t *dom, const char *name)
{
    return os64_strcmp(name, "Event") == 0 ? dom->family_event_interface
         : os64_strcmp(name, "EventTarget") == 0 ? dom->family_target_interface
         : os64_strcmp(name, "DOMException") == 0 ? dom->family_exception_interface : NULL;
}

static int member_define(os64_dom_t *dom, JSContext *ctx, const DFamilyInterface *row, JSValueConst prototype,
                         JSValueConst interface, const DFamilyMember *member)
{
    JSCFunctionData *fn = refused_member;
    int magic = 0;
    for (size_t i = 0; i < sizeof(kBodies) / sizeof(kBodies[0]); i++)
        if (os64_strcmp(kBodies[i].interface, row->name) == 0 && os64_strcmp(kBodies[i].member, member->name) == 0) {
            fn = kBodies[i].fn;
            magic = kBodies[i].magic;
        }
    for (size_t i = 0; i < sizeof(kPromised) / sizeof(kPromised[0]); i++)
        if (os64_strcmp(kPromised[i].interface, row->name) == 0 && os64_strcmp(kPromised[i].member, member->name) == 0) {
            fn = refused_promise;
            magic = (int)i;
        }
    switch (member->kind) {
    case D_FAMILY_METHOD:
        return d_method(dom, ctx, prototype, member->name, fn, member->length, magic);
    case D_FAMILY_GETTER:
    case D_FAMILY_GETSET:
        return d_accessor(dom, ctx, prototype, member->name, fn, magic, member->kind == D_FAMILY_GETSET);
    case D_FAMILY_STATIC_METHOD:
        return d_method(dom, ctx, interface, member->name, fn, member->length, magic);
    case D_FAMILY_STATIC_GETTER:
        return d_accessor(dom, ctx, interface, member->name, fn, magic, false);
    case D_FAMILY_HANDLER:
        return d_event_handler_named(dom, ctx, prototype, member->name + 2);
    case D_FAMILY_CONSTANT:
    case D_FAMILY_STATIC_CONSTANT:
        return JS_DefinePropertyValueStr(ctx, member->kind == D_FAMILY_CONSTANT ? prototype : interface, member->name,
                                         JS_NewFloat64(ctx, member->value), JS_PROP_ENUMERABLE) < 0 ? -1 : 0;
    case D_FAMILY_ITERATOR: {
        JSAtom key = JS_ValueToAtom(ctx, dom->iterator_symbol->value);
        JSValue method = key == JS_ATOM_NULL ? JS_EXCEPTION : JS_GetPropertyStr(ctx, prototype, member->name);
        int defined = JS_IsException(method) ? -1
            : JS_DefinePropertyValue(ctx, prototype, key, method, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
        JS_FreeAtom(ctx, key);
        return defined < 0 ? -1 : 0;
    }
    }
    return -1;
}

/* A namespace row: an object over the realm's Object.prototype with its
 * constants and its name's tag. */
static JSValue namespace_make(os64_dom_t *dom, JSContext *ctx, const DFamilyInterface *row, bool entry)
{
    JSValue object = JS_NewObject(ctx);
    bool failed = d_value_failed(ctx, entry, object);
    for (int i = 0; !failed && i < row->count; i++)
        failed = d_step_failed(ctx, entry,
                               member_define(dom, ctx, row, object, object, &kFamilyMembers[row->first + i]));
    failed = failed || d_step_failed(ctx, entry, JS_DefinePropertyValue(ctx, object, dom->family_tag,
                                                                        JS_NewString(ctx, row->name),
                                                                        JS_PROP_CONFIGURABLE));
    if (!failed) return object;
    JS_FreeValue(ctx, object);
    return JS_EXCEPTION;
}

/* A FAMILY IS PUBLISHED WHOLE OR NOT AT ALL. Its make is a sequence of
 * steps into the engine, each judged by d_step_failed against `entry`,
 * whether an exception was pending when the make began. Nothing is
 * retained, counted or answered until every step has passed; on a failure
 * every object made so far is freed (each is held by `made` or by the step
 * that failed) and the exception is left pending for the init to throw.
 *
 * | step                  | engine call                        | fails silently?      | discarded on failure   |
 * |-----------------------|------------------------------------|----------------------|------------------------|
 * | the holder `made`     | JS_NewObjectProto                  | no                   | nothing                |
 * | a prototype           | JS_NewObject / JS_NewObjectProto   | no                   | the parent read for it |
 * | its parent, read back | JS_GetPropertyUint32 on `made`, or | no                   | the prototype          |
 * |                       | the outside interface's            |                      |                        |
 * |                       | `prototype`, which no page can     |                      |                        |
 * |                       | write                              |                      |                        |
 * | a namespace           | JS_NewObject, its constants' and   | no                   | the object             |
 * |                       | its tag's defines, that say        |                      |                        |
 * | its interface object  | d_interface_tagged: the function   | yes: `length` and    | the function, the      |
 * |                       | constructor, then defines that say | `name`, defined      | prototype              |
 * |                       |                                    | unsaid               |                        |
 * | a member              | d_method / d_accessor: the         | yes: `length` and    | interface and          |
 * |                       | function constructor, then defines | `name`, defined      | prototype              |
 * |                       | that say                           | unsaid               |                        |
 * | a constant            | JS_DefinePropertyValueStr          | no                   | interface and          |
 * |                       |                                    |                      | prototype              |
 * | the iterator's name   | JS_ValueToAtom, JS_GetPropertyStr, | no                   | interface and          |
 * |                       | JS_DefinePropertyValue             |                      | prototype              |
 * | the pair into `made`  | JS_DefinePropertyValueUint32       | no                   | the pair, `made` and   |
 * |                       |                                    |                      | all it holds           |
 * | the publish           | d_retain (the binding's quota)     | no                   | `made`, freed by       |
 * |                       |                                    |                      | d_retain               |
 *
 * What a pending exception means, pending at entry against pending after,
 * to the make's steps and to the engine judging the init's answer (libjs
 * patch 0070, its CONTRACT.md § Host autoinits). The two read the same
 * comparison, so they give one answer to one touch:
 *
 * | at entry | after   | a step of the make           | the engine, given a value       |
 * |----------|---------|------------------------------|---------------------------------|
 * | none     | none    | judged by its answer         | keeps it                        |
 * | none     | pending | failed, whatever it answered | refuses it: freed, still asks   |
 * | pending  | pending | judged by its answer; a      | keeps it; the same silent       |
 * |          |         | silent failure cannot be     | failure cannot be told apart    |
 * |          |         | told apart                   |                                 |
 * | pending  | none    | judged by its answer (no     | keeps it                        |
 * |          |         | step here takes an exception)|                                 |
 *
 * A make that fails answers JS_EXCEPTION, which the engine refuses in
 * every row, leaving the name an autoinit to ask again. */

/* One interface of a family: its prototype over its parent's, its
 * interface object over its parent's interface, and its members. The pair
 * goes into `made`, row r's interface object at 2r and its prototype at
 * 2r + 1; a namespace is its object at 2r, with nothing at 2r + 1. 0, or
 * -1 with an exception pending. */
static int interface_make(os64_dom_t *dom, JSContext *ctx, JSValueConst made, int row, bool entry)
{
    const DFamilyInterface *r = &kFamilyInterfaces[row];
    if (r->namespace) {
        JSValue object = namespace_make(dom, ctx, r, entry);
        return JS_IsException(object) ||
               d_step_failed(ctx, entry, JS_DefinePropertyValueUint32(ctx, made, (uint32_t)(2 * row), object, 0))
            ? -1 : 0;
    }
    JSValue prototype, parent_interface = JS_UNDEFINED;
    if (r->parent == NULL) {
        prototype = JS_NewObject(ctx);
    } else {
        const DValue *outside = outside_parent(dom, r->parent);
        int parent = row_named(r->parent);
        JSValue parent_prototype = outside != NULL ? JS_GetPropertyStr(ctx, outside->value, "prototype")
            : JS_GetPropertyUint32(ctx, made, (uint32_t)(2 * parent + 1));
        prototype = d_value_failed(ctx, entry, parent_prototype) ? JS_EXCEPTION
            : JS_NewObjectProto(ctx, parent_prototype);
        JS_FreeValue(ctx, parent_prototype);
        parent_interface = d_value_failed(ctx, entry, prototype) ? JS_EXCEPTION
            : outside != NULL ? JS_DupValue(ctx, outside->value)
            : JS_GetPropertyUint32(ctx, made, (uint32_t)(2 * parent));
    }
    JSValue interface = d_value_failed(ctx, entry, prototype) || d_value_failed(ctx, entry, parent_interface)
        ? JS_EXCEPTION
        : d_interface_tagged(ctx, dom->family_tag, r->name, r->length,
                             r->constructs ? constructor_of(r->name) : NULL, prototype, parent_interface);
    JS_FreeValue(ctx, parent_interface);
    bool failed = d_value_failed(ctx, entry, interface);
    bool worker = d_is_worker(dom);
    for (int i = 0; !failed && i < r->count; i++) {
        const DFamilyMember *member = &kFamilyMembers[r->first + i];
        if (!worker || member->workers)
            failed = d_step_failed(ctx, entry, member_define(dom, ctx, r, prototype, interface, member));
    }
    if (failed) {
        JS_FreeValue(ctx, interface);
        JS_FreeValue(ctx, prototype);
        return -1;
    }
    /* Each define takes its value, whether it succeeds or not. */
    if (d_step_failed(ctx, entry, JS_DefinePropertyValueUint32(ctx, made, (uint32_t)(2 * row), interface, 0))) {
        JS_FreeValue(ctx, prototype);
        return -1;
    }
    return d_step_failed(ctx, entry, JS_DefinePropertyValueUint32(ctx, made, (uint32_t)(2 * row + 1), prototype, 0))
        ? -1 : 0;
}

/* Families made, by every binding of the process: the DOM host counts a
 * listing's or a touch's by the difference. */
uint64_t d_families_made;

/* Makes every interface of `family`, each after its parent, into one object
 * the binding holds, by the steps of the table above. 0, or -1 with an
 * exception pending. */
static int family_make(os64_dom_t *dom, JSContext *ctx, DFamily *family)
{
    bool entry = JS_HasException(ctx);
    /* No prototype, so no read of a row can reach what a page put on one. */
    JSValue made = JS_NewObjectProto(ctx, JS_NULL);
    if (d_value_failed(ctx, entry, made)) {
        JS_FreeValue(ctx, made);
        return -1;
    }
    for (int row = 0; row < FAMILY_ROWS; row++) {
        if (kFamilyInterfaces[row].family == family->id && row_made(dom, row) &&
            interface_make(dom, ctx, made, row, entry) < 0) {
            JS_FreeValue(ctx, made);
            return -1;
        }
    }
    family->made = d_retain(dom, ctx, made);
    if (family->made == NULL) return -1;
    d_families_made++;
    return 0;
}

/* A name's init (JSAutoInitHost): the realm's own interface object, the
 * family made first if it is not. */
static JSValue family_init(JSContext *ctx, JSValueConst obj, JSAtom atom, JSAutoInitHost *host)
{
    (void)obj;
    DFamily *family = (DFamily *)host;
    os64_dom_t *dom = family->dom;
    if (dom->closed || (dom->realm != NULL && os64_js_realm_is_retired(dom->realm))) return JS_UNDEFINED;
    const char *name = JS_AtomToCString(ctx, atom);
    if (name == NULL) return JS_EXCEPTION;
    int row = row_named(name);
    JS_FreeCString(ctx, name);
    if (row < 0 || kFamilyInterfaces[row].family != family->id || !row_named_here(dom, row))
        return JS_ThrowInternalError(ctx, "a family's name is not its own");
    if (family->made == NULL && family_make(dom, ctx, family) < 0) return JS_EXCEPTION;
    return JS_GetPropertyUint32(ctx, family->made->value, (uint32_t)(2 * row));
}

int d_family_make(os64_dom_t *dom, JSContext *ctx, DFamilyId id)
{
    DFamily *family = &dom->families[id];
    return family->made != NULL ? 0 : family_make(dom, ctx, family);
}

JSValue d_family_prototype(os64_dom_t *dom, JSContext *ctx, const char *name)
{
    int row = row_named(name);
    DFamily *family = row >= 0 && row_made(dom, row) ? &dom->families[kFamilyInterfaces[row].family] : NULL;
    if (family == NULL || family->made == NULL)
        return JS_ThrowInternalError(ctx, "%s is not made", name);
    return JS_GetPropertyUint32(ctx, family->made->value, (uint32_t)(2 * row + 1));
}

JSValue d_family_constructed(os64_dom_t *dom, JSContext *ctx, JSValueConst new_target, const char *interface)
{
    JSValue prototype = JS_GetPropertyStr(ctx, new_target, "prototype");
    if (JS_IsException(prototype) || JS_IsObject(prototype)) return prototype;
    JS_FreeValue(ctx, prototype);
    return d_family_prototype(dom, ctx, interface);
}

/* The Modern Web's row: each family's names on the global, and what a
 * family is made from later that a page could change, taken now, before
 * any page has run: the interfaces outside the families that theirs
 * inherit, and Symbol.toStringTag. */
int d_families_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    dom->family_secure = d_secure_context(dom);
    dom->family_tag = d_string_tag_key(ctx);
    if (dom->family_tag == JS_ATOM_NULL) return -1;
    dom->family_event_interface = d_retain(dom, ctx, JS_GetPropertyStr(ctx, global, "Event"));
    if (dom->family_event_interface == NULL) return -1;
    dom->family_target_interface = d_retain(dom, ctx, JS_GetPropertyStr(ctx, global, "EventTarget"));
    if (dom->family_target_interface == NULL) return -1;
    if (dom->family_secure) {
        dom->family_exception_interface = d_retain(dom, ctx, JS_GetPropertyStr(ctx, global, "DOMException"));
        if (dom->family_exception_interface == NULL) return -1;
    }
    for (int id = 0; id < D_FAMILY_COUNT; id++)
        dom->families[id] = (DFamily){.host = {family_init}, .dom = dom, .id = (DFamilyId)id};
    for (int row = 0; row < FAMILY_ROWS; row++) {
        if (!row_named_here(dom, row)) continue;
        JSAtom atom = JS_NewAtom(ctx, kFamilyInterfaces[row].name);
        if (atom == JS_ATOM_NULL) return -1;
        int result = JS_DefineAutoInitHostProperty(ctx, global, atom, &dom->families[kFamilyInterfaces[row].family].host,
                                                   JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
        JS_FreeAtom(ctx, atom);
        if (result < 0) return -1;
    }
    return 0;
}

/* Drain's part: the tag is the engine's, so it goes before the engine
 * does; the retained values go with the rest of the binding's. */
void d_families_drain(os64_dom_t *dom)
{
    if (dom->family_tag != JS_ATOM_NULL) JS_FreeAtomRT(dom->engine, dom->family_tag);
    dom->family_tag = JS_ATOM_NULL;
}
