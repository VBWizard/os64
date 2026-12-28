/* Native publication. No host callback may intervene between the checks and
 * the allocation-free retirement/commit, and in the hidden calls no engine
 * entry either. The door (at the end) makes a window identity between them,
 * which runs no author code and calls no host. */
_Static_assert(D_REALMS <= OS64_JS_MAX_REALMS, "context cap fits retained realm namespace");

static bool context_member(const os64_dom_cluster_t *cluster, const DBrowsingContext *context)
{
    for (const DBrowsingContext *at = cluster->contexts; at; at = at->registry_next)
        if (at == context) return true;
    return false;
}

os64_js_status_t d_browsing_quiescent(os64_dom_cluster_t *cluster, os64_js_outcome_t *outcome)
{
    os64_js_status_t status = os64_js_quiescent(cluster ? cluster->runtime : NULL,
        OS64_JS_ABI_ID, outcome);
    if (status != OS64_JS_OK) return status;
    if (cluster->poisoned || cluster->drained) return outcome->status = OS64_JS_FAILED_RUNTIME;
    if (cluster->recovering || cluster->provider_borrows || cluster->dispatching)
        return outcome->status = OS64_JS_BUSY;
    for (size_t i = 0; i < cluster->count; ++i)
        if (cluster->members[i]->provider_borrows || departure_busy(cluster->members[i]))
            return outcome->status = OS64_JS_BUSY;
    return OS64_JS_OK;
}

/* A CHILD'S CREATION INSIDE A TASK. Making a child context retires nothing
 * and its binding has never run script, so most of what quiescence asks is
 * not its business:
 *   - the engine may be mid-task (an active call, a turn, a checkpoint,
 *     queued jobs): that is the point, a script's own iframe answering in
 *     the same script;
 *   - an event dispatch may be under way: its path is fixed and held before
 *     any listener runs, and names no child window;
 *   - a member's departure guards (departure_busy) protect the frees a
 *     FINISH makes, and creation frees nothing.
 * What stays refused: an outcome an enclosing call is using (BUSY, and not
 * written), a failed runtime, a poisoned or drained cluster (FAILED_RUNTIME),
 * a recovering one (its execution is fenced and its providers are being
 * detached), any provider loan (a host callback borrowing storage), and a
 * member's departure finish (BUSY). The parent and element checks are the
 * create call's. Creation frees nothing, and the lists it changes (the
 * registry, and the parent's children, where the door places the child) are
 * walked by code that runs no script and calls no host, so no walk of them
 * is under way when a child is made. */
os64_js_status_t d_context_creatable(os64_dom_cluster_t *cluster, os64_js_outcome_t *outcome)
{
    /* The preflight's own refusals are a realm slot and engine headroom,
     * which a context takes neither of: past them it has said that the
     * outcome is the caller's own and the runtime healthy. */
    os64_js_status_t status = os64_js_realm_preflight(cluster ? cluster->runtime : NULL, OS64_JS_ABI_ID, 1,
        outcome);
    if (status == OS64_JS_REALM_LIMIT || status == OS64_JS_ADMISSION_REFUSED) {
        os64_memset(outcome, 0, sizeof(*outcome));
        status = OS64_JS_OK;
    }
    if (status != OS64_JS_OK) return status;
    if (cluster->poisoned || cluster->drained) return outcome->status = OS64_JS_FAILED_RUNTIME;
    if (cluster->recovering || cluster->provider_borrows) return outcome->status = OS64_JS_BUSY;
    for (size_t i = 0; i < cluster->count; ++i)
        if (cluster->members[i]->provider_borrows || cluster->members[i]->departure_finishing)
            return outcome->status = OS64_JS_BUSY;
    return OS64_JS_OK;
}

static bool context_candidate(os64_dom_cluster_t *cluster, os64_dom_t *binding)
{
    bool member = false;
    for (size_t i = 0; i < cluster->count; ++i)
        if (cluster->members[i] == binding) member = true;
    return member && binding->binding_origin && !binding->browsing_context && d_delivery_active(binding);
}

DBrowsingContext *d_browsing_context_create(os64_dom_cluster_t *cluster, DBrowsingContext *parent,
    os64_dom_t *initial, const char *name, os64_js_outcome_t *outcome)
{
    if ((parent ? d_context_creatable(cluster, outcome) : d_browsing_quiescent(cluster, outcome)) != OS64_JS_OK)
        return NULL;
    if (!name || !context_candidate(cluster, initial) || initial->window_identity ||
        (parent && (!context_member(cluster, parent) || parent->discarded || !d_delivery_active(parent->active)))) {
        outcome->status = OS64_JS_BAD_ARGUMENT;
        return NULL;
    }
    if (cluster->context_count == D_REALMS) { outcome->status = OS64_JS_REALM_LIMIT; return NULL; }
    /* The record and its name, charged together; a name is as long as the
     * cluster's budget allows. */
    size_t length = os64_strlen(name);
    size_t bytes = sizeof(DBrowsingContext);
    if (length >= cluster->limits.dom_bytes || bytes + length + 1 > cluster->limits.dom_bytes - cluster->bytes) {
        outcome->status = OS64_JS_ADMISSION_REFUSED;
        return NULL;
    }
    DBrowsingContext *context = os64_calloc(1, bytes);
    char *stored = context ? os64_malloc(length + 1) : NULL;
    if (!stored) {
        os64_free(context);
        outcome->status = OS64_JS_ADMISSION_REFUSED;
        return NULL;
    }
    os64_memcpy(stored, name, length + 1);
    bytes += length + 1;
    context->cluster = cluster;
    context->parent = parent;
    context->active = context->window = initial;
    context->generation = 1;
    context->charged_bytes = bytes;
    context->name_length = length;
    context->name = stored;
    context->registry_next = cluster->contexts;
    cluster->contexts = context;
    cluster->context_count++;
    cluster->bytes += bytes;
    if (parent) {
        context->previous_sibling = parent->last_child;
        if (parent->last_child) parent->last_child->next_sibling = context;
        else parent->first_child = context;
        parent->last_child = context;
    }
    initial->browsing_context = context;
    return context;
}

/* Owner-thread commit after conversion. Original target and publication
 * generation must still match (BAD_ARGUMENT otherwise); the name is not
 * publication identity. The new name is copied to storage of its own, its
 * length charged to the cluster in place of the old one's: a name the
 * budget or the heap cannot take is ADMISSION_REFUSED, and the old name
 * stays as it was. */
os64_js_status_t d_browsing_context_rename(DBrowsingContext *context, uint64_t expected,
    os64_dom_t *target, const char *name, size_t length)
{
    if (!context || !name || context->discarded ||
        context->generation != expected || context->active != target || !d_delivery_active(target))
        return OS64_JS_BAD_ARGUMENT;
    os64_dom_cluster_t *cluster = context->cluster;
    size_t spare = cluster->bytes < cluster->limits.dom_bytes ? cluster->limits.dom_bytes - cluster->bytes : 0;
    if (length > spare + context->name_length) return OS64_JS_ADMISSION_REFUSED;
    char *stored = os64_malloc(length + 1);
    if (!stored) return OS64_JS_ADMISSION_REFUSED;
    os64_memcpy(stored, name, length);
    stored[length] = 0;
    os64_free(context->name);
    cluster->bytes = cluster->bytes - context->name_length + length;
    context->charged_bytes = context->charged_bytes - context->name_length + length;
    context->name = stored;
    context->name_length = length;
    return OS64_JS_OK;
}

static bool context_descendant(const DBrowsingContext *context, const DBrowsingContext *ancestor)
{
    for (const DBrowsingContext *at = context->parent; at; at = at->parent)
        if (at == ancestor) return true;
    return false;
}

static void context_unlink(DBrowsingContext *context)
{
    if (context->previous_sibling) context->previous_sibling->next_sibling = context->next_sibling;
    else if (context->parent) context->parent->first_child = context->next_sibling;
    if (context->next_sibling) context->next_sibling->previous_sibling = context->previous_sibling;
    else if (context->parent) context->parent->last_child = context->previous_sibling;
    context->previous_sibling = context->next_sibling = NULL;
}

/* `removed`: the binding's frame ELEMENT, or an ancestor frame's, left its
 * document, which the caller of the discard knows and says
 * (os64_dom_context_discard); a document navigated away from, a refused
 * navigation's, one whose holder document was replaced, and every one of a
 * page going retire as departed. A removed realm keeps its promise jobs
 * running as Chrome does (libjs runtime.c, job_eligible's table); a realm
 * already retired keeps the kind it retired with. */
static void context_retire(os64_dom_t *binding, bool removed)
{
    if (!binding) return;
    os64_js_outcome_t out;
    /* Membership is established, and so is quiescence, or (the door's fresh
     * child whose identity failed, possibly mid-task) a binding that never
     * ran. Retirement is an allocation-free mark, allowed inside a callback,
     * with a fresh outcome and no callbacks; refusal here would violate the
     * native transaction's embedding invariants. */
    os64_js_status_t status = removed ? os64_js_realm_retire_removed(binding->realm, OS64_JS_ABI_ID, &out)
                                      : os64_dom_depart(binding, &out);
    if (status != OS64_JS_OK) os64_exit((int32_t)OS64_PAGE_FATAL_EXIT);
}

/* The one place a frame-element link is let go: the node hold taken at
 * creation, then both fields, once. */
static void context_release_frame(DBrowsingContext *context)
{
    if (!context->frame_element) return;
    os64_html_release(context->frame_holder->document, context->frame_element);
    context->frame_element = NULL;
    context->frame_holder = NULL;
}

bool d_frame_link_live(const DBrowsingContext *context)
{
    const os64_dom_t *holder = context->frame_holder;
    if (context->discarded || context->frame_removed || !context->frame_element || !d_delivery_active(holder))
        return false;
    const os64_html_node_t *document = holder->document->document;
    return os64_html_node_document(context->frame_element) == document &&
        os64_html_shadow_including_root(context->frame_element) == document;
}

void d_context_release_frames(os64_dom_cluster_t *cluster, const os64_dom_t *holder)
{
    for (DBrowsingContext *at = cluster->contexts; at; at = at->registry_next)
        if (at->frame_element && (!holder || at->frame_holder == holder)) context_release_frame(at);
}

/* ── The frames the window counts ──────────────────────────────────────────
 * With no hook a window counts its child contexts, which exist only for the
 * frames a host made. A host with a hook makes contexts lazily, so while the
 * cluster has one the window counts what HTML counts, the document-tree
 * child navigables: the iframes of its active document's tree in tree
 * order, an iframe in a shadow tree not among them (it still gets a context
 * through contentWindow). A frame with no context yet is offered to the hook
 * when script reads it (d_frame_ask).
 *
 * The list is kept on the holder binding, keyed on the document's placement
 * stamp (os64_html_iframe_placed) and made by a walk at the first read after
 * it moved, so a page that never reads its frames pays nothing for it and
 * keeps no listener for it, and one that changes attributes, text or
 * subtrees with no iframe between reads keeps its list. The borrow is sound
 * on that key: a listed iframe leaves the document tree, or moves in it,
 * only by a placement of a subtree holding it, which moves the stamp. */
static bool frame_iframe(const os64_html_node_t *node)
{
    return node->kind == OS64_HTML_ELEMENT && node->ns == OS64_HTML_NS_HTML && node->tag == OS64_HTML_TAG_IFRAME;
}

bool d_frames_counted(const DBrowsingContext *context)
{
    return context && !context->discarded && !context->frame_removed && context->active &&
        context->cluster->frame_wanted && d_delivery_active(context->active);
}

int d_frame_list(os64_dom_t *holder, JSContext *ctx, const os64_html_node_t *const **at, size_t *count)
{
    uint64_t placed = os64_html_iframe_placed(holder->document);
    if (!holder->frames.made || holder->frames.placed != placed) {
        const os64_html_node_t *root = holder->document->document;
        size_t found = 0;
        for (const os64_html_node_t *node = root->first_child; node; node = d_walk_next(root, node))
            found += frame_iframe(node);
        if (found > holder->frames.capacity) {
            const os64_html_node_t **grown = d_alloc_kind(holder, found * sizeof(*grown), OS64_DOM_MEM_COLLECTION);
            if (!grown) {
                d_error(ctx, "QuotaExceededError", "Window frame list quota exceeded");
                return -1;
            }
            d_free(holder, holder->frames.at);
            holder->frames.at = grown;
            holder->frames.capacity = found;
        }
        found = 0;
        for (const os64_html_node_t *node = root->first_child; node; node = d_walk_next(root, node))
            if (frame_iframe(node)) holder->frames.at[found++] = node;
        holder->frames.count = found;
        holder->frames.placed = placed;
        holder->frames.made = true;
    }
    *at = holder->frames.at;
    *count = holder->frames.count;
    return 0;
}

void d_frame_list_free(os64_dom_t *dom)
{
    d_free(dom, dom->frames.at);
    dom->frames.at = NULL;
    dom->frames.count = dom->frames.capacity = 0;
    dom->frames.made = false;
}

DBrowsingContext *d_frame_child(const DBrowsingContext *parent, const os64_html_node_t *element)
{
    for (DBrowsingContext *at = parent ? parent->first_child : NULL; at; at = at->next_sibling)
        if (at->frame_element == element && at->frame_holder == parent->active && d_frame_link_live(at)) return at;
    return NULL;
}

int d_frame_count(const DBrowsingContext *context, JSContext *ctx, size_t *count)
{
    *count = 0;
    if (!context || context->discarded || context->frame_removed) return 0;
    if (d_frames_counted(context)) {
        const os64_html_node_t *const *at;
        return d_frame_list(context->active, ctx, &at, count);
    }
    for (const DBrowsingContext *at = context->first_child; at; at = at->next_sibling) ++*count;
    return 0;
}

/* THE REMOVAL WATCH, a consumer of the holder's document listener (no
 * script, no allocation, nothing thrown). By HTML a frame whose iframe
 * leaves the document, or moves within it, is destroyed then, its window
 * closed and gone from its parent's frames, and an iframe put back is a new
 * frame. The discard itself needs a quiescent engine, so it stays the
 * host's, at the end of the task; what script sees is settled here: the
 * context is marked frame_removed, which every reader of the link asks.
 *
 * A frame's whole subtree of frames goes with it, as HTML destroys the
 * child navigables of a destroyed one: every context under a removed one is
 * marked too (frame_remove_subtree), so a grandchild's window reads closed
 * and an iframe in a removed frame's document is offered to no hook.
 *
 * Only removal records are looked at, and none whose parent is a
 * DocumentFragment that is no shadow root (a drained fragment's record, the
 * costly case): such a parent is never connected, so nothing removed from it
 * was a live frame's iframe or a refused one, both of which are connected
 * until they are removed. Whether any other parent is connected when the
 * record is read says nothing of where the run was: libhtml tells a verb's
 * records after all of its changes, so a replace that takes out an ancestor
 * of the node it puts in tells that node's removal with its parent already
 * detached. A run whose every node is a leaf that is no iframe (no children,
 * no shadow root) holds no frame either (a text node, an empty element).
 * Contexts are looked at only while the cluster has a hook. One record costs
 * the removed run's nodes and each live frame's depth, never their product
 * (and, while a refusal is outstanding, the removed content, which the
 * refusal loop below walks): the run's nodes are given a bit
 * (D_BINDING_FRAME_RUN), each live child's iframe climbs (shadow-including)
 * until it meets a node with the bit or the root, and the bits are cleared
 * before the watch returns, with nothing in between that can run script,
 * allocate or fail, so none is ever left set. The climb marks no frame that
 * was not removed: a live frame's iframe was connected before the verb, and
 * a verb moves one run, so an iframe under a node of the removed run when
 * the record is read was under it before the verb (a removal), or is the
 * node the verb moved or lies inside it (a removal too: a move removes and
 * inserts, so a frame whose iframe moves is a new frame, as in HTML). The
 * refusal loop clears the refusal bits inside a removed run (only while some
 * are set) by the same reasoning, so an iframe put back is offered to the
 * hook again.
 *
 * A holder registers the watch at its first child context made while the
 * cluster has a hook, or at its first refusal; setting a hook registers it
 * on every holder that has children (os64_dom_frames_wanted). A watch whose
 * cluster has lost its hook and whose holder has no refusal outstanding
 * returns at once. */
static bool frame_run_may_hold(const os64_html_node_t *run, size_t length)
{
    for (size_t i = 0; i < length && run; i++, run = run->next)
        if (run->first_child || run->shadow_root || frame_iframe(run)) return true;
    return false;
}

static void frame_run_mark(const os64_html_node_t *run, size_t length, bool set)
{
    for (size_t i = 0; i < length && run; i++, run = run->next)
        os64_html_set_binding(run, (uint8_t)(set ? run->binding | D_BINDING_FRAME_RUN
                                                 : run->binding & ~D_BINDING_FRAME_RUN));
}

static bool frame_in_run(const os64_html_node_t *node)
{
    for (; node; node = os64_html_shadow_including_parent(node))
        if (node->binding & D_BINDING_FRAME_RUN) return true;
    return false;
}

/* A frame context that asked for a window has ended: the host is told once
 * (dom/windows.h's context_ended), through the provider of the last
 * document the context showed, which may have retired: the context
 * outlives its documents. A root never asks; a top window's links end with
 * its program. */
static void context_end_windows(DBrowsingContext *at)
{
    if (!at->asked_window || !at->parent) return;
    at->asked_window = at->ended_owed = false;
    os64_dom_t *window = at->window;
    if (!window || !window->windows.context_ended) return;
    d_provider_hold(window);
    window->windows.context_ended(window->windows.opaque, at);
    d_provider_leave(window);
}

/* What a committed context change owes the host (context_change_commit
 * marks it, since the commit itself calls out to nobody). */
static void context_change_ended(os64_dom_cluster_t *cluster)
{
    for (DBrowsingContext *at = cluster->contexts; at; at = at->registry_next)
        if (at->ended_owed) context_end_windows(at);
}

/* `top` and every context under it read as removed. The context tree has
 * at most the cluster's 65 records; the walk follows its own links. A
 * removed context that asked for a window has ended, and each window takes
 * the blob URLs it named with it now, at the removal, as Chrome revokes a
 * removed frame's (BLOB_URLS.md § 6). A navigation waiting on a removed
 * context is never performed, so it is cancelled here, letting go of the
 * entry it holds. */
static void frame_remove_subtree(DBrowsingContext *top)
{
    DBrowsingContext *at = top;
    for (;;) {
        if (!at->frame_removed) at->cluster->frames_removed++;
        at->frame_removed = true;
        d_navigation_cancel(at);
        os64_dom_blob_revoke_own(at->active);
        context_end_windows(at);
        if (at->first_child) { at = at->first_child; continue; }
        while (at != top && !at->next_sibling) at = at->parent;
        if (at == top) return;
        at = at->next_sibling;
    }
}

static bool frame_connected(const os64_dom_t *holder, const os64_html_node_t *node)
{
    const os64_html_node_t *document = holder->document->document;
    return os64_html_node_document(node) == document && os64_html_shadow_including_root(node) == document;
}

/* A DocumentFragment that is no shadow root: never connected, so nothing
 * removed from it was. */
static bool frame_plain_fragment(const os64_html_node_t *node)
{
    return node->kind == OS64_HTML_FRAGMENT && !os64_html_shadow_host(node);
}

/* Shadow-including preorder over `root`'s subtree. */
static const os64_html_node_t *frame_subtree_next(const os64_html_node_t *root, const os64_html_node_t *at)
{
    if (at->shadow_root) return at->shadow_root;
    if (at->first_child) return at->first_child;
    while (at != root) {
        if (at->next) return at->next;
        const os64_html_node_t *host = os64_html_shadow_host(at);
        if (host && host->first_child) return host->first_child;
        at = host ? host : at->parent;
    }
    return NULL;
}

static void frame_watch(os64_dom_t *dom, const os64_html_change_t *change)
{
    if (change->kind != OS64_HTML_CHANGE_CHILDREN || change->nremoved == 0 ||
        !(dom->frame_refusals || (dom->cluster && dom->cluster->frame_wanted)) ||
        frame_plain_fragment(change->target) || !frame_run_may_hold(change->removed, change->nremoved))
        return;
    DBrowsingContext *context = dom->browsing_context;
    if (dom->cluster && dom->cluster->frame_wanted && context && !context->discarded && context->active == dom &&
        context->first_child) {
        frame_run_mark(change->removed, change->nremoved, true);
        for (DBrowsingContext *at = context->first_child; at; at = at->next_sibling)
            if (at->frame_holder == dom && at->frame_element && !at->frame_removed && frame_in_run(at->frame_element))
                frame_remove_subtree(at);
        frame_run_mark(change->removed, change->nremoved, false);
    }
    const os64_html_node_t *run = change->removed;
    for (size_t i = 0; dom->frame_refusals && i < change->nremoved && run; i++, run = run->next)
        for (const os64_html_node_t *node = run; node && dom->frame_refusals; node = frame_subtree_next(run, node))
            if (node->binding & D_BINDING_FRAME_REFUSED) {
                os64_html_set_binding(node, (uint8_t)(node->binding & ~D_BINDING_FRAME_REFUSED));
                dom->frame_refusals--;
            }
}

/* THE ACT (dom/frames.h, os64_dom_frame_act_take): an iframe's navigation
 * begins at the script's act that asked for it, which only libdom sees
 * happen; the host meets the frame a pass later. So each change to the
 * document stamps, on the record of the wrapper standing for each iframe it
 * connected (shadow-including, addressed or not: a src set later is a new
 * act) or whose src or srcdoc it set or removed while connected, the host's
 * now, one clock read a change. A src set or removed under a srcdoc
 * navigates nothing and stamps nothing, so a srcdoc navigation the host has
 * not followed keeps its own act. Only while the cluster has a hook, since no
 * frame is made otherwise, and only for an iframe a wrapper stands for, whose record
 * keeps the instant: one with no wrapper at the act (the parser's,
 * markup's), or whose wrapper was collected before the host asked, begins
 * when the host starts its navigation (CLOCKS.md § 5). The same acts take
 * a frame's blob address's entry (§ A frame's blob address, below), for
 * every iframe they meet, wrapped or not. A subtree
 * placed with no iframe in it leaves the placement stamp still, which keeps
 * an ordinary insertion to one compare. */
static void frame_act_stamp(os64_dom_t *dom, const os64_html_node_t *node, uint64_t *now)
{
    DValue *entry = d_find(dom, node);
    DValueMore *more = entry ? d_more(dom, NULL, entry) : NULL;
    if (!more) return;
    if (!*now) *now = d_host_now_us(dom);
    more->frame_act_us = *now;
}

static void frame_blob_note(os64_dom_t *dom, const os64_html_node_t *element);
static void frame_blob_follow(os64_dom_t *dom, const os64_html_change_t *change);
static void frame_policies_follow(os64_dom_t *dom, const os64_html_change_t *change);
static void frame_policies_asked(os64_dom_t *dom, const os64_html_node_t *element);
static size_t frame_policies_row(const os64_dom_t *dom, const os64_html_node_t *element);
static void frame_policies_drop_at(os64_dom_t *dom, size_t i);

void d_frame_act(os64_dom_t *dom, const os64_html_change_t *change)
{
    /* Before the hook's test: rows made while it was set still go with
     * their elements once it is not. */
    if (dom->frame_blobs.count) frame_blob_follow(dom, change);
    if (dom->frame_policies.count) frame_policies_follow(dom, change);
    if (!dom->cluster || !dom->cluster->frame_wanted) return;
    uint64_t now = 0;
    if (change->kind == OS64_HTML_CHANGE_ATTR) {
        bool srcdoc = !change->attr_ns && change->attr_local && !os64_strcmp(change->attr_local, "srcdoc");
        bool src = !change->attr_ns && change->attr_local && !os64_strcmp(change->attr_local, "src");
        if ((src || srcdoc) && frame_iframe(change->target) && frame_connected(dom, change->target)) {
            if (srcdoc || !os64_html_attr_ns(change->target, NULL, "srcdoc"))
                frame_act_stamp(dom, change->target, &now);
            frame_blob_note(dom, change->target);
            frame_policies_asked(dom, change->target);
        }
        return;
    }
    /* A record of what left alone (a fragment emptied, a subtree on its way
     * to another place) comes before the record of the placing and after
     * the stamp moved: the compare waits for the record that added. */
    if (change->kind != OS64_HTML_CHANGE_CHILDREN || change->nadded == 0) return;
    uint64_t placed = os64_html_iframe_placed(dom->document);
    if (placed == dom->frame_act_placed) return;
    dom->frame_act_placed = placed;
    const os64_html_node_t *run = change->added;
    for (size_t i = 0; i < change->nadded && run; i++, run = run->next)
        for (const os64_html_node_t *node = run; node; node = frame_subtree_next(run, node))
            if (frame_iframe(node) && frame_connected(dom, node)) {
                frame_act_stamp(dom, node, &now);
                frame_blob_note(dom, node);
                /* One change can take an iframe out and put it in again. */
                size_t row = frame_policies_row(dom, node);
                if (row < dom->frame_policies.count) frame_policies_drop_at(dom, row);
            }
}

uint64_t os64_dom_frame_act_take(os64_dom_t *holder, const os64_html_node_t *element)
{
    if (!holder || !element || holder->closed) return 0;
    DValue *entry = d_find(holder, element);
    if (!entry || !entry->more) return 0;
    uint64_t at = entry->more->frame_act_us;
    entry->more->frame_act_us = 0;
    return at;
}

/* ── A frame's blob address (dom/frames.h § A FRAME'S BLOB ADDRESS) ───────
 * HTML parses an iframe's src, a blob: address's entry with it, where the
 * frame is connected or its src set, inside the script's call; the host
 * meets the frame a pass later, when the page may have revoked the address.
 * So THE ACT's walk takes the entry then, as the element's document's blob
 * origin, and the binding's table keeps it, one row an iframe, until the
 * host takes it (os64_dom_frame_blob_take). A row is made only for a src
 * that is a blob: address the take finds, so a frame of any other address
 * costs a resolve of its src (the resolver's scratch, freed before it
 * returns) and a look through the rows (at most D_FRAME_BLOBS_MAX) for its
 * own, and keeps nothing.
 *
 * A row's element is BORROWED, as the Window's name index borrows its
 * elements (window_index.inc), and safely so: an element leaves the tree
 * by a change whose record names it or a subtree holding it, and that
 * record drops the row (frame_blob_follow); or with its whole document, at
 * a kept window's promote, which tells the listener nothing and lets every
 * row go (keep_settle); and the rows go when the listener stops
 * (d_frame_blobs_release). A node hold
 * would have to be let go inside that record, where it could reclaim the
 * removed subtree under the consumers still reading it. */

static void frame_blob_drop_at(os64_dom_t *dom, size_t i)
{
    os64_dom_blob_release(dom->frame_blobs.at[i].blob);
    dom->frame_blobs.at[i] = dom->frame_blobs.at[--dom->frame_blobs.count];
}

static size_t frame_blob_row(const os64_dom_t *dom, const os64_html_node_t *element)
{
    size_t i = 0;
    while (i < dom->frame_blobs.count && dom->frame_blobs.at[i].element != element) i++;
    return i;
}

/* Room for one row more: the inline rows, then one block grown by doubling
 * up to D_FRAME_BLOBS_MAX. False at the cap or with no memory to grow. */
static bool frame_blob_room(os64_dom_t *dom)
{
    if (!dom->frame_blobs.at) {
        dom->frame_blobs.at = dom->frame_blobs.few;
        dom->frame_blobs.capacity = sizeof(dom->frame_blobs.few) / sizeof(dom->frame_blobs.few[0]);
    }
    if (dom->frame_blobs.count < dom->frame_blobs.capacity) return true;
    if (dom->frame_blobs.capacity >= D_FRAME_BLOBS_MAX) return false;
    size_t capacity = dom->frame_blobs.capacity * 2;
    if (capacity > D_FRAME_BLOBS_MAX) capacity = D_FRAME_BLOBS_MAX;
    DFrameBlob *grown = d_alloc_kind(dom, capacity * sizeof(*grown), OS64_DOM_MEM_COLLECTION);
    if (!grown) return false;
    os64_memcpy(grown, dom->frame_blobs.at, dom->frame_blobs.count * sizeof(*grown));
    if (dom->frame_blobs.at != dom->frame_blobs.few) d_free(dom, dom->frame_blobs.at);
    dom->frame_blobs.at = grown;
    dom->frame_blobs.capacity = capacity;
    return true;
}

/* The row of a connected iframe whose src or srcdoc was set or removed, or
 * that was connected: its old entry let go, and the entry its src names now
 * taken, when it has no srcdoc and the take finds one and there is room.
 * The src is resolved first, by the resolver the frame's navigation uses,
 * so any spelling it reads as a blob: address (a scheme in capitals,
 * leading spaces, a tab or a newline inside it) is the one tested here. */
static void frame_blob_note(os64_dom_t *dom, const os64_html_node_t *element)
{
    os64_dom_blob_t *blob = NULL;
    const os64_html_attr_t *src = os64_html_attr_ns(element, NULL, "src");
    if (src && dom->options.blobs && !dom->departure_finished && !os64_html_attr_ns(element, NULL, "srcdoc")) {
        char url[OS64_DOM_URL_MAX];
        if (os64_dom_resolve(dom->document, d_fallback_base(dom), src->value, url, sizeof(url)))
            blob = d_blob_url_take(dom, url); // which answers any other scheme NULL, unlocked
    }
    size_t i = frame_blob_row(dom, element);
    if (i < dom->frame_blobs.count) {
        if (!blob) {
            frame_blob_drop_at(dom, i);
            return;
        }
        os64_dom_blob_release(dom->frame_blobs.at[i].blob);
        dom->frame_blobs.at[i].blob = blob;
        return;
    }
    if (!blob) return;
    if (!frame_blob_room(dom)) {
        os64_dom_blob_release(blob);
        return;
    }
    dom->frame_blobs.at[dom->frame_blobs.count++] = (DFrameBlob){element, blob};
}

/* A change that removed anything drops the rows of the iframes it took out
 * of the document (frame_connected reads each row's element, connected
 * until this record, alive while the record is told). */
static void frame_blob_follow(os64_dom_t *dom, const os64_html_change_t *change)
{
    if (change->kind != OS64_HTML_CHANGE_CHILDREN || change->nremoved == 0) return;
    for (size_t i = 0; i < dom->frame_blobs.count;)
        if (frame_connected(dom, dom->frame_blobs.at[i].element)) i++;
        else frame_blob_drop_at(dom, i);
}

void d_frame_blobs_release(os64_dom_t *dom)
{
    while (dom->frame_blobs.count) frame_blob_drop_at(dom, dom->frame_blobs.count - 1);
    if (dom->frame_blobs.at && dom->frame_blobs.at != dom->frame_blobs.few) d_free(dom, dom->frame_blobs.at);
    dom->frame_blobs.at = NULL;
    dom->frame_blobs.capacity = 0;
}

void d_frame_unmark(DBrowsingContext *context)
{
    const os64_html_node_t *element = context->frame_element;
    if (!element) return;
    os64_html_iframe_navigate_clear(element);
    os64_dom_t *holder = context->parent ? context->parent->active : NULL;
    if (!holder) return;
    size_t i = frame_blob_row(holder, element);
    if (i < holder->frame_blobs.count) frame_blob_drop_at(holder, i);
}

os64_dom_blob_t *os64_dom_frame_blob_take(os64_dom_t *holder, const os64_html_node_t *element, const char *url)
{
    if (!holder || !element || !url) return NULL;
    size_t i = frame_blob_row(holder, element);
    if (i == holder->frame_blobs.count) return NULL;
    os64_dom_blob_t *blob = os64_dom_blob_hold(holder->frame_blobs.at[i].blob);
    frame_blob_drop_at(holder, i);
    if (d_blob_names(blob, url)) return blob;
    os64_dom_blob_release(blob);
    return NULL;
}

/* ── A frame's policies (dom/frames.h § A FRAME'S POLICIES) ──────────────
 * The policies in force when an iframe was inserted, or its address asked
 * for, are the document's own until the document's change, so nothing is
 * kept until then: the change gives each connected iframe a row with the
 * list as it was, but for those a <meta> came with and before, which were
 * inserted under what it says. One the host met long ago gets a row too, which its next
 * ask puts right (frame_policies_asked) and its removal drops, so an iframe
 * put in again is born under the policies of that insertion. The elements
 * are borrowed, on the grounds of the blob rows above, and the rows go
 * where theirs do. */
static size_t frame_policies_row(const os64_dom_t *dom, const os64_html_node_t *element)
{
    size_t i = 0;
    while (i < dom->frame_policies.count && dom->frame_policies.at[i].element != element) i++;
    return i;
}

static void frame_policies_drop_at(os64_dom_t *dom, size_t i)
{
    way_csp_release(dom->frame_policies.at[i].born);
    way_csp_release(dom->frame_policies.at[i].asked);
    dom->frame_policies.at[i] = dom->frame_policies.at[--dom->frame_policies.count];
}

void d_frame_policies_note(os64_dom_t *dom, way_csp_list_t *was, way_policy_t referrer,
                           const os64_html_node_t *put, const os64_html_node_t *end)
{
    if (!dom->cluster || !dom->cluster->frame_wanted || os64_html_iframe_count(dom->document) == 0) return;
    const os64_html_node_t *root = dom->document->document;
    bool after = false;
    for (const os64_html_node_t *node = root; node; node = frame_subtree_next(root, node)) {
        if (node == put) after = true;
        if (node == end) after = false;
        if (after || !frame_iframe(node) || frame_policies_row(dom, node) < dom->frame_policies.count) continue;
        if (dom->frame_policies.count == dom->frame_policies.capacity) {
            size_t capacity = dom->frame_policies.capacity ? dom->frame_policies.capacity * 2 : 8;
            DFramePolicies *grown = d_alloc_kind(dom, capacity * sizeof(*grown), OS64_DOM_MEM_COLLECTION);
            if (!grown) return;
            if (dom->frame_policies.count)
                os64_memcpy(grown, dom->frame_policies.at, dom->frame_policies.count * sizeof(*grown));
            d_free(dom, dom->frame_policies.at);
            dom->frame_policies.at = grown;
            dom->frame_policies.capacity = capacity;
        }
        dom->frame_policies.at[dom->frame_policies.count++] =
            (DFramePolicies){node, way_csp_hold(was), way_csp_hold(was), referrer, referrer, false};
    }
}

/* `element`'s address is asked for now, under the policies of now. */
static void frame_policies_asked(os64_dom_t *dom, const os64_html_node_t *element)
{
    size_t i = frame_policies_row(dom, element);
    if (i == dom->frame_policies.count) return;
    way_csp_release(dom->frame_policies.at[i].asked);
    dom->frame_policies.at[i].asked = way_csp_hold(dom->policies);
    dom->frame_policies.at[i].asked_referrer = dom->referrer_policy;
}

static void frame_policies_follow(os64_dom_t *dom, const os64_html_change_t *change)
{
    if (change->kind != OS64_HTML_CHANGE_CHILDREN || change->nremoved == 0) return;
    for (size_t i = 0; i < dom->frame_policies.count;)
        if (frame_connected(dom, dom->frame_policies.at[i].element)) i++;
        else frame_policies_drop_at(dom, i);
}

void d_frame_policies_release(os64_dom_t *dom)
{
    while (dom->frame_policies.count) frame_policies_drop_at(dom, dom->frame_policies.count - 1);
    d_free(dom, dom->frame_policies.at);
    dom->frame_policies.at = NULL;
    dom->frame_policies.capacity = 0;
}

bool os64_dom_frame_policies_take(os64_dom_t *holder, const os64_html_node_t *element, bool born,
                                  way_csp_list_t **policies, way_policy_t *referrer)
{
    *policies = NULL;
    *referrer = WAY_POLICY_UNSAID;
    if (!holder || !element || holder->closed) return false;
    size_t i = frame_policies_row(holder, element);
    if (i == holder->frame_policies.count) return false;
    DFramePolicies *row = &holder->frame_policies.at[i];
    if (born) {
        if (row->born_taken) return false;
        *policies = row->born;
        *referrer = row->born_referrer;
        row->born = NULL;
        row->born_taken = true;
        return true;
    }
    *policies = row->asked;
    *referrer = row->asked_referrer;
    row->asked = NULL;
    frame_policies_drop_at(holder, i);
    return true;
}

static void frame_watch_start(os64_dom_t *holder)
{
    if (holder->frame_watching) return;
    d_mutation_register(holder, &holder->frame_watch, frame_watch);
    holder->frame_watching = true;
}

bool os64_dom_frame_unturned(const os64_dom_t *holder, const os64_html_node_t *element)
{
    return holder && holder->cluster && holder->cluster->connects_turning != 0 &&
        os64_html_iframe_birth_owed(element);
}

/* An iframe with no live context, connected in a document that is the
 * active one of a context not removed, is offered to the host's hook
 * (dom/frames.h § THE HOST'S HOOK), which may make the child then and
 * there. Not under a
 * provider loan, since a child's creation refuses one, and not again once
 * the hook has made nothing for it: that element is marked refused
 * (D_BINDING_FRAME_REFUSED) until it is removed or moved. Nor, unmarked,
 * while a list of connected nodes is turned and the iframe is still owed
 * its birth load: its turn has not come (birth_load.inc), so it has no
 * window yet, and it is asked again once it has. -1 with an exception
 * pending when the task failed meanwhile (the runtime's budget, which the
 * hook runs inside), so the reader throws; 0 otherwise, whatever the host
 * did. */
int d_frame_ask(os64_dom_t *holder, JSContext *ctx, const os64_html_node_t *element)
{
    os64_dom_cluster_t *cluster = holder ? holder->cluster : NULL;
    if (!cluster || !cluster->frame_wanted || cluster->provider_borrows ||
        (element->binding & D_BINDING_FRAME_REFUSED) || os64_dom_frame_unturned(holder, element))
        return 0;
    DBrowsingContext *parent = holder->browsing_context;
    if (!parent || parent->discarded || parent->frame_removed || parent->active != holder ||
        !d_delivery_active(holder) || !frame_connected(holder, element))
        return 0;
    cluster->frame_wanted(cluster->frame_wanted_opaque, holder, element);
    if (!d_work_check(holder, ctx, "Making the frame exceeded the script budget")) return -1;
    if (!d_frame_child(parent, element)) {
        os64_html_set_binding(element, (uint8_t)(element->binding | D_BINDING_FRAME_REFUSED));
        holder->frame_refusals++;
        frame_watch_start(holder);
        /* A refused frame is never loaded: its entry is let go. */
        size_t row = frame_blob_row(holder, element);
        if (row < holder->frame_blobs.count) frame_blob_drop_at(holder, row);
    }
    return 0;
}

/* Invariant 1's binding half (IFRAME.md § Sandbox): a frame's document is
 * refused at least what the document holding the frame is refused now. */
static bool sandbox_fits(const DBrowsingContext *parent, uint32_t word)
{
    uint32_t held = parent && parent->active ? parent->active->options.sandbox : 0;
    return (held & ~word) == 0;
}

/* Every check a replacement or discard makes, changing nothing, so the door
 * can make a candidate's window identity after it and publish with nothing
 * left that could refuse. `unprepared` is the door's: its candidate's
 * identity is made after this check, so an unprepared candidate passes here
 * (the door itself refuses one with any identity, d_window_identity_fit).
 * The hidden replace takes a candidate prepared already (a context whose
 * outgoing Window has its identity needs one). */
static os64_js_status_t context_change_check(DBrowsingContext *context, uint64_t expected,
    os64_dom_t *candidate, bool discard, bool unprepared, os64_js_outcome_t *outcome)
{
    os64_dom_cluster_t *cluster = context ? context->cluster : NULL;
    os64_js_status_t status = d_browsing_quiescent(cluster, outcome);
    if (status != OS64_JS_OK) return status;
    if (!context_member(cluster, context) || context->discarded ||
        expected != context->generation || (!discard && !context_candidate(cluster, candidate)) ||
        (!discard && !sandbox_fits(context->parent, candidate->options.sandbox)))
        return outcome->status = OS64_JS_BAD_ARGUMENT;
    /* Identity preparation is fallible and precedes the commit. Refuse an
     * unprepared replacement, or one prepared for a different context,
     * before retiring the outgoing document or any descendant. */
    if (!discard && ((!unprepared && context->window->window_identity && !candidate->window_identity) ||
        (candidate->window_identity && candidate->window_identity != context->proxy)))
        return outcome->status = OS64_JS_BAD_ARGUMENT;
    if (context->generation == UINT64_MAX) return outcome->status = OS64_JS_ADMISSION_REFUSED;
    /* Check the complete descendant set before retiring any document. A name
     * or script-facing cache is not consulted while selecting these records. */
    for (DBrowsingContext *at = cluster->contexts; at; at = at->registry_next)
        if (!at->discarded && context_descendant(at, context) && at->generation == UINT64_MAX)
            return outcome->status = OS64_JS_ADMISSION_REFUSED;
    return OS64_JS_OK;
}

/* Each descendant of `context` is retired and discarded and lets go of its
 * frame element; one that asked for a window is marked ended_owed, which
 * the caller pays once its commit is whole (context_change_ended).
 * `removed` is context_retire's, the reason `context` itself goes with;
 * `ends`, whether their windows end (context_window_ends). Allocation-free,
 * no host callback, no engine entry. */
static void context_discard_descendants(DBrowsingContext *context, bool removed, bool ends)
{
    for (DBrowsingContext *at = context->cluster->contexts; at; at = at->registry_next) {
        if (at->discarded || !context_descendant(at, context)) continue;
        if (ends) os64_dom_blob_revoke_own(at->active);
        context_retire(at->active, removed);
        context_release_frame(at);
        context_unlink(at);
        at->active = NULL;
        at->discarded = true;
        at->initial = false;
        at->ended_owed = at->asked_window;
        at->generation++;
    }
}

/* Whether a context change ends the windows it retires, which takes the
 * blob URLs each named with it (os64_dom_blob_revoke_own, BLOB_URLS.md
 * § 6): a replacement, whose next document has a window of its own, and a
 * discard for the frame's removal. A discard for any other reason revokes
 * nothing, as libdom cannot tell its reasons apart: one is the page's own
 * teardown, whose departed page stays on screen until the next is laid out
 * and whose store goes whole with its host; another is a host's discard of
 * a frame's descendants ahead of that frame's next document, whose windows
 * do end, so that host revokes them itself (os64_dom_blob_revoke_own). */
static bool context_window_ends(bool discard, bool removed)
{
    return !discard || removed;
}

/* The commit: allocation-free, no host callback, no engine entry. The
 * descendants go (context_discard_descendants); a discarded context lets go
 * of its frame element too, a replaced one keeps it. `removed` (a discard's
 * only) is context_retire's. */
static void context_change_commit(DBrowsingContext *context, os64_dom_t *candidate, bool discard, bool removed)
{
    bool ends = context_window_ends(discard, removed);
    if (ends) os64_dom_blob_revoke_own(context->active);
    context_retire(context->active, discard && removed);
    context_discard_descendants(context, discard && removed, ends);
    context->active = discard ? NULL : candidate;
    context->generation++;
    context->initial = false;
    if (discard) {
        context_release_frame(context);
        context_unlink(context);
        context->discarded = true;
        context->ended_owed = context->asked_window;
    } else {
        /* The context's name outlives the document, a top-level one's as a
         * frame's, whatever the new document's origin or site: Chrome 159
         * keeps it across both (the frames-f3 kit's chrome_f38.txt, t_xback
         * and w_opener_null). It is cleared only when a navigation commits
         * into another browsing context group by the opener policy, and the
         * group is the host's to know (dom/windows.h § THE WINDOW'S NAME). */
        context->window = candidate;
        candidate->browsing_context = context;
    }
}

static os64_js_status_t context_change(DBrowsingContext *context, uint64_t expected,
    os64_dom_t *candidate, bool discard, bool removed, os64_js_outcome_t *outcome)
{
    os64_js_status_t status = context_change_check(context, expected, candidate, discard, false, outcome);
    if (status != OS64_JS_OK) return status;
    context_change_commit(context, candidate, discard, removed);
    context_change_ended(context->cluster);
    return OS64_JS_OK;
}

os64_js_status_t d_browsing_context_replace(DBrowsingContext *context, uint64_t expected,
    os64_dom_t *candidate, os64_js_outcome_t *outcome)
{
    return context_change(context, expected, candidate, false, false, outcome);
}

os64_js_status_t d_browsing_context_discard(DBrowsingContext *context, uint64_t expected,
    os64_js_outcome_t *outcome)
{
    return context_change(context, expected, NULL, true, true, outcome);
}

os64_dom_t *d_browsing_context_target(const DBrowsingContext *context, uint64_t expected)
{
    return context && !context->discarded && expected == context->generation &&
        d_delivery_active(context->active) ? context->active : NULL;
}

uint64_t d_browsing_context_generation(const DBrowsingContext *context)
{
    return context ? context->generation : 0;
}

DBrowsingContext *d_browsing_context_parent(const DBrowsingContext *context)
{
    return context ? context->parent : NULL;
}

DBrowsingContext *d_browsing_context_top(const DBrowsingContext *context)
{
    if (!context) return NULL;
    while (context->parent) context = context->parent;
    return (DBrowsingContext *)context;
}

DBrowsingContext *d_browsing_context_child(const DBrowsingContext *context, size_t index)
{
    DBrowsingContext *child = context && !context->discarded ? context->first_child : NULL;
    while (child && index--) child = child->next_sibling;
    return child;
}

const char *d_browsing_context_name(const DBrowsingContext *context)
{
    return context ? context->name : NULL;
}

size_t d_browsing_context_name_length(const DBrowsingContext *context)
{
    return context ? context->name_length : 0;
}

/* ── THE WINDOW'S NAME (dom/windows.h) ──────────────────────────────────────
 * One store at a time: a binding in a context reads and writes the
 * context's name, and the binding's own pair is used only by one that is in
 * no cluster (yonder's frames off), which can never be given a context. A
 * cluster's member waiting for its context has neither. */
const char *os64_dom_window_name(const os64_dom_t *dom, size_t *length)
{
    size_t unused;
    if (!length) length = &unused;
    *length = 0;
    if (!dom) return NULL;
    const DBrowsingContext *context = dom->browsing_context;
    if (context) {
        if (context->discarded || context->active != dom) return NULL;
        *length = context->name_length;
        return context->name;
    }
    if (dom->cluster) return NULL;
    *length = dom->frameless_name_length;
    return dom->frameless_name ? dom->frameless_name : "";
}

/* The frameless store's write: a copy in the binding's memory, the old one
 * freed once the new one is had. */
os64_js_status_t d_frameless_name_store(os64_dom_t *dom, const char *name, size_t length)
{
    if (length == SIZE_MAX) return OS64_JS_ADMISSION_REFUSED;
    char *stored = d_alloc(dom, length + 1);
    if (!stored) return OS64_JS_ADMISSION_REFUSED;
    os64_memcpy(stored, name, length);
    stored[length] = 0;
    d_free(dom, dom->frameless_name);
    dom->frameless_name = stored;
    dom->frameless_name_length = length;
    return OS64_JS_OK;
}

os64_js_status_t os64_dom_window_name_set(os64_dom_t *dom, const char *name, size_t length)
{
    if (!dom || !name) return OS64_JS_BAD_ARGUMENT;
    DBrowsingContext *context = dom->browsing_context;
    if (context) return d_browsing_context_rename(context, context->generation, dom, name, length);
    if (dom->cluster) return OS64_JS_BAD_ARGUMENT;
    return d_frameless_name_store(dom, name, length);
}

void d_window_name_free(os64_dom_t *dom)
{
    d_free(dom, dom->frameless_name);
    dom->frameless_name = NULL;
    dom->frameless_name_length = 0;
}

/* ── THE DOOR (dom/frames.h) ────────────────────────────────────────────────
 * The exported calls over the hidden ones above. What the door adds: a
 * context is never without its window identity, a candidate's identity is
 * made only once nothing can refuse its publication, a child knows its
 * frame element, and a cluster that could not guard its windows is refused. */

/* A cluster whose windows can be guarded: every member carries an origin
 * (member_access lets every realm into a binding with none), and the
 * composed callback settings are on, without which no realm's settings
 * answer and every guarded member throws. The stream callback settings
 * are the top of that constructor chain, and each flag below them is
 * checked too. */
static bool door_cluster_fit(const os64_dom_cluster_t *cluster)
{
    if (!cluster->timer_settings || !cluster->listener_settings || !cluster->scheduled_settings ||
        !cluster->handler_settings || !cluster->observer_settings || !cluster->custom_settings ||
        !cluster->synchronous_settings || !cluster->stream_callback_settings) return false;
    for (size_t i = 0; i < cluster->count; ++i)
        if (!cluster->members[i]->binding_origin) return false;
    return true;
}

/* An HTML iframe connected (shadow-including) in the active document of a
 * parent that is not itself removed (frame_removed: a frame under a removed
 * one is gone with it), which no live context holds: a context whose
 * element left the document (frame_removed) keeps its record until the host
 * discards it, and the element put back is a new frame. A link released at its holder's
 * finish leaves no record, but that holder is departed, so its document is
 * no parent's active one and the element cannot pass the first test. */
static bool door_frame_element(const DBrowsingContext *parent, const os64_html_node_t *element)
{
    const os64_dom_t *holder = parent->active;
    if (parent->frame_removed) return false;
    if (!element || !holder || !holder->document || element->kind != OS64_HTML_ELEMENT ||
        element->ns != OS64_HTML_NS_HTML || element->tag != OS64_HTML_TAG_IFRAME) return false;
    const os64_html_node_t *document = holder->document->document;
    if (os64_html_node_document(element) != document || os64_html_shadow_including_root(element) != document)
        return false;
    for (const DBrowsingContext *at = parent->cluster->contexts; at; at = at->registry_next)
        if (at->frame_element == element && !at->frame_removed) return false;
    return true;
}

/* Whether `a` comes before `b` in shadow-including tree order (a host's
 * shadow root, and its tree, before the host's children); false when they
 * are not in one tree. Allocation-free, two climbs. */
static size_t door_depth(const os64_html_node_t *node)
{
    size_t depth = 0;
    while ((node = os64_html_shadow_including_parent(node))) ++depth;
    return depth;
}

static bool door_precedes(const os64_html_node_t *a, const os64_html_node_t *b)
{
    size_t depth_a = door_depth(a), depth_b = door_depth(b);
    bool a_shallower = depth_a < depth_b;
    for (; depth_a > depth_b; --depth_a) a = os64_html_shadow_including_parent(a);
    for (; depth_b > depth_a; --depth_b) b = os64_html_shadow_including_parent(b);
    if (a == b) return a_shallower;
    for (;;) {
        const os64_html_node_t *up_a = os64_html_shadow_including_parent(a);
        const os64_html_node_t *up_b = os64_html_shadow_including_parent(b);
        if (!up_a || !up_b) return false;
        if (up_a == up_b) break;
        a = up_a;
        b = up_b;
    }
    if (os64_html_shadow_host(a)) return true;
    if (os64_html_shadow_host(b)) return false;
    for (const os64_html_node_t *at = a->next; at; at = at->next)
        if (at == b) return true;
    return false;
}

/* The hidden create appends a child last; frames[i] counts children in the
 * order they sit, so at creation the child moves before the first sibling
 * whose element follows its own, and nothing moves it later (a moved frame
 * is the host's to discard). A sibling whose element is gone from the tree
 * is passed over. */
static void door_place(DBrowsingContext *context)
{
    DBrowsingContext *parent = context->parent, *before = NULL;
    for (DBrowsingContext *at = parent->first_child; at && !before; at = at->next_sibling)
        if (at != context && at->frame_element && !at->frame_removed &&
            door_precedes(context->frame_element, at->frame_element))
            before = at;
    if (!before) return;
    context_unlink(context);
    context->next_sibling = before;
    context->previous_sibling = before->previous_sibling;
    if (before->previous_sibling) before->previous_sibling->next_sibling = context;
    else parent->first_child = context;
    before->previous_sibling = context;
}

/* The window identity, with the binding's own realm context. On failure the
 * pending exception is cleared, and the outcome says whether the runtime
 * survived (FAILED_RUNTIME) or only this attempt failed (ADMISSION_REFUSED). */
static os64_js_status_t door_identity(DBrowsingContext *context, os64_dom_t *binding,
    os64_js_outcome_t *outcome)
{
    os64_js_outcome_t access;
    JSContext *ctx = os64_js_realm_context(binding->realm, OS64_JS_ABI_ID, &access);
    if (ctx && d_window_identity_prepare(ctx, binding, context) == 0) return OS64_JS_OK;
    if (ctx) JS_FreeValue(ctx, JS_GetException(ctx));
    if (!os64_js_realm_context(binding->realm, OS64_JS_ABI_ID, &access))
        return outcome->status = access.status;
    return outcome->status = OS64_JS_ADMISSION_REFUSED;
}

/* Both creates: `born_blank` is the host's word that the binding shows a
 * frame's born about:blank (the context starts initial), which a root may
 * not say. */
static os64_dom_context_result_t door_create(os64_dom_cluster_t *cluster, os64_dom_context_t *parent,
    os64_dom_t *binding, const os64_html_node_t *frame_element, const char *name, bool born_blank,
    os64_js_outcome_t *outcome)
{
    os64_dom_context_result_t result = {0};
    if (!outcome || (parent ? d_context_creatable(cluster, outcome) : d_browsing_quiescent(cluster, outcome)) !=
            OS64_JS_OK)
        return result;
    if (!door_cluster_fit(cluster) || !context_candidate(cluster, binding) || !d_window_identity_fit(binding) ||
        (parent ? !context_member(cluster, parent) || !door_frame_element(parent, frame_element) ||
                      !sandbox_fits(parent, binding->options.sandbox)
                : frame_element != NULL || born_blank)) {
        outcome->status = OS64_JS_BAD_ARGUMENT;
        return result;
    }
    DBrowsingContext *context = d_browsing_context_create(cluster, parent, binding, name ? name : "", outcome);
    if (!context) return result;
    context->initial = born_blank;
    if (parent) {
        context->frame_holder = parent->active;
        context->frame_element = frame_element;
        os64_html_hold(parent->active->document, frame_element);
        door_place(context);
        if (cluster->frame_wanted) frame_watch_start(parent->active);
    }
    result.consumed = true;
    if (door_identity(context, binding, outcome) == OS64_JS_OK) {
        result.context = context;
        return result;
    }
    /* No context without its identity: the fresh record is discarded, its
     * binding retired, and its element (connected, as just checked) let go.
     * The binding never ran, so it departs as no removed frame's: nothing
     * of it is owed a job. */
    context_change_commit(context, NULL, true, false);
    return result;
}

os64_dom_context_result_t os64_dom_context_create(os64_dom_cluster_t *cluster,
    os64_dom_context_t *parent, os64_dom_t *initial, const os64_html_node_t *frame_element,
    const char *name, os64_js_outcome_t *outcome)
{
    return door_create(cluster, parent, initial, frame_element, name, false, outcome);
}

os64_dom_context_result_t os64_dom_context_create_initial(os64_dom_cluster_t *cluster,
    os64_dom_context_t *parent, os64_dom_t *binding, const os64_html_node_t *frame_element,
    const char *name, os64_js_outcome_t *outcome)
{
    return door_create(cluster, parent, binding, frame_element, name, true, outcome);
}

os64_js_status_t os64_dom_context_replace(os64_dom_context_t *context, uint64_t expected,
    os64_dom_t *candidate, os64_js_outcome_t *outcome)
{
    os64_js_status_t status = context_change_check(context, expected, candidate, false, true, outcome);
    if (status != OS64_JS_OK) return status;
    if (!door_cluster_fit(context->cluster) || !d_window_identity_fit(candidate))
        return outcome->status = OS64_JS_BAD_ARGUMENT;
    status = door_identity(context, candidate, outcome);
    if (status != OS64_JS_OK) return status;
    context_change_commit(context, candidate, false, false);
    context_change_ended(context->cluster);
    return OS64_JS_OK;
}

os64_js_status_t os64_dom_context_discard(os64_dom_context_t *context, uint64_t expected, bool removed,
    os64_js_outcome_t *outcome)
{
    return context_change(context, expected, NULL, true, removed, outcome);
}

/* Asked through d_frame_ask, by frames.c's getters and the window's readers.
 * No record of the asked element is kept: the hook runs no author script, so
 * the reader cannot be entered again under it, and every call that could
 * change a published context refuses there through the full quiescence
 * check. A hook set where contexts already have frames starts the removal
 * watch on their holders, and a frame whose iframe is out of its holder's
 * document when the hook is set reads as removed from then on, with every
 * frame under it. An iframe moved within the document while there was no
 * hook is not seen: no record was read for it, and it is still there. */
os64_js_status_t os64_dom_frames_wanted(os64_dom_cluster_t *cluster, os64_dom_frame_wanted_fn wanted,
    void *opaque, os64_js_outcome_t *outcome)
{
    os64_js_status_t status = d_browsing_quiescent(cluster, outcome);
    if (status != OS64_JS_OK) return status;
    cluster->frame_wanted = wanted;
    cluster->frame_wanted_opaque = wanted ? opaque : NULL;
    if (wanted)
        for (DBrowsingContext *at = cluster->contexts; at; at = at->registry_next) {
            if (at->discarded || !at->frame_element || !at->frame_holder) continue;
            frame_watch_start(at->frame_holder);
            if (!at->frame_removed && !frame_connected(at->frame_holder, at->frame_element))
                frame_remove_subtree(at);
        }
    return OS64_JS_OK;
}

uint64_t os64_dom_context_generation(const os64_dom_context_t *context)
{
    return d_browsing_context_generation(context);
}

os64_dom_t *os64_dom_context_active(const os64_dom_context_t *context, uint64_t expected)
{
    return d_browsing_context_target(context, expected);
}

bool os64_dom_context_removed(const os64_dom_context_t *context)
{
    return context && context->frame_removed;
}

uint64_t os64_dom_cluster_frames_removed(const os64_dom_cluster_t *cluster)
{
    return cluster ? cluster->frames_removed : 0;
}

uint64_t os64_dom_cluster_quiet_acts(const os64_dom_cluster_t *cluster)
{
    return cluster ? cluster->quiet_acts : 0;
}

os64_dom_context_t *os64_dom_context_parent(const os64_dom_context_t *context)
{
    return d_browsing_context_parent(context);
}

os64_dom_context_t *os64_dom_context_top(const os64_dom_context_t *context)
{
    return d_browsing_context_top(context);
}

os64_dom_context_t *os64_dom_context_child(const os64_dom_context_t *context, size_t index)
{
    return d_browsing_context_child(context, index);
}

const os64_html_node_t *os64_dom_context_frame_element(const os64_dom_context_t *context,
    os64_dom_t **holder)
{
    if (holder) *holder = context ? context->frame_holder : NULL;
    return context ? context->frame_element : NULL;
}
