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
#define WO_QUEUE 2

typedef struct {
    uint8_t *pack;
    size_t length;
    unsigned to;
    os64_dom_link_t token;
    char origin[WAY_ORIGIN_TEXT_MAX], target[WAY_ORIGIN_TEXT_MAX];
} WoMessage;

typedef struct {
    bool used, closed, hello;
    uint8_t generation;
    unsigned opener, opened;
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
    WoMessage queue[WO_QUEUE];
    unsigned queued;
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
    os64_dom_arrival_t nested_arrival;
    os64_dom_context_t *watch_root;
    os64_dom_t *watch_next;
    bool ended_after_commit;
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

static os64_dom_link_answer_t wo_link_ask(void *opaque, os64_dom_link_t token, const os64_dom_link_ask_t *ask)
{
    unsigned k = wo_window(opaque);
    WoLink *link = wo_link(token);
    if (!link || link->closed) return OS64_DOM_LINK_CLOSED;
    switch (ask->verb) {
    case OS64_DOM_LINK_POST: {
        if (wo.nested) {
            os64_js_outcome_t out;
            os64_dom_window_message_t m = {.origin = ask->origin, .target_origin = "*", .pack = ask->pack,
                                           .pack_length = ask->pack_length};
            wo.nested_arrival = os64_dom_window_message(wo.windows[k].dom, token, &m, NULL, &out);
        }
        if (wo.queued == WO_QUEUE) return OS64_DOM_LINK_FULL;
        WoMessage *m = &wo.queue[wo.queued++];
        *m = (WoMessage){.pack = ask->pack, .length = ask->pack_length, .token = token,
                         .to = k == link->opener ? link->opened : link->opener};
        snprintf(m->origin, sizeof(m->origin), "%s", ask->origin);
        snprintf(m->target, sizeof(m->target), "%s", ask->target_origin);
        wo.posts++;
        return OS64_DOM_LINK_OK;
    }
    case OS64_DOM_LINK_CLOSE:
        /* Counted from either side; only the opener's closes. */
        wo.closes++;
        if (k == link->opener) link->closed = true;
        return OS64_DOM_LINK_OK;
    case OS64_DOM_LINK_FOCUS: wo.focuses++; return OS64_DOM_LINK_OK;
    case OS64_DOM_LINK_NAVIGATE:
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
static void wo_close_self(void *opaque) { (void)opaque; wo.close_selfs++; }

static void wo_provide(os64_dom_t *dom, unsigned k)
{
    os64_dom_windows_t windows = {.opaque = &wo.windows[k], .open = wo_open, .link = wo_link_ask, .state = wo_state,
                                  .context_ended = wo_ended, .close_self = wo_close_self};
    os64_dom_set_windows(dom, &windows);
}

/* The first message waiting, taken by its window; the pack freed. */
static os64_dom_arrival_t wo_deliver(os64_dom_arrival_refusal_t *refusal)
{
    if (!wo.queued) return OS64_DOM_ARRIVAL_NO_DOCUMENT;
    WoMessage m = wo.queue[0];
    memmove(wo.queue, wo.queue + 1, (--wo.queued) * sizeof(wo.queue[0]));
    os64_dom_window_message_t message = {.origin = m.origin, .target_origin = m.target, .pack = m.pack,
                                         .pack_length = m.length};
    os64_js_outcome_t out;
    os64_dom_arrival_t arrival = os64_dom_window_message(wo.windows[m.to].dom, m.token, &message, refusal, &out);
    os64_dom_pack_free(m.pack);
    return arrival;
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

/* Three standalone windows, each its own runtime: an opener of a.test, a
 * window of b.test and one of a.test. */
static bool wo_open_standalone(void)
{
    memset(&wo, 0, sizeof(wo));
    wo.open_to = 1;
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
          refusal.rule != 0, "window messages: bytes that are no pack fire messageerror with the rule");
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
        "const c=new MessageChannel();let read=false;"
        "throws('DataCloneError',()=>w.postMessage({get x(){read=true}},'*',[c.port1]));"
        "assert(!read,'refused before the value is read');",
        "window messages: transfers");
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
        "opener=null;assert(opener===null,'disowned');"
        "close();assert(closed===true,'closing');close();",
        "opened window: opener and close");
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
    if (child.binding && os64_dom_context_create(w->cluster, w->parent, child.binding, element,
                                                 name && name->value ? name->value : "", &out).context)
        w->made = child.binding;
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
    WoWanted wanted = {.cluster = cluster, .parent = root, .origin = &a};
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
        "assert(open('','first')===null,'a frame it is not familiar with is not found');",
        "window.open frames: from the cross-origin frame");
    check(wo.opens == 1 && !strcmp(wo.asked_name, "first") && wo.asked_context == c2 && wo.asked_source == second.binding,
          "window.open frames: an unfamiliar name is the host's, filed under the asking frame");
    /* A frame of the asker's own document no context holds yet is found by
     * its iframe's name: offered to the hook, navigated and returned, the
     * host's `open` asked nothing; one the hook refuses is no frame. */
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
    wanted.admit = false;
    wo_realm_run(realm,
        "const f=document.createElement('iframe');f.name='refused';document.body.append(f);"
        "assert(open('/r','refused')===null&&f.contentWindow===null,'a frame the hook refuses is no frame');",
        "window.open frames: a frame the hook refuses, by name");
    check(wanted.offered == 3 && wo.opens == 2 && !strcmp(wo.asked_name, "refused") && wo.asked_context == NULL,
          "window.open frames: the refused frame's name is the host's");
    wo.open_to = 1;
    wo_realm_run(realm, "globalThis.w=open('/p');globalThis.fc=w.close;assert(w.close===fc,'one function a realm');",
                 "window.open frames: the top opens a window");
    wo_realm_run(first.realm,
        "assert(parent.w.close===parent.w.close&&parent.w.close!==parent.fc,'another realm, another function');",
        "window.open frames: a frame reads the top's handle");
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
    check(os64_dom_context_discard(c2, os64_dom_context_generation(c2), &out) == OS64_JS_OK && wo.ended == 1,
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
    check(os64_dom_context_discard(c4, os64_dom_context_generation(c4), &out) == OS64_JS_OK && wo.ended == 2,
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
    check(os64_dom_context_discard(c5, os64_dom_context_generation(c5), &out) == OS64_JS_OK && wo.ended == 2,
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
    check(os64_dom_context_discard(c7, os64_dom_context_generation(c7), &out) == OS64_JS_OK && wo.ended == 3,
          "window.open frames: its discard ends nothing more");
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
    os64_dom_cluster_drain(cluster);
    os64_js_destroy(runtime);
    os64_dom_cluster_free(cluster);
    memset(&wo, 0, sizeof(wo));
    check(dom_settled(), "window.open frames: teardown returns every allocation");
}

static void dom_window_open_cases(void)
{
    wo_handles_cases();
    wo_message_cases();
    wo_arrival_cut_cases();
    wo_location_cases();
    wo_opened_cases();
    wo_frames_cases();
}

static void dom_window_open_sweep_cases(void)
{
    dom_warm_process("window.open sweeps");
    wo_sweep_cases();
}
