/* WINDOWS A SCRIPT OPENS (libdom/window_open.inc, dom/windows.h;
 * WINDOW_OPEN.md § WO.2, as built). A fake host, `wo`, stands where yonder
 * will: it keeps the links, carries each message as the pack's bytes from
 * one binding's runtime to another's, and answers `state` from its table.
 * The standalone part opens between bindings with no cluster (yonder's
 * frames-off default), each its own runtime and its own window; the
 * cluster part reads the choices a window with frames makes (keywords,
 * named frames, familiarity) and when a frame that asked has ended. */

#define WO_WINDOWS 3
#define WO_SLOTS 6
/* The posts a link holds before it answers FULL, unless a case raises
 * `cap`; a PORT_CLOSE is held to no bound, as links.c holds it. */
#define WO_QUEUE 2
#define WO_RECORDS 200

/* What the fake link carries, each in order: a window's message, a port's
 * message on a lane (PORT_POST), a lane's close. */
enum { WO_MESSAGE, WO_PORT, WO_CLOSE };

typedef struct {
    uint8_t kind;
    uint8_t *pack;
    size_t length;
    unsigned to, from;
    uint32_t lane;
    os64_dom_link_t token;
    char origin[WAY_ORIGIN_TEXT_MAX], target[WAY_ORIGIN_TEXT_MAX];
} WoMessage;

typedef struct {
    bool used, closed, hello;
    uint8_t generation;
    unsigned opener, opened;
    uint32_t lanes[2];         /* lanes given by each side: the opener's, the opened window's */
    char name[64];
} WoLink;

typedef struct {
    DomFixture fixture;
    os64_dom_t *dom;
    const char *address;
    way_origin_t origin;
    uint64_t serial;
} WoWindow;

typedef struct {
    WoWindow windows[WO_WINDOWS];
    WoLink links[WO_SLOTS];
    WoMessage queue[WO_RECORDS];
    unsigned queued, cap;
    /* The lanes: `no_lane` makes the host give none; `close_full` answers
     * a PORT_CLOSE FULL; `stream` (a window, or -1) is asked for a PORT
     * the window it went to holds no lane for. */
    bool no_lane, close_full;
    int stream;
    unsigned lane_asks, port_posts, port_closes, followed, closed_back, broken, packs_refused;
    unsigned port_delivered, port_errors, port_relayed, port_dropped, port_no_lane, port_full, closes_for_no_lane;
    int open_to;
    unsigned opens, unlinked, closes, focuses, navigates, disowns, ended, close_selfs, posts;
    unsigned heard_messages, heard_errors;
    char asked_address[OS64_DOM_URL_MAX], asked_name[64];
    size_t asked_name_length;
    os64_dom_window_features_t asked_features;
    os64_dom_context_t *asked_context, *ended_context;
    os64_dom_t *asked_source, *navigate_source;
    char navigated[OS64_DOM_URL_MAX];
    bool navigate_replace, nested, link_unlinked, closed_keeps;
    /* The host refuses NAVIGATE, CLOSE and close_self (a sandbox's
     * answer); `close_source` is the last CLOSE's or close_self's source. */
    bool refuse;
    os64_dom_t *close_source;
    os64_dom_arrival_t nested_arrival;
    os64_dom_context_t *watch_root;
    os64_dom_t *watch_next;
    bool ended_after_commit;
    /* What `named` answers: the row of its asker and name, else what
     * `name_make` finds and may admit then and there. Which window a name
     * names is yonder's to know (test_yonder_named.inc). */
    struct {
        os64_dom_t *asker;
        const char *name;
        os64_dom_context_t *context;
    } names[8];
    os64_dom_context_t *(*name_make)(os64_dom_t *asker, const char *name, size_t length);
    unsigned name_asks;
} WoHost;
static WoHost wo;

static unsigned wo_window(void *opaque) { return (unsigned)((WoWindow *)opaque - wo.windows); }

static os64_dom_link_t wo_token(unsigned slot) { return (os64_dom_link_t)(slot + 1) | (os64_dom_link_t)wo.links[slot].generation << 8; }

static WoLink *wo_link(os64_dom_link_t token)
{
    unsigned slot = (unsigned)(token & 0xff) - 1;
    if (token == 0 || slot >= WO_SLOTS || !wo.links[slot].used || wo.links[slot].generation != (uint8_t)(token >> 8))
        return NULL;
    return &wo.links[slot];
}

static os64_dom_link_t wo_open(void *opaque, os64_dom_t *source, os64_dom_context_t *context, const char *address,
                               const char *name, size_t name_length, const os64_dom_window_features_t *features)
{
    wo.opens++;
    wo.asked_source = source;
    wo.asked_context = context;
    snprintf(wo.asked_address, sizeof(wo.asked_address), "%s", address);
    wo.asked_name_length = name_length;
    memcpy(wo.asked_name, name, name_length < sizeof(wo.asked_name) ? name_length : sizeof(wo.asked_name) - 1);
    wo.asked_name[name_length < sizeof(wo.asked_name) ? name_length : sizeof(wo.asked_name) - 1] = 0;
    wo.asked_features = *features;
    /* `link_unlinked` makes a host that answers a link for noopener too,
     * which libdom must not hand to the page. */
    if (features->noopener && !wo.link_unlinked) { wo.unlinked++; return OS64_DOM_NO_LINK; }
    if (wo.open_to < 0) return OS64_DOM_NO_LINK;
    /* A name this window's open link already has is that link. */
    for (unsigned slot = 0; name_length && slot < WO_SLOTS; slot++)
        if (wo.links[slot].used && !wo.links[slot].closed && wo.links[slot].opener == wo_window(opaque) &&
            !strcmp(wo.links[slot].name, wo.asked_name))
            return wo_token(slot);
    for (unsigned slot = 0; slot < WO_SLOTS; slot++)
        if (!wo.links[slot].used) {
            uint8_t generation = (uint8_t)(wo.links[slot].generation + 1);
            wo.links[slot] = (WoLink){.used = true, .generation = generation, .opener = wo_window(opaque),
                                      .opened = (unsigned)wo.open_to};
            snprintf(wo.links[slot].name, sizeof(wo.links[slot].name), "%s", wo.asked_name);
            return wo_token(slot);
        }
    return OS64_DOM_NO_LINK;
}

/* The posts waiting, which `cap` bounds. */
static unsigned wo_posts_waiting(void)
{
    unsigned n = 0;
    for (unsigned i = 0; i < wo.queued; i++) n += wo.queue[i].kind != WO_CLOSE;
    return n;
}

static WoMessage *wo_record(unsigned k, WoLink *link, os64_dom_link_t token, uint8_t kind)
{
    if (wo.queued == WO_RECORDS) abort();
    WoMessage *m = &wo.queue[wo.queued++];
    *m = (WoMessage){.kind = kind, .token = token, .from = k, .to = k == link->opener ? link->opened : link->opener};
    return m;
}

/* A side's role on a link: the low bit of every lane it gives. */
static uint8_t wo_role(const WoLink *link, unsigned k) { return k == link->opener ? 0 : 1; }

static os64_dom_link_answer_t wo_link_ask(void *opaque, os64_dom_link_t token, const os64_dom_link_ask_t *ask)
{
    unsigned k = wo_window(opaque);
    WoLink *link = wo_link(token);
    if (!link || link->closed) return OS64_DOM_LINK_CLOSED;
    switch (ask->verb) {
    case OS64_DOM_LINK_POST:
    case OS64_DOM_LINK_PORT_POST: {
        if (wo.nested && ask->verb == OS64_DOM_LINK_POST) {
            os64_js_outcome_t out;
            os64_dom_window_message_t m = {.origin = ask->origin, .target_origin = "*", .pack = ask->pack,
                                           .pack_length = ask->pack_length};
            wo.nested_arrival = os64_dom_window_message(wo.windows[k].dom, token, &m, NULL, &out);
        }
        /* owl's rule, as yonder's links hold it: every pack 1 to the pack
         * bound, or the ask answers FULL. */
        if (ask->pack == NULL || ask->pack_length == 0 || ask->pack_length > D_CLONE_PACK_MAX) {
            wo.packs_refused++;
            return OS64_DOM_LINK_FULL;
        }
        for (size_t i = 0; i < ask->follow_count; i++)
            if (ask->follow[i].pack == NULL || ask->follow[i].pack_length == 0 ||
                ask->follow[i].pack_length > D_CLONE_PACK_MAX) {
                wo.packs_refused++;
                return OS64_DOM_LINK_FULL;
            }
        /* All of it, or none. */
        if (wo_posts_waiting() + 1 + ask->follow_count > (wo.cap ? wo.cap : WO_QUEUE)) return OS64_DOM_LINK_FULL;
        WoMessage *m = wo_record(k, link, token, ask->verb == OS64_DOM_LINK_POST ? WO_MESSAGE : WO_PORT);
        m->pack = ask->pack;
        m->length = ask->pack_length;
        m->lane = ask->lane;
        if (ask->verb == OS64_DOM_LINK_POST) {
            snprintf(m->origin, sizeof(m->origin), "%s", ask->origin);
            snprintf(m->target, sizeof(m->target), "%s", ask->target_origin);
            wo.posts++;
        } else wo.port_posts++;
        for (size_t i = 0; i < ask->follow_count; i++) {
            WoMessage *f = wo_record(k, link, token, WO_PORT);
            f->pack = ask->follow[i].pack;
            f->length = ask->follow[i].pack_length;
            f->lane = ask->follow[i].lane;
            wo.followed++;
        }
        return OS64_DOM_LINK_OK;
    }
    case OS64_DOM_LINK_LANE:
        wo.lane_asks++;
        if (wo.no_lane) return OS64_DOM_LINK_OK;
        *ask->new_lane = ++link->lanes[wo_role(link, k)] << 1 | wo_role(link, k);
        return OS64_DOM_LINK_OK;
    case OS64_DOM_LINK_PORT_CLOSE:
        if (wo.close_full) return OS64_DOM_LINK_FULL;
        wo_record(k, link, token, WO_CLOSE)->lane = ask->lane;
        wo.port_closes++;
        return OS64_DOM_LINK_OK;
    case OS64_DOM_LINK_CLOSE:
        wo.close_source = ask->source;
        if (wo.refuse) return OS64_DOM_LINK_REFUSED;
        /* Counted from either side; only the opener's closes. */
        wo.closes++;
        if (k == link->opener) link->closed = true;
        return OS64_DOM_LINK_OK;
    case OS64_DOM_LINK_FOCUS: wo.focuses++; return OS64_DOM_LINK_OK;
    case OS64_DOM_LINK_NAVIGATE:
        if (wo.refuse) return OS64_DOM_LINK_REFUSED;
        wo.navigates++;
        snprintf(wo.navigated, sizeof(wo.navigated), "%s", ask->address);
        wo.navigate_replace = ask->replace;
        wo.navigate_source = ask->source;
        return OS64_DOM_LINK_OK;
    case OS64_DOM_LINK_DISOWN: wo.disowns++; return OS64_DOM_LINK_OK;
    }
    return OS64_DOM_LINK_CLOSED;
}

/* The opened side reads as about:blank of its opener's origin until it
 * has said hello. A closed link answers no address, or, with
 * `closed_keeps`, the last address and origin it had, which a host may
 * leave in place. */
static void wo_state(void *opaque, os64_dom_link_t token, os64_dom_window_state_t *out)
{
    unsigned k = wo_window(opaque);
    WoLink *link = wo_link(token);
    unsigned other = link ? (k == link->opener ? link->opened : link->opener) : 0;
    if (link && link->closed && wo.closed_keeps) {
        *out = (os64_dom_window_state_t){.closed = true, .serial = wo.windows[other].serial + 2,
                                         .address = wo.windows[other].address, .origin = wo.windows[other].origin};
        return;
    }
    if (!link || link->closed) { *out = (os64_dom_window_state_t){.closed = true, .address = ""}; return; }
    if (other == link->opened && !link->hello) {
        *out = (os64_dom_window_state_t){.serial = 1, .address = "about:blank",
                                         .origin = wo.windows[link->opener].origin};
        return;
    }
    *out = (os64_dom_window_state_t){.serial = wo.windows[other].serial + 2, .address = wo.windows[other].address,
                                     .origin = wo.windows[other].origin};
}

/* With a root watched, whether its commit was done when the end was told:
 * its document is the one the host committed. */
static void wo_ended(void *opaque, os64_dom_context_t *context)
{
    (void)opaque;
    wo.ended++;
    wo.ended_context = context;
    if (wo.watch_root)
        wo.ended_after_commit =
            os64_dom_context_active(wo.watch_root, os64_dom_context_generation(wo.watch_root)) == wo.watch_next;
}
static bool wo_close_self(void *opaque, os64_dom_t *source)
{
    (void)opaque;
    wo.close_source = source;
    if (wo.refuse) return false;
    wo.close_selfs++;
    return true;
}

static os64_dom_context_t *wo_named(void *opaque, os64_dom_t *asker, const char *name, size_t length)
{
    (void)opaque;
    wo.name_asks++;
    for (size_t i = 0; i < sizeof(wo.names) / sizeof(wo.names[0]); i++)
        if (wo.names[i].name && wo.names[i].asker == asker && strlen(wo.names[i].name) == length &&
            !memcmp(wo.names[i].name, name, length))
            return wo.names[i].context;
    return wo.name_make ? wo.name_make(asker, name, length) : NULL;
}

static void wo_provide(os64_dom_t *dom, unsigned k)
{
    os64_dom_windows_t windows = {.opaque = &wo.windows[k], .open = wo_open, .link = wo_link_ask, .state = wo_state,
                                  .context_ended = wo_ended, .close_self = wo_close_self, .named = wo_named};
    os64_dom_set_windows(dom, &windows);
}

/* The host's close of a lane it heard of and never opened: a PORT_CLOSE
 * back to the window that named it. */
typedef struct {
    unsigned k;
    WoLink *link;
    os64_dom_link_t token;
} WoBack;

static void wo_close_back(void *opaque, uint32_t lane)
{
    WoBack *b = opaque;
    wo_record(b->k, b->link, b->token, WO_CLOSE)->lane = lane;
    wo.closed_back++;
}

static void wo_lane_count(void *opaque, uint32_t lane)
{
    (void)lane;
    (*(unsigned *)opaque)++;
}

/* A pack that broke a lane's rule: the host breaks the link, and each
 * side's lanes on it end unsaid. */
static void wo_break(os64_dom_link_t token)
{
    WoLink *link = wo_link(token);
    if (!link) return;
    link->closed = true;
    wo.broken++;
    os64_dom_link_ended(wo.windows[link->opener].dom, token);
    os64_dom_link_ended(wo.windows[link->opened].dom, token);
}

static void wo_unread(const WoMessage *m, bool lane_rule)
{
    WoLink *link = wo_link(m->token);
    if (!link) return;
    if (lane_rule) {
        wo_break(m->token);
        return;
    }
    WoBack back = {.k = m->to, .link = link, .token = m->token};
    if (os64_dom_pack_lanes(m->pack, m->length, wo_role(link, m->from), wo_close_back, &back) ==
        OS64_DOM_PACK_LANES_RULE)
        wo_break(m->token);
}

/* The first record waiting, taken as yonder's turn takes it; the pack
 * freed. A message's arrival is the answer; a PORT's answer is counted,
 * and tried at `stream` when the window holds no such lane. */
static os64_dom_arrival_t wo_step(os64_dom_arrival_refusal_t *refusal, os64_dom_port_arrival_t *port)
{
    os64_dom_arrival_refusal_t spare;
    if (!refusal) refusal = &spare;
    os64_dom_port_arrival_t spare_port;
    if (!port) port = &spare_port;
    if (!wo.queued) return OS64_DOM_ARRIVAL_NO_DOCUMENT;
    WoMessage m = wo.queue[0];
    memmove(wo.queue, wo.queue + 1, (--wo.queued) * sizeof(wo.queue[0]));
    WoLink *link = wo_link(m.token);
    uint8_t introducer = link ? wo_role(link, m.from) : 0;
    os64_js_outcome_t out;
    os64_dom_arrival_t arrival = OS64_DOM_ARRIVAL_MESSAGE;
    if (m.kind == WO_MESSAGE) {
        os64_dom_window_message_t message = {.origin = m.origin, .target_origin = m.target, .pack = m.pack,
                                             .pack_length = m.length, .introducer = introducer};
        arrival = os64_dom_window_message(wo.windows[m.to].dom, m.token, &message, refusal, &out);
        if (refusal->lane || refusal->unread) wo_unread(&m, refusal->lane);
    } else if (m.kind == WO_PORT) {
        bool full = false;
        *port = os64_dom_port_message(wo.windows[m.to].dom, m.token, m.lane, introducer, m.pack, m.length, &full, &out);
        if (*port == OS64_DOM_PORT_NO_LANE && wo.stream >= 0)
            *port = os64_dom_port_message(wo.windows[wo.stream].dom, m.token, m.lane, introducer, m.pack, m.length,
                                          &full, &out);
        wo.port_full += full;
        switch (*port) {
        case OS64_DOM_PORT_DELIVERED: wo.port_delivered++; break;
        case OS64_DOM_PORT_RELAYED: wo.port_relayed++; break;
        case OS64_DOM_PORT_ERROR: wo.port_errors++; wo_unread(&m, false); break;
        case OS64_DOM_PORT_NO_LANE: wo.port_no_lane++; wo_unread(&m, false); break;
        case OS64_DOM_PORT_DROPPED: wo.port_dropped++; wo_unread(&m, false); break;
        case OS64_DOM_PORT_BROKEN: wo_break(m.token); break;
        case OS64_DOM_PORT_REFUSED: break;
        }
    } else {
        bool held = os64_dom_port_closed(wo.windows[m.to].dom, m.token, m.lane);
        if (!held && wo.stream >= 0) held = os64_dom_port_closed(wo.windows[wo.stream].dom, m.token, m.lane);
        if (!held) wo.closes_for_no_lane++;
    }
    os64_dom_pack_free(m.pack);
    return arrival;
}

/* The first message waiting, taken by its window; the pack freed. */
static os64_dom_arrival_t wo_deliver(os64_dom_arrival_refusal_t *refusal)
{
    return wo_step(refusal, NULL);
}

/* Each window's owed closes asked for, as yonder's turn asks. */
static void wo_settle(void)
{
    for (unsigned k = 0; k < WO_WINDOWS; k++)
        if (wo.windows[k].dom && os64_dom_lanes_owed(wo.windows[k].dom)) os64_dom_lanes_settle(wo.windows[k].dom);
}

/* Each window's queued tasks run, as the page loop runs them. */
static void wo_fire(void)
{
    for (unsigned k = 0; k < WO_WINDOWS; k++) {
        if (!wo.windows[k].dom) continue;
        os64_js_outcome_t out;
        while (os64_dom_message_fire(wo.windows[k].dom, &out)) {}
    }
}

/* Everything carried, settled and run until nothing moves. */
static void wo_pump(void)
{
    for (unsigned turns = 0; turns < 1000; turns++) {
        wo_settle();
        wo_fire();
        wo_settle();
        if (!wo.queued) return;
        while (wo.queued) wo_step(NULL, NULL);
    }
    check(false, "window ports: the pump came to rest");
}

static void wo_drop_queue(void)
{
    while (wo.queued) os64_dom_pack_free(wo.queue[--wo.queued].pack);
}

static JSValue wo_attempts(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self; (void)argc; (void)argv;
    return JS_NewFloat64(ctx, (double)attempts);
}

/* hear(true) counts a messageerror, hear(false) a message: kept here, so
 * the count survives a runtime that failed. */
static JSValue wo_hear(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self;
    if (argc > 0 && JS_ToBool(ctx, argv[0])) wo.heard_errors++;
    else wo.heard_messages++;
    return JS_UNDEFINED;
}

/* lanes(k, slot): how many lanes window k's runtime holds on the link in
 * `slot` (0 when absent). */
static JSValue wo_lanes_live(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self;
    int32_t k = 0, slot = 0;
    if (argc > 0) JS_ToInt32(ctx, &k, argv[0]);
    if (argc > 1) JS_ToInt32(ctx, &slot, argv[1]);
    if (k < 0 || k >= WO_WINDOWS || slot < 0 || slot >= WO_SLOTS || !wo.windows[k].dom) return JS_NewFloat64(ctx, -1);
    return JS_NewFloat64(ctx, (double)os64_dom_lanes_live(wo.windows[k].dom, wo_token((unsigned)slot)));
}

/* Three standalone windows, each its own runtime: an opener of a.test, a
 * window of b.test and one of a.test. */
static bool wo_open_standalone(void)
{
    memset(&wo, 0, sizeof(wo));
    wo.open_to = 1;
    wo.stream = -1;
    static const char *const addresses[WO_WINDOWS] = {"https://a.test/opener", "https://b.test/opened",
                                                      "https://a.test/same"};
    for (unsigned k = 0; k < WO_WINDOWS; k++) {
        os64_dom_options_t options = p2b_options(addresses[k]);
        wo.windows[k].fixture = fixture_new(&options);
        wo.windows[k].dom = wo.windows[k].fixture.binding;
        wo.windows[k].address = addresses[k];
        way_origin_of(addresses[k], 0, &wo.windows[k].origin);
        if (!wo.windows[k].dom) return false;
        wo_provide(wo.windows[k].dom, k);
        JSContext *ctx = os64_js_realm_context(os64_js_primary_realm(wo.windows[k].fixture.runtime, OS64_JS_ABI_ID,
                                                                     &(os64_js_outcome_t){0}),
                                               OS64_JS_ABI_ID, &(os64_js_outcome_t){0});
        JSValue global = JS_GetGlobalObject(ctx);
        JS_SetPropertyStr(ctx, global, "attempts", JS_NewCFunction(ctx, wo_attempts, "attempts", 0));
        JS_SetPropertyStr(ctx, global, "hear", JS_NewCFunction(ctx, wo_hear, "hear", 1));
        JS_SetPropertyStr(ctx, global, "lanes", JS_NewCFunction(ctx, wo_lanes_live, "lanes", 0));
        JS_FreeValue(ctx, global);
    }
    return true;
}

static void wo_close_standalone(void)
{
    wo_drop_queue();
    for (unsigned k = 0; k < WO_WINDOWS; k++)
        if (wo.windows[k].dom) os64_dom_drain(wo.windows[k].dom);
    for (unsigned k = 0; k < WO_WINDOWS; k++) {
        DomFixture *f = &wo.windows[k].fixture;
        if (f->runtime) os64_js_destroy(f->runtime);
        if (f->binding) os64_dom_free(f->binding);
        if (f->state) os64_page_state_free(f->state);
        if (f->document) os64_html_document_free(f->document);
    }
    memset(&wo, 0, sizeof(wo));
}

static bool wo_run(unsigned k, const char *body, const char *name)
{
    return p2b_script(&wo.windows[k].fixture, body, name);
}

static void wo_handles_cases(void)
{
    check(wo_open_standalone(), "window.open: three standalone windows");
    wo_run(0,
        "globalThis.w=open('/x','one','popup,width=300');"
        "assert(w!==null&&typeof w==='object'&&Object.getPrototypeOf(w)===null,'a Window with no prototype');"
        "assert(w.window===w&&w.self===w&&w.frames===w&&w.top===w&&w.parent===w,'its own aliases');"
        "assert(w.opener===window,'its opener is this window');"
        "assert(w.closed===false&&w.length===0,'open, with no frames');"
        "assert(w.then===undefined&&w[Symbol.toStringTag]===undefined&&w[Symbol.hasInstance]===undefined,'the undefined keys');"
        "assert(Reflect.ownKeys(w).length===17,'the 17 keys');"
        "throws('SecurityError',()=>w.document);throws('SecurityError',()=>{w.name='x'});"
        "throws('SecurityError',()=>Object.defineProperty(w,'x',{value:1}));throws('SecurityError',()=>delete w.closed);"
        "assert(typeof w.postMessage==='function'&&w.postMessage===w.postMessage&&w.close.name==='close','methods kept');"
        "assert(Object.getOwnPropertyDescriptor(w,'location').set!==undefined,'location has a setter');"
        "assert(Object.getOwnPropertyDescriptor(w,'closed').set===undefined,'closed has none');",
        "window.open: the handle's shape");
    check(wo.opens == 1 && !strcmp(wo.asked_address, "https://a.test/x") && !strcmp(wo.asked_name, "one") &&
          wo.asked_features.popup && wo.asked_features.width == 300 && wo.asked_features.height == -1 &&
          !wo.asked_context && wo.asked_source == wo.windows[0].dom,
          "window.open: the host is asked with the resolved address, the name and the features");
    wo_run(0,
        "assert(open('','','noopener')===null,'noopener answers null');"
        "assert(open('','','noreferrer')===null,'noreferrer too');",
        "window.open: a window asked unlinked");
    check(wo.opens == 3 && wo.unlinked == 2 && wo.asked_features.noopener && wo.asked_features.noreferrer &&
          !wo.asked_address[0] && wo.asked_name_length == 0, "window.open: noreferrer sets noopener; _blank has no name");
    wo.link_unlinked = true;
    wo_run(0, "assert(open('/u','','noopener')===null,'noopener is null whatever the host answers');",
           "window.open: a host that links an unlinked window");
    wo.link_unlinked = false;
    wo.links[1].used = false;
    struct { const char *features; bool popup, noopener; int32_t width, height; } kFeatures[] = {
        {"", false, false, -1, -1}, {"popup", true, false, -1, -1}, {"popup=0", false, false, -1, -1},
        {"popup=yes", true, false, -1, -1}, {"width=100", true, false, 100, -1},
        {"location,toolbar,menubar,resizable,scrollbars,status", false, false, -1, -1},
        {"toolbar=1,menubar=1,scrollbars=1,status=1", false, false, -1, -1},
        {"menubar=1,scrollbars=1,status=1", true, false, -1, -1},
        {"innerWidth=10 , innerheight = 20", true, false, 10, 20}, {"width=x", true, false, -1, -1},
        /* noopener and noreferrer are taken out before the popup check:
         * alone, they leave no feature to ask for a popup. */
        {"noopener", false, true, -1, -1}, {"noreferrer", false, true, -1, -1},
        {"noopener=0", false, false, -1, -1}, {"NOOPENER", false, true, -1, -1}, {"noopener=no", false, false, -1, -1},
        {"noopener=true", false, true, -1, -1}, {"noopener,noreferrer", false, true, -1, -1},
        {"noopener,width=300", true, true, 300, -1},
        {"height=-5", true, false, -1, -5}, {",,=,", false, false, -1, -1},
    };
    wo.open_to = -1;
    for (size_t i = 0; i < sizeof(kFeatures) / sizeof(kFeatures[0]); i++) {
        char script[256];
        snprintf(script, sizeof(script), "open('/f','','%s');", kFeatures[i].features);
        wo_run(0, script, "window.open: features");
        bool right = wo.asked_features.popup == kFeatures[i].popup && wo.asked_features.noopener == kFeatures[i].noopener &&
                     wo.asked_features.width == kFeatures[i].width && wo.asked_features.height == kFeatures[i].height;
        if (!right) fprintf(stderr, "window.open features '%s': popup %d noopener %d %dx%d\n", kFeatures[i].features,
                            wo.asked_features.popup, wo.asked_features.noopener, wo.asked_features.width,
                            wo.asked_features.height);
        check(right, "window.open: HTML's tokenizer and popup check");
    }
    /* `features` is [LegacyNullToEmptyString]; the text "null" names a
     * feature, and so asks for a popup. */
    wo_run(0, "open('/f','_blank','null');", "window.open: features the text null");
    check(wo.asked_features.popup, "window.open: the text \"null\" is a popup");
    wo_run(0, "open('/f','_blank',null);", "window.open: features null");
    check(!wo.asked_features.popup, "window.open: null features are no popup");
    wo_run(0, "open('/f','_blank','null');document.open('/f','_blank',null);", "document.open: features null");
    check(!wo.asked_features.popup, "document.open: null features are no popup");
    wo_run(0, "assert(open('/r')===null,'a window the host refused is null');", "window.open: refused");
    wo.open_to = 1;
    unsigned opens = wo.opens;
    wo_run(0,
        "assert(open('','_self')===window&&open('','_TOP')===window&&open('','_parent','noopener')===window,"
        "'a keyword is this window, noopener or not');"
        "throws('SyntaxError',()=>open('https://[bad'));",
        "window.open: the keywords of a window with no frames");
    check(wo.opens == opens, "window.open: a keyword and a bad address ask the host nothing");
    wo_run(0, "open('/self','_self');", "window.open: _self with an address");
    os64_dom_navigation_t ask;
    check(os64_dom_take_navigation(wo.windows[0].dom, &ask) && ask.kind == OS64_DOM_NAVIGATE_URL &&
          !strcmp(ask.url, "https://a.test/self"), "window.open: _self with an address navigates this window");
    wo_run(0,
        "assert(document.open('/d','two','')!==null,'three arguments open a window');"
        "const made=document.implementation.createHTMLDocument('');"
        "throws('InvalidAccessError',()=>made.open('/d','two',''));",
        "window.open: document.open with three arguments");
    check(wo.opens == opens + 1 && !strcmp(wo.asked_name, "two"), "window.open: document.open asked the host once");
    os64_dom_set_windows(wo.windows[0].dom, NULL);
    wo_run(0, "assert(open('/n')===null,'no provider, no window');", "window.open: with no provider");
    check(wo.opens == opens + 1, "window.open: no provider is asked nothing");
    wo_provide(wo.windows[0].dom, 0);
    wo_run(0, "globalThis.t=open('/t','three');assert(open('','three')===t,'the same link again is the same handle');",
           "window.open: a link asked for again by name");
    /* The host retires w's slot and gives it to the next window: w's
     * generation reads closed and reaches nothing. */
    wo.links[0].used = false;
    unsigned focuses = wo.focuses;
    wo_run(0, "assert(w.closed===true,'an old generation reads closed');const x=open('/again');"
              "assert(x!==w&&x.closed===false,'the slot again, another handle');w.focus();w.postMessage(1,'*');",
           "window.open: a slot taken again");
    check(wo.focuses == focuses && wo.queued == 0 && wo.links[0].generation == 2,
          "window.open: a handle to an old generation reaches nothing");
    /* A handle nobody holds is collected and unlisted; one held keeps its
     * identity. */
    wo_run(0, "open('/gone');", "window.open: a handle dropped");
    JS_RunGC(wo.windows[0].dom->engine);
    DExposureCounts counts;
    d_exposure_counts(wo.windows[0].dom, &counts);
    check(counts.handles_listed == 2, "window.open: the dropped handles are unlisted, the two held stay");
    wo_run(0, "const r=new WeakRef(open('/weak'));globalThis.r=r;", "window.open: a handle held weakly");
    JS_RunGC(wo.windows[0].dom->engine);
    wo_run(0, "assert(r.deref()===undefined,'a handle nobody holds is collected');"
              "assert(w.closed===true&&t.closed===false&&t===open('','three'),'the held ones keep their identity');",
           "window.open: nothing roots a handle");
    wo_close_standalone();
    check(dom_settled(), "window.open: the handles' teardown returns every allocation");
}

static void wo_message_cases(void)
{
    check(wo_open_standalone(), "window messages: three windows");
    wo_run(0, "globalThis.heard=[];onmessage=e=>heard.push(e);onmessageerror=e=>heard.push(e);"
              "globalThis.w=open('/x');", "window messages: the opener");
    os64_dom_link_t token = wo_token(0);
    os64_js_outcome_t out;
    check(os64_dom_window_opened(NULL, token, 0, &out) == OS64_JS_BAD_ARGUMENT,
          "window messages: window_opened refuses no document");
    check(os64_dom_window_opened(wo.windows[1].dom, token, OS64_DOM_OPENED_BY_SCRIPT | OS64_DOM_OPENED_POPUP, &out) ==
          OS64_JS_OK, "window messages: the opened window is told its opener");
    wo_run(1, "globalThis.heard=[];onmessage=e=>heard.push(e);onmessageerror=e=>heard.push(e);"
              "assert(opener!==null&&Object.getPrototypeOf(opener)===null&&opener===opener,'its opener');"
              "assert(locationbar.visible===false&&toolbar.visible===false,'a popup shows no bars');",
              "window messages: the opened window");
    wo_run(0, "assert(w.postMessage({a:1},'*')===undefined,'posted');assert(locationbar.visible===true,'bars');",
           "window messages: a post");
    check(wo.queued == 1 && !strcmp(wo.queue[0].origin, "https://a.test") && !strcmp(wo.queue[0].target, "*"),
          "window messages: the pack carries the poster's origin and the target origin");
    os64_dom_arrival_refusal_t refusal;
    check(wo_deliver(&refusal) == OS64_DOM_ARRIVAL_MESSAGE, "window messages: delivered");
    wo_run(1, "const e=heard.shift();"
              "assert(e.type==='message'&&e.data.a===1&&e.origin==='https://a.test'&&e.source===opener,'what arrived');"
              "opener.postMessage('back','https://a.test');",
              "window messages: the opened window hears and answers");
    check(wo_deliver(&refusal) == OS64_DOM_ARRIVAL_MESSAGE, "window messages: the answer delivered");
    wo_run(0, "const e=heard.shift();"
              "assert(e.data==='back'&&e.origin==='https://b.test'&&e.source===w,'the source is the handle open gave');",
              "window messages: the opener hears the answer from its handle");
    wo_run(1, "opener.postMessage('x','https://c.test');opener.postMessage('y','/');"
              "throws('SyntaxError',()=>opener.postMessage('z','nonsense'));",
              "window messages: target origins");
    check(wo_deliver(&refusal) == OS64_DOM_ARRIVAL_MISMATCH && wo_deliver(&refusal) == OS64_DOM_ARRIVAL_MISMATCH &&
          wo.posts == 4, "window messages: another origin's and the poster's own are dropped at arrival");
    /* A pack the receiver refuses. */
    uint8_t junk[] = {0x00, 0x01, 0x02};
    os64_dom_window_message_t bad = {.origin = "https://a.test", .target_origin = "*", .pack = junk,
                                     .pack_length = sizeof(junk)};
    check(os64_dom_window_message(wo.windows[1].dom, token, &bad, &refusal, &out) == OS64_DOM_ARRIVAL_ERROR &&
          refusal.rule != 0 && refusal.unread,
          "window messages: bytes that are no pack fire messageerror with the rule, and are said unread");
    wo_run(1, "const e=heard.shift();"
              "assert(e.type==='messageerror'&&e.data===null&&e.source===opener&&e.origin==='https://a.test','the error');",
              "window messages: messageerror");
    /* A pack the unpacker takes whose read throws a catchable error: a
     * RegExp its constructor refuses. */
    static const uint8_t regexp[] = "OCP1\x00\x01\x15\x00\x01(";
    os64_dom_window_message_t forged = {.origin = "https://a.test", .target_origin = "*", .pack = regexp,
                                        .pack_length = sizeof(regexp) - 1};
    check(os64_dom_window_message(wo.windows[1].dom, token, &forged, &refusal, &out) == OS64_DOM_ARRIVAL_ERROR &&
          refusal.rule == 0, "window messages: a read that throws fires messageerror with rule 0");
    wo_run(1, "const e=heard.shift();assert(e.type==='messageerror'&&e.data===null&&e.ports.length===0,'the error');",
           "window messages: messageerror for a read that threw");
    check(os64_dom_window_message(NULL, token, &bad, &refusal, &out) == OS64_DOM_ARRIVAL_NO_DOCUMENT &&
          os64_dom_window_message(wo.windows[1].dom, token, NULL, &refusal, &out) == OS64_DOM_ARRIVAL_REFUSED,
          "window messages: no document, no message");
    wo_run(0, "onmessage=null;onmessageerror=null;", "window messages: the opener stops listening");
    wo_run(1, "opener.postMessage(1,'*');", "window messages: unheard");
    check(wo_deliver(&refusal) == OS64_DOM_ARRIVAL_UNHEARD, "window messages: nothing listens, nothing runs");
    /* Inside a loan the arrival refuses. */
    wo.nested = true;
    wo_run(0, "w.postMessage(1,'*');", "window messages: an arrival inside a post");
    wo.nested = false;
    check(wo.nested_arrival == OS64_DOM_ARRIVAL_REFUSED, "window messages: an arrival inside a provider loan refuses");
    wo_drop_queue();
    wo_run(0,
        "const b=new ArrayBuffer(8);w.postMessage(1,'*');w.postMessage(2,'*');"
        "throws('QuotaExceededError',()=>w.postMessage(b,'*',[b]));"
        "assert(b.byteLength===8,'a refused post detaches nothing');"
        "globalThis.b=b;",
        "window messages: a full link");
    wo_drop_queue();
    wo_run(0,
        "w.postMessage(b,'*',[b]);assert(b.byteLength===0,'a post the host took detaches');"
        "const c=new MessageChannel(),d=new MessageChannel();c.port2.postMessage(0,[d.port1]);let read=false;"
        "throws('DataCloneError',()=>w.postMessage({get x(){read=true}},'*',[c.port1]));"
        "assert(read&&lanes(0)===0,'a port whose waiting message carries a port: refused before a lane is asked');",
        "window messages: transfers");
    check(wo.lane_asks == 0, "window messages: no lane asked for a refused port");
    wo_run(1, "onmessage=e=>heard.push(e);", "window messages: listening again");
    check(wo_deliver(&refusal) == OS64_DOM_ARRIVAL_MESSAGE, "window messages: the buffer delivered");
    wo_run(1, "const e=heard.shift();assert(e.data instanceof ArrayBuffer&&e.data.byteLength===8,'its bytes');",
           "window messages: the buffer arrived whole");
    wo_run(0, "const b=new ArrayBuffer(4);const n=w.postMessage({get x(){w.close();return 1}},'*',[b]);"
              "assert(n===undefined&&b.byteLength===4&&w.closed===true,'closed during the write: nothing taken or detached');"
              "let read=false;assert(w.postMessage({get x(){read=true}},'*')===undefined&&!read,'a closed link reads nothing');",
           "window messages: a link closed by a getter, then closed");
    check(wo.closes == 1 && wo.queued == 0, "window messages: close asked once; a closed link carries nothing");
    wo_close_standalone();
    check(dom_settled(), "window messages: teardown returns every allocation");
}

/* Three fresh windows; window 0 opens window 1 and posts to it, and window
 * 1's listeners count through `hear`. The waiting pack is `*message`. */
static void wo_arrival_setup(os64_dom_window_message_t *message)
{
    check(wo_open_standalone(), "arrival cuts: three windows");
    wo_run(0, "globalThis.w=open('/x');w.postMessage({a:[1,2],b:'x'.repeat(100),c:new Map([[1,{d:2}]])},'*');",
           "arrival cuts: a post");
    os64_js_outcome_t out;
    check(wo.queued == 1 && os64_dom_window_opened(wo.windows[1].dom, wo_token(0), OS64_DOM_OPENED_BY_SCRIPT, &out) ==
                                OS64_JS_OK, "arrival cuts: the opened window, a message waiting for it");
    wo_run(1, "onmessage=()=>hear(false);onmessageerror=()=>hear(true);", "arrival cuts: the listeners count");
    *message = (os64_dom_window_message_t){.origin = wo.queue[0].origin, .target_origin = "*",
                                           .pack = wo.queue[0].pack, .pack_length = wo.queue[0].length};
}

/* An allocation refused while an arrival is taken, in either heap: the
 * arrival FAILS and dispatches nothing, neither a message nor a
 * messageerror, since an engine that could not read the pack says nothing
 * about the bytes. The unpack's own allocations are among the points in
 * the sanitized profile, whose engine asks the allocator for each block.
 * A pack that breaks a rule is the messageerror. Each point has fresh
 * windows: a refused engine allocation fails the runtime it was asked in. */
static void wo_arrival_cut_cases(void)
{
    os64_dom_window_message_t message;
    os64_dom_arrival_refusal_t refusal;
    os64_js_outcome_t out;
    wo_arrival_setup(&message);
    check(os64_dom_window_message(wo.windows[1].dom, wo_token(0), &message, &refusal, &out) == OS64_DOM_ARRIVAL_MESSAGE &&
          wo.heard_messages == 1 && wo.heard_errors == 0, "arrival cuts: the pack arrives whole, one message heard");
    uint8_t junk[] = {0x00, 0x01, 0x02};
    os64_dom_window_message_t bad = {.origin = "https://a.test", .target_origin = "*", .pack = junk,
                                     .pack_length = sizeof(junk)};
    check(os64_dom_window_message(wo.windows[1].dom, wo_token(0), &bad, &refusal, &out) == OS64_DOM_ARRIVAL_ERROR &&
          refusal.rule != 0 && wo.heard_messages == 1 && wo.heard_errors == 1,
          "arrival cuts: a pack that breaks a rule is an error, one messageerror heard");
    wo_close_standalone();
    size_t failed[2] = {0, 0};
    for (int heap = 0; heap < 2; heap++)
        for (size_t at = 1;; at++) {
            wo_arrival_setup(&message);
            Cut *cut = heap ? &engine_cut : &binding_cut;
            cut_arm(cut, (heap ? attempts : dom_attempts) + at);
            os64_dom_arrival_t arrival = os64_dom_window_message(wo.windows[1].dom, wo_token(0), &message, &refusal, &out);
            bool met = cut_end(cut);
            if (!met)
                check(arrival == OS64_DOM_ARRIVAL_MESSAGE && wo.heard_messages == 1 && wo.heard_errors == 0,
                      "arrival cuts: past the last allocation the pack arrives, heard once");
            else {
                failed[heap]++;
                check(arrival == OS64_DOM_ARRIVAL_FAILED && wo.heard_messages == 0 && wo.heard_errors == 0,
                      "arrival cuts: a refused allocation fails the arrival and dispatches nothing");
            }
            wo_close_standalone();
            check(dom_settled(), "arrival cuts: a refused allocation returns every other");
            if (!met) break;
        }
    check(failed[0] > 0 && failed[1] > 0, "arrival cuts: each heap has allocations to refuse");
    printf("window.open arrival cuts: %zu and %zu arrivals failed (binding, engine)\n", failed[0], failed[1]);
}

static void wo_location_cases(void)
{
    check(wo_open_standalone(), "window location: three windows");
    wo_run(0, "globalThis.w=open('/x');"
              "assert(w.location.href==='about:blank'&&w.location.origin==='https://a.test','before hello: about:blank of the opener');"
              "assert(w.location===w.location,'one Location');",
              "window location: the mirror before hello");
    wo.links[0].hello = true;
    wo_run(0,
        "const l=w.location;throws('SecurityError',()=>l.href);throws('SecurityError',()=>l.hash);"
        "throws('SecurityError',()=>l.assign('/a'));throws('SecurityError',()=>l.reload);"
        "throws('SecurityError',()=>{l.hash='x'});"
        "assert(l.then===undefined&&l[Symbol.toStringTag]===undefined,'the undefined keys');"
        "assert(Reflect.ownKeys(l).length===6&&Object.getPrototypeOf(l)===null,'the cross-origin shape');"
        "l.href='/n';",
        "window location: a cross-origin mirror");
    check(wo.navigates == 1 && !strcmp(wo.navigated, "https://a.test/n") && !wo.navigate_replace &&
          wo.navigate_source == wo.windows[0].dom, "window location: href navigates, resolved against the entry");
    wo_run(0, "w.location.replace('/r');", "window location: replace");
    check(wo.navigates == 2 && !strcmp(wo.navigated, "https://a.test/r") && wo.navigate_replace,
          "window location: replace replaces");
    wo_run(0, "w.location='/s';w.focus();", "window location: the handle's location setter");
    check(wo.navigates == 3 && !strcmp(wo.navigated, "https://a.test/s") && wo.focuses == 1,
          "window location: setting the handle's location navigates; focus asked");
    /* A host that refuses (the source's sandbox): every navigating door of
     * a handle throws SecurityError and nothing is navigated; a close the
     * host refuses carries its source and leaves the window open. */
    wo.refuse = true;
    wo_run(0, "throws('SecurityError',()=>{w.location='/t'});throws('SecurityError',()=>{w.location.href='/t'});"
              "throws('SecurityError',()=>w.location.replace('/t'));"
              "w.close();assert(w.closed===false,'a refused close leaves it open');",
           "window location: a refusing host");
    check(wo.navigates == 3 && wo.close_source == wo.windows[0].dom,
          "window location: nothing navigated; the close names its source");
    wo.refuse = false;
    wo.close_source = NULL;
    wo.open_to = 2;
    wo_run(0, "globalThis.v=open('/same');", "window location: a same-origin window");
    wo.links[1].hello = true;
    wo_run(0,
        "const l=v.location;"
        "assert(l.href==='https://a.test/same'&&l.pathname==='/same'&&l.host==='a.test'&&l.origin==='https://a.test','parts');"
        "assert(l.toString()==='https://a.test/same'&&Reflect.ownKeys(l).length===16,'the whole shape');"
        "throws('SecurityError',()=>{l.hash='x'});throws('SecurityError',()=>l.reload);"
        "throws('SecurityError',()=>l.ancestorOrigins);l.assign('/t');",
        "window location: a same-origin mirror");
    check(wo.navigates == 4 && !strcmp(wo.navigated, "https://a.test/t"), "window location: assign navigates");
    /* A poll of `closed` and `href` costs nothing past the first read. */
    wo_run(0,
        "const closed=()=>{let n=0;for(let i=0;i<1000;i++)if(v.closed)n++;return n;};"
        "const href=()=>{let n=0;for(let i=0;i<1000;i++)if(v.location.href.length===0)n++;return n;};"
        "closed();href();let a=attempts();const c=closed();let b=attempts();"
        "assert(c===0&&a===b,'the closed poll allocated '+(b-a));"
        "a=attempts();const h=href();b=attempts();"
        "assert(h===0&&a===b,'the href poll allocated '+(b-a));",
        "window location: 1,000 reads of closed and href allocate nothing");
    wo.windows[2].serial++;
    wo.windows[2].address = "https://a.test/moved";
    wo_run(0, "assert(v.location.href==='https://a.test/moved','a new serial reads again');",
           "window location: the serial moves");
    /* libdom empties a closed mirror itself: a host that still answers the
     * last address, origin and serial, the serial v's href was last read
     * at, is read as "" and "null" all the same. */
    wo.closed_keeps = true;
    wo_run(0,
        "w.close();v.close();"
        "for(const x of [w,v]){const l=x.location;"
        "assert(x.closed===true&&l.href===''&&l.toString()===''&&l.origin==='null','href, toString and origin');"
        "for(const k of ['protocol','host','hostname','port','pathname','search','hash'])"
        "assert(l[k]==='','the part '+k+' is empty');}",
        "window location: a closed mirror whose host kept its address");
    wo.closed_keeps = false;
    /* A closed mirror is an empty Location for every reader, so a poll of
     * href then closed reaches its closed check; w's mirror was of another
     * origin, v's of this one. */
    wo_run(0,
        "w.close();v.close();const seen=[];for(const x of [w,v])seen.push(x.location.href,x.closed);"
        "assert(seen.join()===',true,,true','the poll reads empty, then closed');"
        "for(const x of [w,v]){const l=x.location;"
        "assert(typeof l==='object'&&l.toString()===''&&l.pathname===''&&l.host===''&&l.hash===''&&"
        "l.search===''&&l.origin==='null','every read empty');"
        "assert(Reflect.ownKeys(l).length===16&&'pathname' in l&&"
        "typeof Object.getOwnPropertyDescriptor(l,'href').get==='function','the same-origin keys');"
        "l.href='/c';l.assign('/c');l.replace('/c');x.location='/c';x.postMessage(1,'*');"
        "throws('SecurityError',()=>l.reload);throws('SecurityError',()=>l.ancestorOrigins);"
        "throws('SecurityError',()=>{l.hash='x'});}",
        "window location: a closed mirror");
    check(wo.navigates == 4, "window location: a closed link navigates nothing");
    wo_close_standalone();
    check(dom_settled(), "window location: teardown returns every allocation");
}

static void wo_opened_cases(void)
{
    check(wo_open_standalone(), "opened window: three windows");
    wo_run(0, "globalThis.w=open('/x');", "opened window: opened");
    os64_js_outcome_t out;
    check(os64_dom_window_opened(wo.windows[1].dom, wo_token(0), OS64_DOM_OPENED_BY_SCRIPT, &out) == OS64_JS_OK,
          "opened window: told");
    wo_run(1,
        "assert(opener!==null&&opener.opener===null,'an opener, whose own opener this window is not told');"
        "opener.close();assert(opener.closed===false,'a window does not close its opener');"
        "assert(locationbar.visible===true,'not a popup');"
        "opener=null;assert(opener===null,'disowned');",
        "opened window: opener");
    /* A close the host refuses (the source's sandbox) leaves the window
     * open, and the next close asks again. */
    wo.refuse = true;
    wo_run(1, "close();assert(closed===false,'refused: open');close();assert(closed===false,'refused again');",
           "opened window: a refused close");
    check(wo.close_selfs == 0 && wo.close_source == wo.windows[1].dom, "opened window: refused, naming its source");
    wo.refuse = false;
    wo_run(1, "close();assert(closed===true,'closing');close();", "opened window: close");
    check(wo.disowns == 1 && wo.close_selfs == 1 && wo.closes == 0, "opened window: disowned once, closed itself once");
    wo_run(0, "w.postMessage('still','*');", "opened window: a disowned link still carries messages");
    wo_run(1, "globalThis.heard=[];onmessage=e=>heard.push(e);", "opened window: listening");
    os64_dom_arrival_refusal_t refusal;
    check(wo_deliver(&refusal) == OS64_DOM_ARRIVAL_MESSAGE, "opened window: delivered after the disown");
    wo_run(1, "assert(heard[0].data==='still'&&heard[0].source!==null,'from its source');",
           "opened window: the message names its source");
    /* Born disowned, and a window no script opened. */
    check(os64_dom_window_opened(wo.windows[2].dom, wo_token(0), OS64_DOM_OPENED_DISOWNED, &out) == OS64_JS_OK,
          "opened window: born disowned");
    wo_run(2, "assert(opener===null,'no opener');close();assert(closed===false,'not opened by script');",
           "opened window: disowned and not script-closable");
    check(wo.close_selfs == 1 && wo.disowns == 1, "opened window: neither asked the host");
    /* An opener whose link has closed is null. */
    check(os64_dom_window_opened(wo.windows[2].dom, wo_token(0), 0, &out) == OS64_JS_OK, "opened window: told again");
    wo_run(2, "assert(opener!==null,'an opener while its link is live');", "opened window: a live parent link");
    wo.links[0].closed = true;
    wo_run(2, "assert(opener===null,'none once it has closed');", "opened window: a closed parent link");
    wo_close_standalone();
    check(dom_settled(), "opened window: teardown returns every allocation");
}

/* An allocation refused anywhere in an open, a post, a location read and
 * an arrival: nothing leaks, and the sweep ends when an operation needs no
 * more. */
static void wo_sweep_cases(void)
{
    size_t refused = 0;
    for (int heap = 0; heap < 2; heap++)
        for (size_t at = 1;; at++) {
            check(wo_open_standalone(), "window sweep: windows");
            wo.links[0].hello = false;
            p2b_script(&wo.windows[1].fixture, "onmessage=()=>{};", "window sweep: a listener");
            Cut *cut = heap ? &engine_cut : &binding_cut;
            cut_arm(cut, (heap ? attempts : dom_attempts) + at);
            os64_js_outcome_t out;
            const char *source = "try{const w=open('/x');w.postMessage({a:[1,2]},'*');w.location.href;w.closed;}catch(e){}";
            os64_js_run(wo.windows[0].fixture.runtime, source, strlen(source), "sweep", &out);
            if (wo.queued) {
                os64_dom_arrival_refusal_t refusal;
                check(wo_deliver(&refusal) != OS64_DOM_ARRIVAL_ERROR,
                      "window sweep: a refused allocation is never a messageerror");
            }
            bool met = cut_end(cut);
            wo_close_standalone();
            check(dom_settled(), "window sweep: a refused allocation returns every other");
            if (!met) break;
            refused++;
            dom_sweeps++;
        }
    printf("window.open sweeps: %zu allocations refused\n", refused);
}

/* ── With frames: one window, its frames' contexts ─────────────────── */

typedef struct { unsigned asked; os64_dom_t *target; } WoAsked;

static bool wo_nav_snapshot(void *opaque, os64_dom_t *source, os64_dom_t *target, os64_dom_frame_nav_snapshot_t *s)
{
    (void)source;
    WoAsked *a = opaque;
    a->asked++;
    a->target = target;
    s->target_loaded = true;
    return true;
}

static bool wo_nav_allow(void *opaque, const os64_dom_frame_nav_request_t *r, os64_dom_frame_nav_phase_t p)
{
    (void)opaque; (void)r; (void)p;
    return true;
}

/* The cluster's hook: an untouched iframe of the top's document offered to
 * it gets a window of `origin` named as its iframe is, as yonder's hook
 * admits one, while `admit` holds, and is refused otherwise. */
typedef struct {
    os64_dom_cluster_t *cluster;
    os64_dom_context_t *parent;
    const way_origin_t *origin;
    bool admit;
    unsigned offered;
    os64_dom_t *made;
    os64_dom_context_t *context;
    const os64_html_node_t *document;   /* the top's, where the finder looks */
} WoWanted;

static os64_dom_child_t wo_child(os64_dom_cluster_t *cluster, const way_origin_t *origin, const char *url);

static void wo_wanted(void *opaque, os64_dom_t *holder, const os64_html_node_t *element)
{
    (void)holder;
    WoWanted *w = opaque;
    w->offered++;
    if (!w->admit) return;
    const os64_html_attr_t *name = os64_html_attr(element, "name");
    os64_dom_child_t child = wo_child(w->cluster, w->origin, "https://a.test/made");
    os64_js_outcome_t out;
    if (!child.binding) return;
    w->context = os64_dom_context_create(w->cluster, w->parent, child.binding, element,
                                         name && name->value ? name->value : "", &out).context;
    if (w->context) w->made = child.binding;
}

/* The finder's half that admits: the iframe of the top's document so named,
 * offered to the hook as yonder joins the frame it finds. */
static WoWanted *wo_finding;
static os64_dom_context_t *wo_find_made(os64_dom_t *asker, const char *name, size_t length)
{
    WoWanted *w = wo_finding;
    for (const os64_html_node_t *n = w->document; n; n = os64_html_shadow_including_next(w->document, n)) {
        const os64_html_attr_t *called = n->kind == OS64_HTML_ELEMENT ? os64_html_attr(n, "name") : NULL;
        if (!called || strlen(called->value) != length || memcmp(called->value, name, length)) continue;
        w->context = NULL;
        wo_wanted(w, asker, n);
        return w->context;
    }
    return NULL;
}

/* A lookup that takes longer than its script may run, and finds nobody. */
static os64_dom_context_t *wo_find_late(os64_dom_t *asker, const char *name, size_t length)
{
    (void)asker; (void)name; (void)length;
    dom_clock += 60000000;
    return NULL;
}

/* The front door's page helpers (test_dom_frames_door.c has its own: that
 * file is a translation unit of public headers alone). */
static os64_html_document_t *wo_parse(const char *html, os64_page_state_t **state)
{
    os64_html_options_t options = os64_html_options_default();
    options.charset = "utf-8";
    os64_html_parser_t *parser = os64_html_parser_new(&options);
    if (!parser) abort();
    os64_html_parser_feed(parser, html, strlen(html));
    os64_html_document_t *document = os64_html_parser_finish(parser);
    *state = os64_page_state_create(document, 0);
    return document;
}

static os64_dom_options_t wo_frame_options(const char *url)
{
    os64_dom_options_t options = p2b_options(url);
    options.modern = true;
    options.shadow_trees = true;
    return options;
}

static os64_dom_child_t wo_child(os64_dom_cluster_t *cluster, const way_origin_t *origin, const char *url)
{
    os64_page_state_t *state;
    os64_html_document_t *document = wo_parse("<!doctype html><html><body><p>child</p></body></html>", &state);
    os64_dom_options_t options = wo_frame_options(url);
    os64_dom_installation_t installation = {.engine_headroom = OS64_DOM_CHILD_ENGINE_HEADROOM, .now_ms = 2000,
                                            .now_us = 2000000};
    installation.timing.origin_us = 1000000;
    installation.timing.origin_epoch_us = 1234000000;
    for (unsigned i = 0; i < OS64_DOM_TIMING_COUNT; ++i) installation.timing.at[i] = OS64_DOM_TIMING_NOT_YET;
    os64_js_outcome_t out;
    os64_dom_child_t child = os64_dom_create_child_with_origin(cluster, document, state, &options, &installation,
                                                               origin, &out);
    if (!child.consumed) {
        os64_page_state_free(state);
        os64_html_document_free(document);
    }
    return child;
}

static bool wo_realm_run(os64_js_realm_t *realm, const char *body, const char *name)
{
    size_t length = strlen(STORAGE_ASSERT) + strlen(body) + 3;
    char *source = malloc(length);
    if (!source) abort();
    snprintf(source, length, "%s{%s}", STORAGE_ASSERT, body);
    bool ran = realm_script(realm, source, name);
    free(source);
    return ran;
}

static void wo_frames_cases(void)
{
    static const char html[] = "<!doctype html><html><body><iframe id=one name=first></iframe>"
                               "<iframe id=two name=second></iframe><iframe id=three name=untouched></iframe>"
                               "</body></html>";
    memset(&wo, 0, sizeof(wo));
    wo.open_to = -1;
    os64_js_config_t config = fixture_config();
    config.limits.memory_bytes = 64u << 20;
    os64_js_outcome_t out;
    os64_js_runtime_t *runtime = NULL;
    check(os64_js_create_with_teardown(&config, OS64_JS_TEARDOWN_FATAL, OS64_JS_ABI_ID, &runtime, &out) == OS64_JS_OK,
          "window.open frames: runtime");
    os64_dom_cluster_limits_t limits = {64u << 20, 16u << 20, 8u << 20, 256u << 20, 128u << 20};
    os64_dom_cluster_t *cluster = os64_dom_cluster_create_with_browser_jobs(runtime, &limits, &out);
    os64_js_realm_t *realm = os64_js_primary_realm(runtime, OS64_JS_ABI_ID, &out);
    way_origin_t a, b;
    way_origin_of("https://a.test/", 0, &a);
    way_origin_of("https://b.test/", 0, &b);
    os64_page_state_t *state;
    os64_html_document_t *document = wo_parse(html, &state);
    os64_dom_options_t options = wo_frame_options("https://a.test/parent");
    os64_dom_admission_t admission = os64_dom_create_in_realm_with_origin(cluster, realm, document, state, &options,
                                                                          &a, &out);
    if (!admission.consumed) {
        os64_page_state_free(state);
        os64_html_document_free(document);
    }
    os64_dom_t *top = admission.binding;
    os64_dom_context_t *root = top ? os64_dom_context_create(cluster, NULL, top, NULL, "the-top", &out).context : NULL;
    os64_dom_child_t first = wo_child(cluster, &a, "https://a.test/first");
    os64_dom_child_t second = wo_child(cluster, &b, "https://b.test/second");
    const os64_html_node_t *one = native_id(document->document, "one"), *two = native_id(document->document, "two");
    os64_dom_context_t *c1 = os64_dom_context_create(cluster, root, first.binding, one, "first", &out).context;
    os64_dom_context_t *c2 = os64_dom_context_create(cluster, root, second.binding, two, "second", &out).context;
    check(top && root && c1 && c2, "window.open frames: a window of two frames");
    WoAsked asked = {0};
    os64_dom_frame_nav_policy_t policy = {.opaque = &asked, .snapshot = wo_nav_snapshot, .allow = wo_nav_allow};
    WoWanted wanted = {.cluster = cluster, .parent = root, .origin = &a, .document = document->document};
    wo.names[0] = (__typeof__(wo.names[0])){first.binding, "first", c1};
    wo.names[1] = (__typeof__(wo.names[0])){first.binding, "second", c2};
    wo.names[2] = (__typeof__(wo.names[0])){top, "first", c1};
    wo.names[3] = (__typeof__(wo.names[0])){top, "second", c2};
    wo.names[4] = (__typeof__(wo.names[0])){second.binding, "second", c2};
    check(os64_dom_frames_navigation_policy(cluster, &policy, &out) == OS64_JS_OK &&
          os64_dom_frames_wanted(cluster, wo_wanted, &wanted, &out) == OS64_JS_OK,
          "window.open frames: a policy and a hook");
    wo.windows[0].dom = top;
    wo_provide(top, 0);
    wo_provide(first.binding, 0);
    wo_provide(second.binding, 0);
    wo_realm_run(first.realm,
        "assert(open('','_self')===window&&open('','_parent')===parent&&open('','_top')===top,'keywords');"
        "assert(open('','_parent','noopener')===parent,'a keyword returns its window, noopener or not');"
        "assert(open('','second')===parent.frames[1],'a cross-origin sibling under its own origin\\'s top');"
        "assert(open('','first')===window,'its own name');",
        "window.open frames: from the same-origin frame");
    wo_realm_run(realm,
        "assert(open('','first')===frames[0]&&open('','second')===frames[1],'its frames by name');"
        "assert(open('/w','first')===frames[0],'navigated and returned');"
        "assert(open('/z','first','noopener')===null,'a named frame asked with noopener is navigated, null returned');",
        "window.open frames: from the top");
    check(asked.asked == 2 && asked.target == first.binding && wo.opens == 0,
          "window.open frames: both named navigations went through the door; the host was asked nothing");
    wo_realm_run(second.realm,
        "assert(open('','second')===window,'its own name first');"
        "assert(open('','first')===null,'a name the host finds no window for');",
        "window.open frames: from the cross-origin frame");
    check(wo.opens == 1 && !strcmp(wo.asked_name, "first") && wo.asked_context == c2 && wo.asked_source == second.binding,
          "window.open frames: a name nobody has is a new window's, filed under the asking frame");
    /* `named` is asked for a name and not for a keyword or no name. */
    unsigned name_asks = wo.name_asks;
    wo_realm_run(first.realm, "open('','_self');open('','_TOP');open('/n','_blank');open('/n','');",
                 "window.open frames: no name");
    check(wo.name_asks == name_asks && wo.opens == 3, "window.open frames: a keyword and no name look nothing up");
    wo.opens = 1;
    /* The host may admit the frame it finds, `named` being under no loan:
     * navigated and returned, `open` asked nothing; one the hook refuses is
     * no frame. */
    wo_finding = &wanted;
    wo.name_make = wo_find_made;
    wanted.admit = true;
    wo_realm_run(realm,
        "const w=open('/u2','untouched');"
        "assert(w!==null&&w===document.getElementById('three').contentWindow,'a frame in the markup never touched');",
        "window.open frames: an untouched frame by name");
    check(wanted.offered == 1 && wanted.made && asked.asked == 3 && asked.target == wanted.made && wo.opens == 1,
          "window.open frames: the untouched frame was made, navigated through the door, the host asked nothing");
    wanted.made = NULL;
    wo_realm_run(realm,
        "const f=document.createElement('iframe');f.name='child';document.body.append(f);"
        "const w=open('/result','child');assert(w!==null&&w===f.contentWindow,'appended in this task');",
        "window.open frames: a frame appended in the same task, by name");
    check(wanted.offered == 2 && wanted.made && asked.asked == 4 && asked.target == wanted.made && wo.opens == 1,
          "window.open frames: the appended frame was made and navigated, the host asked nothing");
    wo.names[5] = (__typeof__(wo.names[0])){top, "child", wanted.context};
    wanted.admit = false;
    wo_realm_run(realm,
        "const f=document.createElement('iframe');f.name='refused';document.body.append(f);"
        "assert(open('/r','refused')===null&&f.contentWindow===null,'a frame the hook refuses is no frame');",
        "window.open frames: a frame the hook refuses, by name");
    check(wanted.offered == 4 && wo.opens == 2 && !strcmp(wo.asked_name, "refused") && wo.asked_context == NULL,
          "window.open frames: the refused frame's name is a new window's");
    wo.name_make = NULL;
    /* An answer that cannot be navigated is none: a frame taken out in this
     * task keeps its context until the host's turn. */
    wo_realm_run(realm,
        "const f=document.querySelector('iframe[name=child]');f.remove();"
        "assert(open('/gone','child')===null,'a frame taken out of the page is no window');",
        "window.open frames: a frame out of the page, by name");
    check(wo.opens == 3 && !strcmp(wo.asked_name, "child"), "window.open frames: its name is a new window's");
    wo.open_to = 1;
    wo_realm_run(realm, "globalThis.w=open('/p');globalThis.fc=w.close;assert(w.close===fc,'one function a realm');",
                 "window.open frames: the top opens a window");
    wo_realm_run(first.realm,
        "assert(parent.w.close===parent.w.close&&parent.w.close!==parent.fc,'another realm, another function');",
        "window.open frames: a frame reads the top's handle");
    /* A close the frame calls names the frame, the incumbent whose sandbox
     * the host holds the close to, whether the function it calls is its
     * own realm's or the top's (fc, made in the top's realm). Refused
     * here, so the window stays. */
    wo.refuse = true;
    wo.close_source = NULL;
    wo_realm_run(first.realm, "parent.w.close();assert(parent.w.closed===false,'a refused close leaves it open');",
                 "window.open frames: a frame closes the top's window");
    check(wo.close_source == first.binding, "window.open frames: the close names the frame that called it");
    wo.close_source = NULL;
    wo_realm_run(first.realm, "parent.fc();assert(parent.w.closed===false,'a refused close leaves it open');",
                 "window.open frames: a frame calls the top's own close function");
    check(wo.close_source == first.binding, "window.open frames: and so does the top's function, the frame calling it");
    wo.refuse = false;
    wo.open_to = -1;
    check(os64_dom_window_opened(first.binding, OS64_DOM_NO_LINK, 0, &out) == OS64_JS_BAD_ARGUMENT,
          "window.open frames: a frame is no opened window");
    /* Its parent link is the top's own child link here, which the fake
     * host answers as live: enough for `opener`. */
    check(os64_dom_window_opened(top, wo_token(0), OS64_DOM_OPENED_BY_SCRIPT, &out) == OS64_JS_OK,
          "window.open frames: the top is one");
    wo_realm_run(first.realm, "assert(top.opener!==null&&top.opener===top.opener,'the opener of the top');",
                 "window.open frames: a same-origin frame reads the top's opener");
    wo_realm_run(second.realm, "assert(top.opener!==null,'across origins too');"
                               "top.close();assert(top.closed===true,'closing, read across origins');",
                 "window.open frames: a cross-origin frame closes the top");
    check(wo.close_selfs == 1, "window.open frames: through the cross-origin close");
    wo_realm_run(first.realm, "close();top.close();", "window.open frames: a same-origin frame closes the top");
    wo_realm_run(realm, "assert(closed===true,'the top is closing');", "window.open frames: closing");
    check(wo.close_selfs == 1, "window.open frames: a frame's own close is nothing, and the top closes once");
    /* A frame that asked ends once, when its element leaves. */
    wo_realm_run(second.realm, "assert(open('/u','','noopener')===null,'started unlinked');",
                 "window.open frames: the cross-origin frame asks for a window");
    check(wo.unlinked == 1 && wo.ended == 0, "window.open frames: asked, nothing ended");
    wo_realm_run(realm, "document.getElementById('two').remove();", "window.open frames: its element removed");
    check(wo.ended == 1 && wo.ended_context == c2, "window.open frames: the removed frame ended once");
    check(os64_dom_context_discard(c2, os64_dom_context_generation(c2), true, &out) == OS64_JS_OK && wo.ended == 1,
          "window.open frames: its discard ends nothing more");
    /* A frame that removes its own iframe is no longer fully active: open()
     * asks nothing and answers null, a keyword included, and the
     * three-argument document.open throws InvalidAccessError; the removal
     * inside the address's conversion counts too. */
    wo_realm_run(realm,
        "for(const id of ['four','five']){const f=document.createElement('iframe');f.id=id;document.body.append(f);}",
        "window.open frames: two more frames");
    os64_dom_child_t gone = wo_child(cluster, &a, "https://a.test/gone");
    os64_dom_child_t gone2 = wo_child(cluster, &a, "https://a.test/gone2");
    os64_dom_context_t *c4 = os64_dom_context_create(cluster, root, gone.binding,
                                                     native_id(document->document, "four"), "gone", &out).context;
    os64_dom_context_t *c5 = os64_dom_context_create(cluster, root, gone2.binding,
                                                     native_id(document->document, "five"), "gone2", &out).context;
    check(c4 && c5, "window.open frames: the two frames hold windows");
    wo_provide(gone.binding, 0);
    wo_provide(gone2.binding, 0);
    unsigned opens = wo.opens;
    wo_realm_run(gone.realm, "assert(open('/before')===null,'asked, refused');", "window.open frames: a frame asks");
    check(wo.opens == opens + 1 && wo.ended == 1, "window.open frames: the frame asked once, nothing ended");
    wo_realm_run(gone.realm,
        "parent.document.getElementById('four').remove();"
        "assert(open('/x')===null,'a removed frame opens nothing');"
        "assert(open('','_self')===null,'nor answers a keyword');"
        "let e=null;try{document.open('/d','n','')}catch(x){e=x}"
        "assert(e&&e.name==='InvalidAccessError','three-argument document.open throws');",
        "window.open frames: a frame that removed its own iframe");
    check(wo.opens == opens + 1 && wo.ended == 2 && wo.ended_context == c4,
          "window.open frames: the removed frame asked nothing and ended once");
    check(os64_dom_context_discard(c4, os64_dom_context_generation(c4), true, &out) == OS64_JS_OK && wo.ended == 2,
          "window.open frames: its discard ends nothing more");
    /* A frame still in its document whose realm retires inside the
     * address's conversion no longer delivers: null, nothing asked. */
    os64_dom_child_t retiring = wo_child(cluster, &a, "https://a.test/retiring");
    wo_realm_run(realm, "const f=document.createElement('iframe');f.id='six';document.body.append(f);",
                 "window.open frames: a frame to retire");
    check(os64_dom_context_create(cluster, root, retiring.binding, native_id(document->document, "six"), "retiring",
                                  &out).context != NULL,
          "window.open frames: the frame to retire holds a window");
    wo_provide(retiring.binding, 0);
    retirement_realms[2] = retiring.realm;
    check(os64_js_realm_task_begin(retiring.realm, OS64_JS_ABI_ID, "window.open retire", &out) == OS64_JS_OK,
          "window.open frames: a task to expose the retirement mark");
    JSContext *rctx = os64_js_realm_context(retiring.realm, OS64_JS_ABI_ID, &out);
    JSValue rglobal = JS_GetGlobalObject(rctx);
    check(JS_SetPropertyStr(rctx, rglobal, "retire",
                            JS_NewCFunctionMagic(rctx, retirement_mark, "retire", 0, JS_CFUNC_generic_magic, 2)) >= 0,
          "window.open frames: the retirement mark exposed");
    JS_FreeValue(rctx, rglobal);
    check(os64_js_task_end(runtime, OS64_JS_ABI_ID, &out) == OS64_JS_OK, "window.open frames: its task ends");
    wo_realm_run(retiring.realm,
        "globalThis.later=w=>{const o=w.open('/late');if(o===null)return 'null';"
        "const r=[o.opener===w?'opener':'other'];"
        "for(const f of [()=>{o.location.href='/n'},()=>o.location.replace('/r'),()=>{o.location='/s'}])"
        "try{r.push(String(f()))}catch(e){r.push(e.name)}return r.join()};",
        "window.open frames: a function the frame keeps for after its retirement");
    wo_realm_run(retiring.realm,
        "let r;try{r=open({toString(){retire();return '/x'}})}catch(x){r=x}"
        "assert(r===null,'a window that stopped delivering opens nothing');",
        "window.open frames: a frame retired inside a conversion");
    retirement_realms[2] = NULL;
    check(os64_js_realm_is_retired(retiring.realm) && wo.opens == opens + 1,
          "window.open frames: a retired window asked nothing");
    wo_realm_run(gone2.realm,
        "const f=parent.document.getElementById('five');"
        "assert(open({toString(){f.remove();return '/x'}})===null,'removed while its address converted');",
        "window.open frames: the frame removed inside a conversion");
    check(wo.opens == opens + 1 && wo.ended == 2,
          "window.open frames: removed in a conversion, nothing asked and nothing ended");
    check(os64_dom_context_discard(c5, os64_dom_context_generation(c5), true, &out) == OS64_JS_OK && wo.ended == 2,
          "window.open frames: a frame that never asked ends nothing");
    /* A frame whose one ask was for an unlinked window still ends once: the
     * host may hold an ask filed under that context that made no link, and
     * the end is how it learns the context has gone. */
    os64_dom_child_t lone = wo_child(cluster, &b, "https://b.test/lone");
    wo_realm_run(realm, "const f=document.createElement('iframe');f.id='seven';document.body.append(f);",
                 "window.open frames: a frame that asks only unlinked");
    os64_dom_context_t *c7 = os64_dom_context_create(cluster, root, lone.binding, native_id(document->document, "seven"),
                                                     "lone", &out).context;
    check(c7 != NULL, "window.open frames: the unlinked asker holds a window");
    wo_provide(lone.binding, 0);
    unsigned unlinked = wo.unlinked;
    wo_realm_run(lone.realm, "assert(open('/u','_blank','noopener')===null,'unlinked: null');",
                 "window.open frames: the frame asks for an unlinked window");
    check(wo.unlinked == unlinked + 1 && wo.asked_context == c7 && wo.ended == 2,
          "window.open frames: asked unlinked under its context, nothing ended");
    wo_realm_run(realm, "document.getElementById('seven').remove();", "window.open frames: the unlinked asker removed");
    check(wo.ended == 3 && wo.ended_context == c7, "window.open frames: the unlinked asker ended once");
    check(os64_dom_context_discard(c7, os64_dom_context_generation(c7), true, &out) == OS64_JS_OK && wo.ended == 3,
          "window.open frames: its discard ends nothing more");
    /* The retired frame's kept function, called by the top on the top's
     * window: Chrome 159 opens a window, whose opener the retired code
     * reads (kit chrome_f36_retired.txt, `rt_a removed open t`). The ask is
     * the entry's, the top's, as for the top's own call, so the host puts
     * the top's question (its popups setting and its sandbox): the retired
     * caller is no way around it. Its navigations of that window are taken
     * and dropped, as its own window's Location takes them (`rt_a removed
     * hrefset t`, `rt_b removed assign t`). */
    unsigned asks = wo.opens, navigates = wo.navigates;
    wo.open_to = 1;
    wo_realm_run(realm,
        "const r=document.getElementById('six').contentWindow.later(window);"
        "assert(r==='opener,undefined,undefined,undefined','the retired code opens, reads the opener and navigates "
        "nothing: '+r);",
        "window.open frames: a retired frame's function opens a window for the top");
    check(wo.opens == asks + 1 && wo.asked_source == top && wo.asked_context == NULL,
          "window.open frames: asked once, as the top's own open is");
    check(wo.navigates == navigates, "window.open frames: and the retired code's navigations asked nothing");
    wo.open_to = -1;
    asks = wo.opens;
    /* A removed frame's own job, whose entry is the removed frame: null,
     * nothing asked (its window is not fully active). */
    os64_dom_child_t jobber = wo_child(cluster, &a, "https://a.test/jobber");
    wo_realm_run(realm, "const f=document.createElement('iframe');f.id='jobber';document.body.append(f);",
                 "window.open frames: a frame whose job runs after its removal");
    os64_dom_context_t *cj = os64_dom_context_create(cluster, root, jobber.binding,
                                                     native_id(document->document, "jobber"), "jobber", &out).context;
    check(cj != NULL, "window.open frames: the frame with a job holds a window");
    wo_provide(jobber.binding, 0);
    wo_realm_run(jobber.realm,
        "globalThis.P=parent;globalThis.res='pending';"
        "new Promise(r=>globalThis.go=r).then(()=>{res=String(P.open('/job'))});",
        "window.open frames: the job waits");
    wo_realm_run(realm, "globalThis.kept=document.getElementById('jobber').contentWindow;"
                        "document.getElementById('jobber').remove();",
                 "window.open frames: the frame with a job removed");
    check(cj == NULL || os64_dom_context_discard(cj, os64_dom_context_generation(cj), true, &out) == OS64_JS_OK,
          "window.open frames: and discarded");
    wo_realm_run(realm, "kept.go();", "window.open frames: its job let go");
    wo_realm_run(realm, "assert(kept.res==='null','a removed frame\\'s job opens nothing: '+kept.res);",
                 "window.open frames: the removed frame's job ran");
    check(wo.opens == asks, "window.open frames: and asked nothing");
    /* The top's own asks never end a context; a frame discarded by the top's
     * replacement ends after the commit. */
    wo_realm_run(first.realm, "open('/v');", "window.open frames: the same-origin frame asks");
    wo_realm_run(realm, "open('/v');", "window.open frames: the top asks");
    check(wo.asked_source == top && wo.asked_context == NULL, "window.open frames: the top's links are filed under no frame");
    /* To another origin: a window a script opened keeps its name. */
    os64_dom_child_t next = wo_child(cluster, &b, "https://b.test/next");
    wo.watch_root = root;
    wo.watch_next = next.binding;
    check(os64_dom_context_replace(root, os64_dom_context_generation(root), next.binding, &out) == OS64_JS_OK,
          "window.open frames: the top navigates");
    check(wo.ended == 4 && wo.ended_context == c1 && wo.ended_after_commit,
          "window.open frames: the frame it discarded ended after the commit, the top did not");
    wo_realm_run(next.realm, "assert(window.name==='the-top','an opened window keeps its name');",
                 "window.open frames: the name across origins");
    /* A script whose budget the lookup spends ends there, and open() asks
     * for no window. Last, since the runtime ends with it. */
    wo_provide(next.binding, 0);
    asks = wo.opens;
    wo_realm_run(next.realm, "open('/r','nobody');", "window.open frames: a name nobody has");
    check(wo.opens == asks + 1, "window.open frames: is asked for");
    wo.name_make = wo_find_late;
    static const char late[] = "open('/late','late');";
    os64_js_realm_run(next.realm, late, strlen(late), "late-lookup", &out);
    check(out.status == OS64_JS_LIMIT && wo.opens == asks + 1,
          "window.open frames: a lookup past the script's time asks for no window");
    wo.name_make = NULL;
    os64_dom_cluster_drain(cluster);
    os64_js_destroy(runtime);
    os64_dom_cluster_free(cluster);
    memset(&wo, 0, sizeof(wo));
    check(dom_settled(), "window.open frames: teardown returns every allocation");
}

/* ── WO.6: a MessagePort across a link (lanes.inc) ─────────────────── */

/* Window 0 opens window 1 and tells it; window 1 keeps what arrives: each
 * message's data in `got`, each port under its message's data in `ports`,
 * whose messages it keeps as [tag, data] (an 'unstarted' one by a listener
 * alone), and a port inside a port's message under 'tag/data'. Window 0
 * keeps what its ports hear in `heard`. */
static void wo_port_setup(void)
{
    check(wo_open_standalone(), "window ports: three windows");
    wo.cap = 100;
    wo_run(0, "globalThis.heard=[];globalThis.w=open('/x');", "window ports: the opener");
    os64_js_outcome_t out;
    check(os64_dom_window_opened(wo.windows[1].dom, wo_token(0), OS64_DOM_OPENED_BY_SCRIPT, &out) == OS64_JS_OK,
          "window ports: the opened window is told");
    static const char keep[] =
        "globalThis.got=[];globalThis.ports={};"
        "onmessage=e=>{got.push(e.data);for(const p of e.ports){const tag=e.data;ports[tag]=p;"
        "if(tag==='unstarted')p.addEventListener('message',m=>got.push([tag,m.data]));"
        "else p.onmessage=m=>{got.push([tag,m.data,m.origin,m.source===null]);"
        "for(const q of m.ports){const t=tag+'/'+m.data;ports[t]=q;q.onmessage=n=>got.push([t,n.data]);}};}};";
    wo_run(1, keep, "window ports: the opened window keeps what arrives");
    wo_run(2, keep, "window ports: the third window keeps what arrives");
}

static void wo_port_cases(void)
{
    os64_dom_arrival_refusal_t refusal;
    os64_dom_port_arrival_t answer;
    os64_js_outcome_t out;
    wo_port_setup();
    check(os64_dom_lanes_owed(wo.windows[0].dom) == 0 && os64_dom_lanes_live(wo.windows[0].dom, wo_token(0)) == 0,
          "window ports: a window with no port across a link holds no lane");
    /* The opener hands the opened window a port; the answer comes back on it. */
    wo_run(0,
        "globalThis.c=new MessageChannel();"
        "c.port1.onmessage=e=>heard.push([e.data,e.origin,e.source===null,e.ports.length]);"
        "w.postMessage('take','*',[c.port2]);assert(lanes(0)===1,'one lane, reserved and shipped');",
        "window ports: a port posted through the handle");
    check(wo.queued == 1 && wo.queue[0].kind == WO_MESSAGE && wo.lane_asks == 1 && wo.links[0].lanes[0] == 1,
          "window ports: one MESSAGE, one lane asked, the opener's (low bit 0)");
    check(wo_step(&refusal, NULL) == OS64_DOM_ARRIVAL_MESSAGE && !refusal.unread && !refusal.lane,
          "window ports: the message arrives, its pack read");
    check(os64_dom_lanes_live(wo.windows[1].dom, wo_token(0)) == 1, "window ports: the lane opened at the other end");
    wo_run(1, "assert(got[0]==='take'&&ports.take instanceof MessagePort,'the event carried the port');"
              "ports.take.postMessage('back');",
           "window ports: the opened window answers on the port");
    check(wo.queued == 1 && wo.queue[0].kind == WO_PORT && wo.queue[0].lane == 2,
          "window ports: the answer goes as a PORT on the lane");
    /* A message from another window is stamped as it arrives (CLOCKS.md
     * § 4): its task runs 5 ms later and its timeStamp is the arrival. The
     * clock is moved off 0 first, which is the host's "no instant". */
    p2b_advance(1000);
    wo_run(0, "globalThis.arrived=performance.now();"
              "c.port1.addEventListener('message',e=>{globalThis.stamp=e.timeStamp},{once:true});",
           "window ports: the opener reads the clock as the answer arrives");
    check(wo_step(NULL, NULL) == OS64_DOM_ARRIVAL_MESSAGE, "window ports: the answer arrives");
    p2b_advance(5);
    wo_pump();
    wo_run(0, "assert(JSON.stringify(heard.shift())==='[\"back\",\"\",true,0]','heard on the port: no origin, no source');"
              "assert(stamp===arrived&&performance.now()>stamp,'stamped at its arrival: '+stamp+' '+arrived);"
              "c.port1.postMessage('again');",
           "window ports: the opener hears the answer on its port");
    wo_pump();
    wo_run(1, "assert(JSON.stringify(got.pop())==='[\"take\",\"again\",\"\",true]','the next one');",
           "window ports: a post the other way");
    check(wo.port_delivered == 2, "window ports: two PORTs delivered");
    /* The opened window hands the opener a port. */
    wo_run(0, "onmessage=e=>{globalThis.q=e.ports[0];q.postMessage('answer');};", "window ports: the opener listens");
    wo_run(1, "globalThis.d=new MessageChannel();d.port1.onmessage=e=>got.push(['d',e.data]);"
              "opener.postMessage('yours','*',[d.port2]);",
           "window ports: the opened window posts a port to its opener");
    check(wo.links[0].lanes[1] == 1 && wo.queue[0].kind == WO_MESSAGE, "window ports: a lane of the opened window's (low bit 1)");
    wo_pump();
    wo_run(1, "assert(JSON.stringify(got.pop())==='[\"d\",\"answer\"]','the opener answered on the port');",
           "window ports: the answer on the opened window's port");
    /* A port not started keeps what reaches it until it starts. */
    wo_run(0, "globalThis.e=new MessageChannel();w.postMessage('unstarted','*',[e.port2]);", "window ports: an unstarted port");
    wo_pump();
    wo_run(0, "e.port1.postMessage(1);e.port1.postMessage(2);", "window ports: posts to it");
    wo_pump();
    wo_run(1, "assert(!got.some(x=>Array.isArray(x)&&x[0]==='unstarted'),'nothing before start');ports.unstarted.start();",
           "window ports: start");
    wo_pump();
    wo_run(1, "const u=got.filter(x=>Array.isArray(x)&&x[0]==='unstarted').map(x=>x[1]);"
              "assert(JSON.stringify(u)==='[1,2]','in order, once started');",
           "window ports: what waited arrives in order");
    /* What waits for a port when it crosses follows right behind it: on its
     * own list (not started), or on the window's queue (started). */
    unsigned followed = wo.followed;
    wo_run(0,
        "globalThis.f=new MessageChannel();f.port1.postMessage('w1');f.port1.postMessage('w2');"
        "w.postMessage('f','*',[f.port2]);"
        "globalThis.g=new MessageChannel();g.port2.onmessage=()=>heard.push('not here');"
        "g.port1.postMessage('s1');g.port1.postMessage('s2');w.postMessage('g','*',[g.port2]);",
        "window ports: ports with messages waiting");
    check(wo.followed == followed + 4 && wo.queued == 6 && wo.queue[1].kind == WO_PORT && wo.queue[4].kind == WO_PORT,
          "window ports: each waiting message follows its record in the same ask");
    wo_pump();
    wo_run(1, "const f=got.filter(x=>Array.isArray(x)&&(x[0]==='f'||x[0]==='g')).map(x=>x[1]);"
              "assert(JSON.stringify(f)==='[\"w1\",\"w2\",\"s1\",\"s2\"]','both, in order: '+JSON.stringify(f));",
           "window ports: what waited arrives behind the port");
    wo_run(0, "assert(!heard.includes('not here'),'a shipped port hears nothing here');", "window ports: inert once sent");
    /* A message whose bytes made no record waits on a port not started;
     * sent on, the port takes it along as a pack no unpack takes, so the
     * other side hears a messageerror where this side would have, then
     * what waited behind it. */
    wo_run(0, "globalThis.kept=q;globalThis.r=new MessageChannel();w.postMessage('unstarted','*',[r.port2]);"
              "globalThis.back=[];addEventListener('message',e=>{if(e.data!=='back')return;const p=e.ports[0];"
              "p.onmessageerror=()=>back.push('error');p.onmessage=m=>back.push(m.data);});",
           "window ports: a port the opened window will not start");
    wo_pump();
    static const uint8_t no_record[] = {0};
    check(os64_dom_port_message(wo.windows[1].dom, wo_token(0), wo.links[0].lanes[0] << 1, 0, no_record,
                                sizeof(no_record), NULL, &out) == OS64_DOM_PORT_ERROR,
          "window ports: bytes that make no record wait on the port");
    wo_run(0, "r.port1.postMessage('behind');", "window ports: and a message behind them");
    wo_pump();
    unsigned packs_refused = wo.packs_refused;
    followed = wo.followed;
    wo_run(1, "opener.postMessage('back','*',[ports.unstarted]);", "window ports: the port sent back with both waiting");
    check(wo.packs_refused == packs_refused && wo.followed == followed + 2 && wo.queue[1].kind == WO_PORT &&
          wo.queue[1].length == 1, "window ports: the message with no record follows as one byte, within owl's rule");
    wo_pump();
    wo_run(0, "assert(JSON.stringify(back)==='[\"error\",\"behind\"]','a messageerror, then the message: '+JSON.stringify(back));"
              "q=kept;",
           "window ports: the other side hears a messageerror, then what waited");
    /* A port inside a port's message. */
    wo_run(0, "globalThis.h=new MessageChannel();h.port1.onmessage=e=>heard.push(['h',e.data]);"
              "c.port1.postMessage('deep',[h.port2]);",
           "window ports: a port in a port's message");
    wo_pump();
    wo_run(1, "ports['take/deep'].postMessage('up');", "window ports: the inner port answers");
    wo_pump();
    wo_run(0, "assert(JSON.stringify(heard.pop())==='[\"h\",\"up\"]','the inner port reached');",
           "window ports: the inner port's answer");
    /* The receiving end moved inside its window, a message on its way to it
     * meanwhile: it follows the port where it lands. */
    wo_run(1, "const m=new MessageChannel();"
              "m.port2.onmessage=e=>{globalThis.moved=e.ports[0];moved.onmessage=x=>got.push(['moved',x.data]);};"
              "m.port1.postMessage(null,[ports.take]);",
           "window ports: the receiving end sent on locally");
    wo_run(0, "c.port1.postMessage('follows');", "window ports: a post while it is in flight");
    check(wo_step(NULL, &answer) == OS64_DOM_ARRIVAL_MESSAGE && answer == OS64_DOM_PORT_DELIVERED,
          "window ports: delivered to the port in flight");
    wo_pump();
    wo_run(1, "assert(JSON.stringify(got.pop())==='[\"moved\",\"follows\"]','it followed');moved.postMessage('from moved');",
           "window ports: the message followed the port");
    wo_pump();
    wo_run(0, "assert(JSON.stringify(heard.pop())==='[\"from moved\",\"\",true,0]','the moved end posts on the lane');",
           "window ports: the moved end keeps its lane");
    /* Refusals leave the transfer list as it was. */
    wo.cap = 1;
    wo_run(0,
        "w.postMessage(0,'*');globalThis.r=new MessageChannel();globalThis.rl=[];r.port2.onmessage=e=>rl.push(e.data);"
        "const before=lanes(0);"
        "throws('QuotaExceededError',()=>w.postMessage('x','*',[r.port2]));"
        "throws('QuotaExceededError',()=>c.port1.postMessage('full'));"
        "assert(lanes(0)===before,'no lane kept');"
        "r.port1.postMessage('local');",
        "window ports: a full link");
    wo.cap = 100;
    wo_run(0, "throws('DataCloneError',()=>w.postMessage(()=>1,'*',[r.port2]));", "window ports: a value refused");
    wo.no_lane = true;
    wo_run(0, "assert(w.postMessage('x','*',[r.port2])===undefined,'no lane given: nothing posted');",
           "window ports: the host gives no lane");
    wo.no_lane = false;
    wo.links[0].closed = true;
    wo_run(0, "assert(w.postMessage('x','*',[r.port2])===undefined,'a closed link: nothing posted');"
              "assert(c.port1.postMessage('y')===undefined,'nor on a lane');",
           "window ports: a closed link");
    wo.links[0].closed = false;
    wo_pump();
    wo_run(0, "assert(JSON.stringify(rl)==='[\"local\"]','the port was never detached');", "window ports: still local");
    /* NOT LANDED: a record dropped before its pack is read closes its lanes. */
    unsigned closed_back = wo.closed_back;
    wo_run(0, "globalThis.n=new MessageChannel();w.postMessage('m','https://c.test',[n.port2]);",
           "window ports: a port to another origin");
    wo_pump();
    check(wo.closed_back == closed_back + 1, "window ports: a dropped record's lane is closed by the host");
    unsigned port_posts = wo.port_posts;
    wo_run(0, "n.port1.postMessage('nobody');", "window ports: a post on a closed lane");
    check(wo.port_posts == port_posts, "window ports: a lane the other side closed carries nothing");
    /* A record whose read throws: its lane opened, then given up. */
    static const uint8_t thrown[] = "OCP1\x01\x01\x02\xe8\x03\x00\x00\x15\x00\x01(";
    os64_dom_window_message_t forged = {.origin = "https://a.test", .target_origin = "*", .pack = thrown,
                                        .pack_length = sizeof(thrown) - 1};
    unsigned port_closes = wo.port_closes;
    check(os64_dom_window_message(wo.windows[1].dom, wo_token(0), &forged, &refusal, &out) == OS64_DOM_ARRIVAL_ERROR &&
          !refusal.unread && !refusal.lane, "window ports: a read that threw after the unpack");
    wo_pump();
    check(wo.port_closes == port_closes + 1 && wo.closes_for_no_lane >= 1,
          "window ports: its lane's close is owed and told; the sender held no such lane");
    /* A PORT or PORT_CLOSE for no lane is counted, never answered. */
    check(os64_dom_port_message(wo.windows[1].dom, wo_token(0), 4444, 0, thrown, sizeof(thrown) - 1, NULL, &out) ==
          OS64_DOM_PORT_NO_LANE && !os64_dom_port_closed(wo.windows[1].dom, wo_token(0), 4444),
          "window ports: no such lane");
    /* close() at one end reaches the other. A settle the link answers FULL
     * leaves the close owed and the lane open, and the next settle tells it. */
    port_posts = wo.port_posts;
    unsigned closes_before = wo.port_closes;
    wo.close_full = true;
    wo_run(1, "d.port1.close();", "window ports: close");
    size_t owed = os64_dom_lanes_owed(wo.windows[1].dom);
    os64_dom_lanes_settle(wo.windows[1].dom);
    check(owed >= 1 && os64_dom_lanes_owed(wo.windows[1].dom) == owed && wo.port_closes == closes_before,
          "window ports: a close the link answers FULL stays owed");
    /* Meanwhile the other side, which has not heard, posts a port on it:
     * the message goes nowhere, so the host is told it was dropped and
     * closes the lane it names. */
    closed_back = wo.closed_back;
    unsigned dropped = wo.port_dropped;
    wo_run(0, "q.postMessage('nobody here',[new MessageChannel().port2]);", "window ports: a post to an end closed untold");
    check(wo_step(NULL, &answer) == OS64_DOM_ARRIVAL_MESSAGE && answer == OS64_DOM_PORT_DROPPED &&
          wo.port_dropped == dropped + 1 && wo.closed_back == closed_back + 1,
          "window ports: a message for a port with no partner is dropped, the lane it carries closed");
    wo_step(NULL, NULL);
    port_posts = wo.port_posts;
    wo.close_full = false;
    os64_dom_lanes_settle(wo.windows[1].dom);
    check(os64_dom_lanes_owed(wo.windows[1].dom) == 0 && wo.port_closes == closes_before + owed,
          "window ports: the next settle tells it");
    wo_pump();
    wo_run(0, "q.postMessage('after close');", "window ports: a post to a closed end");
    check(wo.port_posts == port_posts, "window ports: the lane ended at both ends");
    /* A third runtime on the link, the stream's page, holds a lane the shown
     * one does not: an arriving PORT is asked of it next. */
    wo_run(0, "globalThis.s=new MessageChannel();s.port1.onmessage=e=>heard.push(['s',e.data]);"
              "w.postMessage('stream','*',[s.port2]);",
           "window ports: a port for the arriving page");
    check(wo.queued == 1, "window ports: one record");
    wo.queue[0].to = 2;
    wo.stream = 2;
    check(os64_dom_window_opened(wo.windows[2].dom, wo_token(0), OS64_DOM_OPENED_BY_SCRIPT, &out) == OS64_JS_OK,
          "window ports: the third window stands in for the arriving page");
    wo_pump();
    wo_run(0, "s.port1.postMessage('to the stream');", "window ports: a post to it");
    check(wo_step(NULL, &answer) == OS64_DOM_ARRIVAL_MESSAGE && answer == OS64_DOM_PORT_DELIVERED,
          "window ports: the shown window holds no such lane; the stream's does");
    wo_pump();
    wo_run(2, "assert(JSON.stringify(got.pop())==='[\"stream\",\"to the stream\",\"\",true]','heard');"
              "ports.stream.postMessage('from the stream');",
           "window ports: the stream's page hears and answers");
    wo_pump();
    wo_run(0, "assert(JSON.stringify(heard.pop())==='[\"s\",\"from the stream\"]','heard back');",
           "window ports: the answer from the stream's page");
    wo.stream = -1;
    /* A lane's rules: one of the wrong side's bit, or one already live,
     * breaks the link. */
    static const uint8_t odd[] = "OCP1\x01\x01\x02\x03\x00\x00\x00\x00";
    os64_dom_window_message_t wrong = {.origin = "https://a.test", .target_origin = "*", .pack = odd,
                                       .pack_length = sizeof(odd) - 1};
    check(os64_dom_window_message(wo.windows[1].dom, wo_token(0), &wrong, &refusal, &out) == OS64_DOM_ARRIVAL_ERROR &&
          refusal.lane, "window ports: a lane of the receiver's own bit breaks the link");
    static const uint8_t again[] = "OCP1\x01\x01\x02\x02\x00\x00\x00\x00";
    wrong.pack = again;
    check(os64_dom_window_message(wo.windows[1].dom, wo_token(0), &wrong, &refusal, &out) == OS64_DOM_ARRIVAL_ERROR &&
          refusal.lane, "window ports: a lane already live breaks the link");
    /* A port's message is held to the same rule: the first port's lane,
     * live at both ends, brings a pack naming a lane of the wrong bit. */
    check(os64_dom_port_message(wo.windows[1].dom, wo_token(0), 2, 0, odd, sizeof(odd) - 1, NULL, &out) ==
          OS64_DOM_PORT_BROKEN, "window ports: a port's message that breaks a lane's rule breaks the link");
    check(os64_dom_pack_lanes(odd, sizeof(odd) - 1, 0, wo_close_back, &(WoBack){0}) == OS64_DOM_PACK_LANES_RULE &&
          os64_dom_pack_lanes(again, sizeof(again) - 1, 0, wo_lane_count, &(unsigned){0}) == OS64_DOM_PACK_LANES_OK,
          "window ports: the slot scan reads the same rule");
    /* The link ends: every lane on it ends unsaid. */
    port_closes = wo.port_closes;
    os64_dom_link_ended(wo.windows[0].dom, wo_token(0));
    os64_dom_link_ended(wo.windows[1].dom, wo_token(0));
    check(os64_dom_lanes_live(wo.windows[0].dom, wo_token(0)) == 0 &&
          os64_dom_lanes_live(wo.windows[1].dom, wo_token(0)) == 0 && os64_dom_lanes_owed(wo.windows[0].dom) == 0,
          "window ports: a link ended holds no lane");
    wo_pump();
    check(wo.port_closes == port_closes, "window ports: and says nothing on it");
    wo_close_standalone();
    check(dom_settled(), "window ports: teardown returns every allocation");
}

/* A window's document going closes every lane it holds: each PORT_CLOSE
 * told on the link, which lives on. */
static void wo_port_departure_cases(void)
{
    wo_port_setup();
    wo_run(0, "globalThis.a=new MessageChannel();globalThis.b=new MessageChannel();"
              "w.postMessage('a','*',[a.port2]);w.postMessage('b','*',[b.port2]);",
           "port departure: two ports");
    wo_pump();
    check(os64_dom_lanes_live(wo.windows[1].dom, wo_token(0)) == 2, "port departure: two lanes");
    unsigned port_closes = wo.port_closes;
    /* A close owed when the document departs is not lost to a settle that
     * cannot reach the host: it waits for the drain. */
    wo_run(1, "ports.a.close();", "port departure: one closed before the document departs");
    os64_js_outcome_t out;
    check(os64_dom_lanes_owed(wo.windows[1].dom) == 1 && os64_dom_depart(wo.windows[1].dom, &out) == OS64_JS_OK,
          "port departure: its close owed, the document departs");
    os64_dom_lanes_settle(wo.windows[1].dom);
    check(wo.port_closes == port_closes && os64_dom_lanes_owed(wo.windows[1].dom) == 1,
          "port departure: a settle that cannot reach the host leaves the close owed");
    os64_dom_drain(wo.windows[1].dom);
    check(wo.port_closes == port_closes + 2, "port departure: a drained window tells each lane's close");
    while (wo.queued) wo_step(NULL, NULL);
    check(os64_dom_lanes_live(wo.windows[0].dom, wo_token(0)) == 0, "port departure: the other side's lanes end");
    wo_close_standalone();
    check(dom_settled(), "port departure: teardown returns every allocation");
}

/* A port whose partner closed before it was sent: nothing here will post
 * on its lane, so the lane's close is owed as soon as the post is taken,
 * and the other window's port ends. */
static void wo_port_partnerless_cases(void)
{
    wo_port_setup();
    wo_run(0, "const c=new MessageChannel();c.port1.close();w.postMessage('alone','*',[c.port2]);",
           "port alone: a port with no partner is sent");
    check(os64_dom_lanes_owed(wo.windows[0].dom) == 1 && wo.port_closes == 0,
          "port alone: its lane's close is owed at once");
    wo_pump();
    wo_run(1, "assert(ports.alone instanceof MessagePort,'the port arrived');", "port alone: it arrives");
    check(wo.port_closes == 1 && os64_dom_lanes_live(wo.windows[0].dom, wo_token(0)) == 0 &&
          os64_dom_lanes_live(wo.windows[1].dom, wo_token(0)) == 0,
          "port alone: the close is told and the lane is over at both ends");
    wo_close_standalone();
    check(dom_settled(), "port alone: teardown returns every allocation");
}

/* A drained window whose first listed port is held only by its far
 * partner, and holds the next listed port by an expando: the disentangle
 * finalizes both, and the list must still be sound for the drain's next
 * pass (the sanitized profile reads any freed port). */
static void wo_port_drain_chain_cases(void)
{
    wo_port_setup();
    wo_run(1, "globalThis.lone=(()=>{const c=new MessageChannel();c.port1.close();return c.port2;})();",
           "drain chain: a port with no partner, listed first");
    wo_run(0, "globalThis.a=new MessageChannel();w.postMessage('chain','*',[a.port2]);", "drain chain: a port arrives");
    wo_pump();
    wo_run(1, "ports.chain.held=lone;lone=null;delete ports.chain;",
           "drain chain: held only by its far partner, holding the next listed port");
    unsigned port_closes = wo.port_closes;
    os64_dom_drain(wo.windows[1].dom);
    check(wo.port_closes == port_closes + 1, "drain chain: the lane's close told");
    while (wo.queued) wo_step(NULL, NULL);
    wo_close_standalone();
    check(dom_settled(), "drain chain: teardown returns every allocation");
}

/* Everything carried and run, the frame's tasks from its own binding, as
 * yonder's frame hosts run them. */
static void wo_pump_frame(os64_dom_t *frame)
{
    for (unsigned turns = 0; turns < 8; turns++) {
        wo_pump();
        os64_js_outcome_t out;
        while (os64_dom_message_fire(frame, &out)) {}
    }
    wo_pump();
}

/* An opened window with a frame: the ports that arrive at its top are
 * moved to the frame, and keep their lanes there (the cluster's table,
 * reached from any member); the frame's document departing closes them. */
static void wo_port_frame_cases(void)
{
    memset(&wo, 0, sizeof(wo));
    wo.open_to = 1;
    wo.stream = -1;
    os64_dom_options_t opener_options = p2b_options("https://a.test/opener");
    wo.windows[0].fixture = fixture_new(&opener_options);
    wo.windows[0].dom = wo.windows[0].fixture.binding;
    wo.windows[0].address = "https://a.test/opener";
    way_origin_of(wo.windows[0].address, 0, &wo.windows[0].origin);
    check(wo.windows[0].dom != NULL, "port frame: the opener");
    wo_provide(wo.windows[0].dom, 0);

    os64_js_config_t config = fixture_config();
    config.limits.memory_bytes = 64u << 20;
    os64_js_outcome_t out;
    os64_js_runtime_t *runtime = NULL;
    check(os64_js_create_with_teardown(&config, OS64_JS_TEARDOWN_FATAL, OS64_JS_ABI_ID, &runtime, &out) == OS64_JS_OK,
          "port frame: the opened window's runtime");
    os64_dom_cluster_limits_t limits = {64u << 20, 16u << 20, 8u << 20, 256u << 20, 128u << 20};
    os64_dom_cluster_t *cluster = os64_dom_cluster_create_with_browser_jobs(runtime, &limits, &out);
    os64_js_realm_t *realm = os64_js_primary_realm(runtime, OS64_JS_ABI_ID, &out);
    way_origin_t b;
    way_origin_of("https://b.test/", 0, &b);
    os64_page_state_t *state;
    os64_html_document_t *document = wo_parse("<!doctype html><html><body><iframe id=one></iframe></body></html>",
                                              &state);
    os64_dom_options_t options = wo_frame_options("https://b.test/opened");
    os64_dom_admission_t admission = os64_dom_create_in_realm_with_origin(cluster, realm, document, state, &options,
                                                                          &b, &out);
    if (!admission.consumed) {
        os64_page_state_free(state);
        os64_html_document_free(document);
    }
    os64_dom_t *top = admission.binding;
    os64_dom_context_t *root = top ? os64_dom_context_create(cluster, NULL, top, NULL, "", &out).context : NULL;
    os64_dom_child_t frame = wo_child(cluster, &b, "https://b.test/frame");
    os64_dom_context_t *c1 =
        os64_dom_context_create(cluster, root, frame.binding, native_id(document->document, "one"), "", &out).context;
    check(top && root && c1, "port frame: an opened window of one frame");
    wo.windows[1].dom = top;
    wo.windows[1].address = "https://b.test/opened";
    way_origin_of(wo.windows[1].address, 0, &wo.windows[1].origin);
    wo_provide(top, 1);
    wo_provide(frame.binding, 1);

    wo_run(0, "globalThis.heard=[];globalThis.w=open('/x');", "port frame: the opener opens");
    check(os64_dom_window_opened(top, wo_token(0), OS64_DOM_OPENED_BY_SCRIPT, &out) == OS64_JS_OK,
          "port frame: the opened window is told");
    wo_realm_run(realm,
                 "globalThis.topgot=[];onmessage=e=>{if(e.data==='up'){const u=e.ports[0];"
                 "u.onmessage=m=>topgot.push(m.data);return;}frames[0].postMessage('moved','*',[...e.ports]);};",
                 "port frame: the top hands what arrives to its frame");
    wo_realm_run(frame.realm,
                 "globalThis.fgot=[];onmessage=e=>{const p=e.ports[0];globalThis.fd=e.ports[1];globalThis.fe=e.ports[2];"
                 "p.onmessage=m=>{fgot.push(m.data);p.postMessage('from the frame');};};",
                 "port frame: the frame answers on the port");
    wo_run(0, "globalThis.c=new MessageChannel();c.port1.onmessage=e=>heard.push(e.data);"
              "globalThis.d=new MessageChannel();globalThis.e=new MessageChannel();"
              "w.postMessage('take','*',[c.port2,d.port2,e.port2]);",
           "port frame: three ports to the opened window");
    wo_pump_frame(frame.binding);
    check(os64_dom_lanes_live(top, wo_token(0)) == 3 && os64_dom_lanes_live(frame.binding, wo_token(0)) == 3,
          "port frame: three lanes, the cluster's, seen from the top and the frame");
    wo_run(0, "c.port1.postMessage('to the frame');", "port frame: the opener posts");
    wo_pump_frame(frame.binding);
    wo_realm_run(frame.realm, "assert(fgot.length===1&&fgot[0]==='to the frame','the frame heard it');",
                 "port frame: the frame heard the opener");
    wo_run(0, "assert(heard.length===1&&heard[0]==='from the frame','heard the frame');",
           "port frame: the opener heard the frame");
    /* The frame sends the second port on to its parent and departs before
     * the parent's task runs, still holding the other two: each of those
     * owes its lane's close, and a PORT arriving for the one in flight
     * goes on the port's own list, which the parent's port hears once it
     * lands. */
    wo_realm_run(frame.realm, "parent.postMessage('up','*',[fd]);fd=null;", "port frame: the frame ships a port up");
    unsigned port_closes = wo.port_closes;
    check(os64_dom_context_discard(c1, os64_dom_context_generation(c1), true, &out) == OS64_JS_OK,
          "port frame: the frame's context is discarded");
    check(os64_dom_lanes_live(top, wo_token(0)) == 3, "port frame: the lanes live until the document departs");
    check(os64_dom_depart_finish(frame.binding, &out) == OS64_JS_OK, "port frame: the frame's document departs");
    check(os64_dom_lanes_owed(top) == 2, "port frame: the lane of each port it held is owed; the shipped one's is not");
    wo_run(0, "d.port1.postMessage('in between');", "port frame: a post while the shipped port is in flight");
    os64_dom_port_arrival_t answer = OS64_DOM_PORT_NO_LANE;
    while (wo.queued) wo_step(NULL, &answer);
    check(answer == OS64_DOM_PORT_DELIVERED, "port frame: the PORT is kept for the port in flight, not dropped");
    wo_pump();
    wo_realm_run(realm, "assert(JSON.stringify(topgot)==='[\"in between\"]','the parent heard it: '+JSON.stringify(topgot));",
                 "port frame: the parent's port hears it once it lands");
    check(wo.port_closes == port_closes + 2 && os64_dom_lanes_live(top, wo_token(0)) == 1 &&
          os64_dom_lanes_live(wo.windows[0].dom, wo_token(0)) == 1,
          "port frame: the frame's document going closes its own lanes, each told once; the shipped port's lives on");

    wo_drop_queue();
    os64_dom_drain(wo.windows[0].dom);
    os64_dom_cluster_drain(cluster);
    os64_js_destroy(runtime);
    os64_dom_cluster_free(cluster);
    DomFixture *f = &wo.windows[0].fixture;
    if (f->runtime) os64_js_destroy(f->runtime);
    if (f->binding) os64_dom_free(f->binding);
    if (f->state) os64_page_state_free(f->state);
    if (f->document) os64_html_document_free(f->document);
    memset(&wo, 0, sizeof(wo));
    check(dom_settled(), "port frame: teardown returns every allocation");
}

/* A link carries at most OS64_DOM_LANES_MAX lanes in a runtime: a post
 * past it is refused whole, and a lane arriving past it arrives closed. */
static void wo_port_bound_cases(void)
{
    wo_port_setup();
    wo_run(0, "globalThis.first=new MessageChannel();const many=[first.port2];"
              "for(let i=1;i<64;i++)many.push(new MessageChannel().port2);"
              "w.postMessage('many','*',many);assert(lanes(0)===64,'64 lanes');"
              "const one=new MessageChannel();globalThis.ol=[];one.port2.onmessage=e=>ol.push(e.data);"
              "throws('DataCloneError',()=>w.postMessage('one','*',[one.port2]));"
              "assert(lanes(0)===64,'none reserved past the bound');one.port1.postMessage('kept');",
           "port bound: 64 lanes, then refused");
    wo_pump();
    wo_run(0, "assert(JSON.stringify(ol)==='[\"kept\"]','the refused port is untouched');", "port bound: untouched");
    check(os64_dom_lanes_live(wo.windows[1].dom, wo_token(0)) == 64, "port bound: 64 lanes arrived");
    static const uint8_t past[] = "OCP1\x01\x01\x02\xe8\x03\x00\x00\x00";
    os64_dom_window_message_t forged = {.origin = "https://a.test", .target_origin = "*", .pack = past,
                                        .pack_length = sizeof(past) - 1};
    os64_dom_arrival_refusal_t refusal;
    os64_js_outcome_t out;
    unsigned port_closes = wo.port_closes;
    check(os64_dom_window_message(wo.windows[1].dom, wo_token(0), &forged, &refusal, &out) == OS64_DOM_ARRIVAL_MESSAGE,
          "port bound: a lane past the bound still delivers its message");
    wo_settle();
    check(wo.port_closes == port_closes + 1 && os64_dom_lanes_live(wo.windows[1].dom, wo_token(0)) == 64,
          "port bound: and its lane is closed at once");
    /* A lane whose close is only waiting for room on the link is over for
     * this side, and gives its place up at once. */
    wo.close_full = true;
    wo_run(0, "first.port1.close();", "port bound: one of them closed");
    wo_settle();
    check(os64_dom_lanes_owed(wo.windows[0].dom) == 1, "port bound: its close cannot be told yet");
    wo_run(0, "w.postMessage('in its place','*',[new MessageChannel().port2]);assert(lanes(0)===64,'64 again');",
           "port bound: another port takes its place meanwhile");
    wo.close_full = false;
    wo_pump();
    wo_close_standalone();
    check(dom_settled(), "port bound: teardown returns every allocation");
}

/* A port that crosses two links: the window between relays its messages,
 * and drops one carrying a port, closing that port's lane. */
static void wo_port_relay_cases(void)
{
    wo_port_setup();
    wo_run(0, "globalThis.c=new MessageChannel();c.port1.onmessage=e=>heard.push(e.data);"
              "w.postMessage('take','*',[c.port2]);",
           "port relay: a port to window 1");
    wo_pump();
    wo.open_to = 2;
    wo_run(1, "globalThis.w2=open('/same');", "port relay: window 1 opens window 2");
    os64_js_outcome_t out;
    check(os64_dom_window_opened(wo.windows[2].dom, wo_token(1), OS64_DOM_OPENED_BY_SCRIPT, &out) == OS64_JS_OK,
          "port relay: window 2 is told");
    wo_run(1, "w2.postMessage('relay','*',[ports.take]);", "port relay: window 1 sends the port on");
    wo_pump();
    wo_run(0, "c.port1.postMessage('through');", "port relay: window 0 posts");
    wo_pump();
    check(wo.port_relayed == 1, "port relay: window 1 relayed it");
    wo_run(2, "assert(JSON.stringify(got.pop())==='[\"relay\",\"through\",\"\",true]','arrived');"
              "ports.relay.postMessage('back through');",
           "port relay: window 2 hears and answers");
    wo_pump();
    wo_run(0, "assert(heard.pop()==='back through','heard back');", "port relay: the answer relayed back");
    unsigned closed_back = wo.closed_back;
    wo_run(0, "c.port1.postMessage('carrying',[new MessageChannel().port2]);", "port relay: a port in a relayed message");
    wo_pump();
    check(wo.port_relayed == 2 && wo.port_dropped == 1 && wo.closed_back == closed_back + 1,
          "port relay: a message carrying a port is dropped, its lane closed");
    /* The next link full: the message is lost, and the host is told why. */
    wo_run(0, "for(let i=0;i<3;i++)c.port1.postMessage(i);", "port relay: three more");
    wo.cap = 2;
    os64_dom_port_arrival_t answer;
    wo_step(NULL, &answer);
    check(answer == OS64_DOM_PORT_DROPPED && wo.port_full == 1 && wo.port_relayed == 2,
          "port relay: a message the next link has no room for is dropped, and said to be for that");
    wo.cap = 100;
    wo_pump();
    check(wo.port_relayed == 4 && wo.port_full == 1, "port relay: the ones after it go through");
    /* The window between goes: neither end of what it relayed has a port
     * here to close, and each link is told its lane is over. */
    unsigned port_closes = wo.port_closes;
    os64_dom_drain(wo.windows[1].dom);
    check(wo.port_closes == port_closes + 2, "port relay: a drained relay tells both links");
    while (wo.queued) wo_step(NULL, NULL);
    check(os64_dom_lanes_live(wo.windows[0].dom, wo_token(0)) == 0 &&
          os64_dom_lanes_live(wo.windows[2].dom, wo_token(1)) == 0, "port relay: both ends are over");
    wo_close_standalone();
    check(dom_settled(), "port relay: teardown returns every allocation");
}

/* An allocation refused anywhere in a port's crossing, its waiting
 * message's, the echo back on the lane and the closes at teardown, in
 * either heap: nothing leaks and nothing is left half paired. */
static void wo_port_sweep_cases(void)
{
    size_t refused = 0;
    for (int heap = 0; heap < 2; heap++)
        for (size_t at = 1;; at++) {
            wo_port_setup();
            wo_run(1, "onmessage=e=>{for(const p of e.ports)p.onmessage=m=>p.postMessage(m.data);};",
                   "port sweep: an echo");
            wo_run(0, "globalThis.c=new MessageChannel();c.port1.onmessage=()=>{};c.port1.postMessage('waiting');",
                   "port sweep: a channel with a message waiting");
            Cut *cut = heap ? &engine_cut : &binding_cut;
            cut_arm(cut, (heap ? attempts : dom_attempts) + at);
            os64_js_outcome_t out;
            const char *post = "try{w.postMessage('p','*',[c.port2]);}catch(e){}";
            os64_js_run(wo.windows[0].fixture.runtime, post, strlen(post), "sweep", &out);
            wo_pump();
            const char *again = "try{c.port1.postMessage('x');c.port1.close();}catch(e){}";
            os64_js_run(wo.windows[0].fixture.runtime, again, strlen(again), "sweep", &out);
            wo_pump();
            bool met = cut_end(cut);
            wo_close_standalone();
            check(dom_settled(), "port sweep: a refused allocation returns every other");
            if (!met) break;
            refused++;
            dom_sweeps++;
        }
    printf("window.open port sweeps: %zu allocations refused\n", refused);
}

static void dom_window_open_cases(void)
{
    wo_handles_cases();
    wo_message_cases();
    wo_arrival_cut_cases();
    wo_location_cases();
    wo_opened_cases();
    wo_port_cases();
    wo_port_departure_cases();
    wo_port_partnerless_cases();
    wo_port_drain_chain_cases();
    wo_port_frame_cases();
    wo_port_bound_cases();
    wo_port_relay_cases();
    wo_frames_cases();
}

static void dom_window_open_sweep_cases(void)
{
    dom_warm_process("window.open sweeps");
    wo_sweep_cases();
    wo_port_sweep_cases();
}
