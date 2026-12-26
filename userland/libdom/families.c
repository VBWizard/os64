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
 * worker has.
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
    D_FAMILY_METHOD, D_FAMILY_GETTER, D_FAMILY_GETSET, D_FAMILY_CONSTANT, D_FAMILY_STATIC_CONSTANT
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
    DFamilyId family;
    bool workers;                /* a dedicated worker's global names it too */
    int first, count;            /* its members in kFamilyMembers */
} DFamilyInterface;
#include "family_tables.inc"

#define FAMILY_ROWS ((int)(sizeof(kFamilyInterfaces) / sizeof(kFamilyInterfaces[0])))

/* The members a family's interfaces answer for, each with its body; any
 * other member is called on an object that cannot exist here (no WebGL
 * context, no GPU device), so its receiver is refused as Chrome refuses
 * a member called on what is not its object. */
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
};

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
 * names only the rows the capture gives a worker. */
static bool row_here(const os64_dom_t *dom, int row)
{
    return !d_is_worker(dom) || kFamilyInterfaces[row].workers;
}

static JSCFunction *constructor_of(const char *name)
{
    if (os64_strcmp(name, "WebGLContextEvent") == 0) return d_webgl_context_event_construct;
    if (os64_strcmp(name, "SecurityPolicyViolationEvent") == 0) return d_spve_construct;
    return NULL;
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
    switch (member->kind) {
    case D_FAMILY_METHOD:
        return d_method(dom, ctx, prototype, member->name, fn, member->length, magic);
    case D_FAMILY_GETTER:
    case D_FAMILY_GETSET:
        return d_accessor(dom, ctx, prototype, member->name, fn, magic, member->kind == D_FAMILY_GETSET);
    case D_FAMILY_CONSTANT:
    case D_FAMILY_STATIC_CONSTANT:
        return JS_DefinePropertyValueStr(ctx, member->kind == D_FAMILY_CONSTANT ? prototype : interface, member->name,
                                         JS_NewFloat64(ctx, member->value), JS_PROP_ENUMERABLE) < 0 ? -1 : 0;
    }
    return -1;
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
 * | its parent, read back | JS_GetPropertyUint32 on `made`     | no                   | the prototype          |
 * | its interface object  | d_interface_tagged: the function   | yes: `length` and    | the function, the      |
 * |                       | constructor, then defines that say | `name`, defined      | prototype              |
 * |                       |                                    | unsaid               |                        |
 * | a member              | d_method / d_accessor: the         | yes: `length` and    | interface and          |
 * |                       | function constructor, then defines | `name`, defined      | prototype              |
 * |                       | that say                           | unsaid               |                        |
 * | a constant            | JS_DefinePropertyValueStr          | no                   | interface and          |
 * |                       |                                    |                      | prototype              |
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
 * 2r + 1. 0, or -1 with an exception pending. */
static int interface_make(os64_dom_t *dom, JSContext *ctx, JSValueConst made, int row, bool entry)
{
    const DFamilyInterface *r = &kFamilyInterfaces[row];
    JSValue prototype, parent_interface = JS_UNDEFINED;
    if (r->parent == NULL) {
        prototype = JS_NewObject(ctx);
    } else if (os64_strcmp(r->parent, "Event") == 0) {
        JSValue parent_prototype = JS_GetClassProto(ctx, dom->event_class);
        prototype = JS_NewObjectProto(ctx, parent_prototype);
        JS_FreeValue(ctx, parent_prototype);
        parent_interface = JS_DupValue(ctx, dom->family_event_interface->value);
    } else {
        int parent = row_named(r->parent);
        JSValue parent_prototype = JS_GetPropertyUint32(ctx, made, (uint32_t)(2 * parent + 1));
        prototype = d_value_failed(ctx, entry, parent_prototype) ? JS_EXCEPTION
            : JS_NewObjectProto(ctx, parent_prototype);
        JS_FreeValue(ctx, parent_prototype);
        parent_interface = d_value_failed(ctx, entry, prototype) ? JS_EXCEPTION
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
        if (kFamilyInterfaces[row].family == family->id && row_here(dom, row) &&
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
    if (row < 0 || kFamilyInterfaces[row].family != family->id || !row_here(dom, row))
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
    DFamily *family = row >= 0 && row_here(dom, row) ? &dom->families[kFamilyInterfaces[row].family] : NULL;
    if (family == NULL || family->made == NULL)
        return JS_ThrowInternalError(ctx, "%s is not made", name);
    return JS_GetPropertyUint32(ctx, family->made->value, (uint32_t)(2 * row + 1));
}

/* The Modern Web's row: each family's names on the global, and what a
 * family is made from later that a page could change, taken now, before
 * any page has run: the realm's Event interface and Symbol.toStringTag. */
int d_families_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    dom->family_tag = d_string_tag_key(ctx);
    if (dom->family_tag == JS_ATOM_NULL) return -1;
    dom->family_event_interface = d_retain(dom, ctx, JS_GetPropertyStr(ctx, global, "Event"));
    if (dom->family_event_interface == NULL) return -1;
    for (int id = 0; id < D_FAMILY_COUNT; id++)
        dom->families[id] = (DFamily){.host = {family_init}, .dom = dom, .id = (DFamilyId)id};
    for (int row = 0; row < FAMILY_ROWS; row++) {
        if (!row_here(dom, row)) continue;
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
