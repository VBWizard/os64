/* Location's IDL caller, URL-base entry and navigation incumbent are distinct.
 * This private path carries the latter two through native host authorization. */
struct DNavigationAuthority {
    DNavigationPolicy policy;
    uint64_t generation;
    bool busy;
};

os64_js_status_t d_navigation_policy(os64_dom_cluster_t *cluster,
    const DNavigationPolicy *policy, os64_js_outcome_t *outcome)
{
    os64_js_status_t status = d_browsing_quiescent(cluster, outcome);
    if (status != OS64_JS_OK) return status;
    if (policy && (!policy->snapshot || !policy->allow)) return outcome->status = OS64_JS_BAD_ARGUMENT;
    struct DNavigationAuthority *authority = cluster->navigation_authority;
    if (!authority) {
        if (!policy) return OS64_JS_OK;
        if (sizeof(*authority) > cluster->limits.dom_bytes - cluster->bytes)
            return outcome->status = OS64_JS_ADMISSION_REFUSED;
        authority = os64_calloc(1, sizeof(*authority));
        if (!authority) return outcome->status = OS64_JS_ADMISSION_REFUSED;
        cluster->bytes += sizeof(*authority);
        cluster->navigation_authority = authority;
    }
    if (authority->generation == UINT64_MAX) return outcome->status = OS64_JS_ADMISSION_REFUSED;
    authority->generation++;
    authority->policy = policy ? *policy : (DNavigationPolicy){0};
    return OS64_JS_OK;
}

void d_navigation_authority_free(os64_dom_cluster_t *cluster)
{
    if (!cluster->navigation_authority) return;
    cluster->bytes -= sizeof(*cluster->navigation_authority);
    os64_free(cluster->navigation_authority);
    cluster->navigation_authority = NULL;
}

static os64_dom_t *origin_settings(os64_dom_t *target, os64_js_settings_role_t role)
{
    return d_settings_binding(target, role);
}

/* Whether the policy that judged the request is still in force and its target
 * is still the document it named: all a waiting request answers to
 * (dom/frames.h § NAVIGATION, A REQUEST OUTLIVES ITS SOURCE). */
static bool navigation_target_current(const DNavigationRequest *request)
{
    os64_dom_cluster_t *cluster = request->target->cluster;
    struct DNavigationAuthority *authority = cluster->navigation_authority;
    return authority && authority->policy.snapshot && authority->policy.allow &&
        authority->generation == request->policy_generation &&
        d_browsing_context_target(request->target_context, request->target_generation) == request->target;
}

/* Through the ask, the source and the entry must still be the documents it
 * named as well: the ask converts a value, which may run script, and the
 * policy judges the source as it is. */
static bool navigation_current(const DNavigationRequest *request)
{
    return navigation_target_current(request) &&
        d_browsing_context_target(request->source_context, request->source_generation) == request->source &&
        d_browsing_context_target(request->entry_context, request->entry_generation) == request->entry;
}

static void navigation_hold(const DNavigationRequest *request)
{
    if (request->source) d_provider_hold(request->source);
    d_provider_hold(request->target);
}

static void navigation_leave(const DNavigationRequest *request)
{
    d_provider_leave(request->target);
    if (request->source) d_provider_leave(request->source);
}

static JSValue navigation_denied(JSContext *ctx)
{
    return d_error(ctx, "SecurityError", "Navigation settings or host policy refuse this request");
}

/* Whether `url` is a javascript: address, its scheme in any case. */
static bool javascript_address(const char *url)
{
    static const char scheme[] = "javascript:";
    for (size_t i = 0; i + 1 < sizeof(scheme); i++) {
        char c = url[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (c != scheme[i]) return false;
    }
    return true;
}

/* The policies a document made of its asker's takes, as they stand
 * (TRUSTED_TYPES.md § 5.3): the source's, but for about:srcdoc, whose
 * document is made of the one holding the iframe, whoever asked. A srcdoc
 * document's reload asks for that address. */
static way_csp_list_t *navigation_policies(const DNavigationRequest *request)
{
    static const char kSrcdoc[] = "about:srcdoc";
    const DBrowsingContext *parent = request->target_context->parent;
    bool srcdoc = before_fragment(request->url) == sizeof(kSrcdoc) - 1 &&
        os64_memcmp(request->url, kSrcdoc, sizeof(kSrcdoc) - 1) == 0;
    return srcdoc && parent != NULL && parent->active != NULL ? parent->active->policies : request->source->policies;
}

/* A navigation of `context` asked now lets go of the one waiting at the
 * context's other door: a root's binding's queue, or a frame's `src` or
 * `srcdoc` set and not yet followed. */
static void navigation_replaces(DBrowsingContext *context)
{
    if (context->parent) d_frame_unmark(context);
    else if (context->active) d_navigate(context->active, OS64_DOM_NAVIGATE_NONE, NULL, 0);
}

static JSValue context_navigate(os64_dom_t *target, JSContext *ctx, JSValueConst value,
    DNavigationAction action)
{
    os64_dom_cluster_t *cluster = target->cluster;
    struct DNavigationAuthority *authority = cluster->navigation_authority;
    os64_dom_t *entry = origin_settings(target, OS64_JS_SETTINGS_ENTRY);
    os64_dom_t *source = action == D_NAV_RELOAD ? target : origin_settings(target, OS64_JS_SETTINGS_INCUMBENT);
    if (!authority || authority->busy || !entry || !source) return navigation_denied(ctx);
    DNavigationRequest request = {.source=source, .entry=entry, .target=target,
        .source_context=source->browsing_context, .entry_context=entry->browsing_context,
        .target_context=target->browsing_context, .action=action,
        .kind=action==D_NAV_RELOAD ? OS64_DOM_NAVIGATE_RELOAD :
              action==D_NAV_REPLACE ? OS64_DOM_NAVIGATE_REPLACE : OS64_DOM_NAVIGATE_URL,
        .policy_generation=authority->generation};
    request.source_generation = d_browsing_context_generation(request.source_context);
    request.entry_generation = d_browsing_context_generation(request.entry_context);
    request.target_generation = d_browsing_context_generation(request.target_context);
    if (!navigation_current(&request)) return navigation_denied(ctx);
    DString text = {0};
    if (action != D_NAV_RELOAD && !d_string(target, ctx, value, &text)) return JS_EXCEPTION;
    /* Conversion can retire documents or change a live <base>. Check identity
     * again, then resolve against the entry document's current base. */
    if (!navigation_current(&request) ||
        ((action==D_NAV_ASSIGN || action==D_NAV_HASH || action==D_NAV_RELOAD) &&
         !way_origin_same(entry->binding_origin, target->binding_origin))) {
        d_string_free(target, &text);
        return navigation_denied(ctx);
    }
    bool resolved = true;
    if (action == D_NAV_RELOAD) os64_strcopy(request.url, sizeof(request.url), page_url(target));
    else if (action == D_NAV_HASH) {
        const char *base = page_url(target), *name = text.data[0]=='#' ? text.data+1 : text.data;
        size_t keep = before_fragment(base);
        char encoded[OS64_DOM_URL_MAX];
        resolved = fragment_encoded(name, encoded, sizeof(encoded));
        if (resolved && !os64_strcmp(encoded, base[keep]=='#' ? base+keep+1 : "")) {
            d_string_free(target, &text);
            return JS_UNDEFINED;
        }
        resolved = resolved && keep + 1 + os64_strlen(encoded) < sizeof(request.url);
        if (resolved) os64_snprintf(request.url, sizeof(request.url), "%.*s#%s", (int)keep, base, encoded);
    } else resolved = os64_dom_resolve(entry->document, page_base(entry), text.data, request.url, sizeof(request.url));
    d_string_free(target, &text);
    if (!resolved) return d_error(ctx, "SyntaxError", "The address cannot be resolved against the entry document");
    /* A javascript: address runs in the target's document, so a source of
     * another origin may not ask for one by href or replace() either (an
     * assign across origins is refused above): Chrome 159 throws here
     * before anything is queued, whatever the scheme's case. */
    if ((action == D_NAV_HREF || action == D_NAV_REPLACE) && javascript_address(request.url) &&
        !way_origin_same(source->binding_origin, target->binding_origin))
        return navigation_denied(ctx);
    authority->busy = true;
    navigation_hold(&request);
    bool permitted = authority->policy.snapshot(authority->policy.opaque, source, target, &request.snapshot);
    /* What the source's sandbox refuses is the source's own word, not the
     * host's record, so the binding writes it after the snapshot. */
    request.snapshot.restrictions = source->options.sandbox;
    if (permitted && navigation_current(&request)) {
        if (action != D_NAV_RELOAD && !request.snapshot.target_loaded && !request.snapshot.transient_activation)
            request.kind = OS64_DOM_NAVIGATE_REPLACE;
        permitted = authority->policy.allow(authority->policy.opaque, &request, D_NAV_ENQUEUE);
    } else permitted = false;
    navigation_leave(&request);
    authority->busy = false;
    os64_js_outcome_t out;
    if (os64_js_check_budget(target->runtime, OS64_JS_ABI_ID, &out) != OS64_JS_OK) return JS_EXCEPTION;
    if (!permitted || !navigation_current(&request) ||
        origin_settings(target, OS64_JS_SETTINGS_ENTRY) != entry ||
        (action != D_NAV_RELOAD && origin_settings(target, OS64_JS_SETTINGS_INCUMBENT) != source)) return navigation_denied(ctx);
    DBrowsingContext *context = request.target_context;
    if (!context->navigation) {
        if (sizeof(request) > cluster->limits.dom_bytes - cluster->bytes)
            return d_error(ctx, "QuotaExceededError", "Navigation request quota exceeded");
        context->navigation = os64_calloc(1, sizeof(request));
        if (!context->navigation) return d_error(ctx, "QuotaExceededError", "Navigation request allocation refused");
        cluster->bytes += sizeof(request);
    }
    /* The navigation begins at its ask (CLOCKS.md § 5), read on the host's
     * clock through the asking document. */
    request.asked_us = d_host_now_us(source);
    /* A blob: address's entry is taken at the ask too, as the source's
     * blob origin (BLOB_URLS.md § 1.3), so a script that asks and then
     * revokes still navigates; the request holds it (dom/frames.h). A
     * fragment's navigation loads nothing and takes nothing. */
    request.blob = action != D_NAV_HASH ? d_blob_url_take(source, request.url) : NULL;
    os64_dom_blob_release(context->navigation->blob);
    request.policies = way_csp_hold(navigation_policies(&request));
    way_csp_release(context->navigation->policies);
    *context->navigation = request;
    /* FOR ONE CONTEXT ONE NAVIGATION WAITS, THE LAST ASKED, whichever door
     * it came through (dom/frames.h § NAVIGATION). HTML starts a navigation
     * at its ask and the start aborts the one under way, so an ask replaces
     * the one before it at once: a root's own ask, waiting in its binding's
     * queue, goes, and a frame's `srcdoc` or `src` set and not yet followed
     * is unmarked. What replaced them is not given back if this request is
     * later refused or goes stale, as HTML does not restart an aborted
     * navigation. */
    navigation_replaces(context);
    return JS_UNDEFINED;
}

/* A request's entry, and its source's policies, are held exactly while it waits (kind not NONE): each way
 * it stops waiting lets it go. */
static void navigation_forget(DNavigationRequest *request)
{
    request->kind = OS64_DOM_NAVIGATE_NONE;
    os64_dom_blob_release(request->blob);
    request->blob = NULL;
    way_csp_release(request->policies);
    request->policies = NULL;
}

void d_navigation_cancel(DBrowsingContext *context)
{
    if (context && context->navigation) navigation_forget(context->navigation);
}

/* The dispatch's judging and handing over, of the request taken off its
 * context (d_navigation_dispatch, which lets go of its entry after). */
static bool navigation_consume(os64_dom_cluster_t *cluster, DNavigationRequest *request,
    void (*consume)(void *, const DNavigationRequest *), void *opaque, os64_js_outcome_t *outcome)
{
    /* A REQUEST OUTLIVES ITS SOURCE (dom/frames.h § NAVIGATION): the source
     * and the entry were judged at the ask and may since have been removed,
     * replaced or navigated, which voids nothing. The host is handed the
     * target alone, so nothing past this point can look up whatever document
     * holds the source's context now and lend it the ask's authority. */
    request->source = request->entry = NULL;
    request->source_context = request->entry_context = NULL;
    request->source_generation = request->entry_generation = 0;
    if (!navigation_target_current(request)) { outcome->status=OS64_JS_BAD_ARGUMENT;return false; }
    struct DNavigationAuthority *authority = cluster->navigation_authority;
    authority->busy = true;
    navigation_hold(request);
    bool permitted = authority->policy.allow(authority->policy.opaque, request, D_NAV_DISPATCH);
    navigation_leave(request);
    authority->busy = false;
    if (d_browsing_quiescent(cluster, outcome) != OS64_JS_OK) return false;
    if (!permitted || !navigation_target_current(request)) { outcome->status=OS64_JS_BAD_ARGUMENT;return false; }
    authority->busy = true;
    navigation_hold(request);
    consume(opaque, request);
    navigation_leave(request);
    authority->busy = false;
    return true;
}

bool d_navigation_dispatch(DBrowsingContext *context,
    void (*consume)(void *, const DNavigationRequest *), void *opaque, os64_js_outcome_t *outcome)
{
    os64_dom_cluster_t *cluster = context ? context->cluster : NULL;
    if (d_browsing_quiescent(cluster, outcome) != OS64_JS_OK) return false;
    if (!consume) { outcome->status=OS64_JS_BAD_ARGUMENT;return false; }
    if (!context->navigation || context->navigation->kind==OS64_DOM_NAVIGATE_NONE) return false;
    DNavigationRequest request = *context->navigation;
    /* The holds pass to this copy, let go on every way out. */
    context->navigation->kind = OS64_DOM_NAVIGATE_NONE;
    context->navigation->blob = NULL;
    context->navigation->policies = NULL;
    bool consumed = navigation_consume(cluster, &request, consume, opaque, outcome);
    os64_dom_blob_release(request.blob);
    way_csp_release(request.policies);
    return consumed;
}

/* The door's names for the two calls above (dom/frames.h § NAVIGATION). */
os64_js_status_t os64_dom_frames_navigation_policy(os64_dom_cluster_t *cluster,
    const os64_dom_frame_nav_policy_t *policy, os64_js_outcome_t *outcome)
{
    return d_navigation_policy(cluster, policy, outcome);
}

bool os64_dom_context_navigation_dispatch(os64_dom_context_t *context,
    void (*consume)(void *, const os64_dom_frame_nav_request_t *), void *opaque,
    os64_js_outcome_t *outcome)
{
    return d_navigation_dispatch(context, consume, opaque, outcome);
}

void os64_dom_context_navigation_cancel(os64_dom_context_t *context)
{
    d_navigation_cancel(context);
}

void os64_dom_context_navigation_held(os64_dom_context_t *context)
{
    if (!context) return;
    d_navigation_cancel(context);
    navigation_replaces(context);
}

/* Whether an ask of `kind` for `url` takes `dom`'s window to another
 * document: not a place in this one, nor code of its own. A traversal is
 * not one either: it goes from the entry the window is at when it is
 * performed, which a place followed after it has added to. */
static bool address_leaves(const os64_dom_t *dom, os64_dom_navigation_kind_t kind, const char *url)
{
    if (kind == OS64_DOM_NAVIGATE_HISTORY) return false;
    if (kind != OS64_DOM_NAVIGATE_URL && kind != OS64_DOM_NAVIGATE_REPLACE) return true;
    if (javascript_address(url)) return false;
    size_t keep = before_fragment(url);
    const char *own = page_url(dom);
    return url[keep] != '#' || keep != before_fragment(own) || os64_memcmp(url, own, keep) != 0;
}

static bool blank_target(const char *target)
{
    return target && os64_streq_nocase(target, "_blank");
}

bool os64_dom_navigation_leaves(const os64_dom_t *dom, bool windows)
{
    if (!dom) return false;
    const DNavigation *own = &dom->navigation;
    const DNavigationRequest *asked = dom->browsing_context ? dom->browsing_context->navigation : NULL;
    if (own->kind == OS64_DOM_NAVIGATE_FOLLOW) {
        const os64_page_link_ask_t *link = own->link;
        return link && link->href.url && !link->download && !(link->same_document && link->href.has_fragment) &&
               !(windows && blank_target(link->target)) && !javascript_address(link->href.url);
    }
    if (own->kind == OS64_DOM_NAVIGATE_SUBMIT) {
        /* A POST has a body no new window's start carries, so it goes in
         * its own window whatever its target. */
        const os64_page_form_ask_t *form = own->form;
        return form && form->verdict == OS64_PAGE_NAVIGATE && !os64_streq(form->request.scheme, "javascript") &&
               (form->request.method == OS64_PAGE_METHOD_POST || !(windows && blank_target(form->target)));
    }
    if (own->kind != OS64_DOM_NAVIGATE_NONE) return address_leaves(dom, own->kind, own->url);
    return asked && asked->kind != OS64_DOM_NAVIGATE_NONE && address_leaves(dom, asked->kind, asked->url);
}
