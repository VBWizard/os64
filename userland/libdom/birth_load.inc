/* THE BIRTH LOAD (internal.h § THE BIRTH LOAD, frames.h § THE BORN BLANK'S
 * LOAD). Included after browsing_context.inc, whose frame tests it shares.
 *
 * Every door turns each iframe the same way: the debt is read again at the
 * iframe's turn (a listener of an earlier load may have removed it, which
 * ended the debt, or moved it, whose own insertion took the new one), taken
 * before anything is dispatched, and then the load dispatched when the take
 * answers that it is the iframe's and something hears it. A door that stops
 * early takes the debts left in what it holds (birth_rest_take), so none
 * waits for a later turn. The lists are held across the dispatches, so a
 * listener can free nothing a later turn reads. */

bool d_birth_iframe(const os64_html_node_t *node)
{
    return frame_iframe(node);
}

/* Whether a load at `iframe`, its debt just taken, is dispatched by
 * `owner`, the binding whose document holds it: frames on, the window
 * active in a context not removed, the iframe in its document's tree,
 * room under the depth bound, and something to hear it. A count of `load`
 * listeners anywhere in the cluster is conservative (a window's or an
 * image's says yes too); the iframe's own `onload` is the one content
 * attribute that can, since `load` does not bubble. */
static bool birth_heard(os64_dom_t *owner, const os64_html_node_t *iframe)
{
    os64_dom_cluster_t *cluster = owner->cluster;
    const DBrowsingContext *context = owner->browsing_context;
    if (cluster == NULL || cluster->frame_wanted == NULL || context == NULL || context->discarded ||
        context->frame_removed || context->active != owner || !d_delivery_active(owner) ||
        !frame_connected(owner, iframe) || cluster->births_firing >= D_BIRTH_DEPTH_MAX)
        return false;
    if (os64_html_attr(iframe, "onload") != NULL) return true;
    for (size_t i = 0; i < cluster->count; ++i)
        if (cluster->members[i]->listen_counts[D_EVENT_LOAD] != 0) return true;
    return false;
}

static JSValue birth_event(os64_dom_t *dom, JSContext *ctx, void *arg)
{
    (void)arg;
    return d_event_new(dom, ctx, "load", false, false, true);
}

/* An iframe's turn inside the script now running: its load in the realm of
 * the binding whose document holds it, which need not be the caller's. */
static int birth_fire(os64_dom_t *dom, const os64_html_node_t *iframe)
{
    if (!os64_html_iframe_birth_take(iframe)) return 0;
    os64_dom_t *owner = d_owner(dom, iframe);
    if (owner == NULL || !birth_heard(owner, iframe)) return 0;
    os64_js_outcome_t access;
    JSContext *ctx = os64_js_realm_context(owner->realm, OS64_JS_ABI_ID, &access);
    if (ctx == NULL) return 0;
    JSValue event = birth_event(owner, ctx, NULL);
    if (JS_IsException(event)) return -1;
    os64_dom_cluster_t *cluster = owner->cluster;
    cluster->births[cluster->births_firing++] = iframe;
    int result = d_dispatch(owner, ctx, event, iframe);
    cluster->births_firing--;
    JS_FreeValue(ctx, event);
    return result < 0 ? -1 : 0;
}

/* While a list is turned, an iframe still owed is one whose turn has not
 * come (HTML's post-connection steps run node by node): the cluster counts
 * the lists in hand, and d_frame_ask makes such an iframe no window, so a
 * script or a listener earlier in the list reads its `contentWindow` null
 * as other browsers do. The count is the cluster's, so an iframe owed in a
 * frame no script has admitted (whose births wait for that frame's turn)
 * reads null too while some list is turned. */
static os64_dom_cluster_t *connects_begin(os64_dom_t *dom)
{
    if (dom->cluster != NULL) dom->cluster->connects_turning++;
    return dom->cluster;
}

static void connects_end(os64_dom_cluster_t *cluster)
{
    if (cluster != NULL) cluster->connects_turning--;
}

/* A door stopped before the end of what it holds: each iframe left there
 * has its debt taken unheard (a script left is not an iframe and is
 * passed over: its door has rules of its own). */
static void birth_rest_take(const os64_html_node_t *const *nodes, size_t from, size_t count)
{
    for (size_t i = from; i < count; i++) (void)os64_html_iframe_birth_take(nodes[i]);
}

int d_connected_run(os64_dom_t *dom, const os64_html_node_t *const *nodes, size_t count)
{
    int result = 0;
    size_t i = 0;
    os64_dom_cluster_t *turning = connects_begin(dom);
    for (; i < count && result == 0; i++)
        if (frame_iframe(nodes[i]) ? birth_fire(dom, nodes[i]) < 0 : d_script_connected(dom, &nodes[i], 1) < 0)
            result = -1;
    birth_rest_take(nodes, i, count);
    connects_end(turning);
    return result;
}

/* The owed iframes under `root` in a binding's document (its descendants,
 * in shadow-including tree order), held: eight in place, more allocated. */
typedef struct {
    const os64_html_node_t *few[8];
    const os64_html_node_t **list;
    size_t count;
} BirthList;

static size_t births_find(const os64_html_node_t *root, const os64_html_node_t **out, size_t cap)
{
    size_t count = 0;
    for (const os64_html_node_t *at = os64_html_shadow_including_next(root, root); at != NULL;
         at = os64_html_shadow_including_next(root, at))
        if (os64_html_iframe_birth_owed(at)) {
            if (count < cap) out[count] = at;
            count++;
        }
    return count;
}

/* False when there is nothing to turn: no iframe owed, or no memory for the
 * list, in which case every debt under `root` is taken and none heard. */
static bool births_list(os64_dom_t *dom, const os64_html_node_t *root, BirthList *b)
{
    b->list = b->few;
    b->count = 0;
    if (os64_html_iframe_count(dom->document) == 0) return false;
    b->count = births_find(root, b->few, 8);
    if (b->count > 8) {
        b->list = d_alloc(dom, b->count * sizeof(*b->list));
        if (b->list == NULL) {
            for (const os64_html_node_t *at = os64_html_shadow_including_next(root, root); at != NULL;
                 at = os64_html_shadow_including_next(root, at))
                os64_html_iframe_birth_take(at);
            b->count = 0;
            return false;
        }
        births_find(root, b->list, b->count);
    }
    for (size_t i = 0; i < b->count; i++) os64_html_hold(dom->document, b->list[i]);
    return b->count != 0;
}

static void births_unlist(os64_dom_t *dom, BirthList *b)
{
    for (size_t i = 0; i < b->count; i++) os64_html_release(dom->document, b->list[i]);
    if (b->list != b->few) d_free(dom, b->list);
}

int d_births_under(os64_dom_t *dom, const os64_html_node_t *root)
{
    BirthList b;
    if (dom->closed || dom->cluster == NULL || dom->cluster->frame_wanted == NULL || !births_list(dom, root, &b))
        return 0;
    int result = 0;
    size_t i = 0;
    os64_dom_cluster_t *turning = connects_begin(dom);
    for (; i < b.count && result == 0; i++) result = birth_fire(dom, b.list[i]);
    birth_rest_take(b.list, i, b.count);
    connects_end(turning);
    births_unlist(dom, &b);
    return result;
}

/* A walk of the whole document only when the placement stamp has moved
 * since this window's last one: a debt is made only by a link that moves
 * the stamp, and a walk takes every debt it lists, so a write that placed
 * no iframe pays one compare. The stamp is kept before the walk, so an
 * iframe placed by a listener during it moves the stamp past it; a door
 * that walks a subtree keeps none, and the next whole walk looks again. */
int d_births_nested(os64_dom_t *window)
{
    if (window->closed || window->cluster == NULL || window->cluster->frame_wanted == NULL) return 0;
    uint64_t placed = os64_html_iframe_placed(window->document);
    if (placed == window->births_placed) return 0;
    window->births_placed = placed;
    return d_births_under(window, window->document->document);
}

/* A task whose outcome ends the runtime's work dispatches nothing more:
 * the debts after it are taken unheard. */
static bool birth_stops(os64_js_status_t status)
{
    return status == OS64_JS_LIMIT || status == OS64_JS_CANCELLED || status == OS64_JS_HOST_FAILURE ||
        status == OS64_JS_FAILED_RUNTIME;
}

bool os64_dom_births(os64_dom_t *dom, os64_js_outcome_t *outcome)
{
    if (outcome == NULL) return false;
    os64_memset(outcome, 0, sizeof(*outcome));
    BirthList b;
    if (dom == NULL || dom->closed || dom->document == NULL || !births_list(dom, dom->document->document, &b))
        return false;
    bool ran = false, stopped = false;
    os64_dom_cluster_t *turning = connects_begin(dom);
    for (size_t i = 0; i < b.count; i++) {
        const os64_html_node_t *iframe = b.list[i];
        if (!os64_html_iframe_birth_take(iframe) || stopped || !birth_heard(dom, iframe)) continue;
        os64_dom_cluster_t *cluster = dom->cluster;
        /* d_host_dispatch folds into the outcome it is given. */
        os64_js_outcome_t one = {0};
        cluster->births[cluster->births_firing++] = iframe;
        d_host_dispatch(dom, iframe, NULL, "load", birth_event, NULL, NULL, &one);
        cluster->births_firing--;
        d_outcome_fold(outcome, &one);
        ran = true;
        stopped = birth_stops(one.status);
    }
    connects_end(turning);
    births_unlist(dom, &b);
    return ran;
}

bool d_birth_hearing(const os64_dom_t *window)
{
    const DBrowsingContext *context = window->browsing_context;
    const os64_dom_cluster_t *cluster = window->cluster;
    if (context == NULL || cluster == NULL || context->frame_element == NULL) return false;
    for (size_t i = 0; i < cluster->births_firing; i++)
        if (cluster->births[i] == context->frame_element) return true;
    return false;
}
