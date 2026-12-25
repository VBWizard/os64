/* A PORT CROSSES A LINK (WINDOW_OPEN.md § WO.6, as built; WORKERS.md § W3,
 * as built), included by message.c, whose ports it pairs across windows,
 * and between a page and its workers.
 *
 * A link is another window's or a worker's; each lane remembers which, and
 * its asks go to that kind's provider (lanes_tell), so a far port paired
 * with another of the other kind relays between a window and a worker.
 *
 * A port sent across a link leaves a FAR port behind in its place: an
 * ordinary DPort whose `far` names a LANE, unlisted and never exposed. Its
 * partner is the port that stayed, so what that port posts reaches the far
 * port, which sends it down the lane as a PORT_POST (far_post). At the
 * other end the pack's port slot opens the same lane (d_lane_arrive): a
 * far port there too, entangled with a stand-in the record ships, which the
 * event's port takes over when it lands (d_port_land), as a port moving
 * between this runtime's own windows does. What arrives on a lane is
 * unpacked in the runtime holding it and queued at the far port's partner
 * (os64_dom_port_message); a far port whose partner is another far port
 * passes the bytes on (a relay), and drops a message carrying a port.
 *
 * The lane table is the runtime's (d_lanes): one entry a lane, holding its
 * far port STRONGLY. A port whose `onmessage` was set on a local variable
 * is held by nothing but its far partner, so without the hold the pair
 * would be collected and the other window's replies lost; other browsers
 * keep such a port too while its other end can still post to it. A lane
 * therefore ends only by close() or a give-up at either end, its port's
 * document going, the runtime retiring, or the link ending (for a
 * worker's, its terminate() or its end).
 *
 *   state       | what it is                                  | leaves by
 *   RESERVED    | asked of the host for a post not yet taken  | the post taken: SHIPPED; refused: dropped unsaid
 *   SHIPPED     | sent from here, its port now the other's    | an end disentangled: CLOSE_OWED
 *   LANDING     | arrived in a record whose event is not made | the event made: LANDED; an end disentangled: CLOSE_OWED
 *   LANDED      | arrived, its port the page's                | an end disentangled: CLOSE_OWED
 *   CLOSE_OWED  | its PORT_CLOSE owed to the link             | told at the host's settle: ended
 *
 * Any state ends without a word when the PORT_CLOSE arrives from the other
 * side or the link ends; a lane closes once.
 *
 * Every entry is libos64's heap (os64_malloc): the table is the runtime's,
 * shared by the members of a cluster, and is freed after the engine with
 * no engine call (d_lanes_free). OS64_DOM_LANES_MAX bounds it per link. */

DLanes *d_lanes(os64_dom_t *dom)
{
    return dom->cluster != NULL ? &dom->cluster->lanes : &dom->lanes;
}

static DLane *lane_find(DLanes *t, os64_dom_link_t link, uint32_t lane)
{
    for (DLane *e = t->first; e != NULL; e = e->next)
        if (e->link == link && e->lane == lane) return e;
    return NULL;
}

/* The lanes of `link` not yet closing: what OS64_DOM_LANES_MAX counts. */
static size_t lanes_open(const DLanes *t, os64_dom_link_t link)
{
    size_t open = 0;
    for (const DLane *e = t->first; e != NULL; e = e->next)
        if (e->link == link && e->state != L_CLOSE_OWED) open++;
    return open;
}

static DLane *lane_add(DLanes *t, os64_dom_link_t link, uint32_t lane, uint8_t state, bool worker)
{
    DLane *e = os64_malloc(sizeof(*e));
    if (e == NULL) return NULL;
    *e = (DLane){.next = t->first, .table = t, .link = link, .lane = lane, .state = state, .worker = worker,
                 .proxy = JS_UNDEFINED};
    t->first = e;
    return e;
}

/* Out of its table and freed; its far port, if it has one, no longer
 * names it and is returned with the table's hold. */
static JSValue lane_remove(DLane *e)
{
    for (DLane **at = &e->table->first; *at != NULL; at = &(*at)->next)
        if (*at == e) {
            *at = e->next;
            break;
        }
    if (e->state == L_CLOSE_OWED) e->table->owed--;
    JSValue proxy = e->proxy;
    DPort *x = port_of(proxy);
    if (x != NULL) x->far = NULL;
    os64_free(e);
    return proxy;
}

/* The lane over: its far port closed and disentangled, so the end paired
 * with it posts nowhere, and the table's hold released. A far port paired
 * with another (a relay) owes that lane's close in turn. Saying so on the
 * link is the caller's business. */
static void lane_end(DLane *e)
{
    JSValue proxy = lane_remove(e);
    DPort *x = port_of(proxy);
    if (x == NULL) return;
    JSRuntime *rt = x->dom->engine;
    os64_dom_t *dom = x->dom;
    x->closed = true;
    DMessage *work = pending_take(x, NULL);
    port_disentangle(rt, x);
    messages_free(dom, work);
    JS_FreeValueRT(rt, proxy);
}

/* Whether `dom` carries links of that kind: a window's through the windows
 * provider, a worker's through the workers provider. */
static bool lanes_carries(const os64_dom_t *dom, bool worker)
{
    return worker ? dom->workers.link != NULL : dom->windows.link != NULL;
}

/* The binding whose host carries the runtime's lanes of a kind: the one
 * given that provider (a window's, the top document's), found from any
 * member. */
static os64_dom_t *lanes_provider(os64_dom_t *dom, bool worker)
{
    if (lanes_carries(dom, worker)) return dom;
    if (dom->cluster != NULL)
        for (size_t i = 0; i < dom->cluster->count; i++)
            if (lanes_carries(dom->cluster->members[i], worker)) return dom->cluster->members[i];
    return NULL;
}

/* An ask of the host about a lane on a link of that kind. While the
 * runtime drains, its bindings are closed, and the provider is borrowed
 * without the delivery check: the PORT_CLOSEs a retiring runtime owes go
 * out on links that live on. */
static os64_dom_link_answer_t lanes_tell(os64_dom_t *dom, os64_dom_link_t link, const os64_dom_link_ask_t *ask,
                                         bool draining, bool worker)
{
    os64_dom_t *provider = lanes_provider(dom, worker);
    if (provider == NULL || link == OS64_DOM_NO_LINK) return OS64_DOM_LINK_CLOSED;
    if (draining) d_provider_hold(provider);
    else if (!d_provider_enter(provider)) return OS64_DOM_LINK_CLOSED;
    os64_dom_link_answer_t answer = worker ? provider->workers.link(provider->workers.opaque, link, ask)
                                           : provider->windows.link(provider->windows.opaque, link, ask);
    d_provider_leave(provider);
    return answer;
}

/* Each owed PORT_CLOSE told, and its lane ended. One the host answers
 * FULL stays owed, to be asked at the next settle, unless the runtime is
 * draining, when it ends all the same: nothing will ask again. Ending a
 * lane can owe another's close (a relay), which this settle tells too.
 * A provider that cannot be entered (its document departed, its cluster
 * poisoned or recovering) leaves the closes of its kind's lanes owed rather
 * than ending the lanes untold: the drain that follows a departure or a
 * poisoning tells them, and a settle after the recovery does. A runtime
 * with no provider of a lane's kind has no link to tell, and that lane
 * ends. */
static void lanes_settle(DLanes *t, os64_dom_t *dom, bool draining)
{
    for (DLane *e = t->first; e != NULL; e = e->next) e->tried = false;
    while (t->owed != 0) {
        DLane *e = t->first;
        while (e != NULL && (e->state != L_CLOSE_OWED || e->tried)) e = e->next;
        if (e == NULL) return;
        os64_dom_t *provider = lanes_provider(dom, e->worker);
        if (!draining && provider != NULL && !d_delivery_active(provider)) {
            e->tried = true;
            continue;
        }
        os64_dom_link_ask_t ask = {.verb = OS64_DOM_LINK_PORT_CLOSE, .lane = e->lane};
        if (lanes_tell(dom, e->link, &ask, draining, e->worker) == OS64_DOM_LINK_FULL && !draining) {
            e->tried = true;
            continue;
        }
        lane_end(e);
    }
}

void d_lanes_drain(DLanes *t, os64_dom_t *provider)
{
    for (DLane *e = t->first; e != NULL; e = e->next) lane_owe(e);
    if (provider != NULL) lanes_settle(t, provider, true);
    while (t->first != NULL) lane_end(t->first);
}

void d_lanes_free(DLanes *t)
{
    while (t->first != NULL) {
        DLane *e = t->first;
        t->first = e->next;
        os64_free(e);
    }
    t->owed = 0;
}

/* ── The sending side ──────────────────────────────────────────────────── */

/* The messages waiting for `p`, which go with it: on the window's queue
 * once it has started, on its own list until then. Each in turn to `each`
 * until it answers false. */
static void waiting_each(DPort *p, JSValueConst port, bool (*each)(void *, DMessage *), void *opaque)
{
    DMessage *message = p->started ? p->dom->messages : p->pending;
    for (; message != NULL; message = message->next) {
        if (p->started && (message->run != NULL || !same_object(message->port, port))) continue;
        if (!each(opaque, message)) return;
    }
}

typedef struct {
    size_t count;
    bool carries;
} DWaitingCount;

static bool waiting_count(void *opaque, DMessage *message)
{
    DWaitingCount *c = opaque;
    c->count++;
    if (d_clone_port_slots(message->clone) != 0) c->carries = true;
    return !c->carries;
}

typedef struct {
    JSContext *ctx;
    os64_dom_port_record_t *records;
    size_t made, cap;
    uint32_t lane;
    bool failed;
} DWaitingPack;

/* A waiting message packed as a PORT_POST of the lane its port takes. A
 * message whose bytes made no record (os64_dom_port_message) goes as one
 * byte, LANE_NO_RECORD: a PORT's pack is never empty (owl's rule). No
 * unpack takes that byte and the slot scan finds no lane in it, so the
 * other side queues a messageerror, as this side would have. */
#define LANE_NO_RECORD 0u
static bool waiting_pack(void *opaque, DMessage *message)
{
    DWaitingPack *w = opaque;
    if (w->made == w->cap) return false;
    os64_dom_port_record_t *record = &w->records[w->made];
    *record = (os64_dom_port_record_t){.lane = w->lane};
    if (message->clone != NULL) {
        record->pack = d_clone_pack(w->ctx, message->clone, NULL, &record->pack_length);
    } else if ((record->pack = os64_malloc(1)) != NULL) {
        record->pack[0] = LANE_NO_RECORD;
        record->pack_length = 1;
    }
    if (record->pack == NULL) {
        if (message->clone == NULL) d_error(w->ctx, "QuotaExceededError", "DOM message quota exceeded");
        w->failed = true;
        return false;
    }
    w->made++;
    return true;
}

static os64_dom_link_answer_t far_tell(DFarPost *post, const os64_dom_link_ask_t *ask)
{
    return post->handle != NULL ? d_handle_tell(post->handle, ask)
                                : lanes_tell(post->provider, post->link, ask, false, post->worker);
}

/* A refusal's words for the far end of `post`'s link, as seen from `dom`:
 * from a worker's own scope the far end of its link is its page. */
static const char *far_words(const os64_dom_t *dom, const DFarPost *post, const char *worker, const char *page,
                             const char *window)
{
    return !post->worker ? window : d_is_worker(dom) ? page : worker;
}

/* A lane for the port `p` to cross `post`'s link on: asked of the host,
 * counted, and its far port made, RESERVED. 1, 0 when the host gives none
 * (the link is gone: the post answers nothing), or -1 with the exception
 * pending. */
static int lane_reserve(os64_dom_t *dom, JSContext *ctx, DFarPost *post, DPort *p, uint32_t *lane, DLane **out)
{
    uint32_t given = 0;
    os64_dom_link_ask_t ask = {.verb = OS64_DOM_LINK_LANE, .new_lane = &given};
    if (far_tell(post, &ask) != OS64_DOM_LINK_OK || given == 0) return 0;
    DLanes *t = d_lanes(dom);
    if (lanes_open(t, post->link) >= OS64_DOM_LANES_MAX) {
        d_error(ctx, "DataCloneError",
                far_words(dom, post, "Too many MessagePorts are open to that worker",
                          "Too many MessagePorts are open to the worker's page",
                          "Too many MessagePorts are open to that window"));
        return -1;
    }
    DLane *e = lane_add(t, post->link, given, L_RESERVED, post->worker);
    if (e == NULL) {
        d_error(ctx, "QuotaExceededError", "DOM message quota exceeded");
        return -1;
    }
    JSValue proxy = port_new(p->dom, ctx);
    if (JS_IsException(proxy)) {
        lane_remove(e);
        return -1;
    }
    DPort *x = port_of(proxy);
    port_unlist(x);
    x->far = e;
    e->proxy = proxy;
    *lane = given;
    *out = e;
    return 1;
}

/* A post that was not taken: its lanes were never named to the other
 * side, so they go without a word, and their far ports with them. */
static void lanes_unreserve(JSContext *ctx, DLane **entries, size_t count)
{
    for (size_t i = 0; i < count; i++)
        if (entries[i] != NULL) JS_FreeValue(ctx, lane_remove(entries[i]));
}

/* The post taken: each port shipped and landed on its far port, which
 * now pairs with the port it was entangled with, and what waited for it,
 * already sent behind the record, freed. A port that had no partner left
 * has its lane closed at once: nothing here will post on it. Nothing
 * allocates and nothing fails. */
static void lanes_commit(JSContext *ctx, DClone *clone, const JSValue *transfer, size_t count, DLane **entries)
{
    d_clone_detach(ctx, clone, transfer, count);
    for (size_t i = 0; entries != NULL && i < count; i++) {
        DLane *e = entries[i];
        if (e == NULL) continue;
        d_port_land(ctx, d_clone_port(clone, i), e->proxy);
        d_clone_unsend(clone, i);
        DPort *x = port_of(e->proxy);
        messages_free(x->dom, pending_take(x, NULL));
        e->state = L_SHIPPED;
        if (port_of(x->partner) == NULL) lane_owe(e);
    }
}

/* A message to another window, by a handle's post or a port's whose
 * partner is far: each port in the transfer list given a lane (reserve),
 * the record packed naming them, each port's waiting messages packed
 * behind it, all of it asked of the host at once, and only once the host
 * has taken it the list detached and the ports landed on their far ports
 * (commit). A refusal anywhere undoes the reservations and leaves the list
 * as it was. A port whose waiting messages carry ports is refused before
 * anything is reserved (DEBTS.md). 1 when posted, 0 for a post that
 * answers nothing (the link is gone), -1 with the exception pending; FULL
 * is a QuotaExceededError. */
static int far_post(os64_dom_t *dom, JSContext *ctx, DFarPost *post, DClone *clone, const JSValue *transfer,
                    size_t count)
{
    size_t follow = 0, ports = 0;
    for (size_t i = 0; i < count; i++) {
        DPort *p = d_port_state(transfer[i]) > 0 ? port_of(transfer[i]) : NULL;
        if (p == NULL) continue;
        ports++;
        DWaitingCount c = {0};
        waiting_each(p, transfer[i], waiting_count, &c);
        if (c.carries) {
            d_error(ctx, "DataCloneError",
                    far_words(dom, post, "A MessagePort whose messages carry ports cannot be sent to a worker",
                              "A MessagePort whose messages carry ports cannot be sent to the worker's page",
                              "A MessagePort whose messages carry ports cannot be sent to another window"));
            return -1;
        }
        follow += c.count;
    }
    DLane **entries = ports != 0 ? d_alloc(dom, count * sizeof(*entries)) : NULL;
    uint32_t *lanes = ports != 0 ? d_alloc(dom, count * sizeof(*lanes)) : NULL;
    os64_dom_port_record_t *records = follow != 0 ? d_alloc(dom, follow * sizeof(*records)) : NULL;
    int result = 1;
    if ((ports != 0 && (entries == NULL || lanes == NULL)) || (follow != 0 && records == NULL)) {
        d_error(ctx, "QuotaExceededError", "DOM message quota exceeded");
        result = -1;
    }
    if (entries != NULL) os64_memset(entries, 0, count * sizeof(*entries));
    if (lanes != NULL) os64_memset(lanes, 0, count * sizeof(*lanes));
    for (size_t i = 0; result > 0 && i < count; i++) {
        DPort *p = d_port_state(transfer[i]) > 0 ? port_of(transfer[i]) : NULL;
        if (p != NULL) result = lane_reserve(dom, ctx, post, p, &lanes[i], &entries[i]);
    }
    size_t length = 0;
    uint8_t *pack = result > 0 ? d_clone_pack(ctx, clone, lanes, &length) : NULL;
    if (result > 0 && pack == NULL) result = -1;
    DWaitingPack w = {.ctx = ctx, .records = records, .cap = follow};
    for (size_t i = 0; result > 0 && i < count; i++) {
        DPort *p = d_port_state(transfer[i]) > 0 ? port_of(transfer[i]) : NULL;
        if (p == NULL) continue;
        w.lane = lanes[i];
        waiting_each(p, transfer[i], waiting_pack, &w);
        if (w.failed) result = -1;
    }
    if (result > 0) {
        post->ask.pack = pack;
        post->ask.pack_length = length;
        post->ask.follow = records;
        post->ask.follow_count = w.made;
        os64_dom_link_answer_t answer = far_tell(post, &post->ask);
        if (answer == OS64_DOM_LINK_OK) {
            /* The host owns the packs now. */
            pack = NULL;
            w.made = 0;
            lanes_commit(ctx, clone, transfer, count, entries);
        } else {
            if (answer == OS64_DOM_LINK_FULL)
                d_error(ctx, "QuotaExceededError",
                        far_words(dom, post, "The worker's messages are not being taken",
                                  "The page's messages are not being taken",
                                  "The other window's messages are not being taken"));
            result = answer == OS64_DOM_LINK_FULL ? -1 : 0;
        }
    }
    if (result <= 0 && entries != NULL) lanes_unreserve(ctx, entries, count);
    d_clone_pack_free(pack);
    for (size_t i = 0; i < w.made; i++) d_clone_pack_free(records[i].pack);
    d_free(dom, records);
    d_free(dom, lanes);
    d_free(dom, entries);
    return result;
}

/* port.postMessage with the partner far: written in the port's binding,
 * then posted down the lane by far_post. A port the page's getters close
 * or ship during the write posts nothing, and its list is left as it
 * was; so does one whose window the write retired, answering its row. */
static JSValue port_post_far(os64_dom_t *dom, JSContext *ctx, DPort *p, JSValueConst value, JSValue *transfer,
                             size_t count)
{
    DClone *clone = d_clone_write(dom, ctx, value, transfer, count);
    int result = clone != NULL ? 1 : -1;
    d_owner_t owner = result > 0 ? d_owner_live(dom, ctx) : (d_owner_t){D_OWNER_THROWN};
    if (owner.is == D_OWNER_INERT) {
        d_clone_free(dom->engine, clone);
        d_sequence_free(ctx, transfer, count);
        return d_inert(ctx, D_INERT_MESSAGECHANNEL_POSTMESSAGE);
    }
    if (owner.is != D_OWNER_LIVE) result = -1;
    DPort *partner = result > 0 && !p->closed && !p->shipped ? port_of(p->partner) : NULL;
    if (partner != NULL && partner->far != NULL) {
        DFarPost post = {.provider = dom, .link = partner->far->link, .worker = partner->far->worker,
                         .ask = {.verb = OS64_DOM_LINK_PORT_POST, .lane = partner->far->lane}};
        result = far_post(dom, ctx, &post, clone, transfer, count);
    }
    d_clone_free(dom->engine, clone);
    d_sequence_free(ctx, transfer, count);
    return result < 0 ? JS_EXCEPTION : JS_UNDEFINED;
}

/* ── The receiving side ────────────────────────────────────────────────── */

int d_lane_arrive(os64_dom_t *dom, JSContext *ctx, const DLaneSource *source, uint32_t lane, JSValue *stand_in)
{
    DLanes *t = d_lanes(dom);
    if (lane_find(t, source->link, lane) != NULL) return 1;
    bool over = lanes_open(t, source->link) >= OS64_DOM_LANES_MAX;
    JSValue s = d_port_arrive(dom, ctx);
    if (JS_IsException(s)) return -1;
    DPort *sp = port_of(s);
    port_unlist(sp);
    sp->shipped = true;
    DLane *e = lane_add(t, source->link, lane, L_LANDING, source->worker);
    JSValue proxy = e != NULL && !over ? port_new(dom, ctx) : JS_UNDEFINED;
    if (e == NULL || JS_IsException(proxy)) {
        if (e != NULL) lane_remove(e);
        JS_FreeValue(ctx, s);
        if (e == NULL) JS_ThrowOutOfMemory(ctx);
        return -1;
    }
    /* Past the bound the lane is closed as it arrives, and its port has
     * no partner. */
    if (over) {
        lane_owe(e);
        *stand_in = s;
        return 0;
    }
    DPort *x = port_of(proxy);
    port_unlist(x);
    x->far = e;
    e->proxy = proxy;
    sp->partner = JS_DupValue(ctx, proxy);
    x->partner = JS_DupValue(ctx, s);
    *stand_in = s;
    return 0;
}

void d_lane_forget(os64_dom_t *dom, os64_dom_link_t link, uint32_t lane)
{
    DLane *e = lane_find(d_lanes(dom), link, lane);
    if (e != NULL) JS_FreeValueRT(dom->engine, lane_remove(e));
}

static void lane_count_one(void *opaque, uint32_t lane)
{
    (void)lane;
    (*(size_t *)opaque)++;
}

/* A PORT_POST for a far port paired with another far port: its bytes go
 * on, unread, along the other lane, unless they carry a port, whose lane
 * this window would have to give anew. */
static os64_dom_port_arrival_t port_relay(os64_dom_t *dom, DPort *to, const uint8_t *pack, size_t length,
                                          uint8_t introducer, bool *full)
{
    size_t lanes = 0;
    os64_dom_pack_lanes_t read = d_clone_pack_lanes(pack, length, introducer, lane_count_one, &lanes);
    if (read == OS64_DOM_PACK_LANES_RULE) return OS64_DOM_PORT_BROKEN;
    if (read != OS64_DOM_PACK_LANES_OK || lanes != 0) return OS64_DOM_PORT_DROPPED;
    uint8_t *copy = os64_malloc(length);
    if (copy == NULL) return OS64_DOM_PORT_DROPPED;
    os64_memcpy(copy, pack, length);
    os64_dom_link_ask_t ask = {.verb = OS64_DOM_LINK_PORT_POST, .lane = to->far->lane, .pack = copy,
                               .pack_length = length};
    os64_dom_link_answer_t answer = lanes_tell(dom, to->far->link, &ask, false, to->far->worker);
    if (answer == OS64_DOM_LINK_OK) return OS64_DOM_PORT_RELAYED;
    d_clone_pack_free(copy);
    if (answer == OS64_DOM_LINK_FULL) *full = true;
    return OS64_DOM_PORT_DROPPED;
}

os64_dom_port_arrival_t os64_dom_port_message(os64_dom_t *dom, os64_dom_link_t link, uint32_t lane,
                                              uint8_t introducer, const uint8_t *pack, size_t pack_length,
                                              bool *full, os64_js_outcome_t *outcome)
{
    bool spare_full;
    if (full == NULL) full = &spare_full;
    *full = false;
    os64_js_outcome_t spare;
    if (outcome == NULL) outcome = &spare;
    os64_memset(outcome, 0, sizeof(*outcome));
    if (dom == NULL || dom->closed || (pack == NULL && pack_length != 0)) return OS64_DOM_PORT_REFUSED;
    DLane *e = lane_find(d_lanes(dom), link, lane);
    if (e == NULL) return OS64_DOM_PORT_NO_LANE;
    DPort *x = port_of(e->proxy);
    DPort *to = x != NULL ? port_of(x->partner) : NULL;
    if (e->state == L_CLOSE_OWED || to == NULL || to->closed) return OS64_DOM_PORT_DROPPED;
    if (to->far != NULL) return port_relay(dom, to, pack, pack_length, introducer, full);
    /* A port in flight (shipped) takes the message on its own list whatever
     * its old binding's state, to go where it lands, as a local post's
     * does (port_member). When that binding is not active (a frame that
     * shipped the port to its parent departed before the parent's task),
     * `dom`, a member of the same runtime, reads the bytes and is charged
     * for the node and its time, as a local post charges the sender's
     * binding, not the target's. */
    os64_dom_t *home = to->dom;
    if (!d_delivery_active(home) && to->shipped) home = dom;
    if (!d_delivery_active(home)) return OS64_DOM_PORT_DROPPED;
    if (d_windows_quiescent(home, outcome) != OS64_JS_OK) return OS64_DOM_PORT_REFUSED;
    /* The node first, so a refusal for memory opens no lane. */
    DMessage *message = d_alloc(home, sizeof(*message));
    if (message == NULL) return OS64_DOM_PORT_DROPPED;
    *message = (DMessage){.source = JS_UNDEFINED, .port = JS_UNDEFINED, .target_kind = T_ANY, .posted = now_ms(home),
                          .posted_us = d_host_now_us(home)};
    if (os64_js_realm_task_begin(home->realm, OS64_JS_ABI_ID, "port message", outcome) != OS64_JS_OK) {
        d_free(home, message);
        return OS64_DOM_PORT_REFUSED;
    }
    os64_dom_port_arrival_t answer = OS64_DOM_PORT_DROPPED;
    os64_js_outcome_t access;
    JSContext *ctx = os64_js_realm_context(home->realm, OS64_JS_ABI_ID, &access);
    if (ctx == NULL) d_outcome_fold(outcome, &access);
    else {
        /* A lane its pack opens is of its own link's kind. */
        DLaneSource source = {.link = link, .introducer = introducer, .worker = e->worker};
        DUnpackRefusal broke;
        message->clone = d_clone_unpack(home, ctx, pack, pack_length, &source, &broke);
        if (message->clone == NULL && broke.rule == D_UNPACK_NONE) {
            if (d_exception_catchable(ctx)) JS_FreeValue(ctx, JS_GetException(ctx));
        } else if (message->clone == NULL && broke.rule == D_UNPACK_LANE) {
            answer = OS64_DOM_PORT_BROKEN;
        } else {
            /* The port is asked for again: making the record ran no script,
             * but a collection may have closed its pair. A record made and
             * then dropped here gives its ports up, which owes their lanes'
             * closes itself, so the host has nothing to close: DELIVERED.
             * Bytes that made no record opened no lane, and the host
             * closes the lanes they name. */
            to = x != NULL ? port_of(x->partner) : NULL;
            answer = message->clone != NULL ? OS64_DOM_PORT_DELIVERED : OS64_DOM_PORT_ERROR;
            if (to != NULL && !to->closed && to->far == NULL) {
                port_deliver(ctx, x->partner, to, message);
                message = NULL;
            } else if (message->clone == NULL) {
                answer = OS64_DOM_PORT_DROPPED;
            }
        }
    }
    if (message != NULL) {
        d_clone_free(home->engine, message->clone);
        d_free(home, message);
    }
    d_task_finish(home, outcome);
    return answer;
}

bool os64_dom_port_closed(os64_dom_t *dom, os64_dom_link_t link, uint32_t lane)
{
    if (dom == NULL || dom->closed) return false;
    DLane *e = lane_find(d_lanes(dom), link, lane);
    if (e == NULL) return false;
    lane_end(e);
    return true;
}

void d_lanes_link_end(os64_dom_t *dom, os64_dom_link_t link)
{
    DLanes *t = d_lanes(dom);
    for (DLane *e = t->first; e != NULL;) {
        if (e->link != link) {
            e = e->next;
            continue;
        }
        lane_end(e);
        e = t->first;
    }
}

void os64_dom_link_ended(os64_dom_t *dom, os64_dom_link_t link)
{
    if (dom == NULL || dom->closed) return;
    d_lanes_link_end(dom, link);
}

int d_worker_post(os64_dom_t *dom, JSContext *ctx, os64_dom_link_t link, DClone *clone, const JSValue *transfer,
                  size_t count)
{
    DFarPost post = {.provider = dom, .link = link, .worker = true, .ask = {.verb = OS64_DOM_LINK_POST}};
    return far_post(dom, ctx, &post, clone, transfer, count);
}

size_t os64_dom_lanes_owed(const os64_dom_t *dom)
{
    if (dom == NULL || dom->closed) return 0;
    return d_lanes((os64_dom_t *)dom)->owed;
}

void os64_dom_lanes_settle(os64_dom_t *dom)
{
    if (dom == NULL || dom->closed) return;
    lanes_settle(d_lanes(dom), dom, false);
}

size_t os64_dom_lanes_live(const os64_dom_t *dom, os64_dom_link_t link)
{
    if (dom == NULL || dom->closed) return 0;
    return lanes_open(d_lanes((os64_dom_t *)dom), link);
}

os64_dom_pack_lanes_t os64_dom_pack_lanes(const uint8_t *pack, size_t pack_length, uint8_t introducer,
                                          void (*each)(void *opaque, uint32_t lane), void *opaque)
{
    if (each == NULL) return OS64_DOM_PACK_LANES_BROKEN;
    return d_clone_pack_lanes(pack, pack_length, introducer, each, opaque);
}
