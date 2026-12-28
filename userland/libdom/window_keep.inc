/* A FRAME'S FIRST DOCUMENT IN THE WINDOW IT WAS BORN WITH (dom/frames.h
 * § THE KEEP is the contract; docs/design/pending/WINDOW_KEPT.md is the
 * design). Under the keep the binding IS the window: nothing in it moves
 * to the arriving document. Each field is the window's and is kept, or is the document's
 * and is set at the commit to describe the new one, or is checked at the
 * prepare to be at rest (keep_restless), which refuses a keep rather than
 * resetting what is under way. What the old document had goes with its
 * nodes, which stay usable.
 *
 * Three steps, as the replace's (browsing_context.inc) are, split where the
 * host's fallible arrival parser comes between them:
 *   - the PREPARE checks and makes every object and every block the commit
 *     will need: the arrival's address, referrer and fallback base copied,
 *     a Selection and its range holder, a navigation timing entry, for an
 *     arrival begun after the window was made a new set of Performance
 *     objects on its time origin, the census's room, and a queue node for
 *     each request the binding has out. Each object
 *     is made only for an interface the binding installed (a binding with
 *     Modern Web off has no Selection and no timing entry, and the engine
 *     may not know their classes), and the commit swaps only what was made;
 *   - the COMMIT is allocation-free, calls no host and enters no engine:
 *     the descendants go, the arena promotes the arrival (libhtml), and
 *     the document's fields are swapped with the record's, so the record
 *     then holds what the old document had;
 *   - the SETTLE, after the commit, may call the host and the engine and
 *     runs no author code: the context-ended notices the descendants owe,
 *     the name index dropped, the census's mark, the old document's media
 *     let go, the requests cut, and the record freed with what it holds. */

struct os64_dom_keep {
    DBrowsingContext *context;
    os64_dom_t *binding;
    uint64_t expected;
    /* The arrival's until the commit, the old document's after it. */
    char *url, *referrer, *base_url;
    int64_t last_modified;
    uint32_t sandbox;
    way_csp_list_t *policies; /* a hold */
    way_policy_t referrer_policy;
    uint16_t response_status;
    DValue *selection, *holder, *entry;
    /* An arrival on a time origin not the window's: its origin, which an
     * event's time is read against in a window with no Performance too,
     * and, in a window with one, the Performance objects made for it
     * (d_performance_fresh), the record's until the commit makes them the
     * window's. The set the window had then stays held by the registry
     * (d_performance_reorigin says why), so the record forgets it. */
    bool reorigin;
    uint64_t origin_us;
    int64_t origin_epoch_us;
    DValue *performance[D_PERFORMANCE_OBJECTS];
    /* The arrival's timing, copied, when it gave one: the window's last
     * sample of it from the commit when its origin is the window's then
     * (keep_swap), which is all a host with no timing callback shows. */
    bool timed;
    os64_dom_timing_t timing;
    /* The census's room (d_census_room); taken by the settle's mark. */
    struct DCensus *census;
    char *census_name;
    uint32_t census_count;
    /* A queue node for each request out at the prepare (d_requests_cut). */
    DMessage **failures;
    size_t failure_count;
};

/* What may not be under way when a window takes another document: each is
 * idle between tasks, so the quiescent engine the keep needs already rules
 * most out, and each is asked so that none is reset in passing. Fullscreen
 * and Web Animations are records the binding keeps between tasks: a
 * fullscreen element or request, a Web Animation the window holds or a CSS
 * animation or transition its last step saw refuses the keep, since the new document
 * would inherit what the old one was showing. */
static bool keep_restless(const os64_dom_t *dom)
{
    return dom->installing || dom->listing_names || dom->attr_ordinary || dom->current_event ||
        dom->invoking || dom->import_parse || dom->invoking_entry || dom->invoking_capture ||
        dom->invoking_realm || dom->timer_nesting || dom->clicking || dom->submitting ||
        dom->report.status != OS64_JS_OK || dom->rejection_firing || dom->reporting_error ||
        dom->running_script != D_NO_SCRIPT || dom->calling_script != D_NO_SCRIPT ||
        dom->task_script != D_NO_SCRIPT || dom->thrown_script != D_NO_SCRIPT || dom->animation_running ||
        dom->idle_running || d_fullscreen_held(dom) || dom->wa_count != 0 || dom->wa_nseen != 0 ||
        dom->wa_tr_nseen != 0;
}

/* The tests that do not move between the prepare and the commit unless
 * something ran between them: what os64_dom_context_keeps asks, less the
 * origin, which only the prepare is given. */
static bool keep_context_fit(const DBrowsingContext *context, uint64_t expected)
{
    const os64_dom_t *active = context ? context->active : NULL;
    return context && !context->discarded && !context->frame_removed && context->initial &&
        context->generation == expected && active && active == context->window && active->binding_origin &&
        d_delivery_active(active);
}

bool os64_dom_context_keeps(const os64_dom_context_t *context, uint64_t expected, const way_origin_t *arriving)
{
    return arriving && keep_context_fit(context, expected) &&
        way_origin_same(arriving, context->active->binding_origin);
}

static char *keep_copy(os64_dom_t *dom, const char *text)
{
    size_t size = os64_strlen(text) + 1;
    char *copy = d_alloc(dom, size);
    if (copy != NULL) os64_memcpy(copy, text, size);
    return copy;
}

/* The record and everything it holds, whichever side of the commit. The
 * retained values are let go through the binding's realm when it still
 * lends one; otherwise its registry keeps them until its teardown. */
static void keep_free(os64_dom_keep_t *keep)
{
    os64_dom_t *dom = keep->binding;
    d_free(dom, keep->url);
    d_free(dom, keep->referrer);
    d_free(dom, keep->base_url);
    os64_js_outcome_t access;
    JSContext *ctx = dom->closed ? NULL : os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &access);
    DValue *values[] = {keep->selection, keep->holder, keep->entry, keep->performance[0], keep->performance[1],
                        keep->performance[2], keep->performance[3]};
    for (size_t i = 0; ctx && i < sizeof(values) / sizeof(values[0]); i++)
        if (values[i] != NULL) d_unretain_found(dom, ctx, values[i]);
    d_census_room_free(dom, keep->census, keep->census_name);
    for (size_t i = 0; keep->failures && i < keep->failure_count; i++)
        d_message_reserved_free(dom, keep->failures[i]);
    d_free(dom, keep->failures);
    way_csp_release(keep->policies);
    d_free(dom, keep);
}

os64_dom_keep_t *os64_dom_context_keep_prepare(os64_dom_context_t *context, uint64_t expected, os64_dom_t *binding,
    const os64_dom_keep_arrival_t *arrival, os64_js_outcome_t *outcome)
{
    if (!outcome) return NULL;
    os64_dom_cluster_t *cluster = context ? context->cluster : NULL;
    if (d_browsing_quiescent(cluster, outcome) != OS64_JS_OK) return NULL;
    if (!arrival || !arrival->url || !context_member(cluster, context) || binding != context->active ||
        !os64_dom_context_keeps(context, expected, arrival->origin) ||
        !sandbox_fits(context->parent, arrival->sandbox) ||
        ((arrival->sandbox & WAY_SANDBOX_ORIGIN) && !arrival->origin->opaque)) {
        outcome->status = OS64_JS_BAD_ARGUMENT;
        return NULL;
    }
    if (keep_restless(binding)) {
        outcome->status = OS64_JS_BUSY;
        return NULL;
    }
    bool exhausted = context->generation == UINT64_MAX;
    for (DBrowsingContext *at = cluster->contexts; at && !exhausted; at = at->registry_next)
        exhausted = !at->discarded && context_descendant(at, context) && at->generation == UINT64_MAX;
    if (exhausted) {
        outcome->status = OS64_JS_ADMISSION_REFUSED;
        return NULL;
    }
    os64_js_outcome_t access;
    JSContext *ctx = os64_js_realm_context(binding->realm, OS64_JS_ABI_ID, &access);
    if (!ctx) {
        outcome->status = access.status;
        return NULL;
    }
    os64_dom_keep_t *keep = d_alloc(binding, sizeof(*keep));
    if (!keep) {
        outcome->status = OS64_JS_ADMISSION_REFUSED;
        return NULL;
    }
    *keep = (os64_dom_keep_t){.context = context, .binding = binding, .expected = expected,
                              .last_modified = arrival->last_modified, .sandbox = arrival->sandbox,
                              .policies = way_csp_hold(arrival->policies),
                              .referrer_policy = way_policy_or(arrival->referrer_policy, WAY_POLICY_UNSAID),
                              .response_status = arrival->response_status};
    keep->timed = arrival->timing != NULL;
    if (keep->timed) keep->timing = *arrival->timing;
    /* The origin is compared on the host's monotonic clock; the wall-clock
     * reading beside it may differ by the time between two reads of one
     * origin. */
    keep->reorigin = arrival->timing && arrival->timing->origin_us != binding->time_origin_us;
    if (keep->reorigin) {
        keep->origin_us = arrival->timing->origin_us;
        keep->origin_epoch_us = arrival->timing->origin_epoch_us;
    }
    size_t requests = os64_dom_fetches_pending(binding);
    bool made = (keep->url = keep_copy(binding, arrival->url)) != NULL &&
        (!arrival->referrer || !arrival->referrer[0] || (keep->referrer = keep_copy(binding, arrival->referrer))) &&
        (!arrival->base_url || (keep->base_url = keep_copy(binding, arrival->base_url))) &&
        (!binding->selection || (keep->selection = d_selection_fresh(binding, ctx))) &&
        d_ranges_holder_fresh(binding, ctx, &keep->holder) == 0 &&
        (!binding->navigation_entry || (keep->entry = d_performance_entry_fresh(binding, ctx, arrival->url))) &&
        (!keep->reorigin || !binding->performance ||
         d_performance_fresh(binding, ctx, keep->performance) == 0) &&
        d_census_room(binding, &keep->census, &keep->census_name, &keep->census_count) == 0 &&
        (!requests || (keep->failures = d_alloc(binding, requests * sizeof(*keep->failures))));
    for (size_t i = 0; made && i < requests; i++) {
        keep->failures[i] = d_message_reserve(binding);
        keep->failure_count = i + 1;
        made = keep->failures[i] != NULL;
    }
    if (made) return keep;
    if (JS_HasException(ctx)) JS_FreeValue(ctx, JS_GetException(ctx));
    keep_free(keep);
    outcome->status = os64_js_realm_context(binding->realm, OS64_JS_ABI_ID, &access) ? OS64_JS_ADMISSION_REFUSED
                                                                                      : access.status;
    return NULL;
}

/* The commit's resets: what describes the window's document now describes
 * the arrival, and the record keeps what described the old one. */
static void keep_swap(os64_dom_keep_t *keep)
{
    os64_dom_t *dom = keep->binding;
    char *url = dom->url, *referrer = dom->referrer, *base_url = dom->base_url;
    dom->url = keep->url;
    dom->referrer = keep->referrer;
    dom->base_url = keep->base_url;
    keep->url = url;
    keep->referrer = referrer;
    keep->base_url = base_url;
    dom->options.last_modified = keep->last_modified;
    /* The arrival's sandbox, and none of its doors heard from yet: a page
     * timer the old document set meets the new word at the next fire
     * (timer.c), which drops it unrun if the word refuses scripts. */
    uint32_t sandbox = dom->options.sandbox;
    dom->options.sandbox = keep->sandbox;
    keep->sandbox = sandbox;
    way_csp_list_t *policies = dom->policies;
    d_policies_take(dom, keep->policies);
    keep->policies = policies;
    way_policy_t referrer_policy = dom->referrer_policy;
    dom->referrer_policy = keep->referrer_policy;
    keep->referrer_policy = referrer_policy;
    dom->trusted_epoch++;
    dom->options.response_status = keep->response_status;
    dom->sandbox_told = 0;
    dom->leaving = dom->hidden = false;
    dom->readiness = OS64_DOM_LOADING;
    /* A navigation the old document asked for is void: one is under way. */
    d_navigate(dom, OS64_DOM_NAVIGATE_NONE, NULL, 0);
    /* The new document replaced the entry: its state is null, it has a name
     * of its own, and scroll restoration is the entry's, so auto. */
    d_free(dom, dom->entry_state);
    dom->entry_state = NULL;
    dom->entry_state_length = 0;
    dom->entry_state_read = false;
    dom->entry_name++;
    dom->scroll_manual = false;
    os64_dom_set_current_script(dom, NULL);
    if (dom->body_context != NULL) os64_html_release(dom->document, dom->body_context);
    dom->body_context = NULL;
    /* The body's and frameset's handler attributes the window reflects are
     * the new document's. */
    dom->attribute_scanned = false;
    d_window_handlers_forget(dom);
    /* The transition ids a step listed were the old document's host's; the
     * new document's start again. */
    dom->wa_tr_listed = 0;
    d_frame_list_free(dom);
    if (keep->selection) {
        DValue *selection = dom->selection;
        dom->selection = keep->selection;
        keep->selection = selection;
    }
    keep->holder = d_ranges_holder_swap(dom, keep->holder);
    if (keep->entry) keep->entry = d_performance_entry_swap(dom, keep->entry);
    /* The arrival's milestones are offsets from its own origin, so they
     * are the window's sample only on that origin: the window's already,
     * or the one the re-origin gives it. The document timeline's sample is
     * a time on the old origin, which the timeline never goes back from,
     * so the re-origin forgets it and the next read samples the new one
     * (CLOCKS.md § 5, the re-origin's sweep). */
    if (keep->timed && (keep->reorigin || keep->timing.origin_us == dom->time_origin_us))
        dom->timing_seen = keep->timing;
    if (keep->reorigin) {
        d_performance_reorigin(dom, keep->performance, keep->origin_us, keep->origin_epoch_us);
        for (int i = 0; i < D_PERFORMANCE_OBJECTS; i++) keep->performance[i] = NULL;
        dom->wa_sampled = false;
    }
    d_pointer_drain(dom);
    d_snapshot_forget(dom);
    dom->reported = NULL;
    dom->reported_message[0] = 0;
}

/* What the settle owes, in order: nothing in it runs author code, and
 * nothing in it can refuse. */
static void keep_settle(os64_dom_keep_t *keep, const os64_html_node_t *left)
{
    os64_dom_t *dom = keep->binding;
    context_change_ended(keep->context->cluster);
    d_window_index_drain(dom);
    /* The promote tells the listener nothing, so the old document's frame
     * rows, which no removal record will drop, go here. */
    d_frame_blobs_release(dom);
    d_frame_policies_release(dom);
    os64_js_outcome_t access;
    JSContext *ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &access);
    if (ctx) d_census_mark_document(dom, ctx, keep->census, keep->census_name, keep->census_count);
    else d_census_room_free(dom, keep->census, keep->census_name);
    keep->census = NULL;
    keep->census_name = NULL;
    d_media_elements_leave(dom, left);
    /* Nor of the metas the arrival's parse put in before it was promoted. */
    d_metas_first(dom);
    size_t used = 0;
    d_requests_cut(dom, keep->failures, keep->failure_count, &used);
    /* The nodes posted are the queue's now; the rest go with the record. */
    for (size_t i = 0; i < used; i++) keep->failures[i] = NULL;
}

os64_js_status_t os64_dom_context_keep_commit(os64_dom_keep_t *keep, os64_html_parser_t *arrival,
    os64_js_outcome_t *outcome)
{
    if (!outcome) return OS64_JS_BAD_ARGUMENT;
    if (!keep) {
        os64_memset(outcome, 0, sizeof(*outcome));
        return outcome->status = OS64_JS_BAD_ARGUMENT;
    }
    DBrowsingContext *context = keep->context;
    os64_dom_t *dom = keep->binding;
    os64_js_status_t status = d_browsing_quiescent(context->cluster, outcome);
    if (status != OS64_JS_OK) return status;
    if (!arrival || !keep_context_fit(context, keep->expected) || context->active != dom ||
        os64_html_document_may_promote(dom->document, arrival) != OS64_HTML_OK ||
        os64_dom_fetches_pending(dom) > keep->failure_count)
        return outcome->status = OS64_JS_BAD_ARGUMENT;
    const os64_html_node_t *left = dom->document->document;
    /* A new document in the same window: its frames go as a navigation's do. */
    context_discard_descendants(context, false, true);
    os64_html_document_promote(dom->document, arrival);
    keep_swap(keep);
    context->generation++;
    context->initial = false;
    keep_settle(keep, left);
    keep_free(keep);
    return OS64_JS_OK;
}

void os64_dom_context_keep_abandon(os64_dom_keep_t *keep)
{
    if (keep) keep_free(keep);
}
