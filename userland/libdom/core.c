#include "internal.h"
#include "os64/lock.h"
#include "binding_authority.h"
#include "os64/proc.h"
#include "os64/fmt.h"
#include "os64/js_failure.h"
#include "dom/retention.h"

/* Allocation ownership survives cross-document operations. The packed word
 * stores the charged size and census kind; the owner releases that charge. */
typedef struct { size_t word; os64_dom_t *owner; } DBlock;
#define D_BLOCK_KIND_SHIFT 56
#define D_BLOCK_SIZE_MASK (((size_t)1 << D_BLOCK_KIND_SHIFT) - 1)
_Static_assert(OS64_DOM_MEM_KINDS <= 256, "a block's kind is its header's top byte");
static JSClassID cluster_slot, anchor_slot, node_slot, collection_slot, style_slot, token_slot, map_slot;

static const char *const kMemKindNames[OS64_DOM_MEM_KINDS] = {
    [OS64_DOM_MEM_OTHER] = "other", [OS64_DOM_MEM_WRAPPER] = "wrapper", [OS64_DOM_MEM_RETAINED] = "retained",
    [OS64_DOM_MEM_EXTRA] = "extra",
    [OS64_DOM_MEM_LISTENER] = "listener", [OS64_DOM_MEM_ATTR] = "attr", [OS64_DOM_MEM_COLLECTION] = "collection",
    [OS64_DOM_MEM_MUTATION] = "mutation", [OS64_DOM_MEM_INTERSECTION] = "intersection",
    [OS64_DOM_MEM_RESIZE] = "resize", [OS64_DOM_MEM_CUSTOM] = "custom", [OS64_DOM_MEM_RANGE] = "range",
    [OS64_DOM_MEM_TIMER] = "timer", [OS64_DOM_MEM_URL] = "url", [OS64_DOM_MEM_TEXT] = "text",
    [OS64_DOM_MEM_AUDIO_SAMPLES] = "audio samples", [OS64_DOM_MEM_NAMES] = "names",
};

// `caller` is who a region the heap takes for the block is booked to
// (os64/mem.h, the `_from` doors): the libdom code that asked, which the
// two doors below read as their own return address.
static void *alloc_from(os64_dom_t *dom, size_t size, os64_dom_mem_kind_t kind, const void *caller)
{
    if ((unsigned)kind >= OS64_DOM_MEM_KINDS) kind = OS64_DOM_MEM_OTHER;
    if (size > D_BLOCK_SIZE_MASK - sizeof(DBlock)) return NULL;
    size_t total = sizeof(DBlock) + size;
    if (total > dom->options.max_bytes - dom->bytes ||
        (dom->cluster && total > dom->cluster->limits.dom_bytes - dom->cluster->bytes)) return NULL;
    DBlock *block = os64_malloc_from(total, caller);
    if (block == NULL) return NULL;
    block->word = total | (size_t)kind << D_BLOCK_KIND_SHIFT;
    block->owner = dom;
    if (dom->cluster) dom->cluster->bytes += total;
    dom->bytes += total;
    os64_dom_mem_t *m = &dom->memory[kind];
    m->bytes += total;
    m->blocks++;
    m->made++;
    os64_memset(block + 1, 0, size);
    return block + 1;
}

void *__attribute__((noinline)) d_alloc_kind(os64_dom_t *dom, size_t size, os64_dom_mem_kind_t kind)
{
    return alloc_from(dom, size, kind, __builtin_return_address(0));
}

void *d_alloc_kind_from(os64_dom_t *dom, size_t size, os64_dom_mem_kind_t kind, const void *caller)
{
    return alloc_from(dom, size, kind, caller);
}

void *__attribute__((noinline)) d_alloc(os64_dom_t *dom, size_t size)
{
    return alloc_from(dom, size, OS64_DOM_MEM_OTHER, __builtin_return_address(0));
}

void d_free(os64_dom_t *dom, void *ptr)
{
    if (ptr == NULL) return;
    DBlock *block = (DBlock *)ptr - 1;
    dom = block->owner;
    size_t total = block->word & D_BLOCK_SIZE_MASK;
    if (dom->cluster) dom->cluster->bytes -= total;
    os64_dom_mem_t *m = &dom->memory[block->word >> D_BLOCK_KIND_SHIFT];
    dom->bytes -= total;
    m->bytes -= total;
    m->blocks--;
    os64_free(block);
}

const char *os64_dom_mem_kind_name(os64_dom_mem_kind_t kind)
{
    return (unsigned)kind < OS64_DOM_MEM_KINDS ? kMemKindNames[kind] : "?";
}

os64_dom_mem_t os64_dom_memory(const os64_dom_t *dom, os64_dom_mem_kind_t kind)
{
    os64_dom_mem_t none = {0};
    return dom != NULL && (unsigned)kind < OS64_DOM_MEM_KINDS ? dom->memory[kind] : none;
}

size_t os64_dom_canvas_bytes(const os64_dom_t *dom) { return dom != NULL ? dom->canvas_bytes : 0; }

int d_dictionary(JSContext *ctx, int argc, JSValueConst *argv, int at)
{
    if (argc <= at || JS_IsUndefined(argv[at]) || JS_IsNull(argv[at])) return 0;
    if (!JS_IsObject(argv[at])) {
        JS_ThrowTypeError(ctx, "A dictionary argument must be an object");
        return -1;
    }
    return 1;
}

/* ONE DOMEXCEPTION FOR THE BINDING. A refusal by a WebIDL error name is a
 * TypeError or a RangeError thrown as the engine's own; any other name is a
 * DOMException with that name and its legacy code (exception.c), once the
 * DOMException row has installed it; with the modern switch off there is
 * no DOMException to make, and it is an Error carrying the name. The
 * binding is reached through its anchor without d_context, which itself
 * throws through here. */
JSValue d_error(JSContext *ctx, const char *name, const char *message)
{
    if (os64_streq(name, "TypeError")) return JS_ThrowTypeError(ctx, "%s", message);
    if (os64_streq(name, "RangeError")) return JS_ThrowRangeError(ctx, "%s", message);
    JSClassID id = os64_js_class_id(&anchor_slot);
    JSValue anchor = JS_GetClassProto(ctx, id);
    os64_dom_t *dom = JS_GetOpaque(anchor, id);
    JS_FreeValue(ctx, anchor);
    if (dom != NULL && !dom->closed && dom->exception_prototype != NULL)
        return d_dom_exception(dom, ctx, name, message);
    JSValue error = JS_NewError(ctx);
    if (JS_IsException(error)) return error;
    JSValue text = JS_NewString(ctx, name);
    if (JS_IsException(text)) { JS_FreeValue(ctx, error); return JS_EXCEPTION; }
    if (JS_DefinePropertyValueStr(ctx, error, "name", text, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, error);
        return JS_EXCEPTION;
    }
    text = JS_NewString(ctx, message);
    if (JS_IsException(text)) { JS_FreeValue(ctx, error); return JS_EXCEPTION; }
    if (JS_DefinePropertyValueStr(ctx, error, "message", text, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, error);
        return JS_EXCEPTION;
    }
    return JS_Throw(ctx, error);
}

JSValue d_html_error(JSContext *ctx, int64_t status)
{
    const char *name = "TypeError";
    if (status == OS64_HTML_HIERARCHY || status == OS64_HTML_ROOT_REQUIRED)
        name = "HierarchyRequestError";
    else if (status == OS64_HTML_NOT_FOUND) name = "NotFoundError";
    else if (status == OS64_HTML_NOT_SUPPORTED) name = "NotSupportedError";
    else if (status == OS64_HTML_INVALID_NODE_TYPE) name = "InvalidNodeTypeError";
    else if (status == OS64_HTML_INDEX_SIZE) name = "IndexSizeError";
    else if (status <= OS64_HTML_TOO_LARGE && status >= OS64_HTML_WORK_EXHAUSTED)
        name = "QuotaExceededError";
    return d_error(ctx, name, os64_html_status_name(status));
}

JSValue d_page_error(JSContext *ctx, int64_t status)
{
    return d_error(ctx, status == -OS64_PAGE_REASON_NO_MEMORY ? "QuotaExceededError" : "TypeError",
                   "Control property refused");
}

/* Whether a native may use `dom` with `ctx`: the binding is open, its
 * cluster neither poisoned nor drained, the native was compiled against
 * libjs's ABI, and `ctx` is a usable member's realm (a cluster's) or the
 * binding's own (a binding alone). It asks nothing of a function's
 * caller: a libdom function a page holds is handed its own realm's ctx
 * (patch 0051), a member's its binding's, so for a member this asks only
 * about the member's own binding, and a cross-origin descriptor's the
 * reader's it was made for. Who may call is answered elsewhere:
 * member_access asks NATIVE_CALLER for a Window member, and any other
 * member is reached only by a realm that holds it, which a cross-origin
 * document cannot (it holds proxies). Exotic hooks (a proxy's, a
 * document's named properties) are handed the ACCESSING realm's context,
 * and the internal callbacks made with JS_NewCFunctionData the context
 * they were called in; either may be no usable member's, and the walk
 * below refuses it, the one question here about the caller. NULL when it
 * may, otherwise the refusal's message; d_context throws it, and
 * d_context_usable only asks. */
static const char *context_refusal(os64_dom_t *dom, JSContext *ctx, const char *abi)
{
    if (d_closed(dom)) return "DOM binding is closed";
    /* The binding's pass compared libdom's ABI with libjs's when it opened;
     * a caller compiled against another is refused here. The linker keeps
     * one copy of a string literal its units share, so a caller's is
     * usually this unit's own and the comparison of text is skipped. */
    if ((uintptr_t)abi != (uintptr_t)OS64_JS_ABI_ID && os64_strcmp(abi, OS64_JS_ABI_ID) != 0)
        return "DOM runtime is unavailable";
    /* The own-realm rule (d_own_realm): `ctx` is the binding's own realm,
     * whose document is its context's active one, the usable member the
     * walk below would find. It skips only that walk: the check the walk's
     * query makes before its scan (the primary realm's lending) is asked,
     * and a refusal is left to the full path's own error. The walk is what
     * a member whose document is not active (departed, or with no
     * browsing context) takes, and what every other ctx takes. */
    if (dom->cluster && d_own_realm(dom, ctx) && os64_js_query_lendable(&dom->query)) return NULL;
    if (dom->cluster) {
        os64_js_realm_t *realm = os64_js_query_realm_from_context(&dom->query, ctx);
        for (size_t i = 0; realm && i < dom->cluster->count; ++i)
            if (dom->cluster->members[i]->realm == realm && !dom->cluster->members[i]->closed) return NULL;
        return "Context is not a usable cluster member";
    }
    if (os64_js_query_realm_context(&dom->query, dom->realm) != ctx) return "DOM runtime is unavailable";
    return NULL;
}

bool d_context(os64_dom_t *dom, JSContext *ctx, const char *abi)
{
    const char *refused = context_refusal(dom, ctx, abi);
    if (refused != NULL) d_error(ctx, "InvalidStateError", refused);
    return refused == NULL;
}

bool d_context_usable(os64_dom_t *dom, JSContext *ctx)
{
    return context_refusal(dom, ctx, OS64_JS_ABI_ID) == NULL;
}

bool d_closed(const os64_dom_t *dom)
{
    return dom == NULL || dom->closed || (dom->cluster && (dom->cluster->poisoned || dom->cluster->drained));
}

bool d_activity_eligible(const os64_dom_t *dom)
{
    return dom && !dom->closed && !dom->installing && !(dom->cluster && (dom->cluster->poisoned || dom->cluster->drained)) &&
           !os64_js_realm_is_retired(dom->realm);
}

bool d_delivery_active(const os64_dom_t *dom)
{
    return d_activity_eligible(dom) && !(dom->cluster && dom->cluster->recovering);
}

bool d_observing_add(os64_dom_t *dom)
{
    if (dom->cluster == NULL || dom->frame_observing_released || dom->browsing_context == NULL ||
        dom->browsing_context->parent == NULL)
        return false;
    dom->frame_observing++;
    dom->cluster->frames_observing++;
    return true;
}

void d_observing_remove(os64_dom_t *dom, bool counted)
{
    if (!counted || dom->frame_observing_released) return;
    dom->frame_observing--;
    dom->cluster->frames_observing--;
}

void d_observing_release(os64_dom_t *dom)
{
    if (dom->frame_observing_released) return;
    dom->frame_observing_released = true;
    if (dom->cluster != NULL) dom->cluster->frames_observing -= dom->frame_observing;
    dom->frame_observing = 0;
}

bool d_binding_gone(const os64_dom_t *dom)
{
    return dom->closed || dom->departure_finished;
}

/* Which intersection observers watch a target in `gone`'s document is not
 * kept, so every live member with them owes one update for each member
 * that goes: a member with no such target finds nothing moved. */
void d_observers_member_gone(os64_dom_t *gone)
{
    if (gone->cluster == NULL) return;
    for (size_t i = 0; i < gone->cluster->count; ++i) {
        os64_dom_t *member = gone->cluster->members[i];
        if (member == gone || member->closed) continue;
        d_intersections_final_owed(member);
    }
}

size_t os64_dom_frames_observing(const os64_dom_t *dom)
{
    return dom != NULL && dom->cluster != NULL ? dom->cluster->frames_observing : 0;
}

bool d_work_check(os64_dom_t *dom, JSContext *ctx, const char *message)
{
    os64_js_outcome_t outcome;
    if (os64_js_check_budget(dom->runtime, OS64_JS_ABI_ID, &outcome) == OS64_JS_OK) {
        dom->work = 0;
        return true;
    }
    dom->work = D_WORK_CHECK;
    d_error(ctx, "InvalidStateError", message);
    return false;
}

bool d_work(os64_dom_t *dom, JSContext *ctx, size_t units, const char *message)
{
    uint32_t left = D_WORK_CHECK - (dom->work < D_WORK_CHECK ? dom->work : D_WORK_CHECK);
    if (units < left) {
        dom->work += (uint32_t)units;
        return true;
    }
    return d_work_check(dom, ctx, message);
}

void d_work_count(os64_dom_t *dom, size_t units)
{
    uint32_t left = D_WORK_CHECK - (dom->work < D_WORK_CHECK ? dom->work : D_WORK_CHECK);
    dom->work += units < left ? (uint32_t)units : left;
}

bool d_work_after_layout(os64_dom_t *dom, JSContext *ctx, uint64_t layouts, const char *message)
{
    return layouts != 0 ? d_work_check(dom, ctx, message) : d_work(dom, ctx, D_WORK_ANSWERED, message);
}

void d_quiet_act(os64_dom_t *dom)
{
    if (dom && dom->cluster) dom->cluster->quiet_acts++;
}

/* The door's refusal, reached only when d_delivery_active said no: INERT
 * for a retired realm whose binding is otherwise sound, THROWN for every
 * other state (the lifecycle table: F36B's design state, PR (2)). An
 * INERT answer is a quiet act when `counted`. */
static d_owner_t owner_refused(os64_dom_t *dom, JSContext *ctx, bool counted)
{
    if (dom && !dom->closed && !dom->installing && os64_js_realm_is_retired(dom->realm) &&
        !(dom->cluster && (dom->cluster->poisoned || dom->cluster->drained || dom->cluster->recovering))) {
        if (counted) d_quiet_act(dom);
        return (d_owner_t){D_OWNER_INERT};
    }
    d_error(ctx, "InvalidStateError", "The document's host service is inactive");
    return (d_owner_t){D_OWNER_THROWN};
}

d_owner_t d_owner_live(os64_dom_t *dom, JSContext *ctx)
{
    if (d_delivery_active(dom)) return (d_owner_t){D_OWNER_LIVE};
    return owner_refused(dom, ctx, true);
}

d_owner_t d_owner_look(os64_dom_t *dom, JSContext *ctx)
{
    if (d_delivery_active(dom)) return (d_owner_t){D_OWNER_LIVE};
    return owner_refused(dom, ctx, false);
}

void d_provider_hold(os64_dom_t *dom)
{
    dom->provider_borrows++;
    if (dom->cluster) dom->cluster->provider_borrows++;
}

bool d_provider_enter(os64_dom_t *dom)
{
    if (!d_delivery_active(dom)) return false;
    d_provider_hold(dom);
    return true;
}

d_owner_t d_owner_borrow(os64_dom_t *dom, JSContext *ctx)
{
    if (d_provider_enter(dom)) return (d_owner_t){D_OWNER_LIVE};
    return owner_refused(dom, ctx, true);
}

#include "inert.inc"

JSValue d_inert(JSContext *ctx, unsigned row)
{
    switch (row < D_INERT_ROWS ? kInertAnswer[row] : D_INERT_IS_OBJECT) {
    case D_INERT_IS_UNDEFINED: return JS_UNDEFINED;
    case D_INERT_IS_NULL: return JS_NULL;
    case D_INERT_IS_ZERO: return JS_NewInt32(ctx, 0);
    case D_INERT_IS_FALSE: return JS_FALSE;
    case D_INERT_IS_TRUE: return JS_TRUE;
    case D_INERT_IS_EMPTY_STRING: return JS_NewStringLen(ctx, "", 0);
    case D_INERT_IS_EMPTY_ARRAY: return JS_NewArray(ctx);
    case D_INERT_IS_THROW_SECURITY: return d_error(ctx, "SecurityError", "The document is no longer active");
    case D_INERT_IS_THROW_INVALID_STATE: return d_error(ctx, "InvalidStateError", "The document is no longer active");
    case D_INERT_IS_THROW_NETWORK: return d_error(ctx, "NetworkError", "The document is no longer active");
    }
    /* A row whose answer is an object is the member's to make: asking for
     * it here is the member's mistake, which the frames door's inert case
     * names by its row. */
    return JS_ThrowInternalError(ctx, "no primitive inert answer for row %u", row);
}

void d_provider_leave(os64_dom_t *dom)
{
    dom->provider_borrows--;
    if (dom->cluster) dom->cluster->provider_borrows--;
}

bool d_provider_busy(const os64_dom_t *dom)
{
    return dom && (dom->provider_borrows || (dom->cluster && dom->cluster->provider_borrows));
}

bool d_task_stop(void *ctx)
{
    os64_dom_t *dom = ctx;
    os64_js_outcome_t outcome;
    return !d_delivery_active(dom) || os64_js_check_budget(dom->runtime, OS64_JS_ABI_ID, &outcome) != OS64_JS_OK;
}

uint64_t d_host_now_ms(const os64_dom_t *dom)
{
    if (dom == NULL) return 0;
    os64_dom_t *owner = (os64_dom_t *)dom;
    if (dom->options.now_ms != NULL && d_provider_enter(owner)) {
        owner->clock_seen_ms = dom->options.now_ms(dom->options.host_opaque);
        d_provider_leave(owner);
    }
    return dom->clock_seen_ms;
}

uint64_t d_host_now_us(const os64_dom_t *dom)
{
    if (dom == NULL) return 0;
    if (!d_delivery_active(dom)) return dom->clock_seen_us;
    os64_dom_t *owner = (os64_dom_t *)dom;
    if (dom->options.now_us == NULL) owner->clock_seen_us = d_host_now_ms(dom) * 1000;
    else if (d_provider_enter(owner)) {
        owner->clock_seen_us = dom->options.now_us(dom->options.host_opaque);
        d_provider_leave(owner);
    }
    return dom->clock_seen_us;
}

int d_callback_eligible(os64_dom_t *owner, JSContext *ctx, JSValueConst callback)
{
    /* A bound function or callable proxy can belong to a different realm
     * from the registration. A revoked proxy keeps its normal exception. */
    JSContext *function_ctx = JS_GetFunctionRealm(ctx, callback);
    if (!function_ctx) return -1;
    os64_js_realm_t *realm = os64_js_query_realm_from_context(&owner->query, function_ctx);
    if (!realm) {
        d_error(ctx, "InvalidStateError", "Callback realm is unavailable");
        return -1;
    }
    return !os64_js_realm_is_retired(realm);
}

int d_delivery_eligible(os64_dom_t *activity, JSContext *ctx, JSValueConst callback)
{
    return d_delivery_active(activity) ? d_callback_eligible(activity, ctx, callback) : 0;
}

bool d_require_callback(os64_dom_t *owner, JSContext *ctx, JSValueConst callback)
{
    int eligible = d_callback_eligible(owner, ctx, callback);
    if (eligible == 0) d_error(ctx, "InvalidStateError", "The host callback is inactive");
    return eligible > 0;
}

os64_dom_t *d_binding_any(JSContext *ctx)
{
    JSClassID id = os64_js_class_id(&anchor_slot);
    JSValue anchor = JS_GetClassProto(ctx, id);
    os64_dom_t *dom = JS_GetOpaque(anchor, id);
    JS_FreeValue(ctx, anchor);
    return dom;
}

bool d_exception_catchable(JSContext *ctx)
{
    os64_dom_t *dom = d_binding_any(ctx);
    if (dom == NULL) return true;
    /* Inside a page's call the budget is asked, which also sees a memory
     * limit the engine has not yet raised to the runtime; anywhere else,
     * whether the runtime has failed. */
    os64_js_status_t status = os64_js_query_budget(&dom->query);
    if (status == OS64_JS_BAD_ARGUMENT) return os64_js_query_realm_context(&dom->query, dom->realm) != NULL;
    return status == OS64_JS_OK;
}

os64_dom_t *d_binding(JSContext *ctx)
{
    JSClassID id = os64_js_class_id(&anchor_slot);
    JSValue anchor = JS_GetClassProto(ctx, id);
    os64_dom_t *dom = JS_GetOpaque(anchor, id);
    JS_FreeValue(ctx, anchor);
    return d_context(dom, ctx, OS64_JS_ABI_ID) ? dom : NULL;
}

os64_dom_t *d_realm_binding(JSContext *ctx)
{
    JSClassID id = os64_js_class_id(&anchor_slot);
    JSValue anchor = JS_GetClassProto(ctx, id);
    os64_dom_t *dom = JS_GetOpaque(anchor, id);
    JS_FreeValue(ctx, anchor);
    return dom != NULL && d_context_usable(dom, ctx) ? dom : NULL;
}

os64_dom_t *d_callback(JSContext *ctx, JSValueConst *data, const char *abi)
{
    JSClassID id;
    os64_dom_t *dom = JS_GetAnyOpaque(data[0], &id);
    if (!d_context(dom, ctx, abi)) return NULL;
    return dom;
}

/* HTML's IDL check observes the caller before this native member became
 * current. The data-function ctx and the task/entry realm are not that caller.
 * This private opt-in requires explicit origin-bearing settings on both sides;
 * the default binding has no new security policy. */
static bool member_access(os64_dom_t *target, JSContext *ctx, bool cross_origin, bool retained_relevant)
{
    if (!target->binding_origin) return true;
    /* The own-realm rule (d_own_realm), with the native caller as the asking
     * realm, the role the walk below resolves: the source is then the
     * target, same origin by identity. It skips only the search for the
     * source and the comparison of origins. The settings query's checks
     * before it resolves the role (os64_js_query_settings_open) are asked
     * too, and so are the target's delivery flags, more than the walk asks
     * of that source (not closed): a retired target takes the walk. A
     * refusal is left to the walk's own error. */
    if (d_own_realm(target, JS_GetNativeCallerContext(target->engine)) && d_delivery_active(target) &&
        os64_js_query_settings_open(&target->query))
        return true;
    /* A question of origin alone, asked of whoever's code calls, a removed
     * or navigated-away frame's included, and of any target that is not
     * closed: Chrome 159 lets a retired caller read and change any window
     * of its origin, and refuses it another origin's as it refuses a live
     * one (kit chrome_f36_retired.txt). What a member then DOES with a
     * retired caller is the member's own gate: an act that names the
     * caller (a navigation's source, a message's source, a callback the
     * caller made) asks the caller's liveness there, and an act on a
     * retired target asks the target's (the owner's door, d_owner_live). */
    os64_js_realm_t *realm = os64_js_query_origin_realm(&target->query, OS64_JS_SETTINGS_NATIVE_CALLER);
    os64_dom_t *source = NULL;
    for (size_t i = 0; realm && i < target->cluster->count; ++i)
        if (target->cluster->members[i]->realm == realm) source = target->cluster->members[i];
    if ((!retained_relevant && d_closed(target)) || d_closed(source) || !source->binding_origin ||
        (!cross_origin && !way_origin_same(source->binding_origin, target->binding_origin))) {
        d_error(ctx, "SecurityError", "Member settings do not permit access");
        return false;
    }
    return true;
}

os64_dom_t *d_settings_binding(os64_dom_t *any, os64_js_settings_role_t role)
{
    if (!any->cluster) return NULL;
    os64_js_realm_t *realm = os64_js_query_settings_realm(&any->query, role);
    for (size_t i = 0; realm && i < any->cluster->count; ++i) {
        os64_dom_t *binding = any->cluster->members[i];
        if (binding->realm == realm && binding->binding_origin && d_delivery_active(binding)) return binding;
    }
    return NULL;
}

os64_dom_t *d_origin_binding(os64_dom_t *any, os64_js_settings_role_t role)
{
    if (!any->cluster) return NULL;
    os64_js_realm_t *realm = os64_js_query_origin_realm(&any->query, role);
    for (size_t i = 0; realm && i < any->cluster->count; ++i) {
        os64_dom_t *binding = any->cluster->members[i];
        if (binding->realm == realm && binding->binding_origin && !d_closed(binding)) return binding;
    }
    return NULL;
}

bool d_member_access(os64_dom_t *target, JSContext *ctx, bool cross_origin)
{
    return member_access(target, ctx, cross_origin, cross_origin &&
        target->browsing_context && target->browsing_context->proxy);
}

bool d_location_access(os64_dom_t *relevant, JSContext *ctx, bool cross_origin)
{
    /* A retained Location keeps its relevant global's origin after replacement.
     * Its document is selected separately through the stable native context. */
    return member_access(relevant, ctx, cross_origin, relevant->browsing_context != NULL);
}

/* The window a context's proxy holds, NULL with no proxy published. It is
 * the window the context shows (its `active`) until a discard, and stays
 * the last one shown after it, when `active` is NULL: a removed frame's
 * proxy still names the window it closed on. */
static os64_dom_t *proxy_window(const DBrowsingContext *context)
{
    return context && context->proxy ? context->window : NULL;
}

/* A caller held to the window a context's proxy shows: by that window's
 * origin, and refused outright when the window has no authority settings,
 * as d_member_callback refuses such a receiver. A context admits only a
 * window with them (context_candidate), so the refusal fails closed and
 * costs nothing. */
static bool shown_access(os64_dom_t *shown, JSContext *ctx, bool cross)
{
    if (!shown->binding_origin) {
        d_error(ctx, "SecurityError", "Window receiver has no authority settings");
        return false;
    }
    return d_member_access(shown, ctx, cross);
}

/* Null/undefined receivers use the function's defining global, once the
 * window its proxy shows admits the caller (below). Raw Window identity or a private
 * proxy's current target selects other Windows without getters, coercion or
 * a new settings scope. */
os64_dom_t *d_member_callback(JSContext *ctx, JSValueConst self, int *magic,
    JSValueConst *data, const char *abi)
{
    os64_dom_t *owner = d_callback(ctx, data, abi);
    if (!owner || !(*magic & D_WINDOW_MEMBER)) return owner;
    bool cross = (*magic & D_WINDOW_CROSS) != 0;
    *magic &= ~(D_WINDOW_MEMBER | D_WINDOW_CROSS);
    os64_dom_t *target = d_window_proxy_target(self);
    if (target && target->cluster != owner->cluster) target = NULL;
    /* A receiver that is the owner's own window, by its proxy or raw, ends
     * the search where the walk would: no other member has that window, and
     * a proxy is no member's raw window. */
    /* AFTER THE OWNER'S DOCUMENT WAS NAVIGATED AWAY FROM, the old code's
     * bare names answer for the owner's own window, as Chrome 159's do
     * (kit chrome_f36_nav.txt). A function called bare (`setTimeout(f)`,
     * receiver undefined) is first held to the window the owner's context
     * shows now, as Chrome holds it to the proxy: across origins it is a
     * SecurityError; then it acts on the owner, whose door answers the
     * retired window's row (Chrome takes it and runs nothing).
     * An attribute read bare (`document`) is handed the proxy as its
     * receiver by the engine (patch 0043) where Chrome hands the old Window,
     * so the proxy of the owner's own context is taken as the owner. A read
     * through the proxy (`window.document`) finds the current window's own
     * member and is neither case; an old window's member kept and called on
     * the proxy is the second, and answers for the old window where Chrome
     * answers for the current one (DIVERGENCES.md), except a member answered
     * from the browsing context, which then asks d_context_window for the
     * window shown now. For a window not navigated away from, the window
     * shown is the owner. */
    if (JS_IsNull(self) || JS_IsUndefined(self)) {
        os64_dom_t *shown = proxy_window(owner->browsing_context);
        if (shown && shown != owner && !shown_access(shown, ctx, cross)) return NULL;
        target = owner;
    } else if (target == owner) {}
    else if (target && owner->browsing_context && d_same_object(self, owner->browsing_context->proxy))
        target = owner;
    else if (owner->cluster && d_same_object(self, owner->window)) target = owner;
    else if (owner->cluster)
        for (size_t i = 0; i < owner->cluster->count; ++i)
            if (d_same_object(self, owner->cluster->members[i]->window))
                target = owner->cluster->members[i];
    if (!target) { JS_ThrowTypeError(ctx, "Expected a Window receiver"); return NULL; }
    if (!target->binding_origin) {
        d_error(ctx, "SecurityError", "Window receiver has no authority settings");
        return NULL;
    }
    return d_member_access(target, ctx, cross) ? target : NULL;
}

/* A WINDOW MEMBER ANSWERED FROM THE BROWSING CONTEXT (its name, length,
 * parent, top, frameElement, closed, opener, close, location) answers for
 * the window the context shows NOW, and its caller is held to that window:
 * a navigated-away window's code reading its own bare `name`, and a member
 * kept from it and called on its proxy, read and change the current
 * window's, and across origins a member the current window does not offer
 * across origins is a SecurityError. That is Chrome 159's answer to both
 * (kit chrome_f36x.txt). A removed frame's window, its context discarded,
 * keeps its own answers. The members answered from the old window's own
 * binding (its document, its timers) keep the old window, as d_member_callback
 * resolved it. */
os64_dom_t *d_context_window(os64_dom_t *dom, JSContext *ctx, bool cross)
{
    DBrowsingContext *context = dom->browsing_context;
    os64_dom_t *shown = context && !context->discarded ? proxy_window(context) : NULL;
    if (!shown || shown == dom) return dom;
    return shown_access(shown, ctx, cross) ? shown : NULL;
}

JSValue d_binding_global(os64_dom_t *dom, JSContext *ctx)
{
    return dom->binding_origin ? JS_DupValue(ctx, dom->window->value) : JS_GetGlobalObject(ctx);
}

/* HTML CrossOriginProperties applies separately to method/getter/setter. The
 * bits travel with the original native function; renaming it grants nothing. */
int d_window_member_magic(os64_dom_t *dom, JSContext *ctx, JSValueConst target,
    const char *name, int magic, int kind)
{
    if (!dom->binding_origin) return magic;
    JSValue global = JS_GetGlobalObject(ctx);
    bool window = JS_IsObject(target) && JS_VALUE_GET_PTR(target) == JS_VALUE_GET_PTR(global);
    JS_FreeValue(ctx, global);
    if (!window) return magic;
    bool cross = false;
    if (kind == 0)
        cross = !os64_strcmp(name, "close") || !os64_strcmp(name, "focus") ||
            !os64_strcmp(name, "blur") || !os64_strcmp(name, "postMessage");
    else if (kind == 1) {
        static const char *const getters[] = {"window", "self", "location", "closed", "frames", "length", "top", "opener", "parent"};
        for (size_t i = 0; i < sizeof(getters) / sizeof(getters[0]); ++i)
            if (!os64_strcmp(name, getters[i])) cross = true;
    } else cross = !os64_strcmp(name, "location");
    return magic | D_WINDOW_MEMBER | (cross ? D_WINDOW_CROSS : 0);
}

DValue *d_retain(os64_dom_t *dom, JSContext *ctx, JSValue value)
{
    if (JS_IsException(value)) return NULL;
    DValue *entry = d_alloc_kind(dom, sizeof(*entry), OS64_DOM_MEM_RETAINED);
    if (entry == NULL) {
        JS_FreeValue(ctx, value);
        d_error(ctx, "QuotaExceededError", "DOM registry quota exceeded");
        return NULL;
    }
    entry->value = value;
    entry->dom = dom;
    entry->next = dom->values;
    dom->values = entry;
    dom->retained++;
    return entry;
}

const DValueMore d_no_more;

DValueMore *d_more(os64_dom_t *dom, JSContext *ctx, DValue *entry)
{
    if (entry->more != NULL) return entry->more;
    entry->more = d_alloc_kind(entry->dom != NULL ? entry->dom : dom, sizeof(*entry->more), OS64_DOM_MEM_EXTRA);
    if (entry->more == NULL && ctx != NULL) d_error(ctx, "QuotaExceededError", "DOM wrapper quota exceeded");
    return entry->more;
}

void d_unretain(os64_dom_t *dom, JSContext *ctx, DValue *entry)
{
    dom->values = entry->next;
    dom->retained--;
    JS_FreeValue(ctx, entry->value);
    d_free(dom, entry);
}

void d_unretain_found(os64_dom_t *dom, JSContext *ctx, DValue *entry)
{
    DValue **link = &dom->values;
    while (*link != NULL && *link != entry) link = &(*link)->next;
    if (*link == NULL) return;
    *link = entry->next;
    dom->retained--;
    JS_FreeValue(ctx, entry->value);
    d_free(dom, entry);
}

bool d_turn_list_room(os64_dom_t *dom, DValue ***list, size_t n, size_t *cap, size_t need)
{
    if (need <= *cap) return true;
    size_t grown = *cap ? *cap : 16;
    while (grown < need && grown <= SIZE_MAX / 2) grown *= 2;
    DValue **bigger = grown >= need && grown <= SIZE_MAX / sizeof(*bigger) ? d_alloc(dom, grown * sizeof(*bigger)) : NULL;
    if (bigger == NULL) return false;
    if (n != 0) os64_memcpy(bigger, *list, n * sizeof(*bigger));
    d_free(dom, *list);
    *list = bigger;
    *cap = grown;
    return true;
}

void d_images_moved(os64_dom_t *dom)
{
    if (dom->cluster) dom->cluster->image_serial++;
    else dom->image_serial++;
}

void d_more_free(os64_dom_t *dom, DValue *entry)
{
    d_free(dom, entry->more);
    entry->more = NULL;
}

bool d_same_object(JSValueConst value, const DValue *held)
{
    return held != NULL && JS_IsObject(value) && JS_VALUE_GET_PTR(value) == JS_VALUE_GET_PTR(held->value);
}

/* A binding's own object of a kind d_receiver_binding serves; NULL where
 * it has none. */
static const DValue *receiver_object(const os64_dom_t *dom, DReceiver kind)
{
    switch (kind) {
    case D_RECEIVER_SCREEN: return dom->screen;
    case D_RECEIVER_PLUGINS: return dom->plugins;
    case D_RECEIVER_MIME_TYPES: return dom->mime_types;
    case D_RECEIVER_HISTORY: return dom->history;
    case D_RECEIVER_SELECTION: return dom->selection;
    case D_RECEIVER_CRYPTO: return dom->crypto;
    case D_RECEIVER_SUBTLE: return dom->subtle;
    case D_RECEIVER_USER_ACTIVATION: return dom->user_activation_object;
    default: return dom->navigator;
    }
}

/* THE RECEIVER'S WINDOW (internal.h § d_receiver_binding is the rule).
 * The cross-window half both resolvers share: `owner`, another binding
 * than the member's own, is admitted when it is of the member's cluster
 * and, a tripwire of ours, when the caller's code is of its origin.
 * WebIDL asks no security question of a History, a Storage or a
 * Performance: a script holds another window's only through a read of
 * that window that was itself checked, so a caller of another origin
 * cannot be here by the rule. The tripwire fails closed if it ever is:
 * one origin compare, after a walk of the cluster (at most its count of
 * bindings, pointer compares) for the caller's binding. The "caller" is
 * NATIVE_CALLER, the realm current before the member runs: the calling
 * script's in `object.member()`, but the MEMBER's own realm when the
 * member is called through its realm's `Function.prototype.call`
 * (`kept.call(top.history)`, a page calling a removed frame's kept
 * member). Either way the tripwire asks the ORIGIN question
 * (os64_js_query_origin_realm), as member_access does: a retired realm,
 * a removed or navigated-away frame's, is of its origin still and is
 * answered at the receiver's origin, as Chrome 159 answers it (kit
 * chrome_f36_xrecv.txt, `rt_xr removed xhlen t`; chrome_f37k.txt, `KB
 * history.pushState proto`). A realm the cluster cannot name (a failed
 * or staged realm, a failed runtime, or no script's settings open) is
 * refused with it. A binding with no origin carries no policy, as
 * member_access says of the Window members. */
static bool receiver_caller_admitted(os64_dom_t *owner)
{
    if (!owner->binding_origin) return true;
    os64_js_realm_t *realm = os64_js_query_origin_realm(&owner->query, OS64_JS_SETTINGS_NATIVE_CALLER);
    for (size_t i = 0; realm && i < owner->cluster->count; ++i) {
        os64_dom_t *caller = owner->cluster->members[i];
        if (caller->realm == realm)
            return caller->binding_origin && way_origin_same(caller->binding_origin, owner->binding_origin);
    }
    return false;
}

os64_dom_t *d_receiver_admit(os64_dom_t *dom, JSContext *ctx, os64_dom_t *owner, const char *expected)
{
    if (owner == dom) return dom;
    if (owner == NULL || !d_same_cluster(owner, dom) || !receiver_caller_admitted(owner)) {
        d_throw_receiver(ctx, expected);
        return NULL;
    }
    return owner;
}

os64_dom_t *d_receiver_binding(os64_dom_t *dom, JSContext *ctx, JSValueConst self, DReceiver kind)
{
    static const char *const kExpected[] = {
        [D_RECEIVER_NAVIGATOR] = "Expected a Navigator", [D_RECEIVER_SCREEN] = "Expected a Screen",
        [D_RECEIVER_PLUGINS] = "Expected a PluginArray", [D_RECEIVER_MIME_TYPES] = "Expected a MimeTypeArray",
        [D_RECEIVER_HISTORY] = "Illegal invocation", [D_RECEIVER_SELECTION] = "Expected a Selection",
        [D_RECEIVER_CRYPTO] = "Expected a Crypto", [D_RECEIVER_SUBTLE] = "Expected a SubtleCrypto",
        [D_RECEIVER_USER_ACTIVATION] = "Expected a UserActivation"};
    if (d_same_object(self, receiver_object(dom, kind))) return dom;
    os64_dom_t *owner = NULL;
    for (size_t i = 0; dom->cluster && i < dom->cluster->count; ++i) {
        os64_dom_t *member = dom->cluster->members[i];
        /* A binding made without the Modern Web's objects holds little of
         * what a member of one made with them answers with: the two's
         * objects are not each other's kind. */
        if (member->options.modern == dom->options.modern && d_same_object(self, receiver_object(member, kind)))
            owner = member;
    }
    return d_receiver_admit(dom, ctx, owner, kExpected[kind]);
}

JSContext *d_receiver_realm(os64_dom_t *owner, JSContext *ctx)
{
    JSContext *own = os64_js_query_realm_context(&owner->query, owner->realm);
    return own != NULL ? own : ctx;
}

JSContext *d_object_realm(JSContext *ctx, JSValueConst object)
{
    JSContext *own = JS_GetObjectRealm(ctx, object);
    return own != NULL ? own : ctx;
}

DValue *d_intrinsic(os64_dom_t *dom, JSContext *ctx, JSValueConst from, const char *name)
{
    JSValue value = JS_GetPropertyStr(ctx, from, name);
    if (JS_IsException(value)) return NULL;
    if (!JS_IsFunction(ctx, value)) {
        JS_FreeValue(ctx, value);
        JS_ThrowTypeError(ctx, "Missing intrinsic %s", name);
        return NULL;
    }
    return d_retain(dom, ctx, value);
}

/* HOST FUNCTION NAMES, for the JS ledger's callee rows (os64_dom_host_
 * function_name): each function d_method and d_accessor make, by the C
 * function and magic it is made with (the ledger's key), as its member's
 * name. Kept only while a host asked (os64_dom_name_host_
 * functions), so ordinary browsing pays nothing; names are copied, since a
 * caller's may be a buffer. One table for every binding: a worker's
 * installs on its own thread while the window may be reading, so the table
 * is read and written under its lock, and an entry once named is never
 * written again, which is what lets a reader keep the name it was handed.
 * A member a full table cannot hold, or a function made some other way,
 * has no name. The switch is set before any binding installs. */
#define D_HOST_NAMES 4096u
#define D_HOST_NAME_CAP 56u
static bool s_keep_host_names;
static os64_lock_t s_host_names_lock = OS64_LOCK_INIT;
static struct { const void *function; int magic; bool used; char name[D_HOST_NAME_CAP]; } s_host_names[D_HOST_NAMES];

void os64_dom_name_host_functions(bool keep)
{
    s_keep_host_names = keep;
}

static unsigned host_name_slot(const void *function, int magic)
{
    uint64_t h = ((uint64_t)(uintptr_t)function ^ (uint64_t)(unsigned)magic * 0x9E3779B97F4A7C15ull)
                 * 0x9E3779B97F4A7C15ull;
    return (unsigned)(h >> 40) % D_HOST_NAMES;
}

static void name_host_function(const void *function, int magic, const char *prefix, const char *name)
{
    if (!s_keep_host_names || name == NULL)
        return;
    os64_lock_acquire(&s_host_names_lock);
    for (unsigned probe = 0, i = host_name_slot(function, magic); probe < D_HOST_NAMES;
         probe++, i = (i + 1) % D_HOST_NAMES) {
        if (s_host_names[i].used && (s_host_names[i].function != function || s_host_names[i].magic != magic))
            continue;
        if (!s_host_names[i].used) {
            s_host_names[i].used = true;
            s_host_names[i].function = function;
            s_host_names[i].magic = magic;
            os64_snprintf(s_host_names[i].name, D_HOST_NAME_CAP, "%s%s", prefix, name);
        }
        break;
    }
    os64_lock_release(&s_host_names_lock);
}

const char *os64_dom_host_function_name(const void *function, int magic)
{
    const char *found = NULL;
    os64_lock_acquire(&s_host_names_lock);
    for (unsigned probe = 0, i = host_name_slot(function, magic); probe < D_HOST_NAMES;
         probe++, i = (i + 1) % D_HOST_NAMES) {
        if (!s_host_names[i].used)
            break;
        if (s_host_names[i].function == function && s_host_names[i].magic == magic) {
            found = s_host_names[i].name;
            break;
        }
    }
    os64_lock_release(&s_host_names_lock);
    return found;
}

int d_function_name(JSContext *ctx, JSValueConst function, const char *prefix, const char *name)
{
    char spelled[96];
    os64_snprintf(spelled, sizeof(spelled), "%s%s", prefix, name);
    JSValue text = JS_NewString(ctx, spelled);
    if (JS_IsException(text)) return -1;
    return JS_DefinePropertyValueStr(ctx, function, "name", text, JS_PROP_CONFIGURABLE) < 0 ? -1 : 0;
}

int d_method(os64_dom_t *dom, JSContext *ctx, JSValueConst target,
             const char *name, JSCFunctionData *fn, int argc, int magic)
{
    return d_method_held(dom, ctx, target, name, fn, argc, magic, JS_UNDEFINED);
}

/* One member function made, named and defined on `target` with `flags`. */
static int method_define(os64_dom_t *dom, JSContext *ctx, JSValueConst target, const char *name,
                         JSCFunctionData *fn, int argc, int magic, JSValueConst held, int flags)
{
    magic = d_window_member_magic(dom, ctx, target, name, magic, 0);
    JSValueConst data[2] = {dom->anchor->value, held};
    JSValue function = JS_NewCFunctionDataOwnRealm(ctx, fn, argc, magic, JS_IsUndefined(held) ? 1 : 2, data);
    if (JS_IsException(function)) return -1;
    name_host_function((const void *)fn, magic, "", name);
    if (d_function_name(ctx, function, "", name) < 0) {
        JS_FreeValue(ctx, function);
        return -1;
    }
    return JS_DefinePropertyValueStr(ctx, target, name, function, flags);
}

int d_method_held(os64_dom_t *dom, JSContext *ctx, JSValueConst target, const char *name, JSCFunctionData *fn,
                  int argc, int magic, JSValueConst held)
{
    return method_define(dom, ctx, target, name, fn, argc, magic, held, JS_PROP_C_W_E);
}

int d_language_method_held(os64_dom_t *dom, JSContext *ctx, JSValueConst target, const char *name,
                           JSCFunctionData *fn, int argc, int magic, JSValueConst held)
{
    return method_define(dom, ctx, target, name, fn, argc, magic, held, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
}

int d_accessor(os64_dom_t *dom, JSContext *ctx, JSValueConst target,
               const char *name, JSCFunctionData *fn, int magic, bool writable)
{
    JSAtom atom = JS_NewAtom(ctx, name);
    if (atom == JS_ATOM_NULL) return -1;
    int get_magic = d_window_member_magic(dom, ctx, target, name, magic, 1);
    JSValue get = JS_NewCFunctionDataOwnRealm(ctx, fn, 0, get_magic, 1, &dom->anchor->value);
    JSValue set = JS_UNDEFINED;
    int set_magic = 0;
    if (!JS_IsException(get) && writable) {
        set_magic = d_window_member_magic(dom, ctx, target, name, magic | D_SET, 2);
        set = JS_NewCFunctionDataOwnRealm(ctx, fn, 1, set_magic, 1, &dom->anchor->value);
    }
    if (JS_IsException(get) || JS_IsException(set) || d_function_name(ctx, get, "get ", name) < 0 ||
        (writable && d_function_name(ctx, set, "set ", name) < 0)) {
        JS_FreeValue(ctx, get);
        JS_FreeValue(ctx, set);
        JS_FreeAtom(ctx, atom);
        return -1;
    }
    name_host_function((const void *)fn, get_magic, "get ", name);
    if (writable)
        name_host_function((const void *)fn, set_magic, "set ", name);
    int result = JS_DefinePropertyGetSet(ctx, target, atom, get, set,
                                       JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
    JS_FreeAtom(ctx, atom);
    return result;
}

/* Finalizers detach engine slots; the host ledger owns native storage and
 * remains alive through JS runtime destruction. */
static void clear_opaque(JSRuntime *rt, JSValue value)
{
    (void)rt;
    JS_SetOpaque(value, NULL);
}

static JSValue dialog(JSContext *ctx, JSValueConst self, int argc,
                      JSValueConst *argv, int magic, JSValue *data)
{
    (void)self;
    os64_dom_t *dom = d_member_callback(ctx, self, &magic, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    DString message = {0};
    if (argc > 0 && !d_string(dom, ctx, argv[0], &message)) return JS_EXCEPTION;
    if (magic == 2 && argc > 1) {
        DString initial = {0};
        if (!d_string(dom, ctx, argv[1], &initial)) {
            d_string_free(dom, &message);
            return JS_EXCEPTION;
        }
        d_string_free(dom, &initial);
    }
    /* HTML's simple dialogs return at once, showing nothing, in a document
     * whose sandbox refuses it modals, in one that is being left, and in
     * one that is not fully active (a retired window's): confirm answers
     * false, prompt null. */
    if (d_sandboxed(dom, WAY_SANDBOX_MODALS))
        d_sandbox_refused(dom, WAY_SANDBOX_MODALS, "a modal dialog (the sandbox has no allow-modals)");
    else if (magic == 0 && !dom->leaving && dom->options.alert != NULL) {
        d_owner_t owner = d_owner_borrow(dom, ctx);
        if (owner.is == D_OWNER_THROWN) {
            d_string_free(dom, &message);
            return JS_EXCEPTION;
        }
        if (owner.is == D_OWNER_LIVE) {
            dom->options.alert(dom->options.alert_opaque, message.data != NULL ? message.data : "", message.length);
            d_provider_leave(dom);
        }
    }
    d_string_free(dom, &message);
    return magic == 1 ? JS_FALSE : magic == 2 ? JS_NULL : JS_UNDEFINED;
}

/* window.window and window.document are [LegacyUnforgeable] (HTML
 * § Window): own accessors of the global with a getter and no setter,
 * neither configurable, so no page can delete or redefine them, a `let
 * document` at a script's top level is the SyntaxError a browser throws,
 * and an assignment is ignored outside strict mode (a TypeError in it), as
 * browsers ignore one. This is the binding's one definition of each.
 *
 * Legacy getters return their retained values directly. Origin-bearing
 * bindings select and authorize the actual Window receiver first. */
static JSValue window_get(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self;
    (void)argc;
    (void)argv;
    return JS_GetGlobalObject(ctx);
}

/* Private Window aliases use the receiver chosen by the common boundary. */
static JSValue window_alias(JSContext *ctx, JSValueConst self, int argc,
    JSValueConst *argv, int magic, JSValue *data)
{
    os64_dom_t *dom = d_member_callback(ctx, self, &magic, data, OS64_JS_ABI_ID);
    if (!dom) return JS_EXCEPTION;
    if (!(magic & D_SET)) return d_window_identity(dom, ctx);
    const char *name = (magic & ~D_SET) == 1 ? "self" : "frames";
    JSValue global = d_binding_global(dom, ctx);
    int result = JS_DefinePropertyValueStr(ctx, global, name,
        JS_DupValue(ctx, argc ? argv[0] : JS_UNDEFINED), JS_PROP_C_W_E);
    JS_FreeValue(ctx, global);
    return result < 0 ? JS_EXCEPTION : JS_UNDEFINED;
}

static int unforgeable_window(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    JSAtom atom = JS_NewAtom(ctx, "window");
    if (atom == JS_ATOM_NULL) return -1;
    JSValue get = dom->binding_origin
        ? JS_NewCFunctionDataOwnRealm(ctx, window_alias, 0, D_WINDOW_MEMBER | D_WINDOW_CROSS, 1, &dom->anchor->value)
        : JS_NewCFunction2(ctx, window_get, "get window", 0, JS_CFUNC_generic, 0);
    if (!JS_IsException(get) && dom->binding_origin && d_function_name(ctx, get, "get ", "window") < 0) {
        JS_FreeValue(ctx, get);
        get = JS_EXCEPTION;
    }
    int result = JS_IsException(get)
        ? -1 : JS_DefinePropertyGetSet(ctx, global, atom, get, JS_UNDEFINED, JS_PROP_ENUMERABLE);
    JS_FreeAtom(ctx, atom);
    return result;
}

/* Legacy getters duplicate data[1] while their binding is open. Private
 * Window getters select the receiver's retained value after authorization;
 * its document is the wrapper of the receiver's document as it is now (the
 * arena's document, which a kept window changes), through the wrapper
 * table, which keeps one wrapper per node for the page's life. The data
 * root keeps the original value alive until the function is freed. */
static JSValue held_get(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                        JSValue *data)
{
    (void)self;
    (void)argc;
    (void)argv;
    (void)magic;
    JSClassID id;
    os64_dom_t *dom = JS_GetAnyOpaque(data[0], &id);
    if (dom == NULL || dom->closed) return d_error(ctx, "InvalidStateError", "DOM binding is closed");
    if (magic & D_WINDOW_MEMBER) {
        dom = d_member_callback(ctx, self, &magic, data, OS64_JS_ABI_ID);
        if (!dom) return JS_EXCEPTION;
        if (magic == 1) return d_wrap(dom, ctx, dom->document->document);
        if (magic == 2) return JS_DupValue(ctx, dom->history->value);
        if (magic == 3) return d_custom_registry(dom, ctx);
        return JS_ThrowTypeError(ctx, "Unknown Window value getter");
    }
    return JS_DupValue(ctx, data[1]);
}

int d_held_getter(os64_dom_t *dom, JSContext *ctx, JSValueConst target, const char *name, JSValueConst held,
                  int flags)
{
    JSAtom atom = JS_NewAtom(ctx, name);
    if (atom == JS_ATOM_NULL) return -1;
    JSValueConst data[2] = {dom->anchor->value, held};
    int magic = d_window_member_magic(dom, ctx, target, name, 0, 1);
    if (magic & D_WINDOW_MEMBER) {
        int member = !os64_strcmp(name, "document") ? 1 : !os64_strcmp(name, "history") ? 2
            : !os64_strcmp(name, "customElements") ? 3 : 0;
        if (!member) {
            JS_FreeAtom(ctx, atom);
            JS_ThrowTypeError(ctx, "Window value getter needs a receiver mapping");
            return -1;
        }
        magic |= member;
    }
    JSValue get = JS_NewCFunctionDataOwnRealm(ctx, held_get, 0, magic, 2, data);
    if (!JS_IsException(get) && d_function_name(ctx, get, "get ", name) < 0) {
        JS_FreeValue(ctx, get);
        get = JS_EXCEPTION;
    }
    int result = JS_IsException(get) ? -1 : JS_DefinePropertyGetSet(ctx, target, atom, get, JS_UNDEFINED, flags);
    JS_FreeAtom(ctx, atom);
    return result;
}

static void construction_error(JSContext *ctx, os64_js_outcome_t *outcome)
{
    JSValue error = JS_GetException(ctx);
    bool present = !JS_IsNull(error) && !JS_IsUninitialized(error);
    outcome->status = present ? OS64_JS_EXCEPTION : OS64_JS_HOST_FAILURE;
    const char *fallback = "DOM construction failed; retire this runtime";
    size_t length = os64_strlen(fallback);
    os64_memcpy(outcome->message, fallback, length + 1);
    if (present) {
        JSValue message = JS_GetPropertyStr(ctx, error, "message");
        if (!JS_IsException(message) && JS_IsString(message)) {
            const char *text = JS_ToCStringLen(ctx, &length, message);
            if (text != NULL) {
                size_t copied = length < sizeof(outcome->message) - 1 ? length : sizeof(outcome->message) - 1;
                os64_memcpy(outcome->message, text, copied);
                outcome->message[copied] = '\0';
                outcome->diagnostic_truncated = copied != length;
                JS_FreeCString(ctx, text);
            }
        }
        JS_FreeValue(ctx, message);
        /* Diagnostic allocation can itself fail; consume that exception too. */
        JSValue secondary = JS_GetException(ctx);
        JS_FreeValue(ctx, secondary);
    }
    JS_FreeValue(ctx, error);
}

os64_dom_t *os64_dom_create(os64_js_runtime_t *runtime, os64_html_document_t *document,
                            os64_page_state_t *state, const os64_dom_options_t *options,
                            os64_js_outcome_t *outcome)
{
    if (outcome == NULL) return NULL;
    os64_js_realm_t *realm = os64_js_primary_realm(runtime, OS64_JS_ABI_ID, outcome);
    return realm != NULL ? d_create_in_realm(runtime, realm, document, state, options, outcome) : NULL;
}

static os64_dom_t *create_binding(os64_js_runtime_t *, os64_js_realm_t *,
    os64_html_document_t *, os64_page_state_t *, const os64_dom_options_t *,
    os64_js_outcome_t *, os64_dom_cluster_t *, bool *, bool, const way_origin_t *, const os64_dom_web_audio_provider_t *,
    const os64_dom_audio_live_t *, const os64_dom_worker_settings_t *);

os64_dom_t *d_create_in_realm(os64_js_runtime_t *runtime, os64_js_realm_t *realm,
    os64_html_document_t *document, os64_page_state_t *state,
    const os64_dom_options_t *options, os64_js_outcome_t *outcome)
{
    return create_binding(runtime, realm, document, state, options, outcome, NULL, NULL, false, NULL, NULL, NULL,
                          NULL);
}

os64_dom_t *os64_dom_create_with_browser_jobs(os64_js_runtime_t *runtime,
    os64_html_document_t *document, os64_page_state_t *state,
    const os64_dom_options_t *options, os64_js_outcome_t *outcome)
{
    return os64_dom_create_with_web_audio(runtime, document, state, options, true, NULL, outcome);
}

os64_dom_t *os64_dom_create_with_web_audio(os64_js_runtime_t *runtime, os64_html_document_t *document,
    os64_page_state_t *state, const os64_dom_options_t *options, bool browser_jobs,
    const os64_dom_web_audio_provider_t *provider, os64_js_outcome_t *outcome)
{
    return os64_dom_create_with_audio_renderer(runtime, document, state, options, browser_jobs, provider, NULL, outcome);
}

/* A provider needs both sample hooks; a live renderer needs a provider and
 * every hook of its own. A standalone binding and a cluster's share the rule. */
static bool audio_tables_valid(const os64_dom_web_audio_provider_t *provider, const os64_dom_audio_live_t *live)
{
    return !(provider && (!provider->reserve_samples || !provider->release_samples)) &&
        !(live && (!provider || !live->open || !live->close || !live->time || !live->run || !live->reserve ||
                   !live->start || !live->update || !live->ended || !live->release));
}

os64_dom_t *os64_dom_create_with_audio_renderer(os64_js_runtime_t *runtime, os64_html_document_t *document,
    os64_page_state_t *state, const os64_dom_options_t *options, bool browser_jobs,
    const os64_dom_web_audio_provider_t *provider, const os64_dom_audio_live_t *live, os64_js_outcome_t *outcome)
{
    if (!outcome) return NULL;
    if (!audio_tables_valid(provider, live)) {
        outcome->status = OS64_JS_BAD_ARGUMENT;
        return NULL;
    }
    if (browser_jobs && os64_js_enable_browser_jobs(runtime, OS64_JS_ABI_ID, outcome) != OS64_JS_OK) return NULL;
    os64_js_realm_t *realm = os64_js_primary_realm(runtime, OS64_JS_ABI_ID, outcome);
    return realm ? create_binding(runtime, realm, document, state, options, outcome, NULL, NULL, browser_jobs, NULL, provider, live,
                                  NULL) : NULL;
}

/* A worker's options: the page's, less the hooks that answer for a
 * document, which a worker's binding has none of (dom.h). */
static os64_dom_options_t worker_options(const os64_dom_options_t *page)
{
    os64_dom_options_t selected = *page;
    selected.alert = NULL;
    selected.alert_opaque = NULL;
    selected.script_connected = NULL;
    selected.script_ran = NULL;
    selected.activate = NULL;
    selected.write = NULL;
    selected.timing = NULL;
    os64_memset(&selected.screen, 0, sizeof(selected.screen));
    selected.zoom = NULL;
    os64_memset(&selected.readiness, 0, sizeof(selected.readiness));
    selected.referrer = NULL;
    /* A worker's base is its own URL (import_base). */
    selected.base_url = NULL;
    selected.last_modified = 0;
    selected.focus = NULL;
    /* A worker has no sandbox word of its own: what a sandboxed owner may
     * start is decided when it makes one, by the owner's origin (worker.c
     * script_allowed), and the worker takes that origin. */
    selected.sandbox = 0;
    selected.sandbox_refused = NULL;
    selected.unload_refused = NULL;
    return selected;
}

os64_dom_t *os64_dom_create_worker(os64_js_runtime_t *runtime, const os64_dom_worker_settings_t *settings,
                                   os64_js_outcome_t *outcome)
{
    if (!outcome) return NULL;
    if (!settings || !settings->options || !settings->options->modern || !settings->options->url ||
        (!settings->name && settings->name_length)) {
        outcome->status = OS64_JS_BAD_ARGUMENT;
        return NULL;
    }
    os64_dom_options_t selected = worker_options(settings->options);
    if (os64_js_enable_browser_jobs(runtime, OS64_JS_ABI_ID, outcome) != OS64_JS_OK) return NULL;
    os64_js_realm_t *realm = os64_js_primary_realm(runtime, OS64_JS_ABI_ID, outcome);
    return realm ? create_binding(runtime, realm, NULL, NULL, &selected, outcome, NULL, NULL, true, NULL, NULL, NULL,
                                  settings) : NULL;
}

os64_dom_admission_t os64_dom_create_in_realm(os64_dom_cluster_t *cluster, os64_js_realm_t *realm,
    os64_html_document_t *document, os64_page_state_t *state,
    const os64_dom_options_t *options, os64_js_outcome_t *outcome)
{
    os64_dom_admission_t admission = {0};
    if (!outcome) return admission;
    if (!cluster) { outcome->status = OS64_JS_BAD_ARGUMENT; return admission; }
    admission.binding = create_binding(cluster->runtime, realm, document, state,
        options, outcome, cluster, &admission.consumed, false, NULL, NULL, NULL, NULL);
    return admission;
}

/* Origin tokens belong to this cluster's namespace, below the host tokens'
 * (OS64_DOM_HOST_TOKEN_BIT). A copied token supports inherited origins;
 * consuming a token does not reserve a binding or a realm. */
bool d_next_opaque_origin(uint64_t *serial, way_origin_t *out)
{
    if (!serial || !out || *serial >= OS64_DOM_HOST_TOKEN_BIT - 1) return false;
    *out = (way_origin_t){.opaque=true, .id=++*serial};
    return true;
}

/* The host tokens issued so far (frames.h, os64_dom_host_opaque_origin),
 * counted without the bit; read by binding_origin_valid, so a binding is
 * made only with one that was issued. */
static uint64_t s_host_tokens;

bool os64_dom_host_opaque_origin(way_origin_t *out)
{
    if (!out) return false;
    uint64_t seen = __atomic_load_n(&s_host_tokens, __ATOMIC_RELAXED);
    do {
        if (seen >= OS64_DOM_HOST_TOKEN_BIT - 1) return false;
    } while (!__atomic_compare_exchange_n(&s_host_tokens, &seen, seen + 1, true, __ATOMIC_RELAXED,
                                          __ATOMIC_RELAXED));
    *out = (way_origin_t){.opaque = true, .id = OS64_DOM_HOST_TOKEN_BIT | (seen + 1)};
    return true;
}

static bool host_token_issued(uint64_t id)
{
    uint64_t serial = id & ~OS64_DOM_HOST_TOKEN_BIT;
    return (id & OS64_DOM_HOST_TOKEN_BIT) && serial != 0 &&
        serial <= __atomic_load_n(&s_host_tokens, __ATOMIC_RELAXED);
}

bool d_cluster_opaque_origin(os64_dom_cluster_t *cluster, way_origin_t *out)
{
    return cluster && !cluster->poisoned && !cluster->drained &&
        d_next_opaque_origin(&cluster->opaque_origin_serial, out);
}

void d_sandbox_refused(os64_dom_t *dom, uint32_t flag, const char *sentence)
{
    if (dom->sandbox_told & flag) return;
    dom->sandbox_told |= flag;
    /* As every host hook is called: a retired binding tells nothing, and a
     * host calling back in from the hook is refused as re-entrant. */
    if (dom->options.sandbox_refused != NULL && d_provider_enter(dom)) {
        dom->options.sandbox_refused(dom->options.host_opaque, sentence);
        d_provider_leave(dom);
    }
}

/* Whether `origin` may be a binding's, made with sandbox word `sandbox`. A
 * document whose word refuses it an origin (WAY_SANDBOX_ORIGIN) has an
 * opaque one, whichever path makes it (IFRAME.md § Sandbox, invariant 2). An
 * opaque one is a token the cluster issued or a host token issued. */
static bool binding_origin_valid(const os64_dom_cluster_t *cluster, const way_origin_t *origin, uint32_t sandbox)
{
    if (!origin) return false;
    if ((sandbox & WAY_SANDBOX_ORIGIN) && !origin->opaque) return false;
    if (origin->opaque)
        return origin->id && (origin->id <= cluster->opaque_origin_serial || host_token_issued(origin->id)) &&
            !origin->scheme[0] && !origin->host[0] && !origin->port;
    if (origin->id || origin->file || !os64_memchr(origin->scheme, 0, sizeof(origin->scheme)) ||
        !os64_memchr(origin->host, 0, sizeof(origin->host))) return false;
    /* Round-trip a tuple through the shared parser before ownership changes.
     * Invalid/noncanonical input and parser allocation refusal grant no origin. */
    char text[OS64_URL_SCHEME_MAX + OS64_URL_HOST_MAX + 32];
    way_origin_t parsed;
    if (!way_origin_serialize(origin, text, sizeof(text))) return false;
    way_origin_of(text, 0, &parsed);
    return !parsed.opaque && way_origin_same(origin, &parsed);
}

static os64_dom_admission_t create_in_realm_with_origin(os64_dom_cluster_t *cluster,
    os64_js_realm_t *realm, os64_html_document_t *document, os64_page_state_t *state,
    const os64_dom_options_t *options, const way_origin_t *origin,
    const os64_dom_web_audio_provider_t *provider, const os64_dom_audio_live_t *live,
    os64_js_outcome_t *outcome)
{
    os64_dom_admission_t admission = {0};
    if (!outcome) return admission;
    if (!cluster || !binding_origin_valid(cluster, origin, options ? options->sandbox : 0) ||
        !audio_tables_valid(provider, live)) {
        /* The engine is asked first, as create_binding would: an outcome a
         * running call is using is refused and never written. */
        os64_js_status_t status = os64_js_quiescent(cluster ? cluster->runtime : NULL, OS64_JS_ABI_ID, outcome);
        if (status == OS64_JS_OK) outcome->status = OS64_JS_BAD_ARGUMENT;
        return admission;
    }
    admission.binding = create_binding(cluster->runtime, realm, document, state,
        options, outcome, cluster, &admission.consumed, false, origin, provider, live, NULL);
    return admission;
}

os64_dom_admission_t d_create_in_realm_with_origin(os64_dom_cluster_t *cluster,
    os64_js_realm_t *realm, os64_html_document_t *document, os64_page_state_t *state,
    const os64_dom_options_t *options, const way_origin_t *origin, os64_js_outcome_t *outcome)
{
    return create_in_realm_with_origin(cluster, realm, document, state, options, origin, NULL, NULL, outcome);
}

bool os64_dom_cluster_opaque_origin(os64_dom_cluster_t *cluster, way_origin_t *out)
{
    return d_cluster_opaque_origin(cluster, out);
}

bool os64_dom_cluster_opaque_origin_for(os64_dom_cluster_t *cluster, const way_origin_t *of, way_origin_t *out)
{
    way_origin_t token;
    if (!of || !d_cluster_opaque_origin(cluster, &token)) return false;
    token.file = of->opaque && of->file;
    *out = token;
    return true;
}

os64_dom_admission_t os64_dom_create_in_realm_with_origin(os64_dom_cluster_t *cluster,
    os64_js_realm_t *realm, os64_html_document_t *document, os64_page_state_t *state,
    const os64_dom_options_t *options, const way_origin_t *origin, os64_js_outcome_t *outcome)
{
    return d_create_in_realm_with_origin(cluster, realm, document, state, options, origin, outcome);
}

os64_dom_admission_t os64_dom_create_in_realm_with_origin_and_audio(os64_dom_cluster_t *cluster,
    os64_js_realm_t *realm, os64_html_document_t *document, os64_page_state_t *state,
    const os64_dom_options_t *options, const way_origin_t *origin,
    const os64_dom_web_audio_provider_t *provider, const os64_dom_audio_live_t *live,
    os64_js_outcome_t *outcome)
{
    return create_in_realm_with_origin(cluster, realm, document, state, options, origin, provider, live, outcome);
}

static os64_js_status_t recovery_prepare_native(void *, const os64_js_recovery_token_t *,
    const os64_js_failure_record_t *, int64_t *);

static os64_dom_cluster_t *cluster_allocate(const os64_dom_cluster_limits_t *limits,
    os64_js_outcome_t *outcome)
{
    if (!limits || limits->dom_bytes < sizeof(os64_dom_cluster_t)) {
        outcome->status = OS64_JS_BAD_ARGUMENT;
        return NULL;
    }
    os64_dom_cluster_t *cluster = os64_calloc(1, sizeof(*cluster));
    if (!cluster) { outcome->status = OS64_JS_HOST_FAILURE; return NULL; }
    cluster->limits = *limits;
    cluster->bytes = sizeof(*cluster);
    cluster->html = os64_html_group_create(limits->html_bytes);
    cluster->page = os64_page_state_group_create(limits->page_bytes);
    if (!cluster->html || !cluster->page) {
        outcome->status = OS64_JS_HOST_FAILURE;
        os64_page_state_group_free(cluster->page);
        os64_html_group_free(cluster->html);
        os64_free(cluster);
        return NULL;
    }
    return cluster;
}

static bool cluster_register(os64_dom_cluster_t *cluster, os64_js_realm_t *primary,
    JSContext *ctx, os64_js_outcome_t *outcome)
{
    if (os64_js_realm_task_begin(primary, OS64_JS_ABI_ID, "DOM cluster", outcome) != OS64_JS_OK) return false;
    /* Registration claims this runtime without using libjs's opaque slots
     * or storing a native pointer in an engine object. */
    const JSClassDef definition = {.class_name = "DOMCluster"};
    int registered = JS_NewClass(JS_GetRuntime(ctx), os64_js_class_id(&cluster_slot), &definition);
    if (os64_js_task_end(cluster->runtime, OS64_JS_ABI_ID, outcome) != OS64_JS_OK) return false;
    if (registered < 0) { outcome->status = OS64_JS_HOST_FAILURE; return false; }
    return true;
}

os64_dom_cluster_t *os64_dom_cluster_create(os64_js_runtime_t *runtime,
    const os64_dom_cluster_limits_t *limits, os64_js_outcome_t *outcome)
{
    if (!outcome) return NULL;
    os64_js_realm_t *primary = os64_js_primary_realm(runtime, OS64_JS_ABI_ID, outcome);
    JSContext *ctx = os64_js_realm_context(primary, OS64_JS_ABI_ID, outcome);
    if (!ctx) return NULL;
    JSRuntime *engine = JS_GetRuntime(ctx);
    if (!limits || limits->dom_bytes < sizeof(os64_dom_cluster_t) ||
        JS_IsRegisteredClass(engine, os64_js_class_id(&cluster_slot)) ||
        JS_IsRegisteredClass(engine, os64_js_class_id(&anchor_slot))) {
        outcome->status = OS64_JS_BAD_ARGUMENT;
        return NULL;
    }
    os64_dom_cluster_t *cluster = cluster_allocate(limits, outcome);
    if (!cluster) return NULL;
    cluster->runtime = runtime;
    if (cluster_register(cluster, primary, ctx, outcome)) return cluster;
    os64_page_state_group_free(cluster->page);
    os64_html_group_free(cluster->html);
    os64_free(cluster);
    return NULL;
}

os64_dom_cluster_t *os64_dom_cluster_create_with_recovery(const os64_js_config_t *config,
    os64_js_teardown_policy_t policy, const char *caller_abi,
    const os64_dom_cluster_limits_t *limits, os64_js_runtime_t **runtime, os64_js_outcome_t *outcome)
{
    if (runtime) *runtime = NULL;
    if (!outcome) return NULL;
    os64_memset(outcome, 0, sizeof(*outcome));
    if (!runtime) { outcome->status = OS64_JS_BAD_ARGUMENT; return NULL; }
    os64_dom_cluster_t *cluster = cluster_allocate(limits, outcome);
    if (!cluster) return NULL;
    os64_js_recovery_host_t host = {.opaque=cluster, .prepare=recovery_prepare_native};
    if (os64_js_create_with_child_recovery(config, policy, caller_abi, &host, runtime, outcome) != OS64_JS_OK)
        goto fail;
    cluster->runtime = *runtime;
    cluster->recovery_enabled = true;
    os64_js_realm_t *primary = os64_js_primary_realm(*runtime, OS64_JS_ABI_ID, outcome);
    JSContext *ctx = os64_js_realm_context(primary, OS64_JS_ABI_ID, outcome);
    if (ctx && cluster_register(cluster, primary, ctx, outcome)) return cluster;
    os64_js_destroy(*runtime);
    *runtime = NULL;
fail:
    os64_page_state_group_free(cluster->page);
    os64_html_group_free(cluster->html);
    os64_free(cluster);
    return NULL;
}

os64_dom_cluster_t *os64_dom_cluster_create_with_timer_settings(os64_js_runtime_t *runtime,
    const os64_dom_cluster_limits_t *limits, os64_js_outcome_t *outcome)
{
    if (os64_js_enable_host_settings(runtime, OS64_JS_ABI_ID, outcome) != OS64_JS_OK) return NULL;
    os64_dom_cluster_t *cluster = os64_dom_cluster_create(runtime, limits, outcome);
    if (cluster) cluster->timer_settings = true;
    return cluster;
}

os64_dom_cluster_t *os64_dom_cluster_create_with_listener_settings(os64_js_runtime_t *runtime,
    const os64_dom_cluster_limits_t *limits, os64_js_outcome_t *outcome)
{
    os64_dom_cluster_t *cluster = os64_dom_cluster_create_with_timer_settings(runtime, limits, outcome);
    if (cluster) cluster->listener_settings = true;
    return cluster;
}

os64_dom_cluster_t *os64_dom_cluster_create_with_scheduled_settings(os64_js_runtime_t *runtime,
    const os64_dom_cluster_limits_t *limits, os64_js_outcome_t *outcome)
{
    os64_dom_cluster_t *cluster = os64_dom_cluster_create_with_listener_settings(runtime, limits, outcome);
    if (cluster) cluster->scheduled_settings = true;
    return cluster;
}

os64_dom_cluster_t *os64_dom_cluster_create_with_handler_settings(os64_js_runtime_t *runtime,
    const os64_dom_cluster_limits_t *limits, os64_js_outcome_t *outcome)
{
    os64_dom_cluster_t *cluster = os64_dom_cluster_create_with_scheduled_settings(runtime, limits, outcome);
    if (cluster) cluster->handler_settings = true;
    return cluster;
}

os64_dom_cluster_t *os64_dom_cluster_create_with_observer_settings(os64_js_runtime_t *runtime,
    const os64_dom_cluster_limits_t *limits, os64_js_outcome_t *outcome)
{
    os64_dom_cluster_t *cluster = os64_dom_cluster_create_with_handler_settings(runtime, limits, outcome);
    if (cluster) cluster->observer_settings = true;
    return cluster;
}

os64_dom_cluster_t *os64_dom_cluster_create_with_custom_settings(os64_js_runtime_t *runtime,
    const os64_dom_cluster_limits_t *limits, os64_js_outcome_t *outcome)
{
    os64_dom_cluster_t *cluster = os64_dom_cluster_create_with_observer_settings(runtime, limits, outcome);
    if (cluster) cluster->custom_settings = true;
    return cluster;
}

os64_dom_cluster_t *os64_dom_cluster_create_with_promise_settings(os64_js_runtime_t *runtime,
    const os64_dom_cluster_limits_t *limits, os64_js_outcome_t *outcome)
{
    if (os64_js_enable_promise_settings(runtime, OS64_JS_ABI_ID, outcome) != OS64_JS_OK) return NULL;
    return os64_dom_cluster_create_with_custom_settings(runtime, limits, outcome);
}

os64_dom_cluster_t *os64_dom_cluster_create_with_finalization_settings(os64_js_runtime_t *runtime,
    const os64_dom_cluster_limits_t *limits, os64_js_outcome_t *outcome)
{
    if (os64_js_enable_finalization_settings(runtime, OS64_JS_ABI_ID, outcome) != OS64_JS_OK) return NULL;
    return os64_dom_cluster_create_with_custom_settings(runtime, limits, outcome);
}

os64_dom_cluster_t *os64_dom_cluster_create_with_import_settings(os64_js_runtime_t *runtime,
    const os64_dom_cluster_limits_t *limits, os64_js_outcome_t *outcome)
{
    if (os64_js_enable_import_settings(runtime, OS64_JS_ABI_ID, outcome) != OS64_JS_OK) return NULL;
    return os64_dom_cluster_create_with_custom_settings(runtime, limits, outcome);
}

os64_dom_cluster_t *os64_dom_cluster_create_with_neutral_promise_settings(os64_js_runtime_t *runtime,
    const os64_dom_cluster_limits_t *limits, os64_js_outcome_t *outcome)
{
    if (os64_js_enable_neutral_promise_settings(runtime, OS64_JS_ABI_ID, outcome) != OS64_JS_OK) return NULL;
    return os64_dom_cluster_create_with_custom_settings(runtime, limits, outcome);
}

os64_dom_cluster_t *os64_dom_cluster_create_with_synchronous_settings(os64_js_runtime_t *runtime,
    const os64_dom_cluster_limits_t *limits, os64_js_outcome_t *outcome)
{
    os64_dom_cluster_t *cluster = os64_dom_cluster_create_with_neutral_promise_settings(runtime, limits, outcome);
    if (cluster) cluster->synchronous_settings = true;
    return cluster;
}

os64_dom_cluster_t *os64_dom_cluster_create_with_stream_callback_settings(os64_js_runtime_t *runtime,
    const os64_dom_cluster_limits_t *limits, os64_js_outcome_t *outcome)
{
    os64_dom_cluster_t *cluster = os64_dom_cluster_create_with_synchronous_settings(runtime, limits, outcome);
    if (cluster) cluster->stream_callback_settings = true;
    return cluster;
}

os64_dom_cluster_t *os64_dom_cluster_create_with_finalization_tasks(os64_js_runtime_t *runtime,
    const os64_dom_cluster_limits_t *limits, os64_js_outcome_t *outcome)
{
    if (os64_js_enable_finalization_tasks(runtime, OS64_JS_ABI_ID, outcome) != OS64_JS_OK) return NULL;
    return os64_dom_cluster_create_with_stream_callback_settings(runtime, limits, outcome);
}

os64_dom_cluster_t *os64_dom_cluster_create_with_browser_jobs(os64_js_runtime_t *runtime,
    const os64_dom_cluster_limits_t *limits, os64_js_outcome_t *outcome)
{
    if (os64_js_enable_browser_jobs(runtime, OS64_JS_ABI_ID, outcome) != OS64_JS_OK) return NULL;
    return os64_dom_cluster_create_with_stream_callback_settings(runtime, limits, outcome);
}

static JSValue import_base(JSContext *ctx, void *opaque)
{
    os64_dom_t *dom = opaque;
    /* A retired window imports nothing: its import() is refused, as a
     * live one's whose service has gone is. A refusal, so no quiet act
     * (d_owner_look); a live window's base is read under the borrow. */
    d_owner_t owner = d_owner_look(dom, ctx);
    if (owner.is == D_OWNER_LIVE) owner = d_owner_borrow(dom, ctx);
    if (owner.is == D_OWNER_INERT) return d_error(ctx, "InvalidStateError", "The document is no longer active");
    if (owner.is != D_OWNER_LIVE) return JS_EXCEPTION;
    /* A worker's base URL is its own: it has no document to give a <base>. */
    JSValue result = d_is_worker(dom) ? JS_NewString(ctx, dom->url != NULL ? dom->url : "about:blank")
                                      : d_base_uri(dom, ctx, dom->document->document);
    d_provider_leave(dom);
    return result;
}

/* A DEDICATED WORKER'S GLOBAL (WORKERS.md § The binding): the anchor, the
 * worker's URL, the worker floor (events and timers) and the modern rows
 * exposed to workers, then WorkerGlobalScope's members moved from the
 * global to its prototype (worker.c). No document, node, window member or
 * style: nothing installed here reads `document`, which is NULL. */
static int install_worker_binding(os64_dom_t *dom, JSContext *ctx)
{
    const JSClassDef anchor_definition = {.class_name = "DOMBinding", .finalizer = clear_opaque};
    if (!JS_IsRegisteredClass(dom->engine, dom->anchor_class) &&
        JS_NewClass(dom->engine, dom->anchor_class, &anchor_definition) < 0) return -1;
    JSValue anchor = JS_NewObjectClass(ctx, dom->anchor_class);
    if (JS_IsException(anchor)) return -1;
    JS_SetOpaque(anchor, dom);
    dom->anchor = d_retain(dom, ctx, anchor);
    if (dom->anchor == NULL) return -1;
    JS_SetClassProto(ctx, dom->anchor_class, JS_DupValue(ctx, dom->anchor->value));
    size_t size = os64_strlen(dom->options.url) + 1;
    dom->url = d_alloc(dom, size);
    if (dom->url == NULL) return -1;
    os64_memcpy(dom->url, dom->options.url, size);
    dom->options.url = NULL;
    JSValue global = JS_GetGlobalObject(ctx);
    if (JS_IsException(global)) return -1;
    int installed = d_event_install(dom, ctx, global);
    if (installed >= 0) installed = d_timer_install(dom, ctx, global);
    if (installed >= 0) installed = d_modern_install(dom, ctx, global);
    if (installed >= 0) installed = d_worker_scope_settle(dom, ctx, global);
    JS_FreeValue(ctx, global);
    if (installed < 0 || !d_report_host(dom)) return -1;
    os64_js_outcome_t out;
    if (os64_js_realm_set_import_base(dom->realm, OS64_JS_ABI_ID, import_base, dom, &out) != OS64_JS_OK)
        return -1;
    d_report_addresses(dom, ctx);
    return 0;
}

/* Trusted bootstrap: install interfaces and private algorithms, without
 * exposing the candidate or invoking author code. */
static int install_binding(os64_dom_t *dom, JSContext *ctx)
{
    if (d_is_worker(dom)) return install_worker_binding(dom, ctx);
    os64_dom_options_t selected = dom->options;
    os64_html_document_t *document = dom->document;
    os64_dom_cluster_t *cluster = dom->cluster;
    const JSClassDef anchor_definition = {.class_name = "DOMBinding", .finalizer = clear_opaque};
    const JSClassDef node_definition = {.class_name = "Node", .finalizer = clear_opaque, .gc_mark = d_node_mark,
                                        .exotic = &d_node_exotic};
    const JSClassDef style_definition = {
        .class_name = "CSSStyleDeclaration", .finalizer = d_view_class_finalize, .gc_mark = d_view_class_mark, .exotic = &d_style_exotic
    };
    const JSClassDef token_definition = {
        .class_name = "DOMTokenList", .finalizer = d_view_class_finalize, .gc_mark = d_view_class_mark, .exotic = &d_token_exotic
    };
    const JSClassDef map_definition = {
        .class_name = "DOMStringMap", .finalizer = d_view_class_finalize, .gc_mark = d_view_class_mark, .exotic = &d_map_exotic
    };
    const JSClassDef collection_definition = {
        .class_name = "HTMLCollection", .finalizer = d_query_finalize, .gc_mark = d_query_mark,
        .exotic = &d_collection_exotic
    };
    if ((!JS_IsRegisteredClass(dom->engine, dom->anchor_class) && JS_NewClass(dom->engine, dom->anchor_class, &anchor_definition) < 0) ||
        (!JS_IsRegisteredClass(dom->engine, dom->node_class) && JS_NewClass(dom->engine, dom->node_class, &node_definition) < 0) ||
        (!JS_IsRegisteredClass(dom->engine, dom->collection_class) && JS_NewClass(dom->engine, dom->collection_class, &collection_definition) < 0) ||
        (!JS_IsRegisteredClass(dom->engine, dom->style_class) && JS_NewClass(dom->engine, dom->style_class, &style_definition) < 0) ||
        (!JS_IsRegisteredClass(dom->engine, dom->token_class) && JS_NewClass(dom->engine, dom->token_class, &token_definition) < 0) ||
        (!JS_IsRegisteredClass(dom->engine, dom->map_class) && JS_NewClass(dom->engine, dom->map_class, &map_definition) < 0)) goto fail;
    JSValue anchor = JS_NewObjectClass(ctx, dom->anchor_class);
    if (JS_IsException(anchor)) goto fail;
    JS_SetOpaque(anchor, dom);
    dom->anchor = d_retain(dom, ctx, anchor);
    if (dom->anchor == NULL) goto fail;
    /* The anchor is also its own class's prototype in this context, where
     * no page reaches it: that is how a function made without data finds
     * its binding (d_binding). */
    JS_SetClassProto(ctx, dom->anchor_class, JS_DupValue(ctx, dom->anchor->value));
    JSValue guard = JS_NewObject(ctx);
    if (JS_IsException(guard)) goto fail;
    if (JS_PreventExtensions(ctx, guard) < 0) { JS_FreeValue(ctx, guard); goto fail; }
    dom->index_guard = d_retain(dom, ctx, guard);
    if (dom->index_guard == NULL) goto fail;
    if (d_document_templates(dom, ctx, document->document) < 0 || d_node_install(dom, ctx) < 0) goto fail;
    JSValue collection_prototype = JS_NewObject(ctx);
    if (JS_IsException(collection_prototype)) goto fail;
    if (d_collection_install(dom, ctx, collection_prototype) < 0) {
        JS_FreeValue(ctx, collection_prototype);
        goto fail;
    }
    JS_SetClassProto(ctx, dom->collection_class, collection_prototype);
    if (d_static_list_install(dom, ctx) < 0 || d_mixin_install(dom, ctx) < 0) goto fail;
    if (selected.modern || cluster) {
        d_mutation_register(dom, &dom->focus_mutations, d_focus_changed);
        d_mutation_start(dom);
        d_metas_first(dom);
        d_focus_gather(dom);
    }
    if (selected.url != NULL) {
        size_t size = os64_strlen(selected.url) + 1;
        dom->url = d_alloc(dom, size);
        if (dom->url == NULL) goto fail;
        os64_memcpy(dom->url, selected.url, size);
    }
    if (selected.base_url != NULL) {
        size_t size = os64_strlen(selected.base_url) + 1;
        dom->base_url = d_alloc(dom, size);
        if (dom->base_url == NULL) goto fail;
        os64_memcpy(dom->base_url, selected.base_url, size);
    }
    /* The page's address and fallback base are the binding's own copies
     * from here on, and so is its referrer (document.c). */
    dom->options.url = dom->options.base_url = NULL;
    if (d_document_setup(dom) < 0) goto fail;
    JSValue global = JS_GetGlobalObject(ctx);
    if (JS_IsException(global)) goto fail;
    /* The document's wrapper is made now and held by `document`'s getter:
     * the wrapper table keeps one wrapper per node for the page's life, so
     * the one made here is the one every read answers. */
    JSValue doc = d_wrap(dom, ctx, document->document);
    int installed = JS_IsException(doc) ? -1 : unforgeable_window(dom, ctx, global);
    if (installed >= 0) installed = d_held_getter(dom, ctx, global, "document", doc, JS_PROP_ENUMERABLE);
    JS_FreeValue(ctx, doc);
    /* The window is its own self and frames (HTML § Window), both
     * [Replaceable], so a page may assign over them. Its top, parent and
     * length are its browsing context's answers, asked as P1-W's members
     * are (browsing.c, d_browsing_classic): for a window with no frames,
     * itself, itself and 0. */
    if (installed >= 0) installed = dom->binding_origin
        ? d_accessor(dom, ctx, global, "self", window_alias, 1, true)
        : JS_DefinePropertyValueStr(ctx, global, "self", JS_DupValue(ctx, global), JS_PROP_C_W_E);
    if (installed >= 0) installed = dom->binding_origin
        ? d_accessor(dom, ctx, global, "frames", window_alias, 2, true)
        : JS_DefinePropertyValueStr(ctx, global, "frames", JS_DupValue(ctx, global), JS_PROP_C_W_E);
    if (installed >= 0) installed = d_browsing_classic(dom, ctx, global);
    if (installed >= 0) installed = d_method(dom, ctx, global, "alert", dialog, 0, 0);
    if (installed >= 0) installed = d_method(dom, ctx, global, "confirm", dialog, 0, 1);
    if (installed >= 0) installed = d_method(dom, ctx, global, "prompt", dialog, 0, 2);
    if (installed >= 0) installed = d_event_install(dom, ctx, global);
    if (installed >= 0) installed = d_timer_install(dom, ctx, global);
    if (installed >= 0) installed = d_window_install(dom, ctx, global);
    if (installed >= 0) installed = d_modern_install(dom, ctx, global);
    if (installed >= 0) installed = d_event_document_install(dom, ctx);
    if (installed >= 0) installed = d_location_exotic_install(dom, ctx, global);
    if (installed >= 0) installed = d_window_open_install(dom, ctx, global);
    JS_FreeValue(ctx, global);
    if (installed < 0 || !d_report_host(dom)) goto fail;
    /* Publish the base provider and the stacks' addresses after fallible
     * installation: a failed standalone binding can free its shell before the
     * engine. Successful shells stay alive until engine destruction, and
     * closed/retired bindings refuse the callbacks. */
    os64_js_outcome_t out;
    if (os64_js_realm_set_import_base(dom->realm, OS64_JS_ABI_ID, import_base, dom, &out) != OS64_JS_OK)
        goto fail;
    d_report_addresses(dom, ctx);
    /* From here a named lookup is the page's, and may build the name index. */
    dom->window_index_open = true;
    return 0;
fail:
    return -1;
}

static os64_dom_t *allocate_binding(os64_js_runtime_t *runtime, os64_js_realm_t *realm,
    JSContext *ctx, os64_html_document_t *document, os64_page_state_t *state,
    os64_dom_options_t selected, os64_dom_cluster_t *cluster, os64_js_outcome_t *outcome)
{
    os64_dom_t *dom = os64_calloc(1, sizeof(*dom));
    if (dom == NULL) { outcome->status = OS64_JS_HOST_FAILURE; return NULL; }
    /* A pass holds nothing of libjs's, so the failure paths that free the
     * binding unopened or open need no close. */
    os64_js_outcome_t opened;
    if (os64_js_query_open(runtime, OS64_JS_ABI_ID, &dom->query, &opened) != OS64_JS_OK) {
        os64_free(dom);
        *outcome = opened;
        return NULL;
    }
    dom->runtime = runtime;
    dom->realm = realm;
    dom->cluster = cluster;
    dom->wa_borrowed_floor = UINT64_MAX;
    /* A cluster member can adopt targets whose effects predate its admission. */
    dom->wa_index_stale = true;
    dom->observers = cluster ? cluster->observers : NULL;
    dom->engine = JS_GetRuntime(ctx);
    dom->document = document;
    dom->state = state;
    dom->options = selected;
    /* Worked out here, once: d_document_origin is asked on every storage
     * and cookie access, and must parse nothing there. With no memory for
     * the parse the binding is refused as with none for its header. */
    if (!d_address_origin(selected.url, &dom->address_origin)) {
        os64_free(dom);
        outcome->status = OS64_JS_HOST_FAILURE;
        return NULL;
    }
    dom->focus_chain = (DStateChain)D_FOCUS_CHAIN;
    dom->pointer.hover = (DStateChain)D_HOVER_CHAIN;
    dom->pointer.active = (DStateChain)D_ACTIVE_CHAIN;
    dom->bytes = sizeof(*dom);
    dom->memory[OS64_DOM_MEM_OTHER] = (os64_dom_mem_t){sizeof(*dom), 1, 1};
    dom->anchor_class = os64_js_class_id(&anchor_slot);
    dom->node_class = os64_js_class_id(&node_slot);
    dom->collection_class = os64_js_class_id(&collection_slot);
    dom->style_class = os64_js_class_id(&style_slot);
    dom->token_class = os64_js_class_id(&token_slot);
    dom->map_class = os64_js_class_id(&map_slot);
    d_policies_take(dom, way_csp_hold(selected.policies));
    dom->trusted_asks = dom->trusted_asks || selected.policies_asked;
    dom->options.policies = NULL;
    dom->referrer_policy = way_policy_or(selected.referrer_policy, WAY_POLICY_UNSAID);
    return dom;
}

/* A binding allocated and never made: its storage and its one hold. */
static void unmade_free(os64_dom_t *dom)
{
    way_csp_release(dom->policies);
    os64_free(dom);
}

static os64_dom_t *create_binding(os64_js_runtime_t *runtime, os64_js_realm_t *realm,
                              os64_html_document_t *document, os64_page_state_t *state,
                              const os64_dom_options_t *options, os64_js_outcome_t *outcome,
                              os64_dom_cluster_t *cluster, bool *consumed, bool browser_jobs, const way_origin_t *origin,
                              const os64_dom_web_audio_provider_t *web_audio, const os64_dom_audio_live_t *live,
                              const os64_dom_worker_settings_t *worker)
{
    if (outcome == NULL) return NULL;
    JSContext *ctx = os64_js_realm_context(realm, OS64_JS_ABI_ID, outcome);
    if (ctx == NULL) return NULL;
    if (os64_js_realm_from_context(runtime, ctx, OS64_JS_ABI_ID, outcome) != realm) return NULL;
    /* A worker's binding stands alone with no document (dom/workers.h). */
    if (worker != NULL ? document != NULL || state != NULL || cluster != NULL
                       : document == NULL || state == NULL || os64_page_state_document(state) != document) {
        outcome->status = OS64_JS_BAD_ARGUMENT;
        return NULL;
    }
    if (cluster) {
        if (cluster->poisoned || cluster->drained || cluster->count == D_REALMS) {
            outcome->status = OS64_JS_BAD_ARGUMENT;
            return NULL;
        }
        for (size_t i = 0; i < cluster->count; ++i)
            if (cluster->members[i]->realm == realm) {
                outcome->status = OS64_JS_BAD_ARGUMENT;
                return NULL;
            }
        if (os64_html_group_check(cluster->html, document) != OS64_HTML_OK ||
            !os64_page_state_group_check(cluster->page, state) ||
            sizeof(os64_dom_t) + (origin ? sizeof(DBlock) + sizeof(*origin) : 0) >
                cluster->limits.dom_bytes - cluster->bytes) {
            outcome->status = OS64_JS_HOST_FAILURE;
            return NULL;
        }
    } else if (JS_IsRegisteredClass(JS_GetRuntime(ctx), os64_js_class_id(&anchor_slot)) ||
               JS_IsRegisteredClass(JS_GetRuntime(ctx), os64_js_class_id(&cluster_slot))) {
        outcome->status = OS64_JS_BAD_ARGUMENT;
        return NULL;
    }
    os64_dom_options_t selected = options != NULL ? *options : os64_dom_default_options();
    if (selected.max_bytes < sizeof(os64_dom_t)) {
        outcome->status = OS64_JS_HOST_FAILURE;
        return NULL;
    }
    /* A document refused an origin is given an opaque one; with none given
     * it would answer its address's tuple. */
    if ((selected.sandbox & WAY_SANDBOX_ORIGIN) && (!origin || !origin->opaque)) {
        outcome->status = OS64_JS_BAD_ARGUMENT;
        return NULL;
    }
    os64_dom_t *dom = allocate_binding(runtime, realm, ctx, document, state, selected, cluster, outcome);
    if (!dom) return NULL;
    dom->kind = worker != NULL ? D_KIND_WORKER : D_KIND_WINDOW;
    if (worker != NULL) {
        dom->worker_link = worker->link;
        dom->worker_secure = worker->secure;
    }
    if (worker != NULL && worker->name_length != 0) {
        dom->worker_name = d_alloc(dom, worker->name_length);
        if (dom->worker_name == NULL) {
            unmade_free(dom);
            outcome->status = OS64_JS_HOST_FAILURE;
            return NULL;
        }
        os64_memcpy(dom->worker_name, worker->name, worker->name_length);
        dom->worker_name_length = worker->name_length;
    }
    dom->browser_jobs = browser_jobs;
    if (web_audio) dom->web_audio = *web_audio;
    dom->audio_live = live;
    if (origin) {
        dom->binding_origin = d_alloc(dom, sizeof(*origin));
        if (!dom->binding_origin) {
            unmade_free(dom);
            outcome->status = OS64_JS_HOST_FAILURE;
            return NULL;
        }
        *dom->binding_origin = *origin;
    }
    if (cluster) {
        /* Both ledgers were preflighted and no script has run since then.
         * Admission itself allocates nothing; ownership changes as one pair. */
        if (os64_js_realm_task_begin(realm, OS64_JS_ABI_ID, "DOM installation", outcome) != OS64_JS_OK) {
            d_free(dom, dom->binding_origin);
            unmade_free(dom);
            return NULL;
        }
        if (os64_html_group_add(cluster->html, document, (uint8_t)cluster->count) != OS64_HTML_OK ||
            !os64_page_state_group_add(cluster->page, state))
            os64_exit((int32_t)OS64_PAGE_FATAL_EXIT);
        dom->script_window = (uint32_t)cluster->count;
        cluster->members[cluster->count++] = dom;
        cluster->bytes += sizeof(*dom);
        *consumed = true;
    }
    if (browser_jobs && os64_js_realm_task_begin(realm, OS64_JS_ABI_ID, "DOM installation", outcome) != OS64_JS_OK) {
        d_free(dom, dom->worker_name);
        unmade_free(dom);
        return NULL;
    }
    if (install_binding(dom, ctx) < 0) goto fail;
    if (browser_jobs) {
        if (os64_js_task_end(runtime, OS64_JS_ABI_ID, outcome) != OS64_JS_OK) goto standalone_cleanup;
    }
    if (cluster) {
        if (os64_js_task_end(runtime, OS64_JS_ABI_ID, outcome) != OS64_JS_OK) {
            cluster->poisoned = true;
            os64_dom_cluster_drain(cluster);
            return NULL;
        }
    }
    outcome->status = OS64_JS_OK;
    return dom;
fail:
    if (cluster) {
        construction_error(ctx, outcome);
        os64_js_outcome_t ended;
        os64_js_status_t status = os64_js_task_end(runtime, OS64_JS_ABI_ID, &ended);
        if (status != OS64_JS_OK) *outcome = ended;
        cluster->poisoned = true;
        os64_dom_cluster_drain(cluster);
        return NULL;
    }
    /* Partially installed functions may outlive construction. Clear their
     * anchor before releasing native storage; the host retires this runtime.
     * Only the binding's own classes carry an opaque slot: JS_SetOpaque writes
     * any object's union, and the registry also holds engine functions. */
    construction_error(ctx, outcome);
    if (browser_jobs) {
        os64_js_outcome_t ended;
        os64_js_status_t status = os64_js_task_end(runtime, OS64_JS_ABI_ID, &ended);
        if (status != OS64_JS_OK) *outcome = ended;
    }
standalone_cleanup:
    for (DValue *entry = dom->values; entry != NULL; entry = entry->next) {
        JSClassID id = JS_GetClassID(entry->value);
        if (id == dom->anchor_class || id == dom->node_class || id == dom->collection_class ||
            id == dom->style_class || id == dom->token_class || id == dom->map_class)
            JS_SetOpaque(entry->value, NULL);
    }
    os64_dom_drain(dom);
    os64_dom_free(dom);
    return NULL;
}

struct way_csp_list *os64_dom_policies(const os64_dom_t *dom)
{
    return dom ? dom->policies : NULL;
}

os64_js_status_t os64_dom_depart(os64_dom_t *dom, os64_js_outcome_t *outcome)
{
    return os64_js_realm_retire(dom ? dom->realm : NULL, OS64_JS_ABI_ID, outcome);
}

static bool departure_busy(const os64_dom_t *dom)
{
    if (dom->closed) return false;
    return dom->departure_finishing || dom->dispatching || dom->current_event ||
        dom->animation_running || dom->wa_running || dom->idle_running ||
        dom->pointer.running || dom->pointer.canceling || dom->pointer.draining ||
        dom->clicking || dom->submitting || d_custom_busy(dom) || d_observers_busy(dom) ||
        d_intersections_busy(dom) || d_resizes_busy(dom);
}

static void departure_detach(os64_dom_t *dom)
{
    /* The arena may go before the binding does. A removed frame's realm
     * still runs its promise jobs until its cluster drains, but a writer
     * opened again asks the owner's door, which a departed binding never
     * passes (implementation.c writer_admit), and an observation is
     * counted no more once frame_observing_released is set, so nothing
     * reopens what this closes. */
    d_writers_abandon(dom);
    d_observing_release(dom);
    /* Keep copied configuration and cached values; none of these host
     * callbacks or opaque pointers may outlive a successful finish. */
    dom->options.alert = NULL;
    dom->options.alert_opaque = NULL;
    dom->options.now_ms = NULL;
    dom->options.now_us = NULL;
    dom->options.script_connected = NULL;
    dom->options.script_ran = NULL;
    dom->options.activate = NULL;
    dom->options.follow = NULL;
    dom->options.write = NULL;
    dom->options.reopen = NULL;
    dom->options.timing = NULL;
    dom->options.zoom = NULL;
    dom->options.broken = NULL;
    dom->options.refused = NULL;
    dom->options.sandbox_refused = NULL;
    dom->options.unload_refused = NULL;
    dom->options.failed = NULL;
    dom->options.entropy = NULL;
    dom->options.focus = NULL;
    dom->options.commit = NULL;
    dom->options.host_opaque = NULL;
    os64_memset(&dom->image_provider, 0, sizeof(dom->image_provider));
    os64_memset(&dom->media_provider, 0, sizeof(dom->media_provider));
    os64_memset(&dom->canvas_text, 0, sizeof(dom->canvas_text));
    dom->geometry = NULL; dom->geometry_opaque = NULL;
    dom->svg_hit = NULL; dom->svg_hit_opaque = NULL;
    dom->svg_measure = NULL; dom->svg_measure_opaque = NULL;
    dom->hit = NULL; dom->hit_opaque = NULL;
    dom->text_rects = NULL; dom->text_rects_opaque = NULL;
    dom->user_agent = NULL; dom->user_agent_opaque = NULL;
    os64_memset(&dom->user_activation, 0, sizeof(dom->user_activation));
    os64_memset(&dom->cookies, 0, sizeof(dom->cookies));
    os64_memset(&dom->view, 0, sizeof(dom->view));
    dom->computed = NULL; dom->computed_opaque = NULL;
    dom->text_style = NULL; dom->text_style_opaque = NULL;
    os64_memset(&dom->history_host, 0, sizeof(dom->history_host));
    dom->intersections_provider = NULL; dom->intersections_opaque = NULL;
    dom->resizes_provider = NULL; dom->resizes_opaque = NULL;
    d_member_census_detach(dom);
}

static bool child_runtime_failed(os64_js_status_t status)
{
    return status == OS64_JS_FAILED_RUNTIME || status == OS64_JS_LIMIT ||
        status == OS64_JS_CANCELLED || status == OS64_JS_HOST_FAILURE;
}

typedef struct {
    os64_dom_t *dom;
    const os64_dom_realm_birth_t *birth;
} ChildSetup;

static bool birth_valid(const os64_dom_realm_birth_t *birth)
{
    const uint32_t names = OS64_JS_OUTPUT_PRINT | OS64_JS_OUTPUT_CONSOLE;
    return (birth->output_names & ~names) == 0 && (birth->output_names == 0 || birth->output_handle >= 0) &&
           (birth->locale == NULL || birth->locale[0] != '\0');
}

/* The host's birth first: the engine takes these installs only in a realm
 * that has evaluated nothing, and the binding's installation runs settings
 * bodies that count as evaluation. Each install's refusal is in its own
 * outcome, its exception already taken: a sticky engine failure is the
 * setup's to report, anything else refuses the candidate. */
static os64_js_status_t child_install(os64_js_realm_t *realm, JSContext *ctx, void *opaque)
{
    const ChildSetup *setup = opaque;
    os64_js_outcome_t out;
    if (setup->birth->output_names != 0 &&
        os64_js_realm_install_output(realm, setup->birth->output_handle, setup->birth->output_names, &out) != OS64_JS_OK)
        return OS64_JS_ADMISSION_REFUSED;
    if (setup->birth->locale != NULL && os64_js_realm_install_intl(realm, setup->birth->locale, &out) != OS64_JS_OK)
        return OS64_JS_ADMISSION_REFUSED;
    if (install_binding(setup->dom, ctx) == 0) return OS64_JS_OK;
    return JS_HasException(ctx) ? OS64_JS_EXCEPTION : OS64_JS_ADMISSION_REFUSED;
}

/* Bootstrap creates private interfaces and wrapper records, not author
 * registrations or native tasks. Keep its shell for engine finalizers, but
 * remove its wrappers and newly created dispatchers from sibling lookup. */
static void child_abort(os64_dom_t *dom, struct DObservers *observers, struct DCustomAgent *custom)
{
    os64_dom_cluster_t *cluster = dom->cluster;
    dom->closed = true;
    d_location_exotic_drain(dom);
    d_window_proxy_drain(dom);
    d_windows_drain(dom);
    d_mutation_stop(dom);
    departure_detach(dom);
    dom->options.url = dom->options.base_url = dom->options.referrer = NULL;
    for (size_t b = 0; b < D_BUCKETS; ++b)
        for (DValue **at = &cluster->buckets[b]; *at;) {
            DValue *entry = *at;
            if (entry->dom != dom) { at = &entry->hash_next; continue; }
            *at = entry->hash_next;
            entry->hash_next = NULL;
        }
    cluster->observers = observers;
    cluster->custom_agent = custom;
    for (size_t i = 0; i < cluster->count; ++i)
        if (!cluster->members[i]->closed) cluster->members[i]->observers = observers;
    for (DValue *entry = dom->values; entry; entry = entry->next) {
        JS_FreeValueRT(dom->engine, entry->value);
        entry->value = JS_UNDEFINED;
    }
    dom->retained = 0;
    dom->installing = false;
}

/* `door` is dom/frames.h's: an origin is required, and a cluster that is
 * recovering (its execution fenced, its providers being detached) refuses
 * BUSY, since the door's child may be made with script on the stack. */
static os64_dom_child_t create_child(os64_dom_cluster_t *cluster,
    os64_html_document_t *document, os64_page_state_t *state,
    const os64_dom_options_t *options, const os64_dom_installation_t *installation,
    const way_origin_t *origin, bool door, const os64_dom_web_audio_provider_t *audio,
    os64_js_outcome_t *outcome)
{
    os64_dom_child_t child = {0};
    os64_js_runtime_t *runtime = cluster ? cluster->runtime : NULL;
    /* The engine owns active-outcome alias protection, including invalid
     * native requests made while an enclosing call borrows that outcome. */
    os64_js_status_t status = os64_js_realm_preflight(runtime, OS64_JS_ABI_ID,
        installation ? installation->engine_headroom : 1, outcome);
    if (status != OS64_JS_OK) {
        if (child_runtime_failed(status)) child.state = OS64_DOM_CHILD_RUNTIME_FAILED;
        return child;
    }
    if (!installation || !birth_valid(&installation->birth) || !audio_tables_valid(audio, NULL) ||
        cluster->poisoned || cluster->drained ||
        !document || !state || os64_page_state_document(state) != document) {
        outcome->status = OS64_JS_BAD_ARGUMENT;
        return child;
    }
    uint32_t sandbox = options ? options->sandbox : 0;
    if ((door && !origin) || (origin && !binding_origin_valid(cluster, origin, sandbox)) ||
        (!origin && (sandbox & WAY_SANDBOX_ORIGIN))) {
        outcome->status = OS64_JS_BAD_ARGUMENT;
        return child;
    }
    if (cluster->provider_borrows || (door && cluster->recovering)) { outcome->status = OS64_JS_BUSY; return child; }
    if (cluster->count == D_REALMS) { outcome->status = OS64_JS_REALM_LIMIT; return child; }
    os64_dom_options_t selected = options ? *options : os64_dom_default_options();
    if (selected.max_bytes < sizeof(os64_dom_t) ||
        sizeof(os64_dom_t) + (origin ? sizeof(DBlock) + sizeof(*origin) : 0) >
            cluster->limits.dom_bytes - cluster->bytes ||
        os64_html_group_check(cluster->html, document) != OS64_HTML_OK ||
        !os64_page_state_group_check(cluster->page, state)) {
        outcome->status = OS64_JS_ADMISSION_REFUSED;
        return child;
    }
    JSContext *ctx = os64_js_context(runtime, OS64_JS_ABI_ID, outcome);
    if (!ctx) { child.state = OS64_DOM_CHILD_RUNTIME_FAILED; return child; }
    os64_dom_t *dom = allocate_binding(runtime, NULL, ctx, document, state, selected, cluster, outcome);
    if (!dom) { outcome->status = OS64_JS_ADMISSION_REFUSED; return child; }
    if (origin) {
        dom->binding_origin = d_alloc(dom, sizeof(*origin));
        if (!dom->binding_origin) {
            unmade_free(dom);
            outcome->status = OS64_JS_ADMISSION_REFUSED;
            return child;
        }
        *dom->binding_origin = *origin;
    }
    status = os64_js_realm_stage(runtime, OS64_JS_ABI_ID, installation->engine_headroom,
                                 &child.realm, outcome);
    if (status != OS64_JS_OK) {
        d_free(dom, dom->binding_origin);
        unmade_free(dom);
        if (child_runtime_failed(status)) child.state = OS64_DOM_CHILD_RUNTIME_FAILED;
        return child;
    }
    if (audio) dom->web_audio = *audio;
    dom->realm = child.realm;
    dom->installing = true;
    dom->clock_seen_ms = installation->now_ms;
    dom->clock_seen_us = installation->now_us;
    dom->timing_seen = installation->timing;
    dom->time_origin_us = installation->timing.origin_us;
    dom->time_origin_epoch_us = installation->timing.origin_epoch_us;
    if (os64_html_group_add(cluster->html, document, (uint8_t)cluster->count) != OS64_HTML_OK ||
        !os64_page_state_group_add(cluster->page, state))
        os64_exit((int32_t)OS64_PAGE_FATAL_EXIT);
    dom->script_window = (uint32_t)cluster->count;
    cluster->members[cluster->count++] = dom;
    cluster->bytes += sizeof(*dom);
    child.binding = dom;
    child.consumed = true;
    struct DObservers *observers = cluster->observers;
    struct DCustomAgent *custom = cluster->custom_agent;
    ChildSetup setup = {dom, &installation->birth};
    status = os64_js_realm_setup(child.realm, OS64_JS_ABI_ID, child_install, &setup, outcome);
    if (status == OS64_JS_OK)
        status = os64_js_realm_activate(child.realm, OS64_JS_ABI_ID, outcome);
    if (status == OS64_JS_OK) {
        dom->installing = false;
        child.state = OS64_DOM_CHILD_ACTIVE;
    } else {
        os64_js_outcome_t retired;
        (void)os64_js_realm_retire(child.realm, OS64_JS_ABI_ID, &retired);
        child_abort(dom, observers, custom);
        child.state = child_runtime_failed(status) ? OS64_DOM_CHILD_RUNTIME_FAILED : OS64_DOM_CHILD_FAILED;
    }
    return child;
}

os64_dom_child_t os64_dom_create_child(os64_dom_cluster_t *cluster,
    os64_html_document_t *document, os64_page_state_t *state,
    const os64_dom_options_t *options, const os64_dom_installation_t *installation,
    os64_js_outcome_t *outcome)
{
    return create_child(cluster, document, state, options, installation, NULL, false, NULL, outcome);
}

os64_dom_child_t os64_dom_create_child_with_origin(os64_dom_cluster_t *cluster,
    os64_html_document_t *document, os64_page_state_t *state,
    const os64_dom_options_t *options, const os64_dom_installation_t *installation,
    const way_origin_t *origin, os64_js_outcome_t *outcome)
{
    return create_child(cluster, document, state, options, installation, origin, true, NULL, outcome);
}

os64_dom_child_t os64_dom_create_child_with_origin_and_audio(os64_dom_cluster_t *cluster,
    os64_html_document_t *document, os64_page_state_t *state,
    const os64_dom_options_t *options, const os64_dom_installation_t *installation,
    const way_origin_t *origin, const os64_dom_web_audio_provider_t *audio, os64_js_outcome_t *outcome)
{
    return create_child(cluster, document, state, options, installation, origin, true, audio, outcome);
}

os64_dom_child_t d_create_child_with_origin(os64_dom_cluster_t *cluster,
    os64_html_document_t *document, os64_page_state_t *state,
    const os64_dom_options_t *options, const os64_dom_installation_t *installation,
    const way_origin_t *origin, os64_js_outcome_t *outcome)
{
    /* The common preflight protects an outcome borrowed by a running call. */
    if (!origin) {
        os64_js_status_t status = os64_js_quiescent(cluster ? cluster->runtime : NULL,
            OS64_JS_ABI_ID, outcome);
        if (status == OS64_JS_OK) outcome->status = OS64_JS_BAD_ARGUMENT;
        return (os64_dom_child_t){0};
    }
    return create_child(cluster, document, state, options, installation, origin, false, NULL, outcome);
}

/* Quiescent activity shutdown retains exported values, registration identity
 * and layout generations; callers exclude native walks and provider loans. */
static void departure_activity_cancel(os64_dom_t *dom)
{
    d_report_drain(dom);
    d_timer_drain(dom);
    d_timer_free(dom);
    d_idle_drain(dom);
    d_idle_free(dom);
    d_animation_drain(dom);
    d_message_cancel(dom);
    d_pointer_drain(dom);
    d_web_animations_cancel(dom);
    d_custom_cancel(dom);
    d_observers_cancel(dom);
    d_intersections_cancel(dom);
    d_performance_cancel(dom);
    d_bitmap_jobs_close(dom);
    d_audio_contexts_close(dom);
    d_media_elements_cancel(dom);
    d_media_session_drain(dom);
    if (dom->subtle_queue) {
        JS_FreeValueRT(dom->engine, dom->subtle_queue->value);
        dom->subtle_queue->value = JS_UNDEFINED;
    }
    dom->subtle_head = dom->subtle_tail = 0;
    dom->subtle_drain_queued = false;
}

os64_js_status_t os64_dom_depart_finish(os64_dom_t *dom, os64_js_outcome_t *outcome)
{
    /* Query first: in particular, do not overwrite an outcome borrowed by
     * an enclosing engine call, even when a DOM precondition also fails. */
    os64_js_status_t status = os64_js_quiescent(dom ? dom->runtime : NULL, OS64_JS_ABI_ID, outcome);
    if (status != OS64_JS_OK) return status;
    if (dom->closed || (dom->cluster && (dom->cluster->poisoned || dom->cluster->drained)))
        return outcome->status = OS64_JS_FAILED_RUNTIME;
    if (!os64_js_realm_is_retired(dom->realm)) return outcome->status = OS64_JS_BAD_ARGUMENT;
    if (d_provider_busy(dom)) return outcome->status = OS64_JS_BUSY;
    if (dom->cluster) {
        if (dom->cluster->dispatching) return outcome->status = OS64_JS_BUSY;
        for (size_t i = 0; i < dom->cluster->count; ++i)
            if (departure_busy(dom->cluster->members[i])) return outcome->status = OS64_JS_BUSY;
    } else if (departure_busy(dom)) return outcome->status = OS64_JS_BUSY;
    if (dom->departure_finished) return OS64_JS_OK;
    dom->departure_finishing = true;
    /* These native callbacks still own their opaque storage. Reentrant
     * finish, including a sibling's, sees the finishing flag or their loan. */
    d_storage_drain(dom);
    d_fetch_drain(dom);
    status = os64_js_quiescent(dom->runtime, OS64_JS_ABI_ID, outcome);
    if (status != OS64_JS_OK) goto done;
    status = os64_js_realm_set_module_loader(dom->realm, OS64_JS_ABI_ID, NULL, outcome);
    if (status != OS64_JS_OK) goto done;
    status = os64_js_realm_set_import_base(dom->realm, OS64_JS_ABI_ID, NULL, NULL, outcome);
    if (status != OS64_JS_OK) goto done;
    departure_activity_cancel(dom);
    /* A departed binding is never reused, so its ports' lanes and its
     * workers end here, not with the cluster's drain, which may be a whole
     * visit away. */
    d_message_far_end(dom);
    d_workers_drain(dom);
    departure_detach(dom);
    /* The frames this document held: script stopped seeing them at the
     * departure mark (frames.c's read gate); their node holds go here, the
     * first quiescent call libdom is given. Their held blob entries too: a
     * departed document's frames are never loaded. */
    if (dom->cluster) d_context_release_frames(dom->cluster, dom);
    d_frame_blobs_release(dom);
    d_frame_policies_release(dom);
    dom->departure_finished = true;
    d_observers_member_gone(dom);
done:
    dom->departure_finishing = false;
    return status;
}

#include "browsing_context.inc"
#include "birth_load.inc"
#include "window_keep.inc"
#include "lifetime.inc"
#include "recovery.inc"

static void binding_drain(os64_dom_t *dom)
{
    if (dom == NULL || dom->closed) return;
    dom->closed = true;
    /* A removed frame's realm ran its promise jobs because the page kept
     * them (os64_js_realm_retire_removed); the page going, none runs. */
    if (dom->realm && os64_js_realm_is_retired(dom->realm)) {
        os64_js_outcome_t closed;
        (void)os64_js_realm_close_jobs(dom->realm, OS64_JS_ABI_ID, &closed);
    }
    d_writers_abandon(dom);
    d_observing_release(dom);
    d_observers_member_gone(dom);
    d_location_exotic_drain(dom);
    d_window_proxy_drain(dom);
    d_windows_drain(dom);
    d_mutation_stop(dom);
    /* What the page changed in its storage and has not committed goes to
     * the store before the binding is gone: the last of its commits. */
    d_storage_drain(dom);
    d_report_drain(dom);
    d_event_drain(dom);
    d_timer_drain(dom);
    d_message_drain(dom);
    d_workers_drain(dom);
    /* A binding in a cluster shares the cluster's lanes, which end with
     * the cluster; its own end here, told on links that live on. */
    if (dom->cluster == NULL) d_lanes_drain(&dom->lanes, dom);
    d_idle_drain(dom);
    d_animation_drain(dom);
    d_web_animations_drain(dom);
    d_pointer_drain(dom);
    d_observers_drain(dom);
    d_custom_drain(dom);
    d_intersections_drain(dom);
    d_resizes_drain(dom);
    d_walkers_drain(dom);
    d_ranges_drain(dom);
    d_performance_drain(dom);
    d_families_drain(dom);
    /* The media sessions are closed with the host, as the requests below. */
    d_bitmap_jobs_close(dom);
    d_audio_contexts_close(dom);
    d_media_elements_drain(dom);
    d_fullscreen_drain(dom);
    d_focus_drain(dom);
    d_media_session_drain(dom);
    /* The requests out are cancelled with the host and forgotten. */
    d_fetch_drain(dom);
    d_rules_drain(dom);
    /* The views' and collections' counts on their elements' wrappers go
     * here, not in their finalizers, which no teardown waits for. */
    for (DQuery *query = dom->queries; query != NULL; query = query->next) {
        JS_FreeValueRT(dom->engine, query->holder);
        query->holder = JS_UNDEFINED;
    }
    for (DValue *entry = dom->values; entry != NULL; entry = entry->next) {
        if (!d_node_wrapper(entry)) d_view_release(dom->engine, entry);
        JS_FreeValueRT(dom->engine, entry->value);
        entry->value = JS_UNDEFINED;
    }
    dom->retained = 0;
}

static void binding_free(os64_dom_t *dom)
{
    if (dom == NULL) return;
    /* Free follows engine destruction, so no engine call belongs here. The
     * header's order drains first, but a cluster may be freed without a
     * drain (os64_dom_cluster_free), and a writer's parser left open would
     * end the program when the group or document is freed: the writers go
     * here too (abandoning a parser calls libhtml, never the engine). A
     * drained binding has none left. */
    d_writers_abandon(dom);
    /* A handle is unlisted when the engine collects it, so none is listed
     * after the engine's destruction; a binding freed before it keeps a
     * live handle from reaching freed memory. */
    d_handles_drain(&dom->handles);
    d_lanes_free(&dom->lanes);
    for (DQuery *query = dom->queries; query != NULL;) {
        DQuery *next = query->next;
        d_query_free(dom, query);
        query = next;
    }
    d_timer_free(dom);
    d_idle_free(dom);
    d_web_animations_free(dom);
    d_fetch_free(dom);
    d_window_free(dom);
    d_worker_free(dom);
    d_document_free(dom);
    d_view_free(dom);
    d_storage_free(dom);
    d_attr_table_free(dom);
    d_report_free(dom);
    d_custom_free(dom);
    d_observers_free(dom);
    d_intersections_free(dom);
    d_resizes_free(dom);
    d_media_elements_free(dom);
    d_media_session_free(dom);
    d_fullscreen_free(dom);
    d_focus_drain(dom);
    d_walkers_free(dom);
    d_ranges_free(dom);
    d_window_index_free(dom);
    d_frame_list_free(dom);
    d_frame_blobs_release(dom);
    d_frame_policies_release(dom);
    d_window_name_free(dom);
    if (dom->body_context != NULL) os64_html_release(dom->document, dom->body_context);
    d_performance_free(dom);
    d_member_census_free(dom);
    d_free(dom, dom->binding_origin);
    d_free(dom, dom->agent);
    d_kept_free_all(dom);
    for (DValue *entry = dom->values; entry != NULL;) {
        DValue *next = entry->next;
        d_event_free(dom, entry);
        d_attr_free(dom, entry);
        d_canvas_free(entry);
        d_adopted_free(dom, entry);
        d_sheet_rules_free(dom, entry);
        d_free(dom, d_more_peek(entry)->output_default);
        d_free(dom, d_more_peek(entry)->nonce);
        d_more_free(dom, entry);
        if (entry->node != NULL)
            os64_html_release(dom->document, entry->node);
        if (entry->target != NULL)
            os64_html_release(dom->document, entry->target);
        d_free(dom, entry);
        entry = next;
    }
    d_rules_free_all(dom);
    d_free(dom, dom->images);
    d_free(dom, dom->canvases);
    d_free(dom, dom->canvas_colors);
    d_free(dom, dom->sweeps);
    os64_js_query_close(&dom->query);
    d_script_text_drain(dom);
    way_csp_release(dom->policies);
    dom->policies = NULL;
    if (dom->cluster) dom->cluster->bytes -= sizeof(*dom);
    else os64_free(dom);
}

void os64_dom_drain(os64_dom_t *dom)
{
    if (dom && dom->cluster) return;
    binding_drain(dom);
}

void os64_dom_free(os64_dom_t *dom)
{
    if (dom && dom->cluster) return;
    binding_free(dom);
}

void os64_dom_cluster_drain(os64_dom_cluster_t *cluster)
{
    if (!cluster || cluster->drained) return;
    lifetime_stop(cluster);
    cluster->drained = true;
    /* Close every entry door before releasing callbacks in any member. */
    for (size_t i = 0; i < cluster->count; ++i)
        d_mutation_stop(cluster->members[i]);
    /* Group teardown ends the program on an outstanding node hold. */
    d_context_release_frames(cluster, NULL);
    for (size_t i = 0; i < cluster->count; ++i)
        binding_drain(cluster->members[i]);
    /* After every member's ports, so each pair a page kept owes its close. */
    d_lanes_drain(&cluster->lanes, cluster->count != 0 ? cluster->members[0] : NULL);
    for (DBrowsingContext *context = cluster->contexts; context; context = context->registry_next)
        d_handles_drain(&context->handles);
}

void os64_dom_cluster_free(os64_dom_cluster_t *cluster)
{
    if (!cluster) return;
    lifetime_free(cluster);
    /* A cluster freed without a drain still holds its frame elements; the
     * documents they are held in go with the bindings. */
    d_context_release_frames(cluster, NULL);
    /* A later member may release storage charged to an earlier member.
     * Keep all ledger descriptors until the native sweeps are finished. */
    for (size_t i = 0; i < cluster->count; ++i) binding_free(cluster->members[i]);
    for (size_t i = 0; i < cluster->count; ++i) os64_free(cluster->members[i]);
    d_lanes_free(&cluster->lanes);
    d_navigation_authority_free(cluster);
    for (DBrowsingContext *context = cluster->contexts; context;) {
        DBrowsingContext *next = context->registry_next;
        /* A handle is unlisted when the engine collects it, so after the
         * engine's destruction this finds none; before it, it keeps a live
         * handle from reaching the record freed below. */
        d_handles_drain(&context->handles);
        if (context->navigation) {
            d_navigation_cancel(context);   /* lets go of a waiting request's entry */
            cluster->bytes -= sizeof(*context->navigation);
            os64_free(context->navigation);
        }
        cluster->bytes -= context->charged_bytes;
        os64_free(context->name);
        os64_free(context);
        context = next;
    }
    os64_page_state_group_free(cluster->page);
    os64_html_group_free(cluster->html);
    os64_free(cluster);
}

os64_dom_cluster_limits_t os64_dom_cluster_bytes(const os64_dom_cluster_t *cluster)
{
    if (!cluster) return (os64_dom_cluster_limits_t){0};
    return (os64_dom_cluster_limits_t){os64_html_group_bytes(cluster->html),
        os64_page_state_group_bytes(cluster->page), cluster->bytes,
        cluster->kept_bytes, cluster->canvas_bytes};
}

size_t os64_dom_bytes(const os64_dom_t *dom) { return dom != NULL ? dom->bytes : 0; }
/* The retained registries: wrappers and other held values, listener callbacks,
 * timer callbacks with their arguments, what the requests out hold, the
 * failures waiting for their events (report.c), the windows that posted
 * the messages waiting (message.c), idle callbacks (idle.c) and frame callbacks (animation.c),
 * registered mutation observers (observer.c), the intersection observers that observe
 * something or have entries waiting (intersection.c), and the resize observers that observe
 * something (resize.c). */
size_t os64_dom_registry_count(const os64_dom_t *dom)
{
    return dom != NULL ? dom->retained + dom->listeners_held + dom->timers_held + dom->requests_held +
        dom->pending_held + dom->messages_held + dom->idle_live + dom->animation_count + dom->observers_held +
        dom->intersections_held + dom->resizes_held : 0;
}

uint64_t os64_dom_checks_visited(const os64_dom_t *dom)
{
    return dom != NULL ? dom->checks_visited : 0;
}

#include "retention.inc"
